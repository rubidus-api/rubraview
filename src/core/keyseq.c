#include "rubraview/core.h"
#include "rubraview/keyseq.h"

/* R431.5 (RFC-0013 §4.3): keys of several strokes, one stroke at a time, over a context chain. */

bool rubraview_keyseq_pending(const rubraview_keyseq_state_t *state) {
    return state && rubraview_key_combo_strokes(state->path) > 0;
}

static bool allowed(rubraview_keyseq_allow_fn allow, void *user, const rubraview_key_binding_t *b) {
    return !allow || allow(b->context, b->action, user);
}

typedef enum { HOLDS_NOTHING, HOLDS_EXACT, HOLDS_LONGER } holds_t;

/* What `context` holds for `key`: that key itself (its binding in *out), a longer one starting with it, or nothing. */
static holds_t context_holds(const rubraview_keymap_t *keymap, proven_u8str_view_t context, rubraview_keyseq_allow_fn allow, void *user,
                             rubraview_key_combo_t key, const rubraview_key_binding_t **out) {
    holds_t found = HOLDS_NOTHING;
    for (size_t i = 0; i < keymap->count; ++i) {
        const rubraview_key_binding_t *b = &keymap->bindings[i];
        if (!proven_u8str_view_eq(b->context, context) || !allowed(allow, user, b)) continue;
        for (size_t c = 0; c < b->combo_count; ++c) {
            if (rubraview_key_combo_equal(b->combos[c], key)) { *out = b; return HOLDS_EXACT; }
            if (rubraview_key_combo_starts(b->combos[c], key)) found = HOLDS_LONGER;
        }
    }
    return found;
}

/* The chain's answer for `key`: the first context that holds it or a longer one. */
static holds_t chain_holds(const rubraview_keymap_t *keymap, const proven_u8str_view_t *chain, size_t n, rubraview_keyseq_allow_fn allow,
                           void *user, rubraview_key_combo_t key, const rubraview_key_binding_t **out) {
    for (size_t i = 0; i < n; ++i) {
        holds_t h = context_holds(keymap, chain[i], allow, user, key, out);
        if (h != HOLDS_NOTHING) return h;
    }
    return HOLDS_NOTHING;
}

static bool is_modifier_key(proven_u8str_view_t name) {
    static const char *const MODS[] = { "Shift", "Ctrl", "Control", "Alt", "Menu", "LShift", "RShift", "LControl", "RControl", "LMenu", "RMenu", "Win", "LWin", "RWin" };
    for (size_t i = 0; i < sizeof MODS / sizeof MODS[0]; ++i)
        if (proven_u8str_view_eq_ascii_ci(name, proven_u8str_view_from_cstr(MODS[i]))) return true;
    return false;
}

static rubraview_key_combo_t path_up(rubraview_key_combo_t path) {
    size_t n = rubraview_key_combo_strokes(path);
    if (n <= 1) return (rubraview_key_combo_t){0};
    path.more = (uint32_t)(n - 2);
    path.rest[n - 2] = (rubraview_key_stroke_t){0};
    return path;
}

rubraview_keyseq_result_t rubraview_keyseq_feed(const rubraview_keymap_t *keymap, const proven_u8str_view_t *chain, size_t chain_count,
                                                rubraview_keyseq_allow_fn allow, void *user, rubraview_keyseq_state_t *state,
                                                rubraview_key_combo_t stroke, bool autorepeat) {
    rubraview_keyseq_result_t r = { .kind = RUBRAVIEW_KEYSEQ_NONE };
    if (!keymap || !state || stroke.key_name.size == 0) return r;
    rubraview_key_stroke_t one = { .modifiers = stroke.modifiers, .key_name = stroke.key_name };
    bool open = rubraview_keyseq_pending(state);
    if (open) {
        if (autorepeat || is_modifier_key(stroke.key_name)) { r.kind = RUBRAVIEW_KEYSEQ_IGNORED; return r; }
        if (stroke.modifiers == 0 && (proven_u8str_view_eq_ascii_ci(stroke.key_name, PROVEN_LIT("Escape")) ||
                                      proven_u8str_view_eq_ascii_ci(stroke.key_name, PROVEN_LIT("Q")))) {
            state->path = (rubraview_key_combo_t){0};
            r.kind = RUBRAVIEW_KEYSEQ_CANCEL;
            return r;
        }
        if (stroke.modifiers == 0 && proven_u8str_view_eq_ascii_ci(stroke.key_name, PROVEN_LIT("Backspace"))) {
            state->path = path_up(state->path);
            r.kind = RUBRAVIEW_KEYSEQ_UP;
            return r;
        }
        if (rubraview_key_combo_strokes(state->path) >= RUBRAVIEW_KEY_STROKES_MAX) { r.kind = RUBRAVIEW_KEYSEQ_MISS; return r; }
    }
    rubraview_key_combo_t key = rubraview_key_combo_append(open ? state->path : (rubraview_key_combo_t){0}, one);
    const rubraview_key_binding_t *b = NULL;
    holds_t h = chain_holds(keymap, chain, chain_count, allow, user, key, &b);
    if (h == HOLDS_EXACT) {
        r.kind = RUBRAVIEW_KEYSEQ_ACTION;
        r.action = b->action;
        r.context = b->context;
        r.stay = open && rubraview_keymap_is_repeat(keymap, state->path, (rubraview_key_combo_t){ .modifiers = one.modifiers, .key_name = one.key_name });
        if (!r.stay) state->path = (rubraview_key_combo_t){0};
        return r;
    }
    if (h == HOLDS_LONGER) {
        state->path = key;
        r.kind = RUBRAVIEW_KEYSEQ_PENDING;
        return r;
    }
    r.kind = open ? RUBRAVIEW_KEYSEQ_MISS : RUBRAVIEW_KEYSEQ_NONE;
    return r;
}

size_t rubraview_keyseq_choices(const rubraview_keymap_t *keymap, const proven_u8str_view_t *chain, size_t chain_count,
                                rubraview_keyseq_allow_fn allow, void *user, rubraview_key_combo_t path,
                                rubraview_keyseq_choice_t *out, size_t cap) {
    if (!keymap || !out || cap == 0) return 0;
    size_t depth = rubraview_key_combo_strokes(path), n = 0;
    if (depth == 0 || depth >= RUBRAVIEW_KEY_STROKES_MAX) return 0;
    /* every next stroke any context of the chain has under `path`, once */
    for (size_t c = 0; c < chain_count; ++c) {
        for (size_t i = 0; i < keymap->count; ++i) {
            const rubraview_key_binding_t *b = &keymap->bindings[i];
            if (!proven_u8str_view_eq(b->context, chain[c]) || !allowed(allow, user, b)) continue;
            for (size_t k = 0; k < b->combo_count; ++k) {
                if (!rubraview_key_combo_starts(b->combos[k], path)) continue;
                rubraview_key_stroke_t next = rubraview_key_combo_stroke(b->combos[k], depth);
                bool seen = false;
                for (size_t j = 0; j < n && !seen; ++j)
                    seen = out[j].stroke.modifiers == next.modifiers && proven_u8str_view_eq_ascii_ci(out[j].stroke.key_name, next.key_name);
                if (seen || n == cap) continue;
                /* what feed would do with it */
                rubraview_key_combo_t key = rubraview_key_combo_append(path, next);
                const rubraview_key_binding_t *hit = NULL;
                holds_t h = chain_holds(keymap, chain, chain_count, allow, user, key, &hit);
                rubraview_keyseq_choice_t ch = { .stroke = next };
                if (h == HOLDS_EXACT) {
                    ch.action = hit->action;
                    ch.context = hit->context;
                    ch.repeat = rubraview_keymap_is_repeat(keymap, path, (rubraview_key_combo_t){ .modifiers = next.modifiers, .key_name = next.key_name });
                } else {
                    ch.group = true;
                    const rubraview_key_group_t *g = rubraview_keymap_group(keymap, key);
                    if (g) ch.label = g->label;
                }
                out[n++] = ch;
            }
        }
    }
    /* in letter order (insertion sort: a group holds a few dozen at most) */
    for (size_t i = 1; i < n; ++i) {
        rubraview_keyseq_choice_t x = out[i];
        size_t j = i;
        while (j > 0 && rubraview_key_combo_order((rubraview_key_combo_t){ .modifiers = out[j - 1].stroke.modifiers, .key_name = out[j - 1].stroke.key_name },
                                                  (rubraview_key_combo_t){ .modifiers = x.stroke.modifiers, .key_name = x.stroke.key_name },
                                                  RUBRAVIEW_KEY_ORDER_ALPHABET) > 0) {
            out[j] = out[j - 1];
            j--;
        }
        out[j] = x;
    }
    return n;
}
