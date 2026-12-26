/*
 * The list windows: the playlist (its filter, order, saving and editing), recent files, favourites,
 * and the file list of an archive (RV-163, D-197: moved from main.c as it was).
 */
#include "app.h"
#include "rubraview/utf8.h"

/* ---- The playlist window (owner, 2026-09-29) ---- */

/* RV-197: the floating lists stay below our own title bar, pinned or shown on hover (it is drawn over them), so
   their own title and buttons are never under it. */
static double list_view_top(const app_state_t *app) {
    return app->frameless && !app->chrome_hidden ? app->titlebar.height : 0.0;
}

/* Places the floating list; while Edit is open, left of its panel and
   below its curve box, so the list's bar ("Edit to all") is not under them. */
void listwin_place_clear(app_state_t *app, double win_w, double win_h) {
    rubraview_listwin_t *lw = &app->listwin;
    lw->view_top = list_view_top(app);
    double view_w = win_w;
    if (edit_panel_open(app) && !app->edit_window && app->panel.open && app->panel.bounds.x > win_w * 0.3 && app->panel.bounds.x < win_w)
        view_w = app->panel.bounds.x - 4.0;
    rubraview_listwin_place(lw, view_w, win_h);
    if (!edit_panel_open(app) || app->edit_window) return;
    rubraview_pal_rect_t curve = curve_widget_rect(app);
    double below = curve.y + curve.height + 4.0;
    if (curve.width <= 0.0 || lw->y >= below || curve.x >= lw->x + lw->width || curve.x + curve.width <= lw->x) return;
    if (below > win_h * 0.6) return;   /* no room under it: leave the list where it is */
    lw->y = below;
    if (lw->y + lw->height > win_h) lw->height = win_h - lw->y;
}

/* RV-197: a floating list window's maximize button — the whole view below a pinned title bar, or back. */
void listwin_maximize_toggle(app_state_t *app, rubraview_listwin_t *lw) {
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    lw->view_top = list_view_top(app);
    rubraview_listwin_toggle_maximized(lw, (double)w, (double)h);
    if (lw == &app->listwin) listwin_place_clear(app, (double)w, (double)h);
}

void draw_listwin_maximize(app_state_t *app, rubraview_renderer_t *rr, const rubraview_listwin_t *lw) {
    listwin_sign_button(app, rr, rubraview_listwin_maximize_rect(lw), lw->maximized ? RUBRAVIEW_ICON_RESTORE : RUBRAVIEW_ICON_MAXIMIZE, "[]",
                        lw->title_height * 0.4, false);
}

void listwin_toggle(app_state_t *app) {
    app->listwin.open = !app->listwin.open;
    if (!app->listwin.open) return;
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    listwin_place_clear(app, (double)w, (double)h);
    app->listwin_shown_page = -1;   /* the next frame scrolls to the file on screen */
    app->listwin_focus = -1;
    app->list_anchor = SIZE_MAX;
    app->list_span_end = SIZE_MAX;
}

/* A press on the window: true when it took it. */
/* ---- D-111: the list changed from its window ---- */

bool list_showing_outer(const app_state_t *app) {
    return app->book_active && app->book_list != NULL && !app->book_list_pages;
}

bool list_has_book_switch(const app_state_t *app) {
    return app->book_active && app->book_list != NULL;
}

size_t list_item_count(const app_state_t *app) {
    return list_showing_outer(app) ? app->book_list_n : page_count(app);
}

const void *list_item_identity(const app_state_t *app) {
    return list_showing_outer(app) ? (const void *)app->book_list : (const void *)app->source.pages;
}

proven_u8str_view_t list_item_path(const app_state_t *app, size_t index) {
    if (list_showing_outer(app)) return index < app->book_list_n ? app->book_list[index].path : PROVEN_LIT("");
    return index < page_count(app) ? app->source.pages[index].path : PROVEN_LIT("");
}

proven_u8str_view_t list_item_name(const app_state_t *app, size_t index) {
    if (list_showing_outer(app)) {
        if (index >= app->book_list_n) return PROVEN_LIT("");
        return app->book_list[index].name.size > 0 ? app->book_list[index].name : rubraview_path_basename(app->book_list[index].path);
    }
    return index < page_count(app) ? page_display_name(app, index) : PROVEN_LIT("");
}

int32_t list_current_item(const app_state_t *app) {
    if (list_showing_outer(app)) return app->book_row < app->book_list_n ? (int32_t)app->book_row : -1;
    return current_page_index(app);
}

/* A book's pages are not a list of files: only a folder's files, a
   playlist, or the outer mixed playlist while reading one of its books
   can be reordered, taken out of the list or added to. */
bool list_editable(const app_state_t *app) {
    return list_showing_outer(app) || app->source.archive_path.size == 0;   /* RV-276: an emptied list too, so Add, Load and a drop fill it again */
}

static double list_view_toggle_width(rubraview_renderer_t *r, double font, double dpi, bool showing_pages) {
    proven_u8str_view_t label = cstr(showing_pages ? T("Playlist") : T("Book pages"));
    double tw = font * 5.5;
    if (r) (void)rubraview_pal_render_measure_text(r, label, font, &tw);
    return tw + 14.0 * dpi;
}

/* The window's shape for what is open, and a check mark for every page. */
void listwin_sync(app_state_t *app) {
    app->listwin.editable = list_editable(app);
    app->listwin.sort_only = !app->listwin.editable;   /* RV-399 */
    app->listwin.has_view_toggle = list_has_book_switch(app);
    if (app->listwin.has_view_toggle) {
        double dpi = rubraview_pal_window_dpi_scale(app->window);
        if (dpi <= 0.0) dpi = 1.0;
        app->listwin.view_toggle_width = list_view_toggle_width(app->renderer, app->listwin.title_height * 0.40, dpi, app->book_list_pages);
    } else {
        app->listwin.view_toggle_width = 0.0;
    }
    app->listwin.tools = app->files_list.tools = true;   /* 1.25.0 */
    size_t count = list_item_count(app);
    if (app->list_checked_count != count) {
        rubraview_free(app->list_checked);
        app->list_checked = (bool*)rubraview_alloc_zero(count ? count : 1, sizeof(bool));
        app->list_checked_count = app->list_checked ? count : 0;
        app->listwin_focus = -1;
        app->list_anchor = SIZE_MAX;
        app->list_span_end = SIZE_MAX;
    }
}

void list_toggle_book_view(app_state_t *app) {
    if (!list_has_book_switch(app)) return;
    list_filter_files_end(app);
    if (app->rename_active && app->rename_is_listfilter) rename_end(app);
    if (app->ctx_open) ctx_close(app);
    if (app->chooser.open && (app->chooser.kind == CHOOSE_LISTEXT || app->chooser.kind == CHOOSE_LISTSORT || app->chooser.kind == CHOOSE_SHAPE))
        chooser_close(app);
    app->book_list_pages = !app->book_list_pages;
    app->list_row_pressed = false;
    app->list_row_dragging = false;
    app->files_selected = app->files_hover = -1;
    app->files_want = -1;
    files_preview_drop(app);
    listwin_sync(app);
    list_view_changed(app);
    if (app->files_open) files_layout(app);
}

/* ---- 1.25.0 (owner, 2026-10-20: "필터 에디트 박스(버튼 포함), 목록 정렬 ..., 목록 내 특정 확장자 파일만 보기"):
   the rows a list shows are a view of its pages. Without a filter or a hidden extension
   row `i` is page `i`; with one, rows may not be carried (their order is the pages'). ---- */

bool list_ext_is_off(const app_state_t *app, proven_u8str_view_t ext) {
    for (size_t k = 0; k < app->list_ext_off_n; ++k) {
        proven_u8str_view_t off = cstr(app->list_ext_off[k]);
        if (proven_u8str_view_eq_ascii_ci(off, ext)) return true;
    }
    return false;
}

bool list_viewed(const app_state_t *app) {
    return list_editable(app) && (app->list_filter[0] != '\0' || app->list_ext_off_n > 0);
}

static void list_map_build(app_state_t *app) {
    size_t count = list_item_count(app);
    const void *ident = list_item_identity(app);
    if (app->list_map_pages == ident && app->list_map_count == count &&
        app->list_map_gen == app->list_view_gen && (app->list_map || count == 0)) return;
    if (app->list_map_cap < count || !app->list_map) {
        size_t *grown = (size_t*)rubraview_realloc(app->list_map, (count ? count : 1) * sizeof(size_t));
        if (!grown) { app->list_map_n = 0; return; }
        app->list_map = grown;
        app->list_map_cap = count ? count : 1;
    }
    proven_u8str_view_t part = cstr(app->list_filter);
    size_t n = 0;
    for (size_t i = 0; i < count; ++i) {
        proven_u8str_view_t name = list_item_name(app, i);
        if (app->list_ext_off_n > 0) {
            proven_u8str_view_t e = rubraview_path_ext(list_item_path(app, i));
            if (list_ext_is_off(app, e.size > 0 ? e : PROVEN_LIT("."))) continue;
        }
        if (part.size > 0 && !name_holds(name, part)) continue;
        app->list_map[n++] = i;
    }
    app->list_map_n = n;
    app->list_map_pages = ident;
    app->list_map_count = count;
    app->list_map_gen = app->list_view_gen;
}

/* How many rows; the page at a row (SIZE_MAX past them); the row of a page (SIZE_MAX: not shown). */
size_t list_rows(app_state_t *app) {
    if (!list_viewed(app)) return list_item_count(app);
    list_map_build(app);
    return app->list_map_n;
}

size_t list_page(app_state_t *app, size_t row) {
    if (!list_viewed(app)) return row < list_item_count(app) ? row : SIZE_MAX;
    list_map_build(app);
    return row < app->list_map_n ? app->list_map[row] : SIZE_MAX;
}

size_t list_row_of(app_state_t *app, size_t page) {
    if (!list_viewed(app)) return page < list_item_count(app) ? page : SIZE_MAX;
    list_map_build(app);
    for (size_t r = 0; r < app->list_map_n; ++r) if (app->list_map[r] == page) return r;
    return SIZE_MAX;
}

void list_view_changed(app_state_t *app) {
    app->list_view_gen++;
    app->listwin.first = 0;
    app->files_list.first = 0;
    app->files_dirty = true;
    app->listwin_shown_page = -1;   /* the file on screen brought into view again */
    app->files_followed = -1;
    app->listwin_focus = -1;
    app->list_anchor = SIZE_MAX;
    app->list_span_end = SIZE_MAX;
}

void list_filter_set(app_state_t *app, proven_u8str_view_t text) {
    size_t keep = text.size < sizeof(app->list_filter) ? text.size : sizeof(app->list_filter) - 1;
    while (keep > 0 && keep < text.size && ((unsigned char)text.ptr[keep] & 0xC0u) == 0x80u) --keep;   /* whole characters */
    if (keep == proven_cstr_len(app->list_filter) && proven_sys_mem_cmp(app->list_filter, text.ptr, keep) == 0) return;
    proven_sys_mem_copy(app->list_filter, text.ptr, keep);
    app->list_filter[keep] = '\0';
    list_view_changed(app);
}

/* The filter typed: in the viewer's window in its box (the rows follow each letter); in the
   file window in the tools row itself, with that window's keys. */
static void list_filter_begin(app_state_t *app, bool in_files) {
    if (in_files) {
        app->list_filter_in_files = true;
        rubraview_pal_window_text_input(app->files_window, true);
        app->files_dirty = true;
        return;
    }
    if (app->rename_active) rename_end(app);
    rename_field_begin(app);
    rubraview_textedit_set(&app->rename_ec.te, cstr(app->list_filter));
    rubraview_textedit_select_all(&app->rename_ec.te);
    app->rename_active = true;
    app->rename_is_listfilter = true;
    app->rename_composing_length = 0;
    rubraview_pal_window_text_input(app->window, true);
}

void list_filter_follow(app_state_t *app) {
    if (!app->rename_active || !app->rename_is_listfilter) return;
    list_filter_set(app, rubraview_textedit_text(&app->rename_ec.te));
}

void list_filter_files_end(app_state_t *app) {
    if (!app->list_filter_in_files) return;
    app->list_filter_in_files = false;
    if (app->files_window) rubraview_pal_window_text_input(app->files_window, false);
    app->files_dirty = true;
}

size_t list_checked_total(const app_state_t *app) {
    size_t n = 0;
    for (size_t i = 0; i < app->list_checked_count; ++i) n += app->list_checked[i] ? 1 : 0;
    return n;
}

/* The pages become `n` files: `order[i]` is the page now at `i`, or
   SIZE_MAX for the next of the `added` files. The page being read stays
   on screen — the one after it when it left the list — and a film or a
   song goes on from where it was. */
void list_apply(app_state_t *app, const size_t *order, size_t n, const rubraview_fs_entry_t *added, const char *said) {
    bool outer = list_showing_outer(app);
    size_t have = list_item_count(app);
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, n ? n : 1, sizeof(rubraview_fs_entry_t));
    bool *checked = (bool*)rubraview_alloc_zero(n ? n : 1, sizeof(bool));
    if (n == 0 || !proven_is_ok(res.err) || !checked) { rubraview_free(checked); return; }
    rubraview_fs_entry_t *entries = (rubraview_fs_entry_t*)(void*)res.value.ptr;

    int32_t at = list_current_item(app);
    proven_u8str_view_t start = PROVEN_LIT("");
    bool reading_stays = false;
    size_t next_added = 0, after = SIZE_MAX;
    for (size_t i = 0; i < n; ++i) {
        if (order[i] == SIZE_MAX) {
            entries[i] = added[next_added++];
            continue;
        }
        size_t old = order[i];
        entries[i] = outer ? app->book_list[old]
                           : (rubraview_fs_entry_t){ .name = app->source.pages[old].name, .path = app->source.pages[old].path };
        checked[i] = old < app->list_checked_count && app->list_checked[old];
        if (at >= 0 && old == (size_t)at) { start = entries[i].path; reading_stays = true; }
        if (at >= 0 && old > (size_t)at && after == SIZE_MAX) after = i;
    }
    if (outer) {
        size_t first = app->listwin.first;
        bool stayed = false;
        size_t to = rubraview_list_track_index(order, n, app->book_row, &stayed);
        if (stayed) {
            app->book_list = entries;
            app->book_list_n = n;
            app->book_row = to;
            rubraview_free(app->list_checked);
            app->list_checked = checked;
            app->list_checked_count = n;
            app->listwin.first = first;
            rubraview_listwin_scroll(&app->listwin, 0, list_rows(app));
            app->listwin_shown_page = (int32_t)to;
            app->files_selected = -1;
            app->files_want = -1;
            files_preview_drop(app);
            list_view_changed(app);
            osd_say(app, cstr(said));
        } else {
            book_restore_entries(app, entries, n, to < n ? to : 0, said);
            if (list_item_count(app) == n) {
                rubraview_free(app->list_checked);
                app->list_checked = checked;
                app->list_checked_count = n;
            } else {
                rubraview_free(checked);
            }
            app->listwin.first = first;
            rubraview_listwin_scroll(&app->listwin, 0, list_rows(app));
            app->listwin_shown_page = list_current_item(app);
            app->files_selected = -1;
            app->files_want = -1;
            files_preview_drop(app);
            app->files_dirty = true;
        }
        return;
    }
    if (!reading_stays) start = entries[at < 0 ? 0 : after != SIZE_MAX ? after : n - 1].path;   /* an empty list: its first */

    bool playing = reading_stays && app->media != NULL && app->media_page == at && at >= 0 && (size_t)at < have;
    double position = playing ? play_position(app) : 0.0;
    bool paused = app->media_paused;
    size_t first = app->listwin.first;

    open_set_ordered(app, entries, n, cstr(said), true, start);
    if (page_count(app) == n) {
        rubraview_free(app->list_checked);
        app->list_checked = checked;
        app->list_checked_count = n;
    } else {
        rubraview_free(checked);
    }
    app->listwin.first = first;                              /* the rows stay where they were */
    rubraview_listwin_scroll(&app->listwin, 0, page_count(app));
    app->listwin_shown_page = current_page_index(app);
    app->listwin_focus = -1;
    app->list_anchor = SIZE_MAX;
    app->list_span_end = SIZE_MAX;
    if (playing && app->media && position > 1.0) {
        play_seek(app, position);
        if (paused && !app->media_paused) media_toggle_pause(app);
    }
}

/* RV-276: every row out of the list: nothing open, as at the start; the files stay on the disk. */
/* Nothing open: no pages, no list, the folder it was kept for the open-file screen. */
void pages_empty(app_state_t *app) {
    media_close(app);
    text_close(app);   /* a text page on screen is one of the rows */
    history_remember(app);
    unload_all_pages(app);
    book_forget(app);
    source_close(app);
    app->source = (rubraview_page_source_t){ .kind = RUBRAVIEW_PAGE_SOURCE_FOLDER };
    app->layout.count = 0;
    app->spread_index = 0;
    rubraview_free(app->list_checked);
    app->list_checked = NULL;
    app->list_checked_count = 0;
    app->listwin.first = 0;
    app->listwin_shown_page = -1;
    app->listwin_focus = -1;
    app->list_anchor = SIZE_MAX;
    app->list_span_end = SIZE_MAX;
    app->files_selected = app->files_hover = app->files_want = -1;
    files_preview_drop(app);
    listwin_sync(app);
    list_view_changed(app);
    update_window_title(app);
    app->needs_relayout = true;
}

void list_empty(app_state_t *app) {
    size_t had = list_item_count(app);
    pages_empty(app);
    char line[96];
    rubraview_fmt(line, sizeof(line), T("the list emptied ({} out of it); the files are where they were"), PROVEN_ARG(had));
    osd_say(app, cstr(line));
}

/* The rows marked in `gone` leave the list; the files stay on the disk. */
void list_remove(app_state_t *app, const bool *gone) {
    size_t count = list_item_count(app), n = 0;
    size_t *order = (size_t*)rubraview_malloc_product((count ? count : 1), sizeof(size_t), 1);
    if (!order) return;
    for (size_t i = 0; i < count; ++i) if (!gone[i]) order[n++] = i;
    if (n == count) {
        osd_say(app, TU8("check the rows to take out of the list first"));
    } else if (n == 0) {
        list_empty(app);   /* RV-276 (owner, 2026-11-13: "모든 파일 다 목록에서 없애고 비우는 것도 허용") */
    } else {
        char line[128];
        rubraview_fmt(line, sizeof(line), T("{} out of the list ({} in it); the files are where they were"), PROVEN_ARG((size_t)(count - n)), PROVEN_ARG((size_t)n));
        list_apply(app, order, n, NULL, line);
    }
    rubraview_free(order);
}

/* The rows marked in `moving` go, together, before what is row `to`. */
static void list_move(app_state_t *app, const bool *moving, size_t to) {
    size_t count = list_item_count(app);
    size_t *order = (size_t*)rubraview_malloc_product((count ? count : 1), sizeof(size_t), 1);
    if (!order) return;
    if (rubraview_list_move(order, count, moving, to)) list_apply(app, order, count, NULL, T("the list's order changed"));
    rubraview_free(order);
}

/* Files from outside go into the list before what is row `to`: those
   the viewer opens, that are not in it already. */
void list_insert_paths(app_state_t *app, const proven_u8str_view_t *paths, size_t count, size_t to) {
    /* RV-276: a folder brings what is under it; RV-392 (R438): walked on a thread, then list_insert_entries */
    list_walk_then(app, paths, count, &(list_then_t){ .what = LIST_THEN_INSERT, .to = to });
}

/* The files walked (their facts known: the disk is not asked again), into the list before row `to`. */
void list_insert_entries(app_state_t *app, const rubraview_fs_entry_t *got, size_t count, size_t to) {
    size_t have = list_item_count(app);
    if (to > have) to = have;
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, count ? count : 1, sizeof(rubraview_fs_entry_t));
    size_t *order = (size_t*)rubraview_malloc_product((have + count + 1), sizeof(size_t), 1);
    rubraview_pathset_t listed = { 0 };
    if (!proven_is_ok(res.err) || !order || !rubraview_pathset_init(&listed, have + count)) { rubraview_free(order); return; }
    for (size_t k = 0; k < have; ++k) (void)rubraview_pathset_put(&listed, list_item_path(app, k), k);
    rubraview_fs_entry_t *added = (rubraview_fs_entry_t*)(void*)res.value.ptr;
    size_t n = 0, skipped = 0;
    for (size_t i = 0; i < count; ++i) {
        rubraview_fs_entry_t entry = got[i];
        if (is_station_path(entry.path)) { skipped++; continue; }
        if (entry.is_directory || !path_is_list_row_kind(entry.path)) {
            skipped++;
            continue;
        }
        if (rubraview_pathset_find(&listed, entry.path) != SIZE_MAX) { skipped++; continue; }
        entry.path = app_keep(app, entry.path);
        entry.name = rubraview_path_basename(entry.path);
        (void)rubraview_pathset_put(&listed, entry.path, have + n);
        added[n++] = entry;
    }
    rubraview_pathset_free(&listed);
    if (n == 0) {
        osd_say(app, TU8("nothing added: those are in the list already, or not files the viewer opens"));
        rubraview_free(order);
        return;
    }
    size_t m = 0;
    for (size_t i = 0; i < to; ++i) order[m++] = i;
    for (size_t i = 0; i < n; ++i) order[m++] = SIZE_MAX;
    for (size_t i = to; i < have; ++i) order[m++] = i;
    char line[128];
    if (skipped > 0) rubraview_fmt(line, sizeof(line), T("{} added at row {} ({} left out)"), PROVEN_ARG((size_t)n), PROVEN_ARG((size_t)(to + 1)), PROVEN_ARG((size_t)skipped));
    else rubraview_fmt(line, sizeof(line), T("{} added at row {}"), PROVEN_ARG((size_t)n), PROVEN_ARG((size_t)(to + 1)));
    list_apply(app, order, m, added, line);
    rubraview_free(order);
}

/* Settings > Files: a saved list names its files from its own folder, or whole. */
bool list_saves_whole_paths(const app_state_t *app) {
    return lround(rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("list_paths"))) == 1;
}

static const rubraview_file_filter_t LIST_FILTERS[] = {
    { "Playlist (*.m3u8)", "*.m3u8" }, { "Rubraview list (*.rvlist)", "*.rvlist" },
};

/* RV-280 (owner, 2026-11-14: "재생목록 저장할 때 기본적으로 현재 선택된 파일과 같은 경로에서 시작"): the folder of the
   row picked in the list, else of the file on screen (in a book of the list, the book's); a page inside an archive,
   the archive's folder. Empty when there is none (a station, nothing there): Windows' own then. */
static const char *list_save_dir(app_state_t *app, char *buf, size_t cap) {
    buf[0] = '\0';
    proven_u8str_view_t path = PROVEN_LIT("");
    if (list_showing_outer(app)) {
        int32_t at = app->files_selected >= 0 ? app->files_selected : list_current_item(app);
        if (at >= 0 && (size_t)at < app->book_list_n) path = app->book_list[at].path;
    } else if (app->book_active && app->book_list) {
        if (app->book_row < app->book_list_n) path = app->book_list[app->book_row].path;
    } else {
        int32_t at = app->files_selected >= 0 ? app->files_selected : current_page_index(app);
        if (at >= 0 && (size_t)at < page_count(app)) path = app->source.pages[at].path;
    }
    if (path.size == 0 || is_station_path(path)) return buf;
    proven_u8str_view_t d = rubraview_path_dirname(rubraview_pal_fs_absolute(app->arena, path));
    for (int up = 0; up < 32 && d.size > 0; ++up) {   /* past an archive's inner folders to one on disk */
        rubraview_fs_entry_t e = {0};
        if (rubraview_pal_fs_stat(app->arena, d, &e) && e.is_directory) {
            if (d.size < cap) { proven_sys_mem_copy(buf, d.ptr, d.size); buf[d.size] = '\0'; }
            return buf;
        }
        proven_u8str_view_t parent = rubraview_path_dirname(d);
        if (parent.size >= d.size) break;
        d = parent;
    }
    return buf;
}

static void list_save_to(app_state_t *app, proven_u8str_view_t target) {
    /* RV-276: in a book of the list, the list it came from (its rows, the book's own path among them) */
    bool outer = app->book_active && app->book_list;
    size_t count = outer ? app->book_list_n : page_count(app);
    if (count == 0) return;
    rubraview_fs_entry_t *rows = NULL;
    {
        proven_result_mem_mut_t rr = rubraview_arena_alloc_array(app->arena, count, sizeof(rubraview_fs_entry_t));
        if (!proven_is_ok(rr.err)) return;
        rows = (rubraview_fs_entry_t*)(void*)rr.value.ptr;
        for (size_t i = 0; i < count; ++i)
            rows[i] = outer ? app->book_list[i] : (rubraview_fs_entry_t){ .name = app->source.pages[i].name, .path = app->source.pages[i].path };
    }
    if (!path_is_playlist(target)) target = rubraview_path_with_ext(app->arena, target, ".m3u8");
    target = rubraview_pal_fs_absolute(app->arena, target);
    proven_u8str_view_t dir = rubraview_path_dirname(target);

    rubraview_playlist_t list = {0};
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, count, sizeof(rubraview_playlist_entry_t));
    if (!proven_is_ok(res.err)) return;
    list.entries = (rubraview_playlist_entry_t*)(void*)res.value.ptr;
    bool whole = list_saves_whole_paths(app);
    for (size_t i = 0; i < count; ++i) {
        if (is_station_path(rows[i].path)) {   /* RV-157: the address as it is, with its title */
            list.entries[i] = (rubraview_playlist_entry_t){ .path = rows[i].path, .duration_seconds = -1.0,
                                                            .title = rows[i].name };
            continue;
        }
        proven_u8str_view_t path = rubraview_pal_fs_absolute(app->arena, rows[i].path);
        list.entries[i] = (rubraview_playlist_entry_t){ .path = whole ? path : rubraview_path_relative(app->arena, dir, path),
                                                        .duration_seconds = -1.0 };
    }
    list.count = count;
    proven_u8str_view_t text = rubraview_path_has_ext(rubraview_path_basename(target), ".rvlist")
                 ? rubraview_playlist_serialize_rvlist(app->arena, &list)
                 : rubraview_playlist_serialize_m3u8(app->arena, &list);
    if (text.size == 0 || !rubraview_pal_fs_write_file_atomic(target, text)) {
        osd_say(app, TU8("could not write the list"));
        return;
    }
    char line[160];
    proven_u8str_view_t name = rubraview_path_basename(target);
    size_t name_keep = rubraview_utf8_floor(name, 80);
    rubraview_fmt(line, sizeof(line), T("{} files in {}, {} paths"), PROVEN_ARG((size_t)count), PROVEN_ARG(rubraview_bytes_view(name.ptr, (int)name_keep)),
             PROVEN_ARG(whole ? T("whole") : T("relative")));
    osd_say(app, cstr(line));
}

/* RV-314: where to save it, chosen in Rubraview's own window; written when it answers */
static void list_save_chosen(app_state_t *app, void *ctx, bool accepted, const proven_u8str_view_t *paths, size_t count, uint32_t filter) {
    (void)ctx; (void)filter;
    if (accepted && count > 0) list_save_to(app, paths[0]);
}

static void list_save(app_state_t *app) {
    bool outer = app->book_active && app->book_list;
    if ((outer ? app->book_list_n : page_count(app)) == 0) return;
    char start_dir[1024];
    choose_opts_t o = { .mode = RUBRAVIEW_CHOOSE_SAVE, .title = T("Save the list"),
                        .start_dir = proven_u8str_view_from_cstr(list_save_dir(app, start_dir, sizeof start_dir)),
                        .name = PROVEN_LIT("list"), .filters = LIST_FILTERS, .filter_count = 2 };
    (void)choose_ask(app, &o, list_save_chosen, NULL);
}

static void list_load_chosen(app_state_t *app, void *ctx, bool accepted, const proven_u8str_view_t *paths, size_t count, uint32_t filter) {
    (void)ctx; (void)filter;
    if (accepted && count > 0) open_playlist(app, paths[0]);
}

static void list_load(app_state_t *app) {
    static const rubraview_file_filter_t FILTERS[] = { { "Lists (*.m3u8;*.m3u;*.pls;*.asx;*.rvlist)", LIST_FILTER } };
    proven_u8str_view_t here = current_file_path(app);
    choose_opts_t o = { .mode = RUBRAVIEW_CHOOSE_FILE, .title = T("Open a list"), .filters = FILTERS, .filter_count = 1,   /* RV-314 */
                        .start_dir = here.size ? rubraview_path_dirname(here) : PROVEN_LIT("") };
    (void)choose_ask(app, &o, list_load_chosen, NULL);
}

/* RV-117: Add — files picked in the open dialog go to the end of the list. */
/* 1.22.0 (owner, 2026-10-19: "재생목록의 위에 추가 버튼에 대해, 현재 열린 파일의 위치에서 자체 파일 탐색기로"):
   the picker, at the folder of the file on screen, picking; its Add to the list joins them to the list. */
static void list_add_picked(app_state_t *app, rubraview_window_t *owner) {
    (void)owner;
    proven_u8str_view_t here = current_file_path(app);
    proven_u8str_view_t dir = here.size > 0 ? rubraview_path_dirname(here) : app->source_dir;
    if (app->source.archive_path.size > 0) dir = rubraview_path_dirname(app->source.archive_path);
    if (dir.size > 0) app->picker_dir = app_keep(app, dir);
    if (app->picker_open) app->picker_open = false;
    app->picker_open_adding = true;   /* RV-392: a tap picks once it is listed (picker_after_apply) */
    picker_open(app);
}

/* RV-117: a file of the list to the recycle bin — warned and asked first. RV-256 (D-308): asked on a card of the
   main window's own, not in a question of Windows' that stopped the program until it was answered; No is still the
   default (Enter, Esc, N), Y or its button recycles it. */
void list_delete_row(app_state_t *app, size_t row, rubraview_window_t *owner) {
    size_t count = list_item_count(app);
    if (row >= count || !list_editable(app)) return;
    proven_u8str_view_t from = list_item_path(app, row);
    if (from.size == 0 || from.size >= sizeof(app->list_del_path)) return;
    proven_sys_mem_copy(app->list_del_path, from.ptr, from.size);   /* the list it points into is made again below */
    app->list_del_path[from.size] = '\0';
    app->list_del_row = row;
    app->list_del_ask = true;
    app->list_del_in_files = app->files_open && owner && owner == app->files_window;   /* RV-403: the card where it was asked (it came up under the files window) */
    if (app->list_del_in_files) { app->files_dirty = true; return; }
    HWND main = (HWND)rubraview_pal_window_native_handle(app->window);
    if (main) { if (IsIconic(main)) ShowWindow(main, SW_RESTORE); SetForegroundWindow(main); }
}

void list_delete_answer(app_state_t *app, bool yes) {
    if (!app->list_del_ask) return;
    app->list_del_ask = false;
    app->files_dirty = true;
    if (!yes) { osd_say(app, TU8("not deleted")); return; }
    size_t row = app->list_del_row;
    char path[1024];
    size_t plen = proven_cstr_len(app->list_del_path);
    proven_sys_mem_copy(path, app->list_del_path, plen + 1);
    size_t count = list_item_count(app);
    if (row >= count || !rubraview_path_same(list_item_path(app, row), (proven_u8str_view_t){ .ptr = (const proven_byte_t *)path, .size = plen })) {
        osd_say(app, TU8("not deleted: the list changed meanwhile"));
        return;
    }
    proven_u8str_view_t from = { .ptr = (const proven_byte_t *)path, .size = plen };
    proven_u8str_view_t name = rubraview_path_basename(from);
    bool outer = list_showing_outer(app);
    bool deleting_open_book = outer && row == app->book_row;
    rubraview_fs_entry_t *saved_entries = deleting_open_book ? app->book_list : NULL;
    size_t saved_n = deleting_open_book ? app->book_list_n : 0;
    if (deleting_open_book) {
        media_close(app);
        text_close(app);
        unload_all_pages(app);
        source_close(app);
    } else if (!outer && app->media && app->media_page == (int32_t)row) {
        media_close(app);   /* a film playing holds its file */
    }
    proven_u8str_view_t gone = { .ptr = (const proven_byte_t *)path, .size = from.size };
    if (!rubraview_pal_fs_recycle(gone)) {
        if (deleting_open_book) book_restore_entries(app, saved_entries, saved_n, row, "");
        osd_say(app, TU8("could not move it to the recycle bin (is it open in another program?)"));
        return;
    }
    bool for_good = rubraview_pal_fs_recycle_was_delete();
    sidecar_removed(app, gone, false, 0);   /* RV-333: no undo of its own here, as the file has none */
    if (count <= 1) {
        if (outer) list_empty(app);
        else pages_follow(app, &gone, 1, NULL, 0, SIZE_MAX, false);
    } else {
        bool *one = (bool*)rubraview_alloc_zero(count, sizeof(bool));
        if (one) {
            one[row < count ? row : count - 1] = true;
            list_remove(app, one);
            rubraview_free(one);
        }
    }
    char line[700];
    int m = rubraview_fmt(line, sizeof(line), for_good ? T("deleted for good (no Recycle Bin there): {}") : T("moved to the recycle bin: {}"),
                          PROVEN_ARG(rubraview_bytes_view(name.ptr, (int)(name.size < 600 ? name.size : 600))));   /* RV-329 */
    if (m > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)m < sizeof(line) ? (size_t)m : sizeof(line) - 1 });
}

static void list_range_select(app_state_t *app, size_t target_row, bool additive) {
    size_t rows = list_rows(app);
    const size_t *map = list_viewed(app) ? app->list_map : NULL;
    rubraview_list_range_select(app->list_checked, app->list_checked_count, map, rows,
                                &app->list_anchor, &app->list_span_end, target_row, additive);
}

static void list_toggle_all_visible(app_state_t *app) {
    size_t rows = list_rows(app), on = 0;
    for (size_t r = 0; r < rows; ++r) { size_t p = list_page(app, r); on += p < app->list_checked_count && app->list_checked[p]; }
    bool all = rows > 0 && on == rows;
    for (size_t r = 0; r < rows; ++r) { size_t p = list_page(app, r); if (p < app->list_checked_count) app->list_checked[p] = !all; }
    app->list_span_end = SIZE_MAX;
}

/* A press on either list (RV-117: the floating one, or the file window's,
   `in_files`, which its own frame moves, sizes and closes): true when it took it. */
bool list_press(app_state_t *app, rubraview_listwin_t *lw, double x, double y, bool right, bool in_files, uint32_t modifiers) {
    size_t row = 0, count = list_item_count(app);
    listwin_sync(app);
    lw->editable = list_editable(app);
    lw->sort_only = !lw->editable;
    lw->tools = true;
    if (in_files) files_bar_layout(app);
    if (!right && scrollbar_press(app, in_files ? RVSB_FILES : RVSB_LIST, x, y)) {   /* RV-170: its scroll bar moves it */
        if (in_files) app->files_dirty = true;
        return true;
    }
    rubraview_listwin_part_t part = list_hit(app, lw, x, y, list_rows(app), &row);
    if (part == RUBRAVIEW_LISTWIN_NONE) return false;
    note_activity(app);
    if (!right && part == RUBRAVIEW_LISTWIN_VIEW) {
        list_toggle_book_view(app);
        return true;
    }
    size_t index = list_page(app, row);   /* 1.25.0: the page of that row */
    bool viewed = list_viewed(app);       /* rows of a filtered list keep their pages' order */
    if (!right && part == RUBRAVIEW_LISTWIN_SHAPE) {   /* RV-192 */
        rubraview_rect_t t = list_part_rect(app, lw, part);
        shape_begin(app, SHAPE_FOR_LIST, in_files ? CHOOSE_IN_FILES : CHOOSE_IN_MAIN, t.x, t.y + t.height, t.y);
        if (in_files) app->files_dirty = true;
        return true;
    }
    if (!right && part >= RUBRAVIEW_LISTWIN_EXT && part <= RUBRAVIEW_LISTWIN_ORDER) {
        rubraview_rect_t t = list_part_rect(app, lw, part);
        int where = in_files ? CHOOSE_IN_FILES : CHOOSE_IN_MAIN;
        if (part == RUBRAVIEW_LISTWIN_EXT) chooser_open_listext(app, where, t.x, t.y + t.height, t.y);
        else if (part == RUBRAVIEW_LISTWIN_SORT) chooser_open_listsort(app, where, t.x, t.y + t.height, t.y, false);
        else if (part == RUBRAVIEW_LISTWIN_ORDER) { bool desc = false; int key = list_sort_state(app, false, &desc); list_sort(app, key, !desc); }
        else if (rubraview_rect_contains((rubraview_rect_t){ t.x + t.width - t.height, t.y, t.height, t.height }, x, y) && app->list_filter[0])
            list_filter_set(app, PROVEN_LIT(""));   /* its X */
        else list_filter_begin(app, in_files);
        if (in_files) app->files_dirty = true;
        return true;
    }
    if (right) {   /* RV-117: a file's own list — its path, Explorer, out of the list, the recycle bin */
        if ((part == RUBRAVIEW_LISTWIN_ROW || (part >= RUBRAVIEW_LISTWIN_ROW_CHECK && part <= RUBRAVIEW_LISTWIN_ROW_DOWN)) && index < count && list_editable(app)) {
            list_row_menu(app, index, x, y, in_files);
        }
        return true;
    }
    bool *one = NULL;
    bool ctrl = (modifiers & RUBRAVIEW_MOD_CTRL) != 0, shift = (modifiers & RUBRAVIEW_MOD_SHIFT) != 0;
    switch (part) {
        case RUBRAVIEW_LISTWIN_CLOSE: lw->open = false; break;
        case RUBRAVIEW_LISTWIN_TITLE: if (!in_files) rubraview_listwin_drag_begin(lw, x, y); break;
        case RUBRAVIEW_LISTWIN_RESIZE: rubraview_listwin_resize_begin(lw, x, y); break;
        case RUBRAVIEW_LISTWIN_MAXIMIZE: if (!in_files) listwin_maximize_toggle(app, lw); break;
        case RUBRAVIEW_LISTWIN_ROW:
            if (index >= count) break;
            if (lw->editable && app->list_checked && (shift || ctrl)) {
                if (shift) {
                    list_range_select(app, row, ctrl);
                } else {
                    if (index < app->list_checked_count) app->list_checked[index] = !app->list_checked[index];
                    app->list_anchor = row;
                    app->list_span_end = SIZE_MAX;
                }
                if (in_files) { app->files_selected = (int32_t)index; app->files_want_now = true; }
                else app->listwin_focus = (int32_t)index;
                break;
            }
            app->list_anchor = row;
            app->list_span_end = SIZE_MAX;
            if (!in_files) app->listwin_focus = (int32_t)index;
            /* Known when it is let go: not moved, it goes to that file; carried, the row moves. */
            app->list_held_in_files = in_files;
            app->list_row_pressed = true;
            app->list_row_dragging = false;
            app->list_press_row = index;
            app->list_press_y = y;
            break;
        case RUBRAVIEW_LISTWIN_ROW_CHECK:
            if (index >= count) break;
            if (shift && lw->editable && app->list_checked) {
                list_range_select(app, row, ctrl);
            } else {
                if (index < app->list_checked_count) app->list_checked[index] = !app->list_checked[index];
                app->list_anchor = row;
                app->list_span_end = SIZE_MAX;
            }
            if (in_files) { app->files_selected = (int32_t)index; app->files_want_now = true; }
            else app->listwin_focus = (int32_t)index;
            break;
        case RUBRAVIEW_LISTWIN_ROW_REMOVE:
        case RUBRAVIEW_LISTWIN_ROW_UP:
        case RUBRAVIEW_LISTWIN_ROW_DOWN:
            one = (bool*)rubraview_alloc_zero(count ? count : 1, sizeof(bool));
            if (!one || index >= count) break;
            one[index] = true;
            if (part == RUBRAVIEW_LISTWIN_ROW_REMOVE) list_remove(app, one);
            else if (viewed) osd_say(app, TU8("a filtered list keeps its order: clear the filter to move rows"));
            else if (part == RUBRAVIEW_LISTWIN_ROW_UP) { if (index > 0) list_move(app, one, index - 1); }
            else if (index + 1 < count) list_move(app, one, index + 2);
            break;
        case RUBRAVIEW_LISTWIN_DEL:
            if (app->list_checked && app->list_checked_count == count) list_remove(app, app->list_checked);
            break;
        case RUBRAVIEW_LISTWIN_ALL:   /* every row checked, or, when they all are, none (owner, 2026-10-14); 1.25.0: the rows shown */
            list_toggle_all_visible(app);
            break;
        case RUBRAVIEW_LISTWIN_ADD: list_add_picked(app, in_files ? app->files_window : app->window); break;
        case RUBRAVIEW_LISTWIN_URL: address_begin(app); break;   /* RV-158 */
        case RUBRAVIEW_LISTWIN_SAVE: list_save(app); break;
        case RUBRAVIEW_LISTWIN_LOAD: list_load(app); break;
        case RUBRAVIEW_LISTWIN_APPLY: apply_all_begin(app); break;
        case RUBRAVIEW_LISTWIN_PATHS: {
            bool whole = !list_saves_whole_paths(app);
            rubraview_settings_set(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("list_paths"), whole ? 1.0 : 0.0);
            osd_say(app, whole ? TU8("a saved list will name its files by their whole paths")
                               : TU8("a saved list will name its files from its own folder"));
            break;
        }
        default: break;
    }
    rubraview_free(one);
    if (in_files) app->files_dirty = true;
    return true;
}

bool listwin_press(app_state_t *app, double x, double y, bool right, uint32_t modifiers) {
    return list_press(app, &app->listwin, x, y, right, false, modifiers);
}

static long listwin_nav_step(const rubraview_listwin_t *lw, rubraview_key_combo_t combo, size_t count) {
    if (count == 0 || (combo.modifiers & (RUBRAVIEW_MOD_CTRL | RUBRAVIEW_MOD_ALT))) return 0;
    long rows_vis = (long)rubraview_listwin_rows_visible(lw);
    if (key_is(combo, "Up")) return -1;
    if (key_is(combo, "Down")) return +1;
    if (key_is(combo, "PageUp")) return -(rows_vis > 1 ? rows_vis - 1 : 1);
    if (key_is(combo, "PageDown")) return rows_vis > 1 ? rows_vis - 1 : 1;
    if (key_is(combo, "Home")) return -(long)count;
    if (key_is(combo, "End")) return (long)count;
    return 0;
}

bool listwin_key(app_state_t *app, rubraview_key_combo_t combo) {
    if (!app->listwin.open || app->picker_open || app->rename_active) return false;
    listwin_sync(app);
    size_t count = list_rows(app);
    if ((combo.modifiers & RUBRAVIEW_MOD_CTRL) && !(combo.modifiers & (RUBRAVIEW_MOD_SHIFT | RUBRAVIEW_MOD_ALT)) &&
        key_is(combo, "A") && list_editable(app) && app->list_checked) {
        list_toggle_all_visible(app);
        return true;
    }
    if (combo.modifiers == 0 && key_is(combo, "Enter") && app->listwin_focus >= 0 && (size_t)app->listwin_focus < list_item_count(app)) {
        size_t row = (size_t)app->listwin_focus;
        if (list_showing_outer(app)) {
            if (row != app->book_row) book_jump(app, row);
        } else if ((int32_t)row != current_page_index(app)) {
            go_to_spread(app, spread_for_chosen_page(app, (int32_t)row));
            update_precache(app);
        }
        return true;
    }
    long step = listwin_nav_step(&app->listwin, combo, count);
    if (step == 0) return false;
    int32_t cur = list_current_item(app);
    size_t from = app->listwin_focus >= 0 ? list_row_of(app, (size_t)app->listwin_focus) : SIZE_MAX;
    size_t here = cur >= 0 ? list_row_of(app, (size_t)cur) : SIZE_MAX;
    size_t to = rubraview_filewin_step(from, here, step, count);
    size_t page = to != SIZE_MAX ? list_page(app, to) : SIZE_MAX;
    if (to == SIZE_MAX || page == SIZE_MAX) return false;
    size_t start_row = from < count ? from : (here < count ? here : 0);
    app->listwin_focus = (int32_t)page;
    rubraview_listwin_reveal(&app->listwin, to, count);
    if ((combo.modifiers & RUBRAVIEW_MOD_SHIFT) && list_editable(app) && app->list_checked) {
        if (app->list_anchor >= count) app->list_anchor = start_row;
        list_range_select(app, to, false);
    } else {
        app->list_anchor = to;
        app->list_span_end = SIZE_MAX;
    }
    return true;
}

/* The pointer moved with something of a list held (`in_files`: over the file window). */
void list_motion(app_state_t *app, double x, double y, bool in_files) {
    if (!in_files) {
        int32_t w = 0, h = 0;
        rubraview_pal_window_get_size(app->window, &w, &h);
        if (app->listwin.dragging) rubraview_listwin_drag_to(&app->listwin, x, y, (double)w, (double)h);
        if (app->listwin.resizing) {
            rubraview_listwin_resize_to(&app->listwin, x, y, (double)w, (double)h);
            rubraview_listwin_scroll(&app->listwin, 0, list_rows(app));
        }
    }
    if (app->list_row_pressed && app->list_held_in_files == in_files && list_editable(app)) {
        rubraview_listwin_t *lw = in_files ? &app->files_list : &app->listwin;
        rubraview_window_t *win = in_files ? app->files_window : app->window;
        if (!app->list_row_dragging && !list_viewed(app) && fabs(y - app->list_press_y) > 4.0 * rubraview_pal_window_dpi_scale(win)) {
            app->list_row_dragging = true;
        }
        if (app->list_row_dragging) app->list_drop_at = rubraview_listwin_insert_index(lw, y, list_item_count(app));
        if (in_files) app->files_dirty = true;
    }
}

void listwin_motion(app_state_t *app, double x, double y) {
    list_motion(app, x, y, false);
}

/* The button let go: true when the list window had hold of something. */
bool listwin_release(app_state_t *app) {
    bool held = app->listwin.dragging || app->listwin.resizing || app->list_row_pressed;
    app->listwin.dragging = false;
    app->listwin.resizing = false;
    if (!app->list_row_pressed) return held;
    app->list_row_pressed = false;
    size_t count = list_item_count(app), row = app->list_press_row;
    if (row >= count) return held;
    if (!app->list_row_dragging) {
        if (list_showing_outer(app)) {
            if (row != app->book_row) book_jump(app, row);
        } else if ((int32_t)row != current_page_index(app)) {
            go_to_spread(app, spread_for_chosen_page(app, (int32_t)row));
            update_precache(app);
        }
        if (app->list_held_in_files) { app->files_selected = -1; app->files_dirty = true; }
        return held;
    }
    app->list_row_dragging = false;
    /* A checked row carries every checked row with it; an unchecked one goes alone. */
    bool *moving = (bool*)rubraview_alloc_zero(count, sizeof(bool));
    if (!moving) return held;
    if (row < app->list_checked_count && app->list_checked[row]) proven_sys_mem_copy(moving, app->list_checked, count * sizeof(bool));
    else moving[row] = true;
    list_move(app, moving, app->list_drop_at);
    rubraview_free(moving);
    return held;
}

/* ---- the recent files, in a list window (owner, 2026-10-17) ----
   "recent files 가 너무 보기 안좋다 ... 목록창 띄워서 ... 전체삭제나 삭제(목록 상에서만)
   ... 파일 이름 옆에 날짜나 용량, 위치". Each row: the name, when it was last
   opened, its size, its folder. A click opens it; the box and the X at its left,
   the bar's Remove and Clear all take files off the list only. */

void recentwin_build(app_state_t *app) {
    recent_sync(app, PROVEN_LIT(""), false);   /* what other viewers opened, too */
    size_t newest[RECENT_KEPT];
    size_t n = rubraview_recent_newest(&app->recent, newest, RECENT_KEPT);
    app->recent_row_count = 0;
    for (size_t i = 0; i < n; ++i) {
        const rubraview_history_entry_t *e = &app->recent.list.entries[newest[i]];
        struct recent_row *row = &app->recent_rows[app->recent_row_count++];
        rubraview_fs_entry_t st = { 0 };
        *row = (struct recent_row){ .path = app_keep(app, e->path), .opened = e->timestamp };
        row->remote = rubraview_pal_net_is_remote(row->path);   /* R402.1: a network file not asked about */
        row->there = row->remote || rubraview_pal_fs_stat(app->arena, row->path, &st);
        row->size = row->there ? st.size_bytes : 0;
    }
    if (app->recentwin.first > app->recent_row_count) app->recentwin.first = 0;
    app->recent_focus = SIZE_MAX;
    app->recent_anchor = SIZE_MAX;
    app->recent_span_end = SIZE_MAX;
}

void recentwin_toggle(app_state_t *app) {
    app->recentwin.open = !app->recentwin.open;
    if (!app->recentwin.open) return;
    if (app->recentwin.title_height <= 0.0) {
        app->recentwin = rubraview_listwin_create(rubraview_pal_window_dpi_scale(app->window));
        app->recentwin.open = true;
    }
    app->recentwin.editable = true;   /* the bar and the boxes */
    recentwin_build(app);
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    if (!app->recentwin.placed) {   /* wide enough for four columns */
        double dpi = rubraview_pal_window_dpi_scale(app->window);
        app->recentwin.width = (double)w * 0.8 < 900.0 * dpi ? (double)w * 0.8 : 900.0 * dpi;
        app->recentwin.height = (double)h * 0.7;
        app->recentwin.x = ((double)w - app->recentwin.width) / 2.0;
        app->recentwin.y = (double)h * 0.12;
        app->recentwin.placed = true;
    }
    app->recentwin.view_top = list_view_top(app);
    rubraview_listwin_place(&app->recentwin, (double)w, (double)h);
}

static size_t recentwin_checked(const app_state_t *app) {
    size_t n = 0;
    for (size_t i = 0; i < app->recent_row_count; ++i) n += app->recent_rows[i].checked;
    return n;
}

/* "3.4 MB", "820 KB", "512 B" */
static void recent_size_text(char *b, size_t cap, uint64_t bytes) {
    if (bytes >= 1024ull * 1024ull * 1024ull) rubraview_fmt(b, cap, "{:.1} GB", PROVEN_ARG((double)bytes / (1024.0 * 1024.0 * 1024.0)));
    else if (bytes >= 1024ull * 1024ull) rubraview_fmt(b, cap, "{:.1} MB", PROVEN_ARG((double)bytes / (1024.0 * 1024.0)));
    else if (bytes >= 1024ull) rubraview_fmt(b, cap, "{:.0} KB", PROVEN_ARG((double)bytes / 1024.0));
    else rubraview_fmt(b, cap, "{} B", PROVEN_ARG((unsigned long long)bytes));
}

/* 1.25.0: in its place's face (Settings › General) */
static void draw_recentwin_in(app_state_t *app, double win_w, double win_h);
void draw_recentwin(app_state_t *app, double win_w, double win_h) {
    int before = place_font_begin(app, PF_LIST, NULL);
    draw_recentwin_in(app, win_w, win_h);
    place_font_end(app, before);
}

static void draw_recentwin_in(app_state_t *app, double win_w, double win_h) {
    rubraview_listwin_t *lw = &app->recentwin;
    if (!lw->open) return;
    lw->view_top = list_view_top(app);
    rubraview_listwin_place(lw, win_w, win_h);
    size_t count = app->recent_row_count;
    rubraview_renderer_t *rr = app->renderer;
    rubraview_pal_rect_t body = { lw->x, lw->y, lw->width, lw->height };
    rubraview_pal_render_fill_rect(rr, body, (COLOR_BOX_FILL & 0x00FFFFFFu) | 0xF0000000u, 4.0);
    rubraview_pal_render_stroke_rect(rr, body, COLOR_BOX_BORDER, 1.0, 4.0);
    char title[96];
    int n = rubraview_fmt_cut(title, sizeof(title), T("Recent files   {}"), PROVEN_ARG((size_t)count));
    rubraview_pal_rect_t head = { lw->x + lw->row_height * 0.4, lw->y, rubraview_listwin_title_text_right(lw) - lw->x - lw->row_height * 0.4, lw->title_height };
    if (n > 0) rubraview_pal_render_draw_text(rr, (proven_u8str_view_t){ (const proven_byte_t *)title, (size_t)n }, head, lw->title_height * 0.45, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    rubraview_rect_t cr = rubraview_listwin_close_rect(lw);
    rubraview_pal_rect_t close = { cr.x, cr.y, cr.width, cr.height };
    if (rubraview_rect_contains(cr, app->pointer_x, app->pointer_y)) rubraview_pal_render_fill_rect(rr, close, COLOR_CLOSE_HOVER, 4.0);
    draw_sign(rr, RUBRAVIEW_ICON_CLOSE, "X", close, lw->title_height * 0.4, COLOR_TEXT);   /* RV-181 */
    listwin_sign_button(app, rr, rubraview_listwin_resize_rect(lw), RUBRAVIEW_ICON_RESIZE, "R", lw->title_height * 0.4, lw->resizing);
    draw_listwin_maximize(app, rr, lw);   /* RV-197 */

    /* the bar: all, Remove (the checked), Clear all */
    double small = lw->row_height * 0.5 * place_size(app, PF_LIST);   /* 1.25.0 */
    size_t checked = recentwin_checked(app);
    char del[48];
    if (checked > 0) rubraview_fmt(del, sizeof(del), T("Remove ({})"), PROVEN_ARG((size_t)checked)); else rubraview_fmt(del, sizeof(del), "{}", PROVEN_ARG(T("Remove")));
    list_check_mark(rr, rubraview_listwin_bar_rect(lw, RUBRAVIEW_LISTWIN_ALL), count > 0 && checked == count, checked > 0);
    list_button(rr, app->pointer_x, app->pointer_y, rubraview_listwin_bar_rect(lw, RUBRAVIEW_LISTWIN_DEL), del, small, false,
                checked > 0 ? COLOR_TEXT : COLOR_BOX_BORDER);
    list_button(rr, app->pointer_x, app->pointer_y, rubraview_listwin_bar_rect(lw, RUBRAVIEW_LISTWIN_SAVE), T("Clear all"), small, false,
                count > 0 ? COLOR_TEXT : COLOR_BOX_BORDER);
    double head_h = rubraview_listwin_head_height(lw);
    rubraview_pal_render_fill_rect(rr, (rubraview_pal_rect_t){ lw->x + 2.0, lw->y + head_h - 1.0, lw->width - 4.0, 1.0 }, COLOR_BOX_BORDER, 0.0);

    size_t hovered = SIZE_MAX, index = 0;
    rubraview_listwin_part_t under = rubraview_listwin_hit(lw, app->pointer_x, app->pointer_y, count, &index);
    if (under == RUBRAVIEW_LISTWIN_ROW) hovered = index;
    size_t rows = rubraview_listwin_rows_visible(lw);
    /* the row's own parts: its box and its X; the text from after them */
    double text_x = lw->x + lw->row_height * 2.2;
    double avail = lw->x + lw->width - text_x - lw->row_height * 0.6;
    double c_name = avail * 0.36, c_date = avail * 0.2, c_size = avail * 0.11, c_dir = avail - c_name - c_date - c_size;
    for (size_t i = lw->first; i < count && i < lw->first + rows; ++i) {
        const struct recent_row *row = &app->recent_rows[i];
        rubraview_rect_t r0 = rubraview_listwin_row_rect(lw, i, count);
        rubraview_pal_rect_t rect = { r0.x + 2.0, r0.y, r0.width - 4.0, r0.height };
        if (row->checked) rubraview_pal_render_fill_rect(rr, rect, THEMED(SELECTION, 0x285B9BD5u), 2.0);
        else if (i == hovered) rubraview_pal_render_fill_rect(rr, rect, COLOR_TILE_FILL, 2.0);
        if (i == app->recent_focus) rubraview_pal_render_stroke_rect(rr, rect, COLOR_TEXT, 1.0, 2.0);
        list_check_mark(rr, rubraview_listwin_row_part_rect(lw, i, count, RUBRAVIEW_LISTWIN_ROW_CHECK), row->checked, false);
        list_button(rr, app->pointer_x, app->pointer_y, rubraview_listwin_row_part_rect(lw, i, count, RUBRAVIEW_LISTWIN_ROW_REMOVE), "x",
                    small, false, COLOR_TEXT);
        uint32_t ink = row->there ? COLOR_TEXT : COLOR_BOX_BORDER;   /* gone from the disk: dimmed */
        char fit[512], when[40], size[32];
        proven_u8str_view_t name = rubraview_path_basename(row->path), dir = rubraview_path_dirname(row->path);
        info_local_time(when, sizeof(when), row->opened);
        when[16] = '\0';   /* to the minute */
        if (row->remote) size[0] = '\0';   /* R402.1: not asked */
        else if (row->there) recent_size_text(size, sizeof(size), row->size); else rubraview_fmt(size, sizeof(size), "{}", PROVEN_ARG(T("gone")));
        double x = text_x;
        rubraview_pal_rect_t c1 = { x, rect.y, c_name - small, rect.height };
        rubraview_pal_render_draw_text(rr, files_fit_text(fit, sizeof(fit), name, c1.width, small), c1, small, ink, RUBRAVIEW_TEXT_LEFT);
        x += c_name;
        rubraview_pal_render_draw_text(rr, cstr(when), (rubraview_pal_rect_t){ x, rect.y, c_date - small, rect.height }, small, ink, RUBRAVIEW_TEXT_LEFT);
        x += c_date;
        rubraview_pal_render_draw_text(rr, cstr(size), (rubraview_pal_rect_t){ x, rect.y, c_size - small, rect.height }, small, ink, RUBRAVIEW_TEXT_RIGHT);
        x += c_size + small;
        rubraview_pal_rect_t c4 = { x, rect.y, c_dir - small, rect.height };
        rubraview_pal_render_draw_text(rr, files_fit_text(fit, sizeof(fit), dir, c4.width, small), c4, small,
                                       (ink & 0x00FFFFFFu) | 0xB0000000u, RUBRAVIEW_TEXT_LEFT);
    }
    if (count == 0) {
        rubraview_pal_rect_t empty = { lw->x, lw->y + head_h, lw->width, lw->row_height * 2.0 };
        rubraview_pal_render_draw_text(rr, TU8("nothing opened lately"), empty, small, COLOR_BOX_BORDER, RUBRAVIEW_TEXT_CENTER);
    }
    draw_scrollbar(app, rr, RVSB_RECENT, app->pointer_x, app->pointer_y);   /* RV-170: where the rows are, and it moves them */
}

static void recent_range_select(app_state_t *app, size_t target, bool additive) {
    size_t count = app->recent_row_count;
    if (count == 0 || target >= count) return;
    bool tmp[RECENT_KEPT] = { false };
    for (size_t i = 0; i < count && i < RECENT_KEPT; ++i) tmp[i] = app->recent_rows[i].checked;
    rubraview_list_range_select(tmp, count, NULL, count, &app->recent_anchor, &app->recent_span_end, target, additive);
    for (size_t i = 0; i < count && i < RECENT_KEPT; ++i) app->recent_rows[i].checked = tmp[i];
}

static void recentwin_activate_row(app_state_t *app, size_t index) {
    if (index >= app->recent_row_count) return;
    proven_u8str_view_t path = rubraview_path_normalize_win(app->arena, app_keep(app, app->recent_rows[index].path));
    if (rubraview_pal_net_is_remote(path)) {
        picker_open_target_async(app, path, &(picker_after_t){
            .focus = PICKER_FOCUS_TOP,
            .show = PICKER_SHOW_KEEP,
            .target_mode = PICKER_TARGET_OPEN_VIEWER,
            .close_recentwin_on_ok = true,
        });
        return;
    }
    if (!rubraview_pal_fs_exists(path)) { osd_say(app, TU8("that file is no longer there")); return; }
    app->recentwin.open = false;
    open_path_or_tree(app, path);
}

/* A press on the recent window: true when it took it. */
bool recentwin_press(app_state_t *app, double x, double y, uint32_t modifiers) {
    rubraview_listwin_t *lw = &app->recentwin;
    if (!lw->open || !rubraview_rect_contains(rubraview_listwin_rect(lw), x, y)) return false;
    if (scrollbar_press(app, RVSB_RECENT, x, y)) return true;   /* RV-170 */
    size_t count = app->recent_row_count, index = 0;
    bool ctrl = (modifiers & RUBRAVIEW_MOD_CTRL) != 0, shift = (modifiers & RUBRAVIEW_MOD_SHIFT) != 0;
    switch (rubraview_listwin_hit(lw, x, y, count, &index)) {
        case RUBRAVIEW_LISTWIN_CLOSE:  lw->open = false; break;
        case RUBRAVIEW_LISTWIN_TITLE:  rubraview_listwin_drag_begin(lw, x, y); break;
        case RUBRAVIEW_LISTWIN_RESIZE: rubraview_listwin_resize_begin(lw, x, y); break;
        case RUBRAVIEW_LISTWIN_MAXIMIZE: listwin_maximize_toggle(app, lw); break;
        case RUBRAVIEW_LISTWIN_ALL: {
            bool all = recentwin_checked(app) < count;
            for (size_t i = 0; i < count; ++i) app->recent_rows[i].checked = all;
            app->recent_span_end = SIZE_MAX;
            break;
        }
        case RUBRAVIEW_LISTWIN_ROW_CHECK:
            if (index < count) {
                if (shift) recent_range_select(app, index, ctrl);
                else {
                    app->recent_rows[index].checked = !app->recent_rows[index].checked;
                    app->recent_anchor = index;
                    app->recent_span_end = SIZE_MAX;
                }
                app->recent_focus = index;
            }
            break;
        case RUBRAVIEW_LISTWIN_ROW_REMOVE:
            if (index < count) {
                recent_forget(app, &app->recent_rows[index].path, 1);
                recentwin_build(app);
                menu_rebuild(app);
                osd_say(app, TU8("taken off the list (the file is where it was)"));
            }
            break;
        case RUBRAVIEW_LISTWIN_DEL: {
            proven_u8str_view_t gone[RECENT_KEPT];
            size_t n = 0;
            for (size_t i = 0; i < count; ++i) if (app->recent_rows[i].checked) gone[n++] = app->recent_rows[i].path;
            if (n == 0) { osd_say(app, TU8("tick the files to take off first")); break; }
            recent_forget(app, gone, n);
            recentwin_build(app);
            menu_rebuild(app);
            osd_say(app, TU8("taken off the list (the files are where they were)"));
            break;
        }
        case RUBRAVIEW_LISTWIN_SAVE:   /* Clear all */
            if (count == 0) break;
            recent_sync(app, PROVEN_LIT(""), true);
            recentwin_build(app);
            menu_rebuild(app);
            osd_say(app, TU8("the recent list is empty"));
            break;
        case RUBRAVIEW_LISTWIN_ROW:
        case RUBRAVIEW_LISTWIN_ROW_UP: case RUBRAVIEW_LISTWIN_ROW_DOWN:   /* no arrows here: the name starts there */
            if (index < count) {
                if (shift) {
                    recent_range_select(app, index, ctrl);
                    app->recent_focus = index;
                } else if (ctrl) {
                    app->recent_rows[index].checked = !app->recent_rows[index].checked;
                    app->recent_focus = index;
                    app->recent_anchor = index;
                    app->recent_span_end = SIZE_MAX;
                } else {
                    app->recent_focus = index;
                    app->recent_anchor = index;
                    app->recent_span_end = SIZE_MAX;
                    recentwin_activate_row(app, index);
                }
            }
            break;
        default: break;   /* the bar's other places, a row's arrows: nothing here */
    }
    return true;
}

bool recentwin_key(app_state_t *app, rubraview_key_combo_t combo) {
    if (!app->recentwin.open || app->picker_open || app->rename_active) return false;
    size_t count = app->recent_row_count;
    if ((combo.modifiers & RUBRAVIEW_MOD_CTRL) && !(combo.modifiers & (RUBRAVIEW_MOD_SHIFT | RUBRAVIEW_MOD_ALT)) &&
        key_is(combo, "A")) {
        bool all = recentwin_checked(app) < count;
        for (size_t i = 0; i < count; ++i) app->recent_rows[i].checked = all;
        app->recent_span_end = SIZE_MAX;
        return true;
    }
    if (combo.modifiers == 0 && key_is(combo, "Space") && count > 0) {
        size_t at = app->recent_focus < count ? app->recent_focus : 0;
        app->recent_rows[at].checked = !app->recent_rows[at].checked;
        app->recent_focus = at;
        app->recent_anchor = at;
        app->recent_span_end = SIZE_MAX;
        rubraview_listwin_reveal(&app->recentwin, at, count);
        return true;
    }
    if (combo.modifiers == 0 && key_is(combo, "Enter") && app->recent_focus < count) {
        recentwin_activate_row(app, app->recent_focus);
        return true;
    }
    long step = listwin_nav_step(&app->recentwin, combo, count);
    if (step == 0) return false;
    size_t start_row = app->recent_focus < count ? app->recent_focus : 0;
    size_t to = rubraview_filewin_step(app->recent_focus, 0, step, count);
    if (to == SIZE_MAX) return false;
    app->recent_focus = to;
    rubraview_listwin_reveal(&app->recentwin, to, count);
    if (combo.modifiers & RUBRAVIEW_MOD_SHIFT) {
        if (app->recent_anchor >= count) app->recent_anchor = start_row;
        recent_range_select(app, to, false);
    } else {
        app->recent_anchor = to;
        app->recent_span_end = SIZE_MAX;
    }
    return true;
}

void recentwin_motion(app_state_t *app, double x, double y) {
    rubraview_listwin_t *lw = &app->recentwin;
    if (!lw->open || (!lw->dragging && !lw->resizing)) return;
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    if (lw->dragging) rubraview_listwin_drag_to(lw, x, y, (double)w, (double)h);
    if (lw->resizing) { rubraview_listwin_resize_to(lw, x, y, (double)w, (double)h); rubraview_listwin_scroll(lw, 0, app->recent_row_count); }
}

bool recentwin_release(app_state_t *app) {
    bool held = app->recentwin.dragging || app->recentwin.resizing;
    app->recentwin.dragging = false;
    app->recentwin.resizing = false;
    return held;
}

/* ---- 1.24.0: favourites, files and folders, in a list window (owner, 2026-10-19: "파일이나 폴더의
   즐겨찾기 기능 ... 재생목록이나 최근 파일 창이랑 비슷하게"; "순서를 서로 바꿀 수 있게"). A row: its box,
   its X, ▲ and ▼ that move it, its name, folder or file, where it is. A click opens it: a folder in the
   open-file screen, a file in the viewer. The bar: all, Add this (the file on screen), Remove. ---- */

/* In or out of the favourites, written at once (another viewer's changes read first, D-99). */
/* R359: a favourite is a folder (a drive too); one that cannot be reached now (an unplugged drive, a share offline)
   is taken by its name: no extension, a folder */
/* R402 (owner, 2026-12-02: "즐겨찾기에 smb 또는 네트워크 드라이브 같이 접속이 필요한 경로가 있으면 그걸 읽으려 시도하지 말고
   그냥 목록 상의 하나로 취급"): a network place is never asked, only taken by its name. */
/* R402.2 (D-428; owner, 2026-12-02: "일단 미리 저장해 놓은 유형 데이터를 찾고, 없으면 이름으로 짐작하고, 아니면 별수없이
   정석대로"): the kind kept in favorites.ini first; a local one without it read (and kept, written with the next save),
   a network one taken by its name. */
bool favorite_is_folder(app_state_t *app, proven_u8str_view_t path) {
    size_t i = rubraview_favorites_find(&app->favorites, path);
    if (i < app->favorites.count && app->favorites.kinds[i] != RUBRAVIEW_FAVORITE_KIND_UNKNOWN)
        return app->favorites.kinds[i] == RUBRAVIEW_FAVORITE_KIND_FOLDER;
    rubraview_fs_entry_t st;
    if (!rubraview_pal_net_is_remote(path) && rubraview_pal_fs_stat(app->arena, path, &st)) {
        app->favorites_learned |= rubraview_favorites_set_kind(&app->favorites, path,
            st.is_directory ? RUBRAVIEW_FAVORITE_KIND_FOLDER : RUBRAVIEW_FAVORITE_KIND_FILE);
        return st.is_directory;
    }
    return rubraview_favorites_named_folder(path);
}

/* R402.2: what a favourite was found to be when it was opened, kept (written at once) when it was not known. */
void favorite_learn_kind(app_state_t *app, proven_u8str_view_t path, bool folder) {
    int kind = folder ? RUBRAVIEW_FAVORITE_KIND_FOLDER : RUBRAVIEW_FAVORITE_KIND_FILE;
    size_t at = rubraview_favorites_find(&app->favorites, path);
    if (at >= app->favorites.count || app->favorites.kinds[at] == kind) return;   /* known already: the file is left alone */
    (void)favorites_change(app, &(rubraview_favorites_change_t){ .what = RUBRAVIEW_FAVORITES_KIND, .path = path, .kind = kind });
}

/* R402 ("클릭을 하면 로그인 여부를 확인하여 필요하면 로그인 창을 먼저"): a network favourite reached when it is clicked,
   Windows' sign-in first when it asks; true for any other at once. */
bool favorite_reach(app_state_t *app, proven_u8str_view_t path) {
    return !rubraview_pal_net_is_remote(path) || net_place_reach(app, path);
}

/* R359: the folders above the files, each kind in its own order. True when the order changed. */
bool favorites_grouped(app_state_t *app) {
    bool folder[RUBRAVIEW_FAVORITES_MAX] = { false };
    for (size_t i = 0; i < app->favorites.count && i < RUBRAVIEW_FAVORITES_MAX; ++i) folder[i] = favorite_is_folder(app, app->favorites.paths[i]);
    return rubraview_favorites_group(&app->favorites, folder);
}

/* R357 (owner, 2026-11-26: "메뉴 버튼 밑의 즐겨찾기나 즐겨찾기에 추가는, 파일 브라우저 밑의 즐겨찾기와 동일한 데이터로 연동"):
   the one favorites.ini read again when a list of them opens, so what another window added or took out shows. */
void favorites_reload(app_state_t *app) {
    if (app->favorites_path.size == 0) return;
    bool locked = rubraview_pal_config_lock(CONFIG_LOCK_MS);
    favorites_read_locked(app);
    if (locked) rubraview_pal_config_unlock();
    app->favorites_learned = false;
    /* Keep user-chosen order across folders and files (no forced regrouping). */
    for (size_t i = 0; i < app->favorites.count && i < RUBRAVIEW_FAVORITES_MAX; ++i)
        (void)favorite_is_folder(app, app->favorites.paths[i]);
    if (app->favorites_learned) {   /* R402.2: a local one's kind, read once, kept: into the file as it is now */
        rubraview_favorites_t known = app->favorites;
        (void)favorites_change(app, &(rubraview_favorites_change_t){ .what = RUBRAVIEW_FAVORITES_KINDS, .known = &known });
        app->favorites_learned = false;
    }
}

bool favorite_toggle_path(app_state_t *app, proven_u8str_view_t path) {
    if (path.size == 0) return false;
    bool locked = rubraview_pal_config_lock(CONFIG_LOCK_MS);
    favorites_read_locked(app);
    path = rubraview_path_normalize_win(app->arena, app_keep(app, path));
    bool was = rubraview_favorites_contains(&app->favorites, path);
    bool now = rubraview_favorites_toggle(app->arena, &app->favorites, path);
    if (now && !was) {   /* R402.2: what it is, kept from now on; the place is open, so reading it costs nothing */
        rubraview_fs_entry_t st;
        if (rubraview_pal_fs_stat(app->arena, path, &st))
            (void)rubraview_favorites_set_kind(&app->favorites, path, st.is_directory ? RUBRAVIEW_FAVORITE_KIND_FOLDER : RUBRAVIEW_FAVORITE_KIND_FILE);
    }
    /* Keep user-chosen order across folders and files (no forced regrouping). */
    bool written = (!was && !now) || app->favorites_path.size == 0 ||
        rubraview_pal_fs_write_file_atomic(app->favorites_path, rubraview_favorites_serialize(app->arena, &app->favorites));
    if (locked) rubraview_pal_config_unlock();
    if (!was && !now) { osd_say(app, TU8("favourites are full")); return false; }
    osd_say(app, now ? TU8("added to favourites") : TU8("removed from favourites"));
    if (!written) osd_say(app, TU8("could not write favorites.ini"));
    return now;
}

void favwin_build(app_state_t *app) {
    for (size_t i = 0; i < app->favorites.count && i < RUBRAVIEW_FAVORITES_MAX; ++i) {
        rubraview_fs_entry_t st;
        proven_u8str_view_t p = app->favorites.paths[i];
        uint8_t kept = app->favorites.kinds[i];   /* R402.2: the kind kept first */
        app->fav_kind[i] = kept != RUBRAVIEW_FAVORITE_KIND_UNKNOWN ? kept
                         : rubraview_pal_net_is_remote(p) ? (rubraview_favorites_named_folder(p) ? 1 : 2)   /* R402: not asked */
                         : rubraview_pal_fs_stat(app->arena, p, &st) ? (st.is_directory ? 1 : 2) : 0;
        if (i >= app->fav_checked_n) app->fav_checked[i] = false;
    }
    app->fav_checked_n = app->favorites.count;
    if (app->favwin.first > app->favorites.count) app->favwin.first = 0;
    app->fav_focus = SIZE_MAX;
    app->fav_anchor = SIZE_MAX;
    app->fav_span_end = SIZE_MAX;
}

void favwin_toggle(app_state_t *app) {
    app->favwin.open = !app->favwin.open;
    if (!app->favwin.open) return;
    if (app->favwin.title_height <= 0.0) {
        app->favwin = rubraview_listwin_create(rubraview_pal_window_dpi_scale(app->window));
        app->favwin.open = true;
    }
    app->favwin.editable = true;
    favorites_reload(app);
    for (size_t i = 0; i < RUBRAVIEW_FAVORITES_MAX; ++i) app->fav_checked[i] = false;
    favwin_build(app);
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    if (!app->favwin.placed) {
        double dpi = rubraview_pal_window_dpi_scale(app->window);
        app->favwin.width = (double)w * 0.8 < 860.0 * dpi ? (double)w * 0.8 : 860.0 * dpi;
        app->favwin.height = (double)h * 0.66;
        app->favwin.x = ((double)w - app->favwin.width) / 2.0;
        app->favwin.y = (double)h * 0.14;
        app->favwin.placed = true;
    }
    app->favwin.view_top = list_view_top(app);
    rubraview_listwin_place(&app->favwin, (double)w, (double)h);
}

static size_t favwin_checked(const app_state_t *app) {
    size_t n = 0;
    for (size_t i = 0; i < app->favorites.count; ++i) n += app->fav_checked[i];
    return n;
}

/* 1.25.0: in its place's face (Settings › General) */
static void draw_favwin_in(app_state_t *app, double win_w, double win_h);
void draw_favwin(app_state_t *app, double win_w, double win_h) {
    int before = place_font_begin(app, PF_LIST, NULL);
    draw_favwin_in(app, win_w, win_h);
    place_font_end(app, before);
}

static rubraview_rect_t favwin_edit_btn_rect(const rubraview_listwin_t *lw, size_t i, size_t count) {
    rubraview_rect_t dn = rubraview_listwin_row_part_rect(lw, i, count, RUBRAVIEW_LISTWIN_ROW_DOWN);
    return (rubraview_rect_t){ dn.x + dn.width + lw->row_height * 0.12, dn.y, dn.width, dn.height };
}

static void draw_favwin_in(app_state_t *app, double win_w, double win_h) {
    rubraview_listwin_t *lw = &app->favwin;
    if (!lw->open) return;
    lw->view_top = list_view_top(app);
    rubraview_listwin_place(lw, win_w, win_h);
    size_t count = app->favorites.count;
    rubraview_renderer_t *rr = app->renderer;
    rubraview_pal_rect_t body = { lw->x, lw->y, lw->width, lw->height };
    rubraview_pal_render_fill_rect(rr, body, (COLOR_BOX_FILL & 0x00FFFFFFu) | 0xF0000000u, 4.0);
    rubraview_pal_render_stroke_rect(rr, body, COLOR_BOX_BORDER, 1.0, 4.0);
    char title[96];
    int n = rubraview_fmt_cut(title, sizeof(title), T("Favourites   {}"), PROVEN_ARG((size_t)count));
    rubraview_pal_rect_t head = { lw->x + lw->row_height * 0.4, lw->y, rubraview_listwin_title_text_right(lw) - lw->x - lw->row_height * 0.4, lw->title_height };
    if (n > 0) rubraview_pal_render_draw_text(rr, (proven_u8str_view_t){ (const proven_byte_t *)title, (size_t)n }, head, lw->title_height * 0.45, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    rubraview_rect_t cr = rubraview_listwin_close_rect(lw);
    rubraview_pal_rect_t close = { cr.x, cr.y, cr.width, cr.height };
    if (rubraview_rect_contains(cr, app->pointer_x, app->pointer_y)) rubraview_pal_render_fill_rect(rr, close, COLOR_CLOSE_HOVER, 4.0);
    draw_sign(rr, RUBRAVIEW_ICON_CLOSE, "X", close, lw->title_height * 0.4, COLOR_TEXT);   /* RV-181 */
    listwin_sign_button(app, rr, rubraview_listwin_resize_rect(lw), RUBRAVIEW_ICON_RESIZE, "R", lw->title_height * 0.4, lw->resizing);
    draw_listwin_maximize(app, rr, lw);   /* RV-197 */

    double small = lw->row_height * 0.5 * place_size(app, PF_LIST);   /* 1.25.0 */
    size_t checked = favwin_checked(app);
    char del[48];
    if (checked > 0) rubraview_fmt(del, sizeof(del), T("Remove ({})"), PROVEN_ARG((size_t)checked)); else rubraview_fmt(del, sizeof(del), "{}", PROVEN_ARG(T("Remove")));
    list_check_mark(rr, rubraview_listwin_bar_rect(lw, RUBRAVIEW_LISTWIN_ALL), count > 0 && checked == count, checked > 0);
    proven_u8str_view_t here = current_file_path(app);
    list_button(rr, app->pointer_x, app->pointer_y, rubraview_listwin_bar_rect(lw, RUBRAVIEW_LISTWIN_ADD), T("Add this file"), small, false,
                here.size > 0 ? COLOR_TEXT : COLOR_BOX_BORDER);
    list_button(rr, app->pointer_x, app->pointer_y, rubraview_listwin_bar_rect(lw, RUBRAVIEW_LISTWIN_DEL), del, small, false,
                checked > 0 ? COLOR_TEXT : COLOR_BOX_BORDER);
    double head_h = rubraview_listwin_head_height(lw);
    rubraview_pal_render_fill_rect(rr, (rubraview_pal_rect_t){ lw->x + 2.0, lw->y + head_h - 1.0, lw->width - 4.0, 1.0 }, COLOR_BOX_BORDER, 0.0);

    size_t hovered = SIZE_MAX, index = 0;
    if (rubraview_listwin_hit(lw, app->pointer_x, app->pointer_y, count, &index) == RUBRAVIEW_LISTWIN_ROW) hovered = index;
    size_t rows = rubraview_listwin_rows_visible(lw);
    double text_x = lw->x + lw->row_height * 5.2;   /* after the box, the X, ▲, ▼ and ✎ */
    double avail = lw->x + lw->width - text_x - lw->row_height * 0.6;
    double c_name = avail * 0.34, c_kind = avail * 0.11, c_dir = avail - c_name - c_kind;
    for (size_t i = lw->first; i < count && i < lw->first + rows; ++i) {
        rubraview_rect_t r0 = rubraview_listwin_row_rect(lw, i, count);
        rubraview_pal_rect_t rect = { r0.x + 2.0, r0.y, r0.width - 4.0, r0.height };
        if (app->fav_checked[i]) rubraview_pal_render_fill_rect(rr, rect, THEMED(SELECTION, 0x285B9BD5u), 2.0);
        else if (i == hovered) rubraview_pal_render_fill_rect(rr, rect, COLOR_TILE_FILL, 2.0);
        if (i == app->fav_focus) rubraview_pal_render_stroke_rect(rr, rect, COLOR_TEXT, 1.0, 2.0);
        list_check_mark(rr, rubraview_listwin_row_part_rect(lw, i, count, RUBRAVIEW_LISTWIN_ROW_CHECK), app->fav_checked[i], false);
        list_button(rr, app->pointer_x, app->pointer_y, rubraview_listwin_row_part_rect(lw, i, count, RUBRAVIEW_LISTWIN_ROW_REMOVE), "x", small, false, COLOR_TEXT);
        list_button(rr, app->pointer_x, app->pointer_y, rubraview_listwin_row_part_rect(lw, i, count, RUBRAVIEW_LISTWIN_ROW_UP), "\xE2\x96\xB2", small, false,
                    i > 0 ? COLOR_TEXT : COLOR_BOX_BORDER);
        list_button(rr, app->pointer_x, app->pointer_y, rubraview_listwin_row_part_rect(lw, i, count, RUBRAVIEW_LISTWIN_ROW_DOWN), "\xE2\x96\xBC", small, false,
                    i + 1 < count ? COLOR_TEXT : COLOR_BOX_BORDER);
        {
            rubraview_rect_t er = favwin_edit_btn_rect(lw, i, count);
            rubraview_pal_rect_t ep = { er.x, er.y, er.width, er.height };
            if (rubraview_rect_contains(er, app->pointer_x, app->pointer_y))
                rubraview_pal_render_fill_rect(rr, ep, THEMED(HOVER, 0x38FFFFFFu), 2.0);
            draw_sign(rr, 0xE70Fu, "\xE2\x9C\x8E", ep, small * 0.9, COLOR_TEXT);
        }
        int kind = app->fav_kind[i];
        uint32_t ink = kind ? COLOR_TEXT : COLOR_BOX_BORDER;   /* gone from the disk: dimmed */
        char fit[512];
        proven_u8str_view_t name = rubraview_favorites_title(&app->favorites, i);
        proven_u8str_view_t full_path = rubraview_path_normalize_win(app->arena, app->favorites.paths[i]);
        double x = text_x;
        rubraview_pal_rect_t c1 = { x, rect.y, c_name - small, rect.height };
        rubraview_pal_render_draw_text(rr, files_fit_text(fit, sizeof(fit), name, c1.width, small), c1, small, kind == 1 ? THEMED(ACCENT, 0xFFB8D8FFu) : ink, RUBRAVIEW_TEXT_LEFT);
        x += c_name;
        rubraview_pal_render_draw_text(rr, kind == 1 ? TU8("folder") : kind == 2 ? TU8("file") : TU8("gone"),
                                       (rubraview_pal_rect_t){ x, rect.y, c_kind - small, rect.height }, small, ink, RUBRAVIEW_TEXT_LEFT);
        x += c_kind;
        rubraview_pal_rect_t c3 = { x, rect.y, c_dir - small, rect.height };
        rubraview_pal_render_draw_text(rr, files_fit_text(fit, sizeof(fit), full_path, c3.width, small), c3, small,
                                       (ink & 0x00FFFFFFu) | 0xB0000000u, RUBRAVIEW_TEXT_LEFT);
    }
    if (count == 0) {
        rubraview_pal_rect_t empty = { lw->x, lw->y + head_h, lw->width, lw->row_height * 2.0 };
        rubraview_pal_render_draw_text(rr, TU8("no favourites yet: Add this file, the open-file screen's star, or a right click there"),
                                       empty, small, COLOR_BOX_BORDER, RUBRAVIEW_TEXT_CENTER);
    }
    draw_scrollbar(app, rr, RVSB_FAVS, app->pointer_x, app->pointer_y);   /* RV-170 */
}

static void favwin_activate_row(app_state_t *app, size_t index) {
    if (index >= app->favorites.count) return;
    proven_u8str_view_t path = rubraview_path_normalize_win(app->arena, app_keep(app, app->favorites.paths[index]));
    bool remote = rubraview_pal_net_is_remote(path);
    int kind = app->fav_kind[index];
    if (remote) {
        /* RV-392 P1e / B5: reach, sign in, stat, and list off the UI thread; keep Manage open if cancelled or unreachable. */
        picker_open_target_async(app, path, &(picker_after_t){
            .focus = PICKER_FOCUS_FIRST,
            .show = PICKER_SHOW_ON,
            .target_mode = PICKER_TARGET_OPEN_FILE,
            .learn_fav_kind = true,
            .close_favwin_on_ok = true,
        });
        return;
    } else if (app->favorites.kinds[index] != RUBRAVIEW_FAVORITE_KIND_UNKNOWN) {
        rubraview_fs_entry_t st;
        kind = rubraview_pal_fs_stat(app->arena, path, &st) ? (st.is_directory ? 1 : 2) : 0;
        if (kind) favorite_learn_kind(app, path, kind == 1);
    }
    if (!kind) { osd_say(app, TU8("that is no longer there")); return; }
    app->favwin.open = false;
    if (kind == 1) {   /* a folder, drive, or SMB share: open browser directly there */
        picker_places_ask(app);
        picker_navigate_then(app, path, &(picker_after_t){ .focus = PICKER_FOCUS_FIRST, .show = PICKER_SHOW_ON });
    } else if (app->picker_open) {
        picker_activate_file(app, path);   /* as one pressed in a folder: a window that chooses a file chooses it */
    } else {
        open_path_or_tree(app, path);
    }
}

bool favwin_press(app_state_t *app, double x, double y, uint32_t modifiers) {
    rubraview_listwin_t *lw = &app->favwin;
    if (!lw->open || !rubraview_rect_contains(rubraview_listwin_rect(lw), x, y)) return false;
    if (scrollbar_press(app, RVSB_FAVS, x, y)) return true;   /* RV-170 */
    size_t count = app->favorites.count, index = 0;
    bool ctrl = (modifiers & RUBRAVIEW_MOD_CTRL) != 0, shift = (modifiers & RUBRAVIEW_MOD_SHIFT) != 0;
    switch (rubraview_listwin_hit(lw, x, y, count, &index)) {
        case RUBRAVIEW_LISTWIN_CLOSE:  lw->open = false; break;
        case RUBRAVIEW_LISTWIN_TITLE:  rubraview_listwin_drag_begin(lw, x, y); break;
        case RUBRAVIEW_LISTWIN_RESIZE: rubraview_listwin_resize_begin(lw, x, y); break;
        case RUBRAVIEW_LISTWIN_MAXIMIZE: listwin_maximize_toggle(app, lw); break;
        case RUBRAVIEW_LISTWIN_ALL: {
            bool all = favwin_checked(app) < count;
            for (size_t i = 0; i < count; ++i) app->fav_checked[i] = all;
            app->fav_span_end = SIZE_MAX;
            break;
        }
        case RUBRAVIEW_LISTWIN_ADD: {
            proven_u8str_view_t here = current_file_path(app);
            if (here.size == 0) { osd_say(app, TU8("open a file first")); break; }
            if (rubraview_favorites_contains(&app->favorites, here)) { osd_say(app, TU8("already a favourite")); break; }
            favorite_toggle_path(app, here);
            favwin_build(app);
            break;
        }
        case RUBRAVIEW_LISTWIN_ROW_CHECK:
            if (index < count) {
                if (shift) rubraview_list_range_select(app->fav_checked, RUBRAVIEW_FAVORITES_MAX, NULL, count, &app->fav_anchor, &app->fav_span_end, index, ctrl);
                else {
                    app->fav_checked[index] = !app->fav_checked[index];
                    app->fav_anchor = index;
                    app->fav_span_end = SIZE_MAX;
                }
                app->fav_focus = index;
            }
            break;
        case RUBRAVIEW_LISTWIN_ROW_REMOVE:
            if (index < count) {
                for (size_t i = index; i + 1 < count; ++i) app->fav_checked[i] = app->fav_checked[i + 1];
                favorite_toggle_path(app, app->favorites.paths[index]);
                favwin_build(app);
            }
            break;
        case RUBRAVIEW_LISTWIN_ROW_UP: case RUBRAVIEW_LISTWIN_ROW_DOWN: {
            bool up = rubraview_listwin_hit(lw, x, y, count, &index) == RUBRAVIEW_LISTWIN_ROW_UP;
            if (index >= count || (up && index == 0) || (!up && index + 1 >= count)) break;
            size_t to = up ? index - 1 : index + 1;
            if (favorite_move_to(app, index, to)) favwin_build(app);
            break;
        }
        case RUBRAVIEW_LISTWIN_DEL: {
            if (favwin_checked(app) == 0) { osd_say(app, TU8("tick the favourites to take off first")); break; }
            proven_u8str_view_t gone[RUBRAVIEW_FAVORITES_MAX];
            size_t n = 0;
            for (size_t i = 0; i < count; ++i) if (app->fav_checked[i]) gone[n++] = app->favorites.paths[i];
            for (size_t i = 0; i < n; ++i) favorite_toggle_path(app, gone[i]);
            for (size_t i = 0; i < RUBRAVIEW_FAVORITES_MAX; ++i) app->fav_checked[i] = false;
            favwin_build(app);
            break;
        }
        case RUBRAVIEW_LISTWIN_ROW:
            if (index < count) {
                if (rubraview_rect_contains(favwin_edit_btn_rect(lw, index, count), x, y)) {
                    favedit_begin(app, index);
                    break;
                }
                if (shift) {
                    rubraview_list_range_select(app->fav_checked, RUBRAVIEW_FAVORITES_MAX, NULL, count, &app->fav_anchor, &app->fav_span_end, index, ctrl);
                    app->fav_focus = index;
                } else if (ctrl) {
                    app->fav_checked[index] = !app->fav_checked[index];
                    app->fav_focus = index;
                    app->fav_anchor = index;
                    app->fav_span_end = SIZE_MAX;
                } else {
                    app->fav_focus = index;
                    app->fav_anchor = index;
                    app->fav_span_end = SIZE_MAX;
                    favwin_activate_row(app, index);
                }
            }
            break;
        default: break;
    }
    return true;
}

bool favwin_key(app_state_t *app, rubraview_key_combo_t combo) {
    if (!app->favwin.open || app->rename_active) return false;
    size_t count = app->favorites.count;
    if ((combo.modifiers & RUBRAVIEW_MOD_CTRL) && !(combo.modifiers & (RUBRAVIEW_MOD_SHIFT | RUBRAVIEW_MOD_ALT)) &&
        key_is(combo, "A")) {
        bool all = favwin_checked(app) < count;
        for (size_t i = 0; i < count; ++i) app->fav_checked[i] = all;
        app->fav_span_end = SIZE_MAX;
        return true;
    }
    if (combo.modifiers == 0 && key_is(combo, "Space") && count > 0) {
        size_t at = app->fav_focus < count ? app->fav_focus : 0;
        app->fav_checked[at] = !app->fav_checked[at];
        app->fav_focus = at;
        app->fav_anchor = at;
        app->fav_span_end = SIZE_MAX;
        rubraview_listwin_reveal(&app->favwin, at, count);
        return true;
    }
    if (combo.modifiers == 0 && key_is(combo, "Enter") && app->fav_focus < count) {
        favwin_activate_row(app, app->fav_focus);
        return true;
    }
    if (combo.modifiers == 0 && key_is(combo, "F2") && app->fav_focus < count) {
        favedit_begin(app, app->fav_focus);
        return true;
    }
    if (combo.modifiers == 0 && key_is(combo, "Delete") && count > 0) {
        if (favwin_checked(app) > 0) {
            proven_u8str_view_t gone[RUBRAVIEW_FAVORITES_MAX];
            size_t n = 0;
            for (size_t i = 0; i < count; ++i) if (app->fav_checked[i]) gone[n++] = app->favorites.paths[i];
            for (size_t i = 0; i < n; ++i) favorite_toggle_path(app, gone[i]);
            for (size_t i = 0; i < RUBRAVIEW_FAVORITES_MAX; ++i) app->fav_checked[i] = false;
            favwin_build(app);
        } else if (app->fav_focus < count) {
            size_t f = app->fav_focus;
            if (favorite_remove_at(app, f)) {
                favwin_build(app);
                app->fav_focus = app->favorites.count > 0 ? (f < app->favorites.count ? f : app->favorites.count - 1) : SIZE_MAX;
            }
        }
        return true;
    }
    if (((combo.modifiers & RUBRAVIEW_MOD_ALT) || (combo.modifiers & RUBRAVIEW_MOD_CTRL)) &&
        !(combo.modifiers & RUBRAVIEW_MOD_SHIFT) && app->fav_focus < count &&
        (key_is(combo, "Up") || key_is(combo, "Down"))) {
        bool up = key_is(combo, "Up");
        size_t from = app->fav_focus;
        if ((up && from > 0) || (!up && from + 1 < count)) {
            size_t to = up ? from - 1 : from + 1;
            proven_u8str_view_t moved = app->favorites.paths[from];
            if (favorite_move_to(app, from, to)) {
                favwin_build(app);
                app->fav_focus = rubraview_favorites_find(&app->favorites, moved);
                rubraview_listwin_reveal(&app->favwin, app->fav_focus, app->favorites.count);
            }
        }
        return true;
    }
    long step = listwin_nav_step(&app->favwin, combo, count);
    if (step == 0) return false;
    size_t start_row = app->fav_focus < count ? app->fav_focus : 0;
    size_t to = rubraview_filewin_step(app->fav_focus, 0, step, count);
    if (to == SIZE_MAX) return false;
    app->fav_focus = to;
    rubraview_listwin_reveal(&app->favwin, to, count);
    if (combo.modifiers & RUBRAVIEW_MOD_SHIFT) {
        if (app->fav_anchor >= count) app->fav_anchor = start_row;
        rubraview_list_range_select(app->fav_checked, RUBRAVIEW_FAVORITES_MAX, NULL, count, &app->fav_anchor, &app->fav_span_end, to, false);
    } else {
        app->fav_anchor = to;
        app->fav_span_end = SIZE_MAX;
    }
    return true;
}

void favwin_motion(app_state_t *app, double x, double y) {
    rubraview_listwin_t *lw = &app->favwin;
    if (!lw->open || (!lw->dragging && !lw->resizing)) return;
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    if (lw->dragging) rubraview_listwin_drag_to(lw, x, y, (double)w, (double)h);
    if (lw->resizing) { rubraview_listwin_resize_to(lw, x, y, (double)w, (double)h); rubraview_listwin_scroll(lw, 0, app->favorites.count); }
}

bool favwin_release(app_state_t *app) {
    bool held = app->favwin.dragging || app->favwin.resizing;
    app->favwin.dragging = false;
    app->favwin.resizing = false;
    return held;
}

/* ---- Two-field Favourite Editor card (Name + Full Path) ---- */

static struct {
    bool open;
    size_t index;
    proven_u8str_view_t path;   /* the favourite's, when the box opened */
    int field;                  /* 0 = name, 1 = path */
    bool dragging;
    rubraview_card_t card;
    rubraview_editctl_t ec[2];
    char buf[2][1024];
    char comp[64];
    editbox_view_t view[2];
    rubraview_pal_rect_t field_box[2];
    rubraview_pal_rect_t btn[2]; /* 0 = Save, 1 = Cancel */
} FE;

bool favedit_open(const app_state_t *app) { (void)app; return FE.open; }

static void favedit_close(app_state_t *app) {
    FE.open = false;
    FE.dragging = false;
    FE.comp[0] = '\0';
    rubraview_card_close(&FE.card);
    if (!app->rename_active) rubraview_pal_window_text_input(app->window, false);
}

void favedit_begin(app_state_t *app, size_t index) {
    if (index >= app->favorites.count) return;
    if (app->rename_active) rename_end(app);
    FE.open = true;
    FE.index = index;
    FE.path = app_keep(app, app->favorites.paths[index]);
    FE.field = 0;
    FE.dragging = false;
    FE.comp[0] = '\0';
    editbox_begin(&FE.ec[0], FE.buf[0], sizeof FE.buf[0], false);
    editbox_begin(&FE.ec[1], FE.buf[1], sizeof FE.buf[1], false);
    proven_u8str_view_t title = rubraview_favorites_title(&app->favorites, index);
    proven_u8str_view_t path = rubraview_path_normalize_win(app->arena, app->favorites.paths[index]);
    rubraview_textedit_set(&FE.ec[0].te, title.size < sizeof FE.buf[0] ? title : PROVEN_LIT(""));
    rubraview_textedit_select_all(&FE.ec[0].te);
    rubraview_textedit_set(&FE.ec[1].te, path.size < sizeof FE.buf[1] ? path : PROVEN_LIT(""));
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    FE.card.margin = 8.0 * dpi;
    FE.card.edge = 6.0 * dpi;
    FE.card.title_height = 46.0 * dpi;
    FE.card.grip_width = 0.0;
    rubraview_card_open(&FE.card, (double)w, (double)h, fmin((double)w - 24.0 * dpi, 600.0 * dpi), 292.0 * dpi, 0.42, NULL);
    rubraview_pal_window_focus(app->window);
    rubraview_pal_window_text_input(app->window, true);
}

static void favedit_commit(app_state_t *app) {
    if (!FE.open) return;
    if (FE.comp[0]) {
        editbox_text(&FE.ec[FE.field], proven_u8str_view_from_cstr(FE.comp), true);
        FE.comp[0] = '\0';
    }
    proven_u8str_view_t name = app_keep(app, rubraview_textedit_text(&FE.ec[0].te));
    proven_u8str_view_t raw_path = rubraview_textedit_text(&FE.ec[1].te);
    while (raw_path.size > 0 && (raw_path.ptr[0] == ' ' || raw_path.ptr[0] == '\t')) { raw_path.ptr++; raw_path.size--; }
    while (raw_path.size > 0 && (raw_path.ptr[raw_path.size - 1] == ' ' || raw_path.ptr[raw_path.size - 1] == '\t')) raw_path.size--;
    if (raw_path.size == 0) { osd_say(app, TU8("enter a path")); FE.field = 1; return; }
    proven_u8str_view_t path = rubraview_path_normalize_win(app->arena, app_keep(app, raw_path));
    /* found by the path it had when the box opened: its row may be another's now */
    rubraview_favorites_result_t r = favorites_change(app, &(rubraview_favorites_change_t){ .what = RUBRAVIEW_FAVORITES_EDIT, .path = FE.path,
                                                                                            .to = path, .name = name });
    if (app->favwin.open) favwin_build(app);
    if (r == RUBRAVIEW_FAVORITES_REFUSED) { osd_say(app, TU8("that path is already a favourite")); FE.field = 1; return; }
    if (r == RUBRAVIEW_FAVORITES_NOT_WRITTEN) { FE.path = path; return; }   /* changed here, not in the file: said; Save tries again */
    favedit_close(app);
    osd_say(app, r == RUBRAVIEW_FAVORITES_GONE ? TU8("that is no longer there") : TU8("favourite updated"));
}

void draw_favedit(app_state_t *app, double win_w, double win_h, double dpi) {
    if (!FE.open) return;
    rubraview_card_fit(&FE.card, win_w, win_h, 360.0 * dpi, 292.0 * dpi);
    rubraview_pal_rect_t c = { FE.card.rect.x, FE.card.rect.y, FE.card.rect.width, FE.card.rect.height };
    double y = draw_card_frame(app, c, T("Edit favourite"),
                               T("Tab switches field  ·  Enter saves  ·  Esc cancels"), FE.card.focused, dpi);
    double pad = 20.0 * dpi;
    double lbl_h = 20.0 * dpi, fld_h = 34.0 * dpi, gap = 8.0 * dpi;
    const char *labels[2] = { T("Name"), T("Path") };
    for (int f = 0; f < 2; ++f) {
        rubraview_pal_render_draw_text(app->renderer, cstr(labels[f]),
                                       (rubraview_pal_rect_t){ c.x + pad, y, c.width - 2.0 * pad, lbl_h },
                                       13.0 * dpi, THEMED(TEXT_DIM, 0xFFB8B8B8u), RUBRAVIEW_TEXT_LEFT);
        y += lbl_h + 2.0 * dpi;
        rubraview_pal_rect_t box = { c.x + pad, y, c.width - 2.0 * pad, fld_h };
        FE.field_box[f] = box;
        bool on = (FE.field == f) && FE.card.focused;
        rubraview_pal_render_fill_rect(app->renderer, box, THEMED(SURFACE_SUNKEN, 0xFF141414u), 3.0);
        rubraview_pal_render_stroke_rect(app->renderer, box, on ? COLOR_TILE_CURRENT : COLOR_BOX_BORDER, on ? 1.5 * dpi : 1.0, 3.0);
        FE.view[f].box = (rubraview_pal_rect_t){ box.x + 8.0 * dpi, box.y + 2.0 * dpi, fmax(1.0, box.width - 16.0 * dpi), fmax(1.0, box.height - 4.0 * dpi) };
        FE.view[f].size = 14.0 * dpi;
        editbox_draw(app->renderer, &FE.ec[f], &FE.view[f],
                     f == FE.field ? proven_u8str_view_from_cstr(FE.comp) : PROVEN_LIT(""),
                     on, COLOR_TEXT, dpi);
        y += fld_h + gap;
    }
    const char *words[2] = { T("Save"), T("Cancel") };
    draw_card_buttons(app, c, words, 2, FE.btn, dpi);
}

bool favedit_press(app_state_t *app, double x, double y, int button, uint32_t modifiers) {
    if (!FE.open) return false;
    if (button == RUBRAVIEW_MOUSE_LEFT) {
        if (pal_rect_has(FE.btn[0], x, y)) { favedit_commit(app); return true; }
        if (pal_rect_has(FE.btn[1], x, y)) { favedit_close(app); return true; }
        for (int f = 0; f < 2; ++f) {
            if (pal_rect_has(FE.field_box[f], x, y)) {
                if (FE.field != f && FE.comp[0]) {
                    editbox_text(&FE.ec[FE.field], proven_u8str_view_from_cstr(FE.comp), true);
                    FE.comp[0] = '\0';
                }
                FE.field = f;
                FE.card.focused = true;
                rubraview_pal_window_text_input(app->window, true);
                (void)editbox_pointer_down(app->renderer, &FE.ec[f], &FE.view[f], x, y, (modifiers & RUBRAVIEW_MOD_SHIFT) != 0);
                FE.dragging = true;
                return true;
            }
        }
    }
    bool on = rubraview_card_press(&FE.card, x, y);
    if (!on) { favedit_close(app); return true; }
    return true;
}

bool favedit_motion(app_state_t *app, double x, double y) {
    if (!FE.open) return false;
    if (FE.dragging) {
        (void)editbox_pointer_move(app->renderer, &FE.ec[FE.field], &FE.view[FE.field], x);
        return true;
    }
    if (FE.card.drag != 0) {
        int32_t w = 0, h = 0;
        rubraview_pal_window_get_size(app->window, &w, &h);
        (void)rubraview_card_motion(&FE.card, x, y, (double)w, (double)h);
        return true;
    }
    return false;
}

bool favedit_release(app_state_t *app) {
    (void)app;
    if (!FE.open) return false;
    bool had = FE.dragging || rubraview_card_release(&FE.card);
    FE.dragging = false;
    return had;
}

bool favedit_key(app_state_t *app, rubraview_key_combo_t combo) {
    if (!FE.open) return false;
    if (key_is(combo, "Escape")) { favedit_close(app); return true; }
    if (key_is(combo, "Enter")) { favedit_commit(app); return true; }
    if (key_is(combo, "Tab")) {
        if (FE.comp[0]) {
            editbox_text(&FE.ec[FE.field], proven_u8str_view_from_cstr(FE.comp), true);
            FE.comp[0] = '\0';
        }
        FE.field ^= 1;
        rubraview_textedit_select_all(&FE.ec[FE.field].te);
        return true;
    }
    (void)editbox_key(app->window, &FE.ec[FE.field], combo, false);
    return true;
}

bool favedit_text(app_state_t *app, const rubraview_window_event_t *event) {
    (void)app;
    if (!FE.open) return false;
    proven_u8str_view_t typed = { .ptr = (const proven_byte_t *)event->text.utf8, .size = event->text.length };
    if (event->kind == RUBRAVIEW_WINDOW_EVENT_TEXT) {
        editbox_text(&FE.ec[FE.field], typed, true);
        FE.comp[0] = '\0';
    } else {
        (void)rubraview_fmt(FE.comp, sizeof FE.comp, "{}", PROVEN_ARG(typed));
    }
    return true;
}

uint64_t favedit_signature(const app_state_t *app) {
    (void)app;
    if (!FE.open) return 0;
    uint64_t h = 1469598103934665603ull;
    h = (h ^ (uint64_t)FE.field) * 1099511628211ull;
    h = (h ^ (uint64_t)FE.index) * 1099511628211ull;
    h = (h ^ (uint64_t)(int64_t)FE.card.rect.x) * 1099511628211ull;
    h = (h ^ (uint64_t)(int64_t)FE.card.rect.y) * 1099511628211ull;
    for (int f = 0; f < 2; ++f) {
        const rubraview_textedit_t *te = &FE.ec[f].te;
        for (size_t i = 0; i < te->len; ++i) h = (h ^ (uint8_t)te->buf[i]) * 1099511628211ull;
        h = (h ^ (uint64_t)te->caret) * 1099511628211ull;
        h = (h ^ (uint64_t)te->anchor) * 1099511628211ull;
    }
    for (size_t i = 0; FE.comp[i]; ++i) h = (h ^ (uint8_t)FE.comp[i]) * 1099511628211ull;
    return h;
}

/* ---- The file list window (owner, 2026-10-08) ----
   "압축파일 내부 파일들 목록들을 볼 수 있고 거기서 이동도 가능하며 프리뷰도
   보여주는 … 모달리스 … 원래 창은 원래대로 계속 보여주고 있고 외부의 창으로
   파일을 제어". A window of its own, owned by the viewer and never in its
   way: the viewer goes on showing its page while this one lists what the
   archive (or the folder, or the playlist) holds. Pointing at a row, or
   moving to it with the arrow keys, shows that picture on the right; a
   click or Enter turns the viewer to it. The preview is decoded by this
   window's own renderer from the same bytes the viewer would read. */


#define FILES_HOVER_REST 0.12   /* seconds the pointer rests on a row before its picture is read */

void files_preview_drop(app_state_t *app) {
    if (app->files_preview) rubraview_pal_texture_destroy(app->files_preview);
    app->files_preview = NULL;
    app->files_preview_page = -1;
    app->files_preview_w = app->files_preview_h = 0;
    app->files_preview_state = FILES_PREVIEW_NONE;
}

void files_close(app_state_t *app) {
    if (!app->files_open) return;
    app->list_filter_in_files = false;   /* 1.25.0 */
    if (app->list_del_ask && app->list_del_in_files) app->list_del_ask = false;   /* RV-403: its question with it, the file kept */
    if (app->chooser.open && app->chooser.where == CHOOSE_IN_FILES) app->chooser.open = false;
    rubraview_pal_window_get_frame(app->files_window, &app->files_frame[0], &app->files_frame[1],
                                   &app->files_frame[2], &app->files_frame[3]);
    files_preview_drop(app);
    if (app->files_renderer) rubraview_pal_render_destroy(app->files_renderer);
    if (app->files_window) rubraview_pal_window_destroy(app->files_window);
    window_block_give(app, &app->files_block);
    app->files_renderer = NULL;
    app->files_window = NULL;
    app->files_open = false;
}

rubraview_rect_t files_part_rect(const app_state_t *app, rubraview_listwin_part_t part) {
    static const rubraview_listwin_part_t BAR[8] = {
        RUBRAVIEW_LISTWIN_ALL, RUBRAVIEW_LISTWIN_ADD, RUBRAVIEW_LISTWIN_URL, RUBRAVIEW_LISTWIN_DEL,
        RUBRAVIEW_LISTWIN_SAVE, RUBRAVIEW_LISTWIN_LOAD, RUBRAVIEW_LISTWIN_PATHS, RUBRAVIEW_LISTWIN_APPLY,
    };
    static const rubraview_listwin_part_t TOOL[5] = {
        RUBRAVIEW_LISTWIN_EXT, RUBRAVIEW_LISTWIN_SHAPE, RUBRAVIEW_LISTWIN_FILTER,
        RUBRAVIEW_LISTWIN_SORT, RUBRAVIEW_LISTWIN_ORDER,
    };
    for (size_t i = 0; i < 8; ++i) if (BAR[i] == part) return app->files_bar_rect[i];
    for (size_t i = 0; i < 5; ++i) if (TOOL[i] == part) return app->files_tool_rect[i];
    return (rubraview_rect_t){0};
}

rubraview_rect_t list_part_rect(const app_state_t *app, const rubraview_listwin_t *lw, rubraview_listwin_part_t part) {
    if (lw == &app->files_list && app->files_wrapped_bar) return files_part_rect(app, part);
    if (part >= RUBRAVIEW_LISTWIN_EXT && part <= RUBRAVIEW_LISTWIN_ORDER) return rubraview_listwin_tool_rect(lw, part);
    return rubraview_listwin_bar_rect(lw, part);
}

rubraview_listwin_part_t list_hit(const app_state_t *app, const rubraview_listwin_t *lw, double x, double y, size_t count, size_t *out_index) {
    if (lw == &app->files_list && app->files_wrapped_bar) {
        if (!lw->open || !rubraview_rect_contains(rubraview_listwin_rect(lw), x, y)) return RUBRAVIEW_LISTWIN_NONE;
        double head = rubraview_listwin_head_height(lw);
        if (y < lw->y + head) {
            if (rubraview_rect_contains(rubraview_listwin_view_rect(lw), x, y)) return RUBRAVIEW_LISTWIN_VIEW;
            static const rubraview_listwin_part_t BAR[8] = {
                RUBRAVIEW_LISTWIN_ALL, RUBRAVIEW_LISTWIN_ADD, RUBRAVIEW_LISTWIN_URL, RUBRAVIEW_LISTWIN_DEL,
                RUBRAVIEW_LISTWIN_SAVE, RUBRAVIEW_LISTWIN_LOAD, RUBRAVIEW_LISTWIN_PATHS, RUBRAVIEW_LISTWIN_APPLY,
            };
            static const rubraview_listwin_part_t TOOL[5] = {
                RUBRAVIEW_LISTWIN_EXT, RUBRAVIEW_LISTWIN_SHAPE, RUBRAVIEW_LISTWIN_FILTER,
                RUBRAVIEW_LISTWIN_SORT, RUBRAVIEW_LISTWIN_ORDER,
            };
            for (size_t i = 0; i < 8; ++i) if (rubraview_rect_contains(app->files_bar_rect[i], x, y)) return BAR[i];
            for (size_t i = 0; i < 5; ++i) if (rubraview_rect_contains(app->files_tool_rect[i], x, y)) return TOOL[i];
            return y < lw->y + app->files_title_h ? RUBRAVIEW_LISTWIN_TITLE : RUBRAVIEW_LISTWIN_BODY;
        }
    }
    return rubraview_listwin_hit(lw, x, y, count, out_index);
}

void files_bar_layout(app_state_t *app) {
    rubraview_listwin_t *lw = &app->files_list;
    double dpi = app->files_window ? rubraview_pal_window_dpi_scale(app->files_window) : 1.0;
    if (dpi <= 0.0) dpi = 1.0;
    double title_h = 30.0 * dpi;
    app->files_title_h = title_h;
    lw->title_height = title_h;
    lw->has_view_toggle = list_has_book_switch(app);
    lw->view_toggle_width = lw->has_view_toggle
        ? list_view_toggle_width(app->files_renderer, title_h * 0.40, dpi, app->book_list_pages)
        : 0.0;
    app->files_wrapped_bar = false;
    proven_sys_mem_set(app->files_bar_rect, 0, sizeof(app->files_bar_rect));
    proven_sys_mem_set(app->files_tool_rect, 0, sizeof(app->files_tool_rect));
    if (!lw->editable || lw->width <= 0.0) {
        lw->bar_height = 28.0 * dpi;
        app->files_head_h = rubraview_listwin_head_height(lw);
        return;
    }
    double small = lw->row_height * 0.5 * place_size(app, PF_LIST);
    double inset = 4.0 * dpi, gap = 3.0 * dpi, gap_y = 3.0 * dpi, bh = 24.0 * dpi, pad = 10.0 * dpi;
    double room = lw->width - 2.0 * inset;
    if (room < 40.0 * dpi) room = 40.0 * dpi;
    char del[40], ext[32], shape[48];
    size_t checked = list_checked_total(app);
    if (checked > 0) rubraview_fmt(del, sizeof(del), T("Del ({})"), PROVEN_ARG((size_t)checked));
    else rubraview_fmt(del, sizeof(del), T("Del"));
    if (app->list_ext_off_n > 0) rubraview_fmt(ext, sizeof(ext), ".ext (-{})", PROVEN_ARG((size_t)app->list_ext_off_n));
    else rubraview_fmt(ext, sizeof(ext), ".ext");
    rubraview_fmt(shape, sizeof(shape), "{} \xE2\x96\xBE", PROVEN_ARG(T("Shape")));
    proven_u8str_view_t blabels[8] = {
        {0}, cstr(T("Add")), cstr(T("URL")), cstr(del), cstr(T("Save")), cstr(T("Load")),
        cstr(list_saves_whole_paths(app) ? T("Abs") : T("Rel")), cstr(T("Edit to all")),
    };
    double bw[8] = {0}, bx[8] = {0};
    uint32_t brow[8] = {0};
    bw[0] = bh;
    for (size_t i = 1; i < 8; ++i) {
        double tw = small * 4.0;
        if (app->files_renderer) (void)rubraview_pal_render_measure_text(app->files_renderer, blabels[i], small, &tw);
        bw[i] = tw + pad;
        if (bw[i] > room) bw[i] = room;
    }
    size_t brows = rubraview_flow_inline(bw, 8, gap, room, brow, bx);
    if (brows == 0) brows = 1;
    double y = title_h + 2.0 * dpi;
    for (size_t i = 0; i < 8; ++i)
        app->files_bar_rect[i] = (rubraview_rect_t){ lw->x + inset + bx[i], y + (double)brow[i] * (bh + gap_y), bw[i], bh };
    y += (double)brows * bh + (double)(brows - 1) * gap_y;
    if (lw->tools) {
        y += 4.0 * dpi;
        bool sort_desc = false;
        (void)list_sort_state(app, false, &sort_desc);
        proven_u8str_view_t tlabels[5] = {
            cstr(ext), cstr(shape), cstr(T("Filter")), cstr(list_sort_label(app)),
            cstr(sort_desc ? "\xE2\x96\xBC" : "\xE2\x96\xB2"),
        };
        double twv[5] = {0}, tx[5] = {0};
        uint32_t trow[5] = {0};
        for (size_t i = 0; i < 5; ++i) {
            double tw = small * 3.0;
            if (app->files_renderer) (void)rubraview_pal_render_measure_text(app->files_renderer, tlabels[i], small, &tw);
            if (i == 2) {
                double min_f = room < 96.0 * dpi ? room : 96.0 * dpi;
                twv[i] = tw + 28.0 * dpi;
                if (twv[i] < min_f) twv[i] = min_f;
            } else if (i == 4) {
                twv[i] = bh > tw + pad ? bh : tw + pad;
            } else {
                twv[i] = tw + pad;
            }
            if (twv[i] > room) twv[i] = room;
        }
        size_t trows = rubraview_flow_inline(twv, 5, gap, room, trow, tx);
        if (trows == 0) trows = 1;
        double last_x = 0.0;
        for (size_t i = 0; i < 5; ++i) if (trow[i] == trow[2]) last_x = tx[i] + twv[i];
        double slack = room - last_x;
        if (slack > 2.0 * dpi) {
            twv[2] += slack;
            for (size_t i = 3; i < 5; ++i) if (trow[i] == trow[2]) tx[i] += slack;
        }
        for (size_t i = 0; i < 5; ++i)
            app->files_tool_rect[i] = (rubraview_rect_t){ lw->x + inset + tx[i], y + (double)trow[i] * (bh + gap_y), twv[i], bh };
        y += (double)trows * bh + (double)(trows - 1) * gap_y;
    }
    double head_h = y + 4.0 * dpi;
    app->files_wrapped_bar = true;
    app->files_head_h = head_h;
    lw->title_height = title_h;
    lw->bar_height = (head_h - title_h) / (lw->tools ? 2.0 : 1.0);
}

void files_layout(app_state_t *app) {
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->files_window, &w, &h);
    app->files_preview_rect = rubraview_filewin_layout(&app->files_list, (double)w, (double)h,
                                                       rubraview_pal_window_dpi_scale(app->files_window));
    app->files_list.editable = list_editable(app);
    app->files_list.sort_only = !app->files_list.editable;
    app->files_list.tools = true;
    files_bar_layout(app);
    app->files_dirty = true;
}

void files_show(app_state_t *app) {
    if (app->files_open) { files_close(app); return; }   /* the same key puts it away */
    if (list_item_count(app) == 0) {
        osd_say(app, TU8("nothing is open to list"));
        return;
    }
    rubraview_window_config_t config = { .title = T("Rubraview files"), .width = 760, .height = 560, .owner = app->window, .hidden = true };
    app->files_window = rubraview_pal_window_create(window_block_take(app, &app->files_block), &config);
    if (!app->files_window) {
        osd_say(app, TU8("the file list could not be opened"));
        return;
    }
    if (app->files_frame[2] > 0 && app->files_frame[3] > 0) {
        rubraview_pal_window_set_frame(app->files_window, app->files_frame[0], app->files_frame[1],
                                       app->files_frame[2], app->files_frame[3]);
    }
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->files_window, &w, &h);
    app->files_renderer = rubraview_pal_render_create(window_block_arena(app, &app->files_block), rubraview_pal_window_native_handle(app->files_window), w, h);
    ui_font_apply_all(app);
    if (!app->files_renderer) {
        rubraview_pal_window_destroy(app->files_window); window_block_give(app, &app->files_block);
        app->files_window = NULL;
        osd_say(app, TU8("the file list could not be drawn"));
        return;
    }
    app->files_open = true;
    app->files_list = (rubraview_listwin_t){0};
    app->files_pages = NULL;                     /* the first frame takes the list as new */
    app->files_selected = app->files_hover = -1;
    app->files_followed = -1;
    app->files_book_page = -1;
    app->files_want = -1;
    files_preview_drop(app);
    rubraview_pal_window_accept_drops(app->files_window, true);   /* RV-117: files dragged in join the list */
    files_layout(app);
    app->files_dirty = true;
    draw_files_window(app);
    rubraview_pal_window_set_visible(app->files_window, true);
}

/* The file whose picture the right side shows: the one pointed at, else the
   one the keys chose, else the one on screen. */
int32_t files_target(const app_state_t *app) {
    if (app->files_hover >= 0) return app->files_hover;
    if (app->files_selected >= 0) return app->files_selected;
    return list_current_item(app);
}

/* Turn the viewer to a file of the list. */
void files_go_to(app_state_t *app, int32_t index) {
    if (index < 0 || (size_t)index >= list_item_count(app)) return;
    if (list_showing_outer(app)) {
        if ((size_t)index != app->book_row) book_jump(app, (size_t)index);
    } else if (index != current_page_index(app)) {
        go_to_spread(app, spread_for_chosen_page(app, index));
        update_precache(app);
    }
    app->files_selected = -1;                    /* the keys start again from the file on screen */
    app->files_dirty = true;
}

/* Read the wanted file's picture, once the pointer has rested on its row.
   A page that costs a long decode to reach (far inside a solid archive) is
   not read for a glance; while the viewer's own far read runs, this waits. */
void files_preview_step(app_state_t *app, double now) {
    if (!app->files_open) return;
    int32_t target = files_target(app);
    if (target != app->files_want) {
        app->files_want = target;
        app->files_want_since = now;
    }
    if (app->files_want == app->files_preview_page) return;
    if (!app->files_want_now && app->files_hover >= 0 && now - app->files_want_since < FILES_HOVER_REST) return;
    if (app->page_job) return;
    app->files_want_now = false;

    int32_t page = app->files_want;
    files_preview_drop(app);
    app->files_preview_page = page;
    app->files_dirty = true;
    if (page < 0 || (size_t)page >= list_item_count(app)) return;
    proven_u8str_view_t path = list_item_path(app, (size_t)page);
    if (is_media_path(path) || is_station_path(path)) { app->files_preview_state = FILES_PREVIEW_MEDIA; return; }
    rubraview_image_load_result_t loaded = {0};
    if (list_showing_outer(app)) {
        if (path_is_book_row(path)) {
            if ((size_t)page != app->book_row) { app->files_preview_state = FILES_PREVIEW_BOOK; return; }
            int32_t cur = current_page_index(app);
            if (cur < 0 || (size_t)cur >= page_count(app)) { app->files_preview_state = FILES_PREVIEW_BOOK; return; }
            if (is_media_path(app->source.pages[cur].path) || page_read_cost(app, (size_t)cur) > PAGE_JOB_MIN_COST) {
                app->files_preview_state = FILES_PREVIEW_BOOK;
                return;
            }
            void *mem = NULL;
            rubraview_page_bytes_t bytes = page_read_owned(&app->source, &app->source_lock, (size_t)cur, &mem);
            if (bytes.ok) {
                loaded = bytes.from_disk
                    ? rubraview_pal_image_load_texture(app->files_renderer, app->source.pages[cur].path, true)
                    : rubraview_pal_image_load_texture_from_memory(app->files_renderer, rubraview_mem_view((const uint8_t*)bytes.data.ptr, bytes.data.size), true);
            }
            rubraview_free(mem);
        } else {
            loaded = rubraview_pal_image_load_texture(app->files_renderer, path, true);
        }
    } else {
        if (path_is_book_row(path)) { app->files_preview_state = FILES_PREVIEW_BOOK; return; }
        if (page_read_cost(app, (size_t)page) > PAGE_JOB_MIN_COST) { app->files_preview_state = FILES_PREVIEW_FAR; return; }
        void *mem = NULL;
        rubraview_page_bytes_t bytes = page_read_owned(&app->source, &app->source_lock, (size_t)page, &mem);
        if (bytes.ok) {
            loaded = bytes.from_disk
                ? rubraview_pal_image_load_texture(app->files_renderer, app->source.pages[page].path, true)
                : rubraview_pal_image_load_texture_from_memory(app->files_renderer, rubraview_mem_view((const uint8_t*)bytes.data.ptr, bytes.data.size), true);
        }
        rubraview_free(mem);
    }
    if (!loaded.ok || !loaded.texture) { app->files_preview_state = FILES_PREVIEW_FAILED; return; }
    app->files_preview = loaded.texture;
    app->files_preview_w = loaded.full_width > 0 ? loaded.full_width : loaded.width;
    app->files_preview_h = loaded.full_height > 0 ? loaded.full_height : loaded.height;
    app->files_preview_state = FILES_PREVIEW_SHOWN;
}

/* "1.2 MB": a size short enough for a row. */
int files_size_text(char *buf, size_t cap, uint64_t bytes) {
    if (bytes < 1024u) return rubraview_fmt(buf, cap, "{} B", PROVEN_ARG((unsigned)bytes));
    if (bytes < 1024u * 1024u) return rubraview_fmt(buf, cap, T("{:.0} KB"), PROVEN_ARG((double)bytes / 1024.0));
    if (bytes < 1024ull * 1024ull * 1024ull) return rubraview_fmt(buf, cap, T("{:.1} MB"), PROVEN_ARG((double)bytes / (1024.0 * 1024.0)));
    return rubraview_fmt(buf, cap, T("{:.2} GB"), PROVEN_ARG((double)bytes / (1024.0 * 1024.0 * 1024.0)));
}

typedef struct {
    rubraview_renderer_t *renderer;
    double                size;
} fit_measure_ctx_t;

static bool fit_measure_renderer_cb(void *ctx, proven_u8str_view_t text, double *out_width) {
    fit_measure_ctx_t *m = (fit_measure_ctx_t *)ctx;
    return rubraview_pal_render_measure_text(m->renderer, text, m->size, out_width);
}

/* As much of `text` as about fits `width` at `size`, cut at a whole
   UTF-8 cluster with "..." (there is no clipping to lean on). */
proven_u8str_view_t files_fit_text(char *buf, size_t cap, proven_u8str_view_t text, double width, double size) {
    return rubraview_utf8_fit_estimate(rubraview_mem_mut(buf, cap), text, width, size);
}

/* Fit proportional text using exact renderer measurement; falls back to files_fit_text without a renderer. */
proven_u8str_view_t fit_text_measured(rubraview_renderer_t *r, char *buf, size_t cap, proven_u8str_view_t text, double width, double size) {
    if (width <= 0.0 || size <= 0.0 || text.size == 0) {
        if (buf && cap > 0) buf[0] = '\0';
        return PROVEN_LIT("");
    }
    if (!r) return files_fit_text(buf, cap, text, width, size);
    fit_measure_ctx_t m = { .renderer = r, .size = size };
    proven_u8str_view_t got = rubraview_utf8_fit_ellipsis(rubraview_mem_mut(buf, cap), text, width, fit_measure_renderer_cb, &m);
    if (!got.ptr) return files_fit_text(buf, cap, text, width, size);
    return got;
}
