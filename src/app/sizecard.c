/*
 * RV-367 (R403, D-430; owner, 2026-12-03: "최대화 또는 창으로 버튼을 우클릭하면 창 크기 프리셋 화면이 나와서, 사용자가 새로 창의
 * 크기와 위치(둘 중에 하나만 적용도 가능)를 프리셋대로 선택하여 변경 가능하고, 프리셋을 새로 추가나 삭제할 수도 ... 이 선택은 메인
 * 윈도우 안에서 위젯으로"): the window-size card.
 *
 * A right press on the title bar's Maximise / Restore opens it over the window: an input card (R296) moved by its
 * title and sized by its edges. At its top, how a preset is applied (general.window_size_mode): size and place,
 * size only, place only. Then the presets as tiles: the screen's work area in miniature, in its shape, with the
 * window drawn where the preset would put it in that mode, and its numbers under it; a preset larger than the work
 * area dimmed. A tap applies one; the card stays, so another can be tried. At its foot: Add this window, Delete (a
 * mode: each tile shows an x), Defaults. The presets are windowsizes.ini's, read when the card opens.
 */
#include "app.h"
#include "rubraview/winsizes.h"

enum { SC_MODES = 3, SC_FOOT = 3 };

static struct {
    rubraview_card_t card;
    rubraview_winsizes_t sizes;
    bool deleting;
    int sel;                         /* the tile the arrows lit; -1 none */
    double scroll;                   /* the tiles' rows scrolled, in pixels */
    double view_h;                   /* the height the tiles are shown in */
    double content_h;                /* all the tiles' rows */
    size_t columns;
    rubraview_pal_rect_t close, modes[SC_MODES], foot[SC_FOOT], grid_view, tiles[RUBRAVIEW_WINSIZES_MAX];
} S = { .sel = -1 };

static proven_u8str_view_t sizes_path(app_state_t *app) {
    /* beside favorites.ini (R403.7): its folder, this name */
    proven_u8str_view_t fav = app->favorites_path;
    size_t cut = fav.size;
    while (cut > 0 && fav.ptr[cut - 1] != '\\' && fav.ptr[cut - 1] != '/') cut--;
    if (cut == 0) return PROVEN_LIT("");
    static char buf[1024];
    proven_u8str_view_t name = PROVEN_LIT("windowsizes.ini");
    if (cut + name.size >= sizeof buf) return PROVEN_LIT("");
    proven_sys_mem_copy(buf, fav.ptr, cut);
    proven_sys_mem_copy(buf + cut, name.ptr, name.size);
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buf, .size = cut + name.size };
}

static void sizes_read(app_state_t *app) {
    proven_u8str_view_t path = sizes_path(app);
    rubraview_fs_entry_t st;
    rubraview_scratch_t sc;
    proven_arena_t *sa = scratch_begin(app, &sc, 256u * 1024u);
    if (path.size == 0 || !sa || !rubraview_pal_fs_stat(sa, path, &st)) {
        S.sizes = rubraview_winsizes_defaults();   /* no file yet: the nine (R403.7) */
    } else {
        S.sizes = rubraview_winsizes_parse(sa, rubraview_pal_fs_read_file(sa, path, 64u * 1024u));
    }
    if (sa) scratch_end(app, &sc);
}

static void sizes_write(app_state_t *app) {
    proven_u8str_view_t path = sizes_path(app);
    rubraview_scratch_t sc;
    proven_arena_t *sa = scratch_begin(app, &sc, 64u * 1024u);
    bool ok = path.size > 0 && sa && rubraview_pal_fs_write_file_atomic(path, rubraview_winsizes_serialize(sa, &S.sizes));
    if (sa) scratch_end(app, &sc);
    if (!ok) osd_say(app, TU8("could not write windowsizes.ini"));
}

/* general.window_size_mode is a choice: kept as its place in both | size | place, the order of the modes. */
static rubraview_winsize_mode_t mode_of(const app_state_t *app) {
    int m = (int)rubraview_settings_get(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("window_size_mode"));
    return m == 1 ? RUBRAVIEW_WINSIZE_SIZE : m == 2 ? RUBRAVIEW_WINSIZE_PLACE : RUBRAVIEW_WINSIZE_BOTH;
}

static void mode_set(app_state_t *app, int mode) {
    rubraview_settings_set(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("window_size_mode"), (double)mode);
    settings_write_if_changed(app, false);
}

/* The work area and the window, as they are now. */
static bool where_now(app_state_t *app, rubraview_irect_t *work, rubraview_irect_t *win) {
    int32_t x = 0, y = 0, w = 0, h = 0;
    if (!rubraview_pal_window_work_area(app->window, &x, &y, &w, &h)) return false;
    *work = (rubraview_irect_t){ x, y, w, h };
    if (!rubraview_pal_window_get_frame(app->window, &x, &y, &w, &h)) return false;
    *win = (rubraview_irect_t){ x, y, w, h };
    return true;
}

bool sizecard_open(const app_state_t *app) {
    (void)app;
    return S.card.open;
}

void sizecard_close(app_state_t *app) {
    (void)app;
    rubraview_card_close(&S.card);
    S.deleting = false;
}

void sizecard_show(app_state_t *app) {
    if (app->rename_active) rename_end(app);
    if (foldercard_open(app)) foldercard_close(app);
    sizes_read(app);
    int32_t ww = 0, wh = 0;
    rubraview_pal_window_get_size(app->window, &ww, &wh);
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    S.card.min_width = 280.0 * dpi;
    S.card.min_height = 240.0 * dpi;
    S.card.margin = 8.0 * dpi;
    S.card.title_height = 34.0 * dpi;
    S.card.edge = 6.0 * dpi;
    rubraview_card_open(&S.card, (double)ww, (double)wh, fmin(600.0 * dpi, (double)ww - 16.0 * dpi), fmin(460.0 * dpi, (double)wh - 16.0 * dpi), 0.35, NULL);
    S.deleting = false;
    S.scroll = 0.0;
    if (S.sel >= (int)S.sizes.count) S.sel = -1;
}

/* R403.1: a right press on Maximise / Restore. True when it was one. */
bool sizecard_titlebar_press(app_state_t *app, double x, double y) {
    if (!app->titlebar.shown) return false;
    int32_t ww = 0, wh = 0;
    rubraview_pal_window_get_size(app->window, &ww, &wh);
    if (rubraview_titlebar_hit(&app->titlebar, x, y, (double)ww) != RUBRAVIEW_TITLEBAR_MAXIMIZE) return false;
    if (S.card.open) sizecard_close(app); else sizecard_show(app);
    return true;
}

static void apply(app_state_t *app, size_t index) {
    if (index >= S.sizes.count) return;
    rubraview_irect_t work, win, to;
    if (rubraview_pal_window_is_fullscreen(app->window)) rubraview_pal_window_set_fullscreen(app->window, false);   /* R403.2 */
    if (rubraview_pal_window_is_maximized(app->window)) rubraview_pal_window_toggle_maximize(app->window);
    if (!where_now(app, &work, &win)) return;
    if (!rubraview_winsize_target(&S.sizes.items[index], mode_of(app), work, win, &to)) {
        osd_say(app, TU8("larger than this screen"));
        return;
    }
    rubraview_pal_window_set_frame(app->window, to.x, to.y, to.width, to.height);
}

static void add_this(app_state_t *app) {
    rubraview_irect_t work, win;
    if (!where_now(app, &work, &win)) return;
    if (rubraview_pal_window_is_maximized(app->window) || rubraview_pal_window_is_fullscreen(app->window)) {
        osd_say(app, TU8("make it a window first"));
        return;
    }
    rubraview_winsize_t one = rubraview_winsize_of(work, win);
    if (S.sizes.count >= RUBRAVIEW_WINSIZES_MAX) { osd_say(app, TU8("32 presets at most: delete one first")); return; }
    if (!rubraview_winsizes_add(&S.sizes, one)) { osd_say(app, TU8("this window is a preset already")); return; }
    sizes_write(app);
    S.sel = (int)S.sizes.count - 1;
}

static void remove_at(app_state_t *app, size_t index) {
    if (!rubraview_winsizes_remove(&S.sizes, index)) return;
    sizes_write(app);
    if (S.sel >= (int)S.sizes.count) S.sel = (int)S.sizes.count - 1;
}

static void defaults(app_state_t *app) {
    S.sizes = rubraview_winsizes_defaults();
    S.deleting = false;
    sizes_write(app);
}

uint64_t sizecard_signature(const app_state_t *app) {
    if (!S.card.open) return 0;
    uint64_t h = 1469598103934665603ull;
    int32_t fx = 0, fy = 0, fw = 0, fh = 0;
    (void)rubraview_pal_window_get_frame(app->window, &fx, &fy, &fw, &fh);   /* the miniatures follow the window */
    uint64_t parts[] = { (uint64_t)S.sel, (uint64_t)S.deleting, (uint64_t)S.sizes.count, (uint64_t)(int64_t)S.scroll,
                         (uint64_t)(int64_t)S.card.rect.x, (uint64_t)(int64_t)S.card.rect.y, (uint64_t)(int64_t)S.card.rect.width,
                         (uint64_t)(int64_t)S.card.rect.height, (uint64_t)mode_of(app), (uint64_t)(int64_t)fx, (uint64_t)(int64_t)fy,
                         (uint64_t)(int64_t)fw, (uint64_t)(int64_t)fh, (uint64_t)(int64_t)app->pointer_x, (uint64_t)(int64_t)app->pointer_y };
    for (size_t i = 0; i < sizeof parts / sizeof *parts; ++i) h = (h ^ parts[i]) * 1099511628211ull;
    for (size_t i = 0; i < S.sizes.count; ++i) h = (h ^ (uint64_t)S.sizes.items[i].width ^ ((uint64_t)S.sizes.items[i].height << 20)) * 1099511628211ull;
    return h;
}

static void scroll_by(double dy) {
    double most = fmax(0.0, S.content_h - S.view_h);
    S.scroll = fmin(most, fmax(0.0, S.scroll + dy));
}

/* Keep the lit tile in sight. */
static void show_sel(void) {
    if (S.sel < 0 || S.sel >= (int)S.sizes.count) return;
    rubraview_pal_rect_t t = S.tiles[S.sel];
    double top = S.grid_view.y, bottom = S.grid_view.y + S.grid_view.height;
    if (t.y < top) S.scroll -= top - t.y;
    else if (t.y + t.height > bottom) S.scroll += t.y + t.height - bottom;
    scroll_by(0.0);
}

static void tile_pressed(app_state_t *app, size_t i) {
    S.sel = (int)i;
    if (S.deleting) remove_at(app, i);
    else apply(app, i);
}

bool sizecard_press(app_state_t *app, double x, double y) {
    if (!S.card.open) return false;
    if (pal_rect_has(S.close, x, y)) { sizecard_close(app); return true; }
    for (int m = 0; m < SC_MODES; ++m) if (pal_rect_has(S.modes[m], x, y)) { mode_set(app, m); return true; }
    if (pal_rect_has(S.foot[0], x, y)) { add_this(app); return true; }
    if (pal_rect_has(S.foot[1], x, y)) { S.deleting = !S.deleting; return true; }
    if (pal_rect_has(S.foot[2], x, y)) { defaults(app); return true; }
    if (pal_rect_has(S.grid_view, x, y)) {
        for (size_t i = 0; i < S.sizes.count; ++i) if (pal_rect_has(S.tiles[i], x, y)) { tile_pressed(app, i); return true; }
        return true;
    }
    if (rubraview_card_press(&S.card, x, y)) return true;   /* the title or an edge: moved or sized */
    if (rubraview_card_hit(&S.card, x, y) == RUBRAVIEW_CARD_OUTSIDE) sizecard_close(app);   /* R403.1: a press outside */
    return true;
}

bool sizecard_motion(app_state_t *app, double x, double y) {
    if (!S.card.open || !S.card.drag) return false;
    int32_t ww = 0, wh = 0;
    rubraview_pal_window_get_size(app->window, &ww, &wh);
    (void)rubraview_card_motion(&S.card, x, y, (double)ww, (double)wh);
    return true;
}

bool sizecard_release(app_state_t *app) {
    (void)app;
    return S.card.open && rubraview_card_release(&S.card);
}

bool sizecard_wheel(app_state_t *app, double x, double y, double delta) {
    if (!S.card.open || !pal_rect_has(S.grid_view, x, y)) return false;
    scroll_by(-delta * 60.0 * rubraview_pal_window_dpi_scale(app->window));
    return true;
}

/* R403.6: the arrows between the tiles, Enter applies, Delete removes, Esc closes. */
bool sizecard_key(app_state_t *app, rubraview_key_combo_t combo) {
    if (!S.card.open) return false;
    int n = (int)S.sizes.count, cols = S.columns > 0 ? (int)S.columns : 1;
    if (key_is(combo, "Escape")) {
        if (S.deleting) S.deleting = false; else sizecard_close(app);
        return true;
    }
    if (n == 0) return true;
    int at = S.sel < 0 ? -1 : S.sel;
    if (key_is(combo, "Left"))       at = at <= 0 ? 0 : at - 1;
    else if (key_is(combo, "Right")) at = at < 0 ? 0 : (at + 1 < n ? at + 1 : at);
    else if (key_is(combo, "Up"))    at = at < 0 ? 0 : (at - cols >= 0 ? at - cols : at);
    else if (key_is(combo, "Down"))  at = at < 0 ? 0 : (at + cols < n ? at + cols : at);
    else if (key_is(combo, "Enter") && at >= 0) { apply(app, (size_t)at); return true; }
    else if (key_is(combo, "Delete") && at >= 0) { remove_at(app, (size_t)at); return true; }
    else return true;   /* the card has the keys while it is open */
    S.sel = at;
    show_sel();
    return true;
}

static void button(rubraview_renderer_t *r, rubraview_pal_rect_t b, proven_u8str_view_t word, bool on, bool over, double dpi) {
    rubraview_pal_render_fill_rect(r, b, on ? THEMED(ACCENT, 0xFF2F6FC8u) : over ? THEMED(HOVER, 0x50FFFFFFu) : THEMED(SURFACE_RAISED, 0xFF2A2F36u), 4.0 * dpi);
    double size = 13.0 * dpi, tw = 0.0;
    if (rubraview_pal_render_measure_text(r, word, size, &tw) && tw > b.width - 8.0 * dpi) size = fmax(9.0 * dpi, size * (b.width - 8.0 * dpi) / tw);
    rubraview_pal_render_draw_text(r, word, b, size, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
}

void draw_sizecard(app_state_t *app, double win_w, double win_h, double dpi) {
    if (!S.card.open) return;
    rubraview_renderer_t *r = app->renderer;
    rubraview_card_fit(&S.card, win_w, win_h, 280.0 * dpi, 240.0 * dpi);
    rubraview_pal_rect_t c = { S.card.rect.x, S.card.rect.y, S.card.rect.width, S.card.rect.height };
    rubraview_pal_render_fill_rect(r, c, THEMED(SURFACE_RAISED, 0xF6202326u), 6.0 * dpi);
    rubraview_pal_render_stroke_rect(r, c, COLOR_BOX_BORDER, 1.0, 6.0 * dpi);
    double pad = 12.0 * dpi, x = c.x + pad, inner = c.width - 2.0 * pad, y = c.y;
    double px = app->pointer_x, py = app->pointer_y;
    /* the title band: a drag moves the card */
    rubraview_pal_render_draw_text(r, TU8("Window size"), (rubraview_pal_rect_t){ x, y, inner - 40.0 * dpi, S.card.title_height },
                                   15.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    S.close = (rubraview_pal_rect_t){ c.x + c.width - pad - 30.0 * dpi, y + 2.0 * dpi, 30.0 * dpi, 30.0 * dpi };
    if (pal_rect_has(S.close, px, py)) rubraview_pal_render_fill_rect(r, S.close, THEMED(HOVER, 0x40FFFFFFu), 4.0 * dpi);
    rubraview_pal_render_draw_text(r, PROVEN_LIT("\xC3\x97"), S.close, 17.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    y += S.card.title_height;
    /* R403.2: how a preset is applied */
    double row_h = 40.0 * dpi, gap = 6.0 * dpi, mw = (inner - gap * (SC_MODES - 1)) / SC_MODES;
    static const char *const MODE_LABEL[SC_MODES] = { N_("Size and place"), N_("Size only"), N_("Place only") };
    rubraview_winsize_mode_t mode = mode_of(app);
    for (int m = 0; m < SC_MODES; ++m) {
        S.modes[m] = (rubraview_pal_rect_t){ x + (double)m * (mw + gap), y, mw, row_h };
        button(r, S.modes[m], cstr(rubraview_tr(MODE_LABEL[m])), (int)mode == m, pal_rect_has(S.modes[m], px, py), dpi);
    }
    y += row_h + 8.0 * dpi;
    /* the foot: Add this window, Delete, Defaults */
    double foot_y = c.y + c.height - pad - row_h;
    static const char *const FOOT_LABEL[SC_FOOT] = { N_("+ Add this window"), N_("Delete"), N_("Defaults") };
    double fw = (inner - gap * (SC_FOOT - 1)) / SC_FOOT;
    for (int f = 0; f < SC_FOOT; ++f) {
        S.foot[f] = (rubraview_pal_rect_t){ x + (double)f * (fw + gap), foot_y, fw, row_h };
        proven_u8str_view_t word = f == 1 && S.deleting ? TU8("Done") : cstr(rubraview_tr(FOOT_LABEL[f]));
        button(r, S.foot[f], word, f == 1 && S.deleting, pal_rect_has(S.foot[f], px, py), dpi);
    }
    /* R403.3: the tiles, scrolled between the modes and the foot */
    S.grid_view = (rubraview_pal_rect_t){ x, y, inner, fmax(0.0, foot_y - 8.0 * dpi - y) };
    S.view_h = S.grid_view.height;
    rubraview_irect_t work = { 0, 0, 1920, 1040 }, win = { 0, 0, 1280, 720 };
    bool known = where_now(app, &work, &win);
    double aspect = known && work.height > 0 ? (double)work.width / (double)work.height : 16.0 / 9.0;
    double label_h = 20.0 * dpi, tgap = 8.0 * dpi;
    rubraview_winsizes_grid_t g = rubraview_winsizes_grid_fit(S.sizes.count, inner, S.grid_view.height, aspect, 44.0 * dpi, 2.0, label_h, tgap);
    S.columns = g.columns;
    S.content_h = g.content_height;
    scroll_by(0.0);
    double gx = x + fmax(0.0, (inner - ((double)g.columns * g.tile_width + (double)(g.columns > 0 ? g.columns - 1 : 0) * tgap)) * 0.5);
    rubraview_pal_render_push_clip(r, S.grid_view);
    for (size_t i = 0; i < S.sizes.count; ++i) {
        rubraview_rect_t t = rubraview_winsizes_tile(&g, i, gx, y - S.scroll);
        S.tiles[i] = (rubraview_pal_rect_t){ t.x, t.y, t.width, t.height };
        if (t.y + t.height < S.grid_view.y || t.y > S.grid_view.y + S.grid_view.height) continue;
        const rubraview_winsize_t *p = &S.sizes.items[i];
        rubraview_irect_t to = win;
        bool fits = known && rubraview_winsize_target(p, mode, work, win, &to);
        bool over = pal_rect_has(S.tiles[i], px, py) && pal_rect_has(S.grid_view, px, py);
        rubraview_pal_rect_t pic = { t.x, t.y, t.width, g.picture_height };
        uint32_t screen = fits ? THEMED(SURFACE_SUNKEN, 0xFF15181Cu) : THEMED(SURFACE, 0x80151820u);
        rubraview_pal_render_fill_rect(r, pic, screen, 3.0 * dpi);
        rubraview_pal_render_stroke_rect(r, pic, (int)i == S.sel ? THEMED(ACCENT, 0xFF3E8BF0u) : over ? THEMED(HOVER, 0xA0FFFFFFu) : THEMED(HOVER, 0x50FFFFFFu),
                                         (int)i == S.sel ? 2.0 * dpi : 1.0, 3.0 * dpi);
        if (fits) {
            rubraview_rect_t m = rubraview_winsizes_miniature((rubraview_rect_t){ pic.x + 2.0, pic.y + 2.0, pic.width - 4.0, pic.height - 4.0 }, work, to);
            rubraview_pal_rect_t mr = { m.x, m.y, m.width, m.height };
            rubraview_pal_render_fill_rect(r, mr, THEMED(ACCENT, 0xC03E8BF0u), 1.0);
            rubraview_pal_render_stroke_rect(r, mr, THEMED(ACCENT, 0xFFBFD8FFu), 1.0, 1.0);
        }
        char label[32];
        int ln = rubraview_fmt_cut(label, sizeof label, "{} \xC3\x97 {}", PROVEN_ARG(p->width), PROVEN_ARG(p->height));
        if (ln > 0) rubraview_pal_render_draw_text(r, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)label, .size = (size_t)ln },
                                                   (rubraview_pal_rect_t){ t.x, t.y + g.picture_height, t.width, label_h }, 12.0 * dpi,
                                                   fits ? COLOR_TEXT : THEMED(TEXT, 0x70F0F0F0u), RUBRAVIEW_TEXT_CENTER);
        if (S.deleting) {   /* R403.5: an x on each tile */
            rubraview_pal_rect_t xb = { pic.x + pic.width - 20.0 * dpi, pic.y, 20.0 * dpi, 20.0 * dpi };
            rubraview_pal_render_fill_rect(r, xb, THEMED(DANGER, 0xE0C03030u), 3.0 * dpi);
            rubraview_pal_render_draw_text(r, PROVEN_LIT("\xC3\x97"), xb, 13.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
        }
    }
    rubraview_pal_render_pop_clip(r);
    if (S.sizes.count == 0)
        rubraview_pal_render_draw_text(r, TU8("No presets: + Add this window, or Defaults"), S.grid_view, 13.0 * dpi, THEMED(TEXT, 0xC0F0F0F0u), RUBRAVIEW_TEXT_CENTER);
}
