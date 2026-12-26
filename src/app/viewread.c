/*
 * RV-392 P3 (R444, D-443; owner, 2026-12-17: "디렉토리를 열거나 파일 및 폴더 목록을 볼 때, 항상 매우 오래 걸릴 수 있다는걸
 * 염두에 두고"): what the viewer itself reads to open something, on a thread of its own: what a path is (a share), a
 * folder's files (and those under it), the folder or the archive beside this one, the folder on screen listed again.
 * The card is the folder reading's (pickernav.c, draw_read_card). What is open stays open and usable until the result is
 * taken (view_opened, view_relisted: opening.c), so Esc or Cancel leaves the reader where they were.
 *
 * One at a time: something newer opened overtakes it. What Explorer, another launch or a drop asks meanwhile waits its
 * turn (window_taking_input), so files given one after another keep their order.
 */
#include "app.h"

#define VIEW_ARENA_BYTES (128u * 1024u * 1024u)
#define VIEW_ARENA_SPARE (4u * 1024u * 1024u)   /* less room than this: the walk stops, as at its cap */
#define VIEW_DEPTH 8        /* Include subfolders */
#define VIEW_FILES 200000u
#define VIEW_BESIDE_MOST 64 /* archives passed over, as folders are */

typedef struct view_read {
    atomic_int refs, stop, found, done;
    uint32_t generation;
    uint32_t serial;               /* app->source_serial when asked */
    HWND hwnd;
    HANDLE thread;
    view_then_t then;
    int32_t more;                  /* SIBLING: steps asked for meanwhile, forward or back */
    bool deep, want_folder;        /* the folders under it too; a file brings its folder's files */
    bool archive;                  /* SIBLING: the archive beside this one, not the folder */
    char kinds[1024];              /* the kinds a folder must have one of, made up on the UI thread */
    char arc_kinds[1024];          /* and an archive's pages */
    rubraview_codepage_t names;    /* the code page of an archive's names */
    arc_keys_t keys;               /* the passwords to try on it, wiped with this */
    proven_u8str_view_t path;      /* what is asked, in its own arena */
    view_got_t got;
    rubraview_walk_t walk;
    void *mem;
    proven_arena_t arena;
} view_read_t;

static void view_free(view_read_t *r) {
    if (r->thread) CloseHandle(r->thread);
    archive_got_drop(&r->got);
    arc_keys_wipe(&r->keys);
    rubraview_walk_free(&r->walk);
    rubraview_free(r->mem);
    rubraview_free(r);
}

static void view_release(view_read_t *r) {
    if (r && atomic_fetch_sub(&r->refs, 1) == 1) view_free(r);
}

/* RUBRAVIEW_READ_SLOW=<ms>: a slow share played for the VM checks, by every thread that reads a folder or a file to be
   shown; stoppable. */
void read_slow_played(atomic_int *stop) {
    WCHAR slow[16];
    DWORD n = GetEnvironmentVariableW(L"RUBRAVIEW_READ_SLOW", slow, 16);
    for (long ms = (n > 0 && n < 16) ? wcstol(slow, NULL, 10) : 0; ms > 0 && !atomic_load(stop); ms -= 50) Sleep(50);
}

/* R446: its entries listed in a process of their own first, which a broken archive ends in place of the viewer; then it
   is mapped and opened here. A later volume of a set is listed by its first. */
static void read_archive(view_read_t *r, proven_u8str_view_t path) {
    archive_got_drop(&r->got);
    r->got.failed = VIEW_FAILED_ARCHIVE;
    r->got.key_given = r->keys.given;
    rubraview_archive_index_t *ix = rubraview_alloc_zero(1, sizeof *ix);
    if (!ix) return;
    char *first = rubraview_page_source_first_of_set(path);
    proven_u8str_view_t listed = first && rubraview_pal_fs_exists(proven_u8str_view_from_cstr(first)) ? proven_u8str_view_from_cstr(first) : path;
    rubraview_archive_result_t res = arclist_read(listed, r->names, &r->keys, &r->stop, &r->found, ix, &r->got.broke);
    rubraview_free(first);
    if (res != RUBRAVIEW_ARCHIVE_DONE) {
        rubraview_free(ix);
        if (res == RUBRAVIEW_ARCHIVE_PASSWORD_NEEDED || res == RUBRAVIEW_ARCHIVE_PASSWORD_WRONG) r->got.failed = VIEW_FAILED_LOCKED;
        return;
    }
    r->got.index = ix;
    if (!atomic_load(&r->stop))
        r->got.failed = archive_open_here(&r->got, &r->arena, path, proven_u8str_view_from_cstr(r->arc_kinds), r->names, &r->keys);
}

static void read_open(view_read_t *r) {
    proven_u8str_view_t path = r->path;
    if (rubraview_glob_match_list(rubraview_path_basename(path), PROVEN_LIT("*.cue"))) {
        path = cue_audio_path(&r->arena, path);
        if (path.size == 0) { r->got.failed = VIEW_FAILED_CUE; return; }
    }
    if (!rubraview_pal_fs_stat(&r->arena, path, &r->got.entry)) { r->got.failed = VIEW_FAILED_MISSING; return; }
    path = r->got.entry.path;
    if (r->got.entry.is_directory) r->got.dir = path;
    else if (r->then.what >= VIEW_THEN_BOOK || rubraview_glob_match_list(rubraview_path_basename(path), PROVEN_LIT(ARCHIVE_FILTER))) { read_archive(r, path); return; }
    else if (r->want_folder) {
        r->got.dir = rubraview_path_dirname(path);
        if (r->got.dir.size == 0) r->got.dir = PROVEN_LIT(".");
    } else return;
    r->got.listed = true;
    rubraview_walk_folder(&r->walk, r->got.dir);
}

/* The first archive beside this one that way that opens as a book, or asks for its password: one that cannot be read, or
   holds no page, is passed over (it would be a wall between those on its two sides). */
static bool read_beside(view_read_t *r, const rubraview_fs_listing_t *listing, bool forward) {
    proven_u8str_view_t at = r->path;
    for (int tried = 0; tried < VIEW_BESIDE_MOST && !atomic_load(&r->stop); ++tried) {
        at = rubraview_page_source_sibling_archive(&r->arena, listing, at, forward);
        if (at.size == 0) break;
        if (!rubraview_pal_fs_stat(&r->arena, at, &r->got.entry)) continue;
        read_archive(r, at);
        if (r->got.failed == 0 || r->got.failed == VIEW_FAILED_LOCKED) return true;
    }
    r->got.failed = VIEW_FAILED_NONE;
    return false;
}

static void read_sibling(view_read_t *r) {
    bool forward = r->then.step > 0;
    proven_u8str_view_t beside = PROVEN_LIT("");
    if (r->archive) {
        rubraview_fs_listing_t listing = rubraview_pal_fs_list_dir_watched(&r->arena, rubraview_path_dirname(r->path), &r->stop, &r->found);
        if (r->then.gone) {   /* deleted a moment ago: its place among them is still what is asked about */
            proven_result_mem_mut_t res = rubraview_arena_alloc_array(&r->arena, listing.count + 1, sizeof(rubraview_fs_entry_t));
            if (!proven_is_ok(res.err)) { r->got.failed = VIEW_FAILED_NONE; return; }
            rubraview_fs_entry_t *with = (rubraview_fs_entry_t *)(void *)res.value.ptr;
            if (listing.count > 0) proven_sys_mem_copy(with, listing.entries, listing.count * sizeof *with);
            with[listing.count] = (rubraview_fs_entry_t){ .name = rubraview_path_basename(r->path), .path = r->path };
            listing = (rubraview_fs_listing_t){ .entries = with, .count = listing.count + 1 };
        }
        if (!read_beside(r, &listing, forward) && r->then.gone) (void)read_beside(r, &listing, !forward);
        return;
    } else if (rubraview_walk_sibling(&r->walk, r->path, forward, proven_u8str_view_from_cstr(r->kinds), &beside)) {
        r->got.dir = beside;
        r->got.listed = true;
    }
    if (beside.size == 0 || !rubraview_pal_fs_stat(&r->arena, beside, &r->got.entry)) r->got.failed = VIEW_FAILED_NONE;
}

static DWORD WINAPI view_main(LPVOID p) {
    view_read_t *r = p;
    if (r->then.what == VIEW_THEN_OPEN || r->then.what >= VIEW_THEN_BOOK) read_open(r);
    else if (r->then.what == VIEW_THEN_SIBLING) read_sibling(r);
    else {
        r->got.dir = r->path;
        r->got.listed = true;
        rubraview_walk_folder(&r->walk, r->path);
    }
    if (!r->got.index) read_slow_played(&r->stop);   /* an archive's was played where its entries were listed */
    atomic_store(&r->done, 1);
    PostMessageW(r->hwnd, WM_NULL, 0, 0);
    view_release(r);
    return 0;
}

static void view_card_close(app_state_t *app) {
    rubraview_card_close(&app->read_card);
    app->read_cancel = (rubraview_pal_rect_t){ 0 };
}

bool view_deep(const app_state_t *app) {
    return g_cli_subfolders || rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("subfolders")) > 0.5;
}

/* A reading started; the one going, if any, is overtaken. */
static void view_read_start(app_state_t *app, proven_u8str_view_t path, bool archive, bool want_folder, const view_then_t *then) {
    view_read_drop(app);
    view_read_t *r = rubraview_alloc_zero(1, sizeof *r);
    void *mem = r ? rubraview_alloc(VIEW_ARENA_BYTES) : NULL;
    if (!mem) { rubraview_free(r); osd_say(app, TU8("not enough memory to read the folder")); return; }
    r->mem = mem;
    r->arena = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t *)mem, .size = VIEW_ARENA_BYTES });
    r->then = *then;
    r->serial = app->source_serial;
    r->archive = archive;
    r->want_folder = want_folder;
    r->deep = view_deep(app);
    (void)kinds_with_text(r->kinds, sizeof r->kinds, IMAGE_FILTER ";" MEDIA_FILTER);
    (void)kinds_with_text(r->arc_kinds, sizeof r->arc_kinds, IMAGE_FILTER);
    r->names = then->what == VIEW_THEN_NAMES ? then->names
             : then->what == VIEW_THEN_REOPEN && app->names_codepage >= 0 ? (rubraview_codepage_t)app->names_codepage : app->archive_codepage;
    arc_keys_take(app, &r->keys);
    r->walk = (rubraview_walk_t){ .arena = &r->arena, .stop = &r->stop, .found = &r->found, .depth = r->deep ? VIEW_DEPTH : 0,
                                  .max = VIEW_FILES, .spare = VIEW_ARENA_SPARE };
    proven_result_mem_mut_t kept = proven_arena_alloc(&r->arena, path.size + 1);   /* there is room: the arena is new */
    if (proven_is_ok(kept.err)) {
        proven_sys_mem_copy(kept.value.ptr, path.ptr, path.size);
        kept.value.ptr[path.size] = '\0';
        r->path = (proven_u8str_view_t){ .ptr = kept.value.ptr, .size = path.size };
    }
    kept = proven_arena_alloc(&r->arena, then->go.size + 1);
    r->then.go = PROVEN_LIT("");
    if (proven_is_ok(kept.err) && then->go.size > 0) {
        proven_sys_mem_copy(kept.value.ptr, then->go.ptr, then->go.size);
        r->then.go = (proven_u8str_view_t){ .ptr = kept.value.ptr, .size = then->go.size };
    }
    r->hwnd = (HWND)rubraview_pal_window_native_handle(app->window);
    atomic_init(&r->refs, 2);
    r->generation = rubraview_readjob_begin(&app->view_readjob, rubraview_pal_time_now_seconds());
    r->thread = r->path.size ? CreateThread(NULL, 0, view_main, r, 0, NULL) : NULL;
    if (!r->thread) {
        (void)rubraview_readjob_cancel(&app->view_readjob);
        view_free(r);
        osd_say(app, TU8("the folder could not be read"));
        return;
    }
    app->view_read = r;
    view_card_close(app);   /* opened where it is drawn, at once (D-443) */
    app_log(app, "read", r->path);
}

/* The archive of the list's row `row`, to be opened in its place (listbook.c). */
void view_read_book(app_state_t *app, proven_u8str_view_t path, size_t row, bool back) {
    view_read_start(app, path, true, false, &(view_then_t){ .what = VIEW_THEN_BOOK, .step = back ? -1 : 1, .at = (int32_t)row });
}

#define VIEW_AGAIN_MS 250   /* what a book of a disk here takes to come back is waited for: its page does not blink away */

/* R447: the archive that was open, again: it was written (REOPEN; the viewer let go of it first), or its names are to be
   read in another code page (NAMES; it stays open until then). Something else asked for meanwhile stands. */
void view_read_again(app_state_t *app, proven_u8str_view_t path, const view_then_t *then) {
    path = app_keep(app, path);
    if (then->what == VIEW_THEN_REOPEN) {
        source_close(app);   /* nothing of the file that was replaced is held */
        app->list_is_set = false;
        app->source = (rubraview_page_source_t){ .kind = RUBRAVIEW_PAGE_SOURCE_ARCHIVE, .archive_path = path };   /* whose it is, no page yet */
        app->source_dir = rubraview_path_dirname(path);
        if (app->view_read && app->view_read->then.what == VIEW_THEN_OPEN) return;
    }
    view_read_start(app, path, true, false, then);
    if (!app->view_read) return;
    (void)WaitForSingleObject(app->view_read->thread, VIEW_AGAIN_MS);
    view_read_poll(app);
}

/* The code page the open archive's names are being read again in, or -1. */
int32_t view_read_names(const app_state_t *app) {
    return app->view_read && app->view_read->then.what == VIEW_THEN_NAMES ? (int32_t)app->view_read->then.names : -1;
}

void view_read_open(app_state_t *app, proven_u8str_view_t path, bool want_folder, const view_then_t *then) {
    view_read_start(app, path, false, want_folder, then);
}

/* The folder listed again; `go` (none: the page on screen) is the file to be on once it is. */
void view_read_relist(app_state_t *app, proven_u8str_view_t dir, proven_u8str_view_t go) {
    /* something else is being opened: that lists by the settings as they are when it is taken */
    if (app->view_read && app->view_read->then.what != VIEW_THEN_RELIST) return;
    view_read_start(app, dir, false, true, &(view_then_t){ .what = VIEW_THEN_RELIST, .go = go, .at = current_page_index(app) });
}

/* R445: the pages were changed in memory (`before`: the source they were): a folder being listed again may have been
   read with a file that went since, so it is read once more; the one beside is beside it still. */
void view_read_follow(app_state_t *app, uint32_t before) {
    view_read_t *r = app->view_read;
    if (!r || r->serial != before) return;
    if (r->then.what == VIEW_THEN_RELIST) view_read_relist(app, app->source_dir, PROVEN_LIT(""));
    else r->serial = app->source_serial;
}

/* The archive at `path`, open until now, was deleted: the one after it or before it is opened, else the open-file
   screen shows its folder. */
void view_read_after_archive(app_state_t *app, proven_u8str_view_t path) {
    view_read_start(app, path, true, true, &(view_then_t){ .what = VIEW_THEN_SIBLING, .step = 1, .gone = true });
}

static void sibling_start(app_state_t *app, int32_t step, proven_u8str_view_t none) {
    bool archive = app->source.archive_path.size > 0;
    view_then_t then = { .what = VIEW_THEN_SIBLING, .step = step > 0 ? 1 : -1 };
    (void)rubraview_fmt(then.none, sizeof then.none, "{}", PROVEN_ARG(none));
    view_read_start(app, archive ? app->source.archive_path : app->source_dir, archive, true, &then);
    if (app->view_read) app->view_read->more = step - then.step;
}

/* §3.8.1 point 4; owner, 2026-10-14: the archive beside this one, or the folder beside this one with something to
   show, after or before it. `none` is said when there is none. A drag's steps (`count_on`) made while one is looked for
   are added to it; any other asking meanwhile is the same asking. */
void open_sibling(app_state_t *app, bool forward, bool count_on, proven_u8str_view_t none) {
    int32_t step = forward ? 1 : -1;
    view_read_t *r = app->view_read;
    if (r && r->then.what == VIEW_THEN_SIBLING && r->serial == app->source_serial) {
        if (!count_on) return;
        r->more += step;
        if (r->then.step + r->more == 0) view_read_drop(app);   /* back where the drag began */
        return;
    }
    if (app->source_dir.size == 0) { osd_say(app, none); return; }
    if (!subs_may_leave(app)) return;   /* held: it said why */
    sibling_start(app, step, none);
}

/* The reading going let go of without a word: its result, if it comes, is dropped. */
void view_read_drop(app_state_t *app) {
    view_read_t *r = app->view_read;
    if (!r) return;
    atomic_store(&r->stop, 1);
    if (!atomic_load(&r->done)) CancelSynchronousIo(r->thread);   /* a share that does not answer: its wait ended */
    (void)rubraview_readjob_cancel(&app->view_readjob);
    app->view_read = NULL;
    view_card_close(app);
    view_release(r);
}

/* What was to be opened is not: the page wanted in it and the launch's page go with it. */
static void wanted_forget(app_state_t *app) {
    rubraview_free(app->open_wanted_archive);
    rubraview_free(app->open_wanted_entry);
    app->open_wanted_archive = app->open_wanted_entry = NULL;
    app->launch_page = 0;
}

bool view_read_cancel(app_state_t *app) {
    if (!app->view_read) return false;
    if (app->view_read->then.what == VIEW_THEN_OPEN) wanted_forget(app);
    if (app->view_read->then.what == VIEW_THEN_BOOK) app->book_hold = (size_t)app->view_read->then.at + 1;   /* not entered again by itself */
    view_read_drop(app);
    osd_say(app, TU8("reading stopped"));
    return true;
}

bool view_read_pending(const app_state_t *app) { return app->view_read != NULL; }

/* Asked from the open-file screen, which stays until it is taken: a folder entered there overtakes it. */
bool view_read_from_picker(const app_state_t *app) { return app->view_read && app->view_read->then.close_picker; }

bool view_read_card(const app_state_t *app, proven_u8str_view_t *what, size_t *found, bool *opening) {
    view_read_t *r = app->view_read;
    if (!r) return false;
    *what = r->path;
    *found = (size_t)atomic_load(&r->found);
    *opening = r->then.what == VIEW_THEN_OPEN || r->then.what >= VIEW_THEN_BOOK;
    return true;
}

/* A text box, a menu, an armed Delete or a row carried acts on what is open: it is not taken away under them. */
static bool view_busy(const app_state_t *app) {
    double now = rubraview_pal_time_now_seconds();
    bool box = app->rename_active && !app->rename_is_path && !app->rename_is_filter;   /* the address and the filter name no row */
    return box || window_asks(app, false) || app->ctx_open || app->list_row_dragging || app->ctx_confirm.until > now ||
           app->menu_confirm.until > now || app->picker_confirm.until > now;
}

void view_read_poll(app_state_t *app) {
    view_read_t *r = app->view_read;
    if (!r || !atomic_load(&r->done) || view_busy(app)) return;
    app->view_read = NULL;
    view_card_close(app);
    if (!rubraview_readjob_take(&app->view_readjob, r->generation)) { view_release(r); return; }
    r->got.entries = r->walk.entries;
    r->got.n = r->walk.n;
    r->got.capped = r->walk.capped;
    r->got.deep = r->deep;
    uint8_t what = r->then.what;
    if (r->keys.given && r->got.source.arc) password_remember(app, rubraview_bytes_view(r->keys.text[0], r->keys.len[0]));   /* it opened it */
    if (r->got.broke) app_log(app, "read", PROVEN_LIT("an archive ended the process that read it; the viewer goes on"));
    if (what == VIEW_THEN_OPEN) {
        if (r->got.failed == VIEW_FAILED_EMPTY) wanted_forget(app);
        if (r->got.failed == VIEW_FAILED_LOCKED || r->got.failed == VIEW_FAILED_EMPTY) view_opened(app, &r->got, &r->then);
        else if (r->got.failed) {
            wanted_forget(app);
            osd_say(app, r->got.failed == VIEW_FAILED_ARCHIVE ? TU8("that archive cannot be read")
                       : r->got.failed == VIEW_FAILED_CUE ? TU8("the cue sheet's audio file is not beside it") : TU8("that is no longer there"));
        } else view_opened(app, &r->got, &r->then);
    } else if (r->serial == app->source_serial) {   /* beside, or again, what is open no more: for nobody */
        if (what == VIEW_THEN_RELIST) view_relisted(app, &r->got, &r->then);
        else if (what == VIEW_THEN_REOPEN || what == VIEW_THEN_NAMES) view_reopened(app, &r->got, &r->then, r->path);
        else if (what == VIEW_THEN_BOOK) book_opened(app, &r->got, &r->then, r->path);
        else if (r->got.failed == VIEW_FAILED_LOCKED) view_opened(app, &r->got, &r->then);
        else if (r->got.failed && r->then.gone) {
            app->picker_dir = PROVEN_LIT("");   /* the folder it was in, not the one browsed last */
            picker_open(app);
        }
        else if (r->got.failed) osd_say(app, proven_u8str_view_from_cstr(r->then.none));
        else {
            uint32_t serial = app->source_serial;
            view_opened(app, &r->got, &r->then);
            if (r->more != 0 && app->source_serial != serial && page_count(app) > 0 && !app->view_read)
                sibling_start(app, r->more, proven_u8str_view_from_cstr(r->then.none));
        }
    }
    view_release(r);
}
