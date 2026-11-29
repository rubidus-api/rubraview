/*
 * A JSON reader of only what the program's two services write (R370 LRCLIB, R384 GitHub's release list): moved from
 * lyricsearch.c as it was (RV-341). See jsonscan.h.
 */
#include "rubraview/jsonscan.h"

static bool js_skip_container(rubraview_js_t *j, char close);


void rubraview_js_space(rubraview_js_t *j) { while (j->at < j->n && (j->p[j->at] == ' ' || j->p[j->at] == '\n' || j->p[j->at] == '\r' || j->p[j->at] == '\t')) j->at++; }

bool rubraview_js_take(rubraview_js_t *j, char c) {
    rubraview_js_space(j);
    if (j->at < j->n && j->p[j->at] == c) { j->at++; return true; }
    return false;
}

static int hexv(uint8_t c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

static bool js_hex4(rubraview_js_t *j, uint32_t *v) {
    if (j->at + 4 > j->n) return false;
    *v = 0;
    for (int i = 0; i < 4; ++i) { int h = hexv(j->p[j->at + (size_t)i]); if (h < 0) return false; *v = *v << 4 | (uint32_t)h; }
    j->at += 4;
    return true;
}

static size_t put_utf8(uint8_t *o, uint32_t cp) {
    if (cp < 0x80) { o[0] = (uint8_t)cp; return 1; }
    if (cp < 0x800) { o[0] = (uint8_t)(0xC0 | cp >> 6); o[1] = (uint8_t)(0x80 | (cp & 63)); return 2; }
    if (cp < 0x10000) { o[0] = (uint8_t)(0xE0 | cp >> 12); o[1] = (uint8_t)(0x80 | ((cp >> 6) & 63)); o[2] = (uint8_t)(0x80 | (cp & 63)); return 3; }
    o[0] = (uint8_t)(0xF0 | cp >> 18); o[1] = (uint8_t)(0x80 | ((cp >> 12) & 63)); o[2] = (uint8_t)(0x80 | ((cp >> 6) & 63)); o[3] = (uint8_t)(0x80 | (cp & 63));
    return 4;
}

/* A string; its text into the arena when `keep` (no longer than it was written, so its length is room enough). */
bool rubraview_js_string(rubraview_js_t *j, bool keep, proven_u8str_view_t *out) {
    rubraview_js_space(j);
    if (j->at >= j->n || j->p[j->at] != '"') return false;
    size_t start = ++j->at, end = start;
    while (end < j->n && j->p[end] != '"') end += j->p[end] == '\\' ? 2 : 1;
    if (end >= j->n) return false;
    uint8_t *o = NULL;
    if (keep) {
        proven_result_mem_mut_t r = rubraview_arena_alloc_array(j->arena, end - start + 1, 1);
        if (!proven_is_ok(r.err)) return false;
        o = (uint8_t *)r.value.ptr;
    }
    size_t w = 0;
    while (j->at < end) {
        uint8_t c = j->p[j->at++];
        if (c != '\\') { if (o) o[w++] = c; continue; }
        uint8_t e = j->p[j->at++];
        uint32_t cp = 0;
        switch (e) {
            case 'n': cp = '\n'; break;
            case 'r': cp = '\r'; break;
            case 't': cp = '\t'; break;
            case 'b': cp = 8; break;
            case 'f': cp = 12; break;
            case 'u':
                if (!js_hex4(j, &cp)) return false;
                if (cp >= 0xD800 && cp < 0xDC00 && j->at + 6 <= end && j->p[j->at] == '\\' && j->p[j->at + 1] == 'u') {
                    uint32_t lo = 0;
                    j->at += 2;
                    if (!js_hex4(j, &lo) || lo < 0xDC00 || lo > 0xDFFF) return false;
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                } else if (cp >= 0xD800 && cp < 0xE000) {
                    cp = 0xFFFD;
                }
                break;
            default: cp = e; break;   /* \" \\ \/ */
        }
        if (o) {
            uint8_t tmp[4];
            size_t k = put_utf8(tmp, cp);
            if (w + k > end - start) return false;   /* "A" is longer written than made: never short */
            proven_sys_mem_copy(o + w, tmp, k);
            w += k;
        }
    }
    j->at = end + 1;
    if (o) { o[w] = 0; *out = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)o, .size = w }; }
    return true;
}

bool rubraview_js_number(rubraview_js_t *j, double *v) {
    rubraview_js_space(j);
    size_t s = j->at;
    bool neg = false;
    if (j->at < j->n && j->p[j->at] == '-') { neg = true; j->at++; }
    double x = 0.0, scale = 0.0;
    bool any = false;
    while (j->at < j->n) {
        uint8_t c = j->p[j->at];
        if (c >= '0' && c <= '9') { any = true; if (scale > 0.0) { x += (c - '0') * scale; scale /= 10.0; } else x = x * 10.0 + (c - '0'); }
        else if (c == '.' && scale == 0.0) scale = 0.1;
        else if (c == 'e' || c == 'E' || c == '+' || (c == '-' && j->at > s)) { /* an exponent: neither LRCLIB nor GitHub writes one; read past it */ }
        else break;
        j->at++;
    }
    if (v) *v = neg ? -x : x;
    return any;
}


static bool js_skip_container(rubraview_js_t *j, char close) {
    if (++j->depth > 32) return false;
    if (rubraview_js_take(j, close)) { j->depth--; return true; }
    for (;;) {
        if (close == '}') { if (!rubraview_js_string(j, false, NULL) || !rubraview_js_take(j, ':')) return false; }
        if (!rubraview_js_skip(j)) return false;
        if (rubraview_js_take(j, ',')) continue;
        if (rubraview_js_take(j, close)) { j->depth--; return true; }
        return false;
    }
}

bool rubraview_js_word(rubraview_js_t *j, const char *w) {
    size_t n = proven_cstr_len(w);
    if (j->at + n > j->n || proven_sys_mem_cmp(j->p + j->at, w, n) != 0) return false;
    j->at += n;
    return true;
}

bool rubraview_js_skip(rubraview_js_t *j) {
    rubraview_js_space(j);
    if (j->at >= j->n) return false;
    uint8_t c = j->p[j->at];
    if (c == '"') return rubraview_js_string(j, false, NULL);
    if (c == '{') { j->at++; return js_skip_container(j, '}'); }
    if (c == '[') { j->at++; return js_skip_container(j, ']'); }
    if (c == 't') return rubraview_js_word(j, "true");
    if (c == 'f') return rubraview_js_word(j, "false");
    if (c == 'n') return rubraview_js_word(j, "null");
    return rubraview_js_number(j, NULL);
}

