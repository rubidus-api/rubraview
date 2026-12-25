/*
 * The pop-ups: the right-click list, the slide show's settings, hints, the rename and answer boxes, the list
 * window drawn, a place's font (RV-116; RV-163, D-197: moved from main.c as it was).
 */
#include "app.h"
#include "rubraview/xmpside.h"
#include <math.h>

/* ---- RV-116: the right-click list, and the slide show's settings ---- */

#define CTX_MAX RUBRAVIEW_CONTEXT_MAX_ITEMS

/* RV-279: `verb` is a registry verb's index (its caption is Windows' own words, not translated here), -1 for a row
   of the boxes document. */
typedef struct ctx_row { proven_u8str_view_t caption, action; int32_t group; int32_t verb; } ctx_row_t;

#define CTX_ROWS (CTX_MAX + RUBRAVIEW_SHELLVERBS_MAX)
#define CTX_VERB_GROUP 0x7000   /* the verbs' own group: a line before them and after */

static bool ctx_is_explorer_row(proven_u8str_view_t action) {
    return proven_u8str_view_eq(action, PROVEN_LIT("explorer_menu")) || proven_u8str_view_eq(action, PROVEN_LIT("explorer_menu_classic")) ||
           proven_u8str_view_eq(action, PROVEN_LIT("explorer_apps"));   /* RV-308 */
}

/* RV-308: a row of the apps' Windows 11 items (`verb` CTX_PKG_BASE + its index), or a line that says where they are */
#define CTX_PKG_BASE 0x10000
#define CTX_NOTE (-2)

static rubraview_window_t *ctx_window(const app_state_t *app);
static rubraview_ctxmenu_metrics_t ctx_metrics(const app_state_t *app);

/* 1.21.0 (owner, 2026-10-18: "우클릭 메뉴에서, 툴바 버튼으로 호출 가능한 기능들은 빼 주세요"): is this action
   a tile of the toolbox for what is on screen? Then the right click leaves it out. Open file stays
   (owner, 2026-10-19: "파일 열기도 우클릭 컨텍스트 메뉴에 있어야 해요"). */
static bool ctx_on_toolbox(const app_state_t *app, proven_u8str_view_t action) {
    if (action.size == 0) return false;
    const rubraview_boxes_doc_t *doc = rubraview_boxes_document();
    const rubraview_toolbox_profile_t *p = rubraview_boxes_profile(doc, cstr(toolbox_profile_name(app)));
    if (!p) return false;
    for (int32_t i = 0; i < p->tile_count; ++i)
        if (proven_u8str_view_eq(doc->tiles[p->first_tile + i].action, action)) return true;
    return false;
}

/* R395: the rating's row is for pictures: the one right-clicked, or the ticked ones (one of them at least). */
static bool ctx_can_rate(const app_state_t *app) {
    if (!app->picker_open || app->picker_in_book || picker_in_archive(app)) return false;
    size_t n = app->picker_listing.count;
    if (app->picker_ctx_index < n && !(app->picker_selected && app->picker_selected[app->picker_ctx_index]))
        return !app->picker_listing.entries[app->picker_ctx_index].is_directory && rubraview_xmpside_carrier(app->picker_listing.entries[app->picker_ctx_index].name);
    for (size_t i = 0; app->picker_selected && i < n; ++i)
        if (app->picker_selected[i] && !app->picker_listing.entries[i].is_directory && rubraview_xmpside_carrier(app->picker_listing.entries[i].name)) return true;
    return false;
}

/* The stars of its row, from the right end: 1 to 5, then none (0). */
static rubraview_pal_rect_t ctx_star_rect(rubraview_rect_t row, int32_t star, double dpi) {
    double w = 24.0 * dpi, right = row.x + row.width - 8.0 * dpi;
    return (rubraview_pal_rect_t){ star == 0 ? right - w : right - w * (double)(7 - star), row.y, w, row.height };
}
static int32_t ctx_star_at(rubraview_rect_t row, double x, double dpi) {
    for (int32_t s = 0; s <= RUBRAVIEW_RATING_MAX; ++s) {
        rubraview_pal_rect_t c = ctx_star_rect(row, s, dpi);
        if (x >= c.x && x < c.x + c.width) return s;
    }
    return -1;
}

/* The rows on show: the list's, less (on the picture) what the toolbox has a tile for. 1.23.0: the
   menu's sections are gone from it (owner, 2026-10-19: all of them have another way in). */
/* RV-279: the registry's verbs go before Explorer's two rows (after Rubraview's own, owner 2026-11-14: "추천대로"),
   as many as the window has room for; those two rows only when there is a file on disk to show them for. */
static size_t ctx_row_list(const app_state_t *app, ctx_row_t *rows) {
    if (!app->ctx_list) return 0;
    size_t n = 0;
    if (app->ctx_pkg_mode) {   /* RV-308: the list shows the apps' items in its place */
        if (app->pkg_state == 1) rows[n++] = (ctx_row_t){ TU8("reading the apps' items..."), PROVEN_LIT(""), CTX_VERB_GROUP, CTX_NOTE };
        else if (app->pkg_state != 2) rows[n++] = (ctx_row_t){ TU8("the apps' items could not be read"), PROVEN_LIT(""), CTX_VERB_GROUP, CTX_NOTE };
        else if (app->pkg_count == 0) rows[n++] = (ctx_row_t){ TU8("no app adds an item for this file"), PROVEN_LIT(""), CTX_VERB_GROUP, CTX_NOTE };
        for (size_t i = 0; app->pkg_state == 2 && i < app->pkg_count && n < CTX_ROWS; ++i)
            rows[n++] = (ctx_row_t){ proven_u8str_view_from_cstr(app->pkg_cmds[i].title), PROVEN_LIT(""), CTX_VERB_GROUP, CTX_PKG_BASE + (int32_t)i };
        return n;
    }
    const rubraview_boxes_doc_t *doc = rubraview_boxes_document();
    bool explorer = explorer_rows_shown(app), verbs_done = false;
    bool in_archive = app->picker_open && picker_in_archive(app) && app->ctx_list &&
                      (app->ctx_list == rubraview_boxes_context(doc, PROVEN_LIT("pickerone")) || app->ctx_list == rubraview_boxes_context(doc, PROVEN_LIT("pickermany")) ||
                       app->ctx_list == rubraview_boxes_context(doc, PROVEN_LIT("pickerhere")));
    size_t room = RUBRAVIEW_SHELLVERBS_MAX;
    if (explorer && app->shell_verb_count > 0) {
        int32_t w = 0, h = 0;
        rubraview_pal_window_get_size(ctx_window(app), &w, &h);
        rubraview_ctxmenu_metrics_t m = ctx_metrics(app);
        double fits = m.row_height > 0.0 ? ((double)h - 2.0 * m.pad - 8.0 * m.gap) / m.row_height : 0.0;
        size_t own = (size_t)app->ctx_list->tile_count;
        if (app->picker_open && (double)w >= m.width * 2.0) fits *= 2.0;   /* R397: two columns */
        room = fits > (double)own ? (size_t)(fits - (double)own) : 0;
    }
    for (int32_t i = 0; i < app->ctx_list->tile_count && n < CTX_ROWS; ++i) {
        const rubraview_box_tile_t *item = &doc->context_items[app->ctx_list->first_tile + i];
        if (app->ctx_on_picture && ctx_on_toolbox(app, item->action)) continue;
        if (ctx_is_explorer_row(item->action)) {
            if (!explorer) continue;
            for (size_t v = 0; !verbs_done && v < app->shell_verb_count && v < room && n < CTX_ROWS; ++v)
                rows[n++] = (ctx_row_t){ proven_u8str_view_from_cstr(app->shell_verbs[v].caption), PROVEN_LIT(""), CTX_VERB_GROUP, (int32_t)v };
            verbs_done = true;
        }
        if (proven_u8str_view_eq(item->action, PROVEN_LIT("picker_rate")) && !ctx_can_rate(app)) continue;
        if (in_archive && !picker_archive_allows(item->action)) continue;   /* R401: what does nothing there is not offered */
        if (proven_u8str_view_eq(item->action, PROVEN_LIT("picker_open_text")) &&   /* R398: a file on disk */
            (app->picker_ctx_index >= app->picker_listing.count || app->picker_listing.entries[app->picker_ctx_index].is_directory)) continue;
        rows[n++] = (ctx_row_t){ item->caption, item->action, item->group, -1 };
    }
    /* RV-386 (R419, owner 2026-12-12: "압축파일 밖에서는 우클릭 메뉴에 텍스트 뷰어로 보게"): a file of the kinds in Also text
       has Open in the text viewer first, in the first group */
    if (app->picker_open && app->ctx_list == rubraview_boxes_context(doc, PROVEN_LIT("pickerone")) && g_text_on &&
        app->picker_ctx_index < app->picker_listing.count && !app->picker_listing.entries[app->picker_ctx_index].is_directory &&
        text_kind_listed(app, app->picker_listing.entries[app->picker_ctx_index].name)) {
        for (size_t i = 1; i < n; ++i) {
            if (!proven_u8str_view_eq(rows[i].action, PROVEN_LIT("picker_open_text"))) continue;
            ctx_row_t first = rows[i];
            first.group = rows[0].group;
            for (size_t k = i; k > 0; --k) rows[k] = rows[k - 1];
            rows[0] = first;
            break;
        }
    }
    return n;
}

static rubraview_window_t *ctx_window(const app_state_t *app) {
    return app->ctx_in_files && app->files_window ? app->files_window : app->window;   /* RV-117: or over the file window's rows */
}

static rubraview_ctxmenu_metrics_t ctx_metrics(const app_state_t *app) {
    double dpi = rubraview_pal_window_dpi_scale(ctx_window(app));
    double k = place_size((app_state_t *)app, PF_MENU);   /* 1.25.0: the menus' size */
    return (rubraview_ctxmenu_metrics_t){ .row_height = 30.0 * dpi * k, .gap = 9.0 * dpi, .pad = 6.0 * dpi, .width = 250.0 * dpi * k };
}

/* The open list's rows: their groups, and whether each can act now. */
static size_t ctx_rows(const app_state_t *app, int32_t *groups, bool *enabled) {
    ctx_row_t rows[CTX_ROWS];
    size_t n = ctx_row_list(app, rows);
    rubraview_action_facts_t facts = action_facts(app);
    bool crumb_no_disk = app->ctx_list == rubraview_boxes_context(rubraview_boxes_document(), PROVEN_LIT("pickercrumb")) && !app->picker_ctx_disk[0];
    for (size_t i = 0; i < n; ++i) {
        groups[i] = rows[i].group;
        if (enabled) {
            bool on = rows[i].verb >= CTX_PKG_BASE ? app->pkg_cmds[rows[i].verb - CTX_PKG_BASE].enabled
                    : rows[i].verb == CTX_NOTE ? false
                    : rows[i].verb >= 0 || rubraview_action_state(rows[i].action, &facts).enabled;
            if (crumb_no_disk && (proven_u8str_view_eq(rows[i].action, PROVEN_LIT("picker_crumb_new_window")) ||
                                  proven_u8str_view_eq(rows[i].action, PROVEN_LIT("picker_crumb_copy_path")) ||
                                  proven_u8str_view_eq(rows[i].action, PROVEN_LIT("picker_crumb_reveal")) ||
                                  proven_u8str_view_eq(rows[i].action, PROVEN_LIT("file_properties")) ||
                                  proven_u8str_view_eq(rows[i].action, PROVEN_LIT("picker_crumb_favorite")))) {
                on = false;
            }
            enabled[i] = on;
        }
    }
    return n;
}

/* R397: the file browser's lists are long: two columns where the window has room for them. */
static bool ctx_two_columns(const app_state_t *app, double win_w) {
    return app->picker_open && app->ctx_list && !app->ctx_pkg_mode && win_w >= ctx_metrics(app).width * 2.0;
}

/* The list, turned to stay in the window. */
typedef struct ctx_layout {
    size_t n;
    int32_t groups[CTX_ROWS];
    bool enabled[CTX_ROWS];
    rubraview_rect_t a;
    rubraview_ctxmenu_metrics_t m;
} ctx_layout_t;

static void ctx_layout_make(const app_state_t *app, ctx_layout_t *L) {
    L->n = ctx_rows(app, L->groups, L->enabled);
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(ctx_window(app), &w, &h);
    L->m = ctx_metrics(app);
    if (ctx_two_columns(app, (double)w)) L->m.split = rubraview_ctxmenu_split(L->groups, L->n);   /* R397 */
    L->a = rubraview_ctxmenu_frame((double)w, (double)h, app->ctx_x, app->ctx_y, &L->m, L->groups, L->n);
}

static rubraview_rect_t slidepop_frame(const app_state_t *app) {
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    return rubraview_slidepop_frame((double)w, (double)h, app->slidepop_x, app->slidepop_y,
                                    rubraview_pal_window_dpi_scale(app->window));
}

void ctx_close(app_state_t *app) {
    if (app->ctx_open && app->ctx_in_files) app->files_dirty = true;
    app->ctx_open = false;
    app->ctx_list = NULL;
    app->ctx_focus = -1;
    app->ctx_on_picture = false;
    app->ctx_pkg_mode = false;
    rubraview_confirm_clear(&app->ctx_confirm);
}

void slidepop_close(app_state_t *app) {
    app->slidepop_open = false;
}

/* A right click on the picture: while the slide show runs, its settings; otherwise
   the list for what is on screen (the toolbox's profiles name them). */
void ctx_open_at(app_state_t *app, double x, double y) {
    ctx_close(app);
    slidepop_close(app);
    app->ctx_in_files = false;
    app->sub_list_open = false;
    if (app->slideshow_running) {
        app->slidepop_open = true;
        app->slidepop_x = x;
        app->slidepop_y = y;
        return;
    }
    if (explorer_shift_click_page(app, x, y)) return;   /* RV-279: Shift, Explorer's classic menu at once */
    const rubraview_toolbox_profile_t *list = rubraview_boxes_context(rubraview_boxes_document(), cstr(toolbox_profile_name(app)));
    if (!list || list->tile_count <= 0) return;
    app->ctx_open = true;
    app->ctx_list = list;
    app->ctx_x = x;
    app->ctx_y = y;
    app->ctx_on_picture = true;
    explorer_targets_page(app);   /* RV-279 */
}

/* A row chosen, by a click or Enter. Delete asks a second time, as the menu's does. */
static void ctx_choose(app_state_t *app, int32_t row) {
    int32_t groups[CTX_ROWS];
    bool enabled[CTX_ROWS];
    size_t n = ctx_rows(app, groups, enabled);
    if (row < 0 || (size_t)row >= n || !enabled[row]) return;
    ctx_row_t rows[CTX_ROWS];
    (void)ctx_row_list(app, rows);
    if (rows[row].verb >= CTX_PKG_BASE) {   /* RV-308: an app's item, run by the child on the files the list was opened for */
        size_t i = (size_t)(rows[row].verb - CTX_PKG_BASE);
        ctx_close(app);
        explorer_apps_run(app, i);
        return;
    }
    if (proven_u8str_view_eq(rows[row].action, PROVEN_LIT("explorer_apps"))) {   /* RV-308: the list turns to the apps' items */
        app->ctx_pkg_mode = true;
        app->ctx_focus = -1;
        explorer_apps_begin(app);
        if (app->ctx_in_files) app->files_dirty = true;
        return;
    }
    if (proven_u8str_view_eq(rows[row].action, PROVEN_LIT("picker_rate"))) {   /* R395: the star pressed; beside them nothing happens */
        ctx_layout_t L;
        ctx_layout_make(app, &L);
        int32_t star = app->ctx_focus == row ? -1 : ctx_star_at(rubraview_ctxmenu_row(L.a, &L.m, L.groups, (size_t)row), app->pointer_x, rubraview_pal_window_dpi_scale(app->window));
        if (star < 0) return;
        ctx_close(app);
        rating_set_picked(app, star);
        return;
    }
    if (rows[row].verb >= 0) {   /* RV-279: a registry verb, on the files the list was opened for */
        ctx_close(app);
        explorer_verb_run(app, (size_t)rows[row].verb);
        return;
    }
    if (proven_u8str_view_eq(rows[row].action, PROVEN_LIT("file_properties"))) {   /* RV-281: the files the list is about */
        bool row_of_list = app->ctx_list == rubraview_boxes_context(rubraview_boxes_document(), PROVEN_LIT("listrow"));
        bool crumb_menu = app->ctx_list == rubraview_boxes_context(rubraview_boxes_document(), PROVEN_LIT("pickercrumb"));
        int32_t origin = row_of_list ? PROPS_FROM_LIST : crumb_menu ? PROPS_FROM_NONE : app->picker_open ? PROPS_FROM_PICKER : PROPS_FROM_PAGE;
        size_t index = app->picker_open && !crumb_menu ? app->picker_ctx_index : app->list_ctx_row;
        ctx_close(app);
        props_from_list(app, origin, index);
        return;
    }
    if (ctx_is_explorer_row(rows[row].action)) {   /* Explorer's own menu, where the list was */
        rubraview_window_t *window = ctx_window(app);
        double x = app->ctx_x, y = app->ctx_y;
        bool classic = proven_u8str_view_eq(rows[row].action, PROVEN_LIT("explorer_menu_classic"));
        ctx_close(app);
        explorer_menu_from_list(app, classic, window, x, y);
        return;
    }
    bool clears = proven_u8str_view_eq(rows[row].action, PROVEN_LIT("recent_clear"));
    if ((clears || proven_u8str_view_eq(rows[row].action, PROVEN_LIT("delete_file")) || proven_u8str_view_eq(rows[row].action, PROVEN_LIT("picker_recycle"))) &&
        !rubraview_confirm_press(&app->ctx_confirm, row, rubraview_pal_time_now_seconds())) {
        osd_say(app, clears ? TU8("click Clear again to empty the recent list") : TU8("click Delete again to move it to the recycle bin"));
        return;
    }
    proven_u8str_view_t action = rows[row].action;
    ctx_close(app);
    handle_action(app, action);
}

/* 1.25.0: in its place's face (Settings › General) */
static void draw_ctxmenu_on_in(app_state_t *app, rubraview_renderer_t *r, double px, double py);
void draw_ctxmenu_on(app_state_t *app, rubraview_renderer_t *r, double px, double py) {
    int before = place_font_begin(app, PF_MENU, NULL);
    draw_ctxmenu_on_in(app, r, px, py);
    place_font_end(app, before);
}

static void draw_ctxmenu_on_in(app_state_t *app, rubraview_renderer_t *r, double px, double py) {
    if (!app->ctx_open) return;
    ctx_layout_t L;
    ctx_layout_make(app, &L);
    size_t n = L.n;
    if (n == 0) return;
    const int32_t *groups = L.groups;
    const bool *enabled = L.enabled;
    rubraview_ctxmenu_metrics_t m = L.m;
    double dpi = rubraview_pal_window_dpi_scale(ctx_window(app));
    rubraview_rect_t f = L.a;
    rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ f.x, f.y, f.width, f.height }, THEMED(SURFACE, 0xF6202020u), 4.0 * dpi);
    rubraview_pal_render_stroke_rect(r, (rubraview_pal_rect_t){ f.x, f.y, f.width, f.height }, COLOR_BOX_BORDER, 1.0 * dpi, 4.0 * dpi);
    if (m.split) rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ f.x + f.width * 0.5, f.y + 8.0 * dpi, 1.0 * dpi, f.height - 16.0 * dpi }, THEMED(HOVER, 0x40FFFFFFu), 0.0);
    ctx_row_t rows[CTX_ROWS];
    (void)ctx_row_list(app, rows);
    int32_t hover = rubraview_ctxmenu_row_at(L.a, &m, groups, n, px, py);
    if (hover < 0) hover = app->ctx_focus;
    rubraview_action_facts_t facts = action_facts(app);
    double now = rubraview_pal_time_now_seconds();
    for (size_t i = 0; i < n; ++i) {
        rubraview_rect_t row = rubraview_ctxmenu_row(L.a, &m, groups, i);
        if (i > 0 && i != m.split && groups[i] != groups[i - 1]) {   /* the line between two groups */
            rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ row.x + 8.0 * dpi, row.y - m.gap * 0.5 - 0.5 * dpi,
                                                                      row.width - 16.0 * dpi, 1.0 * dpi }, THEMED(HOVER, 0x40FFFFFFu), 0.0);
        }
        rubraview_pal_rect_t cell = { row.x + 4.0 * dpi, row.y + 1.0 * dpi, row.width - 8.0 * dpi, row.height - 2.0 * dpi };
        if ((int32_t)i == hover && enabled[i]) rubraview_pal_render_fill_rect(r, cell, THEMED(HOVER, 0x40FFFFFFu), 3.0 * dpi);
        const ctx_row_t *item = &rows[i];
        rubraview_action_state_t st = rubraview_action_state(item->action, &facts);
        char scratch[160];
        proven_u8str_view_t text;
        if (rubraview_confirm_armed(&app->ctx_confirm, (int64_t)i, now)) {
            text = proven_u8str_view_eq(item->action, PROVEN_LIT("recent_clear")) ? TU8("Clear?") : TU8("Delete?");
        } else if (item->verb >= CTX_PKG_BASE || item->verb == CTX_NOTE) {   /* RV-308: an app's words as they are; ours already ours */
            text = item->caption;
        } else if (item->verb >= 0) {   /* RV-279: Windows' words as they are; Explorer's own standard words translated */
            text = app->shell_verbs[item->verb].standard ? rubraview_tr_u8(item->caption) : item->caption;
        } else {
            text = rubraview_tile_caption(rubraview_tr_ctx_u8("menu", item->caption), false, st.mark, st.value, rubraview_mem_mut(scratch, sizeof(scratch)));
        }
        rubraview_pal_rect_t words = { cell.x + 10.0 * dpi, cell.y, cell.width - 14.0 * dpi, cell.height };
        if (proven_u8str_view_eq(item->action, PROVEN_LIT("picker_rate"))) {   /* R395 */
            int32_t at = (int32_t)i == hover && app->ctx_focus != (int32_t)i ? ctx_star_at(row, px, dpi) : -1;
            int32_t now_r = app->picker_ctx_index < app->picker_listing.count ? rating_of(app->picker_listing.entries[app->picker_ctx_index].path) : 0;
            for (int32_t s = 1; s <= RUBRAVIEW_RATING_MAX; ++s) {
                bool lit = at >= 0 ? s <= at : s <= now_r;
                rubraview_pal_render_draw_text(r, lit ? PROVEN_LIT("\xE2\x98\x85") : PROVEN_LIT("\xE2\x98\x86"), ctx_star_rect(row, s, dpi), 17.0 * dpi, lit ? THEMED(WARNING, 0xFFFFD24Au) : COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
            }
            rubraview_pal_render_draw_text(r, PROVEN_LIT("\xE2\x9C\x95"), ctx_star_rect(row, 0, dpi), 13.0 * dpi, at == 0 ? THEMED(WARNING, 0xFFFFD24Au) : THEMED(TEXT, 0xB0F0F0F0u), RUBRAVIEW_TEXT_CENTER);
            words.width = fmax(0.0, ctx_star_rect(row, 1, dpi).x - words.x);
        }
        rubraview_pal_render_draw_text(r, text, words, 14.0 * dpi * place_size(app, PF_MENU), enabled[i] ? COLOR_TEXT : THEMED(TEXT, 0x60F0F0F0u), RUBRAVIEW_TEXT_LEFT);
    }
}

void draw_ctxmenu(app_state_t *app) {
    if (!app->ctx_in_files) draw_ctxmenu_on(app, app->renderer, app->pointer_x, app->pointer_y);
}

/* RV-117: a file's own list, from a right click on its row in either list. */
void list_row_menu(app_state_t *app, size_t row, double x, double y, bool in_files) {
    ctx_close(app);
    slidepop_close(app);
    if (explorer_shift_click_row(app, row, in_files && app->files_window ? app->files_window : app->window, x, y)) return;   /* RV-279 */
    const rubraview_toolbox_profile_t *list = rubraview_boxes_context(rubraview_boxes_document(), PROVEN_LIT("listrow"));
    if (!list || list->tile_count <= 0) return;
    app->ctx_open = true;
    app->ctx_list = list;
    app->ctx_in_files = in_files;
    app->ctx_x = x;
    app->ctx_y = y;
    app->list_ctx_row = row;
    app->files_dirty = true;
    explorer_targets_list_row(app, row);   /* RV-279 */
}

/* What the field says: the delay, "3.5 s" (RV-267: a press on it asks the number in the input card). */
static proven_u8str_view_t slidepop_delay_text(const app_state_t *app, proven_mem_mut_t buffer_view) {
    char *buffer = (char *)buffer_view.ptr;
    size_t size = (size_t)buffer_view.size;
    int n = rubraview_fmt_cut(buffer, size, "{:.1} s", PROVEN_ARG((double)app->slideshow.interval_seconds));
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = n > 0 ? (size_t)n : 0 };
}

/* RV-267 (owner, 2026-11-10: "모든 어떤 입력창들이 공통 위젯을 쓰게"): the volume and the slide show's delay typed in
   the input card (D-323), as every other value: moved, sized, OK and Cancel, modeless. */
void number_card_begin(app_state_t *app, int32_t target) {
    char now[32];
    int n = target == NUMBER_VOLUME ? rubraview_fmt_cut(now, sizeof now, "{}", PROVEN_ARG(volume_percent(app)))
                                    : rubraview_fmt_cut(now, sizeof now, "{:.1}", PROVEN_ARG((double)app->slideshow.interval_seconds));
    if (target == NUMBER_VOLUME) volpop_close(app); else slidepop_close(app);
    if (app->rename_active) rename_end(app);
    rename_field_begin(app);
    rubraview_textedit_set(&app->rename_ec.te, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)now, .size = n > 0 ? (size_t)n : 0 });
    rubraview_textedit_select_all(&app->rename_ec.te);
    app->rename_active = true;
    app->rename_is_number = true;
    app->number_target = target;
    app->rename_composing_length = 0;
    rubraview_pal_window_text_input(app->window, true);
}

void number_typed(app_state_t *app) {
    rename_insert(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)app->rename_composing, .size = app->rename_composing_length });
    app->rename_composing_length = 0;
    proven_u8str_view_t typed = rubraview_textedit_text(&app->rename_ec.te);
    double v = 0.0;
    if (app->number_target == NUMBER_VOLUME) {
        if (!rubraview_volpop_parse(typed, &v)) { osd_say(app, TU8("the volume is a percent, 0 to 100")); return; }   /* the card stays, to put it right */
        rename_end(app);
        volume_set(app, v);
    } else {
        if (!rubraview_subwin_amount(typed, &v)) { osd_say(app, TU8("the delay is a number of seconds, 0.1 to 300")); return; }
        rename_end(app);
        interval_set(app, v);
    }
}

static int slidepop_transition(const app_state_t *app) {
    int turn = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("viewer"), PROVEN_LIT("transition")));
    return turn >= 0 && turn < 4 ? turn : 1;
}

void draw_slidepop(app_state_t *app) {
    if (!app->slidepop_open) return;
    double s = rubraview_pal_window_dpi_scale(app->window);
    rubraview_rect_t f = slidepop_frame(app);
    rubraview_renderer_t *r = app->renderer;
    rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ f.x, f.y, f.width, f.height }, THEMED(SURFACE, 0xF6202020u), 5.0 * s);
    rubraview_pal_render_stroke_rect(r, (rubraview_pal_rect_t){ f.x, f.y, f.width, f.height }, COLOR_TILE_CURRENT, 1.5 * s, 5.0 * s);
    rubraview_rect_t t = rubraview_slidepop_title(f, s);
    rubraview_pal_render_draw_text(r, app->slideshow.paused ? TU8("Slide show - paused") : TU8("Slide show"),
                                   (rubraview_pal_rect_t){ t.x, t.y, t.width, t.height }, 15.0 * s, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    const char *const LABELS[3] = { T("Delay"), T("Change"), T("At the end") };
    for (int l = 0; l < 3; ++l) {
        rubraview_rect_t lr = rubraview_slidepop_label(f, s, (rubraview_slidepop_label_t)l);
        rubraview_pal_render_draw_text(r, cstr(LABELS[l]), (rubraview_pal_rect_t){ lr.x, lr.y, lr.width, lr.height },
                                       13.0 * s, THEMED(TEXT, 0xB0F0F0F0u), RUBRAVIEW_TEXT_LEFT);
    }
    int fx = slidepop_transition(app);
    bool full = rubraview_pal_window_is_fullscreen(app->window);
    for (int p = 0; p < RUBRAVIEW_SLIDEPOP_PART_COUNT; ++p) {
        rubraview_rect_t pr = rubraview_slidepop_part(f, s, (rubraview_slidepop_part_t)p);
        rubraview_pal_rect_t box = { pr.x, pr.y, pr.width, pr.height };
        bool current = false;
        char buffer[24];
        proven_u8str_view_t text = PROVEN_LIT("");
        switch ((rubraview_slidepop_part_t)p) {
            case RUBRAVIEW_SLIDEPOP_DELAY_DOWN:  text = PROVEN_LIT("-"); break;
            case RUBRAVIEW_SLIDEPOP_DELAY_UP:    text = PROVEN_LIT("+"); break;
            case RUBRAVIEW_SLIDEPOP_DELAY_FIELD: text = slidepop_delay_text(app, rubraview_mem_mut(buffer, sizeof(buffer))); break;
            case RUBRAVIEW_SLIDEPOP_FX_CUT:      text = TU8("Cut");   current = fx == 0; break;
            case RUBRAVIEW_SLIDEPOP_FX_FADE:     text = TU8("Fade");  current = fx == 1; break;
            case RUBRAVIEW_SLIDEPOP_FX_SLIDE:    text = TU8("Slide"); current = fx == 2; break;
            case RUBRAVIEW_SLIDEPOP_FX_ZOOM:     text = TU8("Zoom");  current = fx == 3; break;
            case RUBRAVIEW_SLIDEPOP_LOOP:        text = TU8("Go round");    current = app->slideshow.loop == RUBRAVIEW_LOOP_ALL; break;
            case RUBRAVIEW_SLIDEPOP_ONCE:        text = TU8("Stop on last"); current = app->slideshow.loop == RUBRAVIEW_LOOP_PLAY_ONCE; break;
            case RUBRAVIEW_SLIDEPOP_PAUSE:       text = app->slideshow.paused ? TU8("Play") : TU8("Pause"); break;
            case RUBRAVIEW_SLIDEPOP_STOP:        text = TU8("Stop"); break;
            case RUBRAVIEW_SLIDEPOP_FULL:        text = full ? TU8("Window") : TU8("Full screen"); break;
            case RUBRAVIEW_SLIDEPOP_CLOSE:       text = TU8("Close"); break;
            default: break;
        }
        bool hover = app->pointer_x >= pr.x && app->pointer_x < pr.x + pr.width && app->pointer_y >= pr.y && app->pointer_y < pr.y + pr.height;
        bool field = p == RUBRAVIEW_SLIDEPOP_DELAY_FIELD;
        rubraview_pal_render_fill_rect(r, box, field ? THEMED(SURFACE_SUNKEN, 0xFF101010u) : current ? COLOR_TILE_CURRENT : hover ? THEMED(HOVER, 0x50FFFFFFu) : THEMED(HOVER, 0x28FFFFFFu), 3.0 * s);
        rubraview_pal_render_stroke_rect(r, box, field && current ? COLOR_TILE_CURRENT : COLOR_BOX_BORDER, 1.0 * s, 3.0 * s);
        rubraview_pal_render_draw_text(r, text, box, (p <= RUBRAVIEW_SLIDEPOP_DELAY_UP && !field ? 18.0 : 13.0) * s, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
}

static void slidepop_press(app_state_t *app, double x, double y) {
    double s = rubraview_pal_window_dpi_scale(app->window);
    rubraview_rect_t f = slidepop_frame(app);
    rubraview_slidepop_part_t part = rubraview_slidepop_part_at(f, s, x, y);
    if (part == RUBRAVIEW_SLIDEPOP_NONE) {
        if (!rubraview_rect_contains(f, x, y)) slidepop_close(app);   /* a click away closes it */
        return;
    }
    switch (part) {
        case RUBRAVIEW_SLIDEPOP_DELAY_DOWN: interval_set(app, rubraview_slidepop_step(app->slideshow.interval_seconds, -1)); break;
        case RUBRAVIEW_SLIDEPOP_DELAY_UP:   interval_set(app, rubraview_slidepop_step(app->slideshow.interval_seconds, +1)); break;
        case RUBRAVIEW_SLIDEPOP_DELAY_FIELD: number_card_begin(app, NUMBER_DELAY); break;   /* RV-267: in the input card */
        case RUBRAVIEW_SLIDEPOP_FX_CUT: case RUBRAVIEW_SLIDEPOP_FX_FADE:
        case RUBRAVIEW_SLIDEPOP_FX_SLIDE: case RUBRAVIEW_SLIDEPOP_FX_ZOOM: {
            const char *const SAY[4] = { T("slides change at once"), T("slides fade into the next"),
                                                T("slides slide in"), T("slides zoom and fade") };
            int fx = (int)(part - RUBRAVIEW_SLIDEPOP_FX_CUT);
            rubraview_settings_set(&app->settings, PROVEN_LIT("viewer"), PROVEN_LIT("transition"), (double)fx);   /* Settings › Viewer › Turning a page */
            settings_took_effect(app);
            osd_say(app, cstr(SAY[fx]));
            break;
        }
        case RUBRAVIEW_SLIDEPOP_LOOP: app->slideshow.loop = RUBRAVIEW_LOOP_ALL; break;
        case RUBRAVIEW_SLIDEPOP_ONCE: app->slideshow.loop = RUBRAVIEW_LOOP_PLAY_ONCE; break;
        case RUBRAVIEW_SLIDEPOP_PAUSE:
            if (app->slideshow.paused) rubraview_slideshow_resume(&app->slideshow);
            else rubraview_slideshow_pause(&app->slideshow);
            break;
        case RUBRAVIEW_SLIDEPOP_STOP:
            slidepop_close(app);
            if (app->slideshow_running) toggle_slideshow(app);
            break;
        case RUBRAVIEW_SLIDEPOP_FULL:  handle_action(app, PROVEN_LIT("toggle_fullscreen")); break;
        case RUBRAVIEW_SLIDEPOP_CLOSE: slidepop_close(app); break;
        default: break;
    }
}

/* A press while either is open: true when it was theirs (a click away closes and is spent). */
bool popups_press(app_state_t *app, double x, double y, bool right) {
    if (app->slidepop_open) {
        if (right) { slidepop_close(app); return false; }   /* a right click elsewhere opens it there again */
        slidepop_press(app, x, y);
        return true;
    }
    if (!app->ctx_open) return false;
    ctx_layout_t L;
    ctx_layout_make(app, &L);
    if (right) { ctx_close(app); return false; }
    if (rubraview_rect_contains(L.a, x, y)) {
        int32_t row = rubraview_ctxmenu_row_at(L.a, &L.m, L.groups, L.n, x, y);
        if (row >= 0) ctx_choose(app, row);
        return true;
    }
    ctx_close(app);
    return true;
}

/* Keys while either is open: the arrows and Enter in the list, typing in the delay, Esc. */
bool popups_key(app_state_t *app, rubraview_key_combo_t combo) {
    if (volpop_key(app, combo)) return true;   /* RV-237 */
    if (app->slidepop_open) {
        if (key_is(combo, "Escape")) { slidepop_close(app); return true; }
        return false;
    }
    if (!app->ctx_open) return false;
    int32_t groups[CTX_ROWS];
    bool enabled[CTX_ROWS];
    size_t n = ctx_rows(app, groups, enabled);
    if (key_is(combo, "Escape")) { ctx_close(app); return true; }
    if (combo.key_name.size == 1 && combo.key_name.ptr[0] >= '0' && combo.key_name.ptr[0] <= '5' && !(combo.modifiers & RUBRAVIEW_MOD_CTRL)) {   /* R395: the digit with the list open, Alt or not */
        ctx_row_t rows[CTX_ROWS];
        size_t rn = ctx_row_list(app, rows);
        for (size_t i = 0; i < rn; ++i) {
            if (!proven_u8str_view_eq(rows[i].action, PROVEN_LIT("picker_rate"))) continue;
            int32_t star = combo.key_name.ptr[0] - '0';
            ctx_close(app);
            rating_set_picked(app, star);
            return true;
        }
    }
    if (key_is(combo, "Left") || key_is(combo, "Right")) {   /* R397 */
        ctx_layout_t L;
        ctx_layout_make(app, &L);
        if (app->ctx_focus < 0) app->ctx_focus = rubraview_ctxmenu_step(L.enabled, L.n, -1, +1);
        else if (L.m.split && ((size_t)app->ctx_focus >= L.m.split) == key_is(combo, "Left")) app->ctx_focus = rubraview_ctxmenu_across(L.enabled, L.n, L.m.split, app->ctx_focus);
        return true;
    }
    if (key_is(combo, "Down")) { app->ctx_focus = rubraview_ctxmenu_step(enabled, n, app->ctx_focus, +1); return true; }
    if (key_is(combo, "Up")) { app->ctx_focus = rubraview_ctxmenu_step(enabled, n, app->ctx_focus, -1); return true; }
    if (key_is(combo, "Enter")) { if (app->ctx_focus >= 0) ctx_choose(app, app->ctx_focus); return true; }
    ctx_close(app);   /* any other key: it closes, and the key does what it does */
    return false;
}

#define HINT_DELAY 0.6

bool hint_shown(const app_state_t *app) {
    return app->hint.size > 0 && rubraview_pal_time_now_seconds() - app->hint_since >= HINT_DELAY;
}

/* RV-116: the hint, below and right of the pointer, turned to stay in the window. */
/* A tile's or a menu item's hint (owner, 2026-10-17): what it does, and its
   keys, "Toolbox (T, Ctrl+T)". Its words are the hint when it has one, else
   the action's description as the key list has it. */
proven_u8str_view_t hint_with_keys(app_state_t *app, proven_u8str_view_t action, const char *said, char *buffer, size_t capacity) {
    if (action.size == 0 || capacity < 8) return PROVEN_LIT("");
    const char *words = said ? said : rubraview_action_words(action);
    if (words && !said) words = rubraview_tr(words);
    size_t at = 0;
    int n = rubraview_fmt(buffer, capacity, "{}", PROVEN_ARG(words ? words : ""));
    at = n > 0 ? ((size_t)n < capacity ? (size_t)n : capacity - 1) : 0;
    size_t keys = 0;
    for (size_t b = 0; b < app->keymap.count && keys < 3; ++b) {
        const rubraview_key_binding_t *binding = &app->keymap.bindings[b];
        if (!proven_u8str_view_eq(binding->action, action)) continue;
        for (size_t c = 0; c < binding->combo_count && keys < 3; ++c) {
            char combo[48];
            proven_u8str_view_t k = rubraview_key_combo_format(combo, sizeof(combo), binding->combos[c]);
            if (k.size == 0) continue;
            n = rubraview_fmt(buffer + at, capacity - at, "{}{}", PROVEN_ARG(keys == 0 ? (at > 0 ? "  (" : "(") : ", "), PROVEN_ARG(rubraview_bytes_view(k.ptr, (int)k.size)));
            if (n > 0) at += (size_t)n < capacity - at ? (size_t)n : capacity - at - 1;
            keys++;
        }
    }
    if (keys > 0 && at + 1 < capacity) { buffer[at++] = ')'; buffer[at] = '\0'; }
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = at };
}

void draw_hint(app_state_t *app, double win_w, double win_h) {
    if (!hint_shown(app) || app->tmenu_open) return;   /* 1.25.0: never over the ☰ pull-down's rows */
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    double font = 13.0 * dpi;
    double w = (double)app->hint.size * font * 0.52 + 20.0 * dpi;
    double tw = 0.0, th = 0.0;
    if (rubraview_pal_render_measure_text(app->renderer, app->hint, font, &tw)) w = tw + 20.0 * dpi;
    double h = 28.0 * dpi;
    /* 1.25.0: a long one in lines, never wider than most of the window (VM: the Floating Icon Group's ran off both edges) */
    double most = fmin(win_w - 8.0 * dpi, 520.0 * dpi);
    if (w > most) {
        w = most;
        if (rubraview_pal_render_measure_text_wrapped(app->renderer, app->hint, font, w - 20.0 * dpi, &tw, &th)) h = th + 12.0 * dpi;
    }
    double x = app->pointer_x + 14.0 * dpi, y = app->pointer_y + 22.0 * dpi;
    if (x + w > win_w) x = win_w - w - 4.0 * dpi;
    if (y + h > win_h) y = app->pointer_y - h - 8.0 * dpi;
    if (x < 0.0) x = 0.0;
    if (y < 0.0) y = 0.0;
    rubraview_pal_rect_t box = { x, y, w, h };
    rubraview_pal_render_fill_rect(app->renderer, box, THEMED(SURFACE_RAISED, 0xF0303030u), 3.0 * dpi);
    rubraview_pal_render_stroke_rect(app->renderer, box, COLOR_BOX_BORDER, 1.0 * dpi, 3.0 * dpi);
    rubraview_pal_rect_t words = { box.x + 10.0 * dpi, box.y, box.width - 20.0 * dpi, box.height };
    rubraview_pal_render_draw_text(app->renderer, app->hint, words, font, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
}

bool sub_tile_anchor(app_state_t *app, double *x, double *y) {
    if (app->toolbox.state == RUBRAVIEW_BOX_DETACHED) return false;
    rubraview_tile_metrics_t metrics = tile_metrics(rubraview_pal_window_dpi_scale(app->window));
    for (int32_t i = 0; i < app->toolbox_tile_count; ++i) {
        if (!proven_u8str_view_eq(app->toolbox_tiles[i].action, PROVEN_LIT("toggle_subtitles"))) continue;
        rubraview_rect_t r = rubraview_box_tile_rect(&app->toolbox, &metrics, i);
        if (r.width <= 0.0) return false;
        *x = r.x + r.width * 0.5;
        *y = r.y - 4.0 * rubraview_pal_window_dpi_scale(app->window);
        return true;
    }
    return false;
}

/* D-33: a press on the subtitle box, its buttons, or away from a selected
   box. True when the press was the box's. */
bool subbox_press(app_state_t *app, double x, double y, bool buttons_only) {
    if (!app->media || app->tracks.current_subtitle < 0) return false;
    int32_t win_w = 0, win_h = 0;
    rubraview_pal_window_get_size(app->window, &win_w, &win_h);
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    rubraview_rect_t box = subbox_geometry(app, (double)win_w, (double)win_h, NULL);
    rubraview_subbox_part_t part = rubraview_subbox_hit(&app->subbox, box, SUBBOX_BUTTON * dpi, SUBBOX_GAP * dpi,
                                                        subbox_live(app), x, y);
    /* The buttons of a selected box float over whatever is there (the
       toolbox's anchor sits right by the default place), so they are asked
       before the rest of the chrome; the body and the tap away after it. */
    if (buttons_only && (part == RUBRAVIEW_SUBBOX_NONE || part == RUBRAVIEW_SUBBOX_BODY)) return false;
    switch (part) {
        case RUBRAVIEW_SUBBOX_NONE:
            if (!app->subbox.selected) return false;
            app->subbox.selected = false;   /* the tap that lets go does nothing else */
            return true;
        case RUBRAVIEW_SUBBOX_BODY:
            app->subbox.selected = true;
            return true;
        case RUBRAVIEW_SUBBOX_SETTINGS:
            settings_open(app);
            if (app->sw->open) {
                rubraview_settings_view_set_page(&app->sw->view, RUBRAVIEW_TAB_VIDEO);
                app->sw->dirty = true;
            }
            return true;
        case RUBRAVIEW_SUBBOX_MOVE:
        case RUBRAVIEW_SUBBOX_RESIZE:
            (void)rubraview_subbox_begin_drag(&app->subbox, part, box, x, y);
            return true;
        case RUBRAVIEW_SUBBOX_CLOSE:
            if (!subs_may_leave(app)) return true;
            app->subtitle_last = app->tracks.current_subtitle;
            subtitle_select(app, -1);
            app->subbox.selected = false;
            subtitle_say(app);
            return true;
    }
    return false;
}

/* D-33, D-92: M or R held and dragged. Both write Settings > Video's
   place and size of the box, in whole percents of the window, so the
   settings page and the box never disagree. (R wrote the subtitle size
   until 0.0.47; the size is its own setting now.) */
void subbox_drag_motion(app_state_t *app, double x, double y) {
    int32_t win_w = 0, win_h = 0;
    rubraview_pal_window_get_size(app->window, &win_w, &win_h);
    if (win_w <= 0 || win_h <= 0) return;
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    rubraview_rect_t box = subbox_geometry(app, (double)win_w, (double)win_h, NULL);
    bool resizing = app->subbox.dragging == RUBRAVIEW_SUBBOX_RESIZE;
    double height = box.height;
    rubraview_subbox_drag(&app->subbox, box, x, y, (double)win_w, (double)win_h,
                          160.0 * dpi, 0.05 * (double)win_h, (double)win_h, &height);
    rubraview_rect_t moved = { app->subbox.left * (double)win_w, app->subbox.bottom * (double)win_h - height,
                               app->subbox.width * (double)win_w, height };
    app->subbox.placed = false;   /* the drag's own record is not a place to migrate */
    rubraview_subbox_place_t place = subbox_place(app);
    rubraview_subbox_place_from_rect(&place, moved, (double)win_w, (double)win_h, resizing);
    rubraview_settings_t *st = &app->settings;
    rubraview_settings_set(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_x"), floor(place.x * 100.0 + 0.5));
    rubraview_settings_set(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_y"), floor(place.y * 100.0 + 0.5));
    if (resizing) {
        rubraview_settings_set(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_width"), floor(place.width * 100.0 + 0.5));
        rubraview_settings_set(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_height"), floor(place.height * 100.0 + 0.5));
    }
    settings_took_effect(app);
}

/* The text box: renaming a file, or giving the picked files one
   extension. Drawn by the chrome and by the picker, which covers it. */
/* The OSD line. The picker covers the chrome, so it draws this itself. */
/* 1.25.0 (owner, 2026-10-20: "툴바의 진행막대 위에서 휠을 돌리면 파일이름/안내메시지 글꼴 크기"): how large the
   toolbar's file name and the messages are, from Settings › Display. */
double name_scale(const app_state_t *app) {
    double k = rubraview_settings_get(&app->settings, PROVEN_LIT("display"), PROVEN_LIT("name_scale")) / 100.0;
    return k < 0.6 ? 0.6 : k > 2.0 ? 2.0 : k;
}

/* What Shape (or a sort by length) waits for, under the button pressed: how many of how many, a bar, Esc. */
static void draw_pack_ask(app_state_t *app, double win_w, double win_h, double dpi);   /* D-267, below */
static void draw_basket_move_ask(app_state_t *app, double win_w, double win_h, double dpi);   /* RV-320, below */
static void draw_extract_done(app_state_t *app, double win_w, double win_h, double dpi);   /* RV-240, below */
static void draw_playlist_ask(app_state_t *app, double win_w, double win_h, double dpi);   /* RV-255, below */

void draw_reading(app_state_t *app, double win_w, double win_h, double dpi) {
    size_t done = 0, count = 0;
    bool sizes = true;
    if (!shape_waiting(app, &done, &count, &sizes) || count == 0) return;
    double w = 340.0 * dpi, h = 78.0 * dpi;
    rubraview_pal_rect_t box = { app->shape_x, app->shape_y + 4.0 * dpi, w, h };
    if (app->shape_x <= 0.0 && app->shape_y <= 0.0) box = (rubraview_pal_rect_t){ (win_w - w) * 0.5, win_h * 0.3, w, h };
    if (box.x + w > win_w - 8.0 * dpi) box.x = win_w - 8.0 * dpi - w;
    if (box.x < 8.0 * dpi) box.x = 8.0 * dpi;
    if (box.y + h > win_h - 8.0 * dpi) box.y = win_h - 8.0 * dpi - h;
    rubraview_pal_render_fill_rect(app->renderer, box, THEMED(SURFACE, 0xF6202020u), 4.0 * dpi);
    rubraview_pal_render_stroke_rect(app->renderer, box, COLOR_BOX_BORDER, 1.0, 4.0 * dpi);
    int pct = (int)(done * 100u / count);
    char line[128];
    int k = rubraview_fmt_cut(line, sizeof line, sizes ? T("Reading the sizes: {} / {} ({}%)") : T("Reading the lengths: {} / {} ({}%)"),
                     PROVEN_ARG((size_t)done), PROVEN_ARG((size_t)count), PROVEN_ARG((int)pct));
    rubraview_pal_rect_t text = { box.x + 12.0 * dpi, box.y + 6.0 * dpi, w - 24.0 * dpi, 26.0 * dpi };
    if (k > 0) rubraview_pal_render_draw_text(app->renderer, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)k },
                                              text, 14.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    rubraview_pal_rect_t track = { text.x, box.y + 38.0 * dpi, text.width, 8.0 * dpi };
    rubraview_pal_render_fill_rect(app->renderer, track, THEMED(HOVER, 0x60FFFFFFu), 4.0 * dpi);
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ track.x, track.y, track.width * (double)done / (double)count, track.height },
                                   COLOR_TILE_CURRENT, 4.0 * dpi);
    rubraview_pal_render_draw_text(app->renderer, TU8("Esc stops it; the choices open when it is done"),
                                   (rubraview_pal_rect_t){ text.x, box.y + 50.0 * dpi, text.width, 24.0 * dpi },
                                   12.0 * dpi, THEMED(TEXT, 0xC0F0F0F0u), RUBRAVIEW_TEXT_LEFT);
}

void draw_notice(app_state_t *app, double win_w, double win_h, double chrome_dpi) {
    draw_reading(app, win_w, win_h, chrome_dpi);
    draw_pack_ask(app, win_w, win_h, chrome_dpi);   /* D-267 */
    draw_basket_move_ask(app, win_w, win_h, chrome_dpi);   /* RV-320 */
    draw_extract_done(app, win_w, win_h, chrome_dpi);   /* RV-240 */
    draw_playlist_ask(app, win_w, win_h, chrome_dpi);   /* RV-255 */
    draw_book_ask(app, win_w, win_h, chrome_dpi);   /* RV-276 */
    if (!app->list_del_in_files) draw_list_del(app, app->renderer, win_w, win_h, chrome_dpi, app->pointer_x, app->pointer_y);   /* RV-256 */
    draw_arcadd_card(app, win_w, win_h, chrome_dpi);    /* RV-260 */
    draw_foldercard(app, win_w, win_h, chrome_dpi);     /* RV-296 */
    draw_sizecard(app, win_w, win_h, chrome_dpi);       /* RV-367 */
    draw_keycard(app, win_w, win_h, chrome_dpi);        /* R432: the key group's card, over the rest */
    draw_lyricbox_bar(app, (int32_t)win_w, (int32_t)win_h);   /* RV-369: over the page and its cover */
    draw_area(app, win_w, win_h, chrome_dpi);           /* RV-334 */
    draw_cpick(app);                                    /* RV-331 */
    draw_undo_list(app, win_w, win_h, chrome_dpi);   /* RV-376 */
    draw_noticebox(app, win_w, win_h, chrome_dpi);   /* RV-371: was a band across the window */
}

/* D-267: an older split set's parts in the way, asked about over everything (the open-file screen too). */
static void draw_pack_ask(app_state_t *app, double win_w, double win_h, double dpi) {
    if (!app->pack_ask) return;
    double box_w = 640.0 * dpi, box_h = 170.0 * dpi;
    if (box_w > win_w - 16.0 * dpi) box_w = win_w - 16.0 * dpi;
    rubraview_pal_rect_t box = { (win_w - box_w) * 0.5, (win_h - box_h) * 0.5, box_w, box_h };
    rubraview_pal_render_fill_rect(app->renderer, box, COLOR_BOX_FILL, 3.0);
    rubraview_pal_render_stroke_rect(app->renderer, box, COLOR_CLOSE_HOVER, 2.0, 3.0);
    char line[1200];
    proven_u8str_view_t set = rubraview_path_basename(proven_u8str_view_from_cstr(app->pack_ask_set));
    int n = rubraview_fmt(line, sizeof line, T("Parts of an older split {} are in the way ({} files)."), PROVEN_ARG(rubraview_bytes_view((const char *)set.ptr, (int)set.size)),
                     PROVEN_ARG((size_t)app->pack_ask_parts));
    if (n > 0) rubraview_pal_render_draw_text(app->renderer, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)(n < (int)sizeof line ? n : (int)sizeof line - 1) },
                                              (rubraview_pal_rect_t){ box.x + 12.0 * dpi, box.y + 14.0 * dpi, box.width - 24.0 * dpi, 30.0 * dpi },
                                              16.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    const char *words[2] = { T("Recycle them and compress  (Enter)"), T("Cancel  (Esc)") };
    double gap = 12.0 * dpi, bh = 52.0 * dpi, bw = (box.width - 3.0 * gap) / 2.0, by = box.y + 60.0 * dpi;
    for (int i = 0; i < 2; ++i) {
        rubraview_pal_rect_t b = { box.x + gap + (double)i * (bw + gap), by, bw, bh };
        app->pack_ask_btn[i] = b;
        bool over = pal_rect_has(b, app->pointer_x, app->pointer_y);
        rubraview_pal_render_fill_rect(app->renderer, b, i == 0 ? (over ? COLOR_CLOSE_HOVER : THEMED(DANGER, 0xC0802030u)) : over ? THEMED(HOVER, 0x50FFFFFFu) : COLOR_BOX_FILL, 3.0);
        rubraview_pal_render_stroke_rect(app->renderer, b, COLOR_BOX_BORDER, 1.0, 3.0);
        rubraview_pal_render_draw_text(app->renderer, cstr(words[i]), b, 15.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
    rubraview_pal_render_draw_text(app->renderer, TU8("They would be read as part of the new set; the Recycle Bin can give them back."),
                                   (rubraview_pal_rect_t){ box.x, by + bh + 12.0 * dpi, box.width, 26.0 * dpi },
                                   13.0 * dpi, THEMED(TEXT, 0xB0F0F0F0u), RUBRAVIEW_TEXT_CENTER);
}

/* RV-320 (D-402; owner: "경고와 확인을 거칩시다"): a basket's Move here takes an archive's entries out of it: asked first. */
static void draw_basket_move_ask(app_state_t *app, double win_w, double win_h, double dpi) {
    if (!app->basket_move_ask) return;
    double box_w = 680.0 * dpi, box_h = 196.0 * dpi;
    if (box_w > win_w - 16.0 * dpi) box_w = win_w - 16.0 * dpi;
    rubraview_pal_rect_t box = { (win_w - box_w) * 0.5, (win_h - box_h) * 0.5, box_w, box_h };
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ 0.0, 0.0, win_w, win_h }, THEMED(SHADE, 0x90000000u), 0.0);
    rubraview_pal_render_fill_rect(app->renderer, box, COLOR_BOX_FILL, 3.0);
    rubraview_pal_render_stroke_rect(app->renderer, box, COLOR_CLOSE_HOVER, 2.0, 3.0);
    char line[600];
    int n = rubraview_fmt(line, sizeof line, T("Move {} items out of their archives?"), PROVEN_ARG(app->basket_move_entries));
    if (n > 0) rubraview_pal_render_draw_text(app->renderer, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)(n < (int)sizeof line ? n : (int)sizeof line - 1) },
                                              (rubraview_pal_rect_t){ box.x + 12.0 * dpi, box.y + 12.0 * dpi, box.width - 24.0 * dpi, 30.0 * dpi },
                                              17.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    rubraview_pal_render_draw_text(app->renderer, TU8("Each archive is written again without them; the old one is kept and Ctrl+Z in its folder brings it back."),
                                   (rubraview_pal_rect_t){ box.x + 12.0 * dpi, box.y + 44.0 * dpi, box.width - 24.0 * dpi, 24.0 * dpi },
                                   13.0 * dpi, THEMED(WARNING, 0xFFFFC870u), RUBRAVIEW_TEXT_CENTER);
    const char *words[2] = { T("Move them out  (Enter)"), T("Cancel  (Esc)") };
    double gap = 12.0 * dpi, bh = 52.0 * dpi, bw = (box.width - 3.0 * gap) / 2.0, by = box.y + 80.0 * dpi;
    for (int i = 0; i < 2; ++i) {
        rubraview_pal_rect_t b = { box.x + gap + (double)i * (bw + gap), by, bw, bh };
        app->basket_move_btn[i] = b;
        bool over = pal_rect_has(b, app->pointer_x, app->pointer_y);
        rubraview_pal_render_fill_rect(app->renderer, b, i == 0 ? (over ? COLOR_CLOSE_HOVER : THEMED(DANGER, 0xC0802030u)) : over ? THEMED(HOVER, 0x50FFFFFFu) : COLOR_BOX_FILL, 3.0);
        rubraview_pal_render_stroke_rect(app->renderer, b, COLOR_BOX_BORDER, 1.0, 3.0);
        rubraview_pal_render_draw_text(app->renderer, cstr(words[i]), b, 15.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
    rubraview_pal_render_draw_text(app->renderer, TU8("Those not written out whole (a name already there, a failure) stay in the archive and the basket."),
                                   (rubraview_pal_rect_t){ box.x, by + bh + 10.0 * dpi, box.width, 24.0 * dpi },
                                   13.0 * dpi, THEMED(TEXT, 0xB0F0F0F0u), RUBRAVIEW_TEXT_CENTER);
}

bool basket_move_ask_press(app_state_t *app, double x, double y) {
    if (!app->basket_move_ask) return false;
    if (pal_rect_has(app->basket_move_btn[0], x, y)) basket_move_answer(app, true);
    else if (pal_rect_has(app->basket_move_btn[1], x, y)) basket_move_answer(app, false);
    return true;   /* nothing under it while it asks */
}

/* RV-240: an extraction done, the card asks what next — the folder here, in Explorer, or nothing (the RV-238 card's look) */
static void draw_extract_done(app_state_t *app, double win_w, double win_h, double dpi) {
    if (!app->extract_done) return;
    double cw = fmin(600.0 * dpi, win_w - 16.0 * dpi), ch = 196.0 * dpi, pad = 20.0 * dpi;
    rubraview_pal_rect_t card = { (win_w - cw) * 0.5, (win_h - ch) * 0.45, cw, ch };
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ 0.0, 0.0, win_w, win_h }, THEMED(SHADE, 0x90000000u), 0.0);
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ card.x + 3.0 * dpi, card.y + 5.0 * dpi, cw, ch }, THEMED(SHADE, 0x60000000u), 8.0 * dpi);
    rubraview_pal_render_fill_rect(app->renderer, card, THEMED(SURFACE_RAISED, 0xFA242424u), 8.0 * dpi);
    rubraview_pal_render_stroke_rect(app->renderer, card, COLOR_BOX_BORDER, 1.0 * dpi, 8.0 * dpi);
    rubraview_pal_rect_t tr = { card.x + pad, card.y + pad - 4.0 * dpi, cw - 2.0 * pad, 30.0 * dpi };
    proven_u8str_view_t title = TU8("Extracted");
    rubraview_pal_render_draw_text(app->renderer, title, tr, 18.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    rubraview_pal_render_draw_text(app->renderer, title, (rubraview_pal_rect_t){ tr.x + 0.6 * dpi, tr.y, tr.width, tr.height }, 18.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    rubraview_pal_render_draw_text(app->renderer, cstr(app->extract_done_line), (rubraview_pal_rect_t){ tr.x, tr.y + 30.0 * dpi, tr.width, 22.0 * dpi },
                                   14.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    char fit[1200];
    proven_u8str_view_t path = files_fit_text(fit, sizeof fit, cstr(app->extract_done_path), tr.width, 13.0 * dpi);
    rubraview_pal_render_draw_text(app->renderer, path, (rubraview_pal_rect_t){ tr.x, tr.y + 54.0 * dpi, tr.width, 22.0 * dpi },
                                   13.0 * dpi, THEMED(TEXT, 0xB0F0F0F0u), RUBRAVIEW_TEXT_LEFT);
    const char *words[3] = { T("Open it here"), T("Show in Explorer"), T("Close") };
    double bh = 38.0 * dpi, gap = 10.0 * dpi, bw[3], total = 0.0;
    for (int i = 0; i < 3; ++i) {
        double tw = 0.0;
        (void)rubraview_pal_render_measure_text(app->renderer, cstr(words[i]), 14.0 * dpi, &tw);
        bw[i] = fmax(104.0 * dpi, tw + 36.0 * dpi);
        total += bw[i] + (i ? gap : 0.0);
    }
    double x = card.x + cw - pad - total, y = card.y + ch - pad - bh;
    for (int i = 0; i < 3; ++i) {
        rubraview_pal_rect_t b = { x, y, bw[i], bh };
        app->extract_done_btn[i] = b;
        bool over = pal_rect_has(b, app->pointer_x, app->pointer_y);
        rubraview_pal_render_fill_rect(app->renderer, b, i == 0 ? COLOR_TILE_CURRENT : over ? THEMED(HOVER, 0x50FFFFFFu) : COLOR_TILE_FILL, 5.0 * dpi);
        if (i == 0 && over) rubraview_pal_render_fill_rect(app->renderer, b, THEMED(HOVER, 0x30FFFFFFu), 5.0 * dpi);
        if (i > 0) rubraview_pal_render_stroke_rect(app->renderer, b, COLOR_BOX_BORDER, 1.0, 5.0 * dpi);
        rubraview_pal_render_draw_text(app->renderer, cstr(words[i]), b, 14.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
        x += bw[i] + gap;
    }
}

void extract_done_answer(app_state_t *app, int which) {
    if (!app->extract_done) return;
    app->extract_done = false;
    proven_u8str_view_t path = app_keep(app, cstr(app->extract_done_path));
    if (which == 0) {   /* the folder in the open-file screen */
        if (picker_in_archive(app)) picker_leave_archive(app);
        if (!app->picker_open) handle_action(app, PROVEN_LIT("open_picker"));
        picker_navigate_then(app, path, &(picker_after_t){ .focus = PICKER_FOCUS_TOP });
    } else if (which == 1) {   /* Windows' own Explorer */
        if (!rubraview_pal_shell_open_folder(path, false)) osd_say(app, TU8("Explorer could not show the folder"));
    }
}

bool extract_done_press(app_state_t *app, double x, double y) {
    if (!app->extract_done) return false;
    for (int i = 0; i < 3; ++i) if (pal_rect_has(app->extract_done_btn[i], x, y)) { extract_done_answer(app, i); return true; }
    return true;   /* nothing under it while it asks */
}

/* RV-255 (owner, 2026-11-08: "자체 탐색기에서 재생목록 파일을 열려고 하면, 텍스트 에디터로 열기 / 현재 재생목록에 추가하기 / 이 재생목록으로 교체 이렇게 선택하도록 하자."): a playlist chosen in the open-file screen asks how it is opened — as
   text in Windows' editor, its files added to the list being read, or in place of that list; Esc leaves it. The
   card's look is RV-240's; its buttons wrap to a second line in a narrow window. */
void playlist_ask_open(app_state_t *app, proven_u8str_view_t path) {
    if (path.size == 0 || path.size >= sizeof app->playlist_ask_path) return;
    proven_sys_mem_copy(app->playlist_ask_path, path.ptr, path.size);
    app->playlist_ask_path[path.size] = '\0';
    app->playlist_ask = true;
}

static void draw_playlist_ask(app_state_t *app, double win_w, double win_h, double dpi) {
    if (!app->playlist_ask) return;
    double cw = fmin(640.0 * dpi, win_w - 16.0 * dpi), pad = 20.0 * dpi, bh = 38.0 * dpi, gap = 10.0 * dpi;
    const char *words[4] = { T("Edit it as text"), T("Add to the current list"), T("Open in place of the list"), T("Cancel") };
    double bw[4];
    for (int i = 0; i < 4; ++i) {
        double tw = 0.0;
        (void)rubraview_pal_render_measure_text(app->renderer, cstr(words[i]), 14.0 * dpi, &tw);
        bw[i] = fmin(fmax(96.0 * dpi, tw + 32.0 * dpi), cw - 2.0 * pad);
    }
    uint32_t line_of[4];
    double x_of[4];
    size_t lines = rubraview_flow_inline(bw, 4, gap, cw - 2.0 * pad, line_of, x_of);   /* RV-248's flow */
    double ch = pad + 30.0 * dpi + 26.0 * dpi + 14.0 * dpi + (double)lines * (bh + gap) - gap + pad;
    rubraview_pal_rect_t card = { (win_w - cw) * 0.5, (win_h - ch) * 0.45, cw, ch };
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ 0.0, 0.0, win_w, win_h }, THEMED(SHADE, 0x90000000u), 0.0);
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ card.x + 3.0 * dpi, card.y + 5.0 * dpi, cw, ch }, THEMED(SHADE, 0x60000000u), 8.0 * dpi);
    rubraview_pal_render_fill_rect(app->renderer, card, THEMED(SURFACE_RAISED, 0xFA242424u), 8.0 * dpi);
    rubraview_pal_render_stroke_rect(app->renderer, card, COLOR_BOX_BORDER, 1.0 * dpi, 8.0 * dpi);
    rubraview_pal_rect_t tr = { card.x + pad, card.y + pad - 4.0 * dpi, cw - 2.0 * pad, 30.0 * dpi };
    proven_u8str_view_t title = TU8("A playlist: how is it opened?");
    rubraview_pal_render_draw_text(app->renderer, title, tr, 18.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    rubraview_pal_render_draw_text(app->renderer, title, (rubraview_pal_rect_t){ tr.x + 0.6 * dpi, tr.y, tr.width, tr.height }, 18.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    char fit[1200];
    proven_u8str_view_t name = files_fit_text(fit, sizeof fit, rubraview_path_basename(cstr(app->playlist_ask_path)), tr.width, 13.0 * dpi);
    rubraview_pal_render_draw_text(app->renderer, name, (rubraview_pal_rect_t){ tr.x, tr.y + 30.0 * dpi, tr.width, 22.0 * dpi },
                                   13.0 * dpi, THEMED(TEXT, 0xB0F0F0F0u), RUBRAVIEW_TEXT_LEFT);
    double y0 = tr.y + 30.0 * dpi + 26.0 * dpi + 14.0 * dpi;
    for (int i = 0; i < 4; ++i) {
        rubraview_pal_rect_t b = { card.x + pad + x_of[i], y0 + (double)line_of[i] * (bh + gap), bw[i], bh };
        app->playlist_ask_btn[i] = b;
        bool over = pal_rect_has(b, app->pointer_x, app->pointer_y), main = i == 2;   /* Enter's: in place of the list */
        rubraview_pal_render_fill_rect(app->renderer, b, main ? COLOR_TILE_CURRENT : over ? THEMED(HOVER, 0x50FFFFFFu) : COLOR_TILE_FILL, 5.0 * dpi);
        if (main && over) rubraview_pal_render_fill_rect(app->renderer, b, THEMED(HOVER, 0x30FFFFFFu), 5.0 * dpi);
        if (!main) rubraview_pal_render_stroke_rect(app->renderer, b, COLOR_BOX_BORDER, 1.0, 5.0 * dpi);
        rubraview_pal_render_draw_text(app->renderer, cstr(words[i]), b, 14.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
}

void playlist_ask_answer(app_state_t *app, int which) {
    if (!app->playlist_ask) return;
    app->playlist_ask = false;
    proven_u8str_view_t path = app_keep(app, cstr(app->playlist_ask_path));
    if (which == 0) {
        if (!rubraview_pal_shell_edit_text(path)) osd_say(app, TU8("no text editor could be started"));
    } else if (which == 1) {
        playlist_add(app, path, true);   /* R438.6: the open-file screen stays until the list is read: Cancel goes back */
    } else if (which == 2) {
        open_path(app, path);
    }
}

bool playlist_ask_press(app_state_t *app, double x, double y) {
    if (!app->playlist_ask) return false;
    for (int i = 0; i < 4; ++i) if (pal_rect_has(app->playlist_ask_btn[i], x, y)) { playlist_ask_answer(app, i); return true; }
    return true;   /* nothing under it while it asks */
}

/* RV-256 (D-308): RV-117's question about a file of the list, on a card of the window's own (D-267's look); No is
   the default. */
void draw_list_del(app_state_t *app, rubraview_renderer_t *r, double win_w, double win_h, double dpi, double px, double py) {
    if (!app->list_del_ask) return;
    double box_w = fmin(640.0 * dpi, win_w - 16.0 * dpi), box_h = 196.0 * dpi;
    rubraview_pal_rect_t box = { (win_w - box_w) * 0.5, (win_h - box_h) * 0.5, box_w, box_h };
    rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ 0.0, 0.0, win_w, win_h }, THEMED(SHADE, 0x90000000u), 0.0);
    rubraview_pal_render_fill_rect(r, box, COLOR_BOX_FILL, 3.0);
    rubraview_pal_render_stroke_rect(r, box, COLOR_CLOSE_HOVER, 2.0, 3.0);
    rubraview_pal_render_draw_text(r, TU8("Move this file to the recycle bin?"),
                                   (rubraview_pal_rect_t){ box.x + 12.0 * dpi, box.y + 12.0 * dpi, box.width - 24.0 * dpi, 28.0 * dpi },
                                   17.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    char fit[1200];
    proven_u8str_view_t name = files_fit_text(fit, sizeof fit, rubraview_path_basename(cstr(app->list_del_path)), box.width - 24.0 * dpi, 14.0 * dpi);
    rubraview_pal_render_draw_text(r, name, (rubraview_pal_rect_t){ box.x + 12.0 * dpi, box.y + 42.0 * dpi, box.width - 24.0 * dpi, 24.0 * dpi },
                                   14.0 * dpi, THEMED(TEXT, 0xD0F0F0F0u), RUBRAVIEW_TEXT_CENTER);
    const char *words[2] = { T("Recycle it  (Y)"), T("Keep it  (Esc)") };
    double gap = 12.0 * dpi, bh = 48.0 * dpi, bw = (box.width - 3.0 * gap) / 2.0, by = box.y + 76.0 * dpi;
    for (int i = 0; i < 2; ++i) {
        rubraview_pal_rect_t b = { box.x + gap + (double)i * (bw + gap), by, bw, bh };
        app->list_del_btn[i] = b;
        bool over = pal_rect_has(b, px, py);
        rubraview_pal_render_fill_rect(r, b, i == 0 ? (over ? COLOR_CLOSE_HOVER : THEMED(DANGER, 0xC0802030u)) : over ? THEMED(HOVER, 0x50FFFFFFu) : COLOR_BOX_FILL, 3.0);
        rubraview_pal_render_stroke_rect(r, b, COLOR_BOX_BORDER, 1.0, 3.0);
        rubraview_pal_render_draw_text(r, cstr(words[i]), b, 15.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
    rubraview_pal_render_draw_text(r, TU8("It leaves the list and its folder; the recycle bin can give it back."),
                                   (rubraview_pal_rect_t){ box.x, by + bh + 12.0 * dpi, box.width, 26.0 * dpi },
                                   13.0 * dpi, THEMED(TEXT, 0xB0F0F0F0u), RUBRAVIEW_TEXT_CENTER);
}

/* Y recycles the file; Enter, N and Esc keep it; no other key does anything while it asks. */
bool list_del_key(app_state_t *app, rubraview_key_combo_t combo) {
    if (!app->list_del_ask) return false;
    if (key_is(combo, "Y")) list_delete_answer(app, true);
    else if (key_is(combo, "Enter") || key_is(combo, "N") || key_is(combo, "Escape")) list_delete_answer(app, false);
    return true;
}

bool list_del_press(app_state_t *app, double x, double y) {
    if (!app->list_del_ask) return false;
    for (int i = 0; i < 2; ++i) if (pal_rect_has(app->list_del_btn[i], x, y)) { list_delete_answer(app, i == 0); return true; }
    return true;   /* nothing under it while it asks */
}

bool pack_ask_press(app_state_t *app, double x, double y) {
    if (!app->pack_ask) return false;
    if (pal_rect_has(app->pack_ask_btn[0], x, y)) archwork_pack_ask_answer(app, true);
    else if (pal_rect_has(app->pack_ask_btn[1], x, y)) archwork_pack_ask_answer(app, false);
    return true;   /* nothing under it while it asks */
}

/* RV-265 (R296): the box as a modeless card. Which kind of question it is (its place is kept by kind), -1 for the
   boxes that are fields of their own screens: the open-file screen's path and filter, the Compress window. */
int32_t card_kind_now(const app_state_t *app) {
    if (!app->rename_active || app->rename_is_path || app->rename_is_filter) return -1;
    if (app->rename_is_find) return CARD_FIND;
    if (app->rename_is_listfilter) return CARD_LIST_FILTER;
    if (app->rename_is_target) return CARD_TARGET;
    if (app->rename_is_extract) return CARD_EXTRACT;
    if (app->rename_is_extension) return CARD_EXTENSIONS;
    if (app->rename_is_password) return CARD_PASSWORD;
    if (app->rename_is_address) return CARD_ADDRESS;
    if (app->rename_is_lyrics) return CARD_LYRICS;   /* RV-323 */
    if (app->rename_is_exif) return CARD_EXIF;   /* RV-336 */
    if (app->rename_is_apply) return CARD_COPIES;
    if (app->rename_is_mark) return CARD_VALUE;   /* RV-324 */
    if (app->rename_is_number) return app->number_target == NUMBER_VOLUME ? CARD_VOLUME : CARD_DELAY;   /* RV-267 */
    if (app->rename_is_value || app->rename_is_gmic || app->rename_is_ffmpeg || app->batch_typing) return CARD_VALUE;
    if (app->rename_is_archive) return CARD_ARCHIVE_PAGE;
    if (app->rename_is_picker || app->rename_is_newfolder) return CARD_PICKER_NAME;
    if (app->rename_favorite >= 0) return CARD_FAVORITE;
    return CARD_RENAME;
}

static const char *const CARD_KEY[CARD_KINDS] = { "rename", "archive_page", "name", "extensions", "target", "extract", "password",
                                                  "find", "list_filter", "address", "lyrics", "copies", "value", "favorite", "size", "progress",
                                                  "volume", "delay", "repeat" };
const char *card_kind_key(int32_t kind) { return kind >= 0 && kind < CARD_KINDS ? CARD_KEY[kind] : ""; }

/* What the window had in hand when the card opened: the page, the open-file screen's folder and listing. A card
   that acts on it (a page of an archive renamed, a name in the open-file screen, the extensions or the folder for
   the files picked) closes when the window moves on, rather than act on what came after. */
static uint64_t card_subject_now(app_state_t *app) {
    uint64_t h = 1469598103934665603ull;
    proven_u8str_view_t parts[2] = { current_file_path(app), app->picker_dir };
    for (int k = 0; k < 2; ++k)
        for (size_t i = 0; i < parts[k].size; ++i) { h ^= parts[k].ptr[i]; h *= 1099511628211ull; }
    uint64_t more[3] = { (uint64_t)(int64_t)current_page_index(app), app->picker_open ? 1u : 0u, (uint64_t)app->picker_listing.count };
    for (int k = 0; k < 3; ++k) { h ^= more[k]; h *= 1099511628211ull; }
    return h;
}

static bool card_bound(int32_t kind) {
    return kind == CARD_ARCHIVE_PAGE || kind == CARD_PICKER_NAME || kind == CARD_EXTENSIONS || kind == CARD_TARGET;
}

/* The keyboard is the box's: no card, or the card has the focus. */
bool rename_has_keys(const app_state_t *app) {
    return app->rename_active && (!app->card.open || app->card.focused);
}

bool rename_has_keys_in(const app_state_t *app, int32_t host) {
    if (!app->rename_active) return false;
    if (app->card.open) return app->card.focused && app->card_host == host;
    if (host == CARD_HOST_MAIN) {
        if (app->batch_typing) return false;
        if (app->edit_window && edit_panel_open(app) && (app->rename_is_value || app->rename_is_apply || app->rename_is_mark)) return false;
    }
    return true;
}

/* The card goes with its box; where it was is kept for the next of its kind. */
void card_close_keep(app_state_t *app) {
    if (app->card.open && app->card_kind >= 0 && app->card_kind < CARD_KINDS && app->card_host_w > 0.0)
        app->card_kept[app->card_kind] = rubraview_card_share_of(&app->card, app->card_host_w, app->card_host_h);
    rubraview_card_close(&app->card);
    app->card_kind = -1;
    app->card_inline_mode = 0;
    app->card_for_len = 0;
}

bool card_motion(app_state_t *app, int32_t host, double x, double y) {
    if (app->ab_card.open && app->ab_card.drag != 0 && host == CARD_HOST_MAIN) {   /* RV-267: the A-B card */
        int32_t w = 0, h = 0;
        rubraview_pal_window_get_size(app->window, &w, &h);
        (void)rubraview_card_motion(&app->ab_card, x, y, (double)w, (double)h);
        return true;
    }
    if (app->prog_card.open && app->prog_card.drag != 0 && host == CARD_HOST_MAIN) {   /* RV-268: the progress card */
        (void)rubraview_card_motion(&app->prog_card, x, y, app->prog_host_w, app->prog_host_h);
        return true;
    }
    if (app->px_card.open && app->px_card.drag != 0 && host == app->px_card_host) {   /* the size box's card */
        (void)rubraview_card_motion(&app->px_card, x, y, app->px_card_host_w, app->px_card_host_h);
        return true;
    }
    if (!app->card.open || app->card.drag == 0 || host != app->card_host) return false;
    (void)rubraview_card_motion(&app->card, x, y, app->card_host_w, app->card_host_h);
    return true;
}

bool card_release(app_state_t *app, int32_t host) {
    if (app->ab_card.open && host == CARD_HOST_MAIN && rubraview_card_release(&app->ab_card)) return true;
    if (app->prog_card.open && host == CARD_HOST_MAIN && rubraview_card_release(&app->prog_card)) return true;
    if (app->px_card.open && host == app->px_card_host && rubraview_card_release(&app->px_card)) return true;
    if (host != app->card_host) return false;
    return rubraview_card_release(&app->card);
}

/* Once a pass: a card for what the window has left closes, saying so; a plain rename's file gone, the same. */
void card_watch(app_state_t *app) {
    if (!app->card.open || !app->rename_active) return;
    int32_t kind = app->card_kind;
    bool gone = false;
    if (card_bound(kind) && card_subject_now(app) != app->card_subject) gone = true;
    if (kind == CARD_RENAME && app->card_for_len > 0) {
        double now = rubraview_pal_time_now_seconds();
        if (now - app->card_checked_at >= 1.0) {
            app->card_checked_at = now;
            gone = !rubraview_pal_fs_exists((proven_u8str_view_t){ .ptr = (const proven_byte_t *)app->card_for, .size = app->card_for_len });
        }
    }
    if (!gone) return;
    if (app->rename_is_extract) archwork_extract_dest_dropped(app);
    rename_end(app);
    osd_say(app, TU8("the box closed: what it was for is no longer there"));
}

/* A card opened in a host: its kind's place if kept, else where it always came. */
static void card_open_in(app_state_t *app, int32_t kind, double win_w, double win_h, double want_w, double want_h, bool live, double dpi) {
    rubraview_card_t *cd = &app->card;
    cd->margin = 8.0 * dpi;
    cd->edge = 6.0 * dpi;
    cd->title_height = 46.0 * dpi;
    cd->grip_width = 0.0;
    const rubraview_card_share_t *kept = &app->card_kept[kind];
    double rise = 0.45;
    if (live) {   /* what it filters stays in sight: near the top */
        double room = win_h - want_h;
        rise = room > 1.0 ? fmin(1.0, (app->rename_is_find ? 96.0 : 60.0) * dpi / room) : 0.0;
    }
    rubraview_card_open(cd, win_w, win_h, want_w, want_h, rise, kept);
    /* Edit to all asks with Edit open: the card goes left of its panel, the first time. */
    if (!rubraview_card_share_valid(kept) && edit_panel_open(app) && !app->edit_window && app->panel.open &&
        cd->rect.x + cd->rect.width > app->panel.bounds.x && app->panel.bounds.x > cd->rect.width)
        cd->rect.x = (app->panel.bounds.x - cd->rect.width) * 0.5;
    app->card_kind = kind;
    app->card_subject = card_subject_now(app);
    app->card_checked_at = rubraview_pal_time_now_seconds();
}

/* RV-238 (owner, 2026-11-07: "파일이름이나 텍스트를 입력받을 때 모양이 조금 성의가 없어요. 잘 다듬어진 팝업창을 띄우거나 해서 좀
   다듬어 주세요"): what the box is for, as its card's title and the line under it. */
static void rename_card_words(const app_state_t *app, char *title, size_t capacity, const char **hint) {
    const char *t = T("Rename");
    *hint = T("The whole name, its extension too  ·  Enter renames  ·  Esc leaves it");
    if (app->card_for_len > 0 && card_kind_now(app) == CARD_RENAME) {   /* RV-265: the card names the file it is for */
        proven_u8str_view_t name = rubraview_path_basename((proven_u8str_view_t){ .ptr = (const proven_byte_t *)app->card_for, .size = app->card_for_len });
        rubraview_fmt(title, capacity, T("Rename {}"), PROVEN_ARG(rubraview_bytes_view(name.ptr, (int)name.size)));
        return;
    }
    if (app->rename_is_find) { t = T("Find"); *hint = T("Enter or Ctrl+G the next  ·  Shift+Enter back  ·  Esc closes"); }
    else if (app->rename_is_listfilter) { t = T("Filter the list"); *hint = T("The list shows the names holding this  ·  Esc shows them all"); }
    else if (app->rename_is_target) {
        t = app->target_moving ? T("Move to which folder?") : T("Copy to which folder?");
        *hint = T("Enter  ·  Ctrl+O browses  ·  a folder not there yet is made");
    } else if (app->rename_is_extract) {   /* RV-240 */
        t = T("Extract into which folder?");
        int mode = archwork_dest_wait_mode();   /* RV-320: what this extraction will do, not the setting */
        *hint = mode == RUBRAVIEW_EXTRACT_AS_IS ? T("What was picked goes straight into it  ·  Ctrl+O browses")
              : mode == RUBRAVIEW_EXTRACT_SMART ? T("A folder of the archive's name is made in it when it holds more than one thing  ·  Ctrl+O browses")
              : T("A folder of the archive's name is made in it  ·  Ctrl+O browses");
    } else if (app->rename_is_extension) { t = T("Change extensions"); *hint = T("A new one for each  ·  Tab: the next row"); }
    else if (app->rename_is_password) {
        proven_u8str_view_t name = rubraview_path_basename((proven_u8str_view_t){ .ptr = (const proven_byte_t *)app->password_for, .size = app->password_for_len });
        rubraview_fmt(title, capacity, T("Password for {}"), PROVEN_ARG(rubraview_bytes_view(name.ptr, (int)name.size)));
        *hint = T("Enter opens  ·  the eye shows it as typed  ·  Esc leaves it");
        return;
    }
    else if (app->rename_is_address) { t = T("Add a station"); *hint = T("Its address, then a space and its title if you like"); }
    else if (app->rename_is_lyrics) { t = T("Find lyrics online"); *hint = T("The artist and the title, or any words of it  ·  Enter looks at LRCLIB  ·  Esc leaves it"); }
    else if (app->rename_is_exif && exif_type_target() == EXIF_TYPE_PLACE) { t = T("Position"); *hint = T("Latitude, longitude and, if you like, metres: 37.5665, 126.9780, 38  ·  Enter writes it  ·  Esc leaves it"); }
    else if (app->rename_is_exif && exif_type_target() == EXIF_TYPE_SHIFT) { t = T("Move the dates taken"); *hint = T("By how much: +1h, -9h30m, +2d  ·  Enter writes it into each  ·  Esc leaves them"); }
    else if (app->rename_is_exif) { t = T("Date taken"); *hint = T("2024-05-01 13:22:07, or moved by +1h, -9h30m, +2d  ·  Enter writes it  ·  Esc leaves it"); }
    else if (app->rename_is_apply) { t = T("Name of the copies"); *hint = T("* is the picture's own name: *_edit, edited_*"); }
    else if (app->rename_is_mark) { t = T("Words on the picture"); *hint = T("// breaks the line  ·  Enter keeps them  ·  Esc leaves them"); }
    else if (app->rename_is_number && app->number_target == NUMBER_VOLUME) { t = T("Volume"); *hint = T("A percent, 0 to 100  ·  Enter keeps it  ·  Esc leaves it"); }
    else if (app->rename_is_number) { t = T("Slide show delay"); *hint = T("Seconds, 0.1 to 300  ·  Enter keeps it  ·  Esc leaves it"); }
    else if (app->rename_is_value || app->rename_is_gmic || app->rename_is_ffmpeg || app->batch_typing) {
        t = T("Type it"); *hint = T("Enter keeps it  ·  Esc leaves it");
    }
    else if (app->rename_is_archive) { t = T("Rename the page"); *hint = T("Inside the archive  ·  Enter renames  ·  Esc leaves it"); }
    else if (app->rename_is_picker) { t = T("Name"); *hint = T("Enter keeps it  ·  Esc leaves it"); }
    else if (app->rename_is_newfolder) { t = T("New folder"); *hint = T("Its name  ·  Enter makes it  ·  Esc leaves it"); }   /* RV-327 */
    rubraview_fmt(title, capacity, "{}", PROVEN_ARG(t));
}

rubraview_cursor_shape_t card_cursor_for_part(int32_t part) {
    if (part == RUBRAVIEW_CARD_TITLE) return RUBRAVIEW_CURSOR_MOVE;
    if (part == (RUBRAVIEW_CARD_LEFT | RUBRAVIEW_CARD_TOP) || part == (RUBRAVIEW_CARD_RIGHT | RUBRAVIEW_CARD_BOTTOM))
        return RUBRAVIEW_CURSOR_SIZE_NWSE;
    if (part == (RUBRAVIEW_CARD_RIGHT | RUBRAVIEW_CARD_TOP) || part == (RUBRAVIEW_CARD_LEFT | RUBRAVIEW_CARD_BOTTOM))
        return RUBRAVIEW_CURSOR_SIZE_NESW;
    if ((part & (RUBRAVIEW_CARD_LEFT | RUBRAVIEW_CARD_RIGHT)) != 0) return RUBRAVIEW_CURSOR_SIZE_WE;
    if ((part & (RUBRAVIEW_CARD_TOP | RUBRAVIEW_CARD_BOTTOM)) != 0) return RUBRAVIEW_CURSOR_SIZE_NS;
    return RUBRAVIEW_CURSOR_ARROW;
}

static rubraview_cursor_shape_t one_card_cursor(const rubraview_card_t *cd, double x, double y) {
    int32_t part = cd->drag != 0 ? cd->drag : rubraview_card_hit(cd, x, y);
    return card_cursor_for_part(part);
}

rubraview_cursor_shape_t card_hover_cursor(const app_state_t *app, int32_t host, double x, double y) {
    if (app->ab_card.open && host == CARD_HOST_MAIN) {
        if (app->ab_card.drag != 0 || rubraview_card_hit(&app->ab_card, x, y) != RUBRAVIEW_CARD_OUTSIDE)
            return one_card_cursor(&app->ab_card, x, y);
    }
    if (app->prog_card.open && host == CARD_HOST_MAIN) {
        if (app->prog_card.drag != 0 || rubraview_card_hit(&app->prog_card, x, y) != RUBRAVIEW_CARD_OUTSIDE)
            return one_card_cursor(&app->prog_card, x, y);
    }
    if (app->px_card.open && host == app->px_card_host) {
        if (app->px_card.drag != 0 || rubraview_card_hit(&app->px_card, x, y) != RUBRAVIEW_CARD_OUTSIDE)
            return one_card_cursor(&app->px_card, x, y);
    }
    if (app->card.open && host == app->card_host) {
        if (app->card.drag != 0 || rubraview_card_hit(&app->card, x, y) != RUBRAVIEW_CARD_OUTSIDE)
            return one_card_cursor(&app->card, x, y);
    }
    return RUBRAVIEW_CURSOR_ARROW;
}

void draw_editbar_grip(rubraview_renderer_t *r, rubraview_pal_rect_t grip, bool hovered, bool dragging, double dpi) {
    if (grip.width <= 0.0 || grip.height <= 0.0) return;
    double round = 2.0 * dpi;
    if (dragging || hovered)
        rubraview_pal_render_fill_rect(r, grip, dragging ? THEMED(HOVER, 0x40FFFFFFu) : THEMED(HOVER, 0x28FFFFFFu), round);
    double d = fmax(2.0, 2.0 * dpi), gx = fmax(3.5, 4.0 * dpi), gy = fmax(4.0, 5.0 * dpi);
    double sx = grip.x + (grip.width - d - gx) * 0.5, sy = grip.y + (grip.height - 2.0 * gy - d) * 0.5;
    uint32_t col = (hovered || dragging) ? THEMED(TEXT, 0xE8F0F0F0u) : THEMED(TEXT, 0x90C8C8C8u);
    for (int row = 0; row < 3; ++row) {
        for (int col_i = 0; col_i < 2; ++col_i) {
            rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ sx + (double)col_i * gx, sy + (double)row * gy, d, d }, col, 0.0);
        }
    }
}

void draw_editbar_button(rubraview_renderer_t *r, rubraview_pal_rect_t b, int style, uint32_t icon, const char *fallback,
                         const char *word, bool hovered, bool active, double dpi) {
    if (b.width <= 0.0 || b.height <= 0.0) return;
    double round = 2.0 * dpi;
    uint32_t fill = style == 1 ? COLOR_TILE_CURRENT
                  : style == 2 ? (hovered ? COLOR_CLOSE_HOVER : THEMED(SURFACE_RAISED, 0xFF323232u))
                  : (active ? COLOR_TILE_CURRENT : hovered ? THEMED(HOVER, 0x50FFFFFFu) : THEMED(SURFACE_RAISED, 0xFF2D2D2Du));
    rubraview_pal_render_fill_rect(r, b, fill, round);
    if (style == 1 && hovered) rubraview_pal_render_fill_rect(r, b, THEMED(HOVER, 0x30FFFFFFu), round);
    uint32_t border = style == 1 ? (hovered ? THEMED(HOVER, 0x60FFFFFFu) : THEMED(HOVER, 0x30FFFFFFu)) : COLOR_BOX_BORDER;
    rubraview_pal_render_stroke_rect(r, b, border, 1.0, round);
    if (word && word[0]) {
        rubraview_pal_render_draw_text(r, cstr(word), b, fmin(13.5 * dpi, b.height * 0.44), COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    } else {
        draw_sign(r, icon, fallback, b, fmin(16.0 * dpi, b.height * 0.48), COLOR_TEXT);
    }
}

static void draw_card_box(app_state_t *app, rubraview_pal_rect_t c, bool focused, bool grip_dots, double dpi) {
    double round = 2.0 * dpi;
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ c.x + 3.0 * dpi, c.y + 5.0 * dpi, c.width, c.height }, THEMED(SHADE, 0x60000000u), round);
    rubraview_pal_render_fill_rect(app->renderer, c, THEMED(SURFACE_RAISED, 0xFA242424u), round);
    rubraview_pal_render_stroke_rect(app->renderer, c, focused ? COLOR_TILE_CURRENT : COLOR_BOX_BORDER, (focused ? 1.5 : 1.0) * dpi, round);
    if (!grip_dots) return;
    for (int gi = 0; gi < 3; ++gi)
        for (int gj = 0; gi + gj < 3; ++gj)
            rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ c.x + c.width - 8.0 * dpi - (double)gi * 4.0 * dpi,
                                           c.y + c.height - 8.0 * dpi - (double)gj * 4.0 * dpi, 2.0 * dpi, 2.0 * dpi }, THEMED(TEXT, 0x90F0F0F0u), 0.0);
}

/* RV-265 (R296): every input card is drawn by this: its shadow, the card lit at its edge while it has the keys, the
   grip its corner is sized by, the title (moved by), the line saying what the keys do. Returns where the content
   starts. */
double draw_card_frame(app_state_t *app, rubraview_pal_rect_t c, const char *title, const char *hint, bool focused, double dpi) {
    double pad = 20.0 * dpi, title_h = 30.0 * dpi, hint_h = 22.0 * dpi;
    draw_card_box(app, c, focused, true, dpi);
    if (!focused) hint = T("The window has the keys  ·  click the card to type in it  ·  Esc closes it");
    rubraview_pal_rect_t tr = { c.x + pad, c.y + pad - 4.0 * dpi, c.width - 2.0 * pad, title_h };
    proven_u8str_view_t tv = proven_u8str_view_from_cstr(title);
    rubraview_pal_render_draw_text(app->renderer, tv, tr, 18.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    rubraview_pal_render_draw_text(app->renderer, tv, (rubraview_pal_rect_t){ tr.x + 0.6 * dpi, tr.y, tr.width, tr.height },
                                   18.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);   /* bold, as a title */
    rubraview_pal_render_draw_text(app->renderer, cstr(hint), (rubraview_pal_rect_t){ c.x + pad, tr.y + title_h, c.width - 2.0 * pad, hint_h },
                                   13.0 * dpi, THEMED(TEXT, 0xB0F0F0F0u), RUBRAVIEW_TEXT_LEFT);
    return tr.y + title_h + hint_h + 12.0 * dpi;
}

/* A card's buttons along its foot at the right, the first lit (what Enter does). */
void draw_card_buttons(app_state_t *app, rubraview_pal_rect_t c, const char *const *words, int32_t n, rubraview_pal_rect_t *out, double dpi) {
    double bw = 104.0 * dpi, bh = 38.0 * dpi, gap = 10.0 * dpi;
    for (int32_t i = 0; i < n; ++i) {
        double tw = 0.0;
        if (rubraview_pal_render_measure_text(app->renderer, cstr(words[i]), 15.0 * dpi, &tw) && tw + 36.0 * dpi > bw) bw = tw + 36.0 * dpi;
    }
    double bx = c.x + c.width - 20.0 * dpi - (bw + gap) * (double)n + gap, by = c.y + c.height - 20.0 * dpi - bh;
    for (int32_t i = 0; i < n; ++i) {
        rubraview_pal_rect_t b = { bx + (double)i * (bw + gap), by, bw, bh };
        out[i] = b;
        bool over = pal_rect_has(b, app->pointer_x, app->pointer_y);
        double round = 2.0 * dpi;
        rubraview_pal_render_fill_rect(app->renderer, b, i == 0 ? COLOR_TILE_CURRENT : over ? THEMED(HOVER, 0x50FFFFFFu) : COLOR_TILE_FILL, round);
        if (i == 0 && over) rubraview_pal_render_fill_rect(app->renderer, b, THEMED(HOVER, 0x30FFFFFFu), round);
        if (i > 0) rubraview_pal_render_stroke_rect(app->renderer, b, COLOR_BOX_BORDER, 1.0, round);
        rubraview_pal_render_draw_text(app->renderer, cstr(words[i]), b, 14.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
}

void draw_rename_box(app_state_t *app, int32_t host, double win_w, double win_h, double dpi) {
    if (!app->rename_active) return;
    bool inplace = app->rename_inplace && app->rename_inplace_rect.width > 0.0;
    int32_t inline_mode = app->rename_is_path ? 1 : app->rename_is_filter ? 2 : inplace ? 3 : 0;
    bool live = app->rename_is_find || app->rename_is_listfilter;
    bool focused = true;
    rubraview_pal_rect_t card_rect = {0};
    rubraview_pal_rect_t box = {0};
    rubraview_editbar_layout_t lo = {0};
    int32_t kinds[RUBRAVIEW_EDITBAR_MAX_BTNS] = {0};
    uint32_t icons[RUBRAVIEW_EDITBAR_MAX_BTNS] = {0};
    const char *fbs[RUBRAVIEW_EDITBAR_MAX_BTNS] = {0};
    const char *btn_words[RUBRAVIEW_EDITBAR_MAX_BTNS] = {0};
    int styles[RUBRAVIEW_EDITBAR_MAX_BTNS] = {0};
    bool btn_active[RUBRAVIEW_EDITBAR_MAX_BTNS] = {0};
    double btn_w[RUBRAVIEW_EDITBAR_MAX_BTNS] = {0};
    int32_t n = 0;

    if (inline_mode != 0) {
        double pad = 5.0 * dpi, grip_w = 14.0 * dpi, grip_gap = 4.0 * dpi, btn_gap = 4.0 * dpi;
        double min_w = (inline_mode == 3 ? 200.0 : 240.0) * dpi, min_h = 34.0 * dpi;
        bool dpi_changed = (inline_mode == 3 && fabs(app->rename_inplace_dpi - dpi) > 0.01);
        if (!app->card.open || app->card_kind != -1 || app->card_inline_mode != inline_mode || dpi_changed) {
            if (app->card.open) card_close_keep(app);
            app->rename_inplace_dpi = dpi;
            app->card.margin = 8.0 * dpi;
            app->card.edge = 5.0 * dpi;
            app->card.title_height = 0.0;
            app->card.grip_width = grip_w;
            rubraview_rect_t want;
            if (inline_mode == 1 || inline_mode == 2) {
                double bar_h = fmax(min_h, PICKER_CRUMB_HEIGHT * dpi);
                want = (rubraview_rect_t){ 8.0 * dpi, picker_top(app), fmax(min_w, win_w - 16.0 * dpi), bar_h };
            } else {
                rubraview_pal_rect_t ir = app->rename_inplace_rect;
                double bh = fmax(28.0 * dpi, ir.height);
                double want_h = fmax(min_h, bh + 2.0 * pad);
                double extra = grip_w + grip_gap + 2.0 * (bh + btn_gap) + 2.0 * pad;
                want = (rubraview_rect_t){
                    ir.x - pad - grip_w - grip_gap,
                    ir.y - (want_h - ir.height) * 0.5,
                    fmax(min_w, ir.width + extra),
                    want_h
                };
            }
            app->card_host = host;
            app->card_host_w = win_w;
            app->card_host_h = win_h;
            rubraview_card_open_at(&app->card, win_w, win_h, want, min_w, min_h);
            app->card_kind = -1;
            app->card_inline_mode = inline_mode;
        }
        app->card_host = host;
        app->card_host_w = win_w;
        app->card_host_h = win_h;
        rubraview_card_fit(&app->card, win_w, win_h, min_w, min_h);
        focused = app->card.focused;
        card_rect = (rubraview_pal_rect_t){ app->card.rect.x, app->card.rect.y, app->card.rect.width, app->card.rect.height };
        draw_card_box(app, card_rect, focused, false, dpi);

        rubraview_rect_t row = { card_rect.x + pad, card_rect.y + pad, fmax(1.0, card_rect.width - 2.0 * pad), fmax(1.0, card_rect.height - 2.0 * pad) };
        double bw = fmin(fmax(row.height, 28.0 * dpi), 44.0 * dpi);
        if (app->rename_is_path) {
            kinds[n] = RENAME_BTN_COPY; icons[n] = RUBRAVIEW_ICON_COPY; fbs[n] = "C"; styles[n] = 0; btn_w[n] = bw; n++;
        }
        kinds[n] = RENAME_BTN_OK; icons[n] = RUBRAVIEW_ICON_CHECK; fbs[n] = "\xE2\x9C\x93"; styles[n] = 1; btn_w[n] = bw; n++;
        kinds[n] = RENAME_BTN_CANCEL; icons[n] = RUBRAVIEW_ICON_CLOSE; fbs[n] = "\xC3\x97"; styles[n] = 2; btn_w[n] = bw; n++;
        lo = rubraview_editbar_layout(row, grip_w, grip_gap, btn_w, n, btn_gap, 80.0 * dpi);
        rubraview_pal_rect_t grip = { lo.grip.x, lo.grip.y, lo.grip.width, lo.grip.height };
        draw_editbar_grip(app->renderer, grip, pal_rect_has(grip, app->pointer_x, app->pointer_y), app->card.drag == RUBRAVIEW_CARD_TITLE, dpi);
        box = (rubraview_pal_rect_t){ lo.field.x, lo.field.y, lo.field.width, lo.field.height };
    } else {
        double pad = 14.0 * dpi, title_h = 26.0 * dpi, hint_h = 20.0 * dpi, field_h = 38.0 * dpi;
        double row_h = 32.0 * dpi, rows_h = app->rename_is_extension ? row_h * (double)app->ext_n + 8.0 * dpi : 0.0;
        double header_h = pad + title_h + hint_h + 10.0 * dpi;
        double min_w = 340.0 * dpi, min_h = header_h + rows_h + field_h + pad;
        int32_t kind = card_kind_now(app);
        if (!app->card.open || app->card_kind != kind || app->card_inline_mode != 0) {
            if (app->card.open) card_close_keep(app);
            app->card_host = host;
            app->card_host_w = win_w;
            app->card_host_h = win_h;
            card_open_in(app, kind, win_w, win_h, 580.0 * dpi, min_h, live, dpi);
            app->card.edge = 6.0 * dpi;
            app->card.title_height = header_h;
            app->card.grip_width = 0.0;
            app->card_inline_mode = 0;
        }
        app->card_host = host;
        app->card_host_w = win_w;
        app->card_host_h = win_h;
        app->card.title_height = header_h;
        app->card.grip_width = 0.0;
        rubraview_card_fit(&app->card, win_w, win_h, min_w, min_h);
        focused = app->card.focused;
        double cx = app->card.rect.x, cy = app->card.rect.y, cw = app->card.rect.width, ch = app->card.rect.height;
        card_rect = (rubraview_pal_rect_t){ cx, cy, cw, ch };
        draw_card_box(app, card_rect, focused, true, dpi);

        char title[1200];
        const char *hint = "";
        rename_card_words(app, title, sizeof(title), &hint);
        if (!focused) hint = T("The window has the keys  ·  click the card to type in it  ·  Esc closes it");
        {
            rubraview_pal_rect_t hclip = { cx + pad, cy + pad - 2.0 * dpi, fmax(1.0, cw - 2.0 * pad), title_h + hint_h };
            rubraview_pal_render_push_clip(app->renderer, hclip);
            rubraview_pal_rect_t tr = { cx + pad, cy + pad - 2.0 * dpi, fmax(1.0, cw - 2.0 * pad), title_h };
            proven_u8str_view_t tv = proven_u8str_view_from_cstr(title);
            rubraview_pal_render_draw_text(app->renderer, tv, tr, 16.5 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
            rubraview_pal_render_draw_text(app->renderer, tv, (rubraview_pal_rect_t){ tr.x + 0.6 * dpi, tr.y, tr.width, tr.height },
                                           16.5 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
            rubraview_pal_render_draw_text(app->renderer, cstr(hint), (rubraview_pal_rect_t){ cx + pad, tr.y + title_h, fmax(1.0, cw - 2.0 * pad), hint_h },
                                           12.5 * dpi, THEMED(TEXT, 0xB0F0F0F0u), RUBRAVIEW_TEXT_LEFT);
            rubraview_pal_render_pop_clip(app->renderer);
        }
        double fy = cy + header_h;
        if (app->rename_is_extension) {   /* 1.24.0: the rows over the field, the one it edits lit */
            for (int32_t k = 0; k < app->ext_n; ++k) {
                rubraview_pal_rect_t r = { cx + pad, fy + row_h * (double)k, cw - 2.0 * pad, row_h - 4.0 * dpi };
                app->ext_row_rect[k] = r;
                bool on = k == app->ext_at;
                rubraview_pal_render_fill_rect(app->renderer, r, on ? COLOR_TILE_CURRENT : pal_rect_has(r, app->pointer_x, app->pointer_y) ? THEMED(HOVER, 0x40FFFFFFu) : COLOR_TILE_FILL, 2.0 * dpi);
                char line[128];
                proven_u8str_view_t to = on ? rubraview_textedit_text(&app->rename_ec.te) : cstr(app->ext_to[k]);
                int ln = rubraview_fmt_cut(line, sizeof(line), "{}   \xE2\x86\x92   {}", PROVEN_ARG(app->ext_from[k]), PROVEN_ARG(rubraview_bytes_view(to.ptr, (int)(to.size < 64 ? to.size : 64))));
                if (ln > 0) rubraview_pal_render_draw_text(app->renderer, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)ln },
                                                           (rubraview_pal_rect_t){ r.x + 12.0 * dpi, r.y, r.width - 24.0 * dpi, r.height },
                                                           14.5 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
            }
            fy += rows_h;
        }

        double avail_h = fmax(20.0 * dpi, (cy + ch - pad) - fy);
        double ctrl_h = fmin(fmax(avail_h, field_h), 58.0 * dpi);
        if (ctrl_h > avail_h) ctrl_h = avail_h;
        rubraview_rect_t ctrl_row = { cx + pad, fy, fmax(1.0, cw - 2.0 * pad), ctrl_h };
        double bw = fmin(fmax(ctrl_h, 30.0 * dpi), 44.0 * dpi);
        if (app->rename_is_password) {
            kinds[n] = RENAME_BTN_EYE;
            icons[n] = app->password_shown ? RUBRAVIEW_ICON_HIDE : RUBRAVIEW_ICON_VIEW;
            fbs[n] = app->password_shown ? "x" : "o";
            styles[n] = 0; btn_active[n] = app->password_shown; btn_w[n] = bw; n++;
        } else if (app->rename_is_target || app->rename_is_extract) {
            kinds[n] = RENAME_BTN_BROWSE; icons[n] = RUBRAVIEW_ICON_BROWSE; fbs[n] = "...";
            styles[n] = 0; btn_w[n] = bw; n++;
        } else if (app->rename_is_find) {
            kinds[n] = RENAME_BTN_BACK; icons[n] = RUBRAVIEW_ICON_UP; fbs[n] = "^";
            styles[n] = 0; btn_w[n] = bw; n++;
        } else if (app->rename_is_extension && app->ext_at + 1 < app->ext_n) {
            double tw = 0.0;
            btn_words[n] = T("Apply");
            kinds[n] = RENAME_BTN_OK + 100; styles[n] = 0;
            (void)rubraview_pal_render_measure_text(app->renderer, cstr(btn_words[n]), 13.5 * dpi, &tw);
            btn_w[n] = fmax(bw, tw + 20.0 * dpi);
            n++;
        }
        kinds[n] = RENAME_BTN_OK; icons[n] = RUBRAVIEW_ICON_CHECK; fbs[n] = "\xE2\x9C\x93"; styles[n] = 1; btn_w[n] = bw; n++;
        kinds[n] = RENAME_BTN_CANCEL; icons[n] = RUBRAVIEW_ICON_CLOSE; fbs[n] = "\xC3\x97"; styles[n] = 2; btn_w[n] = bw; n++;
        lo = rubraview_editbar_layout(ctrl_row, 0.0, 0.0, btn_w, n, 4.0 * dpi, 120.0 * dpi);
        box = (rubraview_pal_rect_t){ lo.field.x, lo.field.y, lo.field.width, lo.field.height };
    }

    /* Field frame */
    rubraview_pal_render_fill_rect(app->renderer, box, THEMED(SURFACE_SUNKEN, 0xFF141414u), 2.0 * dpi);
    rubraview_pal_render_stroke_rect(app->renderer, box, focused ? COLOR_TILE_CURRENT : COLOR_BOX_BORDER, (focused ? 1.5 : 1.0) * dpi, 2.0 * dpi);

    /* Right-side inline rectangular buttons */
    app->rename_btn_n = lo.btn_count;
    for (int32_t i = 0; i < lo.btn_count; ++i) {
        rubraview_pal_rect_t b = { lo.btns[i].x, lo.btns[i].y, lo.btns[i].width, lo.btns[i].height };
        app->rename_btn[i] = b;
        app->rename_btn_kind[i] = kinds[i];
        bool over = pal_rect_has(b, app->pointer_x, app->pointer_y);
        draw_editbar_button(app->renderer, b, styles[i], icons[i], fbs[i], btn_words[i], over, btn_active[i], dpi);
    }

    /* Clipped text, selection highlight, IME composition, and blinking caret */
    const rubraview_textedit_t *te = &app->rename_ec.te;
    char shown[3 * (sizeof(app->rename_buffer) + sizeof(app->rename_composing))];
    size_t caret = te->caret, len = te->len, comp = app->rename_composing_length;
    proven_sys_mem_copy(shown, app->rename_buffer, caret);
    proven_sys_mem_copy(shown + caret, app->rename_composing, comp);
    proven_sys_mem_copy(shown + caret + comp, app->rename_buffer + caret, len - caret);
    size_t total = len + comp;
    size_t sel_a = 0, sel_b = 0;
    bool has_selection = rubraview_textedit_has_selection(te);
    if (has_selection) rubraview_textedit_selection_range(te, &sel_a, &sel_b);
    if (app->rename_is_password && !app->password_shown) {   /* D-262 */
        char plain[sizeof(app->rename_buffer) + sizeof(app->rename_composing)];
        proven_sys_mem_copy(plain, shown, total);
        size_t dots = 0, at_caret = 0, at_a = 0, at_b = 0;
        for (size_t i = 0; i <= total; ++i) {
            if (i == caret + comp) at_caret = dots;
            if (i == (sel_a >= caret ? sel_a + comp : sel_a)) at_a = dots;
            if (i == (sel_b >= caret ? sel_b + comp : sel_b)) at_b = dots;
            if (i < total && ((unsigned char)plain[i] & 0xC0) != 0x80) dots++;
        }
        secure_wipe(rubraview_mem_mut(plain, sizeof(plain)));
        for (size_t d = 0; d < dots; ++d) proven_sys_mem_copy(shown + 3 * d, "\xE2\x97\x8F", 3);   /* ● */
        total = 3 * dots;
        caret = 3 * at_caret;
        comp = 0;
        sel_a = 3 * at_a;
        sel_b = 3 * at_b;
    }
    double size = fmin(fmax(box.height * 0.48, 12.0 * dpi), 26.0 * dpi), fpad = 8.0 * dpi;
    double full = 0.0, to_caret = 0.0;
    (void)rubraview_pal_render_measure_text(app->renderer, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)shown, .size = total }, size, &full);
    (void)rubraview_pal_render_measure_text(app->renderer, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)shown, .size = caret + comp }, size, &to_caret);
    double inner = fmax(1.0, box.width - 2.0 * fpad);
    app->rename_scroll = rubraview_editctl_scroll(app->rename_scroll, to_caret, full, inner, 8.0 * dpi);
    double x0 = box.x + fpad - app->rename_scroll;
    if (host == CARD_HOST_MAIN) { app->rename_field = box; app->rename_field_x0 = x0; app->rename_field_size = size; }
    rubraview_pal_rect_t clip = { box.x + 1.0, box.y + 1.0, fmax(0.0, box.width - 2.0), fmax(0.0, box.height - 2.0) };
    if (clip.width > 0.0 && clip.height > 0.0) {
        rubraview_pal_render_push_clip(app->renderer, clip);
        if (has_selection && focused) {
            size_t a = sel_a, b = sel_b;
            size_t da = a >= caret ? a + comp : a, db = b >= caret ? b + comp : b;
            double xa = 0.0, xb = 0.0;
            (void)rubraview_pal_render_measure_text(app->renderer, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)shown, .size = da }, size, &xa);
            (void)rubraview_pal_render_measure_text(app->renderer, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)shown, .size = db }, size, &xb);
            rubraview_pal_rect_t shade = { x0 + xa, box.y + box.height * 0.2, xb - xa, box.height * 0.6 };
            rubraview_pal_render_fill_rect(app->renderer, shade, THEMED(SELECTION, 0xA05B9BD5u), 2.0);
        }
        rubraview_pal_rect_t line = { x0, box.y, fmax(inner, full + 16.0 * dpi), box.height };
        if (total > 0) {
            rubraview_pal_render_draw_text(app->renderer, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)shown, .size = total },
                                           line, size, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
        }
        if (comp > 0 && !(app->rename_is_password && !app->password_shown)) {
            double xs = 0.0;
            (void)rubraview_pal_render_measure_text(app->renderer, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)shown, .size = caret }, size, &xs);
            if (to_caret > xs)
                rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ x0 + xs, box.y + box.height * 0.8, to_caret - xs, 1.5 * dpi }, COLOR_TEXT, 0.0);
        }
        if (focused && fmod(rubraview_pal_time_now_seconds(), 1.0) < 0.5) {
            rubraview_pal_rect_t bar = { x0 + to_caret, box.y + box.height * 0.22, 2.0 * dpi, box.height * 0.56 };
            rubraview_pal_render_fill_rect(app->renderer, bar, COLOR_TEXT, 0.0);
        }
        rubraview_pal_render_pop_clip(app->renderer);
    }
}

/* The two points as text, side by side, with the one in hand marked and
   a line saying how the keys and the numbers cross over. */

void draw_ab_edit_box(app_state_t *app, double win_w, double win_h, double dpi) {
    if (!app->ab_edit_open) return;
    /* RV-267 (R296): the input card's kind — moved by its title, sized by its edges, OK and Cancel, modeless */
    rubraview_card_t *cd = &app->ab_card;
    double min_h = 122.0 * dpi + 30.0 * dpi + 18.0 * dpi + 38.0 * dpi + 20.0 * dpi;
    if (!cd->open) {
        cd->margin = 8.0 * dpi;
        cd->edge = 6.0 * dpi;
        cd->title_height = 46.0 * dpi;
        rubraview_card_open(cd, win_w, win_h, 640.0 * dpi, min_h, 0.62, &app->card_kept[CARD_REPEAT]);
    }
    rubraview_card_fit(cd, win_w, win_h, 560.0 * dpi, min_h);
    rubraview_pal_rect_t box = ab_box_rect(app);
    bool focused = cd->focused;
    (void)draw_card_frame(app, box, T("Repeat from A to B  (hours, minutes, seconds)"),
                          T("Click a field or Tab  ·  : next field  ·  \\ empties  ·  [ ] take now  ·  Enter keeps  ·  Esc leaves"), focused, dpi);
    const char *const TAKE[2] = { T("A = now  ["), T("B = now  ]") };
    for (int32_t k = 0; k < 2; ++k) {
        rubraview_pal_rect_t b = ab_box_button(app, k);
        bool over = pal_rect_has(b, app->pointer_x, app->pointer_y);
        rubraview_pal_render_fill_rect(app->renderer, b, over ? THEMED(HOVER, 0x50FFFFFFu) : COLOR_TILE_FILL, 3.0);
        rubraview_pal_render_stroke_rect(app->renderer, b, COLOR_BOX_BORDER, 1.0, 3.0);
        rubraview_pal_render_draw_text(app->renderer, cstr(TAKE[k]), b, 14.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
    /* Each point in three fields, the one in hand lit with a caret (owner, 2026-10-15). */
    bool caret_lit = focused && fmod(rubraview_pal_time_now_seconds(), 1.0) < 0.5;
    static const char *const UNIT[3] = { "h", "m", "s" };
    for (int32_t side = 0; side < 2; ++side) {
        rubraview_pal_rect_t first = ab_part_rect(app, side, 0);
        rubraview_pal_rect_t label = { first.x - AB_LABEL_W * dpi, first.y, AB_LABEL_W * dpi, first.height };
        rubraview_pal_render_draw_text(app->renderer, side == 0 ? PROVEN_LIT("A") : PROVEN_LIT("B"), label, 18.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
        for (int32_t part = 0; part < 3; ++part) {
            rubraview_pal_rect_t r = ab_part_rect(app, side, part);
            bool here = app->ab_edit_field == side && app->ab_edit_part == part;
            rubraview_pal_render_fill_rect(app->renderer, r, here ? THEMED(SURFACE_SUNKEN, 0xFF141414u) : COLOR_TILE_FILL, 3.0);
            rubraview_pal_render_stroke_rect(app->renderer, r, here ? COLOR_TILE_CURRENT : COLOR_BOX_BORDER, here ? 2.0 : 1.0, 3.0);
            char shown[16];
            proven_u8str_view_t t = ab_part(app, side, part);
            int n = rubraview_fmt_cut(shown, sizeof(shown), "{}{}", PROVEN_ARG(rubraview_bytes_view(t.ptr, (int)t.size)), PROVEN_ARG(here && caret_lit && !app->ab_edit_fresh ? "|" : ""));
            if (n > 0) rubraview_pal_render_draw_text(app->renderer, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)shown, .size = (size_t)n }, r, 17.0 * dpi,
                                                      COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
            rubraview_pal_rect_t unit = { r.x + r.width, r.y, AB_UNIT_W * dpi, r.height };
            rubraview_pal_render_draw_text(app->renderer, cstr(UNIT[part]), unit, 13.0 * dpi, THEMED(TEXT, 0xB0F0F0F0u), RUBRAVIEW_TEXT_CENTER);
        }
    }
    const char *words[2] = { T("OK"), T("Cancel") };
    draw_card_buttons(app, box, words, 2, app->ab_btn, dpi);
}

/* RV-187 (owner, 2026-10-29: "칸마다 px/비율 전환"): under each field, its unit, pressed to switch it. */
static void px_unit_buttons(app_state_t *app, double dpi) {
    static const char *const CROP[4] = { "X", "Y", "W", "H" }, *const SIZE[2] = { "W", "H" };
    for (int32_t k = 0; k < px_edit_fields(app); ++k) {
        rubraview_pal_rect_t b = px_unit_rect(app, k);
        bool ratio = (app->px_edit_ratio & (1u << k)) != 0;
        rubraview_pal_render_fill_rect(app->renderer, b, ratio ? THEMED(ACCENT, 0xFF2E4A6Eu) : THEMED(SURFACE_RAISED, 0xFF3A3A3Au), 3.0);
        char word[64];
        int n = rubraview_fmt_cut(word, sizeof(word), "{}: {}", PROVEN_ARG(app->px_edit_crop ? CROP[k] : SIZE[k]), PROVEN_ARG(ratio ? T("ratio") : T("pixels")));
        rubraview_pal_render_draw_text(app->renderer, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)word, .size = n > 0 ? (size_t)n : 0 },
                                       b, 13.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
}

void draw_px_edit_box(app_state_t *app, int32_t host, double win_w, double win_h, double dpi) {
    if (!app->px_edit_open) return;
    /* RV-265 (R296, RV-265.3): a card as the text box's — moved by its title, sized by its edges inside the window,
       OK and Cancel at its foot, modeless */
    rubraview_card_t *cd = &app->px_card;
    double min_h = 84.0 * dpi + 40.0 * dpi + 8.0 * dpi + 28.0 * dpi + 18.0 * dpi + 38.0 * dpi + 20.0 * dpi;
    app->px_card_host = host;
    app->px_card_host_w = win_w;
    app->px_card_host_h = win_h;
    if (!cd->open) {
        cd->margin = 8.0 * dpi;
        cd->edge = 6.0 * dpi;
        cd->title_height = 46.0 * dpi;
        rubraview_card_open(cd, win_w, win_h, 640.0 * dpi, min_h, 0.62, &app->card_kept[CARD_SIZE]);
        /* clear of an open panel (the Adjust panel the crop box comes from), the first time, when there is room */
        if (!rubraview_card_share_valid(&app->card_kept[CARD_SIZE]) && host == CARD_HOST_MAIN && app->panel.open &&
            cd->rect.x + cd->rect.width > app->panel.bounds.x - 8.0)
            cd->rect.x = app->panel.bounds.x - 8.0 - cd->rect.width;
    }
    rubraview_card_fit(cd, win_w, win_h, 480.0 * dpi, min_h);
    rubraview_pal_rect_t box = { cd->rect.x, cd->rect.y, cd->rect.width, cd->rect.height };
    bool focused = cd->focused;
    bool caret_lit = focused && fmod(rubraview_pal_time_now_seconds(), 1.0) < 0.5;
    const char *title = app->px_edit_crop ? T("The area: its corner and its size") : T("The size it is saved at");
    const char *hint = app->px_edit_crop ? T("From the top left  ·  Tab next  ·  / pixels or a ratio (0.25 = a quarter)  ·  Enter cuts  ·  Esc")
                     : app->edit.resize_lock_aspect ? T("The other side follows the shape  ·  Tab swaps  ·  / pixels or a ratio  ·  Enter keeps  ·  Esc")
                                                    : T("Tab swaps  ·  / pixels or a ratio (1.5 = half as big again)  ·  Enter keeps  ·  Esc");
    (void)draw_card_frame(app, box, title, hint, focused, dpi);
    rubraview_pal_rect_t row = px_fields_rect(app);
    rubraview_pal_render_fill_rect(app->renderer, row, THEMED(SURFACE_SUNKEN, 0xFF141414u), 5.0 * dpi);
    rubraview_pal_render_stroke_rect(app->renderer, row, focused ? COLOR_TILE_CURRENT : COLOR_BOX_BORDER, 1.0 * dpi, 5.0 * dpi);
    char line[160];
    int n = 0;
    if (app->px_edit_crop) {
        /* The crop: its left and top corner and its size, the field in hand in brackets. */
        static const char *const NAME[4] = { "X", "Y", "W", "H" };
        int at = 0;
        for (int32_t k = 0; k < 4 && at < (int)sizeof(line); ++k) {
            bool here = app->px_edit_field == k;
            int m = rubraview_fmt_cut(line + at, sizeof(line) - (size_t)at, "{}{} {}{}{}{}", PROVEN_ARG(k == 0 ? "" : k == 2 ? "    " : "  "), PROVEN_ARG(NAME[k]),
                             PROVEN_ARG(here ? "[" : " "), PROVEN_ARG(rubraview_bytes_view(app->px_edit_text[k], (int)app->px_edit_length[k])), PROVEN_ARG(here ? (caret_lit ? "|]" : " ]") : " "),
                             PROVEN_ARG((app->px_edit_ratio & (1u << k)) ? "×" : ""));
            if (m < 0) break;
            at += m;
        }
        n = at > (int)sizeof(line) - 1 ? (int)sizeof(line) - 1 : at;
    } else {
        n = rubraview_fmt_cut(line, sizeof(line), T("Width {}{}{}{}  x  Height {}{}{}{}"),
                         PROVEN_ARG(app->px_edit_field == 0 ? "[" : " "), PROVEN_ARG(rubraview_bytes_view(app->px_edit_text[0], (int)app->px_edit_length[0])),
                         PROVEN_ARG(app->px_edit_field == 0 ? (caret_lit ? "|]" : " ]") : " "), PROVEN_ARG((app->px_edit_ratio & 1u) ? "×" : ""),
                         PROVEN_ARG(app->px_edit_field == 1 ? "[" : " "), PROVEN_ARG(rubraview_bytes_view(app->px_edit_text[1], (int)app->px_edit_length[1])),
                         PROVEN_ARG(app->px_edit_field == 1 ? (caret_lit ? "|]" : " ]") : " "), PROVEN_ARG((app->px_edit_ratio & 2u) ? "×" : ""));
    }
    if (n > 0) rubraview_pal_render_draw_text(app->renderer, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)n },
                                              row, (app->px_edit_crop ? 18.0 : 20.0) * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    px_unit_buttons(app, dpi);
    const char *words[2] = { T("OK"), T("Cancel") };
    draw_card_buttons(app, box, words, 2, app->px_btn, dpi);
}

/* §3.18's confirmation, the text boxes and the notices sit above
   everything else: they are answers to something the reader just did. They
   used to be drawn first, under the floating boxes, and the toolbox's
   anchor covered the start of a name being typed (VM, 2026-09-25). */
void draw_chrome_answers(app_state_t *app, double win_w, double win_h) {
    double chrome_dpi = rubraview_pal_window_dpi_scale(app->window);
    /* The equaliser is worked by hand, so it sits over the floating boxes
       (VM, 2026-10-01: the toolbox showed through it). */
    draw_eqwin(app, win_w, win_h);
    if (app->confirm_restart) {   /* RFC-0006 */
        double box_w = 680.0 * chrome_dpi, box_h = 100.0 * chrome_dpi;
        if (box_w > win_w - 16.0) box_w = win_w - 16.0;
        rubraview_pal_rect_t box = { (win_w - box_w) * 0.5, (win_h - box_h) * 0.5, box_w, box_h };
        rubraview_pal_render_fill_rect(app->renderer, box, COLOR_BOX_FILL, 3.0);
        rubraview_pal_render_stroke_rect(app->renderer, box, COLOR_TILE_CURRENT, 2.0, 3.0);
        rubraview_pal_render_draw_text(app->renderer,
                                       TU8("Rubraview has used much of its memory. Restart it where you are?  (Y: restart now, N: later)"),
                                       box, 15.0 * chrome_dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
    if (app->confirm_purge) {
        double box_w = 520.0 * chrome_dpi, box_h = 90.0 * chrome_dpi;
        rubraview_pal_rect_t box = { (win_w - box_w) * 0.5, (win_h - box_h) * 0.5, box_w, box_h };
        rubraview_pal_render_fill_rect(app->renderer, box, COLOR_BOX_FILL, 3.0);
        rubraview_pal_render_stroke_rect(app->renderer, box, COLOR_CLOSE_HOVER, 2.0, 3.0);
        rubraview_pal_render_draw_text(app->renderer,
                                       TU8("Delete this file from the disk for good?  (Y / N)"),
                                       box, 16.0 * chrome_dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
    if (app->arc_ask == ARC_ASK_DELETE) {
        /* D-88; RV-212: the page, the whole archive, or neither — three buttons, 1 / 2 / Esc */
        double box_w = 820.0 * chrome_dpi, box_h = 190.0 * chrome_dpi;
        if (box_w > win_w - 16.0) box_w = win_w - 16.0;
        rubraview_pal_rect_t box = { (win_w - box_w) * 0.5, (win_h - box_h) * 0.5, box_w, box_h };
        rubraview_pal_render_fill_rect(app->renderer, box, COLOR_BOX_FILL, 3.0);
        rubraview_pal_render_stroke_rect(app->renderer, box, COLOR_CLOSE_HOVER, 2.0, 3.0);
        rubraview_pal_rect_t title = { box.x, box.y + 14.0 * chrome_dpi, box_w, 30.0 * chrome_dpi };
        rubraview_pal_render_draw_text(app->renderer, TU8("Delete this page from the archive, or the whole archive?"),
                                       title, 17.0 * chrome_dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
        const char *words[3] = { T("1  This page only"),
                                 app->arc_ask_purge ? T("2  The whole archive, for good") : T("2  The whole archive (Recycle Bin)"),
                                 T("Esc  Cancel") };
        int32_t kinds[3] = { ARC_DEL_PAGE, ARC_DEL_WHOLE, ARC_DEL_CANCEL };
        bool live[3] = { app->arc_ask_page_ok, app->arc_ask_whole_ok, true };
        double gap = 12.0 * chrome_dpi, bh = 52.0 * chrome_dpi, bw = (box_w - 4.0 * gap) / 3.0;
        double by = box.y + 56.0 * chrome_dpi;
        app->arc_ask_btn_n = 3;
        for (int32_t i = 0; i < 3; ++i) {
            rubraview_pal_rect_t b = { box.x + gap + (double)i * (bw + gap), by, bw, bh };
            app->arc_ask_btn[i] = b;
            app->arc_ask_btn_kind[i] = live[i] ? kinds[i] : 0;
            bool over = live[i] && pal_rect_has(b, app->pointer_x, app->pointer_y);
            uint32_t fill = !live[i] ? COLOR_BOX_FILL : i == 1 ? (over ? COLOR_CLOSE_HOVER : THEMED(DANGER, 0xC0802030u)) : over ? THEMED(HOVER, 0x50FFFFFFu) : i == 0 ? COLOR_TILE_CURRENT : COLOR_BOX_FILL;
            rubraview_pal_render_fill_rect(app->renderer, b, fill, 3.0);
            rubraview_pal_render_stroke_rect(app->renderer, b, COLOR_BOX_BORDER, 1.0, 3.0);
            rubraview_pal_render_draw_text(app->renderer, cstr(words[i]), b, 15.0 * chrome_dpi, live[i] ? COLOR_TEXT : THEMED(TEXT, 0x70F0F0F0u), RUBRAVIEW_TEXT_CENTER);
        }
        rubraview_pal_rect_t foot = { box.x, by + bh + 12.0 * chrome_dpi, box_w, 26.0 * chrome_dpi };
        proven_u8str_view_t note = app->arc_ask_why[0] ? cstr(app->arc_ask_why)
                                 : app->arc_ask_purge ? TU8("The page is taken out of the archive; the whole archive is deleted from the disk for good.")
                                                      : TU8("The page is taken out of the archive; the whole archive goes to the Recycle Bin.");
        rubraview_pal_render_draw_text(app->renderer, note, foot, 13.0 * chrome_dpi, THEMED(TEXT, 0xB0F0F0F0u), RUBRAVIEW_TEXT_CENTER);
    }
    /* RV-137: a value typed, or the copies' name, asked for in the Edit window is drawn there */
    if (!(app->edit_window && edit_panel_open(app) && (app->rename_is_value || app->rename_is_apply || app->rename_is_mark)) &&
        !(app->batch_typing && app->batch_window)) draw_rename_box(app, CARD_HOST_MAIN, win_w, win_h, chrome_dpi);   /* RV-194: Batch's in its window */
    draw_ab_edit_box(app, win_w, win_h, chrome_dpi);
    if (!(app->edit_window && edit_panel_open(app))) draw_px_edit_box(app, CARD_HOST_MAIN, win_w, win_h, chrome_dpi);   /* RV-137: else in the Edit window */
    draw_progress_card(app, win_w, win_h, chrome_dpi);   /* RV-268 */
    draw_read_card(app, win_w, win_h, chrome_dpi);       /* RV-392 */
    draw_notice(app, win_w, win_h, chrome_dpi);
}

/* The edge buttons (owner, 2026-09-29): the revealed side's three, an
   icon or a short sign each, and the hovered one's caption beside it. */
void draw_edge_nav(app_state_t *app, double win_w, double win_h) {
    /* RV-206: after the pointer stayed; RV-285: or while a press at the side is dragged along it (a finger) */
    bool held = rubraview_edge_press_shows(&app->edge_press);
    rubraview_edge_side_t side = held ? app->edge_press.side : edge_nav_side(app, app->pointer_x, app->pointer_y);
    if (side == RUBRAVIEW_EDGE_NONE || (!held && !edge_column_shown(app))) return;
    bool media = app->media != NULL;
    /* [media][side][slot]: an icon of Segoe MDL2 Assets, or 0 and the sign. */
    static const uint32_t ICON[2][2][RUBRAVIEW_EDGE_SLOTS] = {   /* RV-179: the fourth, the folder or archive beside */
        { { 0xE76B, 0, 0xEB9E, 0xE892 }, { 0xE76C, 0, 0xEB9D, 0xE893 } },   /* RV-180: pages ◁◁ ▷▷, the folder |◁ ▷| */
        { { 0, 0, 0xEB9E, 0xE892 },      { 0, 0, 0xEB9D, 0xE893 } },
    };
    static const char *const SIGN[2][2][RUBRAVIEW_EDGE_SLOTS] = {
        { { "<", "-10", "<<", "|<" }, { ">", "+10", ">>", ">|" } },
        { { "-5s", "-5%", "<<", "|<" }, { "+5s", "+5%", ">>", ">|" } },   /* RV-206: 5 % */
    };
    rubraview_edgenav_t nav = edge_nav_layout(app, win_w);
    rubraview_edge_hit_t hit = rubraview_edgenav_hit(&nav, app->pointer_x, app->pointer_y, win_w, win_h);
    if (held) hit = (rubraview_edge_hit_t){ side, rubraview_edge_press_slot(&app->edge_press, &nav, app->pointer_x, app->pointer_y, win_w, win_h) };
    double opacity = box_opacity(app, &app->toolbox);
    for (int32_t slot = 0; slot < RUBRAVIEW_EDGE_SLOTS; ++slot) {
        rubraview_rect_t r = rubraview_edgenav_rect(&nav, side, slot, win_w, win_h);
        rubraview_pal_rect_t br = { r.x, r.y, r.width, r.height };
        bool hovered = hit.side == side && hit.slot == slot;
        rubraview_pal_render_fill_rect(app->renderer, br, rubraview_box_fade(hovered ? COLOR_TILE_FILL : COLOR_BOX_FILL, opacity), 4.0);
        rubraview_pal_render_stroke_rect(app->renderer, br, COLOR_BOX_BORDER, 1.0, 4.0);
        /* RV-206: a tall button: its sign in the upper part, its words under it */
        uint32_t icon = ICON[media][side][slot];
        rubraview_pal_rect_t sign = { br.x, br.y + br.height * 0.5 - r.width * 0.55, br.width, r.width * 0.6 };
        if (!icon || !rubraview_pal_render_draw_icon(app->renderer, icon, sign, r.width * 0.32, COLOR_TEXT)) {
            rubraview_pal_render_draw_text(app->renderer, cstr(SIGN[media][side][slot]), sign, r.width * 0.24,
                                           COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
        }
        if (hovered) {
            /* RV-206: sized by the button's width, the buttons being tall now; RV-179: the longer caption */
            double ch = r.width * 0.6, cw = r.width * (slot == 3 ? 4.6 : 3.2);
            rubraview_pal_rect_t cap = { side == RUBRAVIEW_EDGE_LEFT ? r.x + r.width + nav.gap : r.x - nav.gap - cw,
                                         r.y + (r.height - ch) * 0.5, cw, ch };
            rubraview_pal_render_fill_rect(app->renderer, cap, rubraview_box_fade(COLOR_BOX_FILL, opacity), 3.0);
            rubraview_pal_render_draw_text(app->renderer, cstr(rubraview_edgenav_caption(side, slot, media)), cap,
                                           ch * 0.45, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
        }
    }
}

/* The playlist window: a title saying what the list is and where the file
   on screen is in it, then a row a file, that one marked. See-through as
   the toolbox is. */
/* A button of the list window: lit under the pointer, or when `on`. */
/* A small button of a list, drawn by `r` with the pointer at (px, py) in its window. */
void list_button(rubraview_renderer_t *rr, double px, double py, rubraview_rect_t r, const char *label, double size,
                        bool on, uint32_t color) {
    if (r.width <= 0.0) return;
    rubraview_pal_rect_t box = { r.x + 1.0, r.y + 1.0, r.width - 2.0, r.height - 2.0 };
    if (on) rubraview_pal_render_fill_rect(rr, box, (COLOR_TILE_CURRENT & 0x00FFFFFFu) | 0xC0000000u, 2.0);
    else if (rubraview_rect_contains(r, px, py)) rubraview_pal_render_fill_rect(rr, box, COLOR_TILE_FILL, 2.0);
    char cut[160];
    proven_u8str_view_t text = cstr(label);
    if (box.width > 4.0) text = fit_text_measured(rr, cut, sizeof(cut), text, box.width - 4.0, size);
    if (text.size > 0) rubraview_pal_render_draw_text(rr, text, box, size, color, RUBRAVIEW_TEXT_CENTER);
}

/* RV-181: a list window's button that shows an icon (its letter where the font is missing). */
void listwin_sign_button(app_state_t *app, rubraview_renderer_t *rr, rubraview_rect_t r, uint32_t icon, const char *letter, double size, bool on) {
    if (r.width <= 0.0) return;
    rubraview_pal_rect_t box = { r.x + 1.0, r.y + 1.0, r.width - 2.0, r.height - 2.0 };
    if (on) rubraview_pal_render_fill_rect(rr, box, (COLOR_TILE_CURRENT & 0x00FFFFFFu) | 0xC0000000u, 2.0);
    else if (rubraview_rect_contains(r, app->pointer_x, app->pointer_y)) rubraview_pal_render_fill_rect(rr, box, COLOR_TILE_FILL, 2.0);
    draw_sign(rr, icon, letter, box, size, COLOR_TEXT);
}

void listwin_button(app_state_t *app, rubraview_rect_t r, const char *label, double size, bool on, uint32_t color) {
    list_button(app->renderer, app->pointer_x, app->pointer_y, r, label, size, on, color);
}

void list_check_mark(rubraview_renderer_t *rr, rubraview_rect_t c, bool every, bool some) {
    double side = c.width < c.height ? c.width : c.height;
    double inset = side * 0.25;
    rubraview_pal_rect_t mark = { c.x + (c.width - side) * 0.5 + inset, c.y + (c.height - side) * 0.5 + inset,
                                  side - inset * 2.0, side - inset * 2.0 };
    if (every) rubraview_pal_render_fill_rect(rr, mark, THEMED(SELECTION, 0xFF5B9BD5u), 2.0);
    else if (some) rubraview_pal_render_fill_rect(rr, (rubraview_pal_rect_t){ mark.x + mark.width * 0.2, mark.y + mark.height * 0.4,
                                                                            mark.width * 0.6, mark.height * 0.2 }, THEMED(SELECTION, 0xFF5B9BD5u), 1.0);
    rubraview_pal_render_stroke_rect(rr, mark, COLOR_TEXT, 1.0, 2.0);
}

/* RV-117: what both lists have when they can be changed — the bar (the box
   for all, Add, Del, Save, Load, Rel/Abs) ... */
void draw_list_bar(app_state_t *app, rubraview_renderer_t *rr, const rubraview_listwin_t *lw, double px, double py) {
    double small = lw->row_height * 0.5 * place_size(app, PF_LIST);   /* 1.25.0 */
    char del[40];
    size_t checked = list_checked_total(app);
    if (checked > 0) rubraview_fmt(del, sizeof(del), T("Del ({})"), PROVEN_ARG((size_t)checked)); else rubraview_fmt(del, sizeof(del), T("Del"));
    list_check_mark(rr, list_part_rect(app, lw, RUBRAVIEW_LISTWIN_ALL),
                    app->list_checked_count > 0 && checked == app->list_checked_count, checked > 0);
    list_button(rr, px, py, list_part_rect(app, lw, RUBRAVIEW_LISTWIN_ADD), T("Add"), small, false, COLOR_TEXT);
    list_button(rr, px, py, list_part_rect(app, lw, RUBRAVIEW_LISTWIN_URL), T("URL"), small, false, COLOR_TEXT);   /* RV-158 */
    list_button(rr, px, py, list_part_rect(app, lw, RUBRAVIEW_LISTWIN_DEL), del, small, false, checked > 0 ? COLOR_TEXT : COLOR_BOX_BORDER);
    list_button(rr, px, py, list_part_rect(app, lw, RUBRAVIEW_LISTWIN_SAVE), T("Save"), small, false, COLOR_TEXT);
    list_button(rr, px, py, list_part_rect(app, lw, RUBRAVIEW_LISTWIN_LOAD), T("Load"), small, false, COLOR_TEXT);
    list_button(rr, px, py, list_part_rect(app, lw, RUBRAVIEW_LISTWIN_PATHS), list_saves_whole_paths(app) ? T("Abs") : T("Rel"),
                small, false, COLOR_TEXT);
    /* the owner (2026-10-18): Edit's steps onto all of them, as copies; lit while Edit has a step */
    list_button(rr, px, py, list_part_rect(app, lw, RUBRAVIEW_LISTWIN_APPLY), T("Edit to all"), small, false,
                edit_panel_open(app) && app->edit_steps.cursor > 0 ? COLOR_TEXT : COLOR_BOX_BORDER);
    double head_h = rubraview_listwin_head_height(lw);
    rubraview_pal_rect_t rule = { lw->x + 2.0, lw->y + head_h - 1.0, lw->width - 4.0, 1.0 };
    rubraview_pal_render_fill_rect(rr, rule, COLOR_BOX_BORDER, 0.0);
}

/* 1.25.0: ... the tools row under it: .ext, the filter (its words, a caret while typed in
   the file window, an X to clear it), the sort and the order ... */
void draw_list_tools(app_state_t *app, rubraview_renderer_t *rr, const rubraview_listwin_t *lw, double px, double py, bool in_files) {
    double small = lw->row_height * 0.5 * place_size(app, PF_LIST);
    bool sort_desc = false;
    int sort_key = list_sort_state(app, false, &sort_desc);
    list_button(rr, px, py, list_part_rect(app, lw, RUBRAVIEW_LISTWIN_SORT), list_sort_label(app), small, sort_key > 0, COLOR_TEXT);
    list_button(rr, px, py, list_part_rect(app, lw, RUBRAVIEW_LISTWIN_ORDER), sort_desc ? "\xE2\x96\xBC" : "\xE2\x96\xB2", small, false, COLOR_TEXT);
    if (!lw->editable || !lw->tools) return;   /* a book's pages: put in order, nothing else (RV-399) */
    char ext[32];
    if (app->list_ext_off_n > 0) rubraview_fmt(ext, sizeof(ext), ".ext (-{})", PROVEN_ARG((size_t)app->list_ext_off_n)); else rubraview_fmt(ext, sizeof(ext), ".ext");
    list_button(rr, px, py, list_part_rect(app, lw, RUBRAVIEW_LISTWIN_EXT), ext, small, app->list_ext_off_n > 0, COLOR_TEXT);
    char shape[48];   /* RV-192 */
    rubraview_fmt(shape, sizeof(shape), "{} \xE2\x96\xBE", PROVEN_ARG(T("Shape")));
    list_button(rr, px, py, list_part_rect(app, lw, RUBRAVIEW_LISTWIN_SHAPE), shape, small, false, COLOR_TEXT);
    rubraview_rect_t f = list_part_rect(app, lw, RUBRAVIEW_LISTWIN_FILTER);
    if (f.width > 0.0) {
        rubraview_pal_rect_t box = { f.x + 2.0, f.y + 2.0, f.width - 4.0, f.height - 4.0 };
        bool typing = in_files ? app->list_filter_in_files : (app->rename_active && app->rename_is_listfilter);
        rubraview_pal_render_fill_rect(rr, box, THEMED(SURFACE_SUNKEN, 0xFF161616u), 2.0);
        rubraview_pal_render_stroke_rect(rr, box, typing ? THEMED(SELECTION, 0xFF5B9BD5u) : COLOR_BOX_BORDER, 1.0, 2.0);
        char words[160], cut[192];
        bool empty = app->list_filter[0] == '\0';
        rubraview_fmt(words, sizeof(words), "{}{}", PROVEN_ARG(empty && !typing ? T("Filter") : app->list_filter), PROVEN_ARG(typing && in_files ? "|" : ""));
        rubraview_pal_rect_t inner = { box.x + 6.0, box.y, box.width - 12.0 - (empty ? 0.0 : box.height), box.height };
        if (inner.width > 0.0) {
            proven_u8str_view_t shown = fit_text_measured(rr, cut, sizeof(cut), cstr(words), inner.width, small);
            if (shown.size > 0) rubraview_pal_render_draw_text(rr, shown, inner, small, empty && !typing ? THEMED(TEXT, 0x90F0F0F0u) : COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
        }
        if (!empty) list_button(rr, px, py, (rubraview_rect_t){ f.x + f.width - f.height, f.y, f.height, f.height }, "\xC3\x97", small, false, COLOR_TEXT);
    }
}

/* ... the four buttons at a row's left ... */
void draw_list_row_parts(app_state_t *app, rubraview_renderer_t *rr, const rubraview_listwin_t *lw, size_t i, size_t count,
                                double px, double py, size_t page) {
    double small = lw->row_height * 0.5 * place_size(app, PF_LIST);   /* 1.25.0 */
    bool checked = page < app->list_checked_count && app->list_checked[page];
    bool moves = !list_viewed(app);   /* 1.25.0: a filtered list's rows stay */
    list_check_mark(rr, rubraview_listwin_row_part_rect(lw, i, count, RUBRAVIEW_LISTWIN_ROW_CHECK), checked, false);
    list_button(rr, px, py, rubraview_listwin_row_part_rect(lw, i, count, RUBRAVIEW_LISTWIN_ROW_REMOVE), "x", small, false, COLOR_TEXT);
    list_button(rr, px, py, rubraview_listwin_row_part_rect(lw, i, count, RUBRAVIEW_LISTWIN_ROW_UP), "\xE2\x96\xB2", small * 0.8, false,
                moves && i > 0 ? COLOR_TEXT : COLOR_BOX_BORDER);
    list_button(rr, px, py, rubraview_listwin_row_part_rect(lw, i, count, RUBRAVIEW_LISTWIN_ROW_DOWN), "\xE2\x96\xBC", small * 0.8, false,
                moves && i + 1 < count ? COLOR_TEXT : COLOR_BOX_BORDER);
}

/* ... and, while a row is carried, a line where it would go. */
void draw_list_drop_line(app_state_t *app, rubraview_renderer_t *rr, const rubraview_listwin_t *lw, bool in_files) {
    size_t rows = rubraview_listwin_rows_visible(lw);
    if (!app->list_row_dragging || app->list_held_in_files != in_files) return;
    if (app->list_drop_at < lw->first || app->list_drop_at > lw->first + rows) return;
    rubraview_pal_rect_t line = { lw->x + 4.0, lw->y + rubraview_listwin_head_height(lw) + (double)(app->list_drop_at - lw->first) * lw->row_height - 1.0,
                                  lw->width - 8.0, 2.0 };
    rubraview_pal_render_fill_rect(rr, line, THEMED(SELECTION, 0xFF5B9BD5u), 0.0);
}

/* 1.25.0 (owner, 2026-10-20: "재생목록 위에 커서를 대면 해당 파일의 썸네일이 보이게"): the row pointed at,
   as a picture beside the list — the page itself when it is in memory, else its strip thumbnail. */
static void draw_list_tip(app_state_t *app, const rubraview_listwin_t *lw, size_t page, double win_w, double win_h) {
    app->list_tip_page = -1;
    rubraview_texture_t *tex = NULL;
    if (list_showing_outer(app)) {
        int32_t cur = current_page_index(app);
        if (page != app->book_row || cur < 0 || (size_t)cur >= page_count(app)) return;
        size_t bp = (size_t)cur;
        if (app->pages && app->pages[bp].texture && app->pages[bp].loaded) tex = app->pages[bp].texture;
        else if (bp < app->strip_cell_count && app->strip_cells[bp].texture) tex = app->strip_cells[bp].texture;
        if (!tex) return;
        app->list_tip_page = (int32_t)page;
    } else {
        app->list_tip_page = page < page_count(app) ? (int32_t)page : -1;
        if (app->list_tip_page < 0) return;
        if (app->pages && app->pages[page].texture && app->pages[page].loaded) tex = app->pages[page].texture;
        else if (page < app->strip_cell_count && app->strip_cells[page].texture) tex = app->strip_cells[page].texture;
        if (!tex) return;
    }
    int32_t tw = 0, th = 0;
    rubraview_pal_texture_size(tex, &tw, &th);
    if (tw <= 0 || th <= 0) return;
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    double side = 220.0 * dpi, k = side / (double)(tw > th ? tw : th);
    double w = (double)tw * k, h = (double)th * k;
    double x = lw->x - w - 10.0 * dpi;
    if (x < 4.0 * dpi) x = lw->x + lw->width + 10.0 * dpi;
    if (x + w > win_w) x = win_w - w - 4.0 * dpi;
    double y = app->pointer_y - h * 0.5;
    if (y + h > win_h - 4.0 * dpi) y = win_h - h - 4.0 * dpi;
    if (y < 4.0 * dpi) y = 4.0 * dpi;
    rubraview_pal_rect_t frame = { x - 3.0 * dpi, y - 3.0 * dpi, w + 6.0 * dpi, h + 6.0 * dpi };
    rubraview_pal_render_fill_rect(app->renderer, frame, THEMED(SURFACE, 0xF0202020u), 4.0 * dpi);
    rubraview_pal_render_stroke_rect(app->renderer, frame, COLOR_BOX_BORDER, 1.0, 4.0 * dpi);
    rubraview_mat3x2_t place = rubraview_mat3x2_multiply(rubraview_mat3x2_scale(w / (double)tw, h / (double)th), rubraview_mat3x2_translate(x, y));
    rubraview_pal_render_draw_texture(app->renderer, tex, place, RUBRAVIEW_INTERP_LINEAR);
}

/* 1.25.0: in its place's face (Settings › General) */
static void draw_listwin_in(app_state_t *app, double win_w, double win_h);
void draw_listwin(app_state_t *app, double win_w, double win_h) {
    int before = place_font_begin(app, PF_LIST, NULL);
    draw_listwin_in(app, win_w, win_h);
    place_font_end(app, before);
}

static void draw_listwin_in(app_state_t *app, double win_w, double win_h) {
    rubraview_listwin_t *lw = &app->listwin;
    app->list_tip_page = -1;
    if (!lw->open) return;
    listwin_sync(app);
    size_t total = list_item_count(app);
    size_t count = list_rows(app);   /* 1.25.0: the rows shown */
    listwin_place_clear(app, win_w, win_h);
    int32_t current = list_current_item(app);
    if (current != app->listwin_shown_page && current >= 0) {   /* follow the file on screen */
        size_t at = list_row_of(app, (size_t)current);
        if (at != SIZE_MAX) rubraview_listwin_reveal(lw, at, count);
        app->listwin_shown_page = current;
    }
    double opacity = box_opacity(app, &app->toolbox);
    rubraview_pal_rect_t body = { lw->x, lw->y, lw->width, lw->height };
    /* See-through (owner: "반투명 플로팅"): the picture shows under the list. */
    rubraview_pal_render_fill_rect(app->renderer, body, rubraview_box_fade(COLOR_BOX_FILL, opacity * 0.75), 4.0);
    rubraview_pal_render_stroke_rect(app->renderer, body, COLOR_BOX_BORDER, 1.0, 4.0);

    bool outer = list_showing_outer(app);
    const char *what = (app->list_is_set || outer) ? T("Playlist") : app->source.archive_path.size > 0 ? T("In this archive") : T("In this folder");
    char title[96], tfit[96];
    int n = current >= 0 ? rubraview_fmt_cut(title, sizeof(title), "{}   {} / {}", PROVEN_ARG(what), PROVEN_ARG((int)(current + 1)), PROVEN_ARG((size_t)total))
                         : rubraview_fmt_cut(title, sizeof(title), "{}   {}", PROVEN_ARG(what), PROVEN_ARG((size_t)total));
    if (n > 0 && list_viewed(app) && (size_t)n < sizeof(title))
        n += rubraview_fmt_cut(title + n, sizeof(title) - (size_t)n, T("   ({} shown)"), PROVEN_ARG((size_t)count));
    if (n >= (int)sizeof(title)) n = (int)sizeof(title) - 1;
    double title_left = lw->x + lw->row_height * 0.4, title_right = rubraview_listwin_title_text_right(lw);
    rubraview_pal_rect_t head = { title_left, lw->y, title_right > title_left ? title_right - title_left : 0.0, lw->title_height };
    if (n > 0 && head.width > 0.0) {
        proven_u8str_view_t tview = fit_text_measured(app->renderer, tfit, sizeof(tfit), (proven_u8str_view_t){ (const proven_byte_t *)title, (size_t)n },
                                                      head.width, lw->title_height * 0.45);
        rubraview_pal_render_draw_text(app->renderer, tview, head, lw->title_height * 0.45, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    }
    if (lw->has_view_toggle) {
        rubraview_rect_t vr = rubraview_listwin_view_rect(lw);
        if (vr.width > 0.0) {
            list_button(app->renderer, app->pointer_x, app->pointer_y, vr,
                        app->book_list_pages ? T("Playlist") : T("Book pages"),
                        lw->title_height * 0.40, app->book_list_pages, COLOR_TEXT);
            rubraview_pal_render_stroke_rect(app->renderer, (rubraview_pal_rect_t){ vr.x + 1.0, vr.y + 1.0, vr.width - 2.0, vr.height - 2.0 },
                                             COLOR_BOX_BORDER, 1.0, 2.0);
        }
    }
    rubraview_rect_t cr = rubraview_listwin_close_rect(lw);
    rubraview_pal_rect_t close = { cr.x, cr.y, cr.width, cr.height };
    if (rubraview_rect_contains(cr, app->pointer_x, app->pointer_y)) {
        rubraview_pal_render_fill_rect(app->renderer, close, COLOR_CLOSE_HOVER, 4.0);
    }
    draw_sign(app->renderer, RUBRAVIEW_ICON_CLOSE, "X", close, lw->title_height * 0.4, COLOR_TEXT);
    /* R sizes the window when dragged, in a book's list too (RV-198); RV-197 maximizes it. */
    listwin_sign_button(app, app->renderer, rubraview_listwin_resize_rect(lw), RUBRAVIEW_ICON_RESIZE, "R", lw->title_height * 0.4, lw->resizing);
    draw_listwin_maximize(app, app->renderer, lw);

    double small = lw->row_height * 0.5 * place_size(app, PF_LIST);   /* 1.25.0 */
    if (lw->editable || lw->sort_only) {
        /* D-111: the bar acts on the list. */
        if (lw->editable) draw_list_bar(app, app->renderer, lw, app->pointer_x, app->pointer_y);
        draw_list_tools(app, app->renderer, lw, app->pointer_x, app->pointer_y, false);
    }

    size_t hovered = SIZE_MAX, index = 0;
    rubraview_listwin_part_t under = rubraview_listwin_hit(lw, app->pointer_x, app->pointer_y, count, &index);
    if (under == RUBRAVIEW_LISTWIN_ROW || (under >= RUBRAVIEW_LISTWIN_ROW_CHECK && under <= RUBRAVIEW_LISTWIN_ROW_DOWN)) hovered = index;
    size_t rows = rubraview_listwin_rows_visible(lw);
    double text_x = rubraview_listwin_row_text_x(lw);
    for (size_t i = lw->first; i < count && i < lw->first + rows; ++i) {
        size_t page = list_page(app, i);
        if (page == SIZE_MAX) break;
        rubraview_rect_t rr = rubraview_listwin_row_rect(lw, i, count);
        rubraview_pal_rect_t row = { rr.x + 2.0, rr.y, rr.width - 4.0, rr.height };
        bool checked = page < app->list_checked_count && app->list_checked[page];
        bool carried = app->list_row_dragging && (page == app->list_press_row ||
                       (checked && app->list_press_row < app->list_checked_count && app->list_checked[app->list_press_row]));
        if ((int32_t)page == current) rubraview_pal_render_fill_rect(app->renderer, row, (COLOR_TILE_CURRENT & 0x00FFFFFFu) | 0x90000000u, 2.0);
        else if (carried) rubraview_pal_render_fill_rect(app->renderer, row, THEMED(SELECTION, 0x405B9BD5u), 2.0);
        else if (checked) rubraview_pal_render_fill_rect(app->renderer, row, THEMED(SELECTION, 0x285B9BD5u), 2.0);
        else if (i == hovered) rubraview_pal_render_fill_rect(app->renderer, row, COLOR_TILE_FILL, 2.0);
        if ((int32_t)page == app->listwin_focus) rubraview_pal_render_stroke_rect(app->renderer, row, COLOR_TEXT, 1.0, 2.0);
        if (lw->editable) draw_list_row_parts(app, app->renderer, lw, i, count, app->pointer_x, app->pointer_y, page);
        char line[512], fit[512];
        proven_u8str_view_t name = list_item_name(app, page);
        int32_t cur_bp = current_page_index(app);
        int m = (outer && page == app->book_row && page_count(app) > 0 && cur_bp >= 0)
            ? rubraview_fmt_cut(line, sizeof(line), "{:4}   {}  [{} / {}]", PROVEN_ARG((size_t)(page + 1)),
                            PROVEN_ARG(rubraview_bytes_view(name.ptr, (int)(name.size < 440 ? name.size : 440))),
                            PROVEN_ARG((size_t)(cur_bp + 1)), PROVEN_ARG((size_t)page_count(app)))
            : rubraview_fmt_cut(line, sizeof(line), "{:4}   {}", PROVEN_ARG((size_t)(page + 1)),
                            PROVEN_ARG(rubraview_bytes_view(name.ptr, (int)(name.size < 480 ? name.size : 480))));
        rubraview_pal_rect_t text = { text_x + lw->row_height * 0.3, row.y, lw->x + lw->width - text_x - lw->row_height * 0.6, row.height };
        if (m > 0) rubraview_pal_render_draw_text(app->renderer,
                                                  files_fit_text(fit, sizeof(fit), (proven_u8str_view_t){ (const proven_byte_t *)line, (size_t)(m < (int)sizeof(line) ? m : (int)sizeof(line) - 1) },
                                                                 text.width, small),
                                                  text, small, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    }
    if (count == 0) {
        double head_h = rubraview_listwin_head_height(lw);
        double body_h = lw->height > head_h ? lw->height - head_h : lw->row_height * 2.0;
        rubraview_pal_rect_t empty = { lw->x + 8.0, lw->y + head_h, fmax(0.0, lw->width - 16.0), body_h };
        proven_u8str_view_t msg = total > 0 ? TU8("No matching files")
            : (!app->list_is_set && !outer && app->source.archive_path.size == 0) ? TU8("This folder is empty")
            : TU8("The list is empty");
        rubraview_pal_render_draw_text(app->renderer, msg, empty, small, THEMED(TEXT_DIM, 0xFF9AA2ACu), RUBRAVIEW_TEXT_CENTER);
    }
    draw_list_drop_line(app, app->renderer, lw, false);   /* a row being carried */
    /* A bar says where in a long list the rows are; RV-170: dragged, pressed or by its buttons it moves them. */
    draw_scrollbar(app, app->renderer, RVSB_LIST, app->pointer_x, app->pointer_y);
    if (hovered != SIZE_MAX && !app->list_row_dragging && !app->chooser.open) draw_list_tip(app, lw, list_page(app, hovered), win_w, win_h);
}

void draw_eqwin(app_state_t *app, double win_w, double win_h) {
    rubraview_eqwin_t *w = &app->eqwin;
    if (!w->open) return;
    rubraview_eqwin_place(w, win_w, win_h);
    rubraview_pal_rect_t body = { w->x, w->y, w->width, w->height };
    rubraview_pal_render_fill_rect(app->renderer, body, (COLOR_BOX_FILL & 0x00FFFFFFu) | 0xF0000000u, 4.0);
    rubraview_pal_render_stroke_rect(app->renderer, body, COLOR_BOX_BORDER, 1.0, 4.0);
    double pad = w->label_height * 0.5;

    int preset = eq_preset_now(app);
    proven_u8str_view_t name = eq_preset_label(preset);
    char title[96];
    int n = rubraview_fmt_cut(title, sizeof(title), T("Equaliser   {}"), PROVEN_ARG(rubraview_bytes_view(name.ptr, (int)name.size)));
    rubraview_pal_rect_t head = { w->x + pad, w->y, w->width - w->title_height - pad, w->title_height };
    if (n > 0) rubraview_pal_render_draw_text(app->renderer, (proven_u8str_view_t){ (const proven_byte_t *)title, (size_t)n }, head, w->title_height * 0.45,
                                              COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    rubraview_rect_t cr = rubraview_eqwin_close_rect(w);
    rubraview_pal_rect_t close = { cr.x, cr.y, cr.width, cr.height };
    if (rubraview_rect_contains(cr, app->pointer_x, app->pointer_y)) {
        rubraview_pal_render_fill_rect(app->renderer, close, COLOR_CLOSE_HOVER, 4.0);
    }
    draw_sign(app->renderer, RUBRAVIEW_ICON_CLOSE, "X", close, w->title_height * 0.4, COLOR_TEXT);

    for (int p = 0; p < RUBRAVIEW_EQWIN_PRESETS; ++p) {
        rubraview_rect_t r = rubraview_eqwin_preset_rect(w, (size_t)p);
        rubraview_pal_rect_t chip = { r.x, r.y, r.width, r.height };
        bool hover = rubraview_rect_contains(r, app->pointer_x, app->pointer_y);
        uint32_t fill = p == preset ? ((COLOR_TILE_CURRENT & 0x00FFFFFFu) | 0xC0000000u) : hover ? COLOR_TILE_FILL : THEMED(SURFACE, 0x40202020u);
        rubraview_pal_render_fill_rect(app->renderer, chip, fill, 3.0);
        rubraview_pal_render_draw_text(app->renderer, eq_preset_label(p), chip, w->preset_height * 0.36,
                                       COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }

    float gains[RUBRAVIEW_EQ_BANDS];
    eq_shown_gains(app, gains);
    const double *freqs = rubraview_eq_frequencies();
    for (size_t b = 0; b < RUBRAVIEW_EQ_BANDS; ++b) {
        rubraview_rect_t col = rubraview_eqwin_band_rect(w, b);
        rubraview_rect_t t = rubraview_eqwin_track_rect(w, b);
        double cx = t.x + t.width * 0.5;
        /* the track, the 0 dB line across it, and the knob */
        rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ cx - 2.0, t.y, 4.0, t.height }, THEMED(TEXT_DIM, 0x80A0A0A0u), 2.0);
        double zero = rubraview_eqwin_y_of(w, b, 0.0);
        rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ cx - t.width * 0.25, zero - 0.5, t.width * 0.5, 1.0 }, THEMED(TEXT, 0x60F0F0F0u), 0.0);
        double ky = rubraview_eqwin_y_of(w, b, gains[b]);
        double kw = t.width * 0.5, kh = w->label_height * 0.5;
        bool held = app->eqwin.sliding == (int)b;
        bool hover = rubraview_rect_contains(col, app->pointer_x, app->pointer_y);
        uint32_t knob = held ? COLOR_TILE_CURRENT : hover ? THEMED(TEXT, 0xFFFFFFFFu) : THEMED(TEXT, 0xFFD0D0D0u);
        rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ cx - kw * 0.5, ky - kh * 0.5, kw, kh }, knob, 3.0);
        char v[16];
        int m = rubraview_fmt_cut(v, sizeof(v), "{:+.1}", PROVEN_ARG((double)gains[b]));
        rubraview_pal_rect_t top = { col.x, col.y, col.width, w->label_height };
        if (m > 0) rubraview_pal_render_draw_text(app->renderer, (proven_u8str_view_t){ (const proven_byte_t *)v, (size_t)m }, top, w->label_height * 0.55,
                                                  COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
        char f[16];
        m = freqs[b] >= 1000.0 ? rubraview_fmt_cut(f, sizeof(f), "{}k", PROVEN_ARG(rubraview_g_text((char[32]){0}, (double)(freqs[b] / 1000.0), 6))) : rubraview_fmt(f, sizeof(f), "{}", PROVEN_ARG(rubraview_g_text((char[32]){0}, (double)(freqs[b]), 6)));
        rubraview_pal_rect_t bottom = { col.x, col.y + col.height - w->label_height, col.width, w->label_height };
        if (m > 0) rubraview_pal_render_draw_text(app->renderer, (proven_u8str_view_t){ (const proven_byte_t *)f, (size_t)m }, bottom, w->label_height * 0.55,
                                                  THEMED(TEXT, 0xC0F0F0F0u), RUBRAVIEW_TEXT_CENTER);
    }
}

/* Hover titlebar (§3.21.2, §3.21.3). Over the viewer it names the file;
   over the picker, the folder. */
/* 1.25.0 (owner, 2026-10-20: "UI에 쓰이는 여러 글꼴의 종류와 크기 등을 설정"): the face and size of a place's words,
   from Settings › General. begin sets the place's face and gives its size (a factor); end puts back the one before. */
static int g_place = PF_NONE;
static void place_font_apply(app_state_t *app, int which) {
    proven_u8str_view_t f = which == PF_TITLE ? rubraview_settings_get_text(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("font_titlebar"))
              : which == PF_MENU ? rubraview_settings_get_text(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("font_menu"))
              : which == PF_NAME ? rubraview_settings_get_text(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("font_name"))
              : which == PF_LIST ? rubraview_settings_get_text(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("font_list"))
              : which == PF_BUTTONS ? rubraview_settings_get_text(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("font_buttons")) : PROVEN_LIT("");
    rubraview_font_spec_t face = rubraview_font_spec_parse(f);
    rubraview_pal_render_set_text_font(app->renderer, face.family, face.weight, face.italic);
}

double place_size(app_state_t *app, int which) {
    double v = which == PF_TITLE ? rubraview_settings_get(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("size_titlebar"))
             : which == PF_MENU ? rubraview_settings_get(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("size_menu"))
             : which == PF_LIST ? rubraview_settings_get(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("size_list"))
             : which == PF_BUTTONS ? rubraview_settings_get(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("size_buttons")) : 100.0;
    if (which == PF_NAME) return name_scale(app);
    return v >= 60.0 && v <= 200.0 ? v / 100.0 : 1.0;
}

int place_font_begin(app_state_t *app, int which, double *size) {
    int before = g_place;
    g_place = which;
    place_font_apply(app, which);
    if (size) *size = place_size(app, which);
    return before;
}

void place_font_end(app_state_t *app, int before) {
    g_place = before;
    place_font_apply(app, before);
}

/* RV-181: a button's icon, at `size` (a share of its height), or its letter where the icon font is missing. */
void draw_sign(rubraview_renderer_t *r, uint32_t icon, const char *letter, rubraview_pal_rect_t box, double size, uint32_t argb) {
    if (icon && rubraview_pal_render_draw_icon(r, icon, box, size, argb)) return;
    rubraview_pal_render_draw_text(r, cstr(letter), box, size, argb, RUBRAVIEW_TEXT_CENTER);
}

/* 1.25.0: words drawn bold (twice, a hair apart) for what is on, plain for what is off. */
void draw_text_weight(app_state_t *app, proven_u8str_view_t text, rubraview_pal_rect_t r, double size, uint32_t argb, bool bold) {
    rubraview_pal_render_draw_text(app->renderer, text, r, size, argb, RUBRAVIEW_TEXT_CENTER);
    if (bold) rubraview_pal_render_draw_text(app->renderer, text, (rubraview_pal_rect_t){ r.x + size * 0.06, r.y, r.width, r.height },
                                             size, argb, RUBRAVIEW_TEXT_CENTER);
}

/* ---- RV-237 (owner, 2026-11-07): the volume's bar ----
   A press on the Toolbar's volume button opens a bar by it: the level along it (pressed or dragged), the percent at
   its right end, which a press turns into a box to type the percent in. The wheel over the button sets the volume
   at once and shows only the percent by the button for a moment. */
int volume_percent(const app_state_t *app) {
    return (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("volume")));
}

void volume_set(app_state_t *app, double percent) {
    if (percent < 0.0) percent = 0.0;
    if (percent > 100.0) percent = 100.0;
    rubraview_settings_set(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("volume"), percent);
    rubraview_settings_set(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("mute"), 0.0);   /* as Up and Down: a level set unmutes */
    settings_took_effect(app);
    note_activity(app);
}

static rubraview_rect_t volpop_frame(app_state_t *app) {
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    return rubraview_volpop_frame(app->volpop_button, (double)w, (double)h, rubraview_pal_window_dpi_scale(app->window));
}

void volpop_open_at(app_state_t *app, rubraview_rect_t button) {
    ctx_close(app);
    slidepop_close(app);
    app->volpop_open = true;
    app->volpop_drag = false;
    app->volpop_button = button;
}

void volpop_open_main(app_state_t *app) {   /* from a key, the menu or a Toolbar of its own: by the window's foot */
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    double s = rubraview_pal_window_dpi_scale(app->window);
    volpop_open_at(app, (rubraview_rect_t){ (double)w * 0.5 - 18.0 * s, (double)h - 80.0 * s, 36.0 * s, 36.0 * s });
}

void volpop_close(app_state_t *app) {
    app->volpop_open = app->volpop_drag = false;
}

void draw_volpop(app_state_t *app) {
    double s = rubraview_pal_window_dpi_scale(app->window);
    rubraview_renderer_t *r = app->renderer;
    if (rubraview_pal_time_now_seconds() < app->vol_flash_until) {   /* the wheel's percent, by the button */
        char line[16];
        int n = rubraview_fmt_cut(line, sizeof(line), "{}%", PROVEN_ARG(volume_percent(app)));
        rubraview_rect_t b = app->vol_flash_at;
        rubraview_pal_rect_t box = { b.x + b.width * 0.5 - 30.0 * s, b.y - 34.0 * s, 60.0 * s, 28.0 * s };
        if (box.y < 0.0) box.y = b.y + b.height + 6.0 * s;
        if (box.x < 0.0) box.x = 0.0;
        rubraview_pal_render_fill_rect(r, box, THEMED(SURFACE_RAISED, 0xF0303030u), 3.0 * s);
        rubraview_pal_render_stroke_rect(r, box, COLOR_BOX_BORDER, 1.0 * s, 3.0 * s);
        rubraview_pal_render_draw_text(r, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = n > 0 ? (size_t)n : 0 },
                                       box, 14.0 * s, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
    if (!app->volpop_open) return;
    rubraview_rect_t f = volpop_frame(app);
    rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ f.x, f.y, f.width, f.height }, THEMED(SURFACE, 0xF6202020u), 5.0 * s);
    rubraview_pal_render_stroke_rect(r, (rubraview_pal_rect_t){ f.x, f.y, f.width, f.height }, COLOR_TILE_CURRENT, 1.5 * s, 5.0 * s);
    rubraview_rect_t bar = rubraview_volpop_part(f, s, RUBRAVIEW_VOLPOP_BAR);
    double level = (double)volume_percent(app) / 100.0;
    bool muted = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("mute")) > 0.5;
    double mid = bar.y + bar.height * 0.5, track = 6.0 * s;
    rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ bar.x, mid - track * 0.5, bar.width, track }, THEMED(HOVER, 0x40FFFFFFu), track * 0.5);
    rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ bar.x, mid - track * 0.5, bar.width * level, track },
                                   muted ? THEMED(TEXT_DIM, 0xFF808080u) : COLOR_TILE_CURRENT, track * 0.5);
    double knob = 14.0 * s;
    rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ bar.x + bar.width * level - knob * 0.5, mid - knob * 0.5, knob, knob }, COLOR_TEXT, knob * 0.5);
    rubraview_rect_t fr = rubraview_volpop_part(f, s, RUBRAVIEW_VOLPOP_FIELD);
    rubraview_pal_rect_t field = { fr.x, fr.y, fr.width, fr.height };
    char line[16];
    int nl = rubraview_fmt_cut(line, sizeof(line), "{}%", PROVEN_ARG(volume_percent(app)));
    proven_u8str_view_t text = { .ptr = (const proven_byte_t *)line, .size = nl > 0 ? (size_t)nl : 0 };
    bool hover = rubraview_rect_contains(fr, app->pointer_x, app->pointer_y);
    rubraview_pal_render_fill_rect(r, field, hover ? THEMED(HOVER, 0x50FFFFFFu) : THEMED(HOVER, 0x28FFFFFFu), 3.0 * s);
    rubraview_pal_render_stroke_rect(r, field, COLOR_BOX_BORDER, 1.0 * s, 3.0 * s);
    rubraview_pal_render_draw_text(r, text, field, 14.0 * s, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
}

bool volpop_press(app_state_t *app, double x, double y) {
    if (!app->volpop_open) return false;
    double s = rubraview_pal_window_dpi_scale(app->window);
    rubraview_rect_t f = volpop_frame(app);
    rubraview_volpop_part_t part = rubraview_volpop_part_at(f, s, x, y);
    if (part == RUBRAVIEW_VOLPOP_FIELD) { number_card_begin(app, NUMBER_VOLUME); return true; }   /* RV-267: in the input card */
    if (part == RUBRAVIEW_VOLPOP_BAR) {
        app->volpop_drag = true;
        volume_set(app, rubraview_volpop_value_at(rubraview_volpop_part(f, s, RUBRAVIEW_VOLPOP_BAR), x));
        return true;
    }
    if (!rubraview_rect_contains(f, x, y)) volpop_close(app);   /* a press away closes it, and is spent */
    return true;
}

bool volpop_motion(app_state_t *app, double x, double y) {
    (void)y;
    if (!app->volpop_open || !app->volpop_drag) return false;
    double s = rubraview_pal_window_dpi_scale(app->window);
    volume_set(app, rubraview_volpop_value_at(rubraview_volpop_part(volpop_frame(app), s, RUBRAVIEW_VOLPOP_BAR), x));
    return true;
}

bool volpop_release(app_state_t *app) {
    if (!app->volpop_drag) return false;
    app->volpop_drag = false;
    return true;
}

bool volpop_key(app_state_t *app, rubraview_key_combo_t combo) {
    if (!app->volpop_open) return false;
    if (key_is(combo, "Escape") || key_is(combo, "Enter")) { volpop_close(app); return true; }
    return false;
}

/* The volume button under the pointer in the docked Toolbar; its place in `at`. */
static bool volume_tile_at(app_state_t *app, double x, double y, rubraview_rect_t *at) {
    if (app->toolbox.state == RUBRAVIEW_BOX_COLLAPSED || app->toolbox.state == RUBRAVIEW_BOX_DETACHED) return false;
    rubraview_tile_metrics_t m = tile_metrics(rubraview_pal_window_dpi_scale(app->window));
    int32_t tile = rubraview_box_tile_at(&app->toolbox, &m, x, y);
    if (tile < 0 || tile >= app->toolbox_tile_count || !proven_u8str_view_eq(app->toolbox_tiles[tile].action, PROVEN_LIT("media_volume")))
        return false;
    *at = rubraview_box_tile_rect(&app->toolbox, &m, tile);
    return true;
}

bool volume_tile_wheel(app_state_t *app, double x, double y, double notches) {
    rubraview_rect_t at = {0};
    bool on_bar = app->volpop_open && rubraview_rect_contains(volpop_frame(app), x, y);
    if (notches == 0.0 || (!on_bar && !volume_tile_at(app, x, y, &at))) return false;
    volume_set(app, (double)volume_percent(app) + (notches > 0.0 ? 5.0 : -5.0));
    if (!on_bar) {
        app->vol_flash_at = at;
        app->vol_flash_until = rubraview_pal_time_now_seconds() + 1.2;
    }
    return true;
}
