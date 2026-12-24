/*
 * RV-376 (R411; owner, 2026-12-03: "파일 삭제한거 Ctrl+Z로 되돌리는 기능이 있으면 좋겠습니다. 그와 더불어 제대로 된
 * Undo/Redo List가 있으면 좋겠어요 ... 되돌릴 수 없는 일이 있을 경우에는 안내 메시지를 내고 Ctrl+Z를 일회 소모";
 * answered: a history for each window and its session, a panel inside the main window, Edit's undo stays in Edit,
 * file operations only): the window's one history of what it did to files (core `fhistory`), recorded where each
 * thing is done, undone with Ctrl+Z, redone with Ctrl+Y or Ctrl+Shift+Z, listed in a panel (Ctrl+H) where a click on
 * a row goes to just after it.
 *
 * What is recorded: a file or folder deleted to the Recycle Bin (found there afterwards: T643), deleted for good, moved,
 * renamed, copied, a folder made, an archive written again (its file before kept beside it as `name.rvold.<n>`,
 * within a budget), and the steps of a copy or a move done by the job process. Sidecars go with their files.
 */
#include "app.h"
#include "rubraview/fhistory.h"
#include "rubraview/jobnote.h"
#include "rubraview/lyricbox.h"
#include <time.h>

void history_remember(app_state_t *app);
void unload_all_pages(app_state_t *app);
void source_close(app_state_t *app);
void pages_follow(app_state_t *app, const proven_u8str_view_t *gone, size_t gone_n, const proven_u8str_view_t *came, size_t came_n,
                  size_t at, bool show);
bool view_deep(const app_state_t *app);
void arc_reopen_at(app_state_t *app, proven_u8str_view_t path, size_t page);
bool dragout_busy(void);
void info_local_time(char *buf, size_t cap, int64_t unix_seconds);

#define UH_PATH 2048

static void zstr(char *out, size_t cap, proven_u8str_view_t v) {
    size_t n = v.size < cap - 1 ? v.size : cap - 1;
    if (n) proven_sys_mem_copy(out, v.ptr, n);
    out[n] = '\0';
}

/* ---- the files, through the PAL (fhistfs.c) ---- */

static rubraview_fhist_fs_t fs_of(app_state_t *app) { return fhist_fs_platform(app->arena); }

/* ---- RV-378 (R411.14): the record of the kept files, for the next viewer when this one crashes ---- */

#define UH_RECORD_MAX (8u << 20)   /* a record past this is read by no one: left alone */
static size_t   g_rec_count = SIZE_MAX;
static uint64_t g_rec_bytes;
static uint32_t g_rec_serial;

/* `<settings folder>\jobs`, and this viewer's record in it. */
static bool kept_record_path(app_state_t *app, char *dir, size_t dcap, char *file, size_t fcap) {
    proven_u8str_view_t base = rubraview_path_dirname(app->settings_path);
    uint64_t started = 0;
    uint32_t pid = rubraview_pal_process_self(&started);
    int d = base.size ? rubraview_fmt(dir, dcap, "{}\\jobs", PROVEN_ARG(base)) : -1;
    int f = d > 0 && (size_t)d < dcap ? rubraview_fmt(file, fcap, "{}\\{}-{}.kept", PROVEN_ARG(cstr(dir)), PROVEN_ARG(pid), PROVEN_ARG(started)) : -1;
    return f > 0 && (size_t)f < fcap;
}

/* Written again when what is kept changed; removed when nothing is (or `gone`: the program's end). */
static void kept_record(app_state_t *app, bool gone) {
    if (choose_mode_on()) return;   /* RV-314: a choosing window writes none of the viewer's files */
    size_t n = gone ? 0 : rubraview_fhist_kept_count(&app->fhist);
    if (!gone && n == g_rec_count && app->fhist.kept_bytes == g_rec_bytes && app->fhist.next_serial == g_rec_serial) return;
    char dir[UH_PATH], file[UH_PATH];
    if (!kept_record_path(app, dir, sizeof dir, file, sizeof file)) return;
    g_rec_count = n;
    g_rec_bytes = app->fhist.kept_bytes;
    g_rec_serial = app->fhist.next_serial;
    if (n == 0) { if (rubraview_pal_fs_exists(cstr(file))) (void)rubraview_pal_fs_delete(cstr(file)); return; }
    uint64_t started = 0;
    uint32_t pid = rubraview_pal_process_self(&started);
    size_t len = rubraview_fhist_kept_text(&app->fhist, pid, started, NULL, 0);
    char *text = len ? rubraview_alloc(len + 1) : NULL;
    if (!text) return;
    (void)rubraview_fhist_kept_text(&app->fhist, pid, started, text, len + 1);
    if (rubraview_pal_fs_exists(cstr(dir)) || rubraview_pal_fs_make_dirs(cstr(dir)))
        (void)rubraview_pal_fs_write_file(cstr(file), rubraview_bytes_view(text, (int)len));
    rubraview_free(text);
}

/* Whether `path` is listed by one of the records of `texts` (viewers still running). */
static bool listed_by(proven_u8str_view_t path, const proven_u8str_view_t *texts, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        size_t at = 0;
        proven_u8str_view_t other;
        while (rubraview_fhist_kept_next(texts[i], &at, &other)) if (rubraview_path_same(other, path)) return true;
    }
    return false;
}

/* The records of viewers that ended without removing their kept files (a crash, a kill): those files removed — only
   `.rvold.<n>` names, only ones no running viewer lists — then the record. Ours and running ones are left. */
void app_undo_sweep(app_state_t *app) {
    if (choose_mode_on()) return;
    char dir[UH_PATH], mine[UH_PATH];
    if (!kept_record_path(app, dir, sizeof dir, mine, sizeof mine) || !rubraview_pal_fs_exists(cstr(dir))) return;
    rubraview_scratch_t sc;
    proven_arena_t *sa = scratch_begin(app, &sc, 1u << 20);
    if (!sc.block) return;   /* no scratch to read into: never into the window's own arena, which is not given back */
    rubraview_fs_listing_t list = rubraview_pal_fs_list_dir(sa, cstr(dir));
    size_t others = 0;
    for (size_t i = 0; i < list.count; ++i)
        others += !list.entries[i].is_directory && proven_u8str_view_eq(rubraview_path_ext(list.entries[i].name), PROVEN_LIT(".kept")) &&
                  !rubraview_path_same(list.entries[i].path, cstr(mine));
    if (others == 0) { scratch_end(app, &sc); return; }   /* the usual case, once a minute */
    scratch_end(app, &sc);   /* room for the records themselves */
    sa = scratch_begin(app, &sc, 4u * UH_RECORD_MAX);
    if (!sc.block) return;
    list = rubraview_pal_fs_list_dir(sa, cstr(dir));
    proven_u8str_view_t *texts = list.count ? rubraview_alloc_zero(list.count, sizeof *texts) : NULL;
    bool *stale = list.count ? rubraview_alloc_zero(list.count, sizeof *stale) : NULL;
    size_t live = 0, removed = 0, records = 0;
    if (list.count && (!texts || !stale)) list.count = 0;
    for (size_t i = 0; i < list.count; ++i) {   /* read each record; which are left behind */
        const rubraview_fs_entry_t *e = &list.entries[i];
        if (e->is_directory || !proven_u8str_view_eq(rubraview_path_ext(e->name), PROVEN_LIT(".kept"))) continue;
        proven_u8str_view_t text = rubraview_pal_fs_read_file(sa, e->path, UH_RECORD_MAX);
        rubraview_jobnote_t note = { 0 };
        if (!rubraview_fhist_kept_owner(text, &note.pid, &note.started)) continue;   /* not read whole, or not one: left */
        texts[i] = text;
        uint64_t running_started = 0;
        bool running = rubraview_pal_process_started(note.pid, &running_started);
        stale[i] = !rubraview_path_same(e->path, cstr(mine)) && rubraview_jobnote_stale(&note, running, running_started);
        if (!stale[i]) live++;
    }
    proven_u8str_view_t *alive = live ? rubraview_alloc_zero(live, sizeof *alive) : NULL;
    size_t na = 0;
    for (size_t i = 0; alive && i < list.count; ++i) if (texts[i].size && !stale[i]) alive[na++] = texts[i];
    for (size_t i = 0; i < list.count && (live == 0 || alive); ++i) {
        if (!stale[i]) continue;
        size_t at = 0;
        proven_u8str_view_t path;
        while (rubraview_fhist_kept_next(texts[i], &at, &path)) {
            if (!rubraview_fhist_kept_name_ok(path) || !rubraview_pal_fs_exists(path) || listed_by(path, alive, na)) continue;
            if (rubraview_pal_fs_delete(path)) {
                removed++;
                char line[UH_PATH + 128];
                int w = rubraview_fmt(line, sizeof line, T("an archive's earlier file left by a viewer that did not end as it should was removed: {}"), PROVEN_ARG(path));
                if (w > 0) app_log(app, "file", rubraview_bytes_view(line, (size_t)w < sizeof line ? w : (int)sizeof line - 1));
            }
        }
        (void)rubraview_pal_fs_delete(list.entries[i].path);
        records++;
    }
    rubraview_free(alive);
    rubraview_free(texts);
    rubraview_free(stale);
    scratch_end(app, &sc);
    (void)records;
    (void)removed;
}

/* ---- recording ---- */

static void add_step(app_state_t *app, uint32_t batch, size_t index, rubraview_fhist_step_t *s, const char *id_of) {
    if (id_of && id_of[0]) (void)rubraview_pal_fs_identity(cstr(id_of), &s->id);
    rubraview_fhist_fs_t fs = fs_of(app);
    if (!rubraview_fhist_add(&app->fhist, &fs, batch, (double)time(NULL), index, s))
        app_log(app, "file", TU8("no memory left for the undo history: that step is not kept"));
    kept_record(app, false);   /* RV-378: a new entry may have dropped kept files, or this one kept one */
}

/* What was a rubraview_file_action_t (the old stack's), kept as a step. A recycle is looked for in the bin now: call
   it right after the recycle. */
void app_undo_push(app_state_t *app, rubraview_file_action_t a) {
    char from[UH_PATH], to[UH_PATH], bin[UH_PATH] = "";
    zstr(from, sizeof from, a.source_path);
    zstr(to, sizeof to, a.target_path);
    rubraview_fhist_step_t s = { .from = from, .sidecar = a.sidecar };
    const char *id_of = NULL;
    switch (a.op) {
        case RUBRAVIEW_FILE_OP_RECYCLE:
            if (rubraview_pal_fs_recycled_where(bin, sizeof bin)) { s.op = RUBRAVIEW_FHIST_RECYCLE; s.bin = bin; id_of = bin; }
            else s.op = RUBRAVIEW_FHIST_PURGE;   /* not found in the bin: nothing to bring it back from */
            break;
        case RUBRAVIEW_FILE_OP_PURGE:
            s.op = RUBRAVIEW_FHIST_PURGE;
            break;
        case RUBRAVIEW_FILE_OP_MOVE:
        case RUBRAVIEW_FILE_OP_RENAME:
            s.op = RUBRAVIEW_FHIST_MOVE;
            s.to = to;
            id_of = to;
            break;
        case RUBRAVIEW_FILE_OP_COPY:
            s.op = RUBRAVIEW_FHIST_COPY;
            s.to = to;
            id_of = to;
            break;
    }
    add_step(app, a.batch, a.playlist_index, &s, id_of);
}

/* A step of a job's (another process): a recycle there found in the bin by its path and the job's start. */
void app_undo_job_step(app_state_t *app, uint32_t batch, rubraview_fhist_op_t op, proven_u8str_view_t from, proven_u8str_view_t to,
                       uint64_t since, bool sidecar) {
    char f[UH_PATH], t[UH_PATH], bin[UH_PATH] = "";
    zstr(f, sizeof f, from);
    zstr(t, sizeof t, to);
    rubraview_fhist_step_t s = { .op = op, .from = f, .to = t, .sidecar = sidecar };
    const char *id_of = t;
    if (op == RUBRAVIEW_FHIST_RECYCLE) {
        s.to = NULL;
        if (rubraview_pal_fs_bin_find(from, since, bin, sizeof bin)) { s.bin = bin; id_of = bin; }
        else { s.op = RUBRAVIEW_FHIST_PURGE; id_of = NULL; }
    }
    if (op == RUBRAVIEW_FHIST_MADE || op == RUBRAVIEW_FHIST_NEW_FOLDER) s.from = NULL;
    add_step(app, batch, 0, &s, id_of);
}

/* A file a job replaced at `target`: in the bin under its staging name (rubraview_pal_fs_bin_find_replaced); back to
   `target` when the copy over it has gone. Not found: recorded as gone for good, which is said at its undo. */
void app_undo_job_replaced(app_state_t *app, uint32_t batch, proven_u8str_view_t target, uint64_t since, bool sidecar) {
    char t[UH_PATH], bin[UH_PATH] = "";
    zstr(t, sizeof t, target);
    rubraview_fhist_step_t s = { .op = RUBRAVIEW_FHIST_RECYCLE, .from = t, .sidecar = sidecar };
    const char *id_of = NULL;
    if (rubraview_pal_fs_bin_find_replaced(target, since, bin, sizeof bin)) { s.bin = bin; id_of = bin; }
    else s.op = RUBRAVIEW_FHIST_PURGE;
    add_step(app, batch, 0, &s, id_of);
}

/* RV-378 (R411.11): Settings › Files › Kept for undo, in megabytes (2048 at first). Looked at when an archive's earlier
   file is kept, not when the setting changes: a slider dragged through a small value would let go of files for good. */
static uint64_t keep_mb(app_state_t *app) {
    double mb = rubraview_settings_get(&app->settings, PROVEN_LIT("archive"), PROVEN_LIT("undo_keep_mb"));
    return mb > 0.0 ? (uint64_t)llround(mb) : 0;
}

/* An archive written again, its file before left as `kept` (name.rvold.<n> or legacy name.rvold):
   registered directly when already named `.rvold.<n>`, else renamed to a name of its own, and kept for undo
   within the budget. Never deletes `kept` on failure. Returns true iff the undo step is active after trim. */
bool app_undo_archive(app_state_t *app, proven_u8str_view_t archive, proven_u8str_view_t kept, uint32_t batch) {
    char a[UH_PATH], own[UH_PATH];
    zstr(a, sizeof a, archive);
    if (kept.size == 0 || !rubraview_pal_fs_exists(kept)) return false;
    bool named = false;
    if (rubraview_fhist_kept_name_ok(kept) && kept.size < sizeof own) {
        proven_sys_mem_copy(own, kept.ptr, kept.size);
        own[kept.size] = '\0';
        named = true;
    } else {
        for (uint32_t n = app->fhist.next_serial + 1; !named && n < app->fhist.next_serial + 10000; ++n) {
            int w = rubraview_fmt(own, sizeof own, "{}.rvold.{}", PROVEN_ARG(archive), PROVEN_ARG(n));
            if (w <= 0 || (size_t)w >= sizeof own) break;
            named = !rubraview_pal_fs_exists(cstr(own)) && rubraview_pal_fs_move(kept, cstr(own));
        }
    }
    if (!named) return false;
    rubraview_fhist_id_t was = { 0 };
    (void)rubraview_pal_fs_identity(cstr(own), &was);
    rubraview_fhist_step_t s = { .op = RUBRAVIEW_FHIST_ARCHIVE, .from = a, .to = own, .bytes = was.size };
    add_step(app, batch, 0, &s, a);
    uint64_t free_bytes = 0;
    bool have_free = rubraview_pal_fs_free_bytes(rubraview_path_dirname(archive), &free_bytes);
    uint64_t budget = rubraview_fhist_budget(keep_mb(app), have_free, free_bytes);
    rubraview_fhist_fs_t fs = fs_of(app);
    uint64_t before = app->fhist.kept_bytes;
    rubraview_fhist_trim(&app->fhist, &fs, budget);
    if (app->fhist.kept_bytes < before && app->fhist.kept_bytes < was.size)   /* even this one did not fit */
        app_log(app, "file", TU8("an archive's earlier file was let go: it was more than the space kept for undo"));
    kept_record(app, false);
    if (app->fhist.count > 0) {
        const rubraview_fhist_entry_t *e = &app->fhist.entries[app->fhist.count - 1];
        if (e->count > 0) {
            const rubraview_fhist_step_t *st = &e->steps[e->count - 1];
            return st->op == RUBRAVIEW_FHIST_ARCHIVE && st->bytes > 0 && st->to &&
                   rubraview_path_same(cstr(st->to), cstr(own));
        }
    }
    return false;
}

/* The end of the program: the archives' earlier files removed (D-89's .rvold went at the end too). */
void app_undo_quit(app_state_t *app) {
    rubraview_fhist_fs_t fs = fs_of(app);
    rubraview_fhist_clear(&app->fhist, &fs);
    kept_record(app, true);   /* RV-378: nothing kept is left for the next viewer to sweep */
}

/* ---- words ---- */

static proven_u8str_view_t leaf(const char *p) { return p ? rubraview_path_basename(cstr(p)) : PROVEN_LIT(""); }

static proven_u8str_view_t why_words(rubraview_fhist_why_t why) {
    switch (why) {
        case RUBRAVIEW_FHIST_WHY_PURGED:      return TU8("nothing keeps a file deleted for good");
        case RUBRAVIEW_FHIST_WHY_GONE:        return TU8("it is no longer where it was put");
        case RUBRAVIEW_FHIST_WHY_CHANGED:     return TU8("another file is there now");
        case RUBRAVIEW_FHIST_WHY_NOT_IN_BIN:  return TU8("the Recycle Bin no longer has it");
        case RUBRAVIEW_FHIST_WHY_NOT_EMPTY:   return TU8("the folder has files in it now");
        case RUBRAVIEW_FHIST_WHY_SNAPSHOT:    return TU8("the archive's earlier file was let go to save space");
        case RUBRAVIEW_FHIST_WHY_NO_BIN:      return TU8("there is no Recycle Bin there");
        case RUBRAVIEW_FHIST_WHY_FAILED:
        case RUBRAVIEW_FHIST_WHY_NONE:        break;
    }
    return TU8("Windows would not do it");
}

/* A job's steps name every file and folder it made; the entry is said by what was picked: the folder the steps share
   (`dir`, by where they went), and the items right under it (how many; the first's name). */
static size_t tops_of(const rubraview_fhist_entry_t *e, rubraview_fhist_op_t op, proven_u8str_view_t *dir, proven_u8str_view_t *first) {
    proven_u8str_view_t d = { 0 };
    bool any = false;
    for (size_t i = 0; i < e->count; ++i) {   /* the folder every path is under */
        const rubraview_fhist_step_t *s = &e->steps[i];
        if (s->sidecar || (s->op != op && s->op != RUBRAVIEW_FHIST_NEW_FOLDER)) continue;
        const char *p = s->to;
        if (!p) continue;
        proven_u8str_view_t v = cstr(p);
        if (!any) { d = rubraview_path_dirname(v); any = true; continue; }
        while (d.size > 0 && !(v.size > d.size && rubraview_path_same((proven_u8str_view_t){ .ptr = v.ptr, .size = d.size }, d) &&
                               rubraview_path_is_sep((char)v.ptr[d.size])))
            d = rubraview_path_dirname(d).size < d.size ? rubraview_path_dirname(d) : (proven_u8str_view_t){ 0 };
    }
    size_t n = 0;
    proven_u8str_view_t seen[8];
    *dir = d;
    *first = (proven_u8str_view_t){ 0 };
    for (size_t i = 0; any && i < e->count; ++i) {   /* the distinct names right under it */
        const rubraview_fhist_step_t *s = &e->steps[i];
        if (s->sidecar || (s->op != op && s->op != RUBRAVIEW_FHIST_NEW_FOLDER)) continue;
        const char *p = s->to;
        if (!p) continue;
        proven_u8str_view_t v = cstr(p);
        if (v.size <= d.size + 1) continue;
        proven_u8str_view_t rest = { .ptr = v.ptr + d.size + 1, .size = v.size - d.size - 1 };
        size_t k = 0;
        while (k < rest.size && !rubraview_path_is_sep((char)rest.ptr[k])) k++;
        proven_u8str_view_t top = { .ptr = rest.ptr, .size = k };
        bool known = false;
        for (size_t j = 0; j < n && j < 8; ++j) known = known || proven_u8str_view_eq(seen[j], top);
        if (known) continue;
        if (n < 8) seen[n] = top;
        if (n == 0) *first = top;
        n++;
    }
    return n;
}

/* The entry in a few words: what was done most, to one by its name or to how many, and where. */
size_t undo_entry_label(const rubraview_fhist_entry_t *e, char *out, size_t cap) {
    static const rubraview_fhist_op_t ORDER[] = { RUBRAVIEW_FHIST_ARCHIVE, RUBRAVIEW_FHIST_MOVE, RUBRAVIEW_FHIST_COPY, RUBRAVIEW_FHIST_MADE,
                                                  RUBRAVIEW_FHIST_RECYCLE, RUBRAVIEW_FHIST_PURGE, RUBRAVIEW_FHIST_NEW_FOLDER };
    out[0] = '\0';
    if (!e || e->count == 0) return 0;
    rubraview_fhist_op_t op = RUBRAVIEW_FHIST_MOVE;
    size_t n = 0;
    const rubraview_fhist_step_t *one = NULL;
    for (size_t k = 0; k < sizeof ORDER / sizeof *ORDER && n == 0; ++k) {
        for (size_t i = 0; i < e->count; ++i) {
            const rubraview_fhist_step_t *s = &e->steps[i];
            bool same = s->op == ORDER[k] || (ORDER[k] == RUBRAVIEW_FHIST_RECYCLE && s->op == RUBRAVIEW_FHIST_PURGE);
            if (!same || (s->sidecar && e->count > 1)) continue;
            if (!one) one = s;
            n++;
        }
        if (n) op = ORDER[k];
    }
    if (!one) one = &e->steps[0], n = 1;
    int w = 0;
    proven_u8str_view_t from_dir = one->from ? rubraview_path_dirname(cstr(one->from)) : PROVEN_LIT("");
    proven_u8str_view_t to_dir = one->to ? rubraview_path_dirname(cstr(one->to)) : PROVEN_LIT("");
    proven_u8str_view_t top = leaf(op == RUBRAVIEW_FHIST_MADE ? one->to : one->from);
    if (op == RUBRAVIEW_FHIST_MOVE || op == RUBRAVIEW_FHIST_COPY || op == RUBRAVIEW_FHIST_MADE) {   /* said by what was picked */
        proven_u8str_view_t d, f;
        size_t k = tops_of(e, op, &d, &f);
        if (k > 0 && d.size > 0) { n = k; to_dir = d; if (f.size) top = f; }   /* a copy or a move keeps the item's name */
    }
    switch (op) {
        case RUBRAVIEW_FHIST_MOVE:
            if (n == 1 && e->count == 1 && rubraview_path_same(from_dir, to_dir))
                w = rubraview_fmt(out, cap, T("renamed {} to {}"), PROVEN_ARG(leaf(one->from)), PROVEN_ARG(leaf(one->to)));
            else w = n == 1 ? rubraview_fmt(out, cap, T("moved {} to {}"), PROVEN_ARG(top), PROVEN_ARG(to_dir))
                            : rubraview_fmt(out, cap, T("moved {} items to {}"), PROVEN_ARG(n), PROVEN_ARG(to_dir));
            break;
        case RUBRAVIEW_FHIST_COPY:
            w = n == 1 ? rubraview_fmt(out, cap, T("copied {} to {}"), PROVEN_ARG(top), PROVEN_ARG(to_dir))
                       : rubraview_fmt(out, cap, T("copied {} items to {}"), PROVEN_ARG(n), PROVEN_ARG(to_dir));
            break;
        case RUBRAVIEW_FHIST_MADE:
            w = n == 1 ? rubraview_fmt(out, cap, T("made {}"), PROVEN_ARG(top))
                       : rubraview_fmt(out, cap, T("made {} items in {}"), PROVEN_ARG(n), PROVEN_ARG(to_dir));
            break;
        case RUBRAVIEW_FHIST_RECYCLE:
        case RUBRAVIEW_FHIST_PURGE: {
            bool for_good = true;
            for (size_t i = 0; i < e->count; ++i) if (e->steps[i].op == RUBRAVIEW_FHIST_RECYCLE) for_good = false;
            if (for_good) w = n == 1 ? rubraview_fmt(out, cap, T("deleted {} for good"), PROVEN_ARG(leaf(one->from)))
                                     : rubraview_fmt(out, cap, T("deleted {} items for good"), PROVEN_ARG(n));
            else w = n == 1 ? rubraview_fmt(out, cap, T("deleted {}"), PROVEN_ARG(leaf(one->from)))
                            : rubraview_fmt(out, cap, T("deleted {} items"), PROVEN_ARG(n));
            break;
        }
        case RUBRAVIEW_FHIST_NEW_FOLDER:
            w = rubraview_fmt(out, cap, T("made the folder {}"), PROVEN_ARG(leaf(one->to)));
            break;
        case RUBRAVIEW_FHIST_ARCHIVE:
            w = rubraview_fmt(out, cap, T("changed the archive {}"), PROVEN_ARG(leaf(one->from)));
            break;
    }
    if (w <= 0) { out[0] = '\0'; return 0; }
    return (size_t)w < cap ? (size_t)w : cap - 1;
}

/* ---- undo and redo ---- */

/* An archive an entry writes, open as the book or listed: let go before, opened again after. */
typedef struct {
    bool book, listed;
    size_t page;
    char archive[UH_PATH], dir[UH_PATH];
} reopen_t;

static void let_go(app_state_t *app, const rubraview_fhist_entry_t *e, reopen_t *r) {
    *r = (reopen_t){ 0 };
    for (size_t i = 0; e && i < e->count; ++i) {
        const rubraview_fhist_step_t *s = &e->steps[i];
        if (s->op != RUBRAVIEW_FHIST_ARCHIVE || !s->from) continue;
        proven_u8str_view_t a = cstr(s->from);
        proven_u8str_view_t first = rubraview_page_source_first_volume(&app->source);
        if (!r->book && app->source.archive_path.size > 0 &&
            (rubraview_path_same(app->source.archive_path, a) || (first.size && rubraview_path_same(first, a)))) {
            r->book = true;
            r->page = current_page_index(app) >= 0 ? (size_t)current_page_index(app) : 0;
            zstr(r->archive, sizeof r->archive, app->source.archive_path);
            history_remember(app);
            unload_all_pages(app);
            source_close(app);
        }
        if (!r->listed && app->picker_open && app->picker_arc_path && rubraview_path_same(cstr(app->picker_arc_path), a)) {
            r->listed = true;
            zstr(r->dir, sizeof r->dir, app->picker_dir);
            if (!r->book) zstr(r->archive, sizeof r->archive, a);
        }
    }
}

/* RV-378 (R411.13): the large entry a job's process is undoing (redoing), -1 none */
static int32_t  g_job = -1;
static bool     g_job_redo;
static uint32_t g_job_serial;

static bool busy(app_state_t *app) {
    if (g_job >= 0) { osd_say(app, TU8("an undo is still running: wait for it to end")); return true; }
    if (filejob_busy()) { osd_say(app, TU8("a copy or move is still running")); return true; }
    if (app->arc_job || arcadd_busy() || dragout_busy()) { osd_say(app, TU8("an archive is still being written: try again when it is done")); return true; }
    return false;
}

/* A file at `path` is one of the folder on screen, or of those under it when they are listed too; of a list, one that went from it. */
static bool in_the_list(const app_state_t *app, proven_u8str_view_t path) {
    if (app->list_is_set) return set_gone_at(app, path) >= 0;
    proven_u8str_view_t dir = rubraview_path_dirname(path);
    if (rubraview_path_same(dir, app->source_dir)) return true;
    while (view_deep(app) && dir.size > app->source_dir.size) {
        dir = rubraview_path_dirname(dir);
        if (rubraview_path_same(dir, app->source_dir)) return true;
    }
    return false;
}

/* The screen after: the open-file screen listed again; else the file on screen followed. */
static void follow(app_state_t *app, const rubraview_fhist_entry_t *e, bool redo, const reopen_t *r) {
    if (r->book) arc_reopen_at(app, app_keep(app, cstr(r->archive)), r->page);
    if (app->picker_open) {
        if (r->listed) picker_archive_again(app, cstr(r->archive), cstr(r->dir));
        else picker_navigate(app, app->picker_dir);
        return;
    }
    if (r->book || !e || e->count == 0 || app->source_dir.size == 0) return;
    /* R445: what went from the pages and what came to them, the disk not asked */
    proven_u8str_view_t *gone = (proven_u8str_view_t *)rubraview_malloc_product(e->count, sizeof *gone, 2);
    if (!gone) return;
    proven_u8str_view_t *came = gone + e->count;
    size_t ng = 0, nc = 0;
    for (size_t i = 0; i < e->count; ++i) {
        const rubraview_fhist_step_t *s = &e->steps[i];
        if (s->sidecar || s->state != (redo ? RUBRAVIEW_FHIST_STEP_DONE : RUBRAVIEW_FHIST_STEP_UNDONE)) continue;
        bool takes = s->op == RUBRAVIEW_FHIST_MOVE || s->op == RUBRAVIEW_FHIST_RECYCLE || s->op == RUBRAVIEW_FHIST_PURGE;
        bool makes = s->op == RUBRAVIEW_FHIST_MOVE || s->op == RUBRAVIEW_FHIST_COPY || s->op == RUBRAVIEW_FHIST_MADE;
        const char *left = redo ? (takes ? s->from : NULL) : (makes ? s->to : NULL);
        const char *back = redo ? (makes ? s->to : NULL) : (takes ? s->from : NULL);
        if (left) gone[ng++] = cstr(left);
        bool rename = left && back && rubraview_path_same(rubraview_path_dirname(cstr(left)), rubraview_path_dirname(cstr(back))) &&
                      rubraview_page_source_at(&app->source, cstr(left)) >= 0;   /* its row is there under the other name */
        if (back && (rename || in_the_list(app, cstr(back)))) came[nc++] = cstr(back);
    }
    bool renamed = ng == 1 && nc == 1 && rubraview_page_source_at(&app->source, gone[0]) >= 0;   /* it stays in its place */
    if (ng + nc > 0) pages_follow(app, gone, ng, came, nc, renamed ? SIZE_MAX : e->playlist_index,
                                  e->steps[0].op == RUBRAVIEW_FHIST_MOVE || e->steps[0].op == RUBRAVIEW_FHIST_RECYCLE);   /* a copy made again is not jumped to */
    rubraview_free(gone);
}

static void say_result(app_state_t *app, bool redo, rubraview_fhist_result_t res, const rubraview_fhist_report_t *rep) {
    char label[512], line[900];
    undo_entry_label(rep->entry, label, sizeof label);
    int w = 0;
    size_t total = rep->done + rep->failed;
    switch (res) {
        case RUBRAVIEW_FHIST_NOTHING:
            osd_say(app, redo ? TU8("nothing to redo") : TU8("nothing to undo"));
            return;
        case RUBRAVIEW_FHIST_ALL:
            w = redo ? rubraview_fmt(line, sizeof line, T("redone: {}"), PROVEN_ARG(label))
                     : rep->renamed ? rubraview_fmt(line, sizeof line, T("undone: {} ({} put back under a new name: the old one was taken)"),
                                                    PROVEN_ARG(label), PROVEN_ARG(rep->renamed))
                                    : rubraview_fmt(line, sizeof line, T("undone: {}"), PROVEN_ARG(label));
            break;
        case RUBRAVIEW_FHIST_SOME:
            w = rubraview_fmt(line, sizeof line, redo ? T("{} of {} redone ({}: {}); the rest is in the log") : T("{} of {} undone ({}: {}); the rest is in the log"),
                              PROVEN_ARG(rep->done), PROVEN_ARG(total), PROVEN_ARG(leaf(rep->why_path)), PROVEN_ARG(why_words(rep->why)));
            break;
        case RUBRAVIEW_FHIST_NONE:
            if (redo && rep->failed == 0) w = rubraview_fmt(line, sizeof line, T("passed: {} (nothing of it had been undone)"), PROVEN_ARG(label));
            else if (!redo && rep->why == RUBRAVIEW_FHIST_WHY_PURGED)   /* the label says "for good" already */
                w = rubraview_fmt(line, sizeof line, T("cannot be undone: {}; Ctrl+Z goes on to the one before"), PROVEN_ARG(label));
            else w = rubraview_fmt(line, sizeof line, redo ? T("cannot be redone: {} ({}); Ctrl+Y goes on") : T("cannot be undone: {} ({}); Ctrl+Z goes on to the one before"),
                                   PROVEN_ARG(label), PROVEN_ARG(why_words(rep->why)));
            break;
    }
    if (w > 0) osd_say(app, rubraview_bytes_view(line, (size_t)w < sizeof line ? w : (int)sizeof line - 1));
    /* RV-374's log: each step that could not be, with its file and why */
    if (rep->failed && rep->entry) {
        for (size_t i = 0; i < rep->entry->count; ++i) {
            const rubraview_fhist_step_t *s = &rep->entry->steps[i];
            if (s->state != RUBRAVIEW_FHIST_STEP_CANNOT || s->sidecar) continue;
            int k = rubraview_fmt(line, sizeof line, redo ? T("not redone: {}: {}") : T("not undone: {}: {}"),
                                  PROVEN_ARG(cstr(s->from ? s->from : s->to ? s->to : "")), PROVEN_ARG(why_words(s->why)));
            if (k > 0) app_log(app, "file", rubraview_bytes_view(line, (size_t)k < sizeof line ? k : (int)sizeof line - 1));
        }
    }
}

/* RV-378: a large entry to a job's process: the cursor moved now, the files as the job goes, the entry settled at its
   end (undo_job_poll). False when it could not start: the press runs here, as it always did. */
static bool to_job(app_state_t *app, bool redo) {
    rubraview_fhist_t *h = &app->fhist;
    const rubraview_fhist_entry_t *e = rubraview_fhist_next(h, redo);
    if (!rubraview_fhist_for_job(e)) return false;
    int32_t id = filejob_undo_start(app, e, redo);
    if (id < 0) return false;
    g_job = id;
    g_job_redo = redo;
    g_job_serial = e->serial;
    (void)rubraview_fhist_begin(h, redo);
    char line[128];
    int w = rubraview_fmt(line, sizeof line, redo ? T("redoing {} files...") : T("undoing {} files..."), PROVEN_ARG(e->count));
    if (w > 0) osd_say(app, rubraview_bytes_view(line, w));
    return true;
}

/* One press: one entry back (or forward). NOTHING with `*jobbed` when a job's process took it. */
static rubraview_fhist_result_t one_step(app_state_t *app, bool redo, bool quiet, reopen_t *r, bool *jobbed) {
    rubraview_fhist_t *h = &app->fhist;
    *jobbed = to_job(app, redo);
    if (*jobbed) return RUBRAVIEW_FHIST_NOTHING;
    const rubraview_fhist_entry_t *e = redo ? (h->cursor < h->count ? &h->entries[h->cursor] : NULL) : (h->cursor ? &h->entries[h->cursor - 1] : NULL);
    reopen_t mine;
    let_go(app, e, &mine);
    if (mine.book && !r->book) { r->book = true; r->page = mine.page; proven_sys_mem_copy(r->archive, mine.archive, sizeof r->archive); }
    if (mine.listed && !r->listed) { r->listed = true; proven_sys_mem_copy(r->dir, mine.dir, sizeof r->dir); if (!r->book) proven_sys_mem_copy(r->archive, mine.archive, sizeof r->archive); }
    rubraview_fhist_fs_t fs = fs_of(app);
    rubraview_fhist_report_t rep;
    rubraview_fhist_result_t res = redo ? rubraview_fhist_redo(h, &fs, &rep) : rubraview_fhist_undo(h, &fs, &rep);
    if (!quiet || res != RUBRAVIEW_FHIST_ALL) say_result(app, redo, res, &rep);
    return res;
}

void undo_step(app_state_t *app, bool redo) {
    if (app->key_repeat) return;   /* RFC-0010: a held key undoes one, a press each */
    if (busy(app)) return;
    reopen_t r = { 0 };
    const rubraview_fhist_t *h = &app->fhist;
    const rubraview_fhist_entry_t *e = redo ? (h->cursor < h->count ? &h->entries[h->cursor] : NULL) : (h->cursor ? &h->entries[h->cursor - 1] : NULL);
    bool jobbed = false;
    rubraview_fhist_result_t res = one_step(app, redo, false, &r, &jobbed);
    if (res != RUBRAVIEW_FHIST_NOTHING) follow(app, e, redo, &r);
}

/* The list's click: to just after entry `k` (`k` == SIZE_MAX: before them all). Every entry between, one by one;
   each that cannot be is said and passed, as a press would. */
static void undo_go_to(app_state_t *app, size_t k) {
    if (busy(app)) return;
    rubraview_fhist_t *h = &app->fhist;
    size_t want = k == SIZE_MAX ? 0 : k + 1;
    if (want > h->count || want == h->cursor) return;
    reopen_t r = { 0 };
    const rubraview_fhist_entry_t *last = NULL;
    bool redo = want > h->cursor;
    size_t moved = 0;
    bool jobbed = false;
    while (h->cursor != want) {
        const rubraview_fhist_entry_t *next = redo ? &h->entries[h->cursor] : &h->entries[h->cursor - 1];
        if (one_step(app, redo, true, &r, &jobbed) == RUBRAVIEW_FHIST_NOTHING) break;
        last = next;
        moved++;
    }
    if (jobbed) {   /* RV-378: the walk stops at a large entry; its job runs, a click again goes on */
        char line[200];
        int w = rubraview_fmt(line, sizeof line, redo ? T("{} redone; a large one is being redone apart: click again when it ends")
                                                       : T("{} undone; a large one is being undone apart: click again when it ends"), PROVEN_ARG(moved));
        if (moved && w > 0) osd_say(app, rubraview_bytes_view(line, w));
        if (moved) follow(app, last, redo, &r);
        return;
    }
    if (moved > 1) {
        char line[128];
        int w = rubraview_fmt(line, sizeof line, redo ? T("{} redone") : T("{} undone"), PROVEN_ARG(moved));
        if (w > 0) osd_say(app, rubraview_bytes_view(line, w));
    } else if (moved == 1 && last) {
        char label[512], line[600];
        undo_entry_label(last, label, sizeof label);
        int w = rubraview_fmt(line, sizeof line, redo ? T("redone: {}") : T("undone: {}"), PROVEN_ARG(label));
        if (w > 0) osd_say(app, rubraview_bytes_view(line, w));
    }
    follow(app, last, redo, &r);
}

/* RV-378 (R411.13): each pass while a job's process undoes a large entry: how far on the card; at its end the entry
   settled (when the history still has it), said and followed as a press; its process gone without the answer, every
   step of it marked as not done (the folders are the truth). */
void undo_job_poll(app_state_t *app) {
    if (g_job < 0) return;
    rubraview_jobwire_progress_t p = { 0 };
    rubraview_fhist_entry_t *back = NULL;
    rubraview_jobwire_undo_done_t d = { 0 };
    int state = filejob_undo_state(g_job, &p, &back, &d);
    rubraview_fhist_t *h = &app->fhist;
    if (state == 0) {
        progress_view_t v = { .source = PROGRESS_UNDO, .files_at = (uint32_t)p.done, .files_total = (uint32_t)p.total };
        rubraview_fmt(v.title, sizeof v.title, g_job_redo ? T("Redoing {} files") : T("Undoing {} files"), PROVEN_ARG((size_t)p.total));
        rubraview_fmt(v.note, sizeof v.note, "{}", PROVEN_ARG(T("Rubraview works on meanwhile; undo waits for it")));
        progress_show(app, &v);
        return;
    }
    progress_end(app, PROGRESS_UNDO);
    if (state == 1 && back && rubraview_fhist_settle(h, g_job_serial, back)) {
        rubraview_fhist_entry_t *e = rubraview_fhist_find(h, g_job_serial);
        rubraview_fhist_report_t rep = { .entry = e, .done = (size_t)d.done, .failed = (size_t)d.failed, .renamed = (size_t)d.renamed,
                                         .why = (rubraview_fhist_why_t)d.why, .why_step = SIZE_MAX };
        if (d.why_step < e->count) {
            rep.why_step = (size_t)d.why_step;
            rep.why_path = e->steps[d.why_step].from ? e->steps[d.why_step].from : e->steps[d.why_step].to;
        }
        say_result(app, g_job_redo, (rubraview_fhist_result_t)d.result, &rep);
        reopen_t r = { 0 };
        follow(app, e, g_job_redo, &r);
    } else if (state == 1) {   /* the entry went from the list meanwhile (a new action after the undo began) */
        osd_say(app, g_job_redo ? TU8("redone, but its entry had left the list meanwhile: see the folders")
                                : TU8("undone, but its entry had left the list meanwhile: see the folders"));
    } else {
        rubraview_fhist_entry_t *e = rubraview_fhist_find(h, g_job_serial);
        for (size_t i = 0; e && i < e->count; ++i) {
            if (e->steps[i].state == RUBRAVIEW_FHIST_STEP_CANNOT) continue;
            e->steps[i].state = RUBRAVIEW_FHIST_STEP_CANNOT;
            e->steps[i].why = RUBRAVIEW_FHIST_WHY_FAILED;
        }
        if (e && !g_job_redo) e->state = RUBRAVIEW_FHIST_PASSED;
        osd_say(app, TU8("the undo's process ended without its report: see the folders (that entry cannot be undone or redone now)"));
        app_log(app, "file", PROVEN_LIT("an undo's process ended before it said how it went"));
        if (app->picker_open) picker_navigate(app, app->picker_dir);
    }
    filejob_archive_forget(g_job);
    g_job = -1;
}

/* ---- the list: a panel inside the window (R411.9) ---- */

#define UL_PAD   6.0
#define UL_GRIP  14.0
#define UL_HEAD  28.0
#define UL_ROW   26.0

static double ul_scale(app_state_t *app) { return name_scale(app); }
static double ul_row(app_state_t *app, double dpi) { return UL_ROW * dpi * ul_scale(app); }
static double ul_head(app_state_t *app, double dpi) { return UL_HEAD * dpi * ul_scale(app); }

static void ul_window(app_state_t *app, double *w, double *h) {
    int32_t ww = 0, wh = 0;
    rubraview_pal_window_get_size(app->window, &ww, &wh);
    *w = (double)ww;
    *h = (double)wh;
}

static double ul_min_w(double dpi) { return 260.0 * dpi; }
static double ul_min_h(app_state_t *app, double dpi) { return ul_head(app, dpi) + 3.0 * ul_row(app, dpi) + 2.0 * UL_PAD * dpi; }

static rubraview_rect_t ul_box(app_state_t *app, double win_w, double win_h, double dpi) {
    if (app->undo_share.known) return rubraview_lyricbox_rect(&app->undo_share, win_w, win_h, ul_row(app, dpi), ul_min_w(dpi), ul_min_h(app, dpi));
    double w = 460.0 * dpi * ul_scale(app), h = win_h * 0.6;
    rubraview_rect_t r = { win_w - w - 24.0 * dpi, win_h * 0.15, w, h };
    return rubraview_lyricbox_drag(r, 0.0, 0.0, false, win_w, win_h, ul_min_w(dpi), ul_min_h(app, dpi));
}

static rubraview_rect_t ul_close(app_state_t *app, rubraview_rect_t box, double dpi) {
    double h = ul_head(app, dpi);
    return (rubraview_rect_t){ box.x + box.width - h - 2.0 * dpi, box.y, h, h };
}

/* Rows: the newest entry first; the last row is "before all of these". */
static size_t ul_rows(const app_state_t *app) { return app->fhist.count + 1; }
static size_t ul_fit(app_state_t *app, rubraview_rect_t box, double dpi) {
    double h = box.height - ul_head(app, dpi) - 2.0 * UL_PAD * dpi;
    size_t n = h > 0.0 ? (size_t)(h / ul_row(app, dpi)) : 0;
    return n ? n : 1;
}

static void ul_clamp(app_state_t *app, size_t fit) {
    double most = ul_rows(app) > fit ? (double)(ul_rows(app) - fit) : 0.0;
    if (app->undo_scroll > most) app->undo_scroll = most;
    if (app->undo_scroll < 0.0) app->undo_scroll = 0.0;
}

void undo_list_toggle(app_state_t *app) {
    app->undo_list_open = !app->undo_list_open;
    app->undo_scroll = 0.0;
    app->undo_drag = 0;
}

bool undo_list_press(app_state_t *app, double x, double y) {
    if (!app->undo_list_open) return false;
    double w, h, dpi = rubraview_pal_window_dpi_scale(app->window);
    ul_window(app, &w, &h);
    rubraview_rect_t box = ul_box(app, w, h, dpi);
    if (!rubraview_rect_contains(box, x, y)) return false;
    if (rubraview_rect_contains(ul_close(app, box, dpi), x, y)) { app->undo_list_open = false; return true; }
    rubraview_lyricbox_part_t part = rubraview_lyricbox_hit(box, x, y, UL_PAD * dpi, UL_GRIP * dpi);
    if (part == RUBRAVIEW_LYRICBOX_GRIP || part == RUBRAVIEW_LYRICBOX_EDGE || y < box.y + ul_head(app, dpi)) {
        app->undo_drag = part == RUBRAVIEW_LYRICBOX_GRIP ? 2 : 1;
        app->undo_grab_x = x;
        app->undo_grab_y = y;
        app->undo_grab_rect = box;
        return true;
    }
    double top = box.y + ul_head(app, dpi) + UL_PAD * dpi;
    size_t row = (size_t)((y - top) / ul_row(app, dpi)) + (size_t)app->undo_scroll;
    if (y < top || row >= ul_rows(app)) return true;
    size_t count = app->fhist.count;
    undo_go_to(app, row < count ? count - 1 - row : SIZE_MAX);
    return true;
}

bool undo_list_motion(app_state_t *app, double x, double y) {
    if (!app->undo_list_open) return false;
    if (!app->undo_drag) {
        double w, h, dpi = rubraview_pal_window_dpi_scale(app->window);
        ul_window(app, &w, &h);
        if (rubraview_rect_contains(ul_box(app, w, h, dpi), x, y)) { app->pointer_x = x; app->pointer_y = y; }
        return false;
    }
    double w, h, dpi = rubraview_pal_window_dpi_scale(app->window);
    ul_window(app, &w, &h);
    rubraview_rect_t r = rubraview_lyricbox_drag(app->undo_grab_rect, x - app->undo_grab_x, y - app->undo_grab_y, app->undo_drag == 2, w, h,
                                                 ul_min_w(dpi), ul_min_h(app, dpi));
    app->undo_share = rubraview_lyricbox_share_of(r, w, h);
    app->pointer_x = x;
    app->pointer_y = y;
    return true;
}

bool undo_list_release(app_state_t *app) {
    if (!app->undo_drag) return false;
    app->undo_drag = 0;
    return true;
}

bool undo_list_wheel(app_state_t *app, double x, double y, double delta) {
    if (!app->undo_list_open) return false;
    double w, h, dpi = rubraview_pal_window_dpi_scale(app->window);
    ul_window(app, &w, &h);
    rubraview_rect_t box = ul_box(app, w, h, dpi);
    if (!rubraview_rect_contains(box, x, y)) return false;
    app->undo_scroll -= delta > 0.0 ? 3.0 : -3.0;
    ul_clamp(app, ul_fit(app, box, dpi));
    return true;
}

static void ul_text(app_state_t *app, proven_u8str_view_t text, rubraview_rect_t r, double size, uint32_t argb, rubraview_text_align_t align) {
    rubraview_pal_render_draw_text(app->renderer, text, (rubraview_pal_rect_t){ r.x, r.y, r.width, r.height }, size, argb, align);
}

void draw_undo_list(app_state_t *app, double win_w, double win_h, double dpi) {
    if (!app->undo_list_open || !app->renderer) return;
    double k = ul_scale(app);
    int before = place_font_begin(app, PF_NAME, NULL);
    rubraview_rect_t box = ul_box(app, win_w, win_h, dpi);
    rubraview_pal_rect_t pb = { box.x, box.y, box.width, box.height };
    rubraview_pal_render_fill_rect(app->renderer, pb, COLOR_BAR_FILL | 0xFF000000u, 4.0 * dpi);   /* opaque: the list behind would show through */
    rubraview_pal_render_stroke_rect(app->renderer, pb, COLOR_BOX_BORDER, 1.0, 4.0 * dpi);
    const rubraview_fhist_t *h = &app->fhist;
    rubraview_rect_t cl = ul_close(app, box, dpi);
    char title[160];
    int tl = rubraview_fmt(title, sizeof title, T("Undo history ({})  Ctrl+Z  Ctrl+Y"), PROVEN_ARG(h->count));
    if (tl > 0) ul_text(app, rubraview_bytes_view(title, tl), (rubraview_rect_t){ box.x + 10.0 * dpi, box.y, box.width - cl.width - 14.0 * dpi, ul_head(app, dpi) },
                        12.0 * dpi * k, THEMED(TEXT, 0xB0F0F0F0u), RUBRAVIEW_TEXT_LEFT);
    if (rubraview_rect_contains(cl, app->pointer_x, app->pointer_y))
        rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ cl.x, cl.y, cl.width, cl.height }, THEMED(HOVER, 0x40FFFFFFu), 3.0 * dpi);
    ul_text(app, PROVEN_LIT("\xC3\x97"), cl, 16.0 * dpi * k, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);   /* × */

    double rh = ul_row(app, dpi);
    size_t fit = ul_fit(app, box, dpi);
    ul_clamp(app, fit);
    size_t first = (size_t)app->undo_scroll;
    double top = box.y + ul_head(app, dpi) + UL_PAD * dpi, y = top;
    rubraview_pal_render_push_clip(app->renderer, (rubraview_pal_rect_t){ box.x, top, box.width, box.height - (top - box.y) - UL_PAD * dpi });
    for (size_t row = first; row < ul_rows(app) && row < first + fit; ++row, y += rh) {
        bool start = row >= h->count;
        size_t idx = start ? SIZE_MAX : h->count - 1 - row;
        const rubraview_fhist_entry_t *e = start ? NULL : &h->entries[idx];
        bool done = start ? true : idx < h->cursor;
        rubraview_rect_t rr = { box.x + 4.0 * dpi, y, box.width - 8.0 * dpi, rh };
        if (rubraview_rect_contains(rr, app->pointer_x, app->pointer_y))
            rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ rr.x, rr.y, rr.width, rr.height }, THEMED(HOVER, 0x28FFFFFFu), 3.0 * dpi);
        bool here = start ? h->cursor == 0 : idx + 1 == h->cursor;   /* the state now is just after this row */
        if (here) rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ rr.x, rr.y, 3.0 * dpi, rr.height }, COLOR_TILE_CURRENT, 0.0);
        char label[512], line[640];
        int w;
        if (start) w = rubraview_fmt(line, sizeof line, "{}", PROVEN_ARG(T("(before all of these)")));
        else {
            undo_entry_label(e, label, sizeof label);
            const char *mark = e->state == RUBRAVIEW_FHIST_PASSED ? "\xE2\x9C\x95 " : e->state == RUBRAVIEW_FHIST_PARTLY ? "! " : "";   /* ✕, ! */
            bool cannot = false;
            for (size_t i = 0; i < e->count && !cannot; ++i) cannot = e->steps[i].state == RUBRAVIEW_FHIST_STEP_CANNOT && !e->steps[i].sidecar;
            if (!mark[0] && cannot && done) mark = "! ";
            w = rubraview_fmt(line, sizeof line, "{}{}", PROVEN_ARG(mark), PROVEN_ARG(label));
        }
        uint32_t ink = done ? COLOR_TEXT : THEMED(TEXT_DIM, 0x809AA2ACu);
        if (e && e->state == RUBRAVIEW_FHIST_PASSED) ink = THEMED(DANGER, 0xC0E81123u);
        double tw = rr.width - 80.0 * dpi * k;
        char fitted[700];
        if (w > 0) ul_text(app, fit_text_measured(app->renderer, fitted, sizeof fitted, rubraview_bytes_view(line, (size_t)w < sizeof line ? w : (int)sizeof line - 1),
                                                  tw, 14.0 * dpi * k),
                           (rubraview_rect_t){ rr.x + 10.0 * dpi, rr.y, tw, rr.height }, 14.0 * dpi * k, ink, RUBRAVIEW_TEXT_LEFT);
        if (e) {   /* when: hours and minutes of the day */
            char t[40];
            info_local_time(t, sizeof t, (int64_t)e->when);
            size_t tn = proven_cstr_len(t);
            int tw2 = tn >= 19 ? 8 : 0;   /* "HH:MM:SS" of "YYYY-MM-DD HH:MM:SS" */
            if (tw2 > 0) ul_text(app, rubraview_bytes_view(t + 11, tw2), (rubraview_rect_t){ rr.x + rr.width - 74.0 * dpi * k, rr.y, 66.0 * dpi * k, rr.height },
                                 12.0 * dpi * k, THEMED(TEXT_DIM, 0xA09AA2ACu), RUBRAVIEW_TEXT_RIGHT);
        }
    }
    rubraview_pal_render_pop_clip(app->renderer);
    for (int s = 1; s <= 3; ++s) {   /* the grip */
        double o = (double)s * 4.0 * dpi;
        rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ box.x + box.width - o - 2.0 * dpi, box.y + box.height - 4.0 * dpi, 2.0 * dpi, 2.0 * dpi }, THEMED(TEXT, 0x80F0F0F0u), 0.0);
        rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ box.x + box.width - 4.0 * dpi, box.y + box.height - o - 2.0 * dpi, 2.0 * dpi, 2.0 * dpi }, THEMED(TEXT, 0x80F0F0F0u), 0.0);
    }
    place_font_end(app, before);
}

uint64_t undo_list_signature(const app_state_t *app) {
    if (!app->undo_list_open) return 0;
    uint64_t parts[] = { (uint64_t)app->fhist.count, (uint64_t)app->fhist.cursor, (uint64_t)app->fhist.next_serial,
                         (uint64_t)(int64_t)(app->undo_scroll * 10.0), (uint64_t)app->undo_drag,
                         (uint64_t)(int64_t)(app->undo_share.left * 10000.0), (uint64_t)(int64_t)(app->undo_share.top * 10000.0),
                         (uint64_t)(int64_t)(app->undo_share.width * 10000.0), (uint64_t)(int64_t)(app->undo_share.height * 10000.0),
                         (uint64_t)(int64_t)app->pointer_x, (uint64_t)(int64_t)app->pointer_y };
    uint64_t hsh = 1469598103934665603ull;
    for (size_t i = 0; i < sizeof parts / sizeof *parts; ++i) hsh = (hsh ^ parts[i]) * 1099511628211ull;
    for (size_t i = 0; i < app->fhist.count; ++i) hsh = (hsh ^ (uint64_t)app->fhist.entries[i].state) * 1099511628211ull;
    return hsh;
}
