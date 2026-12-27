/* SPDX-License-Identifier: MIT */
/* gzip.c - FultaArc: gzip stream reader (.gz, the outer wrapper of tar.gz). MIT.
 * Written from gzip.md, which follows RFC 1952 (the public gzip format spec); the DEFLATE
 * payload is RFC 1951 through FultaArc's own inflate (src/codec/inflate.c, codec-deflate.md), and the CRC-32 is
 * the project's.
 * A gzip member is one stored stream: this reader lists one entry (named by FNAME, else the archive name with a
 * .gz/.tgz/.taz suffix stripped) and streams the inflated bytes to the sink, checking the trailer CRC-32. No gzip
 * writer; no encryption (gzip has none). See D-020. */
#include "../core/internal.h"
#define GZ_FHCRC   0x02u
#define GZ_FEXTRA  0x04u
#define GZ_FNAME   0x08u
#define GZ_FCOMMENT 0x10u
#define GZ_RESERVED 0xE0u

typedef struct gzip_state {
    uint64_t payload_off;   /* first DEFLATE byte */
    uint64_t payload_len;   /* bytes of DEFLATE (trailer excluded when present) */
    uint32_t crc;           /* trailer CRC-32 (valid when has_crc) */
    bool has_crc;
} gzip_state_t;

static bool gzip_probe(const uint8_t *head, size_t n, uint64_t *offset) {
    if (n < 4 || head[0] != 0x1F || head[1] != 0x8B || head[2] != 8) return false;  /* ID1 ID2 CM=deflate */
    if (head[3] & GZ_RESERVED) return false;                                         /* reserved FLG bits: not gzip */
    *offset = 0;
    return true;
}

/* Derive a member name from the archive name: basename, with a gzip suffix stripped. Caller frees. */
char *fa_gzip_derive_name(proven_allocator_t alloc, const char *archive_name) {
    const char *base = archive_name ? archive_name : "";
    for (const char *p = base; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
    size_t len = strlen(base);
    /* strip a trailing .gz; map .tgz/.taz to .tar */
    const char *tar = NULL;
    if (len >= 3 && (base[len-3]=='.') && (base[len-2]|32)=='g' && (base[len-1]|32)=='z') len -= 3;
    else if (len >= 4 && base[len-4]=='.' && (base[len-3]|32)=='t' && (base[len-2]|32)=='g' && (base[len-1]|32)=='z') { len -= 4; tar = ".tar"; }
    else if (len >= 4 && base[len-4]=='.' && (base[len-3]|32)=='t' && (base[len-2]|32)=='a' && (base[len-1]|32)=='z') { len -= 4; tar = ".tar"; }
    if (len == 0) { base = "data"; len = 4; tar = NULL; }
    size_t extra = tar ? 4 : 0;
    char *out = fa_alloc(alloc, len + extra + 1);
    if (!out) return NULL;
    memcpy(out, base, len);
    if (tar) memcpy(out + len, tar, 4);
    out[len + extra] = 0;
    return out;
}

/* ---- the member header (RFC 1952 2.3), read front to back: shared by the indexed reader and the stream ---- */

/* A NUL-terminated header string (FNAME, FCOMMENT) from `pb`, read in blocks with the bytes after the NUL given
 * back: the first `keep` bytes go to `out` (may be NULL), the rest are skipped. TRUNCATED without a NUL. */
static fulta_arc_err_t gz_zstring(fa_stream_t *pb, fa_buf_t *out, size_t keep) {
    uint8_t blk[4096];
    for (;;) {
        size_t n = 0;
        fulta_arc_err_t e = pb->read(pb, blk, sizeof blk, &n);
        if (e) return e;
        if (!n) return FULTA_ARC_ERR_TRUNCATED;
        const uint8_t *z = memchr(blk, 0, n);
        size_t take = z ? (size_t)(z - blk) : n;
        if (out && out->size < keep) {
            size_t k = keep - out->size < take ? keep - out->size : take;
            if (fa_buf_append(out, fa_bytes(blk, k))) return FULTA_ARC_ERR_NOMEM;
        }
        if (z) return fa_stream_unread(pb, fa_bytes(z + 1, n - take - 1));
    }
}

/* Parse a member header from `pb` (a fa_stream_pushback stream), leaving it at the first DEFLATE byte.
 * *fname: FNAME (up to 4 KiB of it, scanned to its NUL), NUL-terminated in `a`, or NULL. NOT_ARCHIVE when the
 * magic or reserved bits are wrong, UNSUPPORTED for a CM other than DEFLATE, TRUNCATED when the header ends early. */
static fulta_arc_err_t fa_gzip_header(fa_stream_t *pb, proven_allocator_t a, uint32_t *mtime, char **fname) {
    *fname = NULL;
    *mtime = 0;
    uint8_t h[10];
    fulta_arc_err_t e = fa_stream_read_exact(pb, fa_bytes_mut(h, 10));
    if (e) return e == FULTA_ARC_ERR_TRUNCATED ? FULTA_ARC_ERR_NOT_ARCHIVE : e;
    if (h[0] != 0x1F || h[1] != 0x8B) return FULTA_ARC_ERR_NOT_ARCHIVE;
    if (h[2] != 8) return FULTA_ARC_ERR_UNSUPPORTED;      /* CM must be DEFLATE */
    uint8_t flg = h[3];
    if (flg & GZ_RESERVED) return FULTA_ARC_ERR_NOT_ARCHIVE;
    *mtime = fa_le32(h + 4);
    if (flg & GZ_FEXTRA) {
        uint8_t x[2];
        if (fa_stream_read_exact(pb, fa_bytes_mut(x, 2))) return FULTA_ARC_ERR_TRUNCATED;
        if (fa_stream_skip(pb, fa_le16(x))) return FULTA_ARC_ERR_TRUNCATED;
    }
    if (flg & GZ_FNAME) {
        fa_buf_t nb = {.alloc = a};
        e = gz_zstring(pb, &nb, 4096);
        if (!e && nb.size) {
            *fname = fa_alloc(a, nb.size + 1);
            if (!*fname) e = FULTA_ARC_ERR_NOMEM;
            else { memcpy(*fname, nb.data, nb.size); (*fname)[nb.size] = 0; }
        }
        fa_buf_free(&nb);
        if (e) return e;
    }
    if (flg & GZ_FCOMMENT) e = gz_zstring(pb, NULL, 0);
    if (!e && (flg & GZ_FHCRC) && fa_stream_skip(pb, 2)) e = FULTA_ARC_ERR_TRUNCATED;
    if (e) { fa_release(a, *fname); *fname = NULL; }
    return e;
}

static fulta_arc_err_t gzip_open(fulta_arc_t *arc, uint64_t offset) {
    (void)offset;
    const fulta_arc_source_t *src = arc->volumes[0];
    if (src->size < 10) return FULTA_ARC_ERR_NOT_ARCHIVE;
    fa_piece_t piece = { src, 0, src->size };
    fa_range_t range = { &piece, 1, src->size };
    fa_stream_t *rs = NULL, *pb = NULL;
    fulta_arc_err_t e = fa_stream_range(arc->alloc, &range, 0, src->size, &rs);
    if (!e) e = fa_stream_pushback(rs, &pb);              /* takes rs, also on failure */
    if (e) return e;
    uint32_t mtime;
    char *fname = NULL;                                   /* FNAME bytes (NUL-terminated), if present */
    e = fa_gzip_header(pb, arc->alloc, &mtime, &fname);
    uint64_t off = fa_stream_pb_pos(pb);
    fa_stream_destroy(pb);
    if (e) return e == FULTA_ARC_ERR_IO ? FULTA_ARC_ERR_TRUNCATED : e;

    gzip_state_t *st = fa_zalloc(arc->alloc, 1, sizeof *st);
    if (!st) { fa_release(arc->alloc, fname); return FULTA_ARC_ERR_NOMEM; }
    st->payload_off = off;

    uint64_t size_hint = UINT64_MAX;
    uint8_t bh[12 + 64];                                           /* BGZF: many members, so no one trailer speaks */
    bool bgzf = false;
    if (src->size >= sizeof bh && !fa_source_read_exact(src, 0, fa_bytes_mut(bh, sizeof bh)) && bh[3] == GZ_FEXTRA) {
        uint32_t xlen = fa_le16(bh + 10);
        for (uint32_t p = 0; p + 4 <= xlen && 12 + p + 6 <= sizeof bh; p += 4 + fa_le16(bh + 12 + p + 2))
            if (bh[12 + p] == 'B' && bh[12 + p + 1] == 'C' && fa_le16(bh + 12 + p + 2) == 2) bgzf = true;
    }
    if (bgzf) {
        st->payload_len = src->size - off;
        size_hint = 0;                                              /* not known without reading every trailer */
    } else if (src->size >= off && src->size - off >= 8) {        /* single-member trailer: CRC-32 then ISIZE */
        uint8_t t[8];
        if (fa_source_read_exact(src, src->size - 8, fa_bytes_mut(t, 8))) { fa_release(arc->alloc, fname); fa_release(arc->alloc, st); return FULTA_ARC_ERR_TRUNCATED; }
        st->crc = fa_le32(t);
        st->has_crc = true;
        size_hint = fa_le32(t + 4);                                /* ISIZE, modulo 2^32: a hint for listing only */
        st->payload_len = (src->size - 8) - off;
    } else {
        st->payload_len = src->size - off;                         /* too short for a trailer; decode to the end */
    }

    char *name = fname ? NULL : fa_gzip_derive_name(arc->alloc, arc->name);
    const char *use = fname ? fname : name;   /* NULL: out of memory, the open fails (no stand-in name) */
    fa_entry_t *en = !use ? NULL : fa_add_entry(arc, fa_bytes((const uint8_t *)use, strlen(use)), use, "gzip");
    fa_release(arc->alloc, fname);
    fa_release(arc->alloc, name);
    if (!en) { fa_release(arc->alloc, st); return FULTA_ARC_ERR_NOMEM; }
    en->pub.size = size_hint;
    en->pub.packed_size = st->payload_len;
    if (st->has_crc) { en->pub.crc32 = st->crc; en->pub.flags |= FULTA_ARC_ENTRY_HAS_CRC32; }
    if (mtime) en->pub.mtime = (int64_t)mtime * 1000000000;

    arc->state = st;
    return FULTA_ARC_OK;
}

/* ---- forward-only: a member's inflated bytes, its trailer checked at the end ---- */

typedef struct gz_fwd {
    fa_stream_t base;
    fa_stream_t *pb;        /* the input (owned), given back what inflate read past its end */
    fa_stream_t *d;         /* inflate over a borrow of pb */
    uint32_t crc;
    uint64_t size;
    bool done;
    fulta_arc_err_t err;    /* sticky */
} gz_fwd_t;

/* After a member's trailer: another member when the next bytes are gzip's magic (D-066: every member is read, as
 * gzip -d reads them); the end otherwise, so data after the last member that is not a member is ignored. A member
 * header that starts with the magic but does not hold is CORRUPT. */
static fulta_arc_err_t gz_fwd_next(gz_fwd_t *z) {
    uint8_t m[2];
    size_t k = 0;
    fulta_arc_err_t e = fa_stream_fill(z->pb, m, 2, &k);
    if (e) return e;
    if (k) { if ((e = fa_stream_unread(z->pb, fa_bytes(m, k)))) return e; }
    if (k < 2 || m[0] != 0x1F || m[1] != 0x8B) { z->done = true; return FULTA_ARC_OK; }
    proven_allocator_t a = z->base.alloc;
    uint32_t mtime;
    char *fname = NULL;
    e = fa_gzip_header(z->pb, a, &mtime, &fname);
    fa_release(a, fname);
    if (e) return e == FULTA_ARC_ERR_NOMEM || e == FULTA_ARC_ERR_IO ? e : FULTA_ARC_ERR_CORRUPT;
    fa_stream_t *bw = NULL;
    if ((e = fa_stream_borrow(z->pb, &bw))) return e;
    if ((e = fa_dec_deflate(bw, false, UINT64_MAX, &z->d))) { z->d = NULL; return e; }   /* takes bw */
    z->crc = 0;
    z->size = 0;
    return FULTA_ARC_OK;
}

static fulta_arc_err_t gz_fwd_read(fa_stream_t *st, void *buf, size_t n, size_t *got) {
    gz_fwd_t *z = (gz_fwd_t *)st;
    *got = 0;
    if (z->err) return z->err;
    while (!z->done && n) {
        fulta_arc_err_t e = z->d->read(z->d, buf, n, got);
        if (e) return z->err = e;
        if (*got) {
            z->crc = fa_crc32(z->crc, fa_bytes(buf, *got));
            z->size += *got;
            return FULTA_ARC_OK;
        }
        /* the DEFLATE stream ended: the trailer (CRC-32, ISIZE) follows what inflate used */
        uint8_t t[8];
        if ((e = fa_stream_give_back(z->d, z->pb))) return z->err = e;
        fa_stream_destroy(z->d);
        z->d = NULL;
        if ((e = fa_stream_read_exact(z->pb, fa_bytes_mut(t, 8)))) return z->err = e;
        if (fa_le32(t) != z->crc) return z->err = FULTA_ARC_ERR_CHECKSUM;
        if (fa_le32(t + 4) != (uint32_t)z->size) return z->err = FULTA_ARC_ERR_CORRUPT;
        if ((e = gz_fwd_next(z))) return z->err = e;
    }
    return FULTA_ARC_OK;
}

static void gz_fwd_destroy(fa_stream_t *st) {
    gz_fwd_t *z = (gz_fwd_t *)st;
    fa_stream_destroy(z->d);
    fa_stream_destroy(z->pb);
    fa_stream_release(st);
}

fulta_arc_err_t fa_gzip_forward(fa_stream_t *in, char **fname, int64_t *mtime_ns, fa_stream_t **out) {
    proven_allocator_t a = in->alloc;
    fa_stream_t *pb = NULL, *bw = NULL, *d = NULL;
    fulta_arc_err_t e = fa_stream_pushback(in, &pb);
    if (e) return e;
    uint32_t mtime = 0;
    if ((e = fa_gzip_header(pb, a, &mtime, fname))) { fa_stream_destroy(pb); return e; }
    *mtime_ns = mtime ? (int64_t)mtime * 1000000000 : 0;
    gz_fwd_t *z = fa_stream_new(a, sizeof *z, gz_fwd_read, gz_fwd_destroy);
    if (!z || (e = fa_stream_borrow(pb, &bw))) {
        fa_release(a, z);
        fa_stream_destroy(pb);
        fa_release(a, *fname);
        *fname = NULL;
        return z ? e : FULTA_ARC_ERR_NOMEM;
    }
    if ((e = fa_dec_deflate(bw, false, UINT64_MAX, &d))) {    /* takes bw */
        fa_release(a, z);
        fa_stream_destroy(pb);
        fa_release(a, *fname);
        *fname = NULL;
        return e;
    }
    z->pb = pb;
    z->d = d;
    *out = &z->base;
    return FULTA_ARC_OK;
}

/* ---- BGZF (SAM/BAM's blocked gzip): members that say their size, decoded in parallel (RFC-0005 phase 3, D-066) --
 * Every BGZF member is a gzip member with FLG = FEXTRA and a "BC" subfield of 2 bytes, BSIZE: the member's size
 * minus 1. Its output is at most 64 KiB (ISIZE). The walk follows BSIZE from offset 0 to the file's end. A part is
 * a run of members, up to GZ_PART_IN of input, decoded on a worker by fa_inflate_mem. A member counts only when
 * its Deflate stream uses exactly its bytes and the trailer's ISIZE and CRC-32 match. At the first member that does
 * not, the parallel route ends: from that member on, the forward reader reads the file, as one thread does. */

#define GZ_PART_IN (UINT64_C(1) << 20)
#define GZ_PART_MEMBERS 32                  /* and at most this many: its output buffer is 64 KiB a member */

typedef struct gz_member { uint64_t off; uint32_t size, hlen; } gz_member_t;

/* the members by BSIZE, or *out NULL when the file is not BGZF from its start to its end (or has one member) */
static fulta_arc_err_t gz_walk(proven_allocator_t a, const fulta_arc_source_t *src, uint64_t cap_bytes,
                               gz_member_t **out, size_t *n_out) {
    *out = NULL;
    *n_out = 0;
    uint64_t max_members = cap_bytes / 4 / sizeof(gz_member_t);   /* the index within a quarter of the bound */
    gz_member_t *m = NULL;
    size_t n = 0, cap = 0;
    uint64_t off = 0;
    while (off < src->size) {
        uint8_t h[12], x[256];
        if (src->size - off < 18 || n >= max_members) goto no;
        if (fa_source_read_exact(src, off, fa_bytes_mut(h, 12))) goto no;
        if (h[0] != 0x1F || h[1] != 0x8B || h[2] != 8 || h[3] != GZ_FEXTRA) goto no;
        uint32_t xlen = fa_le16(h + 10), bsize = 0;
        if (xlen < 6 || xlen > sizeof x || src->size - off - 12 < xlen) goto no;
        if (fa_source_read_exact(src, off + 12, fa_bytes_mut(x, xlen))) goto no;
        bool bc = false;
        for (uint32_t p = 0; p + 4 <= xlen;) {         /* subfields: SI1 SI2 SLEN(2) data */
            uint32_t sl = fa_le16(x + p + 2);
            if (p + 4 + sl > xlen) goto no;
            if (x[p] == 'B' && x[p + 1] == 'C' && sl == 2) { bsize = fa_le16(x + p + 4); bc = true; }
            p += 4 + sl;
        }
        uint32_t size = bsize + 1, hlen = 12 + xlen;
        if (!bc || size < hlen + 8 || size > src->size - off) goto no;
        if (n == cap) {
            size_t nc = cap ? cap * 2 : 64;
            gz_member_t *g = fa_resize(a, m, cap * sizeof *m, nc * sizeof *m);
            if (!g) { fa_release(a, m); return FULTA_ARC_ERR_NOMEM; }
            m = g;
            cap = nc;
        }
        m[n++] = (gz_member_t){ off, size, hlen };
        off += size;
    }
    if (n < 2) goto no;
    *out = m;
    *n_out = n;
    return FULTA_ARC_OK;
no:
    fa_release(a, m);
    return FULTA_ARC_OK;
}

typedef struct gz_part {
    fa_task_t task;                     /* first: the pool hands the task back */
    const gz_member_t *m;               /* its members: m[0 .. count) */
    size_t count;
    uint8_t *in, *out, *work;
    size_t in_len, out_cap, ok_len, given;
    size_t failed;                      /* the first member that did not hold, or count */
    uint64_t cost;
} gz_part_t;

typedef struct gz_mem {
    fa_stream_t base;
    fa_piece_t piece;
    fa_range_t range;
    const fa_limits_t *lim;
    gz_member_t *m;                     /* owned */
    size_t n, next;                     /* the members; the first not yet in a part */
    fa_par_t *par;
    gz_part_t **slot;
    unsigned cap, head, count;
    uint64_t used;
    fa_stream_t *fb;                    /* the forward reader, once taken */
    fulta_arc_err_t err;
} gz_mem_t;

static void gz_part_run(fa_task_t *t) {
    gz_part_t *p = (gz_part_t *)t;
    size_t io = 0, oo = 0;
    p->failed = 0;
    if (!p->out) return;                                /* made without its buffers: fails at once */
    for (size_t i = 0; i < p->count; i++) {
        if (t->par && fa_par_aborted(t->par)) { p->failed = i; return; }
        const gz_member_t *m = &p->m[i];
        const uint8_t *mem = p->in + io, *tr = mem + m->size - 8;
        uint32_t isize = fa_le32(tr + 4);
        size_t dlen = m->size - m->hlen - 8, used = 0, got = 0;
        if (isize > 65536 || isize > p->out_cap - oo) { p->failed = i; return; }
        fulta_arc_err_t e = fa_inflate_mem(p->work, mem + m->hlen, dlen, p->out + oo, isize, &used, &got);
        if (e || used != dlen || got != isize || fa_crc32(0, fa_bytes(p->out + oo, got)) != fa_le32(tr)) {
            p->failed = i;
            return;
        }
        io += m->size;
        oo += got;
        p->ok_len = oo;
        p->failed = i + 1;
    }
}

static void gz_part_free(gz_mem_t *z, gz_part_t *p) {
    proven_allocator_t a = z->base.alloc;
    fa_release(a, p->in);
    fa_release(a, p->out);
    fa_release(a, p->work);
    z->used -= p->cost;
    fa_release(a, p);
}

/* The next run of members into a part, if it fits with those in flight. */
static bool gz_part_make(gz_mem_t *z) {
    if (z->next >= z->n) return false;
    size_t k = z->next, count = 0;
    uint64_t in_len = 0;
    while (k + count < z->n && count < GZ_PART_MEMBERS && (count == 0 || in_len + z->m[k + count].size <= GZ_PART_IN))
        in_len += z->m[k + count++].size;
    uint64_t out_cap = (uint64_t)count * 65536, cost;
    if (!fa_par_fits(z->lim, z->used, in_len, out_cap, fa_inflate_work_size(), &cost)) return false;
    proven_allocator_t a = z->base.alloc;
    gz_part_t *p = fa_zalloc(a, 1, sizeof *p);
    if (!p) return false;
    p->task.run = gz_part_run;
    p->m = &z->m[k];
    p->count = count;
    p->in_len = (size_t)in_len;
    p->out_cap = (size_t)out_cap;
    p->cost = cost;
    p->in = fa_alloc(a, p->in_len);
    p->out = fa_alloc(a, p->out_cap);
    p->work = fa_alloc(a, fa_inflate_work_size());
    if (!p->in || !p->out || !p->work ||
        fa_range_read_exact(&z->range, z->m[k].off, fa_bytes_mut(p->in, p->in_len))) {
        fa_release(a, p->out);                          /* the part fails at its first member: the forward reader */
        p->out = NULL;                                  /* reads from there, and gives the error if there is one */
    }
    z->used += cost;
    z->slot[(z->head + z->count) % z->cap] = p;
    z->count++;
    z->next = k + count;
    fa_par_submit(z->par, &p->task);
    return true;
}

static void gz_fill(gz_mem_t *z) {
    while (z->count < z->cap && gz_part_make(z)) {}
}

static void gz_ring_destroy(gz_mem_t *z) {
    if (!z->slot) { fa_par_free(z->par); z->par = NULL; return; }   /* the pool, if the slots were not made */
    if (z->par) fa_par_abort(z->par);
    for (unsigned i = 0; i < z->count; i++) fa_par_wait(z->par, &z->slot[(z->head + i) % z->cap]->task);
    fa_par_free(z->par);
    z->par = NULL;
    for (unsigned i = 0; i < z->count; i++) gz_part_free(z, z->slot[(z->head + i) % z->cap]);
    z->count = 0;
    fa_release(z->base.alloc, z->slot);
    z->slot = NULL;
}

/* The forward reader over [off, end). */
static fulta_arc_err_t gz_forward_at(proven_allocator_t a, const fa_range_t *range, uint64_t off, fa_stream_t **out) {
    fa_stream_t *s = NULL;
    fulta_arc_err_t e = fa_stream_range(a, range, off, range->size - off, &s);
    if (e) return e;
    char *fname = NULL;
    int64_t mt;
    e = fa_gzip_forward(s, &fname, &mt, out);           /* takes s */
    fa_release(a, fname);
    return e;
}

static fulta_arc_err_t gz_read_core(gz_mem_t *z, uint8_t *buf, size_t n, size_t *got) {
    for (;;) {
        if (z->fb) return z->fb->read(z->fb, buf, n, got);
        if (!z->count) gz_fill(z);
        if (!z->count) {
            if (z->next >= z->n) return FULTA_ARC_OK;   /* every member held */
            uint64_t off = z->m[z->next].off;           /* a run that does not fit even alone: one thread from here */
            gz_ring_destroy(z);
            fulta_arc_err_t e = gz_forward_at(z->base.alloc, &z->range, off, &z->fb);
            if (e) return e;
            continue;
        }
        gz_part_t *p = z->slot[z->head];
        fa_par_wait(z->par, &p->task);
        if (p->given < p->ok_len) {
            size_t k = p->ok_len - p->given;
            if (k > n) k = n;
            memcpy(buf, p->out + p->given, k);
            p->given += k;
            *got = k;
            return FULTA_ARC_OK;
        }
        if (p->failed < p->count) {                     /* a member that did not hold: one thread from it */
            uint64_t off = p->m[p->failed].off;
            gz_ring_destroy(z);
            fulta_arc_err_t e = gz_forward_at(z->base.alloc, &z->range, off, &z->fb);
            if (e) return e;
            continue;
        }
        z->slot[z->head] = NULL;
        z->head = (z->head + 1) % z->cap;
        z->count--;
        gz_part_free(z, p);
        gz_fill(z);
    }
}

static fulta_arc_err_t gz_mem_read(fa_stream_t *st, void *buf, size_t n, size_t *got) {
    gz_mem_t *z = (gz_mem_t *)st;
    *got = 0;
    if (z->err) return z->err;
    if (!n) return FULTA_ARC_OK;
    fulta_arc_err_t e = gz_read_core(z, buf, n, got);
    if (e && e != FULTA_ARC_ERR_CANCELLED) z->err = e;
    return e;
}

static void gz_mem_destroy(fa_stream_t *st) {
    gz_mem_t *z = (gz_mem_t *)st;
    gz_ring_destroy(z);
    fa_stream_destroy(z->fb);
    fa_release(st->alloc, z->m);
    fa_stream_release(st);
}

fulta_arc_err_t fa_gzip_indexed(proven_allocator_t a, const fulta_arc_source_t *src, const fa_limits_t *lim,
                                fa_stream_t **out) {
    fa_piece_t piece = { src, 0, src->size };
    fa_range_t range = { &piece, 1, src->size };
    unsigned w = fa_par_threads(lim->threads);
    gz_member_t *m = NULL;
    size_t n = 0;
    fulta_arc_err_t e;
    if (w && !lim->peek && (e = gz_walk(a, src, lim->par_cap, &m, &n))) return e;
    if (!m) return gz_forward_at(a, &range, 0, out);    /* one thread, or not BGZF: every member, front to back */
    gz_mem_t *z = fa_stream_new(a, sizeof *z, gz_mem_read, gz_mem_destroy);
    if (!z) { fa_release(a, m); return FULTA_ARC_ERR_NOMEM; }
    z->piece = piece;
    z->range = (fa_range_t){ &z->piece, 1, src->size };
    z->lim = lim;
    z->m = m;
    z->n = n;
    if ((e = fa_par_new(a, w, &lim->executor, &z->par)) || !z->par) {
        fa_stream_destroy(&z->base);
        return e ? e : gz_forward_at(a, &range, 0, out);
    }
    z->cap = fa_par_workers(z->par) + 1;
    if (!(z->slot = fa_zalloc(a, z->cap, sizeof *z->slot))) { fa_stream_destroy(&z->base); return FULTA_ARC_ERR_NOMEM; }
    *out = &z->base;
    return FULTA_ARC_OK;
}

static fulta_arc_err_t gzip_extract(fulta_arc_t *arc, size_t index, const fulta_arc_sink_t *sink) {
    gzip_state_t *st = arc->state;
    if (index != 0 || !st) return FULTA_ARC_ERR_INVALID_ARG;
    fa_stream_t *d = NULL;
    fulta_arc_err_t e = fa_gzip_indexed(arc->alloc, arc->volumes[0], &arc->limits, &d);
    if (e) return e;
    e = fa_pump(d, UINT64_MAX, false, 0, sink, arc, true);   /* each member checks its own trailer */
    fa_stream_destroy(d);
    return e;
}

static void gzip_close(fulta_arc_t *arc) {
    fa_release(arc->alloc, arc->state);
    arc->state = NULL;
}

const fa_format_ops_t fa_gzip_ops = {
    .format = FULTA_ARC_FORMAT_GZIP,
    .probe = gzip_probe,
    .open = gzip_open,
    .extract = gzip_extract,
    .close = gzip_close,
};
