#include "rubraview/exifedit.h"
#include <math.h>

#define TAG_EXIF   0x8769u
#define TAG_GPS    0x8825u
#define TAG_INTEROP 0xA005u
#define TAG_SUBIFD 0x014Au
#define ENTRIES_MAX 1024u
#define IFDS_MAX    64u

typedef struct { uint16_t tag, type; uint32_t count; uint8_t raw[4]; bool fresh; } ent_t;
typedef struct { ent_t e[ENTRIES_MAX]; size_t n; uint32_t at, next; size_t was; bool there; } ifd_t;
typedef struct { size_t at, n; } range_t;

typedef struct {
    uint8_t *b;
    size_t n, cap;
    bool be;
    range_t *used, *drop;
    size_t nused, cused, ndrop, cdrop;
    bool memory;
    uint32_t seen[IFDS_MAX];
    size_t nseen;
} tiff_t;

static uint16_t g16(const tiff_t *t, size_t at) {
    const uint8_t *p = t->b + at;
    return t->be ? (uint16_t)(p[0] << 8 | p[1]) : (uint16_t)(p[1] << 8 | p[0]);
}
static uint32_t g32(const tiff_t *t, size_t at) {
    const uint8_t *p = t->b + at;
    return t->be ? (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]
                 : (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}
static void w16(const tiff_t *t, uint8_t *p, uint32_t v) {
    p[t->be ? 0 : 1] = (uint8_t)(v >> 8);
    p[t->be ? 1 : 0] = (uint8_t)v;
}
static void w32(const tiff_t *t, uint8_t *p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[t->be ? i : 3 - i] = (uint8_t)(v >> (24 - 8 * i));
}
static bool in(const tiff_t *t, uint64_t at, uint64_t n) { return at <= t->n && n <= t->n - at; }

static size_t unit_of(uint16_t type) {
    static const uint8_t U[] = { 0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8, 4 };
    return type < sizeof U ? U[type] : 0;
}
static uint64_t bytes_of(const ent_t *e) { return (uint64_t)unit_of(e->type) * e->count; }
static uint32_t val32(const tiff_t *t, const ent_t *e) {
    tiff_t r = { .b = (uint8_t *)e->raw, .be = t->be };
    return e->type == 3 ? g16(&r, 0) : g32(&r, 0);
}

static void range_add(tiff_t *t, range_t **list, size_t *n, size_t *cap, uint64_t at, uint64_t size) {
    if (size == 0 || !in(t, at, size)) return;
    if (*n == *cap) {
        size_t more = *cap ? *cap * 2 : 64;
        range_t *g = rubraview_realloc(rubraview_mem_mut(*list, more * sizeof *g));
        if (!g) { t->memory = true; return; }
        *list = g;
        *cap = more;
    }
    (*list)[(*n)++] = (range_t){ (size_t)at, (size_t)size };
}
static void used(tiff_t *t, uint64_t at, uint64_t n) { range_add(t, &t->used, &t->nused, &t->cused, at, n); }
static void drop(tiff_t *t, uint64_t at, uint64_t n) { range_add(t, &t->drop, &t->ndrop, &t->cdrop, at, n); }
static void drop_value(tiff_t *t, const ent_t *e) { if (!e->fresh && bytes_of(e) > 4) drop(t, val32(t, &(ent_t){ .type = 4, .raw = { e->raw[0], e->raw[1], e->raw[2], e->raw[3] } }), bytes_of(e)); }

static bool ifd_read(const tiff_t *t, uint32_t at, ifd_t *d) {
    *d = (ifd_t){ .at = at, .there = true };
    if (at < 8 || !in(t, at, 2)) return false;
    size_t n = g16(t, at);
    if (n == 0 || n > ENTRIES_MAX - 16 || !in(t, at, 2 + n * 12 + 4)) return false;
    for (size_t i = 0; i < n; ++i) {
        size_t p = at + 2 + i * 12;
        ent_t *e = &d->e[i];
        e->tag = g16(t, p);
        e->type = g16(t, p + 2);
        e->count = g32(t, p + 4);
        proven_sys_mem_copy(e->raw, t->b + p + 8, 4);
        if (bytes_of(e) > 4 && !in(t, g32(t, p + 8), bytes_of(e))) return false;   /* a value outside: not ours to carry */
    }
    d->n = d->was = n;
    d->next = g32(t, at + 2 + n * 12);
    return true;
}

static ent_t *ent_find(ifd_t *d, uint16_t tag) {
    for (size_t i = 0; i < d->n; ++i) if (d->e[i].tag == tag) return &d->e[i];
    return NULL;
}
static void ent_remove(tiff_t *t, ifd_t *d, uint16_t tag) {
    for (size_t i = 0; i < d->n;) {
        if (d->e[i].tag != tag) { i++; continue; }
        drop_value(t, &d->e[i]);
        for (size_t k = i + 1; k < d->n; ++k) d->e[k - 1] = d->e[k];
        d->n--;
        d->was = SIZE_MAX;   /* written anew */
    }
}

/* Bytes after the end, at an even place; 0 when there is no room. */
static uint32_t put_bytes(tiff_t *t, const uint8_t *bytes, size_t n) {
    size_t at = t->n + (t->n & 1);
    if (at + n > t->cap) { t->memory = true; return 0; }
    if (at > t->n) t->b[t->n] = 0;
    if (bytes) proven_sys_mem_copy(t->b + at, bytes, n);
    t->n = at + n;
    return (uint32_t)at;
}

static uint32_t raw_at(const tiff_t *t, const ent_t *e) { return g32(&(tiff_t){ .b = (uint8_t *)e->raw, .be = t->be }, 0); }

/* Nothing but one entry uses these bytes (two entries may share a value): only then are they written in place. */
static bool alone(const tiff_t *t, size_t at, size_t n) {
    size_t users = 0;
    for (size_t i = 0; i < t->nused; ++i) if (t->used[i].at < at + n && at < t->used[i].at + t->used[i].n) users++;
    return users <= 1;
}

/* An entry set to these bytes (in the block's order already): in place when it has them now, else after the end. */
static void ent_set(tiff_t *t, ifd_t *d, uint16_t tag, uint16_t type, uint32_t count, const uint8_t *bytes) {
    ent_t *e = ent_find(d, tag), n = { .tag = tag, .type = type, .count = count, .fresh = true };
    size_t size = (size_t)bytes_of(&n);
    if (e && e->type == type && e->count == count && (size <= 4 || e->fresh || alone(t, raw_at(t, e), size))) {
        if (size <= 4) proven_sys_mem_copy(e->raw, bytes, size);
        else proven_sys_mem_copy(t->b + val32(t, &(ent_t){ .type = 4, .raw = { e->raw[0], e->raw[1], e->raw[2], e->raw[3] } }), bytes, size);
        return;
    }
    if (e) ent_remove(t, d, tag);
    if (size <= 4) proven_sys_mem_copy(n.raw, bytes, size);
    else w32(t, n.raw, put_bytes(t, bytes, size));
    size_t i = d->n++;
    for (; i > 0 && d->e[i - 1].tag > tag; --i) d->e[i] = d->e[i - 1];   /* in the order of their tags */
    d->e[i] = n;
    d->was = SIZE_MAX;
}

/* The table written: where it was when it has the entries it had, else after the end. Its place. */
static uint32_t ifd_write(tiff_t *t, ifd_t *d) {
    size_t size = 2 + d->n * 12 + 4;
    uint32_t at = d->at;
    if (!d->there || d->was != d->n) {
        if (d->there) drop(t, d->at, 2 + (uint64_t)g16(t, d->at) * 12 + 4);
        at = put_bytes(t, NULL, size);
        if (!at) return 0;
    }
    w16(t, t->b + at, (uint32_t)d->n);
    for (size_t i = 0; i < d->n; ++i) {
        uint8_t *p = t->b + at + 2 + i * 12;
        w16(t, p, d->e[i].tag);
        w16(t, p + 2, d->e[i].type);
        w32(t, p + 4, d->e[i].count);
        proven_sys_mem_copy(p + 8, d->e[i].raw, 4);
    }
    w32(t, t->b + at + 2 + d->n * 12, d->next);
    return at;
}

/* What the block uses now: every table reached, its values, the picture's data it names. */
static uint32_t nth(const tiff_t *t, const ent_t *e, uint32_t i) {
    uint64_t size = bytes_of(e);
    const uint8_t *p = e->raw;
    if (size > 4) p = t->b + val32(t, &(ent_t){ .type = 4, .raw = { e->raw[0], e->raw[1], e->raw[2], e->raw[3] } });
    tiff_t r = { .b = (uint8_t *)p, .be = t->be };
    return e->type == 3 ? g16(&r, (size_t)i * 2) : e->type == 4 || e->type == 13 ? g32(&r, (size_t)i * 4) : 0;
}
static bool ints(const ent_t *e) { return e->type == 3 || e->type == 4 || e->type == 13; }
static bool walk(tiff_t *t, uint32_t at, int depth) {
    ifd_t *d = rubraview_alloc(sizeof *d);
    bool ok = d != NULL;
    while (ok && at != 0) {
        bool been = false;
        for (size_t i = 0; i < t->nseen; ++i) been = been || t->seen[i] == at;
        if (been) break;
        if (t->nseen == IFDS_MAX || depth > 8 || !ifd_read(t, at, d)) { ok = false; break; }
        t->seen[t->nseen++] = at;
        used(t, at, 2 + (uint64_t)d->n * 12 + 4);
        ent_t *off = NULL, *len = NULL;
        for (size_t i = 0; ok && i < d->n; ++i) {
            ent_t *e = &d->e[i];
            if (bytes_of(e) > 4) used(t, g32(t, at + 2 + i * 12 + 8), bytes_of(e));
            if (ints(e) && (e->tag == TAG_EXIF || e->tag == TAG_GPS || e->tag == TAG_INTEROP || e->tag == TAG_SUBIFD))
                for (uint32_t k = 0; ok && k < e->count && k < IFDS_MAX; ++k) ok = walk(t, nth(t, e, k), depth + 1);
        }
        static const uint16_t PAIRS[][2] = { { 0x0111, 0x0117 }, { 0x0144, 0x0145 }, { 0x0201, 0x0202 }, { 0x0120, 0x0121 } };
        for (size_t p = 0; ok && p < 4; ++p) {
            off = ent_find(d, PAIRS[p][0]);
            len = ent_find(d, PAIRS[p][1]);
            if (!off || !len || !ints(off) || !ints(len)) continue;   /* an unknown type has no bytes, whatever count it claims */
            for (uint32_t k = 0; k < off->count && k < len->count; ++k) used(t, nth(t, off, k), nth(t, len, k));
        }
        at = depth == 0 ? d->next : 0;   /* a sub-table's next is often not written at all */
    }
    rubraview_free(d);
    return ok && !t->memory;
}

static bool zero_dropped(tiff_t *t, uint32_t ifd0) {
    t->nused = 0;
    t->nseen = 0;
    used(t, 0, 8);
    if (!walk(t, ifd0, 0)) return false;
    for (size_t i = 0; i < t->ndrop; ++i) {
        /* the parts of it nothing else uses */
        size_t at = t->drop[i].at, end = at + t->drop[i].n;
        while (at < end) {
            size_t stop = end;
            bool held = false;
            for (size_t u = 0; u < t->nused; ++u) {
                size_t a = t->used[u].at, z = a + t->used[u].n;
                if (at >= a && at < z) { held = true; stop = z < end ? z : end; break; }
                if (a > at && a < stop) stop = a;
            }
            if (!held) proven_sys_mem_set(t->b + at, 0, stop - at);
            at = stop;
        }
    }
    return true;
}

static bool date_of(const tiff_t *t, ifd_t *d, uint16_t tag, char out[20]) {
    ent_t *e = ent_find(d, tag);
    if (!e || e->type != 2 || (e->count != 20 && e->count != 19)) return false;
    proven_sys_mem_copy(out, t->b + val32(t, &(ent_t){ .type = 4, .raw = { e->raw[0], e->raw[1], e->raw[2], e->raw[3] } }), 19);
    out[19] = '\0';
    char again[20];
    return rubraview_exifedit_date((proven_u8str_view_t){ (const proven_byte_t *)out, 19 }, again);
}

static void dms(const tiff_t *t, double degrees, uint8_t out[24]) {
    uint64_t v = (uint64_t)llround(fabs(degrees) * 3600.0 * 10000.0);
    uint32_t sec = (uint32_t)(v % 600000u), min = (uint32_t)(v / 600000u % 60u), deg = (uint32_t)(v / 36000000u);
    w32(t, out, deg); w32(t, out + 4, 1);
    w32(t, out + 8, min); w32(t, out + 12, 1);
    w32(t, out + 16, sec); w32(t, out + 20, 10000);
}

/* The edit made on the block in `t` (with room after it). */
static rubraview_exifedit_err_t block_edit(tiff_t *t, const rubraview_exifedit_t *edit) {
    rubraview_exifedit_err_t err = RUBRAVIEW_EXIFEDIT_BROKEN;
    ifd_t *zero = rubraview_alloc(3 * sizeof *zero), *exif = zero + 1, *gps = zero + 2;
    if (!zero) return RUBRAVIEW_EXIFEDIT_MEMORY;
    uint32_t ifd0 = g32(t, 4);
    if (!ifd_read(t, ifd0, zero)) goto done;
    *exif = *gps = (ifd_t){ 0 };
    ent_t *pe = ent_find(zero, TAG_EXIF), *pg = ent_find(zero, TAG_GPS);
    /* a pointer is one LONG or IFD; a table of it that cannot be followed is never written over */
    if (pe && ((pe->type != 4 && pe->type != 13) || pe->count != 1 || !ifd_read(t, val32(t, pe), exif))) goto done;
    if (pg && ((pg->type != 4 && pg->type != 13) || pg->count != 1 || !ifd_read(t, val32(t, pg), gps))) goto done;
    if (!walk(t, ifd0, 0)) { if (t->memory) err = RUBRAVIEW_EXIFEDIT_MEMORY; goto done; }

    if (edit->date == RUBRAVIEW_EXIFEDIT_SET) {
        ent_set(t, exif, 0x9003, 2, 20, (const uint8_t *)edit->when);
        if (ent_find(exif, 0x9004)) ent_set(t, exif, 0x9004, 2, 20, (const uint8_t *)edit->when);
    } else if (edit->date == RUBRAVIEW_EXIFEDIT_SHIFT) {
        char was[2][20], now[2][20];   /* both read before either is written: two entries may share one value */
        bool have[2] = { date_of(t, exif, 0x9003, was[0]), date_of(t, exif, 0x9004, was[1]) };
        for (int k = 0; k < 2; ++k)
            if (have[k] && !rubraview_exifedit_date_moved(was[k], edit->shift_seconds, now[k])) { err = RUBRAVIEW_EXIFEDIT_VALUE; goto done; }
        for (int k = 0; k < 2; ++k) if (have[k]) ent_set(t, exif, (uint16_t)(0x9003 + k), 2, 20, (const uint8_t *)now[k]);
        if (!have[0] && !have[1]) { err = RUBRAVIEW_EXIFEDIT_NO_DATE; goto done; }
    } else if (edit->date == RUBRAVIEW_EXIFEDIT_CLEAR) {
        static const uint16_t DATES[] = { 0x9003, 0x9004, 0x9011, 0x9012, 0x9291, 0x9292 };
        for (size_t i = 0; i < sizeof DATES / sizeof *DATES; ++i) ent_remove(t, exif, DATES[i]);
    }
    bool gone = false;
    if (edit->gps == RUBRAVIEW_EXIFEDIT_SET) {
        uint8_t v[24], version[4] = { 2, 3, 0, 0 };
        if (!gps->there) ent_set(t, gps, 0, 1, 4, version);
        ent_set(t, gps, 1, 2, 2, (const uint8_t *)(edit->latitude < 0 ? "S" : "N"));
        dms(t, edit->latitude, v);
        ent_set(t, gps, 2, 5, 3, v);
        ent_set(t, gps, 3, 2, 2, (const uint8_t *)(edit->longitude < 0 ? "W" : "E"));
        dms(t, edit->longitude, v);
        ent_set(t, gps, 4, 5, 3, v);
        if (edit->has_altitude) {
            uint8_t under = edit->altitude < 0;
            w32(t, v, (uint32_t)llround(fabs(edit->altitude) * 100.0));
            w32(t, v + 4, 100);
            ent_set(t, gps, 5, 1, 1, &under);
            ent_set(t, gps, 6, 5, 1, v);
        } else { ent_remove(t, gps, 5); ent_remove(t, gps, 6); }
        /* of the old place, and not of this one: how it was measured, when, where to */
        static const uint16_t OLD[] = { 7, 8, 9, 10, 11, 12, 13, 14, 15, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31 };
        for (size_t i = 0; i < sizeof OLD / sizeof *OLD; ++i) ent_remove(t, gps, OLD[i]);
    } else if (edit->gps == RUBRAVIEW_EXIFEDIT_CLEAR && gps->there) {
        for (size_t i = 0; i < gps->n; ++i) drop_value(t, &gps->e[i]);
        drop(t, gps->at, 2 + (uint64_t)gps->was * 12 + 4);
        ent_remove(t, zero, TAG_GPS);
        gone = true;
    }
    if (edit->date != RUBRAVIEW_EXIFEDIT_KEEP && exif->n > 0) {
        uint8_t p[4];
        w32(t, p, ifd_write(t, exif));
        ent_set(t, zero, TAG_EXIF, pe ? pe->type : 4, 1, p);
    } else if (edit->date != RUBRAVIEW_EXIFEDIT_KEEP && exif->there && exif->n == 0) {
        drop(t, exif->at, 2 + (uint64_t)g16(t, exif->at) * 12 + 4);
        ent_remove(t, zero, TAG_EXIF);
    }
    if (edit->gps == RUBRAVIEW_EXIFEDIT_SET && !gone) {
        uint8_t p[4];
        ent_t *have = ent_find(zero, TAG_GPS);
        uint16_t type = have ? have->type : 4;
        w32(t, p, ifd_write(t, gps));
        ent_set(t, zero, TAG_GPS, type, 1, p);
    }
    if (zero->n == 0) {   /* an IFD must hold something: the orientation, as it is taken to be when absent */
        uint8_t one[2];
        w16(t, one, 1);
        ent_set(t, zero, 0x0112, 3, 1, one);
    }
    uint32_t at = ifd_write(t, zero);
    if (t->memory) { err = RUBRAVIEW_EXIFEDIT_TOO_BIG; goto done; }
    w32(t, t->b + 4, at);
    if (!zero_dropped(t, at)) { err = t->memory ? RUBRAVIEW_EXIFEDIT_MEMORY : RUBRAVIEW_EXIFEDIT_BROKEN; goto done; }
    err = RUBRAVIEW_EXIFEDIT_OK;
done:
    rubraview_free(zero);
    return err;
}

static bool block_open(tiff_t *t) {
    if (t->n < 14 || !((t->b[0] == 'I' && t->b[1] == 'I') || (t->b[0] == 'M' && t->b[1] == 'M'))) return false;
    t->be = t->b[0] == 'M';
    return g16(t, 2) == 42;
}

static bool has(const uint8_t *p, size_t n, const char *what) {
    size_t w = proven_cstr_len(what);
    for (size_t i = 0; i + w <= n; ++i) if (p[i] == (uint8_t)what[0] && proven_sys_mem_cmp(p + i, what, w) == 0) return true;
    return false;
}

/* A JPEG's MPF index: the first picture's size, corrected by what the Exif block grew. */
static bool mpf_fix(uint8_t *mp, size_t n, int64_t grew) {
    tiff_t t = { .b = mp, .n = n };
    if (n < 14 || !((mp[0] == 'I' && mp[1] == 'I') || (mp[0] == 'M' && mp[1] == 'M'))) return false;
    t.be = mp[0] == 'M';
    uint32_t at = g32(&t, 4);
    if (!in(&t, at, 2)) return false;
    size_t count = g16(&t, at);
    if (!in(&t, at, 2 + (uint64_t)count * 12)) return false;
    for (size_t i = 0; i < count; ++i) {
        size_t p = at + 2 + i * 12;
        if (g16(&t, p) != 0xB002) continue;
        uint32_t size = g32(&t, p + 4), off = g32(&t, p + 8);
        if (size < 16 || !in(&t, off, size) || g32(&t, off + 8) != 0) return false;
        w32(&t, t.b + off + 4, (uint32_t)((int64_t)g32(&t, off + 4) + grew));
        return true;
    }
    return false;
}

static rubraview_exifedit_result_t jpeg_edit(const uint8_t *f, size_t size, const rubraview_exifedit_t *edit) {
    rubraview_exifedit_result_t r = { .err = RUBRAVIEW_EXIFEDIT_BROKEN };
    size_t pos = 2, after_app0 = 2, seg = 0, seg_end = 0, mpf = 0, mpf_n = 0;
    for (;;) {
        if (pos + 4 > size || f[pos] != 0xFF) return r;
        uint8_t c = f[pos + 1];
        if (c == 0xFF) { pos++; continue; }                   /* fill */
        if (c == 0xDA) break;
        if (c == 0xD9 || c == 0x01 || (c >= 0xD0 && c <= 0xD8)) return r;
        size_t len = (size_t)(f[pos + 2] << 8 | f[pos + 3]);
        if (len < 2 || pos + 2 + len > size) return r;
        const uint8_t *p = f + pos + 4;
        size_t pn = len - 2;
        if (c == 0xE0 && pos == after_app0) after_app0 = pos + 2 + len;
        if (c == 0xE1 && pn >= 6 && proven_sys_mem_cmp(p, "Exif\0\0", 6) == 0) {
            if (seg) return r;                                /* two of them: which one is read is anyone's guess */
            seg = pos;
            seg_end = pos + 2 + len;
        } else if (c == 0xE1 && pn > 29 && proven_sys_mem_cmp(p, "http://ns.adobe.com/xap/1.0/", 28) == 0) {
            if (has(p, pn, "GPSLatitude")) r.xmp_has_gps = true;
        } else if (c == 0xE2 && pn > 4 && proven_sys_mem_cmp(p, "MPF\0", 4) == 0 && !mpf) { mpf = pos + 8; mpf_n = pn - 4; }
        pos += 2 + len;
    }
    tiff_t t = { .cap = 65527 };                              /* 65535 - the length's 2 and "Exif\0\0" */
    size_t had = seg ? seg_end - seg - 10 : 0;
    if (!seg) {
        if (edit->date == RUBRAVIEW_EXIFEDIT_SHIFT) { r.err = RUBRAVIEW_EXIFEDIT_NO_DATE; return r; }
        if (edit->date != RUBRAVIEW_EXIFEDIT_SET && edit->gps != RUBRAVIEW_EXIFEDIT_SET) { r.err = RUBRAVIEW_EXIFEDIT_NOTHING; return r; }
    }
    t.b = rubraview_alloc_zero(1, t.cap);
    if (!t.b) { r.err = RUBRAVIEW_EXIFEDIT_MEMORY; return r; }
    if (seg) { proven_sys_mem_copy(t.b, f + seg + 10, had); t.n = had; }
    else {   /* a block of its own: the orientation alone */
        static const uint8_t EMPTY[26] = { 'I', 'I', 42, 0, 8, 0, 0, 0, 1, 0, 0x12, 1, 3, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0 };
        proven_sys_mem_copy(t.b, EMPTY, sizeof EMPTY);
        t.n = sizeof EMPTY;
    }
    r.err = block_open(&t) ? block_edit(&t, edit) : RUBRAVIEW_EXIFEDIT_BROKEN;
    if (r.err == RUBRAVIEW_EXIFEDIT_OK && seg && t.n == had && proven_sys_mem_cmp(t.b, f + seg + 10, had) == 0) r.err = RUBRAVIEW_EXIFEDIT_NOTHING;
    if (r.err == RUBRAVIEW_EXIFEDIT_OK) {
        size_t at = seg ? seg : after_app0, rest = seg ? seg_end : after_app0;
        int64_t grew = (int64_t)(t.n + 10) - (int64_t)(rest - at);
        r.size = at + 10 + t.n + (size - rest);
        r.data = rubraview_alloc(r.size);
        if (!r.data) r.err = RUBRAVIEW_EXIFEDIT_MEMORY;
        else {
            uint8_t *o = r.data;
            proven_sys_mem_copy(o, f, at);
            o += at;
            *o++ = 0xFF; *o++ = 0xE1;
            *o++ = (uint8_t)((t.n + 8) >> 8); *o++ = (uint8_t)(t.n + 8);
            proven_sys_mem_copy(o, "Exif\0\0", 6);
            o += 6;
            proven_sys_mem_copy(o, t.b, t.n);
            o += t.n;
            proven_sys_mem_copy(o, f + rest, size - rest);
            if (mpf && grew != 0 && (mpf < rest || !mpf_fix(r.data + (size_t)((int64_t)mpf + grew), mpf_n, grew))) {
                rubraview_free(r.data);
                r.data = NULL;
                r.err = RUBRAVIEW_EXIFEDIT_BROKEN;
            }
        }
    }
    rubraview_free(t.b); rubraview_free(t.used); rubraview_free(t.drop);
    return r;
}

static rubraview_exifedit_result_t tiff_edit(const uint8_t *f, size_t size, const rubraview_exifedit_t *edit) {
    rubraview_exifedit_result_t r = { .err = RUBRAVIEW_EXIFEDIT_MEMORY };
    tiff_t t = { .n = size, .cap = size + 65536 };
    t.b = rubraview_alloc(t.cap);
    if (!t.b) return r;
    proven_sys_mem_copy(t.b, f, size);
    r.err = block_open(&t) ? block_edit(&t, edit) : RUBRAVIEW_EXIFEDIT_KIND;
    if (r.err == RUBRAVIEW_EXIFEDIT_OK && t.n == size && proven_sys_mem_cmp(t.b, f, size) == 0) r.err = RUBRAVIEW_EXIFEDIT_NOTHING;
    if (r.err == RUBRAVIEW_EXIFEDIT_OK) { r.data = t.b; r.size = t.n; }
    else rubraview_free(t.b);
    rubraview_free(t.used); rubraview_free(t.drop);
    return r;
}

rubraview_exifedit_result_t rubraview_exifedit_apply(proven_mem_view_t file, const rubraview_exifedit_t *edit) {
    const uint8_t *f = (const uint8_t *)file.ptr;
    rubraview_exifedit_result_t r = { .err = RUBRAVIEW_EXIFEDIT_VALUE };
    char again[20];
    if (edit->date == RUBRAVIEW_EXIFEDIT_SET && (edit->when[19] != '\0' ||
        !rubraview_exifedit_date((proven_u8str_view_t){ (const proven_byte_t *)edit->when, 19 }, again) || proven_sys_mem_cmp(again, edit->when, 20) != 0)) return r;
    if (edit->gps == RUBRAVIEW_EXIFEDIT_SHIFT) return r;
    if (edit->gps == RUBRAVIEW_EXIFEDIT_SET && !(fabs(edit->latitude) <= 90.0 && fabs(edit->longitude) <= 180.0 &&
        (!edit->has_altitude || fabs(edit->altitude) <= 100000.0))) return r;
    if (edit->date == RUBRAVIEW_EXIFEDIT_KEEP && edit->gps == RUBRAVIEW_EXIFEDIT_KEEP) { r.err = RUBRAVIEW_EXIFEDIT_NOTHING; return r; }
    if (file.size > RUBRAVIEW_EXIFEDIT_MAX) { r.err = RUBRAVIEW_EXIFEDIT_TOO_BIG; return r; }
    if (file.size > 4 && f[0] == 0xFF && f[1] == 0xD8) return jpeg_edit(f, file.size, edit);
    if (file.size > 14 && ((f[0] == 'I' && f[1] == 'I') || (f[0] == 'M' && f[1] == 'M'))) return tiff_edit(f, file.size, edit);
    r.err = RUBRAVIEW_EXIFEDIT_KIND;
    return r;
}

/* ---- what is typed ---- */

static bool leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static int month_days(int y, int m) {
    static const int D[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return D[m - 1] + (m == 2 && leap(y) ? 1 : 0);
}
static bool digits(proven_u8str_view_t v, size_t *i, int n, int *out) {
    *out = 0;
    for (int k = 0; k < n; ++k, ++*i) {
        if (*i >= v.size || v.ptr[*i] < '0' || v.ptr[*i] > '9') return false;
        *out = *out * 10 + (v.ptr[*i] - '0');
    }
    return true;
}
static void two(char *p, int v) { p[0] = (char)('0' + v / 10); p[1] = (char)('0' + v % 10); }
static void date_put(char out[20], int y, int mo, int d, int h, int mi, int s) {
    two(out, y / 100); two(out + 2, y % 100);
    out[4] = out[7] = ':'; two(out + 5, mo); two(out + 8, d);
    out[10] = ' '; two(out + 11, h); out[13] = ':'; two(out + 14, mi); out[16] = ':'; two(out + 17, s);
    out[19] = '\0';
}
static proven_u8str_view_t trim(proven_u8str_view_t v) {
    while (v.size && v.ptr[0] == ' ') { v.ptr++; v.size--; }
    while (v.size && v.ptr[v.size - 1] == ' ') v.size--;
    return v;
}
static bool date_parse(proven_u8str_view_t v, int f[6]) {
    size_t i = 0;
    f[3] = f[4] = f[5] = 0;
    if (!digits(v, &i, 4, &f[0])) return false;
    for (int k = 1; k < 3; ++k) {
        if (i >= v.size || (v.ptr[i] != '-' && v.ptr[i] != ':' && v.ptr[i] != '.' && v.ptr[i] != '/')) return false;
        i++;
        if (!digits(v, &i, 2, &f[k])) return false;
    }
    if (i < v.size) {
        if (v.ptr[i] != ' ' && v.ptr[i] != 'T') return false;
        i++;
        if (!digits(v, &i, 2, &f[3]) || i >= v.size || v.ptr[i++] != ':' || !digits(v, &i, 2, &f[4])) return false;
        if (i < v.size && (v.ptr[i++] != ':' || !digits(v, &i, 2, &f[5]))) return false;
    }
    return i == v.size && f[0] >= 1 && f[1] >= 1 && f[1] <= 12 && f[2] >= 1 && f[2] <= month_days(f[0], f[1]) && f[3] < 24 && f[4] < 60 && f[5] < 60;
}
bool rubraview_exifedit_date(proven_u8str_view_t typed, char out[20]) {
    int f[6];
    if (!date_parse(trim(typed), f)) return false;
    date_put(out, f[0], f[1], f[2], f[3], f[4], f[5]);
    return true;
}

/* Days from 1 January of year 1. */
static int64_t day_no(int y, int m, int d) {
    int64_t p = y - 1, n = p * 365 + p / 4 - p / 100 + p / 400;
    for (int k = 1; k < m; ++k) n += month_days(y, k);
    return n + d - 1;
}
bool rubraview_exifedit_date_moved(const char when[20], int64_t seconds, char out[20]) {
    int f[6];
    if (!date_parse((proven_u8str_view_t){ (const proven_byte_t *)when, 19 }, f) || seconds > 400000000000ll || seconds < -400000000000ll) return false;
    int64_t t = day_no(f[0], f[1], f[2]) * 86400 + f[3] * 3600 + f[4] * 60 + f[5] + seconds;
    if (t < 0 || t >= day_no(9999, 12, 31) * 86400 + 86400) return false;
    int64_t day = t / 86400, s = t % 86400;
    int y = (int)(day / 366) + 1, m = 1;
    while (y < 9999 && day_no(y + 1, 1, 1) <= day) y++;
    while (m < 12 && day_no(y, m + 1, 1) <= day) m++;
    date_put(out, y, m, (int)(day - day_no(y, m, 1)) + 1, (int)(s / 3600), (int)(s / 60 % 60), (int)(s % 60));
    return true;
}

bool rubraview_exifedit_shift(proven_u8str_view_t typed, int64_t *seconds) {
    proven_u8str_view_t v = trim(typed);
    int64_t sign = 1, total = 0;
    size_t i = 0;
    bool any = false;
    if (v.size && (v.ptr[0] == '+' || v.ptr[0] == '-')) { sign = v.ptr[0] == '-' ? -1 : 1; i = 1; }
    while (i < v.size) {
        while (i < v.size && v.ptr[i] == ' ') i++;
        int64_t n = 0;
        size_t from = i;
        while (i < v.size && v.ptr[i] >= '0' && v.ptr[i] <= '9' && n < 1000000000) n = n * 10 + (v.ptr[i++] - '0');
        if (i == from) return false;
        while (i < v.size && v.ptr[i] == ' ') i++;
        if (i >= v.size) return false;
        char u = rubraview_ascii_lower((char)v.ptr[i++]);
        int64_t k = u == 'd' ? 86400 : u == 'h' ? 3600 : u == 'm' ? 60 : u == 's' ? 1 : 0;
        if (k == 0) return false;
        total += n * k;
        any = true;
        if (total > 315576000) return false;
    }
    if (!any || total == 0) return false;
    *seconds = sign * total;
    return true;
}

static bool number(proven_u8str_view_t v, size_t *i, double *out) {
    double n = 0.0, unit = 1.0;
    bool minus = false, any = false;
    if (*i < v.size && (v.ptr[*i] == '-' || v.ptr[*i] == '+')) minus = v.ptr[(*i)++] == '-';
    for (; *i < v.size && v.ptr[*i] >= '0' && v.ptr[*i] <= '9' && n < 1e9; ++*i) { n = n * 10.0 + (v.ptr[*i] - '0'); any = true; }
    if (*i < v.size && v.ptr[*i] == '.')
        for (++*i; *i < v.size && v.ptr[*i] >= '0' && v.ptr[*i] <= '9'; ++*i) { unit /= 10.0; n += unit * (v.ptr[*i] - '0'); any = true; }
    *out = minus ? -n : n;
    return any;
}
static bool half(proven_u8str_view_t v, size_t *i, double *out, char plus, char minus_letter) {
    if (!number(v, i, out)) return false;
    if (*i + 1 < v.size && v.ptr[*i] == 0xC2 && v.ptr[*i + 1] == 0xB0) *i += 2;   /* ° */
    size_t k = *i;
    while (k < v.size && v.ptr[k] == ' ') k++;
    char c = k < v.size ? (char)(v.ptr[k] & 0xDF) : 0;
    if (c == plus || c == minus_letter) { if (*out < 0) return false; if (c == minus_letter) *out = -*out; *i = k + 1; }
    return true;
}
static bool gap(proven_u8str_view_t v, size_t *i) {
    size_t from = *i;
    while (*i < v.size && v.ptr[*i] == ' ') ++*i;
    if (*i < v.size && v.ptr[*i] == ',') ++*i;
    while (*i < v.size && v.ptr[*i] == ' ') ++*i;
    return *i > from;
}
bool rubraview_exifedit_place(proven_u8str_view_t typed, double *latitude, double *longitude, bool *has_altitude, double *altitude) {
    proven_u8str_view_t v = trim(typed);
    size_t i = 0;
    *has_altitude = false;
    *altitude = 0.0;
    if (!half(v, &i, latitude, 'N', 'S') || !gap(v, &i) || !half(v, &i, longitude, 'E', 'W')) return false;
    if (i < v.size) {
        if (!gap(v, &i) || !number(v, &i, altitude)) return false;
        if (i < v.size && (v.ptr[i] | 0x20) == 'm') i++;
        *has_altitude = true;
    }
    return i == v.size && fabs(*latitude) <= 90.0 && fabs(*longitude) <= 180.0 && fabs(*altitude) <= 100000.0;
}
