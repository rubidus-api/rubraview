/* RV-368 (R405): a theme's colours by role and its fonts, read from and written to a `.rvtheme` (theme.h). */
#include "rubraview/theme.h"
#include "rubraview/ini.h"
#include <math.h>

static const char *const ROLE_NAMES[RUBRAVIEW_ROLE_COUNT] = {
    "surface", "surface-raised", "surface-sunken", "border", "text", "text-dim", "text-on-accent", "accent", "accent-hover",
    "selection", "hover", "shade", "danger", "warning", "success", "group", "group-border", "on-picture", "picture-ground",
};

/* Dark: the drawing's most used numbers (what a theme based on Dark starts from; Dark itself draws the numbers). */
static const uint32_t DARK[RUBRAVIEW_ROLE_COUNT] = {
    0x1A1A1A, 0x2A2F36, 0x141414, 0x4A525C, 0xF0F0F0, 0x9AA2AC, 0xFFFFFF, 0x3E8BF0, 0x4F9CF7,
    0x5B9BD5, 0xFFFFFF, 0x000000, 0xE81123, 0xE8C46F, 0x4CAF50, 0x303A4A, 0x8A9BB8, 0xF0F0F0, 0x141414,
};

/* Light: dark text on pale grounds, each body pair 4.5:1 or more (T629); what is over the picture stays as Dark's. */
static const uint32_t LIGHT[RUBRAVIEW_ROLE_COUNT] = {
    0xF3F3F3, 0xFFFFFF, 0xE4E6E9, 0xA9B0B9, 0x1A1A1A, 0x545C68, 0xFFFFFF, 0x0A64C8, 0x1E74D6,
    0x9CC3EE, 0x000000, 0x000000, 0xB3261E, 0x8A5A00, 0x1E7B34, 0xDCE3EE, 0x6E7F9C, 0xF0F0F0, 0x141414,
};

const char *rubraview_theme_role_name(rubraview_theme_role_t role) {
    return (unsigned)role < RUBRAVIEW_ROLE_COUNT ? ROLE_NAMES[role] : NULL;
}

void rubraview_theme_builtin(rubraview_theme_t *out, bool light) {
    if (!out) return;
    *out = (rubraview_theme_t){ .light = light, .builtin_dark = !light };
    rubraview_fmt(out->name, sizeof out->name, "{}", PROVEN_ARG(light ? "Light" : "Dark"));
    for (size_t i = 0; i < RUBRAVIEW_ROLE_COUNT; ++i) out->rgb[i] = light ? LIGHT[i] : DARK[i];
}

static int hexval(proven_byte_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool rubraview_theme_parse_rgb(proven_u8str_view_t text, uint32_t *out) {
    size_t at = 0, end = text.size;
    while (at < end && (text.ptr[at] == ' ' || text.ptr[at] == '\t')) at++;
    while (end > at && (text.ptr[end - 1] == ' ' || text.ptr[end - 1] == '\t')) end--;
    if (at < end && text.ptr[at] == '#') at++;
    if (end - at != 6) return false;
    uint32_t v = 0;
    for (size_t i = at; i < end; ++i) {
        int h = hexval(text.ptr[i]);
        if (h < 0) return false;
        v = (v << 4) | (uint32_t)h;
    }
    if (out) *out = v;
    return true;
}

static const char THEME_HEAD[] = "theme", THEME_BASE[] = "base", THEME_NAME[] = "name";

static bool same_key(proven_u8str_view_t a, const char *b) { return proven_u8str_view_eq(a, proven_u8str_view_from_cstr(b)); }

rubraview_theme_result_t rubraview_theme_parse(proven_u8str_view_t text, rubraview_theme_t *out) {
    if (!out) return RUBRAVIEW_THEME_NOT_A_THEME;
    if (text.size > (256u << 10)) return RUBRAVIEW_THEME_TOO_BIG;
    size_t size = text.size * 8 + 65536;
    void *raw = rubraview_alloc(size);
    if (!raw) return RUBRAVIEW_THEME_TOO_BIG;
    proven_arena_t arena = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t *)raw, .size = size });
    rubraview_ini_doc_t doc = rubraview_ini_parse(&arena, text);
    rubraview_theme_result_t r = RUBRAVIEW_THEME_NOT_A_THEME;
    bool has_theme = false;
    for (size_t i = 0; i < doc.count; ++i) if (same_key(doc.entries[i].section, "theme")) { has_theme = true; break; }
    for (size_t i = 0; !has_theme && i + 7 <= text.size; ++i)   /* a [theme] with nothing under it is one too */
        if ((i == 0 || text.ptr[i - 1] == '\n') && proven_sys_mem_cmp(text.ptr + i, "[theme]", 7) == 0) has_theme = true;
    if (has_theme) {
        const proven_u8str_view_t head = proven_u8str_view_from_cstr(THEME_HEAD);   /* a theme file's own section, not a setting */
        const proven_u8str_view_t *base = rubraview_ini_get(&doc, head, proven_u8str_view_from_cstr(THEME_BASE));
        rubraview_theme_t t;
        rubraview_theme_builtin(&t, base && same_key(*base, "light"));
        t.builtin_dark = false;   /* a file is never the built-in one, even when it says Dark's colours */
        const proven_u8str_view_t *name = rubraview_ini_get(&doc, head, proven_u8str_view_from_cstr(THEME_NAME));
        if (name && name->size) {
            size_t n = name->size < sizeof t.name - 1 ? name->size : sizeof t.name - 1;
            while (n > 0 && n < name->size && (name->ptr[n] & 0xC0u) == 0x80u) n--;   /* a whole character */
            proven_sys_mem_copy(t.name, name->ptr, n);
            t.name[n] = '\0';
        }
        r = RUBRAVIEW_THEME_OK;
        for (size_t i = 0; i < doc.count && r == RUBRAVIEW_THEME_OK; ++i) {
            const rubraview_ini_entry_t *e = &doc.entries[i];
            if (same_key(e->section, "colours") || same_key(e->section, "colors")) {
                for (size_t k = 0; k < RUBRAVIEW_ROLE_COUNT; ++k) {
                    if (!same_key(e->key, ROLE_NAMES[k])) continue;
                    if (!rubraview_theme_parse_rgb(e->value, &t.rgb[k])) r = RUBRAVIEW_THEME_BAD_COLOUR;
                    break;
                }
            } else if (same_key(e->section, "fonts") && t.fonts < RUBRAVIEW_THEME_FONTS &&
                       e->key.size > 0 && e->key.size < sizeof t.font_key[0] && e->value.size < sizeof t.font_value[0]) {
                proven_sys_mem_copy(t.font_key[t.fonts], e->key.ptr, e->key.size);
                t.font_key[t.fonts][e->key.size] = '\0';
                if (e->value.size) proven_sys_mem_copy(t.font_value[t.fonts], e->value.ptr, e->value.size);
                t.font_value[t.fonts][e->value.size] = '\0';
                t.fonts++;
            }
        }
        if (r == RUBRAVIEW_THEME_OK) *out = t;
    }
    rubraview_free(raw);
    return r;
}

/* A text written as a quoted INI value: `"` and `\` escaped. */
static size_t put_quoted(char *out, size_t cap, size_t at, const char *s) {
    if (at < cap) out[at++] = '"';
    for (; *s && at + 2 < cap; ++s) {
        if (*s == '"' || *s == '\\') out[at++] = '\\';
        out[at++] = *s;
    }
    if (at < cap) out[at++] = '"';
    return at;
}

size_t rubraview_theme_write(const rubraview_theme_t *t, char *out, size_t cap) {
    if (!t || !out || cap < 64) return 0;
    size_t at = 0;
    int k = rubraview_fmt_cut(out, cap, "[theme]\nname = ");
    if (k <= 0) return 0;
    at = (size_t)k;
    at = put_quoted(out, cap, at, t->name);
    k = rubraview_fmt(out + at, cap - at, "\nbase = {}\nversion = 1\n\n[colours]\n", PROVEN_ARG(t->light ? "light" : "dark"));
    if (k <= 0 || (size_t)k >= cap - at) return 0;
    at += (size_t)k;
    for (size_t i = 0; i < RUBRAVIEW_ROLE_COUNT; ++i) {
        char hex[8];
        static const char digits[] = "0123456789ABCDEF";
        for (int d = 0; d < 6; ++d) hex[d] = digits[(t->rgb[i] >> (20 - 4 * d)) & 0xF];
        hex[6] = '\0';
        k = rubraview_fmt(out + at, cap - at, "{} = \"#{}\"\n", PROVEN_ARG(ROLE_NAMES[i]), PROVEN_ARG(hex));
        if (k <= 0 || (size_t)k >= cap - at) return 0;
        at += (size_t)k;
    }
    if (t->fonts) {
        k = rubraview_fmt(out + at, cap - at, "\n[fonts]\n");
        if (k <= 0 || (size_t)k >= cap - at) return 0;
        at += (size_t)k;
        for (size_t i = 0; i < t->fonts; ++i) {
            k = rubraview_fmt(out + at, cap - at, "{} = ", PROVEN_ARG(t->font_key[i]));
            if (k <= 0 || (size_t)k >= cap - at) return 0;
            at += (size_t)k;
            at = put_quoted(out, cap, at, t->font_value[i]);
            if (at + 1 >= cap) return 0;
            out[at++] = '\n';
        }
    }
    if (at >= cap) return 0;
    out[at] = '\0';
    return at;
}

static double channel(uint32_t v) {
    double c = (double)(v & 0xFF) / 255.0;
    return c <= 0.03928 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

static double luminance(uint32_t rgb) {
    return 0.2126 * channel(rgb >> 16) + 0.7152 * channel(rgb >> 8) + 0.0722 * channel(rgb);
}

double rubraview_theme_contrast(uint32_t a, uint32_t b) {
    double la = luminance(a), lb = luminance(b);
    if (la < lb) { double t = la; la = lb; lb = t; }
    return (la + 0.05) / (lb + 0.05);
}

/* ---- R405.12: a skin's icon pictures ---- */

static bool icon_char(proven_byte_t c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; }
static bool sep(proven_byte_t c) { return c == '/' || c == '\\'; }

bool rubraview_skin_icon_entry(proven_u8str_view_t e, char name[RUBRAVIEW_SKIN_ICON_NAME], int *px) {
    if (e.size < 10 || e.ptr[0] != 'i' || e.ptr[1] != 'c' || e.ptr[2] != 'o' || e.ptr[3] != 'n' || e.ptr[4] != 's' || !sep(e.ptr[5])) return false;
    size_t at = 6, size = 0;
    if (e.size - at > 3 && sep(e.ptr[at + 2]) && e.ptr[at] >= '0' && e.ptr[at] <= '9' && e.ptr[at + 1] >= '0' && e.ptr[at + 1] <= '9') {
        size = (size_t)(e.ptr[at] - '0') * 10 + (size_t)(e.ptr[at + 1] - '0');
        if (size != 32 && size != 48 && size != 64) return false;
        at += 3;
    }
    if (e.size < at + 5) return false;
    size_t end = e.size - 4;
    const proven_byte_t *x = e.ptr + end;
    if (x[0] != '.' || (x[1] | 0x20) != 'p' || (x[2] | 0x20) != 'n' || (x[3] | 0x20) != 'g') return false;
    size_t n = end - at;
    if (n == 0 || n >= RUBRAVIEW_SKIN_ICON_NAME) return false;
    for (size_t i = 0; i < n; ++i) {
        if (!icon_char(e.ptr[at + i])) return false;
        name[i] = (char)e.ptr[at + i];
    }
    name[n] = '\0';
    *px = (int)size;
    return true;
}

int rubraview_skin_icon_pick(const int *px, size_t n, double side) {
    int best = -1, any = -1, biggest = -1;
    for (size_t i = 0; i < n; ++i) {
        if (px[i] == 0) { if (any < 0) any = (int)i; continue; }
        if ((double)px[i] >= side && (best < 0 || px[i] < px[best])) best = (int)i;
        if (biggest < 0 || px[i] > px[biggest]) biggest = (int)i;
    }
    return best >= 0 ? best : any >= 0 ? any : biggest;
}

bool rubraview_skin_icon_is_png(proven_mem_view_t b) {
    static const proven_byte_t SIG[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    if (b.size < 8) return false;
    for (size_t i = 0; i < 8; ++i) if (b.ptr[i] != SIG[i]) return false;
    return true;
}

bool rubraview_skin_icon_named(proven_u8str_view_t name) {
    static const char *const STATEFUL[] = { "media_play_pause", "media_mute", "toggle_layout", "fit_cycle", "toggle_fullscreen", "toggle_slideshow" };
    for (size_t i = 0; i < sizeof STATEFUL / sizeof *STATEFUL; ++i)
        if (proven_u8str_view_eq(name, proven_u8str_view_from_cstr(STATEFUL[i]))) return false;
    return name.size > 0;
}
