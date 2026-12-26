#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700

#include "rubraview/core.h"
#include <dirent.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <time.h>
#include "rubraview/pal/pal_fs.h"
#include "rubraview/path.h"
#include "rubraview/picker.h"

/* Copies `n` bytes into the arena as len + 1 with a trailing NUL, per the
   null-terminated allocation invariant (§7.2.3). */
static proven_u8str_view_t arena_dup(proven_arena_t *arena, proven_u8str_view_t src_view) {
    const char *src = (const char *)src_view.ptr;
    size_t n = (size_t)src_view.size;
    proven_result_mem_mut_t res = proven_arena_alloc(arena, n + 1);
    if (!proven_is_ok(res.err)) return PROVEN_LIT("");
    if (n > 0) proven_sys_mem_copy(res.value.ptr, src, n);
    res.value.ptr[n] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)res.value.ptr, .size = n };
}

typedef struct entry_buf {
    rubraview_fs_entry_t *data;
    size_t count, capacity;
} entry_buf_t;

static bool entry_buf_push(proven_arena_t *arena, entry_buf_t *b, rubraview_fs_entry_t entry) {
    if (b->count >= b->capacity) {
        size_t new_cap = b->capacity == 0 ? 32 : b->capacity * 2;
        proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, new_cap, sizeof(rubraview_fs_entry_t));
        if (!proven_is_ok(res.err)) return false;
        rubraview_fs_entry_t *new_data = (rubraview_fs_entry_t*)(void*)res.value.ptr;
        if (b->data && b->count > 0) proven_sys_mem_copy(new_data, b->data, b->count * sizeof(rubraview_fs_entry_t));
        b->data = new_data;
        b->capacity = new_cap;
    }
    b->data[b->count++] = entry;
    return true;
}

static void fill_from_stat(rubraview_fs_entry_t *entry, const struct stat *st) {
    entry->size_bytes = (uint64_t)st->st_size;
    entry->mtime = (int64_t)st->st_mtime;
    entry->ctime = (int64_t)st->st_ctime; /* POSIX status-change time: the closest available to Windows creation time */
    entry->is_directory = S_ISDIR(st->st_mode);
}

rubraview_fs_listing_t rubraview_pal_fs_list_dir(proven_arena_t *arena, proven_u8str_view_t dir_path) {
    return rubraview_pal_fs_list_dir_watched(arena, dir_path, NULL, NULL);
}

rubraview_fs_listing_t rubraview_pal_fs_list_dir_watched(proven_arena_t *arena, proven_u8str_view_t dir_path,
                                                         atomic_int *stop, atomic_int *found) {
    rubraview_fs_listing_t listing = {0};
    if (!arena || dir_path.size == 0 || !dir_path.ptr) return listing;

    /* dir_path may be a slice; make a NUL-terminated copy for opendir. */
    proven_u8str_view_t dir_z = arena_dup(arena, rubraview_bytes_view((const char *)dir_path.ptr, dir_path.size));
    if (dir_z.size == 0) { listing.no_room = true; return listing; }

    DIR *dir = opendir((const char *)dir_z.ptr);
    if (!dir) { listing.unreadable = true; return listing; }

    entry_buf_t buf = {0};
    struct dirent *de;
    while (!(stop && atomic_load(stop)) && (de = readdir(dir)) != NULL) {
        if (rubraview_cstr_cmp(de->d_name, ".") == 0 || rubraview_cstr_cmp(de->d_name, "..") == 0) continue;

        size_t name_len = proven_cstr_len(de->d_name);
        rubraview_fs_entry_t entry = {0};
        entry.name = arena_dup(arena, rubraview_bytes_view(de->d_name, name_len));
        entry.path = rubraview_path_join(arena, dir_z, entry.name);

        struct stat st;
        if (entry.path.size > 0 && stat((const char * restrict)entry.path.ptr, &st) == 0) {
            fill_from_stat(&entry, &st);
        }

        if (entry.name.size == 0 || entry.path.size == 0 || !entry_buf_push(arena, &buf, entry)) { listing.no_room = true; continue; }
        if (found) atomic_fetch_add(found, 1);
    }
    closedir(dir);

    listing.entries = buf.data;
    listing.count = buf.count;
    return listing;
}

static bool ascii_starts_with_ci(proven_u8str_view_t name, proven_u8str_view_t prefix) {
    if (name.size < prefix.size) return false;
    for (size_t i = 0; i < prefix.size; ++i) {
        if (rubraview_ascii_lower((char)name.ptr[i]) != rubraview_ascii_lower((char)prefix.ptr[i])) return false;
    }
    return true;
}

rubraview_fs_listing_t rubraview_pal_fs_list_prefix(proven_arena_t *arena, proven_u8str_view_t dir_path,
                                                    proven_u8str_view_t stem_prefix) {
    rubraview_fs_listing_t listing = {0};
    if (!arena || dir_path.size == 0 || !dir_path.ptr || stem_prefix.size == 0 || !stem_prefix.ptr) return listing;
    proven_u8str_view_t dir_z = arena_dup(arena, rubraview_bytes_view((const char *)dir_path.ptr, dir_path.size));
    if (dir_z.size == 0) return listing;
    DIR *dir = opendir((const char *)dir_z.ptr);
    if (!dir) return listing;
    entry_buf_t buf = {0};
    struct dirent *de;
    while ((de = readdir(dir)) != NULL) {
        if (rubraview_cstr_cmp(de->d_name, ".") == 0 || rubraview_cstr_cmp(de->d_name, "..") == 0) continue;
        size_t name_len = proven_cstr_len(de->d_name);
        proven_u8str_view_t nv = rubraview_bytes_view(de->d_name, name_len);
        if (!ascii_starts_with_ci(nv, stem_prefix)) continue;
        rubraview_fs_entry_t entry = {0};
        entry.name = arena_dup(arena, nv);
        entry.path = rubraview_path_join(arena, dir_z, entry.name);
        struct stat st;
        if (entry.path.size > 0 && stat((const char * restrict)entry.path.ptr, &st) == 0) {
            fill_from_stat(&entry, &st);
        }
        if (entry.is_directory) continue;
        entry_buf_push(arena, &buf, entry);
    }
    closedir(dir);
    listing.entries = buf.data;
    listing.count = buf.count;
    return listing;
}

static void push_place(proven_arena_t *arena, entry_buf_t *buf, const char *name, proven_u8str_view_t path) {
    struct stat st;
    if (path.size == 0 || stat((const char * restrict)path.ptr, &st) != 0 || !S_ISDIR(st.st_mode)) return;
    rubraview_fs_entry_t entry = {0};
    entry.name = arena_dup(arena, rubraview_bytes_view(name, proven_cstr_len(name)));
    entry.path = path;
    fill_from_stat(&entry, &st);
    entry_buf_push(arena, buf, entry);
}

static proven_u8str_view_t home_dir(proven_arena_t *arena, proven_u8str_view_t leaf) {
    if (!arena) return PROVEN_LIT("");
    const char *home = getenv("HOME");
    if (!home || !home[0]) return PROVEN_LIT("");
    proven_u8str_view_t home_path = arena_dup(arena, rubraview_bytes_view(home, proven_cstr_len(home)));
    proven_u8str_view_t path = rubraview_path_join(arena, home_path, leaf);
    struct stat st;
    if (path.size == 0 || stat((const char * restrict)path.ptr, &st) != 0 || !S_ISDIR(st.st_mode)) {
        return PROVEN_LIT("");
    }
    return path;
}

proven_u8str_view_t rubraview_pal_fs_desktop_dir(proven_arena_t *arena) { return home_dir(arena, PROVEN_LIT("Desktop")); }

proven_u8str_view_t rubraview_pal_fs_downloads_dir(proven_arena_t *arena) { return home_dir(arena, PROVEN_LIT("Downloads")); }

rubraview_fs_listing_t rubraview_pal_fs_list_places(proven_arena_t *arena) {
    rubraview_fs_listing_t listing = {0};
    if (!arena) return listing;

    entry_buf_t buf = {0};
    const char *home = getenv("HOME");
    if (home && home[0]) {
        proven_u8str_view_t home_path = arena_dup(arena, rubraview_bytes_view(home, proven_cstr_len(home)));
        push_place(arena, &buf, "Home", home_path);
        static const char *const FOLDERS[] = { "Desktop", "Documents", "Downloads", "Pictures", "Videos", "Music" };
        for (size_t i = 0; i < sizeof(FOLDERS) / sizeof(FOLDERS[0]); ++i) {
            proven_u8str_view_t name = { .ptr = (const proven_byte_t *)FOLDERS[i], .size = proven_cstr_len(FOLDERS[i]) };
            proven_u8str_view_t target = rubraview_path_join(arena, home_path, name);
            if (i == 0) {
                struct stat st;
                if (target.size > 0 && stat((const char * restrict)target.ptr, &st) == 0 && S_ISDIR(st.st_mode)) {
                    rubraview_fs_entry_t entry = {
                        .name = arena_dup(arena, rubraview_bytes_view(FOLDERS[i], proven_cstr_len(FOLDERS[i]))),
                        .path = arena_dup(arena, PROVEN_LIT(RUBRAVIEW_PICKER_DESKTOP)),
                    };
                    fill_from_stat(&entry, &st);
                    entry_buf_push(arena, &buf, entry);
                }
            } else {
                push_place(arena, &buf, FOLDERS[i], target);
            }
        }
    }
    push_place(arena, &buf, "/", arena_dup(arena, rubraview_bytes_view("/", 1)));

    listing.entries = buf.data;
    listing.count = buf.count;
    return listing;
}

rubraview_fs_listing_t rubraview_pal_fs_list_desktop(proven_arena_t *arena) {
    proven_u8str_view_t dir = rubraview_pal_fs_desktop_dir(arena);
    if (dir.size == 0) return (rubraview_fs_listing_t){0};
    rubraview_fs_listing_t raw = rubraview_pal_fs_list_dir(arena, dir);
    return rubraview_fs_merge_listings(arena, &raw, NULL, true);
}

/* The host has no %VARIABLES% to put in. */
proven_u8str_view_t rubraview_pal_fs_expand_env(proven_arena_t *arena, proven_u8str_view_t path) {
    if (!arena || path.size == 0) return path;
    proven_u8str_view_t path_z = arena_dup(arena, rubraview_bytes_view((const char *)path.ptr, path.size));
    return path_z.size > 0 ? path_z : path;
}

proven_u8str_view_t rubraview_pal_fs_absolute(proven_arena_t *arena, proven_u8str_view_t path) {
    if (!arena || path.size == 0) return path;
    proven_u8str_view_t path_z = arena_dup(arena, rubraview_bytes_view((const char *)path.ptr, path.size));
    if (path_z.size == 0) return path;
    char *full = realpath((const char * restrict)path_z.ptr, NULL);
    if (!full) return path_z;
    proven_u8str_view_t out = arena_dup(arena, rubraview_bytes_view(full, proven_cstr_len(full)));
    rubraview_free(full);
    return out.size > 0 ? out : path_z;
}

proven_u8str_view_t rubraview_pal_fs_full_path(proven_arena_t *arena, proven_u8str_view_t path) {
    if (!arena || path.size == 0) return path;
    if (path.ptr[0] == '/') return arena_dup(arena, rubraview_bytes_view((const char *)path.ptr, path.size));
    return rubraview_pal_fs_absolute(arena, path);
}

bool rubraview_pal_fs_stat(proven_arena_t *arena, proven_u8str_view_t path, rubraview_fs_entry_t *out_entry) {
    if (!arena || !out_entry || path.size == 0) return false;

    proven_u8str_view_t path_z = arena_dup(arena, rubraview_bytes_view((const char *)path.ptr, path.size));
    if (path_z.size == 0) return false;

    struct stat st;
    if (stat((const char * restrict)path_z.ptr, &st) != 0) return false;

    *out_entry = (rubraview_fs_entry_t){0};
    out_entry->path = path_z;
    out_entry->name = rubraview_path_basename(path_z);
    fill_from_stat(out_entry, &st);
    return true;
}

uint32_t rubraview_pal_host_codepage(void) { return 0; }   /* RV-239: no code pages here */

proven_u8str_view_t rubraview_pal_transcode_codepage(proven_arena_t *arena, proven_u8str_view_t bytes, uint32_t codepage_id) {
    (void)arena; (void)bytes; (void)codepage_id;
    /* The host build carries no legacy code-page tables — that is a
       Windows facility (§3.8.3 step 3) and the reason this call sits
       behind the PAL. Returning empty tells the caller to keep the raw
       bytes rather than display a wrong transliteration. */
    return PROVEN_LIT("");
}

proven_u8str_view_t rubraview_pal_encode_codepage(proven_arena_t *arena, proven_u8str_view_t utf8, uint32_t codepage_id) {
    (void)arena; (void)utf8; (void)codepage_id;
    /* No code-page tables here either: the caller keeps the UTF-8 bytes. */
    return PROVEN_LIT("");
}

bool rubraview_pal_fs_exists(proven_u8str_view_t path) {
    if (path.size == 0 || !path.ptr) return false;

    /* The caller's slice need not be NUL-terminated (it may point into a
       larger buffer), so copy into a bounded stack buffer rather than
       reading past path.len. */
    char buf[4096];
    if (path.size >= sizeof(buf)) return false;
    proven_sys_mem_copy(buf, path.ptr, path.size);
    buf[path.size] = '\0';

    struct stat st;
    return stat(buf, &st) == 0;
}

proven_u8str_view_t rubraview_pal_fs_read_file(proven_arena_t *arena, proven_u8str_view_t path, size_t max_bytes) {
    proven_u8str_view_t empty = PROVEN_LIT("");
    if (!arena || path.size == 0 || !path.ptr) return empty;

    proven_u8str_view_t path_z = arena_dup(arena, rubraview_bytes_view((const char *)path.ptr, path.size));
    if (path_z.size == 0) return empty;

    /* RV-220: through proven's fs, the bytes then copied into the arena with their NUL */
    proven_result_mem_mut_t got = proven_fs_read_all_bounded(rubraview_heap(), path_z, max_bytes);
    if (!proven_is_ok(got.err)) return empty;
    proven_result_mem_mut_t res = proven_arena_alloc(arena, got.value.size + 1);
    if (!proven_is_ok(res.err)) { rubraview_free(got.value.ptr); return empty; }
    if (got.value.size) proven_sys_mem_copy(res.value.ptr, got.value.ptr, got.value.size);
    res.value.ptr[got.value.size] = '\0';
    size_t read = got.value.size;
    rubraview_free(got.value.ptr);
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)res.value.ptr, .size = read };
}

bool rubraview_pal_fs_writer_open(rubraview_fs_writer_t *writer, proven_u8str_view_t path) {
    if (!writer) return false;
    *writer = (rubraview_fs_writer_t){0};
    if (path.size == 0 || !path.ptr || path.size >= 4096) return false;
    char path_z[4096];
    proven_sys_mem_copy(path_z, path.ptr, path.size);
    path_z[path.size] = '\0';
    /* RV-220: proven's fs; CREATE_NEW never goes over a file that is there */
    proven_result_file_t f = proven_fs_open(rubraview_heap(), rubraview_bytes_view(path_z, path.size),
                                            PROVEN_FS_WRITE | PROVEN_FS_CREATE_NEW);
    if (!proven_is_ok(f.err)) return false;
    proven_file_t *held = (proven_file_t *)rubraview_alloc(sizeof *held);
    if (!held) { (void)proven_fs_close(f.value); return false; }
    *held = f.value;
    writer->os = held;
    return true;
}

bool rubraview_pal_fs_writer_write(rubraview_fs_writer_t *writer, proven_mem_view_t bytes_view) {
    const void *bytes = (const void *)bytes_view.ptr;
    size_t size = (size_t)bytes_view.size;
    if (!writer || !writer->os || writer->failed) return false;
    if (size > 0 && proven_fs_write_all(*(proven_file_t *)writer->os, (proven_mem_view_t){ .ptr = bytes, .size = size }) != PROVEN_OK) {
        writer->failed = true;
        return false;
    }
    writer->written += size;
    return true;
}

bool rubraview_pal_fs_writer_close(rubraview_fs_writer_t *writer) {
    if (!writer || !writer->os) return false;
    bool ok = !writer->failed;
    if (proven_fs_close(*(proven_file_t *)writer->os) != PROVEN_OK) ok = false;
    rubraview_free(writer->os);
    writer->os = NULL;
    return ok;
}

void rubraview_pal_fs_writer_abort(rubraview_fs_writer_t *writer, proven_u8str_view_t path) {
    if (writer && writer->os) {
        (void)proven_fs_close(*(proven_file_t *)writer->os);
        rubraview_free(writer->os);
        writer->os = NULL;
    }
    (void)rubraview_pal_fs_delete(path);
}

bool rubraview_pal_fs_write_file(proven_u8str_view_t path, proven_u8str_view_t contents) {
    if (path.size == 0 || !path.ptr || path.size >= 4096) return false;

    char path_z[4096];
    proven_sys_mem_copy(path_z, path.ptr, path.size);
    path_z[path.size] = '\0';

    /* The folder the file goes in is made first: on a first run the
       settings folder does not exist yet (0.0.6: "could not write
       settings.ini" on every change). */
    for (size_t i = 1; i < path.size; ++i) {
        if (path_z[i] != '/') continue;
        path_z[i] = '\0';
        mkdir(path_z, 0777);   /* an existing level is fine; a real failure shows at fopen */
        path_z[i] = '/';
    }

    return proven_fs_write_file(rubraview_heap(), rubraview_bytes_view(path_z, path.size),
                                (proven_mem_view_t){ .ptr = contents.ptr, .size = contents.size }) == PROVEN_OK;   /* RV-220 */
}

bool rubraview_pal_fs_write_file_atomic(proven_u8str_view_t path, proven_u8str_view_t contents) {
    if (path.size == 0 || !path.ptr || path.size >= 4000) return false;
    char temp[4096], final[4096];
    proven_sys_mem_copy(final, path.ptr, path.size);
    final[path.size] = '\0';
    int n = rubraview_fmt(temp, sizeof(temp), "{}.{}-1.tmp", PROVEN_ARG(final), PROVEN_ARG((long)getpid()));
    if (n <= 0 || (size_t)n >= sizeof(temp)) return false;
    if (rubraview_pal_fs_write_file((proven_u8str_view_t){ .ptr = (const proven_byte_t *)temp, .size = (size_t)n }, contents) && rename(temp, final) == 0) return true;
    /* RV-411 (RFC-0017 F-3): in place only where no file could be made beside it. One made and not whole is a disk that
       would not take the text: it would take the old file's place with nothing. */
    if (remove(temp) == 0) return false;
    return rubraview_pal_fs_write_file(path, contents);
}

/* The host build runs tests, one process at a time. */
bool rubraview_pal_config_lock(uint32_t wait_ms) { (void)wait_ms; return true; }
void rubraview_pal_config_unlock(void) {}

#endif /* !_WIN32 */

/* ---- file management (§3.18) ----
 *
 * The host build exists to run the tests, and no test writes to the real
 * filesystem: the decisions these calls sit behind are checked in
 * `tests/test_filemanage.c` against the model, not against a disk. So
 * these report failure rather than doing something a test did not ask
 * for. The Windows backend is the one that acts.
 */

bool rubraview_pal_fs_recycle(proven_u8str_view_t path) { (void)path; return false; }
bool rubraview_pal_fs_has_bin(proven_u8str_view_t path) { (void)path; return true; }
size_t rubraview_pal_fs_purge_many_asking(const proven_u8str_view_t *paths, size_t n, bool *done) { (void)paths; for (size_t i = 0; i < n; ++i) done[i] = false; return 0; }
size_t rubraview_pal_fs_recycle_many(const char *const *paths, size_t n, bool *done) { (void)paths; for (size_t i = 0; i < n; ++i) done[i] = false; return 0; }
void rubraview_pal_fs_set_owner(void *native_window) { (void)native_window; }
bool rubraview_pal_fs_recycle_was_delete(void) { return false; }
/* RV-207: the few the archive jobs use, as Windows does them: delete a file, move to a name not taken,
   replace one that is there, make a folder and the folders above it. */
static bool z_of(proven_u8str_view_t path, char *z, size_t cap) {
    if (path.size == 0 || !path.ptr || path.size >= cap) return false;
    proven_sys_mem_copy(z, path.ptr, path.size);
    z[path.size] = '\0';
    return true;
}

bool rubraview_pal_fs_delete(proven_u8str_view_t path) {
    char z[4096];
    return z_of(path, z, sizeof z) && unlink(z) == 0;
}
bool rubraview_pal_fs_recycled_where(char *bin, size_t cap) { (void)bin; (void)cap; return false; }
bool rubraview_pal_fs_bin_find(proven_u8str_view_t original, uint64_t since, char *bin, size_t cap) { (void)original; (void)since; (void)bin; (void)cap; return false; }
bool rubraview_pal_fs_bin_restore(proven_u8str_view_t bin, proven_u8str_view_t to) { (void)bin; (void)to; return false; }
bool rubraview_pal_fs_bin_find_replaced(proven_u8str_view_t target, uint64_t since, char *bin, size_t cap) { (void)target; (void)since; (void)bin; (void)cap; return false; }
void rubraview_pal_fs_bin_batch(bool on) { (void)on; }
uint64_t rubraview_pal_fs_bin_now(void) { return 0; }
bool rubraview_pal_fs_identity(proven_u8str_view_t path, rubraview_fhist_id_t *out) {
    char c[4096];
    struct stat st;
    if (!out || path.size >= sizeof c) return false;
    proven_sys_mem_copy(c, path.ptr, path.size);
    c[path.size] = '\0';
    if (stat(c, &st) != 0) return false;
    *out = (rubraview_fhist_id_t){ .volume = (uint64_t)st.st_dev, .file = (uint64_t)st.st_ino, .size = (uint64_t)st.st_size,
                                   .mtime = (uint64_t)st.st_mtime, .folder = S_ISDIR(st.st_mode), .known = true };
    return true;
}
bool rubraview_pal_fs_move(proven_u8str_view_t from, proven_u8str_view_t to) {
    char a[4096], b[4096];
    struct stat st;
    if (!z_of(from, a, sizeof a) || !z_of(to, b, sizeof b) || stat(b, &st) == 0) return false;   /* never over one there */
    return rename(a, b) == 0;
}
bool rubraview_pal_fs_move_name(proven_u8str_view_t from, proven_u8str_view_t to) { return rubraview_pal_fs_move(from, to); }
bool rubraview_pal_fs_copy(proven_u8str_view_t from, proven_u8str_view_t to) { (void)from; (void)to; return false; }
bool rubraview_pal_fs_copy_tree(proven_u8str_view_t from, proven_u8str_view_t to) { (void)from; (void)to; return false; }
static bool tree_gone(const char *z) {
    struct stat st;
    if (lstat(z, &st) != 0) return true;
    if (!S_ISDIR(st.st_mode)) return unlink(z) == 0;
    DIR *d = opendir(z);
    if (!d) return false;
    bool ok = true;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (rubraview_cstr_cmp(e->d_name, ".") == 0 || rubraview_cstr_cmp(e->d_name, "..") == 0) continue;
        char child[4096];
        if (rubraview_fmt(child, sizeof child, "{}/{}", PROVEN_ARG(z), PROVEN_ARG(e->d_name)) >= (int)sizeof child) { ok = false; continue; }
        ok = tree_gone(child) && ok;
    }
    closedir(d);
    return rmdir(z) == 0 && ok;
}

bool rubraview_pal_fs_delete_tree(proven_u8str_view_t path) {
    char z[4096];
    return z_of(path, z, sizeof z) && tree_gone(z);
}
bool rubraview_pal_fs_replace_keeping(proven_u8str_view_t target, proven_u8str_view_t replacement, proven_u8str_view_t backup) {
    /* RV-292: on POSIX two renames (no single call keeps a backup); never overwrite an existing backup or target race */
    if (rubraview_pal_fs_exists(backup)) return false;
    if (rubraview_pal_fs_exists(target) && !rubraview_pal_fs_move(target, backup)) return false;
    return rubraview_pal_fs_move(replacement, target);
}

bool rubraview_pal_fs_replace(proven_u8str_view_t from, proven_u8str_view_t to) {
    char a[4096], b[4096];
    return z_of(from, a, sizeof a) && z_of(to, b, sizeof b) && rename(a, b) == 0;
}
bool rubraview_pal_fs_free_bytes(proven_u8str_view_t dir, uint64_t *out_bytes) { (void)dir; (void)out_bytes; return false; }
bool rubraview_pal_fs_make_dirs(proven_u8str_view_t path) {
    char z[4096];
    if (!z_of(path, z, sizeof z)) return false;
    for (char *p = z + 1; *p; ++p) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(z, 0755) != 0 && errno != EEXIST) { *p = '/'; return false; }
        *p = '/';
    }
    if (mkdir(z, 0755) != 0 && errno != EEXIST) return false;
    struct stat st;
    return stat(z, &st) == 0 && S_ISDIR(st.st_mode);
}

bool rubraview_pal_fs_map(proven_u8str_view_t path, rubraview_fs_mapping_t *out) {
    if (!out) return false;
    *out = (rubraview_fs_mapping_t){0};
    char z[4096];
    if (path.size == 0 || path.size >= sizeof(z)) return false;
    proven_sys_mem_copy(z, path.ptr, path.size);
    z[path.size] = '\0';
    int fd = open(z, O_RDONLY);
    if (fd < 0) return false;
    struct stat st;
    void *p = MAP_FAILED;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
        p = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    }
    close(fd);
    if (p == MAP_FAILED) return false;
    out->data = (const uint8_t*)p;
    out->size = (uint64_t)st.st_size;
    out->os = p;
    return true;
}

void rubraview_pal_fs_unmap(rubraview_fs_mapping_t *mapping) {
    if (!mapping || !mapping->os) { if (mapping) *mapping = (rubraview_fs_mapping_t){0}; return; }
    munmap(mapping->os, (size_t)mapping->size);
    *mapping = (rubraview_fs_mapping_t){0};
}

bool rubraview_pal_fs_mapping_lost(const rubraview_fs_mapping_t *mapping) {
    (void)mapping;
    return false;   /* the host build has no drives that go away under it to guard */
}

/* The host decodes no code pages: the bytes as they are. */
char *rubraview_pal_text_decode(proven_mem_view_t bytes_view, uint32_t codepage, size_t *out_len) {
    const uint8_t *bytes = (const uint8_t *)bytes_view.ptr;
    size_t size = (size_t)bytes_view.size;
    (void)codepage;
    char *out = (char *)rubraview_alloc(size + 1);
    if (!out) return NULL;
    if (size) proven_sys_mem_copy(out, bytes, size);
    out[size] = '\0';
    if (out_len) *out_len = size;
    return out;
}

bool rubraview_pal_fs_set_mtime(proven_u8str_view_t path, int64_t mtime) {
    char z[4096];
    if (path.size == 0 || path.size >= sizeof(z)) return false;
    proven_sys_mem_copy(z, path.ptr, path.size);
    z[path.size] = '\0';
    struct timespec times[2] = { { .tv_nsec = UTIME_OMIT }, { .tv_sec = (time_t)mtime, .tv_nsec = 0 } };
    return utimensat(AT_FDCWD, z, times, 0) == 0;
}

int64_t rubraview_pal_local_civil_to_utc(int64_t local_as_utc) {
    time_t t = (time_t)local_as_utc;
    struct tm civil;
    if (!gmtime_r(&t, &civil)) return local_as_utc;
    civil.tm_isdst = -1;   /* the zone's rule says whether summer time holds */
    time_t utc = mktime(&civil);
    return utc == (time_t)-1 ? local_as_utc : (int64_t)utc;
}
