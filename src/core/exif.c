#include "rubraview/core.h"
#include "rubraview/exif.h"
#include "rubraview/utf8.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define JPEG_MARKER_SOI 0xD8
#define JPEG_MARKER_EOI 0xD9
#define JPEG_MARKER_SOS 0xDA
#define JPEG_MARKER_APP1 0xE1
#define JPEG_MARKER_APP13 0xED

static uint16_t rd_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

typedef struct jpeg_marker_iter {
    const uint8_t *data;
    size_t size;
    size_t pos; /* offset of the next 0xFF marker byte to read */
} jpeg_marker_iter_t;

typedef struct jpeg_marker {
    uint8_t code;
    size_t  segment_start; /* offset of the 0xFF byte */
    size_t  payload_start; /* offset of the first payload byte, valid only if has_length */
    size_t  payload_len;   /* length field minus the 2 length bytes themselves */
    size_t  segment_end;   /* one past this segment's last byte; where iteration resumes */
    bool    has_length;
    bool    ok;            /* false: the buffer ended or was malformed here; iteration must stop */
} jpeg_marker_t;

/* Markers with no following length field: TEM (0x01) and the restart
   markers RST0-7 (0xD0-0xD7); EOI (0xD9) is also length-less but is
   handled as a stop condition by callers rather than "no length". */
static bool marker_has_no_length(uint8_t code) {
    return code == 0x01 || (code >= 0xD0 && code <= 0xD7);
}

static jpeg_marker_t jpeg_next_marker(jpeg_marker_iter_t *it) {
    jpeg_marker_t m = {0};

    if (it->pos + 2 > it->size || it->data[it->pos] != 0xFF) {
        return m; /* ok=false */
    }

    uint8_t code = it->data[it->pos + 1];
    m.code = code;
    m.segment_start = it->pos;

    if (code == JPEG_MARKER_EOI || marker_has_no_length(code)) {
        m.has_length = false;
        m.segment_end = it->pos + 2;
        m.ok = true;
        it->pos = m.segment_end;
        return m;
    }

    if (it->pos + 4 > it->size) return m; /* ok=false: truncated before the length field */

    uint16_t length = rd_be16(it->data + it->pos + 2);
    if (length < 2 || it->pos + 2 + length > it->size) return m; /* ok=false */

    m.has_length = true;
    m.payload_start = it->pos + 4;
    m.payload_len = (size_t)length - 2;
    m.segment_end = it->pos + 2 + length;
    m.ok = true;
    it->pos = m.segment_end;
    return m;
}

static uint16_t tiff_u16(const uint8_t *p, bool big_endian) {
    return big_endian ? (uint16_t)(((uint16_t)p[0] << 8) | p[1])
                       : (uint16_t)(((uint16_t)p[1] << 8) | p[0]);
}

static bool tiff_read_u16(proven_mem_view_t base_view, size_t off, bool big_endian, uint16_t *out) {
    const uint8_t *base = (const uint8_t *)base_view.ptr;
    size_t base_len = (size_t)base_view.size;
    if (off + 2 > base_len) return false;
    *out = tiff_u16(base + off, big_endian);
    return true;
}

static bool tiff_read_u32(proven_mem_view_t base_view, size_t off, bool big_endian, uint32_t *out) {
    const uint8_t *base = (const uint8_t *)base_view.ptr;
    size_t base_len = (size_t)base_view.size;
    if (off + 4 > base_len) return false;
    *out = big_endian
        ? ((uint32_t)base[off] << 24) | ((uint32_t)base[off + 1] << 16) | ((uint32_t)base[off + 2] << 8) | base[off + 3]
        : ((uint32_t)base[off + 3] << 24) | ((uint32_t)base[off + 2] << 16) | ((uint32_t)base[off + 1] << 8) | base[off];
    return true;
}

/* `base` points at the start of the TIFF header (right after "Exif\0\0"),
   bounded to base_len bytes (the remainder of the APP1 payload). */
static int32_t orientation_from_tiff(proven_mem_view_t base_view) {
    const uint8_t *base = (const uint8_t *)base_view.ptr;
    size_t base_len = (size_t)base_view.size;
    if (base_len < 8) return 1;

    bool big_endian;
    if (base[0] == 'I' && base[1] == 'I') big_endian = false;
    else if (base[0] == 'M' && base[1] == 'M') big_endian = true;
    else return 1;

    uint16_t magic;
    if (!tiff_read_u16(rubraview_mem_view(base, base_len), 2, big_endian, &magic) || magic != 42) return 1;

    uint32_t ifd0_off;
    if (!tiff_read_u32(rubraview_mem_view(base, base_len), 4, big_endian, &ifd0_off)) return 1;

    uint16_t entry_count;
    if (!tiff_read_u16(rubraview_mem_view(base, base_len), ifd0_off, big_endian, &entry_count)) return 1;

    for (uint16_t i = 0; i < entry_count; ++i) {
        size_t entry_off = (size_t)ifd0_off + 2 + (size_t)i * 12;
        uint16_t tag;
        if (!tiff_read_u16(rubraview_mem_view(base, base_len), entry_off, big_endian, &tag)) return 1;
        if (tag == 0x0112) {
            uint16_t value;
            if (!tiff_read_u16(rubraview_mem_view(base, base_len), entry_off + 8, big_endian, &value)) return 1;
            return (value >= 1 && value <= 8) ? (int32_t)value : 1;
        }
    }
    return 1;
}

int32_t rubraview_exif_tiff_orientation(proven_mem_view_t tiff_view) {
    const uint8_t *tiff = (const uint8_t *)tiff_view.ptr;
    size_t size = (size_t)tiff_view.size;
    return tiff ? orientation_from_tiff(rubraview_mem_view(tiff, size)) : 1;
}

int32_t rubraview_exif_read_orientation(proven_mem_view_t jpeg_view) {
    const uint8_t *jpeg = (const uint8_t *)jpeg_view.ptr;
    size_t size = (size_t)jpeg_view.size;
    if (!jpeg || size < 2 || jpeg[0] != 0xFF || jpeg[1] != JPEG_MARKER_SOI) return 1;

    jpeg_marker_iter_t it = { .data = jpeg, .size = size, .pos = 2 };
    while (true) {
        jpeg_marker_t m = jpeg_next_marker(&it);
        if (!m.ok) break;

        if (m.code == JPEG_MARKER_APP1 && m.has_length && m.payload_len >= 6 &&
            proven_sys_mem_cmp(jpeg + m.payload_start, "Exif\0\0", 6) == 0) {
            return orientation_from_tiff(rubraview_mem_view(jpeg + m.payload_start + 6, m.payload_len - 6));
        }

        if (m.code == JPEG_MARKER_SOS || m.code == JPEG_MARKER_EOI) break;
    }
    return 1;
}

rubraview_jpeg_strip_result_t rubraview_jpeg_privacy_strip(proven_arena_t *arena, proven_mem_view_t jpeg_view) {
    const uint8_t *jpeg = (const uint8_t *)jpeg_view.ptr;
    size_t size = (size_t)jpeg_view.size;
    rubraview_jpeg_strip_result_t result = {0};
    result.data = PROVEN_LIT("");

    if (!arena || !jpeg || size < 2 || jpeg[0] != 0xFF || jpeg[1] != JPEG_MARKER_SOI) {
        return result;
    }

    proven_result_mem_mut_t res = proven_arena_alloc(arena, size); /* output is never larger than input */
    if (!proven_is_ok(res.err)) return result;
    uint8_t *out = res.value.ptr;
    size_t out_pos = 0;

    proven_sys_mem_copy(out, jpeg, 2);
    out_pos = 2;

    jpeg_marker_iter_t it = { .data = jpeg, .size = size, .pos = 2 };
    while (true) {
        jpeg_marker_t m = jpeg_next_marker(&it);
        if (!m.ok) break;

        bool strip_this = false;
        if (m.code == JPEG_MARKER_APP1 && m.has_length) {
            if (m.payload_len >= 6 && proven_sys_mem_cmp(jpeg + m.payload_start, "Exif\0\0", 6) == 0) {
                strip_this = true;
                result.stripped_exif = true;
            } else if (m.payload_len >= 29 && proven_sys_mem_cmp(jpeg + m.payload_start, "http://ns.adobe.com/xap/1.0/\0", 29) == 0) {
                strip_this = true;
                result.stripped_xmp = true;
            }
        } else if (m.code == JPEG_MARKER_APP13) {
            strip_this = true;
            result.stripped_iptc = true;
        }

        if (!strip_this) {
            size_t seg_len = m.segment_end - m.segment_start;
            proven_sys_mem_copy(out + out_pos, jpeg + m.segment_start, seg_len);
            out_pos += seg_len;
        }

        if (m.code == JPEG_MARKER_SOS || m.code == JPEG_MARKER_EOI) break;
    }

    if (it.pos < size) {
        size_t tail_len = size - it.pos;
        proven_sys_mem_copy(out + out_pos, jpeg + it.pos, tail_len);
        out_pos += tail_len;
    }

    proven_result_mem_mut_t shrunk = proven_arena_realloc_aligned(arena, out, size, out_pos, PROVEN_DEFAULT_ALIGNMENT);
    uint8_t *final_ptr = proven_is_ok(shrunk.err) ? shrunk.value.ptr : out;

    result.data = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)final_ptr, .size = out_pos };
    return result;
}

/* ---- RV-334: what still shows the whole picture after a cut ---- */

static uint32_t tiff_get(const uint8_t *p, int bytes, bool little) {
    uint32_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= (uint32_t)p[little ? i : bytes - 1 - i] << (8 * i);
    return v;
}

/* The EXIF block's preview: IFD0's link to IFD1 cut, IFD1's entries and the preview's bytes cleared. */
void rubraview_exif_forget_preview(proven_mem_mut_t tiff) {
    uint8_t *t = (uint8_t *)tiff.ptr;
    size_t size = tiff.size;
    if (!t || size < 8) return;
    bool little = t[0] == 'I' && t[1] == 'I';
    if (!little && !(t[0] == 'M' && t[1] == 'M')) return;
    size_t ifd0 = tiff_get(t + 4, 4, little);
    if (ifd0 > size - 2) return;
    size_t link = ifd0 + 2 + (size_t)tiff_get(t + ifd0, 2, little) * 12;
    if (link > size - 4) return;
    size_t ifd1 = tiff_get(t + link, 4, little);
    proven_sys_mem_set(t + link, 0, 4);
    if (ifd1 < 8 || ifd1 > size - 2) return;
    size_t n = tiff_get(t + ifd1, 2, little);
    if (n > (size - ifd1 - 2) / 12) n = (size - ifd1 - 2) / 12;
    size_t at = 0, length = 0;
    for (size_t i = 0; i < n; ++i) {
        const uint8_t *e = t + ifd1 + 2 + i * 12;
        uint32_t tag = tiff_get(e, 2, little), kind = tiff_get(e + 2, 2, little);
        uint32_t v = tiff_get(e + 8, kind == 3 ? 2 : 4, little);
        if (tag == 0x0201 || tag == 0x0111) at = v;             /* a JPEG preview, or rows of plain pixels */
        if (tag == 0x0202 || tag == 0x0117) length = v;
    }
    /* never over the header or IFD0's own directory, whatever the file says */
    if (at >= link + 4 && at < size) proven_sys_mem_set(t + at, 0, length < size - at ? length : size - at);
}

/* xmpGImg:image's base64, as an element or an attribute, written over with spaces. */
void rubraview_xmp_forget_preview(proven_mem_mut_t xmp) {
    static const char NAME[] = "xmpGImg:image";
    const size_t len = sizeof NAME - 1;
    uint8_t *p = (uint8_t *)xmp.ptr;
    size_t n = p ? xmp.size : 0;
    for (size_t i = 0; len < n && i < n - len; ++i) {
        if (p[i] != 'x' || proven_sys_mem_cmp(p + i, NAME, len) != 0) continue;
        size_t at = i + len;
        while (at < n && (p[at] == ' ' || p[at] == '=')) at++;
        if (at >= n) return;
        uint8_t end = p[at] == '>' ? '<' : p[at];
        if (p[at] != '>' && p[at] != '"' && p[at] != '\'') continue;
        for (at++; at < n && p[at] != end; ++at) p[at] = ' ';
        i = at - 1;
    }
}

/* Photoshop's resources: "8BIM", a number, a name padded to even, a size, the bytes padded to even; 1033 and 1036 are previews. */
void rubraview_app13_forget_preview(proven_mem_mut_t app13) {
    uint8_t *p = (uint8_t *)app13.ptr;
    size_t n = p ? app13.size : 0, at = 14;
    if (n < 14 || proven_sys_mem_cmp(p, "Photoshop 3.0\0", 14) != 0) return;
    while (n - at >= 12 && proven_sys_mem_cmp(p + at, "8BIM", 4) == 0) {
        uint32_t id = tiff_get(p + at + 4, 2, false);
        size_t name = ((size_t)p[at + 6] + 2) & ~(size_t)1;
        if (name + 4 > n - at - 6) return;
        size_t body = at + 6 + name + 4, size = tiff_get(p + body - 4, 4, false);
        if (size > n - body) size = n - body;
        if (id == 1033 || id == 1036) proven_sys_mem_set(p + body, 0, size);
        at = body + size + (size & 1);
        if (at > n) return;
    }
}

static bool bytes_hold(const uint8_t *p, size_t n, const char *word, size_t len) {
    for (size_t i = 0; len <= n && i <= n - len; ++i) if (proven_sys_mem_cmp(p + i, word, len) == 0) return true;
    return false;
}

size_t rubraview_jpeg_forget_previews(proven_mem_mut_t jpeg) {
    uint8_t *b = (uint8_t *)jpeg.ptr;
    size_t size = jpeg.size;
    if (!b || size < 4 || b[0] != 0xFF || b[1] != JPEG_MARKER_SOI) return 0;
    /* first only looked at: a file it cannot walk to its picture is left as it is */
    jpeg_marker_iter_t it = { .data = b, .size = size, .pos = 2 };
    bool scan = false;
    while (!scan) {
        jpeg_marker_t m = jpeg_next_marker(&it);
        if (!m.ok || m.code == JPEG_MARKER_EOI) return 0;
        scan = m.code == JPEG_MARKER_SOS;
    }
    size_t out = 2;
    it = (jpeg_marker_iter_t){ .data = b, .size = size, .pos = 2 };
    for (;;) {
        jpeg_marker_t m = jpeg_next_marker(&it);
        if (!m.ok) break;   /* not reached: walked above */
        uint8_t *p = b + m.payload_start;
        size_t n = m.has_length ? m.payload_len : 0;
        bool drop = false;
        #define STARTS(text) (n >= sizeof(text) - 1 && proven_sys_mem_cmp(p, text, sizeof(text) - 1) == 0)
        #define HOLDS(text) bytes_hold(p, n, text, sizeof(text) - 1)
        if (m.code == JPEG_MARKER_APP1) {
            if (STARTS("Exif\0\0")) rubraview_exif_forget_preview(rubraview_mem_mut(p + 6, n - 6));
            else if (STARTS("http://ns.adobe.com/xmp/extension/")) drop = true;
            else if (STARTS("http://ns.adobe.com/xap/1.0/")) {
                drop = HOLDS("hdr-gain-map") || HOLDS("photos/1.0/container");
                if (!drop) rubraview_xmp_forget_preview(rubraview_mem_mut(p, n));
            }
        } else if (m.code == 0xE2) {
            drop = STARTS("MPF\0");
        } else if (m.code == JPEG_MARKER_APP13) {
            rubraview_app13_forget_preview(rubraview_mem_mut(p, n));
        }
        #undef STARTS
        #undef HOLDS
        if (!drop) {
            size_t len = m.segment_end - m.segment_start;
            if (out != m.segment_start) proven_sys_mem_move(b + out, b + m.segment_start, len);
            out += len;
        }
        if (m.code == JPEG_MARKER_SOS) break;
    }
    size_t rest = size - it.pos;
    if (out != it.pos) proven_sys_mem_move(b + out, b + it.pos, rest);
    return out + rest;
}

/* ---- the whole EXIF block (owner, 2026-09-29: the information window) ---- */

typedef struct tiff_ctx {
    const uint8_t *base;
    size_t len;
    bool be;
} tiff_ctx_t;

static size_t type_size(uint16_t type) {
    switch (type) {
        case 1: case 2: case 6: case 7: return 1;
        case 3: case 8: return 2;
        case 4: case 9: case 11: return 4;
        case 5: case 10: case 12: return 8;
        default: return 0;
    }
}

/* Where an entry's value is, and how many bytes it has; false when it runs
   out of the block. */
static bool entry_value(const tiff_ctx_t *t, size_t entry, uint16_t *type, uint32_t *count, size_t *at, size_t *bytes) {
    uint32_t c = 0, off = 0;
    if (!tiff_read_u16(rubraview_mem_view(t->base, t->len), entry + 2, t->be, type) ||
        !tiff_read_u32(rubraview_mem_view(t->base, t->len), entry + 4, t->be, &c)) return false;
    size_t unit = type_size(*type);
    if (unit == 0 || c == 0 || c > 0x10000u) return false;
    size_t n = unit * (size_t)c;
    if (n <= 4) { *at = entry + 8; }
    else {
        if (!tiff_read_u32(rubraview_mem_view(t->base, t->len), entry + 8, t->be, &off)) return false;
        *at = off;
    }
    if (*at > t->len || n > t->len - *at) return false;
    *count = c;
    *bytes = n;
    return true;
}

static uint32_t entry_uint(const tiff_ctx_t *t, size_t entry) {
    uint16_t type; uint32_t count; size_t at, bytes;
    if (!entry_value(t, entry, &type, &count, &at, &bytes)) return 0;
    uint16_t v16; uint32_t v32;
    if (type == 3 && tiff_read_u16(rubraview_mem_view(t->base, t->len), at, t->be, &v16)) return v16;
    if ((type == 4 || type == 9) && tiff_read_u32(rubraview_mem_view(t->base, t->len), at, t->be, &v32)) return v32;
    if (type == 1 || type == 7) return t->base[at];
    return 0;
}

/* The `index`th rational of an entry: false when there is none or it
   divides by nothing. Signed for SRATIONAL. */
static bool entry_rational(const tiff_ctx_t *t, size_t entry, uint32_t index, double *out, uint32_t *num, uint32_t *den) {
    uint16_t type; uint32_t count; size_t at, bytes;
    if (!entry_value(t, entry, &type, &count, &at, &bytes) || (type != 5 && type != 10) || index >= count) return false;
    uint32_t n, d;
    if (!tiff_read_u32(rubraview_mem_view(t->base, t->len), at + index * 8, t->be, &n) ||
        !tiff_read_u32(rubraview_mem_view(t->base, t->len), at + index * 8 + 4, t->be, &d) || d == 0) return false;
    *out = type == 10 ? (double)(int32_t)n / (double)(int32_t)d : (double)n / (double)d;
    if (num) *num = n;
    if (den) *den = d;
    return true;
}

static void entry_text(const tiff_ctx_t *t, size_t entry, char *dst, size_t cap) {
    uint16_t type; uint32_t count; size_t at, bytes;
    dst[0] = '\0';
    if (!entry_value(t, entry, &type, &count, &at, &bytes) || (type != 2 && type != 7 && type != 1)) return;
    size_t n = 0;
    for (size_t i = 0; i < bytes && n + 1 < cap; ++i) {
        char c = (char)t->base[at + i];
        if (c == '\0') break;
        dst[n++] = (unsigned char)c < 0x20 ? ' ' : c;
    }
    while (n > 0 && dst[n - 1] == ' ') --n;
    dst[n] = '\0';
}

/* "2024:05:01 13:22:07" -> "2024-05-01 13:22:07" */
static void entry_date(const tiff_ctx_t *t, size_t entry, char *dst, size_t cap) {
    entry_text(t, entry, dst, cap);
    if (proven_cstr_len(dst) >= 10 && dst[4] == ':' && dst[7] == ':') { dst[4] = '-'; dst[7] = '-'; }
}

static bool entry_degrees(const tiff_ctx_t *t, size_t entry, double *out) {
    double d = 0, m = 0, sec = 0;
    if (!entry_rational(t, entry, 0, &d, NULL, NULL)) return false;
    (void)entry_rational(t, entry, 1, &m, NULL, NULL);
    (void)entry_rational(t, entry, 2, &sec, NULL, NULL);
    *out = d + m / 60.0 + sec / 3600.0;
    return true;
}

/* ExifVersion: four ASCII digits, "0231" -> "2.31". */
static void entry_version(const tiff_ctx_t *t, size_t entry, char *dst, size_t cap) {
    uint16_t type; uint32_t count; size_t at, bytes;
    dst[0] = '\0';
    if (!entry_value(t, entry, &type, &count, &at, &bytes) || bytes != 4 || cap < 6) return;
    const uint8_t *d = t->base + at;
    for (int i = 0; i < 4; ++i) if (d[i] < '0' || d[i] > '9') return;
    int major = (d[0] - '0') * 10 + (d[1] - '0');
    rubraview_fmt(dst, cap, "{}.{}{}", PROVEN_ARG((int)major), PROVEN_ARG((char)d[2]), PROVEN_ARG((char)d[3]));
    if (d[3] == '0' && dst[proven_cstr_len(dst) - 2] != '.') dst[proven_cstr_len(dst) - 1] = '\0';   /* "2.30" -> "2.3" */
}

/* Bytes as UTF-8 text in dst: kept when they are UTF-8, read as Latin-1
   when not; control characters become spaces, the end trimmed. */
static void text_utf8(proven_mem_view_t s_view, char *dst, size_t cap) {
    const uint8_t *s = (const uint8_t *)s_view.ptr;
    size_t n = (size_t)s_view.size;
    size_t pos = 0;
    if (cap == 0) return;
    while (n > 0 && s[n - 1] == 0) --n;
    bool utf8 = (proven_utf8_validate((proven_u8str_view_t){ (const proven_byte_t *)(const char*)s, n }, NULL) == PROVEN_OK);
    for (size_t i = 0; i < n;) {
        uint32_t cp;
        size_t used = 1;
        if (utf8) cp = rubraview_utf8_decode(rubraview_mem_view(s + i, n - i), &used);
        else cp = s[i];
        if (cp == 0) break;
        if (cp < 0x20 || cp == 0x7F) cp = ' ';
        proven_byte_t u[4];
        size_t k = proven_utf8_encode_one(cp, u);
        if (k == 0 || pos + k > cap - 1) break;
        proven_sys_mem_copy(dst + pos, u, k);
        pos += k;
        i += used;
    }
    while (pos > 0 && dst[pos - 1] == ' ') --pos;
    size_t lead = 0;
    while (lead < pos && dst[lead] == ' ') ++lead;
    if (lead) proven_sys_mem_move(dst, dst + lead, pos - lead);
    dst[pos - lead] = '\0';
}

/* UserComment: an 8-byte charset name, then the text. UNICODE is UTF-16
   in the block's byte order; ASCII and an undefined charset are read as
   UTF-8 or Latin-1; JIS is left out (no JIS table here). */
static void entry_comment(const tiff_ctx_t *t, size_t entry, char *dst, size_t cap) {
    uint16_t type; uint32_t count; size_t at, bytes;
    dst[0] = '\0';
    if (!entry_value(t, entry, &type, &count, &at, &bytes) || bytes <= 8) return;
    const uint8_t *head = t->base + at, *d = head + 8;
    size_t n = bytes - 8;
    if (proven_sys_mem_cmp(head, "JIS", 3) == 0) return;
    if (proven_sys_mem_cmp(head, "UNICODE", 7) == 0) {
        size_t pos = 0;
        for (size_t i = 0; i + 1 < n;) {
            uint32_t u = t->be ? ((uint32_t)d[i] << 8 | d[i + 1]) : ((uint32_t)d[i + 1] << 8 | d[i]);
            i += 2;
            if (u == 0) break;
            if (u >= 0xD800 && u < 0xDC00 && i + 1 < n) {
                uint32_t lo = t->be ? ((uint32_t)d[i] << 8 | d[i + 1]) : ((uint32_t)d[i + 1] << 8 | d[i]);
                if (lo >= 0xDC00 && lo < 0xE000) { u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00); i += 2; }
            }
            if (u < 0x20) u = ' ';
            proven_byte_t b[4];
            size_t k = proven_utf8_encode_one(u, b);
            if (k == 0 || pos + k > cap - 1) break;
            proven_sys_mem_copy(dst + pos, b, k);
            pos += k;
        }
        while (pos > 0 && dst[pos - 1] == ' ') --pos;
        dst[pos] = '\0';
        return;
    }
    text_utf8(rubraview_mem_view(d, n), dst, cap);
}

enum { IFD_MAIN, IFD_EXIF, IFD_GPS };

static void read_ifd(const tiff_ctx_t *t, uint32_t at, int kind, rubraview_exif_info_t *x,
                     uint32_t *exif_ifd, uint32_t *gps_ifd) {
    uint16_t n;
    if (!tiff_read_u16(rubraview_mem_view(t->base, t->len), at, t->be, &n) || n > 1000) return;
    char lat_ref = 0, lon_ref = 0;
    bool have_lat = false, have_lon = false;
    double lat = 0, lon = 0;
    int alt_below = 0;
    char gps_day[16] = "", gps_clock[16] = "";
    for (uint16_t i = 0; i < n; ++i) {
        size_t e = (size_t)at + 2 + (size_t)i * 12;
        uint16_t tag;
        if (!tiff_read_u16(rubraview_mem_view(t->base, t->len), e, t->be, &tag)) return;
        double v;
        uint32_t num, den;
        char ref[4];
        if (kind == IFD_MAIN) {
            switch (tag) {
                case 0x010F: entry_text(t, e, x->make, sizeof(x->make)); break;
                case 0x0110: entry_text(t, e, x->model, sizeof(x->model)); break;
                case 0x0112: x->orientation = (int32_t)entry_uint(t, e); break;
                case 0x0131: entry_text(t, e, x->software, sizeof(x->software)); break;
                case 0x0132: entry_date(t, e, x->date_modified, sizeof(x->date_modified)); break;
                case 0x010E: entry_text(t, e, x->description, sizeof(x->description)); break;
                case 0x013B: entry_text(t, e, x->artist, sizeof(x->artist)); break;
                case 0x8298: entry_text(t, e, x->copyright, sizeof(x->copyright)); break;
                case 0x011A: if (entry_rational(t, e, 0, &v, NULL, NULL) && v > 0) { x->has_resolution = true; x->x_resolution = v; } break;
                case 0x011B: if (entry_rational(t, e, 0, &v, NULL, NULL) && v > 0) x->y_resolution = v; break;
                case 0x0128: x->resolution_unit = (uint16_t)entry_uint(t, e); break;
                case 0x8769: if (exif_ifd) *exif_ifd = entry_uint(t, e); break;
                case 0x8825: if (gps_ifd) *gps_ifd = entry_uint(t, e); break;
                default: break;
            }
        } else if (kind == IFD_EXIF) {
            switch (tag) {
                case 0x829A:
                    if (entry_rational(t, e, 0, &v, &num, &den)) { x->has_exposure = true; x->exposure_num = num; x->exposure_den = den; }
                    break;
                case 0x829D: if (entry_rational(t, e, 0, &v, NULL, NULL)) { x->has_fnumber = true; x->fnumber = v; } break;
                case 0x8827: x->iso = entry_uint(t, e); break;
                case 0x9003: entry_date(t, e, x->date_taken, sizeof(x->date_taken)); break;
                case 0x9204: if (entry_rational(t, e, 0, &v, NULL, NULL)) { x->has_bias = true; x->exposure_bias = v; } break;
                case 0x9209: x->has_flash = true; x->flash = (uint16_t)entry_uint(t, e); break;
                case 0x920A: if (entry_rational(t, e, 0, &v, NULL, NULL)) { x->has_focal = true; x->focal_mm = v; } break;
                case 0xA002: x->pixel_x = entry_uint(t, e); break;
                case 0xA003: x->pixel_y = entry_uint(t, e); break;
                case 0xA405: x->focal_35mm = entry_uint(t, e); break;
                case 0xA434: entry_text(t, e, x->lens, sizeof(x->lens)); break;
                case 0xA433: entry_text(t, e, x->lens_make, sizeof(x->lens_make)); break;
                case 0xA431: entry_text(t, e, x->serial, sizeof(x->serial)); break;
                case 0x9004: entry_date(t, e, x->date_digitized, sizeof(x->date_digitized)); break;
                case 0x9011: entry_text(t, e, x->offset_time, sizeof(x->offset_time)); break;
                case 0x8822: x->exposure_program = (uint16_t)entry_uint(t, e); break;
                case 0x9207: x->metering = (uint16_t)entry_uint(t, e); break;
                case 0xA403: x->white_balance = (uint16_t)(entry_uint(t, e) + 1); break;   /* 0 auto is stored as 1: 0 means not given */
                case 0xA402: x->exposure_mode = (uint16_t)(entry_uint(t, e) + 1); break;
                case 0xA406: x->scene_type = (uint16_t)(entry_uint(t, e) + 1); break;
                case 0xA001: x->color_space = (uint16_t)entry_uint(t, e); break;
                case 0xA404: if (entry_rational(t, e, 0, &v, NULL, NULL) && v > 0) { x->has_digital_zoom = true; x->digital_zoom = v; } break;
                case 0x9000: entry_version(t, e, x->exif_version, sizeof(x->exif_version)); break;
                case 0x9205:   /* APEX: f = 2^(v/2) */
                    if (entry_rational(t, e, 0, &v, NULL, NULL) && v >= 0 && v < 32) { x->has_max_aperture = true; x->max_aperture = pow(2.0, v / 2.0); }
                    break;
                case 0x9206:
                    if (entry_rational(t, e, 0, &v, &num, &den)) { x->has_subject_distance = true; x->subject_distance_m = num == 0xFFFFFFFFu ? -1.0 : v; }
                    break;
                case 0x9203: if (entry_rational(t, e, 0, &v, NULL, NULL)) { x->has_brightness = true; x->brightness = v; } break;
                case 0x9208: x->light_source = (uint16_t)(entry_uint(t, e) + 1); break;
                case 0xA408: x->contrast = (uint16_t)(entry_uint(t, e) + 1); break;
                case 0xA409: x->saturation = (uint16_t)(entry_uint(t, e) + 1); break;
                case 0xA40A: x->sharpness = (uint16_t)(entry_uint(t, e) + 1); break;
                case 0xA407: x->gain_control = (uint16_t)(entry_uint(t, e) + 1); break;
                case 0xA40C: x->distance_range = (uint16_t)(entry_uint(t, e) + 1); break;
                case 0xA401: x->custom_rendered = (uint16_t)(entry_uint(t, e) + 1); break;
                case 0xA217: x->sensing_method = (uint16_t)entry_uint(t, e); break;
                case 0xA300: x->file_source = (uint16_t)entry_uint(t, e); break;
                case 0xA420: entry_text(t, e, x->unique_id, sizeof(x->unique_id)); break;
                case 0xA430: entry_text(t, e, x->owner, sizeof(x->owner)); break;
                case 0x9286: entry_comment(t, e, x->user_comment, sizeof(x->user_comment)); break;
                case 0xA432:
                    x->has_lens_spec = entry_rational(t, e, 0, &x->lens_spec[0], NULL, NULL);
                    if (x->has_lens_spec) {
                        for (uint32_t k = 1; k < 4; ++k) if (!entry_rational(t, e, k, &x->lens_spec[k], NULL, NULL)) x->lens_spec[k] = 0;
                        if (x->lens_spec[0] <= 0) x->has_lens_spec = false;
                    }
                    break;
                default: break;
            }
        } else {
            switch (tag) {
                case 1: entry_text(t, e, ref, sizeof(ref)); lat_ref = ref[0]; break;
                case 2: have_lat = entry_degrees(t, e, &lat); break;
                case 3: entry_text(t, e, ref, sizeof(ref)); lon_ref = ref[0]; break;
                case 4: have_lon = entry_degrees(t, e, &lon); break;
                case 5: alt_below = (int)entry_uint(t, e); break;
                case 6:
                    if (entry_rational(t, e, 0, &v, NULL, NULL)) { x->has_altitude = true; x->altitude_m = v; }
                    break;
                case 7: {   /* hours, minutes, seconds, UTC */
                    double h = 0, m = 0, sec = 0;
                    if (entry_rational(t, e, 0, &h, NULL, NULL) && entry_rational(t, e, 1, &m, NULL, NULL) &&
                        entry_rational(t, e, 2, &sec, NULL, NULL) && h >= 0 && h < 24 && m >= 0 && m < 60 && sec >= 0 && sec < 61) {
                        rubraview_fmt(gps_clock, sizeof(gps_clock), "{:02}:{:02}:{:02}", PROVEN_ARG((int)h), PROVEN_ARG((int)m), PROVEN_ARG((int)sec));
                    }
                    break;
                }
                case 12: entry_text(t, e, ref, sizeof(ref)); x->speed_ref = ref[0]; break;
                case 13: if (entry_rational(t, e, 0, &v, NULL, NULL)) { x->has_speed = true; x->speed = v; } break;
                case 16: entry_text(t, e, ref, sizeof(ref)); x->direction_ref = ref[0]; break;
                case 17: if (entry_rational(t, e, 0, &v, NULL, NULL) && v >= 0 && v <= 360) { x->has_direction = true; x->direction = v; } break;
                case 29: entry_date(t, e, gps_day, sizeof(gps_day)); break;
                case 18: entry_text(t, e, x->gps_datum, sizeof(x->gps_datum)); break;
                default: break;
            }
        }
    }
    if (kind == IFD_GPS) {
        if (have_lat && have_lon) {
            x->has_gps = true;
            x->latitude = lat_ref == 'S' ? -lat : lat;
            x->longitude = lon_ref == 'W' ? -lon : lon;
        }
        if (x->has_altitude && alt_below == 1) x->altitude_m = -x->altitude_m;
        if (gps_day[0] && gps_clock[0]) rubraview_fmt(x->gps_time, sizeof(x->gps_time), "{:.10} {:.8} UTC", PROVEN_ARG(gps_day), PROVEN_ARG(gps_clock));
        else if (gps_clock[0]) rubraview_fmt(x->gps_time, sizeof(x->gps_time), "{:.8} UTC", PROVEN_ARG(gps_clock));
    }
}

static bool parse_tiff_block(proven_mem_view_t base_view, rubraview_exif_info_t *x) {
    const uint8_t *base = (const uint8_t *)base_view.ptr;
    size_t len = (size_t)base_view.size;
    if (len < 8) return false;
    tiff_ctx_t t = { .base = base, .len = len };
    if (base[0] == 'I' && base[1] == 'I') t.be = false;
    else if (base[0] == 'M' && base[1] == 'M') t.be = true;
    else return false;
    uint16_t magic;
    uint32_t ifd0;
    if (!tiff_read_u16(rubraview_mem_view(base, len), 2, t.be, &magic) || magic != 42 ||
        !tiff_read_u32(rubraview_mem_view(base, len), 4, t.be, &ifd0) || ifd0 < 8 || ifd0 >= len) return false;
    uint32_t exif_ifd = 0, gps_ifd = 0;
    read_ifd(&t, ifd0, IFD_MAIN, x, &exif_ifd, &gps_ifd);
    /* one level down, never back into IFD0 */
    if (exif_ifd >= 8 && exif_ifd < len && exif_ifd != ifd0) read_ifd(&t, exif_ifd, IFD_EXIF, x, NULL, NULL);
    if (gps_ifd >= 8 && gps_ifd < len && gps_ifd != ifd0 && gps_ifd != exif_ifd) read_ifd(&t, gps_ifd, IFD_GPS, x, NULL, NULL);
    x->found = true;
    return true;
}

static uint32_t rd_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool starts_exif(proven_mem_view_t p_view) {
    const uint8_t *p = (const uint8_t *)p_view.ptr;
    size_t n = (size_t)p_view.size;
    return n >= 6 && proven_sys_mem_cmp(p, "Exif\0\0", 6) == 0;
}

bool rubraview_exif_read(proven_mem_view_t data_view, rubraview_exif_info_t *out) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    if (!out) return false;
    proven_sys_mem_set(out, 0, sizeof(*out));
    if (!data || size < 8) return false;

    /* JPEG: the APP1 segment that starts "Exif\0\0" */
    if (data[0] == 0xFF && data[1] == JPEG_MARKER_SOI) {
        jpeg_marker_iter_t it = { .data = data, .size = size, .pos = 2 };
        for (;;) {
            jpeg_marker_t m = jpeg_next_marker(&it);
            if (!m.ok || m.code == JPEG_MARKER_SOS || m.code == JPEG_MARKER_EOI) break;
            if (m.code == JPEG_MARKER_APP1 && m.has_length && starts_exif(rubraview_mem_view(data + m.payload_start, m.payload_len))) {
                return parse_tiff_block(rubraview_mem_view(data + m.payload_start + 6, m.payload_len - 6), out);
            }
        }
        return false;
    }
    /* TIFF: the file is the block */
    if ((data[0] == 'I' && data[1] == 'I' && data[2] == 42 && data[3] == 0) ||
        (data[0] == 'M' && data[1] == 'M' && data[2] == 0 && data[3] == 42)) {
        return parse_tiff_block(rubraview_mem_view(data, size), out);
    }
    /* PNG: the eXIf chunk */
    if (size >= 8 && proven_sys_mem_cmp(data, "\x89PNG\r\n\x1a\n", 8) == 0) {
        size_t pos = 8;
        while (pos + 8 <= size) {
            uint32_t len = rd_be32(data + pos);
            if (len > size - pos - 8) break;
            if (proven_sys_mem_cmp(data + pos + 4, "eXIf", 4) == 0) {
                const uint8_t *b = data + pos + 8;
                return starts_exif(rubraview_mem_view(b, len)) ? parse_tiff_block(rubraview_mem_view(b + 6, len - 6), out) : parse_tiff_block(rubraview_mem_view(b, len), out);
            }
            if (proven_sys_mem_cmp(data + pos + 4, "IEND", 4) == 0) break;
            pos += 12u + len;
        }
        return false;
    }
    /* WebP: the EXIF chunk */
    if (size >= 12 && proven_sys_mem_cmp(data, "RIFF", 4) == 0 && proven_sys_mem_cmp(data + 8, "WEBP", 4) == 0) {
        size_t pos = 12;
        while (pos + 8 <= size) {
            uint32_t len = rd_le32(data + pos + 4);
            if (len > size - pos - 8) break;
            if (proven_sys_mem_cmp(data + pos, "EXIF", 4) == 0) {
                const uint8_t *b = data + pos + 8;
                return starts_exif(rubraview_mem_view(b, len)) ? parse_tiff_block(rubraview_mem_view(b + 6, len - 6), out) : parse_tiff_block(rubraview_mem_view(b, len), out);
            }
            pos += 8u + len + (len & 1u);
        }
        return false;
    }
    /* anything else (HEIF): "Exif\0\0" and a TIFF header near the start */
    size_t window = size < (1u << 20) ? size : (1u << 20);
    for (size_t i = 0; i + 10 <= window; ++i) {
        if (starts_exif(rubraview_mem_view(data + i, window - i)) && (data[i + 6] == 'I' || data[i + 6] == 'M')) {
            return parse_tiff_block(rubraview_mem_view(data + i + 6, size - i - 6), out);
        }
    }
    return false;
}

/* ---- IPTC (RV-130) ---- */

/* One record-2 dataset into its field; keywords are joined. */
static void iptc_put(rubraview_iptc_info_t *x, uint8_t dataset, proven_mem_view_t d_view) {
    const uint8_t *d = (const uint8_t *)d_view.ptr;
    size_t n = (size_t)d_view.size;
    char text[512];
    text_utf8(rubraview_mem_view(d, n), text, sizeof(text));
    if (!text[0]) return;
    char *dst = NULL;
    size_t cap = 0;
#define IPTC_FIELD(id, f) case id: dst = x->f; cap = sizeof(x->f); break
    switch (dataset) {
        IPTC_FIELD(5, title);       IPTC_FIELD(15, category);    IPTC_FIELD(40, instructions);
        IPTC_FIELD(80, byline);     IPTC_FIELD(85, byline_title); IPTC_FIELD(90, city);
        IPTC_FIELD(92, sublocation); IPTC_FIELD(95, state);      IPTC_FIELD(100, country_code);
        IPTC_FIELD(101, country);   IPTC_FIELD(103, job_id);     IPTC_FIELD(105, headline);
        IPTC_FIELD(110, credit);    IPTC_FIELD(115, source);     IPTC_FIELD(116, copyright);
        IPTC_FIELD(120, caption);   IPTC_FIELD(122, writer);
        case 25: {   /* keywords repeat: "a, b, c" */
            size_t have = proven_cstr_len(x->keywords), add = proven_cstr_len(text);
            if (have + (have ? 2 : 0) + add + 1 > sizeof(x->keywords)) return;
            if (have) { proven_sys_mem_copy(x->keywords + have, ", ", 2); have += 2; }
            proven_sys_mem_copy(x->keywords + have, text, add + 1);
            return;
        }
        case 55:     /* CCYYMMDD */
            if (proven_cstr_len(text) == 8) rubraview_fmt(x->date_created, sizeof(x->date_created), "{:.4}-{:.2}-{:.2}", PROVEN_ARG(text), PROVEN_ARG(text + 4), PROVEN_ARG(text + 6));
            return;
        case 60: {   /* HHMMSS and a zone: after the date */
            size_t have = proven_cstr_len(x->date_created);
            if (have == 10 && proven_cstr_len(text) >= 6) rubraview_fmt(x->date_created + have, sizeof(x->date_created) - have, " {:.2}:{:.2}:{:.2}", PROVEN_ARG(text), PROVEN_ARG(text + 2), PROVEN_ARG(text + 4));
            return;
        }
        default: return;
    }
#undef IPTC_FIELD
    rubraview_fmt(dst, cap, "{}", PROVEN_ARG(text));
}

/* The IIM datasets: 0x1C, record, dataset, length (extended when its top bit is set). */
static bool iptc_parse(proven_mem_view_t d_view, rubraview_iptc_info_t *x) {
    const uint8_t *d = (const uint8_t *)d_view.ptr;
    size_t n = (size_t)d_view.size;
    size_t pos = 0;
    bool any = false;
    while (pos + 5 <= n && d[pos] == 0x1C) {
        uint8_t record = d[pos + 1], dataset = d[pos + 2];
        size_t len = rd_be16(d + pos + 3);
        pos += 5;
        if (len & 0x8000u) {
            size_t k = len & 0x7FFFu;
            if (k == 0 || k > 4 || k > n - pos) return any;
            len = 0;
            for (size_t i = 0; i < k; ++i) len = (len << 8) | d[pos + i];
            pos += k;
        }
        if (len > n - pos) return any;
        if (record == 2 && dataset != 0) { iptc_put(x, dataset, rubraview_mem_view(d + pos, len)); any = true; }
        pos += len;
    }
    return any;
}

/* Photoshop's image resources ("8BIM", id, a Pascal name padded to even,
   size, data padded to even): the IIM is resource 0x0404. */
static bool iptc_from_resources(proven_mem_view_t d_view, rubraview_iptc_info_t *x) {
    const uint8_t *d = (const uint8_t *)d_view.ptr;
    size_t n = (size_t)d_view.size;
    size_t pos = 0;
    while (pos + 12 <= n && proven_sys_mem_cmp(d + pos, "8BIM", 4) == 0) {
        uint16_t id = rd_be16(d + pos + 4);
        size_t name = 1u + d[pos + 6];
        name += name & 1u;
        size_t at = pos + 6 + name;
        if (at + 4 > n) return false;
        size_t size = rd_be32(d + at);
        at += 4;
        if (size > n - at) return false;
        if (id == 0x0404) return iptc_parse(rubraview_mem_view(d + at, size), x);
        pos = at + size + (size & 1u);
    }
    return false;
}

/* A TIFF IFD0 entry's bytes: IPTC (33723) or Photoshop's resources (34377). */
static bool tiff_tag_bytes(proven_mem_view_t base_view, uint16_t want, const uint8_t **out, size_t *out_len) {
    const uint8_t *base = (const uint8_t *)base_view.ptr;
    size_t len = (size_t)base_view.size;
    if (len < 8) return false;
    tiff_ctx_t t = { .base = base, .len = len, .be = base[0] == 'M' };
    uint32_t ifd0;
    uint16_t n;
    if (!tiff_read_u32(rubraview_mem_view(base, len), 4, t.be, &ifd0) || ifd0 < 8 || !tiff_read_u16(rubraview_mem_view(base, len), ifd0, t.be, &n) || n > 1000) return false;
    for (uint16_t i = 0; i < n; ++i) {
        size_t e = (size_t)ifd0 + 2 + (size_t)i * 12;
        uint16_t tag, type; uint32_t count; size_t at, bytes;
        if (!tiff_read_u16(rubraview_mem_view(base, len), e, t.be, &tag)) return false;
        if (tag == want && entry_value(&t, e, &type, &count, &at, &bytes)) { *out = base + at; *out_len = bytes; return true; }
    }
    return false;
}

bool rubraview_iptc_read(proven_mem_view_t data_view, rubraview_iptc_info_t *out) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    if (!out) return false;
    proven_sys_mem_set(out, 0, sizeof(*out));
    if (!data || size < 8) return false;
    if (data[0] == 0xFF && data[1] == JPEG_MARKER_SOI) {
        jpeg_marker_iter_t it = { .data = data, .size = size, .pos = 2 };
        static const char PS[] = "Photoshop 3.0";
        for (;;) {
            jpeg_marker_t m = jpeg_next_marker(&it);
            if (!m.ok || m.code == JPEG_MARKER_SOS || m.code == JPEG_MARKER_EOI) break;
            if (m.code == JPEG_MARKER_APP13 && m.has_length && m.payload_len > sizeof(PS) &&
                proven_sys_mem_cmp(data + m.payload_start, PS, sizeof(PS)) == 0 &&
                iptc_from_resources(rubraview_mem_view(data + m.payload_start + sizeof(PS), m.payload_len - sizeof(PS)), out)) {
                out->found = true;
                return true;
            }
        }
        return false;
    }
    if ((data[0] == 'I' && data[1] == 'I' && data[2] == 42 && data[3] == 0) ||
        (data[0] == 'M' && data[1] == 'M' && data[2] == 0 && data[3] == 42)) {
        const uint8_t *b; size_t n;
        if ((tiff_tag_bytes(rubraview_mem_view(data, size), 0x83BB, &b, &n) && iptc_parse(rubraview_mem_view(b, n), out)) ||
            (tiff_tag_bytes(rubraview_mem_view(data, size), 0x8649, &b, &n) && iptc_from_resources(rubraview_mem_view(b, n), out))) {
            out->found = true;
            return true;
        }
    }
    return false;
}
