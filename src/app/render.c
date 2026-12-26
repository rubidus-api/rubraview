/*
 * Rendering: the tiles and boxes, the page bar and strip, the picker drawn, subtitles drawn, the logo, a frame
 * and what changed since the last (RV-163, D-197: moved from main.c as it was).
 */
#include "app.h"

/* ---- rendering ---- */

/* The viewer the menu's toggle captions read their state from. */
const app_state_t *g_caption_app;

/* Tile captions for the menu box come from the current menu level, with
   the Back tile at index 0 below the root (§3.6.2). A submenu ends in
   ">", a toggle says whether it is on, the choice in use is marked, and
   what cannot act on the page on screen is dimmed. */
proven_u8str_view_t menu_tile_caption(const rubraview_menu_state_t *menu, int32_t tile, proven_mem_mut_t scratch_view,
                                 bool *out_enabled, bool *out_current) {
    char *scratch = (char *)scratch_view.ptr;
    size_t scratch_size = (size_t)scratch_view.size;
    if (out_enabled) *out_enabled = true;
    if (out_current) *out_current = false;
    if (rubraview_menu_has_back_tile(menu) && tile == 0) return TU8("< Back");
    const rubraview_menu_item_t *item = rubraview_menu_item_at(menu, tile);
    if (!item) return PROVEN_LIT("");
    bool submenu = item->child_count > 0;
    rubraview_action_state_t st = { .enabled = true, .mark = RUBRAVIEW_MARK_NONE };
    if (!submenu && g_caption_app) {
        rubraview_action_facts_t facts = action_facts(g_caption_app);
        st = rubraview_action_state(item->action, &facts);
    }
    if (out_enabled) *out_enabled = st.enabled;
    if (out_current) *out_current = st.mark == RUBRAVIEW_MARK_CURRENT;
    if (g_caption_app && rubraview_confirm_armed(&g_caption_app->menu_confirm, item - menu->tree->items,
                                                 rubraview_pal_time_now_seconds())) {
        return proven_u8str_view_eq(item->action, PROVEN_LIT("recent_clear")) ? TU8("Clear?") : TU8("Delete?");
    }
    return rubraview_tile_caption(item->label, submenu, st.mark, st.value, rubraview_mem_mut(scratch, scratch_size));
}

static proven_u8str_view_t box_opacity_key(const rubraview_box_t *box) {
    return box->kind == RUBRAVIEW_BOX_MENU ? PROVEN_LIT("menubox_opacity") : PROVEN_LIT("toolbox_opacity");
}

double box_opacity(const app_state_t *app, const rubraview_box_t *box) {
    /* Spelled out, not through box_opacity_key: check-settings.py finds reads by their literal keys. */
    return box->kind == RUBRAVIEW_BOX_MENU ? rubraview_settings_get(&app->settings, PROVEN_LIT("ui"), PROVEN_LIT("menubox_opacity"))
                                           : rubraview_settings_get(&app->settings, PROVEN_LIT("ui"), PROVEN_LIT("toolbox_opacity"));
}

/* D-15: Alt + wheel over a box. Returns true when the wheel was spent on it. */
/* 1.25.0 (owner, 2026-10-20; by the anchors' old names): the wheel over F with Alt makes the Floating Icon Group more
   or less see-through; over T its buttons bigger or smaller. RV-171 (owner, 2026-10-25): the plain wheel over F
   goes through the file list as the wheel over the picture does, the strip below shown as Settings say; the
   buttons a row, which it set before, are R's (the grip). */
static bool box_anchor_wheel(app_state_t *app, double x, double y, double notches, uint32_t modifiers) {
    if (app->toolbox.state == RUBRAVIEW_BOX_DETACHED || notches == 0.0) return false;
    rubraview_tile_metrics_t metrics = tile_metrics(rubraview_pal_window_dpi_scale(app->window));
    rubraview_box_t *b = &app->toolbox;
    char line[64];
    int n = 0;
    if (rubraview_rect_contains(rubraview_box_grip_rect(b, &metrics), x, y)) {   /* RV-178: R, the Floating Icon Group's own size */
        double size = rubraview_box_widget_size_step(rubraview_settings_get(&app->settings, PROVEN_LIT("ui"), PROVEN_LIT("widget_size")), notches);
        rubraview_settings_set(&app->settings, PROVEN_LIT("ui"), PROVEN_LIT("widget_size"), size);
        g_widget_scale = size / 100.0;   /* at once; the settings file keeps it */
        n = rubraview_fmt_cut(line, sizeof(line), T("Floating Icon Group size {}%"), PROVEN_ARG((int)lround(size)));
        if (n > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)n });
        note_activity(app);
        return true;
    }
    rubraview_anchor_half_t half = rubraview_box_anchor_half_at(&app->toolbox, &metrics, x, y);
    if (half == RUBRAVIEW_ANCHOR_NONE) return false;
    if (half == RUBRAVIEW_ANCHOR_CLICK && !(modifiers & RUBRAVIEW_MOD_ALT)) {
        /* RV-236 (owner, 2026-11-07: "플로팅 위젯 왼쪽 버튼 위에서 휠을 돌리면 플로팅 버튼 크기가 변하게 ... 현재 마우스 커서 위치에
           왼쪽 버튼의 중앙이 오게 ... 동작 끝나면 화면 가장자리 바깥에 벗어나지 못하게 재조정"): F sizes the Floating Icon Group as R
           does (RV-171's file before or after is the picture's wheel's), F's centre kept under the pointer while the
           wheel turns; boxes_place brings it inside 0.8 s after the last notch */
        double size = rubraview_box_widget_size_step(rubraview_settings_get(&app->settings, PROVEN_LIT("ui"), PROVEN_LIT("widget_size")), notches);
        rubraview_settings_set(&app->settings, PROVEN_LIT("ui"), PROVEN_LIT("widget_size"), size);
        g_widget_scale = size / 100.0;
        double a = tile_metrics(rubraview_pal_window_dpi_scale(app->window)).anchor_size;
        b->anchor_x = x - a * 0.5;
        b->anchor_y = y - a * 0.5;
        app->widget_wheel_until = rubraview_pal_time_now_seconds() + 0.8;
        n = rubraview_fmt_cut(line, sizeof(line), T("Floating Icon Group size {}%"), PROVEN_ARG((int)lround(size)));
        if (n > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)n });
        note_activity(app);
        return true;
    }
    if (half == RUBRAVIEW_ANCHOR_CLICK && (modifiers & RUBRAVIEW_MOD_ALT)) {
        double next = rubraview_box_opacity_step(rubraview_settings_get(&app->settings, PROVEN_LIT("ui"), PROVEN_LIT("widget_opacity")), notches);
        rubraview_settings_set(&app->settings, PROVEN_LIT("ui"), PROVEN_LIT("widget_opacity"), next);
        rubraview_settings_set(&app->settings, PROVEN_LIT("ui"), PROVEN_LIT("toolbox_opacity"), next);   /* its toolbar with it */
        n = rubraview_fmt_cut(line, sizeof(line), T("Floating Icon Group {}%"), PROVEN_ARG((int)next));
    } else {
        double scale = (b->scale > 0.0 ? b->scale : 1.0) + (notches > 0.0 ? 0.1 : -0.1);
        rubraview_box_set_size(b, b->columns, scale);
        rubraview_settings_set(&app->settings, PROVEN_LIT("ui"), PROVEN_LIT("toolbox_size"), b->scale * 100.0);
        n = rubraview_fmt_cut(line, sizeof(line), T("buttons {}%"), PROVEN_ARG((int)lround(b->scale * 100.0)));
    }
    if (n > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)n });
    note_activity(app);
    return true;
}

bool box_wheel_opacity(app_state_t *app, double x, double y, double notches, uint32_t modifiers) {
    if (box_anchor_wheel(app, x, y, notches, modifiers)) return true;   /* 1.25.0 */
    if (!(modifiers & RUBRAVIEW_MOD_ALT)) return false;
    rubraview_tile_metrics_t metrics = tile_metrics(rubraview_pal_window_dpi_scale(app->window));
    rubraview_box_t *boxes[2] = { &app->menubox, &app->toolbox };
    for (size_t i = 0; i < 2; ++i) {
        if (boxes[i]->state == RUBRAVIEW_BOX_DETACHED) continue;
        if (!rubraview_rect_contains(rubraview_box_bounds(boxes[i], &metrics), x, y)) continue;
        double next = rubraview_box_opacity_step(box_opacity(app, boxes[i]), notches);
        rubraview_settings_set(&app->settings, PROVEN_LIT("ui"), box_opacity_key(boxes[i]), next);
        char line[48];
        int n = rubraview_fmt_cut(line, sizeof(line), "{} {}%", PROVEN_ARG(boxes[i]->kind == RUBRAVIEW_BOX_MENU ? T("menu box") : "toolbox"), PROVEN_ARG((int)next));
        if (n > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)n });
        note_activity(app);
        return true;
    }
    return false;
}

/* D-110: the speed tile. A tap goes round the usual speeds as before; held
   and dragged up or down, or with the wheel over it, the speed moves a
   tenth at a time. So the tap is decided when the button is let go. */
static void speed_nudge(app_state_t *app, double base, int steps) {
    double speed = floor((base + (double)steps * 0.1) * 10.0 + 0.5) / 10.0;
    if (speed < 0.3) speed = 0.3;   /* whole tenths: 0.25 is the ladder's own */
    if (fabs(speed - (app->media_speed > 0.0 ? app->media_speed : 1.0)) > 1e-6) speed_set(app, speed);
}

/* 1.24.0: where a list goes in the viewer's window when what opened it is elsewhere (the toolbox's own window). */
double chooser_main_x(app_state_t *app) {
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    return (double)w * 0.5 - 150.0 * rubraview_pal_window_dpi_scale(app->window);
}

double chooser_main_y(app_state_t *app) {
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    return (double)h * 0.25;
}

void speed_tile_press(app_state_t *app, double y, bool detached, bool interval) {
    app->speed_pressed = true;
    app->speed_dragged = false;
    app->speed_press_detached = detached;
    app->speed_press_interval = interval;   /* D-123: the slide show's Delay tile, half a second a step */
    app->speed_press_y = y;
    app->speed_press_base = interval ? app->slideshow.interval_seconds : app->media_speed > 0.0 ? app->media_speed : 1.0;
}

static void interval_nudge(app_state_t *app, double base, int steps) {
    double seconds = rubraview_slideshow_interval_nudge(base, steps);
    if (fabs(seconds - app->slideshow.interval_seconds) > 1e-6) interval_set(app, seconds);
}

void speed_tile_move(app_state_t *app, double y, bool detached) {
    if (!app->speed_pressed || app->speed_press_detached != detached) return;
    double step = 12.0 * rubraview_pal_window_dpi_scale(app->window);   /* a tenth every twelve pixels */
    int steps = (int)((app->speed_press_y - y) / step);
    if (steps == 0 && !app->speed_dragged) return;
    app->speed_dragged = true;
    if (app->speed_press_interval) interval_nudge(app, app->speed_press_base, steps);
    else speed_nudge(app, app->speed_press_base, steps);
    app->toolbox_window_drawn = 0.0;
}

void speed_tile_release(app_state_t *app, bool detached) {
    if (!app->speed_pressed || app->speed_press_detached != detached) return;
    app->speed_pressed = false;
    if (!app->speed_dragged) {   /* 1.24.0: a tap lists the speeds (or the delays); a drag still slides */
        proven_u8str_view_t action = app->speed_press_interval ? PROVEN_LIT("interval_cycle") : PROVEN_LIT("media_speed_cycle");
        double x = detached ? chooser_main_x(app) : app->pointer_x, y = detached ? chooser_main_y(app) : app->pointer_y;
        if (!chooser_open_tile(app, action, x, y, y)) handle_action(app, action);
    }
    app->toolbox_window_drawn = 0.0;
}

/* D-109: the wheel over a zoom tile (the percent, Zoom+, Zoom-) is the zoom, a step a notch. */
bool zoom_tile_wheel(app_state_t *app, double x, double y, double notches) {
    if (app->toolbox.state == RUBRAVIEW_BOX_DETACHED || notches == 0.0) return false;
    rubraview_tile_metrics_t metrics = tile_metrics(rubraview_pal_window_dpi_scale(app->window));
    int32_t tile = rubraview_box_tile_at(&app->toolbox, &metrics, x, y);
    if (tile < 0) return false;
    toolbox_refresh(app);
    if (tile >= app->toolbox_tile_count) return false;
    proven_u8str_view_t action = app->toolbox_tiles[tile].action;
    if (proven_u8str_view_eq(action, PROVEN_LIT("media_speed_cycle")) && (app->media || anim_plays(app))) {
        speed_nudge(app, app->media_speed > 0.0 ? app->media_speed : 1.0, notches > 0.0 ? 1 : -1);   /* D-110 */
        return true;
    }
    if (proven_u8str_view_eq(action, PROVEN_LIT("interval_cycle"))) {
        interval_nudge(app, app->slideshow.interval_seconds, notches > 0.0 ? 1 : -1);   /* D-123 */
        return true;
    }
    if (!proven_u8str_view_eq(action, PROVEN_LIT("zoom_cycle")) && !proven_u8str_view_eq(action, PROVEN_LIT("zoom_reset")) &&
        !proven_u8str_view_eq(action, PROVEN_LIT("zoom_in")) && !proven_u8str_view_eq(action, PROVEN_LIT("zoom_out"))) {
        /* 1.25.0 (owner, 2026-10-20): over a tile that chooses one of several, the wheel goes to the one before
           or after (its tile changing with it); a click still lists them */
        return chooser_wheel_tile(app, action, notches);
    }
    zoom_step(app, notches > 0.0);
    return true;
}

/* The strip's bar for a still picture: its place in the folder or archive. */
bool pagebar_shown(const app_state_t *app) {
    return !app->media && !anim_plays(app) && page_count(app) > 1;
}

/* A click on that bar: the page whose share of the bar it landed in. */
static void pagebar_click(app_state_t *app, double bar_x, double bar_width, double x) {
    size_t page = rubraview_pagebar_page(bar_x, bar_width, x, page_count(app));
    if ((int32_t)page == current_page_index(app)) return;
    go_to_spread(app, spread_for_chosen_page(app, (int32_t)page));
    update_precache(app);
}

/* The press also takes hold of the bar: moving the pointer turns the
   pages under it, as the film's seek bar does. */
void pagebar_press(app_state_t *app, double bar_x, double bar_width, double x, bool detached) {
    /* RV-115: held here, or every step of the drag after would count as the second try */
    size_t page = rubraview_pagebar_page(bar_x, bar_width, x, page_count(app));
    if ((int32_t)page != current_page_index(app) && !subs_may_leave(app)) return;
    pagebar_click(app, bar_x, bar_width, x);
    app->pagebar_dragging = true;
    app->pagebar_detached = detached;
    app->pagebar_x = bar_x;
    app->pagebar_width = bar_width;
    app->pagebar_last = rubraview_pal_time_now_seconds();
}

/* A page every tenth of a second at most while dragging — each is a
   decode — and the one under the pointer when it is let go. */
void pagebar_drag(app_state_t *app, double x, bool released) {
    double now = rubraview_pal_time_now_seconds();
    if (!released && now - app->pagebar_last < 0.1) return;
    app->pagebar_last = now;
    /* Pages all the way: a film or a song passed over does not stop the
       drag. Where it ends decides the bar: a film or a song there makes it
       that page's own seek bar again (owner, 2026-09-28). */
    if (page_count(app) > 1) pagebar_click(app, app->pagebar_x, app->pagebar_width, x);
    if (released) app->pagebar_dragging = false;
}

/* The strip's seek bar and the line under it: the file's name or, under
   the pointer, what the button does. Offsets put the layout on screen. */
/* What stands at the right of the strip's name: the place among the pages, or a film's or an
   animation's time. Nothing while a button is pointed at (the name row says its caption). */
static int strip_place_text(const app_state_t *app, int32_t hovered, proven_mem_mut_t place_view) {
    char *place = (char *)place_view.ptr;
    size_t size = (size_t)place_view.size;
    int n = (pagebar_shown(app) || app->pagebar_dragging) && hovered < 0
        ? rubraview_fmt_cut(place, size, "{} / {}", PROVEN_ARG((int)(current_page_index(app) + 1)), PROVEN_ARG((size_t)(page_count(app)))) : 0;
    if (app->media && !app->pagebar_dragging && hovered < 0 && app->media_info.duration_seconds > 0.0) {
        /* The film's time, its volume, speed and repeat: once on the bottom
           strip, which is gone (owner, 2026-09-29). */
        int volume = (int)rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("volume"));
        bool muted = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("mute")) > 0.5;
        n = (int)rubraview_media_status(rubraview_mem_mut(place, size), app->media_position, app->media_info.duration_seconds,
                                        volume, muted, app->media_speed, app->ab_a, app->ab_b).size;
        /* The sync moved by hand stays in sight while it is not nought (owner, 2026-10-16). */
        char sync[32];
        proven_u8str_view_t moved = rubraview_subtitle_offset_text(rubraview_mem_mut(sync, sizeof(sync)), app->subtitle.offset_seconds);
        if (moved.size > 0 && n > 0 && (size_t)n + 3 + moved.size < size) {
            n += rubraview_fmt_cut(place + n, size - (size_t)n, "   {}", PROVEN_ARG(rubraview_bytes_view(moved.ptr, (int)moved.size)));
        }
    }
    if (anim_plays(app) && !app->pagebar_dragging && hovered < 0) {
        /* D-82: an animation's time, and its speed when that is not 1x. */
        char at[32], total[32], speed[16] = "";
        proven_u8str_view_t a = rubraview_format_timecode(rubraview_mem_mut(at, sizeof(at)), play_position(app), false);
        proven_u8str_view_t t = rubraview_format_timecode(rubraview_mem_mut(total, sizeof(total)), play_duration(app), false);
        if (fabs(app->animation.speed - 1.0) > 1e-6) speed_text(rubraview_mem_mut(speed, sizeof(speed)), app->animation.speed);
        n = rubraview_fmt(place, size, "{} / {}{}{}{}", PROVEN_ARG(rubraview_bytes_view(a.ptr, (int)a.size)), PROVEN_ARG(rubraview_bytes_view(t.ptr, (int)t.size)),
                     PROVEN_ARG(speed[0] ? "  " : ""), PROVEN_ARG(speed), PROVEN_ARG(app->ab_a < 0.0 ? "" : app->ab_b < 0.0 ? "  A-" : "  A-B"));
        if (n < 0 || (size_t)n >= size) n = 0;
    }
    return n > 0 && (size_t)n < size ? n : 0;
}

static double strip_place_width(int n, double line_height) {
    return (double)n * line_height * 0.45;
}

/* D-124: how many rows the name takes in the strip, one to three, and whether the place goes
   under it on one more. Measured when the name, the width or the place's length changes. */
void strip_title_plan(app_state_t *app) {
    rubraview_tile_metrics_t base = tile_metrics(rubraview_pal_window_dpi_scale(app->window));
    rubraview_tile_metrics_t sized = rubraview_box_metrics(&app->toolbox, &base);
    rubraview_toolbox_shape_t shape = rubraview_box_toolbox_shape(&app->toolbox);
    shape.count = app->toolbox_tile_count;
    rubraview_toolbox_layout_t l = rubraview_toolbox_layout_shaped(&sized, &shape);   /* its width follows its lines */
    double width = l.title.width, line = sized.title_height, font = line * 0.72;
    proven_u8str_view_t name = page_count(app) > 0 ? page_display_name(app, (size_t)current_page_index(app)) : PROVEN_LIT("");
    char place[96];
    int n = strip_place_text(app, -1, rubraview_mem_mut(place, sizeof(place)));

    uint64_t key = 1469598103934665603ull;
    for (size_t i = 0; i < name.size; ++i) key = (key ^ (uint8_t)name.ptr[i]) * 1099511628211ull;
    key = (key ^ (uint64_t)(width * 16.0)) * 1099511628211ull;
    key = (key ^ (uint64_t)(line * 16.0)) * 1099511628211ull;
    key = (key ^ (uint64_t)n) * 1099511628211ull;
    if (key != app->strip_title_key || app->strip_title_lines < 1) {
        app->strip_title_key = key;
        int32_t lines = 1;
        bool below = false, cut_name = false;
        double one_w = 0.0, w = 0.0, h = 0.0, row = 0.0;
        double place_w = n > 0 ? strip_place_width(n, line) + line * 0.5 : 0.0;
        bool measured = name.size > 0 && width > 0.0 && rubraview_pal_render_measure_text(app->renderer, name, font, &one_w);
        if (measured && one_w + place_w > width) {
            /* The name does not fit beside the place: it gets the whole width, and rows. */
            below = n > 0;
            if (rubraview_pal_render_measure_text_wrapped(app->renderer, PROVEN_LIT("Ag"), font, width, &w, &row) && row > 0.0 &&
                rubraview_pal_render_measure_text_wrapped(app->renderer, name, font, width, &w, &h)) {
                lines = (int32_t)floor(h / row + 0.5);
            }
            if (lines < 1) lines = 1;
            if (lines > RUBRAVIEW_TOOLBOX_MAX_NAME_LINES) {
                /* Longer than its three rows: the longest beginning that fits, and an ellipsis. */
                lines = RUBRAVIEW_TOOLBOX_MAX_NAME_LINES;
                static const char DOTS[] = "\xE2\x80\xA6";
                size_t cap = sizeof(app->strip_name) - sizeof(DOTS);
                size_t low = 0, high = name.size < cap ? name.size : cap;
                while (low < high) {
                    size_t mid = (low + high + 1) / 2, cut = mid;
                    while (cut > 0 && cut < name.size && ((uint8_t)name.ptr[cut] & 0xC0) == 0x80) cut--;   /* not inside a character */
                    proven_sys_mem_copy(app->strip_name, name.ptr, cut);
                    proven_sys_mem_copy(app->strip_name + cut, DOTS, sizeof(DOTS));
                    bool fits = rubraview_pal_render_measure_text_wrapped(app->renderer, (proven_u8str_view_t){ (const proven_byte_t *)app->strip_name, cut + sizeof(DOTS) - 1 },
                                                                          font, width, &w, &h) && h <= row * ((double)lines + 0.5);
                    if (fits) low = mid;
                    else high = cut > 0 ? cut - 1 : 0;
                }
                while (low > 0 && low < name.size && ((uint8_t)name.ptr[low] & 0xC0) == 0x80) low--;
                proven_sys_mem_copy(app->strip_name, name.ptr, low);
                proven_sys_mem_copy(app->strip_name + low, DOTS, sizeof(DOTS));
                cut_name = true;
            }
            if (below) lines++;   /* the place's own row never takes one of the name's */
        }
        if (!cut_name) app->strip_name[0] = '\0';
        app->strip_title_lines = lines;
        app->strip_place_below = below;
    }
    app->toolbox.title_lines = app->strip_title_lines;
}

/* ---- RV-400 (owner, 2026-12-18: "툴바에서 제목이나 파일명 텍스트에 대해 블럭 설정하거나 Ctrl + A C"): the strip's name
   pressed and dragged over, all of it by a second press or Ctrl+A, copied by Ctrl+C; Esc or a press elsewhere lets go. ---- */

/* The name as the block that knows where each letter is, laid out as draw_text lays it. */
static rubraview_text_block_t *strip_name_block(rubraview_renderer_t *r, proven_u8str_view_t label, double width, double size) {
    double w = 0.0, row = 0.0;
    if (!rubraview_pal_render_measure_text_wrapped(r, PROVEN_LIT("Ag"), size, width, &w, &row) || row <= 0.0) row = size * 1.33;
    return rubraview_pal_text_block_make(r, label, &(rubraview_text_style_t){ .size = size, .line_spacing = row / size, .width = width, .wrap = true });
}

/* Where the name is noted for the press, and drawn with its selection; false: nothing selected, drawn as ever. */
static bool strip_name_draw(app_state_t *app, rubraview_renderer_t *r, proven_u8str_view_t label, rubraview_pal_rect_t rect, double size) {
    strip_sel_t *s = &app->strip_sel;
    if (label.size >= sizeof(s->shown)) { s->rect.width = 0.0; s->on = false; return false; }
    if (label.size != s->shown_len || proven_sys_mem_cmp(s->shown, label.ptr, label.size) != 0) {   /* another file: nothing of it is selected */
        s->on = s->dragging = false;
        proven_sys_mem_copy(s->shown, label.ptr, label.size);
        s->shown_len = label.size;
    }
    s->rect = (rubraview_rect_t){ rect.x, rect.y, rect.width, rect.height };
    s->size = size;
    if (!s->on || rect.width <= 0.0) return false;
    rubraview_text_block_t *b = strip_name_block(r, label, rect.width, size);
    if (!b) return false;
    double w = 0.0, h = 0.0;
    rubraview_pal_text_block_size(b, &w, &h);
    size_t from = s->a < s->b ? s->a : s->b, to = s->a < s->b ? s->b : s->a;
    rubraview_text_mark_t mark = { .start = from, .len = to - from, .argb = THEMED(SELECTION, 0xA05B9BD5u) };
    rubraview_pal_text_block_draw(r, b, rect.x, rect.y + (rect.height - h) * 0.5, COLOR_TEXT, &mark, 1);
    rubraview_pal_text_block_free(b);
    return true;
}

static size_t strip_name_at(app_state_t *app, rubraview_renderer_t *r, double x, double y) {
    strip_sel_t *s = &app->strip_sel;
    int before = place_font_begin(app, PF_NAME, NULL);
    rubraview_text_block_t *b = strip_name_block(r, rubraview_bytes_view(s->shown, s->shown_len), s->rect.width, s->size);
    place_font_end(app, before);
    if (!b) return 0;
    double w = 0.0, h = 0.0;
    rubraview_pal_text_block_size(b, &w, &h);
    size_t at = rubraview_pal_text_block_hit(b, x - s->rect.x, y - s->rect.y - (s->rect.height - h) * 0.5);
    rubraview_pal_text_block_free(b);
    return at;
}

bool strip_name_press(app_state_t *app, bool detached, double x, double y) {
    strip_sel_t *s = &app->strip_sel;
    rubraview_renderer_t *r = detached ? app->toolbox_renderer : app->renderer;
    if (!r || s->shown_len == 0 || !rubraview_rect_contains(s->rect, x, y)) return false;
    double now = rubraview_pal_time_now_seconds();
    bool again = now - s->pressed_at < 0.4;
    s->pressed_at = now;
    s->on = true;
    s->detached = detached;
    s->dragging = !again;
    s->a = again ? 0 : strip_name_at(app, r, x, y);
    s->b = again ? s->shown_len : s->a;
    note_activity(app);
    return true;
}

bool strip_name_drag(app_state_t *app, bool detached, double x, double y) {
    strip_sel_t *s = &app->strip_sel;
    rubraview_renderer_t *r = detached ? app->toolbox_renderer : app->renderer;
    if (!s->dragging || s->detached != detached || !r) return false;
    s->b = strip_name_at(app, r, x, y);
    note_activity(app);
    return true;
}

bool strip_name_release(app_state_t *app) {
    bool was = app->strip_sel.dragging;
    app->strip_sel.dragging = false;
    return was;
}

void strip_name_let_go(app_state_t *app) { app->strip_sel.on = app->strip_sel.dragging = false; }

bool strip_name_key(app_state_t *app, rubraview_key_combo_t combo) {
    strip_sel_t *s = &app->strip_sel;
    if (!s->on || app->rename_active || app->picker_open || app->toolbox.state == RUBRAVIEW_BOX_COLLAPSED) return false;
    if (combo.modifiers == 0 && key_is(combo, "Escape")) { strip_name_let_go(app); note_activity(app); return true; }
    if (combo.modifiers != RUBRAVIEW_MOD_CTRL) return false;
    if (key_is(combo, "A")) {
        s->a = 0;
        s->b = s->shown_len;
        note_activity(app);
        return true;
    }
    if (!key_is(combo, "C")) return false;
    bool all = s->a == s->b;   /* only pressed: the whole name */
    proven_u8str_view_t name = page_count(app) > 0 ? page_display_name(app, (size_t)current_page_index(app)) : PROVEN_LIT("");
    proven_u8str_view_t took = rubraview_strip_selected(rubraview_bytes_view(s->shown, s->shown_len), name, all ? 0 : s->a, all ? s->shown_len : s->b);
    if (took.size == 0) return true;
    char line[320];
    if (!rubraview_pal_clipboard_set_text(app->window, took)) { osd_say(app, TU8("the clipboard is in use by another program")); return true; }
    int n = rubraview_fmt(line, sizeof(line), T("copied: {}"), PROVEN_ARG(rubraview_bytes_view(took.ptr, (int)(took.size < 240 ? took.size : 240))));
    if (n > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)n < sizeof(line) ? (size_t)n : sizeof(line) - 1 });
    return true;
}

void draw_strip_head(app_state_t *app, rubraview_renderer_t *r, const rubraview_toolbox_layout_t *l,
                            double ox, double oy, int32_t hovered, double opacity) {
    /* Each group in a frame of its own (owner, 2026-10-15): a rounded
       ground of another colour, its edge drawn plain, under the buttons. */
    double round = l->group_pad * 1.5;
    for (int32_t k = 0; k < l->group_count; ++k) {
        rubraview_rect_t g = l->group_rects[k];
        rubraview_pal_rect_t f = { ox + g.x, oy + g.y, g.width, g.height };
        rubraview_pal_render_fill_rect(r, f, rubraview_box_fade(COLOR_GROUP_FILL, opacity), round);
        rubraview_pal_render_stroke_rect(r, f, rubraview_box_fade(COLOR_GROUP_BORDER, opacity), l->group_pad * 0.4, round);
    }
    if (l->timeline.width > 0.0) {
        rubraview_pal_rect_t track = { ox + l->timeline.x, oy + l->timeline.y + l->timeline.height * 0.35,
                                       l->timeline.width, l->timeline.height * 0.3 };
        rubraview_pal_render_fill_rect(r, track, THEMED(HOVER, 0x60FFFFFFu), track.height * 0.5);
        double duration = play_duration(app);
        double f = duration > 0.0 ? play_position(app) / duration : 0.0;
        bool pages = pagebar_shown(app) || app->pagebar_dragging;   /* held, it stays a page bar */
        if (pages) f = rubraview_pagebar_fraction((size_t)current_page_index(app), page_count(app));
        if (f < 0.0) f = 0.0;
        if (f > 1.0) f = 1.0;
        rubraview_pal_rect_t done = { track.x, track.y, track.width * f, track.height };
        rubraview_pal_render_fill_rect(r, done, COLOR_TILE_CURRENT, track.height * 0.5);
    }
    rubraview_pal_rect_t name = { ox + l->title.x, oy + l->title.y, l->title.width, l->title.height };
    proven_u8str_view_t label = hovered >= 0 && hovered < app->toolbox_tile_count ? rubraview_tr_ctx_u8("toolbox", app->toolbox_tiles[hovered].caption)
                                                                      : page_display_name(app, (size_t)current_page_index(app));
    char said[160];
    if (hovered >= 0 && hovered < app->toolbox_tile_count) {
        /* the state with the name: "Layout: book-rtl", "Crisp: on" (owner, 2026-10-14) */
        rubraview_action_facts_t facts = action_facts(app);
        rubraview_action_state_t st = rubraview_action_state(app->toolbox_tiles[hovered].action, &facts);
        label = rubraview_tile_caption(label, false, st.mark == RUBRAVIEW_MARK_CURRENT ? RUBRAVIEW_MARK_NONE : st.mark, st.value, rubraview_mem_mut(said, sizeof(said)));
    }
    if (hovered < 0 && app->strip_name[0]) label = cstr(app->strip_name);   /* D-124: cut to its rows */
    char place[96];
    int n = strip_place_text(app, hovered, rubraview_mem_mut(place, sizeof(place)));
    double line = l->title_line_height > 0.0 ? l->title_line_height : l->title.height;
    if (n > 0) {
        /* The place at the right end of the line, the name in what is left; or, where the
           name needs the width, on the last row by itself (D-124). */
        double w = strip_place_width(n, line);
        bool below = app->strip_place_below && l->title_lines > 1;
        rubraview_pal_rect_t right = { name.x + name.width - w, below ? name.y + name.height - line : name.y, w, line };
        rubraview_pal_render_draw_text(r, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)place, .size = (size_t)n }, right,
                                       line * 0.72, COLOR_TEXT, RUBRAVIEW_TEXT_RIGHT);
        if (below) name.height -= line;
        else name.width -= w + line * 0.5;
    }
    int before_name = place_font_begin(app, PF_NAME, NULL);   /* 1.25.0: file names in their own face */
    if (hovered >= 0 || !strip_name_draw(app, r, label, name, line * 0.72 * name_scale(app)))
        rubraview_pal_render_draw_text(r, label, name, line * 0.72 * name_scale(app), COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    place_font_end(app, before_name);
}

/* A strip button's face: its icon, or a short caption where the icon font is missing. */
void draw_strip_button(app_state_t *app, rubraview_renderer_t *r, rubraview_pal_rect_t tile, int32_t i,
                              const rubraview_action_facts_t *facts, bool hovered, uint32_t fill, uint32_t border) {
    /* RV-401: a shuffle that is on is seen without pointing at it: left on unseen, the order looks broken */
    bool lit = facts->repeat_mode == (int32_t)RUBRAVIEW_REPEAT_SHUFFLE && proven_u8str_view_eq(app->toolbox_tiles[i].action, PROVEN_LIT("toggle_shuffle"));
    rubraview_pal_render_fill_rect(r, tile, lit ? TITLEBAR_ON : hovered ? THEMED(SURFACE_RAISED, 0xE0343434u) : fill, 3.0);
    rubraview_pal_render_stroke_rect(r, tile, hovered ? COLOR_TILE_CURRENT : border, 1.0, 3.0);
    bool enabled = true;
    proven_u8str_view_t caption = toolbox_caption(app, &app->toolbox_tiles[i], &enabled);
    uint32_t ink = enabled ? COLOR_TEXT : THEMED(TEXT, 0x70F0F0F0u);
    uint32_t icon = rubraview_action_icon(app->toolbox_tiles[i].action, facts);
    if (skin_icon_draw(app, r, app->toolbox_tiles[i].action, tile, tile.height * 0.5, ink)) return;   /* R405.12 */
    if (icon && proven_u8str_view_eq(app->toolbox_tiles[i].action, PROVEN_LIT("fit_cycle"))) {
        /* The fit's sign above and its short name below, both changing with the fit (owner, 2026-10-15). */
        rubraview_pal_rect_t top = { tile.x, tile.y + tile.height * 0.06, tile.width, tile.height * 0.58 };
        rubraview_pal_rect_t bottom = { tile.x, tile.y + tile.height * 0.60, tile.width, tile.height * 0.36 };
        if (rubraview_pal_render_draw_icon(r, icon, top, tile.height * 0.38, ink)) {
            rubraview_pal_render_draw_text(r, caption, bottom, tile.height * 0.27, ink, RUBRAVIEW_TEXT_CENTER);
            return;
        }
    }
    if (proven_u8str_view_eq(app->toolbox_tiles[i].action, PROVEN_LIT("center_picture"))) {
        /* 1.25.0: a square with a cross through its middle */
        double side = tile.height * 0.42, cx = tile.x + tile.width * 0.5, cy = tile.y + tile.height * 0.5, th = fmax(1.2, tile.height * 0.045);
        rubraview_pal_render_stroke_rect(r, (rubraview_pal_rect_t){ cx - side * 0.5, cy - side * 0.5, side, side }, ink, th, 1.0);
        rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ cx - side * 0.36, cy - th * 0.5, side * 0.72, th }, ink, 0.0);
        rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ cx - th * 0.5, cy - side * 0.36, th, side * 0.72 }, ink, 0.0);
        return;
    }
    if (icon && rubraview_pal_render_draw_icon(r, icon, tile, tile.height * 0.5, ink)) return;
    /* A word longer than five letters ("Stretch") is drawn smaller to stay inside; a caption
       of two rows ("Real\nsize") keeps its size (owner, 2026-10-15). */
    size_t longest = 0, run = 0;
    for (size_t k = 0; k < caption.size; ++k) {
        if (caption.ptr[k] == '\n') run = 0;
        else if (((uint8_t)caption.ptr[k] & 0xC0) != 0x80 && ++run > longest) longest = run;
    }
    double size = tile.height * 0.34;
    if (longest > 5) size = fmax(tile.height * 0.22, size * 5.0 / (double)longest);
    size *= place_size(app, PF_BUTTONS);   /* 1.25.0 */
    rubraview_pal_render_draw_text(r, caption, tile, size, ink, RUBRAVIEW_TEXT_CENTER);
}

/* The owner (2026-10-18): a tile's words all inside it in every language —
   smaller when they would not fit, each word whole on its line. Sizes are
   remembered by the words and the tile's size, so a frame measures nothing. */
/* A Korean word is never split between its syllables (DirectWrite would,
   "최근 파 / 일"): a word joiner (U+2060) between each two of a word. */
static proven_u8str_view_t tile_caption_keep_words(proven_u8str_view_t caption, char *buf, size_t cap) {
    size_t n = 0;
    bool last_hangul = false;
    for (size_t i = 0; i < caption.size;) {
        unsigned char c = (unsigned char)caption.ptr[i];
        size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (i + len > caption.size) len = caption.size - i;
        bool hangul = len == 3 && c >= 0xEA && c <= 0xED;
        if (hangul && last_hangul) {
            if (n + 3 >= cap) return caption;
            proven_sys_mem_copy(buf + n, "\xE2\x81\xA0", 3);
            n += 3;
        }
        if (n + len >= cap) return caption;
        proven_sys_mem_copy(buf + n, caption.ptr + i, len);
        n += len;
        last_hangul = hangul;
        i += len;
    }
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buf, .size = n };
}

static double tile_caption_size(app_state_t *app, proven_u8str_view_t caption, rubraview_pal_rect_t tile, double size) {
    static struct { uint64_t key; double size; } memo[128];
    uint64_t key = 1469598103934665603ull;
    for (size_t i = 0; i < caption.size; ++i) key = (key ^ (unsigned char)caption.ptr[i]) * 1099511628211ull;
    key ^= (uint64_t)lround(tile.width * 8.0) << 40 ^ (uint64_t)lround(tile.height * 8.0) << 20 ^ (uint64_t)lround(size * 64.0);
    size_t slot = (size_t)(key % 128u);
    if (memo[slot].key == key && memo[slot].size > 0.0) return memo[slot].size;
    double room_w = tile.width - 6.0, room_h = tile.height - 4.0, smallest = size * 0.55;
    for (; size > smallest; size *= 0.92) {
        double w = 0.0, h = 0.0, word = 0.0;
        if (!rubraview_pal_render_measure_text_wrapped(app->renderer, caption, size, room_w, &w, &h)) break;
        bool fits = h <= room_h;
        for (size_t a = 0; fits && a < caption.size;) {   /* no word broken across lines */
            size_t b = a;
            while (b < caption.size && caption.ptr[b] != ' ') ++b;
            bool breaks = false;   /* Chinese and Japanese break between any two characters; Korean, Latin and Persian keep the word */
            for (size_t c = a; c < b; ++c) breaks = breaks || ((unsigned char)caption.ptr[c] >= 0xE3 && (unsigned char)caption.ptr[c] <= 0xE9);
            if (b > a && !breaks && rubraview_pal_render_measure_text(app->renderer, (proven_u8str_view_t){ caption.ptr + a, b - a }, size, &word) && word > room_w) fits = false;
            a = b + 1;
        }
        if (fits) break;
    }
    if (size < smallest) size = smallest;
    memo[slot].key = key;
    memo[slot].size = size;
    return size;
}

static void draw_box_in(app_state_t *app, const rubraview_box_t *box, const rubraview_tile_metrics_t *metrics,
                        const char *const *captions, int32_t caption_count, const rubraview_menu_state_t *menu);
/* 1.25.0: the Floating Icon Group's words in the buttons' face (Settings › General) */
void draw_box(app_state_t *app, const rubraview_box_t *box, const rubraview_tile_metrics_t *metrics,
                     const char *const *captions, int32_t caption_count,
                     const rubraview_menu_state_t *menu) {
    int before = place_font_begin(app, PF_BUTTONS, NULL);
    draw_box_in(app, box, metrics, captions, caption_count, menu);
    place_font_end(app, before);
}

static void draw_box_in(app_state_t *app, const rubraview_box_t *box, const rubraview_tile_metrics_t *metrics,
                        const char *const *captions, int32_t caption_count, const rubraview_menu_state_t *menu) {
    /* The menu opened from the title bar has no anchor: nothing to draw while it is folded. */
    bool anchored = !box->headless && !rubraview_box_is_bar(box);   /* RV-400 */
    if (!anchored && box->state == RUBRAVIEW_BOX_COLLAPSED) return;
    rubraview_rect_t bounds = rubraview_box_bounds(box, metrics);
    rubraview_pal_rect_t body = { bounds.x, bounds.y, bounds.width, bounds.height };

    /* D-15: each box its own opacity; the text stays solid. */
    double opacity = box_opacity(app, box);
    const uint32_t box_fill = rubraview_box_fade(COLOR_BOX_FILL, opacity);
    const uint32_t box_border = rubraview_box_fade(COLOR_BOX_BORDER, opacity);
    const uint32_t tile_fill = rubraview_box_fade(COLOR_TILE_FILL, opacity);

    rubraview_pal_render_fill_rect(app->renderer, body, box_fill, 2.0);
    rubraview_pal_render_stroke_rect(app->renderer, body, box_border, 1.0, 2.0);
    if (box->state != RUBRAVIEW_BOX_COLLAPSED && anchored) {
        /* Open, the grid sits beside the anchor, which keeps its own ground. */
        rubraview_rect_t a = rubraview_box_anchor_rect(box, metrics);
        rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ a.x, a.y, a.width, a.height }, box_fill, 2.0);
    }

    /* The anchor is two buttons, and they must not look like one. The
       left is outlined — it waits to be clicked; the right is filled —
       it answers the pointer on its own. */
    rubraview_rect_t click_half = rubraview_box_anchor_half_rect(box, metrics, RUBRAVIEW_ANCHOR_CLICK);
    rubraview_rect_t hover_half = rubraview_box_anchor_half_rect(box, metrics, RUBRAVIEW_ANCHOR_HOVER);

    rubraview_pal_rect_t left = { click_half.x, click_half.y, click_half.width, click_half.height };
    rubraview_pal_rect_t right = { hover_half.x, hover_half.y, hover_half.width, hover_half.height };

    if (anchored) {
        /* 1.25.0: F and T at the Floating Icon Group's own opacity (Settings › Display) */
        double wo = rubraview_settings_get(&app->settings, PROVEN_LIT("ui"), PROVEN_LIT("widget_opacity"));
        rubraview_pal_render_fill_rect(app->renderer, left, rubraview_box_fade(COLOR_BOX_FILL, wo), 2.0);
        rubraview_pal_render_stroke_rect(app->renderer, left, rubraview_box_fade(COLOR_BOX_BORDER, wo), 1.0, 2.0);
        rubraview_pal_render_fill_rect(app->renderer, right, rubraview_box_fade(COLOR_TILE_FILL, wo), 2.0);
        rubraview_pal_render_stroke_rect(app->renderer, right, rubraview_box_fade(COLOR_BOX_BORDER, wo), 1.0, 2.0);

        /* RFC-0002 §6.1 (owner, 2026-09-15): M for the menu box, T for the toolbox. */
        /* 1.25.0 (owner, 2026-10-20): F (the Floating Icon Group) and T (its toolbar) */
        /* RV-181: icons — F a grid of buttons, T arrows four ways (M's three lines) */
        double sign = metrics->anchor_size * 0.42 * place_size(app, PF_BUTTONS);
        draw_sign(app->renderer, box->kind == RUBRAVIEW_BOX_MENU ? RUBRAVIEW_ICON_MENU : RUBRAVIEW_ICON_TOOLBAR,
                  box->kind == RUBRAVIEW_BOX_MENU ? "M" : "F", left, sign, COLOR_TEXT);
        draw_sign(app->renderer, RUBRAVIEW_ICON_MOVE, "T", right, sign, COLOR_TEXT);
    }

    if (box->state == RUBRAVIEW_BOX_COLLAPSED) return;

    /* The pin, a third square beside the anchor while the box is open
       (owner, 2026-09-22): filled while the box stays open, an outline
       while it folds when the pointer leaves. */
    rubraview_rect_t pr = rubraview_box_pin_rect(box, metrics);
    rubraview_pal_rect_t pin = { pr.x, pr.y, pr.width, pr.height };
    bool pinned = rubraview_box_pin_shown_on(box);
    if (!box->headless) {
        /* 1.25.0: P, lit and bold while on */
        rubraview_pal_render_fill_rect(app->renderer, pin, pinned ? TITLEBAR_ON : box_fill, 2.0);
        rubraview_pal_render_stroke_rect(app->renderer, pin, box_border, 1.0, 2.0);
        if (!skin_icon_draw(app, app->renderer, PROVEN_LIT("pin"), pin, pr.height * 0.42, pinned ? COLOR_TEXT : THEMED(TEXT, 0xC8F0F0F0u)) &&   /* R405.12 */
            !rubraview_pal_render_draw_icon(app->renderer, RUBRAVIEW_ICON_PIN, pin, pr.height * 0.42, pinned ? COLOR_TEXT : THEMED(TEXT, 0xC8F0F0F0u)))   /* RV-181 */
            draw_text_weight(app, PROVEN_LIT("P"), pin, pr.height * 0.42, pinned ? COLOR_TEXT : THEMED(TEXT, 0xC8F0F0F0u), pinned);
        draw_box_grip(app, box, metrics, box_fill, box_border);
    }

    bool strip = box == &app->toolbox;
    rubraview_action_facts_t facts = action_facts(app);
    int32_t hovered = rubraview_box_tile_at(box, metrics, app->pointer_x, app->pointer_y);
    if (strip) {
        rubraview_tile_metrics_t sized = rubraview_box_metrics(box, metrics);
        rubraview_toolbox_shape_t shape = rubraview_box_toolbox_shape(box);
        rubraview_toolbox_layout_t l = rubraview_toolbox_layout_shaped(&sized, &shape);
        draw_strip_head(app, app->renderer, &l, bounds.x, bounds.y, hovered, opacity);
    }

    for (int32_t i = 0; i < box->tile_count; ++i) {
        rubraview_rect_t t = rubraview_box_tile_rect(box, metrics, i);
        rubraview_pal_rect_t tile = { t.x, t.y, t.width, t.height };
        if (strip && i < app->toolbox_tile_count) {
            draw_strip_button(app, app->renderer, tile, i, &facts, i == hovered, tile_fill, box_border);
            continue;
        }
        rubraview_pal_render_fill_rect(app->renderer, tile, tile_fill, 0.0);
        rubraview_pal_render_stroke_rect(app->renderer, tile, box_border, 1.0, 0.0);
        proven_u8str_view_t caption = PROVEN_LIT("");
        bool enabled = true, current = false;
        char scratch[64];
        if (menu) {
            caption = menu_tile_caption(menu, i, rubraview_mem_mut(scratch, sizeof(scratch)), &enabled, &current);
        } else if (captions && i < caption_count) {
            caption = cstr(captions[i]);
        }
        if (current) {
            rubraview_pal_render_stroke_rect(app->renderer, tile, COLOR_TILE_CURRENT, 2.0, 0.0);
        }
        char joined[384];
        if (caption.size > 0) caption = tile_caption_keep_words(caption, joined, sizeof(joined));
        if (caption.size > 0) {
            rubraview_pal_render_draw_text(app->renderer, caption, tile, tile_caption_size(app, caption, tile, t.height * 0.22),
                                           enabled ? COLOR_TEXT : THEMED(TEXT, 0x70F0F0F0u), RUBRAVIEW_TEXT_CENTER);
        }
    }
}

/* §3.15.2's three tiers: breadcrumb header, virtualised tile grid,
   action bar. Tiles are large enough to hit with a thumb over Remote
   Desktop, which is the whole reason this picker exists. */

/* How a page is scaled on screen: Settings › Viewer › Scaling filter,
   read at last (owner, 2026-09-29: "확대축소 품질개선" — it was shown but
   every page was drawn with plain cubic). Plain cubic samples a small
   neighbourhood and nothing more, so a page shrunk to fit — a 4000-pixel
   scan at a quarter of its size — kept only every fourth pixel's worth of
   detail and aliased; Direct2D's high-quality cubic filters first when it
   shrinks and is the same cubic when it enlarges. Pixel art (the toggle)
   still gets nearest. */
rubraview_interpolation_t page_interpolation(const app_state_t *app) {
    if (app->force_nearest) return RUBRAVIEW_INTERP_NEAREST;
    switch ((int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("viewer"), PROVEN_LIT("interpolation")))) {
        case 0:  return RUBRAVIEW_INTERP_NEAREST;
        case 1:  return RUBRAVIEW_INTERP_LINEAR;
        default: return RUBRAVIEW_INTERP_HIGH_QUALITY_CUBIC;
    }
}

/* RV-271 (owner, 2026-11-12: "mpv 처럼 가볍고 날씬한 느낌이 아닙니다"): a film is drawn with its own filter, bilinear
   unless Video › Film scaling filter says otherwise. The pictures' high-quality cubic filters first when it shrinks:
   once for a picture, but for a film every frame — on the VM's software renderer 1.3 cores of 2 for a 1080p film in a
   1280-pixel window, against a few hundredths with bilinear. bicubic keeps that filter for whoever wants it. */
rubraview_interpolation_t film_interpolation(const app_state_t *app) {
    if (app->force_nearest) return RUBRAVIEW_INTERP_NEAREST;
    switch ((int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("scaling")))) {
        case 0:  return RUBRAVIEW_INTERP_NEAREST;
        case 2:  return RUBRAVIEW_INTERP_HIGH_QUALITY_CUBIC;
        default: return RUBRAVIEW_INTERP_LINEAR;
    }
}

/* The filter page `index` is drawn with: the film's when it is the film that plays, the pictures' otherwise. */
rubraview_interpolation_t page_draw_interpolation(const app_state_t *app, int32_t index) {
    return (app->media && app->media_info.has_video && index == app->media_page) ? film_interpolation(app)
                                                                                : page_interpolation(app);
}

/* Where the details view's columns begin (owner, 2026-10-16): Name, Type, Size, Created,
   Modified, Resolution, Length. A narrow window lets Created go first, then Resolution,
   Length and Type, so the name keeps room to be read. A column let go is 0 wide. */

/* 1.25.0 (owner, 2026-10-20: "각 열의 너비를 드래그로 ... 열 사이의 순서도 드래그로"): each column's width (at 100 %)
   and their order after Name, left to right; kept in Settings (files.picker_columns). */
#define PICKER_DATE_W 118.0
double g_col_w[RUBRAVIEW_PICKER_SORT_COUNT] = { 0.0, 62.0, 84.0, PICKER_DATE_W, PICKER_DATE_W, 110.0, 80.0, 84.0 };   /* [0]: Name's own, 0 the window's rest */
static int g_col_order[RUBRAVIEW_PICKER_SORT_COUNT] = { 0, 1, 2, 3, 4, 5, 6, 7 };   /* R394: Name is one of them */

/* What Settings kept, back into the widths and order; anything else leaves them. */
void picker_columns_read(proven_u8str_view_t text) {
    if (!rubraview_picker_cols_read(text, g_col_w, g_col_order)) return;
    /* R393: the dates are shorter; a date column at the width it came with before gets the one it comes with now */
    if (g_col_w[RUBRAVIEW_PICKER_SORT_CREATED] == 140.0) g_col_w[RUBRAVIEW_PICKER_SORT_CREATED] = PICKER_DATE_W;
    if (g_col_w[RUBRAVIEW_PICKER_SORT_MODIFIED] == 140.0) g_col_w[RUBRAVIEW_PICKER_SORT_MODIFIED] = PICKER_DATE_W;
}

static void picker_columns_write(app_state_t *app) {
    char buf[160];
    size_t n = 0;
    for (int k = 1; k < RUBRAVIEW_PICKER_SORT_COUNT; ++k)
        n += (size_t)rubraview_fmt_cut(buf + n, sizeof(buf) - n, "{}{:.0}", PROVEN_ARG(k > 1 ? "," : ""), PROVEN_ARG((double)g_col_w[k]));
    for (int j = 0; j < RUBRAVIEW_PICKER_SORT_COUNT; ++j)
        n += (size_t)rubraview_fmt_cut(buf + n, sizeof(buf) - n, "{}{}", PROVEN_ARG(j == 0 ? ";" : ","), PROVEN_ARG((int)g_col_order[j]));
    if (g_col_w[0] > 0.0) n += (size_t)rubraview_fmt_cut(buf + n, sizeof(buf) - n, ";{:.0}", PROVEN_ARG((double)g_col_w[0]));   /* R393 */
    rubraview_settings_set_text(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_columns"), app_keep(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buf, .size = n }));
    settings_write_if_changed(app, false);
}

/* R393: the details view's table may be wider than the window; over the tiles the heads fit it, as before. */
picker_columns_t picker_detail_columns(const app_state_t *app, double win_w, double dpi) {
    if (picker_details(app)) return rubraview_picker_cols_wide(g_col_w, g_col_order, win_w, dpi, app->picker_hscroll, NULL);
    return rubraview_picker_cols_layout(g_col_w, g_col_order, win_w, dpi);
}

double picker_table_width(const app_state_t *app, double win_w, double dpi) {
    double total = win_w;
    if (picker_details(app)) (void)rubraview_picker_cols_wide(g_col_w, g_col_order, win_w, dpi, 0.0, &total);
    return total;
}

/* The room of the sideways bar over the bottom's buttons; 0 when the table is no wider than the window. */
double picker_hbar_height(const app_state_t *app, double dpi) {
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    return picker_table_width(app, (double)w, dpi) > (double)w + 0.5 ? PICKER_HBAR * dpi : 0.0;
}

void picker_hscroll_to(app_state_t *app, double x) {
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    double max = picker_table_width(app, (double)w, rubraview_pal_window_dpi_scale(app->window)) - (double)w;
    app->picker_hscroll = x > max ? max : x;
    if (!(app->picker_hscroll > 0.0)) app->picker_hscroll = 0.0;
}

/* The column under `x` on the heads' line, or -1. */
int picker_column_at(const picker_columns_t *c, double x) {
    for (int k = 0; k < RUBRAVIEW_PICKER_SORT_COUNT; ++k) {
        if (c->w[k] > 0.0 && x >= c->x[k] && x < c->x[k] + c->w[k]) return k;
    }
    return -1;
}

/* 1.25.0: the column whose left edge is within reach of `x` on the heads' line (the width of the one before it is
   dragged there), or -1. R394: never the first column's. */
int picker_column_edge(const picker_columns_t *c, double x, double dpi) {
    for (int k = 0; k < RUBRAVIEW_PICKER_SORT_COUNT; ++k)
        if (c->w[k] > 0.0 && fabs(x - c->x[k]) <= 6.0 * dpi && rubraview_picker_cols_left_of(c, g_col_order, k) >= 0) return k;
    return -1;
}

/* R393: the table's right end (the last column's), dragged too; RUBRAVIEW_PICKER_SORT_COUNT is its edge. */
double picker_table_end(const picker_columns_t *c) {
    double end = 0.0;
    for (int k = 0; k < RUBRAVIEW_PICKER_SORT_COUNT; ++k) if (c->w[k] > 0.0) end = fmax(end, c->x[k] + c->w[k]);
    return end;
}

static int picker_edge_at(const app_state_t *app, const picker_columns_t *c, double x, double dpi) {
    int k = picker_column_edge(c, x, dpi);
    return k < 0 && picker_details(app) && fabs(x - picker_table_end(c)) <= 6.0 * dpi ? RUBRAVIEW_PICKER_SORT_COUNT : k;
}

int picker_column_left_of(const picker_columns_t *c, int edge_col) {
    if (edge_col == RUBRAVIEW_PICKER_SORT_COUNT) return g_col_order[RUBRAVIEW_PICKER_SORT_COUNT - 1];
    return rubraview_picker_cols_left_of(c, g_col_order, edge_col);
}

static size_t picker_cell_text(const app_state_t *app, size_t index, int k, char *buf, size_t cap);

/* R394: how wide column `k` must be for what it holds and its head (logical px). The rows are many: the ones that look
   widest are measured, the rest passed over by a guess. */
static double picker_column_need(app_state_t *app, int k, double dpi) {
    enum { LOOK = 48 };
    double guess[LOOK];
    size_t at[LOOK], n = 0;
    char buf[64];
    for (size_t i = 0; i < app->picker_listing.count; ++i) {
        proven_u8str_view_t text = k == 0 ? app->picker_listing.entries[i].name
                                          : rubraview_bytes_view(buf, picker_cell_text(app, i, k, buf, sizeof buf));
        double g = rubraview_text_width_guess(text);
        if (g <= 0.0 || (n == LOOK && g <= guess[n - 1])) continue;
        size_t j = n < LOOK ? n++ : LOOK - 1;
        for (; j > 0 && guess[j - 1] < g; --j) { guess[j] = guess[j - 1]; at[j] = at[j - 1]; }
        guess[j] = g;
        at[j] = i;
    }
    double widest = 0.0, w = 0.0;
    for (size_t j = 0; j < n; ++j) {
        proven_u8str_view_t text = k == 0 ? app->picker_listing.entries[at[j]].name
                                          : rubraview_bytes_view(buf, picker_cell_text(app, at[j], k, buf, sizeof buf));
        if (rubraview_pal_render_measure_text(app->renderer, text, 14.0 * dpi, &w)) widest = fmax(widest, w);
    }
    char head[48];
    int hn = rubraview_fmt(head, sizeof head, "{} \xE2\x96\xBC", PROVEN_ARG(rubraview_picker_sort_name((rubraview_picker_sort_key_t)k)));
    double head_w = 0.0;
    if (hn > 0 && hn < (int)sizeof head) (void)rubraview_pal_render_measure_text(app->renderer, rubraview_bytes_view(head, hn), 13.0 * dpi, &head_w);
    double body = widest / dpi + (k == 0 ? 4.0 + (PICKER_DETAIL_ROW - 4.0) + 8.0 + 8.0 : 16.0) + 2.0;
    return ceil(fmax(body, head_w / dpi + 18.0));
}

/* R394: an edge pressed twice: the column before it is as wide as its widest item, as in a spreadsheet. */
static void picker_column_autosize(app_state_t *app, int k, double dpi) {
    if (k < 0 || (k == 0 && !picker_details(app))) return;   /* over the tiles Name has the rest */
    double need = picker_column_need(app, k, dpi), max = k ? RUBRAVIEW_PICKER_COL_MAX_W : RUBRAVIEW_PICKER_NAME_MAX_W;
    double min = k ? RUBRAVIEW_PICKER_COL_MIN_W : RUBRAVIEW_PICKER_NAME_HARD_W;
    g_col_w[k] = need < min ? min : need > max ? max : need;
    picker_hscroll_to(app, app->picker_hscroll);
    picker_columns_write(app);
}

/* R394: the button beside the All box: each column as narrow as what it holds, Name the rest of the window. */
void picker_columns_fit(app_state_t *app) {
    double dpi = rubraview_pal_window_dpi_scale(app->window), need[RUBRAVIEW_PICKER_SORT_COUNT] = { 0.0 };
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    for (int k = 1; k < RUBRAVIEW_PICKER_SORT_COUNT; ++k) need[k] = picker_column_need(app, k, dpi);
    rubraview_picker_cols_fit(g_col_w, need, (double)w / dpi);
    app->picker_hscroll = 0.0;
    picker_columns_write(app);
}

/* A press on an edge of the heads: its drag begins. False when no edge is there. */
bool picker_columns_press(app_state_t *app, const picker_columns_t *cols, double x, double win_w, double dpi) {
    int edge = picker_edge_at(app, cols, x, dpi);
    if (edge < 0) return false;
    int left = picker_column_left_of(cols, edge);
    double now = rubraview_pal_time_now_seconds();
    bool twice = app->col_click_edge == edge + 1 && now - app->col_click_at < 0.45 && fabs(x - app->col_drag_x0) < 6.0 * dpi;
    app->col_click_edge = twice ? 0 : edge + 1;
    app->col_click_at = now;
    if (twice) { picker_column_autosize(app, left, dpi); return true; }
    app->col_drag = 1;
    app->col_drag_moved = false;
    app->col_drag_k = edge == RUBRAVIEW_PICKER_SORT_COUNT ? -1 : edge;
    app->col_drag_left = left;
    app->col_drag_x0 = x;
    app->col_drag_w0 = edge == RUBRAVIEW_PICKER_SORT_COUNT ? 0.0 : edge > 0 ? g_col_w[edge] : cols->w[0] / dpi;
    app->col_drag_w_left0 = left > 0 ? g_col_w[left] : cols->w[0] / dpi;
    app->col_drag_drop_guard = cols->w[RUBRAVIEW_PICKER_SORT_CREATED] > 0.0 || cols->w[RUBRAVIEW_PICKER_SORT_RESOLUTION] > 0.0 ||
                               cols->w[RUBRAVIEW_PICKER_SORT_LENGTH] > 0.0 || cols->w[RUBRAVIEW_PICKER_SORT_TYPE] > 0.0;
    app->col_drag_name0 = g_col_w[0];
    app->col_drag_slack = (picker_table_width(app, win_w, dpi) - win_w) / dpi;
    return true;
}

bool picker_columns_motion(app_state_t *app, double x, double y) {
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    rubraview_cursor_shape_t card_cur = card_hover_cursor(app, CARD_HOST_MAIN, x, y);
    if (app->col_drag == 1) {
        if (!app->col_drag_moved && fabs(x - app->col_drag_x0) < 2.0 * dpi) return true;   /* a press that is not a drag changes nothing */
        if (!app->col_drag_moved && picker_details(app)) {   /* Name stands still while another is dragged */
            int32_t ww = 0, wh = 0;
            rubraview_pal_window_get_size(app->window, &ww, &wh);
            g_col_w[0] = picker_detail_columns(app, (double)ww, dpi).w[0] / dpi;
        }
        app->col_drag_moved = true;
        if (picker_details(app))
            rubraview_picker_cols_drag(g_col_w, app->col_drag_left, app->col_drag_k, app->col_drag_w_left0, app->col_drag_w0,
                                       app->col_drag_slack, (x - app->col_drag_x0) / dpi);
        else
            rubraview_picker_cols_resize(g_col_w, app->col_drag_left, app->col_drag_k,
                                         app->col_drag_w_left0, app->col_drag_w0,
                                         app->col_drag_drop_guard, (x - app->col_drag_x0) / dpi);
        rubraview_pal_window_set_cursor_shape(app->window, RUBRAVIEW_CURSOR_SIZE_WE);
        return true;
    }
    if (app->col_drag == 2) {
        if (fabs(x - app->col_drag_x0) > 6.0 * dpi) app->col_drag_moved = true;
        rubraview_pal_window_set_cursor_shape(app->window, RUBRAVIEW_CURSOR_ARROW);
        return true;
    }
    if (card_cur != RUBRAVIEW_CURSOR_ARROW || (app->card.open && rubraview_card_hit(&app->card, x, y) != RUBRAVIEW_CARD_OUTSIDE)) {
        rubraview_pal_window_set_cursor_shape(app->window, card_cur);
        return false;
    }
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    picker_columns_t cols = picker_detail_columns(app, (double)w, dpi);
    double top = picker_grid_top(app, dpi) - PICKER_DETAIL_HEAD * dpi;
    bool on_heads = y >= top && y < top + PICKER_DETAIL_HEAD * dpi;
    rubraview_pal_window_set_cursor_shape(app->window, (on_heads && picker_edge_at(app, &cols, x, dpi) >= 0)
                                                       ? RUBRAVIEW_CURSOR_SIZE_WE : RUBRAVIEW_CURSOR_ARROW);
    return false;
}

/* The press on the heads let go: a width kept, a column put where it was dropped, or a sort. */
bool picker_columns_release(app_state_t *app, double x) {
    int kind = app->col_drag, k = app->col_drag_k;
    bool moved = app->col_drag_moved;
    app->col_drag = 0;
    app->col_drag_moved = false;
    rubraview_pal_window_set_cursor_shape(app->window, RUBRAVIEW_CURSOR_ARROW);
    if (kind == 1) {
        if (!moved) { g_col_w[0] = app->col_drag_name0; return true; }
        double d = rubraview_pal_window_dpi_scale(app->window);
        int32_t ww = 0, wh = 0;
        rubraview_pal_window_get_size(app->window, &ww, &wh);
        if (picker_details(app) && fabs(picker_table_width(app, (double)ww, d) - (double)ww) < 2.0 * d) g_col_w[0] = 0.0;   /* as wide as the window: Name follows it */
        picker_hscroll_to(app, app->picker_hscroll);
        picker_columns_write(app);
        return true;
    }
    if (kind != 2) return false;
    if (!moved) { picker_sort_by(app, k); return true; }
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    picker_columns_t cols = picker_detail_columns(app, (double)w, dpi);
    if (rubraview_picker_cols_reorder(&cols, g_col_order, k, x)) {
        picker_columns_write(app);
    }
    return true;
}

/* "26-10-12 09:30" (R393), this machine's time; empty when there is none. */
static size_t picker_date_text(char *buf, size_t cap, int64_t unix_seconds) {
    buf[0] = '\0';
    if (unix_seconds <= 0) return 0;
    time_t t = (time_t)unix_seconds;
    struct tm local;
    if (localtime_s(&local, &t) != 0) return 0;
    return strftime(buf, cap, "%y-%m-%d %H:%M", &local);
}

/* R393: one line whatever the column's width: the letters are made small enough, and cut when even 6 px is too large. */
static void draw_cell_line(app_state_t *app, proven_u8str_view_t text, rubraview_pal_rect_t at, double font, uint32_t ink, rubraview_text_align_t align, double dpi) {
    char fit[64];
    double tw = 0.0;
    if (text.size == 0 || at.width <= 2.0) return;
    if (rubraview_pal_render_measure_text(app->renderer, text, font, &tw) && tw > at.width) {
        font = fmax(6.0 * dpi, font * at.width / tw * 0.97);
        text = fit_text_measured(app->renderer, fit, sizeof fit, text, at.width, font);
    }
    rubraview_pal_render_draw_text(app->renderer, text, at, font, ink, align);
}

/* R393: a name on one line, or in small letters on two, the second cut where it ends; never a third. What was measured
   for a name is kept, so that a list that moves measures only the rows that come. */
static void draw_name_lines(app_state_t *app, proven_u8str_view_t text, rubraview_pal_rect_t at, double font, double small, double outline, uint32_t ink,
                            rubraview_text_align_t align) {
    static struct { uint64_t key; uint32_t cut; } kept[512];   /* cut: 0 not known, 1 one line, else the first line's bytes + 1 */
    if (text.size == 0 || at.width <= 4.0) return;
    uint64_t key = 1469598103934665603ull;
    for (size_t i = 0; i < text.size; ++i) key = (key ^ text.ptr[i]) * 1099511628211ull;
    key = (key ^ (uint64_t)lround(at.width * 4.0)) * 1099511628211ull;
    key = (key ^ (uint64_t)lround(small * 64.0)) * 1099511628211ull;
    key = (key ^ (uint64_t)lround(font * 64.0)) * 1099511628211ull;
    key = (key ^ (uint64_t)app->ui_font_serial) * 1099511628211ull;
    size_t slot = (size_t)(key >> 20) % (sizeof kept / sizeof kept[0]);
    if (kept[slot].key != key || kept[slot].cut == 0) {
        double tw = 0.0;
        size_t cut = text.size;
        bool one = !rubraview_pal_render_measure_text(app->renderer, text, font, &tw) || tw <= at.width;
        if (!one && rubraview_pal_render_measure_text(app->renderer, text, small, &tw) && tw > at.width) {
            size_t lo = 0, hi = text.size;   /* the most bytes that fit on the first line */
            while (hi - lo > 1) {
                size_t mid = lo + (hi - lo) / 2, m = mid;
                while (m > lo && (text.ptr[m] & 0xC0) == 0x80) m--;
                if (m == lo) { m = mid; while (m < hi && (text.ptr[m] & 0xC0) == 0x80) m++; if (m >= hi) break; }
                if (rubraview_pal_render_measure_text(app->renderer, proven_u8str_view_slice(text, 0, m), small, &tw) && tw <= at.width) lo = m; else hi = m;
            }
            cut = rubraview_picker_name_break(text, lo);
            if (cut == 0) cut = text.size;
        }
        kept[slot].key = key;
        kept[slot].cut = one ? 1u : (uint32_t)cut + 1u;
    }
    if (kept[slot].cut == 1u) { draw_outlined_text_aligned(app->renderer, text, at, font, outline, ink, align); return; }
    size_t cut = kept[slot].cut - 1u;
    if (cut >= text.size) { draw_outlined_text_aligned(app->renderer, text, (rubraview_pal_rect_t){ at.x - 2.0, at.y, at.width + 4.0, at.height }, small, outline, ink, align); return; }
    char fit[1024];
    proven_u8str_view_t first = proven_u8str_view_slice(text, 0, cut), rest = proven_u8str_view_slice(text, cut, text.size - cut);
    double line = fmin(at.height * 0.5, small * 1.4), mid = at.y + at.height * 0.5;
    draw_outlined_text_aligned(app->renderer, first, (rubraview_pal_rect_t){ at.x - 2.0, mid - line, at.width + 4.0, line }, small, outline, ink, align);
    draw_outlined_text_aligned(app->renderer, fit_text_measured(app->renderer, fit, sizeof fit, rest, at.width, small),
                               (rubraview_pal_rect_t){ at.x - 2.0, mid, at.width + 4.0, line }, small, outline, ink, align);
}

/* What column `k` (not Name) says of a row. */
static size_t picker_cell_text(const app_state_t *app, size_t index, int k, char *buf, size_t cap) {
    const rubraview_fs_entry_t *entry = &app->picker_listing.entries[index];
    bool up = entry->is_directory && proven_u8str_view_eq(entry->name, PROVEN_LIT(".."));
    /* A folder, a drive or a page of a book has no size to give; a folder's dates are shown as a file's (R401: an
       extraction made folders, and nothing said when), a drive's and a page's are none (0). */
    bool no_file = entry->is_directory || (entry->size_bytes == 0 && entry->mtime == 0);
    bool no_date = up || (entry->size_bytes == 0 && entry->mtime == 0 && !entry->is_directory);
    rubraview_picker_media_t media = (app->picker_thumbs && index < app->picker_thumb_count)
                                         ? app->picker_thumbs[index].media : (rubraview_picker_media_t){ 0 };
    switch ((rubraview_picker_sort_key_t)k) {
        case RUBRAVIEW_PICKER_SORT_TYPE:     return up ? 0 : rubraview_picker_type_text(buf, cap, entry->name, entry->is_directory);
        case RUBRAVIEW_PICKER_SORT_SIZE:     return no_file ? 0 : rubraview_picker_size_text(buf, cap, entry->size_bytes);
        case RUBRAVIEW_PICKER_SORT_CREATED:  return no_date ? 0 : picker_date_text(buf, cap, entry->ctime);
        case RUBRAVIEW_PICKER_SORT_MODIFIED: return no_date ? 0 : picker_date_text(buf, cap, entry->mtime);
        case RUBRAVIEW_PICKER_SORT_RESOLUTION: {
            int w = media.width > 0 && media.height > 0 ? rubraview_fmt_cut(buf, cap, "{} x {}", PROVEN_ARG((int)media.width), PROVEN_ARG((int)media.height)) : 0;
            return w > 0 ? (size_t)w : 0;
        }
        case RUBRAVIEW_PICKER_SORT_LENGTH:   return media.seconds > 0.0 ? rubraview_format_timecode(rubraview_mem_mut(buf, cap), media.seconds, false).size : 0;
        case RUBRAVIEW_PICKER_SORT_RATING:   return entry->is_directory ? 0 : rating_text(buf, cap, rating_of(entry->path));
        default: return 0;
    }
}

/* The open-file screen as it is laid out this frame, for the parts that draw it. */
typedef struct picker_look {
    double win_w, win_h, dpi;
    double top, crumb_h, header_h, action_h;   /* the title's band; Row 1; where the rows begin; the bottom bar */
    bool details;                              /* the table, not the tiles */
    rubraview_virtual_range_t visible;         /* the rows on screen: only they are drawn */
    double cell, cell_w;
    size_t tile_cols;
    picker_columns_t cols;
    uint32_t browse_ink;                       /* RV-387: the mode's colour */
} picker_look_t;

/* The ‹ › of a strip that is longer than its place. */
static void draw_strip_arrows(app_state_t *app, const rubraview_hstrip_t *s, double size) {
    if (!s->overflow) return;
    rubraview_pal_rect_t la = { s->x, s->y, s->arrow_w, s->height };
    rubraview_pal_rect_t ra = { s->view_x + s->view_w, s->y, s->arrow_w, s->height };
    bool lo = s->can_left && pal_rect_has(la, app->pointer_x, app->pointer_y);
    bool ro = s->can_right && pal_rect_has(ra, app->pointer_x, app->pointer_y);
    rubraview_pal_render_fill_rect(app->renderer, la, lo ? COLOR_TILE_CURRENT : COLOR_TILE_FILL, 2.0);
    rubraview_pal_render_stroke_rect(app->renderer, la, COLOR_BOX_BORDER, 1.0, 2.0);
    rubraview_pal_render_draw_text(app->renderer, PROVEN_LIT("\xE2\x80\xB9"), la, size, s->can_left ? COLOR_TEXT : THEMED(TEXT, 0x45F0F0F0u), RUBRAVIEW_TEXT_CENTER);
    rubraview_pal_render_fill_rect(app->renderer, ra, ro ? COLOR_TILE_CURRENT : COLOR_TILE_FILL, 2.0);
    rubraview_pal_render_stroke_rect(app->renderer, ra, COLOR_BOX_BORDER, 1.0, 2.0);
    rubraview_pal_render_draw_text(app->renderer, PROVEN_LIT("\xE2\x80\xBA"), ra, size, s->can_right ? COLOR_TEXT : THEMED(TEXT, 0x45F0F0F0u), RUBRAVIEW_TEXT_CENTER);
}

/* The table's rows on screen, then the check box at each one's left. */
static void picker_draw_rows(app_state_t *app, const picker_look_t *v) {
    for (size_t i = 0; i < v->visible.count; ++i) {
        size_t index = v->visible.first + i;
        if (index >= app->picker_listing.count) break;
        const rubraview_fs_entry_t *entry = &app->picker_listing.entries[index];
        double y = v->header_h + (double)index * v->cell - app->picker.scroll_offset;
        if (y + v->cell < v->header_h || y > v->win_h - v->action_h) continue;

        rubraview_pal_rect_t row = { 4.0 * v->dpi, y, v->win_w - 8.0 * v->dpi, v->cell - 1.0 };
        bool picked = app->picker_selected && app->picker_selected[index];
        double thumb_x = 4.0 * v->dpi;   /* R394: in Name's column, wherever it is; the check box is before every column */
        double font = 14.0 * v->dpi;
        /* R364 (D-410): the focus a click chose is the strong fill; a ticked row only a tint beside its check box */
        bool chosen = app->picker_focus_set && index == app->picker.focus;
        if (chosen) rubraview_pal_render_fill_rect(app->renderer, row, COLOR_TILE_CURRENT, 0.0);
        else if (picked) rubraview_pal_render_fill_rect(app->renderer, row, PICKER_TICKED_TINT, 0.0);
        else if (index % 2 == 1) rubraview_pal_render_fill_rect(app->renderer, row, THEMED(HOVER, 0x18FFFFFFu), 0.0);
        if (index == app->picker.focus) rubraview_pal_render_stroke_rect(app->renderer, row, COLOR_TEXT, 1.0, 0.0);

        /* A small picture where there is one, then the name. */
        rubraview_texture_t *thumb = (app->picker_thumbs && index < app->picker_thumb_count)
                                         ? app->picker_thumbs[index].texture : NULL;
        double side = v->cell - 4.0 * v->dpi;
        if (thumb) {
            int32_t tw = 0, th = 0;
            rubraview_pal_texture_size(thumb, &tw, &th);
            if (tw > 0 && th > 0) {
                rubraview_pal_render_draw_texture(app->renderer, thumb, rubraview_mat3x2_multiply(
                    rubraview_mat3x2_scale(side / (double)tw, side / (double)th),
                    rubraview_mat3x2_translate(v->cols.name_x + thumb_x, y + 2.0 * v->dpi)), RUBRAVIEW_INTERP_LINEAR);
            }
        }
        char cellbuf[48];
        double name_x = v->cols.name_x + thumb_x + side + 8.0 * v->dpi;
        rubraview_pal_rect_t name = { name_x, y, v->cols.x[0] + v->cols.w[0] - name_x - 8.0 * v->dpi, v->cell };
        if (app->rename_active && app->rename_inplace && app->rename_is_picker && index == app->rename_picker_at) {   /* RV-293 E3 */
            double nx = fmax(4.0 * v->dpi, name.x);
            double nw = fmin(v->win_w - 4.0 * v->dpi, name.x + name.width) - nx;
            if (nw < 120.0 * v->dpi) {
                nw = fmin(v->win_w - 16.0 * v->dpi, 240.0 * v->dpi);
                nx = fmax(4.0 * v->dpi, fmin(nx, v->win_w - nw - 4.0 * v->dpi));
            }
            app->rename_inplace_rect = (rubraview_pal_rect_t){ nx, name.y, nw, name.height };
        }
        draw_name_lines(app, entry->name, name, font, 10.5 * v->dpi, 0.0, entry->is_directory ? THEMED(ACCENT, 0xFFB8D8FFu) : COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
        for (int k = 1; k < RUBRAVIEW_PICKER_SORT_COUNT; ++k) {
            if (v->cols.w[k] <= 0.0 || v->cols.x[k] > v->win_w || v->cols.x[k] + v->cols.w[k] < 0.0) continue;
            size_t n = picker_cell_text(app, index, k, cellbuf, sizeof cellbuf);
            rubraview_text_align_t align = k == RUBRAVIEW_PICKER_SORT_SIZE ? RUBRAVIEW_TEXT_RIGHT : RUBRAVIEW_TEXT_LEFT;
            uint32_t ink = COLOR_TEXT;   /* D-286 (owner, 2026-11-07: "확장자나 날짜 등이 흐린 글씨로 나오면 안되죠") */
            double x_pad = align == RUBRAVIEW_TEXT_LEFT ? 6.0 * v->dpi : 0.0;
            double w_pad = align == RUBRAVIEW_TEXT_RIGHT ? 14.0 * v->dpi : 10.0 * v->dpi;
            draw_cell_line(app, (proven_u8str_view_t){ (const proven_byte_t *)cellbuf, n },
                           (rubraview_pal_rect_t){ v->cols.x[k] + x_pad, y, fmax(0.0, v->cols.w[k] - w_pad), v->cell }, font, ink, align, v->dpi);
        }
    }

    for (size_t i = 0; i < v->visible.count; ++i) {   /* 1.22.0: a check box at each row's left */
        size_t index = v->visible.first + i;
        if (index >= app->picker_listing.count) break;
        rubraview_pal_rect_t box = picker_check_rect(app, index, v->win_w, v->dpi);
        if (box.y + box.height < v->header_h || box.y > v->win_h - v->action_h) continue;
        draw_picker_check(app, index, v->win_w, v->dpi);
    }
}

/* The tiles on screen: the picture or the kind, the name, the stars. */
static void picker_draw_tiles(app_state_t *app, const picker_look_t *v) {
    for (size_t i = 0; i < v->visible.count; ++i) {
        size_t index = v->visible.first + i;
        if (index >= app->picker_listing.count) break;
        const rubraview_fs_entry_t *entry = &app->picker_listing.entries[index];

        size_t row = index / v->tile_cols;
        size_t column = index % v->tile_cols;
        double x = (double)column * v->cell_w;
        double y = v->header_h + (double)row * v->cell - app->picker.scroll_offset;
        if (y + v->cell < v->header_h || y > v->win_h - v->action_h) continue;

        rubraview_pal_rect_t tile = { x + 6.0 * v->dpi, y + 6.0 * v->dpi, v->cell_w - 12.0 * v->dpi, v->cell - 12.0 * v->dpi };
        bool picked = app->picker_selected && index < app->picker_listing.count && app->picker_selected[index];
        bool chosen = app->picker_focus_set && index == app->picker.focus;   /* R364 */
        rubraview_texture_t *thumb = (app->picker_thumbs && index < app->picker_thumb_count)
                                         ? app->picker_thumbs[index].texture : NULL;
        rubraview_pal_rect_t caption = { tile.x, tile.y + tile.height * 0.62, tile.width, tile.height * 0.38 };
        rubraview_pal_rect_t name_at = { tile.x + 4.0 * v->dpi, caption.y, tile.width - 8.0 * v->dpi, caption.height };
        if (app->rename_active && app->rename_inplace && app->rename_is_picker && index == app->rename_picker_at) {   /* RV-293 E3: the name's place */
            double rh = fmax(caption.height * 0.6, 24.0 * v->dpi);
            double rx = fmax(4.0 * v->dpi, tile.x + 2.0);
            double rw = fmin(v->win_w - 4.0 * v->dpi, tile.x + tile.width - 2.0) - rx;
            double ry = fmax(v->header_h, fmin(caption.y + caption.height * 0.2, v->win_h - v->action_h - rh));
            app->rename_inplace_rect = (rubraview_pal_rect_t){ rx, ry, fmax(80.0 * v->dpi, rw), rh };
        }
        rubraview_pal_rect_t kind = { tile.x, tile.y + tile.height * 0.2, tile.width, tile.height * 0.3 };

        if (thumb) {
            /* D-34: the picture fills the tile, soft and a little dark; the
               name is light with a dark outline so it reads on any picture. */
            int32_t tw = 0, th = 0;
            rubraview_pal_texture_size(thumb, &tw, &th);
            if (tw > 0 && th > 0) {
                rubraview_mat3x2_t place = rubraview_mat3x2_multiply(
                    rubraview_mat3x2_scale(tile.width / (double)tw, tile.height / (double)th),
                    rubraview_mat3x2_translate(tile.x, tile.y));
                rubraview_pal_render_draw_texture(app->renderer, thumb, place, RUBRAVIEW_INTERP_LINEAR);
            }
            if (picked) rubraview_pal_render_fill_rect(app->renderer, tile, THEMED(SELECTION, 0x705B9BD5u), 0.0);
            rubraview_pal_render_stroke_rect(app->renderer, tile,
                                             chosen ? COLOR_TILE_CURRENT : picked ? THEMED(ACCENT, 0xFF2E7BD6u) : (index == app->picker.focus ? COLOR_TEXT : COLOR_BOX_BORDER),
                                             chosen ? 3.0 * v->dpi : picked ? 2.0 * v->dpi : (index == app->picker.focus ? 2.0 : 1.0), 0.0);
            draw_name_lines(app, entry->name, name_at, v->cell * 0.11, v->cell * 0.085, 2.0 * v->dpi, THEMED(WARNING, 0xFFFFF4D6u), RUBRAVIEW_TEXT_CENTER);   /* R393 */
            if (entry->is_directory) {
                draw_outlined_text(app->renderer, TU8("[ folder ]"), kind, v->cell * 0.10, 1.5 * v->dpi, THEMED(ACCENT, 0xFFB8D8FFu));
            }
        } else {
            rubraview_pal_render_fill_rect(app->renderer, tile, chosen ? COLOR_TILE_CURRENT : COLOR_TILE_FILL, 0.0);
            if (picked && !chosen) rubraview_pal_render_fill_rect(app->renderer, tile, PICKER_TICKED_TINT, 0.0);
            rubraview_pal_render_stroke_rect(app->renderer, tile,
                                             picked && !chosen ? THEMED(ACCENT, 0xFF2E7BD6u) : index == app->picker.focus ? COLOR_TEXT : COLOR_BOX_BORDER,
                                             picked && !chosen ? 2.0 * v->dpi : index == app->picker.focus ? 2.0 : 1.0, 0.0);
            draw_name_lines(app, entry->name, name_at, v->cell * 0.11, v->cell * 0.085, 0.0, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
            rubraview_pal_render_draw_text(app->renderer,
                                           entry->is_directory ? TU8("[ folder ]") : TU8("[ file ]"),
                                           kind, v->cell * 0.10, COLOR_BOX_BORDER, RUBRAVIEW_TEXT_CENTER);
        }
        char stars[32];   /* RV-333: at the tile's bottom left, over whatever the picture is */
        size_t star_n = entry->is_directory ? 0 : rating_text(stars, sizeof stars, rating_of(entry->path));
        if (star_n > 0) {
            double sh = 20.0 * v->dpi, sw = (double)(star_n / 3) * 14.0 * v->dpi + 10.0 * v->dpi;
            rubraview_pal_rect_t sr = { tile.x + 4.0 * v->dpi, tile.y + tile.height - sh - 4.0 * v->dpi, fmin(sw, tile.width - 8.0 * v->dpi), sh };
            rubraview_pal_render_fill_rect(app->renderer, sr, THEMED(SHADE, 0xC0000000u), 0.0);
            rubraview_pal_render_draw_text(app->renderer, rubraview_bytes_view(stars, star_n), sr, 13.0 * v->dpi, THEMED(WARNING, 0xFFFFD24Au), RUBRAVIEW_TEXT_CENTER);
        }
        if (y + 12.0 * v->dpi >= v->header_h) draw_picker_check(app, index, v->win_w, v->dpi);   /* 1.22.0 */
    }
}

/* The columns' names, on the line the rows scroll under; 1.23.0: in the tiles view too, and a check
   box at its left end for all of them (owner, 2026-10-19: "테이블의 헤드 역할을 하는 행"). */
static void picker_draw_heads(app_state_t *app, const picker_look_t *v) {
    double hy = v->header_h - PICKER_DETAIL_HEAD * v->dpi, hh = PICKER_DETAIL_HEAD * v->dpi, font = 13.0 * v->dpi;
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ 0.0, hy, v->win_w, hh }, COLOR_BAR_FILL, 0.0);
    /* A click on a column's name sorts by it; again, the other way round (owner, 2026-10-16). */
    int sorted = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort"))) - 1;
    bool desc = rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort_desc")) > 0.5;
    bool on_heads = app->pointer_y >= hy && app->pointer_y < hy + hh;
    int hover_edge = (app->col_drag == 0 && on_heads) ? picker_edge_at(app, &v->cols, app->pointer_x, v->dpi) : -1;
    for (int k = 0; k < RUBRAVIEW_PICKER_SORT_COUNT; ++k) {
        if (v->cols.w[k] <= 0.0) continue;
        char head[48];
        int n = rubraview_fmt_cut(head, sizeof(head), "{}{}", PROVEN_ARG(rubraview_picker_sort_name((rubraview_picker_sort_key_t)k)),
                         PROVEN_ARG(k == sorted ? (desc ? " \xE2\x96\xBC" : " \xE2\x96\xB2") : ""));
        bool right = k == RUBRAVIEW_PICKER_SORT_SIZE;
        double right_pad = right ? 14.0 * v->dpi : 4.0 * v->dpi;
        double from = k == 0 ? v->cols.name_x + 4.0 * v->dpi : (right ? v->cols.x[k] : v->cols.x[k] + 6.0 * v->dpi);
        rubraview_pal_rect_t at = { from, hy, fmax(0.0, v->cols.x[k] + v->cols.w[k] - from - right_pad), hh };
        bool dragging_this = app->col_drag == 2 && app->col_drag_moved && app->col_drag_k == k;
        if (dragging_this) {
            rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ v->cols.x[k], hy, v->cols.w[k], hh }, THEMED(HOVER, 0x45FFFFFFu), 0.0);
            rubraview_pal_render_stroke_rect(app->renderer, (rubraview_pal_rect_t){ v->cols.x[k], hy, v->cols.w[k], hh }, COLOR_TILE_CURRENT, 1.5 * v->dpi, 0.0);
        } else if (app->col_drag == 0 && hover_edge < 0 && on_heads &&
                   app->pointer_x >= v->cols.x[k] && app->pointer_x < v->cols.x[k] + v->cols.w[k]) {
            rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ v->cols.x[k], hy, v->cols.w[k], hh }, COLOR_TILE_FILL, 0.0);
        }
        if (n > 0) draw_cell_line(app, (proven_u8str_view_t){ (const proven_byte_t *)head, (size_t)n }, at, font,
                                  COLOR_TEXT, right ? RUBRAVIEW_TEXT_RIGHT : RUBRAVIEW_TEXT_LEFT, v->dpi);   /* D-286: the sorted one has its arrow */
    }
    for (int k = 0; k < RUBRAVIEW_PICKER_SORT_COUNT; ++k) {
        if (v->cols.w[k] <= 0.0 || rubraview_picker_cols_left_of(&v->cols, g_col_order, k) < 0) continue;
        bool active_div = (app->col_drag == 1 && app->col_drag_k == k) || hover_edge == k;
        rubraview_pal_rect_t div_r = active_div
            ? (rubraview_pal_rect_t){ v->cols.x[k] - 1.0 * v->dpi, hy, 2.0 * v->dpi, hh }
            : (rubraview_pal_rect_t){ v->cols.x[k], hy + 4.0 * v->dpi, 1.0 * v->dpi, hh - 8.0 * v->dpi };
        rubraview_pal_render_fill_rect(app->renderer, div_r, active_div ? COLOR_TILE_CURRENT : THEMED(HOVER, 0x45FFFFFFu), 0.0);
    }
    if (v->details) {   /* R393: the table's right end, dragged too */
        bool active_end = (app->col_drag == 1 && app->col_drag_k < 0) || hover_edge == RUBRAVIEW_PICKER_SORT_COUNT;
        rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ picker_table_end(&v->cols), active_end ? hy : hy + 4.0 * v->dpi, (active_end ? 2.0 : 1.0) * v->dpi, active_end ? hh : hh - 8.0 * v->dpi },
                                       active_end ? COLOR_TILE_CURRENT : THEMED(HOVER, 0x45FFFFFFu), 0.0);
    }
    if (app->col_drag == 2 && app->col_drag_moved) {
        double drop_x = 0.0;
        if (rubraview_picker_cols_drop_slot(&v->cols, g_col_order, app->col_drag_k, app->pointer_x, NULL, &drop_x)) {
            rubraview_pal_render_fill_rect(app->renderer,
                (rubraview_pal_rect_t){ drop_x - 1.5 * v->dpi, hy, 3.0 * v->dpi, hh }, COLOR_TILE_CURRENT, 0.0);
        }
    }
}

/* RV-317: Row 1: the nav arrows, the breadcrumbs that slide under ‹ ›, the Edit Path button. */
static void picker_draw_path(app_state_t *app, const picker_look_t *v) {
    {
        static const char *const NAV[PICKER_NAV_COUNT] = { "\xE2\x86\xBB", "\xE2\x97\x80", "\xE2\x96\xB2", "\xE2\x96\xB6" };
        bool can[PICKER_NAV_COUNT] = { !app->picker_in_book, app->picker_back_n > 0, rubraview_picker_parent(app->picker_dir).size > 0, app->picker_fwd_n > 0 };
        for (int k = 0; k < PICKER_NAV_COUNT; ++k) {
            rubraview_pal_rect_t b = picker_nav_rect(app, v->dpi, k);
            bool over = pal_rect_has(b, app->pointer_x, app->pointer_y) && can[k];
            rubraview_pal_render_fill_rect(app->renderer, b, over ? COLOR_TILE_CURRENT : COLOR_TILE_FILL, 2.0);
            rubraview_pal_render_stroke_rect(app->renderer, b, COLOR_BOX_BORDER, 1.0, 2.0);
            if (k == PICKER_NAV_REFRESH) draw_sign(app->renderer, 0xE72Cu, NAV[k], b, b.height * 0.46, can[k] ? COLOR_TEXT : THEMED(TEXT, 0x50F0F0F0u));
            else rubraview_pal_render_draw_text(app->renderer, cstr(NAV[k]), b, v->crumb_h * 0.34, can[k] ? COLOR_TEXT : THEMED(TEXT, 0x50F0F0F0u), RUBRAVIEW_TEXT_CENTER);
        }
    }
    {
        rubraview_pal_rect_t edit_r = picker_path_edit_rect(v->dpi, v->win_w, v->top);
        bool over = pal_rect_has(edit_r, app->pointer_x, app->pointer_y);
        rubraview_pal_render_fill_rect(app->renderer, edit_r, app->rename_is_path ? COLOR_TILE_CURRENT : over ? THEMED(HOVER, 0x40FFFFFFu) : COLOR_TILE_FILL, 3.0);
        rubraview_pal_render_stroke_rect(app->renderer, edit_r, COLOR_BOX_BORDER, 1.0, 3.0);
        draw_sign(app->renderer, 0xE70Fu, "\xE2\x9C\x8E", edit_r, edit_r.height * 0.46, COLOR_TEXT);   /* R364: a pen alone */
    }
    {
        rubraview_breadcrumbs_t crumbs = rubraview_picker_breadcrumbs(app->picker_dir);
        rubraview_hstrip_t cs = picker_crumbs_strip(app, &crumbs, v->dpi, v->win_w);
        draw_strip_arrows(app, &cs, v->crumb_h * 0.42);
        rubraview_pal_rect_t clip_c = { cs.view_x, cs.y - 2.0 * v->dpi, cs.view_w, cs.height + 4.0 * v->dpi };
        rubraview_pal_render_push_clip(app->renderer, clip_c);
        double cx = cs.view_x - cs.scroll;
        /* RV-387: inside an archive, its own chip and those after it in the mode's colour */
        size_t arc_from = picker_in_archive(app) ? rubraview_picker_archive_crumb(&crumbs, cstr(app->picker_arc_path)) : crumbs.count;
        for (size_t i = 0; i < crumbs.count; ++i) {
            double w = picker_chip_width(crumbs.items[i].label, v->dpi);
            rubraview_pal_rect_t chip = { cx, cs.y, w, cs.height };
            bool last = i + 1 == crumbs.count;
            bool over = pal_rect_has(clip_c, app->pointer_x, app->pointer_y) && pal_rect_has(chip, app->pointer_x, app->pointer_y);
            rubraview_pal_render_fill_rect(app->renderer, chip, over ? THEMED(HOVER, 0x40FFFFFFu) : last ? THEMED(SURFACE_RAISED, 0xFF282828u) : COLOR_TILE_FILL, 2.0);
            if (i >= arc_from) rubraview_pal_render_fill_rect(app->renderer, chip, (v->browse_ink & 0x00FFFFFFu) | 0x90000000u, 2.0);
            rubraview_pal_render_stroke_rect(app->renderer, chip, i >= arc_from ? v->browse_ink : COLOR_BOX_BORDER, 1.0, 2.0);
            rubraview_pal_render_draw_text(app->renderer, crumbs.items[i].label, chip, v->crumb_h * 0.34, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
            cx += w + 4.0 * v->dpi;
        }
        rubraview_pal_render_pop_clip(app->renderer);
    }
}

/* RV-317: Row 2: the compact tools under ‹ ›. */
static void picker_draw_tools(app_state_t *app, const picker_look_t *v) {
    double row2_y = v->top + v->crumb_h, tool_h = PICKER_TOOL_HEIGHT * v->dpi;
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ 0.0, row2_y, v->win_w, tool_h }, COLOR_BAR_FILL, 0.0);
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ 0.0, row2_y + tool_h - 1.0, v->win_w, 1.0 }, THEMED(HOVER, 0x30FFFFFFu), 0.0);
    rubraview_hstrip_t ts = picker_tools_strip(app, v->dpi, v->win_w);
    draw_strip_arrows(app, &ts, tool_h * 0.42);
    size_t rows = 0, on = 0;
    for (size_t i = 0; i < app->picker_listing.count; ++i) {
        if (picker_is_up(app, i)) continue;
        rows++;
        if (app->picker_selected && app->picker_selected[i]) on++;
    }
    rubraview_pal_rect_t clip_t = { ts.view_x, ts.y - 2.0 * v->dpi, ts.view_w, ts.height + 4.0 * v->dpi };
    rubraview_pal_render_push_clip(app->renderer, clip_t);
    int tcount = app->picker_in_book ? PICKER_TOOL_FILTER : PICKER_TOOL_COUNT;
    for (int k = 0; k < tcount; ++k) {
        rubraview_pal_rect_t t = picker_tool_rect(app, k, v->dpi);
        bool two = k == PICKER_TOOL_FAVS || k == PICKER_TOOL_FIRST;   /* R387: each half drawn as a button of its own */
        bool lit = (k == PICKER_TOOL_SELECT && (app->picker.mode == RUBRAVIEW_PICK_INDIVIDUAL || app->picker.mode == RUBRAVIEW_PICK_RANGE)) ||
                   (k == PICKER_TOOL_FILTER && app->picker_filter[0]);
        bool over = !two && pal_rect_has(clip_t, app->pointer_x, app->pointer_y) && pal_rect_has(t, app->pointer_x, app->pointer_y);
        for (int half = 0; two && half < 2; ++half) {
            rubraview_pal_rect_t h = picker_tool_half(app, k, half, v->dpi);
            bool can = k == PICKER_TOOL_FIRST || half == 1 || picker_can_favorite_current(app);
            bool starred = k == PICKER_TOOL_FAVS && half == 0 && can && rubraview_favorites_contains(&app->favorites, app->picker_dir);
            bool hl = k == PICKER_TOOL_FIRST ? (half == 0) == picker_folders_first(app) : half == 1 && app->favpop_open;
            bool ho = can && pal_rect_has(clip_t, app->pointer_x, app->pointer_y) && pal_rect_has(h, app->pointer_x, app->pointer_y);
            rubraview_pal_render_fill_rect(app->renderer, h, hl ? COLOR_TILE_CURRENT : ho ? THEMED(HOVER, 0x40FFFFFFu) : COLOR_TILE_FILL, 3.0);
            rubraview_pal_render_stroke_rect(app->renderer, h, COLOR_BOX_BORDER, 1.0, 3.0);
            if (k == PICKER_TOOL_FIRST)
                rubraview_pal_render_draw_text(app->renderer, half == 0 ? PROVEN_LIT("Dir") : PROVEN_LIT("File"),
                                               h, 13.0 * v->dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
            else if (half == 0)
                draw_sign(app->renderer, starred ? 0xE735u : 0xE734u, starred ? "\xE2\x98\x85" : "\xE2\x98\x86", h, h.height * 0.46,
                          !can ? THEMED(TEXT, 0x50F0F0F0u) : starred ? THEMED(WARNING, 0xFFFFC83Du) : COLOR_TEXT);
            else draw_sign(app->renderer, 0xE82Du, "\xE2\x89\xA1", h, h.height * 0.46, COLOR_TEXT);
        }
        if (two) continue;
        rubraview_pal_render_fill_rect(app->renderer, t, lit ? COLOR_TILE_CURRENT : over ? THEMED(HOVER, 0x40FFFFFFu) : COLOR_TILE_FILL, 3.0);
        rubraview_pal_render_stroke_rect(app->renderer, t, COLOR_BOX_BORDER, 1.0, 3.0);
        rubraview_pal_rect_t clr;
        if (k == PICKER_TOOL_FILTER && over && picker_filter_clear_rect(app, v->dpi, t, &clr) && pal_rect_has(clr, app->pointer_x, app->pointer_y)) {
            rubraview_pal_render_fill_rect(app->renderer, clr, THEMED(HOVER, 0x40FFFFFFu), 3.0);
        }
        char buf[160];
        proven_u8str_view_t label = picker_tool_label(app, k, buf, sizeof(buf));
        rubraview_pal_rect_t words = t;
        if (k == PICKER_TOOL_ALL) {
            double side = 18.0 * v->dpi;
            rubraview_pal_rect_t box = { t.x + (t.width - side) * 0.5, t.y + (t.height - side) * 0.5, side, side };   /* R387: no word beside it */
            bool all = rows > 0 && on == rows;
            rubraview_pal_render_fill_rect(app->renderer, box, on > 0 ? THEMED(ACCENT, 0xFF2E7BD6u) : THEMED(SURFACE_SUNKEN, 0xB0101010u), 3.0 * v->dpi);
            rubraview_pal_render_stroke_rect(app->renderer, box, on > 0 ? THEMED(TEXT, 0xFFFFFFFFu) : THEMED(TEXT, 0xC0FFFFFFu), 1.5 * v->dpi, 3.0 * v->dpi);
            if (on > 0) rubraview_pal_render_draw_text(app->renderer, all ? PROVEN_LIT("\xE2\x9C\x93") : PROVEN_LIT("\xE2\x80\x93"), box,
                                                       box.height * 0.8, THEMED(TEXT_ON_ACCENT, 0xFFFFFFFFu), RUBRAVIEW_TEXT_CENTER);
            continue;
        }
        if (k == PICKER_TOOL_FIT) {   /* R394: two uprights, and an arrow between them both ways */
            double cy = t.y + t.height * 0.5, l = t.x + t.width * 0.5 - 10.0 * v->dpi, rr = t.x + t.width * 0.5 + 10.0 * v->dpi, th = 1.6 * v->dpi;
            rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ l - th, cy - 8.0 * v->dpi, th, 16.0 * v->dpi }, COLOR_TEXT, 0.0);
            rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ rr, cy - 8.0 * v->dpi, th, 16.0 * v->dpi }, COLOR_TEXT, 0.0);
            rubraview_pal_render_draw_text(app->renderer, PROVEN_LIT("\xE2\x86\x94"), (rubraview_pal_rect_t){ l, t.y, rr - l, t.height }, 17.0 * v->dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
            continue;
        }
        rubraview_pal_render_draw_text(app->renderer, label, words, 13.5 * v->dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
    rubraview_pal_render_pop_clip(app->renderer);
}

/* RV-227, D-286: the basket's icon (how many are in the baskets at its corner) and the arrow that puts them here. */
static void picker_draw_baskets(app_state_t *app, const picker_look_t *v) {
    rubraview_pal_rect_t icons[2] = { picker_basket_rect(app, v->dpi, v->win_w, 1), picker_basket_rect(app, v->dpi, v->win_w, 2) };
    static const uint32_t ICON[2] = { RUBRAVIEW_ICON_BASKET, RUBRAVIEW_ICON_PUT_HERE };
    static const char *const LETTER[2] = { "B", "\xE2\x86\x93" };
    for (int k = 0; k < 2; ++k) {
        rubraview_pal_rect_t t = icons[k];
        bool over = pal_rect_has(t, app->pointer_x, app->pointer_y);
        rubraview_pal_render_fill_rect(app->renderer, t, over ? THEMED(HOVER, 0x40FFFFFFu) : COLOR_TILE_FILL, 3.0);
        rubraview_pal_render_stroke_rect(app->renderer, t, COLOR_BOX_BORDER, 1.0, 3.0);
        draw_sign(app->renderer, ICON[k], LETTER[k], t, t.height * 0.46, COLOR_TEXT);
    }
    size_t in_baskets = basket_total(app);
    if (in_baskets > 0) {
        char basket_buf[24];
        int bn = rubraview_fmt_cut(basket_buf, sizeof basket_buf, "{}", PROVEN_ARG(in_baskets));
        double side = icons[0].height * 0.46;
        rubraview_pal_rect_t badge = { icons[0].x + icons[0].width - side - 2.0 * v->dpi, icons[0].y + 2.0 * v->dpi, side, side * 0.8 };
        rubraview_pal_render_fill_rect(app->renderer, badge, COLOR_TILE_CURRENT, side * 0.4);
        rubraview_pal_render_draw_text(app->renderer, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)basket_buf, .size = bn > 0 ? (size_t)bn : 0 },
                                       badge, side * 0.62, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
}

/* Action bar: the buttons, then the selection metrics (§3.15.2 tier three). */
static void picker_draw_foot(app_state_t *app, const picker_look_t *v) {
    rubraview_pal_rect_t bar = { 0.0, v->win_h - v->action_h, v->win_w, v->action_h };
    rubraview_pal_render_fill_rect(app->renderer, bar, COLOR_BAR_FILL, 0.0);

    picker_button_t shown[PICKER_BOTTOM_COUNT];
    int32_t shown_n = picker_bottom_list(app, shown);   /* D-260 */
    rubraview_pal_rect_t btn_rects[PICKER_BOTTOM_COUNT];
    picker_bottom_layout(app, v->win_w, v->win_h, v->dpi, shown, shown_n, btn_rects);
    for (int32_t i = 0; i < shown_n; ++i) {
        picker_button_t b = shown[i];
        rubraview_pal_rect_t rect = btn_rects[i];
        bool over = pal_rect_has(rect, app->pointer_x, app->pointer_y);
        rubraview_pal_render_fill_rect(app->renderer, rect, b == PICKER_BTN_OPEN ? COLOR_TILE_CURRENT : over ? THEMED(HOVER, 0x40FFFFFFu) : COLOR_TILE_FILL, 3.0);
        rubraview_pal_render_stroke_rect(app->renderer, rect, COLOR_BOX_BORDER, 1.0, 3.0);
        const char *label = b == PICKER_BTN_PLAYLIST ? T("Add to the list") : b == PICKER_BTN_OPEN && app->picker_add_mode ? T("OK")
                          : b == PICKER_BTN_OPEN && choose_mode_on() ? choose_open_word()
                          : rubraview_tr(PICKER_BUTTON_LABEL[b]);
        rubraview_pal_render_draw_text(app->renderer, cstr(label), rect,
                                       13.5 * v->dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
    choose_draw_foot(app, v->win_w, v->win_h, v->dpi);   /* RV-314: the kind, the name */
    bar.y += PICKER_BUTTON_ROW * v->dpi;
    bar.height -= PICKER_BUTTON_ROW * v->dpi;

    char status[320];
    size_t selected = 0;
    uint64_t bytes = 0;
    rubraview_picker_selection_metrics(&app->picker, &selected, &bytes);
    /* RV-387: the mode first, in its words */
    int lead = rubraview_fmt(status, sizeof(status), "{}   |   ",
                             PROVEN_ARG(rubraview_tr(rubraview_browse_mode_words(rubraview_browse_mode_of(picker_in_archive(app), app->picker_in_book,
                                                                                                         choose_mode_on(), app->picker_add_mode)))));
    if (lead < 0 || (size_t)lead >= sizeof(status)) lead = 0;
    int written = rubraview_fmt_cut(status + lead, sizeof(status) - (size_t)lead,
                           T("{} items   |   selected {} ({} bytes)   |   Enter opens, Ctrl+L types a path, Ctrl+D stars, Esc closes"),
                           PROVEN_ARG((size_t)app->picker_listing.count), PROVEN_ARG((size_t)selected), PROVEN_ARG((unsigned long long)bytes));
    if (written > 0) written += lead;
    if (written >= (int)sizeof(status)) written = (int)sizeof(status) - 1;
    if (written > 0) {
        rubraview_pal_render_draw_text(app->renderer,
                                       (proven_u8str_view_t){ .ptr = (const proven_byte_t *)status, .size = (size_t)written },
                                       bar, 13.0 * v->dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);   /* a status line's size (owner, 2026-10-12: it was 32) */
    }
}

static void draw_picker(app_state_t *app, double win_w, double win_h) {
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    double crumb_h = PICKER_CRUMB_HEIGHT * dpi;
    double top = picker_top(app);
    picker_layout(app);
    bool details = picker_details(app);
    double header_h = picker_grid_top(app, dpi);
    double action_h = PICKER_ACTION_HEIGHT * dpi;

    rubraview_pal_rect_t backdrop = { 0.0, 0.0, win_w, win_h };
    rubraview_pal_render_fill_rect(app->renderer, backdrop, THEMED(SURFACE_SUNKEN, 0xFF101010u), 0.0);   /* RV-251: opaque, nothing behind shows */

    /* Virtualised grid: only the rows on screen are drawn. */
    rubraview_virtual_range_t visible = rubraview_picker_visible(&app->picker);
    double cell = app->picker.tile_extent;
    size_t tile_cols = (size_t)picker_tile_columns(app);
    double cell_w = win_w / (double)tile_cols;
    picker_columns_t cols = picker_detail_columns(app, win_w, dpi);
    picker_look_t v = { .win_w = win_w, .win_h = win_h, .dpi = dpi, .top = top, .crumb_h = crumb_h, .header_h = header_h, .action_h = action_h,
                        .details = details, .visible = visible, .cell = cell, .cell_w = cell_w, .tile_cols = tile_cols, .cols = cols };

    if (details) picker_draw_rows(app, &v);
    else picker_draw_tiles(app, &v);
    if (app->picker_listing.count == 0) {
        double body_h = win_h - action_h - header_h;
        if (body_h > 0.0) {
            proven_u8str_view_t msg = app->picker_filter[0] != '\0' ? TU8("No matching files")
                : rubraview_picker_is_recent(app->picker_dir) ? TU8("nothing opened lately")
                : TU8("This folder is empty");
            rubraview_pal_rect_t empty = { 16.0 * dpi, header_h, fmax(0.0, win_w - 32.0 * dpi), body_h };
            rubraview_pal_render_draw_text(app->renderer, msg, empty, 15.0 * dpi, THEMED(TEXT_DIM, 0xFF9AA2ACu), RUBRAVIEW_TEXT_CENTER);
        }
    }

    /* Breadcrumb: every segment is its own tappable tile. Drawn after the
       grid, on a bar of its own, so a row scrolled half under it does not
       show through (seen on the VM, 2026-09-25). */
    rubraview_pal_rect_t crumb_bar = { 0.0, 0.0, win_w, header_h };
    rubraview_pal_render_fill_rect(app->renderer, crumb_bar, THEMED(SURFACE_SUNKEN, 0xFF101010u), 0.0);
    picker_draw_heads(app, &v);
    if (top > 0.0) {
        /* What this screen is, and nothing to press. */
        rubraview_pal_rect_t band = { 0.0, 0.0, win_w, top };
        rubraview_pal_render_fill_rect(app->renderer, band, THEMED(SURFACE_SUNKEN, 0xFF181818u), 0.0);
        rubraview_pal_rect_t words = { 12.0 * dpi, 0.0, win_w - 24.0 * dpi, top };
        rubraview_pal_render_draw_text(app->renderer,
                                       app->picker_in_book ? TU8("Rubraview  ·  Pages of this book")
                                       : app->picker_add_mode ? TU8("Rubraview  ·  Add to the list: pick, then Add to the list")
                                                           : TU8("Rubraview  ·  Open a file or a folder"),
                                       words, top * 0.36, COLOR_BOX_BORDER, RUBRAVIEW_TEXT_LEFT);
    }
    /* RV-317: Row 1 (Path bar: nav arrows, clipped scrollable breadcrumbs with ‹ › overflow arrows, always-visible Edit icon) */
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ 0.0, top, win_w, crumb_h }, COLOR_BAR_FILL, 0.0);
    /* RV-387 (R420, owner 2026-12-12: "경로선택 모드와 압축파일 내부 모드에서는 ... 경로창 배경색을 바꾸는 식으로 확실히 사용자가
       현재상태를 알게"): the mode's colour laid thin over the path bar, and whole in a line under it */
    rubraview_browse_mode_t browse = rubraview_browse_mode_of(picker_in_archive(app), app->picker_in_book, choose_mode_on(), app->picker_add_mode);
    uint32_t browse_ink = v.browse_ink = rubraview_browse_mode_colour(browse);
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ 0.0, top, win_w, crumb_h }, (browse_ink & 0x00FFFFFFu) | 0x40000000u, 0.0);
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ 0.0, top + crumb_h - 3.0 * dpi, win_w, 3.0 * dpi }, browse_ink, 0.0);
    picker_draw_path(app, &v);
    draw_notice_info_button(app, win_w, win_h, dpi);   /* Row 1 right end: notices `i` */
    /* RV-317: Row 2 (6 compact tools with ‹ › overflow arrows + Basket icons) */
    picker_draw_tools(app, &v);
    /* RV-227, D-286: the basket's icon (how many are in the baskets at its corner) and the arrow that puts them here */
    if (picker_basket_shown(app)) picker_draw_baskets(app, &v);
    double hbar = picker_hbar_height(app, dpi);   /* R393 */
    if (hbar > 0.0) rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ 0.0, win_h - action_h - hbar, win_w, hbar }, THEMED(SURFACE_SUNKEN, 0xFF181818u), 0.0);
    draw_scrollbar(app, app->renderer, RVSB_PICKER_H, app->pointer_x, app->pointer_y);
    draw_scrollbar(app, app->renderer, RVSB_PICKER, app->pointer_x, app->pointer_y);   /* RV-170: where the tiles are; it moves them */

    picker_draw_foot(app, &v);
    /* The picker covers the chrome: draw titlebar before floating edit bars/cards so moved inputs stay above it. */
    draw_titlebar(app, win_w);
    draw_rename_box(app, CARD_HOST_MAIN, win_w, win_h, dpi);
    draw_progress_card(app, win_w, win_h, dpi);   /* RV-268: over the open-file screen too */
}

static rubraview_pal_rect_t pal_r(rubraview_rect_t r) {
    return (rubraview_pal_rect_t){ r.x, r.y, r.width, r.height };
}

/* RV-317: full-window two-column Favourites (left) + Places (right) popup. */
static void draw_favpop(app_state_t *app, double win_w, double win_h) {
    if (!app->picker_open || !app->favpop_open) return;
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    double pop_top = picker_top(app) + (PICKER_HEADER_HEIGHT + PICKER_TOOL_HEIGHT) * dpi;
    rubraview_favpop_layout_t lo = rubraview_favpop_place(pop_top, win_w, win_h, dpi);
    if (lo.popup.height <= 0.0) return;

    rubraview_pal_render_fill_rect(app->renderer, pal_r(lo.popup), THEMED(SURFACE_SUNKEN, 0xF6141414u), 0.0);
    rubraview_pal_render_fill_rect(app->renderer, pal_r(lo.header), THEMED(SURFACE, 0xFF1D1D1Du), 0.0);
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ 0.0, lo.header.y + lo.header.height - 1.0, win_w, 1.0 }, THEMED(HOVER, 0x40FFFFFFu), 0.0);

    rubraview_pal_rect_t title_r = { 14.0 * dpi, lo.header.y, fmax(0.0, lo.manage_btn.x - 22.0 * dpi), lo.header.height };
    rubraview_pal_render_draw_text(app->renderer, TU8("Favourites & Places"), title_r, 15.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);

    bool over_mgr = rubraview_rect_contains(lo.manage_btn, app->pointer_x, app->pointer_y);
    rubraview_pal_render_fill_rect(app->renderer, pal_r(lo.manage_btn), over_mgr ? THEMED(HOVER, 0x40FFFFFFu) : COLOR_TILE_FILL, 3.0);
    rubraview_pal_render_stroke_rect(app->renderer, pal_r(lo.manage_btn), COLOR_BOX_BORDER, 1.0, 3.0);
    rubraview_pal_render_draw_text(app->renderer, TU8("Manage..."), pal_r(lo.manage_btn), 13.5 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);

    bool over_cls = rubraview_rect_contains(lo.close_btn, app->pointer_x, app->pointer_y);
    rubraview_pal_render_fill_rect(app->renderer, pal_r(lo.close_btn), over_cls ? THEMED(HOVER, 0x40FFFFFFu) : COLOR_TILE_FILL, 3.0);
    rubraview_pal_render_stroke_rect(app->renderer, pal_r(lo.close_btn), COLOR_BOX_BORDER, 1.0, 3.0);
    rubraview_pal_render_draw_text(app->renderer, PROVEN_LIT("\xE2\x9C\x95"), pal_r(lo.close_btn), 15.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);

    rubraview_pal_render_fill_rect(app->renderer, pal_r(lo.divider), THEMED(HOVER, 0x40FFFFFFu), 0.0);

    rubraview_pal_render_draw_text(app->renderer, TU8("Favourites"), pal_r(lo.left_heading), 13.0 * dpi, THEMED(TEXT_DIM, 0xFFB8B8B8u), RUBRAVIEW_TEXT_LEFT);
    rubraview_pal_render_draw_text(app->renderer, TU8("Places"), pal_r(lo.right_heading), 13.0 * dpi, THEMED(TEXT_DIM, 0xFFB8B8B8u), RUBRAVIEW_TEXT_LEFT);

    bool can_star = picker_can_favorite_current(app);
    bool starred = can_star && rubraview_favorites_contains(&app->favorites, app->picker_dir);
    bool over_star = can_star && rubraview_rect_contains(lo.star_btn, app->pointer_x, app->pointer_y);
    rubraview_pal_render_fill_rect(app->renderer, pal_r(lo.star_btn),
                                   !can_star ? THEMED(SURFACE, 0xFF1A1A1Au) : starred ? COLOR_TILE_CURRENT : over_star ? THEMED(HOVER, 0x40FFFFFFu) : COLOR_TILE_FILL, 3.0);
    rubraview_pal_render_stroke_rect(app->renderer, pal_r(lo.star_btn), COLOR_BOX_BORDER, 1.0, 3.0);
    {
        char sbuf[160];
        int sn = can_star ? rubraview_fmt_cut(sbuf, sizeof(sbuf), "{}  {}", PROVEN_ARG(starred ? "\xE2\x98\x85" : "\xE2\x98\x86"),
                                          PROVEN_ARG(starred ? T("Remove current folder") : T("Add current folder")))
                          : rubraview_fmt_cut(sbuf, sizeof(sbuf), "{}", PROVEN_ARG(T("Open a folder to star it")));
        char sfit[160];
        rubraview_pal_rect_t tr = { lo.star_btn.x + 12.0 * dpi, lo.star_btn.y, fmax(0.0, lo.star_btn.width - 24.0 * dpi), lo.star_btn.height };
        proven_u8str_view_t drawn = fit_text_measured(app->renderer, sfit, sizeof(sfit), (proven_u8str_view_t){ (const proven_byte_t *)sbuf, sn > 0 ? (size_t)sn : 0 },
                                                      tr.width, 14.0 * dpi);
        rubraview_pal_render_draw_text(app->renderer, drawn, tr, 14.0 * dpi, can_star ? COLOR_TEXT : THEMED(TEXT_DIM, 0x80B8B8B8u), RUBRAVIEW_TEXT_LEFT);
    }

    {   /* R359: the picked files added */
        size_t files = favpop_picked_files(app, NULL, 0);
        bool over_file = files && rubraview_rect_contains(lo.file_btn, app->pointer_x, app->pointer_y);
        rubraview_pal_render_fill_rect(app->renderer, pal_r(lo.file_btn), !files ? THEMED(SURFACE, 0xFF1A1A1Au) : over_file ? THEMED(HOVER, 0x40FFFFFFu) : COLOR_TILE_FILL, 3.0);
        rubraview_pal_render_stroke_rect(app->renderer, pal_r(lo.file_btn), COLOR_BOX_BORDER, 1.0, 3.0);
        char fbuf[160], ffit[160];
        int fn = files ? rubraview_fmt_cut(fbuf, sizeof(fbuf), "\xE2\x98\x86  {} ({})", PROVEN_ARG(T("Add picked files")), PROVEN_ARG(files))
                       : rubraview_fmt_cut(fbuf, sizeof(fbuf), "{}", PROVEN_ARG(T("Pick files to star them")));
        rubraview_pal_rect_t tr = { lo.file_btn.x + 12.0 * dpi, lo.file_btn.y, fmax(0.0, lo.file_btn.width - 24.0 * dpi), lo.file_btn.height };
        proven_u8str_view_t drawn = fit_text_measured(app->renderer, ffit, sizeof(ffit), (proven_u8str_view_t){ (const proven_byte_t *)fbuf, fn > 0 ? (size_t)fn : 0 },
                                                      tr.width, 14.0 * dpi);
        rubraview_pal_render_draw_text(app->renderer, drawn, tr, 14.0 * dpi, files ? COLOR_TEXT : THEMED(TEXT_DIM, 0x80B8B8B8u), RUBRAVIEW_TEXT_LEFT);
    }

    size_t fav_count = app->favorites.count < RUBRAVIEW_FAVORITES_MAX ? app->favorites.count : RUBRAVIEW_FAVORITES_MAX;
    rubraview_rect_t chip_area = favpop_chip_area(lo, dpi);
    rubraview_favchip_rect_t chips[RUBRAVIEW_FAVORITES_MAX];
    size_t vis_rows = 1;
    size_t total_rows = favpop_chips_measure(app, chip_area, dpi, chips, &vis_rows);
    size_t max_fav = total_rows > vis_rows && vis_rows > 0 ? total_rows - vis_rows : 0;
    size_t fav_first = app->favpop_fav_first > max_fav ? max_fav : app->favpop_fav_first;
    double step = lo.row_h + lo.row_gap;
    double chip_step = rubraview_favpop_chip_row_step(dpi);
    double scroll_dy = (double)fav_first * chip_step;
    bool dragging_fav = app->favpop_drag_moved && app->favpop_drag_pane == 1 && app->favpop_drag_idx < fav_count;
    size_t footer_idx = app->favpop_focus < fav_count ? app->favpop_focus : SIZE_MAX;
    rubraview_pal_render_push_clip(app->renderer, pal_r(chip_area));
    for (size_t idx = 0; idx < fav_count; ++idx) {
        if ((size_t)chips[idx].row < fav_first || (size_t)chips[idx].row >= fav_first + vis_rows) continue;
        rubraview_pal_rect_t rr = { chips[idx].chip.x, chips[idx].chip.y - scroll_dy, chips[idx].chip.width, chips[idx].chip.height };
        rubraview_pal_rect_t open_r = { chips[idx].open_btn.x, chips[idx].open_btn.y - scroll_dy, chips[idx].open_btn.width, chips[idx].open_btn.height };
        rubraview_pal_rect_t edit_r = { chips[idx].edit_btn.x, chips[idx].edit_btn.y - scroll_dy, chips[idx].edit_btn.width, chips[idx].edit_btn.height };
        rubraview_pal_rect_t del_r = { chips[idx].del_btn.x, chips[idx].del_btn.y - scroll_dy, chips[idx].del_btn.width, chips[idx].del_btn.height };
        bool here = rubraview_path_same(app->favorites.paths[idx], app->picker_dir);
        bool focused = (idx == app->favpop_focus);
        bool over_chip = pal_rect_has(rr, app->pointer_x, app->pointer_y);
        if (over_chip) footer_idx = idx;
        bool over_edit = pal_rect_has(edit_r, app->pointer_x, app->pointer_y);
        bool over_del = pal_rect_has(del_r, app->pointer_x, app->pointer_y);
        bool is_drag_src = dragging_fav && idx == app->favpop_drag_idx;
        uint32_t bg = here ? COLOR_TILE_CURRENT : (over_chip && !over_edit && !over_del) ? THEMED(HOVER, 0x38FFFFFFu) : COLOR_TILE_FILL;
        if (is_drag_src) bg = (bg & 0x00FFFFFFu) | 0x60000000u;
        rubraview_pal_render_fill_rect(app->renderer, rr, bg, 4.0 * dpi);
        rubraview_pal_render_stroke_rect(app->renderer, rr,
                                         (is_drag_src || focused) ? THEMED(ACCENT, 0xFF2E7BD6u) : COLOR_BOX_BORDER,
                                         focused ? 1.5 * dpi : 1.0, 4.0 * dpi);
        /* No star prefix: title text only, fitted cleanly inside open_r. */
        proven_u8str_view_t title = rubraview_favorites_title(&app->favorites, idx);
        char fit[260];
        rubraview_pal_rect_t tr = { open_r.x + 10.0 * dpi, open_r.y, fmax(0.0, open_r.width - 12.0 * dpi), open_r.height };
        proven_u8str_view_t drawn = fit_text_measured(app->renderer, fit, sizeof(fit), title, tr.width, 13.5 * dpi);
        rubraview_pal_render_draw_text(app->renderer, drawn, tr, 13.5 * dpi,
                                       is_drag_src ? THEMED(TEXT_DIM, 0x80B8B8B8u) : COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
        if (over_edit) rubraview_pal_render_fill_rect(app->renderer, edit_r, THEMED(HOVER, 0x48FFFFFFu), 3.0 * dpi);
        draw_sign(app->renderer, 0xE70Fu, "\xE2\x9C\x8E", edit_r, 12.5 * dpi, COLOR_TEXT);
        if (over_del) rubraview_pal_render_fill_rect(app->renderer, del_r, COLOR_CLOSE_HOVER, 3.0 * dpi);
        draw_sign(app->renderer, RUBRAVIEW_ICON_CLOSE, "\xC3\x97", del_r, 12.5 * dpi, COLOR_TEXT);
    }
    if (dragging_fav && app->favpop_drop_idx < fav_count) {
        size_t di = app->favpop_drop_idx;
        double bar_x = di > app->favpop_drag_idx ? chips[di].chip.x + chips[di].chip.width + 2.0 * dpi : chips[di].chip.x - 4.0 * dpi;
        double bar_y = chips[di].chip.y - scroll_dy;
        rubraview_pal_render_fill_rect(app->renderer,
                                       (rubraview_pal_rect_t){ bar_x, bar_y, 3.0 * dpi, chips[di].chip.height },
                                       THEMED(ACCENT, 0xFF2E7BD6u), 1.5 * dpi);
    }
    rubraview_pal_render_pop_clip(app->renderer);
    if (lo.left_list.height > chip_area.height + 2.0 * dpi && footer_idx < fav_count) {
        proven_u8str_view_t fp = rubraview_path_normalize_win(app->arena, app->favorites.paths[footer_idx]);
        rubraview_pal_rect_t fr = { lo.left_list.x + 4.0 * dpi, chip_area.y + chip_area.height + 2.0 * dpi,
                                    fmax(0.0, lo.left_list.width - 8.0 * dpi), lo.left_list.height - chip_area.height - 2.0 * dpi };
        char ffit[520];
        proven_u8str_view_t fshown = fit_text_measured(app->renderer, ffit, sizeof(ffit), fp, fr.width, 11.5 * dpi);
        rubraview_pal_render_draw_text(app->renderer, fshown, fr, 11.5 * dpi, THEMED(TEXT_DIM, 0xFFB0B8C2u), RUBRAVIEW_TEXT_LEFT);
    }
    if (fav_count == 0 && chip_area.width > 0.0 && chip_area.height > 0.0) {
        rubraview_pal_rect_t empty = { chip_area.x, chip_area.y, chip_area.width, chip_area.height };
        rubraview_pal_render_draw_text(app->renderer, TU8("The list is empty"), empty, 14.0 * dpi, THEMED(TEXT_DIM, 0xFF9AA2ACu), RUBRAVIEW_TEXT_CENTER);
    }

    size_t place_count = favpop_place_count(app);
    size_t max_place = place_count > lo.right_vis_rows && lo.right_vis_rows > 0 ? place_count - lo.right_vis_rows : 0;
    size_t place_first = app->favpop_place_first > max_place ? max_place : app->favpop_place_first;
    for (size_t k = 0; k < lo.right_vis_rows && place_first + k < place_count; ++k) {
        size_t idx = place_first + k;
        picker_bar_item_t item;
        if (!favpop_place_item(app, idx, &item)) continue;
        rubraview_pal_rect_t rr = { lo.right_list.x, lo.right_list.y + (double)k * step, lo.right_list.width, lo.row_h };
        bool here = rubraview_path_same(item.path, app->picker_dir);
        bool over = pal_rect_has(rr, app->pointer_x, app->pointer_y);
        rubraview_pal_render_fill_rect(app->renderer, rr, here ? COLOR_TILE_CURRENT : over ? THEMED(HOVER, 0x38FFFFFFu) : COLOR_TILE_FILL, 3.0);
        rubraview_pal_render_stroke_rect(app->renderer, rr, COLOR_BOX_BORDER, 1.0, 3.0);
        char fit[260];
        rubraview_pal_rect_t tr = { rr.x + 12.0 * dpi, rr.y, fmax(0.0, rr.width - 24.0 * dpi), rr.height };
        proven_u8str_view_t drawn = fit_text_measured(app->renderer, fit, sizeof(fit), item.label, tr.width, 14.0 * dpi);
        rubraview_pal_render_draw_text(app->renderer, drawn, tr, 14.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    }

    draw_scrollbar(app, app->renderer, RVSB_FAVPOP_LEFT, app->pointer_x, app->pointer_y);
    draw_scrollbar(app, app->renderer, RVSB_FAVPOP_RIGHT, app->pointer_x, app->pointer_y);
}

/* Text with a dark outline around it, for subtitles and their preview.
   The text PAL draws flat text, so the outline is the same string drawn
   behind it, displaced. Four corners were enough at two pixels; at eight
   they came apart into four ghost copies (VM, 2026-09-13), so it is
   eight directions, and a second ring at half the distance once the
   outline is wide enough to show a gap. */
void draw_outlined_text(rubraview_renderer_t *renderer, proven_u8str_view_t text, rubraview_pal_rect_t rect,
                               double size, double outline, uint32_t argb) {
    draw_outlined_text_aligned(renderer, text, rect, size, outline, argb, RUBRAVIEW_TEXT_CENTER);
}

void draw_outlined_text_aligned(rubraview_renderer_t *renderer, proven_u8str_view_t text, rubraview_pal_rect_t rect,
                                       double size, double outline, uint32_t argb, rubraview_text_align_t align) {
    static const double DX[8] = { -1.0, 0.0, 1.0, -1.0, 1.0, -1.0, 0.0, 1.0 };
    static const double DY[8] = { -1.0, -1.0, -1.0, 0.0, 0.0, 1.0, 1.0, 1.0 };
    int rings = outline > 3.0 ? 2 : 1;
    for (int ring = 0; outline > 0.0 && ring < rings; ++ring) {
        double off = ring == 0 ? outline : outline * 0.5;
        for (size_t i = 0; i < 8; ++i) {
            rubraview_pal_rect_t shadow = { rect.x + DX[i] * off, rect.y + DY[i] * off, rect.width, rect.height };
            rubraview_pal_render_draw_text(renderer, text, shadow, size, THEMED(SHADE, 0xFF000000u), align);
        }
    }
    rubraview_pal_render_draw_text(renderer, text, rect, size, argb, align);
}

/* §3.16.1 / R135: the line of dialogue for where the film is now, laid
   over the picture with a dark outline so it reads on any background. */
/* A DVD subtitle: the picture for this moment, drawn over the film in
   the place the disc put it (owner, 2026-09-23). */
static void draw_vobsub(app_state_t *app) {
    if (!app->media || app->vobsub.count == 0 || !app->vobsub_pixels || !app->video_transform_ok) return;
    if (app->vobsub.frame_width <= 0 || app->vobsub.frame_height <= 0) return;

    double when = app->media_position - app->subtitle.offset_seconds;   /* Z / X move these too */
    int32_t index = rubraview_vobsub_at(&app->vobsub, when);
    if (index < 0) return;

    if (index != app->vobsub_texture_cue) {
        /* A new one: decode it, and make a texture of its own size. */
        if (!rubraview_vobsub_decode(&app->vobsub, (size_t)index, rubraview_mem_view((const uint8_t*)app->vobsub_sub.ptr, app->vobsub_sub.size), app->vobsub_pixels, &app->vobsub_cue)) {
            app->vobsub_texture_cue = index;   /* a torn one: do not try it again every frame */
            if (app->vobsub_texture) { rubraview_pal_texture_destroy(app->vobsub_texture); app->vobsub_texture = NULL; }
            return;
        }
        app->vobsub_texture_cue = index;
        if (!app->vobsub_texture || app->vobsub_texture_w != app->vobsub_cue.width ||
            app->vobsub_texture_h != app->vobsub_cue.height) {
            if (app->vobsub_texture) rubraview_pal_texture_destroy(app->vobsub_texture);
            app->vobsub_texture = rubraview_pal_texture_create_bgra(app->renderer, app->vobsub_cue.width,
                                                                    app->vobsub_cue.height);
            app->vobsub_texture_w = app->vobsub_cue.width;
            app->vobsub_texture_h = app->vobsub_cue.height;
        }
        if (!app->vobsub_texture) return;
        size_t pixels = picture_bytes((size_t)app->vobsub_cue.width, (size_t)app->vobsub_cue.height, 1u, 0);
        proven_result_mem_mut_t mem = rubraview_arena_alloc_array(app->arena, pixels, sizeof(uint32_t));
        if (!proven_is_ok(mem.err)) return;
        uint32_t *bgra = (uint32_t*)mem.value.ptr;
        rubraview_vobsub_pixels(&app->vobsub_cue, bgra);
        rubraview_pal_texture_upload_bgra(app->vobsub_texture, (const uint8_t*)bgra, app->vobsub_cue.width * 4);
    }
    if (!app->vobsub_texture || app->vobsub_cue.width <= 0) return;
    /* The picture's own frame — 720x480 and such — onto the film's. */
    if (app->media_position >= app->vobsub_cue.end_seconds + app->subtitle.offset_seconds) return;
    double sx = (double)app->video_page_w / (double)app->vobsub.frame_width;
    double sy = (double)app->video_page_h / (double)app->vobsub.frame_height;
    rubraview_mat3x2_t place = rubraview_mat3x2_multiply(
        rubraview_mat3x2_scale(sx, sy),
        rubraview_mat3x2_translate((double)app->vobsub_cue.x * sx, (double)app->vobsub_cue.y * sy));
    rubraview_pal_render_draw_texture(app->renderer, app->vobsub_texture,
                                      rubraview_mat3x2_multiply(place, app->video_transform),
                                      RUBRAVIEW_INTERP_LINEAR);
}

/* A Blu-ray subtitle: the same idea as the DVD's above — decode the one
   this moment wants, keep its texture while it is up, and put it where
   the disc put it on its own frame (owner, 2026-09-24). */
static void draw_pgs(app_state_t *app) {
    if (!app->media || app->pgs.count == 0 || !app->pgs_pixels || !app->video_transform_ok) return;
    if (app->pgs.frame_width <= 0 || app->pgs.frame_height <= 0) return;

    double when = app->media_position - app->subtitle.offset_seconds;   /* Z / X move these too */
    int32_t index = rubraview_pgs_at(&app->pgs, when);
    if (index < 0) return;

    if (index != app->pgs_texture_cue) {
        if (!rubraview_pgs_decode(&app->pgs, (size_t)index, rubraview_mem_view((const uint8_t*)app->pgs_bytes.ptr, app->pgs_bytes.size), app->pgs_pixels, &app->pgs_cue)) {
            app->pgs_texture_cue = index;      /* a torn one: do not try it again every frame */
            if (app->pgs_texture) { rubraview_pal_texture_destroy(app->pgs_texture); app->pgs_texture = NULL; }
            return;
        }
        app->pgs_texture_cue = index;
        if (!app->pgs_texture || app->pgs_texture_w != app->pgs_cue.width ||
            app->pgs_texture_h != app->pgs_cue.height) {
            if (app->pgs_texture) rubraview_pal_texture_destroy(app->pgs_texture);
            app->pgs_texture = rubraview_pal_texture_create_bgra(app->renderer, app->pgs_cue.width,
                                                                 app->pgs_cue.height);
            app->pgs_texture_w = app->pgs_cue.width;
            app->pgs_texture_h = app->pgs_cue.height;
        }
        if (!app->pgs_texture) return;
        size_t pixels = picture_bytes((size_t)app->pgs_cue.width, (size_t)app->pgs_cue.height, 1u, 0);
        proven_result_mem_mut_t mem = rubraview_arena_alloc_array(app->arena, pixels, sizeof(uint32_t));
        if (!proven_is_ok(mem.err)) return;
        uint32_t *bgra = (uint32_t*)mem.value.ptr;
        rubraview_pgs_pixels(&app->pgs_cue, bgra);
        rubraview_pal_texture_upload_bgra(app->pgs_texture, (const uint8_t*)bgra, app->pgs_cue.width * 4);
    }
    if (!app->pgs_texture || app->pgs_cue.width <= 0) return;
    if (app->media_position >= app->pgs_cue.end_seconds + app->subtitle.offset_seconds) return;
    double sx = (double)app->video_page_w / (double)app->pgs.frame_width;
    double sy = (double)app->video_page_h / (double)app->pgs.frame_height;
    rubraview_mat3x2_t place = rubraview_mat3x2_multiply(
        rubraview_mat3x2_scale(sx, sy),
        rubraview_mat3x2_translate((double)app->pgs_cue.x * sx, (double)app->pgs_cue.y * sy));
    rubraview_pal_render_draw_texture(app->renderer, app->pgs_texture,
                                      rubraview_mat3x2_multiply(place, app->video_transform),
                                      RUBRAVIEW_INTERP_LINEAR);
}


/* The subtitle size in pixels: §3.22.2.5's points, with the window's own
   height still having a say, so a subtitle is not a speck on a large
   screen nor a banner on a small one. */
static double subtitle_window_scale(double win_h) {
    double scale = win_h / 720.0;
    return scale < 0.6 ? 0.6 : (scale > 2.5 ? 2.5 : scale);
}

static double subtitle_font_px(app_state_t *app, double win_h) {
    double wanted = rubraview_settings_get(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("subtitle_size"));
    if (wanted <= 0.0) wanted = 24.0;
    return wanted * rubraview_pal_window_dpi_scale(app->window) * subtitle_window_scale(win_h);
}

/* The text subtitle on screen now, or NULL. */
static const rubraview_subtitle_cue_t *subtitle_cue_now(app_state_t *app) {
    if (!app->media || app->subtitle.count == 0 || !app->media_info.has_video) return NULL;   /* RV-369: a song's words are its lyrics' */
    const rubraview_subtitle_cue_t *cue = rubraview_subtitle_at(&app->subtitle, app->media_position);
    return (cue && cue->text.size > 0) ? cue : NULL;
}

/* D-92: where the box is and what it does with a long subtitle, from
   Settings > Video. A box dragged into place before 0.0.47 (layout.ini's
   left edge, bottom edge and width) becomes these settings once. */
rubraview_subbox_place_t subbox_place(app_state_t *app) {
    rubraview_settings_t *st = &app->settings;
    if (app->subbox.placed) {
        app->subbox.placed = false;
        rubraview_settings_set(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_align"), (double)RUBRAVIEW_SUBBOX_ALIGN_MIDDLE);
        rubraview_settings_set(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_valign"), (double)RUBRAVIEW_SUBBOX_ALIGN_END);
        rubraview_settings_set(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_x"), floor((app->subbox.left + app->subbox.width * 0.5) * 100.0 + 0.5));
        rubraview_settings_set(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_y"), floor(app->subbox.bottom * 100.0 + 0.5));
        rubraview_settings_set(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_width"), floor(app->subbox.width * 100.0 + 0.5));
        settings_took_effect(app);
    }
    return (rubraview_subbox_place_t){
        .x = rubraview_settings_get(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_x")) / 100.0,
        .y = rubraview_settings_get(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_y")) / 100.0,
        .width = rubraview_settings_get(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_width")) / 100.0,
        .height = rubraview_settings_get(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_height")) / 100.0,
        .align = (int)lround(rubraview_settings_get(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_align"))),
        .valign = (int)lround(rubraview_settings_get(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_valign"))),
        .fit = rubraview_settings_get(st, PROVEN_LIT("video"), PROVEN_LIT("subtitle_fit")) > 0.5 ? RUBRAVIEW_SUBBOX_FIT_SHRINK
                                                                                 : RUBRAVIEW_SUBBOX_FIT_GROW,
    };
}

struct subbox_measure { rubraview_renderer_t *renderer; proven_u8str_view_t text; };

static bool subbox_measure_text(void *context, double font, double wrap_width, double *out_width, double *out_height) {
    struct subbox_measure *m = (struct subbox_measure*)context;
    return rubraview_pal_render_measure_text_wrapped(m->renderer, m->text, font, wrap_width, out_width, out_height);
}

/* RV-107: Settings > Video > Subtitle font. Set while a subtitle is
   measured and drawn, and taken back: the rest of the program keeps its face. */
static void subtitle_face(app_state_t *app, bool on) {
    rubraview_font_spec_t face = rubraview_font_spec_parse(on ? rubraview_settings_get_text(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("subtitle_font")) : PROVEN_LIT(""));
    rubraview_pal_render_set_text_font(app->renderer, face.family, face.weight, face.italic);   /* RV-136: its weight and italic too */
}

/* The box and the text in it, for the subtitle showing now (or the box
   alone). The whole window is its room, the margins above and under a
   film too (D-93, owner 2026-10-11: "자막이 영상 바깥으로 나갈 수 있게") —
   only the filmstrip, when it is up, is kept clear. Measuring text is not
   free and the answer only changes with the subtitle, the window or a
   setting: the last one is kept. */
static rubraview_subbox_layout_t subbox_layout(app_state_t *app, double win_w, double win_h) {
    static struct {
        bool valid;
        const rubraview_subtitle_cue_t *cue;
        const char *text;
        size_t text_len;
        uint32_t generation;   /* RFC-0006: the subtitle's memory emptied since is another text at the same place */
        double win_w, win_h, font, limit;
        unsigned style;
        rubraview_subbox_place_t place;
        rubraview_subbox_layout_t layout;
    } kept;
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    double font = subtitle_font_px(app, win_h);
    double limit = win_h - (app->filmstrip.visible ? FILMSTRIP_THUMB : 0.0);
    rubraview_subbox_place_t place = subbox_place(app);
    const rubraview_subtitle_cue_t *cue = subtitle_cue_now(app);
    if (kept.valid && kept.cue == cue && kept.generation == g_subs_generation && kept.text == (cue ? (const char *)cue->text.ptr : NULL) &&
        kept.text_len == (cue ? cue->text.size : 0) && kept.win_w == win_w &&
        kept.win_h == win_h && kept.font == font && kept.limit == limit && kept.style == g_subtitle_style &&
        kept.place.x == place.x && kept.place.y == place.y && kept.place.width == place.width &&
        kept.place.height == place.height && kept.place.align == place.align &&
        kept.place.valign == place.valign && kept.place.fit == place.fit) {
        return kept.layout;
    }
    struct subbox_measure measure = { .renderer = app->renderer, .text = cue ? cue->text : PROVEN_LIT("") };
    subtitle_face(app, true);
    /* No smaller than a size that can still be read: ten points' worth here. */
    double min_font = 10.0 * dpi * subtitle_window_scale(win_h);
    kept.layout = rubraview_subbox_layout(&place, win_w, win_h, limit, font, min_font,
                                          cue ? subbox_measure_text : NULL, &measure);
    subtitle_face(app, false);
    kept.valid = true;
    kept.cue = cue;
    kept.text = cue ? (const char *)cue->text.ptr : NULL;
    kept.text_len = cue ? cue->text.size : 0;
    kept.generation = g_subs_generation;
    kept.win_w = win_w; kept.win_h = win_h; kept.font = font; kept.limit = limit; kept.style = g_subtitle_style;
    kept.place = place;
    return kept.layout;
}

rubraview_rect_t subbox_geometry(app_state_t *app, double win_w, double win_h, double *out_font) {
    rubraview_subbox_layout_t layout = subbox_layout(app, win_w, win_h);
    if (out_font) *out_font = layout.font;
    return layout.box;
}

/* A subtitle box can be touched while it shows text, or once selected. */
bool subbox_live(app_state_t *app) {
    return app->media && app->tracks.current_subtitle >= 0 &&
           (app->subbox.selected || subtitle_cue_now(app) != NULL);
}

void draw_subtitle(app_state_t *app, int32_t win_w, int32_t win_h) {
    /* A DVD's or a Blu-ray's pictures stay where the disc put them. */
    draw_vobsub(app);
    draw_pgs(app);
    const rubraview_subtitle_cue_t *cue = subtitle_cue_now(app);
    if (!app->media || app->tracks.current_subtitle < 0) return;
    if (!cue && !app->subbox.selected) return;   /* an empty box draws nothing */

    double dpi = rubraview_pal_window_dpi_scale(app->window);
    rubraview_subbox_layout_t placed = subbox_layout(app, (double)win_w, (double)win_h);
    double font = placed.font;
    rubraview_rect_t box = placed.box;
    rubraview_pal_rect_t body = { box.x, box.y, box.width, box.height };

    /* The translucent pane: `video.subtitle_background` percent of black. */
    double percent = rubraview_settings_get(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("subtitle_background"));
    if (percent < 0.0) percent = 0.0;
    if (percent > 100.0) percent = 100.0;
    uint32_t alpha = (uint32_t)(percent * 2.55 + 0.5);
    if (alpha > 0) rubraview_pal_render_fill_rect(app->renderer, body, alpha << 24, 6.0 * dpi);

    if (app->subbox.selected) {
        /* Selected: a thick edge, and S M R X above the top-right corner. */
        rubraview_pal_render_stroke_rect(app->renderer, body, COLOR_TILE_CURRENT, 3.0 * dpi, 6.0 * dpi);
        rubraview_rect_t buttons[RUBRAVIEW_SUBBOX_BUTTONS];
        rubraview_subbox_buttons(box, SUBBOX_BUTTON * dpi, SUBBOX_GAP * dpi, buttons);
        static const char *const LETTERS[RUBRAVIEW_SUBBOX_BUTTONS] = { "S", "M", "R", "X" };
        static const uint32_t ICONS[RUBRAVIEW_SUBBOX_BUTTONS] = { RUBRAVIEW_ICON_SETTINGS, RUBRAVIEW_ICON_MOVE, RUBRAVIEW_ICON_RESIZE, RUBRAVIEW_ICON_CLOSE };   /* RV-181 */
        for (int i = 0; i < RUBRAVIEW_SUBBOX_BUTTONS; ++i) {
            rubraview_pal_rect_t b = { buttons[i].x, buttons[i].y, buttons[i].width, buttons[i].height };
            bool dragging = (i == 1 && app->subbox.dragging == RUBRAVIEW_SUBBOX_MOVE) ||
                            (i == 2 && app->subbox.dragging == RUBRAVIEW_SUBBOX_RESIZE);
            rubraview_pal_render_fill_rect(app->renderer, b, dragging ? COLOR_TILE_CURRENT : COLOR_BOX_FILL, 4.0 * dpi);
            rubraview_pal_render_stroke_rect(app->renderer, b, i == 3 ? COLOR_CLOSE_HOVER : COLOR_TILE_CURRENT,
                                             1.5 * dpi, 4.0 * dpi);
            draw_sign(app->renderer, ICONS[i], LETTERS[i], b, b.height * 0.5, COLOR_TEXT);
        }
    }
    if (!cue) return;

    /* D-92: the box was laid out to hold this text; it is drawn where the
       layout put it, aligned as the box is anchored. */
    rubraview_pal_rect_t rect = { placed.text.x, placed.text.y, placed.text.width, placed.text.height };
    int across = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("subtitle_align")));
    rubraview_text_align_t align = across == RUBRAVIEW_SUBBOX_ALIGN_START ? RUBRAVIEW_TEXT_LEFT
                                 : across == RUBRAVIEW_SUBBOX_ALIGN_END ? RUBRAVIEW_TEXT_RIGHT : RUBRAVIEW_TEXT_CENTER;

    /* R135 asks for a two-pixel outline, and §3.22.2.5 lets the reader
       change it (0 turns it off). */
    double outline = rubraview_settings_get(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("subtitle_outline")) * dpi;
    /* A font shrunk to fit keeps an outline in proportion, not one that fills its letters. */
    double asked = subtitle_font_px(app, (double)win_h);
    if (asked > 0.0 && font < asked) outline *= font / asked;
    subtitle_face(app, true);
    draw_outlined_text_aligned(app->renderer, cue->text, rect, font, outline, g_subtitle_argb, align);
    subtitle_face(app, false);
}

/* The list a double tap or a held press on the Sub tile opens (D-33). */
static void draw_sub_list(app_state_t *app) {
    if (!app->sub_list_open) return;
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    size_t rows = 0;
    rubraview_rect_t list = sub_list_rect(app, &rows);
    double row_h = SUB_LIST_ROW * dpi;
    rubraview_pal_rect_t frame = { list.x, list.y, list.width, list.height };
    rubraview_pal_render_fill_rect(app->renderer, frame, THEMED(SURFACE, 0xFA1A1A1Au), 4.0 * dpi);
    rubraview_pal_render_stroke_rect(app->renderer, frame, COLOR_TILE_CURRENT, 1.5 * dpi, 4.0 * dpi);
    rubraview_pal_rect_t title = { list.x, list.y, list.width, row_h };
    rubraview_pal_render_draw_text(app->renderer, TU8("Subtitles"), title, row_h * 0.4, THEMED(TEXT, 0xB0F0F0F0u),
                                   RUBRAVIEW_TEXT_CENTER);

    int32_t tracks[SUB_LIST_MAX];
    size_t n = subtitle_track_indices(app, tracks, SUB_LIST_MAX);
    int32_t hover = rubraview_choice_list_row_at(list, row_h, rows, app->pointer_x, app->pointer_y);
    for (size_t r = 0; r < rows; ++r) {
        rubraview_pal_rect_t cell = { list.x + 4.0 * dpi, list.y + row_h * (double)(r + 1) + 2.0 * dpi,
                                      list.width - 8.0 * dpi, row_h - 4.0 * dpi };
        bool current = r == 0 ? subtitle_wanted(app) < 0
                              : (r - 1 < n && tracks[r - 1] == subtitle_wanted(app));
        if ((int32_t)r == hover) rubraview_pal_render_fill_rect(app->renderer, cell, THEMED(HOVER, 0x40FFFFFFu), 3.0 * dpi);
        if (current) rubraview_pal_render_stroke_rect(app->renderer, cell, COLOR_TILE_CURRENT, 2.0 * dpi, 3.0 * dpi);
        char label[160];
        proven_u8str_view_t text = r == 0 ? TU8("Off")
                              : (r - 1 < n ? rubraview_track_label(rubraview_mem_mut(label, sizeof(label)), &app->tracks, tracks[r - 1]) : PROVEN_LIT(""));
        rubraview_pal_render_draw_text(app->renderer, text, cell, row_h * 0.4, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
}

/* 1.25.0 (owner, 2026-10-20: "아무 옵션 없이 그냥 rubraview가 시작하면 rubraview를 알리는 이미지를 빈 배경 중앙에
   가로 폭의 30% 정도 크기의 정사각형으로"): the program's icon, its largest, in the middle of an empty window. */
/* R360: the start screen's guide shows (no file, no film, no text, the open-file screen closed) */
static bool start_guide_on(const app_state_t *app) {
    return page_count(app) == 0 && !app->media && !app->picker_open && !text_active(app);
}

static void draw_logo(app_state_t *app, int32_t win_w, int32_t win_h) {
    enum { LOGO = 256 };
    if (app->logo_tex && app->logo_back != COLOR_CANVAS) {   /* the ground changed in Settings: laid again */
        rubraview_pal_texture_destroy(app->logo_tex);
        app->logo_tex = NULL;
        app->logo_failed = false;
    }
    if (!app->logo_tex && !app->logo_failed) {
        app->logo_back = COLOR_CANVAS;
        static uint8_t px[LOGO * LOGO * 4];
        app->logo_failed = true;
        if (rubraview_pal_app_icon_bgra(rubraview_mem_mut(px, LOGO))) {
            uint32_t back = COLOR_CANVAS;   /* laid on the window's own ground: no alpha left to blend */
            for (size_t i = 0; i < (size_t)LOGO * LOGO; ++i) {
                uint8_t *p = px + i * 4;
                unsigned a = p[3], rest = 255u - a;
                p[0] = (uint8_t)((p[0] * a + (back & 0xFFu) * rest + 127u) / 255u);
                p[1] = (uint8_t)((p[1] * a + ((back >> 8) & 0xFFu) * rest + 127u) / 255u);
                p[2] = (uint8_t)((p[2] * a + ((back >> 16) & 0xFFu) * rest + 127u) / 255u);
                p[3] = 255;
            }
            app->logo_tex = rubraview_pal_texture_create_bgra(app->renderer, LOGO, LOGO);
            if (app->logo_tex && rubraview_pal_texture_upload_bgra(app->logo_tex, px, LOGO * 4)) app->logo_failed = false;
            else if (app->logo_tex) { rubraview_pal_texture_destroy(app->logo_tex); app->logo_tex = NULL; }
        }
    }
    if (!app->logo_tex) return;
    /* R360: smaller and higher, the guide's card under it */
    double side = (double)win_w * 0.22;
    if (side > (double)win_h * 0.34) side = (double)win_h * 0.34;
    double k = side / (double)LOGO;
    rubraview_pal_render_draw_texture(app->renderer, app->logo_tex,
        rubraview_mat3x2_multiply(rubraview_mat3x2_scale(k, k),
                                  rubraview_mat3x2_translate(((double)win_w - side) * 0.5, (double)win_h * 0.38 - side * 0.5)),
        RUBRAVIEW_INTERP_HIGH_QUALITY_CUBIC);
}

/* A see-through label with an arrow glyph pointing at what it names. */
static void guide_label(app_state_t *app, rubraview_pal_rect_t box, proven_u8str_view_t text, double size, double dpi) {
    rubraview_pal_render_fill_rect(app->renderer, box, THEMED(SURFACE_RAISED, 0xE0262626u), 6.0 * dpi);
    rubraview_pal_render_stroke_rect(app->renderer, box, COLOR_TILE_CURRENT, 1.5 * dpi, 6.0 * dpi);
    rubraview_pal_render_draw_text(app->renderer, text, (rubraview_pal_rect_t){ box.x + 10.0 * dpi, box.y, box.width - 20.0 * dpi, box.height },
                                   size, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
}

static bool pal_rects_meet(rubraview_pal_rect_t a, rubraview_pal_rect_t b) {
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
}

/* R360 (owner, 2026-11-26: "기본 화면(눈알 나오는 화면)에서, 뭔가 안내메시지 ... 상단 탭을 가리키거나 플로팅 박스를 가리키는
   화살표를 표시하거나 중앙 영역에 네모를 그려서 표시하면서 설명 텍스트"): under the logo a card of how to begin, its keys as the
   keymap has them; an arrow and a label at the title bar's menu and at the floating tools, each only while it is on screen
   and where it does not cover the card. */
static void draw_start_guide(app_state_t *app, double win_w, double win_h) {
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    char kopen[48], khelp[48], kset[48], text[600];
    proven_u8str_view_t o = action_first_key(app, PROVEN_LIT("open_picker"), kopen, sizeof kopen);
    proven_u8str_view_t hl = action_first_key(app, PROVEN_LIT("toggle_help"), khelp, sizeof khelp);
    proven_u8str_view_t st = action_first_key(app, PROVEN_LIT("open_settings"), kset, sizeof kset);
    int n = rubraview_fmt_cut(text, sizeof text, T("Drop a picture, a film, a song, an archive or a folder here to open it\n{}: choose one in the file browser\n{}: help    {}: settings"),
                          PROVEN_ARG(o.size ? o : TU8("Open")), PROVEN_ARG(hl.size ? hl : TU8("Help")), PROVEN_ARG(st.size ? st : TU8("Settings")));
    proven_u8str_view_t body = { (const proven_byte_t *)text, n > 0 ? (size_t)n : 0 };
    double size = 15.0 * dpi, cw = fmin(620.0 * dpi, win_w - 32.0 * dpi), tw = 0.0, th = 0.0;
    rubraview_pal_rect_t card = { 0 };
    if (cw > 160.0 * dpi && rubraview_pal_render_measure_text_wrapped(app->renderer, body, size, cw - 40.0 * dpi, &tw, &th)) {
        double logo_side = fmin(win_w * 0.22, win_h * 0.34);
        double y = win_h * 0.38 + logo_side * 0.5 + 18.0 * dpi, h = th + 32.0 * dpi;
        if (y + h > win_h - 8.0 * dpi) y = fmax(content_top(app) + 8.0 * dpi, win_h - 8.0 * dpi - h);
        card = (rubraview_pal_rect_t){ (win_w - cw) * 0.5, y, cw, h };
        rubraview_pal_render_fill_rect(app->renderer, card, THEMED(SURFACE, 0xE01E1E1Eu), 10.0 * dpi);
        rubraview_pal_render_stroke_rect(app->renderer, card, THEMED(HOVER, 0x80FFFFFFu), 1.0 * dpi, 10.0 * dpi);
        rubraview_pal_render_draw_text(app->renderer, body, (rubraview_pal_rect_t){ card.x + 20.0 * dpi, card.y + 16.0 * dpi, card.width - 40.0 * dpi, th },
                                       size, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
    double lsize = 13.5 * dpi, lh = 34.0 * dpi, arrow = 20.0 * dpi;
    if (app->titlebar.shown) {   /* ▲ under ☰, its label under the arrow */
        rubraview_rect_t mr = rubraview_titlebar_button_rect(&app->titlebar, RUBRAVIEW_TITLEBAR_MENU, win_w);
        proven_u8str_view_t words = TU8("Menu: everything the viewer does");
        double w = 0.0;
        if (rubraview_pal_render_measure_text(app->renderer, words, lsize, &w)) {
            rubraview_pal_rect_t a = { mr.x, mr.y + mr.height + 2.0 * dpi, mr.width, arrow };
            rubraview_pal_rect_t box = { mr.x + 4.0 * dpi, a.y + a.height, w + 24.0 * dpi, lh };
            if (box.x + box.width < win_w - 8.0 * dpi && !pal_rects_meet(box, card)) {
                rubraview_pal_render_draw_text(app->renderer, PROVEN_LIT("\xE2\x96\xB2"), a, arrow * 0.8, COLOR_TILE_CURRENT, RUBRAVIEW_TEXT_CENTER);
                guide_label(app, box, words, lsize, dpi);
            }
        }
    }
    if (!app->chrome_hidden && app->toolbox.state != RUBRAVIEW_BOX_DETACHED && !rubraview_box_is_bar(&app->toolbox)) {   /* ▶ beside the floating tools, on their open side */
        rubraview_tile_metrics_t m = tile_metrics(dpi);
        rubraview_rect_t tb = rubraview_box_bounds(&app->toolbox, &m);
        proven_u8str_view_t words = TU8("Floating tools: point at them to open, drag the handle to move");
        double w = 0.0;
        if (tb.width > 0.0 && rubraview_pal_render_measure_text(app->renderer, words, lsize, &w)) {
            bool left_of = tb.x + tb.width * 0.5 > win_w * 0.5;
            double bw = w + 24.0 * dpi, y = tb.y + tb.height * 0.5 - lh * 0.5;
            rubraview_pal_rect_t a = { left_of ? tb.x - arrow - 4.0 * dpi : tb.x + tb.width + 4.0 * dpi, y, arrow, lh };
            rubraview_pal_rect_t box = { left_of ? a.x - bw - 2.0 * dpi : a.x + a.width + 2.0 * dpi, y, bw, lh };
            if (box.x > 4.0 * dpi && box.x + box.width < win_w - 4.0 * dpi && box.y > content_top(app) && !pal_rects_meet(box, card)) {
                rubraview_pal_render_draw_text(app->renderer, left_of ? PROVEN_LIT("\xE2\x96\xB6") : PROVEN_LIT("\xE2\x97\x80"), a, arrow * 0.8,
                                               COLOR_TILE_CURRENT, RUBRAVIEW_TEXT_CENTER);
                guide_label(app, box, words, lsize, dpi);
            }
        }
    }
}

void render_frame(app_state_t *app) {
    boxes_apply_size(app);
    int32_t win_w = 0, win_h = 0;
    rubraview_pal_window_get_size(app->window, &win_w, &win_h);
    if (win_w <= 0 || win_h <= 0) return;

    /* RV-153: the window goes out as HDR while a film made for an HDR screen is the page shown */
    if (app->media && app->media_info.hdr_output) {
        bool want = current_page_index(app) == app->media_page;
        const char *why = NULL;
        if (!rubraview_pal_render_set_hdr(app->renderer, want, app->media_hdr_screen.sdr_white_nits, &why) && want) {
            app->hdr_output_why = why;
            app->hdr_output_refused = true;   /* reopened for SDR by hdr_screen_tick */
        }
    } else {
        rubraview_pal_render_set_hdr(app->renderer, false, 0.0, NULL);
    }
    film_upscale_prepare(app);   /* RV-270: on the card, before Direct2D draws */
    rubraview_pal_render_begin(app->renderer, COLOR_CANVAS);

    if (!app->picker_open) draw_music_backdrop(app, win_w, win_h);

    if (app->picker_open) {
        /* RV-251 (owner, 2026-11-07: "파일 열기 모드에서는 배경에 반투명으로 보이지 않게 ... 가장 베이스 레이어 중의 하나로"):
           the open-file screen is the window's own screen: nothing of the page is drawn under it */
    } else if (text_active(app)) {
        draw_text_page(app, win_w, win_h);   /* RFC-0005 */
    } else if (page_count(app) == 0 && !app->media && !app->picker_open) {
        draw_logo(app, win_w, win_h);   /* 1.25.0 */
        if (start_guide_on(app)) draw_start_guide(app, (double)win_w, (double)win_h);   /* R360: a base layer, under the boxes, menus and lists */
    } else if (app->layout.count > 0) {
        /* §3.2.5: while a transition runs, both spreads are on screen —
           the old one fading out under the new one fading in. M3 had the
           timing but no way to draw it; the device context (RV-064) is
           what changed. */
        double progress = rubraview_transition_progress(&app->transition);
        bool fading = progress < 1.0 && app->prev_spread_valid &&
                      app->prev_spread_index != app->spread_index;

        /* A far page on its way: the page before it stays on screen, with
           how far the reading has got (owner, 2026-09-29). */
        bool waiting = app->page_job && app->prev_spread_valid && app->prev_spread_index < app->layout.count &&
                       (app->page_job->index == (size_t)app->layout.spreads[app->spread_index].left_index ||
                        app->page_job->index == (size_t)app->layout.spreads[app->spread_index].right_index);
        if (waiting) {
            draw_spread(app, app->prev_spread_index, 1.0, win_w, win_h);
            draw_spread(app, app->spread_index, 1.0, win_w, win_h);   /* asks for its pages; nothing to draw yet */
            uint64_t done = 0, total = 0;
            rubraview_page_source_progress(&app->source, &done, &total);
            char line[96];
            int n = rubraview_fmt_cut(line, sizeof(line), T("reading page {}... {} %"), PROVEN_ARG((size_t)(app->page_job->index + 1)),
                             PROVEN_ARG((int)(total > 0 ? (int)(done * 100u / total) : 0)));
            if (n > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)n });
        } else if (fading) {
            rubraview_transition_pose_t leaving, arriving;
            rubraview_transition_poses(app->transition.kind, progress, (double)win_w,
                                       app->spread_index > app->prev_spread_index, &leaving, &arriving);
            g_pose_on = true;
            g_pose = leaving;
            if (leaving.opacity > 0.0) draw_spread(app, app->prev_spread_index, leaving.opacity, win_w, win_h);
            g_pose = arriving;
            draw_spread(app, app->spread_index, arriving.opacity, win_w, win_h);
            g_pose_on = false;
        } else if (strip_active(app)) {
            draw_strip(app, win_w, win_h);
        } else {
            draw_spread(app, app->spread_index, 1.0, win_w, win_h);
        }
    }

    if (!app->picker_open) {
        double words_more = draw_music_words(app, win_w, win_h);
        draw_music_extras(app, win_w, win_h, words_more);
    }
    {   /* RV-195: under a pinned title bar nothing of the page shows through (a strip scrolled up, a transition);
           a text page keeps its own margin there, in its paper */
        double top = content_top(app);
        if (top > 0.0 && !app->picker_open && !text_active(app)) rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ 0.0, 0.0, (double)win_w, top }, COLOR_CANVAS, 0.0);
    }

    list_filter_follow(app);         /* 1.25.0: the list's rows follow its filter as it is typed */
    if (app->picker_open) {
        picker_filter_follow(app);   /* 1.22.0: the rows follow the filter as it is typed */
        draw_picker(app, (double)win_w, (double)win_h);
        draw_favpop(app, (double)win_w, (double)win_h);   /* RV-317: two-column Favourites + Places popup */
        draw_favwin(app, (double)win_w, (double)win_h);   /* 1.24.0: opened from Manage... */
        draw_favedit(app, (double)win_w, (double)win_h, rubraview_pal_window_dpi_scale(app->window));
        draw_read_card(app, (double)win_w, (double)win_h, rubraview_pal_window_dpi_scale(app->window));   /* RV-392: above favpop/favwin/favedit */
        draw_notice(app, (double)win_w, (double)win_h, rubraview_pal_window_dpi_scale(app->window));   /* above favpop/favwin */
        draw_ctxmenu(app);           /* 1.22.0: a tile's right click */
        if (!app->favpop_open && !app->ctx_open) draw_hint(app, (double)win_w, (double)win_h);   /* R386: was never drawn here */
        draw_titlebar_menu(app, (double)win_w);   /* RV-321: the ☰ pull-down over all of them (its presses come first too) */
    } else {
        edit_preview_update(app);
        draw_edit_preview(app);
        draw_crop_overlay(app);
        draw_chrome(app, (double)win_w, (double)win_h);
        draw_sub_list(app);   /* D-33: on top of every box */
        draw_ctxmenu(app);    /* RV-116 */
        draw_slidepop(app);
        draw_volpop(app);     /* RV-237 */
        draw_hint(app, (double)win_w, (double)win_h);
        draw_seekfan(app, app->renderer, false);
        draw_chrome_answers(app, (double)win_w, (double)win_h);
        draw_print_preview(app);   /* 1.19.0: under the panel, over the rest */
        draw_panel(app);
        if (!app->edit_window) draw_curve_widget(app);
        draw_favedit(app, (double)win_w, (double)win_h, rubraview_pal_window_dpi_scale(app->window));
        /* 1.24.0: a value typed for a panel's slider sits over the panel and the print preview */
        if (app->panel.open && app->rename_active && app->rename_is_value && !app->edit_window) {
            double cd = rubraview_pal_window_dpi_scale(app->window);
            draw_rename_box(app, CARD_HOST_MAIN, (double)win_w, (double)win_h, cd);
        }
    }
    draw_chooser(app, app->renderer, CHOOSE_IN_MAIN, app->pointer_x, app->pointer_y);   /* 1.24.0: over everything */

    if (!rubraview_pal_render_end(app->renderer)) {
        /* Every texture made on the lost device is dead, not only the
           pages': drawing one would fail the next frame too. Each of these
           is made again on demand. */
        unload_all_pages(app);
        media_blend_drop(app);   /* D-272 */
        if (app->logo_tex) { rubraview_pal_texture_destroy(app->logo_tex); app->logo_tex = NULL; app->logo_failed = false; }
        if (app->picker_thumbs) {
            picker_thumbs_free(app);
            app->picker_generation++;   /* the picker asks for its tiles again */
            if (app->thumbs) rubraview_pal_thumbs_generation(app->thumbs, app->picker_generation);
            if (app->picker_open) {
                app->picker_thumbs = (struct picker_thumb *)rubraview_alloc_zero(app->picker_listing.count ? app->picker_listing.count : 1,
                                                                   sizeof(*app->picker_thumbs));
                app->picker_thumb_count = app->picker_thumbs ? app->picker_listing.count : 0;
            }
        }
        if (app->edit_preview) {
            rubraview_pal_texture_destroy(app->edit_preview);
            app->edit_preview = NULL;
            app->edit_shown_valid = false;   /* the next pass uploads it again */
        }
        if (app->vobsub_texture) { rubraview_pal_texture_destroy(app->vobsub_texture); app->vobsub_texture = NULL; app->vobsub_texture_cue = -1; }
        if (app->pgs_texture) { rubraview_pal_texture_destroy(app->pgs_texture); app->pgs_texture = NULL; app->pgs_texture_cue = -1; }
        if (app->music_backdrop) {
            rubraview_pal_texture_destroy(app->music_backdrop);
            app->music_backdrop = NULL;
            if (app->music_tags_read) music_make_backdrop(app, &app->music_tags);
        }
        media_reopen_on_new_device(app);
    }
}

/* ---- redrawing only what changed ---- */

static void sig_mix(uint64_t *h, proven_mem_view_t data_view) {
    const void *data = (const void *)data_view.ptr;
    size_t len = (size_t)data_view.size;
    const unsigned char *p = (const unsigned char *)data;
    for (size_t i = 0; i < len; ++i) { *h ^= p[i]; *h *= 0x100000001B3ull; }   /* FNV-1a */
}
#define SIG(h, v) do { typeof(v) sig_value_ = (v); sig_mix((h), rubraview_mem_view(&sig_value_, sizeof(sig_value_))); } while (0)

static void sig_page(uint64_t *h, const app_state_t *app, int32_t index) {
    SIG(h, index);
    if (index < 0 || (size_t)index >= page_count(app) || !app->pages) return;
    const app_page_t *page = &app->pages[index];
    SIG(h, page->loaded); SIG(h, page->failed); SIG(h, page->reduced);
    SIG(h, page->width); SIG(h, page->height); SIG(h, (uintptr_t)page->texture);
}

/* What the settled screen shows, summed up: once the loop has settled, a
   frame is drawn when this changes, not once a second regardless. On a
   machine without a graphics card each frame of a large picture costs a
   third of a core (measured 2026-09-29, 10 s of CPU in 30 s on the VM). */
uint64_t scene_signature(const app_state_t *app) {
    uint64_t h = 0xCBF29CE484222325ull;
    int32_t w = 0, hh = 0;
    rubraview_pal_window_get_size(app->window, &w, &hh);
    SIG(&h, w); SIG(&h, hh);
    SIG(&h, app->spread_index); SIG(&h, page_count(app));
    if (app->spread_index < app->layout.count) {
        sig_page(&h, app, app->layout.spreads[app->spread_index].left_index);
        sig_page(&h, app, app->layout.spreads[app->spread_index].right_index);
    }
    for (int r = 0; r < RUBRAVIEW_ROLE_COUNT; ++r) SIG(&h, g_theme.builtin_dark ? 0u : g_theme.rgb[r]);   /* RV-375: a theme changed redraws */
    SIG(&h, app->zoom); SIG(&h, app->pan_x); SIG(&h, app->pan_y); SIG(&h, (int)app->fit_mode);
    SIG(&h, app->titlebar.shown); SIG(&h, (int)app->toolbox.state); SIG(&h, (int)app->menubox.state);
    SIG(&h, app->toolbox.bar); SIG(&h, (int64_t)app->strip_sel.a); SIG(&h, (int64_t)app->strip_sel.b); SIG(&h, app->strip_sel.on);   /* RV-400 */
    SIG(&h, app->toolbox.tile_count); SIG(&h, app->menubox.tile_count);
    SIG(&h, (int)(rubraview_osd_opacity(&app->osd) * 20.0)); SIG(&h, app->osd.always_on);
    SIG(&h, app->notice_seconds > 0.0);
    SIG(&h, (uintptr_t)app->media); SIG(&h, app->media_paused); SIG(&h, app->media_ended);
    SIG(&h, (int64_t)app->media_position);   /* the time the toolbox shows, to the second */
    SIG(&h, app->listwin.open); SIG(&h, app->listwin.first);
    if (app->listwin.open) {   /* D-111: its buttons light under the pointer, rows are checked and carried */
        SIG(&h, (int64_t)app->listwin.x); SIG(&h, (int64_t)app->listwin.y);
        SIG(&h, (int64_t)app->listwin.width); SIG(&h, (int64_t)app->listwin.height);
        SIG(&h, (int64_t)app->pointer_x); SIG(&h, (int64_t)app->pointer_y);
        SIG(&h, app->list_row_dragging); SIG(&h, app->list_drop_at);
        SIG(&h, app->book_active); SIG(&h, app->book_list_pages);
        SIG(&h, app->book_row); SIG(&h, app->book_list_n);
        for (size_t i = 0; i < app->list_checked_count; ++i) if (app->list_checked[i]) SIG(&h, i);
        SIG(&h, list_saves_whole_paths(app));
    }
    if (app->eqwin.open) {   /* the sliders move, and the pointer lights what it is over */
        SIG(&h, (int64_t)app->eqwin.x); SIG(&h, (int64_t)app->eqwin.y); SIG(&h, app->eqwin.sliding);
        SIG(&h, eq_preset_now(app));
        for (size_t b = 0; b < RUBRAVIEW_EQ_BANDS; ++b) SIG(&h, (int64_t)lround(eq_band_db(app, b) * 2.0));
        SIG(&h, (int64_t)app->pointer_x); SIG(&h, (int64_t)app->pointer_y);
    }
    SIG(&h, hint_shown(app)); SIG(&h, (uintptr_t)app->hint.ptr);
    SIG(&h, app->tmenu_open); SIG(&h, app->tmenu_focus); SIG(&h, (int64_t)lround(app->tmenu_scroll));   /* 1.25.0 */
    SIG(&h, edge_column_shown((app_state_t *)app)); SIG(&h, app->edge_side);   /* RV-206 */
    if (app->tmenu_open) { SIG(&h, (int64_t)app->pointer_x); SIG(&h, (int64_t)app->pointer_y); }   /* RV-205: the hovered button */
    SIG(&h, app->chooser.open); SIG(&h, app->chooser.focus); SIG(&h, app->chooser.layout.first);   /* 1.24.0 */
    SIG(&h, app->ctx_open); SIG(&h, app->ctx_focus); SIG(&h, app->slidepop_open);
    SIG(&h, app->volpop_open);   /* RV-237 */
    SIG(&h, app->extract_done);   /* RV-240 */
    SIG(&h, app->playlist_ask);   /* RV-255 */
    SIG(&h, app->book_ask);   /* RV-276 */
    SIG(&h, app->navbox_shown);   /* RV-277 */
    if (app->navbox_shown) { SIG(&h, (int32_t)rubraview_navbox_hit(&app->navbox, app->pointer_x, app->pointer_y)); SIG(&h, current_page_index(app)); }
    SIG(&h, app->navbox_hint);   /* RV-285: the middle's hint */
    if (app->navbox_shown && app->navbox.media) { SIG(&h, (int64_t)play_position(app)); SIG(&h, app->media_paused); }
    SIG(&h, rubraview_edge_press_shows(&app->edge_press));   /* RV-285: a side dragged along its column */
    if (app->edge_press.on) { SIG(&h, (int64_t)app->pointer_x); SIG(&h, (int64_t)app->pointer_y); }
    SIG(&h, app->list_del_ask);   /* RV-256 */
    SIG(&h, app->basket_move_ask);   /* RV-320 */
    { bool asking = arcadd_asking(); SIG(&h, asking); }   /* RV-260 */
    { uint64_t fc = foldercard_signature(app); SIG(&h, fc); }   /* RV-296 */
    { uint64_t kc = keycard_signature(app); SIG(&h, kc); }   /* R432 */
    { uint64_t sz = sizecard_signature(app); SIG(&h, sz); }   /* RV-367 */
    { uint64_t lb = lyricbox_signature(app); SIG(&h, lb); }   /* RV-369 */
    { uint64_t nb = noticebox_signature(app); SIG(&h, nb); }   /* RV-371 */
    { uint64_t ul = undo_list_signature(app); SIG(&h, ul); }   /* RV-376 */
    SIG(&h, rubraview_pal_time_now_seconds() < app->vol_flash_until);
    SIG(&h, (int64_t)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("volume"))));
    if (app->volpop_open) { SIG(&h, (int64_t)app->pointer_x); SIG(&h, (int64_t)app->pointer_y); }
    if (app->ctx_open || app->slidepop_open) {   /* RV-116: a row or a button lights under the pointer */
        SIG(&h, (int64_t)app->pointer_x); SIG(&h, (int64_t)app->pointer_y);
        SIG(&h, (int64_t)lround(app->slideshow.interval_seconds * 10.0));
        SIG(&h, app->slideshow.paused); SIG(&h, (int)app->slideshow.loop);
        SIG(&h, (int64_t)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("viewer"), PROVEN_LIT("transition"))));
        SIG(&h, app->ctx_confirm.until);
    }
    SIG(&h, app->pointer_inside); SIG(&h, app->cursor.hidden);
    SIG(&h, app->picker_open); SIG(&h, app->settings_win.open); SIG(&h, app->keys_win.open); SIG(&h, app->panel.open);
    SIG(&h, app->favpop_open);
    if (app->favpop_open) { SIG(&h, app->favpop_fav_first); SIG(&h, app->favpop_place_first); SIG(&h, app->favorites.count); SIG(&h, app->picker_places.count); SIG(&h, app->favpop_drag_moved); SIG(&h, app->favpop_drag_idx); SIG(&h, app->favpop_drop_idx); }
    { uint64_t fe = favedit_signature(app); SIG(&h, fe); }
    if (app->picker_open) {
        SIG(&h, (int64_t)lround(app->picker_crumbs_scroll));
        SIG(&h, (int64_t)lround(app->picker_tools_scroll));
        SIG(&h, (int)app->picker.mode);
        SIG(&h, (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort"))));
        SIG(&h, rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort_desc")) > 0.5);
        SIG(&h, picker_folders_first(app));
        SIG(&h, picker_details(app));
        SIG(&h, app->col_drag); SIG(&h, app->col_drag_k); SIG(&h, app->col_drag_moved);
        for (int k = 0; k < RUBRAVIEW_PICKER_SORT_COUNT; ++k) SIG(&h, (int64_t)lround(g_col_w[k] * 10.0));
        SIG(&h, (int64_t)lround(app->picker_hscroll));
        for (int j = 0; j < RUBRAVIEW_PICKER_SORT_COUNT; ++j) SIG(&h, g_col_order[j]);
        if (app->col_drag) SIG(&h, (int64_t)app->pointer_x);
    }
    SIG(&h, app->chrome_hidden); SIG(&h, (int64_t)app->picker.columns);
    SIG(&h, app->page_job != NULL); SIG(&h, app->resume_offer); SIG(&h, app->confirm_purge); SIG(&h, app->confirm_restart);
    SIG(&h, app->arc_job != NULL); SIG(&h, app->arc_ask);
    if (app->arc_job) SIG(&h, atomic_load(&app->arc_job->job.done));
    SIG(&h, rubraview_pal_window_is_fullscreen(app->window));
    /* RV-262: what lights or moves in the grace after an input, now that it no longer draws every pass */
    if (app->pointer_inside) { SIG(&h, (int64_t)app->pointer_x); SIG(&h, (int64_t)app->pointer_y); }   /* a tile, a button lit under it */
    double now = rubraview_pal_time_now_seconds();
    bool typing = app->ab_edit_open || app->rename_active;
    if (typing) SIG(&h, fmod(now, 1.0) < 0.5);   /* a caret blinks */
    if (app->rename_active) {   /* RV-293: the field's text, caret, selection and the IME's syllable (an edit was drawn only when
                                   something else redrew: a Shift selection looked like nothing happened) */
        const rubraview_textedit_t *te = &app->rename_ec.te;
        uint64_t text = 1469598103934665603ull;
        for (size_t i = 0; i < te->len; ++i) text = (text ^ (uint8_t)te->buf[i]) * 1099511628211ull;
        SIG(&h, (int64_t)text); SIG(&h, (int64_t)te->caret); SIG(&h, (int64_t)te->anchor);
        SIG(&h, (int64_t)app->rename_composing_length); SIG(&h, app->password_shown);
        SIG(&h, app->rename_is_picker); SIG(&h, app->rename_picker_at);
    }
    if (app->card.open) {   /* RV-265: the card moved, sized, its focus */
        SIG(&h, (int64_t)app->card.rect.x); SIG(&h, (int64_t)app->card.rect.y);
        SIG(&h, (int64_t)app->card.rect.width); SIG(&h, (int64_t)app->card.rect.height); SIG(&h, app->card.focused);
    }
    if (app->prog.source != PROGRESS_NONE) {   /* RV-268: the progress card's numbers and place */
        SIG(&h, app->prog.source); SIG(&h, (int64_t)app->prog.done); SIG(&h, (int64_t)app->prog.files_at); SIG(&h, app->prog.stopping);
        SIG(&h, (int64_t)app->prog_card.rect.x); SIG(&h, (int64_t)app->prog_card.rect.y);
        SIG(&h, (int64_t)app->prog_card.rect.width); SIG(&h, (int64_t)app->prog_card.rect.height);
        SIG(&h, (int64_t)(now - app->prog_rate.started));   /* the time left moves on a second at a time */
    }
    if (app->ab_card.open) {   /* RV-267: the A-B card, the same */
        SIG(&h, (int64_t)app->ab_card.rect.x); SIG(&h, (int64_t)app->ab_card.rect.y);
        SIG(&h, (int64_t)app->ab_card.rect.width); SIG(&h, (int64_t)app->ab_card.rect.height); SIG(&h, app->ab_card.focused);
    }
    if (app->px_card.open) {   /* the size box's card, the same */
        SIG(&h, (int64_t)app->px_card.rect.x); SIG(&h, (int64_t)app->px_card.rect.y);
        SIG(&h, (int64_t)app->px_card.rect.width); SIG(&h, (int64_t)app->px_card.rect.height); SIG(&h, app->px_card.focused);
    }
    SIG(&h, now < app->widget_wheel_until);
    SIG(&h, now < app->menu_confirm.until);   /* a menu item says "Delete?" until then */
    SIG(&h, app->transition.active);
    return h;
}
#undef SIG
