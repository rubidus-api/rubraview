/*
 * Rubraview PAL Adapter for the standalone L1+L2 file browser module (`rvfb`).
 * Connects `rvfb_fs_vtable_t` to Rubraview's `rubraview_pal_fs_*`,
 * `rubraview_pal_net_*`, and wait-feedback hooks without polluting `src/fb/`.
 */
#include "app.h"
#include "rvfb/rvfb.h"

static rvfb_listing_t adapter_pack_listing(proven_arena_t *arena, const rubraview_fs_listing_t *src, bool remote) {
    rvfb_listing_t out = {0};
    if (!arena || !src || src->count == 0) return out;
    proven_result_mem_mut_t r = rvfb_arena_array(arena, src->count, sizeof(rvfb_entry_t));
    if (!proven_is_ok(r.err)) return out;
    out.entries = (rvfb_entry_t *)(void *)r.value.ptr;
    out.count = src->count;
    for (size_t i = 0; i < src->count; ++i) {
        const rubraview_fs_entry_t *e = &src->entries[i];
        out.entries[i] = (rvfb_entry_t){
            .name       = e->name,
            .path       = e->path,
            .size_bytes = e->size_bytes,
            .mtime      = e->mtime,
            .ctime      = e->ctime,
            .is_dir     = e->is_directory,
            .is_symlink = false,
            .is_remote  = remote,
            .user_flags = 0u,
        };
    }
    return out;
}

static rvfb_listing_t adapter_list_dir(void *ctx, proven_arena_t *arena, proven_u8str_view_t dir_path) {
    (void)ctx;
    rubraview_fs_listing_t raw = rubraview_pal_fs_list_dir(arena, dir_path);
    return adapter_pack_listing(arena, &raw, rubraview_pal_net_is_remote(dir_path));
}

static bool adapter_stat(void *ctx, proven_arena_t *arena, proven_u8str_view_t path, rvfb_entry_t *out_entry) {
    (void)ctx;
    if (!out_entry) return false;
    rubraview_fs_entry_t st = {0};
    if (!rubraview_pal_fs_stat(arena, path, &st)) return false;
    *out_entry = (rvfb_entry_t){
        .name       = st.name,
        .path       = st.path,
        .size_bytes = st.size_bytes,
        .mtime      = st.mtime,
        .ctime      = st.ctime,
        .is_dir     = st.is_directory,
        .is_symlink = false,
        .is_remote  = rubraview_pal_net_is_remote(path),
        .user_flags = 0u,
    };
    return true;
}

static bool adapter_exists(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    return rubraview_pal_fs_exists(path);
}

static proven_u8str_view_t adapter_absolute(void *ctx, proven_arena_t *arena, proven_u8str_view_t path) {
    (void)ctx;
    return rubraview_pal_fs_absolute(arena, path);
}

static bool adapter_mkdir_p(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    return rubraview_pal_fs_make_dirs(path);
}

static bool adapter_move(void *ctx, proven_u8str_view_t from, proven_u8str_view_t to) {
    (void)ctx;
    return rubraview_pal_fs_move(from, to);
}

static bool adapter_copy_file(void *ctx, proven_u8str_view_t from, proven_u8str_view_t to) {
    (void)ctx;
    return rubraview_pal_fs_copy(from, to);
}

static bool adapter_remove_file(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    return rubraview_pal_fs_delete(path);
}

static proven_u8str_view_t adapter_read_file(void *ctx, proven_arena_t *arena, proven_u8str_view_t path, size_t max_bytes) {
    (void)ctx;
    return rubraview_pal_fs_read_file(arena, path, max_bytes);
}

static bool adapter_write_file_atomic(void *ctx, proven_u8str_view_t path, proven_u8str_view_t contents) {
    (void)ctx;
    return rubraview_pal_fs_write_file_atomic(path, contents);
}

static rvfb_listing_t adapter_list_places(void *ctx, proven_arena_t *arena) {
    (void)ctx;
    rubraview_fs_listing_t raw = rubraview_pal_fs_list_places(arena);
    return adapter_pack_listing(arena, &raw, false);
}

static proven_u8str_view_t adapter_known_dir(void *ctx, proven_arena_t *arena, rvfb_known_dir_t kind) {
    (void)ctx;
    if (kind == RVFB_DIR_DESKTOP) return rubraview_pal_fs_desktop_dir(arena);
    rvfb_fs_vtable_t def = rvfb_fs_proven_default();
    return def.known_dir ? def.known_dir(NULL, arena, kind) : PROVEN_LIT("");
}

static bool adapter_is_remote(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    return rubraview_pal_net_is_remote(path);
}

static bool adapter_free_space(void *ctx, proven_u8str_view_t path, uint64_t *out_bytes) {
    (void)ctx;
    return rubraview_pal_fs_free_bytes(path, out_bytes);
}

static bool adapter_copy_tree(void *ctx, proven_u8str_view_t from, proven_u8str_view_t to) {
    (void)ctx;
    return rubraview_pal_fs_copy_tree(from, to);
}

static bool adapter_delete_tree(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    return rubraview_pal_fs_delete_tree(path);
}

static bool adapter_trash(void *ctx, proven_u8str_view_t path, bool *out_deleted_permanently) {
    (void)ctx;
    if (!rubraview_pal_fs_recycle(path)) return false;
    if (out_deleted_permanently) *out_deleted_permanently = rubraview_pal_fs_recycle_was_delete();
    return true;
}

static bool adapter_has_trash(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    return rubraview_pal_fs_has_bin(path);
}

static bool adapter_reach_remote(void *ctx, proven_u8str_view_t path, char *why, size_t why_cap) {
    app_state_t *app = (app_state_t *)ctx;
    if (app) return net_place_reach(app, path);
    rubraview_net_reach_t r = rubraview_pal_net_reach(NULL, path, why, why_cap);
    return r == RUBRAVIEW_NET_NOT_UNC || r == RUBRAVIEW_NET_OPEN || r == RUBRAVIEW_NET_LOGGED_IN;
}

static bool adapter_list_virtual(void *ctx, proven_arena_t *arena, proven_u8str_view_t dir, rvfb_listing_t *out) {
    (void)ctx;
    if (!out) return false;
    if (rvfb_path_is_desktop(dir)) {
        rubraview_fs_listing_t raw = rubraview_pal_fs_list_desktop(arena);
        *out = adapter_pack_listing(arena, &raw, false);
        return true;
    }
    return false;
}

static void adapter_wait_begin(void *ctx, proven_u8str_view_t title, proven_u8str_view_t detail) {
    app_state_t *app = (app_state_t *)ctx;
    if (!app) return;
    char prefix[160];
    if (rvfb_fmt(prefix, sizeof prefix, "{}", PROVEN_ARG(title)) > 0) {
        app_wait_begin(app, prefix, detail);
    }
}

static void adapter_wait_end(void *ctx) {
    app_state_t *app = (app_state_t *)ctx;
    if (app) app_wait_end(app);
}

rvfb_fs_vtable_t rubraview_fb_fs(app_state_t *app) {
    rvfb_fs_vtable_t def = rvfb_fs_proven_default();
    return (rvfb_fs_vtable_t){
        .ctx               = app,
        .list_dir          = adapter_list_dir,
        .stat              = adapter_stat,
        .exists            = adapter_exists,
        .absolute          = adapter_absolute,
        .mkdir_p           = adapter_mkdir_p,
        .move              = adapter_move,
        .copy_file         = adapter_copy_file,
        .remove_file       = adapter_remove_file,
        .remove_dir        = def.remove_dir,
        .read_file         = adapter_read_file,
        .write_file_atomic = adapter_write_file_atomic,
        .list_places       = adapter_list_places,
        .known_dir         = adapter_known_dir,
        .is_remote         = adapter_is_remote,
        .free_space        = adapter_free_space,
        .copy_tree         = adapter_copy_tree,
        .delete_tree       = adapter_delete_tree,
        .trash             = adapter_trash,
        .has_trash         = adapter_has_trash,
        .reach_remote      = adapter_reach_remote,
        .list_virtual      = adapter_list_virtual,
        .wait_begin        = adapter_wait_begin,
        .wait_end          = adapter_wait_end,
    };
}
