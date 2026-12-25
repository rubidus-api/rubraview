#ifndef RUBRAVIEW_KEYSUGGEST_H
#define RUBRAVIEW_KEYSUGGEST_H

#include "rubraview/keymap.h"
#include "rubraview/keyview.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * R461 (RFC-0013 §7, phase 4): a free key that suits an action, and why. A key is offered only when there is a
 * reason a person could remember it by — a custom of other programs, a letter of the action's words, or the key the
 * action has on another screen — and only when nothing on any screen that asks the action's context uses it or a
 * start of it. The same keymap always gives the same answer. No Win32.
 */

typedef enum rubraview_keywhy {
    RUBRAVIEW_KEYWHY_CUSTOM    = 1u << 0,   /* `custom`: whose custom it is */
    RUBRAVIEW_KEYWHY_FIRST     = 1u << 1,   /* the first letter of the action's first word, `word` */
    RUBRAVIEW_KEYWHY_LETTER    = 1u << 2,   /* the first letter of a later word, `word` */
    RUBRAVIEW_KEYWHY_ELSEWHERE = 1u << 3,   /* the action has the key in the context `elsewhere` */
    RUBRAVIEW_KEYWHY_GROUP     = 1u << 4,   /* the group it goes into holds actions of its kind */
} rubraview_keywhy_t;

typedef struct rubraview_keysuggestion {
    rubraview_key_combo_t key;
    int32_t score;                 /* twice RFC-0013 §7.2's */
    uint32_t why;                  /* rubraview_keywhy_t */
    const char *custom;            /* a program's name, as it is written */
    proven_u8str_view_t word;      /* in the action's English words */
    proven_u8str_view_t elsewhere;
} rubraview_keysuggestion_t;

/** The keys that suit `action` in `context`, best first (then fewer strokes, then the alphabet); how many (at most `cap`). */
size_t rubraview_keysuggest(const rubraview_keymap_t *keymap, proven_u8str_view_t context, proven_u8str_view_t action,
                            rubraview_keysuggestion_t *out, size_t cap);

typedef struct rubraview_keyless { const char *context, *action; } rubraview_keyless_t;

/** The actions of the Toolbar and the menus the built-in keys leave without one, and the context a key of theirs
    belongs in. What acts on a row right-clicked, and what sends something out, is not among them. */
const rubraview_keyless_t *rubraview_keysuggest_keyless(size_t *count);

typedef struct rubraview_keyfill_row {
    proven_u8str_view_t context, action;
    bool found;                         /* false: no free key suits it */
    rubraview_keysuggestion_t key;
} rubraview_keyfill_row_t;

/** The actions `screen` can run that have no key there, each with a key for it: the best fit of all first, then the
    next with what is left, so no two rows clash; those nothing suits last. How many (at most `cap`). `scratch` is
    used for a copy of the keymap. */
size_t rubraview_keysuggest_fill(proven_arena_t *scratch, const rubraview_keymap_t *keymap, rubraview_keyscreen_t screen,
                                 rubraview_keyfill_row_t *out, size_t cap);

/** `key` given to `action` in `context`, its line made when there is none. All or nothing; `*holder` as
    rubraview_keymap_bind says it. */
rubraview_bind_result_t rubraview_keysuggest_take(proven_arena_t *arena, rubraview_keymap_t *keymap, proven_u8str_view_t context,
                                                  proven_u8str_view_t action, rubraview_key_combo_t key,
                                                  const rubraview_key_binding_t **holder);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_KEYSUGGEST_H */
