/*
 * RV-371 (R410, owner, 2026-12-03: "안내 메시지 팝업이 화면을 가리는게 거슬리는데 이것도 정식 위젯으로 만들어서 크기 이동 및
 * 최소화(플로팅 아이콘 박스. 클릭하면 다시 볼 수 있음. 동작이나 작업은 계속 진행. 표시 시간 지나면 자동으로 사라짐) 할 수
 * 있게 해 주세요(단, 무조건 메인 창 안에 위치). 여러개 메시지가 쌓여도 하나의 위젯 창에서 위아래 스크롤하며 볼 수 있게";
 * answered: it hides when the newest notice's time is over; top centre at first; minimised, a notice only counts):
 * the notices in a box of their own inside the window. Its head moves it (a press on its minimise button minimises
 * it), its corner sizes it, the wheel over it scrolls the list (core `noticelist`; geometry from core `lyricbox`).
 * Minimised, it is a round icon with the count of notices said since, dragged anywhere in the window; a click on it
 * opens the box again. Both show while the newest notice's time lasts (`notice_seconds`, as before); a press on
 * either keeps it a few seconds more. Its place is layout.ini's [notices] (opening.c).
 */
#include "app.h"
#include "rubraview/lyricbox.h"

#define NB_PAD    6.0
#define NB_GRIP   14.0
#define NB_HEAD   26.0
#define NB_ROW    26.0
#define NB_ICON   44.0
#define NB_HOLD   4.0    /* seconds a press keeps it */

static double scale(app_state_t *app) { return name_scale(app); }

static double row_h(app_state_t *app, double dpi) { return NB_ROW * dpi * scale(app); }
static double head_h(app_state_t *app, double dpi) { return NB_HEAD * dpi * scale(app); }

static bool showing(const app_state_t *app) { return app->notice_seconds > 0.0 && app->notices.count > 0; }

/* The box: where it was put, else today's band (the middle 60 %, 8 % down) three rows tall; inside the window. */
static rubraview_rect_t box_now(app_state_t *app, double win_w, double win_h, double dpi) {
    double min_w = 200.0 * dpi, min_h = head_h(app, dpi) + row_h(app, dpi) + 2.0 * NB_PAD * dpi;
    rubraview_rect_t r;
    if (app->notice_share.known) r = rubraview_lyricbox_rect(&app->notice_share, win_w, win_h, row_h(app, dpi), min_w, min_h);
    else {
        r = (rubraview_rect_t){ win_w * 0.2, win_h * 0.08, win_w * 0.6, head_h(app, dpi) + 3.0 * row_h(app, dpi) + 2.0 * NB_PAD * dpi };
        r = rubraview_lyricbox_drag(r, 0.0, 0.0, false, win_w, win_h, min_w, min_h);
    }
    return r;
}

static rubraview_rect_t head_of(app_state_t *app, rubraview_rect_t box, double dpi) {
    return (rubraview_rect_t){ box.x, box.y, box.width, head_h(app, dpi) };
}

static rubraview_rect_t button_of(app_state_t *app, rubraview_rect_t box, double dpi) {
    double h = head_h(app, dpi);
    return (rubraview_rect_t){ box.x + box.width - h - 2.0 * dpi, box.y, h, h };
}

/* The icon: its centre kept as shares of the window; at first at the box's top right. */
static rubraview_rect_t icon_now(app_state_t *app, double win_w, double win_h, double dpi) {
    double d = NB_ICON * dpi;
    double cx, cy;
    if (app->notice_icon_known) { cx = app->notice_icon_x * win_w; cy = app->notice_icon_y * win_h; }
    else { rubraview_rect_t b = box_now(app, win_w, win_h, dpi); cx = b.x + b.width - d * 0.5; cy = b.y + d * 0.5; }
    rubraview_rect_t r = { cx - d * 0.5, cy - d * 0.5, d, d };
    return rubraview_lyricbox_drag(r, 0.0, 0.0, false, win_w, win_h, d, d);
}

static size_t rows_fit(app_state_t *app, rubraview_rect_t box, double dpi) {
    double h = box.height - head_h(app, dpi) - 2.0 * NB_PAD * dpi;
    size_t n = h > 0.0 ? (size_t)(h / row_h(app, dpi)) : 0;
    return n ? n : 1;
}

static void hold(app_state_t *app) {
    if (app->notice_seconds < NB_HOLD) app->notice_seconds = NB_HOLD;
}

static void window_size(app_state_t *app, double *w, double *h) {
    int32_t ww = 0, wh = 0;
    rubraview_pal_window_get_size(app->window, &ww, &wh);
    *w = (double)ww;
    *h = (double)wh;
}

void noticebox_add(app_state_t *app, proven_u8str_view_t text) {
    (void)rubraview_noticelist_add(&app->notices, text, rubraview_pal_time_now_seconds());
}

bool noticebox_press(app_state_t *app, double x, double y) {
    if (!showing(app)) return false;
    double w, h, dpi = rubraview_pal_window_dpi_scale(app->window);
    window_size(app, &w, &h);
    if (app->notices.minimised) {
        rubraview_rect_t icon = icon_now(app, w, h, dpi);
        if (!rubraview_rect_contains(icon, x, y)) return false;
        app->notice_drag = 3;
        app->notice_grab_x = x;
        app->notice_grab_y = y;
        app->notice_grab_rect = icon;
        app->notice_moved = false;
        hold(app);
        return true;
    }
    rubraview_rect_t box = box_now(app, w, h, dpi);
    if (!rubraview_rect_contains(box, x, y)) return false;
    hold(app);
    if (rubraview_rect_contains(button_of(app, box, dpi), x, y)) {   /* R410.4: minimised */
        rubraview_noticelist_minimise(&app->notices, true);
        return true;
    }
    rubraview_lyricbox_part_t part = rubraview_lyricbox_hit(box, x, y, NB_PAD * dpi, NB_GRIP * dpi);
    bool head = rubraview_rect_contains(head_of(app, box, dpi), x, y);
    if (part == RUBRAVIEW_LYRICBOX_GRIP || part == RUBRAVIEW_LYRICBOX_EDGE || head) {
        app->notice_drag = part == RUBRAVIEW_LYRICBOX_GRIP ? 2 : 1;
        app->notice_grab_x = x;
        app->notice_grab_y = y;
        app->notice_grab_rect = box;
    }
    return true;   /* the lines: nothing below is reached */
}

bool noticebox_motion(app_state_t *app, double x, double y) {
    if (!app->notice_drag) return false;
    double w, h, dpi = rubraview_pal_window_dpi_scale(app->window);
    window_size(app, &w, &h);
    double dx = x - app->notice_grab_x, dy = y - app->notice_grab_y;
    if (app->notice_drag == 3) {
        if (dx * dx + dy * dy > 16.0 * dpi * dpi) app->notice_moved = true;
        double d = NB_ICON * dpi;
        rubraview_rect_t r = rubraview_lyricbox_drag(app->notice_grab_rect, dx, dy, false, w, h, d, d);
        if (w > 0.0 && h > 0.0) {
            app->notice_icon_x = (r.x + r.width * 0.5) / w;
            app->notice_icon_y = (r.y + r.height * 0.5) / h;
            app->notice_icon_known = true;
        }
    } else {
        rubraview_rect_t r = rubraview_lyricbox_drag(app->notice_grab_rect, dx, dy, app->notice_drag == 2, w, h, 200.0 * dpi,
                                                     head_h(app, dpi) + row_h(app, dpi) + 2.0 * NB_PAD * dpi);
        app->notice_share = rubraview_lyricbox_share_of(r, w, h);
    }
    hold(app);
    app->pointer_x = x;
    app->pointer_y = y;
    return true;
}

bool noticebox_release(app_state_t *app) {
    if (!app->notice_drag) return false;
    if (app->notice_drag == 3 && !app->notice_moved) rubraview_noticelist_minimise(&app->notices, false);   /* clicked: opened */
    app->notice_drag = 0;
    hold(app);
    return true;
}

bool noticebox_wheel(app_state_t *app, double x, double y, double delta) {
    if (!showing(app) || app->notices.minimised) return false;
    double w, h, dpi = rubraview_pal_window_dpi_scale(app->window);
    window_size(app, &w, &h);
    rubraview_rect_t box = box_now(app, w, h, dpi);
    if (!rubraview_rect_contains(box, x, y)) return false;
    rubraview_noticelist_scroll(&app->notices, delta > 0.0 ? 3.0 : -3.0, rows_fit(app, box, dpi));
    hold(app);
    return true;
}

static void draw_text_line(app_state_t *app, proven_u8str_view_t text, rubraview_rect_t r, double size, uint32_t argb, rubraview_text_align_t align) {
    rubraview_pal_render_draw_text(app->renderer, text, (rubraview_pal_rect_t){ r.x, r.y, r.width, r.height }, size, argb, align);
}

void draw_noticebox(app_state_t *app, double win_w, double win_h, double dpi) {
    if (!showing(app) || !app->renderer) return;
    double k = scale(app);
    int before = place_font_begin(app, PF_NAME, NULL);
    if (app->notices.minimised) {   /* R410.4: the icon, the count said since */
        rubraview_rect_t c = icon_now(app, win_w, win_h, dpi);
        rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ c.x, c.y, c.width, c.height }, COLOR_BAR_FILL, c.width * 0.5);
        rubraview_pal_render_stroke_rect(app->renderer, (rubraview_pal_rect_t){ c.x, c.y, c.width, c.height }, (COLOR_TILE_CURRENT & 0x00FFFFFFu) | 0xFF000000u,
                                         2.0 * dpi, c.width * 0.5);
        char n[16];
        int len = app->notices.unseen ? rubraview_fmt(n, sizeof n, "{}", PROVEN_ARG(app->notices.unseen)) : rubraview_fmt(n, sizeof n, "i");
        if (len > 0) draw_text_line(app, rubraview_bytes_view(n, len), c, 16.0 * dpi * k, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
        place_font_end(app, before);
        return;
    }
    rubraview_rect_t box = box_now(app, win_w, win_h, dpi);
    rubraview_pal_rect_t pb = { box.x, box.y, box.width, box.height };
    rubraview_pal_render_fill_rect(app->renderer, pb, COLOR_BAR_FILL, 4.0 * dpi);
    rubraview_pal_render_stroke_rect(app->renderer, pb, COLOR_BOX_BORDER, 1.0, 4.0 * dpi);
    /* the head: how many, and the minimise button */
    rubraview_rect_t head = head_of(app, box, dpi), btn = button_of(app, box, dpi);
    char title[96];
    int tl = rubraview_fmt(title, sizeof title, T("Notices ({})"), PROVEN_ARG(app->notices.count));
    if (tl > 0) draw_text_line(app, rubraview_bytes_view(title, tl), (rubraview_rect_t){ head.x + 10.0 * dpi, head.y, head.width - btn.width - 14.0 * dpi, head.height },
                               12.0 * dpi * k, THEMED(TEXT, 0xB0F0F0F0u), RUBRAVIEW_TEXT_LEFT);
    bool over = rubraview_rect_contains(btn, app->pointer_x, app->pointer_y);
    if (over) rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ btn.x, btn.y, btn.width, btn.height }, THEMED(HOVER, 0x40FFFFFFu), 3.0 * dpi);
    rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ btn.x + btn.width * 0.3, btn.y + btn.height * 0.5, btn.width * 0.4, 2.0 * dpi },
                                   COLOR_TEXT, 0.0);
    /* the rows, the newest at the foot, the newest brightest */
    double rh = row_h(app, dpi);
    size_t fit = rows_fit(app, box, dpi), first = rubraview_noticelist_first(&app->notices, fit);
    double y = box.y + head.height + NB_PAD * dpi;
    rubraview_pal_render_push_clip(app->renderer, (rubraview_pal_rect_t){ box.x, y, box.width, box.height - head.height - NB_PAD * dpi });
    for (size_t i = first; i < app->notices.count && i < first + fit; ++i, y += rh) {
        const rubraview_notice_t *it = rubraview_noticelist_at(&app->notices, i);
        if (!it) break;
        char line[RUBRAVIEW_NOTICE_TEXT + 24];
        int ll = it->count > 1 ? rubraview_fmt(line, sizeof line, "{}  ×{}", PROVEN_ARG(rubraview_bytes_view(it->text, it->len)), PROVEN_ARG(it->count))
                               : rubraview_fmt(line, sizeof line, "{}", PROVEN_ARG(rubraview_bytes_view(it->text, it->len)));
        bool newest = i + 1 == app->notices.count;
        rubraview_pal_render_push_clip(app->renderer, (rubraview_pal_rect_t){ box.x, y, box.width, rh });   /* RV-376: a long one never runs into the next */
        char fitted[RUBRAVIEW_NOTICE_TEXT + 32];   /* RV-376: one line, cut with "..." where the box is narrower */
        proven_u8str_view_t shown = ll > 0 ? fit_text_measured(app->renderer, fitted, sizeof fitted, rubraview_bytes_view(line, (size_t)ll < sizeof line ? ll : (int)sizeof line - 1),
                                                               box.width - 24.0 * dpi, 15.0 * dpi * k) : PROVEN_LIT("");
        if (ll > 0) draw_text_line(app, shown,
                                   (rubraview_rect_t){ box.x + 12.0 * dpi, y, box.width - 24.0 * dpi, rh },
                                   15.0 * dpi * k, newest ? COLOR_TEXT : THEMED(TEXT, 0xA0F0F0F0u), fit == 1 || app->notices.count == 1 ? RUBRAVIEW_TEXT_CENTER : RUBRAVIEW_TEXT_LEFT);
        rubraview_pal_render_pop_clip(app->renderer);
    }
    rubraview_pal_render_pop_clip(app->renderer);
    for (int s = 1; s <= 3; ++s) {   /* the grip */
        double o = (double)s * 4.0 * dpi;
        rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ box.x + box.width - o - 2.0 * dpi, box.y + box.height - 4.0 * dpi, 2.0 * dpi, 2.0 * dpi }, THEMED(TEXT, 0x80F0F0F0u), 0.0);
        rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ box.x + box.width - 4.0 * dpi, box.y + box.height - o - 2.0 * dpi, 2.0 * dpi, 2.0 * dpi }, THEMED(TEXT, 0x80F0F0F0u), 0.0);
    }
    place_font_end(app, before);
}

uint64_t noticebox_signature(const app_state_t *app) {
    if (!(app->notice_seconds > 0.0)) return 0;
    uint64_t parts[] = { (uint64_t)app->notices.serial, (uint64_t)app->notices.minimised, (uint64_t)app->notices.unseen,
                         (uint64_t)(int64_t)(app->notices.scroll * 10.0), (uint64_t)app->notice_drag,
                         (uint64_t)(int64_t)(app->notice_share.left * 10000.0), (uint64_t)(int64_t)(app->notice_share.top * 10000.0),
                         (uint64_t)(int64_t)(app->notice_share.width * 10000.0), (uint64_t)(int64_t)(app->notice_share.height * 10000.0),
                         (uint64_t)(int64_t)(app->notice_icon_x * 10000.0), (uint64_t)(int64_t)(app->notice_icon_y * 10000.0),
                         (uint64_t)(int64_t)app->pointer_x, (uint64_t)(int64_t)app->pointer_y };
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < sizeof parts / sizeof *parts; ++i) h = (h ^ parts[i]) * 1099511628211ull;
    return h;
}
