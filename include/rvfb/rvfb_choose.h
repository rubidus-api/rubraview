#ifndef RVFB_CHOOSE_H
#define RVFB_CHOOSE_H

#include "rvfb_browser.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Headless L2 File/Folder/Save Chooser logic (`rvfb_choose_*`): decides visible
 * entries against filter patterns, validates/normalizes Save filenames, and
 * resolves selection results across FOLDER / FILE / FILES / SAVE modes.
 */

#define RVFB_CHOOSE_MAX_FILTERS 16

typedef enum rvfb_choose_mode {
    RVFB_CHOOSE_FOLDER = 1,
    RVFB_CHOOSE_FILE   = 2,
    RVFB_CHOOSE_FILES  = 3,
    RVFB_CHOOSE_SAVE   = 4
} rvfb_choose_mode_t;

typedef struct rvfb_choose_filter {
    proven_u8str_view_t name;
    proven_u8str_view_t pattern;
} rvfb_choose_filter_t;

typedef struct rvfb_choose_spec {
    rvfb_choose_mode_t   mode;
    rvfb_choose_filter_t filters[RVFB_CHOOSE_MAX_FILTERS];
    size_t               filter_count;
    size_t               active_filter;
    proven_u8str_view_t  default_name;
} rvfb_choose_spec_t;

typedef enum rvfb_choose_action {
    RVFB_CHOOSE_NONE = 0,
    RVFB_CHOOSE_ENTER_DIR,
    RVFB_CHOOSE_ACCEPT,
    RVFB_CHOOSE_INVALID_NAME,
    RVFB_CHOOSE_NEED_TARGET
} rvfb_choose_action_t;

/** True when `spec` should list an entry (dirs always shown; files filtered unless FOLDER mode). */
bool rvfb_choose_allows(const rvfb_choose_spec_t *spec, proven_u8str_view_t name, bool is_dir);

/** Validate & normalize SAVE filename, appending `pattern`'s first extension when needed; 0 on invalid name. */
size_t rvfb_choose_save_name(proven_u8str_view_t typed, proven_u8str_view_t pattern, char *out, size_t cap);

/**
 * Evaluate confirm/open on `b` under `spec`.
 * On `RVFB_CHOOSE_ACCEPT`, writes up to `out_cap` accepted NUL-terminated path views into `out_arena`/`out_paths`
 * and sets `*out_count`. For `SAVE`, `typed_save_name` is combined with `b->dir`.
 */
rvfb_choose_action_t rvfb_choose_accept(const rvfb_browser_t *b, const rvfb_choose_spec_t *spec,
                                        proven_u8str_view_t typed_save_name, proven_arena_t *out_arena,
                                        proven_u8str_view_t *out_paths, size_t out_cap, size_t *out_count);

#ifdef __cplusplus
}
#endif

#endif /* RVFB_CHOOSE_H */
