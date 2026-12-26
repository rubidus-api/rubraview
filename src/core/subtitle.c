#include "rubraview/core.h"
#include "rubraview/subtitle.h"
#include "rubraview/subwrite.h"
#include "rubraview/lang.h"
#include "rubraview/number.h"
#include "rubraview/sort.h"
#include "rubraview/path.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

/* ---- shared scanning ---- */

typedef struct scanner {
    const char *ptr;
    size_t len;
    size_t pos;
} scanner_t;

static bool at_end(const scanner_t *s) { return s->pos >= s->len; }

/* One line, without its terminator. Handles CRLF and LF alike, because
   subtitle files are shared between systems more than most files are. */
static proven_u8str_view_t next_line(scanner_t *s) {
    size_t start = s->pos;
    while (s->pos < s->len && s->ptr[s->pos] != '\n') s->pos++;

    size_t end = s->pos;
    if (end > start && s->ptr[end - 1] == '\r') end--;
    if (s->pos < s->len) s->pos++;   /* step over the '\n' */

    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)s->ptr + start, .size = end - start };
}


/* ---- cue list ---- */

typedef struct cue_buf {
    rubraview_subtitle_cue_t *data;
    size_t count, capacity;
} cue_buf_t;

static bool cue_push(proven_arena_t *arena, cue_buf_t *b, rubraview_subtitle_cue_t cue) {
    if (cue.end_seconds <= cue.start_seconds) return false;   /* a cue with no duration */

    if (b->count >= b->capacity) {
        size_t new_cap = b->capacity == 0 ? 64 : b->capacity * 2;
        proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, new_cap, sizeof(*b->data));
        if (!proven_is_ok(res.err)) return false;
        rubraview_subtitle_cue_t *data = (rubraview_subtitle_cue_t*)(void*)res.value.ptr;
        if (b->data && b->count > 0) proven_sys_mem_copy(data, b->data, b->count * sizeof(*b->data));
        b->data = data;
        b->capacity = new_cap;
    }
    b->data[b->count++] = cue;
    return true;
}

/* ---- timestamps ---- */

/* `hh:mm:ss` followed by a fraction after either ',' (SubRip) or '.'
   (WebVTT). Hours may be missing, which WebVTT allows. Returns false on
   anything it does not recognise, and the caller skips that cue. */
/* A time past this is no film's (a thousand hours and more), and hundreds of digits would make it infinite: not a time. */
#define SUBTITLE_MAX_SECONDS 1.0e7

static bool parse_clock(proven_u8str_view_t s, double *out) {
    s = proven_u8str_view_trim(s);
    if (s.size == 0) return false;

    double parts[3] = {0.0, 0.0, 0.0};
    size_t part = 0;
    double value = 0.0;
    double fraction = 0.0, fraction_scale = 1.0;
    bool in_fraction = false;
    bool any_digit = false;

    for (size_t i = 0; i <= s.size; ++i) {
        char c = i < s.size ? s.ptr[i] : ':';   /* a virtual separator ends the last field */

        if (c >= '0' && c <= '9') {
            any_digit = true;
            if (in_fraction) {
                fraction_scale *= 10.0;
                fraction = fraction * 10.0 + (c - '0');
            } else {
                value = value * 10.0 + (c - '0');
            }
            continue;
        }

        if (c == ',' || c == '.') {
            if (in_fraction) return false;
            in_fraction = true;
            continue;
        }

        if (c == ':') {
            if (!any_digit) return false;
            if (part >= 3) return false;
            parts[part++] = value;
            value = 0.0;
            any_digit = false;
            if (i < s.size && in_fraction) return false;   /* a fraction before the last field */
            continue;
        }

        return false;   /* anything else is not a timestamp */
    }

    if (part == 0) return false;

    double seconds = 0.0;
    if (part == 3) seconds = parts[0] * 3600.0 + parts[1] * 60.0 + parts[2];
    else if (part == 2) seconds = parts[0] * 60.0 + parts[1];
    else seconds = parts[0];

    if (in_fraction && fraction_scale > 1.0) seconds += fraction / fraction_scale;

    if (!(seconds <= SUBTITLE_MAX_SECONDS)) return false;
    *out = seconds;
    return true;
}

/* ---- markup ---- */

/* Strips `<i>`, `<font ...>`, SubStation's `{\pos(...)}` and SAMI's
   tags, and turns `<br>` into a line break. What is left is the words,
   which is all the renderer draws. */
static proven_u8str_view_t strip_markup_as(proven_arena_t *arena, proven_u8str_view_t text, bool braces_too, bool html);

static proven_u8str_view_t strip_markup(proven_arena_t *arena, proven_u8str_view_t text, bool braces_too) {
    return strip_markup_as(arena, text, braces_too, false);
}

/* Is this `<p ...>` or `</p>` — and not `<pre>` or another tag that begins with p? */
static bool is_paragraph_tag(proven_u8str_view_t rest) {
    size_t at = (rest.size > 1 && rest.ptr[1] == '/') ? 2 : 1;
    if (rest.size <= at + 1 || (rest.ptr[at] != 'p' && rest.ptr[at] != 'P')) return false;
    char after = rest.ptr[at + 1];
    return after == '>' || after == ' ' || after == '\t' || after == '\r' || after == '\n' || after == '/';
}

/* One of HTML's entities at `p` (owner, 2026-10-18: "&nbsp;같은 html
   이스케이프 문자가 smi에 있으면 잘 처리"): the bytes it stands for in
   `out` (four at most, never more than it took), and how many it took in
   `*took`. Zero when it is not one that is known; it is then kept as
   typed. The five HTML 4 kept without their `;` are read that way too. */
static size_t html_entity(proven_u8str_view_t p_view, char out[4], size_t *took) {
    const char *p = (const char *)p_view.ptr;
    size_t len = (size_t)p_view.size;
    if (len < 3 || p[0] != '&') return 0;
    if (p[1] == '#') {
        bool hex = len > 2 && (p[2] == 'x' || p[2] == 'X');
        size_t i = hex ? 3 : 2, digits = 0;
        uint32_t cp = 0;
        for (; i < len && digits < 8; ++i, ++digits) {
            char c = p[i];
            uint32_t d;
            if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
            else if (hex && c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
            else if (hex && c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
            else break;
            cp = cp * (hex ? 16u : 10u) + d;
        }
        if (digits == 0 || i >= len || p[i] != ';') return 0;
        if (cp == 0 || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) return 0;
        *took = i + 1;
        if (cp < 0x80u) { out[0] = (char)cp; return 1; }
        if (cp < 0x800u) { out[0] = (char)(0xC0u | (cp >> 6)); out[1] = (char)(0x80u | (cp & 0x3Fu)); return 2; }
        if (cp < 0x10000u) {
            out[0] = (char)(0xE0u | (cp >> 12)); out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
            out[2] = (char)(0x80u | (cp & 0x3Fu)); return 3;
        }
        out[0] = (char)(0xF0u | (cp >> 18)); out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu)); out[3] = (char)(0x80u | (cp & 0x3Fu));
        return 4;
    }
    static const struct { const char *name; const char *bytes; bool bare; } NAMED[] = {
        { "nbsp", "\xC2\xA0", true }, { "amp", "&", true }, { "lt", "<", true }, { "gt", ">", true },
        { "quot", "\"", true }, { "apos", "'", false }, { "hellip", "\xE2\x80\xA6", false },
        { "mdash", "\xE2\x80\x94", false }, { "ndash", "\xE2\x80\x93", false },
        { "lsquo", "\xE2\x80\x98", false }, { "rsquo", "\xE2\x80\x99", false },
        { "ldquo", "\xE2\x80\x9C", false }, { "rdquo", "\xE2\x80\x9D", false },
        { "middot", "\xC2\xB7", false }, { "copy", "\xC2\xA9", false }, { "reg", "\xC2\xAE", false },
        { "trade", "\xE2\x84\xA2", false }, { "deg", "\xC2\xB0", false }, { "times", "\xC3\x97", false },
        { "laquo", "\xC2\xAB", false }, { "raquo", "\xC2\xBB", false }, { "bull", "\xE2\x80\xA2", false },
        { "shy", "", false },
    };
    for (size_t k = 0; k < sizeof(NAMED) / sizeof(NAMED[0]); ++k) {
        size_t n = proven_cstr_len(NAMED[k].name);
        if (len < 1 + n || !proven_u8str_view_starts_with_ascii_ci((proven_u8str_view_t){ .ptr = (const proven_byte_t *)p + 1, .size = len - 1 }, proven_u8str_view_from_cstr(NAMED[k].name))) continue;
        size_t end = 1 + n;
        if (end < len && p[end] == ';') end++;
        else if (!NAMED[k].bare) continue;
        else if (end < len && ((p[end] >= 'a' && p[end] <= 'z') || (p[end] >= 'A' && p[end] <= 'Z') || (p[end] >= '0' && p[end] <= '9'))) continue;
        size_t b = proven_cstr_len(NAMED[k].bytes);
        proven_sys_mem_copy(out, NAMED[k].bytes, b);
        *took = end;
        return b;
    }
    return 0;
}

/* Is a SAMI caption's body only `&nbsp;` (and tags and white space)? That
   is its language saying "nothing now", not a caption. Asked of the file's
   own text, before the entities are read: a caption of `&amp;` is words. */
static bool smi_blank(proven_u8str_view_t raw) {
    bool nbsp = false;
    for (size_t i = 0; i < raw.size; ++i) {
        char c = raw.ptr[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c == '<') { while (i < raw.size && raw.ptr[i] != '>') i++; continue; }
        if (c == '&' && proven_u8str_view_starts_with_ascii_ci((proven_u8str_view_t){ .ptr = raw.ptr + i + 1, .size = raw.size - i - 1 }, PROVEN_LIT("nbsp"))) {
            i += 4;
            if (i + 1 < raw.size && raw.ptr[i + 1] == ';') i++;
            nbsp = true;
            continue;
        }
        return false;
    }
    return nbsp;
}

/* `html`: SAMI is HTML, where the file's own line ends, tabs and runs of
   spaces are one space and only `<br>` — or a new `<p>` — starts a line
   (owner, 2026-10-11: captions stood a blank line apart, because the line
   end after each `<br>` was kept as a second one). */
static proven_u8str_view_t strip_markup_as(proven_arena_t *arena, proven_u8str_view_t text, bool braces_too, bool html) {
    proven_u8str_view_t empty = PROVEN_LIT("");
    if (text.size == 0) return empty;

    proven_result_mem_mut_t res = proven_arena_alloc(arena, text.size + 1);
    if (!proven_is_ok(res.err)) return empty;
    char *out = (char*)(void*)res.value.ptr;

    size_t written = 0;
    for (size_t i = 0; i < text.size; ++i) {
        if (text.ptr[i] == '<') {
            /* `<br>` and `<br/>` are the one tag that means something. */
            proven_u8str_view_t rest = { .ptr = text.ptr + i, .size = text.size - i };
            if (html) {
                if (proven_u8str_view_starts_with_ascii_ci(rest, PROVEN_LIT("<br")) || is_paragraph_tag(rest)) {
                    while (written > 0 && out[written - 1] == ' ') written--;
                    /* No line before the first words, and one break however many tags ask. */
                    if (written > 0 && out[written - 1] != '\n') out[written++] = '\n';
                }
            } else if (proven_u8str_view_starts_with_ascii_ci(rest, PROVEN_LIT("<br"))) {
                if (written == 0 || out[written - 1] != '\n') out[written++] = '\n';
            }
            while (i < text.size && text.ptr[i] != '>') i++;
            continue;
        }
        if (html && (text.ptr[i] == '\n' || text.ptr[i] == '\r' || text.ptr[i] == '\t' || text.ptr[i] == ' ')) {
            if (written > 0 && out[written - 1] != '\n' && out[written - 1] != ' ') out[written++] = ' ';
            continue;
        }
        if (html && text.ptr[i] == '&') {
            char bytes[4];
            size_t took = 0;
            size_t n = html_entity(rubraview_bytes_view((const char *)text.ptr + i, text.size - i), bytes, &took);
            if (took > 0) {
                /* a no-break space is kept, but not before the first words or a line's */
                bool nbsp = n == 2 && (unsigned char)bytes[0] == 0xC2 && (unsigned char)bytes[1] == 0xA0;
                if (!(nbsp && (written == 0 || out[written - 1] == '\n'))) {
                    proven_sys_mem_copy(out + written, bytes, n);
                    written += n;
                }
                i += took - 1;
                continue;
            }
        }
        if (braces_too && text.ptr[i] == '{') {
            while (i < text.size && text.ptr[i] != '}') i++;
            continue;
        }
        /* SubStation writes its line breaks as a literal backslash-N. */
        if (braces_too && text.ptr[i] == '\\' && i + 1 < text.size &&
            (text.ptr[i + 1] == 'N' || text.ptr[i + 1] == 'n')) {
            out[written++] = '\n';
            i++;
            continue;
        }
        out[written++] = text.ptr[i];
    }

    /* Trailing blank space is common and never wanted, a no-break one with it. */
    for (;;) {
        if (written > 0 && (out[written - 1] == '\n' || out[written - 1] == ' ' ||
                            out[written - 1] == '\r' || out[written - 1] == '\t')) {
            written--;
        } else if (html && written > 1 && (unsigned char)out[written - 2] == 0xC2 && (unsigned char)out[written - 1] == 0xA0) {
            written -= 2;
        } else {
            break;
        }
    }
    out[written] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)out, .size = written };
}

/* ---- SubRip and WebVTT ---- */

/* The two are the same shape: an optional identifier, a line with an
   arrow in it, then the text. They differ in the fraction separator,
   which parse_clock already accepts either way, and in WebVTT's header
   and cue settings. */
static void parse_srt_like(proven_arena_t *arena, proven_u8str_view_t text, cue_buf_t *cues) {
    scanner_t s = { .ptr = (const char *)text.ptr, .len = text.size, .pos = 0 };

    while (!at_end(&s)) {
        size_t line_pos = s.pos;   /* RV-115: where the cue's block begins, its identifier or its timing */
        proven_u8str_view_t line = proven_u8str_view_trim(next_line(&s));
        if (line.size == 0) continue;

        /* WebVTT's own header lines are not cues. */
        if (proven_u8str_view_starts_with_ascii_ci(line, PROVEN_LIT("WEBVTT")) || proven_u8str_view_starts_with_ascii_ci(line, PROVEN_LIT("NOTE")) ||
            proven_u8str_view_starts_with_ascii_ci(line, PROVEN_LIT("STYLE")) || proven_u8str_view_starts_with_ascii_ci(line, PROVEN_LIT("REGION"))) {
            continue;
        }

        /* Find the arrow. If this line has none it is an identifier, and
           the next one should have it. */
        size_t arrow = SIZE_MAX;
        for (size_t i = 0; i + 2 < line.size; ++i) {
            if (line.ptr[i] == '-' && line.ptr[i + 1] == '-' && line.ptr[i + 2] == '>') { arrow = i; break; }
        }
        if (arrow == SIZE_MAX) {
            if (at_end(&s)) break;
            line = proven_u8str_view_trim(next_line(&s));
            for (size_t i = 0; i + 2 < line.size; ++i) {
                if (line.ptr[i] == '-' && line.ptr[i + 1] == '-' && line.ptr[i + 2] == '>') { arrow = i; break; }
            }
            if (arrow == SIZE_MAX) continue;
        }

        double start = 0.0, end = 0.0;
        proven_u8str_view_t left = { .ptr = line.ptr, .size = arrow };
        proven_u8str_view_t right = { .ptr = line.ptr + arrow + 3, .size = line.size - arrow - 3 };

        /* WebVTT allows cue settings after the end time. */
        right = proven_u8str_view_trim(right);
        for (size_t i = 0; i < right.size; ++i) {
            if (right.ptr[i] == ' ' || right.ptr[i] == '\t') { right.size = i; break; }
        }

        bool timed = parse_clock(left, &start) && parse_clock(right, &end);
        left = proven_u8str_view_trim(left);
        rubraview_subtitle_place_t place = {
            .start_at = (size_t)(left.ptr - text.ptr), .start_len = left.size,
            .end_at = (size_t)(right.ptr - text.ptr), .end_len = right.size,
        };
        const char *body_first = NULL, *body_end = NULL;
        bool body_whole = true;

        /* The text runs to the next blank line whether the timing
           parsed or not — otherwise a bad cue would swallow the one
           after it. */
        char buffer[4096];
        size_t used = 0;
        while (!at_end(&s)) {
            size_t mark = s.pos;
            proven_u8str_view_t body = next_line(&s);
            if (proven_u8str_view_trim(body).size == 0) break;
            /* A new timing line means the previous cue had no text. */
            bool has_arrow = false;
            for (size_t i = 0; i + 2 < body.size; ++i) {
                if (body.ptr[i] == '-' && body.ptr[i + 1] == '-' && body.ptr[i + 2] == '>') { has_arrow = true; break; }
            }
            if (has_arrow) { s.pos = mark; break; }

            if (used + body.size + 1 < sizeof(buffer)) {
                if (used > 0) buffer[used++] = '\n';
                proven_sys_mem_copy(buffer + used, body.ptr, body.size);
                used += body.size;
                if (!body_first) body_first = (const char *)body.ptr;
                body_end = (const char *)body.ptr + body.size;
            } else {
                body_whole = false;   /* longer than is read: shown cut, and not to be written back */
            }
        }
        if (body_first && body_whole) {
            place.text_at = (size_t)(body_first - (const char *)text.ptr);
            place.text_len = (size_t)(body_end - body_first);
        }
        place.block_at = line_pos;
        if (line_pos == 0 && text.size >= 3 && proven_sys_mem_cmp(text.ptr, "\xEF\xBB\xBF", 3) == 0) place.block_at = 3;   /* RV-407: the file's UTF-8 mark is not the first block's */
        place.block_len = s.pos - place.block_at;   /* through the blank line after it */

        if (!timed || used == 0) continue;

        proven_u8str_view_t raw = { .ptr = (const proven_byte_t *)buffer, .size = used };
        rubraview_subtitle_cue_t cue = {
            .start_seconds = start,
            .end_seconds = end,
            .text = strip_markup(arena, raw, false),
            .language = PROVEN_LIT(""),
            .place = place,
        };
        cue_push(arena, cues, cue);
    }
}

/* ---- SAMI ---- */

/* SAMI is HTML: `<SYNC Start=1234>` opens a caption and the next SYNC
   closes it. The text between them is usually `<P Class=KRCC>...`, and
   the class is the only place the language is written. */
static void sort_cues(rubraview_subtitle_cue_t *cues, size_t count);

/* Where a caption's words stand between its SYNC and the next: after the
   `<P ...>` that opens it, to the last thing that is not white space. */
static rubraview_subtitle_place_t smi_place(proven_u8str_view_t text, size_t from, size_t to, size_t digits, size_t digits_len) {
    rubraview_subtitle_place_t place = { .start_at = digits, .start_len = digits_len };
    size_t at = from;
    while (at < to && (text.ptr[at] == ' ' || text.ptr[at] == '\t' || text.ptr[at] == '\r' || text.ptr[at] == '\n')) at++;
    if (at < to && text.ptr[at] == '<' && is_paragraph_tag((proven_u8str_view_t){ .ptr = text.ptr + at, .size = to - at })) {
        while (at < to && text.ptr[at] != '>') at++;
        if (at < to) at++;
    }
    size_t end = to;
    while (end > at && (text.ptr[end - 1] == ' ' || text.ptr[end - 1] == '\t' || text.ptr[end - 1] == '\r' || text.ptr[end - 1] == '\n')) end--;
    place.text_at = at;
    place.text_len = end - at;
    return place;
}

static void parse_smi(proven_arena_t *arena, proven_u8str_view_t text, cue_buf_t *cues) {
    size_t i = 0;
    double open_at = -1.0;
    size_t body_start = 0;
    size_t open_digits = 0, open_digits_len = 0;   /* the number of the SYNC that is open */
    size_t open_sync = 0;                          /* RV-115: where that SYNC's tag begins */
    proven_u8str_view_t language = PROVEN_LIT("");

    while (i < text.size) {
        if (text.ptr[i] != '<') { i++; continue; }

        proven_u8str_view_t rest = { .ptr = text.ptr + i, .size = text.size - i };
        if (!proven_u8str_view_starts_with_ascii_ci(rest, PROVEN_LIT("<sync"))) { i++; continue; }

        /* Close the caption that was open. */
        if (open_at >= 0.0 && i > body_start) {
            proven_u8str_view_t raw = { .ptr = text.ptr + body_start, .size = i - body_start };
            proven_u8str_view_t body = strip_markup_as(arena, raw, false, true);
            /* SAMI marks an empty caption with `&nbsp;`, which means
               "nothing is showing now" rather than a caption. It is
               kept for now, with no text: it is where the caption
               before it ends. The blanks are dropped below. */
            bool blank = smi_blank(raw);
            if (body.size > 0 || blank) {
                rubraview_subtitle_cue_t cue = {
                    .start_seconds = open_at,
                    /* SAMI has no end time: a caption lasts until the
                       next one of its language. Filled in below. */
                    .end_seconds = open_at + 0.001,
                    .text = blank ? (proven_u8str_view_t){ .ptr = body.ptr, .size = 0 } : body,
                    .language = language,
                    .place = smi_place(text, body_start, i, open_digits, open_digits_len),
                };
                cue.place.block_at = open_sync;
                cue.place.block_len = i - open_sync;
                cue_push(arena, cues, cue);
            }
        }

        /* Read `Start=NNNN`, in milliseconds. */
        size_t tag_end = i;
        while (tag_end < text.size && text.ptr[tag_end] != '>') tag_end++;

        double start_ms = -1.0;
        for (size_t k = i; k + 6 < tag_end; ++k) {
            proven_u8str_view_t at = { .ptr = text.ptr + k, .size = tag_end - k };
            if (!proven_u8str_view_starts_with_ascii_ci(at, PROVEN_LIT("start"))) continue;
            size_t v = k + 5;
            while (v < tag_end && (text.ptr[v] == ' ' || text.ptr[v] == '=' || text.ptr[v] == '"')) v++;
            size_t digits = v;
            while (v < tag_end && text.ptr[v] >= '0' && text.ptr[v] <= '9') v++;
            double ms = 0.0;
            if (v > digits && rubraview_parse_double((proven_u8str_view_t){ .ptr = text.ptr + digits, .size = v - digits }, &ms) && ms <= SUBTITLE_MAX_SECONDS * 1000.0) {
                start_ms = ms;
                open_digits = digits;
                open_digits_len = v - digits;
            }
            break;
        }

        /* The class on the <P> that follows names the language. The
           search starts past this tag's own '>' and stops at the next
           SYNC, so a caption with no class does not borrow the next
           one's. */
        for (size_t look = tag_end + 1; look < text.size && look < tag_end + 200; ++look) {
            proven_u8str_view_t at = { .ptr = text.ptr + look, .size = text.size - look };
            if (proven_u8str_view_starts_with_ascii_ci(at, PROVEN_LIT("<sync"))) break;
            if (!proven_u8str_view_starts_with_ascii_ci(at, PROVEN_LIT("class"))) continue;

            size_t v = look + 5;
            while (v < text.size && (text.ptr[v] == ' ' || text.ptr[v] == '=' || text.ptr[v] == '"')) v++;
            size_t start = v;
            while (v < text.size && text.ptr[v] != '>' && text.ptr[v] != ' ' && text.ptr[v] != '"') v++;
            language = (proven_u8str_view_t){ .ptr = text.ptr + start, .size = v - start };
            break;
        }

        open_at = start_ms >= 0.0 ? start_ms / 1000.0 : -1.0;
        open_sync = i;
        body_start = tag_end < text.size ? tag_end + 1 : text.size;
        i = body_start;
    }

    /* The last caption has no SYNC after it to close it (2026-09-23):
       without this the file's final caption was dropped, and a final
       `&nbsp;` never said where the one before it stops. */
    if (open_at >= 0.0 && text.size > body_start) {
        /* the last caption stops where the body does: its words and its block are not the file's closing tags */
        size_t stop = text.size;
        for (size_t k = body_start; k + 6 <= text.size; ++k) {
            if (text.ptr[k] == '<' && proven_u8str_view_starts_with_ascii_ci((proven_u8str_view_t){ .ptr = text.ptr + k, .size = text.size - k }, PROVEN_LIT("</body"))) { stop = k; break; }
        }
        proven_u8str_view_t raw = { .ptr = text.ptr + body_start, .size = text.size - body_start };
        proven_u8str_view_t body = strip_markup_as(arena, raw, false, true);
        bool blank = smi_blank(raw);
        if (body.size > 0 || blank) {
            rubraview_subtitle_cue_t cue = {
                .start_seconds = open_at,
                .end_seconds = open_at + 0.001,
                .text = blank ? (proven_u8str_view_t){ .ptr = body.ptr, .size = 0 } : body,
                .language = language,
                .place = smi_place(text, body_start, stop, open_digits, open_digits_len),
            };
            cue.place.block_at = open_sync;
            cue.place.block_len = stop > open_sync ? stop - open_sync : 0;
            cue_push(arena, cues, cue);
        }
    }

    /* In time order first: a file is not obliged to be written in it
       (owner, 2026-09-23), and what follows asks "which caption comes
       next in this language", which only means something in order. */
    sort_cues(cues->data, cues->count);

    /* A SAMI caption ends where the next one of *its own language*
       starts (owner, 2026-09-23). One file often carries several
       languages, a class each, interleaved at the same moments; ending
       each caption at the next of any class gave every one of them a
       length of zero, and nothing was ever shown. */
    for (size_t k = 0; k < cues->count; ++k) {
        rubraview_subtitle_cue_t *cue = &cues->data[k];
        double end = -1.0;
        for (size_t n = k + 1; n < cues->count; ++n) {
            const rubraview_subtitle_cue_t *later = &cues->data[n];
            if (later->language.size != cue->language.size) continue;
            if (later->language.size > 0 && proven_sys_mem_cmp(later->language.ptr, cue->language.ptr, cue->language.size) != 0) continue;
            end = later->start_seconds;
            /* An empty caption does nothing but close this one: its number is this one's end. */
            if (later->text.size == 0) {
                cue->place.end_at = later->place.start_at;
                cue->place.end_len = later->place.start_len;
                cue->place.close_at = later->place.block_at;   /* RV-115: it goes with this one */
                cue->place.close_len = later->place.block_len;
            }
            break;
        }
        cue->end_seconds = end > cue->start_seconds ? end : cue->start_seconds + 3.0;
    }

    /* The blanks have done their work: they said where a caption stops. */
    size_t kept = 0;
    for (size_t k = 0; k < cues->count; ++k) {
        if (cues->data[k].text.size == 0) continue;
        cues->data[kept++] = cues->data[k];
    }
    cues->count = kept;
}

/* ---- SubStation Alpha ---- */

/* `Dialogue: 0,0:00:01.00,0:00:03.00,Default,,0,0,0,,the text`, and the
   text is everything after the ninth comma — which is why the field
   count matters rather than just splitting. */
static void parse_ass(proven_arena_t *arena, proven_u8str_view_t text, cue_buf_t *cues) {
    scanner_t s = { .ptr = (const char *)text.ptr, .len = text.size, .pos = 0 };

    while (!at_end(&s)) {
        size_t line_pos = s.pos;
        proven_u8str_view_t line = next_line(&s);
        if (!proven_u8str_view_starts_with_ascii_ci(proven_u8str_view_trim(line), PROVEN_LIT("dialogue:"))) continue;

        proven_u8str_view_t rest = proven_u8str_view_trim(line);
        rest.ptr += 9;   /* past "Dialogue:" */
        rest.size -= 9;

        proven_u8str_view_t fields[10];
        size_t field_count = 0;
        size_t start = 0;
        for (size_t i = 0; i < rest.size && field_count < 9; ++i) {
            if (rest.ptr[i] != ',') continue;
            fields[field_count++] = (proven_u8str_view_t){ .ptr = rest.ptr + start, .size = i - start };
            start = i + 1;
        }
        if (field_count < 9) continue;

        /* Everything after the ninth comma is the text, commas and all. */
        proven_u8str_view_t body = { .ptr = rest.ptr + start, .size = rest.size - start };

        double begin = 0.0, finish = 0.0;
        if (!parse_clock(fields[1], &begin) || !parse_clock(fields[2], &finish)) continue;

        rubraview_subtitle_cue_t cue = {
            .start_seconds = begin,
            .end_seconds = finish,
            .text = strip_markup(arena, body, true),
            .language = PROVEN_LIT(""),
            .place = {
                .start_at = (size_t)(proven_u8str_view_trim(fields[1]).ptr - text.ptr), .start_len = proven_u8str_view_trim(fields[1]).size,
                .end_at = (size_t)(proven_u8str_view_trim(fields[2]).ptr - text.ptr), .end_len = proven_u8str_view_trim(fields[2]).size,
                .text_at = (size_t)(body.ptr - text.ptr), .text_len = body.size,
                .block_at = line_pos, .block_len = s.pos - line_pos,   /* the line and its line end */
            },
        };
        if (cue.text.size > 0) cue_push(arena, cues, cue);
    }
}

/* ---- entry points ---- */

rubraview_subtitle_format_t rubraview_subtitle_format_for_name(proven_u8str_view_t filename) {
    proven_u8str_view_t ext = rubraview_path_ext(filename);
    if (ext.size > 0 && ext.ptr[0] == '.') { ext.ptr++; ext.size--; }

    if (proven_u8str_view_starts_with_ascii_ci(ext, PROVEN_LIT("srt")) && ext.size == 3) return RUBRAVIEW_SUBTITLE_SRT;
    if (proven_u8str_view_starts_with_ascii_ci(ext, PROVEN_LIT("smi")) && ext.size == 3) return RUBRAVIEW_SUBTITLE_SMI;
    if (proven_u8str_view_starts_with_ascii_ci(ext, PROVEN_LIT("sami")) && ext.size == 4) return RUBRAVIEW_SUBTITLE_SMI;
    if (proven_u8str_view_starts_with_ascii_ci(ext, PROVEN_LIT("vtt")) && ext.size == 3) return RUBRAVIEW_SUBTITLE_VTT;
    if (proven_u8str_view_starts_with_ascii_ci(ext, PROVEN_LIT("ass")) && ext.size == 3) return RUBRAVIEW_SUBTITLE_ASS;
    if (proven_u8str_view_starts_with_ascii_ci(ext, PROVEN_LIT("ssa")) && ext.size == 3) return RUBRAVIEW_SUBTITLE_ASS;
    if (proven_u8str_view_starts_with_ascii_ci(ext, PROVEN_LIT("idx")) && ext.size == 3) return RUBRAVIEW_SUBTITLE_VOBSUB;
    if (proven_u8str_view_starts_with_ascii_ci(ext, PROVEN_LIT("sup")) && ext.size == 3) return RUBRAVIEW_SUBTITLE_PGS;
    if (proven_u8str_view_starts_with_ascii_ci(ext, PROVEN_LIT("lrc")) && ext.size == 3) return RUBRAVIEW_SUBTITLE_LRC;   /* RV-369 */
    return RUBRAVIEW_SUBTITLE_UNKNOWN;
}

/* ---- RV-369 (R404.1): LRC ---- */

/* `[m:ss.xx]`, `[mm:ss:xx]`, `[mm:ss]`: the inside of a time tag, in seconds. */
static bool lrc_time(proven_u8str_view_t in, double *out) {
    size_t i = 0, digits = 0;
    double minutes = 0.0, seconds = 0.0, fraction = 0.0, scale = 1.0;
    while (i < in.size && in.ptr[i] >= '0' && in.ptr[i] <= '9' && digits < 4) { minutes = minutes * 10.0 + (in.ptr[i] - '0'); ++i; ++digits; }
    if (digits == 0 || i >= in.size || in.ptr[i] != ':') return false;
    ++i;
    digits = 0;
    while (i < in.size && in.ptr[i] >= '0' && in.ptr[i] <= '9' && digits < 2) { seconds = seconds * 10.0 + (in.ptr[i] - '0'); ++i; ++digits; }
    if (digits != 2 || seconds >= 60.0) return false;
    if (i < in.size && (in.ptr[i] == '.' || in.ptr[i] == ':')) {
        ++i;
        digits = 0;
        while (i < in.size && in.ptr[i] >= '0' && in.ptr[i] <= '9' && digits < 3) { fraction = fraction * 10.0 + (in.ptr[i] - '0'); scale *= 10.0; ++i; ++digits; }
        if (digits == 0) return false;
    }
    if (i != in.size) return false;
    *out = minutes * 60.0 + seconds + fraction / scale;
    return true;
}

static void parse_lrc(proven_arena_t *arena, proven_u8str_view_t text, cue_buf_t *cues) {
    scanner_t s = { .ptr = (const char *)text.ptr, .len = text.size, .pos = 0 };
    double offset = 0.0;
    uint32_t line_no = 0;
    size_t first = cues->count;
    while (!at_end(&s)) {
        size_t line_at = s.pos;
        proven_u8str_view_t line = next_line(&s);
        size_t block_len = s.pos - line_at;
        ++line_no;
        size_t i = 0;
        if (line.size >= 3 && line.ptr[0] == 0xEF && line.ptr[1] == 0xBB && line.ptr[2] == 0xBF) i = 3;   /* a UTF-8 mark */
        while (i < line.size && (line.ptr[i] == ' ' || line.ptr[i] == '\t')) ++i;
        double times[64];
        size_t tag_at[64], tag_len[64], nt = 0;
        while (i < line.size && line.ptr[i] == '[') {
            size_t close = i + 1;
            while (close < line.size && line.ptr[close] != ']') ++close;
            if (close >= line.size) break;
            proven_u8str_view_t inside = { line.ptr + i + 1, close - i - 1 };
            double t = 0.0;
            if (lrc_time(inside, &t)) {
                if (nt < 64) { times[nt] = t; tag_at[nt] = (size_t)(line.ptr - text.ptr) + i; tag_len[nt] = close + 1 - i; ++nt; }
            } else {
                if (nt == 0 && proven_u8str_view_starts_with_ascii_ci(inside, PROVEN_LIT("offset:"))) {
                    double ms = 0.0;
                    proven_u8str_view_t v = proven_u8str_view_trim((proven_u8str_view_t){ inside.ptr + 7, inside.size - 7 });
                    if (v.size > 0 && v.ptr[0] == '+') { v.ptr++; v.size--; }
                    if (rubraview_parse_double_prefix(v, &ms, NULL) && ms >= -SUBTITLE_MAX_SECONDS * 1000.0 && ms <= SUBTITLE_MAX_SECONDS * 1000.0) offset = -ms / 1000.0;   /* as lyrics.c reads it */
                }
                break;   /* a tag line ([ti:], [ar:] ...), or words beginning with a bracket */
            }
            i = close + 1;
        }
        if (nt == 0) continue;
        proven_u8str_view_t words = { line.ptr + i, line.size - i };
        size_t words_at = (size_t)(line.ptr - text.ptr) + i;
        proven_u8str_view_t shown = strip_markup(arena, words, false);   /* an enhanced line's <mm:ss.xx> marks out of what is shown */
        for (size_t k = 0; k < nt; ++k) {
            rubraview_subtitle_cue_t cue = {
                .start_seconds = times[k], .end_seconds = times[k] + 1.0, .text = shown, .group = line_no,
                .place = { .start_at = tag_at[k], .start_len = tag_len[k], .text_at = words_at, .text_len = words.size,
                           .block_at = line_at, .block_len = block_len },
            };
            (void)cue_push(arena, cues, cue);
        }
    }
    /* the file's [offset:] in the times themselves: what is shown is what is saved (R404.1) */
    for (size_t k = first; k < cues->count; ++k) {
        cues->data[k].start_seconds += offset;
        if (cues->data[k].start_seconds < 0.0) cues->data[k].start_seconds = 0.0;
        if (offset != 0.0) cues->data[k].time_changed = true;
    }
}

/* Each cue ends where a later one starts; the last ten seconds on. */
static void lrc_ends(rubraview_subtitle_cue_t *cues, size_t count) {
    for (size_t k = 0; k < count; ++k) {
        double end = cues[k].start_seconds + 10.0;
        for (size_t j = k + 1; j < count; ++j) if (cues[j].start_seconds > cues[k].start_seconds) { end = cues[j].start_seconds; break; }
        cues[k].end_seconds = end;
    }
}

/* When the name does not say, the content does: each format has an
   opening that no other has. */
static rubraview_subtitle_format_t sniff(proven_u8str_view_t text) {
    if (text.size == 0) return RUBRAVIEW_SUBTITLE_UNKNOWN;

    for (size_t i = 0; i + 6 < text.size && i < 4096; ++i) {
        proven_u8str_view_t at = { .ptr = text.ptr + i, .size = text.size - i };
        if (proven_u8str_view_starts_with_ascii_ci(at, PROVEN_LIT("WEBVTT"))) return RUBRAVIEW_SUBTITLE_VTT;
        if (proven_u8str_view_starts_with_ascii_ci(at, PROVEN_LIT("<SAMI"))) return RUBRAVIEW_SUBTITLE_SMI;
        if (proven_u8str_view_starts_with_ascii_ci(at, PROVEN_LIT("<SYNC"))) return RUBRAVIEW_SUBTITLE_SMI;
        if (proven_u8str_view_starts_with_ascii_ci(at, PROVEN_LIT("[Script Info]"))) return RUBRAVIEW_SUBTITLE_ASS;
        if (proven_u8str_view_starts_with_ascii_ci(at, PROVEN_LIT("Dialogue:"))) return RUBRAVIEW_SUBTITLE_ASS;
        if (proven_u8str_view_starts_with_ascii_ci(at, PROVEN_LIT("-->"))) return RUBRAVIEW_SUBTITLE_SRT;
    }
    return RUBRAVIEW_SUBTITLE_UNKNOWN;
}

static int by_start(const void *a, const void *b) {
    double x = ((const rubraview_subtitle_cue_t *)a)->start_seconds, y = ((const rubraview_subtitle_cue_t *)b)->start_seconds;
    return x < y ? -1 : x > y ? 1 : 0;
}

/* By start time, two that start together as the file has them. */
static void sort_cues(rubraview_subtitle_cue_t *cues, size_t count) { rubraview_sort_stable(cues, count, sizeof *cues, by_start); }

rubraview_subtitle_track_t rubraview_subtitle_parse(proven_arena_t *arena, proven_u8str_view_t text,
                                                    rubraview_subtitle_format_t format) {
    rubraview_subtitle_track_t track = {0};
    if (!arena || text.size == 0) return track;

    if (format == RUBRAVIEW_SUBTITLE_UNKNOWN) format = sniff(text);
    track.format = format;

    cue_buf_t cues = {0};
    switch (format) {
        case RUBRAVIEW_SUBTITLE_SMI: parse_smi(arena, text, &cues); break;
        case RUBRAVIEW_SUBTITLE_ASS: parse_ass(arena, text, &cues); break;
        case RUBRAVIEW_SUBTITLE_SRT:
        case RUBRAVIEW_SUBTITLE_VTT: parse_srt_like(arena, text, &cues); break;
        case RUBRAVIEW_SUBTITLE_LRC: parse_lrc(arena, text, &cues); break;
        default: return track;
    }

    sort_cues(cues.data, cues.count);
    if (format == RUBRAVIEW_SUBTITLE_LRC) lrc_ends(cues.data, cues.count);
    track.cues = cues.data;
    track.count = cues.count;
    track.source = text;
    if (cues.count > 0) track.language = cues.data[0].language;
    return track;
}

size_t rubraview_subtitle_languages(const rubraview_subtitle_track_t *track, proven_u8str_view_t *out, size_t max) {
    if (!track || !out || max == 0) return 0;
    size_t count = 0;
    for (size_t i = 0; i < track->count && count < max; ++i) {
        proven_u8str_view_t language = track->cues[i].language;
        bool seen = false;
        for (size_t k = 0; k < count && !seen; ++k) {
            seen = out[k].size == language.size &&
                   (language.size == 0 || proven_sys_mem_cmp(out[k].ptr, language.ptr, language.size) == 0);
        }
        if (!seen) out[count++] = language;
    }
    return count;
}

static bool cue_is_shown(const rubraview_subtitle_track_t *track, const rubraview_subtitle_cue_t *cue) {
    if (cue->removed) return false;   /* RV-115: taken out, kept only for the save */
    if (track->shown_language.size == 0) return true;
    return cue->language.size == track->shown_language.size &&
           proven_sys_mem_cmp(cue->language.ptr, track->shown_language.ptr, cue->language.size) == 0;
}

const rubraview_subtitle_cue_t *rubraview_subtitle_at(const rubraview_subtitle_track_t *track,
                                                      double time_seconds) {
    if (!track || track->count == 0) return NULL;

    double t = time_seconds - track->offset_seconds;

    /* Cues are sorted and rarely overlap, so a binary search finds the
       last one that has started, and then it is one comparison to know
       whether it is still showing. */
    size_t low = 0, high = track->count;
    while (low < high) {
        size_t mid = low + (high - low) / 2;
        if (track->cues[mid].start_seconds <= t) low = mid + 1;
        else high = mid;
    }
    if (low == 0) return NULL;

    /* Back over the cues that belong to another language: in a SAMI file
       every language has a cue at the same moment, and only one of them
       is the reader's (owner, 2026-09-23). */
    for (size_t i = low; i > 0; --i) {
        const rubraview_subtitle_cue_t *cue = &track->cues[i - 1];
        if (!cue_is_shown(track, cue)) continue;
        return t < cue->end_seconds ? cue : NULL;
    }
    return NULL;
}

void rubraview_subtitle_nudge(rubraview_subtitle_track_t *track, bool later) {
    rubraview_subtitle_shift(track, later ? 0.5 : -0.5);
}

void rubraview_subtitle_shift(rubraview_subtitle_track_t *track, double seconds) {
    if (!track) return;
    /* To the millisecond: ten steps of 0.1 are one second, not 0.9999999. */
    track->offset_seconds = (double)llround((track->offset_seconds + seconds) * 1000.0) / 1000.0;
}

void rubraview_subtitle_sync_reset(rubraview_subtitle_track_t *track) {
    if (track) track->offset_seconds = 0.0;
}

proven_u8str_view_t rubraview_subtitle_offset_text(proven_mem_mut_t buffer_view, double offset_seconds) {
    char *buffer = (char *)buffer_view.ptr;
    size_t buffer_size = (size_t)buffer_view.size;
    if (!buffer || buffer_size == 0) return PROVEN_LIT("");
    buffer[0] = '\0';
    if (fabs(offset_seconds) < 0.0005) return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = 0 };
    int n = rubraview_fmt(buffer, buffer_size, N_("sub {:+.1} s"), PROVEN_ARG((double)offset_seconds));
    if (n < 0) { buffer[0] = '\0'; n = 0; }
    size_t len = (size_t)n < buffer_size ? (size_t)n : buffer_size - 1;
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = len };
}

proven_u8str_view_t rubraview_subtitle_language_tag(proven_u8str_view_t video_path, proven_u8str_view_t subtitle_path) {
    proven_u8str_view_t none = PROVEN_LIT("");
    proven_u8str_view_t stem = rubraview_path_stem(rubraview_path_basename(video_path));
    proven_u8str_view_t name = rubraview_path_basename(subtitle_path);
    if (stem.size == 0 || name.size <= stem.size + 1) return none;
    if (proven_sys_mem_cmp(name.ptr, stem.ptr, stem.size) != 0 || name.ptr[stem.size] != '.') return none;

    /* What is left is either `srt` — the extension, and no language —
       or `kor.srt`, whose first part is the tag. */
    proven_u8str_view_t rest = { .ptr = name.ptr + stem.size + 1, .size = name.size - stem.size - 1 };
    for (size_t i = 0; i < rest.size; ++i) {
        if (rest.ptr[i] == '.') return (proven_u8str_view_t){ .ptr = rest.ptr, .size = i };
    }
    return none;
}

/* `film.old3.smi`: the file a save kept (RV-115). It is the subtitle as
   it was, not one to offer beside the one that took its name. */
static bool is_kept_copy(proven_u8str_view_t name) {
    proven_u8str_view_t ext = rubraview_path_ext(name);
    size_t end = name.size - ext.size, at = end;
    while (at > 0 && name.ptr[at - 1] >= '0' && name.ptr[at - 1] <= '9') at--;
    return at < end && at >= 4 && proven_sys_mem_cmp(name.ptr + at - 4, ".old", 4) == 0;
}

size_t rubraview_subtitle_discover(proven_u8str_view_t video_path,
                                   const proven_u8str_view_t *sibling_paths, size_t sibling_count,
                                   rubraview_subtitle_candidate_t *out, size_t capacity) {
    if (!sibling_paths || sibling_count == 0) return 0;

    proven_u8str_view_t stem = rubraview_path_stem(rubraview_path_basename(video_path));
    if (stem.size == 0) return 0;

    size_t found = 0;
    for (size_t i = 0; i < sibling_count; ++i) {
        proven_u8str_view_t name = rubraview_path_basename(sibling_paths[i]);
        rubraview_subtitle_format_t format = rubraview_subtitle_format_for_name(name);
        if (format == RUBRAVIEW_SUBTITLE_UNKNOWN) continue;

        /* `movie.srt` and `movie.kor.srt` both belong to `movie.mkv`:
           the name has to *begin* with the stem, not equal it, because
           the language tag lives between the stem and the extension. */
        if (name.size < stem.size) continue;
        if (proven_sys_mem_cmp(name.ptr, stem.ptr, stem.size) != 0) continue;
        if (name.size > stem.size && name.ptr[stem.size] != '.') continue;
        if (is_kept_copy(name)) continue;

        if (out && found < capacity) {
            out[found] = (rubraview_subtitle_candidate_t){ .path = sibling_paths[i], .format = format };
        }
        found++;
    }
    return found;
}

/* ---- writing back (RV-115, D-126) ---- */

static proven_u8str_view_t arena_copy(proven_arena_t *arena, proven_u8str_view_t ptr_view) {
    const char *ptr = (const char *)ptr_view.ptr;
    size_t len = (size_t)ptr_view.size;
    proven_u8str_view_t empty = PROVEN_LIT("");
    proven_result_mem_mut_t res = proven_arena_alloc(arena, len + 1);
    if (!proven_is_ok(res.err)) return empty;
    if (len > 0) proven_sys_mem_copy(res.value.ptr, ptr, len);
    res.value.ptr[len] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)res.value.ptr, .size = len };
}

static bool place_in(const rubraview_subtitle_track_t *track, size_t at, size_t len) {
    return len > 0 && at <= track->source.size && len <= track->source.size - at;
}

proven_u8str_view_t rubraview_subtitle_cue_typed(proven_arena_t *arena, const rubraview_subtitle_track_t *track, size_t index) {
    proven_u8str_view_t empty = PROVEN_LIT("");
    if (!arena || !track || index >= track->count) return empty;
    const rubraview_subtitle_cue_t *cue = &track->cues[index];
    proven_u8str_view_t raw;
    if (cue->text_changed || cue->added) raw = cue->written;
    else if (place_in(track, cue->place.text_at, cue->place.text_len)) raw = (proven_u8str_view_t){ track->source.ptr + cue->place.text_at, cue->place.text_len };
    else if (track->format == RUBRAVIEW_SUBTITLE_LRC) raw = cue->text;   /* an instrumental line, or words made up */
    else return empty;

    /* Twice the room: a line end becomes the two characters of `\N`. */
    proven_result_mem_mut_t res = proven_arena_alloc(arena, raw.size * 2 + 1);
    if (!proven_is_ok(res.err)) return empty;
    char *out = (char*)(void*)res.value.ptr;
    size_t n = 0;
    bool lines = track->format == RUBRAVIEW_SUBTITLE_SRT || track->format == RUBRAVIEW_SUBTITLE_VTT;
    for (size_t i = 0; i < raw.size; ++i) {
        char c = raw.ptr[i];
        if (c == '\r') continue;
        if (c == '\n' || c == '\t') {
            if (lines && c == '\n') { out[n++] = '\\'; out[n++] = 'N'; }
            else if (n > 0 && out[n - 1] != ' ') out[n++] = ' ';
            continue;
        }
        out[n++] = c;
    }
    out[n] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)out, .size = n };
}

static bool retype_cue(proven_arena_t *arena, const rubraview_subtitle_track_t *track, rubraview_subtitle_cue_t *cue, proven_u8str_view_t typed);

bool rubraview_subtitle_cue_retype(proven_arena_t *arena, rubraview_subtitle_track_t *track, size_t index, proven_u8str_view_t typed) {
    if (!arena || !track || index >= track->count) return false;
    rubraview_subtitle_cue_t *cue = &track->cues[index];
    if (!cue->added && !place_in(track, cue->place.text_at, cue->place.text_len) && track->format != RUBRAVIEW_SUBTITLE_LRC) return false;
    if (!retype_cue(arena, track, cue, typed)) return false;
    if (track->format == RUBRAVIEW_SUBTITLE_LRC && cue->group != 0) {   /* R404.1: the line's words, at all its times */
        for (size_t i = 0; i < track->count; ++i) {
            rubraview_subtitle_cue_t *o = &track->cues[i];
            if (i == index || o->group != cue->group) continue;
            o->written = cue->written;
            o->text = cue->text;
            o->text_changed = true;
        }
    }
    return true;
}

/* The typed line written as the file writes a cue's words, and shown as they read. */
static bool retype_cue(proven_arena_t *arena, const rubraview_subtitle_track_t *track, rubraview_subtitle_cue_t *cue, proven_u8str_view_t typed) {
    typed = proven_u8str_view_trim(typed);
    if (typed.size == 0) return false;

    /* The file's own line end, for the formats whose text has lines. */
    const char *eol = "\n";
    for (size_t i = 0; i + 1 < track->source.size && i < 65536; ++i) {
        if (track->source.ptr[i] == '\n') break;
        if (track->source.ptr[i] == '\r' && track->source.ptr[i + 1] == '\n') { eol = "\r\n"; break; }
    }
    const char *brk = track->format == RUBRAVIEW_SUBTITLE_SMI ? "<br>"
                    : track->format == RUBRAVIEW_SUBTITLE_ASS ? "\\N"
                    : track->format == RUBRAVIEW_SUBTITLE_LRC ? " " : eol;   /* an LRC line has no second line */
    size_t brk_len = proven_cstr_len(brk);

    proven_result_mem_mut_t res = proven_arena_alloc(arena, typed.size * 2 + 1);   /* a break is four bytes at most for two typed */
    if (!proven_is_ok(res.err)) return false;
    char *out = (char*)(void*)res.value.ptr;
    size_t n = 0;
    for (size_t i = 0; i < typed.size; ++i) {
        char c = typed.ptr[i];
        if (c == '\r' || c == '\n') continue;                 /* one line is typed */
        if (c == '\\' && i + 1 < typed.size && typed.ptr[i + 1] == 'N') {
            /* no blank line inside a SubRip cue: it would end it */
            if (n > 0) { proven_sys_mem_copy(out + n, brk, brk_len); n += brk_len; }
            i++;
            while (i + 1 < typed.size && typed.ptr[i + 1] == ' ') i++;
            continue;
        }
        out[n++] = c;
    }
    out[n] = '\0';
    proven_u8str_view_t written = { .ptr = (const proven_byte_t *)out, .size = n };

    /* What is shown is read as the reader reads it: a SubRip cue's lines joined by a plain line end. */
    proven_u8str_view_t plain = written;
    if (brk[0] == '\r') {
        proven_result_mem_mut_t plain_res = proven_arena_alloc(arena, n + 1);
        if (!proven_is_ok(plain_res.err)) return false;
        char *to = (char*)(void*)plain_res.value.ptr;
        size_t m = 0;
        for (size_t i = 0; i < n; ++i) if (out[i] != '\r') to[m++] = out[i];
        to[m] = '\0';
        plain = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)to, .size = m };
    }
    proven_u8str_view_t shown = track->format == RUBRAVIEW_SUBTITLE_SMI ? strip_markup_as(arena, plain, false, true)
                  : strip_markup(arena, plain, track->format == RUBRAVIEW_SUBTITLE_ASS);
    if (shown.size == 0) return false;
    cue->written = written;
    cue->text = shown;
    cue->text_changed = true;
    return true;
}

rubraview_subtitle_track_t rubraview_subtitle_offset_folded(proven_arena_t *arena, const rubraview_subtitle_track_t *track) {
    rubraview_subtitle_track_t out = track ? *track : (rubraview_subtitle_track_t){0};
    if (!track || track->offset_seconds == 0.0 || !(track->offset_seconds == track->offset_seconds) || track->count == 0) return out;
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, track->count, sizeof(rubraview_subtitle_cue_t));
    if (!proven_is_ok(res.err)) return (rubraview_subtitle_track_t){0};
    rubraview_subtitle_cue_t *cues = (rubraview_subtitle_cue_t *)res.value.ptr;
    double by = track->offset_seconds;
    for (size_t i = 0; i < track->count; ++i) {
        cues[i] = track->cues[i];
        double start = cues[i].start_seconds + by, end = cues[i].end_seconds + by;
        if (start < 0.0) start = 0.0;   /* not before the beginning; one that ends before it ends there */
        if (end < start) end = start;
        cues[i].start_seconds = start;
        cues[i].end_seconds = end;
        cues[i].time_changed = true;
    }
    out.cues = cues;
    out.offset_seconds = 0.0;
    return out;
}

bool rubraview_subtitle_changed(const rubraview_subtitle_track_t *track) {
    if (!track) return false;
    for (size_t i = 0; i < track->count; ++i) {
        const rubraview_subtitle_cue_t *c = &track->cues[i];
        if (c->added && c->removed) continue;   /* made and taken out again: nothing */
        if (c->time_changed || c->text_changed || c->removed || c->added) return true;
    }
    return false;
}

bool rubraview_subtitle_parse_time(proven_u8str_view_t text, double *out_seconds) {
    double t = 0.0;
    if (!out_seconds || !parse_clock(text, &t) || !(t >= 0.0) || t > 359999.0) return false;
    *out_seconds = t;
    return true;
}

/* In order of start again after one cue moved; returns where `index` went. */
static size_t resort_one(rubraview_subtitle_track_t *track, size_t index) {
    rubraview_subtitle_cue_t cue = track->cues[index];
    size_t at = index;
    while (at > 0 && track->cues[at - 1].start_seconds > cue.start_seconds) { track->cues[at] = track->cues[at - 1]; at--; }
    if (at == index) {
        while (at + 1 < track->count && track->cues[at + 1].start_seconds < cue.start_seconds) { track->cues[at] = track->cues[at + 1]; at++; }
    }
    track->cues[at] = cue;
    return at;
}

int32_t rubraview_subtitle_cue_set_time(rubraview_subtitle_track_t *track, size_t index, double start, double end) {
    if (!track || index >= track->count || track->cues[index].removed) return -1;
    if (!(start >= 0.0) || !(end > start) || end > 359999.0) return -1;
    rubraview_subtitle_cue_t *cue = &track->cues[index];
    if (cue->start_seconds == start && cue->end_seconds == end) return (int32_t)index;
    cue->start_seconds = start;
    cue->end_seconds = end;
    if (!cue->added) cue->time_changed = true;
    return (int32_t)resort_one(track, index);
}

bool rubraview_subtitle_cue_remove(rubraview_subtitle_track_t *track, size_t index) {
    if (!track || index >= track->count || track->cues[index].removed) return false;
    rubraview_subtitle_cue_t *cue = &track->cues[index];
    if (!cue->added && track->format != RUBRAVIEW_SUBTITLE_LRC && !place_in(track, cue->place.block_at, cue->place.block_len)) return false;   /* no block to take out */
    cue->removed = true;
    return true;
}

int32_t rubraview_subtitle_cue_add(proven_arena_t *arena, rubraview_subtitle_track_t *track, double start, double end, proven_u8str_view_t typed) {
    if (!arena || !track || !(start >= 0.0) || !(end > start)) return -1;
    bool some = false;   /* a cue of the file's own to make it from */
    for (size_t i = 0; i < track->count && !some; ++i) {
        some = !track->cues[i].added && place_in(track, track->cues[i].place.block_at, track->cues[i].place.block_len);
    }
    if (!some && !track->made && track->format != RUBRAVIEW_SUBTITLE_LRC) return -1;   /* R404.1: an LRC line is written from nothing; so is a track made here (R455) */
    uint32_t group = 0;
    if (track->format == RUBRAVIEW_SUBTITLE_LRC) {
        for (size_t i = 0; i < track->count; ++i) if (track->cues[i].group > group) group = track->cues[i].group;
        group = group + 1;
    }
    rubraview_subtitle_cue_t made = { .start_seconds = start, .end_seconds = end, .added = true, .group = group,
                                      .language = track->shown_language.size ? track->shown_language
                                                : track->count ? track->cues[0].language : PROVEN_LIT("") };
    if (!retype_cue(arena, track, &made, typed)) return -1;
    made.text_changed = false;   /* its words go in with its block */
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, track->count + 1, sizeof(rubraview_subtitle_cue_t));
    if (!proven_is_ok(res.err)) return -1;
    rubraview_subtitle_cue_t *cues = (rubraview_subtitle_cue_t*)(void*)res.value.ptr;
    size_t at = 0;
    while (at < track->count && track->cues[at].start_seconds <= start) at++;
    proven_sys_mem_copy(cues, track->cues, at * sizeof(cues[0]));
    cues[at] = made;
    proven_sys_mem_copy(cues + at + 1, track->cues + at, (track->count - at) * sizeof(cues[0]));
    track->cues = cues;
    track->count++;
    return (int32_t)at;
}

size_t rubraview_subtitle_cues_add(proven_arena_t *arena, rubraview_subtitle_track_t *track, double from, proven_u8str_view_t words) {
    if (!arena || !track || !(from >= 0.0)) return 0;
    size_t lines = 0, added = 0;
    scanner_t s = { .ptr = (const char *)words.ptr, .len = words.size, .pos = 0 };
    while (!at_end(&s)) if (proven_u8str_view_trim(next_line(&s)).size > 0) ++lines;
    if (lines == 0) return 0;
    /* the first by the usual way (its rules, its place); room for the rest in one go */
    s.pos = 0;
    proven_u8str_view_t line = PROVEN_LIT("");
    while (!at_end(&s) && line.size == 0) line = proven_u8str_view_trim(next_line(&s));
    if (rubraview_subtitle_cue_add(arena, track, from, from + 2.0, line) < 0) return 0;
    if (lines == 1) return 1;
    uint32_t group = 0;
    for (size_t i = 0; i < track->count; ++i) if (track->cues[i].group > group) group = track->cues[i].group;
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, track->count + lines, sizeof(rubraview_subtitle_cue_t));
    if (!proven_is_ok(res.err)) return 1;
    rubraview_subtitle_cue_t *cues = (rubraview_subtitle_cue_t *)(void *)res.value.ptr;
    proven_sys_mem_copy(cues, track->cues, track->count * sizeof cues[0]);
    size_t n = track->count;
    added = 1;
    while (!at_end(&s)) {
        line = proven_u8str_view_trim(next_line(&s));
        if (line.size == 0) continue;
        rubraview_subtitle_cue_t made = { .start_seconds = from + 2.0 * (double)added, .end_seconds = from + 2.0 * (double)(added + 1), .added = true,
                                          .group = group ? ++group : 0,
                                          .language = track->shown_language.size ? track->shown_language : track->cues[0].language };
        if (!retype_cue(arena, track, &made, line)) continue;
        made.text_changed = false;
        cues[n++] = made;
        ++added;
    }
    track->cues = cues;
    track->count = n;
    sort_cues(cues, n);
    return added;
}

static proven_u8str_view_t write_time(proven_arena_t *arena, rubraview_subtitle_format_t format, double seconds);

/* The file's own line end. */
static const char *source_eol(const rubraview_subtitle_track_t *track) {
    for (size_t i = 0; i + 1 < track->source.size && i < 65536; ++i) {
        if (track->source.ptr[i] == '\n') break;
        if (track->source.ptr[i] == '\r' && track->source.ptr[i + 1] == '\n') return "\r\n";
    }
    return "\n";
}

typedef struct swap { size_t at, len; proven_u8str_view_t with; } swap_t;

/* A piece of the file with some of its places written over. */
static bool copy_swapped(char *out, size_t *n, size_t cap, proven_u8str_view_t source, size_t from, size_t len, swap_t *swaps, size_t count) {
    for (size_t i = 1; i < count; ++i) {   /* in order of place */
        swap_t key = swaps[i];
        size_t k = i;
        while (k > 0 && swaps[k - 1].at > key.at) { swaps[k] = swaps[k - 1]; k--; }
        swaps[k] = key;
    }
    size_t at = from;
    for (size_t i = 0; i < count; ++i) {
        if (swaps[i].len == 0 || swaps[i].at < at || swaps[i].at + swaps[i].len > from + len) continue;   /* not in this piece */
        size_t plain = swaps[i].at - at;
        if (*n + plain + swaps[i].with.size > cap) return false;
        proven_sys_mem_copy(out + *n, source.ptr + at, plain); *n += plain;
        proven_sys_mem_copy(out + *n, swaps[i].with.ptr, swaps[i].with.size); *n += swaps[i].with.size;
        at = swaps[i].at + swaps[i].len;
    }
    if (*n + (from + len - at) > cap) return false;
    proven_sys_mem_copy(out + *n, source.ptr + at, from + len - at);
    *n += from + len - at;
    return true;
}

static bool ends_blank(proven_u8str_view_t p_view) {
    const char *p = (const char *)p_view.ptr;
    size_t n = (size_t)p_view.size;   /* a blank line at the end: "\n\n" or "\n\r\n" */
    return (n >= 2 && p[n - 1] == '\n' && p[n - 2] == '\n') || (n >= 3 && p[n - 1] == '\n' && p[n - 2] == '\r' && p[n - 3] == '\n');
}

/* RV-115: an added cue's block, made from the neighbour `tpl` (the cue before it when `after`, else the one after):
   its times and its words in their places, set apart from the blocks around it as the format wants. */
static proven_u8str_view_t added_block(proven_arena_t *arena, const rubraview_subtitle_track_t *track, const rubraview_subtitle_cue_t *tpl,
                           const rubraview_subtitle_cue_t *cue, bool after, proven_u8str_view_t words) {
    proven_u8str_view_t empty = PROVEN_LIT("");
    const char *eol = source_eol(track);
    size_t eol_len = proven_cstr_len(eol);
    proven_u8str_view_t start = write_time(arena, track->format, cue->start_seconds);
    proven_u8str_view_t end = write_time(arena, track->format, cue->end_seconds);
    const rubraview_subtitle_place_t *pl = &tpl->place;
    size_t cap = pl->block_len + pl->close_len + start.size + end.size + words.size + eol_len * 4 + 16;
    proven_result_mem_mut_t res = proven_arena_alloc(arena, cap);
    if (!proven_is_ok(res.err) || start.size == 0 || end.size == 0) return empty;
    char *out = (char*)(void*)res.value.ptr;
    size_t n = 0;
    bool lines = track->format == RUBRAVIEW_SUBTITLE_SRT || track->format == RUBRAVIEW_SUBTITLE_VTT;
    if (after && (lines || track->format == RUBRAVIEW_SUBTITLE_ASS)) {
        /* the block before may be the file's last, with no line end or no blank line after it */
        const char *b = (const char *)track->source.ptr + pl->block_at;
        size_t bl = pl->block_len;
        bool line_ended = bl > 0 && b[bl - 1] == '\n';
        if (!line_ended) { proven_sys_mem_copy(out + n, eol, eol_len); n += eol_len; }
        if (lines && !ends_blank(rubraview_bytes_view(b, bl))) { proven_sys_mem_copy(out + n, eol, eol_len); n += eol_len; }
    }
    swap_t swaps[3] = { { pl->start_at, pl->start_len, start }, { pl->end_at, pl->end_len, end },
                        { pl->text_at, words.size ? pl->text_len : 0, words } };   /* no words given: its own stay */
    if (!copy_swapped(out, &n, cap, track->source, pl->block_at, pl->block_len, swaps, 3)) return empty;
    /* (a SAMI caption's closing SYNC is `added_close`: it goes where its own time does) */
    if ((lines || track->format == RUBRAVIEW_SUBTITLE_ASS) && (n == 0 || out[n - 1] != '\n')) {
        if (n + eol_len > cap) return empty;
        proven_sys_mem_copy(out + n, eol, eol_len); n += eol_len;
    }
    if (lines && !ends_blank(rubraview_bytes_view(out, n))) {
        if (n + eol_len > cap) return empty;
        proven_sys_mem_copy(out + n, eol, eol_len); n += eol_len;
    }
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)out, .size = n };
}

static proven_u8str_view_t write_time(proven_arena_t *arena, rubraview_subtitle_format_t format, double seconds) {
    char buf[40];
    if (!(seconds > 0.0)) seconds = 0.0;
    if (seconds > 359999.0) seconds = 359999.0;
    long long ms = (long long)(seconds * 1000.0 + 0.5);
    int n;
    if (format == RUBRAVIEW_SUBTITLE_SMI) {
        n = rubraview_fmt_cut(buf, sizeof(buf), "{}", PROVEN_ARG((long long)ms));
    } else if (format == RUBRAVIEW_SUBTITLE_ASS) {
        long long cs = (long long)(seconds * 100.0 + 0.5);
        n = rubraview_fmt_cut(buf, sizeof(buf), "{}:{:02}:{:02}.{:02}", PROVEN_ARG((long long)(cs / 360000)), PROVEN_ARG((long long)(cs / 6000 % 60)), PROVEN_ARG((long long)(cs / 100 % 60)), PROVEN_ARG((long long)(cs % 100)));
    } else {
        n = rubraview_fmt_cut(buf, sizeof(buf), "{:02}:{:02}:{:02}{}{:03}", PROVEN_ARG((long long)(ms / 3600000)), PROVEN_ARG((long long)(ms / 60000 % 60)), PROVEN_ARG((long long)(ms / 1000 % 60)),
                     PROVEN_ARG((char)(format == RUBRAVIEW_SUBTITLE_VTT ? '.' : ',')), PROVEN_ARG((long long)(ms % 1000)));
    }
    return n > 0 ? arena_copy(arena, rubraview_bytes_view(buf, (size_t)n)) : PROVEN_LIT("");
}

/* RV-115: the empty SYNC that closes a SAMI caption made from `tpl`, at `cue`'s end; empty when `tpl` has none. */
static proven_u8str_view_t added_close(proven_arena_t *arena, const rubraview_subtitle_track_t *track, const rubraview_subtitle_cue_t *tpl,
                           const rubraview_subtitle_cue_t *cue) {
    proven_u8str_view_t empty = PROVEN_LIT("");
    const rubraview_subtitle_place_t *pl = &tpl->place;
    if (!place_in(track, pl->close_at, pl->close_len)) return empty;
    proven_u8str_view_t end = write_time(arena, track->format, cue->end_seconds);
    size_t cap = pl->close_len + end.size + 8;
    proven_result_mem_mut_t res = proven_arena_alloc(arena, cap);
    if (!proven_is_ok(res.err) || end.size == 0) return empty;
    char *out = (char*)(void*)res.value.ptr;
    size_t n = 0;
    swap_t close[1] = { { pl->end_at, pl->end_len, end } };
    if (!copy_swapped(out, &n, cap, track->source, pl->close_at, pl->close_len, close, 1)) return empty;
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)out, .size = n };
}

typedef struct patch {
    size_t at, len; proven_u8str_view_t with; size_t seq; bool cut;
    double when; int smi;   /* RV-115: a SAMI insertion — 1 a caption, 2 its closing SYNC — placed by its time */
} patch_t;

/* RV-115: where a SAMI piece of time `when` goes so the SYNCs stay in order of time: before the first SYNC
   that is not being taken out and starts later (a caption) or not earlier (a closing SYNC); else before `</BODY>`. */
static size_t smi_insert_at(const rubraview_subtitle_track_t *track, const patch_t *patches, size_t count, double when, int smi) {
    proven_u8str_view_t t = track->source;
    for (size_t i = 0; i + 5 < t.size; ++i) {
        if (t.ptr[i] != '<') continue;
        proven_u8str_view_t rest = { .ptr = t.ptr + i, .size = t.size - i };
        if (proven_u8str_view_starts_with_ascii_ci(rest, PROVEN_LIT("</body"))) return i;
        if (!proven_u8str_view_starts_with_ascii_ci(rest, PROVEN_LIT("<sync"))) continue;
        bool cut = false;
        for (size_t k = 0; k < count && !cut; ++k) cut = patches[k].cut && i >= patches[k].at && i < patches[k].at + patches[k].len;
        if (cut) continue;
        size_t v = i + 5, stop = i;
        while (stop < t.size && t.ptr[stop] != '>') stop++;
        double ms = -1.0;
        for (; v + 5 < stop; ++v) {
            if (!proven_u8str_view_starts_with_ascii_ci((proven_u8str_view_t){ .ptr = t.ptr + v, .size = stop - v }, PROVEN_LIT("start"))) continue;
            size_t d = v + 5;
            while (d < stop && (t.ptr[d] == ' ' || t.ptr[d] == '=' || t.ptr[d] == '"')) d++;
            ms = 0.0;
            while (d < stop && t.ptr[d] >= '0' && t.ptr[d] <= '9') { ms = ms * 10.0 + (t.ptr[d] - '0'); d++; }
            break;
        }
        double at = ms / 1000.0;
        long long a = (long long)(at * 1000.0 + 0.5), w = (long long)(when * 1000.0 + 0.5);
        if (ms >= 0.0 && (smi == 2 ? a >= w : a > w)) return i;
    }
    return t.size;
}

static int patch_order(const void *a, const void *b) {
    const patch_t *x = a, *y = b;
    if (x->at != y->at) return x->at < y->at ? -1 : 1;
    if ((x->len == 0) != (y->len == 0)) return x->len == 0 ? -1 : 1;   /* an insertion before what is written over there */
    if (x->smi && y->smi) {                                             /* SAMI pieces at one place: by time, a closing SYNC first */
        if (x->when != y->when) return x->when < y->when ? -1 : 1;
        if (x->smi != y->smi) return x->smi == 2 ? -1 : 1;
    }
    return x->seq < y->seq ? -1 : x->seq > y->seq ? 1 : 0;              /* insertions at one place in the order of their cues */
}

/* RV-407: a SubRip file lines were put into: its blocks numbered one after another again, from the first one's number;
   every other byte as it is. `whole` itself when there is no room. */
static proven_u8str_view_t srt_numbered(proven_arena_t *arena, proven_u8str_view_t whole, size_t blocks) {
    if (blocks > (SIZE_MAX / 2 - whole.size) / 20) return whole;
    size_t cap = whole.size + blocks * 20 + 1, n = 0;
    proven_result_mem_mut_t res = proven_arena_alloc(arena, cap);
    if (!proven_is_ok(res.err)) return whole;
    char *out = (char *)(void *)res.value.ptr;
    const char *t = (const char *)whole.ptr;
    size_t at = whole.size >= 3 && proven_sys_mem_cmp(t, "\xEF\xBB\xBF", 3) == 0 ? 3 : 0;
    proven_sys_mem_copy(out, t, at);
    n = at;
    bool blank = true;
    int64_t number = -1;
    while (at < whole.size) {
        size_t end = at, digits = at;
        while (end < whole.size && t[end] != '\n') ++end;
        while (digits < end && t[digits] >= '0' && t[digits] <= '9') ++digits;
        size_t text = end;
        while (text > at && (t[text - 1] == '\r' || t[text - 1] == ' ' || t[text - 1] == '\t')) --text;
        size_t past = end < whole.size ? end + 1 : end, next = past;
        while (next < whole.size && t[next] != '\n') ++next;
        bool arrow = false;
        for (size_t k = past; k + 3 <= next && !arrow; ++k) arrow = t[k] == '-' && t[k + 1] == '-' && t[k + 2] == '>';
        bool empty_line = text == at;
        if (blank && digits > at && digits == text && digits - at < 10 && arrow) {
            if (number < 0) { number = 0; for (size_t k = at; k < digits; ++k) number = number * 10 + (t[k] - '0'); }
            else ++number;
            char buf[24];
            int k = rubraview_fmt_cut(buf, sizeof buf, "{}", PROVEN_ARG(number));
            if (k <= 0 || n + (size_t)k + (past - digits) >= cap) return whole;
            proven_sys_mem_copy(out + n, buf, (size_t)k);
            n += (size_t)k;
            at = digits;
        }
        if (n + (past - at) >= cap) return whole;
        proven_sys_mem_copy(out + n, t + at, past - at);
        n += past - at;
        blank = empty_line;
        at = past;
    }
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)out, .size = n };
}

proven_u8str_view_t rubraview_subtitle_patched(proven_arena_t *arena, const rubraview_subtitle_track_t *track, const char **out_why) {
    if (track && track->made && track->format != RUBRAVIEW_SUBTITLE_LRC) {   /* R455: no file yet: the whole of it */
        proven_u8str_view_t whole = rubraview_subtitle_written_as(arena, track, track->format, NULL, NULL);
        if (whole.size == 0 && out_why) *out_why = N_("there is nothing to write yet");
        return whole;
    }
    if (track && track->format == RUBRAVIEW_SUBTITLE_LRC) {   /* R404.1: the LRC writer, not the patches */
        proven_u8str_view_t whole = rubraview_subtitle_lrc_written(arena, track);
        if (whole.size == 0 && out_why) *out_why = "the lyrics could not be written";
        return whole;
    }
    proven_u8str_view_t empty = PROVEN_LIT("");
    const char *why_sink = NULL;
    if (!out_why) out_why = &why_sink;
    *out_why = NULL;
    if (!arena || !track || track->source.size == 0) { *out_why = N_("the subtitle's file was not kept"); return empty; }
    if (!rubraview_subtitle_changed(track)) return track->source;

    /* Three places a cue at most. */
    if (track->count > SIZE_MAX / 4 / sizeof(patch_t)) { *out_why = N_("too many subtitles"); return empty; }
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, track->count * 4 + 1, sizeof(patch_t));
    if (!proven_is_ok(res.err)) { *out_why = N_("no memory"); return empty; }
    patch_t *patches = (patch_t*)(void*)res.value.ptr;
    size_t count = 0;

    /* RV-115: a SAMI caption moved past others in time is moved in the file too — taken out where it was and
       written again after the unchanged caption before it — since a SAMI file is read in the order of its SYNCs. */
    bool *moved = NULL;
    if (track->format == RUBRAVIEW_SUBTITLE_SMI) {
        proven_result_mem_mut_t mres = rubraview_arena_alloc_array(arena, track->count ? track->count : 1, sizeof(bool));
        if (!proven_is_ok(mres.err)) { *out_why = N_("no memory"); return empty; }
        moved = (bool*)(void*)mres.value.ptr;
        proven_sys_mem_set(moved, 0, track->count * sizeof(bool));
        size_t gap_from = 0;
        size_t before = 0;            /* the block of the unchanged caption before the gap */
        bool have_before = false;
        for (size_t i = 0; i <= track->count; ++i) {
            const rubraview_subtitle_cue_t *c = i < track->count ? &track->cues[i] : NULL;
            bool fixed = c && !c->added && !c->removed && !c->time_changed;
            if (c && !fixed) continue;
            /* the changed captions between two unchanged ones: in place only if they stand between them, in order */
            size_t after = c ? c->place.block_at : SIZE_MAX;
            size_t last = before;
            bool in_order = true;
            for (size_t k = gap_from; k < i; ++k) {
                const rubraview_subtitle_cue_t *g = &track->cues[k];
                if (g->added || g->removed || !g->time_changed) continue;
                size_t at = g->place.block_at;
                if ((have_before && at < last) || at > after || (!have_before && k > gap_from && at < last)) in_order = false;
                last = at;
            }
            for (size_t k = gap_from; k < i && !in_order; ++k) {
                const rubraview_subtitle_cue_t *g = &track->cues[k];
                if (!g->added && !g->removed && g->time_changed && place_in(track, g->place.block_at, g->place.block_len)) moved[k] = true;
            }
            if (c) { before = c->place.block_at; have_before = true; gap_from = i + 1; }
        }
    }

    for (size_t i = 0; i < track->count; ++i) {
        const rubraview_subtitle_cue_t *cue = &track->cues[i];
        if (cue->added && cue->removed) continue;
        if (moved && moved[i]) {
            patches[count++] = (patch_t){ cue->place.block_at, cue->place.block_len, empty, i, true, 0.0, 0 };
            if (place_in(track, cue->place.close_at, cue->place.close_len)) {
                patches[count++] = (patch_t){ cue->place.close_at, cue->place.close_len, empty, i, true, 0.0, 0 };
            }
            /* written again after the nearest caption before it that stays, or before the first that does */
            const rubraview_subtitle_cue_t *tpl = NULL;
            bool after = true;
            for (size_t k = i; k > 0 && !tpl; --k) {
                const rubraview_subtitle_cue_t *c = &track->cues[k - 1];
                if (!c->added && !c->removed && !moved[k - 1] && place_in(track, c->place.block_at, c->place.block_len)) tpl = c;
            }
            for (size_t k = i + 1; k < track->count && !tpl; ++k) {
                const rubraview_subtitle_cue_t *c = &track->cues[k];
                if (!c->added && !c->removed && !moved[k] && place_in(track, c->place.block_at, c->place.block_len)) { tpl = c; after = false; }
            }
            size_t at = tpl ? tpl->place.block_at : track->source.size;
            if (tpl && after) {
                at = tpl->place.block_at + tpl->place.block_len;
                if (place_in(track, tpl->place.close_at, tpl->place.close_len) && tpl->place.close_at + tpl->place.close_len > at) {
                    at = tpl->place.close_at + tpl->place.close_len;
                }
            }
            proven_u8str_view_t block = added_block(arena, track, cue, cue, false, cue->text_changed ? cue->written : empty);
            if (block.size == 0) { *out_why = N_("a moved caption could not be written"); return empty; }
            patches[count++] = (patch_t){ at, 0, block, i, false, cue->start_seconds, 1 };
            proven_u8str_view_t close = added_close(arena, track, cue, cue);
            if (close.size > 0) patches[count++] = (patch_t){ at, 0, close, i, false, cue->end_seconds, 2 };
            continue;
        }
        if (cue->removed) {   /* RV-115: its block out, and a SAMI caption's closing SYNC with it */
            patches[count++] = (patch_t){ cue->place.block_at, cue->place.block_len, empty, i, true, 0.0, 0 };
            if (place_in(track, cue->place.close_at, cue->place.close_len)) {
                patches[count++] = (patch_t){ cue->place.close_at, cue->place.close_len, empty, i, true, 0.0, 0 };
            }
            continue;
        }
        if (cue->added) {     /* RV-115: written in as the nearest cue of the file's own, after it or before it */
            const rubraview_subtitle_cue_t *tpl = NULL;
            bool after = true;
            for (size_t k = i; k > 0 && !tpl; --k) {
                const rubraview_subtitle_cue_t *c = &track->cues[k - 1];
                if (!c->added && !c->removed && place_in(track, c->place.block_at, c->place.block_len)) tpl = c;
            }
            for (size_t k = i + 1; k < track->count && !tpl; ++k) {
                const rubraview_subtitle_cue_t *c = &track->cues[k];
                if (!c->added && !c->removed && place_in(track, c->place.block_at, c->place.block_len)) { tpl = c; after = false; }
            }
            if (!tpl) { *out_why = N_("a new subtitle has no other in the file to be written as"); return empty; }
            size_t at = tpl->place.block_at;
            if (after) {
                at = tpl->place.block_at + tpl->place.block_len;
                if (place_in(track, tpl->place.close_at, tpl->place.close_len) && tpl->place.close_at + tpl->place.close_len > at) {
                    at = tpl->place.close_at + tpl->place.close_len;
                }
            }
            proven_u8str_view_t block = added_block(arena, track, tpl, cue, after, cue->written);
            if (block.size == 0) { *out_why = N_("a new subtitle could not be written"); return empty; }
            bool smi = track->format == RUBRAVIEW_SUBTITLE_SMI;
            patches[count++] = (patch_t){ at, 0, block, i, false, cue->start_seconds, smi ? 1 : 0 };
            proven_u8str_view_t close = smi ? added_close(arena, track, tpl, cue) : empty;
            if (close.size > 0) patches[count++] = (patch_t){ at, 0, close, i, false, cue->end_seconds, 2 };
            continue;
        }
        if (cue->time_changed) {
            if (!place_in(track, cue->place.start_at, cue->place.start_len)) { *out_why = N_("a moved subtitle has no place in the file"); return empty; }
            patches[count++] = (patch_t){ cue->place.start_at, cue->place.start_len, write_time(arena, track->format, cue->start_seconds), i, false, 0.0, 0 };
            if (place_in(track, cue->place.end_at, cue->place.end_len)) {
                patches[count++] = (patch_t){ cue->place.end_at, cue->place.end_len, write_time(arena, track->format, cue->end_seconds), i, false, 0.0, 0 };
            }
        }
        if (cue->text_changed) {
            if (!place_in(track, cue->place.text_at, cue->place.text_len)) { *out_why = N_("an edited subtitle has no place in the file"); return empty; }
            patches[count++] = (patch_t){ cue->place.text_at, cue->place.text_len, cue->written, i, false, 0.0, 0 };
        }
    }
    for (size_t i = 0; i < count; ++i) {   /* SAMI insertions by their time */
        if (patches[i].smi) patches[i].at = smi_insert_at(track, patches, count, patches[i].when, patches[i].smi);
    }
    qsort(patches, count, sizeof(patches[0]), patch_order);

    /* Two captions of a SAMI may share one SYNC (a class each): the same
       place written twice is written once; places that only overlap are
       a file this cannot save. */
    size_t kept = 0, grow = 0;
    for (size_t i = 0; i < count; ++i) {
        if (patches[i].with.size == 0 && !patches[i].cut) { *out_why = N_("a time or a text could not be written"); return empty; }
        if (kept > 0 && patches[i].len > 0 && patches[i].at == patches[kept - 1].at && patches[i].len == patches[kept - 1].len) continue;
        if (kept > 0 && patches[i].at < patches[kept - 1].at + patches[kept - 1].len) { *out_why = N_("two changes touch the same place in the file"); return empty; }
        patches[kept++] = patches[i];
        if (patches[i].with.size > SIZE_MAX / 2 - grow) { *out_why = N_("too long"); return empty; }
        grow += patches[i].with.size;
    }
    if (track->source.size > SIZE_MAX / 2 - grow) { *out_why = N_("too long"); return empty; }
    proven_result_mem_mut_t out_res = proven_arena_alloc(arena, track->source.size + grow + 1);
    if (!proven_is_ok(out_res.err)) { *out_why = N_("no memory"); return empty; }
    char *out = (char*)(void*)out_res.value.ptr;
    size_t n = 0, from = 0;
    for (size_t i = 0; i < kept; ++i) {
        proven_sys_mem_copy(out + n, track->source.ptr + from, patches[i].at - from);
        n += patches[i].at - from;
        proven_sys_mem_copy(out + n, patches[i].with.ptr, patches[i].with.size);
        n += patches[i].with.size;
        from = patches[i].at + patches[i].len;
    }
    proven_sys_mem_copy(out + n, track->source.ptr + from, track->source.size - from);
    n += track->source.size - from;
    out[n] = '\0';
    proven_u8str_view_t whole = { .ptr = (const proven_byte_t *)out, .size = n };
    bool put_in = false;
    for (size_t i = 0; i < track->count && !put_in; ++i) put_in = track->cues[i].added && !track->cues[i].removed;
    return put_in && track->format == RUBRAVIEW_SUBTITLE_SRT ? srt_numbered(arena, whole, track->count) : whole;
}

proven_u8str_view_t rubraview_subtitle_backup_path(proven_arena_t *arena, proven_u8str_view_t path, unsigned number) {
    proven_u8str_view_t empty = PROVEN_LIT("");
    if (!arena || path.size == 0 || path.size > 32000) return empty;
    proven_u8str_view_t ext = rubraview_path_ext(path);
    size_t stem = path.size - ext.size;
    char mark[32];
    int m = rubraview_fmt_cut(mark, sizeof(mark), ".old{}", PROVEN_ARG((unsigned)number));
    if (m <= 0) return empty;
    proven_result_mem_mut_t res = proven_arena_alloc(arena, path.size + (size_t)m + 1);
    if (!proven_is_ok(res.err)) return empty;
    char *out = (char*)(void*)res.value.ptr;
    proven_sys_mem_copy(out, path.ptr, stem);
    proven_sys_mem_copy(out + stem, mark, (size_t)m);
    proven_sys_mem_copy(out + stem + (size_t)m, path.ptr + stem, ext.size);
    out[path.size + (size_t)m] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)out, .size = path.size + (size_t)m };
}

/* ---- RV-369 (R404.1, R404.2): the LRC writer, and words made a track ---- */

typedef struct lrc_out { char *p; size_t n, cap; bool ok; } lrc_out_t;

static void lrc_put(lrc_out_t *o, const void *bytes, size_t len) {
    if (!o->ok || len > o->cap - o->n) { o->ok = false; return; }
    proven_sys_mem_copy(o->p + o->n, bytes, len);
    o->n += len;
}

static void lrc_tag(lrc_out_t *o, double seconds) {
    if (!(seconds >= 0.0)) seconds = 0.0;
    long long cs = llround(seconds * 100.0);
    char t[24];
    int n = rubraview_fmt_cut(t, sizeof t, "[{:02}:{:02}.{:02}]", PROVEN_ARG((long long)(cs / 6000)), PROVEN_ARG((long long)((cs / 100) % 60)), PROVEN_ARG((long long)(cs % 100)));
    if (n > 0) lrc_put(o, t, (size_t)n);
}

static bool lrc_is_header(proven_u8str_view_t line) {
    if (line.size >= 3 && line.ptr[0] == 0xEF && line.ptr[1] == 0xBB && line.ptr[2] == 0xBF) { line.ptr += 3; line.size -= 3; }
    line = proven_u8str_view_trim(line);
    if (line.size < 4 || line.ptr[0] != '[' || line.ptr[line.size - 1] != ']') return false;
    size_t i = 1;
    while (i < line.size && ((line.ptr[i] >= 'a' && line.ptr[i] <= 'z') || (line.ptr[i] >= 'A' && line.ptr[i] <= 'Z') || line.ptr[i] == '#')) ++i;
    if (i == 1 || i >= line.size || line.ptr[i] != ':') return false;
    proven_u8str_view_t inside = { line.ptr + 1, line.size - 2 };
    return !proven_u8str_view_starts_with_ascii_ci(inside, PROVEN_LIT("offset:"));   /* the times hold it now */
}

proven_u8str_view_t rubraview_subtitle_lrc_written(proven_arena_t *arena, const rubraview_subtitle_track_t *track) {
    if (!arena || !track || track->format != RUBRAVIEW_SUBTITLE_LRC) return PROVEN_LIT("");
    const char *eol = source_eol(track);
    size_t eol_len = proven_cstr_len(eol);
    size_t cap = track->source.size + 64;
    for (size_t i = 0; i < track->count; ++i) cap += 16 + track->cues[i].written.size + track->cues[i].text.size + eol_len;
    proven_result_mem_mut_t res = proven_arena_alloc(arena, cap + 1);
    if (!proven_is_ok(res.err)) return PROVEN_LIT("");
    lrc_out_t o = { .p = (char *)res.value.ptr, .cap = cap, .ok = true };
    bool marked = track->source.size >= 3 && track->source.ptr[0] == 0xEF && track->source.ptr[1] == 0xBB && track->source.ptr[2] == 0xBF;
    if (marked) lrc_put(&o, "\xEF\xBB\xBF", 3);   /* the file's UTF-8 mark kept */
    /* the file's tag lines, as they are (without the mark: it is put once, above) */
    scanner_t s = { .ptr = (const char *)track->source.ptr, .len = track->source.size, .pos = 0 };
    while (!at_end(&s)) {
        proven_u8str_view_t line = next_line(&s);
        if (lrc_is_header(line)) {
            if (line.size >= 3 && line.ptr[0] == 0xEF && line.ptr[1] == 0xBB && line.ptr[2] == 0xBF) { line.ptr += 3; line.size -= 3; }
            lrc_put(&o, line.ptr, line.size);
            lrc_put(&o, eol, eol_len);
        }
    }
    /* each line once: the cues of one group together, the groups in the order of their first time */
    proven_result_mem_mut_t done_res = proven_arena_alloc(arena, track->count + 1);
    if (!proven_is_ok(done_res.err)) return PROVEN_LIT("");
    bool *done = (bool *)done_res.value.ptr;
    for (size_t i = 0; i < track->count; ++i) done[i] = track->cues[i].removed;
    for (size_t i = 0; i < track->count; ++i) {   /* the cues are in time order: the first not done begins the next line */
        if (done[i]) continue;
        const rubraview_subtitle_cue_t *head = &track->cues[i];
        for (size_t j = i; j < track->count; ++j) {
            const rubraview_subtitle_cue_t *c = &track->cues[j];
            if (done[j] || (j != i && (head->group == 0 || c->group != head->group))) continue;
            lrc_tag(&o, c->start_seconds);
            done[j] = true;
        }
        proven_u8str_view_t words = head->text_changed || head->added ? head->written
                                  : place_in(track, head->place.text_at, head->place.text_len)
                                    ? (proven_u8str_view_t){ track->source.ptr + head->place.text_at, head->place.text_len } : head->text;
        lrc_put(&o, words.ptr, words.size);
        lrc_put(&o, eol, eol_len);
    }
    if (!o.ok) return PROVEN_LIT("");
    o.p[o.n] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)o.p, .size = o.n };
}

rubraview_subtitle_track_t rubraview_subtitle_lrc_from_words(proven_arena_t *arena, proven_u8str_view_t words, double length_seconds) {
    rubraview_subtitle_track_t track = { .format = RUBRAVIEW_SUBTITLE_LRC };
    if (!arena) return track;
    size_t lines = 0;
    scanner_t s = { .ptr = (const char *)words.ptr, .len = words.size, .pos = 0 };
    while (!at_end(&s)) if (proven_u8str_view_trim(next_line(&s)).size > 0) ++lines;
    if (lines == 0) return track;
    if (!(length_seconds > 0.0)) length_seconds = (double)lines * 4.0;
    double step = length_seconds / (double)lines;
    cue_buf_t cues = {0};
    s.pos = 0;
    uint32_t group = 0;
    while (!at_end(&s)) {
        proven_u8str_view_t line = proven_u8str_view_trim(next_line(&s));
        if (line.size == 0) continue;
        double start = step * (double)group;
        rubraview_subtitle_cue_t cue = { .start_seconds = start, .end_seconds = start + step, .text = line, .written = line,
                                         .added = true, .group = ++group };
        (void)cue_push(arena, &cues, cue);
    }
    track.cues = cues.data;
    track.count = cues.count;
    return track;
}
