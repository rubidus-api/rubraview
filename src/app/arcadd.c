/* RV-260 (owner, 2026-11-08: "zip나 7z 같은 압축이 우리가 가능한 압축파일을 루브라뷰 탐색기에서 열고 그 안의 폴더를 보여주고 있을
   때, 클립보드 붙이기나 드래그 앤 드롭으로 외부 파일이 들어가면 파일 추가 가능하게 해 주세요."; asked: a name already in the archive
   asked in the clashes window; a cut moves (its sources to the Recycle Bin once they are in), a copy and a drop copy; an
   archive that cannot be written as it is asks to become a ZIP or a 7z; D-312).

   Files and folders pasted or dropped while the open-file screen shows a folder inside an archive go into that folder:
   every name checked first against the archive; what clashes with nothing is written at once (one writing of the
   archive, rubraview_arcedit_add_files, in a job's process since RV-292); the names already there wait in the clashes window, and their
   answers are written in a second writing. Each writing puts the new archive in the old one's place and keeps the old
   one as name.rvold for Ctrl+Z (D-89), and the screen lists the folder again. */
#include "app.h"
#include "rubraview/arcedit.h"

enum { AA_PENDING = 0, AA_PARKED, AA_QUEUED, AA_DONE, AA_SKIPPED, AA_SAME, AA_FAILED };

typedef struct aa_item {
    char    *path;       /* on the disk */
    char    *name;       /* its name in the archive, as it will be written */
    uint64_t size;
    int64_t  mtime;
    size_t   existing;   /* the entry with that name, or RUBRAVIEW_ARCHIVE_NO_ITEM */
    uint64_t esize;
    int64_t  emtime;
    int      state;
    rubraview_fileop_answer_t answer;
    bool     compared, same;   /* SAME_ONLY: whether it is the archive's own is known, and is */
    size_t   top;        /* which of the paths given it came from */
} aa_item_t;

typedef struct arcadd {
    char     archive[RUBRAVIEW_ARCHIVE_PATH];
    char     out[RUBRAVIEW_ARCHIVE_PATH];
    char     picker_dir[RUBRAVIEW_ARCHIVE_PATH];
    char     inner[RUBRAVIEW_ARCHIVE_PATH];   /* RV-377: the archive's folder shown, where the pasted go */
    rubraview_codepage_t codepage;
    rubraview_arcedit_target_t target;
    bool     convert, moving;
    aa_item_t *items;
    size_t   count, cap;
    char   **tops;
    size_t   ntops;
    char   **names_taken;  /* the archive's file names, for a free "(2)" */
    size_t   ntaken;
    /* the writing under way: in a job's process (RV-292 X2) */
    int32_t  job;
    bool     running;
    int      result;
    char     why[RUBRAVIEW_LOG_LINE_MAX];   /* RV-395 (R439.5): the swap failed: where the old and the new archive are */
    bool     book;            /* the archive was open as a book: closed for the writing, opened again after */
    size_t   book_page;
    char     opened[RUBRAVIEW_ARCHIVE_PATH];
    bool     same_recycles_copy;
    bool     taken_out, moved; /* the writing takes entries out; their numbers may no longer be those read */
    size_t   added, replaced, same, failed, rounds;
    uint64_t since;          /* RV-376: when it began (the bin's time), to find what the job recycled */
    uint32_t batch;          /* RV-376: the whole paste one entry of the history (R412.4) */
} arcadd_t;

static arcadd_t *g_aa;
static uint32_t  g_aa_version;
static bool      g_aa_reading;         /* R447: what is given and the archive being read: not g_aa yet */
static bool      g_aa_waiting;       /* and what a round needs known of it first */
static bool      g_aa_asking_format;   /* the card: ZIP, 7z or leave it */
static rubraview_pal_rect_t g_aa_btn[3];

uint32_t arcadd_version(void) { return g_aa_version; }
bool arcadd_busy(void) { return g_aa != NULL || g_aa_reading; }

static bool name_same(const char *a, const char *b) {
    for (;; ++a, ++b) {
        char x = (char)rubraview_ascii_tolower((unsigned char)(*a == '\\' ? '/' : *a));
        char y = (char)rubraview_ascii_tolower((unsigned char)(*b == '\\' ? '/' : *b));
        if (x != y) return false;
        if (!x) return true;
    }
}

static void aa_free(arcadd_t *a) {
    if (!a) return;
    for (size_t i = 0; i < a->count; ++i) { rubraview_free(a->items[i].path); rubraview_free(a->items[i].name); }
    for (size_t i = 0; i < a->ntops; ++i) rubraview_free(a->tops[i]);
    for (size_t i = 0; i < a->ntaken; ++i) rubraview_free(a->names_taken[i]);
    rubraview_free(a->items);
    rubraview_free(a->tops);
    rubraview_free(a->names_taken);
    rubraview_free(a);
}

#define AA_ARENA_BYTES (128u * 1024u * 1024u)
#define AA_ARENA_SPARE (64u * 1024u)

static bool push_item(arcadd_t *a, const char *path, const char *name, uint64_t size, int64_t mtime, size_t top) {
    if (a->count == a->cap) {
        size_t cap = a->cap ? a->cap * 2 : 32;
        aa_item_t *grown = (aa_item_t *)rubraview_alloc_zero(cap, sizeof *grown);
        if (!grown) return false;
        if (a->count) proven_sys_mem_copy(grown, a->items, a->count * sizeof *grown);
        rubraview_free(a->items);
        a->items = grown;
        a->cap = cap;
    }
    aa_item_t *it = &a->items[a->count];
    *it = (aa_item_t){ .path = rubraview_strdup(path), .name = rubraview_strdup(name), .size = size, .mtime = mtime,
                       .existing = RUBRAVIEW_ARCHIVE_NO_ITEM, .top = top };
    if (!it->path || !it->name) { rubraview_free(it->path); rubraview_free(it->name); return false; }
    a->count++;
    return true;
}

/* A file, or a folder's files with their places under it, as items. */
/* RV-377 (R412.3): an entry's name is the folder shown, the picked item's own name, and what is under it: nothing above
   the folder it was picked in (core rubraview_paste_entry_name, T641). */
static bool gather(proven_arena_t *arena, atomic_int *stop, atomic_int *found, arcadd_t *a, proven_u8str_view_t path, size_t top, int depth) {
    rubraview_fs_entry_t st;
    if (atomic_load(stop) || depth > 32 || !rubraview_pal_fs_stat(arena, path, &st)) return false;
    char name[2048];
    if (!rubraview_paste_entry_name(cstr(a->inner), cstr(a->tops[top]), path, name, sizeof name)) return false;
    if (!st.is_directory) {
        char p[RUBRAVIEW_ARCHIVE_PATH];
        if (path.size >= sizeof p) return false;
        proven_sys_mem_copy(p, path.ptr, path.size);
        p[path.size] = '\0';
        return push_item(a, p, name, st.size_bytes, st.mtime, top);
    }
    rubraview_fs_listing_t list = rubraview_pal_fs_list_dir_watched(arena, path, stop, found);
    /* a listing cut short is not all of the folder: nothing goes in, as a cut would then take the folder from the disk */
    if (atomic_load(stop) || !proven_is_ok(proven_arena_alloc(arena, AA_ARENA_SPARE).err)) return false;
    bool ok = true;
    for (size_t i = 0; i < list.count && ok; ++i) ok = gather(arena, stop, found, a, list.entries[i].path, top, depth + 1);
    return ok;
}

static bool taken_in_archive(const arcadd_t *a, const char *name, size_t skip_item) {
    for (size_t i = 0; i < a->ntaken; ++i) if (name_same(a->names_taken[i], name)) return true;
    for (size_t i = 0; i < a->count; ++i)
        if (i != skip_item && a->items[i].state != AA_SKIPPED && a->items[i].state != AA_SAME && a->items[i].state != AA_FAILED &&
            a->items[i].answer != RUBRAVIEW_FILEOP_ANSWER_SKIP && name_same(a->items[i].name, name)) return true;
    return false;
}

/* A free "name (2).ext" in the archive for item `i`. */
static bool keep_beside(arcadd_t *a, size_t i) {
    char buf[2048];
    for (unsigned n = 2; n < 100000; ++n) {
        if (!rubraview_fileop_suffix_name(a->items[i].name, false, n, buf, sizeof buf)) return false;
        if (taken_in_archive(a, buf, i)) continue;
        char *named = rubraview_strdup(buf);
        if (!named) return false;
        rubraview_free(a->items[i].name);
        a->items[i].name = named;
        a->items[i].existing = RUBRAVIEW_ARCHIVE_NO_ITEM;
        return true;
    }
    return false;
}

static void aa_round_ended(app_state_t *app);

/* RV-292 X2 (owner, 2026-11-15: C — the whole work apart): a round of writing. Here the same-only answers are decided
   (by unpacking) and the names kept beside one another made free; the writing itself, and the new archive taking the
   old one's place (the old one kept as name.rvold in the same step), are a job's process's, so the viewer gone does not
   leave the archive half done. An archive open as a book is closed first and opened again after. */
static void aa_start_round(app_state_t *app);

/* R447: whether each file answered "only the same ones" is the archive's, by unpacking it, on a thread. */
typedef struct aa_same {
    char archive[RUBRAVIEW_ARCHIVE_PATH];
    rubraview_codepage_t codepage;
    size_t n;
    struct { size_t item, entry; char *path; int same; } *of;
} aa_same_t;

static void same_free(void *ctx) {
    aa_same_t *c = ctx;
    for (size_t i = 0; i < c->n; ++i) rubraview_free(c->of[i].path);
    rubraview_free(c->of);
    rubraview_free(c);
}

static bool same_read(void *ctx, atomic_int *stop, atomic_int *found) {
    aa_same_t *c = ctx;
    for (size_t i = 0; i < c->n && !atomic_load(stop); ++i) {
        c->of[i].same = rubraview_arcedit_entry_same(c->archive, c->codepage, c->of[i].entry, c->of[i].path);
        atomic_fetch_add(found, 1);
    }
    return true;
}

static void same_known(app_state_t *app, void *ctx, rubraview_archive_result_t result, const rubraview_archive_index_t *ix) {
    aa_same_t *c = ctx;
    (void)result; (void)ix;
    g_aa_waiting = false;
    for (size_t i = 0; g_aa && i < c->n; ++i) { g_aa->items[c->of[i].item].compared = true; g_aa->items[c->of[i].item].same = c->of[i].same == 1; }
    same_free(c);
    if (g_aa) aa_start_round(app);
}

/* Given up: which are the same is not known, so those are left out, and their files where they are. */
static void same_given_up(app_state_t *app, const void *ctx) {
    (void)app; (void)ctx;
    g_aa_waiting = false;
    for (size_t i = 0; g_aa && i < g_aa->count; ++i) {
        aa_item_t *it = &g_aa->items[i];
        if (it->state == AA_PENDING && it->answer == RUBRAVIEW_FILEOP_ANSWER_SAME_ONLY && !it->compared) { it->state = AA_FAILED; g_aa->failed++; }
    }
}

/* True: they are being compared, and the round starts after that. */
static bool aa_compare(app_state_t *app) {
    arcadd_t *a = g_aa;
    size_t n = 0;
    for (size_t i = 0; i < a->count; ++i) {
        aa_item_t *it = &a->items[i];
        if (it->state != AA_PENDING || it->answer != RUBRAVIEW_FILEOP_ANSWER_SAME_ONLY || it->compared) continue;
        if (it->existing == RUBRAVIEW_ARCHIVE_NO_ITEM) it->compared = true;
        else n++;
    }
    if (n == 0) return false;
    aa_same_t *c = rubraview_alloc_zero(1, sizeof *c);
    if (c) c->of = rubraview_alloc_zero(n, sizeof *c->of);
    bool ok = c && c->of;
    if (ok) {
        rubraview_fmt(c->archive, sizeof c->archive, "{}", PROVEN_ARG(cstr(a->archive)));
        c->codepage = a->codepage;
        for (size_t i = 0; ok && i < a->count; ++i) {
            const aa_item_t *it = &a->items[i];
            if (it->state != AA_PENDING || it->answer != RUBRAVIEW_FILEOP_ANSWER_SAME_ONLY || it->compared) continue;
            c->of[c->n].item = i;
            c->of[c->n].entry = it->existing;
            ok = (c->of[c->n].path = rubraview_strdup(it->path)) != NULL;
            c->n++;
        }
    }
    if (!ok) { if (c) same_free(c); }
    else g_aa_waiting = arc_fetch(app, &(arc_fetch_t){ .archive = cstr(a->archive), .names = a->codepage, .ctx = c, .first = same_read,
                                                     .took = same_known, .given_up = same_given_up, .gone = same_free });
    if (!g_aa_waiting) same_given_up(app, NULL);   /* no thread to be had */
    return g_aa_waiting;
}

/* A writing that took entries out, or made the archive another format, may have moved the others: what is still to be
   written over is found again by its name, as by the number it had another file could be taken out in its place. The
   clashes window answers every row at once, so none is known to come after such a writing; this is so that none can harm. */
static void entries_again(app_state_t *app, void *ctx, rubraview_archive_result_t result, const rubraview_archive_index_t *ix) {
    (void)ctx;
    g_aa_waiting = false;
    for (size_t i = 0; g_aa && i < g_aa->count; ++i) {
        aa_item_t *it = &g_aa->items[i];
        if (it->state != AA_PENDING && it->state != AA_PARKED) continue;
        if (result != RUBRAVIEW_ARCHIVE_DONE) {   /* what is answered cannot be done; what is still asked, asked on */
            if (it->state == AA_PENDING) { it->state = AA_FAILED; g_aa->failed++; }
            continue;
        }
        if (it->existing == RUBRAVIEW_ARCHIVE_NO_ITEM) continue;
        it->existing = RUBRAVIEW_ARCHIVE_NO_ITEM;
        for (size_t e = 0; e < ix->count && it->existing == RUBRAVIEW_ARCHIVE_NO_ITEM; ++e)
            if (!ix->items[e].is_dir && name_same(it->name, ix->items[e].name)) it->existing = e;
    }
    if (!g_aa || result != RUBRAVIEW_ARCHIVE_DONE) return;
    g_aa->moved = false;
    aa_start_round(app);
}

static void entries_given_up(app_state_t *app, const void *ctx) { (void)ctx; entries_again(app, NULL, RUBRAVIEW_ARCHIVE_CANCELLED, NULL); }

static void aa_start_round(app_state_t *app) {
    if (g_aa->moved) {
        g_aa_waiting = arc_fetch(app, &(arc_fetch_t){ .archive = cstr(g_aa->archive), .names = g_aa->codepage, .entries = true,
                                                      .took = entries_again, .given_up = entries_given_up });
        if (!g_aa_waiting) entries_given_up(app, NULL);
        return;
    }
    if (aa_compare(app)) return;
    arcadd_t *a = g_aa;
    bool any = false;
    for (size_t i = 0; i < a->count; ++i) if (a->items[i].state == AA_PENDING) { a->items[i].state = AA_QUEUED; any = true; }
    if (!any) return;
    a->rounds++;
    size_t n = 0, ngone = 0;
    proven_u8str_view_t *pairs = (proven_u8str_view_t *)rubraview_alloc_zero(2 * a->count + 2, sizeof *pairs);
    size_t *gone = (size_t *)rubraview_alloc_zero(a->count + 1, sizeof *gone);
    if (!pairs || !gone) { rubraview_free(pairs); rubraview_free(gone); a->result = RUBRAVIEW_ARCEDIT_NO_MEMORY; aa_round_ended(app); return; }
    for (size_t i = 0; i < a->count; ++i) {
        aa_item_t *it = &a->items[i];
        if (it->state != AA_QUEUED) continue;
        if (it->answer == RUBRAVIEW_FILEOP_ANSWER_SAME_ONLY) {
            if (it->same) { it->state = AA_SAME; continue; }
            if (!keep_beside(a, i)) { it->state = AA_FAILED; continue; }
        }
        if (it->answer == RUBRAVIEW_FILEOP_ANSWER_OVERWRITE && it->existing != RUBRAVIEW_ARCHIVE_NO_ITEM) gone[ngone++] = it->existing;
        pairs[2 * n] = cstr(it->path);
        pairs[2 * n + 1] = cstr(it->name);
        n++;
    }
    if (n == 0) { rubraview_free(pairs); rubraview_free(gone); a->result = RUBRAVIEW_ARCEDIT_OK; aa_round_ended(app); return; }
    a->taken_out = ngone > 0;
    a->why[0] = '\0';
    rubraview_safesave_fs_t sfs = pagesave_fs();   /* a name not in use: one left by a failed swap is somebody's only copy */
    if (!rubraview_safesave_pick_staging(&sfs, cstr(a->archive), ".rvnew", PROVEN_LIT(""), a->out, sizeof a->out)) {
        rubraview_free(pairs); rubraview_free(gone);
        a->result = RUBRAVIEW_ARCEDIT_UNWRITABLE;
        aa_round_ended(app);
        return;
    }
    proven_u8str_view_t archive = cstr(a->archive);
    a->book = app->source.archive_path.size > 0 &&
              (rubraview_path_same(app->source.archive_path, archive) || rubraview_path_same(rubraview_page_source_first_volume(&app->source), archive));
    if (a->book) {   /* its file must be let go to be replaced */
        a->book_page = current_page_index(app) >= 0 ? (size_t)current_page_index(app) : 0;
        rubraview_fmt(a->opened, sizeof a->opened, "{}", PROVEN_ARG(app->source.archive_path));
        history_remember(app); unload_all_pages(app); source_close(app);
    }
    rubraview_jobwire_archive_t job = { .kind = RUBRAVIEW_JOBWIRE_ADD, .count = (uint32_t)(2 * n), .dest = archive, .output = cstr(a->out),
                                        .format = (uint8_t)a->target, .mode = a->convert ? 1 : 0, .only_count = (uint32_t)ngone,
                                        .codepage = (int32_t)a->codepage, .password = PROVEN_LIT("") };
    a->job = filejob_archive_start(app, &job, pairs, ngone ? gone : NULL, NULL);
    rubraview_free(pairs);
    rubraview_free(gone);
    if (a->job < 0) { a->result = RUBRAVIEW_ARCEDIT_UNWRITABLE; aa_round_ended(app); return; }
    a->running = true;
    osd_say(app, TU8("putting them into the archive..."));
}

/* The writing done (the job swapped the archive): the undo kept, the book opened again, the screen listed again. */
static void aa_take(app_state_t *app, const uint8_t *fields, size_t len) {
    arcadd_t *a = g_aa;
    rubraview_jobwire_msg_t m = { .type = RUBRAVIEW_JOBWIRE_ARCHIVE_DONE, .p = fields, .left = len };
    rubraview_jobwire_archive_done_t d;
    rubraview_jobwire_get_archive_done(&m, &d);
    a->result = m.bad ? RUBRAVIEW_ARCEDIT_UNWRITABLE : (int)d.result;
    rubraview_fmt(a->why, sizeof a->why, "{}", PROVEN_ARG(m.bad ? PROVEN_LIT("") : d.why));
    if (a->result == RUBRAVIEW_ARCEDIT_OK) a->moved = a->convert || a->taken_out;
    if (a->result == RUBRAVIEW_ARCEDIT_OK && d.made.size) {
        if (a->convert) {   /* the new ZIP or 7z under its own name; RV-376: the old one to the bin (by the job), both one entry */
            uint32_t batch = a->batch;
            app_undo_job_step(app, batch, RUBRAVIEW_FHIST_RECYCLE, cstr(a->archive), PROVEN_LIT(""), a->since, false);
            app_undo_job_step(app, batch, RUBRAVIEW_FHIST_MADE, PROVEN_LIT(""), d.made, 0, false);
            rubraview_fmt(a->archive, sizeof a->archive, "{}", PROVEN_ARG(d.made));
            a->convert = false;
            a->target = RUBRAVIEW_ARCEDIT_SAME;
        } else if (d.set_name.size) {
            app_undo_archive(app, cstr(a->archive), d.set_name, a->batch);   /* RV-376 */
        }
    }
}

static void aa_round_ended(app_state_t *app) {
    arcadd_t *a = g_aa;
    bool ok = a->result == RUBRAVIEW_ARCEDIT_OK;
    proven_u8str_view_t final = app_keep(app, cstr(a->archive));
    bool there = ok || rubraview_pal_fs_exists(cstr(a->archive));   /* a swap that failed half way may have left it under its backup's name */
    if (a->book && there) arc_reopen_at(app, ok ? final : app_keep(app, cstr(a->opened)), a->book_page);
    a->book = false;
    if (ok && app->picker_open) picker_archive_again(app, final, cstr(a->picker_dir));   /* the folder inside it, listed again */
    for (size_t i = 0; i < a->count; ++i) {
        aa_item_t *it = &a->items[i];
        if (it->state == AA_QUEUED) {
            it->state = ok ? AA_DONE : AA_FAILED;
            if (ok) { a->added++; if (it->answer == RUBRAVIEW_FILEOP_ANSWER_OVERWRITE) a->replaced++; }
            else a->failed++;
        }
        if (it->state == AA_SAME) { it->state = AA_SKIPPED; it->answer = RUBRAVIEW_FILEOP_ANSWER_SAME_ONLY; a->same++; }
    }
    if (!ok) {
        char line[RUBRAVIEW_LOG_LINE_MAX];
        int w = a->why[0] ? rubraview_fmt(line, sizeof line, "{}", PROVEN_ARG(cstr(a->why)))
                          : rubraview_fmt(line, sizeof line, T("not put into the archive: {}"), PROVEN_ARG(rubraview_arcedit_result_text((rubraview_arcedit_result_t)a->result)));
        if (w > 0) osd_say(app, cstr(line));
        app_log(app, "archive", cstr(line));
    }
    g_aa_version++;
}

/* RV-376: a source to the Recycle Bin, kept in the paste's entry. */
static bool bin_source(app_state_t *app, const arcadd_t *a, proven_u8str_view_t path) {
    if (!rubraview_pal_fs_recycle(path)) return false;
    bool gone = rubraview_pal_fs_recycle_was_delete();
    app_undo_push(app, (rubraview_file_action_t){ .op = gone ? RUBRAVIEW_FILE_OP_PURGE : RUBRAVIEW_FILE_OP_RECYCLE, .source_path = path, .batch = a->batch });
    return true;
}

/* All answered and written: a cut's sources that went in whole go to the Recycle Bin; the words; the end. */
static void aa_finish(app_state_t *app) {
    arcadd_t *a = g_aa;
    size_t recycled = 0;
    for (size_t t = 0; t < a->ntops; ++t) {
        bool whole = true, any = false;
        for (size_t i = 0; i < a->count; ++i) {
            if (a->items[i].top != t) continue;
            any = true;
            bool same = a->items[i].state == AA_SKIPPED && a->items[i].answer == RUBRAVIEW_FILEOP_ANSWER_SAME_ONLY;
            if (!(a->items[i].state == AA_DONE || same)) whole = false;
        }
        if (a->moving) {   /* a cut: what went in leaves the disk — the whole folder when all of it went in */
            if (any && whole) { if (bin_source(app, a, cstr(a->tops[t]))) recycled++; continue; }
            for (size_t i = 0; i < a->count; ++i) {
                bool same = a->items[i].state == AA_SKIPPED && a->items[i].answer == RUBRAVIEW_FILEOP_ANSWER_SAME_ONLY;
                if (a->items[i].top == t && (a->items[i].state == AA_DONE || same) && bin_source(app, a, cstr(a->items[i].path))) recycled++;
            }
        } else if (a->same_recycles_copy) {   /* a copy: only the same ones, as the clashes window says */
            for (size_t i = 0; i < a->count; ++i)
                if (a->items[i].top == t && a->items[i].state == AA_SKIPPED && a->items[i].answer == RUBRAVIEW_FILEOP_ANSWER_SAME_ONLY &&
                    bin_source(app, a, cstr(a->items[i].path))) recycled++;
        }
    }
    if (a->moving && recycled > 0) rubraview_pal_clipboard_clear(app->window);
    char line[260];
    int w = rubraview_fmt(line, sizeof line, T("into the archive: {} put in, {} replaced, {} the same, {} could not be"),
                          PROVEN_ARG(a->added), PROVEN_ARG(a->replaced), PROVEN_ARG(a->same), PROVEN_ARG(a->failed));
    if (w > 0 && a->added + a->replaced > 0)   /* nothing went in: nothing to take back */
        (void)rubraview_fmt(line + w, sizeof line - (size_t)w, "{}", PROVEN_ARG(T("  (Ctrl+Z takes it back)")));
    if (w > 0) { osd_say(app, cstr(line)); app_log(app, "archive", cstr(line)); }
    aa_free(a);
    g_aa = NULL;
    g_aa_version++;
}

static void aa_begin(app_state_t *app, rubraview_arcedit_target_t target) {
    g_aa->target = target;
    g_aa->convert = target != RUBRAVIEW_ARCEDIT_SAME;
    aa_start_round(app);
    g_aa_version++;
}

static bool writable_as_is(const char *archive) {
    return rubraview_glob_match_list(rubraview_path_basename(cstr(archive)), PROVEN_LIT("*.zip;*.cbz;*.7z;*.cb7"));
}

/* R447: the files given, those in folders with them, found on the thread that reads the archive's entries next. */
static bool aa_gather(void *ctx, atomic_int *stop, atomic_int *found) {
    arcadd_t *a = ctx;
    void *mem = rubraview_alloc(AA_ARENA_BYTES);
    if (!mem) return false;
    proven_arena_t arena = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t *)mem, .size = AA_ARENA_BYTES });
    bool ok = true;
    for (size_t i = 0; i < a->ntops && ok; ++i) {
        /* the archive itself, or a folder holding it, never goes into it */
        if (rubraview_path_same(cstr(a->tops[i]), cstr(a->archive)) || rubraview_paste_check(cstr(a->archive), cstr(a->tops[i]), false) == RUBRAVIEW_PASTE_INTO_ITSELF) continue;
        ok = gather(&arena, stop, found, a, cstr(a->tops[i]), i, 0);
    }
    rubraview_free(mem);
    return ok;
}

static void aa_gone(void *ctx) { aa_free(ctx); }

static void aa_given_up(app_state_t *app, const void *ctx) {
    (void)ctx;
    g_aa_reading = false;
    osd_say(app, TU8("nothing put into the archive"));
}

/* Both are known: the names already there parked for the clashes window, the rest written. */
static void aa_known(app_state_t *app, void *ctx, rubraview_archive_result_t result, const rubraview_archive_index_t *ix) {
    arcadd_t *a = ctx;
    g_aa_reading = false;
    if (app->arc_job) { aa_free(a); osd_say(app, TU8("the archive is still being written: try again when it is done")); return; }
    bool ok = result == RUBRAVIEW_ARCHIVE_DONE;
    if (ok) {
        a->names_taken = (char **)rubraview_alloc_zero(ix->count + 1, sizeof *a->names_taken);
        ok = a->names_taken != NULL;
        for (size_t e = 0; ok && e < ix->count; ++e) {
            if (ix->items[e].is_dir || !ix->items[e].name) continue;
            ok = (a->names_taken[a->ntaken] = rubraview_strdup(ix->items[e].name)) != NULL;
            if (!ok) break;
            a->ntaken++;
            for (size_t i = 0; i < a->count; ++i)
                if (a->items[i].existing == RUBRAVIEW_ARCHIVE_NO_ITEM && name_same(a->items[i].name, ix->items[e].name)) {
                    a->items[i].existing = e;
                    a->items[i].esize = ix->items[e].size;
                    a->items[i].emtime = ix->items[e].mtime;
                    a->items[i].state = AA_PARKED;
                }
        }
    }
    if (!ok || a->count == 0) { aa_free(a); osd_say(app, ok ? TU8("nothing to put into the archive") : TU8("the files or the archive could not be read")); return; }
    g_aa = a;
    char where[RUBRAVIEW_ARCHIVE_PATH * 2 + 8];   /* RV-374: what, and the archive's whole path and folder */
    int w = rubraview_fmt(where, sizeof where, "{}/{}", PROVEN_ARG(cstr(a->archive)), PROVEN_ARG(cstr(a->inner)));
    proven_u8str_view_t *paths = rubraview_alloc(a->ntops * sizeof *paths);
    for (size_t i = 0; paths && i < a->ntops; ++i) paths[i] = cstr(a->tops[i]);
    if (paths) app_log_paths(app, "archive", T("into an archive: {} -> {}"), paths, a->ntops, w > 0 && (size_t)w < sizeof where ? cstr(where) : cstr(a->archive));
    rubraview_free(paths);
    if (!writable_as_is(a->archive)) { g_aa_asking_format = true; return; }   /* RAR, ALZ, EGG ...: asked */
    aa_begin(app, RUBRAVIEW_ARCEDIT_SAME);
}

/* RV-260: paths pasted or dropped while the open-file screen shows a folder inside an archive. */
void arcadd_paths(app_state_t *app, const proven_u8str_view_t *paths, size_t n, bool moving) {
    if (n == 0 || !picker_in_archive(app)) return;
    if (arcadd_busy() || app->arc_job) { osd_say(app, TU8("the archive is still being written: try again when it is done")); return; }
    arcadd_t *a = (arcadd_t *)rubraview_alloc_zero(1, sizeof *a);
    if (!a) return;
    rubraview_fmt(a->archive, sizeof a->archive, "{}", PROVEN_ARG(cstr(app->picker_arc_path)));
    rubraview_fmt(a->picker_dir, sizeof a->picker_dir, "{}", PROVEN_ARG(app->picker_dir));
    a->codepage = app->archive_codepage;
    a->moving = moving;
    a->since = rubraview_pal_fs_bin_now();
    a->batch = ++app->undo_batch;
    a->same_recycles_copy = filejob_same_recycles_copy();
    char inner[RUBRAVIEW_ARCHIVE_PATH] = "";
    (void)picker_archive_rel(app, app->picker_dir, inner, sizeof inner);
    rubraview_fmt(a->inner, sizeof a->inner, "{}", PROVEN_ARG(cstr(inner)));
    a->tops = (char **)rubraview_alloc_zero(n, sizeof *a->tops);
    bool ok = a->tops != NULL;
    for (size_t i = 0; i < n && ok; ++i) {
        a->tops[i] = rubraview_strndup_view(paths[i]);
        if (!a->tops[i]) { ok = false; break; }
        a->ntops++;
    }
    if (!ok) aa_free(a);
    else ok = g_aa_reading = arc_fetch(app, &(arc_fetch_t){ .archive = cstr(a->archive), .names = a->codepage, .entries = true, .ctx = a, .first = aa_gather,
                                                        .took = aa_known, .given_up = aa_given_up, .gone = aa_gone });
    if (!ok) osd_say(app, TU8("the files or the archive could not be read"));
}

/* ---- the clashes window's rows and answers ---- */

size_t arcadd_rows(arcadd_row_t *out, size_t cap) {
    size_t k = 0;
    for (size_t i = 0; g_aa && i < g_aa->count; ++i) {
        const aa_item_t *it = &g_aa->items[i];
        if (it->state != AA_PARKED) continue;
        if (out && k < cap) out[k] = (arcadd_row_t){ .index = i, .source = it->path, .archive = g_aa->archive, .name = it->name,
                                                     .ssize = it->size, .smtime = it->mtime, .tsize = it->esize, .tmtime = it->emtime };
        k++;
    }
    return k;
}

void arcadd_answer(app_state_t *app, size_t index, rubraview_fileop_answer_t answer) {
    (void)app;
    if (!g_aa || index >= g_aa->count || g_aa->items[index].state != AA_PARKED) return;
    aa_item_t *it = &g_aa->items[index];
    it->answer = answer;
    if (answer == RUBRAVIEW_FILEOP_ANSWER_SKIP) it->state = AA_SKIPPED;
    else if (answer == RUBRAVIEW_FILEOP_ANSWER_KEEP_BOTH) it->state = keep_beside(g_aa, index) ? AA_PENDING : AA_FAILED;
    else it->state = AA_PENDING;   /* overwrite, or only the same ones: decided as it is written */
    g_aa_version++;
}

void arcadd_answer_all(app_state_t *app, rubraview_fileop_answer_t answer) {
    for (size_t i = 0; g_aa && i < g_aa->count; ++i) if (g_aa->items[i].state == AA_PARKED) arcadd_answer(app, i, answer);
}

/* Once a pass: a writing that ended handled; the answered ones written next; the end when nothing is left. */
void arcadd_poll(app_state_t *app) {
    if (!g_aa || g_aa_asking_format || g_aa_waiting) return;
    if (g_aa->running) {
        const uint8_t *fields = NULL;
        size_t len = 0;
        int state = filejob_archive_state(g_aa->job, NULL, &fields, &len);
        if (state == 0) return;
        if (state > 0) aa_take(app, fields, len);
        else { g_aa->result = RUBRAVIEW_ARCEDIT_UNWRITABLE; jobnotes_check(app); }   /* its process went before it said */
        filejob_archive_forget(g_aa->job);
        g_aa->running = false;
        aa_round_ended(app);
    }
    bool pending = false, parked = false;
    for (size_t i = 0; i < g_aa->count; ++i) {
        if (g_aa->items[i].state == AA_PENDING) pending = true;
        if (g_aa->items[i].state == AA_PARKED) parked = true;
    }
    if (pending) { aa_start_round(app); return; }
    if (!parked) aa_finish(app);
}

void arcadd_quit(void) {
    if (!g_aa) return;
    if (g_aa->running) filejob_archive_forget(g_aa->job);   /* RV-292: the writing goes on in its process */
    aa_free(g_aa);
    g_aa = NULL;
}

/* ---- the card: an archive that cannot be written as it is ---- */

bool arcadd_asking(void) { return g_aa_asking_format; }

void arcadd_format_answer(app_state_t *app, int which) {   /* 0 ZIP, 1 7z, 2 leave it */
    if (!g_aa_asking_format) return;
    g_aa_asking_format = false;
    if (which == 2 || !g_aa) { aa_free(g_aa); g_aa = NULL; osd_say(app, TU8("nothing put into the archive")); g_aa_version++; return; }
    aa_begin(app, which == 0 ? RUBRAVIEW_ARCEDIT_ZIP : RUBRAVIEW_ARCEDIT_7Z);
}

bool arcadd_press(app_state_t *app, double x, double y) {
    if (!g_aa_asking_format) return false;
    for (int i = 0; i < 3; ++i) if (pal_rect_has(g_aa_btn[i], x, y)) { arcadd_format_answer(app, i); return true; }
    return true;
}

void draw_arcadd_card(app_state_t *app, double win_w, double win_h, double dpi) {
    if (!g_aa_asking_format || !g_aa) return;
    double cw = fmin(640.0 * dpi, win_w - 16.0 * dpi), ch = 190.0 * dpi, pad = 20.0 * dpi;
    rubraview_pal_rect_t card = { (win_w - cw) * 0.5, (win_h - ch) * 0.45, cw, ch };
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ 0.0, 0.0, win_w, win_h }, THEMED(SHADE, 0x90000000u), 0.0);
    rubraview_pal_render_fill_rect(app->renderer, card, THEMED(SURFACE_RAISED, 0xFA242424u), 8.0 * dpi);
    rubraview_pal_render_stroke_rect(app->renderer, card, COLOR_BOX_BORDER, 1.0 * dpi, 8.0 * dpi);
    rubraview_pal_render_draw_text(app->renderer, TU8("This archive cannot be written as it is"),
                                   (rubraview_pal_rect_t){ card.x + pad, card.y + pad - 4.0 * dpi, cw - 2 * pad, 28.0 * dpi }, 18.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    rubraview_pal_render_draw_text(app->renderer, TU8("The files go into a new ZIP or 7z of its name, with everything it holds; the old one goes to the Recycle Bin."),
                                   (rubraview_pal_rect_t){ card.x + pad, card.y + pad + 30.0 * dpi, cw - 2 * pad, 40.0 * dpi }, 13.0 * dpi, THEMED(TEXT, 0xC0F0F0F0u), RUBRAVIEW_TEXT_LEFT);
    const char *words[3] = { T("Make it a ZIP"), T("Make it a 7z"), T("Leave it  (Esc)") };
    double bw = (cw - 2 * pad - 2 * 10.0 * dpi) / 3.0, bh = 40.0 * dpi, by = card.y + ch - pad - bh;
    for (int i = 0; i < 3; ++i) {
        rubraview_pal_rect_t b = { card.x + pad + (double)i * (bw + 10.0 * dpi), by, bw, bh };
        g_aa_btn[i] = b;
        bool over = pal_rect_has(b, app->pointer_x, app->pointer_y);
        rubraview_pal_render_fill_rect(app->renderer, b, i == 0 ? COLOR_TILE_CURRENT : over ? THEMED(HOVER, 0x50FFFFFFu) : COLOR_TILE_FILL, 5.0 * dpi);
        rubraview_pal_render_stroke_rect(app->renderer, b, COLOR_BOX_BORDER, 1.0, 5.0 * dpi);
        rubraview_pal_render_draw_text(app->renderer, cstr(words[i]), b, 14.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
}
