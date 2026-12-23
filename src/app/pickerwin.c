/*
 * The open-file screen: its places, bar and tools, thumbnails, filter, picks, and what a pick opens
 * (RV-163, D-197: moved from main.c as it was).
 */
#include "app.h"
#include "rubraview/xmpside.h"
#include "rubraview/archive_job.h"

/* ---- Metro file picker (§3.15.2) ---- */


/* D-110: the picker as Explorer's details view — a row a file, with its
   type, size and date — when Settings > Files asks for it or the picker's
   own button does. */

bool picker_details(const app_state_t *app) {
    return rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_details")) > 0.5;
}

bool picker_folders_first(const app_state_t *app) {
    return rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_folders_first")) > 0.5;
}

/* 1.24.0 (owner, 2026-10-19: "화면 좌우 폭에 따라 가로에 몇개씩 보여주는지가 적절하게"): as many tiles a row
   as are near PICKER_TILE_WIDE wide, at least two. */
int32_t picker_tile_columns(const app_state_t *app) {
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    int32_t n = (int32_t)((double)w / (PICKER_TILE_WIDE * dpi) + 0.5);
    return n < 2 ? 2 : n > 12 ? 12 : n;
}

int32_t picker_columns(const app_state_t *app) {
    return picker_details(app) ? 1 : picker_tile_columns(app);
}

/* A band above the path, the title bar's height, holding nothing to press:
   the floating title bar comes down over it, not over the path (owner,
   2026-10-09). With Windows' own title bar there is none. */
double picker_top(const app_state_t *app) {
    return app->frameless ? app->titlebar.height : 0.0;
}

/* Where the tiles or the rows begin, below the two-row header and — in
   the details view — the columns' names. */
double picker_grid_top(const app_state_t *app, double dpi) {
    return picker_top(app) + (PICKER_HEADER_HEIGHT + PICKER_TOOL_HEIGHT + PICKER_DETAIL_HEAD) * dpi;   /* 1.24.0: the tool row, then the heads */
}

/* A chip in the path or the tool bar, as wide as its label. 1.24.0 (owner, 2026-10-19: narrower, but not
   too small for a finger): its letters counted (a Hangul or a Han one as two), a little room, 44 at least. */
double picker_chip_width(proven_u8str_view_t label, double dpi) {
    double units = 0.0;
    for (size_t i = 0; i < label.size;) {
        unsigned char b = (unsigned char)label.ptr[i];
        size_t n = b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
        uint32_t cp = b < 0x80 ? b : 0;
        if (n == 3 && i + 2 < label.size) cp = ((uint32_t)(b & 0x0F) << 12) | ((uint32_t)(label.ptr[i + 1] & 0x3F) << 6) | (uint32_t)(label.ptr[i + 2] & 0x3F);
        units += cp >= 0x1100 && n >= 3 ? 1.9 : 1.0;
        i += n;
    }
    double w = (units * 7.4 + 22.0) * dpi;
    return w < 44.0 * dpi ? 44.0 * dpi : w;
}

/* RV-317: Right pane of the Favourites popup: Recent, PC, special folders and drives. */
size_t favpop_fav_count(const app_state_t *app) {
    return app->favorites.count;
}

size_t favpop_place_count(const app_state_t *app) {
    return 2 + app->picker_places.count;
}

bool favpop_place_item(const app_state_t *app, size_t index, picker_bar_item_t *out) {
    if (index == 0) {
        *out = (picker_bar_item_t){ TU8("Recent"), PROVEN_LIT(RUBRAVIEW_PICKER_RECENT), false };
        return true;
    }
    if (index == 1) {
        *out = (picker_bar_item_t){ TU8("PC"), PROVEN_LIT(RUBRAVIEW_PICKER_PLACES), false };
        return true;
    }
    size_t pi = index - 2;
    if (pi >= app->picker_places.count) return false;
    *out = (picker_bar_item_t){ rubraview_tr_u8(app->picker_places.entries[pi].name), app->picker_places.entries[pi].path, false };
    return true;
}

/* Can the current folder be starred / unstarred? */
bool picker_can_favorite_current(const app_state_t *app) {
    return !app->picker_in_book && app->picker_dir.size > 0 &&
           !rubraview_picker_is_places(app->picker_dir) && !rubraview_picker_is_recent(app->picker_dir) &&
           !rubraview_picker_is_desktop(app->picker_dir);
}

void osd_say(app_state_t *app, proven_u8str_view_t text);

/* The star pressed, or Ctrl+D: the folder on screen in or out, and the
   file written at once, so a crash later does not lose it. */
bool favorite_toggle_path(app_state_t *app, proven_u8str_view_t path);
void picker_toggle_favorite(app_state_t *app) {
    if (!picker_can_favorite_current(app)) return;
    (void)favorite_toggle_path(app, app->picker_dir);
}

/* RV-395: one change to the favourites, made to favorites.ini as it is now: read again under the lock, the favourite
   found by its path, the change made and written. What another window added since stays. The rows ticked in the
   favourites window keep their ticks, by path. */
rubraview_favorites_result_t favorites_change(app_state_t *app, const rubraview_favorites_change_t *change) {
    proven_u8str_view_t ticked[RUBRAVIEW_FAVORITES_MAX];
    size_t ticks = 0;
    for (size_t i = 0; i < app->favorites.count && i < app->fav_checked_n && i < RUBRAVIEW_FAVORITES_MAX; ++i)
        if (app->fav_checked[i]) ticked[ticks++] = app->favorites.paths[i];
    bool locked = rubraview_pal_config_lock(CONFIG_LOCK_MS);
    favorites_read_locked(app);
    rubraview_favorites_result_t done = rubraview_favorites_apply(&app->favorites, change);
    bool written = done != RUBRAVIEW_FAVORITES_CHANGED || app->favorites_path.size == 0 ||
        rubraview_pal_fs_write_file_atomic(app->favorites_path, rubraview_favorites_serialize(app->arena, &app->favorites));
    if (locked) rubraview_pal_config_unlock();
    for (size_t i = 0; i < RUBRAVIEW_FAVORITES_MAX; ++i) app->fav_checked[i] = false;
    for (size_t t = 0; t < ticks; ++t) {
        size_t at = rubraview_favorites_find(&app->favorites, ticked[t]);
        if (at < app->favorites.count) app->fav_checked[at] = true;
    }
    app->fav_checked_n = app->favorites.count;
    if (!written) { osd_say(app, TU8("could not write favorites.ini")); return RUBRAVIEW_FAVORITES_NOT_WRITTEN; }
    return done;
}

/* favorites.ini as it is now, into memory; the lock is the caller's. One that cannot be read leaves what is known. */
void favorites_read_locked(app_state_t *app) {
    if (app->favorites_path.size == 0) return;
    proven_u8str_view_t text = rubraview_pal_fs_read_file(app->arena, app->favorites_path, 64u * 1024u);
    rubraview_fs_entry_t st;
    if (text.size > 0) app->favorites = rubraview_favorites_parse(app->arena, text);
    else if (rubraview_pal_fs_stat(app->arena, app->favorites_path, &st) && st.size_bytes == 0) app->favorites = (rubraview_favorites_t){ 0 };   /* emptied there, not a failed read */
    for (size_t i = 0; i < app->favorites.count; ++i)
        app->favorites.paths[i] = rubraview_path_normalize_win(app->arena, app->favorites.paths[i]);
}

/* The favourite in row `index` taken out, or moved to the place of row `to`. */
bool favorite_remove_at(app_state_t *app, size_t index) {
    if (index >= app->favorites.count) return false;
    rubraview_favorites_result_t r = favorites_change(app, &(rubraview_favorites_change_t){ .what = RUBRAVIEW_FAVORITES_REMOVE, .path = app->favorites.paths[index] });
    if (r == RUBRAVIEW_FAVORITES_CHANGED) osd_say(app, TU8("removed from favourites"));
    return r != RUBRAVIEW_FAVORITES_NOT_WRITTEN;
}

bool favorite_move_to(app_state_t *app, size_t index, size_t to) {
    if (index >= app->favorites.count || to >= app->favorites.count || index == to) return false;
    return favorites_change(app, &(rubraview_favorites_change_t){ .what = RUBRAVIEW_FAVORITES_MOVE, .path = app->favorites.paths[index],
                                                                  .to = app->favorites.paths[to] }) == RUBRAVIEW_FAVORITES_CHANGED;
}

/* RV-227, D-286: the basket's icon and its arrow side by side at Row 2's right end, as high as its buttons. */
#define PICKER_BASKET_ICON_W 48.0
bool picker_basket_shown(const app_state_t *app) { return app->picker_open && !app->picker_in_book; }

rubraview_pal_rect_t picker_basket_rect(const app_state_t *app, double dpi, double win_w, int part) {
    double y = picker_top(app) + PICKER_HEADER_HEIGHT * dpi + 6.0 * dpi, h = PICKER_TOOL_HEIGHT * dpi - 12.0 * dpi;
    double w = PICKER_BASKET_ICON_W * dpi, gap = 4.0 * dpi;
    rubraview_pal_rect_t r = { win_w - 8.0 * dpi - 2.0 * w - gap, y, 2.0 * w + gap, h };
    if (part == 1) r.width = w;
    if (part == 2) { r.x += w + gap; r.width = w; }
    return r;
}

/* Where Row 2's tool strip stops: before the basket's icons. */
double picker_tools_end(const app_state_t *app, double dpi, double win_w) {
    return picker_basket_shown(app) ? picker_basket_rect(app, dpi, win_w, 0).x - 6.0 * dpi : win_w - 8.0 * dpi;
}

/* R364 (owner, 2026-11-27: "경로편집 버튼을 경로 표시 왼쪽으로 당기고, 아이콘도 그냥 펜 모양으로"): the Edit path button
   is a pen alone, first in the path, right after Back/Up/Forward; its words are the hover hint. */
rubraview_pal_rect_t picker_path_edit_rect(double dpi, double win_w, double top) {
    (void)win_w;
    double crumb_h = PICKER_CRUMB_HEIGHT * dpi;
    return (rubraview_pal_rect_t){ PICKER_CRUMB_START * dpi, top + 6.0 * dpi, PICKER_PATH_EDIT_W * dpi, crumb_h - 12.0 * dpi };
}

static int picker_tool_count(const app_state_t *app) {
    return app->picker_in_book ? PICKER_TOOL_FILTER : PICKER_TOOL_COUNT;
}

static double tool_chip_width(const app_state_t *app, int which, double dpi) {
    char buf[160];
    double w = picker_chip_width(picker_tool_label(app, which, buf, sizeof(buf)), dpi);
    if (which == PICKER_TOOL_ALL || which == PICKER_TOOL_FIT) return 44.0 * dpi;            /* R387: the box alone */
    if (which == PICKER_TOOL_FAVS) return 2.0 * 44.0 * dpi;                                  /* R387: two icon halves */
    if (which == PICKER_TOOL_FIRST) return 2.0 * 44.0 * dpi;                                 /* R387/R423: two compact halves ("Dir" | "File") */
    if (which == PICKER_TOOL_FILTER && app->picker_filter[0]) w += 18.0 * dpi;
    return w;
}

rubraview_hstrip_t picker_crumbs_strip(const app_state_t *app, const rubraview_breadcrumbs_t *crumbs, double dpi, double win_w) {
    double top = picker_top(app);
    rubraview_pal_rect_t edit_r = picker_path_edit_rect(dpi, win_w, top);
    double sx = edit_r.x + edit_r.width + 4.0 * dpi;   /* R364: the crumbs after the pen, to the notices' i at the right */
    double right = picker_info_rect(app, win_w, dpi).x - 6.0 * dpi;
    double sw = fmax(0.0, right - sx);
    double content = 0.0, gap = 4.0 * dpi;
    for (size_t i = 0; i < crumbs->count; ++i) {
        content += picker_chip_width(crumbs->items[i].label, dpi);
        if (i + 1 < crumbs->count) content += gap;
    }
    return rubraview_hstrip_layout(sx, top + 6.0 * dpi, sw, PICKER_CRUMB_HEIGHT * dpi - 12.0 * dpi,
                                   PICKER_STRIP_ARROW_W * dpi, content, app->picker_crumbs_scroll);
}

rubraview_pal_rect_t picker_crumb_rect(const app_state_t *app, const rubraview_breadcrumbs_t *crumbs, size_t index, double dpi, double win_w) {
    if (!crumbs || index >= crumbs->count) return (rubraview_pal_rect_t){ 0 };
    rubraview_hstrip_t s = picker_crumbs_strip(app, crumbs, dpi, win_w);
    double x = s.view_x - s.scroll, gap = 4.0 * dpi;
    for (size_t i = 0; i <= index; ++i) {
        double w = picker_chip_width(crumbs->items[i].label, dpi);
        if (i == index) return (rubraview_pal_rect_t){ x, s.y, w, s.height };
        x += w + gap;
    }
    return (rubraview_pal_rect_t){ 0 };
}

int32_t picker_crumb_at(const app_state_t *app, const rubraview_breadcrumbs_t *crumbs, double x, double y, double dpi, double win_w) {
    if (!app || !crumbs) return -1;
    double top = picker_top(app);
    if (y < top || y >= top + PICKER_CRUMB_HEIGHT * dpi) return -1;
    rubraview_hstrip_t cs = picker_crumbs_strip(app, crumbs, dpi, win_w);
    if (x < cs.view_x || x >= cs.view_x + cs.view_w) return -1;
    for (size_t i = 0; i < crumbs->count; ++i) {
        rubraview_pal_rect_t r = picker_crumb_rect(app, crumbs, i, dpi, win_w);
        if (x >= r.x && x < r.x + r.width) return (int32_t)i;
    }
    return -1;
}

rubraview_hstrip_t picker_tools_strip(const app_state_t *app, double dpi, double win_w) {
    int count = picker_tool_count(app);
    double content = 0.0, gap = 6.0 * dpi;
    for (int i = 0; i < count; ++i) {
        content += tool_chip_width(app, i, dpi);
        if (i + 1 < count) content += gap;
    }
    double sx = 8.0 * dpi;
    double sy = picker_top(app) + PICKER_HEADER_HEIGHT * dpi + 6.0 * dpi;
    double sh = PICKER_TOOL_HEIGHT * dpi - 12.0 * dpi;
    double sw = fmax(0.0, picker_tools_end(app, dpi, win_w) - sx);
    return rubraview_hstrip_layout(sx, sy, sw, sh, PICKER_STRIP_ARROW_W * dpi, content, app->picker_tools_scroll);
}

double picker_strip_scroll(const app_state_t *app, int which, double dpi, double win_w) {
    if (which == 1) {
        rubraview_breadcrumbs_t crumbs = rubraview_picker_breadcrumbs(app->picker_dir);
        return picker_crumbs_strip(app, &crumbs, dpi, win_w).scroll;
    }
    return picker_tools_strip(app, dpi, win_w).scroll;
}

void picker_strip_slide(app_state_t *app, int which, double to, double dpi, double win_w) {
    if (which == 1) {
        rubraview_breadcrumbs_t crumbs = rubraview_picker_breadcrumbs(app->picker_dir);
        app->picker_crumbs_scroll = to;
        app->picker_crumbs_scroll = picker_crumbs_strip(app, &crumbs, dpi, win_w).scroll;
    } else {
        app->picker_tools_scroll = to;
        app->picker_tools_scroll = picker_tools_strip(app, dpi, win_w).scroll;
    }
}

/* A right press on a favourite (owner, 2026-09-30): the rename box with its name, all of it chosen. */
void favorite_rename_begin(app_state_t *app, size_t index) {
    if (index >= app->favorites.count || app->rename_active) return;
    proven_u8str_view_t now = rubraview_favorites_title(&app->favorites, index);
    rename_field_begin(app);
    rubraview_textedit_set(&app->rename_ec.te, now.size < sizeof(app->rename_buffer) ? now : PROVEN_LIT(""));
    rubraview_textedit_select_all(&app->rename_ec.te);
    app->rename_active = true;
    app->rename_favorite = (int32_t)index;
    app->rename_composing_length = 0;
    rubraview_pal_window_text_input(app->window, true);
    osd_say(app, TU8("a name for this favourite; empty gives the folder's name back"));
}

void rename_insert(app_state_t *app, proven_u8str_view_t text);
void rename_end(app_state_t *app);
void favorite_rename_commit(app_state_t *app) {
    rename_insert(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)app->rename_composing, .size = app->rename_composing_length });
    size_t index = (size_t)app->rename_favorite;
    proven_u8str_view_t name = app_keep(app, rubraview_textedit_text(&app->rename_ec.te));
    rename_end(app);
    if (index < app->favorites.count &&
        favorites_change(app, &(rubraview_favorites_change_t){ .what = RUBRAVIEW_FAVORITES_RENAME, .path = app->favorites.paths[index], .name = name }) == RUBRAVIEW_FAVORITES_CHANGED)
        osd_say(app, TU8("favourite renamed"));
}

/* The view asked for and the window as it is now, put into the picker's
   geometry: called before it is drawn, pressed or moved by a key, so a
   window sized since, or the view changed, never leaves it stale. */
void picker_layout(app_state_t *app) {
    int32_t win_w = 0, win_h = 0;
    rubraview_pal_window_get_size(app->window, &win_w, &win_h);
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    app->picker.columns = picker_columns(app);
    app->picker.tile_extent = (picker_details(app) ? PICKER_DETAIL_ROW : PICKER_TILE) * dpi;
    picker_hscroll_to(app, app->picker_hscroll);   /* R393: inside the table */
    app->picker.viewport_extent = (double)win_h - picker_grid_top(app, dpi) - PICKER_ACTION_HEIGHT * dpi - picker_hbar_height(app, dpi);
    rubraview_picker_scroll_by(&app->picker, 0.0);   /* inside what there is to scroll */
}

/* The buttons along the bottom of the picker (owner, 2026-09-23). The
   first three are modes and switches; the rest act on what is picked. */

/* 1.24.0 (owner, 2026-10-19): the bottom holds what acts on the picks; picking and sorting are over the list. */
/* 1.25.0 (owner, 2026-10-20: "우하단에 취소와 열기(또는 맥락에 따라서는 확인) 버튼"): Cancel and Open last, at the right. */

/* Where bottom button slot `index` sits in client coordinates (kept for fixed-slot callers). */
rubraview_pal_rect_t picker_button_rect(double win_w, double win_h, double dpi, int32_t index) {
    double row_h = PICKER_BUTTON_ROW * dpi;
    double top = win_h - PICKER_ACTION_HEIGHT * dpi;
    double gap = 6.0 * dpi;
    double width = (win_w - gap * (PICKER_BOTTOM_COUNT + 1)) / (double)PICKER_BOTTOM_COUNT;
    return (rubraview_pal_rect_t){ gap + (double)index * (width + gap), top + 3.0 * dpi,
                                   width, row_h - 6.0 * dpi };
}

static double bottom_btn_pref_w(const app_state_t *app, picker_button_t b, double dpi) {
    const char *label = b == PICKER_BTN_PLAYLIST ? T("Add to the list")
                      : b == PICKER_BTN_OPEN && app->picker_add_mode ? T("OK")
                      : b == PICKER_BTN_OPEN && choose_mode_on() ? choose_open_word()
                      : rubraview_tr(PICKER_BUTTON_LABEL[b]);
    double w = picker_chip_width(cstr(label), dpi) + 8.0 * dpi;
    if (w < 72.0 * dpi) w = 72.0 * dpi;
    if (w > 128.0 * dpi) w = 128.0 * dpi;
    return w;
}

/* Compact top-toolbar-sized bottom buttons (36*dpi high): action buttons flow from left, Cancel/Open anchored right.
   In choose mode, all 3 buttons anchor at the right so kind/name inputs fill the left space cleanly. */
void picker_bottom_layout(const app_state_t *app, double win_w, double win_h, double dpi,
                          const picker_button_t *shown, int32_t shown_n, rubraview_pal_rect_t *out_rects) {
    if (!out_rects || shown_n <= 0) return;
    double ws[PICKER_BOTTOM_COUNT];
    for (int32_t i = 0; i < shown_n; ++i) ws[i] = bottom_btn_pref_w(app, shown[i], dpi);
    int32_t right_count = choose_mode_on() ? shown_n : (shown_n >= 2 ? 2 : shown_n);
    rubraview_rect_t rects[PICKER_BOTTOM_COUNT];
    rubraview_picker_bottom_rects(win_w, win_h, dpi, ws, shown_n, right_count, rects);
    for (int32_t i = 0; i < shown_n; ++i) {
        out_rects[i] = (rubraview_pal_rect_t){ rects[i].x, rects[i].y, rects[i].width, rects[i].height };
    }
}

/* Row 1 right end: the round notices `i` button, same height as nav/edit buttons (36*dpi). */
rubraview_pal_rect_t picker_info_rect(const app_state_t *app, double win_w, double dpi) {
    double top = picker_top(app);
    double crumb_h = PICKER_CRUMB_HEIGHT * dpi;
    double side = crumb_h - 12.0 * dpi;
    return (rubraview_pal_rect_t){ win_w - 8.0 * dpi - side, top + 6.0 * dpi, side, side };
}

/* D-260 (owner, 2026-11-02: "하단에 압축하기와 압축풀기 등의 버튼들을 상황에 맞게"): the bottom shows what fits the place
   and what is picked (rubraview_picker_bottom_shows), in PICKER_BOTTOM's order; Cancel and Open always. */
int32_t picker_bottom_list(const app_state_t *app, picker_button_t *out) {
    if (choose_mode_on()) return choose_bottom_list(out);   /* RV-314 */
    rubraview_picker_place_t place = { .in_book = app->picker_in_book, .in_archive = picker_in_archive(app), .add_mode = app->picker_add_mode };
    /* R364: the ticked, else the focus; never a menu's one row (the row acts on the ticked when pressed) */
    size_t n_rows = app->picker_listing.count, f = app->picker.focus;
    rubraview_picker_operand_t op = rubraview_picker_operand(app->picker_selected, n_rows, f,
                                                             app->picker_focus_set && f < n_rows && !picker_is_up(app, f), SIZE_MAX);
    for (size_t i = 0; !place.in_archive && i < app->picker_listing.count; ++i) {
        if (!picker_operand_has(app, &op, i)) continue;
        const rubraview_fs_entry_t *e = &app->picker_listing.entries[i];
        place.picked++;
        if (e->is_directory) continue;
        if (rubraview_glob_match_list(e->name, PROVEN_LIT(ARCHIVE_FILTER_ALL))) place.picked_archives++;
        if (picker_viewer_opens(e->name)) place.picked_viewer++;
    }
    bool virtual_list = rubraview_picker_is_places(app->picker_dir) || rubraview_picker_is_recent(app->picker_dir);
    uint32_t shows = rubraview_picker_bottom_shows(&place);
    int32_t n = 0;
    for (int32_t i = 0; i < PICKER_BOTTOM_COUNT; ++i) {
        picker_button_t b = PICKER_BOTTOM[i];
        if (b == PICKER_BTN_RENAME) {
            if (rubraview_picker_can_rename(&place, virtual_list)) out[n++] = b;
            continue;
        }
        uint32_t need = b == PICKER_BTN_PLAYLIST ? RUBRAVIEW_PICKER_SHOW_LIST : b == PICKER_BTN_EXTRACT ? RUBRAVIEW_PICKER_SHOW_EXTRACT
                      : b == PICKER_BTN_COMPRESS ? RUBRAVIEW_PICKER_SHOW_COMPRESS
                      : b == PICKER_BTN_RECYCLE || b == PICKER_BTN_MOVE || b == PICKER_BTN_COPY ? RUBRAVIEW_PICKER_SHOW_FILES : 0;
        if (b == PICKER_BTN_NEWFOLDER) {   /* RV-327: wherever a folder can be made */
            proven_u8str_view_t d = app->picker_dir;
            if (!place.in_book && !place.in_archive && d.size && !rubraview_picker_is_places(d) && !rubraview_picker_is_recent(d) &&
                rubraview_path_unc(d, NULL, NULL) != RUBRAVIEW_UNC_SERVER) out[n++] = b;
            continue;
        }
        if (need == 0 || (shows & need)) out[n++] = b;
    }
    return n;
}

/* The slots keep their width; what acts fills from the left, Cancel and Open stay at the right. */
int32_t picker_bottom_slot(int32_t index, int32_t shown) {
    if (choose_mode_on()) return PICKER_BOTTOM_COUNT - shown + index;   /* RV-314: all three at the right */
    return index >= shown - 2 ? PICKER_BOTTOM_COUNT - (shown - index) : index;
}

/* Refresh, back, up and forward at the path bar's left end (PICKER_NAV_*). */
rubraview_pal_rect_t picker_nav_rect(const app_state_t *app, double dpi, int which) {
    double crumb_h = PICKER_CRUMB_HEIGHT * dpi;
    return (rubraview_pal_rect_t){ (8.0 + (double)which * (PICKER_NAV_W + 4.0)) * dpi, picker_top(app) + 6.0 * dpi,
                                   PICKER_NAV_W * dpi, crumb_h - 12.0 * dpi };
}

/* The tool row over the list: what each compact button is, in order. */

proven_u8str_view_t picker_tool_label(const app_state_t *app, int which, char *buf, size_t cap) {
    int key = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort"))) - 1;
    bool desc = rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort_desc")) > 0.5;
    int n = 0;
    switch (which) {
        case PICKER_TOOL_FAVS:
        case PICKER_TOOL_FIRST:
        case PICKER_TOOL_ALL:
        case PICKER_TOOL_FIT:
            break;   /* signs, or words of their own halves (R387) */
        case PICKER_TOOL_SELECT: {
            const char *word = app->picker.mode == RUBRAVIEW_PICK_INDIVIDUAL ? T("Individual")
                             : app->picker.mode == RUBRAVIEW_PICK_RANGE ? T("Range") : T("Select");
            n = rubraview_fmt(buf, cap, "{} \xE2\x96\xBE", PROVEN_ARG(word));
            break;
        }
        case PICKER_TOOL_SORT: {
            const char *sname = key >= 0 && key < RUBRAVIEW_PICKER_SORT_COUNT
                              ? rubraview_picker_sort_name((rubraview_picker_sort_key_t)key) : T("Sort");
            n = rubraview_fmt(buf, cap, "{} \xE2\x96\xBE", PROVEN_ARG(sname));
            break;
        }
        case PICKER_TOOL_SORT_DIR:
            n = rubraview_fmt(buf, cap, "{}", PROVEN_ARG(desc ? "\xE2\x96\xBC" : "\xE2\x96\xB2"));
            break;
        case PICKER_TOOL_VIEW:
            n = rubraview_fmt(buf, cap, "{} \xE2\x96\xBE", PROVEN_ARG(T("View")));
            break;
        case PICKER_TOOL_FILTER:
            n = app->picker_filter[0] ? rubraview_fmt(buf, cap, T("Filter: {}   \xC3\x97"), PROVEN_ARG(app->picker_filter))
                                      : rubraview_fmt(buf, cap, "{}", PROVEN_ARG(T("Filter")));
            break;
        default: break;
    }
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buf, .size = n > 0 ? (size_t)n : 0 };
}

/* Where Row 2's chip `which` sits in window coordinates (after overflow arrows + strip scroll). */
rubraview_pal_rect_t picker_tool_rect(const app_state_t *app, int which, double dpi) {
    int count = picker_tool_count(app);
    if (which < 0 || which >= count) return (rubraview_pal_rect_t){ 0 };
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    rubraview_hstrip_t s = picker_tools_strip(app, dpi, (double)w);
    double x = s.view_x - s.scroll, gap = 6.0 * dpi;
    for (int i = 0; i <= which; ++i) {
        double cw = tool_chip_width(app, i, dpi);
        if (i == which) return (rubraview_pal_rect_t){ x, s.y, cw, s.height };
        x += cw + gap;
    }
    return (rubraview_pal_rect_t){ 0 };
}

/* R387: the left (0) or right (1) half of a tool made of two, joined as one button. */
rubraview_pal_rect_t picker_tool_half(const app_state_t *app, int which, int half, double dpi) {
    rubraview_pal_rect_t t = picker_tool_rect(app, which, dpi);
    double left = t.width * 0.5;
    if (half == 0) t.width = left;
    else { t.x += left; t.width -= left; }
    return t;
}

/* Lists a directory and orders it the way the viewer orders pages, so
   the picker and the page sequence agree. */
/* ---- D-34: the picker's thumbnails ---- */

void picker_thumbs_free(app_state_t *app) {
    for (size_t i = 0; i < app->picker_thumb_count; ++i) {
        if (app->picker_thumbs[i].texture) rubraview_pal_texture_destroy(app->picker_thumbs[i].texture);
    }
    rubraview_free(app->picker_thumbs);
    app->picker_thumbs = NULL;
    app->picker_thumb_count = 0;
}

/* The tile's inner rectangle, as draw_picker draws it. */
void picker_tile_size(app_state_t *app, double *out_w, double *out_h) {
    int32_t win_w = 0, win_h = 0;
    rubraview_pal_window_get_size(app->window, &win_w, &win_h);
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    *out_w = (double)win_w / (double)picker_tile_columns(app) - 12.0 * dpi;
    if (picker_details(app)) { *out_w = *out_h = (PICKER_DETAIL_ROW - 4.0) * dpi; return; }   /* a small square in the row */
    *out_h = app->picker.tile_extent - 12.0 * dpi;
}

void thumbs_wake(void *context) {
    rubraview_pal_window_wake((rubraview_window_t*)context);
}

/* ---- 1.22.0 (owner, 2026-10-19): the picker's own work — Add from a list, the media picked at once,
   a filter on the names, Ctrl+A, folders picked, a check box on every tile, a right click (one, or many),
   a long press taken as a right click ---- */

bool picker_is_up(const app_state_t *app, size_t index) {
    return index < app->picker_listing.count && app->picker_listing.entries[index].is_directory &&
           proven_u8str_view_eq(app->picker_listing.entries[index].name, PROVEN_LIT(".."));
}

size_t picker_picked_count(const app_state_t *app) {
    size_t n = 0;
    for (size_t i = 0; app->picker_selected && i < app->picker_listing.count; ++i) n += app->picker_selected[i] ? 1u : 0u;
    return n;
}

/* The picker made again over the rows in `picker_listing` and `picker_selected`, as a folder read anew is. */
static void picker_reinstall(app_state_t *app) {
    picker_thumbs_free(app);
    app->picker_generation++;
    if (app->thumbs) rubraview_pal_thumbs_generation(app->thumbs, app->picker_generation);
    size_t n = app->picker_listing.count;
    app->picker_thumbs = (struct picker_thumb *)rubraview_alloc_zero(n ? n : 1, sizeof(*app->picker_thumbs));
    app->picker_thumb_count = app->picker_thumbs ? n : 0;
    int32_t win_w = 0, win_h = 0;
    rubraview_pal_window_get_size(app->window, &win_w, &win_h);
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    rubraview_picker_mode_t mode = app->picker.mode;
    app->picker = rubraview_picker_create(&app->picker_listing, PICKER_TILE * dpi,
                                          (double)win_h - picker_top(app) - (PICKER_HEADER_HEIGHT + PICKER_TOOL_HEIGHT + PICKER_ACTION_HEIGHT) * dpi,
                                          picker_columns(app));
    picker_layout(app);
    app->picker.selected = app->picker_selected;
    rubraview_picker_set_mode(&app->picker, mode);
    for (size_t i = 0; i < n; ++i) {
        if (!app->picker_listing.entries[i].is_directory) { app->picker.focus = i; break; }
    }
    app->picker_focus_set = false;   /* R364: rows anew, nothing chosen yet */
    app->picker_anchor = SIZE_MAX;
    app->picker_span_end = SIZE_MAX;
    picker_alone_forget(app);
}

/* What is picked among the rows shown, written back to the folder's own rows: kept when the filter changes. */
static void picker_filter_sync(app_state_t *app) {
    if (!app->picker_map || !app->picker_full_selected || !app->picker_selected) return;
    for (size_t i = 0; i < app->picker_listing.count; ++i) app->picker_full_selected[app->picker_map[i]] = app->picker_selected[i];
}

static void picker_filter_free(app_state_t *app) {
    rubraview_free(app->picker_filtered); app->picker_filtered = NULL;
    rubraview_free(app->picker_filtered_selected); app->picker_filtered_selected = NULL;
    rubraview_free(app->picker_map); app->picker_map = NULL;
}

/* A folder read: it is the whole of what a filter is taken from; no filter yet. */
void picker_filter_forget(app_state_t *app) {
    picker_filter_free(app);
    app->picker_full = app->picker_listing;
    app->picker_full_selected = app->picker_selected;
    app->picker_filter[0] = '\0';
}

bool name_holds(proven_u8str_view_t name, proven_u8str_view_t part) {
    if (part.size == 0) return true;
    for (size_t i = 0; i + part.size <= name.size; ++i) {
        if (proven_u8str_view_eq_ascii_ci(proven_u8str_view_slice(name, i, part.size), part)) return true;
    }
    return false;
}

/* The rows whose names hold every word of `text` (R392; the case of letters aside); empty: all of them. What
   was picked stays picked, shown or not, and is there again when the filter is cleared. */
void picker_filter_set(app_state_t *app, proven_u8str_view_t text) {
    if (app->picker_in_book || !app->picker_full.entries) return;
    picker_filter_sync(app);
    picker_filter_free(app);
    size_t keep = text.size < sizeof(app->picker_filter) ? text.size : sizeof(app->picker_filter) - 1;
    proven_sys_mem_copy(app->picker_filter, text.ptr, keep);
    app->picker_filter[keep] = '\0';
    if (keep == 0) {
        app->picker_listing = app->picker_full;
        app->picker_selected = app->picker_full_selected;
        picker_reinstall(app);
        return;
    }
    size_t n = app->picker_full.count;
    app->picker_filtered = (rubraview_fs_entry_t *)rubraview_alloc((n ? n : 1) * sizeof(rubraview_fs_entry_t));
    app->picker_filtered_selected = (bool *)rubraview_alloc_zero(n ? n : 1, sizeof(bool));
    app->picker_map = (size_t *)rubraview_alloc((n ? n : 1) * sizeof(size_t));
    if (!app->picker_filtered || !app->picker_filtered_selected || !app->picker_map) {
        picker_filter_free(app);
        app->picker_filter[0] = '\0';
        app->picker_listing = app->picker_full;
        app->picker_selected = app->picker_full_selected;
        picker_reinstall(app);
        return;
    }
    proven_u8str_view_t part = { .ptr = (const proven_byte_t *)app->picker_filter, .size = keep };
    size_t k = 0;
    int32_t stars = 0;
    bool rated = rubraview_rating_filter(part, &stars, &part);   /* RV-333: by rating, a part of the name after it */
    for (size_t i = 0; i < n; ++i) {
        const rubraview_fs_entry_t *e = &app->picker_full.entries[i];
        if ((part.size > 0 && !rubraview_picker_name_holds_words(e->name, part)) || (rated && (e->is_directory || !rubraview_xmpside_carrier(e->name) || !rubraview_rating_passes(rating_of(e->path), stars)))) continue;
        app->picker_filtered[k] = *e;
        app->picker_filtered_selected[k] = app->picker_full_selected ? app->picker_full_selected[i] : false;
        app->picker_map[k] = i;
        k++;
    }
    app->picker_listing = app->picker_full;
    app->picker_listing.entries = app->picker_filtered;
    app->picker_listing.count = k;
    app->picker_selected = app->picker_filtered_selected;
    picker_reinstall(app);
}

void picker_filter_begin(app_state_t *app) {
    if (!app->picker_open || app->picker_in_book) return;
    if (app->rename_active) rename_end(app);
    rename_field_begin(app);
    rubraview_textedit_set(&app->rename_ec.te, cstr(app->picker_filter));
    rubraview_textedit_select_all(&app->rename_ec.te);
    app->rename_active = true;
    app->rename_is_filter = true;
    app->rename_composing_length = 0;
    rubraview_pal_window_text_input(app->window, true);
}

/* Each pass while the filter is typed: the rows follow what is in the box. */
void picker_filter_follow(app_state_t *app) {
    if (!app->picker_open || !app->rename_active || !app->rename_is_filter) return;
    proven_u8str_view_t typed = rubraview_textedit_text(&app->rename_ec.te);
    if (!proven_u8str_view_eq(typed, cstr(app->picker_filter))) picker_filter_set(app, typed);
}

/* RV-317: active Filter: <text> × button has a touch clear hit area on its right. */
bool picker_filter_clear_rect(const app_state_t *app, double dpi, rubraview_pal_rect_t tool_rect, rubraview_pal_rect_t *out) {
    if (!app->picker_filter[0] || app->picker_in_book || tool_rect.width <= 0.0) return false;
    double cw = fmin(34.0 * dpi, tool_rect.width);
    if (out) *out = (rubraview_pal_rect_t){ tool_rect.x + tool_rect.width - cw, tool_rect.y, cw, tool_rect.height };
    return true;
}

/* RV-317: Two-column full-window Favourites + Places popup below the 2-row picker header. */
static double favpop_top(const app_state_t *app, double dpi) {
    return picker_top(app) + (PICKER_HEADER_HEIGHT + PICKER_TOOL_HEIGHT) * dpi;
}

static size_t favpop_max_first(size_t count, size_t vis) {
    return count > vis && vis > 0 ? count - vis : 0;
}

rubraview_rect_t favpop_chip_area(rubraview_favpop_layout_t lo, double dpi) {
    rubraview_rect_t r = lo.left_list;
    double foot = 22.0 * dpi;
    if (r.height > 64.0 * dpi) r.height -= foot;
    return r;
}

size_t favpop_chips_measure(app_state_t *app, rubraview_rect_t list, double dpi,
                            rubraview_favchip_rect_t *out, size_t *out_vis_rows) {
    size_t count = app->favorites.count;
    if (count > RUBRAVIEW_FAVORITES_MAX) count = RUBRAVIEW_FAVORITES_MAX;
    double tw[RUBRAVIEW_FAVORITES_MAX];
    for (size_t i = 0; i < count; ++i) {
        proven_u8str_view_t title = rubraview_favorites_title(&app->favorites, i);
        double w = 0.0;
        if (app->renderer && rubraview_pal_render_measure_text(app->renderer, title, 13.5 * dpi, &w)) {
            tw[i] = w;
        } else {
            tw[i] = fmax(0.0, picker_chip_width(title, dpi) - 22.0 * dpi);
        }
    }
    return rubraview_favpop_chips_layout(list, tw, count, dpi, out, out_vis_rows);
}

static void favpop_clamp(app_state_t *app, double win_w, double win_h, double dpi) {
    rubraview_favpop_layout_t lo = rubraview_favpop_place(favpop_top(app, dpi), win_w, win_h, dpi);
    size_t vis_rows = 1;
    size_t total_rows = favpop_chips_measure(app, favpop_chip_area(lo, dpi), dpi, NULL, &vis_rows);
    size_t max_fav = favpop_max_first(total_rows, vis_rows);
    size_t max_place = favpop_max_first(favpop_place_count(app), lo.right_vis_rows);
    if (app->favpop_fav_first > max_fav) app->favpop_fav_first = max_fav;
    if (app->favpop_place_first > max_place) app->favpop_place_first = max_place;
    if (app->favorites.count == 0) app->favpop_focus = SIZE_MAX;
    else if (app->favpop_focus >= app->favorites.count) app->favpop_focus = app->favorites.count - 1;
}

void favpop_close(app_state_t *app) {
    app->favpop_open = false;
    app->favpop_drag_pane = 0;
    app->favpop_drag_idx = SIZE_MAX;
    app->favpop_drop_idx = SIZE_MAX;
    app->favpop_drag_moved = false;
}

void favpop_toggle(app_state_t *app) {
    app->favpop_open = !app->favpop_open;
    app->favpop_drag_pane = 0;
    app->favpop_drag_idx = SIZE_MAX;
    app->favpop_drop_idx = SIZE_MAX;
    app->favpop_drag_moved = false;
    if (app->favpop_open) {
        favorites_reload(app);   /* R357 */
        app->favpop_focus = app->favorites.count > 0 ? 0 : SIZE_MAX;
        chooser_close(app);
        ctx_close(app);
    }
}

bool favpop_sb(const app_state_t *app, int pane, rubraview_scrollbar_t *sb, double win_w, double win_h, double dpi) {
    if (!app->favpop_open || !app->picker_open) return false;
    rubraview_favpop_layout_t lo = rubraview_favpop_place(favpop_top(app, dpi), win_w, win_h, dpi);
    if (pane == 1) {
        size_t vis_rows = 1;
        size_t total_rows = favpop_chips_measure((app_state_t *)app, favpop_chip_area(lo, dpi), dpi, NULL, &vis_rows);
        size_t maxf = favpop_max_first(total_rows, vis_rows);
        *sb = (rubraview_scrollbar_t){
            .area = { lo.left_sb.x, lo.left_sb.y, lo.left_sb.width, lo.left_sb.height },
            .button = lo.sb_w, .total = (double)total_rows, .shown = (double)vis_rows,
            .first = (double)(app->favpop_fav_first > maxf ? maxf : app->favpop_fav_first),
            .step = 1.0, .min_thumb = 16.0 * dpi,
        };
        return true;
    }
    if (pane == 2) {
        size_t count = favpop_place_count(app);
        size_t maxf = favpop_max_first(count, lo.right_vis_rows);
        *sb = (rubraview_scrollbar_t){
            .area = { lo.right_sb.x, lo.right_sb.y, lo.right_sb.width, lo.right_sb.height },
            .button = lo.sb_w, .total = (double)count, .shown = (double)lo.right_vis_rows,
            .first = (double)(app->favpop_place_first > maxf ? maxf : app->favpop_place_first),
            .step = 1.0, .min_thumb = 16.0 * dpi,
        };
        return true;
    }
    return false;
}

void favpop_sb_to(app_state_t *app, int pane, size_t first, double win_w, double win_h, double dpi) {
    rubraview_favpop_layout_t lo = rubraview_favpop_place(favpop_top(app, dpi), win_w, win_h, dpi);
    if (pane == 1) {
        size_t vis_rows = 1;
        size_t total_rows = favpop_chips_measure(app, favpop_chip_area(lo, dpi), dpi, NULL, &vis_rows);
        size_t maxf = favpop_max_first(total_rows, vis_rows);
        app->favpop_fav_first = first > maxf ? maxf : first;
    } else if (pane == 2) {
        size_t maxf = favpop_max_first(favpop_place_count(app), lo.right_vis_rows);
        app->favpop_place_first = first > maxf ? maxf : first;
    }
}

/* R359: the files the star row's right half would add: those picked, or the one under the focus; none inside an
   archive or a book (not files on disk). Their places in the listing into `out` (may be NULL). */
size_t favpop_picked_files(const app_state_t *app, size_t *out, size_t cap) {
    if (app->picker_in_book || picker_in_archive(app)) return 0;
    size_t n = 0;
    rubraview_picker_operand_t op = picker_operand(app);   /* R364 */
    for (size_t i = 0; i < app->picker_listing.count; ++i) {
        if (!picker_operand_has(app, &op, i) || app->picker_listing.entries[i].is_directory) continue;
        if (out && n < cap) out[n] = i;
        n++;
    }
    size_t f = app->picker.focus;
    if (n == 0 && !op.ticked && op.one == SIZE_MAX && f < app->picker_listing.count && !app->picker_listing.entries[f].is_directory && !picker_is_up(app, f)) {
        if (out && cap) out[0] = f;
        n = 1;
    }
    return n;
}

void favorites_add_picked(app_state_t *app) {
    size_t at[RUBRAVIEW_FAVORITES_MAX];
    size_t n = favpop_picked_files(app, at, RUBRAVIEW_FAVORITES_MAX), added = 0, had = 0;
    if (n == 0) { osd_say(app, TU8("pick some files first")); return; }
    for (size_t k = 0; k < n && k < RUBRAVIEW_FAVORITES_MAX; ++k) {
        proven_u8str_view_t path = app->picker_listing.entries[at[k]].path;
        if (rubraview_favorites_contains(&app->favorites, path)) { had++; continue; }
        if (!favorite_toggle_path(app, path)) break;   /* full: it said so */
        added++;
    }
    char line[120];
    rubraview_fmt(line, sizeof line, T("{} added to favourites, {} there already"), PROVEN_ARG(added), PROVEN_ARG(had));
    if (added + had > 0) osd_say(app, cstr(line));
    if (app->favwin.open) favwin_build(app);
}

static void favpop_activate_fav(app_state_t *app, size_t idx) {
    if (idx >= app->favorites.count) return;
    proven_u8str_view_t path = rubraview_path_normalize_win(app->arena, app_keep(app, app->favorites.paths[idx]));
    favpop_close(app);
    if (rubraview_pal_net_is_remote(path)) {
        /* RV-392 P1e / B5: reach, sign in, stat, and list off the UI thread. */
        picker_open_target_async(app, path, &(picker_after_t){
            .focus = PICKER_FOCUS_TOP,
            .show = PICKER_SHOW_ON,
            .target_mode = PICKER_TARGET_REVEAL_FILE,
            .learn_fav_kind = true,
        });
        return;
    }
    rubraview_fs_entry_t st;
    bool there = rubraview_pal_fs_stat(app->arena, path, &st);
    if (there) favorite_learn_kind(app, path, st.is_directory);   /* R402.2 */
    if (there && !st.is_directory) {
        picker_after_t after = { .focus = PICKER_FOCUS_NAME_CHOSEN, .show = PICKER_SHOW_ON };
        rubraview_fmt(after.text, sizeof after.text, "{}", PROVEN_ARG(rubraview_path_basename(path)));
        picker_navigate_then(app, rubraview_path_dirname(path), &after);
    } else {
        picker_navigate_then(app, path, &(picker_after_t){ .focus = PICKER_FOCUS_TOP, .show = PICKER_SHOW_ON });
    }
}

static void favpop_activate_place(app_state_t *app, size_t idx) {
    picker_bar_item_t item;
    if (!favpop_place_item(app, idx, &item)) return;
    favpop_close(app);
    picker_navigate_then(app, item.path, &(picker_after_t){ .focus = PICKER_FOCUS_TOP });
}

bool favpop_press(app_state_t *app, double x, double y, bool right) {
    if (!app->favpop_open) return false;
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    favpop_clamp(app, (double)w, (double)h, dpi);
    rubraview_favpop_layout_t lo = rubraview_favpop_place(favpop_top(app, dpi), (double)w, (double)h, dpi);
    if (!rubraview_rect_contains(lo.popup, x, y)) return false;

    if (!right && (scrollbar_press(app, RVSB_FAVPOP_LEFT, x, y) || scrollbar_press(app, RVSB_FAVPOP_RIGHT, x, y))) return true;
    /* Left pane uses inline wrapped chips with [Name] [Edit] [Delete] and drag-reorder. */
    rubraview_rect_t chip_area = favpop_chip_area(lo, dpi);
    if (rubraview_rect_contains(chip_area, x, y)) {
        rubraview_favchip_rect_t chips[RUBRAVIEW_FAVORITES_MAX];
        size_t vis_rows = 1;
        size_t count = app->favorites.count < RUBRAVIEW_FAVORITES_MAX ? app->favorites.count : RUBRAVIEW_FAVORITES_MAX;
        (void)favpop_chips_measure(app, chip_area, dpi, chips, &vis_rows);
        double step = rubraview_favpop_chip_row_step(dpi);
        size_t idx = 0;
        rubraview_favchip_part_t part = rubraview_favpop_chips_hit(chip_area, chips, count, app->favpop_fav_first, step, x, y, &idx);
        if (part != RUBRAVIEW_FAVCHIP_NONE && idx < app->favorites.count) app->favpop_focus = idx;
        if (right) {
            if (part != RUBRAVIEW_FAVCHIP_NONE && idx < app->favorites.count) {
                favedit_begin(app, idx);
            }
            return true;
        }
        if (part == RUBRAVIEW_FAVCHIP_DELETE && idx < app->favorites.count) {
            if (favorite_remove_at(app, idx)) {
                favpop_clamp(app, (double)w, (double)h, dpi);
                if (app->favwin.open) favwin_build(app);
            }
            return true;
        }
        if (part == RUBRAVIEW_FAVCHIP_EDIT && idx < app->favorites.count) {
            favedit_begin(app, idx);
            return true;
        }
        if (part == RUBRAVIEW_FAVCHIP_OPEN && idx < app->favorites.count) {
            app->favpop_drag_pane = 1;
            app->favpop_drag_idx = idx;
            app->favpop_drop_idx = idx;
            app->favpop_drag_x0 = x;
            app->favpop_drag_y0 = y;
            app->favpop_drag_cx = x;
            app->favpop_drag_cy = y;
            app->favpop_drag_first0 = app->favpop_fav_first;
            app->favpop_drag_moved = false;
            return true;
        }
        return true;
    }

    size_t idx = 0;
    rubraview_favpop_hit_t hit = rubraview_favpop_hit(&lo, x, y, app->favpop_fav_first, favpop_fav_count(app),
                                                      app->favpop_place_first, favpop_place_count(app), &idx);
    if (right) return true;
    switch (hit) {
        case RUBRAVIEW_FAVPOP_HIT_MANAGE:
            favpop_close(app);
            favwin_toggle(app);
            return true;
        case RUBRAVIEW_FAVPOP_HIT_CLOSE:
            favpop_close(app);
            return true;
        case RUBRAVIEW_FAVPOP_HIT_STAR_TOGGLE:
            picker_toggle_favorite(app);
            favpop_clamp(app, (double)w, (double)h, dpi);
            return true;
        case RUBRAVIEW_FAVPOP_HIT_FILE_STAR:   /* R359 */
            favorites_add_picked(app);
            favpop_clamp(app, (double)w, (double)h, dpi);
            return true;
        case RUBRAVIEW_FAVPOP_HIT_PLACE_ROW:
            app->favpop_drag_pane = 2;
            app->favpop_drag_idx = SIZE_MAX;
            app->favpop_drag_x0 = x;
            app->favpop_drag_y0 = y;
            app->favpop_drag_first0 = app->favpop_place_first;
            app->favpop_drag_moved = false;
            return true;
        default:
            if (rubraview_rect_contains(lo.right_list, x, y)) {
                app->favpop_drag_pane = 2;
                app->favpop_drag_idx = SIZE_MAX;
                app->favpop_drag_x0 = x;
                app->favpop_drag_y0 = y;
                app->favpop_drag_first0 = app->favpop_place_first;
                app->favpop_drag_moved = false;
            }
            return true;
    }
}

bool favpop_motion(app_state_t *app, double x, double y) {
    if (!app->favpop_open || app->favpop_drag_pane == 0) return false;
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    rubraview_favpop_layout_t lo = rubraview_favpop_place(favpop_top(app, dpi), (double)w, (double)h, dpi);
    if (app->favpop_drag_pane == 1 && app->favpop_drag_idx < app->favorites.count) {
        double dx = x - app->favpop_drag_x0, dy = y - app->favpop_drag_y0;
        if (dx * dx + dy * dy >= (8.0 * dpi) * (8.0 * dpi)) app->favpop_drag_moved = true;
        app->favpop_drag_cx = x;
        app->favpop_drag_cy = y;
        if (app->favpop_drag_moved) {
            rubraview_favchip_rect_t chips[RUBRAVIEW_FAVORITES_MAX];
            size_t vis_rows = 1;
            size_t count = app->favorites.count < RUBRAVIEW_FAVORITES_MAX ? app->favorites.count : RUBRAVIEW_FAVORITES_MAX;
            rubraview_rect_t chip_area = favpop_chip_area(lo, dpi);
            (void)favpop_chips_measure(app, chip_area, dpi, chips, &vis_rows);
            double step = rubraview_favpop_chip_row_step(dpi);
            app->favpop_drop_idx = rubraview_favpop_chips_drop_index(chip_area, chips, count, app->favpop_fav_first, step, x, y);
        }
        return true;
    }
    double step = lo.row_h + lo.row_gap;
    double dy = y - app->favpop_drag_y0;
    if (fabs(dy) >= 8.0 * dpi) app->favpop_drag_moved = true;
    if (app->favpop_drag_moved && step > 0.0) {
        int64_t delta = (int64_t)llround(-dy / step);
        int64_t target = (int64_t)app->favpop_drag_first0 + delta;
        favpop_sb_to(app, app->favpop_drag_pane, target < 0 ? 0 : (size_t)target, (double)w, (double)h, dpi);
    }
    return true;
}

bool favpop_release(app_state_t *app) {
    if (app->favpop_drag_pane == 0) return false;
    int pane = app->favpop_drag_pane;
    bool moved = app->favpop_drag_moved;
    size_t drag_idx = app->favpop_drag_idx;
    size_t drop_idx = app->favpop_drop_idx;
    double x0 = app->favpop_drag_x0, y0 = app->favpop_drag_y0;
    app->favpop_drag_pane = 0;
    app->favpop_drag_idx = SIZE_MAX;
    app->favpop_drop_idx = SIZE_MAX;
    app->favpop_drag_moved = false;
    if (app->favpop_open && pane == 1 && drag_idx < app->favorites.count) {
        if (moved) {
            if (favorite_move_to(app, drag_idx, drop_idx) && app->favwin.open) favwin_build(app);
        } else {
            favpop_activate_fav(app, drag_idx);
        }
        return true;
    }
    if (!moved && app->favpop_open) {
        int32_t w = 0, h = 0;
        rubraview_pal_window_get_size(app->window, &w, &h);
        double dpi = rubraview_pal_window_dpi_scale(app->window);
        favpop_clamp(app, (double)w, (double)h, dpi);
        rubraview_favpop_layout_t lo = rubraview_favpop_place(favpop_top(app, dpi), (double)w, (double)h, dpi);
        size_t idx = 0;
        rubraview_favpop_hit_t hit = rubraview_favpop_hit(&lo, x0, y0, app->favpop_fav_first, favpop_fav_count(app),
                                                          app->favpop_place_first, favpop_place_count(app), &idx);
        if (hit == RUBRAVIEW_FAVPOP_HIT_PLACE_ROW) favpop_activate_place(app, idx);
    }
    return true;
}

bool favpop_wheel(app_state_t *app, double x, double y, double notches) {
    if (!app->favpop_open) return false;
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    favpop_clamp(app, (double)w, (double)h, dpi);
    rubraview_favpop_layout_t lo = rubraview_favpop_place(favpop_top(app, dpi), (double)w, (double)h, dpi);
    if (!rubraview_rect_contains(lo.popup, x, y)) return false;
    int pane = rubraview_rect_contains(lo.left_pane, x, y) ? 1 : 2;
    size_t cur = pane == 1 ? app->favpop_fav_first : app->favpop_place_first;
    int64_t next = (int64_t)cur + (notches > 0.0 ? -3 : 3);
    favpop_sb_to(app, pane, next < 0 ? 0 : (size_t)next, (double)w, (double)h, dpi);
    return true;
}

static void favpop_reveal_focus(app_state_t *app, const rubraview_favchip_rect_t *chips, size_t count, size_t vis_rows) {
    if (app->favpop_focus >= count || vis_rows == 0) return;
    size_t row = (size_t)chips[app->favpop_focus].row;
    if (row < app->favpop_fav_first) app->favpop_fav_first = row;
    else if (row >= app->favpop_fav_first + vis_rows) app->favpop_fav_first = row - vis_rows + 1;
}

bool favpop_key(app_state_t *app, rubraview_key_combo_t combo) {
    if (!app->favpop_open) return false;
    if (proven_u8str_view_eq(combo.key_name, PROVEN_LIT("Escape")) && combo.modifiers == 0) {
        favpop_close(app);
        return true;
    }
    size_t count = app->favorites.count < RUBRAVIEW_FAVORITES_MAX ? app->favorites.count : RUBRAVIEW_FAVORITES_MAX;
    if (count == 0) return true;
    if (app->favpop_focus >= count) app->favpop_focus = 0;

    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    rubraview_favpop_layout_t lo = rubraview_favpop_place(favpop_top(app, dpi), (double)w, (double)h, dpi);
    rubraview_rect_t chip_area = favpop_chip_area(lo, dpi);
    rubraview_favchip_rect_t chips[RUBRAVIEW_FAVORITES_MAX];
    size_t vis_rows = 1;
    (void)favpop_chips_measure(app, chip_area, dpi, chips, &vis_rows);

    bool alt = (combo.modifiers & RUBRAVIEW_MOD_ALT) != 0;
    bool no_mod = combo.modifiers == 0;
    int dx = proven_u8str_view_eq(combo.key_name, PROVEN_LIT("Left")) ? -1
           : proven_u8str_view_eq(combo.key_name, PROVEN_LIT("Right")) ? 1 : 0;
    int dy = proven_u8str_view_eq(combo.key_name, PROVEN_LIT("Up")) ? -1
           : proven_u8str_view_eq(combo.key_name, PROVEN_LIT("Down")) ? 1 : 0;
    if (dx != 0 || dy != 0) {
        size_t next = rubraview_favpop_chips_nav(chips, count, app->favpop_focus, dx, dy);
        if (alt && !(combo.modifiers & (RUBRAVIEW_MOD_CTRL | RUBRAVIEW_MOD_SHIFT))) {
            proven_u8str_view_t moved = app->favpop_focus < app->favorites.count ? app->favorites.paths[app->favpop_focus] : PROVEN_LIT("");
            if (next < count && favorite_move_to(app, app->favpop_focus, next)) {
                app->favpop_focus = rubraview_favorites_find(&app->favorites, moved);
                count = app->favorites.count < RUBRAVIEW_FAVORITES_MAX ? app->favorites.count : RUBRAVIEW_FAVORITES_MAX;
                if (app->favwin.open) favwin_build(app);
                (void)favpop_chips_measure(app, chip_area, dpi, chips, &vis_rows);
                favpop_reveal_focus(app, chips, count, vis_rows);
            }
        } else if (no_mod) {
            app->favpop_focus = next;
            favpop_reveal_focus(app, chips, count, vis_rows);
        }
        return true;
    }
    if (no_mod && proven_u8str_view_eq(combo.key_name, PROVEN_LIT("Enter"))) {
        favpop_activate_fav(app, app->favpop_focus);
        return true;
    }
    if (no_mod && proven_u8str_view_eq(combo.key_name, PROVEN_LIT("F2"))) {
        favedit_begin(app, app->favpop_focus);
        return true;
    }
    if (no_mod && proven_u8str_view_eq(combo.key_name, PROVEN_LIT("Delete"))) {
        if (favorite_remove_at(app, app->favpop_focus)) {
            favpop_clamp(app, (double)w, (double)h, dpi);
            if (app->favwin.open) favwin_build(app);
        }
        return true;
    }
    return true;
}

/* RV-213 (owner, 2026-10-31: "더블클릭하면 해당 파일 열기 또는 폴더 열기"): a click on tile `index` is its first (1) or,
   quickly on the same one, its second (2); 0 when the first went into a folder and this one is not for what is there. */
int picker_taps(app_state_t *app, size_t index) {
    double now = rubraview_pal_time_now_seconds();
    if (app->picker_tap_generation != app->picker_generation && now - app->picker_tap_at < PICKER_DOUBLE_TAP) {
        app->picker_tap_at = 0.0;
        return 0;
    }
    bool twice = index == app->picker_tap_index && app->picker_tap_generation == app->picker_generation &&
                 now - app->picker_tap_at < PICKER_DOUBLE_TAP;
    app->picker_tap_at = twice ? 0.0 : now;
    app->picker_tap_index = index;
    app->picker_tap_generation = app->picker_generation;
    return twice ? 2 : 1;
}

/* R364 (D-410, owner, 2026-11-27: "파일/폴더 포커싱과 체크박스는 서로 별개"): a click moves the focus and leaves the
   check boxes as they are; the actions act on the ticked rows, or — none ticked — on the focus (D-286's "one click
   picks it alone" is gone). */
rubraview_picker_operand_t picker_operand(const app_state_t *app) {
    size_t n = app->picker_listing.count, f = app->picker.focus;
    bool usable = app->picker_focus_set && f < n && !picker_is_up(app, f);
    size_t alone = app->picker_alone < n && !picker_is_up(app, app->picker_alone) ? app->picker_alone : SIZE_MAX;
    return rubraview_picker_operand(app->picker_selected, n, f, usable, alone);
}

bool picker_operand_has(const app_state_t *app, const rubraview_picker_operand_t *op, size_t index) {
    return rubraview_picker_operand_has(op, app->picker_selected, app->picker_listing.count, index) && !picker_is_up(app, index);
}

size_t picker_operand_count(const app_state_t *app) {
    rubraview_picker_operand_t op = picker_operand(app);
    size_t n = 0;
    for (size_t i = 0; i < app->picker_listing.count; ++i) n += picker_operand_has(app, &op, i) ? 1u : 0u;
    return n;
}

/* A right click or a drag on a row not ticked, or a file key with none ticked: that row alone, the ticks kept. */
void picker_act_alone(app_state_t *app, size_t index) {
    if (index >= app->picker_listing.count || picker_is_up(app, index)) return;
    app->picker.focus = index;
    app->picker_focus_set = true;
    app->picker_alone = index;
}

void picker_alone_forget(app_state_t *app) {
    app->picker_alone = SIZE_MAX;
}

/* RV-263 (D-304 follow-up): the file keys on the open-file screen act on what is picked there, or — nothing picked —
   on the tile with the focus (picked for it, so the screen shows what they act on): Delete as the Recycle button
   (pressed twice), rename in the rename box, copy / move to a folder as their buttons. Never on what is behind. */
void picker_rename_begin(app_state_t *app) {
    picker_alone_forget(app);
    rubraview_picker_operand_t op = picker_operand(app);
    if (op.ticked && picker_picked_count(app) > 1) {
        osd_say(app, TU8("pick one item to rename"));
        return;
    }
    size_t target = SIZE_MAX;
    for (size_t i = 0; i < app->picker_listing.count; ++i) {
        if (picker_operand_has(app, &op, i)) { target = i; break; }
    }
    if (target == SIZE_MAX && app->picker.focus < app->picker_listing.count && !picker_is_up(app, app->picker.focus)) {
        target = app->picker.focus;
    }
    if (target < app->picker_listing.count && !picker_is_up(app, target)) {
        rename_picker_begin(app, target);
    }
}

bool picker_file_key(app_state_t *app, proven_u8str_view_t action) {
    bool del = proven_u8str_view_eq(action, PROVEN_LIT("delete_file")), ren = proven_u8str_view_eq(action, PROVEN_LIT("rename_file"));
    bool cpy = proven_u8str_view_eq(action, PROVEN_LIT("copy_to_folder")), mov = proven_u8str_view_eq(action, PROVEN_LIT("move_to_folder"));
    if (!del && !ren && !cpy && !mov) return false;
    if (ren) {
        picker_rename_begin(app);
        return true;
    }
    picker_alone_forget(app);   /* R364: a key acts on the ticked, or on the focus when none is */
    size_t focus = app->picker.focus;
    bool on_tile = focus < app->picker_listing.count && !picker_is_up(app, focus) && !rubraview_picker_is_places(app->picker_dir);
    if (picker_picked_count(app) == 0 && on_tile) picker_act_alone(app, focus);   /* none ticked: the focus, as before */
    picker_button(app, del ? PICKER_BTN_RECYCLE : mov ? PICKER_BTN_MOVE : PICKER_BTN_COPY);
    return true;
}

/* A tile's check box: its top left corner (a row's left end in the details view). */
rubraview_pal_rect_t picker_check_rect(const app_state_t *app, size_t index, double win_w, double dpi) {
    double header_h = picker_grid_top(app, dpi);
    double cell = app->picker.tile_extent;
    double side = 20.0 * dpi;
    if (picker_details(app)) {
        double y = header_h + (double)index * cell - app->picker.scroll_offset;
        return (rubraview_pal_rect_t){ 6.0 * dpi - app->picker_hscroll, y + (cell - side) * 0.5, side, side };
    }
    size_t columns = (size_t)picker_tile_columns(app);
    double cell_w = win_w / (double)columns;
    size_t row = index / columns, column = index % columns;
    double x = (double)column * cell_w, y = header_h + (double)row * cell - app->picker.scroll_offset;
    return (rubraview_pal_rect_t){ x + 12.0 * dpi, y + 12.0 * dpi, side, side };
}

void draw_picker_check(app_state_t *app, size_t index, double win_w, double dpi) {
    if (app->picker_in_book || picker_is_up(app, index)) return;
    rubraview_pal_rect_t box = picker_check_rect(app, index, win_w, dpi);
    bool on = app->picker_selected && app->picker_selected[index];
    rubraview_pal_render_fill_rect(app->renderer, box, on ? THEMED(ACCENT, 0xFF2E7BD6u) : THEMED(SURFACE_SUNKEN, 0xB0101010u), 3.0 * dpi);
    rubraview_pal_render_stroke_rect(app->renderer, box, on ? THEMED(TEXT, 0xFFFFFFFFu) : THEMED(TEXT, 0xC0FFFFFFu), 1.5 * dpi, 3.0 * dpi);
    if (on) rubraview_pal_render_draw_text(app->renderer, PROVEN_LIT("\xE2\x9C\x93"), box, box.height * 0.8, THEMED(TEXT_ON_ACCENT, 0xFFFFFFFFu), RUBRAVIEW_TEXT_CENTER);
}

/* Every row (folders too, not `..`) picked, or, when all are, none. */
void picker_select_everything(app_state_t *app) {
    if (!app->picker_selected || app->picker_in_book) return;
    bool all = true;
    size_t rows = 0;
    for (size_t i = 0; i < app->picker_listing.count; ++i) {
        if (picker_is_up(app, i)) continue;
        rows++;
        if (!app->picker_selected[i]) all = false;
    }
    for (size_t i = 0; i < app->picker_listing.count; ++i) app->picker_selected[i] = !all && !picker_is_up(app, i);
    app->picker_anchor = SIZE_MAX;
    app->picker_span_end = SIZE_MAX;
    picker_alone_forget(app);   /* R364: the ticks are what is acted on now */
    char line[64];
    int k = all ? rubraview_fmt(line, sizeof(line), "{}", PROVEN_ARG(T("nothing picked"))) : rubraview_fmt(line, sizeof(line), T("{} picked"), PROVEN_ARG((size_t)rows));
    if (k > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)k });
}

/* The pictures, films, songs and text files here picked at once; again, let go (owner: "누를 때마다 토글"). */
static void picker_select_media(app_state_t *app) {
    if (!app->picker_selected || app->picker_in_book) return;
    char kinds_buf[1024];
    const char *const KINDS = (const char * const)kinds_with_text(kinds_buf, sizeof(kinds_buf), IMAGE_FILTER ";" MEDIA_FILTER).ptr;
    size_t found = 0, on = 0;
    for (size_t i = 0; i < app->picker_listing.count; ++i) {
        const rubraview_fs_entry_t *e = &app->picker_listing.entries[i];
        if (e->is_directory || !rubraview_glob_match_list(e->name, cstr(KINDS))) continue;
        found++;
        on += app->picker_selected[i] ? 1u : 0u;
    }
    if (found == 0) { osd_say(app, TU8("no pictures, films, music or text here")); return; }
    bool pick = on < found;
    for (size_t i = 0; i < app->picker_listing.count; ++i) {
        const rubraview_fs_entry_t *e = &app->picker_listing.entries[i];
        if (!e->is_directory && rubraview_glob_match_list(e->name, cstr(KINDS))) app->picker_selected[i] = pick;
    }
    picker_alone_forget(app);
    char line[96];
    int k = rubraview_fmt(line, sizeof(line), pick ? T("{} pictures, films, songs and texts picked") : T("{} let go"), PROVEN_ARG((size_t)found));
    if (k > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)k });
}

/* The picked files, and in a picked folder its pictures, films, music and text, joined to the list on screen. */
void picker_add_to_list(app_state_t *app) {
    rubraview_fs_entry_t *entries = NULL;
    size_t n = picker_picked_entries(app, &entries);
    if (n == 0) { osd_say(app, TU8("pick some files first")); return; }
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, n, sizeof(proven_u8str_view_t));
    if (!proven_is_ok(res.err)) return;
    proven_u8str_view_t *paths = (proven_u8str_view_t *)(void *)res.value.ptr;
    size_t count = 0;
    for (size_t i = 0; i < n; ++i) {   /* D-258: what the viewer does not show stays out */
        if (entries[i].is_directory || picker_viewer_opens(entries[i].name)) paths[count++] = app_keep(app, entries[i].path);
    }
    if (count == 0) { osd_say(app, TU8("nothing in them to add")); return; }
    /* RV-392 (R438): a picked folder's own files, read on a thread */
    list_walk_then(app, paths, count, &(list_then_t){ .what = LIST_THEN_PICKED, .shallow = true });
}

/* The whole paths of what is picked, a line each, to the clipboard. */
void picker_copy_paths(app_state_t *app) {
    rubraview_fs_entry_t *entries = NULL;
    size_t n = picker_picked_entries(app, &entries);
    if (n == 0) return;
    size_t len = 0;
    for (size_t i = 0; i < n; ++i) {
        proven_u8str_view_t np = rubraview_path_normalize_win(app->arena, entries[i].path);
        len += np.size + 2u;
    }
    char *text = (char *)rubraview_alloc(len + 1u);
    if (!text) return;
    size_t at = 0;
    for (size_t i = 0; i < n; ++i) {
        proven_u8str_view_t np = rubraview_path_normalize_win(app->arena, entries[i].path);
        proven_sys_mem_copy(text + at, np.ptr, np.size);
        at += np.size;
        if (i + 1 < n) { text[at++] = '\r'; text[at++] = '\n'; }
    }
    bool ok = rubraview_pal_clipboard_set_text(app->window, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)text, .size = at });
    rubraview_free(text);
    osd_say(app, ok ? (n == 1 ? TU8("its whole path is on the clipboard") : TU8("their whole paths are on the clipboard"))
                    : TU8("the clipboard would not take it"));
}

/* A right click (or a long press) on a tile: one thing — that one, picked — or the many picked. */
void picker_context(app_state_t *app, size_t index, double x, double y) {
    if (app->picker_in_book || index >= app->picker_listing.count || picker_is_up(app, index)) return;
    /* R364 (D-410): on a ticked row, the ticked ones; on another, that row alone and the ticks kept */
    bool ticked = app->picker_selected && app->picker_selected[index];
    bool many = ticked && picker_picked_count(app) > 1;
    if (ticked) { app->picker.focus = index; app->picker_focus_set = true; picker_alone_forget(app); }
    else picker_act_alone(app, index);
    ctx_close(app);
    slidepop_close(app);
    if (explorer_shift_click_picker(app, index, x, y)) return;   /* RV-279: Shift, Explorer's classic menu at once */
    const rubraview_toolbox_profile_t *list = rubraview_boxes_context(rubraview_boxes_document(), many ? PROVEN_LIT("pickermany") : PROVEN_LIT("pickerone"));
    if (!list || list->tile_count <= 0) return;
    app->ctx_open = true;
    app->ctx_in_files = false;
    app->ctx_list = list;
    app->ctx_x = x;
    app->ctx_y = y;
    app->picker_ctx_index = index;
    explorer_targets_picker(app, index);   /* RV-279: the registry's verbs of what is picked */
}

/* R398: a row of the browser as text: a file, an entry of the archive listed, or a page of the book being read. */
void picker_open_as_text(app_state_t *app, size_t index) {
    if (index >= app->picker_listing.count || app->picker_listing.entries[index].is_directory) return;
    char rel[RUBRAVIEW_ARCHIVE_PATH];
    if (picker_in_archive(app)) {
        if (picker_archive_rel(app, app->picker_listing.entries[index].path, rel, sizeof rel)) text_open_entry(app, proven_u8str_view_from_cstr(app->picker_arc_path), cstr(rel));
    } else if (app->picker_in_book) {
        size_t page = app->picker_page_of && index >= app->picker_page_skip ? app->picker_page_of[index - app->picker_page_skip] : RUBRAVIEW_PICKER_NOT_A_PAGE;
        if (page == RUBRAVIEW_PICKER_NOT_A_PAGE || page >= page_count(app)) return;
        if (app->source.archive_path.size > 0) text_open_entry(app, app->source.archive_path, app->source.pages[page].name);
        else text_open_any(app, app->source.pages[page].path);
    } else text_open_any(app, app->picker_listing.entries[index].path);
}

/* R398: a right click on a page of the book. */
void picker_context_page(app_state_t *app, size_t index, double x, double y) {
    ctx_close(app);
    slidepop_close(app);
    const rubraview_toolbox_profile_t *list = rubraview_boxes_context(rubraview_boxes_document(), PROVEN_LIT("pickerpage"));
    if (!list || list->tile_count <= 0 || index >= app->picker_listing.count || app->picker_listing.entries[index].is_directory) return;
    app->ctx_open = true;
    app->ctx_in_files = false;
    app->ctx_list = list;
    app->ctx_x = x;
    app->ctx_y = y;
    app->picker_ctx_index = index;
}

/* RV-207: a right click past the tiles, on the folder itself: a new folder in it. */
void picker_context_here(app_state_t *app, double x, double y) {
    if (app->picker_in_book) return;
    ctx_close(app);
    slidepop_close(app);
    if (picker_in_archive(app)) return;   /* R401: no new folder and no paste inside an archive: no list */
    const rubraview_toolbox_profile_t *list = rubraview_boxes_context(rubraview_boxes_document(), PROVEN_LIT("pickerhere"));
    if (!list || list->tile_count <= 0) return;
    app->ctx_open = true;
    app->ctx_in_files = false;
    app->ctx_list = list;
    app->ctx_x = x;
    app->ctx_y = y;
    app->picker_ctx_index = app->picker_listing.count;   /* no tile */
}

void picker_context_crumb(app_state_t *app, proven_u8str_view_t crumb_path, double x, double y) {
    if (!app || crumb_path.size == 0) return;
    (void)rubraview_fmt(app->picker_ctx_crumb, sizeof(app->picker_ctx_crumb), "{}",
                        PROVEN_ARG(rubraview_bytes_view(crumb_path.ptr, (int)crumb_path.size)));
    proven_u8str_view_t disk = PROVEN_LIT("");
    if (!rubraview_picker_is_places(crumb_path) && !rubraview_picker_is_recent(crumb_path)) {
        disk = rubraview_picker_is_desktop(crumb_path) ? rubraview_pal_fs_desktop_dir(app->arena) : crumb_path;
    }
    if (disk.size > 0) {
        (void)rubraview_fmt(app->picker_ctx_disk, sizeof(app->picker_ctx_disk), "{}",
                            PROVEN_ARG(rubraview_bytes_view(disk.ptr, (int)disk.size)));
    } else {
        app->picker_ctx_disk[0] = '\0';
    }
    favpop_close(app);
    ctx_close(app);
    slidepop_close(app);
    if (app->picker_ctx_disk[0] && explorer_shift_click_path(app, cstr(app->picker_ctx_disk), x, y)) return;
    const rubraview_toolbox_profile_t *list = rubraview_boxes_context(rubraview_boxes_document(), PROVEN_LIT("pickercrumb"));
    if (!list || list->tile_count <= 0) return;
    app->ctx_open = true;
    app->ctx_in_files = false;
    app->ctx_list = list;
    app->ctx_x = x;
    app->ctx_y = y;
    app->picker_ctx_index = app->picker_listing.count;
    explorer_targets_path(app, cstr(app->picker_ctx_disk));
}

/* A press held still on a tile is a right click (owner: "손가락 오래 누르는건 우클릭"). */
#define PICKER_HOLD_SECONDS 0.55
/* 1.25.0 (owner, 2026-10-20: "제자리에서 오래 누르고 있을 때도 우클릭과 동일한 동작"): a press on the picture held
   still for a while is a right click there; its release is spent. */
void view_hold_tick(app_state_t *app) {
    if (!app->view_pressed || app->view_dragging || app->picker_open) return;
    if (rubraview_pal_time_now_seconds() - app->view_press_at < PICKER_HOLD_SECONDS) return;
    app->view_pressed = false;
    ctx_open_at(app, app->view_press_x, app->view_press_y);
}

void picker_hold_tick(app_state_t *app) {
    if (!app->picker_hold || !app->picker_open) return;
    if (rubraview_pal_time_now_seconds() - app->picker_hold_at < PICKER_HOLD_SECONDS) return;
    app->picker_hold = false;
    picker_context(app, app->picker_hold_index, app->picker_hold_x, app->picker_hold_y);
}

/* One of the buttons along the bottom was pressed. */
/* 1.23.0 (owner, 2026-10-19: "자체 파일 탐색기에서 열기 버튼이 없어요"): the Open button. One picked, or
   none and the focus on one: that, as a tap opens it (a folder is gone into). Many: their files, as one set. */
#define PICKER_SHELL_OPEN_MAX 20

static void picker_open_picked(app_state_t *app) {
    size_t picked = 0, one = 0;
    rubraview_picker_operand_t op = picker_operand(app);   /* R364 */
    for (size_t i = 0; i < app->picker_listing.count; ++i)
        if (picker_operand_has(app, &op, i)) { if (picked++ == 0) one = i; }
    if (picked == 0) {
        if (app->picker.focus < app->picker_listing.count) picker_activate(app, app->picker.focus);
        else osd_say(app, TU8("pick something to open first"));
        return;
    }
    if (picked == 1) { picker_activate(app, one); return; }
    rubraview_fs_entry_t *entries = NULL;
    size_t n = picker_picked_entries(app, &entries), files = 0, shell = 0, refused = 0, others = 0;
    /* D-268 (owner, 2026-11-03: ".ext 메뉴 정리"): what the viewer does not show goes to its Windows program, as one
       such file opened alone does (D-258), a program run (RV-304); twenty at most */
    for (size_t i = 0; i < n; ++i) {
        if (entries[i].is_directory) continue;
        if (picker_viewer_opens(entries[i].name)) { entries[files++] = entries[i]; continue; }
        if (++others > PICKER_SHELL_OPEN_MAX) continue;
        /* RV-304 (D-369): a program too, each a process of its own */
        if (!rubraview_pal_shell_open_file(entries[i].path, (int)rubraview_shell_launch_kind(entries[i].name))) refused++;
        else shell++;
    }
    char line[160];
    int k = files == 0 ? rubraview_fmt(line, sizeof(line), T("{} opened in their Windows programs"), PROVEN_ARG((size_t)shell))
          : shell == 0 ? rubraview_fmt(line, sizeof(line), T("{} files opened together"), PROVEN_ARG((size_t)files))
                       : rubraview_fmt(line, sizeof(line), T("{} files opened together, {} in their Windows programs"), PROVEN_ARG((size_t)files), PROVEN_ARG((size_t)shell));
    if (k > 0 && (size_t)k < sizeof line && refused > 0)
        k += rubraview_fmt(line + k, sizeof line - (size_t)k, T(";  {} Windows would not open"), PROVEN_ARG((size_t)refused));
    if (k > 0 && (size_t)k < sizeof line && others > PICKER_SHELL_OPEN_MAX)
        k += rubraview_fmt(line + k, sizeof line - (size_t)k, T(";  only the first {} of the others"), PROVEN_ARG((int)PICKER_SHELL_OPEN_MAX));
    if (k >= (int)sizeof line) k = (int)sizeof line - 1;
    if (files == 0) {
        if (others == 0) osd_say(app, TU8("pick some files first"));   /* folders alone */
        else osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = k > 0 ? (size_t)k : 0 });
        return;
    }
    app->picker_open = false;
    open_set_from_entries(app, entries, files, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = k > 0 ? (size_t)k : 0 });
}

void picker_button(app_state_t *app, picker_button_t button) {
    char line[128];
    if (choose_button(app, button)) return;   /* RV-314 */
    /* A page inside a book is not a file: nothing here can pick, move,
       copy or recycle it. */
    if (button == PICKER_BTN_CANCEL) {   /* 1.25.0: what was on screen before, a picture or nothing */
        if (app->rename_active) rename_end(app);
        app->picker_open = false;
        app->picker_add_mode = false;
        return;
    }
    if (button == PICKER_BTN_OPEN && app->picker_add_mode) {   /* OK: what is picked joins the list, and back */
        picker_add_to_list(app);
        app->picker_open = false;
        app->picker_add_mode = false;
        return;
    }
    /* RV-207: inside an archive only what reads it and picks in it; its names are no files of this disk */
    if (picker_in_archive(app)) {
        if (button == PICKER_BTN_OPEN) { if (app->picker.focus < app->picker_listing.count) picker_activate(app, app->picker.focus); return; }
        if (button == PICKER_BTN_EXTRACT) {
            archwork_extract_inside(app, (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("archive"), PROVEN_LIT("extract_mode"))) == 1
                                         ? RUBRAVIEW_EXTRACT_SMART : RUBRAVIEW_EXTRACT_FOLDER, true);   /* RV-240: where, asked */
            return;
        }
        if (button != PICKER_BTN_INDIVIDUAL && button != PICKER_BTN_RANGE && button != PICKER_BTN_SAME_TYPE && button != PICKER_BTN_MEDIA &&
            button != PICKER_BTN_CLEAR && button != PICKER_BTN_VIEW && button != PICKER_BTN_CANCEL) {
            osd_say(app, TU8("inside an archive: extract what you need first"));
            return;
        }
    } else if (button == PICKER_BTN_EXTRACT) {
        archwork_extract(app, (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("archive"), PROVEN_LIT("extract_mode"))) == 1
                              ? RUBRAVIEW_EXTRACT_SMART : RUBRAVIEW_EXTRACT_FOLDER, true);   /* RV-240: where, asked */
        return;
    } else if (button == PICKER_BTN_COMPRESS) {
        archwork_compress_ask(app);
        return;
    }
    if (button == PICKER_BTN_OPEN) { picker_open_picked(app); return; }
    if (button == PICKER_BTN_NEWFOLDER) { picker_new_folder(app); return; }   /* RV-327 */
    if (button == PICKER_BTN_RENAME) {
        picker_rename_begin(app);
        return;
    }
    if (app->picker_in_book && button != PICKER_BTN_CLEAR && button != PICKER_BTN_VIEW) {
        osd_say(app, TU8("inside a book: tap a page to go to it"));
        return;
    }
    switch (button) {
        case PICKER_BTN_INDIVIDUAL:
            rubraview_picker_set_mode(&app->picker, app->picker.mode == RUBRAVIEW_PICK_INDIVIDUAL
                                                    ? RUBRAVIEW_PICK_SINGLE : RUBRAVIEW_PICK_INDIVIDUAL);
            osd_say(app, app->picker.mode == RUBRAVIEW_PICK_INDIVIDUAL
                         ? TU8("tap files to pick them one by one") : TU8("a tap opens again"));
            break;
        case PICKER_BTN_RANGE:
            rubraview_picker_set_mode(&app->picker, app->picker.mode == RUBRAVIEW_PICK_RANGE
                                                    ? RUBRAVIEW_PICK_SINGLE : RUBRAVIEW_PICK_RANGE);
            osd_say(app, app->picker.mode == RUBRAVIEW_PICK_RANGE
                         ? TU8("tap two files: everything between them turns over") : TU8("a tap opens again"));
            break;
        case PICKER_BTN_SAME_TYPE: {
            proven_u8str_view_t ext = picker_focus_extension(app);
            if (ext.size == 0) { osd_say(app, TU8("put the focus on a file first")); break; }
            if (app->picker.mode == RUBRAVIEW_PICK_SINGLE) {
                rubraview_picker_set_mode(&app->picker, RUBRAVIEW_PICK_INDIVIDUAL);
            }
            size_t n = rubraview_picker_select_extension(&app->picker, ext, true);
            int written = rubraview_fmt(line, sizeof(line), T("{} {} file(s) picked"), PROVEN_ARG((size_t)n), PROVEN_ARG(rubraview_bytes_view(ext.ptr, (int)ext.size)));
            if (written > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)written });
            break;
        }
        case PICKER_BTN_MEDIA:
            picker_select_media(app);
            break;
        case PICKER_BTN_EXTENSION:
            rename_extension_begin(app);
            break;
        case PICKER_BTN_PLAYLIST:
            picker_add_to_list(app);   /* 1.24.0 (owner, 2026-10-19): "재생목록에 추가"; a playlist file is on the right click */
            break;
        case PICKER_BTN_RECYCLE:
            picker_recycle(app);
            break;
        case PICKER_BTN_MOVE:
        case PICKER_BTN_COPY:
            /* No numbered folder yet: straight to the box, where any folder is typed or made. */
            if (!curation_has_numbers(app)) { target_begin(app, button == PICKER_BTN_MOVE, true); break; }
            app->picker_pending = (int32_t)button;
            app->picker_has_pending = true;
            osd_say(app, button == PICKER_BTN_MOVE ? TU8("press 1-9 for the folder to move them to, or 0 for another folder")
                                                   : TU8("press 1-9 for the folder to copy them to, or 0 for another folder"));
            break;
        case PICKER_BTN_CLEAR:
            /* one button for both (owner, 2026-10-16): Select all until all are, then Deselect all */
            app->picker_has_pending = false;
            rubraview_confirm_clear(&app->picker_confirm);
            if (rubraview_picker_all_selected(&app->picker)) {
                rubraview_picker_clear_selection(&app->picker);
                osd_say(app, TU8("nothing picked"));
            } else {
                if (app->picker.mode == RUBRAVIEW_PICK_SINGLE) rubraview_picker_set_mode(&app->picker, RUBRAVIEW_PICK_INDIVIDUAL);
                char line[48];
                int k = rubraview_fmt(line, sizeof(line), T("{} files picked"), PROVEN_ARG((size_t)(rubraview_picker_select_all(&app->picker))));
                if (k > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)k });
            }
            break;
        case PICKER_BTN_VIEW: {
            bool details = !picker_details(app);
            rubraview_settings_set(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_details"), details ? 1.0 : 0.0);
            picker_layout(app);
            rubraview_picker_reveal_focus(&app->picker);
            /* The pictures are asked for again at the new shape. */
            for (size_t i = 0; i < app->picker_thumb_count; ++i) {
                if (app->picker_thumbs[i].texture) rubraview_pal_texture_destroy(app->picker_thumbs[i].texture);
                app->picker_thumbs[i] = (struct picker_thumb){0};
            }
            app->picker_generation++;
            if (app->thumbs) rubraview_pal_thumbs_generation(app->thumbs, app->picker_generation);
            osd_say(app, details ? TU8("details: a row a file") : TU8("tiles"));
            break;
        }
        default:
            break;
    }
}

void picker_open(app_state_t *app) {
    proven_u8str_view_t dir = app->picker_dir;
    if (dir.size == 0) {
        /* Nothing open: the PC page, not the folder the viewer happened
           to be started in (owner, 2026-09-28). */
        dir = app->source_dir.size > 0 ? app->source_dir : PROVEN_LIT(RUBRAVIEW_PICKER_PLACES);
        /* RV-207: nothing open either, the folder it was left in last time (layout.ini) */
        if (app->source_dir.size == 0 && app->picker_last.size > 0) dir = app->picker_last;
    }
    /* Reading a book: the picker opens inside it, at the page's own folder,
       on the page (owner, 2026-09-28). */
    int32_t reading = current_page_index(app);
    if (app->source.kind != RUBRAVIEW_PAGE_SOURCE_FOLDER && app->source.archive_path.size > 0 && reading >= 0 &&
        (app->picker_dir.size == 0 || !rubraview_picker_inside_archive(app->picker_dir, app->source.archive_path, NULL))) {
        proven_u8str_view_t folder = rubraview_path_dirname(app->source.pages[reading].name);
        dir = folder.size > 0 ? rubraview_path_join(app->arena, app->source.archive_path, folder) : app->source.archive_path;
    }
    if (app->picker_places.count == 0) app->picker_places = rubraview_pal_fs_list_places(app->arena);
    picker_navigate_then(app, dir, &(picker_after_t){ .focus = PICKER_FOCUS_BOOK_PAGE, .show = PICKER_SHOW_ON, .page = reading,
                                                      .add_mode = app->picker_open_adding });
    app->picker_open_adding = false;
}

/* RV-207: into an archive, its whole tree listed as folders and files, without reading it (owner: "압축파일 열기";
   right-click Look inside, or Shift+Enter). A picture or a film in it opens the book there. */
bool picker_enter_archive(app_state_t *app, proven_u8str_view_t path) {
    char *p = rubraview_alloc(path.size + 1);
    rubraview_archive_index_t *ix = rubraview_alloc_zero(1, sizeof *ix);
    if (!p || !ix) { rubraview_free(p); rubraview_free(ix); return false; }
    proven_sys_mem_copy(p, path.ptr, path.size);
    p[path.size] = '\0';
    rubraview_archive_result_t r = (rubraview_archive_result_t)picker_index_read(app, p, app->archive_codepage, ix);   /* names locked: the session's passwords */
    if (r != RUBRAVIEW_ARCHIVE_DONE) {
        rubraview_free(p); rubraview_free(ix);
        osd_say(app, r == RUBRAVIEW_ARCHIVE_PASSWORD_NEEDED || r == RUBRAVIEW_ARCHIVE_PASSWORD_WRONG
                     ? TU8("its names are locked: extract it, and its password is asked") : TU8("that archive cannot be read"));
        return false;
    }
    picker_leave_archive(app);
    app->picker_arc_path = p;
    app->picker_arc_index = ix;
    picker_navigate_then(app, proven_u8str_view_from_cstr(p), &(picker_after_t){ .focus = PICKER_FOCUS_TOP, .show = PICKER_SHOW_ON });
    return true;
}

bool picker_enter_book(app_state_t *app, size_t index) {
    if (index >= app->picker_listing.count || picker_in_archive(app)) return false;
    const rubraview_fs_entry_t *entry = &app->picker_listing.entries[index];
    if (entry->is_directory || !rubraview_glob_match_list(entry->name, PROVEN_LIT(ARCHIVE_FILTER_ALL))) return false;
    return picker_enter_archive(app, entry->path);
}

/* R386 (owner, 2026-11-29: "뒤로가기/위로/다음 화살표키 앞에 새로고침 버튼 ... F5키랑 같은 역할"): what is listed, read again
   where it is: the ticks (by name, R364), the filter, the focus and the scroll stay. Inside an archive its names are
   read again; the pages of the book being read are the book's, and stay. */
void picker_refresh(app_state_t *app) {
    proven_u8str_view_t dir = app->picker_dir;
    if (!app->picker_open || app->picker_in_book || dir.size == 0) return;
    if (picker_in_archive(app)) {
        rubraview_archive_index_t *ix = rubraview_alloc_zero(1, sizeof *ix);
        if (!ix) return;
        if (picker_index_read(app, app->picker_arc_path, app->archive_codepage, ix) != RUBRAVIEW_ARCHIVE_DONE) {
            rubraview_free(ix);
            osd_say(app, TU8("that archive cannot be read"));
            return;
        }
        if (app->picker_arc_index) { rubraview_archive_index_free(app->picker_arc_index); rubraview_free(app->picker_arc_index); }
        app->picker_arc_index = ix;
    } else if (!rubraview_picker_is_places(dir) && !rubraview_picker_is_recent(dir) && !rubraview_picker_is_desktop(dir) &&
               rubraview_path_unc(dir, NULL, NULL) == RUBRAVIEW_UNC_NONE && !rubraview_pal_fs_exists(dir)) {
        osd_say(app, TU8("this folder is not there any more"));
        return;
    }
    /* kept in memory of its own: the listing's turns over; used when the folder is listed (a network place may refuse) */
    picker_after_t *after = rubraview_alloc_zero(1, sizeof *after);
    char *here = rubraview_alloc(dir.size);
    if (!after || !here) { rubraview_free(after); rubraview_free(here); return; }
    proven_sys_mem_copy(here, dir.ptr, dir.size);
    after->focus = PICKER_FOCUS_REFRESH;
    proven_sys_mem_copy(after->filter, app->picker_filter, sizeof after->filter);
    after->filter[sizeof after->filter - 1] = '\0';
    after->was = app->picker.focus;
    proven_u8str_view_t at = after->was < app->picker_listing.count ? app->picker_listing.entries[after->was].path : PROVEN_LIT("");
    if (at.size < sizeof after->text) rubraview_fmt(after->text, sizeof after->text, "{}", PROVEN_ARG(at));
    after->scroll = app->picker.scroll_offset;
    after->chosen = app->picker_focus_set;
    picker_navigate_then(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)here, .size = dir.size }, after);
    rubraview_free(after);
    rubraview_free(here);
}

/* An archive with nothing the viewer shows (no picture, film, song or text): its tree, not a book of no pages. */
static bool archive_has_nothing_to_show(app_state_t *app, proven_u8str_view_t path) {
    char p[RUBRAVIEW_ARCHIVE_PATH];
    if (path.size >= sizeof p) return false;
    proven_sys_mem_copy(p, path.ptr, path.size);
    p[path.size] = '\0';
    rubraview_archive_index_t ix;
    if (rubraview_archive_index_read(p, app->archive_codepage, NULL, &ix) != RUBRAVIEW_ARCHIVE_DONE) return false;
    char kinds_buf[1024];
    proven_u8str_view_t kinds = kinds_with_text(kinds_buf, sizeof(kinds_buf), IMAGE_FILTER ";" MEDIA_FILTER);
    bool none = true;
    for (size_t i = 0; i < ix.count && none; ++i)
        if (!ix.items[i].is_dir && rubraview_glob_match_list(rubraview_path_basename(proven_u8str_view_from_cstr(ix.items[i].name)), kinds)) none = false;
    rubraview_archive_index_free(&ix);
    return none;
}

/* A file inside the archive looked into: a page opens the book there; anything else is extracted first. */
static void archive_open_entry(app_state_t *app, const rubraview_fs_entry_t *entry) {
    char rel[RUBRAVIEW_ARCHIVE_PATH];
    char kinds_buf[1024];
    if (!picker_archive_rel(app, entry->path, rel, sizeof rel)) return;
    if (g_text_on && text_kind_listed(app, entry->name) &&   /* RV-386 (R419): Also text; .txt, .md ... stay pages of the book */
        !rubraview_glob_match_list(entry->name, PROVEN_LIT(IMAGE_FILTER ";" MEDIA_FILTER ";" TEXT_FILTER))) {
        text_open_entry(app, proven_u8str_view_from_cstr(app->picker_arc_path), cstr(rel));
        return;
    }
    if (!rubraview_glob_match_list(entry->name, kinds_with_text(kinds_buf, sizeof(kinds_buf), IMAGE_FILTER ";" MEDIA_FILTER))) {
        osd_say(app, TU8("extract it to open it (right click, Extract)"));
        return;
    }
    proven_u8str_view_t archive = app_keep(app, proven_u8str_view_from_cstr(app->picker_arc_path));
    /* opened there by open_path, now or after its password is typed */
    rubraview_free(app->open_wanted_archive);
    rubraview_free(app->open_wanted_entry);
    app->open_wanted_archive = rubraview_strdup(app->picker_arc_path);
    app->open_wanted_entry = rubraview_strdup(rel);
    app->picker_open = false;
    open_path(app, archive);
}

/* D-256 (owner, 2026-11-02: "cbz cb7 cbr 같은건 만화보기로, zip 7z rar 같은건 압축파일 보기로"; "위에 것들도 다
   압축파일로 ... 다음 압축파일은 만화로"): an archive that is not a comic, opened by the reader, lists its tree in the
   open-file screen; a comic (CBZ, CB7, CBR) is left to open_path, a book. False when it is not such an archive or its
   tree cannot be read (its names locked): the caller opens it as a book, which asks the password. */
bool open_archive_tree(app_state_t *app, proven_u8str_view_t path) {
    proven_u8str_view_t name = rubraview_path_basename(path);
    if (!rubraview_glob_match_list(name, PROVEN_LIT(ARCHIVE_FILTER_ALL)) ||
        rubraview_shell_kind_of(rubraview_path_ext(name)) == RUBRAVIEW_SHELL_COMICS) return false;
    if (rubraview_page_source_is_later_volume(name)) return false;   /* D-258: a RAR set's later volume, the book from its first */
    if (app->picker_places.count == 0) app->picker_places = rubraview_pal_fs_list_places(app->arena);
    return picker_enter_archive(app, app_keep(app, path));
}

/* What the reader opens (Explorer, a drop, the Open box, Recent, a favourite, a typed path): an archive's tree or
   open_path. The next archive, a book's own reopening and the start's last file stay open_path. */
void open_path_or_tree(app_state_t *app, proven_u8str_view_t path) {
    if (!open_archive_tree(app, path)) open_path(app, path);
}

/* Activating a tile enters a folder or opens a file. */
void picker_activate(app_state_t *app, size_t index) {
    if (index >= app->picker_listing.count) return;
    const rubraview_fs_entry_t *entry = &app->picker_listing.entries[index];

    /* RV-392 (R437.7): a favourite on the PC page of a kind not learnt yet is shown by its name: asked what it is below */
    size_t fav = rubraview_picker_is_places(app->picker_dir) ? rubraview_favorites_find(&app->favorites, entry->path) : SIZE_MAX;
    bool guessed = fav < app->favorites.count && app->favorites.kinds[fav] == RUBRAVIEW_FAVORITE_KIND_UNKNOWN;
    if (entry->is_directory && !guessed) {
        picker_navigate_then(app, entry->path, &(picker_after_t){ .focus = PICKER_FOCUS_TOP });
        return;
    }

    /* RV-392 P1e / B5: a network favourite on the PC page or recent file on a share resolves off-thread. */
    if ((rubraview_picker_is_places(app->picker_dir) || rubraview_picker_is_recent(app->picker_dir)) &&
        rubraview_pal_net_is_remote(entry->path)) {
        picker_open_target_async(app, entry->path, &(picker_after_t){
            .focus = PICKER_FOCUS_TOP,
            .show = PICKER_SHOW_ON,
            .target_mode = PICKER_TARGET_OPEN_FILE,
            .learn_fav_kind = rubraview_picker_is_places(app->picker_dir),
        });
        return;
    }
    /* R402.2: a favourite on the PC page shown as a file by its kept kind or its name: what it is, now it was reached */
    if (rubraview_picker_is_places(app->picker_dir) && rubraview_favorites_find(&app->favorites, entry->path) < app->favorites.count) {
        rubraview_fs_entry_t st;
        if (rubraview_pal_fs_stat(app->arena, entry->path, &st)) {
            favorite_learn_kind(app, entry->path, st.is_directory);
            if (st.is_directory) {
                picker_navigate_then(app, entry->path, &(picker_after_t){ .focus = PICKER_FOCUS_TOP });
                return;
            }
        }
    }
    if (!picker_in_archive(app) && !app->picker_in_book) { picker_activate_file(app, entry->path); return; }
    if (choose_activate(app, entry)) return;   /* RV-314: chosen, not opened */
    if (picker_in_archive(app)) { archive_open_entry(app, entry); return; }   /* RV-207 */
    if (app->picker_in_book && app->picker_page_of && index >= app->picker_page_skip) {
        size_t page = app->picker_page_of[index - app->picker_page_skip];
        if (page != RUBRAVIEW_PICKER_NOT_A_PAGE && page < page_count(app)) {
            app->picker_open = false;
            go_to_spread(app, spread_for_chosen_page(app, (int32_t)page));
            update_precache(app);
            return;
        }
        /* D-258: in the book, a file that is no page has no file of its own on disk */
        osd_say(app, TU8("not a page: Look inside the archive to extract it"));
        return;
    }
    picker_activate_file(app, entry->path);
}

/* A file of the disk pressed in the open-file screen, or reached from a favourite, a recent file or a typed path:
   chosen when a file is being chosen, an archive's tree, or opened by what it is. */
void picker_activate_file(app_state_t *app, proven_u8str_view_t path) {
    path = app_keep(app, path);
    rubraview_fs_entry_t entry = { .path = path, .name = rubraview_path_basename(path) };
    if (choose_activate(app, &entry)) return;   /* RV-314: chosen, not opened */
    if (open_archive_tree(app, path)) return;   /* D-256 */
    /* D-254: a comic holding nothing the viewer shows, its tree too */
    if (rubraview_shell_kind_of(rubraview_path_ext(entry.name)) == RUBRAVIEW_SHELL_COMICS &&
        archive_has_nothing_to_show(app, path) && picker_enter_archive(app, path)) return;
    picker_open_file(app, path);
}

/* D-258, RV-304: a file on disk chosen in the open-file screen: the viewer's own kinds in the viewer, any other in the
   program Windows opens it with, a program run by itself. */
void picker_open_file(app_state_t *app, proven_u8str_view_t path) {
    proven_u8str_view_t name = rubraview_path_basename(path);
    /* RV-255: a playlist asks how: as text, added to the list, or in place of it */
    if (rubraview_shell_kind_of(rubraview_path_ext(name)) == RUBRAVIEW_SHELL_PLAYLISTS) { playlist_ask_open(app, path); return; }
    if (picker_viewer_opens(name)) {
        if (!path_is_playlist(path)) app->picker_open = false;   /* R438.6: a list (.asx) closes it once it is read */
        open_path(app, path);
        return;
    }
    /* RV-304 (owner, 2026-11-19, D-369): a program or a script is run, a document opened in its program, each a
       process of its own that Rubraview's end leaves running */
    bool program = rubraview_shell_runs_program(name);
    if (!rubraview_pal_shell_open_file(path, (int)rubraview_shell_launch_kind(name)))
        osd_say(app, TU8("Windows would not open it"));
    else
        osd_say(app, program ? TU8("started, apart from Rubraview") : TU8("opened in its Windows program"));
}
