/*
 * The lists' scroll bars (RV-170, owner 2026-10-25: "클릭을 하거나 스크롤바를 드래그해도 목록에서 이동 가능하게";
 * "위아래 이동 버튼은 아래쪽에 한곳에 몰아서"). Each list says where its bar is and where it stands (`scrollbar_of`)
 * and is moved (`scrollbar_to`); the press, the drag, the held track or button and the look are the same for all.
 * RV-172 (owner, 2026-10-26: "Edit 패널과 텍스트 보기에도 스크롤바 ... 공통된 gui 코드로"): every panel goes one way,
 * the panel model saying where its bars are (`rubraview_panel_scrollbar`), one to each column of Edit's.
 */
#include "app.h"

/* The bar's width, and its two buttons' height, at a window's scale. */
static double bar_width(double dpi) { return 12.0 * dpi; }

/* A floating list's bar, at its right edge under its head. */
static rubraview_scrollbar_t list_bar(const rubraview_listwin_t *lw, size_t count, double head_h, double dpi) {
    double h = lw->height - head_h - 4.0 * dpi;
    if (h <= 0.0) return (rubraview_scrollbar_t){0};
    double w = bar_width(dpi);
    return (rubraview_scrollbar_t){
        .area = { lw->x + lw->width - w - 2.0 * dpi, lw->y + head_h + 2.0 * dpi, w, h },
        .button = w, .total = (double)count, .shown = (double)rubraview_listwin_rows_visible(lw),
        .first = (double)lw->first, .step = 1.0, .min_thumb = 16.0 * dpi,
    };
}

static size_t whole(double first) { return first > 0.0 ? (size_t)(first + 0.5) : 0; }

/* RV-172: the panel a bar is of, and its column. */
static rubraview_panel_t *bar_panel(app_state_t *app, int which, int32_t *column) {
    *column = 0;
    if (which >= RVSB_PANEL && which < RVSB_PANEL_END) { *column = which - RVSB_PANEL; return &app->panel; }
    return which == RVSB_SEL ? &app->sel_panel : which == RVSB_STEPS ? &app->steps_panel : which == RVSB_CLASSIFY ? &app->classify_panel : NULL;
}

static int panel_which(app_state_t *app, const rubraview_panel_t *panel) {
    return panel == &app->panel ? RVSB_PANEL : panel == &app->sel_panel ? RVSB_SEL : panel == &app->steps_panel ? RVSB_STEPS
         : panel == &app->classify_panel ? RVSB_CLASSIFY : RVSB_NONE;
}

/* Edit's, Batch's, or Names' own window while standing in `app->panel`, else the viewer's. */
static bool edit_windowed(const app_state_t *app) { return app->edit_window && edit_panel_open(app); }

static rubraview_window_t *panel_owner_window(const app_state_t *app) {
    if (app->panel_is_names && app->names_window) return app->names_window;
    if (app->panel_is_batch && app->batch_window) return app->batch_window;
    return edit_windowed(app) ? app->edit_window : app->window;
}

static rubraview_window_t *scrollbar_window(app_state_t *app, int which) {
    if (which >= RVSB_PANEL && which < RVSB_PANEL_END) return panel_owner_window(app);
    switch (which) {
        case RVSB_SEL: case RVSB_CHANGES: return edit_windowed(app) ? app->edit_window : app->window;
        case RVSB_TEXT: case RVSB_STEPS: case RVSB_CLASSIFY: return app->window;
        case RVSB_LIST: case RVSB_RECENT: case RVSB_FAVS: case RVSB_FAVPOP_LEFT: case RVSB_FAVPOP_RIGHT: case RVSB_PICKER: case RVSB_PICKER_H: return app->window;
        case RVSB_CHOOSER:  return chooser_sb_window(app);
        case RVSB_FILES:    return app->files_window;
        case RVSB_SUBS:     return app->subs_window;
        case RVSB_SETTINGS: return app->settings_win.window;
        case RVSB_KEYS:     return app->keys_win.window;   /* R433 */
        case RVSB_FONTPICK: return app->fontpick_window;
        case RVSB_INFO:     return app->info_window;
        case RVSB_HELP:     return app->help_open ? app->help_window : NULL;
        case RVSB_LOG:      return app->log_open ? app->log_window : NULL;   /* RV-264 */
        default:          return NULL;
    }
}

bool scrollbar_of(app_state_t *app, int which, rubraview_scrollbar_t *sb) {
    *sb = (rubraview_scrollbar_t){ 0 };
    rubraview_window_t *win = scrollbar_window(app, which);
    if (!win) return false;
    double dpi = rubraview_pal_window_dpi_scale(win);
    switch (which) {
        case RVSB_LIST:
            if (!app->listwin.open) return false;
            *sb = list_bar(&app->listwin, list_rows(app), rubraview_listwin_head_height(&app->listwin), dpi);
            break;
        case RVSB_FILES:
            if (!app->files_open) return false;
            *sb = list_bar(&app->files_list, list_rows(app), rubraview_listwin_head_height(&app->files_list), dpi);
            break;
        case RVSB_RECENT:
            if (!app->recentwin.open) return false;
            *sb = list_bar(&app->recentwin, app->recent_row_count, rubraview_listwin_head_height(&app->recentwin), dpi);
            break;
        case RVSB_FAVS:
            if (!app->favwin.open) return false;
            *sb = list_bar(&app->favwin, app->favorites.count, rubraview_listwin_head_height(&app->favwin), dpi);
            break;
        case RVSB_FAVPOP_LEFT:
        case RVSB_FAVPOP_RIGHT: {
            int32_t w = 0, h = 0;
            rubraview_pal_window_get_size(app->window, &w, &h);
            if (!favpop_sb(app, which == RVSB_FAVPOP_LEFT ? 1 : 2, sb, (double)w, (double)h, dpi)) return false;
            break;
        }
        case RVSB_SUBS:
            if (!app->subs_open) return false;
            *sb = list_bar(&app->subs_list, app->subs_count, app->subs_list.title_height, dpi);
            break;
        case RVSB_PICKER: {
            if (!app->picker_open || !app->picker.listing || app->picker.columns < 1) return false;
            picker_layout(app);
            int32_t w = 0, h = 0;
            rubraview_pal_window_get_size(app->window, &w, &h);
            size_t rows = (app->picker.listing->count + (size_t)app->picker.columns - 1) / (size_t)app->picker.columns;
            double bw = bar_width(dpi), top = picker_grid_top(app, dpi);
            *sb = (rubraview_scrollbar_t){
                .area = { (double)w - bw - 2.0 * dpi, top + 2.0 * dpi, bw, app->picker.viewport_extent - 4.0 * dpi },
                .button = bw, .total = (double)rows * app->picker.tile_extent, .shown = app->picker.viewport_extent,
                .first = app->picker.scroll_offset, .step = app->picker.tile_extent, .min_thumb = 16.0 * dpi,
            };
            break;
        }
        case RVSB_PICKER_H: {   /* R393: as an upright bar, x and y changed over (its press, its look) */
            if (!app->picker_open || !picker_details(app)) return false;
            picker_layout(app);
            int32_t w = 0, h = 0;
            rubraview_pal_window_get_size(app->window, &w, &h);
            double bw = bar_width(dpi), room = picker_hbar_height(app, dpi);
            if (room <= 0.0) return false;
            *sb = (rubraview_scrollbar_t){
                .area = { (double)h - PICKER_ACTION_HEIGHT * dpi - room + (room - bw) * 0.5, 2.0 * dpi, bw, (double)w - 4.0 * dpi },
                .button = bw * 1.6, .total = picker_table_width(app, (double)w, dpi), .shown = (double)w,
                .first = app->picker_hscroll, .step = 60.0 * dpi, .min_thumb = 24.0 * dpi,
            };
            break;
        }
        case RVSB_CHOOSER:  if (!chooser_sb(app, sb, bar_width(dpi), dpi)) return false; break;
        case RVSB_SETTINGS:
        case RVSB_KEYS: {   /* R433: the window's own, whichever is being worked on */
            settings_win_t *was = app->sw;
            app->sw = which == RVSB_KEYS ? &app->keys_win : &app->settings_win;
            bool ok = settings_sb(app, sb, bar_width(dpi), dpi);
            app->sw = was;
            if (!ok) return false;
            break;
        }
        case RVSB_FONTPICK: if (!fontpick_sb(app, sb, bar_width(dpi), dpi)) return false; break;
        case RVSB_INFO:     if (!info_sb(app, sb, bar_width(dpi), dpi)) return false; break;
        case RVSB_HELP:     if (!help_sb(app, sb, bar_width(dpi), dpi)) return false; break;
        case RVSB_LOG:      if (!log_sb(app, sb, bar_width(dpi), dpi)) return false; break;
        case RVSB_TEXT:     if (!text_sb(app, sb, bar_width(dpi), dpi)) return false; break;
        case RVSB_CHANGES:
            if (!edit_windowed(app) || app->changes.height <= 0.0) return false;
            *sb = list_bar(&app->changes, app->edit_steps.count, 0.0, dpi);
            break;
        default: {
            int32_t column = 0;
            const rubraview_panel_t *panel = bar_panel(app, which, &column);
            if (!panel) return false;
            *sb = rubraview_panel_scrollbar(panel, column);
            break;
        }
    }
    return rubraview_scrollbar_needed(sb);
}

/* R393: a bar along the bottom is reckoned as an upright one. */
static bool sideways(int which) { return which == RVSB_PICKER_H; }
static void turn(int which, double *x, double *y) {
    if (!sideways(which)) return;
    double t = *x;
    *x = *y;
    *y = t;
}
static rubraview_pal_rect_t turned(int which, rubraview_pal_rect_t r) {
    return sideways(which) ? (rubraview_pal_rect_t){ r.y, r.x, r.height, r.width } : r;
}

static void scrollbar_to(app_state_t *app, int which, double first) {
    switch (which) {
        case RVSB_LIST:   app->listwin.first = whole(first); break;
        case RVSB_RECENT: app->recentwin.first = whole(first); break;
        case RVSB_FAVS:   app->favwin.first = whole(first); break;
        case RVSB_FAVPOP_LEFT:
        case RVSB_FAVPOP_RIGHT: {
            int32_t w = 0, h = 0;
            rubraview_pal_window_get_size(app->window, &w, &h);
            favpop_sb_to(app, which == RVSB_FAVPOP_LEFT ? 1 : 2, whole(first), (double)w, (double)h, rubraview_pal_window_dpi_scale(app->window));
            break;
        }
        case RVSB_FILES:  app->files_list.first = whole(first); app->files_dirty = true; break;
        case RVSB_SUBS:
            app->subs_list.first = whole(first);
            app->subs_scrolled_at = rubraview_pal_time_now_seconds();   /* the reader moved it: it does not follow */
            app->subs_dirty = true;
            break;
        case RVSB_PICKER:
            app->picker.scroll_offset = first;
            rubraview_picker_scroll_by(&app->picker, 0.0);
            break;
        case RVSB_PICKER_H: picker_hscroll_to(app, first); break;
        case RVSB_CHOOSER:  chooser_sb_to(app, whole(first)); break;
        case RVSB_SETTINGS:
        case RVSB_KEYS: {
            settings_win_t *was = app->sw;
            app->sw = which == RVSB_KEYS ? &app->keys_win : &app->settings_win;
            settings_sb_to(app, whole(first));
            app->sw = was;
            break;
        }
        case RVSB_FONTPICK: fontpick_sb_to(app, whole(first)); break;
        case RVSB_INFO:     info_sb_to(app, whole(first)); break;
        case RVSB_HELP:     help_sb_to(app, whole(first)); break;
        case RVSB_LOG:      log_sb_to(app, whole(first)); break;
        case RVSB_TEXT:     text_sb_to(app, first); break;
        case RVSB_CHANGES:  app->changes.first = whole(first); break;
        default: {
            int32_t column = 0;
            rubraview_panel_t *panel = bar_panel(app, which, &column);
            if (panel) rubraview_panel_scroll_to(panel, column, first);
            break;
        }
    }
    rubraview_window_t *win = scrollbar_window(app, which);
    if (win == app->window) note_activity(app);
    else if (win && win == app->edit_window) app->edit_dirty = true;   /* its picture is drawn again only when told */
    else if (win && win == app->batch_window) app->batch_dirty = true;
    else if (win && win == app->names_window) app->names_dirty = true;
}

bool scrollbar_press(app_state_t *app, int which, double x, double y) {
    rubraview_scrollbar_t sb;
    if (!scrollbar_of(app, which, &sb)) return false;
    rubraview_scrollbar_hold_t hold;
    turn(which, &x, &y);
    double first = rubraview_scrollbar_press(&sb, &hold, x, y, rubraview_pal_time_now_seconds());
    if (hold.part == RUBRAVIEW_SCROLLBAR_NONE) return false;
    app->sb_which = which;
    app->sb_hold = hold;
    app->sb_x = x;
    app->sb_y = y;
    scrollbar_to(app, which, first);
    return true;
}

/* Each pass while held: the thumb follows, the track and the buttons go on. */
static void scrollbar_step(app_state_t *app) {
    rubraview_scrollbar_t sb;
    if (!scrollbar_of(app, app->sb_which, &sb)) { app->sb_which = RVSB_NONE; return; }
    double first = rubraview_scrollbar_held(&sb, &app->sb_hold, app->sb_x, app->sb_y, rubraview_pal_time_now_seconds());
    if (first != sb.first) scrollbar_to(app, app->sb_which, first);
}

bool scrollbar_motion(app_state_t *app, rubraview_window_t *win, double x, double y) {
    if (app->sb_which == RVSB_NONE || scrollbar_window(app, app->sb_which) != win) return false;
    turn(app->sb_which, &x, &y);
    app->sb_x = x;
    app->sb_y = y;
    if (app->sb_hold.part == RUBRAVIEW_SCROLLBAR_THUMB) scrollbar_step(app);
    return true;
}

bool scrollbar_release(app_state_t *app, rubraview_window_t *win) {
    if (app->sb_which == RVSB_NONE || scrollbar_window(app, app->sb_which) != win) return false;
    int which = app->sb_which;
    app->sb_which = RVSB_NONE;
    rubraview_scrollbar_t sb;
    if (scrollbar_of(app, which, &sb)) scrollbar_to(app, which, sb.first);   /* drawn again, no longer lit */
    return true;
}

void scrollbar_tick(app_state_t *app) {
    if (app->sb_which != RVSB_NONE && app->sb_hold.part != RUBRAVIEW_SCROLLBAR_THUMB) scrollbar_step(app);
}

bool scrollbar_held(const app_state_t *app) { return app->sb_which != RVSB_NONE; }

/* The pointer moved over a window: true when the part of `which`'s bar under it is another one (it is lit). */
bool scrollbar_hover(app_state_t *app, int which, double x, double y) {
    static rubraview_scrollbar_part_t was[RVSB_COUNT];
    if (which <= RVSB_NONE || which >= RVSB_COUNT) return false;
    rubraview_scrollbar_t sb;
    turn(which, &x, &y);
    rubraview_scrollbar_part_t now = scrollbar_of(app, which, &sb) ? rubraview_scrollbar_hit(&sb, x, y) : RUBRAVIEW_SCROLLBAR_NONE;
    bool changed = now != was[which];
    was[which] = now;
    return changed;
}

void draw_scrollbar(app_state_t *app, rubraview_renderer_t *r, int which, double px, double py) {
    rubraview_scrollbar_t sb;
    if (!r || !scrollbar_of(app, which, &sb)) return;
    double dpi = rubraview_pal_window_dpi_scale(scrollbar_window(app, which));
    rubraview_scrollbar_part_t held = app->sb_which == which ? app->sb_hold.part : RUBRAVIEW_SCROLLBAR_NONE;
    turn(which, &px, &py);
    rubraview_scrollbar_part_t over = rubraview_scrollbar_hit(&sb, px, py);
    double radius = sb.area.width * 0.5;
    rubraview_rect_t t = rubraview_scrollbar_track(&sb), th = rubraview_scrollbar_thumb(&sb);
    rubraview_pal_render_fill_rect(r, turned(which, (rubraview_pal_rect_t){ t.x, t.y, t.width, t.height }), THEMED(HOVER, 0x28FFFFFFu), radius);
    uint32_t thumb = held == RUBRAVIEW_SCROLLBAR_THUMB ? THEMED(TEXT_DIM, 0xF0B0B0B0u) : over != RUBRAVIEW_SCROLLBAR_NONE ? THEMED(TEXT_DIM, 0xE0909090u) : THEMED(TEXT_DIM, 0xB0808080u);
    rubraview_pal_render_fill_rect(r, turned(which, (rubraview_pal_rect_t){ th.x + 2.0 * dpi, th.y + 1.0 * dpi, th.width - 4.0 * dpi, th.height - 2.0 * dpi }),
                                   thumb, radius - 2.0 * dpi);
    for (int i = 0; i < 2; ++i) {   /* the two buttons together at the foot, up over down */
        rubraview_scrollbar_part_t part = i == 0 ? RUBRAVIEW_SCROLLBAR_UP : RUBRAVIEW_SCROLLBAR_DOWN;
        rubraview_rect_t b = i == 0 ? rubraview_scrollbar_up(&sb) : rubraview_scrollbar_down(&sb);
        rubraview_pal_rect_t box = turned(which, (rubraview_pal_rect_t){ b.x, b.y + 1.0 * dpi, b.width, b.height - 1.0 * dpi });
        uint32_t fill = held == part ? THEMED(HOVER, 0x70FFFFFFu) : over == part ? THEMED(HOVER, 0x40FFFFFFu) : THEMED(HOVER, 0x20FFFFFFu);
        rubraview_pal_render_fill_rect(r, box, fill, 2.0 * dpi);
        rubraview_pal_render_draw_text(r, sideways(which) ? (i == 0 ? PROVEN_LIT("\xE2\x97\x80") : PROVEN_LIT("\xE2\x96\xB6")) : i == 0 ? PROVEN_LIT("\xE2\x96\xB2") : PROVEN_LIT("\xE2\x96\xBC"), box, b.width * 0.62,
                                       THEMED(TEXT, 0xE0F0F0F0u), RUBRAVIEW_TEXT_CENTER);
    }
}

/* RV-172: a press on any of a panel's bars (each column's, for Edit's). */
bool scrollbar_press_panel(app_state_t *app, const rubraview_panel_t *panel, double x, double y) {
    int which = panel_which(app, panel);
    if (which == RVSB_NONE || !panel->open) return false;
    int32_t columns = which == RVSB_PANEL && panel->bare ? panel->columns : 1;
    for (int32_t c = 0; c < columns; ++c) if (scrollbar_press(app, which + c, x, y)) return true;
    return false;
}

void draw_panel_scrollbars(app_state_t *app, const rubraview_panel_t *panel) {
    int which = panel_which(app, panel);
    if (which == RVSB_NONE) return;
    int32_t columns = which == RVSB_PANEL && panel->bare ? panel->columns : 1;
    for (int32_t c = 0; c < columns; ++c) draw_scrollbar(app, app->renderer, which + c, app->pointer_x, app->pointer_y);
}
