#include "rvfb_fs.h"
#include "rvfb_path.h"
#include "proven/fs.h"
#include "proven/fs_ops.h"
#include "proven/fs_walk.h"

/*
 * Default L1 FS backend on the public calls of `proven` alone (RV-390 phase 3): nothing of its private layer, which may
 * change without notice. What they promise is what a program that takes rvfb gets: copies staged beside their name and
 * renamed when whole, a taken name refused by the system itself, links never entered, read-only files kept.
 */

static proven_allocator_t heap(void) { return proven_heap_allocator(); }

/* A path handed out: in the caller's arena, and with a NUL after it (proven's own text has none). */
static proven_u8str_view_t fb_keep(proven_arena_t *arena, proven_u8str_view_t text) {
    proven_result_mem_mut_t r = proven_arena_alloc(arena, text.size + 1);
    if (!proven_is_ok(r.err)) return PROVEN_LIT("");
    if (text.size > 0) proven_sys_mem_copy(r.value.ptr, text.ptr, text.size);
    r.value.ptr[text.size] = '\0';
    return (proven_u8str_view_t){ (const proven_byte_t *)r.value.ptr, text.size };
}

static proven_u8str_view_t fb_keep_owned(proven_arena_t *arena, proven_result_u8str_t text) {
    if (!proven_is_ok(text.err)) return PROVEN_LIT("");
    proven_u8str_view_t kept = fb_keep(arena, proven_u8str_as_view(&text.value));
    proven_u8str_destroy(heap(), &text.value);
    return kept;
}

static rvfb_err_t fb_err(proven_err_t err) {
    switch (err) {
        case PROVEN_OK:                return RVFB_OK;
        case PROVEN_ERR_NOMEM:         return RVFB_ERR_NOMEM;
        case PROVEN_ERR_NOT_FOUND:     return RVFB_ERR_NOT_FOUND;
        case PROVEN_ERR_EXISTS:        return RVFB_ERR_EXISTS;
        case PROVEN_ERR_PERMISSION:    return RVFB_ERR_DENIED;
        case PROVEN_ERR_NO_SPACE:      return RVFB_ERR_NO_SPACE;
        case PROVEN_ERR_CANCELLED:     return RVFB_ERR_CANCELLED;
        case PROVEN_ERR_INVALID_ARG:   return RVFB_ERR_INVALID;
        case PROVEN_ERR_INVALID_STATE:
        case PROVEN_ERR_UNSUPPORTED:   return RVFB_ERR_UNSUPPORTED;
        default:                       return RVFB_ERR_IO;
    }
}

static bool fb_is_remote_impl(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    bool remote = false;
    return path.size > 0 && proven_is_ok(proven_fs_is_remote(heap(), path, &remote)) && remote;
}

static bool fb_stat_impl(void *ctx, proven_arena_t *arena, proven_u8str_view_t path, rvfb_entry_t *out_entry) {
    (void)ctx;
    if (path.size == 0 || !out_entry) return false;
    proven_fs_stat_t st = {0};
    if (!proven_is_ok(proven_fs_stat(heap(), path, &st))) return false;
    proven_u8str_view_t kept = arena ? fb_keep(arena, path) : path;
    if (kept.size == 0) return false;
    bool dir = st.type == PROVEN_FS_TYPE_DIR;
    *out_entry = (rvfb_entry_t){
        .name = rvfb_path_basename(kept), .path = kept, .size_bytes = dir ? 0u : (uint64_t)st.size,
        .mtime = (int64_t)st.modified_at, .ctime = (int64_t)(st.created_at ? st.created_at : st.changed_at), .is_dir = dir,
    };
    return true;
}

static bool fb_exists_impl(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    proven_fs_stat_t st = {0};
    return path.size > 0 && proven_is_ok(proven_fs_stat(heap(), path, &st));
}

/* A name that is not text is left out alone, not the folder with it. A link shows what it points to. */
static rvfb_listing_t fb_list_dir_impl(void *ctx, proven_arena_t *arena, proven_u8str_view_t dir_path) {
    (void)ctx;
    rvfb_listing_t out = {0};
    if (!arena || dir_path.size == 0) return out;
    proven_fs_listing_t raw = {0};
    if (!proven_is_ok(proven_fs_listing_read(heap(), dir_path,
                                             PROVEN_FS_DIR_OPT_TIMES | PROVEN_FS_DIR_OPT_SIZE | PROVEN_FS_DIR_OPT_FOLLOW |
                                             PROVEN_FS_DIR_OPT_SKIP_BAD_NAMES, &raw))) return out;
    proven_result_mem_mut_t mem = { .err = PROVEN_ERR_NOT_FOUND };
    if (raw.count > 0) mem = rvfb_arena_array(arena, raw.count, sizeof(rvfb_entry_t));
    if (proven_is_ok(mem.err)) {
        out.entries = (rvfb_entry_t *)(void *)mem.value.ptr;
        for (size_t i = 0; i < raw.count; ++i) {
            const proven_fs_item_t *it = &raw.items[i];
            proven_u8str_view_t full = rvfb_path_join(arena, dir_path, it->name);
            if (full.size == 0) break;
            bool dir = it->type == PROVEN_FS_TYPE_DIR;
            out.entries[out.count++] = (rvfb_entry_t){
                .name = { .ptr = full.ptr + full.size - it->name.size, .size = it->name.size },
                .path = full,
                .size_bytes = dir ? 0u : (uint64_t)it->size,
                .mtime = (int64_t)it->mtime, .ctime = (int64_t)it->ctime,
                .is_dir = dir, .is_symlink = it->is_symlink,
            };
        }
    }
    proven_fs_listing_destroy(heap(), &raw);
    return out;
}

static proven_u8str_view_t fb_absolute_impl(void *ctx, proven_arena_t *arena, proven_u8str_view_t path) {
    (void)ctx;
    if (!arena || path.size == 0) return PROVEN_LIT("");
    return fb_keep_owned(arena, proven_fs_absolute(heap(), path));
}

static bool fb_mkdir_p_impl(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    return path.size > 0 && proven_is_ok(proven_fs_mkdir_all(heap(), path));
}

/* A taken name is refused, in the step that would take it. */
static bool fb_move_impl(void *ctx, proven_u8str_view_t from, proven_u8str_view_t to) {
    (void)ctx;
    proven_fs_op_opts_t opts = { .flags = PROVEN_FS_OP_ALLOW_CROSS_VOLUME };
    return proven_is_ok(proven_fs_move(heap(), from, to, &opts));
}

static bool fb_copy_file_impl(void *ctx, proven_u8str_view_t from, proven_u8str_view_t to) {
    (void)ctx;
    return proven_is_ok(proven_fs_copy_file(heap(), from, to, NULL));
}

static bool fb_copy_tree_impl(void *ctx, proven_u8str_view_t from, proven_u8str_view_t to) {
    (void)ctx;
    proven_fs_op_opts_t opts = { .links = PROVEN_FS_LINKS_COPY_OR_SKIP };
    return proven_is_ok(proven_fs_copy_tree(heap(), from, to, &opts));
}

/* Many into one folder (D-448): each name decided by the system, a file replaced only by a copy that is whole. */
static rvfb_ops_summary_t fb_transfer_impl(void *ctx, const proven_u8str_view_t *sources, size_t count,
                                           proven_u8str_view_t dest_dir, bool move, rvfb_clash_policy_t clash) {
    (void)ctx;
    rvfb_ops_summary_t s = {0};
    if (count == 0) return s;
    proven_fs_each_t *each = count > SIZE_MAX / sizeof(*each) ? NULL : (proven_fs_each_t *)rvfb_alloc(heap(), count * sizeof(*each));
    if (!each) { s.failed = count; s.last_err = RVFB_ERR_NOMEM; return s; }
    proven_sys_mem_zero(each, count * sizeof(*each));
    proven_fs_op_opts_t opts = { .links = PROVEN_FS_LINKS_COPY_OR_SKIP, .flags = move ? PROVEN_FS_OP_ALLOW_CROSS_VOLUME : 0u };
    switch (clash) {
        case RVFB_CLASH_SKIP:        opts.clash = PROVEN_FS_CLASH_SKIP; break;
        case RVFB_CLASH_OVERWRITE:   opts.clash = PROVEN_FS_CLASH_OVERWRITE; break;
        case RVFB_CLASH_RENAME_FREE: opts.clash = PROVEN_FS_CLASH_RENAME_FREE; break;
        default:                     opts.clash = PROVEN_FS_CLASH_FAIL; break;
    }
    proven_size_t done = 0;
    proven_err_t whole = move ? proven_fs_move_each(heap(), sources, count, dest_dir, &opts, each, &done)
                              : proven_fs_copy_each(heap(), sources, count, dest_dir, &opts, each, &done);
    (void)whole;   /* the first failure's; each item has its own */
    for (size_t i = 0; i < count; ++i) {
        s.links_left_out += each[i].rec.links_left_out;
        if (each[i].skipped || (move && each[i].err == PROVEN_ERR_INVALID_ARG && rvfb_path_same(rvfb_path_dirname(sources[i]), dest_dir)))
            s.skipped++;   /* moved to where it is: nothing to do */
        else if (proven_is_ok(each[i].err)) s.succeeded++;
        else { s.failed++; s.last_err = fb_err(each[i].err); }
    }
    proven_fs_each_release(opts.rec_alloc, each, count);
    rvfb_free(heap(), each);
    return s;
}

/* A file or a link; proven_fs_remove would take an empty folder too. */
static bool fb_remove_file_impl(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    if (path.size == 0) return false;
    proven_result_u8str_t link = proven_fs_readlink(heap(), path);
    if (proven_is_ok(link.err)) {
        proven_u8str_destroy(heap(), &link.value);
    } else {
        proven_fs_stat_t st = {0};
        if (!proven_is_ok(proven_fs_stat(heap(), path, &st)) || st.type == PROVEN_FS_TYPE_DIR) return false;
    }
    return proven_is_ok(proven_fs_remove(heap(), path));
}

static bool fb_remove_dir_impl(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    return path.size > 0 && proven_is_ok(proven_fs_rmdir(heap(), path));
}

static bool fb_delete_tree_impl(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    return path.size > 0 && proven_is_ok(proven_fs_remove_tree(heap(), path, NULL));
}

static proven_u8str_view_t fb_read_file_impl(void *ctx, proven_arena_t *arena, proven_u8str_view_t path, size_t max_bytes) {
    (void)ctx;
    if (!arena || path.size == 0) return PROVEN_LIT("");
    proven_result_mem_mut_t got = proven_fs_read_all_bounded(heap(), path, max_bytes);
    if (!proven_is_ok(got.err)) return PROVEN_LIT("");
    proven_u8str_view_t kept = fb_keep(arena, (proven_u8str_view_t){ got.value.ptr, got.value.size });
    if (got.value.ptr) rvfb_free(heap(), got.value.ptr);
    return kept;
}

static bool fb_write_file_atomic_impl(void *ctx, proven_u8str_view_t path, proven_u8str_view_t contents) {
    (void)ctx;
    return path.size > 0 &&
           proven_is_ok(proven_fs_write_file_atomic(heap(), path, (proven_mem_view_t){ contents.ptr, contents.size }));
}

static proven_u8str_view_t fb_known_dir_impl(void *ctx, proven_arena_t *arena, rvfb_known_dir_t kind) {
    (void)ctx;
    static const proven_fs_known_dir_kind_t KINDS[RVFB_DIR_COUNT] = {
        [RVFB_DIR_HOME]      = PROVEN_FS_KNOWN_HOME,
        [RVFB_DIR_DESKTOP]   = PROVEN_FS_KNOWN_DESKTOP,
        [RVFB_DIR_DOCUMENTS] = PROVEN_FS_KNOWN_DOCUMENTS,
        [RVFB_DIR_DOWNLOADS] = PROVEN_FS_KNOWN_DOWNLOADS,
        [RVFB_DIR_PICTURES]  = PROVEN_FS_KNOWN_PICTURES,
        [RVFB_DIR_VIDEOS]    = PROVEN_FS_KNOWN_VIDEOS,
        [RVFB_DIR_MUSIC]     = PROVEN_FS_KNOWN_MUSIC,
        [RVFB_DIR_CONFIG]    = PROVEN_FS_KNOWN_CONFIG,
        [RVFB_DIR_CACHE]     = PROVEN_FS_KNOWN_CACHE,
    };
    if (!arena || (size_t)kind >= RVFB_DIR_COUNT) return PROVEN_LIT("");
    return fb_keep_owned(arena, proven_fs_known_dir(heap(), KINDS[kind]));
}

/* The reader's own folders, then the drives (elsewhere the mounts); a drive is not asked anything, it may be away. */
static rvfb_listing_t fb_list_places_impl(void *ctx, proven_arena_t *arena) {
    rvfb_listing_t out = {0};
    if (!arena) return out;
    static const rvfb_known_dir_t DIRS[] = {
        RVFB_DIR_HOME, RVFB_DIR_DESKTOP, RVFB_DIR_DOCUMENTS, RVFB_DIR_DOWNLOADS,
        RVFB_DIR_PICTURES, RVFB_DIR_VIDEOS, RVFB_DIR_MUSIC
    };
    enum { OWN = sizeof(DIRS) / sizeof(DIRS[0]) };
    proven_fs_root_list_t roots = {0};
    if (!proven_is_ok(proven_fs_roots(heap(), &roots))) roots = (proven_fs_root_list_t){0};
    proven_result_mem_mut_t mem = rvfb_arena_array(arena, OWN + roots.count, sizeof(rvfb_entry_t));
    if (proven_is_ok(mem.err)) {
        out.entries = (rvfb_entry_t *)(void *)mem.value.ptr;
        for (size_t i = 0; i < OWN; ++i) {
            proven_u8str_view_t p = fb_known_dir_impl(ctx, arena, DIRS[i]);
            rvfb_entry_t st = {0};
            if (p.size > 0 && fb_stat_impl(ctx, arena, p, &st) && st.is_dir) out.entries[out.count++] = st;
        }
        for (size_t i = 0; i < roots.count; ++i) {
            const proven_fs_root_t *r = &roots.items[i];
            proven_u8str_view_t path = fb_keep(arena, r->path);
            if (path.size == 0) continue;
            out.entries[out.count++] = (rvfb_entry_t){
                .name = r->label.size > 0 ? fb_keep(arena, r->label) : path, .path = path, .is_dir = true,
                .is_remote = r->kind == PROVEN_FS_ROOT_REMOTE,
            };
        }
    }
    proven_fs_roots_destroy(heap(), &roots);
    if (out.count == 0) out.entries = NULL;
    return out;
}

static bool fb_free_space_impl(void *ctx, proven_u8str_view_t path, uint64_t *out_bytes) {
    (void)ctx;
    proven_fs_statfs_t st = {0};
    if (path.size == 0 || !out_bytes || !proven_is_ok(proven_fs_statfs(heap(), path, &st))) return false;
    *out_bytes = (uint64_t)st.avail_bytes;
    return true;
}

/* Never deleted for good in place of the trash: without one it is false and the file stays. */
static bool fb_trash_impl(void *ctx, proven_u8str_view_t path, bool *out_deleted_permanently) {
    (void)ctx;
    if (out_deleted_permanently) *out_deleted_permanently = false;
    return path.size > 0 && proven_is_ok(proven_fs_trash(heap(), path, NULL));
}

static bool fb_has_trash_impl(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    bool has = false;
    return path.size > 0 && proven_is_ok(proven_fs_has_trash(heap(), path, &has)) && has;
}

rvfb_fs_vtable_t rvfb_fs_proven_default(void) {
    return (rvfb_fs_vtable_t){
        .ctx               = NULL,
        .list_dir          = fb_list_dir_impl,
        .stat              = fb_stat_impl,
        .exists            = fb_exists_impl,
        .absolute          = fb_absolute_impl,
        .mkdir_p           = fb_mkdir_p_impl,
        .move              = fb_move_impl,
        .copy_file         = fb_copy_file_impl,
        .remove_file       = fb_remove_file_impl,
        .remove_dir        = fb_remove_dir_impl,
        .read_file         = fb_read_file_impl,
        .write_file_atomic = fb_write_file_atomic_impl,
        .list_places       = fb_list_places_impl,
        .known_dir         = fb_known_dir_impl,
        .is_remote         = fb_is_remote_impl,
        .free_space        = fb_free_space_impl,
        .copy_tree         = fb_copy_tree_impl,
        .delete_tree       = fb_delete_tree_impl,
        .trash             = fb_trash_impl,
        .has_trash         = fb_has_trash_impl,
        .transfer          = fb_transfer_impl,
    };
}
