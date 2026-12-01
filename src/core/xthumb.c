#include "rubraview/xthumb.h"
#include "rubraview/avif_read.h"
#include "rubraview/glob.h"
#include "rubraview/path.h"
#include "rubraview/qoi.h"
#include "rubraview/sort.h"

/* RV-339 (R391): see xthumb.h. */

static bool begins(proven_mem_view_t b, const char *magic, size_t n) {
    return b.size >= n && proven_sys_mem_cmp(b.ptr, magic, n) == 0;
}

rubraview_xthumb_kind_t rubraview_xthumb_kind(proven_mem_view_t b) {
    if (begins(b, "\xFF\xD8\xFF", 3)) return RUBRAVIEW_XTHUMB_JPEG;
    if (begins(b, "\x89PNG\r\n\x1A\n", 8)) return RUBRAVIEW_XTHUMB_PNG;
    if (begins(b, "GIF87a", 6) || begins(b, "GIF89a", 6)) return RUBRAVIEW_XTHUMB_GIF;
    if (begins(b, "II*\0", 4) || begins(b, "MM\0*", 4)) return RUBRAVIEW_XTHUMB_TIFF;
    if (begins(b, "qoif", 4)) return RUBRAVIEW_XTHUMB_QOI;
    if (b.size >= 12 && rubraview_avif_is(b)) return RUBRAVIEW_XTHUMB_AVIF;
    if (begins(b, "BM", 2)) return RUBRAVIEW_XTHUMB_BMP;
    return RUBRAVIEW_XTHUMB_NONE;
}

/* ---- the archive's memory, counted: its index and names too, which max_memory does not cover ---- */

typedef struct budget { size_t used; } budget_t;
typedef struct block_head { alignas(max_align_t) size_t size; } block_head_t;

static void b_free(void *ctx, void *p) {
    if (!p) return;
    block_head_t *h = (block_head_t *)p - 1;
    ((budget_t *)ctx)->used -= h->size;
    rubraview_free(h);
}
static void *b_alloc(void *ctx, size_t n, size_t align) {
    budget_t *b = ctx;
    if (align > alignof(max_align_t) || n > RUBRAVIEW_XTHUMB_MAX_MEMORY - b->used) return NULL;
    block_head_t *h = rubraview_alloc(sizeof *h + n);
    if (!h) return NULL;
    h->size = n;
    b->used += n;
    return h + 1;
}
static void *b_realloc(void *ctx, void *p, size_t old_size, size_t n, size_t align) {
    (void)old_size;
    if (n == 0) { b_free(ctx, p); return NULL; }
    void *q = b_alloc(ctx, n, align);
    if (q && p) {
        size_t had = ((block_head_t *)p - 1)->size;
        proven_sys_mem_copy(q, p, had < n ? had : n);
        b_free(ctx, p);
    }
    return q;
}

/* ---- a page, up to a limit ---- */

typedef struct taken { uint8_t *data; size_t size, cap; int (*cancel)(void *); void *cancel_ctx; } taken_t;

static bool take(taken_t *t, const void *data, size_t n) {
    if (n > RUBRAVIEW_XTHUMB_MAX_BYTES - t->size) return false;
    if (t->size + n > t->cap) {
        size_t cap = t->cap ? t->cap : 1u << 20;
        while (cap < t->size + n) cap *= 2;
        uint8_t *more = rubraview_realloc((proven_mem_mut_t){ .ptr = t->data, .size = cap });
        if (!more) return false;
        t->data = more;
        t->cap = cap;
    }
    proven_sys_mem_copy(t->data + t->size, data, n);
    t->size += n;
    return true;
}
static fulta_arc_err_t sink(void *ctx, const void *data, size_t n) {
    taken_t *t = ctx;
    if (t->cancel && t->cancel(t->cancel_ctx)) return FULTA_ARC_ERR_CANCELLED;
    return take(t, data, n) ? FULTA_ARC_OK : FULTA_ARC_ERR_LIMIT;
}

/* ---- the source, stopped when the time is up ---- */

typedef struct timed { const fulta_arc_source_t *in; int (*cancel)(void *); void *cancel_ctx; } timed_t;

static fulta_arc_err_t timed_read(void *ctx, uint64_t at, void *buf, size_t n, size_t *got) {
    timed_t *t = ctx;
    *got = 0;
    if (t->cancel && t->cancel(t->cancel_ctx)) return FULTA_ARC_ERR_CANCELLED;
    return t->in->read_at(t->in->ctx, at, buf, n, got);
}

static bool first_page(fulta_arc_t *arc, size_t *out) {
    size_t best = SIZE_MAX, count = fulta_arc_count(arc);
    proven_u8str_view_t best_name = { 0 };
    for (size_t i = 0; i < count; ++i) {
        const fulta_arc_entry_t *e = fulta_arc_entry(arc, i);
        if (!e || (e->flags & (FULTA_ARC_ENTRY_DIR | FULTA_ARC_ENTRY_UNSUPPORTED))) continue;
        proven_u8str_view_t name = proven_u8str_view_from_cstr(e->name), base = rubraview_path_basename(name);
        if (base.size >= 2 && base.ptr[0] == '.' && base.ptr[1] == '_') continue;
        if (!rubraview_glob_match_list(base, PROVEN_LIT(RUBRAVIEW_XTHUMB_PAGES))) continue;
        /* rubraview_sort_items' order (PATH_NATURAL), ties and all */
        int cmp = best == SIZE_MAX ? -1 : rubraview_path_natcmp(name, best_name);
        if (cmp == 0) cmp = rubraview_str_natcmp(name, best_name);
        if (cmp == 0) cmp = rubraview_str_lexcmp(name, best_name);
        if (cmp < 0) { best = i; best_name = name; }
    }
    *out = best;
    return best != SIZE_MAX;
}

bool rubraview_xthumb_read(const fulta_arc_source_t *source, int (*cancel)(void *ctx), void *cancel_ctx, rubraview_xthumb_picture_t *out) {
    *out = (rubraview_xthumb_picture_t){ .entry = SIZE_MAX };
    uint8_t head[32];
    size_t have = 0;
    bool ok = source->read_at(source->ctx, 0, head, sizeof head, &have) == FULTA_ARC_OK && have >= 12 && have <= sizeof head;
    proven_mem_view_t h = { .ptr = head, .size = ok ? have : 0 };
    taken_t t = { .cancel = cancel, .cancel_ctx = cancel_ctx };
    if (ok && (begins(h, "PK\3\4", 4) || begins(h, "7z\xBC\xAF\x27\x1C", 6) || begins(h, "Rar!\x1A\x07", 6))) {
        budget_t budget = { 0 };
        timed_t timed = { .in = source, .cancel = cancel, .cancel_ctx = cancel_ctx };
        fulta_arc_source_t in = { .ctx = &timed, .size = source->size, .read_at = timed_read };
        fulta_arc_options_t options = {
            .max_dictionary = RUBRAVIEW_XTHUMB_MAX_MEMORY, .max_memory = RUBRAVIEW_XTHUMB_MAX_MEMORY,
            .allocator = { .alloc = b_alloc, .realloc = b_realloc, .free = b_free, .ctx = &budget },
            .cancel = cancel, .cancel_ctx = cancel_ctx,
        };
        fulta_arc_t *arc = NULL;
        ok = fulta_arc_open(&in, &options, &arc) == FULTA_ARC_OK && arc;
        if (ok) {
            fulta_arc_format_t f = fulta_arc_format(arc);
            ok = (f == FULTA_ARC_FORMAT_ZIP || f == FULTA_ARC_FORMAT_7Z || f == FULTA_ARC_FORMAT_RAR) && first_page(arc, &out->entry);
            if (ok) ok = fulta_arc_extract(arc, out->entry, &(fulta_arc_sink_t){ .ctx = &t, .write = sink }) == FULTA_ARC_OK;
            fulta_arc_close(arc);
        }
    } else if (ok) {
        rubraview_xthumb_kind_t k = rubraview_xthumb_kind(h);
        ok = (k == RUBRAVIEW_XTHUMB_QOI || k == RUBRAVIEW_XTHUMB_AVIF) && source->size <= RUBRAVIEW_XTHUMB_MAX_BYTES;
        t.cap = ok ? (size_t)source->size : 0;   /* 64 MB at most: read where it stays */
        t.data = ok ? rubraview_alloc(t.cap) : NULL;
        ok = ok && t.data;
        while (ok && t.size < t.cap) {
            size_t want = t.cap - t.size < (1u << 20) ? t.cap - t.size : 1u << 20, got = 0;
            ok = !(cancel && cancel(cancel_ctx)) && source->read_at(source->ctx, t.size, t.data + t.size, want, &got) == FULTA_ARC_OK &&
                 got > 0 && got <= want;
            t.size += ok ? got : 0;
        }
    }
    if (source->close) source->close(source->ctx);
    if (ok) out->kind = rubraview_xthumb_kind((proven_mem_view_t){ .ptr = t.data, .size = t.size });
    if (!ok || out->kind == RUBRAVIEW_XTHUMB_NONE) {
        rubraview_free(t.data);
        return false;
    }
    out->data = t.data;
    out->size = t.size;
    return true;
}

void rubraview_xthumb_fit(uint32_t w, uint32_t h, uint32_t side, uint32_t *out_w, uint32_t *out_h) {
    if (w > side || h > side) {
        uint64_t W = w, H = h;
        if (W >= H) { *out_w = side; *out_h = (uint32_t)((H * side + W / 2) / W); }
        else        { *out_h = side; *out_w = (uint32_t)((W * side + H / 2) / H); }
        if (*out_w == 0) *out_w = 1;
        if (*out_h == 0) *out_h = 1;
    } else { *out_w = w; *out_h = h; }
}

/* Each small pixel the mean of those it covers. `rgba`: red first; `multiply`: alpha not multiplied in yet. */
static void shrink(const uint8_t *src, uint32_t w, uint32_t h, uint8_t *dst, uint32_t dw, uint32_t dh, bool rgba, bool multiply) {
    for (uint32_t y = 0; y < dh; ++y) {
        uint32_t y0 = (uint32_t)((uint64_t)y * h / dh), y1 = (uint32_t)((uint64_t)(y + 1) * h / dh);
        for (uint32_t x = 0; x < dw; ++x) {
            uint32_t x0 = (uint32_t)((uint64_t)x * w / dw), x1 = (uint32_t)((uint64_t)(x + 1) * w / dw);
            uint64_t sum[4] = { 0 }, n = (uint64_t)(x1 - x0) * (y1 - y0);
            for (uint32_t sy = y0; sy < y1; ++sy) {
                const uint8_t *p = src + ((size_t)sy * w + x0) * 4;
                for (uint32_t sx = x0; sx < x1; ++sx, p += 4) {
                    uint32_t a = p[3];
                    for (int c = 0; c < 3; ++c) sum[c] += multiply ? (p[c] * a + 127) / 255 : p[c];
                    sum[3] += a;
                }
            }
            uint8_t *q = dst + ((size_t)y * dw + x) * 4;
            for (int c = 0; c < 4; ++c) q[rgba && c < 3 ? 2 - c : c] = (uint8_t)((sum[c] + n / 2) / n);
        }
    }
}

uint8_t *rubraview_xthumb_own(const rubraview_xthumb_picture_t *p, uint32_t side, uint32_t *out_w, uint32_t *out_h) {
    proven_mem_view_t bytes = { .ptr = p->data, .size = p->size };
    int32_t w = 0, h = 0, turn = 1;
    rubraview_avif_t *avif = NULL;
    bool qoi = p->kind == RUBRAVIEW_XTHUMB_QOI, ok = false;
    if (side == 0) return NULL;
    if (qoi) ok = rubraview_qoi_info(bytes, &w, &h);
    else if (p->kind == RUBRAVIEW_XTHUMB_AVIF) ok = (avif = rubraview_avif_open(bytes, 16384, &w, &h, NULL)) != NULL;
    ok = ok && w > 0 && h > 0 && (uint64_t)w * (uint64_t)h <= RUBRAVIEW_XTHUMB_OWN_PIXELS;
    uint8_t *big = ok ? rubraview_alloc((size_t)w * (size_t)h * 4) : NULL, *small = NULL, *out = NULL;
    if (big) ok = qoi ? rubraview_qoi_decode(bytes, big, (size_t)w * 4) : rubraview_avif_frame(avif, 0, big, (size_t)w * 4, true, NULL);
    if (avif) { turn = rubraview_avif_orientation(avif); rubraview_avif_close(avif); }
    if (big && ok) {
        rubraview_xthumb_fit((uint32_t)w, (uint32_t)h, side, out_w, out_h);
        small = rubraview_alloc((size_t)*out_w * *out_h * 4);
        if (small) {
            shrink(big, (uint32_t)w, (uint32_t)h, small, *out_w, *out_h, qoi, qoi);
            if (turn <= 1) { out = small; small = NULL; }
            else out = rubraview_xthumb_upright(small, out_w, out_h, turn);
        }
    }
    rubraview_free(big);
    rubraview_free(small);
    return out;
}

uint8_t *rubraview_xthumb_upright(const uint8_t *src, uint32_t *w, uint32_t *h, int32_t o) {
    uint32_t W = *w, H = *h, dw = o >= 5 && o <= 8 ? H : W, dh = o >= 5 && o <= 8 ? W : H;
    uint8_t *dst = rubraview_alloc((size_t)dw * dh * 4);
    if (!dst) return NULL;
    for (uint32_t y = 0; y < dh; ++y) for (uint32_t x = 0; x < dw; ++x) {
        uint32_t sx = x, sy = y;
        switch (o) {
            case 2: sx = W - 1 - x; break;
            case 3: sx = W - 1 - x; sy = H - 1 - y; break;
            case 4: sy = H - 1 - y; break;
            case 5: sx = y; sy = x; break;
            case 6: sx = y; sy = H - 1 - x; break;
            case 7: sx = W - 1 - y; sy = H - 1 - x; break;
            case 8: sx = W - 1 - y; sy = x; break;
            default: break;
        }
        const uint8_t *p = src + ((size_t)sy * W + sx) * 4;
        uint8_t *q = dst + ((size_t)y * dw + x) * 4;
        for (int c = 0; c < 4; ++c) q[c] = p[c];
    }
    *w = dw;
    *h = dh;
    return dst;
}

/* The word at *at, up to `sep`; false past the end. */
static bool word_of(proven_u8str_view_t list, char sep, size_t *at, proven_u8str_view_t *out) {
    if (*at >= list.size) return false;
    size_t end = *at;
    while (end < list.size && list.ptr[end] != (proven_byte_t)sep) end++;
    *out = (proven_u8str_view_t){ .ptr = list.ptr + *at, .size = end - *at };
    *at = end + 1;
    return true;
}

bool rubraview_xthumb_types(proven_u8str_view_t words, char out[40]) {
    const proven_u8str_view_t every = PROVEN_LIT(RUBRAVIEW_XTHUMB_EXTS);
    proven_u8str_view_t w, e;
    bool all = proven_u8str_view_eq(words, PROVEN_LIT("all"));
    out[0] = 0;
    if (proven_u8str_view_eq(words, PROVEN_LIT("none"))) return true;
    if (words.size == 0) return false;
    for (size_t at = 0; !all && word_of(words, ',', &at, &w);) {
        bool known = false;
        for (size_t i = 0; word_of(every, ';', &i, &e);) known = known || proven_u8str_view_eq(w, e);
        if (!known) return false;
    }
    size_t n = 0;
    for (size_t i = 0; word_of(every, ';', &i, &e);) {
        bool want = all;
        for (size_t at = 0; !want && word_of(words, ',', &at, &w);) want = proven_u8str_view_eq(w, e);
        if (!want || n + e.size + 2 > 40) continue;
        if (n > 0) out[n++] = ';';
        proven_sys_mem_copy(out + n, e.ptr, e.size);
        n += e.size;
        out[n] = 0;
    }
    return true;
}
