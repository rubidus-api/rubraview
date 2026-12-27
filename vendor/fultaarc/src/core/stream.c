/* SPDX-License-Identifier: MIT */
/* stream.c - FultaArc: the forward-only read API (fulta_arc_stream_*), for input that can only be read in order: a
 * pipe, a socket, a download. MIT.
 *
 * The input is read once, front to back, through the caller's fulta_arc_reader_t. A stream wrapper at its start
 * (gzip, bzip2, xz, zstd, lzip, compress) is decoded on the way; what comes out is a tar (its members are the entries,
 * listed and decoded one at a time by the parser the indexed reader uses, src/tar/tar.c) or, for a wrapper around
 * anything else, one entry of the decoded bytes. Memory does not grow with the archive: the decoder's window, one
 * read buffer, the current entry.
 *
 * The entries, the options, the allocator, the limits and the budget live in an archive object of the indexed API
 * embedded here (`arc`), so names are sanitized, limits counted and callbacks made the same way as for
 * fulta_arc_open. See docs/plans/active/2026-11-26-streaming-read.md. */
#include "internal.h"

#include "../tar/tar.h"

typedef enum { K_TAR = 1, K_RAW } kind_t;

/* the caller's reader as a stream */
typedef struct user_stream { fa_stream_t base; fulta_arc_reader_t r; } user_stream_t;

struct fulta_arc_stream {
    fulta_arc_t arc;               /* allocator, options, limits, budget, password; the current entry (count <= 1) */
    fa_stream_t *payload;          /* the decoded bytes: a pushback stream over the wrapper's decoder or the input */
    kind_t kind;
    fulta_arc_format_t format;     /* TAR, or the wrapper's format for a single decoded entry */
    fa_tar_parser_t tar;
    bool have;                     /* a current entry */
    bool raw_listed;               /* K_RAW: its one entry was handed out */
    char *raw_name;                /* K_RAW: the gzip FNAME, if any */
    int64_t raw_mtime;
    const char *link;              /* the current symlink's target, given as its data */
    size_t link_left;
    bool busy, ended;
    fulta_arc_err_t err;           /* sticky: after a decode error the stream cannot go on */
    fulta_arc_source_t file;       /* fulta_arc_stream_open_file: the file, read in order */
    uint64_t file_pos;
    bool own_file;
    /* the current entry, for fulta_arc_stream_damage */
    fulta_arc_err_t dmg;           /* its first damage, 0: none */
    uint64_t dmg_out;              /* bytes given of it */
    bool dmg_end;                  /* it was read to its end with no error */
    bool dmg_any;                  /* an entry was handed out: the report describes the last one */
    bool wrapped;                  /* a compression wrapper, checked only at its end (after the last tar entry) */
};

static fulta_arc_err_t user_read(fa_stream_t *st, void *buf, size_t n, size_t *got) {
    user_stream_t *u = (user_stream_t *)st;
    *got = 0;
    fulta_arc_err_t e = u->r.read(u->r.ctx, buf, n, got);
    if (!e && *got > n) e = FULTA_ARC_ERR_INVALID_ARG;      /* a reader that claims more than it was given room for */
    if (e) *got = 0;
    return e;
}

/* up to n bytes, fewer only at the end */
fulta_arc_err_t fa_stream_fill(fa_stream_t *s, uint8_t *buf, size_t n, size_t *got) {
    *got = 0;
    while (*got < n) {
        size_t g = 0;
        fulta_arc_err_t e = s->read(s, buf + *got, n - *got, &g);
        if (e) return e;
        if (!g) break;
        *got += g;
    }
    return FULTA_ARC_OK;
}

/* the tar parser's input: the payload, in order (pos is the parser's own count) */
static fulta_arc_err_t pay_read(void *ctx, uint64_t pos, void *buf, size_t n, size_t *got) {
    (void)pos;
    return fa_stream_fill(((fulta_arc_stream_t *)ctx)->payload, buf, n, got);
}
static fulta_arc_err_t pay_skip(void *ctx, uint64_t pos, uint64_t n) {
    (void)pos;
    fulta_arc_stream_t *s = ctx;
    while (n) {                                           /* decoded and dropped, polling cancel on the way */
        if (fa_cancelled(&s->arc)) return FULTA_ARC_ERR_CANCELLED;
        uint8_t tmp[16384];
        size_t want = n < sizeof tmp ? (size_t)n : sizeof tmp, got = 0;
        fulta_arc_err_t e = s->payload->read(s->payload, tmp, want, &got);
        if (e) return e;
        if (!got) return FULTA_ARC_ERR_TRUNCATED;
        n -= got;
    }
    return FULTA_ARC_OK;
}

/* the file of fulta_arc_stream_open_file, in order */
static fulta_arc_err_t file_read(void *ctx, void *buf, size_t n, size_t *got) {
    fulta_arc_stream_t *s = ctx;
    *got = 0;
    if (s->file_pos >= s->file.size) return FULTA_ARC_OK;
    if (s->file.size - s->file_pos < n) n = (size_t)(s->file.size - s->file_pos);
    fulta_arc_err_t e = s->file.read_at(s->file.ctx, s->file_pos, buf, n, got);
    if (!e) s->file_pos += *got;
    return e;
}

static void stream_free(fulta_arc_stream_t *s) {
    fa_stream_destroy(s->payload);
    if (s->kind == K_TAR) fa_tar_parser_free(&s->tar);
    proven_allocator_t a = s->arc.alloc;
    fa_release(a, s->raw_name);
    fa_arc_shell_free(&s->arc);
    if (s->own_file && s->file.close) s->file.close(s->file.ctx);
    fa_release(a, s);
}

fulta_arc_err_t fa_unwrap_forward(fa_stream_t *in, const fa_limits_t *lim, fulta_arc_format_t *format, char **gz_name,
                                  int64_t *gz_mtime, fa_stream_t **dec) {
    uint8_t h[64];                                       /* zstd: skippable frames may come first */
    size_t n = 0;
    *format = FULTA_ARC_FORMAT_UNKNOWN;
    if (gz_name) *gz_name = NULL;
    if (gz_mtime) *gz_mtime = 0;
    fulta_arc_err_t e = fa_stream_fill(in, h, sizeof h, &n);
    if (!e) e = fa_stream_unread(in, fa_bytes(h, n));
    if (e) { fa_stream_destroy(in); return e; }
    if (n >= 3 && h[0] == 0x1F && h[1] == 0x8B && h[2] == 8) {
        char *nm = NULL;
        int64_t mt = 0;
        *format = FULTA_ARC_FORMAT_GZIP;
        e = fa_gzip_forward(in, &nm, &mt, dec);
        if (gz_name) *gz_name = nm;
        else fa_release(in->alloc, nm);
        if (gz_mtime) *gz_mtime = mt;
        return e;
    }
    if (n >= 4 && h[0] == 'B' && h[1] == 'Z' && h[2] == 'h' && h[3] >= '1' && h[3] <= '9') {
        *format = FULTA_ARC_FORMAT_BZIP2;
        return fa_dec_bzip2(in, UINT64_MAX, lim, dec);
    }
    if (n >= 6 && memcmp(h, "\xFD" "7zXZ\0", 6) == 0) {
        *format = FULTA_ARC_FORMAT_XZ;
        return fa_dec_xz_forward(in, lim, dec);
    }
    if (fa_zstd_detect(h, n)) {                           /* a frame, or skippable frames before one (pzstd) */
        *format = FULTA_ARC_FORMAT_ZSTD;
        return fa_dec_zstd(in, UINT64_MAX, lim, dec);
    }
    if (n >= 5 && memcmp(h, "LZIP\1", 5) == 0) {
        *format = FULTA_ARC_FORMAT_LZIP;
        return fa_lzip_forward(in, lim, dec);
    }
    if (n >= 2 && h[0] == 0x1F && h[1] == 0x9D) {
        *format = FULTA_ARC_FORMAT_COMPRESS;
        return fa_dec_compress(in, dec);
    }
    *dec = in;
    return FULTA_ARC_OK;
}

static fulta_arc_err_t stream_open(const fulta_arc_reader_t *in, const fulta_arc_options_t *options,
                                   fulta_arc_stream_t **out, const fulta_arc_source_t *file) {
    proven_allocator_t a;
    fulta_arc_stream_t *s = NULL;
    fulta_arc_err_t e = fa_allocator_pick(options ? &options->allocator : NULL, &a) ? FULTA_ARC_ERR_INVALID_ARG
                      : (s = fa_zalloc(a, 1, sizeof *s)) ? FULTA_ARC_OK : FULTA_ARC_ERR_NOMEM;
    if (e) {                                              /* the file is ours to close until `s` holds it */
        if (file && file->close) file->close(file->ctx);
        return e;
    }
    s->arc.alloc = a;
    if (file) { s->file = *file; s->own_file = true; }
    if ((e = fa_arc_setup(&s->arc, options))) { stream_free(s); return e; }
    a = s->arc.alloc;                                     /* re-bridged into s->arc.opt.allocator */
    s->arc.format = FULTA_ARC_FORMAT_TAR;

    user_stream_t *u = fa_stream_new(a, sizeof *u, user_read, fa_stream_release);
    if (!u) { stream_free(s); return FULTA_ARC_ERR_NOMEM; }
    u->r = *in;
    if (file) u->r = (fulta_arc_reader_t){.ctx = s, .read = file_read};
    fa_stream_t *pb = NULL, *dec = NULL;
    if ((e = fa_stream_pushback(&u->base, &pb)) ||
        (e = fa_unwrap_forward(pb, &s->arc.limits, &s->format, &s->raw_name, &s->raw_mtime, &dec)) ||
        (e = fa_stream_pushback(dec, &s->payload))) {
        stream_free(s);
        return e;
    }
    bool wrapped = s->format != FULTA_ARC_FORMAT_UNKNOWN;
    s->wrapped = wrapped;

    /* what the payload is: a tar (its first block checksums), else one entry when it was wrapped */
    uint8_t h[512];
    size_t n = 0;
    if ((e = fa_stream_fill(s->payload, h, sizeof h, &n)) || (e = fa_stream_unread(s->payload, fa_bytes(h, n)))) {
        stream_free(s);
        return e;
    }
    if (fa_tar_detect(h, n)) {
        s->kind = K_TAR;
        s->format = FULTA_ARC_FORMAT_TAR;
        fa_tar_in_t tin = {.ctx = s, .read = pay_read, .skip = pay_skip, .size = UINT64_MAX};
        fa_tar_parser_init(&s->tar, a, &tin);
    } else if (wrapped) {
        s->kind = K_RAW;
        s->arc.format = s->format;
    } else {
        /* not a format this API reads: say whether the indexed API would (UNSUPPORTED) or nothing does */
        fulta_arc_format_t f = fa_probe_format(h, n < 64 ? n : 64);
        stream_free(s);
        return f != FULTA_ARC_FORMAT_UNKNOWN ? FULTA_ARC_ERR_UNSUPPORTED : FULTA_ARC_ERR_NOT_ARCHIVE;
    }
    *out = s;
    return FULTA_ARC_OK;
}

fulta_arc_err_t fulta_arc_stream_open(const fulta_arc_reader_t *in, const fulta_arc_options_t *options,
                                      fulta_arc_stream_t **out) {
    if (out) *out = NULL;
    if (!out || !in || !in->read) return FULTA_ARC_ERR_INVALID_ARG;
    return stream_open(in, options, out, NULL);
}

fulta_arc_err_t fulta_arc_stream_open_file(const char *path, const fulta_arc_options_t *options,
                                           fulta_arc_stream_t **out) {
    if (out) *out = NULL;
    if (!out || !path) return FULTA_ARC_ERR_INVALID_ARG;
    fulta_arc_source_t src;
    fulta_arc_err_t e = fulta_arc_source_file(path, &src);
    if (e) return e;
    fulta_arc_reader_t none = {0};
    return stream_open(&none, options, out, &src);        /* closes the file on failure */
}

fulta_arc_format_t fulta_arc_stream_format(const fulta_arc_stream_t *s) {
    return s ? s->format : FULTA_ARC_FORMAT_UNKNOWN;
}

/* Read the payload to its end, so the wrapper checks what follows it (a gzip or lzip trailer, xz's index). */
static fulta_arc_err_t drain(fulta_arc_stream_t *s) {
    uint8_t tmp[16384];
    for (;;) {
        if (fa_cancelled(&s->arc)) return FULTA_ARC_ERR_CANCELLED;
        size_t got = 0;
        fulta_arc_err_t e = s->payload->read(s->payload, tmp, sizeof tmp, &got);
        if (e || !got) return e;
    }
}

static fulta_arc_err_t fail(fulta_arc_stream_t *s, fulta_arc_err_t e) {
    if (e != FULTA_ARC_ERR_CANCELLED) s->err = e;         /* a cancel leaves the stream where it was */
    return e;
}

fulta_arc_err_t fulta_arc_stream_next(fulta_arc_stream_t *s, const fulta_arc_entry_t **entry) {
    if (entry) *entry = NULL;
    if (!s || !entry || s->busy) return FULTA_ARC_ERR_INVALID_ARG;
    if (s->err) return s->err;
    if (s->ended) return FULTA_ARC_END;
    s->busy = true;
    fa_free_entries(&s->arc);
    s->have = false;
    s->link = NULL;
    s->link_left = 0;
    fa_budget_arm(&s->arc.budget);
    fulta_arc_err_t e = FULTA_ARC_OK;
    fa_entry_t *en = NULL;
    if (s->kind == K_TAR) {
        e = fa_tar_next(&s->tar);
        if (e == FULTA_ARC_OK) {
            en = fa_tar_add_entry(&s->arc, &s->tar.m);
            if (!en) e = FULTA_ARC_ERR_NOMEM;
            else if (s->tar.m.type == '2' && !s->tar.m.is_dir && s->tar.m.link) {
                s->link = s->tar.m.link;
                s->link_left = strlen(s->link);
            }
        }
    } else if (s->raw_listed) {
        e = FA_TAR_END;
    } else {
        s->raw_listed = true;
        char *derived = NULL;
        const char *name = s->raw_name;
        const char *method = "";
        switch (s->format) {
        case FULTA_ARC_FORMAT_GZIP: method = "gzip"; if (!name) name = derived = fa_gzip_derive_name(s->arc.alloc, s->arc.name); break;
        case FULTA_ARC_FORMAT_BZIP2: method = "BZip2"; name = derived = fa_bzip2_derive_name(s->arc.alloc, s->arc.name); break;
        case FULTA_ARC_FORMAT_XZ: method = "xz"; name = derived = fa_xz_derive_name(s->arc.alloc, s->arc.name); break;
        case FULTA_ARC_FORMAT_ZSTD: method = "zstd"; name = derived = fa_zstd_derive_name(s->arc.alloc, s->arc.name); break;
        case FULTA_ARC_FORMAT_LZIP: method = "lzma"; name = derived = fa_lzip_derive_name(s->arc.alloc, s->arc.name); break;
        default: method = "compress"; name = derived = fa_compress_derive_name(s->arc.alloc, s->arc.name); break;
        }
        if (!name) e = FULTA_ARC_ERR_NOMEM;
        else {
            en = fa_add_entry(&s->arc, fa_bytes(name, strlen(name)), name, method);
            if (!en) e = FULTA_ARC_ERR_NOMEM;
            else {
                en->pub.flags |= FULTA_ARC_ENTRY_UNKNOWN_SIZE;   /* known only once it is decoded */
                if (s->raw_mtime) { en->pub.mtime = s->raw_mtime; en->pub.flags |= FULTA_ARC_ENTRY_HAS_MTIME; }
            }
        }
        fa_release(s->arc.alloc, derived);
    }
    if (e == FA_TAR_END) {
        e = drain(s);                                     /* the wrapper's own checks at its end */
        if (!e) { s->ended = true; s->busy = false; return FULTA_ARC_END; }
        if (fa_is_damage(e) && !s->dmg) s->dmg = e;      /* the wrapper covered the last entry too */
    }
    s->busy = false;
    if (e) return fail(s, e);
    s->have = true;
    s->dmg = FULTA_ARC_OK;
    s->dmg_out = 0;
    s->dmg_end = false;
    s->dmg_any = true;
    s->arc.progress_done = 0;
    s->arc.progress_total = (en->pub.flags & FULTA_ARC_ENTRY_UNKNOWN_SIZE) ? 0 : en->pub.size;
    *entry = &en->pub;
    return FULTA_ARC_OK;
}

static fulta_arc_err_t read_core(fulta_arc_stream_t *s, void *buf, size_t n, size_t *got) {
    *got = 0;
    if (s->err) return s->err;
    if (!s->have) return FULTA_ARC_ERR_INVALID_ARG;      /* before the first entry, or after the last */
    if (!n) return FULTA_ARC_OK;
    if (fa_cancelled(&s->arc)) return FULTA_ARC_ERR_CANCELLED;
    const fulta_arc_entry_t *en = &s->arc.entries[0].pub;
    if (en->flags & FULTA_ARC_ENTRY_DIR) return FULTA_ARC_OK;
    fulta_arc_err_t e = FULTA_ARC_OK;
    if (s->link) {                                        /* a symlink: its target is the data */
        size_t k = s->link_left < n ? s->link_left : n;
        memcpy(buf, s->link + (strlen(s->link) - s->link_left), k);
        s->link_left -= k;
        *got = k;
    } else if (s->kind == K_TAR) {
        e = fa_tar_data(&s->tar, buf, n, got);
    } else {
        e = s->payload->read(s->payload, buf, n, got);
    }
    if (e) {
        *got = 0;
        fail(s, e);
        if (fa_is_damage(e) && !s->dmg) s->dmg = e;
        if (fa_is_damage(e) && s->arc.opt.keep_damaged) return FULTA_ARC_DAMAGED;
        return e;
    }
    s->dmg_out += *got;
    if (!*got) s->dmg_end = true;
    fa_progress(&s->arc, *got);
    return FULTA_ARC_OK;
}

fulta_arc_err_t fulta_arc_stream_damage(const fulta_arc_stream_t *s, fulta_arc_damage_t *damage) {
    if (damage) *damage = (fulta_arc_damage_t){0};
    if (!s || !damage) return FULTA_ARC_ERR_INVALID_ARG;
    if (!s->dmg_any) return FULTA_ARC_ERR_INVALID_ARG;   /* before the first entry */
    damage->error = s->dmg;
    damage->delivered = s->dmg_out;
    /* a tar entry in a wrapper is checked only when the wrapper ends: after fulta_arc_stream_next gave END */
    bool checked = s->dmg_end && !s->dmg && (s->kind != K_TAR || !s->wrapped || s->ended);
    damage->verified = checked ? s->dmg_out : 0;
    return FULTA_ARC_OK;
}

fulta_arc_err_t fulta_arc_stream_read(fulta_arc_stream_t *s, void *buf, size_t n, size_t *got) {
    if (got) *got = 0;
    if (!s || !got || (n && !buf) || s->busy) return FULTA_ARC_ERR_INVALID_ARG;
    s->busy = true;
    fulta_arc_err_t e = read_core(s, buf, n, got);
    s->busy = false;
    return e;
}

fulta_arc_err_t fulta_arc_stream_extract(fulta_arc_stream_t *s, const fulta_arc_sink_t *sink) {
    if (!s || !sink || !sink->write || s->busy) return FULTA_ARC_ERR_INVALID_ARG;
    if (s->err) return s->err;
    if (!s->have) return FULTA_ARC_ERR_INVALID_ARG;
    uint8_t *buf = fa_alloc(s->arc.alloc, 65536);
    if (!buf) return FULTA_ARC_ERR_NOMEM;
    s->busy = true;                                       /* the sink may not call back into this stream */
    fulta_arc_err_t e;
    for (;;) {
        size_t got = 0;
        e = read_core(s, buf, 65536, &got);
        if (e || !got) break;
        if ((e = sink->write(sink->ctx, buf, got))) break;   /* the sink's error, as it is */
    }
    s->busy = false;
    fa_release(s->arc.alloc, buf);
    return e;
}

void fulta_arc_stream_close(fulta_arc_stream_t *s) {
    if (s) stream_free(s);
}
