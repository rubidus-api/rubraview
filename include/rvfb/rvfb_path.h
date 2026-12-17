#ifndef RVFB_PATH_H
#define RVFB_PATH_H

#include "rvfb_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Pure path, breadcrumb, filter, sort, and formatting helpers. */

typedef struct rvfb_breadcrumb {
    proven_u8str_view_t label;
    proven_u8str_view_t prefix;
} rvfb_breadcrumb_t;

typedef struct rvfb_breadcrumbs {
    rvfb_breadcrumb_t items[RVFB_MAX_CRUMBS];
    size_t            count;
} rvfb_breadcrumbs_t;

bool rvfb_path_is_places(proven_u8str_view_t dir);
bool rvfb_path_is_recent(proven_u8str_view_t dir);
bool rvfb_path_is_desktop(proven_u8str_view_t dir);

proven_u8str_view_t rvfb_path_basename(proven_u8str_view_t path);
proven_u8str_view_t rvfb_path_dirname(proven_u8str_view_t path);
proven_u8str_view_t rvfb_path_ext(proven_u8str_view_t name);
proven_u8str_view_t rvfb_path_join(proven_arena_t *arena, proven_u8str_view_t dir, proven_u8str_view_t name);
bool rvfb_path_same(proven_u8str_view_t a, proven_u8str_view_t b);
bool rvfb_path_name_ok(proven_u8str_view_t name);

/** Parent folder (`::pc` from a root, empty from `::pc` or empty path). */
proven_u8str_view_t rvfb_path_parent(proven_u8str_view_t dir);

/** Normalize user-typed path (strips outer quotes/spaces, expands relative path against `current`). */
proven_u8str_view_t rvfb_path_typed_clean(proven_arena_t *arena, proven_u8str_view_t typed, proven_u8str_view_t current);

/** Segment `path` into clickable breadcrumb chips starting with PC/Recent/Desktop or root. */
rvfb_breadcrumbs_t rvfb_path_breadcrumbs(proven_u8str_view_t path);

/** Index of entry in `listing` matching or containing `was` (or `RVFB_NO_INDEX`). */
size_t rvfb_path_came_from(const rvfb_listing_t *listing, proven_u8str_view_t was);

/** Multi-word ASCII case-insensitive substring match (`words` split on space, tab, U+3000). */
bool rvfb_name_holds_words(proven_u8str_view_t name, proven_u8str_view_t words);

/** `;`-separated glob pattern match (`"*.jpg;*.png"`, `*` and `?` wildcards, ASCII case-insensitive). */
bool rvfb_glob_match(proven_u8str_view_t name, proven_u8str_view_t pattern_list);

/** Natural string compare (digit runs compared numerically; ASCII letters folded). */
int rvfb_natural_cmp(proven_u8str_view_t a, proven_u8str_view_t b);

/** Sort indices 0..listing->count-1 into `order` respecting `key`, `descending`, `folders_first`. */
void rvfb_sort_order(const rvfb_listing_t *listing, rvfb_sort_key_t key, bool descending, bool folders_first, size_t *order);

/** Stably partition `listing` into folders/files (or files/folders) in `order`. */
void rvfb_partition_order(const rvfb_listing_t *listing, bool folders_first, size_t *order);

size_t rvfb_size_text(char *buf, size_t cap, uint64_t bytes);
size_t rvfb_type_text(char *buf, size_t cap, proven_u8str_view_t name, bool is_dir);

#ifdef __cplusplus
}
#endif

#endif /* RVFB_PATH_H */
