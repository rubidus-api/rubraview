/*
 * RV-277: the navigator, a box at the pointer in the middle of the window (ui_navbox.h holds its geometry and its
 * rules): when it shows, how it is drawn, what a press on it does. RV-285: the pointer over the middle shows a
 * see-through hint there; a click there opens the box, over a picture, a book, a film or music; it closes by its X,
 * Esc, a click outside it (which does nothing else) or the pointer away from it and the middle for 2 s.
 */
#include "app.h"
#include "rubraview/ui_navbox.h"
#include "rubraview/playback.h"

/* RV-299 (owner, 2026-11-16: "상단의 타이틀바에 핀 상태로 놓아 항상 보이는 상황에서는 네비 바가 보이지 않습니다"): the title
   bar in the way only while it is passing — come up under the pointer —, not pinned */
static bool titlebar_passing(app_state_t *app) {
    if (!app->titlebar.shown) return false;
    return rubraview_settings_get(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("titlebar_pinned")) < 0.5;
}

/* `pressing`: a press is being decided (the click that opens it): the button held is not in the way then. */
static bool navbox_allowed(app_state_t *app, bool pressing) {
    if (area_marking()) return false;   /* RV-334: the drag's own */
    if (rubraview_settings_get(&app->settings, PROVEN_LIT("viewer"), PROVEN_LIT("navigator")) < 0.5) return false;
    if (app->navbox_shown && app->pagebar_dragging && !app->pagebar_detached) return true;   /* its bar being dragged */
    return app->pointer_inside && !app->cursor.hidden && page_count(app) > 0 && !app->picker_open &&
           !settings_any_open(app) && !app->panel.open && !titlebar_passing(app) && !app->text &&
           (pressing || (!app->view_pressed && !app->view_dragging)) && !app->pagebar_dragging && !app->ctx_open &&
           !app->tmenu_open && !window_taking_input(app) && app->zoom <= 1.001 && !strip_active(app);
}

static bool over_a_window(app_state_t *app, double x, double y) {
    if (app->listwin.open && rubraview_rect_contains(rubraview_listwin_rect(&app->listwin), x, y)) return true;
    if (app->eqwin.open && rubraview_rect_contains(rubraview_eqwin_rect(&app->eqwin), x, y)) return true;
    return false;
}

static bool in_middle_at(app_state_t *app, double x, double y) {
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    return rubraview_rect_contains(rubraview_navbox_middle((double)w, (double)h), x, y) && !over_a_window(app, x, y);
}

/* Once a pass (tick_timers): the hint, and whether the box stays. */
void navbox_tick(app_state_t *app) {
    double now = rubraview_pal_time_now_seconds();
    double px = app->pointer_x, py = app->pointer_y;
    bool allowed = navbox_allowed(app, false);
    bool in_middle = allowed && in_middle_at(app, px, py);
    bool in_box = app->navbox_shown && rubraview_rect_contains(app->navbox.box, px, py);
    if (app->navbox_shown && app->navbox.media != (app->media != NULL)) app->navbox_shown = false;   /* a film after a picture, or back: a click opens the right one */
    if (in_middle || in_box) app->navbox_near_at = now;
    app->navbox_shown = rubraview_navbox_keep(app->navbox_shown, allowed, in_middle || in_box, now - app->navbox_near_at);
    app->navbox_hint = rubraview_navbox_hint(allowed, app->navbox_shown, in_middle,
                                             app->view_pressed || app->edge_press.on);
}

/* A click let go at (x, y): in the middle, the box opens there. True when it did. */
bool navbox_click(app_state_t *app, double x, double y) {
    if (app->navbox_shown || !navbox_allowed(app, true) || !in_middle_at(app, x, y)) return false;
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    app->navbox = rubraview_navbox_place(x, y, (double)w, (double)h, rubraview_pal_window_dpi_scale(app->window), app->media != NULL);
    app->navbox_shown = true;
    app->navbox_hint = false;
    app->navbox_opened_at = app->navbox_near_at = rubraview_pal_time_now_seconds();
    note_activity(app);
    return true;
}

/* Esc: true when the box was up and is now closed. */
bool navbox_escape(app_state_t *app) {
    if (!app->navbox_shown) return false;
    app->navbox_shown = false;
    return true;
}

/* A press: true when the box took it. A press outside closes it and does nothing else. */
bool navbox_press(app_state_t *app, double x, double y) {
    if (!app->navbox_shown) return false;
    rubraview_navbox_part_t part = rubraview_navbox_hit(&app->navbox, x, y);
    double now = rubraview_pal_time_now_seconds();
    if (part == RUBRAVIEW_NAVBOX_NONE) {
        if (!rubraview_rect_contains(app->navbox.box, x, y)) app->navbox_shown = false;   /* outside: it closes */
        return true;   /* between its buttons, or the click that closed it: nothing more */
    }
    app->navbox_near_at = now;
    if (now - app->navbox_opened_at < RUBRAVIEW_NAVBOX_GRACE) return true;   /* a double click's second: not a button */
    if (part == RUBRAVIEW_NAVBOX_BAR) {
        rubraview_rect_t bar = rubraview_navbox_part_rect(&app->navbox, RUBRAVIEW_NAVBOX_BAR);
        if (app->navbox.media) {   /* RV-285, RV-393/M3: drag-scrubbing with exact settle on release */
            app->navbox_seek_drag = true;
            if (play_duration(app) > 0.0) play_seek_scrub(app, rubraview_seekbar_time(bar.x, bar.width, x, play_duration(app)), true);
        } else if (page_count(app) > 1) {
            pagebar_press(app, bar.x, bar.width, x, false);
        }
        note_activity(app);
        return true;
    }
    if (part == RUBRAVIEW_NAVBOX_VOLUME) {   /* R358: pressed, then dragged */
        app->navbox_vol_drag = true;
        volume_set(app, rubraview_navbox_volume_at(&app->navbox, x));
        return true;
    }
    if (part == RUBRAVIEW_NAVBOX_COPY || part == RUBRAVIEW_NAVBOX_MOVE) {   /* RV-299: straight to the default folder */
        app->navbox_shown = false;
        foldercard_put_default(app, part == RUBRAVIEW_NAVBOX_MOVE);
        return true;
    }
    if (part == RUBRAVIEW_NAVBOX_UNDO) {   /* RFC-0010 §5: as Z */
        app->navbox_shown = false;
        handle_action(app, PROVEN_LIT("undo"));
        return true;
    }
    if (part == RUBRAVIEW_NAVBOX_CLOSE) {   /* owner, 2026-11-14: "X는 상자만 닫는 것으로" */
        app->navbox_shown = false;
        return true;
    }
    handle_action(app, cstr(rubraview_navbox_action(part, app->navbox.media)));
    note_activity(app);
    return true;
}

/* RV-378 (R411.9): a right click on Undo opens the undo history's list (as Ctrl+H); true when it was on Undo. */
bool navbox_right_press(app_state_t *app, double x, double y) {
    if (!app->navbox_shown || rubraview_navbox_hit(&app->navbox, x, y) != RUBRAVIEW_NAVBOX_UNDO) return false;
    app->navbox_shown = false;
    if (!app->undo_list_open) undo_list_toggle(app);
    return true;
}

/* R358: the volume bar dragged; let go. */
bool navbox_motion(app_state_t *app, double x) {
    if (app->navbox_seek_drag) {
        if (!app->navbox_shown || !app->navbox.media) { app->navbox_seek_drag = false; return false; }
        app->navbox_near_at = rubraview_pal_time_now_seconds();
        rubraview_rect_t bar = rubraview_navbox_part_rect(&app->navbox, RUBRAVIEW_NAVBOX_BAR);
        if (play_duration(app) > 0.0 && bar.width > 0.0) {
            play_seek_scrub(app, rubraview_seekbar_time(bar.x, bar.width, x, play_duration(app)), true);
        }
        return true;
    }
    if (!app->navbox_vol_drag) return false;
    if (!app->navbox_shown) { app->navbox_vol_drag = false; return false; }
    app->navbox_near_at = rubraview_pal_time_now_seconds();
    volume_set(app, rubraview_navbox_volume_at(&app->navbox, x));
    return true;
}

bool navbox_release(app_state_t *app) {
    if (app->navbox_seek_drag) {
        app->navbox_seek_drag = false;
        if (app->navbox.media && play_duration(app) > 0.0) {
            rubraview_rect_t bar = rubraview_navbox_part_rect(&app->navbox, RUBRAVIEW_NAVBOX_BAR);
            play_seek_scrub(app, rubraview_seekbar_time(bar.x, bar.width, app->pointer_x, play_duration(app)), false);
        }
        return true;
    }
    if (!app->navbox_vol_drag) return false;
    app->navbox_vol_drag = false;
    return true;
}

/* RV-285: the middle's see-through hint, a place to click. */
static void draw_navbox_hint(app_state_t *app) {
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    rubraview_rect_t m = rubraview_navbox_middle((double)w, (double)h);
    rubraview_pal_rect_t box = { m.x, m.y, m.width, m.height };
    rubraview_pal_render_fill_rect(app->renderer, box, THEMED(HOVER, 0x1CFFFFFFu), 12.0 * dpi);
    rubraview_pal_render_stroke_rect(app->renderer, box, THEMED(HOVER, 0x60FFFFFFu), 1.5 * dpi, 12.0 * dpi);
}

void draw_navbox(app_state_t *app) {
    if (app->navbox_hint) draw_navbox_hint(app);
    if (!app->navbox_shown) return;
    rubraview_renderer_t *r = app->renderer;
    const rubraview_navbox_t *nav = &app->navbox;
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    rubraview_pal_rect_t box = { nav->box.x, nav->box.y, nav->box.width, nav->box.height };
    rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ box.x + 2.0 * dpi, box.y + 4.0 * dpi, box.width, box.height }, THEMED(SHADE, 0x50000000u), 8.0 * dpi);
    rubraview_pal_render_fill_rect(r, box, COLOR_BOX_FILL, 8.0 * dpi);
    rubraview_pal_render_stroke_rect(r, box, COLOR_BOX_BORDER, 1.0, 8.0 * dpi);
    rubraview_navbox_part_t over = rubraview_navbox_hit(nav, app->pointer_x, app->pointer_y);

    /* the bar: where the page is among them and its number; over a film or music, its time (RV-285) */
    bool media = nav->media;
    rubraview_rect_t b = rubraview_navbox_part_rect(nav, RUBRAVIEW_NAVBOX_BAR);
    rubraview_pal_rect_t track = { b.x, b.y + b.height * 0.5 - 3.0 * dpi, b.width, 6.0 * dpi };
    rubraview_pal_render_fill_rect(r, track, THEMED(HOVER, 0x40FFFFFFu), 3.0 * dpi);
    int32_t at = current_page_index(app);
    double length = media ? play_duration(app) : 0.0, now_at = media ? play_position(app) : 0.0;
    double f = media ? (length > 0.0 ? now_at / length : 0.0)
                     : (at >= 0 ? rubraview_pagebar_fraction((size_t)at, page_count(app)) : 0.0);
    f = f < 0.0 ? 0.0 : f > 1.0 ? 1.0 : f;
    rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ track.x, track.y, track.width * f, track.height }, COLOR_TILE_CURRENT, 3.0 * dpi);
    double knob = 12.0 * dpi;
    rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ track.x + track.width * f - knob * 0.5, b.y + b.height * 0.5 - knob * 0.5, knob, knob },
                                   over == RUBRAVIEW_NAVBOX_BAR ? THEMED(TEXT, 0xFFFFFFFFu) : THEMED(TEXT, 0xFFD8D8D8u), knob * 0.5);
    char place[64];
    int n = 0;
    if (media) {
        char t1[24], t2[24];
        proven_u8str_view_t a = rubraview_format_timecode(rubraview_mem_mut(t1, sizeof t1), now_at, false);
        proven_u8str_view_t z = rubraview_format_timecode(rubraview_mem_mut(t2, sizeof t2), length, false);
        n = rubraview_fmt_cut(place, sizeof place, "{} / {}", PROVEN_ARG(a), PROVEN_ARG(z));
    } else {
        n = rubraview_fmt_cut(place, sizeof place, "{} / {}", PROVEN_ARG((size_t)(at >= 0 ? at + 1 : 0)), PROVEN_ARG(page_count(app)));
    }
    if (n > 0) rubraview_pal_render_draw_text(r, (proven_u8str_view_t){ (const proven_byte_t *)place, (size_t)n },
                                              (rubraview_pal_rect_t){ b.x, b.y - 2.0 * dpi, b.width, b.height * 0.5 }, 10.0 * dpi, THEMED(TEXT, 0xC0F0F0F0u), RUBRAVIEW_TEXT_RIGHT);
    if (media) {   /* play / pause, left of the bar */
        rubraview_rect_t pr = rubraview_navbox_part_rect(nav, RUBRAVIEW_NAVBOX_PLAY);
        rubraview_pal_rect_t pb = { pr.x, pr.y, pr.width, pr.height };
        rubraview_pal_render_fill_rect(r, pb, over == RUBRAVIEW_NAVBOX_PLAY ? THEMED(HOVER, 0x50FFFFFFu) : COLOR_TILE_FILL, 4.0 * dpi);
        if (!rubraview_pal_render_draw_icon(r, app->media_paused ? 0xE768 : 0xE769, pb, pb.height * 0.5, COLOR_TEXT))
            rubraview_pal_render_draw_text(r, app->media_paused ? PROVEN_LIT(">") : PROVEN_LIT("||"), pb, pb.height * 0.55, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }

    if (media) {   /* R358: mute, then the volume's bar and its percent */
        bool muted = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("mute")) > 0.5;
        rubraview_rect_t mr = rubraview_navbox_part_rect(nav, RUBRAVIEW_NAVBOX_MUTE);
        rubraview_pal_rect_t mb = { mr.x, mr.y, mr.width, mr.height };
        rubraview_pal_render_fill_rect(r, mb, over == RUBRAVIEW_NAVBOX_MUTE ? THEMED(HOVER, 0x50FFFFFFu) : COLOR_TILE_FILL, 4.0 * dpi);
        rubraview_pal_render_stroke_rect(r, mb, COLOR_BOX_BORDER, 1.0, 4.0 * dpi);
        if (!rubraview_pal_render_draw_icon(r, muted ? 0xE74F : 0xE767, mb, mb.height * 0.5, COLOR_TEXT))
            rubraview_pal_render_draw_text(r, muted ? PROVEN_LIT("x") : PROVEN_LIT("))"), mb, mb.height * 0.5, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
        rubraview_rect_t vr = rubraview_navbox_part_rect(nav, RUBRAVIEW_NAVBOX_VOLUME);
        int pct = volume_percent(app);
        double vf = (muted ? 0.0 : pct) / 100.0;
        vf = vf < 0.0 ? 0.0 : vf > 1.0 ? 1.0 : vf;
        rubraview_pal_rect_t vt = { vr.x, vr.y + vr.height * 0.5 - 3.0 * dpi, vr.width, 6.0 * dpi };
        rubraview_pal_render_fill_rect(r, vt, THEMED(HOVER, 0x40FFFFFFu), 3.0 * dpi);
        rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ vt.x, vt.y, vt.width * vf, vt.height }, COLOR_TILE_CURRENT, 3.0 * dpi);
        double vk = 12.0 * dpi;
        rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ vt.x + vt.width * vf - vk * 0.5, vr.y + vr.height * 0.5 - vk * 0.5, vk, vk },
                                       over == RUBRAVIEW_NAVBOX_VOLUME || app->navbox_vol_drag ? THEMED(TEXT, 0xFFFFFFFFu) : THEMED(TEXT, 0xFFD8D8D8u), vk * 0.5);
        char pw[24];
        int pn = rubraview_fmt_cut(pw, sizeof pw, "{}%", PROVEN_ARG(pct));
        if (pn > 0) rubraview_pal_render_draw_text(r, (proven_u8str_view_t){ (const proven_byte_t *)pw, (size_t)pn },
                                                   (rubraview_pal_rect_t){ vr.x + vr.width, vr.y, nav->box.x + nav->box.width - vr.x - vr.width - nav->pad * 0.5, vr.height },
                                                   12.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_RIGHT);
    }

    /* the X */
    rubraview_rect_t xr = rubraview_navbox_part_rect(nav, RUBRAVIEW_NAVBOX_CLOSE);
    rubraview_pal_rect_t xb = { xr.x, xr.y, xr.width, xr.height };
    rubraview_pal_render_fill_rect(r, xb, over == RUBRAVIEW_NAVBOX_CLOSE ? COLOR_CLOSE_HOVER : COLOR_TILE_FILL, 4.0 * dpi);
    if (!rubraview_pal_render_draw_icon(r, 0xE8BB, xb, xb.height * 0.45, COLOR_TEXT))
        rubraview_pal_render_draw_text(r, PROVEN_LIT("X"), xb, xb.height * 0.6, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);

    /* RV-299: Copy and Move to the default folder, named when it is set */
    proven_u8str_view_t dd = rubraview_path_basename(foldercard_default_dir(app));
    for (int32_t k = 0; k < 2; ++k) {
        rubraview_navbox_part_t part = k ? RUBRAVIEW_NAVBOX_MOVE : RUBRAVIEW_NAVBOX_COPY;
        rubraview_rect_t pr = rubraview_navbox_part_rect(nav, part);
        rubraview_pal_rect_t pb = { pr.x, pr.y, pr.width, pr.height };
        rubraview_pal_render_fill_rect(r, pb, over == part ? THEMED(HOVER, 0x50FFFFFFu) : COLOR_TILE_FILL, 4.0 * dpi);
        rubraview_pal_render_stroke_rect(r, pb, COLOR_BOX_BORDER, 1.0, 4.0 * dpi);
        char words[200];
        int wn = dd.size ? rubraview_fmt_cut(words, sizeof words, k ? T("Move to {}") : T("Copy to {}"), PROVEN_ARG(dd))
                         : rubraview_fmt_cut(words, sizeof words, "{}", PROVEN_ARG(k ? T("Move to the default folder") : T("Copy to the default folder")));
        if (wn > 0) rubraview_pal_render_draw_text(r, (proven_u8str_view_t){ (const proven_byte_t *)words, (size_t)wn },
                                                   (rubraview_pal_rect_t){ pb.x + 6.0 * dpi, pb.y, pb.width - 12.0 * dpi, pb.height }, 12.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }

    {   /* RFC-0010 §5: Undo, as Z */
        rubraview_rect_t ur = rubraview_navbox_part_rect(nav, RUBRAVIEW_NAVBOX_UNDO);
        rubraview_pal_rect_t ub = { ur.x, ur.y, ur.width, ur.height };
        rubraview_pal_render_fill_rect(r, ub, over == RUBRAVIEW_NAVBOX_UNDO ? THEMED(HOVER, 0x50FFFFFFu) : COLOR_TILE_FILL, 4.0 * dpi);
        rubraview_pal_render_stroke_rect(r, ub, COLOR_BOX_BORDER, 1.0, 4.0 * dpi);
        if (!rubraview_pal_render_draw_icon(r, 0xE7A7, ub, ub.height * 0.5, COLOR_TEXT))
            rubraview_pal_render_draw_text(r, PROVEN_LIT("Z"), ub, ub.height * 0.5, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }

    /* the four pairs: left the one before, right the one after (whatever the reading direction) */
    static const uint32_t ICON[2][8] = { { 0xE76B, 0xE76C, 0xE72B, 0xE72A, 0xEB9E, 0xEB9D, 0xE892, 0xE893 },
                                         { 0, 0, 0, 0, 0xEB9E, 0xEB9D, 0xE892, 0xE893 } };   /* RV-285: 5 s and 5 % as signs */
    static const char *const SIGN[2][8] = { { "<", ">", "<-", "->", "|<", ">|", "[<", ">]" },
                                            { "-5s", "+5s", "-5%", "+5%", "<<", ">>", "|<", ">|" } };
    for (int32_t i = 0; i < 8; ++i) {
        rubraview_navbox_part_t part = (rubraview_navbox_part_t)(RUBRAVIEW_NAVBOX_PAGE_PREV + i);
        rubraview_rect_t pr = rubraview_navbox_part_rect(nav, part);
        rubraview_pal_rect_t pb = { pr.x, pr.y, pr.width, pr.height };
        rubraview_pal_render_fill_rect(r, pb, over == part ? THEMED(HOVER, 0x50FFFFFFu) : COLOR_TILE_FILL, 4.0 * dpi);
        rubraview_pal_render_stroke_rect(r, pb, COLOR_BOX_BORDER, 1.0, 4.0 * dpi);
        if (!ICON[media][i] || !rubraview_pal_render_draw_icon(r, ICON[media][i], pb, pb.height * 0.42, COLOR_TEXT))
            rubraview_pal_render_draw_text(r, cstr(SIGN[media][i]), pb, pb.height * (media ? 0.34 : 0.4), COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
        if (i % 2 == 0) {
            rubraview_rect_t next = rubraview_navbox_part_rect(nav, (rubraview_navbox_part_t)(part + 1));
            rubraview_pal_rect_t words = { pr.x - 6.0 * dpi, pr.y + pr.height + 2.0 * dpi, next.x + next.width - pr.x + 12.0 * dpi, nav->label_h };
            rubraview_pal_render_draw_text(r, cstr(rubraview_tr(rubraview_navbox_pair_caption(i / 2, media))), words, 11.0 * dpi,
                                           THEMED(TEXT, 0xB0F0F0F0u), RUBRAVIEW_TEXT_CENTER);
        }
    }
}
