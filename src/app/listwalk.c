/*
 * RV-392 P2 (R438, D-443; owner, 2026-12-17: "파일 재생 목록에서의 추가나 파일 재생 목록 열기 같은 동작들도 마찬가지"): what
 * is put into the list (pasted, dropped, added from Explorer or from the open-file screen) is walked on a thread of its
 * own (rubraview_walk_paths): each path asked about, each folder walked down, every file's facts kept, so the list
 * takes them without asking the disk again. The card is the folder reading's (pickernav.c, draw_read_card); Esc or
 * Cancel stops it, and what waits behind it, and the list stays as it was.
 *
 * Adds are kept in order: one walks at a time, the rest wait behind it (several files opened together in Explorer
 * arrive one launch after another). A few local files, with nothing walking, are walked at once with no card.
 *
 * What a walk was for is the list open when it was asked (`source_serial`): opened something else since, its files
 * are left out with a word. A walk's own add changes the list, and those waiting behind it follow that change.
 *
 * R438.6: a list file (.m3u8, .pls, ...) opened or added is one more of these: its text read and decoded, its rows
 * asked about (rubraview_walk_list), on the thread; what the rows give is done with by playlist_apply (opening.c).
 */
#include "app.h"
#include "rubraview/readjob.h"

#define WALK_ARENA_BYTES (128u * 1024u * 1024u)
#define WALK_QUICK_BYTES (1u * 1024u * 1024u)
#define WALK_ARENA_SPARE (4u * 1024u * 1024u)   /* less room than this: the walk stops, as at its cap */
#define WALK_DEPTH 8          /* as Include subfolders (opening.c) */
#define WALK_FILES 200000u    /* files a walk keeps at most, before the list's own cap */
#define WALK_QUICK 16         /* this many local files and no folder: walked at once, no card */
#define LIST_FILE_BYTES (8u * 1024u * 1024u)   /* a list file read at most (as before, opening.c) */

typedef struct list_walk {
    atomic_int refs, stop, found, done;
    struct list_walk *next;    /* the queue */
    uint32_t generation;
    uint32_t serial;           /* app->source_serial when asked: the list it is for */
    HWND hwnd;
    HANDLE thread;
    list_then_t then;
    char **given;              /* heap copies of the paths given */
    proven_u8str_view_t *views;
    size_t given_n;
    rubraview_walk_t walk;     /* entries on the heap, texts in `arena` */
    rubraview_playlist_t list; /* LIST_FILE_*: its rows, in `arena` */
    size_t missing, stations;
    int failed;                /* LIST_FILE_*: 1 not read or empty, 2 no rows */
    void *mem;
    proven_arena_t arena;
} list_walk_t;

static void walk_free(list_walk_t *w) {
    if (!w) return;
    for (size_t i = 0; i < w->given_n; ++i) rubraview_free(w->given[i]);
    rubraview_free(w->given);
    rubraview_free(w->views);
    rubraview_walk_free(&w->walk);
    rubraview_free(w->mem);
    if (w->thread) CloseHandle(w->thread);
    rubraview_free(w);
}

static void walk_release(list_walk_t *w) {
    if (w && atomic_fetch_sub(&w->refs, 1) == 1) walk_free(w);
}

static bool is_list_file(const list_walk_t *w) {
    return w->then.what == LIST_THEN_LIST_FILE_OPEN || w->then.what == LIST_THEN_LIST_FILE_ADD;
}

/* R438.6: the list file read, decoded (RV-157: a station's list is often in a code page, or UTF-16), parsed and its
   rows asked about. On the walk's thread. */
static void read_list_file(list_walk_t *w) {
    proven_u8str_view_t path = w->views[0];
    proven_u8str_view_t raw = rubraview_pal_fs_read_file(&w->arena, path, LIST_FILE_BYTES);
    if (raw.size == 0 || atomic_load(&w->stop)) { w->failed = 1; return; }
    size_t len = 0;
    char *decoded = list_text_decode(raw, &len);
    proven_u8str_view_t text = raw;
    if (decoded) {
        proven_result_mem_mut_t res = proven_arena_alloc(&w->arena, len + 1);
        if (proven_is_ok(res.err)) {
            proven_sys_mem_copy(res.value.ptr, decoded, len);
            text = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)res.value.ptr, .size = len };
        }
        rubraview_free(decoded);
    }
    w->list = rubraview_playlist_parse_named(&w->arena, rubraview_path_basename(path), text);
    if (w->list.count == 0) { w->failed = 2; return; }
    rubraview_walk_list(&w->walk, path, &w->list, &w->missing, &w->stations);
}

static DWORD WINAPI walk_main(LPVOID p) {
    list_walk_t *w = p;
    if (is_list_file(w)) read_list_file(w);
    else rubraview_walk_paths(&w->walk, w->views, w->given_n);
    /* T693: RUBRAVIEW_READ_SLOW (ms) holds the result back, to see the card and Cancel on a fast disk */
    WCHAR slow[16];
    DWORD got = GetEnvironmentVariableW(L"RUBRAVIEW_READ_SLOW", slow, 16);
    if (got > 0 && got < 16) {
        long ms = 0;
        for (DWORD i = 0; i < got && slow[i] >= L'0' && slow[i] <= L'9'; ++i) ms = ms * 10 + (slow[i] - L'0');
        for (long t = 0; t < ms && !atomic_load(&w->stop); t += 50) Sleep(50);
    }
    atomic_store(&w->done, 1);
    PostMessageW(w->hwnd, WM_NULL, 0, 0);
    walk_release(w);
    return 0;
}

bool list_walk_pending(const app_state_t *app) { return app->list_walk != NULL || app->list_walk_queue != NULL; }

/* It is opened in place of the list, not added to it. */
static bool walk_opens(const list_walk_t *w) { return w->then.what == LIST_THEN_LIST_FILE_OPEN || w->then.what == LIST_THEN_DROPPED; }

/* Something walking or waiting that adds to the list (not a list file opened in place of it). */
bool list_walk_adding(const app_state_t *app) {
    if (app->list_walk && !walk_opens(app->list_walk)) return true;
    for (const list_walk_t *q = app->list_walk_queue; q; q = q->next) if (!walk_opens(q)) return true;
    return false;
}

/* What the card says of the walk going: the first thing given, how many found. */
bool list_walk_card(const app_state_t *app, proven_u8str_view_t *what, size_t *found, bool *list_file, bool *dropped) {
    list_walk_t *w = app->list_walk;
    if (!w) return false;
    *list_file = is_list_file(w);
    *dropped = w->then.what == LIST_THEN_DROPPED;
    *what = w->given_n ? w->views[0] : PROVEN_LIT("");
    *found = (size_t)atomic_load(&w->found);
    return true;
}

/* A few local files, nothing but files: no card is needed. On the UI thread. */
static bool walk_is_quick(app_state_t *app, const list_walk_t *w) {
    if (w->given_n > WALK_QUICK || is_list_file(w)) return false;   /* a list file's rows may be anywhere */
    for (size_t i = 0; i < w->given_n; ++i) {
        if (is_station_path(w->views[i])) continue;
        rubraview_fs_entry_t st;
        if (rubraview_pal_net_is_remote(w->views[i]) || !rubraview_pal_fs_stat(app->arena, w->views[i], &st) || st.is_directory) return false;
    }
    return true;
}

/* The walk's files given to what asked for them, on the UI thread, if the list it was for is still the one open. */
static void walk_finish(app_state_t *app, list_walk_t *w) {
    if (w->serial != app->source_serial && w->then.what != LIST_THEN_DROPPED) {   /* what is dropped is opened in any case */
        osd_say(app, w->then.what == LIST_THEN_LIST_FILE_OPEN ? TU8("something else was opened meanwhile: the playlist is not opened")
                                                              : TU8("something else was opened meanwhile: what was being added is left out"));
        return;
    }
    uint32_t before = app->source_serial;
    w->then.capped = w->walk.capped;   /* said once, by list_then_entries */
    if (is_list_file(w))
        playlist_apply(app, &w->then, &(list_file_got_t){ .path = w->views[0], .entries = w->walk.entries, .n = w->walk.n,
                                                          .missing = w->missing, .stations = w->stations, .list = &w->list,
                                                          .failed = w->failed });
    else list_then_entries(app, w->walk.entries, w->walk.n, &w->then);
    for (list_walk_t *q = app->list_walk_queue; q; q = q->next) if (q->serial == before) q->serial = app->source_serial;
}

/* The next walk waiting: a quick one done at once, else started on its thread. */
static void walk_next(app_state_t *app) {
    while (!app->list_walk && app->list_walk_queue) {
        list_walk_t *w = app->list_walk_queue;
        app->list_walk_queue = w->next;
        w->next = NULL;
        bool quick = walk_is_quick(app, w);
        size_t bytes = quick ? WALK_QUICK_BYTES : WALK_ARENA_BYTES;
        w->mem = rubraview_alloc(bytes);
        if (!w->mem) { walk_free(w); osd_say(app, TU8("not enough memory to read the folder")); continue; }
        w->arena = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t *)w->mem, .size = bytes });
        w->walk.arena = &w->arena;
        w->walk.stop = &w->stop;
        w->walk.found = &w->found;
        if (quick) {
            rubraview_walk_paths(&w->walk, w->views, w->given_n);
            walk_finish(app, w);
            walk_free(w);
            continue;
        }
        w->hwnd = (HWND)rubraview_pal_window_native_handle(app->window);
        atomic_init(&w->refs, 2);
        w->generation = rubraview_readjob_begin(&app->list_walkjob, rubraview_pal_time_now_seconds());
        w->thread = CreateThread(NULL, 0, walk_main, w, 0, NULL);
        if (!w->thread) {
            (void)rubraview_readjob_cancel(&app->list_walkjob);
            walk_free(w);
            osd_say(app, TU8("the folder could not be read"));
            continue;
        }
        app->list_walk = w;
        app_log(app, "walk", w->views[0]);
    }
}

/* The walk going, and every one waiting, called off. */
void list_walk_drop(app_state_t *app) {
    list_walk_t *w = app->list_walk;
    if (w) {
        atomic_store(&w->stop, 1);
        if (!atomic_load(&w->done)) CancelSynchronousIo(w->thread);
        (void)rubraview_readjob_cancel(&app->list_walkjob);
        app->list_walk = NULL;
        walk_release(w);
    }
    while (app->list_walk_queue) {
        list_walk_t *q = app->list_walk_queue;
        app->list_walk_queue = q->next;
        walk_free(q);
    }
}

bool list_walk_cancel(app_state_t *app) {
    if (!list_walk_pending(app)) return false;
    bool opening = app->list_walk && walk_opens(app->list_walk);
    list_walk_drop(app);
    osd_say(app, opening ? TU8("reading stopped") : TU8("adding stopped: the list is as it was"));
    return true;
}

/* A row being renamed, a menu open, a Delete armed or a row carried: they act on rows by place, so the list
   waits until they are done (the card stays; Esc still cancels). */
static bool list_busy(const app_state_t *app) {
    double now = rubraview_pal_time_now_seconds();
    return app->rename_active || app->ctx_open || app->list_row_dragging || app->ctx_confirm.until > now ||
           app->menu_confirm.until > now || app->picker_confirm.until > now;
}

void list_walk_poll(app_state_t *app) {
    list_walk_t *w = app->list_walk;
    if (!w || !atomic_load(&w->done) || list_busy(app)) return;
    app->list_walk = NULL;
    if (rubraview_readjob_take(&app->list_walkjob, w->generation)) walk_finish(app, w);
    walk_release(w);
    walk_next(app);
}

void list_walk_then(app_state_t *app, const proven_u8str_view_t *paths, size_t count, const list_then_t *then) {
    if (count == 0) { list_then_entries(app, NULL, 0, then); return; }
    list_walk_t *w = rubraview_alloc_zero(1, sizeof *w);
    char **given = w ? rubraview_alloc_zero(count, sizeof *given) : NULL;
    proven_u8str_view_t *views = given ? rubraview_alloc_zero(count, sizeof *views) : NULL;
    if (!views) { rubraview_free(given); rubraview_free(w); osd_say(app, TU8("not enough memory to read the folder")); return; }
    w->given = given;
    w->views = views;
    w->then = *then;
    w->serial = app->source_serial;
    w->walk = (rubraview_walk_t){ .max = WALK_FILES, .spare = WALK_ARENA_SPARE,
                                  .files_only = then->what == LIST_THEN_DROPPED,
                                  .depth = then->shallow ? 0 : (then->depth > 0 ? then->depth : WALK_DEPTH) };
    for (size_t i = 0; i < count; ++i) {
        w->given[i] = rubraview_strndup_view(paths[i]);
        if (!w->given[i]) { walk_free(w); return; }
        w->views[i] = proven_u8str_view_from_cstr(w->given[i]);
        w->given_n = i + 1;
    }
    list_walk_t **tail = &app->list_walk_queue;   /* behind what waits: adds keep their order */
    while (*tail) tail = &(*tail)->next;
    *tail = w;
    walk_next(app);
}
