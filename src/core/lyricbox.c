#include "rubraview/core.h"
#include "rubraview/lyricbox.h"
#include <math.h>

static double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Inside the window, its size first (never past the window), then its place. */
static rubraview_rect_t keep_in(rubraview_rect_t r, double win_w, double win_h, double min_w, double min_h) {
    if (win_w <= 0.0 || win_h <= 0.0) return r;
    r.width = clampd(r.width, fmin(min_w, win_w), win_w);
    r.height = clampd(r.height, fmin(min_h, win_h), win_h);
    r.x = clampd(r.x, 0.0, win_w - r.width);
    r.y = clampd(r.y, 0.0, win_h - r.height);
    return r;
}

rubraview_rect_t rubraview_lyricbox_rect(const rubraview_lyricbox_share_t *share, double win_w, double win_h, double row_h,
                                         double min_w, double min_h) {
    rubraview_rect_t r;
    if (share && share->known) {
        r = (rubraview_rect_t){ share->left * win_w, share->top * win_h, share->width * win_w, share->height * win_h };
    } else {
        r = (rubraview_rect_t){ win_w * 0.1, win_h * 0.08 - row_h * 0.2, win_w * 0.8, row_h * 7.0 + row_h * 0.4 };
    }
    return keep_in(r, win_w, win_h, min_w, min_h);
}

rubraview_lyricbox_share_t rubraview_lyricbox_share_of(rubraview_rect_t r, double win_w, double win_h) {
    if (win_w <= 0.0 || win_h <= 0.0) return (rubraview_lyricbox_share_t){0};
    return (rubraview_lyricbox_share_t){ r.x / win_w, r.y / win_h, r.width / win_w, r.height / win_h, true };
}

int32_t rubraview_lyricbox_rows(double height, double row_h, double pad) {
    if (!(row_h > 0.0)) return 1;
    int32_t n = (int32_t)floor((height - 2.0 * pad) / row_h);
    if (n < 1) n = 1;
    if (n % 2 == 0) n--;
    return n;
}

rubraview_lyricbox_part_t rubraview_lyricbox_hit(rubraview_rect_t box, double x, double y, double pad, double grip) {
    if (!rubraview_rect_contains(box, x, y)) return RUBRAVIEW_LYRICBOX_OUTSIDE;
    if (x >= box.x + box.width - grip && y >= box.y + box.height - grip) return RUBRAVIEW_LYRICBOX_GRIP;
    if (x < box.x + pad || x >= box.x + box.width - pad || y < box.y + pad || y >= box.y + box.height - pad) return RUBRAVIEW_LYRICBOX_EDGE;
    return RUBRAVIEW_LYRICBOX_LINES;
}

rubraview_rect_t rubraview_lyricbox_drag(rubraview_rect_t start, double dx, double dy, bool sizing, double win_w, double win_h,
                                         double min_w, double min_h) {
    rubraview_rect_t r = start;
    if (sizing) {
        r.width = fmax(min_w, start.width + dx);
        r.height = fmax(min_h, start.height + dy);
        if (r.x + r.width > win_w) r.width = fmax(min_w, win_w - r.x);
        if (r.y + r.height > win_h) r.height = fmax(min_h, win_h - r.y);
    } else {
        r.x = start.x + dx;
        r.y = start.y + dy;
    }
    return keep_in(r, win_w, win_h, min_w, min_h);
}

double rubraview_lyricbox_zoom(double size, double steps, double factor) {
    if (!(factor > 0.0)) factor = 1.0;
    double s = size * factor + steps;
    if (!(s == s)) s = 18.0;
    return clampd(round(s * 10.0) / 10.0, RUBRAVIEW_LYRICBOX_SIZE_MIN, RUBRAVIEW_LYRICBOX_SIZE_MAX);
}

rubraview_rect_t rubraview_lyricbox_bar(rubraview_rect_t box, double top, double win_w, double win_h, size_t count, double icon,
                                        double gap, rubraview_rect_t *out) {
    if (count == 0 || !(icon > 0.0)) return (rubraview_rect_t){0};
    double avail = fmax(icon, win_w - 2.0 * gap);
    size_t per_row = (size_t)floor((avail + gap) / (icon + gap));
    if (per_row < 1) per_row = 1;
    if (per_row > count) per_row = count;
    size_t rows = (count + per_row - 1) / per_row;
    double w = (double)per_row * icon + (double)(per_row - 1) * gap + 2.0 * gap;
    double h = (double)rows * icon + (double)(rows - 1) * gap + 2.0 * gap;
    double x = clampd(box.x + (box.width - w) * 0.5, 0.0, fmax(0.0, win_w - w));
    double y;
    if (!(top >= 0.0)) top = 0.0;
    if (box.y - h - gap >= top) y = box.y - h - gap;                            /* above */
    else if (box.y + box.height + gap + h <= win_h) y = box.y + box.height + gap;   /* below */
    else y = clampd(fmax(box.y, top), 0.0, fmax(0.0, win_h - h));               /* inside its top */
    for (size_t i = 0; i < count && out; ++i) {
        size_t row = i / per_row, col = i % per_row;
        out[i] = (rubraview_rect_t){ x + gap + (double)col * (icon + gap), y + gap + (double)row * (icon + gap), icon, icon };
    }
    return (rubraview_rect_t){ x, y, w, h };
}
