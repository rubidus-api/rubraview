/*
 * RV-351 (R388; owner, 2026-11-29: "현재 폴더를 검색해서 ... 동일 파일들에 대해 각각 썸네일을 보여주면서 어떤 파일만 남길 것인지
 * 체크박스로 선택하여 지우게 ... 가장 최근/가장 오래된 파일들만 남기게 ... 지운 파일들에 대해서는 txt 목록 파일을 남길 수도"): the
 * same files of the folder shown, set by set, in a window of their own. A worker lists and compares them (dupes.h).
 * A file that goes is compared once more with one that stays, which is held open (nobody can change or remove it)
 * until the file is in the Recycle Bin; a file that changed, or whose set has no file left to stay, is left.
 */
#include "app.h"
#include "rubraview/xmpside.h"
#include "rubraview/dupes.h"
#include "rubraview/fontspec.h"
#include "rubraview/picker.h"
#include "rubraview/pal/pal_thumbs.h"
#include "rubraview/ui_scrollbar.h"
#include "rubraview/pal/pal_wide.h"
#include <windows.h>
#include <stdlib.h>

#define DW_PATH 4096
#define DW_BACK THEMED(SURFACE, 0xFF1B1E23u)
#define DW_TEXT THEMED(TEXT, 0xFFE6E6E6u)
#define DW_DIM  THEMED(TEXT_DIM, 0xFF9AA2ACu)
#define DW_LINE THEMED(SURFACE_RAISED, 0xFF30353Cu)
#define DW_ON   THEMED(ACCENT, 0xFF3E8BF0u)
#define DW_CONFIRM_SECONDS 4.0

enum { DW_SUB = 0, DW_NEWEST, DW_OLDEST, DW_LIST, DW_REMOVE, DW_CLOSE, DW_BTNS };
enum { JOB_SEARCH = 0, JOB_VERIFY };
enum { ST_SEARCHING = 0, ST_READY, ST_REMOVING };

typedef struct dup_job {
    int     what;
    HANDLE  thread;
    volatile LONG done;
    rubraview_window_t *wake;
    rubraview_dupes_watch_t watch;
    _Atomic uint64_t listed;
    /* the search */
    char    root[DW_PATH];
    bool    sub, ok;
    rubraview_dupe_file_t *files;
    size_t  n, cap, skipped;
    uint32_t groups;
    /* one file that goes, compared again: `files` is the window's, which it leaves alone meanwhile */
    size_t  index, keeper;
    HANDLE  held;                 /* the one that stays, open so that nobody changes it */
} dup_job_t;

/* RV-403: where there is no Recycle Bin, those compared wait here, and Windows is asked of them all at once. What stays
   is held open until then, as for one alone; so many at a time, a server's open files being few. */
enum { DW_LOT = 1000 };
typedef struct dup_lot { size_t index, keeper; HANDLE held; } dup_lot_t;

typedef struct dup_thumb { int state; rubraview_texture_t *texture; } dup_thumb_t;   /* 0 not asked, 1 asked, 2 made, 3 none */

static struct {
    bool open, dirty, sub, list, no_bin, stopping;
    int  state;
    rubraview_window_t   *window;
    rubraview_renderer_t *renderer;
    int32_t frame[4], scroll, rows_shown;
    double  px, py;
    rubraview_scrollbar_t sb;
    rubraview_scrollbar_hold_t hold;
    rubraview_thumbs_t *thumbs;
    dup_thumb_t *pics;
    char    root[DW_PATH], said[512];
    rubraview_dupe_file_t *files;
    size_t  n, shown, skipped;
    uint32_t groups;
    dup_job_t *job;
    dup_lot_t *lot;
    size_t  lot_n;
    double  confirm_until;
    size_t  next, went, left, to_go;
    uint64_t bytes;
    uint32_t batch;
    HANDLE  log;
    char    log_path[DW_PATH + 64];
    rubraview_pal_rect_t btn[DW_BTNS];
    rubraview_pal_rect_t box[128];
    size_t  box_row[128], nbox, focus, anchor, span_end;
    double  list_top, list_bottom, row_h;
} g;

static bool wide(const char *utf8, WCHAR *out) {
    if (!rubraview_pal_path_wide(cstr(utf8), out, DW_PATH)) return false;
    for (int i = 0; out[i]; ++i) if (out[i] == L'/') out[i] = L'\\';
    return true;
}

/* ---- the files, for dupes.h ---- */

static HANDLE open_for(const char *path, DWORD share) {
    WCHAR w[DW_PATH];
    if (!wide(path, w)) return INVALID_HANDLE_VALUE;
    return CreateFileW(w, GENERIC_READ, share, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
}

static void *d_open(void *ctx, const char *path, uint64_t *size) {
    (void)ctx;
    HANDLE h = open_for(path, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER s;
    if (!GetFileSizeEx(h, &s)) { CloseHandle(h); return NULL; }
    *size = (uint64_t)s.QuadPart;
    return h;
}

static bool d_read(void *ctx, void *file, uint64_t at, uint8_t *buf, size_t n) {
    (void)ctx;
    while (n > 0) {
        OVERLAPPED o = { .Offset = (DWORD)at, .OffsetHigh = (DWORD)(at >> 32) };
        DWORD got = 0;
        if (!ReadFile((HANDLE)file, buf, n > 0x100000u ? 0x100000u : (DWORD)n, &got, &o) || got == 0) return false;
        at += got; buf += got; n -= got;
    }
    return true;
}

static void d_close(void *ctx, void *file) { (void)ctx; CloseHandle((HANDLE)file); }

static const rubraview_dupes_fs_t DISK = { NULL, d_open, d_read, d_close };

/* ---- the worker: the search ---- */

static bool add_file(dup_job_t *j, const char *path, uint64_t size, int64_t mtime) {
    if (j->n == j->cap) {
        size_t cap = j->cap ? j->cap * 2 : 256;
        rubraview_dupe_file_t *more = rubraview_realloc(rubraview_mem_mut(j->files, cap * sizeof *more));
        if (!more) return false;
        j->files = more;
        j->cap = cap;
    }
    char *copy = rubraview_strdup(path);
    if (!copy) return false;
    j->files[j->n++] = (rubraview_dupe_file_t){ .path = copy, .size = size, .mtime = mtime };
    return true;
}

/* A folder's files; its folders into `dirs` when they are asked for. Left out and counted: links, what is hidden or
   Windows' own (desktop.ini), and what is only online (reading it would fetch it). */
static bool list_folder(dup_job_t *j, const char *dir, char ***dirs, size_t *ndirs, size_t *cap) {
    WCHAR w[DW_PATH];
    if (!wide(dir, w)) { j->skipped++; return true; }
    size_t n = rubraview_wlen(w);
    if (n == 0 || n + 3 >= DW_PATH) { j->skipped++; return true; }
    if (w[n - 1] != L'\\') w[n++] = L'\\';
    w[n++] = L'*';
    w[n] = 0;
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileExW(w, FindExInfoBasic, &f, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) { j->skipped++; return true; }
    bool ok = true;
    do {
        if (f.cFileName[0] == L'.' && (!f.cFileName[1] || (f.cFileName[1] == L'.' && !f.cFileName[2]))) continue;
        const DWORD out = FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_OFFLINE |
                          0x00040000u /* RECALL_ON_OPEN */ | 0x00400000u /* RECALL_ON_DATA_ACCESS */;
        bool folder = (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (folder && !j->sub) continue;
        if (f.dwFileAttributes & out) { j->skipped++; continue; }
        char name[MAX_PATH * 4], path[DW_PATH];
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, f.cFileName, -1, name, sizeof name, NULL, NULL) <= 0) { j->skipped++; continue; }
        size_t dn = proven_cstr_len(dir);
        bool bar = dn > 0 && (dir[dn - 1] == '\\' || dir[dn - 1] == '/');
        int k = rubraview_fmt(path, sizeof path, "{}{}{}", PROVEN_ARG(dir), PROVEN_ARG(bar ? "" : "\\"), PROVEN_ARG(name));
        if (k <= 0 || (size_t)k >= sizeof path) { j->skipped++; continue; }
        if (!folder && rubraview_xmpside_is(cstr(name))) { j->skipped++; continue; }   /* RV-333: two pictures rated alike have the same sidecar: neither is spare */
        if (!folder) {
            ULARGE_INTEGER t = { .LowPart = f.ftLastWriteTime.dwLowDateTime, .HighPart = f.ftLastWriteTime.dwHighDateTime };
            ok = add_file(j, path, ((uint64_t)f.nFileSizeHigh << 32) | f.nFileSizeLow, (int64_t)(t.QuadPart / 10000000ull) - 11644473600ll);
            atomic_store(&j->listed, j->n);
            continue;
        }
        if (*ndirs == *cap) {
            size_t more_cap = *cap ? *cap * 2 : 64;
            char **more = rubraview_realloc(rubraview_mem_mut(*dirs, more_cap * sizeof *more));
            if (!more) { ok = false; break; }
            *dirs = more;
            *cap = more_cap;
        }
        (*dirs)[*ndirs] = rubraview_strdup(path);
        if (!(*dirs)[*ndirs]) { ok = false; break; }
        ++*ndirs;
    } while (ok && !atomic_load(&j->watch.stop) && FindNextFileW(h, &f));
    FindClose(h);
    return ok;
}

static int by_size(const void *a, const void *b) {
    uint64_t x = ((const rubraview_dupe_file_t *)a)->size, y = ((const rubraview_dupe_file_t *)b)->size;
    return x < y ? -1 : x > y;
}

static void search(dup_job_t *j) {
    char **dirs = NULL;
    size_t nd = 0, cap = 0;
    j->ok = list_folder(j, j->root, &dirs, &nd, &cap);
    while (nd > 0) {
        char *d = dirs[--nd];
        if (j->ok && !atomic_load(&j->watch.stop)) j->ok = list_folder(j, d, &dirs, &nd, &cap);
        rubraview_free(d);
    }
    rubraview_free(dirs);
    if (!j->ok || atomic_load(&j->watch.stop)) { j->ok = false; return; }
    /* who each is, of those that share a size: two names of one file are not two files */
    if (j->n > 1) qsort(j->files, j->n, sizeof *j->files, by_size);
    for (size_t i = 0; i < j->n && !atomic_load(&j->watch.stop); ++i) {
        bool shared = (i > 0 && j->files[i - 1].size == j->files[i].size) || (i + 1 < j->n && j->files[i + 1].size == j->files[i].size);
        if (!shared || j->files[i].size == 0) continue;
        HANDLE h = open_for(j->files[i].path, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE);
        BY_HANDLE_FILE_INFORMATION info;
        if (h != INVALID_HANDLE_VALUE && GetFileInformationByHandle(h, &info)) {
            j->files[i].volume = info.dwVolumeSerialNumber;
            j->files[i].file_id = ((uint64_t)info.nFileIndexHigh << 32) | info.nFileIndexLow;
        }
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
    j->groups = rubraview_dupes_find(j->files, j->n, &DISK, &j->watch, &j->ok);
    for (size_t i = 0; j->ok && i < j->n; ++i) if (j->files[i].linked || j->files[i].unread) j->skipped++;
}

/* ---- the worker: a file that goes, compared again with one that stays ---- */

static bool one_file(HANDLE h, uint64_t size, BY_HANDLE_FILE_INFORMATION *info) {
    return GetFileInformationByHandle(h, info) && !(info->dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
           (((uint64_t)info->nFileSizeHigh << 32) | info->nFileSizeLow) == size;
}

static void verify(dup_job_t *j) {
    const rubraview_dupe_file_t *f = &j->files[j->index];
    HANDLE b = open_for(f->path, FILE_SHARE_READ);
    if (b == INVALID_HANDLE_VALUE) return;
    BY_HANDLE_FILE_INFORMATION ib, ia;
    if (one_file(b, f->size, &ib)) {
        for (size_t k = 0; !j->ok && (k = rubraview_dupes_keeper(j->files, j->n, j->index, k)) != SIZE_MAX && !atomic_load(&j->watch.stop); ++k) {
            HANDLE a = open_for(j->files[k].path, FILE_SHARE_READ);
            if (a == INVALID_HANDLE_VALUE) continue;
            bool same_file = !one_file(a, f->size, &ia) ||
                             (ia.dwVolumeSerialNumber == ib.dwVolumeSerialNumber && ia.nFileIndexHigh == ib.nFileIndexHigh && ia.nFileIndexLow == ib.nFileIndexLow &&
                              (ia.nFileIndexHigh || ia.nFileIndexLow));
            if (!same_file && rubraview_dupes_compare(&DISK, a, b, f->size, &j->watch.stop) == RUBRAVIEW_DUPES_SAME) {
                j->keeper = k;
                j->held = a;
                j->ok = true;
            } else CloseHandle(a);
        }
    }
    CloseHandle(b);
}

static DWORD WINAPI job_main(LPVOID p) {
    dup_job_t *j = p;
    if (j->what == JOB_SEARCH) search(j);
    else verify(j);
    InterlockedExchange(&j->done, 1);
    rubraview_pal_window_wake(j->wake);
    return 0;
}

static void files_free(rubraview_dupe_file_t *f, size_t n) {
    for (size_t i = 0; i < n; ++i) rubraview_free(f[i].path);
    rubraview_free(f);
}

static void job_free(dup_job_t *j) {
    if (!j) return;
    if (j->thread) { WaitForSingleObject(j->thread, INFINITE); CloseHandle(j->thread); }
    if (j->held && j->held != INVALID_HANDLE_VALUE) CloseHandle(j->held);
    if (j->what == JOB_SEARCH) files_free(j->files, j->n);
    rubraview_free(j);
}

static bool job_start(app_state_t *app, dup_job_t *j) {
    j->wake = app->window;
    j->thread = CreateThread(NULL, 0, job_main, j, 0, NULL);
    if (!j->thread) { job_free(j); return false; }
    g.job = j;
    return true;
}

/* ---- the window's own ---- */

static void say(const char *words) { rubraview_fmt(g.said, sizeof g.said, "{}", PROVEN_ARG(words)); g.dirty = true; }

static void pics_drop(void) {
    if (g.thumbs) { rubraview_pal_thumbs_stop(g.thumbs); g.thumbs = NULL; }
    for (size_t i = 0; g.pics && i < g.shown; ++i) if (g.pics[i].texture) rubraview_pal_texture_destroy(g.pics[i].texture);
    rubraview_free(g.pics);
    g.pics = NULL;
}

static void no_wake(void *ctx) { rubraview_pal_window_wake((rubraview_window_t *)ctx); }

static void pics_start(app_state_t *app) {
    pics_drop();
    if (g.shown == 0) return;
    g.pics = rubraview_alloc_zero(g.shown, sizeof *g.pics);
    g.thumbs = rubraview_pal_thumbs_start(PROVEN_LIT(IMAGE_FILTER), PROVEN_LIT(VIDEO_FILTER), PROVEN_LIT(ARCHIVE_FILTER), no_wake, app->window);
    if (g.thumbs) rubraview_pal_thumbs_generation(g.thumbs, 1);
}

static void results_drop(void) {
    pics_drop();
    files_free(g.files, g.n);
    g.files = NULL;
    g.n = g.shown = g.skipped = 0;
    g.groups = 0;
    g.scroll = 0;
    g.focus = g.anchor = g.span_end = SIZE_MAX;
}

static void search_start(app_state_t *app) {
    results_drop();
    g.said[0] = 0;
    g.confirm_until = 0.0;
    g.state = ST_READY;
    g.stopping = false;
    dup_job_t *j = rubraview_alloc_zero(1, sizeof *j);
    if (!j) return;
    j->what = JOB_SEARCH;
    j->sub = g.sub;
    proven_sys_mem_copy(j->root, g.root, sizeof j->root);
    if (job_start(app, j)) g.state = ST_SEARCHING;
    else say(T("the search could not be started"));
    g.dirty = true;
}

static void log_end(void) {
    if (g.log != INVALID_HANDLE_VALUE && g.log) CloseHandle(g.log);
    g.log = NULL;
}

/* "duplicates-20261129-173000.txt" in the folder searched, never over a file there. */
static bool log_begin(void) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char stamp[32];
    rubraview_fmt(stamp, sizeof stamp, "{:04}{:02}{:02}-{:02}{:02}{:02}", PROVEN_ARG((int)t.wYear), PROVEN_ARG((int)t.wMonth), PROVEN_ARG((int)t.wDay),
                  PROVEN_ARG((int)t.wHour), PROVEN_ARG((int)t.wMinute), PROVEN_ARG((int)t.wSecond));
    size_t n = proven_cstr_len(g.root);
    bool bar = n > 0 && (g.root[n - 1] == '\\' || g.root[n - 1] == '/');
    rubraview_fmt(g.log_path, sizeof g.log_path, "{}{}duplicates-{}.txt", PROVEN_ARG(g.root), PROVEN_ARG(bar ? "" : "\\"), PROVEN_ARG(stamp));
    WCHAR w[DW_PATH];
    if (!wide(g.log_path, w)) return false;
    g.log = CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (g.log == INVALID_HANDLE_VALUE) { g.log = NULL; return false; }
    DWORD put = 0;
    if (WriteFile(g.log, "\xEF\xBB\xBF", 3, &put, NULL) && put == 3) return true;
    log_end();
    DeleteFileW(w);   /* made a moment ago, by this */
    return false;
}

static void lot_drop(void) {
    for (size_t i = 0; i < g.lot_n; ++i) if (g.lot[i].held) CloseHandle(g.lot[i].held);
    rubraview_free(g.lot);
    g.lot = NULL;
    g.lot_n = 0;
}

static void remove_end(app_state_t *app) {
    lot_drop();
    log_end();
    g.state = ST_READY;
    g.stopping = false;
    if (g.list && g.went == 0 && g.log_path[0]) {   /* nothing went: no list to keep (it holds its mark alone) */
        WCHAR w[DW_PATH];
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (wide(g.log_path, w) && GetFileAttributesExW(w, GetFileExInfoStandard, &a) && !a.nFileSizeHigh && a.nFileSizeLow == 3) DeleteFileW(w);
        g.log_path[0] = 0;
    }
    char size[32];
    rubraview_picker_size_text(size, sizeof size, g.bytes);
    if (!g.said[0]) {
        rubraview_fmt(g.said, sizeof g.said, T("{} removed ({}), {} left as they are{}{}"), PROVEN_ARG(g.went), PROVEN_ARG(size), PROVEN_ARG(g.left),
                      PROVEN_ARG(g.log_path[0] ? "  ·  " : ""), PROVEN_ARG(g.log_path[0] ? g.log_path : ""));
    }
    g.dirty = true;
    if (g.went > 0 && app->picker_open) picker_refresh(app);
}

/* A file gone: counted, undone with the rest, written in the list. False when the list could not be written. */
static bool gone(app_state_t *app, size_t index, size_t keeper, bool for_good) {
    rubraview_dupe_file_t *f = &g.files[index];
    bool written = true;
    f->gone = true;
    g.went++;
    g.bytes += f->size;
    app_undo_push(app, (rubraview_file_action_t){ .op = for_good ? RUBRAVIEW_FILE_OP_PURGE : RUBRAVIEW_FILE_OP_RECYCLE,
                        .source_path = app_keep(app, cstr(f->path)), .target_path = app_keep(app, cstr(f->path)), .batch = g.batch });
    sidecar_removed(app, cstr(f->path), false, g.batch);   /* RV-333 */
    if (g.log) {
        size_t cap = 2u * DW_PATH + 16u;
        char *line = rubraview_alloc(cap);
        size_t n = line ? rubraview_dupes_line(cstr(g.root), cstr(f->path), cstr(g.files[keeper].path), line, cap) : 0;
        DWORD put = 0;
        if (n == 0 || !WriteFile(g.log, line, (DWORD)n, &put, NULL) || put != n) {
            rubraview_fmt(g.said, sizeof g.said, T("stopped: the list could not be written (the last one removed: {})"), PROVEN_ARG(f->path));
            written = false;
        }
        rubraview_free(line);
    }
    return written;
}

/* As it was when it was compared: its size and time. */
static bool unchanged(const rubraview_dupe_file_t *f) {
    WCHAR w[DW_PATH];
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!wide(f->path, w) || !GetFileAttributesExW(w, GetFileExInfoStandard, &a)) return false;
    ULARGE_INTEGER t = { .LowPart = a.ftLastWriteTime.dwLowDateTime, .HighPart = a.ftLastWriteTime.dwHighDateTime };
    return (((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow) == f->size && (int64_t)(t.QuadPart / 10000000ull) - 11644473600ll == f->mtime;
}

/* RV-403: those that wait, asked of at once. False when it ends here: a no, or the list could not be written. */
static bool lot_remove(app_state_t *app) {
    size_t n = 0, went = 0;
    for (size_t i = 0; i < g.lot_n; ++i) {
        if (unchanged(&g.files[g.lot[i].index])) { g.lot[n++] = g.lot[i]; continue; }
        CloseHandle(g.lot[i].held);
        g.left++;
    }
    g.lot_n = n;
    if (n == 0) { lot_drop(); return true; }
    proven_u8str_view_t *paths = rubraview_alloc_zero(n, sizeof *paths);
    uint8_t *how = rubraview_alloc_zero(n, 1);
    bool on = paths && how;
    if (!on) g.left += n;
    if (on) {
        for (size_t i = 0; i < n; ++i) paths[i] = cstr(g.files[g.lot[i].index].path);
        rubraview_pal_fs_set_owner(rubraview_pal_window_native_handle(g.window));
        (void)rubraview_remove_ask_once(paths, n, how, rubraview_pal_fs_has_bin, rubraview_pal_fs_purge_many_asking);
        for (size_t i = 0; i < n; ++i) {
            bool purged = how[i] == RUBRAVIEW_REMOVE_GONE, out = purged || (how[i] == RUBRAVIEW_REMOVE_RECYCLE && rubraview_pal_fs_recycle(paths[i]));
            if (!out) { g.left++; continue; }
            went++;
            if (!gone(app, g.lot[i].index, g.lot[i].keeper, purged || rubraview_pal_fs_recycle_was_delete())) on = false;
        }
        rubraview_pal_fs_set_owner(rubraview_pal_window_native_handle(app->window));
    }
    rubraview_free(paths);
    rubraview_free(how);
    lot_drop();
    return on && went > 0;
}

/* The next file that goes is compared again; none left: done. */
static void remove_next(app_state_t *app) {
    while (g.next < g.shown && (!g.files[g.next].group || g.files[g.next].keep || g.files[g.next].gone)) g.next++;
    if (!g.stopping && g.lot_n > 0 && (g.next >= g.shown || g.lot_n == DW_LOT) && !lot_remove(app)) { remove_end(app); return; }
    if (g.next >= g.shown || g.stopping) { remove_end(app); return; }
    dup_job_t *j = rubraview_alloc_zero(1, sizeof *j);
    if (j) {
        j->what = JOB_VERIFY;
        j->files = g.files;
        j->n = g.shown;
        j->index = g.next;
    }
    if (!j || !job_start(app, j)) { say(T("the search could not be started")); remove_end(app); }
}

static void remove_begin(app_state_t *app) {
    g.said[0] = 0;
    g.log_path[0] = 0;
    g.went = g.left = 0;
    g.bytes = 0;
    g.to_go = rubraview_dupes_to_remove(g.files, g.shown, NULL);
    if (g.to_go == 0) return;
    if (g.list && !log_begin()) {
        g.log_path[0] = 0;
        say(T("the list could not be written in this folder: nothing was removed"));
        return;
    }
    g.next = 0;
    g.batch = ++app->undo_batch;
    g.state = ST_REMOVING;
    g.stopping = false;
    remove_next(app);
}

/* A file compared: in the Recycle Bin while the one that stays is held open; where there is none, with the others. */
static void verified(app_state_t *app, dup_job_t *j) {
    bool halt = false;
    if (!j->ok) { if (!atomic_load(&j->watch.stop)) g.left++; }
    else if (!g.stopping && g.no_bin) {
        if (!g.lot) g.lot = rubraview_alloc_zero(DW_LOT, sizeof *g.lot);
        if (g.lot) { g.lot[g.lot_n++] = (dup_lot_t){ .index = j->index, .keeper = j->keeper, .held = j->held }; j->held = NULL; }
        else g.left++;
    } else if (!g.stopping) {
        rubraview_pal_fs_set_owner(rubraview_pal_window_native_handle(g.window));
        bool went = rubraview_pal_fs_recycle(cstr(g.files[j->index].path));
        bool for_good = went && rubraview_pal_fs_recycle_was_delete();
        rubraview_pal_fs_set_owner(rubraview_pal_window_native_handle(app->window));
        if (went) halt = !gone(app, j->index, j->keeper, for_good);
        else g.left++;
    }
    g.next = j->index + 1;
    job_free(j);
    g.dirty = true;
    if (halt) remove_end(app);
    else remove_next(app);
}

static void searched(app_state_t *app, dup_job_t *j) {
    g.state = ST_READY;
    if (j->ok) {
        g.files = j->files;
        g.n = j->n;
        g.skipped = j->skipped;
        g.groups = j->groups;
        j->files = NULL;
        j->n = 0;
        while (g.shown < g.n && g.files[g.shown].group) g.shown++;
        rubraview_dupes_keep(g.files, g.shown, true);
        pics_start(app);
        if (g.groups == 0) say(T("no files here are the same"));
    } else say(g.stopping ? T("the search was stopped") : T("the search could not be finished"));
    g.stopping = false;
    g.dirty = true;
    job_free(j);
}

static void dup_window_close(app_state_t *app) {
    if (!g.open) return;
    if (g.job) {
        atomic_store(&g.job->watch.stop, true);
        job_free(g.job);
        g.job = NULL;
    }
    bool removing = g.state == ST_REMOVING;
    if (removing) remove_end(app);
    results_drop();
    rubraview_pal_window_get_frame(g.window, &g.frame[0], &g.frame[1], &g.frame[2], &g.frame[3]);
    if (g.renderer) rubraview_pal_render_destroy(g.renderer);
    rubraview_pal_window_destroy(g.window);
    window_block_give(app, &app->dup_block);
    g.renderer = NULL;
    g.window = NULL;
    g.open = false;
}

void dupwin_close(app_state_t *app) { dup_window_close(app); }

/* The folder it would search: the one on the open-file screen, when it is one on disk. */
static bool folder_of(app_state_t *app, char *out, size_t cap) {
    if (!app->picker_open || app->picker_in_book || picker_in_archive(app) || choose_mode_on()) return false;
    proven_u8str_view_t d = app->picker_dir;
    if (d.size == 0 || rubraview_picker_is_places(d) || rubraview_picker_is_recent(d) || rubraview_path_unc(d, NULL, NULL) == RUBRAVIEW_UNC_SERVER) return false;
    if (rubraview_picker_is_desktop(d)) d = rubraview_pal_fs_desktop_dir(app->arena);
    if (d.size == 0 || d.size >= cap) return false;
    for (size_t i = 0; i < d.size; ++i) out[i] = d.ptr[i] == '/' ? '\\' : (char)d.ptr[i];
    out[d.size] = 0;
    return true;
}

bool dupwin_can(const app_state_t *app) {
    return app->picker_open && !app->picker_in_book && !picker_in_archive(app) && !choose_mode_on() && app->picker_dir.size > 0 &&
           !rubraview_picker_is_places(app->picker_dir) && !rubraview_picker_is_recent(app->picker_dir) &&
           rubraview_path_unc(app->picker_dir, NULL, NULL) != RUBRAVIEW_UNC_SERVER;
}

void dupwin_show(app_state_t *app) {
    static char root[DW_PATH];
    if (!folder_of(app, root, sizeof root)) { osd_say(app, TU8("duplicate files are looked for in a folder of the file browser")); return; }
    if (g.open) dup_window_close(app);
    proven_arena_t *arena = window_block_take(app, &app->dup_block);
    if (!arena) return;
    rubraview_window_config_t config = { .title = T("Rubraview - duplicate files"), .width = 980, .height = 660,
                                         .owner = app->window, .hidden = true };
    g.window = rubraview_pal_window_create(arena, &config);
    if (!g.window) { window_block_give(app, &app->dup_block); return; }
    if (g.frame[2] > 0 && g.frame[3] > 0) rubraview_pal_window_set_frame(g.window, g.frame[0], g.frame[1], g.frame[2], g.frame[3]);
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(g.window, &w, &h);
    g.renderer = rubraview_pal_render_create(arena, rubraview_pal_window_native_handle(g.window), w, h);
    if (!g.renderer) {
        rubraview_pal_window_destroy(g.window);
        g.window = NULL;
        window_block_give(app, &app->dup_block);
        return;
    }
    rubraview_font_spec_t face = rubraview_font_spec_parse(rubraview_settings_get_text(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("ui_font")));
    rubraview_pal_render_set_ui_font(g.renderer, face.family, face.weight, face.italic);
    proven_sys_mem_copy(g.root, root, sizeof g.root);
    WCHAR drive[4] = { (WCHAR)(unsigned char)root[0], L':', L'\\', 0 };
    g.no_bin = root[1] != ':' || GetDriveTypeW(drive) != DRIVE_FIXED;
    g.open = true;
    g.sub = false;
    g.list = true;
    g.hold.part = RUBRAVIEW_SCROLLBAR_NONE;
    search_start(app);
    g.dirty = true;
    draw_dupwin(app);
    rubraview_pal_window_set_visible(g.window, true);
}

/* ---- drawn ---- */

static void text(const char *s, double x, double y, double w, double h, double size, uint32_t argb, int align) {
    if (w > 0.0) rubraview_pal_render_draw_text(g.renderer, cstr(s), (rubraview_pal_rect_t){ x, y, w, h }, size, argb, align);
}

static void tick_box(rubraview_pal_rect_t b, bool on, double dpi) {
    rubraview_pal_render_fill_rect(g.renderer, b, on ? DW_ON : pal_rect_has(b, g.px, g.py) ? THEMED(BORDER, 0xFF3A414Bu) : THEMED(SURFACE_RAISED, 0xFF2A2F36u), 3.0 * dpi);
    rubraview_pal_render_stroke_rect(g.renderer, b, THEMED(TEXT_DIM, 0xFF6A7685u), 1.0, 3.0 * dpi);
    if (on) rubraview_pal_render_draw_text(g.renderer, TU8("\xE2\x9C\x93"), b, 14.0 * dpi, THEMED(TEXT_ON_ACCENT, 0xFFFFFFFFu), RUBRAVIEW_TEXT_CENTER);
}

void draw_dupwin(app_state_t *app) {
    (void)app;
    if (!g.open || !g.dirty) return;
    g.dirty = false;
    rubraview_renderer_t *r = g.renderer;
    int32_t wi = 0, hi = 0;
    rubraview_pal_window_get_size(g.window, &wi, &hi);
    double dpi = rubraview_pal_window_dpi_scale(g.window), w = wi, h = hi, pad = 12.0 * dpi, box = 20.0 * dpi, pic = 64.0 * dpi, row_h = 78.0 * dpi, sbw = 14.0 * dpi;
    double now = rubraview_pal_time_now_seconds();
    rubraview_pal_render_begin(r, DW_BACK);
    char line[DW_PATH + 200], size[32];
    uint64_t bytes = 0;
    size_t go = rubraview_dupes_to_remove(g.files, g.shown, &bytes);
    rubraview_picker_size_text(size, sizeof size, bytes);
    text(g.root, pad, 8.0 * dpi, w - 2 * pad, 24.0 * dpi, 15.0 * dpi, DW_TEXT, RUBRAVIEW_TEXT_LEFT);
    if (g.state == ST_SEARCHING) {
        uint64_t total = g.job ? atomic_load(&g.job->watch.total) : 0, done = g.job ? atomic_load(&g.job->watch.done) : 0;
        if (g.stopping) rubraview_fmt(line, sizeof line, "{}", PROVEN_ARG(T("stopping...")));
        else if (total) rubraview_fmt(line, sizeof line, T("Comparing: {} of {} files of one size with another"), PROVEN_ARG(done), PROVEN_ARG(total));
        else rubraview_fmt(line, sizeof line, T("Looking for files: {} so far"), PROVEN_ARG(g.job ? atomic_load(&g.job->listed) : (uint64_t)0));
    } else if (g.state == ST_REMOVING)
        rubraview_fmt(line, sizeof line, T("Removing: {} of {}"), PROVEN_ARG(g.went + g.left + g.lot_n), PROVEN_ARG(g.to_go));
    else rubraview_fmt(line, sizeof line, T("{} sets of the same files  ·  {} files to remove ({})  ·  ticked: stays"), PROVEN_ARG((size_t)g.groups), PROVEN_ARG(go), PROVEN_ARG(size));
    text(line, pad, 34.0 * dpi, w - 2 * pad, 22.0 * dpi, 13.0 * dpi, DW_DIM, RUBRAVIEW_TEXT_LEFT);

    /* the foot: two rows of buttons that wrap, and what was said */
    bool ask = g.confirm_until > now;
    char remove_words[160];
    if (g.state != ST_READY) rubraview_fmt(remove_words, sizeof remove_words, "{}", PROVEN_ARG(T("Stop")));
    else if (ask) rubraview_fmt(remove_words, sizeof remove_words, T("Press again: remove {} files"), PROVEN_ARG(go));
    else rubraview_fmt(remove_words, sizeof remove_words, T("Remove {} files"), PROVEN_ARG(go));
    const char *words[DW_BTNS] = { T("Include subfolders"), T("Keep the newest"), T("Keep the oldest"), T("Write a text list of what is removed"), remove_words, T("Close") };
    double bw[DW_BTNS], bx[DW_BTNS], bh = 36.0 * dpi;
    uint32_t brow[DW_BTNS];
    for (int i = 0; i < DW_BTNS; ++i) {
        double tw = 0.0;
        (void)rubraview_pal_render_measure_text(r, cstr(words[i]), 13.0 * dpi, &tw);
        bw[i] = fmin(tw + (i == DW_SUB || i == DW_LIST ? 50.0 : 24.0) * dpi, w - 2 * pad);
    }
    size_t rows_b = rubraview_flow_inline(bw, DW_BTNS, 8.0 * dpi, w - 2 * pad, brow, bx);
    double foot = h - pad - (double)rows_b * (bh + 6.0 * dpi);
    for (int i = 0; i < DW_BTNS; ++i) {
        rubraview_pal_rect_t b = { pad + bx[i], foot + (double)brow[i] * (bh + 6.0 * dpi), bw[i], bh };
        g.btn[i] = b;
        bool can = i == DW_CLOSE || (i == DW_REMOVE ? g.state != ST_READY || go > 0 : g.state == ST_READY && (i == DW_SUB || i == DW_LIST || g.shown > 0));
        bool over = can && pal_rect_has(b, g.px, g.py);
        uint32_t fill = i == DW_REMOVE && can && g.state == ST_READY ? (ask ? THEMED(DANGER, 0xFFB03A35u) : over ? THEMED(ACCENT_HOVER, 0xFF4F9CF7u) : DW_ON) : over ? THEMED(HOVER, 0x50FFFFFFu) : THEMED(SURFACE_RAISED, 0xFF2A2F36u);
        rubraview_pal_render_fill_rect(r, b, fill, 4.0 * dpi);
        rubraview_pal_render_stroke_rect(r, b, THEMED(BORDER, 0xFF4A525Cu), 1.0, 4.0 * dpi);
        rubraview_pal_rect_t tr = b;
        if (i == DW_SUB || i == DW_LIST) {
            tick_box((rubraview_pal_rect_t){ b.x + 10.0 * dpi, b.y + (bh - box) * 0.5, box, box }, i == DW_SUB ? g.sub : g.list, dpi);
            tr.x += 30.0 * dpi;
            tr.width -= 30.0 * dpi;
        }
        bool filled = i == DW_REMOVE && can && g.state == ST_READY;   /* RV-368: words on the blue or the red */
        rubraview_pal_render_draw_text(r, cstr(words[i]), tr, 13.0 * dpi, filled ? THEMED(TEXT_ON_ACCENT, 0xFFE6E6E6u) : can ? DW_TEXT : THEMED(TEXT, 0x60E6E6E6u), RUBRAVIEW_TEXT_CENTER);
    }
    double note_y = foot - 48.0 * dpi;
    text(g.said, pad, note_y, w - 2 * pad, 20.0 * dpi, 13.0 * dpi, DW_TEXT, RUBRAVIEW_TEXT_LEFT);
    line[0] = 0;
    if (g.no_bin) rubraview_fmt(line, sizeof line, "{}", PROVEN_ARG(T("There is no Recycle Bin here: what is removed is gone for good, and Windows asks once for all of them")));
    else if (g.state == ST_READY && g.skipped) rubraview_fmt(line, sizeof line, T("{} not looked at: links, hidden, only online or not readable"), PROVEN_ARG(g.skipped));
    text(line, pad, note_y + 22.0 * dpi, w - 2 * pad, 20.0 * dpi, 12.0 * dpi, g.no_bin ? THEMED(WARNING, 0xFFE0A050u) : DW_DIM, RUBRAVIEW_TEXT_LEFT);

    /* the files, set by set */
    double top = 64.0 * dpi;
    int32_t rows = (int32_t)((note_y - 4.0 * dpi - top) / row_h);
    if (rows < 1) rows = 1;
    if (rows > 128) rows = 128;
    if (g.scroll > (int32_t)g.shown - rows) g.scroll = (int32_t)g.shown - rows;
    if (g.scroll < 0) g.scroll = 0;
    g.rows_shown = rows;
    g.list_top = top;
    g.list_bottom = top + (double)rows * row_h;
    g.row_h = row_h;
    g.sb = (rubraview_scrollbar_t){ .area = { w - pad * 0.5 - sbw, top, sbw, (double)rows * row_h }, .button = sbw, .total = (double)g.shown,
                                    .shown = (double)rows, .first = (double)g.scroll, .step = 1.0, .min_thumb = 24.0 * dpi };
    bool bar = rubraview_scrollbar_needed(&g.sb);
    double right = bar ? g.sb.area.x - 6.0 * dpi : w - pad, tx = pad + 44.0 * dpi + pic;
    rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ pad * 0.5, top - 1.0, w - pad, 1.0 }, DW_LINE, 0.0);
    g.nbox = 0;
    for (int32_t k = 0; k < rows && (size_t)(g.scroll + k) < g.shown; ++k) {
        size_t i = (size_t)(g.scroll + k);
        const rubraview_dupe_file_t *f = &g.files[i];
        double y = top + (double)k * row_h;
        bool first = i == 0 || g.files[i - 1].group != f->group;
        if (f->group % 2 == 0) rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ pad * 0.5, y, right - pad * 0.5, row_h }, THEMED(HOVER, 0x10FFFFFFu), 0.0);
        if (i == g.focus) rubraview_pal_render_stroke_rect(r, (rubraview_pal_rect_t){ pad * 0.5, y, right - pad * 0.5, row_h }, COLOR_TEXT, 1.0, 2.0 * dpi);
        rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ pad * 0.5, y, right - pad * 0.5, first ? 2.0 * dpi : 1.0 }, first ? THEMED(BORDER, 0xFF5A6675u) : DW_LINE, 0.0);
        rubraview_pal_rect_t b = { pad + 4.0 * dpi, y + (row_h - box) * 0.5, box, box };
        if (!f->gone) tick_box(b, f->keep, dpi);
        g.box[g.nbox] = b;
        g.box_row[g.nbox++] = i;
        rubraview_pal_rect_t fr = { pad + 34.0 * dpi, y + (row_h - pic) * 0.5, pic, pic };
        rubraview_pal_render_fill_rect(r, fr, THEMED(SURFACE_RAISED, 0xFF22262Cu), 3.0 * dpi);
        const dup_thumb_t *p = g.pics ? &g.pics[i] : NULL;
        if (p && p->texture) {
            int32_t tw = 0, th = 0;
            rubraview_pal_texture_size(p->texture, &tw, &th);
            double sc = tw > 0 && th > 0 ? fmin(pic / (double)tw, pic / (double)th) : 1.0;
            rubraview_pal_render_draw_texture(r, p->texture, rubraview_mat3x2_multiply(rubraview_mat3x2_scale(sc, sc),
                rubraview_mat3x2_translate(fr.x + (pic - tw * sc) * 0.5, fr.y + (pic - th * sc) * 0.5)), RUBRAVIEW_INTERP_LINEAR);
        } else rubraview_pal_render_draw_text(r, p && p->state == 3 ? rubraview_path_ext(cstr(f->path)) : PROVEN_LIT("..."), fr, 11.0 * dpi, DW_DIM, RUBRAVIEW_TEXT_CENTER);
        proven_u8str_view_t rel = rubraview_dupes_relative(cstr(g.root), cstr(f->path));
        uint32_t ink = f->gone ? THEMED(TEXT, 0x60E6E6E6u) : f->keep ? DW_TEXT : THEMED(TEXT_DIM, 0xFFB0A8A8u);
        if (right - tx > 0.0) rubraview_pal_render_draw_text(r, rel, (rubraview_pal_rect_t){ tx, y + 12.0 * dpi, right - tx - 110.0 * dpi, 22.0 * dpi }, 14.0 * dpi, ink, RUBRAVIEW_TEXT_LEFT);
        char when[64] = "", sz[32];
        if (f->mtime > 0) info_local_time(when, sizeof when, f->mtime);
        rubraview_picker_size_text(sz, sizeof sz, f->size);
        rubraview_fmt(line, sizeof line, T("{}  ·  changed {}"), PROVEN_ARG(sz), PROVEN_ARG(when));
        text(line, tx, y + 38.0 * dpi, right - tx - 110.0 * dpi, 20.0 * dpi, 12.0 * dpi, DW_DIM, RUBRAVIEW_TEXT_LEFT);
        text(f->gone ? T("removed") : f->keep ? T("stays") : T("goes"), right - 104.0 * dpi, y + 26.0 * dpi, 96.0 * dpi, 24.0 * dpi, 13.0 * dpi,
             f->gone ? THEMED(TEXT, 0x60E6E6E6u) : f->keep ? THEMED(SUCCESS, 0xFF7FC88Fu) : THEMED(DANGER, 0xFFE08A80u), RUBRAVIEW_TEXT_RIGHT);
        if (first) {
            rubraview_fmt(line, sizeof line, T("set {}"), PROVEN_ARG((size_t)f->group));
            text(line, right - 104.0 * dpi, y + 6.0 * dpi, 96.0 * dpi, 18.0 * dpi, 11.0 * dpi, DW_DIM, RUBRAVIEW_TEXT_RIGHT);
        }
    }
    if (g.state == ST_READY && g.shown == 0) {
        rubraview_pal_rect_t empty = { pad, top, fmax(0.0, right - pad), fmax(0.0, note_y - 4.0 * dpi - top) };
        rubraview_pal_render_draw_text(r, TU8("no files here are the same"), empty, 14.0 * dpi, DW_DIM, RUBRAVIEW_TEXT_CENTER);
    }
    if (bar) {
        rubraview_rect_t tr = rubraview_scrollbar_track(&g.sb), th = rubraview_scrollbar_thumb(&g.sb);
        rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ tr.x, tr.y, tr.width, tr.height }, THEMED(HOVER, 0x28FFFFFFu), sbw * 0.5);
        rubraview_pal_render_fill_rect(r, (rubraview_pal_rect_t){ th.x + 2.0 * dpi, th.y + 1.0 * dpi, th.width - 4.0 * dpi, th.height - 2.0 * dpi },
                                       rubraview_scrollbar_hit(&g.sb, g.px, g.py) != RUBRAVIEW_SCROLLBAR_NONE ? THEMED(TEXT_DIM, 0xE0909090u) : THEMED(TEXT_DIM, 0xB0808080u), sbw * 0.5 - 2.0 * dpi);
        for (int i = 0; i < 2; ++i) {
            rubraview_rect_t b = i == 0 ? rubraview_scrollbar_up(&g.sb) : rubraview_scrollbar_down(&g.sb);
            rubraview_pal_rect_t q = { b.x, b.y, b.width, b.height };
            rubraview_pal_render_fill_rect(r, q, THEMED(HOVER, 0x20FFFFFFu), 2.0 * dpi);
            rubraview_pal_render_draw_text(r, i == 0 ? PROVEN_LIT("\xE2\x96\xB2") : PROVEN_LIT("\xE2\x96\xBC"), q, b.width * 0.62, THEMED(TEXT, 0xE0F0F0F0u), RUBRAVIEW_TEXT_CENTER);
        }
    }
    if (!rubraview_pal_render_end(r)) {   /* the device is gone: its textures with it */
        pics_drop();
        g.dirty = true;
        pics_start(app);
    }
}

/* ---- handled ---- */

static void stop(void) {
    g.stopping = true;
    if (g.job) atomic_store(&g.job->watch.stop, true);
    g.dirty = true;
}

static void dupwin_toggle_row(size_t row) {
    if (row >= g.shown || g.files[row].gone) return;
    if (!rubraview_dupes_toggle(g.files, g.shown, row))
        say(T("one file of every set stays: tick another first"));
}

static void dupwin_range_select(size_t target, bool additive) {
    if (g.shown == 0 || target >= g.shown) return;
    if (g.anchor >= g.shown) {
        g.anchor = target;
        g.span_end = target;
        if (!g.files[target].gone) g.files[target].keep = true;
        return;
    }
    size_t nlo = g.anchor < target ? g.anchor : target;
    size_t nhi = g.anchor > target ? g.anchor : target;
    if (!additive && g.span_end < g.shown) {
        size_t olo = g.anchor < g.span_end ? g.anchor : g.span_end;
        size_t ohi = g.anchor > g.span_end ? g.anchor : g.span_end;
        for (size_t r = olo; r <= ohi; ++r) {
            if ((r < nlo || r > nhi) && !g.files[r].gone && g.files[r].keep)
                (void)rubraview_dupes_toggle(g.files, g.shown, r);
        }
    }
    for (size_t r = nlo; r <= nhi; ++r) {
        if (!g.files[r].gone) g.files[r].keep = true;
    }
    g.span_end = target;
}

static void press(app_state_t *app, double x, double y, uint32_t modifiers) {
    g.dirty = true;
    bool shift = (modifiers & RUBRAVIEW_MOD_SHIFT) != 0;
    bool ctrl = (modifiers & RUBRAVIEW_MOD_CTRL) != 0;
    int hit = -1;
    for (int i = 0; i < DW_BTNS; ++i) if (pal_rect_has(g.btn[i], x, y)) hit = i;
    if (hit == DW_REMOVE && g.state != ST_READY) { stop(); return; }
    if (hit == DW_CLOSE) { dup_window_close(app); return; }
    if (g.state != ST_READY) return;
    if (hit == DW_REMOVE) {
        if (rubraview_dupes_to_remove(g.files, g.shown, NULL) == 0) return;
        double now = rubraview_pal_time_now_seconds();
        if (g.confirm_until > now) { g.confirm_until = 0.0; remove_begin(app); }
        else g.confirm_until = now + DW_CONFIRM_SECONDS;
        return;
    }
    if (hit >= 0) {
        g.confirm_until = 0.0;
        if (hit == DW_SUB) { g.sub = !g.sub; search_start(app); }
        else if (hit == DW_LIST) g.list = !g.list;
        else { rubraview_dupes_keep(g.files, g.shown, hit == DW_NEWEST); g.span_end = SIZE_MAX; }
        return;
    }
    for (size_t k = 0; k < g.nbox; ++k) {
        rubraview_pal_rect_t b = g.box[k];
        double m = b.width * 0.5;   /* a finger's room round the box */
        if (!pal_rect_has((rubraview_pal_rect_t){ b.x - m, b.y - m, b.width + 2 * m, b.height + 2 * m }, x, y)) continue;
        g.confirm_until = 0.0;
        size_t row = g.box_row[k];
        if (row < g.shown) {
            if (shift) {
                if (g.anchor >= g.shown) g.anchor = g.focus < g.shown ? g.focus : row;
                dupwin_range_select(row, ctrl);
                g.focus = row;
            } else {
                dupwin_toggle_row(row);
                g.focus = g.anchor = row;
                g.span_end = SIZE_MAX;
            }
        }
        return;
    }
    if (g.row_h > 0.0 && y >= g.list_top && y < g.list_bottom && g.shown > 0) {
        size_t row = (size_t)(g.scroll + (int32_t)((y - g.list_top) / g.row_h));
        if (row < g.shown) {
            g.confirm_until = 0.0;
            if (shift) {
                if (g.anchor >= g.shown) g.anchor = g.focus < g.shown ? g.focus : row;
                dupwin_range_select(row, ctrl);
                g.focus = row;
            } else if (ctrl) {
                dupwin_toggle_row(row);
                g.focus = g.anchor = row;
                g.span_end = SIZE_MAX;
            } else {
                g.focus = g.anchor = row;
                g.span_end = SIZE_MAX;
            }
        }
    }
}

static void pics_step(void) {
    if (!g.thumbs || !g.pics) return;
    rubraview_thumb_result_t done;
    while (rubraview_pal_thumbs_take(g.thumbs, &done)) {
        if (done.index < g.shown) {
            dup_thumb_t *t = &g.pics[done.index];
            if (t->texture) rubraview_pal_texture_destroy(t->texture);
            t->texture = done.bgra ? rubraview_pal_texture_create_bgra(g.renderer, done.width, done.height) : NULL;
            if (t->texture && !rubraview_pal_texture_upload_bgra(t->texture, done.bgra, done.width * 4)) { rubraview_pal_texture_destroy(t->texture); t->texture = NULL; }
            t->state = t->texture ? 2 : 3;
            g.dirty = true;
        }
        rubraview_free(done.bgra);
    }
    if (g.state == ST_REMOVING) return;   /* none opened anew while files go */
    for (int32_t k = g.scroll + 2 * g.rows_shown; k >= g.scroll; --k) {   /* the newest asked is made first */
        if (k < 0 || (size_t)k >= g.shown || g.pics[k].state || g.files[k].gone) continue;
        g.pics[k].state = rubraview_pal_thumbs_request(g.thumbs, 1, (size_t)k, false, 1.0, cstr(g.files[k].path)) ? 1 : 3;
    }
}

size_t dupwin_pump(app_state_t *app) {
    size_t handled = 0;
    rubraview_window_event_t e;
    if (!g.open) return 0;
    static uint64_t drawn_at;
    uint64_t at = g.job ? atomic_load(&g.job->watch.done) + atomic_load(&g.job->listed) : 0;
    if (at != drawn_at) { drawn_at = at; g.dirty = true; }
    if (g.confirm_until > 0.0 && rubraview_pal_time_now_seconds() >= g.confirm_until) { g.confirm_until = 0.0; g.dirty = true; }
    if (g.job && InterlockedCompareExchange(&g.job->done, 0, 0)) {
        dup_job_t *j = g.job;
        g.job = NULL;
        handled++;
        if (j->what == JOB_SEARCH) searched(app, j);
        else verified(app, j);
    }
    while (g.open && rubraview_pal_window_poll_event(g.window, &e)) {
        handled++;
        switch (e.kind) {
            case RUBRAVIEW_WINDOW_EVENT_CLOSE: dup_window_close(app); return handled;
            case RUBRAVIEW_WINDOW_EVENT_RESIZE: rubraview_pal_render_resize(g.renderer, e.resize.width, e.resize.height); g.dirty = true; break;
            case RUBRAVIEW_WINDOW_EVENT_PAINT: g.dirty = true; break;
            case RUBRAVIEW_WINDOW_EVENT_MOUSE_WHEEL: g.scroll += e.mouse.wheel_delta > 0 ? -2 : 2; g.dirty = true; break;
            case RUBRAVIEW_WINDOW_EVENT_MOUSE_MOVE: g.px = e.mouse.x; g.py = e.mouse.y; g.dirty = true; break;
            case RUBRAVIEW_WINDOW_EVENT_MOUSE_UP: g.hold.part = RUBRAVIEW_SCROLLBAR_NONE; g.dirty = true; break;
            case RUBRAVIEW_WINDOW_EVENT_MOUSE_DOWN:
                if (e.mouse.button != RUBRAVIEW_MOUSE_LEFT) break;
                g.px = e.mouse.x; g.py = e.mouse.y;
                if (rubraview_scrollbar_needed(&g.sb) && rubraview_scrollbar_hit(&g.sb, g.px, g.py) != RUBRAVIEW_SCROLLBAR_NONE) {
                    g.scroll = (int32_t)lround(rubraview_scrollbar_press(&g.sb, &g.hold, g.px, g.py, rubraview_pal_time_now_seconds()));
                    g.dirty = true;
                } else press(app, g.px, g.py, e.mouse.modifiers);
                break;
            case RUBRAVIEW_WINDOW_EVENT_KEY_DOWN: {
                rubraview_key_combo_t combo = e.key.combo;
                if (key_is(combo, "Escape")) { if (g.state != ST_READY) stop(); else dup_window_close(app); }
                else if (!(combo.modifiers & (RUBRAVIEW_MOD_CTRL | RUBRAVIEW_MOD_ALT | RUBRAVIEW_MOD_SHIFT)) &&
                         key_is(combo, "Space") && g.state == ST_READY && g.shown > 0) {
                    size_t row = g.focus < g.shown ? g.focus : (g.anchor < g.shown ? g.anchor : 0);
                    g.confirm_until = 0.0;
                    dupwin_toggle_row(row);
                    g.focus = g.anchor = row;
                    g.span_end = SIZE_MAX;
                } else if (!(combo.modifiers & (RUBRAVIEW_MOD_CTRL | RUBRAVIEW_MOD_ALT)) && g.shown > 0) {
                    long page = g.rows_shown > 1 ? (long)g.rows_shown - 1 : 1, step = 0;
                    if (key_is(combo, "Up")) step = -1;
                    else if (key_is(combo, "Down")) step = +1;
                    else if (key_is(combo, "PageUp")) step = -page;
                    else if (key_is(combo, "PageDown")) step = +page;
                    else if (key_is(combo, "Home")) step = -(long)g.shown;
                    else if (key_is(combo, "End")) step = (long)g.shown;
                    if (step != 0) {
                        bool shift = (combo.modifiers & RUBRAVIEW_MOD_SHIFT) != 0;
                        if (shift && g.anchor >= g.shown) g.anchor = g.focus < g.shown ? g.focus : 0;
                        size_t next = rubraview_filewin_step(g.focus, g.focus, step, g.shown);
                        g.focus = next;
                        if ((int32_t)next < g.scroll) g.scroll = (int32_t)next;
                        else if (g.rows_shown > 0 && (int32_t)next >= g.scroll + g.rows_shown) g.scroll = (int32_t)next - g.rows_shown + 1;
                        if (shift && g.state == ST_READY) {
                            g.confirm_until = 0.0;
                            dupwin_range_select(next, false);
                        } else {
                            g.anchor = next;
                            g.span_end = SIZE_MAX;
                        }
                    }
                }
                g.dirty = true;
                break;
            }
            default: break;
        }
    }
    if (!g.open) return handled;
    if (g.hold.part != RUBRAVIEW_SCROLLBAR_NONE) {
        int32_t first = (int32_t)lround(rubraview_scrollbar_held(&g.sb, &g.hold, g.px, g.py, rubraview_pal_time_now_seconds()));
        if (first != g.scroll) { g.scroll = first; g.dirty = true; }
    }
    pics_step();
    return handled;
}
