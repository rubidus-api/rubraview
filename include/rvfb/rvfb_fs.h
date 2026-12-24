#ifndef RVFB_FS_H
#define RVFB_FS_H

#include "rvfb_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Abstract L1 Platform Abstraction Layer (`rvfb_fs_vtable_t`) decoupling
 * headless browser, chooser, and file-management controllers from host OS APIs
 * or application-specific features (SMB auth, Recycle Bin, virtual archives).
 *
 * The default implementation (`rvfb_fs_proven_default()`) uses only `proven`.
 */

typedef struct rvfb_fs_vtable {
    void *ctx;

    /* Required filesystem operations */
    rvfb_listing_t (*list_dir)(void *ctx, proven_arena_t *arena, proven_u8str_view_t dir_path);
    bool (*stat)(void *ctx, proven_arena_t *arena, proven_u8str_view_t path, rvfb_entry_t *out_entry);
    bool (*exists)(void *ctx, proven_u8str_view_t path);
    proven_u8str_view_t (*absolute)(void *ctx, proven_arena_t *arena, proven_u8str_view_t path);
    bool (*mkdir_p)(void *ctx, proven_u8str_view_t path);
    bool (*move)(void *ctx, proven_u8str_view_t from, proven_u8str_view_t to);
    bool (*copy_file)(void *ctx, proven_u8str_view_t from, proven_u8str_view_t to);
    bool (*remove_file)(void *ctx, proven_u8str_view_t path);
    bool (*remove_dir)(void *ctx, proven_u8str_view_t path);
    proven_u8str_view_t (*read_file)(void *ctx, proven_arena_t *arena, proven_u8str_view_t path, size_t max_bytes);
    bool (*write_file_atomic)(void *ctx, proven_u8str_view_t path, proven_u8str_view_t contents);

    /* Optional platform / application extensions (may be NULL) */
    rvfb_listing_t (*list_places)(void *ctx, proven_arena_t *arena);
    proven_u8str_view_t (*known_dir)(void *ctx, proven_arena_t *arena, rvfb_known_dir_t kind);
    bool (*is_remote)(void *ctx, proven_u8str_view_t path);
    bool (*free_space)(void *ctx, proven_u8str_view_t path, uint64_t *out_bytes);
    bool (*copy_tree)(void *ctx, proven_u8str_view_t from, proven_u8str_view_t to);
    bool (*delete_tree)(void *ctx, proven_u8str_view_t path);
    /* Many into one existing folder under a clash policy, each item on its own; NULL: rvfb_ops_copy_or_move does it by the
       calls above. */
    rvfb_ops_summary_t (*transfer)(void *ctx, const proven_u8str_view_t *sources, size_t count,
                                   proven_u8str_view_t dest_dir, bool move, rvfb_clash_policy_t clash);
    bool (*trash)(void *ctx, proven_u8str_view_t path, bool *out_deleted_permanently);
    bool (*has_trash)(void *ctx, proven_u8str_view_t path);
    bool (*reach_remote)(void *ctx, proven_u8str_view_t path, char *why, size_t why_cap);
    bool (*list_virtual)(void *ctx, proven_arena_t *arena, proven_u8str_view_t dir, rvfb_listing_t *out);
    bool (*filter_entry)(void *ctx, const rvfb_entry_t *entry);
    void (*wait_begin)(void *ctx, proven_u8str_view_t title, proven_u8str_view_t detail);
    void (*wait_end)(void *ctx);
} rvfb_fs_vtable_t;

/** Pure `proven` default FS backend (zero app or OS GUI headers). */
rvfb_fs_vtable_t rvfb_fs_proven_default(void);

#ifdef __cplusplus
}
#endif

#endif /* RVFB_FS_H */
