#ifndef RUBRAVIEW_FAVORITES_H
#define RUBRAVIEW_FAVORITES_H

#include "rubraview/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * The picker's own favourites (D-43; owner, 2026-09-28): folders the
 * reader starred, shown first on the places bar and kept in
 * favorites.ini beside history.ini, one `[favorite-N]` section with a
 * quoted `path` each (D-13's INI and TOML subset — a path cannot be a
 * key). In the order they were added, or as the reader moved them; each
 * may carry a `name` of the reader's own (owner, 2026-09-30).
 */

#define RUBRAVIEW_FAVORITES_MAX 32

/* R402.2 (D-428): what a favourite is, kept in its section as `kind = "folder"` or `"file"` from when it was added,
   so a list shows it without reading it. Not known: an entry from before, or a value this viewer does not know. */
enum { RUBRAVIEW_FAVORITE_KIND_UNKNOWN = 0, RUBRAVIEW_FAVORITE_KIND_FOLDER = 1, RUBRAVIEW_FAVORITE_KIND_FILE = 2 };

typedef struct rubraview_favorites {
    proven_u8str_view_t paths[RUBRAVIEW_FAVORITES_MAX];
    proven_u8str_view_t names[RUBRAVIEW_FAVORITES_MAX];   /* empty: the folder's own name is shown */
    uint8_t             kinds[RUBRAVIEW_FAVORITES_MAX];   /* RUBRAVIEW_FAVORITE_KIND_*, R402.2 */
    size_t count;
} rubraview_favorites_t;

rubraview_favorites_t rubraview_favorites_parse(proven_arena_t *arena, proven_u8str_view_t text);
proven_u8str_view_t rubraview_favorites_serialize(proven_arena_t *arena, const rubraview_favorites_t *favorites);

/* Whether the folder is starred, compared as Windows compares paths. */
bool rubraview_favorites_contains(const rubraview_favorites_t *favorites, proven_u8str_view_t path);

/*
 * The star pressed on `path`: added at the end, or removed if it was
 * there. True when it is a favourite afterwards. The PC page, an empty
 * path and a full list are refused. `path` is kept as given: it must
 * outlive the list (an arena slice).
 */
bool rubraview_favorites_toggle(proven_arena_t *arena, rubraview_favorites_t *favorites, proven_u8str_view_t path);

/* What the bar shows: the folder's own name, or a drive's letter. A slice of `path`. */
proven_u8str_view_t rubraview_favorites_label(proven_u8str_view_t path);

/* What the bar shows for favourite `index`: the reader's name for it, else the folder's. */
proven_u8str_view_t rubraview_favorites_title(const rubraview_favorites_t *favorites, size_t index);

/* A name of the reader's own (trimmed; empty gives the folder's name back).
   `name` must outlive the list. False when `index` is not a favourite. */
bool rubraview_favorites_rename(rubraview_favorites_t *favorites, size_t index, proven_u8str_view_t name);

/* Remove favourite at `index`, closing the gap. False when `index` is out of range. */
bool rubraview_favorites_remove(rubraview_favorites_t *favorites, size_t index);

/* Edit both `name` and full `path` of favourite `index`. Rejects empty, `"::"` virtual paths, and duplicates.
   Resets `kinds[index]` when the path changed. Strings must outlive the list. */
bool rubraview_favorites_edit(rubraview_favorites_t *favorites, size_t index,
                              proven_u8str_view_t name, proven_u8str_view_t path);

/* Favourite `from` moved to place `to` (both within the list), the others
   closing up behind it. False when either is out of range. */
bool rubraview_favorites_move(rubraview_favorites_t *favorites, size_t from, size_t to);

/* R359 (owner, 2026-11-26: "즐겨찾기에서 폴더가 목록 위쪽에, 아래에는 파일들이"): the folders (`is_folder[i]`) moved
   above the files, each kind keeping its own order, names with their paths. True when the order changed. */
bool rubraview_favorites_group(rubraview_favorites_t *favorites, const bool *is_folder);

/* R402: a favourite not asked about (a network place, or one that cannot be reached now) taken by its name: a folder
   when its last part has no extension, a drive's or a server's root a folder too. */
bool rubraview_favorites_named_folder(proven_u8str_view_t path);

/* The index of `path` (compared as Windows compares paths), or `count` when it is not a favourite. */
size_t rubraview_favorites_find(const rubraview_favorites_t *favorites, proven_u8str_view_t path);

/* R402.2: what `path` was found to be (RUBRAVIEW_FAVORITE_KIND_FOLDER or _FILE; anything else changes nothing). True
   when that changed the favourite. */
bool rubraview_favorites_set_kind(rubraview_favorites_t *favorites, proven_u8str_view_t path, int kind);

/*
 * RV-395: one change, made to the list as favorites.ini holds it now: the favourite is found by its path, never by the
 * row it had in an older copy, so what another window added meanwhile is neither lost nor hit in its place.
 */
typedef enum rubraview_favorites_what {
    RUBRAVIEW_FAVORITES_REMOVE = 0,
    RUBRAVIEW_FAVORITES_MOVE,     /* to the place of `to`; to the end when that one is gone */
    RUBRAVIEW_FAVORITES_RENAME,   /* `name` */
    RUBRAVIEW_FAVORITES_EDIT,     /* `name`, and `to` its new path */
    RUBRAVIEW_FAVORITES_KIND,     /* `kind` */
    RUBRAVIEW_FAVORITES_KINDS,    /* the kinds of `known`, for those not known yet; `path` unused */
} rubraview_favorites_what_t;

typedef struct rubraview_favorites_change {
    rubraview_favorites_what_t what;
    proven_u8str_view_t path, to, name;
    int kind;
    const rubraview_favorites_t *known;
} rubraview_favorites_change_t;

typedef enum rubraview_favorites_result {
    RUBRAVIEW_FAVORITES_CHANGED = 0,
    RUBRAVIEW_FAVORITES_SAME,          /* already so: nothing to write */
    RUBRAVIEW_FAVORITES_GONE,          /* `path` is no favourite any more */
    RUBRAVIEW_FAVORITES_REFUSED,       /* the new path is another favourite's, or none */
    RUBRAVIEW_FAVORITES_NOT_WRITTEN,   /* the caller's: changed, but the file could not be written */
} rubraview_favorites_result_t;

rubraview_favorites_result_t rubraview_favorites_apply(rubraview_favorites_t *favorites, const rubraview_favorites_change_t *change);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_FAVORITES_H */
