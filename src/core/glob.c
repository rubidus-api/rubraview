#include "rubraview/core.h"
#include "rubraview/glob.h"
#include <ctype.h>

bool rubraview_glob_match(proven_u8str_view_t name, proven_u8str_view_t pattern) {
    if (!name.ptr && name.size > 0) return false;
    if (!pattern.ptr && pattern.size > 0) return false;

    size_t n = 0, p = 0;
    size_t star_p = pattern.size + 1; /* sentinel: no '*' seen yet */
    size_t star_n = 0;

    while (n < name.size) {
        if (p < pattern.size &&
            (pattern.ptr[p] == '?' ||
             rubraview_ascii_tolower((unsigned char)pattern.ptr[p]) == rubraview_ascii_tolower((unsigned char)name.ptr[n]))) {
            n++;
            p++;
        } else if (p < pattern.size && pattern.ptr[p] == '*') {
            star_p = p;
            star_n = n;
            p++;
        } else if (star_p <= pattern.size) {
            p = star_p + 1;
            star_n++;
            n = star_n;
        } else {
            return false;
        }
    }

    while (p < pattern.size && pattern.ptr[p] == '*') p++;
    return p == pattern.size;
}

bool rubraview_glob_match_list(proven_u8str_view_t name, proven_u8str_view_t pattern_list) {
    if (pattern_list.size == 0) return true;
    if (!pattern_list.ptr) return true;

    size_t start = 0;
    for (size_t i = 0; i <= pattern_list.size; ++i) {
        if (i == pattern_list.size || pattern_list.ptr[i] == ';') {
            size_t seg_start = start, seg_end = i;
            while (seg_start < seg_end && pattern_list.ptr[seg_start] == ' ') seg_start++;
            while (seg_end > seg_start && pattern_list.ptr[seg_end - 1] == ' ') seg_end--;

            if (seg_end > seg_start) {
                proven_u8str_view_t pat = { .ptr = pattern_list.ptr + seg_start, .size = seg_end - seg_start };
                if (rubraview_glob_match(name, pat)) return true;
            }
            start = i + 1;
        }
    }
    return false;
}

static bool same_tail(proven_u8str_view_t name, const proven_byte_t *w, size_t n) {
    if (n > name.size) return false;
    for (size_t k = 0; k < n; ++k)
        if (rubraview_ascii_tolower((unsigned char)name.ptr[name.size - n + k]) != rubraview_ascii_tolower((unsigned char)w[k])) return false;
    return true;
}

bool rubraview_name_of_kinds(proven_u8str_view_t name, proven_u8str_view_t words) {
    if (!name.ptr || name.size == 0 || !words.ptr) return false;
    size_t i = 0;
    while (i < words.size) {
        while (i < words.size && (words.ptr[i] == ' ' || words.ptr[i] == ',' || words.ptr[i] == ';' || words.ptr[i] == '\t')) ++i;
        size_t start = i;
        while (i < words.size && words.ptr[i] != ' ' && words.ptr[i] != ',' && words.ptr[i] != ';' && words.ptr[i] != '\t') ++i;
        const proven_byte_t *w = words.ptr + start;
        size_t n = i - start;
        if (n > 0 && w[0] == '*') { ++w; --n; }
        bool ext = n > 0 && w[0] == '.';
        if (ext) { ++w; --n; }
        if (n == 0) continue;
        /* ".c" / "*.c": an extension only; "c": an extension, or the whole name */
        if (n < name.size && name.ptr[name.size - n - 1] == '.' && same_tail(name, w, n)) return true;
        if (!ext && n == name.size && same_tail(name, w, n)) return true;
    }
    return false;
}
