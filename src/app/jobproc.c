/* RV-289 (owner, 2026-11-15: "이것들은 어떤 독립된 프로세스로 따로 처리하는 것이 바람직하지 않을까요? 메인 창이 죽거나 해도
   그대로 이어서 진행되고, 반대로 이 프로세스가 죽어도 메인 창이 죽지 않게요. 둘 다 외부 창으로"; "작업마다 프로세스";
   "창을 끄면 겹치는 남은 파일들에 대해서는 건너뛰고 안겹치는 파일들은 계속"): a copy or a move in a process of its own,
   `rubraview.exe --file-job <pipe>`. It takes its job from the viewer over the pipe (core jobwire), runs it on a worker
   thread (the steps of filejob.c's worker, one job), asks its clashes in a window of its own (clashui), and says how
   far it is, then every item and the end. A viewer gone does not stop it: what it would have said is dropped.

   Threads: the main one (the pipe's reading, the window, the rows taken over), the worker (the operation, its
   items its alone), the writer (the pipe's writing, so a viewer that hangs never holds the copy). */
#include "app.h"
#include "clashui.h"
#include "packwin.h"
#include "rubraview/fileop.h"
#include "rubraview/jobwire.h"
#include "rubraview/jobnote.h"
#include "rubraview/archive_job.h"
#include "rubraview/arcedit.h"
#include "rubraview/memory.h"

enum { JP_ANSWERS = 1024 };

typedef struct jp_answer { size_t index; bool all; rubraview_fileop_answer_t answer; } jp_answer_t;

static struct {
    SRWLOCK lock;
    HANDLE  wake, worker;
    volatile LONG quit, stop;
    rubraview_fileop_t op;
    _Atomic uint64_t copied;
    bool    prepared, finished, skip_clashes;   /* skip_clashes: the clash window closed unanswered (RV-289.5) */
    bool    recycles;
    bool    for_good;   /* RV-313: what the job removes deleted for good, as the clash window says */
    bool    quiet, quiet_shown;                 /* RV-297: the viewer's file on screen: a window only when it takes long or did not go well */
    double  began;
    jp_answer_t answers[JP_ANSWERS];
    size_t  nanswers;
    /* what the worker shows the main thread */
    clashui_row_t *rows;
    size_t  nrows;
    uint32_t version;
    rubraview_jobwire_progress_t progress;
} J = { .lock = SRWLOCK_INIT };

static uint32_t g_close_after;   /* RV-299: seconds the window stays once the work has ended (0: until closed) */
static double   g_ended_at;      /* when it ended, for that */
/* R400 (owner, 2026-12-02: "작업 창 안에, 체크박스를 두어서 작업 종료 후 창 닫기 옵션 ... 작업 도중에 사용자가 이걸 켜 두면 종료할 때
   창을 자동으로 닫을 수"): its Close when done box, set from Settings and changed in the window; the window closes by
   itself only when the work ended well (g_how 0), as the head says */
static bool     g_close_box;
static int      g_how = -1;

/* ---- the pipe ---- */

static struct {
    HANDLE pipe;
    SRWLOCK lock;
    HANDLE wake, thread;
    rubraview_jobwire_out_t out;     /* written by the main thread, sent by the writer */
    volatile LONG broken, quit;
    uint8_t *in;
    size_t   in_len, in_cap;
} P = { .lock = SRWLOCK_INIT };

static DWORD WINAPI writer(void *arg) {
    (void)arg;
    rubraview_jobwire_out_t mine = {0};
    for (;;) {
        AcquireSRWLockExclusive(&P.lock);
        rubraview_jobwire_out_t swap = P.out;   /* what is queued, taken whole */
        P.out = mine;
        P.out.len = 0; P.out.start = 0;
        mine = swap;
        bool quit = P.quit != 0;
        ReleaseSRWLockExclusive(&P.lock);
        size_t at = 0;
        while (at < mine.len && !P.broken) {
            DWORD wrote = 0;
            DWORD chunk = (DWORD)((mine.len - at) > (1u << 20) ? (1u << 20) : (mine.len - at));
            if (!WriteFile(P.pipe, mine.data + at, chunk, &wrote, NULL) || wrote == 0) { InterlockedExchange(&P.broken, 1); break; }
            at += wrote;
        }
        mine.len = 0; mine.start = 0;
        if (quit) break;
        WaitForSingleObject(P.wake, 200);
    }
    rubraview_jobwire_out_free(&mine);
    return 0;
}

/* A message queued by `put` (it begins and finishes it) — dropped when the viewer is gone. */
static void send_with(void (*put)(rubraview_jobwire_out_t *, const void *), const void *what) {
    if (P.broken) return;
    AcquireSRWLockExclusive(&P.lock);
    put(&P.out, what);
    ReleaseSRWLockExclusive(&P.lock);
    SetEvent(P.wake);
}

static void put_progress(rubraview_jobwire_out_t *o, const void *p) { rubraview_jobwire_put_progress(o, (const rubraview_jobwire_progress_t *)p); }

/* ---- RV-370 (R409, owner, 2026-12-03: "실패한 파일들 어떻게 할지(포기, 다른 위치에 폴더 구조 간직한 채로 쓰기(이동 또는
   복사) 등) 묻고 처리합니다. 다시 또 실패하면 이 과정을 계속 반복"): the rounds of a copy or a move ----
   What every round did is kept here (K); a round that ends with failures asks in the job's window: Try again (the
   same places), Write elsewhere... (a folder chosen, the folders below the job's own kept) or Give up. Only when it
   ends for good does the viewer hear of it: every round's items, once (one undo for them all). */

static struct { rubraview_fileop_item_t *items; size_t count, cap; } K;

/* RV-370 (R409.1): a failure's likely cause, in the reader's words. */
static const char *cause_words(const rubraview_fileop_item_t *it) {
    switch (rubraview_fileop_cause_of(it->error, it->why)) {
        case RUBRAVIEW_FILEOP_CAUSE_IN_USE:    return T("another program has it open (close it, then Try again)");
        case RUBRAVIEW_FILEOP_CAUSE_DENIED:    return T("not allowed there (permissions, or a read-only file or folder)");
        case RUBRAVIEW_FILEOP_CAUSE_READ_ONLY: return T("the drive is write-protected or read-only");
        case RUBRAVIEW_FILEOP_CAUSE_DISK_FULL: return T("the drive is full");
        case RUBRAVIEW_FILEOP_CAUSE_TOO_LONG:  return T("the path is too long for Windows");
        case RUBRAVIEW_FILEOP_CAUSE_BAD_NAME:  return T("a name Windows does not allow there");
        case RUBRAVIEW_FILEOP_CAUSE_GONE:      return T("it is not there any more");
        case RUBRAVIEW_FILEOP_CAUSE_NO_FOLDER: return T("a folder on the way is not there");
        case RUBRAVIEW_FILEOP_CAUSE_NETWORK:   return T("the network place was lost");
        case RUBRAVIEW_FILEOP_CAUSE_NOT_READY: return T("the drive is not ready (removed, or asleep)");
        case RUBRAVIEW_FILEOP_CAUSE_DATA:      return T("the disk could not be read or written (a bad sector?)");
        case RUBRAVIEW_FILEOP_CAUSE_MISMATCH:  return T("the copy did not match its source: the source is kept");
        default: break;
    }
    return it->why && it->why[0] ? it->why : T("Windows refused it");
}

static bool round_failed(const rubraview_fileop_item_t *it) { return it->state == RUBRAVIEW_FILEOP_FAILED && !it->sidecar; }
/* What is asked about and tried again: a failure no failed folder above it brings along. */
static bool round_top(size_t i) { return rubraview_fileop_failed_top(&J.op, i); }

/* Under a folder that failed (to be tried again, bringing it). */
static bool under_failed(const rubraview_fileop_t *op, size_t i) {
    for (int32_t p = op->items[i].parent, hops = 0; p >= 0 && (size_t)p < op->count && hops < 4096; p = op->items[p].parent, ++hops)
        if (op->items[p].state == RUBRAVIEW_FILEOP_FAILED) return true;
    return false;
}

/* A round's items kept: all, or (`failed_too` false) all but the failures to be tried again and what they bring. */
static void kept_take(const rubraview_fileop_t *op, bool failed_too) {
    int32_t *map = op->count ? (int32_t *)rubraview_alloc(op->count * sizeof *map) : NULL;
    if (op->count && !map) return;
    if (K.count + op->count > K.cap) {
        size_t cap = K.cap ? K.cap : 64;
        while (cap < K.count + op->count) cap *= 2;
        rubraview_fileop_item_t *more = (rubraview_fileop_item_t *)rubraview_alloc_zero(cap, sizeof *more);
        if (!more) { rubraview_free(map); return; }
        if (K.count) proven_sys_mem_copy(more, K.items, K.count * sizeof *more);
        rubraview_free(K.items);
        K.items = more;
        K.cap = cap;
    }
    for (size_t i = 0; i < op->count; ++i) {
        const rubraview_fileop_item_t *it = &op->items[i];
        map[i] = -1;
        if (!failed_too && (round_failed(it) || under_failed(op, i))) continue;
        rubraview_fileop_item_t c = *it;
        c.source = rubraview_strdup(it->source ? it->source : "");
        c.target = rubraview_strdup(it->target ? it->target : "");
        c.parent = it->parent >= 0 && (size_t)it->parent < i && map[it->parent] >= 0 ? map[it->parent] : -1;
        if (it->state == RUBRAVIEW_FILEOP_FAILED) c.why = cause_words(it);   /* the viewer's log says the cause */
        map[i] = (int32_t)K.count;
        K.items[K.count++] = c;
    }
    rubraview_free(map);
}

/* Every item, in messages of a few hundred, then the end. */
static void send_items_and_end(bool stopped) {
    if (P.broken) return;
    size_t skipped = 0, failed = 0;
    for (size_t i = 0; i < K.count; ++i) {
        if (K.items[i].state == RUBRAVIEW_FILEOP_SKIPPED) skipped++;
        else if (K.items[i].state == RUBRAVIEW_FILEOP_FAILED) failed++;
    }
    AcquireSRWLockExclusive(&P.lock);
    for (size_t first = 0; first < K.count; first += 400) {
        size_t n = K.count - first < 400 ? K.count - first : 400;
        rubraview_jobwire_begin(&P.out, RUBRAVIEW_JOBWIRE_ITEMS);
        rubraview_jobwire_put_u32(&P.out, (uint32_t)n);
        for (size_t i = first; i < first + n; ++i) {
            const rubraview_fileop_item_t *it = &K.items[i];
            rubraview_jobwire_item_t w = { .source = cstr(it->source), .target = cstr(it->target), .why = cstr(it->why ? it->why : ""),
                                           .did = (uint8_t)it->did, .state = (uint8_t)it->state, .overwrote = it->overwrote, .gone_for_good = it->gone_for_good, .parent = it->parent };
            rubraview_jobwire_put_item(&P.out, &w);
        }
        (void)rubraview_jobwire_finish(&P.out);
    }
    rubraview_jobwire_end_t e = { .moving = J.op.kind == RUBRAVIEW_FILEOP_MOVE, .skipped = skipped, .failed = failed, .stopped = stopped };
    rubraview_jobwire_put_end(&P.out, &e);
    ReleaseSRWLockExclusive(&P.lock);
    SetEvent(P.wake);
}

/* What has come, read without waiting; false when the pipe broke. */
static bool pipe_read_some(void) {
    if (P.broken) return false;
    DWORD avail = 0;
    if (!PeekNamedPipe(P.pipe, NULL, 0, NULL, &avail, NULL)) { InterlockedExchange(&P.broken, 1); return false; }
    if (avail == 0) return true;
    if (P.in_len + avail > P.in_cap) {
        size_t cap = P.in_cap ? P.in_cap : 4096;
        while (cap < P.in_len + avail) cap *= 2;
        uint8_t *more = (uint8_t *)rubraview_realloc((proven_mem_mut_t){ .ptr = (proven_byte_t *)P.in, .size = cap });
        if (!more) return true;
        P.in = more; P.in_cap = cap;
    }
    DWORD got = 0;
    if (!ReadFile(P.pipe, P.in + P.in_len, avail, &got, NULL)) { InterlockedExchange(&P.broken, 1); return false; }
    P.in_len += got;
    return true;
}

/* ---- the worker (filejob.c's, one job) ---- */

/* Under the lock: the counts, and — when the parked ones changed — the parked items as rows. */
static size_t g_parked_sig = (size_t)-1;
static void publish(void) {
    rubraview_fileop_t *op = &J.op;
    uint64_t bd = 0, bt = 0;
    rubraview_fileop_bytes(op, &bd, &bt);
    J.progress = (rubraview_jobwire_progress_t){ .total = op->count, .done = op->done, .failed = op->failed, .skipped = op->skipped,
                                                 .bytes_total = bt, .bytes_done = bd, .clashes = op->parked };
    size_t sig = op->parked * 7u + op->done * 131u + op->skipped * 17u;
    if (sig == g_parked_sig) return;
    g_parked_sig = sig;
    size_t n = op->parked, k = 0;
    clashui_row_t *rows = n ? (clashui_row_t *)rubraview_alloc_zero(n, sizeof *rows) : NULL;
    const rubraview_fileop_fs_t *fs = rubraview_pal_fileop_fs();
    for (size_t i = 0; rows && i < op->count && k < n; ++i) {
        const rubraview_fileop_item_t *it = &op->items[i];
        if (it->state != RUBRAVIEW_FILEOP_PARKED) continue;
        rubraview_fileop_stat_t s = { 0 }, t = { 0 };
        (void)fs->stat(NULL, it->source, &s);
        (void)fs->stat(NULL, it->target, &t);
        rows[k++] = (clashui_row_t){ .owner = 1, .index = i, .source = rubraview_strdup(it->source), .target = rubraview_strdup(it->target),
                                     .ssize = s.size, .tsize = t.size, .smtime = s.mtime, .tmtime = t.mtime, .kind_differs = it->kind_differs,
                                     .keep_coming = true, .keep_there = true };
    }
    clashui_rows_free(J.rows, J.nrows);
    J.rows = rows;
    J.nrows = k;
    J.version++;
}

static DWORD WINAPI worker(void *arg) {
    (void)arg;
    while (!InterlockedCompareExchange(&J.quit, 0, 0)) {
        jp_answer_t answers[JP_ANSWERS];
        AcquireSRWLockExclusive(&J.lock);
        size_t nanswers = J.nanswers;
        proven_sys_mem_copy(answers, J.answers, nanswers * sizeof *answers);
        J.nanswers = 0;
        J.op.same_recycles_copy = J.recycles;
        J.op.deletes_for_good = J.for_good;
        bool skipping = J.skip_clashes;
        bool stop = J.stop != 0;
        bool done = J.finished;
        ReleaseSRWLockExclusive(&J.lock);
        /* RV-380: the answers taken outside the lock: Only the same ones compares every file's bytes, and the window's
           thread takes the lock each pass (it froze while thousands of files, some large, were compared). J.op is the
           worker's alone while it runs; the window reads only what publish() copies under the lock. */
        for (size_t a = 0; a < nanswers; ++a) {
            if (answers[a].all) (void)rubraview_fileop_answer_all(&J.op, answers[a].answer);
            else (void)rubraview_fileop_answer(&J.op, answers[a].index, answers[a].answer);
        }
        if (skipping && J.op.parked) (void)rubraview_fileop_answer_all(&J.op, RUBRAVIEW_FILEOP_ANSWER_SKIP);   /* RV-289.5: from now on too */
        if (nanswers || skipping) {
            AcquireSRWLockExclusive(&J.lock);
            g_parked_sig = (size_t)-1;
            publish();
            ReleaseSRWLockExclusive(&J.lock);
        }
        if (done) break;
        bool more;
        if (stop) { rubraview_fileop_stop(&J.op); more = false; }   /* between items: nothing left half-written */
        else if (!J.prepared) { (void)rubraview_fileop_prepare(&J.op); J.prepared = true; more = true; }
        else more = rubraview_fileop_step(&J.op, 1);   /* one item, so answers and Stop are taken between */
        AcquireSRWLockExclusive(&J.lock);
        if (stop || (J.prepared && rubraview_fileop_finished(&J.op))) J.finished = true;
        publish();
        ReleaseSRWLockExclusive(&J.lock);
        if (!more && !J.finished) WaitForSingleObject(J.wake, 250);   /* only answers can move it on */
    }
    return 0;
}

static void queue_answer(size_t index, bool all, rubraview_fileop_answer_t a) {
    AcquireSRWLockExclusive(&J.lock);
    if (J.nanswers < JP_ANSWERS) J.answers[J.nanswers++] = (jp_answer_t){ .index = index, .all = all, .answer = a };
    ReleaseSRWLockExclusive(&J.lock);
    SetEvent(J.wake);
}

static void ui_answer(void *ctx, const clashui_row_t *row, rubraview_fileop_answer_t a) { (void)ctx; queue_answer(row->index, false, a); }
static void ui_answer_all(void *ctx, rubraview_fileop_answer_t a) { (void)ctx; queue_answer(0, true, a); }
static void ui_closed(void *ctx) {   /* RV-289.5: the clashes left are skipped, and any found later; the rest goes on */
    (void)ctx;
    AcquireSRWLockExclusive(&J.lock);
    J.skip_clashes = true;
    ReleaseSRWLockExclusive(&J.lock);
    SetEvent(J.wake);
}
static void ui_for_good(void *ctx, bool on) {   /* RV-313 */
    (void)ctx;
    AcquireSRWLockExclusive(&J.lock);
    J.for_good = on;
    ReleaseSRWLockExclusive(&J.lock);
}
static void ui_recycle(void *ctx, bool on) {
    (void)ctx;
    AcquireSRWLockExclusive(&J.lock);
    J.recycles = on;
    ReleaseSRWLockExclusive(&J.lock);
}

/* ---- the progress window (RV-289.3, phase C; owner: "그 창을 꺼야 안겹치는 파일들 복사도 끝나고") ----
   What the viewer's card showed, in a window of the job's own: what it does, a bar, the files and bytes, the time
   left, the names waiting. Closed (X, Esc, Stop) while it works: the job stops after the file in hand and the window
   goes. When the job has ended it stays with the summary until closed. */

#define PW_BACK THEMED(SURFACE, 0xFF1B1E23u)
#define PW_TEXT THEMED(TEXT, 0xFFE6E6E6u)
#define PW_DIM  THEMED(TEXT_DIM, 0xFF9AA2ACu)
#define PW_ON   THEMED(ACCENT, 0xFF3E8BF0u)

typedef struct jp_win {
    rubraview_window_t   *window;
    rubraview_renderer_t *renderer;
    bool   open, dirty, moving;
    double px, py;
    rubraview_pal_rect_t button;
    char   head[300], summary[300];
    char   head_run[300];              /* R399: the head while it works, put back when it goes on (a password, older parts) */
    char   into[300];                  /* R399: what it works on, for the head said at the end */
    rubraview_progress_t rate;
    const char *title;                 /* RV-292: the window's title for an archive's work ("" the copy's or move's) */
    const char *yes;                   /* RV-294: a question with the summary (an older split's parts): its button */
    rubraview_pal_rect_t yes_btn;
    bool   yes_pressed;
    /* RV-312 (owner, 2026-11-20: "압축을 풀고 나서, 혹은 파일 이동이나 복사를 끝마치고 나서 ... 메인창 내에 위젯이 떠서 안내하는데,
       이건 창 외부의 별개 프로세스 창에서 처리해야 할 일 ... 해당 위치를 열기 같은 것도 역시 외부 창에서"): where the work went,
       opened from here when it has ended — in Rubraview's open-file screen or in Explorer — and a locked archive's password
       asked here, so the main window keeps its own work */
    char   dest[1100];                 /* the folder ("" none) */
    char   dest_file[1100];            /* a file made there (a new archive), shown selected in Explorer */
    rubraview_pal_rect_t here_btn, explorer_btn;
    rubraview_pal_rect_t box_btn;      /* R400: Close when done */
    bool   here_pressed, explorer_pressed;
    dlgpage_t page;   /* RV-315: scrolls when the window is shorter than what it holds */
    bool   asking_pw;                  /* the archive is locked: the field and its button (`yes`) are up */
    /* RV-370 (R409.2): a round ended with failures: they are listed, and what to do with them asked */
    bool   asking_failed;
    int    failed_pressed;             /* 1 Try again, 2 Write elsewhere..., 3 Give up */
    rubraview_pal_rect_t retry_btn, else_btn;
    rubraview_editctl_t pw_ec;
    char   pw_buf[256], pw_comp[64];
    editbox_view_t pw_view;
    /* R428: real-time & average compression and write speeds */
    bool   show_pack_speed, write_known, have_final_speed;
    int    pack_phase;
    rubraview_progress_t write_rate;
    uint64_t write_from, write_done;
    double final_pack_avg, final_write_avg;
} jp_win_t;

static void pw_draw(jp_win_t *w, const rubraview_jobwire_progress_t *p, bool ended, bool stopping, double now);

static bool pw_show(jp_win_t *w, proven_arena_t *arena, proven_u8str_view_t ui_font, double now) {
    /* RV-372 (R408, owner, 2026-12-03: "작업창이 뜰 때는 메인창이 아니라 그 창이 새로 위로 올라와 포커싱이 되게"): in front
       with the keys (was RV-296/RV-298: the viewer kept them) */
    rubraview_window_config_t config = { .title = w->title ? w->title : w->moving ? T("Rubraview - move") : T("Rubraview - copy"),
                                         .width = 420, .height = w->show_pack_speed ? 248 : 206, .hidden = true };
    w->window = rubraview_pal_window_create(arena, &config);
    if (!w->window) return false;
    int32_t ww = 0, hh = 0;
    rubraview_pal_window_get_size(w->window, &ww, &hh);
    w->renderer = rubraview_pal_render_create(arena, rubraview_pal_window_native_handle(w->window), ww, hh);
    if (!w->renderer) { rubraview_pal_window_destroy(w->window); w->window = NULL; return false; }
    rubraview_font_spec_t face = rubraview_font_spec_parse(ui_font);
    rubraview_pal_render_set_ui_font(w->renderer, face.family, face.weight, face.italic);
    rubraview_progress_begin(&w->rate, now);
    w->open = w->dirty = true;
    pw_draw(w, &(rubraview_jobwire_progress_t){0}, false, false, now);
    rubraview_pal_window_set_visible(w->window, true);
    return true;
}

static void pw_close(jp_win_t *w) {
    if (!w->open) return;
    if (w->renderer) rubraview_pal_render_destroy(w->renderer);
    if (w->window) rubraview_pal_window_destroy(w->window);
    w->renderer = NULL;
    w->window = NULL;
    w->open = false;
}

static void pw_line(rubraview_renderer_t *r, const char *text, int n, rubraview_pal_rect_t at, double size, uint32_t argb) {
    if (n > 0) rubraview_pal_render_draw_text(r, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)text, .size = (size_t)n }, at, size, argb, RUBRAVIEW_TEXT_LEFT);
}

static double pw_wrap(rubraview_renderer_t *r, const char *text, int n, double x, double y, double width, double size, uint32_t argb, double dpi) {
    if (!text || n <= 0 || width <= 1.0) return 0.0;
    proven_u8str_view_t view = { .ptr = (const proven_byte_t *)text, .size = (size_t)n };
    double tw = 0.0, th = 0.0;
    bool ok = rubraview_pal_render_measure_text_wrapped(r, view, size, width, &tw, &th);
    double h = rubraview_progress_wrapped_height(ok ? th : 0.0, ceil(size * 1.35), 2.0 * dpi);
    rubraview_pal_render_draw_text(r, view, (rubraview_pal_rect_t){ x, y, width, h }, size, argb, RUBRAVIEW_TEXT_LEFT);
    return h;
}

typedef struct jp_item {
    const char *text;
    int         len;
    uint32_t    argb;
} jp_item_t;

static double pw_flow(rubraview_renderer_t *r, const jp_item_t *items, size_t n, double x, double y, double width,
                      double size, double col_gap, double row_gap, double dpi) {
    jp_item_t kept[8];
    double widths[8] = {0}, xs[8] = {0};
    uint32_t rows[8] = {0};
    size_t m = 0;
    for (size_t i = 0; i < n && m < 8; ++i) {
        if (!items[i].text || items[i].len <= 0) continue;
        kept[m] = items[i];
        proven_u8str_view_t v = { .ptr = (const proven_byte_t *)items[i].text, .size = (size_t)items[i].len };
        (void)rubraview_pal_render_measure_text(r, v, size, &widths[m]);
        m++;
    }
    if (m == 0) return 0.0;
    (void)rubraview_flow_inline(widths, m, col_gap, width, rows, xs);
    double cy = y, line_h = ceil(size * 1.35) + 2.0 * dpi;
    for (size_t i = 0; i < m; ) {
        size_t end = i;
        while (end < m && rows[end] == rows[i]) ++end;
        if (i > 0) cy += row_gap;
        double rh = line_h;
        if (end - i == 1 && widths[i] > width) {
            rh = pw_wrap(r, kept[i].text, kept[i].len, x, cy, width, size, kept[i].argb, dpi);
        } else {
            for (size_t k = i; k < end; ++k) {
                double bw = fmin(widths[k] + 4.0 * dpi, fmax(1.0, width - xs[k]));
                pw_line(r, kept[k].text, kept[k].len, (rubraview_pal_rect_t){ x + xs[k], cy, bw, line_h }, size, kept[k].argb);
            }
        }
        cy += rh;
        i = end;
    }
    return cy - y;
}

/* RV-370: the window made taller while it asks, so the list and its buttons are seen without scrolling. */
static void pw_grow(jp_win_t *w) {
    int32_t x = 0, y = 0, fw = 0, fh = 0;
    if (!w->open || !rubraview_pal_window_get_frame(w->window, &x, &y, &fw, &fh)) return;
    int32_t want = (int32_t)(380.0 * rubraview_pal_window_dpi_scale(w->window));
    if (fh < want) rubraview_pal_window_set_frame(w->window, x, y, fw, want);
}

/* RV-370: failure `i` of the round just ended (a copy's or a move's, or an extraction's) in two lines; false past the last. */
static bool failed_line(size_t i, char *l1, size_t c1, int *n1, char *l2, size_t c2, int *n2);

static void pw_draw(jp_win_t *w, const rubraview_jobwire_progress_t *p, bool ended, bool stopping, double now) {
    if (!w->open || !w->dirty) return;
    w->dirty = false;
    rubraview_renderer_t *r = w->renderer;
    int32_t ww = 0, hh = 0;
    rubraview_pal_window_get_size(w->window, &ww, &hh);
    /* RV-315 / R429: compact margins, inline-flowing metrics, word-wrapped paths/messages */
    double dpi = rubraview_pal_window_dpi_scale(w->window), pad = 12.0 * dpi;
    double cw = dlgpage_width(&w->page, (double)ww, dpi), width = fmax(80.0 * dpi, cw - 2.0 * pad), sy = w->page.scroll;
    rubraview_pal_render_begin(r, PW_BACK);
    double y = pad - sy;
    y += pw_wrap(r, w->head, (int)proven_cstr_len(w->head), pad, y, width, 14.0 * dpi, PW_TEXT, dpi) + 8.0 * dpi;
    bool bytes = p->bytes_total > 0;
    uint64_t done = bytes ? p->bytes_done : p->done + p->skipped + p->failed, total = bytes ? p->bytes_total : p->total;
    if (ended) { done = total; }
    double f = total ? (double)done / (double)total : 0.0;
    if (f > 1.0) f = 1.0;
    rubraview_pal_rect_t bar = { pad, y, width, 10.0 * dpi };
    rubraview_pal_render_fill_rect(r, bar, THEMED(SURFACE_SUNKEN, 0xFF141414u), bar.height * 0.5);
    if (f > 0.0) rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ bar.x, bar.y, fmax(bar.height, bar.width * f), bar.height }, PW_ON, bar.height * 0.5);
    y += bar.height + 8.0 * dpi;
    char line[400], a[32], b[32];
    int n;
    if (ended) {
        n = (int)proven_cstr_len(w->summary);
        y += pw_wrap(r, w->summary, n, pad, y, width, 12.5 * dpi, PW_TEXT, dpi);
        if (w->show_pack_speed && w->have_final_speed && !w->asking_pw && !w->asking_failed) {
            char ac[32], aw[32];
            (void)rubraview_progress_speed_text(ac, sizeof ac, w->final_pack_avg);
            (void)rubraview_progress_speed_text(aw, sizeof aw, w->final_write_avg);
            y += 4.0 * dpi;
            n = rubraview_fmt(line, sizeof line, T("Average — Compress: {}, Write: {}"), PROVEN_ARG(ac), PROVEN_ARG(aw));
            y += pw_wrap(r, line, n, pad, y, width, 12.0 * dpi, PW_DIM, dpi);
        }
        if (w->asking_failed) {   /* RV-370 (R409.2): each failure, its likely cause, from where to where */
            size_t shown_n = 0, total_failed = 0;
            char second[700];
            int n2 = 0;
            for (size_t i = 0; failed_line(i, line, sizeof line, &n, second, sizeof second, &n2); ++i) {
                total_failed++;
                if (shown_n >= 200) continue;
                shown_n++;
                y += 5.0 * dpi;
                y += pw_wrap(r, line, n, pad, y, width, 12.5 * dpi, THEMED(DANGER, 0xFFF08080u), dpi);
                y += 1.0 * dpi;
                y += pw_wrap(r, second, n2, pad + 10.0 * dpi, y, fmax(60.0 * dpi, width - 10.0 * dpi), 11.5 * dpi, PW_DIM, dpi);
            }
            if (total_failed > shown_n) {
                y += 4.0 * dpi;
                n = rubraview_fmt(line, sizeof line, T("and {} more"), PROVEN_ARG(total_failed - shown_n));
                y += pw_wrap(r, line, n, pad, y, width, 12.0 * dpi, PW_DIM, dpi);
            }
        }
    } else {
        char s_counts[160], s_eta[160], s_comp[128], s_write[128];
        jp_item_t items[4];
        size_t ni = 0;
        (void)rubraview_picker_size_text(a, sizeof a, p->bytes_done);
        (void)rubraview_picker_size_text(b, sizeof b, p->bytes_total);
        int nc = rubraview_fmt(s_counts, sizeof s_counts, T("{} of {} files, {} of {} ({}%)"),
                               PROVEN_ARG(p->done + p->skipped + p->failed), PROVEN_ARG(p->total),
                               PROVEN_ARG(a), PROVEN_ARG(b), PROVEN_ARG(rubraview_progress_percent(done, total)));
        items[ni++] = (jp_item_t){ s_counts, nc, PW_TEXT };
        int ne = stopping ? rubraview_fmt(s_eta, sizeof s_eta, "{}", PROVEN_ARG(T("stopping after the file in hand...")))
                          : (int)time_left_text(s_eta, sizeof s_eta, rubraview_progress_left(&w->rate, done, total, now));
        items[ni++] = (jp_item_t){ s_eta, ne, PW_DIM };
        if (w->show_pack_speed && w->pack_phase == 1) {
            char ic[32], ac[32], iw[32], aw[32];
            double inst_c = w->rate.have_rate ? w->rate.instant_rate : -1.0;
            double avg_c = rubraview_progress_average(&w->rate, done, now);
            (void)rubraview_progress_speed_text(ic, sizeof ic, inst_c);
            (void)rubraview_progress_speed_text(ac, sizeof ac, avg_c);
            int nk = rubraview_fmt(s_comp, sizeof s_comp, T("Compress: {} (avg {})"), PROVEN_ARG(ic), PROVEN_ARG(ac));
            items[ni++] = (jp_item_t){ s_comp, nk, PW_DIM };
            if (w->write_known) {
                double inst_w = w->write_rate.have_rate ? w->write_rate.instant_rate : -1.0;
                double avg_w = rubraview_progress_average(&w->write_rate, w->write_done, now);
                (void)rubraview_progress_speed_text(iw, sizeof iw, inst_w);
                (void)rubraview_progress_speed_text(aw, sizeof aw, avg_w);
                int nw = rubraview_fmt(s_write, sizeof s_write, T("Write: {} (avg {})"), PROVEN_ARG(iw), PROVEN_ARG(aw));
                items[ni++] = (jp_item_t){ s_write, nw, PW_DIM };
            }
        }
        y += pw_flow(r, items, ni, pad, y, width, 12.5 * dpi, 14.0 * dpi, 3.0 * dpi, dpi);
        if (p->clashes > 0) {
            y += 4.0 * dpi;
            n = rubraview_fmt(line, sizeof line, T("{} names already there wait in the other window"), PROVEN_ARG(p->clashes));
            y += pw_wrap(r, line, n, pad, y, width, 12.0 * dpi, PW_DIM, dpi);
        }
    }
    if (ended && w->asking_pw) {   /* RV-312: the password, typed here (hidden) */
        rubraview_pal_rect_t box = { pad, y + 6.0 * dpi, width, 28.0 * dpi };
        rubraview_pal_render_fill_rect(r, box, THEMED(SURFACE_SUNKEN, 0xFF101215u), 3.0 * dpi);
        rubraview_pal_render_stroke_rect(r, box, PW_ON, 1.0, 3.0 * dpi);
        w->pw_view.box = (rubraview_pal_rect_t){ box.x + 6.0 * dpi, box.y + 4.0 * dpi, box.width - 12.0 * dpi, box.height - 8.0 * dpi };
        w->pw_view.size = 14.0 * dpi;
        w->pw_view.secret = true;
        editbox_draw(r, &w->pw_ec, &w->pw_view, proven_u8str_view_from_cstr(w->pw_comp), true, PW_TEXT, dpi);
        y = box.y + box.height;
    }
    w->box_btn = (rubraview_pal_rect_t){0};
    /* the buttons, left to right as read: what the end offers, then Close (Stop while it works) */
    const char *words[4];
    rubraview_pal_rect_t *rects[4], rect[4];
    int kinds[4];   /* 0 plain, 1 the blue one */
    size_t nb = 0;
    w->here_btn = w->explorer_btn = w->yes_btn = w->button = w->retry_btn = w->else_btn = (rubraview_pal_rect_t){0};
    if (ended && w->asking_failed) {   /* RV-370: Try again, Write elsewhere..., then Give up (the Close button) */
        words[nb] = T("Try again"); rects[nb] = &w->retry_btn; kinds[nb++] = 1;
        words[nb] = T("Write elsewhere..."); rects[nb] = &w->else_btn; kinds[nb++] = 0;
    } else if (ended && w->yes) { words[nb] = w->yes; rects[nb] = &w->yes_btn; kinds[nb++] = 1; }   /* RV-294: the question's own button */
    else if (ended && !w->asking_pw && w->dest[0]) {   /* RV-312: where it went */
        words[nb] = T("Show in Explorer"); rects[nb] = &w->explorer_btn; kinds[nb++] = 0;
        words[nb] = T("Open it here"); rects[nb] = &w->here_btn; kinds[nb++] = 1;
    }
    if (!stopping || ended) { words[nb] = ended ? (w->asking_failed ? T("Give up") : T("Close")) : T("Stop"); rects[nb] = &w->button; kinds[nb++] = 0; }
    double bh = 30.0 * dpi, gap = 6.0 * dpi;
    double block = dlgpage_buttons(r, words, nb, pad, cw - pad, 0.0, 12.5 * dpi, 14.0 * dpi, 64.0 * dpi, bh, gap, rect);
    size_t button_rows = 0;
    double buttons_w = 0.0;
    if (nb > 0) {
        button_rows = 1;
        for (size_t i = 1; i < nb; ++i) if (fabs(rect[i].y - rect[i - 1].y) > 0.5) button_rows++;
        if (button_rows == 1) buttons_w = (rect[nb - 1].x + rect[nb - 1].width) - rect[0].x;
    }
    bool show_box = !w->asking_pw && !(ended && w->yes);
    double cb_tw = 0.0, side = 15.0 * dpi, cb_w = 0.0;
    const char *cb_word = NULL;
    if (show_box) {
        cb_word = T("Close when done");
        (void)rubraview_pal_render_measure_text(r, cstr(cb_word), 12.5 * dpi, &cb_tw);
        cb_w = side + 8.0 * dpi + cb_tw + 4.0 * dpi;
    }
    bool inline_foot = show_box && rubraview_progress_footer_inline(cb_w, buttons_w, button_rows, 10.0 * dpi, width);
    double cb_h = show_box && !inline_foot ? 20.0 * dpi : 0.0;
    double cb_gap = show_box && !inline_foot && nb > 0 ? 6.0 * dpi : 0.0;
    double foot_h = inline_foot ? block : cb_h + cb_gap + block;
    double foot = fmax(y + sy + 10.0 * dpi, (double)hh - pad - foot_h);   /* at the foot when there is room, else after the rest */
    if (show_box) {
        double by = inline_foot ? foot - sy + (bh - side) * 0.5 : foot - sy + 2.0 * dpi;
        rubraview_pal_rect_t sq = { pad, by, side, side };
        w->box_btn = (rubraview_pal_rect_t){ pad - 4.0 * dpi, by - 5.0 * dpi, side + 14.0 * dpi + cb_tw, side + 10.0 * dpi };
        rubraview_pal_render_fill_rect(r, sq, g_close_box ? PW_ON : THEMED(SURFACE_SUNKEN, 0xFF141414u), 3.0 * dpi);
        rubraview_pal_render_stroke_rect(r, sq, pal_rect_has(w->box_btn, w->px, w->py) ? PW_TEXT : THEMED(BORDER, 0xFF4A525Cu), 1.0, 3.0 * dpi);
        if (g_close_box) rubraview_pal_render_draw_text(r, PROVEN_LIT("\xE2\x9C\x93"), sq, 12.5 * dpi, PW_TEXT, RUBRAVIEW_TEXT_CENTER);
        pw_line(r, cb_word, (int)proven_cstr_len(cb_word), (rubraview_pal_rect_t){ pad + side + 8.0 * dpi, by - 3.0 * dpi, cb_tw + 6.0 * dpi, side + 6.0 * dpi }, 12.5 * dpi, PW_TEXT);
    }
    double btn_top = foot + (inline_foot ? 0.0 : cb_h + cb_gap);
    for (size_t i = 0; i < nb; ++i) {
        rubraview_pal_rect_t bt = { rect[i].x, rect[i].y + btn_top - sy, rect[i].width, rect[i].height };
        *rects[i] = bt;
        bool on = pal_rect_has(bt, w->px, w->py);
        rubraview_pal_render_fill_rect(r, bt, kinds[i] ? (on ? THEMED(ACCENT_HOVER, 0xFF4F9CF7u) : PW_ON) : (on ? THEMED(HOVER, 0x50FFFFFFu) : THEMED(SURFACE_RAISED, 0xFF2A2F36u)), 4.0 * dpi);
        if (!kinds[i]) rubraview_pal_render_stroke_rect(r, bt, THEMED(BORDER, 0xFF4A525Cu), 1.0, 4.0 * dpi);
        rubraview_pal_render_draw_text(r, cstr(words[i]), bt, 12.5 * dpi, kinds[i] ? THEMED(TEXT_ON_ACCENT, 0xFFE6E6E6u) : PW_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
    if (dlgpage_end(&w->page, r, (double)ww, (double)hh, foot + foot_h + pad, w->px, w->py, dpi)) w->dirty = true;
    if (!rubraview_pal_render_end(r)) w->dirty = true;
}

/* RV-312: Open it here — the folder in the open-file screen of the viewer that is open (`--browse`, handed over as
   Explorer's verbs are); Show in Explorer — Windows' own, a new archive selected. */
static void pw_where_went(jp_win_t *w, proven_arena_t *arena) {
    if (w->here_pressed) {
        w->here_pressed = false;
        proven_u8str_view_t exe = rubraview_pal_process_executable(arena);
        char line[2400];
        int n = rubraview_fmt(line, sizeof line, "\"{}\" --browse \"{}\"", PROVEN_ARG(exe), PROVEN_ARG(w->dest));
        if (n > 0 && (size_t)n < sizeof line) (void)rubraview_pal_process_start_apart(proven_u8str_view_from_cstr(line));
    }
    if (w->explorer_pressed) {
        w->explorer_pressed = false;
        if (w->dest_file[0]) (void)rubraview_pal_shell_reveal(cstr(w->dest_file));
        else (void)rubraview_pal_shell_open_folder(cstr(w->dest), false);
    }
}

/* Its messages: true when it was closed (X, Esc, its button). */
static bool pw_pump(jp_win_t *w) {
    bool closed = false;
    rubraview_window_event_t event;
    while (w->open && rubraview_pal_window_poll_event(w->window, &event)) {
        switch (event.kind) {
            case RUBRAVIEW_WINDOW_EVENT_CLOSE: closed = true; break;
            case RUBRAVIEW_WINDOW_EVENT_RESIZE: rubraview_pal_render_resize(w->renderer, event.resize.width, event.resize.height); w->dirty = true; break;
            case RUBRAVIEW_WINDOW_EVENT_PAINT: w->dirty = true; break;
            case RUBRAVIEW_WINDOW_EVENT_MOUSE_MOVE: w->px = event.mouse.x; w->py = event.mouse.y; (void)dlgpage_held(&w->page, w->px, w->py); w->dirty = true; break;
            case RUBRAVIEW_WINDOW_EVENT_MOUSE_WHEEL: if (dlgpage_wheel(&w->page, event.mouse.wheel_delta, rubraview_pal_window_dpi_scale(w->window))) w->dirty = true; break;
            case RUBRAVIEW_WINDOW_EVENT_MOUSE_UP: if (dlgpage_release(&w->page)) w->dirty = true; break;
            case RUBRAVIEW_WINDOW_EVENT_MOUSE_DOWN:
                if (event.mouse.button == RUBRAVIEW_MOUSE_LEFT && dlgpage_press(&w->page, event.mouse.x, event.mouse.y)) { w->dirty = true; break; }   /* RV-315 */
                if (event.mouse.button == RUBRAVIEW_MOUSE_LEFT && w->box_btn.width > 0 && pal_rect_has(w->box_btn, event.mouse.x, event.mouse.y)) g_close_box = !g_close_box;   /* R400 */
                if (event.mouse.button == RUBRAVIEW_MOUSE_LEFT && w->asking_failed && w->retry_btn.width > 0 && pal_rect_has(w->retry_btn, event.mouse.x, event.mouse.y)) w->failed_pressed = 1;
                if (event.mouse.button == RUBRAVIEW_MOUSE_LEFT && w->asking_failed && w->else_btn.width > 0 && pal_rect_has(w->else_btn, event.mouse.x, event.mouse.y)) w->failed_pressed = 2;
                if (event.mouse.button == RUBRAVIEW_MOUSE_LEFT && w->button.width > 0 && pal_rect_has(w->button, event.mouse.x, event.mouse.y)) closed = true;
                if (event.mouse.button == RUBRAVIEW_MOUSE_LEFT && w->yes && pal_rect_has(w->yes_btn, event.mouse.x, event.mouse.y)) w->yes_pressed = true;
                if (event.mouse.button == RUBRAVIEW_MOUSE_LEFT && w->here_btn.width > 0 && pal_rect_has(w->here_btn, event.mouse.x, event.mouse.y)) w->here_pressed = true;
                if (event.mouse.button == RUBRAVIEW_MOUSE_LEFT && w->explorer_btn.width > 0 && pal_rect_has(w->explorer_btn, event.mouse.x, event.mouse.y)) w->explorer_pressed = true;
                if (w->asking_pw && event.mouse.button == RUBRAVIEW_MOUSE_LEFT)
                    (void)editbox_pointer_down(w->renderer, &w->pw_ec, &w->pw_view, event.mouse.x, event.mouse.y, false);
                w->dirty = true;
                break;
            case RUBRAVIEW_WINDOW_EVENT_TEXT:
            case RUBRAVIEW_WINDOW_EVENT_COMPOSITION:
                if (w->asking_pw) {
                    proven_u8str_view_t typed = { .ptr = (const proven_byte_t *)event.text.utf8, .size = event.text.length };
                    if (event.kind == RUBRAVIEW_WINDOW_EVENT_TEXT) { editbox_text(&w->pw_ec, typed, true); w->pw_comp[0] = '\0'; }
                    else (void)rubraview_fmt(w->pw_comp, sizeof w->pw_comp, "{}", PROVEN_ARG(typed));
                    w->dirty = true;
                }
                break;
            case RUBRAVIEW_WINDOW_EVENT_KEY_DOWN:
                if (w->asking_pw) {   /* RV-312: Enter extracts with it, Esc leaves the archive locked */
                    if (key_is(event.key.combo, "Enter")) w->yes_pressed = true;
                    else if (key_is(event.key.combo, "Escape")) closed = true;
                    else (void)editbox_key(w->window, &w->pw_ec, event.key.combo, true);
                    w->dirty = true;
                    break;
                }
                if (w->asking_failed && key_is(event.key.combo, "Enter")) { w->failed_pressed = 1; break; }   /* RV-370: Enter tries again */
                if (key_is(event.key.combo, "Escape") || key_is(event.key.combo, "Enter")) closed = true;
                break;
            default: break;
        }
    }
    return closed;
}

/* The words the viewer says at the end, said here too (its items counted as job_ended counts them). */
static void pw_summary_of(jp_win_t *w, const rubraview_fileop_item_t *items, size_t count) {
    size_t done = 0, replaced = 0, same = 0, skipped = 0, failed = 0;
    for (size_t i = 0; i < count; ++i) {
        const rubraview_fileop_item_t *it = &items[i];
        if (it->sidecar) continue;   /* RV-333: counted with its picture */
        if (it->state == RUBRAVIEW_FILEOP_FAILED) failed++;
        else if (it->state == RUBRAVIEW_FILEOP_SKIPPED) skipped++;
        if (it->did == RUBRAVIEW_FILEOP_DID_COPY || it->did == RUBRAVIEW_FILEOP_DID_MOVE) done++;
        else if (it->did == RUBRAVIEW_FILEOP_DID_RECYCLE_SOURCE || it->did == RUBRAVIEW_FILEOP_DID_DELETE_SOURCE) same++;
        if (it->overwrote) replaced++;
    }
    (void)rubraview_fmt(w->summary, sizeof w->summary,
                        w->moving ? T("{} moved, {} replaced, {} kept as there (the source removed), {} left, {} could not be  (Ctrl+Z takes it back)")
                                  : T("{} copied, {} replaced, {} kept as there (the source removed), {} left, {} could not be  (Ctrl+Z takes it back)"),
                        PROVEN_ARG(done), PROVEN_ARG(replaced), PROVEN_ARG(same), PROVEN_ARG(skipped), PROVEN_ARG(failed));
    w->dirty = true;
}

/* The words the viewer says at the end: every round's (RV-370). */
static void pw_summary(jp_win_t *w) { pw_summary_of(w, K.items, K.count); }

/* ---- RV-292: the note left while the job runs (owner: "프로세스 시작할 때 어떤 로그를 남기고 끝날 때 그걸 지우도록") ---- */

static rubraview_jobnote_t g_note;
static char g_note_path[2048];

static void note_write(void) {
    if (!g_note_path[0]) return;
    char text[4096];
    size_t n = rubraview_jobnote_format(&g_note, text, sizeof text);
    if (n) (void)rubraview_pal_fs_write_file(cstr(g_note_path), (proven_u8str_view_t){ .ptr = (const proven_byte_t *)text, .size = n });
}

static void note_begin(proven_u8str_view_t dir, bool moving, proven_u8str_view_t where, proven_u8str_view_t first, uint64_t count) {
    if (dir.size == 0 || !rubraview_pal_fs_make_dirs(dir)) return;   /* no note can be left: the job runs without one */
    g_note = (rubraview_jobnote_t){ .when = (int64_t)time(NULL), .count = count };
    g_note.pid = rubraview_pal_process_self(&g_note.started);
    (void)rubraview_fmt(g_note.kind, sizeof g_note.kind, "{}", PROVEN_ARG(moving ? "move" : "copy"));
    (void)rubraview_fmt(g_note.where, sizeof g_note.where, "{}", PROVEN_ARG(where));
    (void)rubraview_fmt(g_note.first, sizeof g_note.first, "{}", PROVEN_ARG(first));
    char name[64];
    if (!rubraview_jobnote_name(&g_note, name, sizeof name)) return;
    int k = rubraview_fmt(g_note_path, sizeof g_note_path, "{}\\{}", PROVEN_ARG(dir), PROVEN_ARG(name));
    if (k <= 0 || (size_t)k >= sizeof g_note_path) { g_note_path[0] = '\0'; return; }
    note_write();
}

/* It ended as it should: the note goes. */
static void note_end(void) {
    if (g_note_path[0]) (void)rubraview_pal_fs_delete(cstr(g_note_path));
    g_note_path[0] = '\0';
}

/* ---- RV-292 (owner, 2026-11-15: C — "새 압축 파일 만들기도 그렇게"): an extraction or a compression in this process.
   archwork.c asks everything first (the folder, the password, the Compress box) and sends what to do; the work runs
   here on a thread as it ran there, archive by archive; how it went goes back as ARCHIVE_DONE, the names an
   extraction found taken with it, for the viewer to ask. */

typedef struct jp_park { uint32_t archive; char root[RUBRAVIEW_ARCHIVE_PATH]; rubraview_extract_parked_t p; uint8_t rule; } jp_park_t;   /* rule: RV-380, a failure's, for Try again */

static struct {
    bool on, quiet, step;   /* RV-295: step, a drag's: the window goes by itself when it ended well */
    uint8_t kind;
    char **names;
    size_t n, at;
    char *dest, *inner, *password, *output;
    uint8_t mode;
    size_t *only, only_count;
    uint8_t *rules;
    int32_t codepage;
    rubraview_extract_job_t ex;
    rubraview_compress_job_t pk;
    HANDLE thread;
    volatile LONG done, stop;
    uint32_t written, skipped, failed;
    char last_root[RUBRAVIEW_ARCHIVE_PATH];
    jp_park_t *parked;
    size_t pn, pcap;
    int8_t *pans;                     /* RV-380 (R414.1): each parked name's answer here (-1 not yet) */
    bool asking_names;                /* ... asked in this process's own clashes window */
    bool names_round;                 /* the next run writes the answered ones */
    jp_park_t *fails;                 /* RV-370 (R409.4): the entries that could not be written, every archive's */
    size_t fn, fcap;
    bool retry;                       /* RV-370: the next run is a round again of `fails` */
    char *retry_into;                 /* ... below this folder (NULL: where they were to go) */
    bool asking;                      /* RV-294: the Compress window is open, the work not begun */
    packwin_t pack;
    char *dir;                        /* the sources' folder: a bare name goes there */
    /* RV-292 X2: files into an archive */
    rubraview_arcedit_job_t aj;
    int add_result;
    char made[RUBRAVIEW_ARCHIVE_PATH], backup[RUBRAVIEW_ARCHIVE_PATH];
    char add_why[RUBRAVIEW_LOG_LINE_MAX];   /* RV-395 (R439.5): the swap failed: where the old and the new archive are */
    /* RV-378 (R411.12): every round's rows (what was made, recycled, written over), sent before ARCHIVE_DONE */
    rubraview_extract_row_t *rows;
    size_t rn, rcap;
} A;

/* The new archive written beside the old one, then in its place — the old one kept as name.rvold in the same step
   (ReplaceFileW), or for a conversion the new one under its own free name and the old set to the Recycle Bin. */
static void archive_add(void) {
    size_t n = A.n / 2;
    rubraview_arcedit_add_t *adds = (rubraview_arcedit_add_t *)rubraview_alloc_zero(n ? n : 1, sizeof *adds);
    if (!adds) { A.add_result = RUBRAVIEW_ARCEDIT_NO_MEMORY; return; }
    for (size_t i = 0; i < n; ++i) adds[i] = (rubraview_arcedit_add_t){ .path = A.names[2 * i], .name = A.names[2 * i + 1] };
    A.aj = (rubraview_arcedit_job_t){ .archive_path = A.dest, .codepage = (rubraview_codepage_t)A.codepage, .entries = A.only_count ? A.only : NULL,
                                      .entry_count = A.only_count, .target = (rubraview_arcedit_target_t)A.pk.format, .out_path = A.output, .level = 6 };
    A.add_result = (int)rubraview_arcedit_add_files(&A.aj, adds, n);
    rubraview_free(adds);
    if (A.add_result != RUBRAVIEW_ARCEDIT_OK) { (void)rubraview_pal_fs_delete(cstr(A.output)); return; }
    proven_u8str_view_t archive = cstr(A.dest);
    bool ok;
    if (A.mode == 1) {   /* made a ZIP or a 7z of its own name */
        char name[1024], want[RUBRAVIEW_ARCHIVE_PATH];
        size_t k = rubraview_arcedit_converted_name(rubraview_path_basename(archive), (rubraview_arcedit_target_t)A.pk.format, name, sizeof name);
        int w = k ? rubraview_fmt(want, sizeof want, "{}/{}", PROVEN_ARG(rubraview_path_dirname(archive)), PROVEN_ARG(rubraview_bytes_view(name, (int)k))) : -1;
        ok = w > 0 && rubraview_archive_free_name(cstr(want), rubraview_pal_fs_exists, A.made, sizeof A.made) &&
             rubraview_pal_fs_move(cstr(A.output), cstr(A.made));
        size_t vn = ok ? A.aj.volume_count : 0;
        proven_u8str_view_t *vpaths = (proven_u8str_view_t *)rubraview_alloc_zero(vn ? vn : 1, sizeof *vpaths);
        uint8_t *how = (uint8_t *)rubraview_alloc_zero(vn ? vn : 1, 1);
        for (size_t v = 0; vpaths && v < vn; ++v) vpaths[v] = cstr(A.aj.volumes[v]);
        if (vpaths && how) (void)rubraview_remove_ask_once(vpaths, vn, how, rubraview_pal_fs_has_bin, rubraview_pal_fs_purge_many_asking);   /* RV-403 */
        for (size_t v = 0; v < vn; ++v) if (!how || how[v] == RUBRAVIEW_REMOVE_RECYCLE) (void)rubraview_pal_fs_recycle(cstr(A.aj.volumes[v]));
        rubraview_free(vpaths);
        rubraview_free(how);
        if (!ok) { (void)rubraview_pal_fs_delete(cstr(A.output)); A.add_result = RUBRAVIEW_ARCEDIT_UNWRITABLE; }
    } else {
        /* RV-SAVE-02: unique `.rvold.<n>` backup; never delete A.output or backup on replace failure. */
        rubraview_safesave_fs_t sfs = pagesave_fs();
        rubraview_safesave_opts_t sopts = {
            .mode = RUBRAVIEW_SAFESAVE_ARCHIVE_KEEP_BACKUP,
            .backup_tag = ".rvold.",
            .start_serial = 1,
            .backup_cap = 2048,
        };
        rubraview_safesave_result_t sres;
        rubraview_safesave_replace(&sfs, archive, cstr(A.output), &sopts, &sres);
        ok = sres.replaced;
        if (ok) {
            rubraview_fmt(A.backup, sizeof A.backup, "{}", PROVEN_ARG(cstr(sres.backup_path)));
            rubraview_fmt(A.made, sizeof A.made, "{}", PROVEN_ARG(archive));
        } else {
            A.backup[0] = '\0';
            (void)rubraview_safesave_message(&sres, cstr(A.output), true, false, A.add_why, sizeof A.add_why);
            A.add_result = RUBRAVIEW_ARCEDIT_UNWRITABLE;
        }
    }
}

/* One archive's run taken in: the names taken (to be asked by the viewer) and (RV-370) the entries that failed. */
static void jp_push(jp_park_t **list, size_t *n, size_t *cap, uint32_t archive, const char *root, rubraview_extract_parked_t p, uint8_t rule) {
    if (*n == *cap) {
        size_t more = *cap ? *cap * 2 : 16;
        jp_park_t *grown = (jp_park_t *)rubraview_realloc((proven_mem_mut_t){ .ptr = (proven_byte_t *)*list, .size = more * sizeof *grown });
        if (!grown) { rubraview_free(p.path); return; }
        *list = grown;
        *cap = more;
    }
    jp_park_t *x = &(*list)[(*n)++];
    x->archive = archive;
    rubraview_fmt(x->root, sizeof x->root, "{}", PROVEN_ARG(root));
    x->p = p;
    x->rule = rule;
}

/* RV-380: the rule entry `index` ran by in `ex`, so Try again runs it by the same one (an overwrite recycles again). */
static uint8_t rule_in(const rubraview_extract_job_t *ex, size_t index) {
    if (ex->only && ex->rules)
        for (size_t i = 0; i < ex->only_count; ++i) if (ex->only[i] == index) return ex->rules[i];
    return (uint8_t)ex->exists;
}

/* RV-378: a row kept for the viewer's undo history (`path` taken over, or copied when `copy`). */
static void row_keep(uint8_t kind, char *path, bool copy) {
    char *p = copy ? rubraview_strdup(path) : path;
    if (!p) return;
    if (A.rn == A.rcap) {
        size_t more = A.rcap ? A.rcap * 2 : 64;
        rubraview_extract_row_t *grown = (rubraview_extract_row_t *)rubraview_realloc((proven_mem_mut_t){ .ptr = (proven_byte_t *)A.rows, .size = more * sizeof *grown });
        if (!grown) { rubraview_free(p); return; }
        A.rows = grown;
        A.rcap = more;
    }
    A.rows[A.rn++] = (rubraview_extract_row_t){ .kind = kind, .path = p };
}

static void take_run(rubraview_extract_job_t *ex, uint32_t archive) {
    for (size_t k = 0; k < ex->row_count; ++k) row_keep(ex->rows[k].kind, ex->rows[k].path, false);   /* RV-378 */
    rubraview_free(ex->rows);
    ex->rows = NULL;
    ex->row_count = 0;
    for (size_t k = 0; k < ex->parked_count; ++k) jp_push(&A.parked, &A.pn, &A.pcap, archive, ex->root, ex->parked[k], RUBRAVIEW_EXISTS_PARK);
    for (size_t k = 0; k < ex->failure_count; ++k)
        jp_push(&A.fails, &A.fn, &A.fcap, archive, ex->root, ex->failures[k], rule_in(ex, ex->failures[k].index));
    rubraview_free(ex->parked);
    rubraview_free(ex->failures);
    ex->parked = ex->failures = NULL;
    ex->parked_count = ex->failure_count = 0;
    A.written += ex->written; A.skipped += ex->skipped; A.failed += ex->failed;
    if (ex->root[0]) rubraview_fmt(A.last_root, sizeof A.last_root, "{}", PROVEN_ARG(ex->root));
}

/* RV-380 (R414.1; owner, 2026-12-04: "압축 풀기 창 ... 덮어 쓸 때 묻는 창 ... 진행할 때 창 ... 통합"; answered: one process, one
   window): the names an extraction found taken are asked here, in this process's clashes window, and the answered ones
   written in a second round here: the viewer neither holds them nor starts another job, and either process may end
   without the other losing them. Each row is a parked entry; an answer becomes its rule (Overwrite: RECYCLE, R413). */
static bool g_names_dirty;

static void ar_answer(void *ctx, const clashui_row_t *row, rubraview_fileop_answer_t a) {
    (void)ctx;
    if (A.pans && row->index < A.pn && A.pans[row->index] < 0) { A.pans[row->index] = (int8_t)a; g_names_dirty = true; }
}
static void ar_answer_all(void *ctx, rubraview_fileop_answer_t a) {
    (void)ctx;
    for (size_t k = 0; A.pans && k < A.pn; ++k) if (A.pans[k] < 0) A.pans[k] = (int8_t)a;
    g_names_dirty = true;
}
static void ar_closed(void *ctx) { ar_answer_all(ctx, RUBRAVIEW_FILEOP_ANSWER_SKIP); }   /* closed unanswered: left as they are */

/* The names not answered yet, as rows; 0 when every one is. */
static size_t names_refresh(clashui_t *ui) {
    size_t n = 0;
    for (size_t k = 0; k < A.pn; ++k) if (A.pans[k] < 0) n++;
    clashui_row_t *rows = n ? (clashui_row_t *)rubraview_alloc_zero(n, sizeof *rows) : NULL;
    const rubraview_fileop_fs_t *fs = rubraview_pal_fileop_fs();
    size_t m = 0;
    for (size_t k = 0; rows && k < A.pn; ++k) {
        if (A.pans[k] >= 0) continue;
        const jp_park_t *x = &A.parked[k];
        char coming[RUBRAVIEW_ARCHIVE_PATH * 2];
        (void)rubraview_fmt(coming, sizeof coming, "{}/{}", PROVEN_ARG(cstr(A.names[x->archive])), PROVEN_ARG(rubraview_path_basename(cstr(x->p.path))));
        rubraview_fileop_stat_t t = { 0 };
        (void)fs->stat(NULL, x->p.path, &t);
        rows[m++] = (clashui_row_t){ .owner = 2, .index = k, .source = rubraview_strdup(coming), .target = rubraview_strdup(x->p.path),
                                     .ssize = x->p.size, .tsize = t.size, .smtime = x->p.mtime, .tmtime = t.mtime,
                                     .keep_coming = true, .keep_there = true };
    }
    clashui_set_rows(ui, rows, m);
    return n;
}

/* The answered names, archive by archive and folder by folder, each by its rule; Skip leaves it. */
static void archive_names_round(void) {
    jp_park_t *was = A.parked;
    int8_t *ans = A.pans;
    size_t wn = A.pn;
    A.parked = NULL; A.pans = NULL; A.pn = A.pcap = 0;
    bool *taken = wn ? (bool *)rubraview_alloc_zero(wn, sizeof *taken) : NULL;
    size_t *only = wn ? (size_t *)rubraview_alloc(wn * sizeof *only) : NULL;
    uint8_t *rules = wn ? (uint8_t *)rubraview_alloc(wn) : NULL;
    for (size_t first = 0; taken && only && rules && first < wn; ++first) {
        if (taken[first]) continue;
        size_t m = 0;
        for (size_t k = first; k < wn; ++k) {
            if (taken[k] || was[k].archive != was[first].archive || rubraview_cstr_cmp(was[k].root, was[first].root) != 0) continue;
            taken[k] = true;
            uint8_t rule = (uint8_t)rubraview_extract_rule_for_answer(ans ? ans[k] : -1);
            if (rule == RUBRAVIEW_EXISTS_SKIP) { A.skipped++; continue; }
            only[m] = was[k].p.index;
            rules[m] = rule;
            m++;
        }
        if (!m) continue;
        rubraview_extract_job_t *ex = &A.ex;
        bool stop = A.stop != 0;
        proven_sys_mem_set(ex, 0, sizeof *ex);
        atomic_store(&ex->cancel, stop);
        ex->archive = A.names[was[first].archive];
        ex->dest = was[first].root;
        ex->mode = RUBRAVIEW_EXTRACT_AS_IS;   /* into the folder the first writing went into, the same names */
        ex->exists = RUBRAVIEW_EXISTS_PARK;
        ex->rules = rules;
        ex->password = A.password && A.password[0] ? A.password : NULL;
        ex->only = only;
        ex->only_count = m;
        ex->inner = A.only ? A.inner : NULL;
        ex->codepage = (rubraview_codepage_t)A.codepage;
        ex->record = true;   /* RV-378 */
        rubraview_extract_run(ex);
        take_run(ex, was[first].archive);
        if (ex->result == RUBRAVIEW_ARCHIVE_CANCELLED) break;
    }
    for (size_t k = 0; k < wn; ++k) rubraview_free(was[k].p.path);
    rubraview_free(was); rubraview_free(ans); rubraview_free(taken); rubraview_free(only); rubraview_free(rules);
}

/* RV-370 (R409.3, R409.4): only what failed, archive by archive, into where it was to go or below another folder. */
static void archive_retry(void) {
    jp_park_t *was = A.fails;
    size_t wn = A.fn;
    A.fails = NULL;
    A.fn = A.fcap = 0;
    A.failed = A.failed >= wn ? A.failed - (uint32_t)wn : 0;
    for (uint32_t a = 0; a < A.n; ++a) {
        size_t cnt = 0;
        const char *root = NULL;
        for (size_t k = 0; k < wn; ++k) if (was[k].archive == a) { cnt++; if (!root) root = was[k].root; }
        if (!cnt) continue;
        size_t *only = (size_t *)rubraview_alloc(cnt * sizeof *only);
        if (!only) continue;
        size_t m = 0;
        for (size_t k = 0; k < wn; ++k) if (was[k].archive == a) only[m++] = was[k].p.index;
        /* RV-379, RV-380: each entry tried again by the rule it failed under (an overwrite recycles again), not parked anew */
        uint8_t *rules = (uint8_t *)rubraview_alloc(cnt);
        for (size_t k = 0, j = 0; rules && k < wn; ++k) if (was[k].archive == a) rules[j++] = was[k].rule;
        rubraview_extract_job_t *ex = &A.ex;
        bool stop = A.stop != 0;
        proven_sys_mem_set(ex, 0, sizeof *ex);
        atomic_store(&ex->cancel, stop);
        ex->archive = A.names[a];
        ex->dest = A.retry_into ? A.retry_into : root;
        ex->mode = RUBRAVIEW_EXTRACT_AS_IS;
        ex->exists = RUBRAVIEW_EXISTS_PARK;
        ex->password = A.password && A.password[0] ? A.password : NULL;
        ex->only = only;
        ex->only_count = m;
        ex->rules = rules;
        ex->inner = A.only ? A.inner : NULL;
        ex->codepage = (rubraview_codepage_t)A.codepage;
        ex->record = true;   /* RV-378 */
        rubraview_extract_run(ex);
        take_run(ex, a);
        rubraview_free(rules);
        rubraview_free(only);
        if (ex->result == RUBRAVIEW_ARCHIVE_CANCELLED) break;
    }
    for (size_t k = 0; k < wn; ++k) rubraview_free(was[k].p.path);
    rubraview_free(was);
    A.retry = false;
}

static DWORD WINAPI archive_worker(void *arg) {
    (void)arg;
    if (A.names_round) {   /* RV-380 */
        A.names_round = false;
        archive_names_round();
    } else if (A.retry) {   /* RV-370 */
        archive_retry();
    } else if (A.kind == RUBRAVIEW_JOBWIRE_ADD) {
        archive_add();
    } else if (A.kind == RUBRAVIEW_JOBWIRE_COMPRESS) {
        rubraview_compress_run(&A.pk);
    } else {
        for (; A.at < A.n; ++A.at) {
            char dest[RUBRAVIEW_ARCHIVE_PATH];
            if (A.dest && A.dest[0]) rubraview_fmt(dest, sizeof dest, "{}", PROVEN_ARG(A.dest));
            else {   /* beside the archive */
                rubraview_fmt(dest, sizeof dest, "{}", PROVEN_ARG(A.names[A.at]));
                char *cut = rubraview_cstr_rchr(dest, '\\'), *cut2 = rubraview_cstr_rchr(dest, '/');
                if (cut2 > cut) cut = cut2;
                if (cut) *cut = '\0'; else rubraview_fmt(dest, sizeof dest, ".");
            }
            rubraview_extract_job_t *ex = &A.ex;
            bool stop = atomic_load(&ex->cancel) || A.stop;
            proven_sys_mem_set(ex, 0, sizeof *ex);
            atomic_store(&ex->cancel, stop);
            ex->archive = A.names[A.at];
            ex->dest = dest;
            ex->mode = (rubraview_extract_mode_t)A.mode;
            ex->exists = RUBRAVIEW_EXISTS_PARK;   /* RV-258: a name taken is asked by the viewer, not numbered unasked */
            ex->rules = A.rules;
            ex->password = A.password && A.password[0] ? A.password : NULL;
            ex->only = A.only;
            ex->only_count = A.only_count;
            ex->inner = A.only ? A.inner : NULL;
            ex->codepage = (rubraview_codepage_t)A.codepage;
            ex->record = true;   /* RV-378 */
            rubraview_extract_run(ex);
            take_run(ex, (uint32_t)A.at);
            if (ex->result == RUBRAVIEW_ARCHIVE_CANCELLED || ex->result == RUBRAVIEW_ARCHIVE_PASSWORD_NEEDED ||
                ex->result == RUBRAVIEW_ARCHIVE_PASSWORD_WRONG) break;   /* stopped here: the viewer asks, or lets go */
        }
    }
    InterlockedExchange(&A.done, 1);
    return 0;
}

static char *dup_of(proven_u8str_view_t v) { return rubraview_strndup_view(v); }

static bool start_archive(proven_arena_t *arena, rubraview_jobwire_msg_t *m, clashui_t *ui, rubraview_lang_t *lang, jp_win_t *pw) {
    rubraview_jobwire_archive_t a;
    rubraview_jobwire_get_archive(m, &a);
    if (m->bad || a.count == 0 || (a.kind != RUBRAVIEW_JOBWIRE_EXTRACT && a.kind != RUBRAVIEW_JOBWIRE_COMPRESS && a.kind != RUBRAVIEW_JOBWIRE_ADD)) return false;
    if (a.lang_file.size > 0) {
        proven_u8str_view_t text = rubraview_pal_fs_read_file(arena, a.lang_file, RUBRAVIEW_LANG_MAX_FILE);
        rubraview_lang_stats_t stats;
        if (text.size > 0 && rubraview_lang_load(lang, text, &stats)) rubraview_lang_use(lang);
    }
    theme_load_for_job(arena, rubraview_path_dirname(a.journal_dir));   /* RV-368: the viewer's theme */
    char *face = dup_of(a.ui_font);
    ui->ui_font = face ? proven_u8str_view_from_cstr(face) : PROVEN_LIT("");
    A.on = true;
    A.kind = a.kind;
    A.quiet = a.quiet;
    g_close_after = a.close_after;
    g_close_box = a.close_when_done;
    A.step = a.step;
    A.n = a.count;
    A.names = (char **)rubraview_alloc_zero(a.count, sizeof *A.names);
    if (!A.names) return false;
    A.dest = dup_of(a.dest); A.inner = dup_of(a.inner); A.password = dup_of(a.password); A.output = dup_of(a.output);
    A.mode = a.mode;
    A.codepage = a.codepage;
    for (uint32_t i = 0; i < a.count; ++i) A.names[i] = dup_of(rubraview_jobwire_get_str(m));
    if (a.only_count) {
        A.only = (size_t *)rubraview_alloc_zero(a.only_count, sizeof *A.only);
        if (!A.only) return false;
        for (uint32_t i = 0; i < a.only_count; ++i) A.only[i] = (size_t)rubraview_jobwire_get_u64(m);
        A.only_count = a.only_count;
    }
    if (a.rules_count) {
        A.rules = (uint8_t *)rubraview_alloc_zero(a.rules_count, 1);
        if (!A.rules) return false;
        for (uint32_t i = 0; i < a.rules_count; ++i) A.rules[i] = rubraview_jobwire_get_u8(m);
    }
    if (m->bad) return false;
    if (A.kind == RUBRAVIEW_JOBWIRE_ADD) A.pk.format = (rubraview_pack_format_t)a.format;   /* the arcedit target, kept here */
    if (A.kind == RUBRAVIEW_JOBWIRE_COMPRESS && a.mode == 1) {   /* RV-294: asked here, in a window of this process */
        A.asking = true;
        A.dir = dup_of(a.dest);
        packwin_init(&A.pack, a.output, a.level, (rubraview_pack_method_t)a.method, a.solid_off, a.volume_bytes, a.names_hidden);
        if (A.n == 1) (void)rubraview_fmt(A.pack.what, sizeof A.pack.what, "{}", PROVEN_ARG(rubraview_path_basename(cstr(A.names[0]))));
        else (void)rubraview_fmt(A.pack.what, sizeof A.pack.what, T("{} files and folders"), PROVEN_ARG(A.n));
        if (!packwin_show(&A.pack, arena, ui->ui_font)) return false;
        note_begin(a.journal_dir, false, a.output, proven_u8str_view_from_cstr(A.names[0]), A.n);
        if (g_note_path[0]) { (void)rubraview_fmt(g_note.kind, sizeof g_note.kind, "compress"); note_write(); }
        pw->title = T("Rubraview - compress");
        return true;
    }
    if (A.kind == RUBRAVIEW_JOBWIRE_COMPRESS) {
        pw->show_pack_speed = true;
        A.pk = (rubraview_compress_job_t){ .sources = (const char *const *)A.names, .source_count = A.n, .output = A.output,
                                           .format = (rubraview_pack_format_t)a.format, .level = a.level, .method = (rubraview_pack_method_t)a.method,
                                           .solid_off = a.solid_off, .volume_bytes = a.volume_bytes, .names_hidden = a.names_hidden,
                                           .password = A.password && A.password[0] ? A.password : NULL };
    }
    note_begin(a.journal_dir, false, A.kind == RUBRAVIEW_JOBWIRE_COMPRESS ? a.output : a.dest, proven_u8str_view_from_cstr(A.names[0]),
               A.kind == RUBRAVIEW_JOBWIRE_ADD ? A.n / 2 : A.n);
    if (g_note_path[0]) {   /* what it is, in the note */
        (void)rubraview_fmt(g_note.kind, sizeof g_note.kind, "{}",
                            PROVEN_ARG(A.kind == RUBRAVIEW_JOBWIRE_COMPRESS ? "compress" : A.kind == RUBRAVIEW_JOBWIRE_ADD ? "archive" : "extract"));
        note_write();
    }
    /* R399: the title names the work whatever its state; the head says how it ended */
    pw->title = A.kind == RUBRAVIEW_JOBWIRE_COMPRESS ? T("Rubraview - compress") : A.kind == RUBRAVIEW_JOBWIRE_ADD ? T("Rubraview - add to an archive")
                                                     : T("Rubraview - extract");
    proven_u8str_view_t first = rubraview_path_basename(proven_u8str_view_from_cstr(A.kind == RUBRAVIEW_JOBWIRE_COMPRESS ? A.output
                                                                                    : A.kind == RUBRAVIEW_JOBWIRE_ADD ? A.dest : A.names[0]));
    (void)rubraview_fmt(pw->head, sizeof pw->head, A.kind == RUBRAVIEW_JOBWIRE_COMPRESS ? T("Compressing into {}")
                                                   : A.kind == RUBRAVIEW_JOBWIRE_ADD ? T("Putting files into {}") : T("Extracting {}"), PROVEN_ARG(first));
    (void)rubraview_fmt(pw->into, sizeof pw->into, "{}", PROVEN_ARG(first));
    A.thread = CreateThread(NULL, 0, archive_worker, NULL, 0, NULL);
    return A.thread != NULL;
}

/* RV-294: Compress pressed: the archive's place from the name (a bare one beside the files, ".zip" when it has no
   ending), the choices to the viewer for its settings, the window gone, the work begun. */
static bool pack_begin(jp_win_t *pw, proven_arena_t *arena, proven_u8str_view_t ui_font) {
    packwin_t *p = &A.pack;
    proven_u8str_view_t t = rubraview_textedit_text(&p->field[PACKWIN_NAME].te);
    bool bare = true;
    for (size_t i = 0; i < t.size; ++i) if (t.ptr[i] == '\\' || t.ptr[i] == '/' || t.ptr[i] == ':') bare = false;
    char out[RUBRAVIEW_ARCHIVE_PATH];
    int n = bare ? rubraview_fmt(out, sizeof out, "{}{}{}", PROVEN_ARG(A.dir ? A.dir : ""), PROVEN_ARG(A.dir && A.dir[0] && A.dir[proven_cstr_len(A.dir) - 1] != '\\' ? "\\" : ""), PROVEN_ARG(t))
                 : rubraview_fmt(out, sizeof out, "{}", PROVEN_ARG(t));
    if (n <= 0 || (size_t)n >= sizeof out - 5) return false;
    bool sevenz = packwin_7z(p);
    bool zip_end = n >= 4 && (out[n - 4] == '.' && (out[n - 3] | 0x20) == 'z' && (out[n - 2] | 0x20) == 'i' && (out[n - 1] | 0x20) == 'p');
    if (!sevenz && !zip_end) rubraview_cstr_append(out, sizeof out, ".zip");
    rubraview_free(A.output);
    A.output = rubraview_strdup(out);
    rubraview_free(A.password);
    A.password = rubraview_strndup_view(rubraview_textedit_text(&p->field[PACKWIN_PW].te));
    rubraview_pack_format_t format = sevenz ? RUBRAVIEW_PACK_7Z : RUBRAVIEW_PACK_ZIP;
    A.pk = (rubraview_compress_job_t){ .sources = (const char *const *)A.names, .source_count = A.n, .output = A.output, .format = format,
                                       .level = rubraview_pack_level_of(p->level), .method = packwin_method(p), .solid_off = sevenz && p->solid_off,
                                       .volume_bytes = p->split, .names_hidden = sevenz && p->names_hidden && A.password && A.password[0],
                                       .password = A.password && A.password[0] ? A.password : NULL };
    if (!P.broken) {   /* the choices kept by the viewer (D-266) */
        AcquireSRWLockExclusive(&P.lock);
        rubraview_jobwire_begin(&P.out, RUBRAVIEW_JOBWIRE_PACK_CHOICES);
        rubraview_jobwire_put_u8(&P.out, sevenz);
        rubraview_jobwire_put_i32(&P.out, p->level);
        rubraview_jobwire_put_i32(&P.out, (int32_t)p->method);
        rubraview_jobwire_put_u8(&P.out, p->solid_off);
        rubraview_jobwire_put_u64(&P.out, p->split);
        rubraview_jobwire_put_u8(&P.out, p->names_hidden);
        (void)rubraview_jobwire_finish(&P.out);
        ReleaseSRWLockExclusive(&P.lock);
        SetEvent(P.wake);
    }
    packwin_close(p);
    packwin_free(p);
    A.asking = false;
    if (g_note_path[0]) { (void)rubraview_fmt(g_note.where, sizeof g_note.where, "{}", PROVEN_ARG(A.output)); note_write(); }
    (void)rubraview_fmt(pw->head, sizeof pw->head, T("Compressing into {}"), PROVEN_ARG(rubraview_path_basename(cstr(A.output))));
    (void)rubraview_fmt(pw->into, sizeof pw->into, "{}", PROVEN_ARG(rubraview_path_basename(cstr(A.output))));
    pw->show_pack_speed = true;
    (void)pw_show(pw, arena, ui_font, rubraview_pal_time_now_seconds());
    A.thread = CreateThread(NULL, 0, archive_worker, NULL, 0, NULL);
    return A.thread != NULL;
}

/* How far: the bytes, the files, and in `skipped` the compression's phase, in `failed` the archive it is on. */
static rubraview_jobwire_progress_t archive_progress(void) {
    if (A.kind == RUBRAVIEW_JOBWIRE_ADD)
        return (rubraview_jobwire_progress_t){ .bytes_done = (uint64_t)atomic_load(&A.aj.done), .bytes_total = (uint64_t)atomic_load(&A.aj.total), .total = A.n / 2 };
    if (A.kind == RUBRAVIEW_JOBWIRE_COMPRESS)
        return (rubraview_jobwire_progress_t){ .bytes_done = atomic_load(&A.pk.done), .bytes_total = atomic_load(&A.pk.total),
                                               .done = atomic_load(&A.pk.files_done), .total = atomic_load(&A.pk.files_total),
                                               .skipped = (uint64_t)atomic_load(&A.pk.phase) };
    return (rubraview_jobwire_progress_t){ .bytes_done = atomic_load(&A.ex.done), .bytes_total = atomic_load(&A.ex.total),
                                           .done = atomic_load(&A.ex.files_at), .total = atomic_load(&A.ex.files_total), .failed = A.at };
}

static void archive_send_done(void) {
    rubraview_jobwire_archive_done_t d = { .written = A.written, .skipped = A.skipped, .failed = A.failed, .at = (uint32_t)A.at,
                                           .root = cstr(A.last_root), .parked = (uint32_t)A.pn };
    if (A.kind == RUBRAVIEW_JOBWIRE_ADD) {
        d.result = (uint8_t)A.add_result;
        d.made = cstr(A.made);
        d.set_name = cstr(A.backup);
        d.root = PROVEN_LIT("");
        d.why = cstr(A.add_why);
        d.parked = 0;
    } else if (A.kind == RUBRAVIEW_JOBWIRE_COMPRESS) {
        d.result = (uint8_t)A.pk.result;
        d.why = cstr(A.pk.why);
        d.made = cstr(A.pk.written);
        d.set_name = cstr(A.pk.set_name);
        d.files = A.pk.files;
        d.folders = A.pk.folders;
        d.older_parts = A.pk.older_parts;
        d.root = PROVEN_LIT("");
        d.parked = 0;
    } else {
        d.result = (uint8_t)A.ex.result;
        d.why = cstr(A.ex.why);
    }
    if (A.kind == RUBRAVIEW_JOBWIRE_COMPRESS && A.pk.result == RUBRAVIEW_ARCHIVE_DONE) {   /* RV-378: what was made: each part of a set */
        size_t cap = 1024;
        char (*parts)[RUBRAVIEW_PACK_PART_PATH] = A.pk.set_name[0] ? rubraview_alloc(cap * sizeof *parts) : NULL;
        size_t np = parts ? rubraview_pack_set_parts(A.pk.format, A.pk.set_name, parts, cap) : 0;
        for (size_t i = 0; i < np; ++i) row_keep(RUBRAVIEW_EXTRACT_ROW_FILE, parts[i], true);
        if (np == 0 && A.pk.written[0]) row_keep(RUBRAVIEW_EXTRACT_ROW_FILE, A.pk.written, true);
        rubraview_free(parts);
    }
    if (P.broken) return;
    uint8_t *kinds = A.rn ? (uint8_t *)rubraview_alloc(A.rn) : NULL;
    const char **paths = A.rn ? (const char **)rubraview_alloc(A.rn * sizeof *paths) : NULL;
    for (size_t k = 0; kinds && paths && k < A.rn; ++k) { kinds[k] = A.rows[k].kind; paths[k] = A.rows[k].path; }
    AcquireSRWLockExclusive(&P.lock);
    if (kinds && paths) (void)rubraview_jobwire_put_made(&P.out, kinds, paths, A.rn);   /* RV-378: before the answer, so it is had with it */
    rubraview_jobwire_begin_archive_done(&P.out, &d);
    for (size_t k = 0; k < d.parked; ++k) {
        rubraview_jobwire_put_u32(&P.out, A.parked[k].archive);
        rubraview_jobwire_put_str(&P.out, cstr(A.parked[k].root));
        rubraview_jobwire_put_u64(&P.out, A.parked[k].p.index);
        rubraview_jobwire_put_u64(&P.out, A.parked[k].p.size);
        rubraview_jobwire_put_i64(&P.out, A.parked[k].p.mtime);
        rubraview_jobwire_put_str(&P.out, cstr(A.parked[k].p.path));
    }
    (void)rubraview_jobwire_finish(&P.out);
    ReleaseSRWLockExclusive(&P.lock);
    rubraview_free(kinds);
    rubraview_free(paths);
    SetEvent(P.wake);
}

/* RV-312: the folder a finished archive's work went to, for its window's Open it here and Show in Explorer */
static void archive_dest(jp_win_t *pw) {
    pw->dest[0] = pw->dest_file[0] = '\0';
    const char *file = A.kind == RUBRAVIEW_JOBWIRE_ADD ? (A.add_result == RUBRAVIEW_ARCEDIT_OK ? A.made : "")
                     : A.kind == RUBRAVIEW_JOBWIRE_COMPRESS ? (A.pk.result == RUBRAVIEW_ARCHIVE_DONE ? A.pk.written : "") : "";
    if (file[0]) {
        (void)rubraview_fmt(pw->dest_file, sizeof pw->dest_file, "{}", PROVEN_ARG(file));
        (void)rubraview_fmt(pw->dest, sizeof pw->dest, "{}", PROVEN_ARG(rubraview_path_dirname(cstr(file))));
    } else if (A.kind == RUBRAVIEW_JOBWIRE_EXTRACT && A.written > 0 && A.last_root[0]) {
        (void)rubraview_fmt(pw->dest, sizeof pw->dest, "{}", PROVEN_ARG(A.last_root));
    }
}

/* R399 (owner, 2026-12-02: "압축 풀기나 파일 복사가 끝나면 작업창의 메시지도 완료되었다고 해야 하는데 끝나도 ~하는 중이라고 창이 그대로
   있는 상태로 종료가 됩니다"): the head says how the work ended: done, stopped, or ended with errors. */
static void head_end(jp_win_t *w, const char *done, const char *stopped, const char *errors, int how) {
    if (!w->head_run[0]) proven_sys_mem_copy(w->head_run, w->head, sizeof w->head);
    g_how = how;
    (void)rubraview_fmt(w->head, sizeof w->head, how == 0 ? done : how == 1 ? stopped : errors, PROVEN_ARG(w->into));
    w->dirty = true;
}

/* It goes on (a password typed, older parts recycled): the head of the work again. */
static void head_again(jp_win_t *w) {
    if (w->head_run[0]) proven_sys_mem_copy(w->head, w->head_run, sizeof w->head);
    g_how = -1;
    w->head_run[0] = '\0';
}

static void archive_summary(jp_win_t *pw) {
    archive_dest(pw);
    {
        rubraview_archive_result_t r = A.kind == RUBRAVIEW_JOBWIRE_COMPRESS ? A.pk.result : A.ex.result;
        int how = A.kind == RUBRAVIEW_JOBWIRE_ADD ? (A.add_result == RUBRAVIEW_ARCEDIT_OK ? 0 : 2)
                : r == RUBRAVIEW_ARCHIVE_CANCELLED || A.stop ? 1
                : r == RUBRAVIEW_ARCHIVE_DONE || (r == RUBRAVIEW_ARCHIVE_NOTHING && A.kind == RUBRAVIEW_JOBWIRE_EXTRACT) ? (A.failed ? 2 : 0) : 2;
        if (A.kind == RUBRAVIEW_JOBWIRE_COMPRESS) head_end(pw, T("Compressed into {}"), T("Compressing into {} stopped"), T("Compressing into {} ended with errors"), how);
        else if (A.kind == RUBRAVIEW_JOBWIRE_ADD) head_end(pw, T("Put files into {}"), T("Putting files into {} ended with errors"), T("Putting files into {} ended with errors"), how);
        else head_end(pw, T("Extracted {}"), T("Extracting {} stopped"), T("Extracting {} ended with errors"), how);
        if (A.kind == RUBRAVIEW_JOBWIRE_EXTRACT && how == 0 && A.pn > 0)   /* names already there: the viewer's window asks them, then writes them */
            (void)rubraview_fmt(pw->head, sizeof pw->head, T("Extracted {}; the names already there are asked in their window"), PROVEN_ARG(pw->into));
    }
    if (A.kind == RUBRAVIEW_JOBWIRE_ADD) {
        if (A.add_result == RUBRAVIEW_ARCEDIT_OK)
            (void)rubraview_fmt(pw->summary, sizeof pw->summary, T("{} files put into {}"), PROVEN_ARG(A.n / 2), PROVEN_ARG(rubraview_path_basename(cstr(A.made))));
        else if (A.add_why[0])
            (void)rubraview_fmt(pw->summary, sizeof pw->summary, "{}", PROVEN_ARG(cstr(A.add_why)));
        else
            (void)rubraview_fmt(pw->summary, sizeof pw->summary, T("not put into the archive: {}"), PROVEN_ARG(rubraview_arcedit_result_text((rubraview_arcedit_result_t)A.add_result)));
        pw->dirty = true;
        return;
    }
    rubraview_archive_result_t r = A.kind == RUBRAVIEW_JOBWIRE_COMPRESS ? A.pk.result : A.ex.result;
    const char *why = A.kind == RUBRAVIEW_JOBWIRE_COMPRESS ? A.pk.why : A.ex.why;
    if (A.kind == RUBRAVIEW_JOBWIRE_COMPRESS && r == RUBRAVIEW_ARCHIVE_DONE)
        (void)rubraview_fmt(pw->summary, sizeof pw->summary, T("compressed: {} ({} files, {} folders)"),
                            PROVEN_ARG(rubraview_path_basename(cstr(A.pk.written))), PROVEN_ARG(A.pk.files), PROVEN_ARG(A.pk.folders));
    else if (A.kind == RUBRAVIEW_JOBWIRE_EXTRACT && (r == RUBRAVIEW_ARCHIVE_DONE || r == RUBRAVIEW_ARCHIVE_PARTLY || r == RUBRAVIEW_ARCHIVE_NOTHING))
        (void)rubraview_fmt(pw->summary, sizeof pw->summary, T("extracted {} files into {}"), PROVEN_ARG(A.written),
                            PROVEN_ARG(rubraview_path_basename(cstr(A.last_root))));
    else
        (void)rubraview_fmt(pw->summary, sizeof pw->summary, "{}{}{}", PROVEN_ARG(rubraview_archive_result_text(r)), PROVEN_ARG(why[0] ? "  -  " : ""), PROVEN_ARG(why));
    pw->dirty = true;
}

/* ---- the process ---- */

static bool start_job(proven_arena_t *arena, rubraview_jobwire_msg_t *m, clashui_t *ui, rubraview_lang_t *lang, char **temp_dir, jp_win_t *pw) {
    rubraview_jobwire_start_t st;
    rubraview_jobwire_get_start(m, &st);
    if (m->bad || st.dir.size == 0 || st.count == 0) return false;
    if (st.lang_file.size > 0) {   /* the viewer's language for the windows */
        proven_u8str_view_t text = rubraview_pal_fs_read_file(arena, st.lang_file, RUBRAVIEW_LANG_MAX_FILE);
        rubraview_lang_stats_t stats;
        if (text.size > 0 && rubraview_lang_load(lang, text, &stats)) rubraview_lang_use(lang);
    }
    theme_load_for_job(arena, rubraview_path_dirname(st.journal_dir));   /* RV-368: the viewer's theme */
    char *face = rubraview_strndup_view(st.ui_font);
    ui->ui_font = face ? proven_u8str_view_from_cstr(face) : PROVEN_LIT("");
    pw->moving = st.moving;
    J.quiet = st.quiet;
    g_close_after = st.close_after;
    g_close_box = st.close_when_done;
    J.began = rubraview_pal_time_now_seconds();
    (void)rubraview_fmt(pw->head, sizeof pw->head, st.moving ? T("moving {} into {}") : T("copying {} into {}"),
                        PROVEN_ARG(st.count), PROVEN_ARG(rubraview_path_basename(st.dir)));
    (void)rubraview_fmt(pw->into, sizeof pw->into, "{}", PROVEN_ARG(rubraview_path_basename(st.dir)));
    ui->same_recycles_copy = J.recycles = st.same_recycles_copy;
    *temp_dir = st.temp_dir.size ? rubraview_strndup_view(st.temp_dir) : NULL;
    char *d = rubraview_strndup_view(st.dir);
    if (!d) return false;
    (void)rubraview_fmt(pw->dest, sizeof pw->dest, "{}", PROVEN_ARG(st.dir));   /* RV-312: where they went */
    rubraview_fileop_init(&J.op, st.moving ? RUBRAVIEW_FILEOP_MOVE : RUBRAVIEW_FILEOP_COPY, rubraview_pal_fileop_fs(), d);
    J.op.fs.ctx = (void *)&J.copied;   /* RV-269: the copy says how far it is in the file in hand */
    rubraview_free(d);
    proven_u8str_view_t first = {0};
    for (uint32_t i = 0; i < st.count; ++i) {
        proven_u8str_view_t s = rubraview_jobwire_get_str(m);
        if (i == 0) first = s;
        char *c = rubraview_strndup_view(s);
        if (c && s.size) (void)rubraview_fileop_add(&J.op, c);
        rubraview_free(c);
    }
    if (m->bad) return false;
    note_begin(st.journal_dir, st.moving, st.dir, first, st.count);
    J.wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    J.worker = J.wake ? CreateThread(NULL, 0, worker, NULL, 0, NULL) : NULL;
    return J.worker != NULL;
}

static bool failed_line(size_t i, char *l1, size_t c1, int *n1, char *l2, size_t c2, int *n2) {
    if (A.on) {
        if (i >= A.fn) return false;
        const jp_park_t *x = &A.fails[i];
        *n1 = rubraview_fmt(l1, c1, "{}  -  {}", PROVEN_ARG(rubraview_path_basename(cstr(x->p.path))), PROVEN_ARG(x->p.reason ? x->p.reason : T("it could not be written")));
        *n2 = rubraview_fmt(l2, c2, "{}  ->  {}", PROVEN_ARG(rubraview_path_basename(cstr(x->archive < A.n ? A.names[x->archive] : ""))),
                            PROVEN_ARG(rubraview_path_dirname(cstr(x->p.path))));
        return true;
    }
    size_t k = 0;
    for (size_t j = 0; j < J.op.count; ++j) {
        const rubraview_fileop_item_t *it = &J.op.items[j];
        if (!round_top(j)) continue;
        if (k++ != i) continue;
        *n1 = rubraview_fmt(l1, c1, "{}  -  {}", PROVEN_ARG(rubraview_path_basename(cstr(it->source))), PROVEN_ARG(cause_words(it)));
        *n2 = rubraview_fmt(l2, c2, "{}  ->  {}", PROVEN_ARG(rubraview_path_dirname(cstr(it->source))), PROVEN_ARG(rubraview_path_dirname(cstr(it->target))));
        return true;
    }
    return false;
}

/* RV-370 (R409.2, R409.3): the failures of the round just ended carried out again, into the same places or (`into`)
   below another folder with their folders from the job's own kept; what the round did is kept (K). */
static bool round_again(jp_win_t *pw, const char *into) {
    rubraview_fileop_t next;
    rubraview_fileop_init(&next, J.op.kind, rubraview_pal_fileop_fs(), into ? into : J.op.dir);
    next.fs.ctx = (void *)&J.copied;
    next.same_recycles_copy = J.op.same_recycles_copy;
    next.deletes_for_good = J.op.deletes_for_good;
    char buf[4200];
    for (size_t i = 0; i < J.op.count; ++i) {
        const rubraview_fileop_item_t *it = &J.op.items[i];
        if (!round_top(i)) continue;   /* a failed folder brings what is under it */
        const char *target = it->target;
        if (into && rubraview_fileop_reroot(it->target, J.op.dir, into, buf, sizeof buf)) target = buf;
        (void)rubraview_fileop_add_to(&next, it->source, target);
    }
    kept_take(&J.op, false);
    rubraview_fileop_free(&J.op);
    AcquireSRWLockExclusive(&J.lock);
    J.op = next;
    J.prepared = J.finished = false;
    J.skip_clashes = false;
    J.nanswers = 0;
    J.progress = (rubraview_jobwire_progress_t){0};
    InterlockedExchange(&J.stop, 0);
    g_parked_sig = (size_t)-1;
    ReleaseSRWLockExclusive(&J.lock);
    if (J.worker) CloseHandle(J.worker);
    J.worker = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    pw->asking_failed = false;
    pw->failed_pressed = 0;
    head_again(pw);
    (void)rubraview_fmt(pw->head, sizeof pw->head, pw->moving ? T("moving again: {} files") : T("copying again: {} files"), PROVEN_ARG(J.op.count));
    pw->dirty = true;
    return J.worker != NULL;
}

/* ---- RV-378 (R411.13): an entry of the viewer's undo history undone (redone) here ----
   The viewer sends UNDO and the entry's steps; a thread of ours goes over them with the platform's calls (fhistfs.c),
   the code a press runs; PROGRESS a quarter second apart; at the end the entry as it is now (STEPS) and UNDO_DONE. No
   window: the viewer shows how far it is. It is never stopped halfway: the viewer gone, it still ends the entry. */
static struct {
    bool on;
    rubraview_jobwire_undo_t head;
    rubraview_fhist_entry_t e;
    HANDLE thread;
    _Atomic size_t at;
    rubraview_fhist_result_t result;
    rubraview_fhist_report_t rep;
    volatile LONG done;
    proven_arena_t *arena;
} U;

static DWORD WINAPI undo_worker(void *arg) {
    (void)arg;
    bool com = SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));   /* the Recycle Bin's calls */
    rubraview_fhist_fs_t fs = fhist_fs_platform(U.arena);
    U.result = rubraview_fhist_run(&U.e, U.head.redo, &fs, &U.rep, &U.at);
    if (com) CoUninitialize();
    InterlockedExchange(&U.done, 1);
    return 0;
}

static void undo_send_end(void) {
    if (P.broken) return;
    rubraview_jobwire_undo_done_t d = { .result = (uint8_t)U.result, .state = (uint8_t)U.e.state, .done = U.rep.done, .failed = U.rep.failed,
                                        .renamed = U.rep.renamed, .why = (uint8_t)U.rep.why,
                                        .why_step = U.rep.why_step == SIZE_MAX ? UINT64_MAX : (uint64_t)U.rep.why_step };
    AcquireSRWLockExclusive(&P.lock);
    bool ok = rubraview_jobwire_put_steps(&P.out, U.e.steps, U.e.count);
    if (ok) rubraview_jobwire_put_undo_done(&P.out, &d);   /* without the steps, no answer: the viewer says it was lost */
    ReleaseSRWLockExclusive(&P.lock);
    SetEvent(P.wake);
}

int jobproc_main(const wchar_t *pipe_name) {
    rubraview_pal_window_helper_process();   /* RV-312: its windows never take another launch's request */
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS);
    if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;
    static rubraview_mem_t mem;
    if (!rubraview_mem_init(&mem)) { CoUninitialize(); return 1; }
    proven_arena_t *arena = &mem.persist.arena;

    for (int tries = 0; tries < 50; ++tries) {   /* the viewer made it just before starting us */
        P.pipe = CreateFileW(pipe_name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (P.pipe != INVALID_HANDLE_VALUE) break;
        if (GetLastError() == ERROR_PIPE_BUSY) (void)WaitNamedPipeW(pipe_name, 200); else Sleep(100);
    }
    if (P.pipe == INVALID_HANDLE_VALUE) { rubraview_mem_release(&mem); CoUninitialize(); return 2; }
    P.wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    P.thread = P.wake ? CreateThread(NULL, 0, writer, NULL, 0, NULL) : NULL;

    clashui_t ui = { .answer = ui_answer, .answer_all = ui_answer_all, .closed = ui_closed, .recycle_set = ui_recycle, .for_good_set = ui_for_good, .can_drop = true };
    static jp_win_t pw;
    static rubraview_lang_t lang;
    char *temp_dir = NULL;
    bool started = false, ended = false;
    double began = rubraview_pal_time_now_seconds(), last_progress = 0.0;
    uint32_t seen_version = 0;
    rubraview_jobwire_progress_t sent = { .total = UINT64_MAX }, shown = {0};
    double noted = 0.0;
    int code = 0;

    for (;;) {
        /* the viewer's messages */
        if (pipe_read_some()) {
            size_t at = 0, used = 0;
            rubraview_jobwire_msg_t m;
            int got;
            while ((got = rubraview_jobwire_take(P.in + at, P.in_len - at, &m, &used)) == 1) {
                at += used;
                if (m.type == RUBRAVIEW_JOBWIRE_START && !started) {
                    started = start_job(arena, &m, &ui, &lang, &temp_dir, &pw);
                    if (!started) { code = 3; goto out; }
                    if (!J.quiet) (void)pw_show(&pw, arena, ui.ui_font, rubraview_pal_time_now_seconds());
                } else if (m.type == RUBRAVIEW_JOBWIRE_ARCHIVE && !started) {   /* RV-292 */
                    started = start_archive(arena, &m, &ui, &lang, &pw);
                    if (!started) { code = 3; goto out; }
                    if (!A.quiet && !A.asking) (void)pw_show(&pw, arena, ui.ui_font, rubraview_pal_time_now_seconds());
                } else if (m.type == RUBRAVIEW_JOBWIRE_UNDO && !started && !U.on) {   /* RV-378 */
                    rubraview_jobwire_get_undo(&m, &U.head);
                    if (!rubraview_jobwire_done(&m) || U.head.count == 0) { code = 3; goto out; }
                    U.on = true;
                    U.e.serial = U.head.serial;
                    U.arena = arena;
                } else if (m.type == RUBRAVIEW_JOBWIRE_STEPS && U.on && !started) {
                    if (!rubraview_jobwire_get_steps(&m, &U.e, U.head.count)) { code = 3; goto out; }
                    if (U.e.count == U.head.count) {   /* all here: to work */
                        U.e.state = U.head.redo ? RUBRAVIEW_FHIST_UNDONE : RUBRAVIEW_FHIST_DONE;
                        U.thread = CreateThread(NULL, 0, undo_worker, NULL, 0, NULL);
                        if (!U.thread) { code = 3; goto out; }
                        started = true;
                    }
                } else if (m.type == RUBRAVIEW_JOBWIRE_STOP) {
                    if (pw.asking_failed) pw.failed_pressed = 3;   /* RV-370: stopped from the viewer while asked: given up */
                    InterlockedExchange(&J.stop, 1);
                    if (J.wake) SetEvent(J.wake);
                    InterlockedExchange(&A.stop, 1);   /* RV-292 */
                    atomic_store(&A.ex.cancel, true);
                    atomic_store(&A.pk.cancel, true);
                    atomic_store(&A.aj.cancel, true);
                } else if (m.type == RUBRAVIEW_JOBWIRE_SHOW_CLASHES) {
                    if (ui.nrows) (void)clashui_show(&ui, arena);
                }
            }
            if (got < 0) InterlockedExchange(&P.broken, 1);   /* not our viewer's: no more is read */
            if (at > 0) {
                proven_sys_mem_move(P.in, P.in + at, P.in_len - at);
                P.in_len -= at;
            }
        }
        if (!started) {
            if (P.broken || rubraview_pal_time_now_seconds() - began > (U.on ? 60.0 : 15.0)) { code = 4; goto out; }
            Sleep(20);
            continue;
        }
        if (U.on) {   /* RV-378: an undo: how far, then the entry back */
            double t = rubraview_pal_time_now_seconds();
            bool fin = InterlockedCompareExchange(&U.done, 0, 0) != 0;
            if (t - last_progress > 0.25 || fin) {
                rubraview_jobwire_progress_t now = { .total = U.e.count, .done = atomic_load(&U.at) };
                send_with(put_progress, &now);
                last_progress = t;
            }
            if (fin) {
                WaitForSingleObject(U.thread, INFINITE);
                undo_send_end();
                break;
            }
            Sleep(30);
            continue;
        }
        if (A.on && A.asking) {   /* RV-294: the Compress window, then the work */
            int v = packwin_pump(&A.pack);
            packwin_draw(&A.pack);
            if (v > 0 && !pack_begin(&pw, arena, ui.ui_font)) v = -1;
            if (v < 0) {   /* not compressed: said to the viewer, nothing left behind */
                packwin_close(&A.pack);
                packwin_free(&A.pack);
                A.asking = false;
                A.pk.result = RUBRAVIEW_ARCHIVE_CANCELLED;
                archive_send_done();
                note_end();
                break;
            }
            (void)MsgWaitForMultipleObjects(0, NULL, FALSE, 30, QS_ALLINPUT);
            continue;
        }
        if (A.on) {   /* RV-292: an extraction or a compression */
            double t = rubraview_pal_time_now_seconds();
            bool fin = InterlockedCompareExchange(&A.done, 0, 0) != 0;
            rubraview_jobwire_progress_t now = archive_progress();
            if (t - last_progress > 0.25 || fin) {
                send_with(put_progress, &now);
                last_progress = t;
                if (A.kind == RUBRAVIEW_JOBWIRE_COMPRESS) {
                    int ph = (int)now.skipped;
                    if (ph == 1 && pw.pack_phase != 1) {
                        rubraview_progress_begin(&pw.rate, t);
                        rubraview_progress_begin(&pw.write_rate, t);
                        pw.write_known = rubraview_pal_process_write_bytes(&pw.write_from);
                        pw.write_done = 0;
                        pw.have_final_speed = false;
                    } else if (pw.pack_phase == 1 && ph != 1 && !pw.have_final_speed) {
                        uint64_t cur_w = 0;
                        if (pw.write_known && rubraview_pal_process_write_bytes(&cur_w) && cur_w >= pw.write_from)
                            pw.write_done = cur_w - pw.write_from;
                        uint64_t pack_bytes = shown.bytes_total > 0 ? shown.bytes_total : pw.rate.last_done;
                        pw.final_pack_avg = rubraview_progress_average(&pw.rate, pack_bytes, t);
                        pw.final_write_avg = pw.write_known ? rubraview_progress_average(&pw.write_rate, pw.write_done, t) : -1.0;
                        pw.have_final_speed = pw.final_pack_avg >= 0.0;
                    }
                    pw.pack_phase = ph;
                    rubraview_progress_sample(&pw.rate, now.bytes_done, t);
                    if (ph == 1 && pw.write_known) {
                        uint64_t cur_w = 0;
                        if (rubraview_pal_process_write_bytes(&cur_w)) {
                            pw.write_done = cur_w >= pw.write_from ? cur_w - pw.write_from : 0;
                            rubraview_progress_sample(&pw.write_rate, pw.write_done, t);
                        }
                    }
                } else {
                    rubraview_progress_sample(&pw.rate, now.bytes_done, t);
                }
                shown = now;
                shown.done = now.done; shown.total = now.total; shown.skipped = 0; shown.failed = 0;
                pw.dirty = true;
            }
            if (t - noted > 3.0 && !fin && g_note_path[0]) { g_note.done = now.done; note_write(); noted = t; }
            if (fin && !ended) {
                ended = true;
                g_ended_at = t;
                WaitForSingleObject(A.thread, 5000);
                if (A.kind == RUBRAVIEW_JOBWIRE_COMPRESS && pw.pack_phase == 1 && !pw.have_final_speed) {
                    uint64_t cur_w = 0;
                    if (pw.write_known && rubraview_pal_process_write_bytes(&cur_w) && cur_w >= pw.write_from)
                        pw.write_done = cur_w - pw.write_from;
                    uint64_t pack_bytes = now.bytes_done > 0 ? now.bytes_done : pw.rate.last_done;
                    pw.final_pack_avg = rubraview_progress_average(&pw.rate, pack_bytes, t);
                    pw.final_write_avg = pw.write_known ? rubraview_progress_average(&pw.write_rate, pw.write_done, t) : -1.0;
                    pw.have_final_speed = pw.final_pack_avg >= 0.0;
                }
                if (A.kind == RUBRAVIEW_JOBWIRE_COMPRESS && A.pk.older_parts && A.pk.set_name[0] && !pw.open && !A.quiet)
                    (void)pw_show(&pw, arena, ui.ui_font, t);   /* RV-312: asked here, never in the main window */
                bool locked = A.kind == RUBRAVIEW_JOBWIRE_EXTRACT && !A.quiet &&
                              (A.ex.result == RUBRAVIEW_ARCHIVE_PASSWORD_NEEDED || A.ex.result == RUBRAVIEW_ARCHIVE_PASSWORD_WRONG);
                if (locked && !pw.open) (void)pw_show(&pw, arena, ui.ui_font, t);
                if (locked && pw.open) {   /* RV-312: the password asked here, the main window left alone */
                    (void)rubraview_fmt(pw.summary, sizeof pw.summary,
                                        A.ex.result == RUBRAVIEW_ARCHIVE_PASSWORD_WRONG ? T("wrong password for {}: type it again, then Enter")
                                                                                         : T("{} is locked: type its password, then Enter"),
                                        PROVEN_ARG(rubraview_path_basename(cstr(A.names[A.at < A.n ? A.at : A.n - 1]))));
                    editbox_begin(&pw.pw_ec, pw.pw_buf, sizeof pw.pw_buf, false);
                    pw.pw_comp[0] = '\0';
                    pw.asking_pw = true;
                    pw.yes = T("Extract");
                    rubraview_pal_window_text_input(pw.window, true);
                    rubraview_pal_window_text_ime(pw.window, false);
                    pw.dirty = true;
                } else if (A.kind == RUBRAVIEW_JOBWIRE_COMPRESS && A.pk.older_parts && A.pk.set_name[0] && pw.open) {
                    /* D-267, RV-294: asked here, where the password is: the older set's parts to the Recycle Bin and again */
                    char parts[64][RUBRAVIEW_PACK_PART_PATH];
                    size_t np = rubraview_pack_set_parts(A.pk.format, A.pk.set_name, parts, 64);
                    (void)rubraview_fmt(pw.summary, sizeof pw.summary, T("Parts of an older split {} are in the way ({} files)."),
                                        PROVEN_ARG(rubraview_path_basename(cstr(A.pk.set_name))), PROVEN_ARG(np));
                    pw.yes = T("Recycle them and compress");
                    pw.dirty = true;
                } else if (A.kind == RUBRAVIEW_JOBWIRE_EXTRACT && A.pn > 0 && !A.step && A.stop == 0 &&   /* RV-380: the viewer gone too; RV-381: Explorer's Extract as well */
                           A.ex.result != RUBRAVIEW_ARCHIVE_CANCELLED && (A.pans = (int8_t *)rubraview_alloc(A.pn)) != NULL) {
                    /* RV-380 (R414.1): the names taken, asked here in place of the progress window, then written here */
                    for (size_t k = 0; k < A.pn; ++k) A.pans[k] = -1;
                    ui.answer = ar_answer;
                    ui.answer_all = ar_answer_all;
                    ui.closed = ar_closed;
                    ui.recycle_set = NULL;      /* a copy's choices, not an extraction's */
                    ui.for_good_set = NULL;
                    ui.can_drop = false;
                    ui.extraction = true;
                    A.asking_names = true;
                    g_names_dirty = false;
                    (void)names_refresh(&ui);
                    if (clashui_show(&ui, arena)) { if (pw.open) rubraview_pal_window_set_visible(pw.window, false); }
                    else ar_closed(NULL);   /* no window: left as they are */
                } else if (A.kind == RUBRAVIEW_JOBWIRE_EXTRACT && A.fn > 0 && !A.step && A.stop == 0 && A.ex.result != RUBRAVIEW_ARCHIVE_CANCELLED) {   /* RV-380: the viewer gone too */
                    /* RV-370 (R409.4): the entries that could not be written, asked about here */
                    if (!pw.open) (void)pw_show(&pw, arena, ui.ui_font, t);
                    else rubraview_pal_window_set_visible(pw.window, true);
                    pw.asking_failed = true;
                    pw.failed_pressed = 0;
                    pw_grow(&pw);
                    (void)rubraview_fmt(pw.summary, sizeof pw.summary, T("extracted {} files; {} could not be written"), PROVEN_ARG(A.written), PROVEN_ARG(A.fn));
                    if (!pw.head_run[0]) proven_sys_mem_copy(pw.head_run, pw.head, sizeof pw.head);
                    (void)rubraview_fmt(pw.head, sizeof pw.head, T("{} could not be written: what now?"), PROVEN_ARG(A.fn));
                    g_how = 2;
                    pw.dirty = true;
                } else {
                    archive_send_done();
                    note_end();
                    archive_summary(&pw);
                    if (A.step && A.kind == RUBRAVIEW_JOBWIRE_EXTRACT && A.ex.result == RUBRAVIEW_ARCHIVE_DONE && A.failed == 0 && pw.open)
                        pw_close(&pw);   /* RV-295: the next step's window says the rest */
                }
            }
            if (ended && A.asking_names) {   /* RV-380: the names window; when every name is answered, the second round */
                (void)clashui_pump(&ui);
                clashui_tick(&ui);
                if (A.stop != 0) ar_closed(NULL);   /* stopped from the viewer while asked: left as they are */
                if (g_names_dirty) { g_names_dirty = false; if (names_refresh(&ui) == 0) A.asking_names = false; }
                clashui_draw(&ui);
                if (!A.asking_names) {
                    clashui_close(&ui);
                    size_t to_write = 0;
                    for (size_t k = 0; k < A.pn; ++k) to_write += A.pans[k] != RUBRAVIEW_FILEOP_ANSWER_SKIP;
                    A.names_round = true;
                    InterlockedExchange(&A.done, 0);
                    CloseHandle(A.thread);
                    A.thread = CreateThread(NULL, 0, archive_worker, NULL, 0, NULL);
                    ended = false;
                    head_again(&pw);
                    (void)rubraview_fmt(pw.head, sizeof pw.head, T("writing the answered: {} files"), PROVEN_ARG(to_write));
                    if (pw.open) rubraview_pal_window_set_visible(pw.window, true);
                    pw.dirty = true;
                }
            }
            if (ended && pw.asking_pw && pw.yes_pressed) {   /* RV-312: on with the password, from the archive it stopped at */
                pw.yes_pressed = false;
                proven_u8str_view_t typed = rubraview_textedit_text(&pw.pw_ec.te);
                if (typed.size > 0) {
                    if (A.password) { secure_wipe(rubraview_mem_mut(A.password, proven_cstr_len(A.password))); rubraview_free(A.password); }
                    A.password = rubraview_strndup_view(typed);
                    secure_wipe(rubraview_mem_mut(pw.pw_buf, sizeof pw.pw_buf));
                    pw.asking_pw = false;
                    pw.yes = NULL;
                    rubraview_pal_window_text_input(pw.window, false);
                    InterlockedExchange(&A.done, 0);
                    CloseHandle(A.thread);
                    A.thread = CreateThread(NULL, 0, archive_worker, NULL, 0, NULL);
                    ended = false;
                    head_again(&pw);   /* R399 */
                    pw.dirty = true;
                }
            }
            if (ended) pw_where_went(&pw, arena);
            if (ended && pw.asking_failed && pw.failed_pressed) {   /* RV-370 (R409.3): another round, or the end */
                int pressed = pw.failed_pressed;
                pw.failed_pressed = 0;
                char *into = NULL;
                if (pressed == 2) {
                    rubraview_file_dialog_opts_t o = { .title = T("A folder for the files that could not be written"), .default_dir = A.last_root, .folder_mode = true,
                                                       .parent_window_handle = pw.window ? rubraview_pal_window_native_handle(pw.window) : NULL };
                    rubraview_file_dialog_result_t picked = rubraview_pal_file_dialog_pick_folder(arena, &o);
                    if (picked.accepted && picked.count > 0) into = rubraview_strndup_view(picked.paths[0]);
                    else pressed = 0;   /* cancelled: still asked */
                }
                if (pressed == 1 || pressed == 2) {
                    rubraview_free(A.retry_into);
                    A.retry_into = into;
                    A.retry = true;
                    size_t again = A.fn;
                    InterlockedExchange(&A.done, 0);
                    CloseHandle(A.thread);
                    A.thread = CreateThread(NULL, 0, archive_worker, NULL, 0, NULL);
                    ended = false;
                    pw.asking_failed = false;
                    head_again(&pw);
                    (void)rubraview_fmt(pw.head, sizeof pw.head, T("extracting again: {} files"), PROVEN_ARG(again));
                } else if (pressed == 3) {
                    pw.asking_failed = false;
                    archive_send_done();
                    note_end();
                    archive_summary(&pw);
                    pw_close(&pw);
                }
                pw.dirty = true;
            }
            if (ended && pw.yes && !pw.asking_pw && pw.yes_pressed) {
                char parts[64][RUBRAVIEW_PACK_PART_PATH];
                size_t np = rubraview_pack_set_parts(A.pk.format, A.pk.set_name, parts, 64), gone = 0;
                proven_u8str_view_t paths[64];
                uint8_t how[64];
                for (size_t i = 0; i < np; ++i) paths[i] = cstr(parts[i]);
                (void)rubraview_remove_ask_once(paths, np, how, rubraview_pal_fs_has_bin, rubraview_pal_fs_purge_many_asking);   /* RV-403 */
                for (size_t i = 0; i < np; ++i) {
                    bool purged = how[i] == RUBRAVIEW_REMOVE_GONE, went = purged || (how[i] == RUBRAVIEW_REMOVE_RECYCLE && rubraview_pal_fs_recycle(paths[i]));
                    gone += went ? 1u : 0u;
                    if (went) row_keep(purged || rubraview_pal_fs_recycle_was_delete() ? RUBRAVIEW_EXTRACT_ROW_WRITTEN_OVER : RUBRAVIEW_EXTRACT_ROW_RECYCLED, parts[i], true);   /* RV-378 */
                }
                pw.yes = NULL;
                pw.yes_pressed = false;
                if (gone == np) {   /* again, as it was asked */
                    A.pk.result = RUBRAVIEW_ARCHIVE_DONE;
                    A.pk.why[0] = A.pk.written[0] = '\0';
                    A.pk.older_parts = false;
                    A.pk.files = A.pk.folders = 0;
                    atomic_store(&A.pk.cancel, false);
                    InterlockedExchange(&A.done, 0);
                    CloseHandle(A.thread);
                    A.thread = CreateThread(NULL, 0, archive_worker, NULL, 0, NULL);
                    ended = false;
                    head_again(&pw);   /* R399 */
                } else {
                    (void)rubraview_fmt(A.pk.why, sizeof A.pk.why, "{}", PROVEN_ARG(T("the older parts could not all be moved to the Recycle Bin")));
                    A.pk.older_parts = false;
                    archive_send_done();
                    note_end();
                    archive_summary(&pw);
                }
            }
            if (ended && pw.open && !pw.yes && !pw.asking_pw && g_close_box && g_how == 0 && t - g_ended_at >= (double)g_close_after) pw_close(&pw);   /* RV-299, R400 */
            if (ended && pw.asking_failed && pw.open && pw_pump(&pw)) pw.failed_pressed = 3;   /* RV-370: closed while asked: given up */
            else if (pw_pump(&pw)) {
                if (!ended) { InterlockedExchange(&A.stop, 1); atomic_store(&A.ex.cancel, true); atomic_store(&A.pk.cancel, true); }
                else if (pw.asking_pw) { pw.asking_pw = false; pw.yes = NULL; archive_send_done(); note_end(); }   /* RV-312: left locked */
                else if (pw.yes) { pw.yes = NULL; A.pk.older_parts = false; archive_send_done(); note_end(); }   /* the question left: not compressed */
                pw_close(&pw);
            }
            pw_draw(&pw, &shown, ended, A.stop != 0, t);
            if (ended && !pw.open && !A.asking_names) break;   /* RV-381: Explorer's Extract has no window here while its names are asked */
            (void)MsgWaitForMultipleObjects(0, NULL, FALSE, 40, QS_ALLINPUT);
            continue;
        }
        /* the worker's rows and counts */
        rubraview_jobwire_progress_t now;
        bool finished, skipping;
        AcquireSRWLockExclusive(&J.lock);
        now = J.progress;
        now.bytes_done += atomic_load(&J.copied);
        finished = J.finished;
        skipping = J.skip_clashes;
        if (J.version != seen_version) {
            seen_version = J.version;
            clashui_row_t *rows = J.nrows ? (clashui_row_t *)rubraview_alloc_zero(J.nrows, sizeof *rows) : NULL;
            size_t n = 0;
            for (size_t i = 0; rows && i < J.nrows; ++i) {
                rows[n] = J.rows[i];
                rows[n].source = rubraview_strdup(J.rows[i].source);
                rows[n].target = rubraview_strdup(J.rows[i].target);
                n++;
            }
            bool grew = n > ui.nrows;
            clashui_set_rows(&ui, rows, n);
            if (n == 0) clashui_close(&ui);
            else if (grew && !skipping) (void)clashui_show(&ui, arena);   /* new questions: the window comes */
        }
        ReleaseSRWLockExclusive(&J.lock);
        double t = rubraview_pal_time_now_seconds();
        if (proven_sys_mem_cmp(&now, &sent, sizeof now) != 0 && (t - last_progress > 0.25 || finished)) {
            send_with(put_progress, &now);
            sent = now;
            last_progress = t;
            rubraview_progress_sample(&pw.rate, now.bytes_total ? now.bytes_done : now.done, t);
            pw.dirty = true;
            shown = now;
        }
        if (t - noted > 3.0 && !finished) {   /* RV-292: how far, now and then */
            g_note.done = now.done + now.skipped + now.failed;
            note_write();
            noted = t;
        }
        bool for_good = false, give_up = false;   /* RV-370: the job's end, told to the viewer once; Give up closes the window */
        if (finished && !ended) {
            ended = true;
            g_ended_at = t;
            WaitForSingleObject(J.worker, 5000);
            size_t failed_now = 0;
            for (size_t i = 0; i < J.op.count; ++i) if (round_top(i)) failed_now++;
            if (failed_now && J.stop == 0 && !P.broken) {   /* RV-370 (R409.2): asked what to do with them */
                pw.asking_failed = true;
                pw.failed_pressed = 0;
                pw_grow(&pw);
                pw_summary_of(&pw, J.op.items, J.op.count);
                if (!pw.head_run[0]) proven_sys_mem_copy(pw.head_run, pw.head, sizeof pw.head);
                (void)rubraview_fmt(pw.head, sizeof pw.head, T("{} could not be written: what now?"), PROVEN_ARG(failed_now));
                g_how = 2;
                clashui_close(&ui);
                if (!pw.open) (void)pw_show(&pw, arena, ui.ui_font, t);
                else rubraview_pal_window_set_visible(pw.window, true);
                pw.dirty = true;
            } else for_good = true;
        }
        if (ended && pw.asking_failed && pw.failed_pressed) {   /* RV-370 (R409.3): another round, or the end */
            int pressed = pw.failed_pressed;
            pw.failed_pressed = 0;
            const char *into = NULL;
            if (pressed == 2) {
                rubraview_file_dialog_opts_t o = { .title = T("A folder for the files that could not be written"), .default_dir = J.op.dir, .folder_mode = true,
                                                   .parent_window_handle = pw.window ? rubraview_pal_window_native_handle(pw.window) : NULL };
                rubraview_file_dialog_result_t picked = rubraview_pal_file_dialog_pick_folder(arena, &o);
                if (picked.accepted && picked.count > 0) into = rubraview_strndup_view(picked.paths[0]);
                else pressed = 0;   /* cancelled: still asked */
            }
            if (pressed == 1 || pressed == 2) {
                if (round_again(&pw, into)) { ended = false; sent = (rubraview_jobwire_progress_t){ .total = UINT64_MAX }; }
                else { pw.asking_failed = false; for_good = true; }
            } else if (pressed == 3) { pw.asking_failed = false; for_good = true; give_up = true; }
            rubraview_free((void *)into);
            pw.dirty = true;
        }
        if (for_good) {
            pw.asking_failed = false;
            kept_take(&J.op, true);
            size_t failed_all = 0;
            for (size_t i = 0; i < K.count; ++i) if (K.items[i].state == RUBRAVIEW_FILEOP_FAILED && !K.items[i].sidecar) failed_all++;
            send_items_and_end(J.stop != 0);
            note_end();   /* RV-292: it ended as it should (finished or stopped) */
            if (temp_dir) (void)rubraview_pal_fs_delete_tree(cstr(temp_dir));   /* a page out of an archive, written for the job */
            pw_summary(&pw);
            head_end(&pw, pw.moving ? T("Moved into {}") : T("Copied into {}"), pw.moving ? T("Moving into {} stopped") : T("Copying into {} stopped"),
                     pw.moving ? T("Moving into {} ended with errors") : T("Copying into {} ended with errors"), J.stop ? 1 : failed_all ? 2 : 0);   /* R399 */
            clashui_close(&ui);
            if (J.quiet) {   /* RV-297 (owner, 2026-11-16: "창이 자동으로 닫혀야 ... 메인 창에서 잠시 메시지만"): the viewer says it */
                bool well = failed_all == 0 && J.stop == 0;
                if (well) pw_close(&pw);
                else if (!pw.open) (void)pw_show(&pw, arena, ui.ui_font, t);   /* what went wrong is read here */
            }
        }
        if (J.quiet && !J.quiet_shown && !ended && !pw.open && t - J.began > 1.5) {   /* a long one shows how far it is, once */
            J.quiet_shown = true;
            (void)pw_show(&pw, arena, ui.ui_font, t);
        }
        (void)clashui_pump(&ui);
        clashui_tick(&ui);
        clashui_draw(&ui);
        if (ended && pw.open && g_close_box && g_how == 0 && t - g_ended_at >= (double)g_close_after) pw_close(&pw);   /* RV-299, R400 */
        if (ended) pw_where_went(&pw, arena);   /* RV-312 */
        if (give_up) pw_close(&pw);   /* RV-370 */
        if (pw_pump(&pw)) {   /* closed: while it works, the job stops after the file in hand */
            if (!ended) { InterlockedExchange(&J.stop, 1); SetEvent(J.wake); }
            if (ended && pw.asking_failed) pw.failed_pressed = 3;   /* RV-370: closed while asked: given up (next pass) */
            else pw_close(&pw);
        }
        pw_draw(&pw, &shown, ended, J.stop != 0, t);
        if (ended && !ui.open && !pw.open) break;
        (void)MsgWaitForMultipleObjects(0, NULL, FALSE, 40, QS_ALLINPUT);
    }

out:
    clashui_close(&ui);
    pw_close(&pw);
    if (A.thread) { InterlockedExchange(&A.stop, 1); atomic_store(&A.ex.cancel, true); atomic_store(&A.pk.cancel, true);
                    WaitForSingleObject(A.thread, 10000); CloseHandle(A.thread); }
    InterlockedExchange(&J.quit, 1);
    if (J.wake) SetEvent(J.wake);
    if (J.worker) { WaitForSingleObject(J.worker, 5000); CloseHandle(J.worker); }
    InterlockedExchange(&P.quit, 1);
    if (P.wake) SetEvent(P.wake);
    if (U.thread) { WaitForSingleObject(U.thread, INFINITE); CloseHandle(U.thread); }   /* RV-378: never left halfway */
    if (P.thread) { WaitForSingleObject(P.thread, U.on ? 60000 : 3000); CloseHandle(P.thread); }   /* RV-378: a large entry back */
    rubraview_fhist_entry_free(&U.e);
    CloseHandle(P.pipe);
    rubraview_free(temp_dir);
    rubraview_mem_release(&mem);
    CoUninitialize();
    return code;
}
