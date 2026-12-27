/*
 * RV-223 (D-278, owner 2026-11-06): what is picked in the open-file screen dragged to Explorer or another program — a
 * left drag copies, a right drag ends in Windows' menu — and Ctrl+C / Ctrl+X inside an archive put on the clipboard.
 * Files on disk go as they are. Picked inside an archive, they are written out to a folder of ours under the system's
 * temporary folder: for a drag when the button is let go over a target (Explorer asks for the files while the drag is
 * held, so they are named from the start and made at the end), for the clipboard at once (Windows reads it as soon as
 * it is set). A move or a cut that arrived takes them out of the archive — each only when its file has left our
 * folder — written again with the one before kept for Ctrl+Z, as a page's delete is (D-89). Our folders go when the
 * viewer closes, an older crash's at the next start.
 */
#include "app.h"
#include "rubraview/fileop.h"
#include "rubraview/archive_job.h"
#include "rubraview/arcedit.h"
#include "rubraview/dragout.h"

/* ---- our folders under the temporary folder ---- */

static char **g_made;
static size_t g_made_count;

static bool out_folder(char *dst, size_t cap) {
    static unsigned serial;
    char leaf[16];
    rubraview_fmt(leaf, sizeof leaf, "{}", PROVEN_ARG(++serial));
    if (!arc_temp_path(dst, cap, "out", proven_u8str_view_from_cstr(leaf))) return false;
    if (!rubraview_pal_fs_make_dirs(proven_u8str_view_from_cstr(dst))) return false;
    char **more = rubraview_realloc(g_made, (g_made_count + 1) * sizeof *g_made);
    if (!more) return true;   /* made; only not removed at the end */
    g_made = more;
    g_made[g_made_count] = rubraview_strdup(dst);
    if (g_made[g_made_count]) g_made_count++;
    return true;
}

/* ---- what a drag or a copy takes ---- */

typedef struct pick {
    size_t count;
    char **tops;                 /* each picked tile's path as handed over (on disk: its own) */
    char **rels;                 /* inside an archive: each one's name in it ("a/b"), for what a move takes out */
    char dest[RUBRAVIEW_ARCHIVE_PATH];
    char archive[RUBRAVIEW_ARCHIVE_PATH];
    char inner[RUBRAVIEW_ARCHIVE_PATH];   /* the folder they were picked in, "a/b/" */
    size_t *only;                /* the archive's entries they stand for */
    size_t only_count;
    bool from_archive, movable;
} pick_t;

static void pick_free(pick_t *p) {
    if (!p) return;
    for (size_t i = 0; i < p->count; ++i) {
        if (p->tops) rubraview_free(p->tops[i]);
        if (p->rels) rubraview_free(p->rels[i]);
    }
    rubraview_free(p->tops);
    rubraview_free(p->rels);
    rubraview_free(p->only);
    rubraview_free(p);
}

/* The tiles picked, or `pressed` alone when it is not among them (a drag picks what it starts on, as Explorer). */
static size_t picked_indices(app_state_t *app, size_t pressed, size_t **out) {
    size_t n = app->picker_listing.count, picked = 0;
    *out = NULL;
    bool pressed_picked = pressed < n && app->picker_selected && app->picker_selected[pressed];
    for (size_t i = 0; app->picker_selected && i < n; ++i) picked += app->picker_selected[i] && !picker_is_up(app, i);
    if (pressed < n && !pressed_picked) {
        if (picker_is_up(app, pressed) || rubraview_picker_is_places(app->picker_dir)) return 0;
        picker_act_alone(app, pressed);   /* R364: the ticks kept */
        *out = rubraview_alloc(sizeof **out);
        if (!*out) return 0;
        (*out)[0] = pressed;
        return 1;
    }
    if (picked == 0) return 0;
    *out = rubraview_alloc(picked * sizeof **out);
    if (!*out) return 0;
    size_t k = 0;
    for (size_t i = 0; i < n; ++i) if (app->picker_selected[i] && !picker_is_up(app, i)) (*out)[k++] = i;
    return k;
}

static pick_t *pick_make(app_state_t *app, size_t pressed) {
    if (app->picker_in_book || rubraview_picker_is_places(app->picker_dir) || rubraview_picker_is_recent(app->picker_dir)) return NULL;
    size_t *ix = NULL;
    size_t n = picked_indices(app, pressed, &ix);
    if (n == 0) return NULL;
    pick_t *p = rubraview_alloc_zero(1, sizeof *p);
    if (!p || !(p->tops = rubraview_alloc_zero(n, sizeof *p->tops)) || !(p->rels = rubraview_alloc_zero(n, sizeof *p->rels))) {
        rubraview_free(ix);
        pick_free(p);
        return NULL;
    }
    p->count = n;
    p->from_archive = picker_in_archive(app);
    bool ok = true;
    if (!p->from_archive) {
        for (size_t i = 0; ok && i < n; ++i) ok = (p->tops[i] = rubraview_strndup_view(app->picker_listing.entries[ix[i]].path)) != NULL;
    } else {
        const rubraview_archive_index_t *index = app->picker_arc_index;
        rubraview_fmt(p->archive, sizeof p->archive, "{}", PROVEN_ARG(app->picker_arc_path));
        char rel[RUBRAVIEW_ARCHIVE_PATH];
        if (picker_archive_rel(app, app->picker_dir, rel, sizeof rel - 1) && rel[0]) rubraview_fmt(p->inner, sizeof p->inner, "{}/", PROVEN_ARG(rel));
        p->only = index && index->count ? rubraview_alloc(index->count * sizeof *p->only) : NULL;
        static bool swept;   /* an older run's folders, once a session, when the first is made */
        if (!swept) { swept = true; dragout_sweep(app); }
        ok = p->only != NULL && out_folder(p->dest, sizeof p->dest);
        bool locked = false;
        for (size_t i = 0; ok && i < n; ++i) {
            const rubraview_fs_entry_t *e = &app->picker_listing.entries[ix[i]];
            char top[RUBRAVIEW_ARCHIVE_PATH];
            ok = picker_archive_rel(app, e->path, rel, sizeof rel) && rubraview_dragout_path(cstr(p->dest), e->name, top, sizeof top) > 0 &&
                 (p->tops[i] = rubraview_strdup(top)) != NULL && (p->rels[i] = rubraview_strdup(rel)) != NULL;
            if (!ok) break;
            size_t room = index->count - p->only_count;
            size_t k = rubraview_archive_index_under(index, proven_u8str_view_from_cstr(rel), p->only + p->only_count, room);
            for (size_t j = 0; j < (k < room ? k : room); ++j) locked = locked || index->items[p->only[p->only_count + j]].encrypted;
            p->only_count += k < room ? k : room;
        }
        ok = ok && p->only_count > 0;
        p->movable = rubraview_dragout_archive_movable(cstr(p->archive), locked);
    }
    rubraview_free(ix);
    if (!ok) { pick_free(p); return NULL; }
    return p;
}

static proven_u8str_view_t *pick_views(app_state_t *app, const pick_t *p) {
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, p->count, sizeof(proven_u8str_view_t));
    if (!proven_is_ok(res.err)) return NULL;
    proven_u8str_view_t *v = (proven_u8str_view_t *)(void *)res.value.ptr;
    for (size_t i = 0; i < p->count; ++i) v[i] = proven_u8str_view_from_cstr(p->tops[i]);
    return v;
}

/* ---- writing them out ---- */

typedef struct out_job {
    rubraview_extract_job_t ex;
    pick_t *pick;
    char passwords[9][257];      /* none first, then the session's, newest first */
    size_t password_count;
    HANDLE thread;
    volatile LONG done;
} out_job_t;

static DWORD WINAPI out_main(void *arg) {
    out_job_t *j = arg;
    for (size_t k = 0; k < j->password_count; ++k) {
        bool stop = atomic_load(&j->ex.cancel);
        proven_sys_mem_set(&j->ex, 0, sizeof j->ex);
        atomic_store(&j->ex.cancel, stop);
        j->ex.archive = j->pick->archive;
        j->ex.dest = j->pick->dest;
        j->ex.mode = RUBRAVIEW_EXTRACT_AS_IS;
        j->ex.exists = RUBRAVIEW_EXISTS_NUMBER;
        j->ex.only = j->pick->only;
        j->ex.only_count = j->pick->only_count;
        j->ex.inner = j->pick->inner;
        j->ex.password = j->passwords[k][0] ? j->passwords[k] : NULL;
        rubraview_extract_run(&j->ex);
        rubraview_extract_parked_free(j->ex.failures, j->ex.failure_count);   /* RV-370: asked about only in a job's window */
        j->ex.failures = NULL;
        j->ex.failure_count = 0;
        if (j->ex.result != RUBRAVIEW_ARCHIVE_PASSWORD_NEEDED && j->ex.result != RUBRAVIEW_ARCHIVE_PASSWORD_WRONG) break;
    }
    InterlockedExchange(&j->done, 1);
    return 0;
}

static out_job_t *out_start(app_state_t *app, pick_t *pick) {
    out_job_t *j = rubraview_alloc_zero(1, sizeof *j);
    if (!j) return NULL;
    j->pick = pick;
    j->password_count = 1;   /* "" */
    for (size_t k = app->password_count; k > 0 && j->password_count < 9; --k)
        rubraview_fmt(j->passwords[j->password_count++], sizeof j->passwords[0], "{}",
                      PROVEN_ARG(rubraview_bytes_view(app->passwords[k - 1], (int)app->password_lens[k - 1])));
    j->thread = CreateThread(NULL, 0, out_main, j, 0, NULL);
    if (!j->thread) { secure_wipe(rubraview_mem_mut(j->passwords, sizeof j->passwords)); rubraview_free(j); return NULL; }
    return j;
}

/* The job ended (waited for): whether everything was written; what went wrong said. */
static bool out_end(app_state_t *app, out_job_t *j) {
    WaitForSingleObject(j->thread, INFINITE);
    CloseHandle(j->thread);
    secure_wipe(rubraview_mem_mut(j->passwords, sizeof j->passwords));
    rubraview_archive_result_t r = j->ex.result;
    bool ok = (r == RUBRAVIEW_ARCHIVE_DONE || r == RUBRAVIEW_ARCHIVE_NOTHING) && j->ex.failed == 0;
    if (!ok) {
        char line[384];
        if (r == RUBRAVIEW_ARCHIVE_PASSWORD_NEEDED || r == RUBRAVIEW_ARCHIVE_PASSWORD_WRONG)
            rubraview_fmt(line, sizeof line, "{}", PROVEN_ARG(T("its files are locked: extract them once with the password, then drag or copy them")));
        else if (r == RUBRAVIEW_ARCHIVE_CANCELLED) rubraview_fmt(line, sizeof line, "{}", PROVEN_ARG(T("not taken out: stopped")));
        else rubraview_fmt(line, sizeof line, "{}{}{}", PROVEN_ARG(rubraview_archive_result_text(r)), PROVEN_ARG(j->ex.why[0] ? "  -  " : ""), PROVEN_ARG(j->ex.why));
        osd_say(app, cstr(line));
        (void)rubraview_pal_fs_delete_tree(cstr(j->pick->dest));
    }
    return ok;
}

/* ---- a move or a cut that arrived: out of the archive ---- */

typedef struct cut_job {
    rubraview_arcedit_job_t job;
    char archive[RUBRAVIEW_ARCHIVE_PATH], out[RUBRAVIEW_ARCHIVE_PATH], dir[RUBRAVIEW_ARCHIVE_PATH];
    size_t *entries;
    size_t gone, kept;           /* tiles that left, tiles that stayed */
    HANDLE thread;
    volatile LONG done;
    int result;
    void (*told)(app_state_t *app, bool ok, void *ctx);   /* RV-320: a basket's move, told when the archive is replaced */
    void *told_ctx;
} cut_job_t;

static cut_job_t *g_cut;

static DWORD WINAPI cut_main(void *arg) {
    cut_job_t *c = arg;
    c->result = (int)rubraview_arcedit_run(&c->job);
    InterlockedExchange(&c->done, 1);
    return 0;
}

static bool cut_go(app_state_t *app, cut_job_t *c, const char *archive, proven_u8str_view_t dir, rubraview_codepage_t cp, size_t count);

/* R447: what is to be taken out of an archive, while its entries are read. */
typedef struct cut_ask {
    char archive[RUBRAVIEW_ARCHIVE_PATH], dir[RUBRAVIEW_ARCHIVE_PATH];
    rubraview_codepage_t cp;
    char **names;                /* entries, each with what is under it */
    size_t n, kept;
    void (*told)(app_state_t *app, bool ok, void *ctx);
    void *told_ctx;
} cut_ask_t;

static bool g_cut_asked;

static void cut_ask_free(void *ctx) {
    cut_ask_t *a = ctx;
    for (size_t i = 0; a->names && i < a->n; ++i) rubraview_free(a->names[i]);
    rubraview_free(a->names);
    rubraview_free(a);
}

/* The archive's entries are known: it is written again without those, or `told` that it is as it was. */
static void cut_known(app_state_t *app, void *ctx, rubraview_archive_result_t result, const rubraview_archive_index_t *ix) {
    cut_ask_t *a = ctx;
    g_cut_asked = false;
    bool going = false;
    if (g_cut || app->arc_job) osd_say(app, TU8("moved out; the archive is still being written, so they stay in it"));
    else if (result != RUBRAVIEW_ARCHIVE_DONE) osd_say(app, TU8("moved out; the archive could not be read again"));
    else {
        proven_u8str_view_t *names = rubraview_alloc((a->n ? a->n : 1) * sizeof *names);
        for (size_t i = 0; names && i < a->n; ++i) names[i] = cstr(a->names[i]);
        size_t *entries = NULL, gone = 0;
        bool locked = false;
        size_t count = names ? rubraview_archive_index_pick(ix, names, a->n, &entries, &gone, &locked) : 0;
        rubraview_free(names);
        bool movable = rubraview_dragout_archive_movable(cstr(a->archive), locked);
        cut_job_t *c = count && movable ? rubraview_alloc_zero(1, sizeof *c) : NULL;
        if (!movable) osd_say(app, TU8("copied: this archive cannot be written again, so they stay in it"));
        else if (count == 0) osd_say(app, TU8("copied; nothing left the folder, so the archive is as it was"));
        if (c) {
            c->entries = entries;
            c->gone = gone;
            c->kept = a->kept;
            c->told = a->told;
            c->told_ctx = a->told_ctx;
            going = cut_go(app, c, a->archive, cstr(a->dir), a->cp, count);
        } else rubraview_free(entries);
    }
    if (!going && a->told) a->told(app, false, a->told_ctx);
    cut_ask_free(a);
}

static void cut_given_up(app_state_t *app, const void *ctx) {
    const cut_ask_t *a = ctx;   /* its thread reads none of it */
    g_cut_asked = false;
    osd_say(app, TU8("moved out; the archive could not be read again"));
    if (a->told) a->told(app, false, a->told_ctx);
}

/* `names` with what is under them out of `archive`, its entries read first on a thread. False: not begun, nothing told. */
static bool cut_ask(app_state_t *app, const char *archive, const proven_u8str_view_t *names, size_t n, size_t kept,
                    void (*told)(app_state_t *app, bool ok, void *ctx), void *ctx) {
    cut_ask_t *a = rubraview_alloc_zero(1, sizeof *a);
    if (!a) return false;
    a->names = rubraview_alloc_zero(n, sizeof *a->names);
    bool ok = a->names != NULL;
    for (size_t i = 0; ok && i < n; ++i) { a->n = i + 1; ok = (a->names[i] = rubraview_strndup_view(names[i])) != NULL; }
    if (!ok) { cut_ask_free(a); return false; }
    rubraview_fmt(a->archive, sizeof a->archive, "{}", PROVEN_ARG(archive));
    rubraview_fmt(a->dir, sizeof a->dir, "{}", PROVEN_ARG(app->picker_dir));
    a->cp = app->archive_codepage;
    a->kept = kept;
    a->told = told;
    a->told_ctx = ctx;
    g_cut_asked = arc_fetch(app, &(arc_fetch_t){ .archive = cstr(a->archive), .names = a->cp, .entries = true, .ctx = a,
                                             .took = cut_known, .given_up = cut_given_up, .gone = cut_ask_free });
    return g_cut_asked;
}

/* Each tile whose file left our folder is taken out of the archive; one that is still there stays in it. */
static void cut_arrived(app_state_t *app, const pick_t *p) {
    if (!p || !p->from_archive) return;
    if (dragout_cut_busy(app)) { osd_say(app, TU8("moved out; the archive is still being written, so they stay in it")); return; }
    if (!p->movable) { osd_say(app, TU8("copied: this archive cannot be written again, so they stay in it")); return; }
    proven_u8str_view_t *gone = rubraview_alloc((p->count ? p->count : 1) * sizeof *gone);
    size_t n = 0;
    for (size_t i = 0; gone && i < p->count; ++i)
        if (!rubraview_pal_fs_exists(proven_u8str_view_from_cstr(p->tops[i]))) gone[n++] = proven_u8str_view_from_cstr(p->rels[i]);
    if (n == 0) osd_say(app, TU8("copied; nothing left the folder, so the archive is as it was"));
    else if (!cut_ask(app, p->archive, gone, n, p->count - n, NULL, NULL)) osd_say(app, TU8("moved out; the archive could not be read again"));
    rubraview_free(gone);
}

/* The archive written again without `c->entries` (`count` of them) on a thread; false when it could not start (c freed). */
static bool cut_go(app_state_t *app, cut_job_t *c, const char *archive, proven_u8str_view_t dir, rubraview_codepage_t cp, size_t count) {
    rubraview_fmt(c->archive, sizeof c->archive, "{}", PROVEN_ARG(archive));
    rubraview_safesave_fs_t names = pagesave_fs();   /* a name not in use: one left by a failed swap is somebody's only copy */
    if (!rubraview_safesave_pick_staging(&names, cstr(archive), ".rvnew", PROVEN_LIT(""), c->out, sizeof c->out)) {
        rubraview_free(c->entries); rubraview_free(c);
        osd_say(app, TU8("moved out; the archive could not be written again"));
        return false;
    }
    rubraview_fmt(c->dir, sizeof c->dir, "{}", PROVEN_ARG(dir));
    c->job = (rubraview_arcedit_job_t){ .archive_path = c->archive, .codepage = cp, .op = RUBRAVIEW_ARCEDIT_DELETE, .entries = c->entries,
                                        .entry_count = count, .target = RUBRAVIEW_ARCEDIT_SAME, .out_path = c->out, .level = 6 };
    c->thread = CreateThread(NULL, 0, cut_main, c, 0, NULL);
    if (!c->thread) { rubraview_free(c->entries); rubraview_free(c); osd_say(app, TU8("moved out; the archive could not be written again")); return false; }
    g_cut = c;
    osd_say(app, TU8("taking them out of the archive..."));
    return true;
}

bool dragout_cut_busy(const app_state_t *app) { return g_cut != NULL || g_cut_asked || app->arc_job != NULL; }

/* RV-320 (D-402): a basket's move: `names` (entries of `archive`, each with what is under it) taken out of it, the
   archive written again and the old one kept for Ctrl+Z as a drag's move does; `told` whether the archive was replaced. */
bool dragout_take_out(app_state_t *app, const char *archive, const proven_u8str_view_t *names, size_t n,
                      void (*told)(app_state_t *app, bool ok, void *ctx), void *ctx) {
    return !dragout_cut_busy(app) && n > 0 && cut_ask(app, archive, names, n, 0, told, ctx);
}

/* The archive written without them takes the old one's place, the old one kept for Ctrl+Z (D-89). */
static bool cut_finish(app_state_t *app, cut_job_t *c) {
    proven_u8str_view_t archive = cstr(c->archive);
    bool book = app->source.archive_path.size > 0 &&
                (rubraview_path_same(app->source.archive_path, archive) || rubraview_path_same(rubraview_page_source_first_volume(&app->source), archive));
    size_t page = book && current_page_index(app) >= 0 ? (size_t)current_page_index(app) : 0;
    proven_u8str_view_t opened = book ? app_keep(app, app->source.archive_path) : PROVEN_LIT("");
    if (book) { history_remember(app); unload_all_pages(app); source_close(app); }
    rubraview_safesave_fs_t sfs = pagesave_fs();
    rubraview_safesave_opts_t sopts = {
        .mode = RUBRAVIEW_SAFESAVE_ARCHIVE_KEEP_BACKUP,
        .backup_tag = ".rvold.",
        .start_serial = app->fhist.next_serial + 1,
        .backup_cap = 2048,
    };
    rubraview_safesave_result_t sres;
    rubraview_safesave_replace(&sfs, archive, cstr(c->out), &sopts, &sres);
    bool done = sres.replaced;
    bool can_undo = false;
    bool reopen_book = true;
    char line[RUBRAVIEW_LOG_LINE_MAX];
    if (done) {
        can_undo = app_undo_archive(app, archive, cstr(sres.backup_path), ++app->undo_batch);   /* RV-376 */
    } else {
        (void)rubraview_safesave_message(&sres, cstr(c->out), true, false, line, sizeof line);
        app_log(app, "file", cstr(line));
        if (sres.backup_exists && sres.backup_path[0]) app_log(app, "file", cstr(sres.backup_path));
        if (sres.staged_exists) app_log(app, "file", cstr(c->out));
        if (sres.status == RUBRAVIEW_SAFESAVE_TARGET_OCCUPIED ||
            sres.status == RUBRAVIEW_SAFESAVE_RESTORE_FAILED ||
            sres.status == RUBRAVIEW_SAFESAVE_ORIGINAL_MISSING) {
            reopen_book = false;
        }
    }
    if (book && reopen_book) arc_reopen_at(app, opened, page);
    if (reopen_book && app->picker_open && app->picker_arc_path && rubraview_path_same(cstr(app->picker_arc_path), archive))
        picker_archive_again(app, archive, cstr(c->dir));
    if (!done) {
        /* line already formatted with actual recovery paths */
    } else if (c->kept) {
        if (can_undo) rubraview_fmt(line, sizeof line, T("{} taken out of the archive, {} left in it (they did not arrive)  (Ctrl+Z takes it back)"),
                                    PROVEN_ARG(c->gone), PROVEN_ARG(c->kept));
        else rubraview_fmt(line, sizeof line, T("{} taken out of the archive, {} left in it (they did not arrive)"),
                           PROVEN_ARG(c->gone), PROVEN_ARG(c->kept));
    } else {
        if (can_undo) rubraview_fmt(line, sizeof line, T("{} moved out of the archive  (Ctrl+Z takes it back)"), PROVEN_ARG(c->gone));
        else rubraview_fmt(line, sizeof line, T("{} moved out of the archive"), PROVEN_ARG(c->gone));
    }
    osd_say(app, cstr(line));
    return done;
}

/* A move or a cut told: Explorer may still be moving the files when it says so, so each tile is looked at again on
   each pass until all have left our folder or ten seconds have gone. */
static pick_t *g_pending;
static double g_pending_until;

static void move_told(app_state_t *app, pick_t *p) {
    if (g_pending) { cut_arrived(app, g_pending); pick_free(g_pending); }
    g_pending = p;
    g_pending_until = rubraview_pal_time_now_seconds() + 10.0;
}

static void pending_poll(app_state_t *app, bool quitting) {
    if (!g_pending) return;
    bool all_gone = true;
    for (size_t i = 0; all_gone && i < g_pending->count; ++i) all_gone = !rubraview_pal_fs_exists(proven_u8str_view_from_cstr(g_pending->tops[i]));
    if (!all_gone && !quitting && (g_pending_until < 0.0 ? filejob_busy() : rubraview_pal_time_now_seconds() < g_pending_until)) return;
    if (!quitting) cut_arrived(app, g_pending);
    pick_free(g_pending);
    g_pending = NULL;
}

/* ---- the drag ---- */

/* RV-226 (D-283): a drop the target still takes on its own thread (Explorer), and since when. */
static pick_t *g_async_pick;
static double g_async_since;

typedef struct drag_ctx {
    app_state_t *app;
    pick_t *pick;
    bool ok, right;
    bool apart;                                  /* RV-295: let go on a folder: our jobs carry them there */
    bool moving;
    char target[RUBRAVIEW_ARCHIVE_PATH];
} drag_ctx_t;

static bool out_done(void *ctx, double *share) {
    out_job_t *j = ctx;
    uint64_t done = atomic_load(&j->ex.done), total = atomic_load(&j->ex.total);
    *share = total ? (double)done / (double)total : 0.0;
    return InterlockedCompareExchange(&j->done, 0, 0) != 0;
}

/* Let go over a target: written out now, the drag waiting (Esc gives it up). */
static bool drag_ready(void *ctx) {
    drag_ctx_t *d = ctx;
    if (!d->pick->from_archive) return d->ok = true;
    /* RV-295 (owner, 2026-11-16: "별도의 프로세스와 그 위의 별개 외부창으로"): a drag let go on an Explorer
       folder or the desktop (a right one's Copy here / Move here asked here) is not handed to Explorer: the drop is given up here and our jobs take it — the entries
       written to our folder by an extraction's process, then moved on by a file job's (its progress and its names
       already there in its windows) —, the viewer free all the while. Elsewhere (another program, the navigation
       pane, a file) the files are written now, as before. */
    if (rubraview_pal_drop_folder_here(d->target, sizeof d->target) > 0) {
        int how = 1;   /* a left drag copies (D-278); a right one asks, here, as Explorer's menu did */
        if (d->right) how = rubraview_pal_drop_menu(d->app->window, TU8("Copy here"), d->pick->movable ? TU8("Move here") : PROVEN_LIT(""), TU8("Cancel"));
        d->apart = how > 0;
        d->moving = how == 2;
        return d->ok = false;
    }
    out_job_t *j = out_start(d->app, d->pick);
    if (!j) return d->ok = false;
    char text[256];
    rubraview_fmt(text, sizeof text, "{}", PROVEN_ARG(T("Taking them out of the archive... (Esc stops it)")));
    if (!rubraview_pal_wait_with_progress(d->app->window, out_done, j, cstr(text))) atomic_store(&j->ex.cancel, true);
    d->ok = out_end(d->app, j);
    rubraview_free(j);
    return d->ok;
}

/* What the target did with a drag, once it has said: a move out of an archive takes them out of it once they arrived;
   on disk the folder is listed again. Frees `p` (or hands it on). */
static void drag_done(app_state_t *app, pick_t *p, uint32_t done) {
    if (done & RUBRAVIEW_DROP_MOVE) {
        if (p->from_archive) { move_told(app, p); p = NULL; }
        else if (app->picker_open) picker_navigate(app, app_keep(app, app->picker_dir));   /* moved away: listed again */
    } else if (done && p->from_archive) {
        char line[96];
        rubraview_fmt(line, sizeof line, T("{} copied out of the archive"), PROVEN_ARG(p->count));
        osd_say(app, cstr(line));
    }
    pick_free(p);
}

/* ---- RV-286: dropped on a folder of the open-file screen ---- */

typedef struct folder_drop { app_state_t *app; const proven_u8str_view_t *views; size_t count; } folder_drop_t;

/* The folder tile at (x, y) of the open-file screen and its path; false elsewhere. */
static bool folder_at(app_state_t *app, double x, double y, proven_u8str_view_t *dir) {
    if (!app->picker_open || app->picker_in_book || picker_in_archive(app)) return false;
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    int32_t pw = 0, ph = 0;
    rubraview_pal_window_get_size(app->window, &pw, &ph);
    double grid_top = picker_grid_top(app, dpi);
    if (y < grid_top || x < 0.0 || app->picker.columns <= 0 || app->picker.tile_extent <= 0.0) return false;
    size_t columns = (size_t)app->picker.columns;
    size_t column = (size_t)(x / ((double)pw / (double)columns));
    size_t index = (size_t)((y - grid_top + app->picker.scroll_offset) / app->picker.tile_extent) * columns + column;
    if (column >= columns || index >= app->picker_listing.count) return false;
    if (picker_is_up(app, index)) {   /* "..": the folder above */
        *dir = rubraview_picker_parent(app->picker_dir);
    } else {
        const rubraview_fs_entry_t *e = &app->picker_listing.entries[index];
        if (!e->is_directory) return false;
        *dir = e->path;
    }
    if (dir->size == 0 || rubraview_picker_is_places(*dir) || rubraview_picker_is_recent(*dir)) return false;
    if (rubraview_picker_is_desktop(*dir)) {
        *dir = rubraview_pal_fs_desktop_dir(app->arena);
        return dir->size > 0;
    }
    return true;
}

static bool folder_drop_hit(void *ctx, double x, double y) {
    folder_drop_t *f = (folder_drop_t *)ctx;
    proven_u8str_view_t dir;
    return folder_at(f->app, x, y, &dir) && rubraview_fileop_drop_check(dir, f->views, f->count) == RUBRAVIEW_DROP_OK;
}

/* What was dragged, let go on folder `dir`: moved (a left drag; Ctrl copies), or for a right drag a menu asks. */
static void folder_dropped(app_state_t *app, const proven_u8str_view_t *views, size_t count, proven_u8str_view_t dir, bool copy, bool right,
                           double x, double y) {
    if (!right) {
        (void)filejob_start(app, dir, views, count, !copy, -1, false);
        return;
    }
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, count, sizeof(proven_u8str_view_t));
    if (!proven_is_ok(res.err)) return;
    app->drop_pending = (proven_u8str_view_t *)(void *)res.value.ptr;
    for (size_t i = 0; i < count; ++i) app->drop_pending[i] = app_keep(app, views[i]);
    app->drop_pending_count = count;
    app->drop_dir = app_keep(app, dir);
    chooser_open_drop(app, x, y);
}

/* ---- RV-295: let go on a folder, carried by our jobs ---- */

typedef struct apart {
    pick_t *pick;
    char target[RUBRAVIEW_ARCHIVE_PATH];
    bool moving;
} apart_t;

static apart_t *g_apart;   /* the one between its extraction and its file job */

/* RV-380 (R414.2; owner, 2026-12-04: answered "대상에 바로 풀기"): written straight into the folder it was let go on, by
   one extraction job in one window (names already there asked there), not into our folder and then copied by a second
   job: a large file is written once. A move then takes out of the archive what arrived whole. */
static void apart_told(app_state_t *app, const archwork_told_t *how, void *ctx) {
    apart_t *a = ctx;
    if (a != g_apart) return;
    g_apart = NULL;
    pick_t *p = a->pick;
    bool arrived = how->result == RUBRAVIEW_ARCHIVE_DONE && how->failed == 0 && how->skipped == 0;
    if (a->moving && arrived) {
        proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, p->count, sizeof(proven_u8str_view_t));
        if (proven_is_ok(res.err)) {
            proven_u8str_view_t *names = (proven_u8str_view_t *)(void *)res.value.ptr;
            for (size_t i = 0; i < p->count; ++i) names[i] = app_keep(app, cstr(p->rels[i]));
            (void)dragout_take_out(app, p->archive, names, p->count, NULL, NULL);
        }
    } else if (a->moving) {
        osd_say(app, TU8("not everything arrived whole: the archive is left as it was"));
    }
    pick_free(p);
    rubraview_free(a);
}

static void apart_start(app_state_t *app, pick_t *p, const char *target, bool moving) {
    apart_t *a = g_apart ? NULL : rubraview_alloc_zero(1, sizeof *a);
    if (!a) { osd_say(app, TU8("another drag out of an archive is still being written: wait for it")); pick_free(p); return; }
    a->pick = p;
    a->moving = moving;
    rubraview_fmt(a->target, sizeof a->target, "{}", PROVEN_ARG(target));
    g_apart = a;
    if (!archwork_extract_into(app, p->archive, p->inner, p->only, p->only_count, a->target, apart_told, a)) {
        g_apart = NULL;
        rubraview_free(a);
        pick_free(p);
    }
}

void picker_drag_out(app_state_t *app, size_t pressed, bool right) {
    if (rubraview_pal_dragging_out() || archwork_busy(app)) return;
    pick_t *p = pick_make(app, pressed);
    if (!p) return;
    proven_u8str_view_t *views = pick_views(app, p);
    uint32_t allowed = rubraview_dragout_effects(p->from_archive, p->movable, right);
    drag_ctx_t ctx = { .app = app, .pick = p, .right = right };
    /* RV-227: files on disk may be let go on the basket button; RV-320: an archive's entries too, kept by their names */
    int32_t win_w = 0, win_h = 0;
    rubraview_pal_window_get_size(app->window, &win_w, &win_h);
    rubraview_pal_rect_t basket = picker_basket_rect(app, rubraview_pal_window_dpi_scale(app->window), (double)win_w, 0);
    rubraview_pal_window_set_own_drop(app->window, picker_basket_shown(app), basket.x, basket.y, basket.width, basket.height);
    folder_drop_t fd = { .app = app, .views = views, .count = p->count };
    if (views && !p->from_archive) rubraview_pal_window_set_own_drop_hit(app->window, folder_drop_hit, &fd);   /* RV-286 */
    uint32_t done = views ? rubraview_pal_drag_out(app->window, views, p->count, allowed, right, drag_ready, &ctx) : 0u;
    rubraview_pal_window_set_own_drop(app->window, false, 0.0, 0.0, 0.0, 0.0);
    rubraview_pal_window_set_own_drop_hit(app->window, NULL, NULL);
    double dx = 0.0, dy = 0.0;
    bool dcopy = false;
    proven_u8str_view_t dir;
    if (views && rubraview_pal_window_own_drop_point(app->window, &dx, &dy, &dcopy)) {   /* RV-286: on a folder here */
        if (folder_at(app, dx, dy, &dir)) folder_dropped(app, views, p->count, app_keep(app, dir), dcopy, right, dx, dy);
        pick_free(p);
        return;
    }
    if (views && rubraview_pal_window_own_drop_taken(app->window)) {
        proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, p->count, sizeof(proven_u8str_view_t));
        if (proven_is_ok(res.err)) {
            app->basket_pending = (proven_u8str_view_t*)(void*)res.value.ptr;
            for (size_t i = 0; i < p->count; ++i) app->basket_pending[i] = app_keep(app, p->from_archive ? cstr(p->rels[i]) : views[i]);
            app->basket_pending_count = p->count;
            if (p->from_archive) rubraview_fmt(app->basket_pending_archive, sizeof app->basket_pending_archive, "{}", PROVEN_ARG(p->archive));
            else app->basket_pending_archive[0] = '\0';
            rubraview_pal_rect_t upper = picker_basket_rect(app, rubraview_pal_window_dpi_scale(app->window), (double)win_w, 1);
            chooser_open_basket(app, BASKET_LIST_PUT_IN, basket.x, basket.y + basket.height, upper.y);
        }
        pick_free(p);
        return;
    }
    if (ctx.apart) {   /* RV-295: our two jobs, one after the other */
        apart_start(app, p, ctx.target, ctx.moving);
        return;
    }
    if (done & RUBRAVIEW_DROP_PENDING) {   /* RV-226: the target takes them on its own thread; the viewer goes on */
        g_async_pick = p;
        g_async_since = rubraview_pal_time_now_seconds();
        return;
    }
    drag_done(app, p, done);
}

/* ---- the clipboard ---- */

static out_job_t *g_clip_job;    /* being written out for the clipboard */
static bool g_clip_moving;
static pick_t *g_clip_pick;      /* on the clipboard now, from an archive */

static void clip_forget(void) {
    pick_free(g_clip_pick);
    g_clip_pick = NULL;
}

static bool g_clip_cut_asked;    /* RV-377: Ctrl+X pressed: copied all the same, and said so */

/* Ctrl+C / Ctrl+X inside an archive: written out now (Windows reads the clipboard as soon as it is set).
   RV-377 (R412.2; owner, 2026-12-03: "Ctrl+X(압축파일 내에서는 그냥 복사로 작용)"): Ctrl+X copies too; a paste never
   changes the archive (D-278's cut by the clipboard ends; a right drag's Move out of it stays). */
void picker_clip_put_archive(app_state_t *app, bool moving) {
    if (g_clip_job) { osd_say(app, TU8("still taking the last ones out (Esc stops it)")); return; }
    g_clip_cut_asked = moving;
    moving = false;
    size_t focus = app->picker.focus;
    rubraview_picker_operand_t op = picker_operand(app);   /* R364 */
    pick_t *p = pick_make(app, op.ticked ? SIZE_MAX : op.one != SIZE_MAX ? op.one : focus);
    if (!p) { osd_say(app, TU8("pick some files first")); return; }
    g_clip_job = out_start(app, p);
    if (!g_clip_job) { pick_free(p); return; }
    g_clip_moving = moving;
    /* RV-381: they are on the clipboard once they are written out: a paste elsewhere before that finds nothing, not
       what was copied before them */
    rubraview_pal_clipboard_clear(app->window);
    osd_say(app, TU8("taking them out of the archive..."));
}

bool dragout_clip_writing(void) { return g_clip_job != NULL; }

/* RV-380 (R414.2): our own Ctrl+V into a folder of what an archive put on the clipboard: extracted straight into the
   folder by one extraction (names asked there), not copied on from our folder by a second job. True when it was ours
   (started, or refused and said). */
bool dragout_clip_paste_into(app_state_t *app, proven_u8str_view_t dir) {
    pick_t *p = g_clip_pick;
    if (!p || !p->from_archive || p->only_count == 0 || !rubraview_pal_clipboard_is_ours()) return false;
    if (archwork_busy(app)) { osd_say(app, TU8("an archive is already being worked on (Esc stops it)")); return true; }
    char d[RUBRAVIEW_ARCHIVE_PATH];
    if (dir.size == 0 || dir.size >= sizeof d) return false;
    proven_sys_mem_copy(d, dir.ptr, dir.size);
    d[dir.size] = '\0';
    if (!archwork_extract_into(app, p->archive, p->inner, p->only, p->only_count, d, NULL, NULL)) osd_say(app, TU8("could not put the file there"));
    return true;
}

/* Our own Ctrl+V took a cut of ours: the same as Explorer's paste saying it moved. */
void dragout_clip_pasted(app_state_t *app) {
    if (g_clip_pick && g_clip_moving && rubraview_pal_clipboard_is_ours()) {
        cut_arrived(app, g_clip_pick);
        clip_forget();
    }
}

bool dragout_stop(app_state_t *app) {
    if (!g_clip_job) return false;
    atomic_store(&g_clip_job->ex.cancel, true);
    osd_say(app, TU8("stopping..."));
    return true;
}

bool dragout_busy(void) { return g_clip_job != NULL || g_cut != NULL || g_cut_asked || g_pending != NULL; }

/* Each pass: the writing out for the clipboard, a paste of a cut told back, the archive written without them. */
void dragout_poll(app_state_t *app, bool quitting) {
    if (g_clip_job) {
        out_job_t *j = g_clip_job;
        if (quitting) atomic_store(&j->ex.cancel, true);
        if (!quitting && !InterlockedCompareExchange(&j->done, 0, 0)) {
            uint64_t done = atomic_load(&j->ex.done), total = atomic_load(&j->ex.total);
            char line[128];
            rubraview_fmt(line, sizeof line, T("taking them out of the archive... {} %  (Esc stops it)"), PROVEN_ARG(total ? (int)(done * 100u / total) : 0));
            osd_say(app, cstr(line));
        } else {
            g_clip_job = NULL;
            bool ok = out_end(app, j);
            pick_t *p = j->pick;
            rubraview_free(j);
            if (ok && !quitting) {
                proven_u8str_view_t *views = pick_views(app, p);
                if (views && rubraview_pal_clipboard_set_files_told(app->window, views, p->count, g_clip_moving)) {
                    clip_forget();
                    g_clip_pick = p;
                    p = NULL;
                    char line[128];
                    rubraview_fmt(line, sizeof line, g_clip_moving ? T("{} to move: Ctrl+V in another folder")
                                                   : g_clip_cut_asked ? T("{} to copy (out of an archive Ctrl+X copies): Ctrl+V where they go")
                                                                      : T("{} to copy: Ctrl+V where they go"),
                                  PROVEN_ARG(g_clip_pick->count));
                    osd_say(app, cstr(line));
                } else {
                    osd_say(app, TU8("the clipboard would not take it"));
                }
            }
            pick_free(p);
        }
    }
    if (g_clip_pick && !quitting) {
        uint32_t said = rubraview_pal_clipboard_said();
        if ((said & RUBRAVIEW_DROP_MOVE) && g_clip_moving) {
            move_told(app, g_clip_pick);
            g_clip_pick = NULL;
        } else if (!rubraview_pal_clipboard_is_ours()) {
            clip_forget();   /* something else was copied since */
        }
    }
    if (g_async_pick) {   /* RV-226: has the target said what it did? */
        uint32_t done = 0;
        if (!quitting && rubraview_pal_drag_out_finished(&done)) {
            pick_t *p = g_async_pick;
            g_async_pick = NULL;
            drag_done(app, p, done);
        } else if (quitting || rubraview_pal_time_now_seconds() - g_async_since > RUBRAVIEW_DRAGOUT_ASYNC_WAIT) {
            rubraview_pal_drag_out_forget();   /* unheard: nothing taken out of an archive */
            pick_free(g_async_pick);
            g_async_pick = NULL;
        }
    }
    if (!g_cut && (!g_cut_asked || quitting)) pending_poll(app, quitting);
    if (g_cut) {
        cut_job_t *c = g_cut;
        if (quitting) atomic_store(&c->job.cancel, true);
        if (!quitting && !InterlockedCompareExchange(&c->done, 0, 0)) return;
        WaitForSingleObject(c->thread, INFINITE);
        CloseHandle(c->thread);
        g_cut = NULL;
        bool replaced = false;
        if (!quitting && c->result == RUBRAVIEW_ARCEDIT_OK) replaced = cut_finish(app, c);
        else if (!quitting) osd_say(app, cstr(rubraview_arcedit_result_text((rubraview_arcedit_result_t)c->result)));
        else (void)rubraview_pal_fs_delete(cstr(c->out));
        if (c->told && !quitting) c->told(app, replaced, c->told_ctx);   /* RV-320 */
        rubraview_arcedit_job_free(&c->job);
        rubraview_free(c->entries);
        rubraview_free(c);
    }
}

/* The end: ours off the clipboard (never written out for it), our folders gone. An older run's: dragout_sweep. */
void dragout_quit(app_state_t *app) {
    /* RV-226: a target still copying out of our folders keeps them: dragout_sweep takes them a day later */
    bool still_taken = g_async_pick != NULL;
    dragout_poll(app, true);
    /* RV-379 (owner, 2026-12-04: "Ctrl+C나 Ctrl+X로 복사했을 때, 탐색기나 다른 앱으로 가서 Ctrl+V 해도 잘 붙여넣게 ... 압축파일 내의
       파일들도요"): what an archive gave the clipboard stays pasteable after the viewer ends (VM: it was emptied and its
       folder removed): the clipboard flushed, its folder left for dragout_sweep (a day later), as a drag's is. */
    char kept[RUBRAVIEW_ARCHIVE_PATH] = "";
    if (g_clip_pick && g_clip_pick->dest[0]) rubraview_fmt(kept, sizeof kept, "{}", PROVEN_ARG(cstr(g_clip_pick->dest)));
    clip_forget();
    if (!kept[0] || !rubraview_pal_clipboard_keep()) { kept[0] = '\0'; rubraview_pal_clipboard_let_go(); }
    for (size_t i = 0; i < g_made_count; ++i) {
        bool on_clipboard = kept[0] && rubraview_path_same(cstr(g_made[i]), cstr(kept));
        if (!still_taken && !on_clipboard) (void)rubraview_pal_fs_delete_tree(cstr(g_made[i]));
        rubraview_free(g_made[i]);
    }
    rubraview_free(g_made);
    g_made = NULL;
    g_made_count = 0;
}

void dragout_sweep(app_state_t *app) {
    char probe[RUBRAVIEW_ARCHIVE_PATH];
    if (!arc_temp_path(probe, sizeof probe, "out", PROVEN_LIT("x"))) return;
    proven_u8str_view_t temp = rubraview_path_dirname(cstr(probe));
    rubraview_fs_listing_t listing = rubraview_pal_fs_list_dir(app->arena, temp);
    int64_t now = (int64_t)time(NULL);
    for (size_t i = 0; i < listing.count; ++i) {
        const rubraview_fs_entry_t *e = &listing.entries[i];
        if (!e->is_directory || e->name.size < 14 || proven_sys_mem_cmp(e->name.ptr, "rubraview-out-", 14) != 0) continue;
        if (now - e->mtime > 24 * 3600) (void)rubraview_pal_fs_delete_tree(e->path);
    }
}
