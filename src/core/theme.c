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
    int k = rubraview_fmt(out, cap, "[theme]\nname = ");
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
