/* R461 (RFC-0013 §7): which free key suits an action, and why */
#include "rubraview/core.h"
#include "rubraview/keysuggest.h"
#include "rubraview/action_words.h"
#include "rubraview/boxes_doc.h"
#include "rubraview/ui_ctxmenu.h"

static const char *const LETTERS[26] = { "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
                                         "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z" };

/* RFC-0013 §7.2's `key_conventions`: a key people know from elsewhere. Each line's program is where it can be seen:
   Explorer and Windows' own programs; IrfanView's and VLC's lists of keys; mpv's input.conf. */
static const struct { const char *action; uint32_t mods; const char *key; const char *whose; } CUSTOMS[] = {
    { "rename_file", 0, "F2", "Explorer" },
    { "delete_file", 0, "Delete", "Explorer" },
    { "file_properties", RUBRAVIEW_MOD_ALT, "Enter", "Explorer" },
    { "undo", RUBRAVIEW_MOD_CTRL, "Z", "Windows" },
    { "redo", RUBRAVIEW_MOD_CTRL, "Y", "Windows" },
    { "copy_frame", RUBRAVIEW_MOD_CTRL, "C", "Windows" },
    { "text_copy", RUBRAVIEW_MOD_CTRL, "C", "Windows" },
    { "text_select_all", RUBRAVIEW_MOD_CTRL, "A", "Windows" },
    { "text_find", RUBRAVIEW_MOD_CTRL, "F", "Windows" },
    { "open_picker", RUBRAVIEW_MOD_CTRL, "O", "Windows" },
    { "save_as", RUBRAVIEW_MOD_CTRL | RUBRAVIEW_MOD_SHIFT, "S", "Windows" },
    { "print", RUBRAVIEW_MOD_CTRL, "P", "Windows" },
    { "new_window", RUBRAVIEW_MOD_CTRL, "N", "Windows" },
    { "rotate_cw", 0, "R", "IrfanView" },
    { "rotate_ccw", 0, "L", "IrfanView" },
    { "flip_horizontal", 0, "H", "IrfanView" },
    { "flip_vertical", 0, "V", "IrfanView" },
    { "zoom_in", 0, "Plus", "IrfanView" },
    { "zoom_out", 0, "Minus", "IrfanView" },
    { "media_play_pause", 0, "Space", "VLC" },
    { "media_mute", 0, "M", "VLC" },
    { "media_stop", 0, "S", "VLC" },
    { "next_audio_track", 0, "B", "VLC" },
    { "media_speed_up", 0, "BracketRight", "VLC" },
    { "media_speed_down", 0, "BracketLeft", "VLC" },
    { "toggle_subtitles", 0, "V", "mpv" },
};

static const rubraview_keyless_t KEYLESS[] = {
    { "", "toggle_notices" },
    { "", "toggle_toolbox_bar" },
    { "", "align_widget" },
    { "", "hide_boxes" },
    { "", "toggle_titlebar_pin" },
    { "file", "send_file" },
    { "file", "toggle_favorite" },
    { "navigation", "sort_pages" },
    { "navigation", "toggle_wheel_strip" },
    { "image", "layout_single" },
    { "image", "layout_dual" },
    { "image", "layout_webtoon" },
    { "slideshow", "interval_cycle" },
    { "playback", "media_volume" },
    { "playback", "media_speed_cycle" },
    { "playback", "media_ab_cycle" },
    { "audio", "music_lyrics_find" },
    { "audio", "music_lyrics_edit" },
    { "video", "new_subtitle_file" },
    { "text", "text_edit_external" },
};

const rubraview_keyless_t *rubraview_keysuggest_keyless(size_t *count) {
    if (count) *count = sizeof KEYLESS / sizeof KEYLESS[0];
    return KEYLESS;
}

/* ---- the contexts asked on some screen together with one ---- */

#define CTX_MAX 32
typedef struct ctx_set { proven_u8str_view_t of[CTX_MAX]; size_t n; } ctx_set_t;

static bool ctx_in(const ctx_set_t *s, proven_u8str_view_t c) {
    for (size_t i = 0; i < s->n; ++i) if (proven_u8str_view_eq(s->of[i], c)) return true;
    return false;
}

static void ctx_add_chain(ctx_set_t *s, proven_u8str_view_t context, const proven_u8str_view_t *chain, size_t links) {
    bool here = false;
    for (size_t i = 0; i < links && !here; ++i) here = proven_u8str_view_eq(chain[i], context);
    for (size_t i = 0; here && i < links; ++i)
        if (!ctx_in(s, chain[i]) && s->n < CTX_MAX) s->of[s->n++] = chain[i];
}

/* A key two of these bind keeps both meanings by rubraview_keymap_bind's rule (Space plays a film and turns a page);
   a key offered by the program must hide nothing at all, so every screen's whole chain counts here. */
static ctx_set_t ctx_together(proven_u8str_view_t context) {
    ctx_set_t s = { .of = { context }, .n = 1 };
    proven_u8str_view_t chain[16];
    for (int mode = 0; mode < RUBRAVIEW_KEY_MODE_COUNT; ++mode)
        for (int show = 0; show < 2; ++show)
            ctx_add_chain(&s, context, chain, rubraview_keymap_mode_chain((rubraview_key_mode_t)mode, show == 1, chain, 16));
    ctx_add_chain(&s, context, chain, rubraview_keymap_picker_chain(chain, 16));
    return s;
}

static bool key_free(const rubraview_keymap_t *keymap, const ctx_set_t *with, proven_u8str_view_t context, rubraview_key_combo_t key) {
    if (!rubraview_key_combo_valid(key)) return false;
    if (rubraview_keymap_group(keymap, key)) return false;   /* a group with a name and nothing in it yet */
    for (size_t i = 0; i < keymap->count; ++i) {
        const rubraview_key_binding_t *b = &keymap->bindings[i];
        for (size_t c = 0; c < b->combo_count; ++c) {
            rubraview_key_combo_t k = b->combos[c];
            /* two keys that begin with different strokes never meet */
            if (k.modifiers != key.modifiers || k.key_name.size != key.key_name.size || k.key_name.size == 0 ||
                rubraview_ascii_tolower(k.key_name.ptr[0]) != rubraview_ascii_tolower(key.key_name.ptr[0])) continue;
            if (rubraview_keymap_keys_clash(b->context, k, context, key)) return false;
            if ((rubraview_key_combo_equal(k, key) || rubraview_key_combo_starts(k, key) || rubraview_key_combo_starts(key, k)) &&
                ctx_in(with, b->context)) return false;
        }
    }
    return true;
}

/* ---- the reasons ---- */

static bool is_letter(uint8_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

/* Words that say nothing of what an action does */
static bool small_word(proven_u8str_view_t w) {
    static const char *const SMALL[] = { "the", "a", "an", "of", "to", "in", "on", "or", "and", "its", "it", "at", "by", "for", "with",
                                         "from", "is", "as", "this", "that", "then", "them", "what", "where", "s", "no" };
    for (size_t i = 0; i < sizeof SMALL / sizeof SMALL[0]; ++i) {
        proven_u8str_view_t s = proven_u8str_view_from_cstr(SMALL[i]);
        bool same = s.size == w.size;
        for (size_t k = 0; same && k < w.size; ++k) same = (char)rubraview_ascii_tolower(w.ptr[k]) == (char)s.ptr[k];
        if (same) return true;
    }
    return false;
}

#define WORDS_MAX 4
/* The first words of the action's sentence that say what it does */
static size_t telling_words(proven_u8str_view_t action, proven_u8str_view_t *out) {
    const char *said = rubraview_action_words(action);
    if (!said) return 0;
    proven_u8str_view_t t = proven_u8str_view_from_cstr(said);
    size_t n = 0;
    for (size_t i = 0; i < t.size && n < WORDS_MAX;) {
        if (!is_letter(t.ptr[i])) { i++; continue; }
        size_t from = i;
        while (i < t.size && is_letter(t.ptr[i])) i++;
        proven_u8str_view_t w = proven_u8str_view_slice(t, from, i - from);
        if (!small_word(w)) out[n++] = w;
    }
    return n;
}

static rubraview_key_combo_t letter_key(uint8_t c, bool shift) {
    int at = rubraview_ascii_tolower(c) - 'a';
    return (rubraview_key_combo_t){ .modifiers = shift ? RUBRAVIEW_MOD_SHIFT : RUBRAVIEW_MOD_NONE, .key_name = proven_u8str_view_from_cstr(LETTERS[at]) };
}

/* RFC-0013 §4.5, twice */
static int32_t key_cost(rubraview_key_combo_t key) {
    size_t strokes = rubraview_key_combo_strokes(key);
    if (strokes == 2) return 4;
    if (strokes >= 3) return 6;
    bool plain = key.key_name.size == 1;
    if (key.modifiers == RUBRAVIEW_MOD_NONE) return plain ? 2 : 8;
    if (key.modifiers == RUBRAVIEW_MOD_SHIFT) return plain ? 3 : 8;
    return key.modifiers == RUBRAVIEW_MOD_CTRL || key.modifiers == RUBRAVIEW_MOD_ALT ? 6 : 10;
}

static bool on_toolbar(proven_u8str_view_t action) {
    const rubraview_boxes_doc_t *doc = rubraview_boxes_document();
    for (size_t i = 0; doc && i < doc->tile_count; ++i) if (proven_u8str_view_eq(doc->tiles[i].action, action)) return true;
    return false;
}

/* What at least half of the keys right under `path` are for, as the menu sorts actions; -1 for none */
static int group_category(const rubraview_keymap_t *keymap, rubraview_key_combo_t path) {
    int count[RUBRAVIEW_MENUCAT_COUNT] = {0}, all = 0;
    size_t depth = rubraview_key_combo_strokes(path);
    for (size_t i = 0; i < keymap->count; ++i)
        for (size_t c = 0; c < keymap->bindings[i].combo_count; ++c)
            if (rubraview_key_combo_strokes(keymap->bindings[i].combos[c]) == depth + 1 && rubraview_key_combo_starts(keymap->bindings[i].combos[c], path)) {
                int kind = rubraview_menu_category_known(keymap->bindings[i].action);
                all++;
                if (kind >= 0) count[kind]++;
            }
    int best = -1;
    for (int k = 0; k < RUBRAVIEW_MENUCAT_COUNT; ++k) if (count[k] > (best < 0 ? 0 : count[best])) best = k;
    return best >= 0 && count[best] * 2 >= all ? best : -1;
}

/* R463.3: whether the group `path` is there already on every screen that asks `context`: Sound, a film's and a song's,
   is no place for a key that would open it over a picture */
static bool group_there(const rubraview_keymap_t *keymap, rubraview_key_combo_t path, proven_u8str_view_t context) {
    for (int mode = 0; mode <= RUBRAVIEW_KEY_MODE_COUNT; ++mode) {   /* the last: the open-file screen */
        proven_u8str_view_t chain[16];
        ctx_set_t screen = {0};
        size_t links = mode < RUBRAVIEW_KEY_MODE_COUNT ? rubraview_keymap_mode_chain((rubraview_key_mode_t)mode, false, chain, 16)
                                                       : rubraview_keymap_picker_chain(chain, 16);
        ctx_add_chain(&screen, context, chain, links);
        if (screen.n == 0) continue;   /* this screen never asks it */
        bool there = false;
        for (size_t i = 0; i < keymap->count && !there; ++i)
            for (size_t c = 0; c < keymap->bindings[i].combo_count && !there; ++c)
                there = rubraview_key_combo_starts(keymap->bindings[i].combos[c], path) && ctx_in(&screen, keymap->bindings[i].context);
        if (!there) return false;
    }
    return true;
}

static bool better(const rubraview_keysuggestion_t *a, const rubraview_keysuggestion_t *b) {
    if (a->score != b->score) return a->score > b->score;
    size_t sa = rubraview_key_combo_strokes(a->key), sb = rubraview_key_combo_strokes(b->key);
    if (sa != sb) return sa < sb;
    for (size_t i = 0; i < sa; ++i) {
        rubraview_key_stroke_t x = rubraview_key_combo_stroke(a->key, i), y = rubraview_key_combo_stroke(b->key, i);
        int by = rubraview_key_combo_order((rubraview_key_combo_t){ .modifiers = x.modifiers, .key_name = x.key_name },
                                           (rubraview_key_combo_t){ .modifiers = y.modifiers, .key_name = y.key_name }, RUBRAVIEW_KEY_ORDER_ALPHABET);
        if (by != 0) return by < 0;
    }
    return false;
}

typedef struct offer_ctx {
    const rubraview_keymap_t *keymap;
    proven_u8str_view_t context, action;
    ctx_set_t with;
    proven_u8str_view_t words[WORDS_MAX];
    size_t word_count;
    int32_t extra;                          /* on the Toolbar */
    rubraview_keysuggestion_t *out;
    size_t n, cap;
} offer_ctx_t;

/* One key looked at once: all it has going for it, and into the list when it is free */
static void offer(offer_ctx_t *o, rubraview_key_combo_t key, bool grouped) {
    for (size_t i = 0; i < o->n; ++i) if (rubraview_key_combo_equal(o->out[i].key, key)) return;
    rubraview_keysuggestion_t s = { .key = key, .score = o->extra - key_cost(key) };
    size_t strokes = rubraview_key_combo_strokes(key);
    rubraview_key_stroke_t last = rubraview_key_combo_stroke(key, strokes - 1);
    for (size_t i = 0; i < sizeof CUSTOMS / sizeof CUSTOMS[0]; ++i) {
        rubraview_key_combo_t k = { .modifiers = CUSTOMS[i].mods, .key_name = proven_u8str_view_from_cstr(CUSTOMS[i].key) };
        if (!proven_u8str_view_eq(o->action, proven_u8str_view_from_cstr(CUSTOMS[i].action)) || !rubraview_key_combo_equal(k, key)) continue;
        s.why |= RUBRAVIEW_KEYWHY_CUSTOM; s.custom = CUSTOMS[i].whose; s.score += 10;
        break;
    }
    if (last.key_name.size == 1 && (last.modifiers & ~(uint32_t)RUBRAVIEW_MOD_SHIFT) == 0)
        for (size_t w = 0; w < o->word_count; ++w) {
            if (rubraview_ascii_tolower(o->words[w].ptr[0]) != rubraview_ascii_tolower(last.key_name.ptr[0])) continue;
            s.why |= w == 0 ? RUBRAVIEW_KEYWHY_FIRST : RUBRAVIEW_KEYWHY_LETTER;
            s.word = o->words[w];
            s.score += w == 0 ? 8 : 4;
            break;
        }
    for (size_t i = 0; i < o->keymap->count && !(s.why & RUBRAVIEW_KEYWHY_ELSEWHERE); ++i) {
        const rubraview_key_binding_t *b = &o->keymap->bindings[i];
        if (!proven_u8str_view_eq(b->action, o->action) || proven_u8str_view_eq(b->context, o->context)) continue;
        for (size_t c = 0; c < b->combo_count; ++c)
            if (rubraview_key_combo_equal(b->combos[c], key)) {
                s.why |= RUBRAVIEW_KEYWHY_ELSEWHERE; s.elsewhere = b->context; s.score += 8;
                break;
            }
    }
    if (s.why == 0) return;   /* nothing to remember it by */
    if (grouped) { s.why |= RUBRAVIEW_KEYWHY_GROUP; s.score += 6; }
    if (!key_free(o->keymap, &o->with, o->context, key)) return;
    size_t at = o->n;
    while (at > 0 && better(&s, &o->out[at - 1])) at--;
    if (at >= o->cap) return;
    if (o->n < o->cap) o->n++;
    for (size_t i = o->n - 1; i > at; --i) o->out[i] = o->out[i - 1];
    o->out[at] = s;
}

/* Each word's letter after `path` (alone, and with Shift) */
static void offer_letters(offer_ctx_t *o, rubraview_key_combo_t path, bool grouped) {
    for (size_t w = 0; w < o->word_count; ++w)
        for (int shift = 0; shift < 2; ++shift) {
            rubraview_key_combo_t leaf = letter_key(o->words[w].ptr[0], shift == 1);
            offer(o, grouped ? rubraview_key_combo_append(path, (rubraview_key_stroke_t){ .modifiers = leaf.modifiers, .key_name = leaf.key_name }) : leaf, grouped);
        }
}

size_t rubraview_keysuggest(const rubraview_keymap_t *keymap, proven_u8str_view_t context, proven_u8str_view_t action,
                            rubraview_keysuggestion_t *out, size_t cap) {
    if (!keymap || !out || cap == 0 || action.size == 0) return 0;
    offer_ctx_t o = { .keymap = keymap, .context = context, .action = action, .with = ctx_together(context), .out = out, .cap = cap,
                      .extra = on_toolbar(action) ? 4 : 0 };
    o.word_count = telling_words(action, o.words);
    for (size_t i = 0; i < sizeof CUSTOMS / sizeof CUSTOMS[0]; ++i)
        if (proven_u8str_view_eq(action, proven_u8str_view_from_cstr(CUSTOMS[i].action)))
            offer(&o, (rubraview_key_combo_t){ .modifiers = CUSTOMS[i].mods, .key_name = proven_u8str_view_from_cstr(CUSTOMS[i].key) }, false);
    for (size_t i = 0; i < keymap->count; ++i)   /* its keys on another screen, a group's too */
        if (proven_u8str_view_eq(keymap->bindings[i].action, action) && !proven_u8str_view_eq(keymap->bindings[i].context, context))
            for (size_t c = 0; c < keymap->bindings[i].combo_count; ++c) offer(&o, keymap->bindings[i].combos[c], false);
    offer_letters(&o, (rubraview_key_combo_t){0}, false);
    int kind = rubraview_menu_category_known(action);
    for (size_t g = 0; kind >= 0 && g < keymap->group_count; ++g)
        if (rubraview_key_combo_strokes(keymap->groups[g].path) < RUBRAVIEW_KEY_STROKES_MAX && group_category(keymap, keymap->groups[g].path) == kind &&
            group_there(keymap, keymap->groups[g].path, context))
            offer_letters(&o, keymap->groups[g].path, true);
    return o.n;
}

/* ---- every action of a screen without a key ---- */

static bool has_key(const rubraview_keymap_t *keymap, const ctx_set_t *with, proven_u8str_view_t action) {
    for (size_t i = 0; i < keymap->count; ++i)
        if (keymap->bindings[i].combo_count > 0 && proven_u8str_view_eq(keymap->bindings[i].action, action) && ctx_in(with, keymap->bindings[i].context)) return true;
    return false;
}

static size_t fill_add(const rubraview_keymap_t *keymap, const ctx_set_t *chain, proven_u8str_view_t context, proven_u8str_view_t action,
                       rubraview_keyfill_row_t *out, size_t n, size_t cap) {
    if (n >= cap || !ctx_in(chain, context) || has_key(keymap, chain, action)) return n;
    for (size_t i = 0; i < n; ++i) if (proven_u8str_view_eq(out[i].action, action)) return n;
    out[n] = (rubraview_keyfill_row_t){ .context = context, .action = action };
    return n + 1;
}

size_t rubraview_keysuggest_fill(proven_arena_t *scratch, const rubraview_keymap_t *keymap, rubraview_keyscreen_t screen,
                                 rubraview_keyfill_row_t *out, size_t cap) {
    if (!scratch || !keymap || !out || cap == 0) return 0;
    ctx_set_t chain = {0};
    rubraview_keyseq_allow_fn allow = NULL;
    proven_u8str_view_t links[16];
    size_t link_count = rubraview_keyscreen_chain(screen, links, 16, &allow);
    for (size_t i = 0; i < link_count; ++i) chain.of[chain.n++] = links[i];
    size_t n = 0;
    for (size_t i = 0; i < sizeof KEYLESS / sizeof KEYLESS[0]; ++i) {
        proven_u8str_view_t c = proven_u8str_view_from_cstr(KEYLESS[i].context), a = proven_u8str_view_from_cstr(KEYLESS[i].action);
        if (!allow || allow(c, a, NULL)) n = fill_add(keymap, &chain, c, a, out, n, cap);
    }
    for (size_t i = 0; i < keymap->count; ++i) {   /* one the reader took every key off */
        const rubraview_key_binding_t *b = &keymap->bindings[i];
        if (b->combo_count == 0 && (!allow || allow(b->context, b->action, NULL))) n = fill_add(keymap, &chain, b->context, b->action, out, n, cap);
    }
    rubraview_keymap_t with = rubraview_keymap_copy(scratch, keymap);
    if (with.count != keymap->count) return n;
    for (size_t i = 0; i < n; ++i) out[i].found = rubraview_keysuggest(&with, out[i].context, out[i].action, &out[i].key, 1) > 0;
    for (size_t done = 0; done < n; ++done) {
        size_t best = n;
        for (size_t i = done; i < n; ++i) if (out[i].found && (best == n || out[i].key.score > out[best].key.score)) best = i;
        if (best == n) break;
        rubraview_keyfill_row_t row = out[best];
        for (size_t i = best; i > done; --i) out[i] = out[i - 1];
        out[done] = row;
        if (rubraview_keysuggest_take(scratch, &with, row.context, row.action, row.key.key, NULL) != RUBRAVIEW_BIND_ADDED) { out[done].found = false; continue; }
        for (size_t i = done + 1; i < n; ++i) {   /* those that wanted the key just given look again */
            if (!out[i].found) continue;
            ctx_set_t together = ctx_together(out[i].context);
            if (!key_free(&with, &together, out[i].context, out[i].key.key))
                out[i].found = rubraview_keysuggest(&with, out[i].context, out[i].action, &out[i].key, 1) > 0;
        }
    }
    return n;
}

rubraview_bind_result_t rubraview_keysuggest_take(proven_arena_t *arena, rubraview_keymap_t *keymap, proven_u8str_view_t context,
                                                  proven_u8str_view_t action, rubraview_key_combo_t key,
                                                  const rubraview_key_binding_t **holder) {
    if (holder) *holder = NULL;
    if (!arena || !keymap || action.size == 0) return RUBRAVIEW_BIND_FAILED;
    rubraview_keymap_t before = *keymap;
    size_t at = keymap->count;
    for (size_t i = 0; i < keymap->count && at == keymap->count; ++i)
        if (proven_u8str_view_eq(keymap->bindings[i].context, context) && proven_u8str_view_eq(keymap->bindings[i].action, action)) at = i;
    if (at == keymap->count) {
        proven_result_mem_mut_t more = rubraview_arena_alloc_array(arena, keymap->count + 1, sizeof(rubraview_key_binding_t));
        if (!proven_is_ok(more.err)) return RUBRAVIEW_BIND_FAILED;
        rubraview_key_binding_t *all = (rubraview_key_binding_t *)(void *)more.value.ptr;
        if (keymap->count > 0) proven_sys_mem_copy(all, keymap->bindings, keymap->count * sizeof(rubraview_key_binding_t));
        all[keymap->count] = (rubraview_key_binding_t){ .context = context, .action = action };
        keymap->bindings = all;
        keymap->count++;
    }
    const rubraview_key_binding_t *in_way = NULL;
    rubraview_bind_result_t got = rubraview_keymap_bind(arena, keymap, at, key, &in_way);
    if (got == RUBRAVIEW_BIND_ADDED) return got;
    size_t way = in_way ? (size_t)(in_way - keymap->bindings) : before.count;
    *keymap = before;
    if (holder && way < before.count) *holder = &keymap->bindings[way];
    return got;
}
