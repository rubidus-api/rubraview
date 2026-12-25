/*
 * RV-331 (RFC-0011 A2, D-417, R380; owner 2026-11-28: "색상 선택기를 플로팅 툴바의 아이콘으로 넣습니다. 이 아이콘을
 * 선택하면 화면 또는 확대화면에서 해당 색을 추출할 수 있습니다. 동영상에도 쓸 수 있으며 당연히 확대모드에서도
 * 동작합니다. 여러 색 지정 방식으로 다 표현하고, 각각에 대해 따로 복사하거나 드래그 할 수 있으며, oklch 방식도
 * 지원바랍니다."): the colour picker. On, the card at the window's top right shows the pixels round the pointer,
 * magnified, as the screen shows them (a picture zoomed or not, a film playing); a click takes the colour under the
 * pointer; each of its forms (HEX, RGB, HSL, HSV, OKLCH) is copied by a click on its row or dragged to another program.
 */
#include "app.h"
#include "rubraview/colourpick.h"

#define CPICK_SIDE 11   /* the pixels seen round the pointer, a side */

static double cpick_dpi(const app_state_t *app) { return rubraview_pal_window_dpi_scale(app->window); }

/* The card's place and its rows' (window pixels). */
static rubraview_pal_rect_t cpick_card(const app_state_t *app, rubraview_pal_rect_t rows[RUBRAVIEW_COLOUR_FORMS]) {
    double d = cpick_dpi(app);
    int32_t ww = 0, wh = 0;
    rubraview_pal_window_get_size(app->window, &ww, &wh);
    double w = 300.0 * d, row_h = 30.0 * d, pad = 10.0 * d, head = 40.0 * d, loupe = CPICK_SIDE * 9.0 * d;
    double h = head + loupe + pad + RUBRAVIEW_COLOUR_FORMS * row_h + 30.0 * d;
    rubraview_pal_rect_t card = { (double)ww - w - 16.0 * d, 48.0 * d, w, h };
    if (card.x < 0.0) card.x = 0.0;
    if (rows)
        for (int i = 0; i < RUBRAVIEW_COLOUR_FORMS; ++i)
            rows[i] = (rubraview_pal_rect_t){ card.x + pad, card.y + head + loupe + pad + i * row_h, w - 2.0 * pad, row_h - 4.0 * d };
    return card;
}

static bool in_rect(rubraview_pal_rect_t r, double x, double y) { return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height; }

/* The screen round (x, y) seen again; the colour there when nothing is taken yet. */
static void cpick_sample(app_state_t *app, double x, double y) {
    app->cpick.seen = rubraview_pal_window_screen_pixels(app->window, (int32_t)lround(x), (int32_t)lround(y), CPICK_SIDE, app->cpick.block);
    if (app->cpick.seen) app->cpick.live = app->cpick.block[(CPICK_SIDE / 2) * CPICK_SIDE + CPICK_SIDE / 2];
}

void cpick_toggle(app_state_t *app) {
    app->cpick.on = !app->cpick.on;
    app->cpick.held = false;
    app->cpick.row_down = -1;
    rubraview_pal_window_set_cursor_shape(app->window, app->cpick.on ? RUBRAVIEW_CURSOR_CROSS : RUBRAVIEW_CURSOR_ARROW);
    if (app->cpick.on) {
        cpick_sample(app, app->pointer_x, app->pointer_y);
        osd_say(app, TU8("Colour picker: click to take a colour; a row copies, or drag it out; Esc leaves"));
    }
}

bool cpick_escape(app_state_t *app) {
    if (!app->cpick.on) return false;
    cpick_toggle(app);
    return true;
}

bool cpick_motion(app_state_t *app, double x, double y) {
    if (!app->cpick.on) return false;
    app->pointer_x = x;
    app->pointer_y = y;
    rubraview_pal_rect_t rows[RUBRAVIEW_COLOUR_FORMS];
    rubraview_pal_rect_t card = cpick_card(app, rows);
    if (app->cpick.row_down >= 0 && !app->cpick.dragged && hypot(x - app->cpick.down_x, y - app->cpick.down_y) > 6.0 * cpick_dpi(app)) {
        /* RV-331: the row dragged out: its text to the program it is let go over */
        char text[64];
        size_t n = rubraview_colour_text(app->cpick.held ? app->cpick.rgb : app->cpick.live, (rubraview_colour_form_t)app->cpick.row_down, text, sizeof text);
        app->cpick.dragged = true;
        app->cpick.row_down = -1;
        if (n > 0 && rubraview_pal_drag_out_text(app->window, (proven_u8str_view_t){ (const proven_byte_t *)text, n })) {
            char said[96];
            int k = rubraview_fmt_cut(said, sizeof said, T("dropped: {}"), PROVEN_ARG(text));
            if (k > 0) osd_say(app, (proven_u8str_view_t){ (const proven_byte_t *)said, (size_t)k });
        }
        return true;
    }
    bool over = in_rect(card, x, y);
    rubraview_pal_window_set_cursor_shape(app->window, over ? RUBRAVIEW_CURSOR_ARROW : RUBRAVIEW_CURSOR_CROSS);
    if (!over) cpick_sample(app, x, y);
    return true;
}

bool cpick_press(app_state_t *app, double x, double y, bool left) {
    if (!app->cpick.on) return false;
    if (!left) { cpick_toggle(app); return true; }   /* a right press leaves, as Esc */
    rubraview_pal_rect_t rows[RUBRAVIEW_COLOUR_FORMS];
    rubraview_pal_rect_t card = cpick_card(app, rows);
    if (in_rect(card, x, y)) {
        for (int i = 0; i < RUBRAVIEW_COLOUR_FORMS; ++i)
            if (in_rect(rows[i], x, y)) { app->cpick.row_down = i; app->cpick.down_x = x; app->cpick.down_y = y; app->cpick.dragged = false; }
        return true;
    }
    cpick_sample(app, x, y);
    if (app->cpick.seen) {
        app->cpick.rgb = app->cpick.live;
        app->cpick.held = true;
        char hex[16];
        rubraview_colour_text(app->cpick.rgb, RUBRAVIEW_COLOUR_HEX, hex, sizeof hex);
        char said[96];
        int k = rubraview_fmt_cut(said, sizeof said, T("colour taken: {}"), PROVEN_ARG(hex));
        if (k > 0) osd_say(app, (proven_u8str_view_t){ (const proven_byte_t *)said, (size_t)k });
    } else {
        osd_say(app, TU8("the screen could not be read here"));
    }
    return true;
}

bool cpick_release(app_state_t *app, double x, double y) {
    if (!app->cpick.on) return false;
    int row = app->cpick.row_down;
    app->cpick.row_down = -1;
    if (row < 0 || app->cpick.dragged) return true;
    rubraview_pal_rect_t rows[RUBRAVIEW_COLOUR_FORMS];
    (void)cpick_card(app, rows);
    if (!in_rect(rows[row], x, y)) return true;
    char text[64];
    size_t n = rubraview_colour_text(app->cpick.held ? app->cpick.rgb : app->cpick.live, (rubraview_colour_form_t)row, text, sizeof text);
    if (n > 0 && rubraview_pal_clipboard_set_text(app->window, (proven_u8str_view_t){ (const proven_byte_t *)text, n })) {
        char said[96];
        int k = rubraview_fmt_cut(said, sizeof said, T("copied: {}"), PROVEN_ARG(text));
        if (k > 0) osd_say(app, (proven_u8str_view_t){ (const proven_byte_t *)said, (size_t)k });
    }
    return true;
}

void draw_cpick(app_state_t *app) {
    if (!app->cpick.on) return;
    rubraview_renderer_t *r = app->renderer;
    double d = cpick_dpi(app);
    rubraview_pal_rect_t rows[RUBRAVIEW_COLOUR_FORMS];
    rubraview_pal_rect_t card = cpick_card(app, rows);
    rubraview_pal_render_fill_rect(r, card, 0xF01A1A1Au, 6.0 * d);
    rubraview_pal_render_stroke_rect(r, card, 0x60FFFFFFu, 1.0, 6.0 * d);
    uint32_t shown = app->cpick.held ? app->cpick.rgb : app->cpick.live;
    rubraview_pal_rect_t title = { card.x + 12.0 * d, card.y + 6.0 * d, card.width - 24.0 * d, 28.0 * d };
    rubraview_pal_render_draw_text(r, TU8("Colour picker (Esc leaves)"), title, 14.0 * d, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    /* the pixels round the pointer, magnified, the middle one outlined; beside them the colour taken and the live one */
    double cell = 9.0 * d, lx = card.x + 10.0 * d, ly = card.y + 40.0 * d;
    if (app->cpick.seen)
        for (int y = 0; y < CPICK_SIDE; ++y)
            for (int x = 0; x < CPICK_SIDE; ++x)
                rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ lx + x * cell, ly + y * cell, cell, cell }, 0xFF000000u | app->cpick.block[y * CPICK_SIDE + x], 0.0);
    rubraview_pal_render_stroke_rect(r, (rubraview_pal_rect_t){ lx + (CPICK_SIDE / 2) * cell, ly + (CPICK_SIDE / 2) * cell, cell, cell }, 0xFFFFFFFFu, 1.5, 0.0);
    double sx = lx + CPICK_SIDE * cell + 12.0 * d, sw = card.x + card.width - 10.0 * d - sx;
    rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ sx, ly, sw, CPICK_SIDE * cell * 0.62 }, 0xFF000000u | shown, 4.0 * d);
    rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ sx, ly + CPICK_SIDE * cell * 0.68, sw, CPICK_SIDE * cell * 0.32 }, 0xFF000000u | app->cpick.live, 4.0 * d);
    rubraview_pal_render_draw_text(r, app->cpick.held ? TU8("taken") : TU8("under the pointer"),
                                   (rubraview_pal_rect_t){ sx, ly + CPICK_SIDE * cell * 0.62 - 22.0 * d, sw, 20.0 * d }, 11.0 * d, 0xFFFFFFFFu, RUBRAVIEW_TEXT_CENTER);
    for (int i = 0; i < RUBRAVIEW_COLOUR_FORMS; ++i) {
        bool hot = in_rect(rows[i], app->pointer_x, app->pointer_y);
        rubraview_pal_render_fill_rect(r, rows[i], hot ? 0xFF2A2F38u : 0xFF222222u, 3.0 * d);
        char text[64];
        size_t n = rubraview_colour_text(shown, (rubraview_colour_form_t)i, text, sizeof text);
        const char *name = rubraview_colour_form_name((rubraview_colour_form_t)i);
        rubraview_pal_render_draw_text(r, proven_u8str_view_from_cstr(name), (rubraview_pal_rect_t){ rows[i].x + 8.0 * d, rows[i].y, 60.0 * d, rows[i].height },
                                       12.0 * d, 0xFFB0B8C8u, RUBRAVIEW_TEXT_LEFT);
        rubraview_pal_render_draw_text(r, (proven_u8str_view_t){ (const proven_byte_t *)text, n },
                                       (rubraview_pal_rect_t){ rows[i].x + 66.0 * d, rows[i].y, rows[i].width - 74.0 * d, rows[i].height },
                                       13.0 * d, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    }
    rubraview_pal_rect_t hint = { card.x + 10.0 * d, rows[RUBRAVIEW_COLOUR_FORMS - 1].y + rows[0].height + 4.0 * d, card.width - 20.0 * d, 22.0 * d };
    rubraview_pal_render_draw_text(r, TU8("a click copies a row; drag it to another program"), hint, 11.0 * d, 0xFFA0A0A0u, RUBRAVIEW_TEXT_LEFT);
}
