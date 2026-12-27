/* SPDX-License-Identifier: MIT */
/* tar.c - FultaArc: TAR (Unix tape archive) reader - ustar, POSIX pax, GNU, v7. MIT.
 * Original FultaArc code, MIT-licensed. The format facts are the normative POSIX.1 standard ("ustar Interchange
 * Format" and "pax Interchange Format", freely published by IEEE/The Open Group); the GNU extensions (the L/K long
 * name/link typeflags, base-256 numeric fields, the "ustar  \0" magic) are public format facts also described in the
 * permissively (BSD) licensed FreeBSD tar(5) manual. No GPL/LGPL implementation - GNU tar, libarchive, star - was
 * read or copied; this reader was written only from those specifications (tar.md). A tar
 * archive is a sequence of 512-byte blocks: each member is a 512-byte header followed by its data, NUL-padded to the
 * next 512 boundary, ending at two zero blocks or EOF. Tar stores no compression, no encryption and no per-entry
 * checksum, so this reader lists members and streams their stored bytes to the sink. No writer; read-only. See D-020. */
#include "../core/internal.h"
#include "tar.h"

#define BLK 512
#define NAME_MAX_META (1u << 20)   /* cap a GNU longname / pax record set before allocating (untrusted input) */

/* per-member record, parallel to arc->entries */
typedef struct tar_item {
    uint64_t off;        /* data offset in the source (for a regular file) */
    uint64_t size;       /* data size */
    char *link;          /* non-NULL for a symlink: the target bytes to emit as the "data" */
} tar_item_t;

typedef struct tar_state {
    proven_allocator_t alloc;   /* the archive's: this state and everything it holds */
    tar_item_t *items;
    size_t n, cap;
} tar_state_t;

/* Parse a tar numeric field: octal (space/NUL terminated), or GNU base-256 when the top bit of byte 0 is set. */
static bool tar_num(const uint8_t *f, size_t len, uint64_t *out) {
    if (len == 0) { *out = 0; return true; }
    if (f[0] & 0x80) {                                   /* GNU base-256, big-endian, top bit of byte 0 cleared */
        uint64_t v = (uint64_t)(f[0] & 0x7F);
        for (size_t i = 1; i < len; i++) {
            if (v >> 56) return false;                   /* more than 64 bits: not a size this reader can hold */
            v = (v << 8) | f[i];
        }
        *out = v;
        return true;
    }
    uint64_t v = 0;
    size_t i = 0;
    while (i < len && (f[i] == ' ' || f[i] == 0)) i++;   /* leading blanks */
    bool any = false;
    for (; i < len && f[i] >= '0' && f[i] <= '7'; i++) { v = (v << 3) | (uint64_t)(f[i] - '0'); any = true; }
    while (i < len && (f[i] == ' ' || f[i] == 0)) i++;
    if (i < len) return false;                           /* a non-octal, non-terminator byte: not a number */
    *out = v;
    return any || true;                                  /* an all-blank field is 0 */
}

/* The ustar checksum: the unsigned sum of all 512 bytes with the 8 chksum bytes counted as spaces. */
static bool tar_checksum_ok(const uint8_t *h) {
    uint64_t stored;
    if (!tar_num(h + 148, 8, &stored)) return false;
    uint32_t sum = 0;
    for (int i = 0; i < BLK; i++) sum += (i >= 148 && i < 156) ? 0x20u : h[i];
    return sum == stored;
}

static bool tar_all_zero(const uint8_t *h) {
    for (int i = 0; i < BLK; i++) if (h[i]) return false;
    return true;
}

/* The reprobe layer's "is this a tar?" gate on a decompressed prefix. */
bool fa_tar_detect(const uint8_t *h, size_t n) {
    return n >= BLK && !tar_all_zero(h) && tar_checksum_ok(h);
}

static tar_item_t *tar_add_item(tar_state_t *st) {
    if (st->n == st->cap) {
        size_t nc = st->cap ? st->cap * 2 : 32;
        tar_item_t *p = fa_resize(st->alloc, st->items, st->cap * sizeof *p, nc * sizeof *p);
        if (!p) return NULL;
        st->items = p;
        st->cap = nc;
    }
    tar_item_t *it = &st->items[st->n++];
    *it = (tar_item_t){0};
    return it;
}

/* Decimal (pax values are base-10 ASCII), optional leading '-'. */
static int64_t tar_dec(const char *s) {
    bool neg = *s == '-';
    if (neg) s++;
    uint64_t v = 0;
    for (; *s >= '0' && *s <= '9'; s++) {
        if (v > (UINT64_C(1) << 62) / 10) return neg ? INT64_MIN / 2 : INT64_MAX / 2;   /* saturate, never wrap */
        v = v * 10 + (uint64_t)(*s - '0');
    }
    return neg ? -(int64_t)v : (int64_t)v;
}

/* Seconds to the entry's nanoseconds, saturating (an archive's 64-bit time must not overflow the product). */
static int64_t secs_ns(int64_t t) {
    const int64_t lim = INT64_MAX / INT64_C(1000000000);
    if (t > lim) t = lim;
    if (t < -lim) t = -lim;
    return t * INT64_C(1000000000);
}

/* Find value for `key` in a pax record block ("<len> key=value\n" entries): *out is a heap copy, or NULL when the
 * key is absent. NOMEM when the copy cannot be made: a missing override must not pass for an absent one (the member
 * would get its short name). */
static fulta_arc_err_t pax_get(proven_allocator_t a, const uint8_t *rec, size_t reclen, const char *key, char **out) {
    *out = NULL;
    size_t klen = strlen(key);
    size_t i = 0;
    while (i < reclen) {
        size_t j = i;
        uint64_t len = 0;
        int digits = 0;
        while (j < reclen && rec[j] >= '0' && rec[j] <= '9') { len = len * 10 + (uint64_t)(rec[j] - '0'); j++; digits++; }
        if (digits == 0 || digits > 18 || j >= reclen || rec[j] != ' ' || len < (size_t)(j - i) + 1 || len > reclen - i)
            break;  /* malformed length (≤18 digits avoids uint64 wrap) */
        size_t end = i + (size_t)len;                    /* one past the record's trailing '\n' */
        j++;                                             /* past the space */
        /* rec[j .. end-1] is "key=value\n" */
        if (end > j && rec[end - 1] == '\n' && (size_t)(end - 1 - j) > klen &&
            memcmp(rec + j, key, klen) == 0 && rec[j + klen] == '=') {
            const uint8_t *val = rec + j + klen + 1;
            size_t vlen = (size_t)(end - 1) - (j + klen + 1);
            char *s = fa_alloc(a, vlen + 1);
            if (!s) return FULTA_ARC_ERR_NOMEM;
            memcpy(s, val, vlen);
            s[vlen] = 0;
            *out = s;
            return FULTA_ARC_OK;
        }
        i = end;
    }
    return FULTA_ARC_OK;
}

/* ---- the member parser, shared by the indexed reader (tar_open) and the forward-only stream (src/core/stream.c) --
 * It reads the input front to back only: a header block, its meta blocks (GNU L/K, pax x/g) and then the member's
 * data, which the caller reads through fa_tar_data or leaves for the next fa_tar_next to skip. */

static void tar_pending_clear(fa_tar_parser_t *p) {
    fa_release(p->alloc, p->long_name); p->long_name = NULL;
    fa_release(p->alloc, p->long_link); p->long_link = NULL;
    fa_release(p->alloc, p->pax_path); p->pax_path = NULL;
    fa_release(p->alloc, p->pax_link); p->pax_link = NULL;
    p->pax_has_size = false;
    p->pax_has_mtime = false;
}

void fa_tar_parser_init(fa_tar_parser_t *p, proven_allocator_t a, const fa_tar_in_t *in) {
    *p = (fa_tar_parser_t){.alloc = a, .in = *in};
}

void fa_tar_parser_free(fa_tar_parser_t *p) {
    tar_pending_clear(p);
    fa_tar_member_free(p, &p->m);
}

void fa_tar_member_free(fa_tar_parser_t *p, fa_tar_member_t *m) {
    fa_release(p->alloc, m->name);
    fa_release(p->alloc, m->link);
    m->name = NULL;
    m->link = NULL;
}

/* exactly n bytes; TRUNCATED when the input ends first */
static fulta_arc_err_t tar_read(fa_tar_parser_t *p, void *buf, size_t n) {
    size_t got = 0;
    fulta_arc_err_t e = p->in.read(p->in.ctx, p->pos, buf, n, &got);
    if (e) return e;
    p->pos += got;
    return got == n ? FULTA_ARC_OK : FULTA_ARC_ERR_TRUNCATED;
}

static fulta_arc_err_t tar_skip(fa_tar_parser_t *p, uint64_t n) {
    if (!n) return FULTA_ARC_OK;
    fulta_arc_err_t e = p->in.skip(p->in.ctx, p->pos, n);
    if (e) return e;
    p->pos += n;
    return FULTA_ARC_OK;
}

fulta_arc_err_t fa_tar_data(fa_tar_parser_t *p, void *buf, size_t n, size_t *got) {
    *got = 0;
    if (n > p->left) n = (size_t)p->left;
    if (!n) return FULTA_ARC_OK;
    fulta_arc_err_t e = p->in.read(p->in.ctx, p->pos, buf, n, got);
    p->pos += *got;
    p->left -= *got;
    if (!e && !*got) e = FULTA_ARC_ERR_TRUNCATED;   /* the input ended inside the member */
    return e;
}

fulta_arc_err_t fa_tar_next(fa_tar_parser_t *p) {
    fa_tar_member_free(p, &p->m);
    if (p->ended) return FA_TAR_END;
    fulta_arc_err_t e = tar_skip(p, p->left + p->pad);   /* the previous member's unread data and its padding */
    p->left = p->pad = 0;
    if (e) return e;
    const uint64_t size = p->in.size;                     /* UINT64_MAX: not known (a stream) */
    uint8_t h[BLK];
    int zero_run = 0;
    for (;;) {
        if (size != UINT64_MAX && (p->pos > size || size - p->pos < BLK)) break;   /* no room for another header */
        size_t got = 0;
        e = p->in.read(p->in.ctx, p->pos, h, BLK, &got);
        if (e) return size != UINT64_MAX ? FULTA_ARC_ERR_TRUNCATED : e;
        if (got < BLK) break;                             /* a stream that ends (or ends in a partial block) */
        p->pos += BLK;
        if (tar_all_zero(h)) { if (++zero_run >= 2) break; continue; }
        zero_run = 0;
        if (!tar_checksum_ok(h)) break;                   /* a non-zero, non-checksumming block ends the archive */

        uint64_t hsize;
        if (!tar_num(h + 124, 12, &hsize)) return FULTA_ARC_ERR_CORRUPT;
        uint8_t type = h[156];
        uint64_t data = p->pos;

        /* meta blocks (GNU L/K long name/link, pax x/g): their own data is `hsize` bytes (capped) and must fit */
        if (type == 'L' || type == 'K' || type == 'x' || type == 'g') {
            if (hsize > NAME_MAX_META) return FULTA_ARC_ERR_CORRUPT;
            uint64_t pad = (hsize + 511) & ~(uint64_t)511;
            if (size != UINT64_MAX && (data > size || pad > size - data)) return FULTA_ARC_ERR_TRUNCATED;
            uint8_t *buf = fa_alloc(p->alloc, (size_t)hsize + 1);
            if (!buf) return FULTA_ARC_ERR_NOMEM;
            if ((e = tar_read(p, buf, (size_t)hsize))) { fa_release(p->alloc, buf); return FULTA_ARC_ERR_TRUNCATED; }
            buf[hsize] = 0;
            if (type == 'L') { fa_release(p->alloc, p->long_name); p->long_name = (char *)buf; }
            else if (type == 'K') { fa_release(p->alloc, p->long_link); p->long_link = (char *)buf; }
            else {                                        /* pax: path/linkpath/size/mtime override the next member */
                char *v = NULL, *l = NULL, *sz = NULL, *m = NULL;
                if ((e = pax_get(p->alloc, buf, (size_t)hsize, "path", &v)) ||
                    (e = pax_get(p->alloc, buf, (size_t)hsize, "linkpath", &l)) ||
                    (e = pax_get(p->alloc, buf, (size_t)hsize, "size", &sz)) ||
                    (e = pax_get(p->alloc, buf, (size_t)hsize, "mtime", &m))) {
                    fa_release(p->alloc, v); fa_release(p->alloc, l); fa_release(p->alloc, sz); fa_release(p->alloc, m);
                    fa_release(p->alloc, buf);
                    return e;
                }
                if (v) { fa_release(p->alloc, p->pax_path); p->pax_path = v; }
                if (l) { fa_release(p->alloc, p->pax_link); p->pax_link = l; }
                if (sz) { int64_t q = tar_dec(sz); p->pax_size = q < 0 ? 0 : (uint64_t)q; p->pax_has_size = true; fa_release(p->alloc, sz); }
                if (m) { p->pax_mtime = tar_dec(m); p->pax_has_mtime = true; fa_release(p->alloc, m); }
                fa_release(p->alloc, buf);
            }
            if ((e = tar_skip(p, pad - hsize))) return e;
            continue;
        }

        /* an ordinary member: the real byte count is the pax `size` when present, else the header octal (pax-made
         * >= 8 GiB files leave the header field 0 and carry the size only in the extended record). */
        uint64_t eff = p->pax_has_size ? p->pax_size : hsize;
        uint64_t pad = (eff > UINT64_MAX - 511) ? 0 : ((eff + 511) & ~(uint64_t)511);
        if (pad == 0 && eff != 0) return FULTA_ARC_ERR_CORRUPT;
        if (size != UINT64_MAX && (data > size || pad > size - data)) {   /* a truncated trailing file: list what is there */
            pad = data <= size ? size - data : 0;
            if (eff > pad) eff = pad;
        }

        /* its name (pax path > GNU longname > prefix+name), as stored */
        fa_tar_member_t *m = &p->m;
        *m = (fa_tar_member_t){0};
        const char *name_src;
        size_t name_len;
        char namebuf[257];                                /* prefix(155) + '/' + name(100) + NUL */
        if (p->pax_path) { name_src = p->pax_path; name_len = strlen(p->pax_path); }
        else if (p->long_name) { name_src = p->long_name; name_len = strlen(p->long_name); }
        else {
            size_t nl = 0; while (nl < 100 && h[nl]) nl++;
            size_t pl = 0; while (pl < 155 && h[345 + pl]) pl++;
            if (pl) { memcpy(namebuf, h + 345, pl); namebuf[pl] = '/'; memcpy(namebuf + pl + 1, h, nl); name_len = pl + 1 + nl; }
            else { memcpy(namebuf, h, nl); name_len = nl; }
            namebuf[name_len] = 0;
            name_src = namebuf;
        }
        m->name = fa_strndup_a(p->alloc, name_src, name_len);
        if (!m->name) return FULTA_ARC_ERR_NOMEM;
        m->name_len = name_len;
        m->type = type;
        m->is_dir = (type == '5') || (name_len && name_src[name_len - 1] == '/');
        m->data_size = (type == '0' || type == 0 || type == '7') ? eff : 0;
        if (type == '2' || type == '1') {                 /* symlink / hardlink target */
            const char *link;
            size_t ll;
            if (p->pax_link) { link = p->pax_link; ll = strlen(link); }
            else if (p->long_link) { link = p->long_link; ll = strlen(link); }   /* GNU 'K' (target > 100 chars) */
            else { link = (const char *)h + 157; ll = 0; while (ll < 100 && h[157 + ll]) ll++; }   /* the header's field */
            m->link = fa_strndup_a(p->alloc, link, ll);
            if (!m->link) { fa_tar_member_free(p, m); return FULTA_ARC_ERR_NOMEM; }
        }
        uint64_t mode, mtime;
        if (tar_num(h + 100, 8, &mode) && (mode & 07777)) m->unix_mode = (uint32_t)(mode & 0xFFFFF);
        if (p->pax_has_mtime) { m->mtime = secs_ns(p->pax_mtime); m->has_mtime = true; }
        else if (tar_num(h + 136, 12, &mtime)) { m->mtime = secs_ns(mtime > (uint64_t)INT64_MAX ? INT64_MAX : (int64_t)mtime); m->has_mtime = true; }

        tar_pending_clear(p);                             /* the overrides are one-shot (pax 'x', GNU L/K) */
        p->left = eff;                                    /* the data, then its padding, follow */
        p->pad = pad - eff;
        return FULTA_ARC_OK;
    }
    p->ended = true;
    return FA_TAR_END;
}

fa_entry_t *fa_tar_add_entry(fulta_arc_t *arc, const fa_tar_member_t *m) {
    /* a safe UTF-8 name copy for the public field */
    char *safe = fa_strndup_a(arc->alloc, m->name, m->name_len);
    if (!safe) return NULL;
    if (!fa_sanitize_name(safe)) { fa_release(arc->alloc, safe); safe = NULL; }   /* unsafe (e.g. "..") -> "data" */
    const char *use = safe && safe[0] ? safe : "data";
    fa_entry_t *en = fa_add_entry(arc, fa_bytes((const uint8_t *)m->name, m->name_len), use, "store");
    fa_release(arc->alloc, safe);
    if (!en) return NULL;
    uint64_t esize = m->data_size;
    if (m->is_dir) en->pub.flags |= FULTA_ARC_ENTRY_DIR;
    else if (m->type == '2') { en->pub.flags |= FULTA_ARC_ENTRY_SYMLINK; if (m->link) esize = strlen(m->link); }
    else if (m->type == 'S') en->pub.flags |= FULTA_ARC_ENTRY_UNSUPPORTED;   /* GNU sparse: needs the sparse map */
    en->pub.size = esize;
    en->pub.packed_size = esize;
    en->pub.unix_mode = m->unix_mode;
    if (m->has_mtime) { en->pub.mtime = m->mtime; en->pub.flags |= FULTA_ARC_ENTRY_HAS_MTIME; }
    return en;
}

/* ---- the indexed reader ------------------------------------------------------------------------------------- */

/* up to n bytes at pos, fewer only at the end (a source that decodes again has no size until it has seen its end) */
static fulta_arc_err_t src_read(void *ctx, uint64_t pos, void *buf, size_t n, size_t *got) {
    const fulta_arc_source_t *src = ctx;
    *got = 0;
    if (pos >= src->size) return FULTA_ARC_OK;
    if (src->size - pos < n) n = (size_t)(src->size - pos);
    while (*got < n) {
        size_t g = 0;
        fulta_arc_err_t e = src->read_at(src->ctx, pos + *got, (uint8_t *)buf + *got, n - *got, &g);
        if (e) return e;
        if (!g) break;
        *got += g;
    }
    if (*got < n && src->size != UINT64_MAX) return FULTA_ARC_ERR_TRUNCATED;   /* a known size that reads short */
    return FULTA_ARC_OK;
}
static fulta_arc_err_t src_skip(void *ctx, uint64_t pos, uint64_t n) { (void)ctx; (void)pos; (void)n; return FULTA_ARC_OK; }

static void tar_close(fulta_arc_t *arc);

static fulta_arc_err_t tar_open(fulta_arc_t *arc, uint64_t offset) {
    (void)offset;
    const fulta_arc_source_t *src = arc->volumes[0];
    if (src->size < BLK) return FULTA_ARC_ERR_NOT_ARCHIVE;

    uint8_t h[BLK];
    if (fa_source_read_exact(src, 0, fa_bytes_mut(h, BLK))) return FULTA_ARC_ERR_NOT_ARCHIVE;
    if (!fa_tar_detect(h, BLK)) return FULTA_ARC_ERR_NOT_ARCHIVE;   /* the detection gate */

    tar_state_t *st = fa_zalloc(arc->alloc, 1, sizeof *st);
    if (!st) return FULTA_ARC_ERR_NOMEM;
    st->alloc = arc->alloc;
    arc->state = st;

    fa_tar_in_t in = {.ctx = (void *)src, .read = src_read, .skip = src_skip, .size = src->size};
    fa_tar_parser_t p;
    fa_tar_parser_init(&p, arc->alloc, &in);
    fulta_arc_err_t e;
    while ((e = fa_tar_next(&p)) == FULTA_ARC_OK) {
        fa_entry_t *en = fa_tar_add_entry(arc, &p.m);
        tar_item_t *it = en ? tar_add_item(st) : NULL;
        if (!en || !it) { e = FULTA_ARC_ERR_NOMEM; break; }
        if (p.m.type == '2' && !p.m.is_dir && p.m.link) { it->link = p.m.link; p.m.link = NULL; }   /* taken over */
        else { it->off = p.pos; it->size = en->pub.size; }
    }
    fa_tar_parser_free(&p);
    if (e == FA_TAR_END) e = FULTA_ARC_OK;
    if (e) { tar_close(arc); return e; }
    if (arc->count == 0) { tar_close(arc); return FULTA_ARC_ERR_NOT_ARCHIVE; }   /* a lone header, nothing listed */
    return FULTA_ARC_OK;
}

static fulta_arc_err_t tar_extract(fulta_arc_t *arc, size_t index, const fulta_arc_sink_t *sink) {
    tar_state_t *st = arc->state;
    if (index >= st->n) return FULTA_ARC_ERR_INVALID_ARG;
    tar_item_t *it = &st->items[index];
    if (it->link) return sink->write(sink->ctx, it->link, strlen(it->link));   /* symlink target as the data */
    if (it->size == 0) return FULTA_ARC_OK;

    const fulta_arc_source_t *src = arc->volumes[0];
    fa_piece_t piece = { src, it->off, it->size };
    fa_range_t range = { &piece, 1, it->size };
    fa_stream_t *s = NULL;
    fulta_arc_err_t e = fa_stream_range(arc->alloc, &range, 0, it->size, &s);
    if (e) return e;
    e = fa_pump(s, it->size, false, 0, sink, arc, true);
    fa_stream_destroy(s);
    return e;
}

static void tar_close(fulta_arc_t *arc) {
    tar_state_t *st = arc->state;
    if (!st) return;
    for (size_t i = 0; i < st->n; i++) fa_release(arc->alloc, st->items[i].link);
    fa_release(arc->alloc, st->items);
    fa_release(arc->alloc, st);
    arc->state = NULL;
}

const fa_format_ops_t fa_tar_ops = {
    .format = FULTA_ARC_FORMAT_TAR,
    .probe = NULL,                  /* no signature in the first 64 bytes (ustar magic is at offset 257); detected by
                                       tar_open validating the first block's checksum in the fallback scan */
    .open = tar_open,
    .extract = tar_extract,
    .close = tar_close,
};
