/* SPDX-License-Identifier: MIT */
/* bzip2.c - FultaArc: bzip2 stream reader (.bz2, the outer wrapper of tar.bz2). MIT.
 * Written from bzip2.md (the bzip2 file format) and codec-bzip2.md; the payload is decoded by
 * the vendored bzip2 (bzip2 licence), which also verifies bzip2's own per-block and combined CRCs. A .bz2 file is
 * one bzip2 stream from offset 0, so this reader lists one entry (named from the archive name, since bzip2 stores
 * no filename) and streams the decompressed bytes to the sink. bzip2 stores no uncompressed size and no plaintext
 * filename or mtime. No writer; no encryption. See D-020.
 *
 * Several streams (pbzip2's output, `cat a.bz2 b.bz2`) decode in parallel when options.threads asks (RFC-0005 phase
 * 2, D-064). Stream starts are found by scanning for a stream header followed by a block or end magic, byte-aligned
 * as every stream starts. Such a pattern can also occur inside compressed data, so a part only counts when its
 * stream ends with its CRCs right where the next candidate begins. The first part that does not, for any reason, ends
 * the parallel route: from that part's start the file is read as one stream by the one-thread decoder, the bytes
 * that part already gave skipped. The parts before it gave exactly what that decoder gives, so every thread count
 * gives the same bytes and errors. */
#include "../core/internal.h"

#define BP_OUT (UINT64_C(1) << 20)             /* a part's output buffer: one pbzip2 stream (900 kB) fits it */
#define BP_IN_MAX (UINT64_C(1) << 20)          /* longer: split at its blocks instead (pbzip2 -9: at most ~905 kB) */
#define BP_SCAN 65536                          /* read and scan this much at a time */
static bool bzip2_probe(const uint8_t *head, size_t n, uint64_t *offset) {
    if (n < 4 || head[0] != 'B' || head[1] != 'Z' || head[2] != 'h') return false;  /* "BZh" */
    if (head[3] < '1' || head[3] > '9') return false;                                /* block size 1..9 (100k..900k) */
    *offset = 0;
    return true;
}

/* Derive a member name from the archive name: basename, with a bzip2 suffix stripped. Caller frees. */
char *fa_bzip2_derive_name(proven_allocator_t alloc, const char *archive_name) {
    const char *base = archive_name ? archive_name : "";
    for (const char *p = base; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
    size_t len = strlen(base);
    const char *tar = NULL;
    /* case-insensitive suffix tests */
    #define EQ(i, c) ((base[len-(i)] | 32) == (c))
    if (len >= 4 && base[len-4] == '.' && EQ(3,'b') && EQ(2,'z') && base[len-1] == '2') len -= 4;          /* .bz2 */
    else if (len >= 5 && base[len-5] == '.' && EQ(4,'t') && EQ(3,'b') && EQ(2,'z') && base[len-1]=='2') { len -= 5; tar = ".tar"; }  /* .tbz2 */
    else if (len >= 4 && base[len-4] == '.' && EQ(3,'t') && EQ(2,'b') && EQ(1,'z')) { len -= 4; tar = ".tar"; } /* .tbz */
    else if (len >= 4 && base[len-4] == '.' && EQ(3,'t') && EQ(2,'z') && base[len-1]=='2') { len -= 4; tar = ".tar"; } /* .tz2 */
    #undef EQ
    if (len == 0) { base = "data"; len = 4; tar = NULL; }
    size_t extra = tar ? 4 : 0;
    char *out = fa_alloc(alloc, len + extra + 1);
    if (!out) return NULL;
    memcpy(out, base, len);
    if (tar) memcpy(out + len, tar, 4);
    out[len + extra] = 0;
    return out;
}

static fulta_arc_err_t bzip2_open(fulta_arc_t *arc, uint64_t offset) {
    (void)offset;
    const fulta_arc_source_t *src = arc->volumes[0];
    uint8_t h[4];
    if (src->size < 4 || fa_source_read_exact(src, 0, fa_bytes_mut(h, 4))) return FULTA_ARC_ERR_NOT_ARCHIVE;
    if (h[0] != 'B' || h[1] != 'Z' || h[2] != 'h' || h[3] < '1' || h[3] > '9') return FULTA_ARC_ERR_NOT_ARCHIVE;

    char *name = fa_bzip2_derive_name(arc->alloc, arc->name);
    const char *use = name;                 /* NULL: out of memory, the open fails (no stand-in name) */
    fa_entry_t *e = !use ? NULL : fa_add_entry(arc, fa_bytes((const uint8_t *)use, strlen(use)), use, "BZip2");
    fa_release(arc->alloc, name);
    if (!e) return FULTA_ARC_ERR_NOMEM;
    e->pub.size = 0;                        /* bzip2 stores no uncompressed size (0 = not known) */
    e->pub.packed_size = src->size;
    return FULTA_ARC_OK;
}

/* ---- the parallel route ------------------------------------------------------------------------------------ */

typedef struct bp_part {
    fa_task_t task;                     /* first: the pool hands the task back */
    uint64_t start;                     /* the stream's offset in the file */
    uint8_t *in;                        /* its bytes, to the next candidate */
    size_t in_len, in_pos;
    fa_bz_part_t *bz;
    uint8_t *out;
    size_t out_len, given;
    uint64_t delivered;                 /* bytes of this stream given to the reader's caller */
    int state;                          /* FA_BZ_MORE, _END or _FAIL after a run */
    uint64_t cost;
    bool blk, last;                     /* a block of a long stream (D-067); the stream's last block */
    uint32_t bcrc, ccrc;                /* its block CRC; the last block: the stream's stored combined CRC */
} bp_part_t;

typedef struct bp_mem {
    fa_stream_t base;
    fa_piece_t piece;
    fa_range_t range;
    const fa_limits_t *lim;
    fa_par_t *par;
    bp_part_t **slot;
    unsigned cap, head, count;
    uint64_t used;
    uint64_t next;                      /* where the next part starts: a candidate, or the end */
    bool stop;                          /* no more parts: the next one could not be made */
    fa_stream_t *fb;                    /* the one-stream route, once taken */
    uint64_t skip;                      /* bytes it gives first that were given already */
    uint64_t vbase;                     /* the bytes of the parts that ended well */
    fulta_arc_err_t err;
    uint8_t *carry;                     /* bytes read past the last part's end: the next part's first bytes */
    size_t carry_len, carry_cap;
    /* a stream too long to be one part, split at its blocks (D-067; plan E.1) */
    uint64_t longat;                    /* the offset of such a stream, UINT64_MAX: none */
    bool blk;                           /* splitting it now */
    bool bstop;                         /* its last part is made, or no more can be */
    uint64_t bs, send;                  /* its start byte; its end byte, once the end magic is found */
    uint8_t level;                      /* its "BZh" level */
    uint64_t bbit;                      /* the next block's start, in bits from the file's start */
    uint8_t *wb;                        /* file bytes [wbase, wbase + wlen), for the scan and the parts */
    uint64_t wbase;
    size_t wlen, wcap;
    uint32_t ccrc;                      /* the combined CRC of the blocks that held */
    uint64_t sdelivered;                /* bytes of this stream given */
} bp_mem_t;

static bool bp_magic(const uint8_t *p) {   /* "BZh1".."BZh9", then a block or an end-of-stream magic */
    if (p[0] != 'B' || p[1] != 'Z' || p[2] != 'h' || p[3] < '1' || p[3] > '9') return false;
    static const uint8_t blk[6] = {0x31, 0x41, 0x59, 0x26, 0x53, 0x59}, eos[6] = {0x17, 0x72, 0x45, 0x38, 0x50, 0x90};
    return !memcmp(p + 4, blk, 6) || !memcmp(p + 4, eos, 6);
}

static void bp_run(fa_task_t *t) {
    bp_part_t *p = (bp_part_t *)t;
    if (t->par && fa_par_aborted(t->par)) { p->state = FA_BZ_FAIL; p->out_len = 0; return; }
    p->state = fa_bz_part_run(p->bz, p->in, p->in_len, &p->in_pos, p->out, (size_t)BP_OUT, &p->out_len);
}

static void bp_part_free(bp_mem_t *z, bp_part_t *p) {
    proven_allocator_t a = z->base.alloc;
    fa_bz_part_free(a, p->bz);
    fa_release(a, p->in);
    fa_release(a, p->out);
    z->used -= p->cost;
    fa_release(a, p);
}

/* The stream at z->next, read up to the next candidate (or the end): false, and no more parts, when it is longer
 * than BP_IN_MAX, does not fit, or anything fails. Only the calling thread runs this. */
static bool bp_part_make(bp_mem_t *z) {
    if (z->stop || z->next >= z->range.size) return false;
    proven_allocator_t a = z->base.alloc;
    uint64_t start = z->next, size = z->range.size;
    uint8_t *in = z->carry;                            /* what the last part read past its end: not read again */
    size_t len = z->carry_len, cap = z->carry_cap, searched = 10;   /* a candidate is past this stream's own header */
    z->carry = NULL;
    z->carry_len = z->carry_cap = 0;
    bool found = false;
    for (;;) {
        while (searched + 10 <= len) {
            const uint8_t *b = memchr(in + searched, 'B', len - 9 - searched);
            if (!b) { searched = len - 9; break; }
            searched = (size_t)(b - in);
            if (bp_magic(b)) { found = true; break; }
            searched++;
        }
        if (found || len >= BP_IN_MAX || start + len >= size) break;
        size_t want = BP_SCAN;
        if (want > size - start - len) want = (size_t)(size - start - len);
        if (len + want > cap) {
            size_t nc = cap ? cap * 2 : 2 * BP_SCAN;
            while (nc < len + want) nc *= 2;
            uint8_t *q = fa_resize(a, in, cap, nc);
            if (!q) { fa_release(a, in); z->stop = true; return false; }
            in = q;
            cap = nc;
        }
        if (fa_range_read_exact(&z->range, start + len, fa_bytes_mut(in + len, want))) {
            fa_release(a, in);
            z->stop = true;
            return false;
        }
        len += want;
    }
    size_t in_len = found ? searched : len;
    if ((!found && start + len < size) || in_len < 10 || !bp_magic(in)) {   /* too long, or not a stream here */
        if (!found && start + len < size && in_len >= 10 && bp_magic(in)) {   /* split its blocks; what was read */
            z->longat = start;                                               /* is their scan's first bytes */
            z->carry = in;
            z->carry_len = len;
            z->carry_cap = cap;
        } else {
            fa_release(a, in);
        }
        z->stop = true;
        return false;
    }
    uint64_t cost;
    if (!fa_par_fits(z->lim, z->used, in_len, BP_OUT, fa_bz_part_window(in[3]), &cost)) {
        z->carry = in;                                  /* not now: made when the parts ahead are done */
        z->carry_len = len;
        z->carry_cap = cap;
        return false;
    }
    if (len > in_len) {                                 /* the next stream's first bytes: kept for its part */
        z->carry = fa_alloc(a, len - in_len);
        if (!z->carry) { fa_release(a, in); z->stop = true; return false; }
        memcpy(z->carry, in + in_len, len - in_len);
        z->carry_len = z->carry_cap = len - in_len;
    }
    if (cap > in_len) {                                 /* the buffer as charged: no bigger than its cost says */
        uint8_t *q = fa_resize(a, in, cap, in_len);
        if (q) in = q;
        else { fa_release(a, in); fa_release(a, z->carry); z->carry = NULL; z->carry_len = z->carry_cap = 0;
               z->stop = true; return false; }
    }
    bp_part_t *p = fa_zalloc(a, 1, sizeof *p);
    if (!p) { fa_release(a, in); z->stop = true; return false; }
    p->task.run = bp_run;
    p->start = start;
    p->in = in;
    p->in_len = in_len;
    p->in_pos = 4;
    p->cost = cost;
    p->out = fa_alloc(a, (size_t)BP_OUT);
    if (!p->out || fa_bz_part_new(a, z->lim, in, &p->bz)) {
        fa_release(a, p->out);
        fa_release(a, in);
        fa_release(a, p);
        z->stop = true;
        return false;
    }
    z->used += cost;
    z->slot[(z->head + z->count) % z->cap] = p;
    z->count++;
    z->next = start + in_len;
    fa_par_submit(z->par, &p->task);
    return true;
}

/* ---- a long stream split at its blocks (D-067; the argument is the plan's E.1) ---- */

#define BB_BLOCK_MAX (UINT64_C(4) << 20)        /* bytes a block may take; past it, one thread from the stream's start */
#define BB_READ 65536

static const uint64_t BB_BLOCK = UINT64_C(0x314159265359), BB_EOS = UINT64_C(0x177245385090);

/* the window holds file bytes up to `end` (exclusive), or all there are; false on a read failure */
static bool bb_have(bp_mem_t *z, uint64_t end) {
    if (end > z->range.size) end = z->range.size;
    while (z->wbase + z->wlen < end) {
        uint64_t from = z->wbase + z->wlen;
        size_t want = BB_READ;
        if (want > z->range.size - from) want = (size_t)(z->range.size - from);
        if (z->wlen + want > z->wcap) {
            size_t nc = z->wcap ? z->wcap * 2 : 4 * BB_READ;
            while (nc < z->wlen + want) nc *= 2;
            uint8_t *q = fa_resize(z->base.alloc, z->wb, z->wcap, nc);
            if (!q) return false;
            z->wb = q;
            z->wcap = nc;
        }
        if (fa_range_read_exact(&z->range, from, fa_bytes_mut(z->wb + z->wlen, want))) return false;
        z->wlen += want;
    }
    return true;
}

/* `n` (at most 57) bits at file bit `bit`, MSB first; the window must hold them (and up to 8 bytes past is fine) */
static uint64_t bb_bits(const bp_mem_t *z, uint64_t bit, unsigned n) {
    uint64_t b = bit / 8 - z->wbase, w = 0;
    for (unsigned i = 0; i < 8; i++) w = w << 8 | (b + i < z->wlen ? z->wb[b + i] : 0);
    return (w << (bit % 8)) >> (64 - n);
}

/* the next block or end magic at a bit from `from` on, before `limit`; false when there is none (or a read fails) */
static bool bb_find(bp_mem_t *z, uint64_t from, uint64_t limit, uint64_t *at, bool *eos) {
    for (uint64_t bit = from; bit + 48 <= limit;) {
        uint64_t byte = bit / 8;
        if (!bb_have(z, byte + 16)) return false;
        if (byte + 6 > z->wbase + z->wlen) return false;           /* the end of the file */
        size_t b = (size_t)(byte - z->wbase);
        uint64_t w = 0;
        for (unsigned i = 0; i < 8; i++) w = w << 8 | (b + i < z->wlen ? z->wb[b + i] : 0);
        for (unsigned s = (unsigned)(bit % 8); s < 8; s++) {
            uint64_t v = (w << s) >> 16;
            if ((v == BB_BLOCK || v == BB_EOS) && byte * 8 + s + 48 <= limit) {
                *at = byte * 8 + s;
                *eos = v == BB_EOS;
                return true;
            }
        }
        bit = (byte + 1) * 8;
    }
    return false;
}

/* the synthetic one-block stream: "BZh" level, the block's bits, the end magic, the block CRC as combined CRC */
static uint8_t *bb_synth(bp_mem_t *z, uint64_t start, uint64_t nbits, uint32_t bcrc, size_t *len) {
    size_t n = 4 + (size_t)((nbits + 80 + 7) / 8);
    uint8_t *o = fa_zalloc(z->base.alloc, 1, n);
    if (!o) return NULL;
    o[0] = 'B'; o[1] = 'Z'; o[2] = 'h'; o[3] = z->level;
    uint64_t done = 0;
    for (; done + 56 <= nbits; done += 56) {                     /* 56 bits at a time, written MSB first */
        uint64_t v = bb_bits(z, start + done, 56);
        for (unsigned i = 0; i < 7; i++) o[4 + done / 8 + i] = (uint8_t)(v >> (48 - 8 * i));
    }
    uint64_t pos = 32 + done;                                   /* the rest bit by bit-group, then the end */
    uint64_t left = nbits - done;
    uint64_t tail[3][2] = {{bb_bits(z, start + done, (unsigned)(left ? left : 1)), left}, {BB_EOS, 48}, {bcrc, 32}};
    for (int k = 0; k < 3; k++)
        for (uint64_t i = 0; i < tail[k][1]; i++, pos++)
            if ((tail[k][0] >> (tail[k][1] - 1 - i)) & 1) o[pos / 8] |= (uint8_t)(0x80 >> (pos % 8));
    *len = n;
    return o;
}

/* the next block of the long stream into a part; false when it cannot be made now (or ever: bstop) */
static bool bb_part_make(bp_mem_t *z) {
    if (z->bstop) return false;
    uint64_t start = z->bbit, at = 0;
    bool eos = false;
    if (!bb_find(z, start + 48, start + BB_BLOCK_MAX * 8, &at, &eos)) { z->bstop = true; return false; }
    if (!bb_have(z, (at + 80) / 8 + 8)) { z->bstop = true; return false; }
    if (eos && (at + 80 + 7) / 8 > z->range.size) { z->bstop = true; return false; }   /* the CRC cut off: one thread */
    uint32_t bcrc = (uint32_t)bb_bits(z, start + 48, 32);
    size_t in_len;
    uint64_t cost;
    if (!fa_par_fits(z->lim, z->used, (at - start) / 8 + 16, BP_OUT, fa_bz_part_window(z->level), &cost)) return false;
    uint8_t *in = bb_synth(z, start, at - start, bcrc, &in_len);
    proven_allocator_t a = z->base.alloc;
    bp_part_t *p = in ? fa_zalloc(a, 1, sizeof *p) : NULL;
    if (!p) { fa_release(a, in); z->bstop = true; return false; }
    p->task.run = bp_run;
    p->start = z->bs;
    p->in = in;
    p->in_len = in_len;
    p->in_pos = 4;
    p->cost = cost;
    p->blk = true;
    p->bcrc = bcrc;
    if (eos) {
        p->last = true;
        p->ccrc = (uint32_t)bb_bits(z, at + 48, 32);
        z->send = (at + 80 + 7) / 8;
        z->bstop = true;
    }
    p->out = fa_alloc(a, (size_t)BP_OUT);
    if (!p->out || fa_bz_part_new(a, z->lim, in, &p->bz)) {
        fa_release(a, p->out);
        fa_release(a, in);
        fa_release(a, p);
        z->bstop = true;
        return false;
    }
    z->bbit = at;
    uint64_t keep = at / 8 > z->wbase ? at / 8 - z->wbase : 0;   /* drop what no later part needs */
    if (keep && keep <= z->wlen) {
        memmove(z->wb, z->wb + keep, z->wlen - (size_t)keep);
        z->wlen -= (size_t)keep;
        z->wbase += keep;
    }
    z->used += cost;
    z->slot[(z->head + z->count) % z->cap] = p;
    z->count++;
    fa_par_submit(z->par, &p->task);
    return true;
}

static void bp_fill(bp_mem_t *z) {
    if (z->blk) { while (z->count < z->cap && bb_part_make(z)) {} return; }
    while (z->count < z->cap && bp_part_make(z)) {}
}

static void bp_ring_destroy(bp_mem_t *z) {
    if (!z->slot) { fa_par_free(z->par); z->par = NULL; return; }   /* the pool, if the slots were not made */
    if (z->par) fa_par_abort(z->par);
    for (unsigned i = 0; i < z->count; i++) fa_par_wait(z->par, &z->slot[(z->head + i) % z->cap]->task);
    fa_par_free(z->par);
    z->par = NULL;
    for (unsigned i = 0; i < z->count; i++) bp_part_free(z, z->slot[(z->head + i) % z->cap]);
    z->count = 0;
    fa_release(z->base.alloc, z->slot);
    z->slot = NULL;
}

/* From `from` on, the one-stream decoder, its first `skip` bytes dropped. */
static fulta_arc_err_t bp_fallback(bp_mem_t *z, uint64_t from, uint64_t skip) {
    bp_ring_destroy(z);
    fa_stream_t *s = NULL;
    fulta_arc_err_t e = fa_stream_range(z->base.alloc, &z->range, from, z->range.size - from, &s);
    if (e) return e;
    if ((e = fa_dec_bzip2(s, UINT64_MAX, z->lim, &z->fb))) { z->fb = NULL; return e; }   /* takes s */
    fa_dec_bzip2_base(z->fb, z->vbase);
    z->skip = skip;
    return FULTA_ARC_OK;
}

static fulta_arc_err_t bp_read_core(bp_mem_t *z, uint8_t *buf, size_t n, size_t *got) {
    for (;;) {
        if (z->fb) {
            for (;;) {
                fulta_arc_err_t e = z->fb->read(z->fb, buf, n, got);
                if (e || !*got || !z->skip) return e;
                if (*got > z->skip) {                   /* past what the part gave: move the rest down */
                    memmove(buf, buf + z->skip, *got - (size_t)z->skip);
                    *got -= (size_t)z->skip;
                    z->skip = 0;
                    return FULTA_ARC_OK;
                }
                z->skip -= *got;
                *got = 0;
            }
        }
        if (!z->count) bp_fill(z);
        if (!z->count) {                                /* nothing more as parts */
            if (z->blk) {                               /* a block could not be made: one thread from the stream */
                fulta_arc_err_t e = bp_fallback(z, z->bs, z->sdelivered);
                if (e) return e;
                continue;
            }
            if (z->longat == z->next && z->next < z->range.size) {   /* a long stream: split it at its blocks */
                uint8_t h[4];
                if (fa_range_read_exact(&z->range, z->next, fa_bytes_mut(h, 4))) { z->longat = UINT64_MAX; continue; }
                z->blk = true;
                z->bstop = false;
                z->bs = z->next;
                z->level = h[3];
                z->bbit = (z->next + 4) * 8;
                z->ccrc = 0;
                z->sdelivered = 0;
                z->longat = UINT64_MAX;
                z->wbase = z->next;
                z->wlen = 0;
                if (z->carry) {                         /* the bytes the stream's scan read: not read again */
                    fa_release(z->base.alloc, z->wb);
                    z->wb = z->carry;
                    z->wlen = z->carry_len;
                    z->wcap = z->carry_cap;
                    z->carry = NULL;
                    z->carry_len = z->carry_cap = 0;
                }
                continue;
            }
            if (z->next >= z->range.size && !z->stop) return FULTA_ARC_OK;   /* every stream ended well */
            uint8_t c;                                  /* after a stream, what is not 'B' ends the file (one thread) */
            if (!fa_range_read_exact(&z->range, z->next, fa_bytes_mut(&c, 1)) && c != 'B') return FULTA_ARC_OK;
            fulta_arc_err_t e = bp_fallback(z, z->next, 0);
            if (e) return e;
            continue;
        }
        bp_part_t *p = z->slot[z->head];
        fa_par_wait(z->par, &p->task);
        if (p->state != FA_BZ_FAIL && p->given < p->out_len) {
            size_t k = p->out_len - p->given;
            if (k > n) k = n;
            memcpy(buf, p->out + p->given, k);
            p->given += k;
            p->delivered += k;
            if (p->blk) z->sdelivered += k;
            *got = k;
            return FULTA_ARC_OK;
        }
        if (p->state == FA_BZ_MORE) {                   /* drained: decode the next piece of this stream */
            p->given = p->out_len = 0;
            fa_par_submit(z->par, &p->task);
            continue;
        }
        if (p->state == FA_BZ_FAIL) {                   /* not a part after all: one stream from its start */
            fulta_arc_err_t e = bp_fallback(z, p->start, p->blk ? z->sdelivered : p->delivered);
            if (e) return e;
            continue;
        }
        if (p->blk) {                                   /* a block held: into the combined CRC */
            z->ccrc = (z->ccrc << 1 | z->ccrc >> 31) ^ p->bcrc;
            if (p->last) {                              /* the stream's end: its combined CRC, then on after it */
                if (z->ccrc != p->ccrc) {
                    fulta_arc_err_t e = bp_fallback(z, z->bs, z->sdelivered);
                    if (e) return e;
                    continue;
                }
                z->vbase += z->sdelivered;
                z->blk = false;
                z->next = z->send;
                z->stop = false;
            }
        } else {
            z->vbase += p->delivered;                   /* FA_BZ_END: the stream ended well, right at the next */
        }
        z->slot[z->head] = NULL;
        z->head = (z->head + 1) % z->cap;
        z->count--;
        bp_part_free(z, p);
        bp_fill(z);
    }
}

static fulta_arc_err_t bp_read(fa_stream_t *st, void *buf, size_t n, size_t *got) {
    bp_mem_t *z = (bp_mem_t *)st;
    *got = 0;
    if (z->err) return z->err;
    if (!n) return FULTA_ARC_OK;
    fulta_arc_err_t e = bp_read_core(z, buf, n, got);
    if (e && e != FULTA_ARC_ERR_CANCELLED) z->err = e;
    return e;
}

static void bp_destroy(fa_stream_t *st) {
    bp_mem_t *z = (bp_mem_t *)st;
    bp_ring_destroy(z);
    fa_release(st->alloc, z->carry);
    fa_release(st->alloc, z->wb);
    fa_stream_destroy(z->fb);
    fa_stream_release(st);
}

/* The parallel route, when the pool starts; *out NULL when it does not (one thread): the file streams as before. */
static fulta_arc_err_t bp_new(proven_allocator_t a, const fulta_arc_source_t *src, const fa_limits_t *lim,
                              fa_stream_t **out) {
    *out = NULL;
    unsigned w = fa_par_threads(lim->threads);
    if (!w || lim->peek) return FULTA_ARC_OK;
    bp_mem_t *z = fa_stream_new(a, sizeof *z, bp_read, bp_destroy);
    if (!z) return FULTA_ARC_ERR_NOMEM;
    z->piece = (fa_piece_t){ src, 0, src->size };
    z->range = (fa_range_t){ &z->piece, 1, src->size };
    z->lim = lim;
    z->longat = UINT64_MAX;
    fulta_arc_err_t e = fa_par_new(a, w, &lim->executor, &z->par);
    if (e || !z->par) { fa_stream_destroy(&z->base); return e; }
    z->cap = fa_par_workers(z->par) + 1;
    z->slot = fa_zalloc(a, z->cap, sizeof *z->slot);
    if (!z->slot) { fa_par_free(z->par); z->par = NULL; fa_stream_destroy(&z->base); return FULTA_ARC_ERR_NOMEM; }
    *out = &z->base;
    return FULTA_ARC_OK;
}

fulta_arc_err_t fa_bzip2_indexed(proven_allocator_t a, const fulta_arc_source_t *src, const fa_limits_t *lim,
                                 fa_stream_t **out) {
    fulta_arc_err_t e = bp_new(a, src, lim, out);
    if (e || *out) return e;
    fa_piece_t piece = { src, 0, src->size };
    fa_range_t range = { &piece, 1, src->size };
    fa_stream_t *s = NULL;
    if ((e = fa_stream_range(a, &range, 0, src->size, &s))) return e;
    return fa_dec_bzip2(s, UINT64_MAX, lim, out);       /* takes s */
}

static fulta_arc_err_t bzip2_extract(fulta_arc_t *arc, size_t index, const fulta_arc_sink_t *sink) {
    if (index != 0) return FULTA_ARC_ERR_INVALID_ARG;
    const fulta_arc_source_t *src = arc->volumes[0];
    fa_piece_t piece = { src, 0, src->size };
    fa_range_t range = { &piece, 1, src->size };
    fa_stream_t *s = NULL, *d = NULL;
    arc->limits.damage = &arc->damage;              /* the streams' output is the entry; each has its CRC */
    fulta_arc_err_t e = bp_new(arc->alloc, src, &arc->limits, &d);
    if (!e && !d) {
        if ((e = fa_stream_range(arc->alloc, &range, 0, src->size, &s))) { arc->limits.damage = NULL; return e; }
        e = fa_dec_bzip2(s, UINT64_MAX, &arc->limits, &d);   /* the decoder owns `s`: destroyed on failure too */
    }
    if (e) { arc->limits.damage = NULL; return e; }
    e = fa_pump(d, UINT64_MAX, false, 0, sink, arc, true);   /* bzip2 checks its own CRCs */
    fa_stream_destroy(d);
    arc->limits.damage = NULL;
    return e;
}

const fa_format_ops_t fa_bzip2_ops = {
    .format = FULTA_ARC_FORMAT_BZIP2,
    .probe = bzip2_probe,
    .open = bzip2_open,
    .extract = bzip2_extract,
    .close = NULL,
};
