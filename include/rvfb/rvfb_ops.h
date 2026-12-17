#ifndef RVFB_OPS_H
#define RVFB_OPS_H

#include "rvfb_fs.h"
#include "rvfb_path.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Headless L2 Lightweight File Operations & Undo/Redo Journal (`rvfb_ops_*`):
 * create directory, rename, conflict-safe copy/move, trash/delete, and
 * reversible history ring over `rvfb_fs_vtable_t`.
 */

typedef enum rvfb_clash_policy {
    RVFB_CLASH_FAIL = 0,
    RVFB_CLASH_SKIP,
    RVFB_CLASH_OVERWRITE,
    RVFB_CLASH_RENAME_FREE
} rvfb_clash_policy_t;

typedef struct rvfb_ops_summary {
    size_t     succeeded;
    size_t     skipped;
    size_t     failed;
    rvfb_err_t last_err;
} rvfb_ops_summary_t;

/** Generate an unused sibling path under `dir` matching `base_name` (e.g. `name (2).ext`). */
size_t rvfb_ops_free_name(const rvfb_fs_vtable_t *fs, proven_u8str_view_t dir, proven_u8str_view_t base_name,
                          char *out, size_t cap);

rvfb_err_t rvfb_ops_mkdir(const rvfb_fs_vtable_t *fs, proven_arena_t *scratch,
                          proven_u8str_view_t parent_dir, proven_u8str_view_t folder_name,
                          proven_u8str_view_t *out_created_path);

rvfb_err_t rvfb_ops_rename(const rvfb_fs_vtable_t *fs, proven_arena_t *scratch,
                           proven_u8str_view_t src_path, proven_u8str_view_t new_name,
                           proven_u8str_view_t *out_new_path);

rvfb_ops_summary_t rvfb_ops_delete(const rvfb_fs_vtable_t *fs, const proven_u8str_view_t *paths, size_t count,
                                   bool use_trash);

rvfb_ops_summary_t rvfb_ops_copy_or_move(const rvfb_fs_vtable_t *fs, proven_arena_t *scratch,
                                         const proven_u8str_view_t *sources, size_t count,
                                         proven_u8str_view_t dest_dir, bool move, rvfb_clash_policy_t clash);

/* ---- Reversible Undo/Redo Ring ---- */

#define RVFB_UNDO_MAX 64

typedef enum rvfb_undo_kind {
    RVFB_UNDO_MKDIR = 1,
    RVFB_UNDO_RENAME,
    RVFB_UNDO_MOVE,
    RVFB_UNDO_COPY
} rvfb_undo_kind_t;

typedef struct rvfb_undo_entry {
    rvfb_undo_kind_t kind;
    char             src[RVFB_PATH_MAX];
    char             dst[RVFB_PATH_MAX];
    size_t           src_len;
    size_t           dst_len;
} rvfb_undo_entry_t;

typedef struct rvfb_undo {
    rvfb_undo_entry_t entries[RVFB_UNDO_MAX];
    size_t            count;
    size_t            cursor;
} rvfb_undo_t;

void rvfb_undo_init(rvfb_undo_t *u);
bool rvfb_undo_record(rvfb_undo_t *u, rvfb_undo_kind_t kind, proven_u8str_view_t src, proven_u8str_view_t dst);
bool rvfb_undo_can_undo(const rvfb_undo_t *u);
bool rvfb_undo_can_redo(const rvfb_undo_t *u);
rvfb_err_t rvfb_undo_step(rvfb_undo_t *u, const rvfb_fs_vtable_t *fs, proven_arena_t *scratch);
rvfb_err_t rvfb_redo_step(rvfb_undo_t *u, const rvfb_fs_vtable_t *fs, proven_arena_t *scratch);

#ifdef __cplusplus
}
#endif

#endif /* RVFB_OPS_H */
