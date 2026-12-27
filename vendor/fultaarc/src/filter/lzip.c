/* SPDX-License-Identifier: MIT */
/* lzip.c - FultaArc: lzip stream reader (.lz, the outer wrapper of tar.lz). MIT.
 * Original FultaArc code written from the public lzip format specification. A lzip file is one or more members
 * (plzip writes many, and `cat a.lz b.lz` is one file). A member is: "LZIP", a version byte (1), a coded
 * dictionary-size byte, an LZMA1 stream (always lc=3 lp=0 pb=2; dictionary from the header) that ends with an end
 * marker, and a 20-byte trailer: CRC-32 of the uncompressed data (LE), the uncompressed size (LE64), and the member
 * size (LE64). The LZMA payload is decoded by the vendored LZMA SDK via fa_dec_lzma (the same decoder as ZIP method
 * 14), so there is no new codec. This reader lists one entry (named from the archive name, since lzip stores none):
 * the data of every member, in order. Each member must end at its end marker, use its data exactly and match its
 * trailer. Data after the last member that does not start with "LZIP" is ignored. No writer; no encryption. See
 * D-020. */
#include "../core/internal.h"

#define LZIP_TRAILER 20
#define LZIP_MIN_MEMBER (6 + LZIP_TRAILER)
#define LZIP_MAX_MEMBERS 65536          /* more, and the index route reads the file front to back instead */

typedef struct lzip_member {
    uint64_t off, size;     /* the member within volumes[0]: header to trailer */
    uint64_t out_size;      /* uncompressed size, from the trailer */
    uint32_t crc;
    uint32_t dict;
} lzip_member_t;

typedef struct lzip_state {
    lzip_member_t *m;       /* the members, walked back from the end; NULL: the file is read front to back */
    size_t n;
    uint64_t total;         /* the sum of their uncompressed sizes */
} lzip_state_t;

/* Decode lzip's coded dictionary-size byte: base = 1<<(b&0x1F) (exponent 12..29), minus (base/16)*((b>>5)&7). */
static bool lzip_dict(uint8_t b, uint32_t *out) {
    int n = b & 0x1F;
    if (n < 12 || n > 29) return false;
    uint32_t base = 1u << n;
    uint32_t dict = base - (base >> 4) * (uint32_t)((b >> 5) & 7);
    if (dict < 4096) dict = 4096;
    *out = dict;
    return true;
}

static bool lzip_header(const uint8_t h[6], uint32_t *dict) {
    return h[0] == 'L' && h[1] == 'Z' && h[2] == 'I' && h[3] == 'P' && h[4] == 1 && lzip_dict(h[5], dict);
}

static bool lzip_probe(const uint8_t *head, size_t n, uint64_t *offset) {
    uint32_t d;
    if (n < 6 || !lzip_header(head, &d)) return false;
    *offset = 0;
    return true;
}

char *fa_lzip_derive_name(proven_allocator_t alloc, const char *archive_name) {
    const char *base = archive_name ? archive_name : "";
    for (const char *p = base; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
    size_t len = strlen(base);
    const char *tar = NULL;
    #define EQ(i, c) ((base[len-(i)] | 32) == (c))
    if (len >= 3 && base[len-3] == '.' && EQ(2,'l') && EQ(1,'z')) len -= 3;                        /* .lz */
    else if (len >= 4 && base[len-4] == '.' && EQ(3,'t') && EQ(2,'l') && EQ(1,'z')) { len -= 4; tar = ".tar"; }  /* .tlz */
    #undef EQ
    if (len == 0) { base = "data"; len = 4; tar = NULL; }
    size_t extra = tar ? 4 : 0;
    char *outn = fa_alloc(alloc, len + extra + 1);
    if (!outn) return NULL;
    memcpy(outn, base, len);
    if (tar) memcpy(outn + len, tar, 4);
    outn[len + extra] = 0;
    return outn;
}

/* Walk the members back from the file's end: each trailer gives its member's size, and each member must start with a
 * valid header. When the walk does not reach offset 0 exactly (data after the last member, a damaged trailer), or
 * meets too many members or sizes that overflow, nothing is kept and the file is read front to back instead, which
 * finds the members by their end markers. Only a read of the source that fails is an error. */
static fulta_arc_err_t lzip_walk(proven_allocator_t a, const fulta_arc_source_t *src, lzip_state_t *st) {
    uint64_t pos = src->size, total = 0;
    size_t n = 0, cap = 0;
    lzip_member_t *m = NULL;
    fulta_arc_err_t e = FULTA_ARC_OK;
    bool ok = true;
    while (pos > 0) {
        uint8_t t[LZIP_TRAILER], h[6];
        uint32_t dict;
        if (pos < LZIP_MIN_MEMBER || n >= LZIP_MAX_MEMBERS) { ok = false; break; }
        if ((e = fa_source_read_exact(src, pos - LZIP_TRAILER, fa_bytes_mut(t, LZIP_TRAILER)))) break;
        uint64_t out = fa_le64(t + 4), ms = fa_le64(t + 12);
        if (ms < LZIP_MIN_MEMBER || ms > pos || out > UINT64_MAX - total) { ok = false; break; }
        if ((e = fa_source_read_exact(src, pos - ms, fa_bytes_mut(h, 6)))) break;
        if (!lzip_header(h, &dict)) { ok = false; break; }
        if (n == cap) {
            size_t nc = cap ? cap * 2 : 8;
            if (nc > LZIP_MAX_MEMBERS) nc = LZIP_MAX_MEMBERS;
            lzip_member_t *g = fa_resize(a, m, cap * sizeof *m, nc * sizeof *m);
            if (!g) { e = FULTA_ARC_ERR_NOMEM; break; }
            m = g;
            cap = nc;
        }
        m[n++] = (lzip_member_t){.off = pos - ms, .size = ms, .out_size = out, .crc = fa_le32(t), .dict = dict};
        total += out;
        pos -= ms;
    }
    if (e || !ok) {
        fa_release(a, m);
        return e;
    }
    for (size_t i = 0; i < n / 2; i++) {            /* walked from the end: put them in file order */
        lzip_member_t x = m[i];
        m[i] = m[n - 1 - i];
        m[n - 1 - i] = x;
    }
    st->m = m;
    st->n = n;
    st->total = total;
    return FULTA_ARC_OK;
}

static fulta_arc_err_t lzip_open(fulta_arc_t *arc, uint64_t offset) {
    (void)offset;
    const fulta_arc_source_t *src = arc->volumes[0];
    uint8_t h[6];
    uint32_t dict;
    if (src->size < LZIP_MIN_MEMBER || fa_source_read_exact(src, 0, fa_bytes_mut(h, 6))) return FULTA_ARC_ERR_NOT_ARCHIVE;
    if (!lzip_header(h, &dict)) return FULTA_ARC_ERR_NOT_ARCHIVE;

    lzip_state_t *st = fa_zalloc(arc->alloc, 1, sizeof *st);
    if (!st) return FULTA_ARC_ERR_NOMEM;
    arc->state = st;                                /* freed by lzip_close, also when the open fails */
    fulta_arc_err_t e = lzip_walk(arc->alloc, src, st);
    if (e) return e;

    char *name = fa_lzip_derive_name(arc->alloc, arc->name);
    const char *use = name;                 /* NULL: out of memory, the open fails (no stand-in name) */
    fa_entry_t *en = !use ? NULL : fa_add_entry(arc, fa_bytes((const uint8_t *)use, strlen(use)), use, "lzma");
    fa_release(arc->alloc, name);
    if (!en) return FULTA_ARC_ERR_NOMEM;
    en->pub.size = st->m ? st->total : 0;   /* front to back: not known before decoding */
    en->pub.packed_size = src->size;
    if (st->n == 1) { en->pub.crc32 = st->m[0].crc; en->pub.flags |= FULTA_ARC_ENTRY_HAS_CRC32; }
    return FULTA_ARC_OK;
}

/* ---- the members found by the walk, decoded one after another, or in parallel (RFC-0005 phase 2) -----------------
 * With threads, members become parts: the calling thread reads a member's compressed bytes into memory, builds its
 * decoder over them and allocates its output, and the pool decodes it and makes the member's checks. Parts are given
 * out in member order; a part's error comes after its bytes, as on one thread. A member that does not fit the memory
 * bound decodes in line, on the calling thread, when its turn comes. */

typedef struct lz_part {
    fa_task_t task;                     /* first: the pool hands the task back */
    const lzip_member_t *m;
    uint8_t *in, *out;
    fa_stream_t *pb, *d;                /* over `in`: counts what the decoder took; the decoder */
    size_t out_len, given;
    uint64_t cost;
    fulta_arc_err_t err;
} lz_part_t;

typedef struct lz_mem {
    fa_stream_t base;
    fa_piece_t piece;
    fa_range_t range;
    const lzip_member_t *m;
    size_t n, cur;
    const fa_limits_t *lim;
    fa_stream_t *pb, *d;    /* the current member's data (owned); its decoder over a borrow of pb */
    uint64_t produced;
    uint32_t crc;
    /* parallel members: m[cur .. cur + count) are parts, in slot[head ..] */
    bool par_tried;
    fa_par_t *par;
    lz_part_t **slot;
    unsigned cap, head, count;
    uint64_t used;                      /* bytes the parts in flight hold */
    size_t next;                        /* the next member to make a part of */
    fulta_arc_err_t err;                /* sticky, once a part has failed */
    lzip_member_t *own_m;               /* the members, when this stream owns them (fa_lzip_indexed) */
    uint64_t ubase;                     /* the output offset of member cur: every byte before it passed its CRC */
} lz_mem_t;

/* Damage in member cur: noted for the extraction's report (lim->damage, the calling thread only). */
static void lz_note(lz_mem_t *z, fulta_arc_err_t e) { fa_damage_note(z->lim->damage, e, z->ubase); }

static void lz_mem_close(lz_mem_t *z) {
    fa_stream_destroy(z->d);
    fa_stream_destroy(z->pb);
    z->d = NULL;
    z->pb = NULL;
}

/* The decoder of member `i` over its LZMA data, to the end marker, with the window sized for its output. */
static fulta_arc_err_t lz_member_open(proven_allocator_t a, const fa_range_t *range, const lzip_member_t *m,
                                      const fa_limits_t *lim, fa_stream_t **pb, fa_stream_t **d) {
    fa_stream_t *s = NULL, *bw = NULL;
    *pb = *d = NULL;
    fulta_arc_err_t e = fa_stream_range(a, range, m->off + 6, m->size - LZIP_MIN_MEMBER, &s);
    if (e) return e;
    if ((e = fa_stream_pushback(s, pb))) return e;  /* takes s, also on failure */
    uint8_t props[5] = { 93, 0, 0, 0, 0 };          /* lc=3,lp=0,pb=2 -> (pb*5+lp)*9+lc = 93; dict LE follows */
    fa_put_le32(props + 1, m->dict);
    if ((e = fa_stream_borrow(*pb, &bw)) || (e = fa_dec_lzma_hint(bw, props, UINT64_MAX, m->out_size, lim, d))) {
        fa_stream_destroy(*pb);
        *pb = *d = NULL;
    }
    return e;
}

/* After a member's `out_size` bytes: LZMA is at its end marker, it used every byte of the data and no more, the CRC
 * matches. Allocates nothing, so a worker makes the same checks. */
static fulta_arc_err_t lz_member_end(fa_stream_t *d, fa_stream_t *pb, const lzip_member_t *m, uint32_t crc) {
    uint8_t x;
    size_t g = 0;
    fulta_arc_err_t e = d->read(d, &x, 1, &g);
    if (e == FULTA_ARC_ERR_TRUNCATED || e == FULTA_ARC_ERR_CORRUPT || (!e && g))
        return FULTA_ARC_ERR_CORRUPT;               /* more data than the trailer says, or no end marker */
    if (e) return e;                                /* IO, NOMEM: as they are */
    if (fa_stream_has_unused(d) || fa_stream_pb_pos(pb) != m->size - LZIP_MIN_MEMBER) return FULTA_ARC_ERR_CORRUPT;
    return crc == m->crc ? FULTA_ARC_OK : FULTA_ARC_ERR_CHECKSUM;
}

static void lz_part_run(fa_task_t *t) {
    lz_part_t *p = (lz_part_t *)t;
    if (p->err) return;                                 /* failed while it was made: nothing to decode */
    uint64_t want_all = p->m->out_size;
    size_t produced = 0;
    fulta_arc_err_t e = FULTA_ARC_OK;
    while (produced < want_all) {
        if (fa_par_aborted(t->par)) { p->err = FULTA_ARC_ERR_CANCELLED; return; }
        size_t want = (size_t)(want_all - produced), g = 0;
        if (want > (1u << 20)) want = 1u << 20;
        e = p->d->read(p->d, p->out + produced, want, &g);
        if (e) {                                        /* keep what decoded before the error, as one thread gives it */
            if (g <= want) produced += g;
            break;
        }
        if (!g) { e = FULTA_ARC_ERR_CORRUPT; break; }  /* the end marker before the trailer's size */
        produced += g;
    }
    p->out_len = produced;
    if (!e) e = lz_member_end(p->d, p->pb, p->m, fa_crc32(0, fa_bytes(p->out, produced)));
    p->err = e;
}

static void lz_part_free(lz_mem_t *z, lz_part_t *p) {
    proven_allocator_t a = z->base.alloc;
    fa_stream_destroy(p->d);
    fa_stream_destroy(p->pb);
    fa_release(a, p->in);
    fa_release(a, p->out);
    z->used -= p->cost;
    fa_release(a, p);
}

/* Member `next` into a part, if it fits; false to decode it in line when its turn comes. An error reading its bytes
 * or making its decoder is the part's own and comes out in order. */
static bool lz_part_make(lz_mem_t *z) {
    const lzip_member_t *m = &z->m[z->next];
    uint64_t in_len = m->size - LZIP_MIN_MEMBER, win = m->out_size < m->dict ? m->out_size : m->dict, cost;
    if (win < 4096) win = 4096;                         /* the window fa_dec_lzma_hint allocates */
    if (!fa_par_fits(z->lim, z->used, in_len, m->out_size, win, &cost)) return false;
    proven_allocator_t a = z->base.alloc;
    lz_part_t *p = fa_zalloc(a, 1, sizeof *p);
    if (!p) return false;
    p->task.run = lz_part_run;
    p->m = m;
    p->cost = cost;
    z->used += cost;
    p->in = fa_alloc(a, in_len ? (size_t)in_len : 1);
    p->out = fa_alloc(a, m->out_size ? (size_t)m->out_size : 1);
    if (!p->in || !p->out) p->err = FULTA_ARC_ERR_NOMEM;
    if (!p->err) p->err = fa_range_read_exact(&z->range, m->off + 6, fa_bytes_mut(p->in, (size_t)in_len));
    fa_stream_t *s = NULL, *bw = NULL;
    if (!p->err) p->err = fa_stream_memory(a, p->in, (size_t)in_len, &s);
    if (!p->err && (p->err = fa_stream_pushback(s, &p->pb))) p->pb = NULL;   /* takes s, also on failure */
    if (!p->err) {
        fa_limits_t pl = *z->lim;                       /* a worker never calls back */
        pl.cancel = NULL;
        pl.cancel_ctx = NULL;
        pl.threads = 0;
        pl.executor = (fulta_arc_executor_t){0};
        pl.damage = NULL;
        uint8_t props[5] = { 93, 0, 0, 0, 0 };
        fa_put_le32(props + 1, m->dict);
        if (!(p->err = fa_stream_borrow(p->pb, &bw)) &&
            (p->err = fa_dec_lzma_hint(bw, props, UINT64_MAX, m->out_size, &pl, &p->d)))
            p->d = NULL;
    }
    z->slot[(z->head + z->count) % z->cap] = p;
    z->count++;
    fa_par_submit(z->par, &p->task);                    /* p is complete: it may run before this returns */
    z->next++;
    return true;
}

static void lz_fill(lz_mem_t *z) {
    while (z->count < z->cap && z->next < z->n && lz_part_make(z)) {}
}

/* Teardown, as xz's: stop the parts, settle each, free the pool, then the parts. */
static void lz_ring_destroy(lz_mem_t *z) {
    if (!z->par) return;
    fa_par_abort(z->par);
    for (unsigned i = 0; i < z->count; i++) fa_par_wait(z->par, &z->slot[(z->head + i) % z->cap]->task);
    fa_par_free(z->par);
    z->par = NULL;
    for (unsigned i = 0; i < z->count; i++) lz_part_free(z, z->slot[(z->head + i) % z->cap]);
    z->count = 0;
    fa_release(z->base.alloc, z->slot);
    z->slot = NULL;
}

/* Start the pool for the members (two or more). No pool is not an error: they decode in line. */
static fulta_arc_err_t lz_ring_start(lz_mem_t *z) {
    unsigned w = fa_par_threads(z->lim->threads);
    if (z->n < 2) return FULTA_ARC_OK;
    if (w > z->n - 1) w = (unsigned)(z->n - 1);
    if (!w) return FULTA_ARC_OK;
    fulta_arc_err_t e = fa_par_new(z->base.alloc, w, &z->lim->executor, &z->par);
    if (e || !z->par) return e;
    z->cap = fa_par_workers(z->par) + 1;
    z->slot = fa_zalloc(z->base.alloc, z->cap, sizeof *z->slot);
    if (!z->slot) { fa_par_free(z->par); z->par = NULL; return FULTA_ARC_ERR_NOMEM; }
    return FULTA_ARC_OK;
}

/* With a ring: gives the head part's bytes, then its error. 1 when it handled the call, 0 when member `cur` is to
 * decode in line. */
static int lz_par_step(lz_mem_t *z, uint8_t *buf, size_t n, size_t *got, fulta_arc_err_t *err) {
    *err = FULTA_ARC_OK;
    if (!z->count) {
        if (z->next < z->cur) z->next = z->cur;
        if (z->next == z->cur) lz_fill(z);
        if (!z->count) return 0;
    }
    lz_part_t *p = z->slot[z->head];
    fa_par_wait(z->par, &p->task);
    if (p->given < p->out_len) {
        size_t k = p->out_len - p->given;
        if (k > n - *got) k = n - *got;
        memcpy(buf + *got, p->out + p->given, k);
        p->given += k;
        *got += k;
        return 1;
    }
    fulta_arc_err_t e = p->err;
    lz_note(z, e);                                      /* before cur moves: the damage is in this member */
    lz_part_free(z, p);
    z->slot[z->head] = NULL;
    z->head = (z->head + 1) % z->cap;
    z->count--;
    z->ubase += z->m[z->cur].out_size;
    z->cur++;
    if (e) { *err = e; return 1; }
    lz_fill(z);
    return 1;
}

static fulta_arc_err_t lz_mem_read_core(fa_stream_t *st, void *buf, size_t n, size_t *got) {
    lz_mem_t *z = (lz_mem_t *)st;
    *got = 0;
    if (z->err) return z->err;
    if (!z->par_tried) {
        z->par_tried = true;
        fulta_arc_err_t e = lz_ring_start(z);
        if (e) return e;
    }
    while (n) {
        if (!z->d && z->par && z->cur < z->n) {
            fulta_arc_err_t e;
            int k = lz_par_step(z, buf, n, got, &e);
            if (k && e) {                               /* the bytes before the error first, then the error */
                z->err = e;
                return *got ? FULTA_ARC_OK : e;
            }
            if (k) {
                if (*got) return FULTA_ARC_OK;
                continue;
            }
            z->next = z->cur + 1;                       /* member cur decodes in line */
        }
        if (!z->d) {
            if (z->cur >= z->n) return FULTA_ARC_OK;
            fulta_arc_err_t e = lz_member_open(st->alloc, &z->range, &z->m[z->cur], z->lim, &z->pb, &z->d);
            if (e) return e;
            z->produced = 0;
            z->crc = 0;
        }
        const lzip_member_t *m = &z->m[z->cur];
        if (z->produced == m->out_size) {
            fulta_arc_err_t e = lz_member_end(z->d, z->pb, m, z->crc);
            if (e) return e;
            lz_mem_close(z);
            z->ubase += m->out_size;
            z->cur++;
            continue;
        }
        size_t want = n;
        if (want > m->out_size - z->produced) want = (size_t)(m->out_size - z->produced);
        size_t g = 0;
        fulta_arc_err_t e = z->d->read(z->d, buf, want, &g);
        if (e) {                                    /* what decoded before the error goes out, as a part's does */
            if (!g || g > want || e == FULTA_ARC_ERR_CANCELLED) return e;
            z->err = e;
            *got = g;
            return FULTA_ARC_OK;
        }
        if (!g) return FULTA_ARC_ERR_CORRUPT;       /* the end marker before the trailer's size */
        z->crc = fa_crc32(z->crc, fa_bytes(buf, g));
        z->produced += g;
        *got = g;
        return FULTA_ARC_OK;
    }
    return FULTA_ARC_OK;
}

/* An error in line is noted against its member (one in a part was noted as the part came out). */
static fulta_arc_err_t lz_mem_read(fa_stream_t *st, void *buf, size_t n, size_t *got) {
    fulta_arc_err_t e = lz_mem_read_core(st, buf, n, got);
    if (e) lz_note((lz_mem_t *)st, e);
    return e;
}

static void lz_mem_destroy(fa_stream_t *st) {
    lz_ring_destroy((lz_mem_t *)st);
    lz_mem_close((lz_mem_t *)st);
    fa_release(st->alloc, ((lz_mem_t *)st)->own_m);
    fa_stream_release(st);
}

/* The members `m[0..n)` of `src` as one stream, in parallel when lim->threads asks. */
static fulta_arc_err_t lz_members(proven_allocator_t a, const fulta_arc_source_t *src, const lzip_member_t *m,
                                  size_t n, const fa_limits_t *lim, fa_stream_t **out) {
    lz_mem_t *z = fa_stream_new(a, sizeof *z, lz_mem_read, lz_mem_destroy);
    if (!z) return FULTA_ARC_ERR_NOMEM;
    z->piece = (fa_piece_t){ src, 0, src->size };
    z->range = (fa_range_t){ &z->piece, 1, src->size };
    z->m = m;
    z->n = n;
    z->lim = lim;
    *out = &z->base;
    return FULTA_ARC_OK;
}

/* Front to back, as the stream API reads it. */
static fulta_arc_err_t lz_front(proven_allocator_t a, const fulta_arc_source_t *src, const fa_limits_t *lim,
                                fa_stream_t **out) {
    fa_piece_t piece = { src, 0, src->size };
    fa_range_t range = { &piece, 1, src->size };
    fa_stream_t *s = NULL;
    fulta_arc_err_t e = fa_stream_range(a, &range, 0, src->size, &s);
    if (e) return e;
    return fa_lzip_forward(s, lim, out);            /* takes s, also on failure */
}

fulta_arc_err_t fa_lzip_indexed(proven_allocator_t a, const fulta_arc_source_t *src, const fa_limits_t *lim,
                                fa_stream_t **out) {
    lzip_state_t st = {0};
    fulta_arc_err_t e = lzip_walk(a, src, &st);
    if (e) return e;
    if (!st.m) return lz_front(a, src, lim, out);
    if ((e = lz_members(a, src, st.m, st.n, lim, out))) { fa_release(a, st.m); return e; }
    ((lz_mem_t *)*out)->own_m = st.m;
    return FULTA_ARC_OK;
}

static fulta_arc_err_t lzip_extract(fulta_arc_t *arc, size_t index, const fulta_arc_sink_t *sink) {
    if (index != 0) return FULTA_ARC_ERR_INVALID_ARG;
    lzip_state_t *st = arc->state;
    const fulta_arc_source_t *src = arc->volumes[0];
    fa_stream_t *d = NULL;
    fulta_arc_err_t e;
    if (st->m) {
        if ((e = lz_members(arc->alloc, src, st->m, st->n, &arc->limits, &d))) return e;
        arc->limits.damage = &arc->damage;              /* the members' output is the entry */
    } else if ((e = lz_front(arc->alloc, src, &arc->limits, &d))) {
        return e;
    }
    e = fa_pump(d, UINT64_MAX, false, 0, sink, arc, true);   /* each member checks its own CRC */
    fa_stream_destroy(d);
    arc->limits.damage = NULL;
    return e;
}

/* ---- forward-only: member after member, each to its end marker, then its trailer checked ---- */

typedef struct lz_fwd {
    fa_stream_t base;
    fa_stream_t *pb, *d;    /* the input (owned); the current member's LZMA decoder over a borrow of it */
    const fa_limits_t *lim;
    uint64_t mstart;        /* where the current member began, in pb */
    uint32_t crc;
    uint64_t size;
    bool done;
} lz_fwd_t;

/* The member that starts here, if one does: the decoder over its LZMA data. Data that does not begin with "LZIP"
 * ends the file (it is ignored); "LZIP" with a bad version or dictionary is CORRUPT. */
static fulta_arc_err_t lz_fwd_next(lz_fwd_t *z) {
    uint8_t h[6];
    size_t k = 0;
    uint32_t dict;
    z->mstart = fa_stream_pb_pos(z->pb);
    fulta_arc_err_t e = fa_stream_fill(z->pb, h, sizeof h, &k);
    if (e) return e;
    if (k < 4 || memcmp(h, "LZIP", 4)) { z->done = true; return FULTA_ARC_OK; }
    if (k < 6 || !lzip_header(h, &dict)) return FULTA_ARC_ERR_CORRUPT;
    fa_stream_t *bw = NULL;
    if ((e = fa_stream_borrow(z->pb, &bw))) return e;
    uint8_t props[5] = { 93, 0, 0, 0, 0 };          /* lc=3,lp=0,pb=2; dict LE follows */
    fa_put_le32(props + 1, dict);
    z->crc = 0;
    z->size = 0;
    return fa_dec_lzma(bw, props, UINT64_MAX, z->lim, &z->d);   /* to the end marker lzip always writes */
}

/* The end marker: the 20-byte trailer follows what LZMA used. */
static fulta_arc_err_t lz_fwd_trailer(lz_fwd_t *z) {
    uint8_t t[LZIP_TRAILER];
    fulta_arc_err_t e = fa_stream_give_back(z->d, z->pb);
    fa_stream_destroy(z->d);
    z->d = NULL;
    if (e) return e;
    uint64_t member = fa_stream_pb_pos(z->pb) - z->mstart + LZIP_TRAILER;   /* header + LZMA data + trailer */
    if ((e = fa_stream_read_exact(z->pb, fa_bytes_mut(t, LZIP_TRAILER)))) return e;
    if (fa_le32(t) != z->crc) return FULTA_ARC_ERR_CHECKSUM;
    if (fa_le64(t + 4) != z->size) return FULTA_ARC_ERR_CORRUPT;
    if (fa_le64(t + 12) != member) return FULTA_ARC_ERR_CORRUPT;
    return FULTA_ARC_OK;
}

static fulta_arc_err_t lz_fwd_read(fa_stream_t *st, void *buf, size_t n, size_t *got) {
    lz_fwd_t *z = (lz_fwd_t *)st;
    *got = 0;
    while (!z->done && n) {
        fulta_arc_err_t e;
        if (!z->d) {
            if ((e = lz_fwd_next(z))) { z->done = true; return e; }
            continue;
        }
        if ((e = z->d->read(z->d, buf, n, got))) return e;
        if (*got) {
            z->crc = fa_crc32(z->crc, fa_bytes(buf, *got));
            z->size += *got;
            return FULTA_ARC_OK;
        }
        if ((e = lz_fwd_trailer(z))) { z->done = true; return e; }
    }
    return FULTA_ARC_OK;
}

static void lz_fwd_destroy(fa_stream_t *st) {
    lz_fwd_t *z = (lz_fwd_t *)st;
    fa_stream_destroy(z->d);
    fa_stream_destroy(z->pb);
    fa_stream_release(st);
}

fulta_arc_err_t fa_lzip_forward(fa_stream_t *in, const fa_limits_t *lim, fa_stream_t **out) {
    proven_allocator_t a = in->alloc;
    fa_stream_t *pb = NULL;
    fulta_arc_err_t e = fa_stream_pushback(in, &pb);
    if (e) return e;
    uint8_t h[6];
    uint32_t dict = 0;
    e = fa_stream_read_exact(pb, fa_bytes_mut(h, 6));
    if (e == FULTA_ARC_ERR_TRUNCATED || (!e && !lzip_header(h, &dict))) e = FULTA_ARC_ERR_NOT_ARCHIVE;
    if (!e) e = fa_stream_unread(pb, fa_bytes(h, 6));   /* the first member is read as every other */
    lz_fwd_t *z = e ? NULL : fa_stream_new(a, sizeof *z, lz_fwd_read, lz_fwd_destroy);
    if (!e && !z) e = FULTA_ARC_ERR_NOMEM;
    if (e) { fa_stream_destroy(pb); return e; }
    z->pb = pb;
    z->lim = lim;
    if ((e = lz_fwd_next(z))) { lz_fwd_destroy(&z->base); return e; }   /* its decoder now, as before */
    *out = &z->base;
    return FULTA_ARC_OK;
}

static void lzip_close(fulta_arc_t *arc) {
    lzip_state_t *st = arc->state;
    if (st) fa_release(arc->alloc, st->m);
    fa_release(arc->alloc, st);
    arc->state = NULL;
}

const fa_format_ops_t fa_lzip_ops = {
    .format = FULTA_ARC_FORMAT_LZIP,
    .probe = lzip_probe,
    .open = lzip_open,
    .extract = lzip_extract,
    .close = lzip_close,
};
