/*
 * RV-336 (R390, D-422, D-424): the date taken and the position of a picture changed from the Information window, the
 * date of several shifted from the file browser (rubraview/exifedit.h does the bytes). Before a file is written it is
 * copied to %LOCALAPPDATA%\Rubraview\backup, where it stays 24 hours; the new bytes go to a file beside it that takes
 * its place (ReplaceFileW: the old one's permissions, streams and creation time stay), its modified time as it was.
 */
#include "app.h"
#include "rubraview/exifedit.h"
#include "rubraview/xmpside.h"
#include "rubraview/pal/pal_wide.h"
#include <windows.h>
#include <stdlib.h>

#define EX_PATH    2048
#define EX_KEEP    (24u * 3600u)
#define EX_FILETIME_SECOND 10000000ull

typedef struct ex_job {
    HANDLE thread;
    rubraview_window_t *wake;
    _Atomic bool stop, done;
    _Atomic size_t at;
    rubraview_exifedit_t edit;
    bool undo;
    char dir[EX_PATH];       /* the backups' */
    char **paths;
    size_t n;
    /* what came of it */
    size_t ok, same, failed;
    bool xmp_gps, no_backup, no_room;
    rubraview_exifedit_err_t err;   /* the last refusal */
    char leftover[EX_PATH];
} ex_job_t;

static struct {
    ex_job_t *job;
    char path[EX_PATH];      /* whose values are being typed; "" for the file browser's picked */
    int target;              /* EXIF_TYPE_* */
    double clear_until;      /* Clear pressed once: again before this */
    int clear_what;
    size_t said;
    bool swept, info_hidden;
} g;

/* ---- files, on the worker ---- */

static bool wide_of(const char *path, wchar_t *w) { return rubraview_pal_path_wide(cstr(path), w, EX_PATH); }

static bool write_all(HANDLE h, const uint8_t *p, size_t n) {
    while (n > 0) {
        DWORD put = 0, want = n > (1u << 20) ? 1u << 20 : (DWORD)n;
        if (!WriteFile(h, p, want, &put, NULL) || put != want) return false;
        p += put;
        n -= put;
    }
    return true;
}

static bool sidetext(const char *path, char *out, size_t cap) {   /* "x.bin" -> "x.txt" */
    size_t n = proven_cstr_len(path);
    if (n < 4 || n >= cap) return false;
    proven_sys_mem_copy(out, path, n + 1);
    proven_sys_mem_copy(out + n - 4, ".txt", 4);
    return true;
}

/* A copy of the file as it is, and beside it whose it was and the size and time the new one has. Its name, or "". */
static bool backup_make(const char *dir, const char *path, char out[EX_PATH]) {
    wchar_t wf[EX_PATH], wt[EX_PATH];
    if (!rubraview_pal_fs_make_dirs(cstr(dir)) && !rubraview_pal_fs_exists(cstr(dir))) return false;
    for (unsigned k = 0; k < 1000; ++k) {
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        ULARGE_INTEGER u = { .LowPart = now.dwLowDateTime, .HighPart = now.dwHighDateTime };
        int n = rubraview_fmt(out, EX_PATH, "{}\\{}-{}.bin", PROVEN_ARG(dir), PROVEN_ARG((unsigned long long)u.QuadPart), PROVEN_ARG(k));
        if (n <= 0 || n >= EX_PATH || !wide_of(path, wf) || !wide_of(out, wt)) return false;
        if (CopyFileW(wf, wt, TRUE)) { SetFileAttributesW(wt, FILE_ATTRIBUTE_NORMAL); return true; }
        if (GetLastError() != ERROR_FILE_EXISTS) return false;
    }
    return false;
}

static bool stamp_of(const wchar_t *w, uint64_t *size, uint64_t *mtime, DWORD *attributes) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(w, GetFileExInfoStandard, &d)) return false;
    *size = (uint64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow;
    *mtime = (uint64_t)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime;
    *attributes = d.dwFileAttributes;
    return true;
}

static uint64_t hash_of(const uint8_t *p, size_t n) {   /* FNV-1a: is it what was written, not who wrote it */
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

static uint8_t *read_all(const wchar_t *w, size_t *size) {
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER n;
    uint8_t *out = NULL;
    if (GetFileSizeEx(h, &n) && n.QuadPart > 0 && n.QuadPart <= RUBRAVIEW_EXIFEDIT_MAX && (out = rubraview_alloc((size_t)n.QuadPart)) != NULL) {
        size_t at = 0;
        while (at < (size_t)n.QuadPart) {
            DWORD got = 0, want = (size_t)n.QuadPart - at > (1u << 20) ? 1u << 20 : (DWORD)((size_t)n.QuadPart - at);
            if (!ReadFile(h, out + at, want, &got, NULL) || got == 0) break;
            at += got;
        }
        if (at != (size_t)n.QuadPart) { rubraview_free(out); out = NULL; }
        *size = at;
    }
    CloseHandle(h);
    return out;
}

/* The bytes in the file's place. `was`: what it must still be (nobody wrote it meanwhile). */
static bool put_in_place(ex_job_t *j, const char *path, const uint8_t *data, size_t size, uint64_t was_size, uint64_t was_time, uint64_t set_time) {
    char temp[EX_PATH], old[EX_PATH];
    wchar_t w[EX_PATH], wt[EX_PATH], wo[EX_PATH];
    unsigned long long tick = GetTickCount64();
    int a = rubraview_fmt(temp, sizeof temp, "{}.rvnew-{}", PROVEN_ARG(path), PROVEN_ARG(tick));
    int b = rubraview_fmt(old, sizeof old, "{}.rvold-{}", PROVEN_ARG(path), PROVEN_ARG(tick));
    if (a <= 0 || a >= EX_PATH || b <= 0 || b >= EX_PATH || !wide_of(path, w) || !wide_of(temp, wt) || !wide_of(old, wo)) return false;
    HANDLE h = CreateFileW(wt, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    FILETIME ft = { .dwLowDateTime = (DWORD)set_time, .dwHighDateTime = (DWORD)(set_time >> 32) };
    bool ok = write_all(h, data, size) && SetFileTime(h, NULL, NULL, &ft) && FlushFileBuffers(h);
    CloseHandle(h);
    uint64_t now_size, now_time;
    DWORD attributes;
    ok = ok && stamp_of(w, &now_size, &now_time, &attributes) && now_size == was_size && now_time == was_time;
    ok = ok && ReplaceFileW(w, wt, wo, REPLACEFILE_IGNORE_MERGE_ERRORS | REPLACEFILE_IGNORE_ACL_ERRORS, NULL, NULL);
    if (!ok) {
        /* ReplaceFileW may have stopped half way: the file is then under its other name, and goes back */
        if (GetFileAttributesW(w) == INVALID_FILE_ATTRIBUTES && GetFileAttributesW(wo) != INVALID_FILE_ATTRIBUTES) (void)MoveFileExW(wo, w, MOVEFILE_WRITE_THROUGH);
        DeleteFileW(wt);
        return false;
    }
    h = CreateFileW(w, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) { SetFileTime(h, NULL, NULL, &ft); CloseHandle(h); }
    if (!DeleteFileW(wo)) proven_sys_mem_copy(j->leftover, old, sizeof old);   /* held open by someone: removed later */
    return true;
}

static void note_write(const char *backup, const char *path, uint64_t size, uint64_t hash, uint64_t mtime) {
    char name[EX_PATH], text[EX_PATH + 128];
    int n = rubraview_fmt(text, sizeof text, "rubraview backup 1\n{}\n{}\n{}\n{}\n", PROVEN_ARG(path), PROVEN_ARG((unsigned long long)size),
                          PROVEN_ARG((unsigned long long)hash), PROVEN_ARG((unsigned long long)mtime));
    if (n > 0 && (size_t)n < sizeof text && sidetext(backup, name, sizeof name)) (void)rubraview_pal_fs_write_file(cstr(name), rubraview_bytes_view(text, (size_t)n));
}

static void backup_drop(const char *backup) {
    char name[EX_PATH];
    (void)rubraview_pal_fs_delete(cstr(backup));
    if (sidetext(backup, name, sizeof name)) (void)rubraview_pal_fs_delete(cstr(name));
}

static void edit_one(ex_job_t *j, const char *path) {
    wchar_t w[EX_PATH];
    uint64_t size, mtime;
    DWORD attributes;
    const DWORD online = FILE_ATTRIBUTE_OFFLINE | 0x00040000u | 0x00400000u, other = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY;
    if (!wide_of(path, w) || !stamp_of(w, &size, &mtime, &attributes) || (attributes & (online | other))) { j->failed++; return; }
    size_t n = 0;
    uint8_t *bytes = read_all(w, &n);
    if (!bytes) { j->failed++; return; }
    rubraview_exifedit_result_t r = rubraview_exifedit_apply(rubraview_mem_view(bytes, n), &j->edit);
    rubraview_free(bytes);
    if (r.xmp_has_gps) j->xmp_gps = true;
    if (r.err == RUBRAVIEW_EXIFEDIT_NOTHING) { j->same++; return; }
    if (r.err != RUBRAVIEW_EXIFEDIT_OK) { j->err = r.err; j->failed++; return; }
    char backup[EX_PATH];
    if (!backup_make(j->dir, path, backup)) { j->no_backup = true; j->failed++; }   /* never written without one */
    else if (n != size || !put_in_place(j, path, r.data, r.size, size, mtime, mtime)) { backup_drop(backup); j->failed++; }
    else { note_write(backup, path, r.size, hash_of(r.data, r.size), mtime); j->ok++; }
    rubraview_free(r.data);
}

/* The newest backup of the file. */
static bool backup_find(const char *dir, const char *path, char out[EX_PATH], uint64_t *size, uint64_t *hash, uint64_t *mtime) {
    wchar_t w[EX_PATH];
    char pattern[EX_PATH];
    int n = rubraview_fmt(pattern, sizeof pattern, "{}\\*.txt", PROVEN_ARG(dir));
    WIN32_FIND_DATAW d;
    if (n <= 0 || n >= EX_PATH || !wide_of(pattern, w)) return false;
    HANDLE h = FindFirstFileW(w, &d);
    if (h == INVALID_HANDLE_VALUE) return false;
    unsigned long long best = 0;
    do {
        char name[300], full[EX_PATH], text[EX_PATH + 128];
        if (WideCharToMultiByte(CP_UTF8, 0, d.cFileName, -1, name, sizeof name, NULL, NULL) <= 0) continue;
        unsigned long long id = 0;
        for (const char *p = name; *p >= '0' && *p <= '9'; ++p) id = id * 10 + (unsigned long long)(*p - '0');
        if (id <= best) continue;
        rubraview_fmt(full, sizeof full, "{}\\{}", PROVEN_ARG(dir), PROVEN_ARG(name));
        proven_arena_t a = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t *)text, .size = sizeof text });
        proven_u8str_view_t v = rubraview_pal_fs_read_file(&a, cstr(full), EX_PATH);
        proven_u8str_view_t line[5];
        size_t at = 0, k = 0;
        for (; k < 5; ++k) {
            size_t from = at;
            while (at < v.size && v.ptr[at] != '\n') at++;
            if (at >= v.size) break;
            line[k] = (proven_u8str_view_t){ v.ptr + from, at - from };
            at++;
        }
        if (k < 5 || !proven_u8str_view_eq(line[0], PROVEN_LIT("rubraview backup 1")) || !rubraview_path_same(line[1], cstr(path))) continue;
        uint64_t f[3] = { 0 };
        for (size_t i = 0; i < 3; ++i) for (size_t c = 0; c < line[2 + i].size; ++c) f[i] = f[i] * 10 + (uint64_t)(line[2 + i].ptr[c] - '0');
        size_t fn = proven_cstr_len(full);
        proven_sys_mem_copy(full + fn - 4, ".bin", 4);
        if (!rubraview_pal_fs_exists(cstr(full))) continue;
        best = id;
        proven_sys_mem_copy(out, full, EX_PATH);
        *size = f[0]; *hash = f[1]; *mtime = f[2];
    } while (FindNextFileW(h, &d));
    FindClose(h);
    return best != 0;
}

/* The file as it was before the change, when it is still what the change left. */
static void undo_one(ex_job_t *j, const char *path) {
    char backup[EX_PATH];
    wchar_t w[EX_PATH], wb[EX_PATH];
    uint64_t size, hash, mtime, now_size, now_time;
    DWORD attributes;
    size_t n = 0, bn = 0;
    if (!backup_find(j->dir, path, backup, &size, &hash, &mtime) || !wide_of(path, w) || !wide_of(backup, wb) ||
        !stamp_of(w, &now_size, &now_time, &attributes) || (attributes & FILE_ATTRIBUTE_READONLY)) { j->failed++; return; }
    uint8_t *now = read_all(w, &n), *old = read_all(wb, &bn);
    bool ok = now && old && n == size && n == now_size && hash_of(now, n) == hash && put_in_place(j, path, old, bn, now_size, now_time, mtime);
    if (ok) { backup_drop(backup); j->ok++; }
    else j->failed++;
    rubraview_free(now);
    rubraview_free(old);
}

/* The backups past their day. */
static void sweep(const char *dir) {
    wchar_t w[EX_PATH], f[EX_PATH + 300];
    char pattern[EX_PATH];
    int n = rubraview_fmt(pattern, sizeof pattern, "{}\\*", PROVEN_ARG(dir));
    if (n <= 0 || n >= EX_PATH || !wide_of(pattern, w)) return;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    uint64_t t = (uint64_t)now.dwHighDateTime << 32 | now.dwLowDateTime;
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileW(w, &d);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        /* only names of ours, "<when>-<n>.bin" and ".txt", by when they say they were made (a copy's own time is the picture's) */
        uint64_t id = 0;
        size_t i = 0;
        while (d.cFileName[i] >= L'0' && d.cFileName[i] <= L'9') id = id * 10 + (uint64_t)(d.cFileName[i++] - L'0');
        size_t len = rubraview_wlen(d.cFileName);
        if (i == 0 || d.cFileName[i] != L'-' || len < 5 || (rubraview_wcmp(d.cFileName + len - 4, L".bin") != 0 && rubraview_wcmp(d.cFileName + len - 4, L".txt") != 0)) continue;
        if (id > t || t - id < (uint64_t)EX_KEEP * EX_FILETIME_SECOND) continue;
        size_t wn = rubraview_wlen(w);
        proven_sys_mem_copy(f, w, (wn - 1) * sizeof *w);
        proven_sys_mem_copy(f + wn - 1, d.cFileName, (len + 1) * sizeof *f);
        DeleteFileW(f);
    } while (FindNextFileW(h, &d));
    FindClose(h);
}

/* Room for a copy of every file, and some over. */
static bool room_for(ex_job_t *j) {
    uint64_t need = 256ull << 20, there = 0;
    for (size_t i = 0; i < j->n; ++i) {
        wchar_t w[EX_PATH];
        uint64_t size, mtime;
        DWORD attributes;
        if (wide_of(j->paths[i], w) && stamp_of(w, &size, &mtime, &attributes)) need += size;
    }
    if (!rubraview_pal_fs_make_dirs(cstr(j->dir)) && !rubraview_pal_fs_exists(cstr(j->dir))) return false;
    return !rubraview_pal_fs_free_bytes(cstr(j->dir), &there) || there >= need;
}

static DWORD WINAPI job_main(void *arg) {
    ex_job_t *j = arg;
    sweep(j->dir);
    if (!j->undo && j->n > 0 && !room_for(j)) { j->no_room = true; j->failed = j->n; atomic_store(&j->done, true); rubraview_pal_window_wake(j->wake); return 0; }
    for (size_t i = 0; i < j->n && !atomic_load(&j->stop); ++i) {
        if (j->undo) undo_one(j, j->paths[i]);
        else edit_one(j, j->paths[i]);
        atomic_store(&j->at, i + 1);
    }
    atomic_store(&j->done, true);
    rubraview_pal_window_wake(j->wake);
    return 0;
}

static void job_free(ex_job_t *j) {
    if (!j) return;
    atomic_store(&j->stop, true);   /* the file in hand is finished first */
    if (j->thread) { WaitForSingleObject(j->thread, INFINITE); CloseHandle(j->thread); }
    for (size_t i = 0; i < j->n; ++i) rubraview_free(j->paths[i]);
    rubraview_free(j->paths);
    rubraview_free(j);
}

/* ---- the main thread ---- */

static bool dir_of_backups(app_state_t *app, char out[EX_PATH]) {
    proven_u8str_view_t d = rubraview_pal_fs_expand_env(app->arena, PROVEN_LIT("%LOCALAPPDATA%\\Rubraview\\backup"));
    if (d.size == 0 || d.size >= EX_PATH || d.ptr[0] == '%') return false;
    proven_sys_mem_copy(out, d.ptr, d.size);
    out[d.size] = '\0';
    return true;
}

static ex_job_t *job_new(app_state_t *app, size_t cap) {
    if (g.job) { osd_say(app, TU8("still writing: a moment")); return NULL; }
    ex_job_t *j = rubraview_alloc_zero(1, sizeof *j);
    if (!j) return NULL;
    j->wake = app->window;
    j->paths = rubraview_alloc_zero(cap ? cap : 1, sizeof *j->paths);
    if (!j->paths || !dir_of_backups(app, j->dir)) { job_free(j); return NULL; }
    return j;
}

static void job_add(ex_job_t *j, proven_u8str_view_t path) {
    if (path.size < EX_PATH && (j->paths[j->n] = rubraview_strndup_view(path)) != NULL) j->n++;
}

static void job_start(ex_job_t *j) {
    j->thread = CreateThread(NULL, 0, job_main, j, 0, NULL);
    if (j->thread) g.job = j;
    else job_free(j);
}

bool exif_can_edit(proven_u8str_view_t path) {
    proven_u8str_view_t e = rubraview_path_ext(path);
    static const char *const KINDS[] = { ".jpg", ".jpeg", ".jpe", ".jfif", ".tif", ".tiff" };
    for (size_t i = 0; i < sizeof KINDS / sizeof *KINDS; ++i) if (proven_u8str_view_eq_ascii_ci(e, proven_u8str_view_from_cstr(KINDS[i]))) return true;
    return false;
}

bool exif_undo_there(app_state_t *app, proven_u8str_view_t path) {
    char dir[EX_PATH], p[EX_PATH], backup[EX_PATH];
    uint64_t a, b, c;
    if (path.size == 0 || path.size >= sizeof p || !dir_of_backups(app, dir)) return false;
    proven_sys_mem_copy(p, path.ptr, path.size);
    p[path.size] = '\0';
    return backup_find(dir, p, backup, &a, &b, &c);
}

static void edit_start(app_state_t *app, const rubraview_exifedit_t *e, bool undo) {
    if (g.path[0]) {
        ex_job_t *j = job_new(app, 1);
        if (!j) return;
        if (e) j->edit = *e;
        j->undo = undo;
        job_add(j, cstr(g.path));
        job_start(j);
        return;
    }
    rubraview_fs_entry_t *entries = NULL;
    size_t n = picker_picked_entries(app, &entries);
    ex_job_t *j = job_new(app, n);
    if (!j) return;
    j->edit = *e;
    for (size_t i = 0; i < n; ++i) if (!entries[i].is_directory && exif_can_edit(entries[i].path)) job_add(j, entries[i].path);
    if (j->n == 0) { job_free(j); osd_say(app, TU8("only JPEG and TIFF pictures can be changed so")); return; }
    job_start(j);
}

/* The box opened for a value: the picture's on screen, or (EXIF_TYPE_SHIFT) the file browser's picked. */
void exif_type_begin(app_state_t *app, int target, proven_u8str_view_t path, proven_u8str_view_t now) {
    if (path.size >= sizeof g.path) return;
    proven_sys_mem_copy(g.path, path.ptr, path.size);
    g.path[path.size] = '\0';
    g.target = target;
    g.clear_until = 0.0;
    if (app->rename_active) rename_end(app);
    rename_field_begin(app);
    rubraview_textedit_set(&app->rename_ec.te, now);
    rubraview_textedit_select_all(&app->rename_ec.te);
    app->rename_active = true;
    app->rename_is_exif = true;
    app->rename_composing_length = 0;
    if (app->info_open && path.size > 0) {   /* the Information window is over the box: out of the way until it is closed */
        rubraview_pal_window_set_visible(app->info_window, false);
        g.info_hidden = true;
    }
    SetForegroundWindow((HWND)rubraview_pal_window_native_handle(app->window));   /* pressed in the Information window: typed here */
    SetFocus((HWND)rubraview_pal_window_native_handle(app->window));
    rubraview_pal_window_text_input(app->window, true);
}

int exif_type_target(void) { return g.target; }

void exif_typed(app_state_t *app) {
    proven_u8str_view_t typed = rubraview_textedit_text(&app->rename_ec.te);
    rubraview_exifedit_t e = { 0 };
    bool ok;
    if (g.target == EXIF_TYPE_PLACE) {
        e.gps = RUBRAVIEW_EXIFEDIT_SET;
        ok = rubraview_exifedit_place(typed, &e.latitude, &e.longitude, &e.has_altitude, &e.altitude);
        if (!ok) { osd_say(app, TU8("not a place: 37.5665, 126.9780")); return; }   /* the box stays */
    } else if (rubraview_exifedit_shift(typed, &e.shift_seconds)) e.date = RUBRAVIEW_EXIFEDIT_SHIFT;
    else {
        e.date = RUBRAVIEW_EXIFEDIT_SET;
        ok = g.target == EXIF_TYPE_DATE && rubraview_exifedit_date(typed, e.when);
        if (!ok) { osd_say(app, g.target == EXIF_TYPE_DATE ? TU8("not a date: 2024-05-01 13:22:07, or +1h") : TU8("not a time to move by: +1h, -9h30m, +2d")); return; }
    }
    rename_end(app);
    edit_start(app, &e, false);
}

/* Clear: pressed twice within three seconds. */
void exif_clear(app_state_t *app, int target, proven_u8str_view_t path) {
    double now = rubraview_pal_time_now_seconds();
    if (path.size == 0 || path.size >= sizeof g.path) return;
    if (!(now < g.clear_until && g.clear_what == target && proven_u8str_view_eq(path, cstr(g.path)))) {
        proven_sys_mem_copy(g.path, path.ptr, path.size);
        g.path[path.size] = '\0';
        g.clear_what = target;
        g.clear_until = now + 3.0;
        rubraview_fmt(app->info_message, sizeof app->info_message, "{}", PROVEN_ARG(T("press Clear again")));
        app->info_dirty = true;
        return;
    }
    g.clear_until = 0.0;
    app->info_message[0] = '\0';
    rubraview_exifedit_t e = { 0 };
    if (target == EXIF_TYPE_PLACE) e.gps = RUBRAVIEW_EXIFEDIT_CLEAR;
    else e.date = RUBRAVIEW_EXIFEDIT_CLEAR;
    edit_start(app, &e, false);
}

void exif_undo(app_state_t *app, proven_u8str_view_t path) {
    if (path.size == 0 || path.size >= sizeof g.path) return;
    proven_sys_mem_copy(g.path, path.ptr, path.size);
    g.path[path.size] = '\0';
    edit_start(app, NULL, true);
}

static const char *why_words(const ex_job_t *j) {
    if (j->no_room) return T("there is no room to keep a copy of each: nothing was changed");
    if (j->no_backup) return T("no copy of it could be kept, so it was not changed");
    switch (j->err) {
        case RUBRAVIEW_EXIFEDIT_KIND: return T("only JPEG and TIFF pictures can be changed so");
        case RUBRAVIEW_EXIFEDIT_BROKEN: return T("its EXIF cannot be followed: it was left as it is");
        case RUBRAVIEW_EXIFEDIT_TOO_BIG: return T("there is no room for it in the file: it was left as it is");
        case RUBRAVIEW_EXIFEDIT_NO_DATE: return T("it has no date taken to move");
        case RUBRAVIEW_EXIFEDIT_VALUE: return T("the date would leave the calendar");
        default: return j->undo ? T("it cannot be put back: the file was changed since") : T("the file could not be written (read-only, open elsewhere, or only online)");
    }
}

void exif_pump(app_state_t *app) {
    if (g.info_hidden && !app->rename_is_exif) {
        g.info_hidden = false;
        if (app->info_open) { rubraview_pal_window_set_visible(app->info_window, true); app->info_dirty = true; }
    }
    if (!g.swept) {   /* once a run, on a thread: a day's backups go */
        g.swept = true;
        ex_job_t *j = job_new(app, 0);
        if (j) job_start(j);
    }
    ex_job_t *j = g.job;
    if (!j) return;
    char line[220];
    if (!atomic_load(&j->done)) {
        size_t at = atomic_load(&j->at);
        if (j->n > 1 && at / 10 != g.said) {
            g.said = at / 10;
            int k = rubraview_fmt(line, sizeof line, T("dates: {} of {}"), PROVEN_ARG(at), PROVEN_ARG(j->n));
            if (k > 0) osd_say(app, rubraview_bytes_view(line, (size_t)k));
        }
        return;
    }
    g.job = NULL;
    g.said = 0;
    if (j->n > 0) {
        int k;
        if (j->ok && app->picker_open) picker_refresh(app);   /* it says so itself: what came of it is said after */
        if (j->n == 1) {
            const char *w = j->ok ? (j->undo ? T("put back as it was") : T("changed: Undo is in the Information window for a day"))
                                  : j->same ? T("it says that already") : why_words(j);
            k = rubraview_fmt(line, sizeof line, "{}{}", PROVEN_ARG(w), PROVEN_ARG(j->ok && j->xmp_gps && j->edit.gps != RUBRAVIEW_EXIFEDIT_KEEP
                              ? T("  (its XMP names a position too, and was not changed)") : ""));
        } else if (j->no_room) k = rubraview_fmt(line, sizeof line, "{}", PROVEN_ARG(why_words(j)));
        else k = rubraview_fmt(line, sizeof line, T("dates: {} changed, {} could not be"), PROVEN_ARG(j->ok), PROVEN_ARG(j->failed));
        if (k > 0) { osd_say(app, rubraview_bytes_view(line, (size_t)k)); app_log(app, "exif", rubraview_bytes_view(line, (size_t)k));
            rubraview_fmt(app->info_message, sizeof app->info_message, "{}", PROVEN_ARG(rubraview_bytes_view(line, (size_t)k)));
        }
        if (j->leftover[0] && !rubraview_pal_fs_delete(cstr(j->leftover))) app_log(app, "exif", cstr(j->leftover));
        app->info_key = -1;
        app->info_dirty = true;
    }
    job_free(j);
}

bool exif_busy(void) { return g.job != NULL && g.job->n > 0; }

void exif_free(void) { job_free(g.job); g.job = NULL; }
