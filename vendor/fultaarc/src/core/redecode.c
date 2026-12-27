/* SPDX-License-Identifier: MIT */
/* redecode.c - FultaArc: a random-access source over a compressed stream that decodes it again instead of holding it
 * (the indexed open of a compressed tar larger than the in-memory bound, D-051). MIT.
 *
 * While the decoded bytes fit `keep` (the in-memory bound), they are kept as they are decoded, so an archive that
 * fits is decoded once and read from memory. Past the bound they are let go, and read_at decodes forward from where
 * the decoder stands: a read at or after it skips (decodes and drops) up to the offset; a read before it starts the
 * decoder again from the beginning. A tar is then listed in one pass and extracted in order in one more, at the
 * memory of the decoder; reading entries out of order costs a pass each. The decoder is the
 * stream API's (fa_unwrap_forward), so the wrapper's own checks (gzip and lzip trailers, xz checks) are made when the
 * end is reached (fa_redecode_finish). */
#include "internal.h"

typedef struct redecode {
    fulta_arc_allocator_t ua;          /* the caller's functions, copied: the bridge points here, living with this */
    proven_allocator_t alloc;          /* that bridge, or proven's heap */
    fa_budget_t budget;                /* options.max_memory over the decoder's own buffers */
    fa_limits_t limits;
    fulta_arc_source_t orig;           /* the compressed bytes */
    bool own;                          /* close `orig` at the end (once the open has handed it over) */
    fa_stream_t *dec;                  /* the decoder, at decoded offset `pos` */
    uint64_t pos, total;               /* total: the decoded size once the end was seen (UINT64_MAX before) */
    uint8_t *mem;                      /* the decoded bytes [0, pos) while they fit `keep`; NULL once let go */
    size_t mem_cap;
    uint64_t keep;
    bool spilled;                      /* past `keep`: decoding again from here on */
} redecode_t;

static fulta_arc_err_t restart(redecode_t *r) {
    if (r->dec && r->mem) {                               /* a second start: what is kept is from the first */
        fa_release(r->alloc, r->mem);
        r->mem = NULL;
        r->spilled = true;
    }
    fa_stream_destroy(r->dec);
    r->dec = NULL;
    r->pos = 0;
    fa_budget_arm(&r->budget);
    /* gzip, lzip, zstd and bzip2 by their indexed readers, whose parts decode in parallel (D-065, D-066): the same
       bytes and checks as fulta_arc_extract of the wrapper gives. xz and the rest front to back (xz's blocks are
       parallel there too). */
    uint8_t h[64];
    size_t hn = 0;
    fulta_arc_err_t e = r->orig.read_at(r->orig.ctx, 0, h, sizeof h, &hn);
    if (e) return e;
    if (hn > sizeof h) return FULTA_ARC_ERR_IO;
    fulta_arc_err_t (*indexed)(proven_allocator_t, const fulta_arc_source_t *, const fa_limits_t *, fa_stream_t **) =
        hn >= 3 && h[0] == 0x1F && h[1] == 0x8B && h[2] == 8 ? fa_gzip_indexed
        : hn >= 5 && !memcmp(h, "LZIP\1", 5) ? fa_lzip_indexed
        : fa_zstd_detect(h, hn) ? fa_zstd_indexed
        : hn >= 4 && h[0] == 'B' && h[1] == 'Z' && h[2] == 'h' && h[3] >= '1' && h[3] <= '9' ? fa_bzip2_indexed
        : NULL;
    if (indexed) {
        if ((e = indexed(r->alloc, &r->orig, &r->limits, &r->dec))) r->dec = NULL;
        return e;
    }
    fa_piece_t piece = {&r->orig, 0, r->orig.size};
    fa_range_t range = {&piece, 1, r->orig.size};
    fa_stream_t *rs = NULL, *pb = NULL;
    fulta_arc_format_t f;
    e = fa_stream_range(r->alloc, &range, 0, r->orig.size, &rs);
    if (!e) e = fa_stream_pushback(rs, &pb);
    if (!e) e = fa_unwrap_forward(pb, &r->limits, &f, NULL, NULL, &r->dec);
    if (!e && f == FULTA_ARC_FORMAT_UNKNOWN) e = FULTA_ARC_ERR_CORRUPT;   /* it was a wrapper when it was opened */
    if (e) { fa_stream_destroy(r->dec); r->dec = NULL; }
    return e;
}

/* Decode up to `want` more bytes into buf, keeping them while they fit. */
static fulta_arc_err_t pull(redecode_t *r, uint8_t *buf, size_t want, size_t *got) {
    fulta_arc_err_t e = fa_stream_fill(r->dec, buf, want, got);
    if (e) { *got = 0; return e; }
    if (*got < want) r->total = r->pos + *got;
    if (r->mem && !r->spilled) {
        if (r->pos + *got > r->keep) {                    /* past the bound: let the bytes go */
            fa_release(r->alloc, r->mem);
            r->mem = NULL;
            r->mem_cap = 0;
            r->spilled = true;
        } else {
            if (r->pos + *got > r->mem_cap) {
                size_t nc = r->mem_cap ? r->mem_cap : 65536;
                while (nc < r->pos + *got) nc = nc > r->keep / 2 ? (size_t)r->keep : nc * 2;
                uint8_t *p = fa_resize(r->alloc, r->mem, r->mem_cap, nc);
                if (!p) { *got = 0; return FULTA_ARC_ERR_NOMEM; }
                r->mem = p;
                r->mem_cap = nc;
            }
            memcpy(r->mem + r->pos, buf, *got);
        }
    }
    r->pos += *got;
    return FULTA_ARC_OK;
}

/* decode and drop up to decoded offset `off` (or the end) */
static fulta_arc_err_t seek(redecode_t *r, uint64_t off) {
    if (!r->dec || off < r->pos) {
        fulta_arc_err_t e = restart(r);
        if (e) return e;
    }
    uint8_t tmp[16384];
    while (r->pos < off) {
        if (r->limits.cancel && r->limits.cancel(r->limits.cancel_ctx)) return FULTA_ARC_ERR_CANCELLED;
        size_t want = off - r->pos < sizeof tmp ? (size_t)(off - r->pos) : sizeof tmp, got = 0;
        fulta_arc_err_t e = pull(r, tmp, want, &got);
        if (e) return e;
        if (got < want) break;
    }
    return FULTA_ARC_OK;
}

static fulta_arc_err_t redecode_read_at(void *ctx, uint64_t off, void *buf, size_t n, size_t *got) {
    redecode_t *r = ctx;
    *got = 0;
    if (off >= r->total) return FULTA_ARC_OK;
    if (r->mem && off < r->pos) {                         /* kept: from memory */
        uint64_t k = r->pos - off;
        *got = k < n ? (size_t)k : n;
        memcpy(buf, r->mem + off, *got);
        return FULTA_ARC_OK;
    }
    fulta_arc_err_t e = seek(r, off);
    if (e || r->pos < off) return e;
    return pull(r, buf, n, got);
}

static void redecode_close(void *ctx) {
    redecode_t *r = ctx;
    fa_stream_destroy(r->dec);
    fa_release(r->alloc, r->mem);
    if (r->own && r->orig.close) r->orig.close(r->orig.ctx);
    proven_allocator_t a = r->alloc;
    fa_release(a, r);
}

fulta_arc_err_t fa_source_redecode(const fulta_arc_source_t *orig, const fulta_arc_options_t *opt, uint64_t keep,
                                   fulta_arc_source_t *out) {
    proven_allocator_t a;
    if (fa_allocator_pick(opt ? &opt->allocator : NULL, &a)) return FULTA_ARC_ERR_INVALID_ARG;
    redecode_t *r = fa_zalloc(a, 1, sizeof *r);
    if (!r) return FULTA_ARC_ERR_NOMEM;
    if (opt) r->ua = opt->allocator;
    if (fa_allocator_pick(&r->ua, &r->alloc)) { fa_release(a, r); return FULTA_ARC_ERR_INVALID_ARG; }
    r->budget = (fa_budget_t){.backing = r->alloc, .limit = opt ? opt->max_memory : 0};
    r->limits = (fa_limits_t){
        .max_dictionary = opt && opt->max_dictionary ? opt->max_dictionary : (UINT64_C(1) << 30),
        .cancel = opt ? opt->cancel : NULL,
        .cancel_ctx = opt ? opt->cancel_ctx : NULL,
        .threads = opt ? opt->threads : 0,
        .executor = opt ? opt->executor : (fulta_arc_executor_t){0},
        .par_cap = opt && opt->max_memory ? opt->max_memory : FA_PAR_DEFAULT_CAP,
        .alloc = r->alloc,
        .budget = &r->budget,
    };
    r->orig = *orig;
    r->total = UINT64_MAX;
    r->keep = keep < SIZE_MAX ? keep : SIZE_MAX;
    r->spilled = keep == 0;
    if (!r->spilled) {                                    /* a first block, so kept bytes have somewhere to go */
        r->mem_cap = keep < 65536 ? (size_t)keep : 65536;
        r->mem = fa_alloc(r->alloc, r->mem_cap ? r->mem_cap : 1);
        if (!r->mem) { fa_release(a, r); return FULTA_ARC_ERR_NOMEM; }
    }
    *out = (fulta_arc_source_t){.ctx = r, .size = UINT64_MAX, .read_at = redecode_read_at, .close = redecode_close};
    return FULTA_ARC_OK;
}

bool fa_source_is_redecode(const fulta_arc_source_t *s) { return s && s->read_at == redecode_read_at; }

fulta_arc_err_t fa_redecode_finish(const fulta_arc_source_t *s, uint64_t *total, bool *kept) {
    if (!fa_source_is_redecode(s)) return FULTA_ARC_ERR_INVALID_ARG;
    redecode_t *r = s->ctx;
    fulta_arc_err_t e = r->total == UINT64_MAX ? seek(r, UINT64_MAX) : FULTA_ARC_OK;
    if (!e && r->total == UINT64_MAX) e = FULTA_ARC_ERR_CORRUPT;
    *total = r->total;
    *kept = !e && r->mem && !r->spilled;
    if (*kept) {                                          /* all in memory: the decoder is not needed again */
        fa_stream_destroy(r->dec);
        r->dec = NULL;
    }
    return e;
}

void fa_redecode_own(const fulta_arc_source_t *s) {
    if (fa_source_is_redecode(s)) ((redecode_t *)s->ctx)->own = true;
}
