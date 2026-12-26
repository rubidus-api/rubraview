#ifdef _WIN32
#include "rubraview/pal/pal_wide.h"
#include "rubraview/core.h"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <sddl.h>
#include <wchar.h>
#include <knownfolders.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rubraview/lang.h"
#include "rubraview/pal/pal_fs.h"
#include "rubraview/path.h"
#include "rubraview/picker.h"
#include "rubraview/pal/pal_net.h"

/* Windows FILETIME counts 100-nanosecond intervals since 1601-01-01;
   the Unix epoch is 11644473600 seconds later. */
#define FILETIME_UNIX_EPOCH_DIFF 116444736000000000LL

static int64_t filetime_to_unix_seconds(FILETIME ft) {
    ULARGE_INTEGER v;
    v.LowPart = ft.dwLowDateTime;
    v.HighPart = ft.dwHighDateTime;
    if (v.QuadPart == 0) return 0;
    return (int64_t)((v.QuadPart - (ULONGLONG)FILETIME_UNIX_EPOCH_DIFF) / 10000000ULL);
}

static proven_u8str_view_t arena_dup(proven_arena_t *arena, proven_u8str_view_t src_view) {
    const char *src = (const char *)src_view.ptr;
    size_t n = (size_t)src_view.size;
    proven_result_mem_mut_t res = proven_arena_alloc(arena, n + 1);
    if (!proven_is_ok(res.err)) return PROVEN_LIT("");
    if (n > 0) proven_sys_mem_copy(res.value.ptr, src, n);
    res.value.ptr[n] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)res.value.ptr, .size = n };
}

/* UTF-8 to UTF-16 at the OS call boundary only (§7.2.3). Returns NULL on
   failure; the buffer is arena-allocated. */
static WCHAR *utf8_to_wide(proven_arena_t *arena, proven_u8str_view_t utf8) {
    if (utf8.size > (size_t)INT32_MAX) return NULL;
    int wide_len = MultiByteToWideChar(CP_UTF8, 0, (const char *)utf8.ptr, (int)utf8.size, NULL, 0);
    if (wide_len < 0) return NULL;

    proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, ((size_t)wide_len + 1), sizeof(WCHAR));
    if (!proven_is_ok(res.err)) return NULL;

    WCHAR *wide = (WCHAR*)(void*)res.value.ptr;
    if (wide_len > 0) {
        MultiByteToWideChar(CP_UTF8, 0, (LPCCH)utf8.ptr, (int)utf8.size, wide, wide_len);
    }
    wide[wide_len] = L'\0';
    return wide;
}

/* RV-328 (R377, D-414): a path for kernel32's own file calls (not the shell's): Windows' literal "\\?\" form when it
   needs it (past 247 bytes, a name ending in a dot or a space, a device's name), as 7-Zip's file manager does; as
   it is otherwise. Into `out` of `cap` units. */
#define RV_WPATH 4096
bool rubraview_pal_path_wide(proven_u8str_view_t path, wchar_t *out, size_t cap) {
    if (!path.ptr || path.size == 0 || cap == 0) return false;
    char lit[RV_WPATH * 3];
    const char *src = NULL;
    size_t n = 0;
    if (rubraview_path_win_wants_literal(path) && (n = rubraview_path_win_literal(path, lit, sizeof lit)) > 0) src = lit;
    else {
        if (path.size >= sizeof lit) return false;
        proven_sys_mem_copy(lit, path.ptr, path.size);
        lit[path.size] = '\0';
        src = lit;
        n = path.size;
    }
    (void)n;
    return MultiByteToWideChar(CP_UTF8, 0, src, -1, out, (int)cap) > 0;
}
static bool path_to_wide(proven_u8str_view_t path, WCHAR *out, size_t cap) { return rubraview_pal_path_wide(path, out, cap); }
/* RV-329: the literal form for any absolute path, for a walk whose root is short but whose children may not be */
static bool path_to_wide_always_literal(proven_u8str_view_t path, WCHAR *out, size_t cap) {
    char lit[RV_WPATH * 3];
    size_t n = rubraview_path_win_literal(path, lit, sizeof lit);
    if (n == 0) return path_to_wide(path, out, cap);   /* relative: as it is */
    return MultiByteToWideChar(CP_UTF8, 0, lit, -1, out, (int)cap) > 0;
}
static proven_u8str_view_t wide_to_u8str(proven_arena_t *arena, const WCHAR *wide) {
    if (!wide) return PROVEN_LIT("");
    int utf8_len = WideCharToMultiByte(CP_UTF8, 0, wide, -1, NULL, 0, NULL, NULL);
    if (utf8_len <= 0) return PROVEN_LIT("");

    proven_result_mem_mut_t res = proven_arena_alloc(arena, (size_t)utf8_len);
    if (!proven_is_ok(res.err)) return PROVEN_LIT("");

    WideCharToMultiByte(CP_UTF8, 0, wide, -1, (char*)res.value.ptr, utf8_len, NULL, NULL);
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)res.value.ptr, .size = (size_t)(utf8_len - 1) };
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

rubraview_fs_listing_t rubraview_pal_fs_list_dir(proven_arena_t *arena, proven_u8str_view_t dir_path) {
    return rubraview_pal_fs_list_dir_watched(arena, dir_path, NULL, NULL);
}

rubraview_fs_listing_t rubraview_pal_fs_list_dir_watched(proven_arena_t *arena, proven_u8str_view_t dir_path,
                                                         atomic_int *stop, atomic_int *found) {
    rubraview_fs_listing_t listing = {0};
    if (!arena || dir_path.size == 0 || !dir_path.ptr) return listing;

    proven_u8str_view_t dir_z = arena_dup(arena, rubraview_bytes_view((const char *)dir_path.ptr, dir_path.size));
    if (dir_z.size == 0) return listing;
    dir_z = rubraview_path_normalize_win(arena, dir_z);
    if (rubraview_path_unc(dir_z, NULL, NULL) == RUBRAVIEW_UNC_SERVER) return rubraview_pal_net_shares(arena, dir_z);   /* RV-326 */

    /* FindFirstFileW needs a wildcard pattern: "<dir>\*". */
    proven_u8str_view_t pattern = rubraview_path_join(arena, dir_z, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)"*", .size = 1 });
    WCHAR wide_pattern[RV_WPATH];
    if (pattern.size == 0) { listing.no_room = true; return listing; }
    if (!path_to_wide(pattern, wide_pattern, RV_WPATH)) { listing.unreadable = true; return listing; }

    WIN32_FIND_DATAW find_data;
    HANDLE find = FindFirstFileExW(wide_pattern, FindExInfoBasic, &find_data,
                                   FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE && GetLastError() == ERROR_INVALID_PARAMETER) {
        find = FindFirstFileW(wide_pattern, &find_data);
    }
    if (find == INVALID_HANDLE_VALUE) {
        listing.unreadable = GetLastError() != ERROR_FILE_NOT_FOUND;   /* that one: an empty drive's root */
        return listing;
    }

    entry_buf_t buf = {0};
    bool more = true;
    do {
        if (rubraview_wcmp(find_data.cFileName, L".") == 0 || rubraview_wcmp(find_data.cFileName, L"..") == 0) continue;

        rubraview_fs_entry_t entry = {0};
        entry.name = wide_to_u8str(arena, find_data.cFileName);
        entry.path = rubraview_path_join(arena, dir_z, entry.name);

        ULARGE_INTEGER size;
        size.LowPart = find_data.nFileSizeLow;
        size.HighPart = find_data.nFileSizeHigh;
        entry.size_bytes = (uint64_t)size.QuadPart;
        entry.mtime = filetime_to_unix_seconds(find_data.ftLastWriteTime);
        entry.ctime = filetime_to_unix_seconds(find_data.ftCreationTime);
        entry.is_directory = (find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        entry.is_offline = (find_data.dwFileAttributes & (FILE_ATTRIBUTE_OFFLINE | 0x00040000u | 0x00400000u)) != 0;

        /* no name or no path: it would stand for the folder itself */
        if (entry.name.size == 0 || entry.path.size == 0 || !entry_buf_push(arena, &buf, entry)) { listing.no_room = true; continue; }
        if (found) atomic_fetch_add(found, 1);
    } while (!(stop && atomic_load(stop)) && (more = FindNextFileW(find, &find_data) != 0));
    if (!more && GetLastError() != ERROR_NO_MORE_FILES) listing.unreadable = true;

    FindClose(find);

    listing.entries = buf.data;
    listing.count = buf.count;
    return listing;
}

rubraview_fs_listing_t rubraview_pal_fs_list_prefix(proven_arena_t *arena, proven_u8str_view_t dir_path,
                                                    proven_u8str_view_t stem_prefix) {
    rubraview_fs_listing_t listing = {0};
    if (!arena || dir_path.size == 0 || !dir_path.ptr || stem_prefix.size == 0 || !stem_prefix.ptr) {
        return listing;
    }
    proven_u8str_view_t dir_z = arena_dup(arena, rubraview_bytes_view((const char *)dir_path.ptr, dir_path.size));
    if (dir_z.size == 0) return listing;
    dir_z = rubraview_path_normalize_win(arena, dir_z);
    /* Build "<stem>*" wildcard. */
    proven_result_mem_mut_t pat_res = proven_arena_alloc(arena, stem_prefix.size + 2u);
    if (!proven_is_ok(pat_res.err)) return listing;
    proven_sys_mem_copy(pat_res.value.ptr, stem_prefix.ptr, stem_prefix.size);
    pat_res.value.ptr[stem_prefix.size] = '*';
    pat_res.value.ptr[stem_prefix.size + 1u] = '\0';
    proven_u8str_view_t pat_view = { .ptr = (const proven_byte_t *)pat_res.value.ptr, .size = stem_prefix.size + 1u };
    proven_u8str_view_t pattern = rubraview_path_join(arena, dir_z, pat_view);
    WCHAR wide_pattern[RV_WPATH];
    if (!path_to_wide(pattern, wide_pattern, RV_WPATH)) return listing;

    WIN32_FIND_DATAW find_data;
    HANDLE find = FindFirstFileExW(wide_pattern, FindExInfoBasic, &find_data,
                                   FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE && GetLastError() == ERROR_INVALID_PARAMETER) {
        find = FindFirstFileW(wide_pattern, &find_data);
    }
    if (find == INVALID_HANDLE_VALUE) return listing;

    entry_buf_t buf = {0};
    do {
        if (find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (rubraview_wcmp(find_data.cFileName, L".") == 0 || rubraview_wcmp(find_data.cFileName, L"..") == 0) continue;
        rubraview_fs_entry_t entry = {0};
        entry.name = wide_to_u8str(arena, find_data.cFileName);
        entry.path = rubraview_path_join(arena, dir_z, entry.name);
        ULARGE_INTEGER size;
        size.LowPart = find_data.nFileSizeLow;
        size.HighPart = find_data.nFileSizeHigh;
        entry.size_bytes = (uint64_t)size.QuadPart;
        entry.mtime = filetime_to_unix_seconds(find_data.ftLastWriteTime);
        entry.ctime = filetime_to_unix_seconds(find_data.ftCreationTime);
        entry.is_directory = false;
        entry.is_offline = (find_data.dwFileAttributes & (FILE_ATTRIBUTE_OFFLINE | 0x00040000u | 0x00400000u)) != 0;
        entry_buf_push(arena, &buf, entry);
    } while (FindNextFileW(find, &find_data));
    FindClose(find);

    listing.entries = buf.data;
    listing.count = buf.count;
    return listing;
}

static void push_place(proven_arena_t *arena, entry_buf_t *buf, proven_u8str_view_t name, proven_u8str_view_t path) {
    if (name.size == 0 || path.size == 0) return;
    rubraview_fs_entry_t entry = {0};
    entry.name = name;
    entry.path = path;
    entry.is_directory = true;
    entry_buf_push(arena, buf, entry);
}

static proven_u8str_view_t known_folder_dir(proven_arena_t *arena, const KNOWNFOLDERID *id) {
    proven_u8str_view_t out = PROVEN_LIT("");
    if (!arena || !id) return out;
    PWSTR wide = NULL;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, NULL, &wide)) && wide) {
        DWORD attrs = GetFileAttributesW(wide);
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            out = wide_to_u8str(arena, wide);
        }
    }
    CoTaskMemFree(wide);
    return out;
}

proven_u8str_view_t rubraview_pal_fs_desktop_dir(proven_arena_t *arena) {
    return arena ? known_folder_dir(arena, &FOLDERID_Desktop) : PROVEN_LIT("");
}

proven_u8str_view_t rubraview_pal_fs_downloads_dir(proven_arena_t *arena) {
    return arena ? known_folder_dir(arena, &FOLDERID_Downloads) : PROVEN_LIT("");
}

rubraview_fs_listing_t rubraview_pal_fs_list_places(proven_arena_t *arena) {
    rubraview_fs_listing_t listing = {0};
    if (!arena) return listing;
    entry_buf_t buf = {0};

    /* The usual folders first, where they are on this PC (they may have
       been moved, so they are asked for rather than spelt). */
    static const struct { const KNOWNFOLDERID *id; const char *name; } FOLDERS[] = {
        { &FOLDERID_Profile,   N_("Home") },
        { &FOLDERID_Desktop,   N_("Desktop") },
        { &FOLDERID_Documents, N_("Documents") },
        { &FOLDERID_Downloads, N_("Downloads") },
        { &FOLDERID_Pictures,  N_("Pictures") },
        { &FOLDERID_Videos,    N_("Videos") },
        { &FOLDERID_Music,     N_("Music") },
    };
    for (size_t i = 0; i < sizeof(FOLDERS) / sizeof(FOLDERS[0]); ++i) {
        if (FOLDERS[i].id == &FOLDERID_Desktop) {
            if (known_folder_dir(arena, &FOLDERID_Desktop).size > 0 ||
                known_folder_dir(arena, &FOLDERID_PublicDesktop).size > 0) {
                push_place(arena, &buf, arena_dup(arena, rubraview_bytes_view(FOLDERS[i].name, proven_cstr_len(FOLDERS[i].name))),
                           arena_dup(arena, PROVEN_LIT(RUBRAVIEW_PICKER_DESKTOP)));
            }
            continue;
        }
        proven_u8str_view_t dir = known_folder_dir(arena, FOLDERS[i].id);
        if (dir.size > 0) {
            push_place(arena, &buf, arena_dup(arena, rubraview_bytes_view(FOLDERS[i].name, proven_cstr_len(FOLDERS[i].name))), dir);
        }
    }

    /* Then every drive. Only a fixed disk is asked for its label: asking
       an empty reader or a lost network drive waits on the device. */
    WCHAR roots[512];
    DWORD got = GetLogicalDriveStringsW((DWORD)(sizeof(roots) / sizeof(roots[0])), roots);
    if (got > 0 && got < sizeof(roots) / sizeof(roots[0])) {
        for (const WCHAR *root = roots; *root; root += rubraview_wlen(root) + 1) {
            if (rubraview_wlen(root) < 2 || root[1] != L':') continue;
            UINT type = GetDriveTypeW(root);
            if (type == DRIVE_NO_ROOT_DIR || type == DRIVE_UNKNOWN) continue;

            WCHAR label[MAX_PATH + 1] = L"";
            if (type == DRIVE_FIXED) {
                if (!GetVolumeInformationW(root, label, MAX_PATH + 1, NULL, NULL, NULL, NULL, 0)) label[0] = L'\0';
            } else {
                const WCHAR *kind = type == DRIVE_REMOVABLE ? L"Removable" :
                                    type == DRIVE_CDROM     ? L"CD/DVD" :
                                    type == DRIVE_REMOTE    ? L"Network" : L"";
                rubraview_wcopy(label, MAX_PATH + 1, kind);
            }
            WCHAR name[MAX_PATH + 8];
            if (label[0]) (void)rubraview_wfmt(name, RUBRAVIEW_COUNT_OF(name), "{}: {}", PROVEN_ARG((char)root[0]), PROVEN_ARG(rubraview_wide_view(label)));
            else          (void)rubraview_wfmt(name, RUBRAVIEW_COUNT_OF(name), "{}:", PROVEN_ARG((char)root[0]));
            char path[4] = { (char)root[0], ':', '/', '\0' };
            push_place(arena, &buf, wide_to_u8str(arena, name), arena_dup(arena, rubraview_bytes_view(path, 3)));
        }
    }

    listing.entries = buf.data;
    listing.count = buf.count;
    return listing;
}

rubraview_fs_listing_t rubraview_pal_fs_list_desktop(proven_arena_t *arena) {
    rubraview_fs_listing_t listing = {0};
    if (!arena) return listing;

    proven_u8str_view_t user_dir = known_folder_dir(arena, &FOLDERID_Desktop);
    proven_u8str_view_t pub_dir = known_folder_dir(arena, &FOLDERID_PublicDesktop);

    IShellFolder *desktop = NULL;
    if (SUCCEEDED(SHGetDesktopFolder(&desktop)) && desktop) {
        IEnumIDList *en = NULL;
        HRESULT hr = desktop->lpVtbl->EnumObjects(desktop, NULL, SHCONTF_FOLDERS | SHCONTF_NONFOLDERS, &en);
        if (SUCCEEDED(hr)) {
            entry_buf_t buf = {0};
            PITEMID_CHILD pidl = NULL;
            while (en && en->lpVtbl->Next(en, 1, &pidl, NULL) == S_OK && pidl) {
                SFGAOF attrs = SFGAO_FILESYSTEM;
                PCUITEMID_CHILD child = pidl;
                if (SUCCEEDED(desktop->lpVtbl->GetAttributesOf(desktop, 1, &child, &attrs)) && (attrs & SFGAO_FILESYSTEM)) {
                    STRRET sr = {0};
                    WCHAR path_w[4096];
                    if (SUCCEEDED(desktop->lpVtbl->GetDisplayNameOf(desktop, child, SHGDN_FORPARSING, &sr)) &&
                        SUCCEEDED(StrRetToBufW(&sr, child, path_w, (UINT)RUBRAVIEW_COUNT_OF(path_w))) &&
                        path_w[0] && !(path_w[0] == L':' && path_w[1] == L':')) {
                        size_t plen = rubraview_wlen(path_w);
                        while (plen > 3 && (path_w[plen - 1] == L'\\' || path_w[plen - 1] == L'/')) path_w[--plen] = L'\0';

                        WIN32_FILE_ATTRIBUTE_DATA fad;
                        if (GetFileAttributesExW(path_w, GetFileExInfoStandard, &fad)) {
                            proven_u8str_view_t path_u8 = wide_to_u8str(arena, path_w);
                            proven_u8str_view_t name = rubraview_path_basename(path_u8);
                            if (name.size == 0) name = path_u8;
                            /* Stat attributes determine directory vs file: Windows marks .zip with SFGAO_FOLDER. */
                            bool is_dir = (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                            bool skip = (!is_dir && rubraview_fs_is_desktop_ini(name)) || path_u8.size == 0 ||
                                        (is_dir && ((user_dir.size > 0 && rubraview_path_same(path_u8, user_dir)) ||
                                                    (pub_dir.size > 0 && rubraview_path_same(path_u8, pub_dir))));
                            for (size_t k = 0; !skip && k < buf.count; ++k) {
                                if (rubraview_path_same(buf.data[k].path, path_u8)) skip = true;
                            }
                            if (!skip) {
                                ULARGE_INTEGER sz;
                                sz.LowPart = fad.nFileSizeLow;
                                sz.HighPart = fad.nFileSizeHigh;
                                rubraview_fs_entry_t entry = {
                                    .name = name,
                                    .path = path_u8,
                                    .size_bytes = (uint64_t)sz.QuadPart,
                                    .mtime = filetime_to_unix_seconds(fad.ftLastWriteTime),
                                    .ctime = filetime_to_unix_seconds(fad.ftCreationTime),
                                    .is_directory = is_dir,
                                };
                                entry_buf_push(arena, &buf, entry);
                            }
                        }
                    }
                }
                CoTaskMemFree(pidl);
                pidl = NULL;
            }
            if (en) en->lpVtbl->Release(en);
            desktop->lpVtbl->Release(desktop);
            listing.entries = buf.data;
            listing.count = buf.count;
            return listing;
        }
        desktop->lpVtbl->Release(desktop);
    }

    /* Fallback if Shell enumeration fails: merge User Desktop and Public Desktop directories. */
    rubraview_fs_listing_t user_list = user_dir.size > 0 ? rubraview_pal_fs_list_dir(arena, user_dir) : (rubraview_fs_listing_t){0};
    rubraview_fs_listing_t pub_list = pub_dir.size > 0 ? rubraview_pal_fs_list_dir(arena, pub_dir) : (rubraview_fs_listing_t){0};
    return rubraview_fs_merge_listings(arena, &user_list, &pub_list, true);
}

proven_u8str_view_t rubraview_pal_fs_absolute(proven_arena_t *arena, proven_u8str_view_t path) {
    if (!arena || path.size == 0) return path;
    proven_u8str_view_t path_z = arena_dup(arena, rubraview_bytes_view((const char *)path.ptr, path.size));
    if (path_z.size == 2 && path_z.ptr[1] == ':' &&
        ((path_z.ptr[0] >= 'A' && path_z.ptr[0] <= 'Z') || (path_z.ptr[0] >= 'a' && path_z.ptr[0] <= 'z'))) {
        char root[4] = { (char)path_z.ptr[0], ':', '\\', '\0' };
        path_z = arena_dup(arena, rubraview_bytes_view(root, 3));
    }
    path_z = rubraview_path_normalize_win(arena, path_z);
    WCHAR *wide = utf8_to_wide(arena, path_z);
    if (!wide || GetFileAttributesW(wide) == INVALID_FILE_ATTRIBUTES) return path_z;
    WCHAR full[MAX_PATH * 2];
    DWORD got = GetFullPathNameW(wide, (DWORD)(sizeof(full) / sizeof(full[0])), full, NULL);
    if (got == 0 || got >= sizeof(full) / sizeof(full[0])) return path_z;
    proven_u8str_view_t out = wide_to_u8str(arena, full);
    return out.size > 0 ? rubraview_path_normalize_win(arena, out) : path_z;
}

/* RV-392 (R437.6): made whole by its letters alone, nothing asked of the disk or the network */
proven_u8str_view_t rubraview_pal_fs_full_path(proven_arena_t *arena, proven_u8str_view_t path) {
    if (!arena || path.size == 0) return path;
    proven_u8str_view_t path_z = arena_dup(arena, rubraview_bytes_view((const char *)path.ptr, path.size));
    if (path_z.size == 2 && path_z.ptr[1] == ':' &&
        ((path_z.ptr[0] >= 'A' && path_z.ptr[0] <= 'Z') || (path_z.ptr[0] >= 'a' && path_z.ptr[0] <= 'z'))) {
        char root[4] = { (char)path_z.ptr[0], ':', '\\', '\0' };   /* "C:" is the drive, not the folder last used on it */
        path_z = arena_dup(arena, rubraview_bytes_view(root, 3));
    }
    path_z = rubraview_path_normalize_win(arena, path_z);
    WCHAR *wide = utf8_to_wide(arena, path_z);
    if (!wide) return path_z;
    WCHAR full[MAX_PATH * 2];
    DWORD got = GetFullPathNameW(wide, (DWORD)(sizeof(full) / sizeof(full[0])), full, NULL);
    if (got == 0 || got >= sizeof(full) / sizeof(full[0])) return path_z;
    proven_u8str_view_t out = wide_to_u8str(arena, full);
    return out.size > 0 ? rubraview_path_normalize_win(arena, out) : path_z;
}

proven_u8str_view_t rubraview_pal_fs_expand_env(proven_arena_t *arena, proven_u8str_view_t path) {
    if (!arena || path.size == 0) return path;
    proven_u8str_view_t path_z = arena_dup(arena, rubraview_bytes_view((const char *)path.ptr, path.size));
    WCHAR *wide = utf8_to_wide(arena, path_z);
    if (!wide) return path_z;
    WCHAR full[MAX_PATH * 2];
    DWORD got = ExpandEnvironmentStringsW(wide, full, (DWORD)(sizeof(full) / sizeof(full[0])));
    if (got == 0 || got > sizeof(full) / sizeof(full[0])) return path_z;
    proven_u8str_view_t out = wide_to_u8str(arena, full);
    return out.size > 0 ? out : path_z;
}

bool rubraview_pal_fs_stat(proven_arena_t *arena, proven_u8str_view_t path, rubraview_fs_entry_t *out_entry) {
    if (!arena || !out_entry || path.size == 0) return false;

    proven_u8str_view_t path_z = arena_dup(arena, rubraview_bytes_view((const char *)path.ptr, path.size));
    if (path_z.size == 0) return false;
    if (path_z.size == 2 && path_z.ptr[1] == ':' &&
        ((path_z.ptr[0] >= 'A' && path_z.ptr[0] <= 'Z') || (path_z.ptr[0] >= 'a' && path_z.ptr[0] <= 'z'))) {
        char root[4] = { (char)path_z.ptr[0], ':', '\\', '\0' };
        path_z = arena_dup(arena, rubraview_bytes_view(root, 3));
    }
    path_z = rubraview_path_normalize_win(arena, path_z);

    WCHAR wide_path[RV_WPATH];   /* RV-410: not from the arena: a caller asks for one file with a 4 KB one, and it always failed */
    if (!path_to_wide(path_z, wide_path, RV_WPATH)) return false;

    if (rubraview_path_unc(path_z, NULL, NULL) == RUBRAVIEW_UNC_SERVER) {   /* RV-326: a server alone is a folder of its shares */
        rubraview_fs_listing_t shares = rubraview_pal_net_shares(arena, path_z);
        if (!shares.entries) return false;
        *out_entry = (rubraview_fs_entry_t){ .path = path_z, .name = path_z, .is_directory = true };
        return true;
    }
    WIN32_FILE_ATTRIBUTE_DATA attrs;
    if (!GetFileAttributesExW(wide_path, GetFileExInfoStandard, &attrs)) return false;

    ULARGE_INTEGER size;
    size.LowPart = attrs.nFileSizeLow;
    size.HighPart = attrs.nFileSizeHigh;

    *out_entry = (rubraview_fs_entry_t){0};
    out_entry->path = path_z;
    out_entry->name = rubraview_path_basename(path_z);
    out_entry->size_bytes = (uint64_t)size.QuadPart;
    out_entry->mtime = filetime_to_unix_seconds(attrs.ftLastWriteTime);
    out_entry->ctime = filetime_to_unix_seconds(attrs.ftCreationTime);
    out_entry->is_directory = (attrs.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    return true;
}

uint32_t rubraview_pal_host_codepage(void) { return (uint32_t)GetACP(); }   /* RV-239 */

proven_u8str_view_t rubraview_pal_transcode_codepage(proven_arena_t *arena, proven_u8str_view_t bytes, uint32_t codepage_id) {
    proven_u8str_view_t empty = PROVEN_LIT("");
    if (!arena || bytes.size == 0 || !bytes.ptr || bytes.size > (size_t)INT32_MAX) return empty;

    /* 0 means CP_ACP, the host's active code page — CP949 on a Korean
       Windows, Shift-JIS on a Japanese one (§3.8.3 step 3). */
    UINT cp = (codepage_id == 0) ? CP_ACP : (UINT)codepage_id;

    int wide_len = MultiByteToWideChar(cp, 0, (LPCCH)bytes.ptr, (int)bytes.size, NULL, 0);
    if (wide_len <= 0) return empty;

    proven_result_mem_mut_t wide_res = rubraview_arena_alloc_array(arena, (size_t)wide_len, sizeof(WCHAR));
    if (!proven_is_ok(wide_res.err)) return empty;
    WCHAR *wide = (WCHAR*)(void*)wide_res.value.ptr;

    if (MultiByteToWideChar(cp, 0, (LPCCH)bytes.ptr, (int)bytes.size, wide, wide_len) != wide_len) return empty;

    int utf8_len = WideCharToMultiByte(CP_UTF8, 0, wide, wide_len, NULL, 0, NULL, NULL);
    if (utf8_len <= 0) return empty;

    /* The null-terminated allocation invariant (§7.2.3) holds here too:
       the name goes on to sorting, matching and text rendering. */
    proven_result_mem_mut_t res = proven_arena_alloc(arena, (size_t)utf8_len + 1);
    if (!proven_is_ok(res.err)) return empty;

    if (WideCharToMultiByte(CP_UTF8, 0, wide, wide_len, (char*)res.value.ptr, utf8_len, NULL, NULL) != utf8_len) {
        return empty;
    }
    res.value.ptr[utf8_len] = '\0';

    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)res.value.ptr, .size = (size_t)utf8_len };
}

proven_u8str_view_t rubraview_pal_encode_codepage(proven_arena_t *arena, proven_u8str_view_t utf8, uint32_t codepage_id) {
    proven_u8str_view_t empty = PROVEN_LIT("");
    if (!arena || utf8.size == 0 || !utf8.ptr || utf8.size > (size_t)INT32_MAX) return empty;
    UINT cp = (codepage_id == 0) ? CP_ACP : (UINT)codepage_id;
    if (cp == CP_UTF8) return empty;

    int wide_len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (LPCCH)utf8.ptr, (int)utf8.size, NULL, 0);
    if (wide_len <= 0) return empty;
    proven_result_mem_mut_t wide_res = rubraview_arena_alloc_array(arena, (size_t)wide_len, sizeof(WCHAR));
    if (!proven_is_ok(wide_res.err)) return empty;
    WCHAR *wide = (WCHAR*)(void*)wide_res.value.ptr;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (LPCCH)utf8.ptr, (int)utf8.size, wide, wide_len) != wide_len) return empty;

    /* A character the code page lacks would become '?' or a look-alike:
       for a password that is a different password, so it is refused. */
    BOOL used_default = FALSE;
    int out_len = WideCharToMultiByte(cp, WC_NO_BEST_FIT_CHARS, wide, wide_len, NULL, 0, NULL, &used_default);
    if (out_len <= 0 || used_default) return empty;
    proven_result_mem_mut_t res = proven_arena_alloc(arena, (size_t)out_len + 1);
    if (!proven_is_ok(res.err)) return empty;
    if (WideCharToMultiByte(cp, WC_NO_BEST_FIT_CHARS, wide, wide_len, (char*)res.value.ptr, out_len, NULL, &used_default) != out_len ||
        used_default) return empty;
    res.value.ptr[out_len] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)res.value.ptr, .size = (size_t)out_len };
}

bool rubraview_pal_fs_exists(proven_u8str_view_t path) {
    if (path.size == 0 || !path.ptr) return false;
    WCHAR wide[RV_WPATH];
    if (!path_to_wide(path, wide, RV_WPATH)) return false;   /* RV-328 */

    return GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES;
}

proven_u8str_view_t rubraview_pal_fs_read_file(proven_arena_t *arena, proven_u8str_view_t path, size_t max_bytes) {
    proven_u8str_view_t empty = PROVEN_LIT("");
    if (!arena || path.size == 0 || !path.ptr) return empty;

    proven_u8str_view_t path_z = arena_dup(arena, rubraview_bytes_view((const char *)path.ptr, path.size));
    if (path_z.size == 0) return empty;

    /* UTF-16 for the same reason as writing: a Hangul user name. */
    WCHAR wide[RV_WPATH];
    if (!path_to_wide(path_z, wide, RV_WPATH)) return empty;
    FILE *file = _wfopen(wide, L"rb");
    if (!file) return empty;

    if (fseek(file, 0, SEEK_END) != 0) { fclose(file); return empty; }
    long size = ftell(file);
    if (size < 0 || (size_t)size > max_bytes) { fclose(file); return empty; }
    rewind(file);

    proven_result_mem_mut_t res = proven_arena_alloc(arena, (size_t)size + 1);
    if (!proven_is_ok(res.err)) { fclose(file); return empty; }

    size_t read = fread(res.value.ptr, 1, (size_t)size, file);
    fclose(file);

    res.value.ptr[read] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)res.value.ptr, .size = read };
}

bool rubraview_pal_fs_writer_open(rubraview_fs_writer_t *writer, proven_u8str_view_t path) {
    if (!writer) return false;
    *writer = (rubraview_fs_writer_t){0};
    if (path.size == 0 || !path.ptr || path.size >= 4096) return false;
    WCHAR wide[RV_WPATH];
    if (!path_to_wide(path, wide, RV_WPATH)) return false;
    /* CREATE_NEW: a file of that name already there is never written over. */
    HANDLE h = CreateFileW(wide, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    writer->os = h;
    return true;
}

bool rubraview_pal_fs_writer_write(rubraview_fs_writer_t *writer, proven_mem_view_t bytes_view) {
    const void *bytes = (const void *)bytes_view.ptr;
    size_t size = (size_t)bytes_view.size;
    if (!writer || !writer->os || writer->failed) return false;
    const uint8_t *p = bytes;
    while (size > 0) {
        DWORD chunk = size > (1u << 30) ? (1u << 30) : (DWORD)size, done = 0;
        if (!WriteFile((HANDLE)writer->os, p, chunk, &done, NULL) || done != chunk) { writer->failed = true; return false; }
        p += chunk;
        size -= chunk;
        writer->written += chunk;
    }
    return true;
}

bool rubraview_pal_fs_writer_close(rubraview_fs_writer_t *writer) {
    if (!writer || !writer->os) return false;
    bool ok = !writer->failed && FlushFileBuffers((HANDLE)writer->os);
    if (!CloseHandle((HANDLE)writer->os)) ok = false;
    writer->os = NULL;
    return ok;
}

void rubraview_pal_fs_writer_abort(rubraview_fs_writer_t *writer, proven_u8str_view_t path) {
    if (writer && writer->os) {
        CloseHandle((HANDLE)writer->os);
        writer->os = NULL;
    }
    (void)rubraview_pal_fs_delete(path);
}

/* What became of a write: nothing made (`why` says it was for want of room), begun but not whole, or whole. */
typedef enum { WROTE_NOTHING, WROTE_PART, WROTE_ALL } wrote_t;

static wrote_t write_wide(WCHAR *wide, proven_u8str_view_t contents, bool to_disk, bool *no_room) {
    /* The folder the file goes in is made first: on a first run the
       settings folder does not exist yet (0.0.6 on the owner's PC: "could
       not write settings.ini" on every change in the settings window). */
    for (size_t i = 3; wide[i] != L'\0'; ++i) {
        if (wide[i] != L'\\' && wide[i] != L'/') continue;
        WCHAR saved = wide[i];
        wide[i] = L'\0';
        CreateDirectoryW(wide, NULL);   /* an existing level is fine; a real failure shows below */
        wide[i] = saved;
    }
    HANDLE file = CreateFileW(wide, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        DWORD why = GetLastError();
        if (no_room) *no_room = why == ERROR_DISK_FULL || why == ERROR_HANDLE_DISK_FULL || why == ERROR_DISK_QUOTA_EXCEEDED;
        return WROTE_NOTHING;
    }
    bool ok = true;
    for (size_t at = 0; ok && at < contents.size;) {
        DWORD ask = contents.size - at > (64u << 20) ? (64u << 20) : (DWORD)(contents.size - at), put = 0;
        ok = WriteFile(file, contents.ptr + at, ask, &put, NULL) && put > 0;
        at += put;
    }
    if (ok && to_disk) ok = FlushFileBuffers(file) != 0;
    if (!CloseHandle(file)) ok = false;
    return ok ? WROTE_ALL : WROTE_PART;
}

bool rubraview_pal_fs_write_file(proven_u8str_view_t path, proven_u8str_view_t contents) {
    /* UTF-16, not the ANSI code page: a user name in Hangul puts Hangul in %APPDATA%. RV-328: a long path too. */
    WCHAR wide[RV_WPATH];
    return path_to_wide(path, wide, RV_WPATH) && write_wide(wide, contents, false, NULL) == WROTE_ALL;
}

/* D-120: a viewer that died between writing "<name>.<pid>-<tick>.tmp" and
   exchanging it left that file beside the state file for good. Before a
   state file is written, those of processes that are gone are removed —
   never one whose process still runs (it may be mid-write), and never
   this process's own. */
static void sweep_state_temps(const char *final) {
    WCHAR pattern[4096], found_path[4096];
    char pattern_utf8[4096];
    int n = rubraview_fmt(pattern_utf8, sizeof(pattern_utf8), "{}.*.tmp", PROVEN_ARG(final));
    if (n <= 0 || (size_t)n >= sizeof(pattern_utf8)) return;
    if (!path_to_wide(rubraview_bytes_view(pattern_utf8, n), pattern, RV_WPATH)) return;
    const char *slash = rubraview_cstr_rchr(final, '\\'), *other = rubraview_cstr_rchr(final, '/');
    if (other && (!slash || other > slash)) slash = other;
    const char *base = slash ? slash + 1 : final;
    size_t dir_len = (size_t)(base - final);

    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW(pattern, &data);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        char name[1024];
        if (WideCharToMultiByte(CP_UTF8, 0, data.cFileName, -1, name, sizeof(name), NULL, NULL) <= 0) continue;
        uint32_t pid = 0;
        if (!rubraview_path_state_temp((proven_u8str_view_t){ .ptr = (const proven_byte_t *)name, .size = proven_cstr_len(name) }, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)base, .size = proven_cstr_len(base) }, &pid)) continue;
        if (pid == GetCurrentProcessId()) continue;
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (process) {
            DWORD code = 0;
            bool runs = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
            CloseHandle(process);
            if (runs) continue;
        } else if (GetLastError() == ERROR_ACCESS_DENIED) {
            continue;   /* someone's process, alive */
        }
        char whole[4096];
        int m = rubraview_fmt(whole, sizeof(whole), "{}{}", PROVEN_ARG(rubraview_bytes_view(final, (int)dir_len)), PROVEN_ARG(name));
        if (m > 0 && (size_t)m < sizeof(whole) && path_to_wide(rubraview_bytes_view(whole, m), found_path, RV_WPATH)) DeleteFileW(found_path);
    } while (FindNextFileW(find, &data));
    FindClose(find);
}

bool rubraview_pal_fs_write_file_atomic(proven_u8str_view_t path, proven_u8str_view_t contents) {
    if (path.size == 0 || !path.ptr || path.size >= 4000) return false;
    char temp[4096], final[4096];
    WCHAR wide_temp[RV_WPATH], wide_final[RV_WPATH];
    proven_sys_mem_copy(final, path.ptr, path.size);
    final[path.size] = '\0';
    sweep_state_temps(final);
    /* The process and its count of these: two viewers, or two writes of one, never share it. */
    static LONG volatile count = 0;
    int n = rubraview_fmt(temp, sizeof(temp), "{}.{}-{}.tmp", PROVEN_ARG(final), PROVEN_ARG((unsigned long)GetCurrentProcessId()),
                          PROVEN_ARG((unsigned long)InterlockedIncrement(&count)));
    if (n <= 0 || (size_t)n >= sizeof(temp)) return false;
    if (!path_to_wide(rubraview_bytes_view(temp, n), wide_temp, RV_WPATH) || !path_to_wide(path, wide_final, RV_WPATH)) return false;
    bool no_room = false;
    wrote_t wrote = write_wide(wide_temp, contents, true, &no_room);
    if (wrote == WROTE_ALL) {
        /* Another viewer may have the file open to read for a moment. */
        for (int attempt = 0; attempt < 10; ++attempt) {
            if (MoveFileExW(wide_temp, wide_final, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
            Sleep(20);
        }
    }
    if (wrote != WROTE_NOTHING) DeleteFileW(wide_temp);
    /* RV-411 (RFC-0017 F-3): in place only where no file can be made beside it or the exchange is refused. A disk that
       would not take the new text would take the old one's place with nothing. */
    if (wrote == WROTE_PART || no_room) return false;
    return write_wide(wide_final, contents, true, NULL) == WROTE_ALL;
}

/* One for the user, across sessions where Windows lets it be; else for this session. */
static HANDLE volatile g_config_mutex = NULL;

bool rubraview_pal_config_lock(uint32_t wait_ms) {
    if (!g_config_mutex) {   /* two threads may come here at once: the first one's handle is kept, the other's closed */
        HANDLE made = CreateMutexW(NULL, FALSE, L"Global\\Rubraview_Config_Mutex");
        if (!made) made = CreateMutexW(NULL, FALSE, L"Local\\Rubraview_Config_Mutex");
        if (!made) return false;
        if (InterlockedCompareExchangePointer((void *volatile *)&g_config_mutex, made, NULL)) CloseHandle(made);
    }
    DWORD got = WaitForSingleObject(g_config_mutex, wait_ms);
    /* Abandoned: a viewer died holding it. The file is whole all the same (it is exchanged, not written into). */
    return got == WAIT_OBJECT_0 || got == WAIT_ABANDONED;
}

void rubraview_pal_config_unlock(void) {
    if (g_config_mutex) ReleaseMutex(g_config_mutex);
}

/* ---- mapped files that go away (2026-09-29) ----
   A read from a view whose file has gone (a network drive dropped, a card
   pulled out) raises EXCEPTION_IN_PAGE_ERROR in whatever thread touched
   it — a decoder, the tile thread — and nothing there can catch it. The
   guard below owns only the ranges it was told about: on the first such
   error it swaps the view for reserved memory at the same addresses, and
   from then on commits a zero page wherever that memory is touched. The
   reader gets zeros, decodes nothing, and says the page failed. */

#define GUARDED_MAPS 16

static struct {
    uintptr_t base;
    uint64_t size;
    volatile LONG lost;
} g_guarded[GUARDED_MAPS];
static SRWLOCK g_guard_lock = SRWLOCK_INIT;
static PVOID g_guard_handler;

static LONG CALLBACK mapping_guard(PEXCEPTION_POINTERS info) {
    DWORD code = info->ExceptionRecord->ExceptionCode;
    if ((code != EXCEPTION_IN_PAGE_ERROR && code != EXCEPTION_ACCESS_VIOLATION) ||
        info->ExceptionRecord->NumberParameters < 2) return EXCEPTION_CONTINUE_SEARCH;
    uintptr_t at = (uintptr_t)info->ExceptionRecord->ExceptionInformation[1];
    for (int i = 0; i < GUARDED_MAPS; ++i) {
        uintptr_t base = g_guarded[i].base;
        if (!base || at < base || at - base >= g_guarded[i].size) continue;
        if (code == EXCEPTION_IN_PAGE_ERROR) {
            AcquireSRWLockExclusive(&g_guard_lock);
            if (!g_guarded[i].lost) {
                UnmapViewOfFile((void*)base);
                if (!VirtualAlloc((void*)base, (SIZE_T)g_guarded[i].size, MEM_RESERVE, PAGE_READONLY)) {
                    ReleaseSRWLockExclusive(&g_guard_lock);
                    return EXCEPTION_CONTINUE_SEARCH;
                }
                InterlockedExchange(&g_guarded[i].lost, 1);
            }
            ReleaseSRWLockExclusive(&g_guard_lock);
        } else if (!g_guarded[i].lost) {
            /* another thread is between the unmap and the reserve */
            for (int wait = 0; wait < 1000 && !g_guarded[i].lost; ++wait) Sleep(1);
            if (!g_guarded[i].lost) return EXCEPTION_CONTINUE_SEARCH;
        }
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        uintptr_t page = at & ~((uintptr_t)si.dwPageSize - 1);
        if (!VirtualAlloc((void*)page, si.dwPageSize, MEM_COMMIT, PAGE_READONLY)) return EXCEPTION_CONTINUE_SEARCH;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static void guard_add(proven_mem_view_t view_view) {
    const void *view = (const void *)view_view.ptr;
    uint64_t size = (uint64_t)view_view.size;
    AcquireSRWLockExclusive(&g_guard_lock);
    if (!g_guard_handler) g_guard_handler = AddVectoredExceptionHandler(1, mapping_guard);
    for (int i = 0; i < GUARDED_MAPS; ++i) {
        if (g_guarded[i].base) continue;
        g_guarded[i].size = size;
        g_guarded[i].lost = 0;
        g_guarded[i].base = (uintptr_t)view;
        break;
    }
    ReleaseSRWLockExclusive(&g_guard_lock);
}

/* True when the view had been swapped for zeros (it is then freed, not unmapped). */
static bool guard_remove(const void *view) {
    bool lost = false;
    AcquireSRWLockExclusive(&g_guard_lock);
    for (int i = 0; i < GUARDED_MAPS; ++i) {
        if (g_guarded[i].base != (uintptr_t)view) continue;
        lost = g_guarded[i].lost != 0;
        g_guarded[i].base = 0;
        break;
    }
    ReleaseSRWLockExclusive(&g_guard_lock);
    return lost;
}

bool rubraview_pal_fs_mapping_lost(const rubraview_fs_mapping_t *mapping) {
    if (!mapping || !mapping->os) return false;
    for (int i = 0; i < GUARDED_MAPS; ++i) {
        if (g_guarded[i].base == (uintptr_t)mapping->os) return g_guarded[i].lost != 0;
    }
    return false;
}

bool rubraview_pal_fs_map(proven_u8str_view_t path, rubraview_fs_mapping_t *out) {
    if (!out) return false;
    *out = (rubraview_fs_mapping_t){0};
    WCHAR wide[RV_WPATH];
    if (path.size == 0 || !path_to_wide(path, wide, RV_WPATH)) return false;
    HANDLE file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    HANDLE section = NULL;
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0) {
        section = CreateFileMappingW(file, NULL, PAGE_READONLY, 0, 0, NULL);
    }
    CloseHandle(file);   /* the section keeps what it needs */
    if (!section) return false;
    const void *view = MapViewOfFile(section, FILE_MAP_READ, 0, 0, 0);
    CloseHandle(section);   /* the view keeps the section */
    if (!view) return false;
    out->data = (const uint8_t*)view;
    out->size = (uint64_t)size.QuadPart;
    out->os = (void*)view;
    guard_add(rubraview_mem_view(view, out->size));
    return true;
}

void rubraview_pal_fs_unmap(rubraview_fs_mapping_t *mapping) {
    if (mapping && mapping->os) {
        if (guard_remove(mapping->os)) VirtualFree(mapping->os, 0, MEM_RELEASE);   /* the zeros it became */
        else UnmapViewOfFile(mapping->os);
    }
    if (mapping) *mapping = (rubraview_fs_mapping_t){0};
}

uint8_t *rubraview_pal_read_heap(const wchar_t *path, size_t max, bool beside_writer, size_t *out_size) {
    *out_size = 0;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE | (beside_writer ? FILE_SHARE_WRITE : 0u), NULL,
                           OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER n;
    uint8_t *out = NULL;
    if (GetFileSizeEx(h, &n) && n.QuadPart > 0 && (uint64_t)n.QuadPart <= max && (out = rubraview_alloc((size_t)n.QuadPart)) != NULL) {
        size_t size = (size_t)n.QuadPart, at = 0;
        while (at < size) {
            DWORD got = 0;
            if (!ReadFile(h, out + at, size - at > (1u << 30) ? 1u << 30 : (DWORD)(size - at), &got, NULL) || got == 0) break;
            at += got;
        }
        if (at == size) *out_size = size;
        else { rubraview_free(out); out = NULL; }   /* shorter than it said: nothing */
    }
    CloseHandle(h);
    return out;
}

#endif /* _WIN32 */

/* ---- file management (§3.18), RV-070 / RV-071 ---- */

/* A stack-based converter for the calls below, which take no arena. The
   path is bounded by MAX_PATH anyway at the OS boundary. */
/* SHFileOperationW needs a double-null-terminated list, so the path is
   copied into a buffer with room for the second terminator. */
static bool to_wide_double_null(proven_u8str_view_t path, WCHAR *out, size_t capacity) {
    if (path.size == 0 || path.size >= capacity) return false;

    char narrow[MAX_PATH * 4];
    if (path.size >= sizeof(narrow)) return false;
    proven_sys_mem_copy(narrow, path.ptr, path.size);
    narrow[path.size] = '\0';

    int written = MultiByteToWideChar(CP_UTF8, 0, narrow, -1, out, (int)capacity - 1);
    if (written <= 0) return false;

    out[written] = L'\0';   /* the second terminator */
    return true;
}

/* The shell's recycle of one plain path (under MAX_PATH, no odd name). ALLOWUNDO is what puts it in the Recycle Bin;
   NOCONFIRMATION because the viewer already asked; RV-329: WANTNUKEWARNING so that where it cannot be recycled (a
   network folder, a file too big for the bin) Windows asks before it is deleted for good, never doing so unasked. */
static HWND g_shell_owner;

void rubraview_pal_fs_set_owner(void *native_window) { g_shell_owner = (HWND)native_window; }

/* The owner for the shell's question: the window set, when this is its thread (owned from another thread, a dialog
   can wait on a thread that waits on it), the window in front of it brought forward. */
static HWND shell_owner(void) {
    HWND h = g_shell_owner;
    if (!h || !IsWindow(h) || GetWindowThreadProcessId(h, NULL) != GetCurrentThreadId()) return NULL;
    HWND pop = GetLastActivePopup(h);   /* the Edit window or a card over it, when one is active */
    return pop && IsWindowVisible(pop) ? pop : h;
}

/* RV-376 */
static WCHAR g_last_as[RV_WPATH];   /* the path the shell was last given to recycle */
static uint64_t g_last_since;       /* and when (FILETIME units) */
static bool g_last_for_good;   /* the last recycle was a delete for good the user said yes to (no bin there) */

bool rubraview_pal_fs_recycle_was_delete(void) { return g_last_for_good; }

/* RV-329: whether Windows keeps a Recycle Bin for the path: a fixed drive's. A network folder (a share, a mapped drive)
   and a removable one have none: there the shell deletes for good, and with no question asked it did so silently. */
static bool path_has_bin(proven_u8str_view_t path) {
    const char *p = (const char *)path.ptr;
    if (path.size >= 6 && rubraview_path_is_sep(p[0]) && rubraview_path_is_sep(p[1]) && p[2] == '?' && rubraview_path_is_sep(p[3]) && p[5] == ':')
        { p += 4; path.size -= 4; }   /* T661: "\\?\C:\..." is the drive's, not a share */
    if (path.size < 2) return true;
    if (rubraview_path_is_sep(p[0]) && rubraview_path_is_sep(p[1])) return false;   /* \\server\share */
    if (p[1] != ':') return true;
    WCHAR root[4] = { (WCHAR)(unsigned char)p[0], L':', L'\\', 0 };
    return GetDriveTypeW(root) == DRIVE_FIXED;
}

static bool shell_recycle_asking(const WCHAR *plain, bool ask);
static bool shell_recycle(const WCHAR *plain) { return shell_recycle_asking(plain, false); }

/* `ask`: where there is no bin, Windows' own question ("permanently delete?"), owned by the viewer so it is in front;
   without it the shell deleted for good and said nothing (VM, 2026-11-28). */
static bool shell_recycle_asking(const WCHAR *plain, bool ask) {
    size_t n = rubraview_wlen(plain);
    WCHAR list[MAX_PATH + 2];
    if (n == 0 || n >= MAX_PATH) return false;
    proven_sys_mem_copy(list, plain, n * sizeof(WCHAR));
    list[n] = L'\0';
    list[n + 1] = L'\0';   /* SHFileOperation's list ends in two NULs */
    proven_sys_mem_copy(g_last_as, list, (n + 1) * sizeof(WCHAR));   /* RV-376: where the bin will say it came from */
    g_last_since = rubraview_pal_fs_bin_now();
    SHFILEOPSTRUCTW op = {0};
    op.hwnd = shell_owner();   /* RV-329: Windows' question in front of the viewer, not behind it */
    op.wFunc = FO_DELETE;
    op.pFrom = list;
    op.fFlags = FOF_ALLOWUNDO | FOF_NOERRORUI | FOF_SILENT | FOF_WANTNUKEWARNING | (ask ? 0 : FOF_NOCONFIRMATION);
    bool ok = SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
    g_last_for_good = ok && ask;
    return ok;
}

/* Whether a wide path, without a "\\?\" in front, is one the shell takes as it is. */
static bool wide_plain_ok(const WCHAR *w) {
    char u[MAX_PATH * 4];
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, u, (int)sizeof u, NULL, NULL);
    return n > 1 && rubraview_wlen(w) < MAX_PATH && !rubraview_path_win_wants_literal((proven_u8str_view_t){ .ptr = (const proven_byte_t *)u, .size = (size_t)n - 1 });
}

static const WCHAR *wide_unliteral(const WCHAR *w) {
    return (w[0] == L'\\' && w[1] == L'\\' && w[2] == L'?' && w[3] == L'\\') ? w + 4 : w;
}

/* RV-329 (owner, 2026-11-28: "휴지통 보내기 ... 반영해 주세요"): a path the shell cannot take (past MAX_PATH, a name
   ending in a dot or a space, a device's name) is recycled all the same, on a local drive: by its 8.3 form when
   Windows keeps one, else moved first (one rename on its own volume) to the nearest folder above it the shell can
   take, under a name it can, and recycled from there (the bin then names that folder as where it was). Never
   deleted instead: false when neither can be done, and a move made is put back. */
static bool recycle_literal(proven_u8str_view_t path) {
    const char *p = (const char *)path.ptr;
    if (path.size < 4 || p[1] != ':' || !rubraview_path_is_sep(p[2])) return false;   /* a drive's path; a share's has no bin */
    WCHAR root[4] = { (WCHAR)(unsigned char)p[0], L':', L'\\', 0 };
    UINT type = GetDriveTypeW(root);
    if (type != DRIVE_FIXED) return false;   /* a removable drive has no bin either */
    WCHAR lit[RV_WPATH], shortp[RV_WPATH];
    if (!path_to_wide(path, lit, RV_WPATH) || GetFileAttributesW(lit) == INVALID_FILE_ATTRIBUTES) return false;
    DWORD sn = GetShortPathNameW(lit, shortp, RV_WPATH);
    if (sn > 0 && sn < RV_WPATH && wide_plain_ok(wide_unliteral(shortp)) && shell_recycle(wide_unliteral(shortp))) return true;

    /* the nearest folder above it the shell takes, with room for a name */
    size_t cut = path.size;
    while (cut > 0 && !rubraview_path_is_sep(p[cut - 1])) cut--;
    proven_u8str_view_t leaf = { .ptr = path.ptr + cut, .size = path.size - cut };
    char name[200];
    size_t ln = leaf.size < 110 ? leaf.size : 110;
    while (ln > 0 && ln < leaf.size && (leaf.ptr[ln] & 0xC0) == 0x80) ln--;   /* never half a character */
    if (ln) proven_sys_mem_copy(name, leaf.ptr, ln);
    while (ln > 0 && (name[ln - 1] == '.' || name[ln - 1] == ' ')) ln--;
    name[ln] = '\0';
    if (ln == 0 || !rubraview_path_name_ok((proven_u8str_view_t){ .ptr = (const proven_byte_t *)name, .size = ln })) {
        char safe[200];
        int k = rubraview_fmt_cut(safe, sizeof safe, "_{}", PROVEN_ARG(rubraview_bytes_view(name, (int)ln)));
        if (k <= 0) return false;
        proven_sys_mem_copy(name, safe, (size_t)k + 1);
        ln = (size_t)k;
    }
    size_t at = cut > 0 ? cut - 1 : 0;   /* the separator before the leaf */
    for (;;) {
        proven_u8str_view_t dir = { .ptr = path.ptr, .size = at };
        if (at == 2) dir.size = 3;   /* "C:\" */
        if (dir.size >= 3 && dir.size + 1 + ln + 8 < 200 && !rubraview_path_win_wants_literal(dir)) break;
        if (at <= 2) return false;
        do at--; while (at > 2 && !rubraview_path_is_sep(p[at]));
    }
    char staged[400];
    WCHAR wstaged[RV_WPATH];
    for (int i = 1; i < 100; ++i) {
        int k = i == 1 ? rubraview_fmt(staged, sizeof staged, "{}\\{}", PROVEN_ARG(rubraview_bytes_view(p, at == 2 ? 2 : (int)at)), PROVEN_ARG(name))
                       : rubraview_fmt(staged, sizeof staged, "{}\\{} ({})", PROVEN_ARG(rubraview_bytes_view(p, at == 2 ? 2 : (int)at)), PROVEN_ARG(name), PROVEN_ARG(i));
        if (k <= 0 || MultiByteToWideChar(CP_UTF8, 0, staged, -1, wstaged, RV_WPATH) <= 0) return false;
        if (GetFileAttributesW(wstaged) != INVALID_FILE_ATTRIBUTES) continue;
        if (!MoveFileExW(lit, wstaged, 0)) return false;   /* one volume: a rename, never a copy */
        if (shell_recycle(wstaged)) return true;
        (void)MoveFileExW(wstaged, lit, 0);   /* put back where it was */
        return false;
    }
    return false;
}

bool rubraview_pal_fs_recycle(proven_u8str_view_t path) {
    g_last_for_good = false;
    if (rubraview_path_win_wants_literal(path)) return recycle_literal(path);
    WCHAR wide[MAX_PATH * 2 + 2];
    if (!to_wide_double_null(path, wide, sizeof(wide) / sizeof(wide[0]) - 1)) return false;
    return shell_recycle_asking(wide, !path_has_bin(path));
}

bool rubraview_pal_fs_delete(proven_u8str_view_t path) {
    WCHAR wide[RV_WPATH];
    if (!path_to_wide(path, wide, RV_WPATH)) return false;
    return DeleteFileW(wide) != 0;
}

/* ---- RV-376 (R411.7, T643): the Recycle Bin through its own files ---- */


uint64_t rubraview_pal_fs_bin_now(void) {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    return ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}

static bool user_sid(WCHAR *out, size_t cap) {
    static WCHAR kept[128];
    if (!kept[0]) {
        HANDLE tok;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
        BYTE buf[256];
        DWORD n = 0;
        BOOL ok = GetTokenInformation(tok, TokenUser, buf, sizeof buf, &n);
        CloseHandle(tok);
        LPWSTR s = NULL;
        if (!ok || !ConvertSidToStringSidW(((TOKEN_USER *)(void *)buf)->User.Sid, &s)) return false;
        size_t k = rubraview_wlen(s);
        if (k + 1 > sizeof kept / sizeof kept[0]) { LocalFree(s); return false; }
        proven_sys_mem_copy(kept, s, (k + 1) * sizeof(WCHAR));
        LocalFree(s);
    }
    size_t k = rubraview_wlen(kept);
    if (k + 1 > cap) return false;
    proven_sys_mem_copy(out, kept, (k + 1) * sizeof(WCHAR));
    return true;
}

/* A path without Windows' literal "\\?\" in front. */
static const WCHAR *wide_bare(const WCHAR *w) {
    return (w[0] == L'\\' && w[1] == L'\\' && w[2] == L'?' && w[3] == L'\\') ? w + 4 : w;
}

/* The newest $I in the bin of `orig`'s drive naming `orig`, written at or after `since` (2 s of slack): its $R as UTF-8. */
/* `p` (a record's original path) is `orig`; or, with `tail` (a job's replaced file), it is in `orig`'s folder and named
   ".rubraview-tmp-<digits>-" `tail` (core fileop's staging name of that file, ".old" after it). */
static bool bin_path_is(const WCHAR *p, const WCHAR *orig, const WCHAR *tail) {
    if (!tail) return rubraview_wcmp_ci(p, orig) == 0;
    size_t dn = rubraview_wlen(orig);
    while (dn > 0 && orig[dn - 1] != L'\\') dn--;
    if (dn == 0 || rubraview_wcmp_n(p, orig, dn, true) != 0) return false;
    const WCHAR *leaf = p + dn, *pre = L".rubraview-tmp-";
    size_t pn = rubraview_wlen(pre);
    if (rubraview_wcmp_n(leaf, pre, pn, true) != 0) return false;
    leaf += pn;
    if (*leaf < L'0' || *leaf > L'9') return false;
    while (*leaf >= L'0' && *leaf <= L'9') leaf++;
    if (*leaf++ != L'-') return false;
    return rubraview_wcmp_ci(leaf, tail) == 0;
}

static bool bin_find_wide_as(const WCHAR *orig_in, const WCHAR *tail, uint64_t since, char *bin, size_t cap);

static bool bin_find_wide(const WCHAR *orig_in, uint64_t since, char *bin, size_t cap) { return bin_find_wide_as(orig_in, NULL, since, bin, cap); }

/* A drive's bin records, read once: the original path, when, and the record's id ($I<id>). */
typedef struct { WCHAR *path; uint64_t when; WCHAR id[64]; } bin_rec_t;
typedef struct { WCHAR dir[MAX_PATH]; uint64_t slack; bin_rec_t *r; size_t n, cap; } bin_recs_t;

static void bin_recs_free(bin_recs_t *b) {
    for (size_t i = 0; i < b->n; ++i) rubraview_free(b->r[i].path);
    rubraview_free(b->r);
    b->r = NULL;
    b->n = b->cap = 0;
    b->dir[0] = 0;
}

/* Every record in `dir` made at or after `slack` (by its file's creation and last write), parsed. */
static void bin_recs_load(bin_recs_t *b, const WCHAR *dir, uint64_t slack) {
    bin_recs_free(b);
    size_t dl = rubraview_wlen(dir);
    if (dl + 1 > MAX_PATH) return;
    proven_sys_mem_copy(b->dir, dir, (dl + 1) * sizeof(WCHAR));
    b->slack = slack;
    WCHAR pat[MAX_PATH];
    if (rubraview_wfmt(pat, MAX_PATH, "{}\\$I*", PROVEN_ARG(rubraview_wide_view(dir))) < 0) return;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW(pat, &fd);
    if (f == INVALID_HANDLE_VALUE) return;
    static BYTE buf[28 + 2 * (RV_WPATH + 1)];
    do {
        uint64_t made = ((uint64_t)fd.ftCreationTime.dwHighDateTime << 32) | fd.ftCreationTime.dwLowDateTime;
        uint64_t wrote = ((uint64_t)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
        if (slack && (made > wrote ? made : wrote) < slack) continue;
        if (rubraview_wlen(fd.cFileName) - 2 >= 64) continue;
        WCHAR ip[MAX_PATH];
        if (rubraview_wfmt(ip, MAX_PATH, "{}\\{}", PROVEN_ARG(rubraview_wide_view(dir)), PROVEN_ARG(rubraview_wide_view(fd.cFileName))) < 0) continue;
        HANDLE h = CreateFileW(ip, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) continue;
        DWORD r = 0;
        BOOL ok = ReadFile(h, buf, sizeof buf - 2, &r, NULL);
        CloseHandle(h);
        if (!ok || r < 28) continue;
        buf[r] = 0;
        buf[r + 1] = 0;
        uint64_t ver, when;
        proven_sys_mem_copy(&ver, buf, 8);
        proven_sys_mem_copy(&when, buf + 16, 8);
        const WCHAR *p = ver == 2 ? (const WCHAR *)(void *)(buf + 28) : ver == 1 ? (const WCHAR *)(void *)(buf + 24) : NULL;
        if (!p || when < slack) continue;
        bin_rec_t *grown = rubraview_grow(b->r, &b->cap, b->n + 1, 64, sizeof *grown);
        if (!grown) break;
        b->r = grown;
        size_t pl = rubraview_wlen(p);
        WCHAR *copy = (WCHAR *)rubraview_alloc((pl + 1) * sizeof(WCHAR));
        if (!copy) break;
        proven_sys_mem_copy(copy, p, (pl + 1) * sizeof(WCHAR));
        bin_rec_t *rec = &b->r[b->n++];
        rec->path = copy;
        rec->when = when;
        proven_sys_mem_copy(rec->id, fd.cFileName + 2, (rubraview_wlen(fd.cFileName) - 1) * sizeof(WCHAR));
    } while (FindNextFileW(f, &fd));
    FindClose(f);
}

/* RV-379: while a batch is on (a job's results taken in), a drive's records are read once and looked up in memory:
   a lookup a file read every record since the job began (thousands of overwrites: N x N reads on the viewer's thread). */
static bool g_bin_batch;
static bin_recs_t g_bin_cache;

void rubraview_pal_fs_bin_batch(bool on) {
    g_bin_batch = on;
    if (!on) bin_recs_free(&g_bin_cache);
}

static bool bin_find_wide_as(const WCHAR *orig_in, const WCHAR *tail, uint64_t since, char *bin, size_t cap) {
    /* the bin keeps the full path with backslashes: ours may have '/' or "." parts */
    static WCHAR full[RV_WPATH];
    DWORD fn = GetFullPathNameW(wide_bare(orig_in), RV_WPATH, full, NULL);
    const WCHAR *orig = fn > 0 && fn < RV_WPATH ? full : wide_bare(orig_in);
    if (!orig[0] || orig[1] != L':') return false;
    WCHAR sid[128], dir[MAX_PATH];
    if (!user_sid(sid, 128)) return false;
    if (rubraview_wfmt(dir, MAX_PATH, "{}:\\$Recycle.Bin\\{}", PROVEN_ARG((char)orig[0]), PROVEN_ARG(rubraview_wide_view(sid))) < 0) return false;
    uint64_t slack = since > 20000000ull ? since - 20000000ull : 0;
    bin_recs_t own = { 0 };
    bin_recs_t *recs = &own;
    if (g_bin_batch) {
        if (rubraview_wcmp_ci(g_bin_cache.dir, dir) != 0 || g_bin_cache.slack > slack) bin_recs_load(&g_bin_cache, dir, slack);
        recs = &g_bin_cache;
    } else {
        bin_recs_load(&own, dir, slack);
    }
    uint64_t best = 0;
    WCHAR found[MAX_PATH] = L"";
    for (size_t i = 0; i < recs->n; ++i) {
        const bin_rec_t *rec = &recs->r[i];
        if (rec->when < slack || rec->when < best || !bin_path_is(rec->path, orig, tail)) continue;
        WCHAR candidate[MAX_PATH];
        if (rubraview_wfmt(candidate, MAX_PATH, "{}\\$R{}", PROVEN_ARG(rubraview_wide_view(dir)), PROVEN_ARG(rubraview_wide_view(rec->id))) < 0) continue;
        if (GetFileAttributesW(candidate) == INVALID_FILE_ATTRIBUTES) continue;   /* restored or emptied since */
        best = rec->when;
        proven_sys_mem_copy(found, candidate, (rubraview_wlen(candidate) + 1) * sizeof(WCHAR));
    }
    bin_recs_free(&own);
    if (!found[0]) return false;
    int n = WideCharToMultiByte(CP_UTF8, 0, found, -1, bin, (int)cap, NULL, NULL);
    return n > 1;
}

/* RV-379: one shell call for many: its list of NUL-ended paths ending in two NULs. Measured on the VM: one call a file
   took 56 ms each (2003 files, 113 s); the shell's own batching is what Explorer uses for a delete of many. */
bool rubraview_pal_fs_has_bin(proven_u8str_view_t path) { return path_has_bin(path); }

size_t rubraview_pal_fs_recycle_many(const char *const *paths, size_t n, bool *done) {
    enum { BATCH_UNITS = 1 << 18 };   /* 512 KB of UTF-16 a call */
    WCHAR *list = (WCHAR *)rubraview_alloc(BATCH_UNITS * sizeof(WCHAR));
    size_t went = 0;
    for (size_t i = 0; i < n; ++i) done[i] = false;
    size_t i = 0;
    while (i < n) {
        size_t at = 0, first = i;
        while (list && i < n) {
            proven_u8str_view_t v = proven_u8str_view_from_cstr(paths[i]);
            WCHAR w[MAX_PATH + 2];
            bool plain = path_has_bin(v) && !rubraview_path_win_wants_literal(v) && to_wide_double_null(v, w, MAX_PATH);
            if (!plain) break;   /* sent alone, below */
            size_t k = rubraview_wlen(w);
            if (at + k + 2 > BATCH_UNITS) break;
            proven_sys_mem_copy(list + at, w, (k + 1) * sizeof(WCHAR));
            at += k + 1;
            i++;
        }
        if (at > 0) {
            list[at] = L'\0';
            SHFILEOPSTRUCTW op = { 0 };
            op.hwnd = shell_owner();
            op.wFunc = FO_DELETE;
            op.pFrom = list;
            op.fFlags = FOF_ALLOWUNDO | FOF_NOERRORUI | FOF_SILENT | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING;   /* one too big for the bin: Windows asks, as the single call does */
            (void)SHFileOperationW(&op);
            /* what went is what is no longer there; the shell stops a batch at the first it cannot take (VM: one file
               held open left 555 of 2003): that one is tried alone, the rest after it batched again */
            size_t stuck = SIZE_MAX;
            for (size_t k = first; k < i; ++k) {
                if (!rubraview_pal_fs_exists(proven_u8str_view_from_cstr(paths[k]))) { done[k] = true; went++; }
                else if (stuck == SIZE_MAX) stuck = k;
            }
            if (stuck != SIZE_MAX) {
                proven_u8str_view_t v = proven_u8str_view_from_cstr(paths[stuck]);
                if (rubraview_pal_fs_recycle(v) && !rubraview_pal_fs_recycle_was_delete()) { done[stuck] = true; went++; }
                i = stuck + 1;   /* the ones after it, batched again */
            }
            continue;
        }
        /* one the batch cannot take: by itself, never deleted for good */
        proven_u8str_view_t v = proven_u8str_view_from_cstr(paths[i]);
        if (path_has_bin(v) && rubraview_pal_fs_recycle(v) && !rubraview_pal_fs_recycle_was_delete()) { done[i] = true; went++; }
        i++;
    }
    rubraview_free(list);
    return went;
}

size_t rubraview_pal_fs_purge_many_asking(const proven_u8str_view_t *paths, size_t n, bool *done) {
    enum { LIST_UNITS = 1 << 18 };   /* 512 KB of UTF-16: thousands of names, one question */
    for (size_t i = 0; i < n; ++i) done[i] = false;
    if (n == 0) return 0;
    WCHAR *list = (WCHAR *)rubraview_alloc(LIST_UNITS * sizeof(WCHAR));
    bool *listed = (bool *)rubraview_alloc(n * sizeof(bool));
    size_t at = 0, went = 0;
    for (size_t i = 0; i < n; ++i) {
        if (listed) listed[i] = false;
        WCHAR w[MAX_PATH + 2];
        if (!list || !listed || rubraview_path_win_wants_literal(paths[i]) || !to_wide_double_null(paths[i], w, MAX_PATH)) continue;
        size_t k = rubraview_wlen(w);
        if (at + k + 2 > LIST_UNITS) continue;
        proven_sys_mem_copy(list + at, w, (k + 1) * sizeof(WCHAR));
        at += k + 1;
        listed[i] = true;
    }
    if (at > 0) {
        list[at] = L'\0';
        SHFILEOPSTRUCTW op = { 0 };
        op.hwnd = shell_owner();   /* the question in front of the viewer */
        op.wFunc = FO_DELETE;
        op.pFrom = list;
        op.fFlags = FOF_ALLOWUNDO | FOF_NOERRORUI | FOF_SILENT | FOF_WANTNUKEWARNING;   /* asked: never deleted for good unasked (RV-329) */
        (void)SHFileOperationW(&op);
    }
    /* what went is what is no longer there; one not in the list (too long, an odd name, past its room) alone, asked of */
    for (size_t i = 0; i < n; ++i) {
        if (listed && listed[i]) { if (!rubraview_pal_fs_exists(paths[i])) { done[i] = true; went++; } }
        else if (rubraview_pal_fs_recycle(paths[i])) { done[i] = true; went++; }
    }
    rubraview_free(listed);
    rubraview_free(list);
    g_last_for_good = went > 0;
    return went;
}

bool rubraview_pal_fs_recycled_where(char *bin, size_t cap) {
    if (!bin || cap == 0 || g_last_for_good || !g_last_as[0]) return false;
    bin[0] = '\0';
    return bin_find_wide(g_last_as, g_last_since, bin, cap);
}

bool rubraview_pal_fs_bin_find(proven_u8str_view_t original, uint64_t since, char *bin, size_t cap) {
    WCHAR w[RV_WPATH];
    if (!bin || cap == 0 || !path_to_wide(original, w, RV_WPATH)) return false;
    bin[0] = '\0';
    return bin_find_wide(w, since, bin, cap);
}

bool rubraview_pal_fs_bin_find_replaced(proven_u8str_view_t target, uint64_t since, char *bin, size_t cap) {
    WCHAR w[RV_WPATH], tail[160];
    if (!bin || cap == 0 || !path_to_wide(target, w, RV_WPATH)) return false;
    bin[0] = '\0';
    /* the name's first 40 bytes, as staging_name (core fileop.c) cuts it, then ".old" (w_replace) */
    proven_u8str_view_t base = rubraview_path_basename(target);
    char cut[48];
    size_t n = base.size < 40 ? base.size : 40;
    proven_sys_mem_copy(cut, base.ptr, n);
    proven_sys_mem_copy(cut + n, ".old", 5);
    if (MultiByteToWideChar(CP_UTF8, 0, cut, -1, tail, 160) <= 0) return false;
    return bin_find_wide_as(w, tail, since, bin, cap);
}

bool rubraview_pal_fs_bin_restore(proven_u8str_view_t bin, proven_u8str_view_t to) {
    WCHAR wr[RV_WPATH], wt[RV_WPATH];
    if (!path_to_wide(bin, wr, RV_WPATH) || !path_to_wide(to, wt, RV_WPATH)) return false;
    WCHAR *leaf = wr + rubraview_wlen(wr);
    while (leaf > wr && leaf[-1] != L'\\') leaf--;
    if (leaf[0] != L'$' || leaf[1] != L'R') return false;   /* only a bin's own file */
    if (!MoveFileExW(wr, wt, MOVEFILE_COPY_ALLOWED)) {
        /* the folder it was in may be gone (moved file by file, RV-329): made again */
        WCHAR parent[RV_WPATH];
        proven_sys_mem_copy(parent, wt, (rubraview_wlen(wt) + 1) * sizeof(WCHAR));
        WCHAR *cut = parent + rubraview_wlen(parent);
        while (cut > parent && cut[-1] != L'\\') cut--;
        if (cut <= parent + 1) return false;
        cut[-1] = 0;
        if (GetFileAttributesW(parent) != INVALID_FILE_ATTRIBUTES) return false;
        (void)SHCreateDirectoryExW(NULL, wide_bare(parent), NULL);
        if (!MoveFileExW(wr, wt, MOVEFILE_COPY_ALLOWED)) return false;
    }
    leaf[1] = L'I';
    (void)DeleteFileW(wr);   /* the record: without it the bin no longer lists the file */
    return true;
}

bool rubraview_pal_fs_identity(proven_u8str_view_t path, rubraview_fhist_id_t *out) {
    WCHAR w[RV_WPATH];
    if (!out || !path_to_wide(path, w, RV_WPATH)) return false;
    HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION fi;
    BOOL ok = GetFileInformationByHandle(h, &fi);
    WCHAR fs_name[32] = L"";
    bool stable = ok && GetVolumeInformationByHandleW(h, NULL, 0, NULL, NULL, NULL, fs_name, 32) &&
                  (rubraview_wcmp_ci(fs_name, L"NTFS") == 0 || rubraview_wcmp_ci(fs_name, L"ReFS") == 0);
    CloseHandle(h);
    if (!ok) return false;
    *out = (rubraview_fhist_id_t){
        .volume = fi.dwVolumeSerialNumber,
        .file = stable ? (((uint64_t)fi.nFileIndexHigh << 32) | fi.nFileIndexLow) : 0,
        .size = ((uint64_t)fi.nFileSizeHigh << 32) | fi.nFileSizeLow,
        .mtime = ((uint64_t)fi.ftLastWriteTime.dwHighDateTime << 32) | fi.ftLastWriteTime.dwLowDateTime,
        .folder = (fi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0,
        .known = true,
    };
    return true;
}

bool rubraview_pal_fs_move(proven_u8str_view_t from, proven_u8str_view_t to) {
    WCHAR wfrom[RV_WPATH], wto[RV_WPATH];
    if (!path_to_wide(from, wfrom, RV_WPATH)) return false;
    if (!path_to_wide(to, wto, RV_WPATH)) return false;

    /* COPY_ALLOWED lets the move cross volumes; on the same volume it is
       a directory-entry update and costs nothing (§3.18.3). */
    return MoveFileExW(wfrom, wto, MOVEFILE_COPY_ALLOWED) != 0;
}

bool rubraview_pal_fs_move_name(proven_u8str_view_t from, proven_u8str_view_t to) {
    WCHAR wfrom[RV_WPATH], wto[RV_WPATH];
    return path_to_wide(from, wfrom, RV_WPATH) && path_to_wide(to, wto, RV_WPATH) && MoveFileExW(wfrom, wto, 0) != 0;
}

bool rubraview_pal_fs_replace(proven_u8str_view_t from, proven_u8str_view_t to) {
    WCHAR wfrom[RV_WPATH], wto[RV_WPATH];
    if (!path_to_wide(from, wfrom, RV_WPATH)) return false;
    if (!path_to_wide(to, wto, RV_WPATH)) return false;
    /* On one volume this is the directory's entry changed: the old file is
       there until the new one has its name. */
    return MoveFileExW(wfrom, wto, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

bool rubraview_pal_fs_replace_keeping(proven_u8str_view_t target, proven_u8str_view_t replacement, proven_u8str_view_t backup) {
    WCHAR wt[RV_WPATH], wr[RV_WPATH], wb[RV_WPATH];
    if (!path_to_wide(target, wt, RV_WPATH) || !path_to_wide(replacement, wr, RV_WPATH) || !path_to_wide(backup, wb, RV_WPATH)) return false;
    if (GetFileAttributesW(wb) != INVALID_FILE_ATTRIBUTES) return false;   /* never overwrite an existing backup */
    if (GetFileAttributesW(wt) == INVALID_FILE_ATTRIBUTES) return MoveFileExW(wr, wt, MOVEFILE_WRITE_THROUGH) != 0;
    return ReplaceFileW(wt, wr, wb, REPLACEFILE_IGNORE_MERGE_ERRORS | REPLACEFILE_IGNORE_ACL_ERRORS, NULL, NULL) != 0;
}

bool rubraview_pal_fs_free_bytes(proven_u8str_view_t dir, uint64_t *out_bytes) {
    WCHAR wide[RV_WPATH];
    if (!out_bytes || !path_to_wide(dir, wide, RV_WPATH)) return false;
    ULARGE_INTEGER free_for_user;
    if (!GetDiskFreeSpaceExW(wide, &free_for_user, NULL, NULL)) return false;
    *out_bytes = free_for_user.QuadPart;
    return true;
}

bool rubraview_pal_fs_copy(proven_u8str_view_t from, proven_u8str_view_t to) {
    WCHAR wfrom[RV_WPATH], wto[RV_WPATH];
    if (!path_to_wide(from, wfrom, RV_WPATH)) return false;
    if (!path_to_wide(to, wto, RV_WPATH)) return false;

    /* The last argument is "fail if it exists": curation must never
       silently overwrite a file already in the target folder. */
    return CopyFileW(wfrom, wto, TRUE) != 0;
}

/* ---- RV-329 (owner, 2026-11-28: "폴더 통째 복사 반영해 주세요"): a folder copied and removed whole by its own walk,
   through kernel32 in Windows' literal form (the shell's SHFileOperation stops at MAX_PATH and at odd names) ---- */

typedef struct tree_walk {
    WCHAR from[RV_WPATH], to[RV_WPATH];
    struct { DWORD volume; uint64_t id; } stack[128];   /* the folders being copied, so a link back up is not walked again */
    int depth;
} tree_walk_t;

static bool wide_append(WCHAR *buf, size_t at, const WCHAR *name) {
    size_t n = rubraview_wlen(name);
    if (at + 1 + n + 1 >= RV_WPATH) return false;
    buf[at] = L'\\';
    proven_sys_mem_copy(buf + at + 1, name, n * sizeof(WCHAR));
    buf[at + 1 + n] = L'\0';
    return true;
}

static bool wide_folder_id(const WCHAR *path, DWORD *volume, uint64_t *id) {
    HANDLE h = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION info;
    bool ok = GetFileInformationByHandle(h, &info) != 0;
    CloseHandle(h);
    if (ok) { *volume = info.dwVolumeSerialNumber; *id = ((uint64_t)info.nFileIndexHigh << 32) | info.nFileIndexLow; }
    return ok;
}

/* `w->from` (a folder) into `w->to` (made here), each of its own; a link to a folder is walked as Explorer walks it,
   once: a folder already being copied above is refused (a loop). */
static bool tree_copy(tree_walk_t *w) {
    DWORD volume = 0;
    uint64_t id = 0;
    if (w->depth >= (int)(sizeof w->stack / sizeof w->stack[0]) || !wide_folder_id(w->from, &volume, &id)) return false;
    for (int i = 0; i < w->depth; ++i) if (w->stack[i].volume == volume && w->stack[i].id == id) return false;
    DWORD attrs = GetFileAttributesW(w->from);
    if (!CreateDirectoryW(w->to, NULL)) return false;   /* never CreateDirectoryExW: from a link it would make a link */
    w->stack[w->depth].volume = volume;
    w->stack[w->depth].id = id;
    w->depth++;
    size_t fn = rubraview_wlen(w->from), tn = rubraview_wlen(w->to);
    bool ok = wide_append(w->from, fn, L"*");
    WIN32_FIND_DATAW f;
    HANDLE h = ok ? FindFirstFileExW(w->from, FindExInfoBasic, &f, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH) : INVALID_HANDLE_VALUE;
    w->from[fn] = L'\0';
    if (ok && h == INVALID_HANDLE_VALUE) ok = GetLastError() == ERROR_FILE_NOT_FOUND;   /* an empty folder */
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (f.cFileName[0] == L'.' && (f.cFileName[1] == 0 || (f.cFileName[1] == L'.' && f.cFileName[2] == 0))) continue;
            if (!wide_append(w->from, fn, f.cFileName) || !wide_append(w->to, tn, f.cFileName)) { ok = false; break; }
            ok = (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? tree_copy(w)
                                                                 : CopyFileExW(w->from, w->to, NULL, NULL, NULL, COPY_FILE_FAIL_IF_EXISTS) != 0;
            w->from[fn] = L'\0';
            w->to[tn] = L'\0';
        } while (ok && FindNextFileW(h, &f));
        if (ok && GetLastError() != ERROR_NO_MORE_FILES) ok = false;
        FindClose(h);
    }
    w->depth--;
    if (ok && attrs != INVALID_FILE_ATTRIBUTES && (attrs & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)))
        (void)SetFileAttributesW(w->to, attrs & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE));
    return ok;
}

/* `buf` (a folder) and all in it gone: a link to a folder is removed itself, what it points at never walked; a
   read-only file made writable first. */
static bool tree_remove(WCHAR *buf) {
    DWORD attrs = GetFileAttributesW(buf);
    if (attrs == INVALID_FILE_ATTRIBUTES) return false;
    if (!(attrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
        size_t n = rubraview_wlen(buf);
        if (!wide_append(buf, n, L"*")) return false;
        WIN32_FIND_DATAW f;
        HANDLE h = FindFirstFileExW(buf, FindExInfoBasic, &f, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
        buf[n] = L'\0';
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (f.cFileName[0] == L'.' && (f.cFileName[1] == 0 || (f.cFileName[1] == L'.' && f.cFileName[2] == 0))) continue;
                if (!wide_append(buf, n, f.cFileName)) continue;
                if ((f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) (void)tree_remove(buf);
                else {
                    if (f.dwFileAttributes & FILE_ATTRIBUTE_READONLY) (void)SetFileAttributesW(buf, f.dwFileAttributes & ~(DWORD)FILE_ATTRIBUTE_READONLY);
                    (void)DeleteFileW(buf);
                }
                buf[n] = L'\0';
            } while (FindNextFileW(h, &f));
            FindClose(h);
        }
    }
    if (attrs & FILE_ATTRIBUTE_READONLY) (void)SetFileAttributesW(buf, attrs & ~(DWORD)FILE_ATTRIBUTE_READONLY);
    return RemoveDirectoryW(buf) != 0;   /* fails when anything stayed in it */
}

/* Whether `inner` is `outer` or inside it (both literal, as written by path_to_wide), case set aside. */
static bool wide_within(const WCHAR *outer, const WCHAR *inner) {
    size_t n = rubraview_wlen(outer);
    while (n > 0 && outer[n - 1] == L'\\') n--;
    if (rubraview_wlen(inner) < n || CompareStringOrdinal(outer, (int)n, inner, (int)n, TRUE) != CSTR_EQUAL) return false;
    return inner[n] == L'\0' || inner[n] == L'\\';
}

/* 1.22.0: a folder copied whole, as Explorer copies one, with no question asked and nothing put up; RV-329: by its
   own walk at any length, never over what is there, never into itself; what was made is taken away on a failure. */
bool rubraview_pal_fs_copy_tree(proven_u8str_view_t from, proven_u8str_view_t to) {
    tree_walk_t *w = (tree_walk_t *)rubraview_alloc_zero(1, sizeof *w);
    if (!w) return false;
    bool ok = false;
    WCHAR full_from[RV_WPATH], full_to[RV_WPATH];
    if (path_to_wide_always_literal(from, w->from, RV_WPATH) && path_to_wide_always_literal(to, w->to, RV_WPATH)) {
        DWORD a = GetFileAttributesW(w->from);
        bool there = GetFileAttributesW(w->to) != INVALID_FILE_ATTRIBUTES;
        DWORD nf = GetFullPathNameW(w->from, RV_WPATH, full_from, NULL), nt = GetFullPathNameW(w->to, RV_WPATH, full_to, NULL);
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !there && nf > 0 && nf < RV_WPATH && nt > 0 && nt < RV_WPATH &&
            !wide_within(wide_unliteral(full_from), wide_unliteral(full_to))) {
            ok = tree_copy(w);
            if (!ok && GetFileAttributesW(full_to) != INVALID_FILE_ATTRIBUTES) {
                proven_sys_mem_copy(w->to, full_to, sizeof full_to);
                (void)tree_remove(w->to);
            }
        }
    }
    rubraview_free(w);
    return ok;
}

/* 1.23.0: a folder and all in it gone for good (an undone folder copy); RV-329: by its own walk at any length. */
bool rubraview_pal_fs_delete_tree(proven_u8str_view_t path) {
    WCHAR *buf = (WCHAR *)rubraview_alloc_zero(RV_WPATH, sizeof(WCHAR));
    if (!buf) return false;
    bool ok = false;
    if (path_to_wide_always_literal(path, buf, RV_WPATH)) {
        DWORD attrs = GetFileAttributesW(buf);
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY))   /* a folder, and only one */
            ok = tree_remove(buf) && GetFileAttributesW(buf) == INVALID_FILE_ATTRIBUTES;
    }
    rubraview_free(buf);
    return ok;
}

/* RV-327 (R376): a folder and the ones above it that are not there yet, made from the deepest up: a level already
   there is never asked to be made again (a share's "\\\\server\\share", or a folder whose parent the user may not
   write in, refused that and failed the whole). The path in Windows' literal form when it needs it (RV-328). */
bool rubraview_pal_fs_make_dirs(proven_u8str_view_t path) {
    while (path.size > 1 && rubraview_path_is_sep((char)path.ptr[path.size - 1]) && !(path.size == 3 && path.ptr[1] == ':')) path.size--;
    WCHAR wide[RV_WPATH];
    if (path.size == 0 || !path_to_wide(path, wide, RV_WPATH)) return false;
    DWORD attrs = GetFileAttributesW(wide);
    if (attrs != INVALID_FILE_ATTRIBUTES) return (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (CreateDirectoryW(wide, NULL) || GetLastError() == ERROR_ALREADY_EXISTS) return true;
    if (GetLastError() != ERROR_PATH_NOT_FOUND) return false;
    proven_u8str_view_t parent = rubraview_path_dirname(path);
    if (parent.size == 0 || parent.size >= path.size || rubraview_path_unc(parent, NULL, NULL) == RUBRAVIEW_UNC_SERVER) return false;
    if (!rubraview_pal_fs_make_dirs(parent)) return false;
    return CreateDirectoryW(wide, NULL) != 0 || GetLastError() == ERROR_ALREADY_EXISTS;
}

char *rubraview_pal_text_decode(proven_mem_view_t bytes_view, uint32_t codepage, size_t *out_len) {
    const uint8_t *bytes = (const uint8_t *)bytes_view.ptr;
    size_t size = (size_t)bytes_view.size;
    if (out_len) *out_len = 0;
    if (size > 0x7FFFFFFFu) return NULL;
    if (size == 0) { char *e = (char *)rubraview_alloc(1); if (e) e[0] = '\0'; return e; }
    int wide_len = MultiByteToWideChar(codepage, 0, (LPCCH)bytes, (int)size, NULL, 0);
    if (wide_len <= 0) return NULL;
    WCHAR *wide = (WCHAR *)rubraview_alloc((size_t)wide_len * sizeof(WCHAR));
    if (!wide) return NULL;
    MultiByteToWideChar(codepage, 0, (LPCCH)bytes, (int)size, wide, wide_len);
    int n = WideCharToMultiByte(CP_UTF8, 0, wide, wide_len, NULL, 0, NULL, NULL);
    char *out = n > 0 ? (char *)rubraview_alloc((size_t)n + 1) : NULL;
    if (out) {
        WideCharToMultiByte(CP_UTF8, 0, wide, wide_len, out, n, NULL, NULL);
        out[n] = '\0';
        if (out_len) *out_len = (size_t)n;
    }
    rubraview_free(wide);
    return out;
}

bool rubraview_pal_fs_set_mtime(proven_u8str_view_t path, int64_t mtime) {
    uint8_t mem[8192];
    proven_arena_t arena = proven_arena_create((proven_mem_mut_t){ .ptr = mem, .size = sizeof(mem) });
    proven_u8str_view_t path_z = arena_dup(&arena, rubraview_bytes_view((const char *)path.ptr, path.size));
    WCHAR wide[RV_WPATH];
    if (!path_z.size || !path_to_wide(path_z, wide, RV_WPATH)) return false;
    HANDLE h = CreateFileW(wide, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    ULARGE_INTEGER u = { .QuadPart = (ULONGLONG)(mtime + 11644473600LL) * 10000000ULL };   /* 1601 to 1970, in 100 ns */
    FILETIME ft = { .dwLowDateTime = u.LowPart, .dwHighDateTime = u.HighPart };
    BOOL ok = SetFileTime(h, NULL, NULL, &ft);
    CloseHandle(h);
    return ok != 0;
}

int64_t rubraview_pal_local_civil_to_utc(int64_t local_as_utc) {
    if (local_as_utc < -11644473600LL) return local_as_utc;
    ULARGE_INTEGER u = { .QuadPart = (ULONGLONG)(local_as_utc + 11644473600LL) * 10000000ULL };
    FILETIME ft = { .dwLowDateTime = u.LowPart, .dwHighDateTime = u.HighPart }, out;
    SYSTEMTIME local, utc;
    if (!FileTimeToSystemTime(&ft, &local) || !TzSpecificLocalTimeToSystemTime(NULL, &local, &utc) ||
        !SystemTimeToFileTime(&utc, &out)) return local_as_utc;
    u.LowPart = out.dwLowDateTime; u.HighPart = out.dwHighDateTime;
    return (int64_t)(u.QuadPart / 10000000ULL) - 11644473600LL;
}

/* ---- RV-220 (D-275): wide formatting through proven's formatter (pal_wide.h) ---- */

static _Thread_local char g_wfmt_scratch[RUBRAVIEW_WFMT_SCRATCH];

char *rubraview_wfmt_scratch(void) {
    return g_wfmt_scratch;
}

int rubraview_wfmt_finish(wchar_t *dst, size_t cap, int utf8_length, const char *utf8) {
    if (!dst || cap == 0) return -1;
    dst[0] = 0;
    if (utf8_length < 0 || (size_t)utf8_length >= RUBRAVIEW_WFMT_SCRATCH) return -1;
    proven_size_t written = 0;
    if (proven_utf8_to_utf16(rubraview_bytes_view(utf8, utf8_length), (proven_u16 *)dst, cap - 1, &written) != PROVEN_OK) {
        dst[0] = 0;
        return -1;
    }
    dst[written] = 0;
    return (int)written;
}
