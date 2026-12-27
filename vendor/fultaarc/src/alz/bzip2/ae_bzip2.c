/*
 * bzip2 decoding from the public format: whole streams (EGG method 2) and bare block bodies between ALZ's
 * "DLZ" marks (ALZ method 1, docs/spec/alz.md section 3). Bits are read most significant first.
 *
 * Input: `bz_bits` takes a byte from the reader only when the bits asked for are not there, so by itself it never
 * reads past the stream. The symbol loop also tops the bit buffer up from the reader's *current buffer* (never
 * across a buffer switch) to decode a code with one table look-up; bytes taken that way and not used are handed
 * back when the stream ends (`bz_unread`). That is always possible: a byte-wise fetch happens only when fewer bits
 * are left than are needed, so whole unused bytes in the bit buffer always come from the current buffer.
 */
#include "ae.h"

#include <string.h>

#define BZ_MAX_BLOCK 900000u
#define BZ_MAX_SELECTORS 32768u
#define BZ_MAX_ALPHA 258
#define BZ_MAX_CODE_LEN 20
#define BZ_FAST_BITS 10

typedef struct bz {
    ae_reader_t *in;
    ae_out_t *out;
    uint64_t bitbuf;
    unsigned bitcnt;
    ae_err_t err;
    uint32_t *tt;      /* block: low 8 bits the byte, high 24 bits the inverse-BWT link */
    uint64_t *t2, *t4; /* two and four steps of the walk per entry (see bz_block) */
    uint8_t *selector;
    uint32_t block_max;
    uint8_t obuf[65536];
    size_t olen;
    size_t crc_from;    /* obuf[crc_from .. olen) is not yet in `crc_run` */
    uint32_t crc_run;   /* bzip2's CRC of the current block's output so far (before the final inversion) */
    bool with_crc;
    uint16_t fast[6][1 << BZ_FAST_BITS]; /* (length << 9) | symbol for codes of at most BZ_FAST_BITS bits, else 0 */
    uint32_t block_crc; /* bzip2's own CRC (most significant bit first) of the current block's output */
    /* one coding table */
    int32_t limit[6][BZ_MAX_CODE_LEN + 2], base[6][BZ_MAX_CODE_LEN + 2];
    uint16_t perm[6][BZ_MAX_ALPHA];
    uint8_t minlen[6], maxlen[6];
} bz_t;

static uint32_t bz_crc_table[4][256]; /* [k][i]: the CRC of byte i followed by k zero bytes (four bytes a step) */
static bool bz_crc_ready;

static void bz_crc_init(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i << 24;
        for (int k = 0; k < 8; k++) c = c & 0x80000000u ? (c << 1) ^ 0x04C11DB7u : c << 1;
        bz_crc_table[0][i] = c;
    }
    for (uint32_t i = 0; i < 256; i++)
        for (int k = 1; k < 4; k++) {
            uint32_t c = bz_crc_table[k - 1][i];
            bz_crc_table[k][i] = (c << 8) ^ bz_crc_table[0][c >> 24];
        }
    bz_crc_ready = true;
}

static uint32_t bz_crc(uint32_t crc, const uint8_t *p, size_t n) {
    for (; n >= 4; p += 4, n -= 4) {
        crc ^= ae_be32(p);
        crc = bz_crc_table[3][crc >> 24] ^ bz_crc_table[2][(crc >> 16) & 0xFF] ^ bz_crc_table[1][(crc >> 8) & 0xFF] ^
              bz_crc_table[0][crc & 0xFF];
    }
    for (; n; p++, n--) crc = (crc << 8) ^ bz_crc_table[0][(crc >> 24) ^ *p];
    return crc;
}

static inline uint32_t bz_bits(bz_t *s, unsigned n) { /* n <= 24 */
    while (s->bitcnt < n) {
        int b = ae_rd_get(s->in);
        if (b < 0) {
            s->err = AE_ERR_TRUNCATED;
            return 0;
        }
        s->bitbuf = (s->bitbuf << 8) | (uint64_t)(unsigned)b;
        s->bitcnt += 8;
    }
    s->bitcnt -= n;
    return (uint32_t)(s->bitbuf >> s->bitcnt) & ((1u << n) - 1);
}

static inline uint32_t bz_bit(bz_t *s) { return bz_bits(s, 1); }

/* hand back whole bytes taken ahead of need (see the note at the top) */
static void bz_unread(bz_t *s) {
    while (s->bitcnt >= 8 && s->in->cur > s->in->start) {
        s->in->cur--;
        s->bitcnt -= 8;
    }
}

/* the block's own CRC covers what was put into obuf since `crc_from` */
static inline void bz_crc_catch_up(bz_t *s) {
    if (s->with_crc) s->crc_run = bz_crc(s->crc_run, s->obuf + s->crc_from, s->olen - s->crc_from);
    s->crc_from = s->olen;
}

static ae_err_t bz_flush(bz_t *s) {
    bz_crc_catch_up(s);
    ae_err_t e = ae_out_write(s->out, s->obuf, s->olen);
    s->olen = 0;
    s->crc_from = 0;
    return e;
}

/* Decode one block body, starting at its 24-bit origPtr. */
static ae_err_t bz_block(bz_t *s, bool with_crc) {
    uint32_t orig = bz_bits(s, 24);
    /* which byte values occur */
    uint8_t seq[256] = {0};
    unsigned nsym = 0;
    uint32_t used16 = bz_bits(s, 16);
    for (unsigned i = 0; i < 16; i++) {
        if (used16 >> (15 - i) & 1) {
            uint32_t m = bz_bits(s, 16);
            for (unsigned j = 0; j < 16; j++)
                if (m >> (15 - j) & 1) seq[nsym++] = (uint8_t)(i * 16 + j);
        }
    }
    if (s->err) return s->err;
    if (nsym == 0) return AE_ERR_CORRUPT;
    unsigned alpha = nsym + 2;
    unsigned ngroups = bz_bits(s, 3);
    uint32_t nsel = bz_bits(s, 15);
    if (s->err) return s->err;
    if (ngroups < 2 || ngroups > 6 || nsel < 1) return AE_ERR_CORRUPT;
    /* selectors: move-to-front coded, unary */
    uint8_t mtf[6] = {0, 1, 2, 3, 4, 5};
    for (uint32_t i = 0; i < nsel; i++) {
        unsigned j = 0;
        while (bz_bit(s)) {
            if (++j >= ngroups) return AE_ERR_CORRUPT;
        }
        if (s->err) return s->err;
        uint8_t v = mtf[j];
        for (; j > 0; j--) mtf[j] = mtf[j - 1];
        mtf[0] = v;
        s->selector[i] = v;
    }
    /* the coding tables: 5-bit start length, then per symbol "0" = done, "10" = +1, "11" = -1 */
    for (unsigned t = 0; t < ngroups; t++) {
        uint8_t len[BZ_MAX_ALPHA];
        int cur = (int)bz_bits(s, 5);
        for (unsigned i = 0; i < alpha; i++) {
            for (;;) {
                if (cur < 1 || cur > BZ_MAX_CODE_LEN) return s->err ? s->err : AE_ERR_CORRUPT;
                if (!bz_bit(s)) break;
                cur += bz_bit(s) ? -1 : 1;
            }
            len[i] = (uint8_t)cur;
        }
        if (s->err) return s->err;
        unsigned minl = 32, maxl = 0;
        for (unsigned i = 0; i < alpha; i++) {
            if (len[i] > maxl) maxl = len[i];
            if (len[i] < minl) minl = len[i];
        }
        s->minlen[t] = (uint8_t)minl;
        s->maxlen[t] = (uint8_t)maxl;
        /* canonical code: limit[l] = largest code of length l, base[l] maps a code to its place in perm */
        unsigned pp = 0;
        for (unsigned l = minl; l <= maxl; l++)
            for (unsigned i = 0; i < alpha; i++)
                if (len[i] == l) s->perm[t][pp++] = (uint16_t)i;
        int32_t count[BZ_MAX_CODE_LEN + 2] = {0};
        for (unsigned i = 0; i < alpha; i++) count[len[i]]++;
        int32_t code = 0, idx = 0;
        for (unsigned l = 0; l < BZ_MAX_CODE_LEN + 2; l++) {
            s->limit[t][l] = -1;
            s->base[t][l] = 0;
        }
        for (unsigned l = minl; l <= maxl; l++) {
            s->base[t][l] = idx - code;
            code += count[l];
            idx += count[l];
            s->limit[t][l] = code - 1;
            code <<= 1;
        }
        s->limit[t][maxl + 1] = INT32_MAX; /* sentinel: stops the search; the range check below rejects it */
        /* more codes than the lengths allow: no bzip2 writer makes that, and it would have no single reading */
        uint64_t kraft = 0;
        for (unsigned l = minl; l <= maxl; l++) kraft += (uint64_t)count[l] << (BZ_MAX_CODE_LEN - l);
        if (kraft > (UINT64_C(1) << BZ_MAX_CODE_LEN)) return AE_ERR_CORRUPT;
        /* look-up by the next BZ_FAST_BITS bits for the short codes */
        memset(s->fast[t], 0, sizeof s->fast[t]);
        for (unsigned l = minl, k = 0; l <= maxl && l <= BZ_FAST_BITS; l++) {
            for (int32_t c = 0; c < count[l]; c++, k++) {
                uint32_t codev = (uint32_t)((int32_t)k - s->base[t][l]); /* the code of perm[k] */
                uint32_t first = codev << (BZ_FAST_BITS - l);
                for (uint32_t j = 0; j < (1u << (BZ_FAST_BITS - l)); j++)
                    s->fast[t][first + j] = (uint16_t)(l << 9 | s->perm[t][k]);
            }
        }
    }
    /* the symbols: runs of the front symbol (RUNA/RUNB), move-to-front indexes, end of block */
    uint32_t n = 0;
    uint32_t counts[256] = {0};
    unsigned eob = alpha - 1;
    uint32_t run = 0, runbit = 1;
    uint32_t group = 0;
    unsigned left = 0;
    unsigned t = 0;
    for (;;) {
        if (left == 0) {
            if (group >= nsel) return AE_ERR_CORRUPT;
            t = s->selector[group++];
            left = 50;
        }
        left--;
        unsigned sym;
        /* top up from the reader's current buffer; with 20 bits in hand a code needs no further input */
        {
            ae_reader_t *in = s->in;
            if (s->bitcnt <= 32 && in->end - in->cur >= 4) {
                s->bitbuf = (s->bitbuf << 32) | ae_be32(in->cur);
                in->cur += 4;
                s->bitcnt += 32;
            } else {
                while (s->bitcnt < BZ_MAX_CODE_LEN && in->cur < in->end) {
                    s->bitbuf = (s->bitbuf << 8) | *in->cur++;
                    s->bitcnt += 8;
                }
            }
        }
        if (s->bitcnt >= BZ_MAX_CODE_LEN) {
            uint32_t peek = (uint32_t)(s->bitbuf >> (s->bitcnt - BZ_MAX_CODE_LEN)) & ((1u << BZ_MAX_CODE_LEN) - 1);
            unsigned e = s->fast[t][peek >> (BZ_MAX_CODE_LEN - BZ_FAST_BITS)];
            if (e) {
                s->bitcnt -= e >> 9;
                sym = e & 0x1FF;
            } else {
                unsigned l = s->minlen[t], maxl = s->maxlen[t];
                int32_t code = 0;
                for (; l <= maxl; l++) {
                    code = (int32_t)(peek >> (BZ_MAX_CODE_LEN - l));
                    if (code <= s->limit[t][l]) break;
                }
                if (l > maxl) return AE_ERR_CORRUPT; /* no code of this table matches */
                int32_t pi = code + s->base[t][l];
                if (pi < 0 || (uint32_t)pi >= alpha) return AE_ERR_CORRUPT;
                s->bitcnt -= l;
                sym = s->perm[t][pi];
            }
        } else { /* near the end of the reader's buffer: bit by bit, taking only what is needed */
            unsigned l = s->minlen[t];
            int32_t code = (int32_t)bz_bits(s, l);
            while (code > s->limit[t][l]) {
                l++;
                code = (code << 1) | (int32_t)bz_bit(s);
            }
            if (s->err) return s->err;
            if (l > s->maxlen[t]) return AE_ERR_CORRUPT; /* no code of this table matches */
            int32_t pi = code + s->base[t][l];
            if (pi < 0 || (uint32_t)pi >= alpha) return AE_ERR_CORRUPT;
            sym = s->perm[t][pi];
        }
        if (sym <= 1) {
            if (runbit > (1u << 21)) return AE_ERR_CORRUPT; /* a run longer than any block */
            run += runbit << sym;
            runbit <<= 1;
            continue;
        }
        if (run) {
            if (run > s->block_max - n) return AE_ERR_CORRUPT;
            uint8_t b = seq[0];
            counts[b] += run;
            while (run--) s->tt[n++] = b;
            run = 0;
            runbit = 1;
        }
        if (sym == eob) break;
        if (n >= s->block_max) return AE_ERR_CORRUPT;
        unsigned k = sym - 1; /* move-to-front position, 1..nsym-1 */
        uint8_t b;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
        if (k < 8) { /* the usual case, without a loop: move bytes 0..k-1 up by one inside a 64-bit word */
            uint64_t x, low = (UINT64_C(1) << (8 * k)) - 1;
            memcpy(&x, seq, 8);
            b = (uint8_t)(x >> (8 * k));
            x = (x & ~((low << 8) | 0xFF)) | ((x & low) << 8) | b;
            memcpy(seq, &x, 8);
        } else
#endif
        {
            b = seq[k];
            memmove(seq + 1, seq, k);
            seq[0] = b;
        }
        counts[b]++;
        s->tt[n++] = b;
    }
    if (n == 0 || orig >= n) return AE_ERR_CORRUPT;
    /* inverse Burrows-Wheeler transform */
    uint32_t sum = 0;
    for (unsigned i = 0; i < 256; i++) {
        uint32_t c = counts[i];
        counts[i] = sum;
        sum += c;
    }
    for (uint32_t i = 0; i < n; i++) {
        uint8_t b = (uint8_t)s->tt[i];
        s->tt[counts[b]++] |= i << 8;
    }
    /*
     * Walk the links; undo the first run-length stage (4 equal bytes, then a count of further repeats).
     * The walk is one long chain of dependent memory reads (the next place is known only when the entry has
     * arrived), and the block is larger than the processor's caches, so each step waits for memory. Two passes
     * over the block first build entries that cover four steps each: t2[i] = this byte, the next byte and the
     * place after two steps; t4[i] = four bytes and the place after four. In those passes the reads of different
     * entries do not depend on one another, so the processor overlaps them. The chain then has a quarter of
     * the steps.
     */
    const uint32_t *tt = s->tt;
    uint64_t *t2 = s->t2, *t4 = s->t4;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t e1 = tt[i], e2 = tt[e1 >> 8];
        t2[i] = (e1 & 0xFF) | (uint64_t)(e2 & 0xFF) << 8 | (uint64_t)(e2 >> 8) << 32;
    }
    for (uint32_t i = 0; i < n; i++) {
        uint64_t a = t2[i], b2 = t2[a >> 32];
        t4[i] = (a & 0xFFFF) | (b2 & 0xFFFF) << 16 | (b2 >> 32) << 32;
    }
    uint32_t pos = tt[orig] >> 8;
    unsigned same = 0;
    int prev = -1;
    s->with_crc = with_crc;
    s->crc_run = 0xFFFFFFFFu;
    s->crc_from = s->olen;
    for (uint32_t i = 0; i < n;) {
        uint64_t e = t4[pos];
        pos = (uint32_t)(e >> 32);
#if defined(__GNUC__)
        __builtin_prefetch(&t4[pos]); /* the next entry travels while these four bytes are written */
#endif
        unsigned take = n - i < 4 ? (unsigned)(n - i) : 4;
        i += take;
        if (s->olen + 4 * 256 + 4 > sizeof s->obuf) { /* room for four bytes or four longest runs */
            ae_err_t er = bz_flush(s);
            if (er != AE_OK) return er;
        }
        uint8_t *o = s->obuf + s->olen;
        for (unsigned k = 0; k < take; k++, e >>= 8) {
            uint8_t b = (uint8_t)e;
            if (same == 4) { /* b is a repeat count */
                memset(o, prev, b);
                o += b;
                same = 0;
                prev = -1;
                continue;
            }
            if (b == prev) {
                same++;
            } else {
                same = 1;
                prev = b;
            }
            *o++ = b;
        }
        s->olen = (size_t)(o - s->obuf);
    }
    bz_crc_catch_up(s);
    s->block_crc = ~s->crc_run;
    return AE_OK;
}

static bz_t *bz_new(ae_reader_t *in, ae_out_t *out, proven_allocator_t al) {
    bz_t *s = ae_alloc(al, sizeof *s);
    if (!s) return NULL;
    memset(s, 0, sizeof *s);
    s->in = in;
    s->out = out;
    s->tt = ae_alloc(al, (size_t)BZ_MAX_BLOCK * sizeof(uint32_t));
    s->t2 = ae_alloc(al, (size_t)BZ_MAX_BLOCK * sizeof(uint64_t));
    s->t4 = ae_alloc(al, (size_t)BZ_MAX_BLOCK * sizeof(uint64_t));
    s->selector = ae_alloc(al, BZ_MAX_SELECTORS);
    if (!bz_crc_ready) bz_crc_init();
    return s;
}

static void bz_delete(bz_t *s, proven_allocator_t al) {
    if (!s) return;
    ae_free(al, s->tt);
    ae_free(al, s->t2);
    ae_free(al, s->t4);
    ae_free(al, s->selector);
    ae_free(al, s);
}

ae_err_t ae_bunzip2(ae_reader_t *in, ae_out_t *out, proven_allocator_t al) {
    bz_t *s = bz_new(in, out, al);
    ae_err_t e = AE_OK;
    if (!s || !s->tt || !s->t2 || !s->t4 || !s->selector) {
        e = AE_ERR_NOMEM;
        goto done;
    }
    if (bz_bits(s, 8) != 'B' || bz_bits(s, 8) != 'Z' || bz_bits(s, 8) != 'h') {
        e = s->err ? s->err : AE_ERR_CORRUPT;
        goto done;
    }
    uint32_t level = bz_bits(s, 8);
    if (s->err || level < '1' || level > '9') {
        e = s->err ? s->err : AE_ERR_CORRUPT;
        goto done;
    }
    s->block_max = (level - '0') * 100000u;
    uint32_t combined = 0;
    for (;;) {
        uint32_t m1 = bz_bits(s, 24), m2 = bz_bits(s, 24);
        uint32_t crc = bz_bits(s, 16) << 16;
        crc |= bz_bits(s, 16);
        if (s->err) {
            e = s->err;
            break;
        }
        if (m1 == 0x177245u && m2 == 0x385090u) { /* end of stream: crc is the combined CRC */
            s->with_crc = false;
            e = crc == combined ? bz_flush(s) : AE_ERR_CRC;
            bz_unread(s);
            break;
        }
        if (m1 != 0x314159u || m2 != 0x265359u) {
            e = AE_ERR_CORRUPT;
            break;
        }
        if (bz_bit(s)) { /* "randomised" blocks: obsolete since bzip2 0.9.5 and never written by ALZip */
            e = AE_ERR_UNSUPPORTED;
            break;
        }
        if ((e = bz_block(s, true)) != AE_OK) break;
        if (s->block_crc != crc) {
            e = AE_ERR_CRC;
            break;
        }
        combined = ((combined << 1) | (combined >> 31)) ^ crc;
    }
done:
    bz_delete(s, al);
    return e;
}

ae_err_t ae_alz_bz_blocks(ae_reader_t *in, ae_out_t *out, proven_allocator_t al) {
    bz_t *s = bz_new(in, out, al);
    ae_err_t e = AE_OK;
    if (!s || !s->tt || !s->t2 || !s->t4 || !s->selector) {
        e = AE_ERR_NOMEM;
        goto done;
    }
    s->block_max = BZ_MAX_BLOCK;
    for (;;) {
        uint32_t mark = bz_bits(s, 16) << 16;
        mark |= bz_bits(s, 16);
        if (s->err) {
            e = s->err;
            break;
        }
        if (mark == 0x444C5A02u) { /* "DLZ" 02: end */
            e = bz_flush(s);
            bz_unread(s);
            break;
        }
        if (mark != 0x444C5A01u) { /* "DLZ" 01: a block body follows */
            e = AE_ERR_CORRUPT;
            break;
        }
        if ((e = bz_block(s, false)) != AE_OK) break;
    }
done:
    bz_delete(s, al);
    return e;
}
