/*
 * RV-369 (R404.3-R404.6, D-431): a song's words in a box of their own inside the window (core `lyricbox` for its
 * geometry). Moved by a drag on its edge, sized by its corner, its type sized by Ctrl+wheel or a pinch over it. A
 * click on its edge selects it and brings up its icon bar: type size, line spacing, font, bold, italic, outline,
 * shadow, the times beside the lines, Edit lyrics, earlier, later. A click on a line moves the song to it
 * (pointer.c, as before). Its look is Settings › Audio's `audio.lyrics_*`; its place layout.ini's [lyrics_box].
 */
#include "app.h"
#include "rubraview/lyricbox.h"

#define LB_PAD   10.0
#define LB_GRIP  16.0
#define LB_ICON  40.0
#define LB_GAP   4.0

static void setting_set(app_state_t *app, const char *key, double v) {
    rubraview_settings_set(&app->settings, PROVEN_LIT("audio"), cstr(key), v);
    settings_write_if_changed(app, false);
}

static bool on_song(const app_state_t *app) {
    return app->media && !app->media_info.has_video && app->music_lyrics.count > 0;
}

static double row_height(const app_state_t *app, double dpi) {
    double size = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_size"));
    if (!(size > 0.0)) size = 18.0;
    double spacing = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_spacing"));
    if (!(spacing > 0.0)) spacing = 160.0;
    return size * dpi * spacing / 100.0;
}

static rubraview_rect_t box_now(const app_state_t *app, double win_w, double win_h, double dpi) {
    return rubraview_lyricbox_rect(&app->lyricbox_share, win_w, win_h, row_height(app, dpi), 160.0 * dpi, 2.0 * LB_PAD * dpi + row_height(app, dpi));
}

/* ---- the sync (R404.5) ---- */

void lyrics_sync(app_state_t *app, double seconds, bool reset) {
    if (!on_song(app)) return;
    if (app->music_lyrics.untimed) { osd_say(app, TU8("these words have no times to move")); return; }
    double by = reset ? -app->lyrics_shift : seconds;
    app->lyrics_shift += by;
    if (fabs(app->lyrics_shift) < 1e-9) app->lyrics_shift = 0.0;
    app->music_lyrics.offset_seconds += by;
    char amount[32], line[96];
    double s = app->lyrics_shift;
    int an = rubraview_fmt(amount, sizeof amount, "{}{:.1} s", PROVEN_ARG(s > 0.0 ? "+" : s < 0.0 ? "-" : ""), PROVEN_ARG(fabs(s)));
    int n = s != 0.0 && an > 0 ? rubraview_fmt_cut(line, sizeof line, T("lyrics {}"), PROVEN_ARG(amount))
                               : rubraview_fmt_cut(line, sizeof line, "{}", PROVEN_ARG(T("lyrics at their own times")));
    if (n > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)n });
}

/* ---- the icon bar (R404.4) ---- */

static void icon_pressed(app_state_t *app, int icon) {
    switch (icon) {
        case RUBRAVIEW_LYRICBOX_SMALLER: setting_set(app, "lyrics_size", rubraview_lyricbox_zoom(rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_size")), -1.0, 1.0)); break;
        case RUBRAVIEW_LYRICBOX_LARGER:  setting_set(app, "lyrics_size", rubraview_lyricbox_zoom(rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_size")), +1.0, 1.0)); break;
        case RUBRAVIEW_LYRICBOX_TIGHTER: setting_set(app, "lyrics_spacing", rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_spacing")) - 10.0); break;
        case RUBRAVIEW_LYRICBOX_LOOSER:  setting_set(app, "lyrics_spacing", rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_spacing")) + 10.0); break;
        case RUBRAVIEW_LYRICBOX_FONT:    fontpick_show(app, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_font")); break;
        case RUBRAVIEW_LYRICBOX_BOLD:    setting_set(app, "lyrics_bold", rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_bold")) > 0.5 ? 0.0 : 1.0); break;
        case RUBRAVIEW_LYRICBOX_ITALIC:  setting_set(app, "lyrics_italic", rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_italic")) > 0.5 ? 0.0 : 1.0); break;
        case RUBRAVIEW_LYRICBOX_OUTLINE: setting_set(app, "lyrics_outline", rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_outline")) > 0.5 ? 0.0 : 1.0); break;
        case RUBRAVIEW_LYRICBOX_SHADOW:  setting_set(app, "lyrics_shadow", rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_shadow")) > 0.5 ? 0.0 : 1.0); break;
        case RUBRAVIEW_LYRICBOX_TIMES:   setting_set(app, "lyrics_times", (double)(((int)rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_times")) + 1) % 3)); break;
        case RUBRAVIEW_LYRICBOX_EDIT:    lyricsnet_edit(app); break;
        case RUBRAVIEW_LYRICBOX_EARLIER: lyrics_sync(app, -0.5, false); break;
        case RUBRAVIEW_LYRICBOX_LATER:   lyrics_sync(app, +0.5, false); break;
        default: break;
    }
}

static const char *icon_word(int icon) {
    static const char *const WORD[RUBRAVIEW_LYRICBOX_ICONS] = {
        "A\xE2\x88\x92", "A+", "\xE2\x89\xA1\xE2\x88\x92", "\xE2\x89\xA1+", "F", "B", "I", "O", "S", "0:00", "\xE2\x9C\x8E",
        "\xC2\xAB", "\xC2\xBB",
    };
    return icon >= 0 && icon < RUBRAVIEW_LYRICBOX_ICONS ? WORD[icon] : "";
}

static const char *icon_hint(int icon) {
    switch (icon) {
        case RUBRAVIEW_LYRICBOX_SMALLER: return N_("Smaller words");
        case RUBRAVIEW_LYRICBOX_LARGER:  return N_("Larger words");
        case RUBRAVIEW_LYRICBOX_TIGHTER: return N_("Lines closer");
        case RUBRAVIEW_LYRICBOX_LOOSER:  return N_("Lines further apart");
        case RUBRAVIEW_LYRICBOX_FONT:    return N_("Font...");
        case RUBRAVIEW_LYRICBOX_BOLD:    return N_("Bold");
        case RUBRAVIEW_LYRICBOX_ITALIC:  return N_("Italic");
        case RUBRAVIEW_LYRICBOX_OUTLINE: return N_("Outline");
        case RUBRAVIEW_LYRICBOX_SHADOW:  return N_("Shadow");
        case RUBRAVIEW_LYRICBOX_TIMES:   return N_("Times beside the lines: off, left, right");
        case RUBRAVIEW_LYRICBOX_EDIT:    return N_("Edit lyrics");
        case RUBRAVIEW_LYRICBOX_EARLIER: return N_("Lyrics earlier (U)");
        case RUBRAVIEW_LYRICBOX_LATER:   return N_("Lyrics later (Shift+U)");
        default: return "";
    }
}

static bool icon_lit(const app_state_t *app, int icon) {
    switch (icon) {
        case RUBRAVIEW_LYRICBOX_BOLD:    return rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_bold")) > 0.5;
        case RUBRAVIEW_LYRICBOX_ITALIC:  return rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_italic")) > 0.5;
        case RUBRAVIEW_LYRICBOX_OUTLINE: return rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_outline")) > 0.5;
        case RUBRAVIEW_LYRICBOX_SHADOW:  return rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_shadow")) > 0.5;
        case RUBRAVIEW_LYRICBOX_TIMES:   return (int)rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_times")) != 0;
        default: return false;
    }
}

/* ---- the pointer ---- */

bool lyricbox_press(app_state_t *app, double x, double y) {
    if (!on_song(app)) { app->lyricbox_selected = false; return false; }
    if (app->titlebar.shown && y < app->titlebar.height) return false;   /* the title bar's own */
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    if (app->lyricbox_selected) {
        for (int i = 0; i < RUBRAVIEW_LYRICBOX_ICONS; ++i) {
            if (rubraview_rect_contains(app->lyricbox_icons[i], x, y)) { icon_pressed(app, i); return true; }
        }
        if (rubraview_rect_contains(app->lyricbox_bar, x, y)) return true;
    }
    int32_t ww = 0, wh = 0;
    rubraview_pal_window_get_size(app->window, &ww, &wh);
    rubraview_rect_t box = box_now(app, (double)ww, (double)wh, dpi);
    rubraview_lyricbox_part_t part = rubraview_lyricbox_hit(box, x, y, LB_PAD * dpi, LB_GRIP * dpi);
    if (part == RUBRAVIEW_LYRICBOX_OUTSIDE || part == RUBRAVIEW_LYRICBOX_LINES) {
        if (part == RUBRAVIEW_LYRICBOX_OUTSIDE) app->lyricbox_selected = false;   /* the bar put away; the press goes on */
        return false;                                                              /* a line: the song moves to it (pointer.c) */
    }
    app->lyricbox_selected = true;
    app->lyricbox_drag = part == RUBRAVIEW_LYRICBOX_GRIP ? 2 : 1;
    app->lyricbox_grab_x = x;
    app->lyricbox_grab_y = y;
    app->lyricbox_grab_rect = box;
    return true;
}

bool lyricbox_motion(app_state_t *app, double x, double y) {
    if (!app->lyricbox_drag) return false;
    int32_t ww = 0, wh = 0;
    rubraview_pal_window_get_size(app->window, &ww, &wh);
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    rubraview_rect_t r = rubraview_lyricbox_drag(app->lyricbox_grab_rect, x - app->lyricbox_grab_x, y - app->lyricbox_grab_y,
                                                 app->lyricbox_drag == 2, (double)ww, (double)wh, 160.0 * dpi,
                                                 2.0 * LB_PAD * dpi + row_height(app, dpi));
    app->lyricbox_share = rubraview_lyricbox_share_of(r, (double)ww, (double)wh);
    app->pointer_x = x;
    app->pointer_y = y;
    return true;
}

bool lyricbox_release(app_state_t *app) {
    if (!app->lyricbox_drag) return false;
    app->lyricbox_drag = 0;
    return true;
}

/* R404.3: Ctrl+wheel over the box, a point a step. */
bool lyricbox_wheel(app_state_t *app, double x, double y, double delta) {
    if (!on_song(app)) return false;
    int32_t ww = 0, wh = 0;
    rubraview_pal_window_get_size(app->window, &ww, &wh);
    rubraview_rect_t box = box_now(app, (double)ww, (double)wh, rubraview_pal_window_dpi_scale(app->window));
    if (!rubraview_rect_contains(box, x, y)) return false;
    setting_set(app, "lyrics_size", rubraview_lyricbox_zoom(rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_size")), delta > 0.0 ? 1.0 : -1.0, 1.0));
    return true;
}

/* R404.3: a pinch over the box. */
bool lyricbox_pinch(app_state_t *app, double x, double y, double ratio) {
    if (!on_song(app)) return false;
    int32_t ww = 0, wh = 0;
    rubraview_pal_window_get_size(app->window, &ww, &wh);
    rubraview_rect_t box = box_now(app, (double)ww, (double)wh, rubraview_pal_window_dpi_scale(app->window));
    if (!rubraview_rect_contains(box, x, y)) return false;
    double size = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_size"));
    double next = rubraview_lyricbox_zoom(size, 0.0, ratio);
    if (fabs(next - size) >= 0.5) setting_set(app, "lyrics_size", round(next));   /* the setting is whole points */
    return true;
}

/* ---- drawing ---- */

static void words(rubraview_renderer_t *r, proven_u8str_view_t text, rubraview_pal_rect_t at, double size, uint32_t ink,
                  rubraview_text_align_t align, bool outline, bool shadow, double dpi) {
    if (shadow) {
        rubraview_pal_rect_t s = { at.x + 2.0 * dpi, at.y + 2.0 * dpi, at.width, at.height };
        rubraview_pal_render_draw_text(r, text, s, size, THEMED(PICTURE_GROUND, 0xA0000000u), align);
    }
    if (outline) {
        double o = fmax(1.0, 1.5 * dpi);
        static const double D[8][2] = { {-1,0},{1,0},{0,-1},{0,1},{-1,-1},{1,1},{-1,1},{1,-1} };
        for (int k = 0; k < 8; ++k)
            rubraview_pal_render_draw_text(r, text, (rubraview_pal_rect_t){ at.x + D[k][0] * o, at.y + D[k][1] * o, at.width, at.height }, size, THEMED(PICTURE_GROUND, 0xE0000000u), align);
    }
    rubraview_pal_render_draw_text(r, text, at, size, ink, align);
}

void draw_lyricbox(app_state_t *app, int32_t win_w, int32_t win_h) {
    for (size_t i = 0; i < 7; ++i) app->lyric_row_index[i] = -1;
    if (!on_song(app)) { app->lyricbox_selected = false; return; }
    rubraview_renderer_t *r = app->renderer;
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    const rubraview_lyrics_t *lyrics = &app->music_lyrics;
    double size = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_size"));
    if (!(size > 0.0)) size = 18.0;
    size *= dpi;
    double row_h = row_height(app, dpi), pad = LB_PAD * dpi;
    rubraview_rect_t box = box_now(app, (double)win_w, (double)win_h, dpi);
    rubraview_pal_rect_t band = { box.x, box.y, box.width, box.height };
    rubraview_pal_render_fill_rect(r, band, THEMED(PICTURE_GROUND, 0x80101010u), 6.0 * dpi);
    if (app->lyricbox_selected) {
        rubraview_pal_render_stroke_rect(r, band, (COLOR_TILE_CURRENT & 0x00FFFFFFu) | 0xFF000000u, 2.0 * dpi, 6.0 * dpi);
        for (int k = 1; k <= 3; ++k) {   /* the grip: three strokes in the corner */
            double o = (double)k * 4.0 * dpi;
            rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ band.x + band.width - o - 2.0 * dpi, band.y + band.height - 4.0 * dpi, 2.0 * dpi, 2.0 * dpi }, COLOR_TEXT, 0.0);
            rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ band.x + band.width - 4.0 * dpi, band.y + band.height - o - 2.0 * dpi, 2.0 * dpi, 2.0 * dpi }, COLOR_TEXT, 0.0);
        }
    }
    /* the face: the setting's, with Bold and Italic over it */
    rubraview_font_spec_t face = rubraview_font_spec_parse(rubraview_settings_get_text(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_font")));
    int32_t weight = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_bold")) > 0.5 ? 700 : face.weight;
    bool italic = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_italic")) > 0.5 || face.italic;
    rubraview_pal_render_set_text_font(r, face.family, weight, italic);
    bool outline = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_outline")) > 0.5, shadow = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_shadow")) > 0.5;
    int times = (int)rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_times"));   /* 0 off, 1 left, 2 right */

    int32_t now = lyrics->untimed ? rubraview_lyrics_untimed_index(lyrics, app->media_position, app->media_info.duration_seconds)
                                  : rubraview_lyrics_index_at(lyrics, app->media_position);
    int32_t rows = rubraview_lyricbox_rows(box.height, row_h, pad);
    int32_t half = rows / 2;
    double top = box.y + (box.height - (double)rows * row_h) * 0.5;
    double time_w = 0.0;
    if (times && !lyrics->untimed) {
        (void)rubraview_pal_render_measure_text(r, PROVEN_LIT("00:00"), size * 0.7, &time_w);
        time_w += 12.0 * dpi;
    }
    rubraview_pal_render_push_clip(r, band);
    for (int32_t k = -half; k <= half; ++k) {
        int32_t index = (now < 0 ? 0 : now) + k;
        if (now < 0 && k < 0) continue;
        if (index < 0 || (size_t)index >= lyrics->count) continue;
        proven_u8str_view_t text = lyrics->lines[index].text;
        rubraview_pal_rect_t row = { band.x + pad, top + (double)(k + half) * row_h, band.width - 2.0 * pad, row_h };
        bool current = index == now && !lyrics->untimed;
        rubraview_pal_rect_t text_at = row;
        if (time_w > 0.0) {
            double t = rubraview_lyrics_time_of(lyrics, index);
            char clock[16];
            int cn = t >= 0.0 ? rubraview_fmt_cut(clock, sizeof clock, "{}:{:02}", PROVEN_ARG((int)(t / 60.0)), PROVEN_ARG((int)t % 60)) : 0;
            rubraview_pal_rect_t tr = times == 1 ? (rubraview_pal_rect_t){ row.x, row.y, time_w, row.height }
                                                 : (rubraview_pal_rect_t){ row.x + row.width - time_w, row.y, time_w, row.height };
            if (cn > 0) rubraview_pal_render_draw_text(r, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)clock, .size = (size_t)cn }, tr,
                                                       size * 0.7, current ? THEMED(ON_PICTURE, 0xD0F0F0F0u) : THEMED(ON_PICTURE, 0x70F0F0F0u), times == 1 ? RUBRAVIEW_TEXT_LEFT : RUBRAVIEW_TEXT_RIGHT);
            text_at.width -= time_w;
            if (times == 1) text_at.x += time_w;
        }
        words(r, text.size > 0 ? text : PROVEN_LIT("\xE2\x99\xAA"), text_at, current ? size * 1.1 : size * 0.85,
              current ? COLOR_TEXT : THEMED(ON_PICTURE, 0x90F0F0F0u), RUBRAVIEW_TEXT_CENTER, outline, shadow, dpi);
        if (k + 3 >= 0 && k + 3 < 7) {   /* pointer.c's lines (the middle seven): a click moves the song */
            app->lyric_row_index[k + 3] = index;
            app->lyric_row_rect[k + 3] = (rubraview_rect_t){ row.x, row.y, row.width, row.height };
        }
    }
    rubraview_pal_render_pop_clip(r);
    rubraview_pal_render_set_text_family(r, PROVEN_LIT(""));   /* the program's face again */
}

/* The icon bar, drawn with the pop-ups: over the page and its cover. */
void draw_lyricbox_bar(app_state_t *app, int32_t win_w, int32_t win_h) {
    if (!on_song(app) || !app->lyricbox_selected) { app->lyricbox_bar = (rubraview_rect_t){0}; return; }
    rubraview_renderer_t *r = app->renderer;
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    rubraview_rect_t box = box_now(app, (double)win_w, (double)win_h, dpi);
    rubraview_rect_t icons[RUBRAVIEW_LYRICBOX_ICONS];
    double under = app->titlebar.height > 0.0 ? app->titlebar.height : 36.0 * dpi;   /* the title bar comes over the top */
    app->lyricbox_bar = rubraview_lyricbox_bar(box, under, (double)win_w, (double)win_h, RUBRAVIEW_LYRICBOX_ICONS, LB_ICON * dpi, LB_GAP * dpi, icons);
    rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ app->lyricbox_bar.x, app->lyricbox_bar.y, app->lyricbox_bar.width, app->lyricbox_bar.height },
                                   COLOR_BOX_FILL, 6.0 * dpi);
    int over = -1;
    for (int i = 0; i < RUBRAVIEW_LYRICBOX_ICONS; ++i) {
        app->lyricbox_icons[i] = icons[i];
        rubraview_pal_rect_t b = { icons[i].x, icons[i].y, icons[i].width, icons[i].height };
        bool hover = rubraview_rect_contains(icons[i], app->pointer_x, app->pointer_y);
        if (hover) over = i;
        rubraview_pal_render_fill_rect(r, b, icon_lit(app, i) ? THEMED(PICTURE_GROUND, 0xFF2F6FC8u) : hover ? THEMED(ON_PICTURE, 0x50FFFFFFu) : COLOR_TILE_FILL, 4.0 * dpi);
        const char *w = i == RUBRAVIEW_LYRICBOX_TIMES ? ((int)rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("lyrics_times")) == 2 ? "0:00\xE2\x96\xB8" : "\xE2\x97\x82" "0:00") : icon_word(i);
        rubraview_pal_render_draw_text(r, cstr(w), b, (i == RUBRAVIEW_LYRICBOX_TIMES ? 11.0 : 15.0) * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
    if (over >= 0) {   /* what the icon under the pointer does */
        proven_u8str_view_t hint = cstr(rubraview_tr(icon_hint(over)));
        double hw = 0.0;
        (void)rubraview_pal_render_measure_text(r, hint, 12.0 * dpi, &hw);
        rubraview_pal_rect_t hr = { fmin(fmax(0.0, icons[over].x), fmax(0.0, (double)win_w - hw - 16.0 * dpi)),
                                    app->lyricbox_bar.y + app->lyricbox_bar.height + 26.0 * dpi <= (double)win_h
                                        ? app->lyricbox_bar.y + app->lyricbox_bar.height + 2.0 * dpi
                                        : fmax(0.0, app->lyricbox_bar.y - 24.0 * dpi), hw + 16.0 * dpi, 22.0 * dpi };
        rubraview_pal_render_fill_rect(r, hr, THEMED(PICTURE_GROUND, 0xF0202326u), 4.0 * dpi);
        rubraview_pal_render_draw_text(r, hint, hr, 12.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
}

uint64_t lyricbox_signature(const app_state_t *app) {
    if (!on_song(app)) return 0;
    uint64_t parts[] = { (uint64_t)app->lyricbox_selected, (uint64_t)app->lyricbox_drag,
                         (uint64_t)(int64_t)(app->lyricbox_share.left * 10000.0), (uint64_t)(int64_t)(app->lyricbox_share.top * 10000.0),
                         (uint64_t)(int64_t)(app->lyricbox_share.width * 10000.0), (uint64_t)(int64_t)(app->lyricbox_share.height * 10000.0),
                         (uint64_t)(int64_t)(app->lyrics_shift * 1000.0), (uint64_t)(int64_t)app->pointer_x, (uint64_t)(int64_t)app->pointer_y };
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < sizeof parts / sizeof *parts; ++i) h = (h ^ parts[i]) * 1099511628211ull;
    return h;
}
