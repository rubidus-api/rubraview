#include "rubraview/archive_exts.h"
#include "rubraview/ui_listwin.h"
#include "rubraview/glob.h"

rubraview_listwin_t rubraview_listwin_create(double dpi_scale) {
    if (dpi_scale <= 0.0) dpi_scale = 1.0;
    return (rubraview_listwin_t){
        .title_height = 30.0 * dpi_scale,
        .bar_height = 28.0 * dpi_scale,
        .row_height = 24.0 * dpi_scale,
        .width = 360.0 * dpi_scale,
        .height = 480.0 * dpi_scale,
    };
}

static double clampd(double v, double lo, double hi) {
    if (v > hi) v = hi;
    if (v < lo) v = lo;
    return v;
}

double rubraview_listwin_head_height(const rubraview_listwin_t *lw) {
    if (!lw) return 0.0;
    return lw->title_height + (lw->editable ? lw->bar_height : 0.0) + ((lw->editable && lw->tools) || lw->sort_only ? lw->bar_height : 0.0);
}

void rubraview_listwin_place(rubraview_listwin_t *lw, double view_w, double view_h) {
    if (!lw || view_w <= 0.0 || view_h <= 0.0) return;
    double min_w = lw->row_height * (lw->editable ? 10.0 : 8.0);
    double min_h = rubraview_listwin_head_height(lw) + lw->row_height * 3.0;
    if (!lw->placed) {
        lw->width = clampd(view_w / 3.0, min_w, lw->row_height * 24.0);
        lw->height = view_h * 0.75;
        lw->x = view_w - lw->width - lw->row_height;
        lw->y = view_h * 0.1;
        lw->placed = true;
    }
    double top = lw->view_top > 0.0 && lw->view_top < view_h ? lw->view_top : 0.0;
    double room = view_h - top;
    if (lw->maximized) {
        lw->x = 0.0;
        lw->y = top;
        lw->width = view_w;
        lw->height = room;
        return;
    }
    lw->width = clampd(lw->width, min_w < view_w ? min_w : view_w, view_w);
    lw->height = clampd(lw->height, min_h < room ? min_h : room, room);
    lw->x = clampd(lw->x, 0.0, view_w - lw->width);
    lw->y = clampd(lw->y, top, view_h - lw->height);
}

void rubraview_listwin_toggle_maximized(rubraview_listwin_t *lw, double view_w, double view_h) {
    if (!lw || lw->own_window) return;
    if (lw->maximized) {
        lw->maximized = false;
        lw->x = lw->restore_x;
        lw->y = lw->restore_y;
        lw->width = lw->restore_width;
        lw->height = lw->restore_height;
    } else {
        lw->restore_x = lw->x;
        lw->restore_y = lw->y;
        lw->restore_width = lw->width;
        lw->restore_height = lw->height;
        lw->maximized = true;
    }
    lw->dragging = false;
    lw->resizing = false;
    rubraview_listwin_place(lw, view_w, view_h);
}

rubraview_rect_t rubraview_listwin_rect(const rubraview_listwin_t *lw) {
    if (!lw) return (rubraview_rect_t){0};
    return (rubraview_rect_t){ lw->x, lw->y, lw->width, lw->height };
}

rubraview_rect_t rubraview_listwin_close_rect(const rubraview_listwin_t *lw) {
    if (!lw || lw->own_window) return (rubraview_rect_t){0};
    double s = lw->title_height;
    return (rubraview_rect_t){ lw->x + lw->width - s, lw->y, s, s };
}

rubraview_rect_t rubraview_listwin_resize_rect(const rubraview_listwin_t *lw) {
    if (!lw || lw->own_window) return (rubraview_rect_t){0};   /* RV-198: a book's list is sized too */
    double s = lw->title_height;
    return (rubraview_rect_t){ lw->x + lw->width - s * 3.0, lw->y, s, s };   /* RV-218: left of maximize */
}

rubraview_rect_t rubraview_listwin_maximize_rect(const rubraview_listwin_t *lw) {
    if (!lw || lw->own_window) return (rubraview_rect_t){0};
    double s = lw->title_height;
    return (rubraview_rect_t){ lw->x + lw->width - s * 2.0, lw->y, s, s };   /* RV-218: next to X, as Windows has it */
}

rubraview_rect_t rubraview_listwin_view_rect(const rubraview_listwin_t *lw) {
    if (!lw || !lw->has_view_toggle || lw->title_height <= 0.0 || lw->width <= 0.0) return (rubraview_rect_t){0};
    double pad = lw->title_height * 0.14;
    double right_edge = lw->own_window ? (lw->x + lw->width - pad) : (rubraview_listwin_resize_rect(lw).x - pad);
    double w = lw->view_toggle_width > 0.0 ? lw->view_toggle_width : lw->title_height * 2.6;
    double min_title = lw->row_height > 0.0 ? lw->row_height * 3.0 : lw->title_height * 2.4;
    double max_w = right_edge - (lw->x + min_title);
    if (max_w < lw->title_height * 1.4) max_w = right_edge - (lw->x + pad);
    if (max_w <= 0.0) return (rubraview_rect_t){0};
    if (w > max_w) w = max_w;
    return (rubraview_rect_t){ right_edge - w, lw->y + pad, w, lw->title_height - pad * 2.0 };
}

double rubraview_listwin_title_text_right(const rubraview_listwin_t *lw) {
    if (!lw) return 0.0;
    double right = lw->own_window ? lw->x + lw->width : rubraview_listwin_resize_rect(lw).x;
    if (lw->has_view_toggle) {
        rubraview_rect_t vr = rubraview_listwin_view_rect(lw);
        if (vr.width > 0.0) right = vr.x - lw->title_height * 0.14;
    }
    return right;
}

#define BAR_COUNT 7
static const rubraview_listwin_part_t BAR[BAR_COUNT] = {
    RUBRAVIEW_LISTWIN_ADD, RUBRAVIEW_LISTWIN_URL, RUBRAVIEW_LISTWIN_DEL, RUBRAVIEW_LISTWIN_SAVE, RUBRAVIEW_LISTWIN_LOAD,
    RUBRAVIEW_LISTWIN_PATHS, RUBRAVIEW_LISTWIN_APPLY,
};
static const rubraview_listwin_part_t ROW_PARTS[] = {
    RUBRAVIEW_LISTWIN_ROW_CHECK, RUBRAVIEW_LISTWIN_ROW_REMOVE, RUBRAVIEW_LISTWIN_ROW_UP, RUBRAVIEW_LISTWIN_ROW_DOWN,
};

rubraview_rect_t rubraview_listwin_bar_rect(const rubraview_listwin_t *lw, rubraview_listwin_part_t part) {
    if (!lw || !lw->editable) return (rubraview_rect_t){0};
    /* the box for all, in the rows' check column; the four buttons share the rest */
    if (part == RUBRAVIEW_LISTWIN_ALL) return (rubraview_rect_t){ lw->x, lw->y + lw->title_height, lw->row_height, lw->bar_height };
    double w = (lw->width - lw->row_height) / (double)BAR_COUNT;
    for (size_t i = 0; i < BAR_COUNT; ++i) {
        if (BAR[i] == part) return (rubraview_rect_t){ lw->x + lw->row_height + (double)i * w, lw->y + lw->title_height, w, lw->bar_height };
    }
    return (rubraview_rect_t){0};
}

/* 1.25.0: the tools row — .ext, the shape (RV-192), the filter (the widest), the sort, the order — under the bar. */
rubraview_rect_t rubraview_listwin_tool_rect(const rubraview_listwin_t *lw, rubraview_listwin_part_t part) {
    if (lw && lw->sort_only && !lw->editable) {   /* RV-399: a book's pages: the sort and the order alone, right under the title */
        double w = lw->width * 0.7;
        if (part == RUBRAVIEW_LISTWIN_SORT) return (rubraview_rect_t){ lw->x, lw->y + lw->title_height, w, lw->bar_height };
        if (part == RUBRAVIEW_LISTWIN_ORDER) return (rubraview_rect_t){ lw->x + w, lw->y + lw->title_height, lw->width - w, lw->bar_height };
        return (rubraview_rect_t){0};
    }
    if (!lw || !lw->editable || !lw->tools) return (rubraview_rect_t){0};
    static const struct { rubraview_listwin_part_t part; double share; } TOOLS[] = {
        { RUBRAVIEW_LISTWIN_EXT, 0.14 }, { RUBRAVIEW_LISTWIN_SHAPE, 0.16 }, { RUBRAVIEW_LISTWIN_FILTER, 0.36 }, { RUBRAVIEW_LISTWIN_SORT, 0.20 },
        { RUBRAVIEW_LISTWIN_ORDER, 0.14 },
    };
    double x = lw->x, y = lw->y + lw->title_height + lw->bar_height;
    for (size_t i = 0; i < sizeof(TOOLS) / sizeof(TOOLS[0]); ++i) {
        double w = lw->width * TOOLS[i].share;
        if (TOOLS[i].part == part) return (rubraview_rect_t){ x, y, w, lw->bar_height };
        x += w;
    }
    return (rubraview_rect_t){0};
}

size_t rubraview_listwin_rows_visible(const rubraview_listwin_t *lw) {
    double head = rubraview_listwin_head_height(lw);
    if (!lw || lw->row_height <= 0.0 || lw->height <= head) return 0;
    return (size_t)((lw->height - head) / lw->row_height);
}

double rubraview_listwin_row_text_x(const rubraview_listwin_t *lw) {
    if (!lw) return 0.0;
    return lw->x + (lw->editable ? lw->row_height * 4.0 : 0.0);
}

rubraview_rect_t rubraview_listwin_row_part_rect(const rubraview_listwin_t *lw, size_t index, size_t count,
                                                 rubraview_listwin_part_t part) {
    rubraview_rect_t row = rubraview_listwin_row_rect(lw, index, count);
    if (!lw || !lw->editable || row.width <= 0.0) return (rubraview_rect_t){0};
    for (size_t i = 0; i < 4; ++i) {
        if (ROW_PARTS[i] == part) return (rubraview_rect_t){ row.x + (double)i * lw->row_height, row.y, lw->row_height, row.height };
    }
    return (rubraview_rect_t){0};
}

size_t rubraview_listwin_insert_index(const rubraview_listwin_t *lw, double py, size_t count) {
    if (!lw || lw->row_height <= 0.0) return count;
    double top = lw->y + rubraview_listwin_head_height(lw);
    size_t rows = rubraview_listwin_rows_visible(lw);
    double at = (py - top) / lw->row_height + 0.5;
    size_t row = at <= 0.0 ? 0 : (size_t)at;
    if (row > rows) row = rows;
    size_t index = lw->first + row;
    return index > count ? count : index;
}

void rubraview_listwin_resize_begin(rubraview_listwin_t *lw, double px, double py) {
    if (!lw) return;
    lw->maximized = false;   /* RV-197: sized from the whole view */
    lw->resizing = true;
    lw->resize_dx = lw->x + lw->width - px;   /* the right edge from the pointer */
    lw->resize_dy = lw->y - py;               /* the top edge from the pointer */
    lw->resize_bottom = lw->y + lw->height;
}

void rubraview_listwin_resize_to(rubraview_listwin_t *lw, double px, double py, double view_w, double view_h) {
    if (!lw || !lw->resizing) return;
    double min_w = lw->row_height * (lw->editable ? 10.0 : 8.0);
    double min_h = rubraview_listwin_head_height(lw) + lw->row_height * 3.0;
    double bottom = lw->resize_bottom;
    if (bottom > view_h) bottom = view_h;
    /* Never past the view: the place rule would move the window instead of stopping it. */
    double right = clampd(px + lw->resize_dx, lw->x + (min_w < view_w - lw->x ? min_w : view_w - lw->x), view_w);
    double floor = lw->view_top > 0.0 && lw->view_top < bottom ? lw->view_top : 0.0;   /* RV-197: not under the title bar */
    double top = clampd(py + lw->resize_dy, floor, bottom - (min_h < bottom - floor ? min_h : bottom - floor));
    lw->width = right - lw->x > 1.0 ? right - lw->x : 1.0;
    lw->y = top;
    lw->height = bottom - top > 1.0 ? bottom - top : 1.0;
    rubraview_listwin_place(lw, view_w, view_h);
}

bool rubraview_list_move(size_t *order, size_t count, const bool *moving, size_t to) {
    if (!order || !moving) return false;
    if (to > count) to = count;
    size_t n = 0;
    for (size_t i = 0; i < to; ++i) if (!moving[i]) order[n++] = i;
    for (size_t i = 0; i < count; ++i) if (moving[i]) order[n++] = i;
    for (size_t i = to; i < count; ++i) if (!moving[i]) order[n++] = i;
    for (size_t i = 0; i < count; ++i) if (order[i] != i) return true;
    return false;
}

size_t rubraview_list_track_index(const size_t *order, size_t n, size_t current, bool *stayed) {
    if (stayed) *stayed = false;
    if (!order || n == 0) return SIZE_MAX;
    size_t after = SIZE_MAX;
    for (size_t i = 0; i < n; ++i) {
        if (order[i] == current) {
            if (stayed) *stayed = true;
            return i;
        }
        if (order[i] != SIZE_MAX && order[i] > current && after == SIZE_MAX) after = i;
    }
    return after != SIZE_MAX ? after : n - 1;
}

rubraview_rect_t rubraview_listwin_row_rect(const rubraview_listwin_t *lw, size_t index, size_t count) {
    size_t rows = rubraview_listwin_rows_visible(lw);
    if (!lw || index >= count || index < lw->first || index - lw->first >= rows) return (rubraview_rect_t){0};
    return (rubraview_rect_t){ lw->x, lw->y + rubraview_listwin_head_height(lw) + (double)(index - lw->first) * lw->row_height,
                               lw->width, lw->row_height };
}

rubraview_listwin_part_t rubraview_listwin_hit(const rubraview_listwin_t *lw, double px, double py, size_t count,
                                               size_t *out_index) {
    if (!lw || !lw->open || !rubraview_rect_contains(rubraview_listwin_rect(lw), px, py)) return RUBRAVIEW_LISTWIN_NONE;
    if (rubraview_rect_contains(rubraview_listwin_close_rect(lw), px, py)) return RUBRAVIEW_LISTWIN_CLOSE;
    if (rubraview_rect_contains(rubraview_listwin_resize_rect(lw), px, py)) return RUBRAVIEW_LISTWIN_RESIZE;
    if (rubraview_rect_contains(rubraview_listwin_maximize_rect(lw), px, py)) return RUBRAVIEW_LISTWIN_MAXIMIZE;
    if (rubraview_rect_contains(rubraview_listwin_view_rect(lw), px, py)) return RUBRAVIEW_LISTWIN_VIEW;
    if (py < lw->y + lw->title_height) return RUBRAVIEW_LISTWIN_TITLE;
    double head = rubraview_listwin_head_height(lw);
    if (py < lw->y + head) {
        if ((lw->tools && py >= lw->y + lw->title_height + lw->bar_height) || !lw->editable) {   /* 1.25.0: the tools row */
            static const rubraview_listwin_part_t PARTS[] = { RUBRAVIEW_LISTWIN_EXT, RUBRAVIEW_LISTWIN_SHAPE, RUBRAVIEW_LISTWIN_FILTER,
                                                              RUBRAVIEW_LISTWIN_SORT, RUBRAVIEW_LISTWIN_ORDER };
            for (size_t i = 0; i < sizeof(PARTS) / sizeof(PARTS[0]); ++i) if (rubraview_rect_contains(rubraview_listwin_tool_rect(lw, PARTS[i]), px, py)) return PARTS[i];
            return RUBRAVIEW_LISTWIN_BODY;
        }
        if (px < lw->x + lw->row_height) return RUBRAVIEW_LISTWIN_ALL;
        size_t b = (size_t)((px - lw->x - lw->row_height) / ((lw->width - lw->row_height) / (double)BAR_COUNT));
        return BAR[b < BAR_COUNT ? b : BAR_COUNT - 1];
    }
    size_t row = (size_t)((py - lw->y - head) / lw->row_height);
    size_t index = lw->first + row;
    if (row < rubraview_listwin_rows_visible(lw) && index < count) {
        if (out_index) *out_index = index;
        if (lw->editable && px < rubraview_listwin_row_text_x(lw)) {
            size_t b = (size_t)((px - lw->x) / lw->row_height);
            return ROW_PARTS[b < 4 ? b : 3];
        }
        return RUBRAVIEW_LISTWIN_ROW;
    }
    return RUBRAVIEW_LISTWIN_BODY;
}

static size_t last_first(const rubraview_listwin_t *lw, size_t count) {
    size_t rows = rubraview_listwin_rows_visible(lw);
    return count > rows ? count - rows : 0;
}

void rubraview_listwin_scroll(rubraview_listwin_t *lw, long rows, size_t count) {
    if (!lw) return;
    long first = (long)lw->first + rows;
    if (first < 0) first = 0;
    size_t f = (size_t)first, max = last_first(lw, count);
    lw->first = f > max ? max : f;
}

void rubraview_listwin_reveal(rubraview_listwin_t *lw, size_t index, size_t count) {
    if (!lw || index >= count) return;
    size_t rows = rubraview_listwin_rows_visible(lw);
    if (rows == 0) return;
    if (index < lw->first) lw->first = index;
    else if (index >= lw->first + rows) lw->first = index - rows + 1;
    size_t max = last_first(lw, count);
    if (lw->first > max) lw->first = max;
}

void rubraview_listwin_drag_begin(rubraview_listwin_t *lw, double px, double py) {
    if (!lw) return;
    if (lw->maximized) {   /* RV-197: back to its size, the title under the pointer where it was held */
        double at = lw->width > 0.0 ? (px - lw->x) / lw->width : 0.5;
        lw->maximized = false;
        lw->width = lw->restore_width;
        lw->height = lw->restore_height;
        lw->x = px - at * lw->width;
    }
    lw->dragging = true;
    lw->grab_dx = px - lw->x;
    lw->grab_dy = py - lw->y;
}

void rubraview_listwin_drag_to(rubraview_listwin_t *lw, double px, double py, double view_w, double view_h) {
    if (!lw || !lw->dragging) return;
    lw->x = px - lw->grab_dx;
    lw->y = py - lw->grab_dy;
    rubraview_listwin_place(lw, view_w, view_h);
}

/* ---- the file list window ---- */

rubraview_rect_t rubraview_filewin_layout(rubraview_listwin_t *lw, double client_w, double client_h, double dpi_scale) {
    rubraview_rect_t none = {0};
    if (!lw || client_w <= 0.0 || client_h <= 0.0) return none;
    if (dpi_scale <= 0.0) dpi_scale = 1.0;
    lw->title_height = 30.0 * dpi_scale;
    lw->row_height = 24.0 * dpi_scale;
    double list_w = clampd(client_w * 0.42, lw->row_height * 10.0, lw->row_height * 20.0);
    double preview_w = client_w - list_w;
    if (preview_w < lw->row_height * 6.0) {          /* too narrow for both: the list has it all */
        list_w = client_w;
        preview_w = 0.0;
    }
    lw->open = true;
    lw->placed = true;
    lw->own_window = true;
    lw->bar_height = 28.0 * dpi_scale;
    lw->x = 0.0;
    lw->y = 0.0;
    lw->width = list_w;
    lw->height = client_h;
    if (preview_w <= 0.0) return none;
    return (rubraview_rect_t){ list_w, 0.0, preview_w, client_h };
}

size_t rubraview_filewin_step(size_t selected, size_t current, long delta, size_t count) {
    if (count == 0) return SIZE_MAX;
    size_t from = selected < count ? selected : current < count ? current : 0;
    if (delta < 0) {
        size_t back = (size_t)(-delta);
        return back > from ? 0 : from - back;
    }
    size_t on = (size_t)delta;
    return on >= count - from ? count - 1 : from + on;
}

rubraview_rect_t rubraview_filewin_fit(rubraview_rect_t box, double w, double h, double margin) {
    rubraview_rect_t none = {0};
    double room_w = box.width - margin * 2.0, room_h = box.height - margin * 2.0;
    if (w <= 0.0 || h <= 0.0 || room_w <= 0.0 || room_h <= 0.0) return none;
    double scale = room_w / w < room_h / h ? room_w / w : room_h / h;
    if (scale > 1.0) scale = 1.0;
    double fw = w * scale, fh = h * scale;
    return (rubraview_rect_t){ box.x + (box.width - fw) * 0.5, box.y + (box.height - fh) * 0.5, fw, fh };
}

rubraview_list_row_kind_t rubraview_list_row_kind(proven_u8str_view_t name) {
    if (rubraview_glob_match_list(name, PROVEN_LIT("*.cbz;*.cb7;*.cbr;*.cbt"))) return RUBRAVIEW_LIST_ROW_COMIC;
    if (rubraview_glob_match_list(name, PROVEN_LIT(RUBRAVIEW_ARCHIVE_BOOKS ";*.7z.001"))) return RUBRAVIEW_LIST_ROW_ARCHIVE;   /* R383 */
    return RUBRAVIEW_LIST_ROW_FILE;
}

size_t rubraview_list_row_after(size_t row, size_t count, bool forward, bool round) {
    if (count == 0 || row >= count) return SIZE_MAX;
    if (forward && row + 1 < count) return row + 1;
    if (!forward && row > 0) return row - 1;
    if (!round || count < 2) return SIZE_MAX;
    return forward ? 0 : count - 1;
}

void rubraview_list_range_select(bool *checked, size_t checked_count,
                                 const size_t *map, size_t row_count,
                                 size_t *anchor, size_t *span_end,
                                 size_t target, bool additive) {
    if (!checked || !anchor || !span_end || row_count == 0 || target >= row_count) return;
    if (*anchor >= row_count) *anchor = target;
    size_t a = *anchor;
    size_t new_lo = a < target ? a : target;
    size_t new_hi = a < target ? target : a;
    if (!additive && *span_end < row_count) {
        size_t old_lo = a < *span_end ? a : *span_end;
        size_t old_hi = a < *span_end ? *span_end : a;
        for (size_t r = old_lo; r <= old_hi; ++r) {
            if (r >= new_lo && r <= new_hi) continue;
            size_t idx = map ? map[r] : r;
            if (idx < checked_count) checked[idx] = false;
        }
    }
    for (size_t r = new_lo; r <= new_hi; ++r) {
        size_t idx = map ? map[r] : r;
        if (idx < checked_count) checked[idx] = true;
    }
    *span_end = target;
}
