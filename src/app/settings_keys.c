/*
 * RV-310 (an outside review, 2026-11-19) and RV-311: Settings › Keys — the table by function and by key, the keys by
 * keyboard row, the keyboard drawn with its dots — taken out of settingswin.c as they were.
 */
#include "app.h"
#include "rubraview/keyboard.h"
#include "settingslook.h"
#include "settings_keys.h"
#include "rubraview/keysuggest.h"
#include "rubraview/keyview.h"
#include "rubraview/utf8.h"

/* RV-184: the Keys table, by function (headings and bindings) or by key */
bool g_keys_by_key;
bool g_keys_by_row;                       /* RV-303 (RFC-0010 §4.8): a keyboard row's heading, then what each of its keys does on one screen */
rubraview_keyrow_entry_t g_key_rows[KEY_ROWS_MAX];
bool g_keys_layout;                       /* RV-217: the keyboard drawn, a dot a kind of binding on each key */
int32_t g_keys_dot_hover = -1;   /* RV-252: the circle the pointer rests on, drawn lit */
static rubraview_keyfn_row_t g_key_fn[KEY_ROWS_MAX];   /* by function: a heading, or a binding and one of its keys (RV-388) */
static key_combo_row_t g_key_combo[KEY_ROWS_MAX];  /* by key: every key of every binding, sorted (RV-193) */
size_t g_key_row_count;
int32_t g_keys_tip_hover = -1;   /* RV-383: the key or circle the pointer rests on, for the tip */
int32_t g_keys_layout_rows = 33;

int g_keys_more;   /* R434: a view of the keys window to read (KEYS_MORE_*), over the four above */

/* RV-303, R434: the screen the keys are shown for — everywhere (the common keys alone), a picture, a film, music, a
   text, the browser (keys.row_screen's stored values, rubraview_keyscreen_t's order) */
static rubraview_keyscreen_t keys_screen(app_state_t *app) {
    double at = rubraview_settings_get(&app->settings, PROVEN_LIT("keys"), PROVEN_LIT("row_screen"));
    return at >= 0.0 && at < (double)RUBRAVIEW_KEYSCREEN_COUNT ? (rubraview_keyscreen_t)(int)at : RUBRAVIEW_KEYSCREEN_PICTURE;
}

static const char *const SCREEN_CONTEXT[RUBRAVIEW_KEYSCREEN_COUNT] = { "", "image", "video", "audio", "text", "browser" };

/* A context's name, as the headings by function call it */
static const char *keys_context_words(proven_u8str_view_t context) {
    const rubraview_key_context_info_t *info = rubraview_keymap_context_info(context);
    return info ? rubraview_tr(info->heading) : T("other");
}

static const char *keys_row_screen_words(app_state_t *app) {
    return keys_context_words(proven_u8str_view_from_cstr(SCREEN_CONTEXT[keys_screen(app)]));
}

/* The rows of the screen chosen, by keyboard row (rubraview_keymap_rows on its chain) */
static size_t keys_screen_rows(app_state_t *app) {
    proven_u8str_view_t chain[8];
    rubraview_keyseq_allow_fn allow = NULL;
    size_t links = rubraview_keyscreen_chain(keys_screen(app), chain, 8, &allow);
    return rubraview_keymap_rows_chain(&app->keymap, chain, links, allow, g_key_rows, KEY_ROWS_MAX);
}

/* ---- R434 (RFC-0013 §6.2): the views to read — what acts on the screen, the screens compared, the tree, the
   other windows' keys ---- */
static rubraview_keyview_entry_t g_kv_effective[KEY_ROWS_MAX];
static rubraview_keycompare_row_t g_kv_compare[KEY_ROWS_MAX];
static rubraview_keytree_row_t g_kv_tree[512];
typedef struct { bool head; size_t window; const char *text; size_t len; } kv_window_row_t;
static kv_window_row_t g_kv_windows[96];

/* ---- R461 (RFC-0013 §7): keys that suit an action, and the actions of the screen without one ---- */
#define KEYS_SUGGEST_MAX 5
#define KEYS_FILL_MAX 128
static struct { proven_u8str_view_t context, action; } g_suggest_for;   /* the row the focus was last on */
static rubraview_keysuggestion_t g_suggest[KEYS_SUGGEST_MAX];
static rubraview_keyfill_row_t g_fill[KEYS_FILL_MAX];
static bool g_fill_tick[KEYS_FILL_MAX];
static size_t g_fill_count;
static rubraview_keyscreen_t g_fill_screen;

static size_t keys_fill_refresh(app_state_t *app) {
    static rubraview_keyfill_row_t was[KEYS_FILL_MAX];
    static bool ticked[KEYS_FILL_MAX];
    size_t had = g_fill_screen == keys_screen(app) ? g_fill_count : 0;
    proven_sys_mem_copy(was, g_fill, sizeof was);
    proven_sys_mem_copy(ticked, g_fill_tick, sizeof ticked);
    g_fill_screen = keys_screen(app);
    rubraview_scratch_t sc;
    proven_arena_t *sa = scratch_begin(app, &sc, 4u << 20);
    g_fill_count = sa ? rubraview_keysuggest_fill(sa, &app->keymap, g_fill_screen, g_fill, KEYS_FILL_MAX) : 0;
    scratch_end(app, &sc);
    for (size_t i = 0; i < g_fill_count; ++i) {   /* a tick stays while its line offers the same key */
        g_fill_tick[i] = false;
        for (size_t k = 0; k < had && g_fill[i].found; ++k)
            if (ticked[k] && proven_u8str_view_eq(was[k].action, g_fill[i].action) && rubraview_key_combo_equal(was[k].key.key, g_fill[i].key.key)) g_fill_tick[i] = true;
    }
    return g_fill_count;
}

/* Why a key suits: "the first letter of Rotate; as in VLC" */
static void keys_why(const rubraview_keysuggestion_t *s, char *out, size_t cap) {
    size_t n = 0;
    out[0] = '\0';
    for (uint32_t why = RUBRAVIEW_KEYWHY_CUSTOM; why <= RUBRAVIEW_KEYWHY_GROUP && n + 1 < cap; why <<= 1) {
        if (!(s->why & why)) continue;
        if (n > 0) n += (size_t)rubraview_fmt_cut(out + n, cap - n, "; ");
        if (n + 1 >= cap) break;
        int m = why == RUBRAVIEW_KEYWHY_CUSTOM ? rubraview_fmt_cut(out + n, cap - n, T("as in {}"), PROVEN_ARG(s->custom))
              : why == RUBRAVIEW_KEYWHY_FIRST || why == RUBRAVIEW_KEYWHY_LETTER ? rubraview_fmt_cut(out + n, cap - n, T("the first letter of {}"), PROVEN_ARG(s->word))
              : why == RUBRAVIEW_KEYWHY_ELSEWHERE ? rubraview_fmt_cut(out + n, cap - n, T("its key in: {}"), PROVEN_ARG(keys_context_words(s->elsewhere)))
              : rubraview_fmt_cut(out + n, cap - n, "{}", PROVEN_ARG(T("in the group of its kind")));
        if (m > 0) n += (size_t)m;
    }
}

static const char *keys_words(proven_u8str_view_t action, char *buffer, size_t cap) {
    const char *words = rubraview_action_words(action);
    if (words) return rubraview_tr(words);
    rubraview_fmt(buffer, cap, "{}", PROVEN_ARG(action));
    return buffer;
}

void keys_suggest_note(app_state_t *app) {
    int32_t row = rubraview_settings_view_focused_table_row(&app->sw->view);
    if (row < 1 || (size_t)row > g_key_row_count) return;
    if (g_keys_more == KEYS_MORE_FILL) {
        if (row < 2 || (size_t)row - 1 > g_fill_count) return;
        g_suggest_for.context = g_fill[row - 2].context;
        g_suggest_for.action = g_fill[row - 2].action;
        return;
    }
    int32_t at = keymap_row_binding(row);
    if (at < 0 || (size_t)at >= app->keymap.count) return;
    g_suggest_for.context = app->keymap.bindings[at].context;
    g_suggest_for.action = app->keymap.bindings[at].action;
}

static void keys_view_open(app_state_t *app, int view) {
    g_keys_more = view;
    g_keys_layout = g_keys_by_key = g_keys_by_row = false;
    app->key_capture = 0;
    keymap_table_refresh(app);
}

/* The focus on the table's row, the table's heading at the page's top */
static void keys_table_top(app_state_t *app, int32_t row) {
    rubraview_settings_view_t *v = &app->sw->view;
    rubraview_settings_view_focus_table_row(v, PROVEN_LIT("keymap"), row);
    if (rubraview_settings_view_focused_table_row(v) == row) (void)rubraview_settings_view_scroll(v, v->lines[v->focus_line].row - v->scroll);
}

/* An action's words at most `cells` wide, so what is said after them is seen */
static const char *keys_words_short(const char *words, int32_t cells, char *out, size_t cap) {
    proven_u8str_view_t all = proven_u8str_view_from_cstr(words);
    if (rubraview_settings_text_cells(all) <= cells) return words;
    size_t end = 0;
    for (size_t at = 0; at < all.size;) {
        size_t used = 0;
        (void)rubraview_utf8_decode(rubraview_mem_view(all.ptr + at, all.size - at), &used);
        if (used == 0 || at + used + 4 > cap || rubraview_settings_text_cells(rubraview_bytes_view((const char *)all.ptr, (int)(at + used))) > cells - 3) break;
        at += used;
        end = at;
    }
    rubraview_fmt(out, cap, "{}...", PROVEN_ARG(rubraview_bytes_view((const char *)all.ptr, (int)end)));
    return out;
}

void keys_suggest_show(app_state_t *app, char *text, size_t cap) {
    char words[160];
    if (g_keys_more == KEYS_MORE_SUGGEST) {
        keys_view_open(app, KEYS_MORE_NONE);
        rubraview_fmt(text, cap, "{}", PROVEN_ARG(T("the keys by function, a context at a time")));
        return;
    }
    if (g_suggest_for.action.size == 0) {
        rubraview_fmt(text, cap, "{}", PROVEN_ARG(T("choose an action's row in the table first (by function, or among the actions without a key)")));
        return;
    }
    keys_view_open(app, KEYS_MORE_SUGGEST);
    keys_table_top(app, 1);
    if (g_key_row_count > 0) rubraview_fmt(text, cap, T("free keys for: {}  (Enter puts one in)"), PROVEN_ARG(keys_words(g_suggest_for.action, words, sizeof words)));
    else rubraview_fmt(text, cap, T("no free key suits: {}"), PROVEN_ARG(keys_words(g_suggest_for.action, words, sizeof words)));
}

static size_t keys_fill_ticks(void) {
    size_t n = 0;
    for (size_t i = 0; i < g_fill_count; ++i) if (g_fill_tick[i]) n++;
    return n;
}

static size_t keys_fill_free(void) {
    size_t n = 0;
    for (size_t i = 0; i < g_fill_count; ++i) if (g_fill[i].found) n++;
    return n;
}

void keys_fill_show(app_state_t *app, char *text, size_t cap) {
    bool close = g_keys_more == KEYS_MORE_FILL;
    if (!close) g_fill_count = 0;   /* no tick as it opens */
    keys_view_open(app, close ? KEYS_MORE_NONE : KEYS_MORE_FILL);
    if (close) { rubraview_fmt(text, cap, "{}", PROVEN_ARG(T("the keys by function, a context at a time"))); return; }
    keys_table_top(app, g_fill_count > 0 ? 2 : 1);
    rubraview_fmt(text, cap, T("{} actions without a key; a key suits {} of them. Enter ticks one"), PROVEN_ARG((int64_t)g_fill_count), PROVEN_ARG((int64_t)keys_fill_free()));
}

void keys_fill_take(app_state_t *app, char *text, size_t cap) {
    size_t put = 0, ticks = 0;
    if (g_keys_more == KEYS_MORE_FILL)
        for (size_t i = 0; i < g_fill_count; ++i) {
            if (!g_fill_tick[i] || !g_fill[i].found) continue;
            ticks++;
            if (rubraview_keysuggest_take(app->arena, &app->keymap, g_fill[i].context, g_fill[i].action, g_fill[i].key.key, NULL) == RUBRAVIEW_BIND_ADDED) put++;
        }
    if (ticks == 0) { rubraview_fmt(text, cap, "{}", PROVEN_ARG(T("nothing ticked: Show the actions without a key, then Enter on a line ticks it"))); return; }
    keymap_table_refresh(app);
    rubraview_fmt(text, cap, T("{} keys put in (Ctrl+Z takes them all back)"), PROVEN_ARG((int64_t)put));
}

static const char *action_words_of(const rubraview_key_binding_t *b, char *buffer, size_t cap) {
    const char *words = rubraview_action_words(b->action);
    if (words) return rubraview_tr(words);
    rubraview_fmt(buffer, cap, "{}", PROVEN_ARG(b->action));
    return buffer;
}

static size_t keys_more_refresh(app_state_t *app) {
    rubraview_key_order_t order = rubraview_settings_get(&app->settings, PROVEN_LIT("keys"), PROVEN_LIT("key_order")) > 0.5
                                      ? RUBRAVIEW_KEY_ORDER_ALPHABET : RUBRAVIEW_KEY_ORDER_KEYBOARD;
    switch (g_keys_more) {
        case KEYS_MORE_EFFECTIVE: return rubraview_keyview_effective(&app->keymap, keys_screen(app), order, g_kv_effective, KEY_ROWS_MAX);
        case KEYS_MORE_COMPARE: {
            bool differing = rubraview_settings_get(&app->settings, PROVEN_LIT("keys"), PROVEN_LIT("compare_show")) > 0.5;
            return rubraview_keyview_compare(&app->keymap, order, differing, g_kv_compare, KEY_ROWS_MAX);
        }
        case KEYS_MORE_TREE: return rubraview_keyview_tree(&app->keymap, keys_screen(app), g_kv_tree, 512);
        case KEYS_MORE_WINDOWS: {
            size_t count = 0, n = 0;
            const rubraview_window_keys_t *w = rubraview_keyview_window_keys(&count);
            for (size_t i = 0; i < count && n < 96; ++i) {
                g_kv_windows[n++] = (kv_window_row_t){ .head = true, .window = i };
                /* a window's keys a clause a row, at its ";" (or the full-width one) */
                const char *t = rubraview_tr(w[i].keys);
                while (*t && n < 96) {
                    while (*t == ' ') t++;
                    const char *end = t, *next = NULL;
                    for (; *end; ++end) {
                        if (*end == ';') { next = end + 1; break; }
                        if ((unsigned char)end[0] == 0xEF && (unsigned char)end[1] == 0xBC && (unsigned char)end[2] == 0x9B) { next = end + 3; break; }   /* ； */
                    }
                    if (end > t) g_kv_windows[n++] = (kv_window_row_t){ .window = i, .text = t, .len = (size_t)(end - t) };
                    t = next ? next : end;
                }
            }
            return n;
        }
        case KEYS_MORE_SUGGEST: return rubraview_keysuggest(&app->keymap, g_suggest_for.context, g_suggest_for.action, g_suggest, KEYS_SUGGEST_MAX);
        case KEYS_MORE_FILL: return keys_fill_refresh(app) + 1;   /* its first row puts the ticked in */
        default: return 0;
    }
}

static size_t keys_more_row(app_state_t *app, size_t index, char *buffer, size_t capacity) {
    int n = 0;
    char one[64], words[160];
    rubraview_keyscreen_t screen = keys_screen(app);
    if (index == 0) {
        switch (g_keys_more) {
            case KEYS_MORE_EFFECTIVE:
                n = rubraview_fmt(buffer, capacity, T("on {}: every key it asks and where it comes from  (Enter: everywhere or this screen alone, Delete: off)"),
                                  PROVEN_ARG(keys_row_screen_words(app)));
                break;
            case KEYS_MORE_COMPARE: {
                n = rubraview_fmt(buffer, capacity, "{:<14} {:<2}", PROVEN_ARG(T("key")), PROVEN_ARG(""));
                for (size_t c = 0; c < RUBRAVIEW_KEYCOMPARE_SCREENS && n > 0 && (size_t)n < capacity; ++c) {
                    const char *head = keys_context_words(proven_u8str_view_from_cstr(SCREEN_CONTEXT[rubraview_keycompare_screen(c)]));
                    int32_t pad = 20 - rubraview_settings_text_cells(proven_u8str_view_from_cstr(head));
                    n += rubraview_fmt_cut(buffer + n, capacity - (size_t)n, "{}{}", PROVEN_ARG(head), PROVEN_ARG(rubraview_spaces(pad > 1 ? (int)pad : 1)));
                }
                if (n > 0 && (size_t)n < capacity)
                    n += rubraview_fmt_cut(buffer + n, capacity - (size_t)n, "{}", PROVEN_ARG(T("(= the same everywhere, ~ the same where it acts, ! different)")));
                break;
            }
            case KEYS_MORE_TREE:
                n = rubraview_fmt(buffer, capacity, T("the groups on {}: each group, its keys and groups under it, then its free letters"),
                                  PROVEN_ARG(keys_row_screen_words(app)));
                break;
            case KEYS_MORE_WINDOWS: n = rubraview_fmt(buffer, capacity, "{}", PROVEN_ARG(T("the other windows' own keys: shown here, not changed"))); break;
            case KEYS_MORE_SUGGEST:
                n = rubraview_fmt(buffer, capacity, g_key_row_count > 0 ? T("free keys for: {}  (Enter puts one in)") : T("no free key suits: {}"),
                                  PROVEN_ARG(keys_words(g_suggest_for.action, words, sizeof words)));
                break;
            case KEYS_MORE_FILL:
                n = rubraview_fmt(buffer, capacity, T("on {}: the actions without a key, and one that suits  (Enter: tick, then Put in the ticked keys)"),
                                  PROVEN_ARG(keys_row_screen_words(app)));
                break;
            default: break;
        }
        return n > 0 ? (size_t)n < capacity ? (size_t)n : capacity - 1 : 0;
    }
    if (index > g_key_row_count) return 0;
    switch (g_keys_more) {
        case KEYS_MORE_EFFECTIVE: {
            const rubraview_keyview_entry_t *e = &g_kv_effective[index - 1];
            const rubraview_key_binding_t *b = &app->keymap.bindings[e->binding];
            proven_u8str_view_t named = rubraview_key_combo_format(one, sizeof(one), b->combos[e->combo]);
            int32_t pad = 18 - (int32_t)named.size;
            const char *badge = e->link == 0 && screen != RUBRAVIEW_KEYSCREEN_EVERYWHERE ? T("this screen") : keys_context_words(b->context);
            n = rubraview_fmt(buffer, capacity, "  {}{} {}  [{}]", PROVEN_ARG(named), PROVEN_ARG(rubraview_spaces(pad > 0 ? (int)pad : 0)),
                              PROVEN_ARG(action_words_of(b, words, sizeof words)), PROVEN_ARG(badge));
            if (n > 0 && (size_t)n < capacity && e->shadow >= 0)
                n += rubraview_fmt_cut(buffer + n, capacity - (size_t)n, T("  x never acts here: {} does"),
                                   PROVEN_ARG(action_words_of(&app->keymap.bindings[e->shadow], words, sizeof words)));
            break;
        }
        case KEYS_MORE_COMPARE: {
            const rubraview_keycompare_row_t *r = &g_kv_compare[index - 1];
            static const char MARK[] = { '=', '~', '!' };
            proven_u8str_view_t named = rubraview_key_combo_format(one, sizeof(one), r->key);
            int32_t pad = 14 - (int32_t)named.size;
            n = rubraview_fmt(buffer, capacity, "{}{} {}  ", PROVEN_ARG(named), PROVEN_ARG(rubraview_spaces(pad > 0 ? (int)pad : 0)),
                              PROVEN_ARG(rubraview_bytes_view(&MARK[r->kind], 1)));
            for (size_t c = 0; c < RUBRAVIEW_KEYCOMPARE_SCREENS && n > 0 && (size_t)n < capacity; ++c) {
                proven_u8str_view_t act = r->binding[c] >= 0 ? app->keymap.bindings[r->binding[c]].action : PROVEN_LIT("-");
                if (act.size > 19) act.size = 19;
                n += rubraview_fmt_cut(buffer + n, capacity - (size_t)n, "{}{}", PROVEN_ARG(act), PROVEN_ARG(rubraview_spaces(20 - (int)act.size)));
            }
            break;
        }
        case KEYS_MORE_TREE: {
            const rubraview_keytree_row_t *t = &g_kv_tree[index - 1];
            proven_u8str_view_t indent = rubraview_spaces(2 + 4 * (int)t->depth);
            if (t->kind == RUBRAVIEW_KEYTREE_GROUP) {
                proven_u8str_view_t named = rubraview_key_combo_format(one, sizeof(one), t->path);
                n = rubraview_fmt(buffer, capacity, "{}{} >  {}", PROVEN_ARG(indent), PROVEN_ARG(named),
                                  PROVEN_ARG(t->label.size ? rubraview_tr_u8(t->label) : TU8("(a group without a name)")));
            } else if (t->kind == RUBRAVIEW_KEYTREE_LEAF) {
                proven_u8str_view_t named = rubraview_key_combo_format(one, sizeof(one), t->path);
                int32_t pad = 14 - (int32_t)named.size;
                n = rubraview_fmt(buffer, capacity, "{}{}{} {}", PROVEN_ARG(indent), PROVEN_ARG(named), PROVEN_ARG(rubraview_spaces(pad > 0 ? (int)pad : 0)),
                                  PROVEN_ARG(action_words_of(&app->keymap.bindings[t->binding], words, sizeof words)));
                if (n > 0 && t->repeat && (size_t)n < capacity) n += rubraview_fmt_cut(buffer + n, capacity - (size_t)n, "{}", PROVEN_ARG(T("  (stays open: press again)")));
            } else {
                n = rubraview_fmt(buffer, capacity, T("{}free: {}"), PROVEN_ARG(indent), PROVEN_ARG(t->free));
            }
            break;
        }
        case KEYS_MORE_WINDOWS: {
            const kv_window_row_t *w = &g_kv_windows[index - 1];
            size_t count = 0;
            const rubraview_window_keys_t *all = rubraview_keyview_window_keys(&count);
            n = w->head ? rubraview_fmt(buffer, capacity, "-- {} --", PROVEN_ARG(rubraview_tr(all[w->window].where)))
                        : rubraview_fmt(buffer, capacity, "  {}", PROVEN_ARG(rubraview_bytes_view(w->text, (int)w->len)));
            break;
        }
        case KEYS_MORE_SUGGEST: case KEYS_MORE_FILL: {
            char why[320], brief[256];
            bool fill = g_keys_more == KEYS_MORE_FILL;
            if (fill && index == 1) {
                n = rubraview_fmt(buffer, capacity, "  >>  {} ({})", PROVEN_ARG(T("Put in the ticked keys")), PROVEN_ARG((int64_t)keys_fill_ticks()));
                break;
            }
            size_t at = fill ? index - 2 : index - 1;
            const rubraview_keysuggestion_t *s = fill ? &g_fill[at].key : &g_suggest[at];
            const char *what = fill ? keys_words(g_fill[at].action, words, sizeof words) : NULL;
            if (fill && !g_fill[at].found) {
                n = rubraview_fmt(buffer, capacity, T("  --   no free key suits   {}"), PROVEN_ARG(what));
                break;
            }
            keys_why(s, why, sizeof why);
            proven_u8str_view_t named = rubraview_key_combo_format(one, sizeof(one), s->key);
            proven_u8str_view_t pad = rubraview_spaces(named.size < 14 ? 14 - (int)named.size : 1);
            n = fill ? rubraview_fmt(buffer, capacity, "  {}  {}{}{}  ({})", PROVEN_ARG(g_fill_tick[at] ? "[x]" : "[ ]"), PROVEN_ARG(named),
                                     PROVEN_ARG(pad), PROVEN_ARG(keys_words_short(what, 60, brief, sizeof brief)), PROVEN_ARG(why))
                     : rubraview_fmt(buffer, capacity, "  {}{}{}", PROVEN_ARG(named), PROVEN_ARG(pad), PROVEN_ARG(why));
            break;
        }
        default: break;
    }
    return n > 0 ? (size_t)n < capacity ? (size_t)n : capacity - 1 : 0;
}

/* RV-217 (owner, 2026-10-31): the keyboard over the Keys table's rows; a dot a kind of binding, always in the
   same place on a key: alone red, Shift yellow, Ctrl blue, Alt green, two or more modifiers purple. */
static const uint32_t KEYMARK_COLOR[RUBRAVIEW_KEYMARK_KINDS] = { 0xFFE5484Du, 0xFFF2C230u, 0xFF3E8BF0u, 0xFF3DBE6Au, 0xFFA66BE8u };

/* The Keys table's text: a row of whichever way it is shown (settingswin.c's table rows, for the "keymap" source). */
/* R435 (RFC-0013 §6.2, §6.3): Enter or Delete on a row of what acts on the screen or of the tree. What acts: Enter
   raises a key of this screen's own to everywhere, or lowers one from further down to this screen; Delete takes it
   off. The tree: Enter on a key keeps its group open after it or not, on a group puts its name in "A group's name"
   to change; Delete on a key takes it off. The words said into `text`. */
void keys_more_edit(app_state_t *app, int32_t row, bool clear, char *text, size_t cap) {
    char one[64];
    text[0] = '\0';
    if (row < 1 || (size_t)row > g_key_row_count) return;
    if (g_keys_more == KEYS_MORE_FILL) {   /* R461.2 */
        if (row == 1) { if (!clear) keys_fill_take(app, text, cap); return; }
        const rubraview_keyfill_row_t *f = &g_fill[row - 2];
        if (!f->found) {
            rubraview_fmt(text, cap, "{}", PROVEN_ARG(T("no free key suits this one: Suggest keys looks at it alone; take a key off another action to free one")));
            return;
        }
        g_fill_tick[row - 2] = !clear && !g_fill_tick[row - 2];
        rubraview_fmt(text, cap, T("{} ticked: Put in the ticked keys gives them"), PROVEN_ARG((int64_t)keys_fill_ticks()));
        return;
    }
    if (g_keys_more == KEYS_MORE_SUGGEST) {   /* R461.1 */
        if (clear) return;
        const rubraview_key_binding_t *holder = NULL;
        rubraview_key_combo_t key = g_suggest[row - 1].key;
        proven_u8str_view_t named = rubraview_key_combo_format(one, sizeof(one), key);
        if (rubraview_keysuggest_take(app->arena, &app->keymap, g_suggest_for.context, g_suggest_for.action, key, &holder) == RUBRAVIEW_BIND_ADDED)
            rubraview_fmt(text, cap, T("{} is {}'s key now (Ctrl+Z undoes this)"), PROVEN_ARG(named), PROVEN_ARG(g_suggest_for.action));
        else rubraview_fmt(text, cap, T("not put in: {}"), PROVEN_ARG(named));
        keymap_table_refresh(app);
        return;
    }
    if (g_keys_more == KEYS_MORE_EFFECTIVE) {
        const rubraview_keyview_entry_t *e = &g_kv_effective[row - 1];
        rubraview_key_combo_t key = app->keymap.bindings[e->binding].combos[e->combo];
        proven_u8str_view_t named = rubraview_key_combo_format(one, sizeof(one), key);
        proven_u8str_view_t action = app->keymap.bindings[e->binding].action;
        if (clear) {
            rubraview_keymap_unbind_combo(app->arena, &app->keymap, (size_t)e->binding, key);
            rubraview_fmt(text, cap, T("took {} off {} (Ctrl+Z puts it back)"), PROVEN_ARG(named), PROVEN_ARG(action));
            keymap_table_refresh(app);
            return;
        }
        rubraview_keyscreen_t screen = keys_screen(app);
        if (screen == RUBRAVIEW_KEYSCREEN_EVERYWHERE) {
            rubraview_fmt(text, cap, T("{} is everywhere already: choose a screen to lower it to"), PROVEN_ARG(named));
            return;
        }
        bool raise = e->link == 0;
        proven_u8str_view_t to = raise ? PROVEN_LIT("") : proven_u8str_view_from_cstr(SCREEN_CONTEXT[screen]);
        size_t moved = 0;
        const rubraview_key_binding_t *holder = NULL;
        rubraview_bind_result_t got = rubraview_keyedit_move(app->arena, &app->keymap, (size_t)e->binding, key, to, &moved, &holder);
        if (got == RUBRAVIEW_BIND_ADDED)
            rubraview_fmt(text, cap, raise ? T("{}: {} now acts everywhere (Ctrl+Z undoes this)") : T("{}: {} now acts on this screen only (Ctrl+Z undoes this)"),
                          PROVEN_ARG(action), PROVEN_ARG(named));
        else if (holder)
            rubraview_fmt(text, cap, T("not moved: there {} is {}'s key"), PROVEN_ARG(named), PROVEN_ARG(holder->action));
        else rubraview_fmt(text, cap, T("not moved: {}"), PROVEN_ARG(named));
        keymap_table_refresh(app);
        return;
    }
    if (g_keys_more != KEYS_MORE_TREE) return;
    const rubraview_keytree_row_t *t = &g_kv_tree[row - 1];
    proven_u8str_view_t named = rubraview_key_combo_format(one, sizeof(one), t->path);
    if (t->kind == RUBRAVIEW_KEYTREE_GROUP) {
        char line[160];
        int n = rubraview_fmt_cut(line, sizeof line, "{} = {}", PROVEN_ARG(named), PROVEN_ARG(t->label));
        rubraview_settings_set_text(&app->settings, PROVEN_LIT("keys"), PROVEN_LIT("group_name"),
                                    app_keep(app, rubraview_bytes_view(line, n > 0 ? n : 0)));
        rubraview_fmt(text, cap, T("A group's name now holds {}: change the name after =, then Enter"), PROVEN_ARG(named));
        return;
    }
    if (t->kind == RUBRAVIEW_KEYTREE_FREE) {
        rubraview_fmt(text, cap, T("to give one of these to an action: Show by function, Enter on its row, then {} and the letter"), PROVEN_ARG(named));
        return;
    }
    if (clear) {
        rubraview_keymap_unbind_combo(app->arena, &app->keymap, (size_t)t->binding, t->path);
        rubraview_fmt(text, cap, T("took {} off {} (Ctrl+Z puts it back)"), PROVEN_ARG(named), PROVEN_ARG(app->keymap.bindings[t->binding].action));
        keymap_table_refresh(app);
        return;
    }
    size_t strokes = rubraview_key_combo_strokes(t->path);
    rubraview_key_stroke_t last = rubraview_key_combo_stroke(t->path, strokes - 1);
    rubraview_key_combo_t group = t->path, leaf = { .modifiers = last.modifiers, .key_name = last.key_name };
    group.more = (uint32_t)(strokes - 2);
    bool on = !t->repeat;
    if (rubraview_keyedit_repeat(app->arena, &app->keymap, group, leaf, on))
        rubraview_fmt(text, cap, on ? T("{}: its group stays open after it, to press again") : T("{}: its group closes after it"), PROVEN_ARG(named));
    keymap_table_refresh(app);
}

size_t keys_table_row(app_state_t *app, size_t index, char *buffer, size_t capacity) {
    if (g_keys_more != KEYS_MORE_NONE) return keys_more_row(app, index, buffer, capacity);   /* R434 */
    if (g_keys_layout) {   /* RV-217: the rows are the keyboard's room; drawn by keys_layout_draw */
        int n = 0;
        if (index == 0) n = rubraview_fmt(buffer, capacity, T("the keyboard on {}: what each key does under it (rest on a key or a dot: all of it)"),
                                          PROVEN_ARG(keys_row_screen_words(app)));
        else if (index == (size_t)g_keys_layout_rows) {
            proven_u8str_view_t off[24];
            size_t k = rubraview_keyboard_off_layout(&app->keymap, off, 24);
            if (k > 0) {
                n = rubraview_fmt(buffer, capacity, "{}", PROVEN_ARG(T("not on this keyboard:")));
                for (size_t i = 0; i < k && n > 0 && (size_t)n < capacity; ++i)
                    n += rubraview_fmt_cut(buffer + n, capacity - (size_t)n, " {}", PROVEN_ARG(rubraview_bytes_view((const char *)off[i].ptr, (int)off[i].size)));
            }
        }
        return n > 0 ? (size_t)n < capacity ? (size_t)n : capacity - 1 : 0;
    }
    if (g_keys_by_row) {   /* RV-303 */
        int n = 0;
        if (index == 0) {
            n = rubraview_fmt(buffer, capacity, T("on {}: what each key does  (Enter: another key for it, Delete: take it off)"), PROVEN_ARG(keys_row_screen_words(app)));
            proven_u8str_view_t find = rubraview_settings_get_text(&app->settings, PROVEN_LIT("keys"), PROVEN_LIT("row_find"));
            if (n > 0 && find.size > 0 && (size_t)n < capacity)   /* RFC-0010 §4.8: a search kept in the settings is said */
                n += rubraview_fmt_cut(buffer + n, capacity - (size_t)n, T("  finding: {}"), PROVEN_ARG(find));
        } else if (index <= g_key_row_count) {
            const rubraview_keyrow_entry_t *e = &g_key_rows[index - 1];
            if (e->heading) {
                n = rubraview_fmt(buffer, capacity, "-- {}", PROVEN_ARG(rubraview_tr(rubraview_keyboard_row_heading(e->row))));
                size_t count = 0;
                const rubraview_keycap_t *caps = rubraview_keyboard_caps(&count);
                bool first = true;   /* the row's keys as written on them, in their order */
                for (size_t k = 0; k < count && n > 0 && (size_t)n + 16 < capacity; ++k) {
                    if (!caps[k].name || rubraview_keyboard_row_of(k) != e->row) continue;
                    n += rubraview_fmt_cut(buffer + n, capacity - (size_t)n, "{}{}", PROVEN_ARG(first ? ": " : "  "), PROVEN_ARG(caps[k].label));
                    first = false;
                }
                if (n > 0 && (size_t)n + 4 < capacity) n += rubraview_fmt_cut(buffer + n, capacity - (size_t)n, " --");
                if (n > 0 && e->left_out > 0 && (size_t)n + 4 < capacity)   /* RFC-0010 §4.8: what the filter took away */
                    n += rubraview_fmt_cut(buffer + n, capacity - (size_t)n, T("  ({} more not shown)"), PROVEN_ARG((int64_t)e->left_out));
            } else {
                char one[64];
                proven_u8str_view_t named = rubraview_key_combo_format(one, sizeof(one), e->combo);
                int32_t pad = 18 - (int32_t)named.size;
                n = rubraview_fmt_cut(buffer, capacity, "  {}{} ", PROVEN_ARG(named), PROVEN_ARG(rubraview_spaces(pad > 0 ? (int)pad : 0)));
                if (n > 0 && app->key_capture == (int32_t)index) {
                    n += rubraview_fmt_cut(buffer + n, capacity - (size_t)n, "{}", PROVEN_ARG(T("> press the key to use instead (Esc: leave it as it is)")));
                } else if (n > 0 && e->binding < 0) {
                    n += rubraview_fmt_cut(buffer + n, capacity - (size_t)n, "{}", PROVEN_ARG(T("not set")));
                } else if (n > 0) {
                    const rubraview_key_binding_t *b = &app->keymap.bindings[e->binding];
                    const char *words = rubraview_action_words(b->action);
                    n += words ? rubraview_fmt_cut(buffer + n, capacity - (size_t)n, "{}", PROVEN_ARG(rubraview_tr(words)))
                               : rubraview_fmt_cut(buffer + n, capacity - (size_t)n, "{}", PROVEN_ARG(b->action));
                    /* RFC-0010 §4.8: a common key named so on a screen's own list */
                    if (n > 0 && (size_t)n < capacity && b->context.size == 0 && keys_screen(app) != RUBRAVIEW_KEYSCREEN_EVERYWHERE)
                        n += rubraview_fmt_cut(buffer + n, capacity - (size_t)n, "  [{}]", PROVEN_ARG(T("everywhere")));
                    if (n > 0 && (size_t)n < capacity && e->hidden >= 0) {
                        const rubraview_key_binding_t *h = &app->keymap.bindings[e->hidden];
                        const char *hw = rubraview_action_words(h->action);
                        n += hw ? rubraview_fmt_cut(buffer + n, capacity - (size_t)n, T("  (hides: {})"), PROVEN_ARG(rubraview_tr(hw)))
                                : rubraview_fmt_cut(buffer + n, capacity - (size_t)n, T("  (hides: {})"), PROVEN_ARG(h->action));
                    }
                }
            }
        }
        return n > 0 ? (size_t)n < capacity ? (size_t)n : capacity - 1 : 0;
    }
    if (index == 0) {
        int32_t pad_key = 20 - rubraview_settings_text_cells(proven_u8str_view_from_cstr(T("key")));
        int32_t pad = 14 - rubraview_settings_text_cells(proven_u8str_view_from_cstr(T("where")));
        int n = g_keys_by_key ? rubraview_fmt(buffer, capacity, "{}{} {}{} {}", PROVEN_ARG(T("key")), PROVEN_ARG(rubraview_spaces((int)pad_key)), PROVEN_ARG(T("where")),
                                              PROVEN_ARG(rubraview_spaces((int)pad)), PROVEN_ARG(T("what it does  (Show by function to change them)")))
                              : rubraview_fmt(buffer, capacity, "{:<24} {}", PROVEN_ARG(T("action")), PROVEN_ARG(T("keys, one a row  (Enter adds a key, Delete takes this row's key off)")));
        return n > 0 ? (size_t)n < capacity ? (size_t)n : capacity - 1 : 0;
    }
    if (index > g_key_row_count) return 0;
    if (g_keys_by_key) {   /* RV-193: a key and what it does in one context; the next context's on the next row, the key left blank */
        key_combo_row_t row = g_key_combo[index - 1];
        const rubraview_key_binding_t *o = &app->keymap.bindings[row.binding];
        rubraview_key_combo_t combo = o->combos[row.combo];
        bool again = index >= 2 && rubraview_key_combo_equal(app->keymap.bindings[g_key_combo[index - 2].binding].combos[g_key_combo[index - 2].combo], combo);
        char one[64];
        proven_u8str_view_t named = again ? PROVEN_LIT("") : rubraview_key_combo_format(one, sizeof(one), combo);
        const rubraview_key_context_info_t *info = rubraview_keymap_context_info(o->context);
        const char *where = info ? rubraview_tr(info->heading) : T("other");
        const char *words = rubraview_action_words(o->action);
        /* the context's column by cells, not bytes: a Korean heading is two cells a letter */
        int32_t pad = 14 - rubraview_settings_text_cells(proven_u8str_view_from_cstr(where));
        int n = words ? rubraview_fmt(buffer, capacity, "{:<20} {}{} {}", PROVEN_ARG(named), PROVEN_ARG(where), PROVEN_ARG(rubraview_spaces((int)pad)),
                                      PROVEN_ARG(rubraview_tr(words)))
                      : rubraview_fmt(buffer, capacity, "{:<20} {}{} {}", PROVEN_ARG(named), PROVEN_ARG(where), PROVEN_ARG(rubraview_spaces((int)pad)),
                                      PROVEN_ARG(o->action));
        return n > 0 ? (size_t)n < capacity ? (size_t)n : capacity - 1 : 0;
    }
    int32_t at = g_key_fn[index - 1].binding, combo = g_key_fn[index - 1].combo;
    if (at < 0) {   /* RV-184: a context's heading, with when it is asked */
        size_t count = 0;
        const rubraview_key_context_info_t *all = rubraview_keymap_contexts(&count);
        size_t c = (size_t)(-at - 1);
        int n = c < count ? rubraview_fmt(buffer, capacity, "-- {} ({}) --", PROVEN_ARG(rubraview_tr(all[c].heading)), PROVEN_ARG(rubraview_tr(all[c].when)))
                          : rubraview_fmt(buffer, capacity, "-- {} --", PROVEN_ARG(T("other")));
        return n > 0 ? (size_t)n < capacity ? (size_t)n : capacity - 1 : 0;
    }
    const rubraview_key_binding_t *b = &app->keymap.bindings[at];
    char keys[160];
    size_t used = 0;
    keys[0] = '\0';
    if (app->key_capture == (int32_t)index) {
        used = (size_t)rubraview_fmt_cut(keys, sizeof(keys), T("> press a key (Esc: leave it)"));
    } else if (combo >= 0 && (size_t)combo < b->combo_count) {   /* RV-388 (R418): this row's key alone */
        char one[64];
        proven_u8str_view_t text = rubraview_key_combo_format(one, sizeof(one), b->combos[combo]);
        int n = rubraview_fmt_cut(keys, sizeof(keys), "{}", PROVEN_ARG(rubraview_bytes_view(text.ptr, (int)text.size)));
        if (n > 0) used = (size_t)n;
        /* §3.22.2: a key another action also claims where the two meet —
           only one of them is ever reached. Named, not fixed (D-14). */
        for (size_t i = 0; i < app->keymap.count && used + 40 < sizeof(keys); ++i) {
            const rubraview_key_binding_t *o = &app->keymap.bindings[i];
            if (i == (size_t)at || !rubraview_keymap_contexts_meet(o->context, b->context)) continue;
            bool clash = false;
            for (size_t y = 0; y < o->combo_count && !clash; ++y) clash = rubraview_key_combo_equal(b->combos[combo], o->combos[y]);
            if (!clash) continue;
            int n = rubraview_fmt_cut(keys + used, sizeof(keys) - used, T("  ! also {}"), PROVEN_ARG(rubraview_bytes_view(o->action.ptr, (int)o->action.size)));
            if (n > 0) used += (size_t)n;
            break;
        }
        if (used >= sizeof(keys)) used = sizeof(keys) - 1;
    } else {
        used = (size_t)rubraview_fmt_cut(keys, sizeof(keys), T("(no key)"));
    }
    /* the action named on its first row; its other keys' rows under it, the name left blank */
    proven_u8str_view_t named = combo <= 0 ? rubraview_bytes_view(b->action.ptr, (int)b->action.size) : PROVEN_LIT("");
    int n = rubraview_fmt(buffer, capacity, "  {:<22} {}", PROVEN_ARG(named), PROVEN_ARG(rubraview_bytes_view(keys, (int)used)));
    if (n <= 0) return 0;
    return (size_t)n < capacity ? (size_t)n : capacity - 1;
}

/* RV-184 (D-219): the Keys table's rows — by function, a heading a context (in the order of
   rubraview_keymap_contexts, then any other) with its actions under it; by key, each key once. Built again
   whenever the keymap or the way it is shown changes. */
static const rubraview_keymap_t *g_sort_keymap;
static rubraview_key_order_t g_sort_order;

static size_t context_place(proven_u8str_view_t context) {
    size_t count = 0;
    const rubraview_key_context_info_t *all = rubraview_keymap_contexts(&count);
    for (size_t c = 0; c < count; ++c) if (proven_u8str_view_eq(context, proven_u8str_view_from_cstr(all[c].name))) return c;
    return count;
}

static int key_row_compare(const void *pa, const void *pb) {
    const key_combo_row_t *a = pa, *b = pb;
    const rubraview_key_binding_t *ba = &g_sort_keymap->bindings[a->binding], *bb = &g_sort_keymap->bindings[b->binding];
    int k = rubraview_key_combo_order(ba->combos[a->combo], bb->combos[b->combo], g_sort_order);
    if (k != 0) return k;
    size_t ca = context_place(ba->context), cb = context_place(bb->context);
    if (ca != cb) return ca < cb ? -1 : 1;
    return a->binding < b->binding ? -1 : a->binding > b->binding ? 1 : 0;
}

/* RFC-0010 §4.8: a key's line found by its name, or its action's words in the reader's language or in English */
static bool keys_row_found(const rubraview_keyrow_entry_t *e, void *ctx) {
    app_state_t *app = ctx;
    proven_u8str_view_t find = rubraview_settings_get_text(&app->settings, PROVEN_LIT("keys"), PROVEN_LIT("row_find"));
    char one[64];
    if (rubraview_text_has(rubraview_key_combo_format(one, sizeof(one), e->combo), find)) return true;
    if (e->binding < 0) return false;
    const rubraview_key_binding_t *b = &app->keymap.bindings[e->binding];
    const char *words = rubraview_action_words(b->action);
    if (words && (rubraview_text_has(proven_u8str_view_from_cstr(words), find) ||
                  rubraview_text_has(proven_u8str_view_from_cstr(rubraview_tr(words)), find))) return true;
    return rubraview_text_has(b->action, find);
}

void keymap_table_refresh(app_state_t *app) {
    g_key_row_count = 0;
    if (g_keys_more != KEYS_MORE_NONE) {   /* R434 */
        g_key_row_count = keys_more_refresh(app);
        rubraview_settings_view_set_table_rows(&app->sw->view, (int32_t)g_key_row_count + 1);
        return;
    }
    if (g_keys_by_row) {   /* RV-303 */
        g_key_row_count = keys_screen_rows(app);
        /* RFC-0010 §4.8: which combinations, and the letters looked for */
        int mods = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("keys"), PROVEN_LIT("row_mods")));
        proven_u8str_view_t find = rubraview_settings_get_text(&app->settings, PROVEN_LIT("keys"), PROVEN_LIT("row_find"));
        g_key_row_count = rubraview_keyrows_filter(g_key_rows, g_key_row_count, mods, find.size > 0 ? keys_row_found : NULL, app);
        rubraview_settings_view_set_table_rows(&app->sw->view, (int32_t)g_key_row_count + 1);
        return;
    }
    if (g_keys_layout) {   /* RV-217; RV-383: the screen's lines, laid out again before the next drawing */
        keys_layout_rows_refresh(app);
        g_key_row_count = (size_t)g_keys_layout_rows;
        rubraview_settings_view_set_table_rows(&app->sw->view, g_keys_layout_rows + 1);
        return;
    }
    if (g_keys_by_key) {
        /* RV-193 (owner, 2026-10-30): every key of every context, a key's family together (A, Shift+A, Ctrl+A, ...),
           the keys as the keyboard lies or A-Z (Keys › order); one key's contexts in the order of the headings */
        for (size_t i = 0; i < app->keymap.count; ++i)
            for (size_t c = 0; c < app->keymap.bindings[i].combo_count && g_key_row_count < KEY_ROWS_MAX; ++c)
                g_key_combo[g_key_row_count++] = (key_combo_row_t){ .binding = i, .combo = c };
        g_sort_keymap = &app->keymap;
        g_sort_order = rubraview_settings_get(&app->settings, PROVEN_LIT("keys"), PROVEN_LIT("key_order")) > 0.5 ? RUBRAVIEW_KEY_ORDER_ALPHABET
                                                                                                                : RUBRAVIEW_KEY_ORDER_KEYBOARD;
        qsort(g_key_combo, g_key_row_count, sizeof(g_key_combo[0]), key_row_compare);
    } else {
        g_key_row_count = rubraview_keymap_function_rows(&app->keymap, g_key_fn, KEY_ROWS_MAX);   /* RV-388: a row a key */
    }
    rubraview_settings_view_set_table_rows(&app->sw->view, (int32_t)g_key_row_count + 1);   /* heading + rows */
}

/* The binding a Keys row is, or -1 for a heading or a row of the by-key list. */
int32_t keymap_row_binding(int32_t row) {
    if (g_keys_more != KEYS_MORE_NONE) return -1;   /* R434: to read */
    if (g_keys_by_key || g_keys_layout || row < 1 || (size_t)row > g_key_row_count) return -1;
    if (g_keys_by_row) return g_key_rows[row - 1].heading ? -1 : g_key_rows[row - 1].binding;   /* RV-303 */
    return g_key_fn[row - 1].binding;
}

/* RV-388 (R418): which of its binding's keys a row by function holds, -1 for none (a heading, a binding without a
   key, another way of showing) */
int32_t keymap_row_combo(int32_t row) {
    if (g_keys_more != KEYS_MORE_NONE || g_keys_by_key || g_keys_layout || g_keys_by_row || row < 1 || (size_t)row > g_key_row_count) return -1;
    return g_key_fn[row - 1].combo;
}

/* ---- RV-217, RV-244, RV-252, RV-383 (R416): the keyboard drawn a line of keys at a time, what each key does on the
   screen chosen written under it (owner, 2026-12-12: "각 1줄 찍고 그 밑에 각 키 밑에 단축키 기능 설명하고 ... 교대로
   보이게"); its dots, the words under it, the tip and a click all read the same lines (g_key_rows, g_kl_entries) ---- */

#define KL_CAPS_MAX 160
#define KL_LINES_MAX 1600
#define KL_WRAP 2                         /* a binding's words in two lines at most, the rest in the tip */
#define KL_LINE_CAP 128
typedef struct { uint8_t kind; bool first; char text[KL_LINE_CAP]; } kl_line_t;
static kl_line_t g_kl_lines[KL_LINES_MAX];
static size_t g_kl_line_count;
static uint16_t g_kl_start[KL_CAPS_MAX], g_kl_count[KL_CAPS_MAX];   /* a cap's lines in g_kl_lines */
static size_t g_kl_entries;                /* g_key_rows's lines for the keyboard: the screen chosen, the combinations shown */
#define KL_LINES (RUBRAVIEW_KEYBOARD_BANDS * 2)
static double g_kl_top[KL_LINES + 1];   /* each line of keys from the keyboard's top; after the last, the dots' key */
static size_t g_kl_lines_n;              /* how many lines: the keyboard's eleven, or 22 split in halves when narrow */
static uint8_t g_kl_line[KL_CAPS_MAX];   /* a cap's line, its left and width in key units (rubraview_keyboard_place) */
static float g_kl_x[KL_CAPS_MAX], g_kl_w[KL_CAPS_MAX];
static double g_kl_unit, g_kl_key_h, g_kl_text, g_kl_line_h;
static bool g_kl_stale = true;
static struct { double room, cw, ch; const char *lang; } g_kl_sig;

static int kl_kind_index(uint32_t mark) {
    for (int m = 0; m < RUBRAVIEW_KEYMARK_KINDS; ++m) if (mark & (1u << m)) return m;
    return 0;
}

typedef struct {
    rubraview_renderer_t *renderer;
    double                size;
} kl_measure_ctx_t;

static double kl_estimate_width(proven_u8str_view_t text, double size) {
    size_t cells = 0, at = 0;
    while (at < text.size) {
        size_t used = 0;
        uint32_t cp = rubraview_utf8_decode(rubraview_mem_view(text.ptr + at, text.size - at), &used);
        if (used == 0) break;
        if (cp == RUBRAVIEW_UTF8_INVALID) { cells += 1; at += used; continue; }
        if ((cp >= 0x0300u && cp <= 0x036Fu) || (cp >= 0x064Bu && cp <= 0x065Fu) || cp == 0x0670u ||
            (cp >= 0x200Bu && cp <= 0x200Fu) || (cp >= 0x2066u && cp <= 0x2069u)) {
            /* zero-width */
        } else if ((cp >= 0x1100u && cp <= 0x115Fu) || (cp >= 0x2E80u && cp <= 0xA4CFu) ||
                   (cp >= 0xAC00u && cp <= 0xD7A3u) || (cp >= 0xF900u && cp <= 0xFAFFu) ||
                   (cp >= 0xFE30u && cp <= 0xFE4Fu) || (cp >= 0xFF00u && cp <= 0xFF60u) ||
                   (cp >= 0xFFE0u && cp <= 0xFFE6u) || cp >= 0x1F000u) {
            cells += 2;
        } else {
            cells += 1;
        }
        at += used;
    }
    return (double)cells * size * 0.55;
}

static bool kl_measure_cb(void *ctx, proven_u8str_view_t text, double *out_width) {
    kl_measure_ctx_t *m = (kl_measure_ctx_t *)ctx;
    if (m->renderer && rubraview_pal_render_measure_text(m->renderer, text, m->size, out_width)) return true;
    *out_width = kl_estimate_width(text, m->size);
    return true;
}

/* What a binding's line says: the action's words in the reader's language, two or more modifiers named before them
   (alone, Shift, Ctrl and Alt are the dot's colour) */
static size_t kl_words(app_state_t *app, const rubraview_keyrow_entry_t *e, char *out, size_t cap) {
    if (!out || cap == 0) return 0;
    const rubraview_key_binding_t *b = &app->keymap.bindings[e->binding];
    const char *words = rubraview_action_words(b->action);
    int n = 0;
    if (rubraview_key_combo_strokes(e->combo) > 1) {   /* R432: a group's key under its root, said whole ("G C C") */
        char all[64];
        n = rubraview_fmt(out, cap, "{}  ", PROVEN_ARG(rubraview_key_combo_format(all, sizeof all, e->combo)));
    } else if (rubraview_keyboard_mark_of(e->combo) == RUBRAVIEW_KEYMARK_MANY) {
        char all[64], key[48];
        proven_u8str_view_t full = rubraview_key_combo_format(all, sizeof all, e->combo);
        proven_u8str_view_t alone = rubraview_key_combo_format(key, sizeof key, (rubraview_key_combo_t){ .modifiers = 0, .key_name = e->combo.key_name });
        size_t mods = full.size > alone.size ? full.size - alone.size : 0;   /* "Ctrl+Shift+" */
        if (mods > 0 && full.ptr[mods - 1] == '+') mods--;
        n = rubraview_fmt(out, cap, "{} ", PROVEN_ARG(rubraview_bytes_view((const char *)full.ptr, (int)mods)));
    }
    if (n < 0) n = 0;
    size_t used = (size_t)n < cap ? (size_t)n : cap - 1;
    int m = words ? rubraview_fmt_cut(out + used, cap - used, "{}", PROVEN_ARG(rubraview_tr(words)))
                  : rubraview_fmt_cut(out + used, cap - used, "{}", PROVEN_ARG(rubraview_bytes_view((const char *)b->action.ptr, (int)b->action.size)));
    size_t total = m > 0 ? used + (size_t)m : used;
    if (total >= cap) total = cap - 1;
    total = rubraview_utf8_floor(rubraview_bytes_view(out, total), total);
    out[total] = '\0';
    return total;
}

/* `text` in lines `width` wide at `size`, whole words first, then UTF-8 clusters, at most KL_WRAP; the last cut short with "...". */
static size_t kl_wrap(rubraview_renderer_t *r, const char *text, size_t n, double width, double size, char out[KL_WRAP][KL_LINE_CAP]) {
    kl_measure_ctx_t ctx = { .renderer = r, .size = size };
    return rubraview_utf8_wrap_measured(rubraview_bytes_view(text, (int)n), width, KL_WRAP, &out[0][0], KL_LINE_CAP, kl_measure_cb, &ctx);
}

/* The keyboard's room on the page, a key unit across, each key's lines, and the lines of keys' places: done again
   when the window, the cell, the language or the lines change (keys_layout_update), never while drawing */
static void keys_layout_compute(app_state_t *app) {
    const rubraview_settings_view_t *v = &app->sw->view;
    double cw = app->sw->cell_w, ch = app->sw->cell_h, w = 0, h = 0;
    double room = cw * (double)(v->cols - v->content_col - 2);
    if (room < cw * 20.0) room = cw * 20.0;
    rubraview_keyboard_extent(&w, &h);
    (void)h;
    /* narrow: each line in halves, a key twice as wide, so its words can be read */
    bool split = room / w < ch * 3.0;
    g_kl_unit = room / (split ? 8.0 : w);
    g_kl_lines_n = rubraview_keyboard_lines(split);
    g_kl_key_h = g_kl_unit < ch * 2.3 ? g_kl_unit : ch * 2.3;
    if (g_kl_key_h < ch * 1.4) g_kl_key_h = ch * 1.4;
    g_kl_text = app->sw->font * 0.82;
    g_kl_line_h = ch * 0.9;
    size_t count = 0;
    const rubraview_keycap_t *caps = rubraview_keyboard_caps(&count);
    if (count > KL_CAPS_MAX) count = KL_CAPS_MAX;
    size_t most[KL_LINES] = { 0 };
    g_kl_line_count = 0;
    for (size_t i = 0; i < count; ++i) {
        size_t line = 0;
        double cw_units = 0.0;
        g_kl_x[i] = (float)rubraview_keyboard_place(i, split, &line, &cw_units);
        g_kl_w[i] = (float)cw_units;
        g_kl_line[i] = (uint8_t)line;
        g_kl_start[i] = (uint16_t)g_kl_line_count;
        g_kl_count[i] = 0;
        if (!caps[i].name) continue;
        size_t idx[32];
        size_t k = rubraview_keyboard_key_lines(g_key_rows, g_kl_entries, proven_u8str_view_from_cstr(caps[i].name), 0, idx, 32);
        double width = g_kl_unit * g_kl_w[i] - g_kl_unit * 0.08 - g_kl_text * 0.8;
        for (size_t j = 0; j < k; ++j) {
            char words[256], wrapped[KL_WRAP][KL_LINE_CAP];
            size_t n = kl_words(app, &g_key_rows[idx[j]], words, sizeof words);
            size_t lines = kl_wrap(app->sw->renderer, words, n, width * 0.9, g_kl_text, wrapped);   /* a margin: the drawing never wraps a line again */
            for (size_t l = 0; l < lines && g_kl_line_count < KL_LINES_MAX; ++l) {
                kl_line_t *line = &g_kl_lines[g_kl_line_count++];
                line->kind = (uint8_t)kl_kind_index(rubraview_keyboard_mark_of(g_key_rows[idx[j]].combo));
                line->first = l == 0;
                proven_sys_mem_copy(line->text, wrapped[l], sizeof line->text);
                g_kl_count[i]++;
            }
        }
        if (g_kl_count[i] > most[line]) most[line] = g_kl_count[i];
    }
    double y = 0.0;
    for (size_t b = 0; b < g_kl_lines_n; ++b) {
        if (b == (split ? 12u : 6u)) y += ch * 0.6;   /* the block under the main one, a little apart */
        g_kl_top[b] = y;
        y += g_kl_key_h + (most[b] ? ch * 0.15 + g_kl_line_h * (double)most[b] + ch * 0.45 : ch * 0.3);
    }
    g_kl_top[g_kl_lines_n] = y;
    g_kl_sig.room = room;
    g_kl_sig.cw = cw;
    g_kl_sig.ch = ch;
    g_kl_sig.lang = T("alone");
    g_kl_stale = false;
}

/* Before the settings window is drawn: the keyboard laid out again when something it depends on changed, and the
   page's rows made as many as it now takes (the dots' key two rows, what is not on it one more) */
void keys_layout_update(app_state_t *app) {
    const rubraview_settings_view_t *v = &app->sw->view;
    if (!g_keys_layout || v->page != RUBRAVIEW_TAB_KEYS || app->sw->cell_h <= 0.0) return;
    double room = app->sw->cell_w * (double)(v->cols - v->content_col - 2);
    if (room < app->sw->cell_w * 20.0) room = app->sw->cell_w * 20.0;
    if (!g_kl_stale && g_kl_sig.room == room && g_kl_sig.cw == app->sw->cell_w && g_kl_sig.ch == app->sw->cell_h &&
        g_kl_sig.lang == T("alone")) return;
    keys_layout_compute(app);
    int32_t rows = (int32_t)ceil((g_kl_top[g_kl_lines_n] + app->sw->cell_h * 2.4) / app->sw->cell_h) + 1;
    if (rows != g_keys_layout_rows) {
        g_keys_layout_rows = rows;
        g_key_row_count = (size_t)rows;
        rubraview_settings_view_set_table_rows(&app->sw->view, rows + 1);
    }
    app->sw->dirty = true;
}

/* The keyboard's lines for the screen chosen, the combinations shown (Keys › Keyboard and rows) */
void keys_layout_rows_refresh(app_state_t *app) {
    g_kl_entries = keys_screen_rows(app);
    int mods = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("keys"), PROVEN_LIT("row_mods")));
    g_kl_entries = rubraview_keyrows_filter(g_key_rows, g_kl_entries, mods, NULL, NULL);
    g_kl_stale = true;
}

/* RV-383 (R416.1): the binding the tip of a Keys table row names — by function and by keyboard row the row's own,
   by key the binding of that key's line; a heading, a key with nothing, another page or the keyboard: -1 (the
   keyboard's tip is for what the pointer rests on, keys_hover_text) */
int32_t keys_tip_binding(app_state_t *app, int32_t row) {
    if (app->sw->view.page != RUBRAVIEW_TAB_KEYS || g_keys_layout || row < 1 || (size_t)row > g_key_row_count) return -1;
    if (g_keys_more == KEYS_MORE_EFFECTIVE) return g_kv_effective[row - 1].binding;   /* R434 */
    if (g_keys_more == KEYS_MORE_TREE) return g_kv_tree[row - 1].binding;
    if (g_keys_more != KEYS_MORE_NONE) return -1;
    if (g_keys_by_key) return (int32_t)g_key_combo[row - 1].binding;
    int32_t b = keymap_row_binding(row);
    return b >= 0 && (size_t)b < app->keymap.count ? b : -1;
}

typedef struct { double x, y; bool ok; } keys_layout_box_t;

/* Where the keyboard is on the window: its left top, wherever the page is scrolled */
static keys_layout_box_t keys_layout_box(app_state_t *app) {
    const rubraview_settings_view_t *v = &app->sw->view;
    keys_layout_box_t b = { 0 };
    if (!g_keys_layout || v->page != RUBRAVIEW_TAB_KEYS || g_kl_stale || g_kl_unit <= 4.0) return b;
    int32_t first = -1, at = -1;
    for (int32_t k = 1; k <= g_keys_layout_rows && at < 0; ++k) {
        int32_t r = rubraview_settings_view_table_screen_row(v, PROVEN_LIT("keymap"), k);
        if (r >= 0) { at = r; first = k; }
    }
    if (at < 0) return b;
    b.x = app->sw->cell_w * v->content_col;
    b.y = settings_row_y(app, at) - app->sw->cell_h * (double)(first - 1);   /* table row 1's top */
    b.ok = true;
    return b;
}

/* A cap on the window, and the room under it its lines are written in (to the next line of keys) */
static rubraview_pal_rect_t keys_cap_rect(const keys_layout_box_t *b, size_t i) {
    double gap = g_kl_unit * 0.08;
    return (rubraview_pal_rect_t){ b->x + g_kl_unit * g_kl_x[i] + gap / 2, b->y + g_kl_top[g_kl_line[i]] + gap / 2,
                                   g_kl_unit * g_kl_w[i] - gap, g_kl_key_h - gap };
}

static uint32_t keys_cap_kinds(size_t i) {
    size_t count = 0;
    const rubraview_keycap_t *k = &rubraview_keyboard_caps(&count)[i];
    return k->name ? rubraview_keyboard_key_kinds(g_key_rows, g_kl_entries, proven_u8str_view_from_cstr(k->name)) : 0;
}

/* RV-383: what the pointer rests on — a key's circle (the key times 8 plus its kind), the key itself or the words
   under it (times 8 plus 7) — or -1 */
int32_t keys_hover_under(app_state_t *app, double px, double py) {
    keys_layout_box_t b = keys_layout_box(app);
    if (!b.ok) return -1;
    size_t count = 0;
    const rubraview_keycap_t *caps = rubraview_keyboard_caps(&count);
    if (count > KL_CAPS_MAX) count = KL_CAPS_MAX;
    for (size_t i = 0; i < count; ++i) {
        rubraview_pal_rect_t cap = keys_cap_rect(&b, i);
        double below = b.y + g_kl_top[g_kl_line[i] + 1];
        if (px < cap.x || px >= cap.x + cap.width || py < cap.y || py >= below) continue;
        if (!caps[i].name) return -1;
        if (py < cap.y + cap.height) {
            int m = rubraview_keyboard_dot_at(cap.x, cap.y, cap.width, cap.height, g_kl_key_h, keys_cap_kinds(i), px, py);
            if (m >= 0) return (int32_t)i * 8 + m;
        }
        return (int32_t)i * 8 + 7;
    }
    return -1;
}

/* RV-252: the circle under (px, py) — its key's index times 8 plus its kind — or -1 */
int32_t keys_dot_under(app_state_t *app, double px, double py) {
    int32_t h = keys_hover_under(app, px, py);
    return h >= 0 && h % 8 < RUBRAVIEW_KEYMARK_KINDS ? h : -1;
}

/* RV-383 (R416.1): what a key does, of one kind (its circle) or all (the key, its words), on the screen chosen: a
   line each, "Ctrl+O  Open a file", joined by `sep` */
size_t keys_hover_text(app_state_t *app, int32_t hover, const char *sep, bool with_label, char *out, size_t cap) {
    size_t count = 0;
    const rubraview_keycap_t *caps = rubraview_keyboard_caps(&count);
    if (hover < 0 || (size_t)(hover / 8) >= count || cap == 0) return 0;
    const rubraview_keycap_t *k = &caps[hover / 8];
    int m = hover % 8;
    size_t idx[32];
    size_t lines = k->name ? rubraview_keyboard_key_lines(g_key_rows, g_kl_entries, proven_u8str_view_from_cstr(k->name),
                                                          m < RUBRAVIEW_KEYMARK_KINDS ? 1u << m : 0u, idx, 32) : 0;
    int n = with_label && lines > 0 ? rubraview_fmt(out, cap, "{}: ", PROVEN_ARG(k->label)) : 0;
    if (n < 0) n = 0;
    for (size_t j = 0; j < lines && (size_t)n + 8 < cap; ++j) {
        const rubraview_keyrow_entry_t *e = &g_key_rows[idx[j]];
        const rubraview_key_binding_t *bd = &app->keymap.bindings[e->binding];
        const char *words = rubraview_action_words(bd->action);
        char one[64];
        proven_u8str_view_t named = rubraview_key_combo_format(one, sizeof one, e->combo);
        int got = words ? rubraview_fmt_cut(out + n, cap - (size_t)n, "{}{}  {}", PROVEN_ARG(j ? sep : ""), PROVEN_ARG(named), PROVEN_ARG(rubraview_tr(words)))
                        : rubraview_fmt_cut(out + n, cap - (size_t)n, "{}{}  {}", PROVEN_ARG(j ? sep : ""), PROVEN_ARG(named),
                                        PROVEN_ARG(rubraview_bytes_view((const char *)bd->action.ptr, (int)bd->action.size)));
        if (got <= 0) break;
        n += got;
    }
    if (lines == 0) n = rubraview_fmt(out, cap, k->name ? T("{}: nothing") : T("{}: a modifier, held with other keys"), PROVEN_ARG(k->label));
    if (n < 0) n = 0;
    size_t len = (size_t)n < cap ? (size_t)n : cap - 1;
    len = rubraview_utf8_floor(rubraview_bytes_view(out, len), len);
    out[len] = '\0';
    return len;
}

void keys_layout_draw(app_state_t *app) {
    keys_layout_box_t b = keys_layout_box(app);
    if (!b.ok) return;
    rubraview_renderer_t *r = app->sw->renderer;
    const rubraview_settings_view_t *v = &app->sw->view;
    double cw = app->sw->cell_w, ch = app->sw->cell_h;
    double top = app->sw->content_top, bottom = top + ch * (double)rubraview_settings_view_visible_rows(v);
    size_t count = 0;
    const rubraview_keycap_t *caps = rubraview_keyboard_caps(&count);
    if (count > KL_CAPS_MAX) count = KL_CAPS_MAX;
    for (size_t i = 0; i < count; ++i) {
        const rubraview_keycap_t *k = &caps[i];
        rubraview_pal_rect_t cap = keys_cap_rect(&b, i);
        uint32_t marks = keys_cap_kinds(i);
        bool over = g_keys_tip_hover >= 0 && g_keys_tip_hover / 8 == (int32_t)i;
        if (cap.y >= top && cap.y + cap.height <= bottom) {   /* scrolled off: the buttons stay clear */
            rubraview_pal_render_fill_rect(r, cap, k->name ? THEMED(SURFACE_RAISED, 0xFF2E3640u) : THEMED(SURFACE_RAISED, 0xFF22282Eu), g_kl_key_h * 0.12);
            rubraview_pal_render_stroke_rect(r, cap, over ? THEMED(TEXT, 0xFFFFFFFFu) : marks ? THEMED(TEXT_DIM, 0xFF6A7685u) : THEMED(BORDER, 0xFF3A434Du),
                                             over ? 1.5 : 1.0, g_kl_key_h * 0.12);
            rubraview_pal_rect_t words = { cap.x, cap.y + cap.height * 0.04, cap.width, cap.height * 0.5 };
            rubraview_pal_render_draw_text(r, proven_u8str_view_from_cstr(k->label), words, g_kl_key_h * 0.30,
                                           k->name ? (marks ? SETTINGS_TEXT : SETTINGS_DIM) : THEMED(BORDER, 0xFF59626Du), RUBRAVIEW_TEXT_CENTER);
            /* RV-252: larger see-through circles as a W, each kind in its own place; the one under the pointer full and ringed */
            for (int m = 0; m < RUBRAVIEW_KEYMARK_KINDS; ++m) {
                if (!(marks & (1u << m))) continue;
                double cx = 0, cy = 0, d = 0;
                rubraview_keyboard_dot_place(cap.x, cap.y, cap.width, cap.height, g_kl_key_h, m, &cx, &cy, &d);
                bool lit = g_keys_dot_hover == (int32_t)i * 8 + m;
                rubraview_pal_rect_t c = { cx - d / 2, cy - d / 2, d, d };
                rubraview_pal_render_fill_rect(r, c, lit ? KEYMARK_COLOR[m] : (KEYMARK_COLOR[m] & 0x00FFFFFFu) | 0xA0000000u, d / 2);
                if (lit) rubraview_pal_render_stroke_rect(r, c, THEMED(TEXT, 0xFFFFFFFFu), 1.5, d / 2);
            }
        }
        /* RV-383 (R416.2): under the key, what it does, a line a binding (two at most), its kind's colour before it */
        double ly = cap.y + cap.height + ch * 0.15;
        for (size_t l = 0; l < g_kl_count[i]; ++l, ly += g_kl_line_h) {
            if (ly < top || ly + g_kl_line_h > bottom) continue;
            const kl_line_t *line = &g_kl_lines[g_kl_start[i] + l];
            double dot = g_kl_text * 0.55;
            if (line->first)
                rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ cap.x + g_kl_text * 0.1, ly + (g_kl_line_h - dot) / 2, dot, dot },
                                               KEYMARK_COLOR[line->kind], dot / 2);
            rubraview_pal_rect_t at = { cap.x + g_kl_text * 0.8, ly, cap.width - g_kl_text * 0.8, g_kl_line_h };
            rubraview_pal_render_draw_text(r, proven_u8str_view_from_cstr(line->text), at, g_kl_text, SETTINGS_TEXT,
                                           RUBRAVIEW_TEXT_LEFT);
        }
    }
    /* the dots' key, wrapped in rows under the keyboard so narrow windows keep it legible */
    double y = b.y + g_kl_top[g_kl_lines_n] + ch * 0.3;
    if (y < top || y + ch > bottom) return;
    const char *const WORDS[RUBRAVIEW_KEYMARK_KINDS] = { T("alone"), "Shift", "Ctrl", "Alt", T("two or more") };
    double lw[RUBRAVIEW_KEYMARK_KINDS] = { 0 }, lx[RUBRAVIEW_KEYMARK_KINDS] = { 0 };
    uint32_t lrow[RUBRAVIEW_KEYMARK_KINDS] = { 0 };
    double room = cw * (double)(v->cols - v->content_col - 2);
    if (room < cw * 10.0) room = cw * 10.0;
    for (int m = 0; m < RUBRAVIEW_KEYMARK_KINDS; ++m) {
        lw[m] = ch * 0.6 + cw * (double)(rubraview_settings_text_cells(proven_u8str_view_from_cstr(WORDS[m])) + 1);
        if (lw[m] > room) lw[m] = room;
    }
    (void)rubraview_flow_inline(lw, RUBRAVIEW_KEYMARK_KINDS, cw * 2.0, room, lrow, lx);
    for (int m = 0; m < RUBRAVIEW_KEYMARK_KINDS; ++m) {
        double ly = y + (double)lrow[m] * ch;
        if (ly + ch > bottom) continue;
        double ix = b.x + lx[m];
        rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ ix, ly + ch * 0.3, ch * 0.4, ch * 0.4 }, KEYMARK_COLOR[m], ch * 0.2);
        rubraview_pal_render_draw_text_mono(r, proven_u8str_view_from_cstr(WORDS[m]), ix + ch * 0.6, ly, app->sw->font, SETTINGS_TEXT);
    }
}

/* A click on a key: what it does on the screen chosen, under the page (a circle: that kind only). True when it was
   on a key. */
bool keys_layout_click(app_state_t *app, double px, double py) {
    keys_layout_box_t b = keys_layout_box(app);
    if (!b.ok) return false;
    int32_t h = keys_hover_under(app, px, py);
    if (h < 0) {   /* a modifier's cap says what it is */
        size_t count = 0;
        const rubraview_keycap_t *caps = rubraview_keyboard_caps(&count);
        for (size_t i = 0; i < count && i < KL_CAPS_MAX && h < 0; ++i) {
            rubraview_pal_rect_t cap = keys_cap_rect(&b, i);
            if (!caps[i].name && px >= cap.x && px < cap.x + cap.width && py >= cap.y && py < cap.y + cap.height) h = (int32_t)i * 8 + 7;
        }
        if (h < 0) return false;
    }
    char said[sizeof(app->sw->message)];
    (void)keys_hover_text(app, h, "; ", true, said, sizeof said);
    settings_say(app, said);
    return true;
}
