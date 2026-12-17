#include "rvfb_fs.h"
#include "rvfb_path.h"
#include "proven_sys_env.h"
#include "proven_sys_fs.h"

/*
 * Default L1 FS backend implemented exclusively on top of `proven`.
 */

static bool fb_cstr_open(proven_u8str_view_t v, char *stack_buf, size_t stack_cap,
                         const char **out_cstr, char **out_heap) {
    *out_heap = NULL;
    if (!v.ptr && v.size > 0) return false;
    if (v.size + 1 <= stack_cap) {
        if (v.size > 0) proven_sys_mem_copy(stack_buf, v.ptr, v.size);
        stack_buf[v.size] = '\0';
        *out_cstr = stack_buf;
        return true;
    }
    proven_allocator_t alloc = proven_heap_allocator();
    char *p = (char *)rvfb_alloc(alloc, v.size + 1);
    if (!p) return false;
    proven_sys_mem_copy(p, v.ptr, v.size);
    p[v.size] = '\0';
    *out_cstr = p;
    *out_heap = p;
    return true;
}

static void fb_cstr_close(char *heap) {
    if (heap) rvfb_free(proven_heap_allocator(), heap);
}

static bool fb_stat_impl(void *ctx, proven_arena_t *arena, proven_u8str_view_t path, rvfb_entry_t *out_entry) {
    (void)ctx;
    if (path.size == 0 || !out_entry) return false;
    char stack[2048], *heap = NULL;
    const char *cp = NULL;
    if (!fb_cstr_open(path, stack, sizeof stack, &cp, &heap)) return false;
    proven_sys_fs_stat_t st = {0};
    proven_sys_fs_stat_result_t res = proven_sys_fs_stat_checked(cp, &st);
    fb_cstr_close(heap);
    if (res != PROVEN_SYS_FS_STAT_OK) return false;
    proven_u8str_view_t kept = path;
    if (arena) {
        proven_result_mem_mut_t r = proven_arena_alloc(arena, path.size + 1);
        if (!proven_is_ok(r.err)) return false;
        proven_sys_mem_copy(r.value.ptr, path.ptr, path.size);
        r.value.ptr[path.size] = '\0';
        kept = (proven_u8str_view_t){ (const proven_byte_t *)r.value.ptr, path.size };
    }
    *out_entry = (rvfb_entry_t){
        .name       = rvfb_path_basename(kept),
        .path       = kept,
        .size_bytes = st.is_dir ? 0u : (uint64_t)st.size,
        .mtime      = (int64_t)st.mtime,
        .ctime      = (int64_t)st.mtime,
        .is_dir     = st.is_dir,
        .is_symlink = false,
        .is_remote  = false,
        .user_flags = 0u,
    };
    return true;
}

static bool fb_exists_impl(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    if (path.size == 0) return false;
    char stack[2048], *heap = NULL;
    const char *cp = NULL;
    if (!fb_cstr_open(path, stack, sizeof stack, &cp, &heap)) return false;
    proven_sys_fs_stat_t st = {0};
    bool ok = proven_sys_fs_stat_checked(cp, &st) == PROVEN_SYS_FS_STAT_OK;
    fb_cstr_close(heap);
    return ok;
}

static rvfb_listing_t fb_list_dir_impl(void *ctx, proven_arena_t *arena, proven_u8str_view_t dir_path) {
    (void)ctx;
    rvfb_listing_t out = {0};
    if (!arena || dir_path.size == 0) return out;
    char stack[2048], *heap = NULL;
    const char *cp = NULL;
    if (!fb_cstr_open(dir_path, stack, sizeof stack, &cp, &heap)) return out;
    proven_sys_dir_handle_t dh = proven_sys_fs_dir_open(cp);
    fb_cstr_close(heap);
    if (!dh.internal) return out;

    size_t cap = 32, count = 0;
    proven_allocator_t alloc = proven_heap_allocator();
    rvfb_entry_t *tmp = (rvfb_entry_t *)rvfb_alloc(alloc, cap * sizeof(rvfb_entry_t));
    if (!tmp) { proven_sys_fs_dir_close(dh); return out; }

    proven_sys_dir_entry_t de = {0};
    int step;
    while ((step = proven_sys_fs_dir_step(dh, &de)) > 0) {
        if (step == 2 || !de.name || de.name[0] == '\0') continue;
        proven_u8str_view_t name = proven_u8str_view_from_cstr(de.name);
        if (proven_u8str_view_eq(name, PROVEN_LIT(".")) || proven_u8str_view_eq(name, PROVEN_LIT(".."))) continue;
        proven_u8str_view_t full = rvfb_path_join(arena, dir_path, name);
        if (full.size == 0) break;
        if (count == cap) {
            if (cap > SIZE_MAX / 2 / sizeof(rvfb_entry_t)) break;
            size_t next_cap = cap * 2;
            proven_result_mem_mut_t rr = alloc.realloc_fn(alloc.ctx, tmp, cap * sizeof(rvfb_entry_t),
                                                          next_cap * sizeof(rvfb_entry_t), _Alignof(rvfb_entry_t));
            if (!proven_is_ok(rr.err)) break;
            tmp = (rvfb_entry_t *)(void *)rr.value.ptr;
            cap = next_cap;
        }
        proven_sys_fs_stat_t st = {0};
        bool have_st = proven_sys_fs_stat_checked((const char *)full.ptr, &st) == PROVEN_SYS_FS_STAT_OK;
        bool is_dir = have_st ? st.is_dir : de.is_dir;
        uint64_t sz = is_dir ? 0u : (have_st ? (uint64_t)st.size : (uint64_t)de.size);
        int64_t mt = have_st ? (int64_t)st.mtime : 0;
        tmp[count++] = (rvfb_entry_t){
            .name       = { .ptr = full.ptr + full.size - name.size, .size = name.size },
            .path       = full,
            .size_bytes = sz,
            .mtime      = mt,
            .ctime      = mt,
            .is_dir     = is_dir,
            .is_symlink = de.is_symlink,
            .is_remote  = false,
            .user_flags = 0u,
        };
    }
    proven_sys_fs_dir_close(dh);

    if (count > 0) {
        proven_result_mem_mut_t res = rvfb_arena_array(arena, count, sizeof(rvfb_entry_t));
        if (proven_is_ok(res.err)) {
            out.entries = (rvfb_entry_t *)(void *)res.value.ptr;
            proven_sys_mem_copy(out.entries, tmp, count * sizeof(rvfb_entry_t));
            out.count = count;
        }
    }
    rvfb_free(alloc, tmp);
    return out;
}

static proven_u8str_view_t fb_absolute_impl(void *ctx, proven_arena_t *arena, proven_u8str_view_t path) {
    (void)ctx;
    if (!arena || path.size == 0) return PROVEN_LIT("");
    /* Normalize relative path when PWD/CD exists; otherwise copy normalized path into `arena`. */
    if (path.ptr[0] != '/' && !(path.size >= 2 && path.ptr[1] == ':') &&
        !(path.size >= 2 && (path.ptr[0] == '\\' && path.ptr[1] == '\\'))) {
        char pwd[2048];
        size_t plen = 0;
        if (proven_is_ok(proven_sys_env_get("PWD", pwd, sizeof pwd, &plen)) && plen > 0 && plen < sizeof pwd) {
            pwd[plen] = '\0';
            if (proven_u8str_view_eq(path, PROVEN_LIT("."))) {
                proven_result_mem_mut_t r = proven_arena_alloc(arena, plen + 1);
                if (proven_is_ok(r.err)) {
                    proven_sys_mem_copy(r.value.ptr, pwd, plen + 1);
                    return (proven_u8str_view_t){ (const proven_byte_t *)r.value.ptr, plen };
                }
            }
            return rvfb_path_join(arena, (proven_u8str_view_t){ (const proven_byte_t *)pwd, plen }, path);
        }
    }
    proven_result_mem_mut_t r = proven_arena_alloc(arena, path.size + 1);
    if (!proven_is_ok(r.err)) return PROVEN_LIT("");
    proven_sys_mem_copy(r.value.ptr, path.ptr, path.size);
    r.value.ptr[path.size] = '\0';
    return (proven_u8str_view_t){ (const proven_byte_t *)r.value.ptr, path.size };
}

static bool fb_mkdir_p_impl(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    if (path.size == 0) return false;
    char stack[2048], *heap = NULL;
    const char *cp = NULL;
    if (!fb_cstr_open(path, stack, sizeof stack, &cp, &heap)) return false;
    size_t len = proven_cstr_len(cp);
    char *mut = NULL;
    char mut_stack[2048];
    if (len + 1 <= sizeof mut_stack) mut = mut_stack;
    else mut = (char *)rvfb_alloc(proven_heap_allocator(), len + 1);
    if (!mut) { fb_cstr_close(heap); return false; }
    proven_sys_mem_copy(mut, cp, len + 1);
    fb_cstr_close(heap);

    size_t i = 0;
    if (len >= 2 && mut[1] == ':') i = (len >= 3 && (mut[2] == '/' || mut[2] == '\\')) ? 3 : 2;
    else if (mut[0] == '/' || mut[0] == '\\') i = 1;

    bool ok = true;
    while (i <= len) {
        if (mut[i] == '/' || mut[i] == '\\' || mut[i] == '\0') {
            char saved = mut[i];
            mut[i] = '\0';
            if (mut[0] != '\0') {
                proven_sys_fs_open_result_t mr = proven_sys_fs_mkdir_checked(mut);
                if (mr != PROVEN_SYS_FS_OPEN_OK && mr != PROVEN_SYS_FS_OPEN_EXISTS) {
                    proven_sys_fs_stat_t st = {0};
                    if (proven_sys_fs_stat_checked(mut, &st) != PROVEN_SYS_FS_STAT_OK || !st.is_dir) {
                        ok = false;
                        break;
                    }
                }
            }
            mut[i] = saved;
        }
        i++;
    }
    if (ok) {
        proven_sys_fs_stat_t st = {0};
        ok = proven_sys_fs_stat_checked(mut, &st) == PROVEN_SYS_FS_STAT_OK && st.is_dir;
    }
    if (mut != mut_stack) rvfb_free(proven_heap_allocator(), mut);
    return ok;
}

static bool fb_move_impl(void *ctx, proven_u8str_view_t from, proven_u8str_view_t to) {
    (void)ctx;
    char s1[2048], s2[2048], *h1 = NULL, *h2 = NULL;
    const char *c1 = NULL, *c2 = NULL;
    if (!fb_cstr_open(from, s1, sizeof s1, &c1, &h1)) return false;
    if (!fb_cstr_open(to, s2, sizeof s2, &c2, &h2)) { fb_cstr_close(h1); return false; }
    bool ok = proven_sys_fs_rename_checked(c1, c2) == PROVEN_SYS_FS_RENAME_OK;
    fb_cstr_close(h1);
    fb_cstr_close(h2);
    return ok;
}

static bool fb_copy_file_impl(void *ctx, proven_u8str_view_t from, proven_u8str_view_t to) {
    (void)ctx;
    char s1[2048], s2[2048], *h1 = NULL, *h2 = NULL;
    const char *c1 = NULL, *c2 = NULL;
    if (!fb_cstr_open(from, s1, sizeof s1, &c1, &h1)) return false;
    if (!fb_cstr_open(to, s2, sizeof s2, &c2, &h2)) { fb_cstr_close(h1); return false; }

    proven_sys_fs_open_result_t r_in = PROVEN_SYS_FS_OPEN_ERROR, r_out = PROVEN_SYS_FS_OPEN_ERROR;
    proven_sys_file_handle_t fin = proven_sys_fs_open_checked(c1, PROVEN_SYS_FS_READ, &r_in);
    if (r_in != PROVEN_SYS_FS_OPEN_OK) { fb_cstr_close(h1); fb_cstr_close(h2); return false; }
    proven_sys_file_handle_t fout = proven_sys_fs_open_checked(c2, PROVEN_SYS_FS_WRITE | PROVEN_SYS_FS_CREATE_NEW, &r_out);
    if (r_out != PROVEN_SYS_FS_OPEN_OK) {
        (void)proven_sys_fs_close(fin);
        fb_cstr_close(h1); fb_cstr_close(h2);
        return false;
    }

    proven_byte_t buf[16384];
    bool ok = true;
    for (;;) {
        proven_sys_result_size_t rd = proven_sys_fs_read(fin, buf, sizeof buf);
        if (rd.err == PROVEN_ERR_EOF) break;
        if (!proven_is_ok(rd.err)) { ok = false; break; }
        if (rd.value == 0) break;
        size_t off = 0;
        while (off < rd.value) {
            proven_sys_result_size_t wr = proven_sys_fs_write(fout, buf + off, rd.value - off);
            if (!proven_is_ok(wr.err) || wr.value == 0) { ok = false; break; }
            off += wr.value;
        }
        if (!ok) break;
    }
    if (!proven_sys_fs_close(fout)) ok = false;
    (void)proven_sys_fs_close(fin);
    if (!ok) (void)proven_sys_fs_remove_checked(c2);
    fb_cstr_close(h1);
    fb_cstr_close(h2);
    return ok;
}

static bool fb_remove_file_impl(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    char stack[2048], *heap = NULL;
    const char *cp = NULL;
    if (!fb_cstr_open(path, stack, sizeof stack, &cp, &heap)) return false;
    bool ok = proven_sys_fs_remove_checked(cp) == PROVEN_SYS_FS_OPEN_OK;
    fb_cstr_close(heap);
    return ok;
}

static bool fb_remove_dir_impl(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    char stack[2048], *heap = NULL;
    const char *cp = NULL;
    if (!fb_cstr_open(path, stack, sizeof stack, &cp, &heap)) return false;
    bool ok = proven_sys_fs_rmdir_checked(cp) == PROVEN_SYS_FS_OPEN_OK;
    fb_cstr_close(heap);
    return ok;
}

static proven_u8str_view_t fb_read_file_impl(void *ctx, proven_arena_t *arena, proven_u8str_view_t path, size_t max_bytes) {
    (void)ctx;
    if (!arena || path.size == 0) return PROVEN_LIT("");
    char stack[2048], *heap = NULL;
    const char *cp = NULL;
    if (!fb_cstr_open(path, stack, sizeof stack, &cp, &heap)) return PROVEN_LIT("");
    proven_sys_fs_open_result_t ro = PROVEN_SYS_FS_OPEN_ERROR;
    proven_sys_file_handle_t f = proven_sys_fs_open_checked(cp, PROVEN_SYS_FS_READ, &ro);
    fb_cstr_close(heap);
    if (ro != PROVEN_SYS_FS_OPEN_OK) return PROVEN_LIT("");

    proven_sys_result_size_t sz = proven_sys_fs_size(f);
    if (!proven_is_ok(sz.err) || sz.value > max_bytes) {
        (void)proven_sys_fs_close(f);
        return PROVEN_LIT("");
    }
    proven_result_mem_mut_t mem = proven_arena_alloc(arena, sz.value + 1);
    if (!proven_is_ok(mem.err)) {
        (void)proven_sys_fs_close(f);
        return PROVEN_LIT("");
    }
    size_t got = 0;
    while (got < sz.value) {
        proven_sys_result_size_t rd = proven_sys_fs_read(f, mem.value.ptr + got, sz.value - got);
        if (rd.err == PROVEN_ERR_EOF) break;
        if (!proven_is_ok(rd.err)) { (void)proven_sys_fs_close(f); return PROVEN_LIT(""); }
        if (rd.value == 0) break;
        got += rd.value;
    }
    (void)proven_sys_fs_close(f);
    mem.value.ptr[got] = '\0';
    return (proven_u8str_view_t){ (const proven_byte_t *)mem.value.ptr, got };
}

static bool fb_write_file_atomic_impl(void *ctx, proven_u8str_view_t path, proven_u8str_view_t contents) {
    (void)ctx;
    if (path.size == 0) return false;
    size_t tmp_cap = path.size + 16;
    proven_allocator_t alloc = proven_heap_allocator();
    char *tmp = (char *)rvfb_alloc(alloc, tmp_cap);
    char *dst = (char *)rvfb_alloc(alloc, path.size + 1);
    if (!tmp || !dst) { rvfb_free(alloc, tmp); rvfb_free(alloc, dst); return false; }
    proven_sys_mem_copy(dst, path.ptr, path.size);
    dst[path.size] = '\0';
    int n = rvfb_fmt(tmp, tmp_cap, "{}.tmp.rvfb", PROVEN_ARG(dst));
    if (n <= 0 || (size_t)n >= tmp_cap) { rvfb_free(alloc, tmp); rvfb_free(alloc, dst); return false; }

    proven_sys_fs_open_result_t ro = PROVEN_SYS_FS_OPEN_ERROR;
    proven_sys_file_handle_t f = proven_sys_fs_open_checked(tmp, PROVEN_SYS_FS_WRITE | PROVEN_SYS_FS_CREATE | PROVEN_SYS_FS_TRUNC, &ro);
    if (ro != PROVEN_SYS_FS_OPEN_OK) { rvfb_free(alloc, tmp); rvfb_free(alloc, dst); return false; }

    bool ok = true;
    size_t off = 0;
    while (off < contents.size) {
        proven_sys_result_size_t wr = proven_sys_fs_write(f, contents.ptr + off, contents.size - off);
        if (!proven_is_ok(wr.err) || wr.value == 0) { ok = false; break; }
        off += wr.value;
    }
    if (!proven_sys_fs_close(f)) ok = false;
    if (ok) ok = proven_sys_fs_rename_checked(tmp, dst) == PROVEN_SYS_FS_RENAME_OK;
    if (!ok) (void)proven_sys_fs_remove_checked(tmp);
    rvfb_free(alloc, tmp);
    rvfb_free(alloc, dst);
    return ok;
}

static bool fb_copy_tree_rec(const char *src, const char *dst, int depth) {
    if (depth > 64) return false;
    proven_u8str_view_t dst_v = proven_u8str_view_from_cstr(dst);
    if (!fb_mkdir_p_impl(NULL, dst_v)) return false;
    proven_sys_dir_handle_t dh = proven_sys_fs_dir_open(src);
    if (!dh.internal) return false;

    proven_allocator_t alloc = proven_heap_allocator();
    bool ok = true;
    proven_sys_dir_entry_t de = {0};
    int step;
    while ((step = proven_sys_fs_dir_step(dh, &de)) > 0) {
        if (step == 2 || !de.name || de.name[0] == '\0') continue;
        proven_u8str_view_t nm = proven_u8str_view_from_cstr(de.name);
        if (proven_u8str_view_eq(nm, PROVEN_LIT(".")) || proven_u8str_view_eq(nm, PROVEN_LIT(".."))) continue;
        size_t sl = proven_cstr_len(src), dl = proven_cstr_len(dst);
        char *sub_s = (char *)rvfb_alloc(alloc, sl + nm.size + 2);
        char *sub_d = (char *)rvfb_alloc(alloc, dl + nm.size + 2);
        if (!sub_s || !sub_d) { rvfb_free(alloc, sub_s); rvfb_free(alloc, sub_d); ok = false; break; }
        rvfb_fmt(sub_s, sl + nm.size + 2, "{}/{}", PROVEN_ARG(src), PROVEN_ARG(de.name));
        rvfb_fmt(sub_d, dl + nm.size + 2, "{}/{}", PROVEN_ARG(dst), PROVEN_ARG(de.name));
        if (de.is_dir) {
            if (!de.is_symlink && !fb_copy_tree_rec(sub_s, sub_d, depth + 1)) ok = false;
        } else {
            if (!fb_copy_file_impl(NULL, proven_u8str_view_from_cstr(sub_s), proven_u8str_view_from_cstr(sub_d))) ok = false;
        }
        rvfb_free(alloc, sub_s);
        rvfb_free(alloc, sub_d);
        if (!ok) break;
    }
    proven_sys_fs_dir_close(dh);
    return ok;
}

static bool fb_copy_tree_impl(void *ctx, proven_u8str_view_t from, proven_u8str_view_t to) {
    (void)ctx;
    char s1[2048], s2[2048], *h1 = NULL, *h2 = NULL;
    const char *c1 = NULL, *c2 = NULL;
    if (!fb_cstr_open(from, s1, sizeof s1, &c1, &h1)) return false;
    if (!fb_cstr_open(to, s2, sizeof s2, &c2, &h2)) { fb_cstr_close(h1); return false; }
    bool ok = fb_copy_tree_rec(c1, c2, 0);
    fb_cstr_close(h1);
    fb_cstr_close(h2);
    return ok;
}

static bool fb_delete_tree_rec(const char *path, int depth) {
    if (depth > 64) return false;
    proven_sys_dir_handle_t dh = proven_sys_fs_dir_open(path);
    if (!dh.internal) return false;
    proven_allocator_t alloc = proven_heap_allocator();
    bool ok = true;
    proven_sys_dir_entry_t de = {0};
    int step;
    while ((step = proven_sys_fs_dir_step(dh, &de)) > 0) {
        if (step == 2 || !de.name || de.name[0] == '\0') continue;
        proven_u8str_view_t nm = proven_u8str_view_from_cstr(de.name);
        if (proven_u8str_view_eq(nm, PROVEN_LIT(".")) || proven_u8str_view_eq(nm, PROVEN_LIT(".."))) continue;
        size_t pl = proven_cstr_len(path);
        char *sub = (char *)rvfb_alloc(alloc, pl + nm.size + 2);
        if (!sub) { ok = false; break; }
        rvfb_fmt(sub, pl + nm.size + 2, "{}/{}", PROVEN_ARG(path), PROVEN_ARG(de.name));
        if (de.is_dir && !de.is_symlink) {
            if (!fb_delete_tree_rec(sub, depth + 1)) ok = false;
        } else {
            if (proven_sys_fs_remove_checked(sub) != PROVEN_SYS_FS_OPEN_OK) ok = false;
        }
        rvfb_free(alloc, sub);
        if (!ok) break;
    }
    proven_sys_fs_dir_close(dh);
    if (ok && proven_sys_fs_rmdir_checked(path) != PROVEN_SYS_FS_OPEN_OK) ok = false;
    return ok;
}

static bool fb_delete_tree_impl(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    char stack[2048], *heap = NULL;
    const char *cp = NULL;
    if (!fb_cstr_open(path, stack, sizeof stack, &cp, &heap)) return false;
    bool ok = fb_delete_tree_rec(cp, 0);
    fb_cstr_close(heap);
    return ok;
}

static proven_u8str_view_t fb_known_dir_impl(void *ctx, proven_arena_t *arena, rvfb_known_dir_t kind) {
    (void)ctx;
    if (!arena) return PROVEN_LIT("");
    char home[1024];
    size_t hlen = 0;
    bool have_home = proven_is_ok(proven_sys_env_get("HOME", home, sizeof home, &hlen)) && hlen > 0 && hlen < sizeof home;
    if (!have_home)
        have_home = proven_is_ok(proven_sys_env_get("USERPROFILE", home, sizeof home, &hlen)) && hlen > 0 && hlen < sizeof home;
    if (!have_home) return PROVEN_LIT("");
    proven_u8str_view_t hv = { (const proven_byte_t *)home, hlen };
    static const char *const SUB[RVFB_DIR_COUNT] = {
        [RVFB_DIR_HOME]      = "",
        [RVFB_DIR_DESKTOP]   = "Desktop",
        [RVFB_DIR_DOCUMENTS] = "Documents",
        [RVFB_DIR_DOWNLOADS] = "Downloads",
        [RVFB_DIR_PICTURES]  = "Pictures",
        [RVFB_DIR_VIDEOS]    = "Videos",
        [RVFB_DIR_MUSIC]     = "Music",
        [RVFB_DIR_CONFIG]    = ".config",
        [RVFB_DIR_CACHE]     = ".cache",
    };
    if ((size_t)kind >= RVFB_DIR_COUNT) return PROVEN_LIT("");
    if (kind == RVFB_DIR_HOME) {
        proven_result_mem_mut_t r = proven_arena_alloc(arena, hlen + 1);
        if (!proven_is_ok(r.err)) return PROVEN_LIT("");
        proven_sys_mem_copy(r.value.ptr, home, hlen);
        r.value.ptr[hlen] = '\0';
        return (proven_u8str_view_t){ (const proven_byte_t *)r.value.ptr, hlen };
    }
    return rvfb_path_join(arena, hv, proven_u8str_view_from_cstr(SUB[kind]));
}

static rvfb_listing_t fb_list_places_impl(void *ctx, proven_arena_t *arena) {
    rvfb_listing_t out = {0};
    if (!arena) return out;
    rvfb_entry_t tmp[12];
    size_t n = 0;
    static const rvfb_known_dir_t DIRS[] = {
        RVFB_DIR_HOME, RVFB_DIR_DESKTOP, RVFB_DIR_DOCUMENTS, RVFB_DIR_DOWNLOADS,
        RVFB_DIR_PICTURES, RVFB_DIR_VIDEOS, RVFB_DIR_MUSIC
    };
    for (size_t i = 0; i < sizeof(DIRS) / sizeof(DIRS[0]); ++i) {
        proven_u8str_view_t p = fb_known_dir_impl(ctx, arena, DIRS[i]);
        rvfb_entry_t st = {0};
        if (p.size > 0 && fb_stat_impl(ctx, arena, p, &st) && st.is_dir) tmp[n++] = st;
    }
    if (fb_exists_impl(ctx, PROVEN_LIT("/"))) {
        rvfb_entry_t root = {0};
        if (fb_stat_impl(ctx, arena, PROVEN_LIT("/"), &root)) {
            root.name = PROVEN_LIT("/");
            tmp[n++] = root;
        }
    }
    if (n == 0) return out;
    proven_result_mem_mut_t res = rvfb_arena_array(arena, n, sizeof(rvfb_entry_t));
    if (!proven_is_ok(res.err)) return out;
    out.entries = (rvfb_entry_t *)(void *)res.value.ptr;
    proven_sys_mem_copy(out.entries, tmp, n * sizeof(rvfb_entry_t));
    out.count = n;
    return out;
}

static bool fb_is_remote_impl(void *ctx, proven_u8str_view_t path) {
    (void)ctx;
    return path.size >= 2 && (path.ptr[0] == '/' || path.ptr[0] == '\\') &&
           (path.ptr[1] == '/' || path.ptr[1] == '\\');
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
        .copy_tree         = fb_copy_tree_impl,
        .delete_tree       = fb_delete_tree_impl,
    };
}
