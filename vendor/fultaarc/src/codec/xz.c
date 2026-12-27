/* SPDX-License-Identifier: MIT */
/* xz.c - FultaArc: the .xz container (ZIP method 95), over a known byte range. MIT.
 * Written from codec-xz.md (FultaArc's document of the public-domain "The .xz File Format" 1.2.1 by Lasse
 * Collin and Igor Pavlov). Blocks are located through the index at the end of each stream, so each block's packed
 * size is exact; LZMA2 and the filters are FultaArc's codecs. Checks: none, CRC-32, CRC-64, SHA-256. */
#include "../core/internal.h"

typedef struct xz_blk { uint64_t data_off, data_len, unc; uint8_t check_type; uint64_t check_off;
                        uint64_t hcs, hus;   /* the header's compressed and uncompressed sizes; UINT64_MAX: not given */
                        uint8_t nfilt; uint64_t fid[4]; uint8_t fprops[4][8]; uint8_t fplen[4]; } xz_blk_t;

/* Blocks decoded in parallel (RFC-0005): parts in input order, made, submitted and freed by the calling thread. */
typedef struct xz_ring {
    fa_par_t *par;
    struct xz_part **slot;
    unsigned cap, head, count;
    uint64_t used;                      /* bytes the parts in the ring hold */
} xz_ring_t;

typedef struct xz_stream {
    fa_stream_t base;
    fa_range_t range;
    xz_blk_t *blk;
    size_t nblk, cur;
    fa_stream_t *s;                     /* the current block's decoder, over a borrow of pb */
    fa_stream_t *pb;                    /* the current block's data, so what LZMA2 used can be counted */
    uint64_t left;                      /* bytes of the current block still to give */
    uint32_t crc32;
    uint64_t crc64;
    fa_sha256_t sha;
    const fa_limits_t *lim;
    fa_limits_t limits;
    xz_ring_t ring;                     /* parallel blocks: blk[cur .. cur + ring.count) */
    size_t next;                        /* the next block to make a part of */
    bool par_tried;
    fulta_arc_err_t err;                /* sticky, once a part has failed */
    fulta_arc_err_t defect;             /* lenient (keep_damaged): the first block defect, given after the last byte */
    uint64_t vbase;                     /* the bytes before blk[cur] that passed a check: blk[cur]'s offset, until a
                                           block with no check (type 0) passes, which no byte after it can follow */
    bool unchecked;                     /* such a block has passed */
} xz_stream_t;

/* Damage in blk[cur]: noted for the extraction's report (lim->damage, the calling thread only). */
static void xz_note(xz_stream_t *z, fulta_arc_err_t e) { fa_damage_note(z->lim->damage, e, z->vbase); }

/* blk[cur] passed: the checked prefix grows by it if it has a check. */
static void xz_passed(xz_stream_t *z, const xz_blk_t *b) {
    if (!b->check_type) z->unchecked = true;
    if (!z->unchecked) z->vbase += b->unc;
}

/* CRC-64/XZ (ECMA-182, reflected): proven's, folded by carry-less multiply where the processor has it */
static uint64_t crc64(uint64_t crc, const uint8_t *p, size_t n) {
    return proven_crc64_update(crc, (proven_mem_view_t){.ptr = p, .size = n});
}

static const uint8_t CHECK_SIZE[16] = {0, 4, 4, 4, 8, 8, 8, 16, 16, 16, 32, 32, 32, 64, 64, 64};

/* VLI (codec-xz.md 1.2): 7 bits per byte, least significant first, at most 9 bytes */
static bool vli(const uint8_t *p, size_t n, size_t *pos, uint64_t *v) {
    *v = 0;
    for (int i = 0; i < 9; i++) {
        if (*pos >= n) return false;
        uint8_t b = p[(*pos)++];
        *v |= (uint64_t)(b & 0x7F) << (7 * i);
        if (!(b & 0x80)) return !(i > 0 && b == 0);
    }
    return false;
}

/* A block header's flags and filters (codec-xz.md 3.1), CRC already checked. *csize / *usize: the sizes it gives, or
 * UINT64_MAX when absent (either may be NULL). */
static fulta_arc_err_t block_header(const uint8_t *hdr, size_t hs, xz_blk_t *b, uint64_t *csize, uint64_t *usize) {
    uint8_t fl = hdr[1];
    if (fl & 0x3C) return FULTA_ARC_ERR_UNSUPPORTED;
    size_t q = 2;
    uint64_t v = UINT64_MAX;
    if (csize) *csize = UINT64_MAX;
    if (usize) *usize = UINT64_MAX;
    if (fl & 0x40) { if (!vli(hdr, hs - 4, &q, &v) || !v) return FULTA_ARC_ERR_CORRUPT; if (csize) *csize = v; }
    if (fl & 0x80) { if (!vli(hdr, hs - 4, &q, &v)) return FULTA_ARC_ERR_CORRUPT; if (usize) *usize = v; }
    b->nfilt = (fl & 3) + 1;
    for (int k = 0; k < b->nfilt; k++) {
        uint64_t ps;
        if (!vli(hdr, hs - 4, &q, &b->fid[k]) || !vli(hdr, hs - 4, &q, &ps) || ps > 8 || q + ps > hs - 4) return FULTA_ARC_ERR_CORRUPT;
        memcpy(b->fprops[k], hdr + q, (size_t)ps);
        b->fplen[k] = (uint8_t)ps;
        q += (size_t)ps;
    }
    for (size_t k = q; k < hs - 4; k++) if (hdr[k]) return FULTA_ARC_ERR_CORRUPT;   /* header padding is zero */
    return FULTA_ARC_OK;
}

static fulta_arc_err_t parse(xz_stream_t *z, uint64_t off, uint64_t len) {
    uint64_t end = off + len;
    while (end > off) {
        /* skip stream padding (zero bytes in groups of four) */
        uint8_t ft[12];
        fulta_arc_err_t e = fa_range_read_exact(&z->range, end - 4, fa_bytes_mut(ft, 4));
        if (e) return e;
        if (!fa_le32(ft)) { end -= 4; continue; }
        if (end - off < 24) return FULTA_ARC_ERR_CORRUPT;
        if ((e = fa_range_read_exact(&z->range, end - 12, fa_bytes_mut(ft, 12)))) return e;
        if (ft[10] != 'Y' || ft[11] != 'Z' || fa_crc32(0, fa_bytes(ft + 4, 6)) != fa_le32(ft)) return FULTA_ARC_ERR_CORRUPT;
        uint8_t check = ft[9] & 0x0F;
        uint64_t isize = ((uint64_t)fa_le32(ft + 4) + 1) * 4;
        if (isize > end - off - 24 || isize > (64u << 20)) return FULTA_ARC_ERR_CORRUPT;
        uint64_t ipos = end - 12 - isize;
        uint8_t *ix = fa_alloc(z->base.alloc, (size_t)isize);
        if (!ix) return FULTA_ARC_ERR_NOMEM;
        if ((e = fa_range_read_exact(&z->range, ipos, fa_bytes_mut(ix, (size_t)isize)))) { fa_release(z->base.alloc, ix); return e; }
        size_t p = 1;
        uint64_t nrec;
        if (ix[0] != 0 || !vli(ix, (size_t)isize, &p, &nrec) || nrec > isize / 2 || fa_crc32(0, fa_bytes(ix, (size_t)isize - 4)) != fa_le32(ix + isize - 4)) {
            fa_release(z->base.alloc, ix);
            return FULTA_ARC_ERR_CORRUPT;
        }
        uint64_t total = 0;
        uint64_t *uns = fa_zalloc(z->base.alloc, nrec ? (size_t)nrec : 1, sizeof *uns), *unc = fa_zalloc(z->base.alloc, nrec ? (size_t)nrec : 1, sizeof *unc);
        if (!uns || !unc) { fa_release(z->base.alloc, ix); fa_release(z->base.alloc, uns); fa_release(z->base.alloc, unc); return FULTA_ARC_ERR_NOMEM; }
        for (uint64_t i = 0; i < nrec; i++) {
            if (!vli(ix, (size_t)isize, &p, &uns[i]) || !vli(ix, (size_t)isize, &p, &unc[i]) || !uns[i]) { e = FULTA_ARC_ERR_CORRUPT; break; }
            if (uns[i] > UINT64_MAX - 3) { e = FULTA_ARC_ERR_CORRUPT; break; }
            uint64_t padded = (uns[i] + 3) & ~(uint64_t)3;
            if (off > ipos || ipos - off < 12 || total > ipos - off - 12 || padded > ipos - off - 12 - total) {
                e = FULTA_ARC_ERR_CORRUPT;
                break;
            }
            total += padded;
        }
        fa_release(z->base.alloc, ix);
        if (!e && (off > ipos || ipos - off < 12 || total > ipos - off - 12)) e = FULTA_ARC_ERR_CORRUPT;
        uint64_t sstart = e ? 0 : (ipos - total - 12);
        uint8_t sh[12];
        if (!e) e = fa_range_read_exact(&z->range, sstart, fa_bytes_mut(sh, 12));
        if (!e && (memcmp(sh, "\xFD" "7zXZ\0", 6) != 0 || memcmp(sh + 6, ft + 8, 2) != 0 || fa_crc32(0, fa_bytes(sh + 6, 2)) != fa_le32(sh + 8)))
            e = FULTA_ARC_ERR_CORRUPT;
        /* blocks of this stream go in front of those of later streams */
        if (!e && (nrec > SIZE_MAX / sizeof *z->blk || z->nblk > SIZE_MAX / sizeof *z->blk - (size_t)nrec))
            e = FULTA_ARC_ERR_CORRUPT;
        xz_blk_t *nb = e ? NULL : fa_resize(z->base.alloc, z->blk, z->nblk * sizeof *nb, (z->nblk + (size_t)nrec) * sizeof *nb);
        if (!e && !nb) e = FULTA_ARC_ERR_NOMEM;
        if (e) { fa_release(z->base.alloc, uns); fa_release(z->base.alloc, unc); return e; }
        memmove(nb + nrec, nb, z->nblk * sizeof *nb);
        z->blk = nb;
        uint64_t bp = sstart + 12;
        for (uint64_t i = 0; i < nrec && !e; i++) {
            xz_blk_t *b = &nb[i];
            memset(b, 0, sizeof *b);
            uint8_t hdr[1024];
            if ((e = fa_range_read_exact(&z->range, bp, fa_bytes_mut(hdr, 1)))) break;
            size_t hs = ((size_t)hdr[0] + 1) * 4;
            if (!hdr[0] || hs > uns[i]) { e = FULTA_ARC_ERR_CORRUPT; break; }
            if ((e = fa_range_read_exact(&z->range, bp, fa_bytes_mut(hdr, hs)))) break;
            if (fa_crc32(0, fa_bytes(hdr, hs - 4)) != fa_le32(hdr + hs - 4)) { e = FULTA_ARC_ERR_CORRUPT; break; }
            if ((e = block_header(hdr, hs, b, &b->hcs, &b->hus))) break;
            uint64_t cs = CHECK_SIZE[check];
            if (uns[i] < hs + cs) { e = FULTA_ARC_ERR_CORRUPT; break; }
            b->data_off = bp + hs;
            b->data_len = uns[i] - hs - cs;
            b->unc = unc[i];
            b->check_type = check;
            /* layout is [Header][Compressed Data][Block Padding][Check]: the Check is the last `cs` bytes before
             * the 4-byte-aligned block end, not immediately after the data (Unpadded Size excludes Block Padding). */
            b->check_off = bp + ((uns[i] + 3) & ~(uint64_t)3) - cs;
            bp += (uns[i] + 3) & ~(uint64_t)3;
        }
        fa_release(z->base.alloc, uns);
        fa_release(z->base.alloc, unc);
        if (e) return e;
        z->nblk += nrec;
        end = sstart;
    }
    return FULTA_ARC_OK;
}

/* The block's filter chain over `s` (which it takes, also on failure): LZMA2 last, Delta and the branch filters
 * before it. `unc`: the bound on its output, or UINT64_MAX to decode to LZMA2's end. `hint`: the size the LZMA2
 * dictionary is chosen for (fa_dec_lzma2_hint). */
static fulta_arc_err_t chain(const xz_blk_t *b, fa_stream_t *s, uint64_t unc, uint64_t hint, const fa_limits_t *lim,
                             fa_stream_t **out) {
    fulta_arc_err_t e = FULTA_ARC_OK;
    for (int k = b->nfilt - 1; k >= 0 && !e; k--) {
        uint64_t id = b->fid[k];
        const uint8_t *pp = b->fprops[k];
        if (id == 0x21) {
            if (b->fplen[k] != 1 || k != b->nfilt - 1) { fa_stream_destroy(s); return FULTA_ARC_ERR_CORRUPT; }
            e = fa_dec_lzma2_hint(s, pp[0], unc, hint, lim, &s);
        } else if (k == b->nfilt - 1) {                 /* the last filter must be LZMA2 */
            fa_stream_destroy(s);
            return id == 0x03 || (id >= 0x04 && id <= 0x0B) ? FULTA_ARC_ERR_CORRUPT : FULTA_ARC_ERR_UNSUPPORTED;
        } else if (id == 0x03) {
            if (b->fplen[k] != 1) { fa_stream_destroy(s); return FULTA_ARC_ERR_CORRUPT; }
            e = fa_dec_filter(s, FA_FILTER_DELTA, (uint32_t)pp[0] + 1, &s);
        } else if (id >= 0x04 && id <= 0x0B) {
            static const fa_filter_kind_t K[8] = {FA_FILTER_X86, FA_FILTER_PPC, FA_FILTER_IA64, FA_FILTER_ARM,
                                                  FA_FILTER_ARMT, FA_FILTER_SPARC, FA_FILTER_ARM64, FA_FILTER_RISCV};
            uint32_t start = b->fplen[k] == 4 ? fa_le32(pp) : 0;
            e = fa_dec_filter(s, K[id - 4], start, &s);
        } else {
            fa_stream_destroy(s);
            return FULTA_ARC_ERR_UNSUPPORTED;
        }
    }
    if (e) return e;
    *out = s;
    return FULTA_ARC_OK;
}

/* the block check: `cs` stored bytes against what was computed */
static fulta_arc_err_t check_cmp(uint8_t type, uint32_t c32, uint64_t c64, fa_sha256_t *sha, const uint8_t *want) {
    uint8_t got[32];
    if (type == 1) { fa_put_le32(got, c32); if (memcmp(got, want, 4)) return FULTA_ARC_ERR_CHECKSUM; }
    else if (type == 4) { fa_put_le64(got, c64); if (memcmp(got, want, 8)) return FULTA_ARC_ERR_CHECKSUM; }
    else if (type == 10) { fa_sha256_final(sha, got); if (memcmp(got, want, 32)) return FULTA_ARC_ERR_CHECKSUM; }
    return FULTA_ARC_OK;
}

/* The block checks the stream reader makes too, for a block that gave its index's uncompressed size: LZMA2 ends
 * there (`dec` gives no byte more), it used every byte of the data and no more (`used_all`), the header's sizes when
 * it gives them are the index's, and the block padding is zero. CORRUPT when one fails. */
static fulta_arc_err_t idx_ended(fa_stream_t *dec) {
    uint8_t x;
    size_t g = 0;
    fulta_arc_err_t e = dec->read(dec, &x, 1, &g);
    if (e == FULTA_ARC_ERR_TRUNCATED || e == FULTA_ARC_ERR_CORRUPT || (!e && g)) return FULTA_ARC_ERR_CORRUPT;
    return e;                                           /* TRUNCATED here: the data ran out before the end byte; */
}                                                       /* anything else (IO, NOMEM) is not a defect */

static fulta_arc_err_t idx_shape(const xz_blk_t *b, bool used_all, const uint8_t *pad, size_t np) {
    if (!used_all) return FULTA_ARC_ERR_CORRUPT;
    if ((b->hcs != UINT64_MAX && b->hcs != b->data_len) || (b->hus != UINT64_MAX && b->hus != b->unc))
        return FULTA_ARC_ERR_CORRUPT;
    for (size_t i = 0; i < np; i++) if (pad[i]) return FULTA_ARC_ERR_CORRUPT;
    return FULTA_ARC_OK;
}

static size_t idx_pad(const xz_blk_t *b) {             /* 0..3, set by parse() */
    return (size_t)(b->check_off - b->data_off - b->data_len);
}

/* A block defect: the error now, or (lenient) kept for after the last byte. */
static fulta_arc_err_t idx_defect(xz_stream_t *z, fulta_arc_err_t d) {
    if (!d) return FULTA_ARC_OK;
    xz_note(z, d);
    if (!z->lim->lenient) return d;
    if (!z->defect) z->defect = d;
    return FULTA_ARC_OK;
}

static fulta_arc_err_t open_block(xz_stream_t *z) {
    xz_blk_t *b = &z->blk[z->cur];
    fa_stream_t *s, *bw = NULL;
    fulta_arc_err_t e = fa_stream_range(z->base.alloc, &z->range, b->data_off, b->data_len, &s);
    if (e) return e;
    if ((e = fa_stream_pushback(s, &z->pb))) return e;  /* takes s, also on failure */
    if ((e = fa_stream_borrow(z->pb, &bw)) ||
        (e = chain(b, bw, UINT64_MAX, b->unc, z->lim, &s))) {   /* to LZMA2's end byte; dictionary for unc */
        fa_stream_destroy(z->pb);
        z->pb = NULL;
        return e;
    }
    z->s = s;
    z->left = b->unc;
    z->crc32 = 0;
    z->crc64 = 0;
    fa_sha256_init(&z->sha);
    return FULTA_ARC_OK;
}

static void close_block(xz_stream_t *z) {
    fa_stream_destroy(z->s);
    fa_stream_destroy(z->pb);
    z->s = NULL;
    z->pb = NULL;
}

static fulta_arc_err_t finish_block(xz_stream_t *z) {
    xz_blk_t *b = &z->blk[z->cur];
    uint8_t tail[3 + 64];
    size_t np = idx_pad(b), cs = CHECK_SIZE[b->check_type];
    fulta_arc_err_t d = idx_ended(z->s), e;
    if (d && d != FULTA_ARC_ERR_CORRUPT) return d;      /* a failure, not a defect: never kept */
    bool used_all = false;
    if (!d) {
        if ((e = fa_stream_give_back(z->s, z->pb))) return e;
        used_all = fa_stream_pb_pos(z->pb) == b->data_len;
    }
    if ((e = fa_range_read_exact(&z->range, b->data_off + b->data_len, fa_bytes_mut(tail, np + cs)))) return e;
    if (!d) d = idx_shape(b, used_all, tail, np);
    if ((e = idx_defect(z, d))) return e;
    if ((e = check_cmp(b->check_type, z->crc32, z->crc64, &z->sha, tail + np))) return e;
    close_block(z);
    xz_passed(z, b);
    z->cur++;
    return FULTA_ARC_OK;
}

static fulta_arc_err_t ring_start(proven_allocator_t a, xz_ring_t *r, const fa_limits_t *lim, uint64_t parts);
static void ring_destroy(proven_allocator_t a, xz_ring_t *r);
static int idx_par_step(xz_stream_t *z, uint8_t *buf, size_t n, size_t *got, fulta_arc_err_t *err);

static fulta_arc_err_t xz_read_core(fa_stream_t *st, void *buf, size_t n, size_t *got) {
    xz_stream_t *z = (xz_stream_t *)st;
    *got = 0;
    if (z->err) return z->err;
    if (!z->par_tried) {                                /* parallel blocks (RFC-0005): two blocks or more */
        z->par_tried = true;
        fulta_arc_err_t e = z->nblk >= 2 ? ring_start(st->alloc, &z->ring, z->lim, z->nblk) : FULTA_ARC_OK;
        if (e) return e;
    }
    while (*got < n) {
        if (!z->s && z->ring.par && z->cur < z->nblk) {
            fulta_arc_err_t e;
            if (idx_par_step(z, buf, n, got, &e)) {
                if (e) {                                /* the bytes before the error first, then the error */
                    z->err = e;
                    return *got ? FULTA_ARC_OK : e;
                }
                continue;
            }
            z->next = z->cur + 1;                       /* block cur decodes in line */
        }
        if (!z->s) {
            if (z->cur >= z->nblk) {                    /* the end: a kept defect after the last byte */
                if (z->defect && !*got) return z->err = z->defect;
                break;
            }
            fulta_arc_err_t e = open_block(z);
            if (e) return e;
        }
        if (!z->left) {
            fulta_arc_err_t e = finish_block(z);
            if (e) return e;
            continue;
        }
        size_t want = n - *got;
        if (want > z->left) want = (size_t)z->left;
        size_t g = 0;
        fulta_arc_err_t e = z->s->read(z->s, (uint8_t *)buf + *got, want, &g);
        if (e) {                                        /* what decoded before the error goes out, as a part's does */
            if (g <= want) *got += g;
            return e;
        }
        if (!g) return FULTA_ARC_ERR_TRUNCATED;
        uint8_t *p = (uint8_t *)buf + *got;
        uint8_t ct = z->blk[z->cur].check_type;
        if (ct == 1) z->crc32 = fa_crc32(z->crc32, fa_bytes(p, g));
        else if (ct == 4) z->crc64 = crc64(z->crc64, p, g);
        else if (ct == 10) fa_sha256_update(&z->sha, p, g);
        *got += g;
        z->left -= g;
    }
    return FULTA_ARC_OK;
}

/* A failure is noted against the block it is in and made sticky. Bytes this call already holds go out first, as the
 * parts give theirs (RFC-0005 rule 4), so one thread and N give the same bytes before an error. */
static fulta_arc_err_t xz_read(fa_stream_t *st, void *buf, size_t n, size_t *got) {
    xz_stream_t *z = (xz_stream_t *)st;
    fulta_arc_err_t e = xz_read_core(st, buf, n, got);
    if (!e || e == FULTA_ARC_ERR_CANCELLED) return e;   /* a cancel: as it was, nothing kept */
    xz_note(z, e);
    z->err = e;
    return *got ? FULTA_ARC_OK : e;
}

static void xz_destroy(fa_stream_t *st) {
    xz_stream_t *z = (xz_stream_t *)st;
    ring_destroy(st->alloc, &z->ring);
    close_block(z);
    fa_release(st->alloc, z->blk);
    fa_release(st->alloc, z->range.pieces);
    fa_release(st->alloc, z);
}

fulta_arc_err_t fa_dec_xz_range(const fa_range_t *r, uint64_t off, uint64_t len, const fa_limits_t *lim,
                                fa_stream_t **out) {
    proven_allocator_t a = lim ? lim->alloc : proven_heap_allocator();
    xz_stream_t *z = fa_zalloc(a, 1, sizeof *z);
    if (!z) return FULTA_ARC_ERR_NOMEM;
    z->range.pieces = fa_zalloc(a, r->count, sizeof *r->pieces);
    if (!z->range.pieces) { fa_release(a, z); return FULTA_ARC_ERR_NOMEM; }
    memcpy(z->range.pieces, r->pieces, r->count * sizeof *r->pieces);
    z->range.count = r->count;
    z->range.size = r->size;
    if (lim) z->limits = *lim;
    z->limits.alloc = a;
    z->lim = &z->limits;
    z->base.alloc = a;
    z->base.read = xz_read;
    z->base.destroy = xz_destroy;
    fulta_arc_err_t e = len < 12 ? FULTA_ARC_ERR_CORRUPT : parse(z, off, len);
    if (e) { xz_destroy(&z->base); return e; }
    *out = &z->base;
    return FULTA_ARC_OK;
}

/* ---- forward-only (the stream API): stream header, blocks, index and footer read front to back -------------------
 * Each block's sizes come from what LZMA2 used, checked against its header when given, and its check right after its
 * padding. The index at the end must list the same blocks: its records are compared through a running count, sums
 * and CRC-32 of the (unpadded, uncompressed) pairs, so memory does not grow with the number of blocks. Concatenated
 * streams follow one another, with stream padding between them. */

typedef struct xz_rec { uint64_t count, sum_unpadded, sum_unc; uint32_t crc; } xz_rec_t;

static void rec_add(xz_rec_t *r, uint64_t unpadded, uint64_t unc) {
    uint8_t p[16];
    fa_put_le64(p, unpadded);
    fa_put_le64(p + 8, unc);
    r->count++;
    r->sum_unpadded += unpadded;
    r->sum_unc += unc;
    r->crc = fa_crc32(r->crc, fa_bytes(p, 16));
}

typedef struct xz_fwd {
    fa_stream_t base;
    fa_stream_t *pb;                    /* the input (owned) */
    fa_stream_t *s;                     /* the current block's chain, over a borrow of pb */
    const fa_limits_t *lim;
    fa_limits_t limits;
    bool in_stream, done;
    int streams;                        /* streams begun */
    uint8_t flags[2];                   /* the stream flags; check = flags[1] & 0x0F */
    xz_blk_t b;
    uint64_t hs, data_start, csize_hdr, usize_hdr, produced;
    uint32_t crc32;
    uint64_t crc64;
    fa_sha256_t sha;
    xz_rec_t blocks;                    /* the blocks of the current stream, as decoded */
    /* parallel blocks (RFC-0005): blocks whose header gives both sizes are read ahead into parts and decoded by the
       pool; `ring` holds them in order. Everything here is the calling thread's. */
    bool par_tried;
    xz_ring_t ring;
    fulta_arc_err_t ra_err;             /* an error met while reading ahead, given out after the parts before it */
    int pending;                        /* what reading ahead stopped at: P_NONE, P_INDEX or P_INLINE */
    fulta_arc_err_t err;                /* sticky, once a part has failed */
} xz_fwd_t;

enum { P_NONE, P_INDEX, P_INLINE };

static fulta_arc_err_t fwd_byte(xz_fwd_t *z, uint8_t *b, uint32_t *crc) {
    fulta_arc_err_t e = fa_stream_read_exact(z->pb, fa_bytes_mut(b, 1));
    if (!e && crc) *crc = fa_crc32(*crc, fa_bytes(b, 1));
    return e;
}

static fulta_arc_err_t fwd_vli(xz_fwd_t *z, uint64_t *v, uint32_t *crc, uint64_t *nbytes) {
    *v = 0;
    for (int i = 0; i < 9; i++) {
        uint8_t b;
        fulta_arc_err_t e = fwd_byte(z, &b, crc);
        if (e) return e;
        (*nbytes)++;
        *v |= (uint64_t)(b & 0x7F) << (7 * i);
        if (!(b & 0x80)) return (i > 0 && b == 0) ? FULTA_ARC_ERR_CORRUPT : FULTA_ARC_OK;
    }
    return FULTA_ARC_ERR_CORRUPT;
}

/* the 12-byte stream header; at the second stream on, after stream padding, or the input's end (*end) */
static fulta_arc_err_t fwd_stream_header(xz_fwd_t *z, bool *end) {
    uint8_t h[12];
    *end = false;
    if (z->streams) {
        for (;;) {                                      /* stream padding: zero bytes in groups of four */
            size_t got = 0;
            fulta_arc_err_t e = z->pb->read(z->pb, h, 4, &got);
            if (e) return e;
            if (got && got < 4 && (e = fa_stream_read_exact(z->pb, fa_bytes_mut(h + got, 4 - got)))) return FULTA_ARC_ERR_CORRUPT;
            if (!got) { *end = true; return FULTA_ARC_OK; }
            if (fa_le32(h)) break;
        }
        if (fa_stream_read_exact(z->pb, fa_bytes_mut(h + 4, 8))) return FULTA_ARC_ERR_CORRUPT;
    } else {
        fulta_arc_err_t e = fa_stream_read_exact(z->pb, fa_bytes_mut(h, 12));
        if (e) return e == FULTA_ARC_ERR_TRUNCATED ? FULTA_ARC_ERR_NOT_ARCHIVE : e;
    }
    if (memcmp(h, "\xFD" "7zXZ\0", 6) != 0) return z->streams ? FULTA_ARC_ERR_CORRUPT : FULTA_ARC_ERR_NOT_ARCHIVE;
    if (fa_crc32(0, fa_bytes(h + 6, 2)) != fa_le32(h + 8) || h[6] || (h[7] & 0xF0)) return FULTA_ARC_ERR_CORRUPT;
    memcpy(z->flags, h + 6, 2);
    z->streams++;
    z->in_stream = true;
    z->blocks = (xz_rec_t){0};
    return FULTA_ARC_OK;
}

/* the index (its indicator byte already read) and the footer, against the blocks decoded */
static fulta_arc_err_t fwd_index(xz_fwd_t *z) {
    uint32_t crc = fa_crc32(0, fa_bytes("\0", 1));
    uint64_t size = 1, nrec;
    fulta_arc_err_t e = fwd_vli(z, &nrec, &crc, &size);
    if (e) return e == FULTA_ARC_ERR_TRUNCATED ? e : FULTA_ARC_ERR_CORRUPT;
    if (nrec != z->blocks.count) return FULTA_ARC_ERR_CORRUPT;
    xz_rec_t ix = {0};
    for (uint64_t i = 0; i < nrec; i++) {
        uint64_t unp, unc;
        if ((e = fwd_vli(z, &unp, &crc, &size)) || (e = fwd_vli(z, &unc, &crc, &size))) return e;
        rec_add(&ix, unp, unc);
    }
    if (ix.sum_unpadded != z->blocks.sum_unpadded || ix.sum_unc != z->blocks.sum_unc || ix.crc != z->blocks.crc)
        return FULTA_ARC_ERR_CORRUPT;
    while (size & 3) {                                  /* index padding */
        uint8_t b;
        if ((e = fwd_byte(z, &b, &crc))) return e;
        if (b) return FULTA_ARC_ERR_CORRUPT;
        size++;
    }
    uint8_t t[4 + 12];
    if ((e = fa_stream_read_exact(z->pb, fa_bytes_mut(t, sizeof t)))) return e;
    if (fa_le32(t) != crc) return FULTA_ARC_ERR_CORRUPT;
    const uint8_t *f = t + 4;                           /* footer: CRC32, backward size, flags, "YZ" */
    if (f[10] != 'Y' || f[11] != 'Z' || fa_crc32(0, fa_bytes(f + 4, 6)) != fa_le32(f) ||
        ((uint64_t)fa_le32(f + 4) + 1) * 4 != size + 4 || memcmp(f + 8, z->flags, 2) != 0)
        return FULTA_ARC_ERR_CORRUPT;
    z->in_stream = false;
    return FULTA_ARC_OK;
}

/* the block header (its first byte already read) into z->b, z->hs, z->csize_hdr, z->usize_hdr */
static fulta_arc_err_t fwd_block_header(xz_fwd_t *z, uint8_t first) {
    uint8_t hdr[1024];
    hdr[0] = first;
    size_t hs = ((size_t)first + 1) * 4;
    fulta_arc_err_t e = fa_stream_read_exact(z->pb, fa_bytes_mut(hdr + 1, hs - 1));
    if (e) return e;
    if (fa_crc32(0, fa_bytes(hdr, hs - 4)) != fa_le32(hdr + hs - 4)) return FULTA_ARC_ERR_CORRUPT;
    memset(&z->b, 0, sizeof z->b);
    if ((e = block_header(hdr, hs, &z->b, &z->csize_hdr, &z->usize_hdr))) return e;
    z->b.check_type = z->flags[1] & 0x0F;
    z->hs = hs;
    return FULTA_ARC_OK;
}

/* decode the block whose header was just read on this thread, as its data is read */
static fulta_arc_err_t fwd_inline_block(xz_fwd_t *z) {
    fulta_arc_err_t e;
    z->data_start = fa_stream_pb_pos(z->pb);
    z->produced = 0;
    z->crc32 = 0;
    z->crc64 = 0;
    fa_sha256_init(&z->sha);
    fa_stream_t *bw = NULL;
    if ((e = fa_stream_borrow(z->pb, &bw))) return e;
    return chain(&z->b, bw, UINT64_MAX, UINT64_MAX, z->lim, &z->s);   /* to LZMA2's own end, so its end byte is used */
}

static fulta_arc_err_t fwd_close_block(xz_fwd_t *z) {
    fulta_arc_err_t e = fa_stream_give_back(z->s, z->pb);
    fa_stream_destroy(z->s);
    z->s = NULL;
    if (e) return e;
    uint64_t csize = fa_stream_pb_pos(z->pb) - z->data_start;
    if ((z->csize_hdr != UINT64_MAX && z->csize_hdr != csize) || (z->usize_hdr != UINT64_MAX && z->usize_hdr != z->produced))
        return FULTA_ARC_ERR_CORRUPT;
    uint8_t pad[3], want[64];
    size_t np = (size_t)((4 - ((z->hs + csize) & 3)) & 3), cs = CHECK_SIZE[z->b.check_type];
    if ((e = fa_stream_read_exact(z->pb, fa_bytes_mut(pad, np)))) return e;
    for (size_t i = 0; i < np; i++) if (pad[i]) return FULTA_ARC_ERR_CORRUPT;
    if ((e = fa_stream_read_exact(z->pb, fa_bytes_mut(want, cs)))) return e;
    if ((e = check_cmp(z->b.check_type, z->crc32, z->crc64, &z->sha, want))) return e;
    rec_add(&z->blocks, z->hs + csize + cs, z->produced);
    return FULTA_ARC_OK;
}

/* ---- parallel blocks (RFC-0005) ---------------------------------------------------------------------------------
 * A block whose header gives both its compressed and its uncompressed size is a part: the calling thread reads its
 * data, padding and check into `in`, builds its filter chain over that memory and allocates `out` for the whole block,
 * then the pool decodes it. The worker makes the checks the in-line path makes at the block's end (the sizes, the
 * padding, the check) and touches nothing else: its chain was built with no cancel callback, it reads only `in`, and
 * the leftover-input test uses an allocator that refuses. Parts are given out in order; a part's error comes after
 * its decoded bytes, as on one thread. A block without sizes, or one that does not fit the memory bound, decodes in
 * line once the parts before it are out. */

typedef struct part_src { fa_stream_t base; const uint8_t *p; size_t n, pos; } part_src_t;

static fulta_arc_err_t psrc_read(fa_stream_t *s, void *buf, size_t n, size_t *got) {
    part_src_t *m = (part_src_t *)s;
    size_t k = m->n - m->pos;
    if (k > n) k = n;
    memcpy(buf, m->p + m->pos, k);
    m->pos += k;
    *got = k;
    return FULTA_ARC_OK;
}

static void psrc_destroy(fa_stream_t *s) { fa_stream_release(s); }

typedef struct xz_part {
    fa_task_t task;                     /* first: the pool hands the task back */
    xz_blk_t b;
    size_t hs, np, cs;
    uint64_t csize, usize, cost;
    uint8_t *in;                        /* data, padding, check */
    size_t in_len;
    bool short_in;                      /* the input ended inside this block: it decodes what there is, then TRUNCATED */
    bool lenient;                       /* indexed: a block defect goes to `defect`, not `err` */
    fulta_arc_err_t defect;
    part_src_t *src;                    /* the chain's source, over `in` */
    fa_stream_t *dec;
    uint8_t *out;
    size_t out_len, given;
    fulta_arc_err_t err;
} xz_part_t;

static void part_run(fa_task_t *t) {
    xz_part_t *p = (xz_part_t *)t;
    if (p->err) return;                                 /* failed while it was made: nothing to decode */
    size_t produced = 0;
    fulta_arc_err_t e = FULTA_ARC_OK;
    while (produced < p->usize) {
        if (fa_par_aborted(t->par)) { p->err = FULTA_ARC_ERR_CANCELLED; return; }
        size_t want = (size_t)p->usize - produced, g = 0;
        if (want > (1u << 20)) want = 1u << 20;
        e = p->dec->read(p->dec, p->out + produced, want, &g);
        if (e) {                                        /* keep what decoded before the error, as one thread gives it */
            if (g <= want) produced += g;
            break;
        }
        if (!g) break;
        produced += g;
    }
    p->out_len = produced;
    if (!e && produced == p->usize) {                   /* LZMA2 must end here: no byte more */
        uint8_t x;
        size_t g = 0;
        if (!(e = p->dec->read(p->dec, &x, 1, &g)) && g) e = FULTA_ARC_ERR_CORRUPT;
    } else if (!e) e = FULTA_ARC_ERR_CORRUPT;           /* fewer bytes than the header gives */
    if (e == FULTA_ARC_ERR_TRUNCATED && !p->short_in) e = FULTA_ARC_ERR_CORRUPT;   /* LZMA2 ran past csize */
    if (!e && p->dec->unused) {                         /* every byte of the data used, none left over */
        if (fa_stream_has_unused(p->dec)) e = FULTA_ARC_ERR_CORRUPT;
    }
    if (!e && p->short_in) e = FULTA_ARC_ERR_TRUNCATED;  /* the data was whole; its padding or check was cut */
    if (!e && p->src->pos != p->csize) e = FULTA_ARC_ERR_CORRUPT;
    for (size_t i = 0; !e && i < p->np; i++) if (p->in[p->csize + i]) e = FULTA_ARC_ERR_CORRUPT;
    if (!e) {
        uint32_t c32 = 0;
        uint64_t c64 = 0;
        fa_sha256_t sha;
        uint8_t ct = p->b.check_type;
        if (ct == 1) c32 = fa_crc32(0, fa_bytes(p->out, produced));
        else if (ct == 4) c64 = crc64(0, p->out, produced);
        else if (ct == 10) { fa_sha256_init(&sha); fa_sha256_update(&sha, p->out, produced); }
        e = check_cmp(ct, c32, c64, &sha, p->in + p->csize + p->np);
    }
    p->err = e;
}

static void part_free(proven_allocator_t a, xz_ring_t *r, xz_part_t *p) {
    if (!p) return;
    fa_stream_destroy(p->dec);
    fa_release(a, p->in);
    fa_release(a, p->out);
    r->used -= p->cost;
    fa_release(a, p);
}

/* The LZMA2 dictionary the chain of `b` will allocate: its last filter's property, or, when the chain is bounded by
 * `unc` (not UINT64_MAX), the smallest dictionary that holds `unc` bytes, as fa_dec_lzma2 chooses it. */
static uint64_t part_dict(const xz_blk_t *b, uint64_t unc) {
    if (!b->nfilt || b->fid[b->nfilt - 1] != 0x21 || b->fplen[b->nfilt - 1] != 1) return 0;
    uint8_t pr = b->fprops[b->nfilt - 1][0];
    uint64_t dict = pr >= 40 ? 0xFFFFFFFFu : (uint64_t)(2 | (pr & 1)) << (pr / 2 + 11);
    if (unc != UINT64_MAX && unc < dict) {
        for (unsigned p = 0; p < 40; p++) {
            uint64_t d = (uint64_t)(2 | (p & 1)) << (p / 2 + 11);
            if (d >= unc) return d;
        }
    }
    return dict;
}

static bool part_fits(const fa_limits_t *lim, const xz_ring_t *r, uint64_t in_len, uint64_t usize, uint64_t dict,
                      uint64_t *cost) {
    return fa_par_fits(lim, r->used, in_len, usize, dict, cost);
}

/* A part for block `b` with its buffers. NULL when the part itself cannot be had (the block then decodes in line);
 * buffers that cannot be had are the part's NOMEM, given out in order. */
static xz_part_t *part_new(proven_allocator_t a, xz_ring_t *r, const xz_blk_t *b, uint64_t in_len, uint64_t usize,
                           uint64_t cost, void (*run)(fa_task_t *)) {
    xz_part_t *p = fa_zalloc(a, 1, sizeof *p);
    if (!p) return NULL;
    p->task.run = run;
    p->b = *b;
    p->in_len = (size_t)in_len;
    p->usize = usize;
    p->cost = cost;
    r->used += cost;
    p->in = fa_alloc(a, p->in_len ? p->in_len : 1);
    p->out = fa_alloc(a, (size_t)usize);
    if (!p->in || !p->out) p->err = FULTA_ARC_ERR_NOMEM;
    return p;
}

/* The part's filter chain over the first `data_len` bytes of its `in`, built here on the calling thread with limits
 * that call nothing back. `unc` and `hint` as for chain(). */
static fulta_arc_err_t part_chain(xz_part_t *p, proven_allocator_t a, const fa_limits_t *lim, size_t data_len,
                                  uint64_t unc, uint64_t hint) {
    p->src = fa_stream_new(a, sizeof *p->src, psrc_read, psrc_destroy);
    if (!p->src) return FULTA_ARC_ERR_NOMEM;
    p->src->p = p->in;
    p->src->n = data_len;
    fa_limits_t pl = *lim;
    pl.cancel = NULL;                                   /* a worker never calls back */
    pl.cancel_ctx = NULL;
    pl.threads = 0;
    pl.executor = (fulta_arc_executor_t){0};
    pl.damage = NULL;                               /* noted by the calling thread only */
    fulta_arc_err_t e = chain(&p->b, &p->src->base, unc, hint, &pl, &p->dec);
    if (e) p->dec = NULL;
    return e;
}

/* Start the pool for at most `parts` parts (0: not known). No pool (threads below 2, one part, or no thread to be
 * had) is not an error: the reader decodes in line. */
static fulta_arc_err_t ring_start(proven_allocator_t a, xz_ring_t *r, const fa_limits_t *lim, uint64_t parts) {
    unsigned w = fa_par_threads(lim->threads);
    if (parts && w > parts - 1) w = (unsigned)(parts - 1);
    if (!w) return FULTA_ARC_OK;
    fulta_arc_err_t e = fa_par_new(a, w, &lim->executor, &r->par);
    if (e || !r->par) return e;
    r->cap = fa_par_workers(r->par) + 1;
    r->slot = fa_zalloc(a, r->cap, sizeof *r->slot);
    if (!r->slot) { fa_par_free(r->par); r->par = NULL; return FULTA_ARC_ERR_NOMEM; }
    return FULTA_ARC_OK;
}

static void ring_push(xz_ring_t *r, xz_part_t *p) {
    r->slot[(r->head + r->count) % r->cap] = p;
    r->count++;
    fa_par_submit(r->par, &p->task);                    /* p is complete: it may run before this returns */
}

static xz_part_t *ring_head(xz_ring_t *r) {
    xz_part_t *p = r->slot[r->head];
    fa_par_wait(r->par, &p->task);
    return p;
}

static void ring_pop(proven_allocator_t a, xz_ring_t *r) {
    part_free(a, r, r->slot[r->head]);
    r->slot[r->head] = NULL;
    r->head = (r->head + 1) % r->cap;
    r->count--;
}

/* Teardown, one order for every case: stop the parts, settle each (it runs and returns at the abort flag, or is
 * waited for), then free the pool, then the parts. */
static void ring_destroy(proven_allocator_t a, xz_ring_t *r) {
    if (!r->par) return;
    fa_par_abort(r->par);
    for (unsigned i = 0; i < r->count; i++) fa_par_wait(r->par, &r->slot[(r->head + i) % r->cap]->task);
    fa_par_free(r->par);
    r->par = NULL;
    for (unsigned i = 0; i < r->count; i++) part_free(a, r, r->slot[(r->head + i) % r->cap]);
    r->count = 0;
    fa_release(a, r->slot);
    r->slot = NULL;
}

/* Make the block whose header z holds into a part, if it qualifies and fits. Returns false to decode it in line.
 * An error reading its bytes, or making its chain, is the part's own and comes out in order. */
static bool part_make(xz_fwd_t *z) {
    if (z->csize_hdr == UINT64_MAX || z->usize_hdr == UINT64_MAX || !z->usize_hdr) return false;
    uint64_t cs = CHECK_SIZE[z->b.check_type], np = (4 - ((z->hs + z->csize_hdr) & 3)) & 3, cost;
    if (z->csize_hdr > UINT64_MAX - 8 - cs) return false;
    if (!part_fits(z->lim, &z->ring, z->csize_hdr + np + cs, z->usize_hdr, part_dict(&z->b, UINT64_MAX), &cost))
        return false;                                   /* the chain below is unbounded: the whole dictionary */
    proven_allocator_t a = z->base.alloc;
    xz_part_t *p = part_new(a, &z->ring, &z->b, z->csize_hdr + np + cs, z->usize_hdr, cost, part_run);
    if (!p) return false;
    p->hs = z->hs; p->np = (size_t)np; p->cs = (size_t)cs;
    p->csize = z->csize_hdr;
    size_t got = 0;
    while (!p->err && got < p->in_len) {                /* the block's bytes, on this thread */
        size_t g = 0;
        fulta_arc_err_t e = z->pb->read(z->pb, p->in + got, p->in_len - got, &g);
        if (e) { p->err = e; break; }
        if (!g) { p->short_in = true; break; }
        got += g;
    }
    if (!p->err) {
        if (p->short_in) p->in_len = got;
        p->err = part_chain(p, a, z->lim, p->short_in && got < p->csize ? got : (size_t)p->csize, UINT64_MAX,
                            UINT64_MAX);
    }
    rec_add(&z->blocks, z->hs + p->csize + cs, p->usize);
    ring_push(&z->ring, p);
    return true;
}

/* Read ahead: turn the blocks that follow into parts while the ring has room. Stops at the index, at a block that
 * must decode in line (its header is kept in z), and at an error (kept for after the parts before it). */
static void par_fill(xz_fwd_t *z) {
    while (z->ring.count < z->ring.cap && z->pending == P_NONE && !z->ra_err) {
        uint8_t first;
        fulta_arc_err_t e = fa_stream_read_exact(z->pb, fa_bytes_mut(&first, 1));
        if (e) { z->ra_err = e; return; }
        if (!first) { z->pending = P_INDEX; return; }
        if ((e = fwd_block_header(z, first))) { z->ra_err = e; return; }
        if (!part_make(z)) { z->pending = P_INLINE; return; }
    }
}

/* ---- the indexed reader's parts: every block's place and sizes come from the index ---------------------------------
 * The worker does what xz_read and finish_block do on one thread, and no more: the index's uncompressed size (fewer
 * bytes is TRUNCATED), the block checks of idx_ended and idx_shape, then the check. `in` holds the data, the
 * padding and the check, as they lie in the file. */
static void part_run_idx(fa_task_t *t) {
    xz_part_t *p = (xz_part_t *)t;
    if (p->err) return;
    size_t produced = 0;
    fulta_arc_err_t e = FULTA_ARC_OK;
    while (produced < p->usize) {
        if (fa_par_aborted(t->par)) { p->err = FULTA_ARC_ERR_CANCELLED; return; }
        size_t want = (size_t)p->usize - produced, g = 0;
        if (want > (1u << 20)) want = 1u << 20;
        e = p->dec->read(p->dec, p->out + produced, want, &g);
        if (e) {
            if (g <= want) produced += g;
            break;
        }
        if (!g) { e = FULTA_ARC_ERR_TRUNCATED; break; }
        produced += g;
    }
    p->out_len = produced;
    if (!e) {
        fulta_arc_err_t d = idx_ended(p->dec);
        if (d && d != FULTA_ARC_ERR_CORRUPT) { p->err = d; return; }
        if (!d) {                                       /* every byte of the data used, none left over */
            bool used_all = !fa_stream_has_unused(p->dec) && p->src->pos == p->csize;
            d = idx_shape(&p->b, used_all, p->in + p->csize, p->np);
        }
        if (p->lenient) p->defect = d;
        else e = d;
    }
    if (!e) {
        uint32_t c32 = 0;
        uint64_t c64 = 0;
        fa_sha256_t sha;
        uint8_t ct = p->b.check_type;
        if (ct == 1) c32 = fa_crc32(0, fa_bytes(p->out, produced));
        else if (ct == 4) c64 = crc64(0, p->out, produced);
        else if (ct == 10) { fa_sha256_init(&sha); fa_sha256_update(&sha, p->out, produced); }
        e = check_cmp(ct, c32, c64, &sha, p->in + p->csize + p->np);
    }
    p->err = e;
}

/* blk[next] into a part, if it fits; false to decode it in line when its turn comes */
static bool idx_part_make(xz_stream_t *z) {
    const xz_blk_t *b = &z->blk[z->next];
    uint64_t cs = CHECK_SIZE[b->check_type], np = idx_pad(b), cost;
    if (!b->unc || b->data_len > UINT64_MAX - cs - np) return false;
    uint64_t in_len = b->data_len + np + cs;            /* data, padding, check: contiguous in the file */
    if (!part_fits(z->lim, &z->ring, in_len, b->unc, part_dict(b, b->unc), &cost)) return false;
    proven_allocator_t a = z->base.alloc;
    xz_part_t *p = part_new(a, &z->ring, b, in_len, b->unc, cost, part_run_idx);
    if (!p) return false;
    p->csize = b->data_len;
    p->np = (size_t)np;
    p->cs = (size_t)cs;
    p->lenient = z->lim->lenient;
    if (!p->err) p->err = fa_range_read_exact(&z->range, b->data_off, fa_bytes_mut(p->in, (size_t)in_len));
    if (!p->err) p->err = part_chain(p, a, z->lim, (size_t)b->data_len, UINT64_MAX, b->unc);
    ring_push(&z->ring, p);
    z->next++;
    return true;
}

static void idx_fill(xz_stream_t *z) {
    while (z->ring.count < z->ring.cap && z->next < z->nblk && idx_part_make(z)) {}
}

/* The indexed reader with a ring: blk[cur .. next) are parts. Gives the head part's bytes, then its error. Returns
 * 1 when it handled the call's next step, 0 when block `cur` is to decode in line. */
static int idx_par_step(xz_stream_t *z, uint8_t *buf, size_t n, size_t *got, fulta_arc_err_t *err) {
    *err = FULTA_ARC_OK;
    if (!z->ring.count) {
        if (z->next < z->cur) z->next = z->cur;
        if (z->next == z->cur) idx_fill(z);
        if (!z->ring.count) return 0;
    }
    xz_part_t *p = ring_head(&z->ring);
    if (p->given < p->out_len) {
        size_t k = p->out_len - p->given;
        if (k > n - *got) k = n - *got;
        memcpy(buf + *got, p->out + p->given, k);
        p->given += k;
        *got += k;
        return 1;
    }
    fulta_arc_err_t e = p->err;
    if (p->defect && !z->defect) z->defect = p->defect;
    xz_note(z, p->defect ? p->defect : e);              /* before cur moves: the damage is in this block */
    ring_pop(z->base.alloc, &z->ring);
    xz_passed(z, &z->blk[z->cur]);
    z->cur++;
    if (e) { *err = e; return 1; }
    idx_fill(z);
    return 1;
}

static fulta_arc_err_t par_start(xz_fwd_t *z) {
    z->par_tried = true;
    return ring_start(z->base.alloc, &z->ring, z->lim, 0);
}

static fulta_arc_err_t xz_fwd_read(fa_stream_t *st, void *buf, size_t n, size_t *got) {
    xz_fwd_t *z = (xz_fwd_t *)st;
    *got = 0;
    fulta_arc_err_t e;
    if (z->err) return z->err;
    while (!z->done && n) {
        if (z->ring.count) {                            /* the oldest part: its bytes, then its error */
            xz_part_t *p = ring_head(&z->ring);
            if (p->given < p->out_len) {
                size_t k = p->out_len - p->given;
                if (k > n) k = n;
                memcpy(buf, p->out + p->given, k);
                p->given += k;
                *got = k;
                return FULTA_ARC_OK;
            }
            e = p->err;
            ring_pop(z->base.alloc, &z->ring);
            if (e) { z->err = e; return e; }
            par_fill(z);
            continue;
        }
        if (z->ra_err) { z->err = z->ra_err; return z->err; }
        if (z->pending == P_INDEX) {
            z->pending = P_NONE;
            if ((e = fwd_index(z))) return e;
            continue;
        }
        if (z->pending == P_INLINE) {
            z->pending = P_NONE;
            if ((e = fwd_inline_block(z))) return e;
            continue;
        }
        if (!z->in_stream) {
            bool end;
            if ((e = fwd_stream_header(z, &end))) return e;
            if (end) { z->done = true; break; }
            continue;
        }
        if (!z->s) {
            if (!z->par_tried && (e = par_start(z))) return e;
            if (z->ring.par) {
                par_fill(z);
                continue;
            }
            uint8_t first;
            if ((e = fa_stream_read_exact(z->pb, fa_bytes_mut(&first, 1)))) return e;
            if (!first) { if ((e = fwd_index(z))) return e; continue; }
            if ((e = fwd_block_header(z, first)) || (e = fwd_inline_block(z))) return e;
            continue;
        }
        size_t g = 0;
        if ((e = z->s->read(z->s, buf, n, &g))) {      /* what decoded before the error goes out, as a part's does */
            if (!g || g > n || e == FULTA_ARC_ERR_CANCELLED) return e;
            z->err = e;
            *got = g;
            return FULTA_ARC_OK;
        }
        if (!g) { if ((e = fwd_close_block(z))) return e; continue; }
        uint8_t ct = z->b.check_type;
        if (ct == 1) z->crc32 = fa_crc32(z->crc32, fa_bytes(buf, g));
        else if (ct == 4) z->crc64 = crc64(z->crc64, buf, g);
        else if (ct == 10) fa_sha256_update(&z->sha, buf, g);
        z->produced += g;
        *got = g;
        break;
    }
    return FULTA_ARC_OK;
}

static void xz_fwd_destroy(fa_stream_t *st) {
    xz_fwd_t *z = (xz_fwd_t *)st;
    ring_destroy(st->alloc, &z->ring);                  /* no worker looks at a part after this */
    fa_stream_destroy(z->s);
    fa_stream_destroy(z->pb);
    fa_stream_release(st);
}

fulta_arc_err_t fa_dec_xz_forward(fa_stream_t *in, const fa_limits_t *lim, fa_stream_t **out) {
    proven_allocator_t a = in->alloc;
    fa_stream_t *pb = NULL;
    fulta_arc_err_t e = fa_stream_pushback(in, &pb);
    if (e) return e;
    xz_fwd_t *z = fa_stream_new(a, sizeof *z, xz_fwd_read, xz_fwd_destroy);
    if (!z) { fa_stream_destroy(pb); return FULTA_ARC_ERR_NOMEM; }
    z->pb = pb;
    if (lim) z->limits = *lim;
    z->limits.alloc = a;
    z->lim = &z->limits;
    bool end;
    if ((e = fwd_stream_header(z, &end))) { xz_fwd_destroy(&z->base); return e; }   /* fail early on a non-xz */
    *out = &z->base;
    return FULTA_ARC_OK;
}
