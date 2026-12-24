#include "rvfb_ops.h"

static bool fb_reach_dir(const rvfb_fs_vtable_t *fs, proven_u8str_view_t dir) {
    if (fs->reach_remote && fs->is_remote && fs->is_remote(fs->ctx, dir)) {
        char why[256] = {0};
        return fs->reach_remote(fs->ctx, dir, why, sizeof why);
    }
    return true;
}

static bool fb_copy_one(const rvfb_fs_vtable_t *fs, proven_u8str_view_t src, proven_u8str_view_t dst, bool is_dir) {
    if (is_dir) {
        if (fs->copy_tree) return fs->copy_tree(fs->ctx, src, dst);
        return false;
    }
    return fs->copy_file(fs->ctx, src, dst);
}

static bool fb_remove_one(const rvfb_fs_vtable_t *fs, proven_u8str_view_t path, bool is_dir) {
    if (is_dir) {
        if (fs->delete_tree) return fs->delete_tree(fs->ctx, path);
        return fs->remove_dir(fs->ctx, path);
    }
    return fs->remove_file(fs->ctx, path);
}

size_t rvfb_ops_free_name(const rvfb_fs_vtable_t *fs, proven_u8str_view_t dir, proven_u8str_view_t base_name,
                          char *out, size_t cap) {
    if (!fs || !fs->exists || !out || cap == 0 || dir.size == 0 || base_name.size == 0) return 0;
    proven_u8str_view_t ext = rvfb_path_ext(base_name);
    proven_u8str_view_t stem = { base_name.ptr, base_name.size - ext.size };
    char dir_c[RVFB_PATH_MAX], stem_c[256], ext_c[64];
    if (dir.size >= sizeof dir_c || stem.size >= sizeof stem_c || ext.size >= sizeof ext_c) return 0;
    proven_sys_mem_copy(dir_c, dir.ptr, dir.size); dir_c[dir.size] = '\0';
    proven_sys_mem_copy(stem_c, stem.ptr, stem.size); stem_c[stem.size] = '\0';
    if (ext.size) proven_sys_mem_copy(ext_c, ext.ptr, ext.size);
    ext_c[ext.size] = '\0';

    size_t dlen = dir.size;
    while (dlen > 1 && (dir_c[dlen - 1] == '/' || dir_c[dlen - 1] == '\\')) {
        if (dlen == 3 && dir_c[1] == ':') break;
        dlen--;
    }
    dir_c[dlen] = '\0';
    const char *sep = (dlen > 0 && (dir_c[dlen - 1] == '/' || dir_c[dlen - 1] == '\\')) ? "" : "/";

    for (unsigned idx = 1; idx < 10000; ++idx) {
        int n = idx == 1
              ? rvfb_fmt(out, cap, "{}{}{}{}", PROVEN_ARG(dir_c), PROVEN_ARG(sep), PROVEN_ARG(stem_c), PROVEN_ARG(ext_c))
              : rvfb_fmt(out, cap, "{}{}{} ({}){}", PROVEN_ARG(dir_c), PROVEN_ARG(sep), PROVEN_ARG(stem_c), PROVEN_ARG(idx), PROVEN_ARG(ext_c));
        if (n <= 0 || (size_t)n >= cap) return 0;
        if (!fs->exists(fs->ctx, (proven_u8str_view_t){ (const proven_byte_t *)out, (size_t)n })) return (size_t)n;
    }
    return 0;
}

rvfb_err_t rvfb_ops_mkdir(const rvfb_fs_vtable_t *fs, proven_arena_t *scratch,
                          proven_u8str_view_t parent_dir, proven_u8str_view_t folder_name,
                          proven_u8str_view_t *out_created_path) {
    if (out_created_path) *out_created_path = PROVEN_LIT("");
    if (!fs || !fs->mkdir_p || !fs->exists || !scratch || parent_dir.size == 0) return RVFB_ERR_INVALID;
    if (!rvfb_path_name_ok(folder_name)) return RVFB_ERR_INVALID;
    proven_u8str_view_t full = rvfb_path_join(scratch, parent_dir, folder_name);
    if (full.size == 0) return RVFB_ERR_NOMEM;
    if (fs->exists(fs->ctx, full)) return RVFB_ERR_EXISTS;
    if (!fb_reach_dir(fs, parent_dir)) return RVFB_ERR_DENIED;
    if (!fs->mkdir_p(fs->ctx, full)) return RVFB_ERR_IO;
    if (out_created_path) *out_created_path = full;
    return RVFB_OK;
}

rvfb_err_t rvfb_ops_rename(const rvfb_fs_vtable_t *fs, proven_arena_t *scratch,
                           proven_u8str_view_t src_path, proven_u8str_view_t new_name,
                           proven_u8str_view_t *out_new_path) {
    if (out_new_path) *out_new_path = PROVEN_LIT("");
    if (!fs || !fs->move || !fs->exists || !scratch || src_path.size == 0) return RVFB_ERR_INVALID;
    if (!rvfb_path_name_ok(new_name)) return RVFB_ERR_INVALID;
    if (!fs->exists(fs->ctx, src_path)) return RVFB_ERR_NOT_FOUND;
    proven_u8str_view_t dir = rvfb_path_dirname(src_path);
    if (dir.size == 0) return RVFB_ERR_INVALID;
    proven_u8str_view_t dst = rvfb_path_join(scratch, dir, new_name);
    if (dst.size == 0) return RVFB_ERR_NOMEM;
    if (!rvfb_path_same(src_path, dst) && fs->exists(fs->ctx, dst)) return RVFB_ERR_EXISTS;
    if (!fs->move(fs->ctx, src_path, dst)) return RVFB_ERR_IO;
    if (out_new_path) *out_new_path = dst;
    return RVFB_OK;
}

rvfb_ops_summary_t rvfb_ops_delete(const rvfb_fs_vtable_t *fs, const proven_u8str_view_t *paths, size_t count,
                                   bool use_trash) {
    rvfb_ops_summary_t s = {0};
    if (!fs || !paths) { s.last_err = RVFB_ERR_INVALID; return s; }
    for (size_t i = 0; i < count; ++i) {
        if (paths[i].size == 0) { s.failed++; s.last_err = RVFB_ERR_INVALID; continue; }
        if (use_trash && fs->trash) {
            bool perm = false;
            if (fs->trash(fs->ctx, paths[i], &perm)) { s.succeeded++; continue; }
            s.failed++;
            s.last_err = fs->has_trash && !fs->has_trash(fs->ctx, paths[i]) ? RVFB_ERR_UNSUPPORTED : RVFB_ERR_IO;
            continue;
        }
        rvfb_entry_t st = {0};
        proven_byte_t dummy[1] = {0};
        (void)dummy;
        char arena_buf[4096];
        proven_arena_t a = proven_arena_create((proven_mem_mut_t){ (proven_byte_t *)arena_buf, sizeof arena_buf });
        bool ok = fs->stat(fs->ctx, &a, paths[i], &st);
        if (!ok) { s.failed++; s.last_err = RVFB_ERR_NOT_FOUND; continue; }
        if (fb_remove_one(fs, paths[i], st.is_dir)) s.succeeded++;
        else { s.failed++; s.last_err = RVFB_ERR_IO; }
    }
    return s;
}

rvfb_ops_summary_t rvfb_ops_copy_or_move(const rvfb_fs_vtable_t *fs, proven_arena_t *scratch,
                                         const proven_u8str_view_t *sources, size_t count,
                                         proven_u8str_view_t dest_dir, bool move, rvfb_clash_policy_t clash) {
    rvfb_ops_summary_t s = {0};
    if (!fs || !scratch || !sources || dest_dir.size == 0) { s.last_err = RVFB_ERR_INVALID; return s; }
    if (!fb_reach_dir(fs, dest_dir)) { s.failed = count; s.last_err = RVFB_ERR_DENIED; return s; }
    if (!fs->exists(fs->ctx, dest_dir) && !fs->mkdir_p(fs->ctx, dest_dir)) {
        s.failed = count; s.last_err = RVFB_ERR_IO; return s;
    }
    if (fs->transfer) return fs->transfer(fs->ctx, sources, count, dest_dir, move, clash);

    for (size_t i = 0; i < count; ++i) {
        proven_u8str_view_t src = sources[i];
        rvfb_entry_t st = {0};
        if (!fs->stat(fs->ctx, scratch, src, &st)) { s.failed++; s.last_err = RVFB_ERR_NOT_FOUND; continue; }
        proven_u8str_view_t base = rvfb_path_basename(src);
        proven_u8str_view_t dst = rvfb_path_join(scratch, dest_dir, base);
        if (dst.size == 0) { s.failed++; s.last_err = RVFB_ERR_NOMEM; continue; }

        if (rvfb_path_same(src, dst)) {
            if (move || clash == RVFB_CLASH_SKIP) { s.skipped++; continue; }
            if (clash != RVFB_CLASH_RENAME_FREE) { s.failed++; s.last_err = RVFB_ERR_EXISTS; continue; }
        }

        proven_u8str_view_t aside = PROVEN_LIT("");   /* the file there, kept until the new one is whole */
        if (fs->exists(fs->ctx, dst)) {
            if (clash == RVFB_CLASH_SKIP) { s.skipped++; continue; }
            if (clash == RVFB_CLASH_FAIL) { s.failed++; s.last_err = RVFB_ERR_EXISTS; continue; }
            if (clash == RVFB_CLASH_OVERWRITE) {
                rvfb_entry_t dst_st = {0};
                if (st.is_dir || !fs->stat(fs->ctx, scratch, dst, &dst_st) || dst_st.is_dir) {
                    s.failed++; s.last_err = RVFB_ERR_UNSUPPORTED; continue;
                }
            }
            {
                char free_buf[RVFB_PATH_MAX];
                size_t fl = rvfb_ops_free_name(fs, dest_dir, base, free_buf, sizeof free_buf);
                if (fl == 0) { s.failed++; s.last_err = RVFB_ERR_IO; continue; }
                proven_result_mem_mut_t r = proven_arena_alloc(scratch, fl + 1);
                if (!proven_is_ok(r.err)) { s.failed++; s.last_err = RVFB_ERR_NOMEM; continue; }
                proven_sys_mem_copy(r.value.ptr, free_buf, fl + 1);
                proven_u8str_view_t free_name = { (const proven_byte_t *)r.value.ptr, fl };
                if (clash == RVFB_CLASH_RENAME_FREE) dst = free_name;
                else if (fs->move(fs->ctx, dst, free_name)) aside = free_name;
                else { s.failed++; s.last_err = RVFB_ERR_IO; continue; }
            }
        }

        bool there = move && fs->move(fs->ctx, src, dst);
        bool ok = there;
        if (!there) {   /* a copy, or a move to another volume: copied, then the source removed */
            there = fb_copy_one(fs, src, dst, st.is_dir);
            ok = there && (!move || fb_remove_one(fs, src, st.is_dir));
        }
        if (aside.size > 0) {
            if (there) {
                (void)fs->remove_file(fs->ctx, aside);
            } else {
                if (fs->exists(fs->ctx, dst)) (void)fs->remove_file(fs->ctx, dst);   /* half a copy, ours */
                (void)fs->move(fs->ctx, aside, dst);
            }
        }
        if (ok) s.succeeded++;
        else { s.failed++; s.last_err = RVFB_ERR_IO; }
    }
    return s;
}

void rvfb_undo_init(rvfb_undo_t *u) {
    if (u) proven_sys_mem_zero(u, sizeof *u);
}

bool rvfb_undo_record(rvfb_undo_t *u, rvfb_undo_kind_t kind, proven_u8str_view_t src, proven_u8str_view_t dst) {
    if (!u || dst.size == 0 || dst.size >= RVFB_PATH_MAX || src.size >= RVFB_PATH_MAX) return false;
    u->count = u->cursor;   /* discard any orphaned redo branch */
    if (u->count == RVFB_UNDO_MAX) {
        for (size_t i = 1; i < RVFB_UNDO_MAX; ++i) u->entries[i - 1] = u->entries[i];
        u->count--;
        u->cursor--;
    }
    rvfb_undo_entry_t *e = &u->entries[u->count++];
    proven_sys_mem_zero(e, sizeof *e);
    e->kind = kind;
    if (src.size > 0) proven_sys_mem_copy(e->src, src.ptr, src.size);
    e->src[src.size] = '\0';
    e->src_len = src.size;
    proven_sys_mem_copy(e->dst, dst.ptr, dst.size);
    e->dst[dst.size] = '\0';
    e->dst_len = dst.size;
    u->cursor = u->count;
    return true;
}

bool rvfb_undo_can_undo(const rvfb_undo_t *u) { return u && u->cursor > 0; }
bool rvfb_undo_can_redo(const rvfb_undo_t *u) { return u && u->cursor < u->count; }

rvfb_err_t rvfb_undo_step(rvfb_undo_t *u, const rvfb_fs_vtable_t *fs, proven_arena_t *scratch) {
    if (!u || !fs || !scratch || u->cursor == 0) return RVFB_ERR_INVALID;
    const rvfb_undo_entry_t *e = &u->entries[u->cursor - 1];
    proven_u8str_view_t src = { (const proven_byte_t *)e->src, e->src_len };
    proven_u8str_view_t dst = { (const proven_byte_t *)e->dst, e->dst_len };
    bool ok = false;
    switch (e->kind) {
        case RVFB_UNDO_MKDIR:
            ok = fs->remove_dir(fs->ctx, dst);
            break;
        case RVFB_UNDO_RENAME:
        case RVFB_UNDO_MOVE:
            if (fs->exists(fs->ctx, src)) return RVFB_ERR_EXISTS;
            ok = fs->move(fs->ctx, dst, src);
            break;
        case RVFB_UNDO_COPY: {
            rvfb_entry_t st = {0};
            if (!fs->stat(fs->ctx, scratch, dst, &st)) return RVFB_ERR_NOT_FOUND;
            ok = fb_remove_one(fs, dst, st.is_dir);
            break;
        }
    }
    if (!ok) return RVFB_ERR_IO;
    u->cursor--;
    return RVFB_OK;
}

rvfb_err_t rvfb_redo_step(rvfb_undo_t *u, const rvfb_fs_vtable_t *fs, proven_arena_t *scratch) {
    if (!u || !fs || !scratch || u->cursor >= u->count) return RVFB_ERR_INVALID;
    const rvfb_undo_entry_t *e = &u->entries[u->cursor];
    proven_u8str_view_t src = { (const proven_byte_t *)e->src, e->src_len };
    proven_u8str_view_t dst = { (const proven_byte_t *)e->dst, e->dst_len };
    bool ok = false;
    switch (e->kind) {
        case RVFB_UNDO_MKDIR:
            ok = fs->mkdir_p(fs->ctx, dst);
            break;
        case RVFB_UNDO_RENAME:
        case RVFB_UNDO_MOVE:
            if (fs->exists(fs->ctx, dst)) return RVFB_ERR_EXISTS;
            ok = fs->move(fs->ctx, src, dst);
            break;
        case RVFB_UNDO_COPY: {
            rvfb_entry_t st = {0};
            if (!fs->stat(fs->ctx, scratch, src, &st)) return RVFB_ERR_NOT_FOUND;
            if (fs->exists(fs->ctx, dst)) return RVFB_ERR_EXISTS;
            ok = fb_copy_one(fs, src, dst, st.is_dir);
            break;
        }
    }
    if (!ok) return RVFB_ERR_IO;
    u->cursor++;
    return RVFB_OK;
}
