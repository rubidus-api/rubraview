/* SPDX-License-Identifier: MIT */
/* alz.c - FultaArc: ALZ reader. MIT.
 * Written from the clean room's alz.md (worked out from ALZip's output alone; sections cited as "alz.md N") and its
 * own reader ae_alz.c. Method 1 is alz_bzip2.h's; Deflate, ZipCrypto and the streams are the core's. */
#include "../core/internal.h"
#include "alz_bzip2.h"

#include <stdio.h>

#define SIG_VOLUME  0x015A4C41u      /* "ALZ" 01: a volume's start (alz.md 1) */
#define SIG_FILE    0x015A4C42u      /* "BLZ" 01: a file record (2.1) */
#define SIG_COMMENT 0x015A4C45u      /* "ELZ" 01: the comment record (2.8) */
#define SIG_END     0x015A4C43u      /* "CLZ" 01: a volume's 16-byte end (1) */
#define SIG_LAST    0x025A4C43u      /* "CLZ" 02: ... of the last volume */
#define SIG_MORE    0x035A4C43u      /* "CLZ" 03: ... when another volume follows */

#define MAX_VOLUMES 1000u                      /* as ae_alz.c */
#define SLACK       (UINT64_C(64) << 10)       /* a declared size over what its packed bytes can hold */
#define TRIAL_MAX   (UINT64_C(256) << 20)      /* up to this size a password is tried on the whole entry first */

typedef struct alz_item {
    uint64_t off;            /* of the data in the record stream */
    uint16_t method;
    bool has_data;           /* false: a folder, or a record without sizes (2.1, 2.2) */
    uint8_t enc[12];         /* the encryption header (2.6) */
} alz_item_t;

typedef struct alz_state {
    fa_range_t range;        /* the record stream: the volumes' slices joined (1) */
    alz_item_t *items;       /* one per entry */
    size_t cap;
    uint32_t comment_size;   /* from the last volume's end */
    bool cut;                /* a volume is missing or has no end: the stream stops early */
    bool split;              /* an end announced another volume */
    bool bad_end;            /* ... and a comment record, which only the last volume has */
} alz_state_t;

static bool alz_probe(const uint8_t *h, size_t n, uint64_t *off) {
    *off = 0;
    return n >= 4 && fa_le32(h) == SIG_VOLUME;
}

/* alz.md 1.1: a self-extracting file is a program ("MZ") with the archive behind it, to the end of the file. The
 * archive's start is the first volume signature with a record or an end 8 bytes on. */
static fulta_arc_err_t find_archive(const fulta_arc_source_t *src, uint64_t *base) {
    enum { STEP = 16384, NEED = 12 };
    uint8_t buf[STEP + NEED];
    if (src->size < 26) return FULTA_ARC_ERR_NOT_ARCHIVE;
    fulta_arc_err_t e = fa_source_read_exact(src, 0, fa_bytes_mut(buf, 2));
    if (!e) e = fa_source_read_exact(src, src->size - 16, fa_bytes_mut(buf + 2, 16));
    if (e) return e;
    uint32_t last = fa_le32(buf + 14);
    if (buf[0] != 'M' || buf[1] != 'Z' || fa_le32(buf + 2) != SIG_END || (last != SIG_LAST && last != SIG_MORE))
        return FULTA_ARC_ERR_NOT_ARCHIVE;
    for (uint64_t pos = 0; src->size - pos >= NEED; pos += STEP) {
        size_t n = src->size - pos < sizeof buf ? (size_t)(src->size - pos) : sizeof buf;
        if ((e = fa_source_read_exact(src, pos, fa_bytes_mut(buf, n)))) return e;
        for (size_t i = 0; i < STEP && i + NEED <= n; i++) {
            if (fa_le32(buf + i) != SIG_VOLUME) continue;
            uint32_t s = fa_le32(buf + i + 8);
            if (s == SIG_FILE || s == SIG_COMMENT || s == SIG_END) { *base = pos + i; return FULTA_ARC_OK; }
        }
        if (n < sizeof buf) break;
    }
    return FULTA_ARC_ERR_NOT_ARCHIVE;
}

/* alz.md 1: volume `index` is an 8-byte header, a slice of the record stream and a 16-byte end. NOT_ARCHIVE: it is
 * not that volume. One whose end is missing was cut short: its slice runs to the end of the file. */
static fulta_arc_err_t add_volume(fulta_arc_t *arc, const fulta_arc_source_t *src, uint64_t base, uint32_t index,
                                  bool *more) {
    alz_state_t *st = arc->state;
    uint8_t h[8], end[16];
    *more = false;
    if (base > src->size || src->size - base < sizeof h) return FULTA_ARC_ERR_NOT_ARCHIVE;
    uint64_t body = src->size - base - sizeof h;
    fulta_arc_err_t e = fa_source_read_exact(src, base, fa_bytes_mut(h, sizeof h));
    if (e) return e;
    /* ALZip does not check a first volume's number (S0023); of a later one it tells that this is the next */
    if (fa_le32(h) != SIG_VOLUME || (index && fa_le16(h + 6) != index)) return FULTA_ARC_ERR_NOT_ARCHIVE;
    bool whole = body >= sizeof end;
    if (whole) {
        if ((e = fa_source_read_exact(src, src->size - sizeof end, fa_bytes_mut(end, sizeof end)))) return e;
        uint32_t last = fa_le32(end + 12);
        whole = fa_le32(end) == SIG_END && (last == SIG_LAST || last == SIG_MORE);
        *more = whole && last == SIG_MORE;
    }
    if (whole) body -= sizeof end;
    if (whole && !*more) st->comment_size = fa_le32(end + 4);
    if (!whole) st->cut = true;
    if (*more) st->split = true;
    if (*more && fa_le32(end + 4)) st->bad_end = true;
    if (body > UINT64_MAX - st->range.size) return FULTA_ARC_ERR_CORRUPT;
    fa_piece_t *p = fa_resize(arc->alloc, st->range.pieces, st->range.count * sizeof *p, (st->range.count + 1) * sizeof *p);
    if (!p) return FULTA_ARC_ERR_NOMEM;
    st->range.pieces = p;
    p[st->range.count++] = (fa_piece_t){src, base + sizeof h, body};
    st->range.size += body;
    return FULTA_ARC_OK;
}

/* alz.md 1: NAME.alz (or the self-extracting program in its place, 1.1), then NAME.a00, NAME.a01, ... A volume that
 * is not there, or is not the next one, ends the stream early. */
static fulta_arc_err_t join_volumes(fulta_arc_t *arc, uint64_t base) {
    alz_state_t *st = arc->state;
    bool more;
    fulta_arc_err_t e = add_volume(arc, arc->volumes[0], base, 0, &more);
    const char *nm = arc->opt.name;
    size_t len = nm ? strlen(nm) : 0;
    for (uint32_t k = 1; !e && more; k++) {
        if (k >= MAX_VOLUMES || (nm && (len < 4 || nm[len - 4] != '.'))) { st->cut = true; break; }
        char *vn = NULL;
        if (nm) {
            if (!(vn = fa_alloc(arc->alloc, len + 8))) return FULTA_ARC_ERR_NOMEM;
            memcpy(vn, nm, len - 3);
            snprintf(vn + len - 3, 11, "a%02u", (unsigned)(k - 1));
        }
        const fulta_arc_source_t *src = NULL;
        e = fa_volume(arc, k, vn, &src);
        fa_release(arc->alloc, vn);
        if (!e) e = add_volume(arc, src, 0, k, &more);
        if (e == FULTA_ARC_ERR_VOLUME_MISSING || e == FULTA_ARC_ERR_NOT_ARCHIVE) {
            st->cut = true;
            return FULTA_ARC_OK;
        }
    }
    return e;
}

static fulta_arc_err_t add_item(fulta_arc_t *arc, const uint8_t h[13], const uint8_t *sizes, const uint8_t *name,
                                const alz_item_t *it) {
    alz_state_t *st = arc->state;
    uint8_t attr = h[6], d = h[11];
    unsigned w = d >> 4;
    size_t n = fa_le16(h + 4);
    bool enc = it->has_data && (d & 1);
    if (arc->count == st->cap) {
        size_t nc = st->cap ? st->cap * 2 : 64;
        if (nc > SIZE_MAX / sizeof *it) return FULTA_ARC_ERR_NOMEM;
        alz_item_t *p = fa_resize(arc->alloc, st->items, st->cap * sizeof *p, nc * sizeof *p);
        if (!p) return FULTA_ARC_ERR_NOMEM;
        st->items = p;
        st->cap = nc;
    }
    /* 2.7: no code page is recorded; CP949 unless the caller says otherwise */
    bool legacy = false;
    char *s = fa_decode_name(arc, fa_bytes(name, n), false, FULTA_ARC_CP_949, &legacy);
    if (!s) return FULTA_ARC_ERR_NOMEM;
    char method[24];
    snprintf(method, sizeof method, "%s%s",                          /* 2.5; 3 is read as 2 (S0023) */
             it->method == 0 ? "Store" : it->method == 1 ? "BZip2-ALZ" : it->method <= 3 ? "Deflate" : "Unknown",
             enc ? ":ZipCrypto" : "");
    fa_entry_t *en = fa_add_entry(arc, fa_bytes(name, n), fa_sanitize_name(s) ? s : "_", method);
    fa_release(arc->alloc, s);
    if (!en) return FULTA_ARC_ERR_NOMEM;
    st->items[arc->count - 1] = *it;
    en->pub.attributes = attr;                                       /* 2.2: Windows' bits */
    if (attr & 0x10) en->pub.flags |= FULTA_ARC_ENTRY_DIR;
    if (legacy) en->pub.flags |= FULTA_ARC_ENTRY_NAME_NOT_UNICODE;
    if (st->split) en->pub.flags |= FULTA_ARC_ENTRY_SPLIT;
    uint32_t dt = fa_le32(h + 7);
    if (dt) {                                                        /* 2.3: local time; 0 is no time */
        en->pub.mtime = fa_dos_time_ns((uint16_t)(dt >> 16), (uint16_t)dt);
        en->pub.flags |= FULTA_ARC_ENTRY_HAS_MTIME | FULTA_ARC_ENTRY_MTIME_LOCAL;
    }
    if (!it->has_data) return FULTA_ARC_OK;
    uint64_t v[2] = {0, 0};
    for (unsigned k = 0; k < 2 * w; k++) v[k / w] |= (uint64_t)sizes[6 + k] << (8 * (k % w));
    en->pub.packed_size = v[0];
    en->pub.size = v[1];
    en->pub.crc32 = fa_le32(sizes + 2);
    en->pub.flags |= FULTA_ARC_ENTRY_HAS_CRC32;
    if (enc) en->pub.flags |= FULTA_ARC_ENTRY_ENCRYPTED;
    if (it->method > 3) en->pub.flags |= FULTA_ARC_ENTRY_UNSUPPORTED;
    return FULTA_ARC_OK;
}

/* alz.md 2, 5: file records with nothing between them, then at most one comment record. `name` is scratch of 64 KiB.
 * A record whose data runs past the stream is listed (its extraction says TRUNCATED) and ends the list. Damage ends
 * the list too: the entries before it are given, and it is an error of open only when there are none. Errors that
 * are not the archive's (the source's, NOMEM) are always returned. */
static fulta_arc_err_t read_records(fulta_arc_t *arc, uint8_t *name) {
    alz_state_t *st = arc->state;
    const fa_range_t *r = &st->range;
    bool comment = false;
    fulta_arc_err_t e;
    for (uint64_t pos = 0; pos < r->size && !comment;) {
        uint8_t h[13], sizes[6 + 16] = {0};
        if (r->size - pos < 4) goto short_header;
        if ((e = fa_range_read_exact(r, pos, fa_bytes_mut(h, 4)))) return e;
        uint32_t sig = fa_le32(h);
        if (sig == SIG_END && st->cut) return FULTA_ARC_OK;          /* a whole end that is not the file's last bytes */
        if (sig == SIG_COMMENT) {                                    /* 2.8: not shown, but its place is checked */
            if (!st->cut && r->size - pos != st->comment_size) goto bad_record;
            comment = true;
            continue;
        }
        if (sig != SIG_FILE) goto bad_record;
        if (r->size - pos < sizeof h) goto short_header;
        if ((e = fa_range_read_exact(r, pos, fa_bytes_mut(h, sizeof h)))) return e;
        pos += sizeof h;
        unsigned w = h[11] >> 4, n = fa_le16(h + 4);
        alz_item_t it = {.has_data = h[11] && !(h[6] & 0x10)};       /* a folder's data is ignored (2.2) */
        if (h[11] && w != 1 && w != 2 && w != 4 && w != 8) goto bad_record;                 /* 2.4 */
        if (!n) goto bad_record;                                     /* ALZip refuses an empty name (2.7) */
        unsigned ns = h[11] ? 6 + 2 * w : 0, ne = h[11] & 1 ? sizeof it.enc : 0;
        if (r->size - pos < ns + n + ne) goto short_header;
        if ((e = fa_range_read_exact(r, pos, fa_bytes_mut(sizes, ns)))) return e;
        if ((e = fa_range_read_exact(r, pos + ns, fa_bytes_mut(name, n)))) return e;
        if ((e = fa_range_read_exact(r, pos + ns + n, fa_bytes_mut(it.enc, ne)))) return e;
        pos += ns + n + ne;
        it.off = pos;
        it.method = it.has_data ? fa_le16(sizes) : 0;
        if ((e = add_item(arc, h, sizes, name, &it))) return e;
        uint64_t packed = 0;
        for (unsigned k = 0; k < w && ns; k++) packed |= (uint64_t)sizes[6 + k] << (8 * k);
        if (packed > r->size - pos) return FULTA_ARC_OK;
        pos += packed;
    }
    if (st->bad_end || (!st->cut && st->comment_size && !comment)) goto bad_record;   /* announced but absent (1) */
    if (!st->cut) return FULTA_ARC_OK;
short_header:
    return arc->count ? FULTA_ARC_OK : FULTA_ARC_ERR_TRUNCATED;
bad_record:
    return arc->count ? FULTA_ARC_OK : FULTA_ARC_ERR_CORRUPT;
}

static fulta_arc_err_t alz_open(fulta_arc_t *arc, uint64_t search) {
    uint64_t base = search;
    fulta_arc_err_t e;
    /* a program file is searched only when the core asks; otherwise `search` is where the signature is */
    if (search == UINT64_MAX && (e = find_archive(arc->volumes[0], &base))) return e;
    if (!(arc->state = fa_zalloc(arc->alloc, 1, sizeof(alz_state_t)))) return FULTA_ARC_ERR_NOMEM;
    if ((e = join_volumes(arc, base))) return e;
    uint8_t *name = fa_alloc(arc->alloc, UINT16_MAX);
    if (!name) return FULTA_ARC_ERR_NOMEM;
    e = read_records(arc, name);
    fa_release(arc->alloc, name);
    return e;
}

/* ---- decoding ------------------------------------------------------------------------------------------------ */

typedef struct alz_data { fa_stream_t *s; uint8_t *block; } alz_data_t;   /* the decoded bytes; block: method 1's */

static void data_close(fulta_arc_t *arc, alz_data_t *d) {
    fa_stream_destroy(d->s);
    fa_release(fa_arc_budget(arc), d->block);
    *d = (alz_data_t){0};
}

typedef struct pull { fa_stream_t *in; fulta_arc_t *arc; fulta_arc_err_t err; uint8_t buf[16384]; } pull_t;

static size_t pull_next(void *ctx, const uint8_t **p) {
    pull_t *u = ctx;
    size_t got = 0;
    *p = u->buf;
    if (!u->err && fa_cancelled(u->arc)) u->err = FULTA_ARC_ERR_CANCELLED;
    if (!u->err) u->err = u->in->read(u->in, u->buf, sizeof u->buf, &got);
    return u->err ? 0 : got;
}

/* alz.md 2.5: the entry's decoded bytes as a stream. Everything is made on the archive's budget. `keys`: past the
 * encryption header (2.6), or NULL. On failure nothing is left open. */
static fulta_arc_err_t data_open(fulta_arc_t *arc, size_t index, const fa_zipcrypto_t *keys, alz_data_t *d) {
    const alz_state_t *st = arc->state;
    const alz_item_t *it = &st->items[index];
    const fulta_arc_entry_t *en = &arc->entries[index].pub;
    proven_allocator_t a = fa_arc_budget(arc);
    fa_stream_t *s;
    *d = (alz_data_t){0};
    /* the stream's own reads say TRUNCATED past the last piece, so a cut entry gives what is there */
    fa_range_t r = st->range;
    r.size = UINT64_MAX;
    fulta_arc_err_t e = fa_stream_range(a, &r, it->off, en->packed_size, &s);
    if (!e && keys) e = fa_dec_zipcrypto(s, keys, &s);
    if (!e && it->method == 1) {
        pull_t u = {.in = s, .arc = arc};
        if (en->size > SIZE_MAX) e = FULTA_ARC_ERR_LIMIT;
        else if (!(d->block = fa_alloc(a, (size_t)en->size))) e = FULTA_ARC_ERR_NOMEM;
        else {
            fa_alz_bz_t b = fa_alz_bunzip2(a, pull_next, &u, d->block, en->size);
            if (b) e = u.err ? u.err : b == FA_ALZ_BZ_NOMEM ? FULTA_ARC_ERR_NOMEM : FULTA_ARC_ERR_CORRUPT;
        }
        fa_stream_destroy(s);
        if (keys) fa_wipe(&u, sizeof u);
        if (!e) e = fa_stream_memory(a, d->block, (size_t)en->size, &d->s);
    } else if (!e) {
        if (it->method) e = fa_dec_deflate(s, false, UINT64_MAX, &s);
        if (!e) e = fa_stream_limit_end(s, en->size, &d->s);         /* exactly the declared size, then the end */
    }
    if (e) data_close(arc, d);
    return e == FULTA_ARC_ERR_NOMEM ? fa_arc_nomem(arc) : e;
}

/* Read the data to its end and compare the CRC-32, giving the bytes to nobody. */
static fulta_arc_err_t data_check(fulta_arc_t *arc, const alz_data_t *d, const fulta_arc_entry_t *en) {
    uint8_t buf[16384];
    uint32_t crc = 0;
    size_t got = 0;
    if (d->block) return fa_crc32(0, fa_bytes(d->block, (size_t)en->size)) == en->crc32 ? FULTA_ARC_OK : FULTA_ARC_ERR_CHECKSUM;
    do {
        if (fa_cancelled(arc)) return FULTA_ARC_ERR_CANCELLED;
        fulta_arc_err_t e = d->s->read(d->s, buf, sizeof buf, &got);
        if (e) return e;
        crc = fa_crc32(crc, fa_bytes(buf, got));
    } while (got);
    return crc == en->crc32 ? FULTA_ARC_OK : FULTA_ARC_ERR_CHECKSUM;
}

/* alz.md 2.6: PKWARE's cipher; the header's last byte is the CRC-32's highest. That lets 1 wrong password in 256
 * through, so the entry is decoded and its CRC compared before any byte is given out (up to TRIAL_MAX). */
static fulta_arc_err_t try_password(fulta_arc_t *arc, size_t index, const char *pw, alz_data_t *d) {
    const fulta_arc_entry_t *en = &arc->entries[index].pub;
    const alz_state_t *st = arc->state;
    uint8_t h[12];
    fa_zipcrypto_t k;
    memcpy(h, st->items[index].enc, sizeof h);
    fa_zipcrypto_init(&k, (const uint8_t *)pw, strlen(pw));
    fa_zipcrypto_decrypt(&k, h, sizeof h);
    fulta_arc_err_t e = h[11] == en->crc32 >> 24 ? FULTA_ARC_OK : FULTA_ARC_ERR_PASSWORD_WRONG;
    if (!e) e = data_open(arc, index, &k, d);
    if (!e && (d->block || en->size <= TRIAL_MAX)) {
        e = data_check(arc, d, en);
        if (e || !d->block) data_close(arc, d);
        if (!e && !d->block) e = data_open(arc, index, &k, d);       /* from the start again */
    }
    fa_wipe(&k, sizeof k);
    fa_wipe(h, sizeof h);
    return e;
}

/* Ask until a password opens the entry. A password is tried as its bytes, then in the caller's code page and in
 * CP949 (2.6). When none opens it, but one passed the check byte, the entry is likely damaged: that error. */
static fulta_arc_err_t unlock(fulta_arc_t *arc, size_t index, alz_data_t *d, const char **pw) {
    fulta_arc_err_t bad = FULTA_ARC_ERR_PASSWORD_WRONG;
    const fulta_arc_codepage_t cps[3] = {FULTA_ARC_CP_UTF8, arc->opt.codepage, FULTA_ARC_CP_949};
    for (uint32_t attempt = 0; attempt <= 64; attempt++) {
        fulta_arc_err_t e = fa_password(arc, attempt, pw);
        if (e) return attempt && e == FULTA_ARC_ERR_PASSWORD_NEEDED ? bad : e;
        for (int c = 0; c < 3; c++) {
            char *conv = NULL;
            if (c) {
                if (cps[c] == FULTA_ARC_CP_AUTO || cps[c] == FULTA_ARC_CP_UTF8 || (c == 2 && cps[1] == cps[2])) continue;
                conv = fa_utf8_to_codepage(arc->alloc, *pw, cps[c]);
                if (!conv) continue;
            }
            bool same = conv && strcmp(conv, *pw) == 0;              /* ASCII: tried already */
            e = same ? FULTA_ARC_ERR_PASSWORD_WRONG : try_password(arc, index, conv ? conv : *pw, d);
            if (conv) fa_wipe(conv, strlen(conv));
            fa_release(arc->alloc, conv);
            if (!e) return FULTA_ARC_OK;
            if (e == FULTA_ARC_ERR_PASSWORD_WRONG) continue;
            if (!fa_is_damage(e)) return e;
            if (bad == FULTA_ARC_ERR_PASSWORD_WRONG) bad = e;
        }
    }
    return bad;
}

/* Whether `packed` bytes of `method` can hold `size`, looked at before anything is allocated for it. */
static bool size_ok(uint16_t method, uint64_t packed, uint64_t size) {
    if (method == 0) return size == packed;
    uint64_t ratio = method == 1 ? 2000000 : 1032;
    return size <= SLACK || (size - SLACK) / ratio <= packed;
}

static fulta_arc_err_t alz_extract(fulta_arc_t *arc, size_t index, const fulta_arc_sink_t *sink) {
    const alz_state_t *st = arc->state;
    const alz_item_t *it = &st->items[index];
    const fulta_arc_entry_t *en = &arc->entries[index].pub;
    bool enc = (en->flags & FULTA_ARC_ENTRY_ENCRYPTED) != 0;
    if (en->flags & FULTA_ARC_ENTRY_UNSUPPORTED) return FULTA_ARC_ERR_UNSUPPORTED;
    if (!it->has_data) return FULTA_ARC_OK;
    if (!size_ok(it->method, en->packed_size, en->size)) return FULTA_ARC_ERR_CORRUPT;
    /* cut data: neither a password can be checked against it nor method 1's block be completed */
    if (en->packed_size > st->range.size - it->off && (enc || it->method == 1)) return FULTA_ARC_ERR_TRUNCATED;
    alz_data_t d = {0};
    const char *pw = NULL;
    fa_budget_arm(&arc->budget);
    fulta_arc_err_t e = enc ? unlock(arc, index, &d, &pw) : data_open(arc, index, NULL, &d);
    if (e) return e;
    if (pw && (d.block || en->size <= TRIAL_MAX)) { fa_password_ok(arc, pw); pw = NULL; }
    /* one check byte cannot tell damage from a wrong password: an encrypted entry is never recovered (as EGG's) */
    e = fa_pump(d.s, UINT64_MAX, true, en->crc32, sink, arc, !enc);
    if (!e && pw) fa_password_ok(arc, pw);                           /* too large to try first: verified only now */
    data_close(arc, &d);
    return e;
}

static void alz_close(fulta_arc_t *arc) {
    alz_state_t *st = arc->state;
    if (!st) return;
    fa_release(arc->alloc, st->items);
    fa_release(arc->alloc, st->range.pieces);
    fa_release(arc->alloc, st);
    arc->state = NULL;
}

const fa_format_ops_t fa_alz_ops = {FULTA_ARC_FORMAT_ALZ, alz_probe, alz_open, alz_extract, alz_close, NULL, NULL};
