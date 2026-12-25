#include "rubraview/core.h"
#include "rubraview/keymap.h"
#include "rubraview/ini.h"
#include "rubraview/lang.h"
#include "rubraview/default_keymap.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>


static rubraview_key_combo_t parse_stroke(proven_u8str_view_t token) {
    rubraview_key_combo_t combo = { .modifiers = 0, .key_name = token };

    while (true) {
        size_t plus = (size_t)-1;
        for (size_t i = 0; i < combo.key_name.size; ++i) {
            if (combo.key_name.ptr[i] == '+') { plus = i; break; }
        }
        if (plus == (size_t)-1) break;

        proven_u8str_view_t word = { .ptr = combo.key_name.ptr, .size = plus };
        proven_u8str_view_t rest = { .ptr = combo.key_name.ptr + plus + 1, .size = combo.key_name.size - plus - 1 };

        uint32_t mod = 0;
        if (proven_u8str_view_eq_ascii_ci(word, PROVEN_LIT("shift"))) mod = RUBRAVIEW_MOD_SHIFT;
        else if (proven_u8str_view_eq_ascii_ci(word, PROVEN_LIT("ctrl")) || proven_u8str_view_eq_ascii_ci(word, PROVEN_LIT("control"))) mod = RUBRAVIEW_MOD_CTRL;
        else if (proven_u8str_view_eq_ascii_ci(word, PROVEN_LIT("alt"))) mod = RUBRAVIEW_MOD_ALT;
        else break; /* not a recognized modifier word: stop peeling */

        combo.modifiers |= mod;
        combo.key_name = rest;
    }

    return combo;
}

static bool is_blank(proven_byte_t c) { return c == ' ' || c == '\t'; }

/* R431.1: a key as keymap.ini spells it, its strokes separated by spaces; false for more strokes than a key holds. */
static bool parse_combo(proven_u8str_view_t token, rubraview_key_combo_t *out) {
    rubraview_key_combo_t key = {0};
    size_t n = 0, i = 0;
    while (i < token.size) {
        while (i < token.size && is_blank(token.ptr[i])) i++;
        size_t start = i;
        while (i < token.size && !is_blank(token.ptr[i])) i++;
        if (i == start) break;
        if (n == RUBRAVIEW_KEY_STROKES_MAX) return false;
        rubraview_key_combo_t one = parse_stroke(proven_u8str_view_from_bytes((const char *)token.ptr + start, i - start));
        if (n == 0) { key.modifiers = one.modifiers; key.key_name = one.key_name; }
        else key.rest[n - 1] = (rubraview_key_stroke_t){ .modifiers = one.modifiers, .key_name = one.key_name };
        n++;
    }
    if (n == 0) return false;
    key.more = (uint32_t)(n - 1);
    *out = key;
    return true;
}

size_t rubraview_key_combo_strokes(rubraview_key_combo_t combo) {
    if (combo.key_name.size == 0) return 0;
    return 1 + (combo.more < RUBRAVIEW_KEY_STROKES_MAX ? combo.more : RUBRAVIEW_KEY_STROKES_MAX - 1);
}

rubraview_key_stroke_t rubraview_key_combo_stroke(rubraview_key_combo_t combo, size_t i) {
    if (i >= rubraview_key_combo_strokes(combo)) return (rubraview_key_stroke_t){0};
    if (i == 0) return (rubraview_key_stroke_t){ .modifiers = combo.modifiers, .key_name = combo.key_name };
    return combo.rest[i - 1];
}

rubraview_key_combo_t rubraview_key_combo_append(rubraview_key_combo_t prefix, rubraview_key_stroke_t stroke) {
    size_t n = rubraview_key_combo_strokes(prefix);
    if (n == 0) return (rubraview_key_combo_t){ .modifiers = stroke.modifiers, .key_name = stroke.key_name };
    if (n >= RUBRAVIEW_KEY_STROKES_MAX) return prefix;
    prefix.rest[n - 1] = stroke;
    prefix.more = (uint32_t)n;
    return prefix;
}

static bool stroke_matches(rubraview_key_stroke_t a, rubraview_key_stroke_t b) {
    return a.modifiers == b.modifiers && proven_u8str_view_eq_ascii_ci(a.key_name, b.key_name);
}

bool rubraview_key_combo_starts(rubraview_key_combo_t key, rubraview_key_combo_t prefix) {
    size_t nk = rubraview_key_combo_strokes(key), np = rubraview_key_combo_strokes(prefix);
    if (np == 0 || np >= nk) return false;
    for (size_t i = 0; i < np; ++i)
        if (!stroke_matches(rubraview_key_combo_stroke(key, i), rubraview_key_combo_stroke(prefix, i))) return false;
    return true;
}

static bool one_alnum(proven_u8str_view_t name, bool digits) {
    if (name.size != 1) return false;
    unsigned char c = name.ptr[0];
    return rubraview_ascii_isalpha(c) || (digits && rubraview_ascii_isdigit(c));
}

bool rubraview_key_combo_valid(rubraview_key_combo_t combo) {
    size_t n = rubraview_key_combo_strokes(combo);
    if (n == 0 || combo.more >= RUBRAVIEW_KEY_STROKES_MAX) return false;
    if (n == 1) return true;
    if (combo.modifiers != 0 || !one_alnum(combo.key_name, false)) return false;   /* the root: a plain letter */
    for (size_t i = 1; i < n; ++i) {
        rubraview_key_stroke_t s = rubraview_key_combo_stroke(combo, i);
        bool last = i + 1 == n;
        if (!one_alnum(s.key_name, true)) return false;
        if (proven_u8str_view_eq_ascii_ci(s.key_name, PROVEN_LIT("Q"))) return false;   /* Q cancels (RFC-0013 §4.4) */
        if (last ? (s.modifiers & ~(uint32_t)RUBRAVIEW_MOD_SHIFT) != 0 : s.modifiers != 0) return false;
    }
    return true;
}

typedef struct combo_buf {
    rubraview_key_combo_t *data;
    size_t count;
    size_t capacity;
} combo_buf_t;

static bool combo_buf_push(proven_arena_t *arena, combo_buf_t *b, rubraview_key_combo_t combo) {
    if (b->count >= b->capacity) {
        size_t new_cap = b->capacity == 0 ? 4 : b->capacity * 2;
        proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, new_cap, sizeof(rubraview_key_combo_t));
        if (!proven_is_ok(res.err)) return false;
        rubraview_key_combo_t *new_data = (rubraview_key_combo_t*)(void*)res.value.ptr;
        if (b->data && b->count > 0) proven_sys_mem_copy(new_data, b->data, b->count * sizeof(rubraview_key_combo_t));
        b->data = new_data;
        b->capacity = new_cap;
    }
    b->data[b->count++] = combo;
    return true;
}

static void parse_combo_list(proven_arena_t *arena, proven_u8str_view_t value, rubraview_key_binding_t *binding, size_t *dropped) {
    combo_buf_t buf = {0};
    size_t start = 0, named = 0;
    for (size_t i = 0; i <= value.size; ++i) {
        if (i == value.size || value.ptr[i] == ',') {
            proven_u8str_view_t token = proven_u8str_view_trim(proven_u8str_view_from_bytes((const char *)value.ptr + start, i - start));
            if (token.size > 0) {
                named++;
                rubraview_key_combo_t key;
                /* R431.1: a key that breaks the rules is not read, and counted */
                if (parse_combo(token, &key) && rubraview_key_combo_valid(key)) combo_buf_push(arena, &buf, key);
                else if (dropped) (*dropped)++;
            }
            start = i + 1;
        }
    }
    binding->combos = buf.data;
    binding->combo_count = buf.count;
    binding->lost = named > 0 && buf.count == 0;
}

typedef struct binding_buf {
    rubraview_key_binding_t *data;
    size_t count;
    size_t capacity;
} binding_buf_t;

static bool binding_buf_push(proven_arena_t *arena, binding_buf_t *b, rubraview_key_binding_t binding) {
    if (b->count >= b->capacity) {
        size_t new_cap = b->capacity == 0 ? 8 : b->capacity * 2;
        proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, new_cap, sizeof(rubraview_key_binding_t));
        if (!proven_is_ok(res.err)) return false;
        rubraview_key_binding_t *new_data = (rubraview_key_binding_t*)(void*)res.value.ptr;
        if (b->data && b->count > 0) proven_sys_mem_copy(new_data, b->data, b->count * sizeof(rubraview_key_binding_t));
        b->data = new_data;
        b->capacity = new_cap;
    }
    b->data[b->count++] = binding;
    return true;
}

/* R431.4: a group's path as [groups] / [repeat] spell it, its strokes run together ("GC"); plain letters or digits. */
static bool parse_group_path(proven_u8str_view_t text, rubraview_key_combo_t *out) {
    if (text.size == 0 || text.size >= RUBRAVIEW_KEY_STROKES_MAX) return false;   /* a group has a child after it */
    rubraview_key_combo_t path = {0};
    for (size_t i = 0; i < text.size; ++i) {
        proven_u8str_view_t one = proven_u8str_view_from_bytes((const char *)text.ptr + i, 1);
        if (!one_alnum(one, i > 0) || (i > 0 && proven_u8str_view_eq_ascii_ci(one, PROVEN_LIT("Q")))) return false;
        path = rubraview_key_combo_append(path, (rubraview_key_stroke_t){ .modifiers = 0, .key_name = one });
    }
    *out = path;
    return true;
}

static rubraview_key_group_t *group_at(proven_arena_t *arena, rubraview_keymap_t *keymap, size_t *capacity, rubraview_key_combo_t path) {
    for (size_t g = 0; g < keymap->group_count; ++g)
        if (rubraview_key_combo_equal(keymap->groups[g].path, path)) return &keymap->groups[g];
    if (keymap->group_count >= *capacity) {
        size_t cap = *capacity ? *capacity * 2 : 8;
        proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, cap, sizeof(rubraview_key_group_t));
        if (!proven_is_ok(res.err)) return NULL;
        if (keymap->group_count) proven_sys_mem_copy(res.value.ptr, keymap->groups, keymap->group_count * sizeof(rubraview_key_group_t));
        keymap->groups = (rubraview_key_group_t *)(void *)res.value.ptr;
        *capacity = cap;
    }
    rubraview_key_group_t *g = &keymap->groups[keymap->group_count++];
    *g = (rubraview_key_group_t){ .path = path };
    return g;
}

static bool parse_u32(proven_u8str_view_t v, uint32_t *out) {
    if (v.size == 0 || v.size > 9) return false;
    uint32_t n = 0;
    for (size_t i = 0; i < v.size; ++i) {
        if (!rubraview_ascii_isdigit(v.ptr[i])) return false;
        n = n * 10u + (uint32_t)(v.ptr[i] - '0');
    }
    *out = n;
    return true;
}

/* R431.4: [keymap], [groups] and [repeat]; true when the entry was one of theirs. */
static bool parse_format2_entry(proven_arena_t *arena, rubraview_keymap_t *keymap, size_t *group_cap, size_t *extra_cap,
                                const rubraview_ini_entry_t *e) {
    if (proven_u8str_view_eq(e->section, PROVEN_LIT("keymap"))) {
        uint32_t n;
        if (proven_u8str_view_eq(e->key, PROVEN_LIT("format")) && parse_u32(e->value, &n)) { keymap->format = n; return true; }
        if (proven_u8str_view_eq(e->key, PROVEN_LIT("use"))) {
            keymap->has_use = true;
            keymap->use = !proven_u8str_view_eq_ascii_ci(e->value, PROVEN_LIT("false")) && !proven_u8str_view_eq(e->value, PROVEN_LIT("0"));
            return true;
        }
        if (proven_u8str_view_eq(e->key, PROVEN_LIT("card_delay_ms")) && parse_u32(e->value, &n)) {
            keymap->has_card_delay = true;
            keymap->card_delay_ms = n;
            return true;
        }
        if (keymap->extra_count >= *extra_cap) {   /* a key a later build wrote: kept as it was */
            size_t cap = *extra_cap ? *extra_cap * 2 : 4;
            proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, cap, sizeof(rubraview_keymap_extra_t));
            if (!proven_is_ok(res.err)) return true;
            if (keymap->extra_count) proven_sys_mem_copy(res.value.ptr, keymap->extra, keymap->extra_count * sizeof(rubraview_keymap_extra_t));
            keymap->extra = (rubraview_keymap_extra_t *)(void *)res.value.ptr;
            *extra_cap = cap;
        }
        keymap->extra[keymap->extra_count++] = (rubraview_keymap_extra_t){ .key = e->key, .value = e->value };
        return true;
    }
    bool groups = proven_u8str_view_eq(e->section, PROVEN_LIT("groups"));
    if (!groups && !proven_u8str_view_eq(e->section, PROVEN_LIT("repeat"))) return false;
    rubraview_key_combo_t path;
    if (!parse_group_path(e->key, &path)) { keymap->dropped++; return true; }
    rubraview_key_group_t *g = group_at(arena, keymap, group_cap, path);
    if (!g) return true;
    if (groups) { g->label = e->value; return true; }
    rubraview_key_binding_t leaves = {0};
    size_t bad = 0;
    parse_combo_list(arena, e->value, &leaves, &bad);
    combo_buf_t kept = {0};
    for (size_t i = 0; i < leaves.combo_count; ++i) {
        rubraview_key_combo_t leaf = leaves.combos[i];
        if (rubraview_key_combo_strokes(leaf) == 1 && rubraview_key_combo_valid(rubraview_key_combo_append(path, rubraview_key_combo_stroke(leaf, 0))))
            combo_buf_push(arena, &kept, leaf);
        else bad++;
    }
    keymap->dropped += bad;
    g->repeat = kept.data;
    g->repeat_count = kept.count;
    return true;
}

rubraview_keymap_t rubraview_keymap_parse(proven_arena_t *arena, proven_u8str_view_t ini_text) {
    rubraview_keymap_t keymap = {0};
    if (!arena) return keymap;

    rubraview_ini_doc_t doc = rubraview_ini_parse(arena, ini_text);

    binding_buf_t buf = {0};
    size_t group_cap = 0, extra_cap = 0;
    for (size_t i = 0; i < doc.count; ++i) {
        if (parse_format2_entry(arena, &keymap, &group_cap, &extra_cap, &doc.entries[i])) continue;
        /* D-13: `[ui]` is the context everything falls back to. Before it
           had a name those bindings sat above the first section, and an
           older keymap.ini that still does that reads the same way. */
        proven_u8str_view_t context = doc.entries[i].section;
        /* RV-184: [common] is the name now; [ui] still reads the same */
        if (proven_u8str_view_eq(context, PROVEN_LIT("ui")) || proven_u8str_view_eq(context, PROVEN_LIT("common"))) context = PROVEN_LIT("");
        /* D-16: [animation] became [media], which RV-184 split; what is not placed by its action is playback's. */
        else if (proven_u8str_view_eq(context, PROVEN_LIT("animation")) || proven_u8str_view_eq(context, PROVEN_LIT("media"))) context = PROVEN_LIT("playback");
        else if (proven_u8str_view_eq(context, PROVEN_LIT("view"))) context = PROVEN_LIT("image");
        else if (proven_u8str_view_eq(context, PROVEN_LIT("subpage"))) context = PROVEN_LIT("multipage");
        rubraview_key_binding_t binding = {
            .context = context,
            .action = doc.entries[i].key,
            .combos = NULL,
            .combo_count = 0,
        };
        parse_combo_list(arena, doc.entries[i].value, &binding, &keymap.dropped);
        binding_buf_push(arena, &buf, binding);
    }

    keymap.bindings = buf.data;
    keymap.count = buf.count;
    return keymap;
}

static bool combo_matches(rubraview_key_combo_t a, rubraview_key_combo_t b) {
    if (a.modifiers != b.modifiers) return false;
    if (!proven_u8str_view_eq_ascii_ci(a.key_name, b.key_name)) return false;
    /* R431.2: a key press (one stroke) never matches a key of several */
    size_t n = rubraview_key_combo_strokes(a);
    if (n != rubraview_key_combo_strokes(b)) return false;
    for (size_t i = 1; i < n; ++i) if (!stroke_matches(a.rest[i - 1], b.rest[i - 1])) return false;
    return true;
}

static proven_u8str_view_t find_action_in_context(const rubraview_keymap_t *keymap, proven_u8str_view_t context, rubraview_key_combo_t combo) {
    for (size_t i = 0; i < keymap->count; ++i) {
        const rubraview_key_binding_t *b = &keymap->bindings[i];
        if (!proven_u8str_view_eq(b->context, context)) continue;
        for (size_t c = 0; c < b->combo_count; ++c) {
            if (combo_matches(b->combos[c], combo)) return b->action;
        }
    }
    return PROVEN_LIT("");
}

proven_u8str_view_t rubraview_keymap_find_action(const rubraview_keymap_t *keymap, proven_u8str_view_t context, rubraview_key_combo_t combo) {
    if (!keymap || !keymap->bindings) return PROVEN_LIT("");

    proven_u8str_view_t found = find_action_in_context(keymap, context, combo);
    if (found.size > 0) return found;

    if (context.size > 0) {
        return find_action_in_context(keymap, PROVEN_LIT(""), combo);
    }
    return found;
}

const rubraview_key_binding_t *rubraview_keymap_find_binding(const rubraview_keymap_t *keymap, proven_u8str_view_t context, proven_u8str_view_t action) {
    if (!keymap || !keymap->bindings) return NULL;
    for (size_t i = 0; i < keymap->count; ++i) {
        if (proven_u8str_view_eq(keymap->bindings[i].context, context) && proven_u8str_view_eq(keymap->bindings[i].action, action)) {
            return &keymap->bindings[i];
        }
    }
    return NULL;
}

/* ---- §3.22.2 tab 8: changing bindings in place (D-14) ---- */

proven_u8str_view_t rubraview_key_combo_format(char *buffer, size_t capacity, rubraview_key_combo_t combo) {
    if (!buffer || capacity == 0) return PROVEN_LIT("");
    size_t used = 0, strokes = rubraview_key_combo_strokes(combo);
    if (strokes == 0) strokes = 1;   /* an empty key writes as it always did: nothing */
    for (size_t i = 0; i < strokes && used + 1 < capacity; ++i) {
        rubraview_key_stroke_t s = rubraview_key_combo_stroke(combo, i);
        if (i == 0) s = (rubraview_key_stroke_t){ .modifiers = combo.modifiers, .key_name = combo.key_name };
        int n = rubraview_fmt(buffer + used, capacity - used, "{}{}{}{}{}",
                         PROVEN_ARG(i > 0 ? " " : ""),   /* R431.1: strokes separated by a space */
                         PROVEN_ARG((s.modifiers & RUBRAVIEW_MOD_CTRL) ? "Ctrl+" : ""),
                         PROVEN_ARG((s.modifiers & RUBRAVIEW_MOD_SHIFT) ? "Shift+" : ""),
                         PROVEN_ARG((s.modifiers & RUBRAVIEW_MOD_ALT) ? "Alt+" : ""),
                         PROVEN_ARG(rubraview_bytes_view(s.key_name.ptr, (int)s.key_name.size)));
        if (n <= 0) break;
        used += (size_t)n < capacity - used ? (size_t)n : capacity - used - 1;
    }
    buffer[used < capacity ? used : capacity - 1] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = used < capacity ? used : capacity - 1 };
}

bool rubraview_key_combo_equal(rubraview_key_combo_t a, rubraview_key_combo_t b) {
    return combo_matches(a, b);
}

/* RV-193: the keys as they lie on a keyboard, row by row, left to right; then the editing and arrow keys
   and the number pad. Letters, digits and F-keys are worked out, not listed. */
static const char *const KEYBOARD_REST[] = {
    "Backquote", "Minus", "Plus", "Backspace", "Tab", "BracketLeft", "BracketRight", "Backslash",
    "Semicolon", "Quote", "Enter", "Comma", "Period", "Slash", "Space",
    "Insert", "Home", "PageUp", "Delete", "End", "PageDown", "Up", "Left", "Down", "Right",
};
static const char QWERTY[] = "QWERTYUIOPASDFGHJKLZXCVBNM";

/* A key's place: smaller first; 10000 and up for a name not known (then by name). */
static int key_rank(proven_u8str_view_t name, rubraview_key_order_t order) {
    const char *s = (const char *)name.ptr;
    size_t n = name.size;
    bool alpha = order == RUBRAVIEW_KEY_ORDER_ALPHABET;
    if (n == 1 && rubraview_ascii_isalpha((unsigned char)s[0])) {
        int up = rubraview_ascii_toupper((unsigned char)s[0]);
        int at = (int)(rubraview_cstr_chr(QWERTY, up) - QWERTY);   /* rows of 10, 9 and 7: Q-P 400, A-L 420, Z-M 440 */
        return alpha ? 100 + (up - 'A') : at < 10 ? 400 + at : at < 19 ? 420 + (at - 10) : 440 + (at - 19);
    }
    if (n == 1 && rubraview_ascii_isdigit((unsigned char)s[0])) {
        int d = s[0] - '0';
        return alpha ? 200 + d : 300 + (d == 0 ? 10 : d);   /* the number row runs 1 ... 9, 0 */
    }
    if (n >= 2 && n <= 3 && (s[0] == 'F' || s[0] == 'f') && rubraview_ascii_isdigit((unsigned char)s[1]) && (n == 2 || rubraview_ascii_isdigit((unsigned char)s[2]))) {
        int f = (int)rubraview_parse_long(s + 1, NULL, 10);
        if (f >= 1 && f <= 24) return (alpha ? 250 : 10) + f;
    }
    if (proven_u8str_view_eq_ascii_ci(name, PROVEN_LIT("Escape"))) return alpha ? 500 : 0;
    if (n == 7 && rubraview_cstr_cmp_n(s, rubraview_bytes_view("Numpad", 6)) == 0 && rubraview_ascii_isdigit((unsigned char)s[6])) return 700 + (s[6] - '0');
    for (size_t i = 0; i < sizeof(KEYBOARD_REST) / sizeof(KEYBOARD_REST[0]); ++i) {
        if (proven_u8str_view_eq_ascii_ci(name, proven_u8str_view_from_cstr(KEYBOARD_REST[i]))) {
            /* the keyboard's own place: the number row's two after 0, Tab's row's after P, and so on */
            static const int AT[] = { 299, 311, 312, 313, 399, 410, 411, 412, 429, 430, 431, 447, 448, 449, 450,
                                      600, 601, 602, 603, 604, 605, 606, 607, 608, 609 };
            return alpha ? 510 + (int)i : AT[i];
        }
    }
    return 10000;
}

int rubraview_key_combo_order(rubraview_key_combo_t a, rubraview_key_combo_t b, rubraview_key_order_t order) {
    int ra = key_rank(a.key_name, order), rb = key_rank(b.key_name, order);
    if (ra != rb) return ra < rb ? -1 : 1;
    if (ra == 10000) {   /* two names not known: by name, without case */
        size_t n = a.key_name.size < b.key_name.size ? a.key_name.size : b.key_name.size;
        for (size_t i = 0; i < n; ++i) {
            int ca = rubraview_ascii_tolower(a.key_name.ptr[i]), cb = rubraview_ascii_tolower(b.key_name.ptr[i]);
            if (ca != cb) return ca < cb ? -1 : 1;
        }
        if (a.key_name.size != b.key_name.size) return a.key_name.size < b.key_name.size ? -1 : 1;
    }
    /* Shift 1, Ctrl 2, Alt 4: the mask is the order the modifiers are wanted in */
    uint32_t ma = a.modifiers & 7u, mb = b.modifiers & 7u;
    if (ma != mb) return ma < mb ? -1 : 1;
    /* R431: a key of fewer strokes first; then stroke by stroke */
    size_t na = rubraview_key_combo_strokes(a), nb = rubraview_key_combo_strokes(b);
    if (na != nb) return na < nb ? -1 : 1;
    for (size_t i = 1; i < na; ++i) {
        rubraview_key_stroke_t sa = rubraview_key_combo_stroke(a, i), sb = rubraview_key_combo_stroke(b, i);
        int o = rubraview_key_combo_order((rubraview_key_combo_t){ .modifiers = sa.modifiers, .key_name = sa.key_name },
                                          (rubraview_key_combo_t){ .modifiers = sb.modifiers, .key_name = sb.key_name }, order);
        if (o != 0) return o;
    }
    return 0;
}

const rubraview_key_group_t *rubraview_keymap_group(const rubraview_keymap_t *keymap, rubraview_key_combo_t path) {
    if (!keymap) return NULL;
    for (size_t g = 0; g < keymap->group_count; ++g)
        if (combo_matches(keymap->groups[g].path, path)) return &keymap->groups[g];
    return NULL;
}

bool rubraview_keymap_is_repeat(const rubraview_keymap_t *keymap, rubraview_key_combo_t path, rubraview_key_combo_t leaf) {
    const rubraview_key_group_t *g = rubraview_keymap_group(keymap, path);
    if (!g) return false;
    for (size_t i = 0; i < g->repeat_count; ++i) if (combo_matches(g->repeat[i], leaf)) return true;
    return false;
}

/* RV-184 (D-219): the contexts, in the order they are shown. */
static const rubraview_key_context_info_t CONTEXTS[] = {
    { "",           N_("Everywhere"),                N_("always") },
    { "file",       N_("Files"),                     N_("always") },
    { "navigation", N_("Moving about"),              N_("always") },
    { "image",      N_("Pictures"),                  N_("a picture, a comic's page, an animation, a film") },
    { "multipage",  N_("Pages inside one file"),     N_("a TIFF or an ICO of several pages") },
    { "slideshow",  N_("Slide show"),                N_("while a slide show runs; U starts one") },
    { "playback",   N_("Playing"),                   N_("a film, music, an animation") },
    { "video",      N_("Films"),                     N_("a film, and a song after its own") },
    { "audio",      N_("Music"),                     N_("music") },
    { "text",       N_("Text"),                      N_("a text page") },
    { "browser",    N_("The open-file screen"),      N_("the open-file screen, before common and its ways to open") },
};
#define CONTEXT_COUNT (sizeof(CONTEXTS) / sizeof(CONTEXTS[0]))

const rubraview_key_context_info_t *rubraview_keymap_contexts(size_t *count) {
    if (count) *count = CONTEXT_COUNT;
    return CONTEXTS;
}

const rubraview_key_context_info_t *rubraview_keymap_context_info(proven_u8str_view_t context) {
    for (size_t i = 0; i < CONTEXT_COUNT; ++i) {
        if (proven_u8str_view_eq(context, proven_u8str_view_from_cstr(CONTEXTS[i].name))) return &CONTEXTS[i];
    }
    return NULL;
}

/* Each mode's own contexts, first to last; navigation, file and common follow every one. */
static const char *const MODE_OWN[RUBRAVIEW_KEY_MODE_COUNT][3] = {
    [RUBRAVIEW_KEY_MODE_PICTURE]   = { "image", NULL, NULL },
    [RUBRAVIEW_KEY_MODE_MULTIPAGE] = { "multipage", "image", NULL },
    [RUBRAVIEW_KEY_MODE_ANIMATION] = { "playback", "image", NULL },
    [RUBRAVIEW_KEY_MODE_FILM]      = { "video", "playback", "image" },   /* a film is fitted, zoomed and turned too */
    [RUBRAVIEW_KEY_MODE_MUSIC]     = { "audio", "playback", "video" },   /* RV-406 (R455.1): a song's subtitle files are its words, on a film's keys */
    [RUBRAVIEW_KEY_MODE_TEXT]      = { "text", NULL, NULL },
};

size_t rubraview_keymap_mode_chain(rubraview_key_mode_t mode, bool slideshow_running, proven_u8str_view_t *out, size_t cap) {
    size_t n = 0;
    if (!out || (unsigned)mode >= RUBRAVIEW_KEY_MODE_COUNT) return 0;
#define CHAIN_PUSH(text) do { if (n < cap) out[n++] = proven_u8str_view_from_cstr(text); } while (0)
    if (slideshow_running) CHAIN_PUSH("slideshow");
    for (size_t i = 0; i < 3 && MODE_OWN[mode][i]; ++i) CHAIN_PUSH(MODE_OWN[mode][i]);
    CHAIN_PUSH("navigation");
    CHAIN_PUSH("file");
    CHAIN_PUSH("");
    if (!slideshow_running) CHAIN_PUSH("slideshow");
#undef CHAIN_PUSH
    return n;
}

size_t rubraview_keymap_picker_chain(proven_u8str_view_t *out, size_t cap) {
    static const char *const CHAIN[] = { "browser", "", "file" };
    size_t n = 0;
    for (size_t i = 0; out && i < sizeof CHAIN / sizeof CHAIN[0] && n < cap; ++i) out[n++] = proven_u8str_view_from_cstr(CHAIN[i]);
    return n;
}

bool rubraview_keymap_picker_allows(proven_u8str_view_t context, proven_u8str_view_t action, void *user) {
    (void)user;
    if (!proven_u8str_view_eq(context, PROVEN_LIT("file"))) return true;
    static const char *const FILE_KEYS[] = { "open_picker", "open_folder", "open_recent_list",
                                             /* RV-263: the file keys, for the open-file screen's own picks (the caller acts on them there) */
                                             "delete_file", "rename_file", "copy_to_folder", "move_to_folder" };
    for (size_t i = 0; i < sizeof FILE_KEYS / sizeof FILE_KEYS[0]; ++i)
        if (proven_u8str_view_eq(action, proven_u8str_view_from_cstr(FILE_KEYS[i]))) return true;
    return false;
}

proven_u8str_view_t rubraview_keymap_resolve_picker(const rubraview_keymap_t *keymap, rubraview_key_combo_t combo) {
    if (!keymap || !keymap->bindings) return PROVEN_LIT("");
    proven_u8str_view_t chain[3];
    size_t n = rubraview_keymap_picker_chain(chain, 3);
    for (size_t i = 0; i < n; ++i) {
        proven_u8str_view_t found = find_action_in_context(keymap, chain[i], combo);
        if (found.size == 0) continue;
        return rubraview_keymap_picker_allows(chain[i], found, NULL) ? found : PROVEN_LIT("");
    }
    return PROVEN_LIT("");
}

proven_u8str_view_t rubraview_keymap_resolve(const rubraview_keymap_t *keymap, rubraview_key_mode_t mode, bool slideshow_running,
                                             rubraview_key_combo_t combo) {
    proven_u8str_view_t chain[8];
    size_t n = rubraview_keymap_mode_chain(mode, slideshow_running, chain, 8);
    if (!keymap || !keymap->bindings) return PROVEN_LIT("");
    for (size_t i = 0; i < n; ++i) {
        proven_u8str_view_t found = find_action_in_context(keymap, chain[i], combo);
        if (found.size > 0) return found;
    }
    return PROVEN_LIT("");
}

void rubraview_keymap_place_by_action(rubraview_keymap_t *keymap, const rubraview_keymap_t *defaults) {
    if (!keymap || !defaults) return;
    for (size_t i = 0; i < keymap->count; ++i) {
        for (size_t d = 0; d < defaults->count; ++d) {
            if (!proven_u8str_view_eq(keymap->bindings[i].action, defaults->bindings[d].action)) continue;
            keymap->bindings[i].context = defaults->bindings[d].context;
            break;
        }
    }
}

static bool same_keys(const rubraview_key_binding_t *a, const rubraview_key_binding_t *b) {
    if (a->combo_count != b->combo_count) return false;
    for (size_t i = 0; i < a->combo_count; ++i) {
        bool found = false;
        for (size_t j = 0; j < b->combo_count && !found; ++j) found = rubraview_key_combo_equal(a->combos[i], b->combos[j]);
        if (!found) return false;
    }
    return true;
}

/* The layer under the kinds of file (D-219): common, file and navigation, asked in every mode, and image, asked
   with them wherever a picture is shown. A key in two of these reaches only one of them; the slide show's,
   a multi-page file's, playing's, a film's, music's and a text's own keys are asked first on purpose. */
static bool in_base_layer(proven_u8str_view_t context) {
    return context.size == 0 ||
           (proven_u8str_view_eq(context, PROVEN_LIT("navigation"))) ||
           (proven_u8str_view_eq(context, PROVEN_LIT("file"))) ||
           (proven_u8str_view_eq(context, PROVEN_LIT("image")));
}

bool rubraview_keymap_contexts_meet(proven_u8str_view_t a, proven_u8str_view_t b) {
    if (proven_u8str_view_eq(a, b)) return true;
    return in_base_layer(a) && in_base_layer(b);
}

/* R431.3 (RFC-0013 §4.4): common, file and navigation, asked in every mode: a group there is kept from a leaf anywhere. */
static bool in_shared_layer(proven_u8str_view_t context) {
    return context.size == 0 || proven_u8str_view_eq(context, PROVEN_LIT("navigation")) ||
           proven_u8str_view_eq(context, PROVEN_LIT("file"));
}

/* R431.3: whether key `a` in `ca` and key `b` in `cb` cannot both be held: the same key where the two meet
   (D-14), or one the start of the other where they meet or where the longer one's group is in the shared layer. */
static rubraview_bind_result_t keys_clash(proven_u8str_view_t ca, rubraview_key_combo_t a, proven_u8str_view_t cb, rubraview_key_combo_t b) {
    if (combo_matches(a, b)) return rubraview_keymap_contexts_meet(ca, cb) ? RUBRAVIEW_BIND_TAKEN : RUBRAVIEW_BIND_ADDED;
    if (rubraview_key_combo_starts(b, a))
        return rubraview_keymap_contexts_meet(ca, cb) || in_shared_layer(cb) ? RUBRAVIEW_BIND_PREFIX_CLASH : RUBRAVIEW_BIND_ADDED;
    if (rubraview_key_combo_starts(a, b))
        return rubraview_keymap_contexts_meet(ca, cb) || in_shared_layer(ca) ? RUBRAVIEW_BIND_PREFIX_CLASH : RUBRAVIEW_BIND_ADDED;
    return RUBRAVIEW_BIND_ADDED;
}

bool rubraview_keymap_keys_clash(proven_u8str_view_t ca, rubraview_key_combo_t a, proven_u8str_view_t cb, rubraview_key_combo_t b) {
    return keys_clash(ca, a, cb, b) != RUBRAVIEW_BIND_ADDED;
}

/* A key of our own: its names copied into `arena` (a key press's name points at a PAL literal). */
static bool own_key(proven_arena_t *arena, rubraview_key_combo_t *key) {
    size_t n = rubraview_key_combo_strokes(*key);
    for (size_t i = 0; i < n; ++i) {
        proven_u8str_view_t *name = i == 0 ? &key->key_name : &key->rest[i - 1].key_name;
        proven_result_mem_mut_t res = proven_arena_alloc(arena, name->size + 1);
        if (!proven_is_ok(res.err)) return false;
        proven_sys_mem_copy(res.value.ptr, name->ptr, name->size);
        res.value.ptr[name->size] = '\0';
        *name = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char *)res.value.ptr, .size = name->size };
    }
    return true;
}

/* R463.4: whether some screen asks both contexts. */
static bool share_screen(proven_u8str_view_t a, proven_u8str_view_t b) {
    for (int m = 0; m < RUBRAVIEW_KEY_MODE_COUNT; ++m) {
        proven_u8str_view_t chain[8];
        size_t n = rubraview_keymap_mode_chain((rubraview_key_mode_t)m, false, chain, 8);
        bool has_a = false, has_b = false;
        for (size_t i = 0; i < n; ++i) {
            has_a = has_a || proven_u8str_view_eq(chain[i], a);
            has_b = has_b || proven_u8str_view_eq(chain[i], b);
        }
        if (has_a && has_b) return true;
    }
    return false;
}

/* R463.4: whether a built-in key `key`, about to be given to a row in `context`, would clash with `held`; unlike a
   key typed by hand, also when its group would close over a held key on one screen only (S for a film's subtitles
   over a reader's own S). */
static bool gift_clashes(const rubraview_key_binding_t *held, proven_u8str_view_t context, rubraview_key_combo_t key) {
    for (size_t h = 0; h < held->combo_count; ++h) {
        rubraview_key_combo_t k = held->combos[h];
        if (keys_clash(held->context, k, context, key) != RUBRAVIEW_BIND_ADDED) return true;
        if (!combo_matches(k, key) && (rubraview_key_combo_starts(k, key) || rubraview_key_combo_starts(key, k)) && share_screen(held->context, context)) return true;
    }
    return false;
}

size_t rubraview_keymap_retire(proven_arena_t *arena, rubraview_keymap_t *keymap, const rubraview_keymap_t *retired, const rubraview_keymap_t *defaults) {
    if (!arena || !keymap || !retired || !defaults || keymap->count == 0) return 0;
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, keymap->count, sizeof(const rubraview_key_binding_t *));
    if (!proven_is_ok(res.err)) return 0;
    const rubraview_key_binding_t **give = (const rubraview_key_binding_t **)(void *)res.value.ptr;   /* a row's new keys; NULL: the reader's */
    for (size_t i = 0; i < keymap->count; ++i) {
        const rubraview_key_binding_t *b = &keymap->bindings[i];
        give[i] = NULL;
        bool old = false;
        for (size_t r = 0; r < retired->count && !old; ++r) old = proven_u8str_view_eq(b->action, retired->bindings[r].action) && same_keys(b, &retired->bindings[r]);
        for (size_t d = 0; old && d < defaults->count && !give[i]; ++d)
            if (proven_u8str_view_eq(b->action, defaults->bindings[d].action)) give[i] = &defaults->bindings[d];
    }
    size_t changed = 0;
    for (size_t i = 0; i < keymap->count; ++i) {
        if (!give[i]) continue;
        rubraview_key_binding_t *b = &keymap->bindings[i];
        changed++;
        proven_result_mem_mut_t c = rubraview_arena_alloc_array(arena, give[i]->combo_count + 1, sizeof(rubraview_key_combo_t));
        if (!proven_is_ok(c.err)) { b->combos = give[i]->combos; b->combo_count = give[i]->combo_count; continue; }
        rubraview_key_combo_t *keys = (rubraview_key_combo_t *)(void *)c.value.ptr;
        size_t n = 0;
        for (size_t k = 0; k < give[i]->combo_count; ++k) {
            bool taken = false;   /* by a row that stays the reader's */
            for (size_t j = 0; j < keymap->count && !taken; ++j) taken = !give[j] && gift_clashes(&keymap->bindings[j], b->context, give[i]->combos[k]);
            if (!taken) keys[n++] = give[i]->combos[k];
        }
        b->combos = keys;
        b->combo_count = n;
    }
    return changed;
}

size_t rubraview_keymap_add_missing(proven_arena_t *arena, rubraview_keymap_t *keymap, const rubraview_keymap_t *defaults) {
    if (!arena || !keymap || !defaults || defaults->count == 0) return 0;
    /* R431.1: a line whose every key was refused at read is the reader's no longer: its default keys, where free */
    size_t restored = 0;
    for (size_t i = 0; i < keymap->count; ++i) {
        rubraview_key_binding_t *b = &keymap->bindings[i];
        if (!b->lost) continue;
        b->lost = false;
        for (size_t d = 0; d < defaults->count; ++d) {
            const rubraview_key_binding_t *want = &defaults->bindings[d];
            if (!proven_u8str_view_eq(want->action, b->action) || want->combo_count == 0) continue;
            proven_result_mem_mut_t c = rubraview_arena_alloc_array(arena, want->combo_count, sizeof(rubraview_key_combo_t));
            if (!proven_is_ok(c.err)) break;
            rubraview_key_combo_t *keys = (rubraview_key_combo_t *)(void *)c.value.ptr;
            size_t n = 0;
            for (size_t k = 0; k < want->combo_count; ++k) {
                bool taken = false;
                for (size_t j = 0; j < keymap->count && !taken; ++j) {
                    if (j == i) continue;
                    taken = gift_clashes(&keymap->bindings[j], b->context, want->combos[k]);
                }
                if (!taken) keys[n++] = want->combos[k];
            }
            b->combos = keys;
            b->combo_count = n;
            restored++;
            break;
        }
    }
    /* R432: a group the file does not name yet takes the built-in name and repeat leaves (a format-1 file has none) */
    for (size_t g = 0; g < defaults->group_count; ++g) {
        if (rubraview_keymap_group(keymap, defaults->groups[g].path)) continue;
        proven_result_mem_mut_t more = rubraview_arena_alloc_array(arena, keymap->group_count + 1, sizeof(rubraview_key_group_t));
        if (!proven_is_ok(more.err)) break;
        rubraview_key_group_t *groups = (rubraview_key_group_t *)(void *)more.value.ptr;
        if (keymap->group_count > 0) proven_sys_mem_copy(groups, keymap->groups, keymap->group_count * sizeof(rubraview_key_group_t));
        groups[keymap->group_count] = defaults->groups[g];
        keymap->groups = groups;
        keymap->group_count++;   /* not counted: what is returned is bindings */
    }
    size_t missing = 0;
    for (size_t d = 0; d < defaults->count; ++d) {
        bool have = false;
        for (size_t i = 0; i < keymap->count && !have; ++i) have = proven_u8str_view_eq(keymap->bindings[i].action, defaults->bindings[d].action);
        if (!have) missing++;
    }
    if (missing == 0) return restored;
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, keymap->count + missing, sizeof(rubraview_key_binding_t));
    if (!proven_is_ok(res.err)) return 0;
    rubraview_key_binding_t *all = (rubraview_key_binding_t*)(void*)res.value.ptr;
    if (keymap->count > 0) proven_sys_mem_copy(all, keymap->bindings, keymap->count * sizeof(rubraview_key_binding_t));
    size_t count = keymap->count, added = 0;
    for (size_t d = 0; d < defaults->count; ++d) {
        const rubraview_key_binding_t *want = &defaults->bindings[d];
        bool have = false;
        for (size_t i = 0; i < keymap->count && !have; ++i) have = proven_u8str_view_eq(keymap->bindings[i].action, want->action);
        if (have) continue;
        rubraview_key_binding_t b = { .context = want->context, .action = want->action, .combos = NULL, .combo_count = 0 };
        if (want->combo_count > 0) {
            proven_result_mem_mut_t c = rubraview_arena_alloc_array(arena, want->combo_count, sizeof(rubraview_key_combo_t));
            if (!proven_is_ok(c.err)) break;
            b.combos = (rubraview_key_combo_t*)(void*)c.value.ptr;
            for (size_t k = 0; k < want->combo_count; ++k) {
                bool taken = false;   /* the user's own key stays theirs */
                for (size_t i = 0; i < count && !taken; ++i) taken = gift_clashes(&all[i], want->context, want->combos[k]);
                if (!taken) b.combos[b.combo_count++] = want->combos[k];
            }
        }
        all[count++] = b;
        added++;
    }
    keymap->bindings = all;
    keymap->count = count;
    return added + restored;
}

static bool copy_format2(proven_arena_t *arena, rubraview_keymap_t *copy, const rubraview_keymap_t *source) {
    copy->format = source->format;
    copy->has_use = source->has_use; copy->use = source->use;
    copy->has_card_delay = source->has_card_delay; copy->card_delay_ms = source->card_delay_ms;
    copy->dropped = source->dropped;
    copy->groups = NULL; copy->group_count = 0; copy->extra = NULL; copy->extra_count = 0;
    if (source->group_count > 0) {
        proven_result_mem_mut_t g = rubraview_arena_alloc_array(arena, source->group_count, sizeof(rubraview_key_group_t));
        if (!proven_is_ok(g.err)) return false;
        copy->groups = (rubraview_key_group_t *)(void *)g.value.ptr;
        for (size_t i = 0; i < source->group_count; ++i) {
            copy->groups[i] = source->groups[i];
            if (source->groups[i].repeat_count > 0) {
                proven_result_mem_mut_t r = rubraview_arena_alloc_array(arena, source->groups[i].repeat_count, sizeof(rubraview_key_combo_t));
                if (!proven_is_ok(r.err)) return false;
                proven_sys_mem_copy(r.value.ptr, source->groups[i].repeat, source->groups[i].repeat_count * sizeof(rubraview_key_combo_t));
                copy->groups[i].repeat = (rubraview_key_combo_t *)(void *)r.value.ptr;
            }
        }
        copy->group_count = source->group_count;
    }
    if (source->extra_count > 0) {
        proven_result_mem_mut_t x = rubraview_arena_alloc_array(arena, source->extra_count, sizeof(rubraview_keymap_extra_t));
        if (!proven_is_ok(x.err)) return false;
        proven_sys_mem_copy(x.value.ptr, source->extra, source->extra_count * sizeof(rubraview_keymap_extra_t));
        copy->extra = (rubraview_keymap_extra_t *)(void *)x.value.ptr;
        copy->extra_count = source->extra_count;
    }
    return true;
}

rubraview_keymap_t rubraview_keymap_copy(proven_arena_t *arena, const rubraview_keymap_t *source) {
    rubraview_keymap_t copy = {0};
    if (!arena || !source) return copy;
    if (!copy_format2(arena, &copy, source)) return (rubraview_keymap_t){0};
    if (source->count == 0) return copy;
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, source->count, sizeof(rubraview_key_binding_t));
    if (!proven_is_ok(res.err)) return copy;
    copy.bindings = (rubraview_key_binding_t*)(void*)res.value.ptr;
    for (size_t i = 0; i < source->count; ++i) {
        rubraview_key_binding_t b = source->bindings[i];
        if (b.combo_count > 0) {
            proven_result_mem_mut_t c = rubraview_arena_alloc_array(arena, b.combo_count, sizeof(rubraview_key_combo_t));
            if (!proven_is_ok(c.err)) return (rubraview_keymap_t){0};
            proven_sys_mem_copy(c.value.ptr, b.combos, b.combo_count * sizeof(rubraview_key_combo_t));
            b.combos = (rubraview_key_combo_t*)(void*)c.value.ptr;
        } else {
            b.combos = NULL;
        }
        copy.bindings[i] = b;
    }
    copy.count = source->count;
    return copy;
}

bool rubraview_keymap_equal(const rubraview_keymap_t *a, const rubraview_keymap_t *b) {
    if (!a || !b || a->count != b->count) return false;
    /* R431.4: the header, the groups' names and their repeat leaves are part of the keys */
    if (a->has_use != b->has_use || (a->has_use && a->use != b->use)) return false;
    if (a->has_card_delay != b->has_card_delay || (a->has_card_delay && a->card_delay_ms != b->card_delay_ms)) return false;
    if (a->group_count != b->group_count || a->extra_count != b->extra_count) return false;
    for (size_t g = 0; g < a->group_count; ++g) {
        const rubraview_key_group_t *x = &a->groups[g], *y = &b->groups[g];
        if (!combo_matches(x->path, y->path) || !proven_u8str_view_eq(x->label, y->label) || x->repeat_count != y->repeat_count) return false;
        for (size_t r = 0; r < x->repeat_count; ++r) if (!combo_matches(x->repeat[r], y->repeat[r])) return false;
    }
    for (size_t e = 0; e < a->extra_count; ++e)
        if (!proven_u8str_view_eq(a->extra[e].key, b->extra[e].key) || !proven_u8str_view_eq(a->extra[e].value, b->extra[e].value)) return false;
    for (size_t i = 0; i < a->count; ++i) {
        const rubraview_key_binding_t *x = &a->bindings[i], *y = &b->bindings[i];
        if (!proven_u8str_view_eq(x->context, y->context) || !proven_u8str_view_eq(x->action, y->action) ||
            x->combo_count != y->combo_count) return false;
        for (size_t c = 0; c < x->combo_count; ++c) {
            if (!combo_matches(x->combos[c], y->combos[c])) return false;
        }
    }
    return true;
}

rubraview_bind_result_t rubraview_keymap_bind(proven_arena_t *arena, rubraview_keymap_t *keymap, size_t index,
                                              rubraview_key_combo_t combo,
                                              const rubraview_key_binding_t **out_holder) {
    if (out_holder) *out_holder = NULL;
    if (!arena || !keymap || index >= keymap->count || combo.key_name.size == 0) return RUBRAVIEW_BIND_FAILED;
    if (!rubraview_key_combo_valid(combo)) return RUBRAVIEW_BIND_INVALID;   /* R431.1 */
    rubraview_key_binding_t *target = &keymap->bindings[index];
    for (size_t c = 0; c < target->combo_count; ++c) {
        if (combo_matches(target->combos[c], combo)) return RUBRAVIEW_BIND_ALREADY;
    }
    for (size_t i = 0; i < keymap->count; ++i) {
        const rubraview_key_binding_t *other = &keymap->bindings[i];
        for (size_t c = 0; c < other->combo_count; ++c) {
            /* D-14: the same key where the two meet; R431.3: one the start of the other where one would hide it.
               The action's own keys count too: "G" and "G C" on one action would still hide one of them. */
            if (i == index && combo_matches(other->combos[c], combo)) continue;
            rubraview_bind_result_t why = keys_clash(other->context, other->combos[c], target->context, combo);
            if (why == RUBRAVIEW_BIND_ADDED || (i == index && why == RUBRAVIEW_BIND_TAKEN)) continue;
            if (out_holder) *out_holder = other;
            return why;
        }
    }
    /* A new array each time: the old one may be shared with a copy (Revert). */
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, (target->combo_count + 1), sizeof(rubraview_key_combo_t));
    if (!proven_is_ok(res.err)) return RUBRAVIEW_BIND_FAILED;
    rubraview_key_combo_t *combos = (rubraview_key_combo_t*)(void*)res.value.ptr;
    if (target->combo_count > 0) proven_sys_mem_copy(combos, target->combos, target->combo_count * sizeof(rubraview_key_combo_t));
    /* The event's key name points at a PAL literal; keep a copy of our own (every stroke's, R431). */
    if (!own_key(arena, &combo)) return RUBRAVIEW_BIND_FAILED;
    combos[target->combo_count] = combo;
    target->combos = combos;
    target->combo_count++;
    return RUBRAVIEW_BIND_ADDED;
}

bool rubraview_keymap_unbind_last(rubraview_keymap_t *keymap, size_t index) {
    if (!keymap || index >= keymap->count || keymap->bindings[index].combo_count == 0) return false;
    keymap->bindings[index].combo_count--;   /* the array itself is left as it is: a copy may share it */
    return true;
}

bool rubraview_keymap_unbind_combo(proven_arena_t *arena, rubraview_keymap_t *keymap, size_t index, rubraview_key_combo_t combo) {
    if (!arena || !keymap || index >= keymap->count) return false;
    rubraview_key_binding_t *b = &keymap->bindings[index];
    size_t at = b->combo_count;
    for (size_t c = 0; c < b->combo_count && at == b->combo_count; ++c) if (rubraview_key_combo_equal(b->combos[c], combo)) at = c;
    if (at == b->combo_count) return false;
    if (b->combo_count == 1) { b->combo_count = 0; return true; }
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, b->combo_count - 1, sizeof(rubraview_key_combo_t));
    if (!proven_is_ok(res.err)) return false;
    rubraview_key_combo_t *kept = (rubraview_key_combo_t *)res.value.ptr;
    size_t n = 0;
    for (size_t c = 0; c < b->combo_count; ++c) if (c != at) kept[n++] = b->combos[c];
    b->combos = kept;
    b->combo_count = n;
    return true;
}

size_t rubraview_keymap_function_rows(const rubraview_keymap_t *keymap, rubraview_keyfn_row_t *out, size_t cap) {
    if (!keymap || !out) return 0;
    size_t count = 0, n = 0;
    const rubraview_key_context_info_t *all = rubraview_keymap_contexts(&count);
    for (size_t c = 0; c <= count; ++c) {
        bool heading = false;
        for (size_t i = 0; i < keymap->count; ++i) {
            proven_u8str_view_t ctx = keymap->bindings[i].context;
            bool here = c < count ? proven_u8str_view_eq(ctx, proven_u8str_view_from_cstr(all[c].name)) : rubraview_keymap_context_info(ctx) == NULL;
            if (!here) continue;
            size_t keys = keymap->bindings[i].combo_count;
            if (n + (heading ? 0 : 1) + (keys ? keys : 1) > cap) return n;   /* a binding whole or not at all */
            if (!heading) { out[n++] = (rubraview_keyfn_row_t){ .binding = -(int32_t)c - 1, .combo = -1 }; heading = true; }
            if (keys == 0) out[n++] = (rubraview_keyfn_row_t){ .binding = (int32_t)i, .combo = -1 };
            for (size_t k = 0; k < keys; ++k) out[n++] = (rubraview_keyfn_row_t){ .binding = (int32_t)i, .combo = (int32_t)k };
        }
    }
    return n;
}

static proven_u8str_view_t keep_text(proven_arena_t *arena, const char *text, size_t used) {
    proven_result_mem_mut_t res = proven_arena_alloc(arena, used + 1);
    if (!proven_is_ok(res.err)) return PROVEN_LIT("");
    proven_sys_mem_copy(res.value.ptr, text, used);
    res.value.ptr[used] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char *)res.value.ptr, .size = used };
}

/* R431.4: whether the keymap needs format 2 (otherwise it is written exactly as format 1 was). */
static bool needs_format2(const rubraview_keymap_t *keymap) {
    if (keymap->format >= 2 || keymap->has_use || keymap->has_card_delay || keymap->group_count || keymap->extra_count) return true;
    for (size_t i = 0; i < keymap->count; ++i)
        for (size_t c = 0; c < keymap->bindings[i].combo_count; ++c)
            if (rubraview_key_combo_strokes(keymap->bindings[i].combos[c]) > 1) return true;
    return false;
}

static void serialize_format2(proven_arena_t *arena, rubraview_ini_doc_t *doc, const rubraview_keymap_t *keymap) {
    char text[512];
    rubraview_ini_set_string(arena, doc, PROVEN_LIT("keymap"), PROVEN_LIT("format"), PROVEN_LIT("2"));
    if (keymap->has_use)
        rubraview_ini_set_string(arena, doc, PROVEN_LIT("keymap"), PROVEN_LIT("use"), keymap->use ? PROVEN_LIT("true") : PROVEN_LIT("false"));
    if (keymap->has_card_delay) {
        int n = rubraview_fmt_cut(text, sizeof text, "{}", PROVEN_ARG((unsigned long long)keymap->card_delay_ms));
        rubraview_ini_set_string(arena, doc, PROVEN_LIT("keymap"), PROVEN_LIT("card_delay_ms"), keep_text(arena, text, n > 0 ? (size_t)n : 0));
    }
    for (size_t e = 0; e < keymap->extra_count; ++e)
        rubraview_ini_set_string(arena, doc, PROVEN_LIT("keymap"), keymap->extra[e].key, keymap->extra[e].value);
    for (int pass = 0; pass < 2; ++pass) {   /* [groups] then [repeat] */
        for (size_t g = 0; g < keymap->group_count; ++g) {
            const rubraview_key_group_t *grp = &keymap->groups[g];
            if (pass == 0 ? grp->label.size == 0 : grp->repeat_count == 0) continue;
            char path[RUBRAVIEW_KEY_STROKES_MAX + 1];
            size_t np = 0, n = rubraview_key_combo_strokes(grp->path);
            for (size_t i = 0; i < n && np < RUBRAVIEW_KEY_STROKES_MAX; ++i) {
                proven_u8str_view_t k = rubraview_key_combo_stroke(grp->path, i).key_name;
                path[np++] = k.size ? (char)rubraview_ascii_toupper(k.ptr[0]) : '?';
            }
            proven_u8str_view_t key = keep_text(arena, path, np);
            if (pass == 0) { rubraview_ini_set_string(arena, doc, PROVEN_LIT("groups"), key, grp->label); continue; }
            size_t used = 0;
            for (size_t r = 0; r < grp->repeat_count && used < sizeof(text); ++r) {
                if (r > 0 && used + 2 < sizeof(text)) { proven_sys_mem_copy(text + used, ", ", 2); used += 2; }
                used += rubraview_key_combo_format(text + used, sizeof(text) - used, grp->repeat[r]).size;
            }
            rubraview_ini_set_string(arena, doc, PROVEN_LIT("repeat"), key, keep_text(arena, text, used));
        }
    }
}

proven_u8str_view_t rubraview_keymap_serialize(proven_arena_t *arena, const rubraview_keymap_t *keymap) {
    if (!arena || !keymap) return PROVEN_LIT("");
    rubraview_ini_doc_t doc = {0};
    if (needs_format2(keymap)) serialize_format2(arena, &doc, keymap);   /* R431.4: first, before the contexts */
    for (size_t i = 0; i < keymap->count; ++i) {
        const rubraview_key_binding_t *b = &keymap->bindings[i];
        char list[512];
        size_t used = 0;
        for (size_t c = 0; c < b->combo_count && used < sizeof(list); ++c) {
            if (c > 0 && used + 2 < sizeof(list)) { proven_sys_mem_copy(list + used, ", ", 2); used += 2; }
            proven_u8str_view_t one = rubraview_key_combo_format(list + used, sizeof(list) - used, b->combos[c]);
            used += one.size;
        }
        proven_result_mem_mut_t res = proven_arena_alloc(arena, used + 1);
        if (!proven_is_ok(res.err)) return PROVEN_LIT("");
        proven_sys_mem_copy(res.value.ptr, list, used);
        res.value.ptr[used] = '\0';
        proven_u8str_view_t section = b->context.size == 0 ? PROVEN_LIT("common") : b->context;
        rubraview_ini_set_string(arena, &doc, section, b->action,
                                 (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)res.value.ptr, .size = used });
    }
    return rubraview_ini_serialize(arena, &doc);
}

bool rubraview_keymap_carry_use(proven_arena_t *arena, proven_u8str_view_t settings_ini, proven_u8str_view_t keymap_ini,
                                proven_u8str_view_t *out_settings, proven_u8str_view_t *out_keymap) {
    if (out_settings) *out_settings = PROVEN_LIT("");
    if (out_keymap) *out_keymap = PROVEN_LIT("");
    if (!arena || !out_settings || !out_keymap || settings_ini.size == 0) return false;
    rubraview_ini_doc_t doc = rubraview_ini_parse(arena, settings_ini);
    if (!rubraview_ini_get(&doc, PROVEN_LIT("keys"), PROVEN_LIT("use_keymap_file"))) return false;
    bool use = rubraview_ini_get_bool(&doc, PROVEN_LIT("keys"), PROVEN_LIT("use_keymap_file"), true);
    (void)rubraview_ini_remove(&doc, PROVEN_LIT("keys"), PROVEN_LIT("use_keymap_file"));
    *out_settings = rubraview_ini_serialize(arena, &doc);
    if (!use) {
        proven_u8str_view_t from = keymap_ini;
        if (from.size == 0) from = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)rubraview_default_keymap(), .size = proven_cstr_len(rubraview_default_keymap()) };
        rubraview_keymap_t keymap = rubraview_keymap_parse(arena, from);
        keymap.has_use = true;
        keymap.use = false;
        *out_keymap = rubraview_keymap_serialize(arena, &keymap);
    }
    return true;
}
