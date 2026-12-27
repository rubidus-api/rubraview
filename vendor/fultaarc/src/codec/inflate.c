/* SPDX-License-Identifier: MIT */
/* inflate.c - FultaArc: Deflate (RFC 1951) and Deflate64 decoder, as a pull stream. MIT.
 * Written from codec-deflate.md (FultaArc's format document; RFC 1951 and PKWARE's Deflate64 notes). */
#include "../core/internal.h"

#define FAST_BITS 11

typedef struct huff {
    /* fast table: index = next FAST_BITS bits (LSB-first as read), entry = (len << 9) | sym, len 0 = slow path */
    uint16_t fast[1 << FAST_BITS];
    uint16_t count[16];          /* codes per length */
    uint16_t symbol[320];        /* symbols ordered by (length, value) */
    int nsym;
} huff_t;

typedef struct inflate_stream {
    fa_stream_t base;
    fa_bytes_t in;
    fa_stream_t *src;
    bool d64;
    uint64_t out_size, produced;
    uint64_t bitbuf;
    int bitcnt;
    uint8_t *window;             /* 65536 bytes */
    uint32_t wmask;
    uint64_t wtotal;             /* bytes written into the window */
    int state;                   /* 0 need header, 1 stored, 2 huffman, 3 done */
    bool final;
    uint32_t stored_left;
    uint32_t copy_len, copy_dist;
    fulta_arc_err_t err;         /* an error held back after a partial read */
    huff_t lit, dist;
} inflate_stream_t;

static const uint16_t LBASE[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83,
                                   99, 115, 131, 163, 195, 227, 258};
static const uint8_t LEXTRA[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5,
                                   5, 5, 0};
static const uint32_t DBASE[32] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769,
                                   1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577, 32769, 49153};
static const uint8_t DEXTRA[32] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11,
                                   12, 12, 13, 13, 14, 14};

static inline fulta_arc_err_t need(inflate_stream_t *z, int n) {
    if (z->bitcnt >= n) return FULTA_ARC_OK;
    /* the common case: whole bytes straight from the reader's buffer, up to 56 bits at once (the stream is this
     * decoder's alone, so bits taken early are never wanted by anyone else) */
    fa_bytes_t *in = &z->in;
    while (z->bitcnt <= 56 && in->pos < in->len) {
        z->bitbuf |= (uint64_t)in->buf[in->pos++] << z->bitcnt;
        z->bitcnt += 8;
    }
    while (z->bitcnt < n) {
        int c = fa_bytes_get(&z->in);
        if (c < 0) return z->in.err ? z->in.err : FULTA_ARC_ERR_TRUNCATED;
        z->bitbuf |= (uint64_t)c << z->bitcnt;
        z->bitcnt += 8;
    }
    return FULTA_ARC_OK;
}

static inline fulta_arc_err_t bits(inflate_stream_t *z, int n, uint32_t *v) {
    if (n == 0) { *v = 0; return FULTA_ARC_OK; }
    fulta_arc_err_t e = need(z, n);
    if (e) return e;
    *v = (uint32_t)(z->bitbuf & ((1u << n) - 1));
    z->bitbuf >>= n;
    z->bitcnt -= n;
    return FULTA_ARC_OK;
}

/* Build from code lengths; returns CORRUPT on over-subscription, or an incomplete set other than the allowed ones. */
static fulta_arc_err_t build(huff_t *h, const uint8_t *len, int n, bool is_dist) {
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    int left = 1;
    for (int l = 1; l < 16; l++) {
        left <<= 1;
        left -= h->count[l];
        if (left < 0) return FULTA_ARC_ERR_CORRUPT;
    }
    int used = 0;
    for (int i = 0; i < n; i++) used += len[i] != 0;
    if (left > 0 && !(used == 0 || (used == 1 && h->count[1] == 1))) {
        (void)is_dist;
        return FULTA_ARC_ERR_CORRUPT;
    }
    uint16_t offs[16];
    offs[1] = 0;
    for (int l = 1; l < 15; l++) offs[l + 1] = (uint16_t)(offs[l] + h->count[l]);
    for (int i = 0; i < n; i++)
        if (len[i]) h->symbol[offs[len[i]]++] = (uint16_t)i;
    h->nsym = used;
    /* The fast table holds the codes of up to FAST_BITS bits, bit-reversed. It is grown a length at a time: the table for
     * l-1 bits twice over is the table for l bits without the codes of length l, which are then put in. `r` is the next
     * code, reversed: adding 1 to it carries downwards from bit l-1, and appending a 0 bit leaves it as it is. */
    uint32_t r = 0;
    int k = 0;
    h->fast[0] = 0;
    for (int l = 1; l <= FAST_BITS; l++) {
        memcpy(h->fast + (1u << (l - 1)), h->fast, sizeof h->fast[0] << (l - 1));
        for (int c = 0; c < h->count[l]; c++, k++) {
            h->fast[r] = (uint16_t)((l << 9) | h->symbol[k]);
            uint32_t bit = 1u << (l - 1);
            while (r & bit) { r ^= bit; bit >>= 1; }
            r |= bit;
        }
    }
    return FULTA_ARC_OK;
}

static inline fulta_arc_err_t decode(inflate_stream_t *z, const huff_t *h, int *sym) {
    (void)need(z, FAST_BITS);      /* near the end fewer bits may be there; the slow path reads exactly */
    if (z->bitcnt >= FAST_BITS || z->bitcnt > 0) {
        uint16_t f = h->fast[z->bitbuf & ((1u << FAST_BITS) - 1)];
        int l = f >> 9;
        if (l && l <= z->bitcnt) {
            z->bitbuf >>= l;
            z->bitcnt -= l;
            *sym = f & 511;
            return FULTA_ARC_OK;
        }
    }
    /* slow path: bit by bit (puff's canonical decoding) */
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        uint32_t b;
        fulta_arc_err_t e = bits(z, 1, &b);
        if (e) return e;
        code |= (int)b;
        int count = h->count[l];
        if (code - count < first) { *sym = h->symbol[index + (code - first)]; return FULTA_ARC_OK; }
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return FULTA_ARC_ERR_CORRUPT;
}

static fulta_arc_err_t read_header(inflate_stream_t *z) {
    uint32_t v;
    fulta_arc_err_t e;
    if ((e = bits(z, 1, &v))) return e;
    z->final = v;
    uint32_t type;
    if ((e = bits(z, 2, &type))) return e;
    if (type == 0) {
        z->bitbuf >>= z->bitcnt & 7;
        z->bitcnt -= z->bitcnt & 7;
        uint32_t len, nlen;
        if ((e = bits(z, 16, &len)) || (e = bits(z, 16, &nlen))) return e;
        if (len != (~nlen & 0xFFFF)) return FULTA_ARC_ERR_CORRUPT;
        z->stored_left = len;
        z->state = 1;
        return FULTA_ARC_OK;
    }
    if (type == 3) return FULTA_ARC_ERR_CORRUPT;
    uint8_t lens[320];
    if (type == 1) {
        int i = 0;
        for (; i < 144; i++) lens[i] = 8;
        for (; i < 256; i++) lens[i] = 9;
        for (; i < 280; i++) lens[i] = 7;
        for (; i < 288; i++) lens[i] = 8;
        if ((e = build(&z->lit, lens, 288, false))) return e;
        for (i = 0; i < 32; i++) lens[i] = 5;
        if ((e = build(&z->dist, lens, 32, true))) return e;
        z->state = 2;
        return FULTA_ARC_OK;
    }
    uint32_t hlit, hdist, hclen;
    if ((e = bits(z, 5, &hlit)) || (e = bits(z, 5, &hdist)) || (e = bits(z, 4, &hclen))) return e;
    hlit += 257;
    hdist += 1;
    hclen += 4;
    if (hlit > 286 || hdist > (z->d64 ? 32u : 30u)) return FULTA_ARC_ERR_CORRUPT;
    static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    uint8_t cl[19] = {0};
    for (uint32_t i = 0; i < hclen; i++) {
        if ((e = bits(z, 3, &v))) return e;
        cl[order[i]] = (uint8_t)v;
    }
    huff_t clh;
    if ((e = build(&clh, cl, 19, false))) return e;
    uint32_t n = 0, total = hlit + hdist;
    while (n < total) {
        int sym;
        if ((e = decode(z, &clh, &sym))) return e;
        if (sym < 16) { lens[n++] = (uint8_t)sym; continue; }
        uint32_t rep;
        uint8_t val = 0;
        if (sym == 16) {
            if (n == 0) return FULTA_ARC_ERR_CORRUPT;
            val = lens[n - 1];
            if ((e = bits(z, 2, &rep))) return e;
            rep += 3;
        } else if (sym == 17) {
            if ((e = bits(z, 3, &rep))) return e;
            rep += 3;
        } else {
            if ((e = bits(z, 7, &rep))) return e;
            rep += 11;
        }
        if (n + rep > total) return FULTA_ARC_ERR_CORRUPT;
        while (rep--) lens[n++] = val;
    }
    if (lens[256] == 0) return FULTA_ARC_ERR_CORRUPT;
    if ((e = build(&z->lit, lens, (int)hlit, false))) return e;
    if ((e = build(&z->dist, lens + hlit, (int)hdist, true))) return e;
    z->state = 2;
    return FULTA_ARC_OK;
}

static inline void put(inflate_stream_t *z, uint8_t c) {
    z->window[z->wtotal & z->wmask] = c;
    z->wtotal++;
}

static fulta_arc_err_t inflate_read(fa_stream_t *s, void *buf, size_t n, size_t *got) {
    inflate_stream_t *z = (inflate_stream_t *)s;
    uint8_t *out = buf;
    size_t done = 0;
    fulta_arc_err_t e = FULTA_ARC_OK;
    *got = 0;
    if (z->err) return z->err;
    if (z->out_size != UINT64_MAX && n > z->out_size - z->produced) n = (size_t)(z->out_size - z->produced);
    while (done < n) {
        if (z->copy_len) {
            uint64_t from = z->wtotal - z->copy_dist;
            /* the common case in one go: source and destination neither overlap (dist >= len) nor wrap the ring */
            size_t k = z->copy_len < n - done ? z->copy_len : n - done;
            size_t fi = (size_t)(from & z->wmask), ti = (size_t)(z->wtotal & z->wmask);
            if (z->copy_dist >= k && fi + k <= z->wmask + 1u && ti + k <= z->wmask + 1u) {
                memmove(z->window + ti, z->window + fi, k);   /* Deflate64's distance 65536 is the same slot */
                memcpy(out + done, z->window + ti, k);
                z->wtotal += k;
                done += k;
                z->copy_len -= (uint32_t)k;
                continue;
            }
            while (z->copy_len && done < n) {
                uint8_t c = z->window[from++ & z->wmask];
                put(z, c);
                out[done++] = c;
                z->copy_len--;
            }
            continue;
        }
        if (z->state == 3) break;
        if (z->state == 0) {
            if ((e = read_header(z))) break;
            continue;
        }
        if (z->state == 1) {
            if (!z->stored_left) { z->state = z->final ? 3 : 0; continue; }
            uint32_t v;
            if ((e = bits(z, 8, &v))) break;
            put(z, (uint8_t)v);
            out[done++] = (uint8_t)v;
            z->stored_left--;
            continue;
        }
        /* the hot loop: codes from the fast tables while 32 bits are buffered, written to `out` only; a match is
         * copied from `out` itself, or from the window for bytes from before this call. The window gets this
         * call's bytes in one copy on the way out. Anything else (a long code, an end of block, the input running
         * low, the output nearly full) falls through to the general path below, as before. */
        {
            fa_bytes_t *in = &z->in;
            uint64_t bb = z->bitbuf;
            int bc = z->bitcnt;
            const uint32_t m = (1u << FAST_BITS) - 1;
            const size_t start = done;
            const uint64_t base = z->wtotal - start;   /* logical position of out[0] */
            while (n - done >= 258 + 8) {                    /* a match and its 8-byte over-copy fit */
                if (bc < 32) {
                    while (bc <= 56 && in->pos < in->len) { bb |= (uint64_t)in->buf[in->pos++] << bc; bc += 8; }
                    if (bc < 32) break;
                }
                uint16_t f = z->lit.fast[bb & m];
                int l = f >> 9;
                if (!l) break;
                int sym = f & 511;
                if (sym < 256) {
                    bb >>= l; bc -= l;
                    out[done++] = (uint8_t)sym;
                    continue;
                }
                if (sym == 256 || sym >= 257 + 28) break;   /* end of block, and length 258 / Deflate64's 16 bits */
                int ls = sym - 257, le = LEXTRA[ls];         /* length: at most 5 extra bits, then the distance code */
                if (l + le + FAST_BITS > bc) break;
                uint16_t g = z->dist.fast[(bb >> (l + le)) & m];
                int dl = g >> 9;
                if (!dl) break;
                int dsym = g & 511;
                if (dsym >= (z->d64 ? 32 : 30)) break;       /* the general path reports it */
                int de = DEXTRA[dsym];
                if (l + le + dl + de > bc) break;            /* 11 + 5 + 11 + 14 bits; 32 are not always enough */
                uint32_t len = LBASE[ls] + (uint32_t)((bb >> l) & ((1u << le) - 1));
                uint32_t dist = DBASE[dsym] + (uint32_t)((bb >> (l + le + dl)) & ((1u << de) - 1));
                uint64_t have = base + done;                 /* bytes of history, this call's included */
                if (dist > have || dist > z->wmask + 1) { e = FULTA_ARC_ERR_CORRUPT; break; }
                bb >>= l + le + dl + de; bc -= l + le + dl + de;
                uint8_t *o = out + done;
                if (dist <= done) {                          /* the source is in `out` */
                    const uint8_t *src = o - dist;
                    if (dist >= 8) {                         /* 8 at a time, never reading what it writes */
                        for (uint32_t k = 0; k < len; k += 8) memcpy(o + k, src + k, 8);
                    } else {
                        for (uint32_t k = 0; k < len; k++) o[k] = src[k];
                    }
                } else {                                     /* starts before this call: the window, then `out` */
                    uint64_t p = have - dist;                /* p < base: the window holds [base - ring, base) */
                    uint32_t w = base - p < len ? (uint32_t)(base - p) : len;
                    size_t wi = (size_t)(p & z->wmask), c1 = z->wmask + 1u - wi;
                    if (c1 > w) c1 = w;
                    memcpy(o, z->window + wi, c1);           /* the window is not `out`: no overlap */
                    memcpy(o + c1, z->window, w - c1);       /* the part past the ring's end, if any */
                    /* then from out[0...]: w < len means dist == done + w, so o[k] is out[k - w] */
                    for (uint32_t k = w; k < len; k++) o[k] = out[k - w];
                }
                done += len;
            }
            z->bitbuf = bb;
            z->bitcnt = bc;
            size_t k = done - start;                         /* the window takes this call's new bytes */
            const uint8_t *src = out + start;
            if (k > z->wmask + 1u) { src += k - (z->wmask + 1u); z->wtotal += k - (z->wmask + 1u); k = z->wmask + 1u; }
            while (k) {
                size_t ti = (size_t)(z->wtotal & z->wmask), c = z->wmask + 1u - ti;
                if (c > k) c = k;
                memcpy(z->window + ti, src, c);
                z->wtotal += c; src += c; k -= c;
            }
            if (e) break;
        }
        int sym;
        if ((e = decode(z, &z->lit, &sym))) break;
        if (sym < 256) {
            put(z, (uint8_t)sym);
            out[done++] = (uint8_t)sym;
            continue;
        }
        if (sym == 256) { z->state = z->final ? 3 : 0; continue; }
        sym -= 257;
        if (sym >= 29) { e = FULTA_ARC_ERR_CORRUPT; break; }
        uint32_t extra, len;
        if (z->d64 && sym == 28) {
            if ((e = bits(z, 16, &extra))) break;
            len = 3 + extra;
        } else {
            if ((e = bits(z, LEXTRA[sym], &extra))) break;
            len = LBASE[sym] + extra;
        }
        int dsym;
        if ((e = decode(z, &z->dist, &dsym))) break;
        if (dsym >= (z->d64 ? 32 : 30)) { e = FULTA_ARC_ERR_CORRUPT; break; }
        if ((e = bits(z, DEXTRA[dsym], &extra))) break;
        uint32_t dist = DBASE[dsym] + extra;
        if (dist > z->wtotal || dist > z->wmask + 1) { e = FULTA_ARC_ERR_CORRUPT; break; }
        z->copy_len = len;
        z->copy_dist = dist;
    }
    if (e && done == 0) { z->err = e; return e; }
    if (e) z->err = e;                 /* report what was produced; the error comes back on the next call */
    z->produced += done;
    *got = done;
    if (!done && z->out_size != UINT64_MAX && z->produced < z->out_size) return FULTA_ARC_ERR_TRUNCATED;
    return FULTA_ARC_OK;
}

/* The input taken but not used: the whole bytes still in the bit buffer (past the byte boundary the stream ended
 * on), then the rest of the read-ahead buffer. */
static fulta_arc_err_t inflate_unused(fa_stream_t *s, fa_buf_t *out) {
    inflate_stream_t *z = (inflate_stream_t *)s;
    int drop = z->bitcnt & 7;
    uint64_t bb = z->bitbuf >> drop;
    uint8_t tail[8];
    int nb = (z->bitcnt - drop) / 8;
    for (int i = 0; i < nb; i++, bb >>= 8) tail[i] = (uint8_t)bb;
    fulta_arc_err_t e = fa_buf_append(out, fa_bytes(tail, (size_t)nb));
    if (!e && z->in.pos < z->in.len) e = fa_buf_append(out, fa_bytes(z->in.buf + z->in.pos, z->in.len - z->in.pos));
    return e;
}

static void inflate_destroy(fa_stream_t *s) {
    inflate_stream_t *z = (inflate_stream_t *)s;
    fa_stream_destroy(z->src);
    fa_release(s->alloc, z->window);
    fa_release(s->alloc, z);
}

/* Zeroed but for the read-ahead buffer and the tables, which are written before they are read: they are most of the
 * block, and an archive of many small entries makes one of these for each. */
static inflate_stream_t *inflate_new(proven_allocator_t a) {
    inflate_stream_t *z = fa_alloc(a, sizeof *z);
    if (!z) return NULL;
    memset(&z->base, 0, sizeof z->base);
    z->src = NULL;
    z->d64 = z->final = false;
    z->out_size = z->produced = z->bitbuf = z->wtotal = 0;
    z->bitcnt = z->state = 0;
    z->window = NULL;
    z->wmask = z->stored_left = z->copy_len = z->copy_dist = 0;
    z->err = FULTA_ARC_OK;
    return z;
}

fulta_arc_err_t fa_dec_deflate(fa_stream_t *in, bool deflate64, uint64_t out_size, fa_stream_t **out) {
    proven_allocator_t a = in->alloc;
    inflate_stream_t *z = inflate_new(a);
    if (!z) { fa_stream_destroy(in); return FULTA_ARC_ERR_NOMEM; }
    z->window = fa_alloc(a, 65536);
    if (!z->window) { fa_release(a, z); fa_stream_destroy(in); return FULTA_ARC_ERR_NOMEM; }
    z->wmask = 65535;
    z->src = in;
    fa_bytes_init(&z->in, in);
    z->d64 = deflate64;
    z->out_size = out_size;
    z->base.alloc = a;
    z->base.read = inflate_read;
    z->base.destroy = inflate_destroy;
    z->base.unused = inflate_unused;
    *out = &z->base;
    return FULTA_ARC_OK;
}

/* Raw Deflate with a preset dictionary (MSZIP): a CAB MSZIP block is an independent Deflate stream whose LZ77
 * back-references may reach into the previous block's output. We seed the sliding window with the previous
 * (cumulative) output's last <=32 KiB and set wtotal to its length, so `dist <= dictlen` reads the dict and the
 * `dist > wtotal` guard still holds. The ring is a full 64 KiB and dictlen is capped at 32768, so this block's
 * <=32768 bytes of output (which start at window[dictlen]) never wrap over the dict. See cab.md, [MS-CAB] / RFC 1951. */
fulta_arc_err_t fa_dec_deflate_dict(fa_stream_t *in, uint64_t out_size, const uint8_t *dict, size_t dictlen,
                                    fa_stream_t **out) {
    proven_allocator_t a = in->alloc;
    inflate_stream_t *z = inflate_new(a);
    if (!z) { fa_stream_destroy(in); return FULTA_ARC_ERR_NOMEM; }
    z->window = fa_alloc(a, 65536);
    if (!z->window) { fa_release(a, z); fa_stream_destroy(in); return FULTA_ARC_ERR_NOMEM; }
    z->wmask = 65535;
    if (dictlen > 32768) { dict += dictlen - 32768; dictlen = 32768; }
    if (dictlen) memcpy(z->window, dict, dictlen);
    z->wtotal = dictlen;
    z->src = in;
    fa_bytes_init(&z->in, in);
    z->out_size = out_size;
    z->base.alloc = a;
    z->base.read = inflate_read;
    z->base.destroy = inflate_destroy;
    *out = &z->base;
    return FULTA_ARC_OK;
}

/* ---- one whole Deflate stream from memory, with no allocation (a worker's BGZF member, D-066) ---------------- */

typedef struct mem_src { fa_stream_t base; const uint8_t *p; size_t n, pos; } mem_src_t;

static fulta_arc_err_t mem_src_read(fa_stream_t *s, void *buf, size_t n, size_t *got) {
    mem_src_t *m = (mem_src_t *)s;
    size_t k = m->n - m->pos;
    if (k > n) k = n;
    memcpy(buf, m->p + m->pos, k);
    m->pos += k;
    *got = k;
    return FULTA_ARC_OK;
}

struct fa_inflate_work { inflate_stream_t z; mem_src_t src; uint8_t window[65536]; };

size_t fa_inflate_work_size(void) { return sizeof(struct fa_inflate_work); }

fulta_arc_err_t fa_inflate_mem(void *work, const uint8_t *in, size_t n, uint8_t *out, size_t cap, size_t *used,
                               size_t *out_len) {
    struct fa_inflate_work *w = work;
    *used = *out_len = 0;
    memset(&w->z, 0, sizeof w->z);
    memset(&w->src, 0, sizeof w->src);
    w->src.base.read = mem_src_read;
    w->src.p = in;
    w->src.n = n;
    w->z.window = w->window;
    w->z.wmask = 65535;
    w->z.src = &w->src.base;
    fa_bytes_init(&w->z.in, &w->src.base);
    w->z.out_size = UINT64_MAX;
    size_t len = 0;
    for (;;) {
        uint8_t extra;
        size_t g = 0;
        bool room = len < cap;
        fulta_arc_err_t e = inflate_read(&w->z.base, room ? out + len : &extra, room ? cap - len : 1, &g);
        if (e) { *out_len = len; return e; }
        if (!g) break;
        if (!room) { *out_len = len; return FULTA_ARC_ERR_CORRUPT; }   /* more than the caller's size */
        len += g;
    }
    *out_len = len;
    size_t unread = (w->src.n - w->src.pos) + (w->z.in.len - w->z.in.pos) + (size_t)((w->z.bitcnt - (w->z.bitcnt & 7)) / 8);
    *used = n - unread;
    return FULTA_ARC_OK;
}
