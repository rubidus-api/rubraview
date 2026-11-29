#include "rubraview/xmpside.h"
#include "rubraview/path.h"

#define NS_XMP "http://ns.adobe.com/xap/1.0/"
#define NS_RDF "http://www.w3.org/1999/02/22-rdf-syntax-ns#"
#define DEPTH_MAX 64u
#define BINDS_MAX 256u

typedef struct { size_t at, n; } span_t;                 /* bytes of the text */
typedef struct { span_t prefix, uri; unsigned depth; } bind_t;

typedef struct scan {
    const char *s;
    size_t n;
    span_t open[DEPTH_MAX];        /* the open elements' names, as written */
    bool is_rdf[DEPTH_MAX], is_desc[DEPTH_MAX];
    unsigned depth;
    bind_t bind[BINDS_MAX];
    size_t binds;
    /* what was found */
    bool value;                    /* a rating's bytes at `rating` */
    span_t rating;
    bool empty_element;            /* "<xmp:Rating/>": `rating` is its "/>" */
    span_t empty_name;
    bool desc;                     /* the first rdf:Description: where an attribute goes */
    size_t desc_at;
    span_t desc_prefix;            /* a prefix bound to the XMP namespace there, n 0 when none */
    bool desc_xmp_taken;           /* "xmp" is bound to something else there */
} scan_t;

static bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
static bool same(const scan_t *k, span_t a, const char *t) {
    size_t i = 0;
    for (; i < a.n && t[i]; ++i) if (k->s[a.at + i] != t[i]) return false;
    return i == a.n && t[i] == '\0';
}
static bool same_span(const scan_t *k, span_t a, span_t b) {
    return a.n == b.n && proven_sys_mem_cmp(k->s + a.at, k->s + b.at, a.n) == 0;
}
static bool starts(const scan_t *k, size_t at, const char *t) {
    size_t i = 0;
    for (; t[i]; ++i) if (at + i >= k->n || k->s[at + i] != t[i]) return false;
    return true;
}
static size_t find(const scan_t *k, size_t at, const char *t) {
    for (; at < k->n; ++at) if (starts(k, at, t)) return at;
    return SIZE_MAX;
}
static void split(const scan_t *k, span_t name, span_t *prefix, span_t *local) {
    *prefix = (span_t){ name.at, 0 };
    *local = name;
    for (size_t i = 0; i < name.n; ++i)
        if (k->s[name.at + i] == ':') { *prefix = (span_t){ name.at, i }; *local = (span_t){ name.at + i + 1, name.n - i - 1 }; return; }
}
/* The namespace `prefix` stands for here. */
static span_t uri_of(const scan_t *k, span_t prefix) {
    for (size_t i = k->binds; i-- > 0;) if (same_span(k, k->bind[i].prefix, prefix)) return k->bind[i].uri;
    return (span_t){0};
}
static bool is_named(const scan_t *k, span_t name, const char *uri, const char *local_name, bool attribute) {
    span_t p, l;
    split(k, name, &p, &l);
    if (attribute && p.n == 0) return false;   /* an attribute without a prefix is in no namespace */
    return same(k, l, local_name) && same(k, uri_of(k, p), uri);
}
static span_t trimmed(const scan_t *k, span_t v) {
    while (v.n && space(k->s[v.at])) { v.at++; v.n--; }
    while (v.n && space(k->s[v.at + v.n - 1])) v.n--;
    return v;
}
static bool name_char(char c) { return !space(c) && c != '>' && c != '/' && c != '=' && c != '<' && c != '"' && c != '\''; }

/* One attribute after `*at`: its name and value; `*at` past it. 1 found, 0 the tag's end, -1 broken. */
static int attribute(const scan_t *k, size_t *at, span_t *name, span_t *value) {
    size_t i = *at, from = i;
    while (i < k->n && space(k->s[i])) i++;
    if (i >= k->n) return -1;
    if (k->s[i] == '>' || k->s[i] == '/' || k->s[i] == '?') { *at = i; return 0; }
    if (i == from) return -1;                        /* no space before it */
    name->at = i;
    while (i < k->n && name_char(k->s[i])) i++;
    name->n = i - name->at;
    while (i < k->n && space(k->s[i])) i++;
    if (name->n == 0 || i >= k->n || k->s[i] != '=') return -1;
    for (i++; i < k->n && space(k->s[i]); ++i) { }
    if (i >= k->n || (k->s[i] != '"' && k->s[i] != '\'')) return -1;
    char q = k->s[i++];
    value->at = i;
    while (i < k->n && k->s[i] != q && k->s[i] != '<') i++;
    if (i >= k->n || k->s[i] != q) return -1;
    value->n = i - value->at;
    *at = i + 1;
    return 1;
}

static void pop(scan_t *k) {
    k->depth--;
    while (k->binds && k->bind[k->binds - 1].depth > k->depth) k->binds--;
}

/* A start tag at `at` ("<name ..."): past it, or SIZE_MAX when broken. */
static size_t start_tag(scan_t *k, size_t at) {
    span_t name = { at + 1, 0 };
    while (name.at + name.n < k->n && name_char(k->s[name.at + name.n])) name.n++;
    if (name.n == 0 || k->depth >= DEPTH_MAX) return SIZE_MAX;
    size_t attrs = name.at + name.n, i = attrs;
    span_t an, av;
    int got;
    while ((got = attribute(k, &i, &an, &av)) == 1) {
        span_t p, l;
        split(k, an, &p, &l);
        bool plain = p.n == 0 && same(k, l, "xmlns");
        if (!plain && !same(k, p, "xmlns")) continue;
        if (k->binds >= BINDS_MAX) return SIZE_MAX;
        k->bind[k->binds++] = (bind_t){ plain ? (span_t){ an.at, 0 } : l, av, k->depth + 1 };
    }
    if (got < 0 || k->s[i] == '?') return SIZE_MAX;
    bool empty = k->s[i] == '/';
    size_t end = i + (empty ? 1 : 0);
    if (end >= k->n || k->s[end] != '>') return SIZE_MAX;

    bool in_rdf = k->depth > 0 && k->is_rdf[k->depth - 1], in_desc = k->depth > 0 && k->is_desc[k->depth - 1];
    bool desc = in_rdf && is_named(k, name, NS_RDF, "Description", false);
    k->open[k->depth] = name;
    k->is_rdf[k->depth] = is_named(k, name, NS_RDF, "RDF", false);
    k->is_desc[k->depth] = desc;
    k->depth++;

    if (desc) {
        for (i = attrs; !k->value && attribute(k, &i, &an, &av) == 1;)
            if (is_named(k, an, NS_XMP, "Rating", true)) { k->value = true; k->empty_element = false; k->rating = av; }
        if (!k->desc) {
            k->desc = true;
            k->desc_at = attrs;
            for (size_t b = k->binds; b-- > 0 && k->desc_prefix.n == 0;)
                if (k->bind[b].prefix.n && same(k, k->bind[b].uri, NS_XMP) && same(k, uri_of(k, k->bind[b].prefix), NS_XMP)) k->desc_prefix = k->bind[b].prefix;
            for (size_t b = 0; b < k->binds; ++b) if (same(k, k->bind[b].prefix, "xmp")) k->desc_xmp_taken = true;
        }
    } else if (in_desc && !k->value && is_named(k, name, NS_XMP, "Rating", false)) {
        k->value = true;
        k->empty_element = empty;
        k->empty_name = name;
        if (empty) k->rating = (span_t){ i, 2 };
        else {
            size_t lt = end + 1;
            while (lt < k->n && k->s[lt] != '<') lt++;
            if (!starts(k, lt, "</")) return SIZE_MAX;   /* anything but text in it: not ours to change */
            k->rating = (span_t){ end + 1, lt - end - 1 };
        }
    }
    if (empty) pop(k);
    return end + 1;
}

static bool scan(scan_t *k, proven_u8str_view_t text) {
    k->s = (const char *)text.ptr;
    k->n = text.size;
    if (text.size == 0 || text.size > RUBRAVIEW_XMPSIDE_MAX || proven_utf8_validate(text, NULL) != PROVEN_OK) return false;
    for (size_t i = 0; i < k->n; ++i) if (k->s[i] == '\0') return false;
    size_t i = starts(k, 0, "\xEF\xBB\xBF") ? 3 : 0;
    bool any = false;
    while (i < k->n) {
        if (k->s[i] != '<') {
            if (k->depth == 0 && !space(k->s[i])) return false;
            i++;
            continue;
        }
        size_t e;
        if (starts(k, i, "<?")) {
            if ((e = find(k, i + 2, "?>")) == SIZE_MAX) return false;
            if (starts(k, i, "<?xml") && i + 5 < k->n && space(k->s[i + 5])) {
                size_t at = i + 5;
                span_t an, av;
                while (attribute(k, &at, &an, &av) == 1) {
                    proven_u8str_view_t v = proven_u8str_view_from_bytes(k->s + av.at, av.n);
                    if (same(k, an, "encoding") && !proven_u8str_view_eq_ascii_ci(v, PROVEN_LIT("utf-8")) &&
                        !proven_u8str_view_eq_ascii_ci(v, PROVEN_LIT("us-ascii"))) return false;
                }
            }
            i = e + 2;
        } else if (starts(k, i, "<!--")) {
            if ((e = find(k, i + 4, "-->")) == SIZE_MAX) return false;
            i = e + 3;
        } else if (starts(k, i, "<![CDATA[")) {
            if (k->depth == 0 || (e = find(k, i + 9, "]]>")) == SIZE_MAX) return false;
            i = e + 3;
        } else if (starts(k, i, "<!")) return false;   /* a DOCTYPE: entities we do not read */
        else if (starts(k, i, "</")) {
            span_t name = { i + 2, 0 };
            while (name.at + name.n < k->n && name_char(k->s[name.at + name.n])) name.n++;
            e = name.at + name.n;
            while (e < k->n && space(k->s[e])) e++;
            if (k->depth == 0 || e >= k->n || k->s[e] != '>' || !same_span(k, name, k->open[k->depth - 1])) return false;
            pop(k);
            i = e + 1;
        } else {
            if (k->depth == 0 && any) return false;   /* two roots */
            any = true;
            if ((i = start_tag(k, i)) == SIZE_MAX) return false;
        }
    }
    return k->depth == 0 && k->desc;
}

static int32_t value_of(const scan_t *k) {
    if (!k->value || k->empty_element) return RUBRAVIEW_RATING_NONE;
    span_t v = trimmed(k, k->rating);
    int32_t sign = 1, r = 0;
    if (v.n && k->s[v.at] == '-') { sign = -1; v.at++; v.n--; }
    if (v.n == 0) return RUBRAVIEW_RATING_NONE;
    size_t i = 0;
    for (; i < v.n && k->s[v.at + i] != '.'; ++i) {   /* "3.0": some programs write a real */
        char c = k->s[v.at + i];
        if (c < '0' || c > '9' || r > 9) return RUBRAVIEW_RATING_NONE;
        r = r * 10 + (c - '0');
    }
    if (i == 0) return RUBRAVIEW_RATING_NONE;
    for (i++; i < v.n; ++i) if (k->s[v.at + i] < '0' || k->s[v.at + i] > '9') return RUBRAVIEW_RATING_NONE;
    r *= sign;
    return r < RUBRAVIEW_RATING_REJECT || r > RUBRAVIEW_RATING_MAX ? RUBRAVIEW_RATING_NONE : r;
}

bool rubraview_xmpside_read(proven_u8str_view_t text, int32_t *rating) {
    *rating = RUBRAVIEW_RATING_NONE;
    scan_t *k = rubraview_alloc_zero(1, sizeof *k);
    bool ok = k && scan(k, text);
    if (ok) *rating = value_of(k);
    rubraview_free(k);
    return ok;
}

char *rubraview_xmpside_write(proven_u8str_view_t text, int32_t rating, size_t *out_size) {
    *out_size = 0;
    if (rating < RUBRAVIEW_RATING_REJECT || rating > RUBRAVIEW_RATING_MAX) return NULL;
    char put[256];
    int n;
    if (text.size == 0) {
        char whole[512];
        n = rubraview_fmt(whole, sizeof whole,
            "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n <rdf:RDF xmlns:rdf=\"" NS_RDF "\">\n"
            "  <rdf:Description rdf:about=\"\"\n    xmlns:xmp=\"" NS_XMP "\"\n   xmp:Rating=\"{}\"/>\n </rdf:RDF>\n</x:xmpmeta>\n", PROVEN_ARG((int)rating));
        if (n <= 0 || (size_t)n >= sizeof whole) return NULL;
        char *out = rubraview_alloc((size_t)n + 1);
        if (out) { proven_sys_mem_copy(out, whole, (size_t)n + 1); *out_size = (size_t)n; }
        return out;
    }
    scan_t *k = rubraview_alloc_zero(1, sizeof *k);
    char *out = NULL;
    if (!k || !scan(k, text)) goto done;
    span_t cut;
    if (k->value && k->empty_element) {
        cut = k->rating;
        n = rubraview_fmt(put, sizeof put, ">{}</{}>", PROVEN_ARG((int)rating), PROVEN_ARG(proven_u8str_view_from_bytes(k->s + k->empty_name.at, k->empty_name.n)));
    } else if (k->value) {
        cut = k->rating;
        n = rubraview_fmt(put, sizeof put, "{}", PROVEN_ARG((int)rating));
    } else {
        cut = (span_t){ k->desc_at, 0 };
        proven_u8str_view_t p = k->desc_prefix.n ? proven_u8str_view_from_bytes(k->s + k->desc_prefix.at, k->desc_prefix.n)
                                                 : k->desc_xmp_taken ? PROVEN_LIT("rvxmp") : PROVEN_LIT("xmp");
        n = k->desc_prefix.n ? rubraview_fmt(put, sizeof put, " {}:Rating=\"{}\"", PROVEN_ARG(p), PROVEN_ARG((int)rating))
                             : rubraview_fmt(put, sizeof put, " xmlns:{}=\"" NS_XMP "\" {}:Rating=\"{}\"", PROVEN_ARG(p), PROVEN_ARG(p), PROVEN_ARG((int)rating));
    }
    if (n <= 0 || (size_t)n >= sizeof put) goto done;
    size_t size = text.size - cut.n + (size_t)n;
    if (size > RUBRAVIEW_XMPSIDE_MAX || !(out = rubraview_alloc(size + 1))) goto done;
    proven_sys_mem_copy(out, text.ptr, cut.at);
    proven_sys_mem_copy(out + cut.at, put, (size_t)n);
    proven_sys_mem_copy(out + cut.at + (size_t)n, text.ptr + cut.at + cut.n, text.size - cut.at - cut.n);
    out[size] = '\0';
    /* read back before anything is written: the rating is there, and the text is still one we read */
    int32_t back;
    if (!rubraview_xmpside_read(proven_u8str_view_from_bytes(out, size), &back) || back != rating) { rubraview_free(out); out = NULL; }
    else *out_size = size;
done:
    rubraview_free(k);
    return out;
}

bool rubraview_xmpside_is(proven_u8str_view_t name) {
    return proven_u8str_view_eq_ascii_ci(rubraview_path_ext(name), PROVEN_LIT(".xmp"));
}

bool rubraview_xmpside_name(proven_u8str_view_t picture, bool whole_name, char *out, size_t cap) {
    proven_u8str_view_t ext = rubraview_path_ext(picture);
    if (ext.size == 0 || ext.size >= picture.size || rubraview_xmpside_is(picture)) return false;
    size_t n = whole_name ? picture.size : picture.size - ext.size;
    if (n + 5 > cap) return false;
    proven_sys_mem_copy(out, picture.ptr, n);
    proven_sys_mem_copy(out + n, ".xmp", 5);
    return true;
}

bool rubraview_xmpside_carrier(proven_u8str_view_t name) {
    static const char *const EXTS[] = {
        ".jpg", ".jpeg", ".jpe", ".jfif", ".png", ".apng", ".gif", ".bmp", ".tif", ".tiff", ".webp", ".avif", ".heic", ".heif", ".hif", ".jxl",
        ".jp2", ".jxr", ".ico", ".qoi", ".psd", ".psb", ".tga", ".dds", ".pcx", ".hdr", ".exr", ".cur", ".svg",
        ".dng", ".cr2", ".cr3", ".crw", ".nef", ".nrw", ".arw", ".srf", ".sr2", ".raf", ".orf", ".rw2", ".pef", ".srw", ".x3f", ".3fr", ".iiq", ".raw",
    };
    proven_u8str_view_t ext = rubraview_path_ext(name);
    for (size_t i = 0; i < sizeof EXTS / sizeof *EXTS; ++i)
        if (proven_u8str_view_eq_ascii_ci(ext, proven_u8str_view_from_cstr(EXTS[i]))) return true;
    return false;
}

static proven_u8str_view_t stem_of(proven_u8str_view_t name) {
    return (proven_u8str_view_t){ name.ptr, name.size - rubraview_path_ext(name).size };
}

bool rubraview_xmpside_shares(proven_u8str_view_t name, proven_u8str_view_t other) {
    return rubraview_xmpside_carrier(other) && !rubraview_path_same(name, other) &&
           rubraview_path_same(stem_of(name), stem_of(other));
}

bool rubraview_xmpside_of(proven_u8str_view_t sidecar, proven_u8str_view_t file) {
    if (!rubraview_xmpside_is(sidecar) || !rubraview_xmpside_carrier(file)) return false;
    proven_u8str_view_t stem = stem_of(sidecar);
    return rubraview_path_same(stem, stem_of(file)) || rubraview_path_same(stem, file);
}

rubraview_xmpside_travel_t rubraview_xmpside_travels(rubraview_xmpside_deed_t deed, bool shared) {
    if (deed == RUBRAVIEW_XMPSIDE_COPY || !shared) return RUBRAVIEW_XMPSIDE_GOES;
    return deed == RUBRAVIEW_XMPSIDE_MOVE ? RUBRAVIEW_XMPSIDE_COPIED : RUBRAVIEW_XMPSIDE_STAYS;
}

bool rubraview_rating_filter(proven_u8str_view_t text, int32_t *min, proven_u8str_view_t *rest) {
    *min = 0;
    *rest = text;
    if (!proven_u8str_view_starts_with(text, PROVEN_LIT("\xE2\x98\x85"))) return false;
    proven_u8str_view_t v = { text.ptr + 3, text.size - 3 };
    if (proven_u8str_view_starts_with(v, PROVEN_LIT("\xE2\x9C\x95"))) { *min = RUBRAVIEW_RATING_REJECT; v.ptr += 3; v.size -= 3; }
    else if (v.size >= 1 && v.ptr[0] == '0') { v.ptr++; v.size--; }
    else if (v.size >= 2 && v.ptr[0] >= '1' && v.ptr[0] <= '5' && v.ptr[1] == '+') { *min = v.ptr[0] - '0'; v.ptr += 2; v.size -= 2; }
    else return false;
    while (v.size && v.ptr[0] == ' ') { v.ptr++; v.size--; }
    *rest = v;
    return true;
}

bool rubraview_rating_passes(int32_t rating, int32_t min) {
    return min > 0 ? rating >= min : rating == min;
}
