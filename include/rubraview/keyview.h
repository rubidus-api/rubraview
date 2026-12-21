#ifndef RUBRAVIEW_KEYVIEW_H
#define RUBRAVIEW_KEYVIEW_H

#include "rubraview/keymap.h"
#include "rubraview/keyseq.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * R434 (RFC-0013 §6.2, phase 3b): what the keys window shows, worked out without Win32 — the keys that act on one
 * screen and where each comes from, the screens side by side, the groups as a tree, and the other windows' own keys.
 * Every answer is the one rubraview_keyseq_feed gives on that screen's chain, so the window never says a key does
 * what it does not do.
 */

/** A screen of the keys window, in the order of Settings' keys.row_screen choice (its stored values). */
typedef enum rubraview_keyscreen {
    RUBRAVIEW_KEYSCREEN_EVERYWHERE = 0,   /* the common context alone */
    RUBRAVIEW_KEYSCREEN_PICTURE,
    RUBRAVIEW_KEYSCREEN_FILM,
    RUBRAVIEW_KEYSCREEN_MUSIC,
    RUBRAVIEW_KEYSCREEN_TEXT,
    RUBRAVIEW_KEYSCREEN_BROWSER,          /* the open-file screen: browser, common, file's allowed few */
    RUBRAVIEW_KEYSCREEN_COUNT
} rubraview_keyscreen_t;

/** The contexts `screen` asks, first to last (no slide show running), and the filter it asks them with (NULL: none). */
size_t rubraview_keyscreen_chain(rubraview_keyscreen_t screen, proven_u8str_view_t *out, size_t cap, rubraview_keyseq_allow_fn *allow);

/** The binding `key` (one to three strokes) runs on `screen`, pressed from no open group; -1 when it runs nothing.
    `*cut`, when given, is set to the binding of a shorter key that runs first (a stroke of `key` is already a
    whole key there), else -1. */
int32_t rubraview_keyscreen_runs(const rubraview_keymap_t *keymap, rubraview_keyscreen_t screen, rubraview_key_combo_t key, int32_t *cut);

/* ---- the keys that act on a screen ---- */

typedef struct rubraview_keyview_entry {
    int32_t binding;   /* a binding of a context the screen asks (and may reach) */
    int32_t combo;     /* which of its keys */
    uint8_t link;      /* its context's place in the screen's chain: 0 the screen's own, then the common ones */
    int32_t shadow;    /* -1: this key runs it on this screen; else the binding that runs instead (an earlier
                          context's same key, or a shorter key that is a stroke of this one) */
} rubraview_keyview_entry_t;

/** Every key of every binding the screen asks, in `order` (a key's family together), one context after another for
    the same key in the chain's order; a key that never reaches its action names what does. How many (at most `cap`). */
size_t rubraview_keyview_effective(const rubraview_keymap_t *keymap, rubraview_keyscreen_t screen, rubraview_key_order_t order,
                                   rubraview_keyview_entry_t *out, size_t cap);

/* ---- the screens side by side ---- */

#define RUBRAVIEW_KEYCOMPARE_SCREENS 5   /* browser, picture, film, music, text */

typedef enum rubraview_keycompare_kind {
    RUBRAVIEW_KEYCOMPARE_SAME = 0,   /* one action on every screen */
    RUBRAVIEW_KEYCOMPARE_SOME,       /* one action where it does anything, nothing on the others */
    RUBRAVIEW_KEYCOMPARE_DIFFERENT,  /* two or more actions */
} rubraview_keycompare_kind_t;

typedef struct rubraview_keycompare_row {
    rubraview_key_combo_t key;
    int32_t binding[RUBRAVIEW_KEYCOMPARE_SCREENS];   /* what runs, -1 none; in rubraview_keycompare_screen's order */
    rubraview_keycompare_kind_t kind;
} rubraview_keycompare_row_t;

/** The screen of a compare column. */
rubraview_keyscreen_t rubraview_keycompare_screen(size_t column);

/** Every key that runs something on at least one screen, once, in `order`, with what it runs on each; only the
    DIFFERENT ones when `differing`. How many (at most `cap`). */
size_t rubraview_keyview_compare(const rubraview_keymap_t *keymap, rubraview_key_order_t order, bool differing,
                                 rubraview_keycompare_row_t *out, size_t cap);

/* ---- the groups as a tree ---- */

typedef enum rubraview_keytree_kind {
    RUBRAVIEW_KEYTREE_GROUP = 0,   /* a group: `path` its strokes, `label` its name */
    RUBRAVIEW_KEYTREE_LEAF,        /* a key: `path` its strokes, `binding` what it runs */
    RUBRAVIEW_KEYTREE_FREE,        /* a group's letters and digits nothing uses yet (`free`), Q never */
} rubraview_keytree_kind_t;

typedef struct rubraview_keytree_row {
    rubraview_keytree_kind_t kind;
    uint8_t depth;                 /* 0 a root group; its keys and groups 1; theirs 2 */
    rubraview_key_combo_t path;
    proven_u8str_view_t label;
    int32_t binding;
    bool repeat;                   /* the group stays open after this key */
    char free[40];
} rubraview_keytree_row_t;

/** Each group the screen can open, roots in letter order, each followed by its keys and groups (depth first) and
    then its free letters. How many (at most `cap`). */
size_t rubraview_keyview_tree(const rubraview_keymap_t *keymap, rubraview_keyscreen_t screen, rubraview_keytree_row_t *out, size_t cap);

/* ---- the other windows' own keys (D-441 Q9: shown, not changed) ---- */

typedef struct rubraview_window_keys {
    const char *where;   /* N_ */
    const char *keys;    /* N_ */
} rubraview_window_keys_t;

const rubraview_window_keys_t *rubraview_keyview_window_keys(size_t *count);

/* ---- R435 (RFC-0013 §6.3, phase 3c): the keys window's edits, each all or nothing ---- */

/** Whether `key` (one or two strokes) opens a group where `context` is asked: a longer key starts with it in a
    context that meets `context`, or [groups] names it. */
bool rubraview_keyedit_is_group(const rubraview_keymap_t *keymap, proven_u8str_view_t context, rubraview_key_combo_t key);

/** The letters and digits no key in a context meeting `context` uses after `path` ("A B D ... 9", Q never), written
    into `out` (always ended); how many letters. */
size_t rubraview_keyedit_free_letters(const rubraview_keymap_t *keymap, proven_u8str_view_t context, rubraview_key_combo_t path,
                                      char *out, size_t cap);

/** D-441 Q8: `key`, held by binding `b`, given to binding `a`; `a`'s key `a_old` (none when its key_name is empty)
    given to `b` in return. Both or neither: on a refusal the keymap is as it was and `*holder` names who is in the way. */
rubraview_bind_result_t rubraview_keyedit_swap(proven_arena_t *arena, rubraview_keymap_t *keymap, size_t a, rubraview_key_combo_t a_old,
                                               size_t b, rubraview_key_combo_t key, const rubraview_key_binding_t **holder);

/** RFC-0013 §6.2: binding `index`'s `key` moved to the same action in `to_context` (its binding there made when there is
    none): raise to common ("") or lower to a screen's own. `*moved_to` the binding that holds it after. All or nothing. */
rubraview_bind_result_t rubraview_keyedit_move(proven_arena_t *arena, rubraview_keymap_t *keymap, size_t index, rubraview_key_combo_t key,
                                               proven_u8str_view_t to_context, size_t *moved_to, const rubraview_key_binding_t **holder);

/** The group `path`'s name; made when [groups] has none. */
bool rubraview_keyedit_label(proven_arena_t *arena, rubraview_keymap_t *keymap, rubraview_key_combo_t path, proven_u8str_view_t label);

/** Whether the group `path` stays open after its one-stroke leaf `leaf` ([repeat]). */
bool rubraview_keyedit_repeat(proven_arena_t *arena, rubraview_keymap_t *keymap, rubraview_key_combo_t path, rubraview_key_combo_t leaf, bool on);

/* ---- R435: Ctrl+Z / Ctrl+Y in the keys window: the keymap as keymap.ini would hold it, a step a change ---- */

#define RUBRAVIEW_KEYHIST_MAX 64

typedef struct rubraview_keyhist {
    char *text[RUBRAVIEW_KEYHIST_MAX];   /* heap copies; [at] is the keymap now */
    size_t size[RUBRAVIEW_KEYHIST_MAX];
    size_t count, at;
} rubraview_keyhist_t;

/** The keymap now (serialized): a new step when it differs from the step at hand, the steps after it dropped; the
    oldest dropped past RUBRAVIEW_KEYHIST_MAX. Returns whether a step was added. */
bool rubraview_keyhist_note(rubraview_keyhist_t *h, proven_u8str_view_t text);
/** One step back / forward: its text, empty at either end. */
proven_u8str_view_t rubraview_keyhist_undo(rubraview_keyhist_t *h);
proven_u8str_view_t rubraview_keyhist_redo(rubraview_keyhist_t *h);
void rubraview_keyhist_free(rubraview_keyhist_t *h);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_KEYVIEW_H */
