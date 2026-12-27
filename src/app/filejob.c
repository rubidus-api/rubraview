/* RV-258 (owner, 2026-11-08: "압축파일 내에서 오건 어디서 오건 파일 관리자에서 동일한 이름의 파일이 있고 그걸 덮어씌우려 할 때,
   그 파일은 일단 킵해놓고 일괄적으로 묻게 해 줘요 ..."; D-310): copies and moves of the file manager as jobs of
   rubraview_fileop, the clashes they park asked together.

   RV-289 (owner, 2026-11-15: "이것들은 어떤 독립된 프로세스로 따로 처리하는 것이 바람직하지 않을까요? 메인 창이 죽거나 해도
   그대로 이어서 진행되고, 반대로 이 프로세스가 죽어도 메인 창이 죽지 않게요"; "작업마다 프로세스"): each job now runs in a
   process of its own (jobproc.c), started here with a pipe of its own; this side only sends the job, shows how far
   it is, and when it ends takes its items for the undo, the basket, the clipboard and the screen, as before. A job
   whose process goes away without its end is said and forgotten. The viewer keeps the clashes window (clashui) for
   an extraction's and an archive's questions, which run here still. */
#include "app.h"
#include "rubraview/xmpside.h"
#include "clashui.h"
#include "rubraview/fileop.h"
#include "rubraview/jobwire.h"
#include "rubraview/jobnote.h"
#include "rubraview/putqueue.h"
#include "rubraview/path.h"
#include <sddl.h>

#define FJ_ARCADD 0xFFFFFFFFu   /* RV-260: a row of a writing into an archive (arcadd.c), answered on this thread */
#define FJ_EXTRACT 0xFFFFFFFEu  /* RV-258: a row of an extraction (archwork.c), answered on this thread */
enum { FJ_JOBS = 16, FJ_ROOM = 40 };   /* asked for at once; with those the viewer's end starts (RV-415: two kinds, ten folders) */

typedef struct fj_item { char *source, *target, *why; uint8_t did, state; bool overwrote, gone_for_good; int32_t parent; } fj_item_t;

typedef struct fj_job {
    HANDLE   pipe;
    bool     connected, broken, ended;
    double   started;
    rubraview_jobwire_out_t out;   /* waiting to be written */
    uint8_t *in;
    size_t   in_len, in_cap;
    bool     moving;
    int      basket;          /* the basket it empties as it moves (0..4), or -1 */
    bool     quiet;           /* RV-297: no window of its own unless it takes long, asks or fails */
    bool     keep_both;       /* RV-415: a name taken there: "name (2).ext", unasked */
    bool     from_cut;        /* a paste of a cut: the clipboard cleared after */
    int32_t  viewer_page;     /* RV-259: the viewer's own Copy / Move to folder of the page on screen, or -1 */
    char    *viewer_path;
    rubraview_put_t put;      /* RV-415: culling's or Classify's, when it has paths */
    char    *temp_dir;        /* removed by the job; by us only when the job never started */
    rubraview_jobwire_progress_t progress;
    fj_item_t *items;
    size_t   nitems, cap;
    rubraview_jobwire_end_t end;
    /* RV-292: an extraction's or a compression's job: its answer kept for archwork, not ended here */
    bool     archive;
    int32_t  id;
    uint8_t *done_fields;
    size_t   done_len;
    uint64_t announced;       /* RV-372: the notice said while its window is made (its serial), 0 none */
    uint64_t since;           /* RV-376: when it began, in the bin's time: what it recycled is found by it */
    rubraview_extract_row_t *rows;   /* RV-378: an archive job's rows (MADE), for the undo history at its end */
    size_t   nrows, rows_cap;
    /* RV-378 (R411.13): an undo's job: the entry as it comes back, its answer; undohist.c reads it and lets it go */
    bool     undo;
    uint32_t undo_count;
    rubraview_fhist_entry_t undo_entry;
    rubraview_jobwire_undo_done_t undo_done;
} fj_job_t;

static fj_job_t *g_jobs[FJ_ROOM];
static size_t    g_njobs;
static int32_t   g_next_id;
static unsigned  g_serial;
static rubraview_putqueue_t g_puts;      /* RV-415: culling's and Classify's, one job at a time */
static size_t    g_cls_done, g_cls_failed;   /* Classify's, until the last of its folders is done */
static bool      g_same_recycles_copy;   /* the copy's same file: the last the reader chose */

static clashui_t g_ui;   /* an extraction's and an archive's questions */
static uint32_t  m_aa_version, m_xx_version;

bool filejob_same_recycles_copy(void) { return g_same_recycles_copy; }

bool filejob_busy(void) {
    if (g_puts.count > 0) return true;
    for (size_t j = 0; j < g_njobs; ++j) if (!g_jobs[j]->ended && !g_jobs[j]->undo) return true;   /* RV-378: an undo says its own */
    return false;
}

static void items_free(fj_job_t *job) {
    for (size_t i = 0; i < job->nitems; ++i) { rubraview_free(job->items[i].source); rubraview_free(job->items[i].target); rubraview_free(job->items[i].why); }
    rubraview_free(job->items);
    job->items = NULL;
    job->nitems = job->cap = 0;
}

static void job_free(fj_job_t *job) {
    if (job->pipe && job->pipe != INVALID_HANDLE_VALUE) CloseHandle(job->pipe);
    rubraview_jobwire_out_free(&job->out);
    rubraview_free(job->in);
    items_free(job);
    rubraview_extract_rows_free(job->rows, job->nrows);
    rubraview_fhist_entry_free(&job->undo_entry);
    rubraview_free(job->viewer_path);
    rubraview_put_free(&job->put);
    rubraview_free(job->temp_dir);
    rubraview_free(job->done_fields);
    rubraview_free(job);
}

/* ---- starting a job's process ---- */

/* A pipe only this user may open, one end, not across the network, that never makes us wait. */
static HANDLE make_pipe(wchar_t *name, size_t cap) {
    SECURITY_ATTRIBUTES sa = { .nLength = sizeof sa };
    PSECURITY_DESCRIPTOR sd = NULL;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;GA;;;OW)(A;;GA;;;SY)", SDDL_REVISION_1, &sd, NULL)) return INVALID_HANDLE_VALUE;
    sa.lpSecurityDescriptor = sd;
    DWORD session = 0;
    (void)ProcessIdToSessionId(GetCurrentProcessId(), &session);
    HANDLE h = INVALID_HANDLE_VALUE;
    for (int tries = 0; tries < 4 && h == INVALID_HANDLE_VALUE; ++tries) {
        LARGE_INTEGER q;
        QueryPerformanceCounter(&q);
        unsigned noise = (unsigned)(q.QuadPart ^ (q.QuadPart >> 32) ^ (GetTickCount64() * 2654435761u) ^ ((uintptr_t)&q >> 4));
        char n8[160];
        int k = rubraview_fmt(n8, sizeof n8, "\\\\.\\pipe\\rubraview-job-{}-{}-{}-{:08x}", PROVEN_ARG((uint32_t)session),
                              PROVEN_ARG((uint32_t)GetCurrentProcessId()), PROVEN_ARG(++g_serial), PROVEN_ARG(noise));
        if (k <= 0 || (size_t)k >= sizeof n8 || MultiByteToWideChar(CP_UTF8, 0, n8, -1, name, (int)cap) <= 0) continue;
        h = CreateNamedPipeW(name, PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                             PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 1u << 16, 1u << 16, 0, &sa);
    }
    LocalFree(sd);
    return h;
}

/* ---- RV-292: the notes the jobs leave while they run ---- */

static char g_notes_dir[2048];
static double g_notes_at;

static proven_u8str_view_t jobnotes_dir(app_state_t *app) {
    proven_u8str_view_t dir = rubraview_path_dirname(app->settings_path);
    int k = dir.size ? rubraview_fmt(g_notes_dir, sizeof g_notes_dir, "{}\\jobs", PROVEN_ARG(dir)) : -1;
    return k > 0 && (size_t)k < sizeof g_notes_dir ? cstr(g_notes_dir) : PROVEN_LIT("");
}

static const char *kind_words(const char *kind) {
    if (rubraview_cstr_cmp(kind, "move") == 0) return T("a move");
    if (rubraview_cstr_cmp(kind, "extract") == 0) return T("an extraction");
    if (rubraview_cstr_cmp(kind, "archive") == 0) return T("a writing into an archive");
    if (rubraview_cstr_cmp(kind, "compress") == 0) return T("a compression");
    return T("a copy");
}

/* The notes whose process is no longer running: said in the log, then removed; the OSD says how many. */
void jobnotes_check(app_state_t *app) {
    g_notes_at = rubraview_pal_time_now_seconds();
    app_undo_sweep(app);   /* RV-378 (R411.14): an archive's earlier files a crashed viewer left */
    proven_u8str_view_t dir = jobnotes_dir(app);
    if (dir.size == 0 || !rubraview_pal_fs_exists(dir)) return;
    rubraview_scratch_t sc;
    proven_arena_t *sa = scratch_begin(app, &sc, 1u << 20);
    rubraview_fs_listing_t list = rubraview_pal_fs_list_dir(sa, dir);
    size_t said = 0;
    for (size_t i = 0; i < list.count; ++i) {
        const rubraview_fs_entry_t *e = &list.entries[i];
        proven_u8str_view_t ext = rubraview_path_ext(e->name);
        if (e->is_directory || !proven_u8str_view_eq(ext, PROVEN_LIT(".job"))) continue;
        proven_u8str_view_t text = rubraview_pal_fs_read_file(sa, e->path, 64u << 10);
        rubraview_jobnote_t note;
        if (!rubraview_jobnote_parse(text, &note)) continue;
        uint64_t started = 0;
        bool running = rubraview_pal_process_started(note.pid, &started);
        if (!rubraview_jobnote_stale(&note, running, started)) continue;
        char when[64], line[2600];
        info_local_time(when, sizeof when, note.when);
        int n = rubraview_fmt(line, sizeof line, T("{} did not end as it should (its process is gone): {} of {} done, into {}, the first {}, started {}"),
                              PROVEN_ARG(kind_words(note.kind)), PROVEN_ARG(note.done), PROVEN_ARG(note.count), PROVEN_ARG(note.where),
                              PROVEN_ARG(note.first), PROVEN_ARG(when));
        if (n > 0) app_log(app, "job", (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)n < sizeof line ? (size_t)n : sizeof line - 1 });
        if (rubraview_cstr_cmp(note.kind, "copy") == 0 || rubraview_cstr_cmp(note.kind, "move") == 0)   /* not removed for it: another job there may be writing its own */
            app_log(app, "job", TU8("a file named .rubraview-tmp-... in that folder is the one it was writing when it stopped: it can be deleted"));
        (void)rubraview_pal_fs_delete(e->path);
        said++;
    }
    scratch_end(app, &sc);
    if (said) {
        char words[200];
        int n = rubraview_fmt(words, sizeof words, T("{} file jobs did not end as they should: see the log (Ctrl+Shift+L)"), PROVEN_ARG(said));
        if (n > 0) osd_say(app, cstr(words));
    }
}

/* RV-299 (owner, 2026-11-16: "종료 후 타이머 ... n초 후 자동으로 꺼지게요(0초면 안꺼짐)"): Settings › Files. */
static uint32_t close_after_of(app_state_t *app) {
    double s = rubraview_settings_get(&app->settings, PROVEN_LIT("jobs"), PROVEN_LIT("close_after_s"));
    return s > 0.0 && s <= 3600.0 ? (uint32_t)lround(s) : 0u;
}

/* R400: Settings › Files: their window's Close when done box, ticked at first or not. */
static bool close_when_done_of(app_state_t *app) {
    return rubraview_settings_get(&app->settings, PROVEN_LIT("jobs"), PROVEN_LIT("close_when_done")) > 0.5;
}

static void put_start(fj_job_t *job, proven_u8str_view_t dir, const proven_u8str_view_t *sources, size_t n, app_state_t *app) {
    rubraview_jobwire_start_t st = {
        .moving = job->moving, .dir = dir, .basket = job->basket, .from_cut = job->from_cut, .viewer_page = job->viewer_page,
        .keep_both = job->keep_both,
        .quiet = job->quiet,   /* RV-297: the file on screen: said in the viewer, no window unless needed */
        .viewer_path = cstr(job->viewer_path ? job->viewer_path : ""), .temp_dir = cstr(job->temp_dir ? job->temp_dir : ""),
        .same_recycles_copy = g_same_recycles_copy, .lang_file = cstr(lang_file_in_use()),
        .ui_font = rubraview_settings_get_text(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("ui_font")),
        .journal_dir = jobnotes_dir(app),
        .close_after = close_after_of(app), .close_when_done = close_when_done_of(app),
    };
    rubraview_jobwire_put_start(&job->out, &st, sources, n);
}

/* RV-372 (R408, owner, 2026-12-03: "서브창 만들기 전에 내부 안내 메시지로 먼저 알리고 창이 만들어지면 그 이후 해당 안내
   메시지를 끄게"): said here while a job's window is being made; taken away at the job's first word (its window is up
   by then) or its end, unless another notice took its place meanwhile. */
static void announce(app_state_t *app, fj_job_t *job, const char *words) {
    osd_say(app, cstr(words));
    app->notice_seconds = 30.0;   /* until the window is there */
    job->announced = app->notice_serial;
    if (app->window && !app->main_hidden && !rubraview_pal_waitbox_active()) render_frame(app);
}

static void announce_done(app_state_t *app, fj_job_t *job) {
    if (!job->announced) return;
    if (app->notice_serial == job->announced && app->notice_seconds > 0.0) app->notice_seconds = 0.0;   /* the frame's signature sees it */
    job->announced = 0;
}

/* The job's pipe made, its first message written by `put` (START, or ARCHIVE), and the process started. False (the
   job freed, the OSD told) when it could not be. */
static bool spawn_with(app_state_t *app, fj_job_t *job, void (*put)(fj_job_t *, app_state_t *, const void *), const void *what) {
    wchar_t name[160];
    job->pipe = make_pipe(name, sizeof name / sizeof name[0]);
    if (job->pipe == INVALID_HANDLE_VALUE) { job->pipe = NULL; job_free(job); osd_say(app, TU8("the copy could not be started")); return false; }
    put(job, app, what);
    if (job->out.failed || job->out.len == 0) { job_free(job); osd_say(app, TU8("the copy could not be started")); return false; }
    /* the same program, a job of its own: "<exe>" --file-job <pipe> */
    char line[4096], pipe8[400];
    int pl = WideCharToMultiByte(CP_UTF8, 0, name, -1, pipe8, (int)sizeof pipe8, NULL, NULL);
    proven_u8str_view_t exe = rubraview_pal_process_executable(app->arena);
    int k = pl > 0 ? rubraview_fmt(line, sizeof line, "\"{}\" --file-job {}", PROVEN_ARG(exe), PROVEN_ARG(pipe8)) : -1;
    if (k <= 0 || (size_t)k >= sizeof line || exe.size == 0 ||
        !rubraview_pal_process_start_apart((proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)k })) {
        job_free(job);
        osd_say(app, TU8("the copy could not be started"));
        return false;
    }
    return true;
}

typedef struct { proven_u8str_view_t dir; const proven_u8str_view_t *sources; size_t n; } start_what_t;
static void put_start_of(fj_job_t *job, app_state_t *app, const void *what) {
    const start_what_t *w = (const start_what_t *)what;
    put_start(job, w->dir, w->sources, w->n, app);
}

static bool spawn_job(app_state_t *app, fj_job_t *job, proven_u8str_view_t dir, const proven_u8str_view_t *sources, size_t n) {
    start_what_t w = { dir, sources, n };
    return spawn_with(app, job, put_start_of, &w);
}

static bool start_job(app_state_t *app, proven_u8str_view_t dir, const proven_u8str_view_t *sources, size_t n, bool moving, int basket,
                      bool from_cut, int32_t page, proven_u8str_view_t viewer_path, proven_u8str_view_t temp_dir, rubraview_put_t *put) {
    if (n == 0 || dir.size == 0) return false;
    if (g_njobs >= (put ? FJ_ROOM : FJ_JOBS)) { osd_say(app, TU8("too many copies at once: wait for one to end")); return false; }
    fj_job_t *job = (fj_job_t *)rubraview_alloc_zero(1, sizeof *job);
    if (!job) return false;
    job->moving = moving;
    job->basket = basket;
    job->from_cut = from_cut;
    job->viewer_page = page;
    job->viewer_path = viewer_path.size ? rubraview_strndup_view(viewer_path) : NULL;
    job->temp_dir = temp_dir.size ? rubraview_strndup_view(temp_dir) : NULL;
    job->since = rubraview_pal_fs_bin_now();
    job->quiet = page >= 0 || put;
    job->keep_both = put && put->folder > 0;   /* Classify never asks (D-155) */
    if (!spawn_job(app, job, dir, sources, n)) return false;   /* the job freed; `put` is still the caller's */
    if (put) { job->put = *put; *put = (rubraview_put_t){ 0 }; }
    job->started = rubraview_pal_time_now_seconds();
    job->id = ++g_next_id;
    g_jobs[g_njobs++] = job;
    char said[200];
    int w = rubraview_fmt(said, sizeof said, moving ? T("moving {} into {}") : T("copying {} into {}"), PROVEN_ARG(n), PROVEN_ARG(rubraview_path_basename(dir)));
    if (job->quiet) { if (w > 0 && (page >= 0 || job->put.folder > 0)) osd_say(app, cstr(said)); }   /* RV-305: a job with its own window says it there; culling said it at the key */
    else announce(app, job, moving ? T("the move's window is being opened...") : T("the copy's window is being opened..."));   /* RV-372 */
    app_log_paths(app, "file", moving ? T("move: {} -> {}") : T("copy: {} -> {}"), sources, n, dir);   /* RV-374 */
    return true;
}

/* RV-258: a copy or a move of `sources` into `dir`, every name checked before anything is done; the clashes asked in
   the job's window. `basket` (0..4, or -1) and `from_cut` say what is tidied when it ends. */
bool filejob_start(app_state_t *app, proven_u8str_view_t dir, const proven_u8str_view_t *sources, size_t n, bool moving, int basket, bool from_cut) {
    return start_job(app, dir, sources, n, moving, basket, from_cut, -1, PROVEN_LIT(""), PROVEN_LIT(""), NULL);
}

/* RV-259: the file on screen to a folder through the same check; a page inside an archive was written to a folder
   of its own in %TEMP% first (the job removes it). When it ends, a move takes the page out of the list as before. */
bool filejob_start_viewer(app_state_t *app, proven_u8str_view_t dir, proven_u8str_view_t path, bool moving, int32_t page, proven_u8str_view_t temp_dir) {
    return start_job(app, dir, &path, 1, moving, -1, false, page, path, temp_dir, NULL);
}

/* ---- RV-415 (R466): culling (the digits) and Classify ----
   What a key or Move all puts somewhere waits in g_puts; one job at a time carries it, quietly. A file being moved is
   out of the pages from the press on; what did not go comes back to them, and to Classify's marks. */

bool filejob_put(app_state_t *app, proven_u8str_view_t dir, const proven_u8str_view_t *paths, size_t n, bool moving, int32_t folder, uint32_t batch) {
    (void)app;
    return rubraview_putqueue_add(&g_puts, dir, paths, n, moving, folder, batch);
}

/* RV-416 (R466.2): the files waiting to be moved or being moved, in `set` (the caller frees it); false: none. */
bool filejob_moving(rubraview_pathset_t *set) {
    size_t n = 0;
    for (size_t i = 0; i < g_puts.count; ++i) n += g_puts.puts[i].moving ? g_puts.puts[i].count : 0;
    for (size_t j = 0; j < g_njobs; ++j) n += g_jobs[j]->put.moving ? g_jobs[j]->put.count : 0;
    if (n == 0 || !rubraview_pathset_init(set, n)) return false;
    rubraview_put_moving(g_puts.puts, g_puts.count, set);
    for (size_t j = 0; j < g_njobs; ++j) rubraview_put_moving(&g_jobs[j]->put, 1, set);
    return true;
}

/* Counted with Classify's before any job: already in the folder, or no folder to put them in. */
void filejob_classify_count(size_t done, size_t failed) { g_cls_done += done; g_cls_failed += failed; }

void filejob_classify_said(app_state_t *app, bool moving) {
    for (size_t j = 0; j < g_njobs; ++j) if (g_jobs[j]->put.folder > 0) return;
    if (rubraview_putqueue_classified(&g_puts) > 0) return;   /* the last of the folders says it for all */
    char said[160];
    int n = g_cls_failed ? rubraview_fmt_cut(said, sizeof said, moving ? T("moved {}; {} could not be put there and are still set aside") : T("copied {}; {} could not be put there and are still set aside"), PROVEN_ARG(g_cls_done), PROVEN_ARG(g_cls_failed))
                         : rubraview_fmt_cut(said, sizeof said, moving ? T("moved {}") : T("copied {}"), PROVEN_ARG(g_cls_done));
    g_cls_done = g_cls_failed = 0;
    if (n > 0) osd_say(app, rubraview_bytes_view(said, n));
}

/* The put is over: `items` say what became of its files; `unknown` when its process went without saying. */
static void put_ended(app_state_t *app, rubraview_put_t *put, const fj_item_t *items, size_t nitems, bool unknown) {
    proven_u8str_view_t *went = nitems ? (proven_u8str_view_t *)rubraview_malloc_product(nitems, sizeof *went, 1) : NULL;
    proven_u8str_view_t *back = (proven_u8str_view_t *)rubraview_malloc_product(put->count, sizeof *back, 1);
    bool *left = (bool *)rubraview_alloc_zero(put->count, sizeof *left);
    if (!back || !left || (nitems && !went)) {
        rubraview_free(went); rubraview_free(back); rubraview_free(left);
        osd_say(app, TU8("out of memory"));
        return;
    }
    size_t nw = 0, nb = 0;
    for (size_t i = 0; i < nitems; ++i) {
        bool source_gone = items[i].did == RUBRAVIEW_FILEOP_DID_MOVE || items[i].did == RUBRAVIEW_FILEOP_DID_RECYCLE_SOURCE || items[i].did == RUBRAVIEW_FILEOP_DID_DELETE_SOURCE;
        if (items[i].parent >= 0 || !(source_gone || (!put->moving && items[i].did == RUBRAVIEW_FILEOP_DID_COPY))) continue;
        went[nw++] = cstr(items[i].source);
        if (source_gone && nb < put->count) back[nb++] = cstr(items[i].source);   /* listed again meanwhile, or a copy answered "the one there kept" */
    }
    if (nb) pages_follow(app, back, nb, NULL, 0, SIZE_MAX, false);
    nb = 0;
    size_t n = rubraview_put_left(put, went, nw, left), failed = 0;
    for (size_t i = 0; n && i < put->count; ++i) {
        proven_u8str_view_t path = cstr(put->paths[i]);
        if (!left[i] || (unknown && !rubraview_pal_fs_exists(path))) continue;   /* gone, though nobody said so */
        failed++;
        if (put->folder > 0 && app->classify && rubraview_classify_folder_of(app->classify, path) == 0)   /* a mark made meanwhile stays */
            (void)rubraview_classify_set(app->classify, app_keep(app, path), put->folder);
        if (put->moving && rubraview_page_source_at(&app->source, path) < 0 && page_belongs(app, path)) back[nb++] = path;
    }
    if (nb) pages_follow(app, NULL, 0, back, nb, SIZE_MAX, false);
    if (put->folder > 0) {
        g_cls_done += put->count - failed;
        g_cls_failed += failed;
        if (app->classify_panel.open) classify_build(app);
    }
    rubraview_free(went);
    rubraview_free(back);
    rubraview_free(left);
}

/* The oldest one waiting is given a job; its files come back when none could be started. */
static bool put_start_next(app_state_t *app) {
    rubraview_put_t put;
    if (!rubraview_putqueue_take(&g_puts, &put)) return false;
    proven_u8str_view_t *sources = (proven_u8str_view_t *)rubraview_malloc_product(put.count, sizeof *sources, 1);
    for (size_t i = 0; sources && i < put.count; ++i) sources[i] = cstr(put.paths[i]);
    bool moving = put.moving, classified = put.folder > 0;
    if (!sources || !start_job(app, cstr(put.dir), sources, put.count, moving, -1, false, -1, PROVEN_LIT(""), PROVEN_LIT(""), &put)) {
        put_ended(app, &put, NULL, 0, false);
        if (classified) filejob_classify_said(app, moving);
    }
    rubraview_free(sources);
    rubraview_put_free(&put);   /* empty when the job took it */
    return true;
}

static bool put_running(void) {
    for (size_t j = 0; j < g_njobs; ++j) if (g_jobs[j]->put.count > 0) return true;
    return false;
}

/* ---- a finished job, on the main thread: the undo, the basket, the clipboard, the words ---- */

static void job_ended(app_state_t *app, fj_job_t *job) {
    uint32_t batch = job->put.count ? job->put.batch : ++app->undo_batch;   /* RV-415: one for the whole of a Classify */
    rubraview_pal_fs_bin_batch(true);   /* RV-379: the bin read once for all of this job's results */
    size_t done = 0, replaced = 0, replaced_for_good = 0, same = 0, skipped = job->end.skipped, failed = job->end.failed;
    bool *moved = NULL;
    size_t top = 0;
    for (size_t i = 0; i < job->nitems; ++i) if (job->items[i].parent < 0) top++;
    if (job->basket >= 0 && top) moved = (bool *)rubraview_alloc_zero(top, sizeof *moved);
    size_t t = 0;
    for (size_t i = 0; i < job->nitems; ++i) {
        const fj_item_t *it = &job->items[i];
        bool is_top = it->parent < 0;
        /* RV-333: under a file that was copied or moved, only its sidecar can be: counted with it */
        const fj_item_t *over = !is_top && (size_t)it->parent < job->nitems ? &job->items[it->parent] : NULL;
        bool side = over && over->parent < 0 && rubraview_xmpside_carrier(cstr(over->source)) && rubraview_xmpside_of(rubraview_path_basename(cstr(it->source)), rubraview_path_basename(cstr(over->source)));
        if (side && it->state == RUBRAVIEW_FILEOP_FAILED && failed) failed--;
        if (side && it->state == RUBRAVIEW_FILEOP_SKIPPED && skipped) skipped--;
        /* RV-376: each step into the history; a file it replaced, found in the bin, first (so it comes back after the copy goes) */
        if (it->overwrote && (it->did == RUBRAVIEW_FILEOP_DID_COPY || it->did == RUBRAVIEW_FILEOP_DID_MOVE))
        {
            if (it->gone_for_good) app_undo_job_step(app, batch, RUBRAVIEW_FHIST_PURGE, cstr(it->target), PROVEN_LIT(""), 0, side);
            else app_undo_job_replaced(app, batch, cstr(it->target), job->since, side);
        }
        if (it->did == RUBRAVIEW_FILEOP_DID_COPY || it->did == RUBRAVIEW_FILEOP_DID_MOVE || it->did == RUBRAVIEW_FILEOP_DID_MAKE_DIR) {
            rubraview_fhist_op_t op = it->did == RUBRAVIEW_FILEOP_DID_MOVE ? RUBRAVIEW_FHIST_MOVE : it->did == RUBRAVIEW_FILEOP_DID_COPY ? RUBRAVIEW_FHIST_COPY
                                    : RUBRAVIEW_FHIST_NEW_FOLDER;
            app_undo_job_step(app, batch, op, cstr(it->source), cstr(it->target), job->since, side);
            if (it->did != RUBRAVIEW_FILEOP_DID_MAKE_DIR && !side) done++;
        } else if (it->did == RUBRAVIEW_FILEOP_DID_DELETE_SOURCE) {   /* RV-313: gone for good: no undo */
            app_undo_job_step(app, batch, RUBRAVIEW_FHIST_PURGE, cstr(it->source), PROVEN_LIT(""), 0, side);
            same++;
        } else if (it->did == RUBRAVIEW_FILEOP_DID_RECYCLE_SOURCE) {
            app_undo_job_step(app, batch, RUBRAVIEW_FHIST_RECYCLE, cstr(it->source), PROVEN_LIT(""), job->since, side);
            same++;
        }
        if (it->overwrote && !side) { replaced++; if (it->gone_for_good) replaced_for_good++; }
        bool why = it->why && it->why[0];
        if (it->state == RUBRAVIEW_FILEOP_FAILED || (why && it->did == RUBRAVIEW_FILEOP_DID_COPY && job->moving)) {
            char line[700];
            int w = rubraview_fmt_cut(line, sizeof line, "{}: {}", PROVEN_ARG(cstr(it->source)), PROVEN_ARG(it->why ? it->why : ""));
            if (w > 0) app_log(app, "file", (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)w });
        }
        if (is_top) {
            if (moved && t < top) moved[t] = it->did == RUBRAVIEW_FILEOP_DID_MOVE || it->did == RUBRAVIEW_FILEOP_DID_RECYCLE_SOURCE || it->did == RUBRAVIEW_FILEOP_DID_DELETE_SOURCE ||
                                             (it->state == RUBRAVIEW_FILEOP_MERGED);
            t++;
        }
    }
    rubraview_pal_fs_bin_batch(false);
    bool moving = job->moving;
    if (moved && moving) {   /* RV-320: by their paths: the job had only the basket's files on disk, an archive's entries not */
        size_t count = rubraview_basket_count(&app->baskets, job->basket);
        bool *out = count ? (bool *)rubraview_alloc_zero(count, sizeof *out) : NULL;
        size_t tt = 0;
        for (size_t i = 0; out && i < job->nitems; ++i) {
            if (job->items[i].parent >= 0) continue;
            if (tt < top && moved[tt]) {
                for (size_t b = 0; b < count; ++b)
                    if (!out[b] && rubraview_basket_entry(&app->baskets, job->basket, b).size == 0 &&
                        rubraview_path_same(rubraview_basket_path(&app->baskets, job->basket, b), cstr(job->items[i].source))) { out[b] = true; break; }
            }
            tt++;
        }
        if (out) rubraview_basket_keep_unmoved(&app->baskets, job->basket, out);
        rubraview_free(out);
    }
    rubraview_free(moved);
    if (job->from_cut && moving && done > 0) { dragout_clip_pasted(app); if (failed == 0) rubraview_pal_clipboard_clear(app->window); }
    bool on_screen = job->viewer_page >= 0 || (job->put.count > 0 && job->put.folder == 0);   /* said in the viewer */
    char line[260];
    int w = rubraview_fmt(line, sizeof line, moving ? T("{} moved, {} replaced, {} kept as there (the source removed), {} left, {} could not be  (Ctrl+Z takes it back)")
                                                   : T("{} copied, {} replaced, {} kept as there (the source removed), {} left, {} could not be  (Ctrl+Z takes it back)"),
                          PROVEN_ARG(done), PROVEN_ARG(replaced), PROVEN_ARG(same), PROVEN_ARG(skipped), PROVEN_ARG(failed));
    if (w > 0) {   /* RV-305: said here only for the file on screen, whose job shows no window */
        proven_u8str_view_t said_line = { .ptr = (const proven_byte_t *)line, .size = (size_t)w < sizeof line ? (size_t)w : sizeof line - 1 };
        if (on_screen) osd_say(app, said_line);
        else app_log(app, "file", said_line);
    }
    {   /* RV-374: where what was done went, said short */
        proven_u8str_view_t *put = top ? (proven_u8str_view_t *)rubraview_alloc_zero(top, sizeof *put) : NULL;
        size_t np = 0;
        for (size_t i = 0; put && i < job->nitems; ++i) {
            const fj_item_t *it = &job->items[i];
            if (it->parent < 0 && it->target && it->target[0] && np < top &&
                (it->state == RUBRAVIEW_FILEOP_DONE || it->state == RUBRAVIEW_FILEOP_MERGED || it->did == RUBRAVIEW_FILEOP_DID_COPY || it->did == RUBRAVIEW_FILEOP_DID_MOVE))
                put[np++] = cstr(it->target);
        }
        if (np) app_log_paths(app, "file", moving ? T("moved: {}{}") : T("copied: {}{}"), put, np, PROVEN_LIT(""));
        rubraview_free(put);
    }
    if (job->end.stopped) app_log(app, "file", PROVEN_LIT("the copy or move was stopped; what was not reached is where it was"));
    if (replaced > replaced_for_good) app_log(app, "file", TU8("replaced files are in the Recycle Bin; Ctrl+Z takes the new ones away and puts them back"));
    if (replaced_for_good > 0) app_log(app, "file", PROVEN_LIT("replaced files were deleted for good (as chosen, or no Recycle Bin there); Ctrl+Z cannot bring them back"));
    if (app->picker_open) picker_navigate(app, app->picker_dir);   /* what arrived, listed */
    if (on_screen && job->nitems > 0) {   /* RV-259: the viewer's own; its name there said, a move leaves the list */
        const fj_item_t *it = &job->items[0];
        if (it->state == RUBRAVIEW_FILEOP_DONE || it->did == RUBRAVIEW_FILEOP_DID_RECYCLE_SOURCE || it->did == RUBRAVIEW_FILEOP_DID_DELETE_SOURCE) {
            char said[sizeof app->notice];
            proven_u8str_view_t put = rubraview_path_basename(cstr(it->target));
            int k = rubraview_fmt(said, sizeof said, "{}: {}", PROVEN_ARG(moving ? T("moved") : T("copied")), PROVEN_ARG(put));
            if (k > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)said, .size = (size_t)k < sizeof said ? (size_t)k : sizeof said - 1 });
        }
        bool gone = it->did == RUBRAVIEW_FILEOP_DID_MOVE || it->did == RUBRAVIEW_FILEOP_DID_RECYCLE_SOURCE || it->did == RUBRAVIEW_FILEOP_DID_DELETE_SOURCE;
        int32_t now = current_page_index(app);
        if (moving && gone && now >= 0 && (size_t)job->viewer_page < page_count(app) && job->viewer_path &&
            rubraview_path_same(app->source.pages[job->viewer_page].path, cstr(job->viewer_path))) {
            proven_u8str_view_t went = cstr(job->viewer_path);
            pages_follow(app, &went, 1, NULL, 0, SIZE_MAX, false);
        }
    }
}

/* ---- the pipe, without waiting ---- */

static void job_take(app_state_t *app, fj_job_t *job, rubraview_jobwire_msg_t *m) {
    announce_done(app, job);   /* RV-372: it speaks: its window is up */
    if (m->type == RUBRAVIEW_JOBWIRE_PROGRESS) {
        rubraview_jobwire_progress_t p;
        rubraview_jobwire_get_progress(m, &p);
        if (rubraview_jobwire_done(m)) job->progress = p;
    } else if (m->type == RUBRAVIEW_JOBWIRE_ITEMS) {
        uint32_t n = rubraview_jobwire_get_u32(m);
        for (uint32_t i = 0; i < n && !m->bad; ++i) {
            rubraview_jobwire_item_t w;
            rubraview_jobwire_get_item(m, &w);
            if (m->bad) break;
            fj_item_t *more = rubraview_grow(job->items, &job->cap, job->nitems + 1, 64, sizeof *more);
            if (!more) break;
            job->items = more;
            char *source = rubraview_strndup_view(w.source), *target = rubraview_strndup_view(w.target);
            if (!source || !target) { rubraview_free(source); rubraview_free(target); break; }   /* no row without its names (RFC-0017 F-13) */
            job->items[job->nitems++] = (fj_item_t){ .source = source, .target = target,
                                                     .why = w.why.size ? rubraview_strndup_view(w.why) : NULL, .did = w.did, .state = w.state,
                                                     .overwrote = w.overwrote, .gone_for_good = w.gone_for_good, .parent = w.parent };
        }
    } else if (m->type == RUBRAVIEW_JOBWIRE_MADE && job->archive) {   /* RV-378: kept for the undo history at its end */
        uint32_t n = rubraview_jobwire_get_made_count(m);
        for (uint32_t i = 0; i < n && !m->bad; ++i) {
            uint8_t kind;
            proven_u8str_view_t path;
            rubraview_jobwire_get_made_row(m, &kind, &path);
            if (m->bad || path.size == 0 || rubraview_extract_row_op(kind) < 0) continue;
            rubraview_extract_row_t *more = rubraview_grow(job->rows, &job->rows_cap, job->nrows + 1, 64, sizeof *more);
            if (!more) break;
            job->rows = more;
            char *copy = rubraview_strndup_view(path);
            if (copy) job->rows[job->nrows++] = (rubraview_extract_row_t){ .kind = kind, .path = copy };
        }
    } else if (m->type == RUBRAVIEW_JOBWIRE_STEPS && job->undo) {   /* RV-378: the entry as the job left it */
        if (!rubraview_jobwire_get_steps(m, &job->undo_entry, job->undo_count)) job->broken = true;
    } else if (m->type == RUBRAVIEW_JOBWIRE_UNDO_DONE && job->undo) {
        rubraview_jobwire_undo_done_t d;
        rubraview_jobwire_get_undo_done(m, &d);
        if (rubraview_jobwire_done(m) && job->undo_entry.count == job->undo_count) { job->undo_done = d; job->undo_entry.state = (rubraview_fhist_state_t)d.state; job->ended = true; }
        else job->broken = true;
    } else if (m->type == RUBRAVIEW_JOBWIRE_ARCHIVE_DONE && job->archive) {   /* RV-292: kept whole for archwork */
        rubraview_free(job->done_fields);
        job->done_fields = (uint8_t *)rubraview_alloc(m->left ? m->left : 1);
        if (job->done_fields) { proven_sys_mem_copy(job->done_fields, m->p, m->left); job->done_len = m->left; }
        job->ended = true;
    } else if (m->type == RUBRAVIEW_JOBWIRE_PACK_CHOICES) {   /* RV-294: kept as the viewer's settings */
        bool sevenz = rubraview_jobwire_get_u8(m) != 0;
        int32_t level = rubraview_jobwire_get_i32(m), method = rubraview_jobwire_get_i32(m);
        bool solid_off = rubraview_jobwire_get_u8(m) != 0;
        uint64_t split = rubraview_jobwire_get_u64(m);
        bool names = rubraview_jobwire_get_u8(m) != 0;
        if (rubraview_jobwire_done(m)) archwork_pack_choices_taken(app, sevenz, level, method, solid_off, split, names);
    } else if (m->type == RUBRAVIEW_JOBWIRE_END) {
        rubraview_jobwire_end_t e;
        rubraview_jobwire_get_end(m, &e);
        if (rubraview_jobwire_done(m)) { job->end = e; job->ended = true; }
    }
}

static void job_io(app_state_t *app, fj_job_t *job) {
    if (job->broken || job->ended) return;
    if (!job->connected) {
        if (ConnectNamedPipe(job->pipe, NULL) || GetLastError() == ERROR_PIPE_CONNECTED) job->connected = true;
        else if (GetLastError() == ERROR_NO_DATA) { job->broken = true; return; }   /* came and went */
        else {
            if (rubraview_pal_time_now_seconds() - job->started > 20.0) job->broken = true;   /* it never came */
            return;
        }
    }
    while (job->out.len > 0) {   /* what is waiting, as much as the pipe takes now */
        DWORD wrote = 0;
        if (!WriteFile(job->pipe, job->out.data, (DWORD)(job->out.len > (1u << 16) ? (1u << 16) : job->out.len), &wrote, NULL)) {
            if (GetLastError() != ERROR_PIPE_LISTENING) job->broken = true;   /* ERROR_NO_DATA here: the other end is closing */
            break;
        }
        if (wrote == 0) break;   /* the pipe is full: the rest next pass */
        rubraview_jobwire_out_drop(&job->out, wrote);
    }
    for (;;) {
        DWORD avail = 0;
        if (!PeekNamedPipe(job->pipe, NULL, 0, NULL, &avail, NULL)) { job->broken = true; break; }
        if (avail == 0) break;
        uint8_t *more = rubraview_grow(job->in, &job->in_cap, job->in_len + avail, 4096, 1);
        if (!more) break;
        job->in = more;
        DWORD got = 0;
        if (!ReadFile(job->pipe, job->in + job->in_len, avail, &got, NULL)) { if (GetLastError() != ERROR_NO_DATA) job->broken = true; break; }
        job->in_len += got;
        size_t at = 0, used = 0;
        rubraview_jobwire_msg_t m;
        int r;
        while ((r = rubraview_jobwire_take(job->in + at, job->in_len - at, &m, &used)) == 1) { at += used; job_take(app, job, &m); }
        if (r < 0) { job->broken = true; break; }
        if (at) { proven_sys_mem_move(job->in, job->in + at, job->in_len - at); job->in_len -= at; }
        if (job->ended) break;
    }
}

/* ---- the viewer's clashes window: an extraction's and an archive's questions ---- */

static void vui_answer(void *ctx, const clashui_row_t *row, rubraview_fileop_answer_t a) {
    app_state_t *app = (app_state_t *)ctx;
    if (row->owner == FJ_ARCADD) arcadd_answer(app, row->index, a);
    else if (row->owner == FJ_EXTRACT) archwork_clash_answer(app, row->index, a);
}
static void vui_answer_all(void *ctx, rubraview_fileop_answer_t a) {
    app_state_t *app = (app_state_t *)ctx;
    arcadd_answer_all(app, a);
    archwork_clash_answer_all(app, a);
    app_log(app, "clash", PROVEN_LIT("an answer for all"));
}
static void vui_recycle(void *ctx, bool on) { (void)ctx; g_same_recycles_copy = on; }

static void vui_ready(app_state_t *app) {
    g_ui.ctx = app;
    g_ui.answer = vui_answer;
    g_ui.answer_all = vui_answer_all;
    g_ui.recycle_set = vui_recycle;
    g_ui.same_recycles_copy = g_same_recycles_copy;
    g_ui.ui_font = rubraview_settings_get_text(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("ui_font"));
}

void clashwin_close(app_state_t *app) {
    if (!g_ui.open) return;
    clashui_close(&g_ui);
    window_block_give(app, &app->clash_block);   /* the questions stay */
}

void clashwin_show(app_state_t *app) {
    if (g_ui.open) return;
    if (g_ui.nrows == 0) {   /* RV-289: a job's questions are in its own window */
        for (size_t j = g_njobs; j-- > 0;) {
            fj_job_t *job = g_jobs[j];
            if (job->ended || job->broken || job->progress.clashes == 0) continue;
            rubraview_jobwire_begin(&job->out, RUBRAVIEW_JOBWIRE_SHOW_CLASHES);
            (void)rubraview_jobwire_finish(&job->out);
            return;
        }
        osd_say(app, TU8("no name clash is waiting"));
        return;
    }
    vui_ready(app);
    if (!clashui_show(&g_ui, window_block_take(app, &app->clash_block))) window_block_give(app, &app->clash_block);
}

void clashwin_toggle(app_state_t *app) { if (g_ui.open) clashwin_close(app); else clashwin_show(app); }

void draw_clash_window(app_state_t *app) { (void)app; clashui_draw(&g_ui); }

size_t clash_pump(app_state_t *app) {
    bool was = g_ui.open;
    size_t n = clashui_pump(&g_ui);
    clashui_tick(&g_ui);
    if (was && !g_ui.open) window_block_give(app, &app->clash_block);
    return n;
}

/* The viewer's own questions (an extraction's, an archive's) taken over when they changed. */
static bool viewer_rows(app_state_t *app) {
    if (arcadd_version() == m_aa_version && archwork_clash_version() == m_xx_version) return false;
    size_t na = arcadd_rows(NULL, 0), nx = archwork_clash_rows(NULL, 0);
    clashui_row_t *rows = na + nx ? (clashui_row_t *)rubraview_alloc_zero(na + nx, sizeof *rows) : NULL;
    size_t k = 0;
    if (rows && nx) {   /* RV-258: the names an extraction found taken */
        xclash_row_t *xr = (xclash_row_t *)rubraview_alloc_zero(nx, sizeof *xr);
        size_t got = xr ? archwork_clash_rows(xr, nx) : 0;
        for (size_t i = 0; i < got; ++i)
            rows[k++] = (clashui_row_t){ .owner = FJ_EXTRACT, .index = xr[i].index, .source = rubraview_strdup(xr[i].coming), .target = rubraview_strdup(xr[i].there),
                                         .ssize = xr[i].csize, .tsize = xr[i].tsize, .smtime = xr[i].cmtime, .tmtime = xr[i].tmtime,
                                         .keep_coming = true, .keep_there = true };
        rubraview_free(xr);
    }
    m_xx_version = archwork_clash_version();
    if (rows && na) {   /* RV-260: the names already in an archive being written into */
        arcadd_row_t *ar = (arcadd_row_t *)rubraview_alloc_zero(na, sizeof *ar);
        size_t got = ar ? arcadd_rows(ar, na) : 0;
        for (size_t i = 0; i < got; ++i) {
            char there[RUBRAVIEW_ARCHIVE_PATH * 2];
            (void)rubraview_fmt(there, sizeof there, "{}/{}", PROVEN_ARG(cstr(ar[i].archive)), PROVEN_ARG(cstr(ar[i].name)));
            rows[k++] = (clashui_row_t){ .owner = FJ_ARCADD, .index = ar[i].index, .source = rubraview_strdup(ar[i].source), .target = rubraview_strdup(there),
                                         .ssize = ar[i].ssize, .tsize = ar[i].tsize, .smtime = ar[i].smtime, .tmtime = ar[i].tmtime,
                                         .keep_coming = true, .keep_there = true };
        }
        rubraview_free(ar);
    }
    m_aa_version = arcadd_version();
    bool grew = k > g_ui.nrows;
    clashui_set_rows(&g_ui, rows, k);
    if (grew && !g_ui.open) clashwin_show(app);   /* new questions: the window comes */
    if (k == 0 && g_ui.open) clashwin_close(app);
    return true;
}

/* Once a pass of the main loop: each job's pipe read and written, finished jobs brought home, the progress card. */
size_t filejob_pump(app_state_t *app) {
    size_t handled = viewer_rows(app) ? 1 : 0;
    if (rubraview_pal_time_now_seconds() - g_notes_at > 60.0) jobnotes_check(app);   /* RV-292: once a minute */
    if (g_puts.count > 0 && !put_running() && put_start_next(app)) handled++;   /* RV-415 */
    if (g_njobs == 0) return handled;
    for (size_t j = 0; j < g_njobs;) {
        fj_job_t *job = g_jobs[j];
        job_io(app, job);
        if (job->ended || job->broken) announce_done(app, job);   /* RV-372 */
        if (job->archive || job->undo) { ++j; continue; }   /* RV-292: archwork reads it and lets it go (RV-378: undohist an undo) */
        if (job->ended) {
            job_ended(app, job);
            handled++;
        } else if (job->broken) {
            if (job->connected) {
                osd_say(app, TU8("the copy's process ended without its report: see the folders (Ctrl+Z cannot take it back)"));
                app_log(app, "file", PROVEN_LIT("a file job's process ended before it said how it went"));
                jobnotes_check(app);   /* RV-292: what its note says */
                if (app->picker_open) picker_navigate(app, app->picker_dir);   /* what did arrive, listed */
            } else {
                osd_say(app, TU8("the copy could not be started"));
                if (job->temp_dir) (void)rubraview_pal_fs_delete_tree(cstr(job->temp_dir));   /* it never took it over */
            }
            handled++;
        } else {
            ++j;
            continue;
        }
        rubraview_put_t put = job->put;
        job->put = (rubraview_put_t){ 0 };
        if (put.count) put_ended(app, &put, job->items, job->nitems, job->broken && !job->ended);
        job_free(job);
        g_jobs[j] = g_jobs[--g_njobs];
        if (put.folder > 0) filejob_classify_said(app, put.moving);
        rubraview_put_free(&put);
    }
    /* RV-289.3: how far each job is shows in its own window, not on a card here */
    return handled;
}

/* At the end of the viewer: the jobs go on in their own processes; only our ends of their pipes are let go. */
void filejob_shutdown(app_state_t *app) {
    clashwin_close(app);
    archwork_clash_shutdown();   /* RV-258: an extraction's questions left unasked */
    double grace = 3.0;   /* a job just started: its START handed over first */
    if (g_puts.count > 0) {   /* RV-415: what was asked for and still waits is done all the same: a job for each folder */
        rubraview_putqueue_join(&g_puts);
        while (put_start_next(app)) grace = 15.0;
        rubraview_putqueue_free(&g_puts);
    }
    double until = rubraview_pal_time_now_seconds() + grace;
    for (bool waiting = true; waiting && rubraview_pal_time_now_seconds() < until;) {
        waiting = false;
        for (size_t j = 0; j < g_njobs; ++j) {
            fj_job_t *job = g_jobs[j];
            if (job->out.len && !job->broken && !job->ended) { job_io(app, job); waiting = waiting || job->out.len > 0; }
        }
        if (waiting) Sleep(20);
    }
    for (size_t j = 0; j < g_njobs; ++j) job_free(g_jobs[j]);
    g_njobs = 0;
    clashui_rows_free(g_ui.rows, g_ui.nrows);
    g_ui.rows = NULL;
    g_ui.nrows = 0;
}

/* ---- RV-292: an extraction or a compression in a job's process (archwork.c asks and answers; the work is there) ---- */

typedef struct { const rubraview_jobwire_archive_t *a; const proven_u8str_view_t *names; const size_t *only; const uint8_t *rules; } archive_what_t;
static void put_archive_of(fj_job_t *job, app_state_t *app, const void *what) {
    const archive_what_t *w = (const archive_what_t *)what;
    rubraview_jobwire_archive_t a = *w->a;
    a.journal_dir = jobnotes_dir(app);
    a.close_after = close_after_of(app);
    a.close_when_done = close_when_done_of(app);
    a.lang_file = cstr(lang_file_in_use());
    a.ui_font = rubraview_settings_get_text(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("ui_font"));
    rubraview_jobwire_put_archive(&job->out, &a, w->names, w->only, w->rules);
}

int32_t filejob_archive_start(app_state_t *app, const rubraview_jobwire_archive_t *a, const proven_u8str_view_t *names, const size_t *only, const uint8_t *rules) {
    if (g_njobs >= FJ_JOBS) { osd_say(app, TU8("too many copies at once: wait for one to end")); return -1; }
    fj_job_t *job = (fj_job_t *)rubraview_alloc_zero(1, sizeof *job);
    if (!job) return -1;
    job->archive = true;
    job->since = rubraview_pal_fs_bin_now();   /* RV-378: what it recycles is found in the bin by this */
    archive_what_t w = { a, names, only, rules };
    if (!spawn_with(app, job, put_archive_of, &w)) return -1;
    if (!a->quiet) announce(app, job, T("the job's window is being opened..."));   /* RV-372 */
    job->started = rubraview_pal_time_now_seconds();
    job->id = ++g_next_id;
    g_jobs[g_njobs++] = job;
    return job->id;
}

static fj_job_t *by_id(int32_t id) {
    for (size_t j = 0; j < g_njobs; ++j) if (g_jobs[j]->id == id) return g_jobs[j];
    return NULL;
}

/* 0 working (its progress in `*p`), 1 done (its answer's fields in `*fields`), -1 its process went, or none. */
int filejob_archive_state(int32_t id, rubraview_jobwire_progress_t *p, const uint8_t **fields, size_t *len) {
    fj_job_t *job = by_id(id);
    if (!job) return -1;
    if (p) *p = job->progress;
    if (job->ended && job->done_fields) { if (fields) *fields = job->done_fields; if (len) *len = job->done_len; return 1; }
    return job->broken ? -1 : 0;
}

/* RV-378 (R411.12): an archive job's rows as one entry of the undo history, recorded as a copy's are: a folder made a
   new folder, a file made one (to the bin and back), one recycled found in the bin by the job's start, one written over
   gone for good. Called once, when its answer is taken. */
void filejob_archive_record(app_state_t *app, int32_t id) {
    fj_job_t *job = by_id(id);
    if (!job || job->nrows == 0) return;
    uint32_t batch = ++app->undo_batch;
    rubraview_pal_fs_bin_batch(true);   /* RV-379: the bin read once for all of them */
    for (size_t i = 0; i < job->nrows; ++i) {
        proven_u8str_view_t path = cstr(job->rows[i].path);
        int op = rubraview_extract_row_op(job->rows[i].kind);
        if (op == RUBRAVIEW_FHIST_NEW_FOLDER || op == RUBRAVIEW_FHIST_MADE) app_undo_job_step(app, batch, (rubraview_fhist_op_t)op, PROVEN_LIT(""), path, 0, false);
        else if (op == RUBRAVIEW_FHIST_RECYCLE) app_undo_job_step(app, batch, RUBRAVIEW_FHIST_RECYCLE, path, PROVEN_LIT(""), job->since, false);
        else if (op == RUBRAVIEW_FHIST_PURGE) app_undo_job_step(app, batch, RUBRAVIEW_FHIST_PURGE, path, PROVEN_LIT(""), 0, false);
    }
    rubraview_pal_fs_bin_batch(false);
    rubraview_extract_rows_free(job->rows, job->nrows);
    job->rows = NULL;
    job->nrows = job->rows_cap = 0;
}

/* ---- RV-378 (R411.13): a large entry of the undo history undone (redone) in a job's process ---- */

typedef struct { const rubraview_fhist_entry_t *e; bool redo; } undo_what_t;
static void put_undo_of(fj_job_t *job, app_state_t *app, const void *what) {
    (void)app;
    const undo_what_t *w = (const undo_what_t *)what;
    rubraview_jobwire_put_undo(&job->out, &(rubraview_jobwire_undo_t){ .redo = w->redo, .serial = w->e->serial, .count = (uint32_t)w->e->count });
    if (!rubraview_jobwire_put_steps(&job->out, w->e->steps, w->e->count)) job->out.failed = true;
}

int32_t filejob_undo_start(app_state_t *app, const rubraview_fhist_entry_t *e, bool redo) {
    if (!e || e->count == 0 || e->count > UINT32_MAX || g_njobs >= FJ_JOBS) return -1;
    fj_job_t *job = (fj_job_t *)rubraview_alloc_zero(1, sizeof *job);
    if (!job) return -1;
    job->undo = true;
    job->undo_count = (uint32_t)e->count;
    undo_what_t w = { e, redo };
    if (!spawn_with(app, job, put_undo_of, &w)) return -1;
    job->started = rubraview_pal_time_now_seconds();
    job->id = ++g_next_id;
    g_jobs[g_njobs++] = job;
    return job->id;
}

/* 0 working (`*p` how far), 1 done (`*entry` the entry as the job left it, `*d` its answer), -1 its process went. */
int filejob_undo_state(int32_t id, rubraview_jobwire_progress_t *p, rubraview_fhist_entry_t **entry, rubraview_jobwire_undo_done_t *d) {
    fj_job_t *job = by_id(id);
    if (!job || !job->undo) return -1;
    if (p) *p = job->progress;
    if (job->ended) { if (entry) *entry = &job->undo_entry; if (d) *d = job->undo_done; return 1; }
    return job->broken ? -1 : 0;
}

void filejob_archive_stop(int32_t id) {
    fj_job_t *job = by_id(id);
    if (!job || job->ended || job->broken) return;
    rubraview_jobwire_begin(&job->out, RUBRAVIEW_JOBWIRE_STOP);
    (void)rubraview_jobwire_finish(&job->out);
}

/* Let go: the job, if still at work, goes on in its process on its own (the viewer quitting does not stop it). */
void filejob_archive_forget(int32_t id) {
    for (size_t j = 0; j < g_njobs; ++j) {
        if (g_jobs[j]->id != id) continue;
        job_free(g_jobs[j]);
        g_jobs[j] = g_jobs[--g_njobs];
        return;
    }
}
