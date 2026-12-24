/*
 * The open-file screen's folders: the working arena kept from filling, the picker's own arenas, a folder listed
 * and sorted, back and forward, the focus, picks made a playlist, recycled or curated (RV-163, D-197: moved from main.c as it was).
 */
#include "app.h"
#include "rubraview/archive_job.h"

#define PICKER_ARENA_BYTES (32u * 1024u * 1024u)
#define APP_ARENA_LOW (16u * 1024u * 1024u)

/* The working arena is never given back, and when it filled, everything
   that took from it failed without a word (2026-09-29). What fills it
   fastest now has memory of its own (pages, the picker, subtitle
   pictures); as a last guard, a working arena running low goes on in a
   new block. The full one is kept: what is in it is still in use. */
void arena_refill(app_state_t *app) {
    /* RFC-0006: the persist region moves on to a new heap chunk; app->arena is that region's arena. */
    if (app->mem && !rubraview_region_ensure(&app->mem->persist, APP_ARENA_LOW)) app->mem->full = true;
}

/* The idle picker arena, emptied: the next listing is built in it. */
static proven_arena_t *picker_next_arena(app_state_t *app) {
    int side = app->picker_side ^ 1;
    if (!app->picker_arena_mem[side]) {
        app->picker_arena_mem[side] = rubraview_alloc(PICKER_ARENA_BYTES);
        if (!app->picker_arena_mem[side]) return app->arena;   /* no room: the old way */
        app->picker_arenas[side] = proven_arena_create((proven_mem_mut_t){
            .ptr = (proven_byte_t*)app->picker_arena_mem[side], .size = PICKER_ARENA_BYTES });
    }
    proven_arena_reset(&app->picker_arenas[side]);
    return &app->picker_arenas[side];
}

/* A string kept past the listing it came from (an undo entry, a
   favourite, a path being opened), copied into the working arena. */
proven_u8str_view_t app_keep(app_state_t *app, proven_u8str_view_t text) {
    if (text.size == 0) return text;
    /* RFC-0006 (RV-141): room is made in the session's region; when there is none, nothing
       is kept and that is said — the text handed in is never given back as if it were kept,
       since a caller's stack buffer would then be held after it is gone. */
    if (app->mem && !rubraview_region_ensure(&app->mem->persist, text.size + 1)) { app->mem->full = true; return PROVEN_LIT(""); }
    proven_result_mem_mut_t res = proven_arena_alloc(app->arena, text.size + 1);
    if (!proven_is_ok(res.err)) { if (app->mem) app->mem->full = true; return PROVEN_LIT(""); }
    proven_sys_mem_copy(res.value.ptr, text.ptr, text.size);
    res.value.ptr[text.size] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)res.value.ptr, .size = text.size };
}

/* The recent files as a listing (owner, 2026-10-16): newest first, each read from the
   disk so the details have its size and dates; one gone since is left out. R402.1 (owner, 2026-12-02: "최근파일도
   마찬가지로"): a network file is not asked: listed by its name, without size or dates. */
static rubraview_fs_listing_t recent_listing(app_state_t *app, proven_arena_t *pa) {
    rubraview_fs_listing_t out = {0};
    recent_sync(app, PROVEN_LIT(""), false);   /* another viewer's too (D-104) */
    size_t newest[RECENT_KEPT];
    size_t shown = rubraview_recent_newest(&app->recent, newest, RECENT_KEPT);
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(pa, shown ? shown : 1, sizeof(rubraview_fs_entry_t));
    if (!proven_is_ok(res.err)) return out;
    out.entries = (rubraview_fs_entry_t*)(void*)res.value.ptr;
    for (size_t r = 0; r < shown; ++r) {
        rubraview_fs_entry_t e;
        proven_u8str_view_t p = app->recent.list.entries[newest[r]].path;
        if (rubraview_pal_net_is_remote(p)) {
            proven_result_mem_mut_t m = proven_arena_alloc(pa, p.size + 1);
            if (!proven_is_ok(m.err)) continue;
            proven_sys_mem_copy(m.value.ptr, p.ptr, p.size);
            m.value.ptr[p.size] = '\0';
            proven_u8str_view_t kept = { .ptr = (const proven_byte_t *)m.value.ptr, .size = p.size };
            out.entries[out.count++] = (rubraview_fs_entry_t){ .name = rubraview_path_basename(kept), .path = kept };
            continue;
        }
        if (!rubraview_pal_fs_stat(pa, p, &e)) continue;
        out.entries[out.count++] = e;
    }
    return out;
}

/* The details view's order (owner, 2026-10-16): the column chosen, kept in
   Settings › Files; every array that follows the listing is put in the same order. */
static void picker_apply_sort(app_state_t *app) {
    int32_t choice = (int32_t)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort")));
    bool desc = rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort_desc")) > 0.5;
    bool folders_first = picker_folders_first(app);
    size_t n = app->picker_listing.count;
    if (n < 2 || rubraview_picker_is_places(app->picker_dir)) return;
    if (choice <= 0 && rubraview_picker_is_recent(app->picker_dir)) return;   /* recent stays newest first when as_folder */
    size_t *order = (size_t*)rubraview_alloc(n * sizeof(size_t));
    rubraview_picker_media_t *media = choice > 0 ? (rubraview_picker_media_t*)rubraview_alloc_zero(n, sizeof(rubraview_picker_media_t)) : NULL;
    rubraview_fs_entry_t *entries = (rubraview_fs_entry_t*)rubraview_alloc(n * sizeof(rubraview_fs_entry_t));
    struct picker_thumb *thumbs = (struct picker_thumb*)rubraview_alloc(n * sizeof(struct picker_thumb));
    bool *picked = (bool*)rubraview_alloc(n * sizeof(bool));
    if (order && (choice <= 0 || media) && entries && thumbs && picked) {
        bool have_thumbs = app->picker_thumbs && app->picker_thumb_count == n;
        if (choice <= 0) {
            rubraview_picker_partition_order(&app->picker_listing, folders_first, order);
        } else {
            for (size_t i = 0; i < n && have_thumbs; ++i) media[i] = app->picker_thumbs[i].media;
            /* RV-202, RV-210: what the reader read stands in where no thumbnail has said it yet */
            for (size_t i = 0; i < n; ++i) {
                const rubraview_fs_entry_t *e = &app->picker_listing.entries[i];
                if (e->is_directory) continue;
                int32_t w = 0, h = 0;
                double seconds = 0.0;
                if (!rubraview_shape_cache_facts(&app->shape_cache, e->path, e->mtime, &w, &h, &seconds)) continue;
                if (media[i].seconds <= 0.0 && seconds > 0.0) media[i].seconds = seconds;
                if ((media[i].width <= 0 || media[i].height <= 0) && w > 0 && h > 0) { media[i].width = w; media[i].height = h; }
            }
            for (size_t i = 0; i < n && choice - 1 == RUBRAVIEW_PICKER_SORT_RATING; ++i)   /* RV-333 */
                if (!app->picker_listing.entries[i].is_directory) media[i].rating = rating_of(app->picker_listing.entries[i].path);
            rubraview_picker_sort_order_ex(&app->picker_listing, media, (rubraview_picker_sort_key_t)(choice - 1), desc, folders_first, order);
        }
        size_t focus = app->picker.focus;
        for (size_t i = 0; i < n; ++i) {
            entries[i] = app->picker_listing.entries[order[i]];
            if (have_thumbs) thumbs[i] = app->picker_thumbs[order[i]];
            picked[i] = app->picker_selected ? app->picker_selected[order[i]] : false;
            if (order[i] == focus) app->picker.focus = i;
        }
        proven_sys_mem_copy((void*)app->picker_listing.entries, entries, n * sizeof(rubraview_fs_entry_t));
        if (have_thumbs) proven_sys_mem_copy(app->picker_thumbs, thumbs, n * sizeof(struct picker_thumb));
        if (app->picker_selected) proven_sys_mem_copy(app->picker_selected, picked, n * sizeof(bool));
        picker_alone_forget(app);   /* R364: the rows moved */
        if (app->picker_in_book && app->picker_page_of) {
            /* a page's place in the book goes with its entry; `..` stays first */
            size_t skip = app->picker_page_skip;
            size_t *pages = (size_t*)rubraview_alloc(n * sizeof(size_t));
            if (pages) {
                for (size_t i = skip; i < n; ++i) pages[i] = order[i] >= skip ? app->picker_page_of[order[i] - skip] : RUBRAVIEW_PICKER_NOT_A_PAGE;
                for (size_t i = skip; i < n; ++i) app->picker_page_of[i - skip] = pages[i];
                rubraview_free(pages);
            }
        }
        app->picker.range_anchor = RUBRAVIEW_PICKER_NO_ANCHOR;
        app->picker_span_end = SIZE_MAX;
    }
    rubraview_free(order); rubraview_free(media); rubraview_free(entries); rubraview_free(thumbs); rubraview_free(picked);
}

/* A column's name pressed: by it, rising; pressed again, falling. Kept in Settings › Files. */
bool picker_is_up(const app_state_t *app, size_t index);
void picker_filter_set(app_state_t *app, proven_u8str_view_t text);
void picker_filter_forget(app_state_t *app);
void ctx_close(app_state_t *app);
void picker_activate(app_state_t *app, size_t index);
void slidepop_close(app_state_t *app);
void listwin_sync(app_state_t *app);
void list_insert_paths(app_state_t *app, const proven_u8str_view_t *paths, size_t count, size_t to);
size_t picker_picked_entries(app_state_t *app, rubraview_fs_entry_t **out);

/* The order kept, made again over the whole folder (and filtered again): RV-210, after the facts were read ahead. */
void picker_resort(app_state_t *app) {
    char kept[sizeof(app->picker_filter)];
    proven_sys_mem_copy(kept, app->picker_filter, sizeof(kept));
    if (kept[0]) picker_filter_set(app, PROVEN_LIT(""));   /* 1.22.0: the whole folder sorted, then filtered again */
    picker_apply_sort(app);
    if (kept[0]) picker_filter_set(app, cstr(kept));
    else app->picker_full = app->picker_listing;
}

/* 1.24.0: by a column, rising or falling, chosen outright. */
void picker_sort_set(app_state_t *app, int key, bool desc) {
    /* RV-202: by length, every film's and song's length read first, not only the ones whose thumbnails came;
       RV-210: by resolution, every picture's and film's size likewise */
    if ((key == RUBRAVIEW_PICKER_SORT_LENGTH || key == RUBRAVIEW_PICKER_SORT_RESOLUTION) && !app->picker_in_book &&
        facts_read_for_sort(app, SHAPE_FOR_PICKER, FACTS_THEN_PICKER_SORT, key, desc)) return;
    rubraview_settings_set(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort"), (double)(key + 1));
    rubraview_settings_set(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort_desc"), desc ? 1.0 : 0.0);
    settings_write_if_changed(app, false);
    picker_resort(app);   /* no message: the buttons and the list show it (R387.1) */
}

void picker_sort_by(app_state_t *app, int key) {
    int now = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort"))) - 1;
    bool desc = rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort_desc")) > 0.5;
    picker_sort_set(app, key, now == key ? !desc : false);
}

void picker_toggle_sort_dir(app_state_t *app) {
    int key = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort"))) - 1;
    bool desc = rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort_desc")) > 0.5;
    picker_sort_set(app, key < 0 ? 0 : key, !desc);
}

void picker_toggle_folders_first(app_state_t *app) {
    bool next = !picker_folders_first(app);
    rubraview_settings_set(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_folders_first"), next ? 1.0 : 0.0);
    settings_write_if_changed(app, false);
    picker_resort(app);   /* no message: the switch and the list show it (R387.1) */
}

/* 1.24.0 (owner, 2026-10-19): the folders the open-file screen went through, for back and forward. (PICKER_HIST / PICKER_HIST_PATH in app.h) */

static void picker_hist_push(app_state_t *app, bool forward, proven_u8str_view_t dir) {
    if (dir.size == 0 || dir.size >= PICKER_HIST_PATH) return;
    if (!app->picker_hist) app->picker_hist = rubraview_alloc_zero(2 * PICKER_HIST, PICKER_HIST_PATH);
    if (!app->picker_hist) return;
    char (*stack)[PICKER_HIST_PATH] = app->picker_hist + (forward ? PICKER_HIST : 0);
    int32_t *n = forward ? &app->picker_fwd_n : &app->picker_back_n;
    if (*n == PICKER_HIST) { proven_sys_mem_move(stack[0], stack[1], (PICKER_HIST - 1) * PICKER_HIST_PATH); --*n; }   /* the oldest goes */
    proven_sys_mem_copy(stack[*n], dir.ptr, dir.size);
    stack[*n][dir.size] = '\0';
    ++*n;
}

static void picker_navigate_to(app_state_t *app, proven_u8str_view_t dir, const picker_after_t *after);

void picker_navigate(app_state_t *app, proven_u8str_view_t dir) {
    picker_navigate_to(app, dir, &(picker_after_t){ 0 });
}

void picker_navigate_then(app_state_t *app, proven_u8str_view_t dir, const picker_after_t *after) {
    picker_navigate_to(app, dir, after);
}

/* Back (forward false) or forward through the folders gone through; Alt+Left, Alt+Right. The stacks turn when the
   folder is listed (RV-392): a reading cancelled or refused leaves them as they were. */
void picker_history_go(app_state_t *app, bool forward) {
    int32_t *from = forward ? &app->picker_fwd_n : &app->picker_back_n;
    if (*from <= 0 || !app->picker_hist) { osd_say(app, forward ? TU8("nothing to go forward to") : TU8("nothing to go back to")); return; }
    char target[PICKER_HIST_PATH];
    rubraview_fmt(target, sizeof(target), "{}", PROVEN_ARG(app->picker_hist[(forward ? PICKER_HIST : 0) + *from - 1]));
    picker_navigate_to(app, cstr(target), &(picker_after_t){ .focus = PICKER_FOCUS_TOP, .hist = forward ? 1 : -1 });
}

void picker_go_up(app_state_t *app) {
    proven_u8str_view_t parent = rubraview_picker_parent(app->picker_dir);
    if (parent.size == 0) return;
    picker_navigate_then(app, parent, &(picker_after_t){ .focus = PICKER_FOCUS_TOP });
}

/* ---- RV-207: an archive's whole tree, a level at a time ---- */

bool picker_in_archive(const app_state_t *app) {
    return app->picker_arc_path && app->picker_dir.size > 0 &&
           rubraview_picker_inside_archive(app->picker_dir, proven_u8str_view_from_cstr(app->picker_arc_path), NULL);
}

static void arc_index_forget(app_state_t *app) {
    if (app->picker_arc_index) { rubraview_archive_index_free(app->picker_arc_index); rubraview_free(app->picker_arc_index); }
    app->picker_arc_index = NULL;
}

void picker_leave_archive(app_state_t *app) {
    arc_index_forget(app);
    rubraview_free(app->picker_arc_path);
    app->picker_arc_path = NULL;
}

/* A path listed inside the archive as the archive's own name for it ("a/b.jpg"); false for one outside it. */
bool picker_archive_rel(const app_state_t *app, proven_u8str_view_t path, char *out, size_t cap) {
    proven_u8str_view_t rel;
    if (!app->picker_arc_path || !rubraview_picker_inside_archive(path, proven_u8str_view_from_cstr(app->picker_arc_path), &rel) ||
        rel.size >= cap) return false;
    for (size_t i = 0; i < rel.size; ++i) out[i] = rel.ptr[i] == '\\' ? '/' : (char)rel.ptr[i];
    out[rel.size] = '\0';
    return true;
}

static proven_u8str_view_t arena_text(proven_arena_t *pa, const char *a, size_t an, const char *b, size_t bn) {
    proven_result_mem_mut_t res = proven_arena_alloc(pa, an + bn + 1);
    if (!proven_is_ok(res.err)) return PROVEN_LIT("");
    char *s = (char *)(void *)res.value.ptr;
    if (an) proven_sys_mem_copy(s, a, an);
    if (bn) proven_sys_mem_copy(s + an, b, bn);
    s[an + bn] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)s, .size = an + bn };
}

static rubraview_fs_listing_t archive_listing(app_state_t *app, proven_arena_t *pa, proven_u8str_view_t dir) {
    rubraview_fs_listing_t listing = { 0 };
    const rubraview_archive_index_t *ix = app->picker_arc_index;
    char inner[RUBRAVIEW_ARCHIVE_PATH];
    if (!ix || ix->count == 0 || !picker_archive_rel(app, dir, inner, sizeof inner)) return listing;
    rubraview_archive_child_t *kids = rubraview_alloc(ix->count * sizeof *kids);
    if (!kids) return listing;
    size_t n = rubraview_archive_index_level(ix, proven_u8str_view_from_cstr(inner), kids, ix->count);
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(pa, n ? n : 1, sizeof(rubraview_fs_entry_t));
    if (proven_is_ok(res.err)) {
        rubraview_fs_entry_t *e = (rubraview_fs_entry_t *)(void *)res.value.ptr;
        size_t dn = dir.size;
        while (dn > 0 && rubraview_path_is_sep(dir.ptr[dn - 1])) dn--;
        proven_u8str_view_t base = arena_text(pa, (const char *)dir.ptr, dn, "\\", 1);
        for (size_t i = 0; i < n; ++i) {
            proven_u8str_view_t path = arena_text(pa, (const char *)base.ptr, base.size, (const char *)kids[i].name.ptr, kids[i].name.size);
            e[i] = (rubraview_fs_entry_t){ .name = { .ptr = path.ptr + base.size, .size = kids[i].name.size }, .path = path,
                                           .size_bytes = kids[i].size, .mtime = kids[i].mtime, .ctime = kids[i].mtime,
                                           .is_directory = kids[i].is_dir };
        }
        listing.entries = e;
        listing.count = n;
    }
    rubraview_free(kids);
    return listing;
}

/* What the viewer itself opens: pictures, films, music, text, books, cue sheets and lists (D-258: the rest its program). */
bool picker_viewer_opens(proven_u8str_view_t name) {
    char kinds_buf[1024];
    return rubraview_glob_match_list(name, kinds_with_text(kinds_buf, sizeof(kinds_buf), IMAGE_FILTER ";" MEDIA_FILTER ";" ARCHIVE_FILTER ";*.cue;" LIST_FILTER));
}

/* D-258 (owner, 2026-11-02: "연결파일만 보여주는 것과 전체 파일 다 보여주는걸 상단 버튼에서 선택"): Settings › Files. */

bool picker_every_file(const app_state_t *app) {
    return rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_all")) > 0.5;
}

/* The tool row's Every file / Viewer's files: the other, kept, and the folder listed again. */
void picker_toggle_every_file(app_state_t *app) {
    bool all = !picker_every_file(app);
    rubraview_settings_set(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_all"), all ? 1.0 : 0.0);
    proven_u8str_view_t here = app_keep(app, app->picker_dir);
    picker_navigate(app, here);
    osd_say(app, all ? TU8("every file shown") : TU8("only what the viewer opens shown"));
}

/* R446: the open book's entries, listed when it was opened (or since, picker_navigate_to). */
static bool book_index_known(const app_state_t *app) { return app->book_index && app->book_index_serial == app->source_serial; }

/* D-258: in the book being read, what is in its archive and is no page (a text, a ComicInfo.xml, a folder of
   them) after the folders and pages, as no page; its names unread (locked), the pages alone. */
static void book_listing_whole(app_state_t *app, proven_arena_t *pa, rubraview_archive_level_t *level,
                               proven_u8str_view_t inner, proven_u8str_view_t dir) {
    const rubraview_archive_index_t *ix = app->book_index;
    char rel[RUBRAVIEW_ARCHIVE_PATH];
    if (!book_index_known(app) || inner.size >= sizeof rel) return;
    for (size_t i = 0; i < inner.size; ++i) rel[i] = inner.ptr[i] == '\\' ? '/' : (char)inner.ptr[i];
    rel[inner.size] = '\0';
    rubraview_archive_child_t *kids = ix->count ? rubraview_alloc(ix->count * sizeof *kids) : NULL;
    size_t n = kids ? rubraview_archive_index_level(ix, proven_u8str_view_from_cstr(rel), kids, ix->count) : 0;
    size_t have = level->listing.count;
    proven_result_mem_mut_t er = rubraview_arena_alloc_array(pa, have + n + 1, sizeof(rubraview_fs_entry_t));
    proven_result_mem_mut_t pr = rubraview_arena_alloc_array(pa, have + n + 1, sizeof(size_t));
    if (n > 0 && proven_is_ok(er.err) && proven_is_ok(pr.err)) {
        rubraview_fs_entry_t *e = (rubraview_fs_entry_t *)(void *)er.value.ptr;
        size_t *page_of = (size_t *)(void *)pr.value.ptr;
        if (have) {
            proven_sys_mem_copy(e, level->listing.entries, have * sizeof *e);
            proven_sys_mem_copy(page_of, level->page_of, have * sizeof *page_of);
        }
        size_t count = have;
        for (size_t i = 0; i < n; ++i) {
            bool listed = false;
            for (size_t k = 0; k < have && !listed; ++k)
                listed = e[k].is_directory == kids[i].is_dir && proven_u8str_view_eq(e[k].name, kids[i].name);
            if (listed) continue;
            proven_u8str_view_t full = rubraview_path_join(pa, dir, kids[i].name);
            e[count] = (rubraview_fs_entry_t){ .name = { .ptr = full.ptr + full.size - kids[i].name.size, .size = kids[i].name.size },
                                               .path = full, .size_bytes = kids[i].size, .mtime = kids[i].mtime,
                                               .ctime = kids[i].mtime, .is_directory = kids[i].is_dir };
            page_of[count++] = RUBRAVIEW_PICKER_NOT_A_PAGE;
        }
        level->listing = (rubraview_fs_listing_t){ .entries = e, .count = count };
        level->page_of = page_of;
    }
    rubraview_free(kids);
}

static void picker_after_apply(app_state_t *app, const picker_after_t *after);
static void picker_read_start(app_state_t *app, proven_u8str_view_t dir, const picker_after_t *after, bool reached, bool probe);
typedef struct picker_kinds { bool places, recent, desktop, in_arc, in_book, leave_arc; } picker_kinds_t;
static void picker_list_finish(app_state_t *app, proven_arena_t *pa, proven_u8str_view_t dir, const picker_kinds_t *kinds,
                               rubraview_archive_level_t level, proven_u8str_view_t inner, rubraview_fs_listing_t listing,
                               const picker_after_t *after);

static void picker_navigate_to(app_state_t *app, proven_u8str_view_t dir, const picker_after_t *given) {
    /* RV-392: a folder asked for overtakes the one being read; the browser that one was to open (picker_open, then
       another folder at once) is opened by this one */
    /* the folder on screen listed again after a job (a copy arrived, a rename) while another is being read: that
       reading lists what is there anyway; the reader's way on is not undone */
    if (app->picker_read && given->show == PICKER_SHOW_KEEP && given->focus == PICKER_FOCUS_KEEP && given->hist == 0 &&
        !given->add_mode && app->picker_dir.size > 0 && rubraview_path_same(dir, app->picker_dir)) {
        app->picker_relist_owed = true;   /* listed again if the reading is cancelled */
        return;
    }
    const picker_after_t *after = given;
    picker_after_t merged;
    if (app->picker_read_after && given->show == PICKER_SHOW_KEEP &&
        (app->picker_read_after->show != PICKER_SHOW_KEEP || app->picker_read_after->add_mode)) {
        merged = *given;
        merged.show = app->picker_read_after->show;
        merged.add_mode = app->picker_read_after->add_mode;
        after = &merged;
    }
    picker_read_drop(app);
    /* R402: a network place entered from elsewhere (a favourite, a network drive on the PC page, a typed path): its
       sign-in first when it asks; within one share or drive it is not asked again. RV-392 (R437.6): the network is
       asked on the reading's thread, the card up; only Windows' sign-in is shown here, when it asks. */
    bool probe = !rubraview_picker_is_places(dir) && !rubraview_picker_is_recent(dir) && !rubraview_picker_is_desktop(dir) &&
                 rubraview_readjob_probe_first(rubraview_pal_net_is_remote(dir), rubraview_path_net_root(dir),
                                               app->picker_open ? rubraview_path_net_root(app->picker_dir) : PROVEN_LIT(""));
    /* The PC page lists drives and the usual folders, in the PAL's order
       (owner, 2026-09-28: the whole machine, not only the folder the
       viewer was started in). */
    bool places = rubraview_picker_is_places(dir);
    bool recent = rubraview_picker_is_recent(dir);
    bool desktop = rubraview_picker_is_desktop(dir);
    /* Inside the book being read (owner, 2026-09-28): its own folders and
       pages, a level at a time, in the order they are read. */
    /* RV-207: inside the archive looked into, its whole tree; out of it, it is let go */
    bool in_arc = !places && !recent && !desktop && app->picker_arc_path &&
                  rubraview_picker_inside_archive(dir, proven_u8str_view_from_cstr(app->picker_arc_path), NULL);
    bool leave_arc = !in_arc && app->picker_arc_path;   /* RV-392: let go of when the listing is applied */
    proven_u8str_view_t inner = PROVEN_LIT("");
    bool in_book = !in_arc && !places && !recent && !desktop && app->source.kind != RUBRAVIEW_PAGE_SOURCE_FOLDER &&
                   rubraview_picker_inside_archive(dir, app->source.archive_path, &inner);
    /* RV-392 (R437, D-443): a folder on a disk or a share is read on a thread of its own, the card up at once; what
       the reader sees changes only when it is listed. The PC page and the desktop too (R437.8: the usual folders may
       be on a share). The recent files, a book's and an archive's levels are in memory already. */
    if (!recent && !in_arc && !in_book) { picker_read_start(app, dir, after, false, probe); return; }
    /* R446: an archive's entries not known (written again since): read before it is gone about in; a book's, for Every
       file, when it was opened without them */
    if (in_arc && !app->picker_arc_index) { picker_archive_read(app, proven_u8str_view_from_cstr(app->picker_arc_path), dir, after); return; }
    if (in_book && picker_every_file(app) && !book_index_known(app)) {
        picker_after_t *book = rubraview_alloc(sizeof *book);
        if (!book) return;
        *book = *after;
        book->arc = PICKER_ARC_BOOK;
        (void)rubraview_fmt(book->inside, sizeof book->inside, "{}", PROVEN_ARG(dir));
        proven_u8str_view_t first = rubraview_page_source_first_volume(&app->source);
        picker_read_start(app, first.size > 0 ? first : app->source.archive_path, book, false, false);
        rubraview_free(book);
        return;
    }
    proven_arena_t *pa = picker_next_arena(app);
    rubraview_archive_level_t level = {0};
    if (in_book) {
        level = rubraview_picker_archive_level(pa, app->source.archive_path,
                                               app->source.pages, app->source.page_count, inner);
    }
    /* "." has no parent by name, which kept the reader below the folder the
       viewer was run from (owner, 2026-09-28): every folder is made whole. */
    if (recent) dir = PROVEN_LIT(RUBRAVIEW_PICKER_RECENT);
    else {
        proven_result_mem_mut_t dmem = proven_arena_alloc(pa, dir.size + 1);
        if (proven_is_ok(dmem.err)) {
            if (dir.size) proven_sys_mem_copy(dmem.value.ptr, dir.ptr, dir.size);
            dmem.value.ptr[dir.size] = '\0';
            dir = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)dmem.value.ptr, .size = dir.size };
        }
    }
    rubraview_fs_listing_t listing = in_arc ? archive_listing(app, pa, dir)
                                   : in_book ? level.listing : recent_listing(app, pa);
    picker_kinds_t kinds = { .recent = recent, .in_arc = in_arc, .in_book = in_book, .leave_arc = leave_arc };
    picker_list_finish(app, pa, dir, &kinds, level, inner, listing, after);
}

/* The folder listed (`listing` and `dir` in `pa`, the idle picker arena): filtered, sorted and shown, then the caller's
   part (RV-392: on the UI thread, whether it was read here or on a thread). */
static void picker_list_finish(app_state_t *app, proven_arena_t *pa, proven_u8str_view_t dir, const picker_kinds_t *kinds,
                               rubraview_archive_level_t level, proven_u8str_view_t inner, rubraview_fs_listing_t listing,
                               const picker_after_t *after) {
    bool places = kinds->places, recent = kinds->recent, desktop = kinds->desktop;
    bool in_arc = kinds->in_arc, in_book = kinds->in_book, leave_arc = kinds->leave_arc;
    /* Where it was; another folder goes on the way back. */
    char was[PICKER_HIST_PATH];
    size_t was_len = app->picker_dir.size < sizeof(was) ? app->picker_dir.size : 0;
    if (was_len) proven_sys_mem_copy(was, app->picker_dir.ptr, was_len);
    /* R402.2: a favourite entered as a folder is one, kept so */
    if (!places && !recent && !desktop && !in_arc && !in_book && listing.count > 0 &&
        rubraview_favorites_find(&app->favorites, dir) < app->favorites.count) favorite_learn_kind(app, dir, true);
    /* The reader's favourites first on the PC page, every one of them (owner,
       2026-10-17: the places bar shows as many as fit; the list shows all). */
    if (places && app->favorites.count > 0) {
        proven_result_mem_mut_t res = rubraview_arena_alloc_array(pa, app->favorites.count + listing.count, sizeof(rubraview_fs_entry_t));
        if (proven_is_ok(res.err)) {
            rubraview_fs_entry_t *all = (rubraview_fs_entry_t *)(void *)res.value.ptr;
            for (size_t i = 0; i < app->favorites.count; ++i) {
                /* 1.24.0: a favourite may be a file. R402.2: the kind kept first; RV-392 (R437.7): else told by its
                   name, nothing asked of a disk or the network (a sleeping disk, a host gone); learnt when it is used */
                proven_u8str_view_t p = app->favorites.paths[i];
                uint8_t kept = app->favorites.kinds[i];
                bool folder = kept != RUBRAVIEW_FAVORITE_KIND_UNKNOWN ? kept == RUBRAVIEW_FAVORITE_KIND_FOLDER
                                                                     : rubraview_favorites_named_folder(p);
                all[i] = (rubraview_fs_entry_t){ .name = rubraview_favorites_title(&app->favorites, i),
                                                 .path = app->favorites.paths[i], .is_directory = folder };
            }
            if (listing.count) proven_sys_mem_copy(all + app->favorites.count, listing.entries, listing.count * sizeof(rubraview_fs_entry_t));
            listing.entries = all;
            listing.count += app->favorites.count;
        }
    }
    /* D-258 (owner, 2026-11-02: "모든 파일이 다 보이게"): every file, a RAR set's later volumes too; what the viewer
       does not show opens in its own program (picker_activate). Was: only what the viewer opens (2026-09-21). */
    if (in_book && picker_every_file(app)) {
        book_listing_whole(app, pa, &level, inner, dir);
        listing = level.listing;
    }
    if (choose_mode_on() && !in_book && !in_arc && !places && !recent) {   /* RV-314: folders, and the files of the kind asked */
        size_t kept = 0;
        for (size_t i = 0; i < listing.count; ++i)
            if (choose_lists(listing.entries[i].name, listing.entries[i].is_directory)) listing.entries[kept++] = listing.entries[i];
        listing.count = kept;
    } else if (!picker_every_file(app) && !in_book && !in_arc && !places && !recent) {
        /* Viewer's files: folders and what the viewer opens, a RAR set by its first volume (owner, 2026-09-21, 2026-10-01) */
        size_t kept = 0;
        for (size_t i = 0; i < listing.count; ++i) {
            const rubraview_fs_entry_t *e = &listing.entries[i];
            if (!e->is_directory && (!picker_viewer_opens(e->name) || rubraview_page_source_is_later_volume(e->name))) continue;
            listing.entries[kept++] = *e;
        }
        listing.count = kept;
    }
    /* Only refuse opening an empty virtual PC page; real empty folders / drives still open the browser when asked. */
    if (listing.count == 0 && places) return;

    /* RV-392: from here the listing is applied; what the reader is leaving changes only now. */
    proven_u8str_view_t was_dir = { .ptr = (const proven_byte_t *)was, .size = was_len };
    if (after->hist) {   /* Back or Forward: the target off one stack, the folder left onto the other */
        int32_t *from = after->hist > 0 ? &app->picker_fwd_n : &app->picker_back_n;
        if (*from > 0) --*from;
        if (was_len) picker_hist_push(app, after->hist < 0, was_dir);
    } else if (app->picker_open && was_len && !rubraview_path_same(was_dir, dir)) {
        picker_hist_push(app, false, was_dir);
        app->picker_fwd_n = 0;
    }
    if (app->rename_active && (app->rename_is_path || app->rename_is_filter) && (was_len == 0 || !rubraview_path_same(was_dir, dir)))
        rename_end(app);
    if (leave_arc) picker_leave_archive(app);

    /* Directories first, then files, each in the Sort by order — folders are
       what a reader scans for first on a touch screen. */
    rubraview_sort_item_t *items = NULL;
    if (!places && !in_book && !recent && listing.count > 0) {   /* the recent files stay newest first */
        proven_result_mem_mut_t res = rubraview_arena_alloc_array(pa, listing.count, sizeof(rubraview_sort_item_t));
        if (proven_is_ok(res.err)) {
        items = (rubraview_sort_item_t*)(void*)res.value.ptr;
        for (size_t i = 0; i < listing.count; ++i) {
            items[i] = (rubraview_sort_item_t){
                .name = listing.entries[i].name,
                .mtime = listing.entries[i].mtime,
                .ctime = listing.entries[i].ctime,
                .size_bytes = listing.entries[i].size_bytes,
                .tag = (uint64_t)i,
            };
        }
        /* Settings > Files > Sort by, as the pages are turned (owner,
           2026-09-28); the two passes below put the folders first. */
        bool ascending = true;
        rubraview_sort_mode_t mode = folder_sort_mode(app, &ascending);
        rubraview_sort_items(items, listing.count, mode, ascending, NULL);

        proven_result_mem_mut_t ordered_res =
            rubraview_arena_alloc_array(pa, listing.count, sizeof(rubraview_fs_entry_t));
        if (proven_is_ok(ordered_res.err)) {
            rubraview_fs_entry_t *ordered = (rubraview_fs_entry_t*)(void*)ordered_res.value.ptr;
            size_t out = 0;
            bool ff = picker_folders_first(app);
            for (int p = 0; p < 2; ++p) {
                int folder_pass = (p == 0) ? (ff ? 1 : 0) : (ff ? 0 : 1);
                for (size_t i = 0; i < listing.count; ++i) {
                    const rubraview_fs_entry_t *e = &listing.entries[items[i].tag];
                    if ((int)e->is_directory != folder_pass) continue;
                    ordered[out++] = *e;
                }
            }
            listing.entries = ordered;
        }
        }
    }

    /* R422: no synthetic `..` row in the list; the top `▲` button, breadcrumbs,
       Backspace and Alt+Up go up to the parent folder. */
    app->picker_in_book = in_book;
    app->picker_page_of = level.page_of;
    app->picker_page_skip = 0;

    int32_t win_w = 0, win_h = 0;
    rubraview_pal_window_get_size(app->window, &win_w, &win_h);
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    double tile = PICKER_TILE * dpi;

    /* R364 (D-410): the same folder read again (a file job done, a refresh): what was ticked stays ticked, by name.
       The old rows are in the other picker arena, still whole; under a filter the folder's own rows hold them. */
    rubraview_fs_listing_t old_rows = app->picker_map ? app->picker_full : app->picker_listing;
    const bool *old_ticked = app->picker_map ? app->picker_full_selected : app->picker_selected;
    bool same_folder = app->picker_dir.size > 0 && proven_u8str_view_eq(dir, app->picker_dir);
    app->picker_selected = NULL;
    if (listing.count > 0) {
        proven_result_mem_mut_t sel_res = rubraview_arena_alloc_array(pa, listing.count, sizeof(bool));
        app->picker_selected = proven_is_ok(sel_res.err) ? (bool*)(void*)sel_res.value.ptr : NULL;
        if (app->picker_selected) proven_sys_mem_set(app->picker_selected, 0, listing.count * sizeof(bool));
        if (app->picker_selected && same_folder && old_ticked)
            (void)rubraview_picker_carry_ticks(pa, &old_rows, old_ticked, &listing, app->picker_selected);
    }

    rubraview_picker_mode_t mode = app->picker.mode;   /* the mode outlives the folder */
    picker_thumbs_free(app);
    app->picker_generation++;
    if (app->thumbs) rubraview_pal_thumbs_generation(app->thumbs, app->picker_generation);
    app->picker_thumbs = (struct picker_thumb *)rubraview_alloc_zero(listing.count ? listing.count : 1, sizeof(*app->picker_thumbs));
    app->picker_thumb_count = app->picker_thumbs ? listing.count : 0;
    app->picker_dir = dir;
    app->picker_crumbs_scroll = 1e9;
    app->favpop_open = false;
    if (pa != app->arena) app->picker_side ^= 1;   /* the new listing is the one shown */
    app->picker_listing = listing;
    app->picker = rubraview_picker_create(&app->picker_listing, tile,
                                          (double)win_h - picker_top(app) - (PICKER_HEADER_HEIGHT + PICKER_TOOL_HEIGHT + PICKER_ACTION_HEIGHT) * dpi,
                                          picker_columns(app));
    picker_layout(app);
    app->picker.selected = app->picker_selected;
    rubraview_picker_set_mode(&app->picker, mode);
    /* The focus starts on the first file: the folders are for
       going somewhere, and "Same type" reads the focused file. */
    for (size_t i = 0; i < listing.count; ++i) {
        if (!listing.entries[i].is_directory) { app->picker.focus = i; break; }
    }
    app->picker_focus_set = false;   /* R364: a folder read anew: nothing chosen yet */
    app->picker_anchor = SIZE_MAX;
    app->picker_span_end = SIZE_MAX;
    picker_alone_forget(app);
    picker_apply_sort(app);   /* the column chosen in the details view, kept (owner, 2026-10-16) */
    picker_filter_forget(app);   /* 1.22.0: the folder is what a filter is taken from */
    /* RV-373 (R407, owner, 2026-12-03: "폴더 또는 압축파일에서 빠져나왔을 때 ... 그 폴더 또는 압축파일에 선택이 되어있게(체크박스를
       키는게 아니라 단순 선택이고 화면에 곧바로 보인다는 뜻. 스크롤 위치가 그 근처여야 함)"): the folder or archive just left
       lit (the focus, chosen; nothing ticked) and brought into sight */
    if (was_len && !same_folder) {
        size_t at = rubraview_picker_came_from(&app->picker_listing, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)was, .size = was_len });
        if (at < app->picker_listing.count) {
            app->picker.focus = at;
            app->picker_focus_set = true;
            rubraview_picker_reveal_focus(&app->picker);
        }
    }
    /* RV-202: kept by length: the lengths not known yet are read, and the folder sorted again when they are */
    int32_t kept = (int32_t)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort"))) - 1;
    if ((kept == RUBRAVIEW_PICKER_SORT_LENGTH || kept == RUBRAVIEW_PICKER_SORT_RESOLUTION) && !app->picker_in_book &&
        !rubraview_picker_is_places(app->picker_dir))
        (void)facts_read_for_sort(app, SHAPE_FOR_PICKER, FACTS_THEN_PICKER_SORT, kept,
                                  rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort_desc")) > 0.5);
    picker_after_apply(app, after);
}

/* ---- RV-392 (R437, D-443): a folder read on a thread of its own ---- */

/* Shared by the UI thread and the reading's thread, each holding a reference: the last to let go frees it, so a
   reading stuck on a share that is gone is left to end by itself and the viewer never waits on it. */
typedef struct picker_read {
    atomic_int refs, stop, found, done;
    uint32_t generation;
    HWND hwnd;                     /* woken when it is done (a window gone takes the message as nothing) */
    HANDLE thread;
    bool reached;                  /* RV-326: signed in already: not asked twice */
    bool was_open;                 /* the browser was open when it started: closed since (a file opened), it is dropped */
    bool places, desktop;          /* R437.8: the PC page or the desktop, not a folder */
    bool probe;                    /* R437.6: the network asked first, on the thread (a place entered from elsewhere) */
    uint8_t target_mode;           /* PICKER_TARGET_* (RV-392 P1e / B5) */
    bool target_is_file;
    bool target_missing;
    bool target_stat_ok;
    proven_u8str_view_t list_dir;  /* directory actually listed (parent when revealing a file) */
    uint8_t arc;                   /* PICKER_ARC_*: `dir` is an archive, its entries read into `ix` (R446) */
    rubraview_codepage_t names;
    arc_keys_t keys;
    rubraview_archive_index_t *ix;
    rubraview_archive_result_t arc_result;
    bool broke;
    uint32_t serial;               /* BOOK: the source it is of */
    atomic_int probing;            /* the network being asked now: the card says so */
    rubraview_net_reach_t net;     /* what the network said (NOT_UNC when it was not asked) */
    char why[256];                 /* and why, in Windows' words */
    proven_u8str_view_t dir;       /* in its own arena */
    void *mem;
    proven_arena_t arena;
    rubraview_fs_listing_t listing;
} picker_read_t;

static void picker_read_release(picker_read_t *r) {
    if (!r || atomic_fetch_sub(&r->refs, 1) != 1) return;
    if (r->thread) CloseHandle(r->thread);
    if (r->ix) rubraview_archive_index_free(r->ix);
    rubraview_free(r->ix);
    arc_keys_wipe(&r->keys);
    rubraview_free(r->mem);
    rubraview_free(r);
}

/* RUBRAVIEW_READ_SLOW=<ms>: a slow share played for the VM checks (T691, T696): the reading waits that long, stoppable */
static void read_slow(picker_read_t *r) {
    WCHAR slow[16];
    DWORD sn = GetEnvironmentVariableW(L"RUBRAVIEW_READ_SLOW", slow, 16);
    for (long ms = (sn > 0 && sn < 16) ? wcstol(slow, NULL, 10) : 0; ms > 0 && !atomic_load(&r->stop); ms -= 50) Sleep(50);
}

static void read_probe(picker_read_t *r) {
    atomic_store(&r->probing, 1);
    read_slow(r);
    r->net = atomic_load(&r->stop) ? RUBRAVIEW_NET_NOT_UNC : rubraview_pal_net_probe(r->dir, r->why, sizeof r->why);
    atomic_store(&r->probing, 0);
}

static DWORD WINAPI picker_read_main(LPVOID p) {
    picker_read_t *r = p;
    r->net = RUBRAVIEW_NET_NOT_UNC;
    r->list_dir = r->dir;
    if (r->probe) read_probe(r);
    if (r->places || r->desktop) {
        bool com = SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));   /* the shell's desktop */
        read_slow(r);
        if (!atomic_load(&r->stop)) r->listing = r->places ? rubraview_pal_fs_list_places(&r->arena) : rubraview_pal_fs_list_desktop(&r->arena);
        if (com) CoUninitialize();
    } else if (rubraview_readjob_after_probe(r->net) == RUBRAVIEW_READ_NET_SHOW && !atomic_load(&r->stop)) {
        bool remote = rubraview_pal_net_is_remote(r->dir);
        if (r->arc) {
            r->arc_result = arclist_read(r->dir, r->names, &r->keys, &r->stop, &r->found, r->ix, &r->broke);
        } else if (r->target_mode == PICKER_TARGET_OPEN_VIEWER) {
            rubraview_fs_entry_t st;
            r->target_stat_ok = rubraview_pal_fs_stat(&r->arena, r->dir, &st);
            read_slow(r);
            if (!r->target_stat_ok &&
                rubraview_readjob_probe_after(remote, r->reached, r->probe, 0, atomic_load(&r->stop)) &&
                !rubraview_pal_fs_exists(r->dir)) {
                read_probe(r);
            }
            if (rubraview_readjob_after_probe(r->net) == RUBRAVIEW_READ_NET_SHOW && !r->target_stat_ok) {
                r->target_missing = true;
            }
        } else if (r->target_mode != PICKER_TARGET_DIR) {
            rubraview_fs_entry_t st;
            r->target_stat_ok = rubraview_pal_fs_stat(&r->arena, r->dir, &st);
            if (r->target_stat_ok && !st.is_directory) {
                r->target_is_file = true;
                if (r->target_mode == PICKER_TARGET_REVEAL_FILE) {
                    proven_u8str_view_t parent = rubraview_path_dirname(r->dir);
                    if (parent.size > 0) {
                        r->list_dir = parent;
                        r->listing = rubraview_pal_fs_list_dir_watched(&r->arena, parent, &r->stop, &r->found);
                    }
                }
            } else {
                r->listing = rubraview_pal_fs_list_dir_watched(&r->arena, r->dir, &r->stop, &r->found);
                read_slow(r);
                if (rubraview_readjob_probe_after(remote, r->reached, r->probe, r->listing.count, atomic_load(&r->stop)) &&
                    !r->target_stat_ok && !rubraview_pal_fs_exists(r->dir)) {
                    read_probe(r);
                }
                if (rubraview_readjob_after_probe(r->net) == RUBRAVIEW_READ_NET_SHOW && !r->target_stat_ok && r->listing.count == 0 &&
                    rubraview_path_unc(r->dir, NULL, NULL) != RUBRAVIEW_UNC_SERVER) {
                    r->target_missing = true;
                }
            }
        } else {
            r->listing = rubraview_pal_fs_list_dir_watched(&r->arena, r->dir, &r->stop, &r->found);
            read_slow(r);
            /* RV-326 (R375): a server's or mapped drive's folder that lists nothing may want a sign-in */
            if (rubraview_readjob_probe_after(remote, r->reached, r->probe, r->listing.count, atomic_load(&r->stop)) &&
                !rubraview_pal_fs_exists(r->dir)) read_probe(r);
        }
    }
    atomic_store(&r->done, 1);
    PostMessageW(r->hwnd, WM_NULL, 0, 0);
    picker_read_release(r);
    return 0;
}

bool picker_read_pending(const app_state_t *app) { return app->picker_read != NULL; }

static void read_card_close(app_state_t *app) {
    rubraview_card_close(&app->read_card);
    app->read_cancel = (rubraview_pal_rect_t){ 0 };
}

static void picker_read_start(app_state_t *app, proven_u8str_view_t dir, const picker_after_t *after, bool reached, bool probe) {
    picker_read_t *r = rubraview_alloc_zero(1, sizeof *r);
    void *mem = r ? rubraview_alloc(PICKER_ARENA_BYTES) : NULL;
    picker_after_t *keep = mem ? rubraview_alloc(sizeof *keep) : NULL;
    if (!keep) {
        rubraview_free(mem);
        rubraview_free(r);
        osd_say(app, TU8("not enough memory to read the folder"));
        return;
    }
    *keep = *after;
    r->mem = mem;
    r->arena = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t *)mem, .size = PICKER_ARENA_BYTES });
    /* R437.6: made whole by its letters: asking a host that is not there, or a sleeping disk, would hold the window here */
    r->places = rubraview_picker_is_places(dir);
    r->desktop = rubraview_picker_is_desktop(dir);
    r->dir = r->places ? PROVEN_LIT(RUBRAVIEW_PICKER_PLACES) : r->desktop ? PROVEN_LIT(RUBRAVIEW_PICKER_DESKTOP) : rubraview_pal_fs_full_path(&r->arena, dir);
    r->reached = reached;
    r->probe = probe;
    r->target_mode = after->target_mode;
    r->arc = after->arc;
    if (r->arc) {
        r->ix = rubraview_alloc_zero(1, sizeof *r->ix);
        r->names = r->arc == PICKER_ARC_BOOK && app->names_codepage >= 0 ? (rubraview_codepage_t)app->names_codepage : app->archive_codepage;
        r->serial = app->source_serial;
        arc_keys_take(app, &r->keys);
    }
    r->was_open = app->picker_open;
    r->hwnd = (HWND)rubraview_pal_window_native_handle(app->window);
    atomic_init(&r->refs, 2);
    r->generation = rubraview_readjob_begin(&app->picker_readjob, rubraview_pal_time_now_seconds());
    r->thread = r->dir.size && (!r->arc || r->ix) ? CreateThread(NULL, 0, picker_read_main, r, 0, NULL) : NULL;
    if (!r->thread) {
        (void)rubraview_readjob_cancel(&app->picker_readjob);
        rubraview_free(r->ix);
        arc_keys_wipe(&r->keys);
        rubraview_free(keep);
        rubraview_free(mem);
        rubraview_free(r);
        osd_say(app, TU8("the folder could not be read"));
        return;
    }
    app->picker_read = r;
    app->picker_read_after = keep;
    if (view_read_from_picker(app) && !rubraview_path_same(r->dir, app->picker_dir)) view_read_drop(app);   /* R444: gone elsewhere instead */
    read_card_close(app);   /* opened where it is drawn, at once (D-443) */
    app_log(app, "read", r->dir);
}

/* R446: the entries of `archive` read on a thread, then its folder `inside` ("" its top) shown; until then, and when it
   cannot be read, everything stays as it is. */
void picker_archive_read(app_state_t *app, proven_u8str_view_t archive, proven_u8str_view_t inside, const picker_after_t *after) {
    picker_after_t *arc = rubraview_alloc(sizeof *arc);
    if (!arc) return;
    *arc = *after;
    arc->arc = PICKER_ARC_ENTER;
    if (inside.size >= sizeof arc->inside) inside = PROVEN_LIT("");
    (void)rubraview_fmt(arc->inside, sizeof arc->inside, "{}", PROVEN_ARG(inside));
    archive = app_keep(app, archive);   /* it may be the reading's that is dropped, or the browser's */
    picker_read_drop(app);
    bool probe = rubraview_readjob_probe_first(rubraview_pal_net_is_remote(archive), rubraview_path_net_root(archive),
                                               app->picker_open ? rubraview_path_net_root(app->picker_dir) : PROVEN_LIT(""));
    picker_read_start(app, archive, arc, false, probe);
    rubraview_free(arc);
}

/* The archive looked into was written again: what is known of its entries is no longer so. The reader's way on to
   somewhere else is not undone. */
void picker_archive_again(app_state_t *app, proven_u8str_view_t archive, proven_u8str_view_t inside) {
    if (picker_in_archive(app)) arc_index_forget(app);
    if (app->picker_read) { app->picker_relist_owed = true; return; }
    picker_archive_read(app, archive, inside, &(picker_after_t){ .show = PICKER_SHOW_ON });
}

/* An archive's entries (`index`, malloc'd, taken) are the tree gone about in, its folder `inside` shown. */
void picker_archive_show(app_state_t *app, proven_u8str_view_t archive, struct rubraview_archive_index *index,
                         proven_u8str_view_t inside, const picker_after_t *after) {
    char *path = rubraview_strndup_view(archive);
    if (!path || !index) {
        rubraview_free(path);
        if (index) rubraview_archive_index_free(index);
        rubraview_free(index);
        return;
    }
    picker_leave_archive(app);
    app->picker_arc_path = path;
    app->picker_arc_index = index;
    proven_u8str_view_t top = proven_u8str_view_from_cstr(path);
    picker_navigate_to(app, inside.size > 0 && rubraview_picker_inside_archive(inside, top, NULL) ? inside : top, after);
}

/* An archive asked for by Explorer, a drop or a launch is being read, to be shown or opened. */
bool picker_read_opens(const app_state_t *app) { return app->picker_read && app->picker_read_after && app->picker_read_after->else_book; }

/* The reading's archive: `r` and `after` are done with here. */
static void picker_arc_take(app_state_t *app, picker_read_t *r, picker_after_t *after) {
    proven_u8str_view_t archive = app_keep(app, r->dir), inside = proven_u8str_view_from_cstr(after->inside);
    bool done = r->arc_result == RUBRAVIEW_ARCHIVE_DONE;
    if (r->broke) app_log(app, "read", PROVEN_LIT("an archive ended the process that read it; the viewer goes on"));
    uint8_t arc = after->arc;
    after->arc = PICKER_ARC_NONE;   /* what follows is a level in memory */
    if (arc == PICKER_ARC_BOOK) {
        if (r->serial == app->source_serial) {   /* unread (locked, broken): none, and the pages alone are listed */
            if (app->book_index) { rubraview_archive_index_free(app->book_index); rubraview_free(app->book_index); }
            app->book_index = r->ix;
            app->book_index_serial = app->source_serial;
            r->ix = NULL;
            picker_navigate_to(app, inside, after);
        }
    } else if (done) {
        rubraview_archive_index_t *ix = r->ix;
        r->ix = NULL;
        picker_archive_show(app, archive, ix, inside, after);
    } else if (after->else_book) {
        bool close = after->else_close;
        picker_read_release(r);
        rubraview_free(after);
        open_path_then(app, archive, &(view_then_t){ .what = VIEW_THEN_OPEN, .close_picker = close });
        return;
    } else {
        bool locked = r->arc_result == RUBRAVIEW_ARCHIVE_PASSWORD_NEEDED || r->arc_result == RUBRAVIEW_ARCHIVE_PASSWORD_WRONG;
        osd_say(app, locked ? TU8("its names are locked: extract it, and its password is asked") : TU8("that archive cannot be read"));
    }
    picker_read_release(r);
    rubraview_free(after);
}

void picker_open_target_async(app_state_t *app, proven_u8str_view_t path, const picker_after_t *after) {
    if (!after || path.size == 0) return;
    picker_read_drop(app);
    path = rubraview_path_normalize_win(app->arena, app_keep(app, path));
    picker_read_start(app, path, after, false, rubraview_pal_net_is_remote(path));
}

/* The reading going let go of: its result, if it comes, is dropped; nothing the reader sees has changed. */
void picker_read_drop(app_state_t *app) {
    picker_read_t *r = app->picker_read;
    if (!r) return;
    atomic_store(&r->stop, 1);
    if (!atomic_load(&r->done)) CancelSynchronousIo(r->thread);   /* a share that does not answer: its wait ended */
    (void)rubraview_readjob_cancel(&app->picker_readjob);
    app->picker_read = NULL;
    rubraview_free(app->picker_read_after);
    app->picker_read_after = NULL;
    read_card_close(app);
    picker_read_release(r);
}

bool picker_read_cancel(app_state_t *app) {
    if (!app->picker_read) return false;
    picker_read_drop(app);
    osd_say(app, TU8("reading the folder stopped"));
    if (app->picker_relist_owed && app->picker_open && app->picker_dir.size > 0) {   /* what a job changed meanwhile */
        app->picker_relist_owed = false;
        picker_navigate(app, app_keep(app, app->picker_dir));
    }
    return true;
}

/* R437.8: the usual folders and the drives for the places bar, asked once on a thread of their own: a folder moved to a
   share that is gone, or a sleeping disk, holds nothing. Until they are known the bar has PC and the favourites. */
typedef struct places_read { atomic_int done; HWND hwnd; void *mem; proven_arena_t arena; rubraview_fs_listing_t listing; } places_read_t;

static places_read_t *g_places_read;   /* the UI thread's; the thread is done with it at `done` */

static DWORD WINAPI places_read_main(LPVOID p) {
    places_read_t *r = p;
    HWND hwnd = r->hwnd;
    r->listing = rubraview_pal_fs_list_places(&r->arena);
    atomic_store(&r->done, 1);   /* freed by the UI thread from here on */
    PostMessageW(hwnd, WM_NULL, 0, 0);
    return 0;
}

void picker_places_ask(app_state_t *app) {
    enum { PLACES_BYTES = 1 << 20 };
    if (app->picker_places.count > 0 || g_places_read) return;
    places_read_t *r = rubraview_alloc_zero(1, sizeof *r);
    void *mem = r ? rubraview_alloc(PLACES_BYTES) : NULL;
    if (mem) {
        r->mem = mem;
        r->arena = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t *)mem, .size = PLACES_BYTES });
        r->hwnd = (HWND)rubraview_pal_window_native_handle(app->window);
        atomic_init(&r->done, 0);
        HANDLE t = CreateThread(NULL, 0, places_read_main, r, 0, NULL);
        if (t) { CloseHandle(t); g_places_read = r; return; }
    }
    rubraview_free(mem);   /* asked again the next time the browser opens */
    rubraview_free(r);
}

size_t picker_places_take(app_state_t *app) {
    places_read_t *r = g_places_read;
    if (!r || !atomic_load(&r->done)) return 0;
    g_places_read = NULL;
    app->picker_places = rubraview_fs_listing_copy(app->arena, &r->listing);
    rubraview_free(r->mem);
    rubraview_free(r);
    return 1;
}

void picker_read_poll(app_state_t *app) {
    picker_read_t *r = app->picker_read;
    if (!r || !atomic_load(&r->done)) return;
    /* the browser closed since it began (a file opened from the folder on screen): nothing more to show */
    if (r->was_open && !app->picker_open) { picker_read_drop(app); app->picker_relist_owed = false; return; }
    /* a row of the folder on screen being renamed, its menu or a Delete armed: they act on rows by place, so the
       listing waits until they are done (the card stays; Esc still cancels) */
    if ((app->rename_active && !app->rename_is_path && !app->rename_is_filter) || app->ctx_open ||
        app->picker_confirm.until > rubraview_pal_time_now_seconds()) return;
    app->picker_relist_owed = false;
    picker_after_t *after = app->picker_read_after;
    app->picker_read = NULL;
    app->picker_read_after = NULL;
    read_card_close(app);
    if (rubraview_readjob_take(&app->picker_readjob, r->generation)) {
        rubraview_read_net_t net = rubraview_readjob_after_probe(r->net);
        if (net != RUBRAVIEW_READ_NET_SHOW) {
            /* R437.6: a place not there or refusing is said, nothing changed; one that asks gets Windows' sign-in here,
               then is read again (RV-326, R375: asked once) */
            char *dir = rubraview_strndup_view(r->dir);
            if (net == RUBRAVIEW_READ_NET_SAY) (void)net_place_said(app, r->net, r->why);
            picker_read_release(r);
            if (net == RUBRAVIEW_READ_NET_SIGN_IN && dir && net_place_sign_in(app, proven_u8str_view_from_cstr(dir))) {
                picker_read_start(app, proven_u8str_view_from_cstr(dir), after, true, false);
                rubraview_free(dir);
                rubraview_free(after);
                return;
            }
            rubraview_pal_window_focus(app->window);
            bool fallback_places = !app->picker_open && !app->favwin.open && page_count(app) == 0 && after->show == PICKER_SHOW_ON;
            rubraview_free(dir);
            rubraview_free(after);
            if (fallback_places) {
                /* Do not strand the user in an empty viewer when an SMB favourite or last folder failed to reach. */
                picker_navigate_then(app, PROVEN_LIT(RUBRAVIEW_PICKER_PLACES), &(picker_after_t){ .focus = PICKER_FOCUS_TOP, .show = PICKER_SHOW_ON });
            }
            return;
        }
        if (r->arc) { picker_arc_take(app, r, after); return; }
        if (r->target_missing) {
            osd_say(app, TU8("that is no longer there"));
            rubraview_pal_window_focus(app->window);
            bool fallback_places = !app->picker_open && !app->favwin.open && page_count(app) == 0 && after->show == PICKER_SHOW_ON;
            picker_read_release(r);
            rubraview_free(after);
            if (fallback_places) {
                picker_navigate_then(app, PROVEN_LIT(RUBRAVIEW_PICKER_PLACES), &(picker_after_t){ .focus = PICKER_FOCUS_TOP, .show = PICKER_SHOW_ON });
            }
            return;
        }
        if (after->learn_fav_kind && r->target_stat_ok) {
            proven_u8str_view_t fav_p = app_keep(app, r->dir);
            favorite_learn_kind(app, fav_p, !r->target_is_file);
            if (app->favwin.open) favwin_build(app);
        }
        if (after->close_favwin_on_ok) app->favwin.open = false;
        if (after->close_recentwin_on_ok) app->recentwin.open = false;
        if (after->target_mode == PICKER_TARGET_OPEN_VIEWER || (r->target_is_file && after->target_mode == PICKER_TARGET_OPEN_FILE)) {
            proven_u8str_view_t target = app_keep(app, r->dir);
            int mode = (int)after->target_mode;
            picker_read_release(r);
            rubraview_free(after);
            bool pick = mode == PICKER_TARGET_OPEN_FILE && app->picker_open;
            if (pick) { picker_activate_file(app, target); return; }   /* RV-395: as one pressed in a folder: chosen, or in its own program */
            bool was = app->picker_open;   /* R444: it stays until what is opened is read: Cancel goes back to it */
            if (open_archive_tree(app, target, was)) return;
            open_path_then(app, target, &(view_then_t){ .what = VIEW_THEN_OPEN, .close_picker = was });
            return;
        }
        proven_arena_t *pa = picker_next_arena(app);
        rubraview_fs_listing_t listing = rubraview_fs_listing_copy(pa, &r->listing);
        if (listing.count < r->listing.count) osd_say(app, TU8("not enough memory to list the whole folder"));
        proven_u8str_view_t use_dir = (r->target_is_file && after->target_mode == PICKER_TARGET_REVEAL_FILE) ? r->list_dir : r->dir;
        if (r->target_is_file && after->target_mode == PICKER_TARGET_REVEAL_FILE) {
            proven_u8str_view_t base = rubraview_path_basename(r->dir);
            after->focus = PICKER_FOCUS_NAME_CHOSEN;
            rubraview_fmt(after->text, sizeof after->text, "{}", PROVEN_ARG(base));
        }
        proven_u8str_view_t dir = arena_text(pa, (const char *)use_dir.ptr, use_dir.size, "", 0);
        picker_kinds_t kinds = { .places = r->places, .desktop = r->desktop, .leave_arc = app->picker_arc_path != NULL };
        if (dir.size) picker_list_finish(app, pa, dir, &kinds, (rubraview_archive_level_t){ 0 }, PROVEN_LIT(""), listing, after);
    }
    picker_read_release(r);
    rubraview_free(after);
}

/* The card of a folder being read (D-443: up at once): what, how many found so far, for how long, and Cancel. */
void draw_read_card(app_state_t *app, double win_w, double win_h, double dpi) {
    picker_read_t *r = app->picker_read;
    proven_u8str_view_t walked = PROVEN_LIT("");
    size_t walked_found = 0;
    bool list_file = false, dropped = false, opening = false;
    bool viewing = !r && view_read_card(app, &walked, &walked_found, &opening);   /* RV-392 P3: what the viewer opens */
    bool walking = !r && !viewing && list_walk_card(app, &walked, &walked_found, &list_file, &dropped);   /* RV-392 P2: what the list is given */
    int32_t asked_for = 0;
    bool asking = !r && !viewing && !walking && arc_fetch_card(&walked, &walked_found, &asked_for);   /* R447: before an archive is written */
    if (!r && !viewing && !walking && !asking) { if (app->read_card.open) read_card_close(app); return; }
    double pad = 20.0 * dpi, line_h = 22.0 * dpi, btn_h = 32.0 * dpi;   /* the card frame's own margin */
    double min_h = 42.0 * dpi + 20.0 * dpi + line_h + 10.0 * dpi + btn_h + 2.0 * pad;
    rubraview_card_t *cd = &app->read_card;
    if (!cd->open) {
        cd->margin = 8.0 * dpi;
        cd->edge = 6.0 * dpi;
        cd->title_height = 42.0 * dpi;
        rubraview_card_open(cd, win_w, win_h, 440.0 * dpi, min_h, 0.4, NULL);
        cd->focused = false;
    }
    rubraview_card_fit(cd, win_w, win_h, 300.0 * dpi, min_h);
    rubraview_pal_rect_t c = { cd->rect.x, cd->rect.y, cd->rect.width, cd->rect.height };
    char where[512], ell[512];
    proven_u8str_view_t shown = !r ? walked : r->places ? TU8("PC") : r->desktop ? TU8("Desktop") : r->dir;
    if (rubraview_utf8_chars(shown) > 64) shown = rubraview_middle_ellipsis(rubraview_mem_mut(ell, sizeof ell), shown, 28, 32);
    rubraview_fmt(where, sizeof where, "{}", PROVEN_ARG(shown));
    const char *title = r ? (atomic_load(&r->probing) ? T("Connecting to network...") : r->arc ? T("Opening...") : T("Reading folder..."))
                      : asking ? T("Opening...") : viewing ? (opening ? T("Opening...") : T("Reading folder..."))
                      : list_file ? T("Reading the playlist...") : dropped ? T("Opening...") : T("Reading what is added to the list...");
    double y = draw_card_frame(app, c, title, where, true, dpi);
    char line[160];
    int n = rubraview_fmt(line, sizeof line, T("{} found  ·  {} s  ·  Esc stops"), PROVEN_ARG(r ? (size_t)atomic_load(&r->found) : walked_found),
                          PROVEN_ARG(asking ? asked_for : rubraview_readjob_seconds(r ? &app->picker_readjob : viewing ? &app->view_readjob : &app->list_walkjob, rubraview_pal_time_now_seconds())));
    if (n > 0) rubraview_pal_render_draw_text(app->renderer, rubraview_bytes_view(line, n), (rubraview_pal_rect_t){ c.x + pad, y, c.width - 2.0 * pad, line_h },
                                              13.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    const char *words[1] = { T("Cancel") };
    draw_card_buttons(app, c, words, 1, &app->read_cancel, dpi);
}

bool read_card_press(app_state_t *app, double x, double y) {
    if ((!app->picker_read && !app->view_read && !app->list_walk && !arc_fetch_pending()) || !app->read_card.open) return false;
    if (pal_rect_has(app->read_cancel, x, y)) { if (!picker_read_cancel(app) && !view_read_cancel(app) && !list_walk_cancel(app)) (void)arc_fetch_cancel(app); return true; }
    bool on = rubraview_card_press(&app->read_card, x, y);
    app->read_card.focused = false;   /* it takes no keys but Esc */
    return on;
}

/* RV-392 (R437): the caller's part, once the folder is listed. */
static void picker_after_apply(app_state_t *app, const picker_after_t *after) {
    if (after->show == PICKER_SHOW_IF_LISTED && app->picker_listing.count > 0) app->picker_open = true;
    else if (after->show == PICKER_SHOW_ON) app->picker_open = true;
    if (after->add_mode && app->picker_open) {   /* 1.22.0: a tap picks, Add to the list joins them */
        app->picker_add_mode = true;
        rubraview_picker_set_mode(&app->picker, RUBRAVIEW_PICK_INDIVIDUAL);
        osd_say(app, TU8("pick what to add, then Add to the list"));
    }
    proven_u8str_view_t text = proven_u8str_view_from_cstr(after->text);
    switch (after->focus) {
        case PICKER_FOCUS_TOP:
            if (!app->picker_focus_set) app->picker.focus = 0;   /* RV-373: the folder just left keeps it */
            break;
        case PICKER_FOCUS_FIRST:
            app->picker.focus = 0;
            break;
        case PICKER_FOCUS_NAME:
        case PICKER_FOCUS_NAME_CHOSEN: {
            bool chosen = after->focus == PICKER_FOCUS_NAME_CHOSEN;
            for (size_t i = 0; i < app->picker_listing.count; ++i) {
                if (!proven_u8str_view_eq(app->picker_listing.entries[i].name, text)) continue;
                app->picker.focus = i;   /* R364: the focus on it, the check boxes untouched */
                if (chosen) { app->picker_focus_set = true; picker_alone_forget(app); }
                rubraview_picker_reveal_focus(&app->picker);
                return;
            }
            if (chosen) {
                app->picker.focus = 0;
                osd_say(app, TU8("that file is not listed here (the filter, or the files shown?)"));
            }
            break;
        }
        case PICKER_FOCUS_BOOK_PAGE:
            if (!app->picker_in_book || !app->picker_page_of || after->page < 0) break;
            for (size_t i = app->picker_page_skip; i < app->picker_listing.count; ++i) {
                if (app->picker_page_of[i - app->picker_page_skip] != (size_t)after->page) continue;
                app->picker.focus = i;
                rubraview_picker_reveal_focus(&app->picker);
                break;
            }
            break;
        case PICKER_FOCUS_REFRESH: {
            bool found = false;
            if (after->filter[0]) picker_filter_set(app, cstr(after->filter));
            app->picker.focus = rubraview_picker_refind(&app->picker_listing, text, after->was, &found);
            app->picker_focus_set = after->chosen && found;   /* another file in its row was not chosen: nothing acts on it */
            picker_layout(app);
            app->picker.scroll_offset = after->scroll;
            rubraview_picker_scroll_by(&app->picker, 0.0);
            osd_say(app, TU8("the list is read again"));
            break;
        }
        default:
            break;
    }
}

/* The extension of the item the focus is on, ".jpg" and such. */
proven_u8str_view_t picker_focus_extension(const app_state_t *app) {
    proven_u8str_view_t none = PROVEN_LIT("");
    if (app->picker.focus < app->picker_listing.count) {
        const rubraview_fs_entry_t *entry = &app->picker_listing.entries[app->picker.focus];
        if (!entry->is_directory) return rubraview_path_ext(entry->name);
    }
    /* The focus is on a folder: the first picked file answers instead. */
    for (size_t i = 0; i < app->picker_listing.count; ++i) {
        if (!app->picker_selected || !app->picker_selected[i]) continue;
        if (app->picker_listing.entries[i].is_directory) continue;
        return rubraview_path_ext(app->picker_listing.entries[i].name);
    }
    return none;
}

void rename_extension_begin(app_state_t *app);
void rename_picker_begin(app_state_t *app, size_t at);
void ext_switch(app_state_t *app, int32_t row);
void rename_extension_apply(app_state_t *app);
void text_find_step(app_state_t *app, bool forward);
void rename_picker_commit(app_state_t *app);
void open_set_from_entries(app_state_t *app, rubraview_fs_entry_t *entries, size_t count, proven_u8str_view_t said);

/* The picked files, gathered as a listing the page source can take. */

size_t picker_picked_entries(app_state_t *app, rubraview_fs_entry_t **out) {
    size_t picked = 0;
    if (picker_in_archive(app)) return 0;   /* RV-207: names inside an archive are no files to copy, move or recycle */
    rubraview_picker_operand_t op = picker_operand(app);   /* R364: the ticked, else the focus */
    for (size_t i = 0; i < app->picker_listing.count; ++i) {
        if (picker_operand_has(app, &op, i)) picked++;   /* 1.22.0: folders too */
    }
    if (picked == 0) return 0;
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, picked, sizeof(rubraview_fs_entry_t));
    if (!proven_is_ok(res.err)) return 0;
    rubraview_fs_entry_t *entries = (rubraview_fs_entry_t*)(void*)res.value.ptr;
    size_t n = 0;
    for (size_t i = 0; i < app->picker_listing.count; ++i) {
        if (!picker_operand_has(app, &op, i)) continue;
        entries[n++] = app->picker_listing.entries[i];
    }
    *out = entries;
    return n;
}

proven_u8str_view_t picker_write_dir(app_state_t *app) {
    if (app->picker_dir.size == 0 || rubraview_picker_is_places(app->picker_dir) ||
        rubraview_picker_is_recent(app->picker_dir) || app->picker_in_book || picker_in_archive(app) ||
        rubraview_path_unc(app->picker_dir, NULL, NULL) == RUBRAVIEW_UNC_SERVER)   /* RV-326: a server holds shares, not folders */
        return PROVEN_LIT("");
    if (rubraview_picker_is_desktop(app->picker_dir))
        return rubraview_pal_fs_desktop_dir(app->arena);
    return app->picker_dir;
}

/* The picked files as a playlist of their own, then opened (owner,
   2026-09-23, who preferred this to opening them loose). The file is
   `PlaylistNNNN.m3u8` in this folder — the first number not taken. */
void picker_make_playlist(app_state_t *app) {
    rubraview_fs_entry_t *entries = NULL;
    size_t n = picker_picked_entries(app, &entries);
    if (n == 0) { osd_say(app, TU8("pick some files first")); return; }

    proven_u8str_view_t target_dir = picker_write_dir(app);
    if (target_dir.size == 0) { osd_say(app, TU8("could not write the playlist")); return; }

    rubraview_playlist_t list = {0};
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, n, sizeof(rubraview_playlist_entry_t));
    if (!proven_is_ok(res.err)) return;
    list.entries = (rubraview_playlist_entry_t*)(void*)res.value.ptr;
    size_t files = 0;
    for (size_t i = 0; i < n; ++i) {
        if (entries[i].is_directory) continue;   /* 1.22.0: a folder picked is not a song */
        proven_u8str_view_t entry_dir = rubraview_path_dirname(entries[i].path);
        list.entries[files] = (rubraview_playlist_entry_t){
            .path = rubraview_path_same(entry_dir, target_dir) ? entries[i].name : entries[i].path
        };
        entries[files++] = entries[i];
    }
    if (files == 0) { osd_say(app, TU8("pick some files first")); return; }
    n = files;
    list.count = n;

    proven_u8str_view_t text = rubraview_playlist_serialize_m3u8(app->arena, &list);
    if (text.size == 0) { osd_say(app, TU8("could not write the playlist")); return; }

    char name[32];
    proven_u8str_view_t target = PROVEN_LIT("");
    for (int number = 1; number <= 9999; ++number) {
        int written = rubraview_fmt(name, sizeof(name), "Playlist{:04}.m3u8", PROVEN_ARG((int)number));
        if (written <= 0) return;
        proven_u8str_view_t candidate = rubraview_path_join(app->arena, target_dir,
                                                (proven_u8str_view_t){ .ptr = (const proven_byte_t *)name, .size = (size_t)written });
        rubraview_fs_entry_t taken;
        if (!rubraview_pal_fs_stat(app->arena, candidate, &taken)) { target = candidate; break; }
    }
    if (target.size == 0) { osd_say(app, TU8("too many playlists in this folder")); return; }
    if (!rubraview_pal_fs_write_file(target, text)) { osd_say(app, TU8("could not write the playlist")); return; }

    char line[96];
    int written = rubraview_fmt(line, sizeof(line), T("{} file(s) in {}"), PROVEN_ARG((size_t)n), PROVEN_ARG(name));
    open_set_from_entries(app, entries, n, written > 0 ? (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)written }
                                                       : TU8("playlist opened"));
}

/* RV-207 (owner, 2026-11-01), RV-327 (R376; owner, 2026-11-27: "파일을 우클릭 한다음 나오는 메뉴에 새 폴더 만들기 넣고, 파일하고는
   상관없이 현재 폴더에 새 폴더를 만들 수 있게 이름 입력받아 만들어 주세요. smb 드라이브에서도 잘 동작하게"): a new folder in
   the folder on screen, whatever was clicked: its name asked first ("New folder", or "New folder (2)" when that is
   there, all of it selected), then made. */
void picker_new_folder(app_state_t *app) {
    proven_u8str_view_t dir = picker_write_dir(app);
    if (dir.size == 0 || dir.size >= sizeof app->newfolder_dir) {
        osd_say(app, TU8("no new folder can be made here"));
        return;
    }
    if (app->rename_active) rename_end(app);
    proven_sys_mem_copy(app->newfolder_dir, dir.ptr, dir.size);
    app->newfolder_dir[dir.size] = '\0';
    proven_u8str_view_t want = rubraview_path_join(app->arena, dir, proven_u8str_view_from_cstr(T("New folder")));
    char free_name[RUBRAVIEW_ARCHIVE_PATH];
    proven_u8str_view_t name = proven_u8str_view_from_cstr(T("New folder"));
    if (want.size && rubraview_archive_free_folder_name(want, rubraview_pal_fs_exists, free_name, sizeof free_name))
        name = rubraview_path_basename(proven_u8str_view_from_cstr(free_name));
    rename_field_begin(app);
    rubraview_textedit_set(&app->rename_ec.te, name);
    rubraview_textedit_select_all(&app->rename_ec.te);   /* typed over at once, as Explorer's */
    app->rename_active = true;
    app->rename_is_newfolder = true;
    app->rename_composing_length = 0;
    rubraview_pal_window_text_input(app->window, true);
}

void picker_new_folder_typed(app_state_t *app) {
    rename_insert(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)app->rename_composing, .size = app->rename_composing_length });
    app->rename_composing_length = 0;
    proven_u8str_view_t typed = rubraview_textedit_text(&app->rename_ec.te);
    while (typed.size && (typed.ptr[0] == ' ' || typed.ptr[0] == '\t')) { typed.ptr++; typed.size--; }
    while (typed.size && (typed.ptr[typed.size - 1] == ' ' || typed.ptr[typed.size - 1] == '\t')) typed.size--;
    if (!rvfb_path_name_ok(typed)) {   /* the box stays to be corrected */
        osd_say(app, TU8("not a name a folder can have (none of \\ / : * ? \" < > |, no dot or space at its end)"));
        return;
    }
    proven_u8str_view_t dir = proven_u8str_view_from_cstr(app->newfolder_dir);
    proven_u8str_view_t path = PROVEN_LIT("");
    rvfb_fs_vtable_t fb_fs = rubraview_fb_fs(app);
    rvfb_err_t err = rvfb_ops_mkdir(&fb_fs, app->arena, dir, typed, &path);
    if (err == RVFB_ERR_EXISTS) { osd_say(app, TU8("a file or folder of that name is there already")); return; }
    if (err == RVFB_ERR_DENIED) return;   /* net_place_reach already displayed its reason/cancel message */
    if (err != RVFB_OK) {
        if (err == RVFB_ERR_NOMEM) rename_end(app);
        else osd_say(app, TU8("could not make the folder (no right to write there, or it is read-only)"));
        return;
    }
    app_undo_job_step(app, ++app->undo_batch, RUBRAVIEW_FHIST_NEW_FOLDER, PROVEN_LIT(""), path, 0, false);   /* RV-376 (R411.6) */
    rename_end(app);
    char made[1300];
    rubraview_fmt(made, sizeof made, "{}", PROVEN_ARG(typed));
    picker_after_t *after = rubraview_alloc_zero(1, sizeof *after);   /* lit when it is listed (RV-392) */
    if (after) {
        after->focus = PICKER_FOCUS_NAME;
        rubraview_fmt(after->text, sizeof after->text, "{}", PROVEN_ARG(cstr(made)));
        if (rubraview_path_same(dir, app->picker_dir) || rubraview_picker_is_desktop(app->picker_dir))
            picker_navigate_then(app, app->picker_dir, after);   /* it is listed now */
        else
            picker_after_apply(app, after);
        rubraview_free(after);
    }
    osd_say(app, TU8("a new folder is made"));
}

/* The picked files to the recycle bin, once the button has been pressed
   twice (§3.18.1 asks before anything leaves the disk). */
void picker_recycle(app_state_t *app) {
    rubraview_fs_entry_t *entries = NULL;
    size_t n = picker_picked_entries(app, &entries);
    if (n == 0) { osd_say(app, TU8("pick some files first")); return; }

    double now = rubraview_pal_time_now_seconds();
    if (!rubraview_confirm_armed(&app->picker_confirm, PICKER_BTN_RECYCLE, now)) {
        rubraview_confirm_press(&app->picker_confirm, PICKER_BTN_RECYCLE, now);
        char line[96];
        int written = rubraview_fmt(line, sizeof(line), T("press Recycle again to bin {} file(s)"), PROVEN_ARG((size_t)n));
        if (written > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)written });
        return;
    }
    rubraview_confirm_clear(&app->picker_confirm);

    size_t done = 0, for_good = 0;
    uint32_t batch = ++app->undo_batch;
    /* Where there is no Recycle Bin (a share), Windows asks before it deletes for good: of the lot at once, not of
       each file (owner, 2026-12-17). `purged[i]`: 1 gone that way, 2 left (a no, or it could not go). */
    size_t unbinned = 0;
    for (size_t i = 0; i < n; ++i) unbinned += rubraview_pal_fs_has_bin(entries[i].path) ? 0u : 1u;
    uint8_t *purged = NULL;
    if (unbinned > 1) {
        proven_u8str_view_t *paths = (proven_u8str_view_t *)rubraview_alloc(unbinned * sizeof(*paths));
        bool *went = (bool *)rubraview_alloc(unbinned * sizeof(bool));
        purged = (uint8_t *)rubraview_alloc(n);
        if (paths && went && purged) {
            size_t k = 0;
            for (size_t i = 0; i < n; ++i) { purged[i] = 0; if (!rubraview_pal_fs_has_bin(entries[i].path)) paths[k++] = entries[i].path; }
            (void)rubraview_pal_fs_purge_many_asking(paths, k, went);
            k = 0;
            for (size_t i = 0; i < n; ++i) if (!rubraview_pal_fs_has_bin(entries[i].path)) purged[i] = went[k++] ? 1u : 2u;
        } else {
            rubraview_free(purged);
            purged = NULL;
        }
        rubraview_free(paths);
        rubraview_free(went);
    }
    for (size_t i = 0; i < n; ++i) {
        if (purged && purged[i] == 2) continue;
        if (!(purged && purged[i] == 1) && !rubraview_pal_fs_recycle(entries[i].path)) continue;
        bool gone = (purged && purged[i] == 1) || rubraview_pal_fs_recycle_was_delete();   /* RV-329: no bin there; Windows asked */
        for_good += gone ? 1u : 0u;
        app_undo_push(app, (rubraview_file_action_t){
            .op = gone ? RUBRAVIEW_FILE_OP_PURGE : RUBRAVIEW_FILE_OP_RECYCLE,
            .source_path = app_keep(app, entries[i].path),
            .target_path = app_keep(app, entries[i].path),
            .batch = batch,
        });
        sidecar_removed(app, entries[i].path, false, batch);   /* RV-333 */
        done++;
    }
    rubraview_free(purged);
    char line[96];
    int written = done == 0 ? rubraview_fmt(line, sizeof(line), "{}", PROVEN_ARG(T("nothing was deleted")))   /* a no to Windows' question */
                : for_good ? rubraview_fmt(line, sizeof(line), T("{} file(s) deleted for good: there is no Recycle Bin there"), PROVEN_ARG(for_good))
                           : rubraview_fmt(line, sizeof(line), T("{} file(s) in the recycle bin"), PROVEN_ARG((size_t)done));
    if (written > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)written });
    picker_navigate(app, app->picker_dir);
}

/* RV-207 (owner, 2026-11-01): Ctrl+C / Ctrl+X put what is picked (nothing picked, the tile in focus) on the
   clipboard as Explorer does, so Explorer pastes it too; Ctrl+V puts what is there — from here or from Explorer —
   into the folder on screen: a name there already is asked about (RV-258, D-310), a cut is then cleared, one undo takes all of it back. */
void picker_clip_put(app_state_t *app, bool moving) {
    if (picker_in_archive(app)) { picker_clip_put_archive(app, moving); return; }   /* RV-223 */
    rubraview_fs_entry_t *entries = NULL;
    size_t n = picker_picked_entries(app, &entries);
    rubraview_fs_entry_t one;
    if (n == 0 && !app->picker_in_book && app->picker.focus < app->picker_listing.count && !picker_is_up(app, app->picker.focus) &&
        !rubraview_picker_is_places(app->picker_dir)) {
        one = app->picker_listing.entries[app->picker.focus];
        entries = &one;
        n = 1;
    }
    if (n == 0) { osd_say(app, TU8("pick some files first")); return; }
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, n, sizeof(proven_u8str_view_t));
    if (!proven_is_ok(res.err)) return;
    proven_u8str_view_t *paths = (proven_u8str_view_t*)(void*)res.value.ptr;
    for (size_t i = 0; i < n; ++i) paths[i] = entries[i].path;
    if (!rubraview_pal_clipboard_set_files(app->window, paths, n, moving)) { osd_say(app, TU8("the clipboard would not take it")); return; }
    char line[128];
    int written = rubraview_fmt(line, sizeof(line), moving ? T("{} to move: Ctrl+V in another folder") : T("{} to copy: Ctrl+V where they go"), PROVEN_ARG((size_t)n));
    if (written > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)written });
}


void picker_clip_paste(app_state_t *app) {
    bool into_archive = picker_in_archive(app);   /* RV-260: into the archive shown (D-312) */
    proven_u8str_view_t dir = into_archive ? app->picker_dir : picker_write_dir(app);
    if (dir.size == 0) {
        osd_say(app, TU8("nothing can be pasted here"));
        return;
    }
    if (!into_archive && dragout_clip_paste_into(app, dir)) return;   /* RV-380: out of an archive, straight in */
    enum { CLIP_BYTES = 1u << 20 };
    char *buf = (char*)rubraview_alloc(CLIP_BYTES);
    if (!buf) return;
    bool moving = false;
    size_t count = rubraview_pal_clipboard_get_files(app->window, buf, CLIP_BYTES, &moving);
    if (count == 0) { rubraview_free(buf); osd_say(app, TU8("no files on the clipboard: Ctrl+C or Ctrl+X them first")); return; }
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, count, sizeof(proven_u8str_view_t));
    if (!proven_is_ok(res.err)) { rubraview_free(buf); return; }
    proven_u8str_view_t *sources = (proven_u8str_view_t*)(void*)res.value.ptr;
    const char *at = buf;
    for (size_t i = 0; i < count; ++i, at += proven_cstr_len(at) + 1) sources[i] = proven_u8str_view_from_cstr(at);
    /* RV-258 (D-310): every name checked first, the clashes asked in their window, the rest at once */
    if (into_archive) arcadd_paths(app, sources, count, moving);
    else (void)filejob_start(app, dir, sources, count, moving, -1, moving);
    rubraview_free(buf);
}

/* Move or copy the picked files into a folder. */
void picker_curate_to(app_state_t *app, proven_u8str_view_t target_dir, bool moving) {
    rubraview_fs_entry_t *entries = NULL;
    size_t n = picker_picked_entries(app, &entries);
    if (n == 0) { osd_say(app, TU8("pick some files first")); return; }
    rubraview_pal_fs_make_dirs(target_dir);
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, n, sizeof(proven_u8str_view_t));
    if (!proven_is_ok(res.err)) return;
    proven_u8str_view_t *paths = (proven_u8str_view_t*)(void*)res.value.ptr;
    for (size_t i = 0; i < n; ++i) paths[i] = entries[i].path;
    /* RV-258 (D-310): as Paste — names checked first, clashes asked, one undo for the whole */
    (void)filejob_start(app, target_dir, paths, n, moving, -1, false);
}

/* Move or copy the picked files into the curation folder a digit names. */
void picker_curate(app_state_t *app, int32_t digit, bool moving) {
    proven_u8str_view_t target_dir = rubraview_curation_target(&app->curation, digit);
    if (target_dir.size == 0) { osd_say(app, TU8("no folder is bound to that number")); return; }
    picker_curate_to(app, target_dir, moving);
}

bool curation_has_numbers(const app_state_t *app) {
    for (int32_t d = 1; d <= 9; ++d) if (rubraview_curation_target(&app->curation, d).size > 0) return true;
    return false;
}

/* ---- RV-227 (D-282; owner, 2026-11-06: "여러개 중 하나의 장바구니에 담는 기능"): five baskets of paths ---- */

/* RV-320: an item's own name: a file's, or an archive entry's last part */
proven_u8str_view_t basket_item_name(const app_state_t *app, int which, size_t i) {
    proven_u8str_view_t entry = rubraview_basket_entry(&app->baskets, which, i);
    if (entry.size == 0) return rubraview_path_basename(rubraview_basket_path(&app->baskets, which, i));
    proven_u8str_view_t folder = rubraview_basket_entry_folder(entry);
    return (proven_u8str_view_t){ .ptr = entry.ptr + folder.size, .size = entry.size - folder.size };
}

size_t basket_total(const app_state_t *app) {
    size_t n = 0;
    for (int i = 0; i < RUBRAVIEW_BASKETS; ++i) n += rubraview_basket_count(&app->baskets, i);
    return n;
}

/* The basket button's upper part: what is picked waits for a basket chosen in the list. A drag let go on the button (dragout.c) sets the waiting paths itself. */
void basket_add_picked(app_state_t *app, double x, double y, double above_y) {
    rubraview_fs_entry_t *entries = NULL;
    rubraview_picker_operand_t op = picker_operand(app);   /* R364 */
    if (picker_in_archive(app) && picker_operand_count(app) > 0) {   /* RV-320 (D-402): an archive's entries, by their names in it */
        size_t total = app->picker_listing.count, k = 0;
        proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, total ? total : 1, sizeof(proven_u8str_view_t));
        if (!proven_is_ok(res.err)) return;
        proven_u8str_view_t *names = (proven_u8str_view_t *)(void *)res.value.ptr;
        char rel[RUBRAVIEW_ARCHIVE_PATH];
        for (size_t i = 0; i < total; ++i) {
            if (!picker_operand_has(app, &op, i)) continue;
            if (picker_archive_rel(app, app->picker_listing.entries[i].path, rel, sizeof rel) && rel[0]) names[k++] = app_keep(app, cstr(rel));
        }
        if (k == 0) return;
        app->basket_pending = names;
        app->basket_pending_count = k;
        rubraview_fmt(app->basket_pending_archive, sizeof app->basket_pending_archive, "{}", PROVEN_ARG(app->picker_arc_path));
        chooser_open_basket(app, BASKET_LIST_PUT_IN, x, y, above_y);
        return;
    }
    app->basket_pending_archive[0] = '\0';
    size_t n = picker_picked_entries(app, &entries);
    if (n == 0) {   /* D-286: nothing picked, the baskets to see */
        if (basket_total(app) == 0) { osd_say(app, TU8("the baskets are empty: pick files, then the Basket button")); return; }
        app->basket_pending_count = 0;
        chooser_open_basket(app, BASKET_LIST_SEE, x, y, above_y);
        return;
    }
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, n, sizeof(proven_u8str_view_t));
    if (!proven_is_ok(res.err)) return;
    app->basket_pending = (proven_u8str_view_t*)(void*)res.value.ptr;
    for (size_t i = 0; i < n; ++i) app->basket_pending[i] = app_keep(app, entries[i].path);
    app->basket_pending_count = n;
    chooser_open_basket(app, BASKET_LIST_PUT_IN, x, y, above_y);
}

/* The arrow: a basket's files into the folder on screen. */
void basket_put_open(app_state_t *app, double x, double y, double above_y) {
    if (picker_write_dir(app).size == 0) {
        osd_say(app, TU8("go to the folder they go into, then the arrow"));
        return;
    }
    if (basket_total(app) == 0) { osd_say(app, TU8("the baskets are empty: pick files, then the Basket button")); return; }
    app->basket_pending_count = 0;
    app->basket_moving = false;   /* Copy here each time it opens (the owner's answer) */
    chooser_open_basket(app, BASKET_LIST_PUT_HERE, x, y, above_y);
}

/* A basket chosen in the list: the waiting paths into it, or (from the arrow) its files here. */
void basket_chosen(app_state_t *app, int which) {
    if (app->basket_pending_count > 0) {
        size_t n = app->basket_pending_count;
        size_t added = app->basket_pending_archive[0]   /* RV-320: an archive's entries */
                     ? rubraview_basket_add_entries(&app->baskets, which, cstr(app->basket_pending_archive), app->basket_pending, n)
                     : rubraview_basket_add(&app->baskets, which, app->basket_pending, n);
        app->basket_pending_archive[0] = '\0';
        app->basket_pending_count = 0;
        app->basket_pending = NULL;
        char line[160];
        rubraview_fmt(line, sizeof line, T("basket {}: {} put in, {} in it"), PROVEN_ARG(which + 1), PROVEN_ARG(added),
                      PROVEN_ARG(rubraview_basket_count(&app->baskets, which)));
        osd_say(app, cstr(line));
        return;
    }
    size_t n = rubraview_basket_count(&app->baskets, which);
    if (n == 0) { osd_say(app, TU8("that basket is empty")); return; }
    size_t from_archives = 0;
    for (size_t i = 0; i < n; ++i) if (rubraview_basket_entry(&app->baskets, which, i).size > 0) from_archives++;
    if (app->basket_moving && from_archives > 0) {   /* RV-320 (D-402): taken out of their archives only when confirmed */
        app->basket_move_ask = true;
        app->basket_move_which = which;
        app->basket_move_entries = from_archives;
        return;
    }
    basket_put_here(app, which, app->basket_moving);
}

/* A basket's files and folders into the folder on screen: those on disk copied or moved by a job (RV-258), an
   archive's entries extracted straight in and, moving, taken out of their archives (RV-320, basketarc.c). */
void basket_put_here(app_state_t *app, int which, bool moving) {
    size_t n = rubraview_basket_count(&app->baskets, which);
    proven_u8str_view_t dir = picker_write_dir(app);
    if (n == 0 || dir.size == 0) return;
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, n, sizeof(proven_u8str_view_t));
    if (!proven_is_ok(res.err)) return;
    proven_u8str_view_t *sources = (proven_u8str_view_t*)(void*)res.value.ptr;
    size_t disk = 0;
    for (size_t i = 0; i < n; ++i)
        if (rubraview_basket_entry(&app->baskets, which, i).size == 0) sources[disk++] = app_keep(app, rubraview_basket_path(&app->baskets, which, i));
    if (disk < n) (void)basketarc_start(app, which, dir, moving);
    /* RV-258 (D-310): through the job; what moved leaves the basket when it ends (by its path, RV-320) */
    if (disk > 0) (void)filejob_start(app, dir, sources, disk, moving, which, false);
}

/* RV-320: the move asked about (Enter moves them out, Esc puts nothing) */
void basket_move_answer(app_state_t *app, bool yes) {
    if (!app->basket_move_ask) return;
    app->basket_move_ask = false;
    if (yes) basket_put_here(app, app->basket_move_which, true);
    else osd_say(app, TU8("nothing moved"));
}
