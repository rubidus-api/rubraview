#ifndef RUBRAVIEW_KEYSEQ_H
#define RUBRAVIEW_KEYSEQ_H

#include "rubraview/keymap.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * R431.5 (RFC-0013 §4.3, D-439): keys of several strokes, pressed one stroke at a time. Pure: it walks a context
 * chain (rubraview_keymap_mode_chain's, or a window's own) and an optional action filter (the browser's whitelist,
 * RV-251), and says what a stroke does; drawing the guide card and running the action are the caller's.
 * There is no timeout: a group waits until a stroke or a cancel.
 */

/** Whether `action`, bound in `context`, may be reached here. */
typedef bool (*rubraview_keyseq_allow_fn)(proven_u8str_view_t context, proven_u8str_view_t action, void *user);

typedef struct rubraview_keyseq_state {
    rubraview_key_combo_t path;   /* the strokes of the open group; none when no group is open */
} rubraview_keyseq_state_t;

typedef enum rubraview_keyseq_kind {
    RUBRAVIEW_KEYSEQ_NONE = 0,  /* no group open and no key starts with this stroke: the caller's other handling */
    RUBRAVIEW_KEYSEQ_ACTION,    /* `action` (in `context`) is to run; `stay` when its group stays open */
    RUBRAVIEW_KEYSEQ_PENDING,   /* a group opened, or the next one down */
    RUBRAVIEW_KEYSEQ_CANCEL,    /* Esc or Q in a group: closed, nothing run */
    RUBRAVIEW_KEYSEQ_UP,        /* Backspace in a group: one level up (from the root's level, closed) */
    RUBRAVIEW_KEYSEQ_MISS,      /* the group has no such stroke: it stays open (the card says so) */
    RUBRAVIEW_KEYSEQ_IGNORED,   /* auto-repeat or a modifier alone while a group is open */
} rubraview_keyseq_kind_t;

typedef struct rubraview_keyseq_result {
    rubraview_keyseq_kind_t kind;
    proven_u8str_view_t action;
    proven_u8str_view_t context;
    bool stay;
} rubraview_keyseq_result_t;

/** Whether a group is open. */
bool rubraview_keyseq_pending(const rubraview_keyseq_state_t *state);

/**
 * One stroke. The first context of `chain` that holds the key so far exactly gives its action; else the first that
 * holds a longer key starting with it opens (or goes down) the group. `autorepeat` is the key held down.
 */
rubraview_keyseq_result_t rubraview_keyseq_feed(const rubraview_keymap_t *keymap, const proven_u8str_view_t *chain, size_t chain_count,
                                                rubraview_keyseq_allow_fn allow, void *user, rubraview_keyseq_state_t *state,
                                                rubraview_key_combo_t stroke, bool autorepeat);

typedef struct rubraview_keyseq_choice {
    rubraview_key_stroke_t stroke;   /* the next stroke */
    bool group;                      /* it opens a group (then `label` is the group's name) */
    proven_u8str_view_t action;      /* else the action it runs, and where it is bound */
    proven_u8str_view_t context;
    proven_u8str_view_t label;
    bool repeat;                     /* the group stays open after it */
} rubraview_keyseq_choice_t;

/** The next strokes under `path`, as rubraview_keyseq_feed would take them, in letter order; returns how many (at most `cap`). */
size_t rubraview_keyseq_choices(const rubraview_keymap_t *keymap, const proven_u8str_view_t *chain, size_t chain_count,
                                rubraview_keyseq_allow_fn allow, void *user, rubraview_key_combo_t path,
                                rubraview_keyseq_choice_t *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_KEYSEQ_H */
