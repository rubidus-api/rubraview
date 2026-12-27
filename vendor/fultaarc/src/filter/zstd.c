/* SPDX-License-Identifier: MIT */
/* zstd.c - FultaArc: Zstandard stream reader (.zst, the outer wrapper of tar.zst). MIT.
 * Written from zstd.md and RFC 8878 (the Zstandard frame format); the payload is the vendored
 * zstd library (BSD-3), which checks the optional frame content checksum. A .zst file is one or more zstd frames
 * from offset 0, skippable frames among them: one entry (named from the archive name, since the frame stores no
 * filename), streamed to the sink. No writer; no encryption. See D-020.
 *
 * Several frames (pzstd's output, `cat a.zst b.zst`) are walked by their headers and decoded frame by frame, in
 * parallel when options.threads asks (RFC-0005 phase 2, D-063). A frame up to ZF_WHOLE_MAX that fits the bound is
 * decoded in one pass into a buffer (on a worker, or in line); a larger one is streamed in line. Which of the two is
 * a property of the frame, never of the thread count, so every thread count gives the same bytes and errors. A file
 * whose walk fails anywhere is decoded as one stream, as before. */
#include "../core/internal.h"

#define ZF_MAX_FRAMES 65536                    /* more, and the file is decoded as one stream */
#define ZF_WHOLE_MAX (UINT64_C(64) << 20)      /* a frame decoded in one pass outputs at most this; larger ones stream */
#define ZF_BLOCK_MAX (128u << 10)              /* RFC 8878 3.1.1.2.3: Block_Maximum_Size <= 128 KiB */
static const uint8_t ZSTD_MAGIC[4] = {0x28, 0xB5, 0x2F, 0xFD};

static bool zf_skippable(const uint8_t *m) { return (m[0] & 0xF0) == 0x50 && m[1] == 0x2A && m[2] == 0x4D && m[3] == 0x18; }

/* A zstd frame at the start, or skippable frames (pzstd starts with one) leading to one within `n` bytes: a skippable
 * frame alone is not enough, since LZ4 frames use the same magic. */
bool fa_zstd_detect(const uint8_t *h, size_t n) {
    size_t off = 0;
    for (int i = 0; i < 16 && n >= 4 && off <= n - 4; i++) {
        if (!memcmp(h + off, ZSTD_MAGIC, 4)) return true;
        if (!zf_skippable(h + off) || n - off < 8) return false;
        uint64_t sz = fa_le32(h + off + 4);
        if (sz > n - off - 8) return false;
        off += 8 + (size_t)sz;
    }
    return false;
}

static bool zstd_probe(const uint8_t *head, size_t n, uint64_t *offset) {
    if (!fa_zstd_detect(head, n)) return false;
    *offset = 0;
    return true;
}

char *fa_zstd_derive_name(proven_allocator_t alloc, const char *archive_name) {
    const char *base = archive_name ? archive_name : "";
    for (const char *p = base; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
    size_t len = strlen(base);
    const char *tar = NULL;
    #define EQ(i, c) ((base[len-(i)] | 32) == (c))
    if (len >= 4 && base[len-4] == '.' && EQ(3,'z') && EQ(2,'s') && EQ(1,'t')) len -= 4;                        /* .zst */
    else if (len >= 5 && base[len-5] == '.' && EQ(4,'t') && EQ(3,'z') && EQ(2,'s') && EQ(1,'t')) { len -= 5; tar = ".tar"; } /* .tzst */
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

typedef struct zf_frame {
    uint64_t off, len;      /* the whole frame, magic to checksum */
    uint64_t cap;           /* its output: Frame_Content_Size when given, else the most its blocks can give */
    uint64_t window;
    bool fcs, checksum;
} zf_frame_t;

typedef struct zstd_state {
    bool walked;            /* the frames were walked (at the first extraction) */
    zf_frame_t *f;          /* NULL: the file streams */
    size_t n;
} zstd_state_t;

static void zstd_close(fulta_arc_t *arc) {
    zstd_state_t *st = arc->state;
    if (!st) return;
    fa_release(arc->alloc, st->f);
    fa_release(arc->alloc, st);
    arc->state = NULL;
}

static fulta_arc_err_t zstd_open(fulta_arc_t *arc, uint64_t offset) {
    (void)offset;
    const fulta_arc_source_t *src = arc->volumes[0];
    uint8_t h[64];
    size_t hn = src->size < sizeof h ? (size_t)src->size : sizeof h;
    if (hn < 4 || fa_source_read_exact(src, 0, fa_bytes_mut(h, hn))) return FULTA_ARC_ERR_NOT_ARCHIVE;
    if (!fa_zstd_detect(h, hn)) return FULTA_ARC_ERR_NOT_ARCHIVE;

    char *name = fa_zstd_derive_name(arc->alloc, arc->name);
    const char *use = name;                 /* NULL: out of memory, the open fails (no stand-in name) */
    fa_entry_t *e = !use ? NULL : fa_add_entry(arc, fa_bytes((const uint8_t *)use, strlen(use)), use, "zstd");
    fa_release(arc->alloc, name);
    if (!e) return FULTA_ARC_ERR_NOMEM;
    if (!(arc->state = fa_zalloc(arc->alloc, 1, sizeof(zstd_state_t)))) return FULTA_ARC_ERR_NOMEM;
    e->pub.size = 0;                        /* the frame may carry a content size; not pre-read here */
    e->pub.packed_size = src->size;
    return FULTA_ARC_OK;
}

/* ---- the frame walk (RFC 8878 3.1) -------------------------------------------------------------------------- */


/* Reads through a 4 KiB window, so headers of small blocks share one read. A header far past the window (after a
 * large block) is read alone, 32 bytes, so the walk reads a few bytes a block, not the file. */
typedef struct zf_rd { const fulta_arc_source_t *src; uint64_t base; size_t len; uint8_t buf[4096]; } zf_rd_t;

static bool zf_at(zf_rd_t *r, uint64_t off, uint8_t *out, size_t n) {
    if (off > r->src->size || n > r->src->size - off) return false;
    if (off < r->base || off + n > r->base + r->len) {
        bool near = off >= r->base && off - r->base < 2 * sizeof r->buf;
        size_t want = near ? sizeof r->buf : 32;
        if (want < n) want = n;
        if (want > r->src->size - off) want = (size_t)(r->src->size - off);
        if (fa_source_read_exact(r->src, off, fa_bytes_mut(r->buf, want))) return false;
        r->base = off;
        r->len = want;
    }
    memcpy(out, r->buf + (off - r->base), n);
    return true;
}

/* One frame at `off`: its header, then block headers to the last block, then the checksum. false for anything the
 * library might read otherwise (reserved bits, a dictionary, a block past its maximum): the file then streams. */
static bool zf_frame(zf_rd_t *r, uint64_t off, zf_frame_t *f) {
    uint8_t h[18];
    if (!zf_at(r, off, h, 5)) return false;
    uint8_t fhd = h[4];
    unsigned fcs_flag = fhd >> 6, single = (fhd >> 5) & 1, reserved = (fhd >> 3) & 1, csum = (fhd >> 2) & 1,
             did = fhd & 3;
    if (reserved || did) return false;          /* reserved bit; a dictionary this reader does not have */
    size_t fcs_len = fcs_flag == 0 ? (single ? 1 : 0) : fcs_flag == 1 ? 2 : fcs_flag == 2 ? 4 : 8;
    size_t hl = 5 + (single ? 0 : 1) + fcs_len;
    if (!zf_at(r, off, h, hl)) return false;
    uint64_t window = 0, fcs = 0;
    size_t p = 5;
    if (!single) {
        uint8_t wd = h[p++];
        unsigned exp = wd >> 3, man = wd & 7;
        uint64_t base = UINT64_C(1) << (10 + exp);
        window = base + (base / 8) * man;
    }
    for (size_t i = 0; i < fcs_len; i++) fcs |= (uint64_t)h[p + i] << (8 * i);
    if (fcs_len == 2) fcs += 256;
    if (single) window = fcs;
    if (fcs_len && fcs > ZF_WHOLE_MAX) return false;   /* it would stream anyway: the whole file streams, unwalked */
    uint64_t bmax = window < ZF_BLOCK_MAX ? window : ZF_BLOCK_MAX, cap = 0, pos = off + hl;
    for (;;) {
        uint8_t b[3];
        if (!zf_at(r, pos, b, 3)) return false;
        uint32_t bh = (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16;
        unsigned last = bh & 1, type = (bh >> 1) & 3;
        uint64_t size = bh >> 3;
        pos += 3;
        if (type == 3) return false;
        uint64_t in = type == 1 ? 1 : size, out = type == 2 ? bmax : size;
        if (size > bmax) return false;           /* the library refuses it: let it say so */
        if (in > r->src->size - pos) return false;   /* cut short: the stream reader gives TRUNCATED */
        pos += in;
        if (cap > UINT64_MAX - out) return false;
        cap += out;
        if (!fcs_len && cap > ZF_WHOLE_MAX + ZF_BLOCK_MAX) return false;   /* as above, found by its blocks */
        if (last) break;
    }
    if (csum) {
        if (r->src->size - pos < 4) return false;
        pos += 4;
    }
    if (fcs_len) {
        if (fcs > cap) return false;             /* more than its blocks can give: the library refuses it */
        cap = fcs;
    }
    *f = (zf_frame_t){ .off = off, .len = pos - off, .cap = cap, .window = window, .fcs = fcs_len != 0,
                       .checksum = csum != 0 };
    return true;
}

/* Every frame from offset 0 to the end, skippable frames passed over. *out NULL (and OK) when the walk fails or
 * finds fewer than two frames with data: the file streams. */
static fulta_arc_err_t zf_walk(proven_allocator_t a, const fulta_arc_source_t *src, zf_frame_t **out, size_t *n_out) {
    *out = NULL;
    *n_out = 0;
    zf_rd_t *r = fa_alloc(a, sizeof *r);
    if (!r) return FULTA_ARC_ERR_NOMEM;
    r->src = src;
    r->base = 0;
    r->len = 0;
    zf_frame_t *f = NULL;
    size_t n = 0, cap = 0;
    uint64_t off = 0;
    bool ok = true;
    while (ok && off < src->size) {
        uint8_t m[8];
        if (!zf_at(r, off, m, 4)) { ok = false; break; }
        if (zf_skippable(m)) {
            if (!zf_at(r, off, m, 8)) { ok = false; break; }
            uint64_t sz = fa_le32(m + 4);
            if (sz > src->size - off - 8) { ok = false; break; }
            off += 8 + sz;
            continue;
        }
        if (memcmp(m, ZSTD_MAGIC, 4) || n >= ZF_MAX_FRAMES) { ok = false; break; }
        if (n == cap) {
            size_t nc = cap ? cap * 2 : 16;
            zf_frame_t *g = fa_resize(a, f, cap * sizeof *f, nc * sizeof *f);
            if (!g) { fa_release(a, f); fa_release(a, r); return FULTA_ARC_ERR_NOMEM; }
            f = g;
            cap = nc;
        }
        if (!zf_frame(r, off, &f[n])) { ok = false; break; }
        off += f[n].len;
        n++;
    }
    fa_release(a, r);
    if (!ok || n < 2) { fa_release(a, f); return FULTA_ARC_OK; }
    *out = f;
    *n_out = n;
    return FULTA_ARC_OK;
}

/* ---- the frames, in order: in one pass (a part, or in line) or streamed in line ------------------------------- */

typedef struct zf_part {
    fa_task_t task;                     /* first: the pool hands the task back */
    const zf_frame_t *f;
    uint8_t *in, *out, *work;
    size_t work_size, out_len, given;
    uint64_t cost;
    fulta_arc_err_t err;
} zf_part_t;

typedef struct zf_mem {
    fa_stream_t base;
    fa_piece_t piece;
    fa_range_t range;
    const fa_limits_t *lim;
    zf_frame_t *f;                      /* owned */
    size_t n, cur;
    fa_stream_t *d;                     /* frame cur, streamed in line */
    uint64_t sout;                      /* the bytes it has given */
    fulta_arc_err_t redo;               /* it is a failed one-pass frame read again: that frame's error */
    zf_part_t *one;                     /* frame cur, decoded in one pass in line */
    bool par_tried;
    fa_par_t *par;
    zf_part_t **slot;
    unsigned cap, head, count;
    uint64_t used;
    size_t next;
    fulta_arc_err_t err;                /* sticky */
    uint64_t vbase;                     /* the bytes before frame cur that passed a checksum */
    bool unchecked;                     /* a frame with no checksum passed: no byte after it counts as checked */
} zf_mem_t;

static void zf_note(zf_mem_t *z, fulta_arc_err_t e) { fa_damage_note(z->lim->damage, e, z->vbase); }

static void zf_passed(zf_mem_t *z, const zf_frame_t *f, uint64_t out) {
    if (!f->checksum) z->unchecked = true;
    if (!z->unchecked) z->vbase += out;
}

/* A frame is decoded in one pass when it is small enough and fits the bound on its own: a property of the frame. */
static bool zf_whole(const zf_mem_t *z, const zf_frame_t *f, uint64_t *cost) {
    if (f->cap > ZF_WHOLE_MAX || f->len > ZF_WHOLE_MAX) return false;
    uint64_t c = f->len + f->cap + fa_zstd_frame_work() + (UINT64_C(1) << 20);
    if (c > z->lim->par_cap) return false;
    *cost = c;
    return true;
}

static void zf_part_run(fa_task_t *t) {
    zf_part_t *p = (zf_part_t *)t;
    if (p->err) return;
    if (t->par && fa_par_aborted(t->par)) { p->err = FULTA_ARC_ERR_CANCELLED; return; }
    p->err = fa_zstd_frame(p->work, p->work_size, p->in, (size_t)p->f->len, p->out, (size_t)p->f->cap, &p->out_len);
}

static void zf_part_free(zf_mem_t *z, zf_part_t *p, bool counted) {
    proven_allocator_t a = z->base.alloc;
    fa_release(a, p->in);
    fa_release(a, p->out);
    fa_release(a, p->work);
    if (counted) z->used -= p->cost;
    fa_release(a, p);
}

/* The buffers and input of a one-pass frame, made on the calling thread; an error is the part's own. */
static zf_part_t *zf_part_new(zf_mem_t *z, const zf_frame_t *f, uint64_t cost) {
    proven_allocator_t a = z->base.alloc;
    zf_part_t *p = fa_zalloc(a, 1, sizeof *p);
    if (!p) return NULL;
    p->task.run = zf_part_run;
    p->f = f;
    p->cost = cost;
    p->work_size = fa_zstd_frame_work();
    p->in = fa_alloc(a, f->len ? (size_t)f->len : 1);
    p->out = fa_alloc(a, f->cap ? (size_t)f->cap : 1);
    p->work = fa_alloc(a, p->work_size);
    if (!p->in || !p->out || !p->work) p->err = FULTA_ARC_ERR_NOMEM;
    if (!p->err && f->window > fa_zstd_window_max(z->lim)) p->err = FULTA_ARC_ERR_LIMIT;   /* as the stream says */
    if (!p->err) p->err = fa_range_read_exact(&z->range, f->off, fa_bytes_mut(p->in, (size_t)f->len));
    return p;
}

/* Frame `next` into a part, if it is a one-pass frame that fits with those in flight. */
static bool zf_part_make(zf_mem_t *z) {
    const zf_frame_t *f = &z->f[z->next];
    uint64_t cost;
    if (!zf_whole(z, f, &cost) || !fa_par_fits(z->lim, z->used, f->len, f->cap, fa_zstd_frame_work(), &cost))
        return false;
    zf_part_t *p = zf_part_new(z, f, cost);
    if (!p) return false;
    z->used += p->cost;
    z->slot[(z->head + z->count) % z->cap] = p;
    z->count++;
    fa_par_submit(z->par, &p->task);
    z->next++;
    return true;
}

static void zf_fill(zf_mem_t *z) {
    while (z->count < z->cap && z->next < z->n && zf_part_make(z)) {}
}

static void zf_ring_destroy(zf_mem_t *z) {
    if (!z->par) return;
    fa_par_abort(z->par);
    for (unsigned i = 0; i < z->count; i++) fa_par_wait(z->par, &z->slot[(z->head + i) % z->cap]->task);
    fa_par_free(z->par);
    z->par = NULL;
    for (unsigned i = 0; i < z->count; i++) zf_part_free(z, z->slot[(z->head + i) % z->cap], true);
    z->count = 0;
    fa_release(z->base.alloc, z->slot);
    z->slot = NULL;
}

static fulta_arc_err_t zf_ring_start(zf_mem_t *z) {
    unsigned w = fa_par_threads(z->lim->threads);
    if (w > z->n - 1) w = (unsigned)(z->n - 1);
    if (!w) return FULTA_ARC_OK;
    fulta_arc_err_t e = fa_par_new(z->base.alloc, w, &z->lim->executor, &z->par);
    if (e || !z->par) return e;
    z->cap = fa_par_workers(z->par) + 1;
    z->slot = fa_zalloc(z->base.alloc, z->cap, sizeof *z->slot);
    if (!z->slot) { fa_par_free(z->par); z->par = NULL; return FULTA_ARC_ERR_NOMEM; }
    return FULTA_ARC_OK;
}

/* Hand out a one-pass frame's bytes, then its error; 1 when the call's step was taken. */
static int zf_give(zf_mem_t *z, zf_part_t *p, uint8_t *buf, size_t n, size_t *got, fulta_arc_err_t *err) {
    *err = FULTA_ARC_OK;
    if (p->given < p->out_len) {
        size_t k = p->out_len - p->given;
        if (k > n) k = n;
        memcpy(buf, p->out + p->given, k);
        p->given += k;
        *got = k;
        return 1;
    }
    *err = p->err;
    if (!p->err) zf_passed(z, p->f, p->out_len);
    return 0;
}

/* A one-pass frame that failed on damage gives no bytes: the calling thread reads it again as a stream, which gives
 * those before the damage. Done for every thread count alike. */
static fulta_arc_err_t zf_redo(zf_mem_t *z, fulta_arc_err_t e) {
    const zf_frame_t *f = &z->f[z->cur];
    fa_stream_t *s = NULL;
    fulta_arc_err_t r;
    if ((r = fa_stream_range(z->base.alloc, &z->range, f->off, f->len, &s))) return e;
    if ((r = fa_dec_zstd(s, UINT64_MAX, z->lim, &z->d))) { z->d = NULL; return e; }   /* takes s */
    z->sout = 0;
    z->redo = e;
    return FULTA_ARC_OK;
}

static fulta_arc_err_t zf_read_core(fa_stream_t *st, void *vbuf, size_t n, size_t *got) {
    zf_mem_t *z = (zf_mem_t *)st;
    uint8_t *buf = vbuf;
    *got = 0;
    if (z->err) return z->err;
    if (!z->par_tried) {
        z->par_tried = true;
        fulta_arc_err_t e = zf_ring_start(z);
        if (e) return e;
    }
    fulta_arc_err_t e;
    while (n && z->cur < z->n) {
        if (z->one) {                                   /* in line, one pass */
            if (zf_give(z, z->one, buf, n, got, &e)) return FULTA_ARC_OK;
            zf_part_free(z, z->one, false);
            z->one = NULL;
            if (fa_is_damage(e) && !(e = zf_redo(z, e))) continue;
            if (e) return e;
            z->cur++;
            continue;
        }
        if (z->d) {                                     /* in line, streamed */
            size_t g = 0;
            e = z->d->read(z->d, buf, n, &g);
            if (e) return z->redo && !fa_is_damage(e) ? z->redo : e;   /* a redo's own limit: the frame's damage */
            if (g) { z->sout += g; *got = g; return FULTA_ARC_OK; }
            fa_stream_destroy(z->d);
            z->d = NULL;
            z->redo = FULTA_ARC_OK;
            zf_passed(z, &z->f[z->cur], z->sout);
            z->cur++;
            continue;
        }
        if (z->par) {
            if (!z->count) {
                if (z->next < z->cur) z->next = z->cur;
                if (z->next == z->cur) zf_fill(z);
            }
            if (z->count) {
                zf_part_t *p = z->slot[z->head];
                fa_par_wait(z->par, &p->task);
                if (zf_give(z, p, buf, n, got, &e)) return FULTA_ARC_OK;
                zf_part_free(z, p, true);
                z->slot[z->head] = NULL;
                z->head = (z->head + 1) % z->cap;
                z->count--;
                if (fa_is_damage(e) && !(e = zf_redo(z, e))) continue;
                if (e) return e;
                z->cur++;
                zf_fill(z);
                continue;
            }
            z->next = z->cur + 1;                       /* frame cur in line */
        }
        const zf_frame_t *f = &z->f[z->cur];
        uint64_t cost;
        if (zf_whole(z, f, &cost)) {
            zf_part_t *p = zf_part_new(z, f, cost);
            if (!p) return FULTA_ARC_ERR_NOMEM;
            zf_part_run(&p->task);                      /* the same pass a worker makes */
            z->one = p;
            continue;
        }
        fa_stream_t *s = NULL;
        if ((e = fa_stream_range(st->alloc, &z->range, f->off, f->len, &s))) return e;
        if ((e = fa_dec_zstd(s, UINT64_MAX, z->lim, &z->d))) { z->d = NULL; return e; }   /* takes s */
        z->sout = 0;
    }
    return FULTA_ARC_OK;
}

/* A failure is noted against its frame and made sticky; the bytes this call holds go first. A cancel is as it was. */
static fulta_arc_err_t zf_read(fa_stream_t *st, void *buf, size_t n, size_t *got) {
    zf_mem_t *z = (zf_mem_t *)st;
    fulta_arc_err_t e = zf_read_core(st, buf, n, got);
    if (!e || e == FULTA_ARC_ERR_CANCELLED) return e;
    zf_note(z, e);
    z->err = e;
    return *got ? FULTA_ARC_OK : e;
}

static void zf_destroy(fa_stream_t *st) {
    zf_mem_t *z = (zf_mem_t *)st;
    zf_ring_destroy(z);
    if (z->one) zf_part_free(z, z->one, false);
    fa_stream_destroy(z->d);
    fa_release(st->alloc, z->f);
    fa_stream_release(st);
}

/* The frames `fr[0..nf)` (owned from here, also on failure) of `src` as one stream. */
static fulta_arc_err_t zf_make(proven_allocator_t a, const fulta_arc_source_t *src, zf_frame_t *fr, size_t nf,
                               const fa_limits_t *lim, fa_stream_t **out) {
    zf_mem_t *z = fa_stream_new(a, sizeof *z, zf_read, zf_destroy);
    if (!z) { fa_release(a, fr); return FULTA_ARC_ERR_NOMEM; }
    z->piece = (fa_piece_t){ src, 0, src->size };
    z->range = (fa_range_t){ &z->piece, 1, src->size };
    z->lim = lim;
    z->f = fr;
    z->n = nf;
    *out = &z->base;
    return FULTA_ARC_OK;
}

fulta_arc_err_t fa_zstd_indexed(proven_allocator_t a, const fulta_arc_source_t *src, const fa_limits_t *lim,
                                fa_stream_t **out) {
    zf_frame_t *fr = NULL;
    size_t nf = 0;
    fulta_arc_err_t e = zf_walk(a, src, &fr, &nf);
    if (e) return e;
    if (fr) return zf_make(a, src, fr, nf, lim, out);
    fa_piece_t piece = { src, 0, src->size };
    fa_range_t range = { &piece, 1, src->size };
    fa_stream_t *s = NULL;
    if ((e = fa_stream_range(a, &range, 0, src->size, &s))) return e;
    return fa_dec_zstd(s, UINT64_MAX, lim, out);        /* takes s */
}

static fulta_arc_err_t zstd_extract(fulta_arc_t *arc, size_t index, const fulta_arc_sink_t *sink) {
    if (index != 0) return FULTA_ARC_ERR_INVALID_ARG;
    const fulta_arc_source_t *src = arc->volumes[0];
    fa_piece_t piece = { src, 0, src->size };
    fa_range_t range = { &piece, 1, src->size };
    fa_stream_t *s = NULL, *d = NULL;
    zf_frame_t *fr = NULL;
    size_t nf = 0;
    fulta_arc_err_t e;
    zstd_state_t *st = arc->state;
    if (!arc->limits.peek && st && !st->walked) {      /* walked once, at the first extraction */
        if ((e = zf_walk(arc->alloc, src, &st->f, &st->n))) return e;
        st->walked = true;
    }
    if (!arc->limits.peek && st && st->f) {
        fr = fa_alloc(arc->alloc, st->n * sizeof *fr);  /* the reader owns its copy */
        if (!fr) return FULTA_ARC_ERR_NOMEM;
        memcpy(fr, st->f, st->n * sizeof *fr);
        nf = st->n;
    }
    if (fr) {                                           /* several frames: frame by frame */
        if ((e = zf_make(arc->alloc, src, fr, nf, &arc->limits, &d))) return e;
        arc->limits.damage = &arc->damage;              /* the frames' output is the entry */
    } else {
        if ((e = fa_stream_range(arc->alloc, &range, 0, src->size, &s))) return e;
        if ((e = fa_dec_zstd(s, UINT64_MAX, &arc->limits, &d))) return e;   /* the decoder owns `s` */
    }
    e = fa_pump(d, UINT64_MAX, false, 0, sink, arc, true);   /* zstd checks its own checksum */
    fa_stream_destroy(d);
    arc->limits.damage = NULL;
    return e;
}

const fa_format_ops_t fa_zstd_ops = {
    .format = FULTA_ARC_FORMAT_ZSTD,
    .probe = zstd_probe,
    .open = zstd_open,
    .extract = zstd_extract,
    .close = zstd_close,
};
