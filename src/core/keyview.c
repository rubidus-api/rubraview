/*
 * R434 (RFC-0013 §6.2, phase 3b): the keys window's views, worked out on a screen's chain with rubraview_keyseq_feed,
 * so what they say is what a key press does.
 */
#include "rubraview/core.h"
#include "rubraview/keyview.h"
#include "rubraview/lang.h"
#include <stdlib.h>
#include <string.h>

size_t rubraview_keyscreen_chain(rubraview_keyscreen_t screen, proven_u8str_view_t *out, size_t cap, rubraview_keyseq_allow_fn *allow) {
    if (allow) *allow = NULL;
    if (!out || cap == 0) return 0;
    switch (screen) {
        case RUBRAVIEW_KEYSCREEN_EVERYWHERE: out[0] = PROVEN_LIT(""); return 1;
        case RUBRAVIEW_KEYSCREEN_BROWSER:
            if (allow) *allow = rubraview_keymap_picker_allows;
            return rubraview_keymap_picker_chain(out, cap);
        case RUBRAVIEW_KEYSCREEN_PICTURE: return rubraview_keymap_mode_chain(RUBRAVIEW_KEY_MODE_PICTURE, false, out, cap);
        case RUBRAVIEW_KEYSCREEN_FILM: return rubraview_keymap_mode_chain(RUBRAVIEW_KEY_MODE_FILM, false, out, cap);
        case RUBRAVIEW_KEYSCREEN_MUSIC: return rubraview_keymap_mode_chain(RUBRAVIEW_KEY_MODE_MUSIC, false, out, cap);
        case RUBRAVIEW_KEYSCREEN_TEXT: return rubraview_keymap_mode_chain(RUBRAVIEW_KEY_MODE_TEXT, false, out, cap);
        default: return 0;
    }
}

static int32_t binding_of(const rubraview_keymap_t *keymap, proven_u8str_view_t context, proven_u8str_view_t action) {
    const rubraview_key_binding_t *b = rubraview_keymap_find_binding(keymap, context, action);
    return b ? (int32_t)(b - keymap->bindings) : -1;
}

int32_t rubraview_keyscreen_runs(const rubraview_keymap_t *keymap, rubraview_keyscreen_t screen, rubraview_key_combo_t key, int32_t *cut) {
    if (cut) *cut = -1;
    if (!keymap || key.key_name.size == 0) return -1;
    proven_u8str_view_t chain[8];
    rubraview_keyseq_allow_fn allow = NULL;
    size_t links = rubraview_keyscreen_chain(screen, chain, 8, &allow);
    rubraview_keyseq_state_t state = {0};
    size_t strokes = rubraview_key_combo_strokes(key);
    for (size_t i = 0; i < strokes; ++i) {
        rubraview_key_stroke_t s = rubraview_key_combo_stroke(key, i);
        rubraview_keyseq_result_t r = rubraview_keyseq_feed(keymap, chain, links, allow, NULL, &state,
                                                            (rubraview_key_combo_t){ .modifiers = s.modifiers, .key_name = s.key_name }, false);
        if (r.kind == RUBRAVIEW_KEYSEQ_ACTION) {
            int32_t b = binding_of(keymap, r.context, r.action);
            if (i + 1 == strokes) return b;
            if (cut) *cut = b;
            return -1;
        }
        if (r.kind != RUBRAVIEW_KEYSEQ_PENDING) return -1;
    }
    return -1;   /* the key is a group, not a whole key */
}

/* ---- the keys that act on a screen ---- */

static const rubraview_keymap_t *g_order_keymap;
static rubraview_key_order_t g_order;

static int entry_compare(const void *pa, const void *pb) {
    const rubraview_keyview_entry_t *a = pa, *b = pb;
    int k = rubraview_key_combo_order(g_order_keymap->bindings[a->binding].combos[a->combo],
                                      g_order_keymap->bindings[b->binding].combos[b->combo], g_order);
    if (k != 0) return k;
    if (a->link != b->link) return a->link < b->link ? -1 : 1;
    return a->binding < b->binding ? -1 : a->binding > b->binding ? 1 : 0;
}

size_t rubraview_keyview_effective(const rubraview_keymap_t *keymap, rubraview_keyscreen_t screen, rubraview_key_order_t order,
                                   rubraview_keyview_entry_t *out, size_t cap) {
    if (!keymap || !out || cap == 0) return 0;
    proven_u8str_view_t chain[8];
    rubraview_keyseq_allow_fn allow = NULL;
    size_t links = rubraview_keyscreen_chain(screen, chain, 8, &allow), n = 0;
    for (size_t l = 0; l < links; ++l)
        for (size_t i = 0; i < keymap->count; ++i) {
            const rubraview_key_binding_t *b = &keymap->bindings[i];
            if (!proven_u8str_view_eq(b->context, chain[l]) || (allow && !allow(b->context, b->action, NULL))) continue;
            for (size_t c = 0; c < b->combo_count && n < cap; ++c) {
                int32_t cut = -1;
                int32_t runs = rubraview_keyscreen_runs(keymap, screen, b->combos[c], &cut);
                int32_t shadow = runs == (int32_t)i ? -1 : runs >= 0 ? runs : cut;
                out[n++] = (rubraview_keyview_entry_t){ .binding = (int32_t)i, .combo = (int32_t)c, .link = (uint8_t)l, .shadow = shadow };
            }
        }
    g_order_keymap = keymap;
    g_order = order;
    qsort(out, n, sizeof out[0], entry_compare);
    return n;
}

/* ---- the screens side by side ---- */

static const rubraview_keyscreen_t COMPARE_SCREENS[RUBRAVIEW_KEYCOMPARE_SCREENS] = {
    RUBRAVIEW_KEYSCREEN_BROWSER, RUBRAVIEW_KEYSCREEN_PICTURE, RUBRAVIEW_KEYSCREEN_FILM, RUBRAVIEW_KEYSCREEN_MUSIC, RUBRAVIEW_KEYSCREEN_TEXT,
};

rubraview_keyscreen_t rubraview_keycompare_screen(size_t column) {
    return column < RUBRAVIEW_KEYCOMPARE_SCREENS ? COMPARE_SCREENS[column] : RUBRAVIEW_KEYSCREEN_COUNT;
}

static int compare_row_order(const void *pa, const void *pb) {
    const rubraview_keycompare_row_t *a = pa, *b = pb;
    return rubraview_key_combo_order(a->key, b->key, g_order);
}

size_t rubraview_keyview_compare(const rubraview_keymap_t *keymap, rubraview_key_order_t order, bool differing,
                                 rubraview_keycompare_row_t *out, size_t cap) {
    if (!keymap || !out || cap == 0) return 0;
    size_t n = 0;
    for (size_t i = 0; i < keymap->count; ++i)
        for (size_t c = 0; c < keymap->bindings[i].combo_count; ++c) {
            rubraview_key_combo_t key = keymap->bindings[i].combos[c];
            bool seen = false;
            for (size_t r = 0; r < n && !seen; ++r) seen = rubraview_key_combo_equal(out[r].key, key);
            if (seen) continue;
            rubraview_keycompare_row_t row = { .key = key };
            size_t set = 0;
            proven_u8str_view_t first = PROVEN_LIT("");
            bool differ = false;
            for (size_t s = 0; s < RUBRAVIEW_KEYCOMPARE_SCREENS; ++s) {
                row.binding[s] = rubraview_keyscreen_runs(keymap, COMPARE_SCREENS[s], key, NULL);
                if (row.binding[s] < 0) continue;
                proven_u8str_view_t action = keymap->bindings[row.binding[s]].action;
                if (set++ == 0) first = action;
                else if (!proven_u8str_view_eq(first, action)) differ = true;
            }
            if (set == 0) continue;
            row.kind = differ ? RUBRAVIEW_KEYCOMPARE_DIFFERENT : set == RUBRAVIEW_KEYCOMPARE_SCREENS ? RUBRAVIEW_KEYCOMPARE_SAME : RUBRAVIEW_KEYCOMPARE_SOME;
            if (differing && !differ) continue;
            if (n == cap) goto sorted;
            out[n++] = row;
        }
sorted:
    g_order = order;
    qsort(out, n, sizeof out[0], compare_row_order);
    return n;
}

/* ---- the groups as a tree ---- */

typedef struct tree_ctx {
    const rubraview_keymap_t *keymap;
    const proven_u8str_view_t *chain;
    size_t links;
    rubraview_keyseq_allow_fn allow;
    rubraview_keytree_row_t *out;
    size_t cap, n;
} tree_ctx_t;

static void tree_push(tree_ctx_t *t, rubraview_keytree_row_t row) {
    if (t->n < t->cap) t->out[t->n++] = row;
}

static void tree_group(tree_ctx_t *t, rubraview_key_combo_t path, uint8_t depth, proven_u8str_view_t label) {
    tree_push(t, (rubraview_keytree_row_t){ .kind = RUBRAVIEW_KEYTREE_GROUP, .depth = depth, .path = path, .label = label, .binding = -1 });
    rubraview_keyseq_choice_t ch[64];
    size_t k = rubraview_keyseq_choices(t->keymap, t->chain, t->links, t->allow, NULL, path, ch, 64);
    bool used[36] = {0};   /* A-Z, 0-9 alone */
    for (size_t i = 0; i < k; ++i) {
        rubraview_key_combo_t next = rubraview_key_combo_append(path, ch[i].stroke);
        if (ch[i].stroke.modifiers == 0 && ch[i].stroke.key_name.size == 1) {
            char c = (char)rubraview_ascii_tolower(ch[i].stroke.key_name.ptr[0]);
            if (c >= 'a' && c <= 'z') used[c - 'a'] = true;
            else if (c >= '0' && c <= '9') used[26 + c - '0'] = true;
        }
        if (ch[i].group) tree_group(t, next, (uint8_t)(depth + 1), ch[i].label);
        else tree_push(t, (rubraview_keytree_row_t){ .kind = RUBRAVIEW_KEYTREE_LEAF, .depth = (uint8_t)(depth + 1), .path = next,
                                                     .binding = binding_of(t->keymap, ch[i].context, ch[i].action), .repeat = ch[i].repeat });
    }
    rubraview_keytree_row_t free = { .kind = RUBRAVIEW_KEYTREE_FREE, .depth = (uint8_t)(depth + 1), .path = path, .binding = -1 };
    size_t f = 0;
    if (rubraview_key_combo_strokes(path) < RUBRAVIEW_KEY_STROKES_MAX)
        for (int i = 0; i < 36 && f + 2 < sizeof free.free; ++i) {
            if (used[i] || i == 'q' - 'a') continue;   /* Q closes a group (RFC-0013 §4.2) */
            if (f > 0) free.free[f++] = ' ';
            free.free[f++] = i < 26 ? (char)('A' + i) : (char)('0' + i - 26);
        }
    free.free[f] = '\0';
    if (f > 0) tree_push(t, free);
}

size_t rubraview_keyview_tree(const rubraview_keymap_t *keymap, rubraview_keyscreen_t screen, rubraview_keytree_row_t *out, size_t cap) {
    if (!keymap || !out || cap == 0) return 0;
    proven_u8str_view_t chain[8];
    tree_ctx_t t = { .keymap = keymap, .chain = chain, .out = out, .cap = cap };
    t.links = rubraview_keyscreen_chain(screen, chain, 8, &t.allow);
    /* the roots: each first stroke that opens a group on this screen, in letter order */
    rubraview_key_stroke_t roots[64];
    size_t r = 0;
    for (size_t i = 0; i < keymap->count; ++i) {
        const rubraview_key_binding_t *b = &keymap->bindings[i];
        for (size_t c = 0; c < b->combo_count; ++c) {
            if (rubraview_key_combo_strokes(b->combos[c]) < 2) continue;
            rubraview_key_stroke_t s = rubraview_key_combo_stroke(b->combos[c], 0);
            bool seen = false;
            for (size_t j = 0; j < r && !seen; ++j) seen = roots[j].modifiers == s.modifiers && proven_u8str_view_eq_ascii_ci(roots[j].key_name, s.key_name);
            if (seen || r == 64) continue;
            rubraview_keyseq_state_t state = {0};
            rubraview_keyseq_result_t res = rubraview_keyseq_feed(keymap, chain, t.links, t.allow, NULL, &state,
                                                                  (rubraview_key_combo_t){ .modifiers = s.modifiers, .key_name = s.key_name }, false);
            if (res.kind == RUBRAVIEW_KEYSEQ_PENDING) roots[r++] = s;
        }
    }
    for (size_t i = 1; i < r; ++i) {
        rubraview_key_stroke_t x = roots[i];
        size_t j = i;
        while (j > 0 && rubraview_key_combo_order((rubraview_key_combo_t){ .modifiers = roots[j - 1].modifiers, .key_name = roots[j - 1].key_name },
                                                  (rubraview_key_combo_t){ .modifiers = x.modifiers, .key_name = x.key_name },
                                                  RUBRAVIEW_KEY_ORDER_ALPHABET) > 0) {
            roots[j] = roots[j - 1];
            j--;
        }
        roots[j] = x;
    }
    for (size_t i = 0; i < r; ++i) {
        rubraview_key_combo_t path = { .modifiers = roots[i].modifiers, .key_name = roots[i].key_name };
        const rubraview_key_group_t *g = rubraview_keymap_group(keymap, path);
        tree_group(&t, path, 0, g ? g->label : PROVEN_LIT(""));
    }
    return t.n;
}

/* ---- the other windows' own keys ---- */

static const rubraview_window_keys_t WINDOW_KEYS[] = {
    { N_("The browser (O)"),
      N_("Arrows, Page Up / Page Down, Home and End move, with Shift picking a range; Space ticks one; Enter opens (Shift+Enter shows "
         "an archive's pages as tiles); Backspace goes up a folder; Esc closes; its other keys (F5, Ctrl+L, Ctrl+C, Alt+Up, ...) are on "
         "this window's browser screen, to change") },
    { N_("A group's guide card"), N_("Esc or Q closes it; Backspace goes up a group; a key it does not have leaves it open") },
    { N_("The file list window (Ctrl+L)"),
      N_("Up / Down, Page Up / Page Down, Home / End choose a file and preview it; Enter or a click turns the viewer to it; Esc closes; "
         "every other key does what it does in the viewer") },
    { N_("Settings (Ctrl+,) and this window (W K)"),
      N_("Up / Down move; Left / Right change a value (Page Up / Page Down by ten steps); Enter or Space switches or presses; "
         "Tab / Shift+Tab change the page; Esc closes") },
    { N_("Help (F1), information (I)"), N_("Up / Down, Page Up / Page Down, Home / End scroll; Esc closes") },
    { N_("The playlist (P)"), N_("A click goes to a file, the wheel scrolls, Esc closes") },
    { N_("Rename (Ctrl+M), a typed path, a password"), N_("Enter accepts, Esc gives up") },
};

const rubraview_window_keys_t *rubraview_keyview_window_keys(size_t *count) {
    if (count) *count = sizeof WINDOW_KEYS / sizeof WINDOW_KEYS[0];
    return WINDOW_KEYS;
}

/* ---- R435 (RFC-0013 §6.3): the keys window's edits ---- */

bool rubraview_keyedit_is_group(const rubraview_keymap_t *keymap, proven_u8str_view_t context, rubraview_key_combo_t key) {
    if (!keymap || key.key_name.size == 0) return false;
    size_t depth = rubraview_key_combo_strokes(key);
    if (depth >= RUBRAVIEW_KEY_STROKES_MAX) return false;
    if (rubraview_keymap_group(keymap, key)) return true;
    for (size_t i = 0; i < keymap->count; ++i) {
        const rubraview_key_binding_t *b = &keymap->bindings[i];
        if (!rubraview_keymap_contexts_meet(b->context, context)) continue;
        for (size_t c = 0; c < b->combo_count; ++c)
            if (rubraview_key_combo_strokes(b->combos[c]) > depth && rubraview_key_combo_starts(b->combos[c], key)) return true;
    }
    return false;
}

size_t rubraview_keyedit_free_letters(const rubraview_keymap_t *keymap, proven_u8str_view_t context, rubraview_key_combo_t path,
                                      char *out, size_t cap) {
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!keymap) return 0;
    size_t depth = rubraview_key_combo_strokes(path);
    bool used[36] = {0};
    for (size_t i = 0; i < keymap->count; ++i) {
        const rubraview_key_binding_t *b = &keymap->bindings[i];
        if (!rubraview_keymap_contexts_meet(b->context, context)) continue;
        for (size_t c = 0; c < b->combo_count; ++c) {
            if (rubraview_key_combo_strokes(b->combos[c]) <= depth || !rubraview_key_combo_starts(b->combos[c], path)) continue;
            rubraview_key_stroke_t s = rubraview_key_combo_stroke(b->combos[c], depth);
            if (s.modifiers != 0 || s.key_name.size != 1) continue;
            int ch = rubraview_ascii_tolower(s.key_name.ptr[0]);
            if (ch >= 'a' && ch <= 'z') used[ch - 'a'] = true;
            else if (ch >= '0' && ch <= '9') used[26 + ch - '0'] = true;
        }
    }
    size_t n = 0, letters = 0;
    for (int i = 0; i < 36 && n + 3 <= cap; ++i) {
        if (used[i] || i == 'q' - 'a') continue;
        if (n > 0) out[n++] = ' ';
        out[n++] = i < 26 ? (char)('A' + i) : (char)('0' + i - 26);
        letters++;
    }
    out[n] = '\0';
    return letters;
}

rubraview_bind_result_t rubraview_keyedit_swap(proven_arena_t *arena, rubraview_keymap_t *keymap, size_t a, rubraview_key_combo_t a_old,
                                               size_t b, rubraview_key_combo_t key, const rubraview_key_binding_t **holder) {
    if (holder) *holder = NULL;
    if (!arena || !keymap || a >= keymap->count || b >= keymap->count || a == b) return RUBRAVIEW_BIND_FAILED;
    rubraview_keymap_t before = rubraview_keymap_copy(arena, keymap);
    if (before.count != keymap->count) return RUBRAVIEW_BIND_FAILED;
    bool had_old = a_old.key_name.size > 0;
    if (!rubraview_keymap_unbind_combo(arena, keymap, b, key)) { *keymap = before; return RUBRAVIEW_BIND_FAILED; }
    if (had_old) rubraview_keymap_unbind_combo(arena, keymap, a, a_old);
    const rubraview_key_binding_t *in_way = NULL;
    rubraview_bind_result_t got = rubraview_keymap_bind(arena, keymap, a, key, &in_way);
    if (got == RUBRAVIEW_BIND_ADDED && had_old) got = rubraview_keymap_bind(arena, keymap, b, a_old, &in_way);
    if (got != RUBRAVIEW_BIND_ADDED) {
        size_t way = in_way ? (size_t)(in_way - keymap->bindings) : keymap->count;
        *keymap = before;
        if (holder && way < keymap->count) *holder = &keymap->bindings[way];
        return got == RUBRAVIEW_BIND_ALREADY ? RUBRAVIEW_BIND_FAILED : got;
    }
    return RUBRAVIEW_BIND_ADDED;
}

rubraview_bind_result_t rubraview_keyedit_move(proven_arena_t *arena, rubraview_keymap_t *keymap, size_t index, rubraview_key_combo_t key,
                                               proven_u8str_view_t to_context, size_t *moved_to, const rubraview_key_binding_t **holder) {
    if (holder) *holder = NULL;
    if (moved_to) *moved_to = index;
    if (!arena || !keymap || index >= keymap->count) return RUBRAVIEW_BIND_FAILED;
    if (proven_u8str_view_eq(keymap->bindings[index].context, to_context)) return RUBRAVIEW_BIND_ALREADY;
    rubraview_keymap_t before = rubraview_keymap_copy(arena, keymap);
    if (before.count != keymap->count) return RUBRAVIEW_BIND_FAILED;
    proven_u8str_view_t action = keymap->bindings[index].action;
    size_t to = keymap->count;
    for (size_t i = 0; i < keymap->count && to == keymap->count; ++i)
        if (proven_u8str_view_eq(keymap->bindings[i].context, to_context) && proven_u8str_view_eq(keymap->bindings[i].action, action)) to = i;
    if (to == keymap->count) {   /* the action's line in that context, new, without keys */
        proven_result_mem_mut_t more = rubraview_arena_alloc_array(arena, keymap->count + 1, sizeof(rubraview_key_binding_t));
        if (!proven_is_ok(more.err)) return RUBRAVIEW_BIND_FAILED;
        rubraview_key_binding_t *all = (rubraview_key_binding_t *)(void *)more.value.ptr;
        proven_sys_mem_copy(all, keymap->bindings, keymap->count * sizeof(rubraview_key_binding_t));
        all[keymap->count] = (rubraview_key_binding_t){ .context = to_context, .action = action };
        keymap->bindings = all;
        keymap->count++;
    }
    if (!rubraview_keymap_unbind_combo(arena, keymap, index, key)) { *keymap = before; return RUBRAVIEW_BIND_FAILED; }
    const rubraview_key_binding_t *in_way = NULL;
    rubraview_bind_result_t got = rubraview_keymap_bind(arena, keymap, to, key, &in_way);
    if (got != RUBRAVIEW_BIND_ADDED) {
        size_t way = in_way ? (size_t)(in_way - keymap->bindings) : keymap->count;
        *keymap = before;
        if (holder && way < keymap->count) *holder = &keymap->bindings[way];
        return got;
    }
    if (moved_to) *moved_to = to;
    return RUBRAVIEW_BIND_ADDED;
}

/* The group `path`'s entry, made (empty) when there is none; NULL without memory. */
static rubraview_key_group_t *group_for(proven_arena_t *arena, rubraview_keymap_t *keymap, rubraview_key_combo_t path) {
    for (size_t g = 0; g < keymap->group_count; ++g)
        if (rubraview_key_combo_equal(keymap->groups[g].path, path)) return &keymap->groups[g];
    proven_result_mem_mut_t more = rubraview_arena_alloc_array(arena, keymap->group_count + 1, sizeof(rubraview_key_group_t));
    if (!proven_is_ok(more.err)) return NULL;
    rubraview_key_group_t *groups = (rubraview_key_group_t *)(void *)more.value.ptr;
    if (keymap->group_count > 0) proven_sys_mem_copy(groups, keymap->groups, keymap->group_count * sizeof(rubraview_key_group_t));
    groups[keymap->group_count] = (rubraview_key_group_t){ .path = path };
    keymap->groups = groups;
    return &keymap->groups[keymap->group_count++];
}

static proven_u8str_view_t keep_in(proven_arena_t *arena, proven_u8str_view_t text) {
    if (text.size == 0) return PROVEN_LIT("");
    proven_result_mem_mut_t m = proven_arena_alloc(arena, text.size);
    if (!proven_is_ok(m.err)) return PROVEN_LIT("");
    proven_sys_mem_copy(m.value.ptr, text.ptr, text.size);
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)m.value.ptr, .size = text.size };
}

bool rubraview_keyedit_label(proven_arena_t *arena, rubraview_keymap_t *keymap, rubraview_key_combo_t path, proven_u8str_view_t label) {
    if (!arena || !keymap || path.key_name.size == 0) return false;
    rubraview_key_group_t *g = group_for(arena, keymap, path);
    if (!g) return false;
    /* the stroke names kept too: `path` may point at a key event's words */
    rubraview_key_combo_t owned = path;
    owned.key_name = keep_in(arena, path.key_name);
    for (size_t i = 0; i < path.more && i < RUBRAVIEW_KEY_STROKES_MAX - 1; ++i) owned.rest[i].key_name = keep_in(arena, path.rest[i].key_name);
    g->path = owned;
    g->label = keep_in(arena, label);
    return true;
}

bool rubraview_keyedit_repeat(proven_arena_t *arena, rubraview_keymap_t *keymap, rubraview_key_combo_t path, rubraview_key_combo_t leaf, bool on) {
    if (!arena || !keymap || path.key_name.size == 0 || leaf.key_name.size == 0 || leaf.more != 0) return false;
    if (rubraview_keymap_is_repeat(keymap, path, leaf) == on) return true;
    rubraview_key_group_t *g = group_for(arena, keymap, path);
    if (!g) return false;
    proven_result_mem_mut_t r = rubraview_arena_alloc_array(arena, g->repeat_count + 1, sizeof(rubraview_key_combo_t));
    if (!proven_is_ok(r.err)) return false;
    rubraview_key_combo_t *keys = (rubraview_key_combo_t *)(void *)r.value.ptr;
    size_t n = 0;
    for (size_t i = 0; i < g->repeat_count; ++i) {
        bool same = g->repeat[i].modifiers == leaf.modifiers && proven_u8str_view_eq_ascii_ci(g->repeat[i].key_name, leaf.key_name);
        if (!same) keys[n++] = g->repeat[i];
    }
    if (on) keys[n++] = (rubraview_key_combo_t){ .modifiers = leaf.modifiers, .key_name = keep_in(arena, leaf.key_name) };
    g->repeat = keys;
    g->repeat_count = n;
    return true;
}

/* ---- R435: the keys window's steps back and forward ---- */

bool rubraview_keyhist_note(rubraview_keyhist_t *h, proven_u8str_view_t text) {
    if (!h) return false;
    if (h->count > 0 && proven_u8str_view_eq((proven_u8str_view_t){ .ptr = (const proven_byte_t *)h->text[h->at], .size = h->size[h->at] }, text)) return false;
    char *copy = rubraview_strndup_view(text);
    if (!copy) return false;
    for (size_t i = h->count > 0 ? h->at + 1 : 0; i < h->count; ++i) rubraview_free(h->text[i]);   /* the steps undone go */
    h->count = h->count > 0 ? h->at + 1 : 0;
    if (h->count == RUBRAVIEW_KEYHIST_MAX) {   /* the oldest goes */
        rubraview_free(h->text[0]);
        for (size_t i = 1; i < h->count; ++i) { h->text[i - 1] = h->text[i]; h->size[i - 1] = h->size[i]; }
        h->count--;
    }
    h->text[h->count] = copy;
    h->size[h->count] = text.size;
    h->at = h->count++;
    return true;
}

proven_u8str_view_t rubraview_keyhist_undo(rubraview_keyhist_t *h) {
    if (!h || h->count == 0 || h->at == 0) return PROVEN_LIT("");
    h->at--;
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)h->text[h->at], .size = h->size[h->at] };
}

proven_u8str_view_t rubraview_keyhist_redo(rubraview_keyhist_t *h) {
    if (!h || h->count == 0 || h->at + 1 >= h->count) return PROVEN_LIT("");
    h->at++;
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)h->text[h->at], .size = h->size[h->at] };
}

void rubraview_keyhist_free(rubraview_keyhist_t *h) {
    if (!h) return;
    for (size_t i = 0; i < h->count; ++i) rubraview_free(h->text[i]);
    *h = (rubraview_keyhist_t){0};
}
