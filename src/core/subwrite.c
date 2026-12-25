/* RV-406 (R455): subtitles and lyrics written whole in another format, made from nothing, and timed by tapping. */
#include "rubraview/subwrite.h"
#include "rubraview/number.h"
#include <math.h>
#include <string.h>

/* ---- the file being made ---- */

typedef struct out { char *p; size_t n, cap; bool ok; } out_t;

static void put(out_t *o, const void *bytes, size_t len) {
    if (!o->ok || len > o->cap - o->n) { o->ok = false; return; }
    if (len) proven_sys_mem_copy(o->p + o->n, bytes, len);
    o->n += len;
}
static void puts8(out_t *o, const char *s) { put(o, s, proven_cstr_len(s)); }

/* ---- one line's words, read with their look ---- */

#define NO_COLOUR 0xFFFFFFFFu

typedef struct look { bool bold, italic, under; uint32_t colour; } look_t;   /* 0xRRGGBB, or none */

static bool look_same(look_t a, look_t b) { return a.bold == b.bold && a.italic == b.italic && a.under == b.under && a.colour == b.colour; }

typedef struct emit {
    out_t *o;
    rubraview_subtitle_format_t to;
    look_t want, on;       /* the look of the next character, and the one the tags written give */
    bool   any, space, line;   /* something written; a space, a line break held back until a word follows */
    uint32_t losses;
} emit_t;

static void open_tags(emit_t *e, look_t l) {
    if (e->to == RUBRAVIEW_SUBTITLE_ASS) {
        if (l.bold) puts8(e->o, "{\\b1}");
        if (l.italic) puts8(e->o, "{\\i1}");
        if (l.under) puts8(e->o, "{\\u1}");
        if (l.colour != NO_COLOUR) {
            char t[24];
            uint32_t bgr = ((l.colour & 0xFFu) << 16) | (l.colour & 0xFF00u) | ((l.colour >> 16) & 0xFFu);
            int n = rubraview_fmt_cut(t, sizeof t, "{{\\c&H{:06X}&}}", PROVEN_ARG(bgr));
            if (n > 0) put(e->o, t, (size_t)n);
        }
        return;
    }
    if (l.colour != NO_COLOUR) {
        char t[40];
        int n = rubraview_fmt_cut(t, sizeof t, "<font color=\"#{:06X}\">", PROVEN_ARG(l.colour));
        if (n > 0) put(e->o, t, (size_t)n);
    }
    if (l.bold) puts8(e->o, "<b>");
    if (l.italic) puts8(e->o, "<i>");
    if (l.under) puts8(e->o, "<u>");
}

static void close_tags(emit_t *e, look_t l) {
    if (e->to == RUBRAVIEW_SUBTITLE_ASS) {
        if (l.bold) puts8(e->o, "{\\b0}");
        if (l.italic) puts8(e->o, "{\\i0}");
        if (l.under) puts8(e->o, "{\\u0}");
        if (l.colour != NO_COLOUR) puts8(e->o, "{\\c}");
        return;
    }
    if (l.under) puts8(e->o, "</u>");
    if (l.italic) puts8(e->o, "</i>");
    if (l.bold) puts8(e->o, "</b>");
    if (l.colour != NO_COLOUR) puts8(e->o, "</font>");
}

static const look_t PLAIN = { .colour = NO_COLOUR };

static void emit_char(emit_t *e, const char *bytes, size_t len) {
    if (len == 1 && (*bytes == ' ' || *bytes == '\t' || *bytes == '\r')) { e->space = true; return; }
    if (len == 1 && *bytes == '\n') { e->line = true; return; }
    look_t want = e->want;
    if (e->to == RUBRAVIEW_SUBTITLE_LRC && !look_same(want, PLAIN)) { e->losses |= RUBRAVIEW_SUBLOSS_LOOK; want = PLAIN; }
    if (e->to == RUBRAVIEW_SUBTITLE_VTT && want.colour != NO_COLOUR) { e->losses |= RUBRAVIEW_SUBLOSS_LOOK; want.colour = NO_COLOUR; }
    if (!look_same(want, e->on)) close_tags(e, e->on);
    if (e->line && e->any) {
        if (e->to == RUBRAVIEW_SUBTITLE_LRC) { puts8(e->o, " "); e->losses |= RUBRAVIEW_SUBLOSS_BREAKS; }
        else puts8(e->o, e->to == RUBRAVIEW_SUBTITLE_SMI ? "<br>" : e->to == RUBRAVIEW_SUBTITLE_ASS ? "\\N" : "\r\n");
    } else if (e->space && e->any) puts8(e->o, " ");
    if (!look_same(want, e->on)) { open_tags(e, want); e->on = want; }
    e->space = e->line = false;
    e->any = true;
    if (len == 1 && (e->to == RUBRAVIEW_SUBTITLE_SMI || e->to == RUBRAVIEW_SUBTITLE_VTT)) {
        if (*bytes == '&') { puts8(e->o, "&amp;"); return; }
        if (*bytes == '<') { puts8(e->o, "&lt;"); return; }
        if (*bytes == '>') { puts8(e->o, "&gt;"); return; }
    }
    if (len == 1 && e->to == RUBRAVIEW_SUBTITLE_ASS) {   /* a brace opens a tag there: the wide one is shown as a brace */
        if (*bytes == '{') { puts8(e->o, "\xEF\xBD\x9B"); return; }
        if (*bytes == '}') { puts8(e->o, "\xEF\xBD\x9D"); return; }
    }
    put(e->o, bytes, len);
}

static bool hex_colour(proven_u8str_view_t s, uint32_t *out) {
    uint32_t v = 0;
    size_t n = 0;
    for (; n < s.size && n < 8; ++n) {
        int c = s.ptr[n], d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) break;
        v = v * 16u + (uint32_t)d;
    }
    *out = v & 0xFFFFFFu;
    return n > 0;
}

/* `color=...` of a font tag, by number or by one of the names seen in SAMI files. */
static uint32_t tag_colour(proven_u8str_view_t tag) {
    static const struct { const char *name; uint32_t rgb; } NAMES[] = {
        { "white", 0xFFFFFF }, { "black", 0x000000 }, { "red", 0xFF0000 }, { "green", 0x008000 }, { "blue", 0x0000FF }, { "yellow", 0xFFFF00 },
        { "cyan", 0x00FFFF }, { "aqua", 0x00FFFF }, { "magenta", 0xFF00FF }, { "fuchsia", 0xFF00FF }, { "gray", 0x808080 }, { "grey", 0x808080 },
        { "silver", 0xC0C0C0 }, { "lime", 0x00FF00 }, { "maroon", 0x800000 }, { "navy", 0x000080 }, { "olive", 0x808000 }, { "purple", 0x800080 },
        { "teal", 0x008080 }, { "orange", 0xFFA500 }, { "pink", 0xFFC0CB }, { "skyblue", 0x87CEEB }, { "gold", 0xFFD700 }, { "violet", 0xEE82EE },
    };
    for (size_t i = 0; i + 5 < tag.size; ++i) {
        proven_u8str_view_t at = { tag.ptr + i, tag.size - i };
        if (!proven_u8str_view_starts_with_ascii_ci(at, PROVEN_LIT("color"))) continue;
        size_t v = 5;
        while (v < at.size && (at.ptr[v] == ' ' || at.ptr[v] == '=' || at.ptr[v] == '"' || at.ptr[v] == '\'')) ++v;
        proven_u8str_view_t value = { at.ptr + v, at.size - v };
        for (size_t k = 0; k < sizeof NAMES / sizeof *NAMES; ++k)
            if (proven_u8str_view_starts_with_ascii_ci(value, proven_u8str_view_from_cstr(NAMES[k].name))) return NAMES[k].rgb;
        if (value.size && value.ptr[0] == '#') { ++value.ptr; --value.size; }
        uint32_t rgb = 0;
        return hex_colour(value, &rgb) ? rgb : NO_COLOUR;
    }
    return NO_COLOUR;
}

/* What is between `{` and `}`: SubStation's tags. */
static void ass_tags(emit_t *e, proven_u8str_view_t in, bool *drawing) {
    for (size_t i = 0; i < in.size; ++i) {
        if (in.ptr[i] != '\\') continue;
        proven_u8str_view_t t = { in.ptr + i + 1, in.size - i - 1 };
        if (t.size == 0) break;
        bool digit = t.size > 1 && t.ptr[1] >= '0' && t.ptr[1] <= '9';
        if (t.ptr[0] == 'b' && digit) e->want.bold = t.ptr[1] != '0';
        else if (t.ptr[0] == 'i' && digit) e->want.italic = t.ptr[1] != '0';
        else if (t.ptr[0] == 'u' && digit) e->want.under = t.ptr[1] != '0';
        else if (t.ptr[0] == 'p' && digit) *drawing = t.ptr[1] != '0';
        else if (t.ptr[0] == 'r') e->want = PLAIN;
        else if (t.ptr[0] == 'c' || (t.size > 1 && t.ptr[0] == '1' && t.ptr[1] == 'c')) {
            size_t k = t.ptr[0] == 'c' ? 1 : 2;
            uint32_t bgr = 0;
            if (t.size > k && t.ptr[k] == 'l') continue;   /* \clip */
            if (t.size > k + 1 && t.ptr[k] == '&' && (t.ptr[k + 1] == 'H' || t.ptr[k + 1] == 'h') &&
                hex_colour((proven_u8str_view_t){ t.ptr + k + 2, t.size - k - 2 }, &bgr))
                e->want.colour = ((bgr & 0xFFu) << 16) | (bgr & 0xFF00u) | ((bgr >> 16) & 0xFFu);
            else e->want.colour = NO_COLOUR;
        }
    }
}

/* The entities a file written by hand or by us holds; the bytes, and how many characters it took (0: none). */
static size_t entity(proven_u8str_view_t s, char out[4], size_t *len) {
    static const struct { const char *name, *bytes; } E[] = {
        { "&amp;", "&" }, { "&lt;", "<" }, { "&gt;", ">" }, { "&quot;", "\"" }, { "&apos;", "'" }, { "&nbsp;", " " }, { "&nbsp", " " },
        { "&lrm;", "" }, { "&rlm;", "" },
    };
    for (size_t k = 0; k < sizeof E / sizeof *E; ++k) {
        if (!proven_u8str_view_starts_with_ascii_ci(s, proven_u8str_view_from_cstr(E[k].name))) continue;
        *len = proven_cstr_len(E[k].bytes);
        if (*len) out[0] = E[k].bytes[0];
        return proven_cstr_len(E[k].name);
    }
    return 0;
}

/* A line's words as its own format writes them, `raw`, into `e`'s format. */
static void convert(emit_t *e, proven_u8str_view_t raw, rubraview_subtitle_format_t from) {
    bool ass = from == RUBRAVIEW_SUBTITLE_ASS, smi = from == RUBRAVIEW_SUBTITLE_SMI, drawing = false;
    uint32_t fonts[16];
    size_t depth = 0;
    e->want = e->on = PLAIN;
    e->any = e->space = e->line = false;
    for (size_t i = 0; i < raw.size; ) {
        proven_u8str_view_t rest = { raw.ptr + i, raw.size - i };
        char c = (char)raw.ptr[i];
        if (c == '{' && (ass || (rest.size > 1 && rest.ptr[1] == '\\' && from != RUBRAVIEW_SUBTITLE_LRC))) {
            size_t end = 1;
            while (end < rest.size && rest.ptr[end] != '}') ++end;
            ass_tags(e, (proven_u8str_view_t){ rest.ptr + 1, end - 1 }, &drawing);
            i += end < rest.size ? end + 1 : end;
            continue;
        }
        if (c == '<' && !ass) {
            size_t end = 1;
            while (end < rest.size && rest.ptr[end] != '>') ++end;
            proven_u8str_view_t tag = { rest.ptr + 1, end - 1 };
            bool shut = tag.size > 0 && tag.ptr[0] == '/';
            if (shut) { ++tag.ptr; --tag.size; }
            char k = tag.size ? (char)(tag.ptr[0] | 0x20) : 0;
            char after = tag.size > 1 ? (char)tag.ptr[1] : ' ';
            bool one = after == ' ' || after == '.' || after == '/' || after == '\t';
            if (k == 'b' && one) e->want.bold = !shut;
            else if (k == 'i' && one) e->want.italic = !shut;
            else if (k == 'u' && one) e->want.under = !shut;
            else if (proven_u8str_view_starts_with_ascii_ci(tag, PROVEN_LIT("br")) || (smi && k == 'p' && one)) e->line = true;
            else if (proven_u8str_view_starts_with_ascii_ci(tag, PROVEN_LIT("font"))) {
                if (shut) e->want.colour = depth > 0 ? fonts[--depth] : NO_COLOUR;
                else {
                    if (depth < sizeof fonts / sizeof *fonts) fonts[depth++] = e->want.colour;
                    uint32_t rgb = tag_colour(tag);
                    if (rgb != NO_COLOUR) e->want.colour = rgb;
                }
            } else if (from == RUBRAVIEW_SUBTITLE_LRC && k >= '0' && k <= '9') e->losses |= RUBRAVIEW_SUBLOSS_WORDS;
            i += end < rest.size ? end + 1 : end;
            continue;
        }
        if (ass && c == '\\' && rest.size > 1 && (rest.ptr[1] == 'N' || rest.ptr[1] == 'n' || rest.ptr[1] == 'h')) {
            emit_char(e, rest.ptr[1] == 'h' ? " " : "\n", 1);
            i += 2;
            continue;
        }
        if (c == '&' && (smi || from == RUBRAVIEW_SUBTITLE_VTT)) {
            char b[4];
            size_t len = 0, took = entity(rest, b, &len);
            if (took) { if (len) emit_char(e, b, len); i += took; continue; }
        }
        size_t len = (unsigned char)c < 0x80 ? 1 : (unsigned char)c < 0xE0 ? 2 : (unsigned char)c < 0xF0 ? 3 : 4;
        if (len > rest.size) len = rest.size;
        if (!drawing) emit_char(e, c == '\n' && smi ? " " : (const char *)rest.ptr, len);
        i += len;
    }
    close_tags(e, e->on);
}

/* ---- the track's lines ---- */

static bool shown(const rubraview_subtitle_track_t *t, const rubraview_subtitle_cue_t *c) {
    return !c->removed && (t->shown_language.size == 0 || proven_u8str_view_eq(c->language, t->shown_language));
}

static proven_u8str_view_t raw_of(const rubraview_subtitle_track_t *t, const rubraview_subtitle_cue_t *c) {
    if (c->text_changed || c->added) return c->written;
    if (c->place.text_len > 0 && c->place.text_at <= t->source.size && c->place.text_len <= t->source.size - c->place.text_at)
        return (proven_u8str_view_t){ t->source.ptr + c->place.text_at, c->place.text_len };
    return c->text;
}

/* The next line shown after `i`, or the count. */
static size_t next_shown(const rubraview_subtitle_track_t *t, size_t i) {
    for (++i; i < t->count; ++i) if (shown(t, &t->cues[i])) return i;
    return t->count;
}

const char *rubraview_subtitle_format_ext(rubraview_subtitle_format_t format) {
    switch (format) {
        case RUBRAVIEW_SUBTITLE_SRT: return ".srt";
        case RUBRAVIEW_SUBTITLE_SMI: return ".smi";
        case RUBRAVIEW_SUBTITLE_VTT: return ".vtt";
        case RUBRAVIEW_SUBTITLE_ASS: return ".ass";
        case RUBRAVIEW_SUBTITLE_LRC: return ".lrc";
        default: return "";
    }
}

static void put_time(out_t *o, rubraview_subtitle_format_t f, double s) {
    char t[40];
    if (!(s > 0.0)) s = 0.0;
    if (s > 359999.0) s = 359999.0;
    int n = 0;
    if (f == RUBRAVIEW_SUBTITLE_ASS || f == RUBRAVIEW_SUBTITLE_LRC) {
        long long cs = llround(s * 100.0);
        n = f == RUBRAVIEW_SUBTITLE_LRC
          ? rubraview_fmt_cut(t, sizeof t, "[{:02}:{:02}.{:02}]", PROVEN_ARG(cs / 6000), PROVEN_ARG(cs / 100 % 60), PROVEN_ARG(cs % 100))
          : rubraview_fmt_cut(t, sizeof t, "{}:{:02}:{:02}.{:02}", PROVEN_ARG(cs / 360000), PROVEN_ARG(cs / 6000 % 60), PROVEN_ARG(cs / 100 % 60), PROVEN_ARG(cs % 100));
    } else {
        long long ms = llround(s * 1000.0);
        n = f == RUBRAVIEW_SUBTITLE_SMI ? rubraview_fmt_cut(t, sizeof t, "{}", PROVEN_ARG(ms))
          : rubraview_fmt_cut(t, sizeof t, "{:02}:{:02}:{:02}{}{:03}", PROVEN_ARG(ms / 3600000), PROVEN_ARG(ms / 60000 % 60), PROVEN_ARG(ms / 1000 % 60),
                          PROVEN_ARG((char)(f == RUBRAVIEW_SUBTITLE_VTT ? '.' : ',')), PROVEN_ARG(ms % 1000));
    }
    if (n > 0) put(o, t, (size_t)n);
}

/* A name on one line, without what would end the place it goes in. */
static void put_name(out_t *o, proven_u8str_view_t s, const char *not_these) {
    for (size_t i = 0; i < s.size; ++i) {
        char c = (char)s.ptr[i];
        if ((unsigned char)c < 0x20 || rubraview_mem_chr(not_these, c, proven_cstr_len(not_these))) c = ' ';
        put(o, &c, 1);
    }
}

/* SAMI's class for the words: their own script says it when the track does not. */
static const char *smi_class(const rubraview_subtitle_track_t *t, const char **lang, const char **name) {
    size_t hangul = 0, kana = 0, han = 0;
    for (size_t i = 0; i < t->count; ++i) {
        if (!shown(t, &t->cues[i])) continue;
        proven_u8str_view_t s = t->cues[i].text;
        for (size_t k = 0; k + 2 < s.size; ++k) {
            if ((s.ptr[k] & 0xF0) != 0xE0) continue;
            uint32_t cp = ((uint32_t)(s.ptr[k] & 0x0F) << 12) | ((uint32_t)(s.ptr[k + 1] & 0x3F) << 6) | (uint32_t)(s.ptr[k + 2] & 0x3F);
            if (cp >= 0xAC00 && cp <= 0xD7A3) ++hangul;
            else if (cp >= 0x3040 && cp <= 0x30FF) ++kana;
            else if (cp >= 0x4E00 && cp <= 0x9FFF) ++han;
            k += 2;
        }
    }
    if (hangul) { *lang = "ko-KR"; *name = "Korean"; return "KRCC"; }
    if (kana) { *lang = "ja-JP"; *name = "Japanese"; return "JPCC"; }
    if (han) { *lang = "zh-CN"; *name = "Chinese"; return "CNCC"; }
    *lang = "en-US"; *name = "English";
    return "ENCC";
}

proven_u8str_view_t rubraview_subtitle_written_as(proven_arena_t *arena, const rubraview_subtitle_track_t *track,
                                                  rubraview_subtitle_format_t format, const rubraview_subwrite_names_t *names,
                                                  uint32_t *losses) {
    const proven_u8str_view_t none = PROVEN_LIT("");
    uint32_t sink = 0;
    if (!losses) losses = &sink;
    *losses = 0;
    if (!arena || !track || track->count == 0 || !rubraview_subtitle_format_ext(format)[0]) return none;
    static const rubraview_subwrite_names_t NO_NAMES = { 0 };
    if (!names) names = &NO_NAMES;

    /* Six bytes at most for one (an entity), a line's times and tags, and the head. */
    size_t cap = 2048 + 6 * (names->title.size + names->artist.size + names->album.size);
    for (size_t i = 0; i < track->count; ++i) {
        size_t raw = raw_of(track, &track->cues[i]).size;
        if (raw > (SIZE_MAX / 4 - cap) / 32) return none;
        cap += 256 + raw * 8;
    }
    proven_result_mem_mut_t res = proven_arena_alloc(arena, cap + 1);
    if (!proven_is_ok(res.err)) return none;
    out_t o = { .p = (char *)res.value.ptr, .cap = cap, .ok = true };
    puts8(&o, "\xEF\xBB\xBF");
    const char *lang = "", *lname = "", *cls = "";
    if (format == RUBRAVIEW_SUBTITLE_VTT) puts8(&o, "WEBVTT\r\n\r\n");
    else if (format == RUBRAVIEW_SUBTITLE_LRC) {
        const struct { const char *tag; proven_u8str_view_t s; } T[] = { { "[ar:", names->artist }, { "[ti:", names->title }, { "[al:", names->album } };
        for (size_t i = 0; i < 3; ++i) if (T[i].s.size) { puts8(&o, T[i].tag); put_name(&o, T[i].s, "[]"); puts8(&o, "]\r\n"); }
    } else if (format == RUBRAVIEW_SUBTITLE_SMI) {
        cls = smi_class(track, &lang, &lname);
        puts8(&o, "<SAMI>\r\n<HEAD>\r\n<TITLE>");
        put_name(&o, names->title, "<>&");
        puts8(&o, "</TITLE>\r\n<STYLE TYPE=\"text/css\">\r\n<!--\r\nP { margin-left:8pt; margin-right:8pt; margin-bottom:2pt; margin-top:2pt; "
                  "text-align:center; font-size:20pt; font-family:Arial, Sans-serif; font-weight:normal; color:white; }\r\n.");
        puts8(&o, cls); puts8(&o, " { Name:"); puts8(&o, lname); puts8(&o, "; lang:"); puts8(&o, lang);
        puts8(&o, "; SAMIType:CC; }\r\n-->\r\n</STYLE>\r\n</HEAD>\r\n<BODY>\r\n");
    } else if (format == RUBRAVIEW_SUBTITLE_ASS) {
        puts8(&o, "[Script Info]\r\nTitle: ");
        put_name(&o, names->title, "");
        puts8(&o, "\r\nScriptType: v4.00+\r\nWrapStyle: 0\r\nScaledBorderAndShadow: yes\r\nPlayResX: 1920\r\nPlayResY: 1080\r\n\r\n"
                  "[V4+ Styles]\r\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, "
                  "StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\r\n"
                  "Style: Default,Arial,64,&H00FFFFFF,&H000000FF,&H00000000,&H80000000,0,0,0,0,100,100,0,0,1,3,1,2,60,60,54,1\r\n\r\n"
                  "[Events]\r\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\r\n");
    }

    if (track->format == RUBRAVIEW_SUBTITLE_ASS && format != RUBRAVIEW_SUBTITLE_ASS) *losses |= RUBRAVIEW_SUBLOSS_STYLE;
    uint32_t number = 0;
    for (size_t i = 0; i < track->count; ++i) {
        const rubraview_subtitle_cue_t *c = &track->cues[i];
        if (!shown(track, c)) { if (!c->removed) *losses |= RUBRAVIEW_SUBLOSS_LANGUAGES; continue; }
        if (c->text.size == 0) continue;   /* an LRC's empty line: it has ended the one before */
        double start = c->start_seconds + track->offset_seconds, end = c->end_seconds + track->offset_seconds;
        if (!(start > 0.0)) start = 0.0;
        if (!(end > start)) continue;
        size_t next = next_shown(track, i);
        while (next < track->count && track->cues[next].text.size == 0) next = next_shown(track, next);
        double after = next < track->count ? track->cues[next].start_seconds + track->offset_seconds : INFINITY;
        emit_t e = { .o = &o, .to = format };
        ++number;
        switch (format) {
            case RUBRAVIEW_SUBTITLE_SRT:
            case RUBRAVIEW_SUBTITLE_VTT:
                if (format == RUBRAVIEW_SUBTITLE_SRT) {
                    char t[16];
                    int n = rubraview_fmt_cut(t, sizeof t, "{}\r\n", PROVEN_ARG(number));
                    if (n > 0) put(&o, t, (size_t)n);
                }
                put_time(&o, format, start); puts8(&o, " --> "); put_time(&o, format, end); puts8(&o, "\r\n");
                convert(&e, raw_of(track, c), track->format);
                puts8(&o, "\r\n\r\n");
                break;
            case RUBRAVIEW_SUBTITLE_SMI:
                puts8(&o, "<SYNC Start="); put_time(&o, format, start); puts8(&o, "><P Class="); puts8(&o, cls); puts8(&o, ">\r\n");
                convert(&e, raw_of(track, c), track->format);
                puts8(&o, "\r\n");
                if (end < after) { puts8(&o, "<SYNC Start="); put_time(&o, format, end); puts8(&o, "><P Class="); puts8(&o, cls); puts8(&o, ">&nbsp;\r\n"); }
                break;
            case RUBRAVIEW_SUBTITLE_ASS:
                puts8(&o, "Dialogue: 0,"); put_time(&o, format, start); puts8(&o, ","); put_time(&o, format, end); puts8(&o, ",Default,,0,0,0,,");
                convert(&e, raw_of(track, c), track->format);
                puts8(&o, "\r\n");
                break;
            default:
                put_time(&o, format, start);
                convert(&e, raw_of(track, c), track->format);
                puts8(&o, "\r\n");
                if (after - end >= RUBRAVIEW_SUBWRITE_PAUSE && (isfinite(after) || track->format != RUBRAVIEW_SUBTITLE_LRC)) { put_time(&o, format, end); puts8(&o, "\r\n"); }
                else if (after - end > 0.25 && isfinite(after)) *losses |= RUBRAVIEW_SUBLOSS_ENDS;
                break;
        }
        *losses |= e.losses;
    }
    if (format == RUBRAVIEW_SUBTITLE_SMI) puts8(&o, "</BODY>\r\n</SAMI>\r\n");
    if (!o.ok || number == 0) return none;
    o.p[o.n] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)o.p, .size = o.n };
}

/* ---- made here ---- */

double rubraview_subtitle_reading_seconds(proven_u8str_view_t text) {
    double s = 0.8;
    for (size_t i = 0; i < text.size; ++i) {
        unsigned char c = text.ptr[i];
        if ((c & 0xC0) != 0x80) s += c >= 0xE0 ? 0.12 : 0.055;   /* a syllable block or a Chinese character is read slower */
    }
    return s < 1.2 ? 1.2 : s > 7.0 ? 7.0 : s;
}

/* Each line's end where the next one starts, the last ten seconds on: an LRC has no other. */
static void lrc_reend(rubraview_subtitle_track_t *t) {
    if (t->format != RUBRAVIEW_SUBTITLE_LRC) return;
    for (size_t i = 0; i < t->count; ++i) {
        double end = t->cues[i].start_seconds + 10.0;
        for (size_t k = i + 1; k < t->count; ++k) if (!t->cues[k].removed && t->cues[k].start_seconds > t->cues[i].start_seconds) { end = t->cues[k].start_seconds; break; }
        t->cues[i].end_seconds = end;
    }
}

rubraview_subtitle_track_t rubraview_subtitle_make(proven_arena_t *arena, rubraview_subtitle_format_t format,
                                                   proven_u8str_view_t words, double length_seconds) {
    if (format != RUBRAVIEW_SUBTITLE_LRC) format = RUBRAVIEW_SUBTITLE_SRT;
    rubraview_subtitle_track_t t = { .format = format, .made = true };
    if (!arena || words.size == 0) return t;
    if (words.size >= 3 && words.ptr[0] == 0xEF && words.ptr[1] == 0xBB && words.ptr[2] == 0xBF) { words.ptr += 3; words.size -= 3; }
    /* a subtitle copied whole: its times are kept */
    rubraview_subtitle_track_t read = rubraview_subtitle_parse(arena, words, RUBRAVIEW_SUBTITLE_UNKNOWN);
    if (read.count == 0) read = rubraview_subtitle_parse(arena, words, RUBRAVIEW_SUBTITLE_LRC);
    if (read.count > 0) {
        proven_u8str_view_t text = rubraview_subtitle_written_as(arena, &read, format, NULL, NULL);
        if (text.size > 0) read = rubraview_subtitle_parse(arena, text, format);
        for (size_t i = 0; i < read.count; ++i) {   /* lines of ours, not yet in a file */
            read.cues[i].written = raw_of(&read, &read.cues[i]);
            read.cues[i].added = true;
        }
        read.source = PROVEN_LIT("");
        read.made = true;
        return read;
    }
    rubraview_subtitle_track_t lines = rubraview_subtitle_lrc_from_words(arena, words, length_seconds);
    for (size_t i = 0; i < lines.count && format == RUBRAVIEW_SUBTITLE_SRT; ++i) {
        rubraview_subtitle_cue_t *c = &lines.cues[i];
        c->group = 0;
        double end = c->start_seconds + rubraview_subtitle_reading_seconds(c->text);
        if (end < c->end_seconds) c->end_seconds = end;
    }
    lines.format = format;
    lines.made = true;
    return lines;
}

/* ---- tapping ---- */

static void set_times(rubraview_subtitle_cue_t *c, double start, double end) {
    if (c->start_seconds == start && c->end_seconds == end) return;
    c->start_seconds = start;
    c->end_seconds = end;
    if (!c->added) c->time_changed = true;
}

int32_t rubraview_subtitle_tap(rubraview_subtitle_track_t *t, size_t index, double at, double length_seconds) {
    if (!t || index >= t->count || !shown(t, &t->cues[index])) return -1;
    if (!(at >= 0.0)) at = 0.0;
    if (at > 359990.0) at = 359990.0;
    size_t rank = 0, prev = t->count;
    for (size_t i = 0; i < index; ++i) if (shown(t, &t->cues[i])) { ++rank; prev = i; }
    if (prev < t->count) {
        rubraview_subtitle_cue_t *p = &t->cues[prev];
        if (at < p->start_seconds + 0.05) at = p->start_seconds + 0.05;
        if (p->end_seconds > at) set_times(p, p->start_seconds, at);
    }
    set_times(&t->cues[index], at, at + rubraview_subtitle_reading_seconds(t->cues[index].text));

    /* the lines not reached yet that would now come first */
    size_t late = 0, stop = next_shown(t, index);
    while (stop < t->count && t->cues[stop].start_seconds <= at) { ++late; stop = next_shown(t, stop); }
    if (late > 0) {
        double to = stop < t->count ? t->cues[stop].start_seconds : length_seconds > at ? length_seconds : at + 2.0 * (double)(late + 1);
        double step = (to - at) / (double)(late + 1), when = at;
        for (size_t i = next_shown(t, index); i < stop; i = next_shown(t, i)) {
            double keep = t->cues[i].end_seconds - t->cues[i].start_seconds;
            when += step;
            set_times(&t->cues[i], when, when + (keep < step ? keep : step));
        }
    }
    /* in order of start again: a stable sort, so the lines shown keep theirs */
    for (size_t i = 1; i < t->count; ++i) {
        rubraview_subtitle_cue_t key = t->cues[i];
        size_t j = i;
        while (j > 0 && t->cues[j - 1].start_seconds > key.start_seconds) { t->cues[j] = t->cues[j - 1]; --j; }
        t->cues[j] = key;
    }
    lrc_reend(t);
    for (size_t i = 0, r = 0; i < t->count; ++i) {
        if (!shown(t, &t->cues[i])) continue;
        if (r++ > rank && t->cues[i].text.size > 0) return (int32_t)i;
    }
    return -1;
}

bool rubraview_subtitle_tap_end(proven_arena_t *arena, rubraview_subtitle_track_t *t, size_t index, double at) {
    if (!t || index >= t->count || !shown(t, &t->cues[index])) return false;
    rubraview_subtitle_cue_t *c = &t->cues[index];
    if (!(at >= c->start_seconds + 0.05) || at > 359999.0) return false;
    if (t->format != RUBRAVIEW_SUBTITLE_LRC) { set_times(c, c->start_seconds, at); return true; }
    size_t next = next_shown(t, index);
    if (next < t->count && t->cues[next].text.size == 0) {   /* the empty line there already moves */
        size_t past = next_shown(t, next);
        if (past < t->count && at >= t->cues[past].start_seconds) return false;
        set_times(&t->cues[next], at, at + 1.0);
        lrc_reend(t);
        return true;
    }
    if (next < t->count && at >= t->cues[next].start_seconds) return false;
    proven_result_mem_mut_t res = arena ? rubraview_arena_alloc_array(arena, t->count + 1, sizeof *t->cues) : (proven_result_mem_mut_t){ .err = PROVEN_ERR_NOMEM };
    if (!proven_is_ok(res.err)) return false;
    rubraview_subtitle_cue_t *cues = (rubraview_subtitle_cue_t *)(void *)res.value.ptr;
    uint32_t group = 0;
    for (size_t i = 0; i < t->count; ++i) if (t->cues[i].group > group) group = t->cues[i].group;
    size_t head = index + 1;
    while (head < t->count && t->cues[head].start_seconds <= at) ++head;   /* one taken out may stand between */
    proven_sys_mem_copy(cues, t->cues, head * sizeof *cues);
    cues[head] = (rubraview_subtitle_cue_t){ .start_seconds = at, .end_seconds = at + 1.0, .added = true, .group = group + 1, .language = c->language };
    if (t->count > head) proven_sys_mem_copy(cues + head + 1, t->cues + head, (t->count - head) * sizeof *cues);
    t->cues = cues;
    t->count++;
    lrc_reend(t);
    return true;
}

/* ---- a line put in while the film plays, its words later (RV-407, R456) ---- */

int32_t rubraview_subtitle_begun(const rubraview_subtitle_track_t *t, double at) {
    int32_t found = -1;
    if (!t) return found;
    for (size_t i = 0; i < t->count && t->cues[i].start_seconds <= at; ++i) if (shown(t, &t->cues[i]) && t->cues[i].text.size > 0) found = (int32_t)i;
    return found;
}

int32_t rubraview_subtitle_insert_empty(proven_arena_t *arena, rubraview_subtitle_track_t *t, double at) {
    if (!arena || !t || !(at >= 0.0) || at > 359990.0) return -1;
    const proven_u8str_view_t word = PROVEN_LIT(RUBRAVIEW_SUBTITLE_EMPTY);
    int32_t before = rubraview_subtitle_begun(t, at);
    bool same = before >= 0 && proven_u8str_view_eq(t->cues[before].text, word);
    if (same && at < t->cues[before].start_seconds + 0.1) return before;
    double end = at + 2.0;
    for (size_t i = 0; i < t->count; ++i) {
        double next = t->cues[i].start_seconds;
        if (shown(t, &t->cues[i]) && next >= at + 0.1 && next < end) end = next;
    }
    int32_t made = rubraview_subtitle_cue_add(arena, t, at, end, word);
    if (made < 0) return -1;
    if (same && t->format != RUBRAVIEW_SUBTITLE_LRC && t->cues[before].end_seconds > at) set_times(&t->cues[before], t->cues[before].start_seconds, at);   /* it stands before the new one */
    lrc_reend(t);
    return made;
}

/* ---- as a song's words ---- */

rubraview_lyrics_t rubraview_subtitle_as_lyrics(proven_arena_t *arena, const rubraview_subtitle_track_t *t) {
    rubraview_lyrics_t l = { 0 };
    if (!arena || !t || t->count == 0) return l;
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, t->count * 2, sizeof *l.lines);
    if (!proven_is_ok(res.err)) return l;
    l.lines = (rubraview_lyric_line_t *)(void *)res.value.ptr;
    for (size_t i = 0; i < t->count; ++i) {
        const rubraview_subtitle_cue_t *c = &t->cues[i];
        if (!shown(t, c)) continue;
        proven_result_mem_mut_t text = proven_arena_alloc(arena, c->text.size + 1);
        if (!proven_is_ok(text.err)) break;
        for (size_t k = 0; k < c->text.size; ++k) text.value.ptr[k] = c->text.ptr[k] == '\n' || c->text.ptr[k] == '\r' ? ' ' : c->text.ptr[k];
        l.lines[l.count++] = (rubraview_lyric_line_t){ .time_seconds = c->start_seconds, .text = { .ptr = text.value.ptr, .size = c->text.size } };
        size_t next = next_shown(t, i);
        if (c->text.size > 0 && next < t->count && t->cues[next].start_seconds - c->end_seconds >= RUBRAVIEW_SUBWRITE_PAUSE)
            l.lines[l.count++] = (rubraview_lyric_line_t){ .time_seconds = c->end_seconds, .text = PROVEN_LIT("") };
    }
    l.offset_seconds = t->offset_seconds;
    return l;
}
