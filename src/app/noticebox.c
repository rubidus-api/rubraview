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
 *
 * R415 (owner, 2026-12-11: "파일 브라우저 모드의 안내메시지 창은 시간(5초?)이 지나면 아래 버튼 모음 줄의 가장 오른쪽에 동그라미
 * i 버튼으로 최소화되면 좋겠고 거기를 누르면 지난 메시지들이 출력된 날짜 시간과 함께 보이면 좋겠네요. 그리고 안내메시지 창은 그
 * 위를 누르면 즉각적으로 사라지면 좋겠습니다"): in the file browser the box stands at the right above the bottom row for
 * BROWSER_NOTICE_SECONDS, each notice with the time it was said, and then only the row's round i is left; a press on the
 * box puts it away at once; the i opens the list of this run's notices (memory only) until it or the list is pressed.
 * It is neither moved, sized nor minimised there, and the viewer's box keeps its place and state.
 */
#include "app.h"
#include "rubraview/lyricbox.h"

#define NB_PAD    6.0
#define NB_GRIP   14.0
#define NB_HEAD   26.0
#define NB_ROW    26.0
#define NB_ICON   44.0
#define NB_HOLD   4.0    /* seconds a press keeps it */
#define NB_FRESH_ROWS   3       /* R415.1: the browser's box after a notice */
#define NB_LIST_ROWS    12      /* R415.2: the browser's list */

static double scale(app_state_t *app) { return name_scale(app); }

static double row_h(app_state_t *app, double dpi) { return NB_ROW * dpi * scale(app); }
static double head_h(app_state_t *app, double dpi) { return NB_HEAD * dpi * scale(app); }

static bool browser(const app_state_t *app) { return app->picker_open; }
static bool listing(const app_state_t *app) { return app->notice_history; }
static bool mini(const app_state_t *app) { return !browser(app) && !app->notice_history && app->notices.minimised; }

static bool showing(const app_state_t *app) { return listing(app) || (app->notice_seconds > 0.0 && app->notices.count > 0); }

/* Browser notices drop down below Row 1's right-end `i` button. */
static rubraview_rect_t browser_box(app_state_t *app, double win_w, double win_h, double dpi) {
    rubraview_pal_rect_t i = picker_info_rect(app, win_w, dpi);
    size_t most = listing(app) ? NB_LIST_ROWS : NB_FRESH_ROWS;
    size_t rows = app->notices.count < most ? app->notices.count : most;
    if (rows == 0) rows = 1;   /* the list with nothing in it says so */
    double bar_bottom = picker_top(app) + PICKER_CRUMB_HEIGHT * dpi;
    double want = (listing(app) ? 860.0 : 720.0) * dpi;
    if (want > win_w * 0.8) want = win_w * 0.8;
    return rubraview_noticelist_browser_top_rect(bar_bottom, i.x + i.width, win_h, rows, row_h(app, dpi), head_h(app, dpi), NB_PAD * dpi, want);
}

/* The box: where it was put, else today's band (the middle 60 %, 8 % down) three rows tall (or 12 for history); inside the window. */
static rubraview_rect_t box_now(app_state_t *app, double win_w, double win_h, double dpi) {
    if (browser(app)) return browser_box(app, win_w, win_h, dpi);
    double min_w = 200.0 * dpi, min_h = head_h(app, dpi) + row_h(app, dpi) + 2.0 * NB_PAD * dpi;
    if (listing(app)) min_h = head_h(app, dpi) + 4.0 * row_h(app, dpi) + 2.0 * NB_PAD * dpi;
    rubraview_rect_t r;
    if (app->notice_share.known) {
        r = rubraview_lyricbox_rect(&app->notice_share, win_w, win_h, row_h(app, dpi), min_w, min_h);
    } else {
        size_t want_rows = listing(app) ? NB_LIST_ROWS : 3u;
        if (listing(app) && app->notices.count > 0 && app->notices.count < want_rows) want_rows = app->notices.count;
        double h = head_h(app, dpi) + (double)want_rows * row_h(app, dpi) + 2.0 * NB_PAD * dpi;
        r = (rubraview_rect_t){ win_w * 0.2, win_h * 0.08, win_w * 0.6, h };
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
    (void)rubraview_noticelist_add_at(&app->notices, text, rubraview_pal_time_now_seconds(), (int64_t)time(NULL));   /* R415.3 */
}

/* R415: the browser's presses: the i opens or closes the list; the box goes away at once; a press elsewhere closes the
   list and goes on to what is there. */
static bool browser_press(app_state_t *app, double x, double y, double w, double h, double dpi) {
    if (pal_rect_has(picker_info_rect(app, w, dpi), x, y)) {   /* Row 1 right end, always above favpop */
        app->notice_history = !app->notice_history;
        app->notices.scroll = 0.0;
        app->notice_seconds = 0.0;   /* the box after a notice is not left behind the list */
        return true;
    }
    if (!showing(app)) return false;
    if (!rubraview_rect_contains(box_now(app, w, h, dpi), x, y)) {
        app->notice_history = false;
        return false;
    }
    app->notice_history = false;
    app->notice_seconds = 0.0;
    return true;
}

bool noticebox_press(app_state_t *app, double x, double y) {
    double w, h, dpi = rubraview_pal_window_dpi_scale(app->window);
    window_size(app, &w, &h);
    if (browser(app)) return browser_press(app, x, y, w, h, dpi);
    if (!showing(app)) return false;
    if (mini(app)) {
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
    if (!listing(app)) hold(app);
    if (rubraview_rect_contains(button_of(app, box, dpi), x, y)) {
        if (listing(app)) { app->notice_history = false; app->notice_seconds = 0.0; }
        else rubraview_noticelist_minimise(&app->notices, true);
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
    if (!listing(app)) hold(app);
    app->pointer_x = x;
    app->pointer_y = y;
    return true;
}

bool noticebox_release(app_state_t *app) {
    if (!app->notice_drag) return false;
    if (app->notice_drag == 3 && !app->notice_moved) rubraview_noticelist_minimise(&app->notices, false);   /* clicked: opened */
    app->notice_drag = 0;
    if (!listing(app)) hold(app);
    return true;
}

bool noticebox_wheel(app_state_t *app, double x, double y, double delta) {
    if (!showing(app) || mini(app)) return false;
    double w, h, dpi = rubraview_pal_window_dpi_scale(app->window);
    window_size(app, &w, &h);
    rubraview_rect_t box = box_now(app, w, h, dpi);
    if (!rubraview_rect_contains(box, x, y)) return false;
    rubraview_noticelist_scroll(&app->notices, delta > 0.0 ? 3.0 : -3.0, rows_fit(app, box, dpi));
    if (!listing(app)) hold(app);
    return true;
}

static void draw_text_line(app_state_t *app, proven_u8str_view_t text, rubraview_rect_t r, double size, uint32_t argb, rubraview_text_align_t align) {
    rubraview_pal_render_draw_text(app->renderer, text, (rubraview_pal_rect_t){ r.x, r.y, r.width, r.height }, size, argb, align);
}

void draw_noticebox(app_state_t *app, double win_w, double win_h, double dpi) {
    if (!showing(app) || !app->renderer) return;
    double k = scale(app);
    int before = place_font_begin(app, PF_NAME, NULL);
    if (mini(app)) {   /* R410.4: the icon, the count said since */
        rubraview_rect_t c = icon_now(app, win_w, win_h, dpi);
        rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ c.x, c.y, c.width, c.height }, COLOR_BAR_FILL, c.width * 0.5);
        rubraview_pal_render_stroke_rect(app->renderer, (rubraview_pal_rect_t){ c.x, c.y, c.width, c.height }, (COLOR_TILE_CURRENT & 0x00FFFFFFu) | 0xFF000000u,
                                         2.0 * dpi, c.width * 0.5);
        char n[16];
        int len = app->notices.unseen ? rubraview_fmt_cut(n, sizeof n, "{}", PROVEN_ARG(app->notices.unseen)) : rubraview_fmt_cut(n, sizeof n, "i");
        if (len > 0) draw_text_line(app, rubraview_bytes_view(n, len), c, 16.0 * dpi * k, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
        place_font_end(app, before);
        return;
    }
    rubraview_rect_t box = box_now(app, win_w, win_h, dpi);
    rubraview_pal_rect_t pb = { box.x, box.y, box.width, box.height };
    rubraview_pal_render_fill_rect(app->renderer, pb, COLOR_BAR_FILL, 4.0 * dpi);
    rubraview_pal_render_stroke_rect(app->renderer, pb, COLOR_BOX_BORDER, 1.0, 4.0 * dpi);
    /* the head: how many, and the minimise button */
    rubraview_rect_t head = head_of(app, box, dpi), btn = browser(app) ? (rubraview_rect_t){ head.x + head.width, head.y, 0.0, 0.0 } : button_of(app, box, dpi);
    char title[96];
    int tl = rubraview_fmt_cut(title, sizeof title, T("Notices ({})"), PROVEN_ARG(app->notices.count));
    if (tl > 0) draw_text_line(app, rubraview_bytes_view(title, tl), (rubraview_rect_t){ head.x + 10.0 * dpi, head.y, head.width - btn.width - 14.0 * dpi, head.height },
                               12.0 * dpi * k, THEMED(TEXT, 0xB0F0F0F0u), RUBRAVIEW_TEXT_LEFT);
    bool over = !browser(app) && rubraview_rect_contains(btn, app->pointer_x, app->pointer_y);
    if (browser(app)) {}
    else if (over) rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ btn.x, btn.y, btn.width, btn.height }, THEMED(HOVER, 0x40FFFFFFu), 3.0 * dpi);
    if (!browser(app)) {
        if (listing(app)) draw_sign(app->renderer, RUBRAVIEW_ICON_CLOSE, "\xC3\x97", (rubraview_pal_rect_t){ btn.x, btn.y, btn.width, btn.height }, 12.0 * dpi * k, COLOR_TEXT);
        else rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ btn.x + btn.width * 0.3, btn.y + btn.height * 0.5, btn.width * 0.4, 2.0 * dpi }, COLOR_TEXT, 0.0);
    }
    /* the rows, the newest at the foot, the newest brightest */
    double rh = row_h(app, dpi);
    size_t fit = rows_fit(app, box, dpi), first = rubraview_noticelist_first(&app->notices, fit);
    double y = box.y + head.height + NB_PAD * dpi;
    rubraview_pal_render_push_clip(app->renderer, (rubraview_pal_rect_t){ box.x, y, box.width, box.height - head.height - NB_PAD * dpi });
    for (size_t i = first; i < app->notices.count && i < first + fit; ++i, y += rh) {
        const rubraview_notice_t *it = rubraview_noticelist_at(&app->notices, i);
        if (!it) break;
        char line[RUBRAVIEW_NOTICE_TEXT + 48], at[32] = "";
        if ((browser(app) || listing(app)) && it->wall > 0) info_local_time(at, sizeof at, it->wall);   /* time it was said */
        proven_u8str_view_t when = proven_u8str_view_from_cstr(at);
        int ll = it->count > 1 ? rubraview_fmt(line, sizeof line, "{}{}{}  ×{}", PROVEN_ARG(when), PROVEN_ARG(at[0] ? PROVEN_LIT("   ") : PROVEN_LIT("")),
                                               PROVEN_ARG(rubraview_bytes_view(it->text, it->len)), PROVEN_ARG(it->count))
                               : rubraview_fmt(line, sizeof line, "{}{}{}", PROVEN_ARG(when), PROVEN_ARG(at[0] ? PROVEN_LIT("   ") : PROVEN_LIT("")),
                                               PROVEN_ARG(rubraview_bytes_view(it->text, it->len)));
        bool newest = i + 1 == app->notices.count;
        rubraview_pal_render_push_clip(app->renderer, (rubraview_pal_rect_t){ box.x, y, box.width, rh });   /* RV-376: a long one never runs into the next */
        char fitted[RUBRAVIEW_NOTICE_TEXT + 32];   /* RV-376: one line, cut with "..." where the box is narrower */
        proven_u8str_view_t shown = ll > 0 ? fit_text_measured(app->renderer, fitted, sizeof fitted, rubraview_bytes_view(line, (size_t)ll < sizeof line ? ll : (int)sizeof line - 1),
                                                               box.width - 24.0 * dpi, 15.0 * dpi * k) : PROVEN_LIT("");
        if (ll > 0) draw_text_line(app, shown,
                                   (rubraview_rect_t){ box.x + 12.0 * dpi, y, box.width - 24.0 * dpi, rh },
                                   15.0 * dpi * k, newest ? COLOR_TEXT : THEMED(TEXT, 0xA0F0F0F0u),
                                   !browser(app) && (fit == 1 || app->notices.count == 1) ? RUBRAVIEW_TEXT_CENTER : RUBRAVIEW_TEXT_LEFT);
        rubraview_pal_render_pop_clip(app->renderer);
    }
    if (app->notices.count == 0)   /* R415.2: the list before anything was said */
        draw_text_line(app, cstr(T("No notices yet")), (rubraview_rect_t){ box.x + 12.0 * dpi, y, box.width - 24.0 * dpi, rh }, 15.0 * dpi * k,
                       THEMED(TEXT, 0xA0F0F0F0u), RUBRAVIEW_TEXT_LEFT);
    rubraview_pal_render_pop_clip(app->renderer);
    for (int s = 1; !browser(app) && s <= 3; ++s) {   /* the grip; none in the browser, where the box is not sized */
        double o = (double)s * 4.0 * dpi;
        rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ box.x + box.width - o - 2.0 * dpi, box.y + box.height - 4.0 * dpi, 2.0 * dpi, 2.0 * dpi }, THEMED(TEXT, 0x80F0F0F0u), 0.0);
        rubraview_pal_render_fill_rect(app->renderer, (rubraview_pal_rect_t){ box.x + box.width - 4.0 * dpi, box.y + box.height - o - 2.0 * dpi, 2.0 * dpi, 2.0 * dpi }, THEMED(TEXT, 0x80F0F0F0u), 0.0);
    }
    place_font_end(app, before);
}

uint64_t noticebox_signature(const app_state_t *app) {
    if (!(app->notice_seconds > 0.0) && !listing(app)) return 0;
    uint64_t parts[] = { (uint64_t)listing(app) | (uint64_t)browser(app) << 1, (uint64_t)app->notices.serial, (uint64_t)app->notices.minimised, (uint64_t)app->notices.unseen,
                         (uint64_t)(int64_t)(app->notices.scroll * 10.0), (uint64_t)app->notice_drag,
                         (uint64_t)(int64_t)(app->notice_share.left * 10000.0), (uint64_t)(int64_t)(app->notice_share.top * 10000.0),
                         (uint64_t)(int64_t)(app->notice_share.width * 10000.0), (uint64_t)(int64_t)(app->notice_share.height * 10000.0),
                         (uint64_t)(int64_t)(app->notice_icon_x * 10000.0), (uint64_t)(int64_t)(app->notice_icon_y * 10000.0),
                         (uint64_t)(int64_t)app->pointer_x, (uint64_t)(int64_t)app->pointer_y };
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < sizeof parts / sizeof *parts; ++i) h = (h ^ parts[i]) * 1099511628211ull;
    return h;
}

/* Row 1 right end: the file browser's round i, lit while the list is open. */
void draw_notice_info_button(app_state_t *app, double win_w, double win_h, double dpi) {
    (void)win_h;
    if (!app->renderer) return;
    rubraview_pal_rect_t c = picker_info_rect(app, win_w, dpi);
    bool over = pal_rect_has(c, app->pointer_x, app->pointer_y);
    rubraview_pal_render_fill_rect(app->renderer, c, listing(app) ? COLOR_TILE_CURRENT : over ? THEMED(HOVER, 0x40FFFFFFu) : COLOR_TILE_FILL, c.width * 0.5);
    rubraview_pal_render_stroke_rect(app->renderer, c, COLOR_BOX_BORDER, 1.0, c.width * 0.5);
    int before = place_font_begin(app, PF_NAME, NULL);
    rubraview_pal_render_draw_text(app->renderer, PROVEN_LIT("i"), c, c.height * 0.5, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    place_font_end(app, before);
}
