#ifndef RVFB_BROWSER_H
#define RVFB_BROWSER_H

#include "rvfb_fs.h"
#include "rvfb_path.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Headless L2 File Browser Controller (`rvfb_browser_t`): manages navigation,
 * back/forward history, virtual places, filtering, sorting, single/individual/range
 * and modifier selection (`Shift+Arrow`, `Ctrl`/`Shift+Click`), type-ahead, and
 * operand resolution without any GUI toolkit dependency.
 */

typedef struct rvfb_operand {
    bool   ticked;
    size_t one;   /* resolved single row when `ticked` is false, else RVFB_NO_INDEX */
} rvfb_operand_t;

typedef struct rvfb_browser_config {
    proven_allocator_t alloc;         /* zero -> proven_heap_allocator() */
    rvfb_fs_vtable_t   fs;            /* zero -> rvfb_fs_proven_default() */
    size_t             arena_bytes;   /* per double-buffered listing arena (0 -> 4 MiB) */
} rvfb_browser_config_t;

typedef struct rvfb_browser {
    proven_allocator_t alloc;
    rvfb_fs_vtable_t   fs;
    proven_arena_t     arenas[2];
    void              *arena_mem[2];
    size_t             arena_bytes;
    int                side;

    rvfb_listing_t     full;
    rvfb_listing_t     view;
    size_t            *view_to_full;
    bool              *full_selected;
    bool              *view_selected;

    char               dir_buf[RVFB_PATH_MAX];
    size_t             dir_len;
    proven_u8str_view_t dir;

    char               back_hist[RVFB_HIST_MAX][RVFB_PATH_MAX];
    size_t             back_len[RVFB_HIST_MAX];
    size_t             back_n;
    char               fwd_hist[RVFB_HIST_MAX][RVFB_PATH_MAX];
    size_t             fwd_len[RVFB_HIST_MAX];
    size_t             fwd_n;

    rvfb_sort_key_t    sort_key;
    bool               sort_desc;
    bool               folders_first;

    char               filter_buf[RVFB_FILTER_MAX];
    size_t             filter_len;

    size_t             focus;
    bool               focus_usable;
    size_t             anchor;
    rvfb_pick_mode_t   pick_mode;
    size_t             range_anchor;
    size_t             alone;
} rvfb_browser_t;

bool rvfb_browser_init(rvfb_browser_t *b, const rvfb_browser_config_t *cfg);
void rvfb_browser_free(rvfb_browser_t *b);

/** Navigate to `dir`; `record_history` pushes current folder onto Back stack and resets Forward. */
bool rvfb_browser_open(rvfb_browser_t *b, proven_u8str_view_t dir, bool record_history);
bool rvfb_browser_up(rvfb_browser_t *b);
bool rvfb_browser_back(rvfb_browser_t *b);
bool rvfb_browser_forward(rvfb_browser_t *b);
bool rvfb_browser_refresh(rvfb_browser_t *b);

bool rvfb_browser_can_back(const rvfb_browser_t *b);
bool rvfb_browser_can_forward(const rvfb_browser_t *b);

/** Update search filter (`NULL` / empty clears it), keeping focus on matching row and carrying ticks. */
bool rvfb_browser_set_filter(rvfb_browser_t *b, proven_u8str_view_t words);
void rvfb_browser_set_sort(rvfb_browser_t *b, rvfb_sort_key_t key, bool desc, bool folders_first);
void rvfb_browser_set_pick_mode(rvfb_browser_t *b, rvfb_pick_mode_t mode);

/** Move keyboard focus to `target` without changing ticks. */
void rvfb_browser_move_focus(rvfb_browser_t *b, size_t target);
/** Shift+Arrow / Page / Home / End range extension (additive across anchor -> target). */
bool rvfb_browser_range_key(rvfb_browser_t *b, size_t target);
/** Mouse click selection on `index` with modifier state. */
bool rvfb_browser_click(rvfb_browser_t *b, size_t index, bool ctrl, bool shift);
/** Toggle tick on `index`. */
bool rvfb_browser_toggle(rvfb_browser_t *b, size_t index);
/** Touch tap according to `b->pick_mode`; returns true when tap consumed as selection (vs activate/open). */
bool rvfb_browser_tap(rvfb_browser_t *b, size_t index);

size_t rvfb_browser_select_all(rvfb_browser_t *b, bool include_dirs);
void rvfb_browser_clear_selection(rvfb_browser_t *b);
bool rvfb_browser_type_ahead(rvfb_browser_t *b, char ch);

rvfb_operand_t rvfb_browser_operand(const rvfb_browser_t *b);
bool rvfb_browser_operand_has(const rvfb_browser_t *b, const rvfb_operand_t *op, size_t index);
void rvfb_browser_selection_metrics(const rvfb_browser_t *b, size_t *out_count, uint64_t *out_bytes);

#ifdef __cplusplus
}
#endif

#endif /* RVFB_BROWSER_H */
