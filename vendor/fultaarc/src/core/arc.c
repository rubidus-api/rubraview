/* SPDX-License-Identifier: MIT */
/* arc.c - FultaArc: opening an archive (format detection), entries, volumes, passwords, extraction. MIT. */
#include "internal.h"

#include <stdlib.h>

/* The formats FultaArc ships. ALZ and EGG (with AZO, EGG's own method) were held out until the
 * fultaarc-cleanroom-alzegg clean room delivered; that work is now integrated (ALZ from the clean room's black-box
 * reader, EGG/AZO from the project readers corrected per its reader-notes). RAR 1.4 / 1.5 archives are read by the
 * fultaarc-cleanroom-rar15 room's reader (fa_rar15_ops, D-029), which hands every other RAR archive to fa_rar_ops. */
static const fa_format_ops_t *const FORMATS[] = {
    &fa_rar15_ops, &fa_rar_ops, &fa_7z_ops, &fa_zip_ops, &fa_alz_ops, &fa_egg_ops,
    &fa_gzip_ops, &fa_bzip2_ops, &fa_xz_ops, &fa_zstd_ops, &fa_compress_ops, &fa_lzip_ops,
    &fa_ar_ops, &fa_cpio_ops, &fa_udf_ops, &fa_iso_ops, &fa_cab_ops, &fa_tar_ops,
    &fa_lha_ops,   /* last: its offset-0 rule is a pattern and its self-extractor search scans 1 MiB (src/lha/lha.c) */
};

const char *fulta_arc_format_name(fulta_arc_format_t f) {
    switch (f) {
    case FULTA_ARC_FORMAT_ZIP: return "ZIP";
    case FULTA_ARC_FORMAT_7Z: return "7z";
    case FULTA_ARC_FORMAT_RAR: return "RAR";
    case FULTA_ARC_FORMAT_ALZ: return "ALZ";
    case FULTA_ARC_FORMAT_EGG: return "EGG";
    case FULTA_ARC_FORMAT_GZIP: return "gzip";
    case FULTA_ARC_FORMAT_BZIP2: return "bzip2";
    case FULTA_ARC_FORMAT_XZ: return "xz";
    case FULTA_ARC_FORMAT_ZSTD: return "zstd";
    case FULTA_ARC_FORMAT_TAR: return "tar";
    case FULTA_ARC_FORMAT_COMPRESS: return "compress";
    case FULTA_ARC_FORMAT_LZIP: return "lzip";
    case FULTA_ARC_FORMAT_AR: return "ar";
    case FULTA_ARC_FORMAT_CPIO: return "cpio";
    case FULTA_ARC_FORMAT_ISO: return "ISO 9660";
    case FULTA_ARC_FORMAT_CAB: return "CAB";
    case FULTA_ARC_FORMAT_UDF: return "UDF";
    case FULTA_ARC_FORMAT_LHA: return "LHA";
    default: return "unknown";
    }
}

const char *fulta_arc_strerror(fulta_arc_err_t e) {
    switch (e) {
    case FULTA_ARC_OK: return "ok";
    case FULTA_ARC_ERR_NOMEM: return "out of memory";
    case FULTA_ARC_ERR_INVALID_ARG: return "invalid argument";
    case FULTA_ARC_ERR_IO: return "input/output error";
    case FULTA_ARC_ERR_NOT_ARCHIVE: return "not a supported archive";
    case FULTA_ARC_ERR_CORRUPT: return "archive is damaged";
    case FULTA_ARC_ERR_TRUNCATED: return "archive is cut short";
    case FULTA_ARC_ERR_UNSUPPORTED: return "not supported";
    case FULTA_ARC_ERR_PASSWORD_NEEDED: return "password needed";
    case FULTA_ARC_ERR_PASSWORD_WRONG: return "wrong password";
    case FULTA_ARC_ERR_CHECKSUM: return "checksum mismatch";
    case FULTA_ARC_ERR_VOLUME_MISSING: return "a volume is missing";
    case FULTA_ARC_ERR_LIMIT: return "a limit was exceeded";
    case FULTA_ARC_ERR_CANCELLED: return "cancelled";
    case FULTA_ARC_ERR_BAD_NAME: return "name may not be stored";
    case FULTA_ARC_ERR_EXISTS: return "file exists";
    case FULTA_ARC_DAMAGED: return "output damaged";
    case FULTA_ARC_END: return "no more entries";
    default: return "error";
    }
}

void fa_free_entries(fulta_arc_t *arc) {
    for (size_t i = 0; i < arc->count; i++) {
        fa_release(arc->alloc, arc->entries[i].name_owned);
        fa_release(arc->alloc, arc->entries[i].raw_owned);
        fa_release(arc->alloc, arc->entries[i].method_owned);
    }
    arc->count = 0;
}

/* Close and release volumes `from` .. nvolumes-1. */
static void drop_volumes(fulta_arc_t *arc, size_t from) {
    while (arc->nvolumes > from) {
        fulta_arc_source_t *v = arc->volumes[--arc->nvolumes];
        if (v->close) v->close(v->ctx);
        fa_release(arc->alloc, v);
    }
}

static void free_all(fulta_arc_t *arc) {
    proven_allocator_t a = arc->alloc;           /* the archive itself lives in it too */
    if (arc->ops && arc->ops->close) arc->ops->close(arc);
    fa_free_entries(arc);
    fa_release(a, arc->entries);
    drop_volumes(arc, 0);
    fa_release(a, arc->volumes);
    fa_release(a, arc->name);
    if (arc->password) {
        proven_mem_wipe((proven_mem_mut_t){.ptr = (proven_byte_t *)arc->password, .size = strlen(arc->password)});
        fa_release(a, arc->password);
    }
    fa_release(a, arc);
}

/* ---- transparent unwrap (reprobe): a gzip/bzip2/xz/zstd stream wrapping a container -----------------------------
 * When a single-entry wrapper decompresses to a known container (tar, ...), the archive is re-opened on the
 * decompressed bytes so its members list directly (so `tar.gz` lists the tar's files). A payload up to
 * FA_REPROBE_CAP (or options.max_memory, when smaller) is held in memory; a larger one is opened on a source that
 * decodes it again instead (src/core/redecode.c): listed in one pass, extracted in order in one more, its entries
 * marked SOLID. See D-020, D-051. */

#define FA_REPROBE_CAP       (UINT64_C(64) << 20)  /* 64 MiB: the payload held in memory; past it, decode again */
#define FA_REPROBE_MAX_DEPTH 6                      /* nested-wrapper guard */

static bool is_wrapper(fulta_arc_format_t f) {
    return f == FULTA_ARC_FORMAT_GZIP || f == FULTA_ARC_FORMAT_BZIP2 ||
           f == FULTA_ARC_FORMAT_XZ   || f == FULTA_ARC_FORMAT_ZSTD ||
           f == FULTA_ARC_FORMAT_COMPRESS || f == FULTA_ARC_FORMAT_LZIP;
}

/* The closed list of containers the reprobe promotes to, each paired with the prefix-detector that must agree with
 * it. Adding a container that unwraps through a wrapper is one row here (plus its fa_*_detect). */
static const struct reprobe_container {
    bool (*detect)(const uint8_t *h, size_t n);
    fulta_arc_format_t format;
} REPROBE_CONTAINERS[] = {
    { fa_tar_detect, FULTA_ARC_FORMAT_TAR },
};


/* peek sink: capture up to one 512-byte block of the decompressed stream, then stop (FA_SINK_STOP). */
typedef struct { uint8_t buf[512]; size_t n; } peek_sink_t;
static fulta_arc_err_t peek_write(void *ctx, const void *d, size_t n) {
    peek_sink_t *p = ctx;
    size_t take = sizeof p->buf - p->n;
    if (take > n) take = n;
    memcpy(p->buf + p->n, d, take);
    p->n += take;
    return p->n >= sizeof p->buf ? (fulta_arc_err_t)FA_SINK_STOP : FULTA_ARC_OK;
}

static fulta_arc_err_t open_core(const fulta_arc_source_t *source, const fulta_arc_options_t *options,
                                 fulta_arc_t **out, int depth, const fa_format_ops_t *only);

/* The payload is a container: open it as `ops` on a source that holds its decoded bytes up to the bound and decodes
 * them again past it. The wrapper's source is handed over only when that worked; on any failure the wrapper is kept
 * (*out stays arc). */
static void reprobe_redecode(fulta_arc_t *arc, const fulta_arc_options_t *options, fulta_arc_t **out, int depth,
                             fulta_arc_format_t container) {
    const fa_format_ops_t *ops = NULL;
    if (container == FULTA_ARC_FORMAT_TAR) ops = &fa_tar_ops;
    if (!ops) return;
    uint64_t keep = FA_REPROBE_CAP;          /* held in memory up to the bound: max_memory when it is smaller */
    if (arc->opt.max_memory && arc->opt.max_memory < keep) keep = arc->opt.max_memory;
    fulta_arc_source_t vs;
    if (fa_source_redecode(arc->volumes[0], options, keep, &vs)) return;
    fulta_arc_options_t io = options ? *options : (fulta_arc_options_t){0};
    io.name = arc->entries[0].pub.name;
    io.volume = NULL;
    io.volume_ctx = NULL;
    fulta_arc_t *inner = NULL;
    if (open_core(&vs, &io, &inner, depth + 1, ops)) return;   /* closed vs; the wrapper's source untouched */
    uint64_t total;
    bool kept;
    if (fa_redecode_finish(inner->volumes[0], &total, &kept)) {   /* the wrapper's own check failed at its end */
        fulta_arc_close(inner);
        return;
    }
    inner->volumes[0]->size = total;
    for (size_t i = 0; i < inner->count && !kept; i++) {      /* decoded again: an entry needs the ones before it */
        inner->entries[i].pub.flags |= FULTA_ARC_ENTRY_SOLID;
        inner->entries[i].pub.solid_group = 0;
    }
    fa_redecode_own(inner->volumes[0]);                         /* the compressed source is the inner archive's now */
    arc->volumes[0]->close = NULL;
    fulta_arc_close(arc);
    *out = inner;
}

/* If `arc` is a single-entry wrapper whose payload is a known container, re-open on the decompressed bytes and hand
 * that inner archive back. Otherwise leave `arc`. Never fails the open: on any trouble the wrapper is kept. */
static fulta_arc_err_t reprobe(fulta_arc_t *arc, const fulta_arc_options_t *options, fulta_arc_t **out, int depth) {
    *out = arc;
    /* count != 1: a wrapper reader lists one entry (gzip its first member, lzip every member as one entry; T010–T013);
     * one that ever lists several must not be promoted (promotion drops all but the payload). */
    if (depth >= FA_REPROBE_MAX_DEPTH || !is_wrapper(arc->format) || arc->count != 1) return FULTA_ARC_OK;
    if (arc->entries[0].pub.flags & (FULTA_ARC_ENTRY_DIR | FULTA_ARC_ENTRY_UNSUPPORTED)) return FULTA_ARC_OK;

    /* peek the first block; bail cheaply unless it looks like a container we promote to */
    peek_sink_t pk = {0};
    fulta_arc_sink_t psink = { &pk, peek_write };
    unsigned threads = arc->limits.threads;   /* 512 bytes: on this thread, not blocks read ahead (RFC-0005) */
    arc->limits.threads = 0;
    arc->limits.peek = true;                  /* and by the cheapest route: no index walk, no whole part */
    fulta_arc_err_t pe = fulta_arc_extract(arc, 0, &psink);
    arc->limits.peek = false;
    arc->limits.threads = threads;
    if (pe && pe != (fulta_arc_err_t)FA_SINK_STOP) return FULTA_ARC_OK;   /* decode failed: keep the wrapper */
    fulta_arc_format_t container = FULTA_ARC_FORMAT_UNKNOWN;
    for (size_t i = 0; i < sizeof REPROBE_CONTAINERS / sizeof *REPROBE_CONTAINERS; i++)
        if (REPROBE_CONTAINERS[i].detect(pk.buf, pk.n)) { container = REPROBE_CONTAINERS[i].format; break; }
    if (container == FULTA_ARC_FORMAT_UNKNOWN) return FULTA_ARC_OK;

    /* a container: open it on a source that holds its decoded bytes while they fit the bound, else decodes again */
    reprobe_redecode(arc, options, out, depth, container);
    return FULTA_ARC_OK;                  /* *out: the container, or the wrapper kept */
}

fulta_arc_err_t fulta_arc_open(const fulta_arc_source_t *source, const fulta_arc_options_t *options, fulta_arc_t **out) {
    return open_core(source, options, out, 0, NULL);
}

/* `only`: open as that format, without detection or reprobe (the redecode path, which knows it is a tar) */
static fulta_arc_err_t open_core(const fulta_arc_source_t *source, const fulta_arc_options_t *options,
                                 fulta_arc_t **out, int depth, const fa_format_ops_t *only) {
    if (out) *out = NULL;
    if (!out || !source || !source->read_at) {   /* the source is the archive's also on this failure (arc.h) */
        if (source && source->close) source->close(source->ctx);
        return FULTA_ARC_ERR_INVALID_ARG;
    }
    proven_allocator_t a;                        /* the caller's allocator (all three functions) or proven's heap */
    if (fa_allocator_pick(options ? &options->allocator : NULL, &a)) {
        if (source->close) source->close(source->ctx);
        return FULTA_ARC_ERR_INVALID_ARG;
    }
    fulta_arc_t *arc = fa_zalloc(a, 1, sizeof *arc);
    if (!arc) {
        if (source->close) source->close(source->ctx);
        return FULTA_ARC_ERR_NOMEM;
    }
    arc->alloc = a;
    fulta_arc_err_t e;
    arc->volumes = fa_zalloc(a, 4, sizeof *arc->volumes);
    fulta_arc_source_t *first = fa_alloc(a, sizeof *first);
    if (!arc->volumes || !first) {
        fa_release(a, arc->volumes);
        fa_release(a, first);
        fa_release(a, arc);
        if (source->close) source->close(source->ctx);
        return FULTA_ARC_ERR_NOMEM;
    }
    *first = *source;
    arc->capvolumes = 4;
    arc->volumes[0] = first;
    arc->nvolumes = 1;
    if ((e = fa_arc_setup(arc, options))) { free_all(arc); return e; }

    if (only) {
        arc->ops = only;
        arc->format = only->format;
        if ((e = only->open(arc, 0))) { free_all(arc); return e; }
        *out = arc;
        return FULTA_ARC_OK;
    }
    /* detection: the head of the file; SFX stubs are searched by the readers that support them */
    uint8_t head[64] = {0};
    size_t n = 0;
    e = source->read_at(source->ctx, 0, head, sizeof head, &n);
    if (e) { free_all(arc); return e; }
    for (size_t i = 0; i < sizeof FORMATS / sizeof *FORMATS; i++) {
        uint64_t off = 0;
        if (FORMATS[i]->probe && FORMATS[i]->probe(head, n, &off)) {
            arc->ops = FORMATS[i];
            arc->format = FORMATS[i]->format;
            e = arc->ops->open(arc, off);
            if (e) { free_all(arc); return e; }
            return reprobe(arc, options, out, depth);
        }
    }
    /* no signature at the start: let each reader search further (SFX stubs, appended archives) */
    for (size_t i = 0; i < sizeof FORMATS / sizeof *FORMATS; i++) {
        arc->ops = FORMATS[i];
        arc->format = FORMATS[i]->format;
        e = arc->ops->open(arc, UINT64_MAX);    /* UINT64_MAX: search for the signature */
        if (!e) return reprobe(arc, options, out, depth);
        if (arc->ops->close) arc->ops->close(arc);
        arc->state = NULL;
        fa_free_entries(arc);
        drop_volumes(arc, 1);                   /* the volumes it opened were found by its own naming: the next
                                                   reader asks for its own (fa_volume would hand these back) */
        if (e != FULTA_ARC_ERR_NOT_ARCHIVE) { arc->ops = NULL; free_all(arc); return e; }
    }
    arc->ops = NULL;
    free_all(arc);
    return FULTA_ARC_ERR_NOT_ARCHIVE;
}

fulta_arc_err_t fa_arc_setup(fulta_arc_t *arc, const fulta_arc_options_t *options) {
    proven_allocator_t a = arc->alloc;
    if (options) arc->opt = *options;
    arc->opt.name = NULL;
    if (options && options->name) {
        arc->name = fa_strdup_view(a, proven_u8str_view_from_cstr(options->name));
        if (!arc->name) return FULTA_ARC_ERR_NOMEM;
        arc->opt.name = arc->name;
    }
    arc->limits.max_dictionary = arc->opt.max_dictionary ? arc->opt.max_dictionary : (UINT64_C(1) << 30);
    arc->limits.cancel = arc->opt.cancel;
    arc->limits.cancel_ctx = arc->opt.cancel_ctx;
    arc->limits.threads = arc->opt.threads;
    arc->limits.executor = arc->opt.executor;
    arc->keep = arc->opt.keep_damaged;
    arc->limits.lenient = arc->keep;
    arc->limits.par_cap = arc->opt.max_memory ? arc->opt.max_memory : FA_PAR_DEFAULT_CAP;
    if (fa_allocator_pick(&arc->opt.allocator, &a)) return FULTA_ARC_ERR_INVALID_ARG;
    arc->alloc = a;                              /* re-bridged: the bridge points into arc->opt.allocator, which lives
                                                    as long as the archive (the caller's copy may not) */
    arc->limits.alloc = a;
    arc->budget = (fa_budget_t){ .backing = a, .limit = arc->opt.max_memory };
    arc->limits.budget = &arc->budget;
    return FULTA_ARC_OK;
}

void fa_arc_shell_free(fulta_arc_t *arc) {
    proven_allocator_t a = arc->alloc;
    fa_free_entries(arc);
    fa_release(a, arc->entries);
    arc->entries = NULL;
    arc->cap = 0;
    fa_release(a, arc->name);
    arc->name = NULL;
    if (arc->password) {
        proven_mem_wipe((proven_mem_mut_t){.ptr = (proven_byte_t *)arc->password, .size = strlen(arc->password)});
        fa_release(a, arc->password);
        arc->password = NULL;
    }
}

fulta_arc_format_t fa_probe_format(const uint8_t *head, size_t n) {
    for (size_t i = 0; i < sizeof FORMATS / sizeof *FORMATS; i++) {
        uint64_t off = 0;
        if (FORMATS[i]->probe && FORMATS[i]->probe(head, n, &off)) return FORMATS[i]->format;
    }
    return FULTA_ARC_FORMAT_UNKNOWN;
}

void fulta_arc_close(fulta_arc_t *arc) {
    if (arc) free_all(arc);
}

fulta_arc_format_t fulta_arc_format(const fulta_arc_t *arc) { return arc ? arc->format : FULTA_ARC_FORMAT_UNKNOWN; }
size_t fulta_arc_count(const fulta_arc_t *arc) { return arc ? arc->count : 0; }

const fulta_arc_entry_t *fulta_arc_entry(const fulta_arc_t *arc, size_t index) {
    if (!arc || index >= arc->count) return NULL;
    return &arc->entries[index].pub;
}

/* The bytes the caller's sink accepted, for fulta_arc_damage_t.delivered. A NULL write discards (fulta_arc_test). */
typedef struct count_sink { const fulta_arc_sink_t *inner; uint64_t n; } count_sink_t;

static fulta_arc_err_t count_write(void *ctx, const void *data, size_t n) {
    count_sink_t *c = ctx;
    if (c->inner) {
        fulta_arc_err_t e = c->inner->write(c->inner->ctx, data, n);
        if (e) return e;
    }
    c->n += n;
    return FULTA_ARC_OK;
}

/* One extraction with `keep` for its damage. The mode lasts for this call only: it is put back after it. */
static fulta_arc_err_t extract_mode(fulta_arc_t *arc, size_t index, const fulta_arc_sink_t *sink, bool keep,
                                    fulta_arc_damage_t *damage, bool discard) {
    if (damage) *damage = (fulta_arc_damage_t){0};
    if (!arc || (!discard && (!sink || !sink->write))) return FULTA_ARC_ERR_INVALID_ARG;
    if (index >= arc->count) return FULTA_ARC_ERR_INVALID_ARG;
    if (arc->entries[index].pub.flags & FULTA_ARC_ENTRY_DIR) return FULTA_ARC_OK;
    /* a sink, progress, cancel or password callback that extracts from this same archive would pull its decoder
       state (a solid stream, a window) from under the running decode */
    if (arc->busy) return FULTA_ARC_ERR_INVALID_ARG;
    fa_budget_arm(&arc->budget);              /* a fresh decode: clear any sticky budget trip from a prior extract */
    arc->progress_done = 0;
    arc->progress_total = (arc->entries[index].pub.flags & FULTA_ARC_ENTRY_UNKNOWN_SIZE) ? 0 : arc->entries[index].pub.size;
    arc->keep = keep;
    arc->limits.lenient = keep;
    arc->limits.damage = NULL;
    arc->damage = (fa_damage_t){0};
    count_sink_t cs = { discard ? NULL : sink, 0 };
    fulta_arc_sink_t csink = { &cs, count_write };
    arc->busy = true;
    fulta_arc_err_t e = arc->ops->extract(arc, index, damage || discard ? &csink : sink);
    arc->busy = false;
    arc->keep = arc->opt.keep_damaged;
    arc->limits.lenient = arc->keep;
    arc->limits.damage = NULL;
    if (damage) {
        damage->delivered = cs.n;
        damage->error = e == FULTA_ARC_OK ? FULTA_ARC_OK : arc->damage.error;   /* OK: whatever a trial noted */
        if (!damage->error && fa_is_damage(e)) damage->error = e;   /* a reader that does not note its damage */
        if (!damage->error && e == FULTA_ARC_OK) damage->verified = cs.n;
        else if (damage->error) damage->verified = arc->damage.verified < cs.n ? arc->damage.verified : cs.n;
    }
    return e;
}

fulta_arc_err_t fulta_arc_extract(fulta_arc_t *arc, size_t index, const fulta_arc_sink_t *sink) {
    return extract_mode(arc, index, sink, arc ? arc->opt.keep_damaged : false, NULL, false);
}

fulta_arc_err_t fulta_arc_extract_ex(fulta_arc_t *arc, size_t index, const fulta_arc_sink_t *sink,
                                     fulta_arc_damage_mode_t mode, fulta_arc_damage_t *damage) {
    if (damage) *damage = (fulta_arc_damage_t){0};
    if (!arc) return FULTA_ARC_ERR_INVALID_ARG;
    bool keep;
    switch (mode) {
    case FULTA_ARC_DAMAGE_DEFAULT: keep = arc->opt.keep_damaged; break;
    case FULTA_ARC_DAMAGE_REFUSE: keep = false; break;
    case FULTA_ARC_DAMAGE_RECOVER: keep = true; break;
    default: return FULTA_ARC_ERR_INVALID_ARG;
    }
    return extract_mode(arc, index, sink, keep, damage, false);
}

fulta_arc_err_t fulta_arc_test(fulta_arc_t *arc, size_t index, fulta_arc_damage_t *damage) {
    fulta_arc_damage_t d;
    fulta_arc_err_t e = extract_mode(arc, index, NULL, true, &d, true);
    if (damage) *damage = d;
    return e;
}

fulta_arc_err_t fa_damage_end(fulta_arc_t *arc, fulta_arc_err_t e) {
    if (!e || !fa_is_damage(e)) return e;
    fa_damage_note(&arc->damage, e, 0);
    return arc->keep ? FULTA_ARC_DAMAGED : e;
}

fulta_arc_err_t fulta_arc_check_password(fulta_arc_t *arc, size_t index) {
    if (!arc || index >= arc->count) return FULTA_ARC_ERR_INVALID_ARG;
    if (!arc->ops->check_password) return FULTA_ARC_ERR_UNSUPPORTED;
    if (arc->busy) return FULTA_ARC_ERR_INVALID_ARG;   /* from inside a callback of this archive */
    fa_budget_arm(&arc->budget);              /* check_password decodes (7z): clear any sticky budget trip */
    arc->busy = true;
    fulta_arc_err_t e = arc->ops->check_password(arc, index);
    arc->busy = false;
    return e;
}

fulta_arc_editable_t fulta_arc_editable(const fulta_arc_t *arc) {
    if (!arc) return FULTA_ARC_EDIT_FORMAT_NOT_WRITABLE;
    /* An encrypted archive is refused outright (the owner's rule): no in-place edit, no conversion. */
    for (size_t i = 0; i < arc->count; i++)
        if (arc->entries[i].pub.flags & FULTA_ARC_ENTRY_ENCRYPTED) return FULTA_ARC_EDIT_ENCRYPTED;
    if (arc->nvolumes > 1) return FULTA_ARC_EDIT_MULTIVOLUME;
    if (arc->format != FULTA_ARC_FORMAT_ZIP && arc->format != FULTA_ARC_FORMAT_7Z)
        return FULTA_ARC_EDIT_FORMAT_NOT_WRITABLE;
    if (arc->ops->editable) return arc->ops->editable(arc);   /* 7z: solid-folder check */
    return FULTA_ARC_EDIT_OK;                                 /* ZIP */
}

/* fulta_arc_extract_alloc's buffer grows in the archive's allocator (D-038): the caller's when it gave one (it
 * releases the block itself), else proven's heap (released with fulta_arc_free). */
typedef struct mem_sink { proven_allocator_t alloc; uint8_t *data; size_t size, cap; uint64_t limit; } mem_sink_t;

static fulta_arc_err_t mem_sink_write(void *ctx, const void *data, size_t n) {
    mem_sink_t *m = ctx;
    if (n > SIZE_MAX - m->size) return FULTA_ARC_ERR_NOMEM;
    if (m->size + n > m->limit) return FULTA_ARC_ERR_LIMIT;
    if (m->size + n > m->cap) {
        size_t cap = m->cap ? m->cap : 64;
        while (cap < m->size + n) {
            if (cap > SIZE_MAX / 2) { cap = m->size + n; break; }
            cap *= 2;
        }
        uint8_t *p = fa_resize(m->alloc, m->data, m->cap, cap);
        if (!p) return FULTA_ARC_ERR_NOMEM;
        m->data = p;
        m->cap = cap;
    }
    if (n) memcpy(m->data + m->size, data, n);
    m->size += n;
    return FULTA_ARC_OK;
}

static fulta_arc_err_t extract_alloc(fulta_arc_t *arc, size_t index, size_t limit, void **out_data, size_t *out_size) {
    if (!out_data || !out_size || !arc) return FULTA_ARC_ERR_INVALID_ARG;
    *out_data = NULL;
    *out_size = 0;
    mem_sink_t m = {.alloc = arc->alloc, .limit = limit};
    fulta_arc_sink_t sink = {.ctx = &m, .write = mem_sink_write};
    fulta_arc_err_t e = fulta_arc_extract(arc, index, &sink);
    if (e && e != FULTA_ARC_DAMAGED) { fa_release(m.alloc, m.data); return e; }
    if (!m.data) {
        m.data = fa_alloc(m.alloc, 1);
        if (!m.data) return FULTA_ARC_ERR_NOMEM;
    }
    *out_data = m.data;
    *out_size = m.size;
    return e;   /* FULTA_ARC_OK, or FULTA_ARC_DAMAGED with the bytes that decoded */
}

fulta_arc_err_t fulta_arc_extract_alloc(fulta_arc_t *arc, size_t index, void **out_data, size_t *out_size) {
    return extract_alloc(arc, index, SIZE_MAX, out_data, out_size);
}

/* the sink refuses with LIMIT past the bound; a sink's error is passed back as it is, never "damaged" */
fulta_arc_err_t fulta_arc_extract_alloc_max(fulta_arc_t *arc, size_t index, size_t max_size, void **out_data,
                                            size_t *out_size) {
    return extract_alloc(arc, index, max_size, out_data, out_size);
}

void fulta_arc_free(void *data) {
    fa_release(proven_heap_allocator(), data);
}

/* ---- helpers for the format readers ----------------------------------------------------------------------- */

void fa_progress(fulta_arc_t *arc, uint64_t delta) {
    if (!arc) return;
    arc->progress_done += delta;
    if (arc->opt.progress) arc->opt.progress(arc->opt.progress_ctx, arc->progress_done, arc->progress_total);
}

char *fa_decode_name(const fulta_arc_t *arc, proven_mem_view_t raw_name, bool unicode_flagged,
                     fulta_arc_codepage_t fallback, bool *not_unicode) {
    const uint8_t *raw = raw_name.ptr;
    size_t n = raw_name.size;
    if (not_unicode) *not_unicode = false;
    if (unicode_flagged || fa_utf8_valid(fa_bytes(raw, n)))
        return fa_codepage_to_utf8(arc->alloc, fa_bytes(raw, n), FULTA_ARC_CP_UTF8, FULTA_ARC_CP_UTF8);   /* already Unicode */
    fulta_arc_codepage_t cp = arc->opt.codepage;
    if (cp == FULTA_ARC_CP_AUTO) cp = arc->opt.auto_codepage ? arc->opt.auto_codepage : fallback;
    if (not_unicode) *not_unicode = true;
    return fa_codepage_to_utf8(arc->alloc, fa_bytes(raw, n), cp, fallback);
}

fa_entry_t *fa_add_entry(fulta_arc_t *arc, proven_mem_view_t raw, const char *utf8_name, const char *method) {
    const uint8_t *raw_name = raw.ptr;
    size_t raw_size = raw.size;
    if (arc->count == arc->cap) {
        if (arc->cap > SIZE_MAX / (2 * sizeof *arc->entries)) return NULL;
        size_t cap = arc->cap ? arc->cap * 2 : 16;
        fa_entry_t *p = fa_resize(arc->alloc, arc->entries, arc->cap * sizeof *p, cap * sizeof *p);
        if (!p) return NULL;
        arc->entries = p;
        arc->cap = cap;
    }
    fa_entry_t *en = &arc->entries[arc->count];
    memset(en, 0, sizeof *en);
    en->pub.solid_group = (uint32_t)arc->count;   /* distinct unless the reader groups a solid unit */
    proven_allocator_t a = arc->alloc;
    en->raw_owned = fa_alloc(a, raw_size);
    en->name_owned = fa_strdup_view(a, proven_u8str_view_from_cstr(utf8_name));
    en->method_owned = fa_strdup_view(a, proven_u8str_view_from_cstr(method ? method : ""));
    if (!en->raw_owned || !en->name_owned || !en->method_owned) {
        fa_release(a, en->raw_owned);
        fa_release(a, en->name_owned);
        fa_release(a, en->method_owned);
        return NULL;
    }
    if (raw_size) memcpy(en->raw_owned, raw_name, raw_size);
    if (!fa_sanitize_name(en->name_owned)) {
        char *p = fa_strdup_view(a, proven_u8str_view_from_cstr("_"));
        if (!p) { fa_release(a, en->raw_owned); fa_release(a, en->name_owned); fa_release(a, en->method_owned); return NULL; }
        fa_release(a, en->name_owned);
        en->name_owned = p;
    }
    en->pub.name = en->name_owned;
    en->pub.name_raw = en->raw_owned;
    en->pub.name_raw_size = raw_size;
    en->pub.method = en->method_owned;
    arc->count++;
    return en;
}

fulta_arc_err_t fa_volume(fulta_arc_t *arc, uint32_t index, const char *name, const fulta_arc_source_t **out) {
    if (index < arc->nvolumes) { *out = arc->volumes[index]; return FULTA_ARC_OK; }
    if (!arc->opt.volume) return FULTA_ARC_ERR_VOLUME_MISSING;
    /* volumes are asked for in order; fill a gap first, in a loop (an index may come from the archive itself, so
       it must not set a recursion depth) */
    while (arc->nvolumes < index) {
        const fulta_arc_source_t *dummy;
        fulta_arc_err_t e = fa_volume(arc, (uint32_t)arc->nvolumes, NULL, &dummy);
        if (e) return e;
    }
    if (arc->nvolumes == arc->capvolumes) {
        /* the array of pointers may move; the sources themselves never do */
        if (arc->capvolumes > SIZE_MAX / (2 * sizeof *arc->volumes)) return FULTA_ARC_ERR_NOMEM;
        fulta_arc_source_t **p = fa_resize(arc->alloc, arc->volumes, arc->capvolumes * sizeof *p,
                                           2 * arc->capvolumes * sizeof *p);
        if (!p) return FULTA_ARC_ERR_NOMEM;
        arc->volumes = p;
        arc->capvolumes *= 2;
    }
    fulta_arc_source_t *s = fa_zalloc(arc->alloc, 1, sizeof *s);
    if (!s) return FULTA_ARC_ERR_NOMEM;
    fulta_arc_err_t e = arc->opt.volume(arc->opt.volume_ctx, index, name, s);
    if (e || !s->read_at) {
        if (!e && s->close) s->close(s->ctx);   /* given to us (OK) but unusable: still ours to close */
        fa_release(arc->alloc, s);
        return FULTA_ARC_ERR_VOLUME_MISSING;
    }
    arc->volumes[arc->nvolumes++] = s;
    *out = s;
    return FULTA_ARC_OK;
}

fulta_arc_err_t fa_password(fulta_arc_t *arc, uint32_t attempt, const char **out) {
    if (attempt == 0 && arc->password) { *out = arc->password; return FULTA_ARC_OK; }
    if (!arc->opt.password) return FULTA_ARC_ERR_PASSWORD_NEEDED;
    const char *pw = NULL;
    fulta_arc_err_t e = arc->opt.password(arc->opt.password_ctx, arc->password_attempts++, &pw);
    if (e || !pw) return FULTA_ARC_ERR_PASSWORD_NEEDED;
    *out = pw;
    return FULTA_ARC_OK;
}

void fa_password_ok(fulta_arc_t *arc, const char *pw) {
    if (arc->password && strcmp(arc->password, pw) == 0) return;
    char *c = fa_strdup_view(arc->alloc, proven_u8str_view_from_cstr(pw));
    if (!c) return;
    if (arc->password) {
        proven_mem_wipe((proven_mem_mut_t){.ptr = (proven_byte_t *)arc->password, .size = strlen(arc->password)});
        fa_release(arc->alloc, arc->password);
    }
    arc->password = c;
}

bool fa_cancelled(const fulta_arc_t *arc) { return arc->opt.cancel && arc->opt.cancel(arc->opt.cancel_ctx); }

fulta_arc_err_t fa_pump(fa_stream_t *s, uint64_t size, bool has_crc, uint32_t crc, const fulta_arc_sink_t *sink,
                        fulta_arc_t *arc, bool allow_damaged) {
    proven_allocator_t a = arc ? arc->alloc : proven_heap_allocator();
    uint8_t *buf = fa_alloc(a, 65536);
    if (!buf) return FULTA_ARC_ERR_NOMEM;
    uint64_t total = 0;
    uint32_t c = 0;
    fulta_arc_err_t e = FULTA_ARC_OK;
    for (;;) {
        if (arc && fa_cancelled(arc)) { e = FULTA_ARC_ERR_CANCELLED; break; }
        size_t want = 65536;
        if (size != UINT64_MAX && size - total < want) want = (size_t)(size - total);
        if (!want) break;
        size_t got = 0;
        e = s->read(s, buf, want, &got);
        if (e) break;
        if (!got) {
            if (size != UINT64_MAX && total < size) e = FULTA_ARC_ERR_TRUNCATED;
            break;
        }
        c = fa_crc32(c, fa_bytes(buf, got));
        total += got;
        fa_progress(arc, got);
        if (sink && sink->write) {
            fulta_arc_err_t we = sink->write(sink->ctx, buf, got);
            if (we) { fa_release(a, buf); return we; }   /* a sink failure is the caller's, never "damaged" */
        }
    }
    fa_release(a, buf);
    if (!e && has_crc && c != crc) e = FULTA_ARC_ERR_CHECKSUM;
    /* keep what decoded: damage becomes FULTA_ARC_DAMAGED, the sink already has the bytes */
    if (e && arc && allow_damaged) return fa_damage_end(arc, e);
    return e;   /* a trial pass (a MAC, PKZIP 1.01's CRC test): its caller decides what the error means */
}
