/*
 * RV-378 (R411.13): the undo history's file calls through the PAL (`rubraview_fhist_fs_t`), shared by the viewer
 * (undohist.c: a press) and a job's process (jobproc.c: a large entry undone there). `ctx` is an arena for the one
 * call that needs one (a folder's stat).
 */
#include "app.h"
#include "rubraview/fhistory.h"

static bool hf_move(void *ctx, const char *from, const char *to) {
    proven_arena_t *arena = ctx;
    if (rubraview_pal_fs_move(cstr(from), cstr(to))) return true;
    proven_u8str_view_t back = rubraview_path_dirname(cstr(to));   /* RV-329: a folder moved file by file left none to go back into */
    if (back.size > 0 && !rubraview_pal_fs_exists(back) && rubraview_pal_fs_make_dirs(back) && rubraview_pal_fs_move(cstr(from), cstr(to)))
        return true;
    rubraview_fs_entry_t there;   /* a folder to another drive: copied whole, the one it came from to the Recycle Bin */
    if (arena && rubraview_pal_fs_stat(arena, cstr(from), &there) && there.is_directory && !rubraview_pal_fs_exists(cstr(to)) &&
        rubraview_pal_fs_copy_tree(cstr(from), cstr(to)))
        return rubraview_pal_fs_recycle(cstr(from));
    return false;
}
static bool hf_exists(void *ctx, const char *path) { (void)ctx; return rubraview_pal_fs_exists(cstr(path)); }
static bool hf_identity(void *ctx, const char *path, rubraview_fhist_id_t *out) { (void)ctx; return rubraview_pal_fs_identity(cstr(path), out); }
static bool hf_recycle(void *ctx, const char *path, char *bin, size_t cap) {
    (void)ctx;
    bin[0] = '\0';
    if (!rubraview_pal_fs_recycle(cstr(path))) return false;
    if (!rubraview_pal_fs_recycle_was_delete()) (void)rubraview_pal_fs_recycled_where(bin, cap);
    return true;
}
static bool hf_restore(void *ctx, const char *bin, const char *to) { (void)ctx; return rubraview_pal_fs_bin_restore(cstr(bin), cstr(to)); }
static bool hf_remove_dir(void *ctx, const char *path) {   /* Windows refuses a folder with anything in it, hidden files too */
    (void)ctx;
    const rubraview_fileop_fs_t *fs = rubraview_pal_fileop_fs();
    return fs && fs->remove_empty_dir && fs->remove_empty_dir(fs->ctx, path);
}
static bool hf_make_dir(void *ctx, const char *path) { (void)ctx; return rubraview_pal_fs_make_dirs(cstr(path)); }
static bool hf_remove(void *ctx, const char *path) { (void)ctx; return rubraview_pal_fs_delete(cstr(path)); }

rubraview_fhist_fs_t fhist_fs_platform(proven_arena_t *arena) {
    return (rubraview_fhist_fs_t){ arena, hf_move, hf_exists, hf_identity, hf_recycle, hf_restore, hf_remove_dir, hf_make_dir, hf_remove };
}
