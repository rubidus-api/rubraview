#ifndef RUBRAVIEW_KEYCARD_H
#define RUBRAVIEW_KEYCARD_H

#include "rubraview/keyseq.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * R432 (RFC-0013 §5.4): the guide card of an open key group, as text and a grid; pure, so the app only draws it.
 * Its cells are rubraview_keyseq_choices' next strokes in letter order, laid out row by row.
 */

typedef struct rubraview_keycard_cell {
    char key[32];                      /* the stroke as keymap.ini writes it: "C", "Shift+T" */
    rubraview_key_stroke_t stroke;
    bool group;                        /* it opens a group, named `label` */
    bool repeat;                       /* the group stays open after it */
    proven_u8str_view_t action;        /* what it runs (empty for a group) */
    proven_u8str_view_t label;
} rubraview_keycard_cell_t;

typedef struct rubraview_keycard_grid {
    size_t columns, rows;
} rubraview_keycard_grid_t;

/** The cells of `choices` (at most `cap`); returns how many. */
size_t rubraview_keycard_cells(const rubraview_keyseq_choice_t *choices, size_t count, rubraview_keycard_cell_t *out, size_t cap);

/** The path pressed so far, "G › C", into `buf`. */
proven_u8str_view_t rubraview_keycard_path(char *buf, size_t cap, rubraview_key_combo_t path);

/** The name of the open group: its own label, or its root's, or empty. */
proven_u8str_view_t rubraview_keycard_title(const rubraview_keymap_t *keymap, rubraview_key_combo_t path);

/** As many columns of `cell_width` as fit `width` (at least one, at most `max_columns` and `count`), and the rows. */
rubraview_keycard_grid_t rubraview_keycard_grid(size_t count, double width, double cell_width, size_t max_columns);

/** The cell at (`x`, `y`) from the grid's top left, cells `cell_width` by `cell_height`, row by row; SIZE_MAX outside
    the grid or past the last cell. */
size_t rubraview_keycard_cell_at(rubraview_keycard_grid_t grid, size_t count, double x, double y, double cell_width, double cell_height);

/** The folders card's row a folder action reaches: 0 for `copy_to_default` / `move_to_default`, 1..9 for
    `copy_to_1`..`copy_to_9` / `move_to_1`..`move_to_9`, -1 for any other action (R432, D-440). */
int rubraview_keycard_folder_row(proven_u8str_view_t action);

/** An action's words cut short for a card cell, in place: up to the first "(", ";", "," or, unless `after_colon`,
    ":"; with `after_colon` what follows the first ":" ("A file turn: exactly one file on" -> "exactly one file on"),
    for two leaves whose short words would read the same. Trailing spaces go; `from` bytes at the start (a mark)
    are kept. Returns the new length; `text[len]` is 0. */
size_t rubraview_keycard_short_words(char *text, size_t len, size_t from, bool after_colon);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_KEYCARD_H */
