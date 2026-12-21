/* RV-371 (R410): the notices of this run, for the widget that shows them (noticelist.h). */
#include "rubraview/noticelist.h"

static rubraview_notice_t *slot(rubraview_noticelist_t *n, size_t i) { return &n->items[(n->start + i) % RUBRAVIEW_NOTICES_MAX]; }

const rubraview_notice_t *rubraview_noticelist_at(const rubraview_noticelist_t *n, size_t i) {
    if (!n || i >= n->count) return NULL;
    return &n->items[(n->start + i) % RUBRAVIEW_NOTICES_MAX];
}

/* At most `cap` bytes of `text`, not ending inside a UTF-8 character. */
static size_t whole_prefix(proven_u8str_view_t text, size_t cap) {
    if (text.size <= cap) return text.size;
    size_t k = cap;
    while (k > 0 && (text.ptr[k] & 0xC0u) == 0x80u) k--;
    return k;
}

uint64_t rubraview_noticelist_add(rubraview_noticelist_t *n, proven_u8str_view_t text, double now) {
    return rubraview_noticelist_add_at(n, text, now, 0);
}

uint64_t rubraview_noticelist_add_at(rubraview_noticelist_t *n, proven_u8str_view_t text, double now, int64_t wall) {
    if (!n) return 0;
    size_t len = whole_prefix(text, RUBRAVIEW_NOTICE_TEXT - 1);
    uint64_t serial = ++n->serial;
    if (n->minimised) n->unseen++;
    if (n->count > 0) {
        rubraview_notice_t *last = slot(n, n->count - 1);
        if (last->len == len && (len == 0 || proven_sys_mem_cmp(last->text, text.ptr, len) == 0)) {
            last->count++;
            last->when = now;
            last->wall = wall;
            last->serial = serial;
            return serial;
        }
    }
    if (n->count == RUBRAVIEW_NOTICES_MAX) { n->start = (n->start + 1) % RUBRAVIEW_NOTICES_MAX; n->count--; }
    rubraview_notice_t *it = slot(n, n->count++);
    if (len) proven_sys_mem_copy(it->text, text.ptr, len);
    it->text[len] = '\0';
    it->len = len;
    it->when = now;
    it->wall = wall;
    it->count = 1;
    it->serial = serial;
    if (n->scroll > 0.0) n->scroll += 1.0;   /* scrolled up: what is read stays where it is */
    return serial;
}

void rubraview_noticelist_minimise(rubraview_noticelist_t *n, bool minimised) {
    if (!n) return;
    n->minimised = minimised;
    if (!minimised) n->unseen = 0;
}

void rubraview_noticelist_scroll(rubraview_noticelist_t *n, double rows, size_t visible) {
    if (!n) return;
    double most = n->count > visible ? (double)(n->count - visible) : 0.0;
    double s = n->scroll + rows;
    n->scroll = s < 0.0 ? 0.0 : s > most ? most : s;
}

size_t rubraview_noticelist_first(const rubraview_noticelist_t *n, size_t visible) {
    if (!n || n->count <= visible) return 0;
    double most = (double)(n->count - visible);
    double s = n->scroll < 0.0 ? 0.0 : n->scroll > most ? most : n->scroll;
    return (size_t)(most - s + 0.5);
}

rubraview_rect_t rubraview_noticelist_browser_rect(double bar_top, double right, size_t rows, double row_h,
                                                   double head_h, double pad, double want_w) {
    double room_h = bar_top - 2.0 * pad, room_w = right - pad;
    double h = head_h + (double)rows * row_h + 2.0 * pad;
    if (room_h < head_h + 2.0 * pad || room_w <= 0.0) return (rubraview_rect_t){ 0 };
    if (h > room_h) h = room_h;
    double w = want_w < room_w ? want_w : room_w;
    return (rubraview_rect_t){ right - w, bar_top - pad - h, w, h };
}

rubraview_rect_t rubraview_noticelist_browser_top_rect(double bar_bottom, double right, double win_h, size_t rows,
                                                       double row_h, double head_h, double pad, double want_w) {
    double room_h = win_h - bar_bottom - 2.0 * pad, room_w = right - pad;
    double h = head_h + (double)rows * row_h + 2.0 * pad;
    if (room_h < head_h + 2.0 * pad || room_w <= 0.0) return (rubraview_rect_t){ 0 };
    if (h > room_h) h = room_h;
    double w = want_w < room_w ? want_w : room_w;
    return (rubraview_rect_t){ right - w, bar_bottom + pad, w, h };
}
