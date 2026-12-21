#include "rubraview/utf8.h"
#include "proven/utf.h"

/* RV-159: proven's decoder, the one in the program; an invalid byte still moves the caller on by one. */
uint32_t rubraview_utf8_decode(proven_mem_view_t s_view, size_t *out_len) {
    const uint8_t *s = (const uint8_t *)s_view.ptr;
    size_t len = (size_t)s_view.size;
    if (out_len) *out_len = 1;
    if (!s || len == 0) return RUBRAVIEW_UTF8_INVALID;
    proven_utf8_char_t c = proven_utf8_decode_next(proven_u8str_view_from_bytes(s, len), 0);
    if (c.err != PROVEN_OK) return RUBRAVIEW_UTF8_INVALID;
    if (out_len) *out_len = c.len;
    return c.cp;
}

static bool is_cluster_ext(uint32_t cp) {
    return (cp >= 0x0300u && cp <= 0x036Fu) ||   /* Combining Diacritical Marks */
           (cp >= 0x064Bu && cp <= 0x065Fu) ||   /* Arabic/Persian combining marks */
           cp == 0x0670u ||
           (cp >= 0x1160u && cp <= 0x11FFu) ||   /* Hangul Jamo V/T */
           (cp >= 0xD7B0u && cp <= 0xD7FFu) ||   /* Hangul Jamo Extended-B */
           (cp >= 0xFE00u && cp <= 0xFE0Fu) ||   /* Variation Selectors */
           (cp >= 0xE0100u && cp <= 0xE01EFu) || /* Variation Selectors Supplement */
           (cp >= 0x1F3FBu && cp <= 0x1F3FFu);   /* Emoji skin tone modifiers */
}

static bool is_zero_width_cp(uint32_t cp) {
    return is_cluster_ext(cp) ||
           cp == 0x200Du ||
           (cp >= 0x200Bu && cp <= 0x200Fu) ||
           (cp >= 0x2066u && cp <= 0x2069u);
}

static size_t cp_display_width(uint32_t cp) {
    if (is_zero_width_cp(cp)) return 0;
    if ((cp >= 0x1100u && cp <= 0x115Fu) ||
        (cp >= 0x2E80u && cp <= 0xA4CFu) ||
        (cp >= 0xAC00u && cp <= 0xD7A3u) ||
        (cp >= 0xF900u && cp <= 0xFAFFu) ||
        (cp >= 0xFE30u && cp <= 0xFE4Fu) ||
        (cp >= 0xFF00u && cp <= 0xFF60u) ||
        (cp >= 0xFFE0u && cp <= 0xFFE6u) ||
        cp >= 0x1F000u) {
        return 2;
    }
    return 1;
}

static size_t trim_trailing_space_bytes(const proven_byte_t *ptr, size_t n) {
    while (n > 0 && (ptr[n - 1] == ' ' || ptr[n - 1] == '\t')) n--;
    return n;
}

size_t rubraview_utf8_floor(proven_u8str_view_t text, size_t max_bytes) {
    if (!text.ptr || text.size == 0 || max_bytes == 0) return 0;
    size_t limit = max_bytes < text.size ? max_bytes : text.size;
    size_t at = 0;
    while (at < limit) {
        size_t used = 0;
        uint32_t cp = rubraview_utf8_decode(rubraview_mem_view(text.ptr + at, text.size - at), &used);
        if (cp == RUBRAVIEW_UTF8_INVALID || used == 0 || at + used > limit) break;
        at += used;
    }
    return at;
}

static size_t utf8_next_cluster(proven_u8str_view_t text, size_t at, size_t valid_end) {
    if (at >= valid_end) return at;
    size_t used = 0;
    uint32_t cp = rubraview_utf8_decode(rubraview_mem_view(text.ptr + at, valid_end - at), &used);
    if (cp == RUBRAVIEW_UTF8_INVALID || used == 0 || at + used > valid_end) return at;
    size_t end = at + used;
    while (end < valid_end) {
        size_t nused = 0;
        uint32_t ncp = rubraview_utf8_decode(rubraview_mem_view(text.ptr + end, valid_end - end), &nused);
        if (ncp == RUBRAVIEW_UTF8_INVALID || nused == 0 || end + nused > valid_end) break;
        if (ncp == 0x200Du) {
            size_t after = end + nused;
            if (after >= valid_end) break;
            size_t jused = 0;
            uint32_t jcp = rubraview_utf8_decode(rubraview_mem_view(text.ptr + after, valid_end - after), &jused);
            if (jcp == RUBRAVIEW_UTF8_INVALID || jused == 0 || after + jused > valid_end) break;
            end = after + jused;
            continue;
        }
        if (is_cluster_ext(ncp)) {
            end += nused;
            continue;
        }
        break;
    }
    return end;
}

static size_t utf8_cluster_width(proven_u8str_view_t text, size_t start, size_t end) {
    size_t max_w = 0;
    size_t at = start;
    while (at < end) {
        size_t used = 0;
        uint32_t cp = rubraview_utf8_decode(rubraview_mem_view(text.ptr + at, end - at), &used);
        if (cp == RUBRAVIEW_UTF8_INVALID || used == 0 || at + used > end) break;
        size_t w = cp_display_width(cp);
        if (w > max_w) max_w = w;
        at += used;
    }
    return max_w;
}

static size_t utf8_count_clusters(proven_u8str_view_t text, size_t valid_end, size_t max_bytes) {
    size_t count = 0;
    size_t at = 0;
    while (at < valid_end) {
        size_t next = utf8_next_cluster(text, at, valid_end);
        if (next == at || next > max_bytes) break;
        at = next;
        count++;
    }
    return count;
}

static size_t utf8_cluster_end(proven_u8str_view_t text, size_t valid_end, size_t max_bytes, size_t target_idx) {
    size_t at = 0;
    for (size_t i = 0; i < target_idx && at < valid_end; ++i) {
        size_t next = utf8_next_cluster(text, at, valid_end);
        if (next == at || next > max_bytes) break;
        at = next;
    }
    return at;
}

proven_u8str_view_t rubraview_utf8_fit_ellipsis(proven_mem_mut_t buf, proven_u8str_view_t text,
                                                double max_width, rubraview_utf8_measure_fn measure, void *ctx) {
    char *out = (char *)buf.ptr;
    size_t cap = buf.size;
    if (!text.ptr || text.size == 0 || max_width <= 0.0) {
        if (out && cap > 0) out[0] = '\0';
        return PROVEN_LIT("");
    }
    if (!measure) {
        if (out && cap > 0) out[0] = '\0';
        return (proven_u8str_view_t){ .ptr = NULL, .size = 0 };
    }
    double full_w = 0.0;
    if (!measure(ctx, text, &full_w)) {
        if (out && cap > 0) out[0] = '\0';
        return (proven_u8str_view_t){ .ptr = NULL, .size = 0 };
    }
    if (full_w <= max_width + 0.5) return text;
    if (!out || cap < 4) {
        if (out && cap > 0) out[0] = '\0';
        return PROVEN_LIT("");
    }

    size_t valid_end = rubraview_utf8_floor(text, text.size);
    size_t max_bytes = cap - 4;
    size_t count = utf8_count_clusters(text, valid_end, max_bytes);

    size_t lo = 0, hi = count, best_len = 0;
    bool any_fit = false;
    while (lo <= hi) {
        size_t mid = lo + (hi - lo) / 2;
        size_t raw = utf8_cluster_end(text, valid_end, max_bytes, mid);
        size_t trimmed = trim_trailing_space_bytes(text.ptr, raw);
        if (trimmed > 0) proven_sys_mem_copy(out, text.ptr, trimmed);
        proven_sys_mem_copy(out + trimmed, "...", 3);
        out[trimmed + 3] = '\0';
        double mw = 0.0;
        if (measure(ctx, rubraview_bytes_view(out, trimmed + 3), &mw) && mw <= max_width + 0.5) {
            any_fit = true;
            best_len = trimmed;
            if (mid == hi) break;
            lo = mid + 1;
        } else {
            if (mid == 0) break;
            hi = mid - 1;
        }
    }

    if (!any_fit) {
        out[0] = '\0';
        return PROVEN_LIT("");
    }
    if (best_len > 0) proven_sys_mem_copy(out, text.ptr, best_len);
    proven_sys_mem_copy(out + best_len, "...", 3);
    out[best_len + 3] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)out, .size = best_len + 3 };
}

proven_u8str_view_t rubraview_utf8_fit_estimate(proven_mem_mut_t buf, proven_u8str_view_t text,
                                                double width, double font_size) {
    char *out = (char *)buf.ptr;
    size_t cap = buf.size;
    if (width <= 0.0 || font_size <= 0.0 || !text.ptr || text.size == 0) {
        if (out && cap > 0) out[0] = '\0';
        return PROVEN_LIT("");
    }
    size_t room = (size_t)(width / (font_size * 0.56));
    size_t valid_end = rubraview_utf8_floor(text, text.size);
    size_t chars = 0, at = 0;
    while (at < valid_end) {
        size_t next = utf8_next_cluster(text, at, valid_end);
        if (next == at) break;
        size_t w = utf8_cluster_width(text, at, next);
        if (chars + w > room) break;
        chars += w;
        at = next;
    }
    if (at >= text.size) return text;
    if (!out || cap < 4 || room < 3) {
        if (out && cap > 0) out[0] = '\0';
        return PROVEN_LIT("");
    }

    size_t max_bytes = cap - 4;
    size_t best = 0;
    chars = 0;
    at = 0;
    while (at < valid_end) {
        size_t next = utf8_next_cluster(text, at, valid_end);
        if (next == at || next > max_bytes) break;
        size_t w = utf8_cluster_width(text, at, next);
        if (chars + w + 3 > room) break;
        chars += w;
        at = next;
        best = at;
    }
    best = trim_trailing_space_bytes(text.ptr, best);
    if (best > 0) proven_sys_mem_copy(out, text.ptr, best);
    proven_sys_mem_copy(out + best, "...", 3);
    out[best + 3] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)out, .size = best + 3 };
}

static size_t pick_punct_break(const proven_byte_t *ptr, size_t best_bytes) {
    size_t min_cut = best_bytes / 2;
    for (size_t i = best_bytes; i > 0; --i) {
        size_t p = i - 1;
        if (p + 1 >= best_bytes || p + 1 <= min_cut) continue;
        proven_byte_t ch = ptr[p];
        if (ch == '/' || ch == '-' || ch == ':' || ch == ';' || ch == ',') {
            return p + 1;
        }
    }
    return best_bytes;
}

size_t rubraview_utf8_wrap_measured(proven_u8str_view_t text, double max_width, size_t max_lines,
                                    char *out_lines, size_t line_stride,
                                    rubraview_utf8_measure_fn measure, void *ctx) {
    if (!text.ptr || text.size == 0 || max_lines == 0 || !out_lines || line_stride == 0 || !measure || max_width <= 0.0) {
        return 0;
    }
    size_t valid_end = rubraview_utf8_floor(text, text.size);
    size_t lines = 0, at = 0;
    while (at < valid_end && lines < max_lines) {
        while (at < valid_end && (text.ptr[at] == ' ' || text.ptr[at] == '\t')) at++;
        if (at >= valid_end) break;

        proven_u8str_view_t rem = rubraview_bytes_view((const char *)text.ptr + at, valid_end - at);
        char *dst = out_lines + lines * line_stride;
        double rw = 0.0;
        if (rem.size < line_stride && measure(ctx, rem, &rw) && rw <= max_width + 0.5) {
            proven_sys_mem_copy(dst, rem.ptr, rem.size);
            dst[rem.size] = '\0';
            lines++;
            break;
        }

        if (lines + 1 == max_lines) {
            proven_u8str_view_t got = rubraview_utf8_fit_ellipsis(rubraview_mem_mut(dst, line_stride), rem, max_width, measure, ctx);
            if (got.size > 0) {
                if (got.ptr != (const proven_byte_t *)dst) {
                    if (line_stride >= 4) {
                        size_t keep = rubraview_utf8_floor(got, line_stride - 4);
                        keep = trim_trailing_space_bytes(got.ptr, keep);
                        if (keep > 0) proven_sys_mem_copy(dst, got.ptr, keep);
                        proven_sys_mem_copy(dst + keep, "...", 3);
                        dst[keep + 3] = '\0';
                    } else {
                        size_t keep = rubraview_utf8_floor(got, line_stride - 1);
                        if (keep > 0) proven_sys_mem_copy(dst, got.ptr, keep);
                        dst[keep] = '\0';
                    }
                }
                lines++;
            }
            break;
        }

        size_t end = at, fit = at;
        while (end < valid_end) {
            size_t next = end;
            while (next < valid_end && (text.ptr[next] == ' ' || text.ptr[next] == '\t')) next++;
            while (next < valid_end && text.ptr[next] != ' ' && text.ptr[next] != '\t') next++;
            if (next == end || next - at >= line_stride) break;
            double ww = 0.0;
            if (!measure(ctx, rubraview_bytes_view((const char *)text.ptr + at, next - at), &ww) || ww > max_width + 0.5) {
                break;
            }
            fit = next;
            end = next;
        }
        if (fit > at) {
            size_t k = fit - at;
            proven_sys_mem_copy(dst, text.ptr + at, k);
            dst[k] = '\0';
            lines++;
            at = fit;
            continue;
        }

        size_t max_bytes = line_stride - 1;
        size_t count = utf8_count_clusters(rem, rem.size, max_bytes);
        size_t lo = 1, hi = count, best_bytes = 0;
        while (count > 0 && lo <= hi) {
            size_t mid = lo + (hi - lo) / 2;
            size_t len = utf8_cluster_end(rem, rem.size, max_bytes, mid);
            double cw = 0.0;
            if (len > 0 && measure(ctx, rubraview_bytes_view((const char *)rem.ptr, len), &cw) && cw <= max_width + 0.5) {
                best_bytes = len;
                if (mid == hi) break;
                lo = mid + 1;
            } else {
                if (mid <= 1) break;
                hi = mid - 1;
            }
        }
        if (best_bytes > 0) {
            size_t cut = pick_punct_break(rem.ptr, best_bytes);
            proven_sys_mem_copy(dst, rem.ptr, cut);
            dst[cut] = '\0';
            lines++;
            at += cut;
            continue;
        }

        proven_u8str_view_t got = rubraview_utf8_fit_ellipsis(rubraview_mem_mut(dst, line_stride), rem, max_width, measure, ctx);
        if (got.size > 0) lines++;
        break;
    }
    return lines;
}
