/* SPDX-License-Identifier: MIT */
/* codecs.c - FultaArc: pull-stream wrappers over the vendored decoders (bzip2 1.0.8, LZMA SDK, zstd 1.5.7) and the
 * filters.
 * MIT. Formats: codec-bzip2.md, codec-lzma.md, codec-ppmd7.md, codec-filters.md. */
#include "../core/internal.h"

#include "bzlib.h"
#include "Bra.h"
#include "Delta.h"
#include "Lzma2Dec.h"
#include "LzmaDec.h"
#include "Ppmd7.h"
#define ZSTD_STATIC_LINKING_ONLY   /* for ZSTD_customMem + ZSTD_createDStream_advanced (the custom-allocator hook) */
#include "zstd.h"

#include <stdlib.h>

#define INBUF 65536

/* A per-decode bridge from the LZMA SDK's ISzAlloc to the archive's codec memory budget, which is a
 * proven_allocator_t (fa_budget_as_allocator). The ISzAlloc vtable is the first member so an ISzAllocPtr casts
 * straight back to it. The SAME instance is handed to every *_Allocate and its matching *_Free and lives in the
 * decoder's own state for the decoder's lifetime; the budget's blocks never leave this hook pair, so they never
 * meet fa_release. When an archive supplies no budget (a direct call without limits), the bridge carries
 * its own unlimited `fallback` so the allocator is always a real fa_budget_t. */
typedef struct { ISzAlloc vt; fa_budget_t *b; fa_budget_t fallback; } fa_sz_alloc_t;
static void *sz_balloc(ISzAllocPtr p, size_t n) {
    proven_allocator_t a = fa_budget_as_allocator(((const fa_sz_alloc_t *)p)->b);
    proven_result_mem_mut_t r = a.alloc_fn(a.ctx, n ? n : 1, FA_ALIGN);
    return r.err == PROVEN_OK ? r.value.ptr : NULL;
}
static void sz_bfree(ISzAllocPtr p, void *a_) {
    proven_allocator_t a = fa_budget_as_allocator(((const fa_sz_alloc_t *)p)->b);
    a.free_fn(a.ctx, a_);
}
static void sz_init(fa_sz_alloc_t *s, const fa_limits_t *lim) {
    s->vt.Alloc = sz_balloc;
    s->vt.Free = sz_bfree;
    s->fallback = (fa_budget_t){ .backing = proven_heap_allocator() };   /* always valid; used when no archive budget */
    s->b = (lim && lim->budget) ? lim->budget : &s->fallback;
}
/* A codec reported out of memory: report LIMIT when the budget was the cause, NOMEM otherwise. */
static fulta_arc_err_t budget_mem_err(const fa_budget_t *b) {
    return (b && b->exceeded) ? FULTA_ARC_ERR_LIMIT : FULTA_ARC_ERR_NOMEM;
}
static fulta_arc_err_t mem_err(const fa_limits_t *lim) {
    return budget_mem_err(lim ? lim->budget : NULL);
}

/* bzip2 (bzalloc(opaque,items,size)/bzfree) and zstd (customAlloc(opaque,size)/customFree) bridge to the same
 * fa_budget_as_allocator trait as the LZMA SDK hook; `opaque` is the fa_budget_t* the codec frees back through. */
static void *bz_balloc(void *opaque, int items, int size) {
    if (items <= 0 || size <= 0) return NULL;
    proven_allocator_t a = fa_budget_as_allocator(opaque);
    proven_result_mem_mut_t r = a.alloc_fn(a.ctx, (size_t)items * (size_t)size, FA_ALIGN);
    return r.err == PROVEN_OK ? r.value.ptr : NULL;
}
static void bz_bfree(void *opaque, void *p) {
    proven_allocator_t a = fa_budget_as_allocator(opaque);
    a.free_fn(a.ctx, p);
}
static void *zstd_balloc(void *opaque, size_t n) {
    proven_allocator_t a = fa_budget_as_allocator(opaque);
    proven_result_mem_mut_t r = a.alloc_fn(a.ctx, n ? n : 1, FA_ALIGN);
    return r.err == PROVEN_OK ? r.value.ptr : NULL;
}
static void zstd_bfree(void *opaque, void *p) {
    proven_allocator_t a = fa_budget_as_allocator(opaque);
    a.free_fn(a.ctx, p);
}
/* Pick the active budget for a decode: the archive's, or a decoder-owned unlimited fallback when called without
 * limits. The returned pointer is stable for the decoder's lifetime (archive budget on the handle, or `*fallback`
 * which lives in the decoder's own state). */
static fa_budget_t *budget_of(const fa_limits_t *lim, fa_budget_t *fallback) {
    *fallback = (fa_budget_t){ .backing = proven_heap_allocator() };
    return (lim && lim->budget) ? lim->budget : fallback;
}

/* bzip2 needs this when built with BZ_NO_STDIO */
void bz_internal_error(int errcode) { (void)errcode; abort(); }

/* ---- input buffer shared by the wrappers --------------------------------------------------------------------- */

typedef struct inbuf {
    proven_allocator_t alloc;   /* the input's: data lives here, and outlives the input at inbuf_free */
    fa_stream_t *src;
    uint8_t *data;
    size_t pos, len;
    bool eof;
} inbuf_t;

static fulta_arc_err_t inbuf_fill(inbuf_t *b) {
    if (b->pos < b->len || b->eof) return FULTA_ARC_OK;
    size_t got = 0;
    fulta_arc_err_t e = b->src->read(b->src, b->data, INBUF, &got);
    if (e) return e;
    b->pos = 0;
    b->len = got;
    if (!got) b->eof = true;
    return FULTA_ARC_OK;
}

static fulta_arc_err_t inbuf_init(inbuf_t *b, fa_stream_t *src) {
    b->src = src;
    b->alloc = src->alloc;
    b->data = fa_alloc(b->alloc, INBUF);
    b->pos = b->len = 0;
    b->eof = false;
    return b->data ? FULTA_ARC_OK : FULTA_ARC_ERR_NOMEM;
}

static void inbuf_free(inbuf_t *b) {
    fa_stream_destroy(b->src);
    fa_release(b->alloc, b->data);
}

/* ---- bzip2 (standard; one or more concatenated streams) ------------------------------------------------------ */

typedef struct bz_stream_w {
    fa_stream_t base;
    inbuf_t in;
    bz_stream bz;
    bool open, ended;
    uint64_t out_size, produced;
    fa_budget_t *bptr;        /* the active codec budget (archive's, or &fallback) */
    fa_budget_t fallback;     /* used when fa_dec_bzip2 is called without a budget */
    fulta_arc_err_t err;      /* sticky: found after bytes a read already holds, given on the next */
    fa_damage_t *damage;      /* lim->damage: the output is the entry, streams are its checked units */
    uint64_t vbase, sbytes;   /* the bytes of the streams that ended well; this stream's bytes so far */
} bz_w_t;

/* bzip2 adopts the default allocator only when bzalloc == NULL, so these must be set before every
 * BZ2_bzDecompressInit -- including the re-init after memset on a concatenated stream. */
static void bz_set_alloc(bz_w_t *z) {
    z->bz.bzalloc = bz_balloc;
    z->bz.bzfree = bz_bfree;
    z->bz.opaque = z->bptr;
}

/* An error after this read has bytes: they go out first, the error on the next read (as the parallel parts do). */
#define BZ_FAIL(e_) do { fulta_arc_err_t fe_ = (e_);                                          \
        fa_damage_note(z->damage, fe_, z->vbase);                                         \
        if (*got) { z->err = fe_; z->produced += *got; return FULTA_ARC_OK; }              \
        return fe_; } while (0)

static fulta_arc_err_t bz_read(fa_stream_t *s, void *buf, size_t n, size_t *got) {
    bz_w_t *z = (bz_w_t *)s;
    *got = 0;
    if (z->err) return z->err;
    if (z->out_size != UINT64_MAX && n > z->out_size - z->produced) n = (size_t)(z->out_size - z->produced);
    while (*got < n) {
        if (z->ended) {
            /* another stream may follow (pbzip2-style concatenation) */
            fulta_arc_err_t e = inbuf_fill(&z->in);
            if (e) BZ_FAIL(e);
            if (z->in.pos >= z->in.len) break;
            if (z->in.data[z->in.pos] != 'B') break;
            BZ2_bzDecompressEnd(&z->bz);
            memset(&z->bz, 0, sizeof z->bz);
            bz_set_alloc(z);                          /* restore the budget hooks the memset cleared */
            if (BZ2_bzDecompressInit(&z->bz, 0, 0) != BZ_OK) { z->open = false; BZ_FAIL(budget_mem_err(z->bptr)); }
            z->ended = false;
        }
        fulta_arc_err_t e = inbuf_fill(&z->in);
        if (e) BZ_FAIL(e);
        z->bz.next_in = (char *)z->in.data + z->in.pos;
        z->bz.avail_in = (unsigned)(z->in.len - z->in.pos);
        z->bz.next_out = (char *)buf + *got;
        size_t want = n - *got;
        z->bz.avail_out = want > 0x40000000 ? 0x40000000u : (unsigned)want;
        unsigned before_in = z->bz.avail_in, before_out = z->bz.avail_out;
        int r = BZ2_bzDecompress(&z->bz);
        z->in.pos += before_in - z->bz.avail_in;
        *got += before_out - z->bz.avail_out;
        z->sbytes += before_out - z->bz.avail_out;
        if (r == BZ_STREAM_END) {                    /* the stream's combined CRC matched: its bytes are checked */
            z->ended = true;
            z->vbase += z->sbytes;
            z->sbytes = 0;
            continue;
        }
        if (r != BZ_OK) BZ_FAIL(r == BZ_MEM_ERROR ? budget_mem_err(z->bptr) : FULTA_ARC_ERR_CORRUPT);
        if (before_in == z->bz.avail_in && before_out == z->bz.avail_out) {
            if (z->in.eof) { if (*got) break; BZ_FAIL(FULTA_ARC_ERR_TRUNCATED); }
            if (z->in.pos < z->in.len) BZ_FAIL(FULTA_ARC_ERR_CORRUPT);
        }
    }
    z->produced += *got;
    if (!*got && z->out_size != UINT64_MAX && z->produced < z->out_size) return FULTA_ARC_ERR_TRUNCATED;
    return FULTA_ARC_OK;
}

static void bz_destroy(fa_stream_t *s) {
    bz_w_t *z = (bz_w_t *)s;
    if (z->open) BZ2_bzDecompressEnd(&z->bz);
    inbuf_free(&z->in);
    fa_release(s->alloc, z);
}

void fa_dec_bzip2_base(fa_stream_t *d, uint64_t verified) { ((bz_w_t *)d)->vbase = verified; }

fulta_arc_err_t fa_dec_bzip2(fa_stream_t *in, uint64_t out_size, const fa_limits_t *lim, fa_stream_t **out) {
    proven_allocator_t a = in->alloc;
    bz_w_t *z = fa_zalloc(a, 1, sizeof *z);
    if (!z) { fa_stream_destroy(in); return FULTA_ARC_ERR_NOMEM; }
    if (inbuf_init(&z->in, in)) { fa_release(a, z->in.data); fa_release(a, z); fa_stream_destroy(in); return FULTA_ARC_ERR_NOMEM; }
    z->bptr = budget_of(lim, &z->fallback);
    bz_set_alloc(z);
    if (BZ2_bzDecompressInit(&z->bz, 0, 0) != BZ_OK) { fulta_arc_err_t e = budget_mem_err(z->bptr); inbuf_free(&z->in); fa_release(a, z); return e; }
    z->open = true;
    z->out_size = out_size;
    z->damage = lim ? lim->damage : NULL;
    z->base.alloc = a;
    z->base.read = bz_read;
    z->base.destroy = bz_destroy;
    *out = &z->base;
    return FULTA_ARC_OK;
}

/* ---- one bzip2 stream as a parallel part (RFC-0005, D-064) --------------------------------------------------- *
 * The decoder allocates only when it reads the stream header ("BZh" and the block size): fa_bz_part_new feeds those
 * 4 bytes on the calling thread, then swaps in an allocator that refuses, so a worker that runs fa_bz_part_run can
 * never reach the caller's allocator. fa_bz_part_free releases through the budget as usual. */

struct fa_bz_part {
    bz_stream bz;
    fa_budget_t *bptr;
    fa_budget_t fallback;
};

static void *bz_refuse(void *opaque, int items, int size) { (void)opaque; (void)items; (void)size; return NULL; }

uint64_t fa_bz_part_window(uint8_t level) { return (uint64_t)(level - '0') * 100000u * 4u + (UINT64_C(64) << 10); }

fulta_arc_err_t fa_bz_part_new(proven_allocator_t a, const fa_limits_t *lim, const uint8_t hdr[4],
                               fa_bz_part_t **out) {
    *out = NULL;
    fa_bz_part_t *b = fa_zalloc(a, 1, sizeof *b);
    if (!b) return FULTA_ARC_ERR_NOMEM;
    b->bptr = budget_of(lim, &b->fallback);
    b->bz.bzalloc = bz_balloc;
    b->bz.bzfree = bz_bfree;
    b->bz.opaque = b->bptr;
    if (BZ2_bzDecompressInit(&b->bz, 0, 0) != BZ_OK) {
        fulta_arc_err_t e = budget_mem_err(b->bptr);
        fa_release(a, b);
        return e;
    }
    char h[4];
    memcpy(h, hdr, 4);
    char o;
    b->bz.next_in = h;
    b->bz.avail_in = 4;
    b->bz.next_out = &o;
    b->bz.avail_out = 0;
    int r = BZ2_bzDecompress(&b->bz);                   /* reads the header: the block buffers are allocated here */
    b->bz.bzalloc = bz_refuse;
    if (r != BZ_OK || b->bz.avail_in) {
        fulta_arc_err_t e = r == BZ_MEM_ERROR ? budget_mem_err(b->bptr) : FULTA_ARC_ERR_CORRUPT;
        BZ2_bzDecompressEnd(&b->bz);
        fa_release(a, b);
        return e;
    }
    *out = b;
    return FULTA_ARC_OK;
}

int fa_bz_part_run(fa_bz_part_t *b, const uint8_t *in, size_t in_len, size_t *in_pos, uint8_t *out, size_t cap,
                   size_t *out_len) {
    size_t left = in_len - *in_pos;
    b->bz.next_in = (char *)(uintptr_t)(in + *in_pos);
    b->bz.avail_in = left > 0x40000000 ? 0x40000000u : (unsigned)left;
    b->bz.next_out = (char *)out;
    b->bz.avail_out = cap > 0x40000000 ? 0x40000000u : (unsigned)cap;
    unsigned ai = b->bz.avail_in, ao = b->bz.avail_out;
    int r = BZ2_bzDecompress(&b->bz);
    *in_pos += ai - b->bz.avail_in;
    *out_len = ao - b->bz.avail_out;
    if (r == BZ_STREAM_END) return *in_pos == in_len ? FA_BZ_END : FA_BZ_FAIL;   /* exactly up to the next stream */
    if (r != BZ_OK) return FA_BZ_FAIL;
    if (!b->bz.avail_out) return FA_BZ_MORE;
    if (*in_pos < in_len) return FA_BZ_MORE;           /* more than 1 GiB of input in one call */
    return FA_BZ_FAIL;                                  /* the input ended before the stream did */
}

void fa_bz_part_free(proven_allocator_t a, fa_bz_part_t *b) {
    if (!b) return;
    BZ2_bzDecompressEnd(&b->bz);
    fa_release(a, b);
}

/* ---- LZMA and LZMA2 ------------------------------------------------------------------------------------------ */

typedef struct lzma_w {
    fa_stream_t base;
    inbuf_t in;
    bool is2;
    CLzmaDec dec;
    CLzma2Dec dec2;
    fa_sz_alloc_t sz;
    uint64_t out_size, produced;
    bool finished;
} lzma_w_t;

static fulta_arc_err_t lzma_read(fa_stream_t *s, void *buf, size_t n, size_t *got) {
    lzma_w_t *z = (lzma_w_t *)s;
    *got = 0;
    if (z->out_size != UINT64_MAX && n > z->out_size - z->produced) n = (size_t)(z->out_size - z->produced);
    while (*got < n && !z->finished) {
        fulta_arc_err_t e = inbuf_fill(&z->in);
        if (e) return e;
        SizeT outlen = n - *got, inlen = z->in.len - z->in.pos;
        ELzmaStatus st;
        ELzmaFinishMode fm = LZMA_FINISH_ANY;
        SRes r = z->is2 ? Lzma2Dec_DecodeToBuf(&z->dec2, (Byte *)buf + *got, &outlen, z->in.data + z->in.pos, &inlen,
                                               fm, &st)
                        : LzmaDec_DecodeToBuf(&z->dec, (Byte *)buf + *got, &outlen, z->in.data + z->in.pos, &inlen,
                                              fm, &st);
        z->in.pos += inlen;
        *got += outlen;
        if (r != SZ_OK) return r == SZ_ERROR_MEM ? budget_mem_err(z->sz.b) : FULTA_ARC_ERR_CORRUPT;
        if (st == LZMA_STATUS_FINISHED_WITH_MARK) { z->finished = true; break; }
        if (inlen == 0 && outlen == 0) {
            if (z->in.eof) {
                if (z->out_size == UINT64_MAX && st == LZMA_STATUS_MAYBE_FINISHED_WITHOUT_MARK) { z->finished = true; break; }
                return *got ? FULTA_ARC_OK : FULTA_ARC_ERR_TRUNCATED;
            }
            if (z->in.pos < z->in.len) return FULTA_ARC_ERR_CORRUPT;
        }
    }
    z->produced += *got;
    if (!*got && z->out_size != UINT64_MAX && z->produced < z->out_size) return FULTA_ARC_ERR_TRUNCATED;
    return FULTA_ARC_OK;
}

/* the input read ahead past the LZMA/LZMA2 end (an end marker or the LZMA2 end byte): still in the buffer */
static fulta_arc_err_t lzma_unused(fa_stream_t *s, fa_buf_t *out) {
    lzma_w_t *z = (lzma_w_t *)s;
    if (z->in.pos >= z->in.len) return FULTA_ARC_OK;
    return fa_buf_append(out, fa_bytes(z->in.data + z->in.pos, z->in.len - z->in.pos));
}

static void lzma_destroy(fa_stream_t *s) {
    lzma_w_t *z = (lzma_w_t *)s;
    if (z->is2) Lzma2Dec_Free(&z->dec2, &z->sz.vt);
    else LzmaDec_Free(&z->dec, &z->sz.vt);
    inbuf_free(&z->in);
    fa_release(s->alloc, z);
}

static uint64_t max_dict(const fa_limits_t *lim) {
    return lim && lim->max_dictionary ? lim->max_dictionary : (UINT64_C(1) << 30);
}

fulta_arc_err_t fa_dec_lzma(fa_stream_t *in, const uint8_t props[5], uint64_t out_size, const fa_limits_t *lim,
                            fa_stream_t **out) {
    return fa_dec_lzma_hint(in, props, out_size, out_size, lim, out);
}

fulta_arc_err_t fa_dec_lzma_hint(fa_stream_t *in, const uint8_t props[5], uint64_t out_size, uint64_t size_hint,
                                 const fa_limits_t *lim, fa_stream_t **out) {
    proven_allocator_t a = in->alloc;
    uint32_t dict = fa_le32(props + 1);
    if (dict > max_dict(lim) && (size_hint == UINT64_MAX || size_hint > max_dict(lim))) {
        fa_stream_destroy(in);
        return FULTA_ARC_ERR_LIMIT;
    }
    lzma_w_t *z = fa_zalloc(a, 1, sizeof *z);
    if (!z || inbuf_init(&z->in, in)) {
        if (z) fa_release(a, z->in.data);
        fa_release(a, z);
        fa_stream_destroy(in);
        return FULTA_ARC_ERR_NOMEM;
    }
    /* the window need not exceed the output: allocate min(dictionary, output size) */
    uint8_t p2[5];
    memcpy(p2, props, 5);
    if (size_hint != UINT64_MAX && size_hint < dict) {
        uint32_t d = size_hint < 4096 ? 4096u : (uint32_t)size_hint;
        fa_put_le32(p2 + 1, d);
    }
    sz_init(&z->sz, lim);
    LzmaDec_CONSTRUCT(&z->dec);
    SRes r = LzmaDec_Allocate(&z->dec, p2, 5, &z->sz.vt);
    if (r != SZ_OK) {
        inbuf_free(&z->in);
        fa_release(a, z);
        return r == SZ_ERROR_MEM ? mem_err(lim) : FULTA_ARC_ERR_UNSUPPORTED;
    }
    LzmaDec_Init(&z->dec);
    z->out_size = out_size;
    z->base.alloc = a;
    z->base.read = lzma_read;
    z->base.destroy = lzma_destroy;
    z->base.unused = lzma_unused;
    *out = &z->base;
    return FULTA_ARC_OK;
}

fulta_arc_err_t fa_dec_lzma2(fa_stream_t *in, uint8_t prop, uint64_t out_size, const fa_limits_t *lim,
                             fa_stream_t **out) {
    return fa_dec_lzma2_hint(in, prop, out_size, out_size, lim, out);
}

/* the parts route below (D-068) */
#define L2_PART_MIN (UINT64_C(1) << 20)
#define L2_PART_OUT (UINT64_C(256) << 20)              /* 7-Zip's default blocks are 128 MiB; past this, one thread */
#define L2_READ 65536
#define L2_PROBS 65536                                  /* a decoder's probabilities for lc + lp = 4: about 28 KiB */

/* The one-thread LZMA2 decoder with the dictionary property `p` as given (already fitted to the output). */
static fulta_arc_err_t lzma2_new(fa_stream_t *in, uint8_t p, uint64_t out_size, const fa_limits_t *lim,
                                 fa_stream_t **out) {
    proven_allocator_t a = in->alloc;
    lzma_w_t *z = fa_zalloc(a, 1, sizeof *z);
    if (!z || inbuf_init(&z->in, in)) {
        if (z) fa_release(a, z->in.data);
        fa_release(a, z);
        fa_stream_destroy(in);
        return FULTA_ARC_ERR_NOMEM;
    }
    z->is2 = true;
    sz_init(&z->sz, lim);
    Lzma2Dec_CONSTRUCT(&z->dec2);
    SRes r = Lzma2Dec_Allocate(&z->dec2, p, &z->sz.vt);
    if (r != SZ_OK) {
        inbuf_free(&z->in);
        fa_release(a, z);
        return r == SZ_ERROR_MEM ? mem_err(lim) : FULTA_ARC_ERR_UNSUPPORTED;
    }
    Lzma2Dec_Init(&z->dec2);
    z->out_size = out_size;
    z->base.alloc = a;
    z->base.read = lzma_read;
    z->base.destroy = lzma_destroy;
    z->base.unused = lzma_unused;
    *out = &z->base;
    return FULTA_ARC_OK;
}

static fulta_arc_err_t l2p_new(fa_stream_t *in, uint8_t p, uint64_t out_size, const fa_limits_t *lim,
                               fa_stream_t **out);

fulta_arc_err_t fa_dec_lzma2_hint(fa_stream_t *in, uint8_t prop, uint64_t out_size, uint64_t size_hint,
                                  const fa_limits_t *lim, fa_stream_t **out) {
    if (prop > 40) { fa_stream_destroy(in); return FULTA_ARC_ERR_UNSUPPORTED; }
    uint64_t dict = prop == 40 ? 0xFFFFFFFFu : (uint64_t)(2 | (prop & 1)) << (prop / 2 + 11);
    if (dict > max_dict(lim) && (size_hint == UINT64_MAX || size_hint > max_dict(lim))) {
        fa_stream_destroy(in);
        return FULTA_ARC_ERR_LIMIT;
    }
    uint8_t p = prop;
    if (size_hint != UINT64_MAX && size_hint < dict) {
        /* smallest property whose dictionary still holds the whole output */
        for (p = 0; p < 40; p++)
            if (((uint64_t)(2 | (p & 1)) << (p / 2 + 11)) >= size_hint) break;
    }
    if (lim && out_size != UINT64_MAX && size_hint > 2 * L2_PART_MIN && fa_par_threads(lim->threads) && !lim->lenient && !lim->peek &&
        !lim->damage) {
        *out = NULL;
        fulta_arc_err_t e = l2p_new(in, p, out_size, lim, out);
        if (e || *out) return e;                        /* no pool to be had: one thread, as below */
    }
    return lzma2_new(in, p, out_size, lim, out);
}

/* ---- LZMA2 in parts between dictionary resets (RFC-0005 phase 3, D-068; the argument is the plan's E.2) ------
 * The calling thread reads the input and walks its chunk headers. A part runs from one dictionary reset (control
 * 0x01, or an LZMA chunk of 0xE0 and above) to the next one at least L2_PART_MIN bytes of output later; a worker
 * decodes it with a fresh CLzma2Dec of the same property, whose window is the part's output buffer. A part's bytes
 * are given only once all of it held. Everything else (the stream's last part and its end byte, anything that does
 * not parse, does not fit or fails) goes to the one-thread decoder made at the start, fed the bytes held from that
 * part's start on and then the rest of the input. */

typedef struct l2_part {
    fa_task_t task;                                     /* first: the pool hands the task back */
    uint8_t *in;
    size_t in_len;
    uint8_t *out;
    size_t out_len, given;
    CLzma2Dec dec;                                      /* its probabilities from sz, allocated by the calling thread */
    fa_sz_alloc_t sz;
    bool probs, held;
    uint64_t cost;
} l2_part_t;

/* What the one-thread decoder reads: the held buffers in order, then the input (or the error reading it gave). */
typedef struct l2_pre {
    fa_stream_t base;
    uint8_t **buf;
    size_t *len;
    unsigned n, cap, i;
    size_t pos;
    fa_stream_t *in;
    fulta_arc_err_t in_err;                             /* the input's read failed while the walk read it */
} l2_pre_t;

typedef struct l2p {
    fa_stream_t base;
    fa_limits_t lim;
    fa_stream_t *in;                                    /* until it is handed over */
    uint8_t prop;
    uint64_t out_size, produced, parted;                /* given so far; the output of the parts made */
    fa_par_t *par;
    l2_part_t **slot;
    unsigned cap, head, count;
    uint64_t used;
    uint8_t *w;                                         /* bytes read and not in a part, from a reset chunk on */
    size_t wlen, wcap, walked;                          /* walked: the chunks parsed, to a chunk boundary */
    uint64_t wout;                                      /* their output */
    bool eof, stop, wait;                               /* wait: no room to read on until a part ahead is done */
    fulta_arc_err_t in_err;
    fa_stream_t *fb;                                    /* the one-thread decoder, made first, fed at the handover */
    l2_pre_t *pre;
    bool handed;
    fulta_arc_err_t err;
} l2p_t;

static fulta_arc_err_t l2_pre_read(fa_stream_t *s, void *buf, size_t n, size_t *got) {
    l2_pre_t *q = (l2_pre_t *)s;
    *got = 0;
    while (q->i < q->n) {
        size_t k = q->len[q->i] - q->pos;
        if (!k) { q->i++; q->pos = 0; continue; }
        if (k > n) k = n;
        memcpy(buf, q->buf[q->i] + q->pos, k);
        q->pos += k;
        *got = k;
        return FULTA_ARC_OK;
    }
    if (q->in_err) return q->in_err;
    return q->in ? q->in->read(q->in, buf, n, got) : FULTA_ARC_OK;
}

static void l2_pre_destroy(fa_stream_t *s) {
    l2_pre_t *q = (l2_pre_t *)s;
    for (unsigned i = 0; i < q->n; i++) fa_release(s->alloc, q->buf[i]);
    fa_release(s->alloc, q->buf);
    fa_release(s->alloc, q->len);
    fa_stream_destroy(q->in);
    fa_stream_release(s);
}

static bool l2_pre_add(l2_pre_t *q, uint8_t *b, size_t len) {   /* takes b; false (b freed) on no memory */
    proven_allocator_t a = q->base.alloc;
    if (!len) { fa_release(a, b); return true; }
    if (q->n == q->cap) {
        unsigned nc = q->cap ? q->cap * 2 : 8;
        uint8_t **nb = fa_resize(a, q->buf, q->cap * sizeof *nb, nc * sizeof *nb);
        if (!nb) { fa_release(a, b); return false; }
        q->buf = nb;
        size_t *nl = fa_resize(a, q->len, q->cap * sizeof *nl, nc * sizeof *nl);
        if (!nl) {                                      /* what it holds goes too: the read fails with NOMEM */
            for (unsigned i = 0; i < q->n; i++) fa_release(a, nb[i]);
            fa_release(a, nb);
            q->buf = NULL;
            q->n = q->cap = 0;
            fa_release(a, b);
            return false;
        }
        q->len = nl;
        q->cap = nc;
    }
    q->buf[q->n] = b;
    q->len[q->n] = len;
    q->n++;
    return true;
}

static void l2_run(fa_task_t *t) {
    l2_part_t *p = (l2_part_t *)t;
    p->held = false;
    if (t->par && fa_par_aborted(t->par)) return;
    CLzma2Dec *d = &p->dec;
    d->decoder.dic = p->out;
    d->decoder.dicBufSize = p->out_len;
    Lzma2Dec_Init(d);
    SizeT inl = p->in_len;
    ELzmaStatus st;
    SRes r = Lzma2Dec_DecodeToDic(d, p->out_len, p->in, &inl, LZMA_FINISH_END, &st);
    /* held: no error, every input byte used, the whole output written, and back at a chunk's control byte (state 0,
     * LZMA2_STATE_CONTROL), so the last chunk's end was checked as the running decoder checks it */
    p->held = r == SZ_OK && inl == p->in_len && d->decoder.dicPos == p->out_len && d->state == 0;
}

static void l2_part_free(l2p_t *z, l2_part_t *p) {
    proven_allocator_t a = z->base.alloc;
    if (p->probs) Lzma2Dec_FreeProbs(&p->dec, &p->sz.vt);
    fa_release(a, p->in);
    fa_release(a, p->out);
    z->used -= p->cost;
    fa_release(a, p);
}

/* At least `need` bytes in w, reading the input as needed: false at its end or on its error (kept for the
 * one-thread decoder, which meets it at the same byte). */
static bool l2_have(l2p_t *z, size_t need) {
    proven_allocator_t a = z->base.alloc;
    while (z->wlen < need) {
        if (z->eof || z->in_err) return false;
        if (z->wlen + L2_READ > z->wcap) {
            size_t nc = z->wcap ? z->wcap + z->wcap / 2 : 4 * L2_READ;
            if (nc < z->wlen + L2_READ) nc = z->wlen + L2_READ;   /* wcap may be one byte: half of it is none */
            uint64_t c;                                 /* the bytes held count as they grow: wait for the parts ahead */
            if (!fa_par_fits(&z->lim, z->used, (uint64_t)nc + z->wcap, z->wout, L2_PROBS, &c)) {
                z->wait = z->count != 0;
                return false;
            }
            uint8_t *q = fa_resize(a, z->w, z->wcap, nc);
            if (!q) { z->stop = true; return false; }
            z->w = q;
            z->wcap = nc;
        }
        size_t got = 0;
        fulta_arc_err_t e = z->in->read(z->in, z->w + z->wlen, L2_READ, &got);
        if (e) { z->in_err = e; return false; }
        if (!got) { z->eof = true; return false; }
        z->wlen += got;
    }
    return true;
}

static bool l2_reset(uint8_t c) { return c == 1 || c >= 0xE0; }

/* Walk on from z->walked to the next cut and make the part before it: false, and no part, when there is none to
 * make now (z->stop: none ever). Only the calling thread runs this. */
static bool l2_part_make(l2p_t *z) {
    if (z->stop) return false;
    z->wait = false;
    proven_allocator_t a = z->base.alloc;
    uint64_t cap = z->lim.par_cap;
    for (;;) {
        if (!l2_have(z, z->walked + 1)) { z->stop = !z->wait; return false; }
        uint8_t c = z->w[z->walked];
        if (z->walked == 0 && !l2_reset(c)) { z->stop = true; return false; }   /* not at a reset: one thread */
        if (z->walked && (c == 0 || (l2_reset(c) && z->wout >= L2_PART_MIN))) break;   /* the cut: before a
                                        reset, or before the end byte, which the one-thread decoder reads (E.2 5) */
        size_t hl;
        if (c == 1 || c == 2) hl = 3;
        else if (c >= 0x80) hl = c & 0x40 ? 6 : 5;
        else { z->stop = true; return false; }          /* the end byte (0), or a control that is not one */
        if (!l2_have(z, z->walked + hl)) { z->stop = !z->wait; return false; }
        const uint8_t *h = z->w + z->walked;
        uint64_t u = c >= 0x80 ? ((uint64_t)(c & 0x1F) << 16 | (uint64_t)h[1] << 8 | h[2]) + 1
                               : ((uint64_t)h[1] << 8 | h[2]) + 1;
        uint64_t pk = c >= 0x80 ? ((uint64_t)h[3] << 8 | h[4]) + 1 : u;
        /* what the part would hold, past the bound or past out_size: the rest is the one-thread decoder's */
        if (z->walked + hl + pk + z->wout + u + (UINT64_C(1) << 20) > cap || z->wout + u > L2_PART_OUT ||
            (z->out_size != UINT64_MAX && z->parted + z->wout + u > z->out_size)) {
            z->stop = true;
            return false;
        }
        if (!l2_have(z, z->walked + hl + (size_t)pk)) { z->stop = !z->wait; return false; }
        z->walked += hl + (size_t)pk;
        z->wout += u;
    }
    uint64_t cost;
    if (!fa_par_fits(&z->lim, z->used, z->walked, z->wout, L2_PROBS, &cost)) {
        if (!z->count) z->stop = true;                  /* nothing ahead to wait for */
        return false;                                   /* else made when the parts ahead are done */
    }
    l2_part_t *p = fa_zalloc(a, 1, sizeof *p);
    uint8_t *rest = z->wlen > z->walked ? fa_alloc(a, z->wlen - z->walked) : NULL;
    if (!p || (z->wlen > z->walked && !rest)) { fa_release(a, p); fa_release(a, rest); z->stop = true; return false; }
    p->out = fa_alloc(a, (size_t)z->wout);
    sz_init(&p->sz, &z->lim);
    Lzma2Dec_CONSTRUCT(&p->dec);
    p->probs = p->out && Lzma2Dec_AllocateProbs(&p->dec, z->prop, &p->sz.vt) == SZ_OK;
    if (!p->probs) {
        fa_release(a, p->out);
        fa_release(a, p);
        fa_release(a, rest);
        z->stop = true;
        return false;
    }
    if (rest) memcpy(rest, z->w + z->walked, z->wlen - z->walked);
    uint8_t *in = fa_resize(a, z->w, z->wcap, z->walked);   /* the buffer as charged */
    if (!in) in = z->w;                                 /* a shrink that failed keeps the block as it is */
    p->task.run = l2_run;
    p->in = in;
    p->in_len = z->walked;
    p->out_len = (size_t)z->wout;
    p->cost = cost;
    z->w = rest;
    z->wlen = z->wcap = rest ? z->wlen - z->walked : 0;
    z->parted += z->wout;
    z->walked = 0;
    z->wout = 0;
    z->used += cost;
    z->slot[(z->head + z->count) % z->cap] = p;
    z->count++;
    fa_par_submit(z->par, &p->task);
    return true;
}

static void l2_ring_destroy(l2p_t *z) {
    if (!z->slot) { fa_par_free(z->par); z->par = NULL; return; }
    if (z->par) fa_par_abort(z->par);
    for (unsigned i = 0; i < z->count; i++) fa_par_wait(z->par, &z->slot[(z->head + i) % z->cap]->task);
    fa_par_free(z->par);
    z->par = NULL;
    for (unsigned i = 0; i < z->count; i++) l2_part_free(z, z->slot[(z->head + i) % z->cap]);
    z->count = 0;
    fa_release(z->base.alloc, z->slot);
    z->slot = NULL;
}

/* The one-thread decoder from the part at the head on (or from w when no part is left): it is given the inputs of
 * the parts still held, in order, then w, then the rest of the input, and the output from z->produced on. */
static fulta_arc_err_t l2_handover(l2p_t *z) {
    proven_allocator_t a = z->base.alloc;
    l2_pre_t *q = z->pre;
    bool ok = true;
    if (z->par) fa_par_abort(z->par);
    for (unsigned i = 0; i < z->count; i++) {
        l2_part_t *p = z->slot[(z->head + i) % z->cap];
        fa_par_wait(z->par, &p->task);
        if (ok) ok = l2_pre_add(q, p->in, p->in_len);
        else fa_release(a, p->in);
        p->in = NULL;
    }
    l2_ring_destroy(z);
    if (ok) ok = l2_pre_add(q, z->w, z->wlen);
    else fa_release(a, z->w);
    z->w = NULL;
    z->wlen = z->wcap = 0;
    q->in = z->in;                                      /* the pre stream owns the input now */
    q->in_err = z->in_err;
    z->in = NULL;
    z->handed = true;
    lzma_w_t *f = (lzma_w_t *)z->fb;
    f->out_size = z->out_size == UINT64_MAX ? UINT64_MAX : z->out_size - z->produced;
    return ok ? FULTA_ARC_OK : FULTA_ARC_ERR_NOMEM;
}

static void l2_fill(l2p_t *z) {
    while (z->count < z->cap && l2_part_make(z)) {}
}

static fulta_arc_err_t l2p_read_core(l2p_t *z, uint8_t *buf, size_t n, size_t *got) {
    for (;;) {
        if (z->handed) {
            fulta_arc_err_t e = z->fb->read(z->fb, buf, n, got);
            z->produced += *got;
            return e;
        }
        if (z->out_size != UINT64_MAX && z->produced >= z->out_size) return FULTA_ARC_OK;   /* as lzma_read */
        if (!z->count) l2_fill(z);
        if (!z->count) {
            fulta_arc_err_t e = l2_handover(z);
            if (e) return e;
            continue;
        }
        l2_part_t *p = z->slot[z->head];
        fa_par_wait(z->par, &p->task);
        if (!p->held) {                                 /* not a part after all: one thread from its start */
            fulta_arc_err_t e = l2_handover(z);
            if (e) return e;
            continue;
        }
        if (p->given < p->out_len) {
            size_t k = p->out_len - p->given;
            if (k > n) k = n;
            memcpy(buf, p->out + p->given, k);
            p->given += k;
            z->produced += k;
            *got = k;
            return FULTA_ARC_OK;
        }
        z->slot[z->head] = NULL;
        z->head = (z->head + 1) % z->cap;
        z->count--;
        l2_part_free(z, p);
        l2_fill(z);
    }
}

/* Fills `n` as lzma_read does: the reads fall on the same offsets as with one thread, so what was given before an
 * error is the same too. */
static fulta_arc_err_t l2p_read(fa_stream_t *s, void *buf, size_t n, size_t *got) {
    l2p_t *z = (l2p_t *)s;
    *got = 0;
    if (z->err) return z->err;
    while (*got < n) {
        size_t k = 0;
        fulta_arc_err_t e = l2p_read_core(z, (uint8_t *)buf + *got, n - *got, &k);
        bool fb = z->handed;
        if (e == FULTA_ARC_ERR_TRUNCATED && !k && *got && fb && !z->in_err) return FULTA_ARC_OK;   /* given first */
        *got += k;
        if (e) {
            if (e != FULTA_ARC_ERR_CANCELLED) z->err = e;
            return e;
        }
        if (fb || !k) break;                            /* the one-thread read is already as full as it gets */
    }
    return FULTA_ARC_OK;
}

/* the one-thread decoder's read-ahead, then the held bytes it was not given yet (before the handover: what the
 * walk read past the parts, which ended at out_size) */
static fulta_arc_err_t l2p_unused(fa_stream_t *s, fa_buf_t *out) {
    l2p_t *z = (l2p_t *)s;
    if (!z->handed) return z->wlen ? fa_buf_append(out, fa_bytes(z->w, z->wlen)) : FULTA_ARC_OK;
    fulta_arc_err_t e = lzma_unused(z->fb, out);
    l2_pre_t *q = z->pre;
    for (unsigned i = q->i; !e && i < q->n; i++) {
        size_t from = i == q->i ? q->pos : 0;
        if (q->len[i] > from) e = fa_buf_append(out, fa_bytes(q->buf[i] + from, q->len[i] - from));
    }
    return e;
}

static void l2p_destroy(fa_stream_t *s) {
    l2p_t *z = (l2p_t *)s;
    l2_ring_destroy(z);
    fa_release(s->alloc, z->w);
    fa_stream_destroy(z->fb);                           /* and the pre stream with it */
    fa_stream_destroy(z->in);
    fa_stream_release(s);
}

/* The parallel route when the pool starts; *out NULL and `in` untouched when no pool starts (one thread). It takes
 * `in` when it returns an error. */
static fulta_arc_err_t l2p_new(fa_stream_t *in, uint8_t p, uint64_t out_size, const fa_limits_t *lim,
                               fa_stream_t **out) {
    proven_allocator_t a = in->alloc;
    *out = NULL;
    l2p_t *z = fa_stream_new(a, sizeof *z, l2p_read, l2p_destroy);
    if (!z) { fa_stream_destroy(in); return FULTA_ARC_ERR_NOMEM; }
    z->lim = *lim;
    z->prop = p;
    z->out_size = out_size;
    fulta_arc_err_t e = fa_par_new(a, fa_par_threads(lim->threads), &lim->executor, &z->par);
    if (e || !z->par) {                                 /* no pool (e 0): one thread, `in` untouched */
        fa_stream_release(&z->base);
        if (e) fa_stream_destroy(in);
        return e;
    }
    z->cap = fa_par_workers(z->par) + 1;
    z->slot = fa_zalloc(a, z->cap, sizeof *z->slot);
    z->pre = fa_stream_new(a, sizeof *z->pre, l2_pre_read, l2_pre_destroy);
    if (!z->slot || !z->pre) {
        if (z->pre) fa_stream_release(&z->pre->base);
        l2_ring_destroy(z);
        fa_stream_release(&z->base);
        fa_stream_destroy(in);
        return FULTA_ARC_ERR_NOMEM;
    }
    /* the one-thread decoder first, with its window, so the route needs what one thread needs and fails as it does */
    if ((e = lzma2_new(&z->pre->base, p, out_size, lim, &z->fb))) {   /* takes the pre stream */
        l2_ring_destroy(z);
        fa_stream_release(&z->base);
        fa_stream_destroy(in);
        return e;
    }
    z->in = in;
    z->base.unused = l2p_unused;
    *out = &z->base;
    return FULTA_ARC_OK;
}

/* ---- PPMd var.H with 7-Zip's range coder --------------------------------------------------------------------- */

typedef struct ppmd_w {
    fa_stream_t base;
    IByteIn vt;                 /* must stay addressable: the model reads through it */
    fa_bytes_t in;
    fa_stream_t *src;
    CPpmd7 model;
    fa_sz_alloc_t sz;
    uint64_t out_size, produced;
    bool started;
    unsigned order;
} ppmd_w_t;

static Byte ppmd_byte(IByteInPtr p) {
    ppmd_w_t *z = (ppmd_w_t *)((char *)p - offsetof(ppmd_w_t, vt));
    int c = fa_bytes_get(&z->in);
    return c < 0 ? 0 : (Byte)c;
}

static fulta_arc_err_t ppmd_read(fa_stream_t *s, void *buf, size_t n, size_t *got) {
    ppmd_w_t *z = (ppmd_w_t *)s;
    *got = 0;
    if (n > z->out_size - z->produced) n = (size_t)(z->out_size - z->produced);
    if (!n) return FULTA_ARC_OK;
    if (!z->started) {
        z->model.rc.dec.Stream = &z->vt;
        if (!Ppmd7z_RangeDec_Init(&z->model.rc.dec)) return FULTA_ARC_ERR_CORRUPT;
        Ppmd7_Init(&z->model, z->order);
        z->started = true;
    }
    uint8_t *o = buf;
    for (size_t i = 0; i < n; i++) {
        int c = Ppmd7z_DecodeSymbol(&z->model);
        if (z->in.err) return z->in.err;
        if (c < 0) return FULTA_ARC_ERR_CORRUPT;   /* an end marker before the size, or bad data */
        o[i] = (uint8_t)c;
        (*got)++;
    }
    if (z->in.err) return z->in.err;
    z->produced += *got;
    return FULTA_ARC_OK;
}

static void ppmd_destroy(fa_stream_t *s) {
    ppmd_w_t *z = (ppmd_w_t *)s;
    Ppmd7_Free(&z->model, &z->sz.vt);
    fa_stream_destroy(z->src);
    fa_release(s->alloc, z);
}

fulta_arc_err_t fa_dec_ppmd7z(fa_stream_t *in, const uint8_t *props, size_t nprops, uint64_t out_size,
                              const fa_limits_t *lim, fa_stream_t **out) {
    proven_allocator_t a = in->alloc;
    if (nprops != 5 || out_size == UINT64_MAX) { fa_stream_destroy(in); return FULTA_ARC_ERR_UNSUPPORTED; }
    unsigned order = props[0];
    uint32_t mem = fa_le32(props + 1);
    if (order < PPMD7_MIN_ORDER || order > PPMD7_MAX_ORDER || mem < PPMD7_MIN_MEM_SIZE || mem > PPMD7_MAX_MEM_SIZE) {
        fa_stream_destroy(in);
        return FULTA_ARC_ERR_UNSUPPORTED;
    }
    if (mem > max_dict(lim)) { fa_stream_destroy(in); return FULTA_ARC_ERR_LIMIT; }
    ppmd_w_t *z = fa_zalloc(a, 1, sizeof *z);
    if (!z) { fa_stream_destroy(in); return FULTA_ARC_ERR_NOMEM; }
    sz_init(&z->sz, lim);
    Ppmd7_Construct(&z->model);
    if (!Ppmd7_Alloc(&z->model, mem, &z->sz.vt)) { fulta_arc_err_t me = mem_err(lim); fa_release(a, z); fa_stream_destroy(in); return me; }
    z->vt.Read = ppmd_byte;
    z->src = in;
    fa_bytes_init(&z->in, in);
    z->order = order;
    z->out_size = out_size;
    z->base.alloc = a;
    z->base.read = ppmd_read;
    z->base.destroy = ppmd_destroy;
    *out = &z->base;
    return FULTA_ARC_OK;
}

/* ---- branch converters, Delta, Swap -------------------------------------------------------------------------- */

#define FBUF 65536

typedef struct filt_w {
    fa_stream_t base;
    fa_stream_t *src;
    fa_filter_kind_t kind;
    uint32_t param;           /* Delta: distance; ARM64/RISCV: start offset */
    uint8_t buf[FBUF + 64];
    size_t start, conv, end;  /* [start, conv): converted, ready; [conv, end): not yet converted */
    bool eof;
    uint32_t pc;              /* position of buf[conv] in the stream (+ start offset) */
    UInt32 x86_state;
    Byte delta_state[DELTA_STATE_SIZE];
} filt_w_t;

static size_t convert(filt_w_t *z, uint8_t *p, size_t n) {
    Byte *e = p;
    switch (z->kind) {
    case FA_FILTER_X86: e = z7_BranchConvSt_X86_Dec(p, n, z->pc, &z->x86_state); break;
    case FA_FILTER_ARM: e = z7_BranchConv_ARM_Dec(p, n, z->pc); break;
    case FA_FILTER_ARMT: e = z7_BranchConv_ARMT_Dec(p, n, z->pc); break;
    case FA_FILTER_ARM64: e = z7_BranchConv_ARM64_Dec(p, n, z->pc); break;
    case FA_FILTER_PPC: e = z7_BranchConv_PPC_Dec(p, n, z->pc); break;
    case FA_FILTER_SPARC: e = z7_BranchConv_SPARC_Dec(p, n, z->pc); break;
    case FA_FILTER_IA64: e = z7_BranchConv_IA64_Dec(p, n, z->pc); break;
    case FA_FILTER_RISCV: e = z7_BranchConv_RISCV_Dec(p, n, z->pc); break;
    case FA_FILTER_DELTA: Delta_Decode(z->delta_state, z->param, p, n); e = p + n; break;
    case FA_FILTER_SWAP2:
    case FA_FILTER_SWAP4: {
        size_t w = z->kind == FA_FILTER_SWAP2 ? 2 : 4, k = 0;
        for (; k + w <= n; k += w)
            for (size_t a = 0, b = w - 1; a < b; a++, b--) { uint8_t t = p[k + a]; p[k + a] = p[k + b]; p[k + b] = t; }
        e = p + k;
        break;
    }
    }
    size_t done = (size_t)(e - p);
    z->pc += (uint32_t)done;
    return done;
}

static fulta_arc_err_t filt_read(fa_stream_t *s, void *buf, size_t n, size_t *got) {
    filt_w_t *z = (filt_w_t *)s;
    *got = 0;
    while (z->start == z->conv) {
        /* move the unconverted tail to the front and refill */
        size_t tail = z->end - z->conv;
        memmove(z->buf, z->buf + z->conv, tail);
        z->start = z->conv = 0;
        z->end = tail;
        while (!z->eof && z->end < FBUF) {
            size_t g = 0;
            fulta_arc_err_t e = z->src->read(z->src, z->buf + z->end, FBUF - z->end, &g);
            if (e) return e;
            if (!g) z->eof = true;
            z->end += g;
        }
        size_t c = convert(z, z->buf, z->end);
        z->conv = c;
        if (z->eof) z->conv = z->end;   /* the stream's last bytes that hold no whole instruction pass unchanged */
        if (z->conv == 0) return FULTA_ARC_OK;   /* empty */
    }
    size_t k = z->conv - z->start;
    if (k > n) k = n;
    memcpy(buf, z->buf + z->start, k);
    z->start += k;
    *got = k;
    return FULTA_ARC_OK;
}

/* a filter reads its source to the end, so what was read ahead is the source decoder's */
static fulta_arc_err_t filt_unused(fa_stream_t *s, fa_buf_t *out) {
    filt_w_t *z = (filt_w_t *)s;
    return z->src->unused ? z->src->unused(z->src, out) : FULTA_ARC_OK;
}

static void filt_destroy(fa_stream_t *s) {
    filt_w_t *z = (filt_w_t *)s;
    fa_stream_destroy(z->src);
    fa_release(s->alloc, z);
}

fulta_arc_err_t fa_dec_filter(fa_stream_t *in, fa_filter_kind_t kind, uint32_t param, fa_stream_t **out) {
    proven_allocator_t a = in->alloc;
    filt_w_t *z = fa_zalloc(a, 1, sizeof *z);
    if (!z) { fa_stream_destroy(in); return FULTA_ARC_ERR_NOMEM; }
    z->src = in;
    z->kind = kind;
    z->param = param;
    if (kind == FA_FILTER_DELTA) {
        if (param < 1 || param > 256) { fa_release(a, z); fa_stream_destroy(in); return FULTA_ARC_ERR_UNSUPPORTED; }
        Delta_Init(z->delta_state);
    } else {
        z->pc = param;
    }
    z->x86_state = Z7_BRANCH_CONV_ST_X86_STATE_INIT_VAL;
    z->base.alloc = a;
    z->base.read = filt_read;
    z->base.destroy = filt_destroy;
    z->base.unused = filt_unused;
    *out = &z->base;
    return FULTA_ARC_OK;
}

/* ---- BCJ2 (codec-filters.md section 3) ----------------------------------------------------------------------- */

typedef struct bcj2_w {
    fa_stream_t base;
    fa_stream_t *ins[4];
    fa_bytes_t main, rc;
    fa_bytes_t call, jump;
    uint16_t probs[2 + 256];
    uint32_t range, code;
    bool rc_started;
    uint64_t out_size, produced, ip;
    uint8_t prev;
    uint8_t pend[4];
    int npend, ipend;
} bcj2_w_t;

static fulta_arc_err_t bcj2_bit(bcj2_w_t *z, int i, int *bit) {
    if (z->range < (1u << 24)) {
        int c = fa_bytes_get(&z->rc);
        if (c < 0) { if (z->rc.err) return z->rc.err; c = 0; }
        z->range <<= 8;
        z->code = (z->code << 8) | (uint32_t)c;
    }
    uint32_t prob = z->probs[i];
    uint32_t bound = (z->range >> 11) * prob;
    if (z->code < bound) {
        z->range = bound;
        z->probs[i] = (uint16_t)(prob + ((2048 - prob) >> 5));
        *bit = 0;
    } else {
        z->range -= bound;
        z->code -= bound;
        z->probs[i] = (uint16_t)(prob - (prob >> 5));
        *bit = 1;
    }
    return FULTA_ARC_OK;
}

static fulta_arc_err_t bcj2_read(fa_stream_t *s, void *buf, size_t n, size_t *got) {
    bcj2_w_t *z = (bcj2_w_t *)s;
    uint8_t *o = buf;
    *got = 0;
    if (n > z->out_size - z->produced) n = (size_t)(z->out_size - z->produced);
    if (!z->rc_started && n) {
        int c0 = fa_bytes_get(&z->rc);
        if (c0 != 0) return z->rc.err ? z->rc.err : FULTA_ARC_ERR_CORRUPT;
        z->code = 0;
        for (int k = 0; k < 4; k++) {
            int c = fa_bytes_get(&z->rc);
            if (c < 0) return z->rc.err ? z->rc.err : FULTA_ARC_ERR_TRUNCATED;
            z->code = (z->code << 8) | (uint32_t)c;
        }
        if (z->code == 0xFFFFFFFFu) return FULTA_ARC_ERR_CORRUPT;
        z->range = 0xFFFFFFFFu;
        z->rc_started = true;
    }
    size_t k = 0;
    while (k < n) {
        if (z->ipend < z->npend) { o[k++] = z->pend[z->ipend++]; continue; }
        int c = fa_bytes_get(&z->main);
        if (c < 0) { if (z->main.err) return z->main.err; break; }
        uint8_t b = (uint8_t)c;
        o[k++] = b;
        z->ip++;
        if ((b & 0xFE) == 0xE8 || (z->prev == 0x0F && (b & 0xF0) == 0x80)) {
            int idx = b == 0xE8 ? 2 + z->prev : (b == 0xE9 ? 1 : 0), bit;
            fulta_arc_err_t e = bcj2_bit(z, idx, &bit);
            if (e) return e;
            if (bit) {
                fa_bytes_t *src = b == 0xE8 ? &z->call : &z->jump;
                uint8_t t[4];
                for (int i = 0; i < 4; i++) {
                    int v = fa_bytes_get(src);
                    if (v < 0) return src->err ? src->err : FULTA_ARC_ERR_CORRUPT;
                    t[i] = (uint8_t)v;
                }
                uint32_t dest = fa_be32(t) - (uint32_t)(z->ip + 4);
                fa_put_le32(z->pend, dest);
                z->npend = 4;
                z->ipend = 0;
                z->ip += 4;
                z->prev = (uint8_t)(dest >> 24);
                continue;
            }
        }
        z->prev = b;
    }
    z->produced += k;
    *got = k;
    return FULTA_ARC_OK;
}

static void bcj2_destroy(fa_stream_t *s) {
    bcj2_w_t *z = (bcj2_w_t *)s;
    for (int i = 0; i < 4; i++) fa_stream_destroy(z->ins[i]);
    fa_release(s->alloc, z);
}

fulta_arc_err_t fa_dec_bcj2(fa_stream_t *ins[4], uint64_t out_size, fa_stream_t **out) {
    proven_allocator_t a = ins[0]->alloc;
    bcj2_w_t *z = fa_zalloc(a, 1, sizeof *z);
    if (!z) {
        for (int i = 0; i < 4; i++) fa_stream_destroy(ins[i]);
        return FULTA_ARC_ERR_NOMEM;
    }
    for (int i = 0; i < 4; i++) z->ins[i] = ins[i];
    fa_bytes_init(&z->main, ins[0]);
    fa_bytes_init(&z->call, ins[1]);
    fa_bytes_init(&z->jump, ins[2]);
    fa_bytes_init(&z->rc, ins[3]);
    for (int i = 0; i < 2 + 256; i++) z->probs[i] = 1024;
    z->out_size = out_size;
    z->base.alloc = a;
    z->base.read = bcj2_read;
    z->base.destroy = bcj2_destroy;
    *out = &z->base;
    return FULTA_ARC_OK;
}

/* ---- PPMd var.I rev. 1 (ZIP method 98; zip.md 6.1) ----------------------------------------------------------- */

#include "Ppmd8.h"

typedef struct ppmd8_w {
    fa_stream_t base;
    IByteIn vt;
    fa_bytes_t in;
    fa_stream_t *src;
    CPpmd8 model;
    fa_sz_alloc_t sz;
    uint64_t out_size, produced;
    bool started;
    unsigned order, restore;
} ppmd8_w_t;

static Byte ppmd8_byte(IByteInPtr p) {
    ppmd8_w_t *z = (ppmd8_w_t *)((char *)p - offsetof(ppmd8_w_t, vt));
    int c = fa_bytes_get(&z->in);
    return c < 0 ? 0 : (Byte)c;
}

static fulta_arc_err_t ppmd8_read(fa_stream_t *s, void *buf, size_t n, size_t *got) {
    ppmd8_w_t *z = (ppmd8_w_t *)s;
    *got = 0;
    if (n > z->out_size - z->produced) n = (size_t)(z->out_size - z->produced);
    if (!n) return FULTA_ARC_OK;
    if (!z->started) {
        z->model.Stream.In = &z->vt;
        if (!Ppmd8_Init_RangeDec(&z->model)) return FULTA_ARC_ERR_CORRUPT;
        Ppmd8_Init(&z->model, z->order, z->restore);
        z->started = true;
    }
    uint8_t *o = buf;
    for (size_t i = 0; i < n; i++) {
        int c = Ppmd8_DecodeSymbol(&z->model);
        if (z->in.err) return z->in.err;
        if (c < 0) return FULTA_ARC_ERR_CORRUPT;
        o[i] = (uint8_t)c;
        (*got)++;
    }
    z->produced += *got;
    return FULTA_ARC_OK;
}

static void ppmd8_destroy(fa_stream_t *s) {
    ppmd8_w_t *z = (ppmd8_w_t *)s;
    Ppmd8_Free(&z->model, &z->sz.vt);
    fa_stream_destroy(z->src);
    fa_release(s->alloc, z);
}

fulta_arc_err_t fa_dec_ppmd8_zip(fa_stream_t *in, uint64_t out_size, const fa_limits_t *lim, fa_stream_t **out) {
    proven_allocator_t a = in->alloc;
    uint8_t h[2];
    fulta_arc_err_t e = fa_stream_read_exact(in, fa_bytes_mut(h, 2));
    if (e) { fa_stream_destroy(in); return e; }
    unsigned v = fa_le16(h), order = (v & 15) + 1, mem = ((v >> 4) & 0xFF) + 1, restore = v >> 12;
    if (order < 2 || restore > 2) { fa_stream_destroy(in); return FULTA_ARC_ERR_UNSUPPORTED; }
    if (((uint64_t)mem << 20) > max_dict(lim)) { fa_stream_destroy(in); return FULTA_ARC_ERR_LIMIT; }
    ppmd8_w_t *z = fa_zalloc(a, 1, sizeof *z);
    if (!z) { fa_stream_destroy(in); return FULTA_ARC_ERR_NOMEM; }
    sz_init(&z->sz, lim);
    Ppmd8_Construct(&z->model);
    if (!Ppmd8_Alloc(&z->model, (UInt32)mem << 20, &z->sz.vt)) { fulta_arc_err_t me = mem_err(lim); fa_release(a, z); fa_stream_destroy(in); return me; }
    z->vt.Read = ppmd8_byte;
    z->src = in;
    fa_bytes_init(&z->in, in);
    z->order = order;
    z->restore = restore;
    z->out_size = out_size;
    z->base.alloc = a;
    z->base.read = ppmd8_read;
    z->base.destroy = ppmd8_destroy;
    *out = &z->base;
    return FULTA_ARC_OK;
}

/* ---- Zstandard (ZIP method 93, 7z coder 04F71101): vendored zstd 1.5.7 decoder; frames may follow each other ---- */

typedef struct zstd_w {
    fa_stream_t base;
    inbuf_t in;
    ZSTD_DStream *ds;
    uint64_t out_size, produced;
    size_t pending;                    /* ZSTD_decompressStream's last hint: 0 at a frame's end */
    bool frame_open;                   /* input consumed into a frame that has not reached a boundary yet */
    fulta_arc_err_t err;               /* sticky: found after bytes this read already holds, given on the next */
    fa_budget_t *bptr;                 /* the active codec budget (archive's, or &fallback) */
    fa_budget_t fallback;              /* used when fa_dec_zstd is called without a budget */
} zstd_w_t;

/* An error after this read has bytes: they go out first, the error on the next read (as the parallel parts do). */
#define ZSTD_FAIL(e_) do { fulta_arc_err_t fe_ = (e_);                                        \
        if (*got) { z->err = fe_; z->produced += *got; return FULTA_ARC_OK; }              \
        return fe_; } while (0)

static fulta_arc_err_t zstd_read(fa_stream_t *s, void *buf, size_t n, size_t *got) {
    zstd_w_t *z = (zstd_w_t *)s;
    *got = 0;
    if (z->err) return z->err;
    if (z->out_size != UINT64_MAX && n > z->out_size - z->produced) n = (size_t)(z->out_size - z->produced);
    while (*got < n) {
        fulta_arc_err_t e = inbuf_fill(&z->in);
        if (e) ZSTD_FAIL(e);
        ZSTD_inBuffer ib = {z->in.data, z->in.len, z->in.pos};
        ZSTD_outBuffer ob = {buf, n, *got};
        size_t r = ZSTD_decompressStream(z->ds, &ob, &ib);
        if (ZSTD_isError(r)) {
            ZSTD_ErrorCode c = ZSTD_getErrorCode(r);
            ZSTD_FAIL(c == ZSTD_error_memory_allocation ? budget_mem_err(z->bptr)
                      : c == ZSTD_error_frameParameter_windowTooLarge ? FULTA_ARC_ERR_LIMIT : FULTA_ARC_ERR_CORRUPT);
        }
        bool consumed = ib.pos != z->in.pos;
        bool moved = consumed || ob.pos != *got;
        z->in.pos = ib.pos;
        *got = ob.pos;
        z->pending = r;
        /* r == 0 is a clean frame boundary; a positive r after consuming input means the current frame is still
         * open (truncated if the input then ends). At a boundary, ZSTD keeps hinting the *next* frame's header
         * size with input exhausted — that is a clean end, not a truncation, so key off frame_open, not pending. */
        if (r == 0) z->frame_open = false;
        else if (consumed) z->frame_open = true;
        if (!moved) {
            if (z->in.eof) {
                if (*got || !z->frame_open) break;       /* end: output to hand back, or at a clean frame boundary */
                ZSTD_FAIL(FULTA_ARC_ERR_TRUNCATED);      /* input ended in the middle of a frame */
            }
            if (z->in.pos < z->in.len) ZSTD_FAIL(FULTA_ARC_ERR_CORRUPT);
        }
    }
    z->produced += *got;
    if (!*got && z->out_size != UINT64_MAX && z->produced < z->out_size) return FULTA_ARC_ERR_TRUNCATED;
    return FULTA_ARC_OK;
}

static void zstd_destroy(fa_stream_t *s) {
    zstd_w_t *z = (zstd_w_t *)s;
    ZSTD_freeDStream(z->ds);
    inbuf_free(&z->in);
    fa_release(s->alloc, z);
}

static int zstd_wlog(const fa_limits_t *lim) {
    int wlog = 10;
    while (wlog < 31 && (UINT64_C(1) << (wlog + 1)) <= max_dict(lim)) wlog++;
    return wlog;
}

uint64_t fa_zstd_window_max(const fa_limits_t *lim) { return UINT64_C(1) << zstd_wlog(lim); }

size_t fa_zstd_frame_work(void) { return ZSTD_estimateDCtxSize(); }

/* A static context in `work` allocates nothing, so a worker may run this (RFC-0005). The single pass needs no window
 * buffer: `dst` is the window. */
fulta_arc_err_t fa_zstd_frame(void *work, size_t work_size, const uint8_t *src, size_t n, uint8_t *dst, size_t cap,
                              size_t *out_len) {
    *out_len = 0;
    ZSTD_DCtx *d = ZSTD_initStaticDCtx(work, work_size);
    if (!d) return FULTA_ARC_ERR_NOMEM;
    size_t r = ZSTD_decompressDCtx(d, dst, cap, src, n);
    if (ZSTD_isError(r)) return ZSTD_getErrorCode(r) == ZSTD_error_memory_allocation ? FULTA_ARC_ERR_NOMEM
                                                                                     : FULTA_ARC_ERR_CORRUPT;
    *out_len = r;
    return FULTA_ARC_OK;
}

fulta_arc_err_t fa_dec_zstd(fa_stream_t *in, uint64_t out_size, const fa_limits_t *lim, fa_stream_t **out) {
    proven_allocator_t a = in->alloc;
    zstd_w_t *z = fa_zalloc(a, 1, sizeof *z);
    if (!z) { fa_stream_destroy(in); return FULTA_ARC_ERR_NOMEM; }
    if (inbuf_init(&z->in, in)) { fa_release(a, z->in.data); fa_release(a, z); fa_stream_destroy(in); return FULTA_ARC_ERR_NOMEM; }
    z->bptr = budget_of(lim, &z->fallback);
    z->ds = ZSTD_createDStream_advanced((ZSTD_customMem){ zstd_balloc, zstd_bfree, z->bptr });
    if (!z->ds) { fulta_arc_err_t e = budget_mem_err(z->bptr); inbuf_free(&z->in); fa_release(a, z); return e; }
    /* the window is the dictionary: refuse frames whose window passes the limit */
    int wlog = zstd_wlog(lim);
    if (ZSTD_isError(ZSTD_DCtx_setParameter(z->ds, ZSTD_d_windowLogMax, wlog))) {
        ZSTD_freeDStream(z->ds);
        inbuf_free(&z->in);
        fa_release(a, z);
        return FULTA_ARC_ERR_NOMEM;
    }
    z->pending = 1;
    z->out_size = out_size;
    z->base.alloc = a;
    z->base.read = zstd_read;
    z->base.destroy = zstd_destroy;
    *out = &z->base;
    return FULTA_ARC_OK;
}
