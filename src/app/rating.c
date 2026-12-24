/*
 * RV-333 (R389, D-422): ratings beside the pictures, in XMP sidecars (rubraview/xmpside.h). A folder's sidecars are
 * read by a thread of their own when the folder is shown; a rating set is written at once, the picture never. A
 * picture moved, copied, renamed or recycled takes its sidecar along (the file jobs: fileop.c; the rest here).
 */
#include "app.h"
#include "rubraview/xmpside.h"
#include "rubraview/fileop.h"
#include "rubraview/fileprops.h"
#include "rubraview/pal/pal_shellverbs.h"
#include "rubraview/pal/pal_wide.h"
#include <windows.h>
#include <math.h>
#include <stdlib.h>

#define RT_PATH  2048
#define RT_FILES 200000u

typedef struct rt_item { char *key; int32_t rating; } rt_item_t;   /* key: the sidecar's name without ".xmp", ASCII lowered */

typedef struct rt_job {
    HANDLE thread;
    rubraview_window_t *wake;
    _Atomic bool stop, done;
    char dir[RT_PATH];
    rt_item_t *items;
    size_t n, cap;
} rt_job_t;

/* Two folders are kept: the file browser's and the viewer's. */
typedef struct rt_dir { char dir[RT_PATH]; rt_item_t *items; size_t n; bool known; uint32_t edits; rt_job_t *job; uint32_t job_edits; uint64_t used; } rt_dir_t;

static struct {
    rt_dir_t dirs[2];
    uint64_t clock;
    uint32_t picker_gen;
    bool picker_again;       /* read again: the folder was listed anew */
} g;

static void items_free(rt_item_t *items, size_t n) {
    for (size_t i = 0; i < n; ++i) rubraview_free(items[i].key);
    rubraview_free(items);
}

static int by_key(const void *a, const void *b) { return rubraview_cstr_cmp(((const rt_item_t *)a)->key, ((const rt_item_t *)b)->key); }

static bool item_add(rt_item_t **items, size_t *n, size_t *cap, proven_u8str_view_t key, int32_t rating) {
    if (*n == *cap) {
        size_t more = *cap ? *cap * 2 : 64;
        rt_item_t *grown = rubraview_realloc(rubraview_mem_mut(*items, more * sizeof *grown));
        if (!grown) return false;
        *items = grown;
        *cap = more;
    }
    char *k = rubraview_strndup_view(key);
    if (!k) return false;
    for (char *p = k; *p; ++p) *p = rubraview_ascii_lower(*p);
    (*items)[(*n)++] = (rt_item_t){ k, rating };
    return true;
}

/* A sidecar's text, at most the size we read; NULL when it cannot be had. `missing`: there is none. */
static char *text_read(const wchar_t *w, size_t *size, bool *missing) {
    *missing = false;
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        *missing = e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
        return NULL;
    }
    LARGE_INTEGER n;
    char *out = NULL;
    DWORD got = 0;
    if (GetFileSizeEx(h, &n) && n.QuadPart <= RUBRAVIEW_XMPSIDE_MAX && (out = rubraview_alloc((size_t)n.QuadPart + 1)) != NULL) {
        if (!ReadFile(h, out, (DWORD)n.QuadPart, &got, NULL) || got != (DWORD)n.QuadPart) { rubraview_free(out); out = NULL; }
        else { out[got] = '\0'; *size = got; }
    }
    CloseHandle(h);
    return out;
}

static DWORD WINAPI job_main(void *arg) {
    rt_job_t *j = arg;
    wchar_t w[RT_PATH], f[RT_PATH + 300];
    if (rubraview_pal_path_wide(cstr(j->dir), w, RT_PATH)) {
        bool remote = rubraview_pal_net_is_remote(cstr(j->dir));
        bool dir_paced = false;
        double dir_t0 = 0.0;
        if (remote) {
            if (!iogov_rt_pace_bg_atomic(&j->stop, 3)) {
                atomic_store(&j->done, true);
                rubraview_pal_window_wake(j->wake);
                return 0;
            }
            dir_paced = true;
            dir_t0 = rubraview_pal_time_now_seconds();
        }
        size_t n = rubraview_wlen(w);
        while (n && (w[n - 1] == L'\\' || w[n - 1] == L'/')) w[--n] = 0;
        rubraview_wfmt(f, RT_PATH + 300, "{}\\*.xmp", PROVEN_ARG(rubraview_wide_view(w)));
        WIN32_FIND_DATAW d;
        HANDLE h = FindFirstFileExW(f, FindExInfoBasic, &d, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
        DWORD none = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
        if (dir_paced) {   /* a folder with no sidecar in it is no error */
            iogov_rt_release(3, (rubraview_pal_time_now_seconds() - dir_t0) * 1000.0, 0,
                             h != INVALID_HANDLE_VALUE || none == ERROR_FILE_NOT_FOUND || none == ERROR_NO_MORE_FILES);
        }
        if (h != INVALID_HANDLE_VALUE) {
            do {
                /* a folder, a link, or one that is only online (reading it would fetch it) */
                if (d.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE | 0x00040000u | 0x00400000u)) continue;
                char name[MAX_PATH * 4];
                if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, d.cFileName, -1, name, sizeof name, NULL, NULL) <= 0) continue;
                proven_u8str_view_t v = cstr(name);
                if (!rubraview_xmpside_is(v)) continue;   /* "a.xmpx" answers to *.xmp by its short name */
                if (!iogov_rt_pace_bg_atomic(&j->stop, 3)) break;
                rubraview_wfmt(f, RT_PATH + 300, "{}\\{}", PROVEN_ARG(rubraview_wide_view(w)), PROVEN_ARG(rubraview_wide_view(d.cFileName)));
                size_t size = 0;
                bool missing;
                double t0 = rubraview_pal_time_now_seconds();
                char *text = text_read(f, &size, &missing);
                iogov_rt_release(3, (rubraview_pal_time_now_seconds() - t0) * 1000.0, (uint64_t)size, text != NULL || missing);
                int32_t r;
                bool ok = text && rubraview_xmpside_read(rubraview_bytes_view(text, size), &r) && r != RUBRAVIEW_RATING_NONE;
                rubraview_free(text);
                v.size -= 4;
                if (ok && !item_add(&j->items, &j->n, &j->cap, v, r)) break;
            } while (!atomic_load(&j->stop) && j->n < RT_FILES && FindNextFileW(h, &d));
            FindClose(h);
        }
    }
    if (j->n > 1) qsort(j->items, j->n, sizeof *j->items, by_key);
    atomic_store(&j->done, true);
    rubraview_pal_window_wake(j->wake);
    return 0;
}

static void job_free(rt_job_t *j, bool with_items) {
    if (!j) return;
    atomic_store(&j->stop, true);
    iogov_rt_wake_all();   /* one waiting for its turn at the disk ends now */
    if (j->thread) { WaitForSingleObject(j->thread, INFINITE); CloseHandle(j->thread); }
    if (with_items) items_free(j->items, j->n);
    rubraview_free(j);
}

static bool real_dir(proven_u8str_view_t dir) {
    return dir.size > 0 && dir.size < RT_PATH && !rubraview_picker_is_places(dir) && !rubraview_picker_is_recent(dir) && !rubraview_picker_is_desktop(dir);
}

static rt_dir_t *dir_find(proven_u8str_view_t dir) {
    for (size_t i = 0; i < 2; ++i) if (g.dirs[i].dir[0] && rubraview_path_same(cstr(g.dirs[i].dir), dir)) return &g.dirs[i];
    return NULL;
}

/* A folder's ratings asked for: read when they are not known, or `again`. */
static rt_dir_t *dir_want(app_state_t *app, proven_u8str_view_t dir, bool again) {
    if (!real_dir(dir)) return NULL;
    rt_dir_t *d = dir_find(dir);
    if (!d) {
        d = g.dirs[0].used <= g.dirs[1].used ? &g.dirs[0] : &g.dirs[1];
        job_free(d->job, true);
        items_free(d->items, d->n);
        *d = (rt_dir_t){ 0 };
        proven_sys_mem_copy(d->dir, dir.ptr, dir.size);
        again = true;
    }
    d->used = ++g.clock;
    if (!again || d->job) return d;
    rt_job_t *j = rubraview_alloc_zero(1, sizeof *j);
    if (!j) return d;
    proven_sys_mem_copy(j->dir, d->dir, sizeof j->dir);
    j->wake = app->window;
    d->job_edits = d->edits;
    d->job = j;
    j->thread = CreateThread(NULL, 0, job_main, j, 0, NULL);
    if (!j->thread) { rubraview_free(j); d->job = NULL; }
    return d;
}

static const rt_item_t *item_find(const rt_dir_t *d, proven_u8str_view_t key) {
    char low[MAX_PATH * 4];
    if (d->n == 0 || key.size >= sizeof low) return NULL;
    for (size_t i = 0; i < key.size; ++i) low[i] = rubraview_ascii_lower((char)key.ptr[i]);
    low[key.size] = '\0';
    rt_item_t want = { low, 0 };
    return bsearch(&want, d->items, d->n, sizeof *d->items, by_key);
}

int32_t rating_of(proven_u8str_view_t path) {
    if (!rubraview_xmpside_carrier(path)) return 0;
    const rt_dir_t *d = dir_find(rubraview_path_dirname(path));
    if (!d || d->n == 0) return 0;
    proven_u8str_view_t name = rubraview_path_basename(path), stem = name;
    stem.size -= rubraview_path_ext(name).size;
    const rt_item_t *it = item_find(d, stem);
    if (!it) it = item_find(d, name);
    return it ? it->rating : 0;
}

/* The rating known at once, before the folder is read again. */
static void item_set(proven_u8str_view_t dir, proven_u8str_view_t key, int32_t rating) {
    rt_dir_t *d = dir_find(dir);
    if (!d) return;
    d->edits++;
    const rt_item_t *it = item_find(d, key);
    if (it) { ((rt_item_t *)it)->rating = rating; return; }
    size_t cap = d->n;
    if (item_add(&d->items, &d->n, &cap, key, rating) && d->n > 1) qsort(d->items, d->n, sizeof *d->items, by_key);
}

static bool path_of_page(app_state_t *app, proven_u8str_view_t *path) {
    *path = current_file_path(app);
    return path->size > 0 && rubraview_xmpside_carrier(*path);
}

void rating_pump(app_state_t *app) {
    if (app->picker_open && !app->picker_in_book && g.picker_gen != app->picker_generation) {
        g.picker_gen = app->picker_generation;
        (void)dir_want(app, app->picker_dir, true);
    } else if (!app->picker_open) {
        proven_u8str_view_t path;
        if (path_of_page(app, &path)) (void)dir_want(app, rubraview_path_dirname(path), false);
    }
    for (size_t i = 0; i < 2; ++i) {
        rt_dir_t *d = &g.dirs[i];
        if (!d->job || !atomic_load(&d->job->done)) continue;
        rt_job_t *j = d->job;
        d->job = NULL;
        if (d->job_edits != d->edits) {   /* one was set meanwhile: what was read may be older */
            job_free(j, true);
            (void)dir_want(app, cstr(d->dir), true);
            continue;
        }
        items_free(d->items, d->n);
        d->items = j->items;
        d->n = j->n;
        d->known = true;
        job_free(j, false);
        if (app->picker_open && rubraview_path_same(app->picker_dir, cstr(d->dir))) rating_changed(app);
        else update_window_title(app);
        /* Drawn again, once. The browser's own flag is let go only while the browser is up: set for the viewer it kept
           every pass drawing for as long as the program ran (RV-398). */
        if (app->picker_open) app->picker_thumbs_arrived = true;
        else app->media_new_picture = true;
    }
}

/* What is shown by rating is put right. */
void rating_changed(app_state_t *app) {
    int32_t min;
    proven_u8str_view_t rest;
    int key = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort"))) - 1;
    bool filtered = rubraview_rating_filter(cstr(app->picker_filter), &min, &rest);
    if (app->picker_open && !app->picker_in_book && !app->rename_active && (key == RUBRAVIEW_PICKER_SORT_RATING || filtered)) picker_resort(app);
    update_window_title(app);
}

void rating_free(void) {
    for (size_t i = 0; i < 2; ++i) { job_free(g.dirs[i].job, true); items_free(g.dirs[i].items, g.dirs[i].n); }
    proven_sys_mem_set(&g, 0, sizeof g);
}

size_t rating_text(char *buf, size_t cap, int32_t rating) {
    if (cap < 16) return 0;
    size_t n = 0;
    if (rating < 0) { proven_sys_mem_copy(buf, "\xE2\x9C\x95", 3); n = 3; }
    for (int32_t i = 0; i < rating && i < RUBRAVIEW_RATING_MAX; ++i) { proven_sys_mem_copy(buf + n, "\xE2\x98\x85", 3); n += 3; }
    buf[n] = '\0';
    return n;
}

/* The old sidecar or the new one, never half of one: another program's work may be in it, so nothing is written in place. */
static bool side_put(const char *side, const char *text, size_t n) {
    char temp[RT_PATH + 32];
    int k = rubraview_fmt(temp, sizeof temp, "{}.rvnew-{}", PROVEN_ARG(side), PROVEN_ARG((unsigned long)GetTickCount()));
    if (k <= 0 || (size_t)k >= sizeof temp || rubraview_pal_fs_exists(cstr(temp))) return false;
    if (rubraview_pal_fs_write_file(cstr(temp), rubraview_bytes_view(text, n)) && rubraview_pal_fs_replace(cstr(temp), cstr(side))) return true;
    (void)rubraview_pal_fs_delete(cstr(temp));
    return false;
}

/* 1 written, 0 nothing to do, -1 refused with `why`. */
static int rate_file(proven_u8str_view_t path, int32_t rating, const char **why) {
    char side[RT_PATH], whole[RT_PATH];
    wchar_t w[RT_PATH];
    *why = T("the rating could not be written there");
    if (!rubraview_xmpside_name(path, false, side, sizeof side) || !rubraview_xmpside_name(path, true, whole, sizeof whole)) return -1;
    size_t size = 0;
    bool missing = false;
    char *text = rubraview_pal_path_wide(cstr(side), w, RT_PATH) ? text_read(w, &size, &missing) : NULL;
    if (!text && missing && rubraview_pal_path_wide(cstr(whole), w, RT_PATH)) {   /* darktable's, when it is the one there */
        bool none = false;
        text = text_read(w, &size, &none);
        if (text || !none) proven_sys_mem_copy(side, whole, sizeof side);
        missing = none;
    }
    if (!text && !missing) return -1;   /* there, and not readable (or too large): never replaced */
    if (text && size == 0) { rubraview_free(text); *why = T("its .xmp file is not one the viewer can read: it was left as it is"); return -1; }
    int32_t was = RUBRAVIEW_RATING_NONE;
    if (text && !rubraview_xmpside_read(rubraview_bytes_view(text, size), &was)) {
        rubraview_free(text);
        *why = T("its .xmp file is not one the viewer can read: it was left as it is");
        return -1;
    }
    if (was == rating || (rating == 0 && was == RUBRAVIEW_RATING_NONE)) { rubraview_free(text); return 0; }
    size_t n = 0;
    char *out = rubraview_xmpside_write(text ? rubraview_bytes_view(text, size) : (proven_u8str_view_t){0}, rating, &n);
    rubraview_free(text);
    bool ok = out && side_put(side, out, n);
    rubraview_free(out);
    if (!ok) return -1;
    proven_u8str_view_t name = rubraview_path_basename(cstr(side));
    name.size -= 4;
    item_set(rubraview_path_dirname(cstr(side)), name, rating);
    return 1;
}

static void rate_say(app_state_t *app, int32_t rating, size_t count) {
    char stars[32], line[128];
    rating_text(stars, sizeof stars, rating);
    const char *word = rating < 0 ? T("rejected") : rating == 0 ? T("no rating") : stars;
    int n = count > 1 ? rubraview_fmt(line, sizeof line, "{}  ({})", PROVEN_ARG(word), PROVEN_ARG(count)) : rubraview_fmt(line, sizeof line, "{}", PROVEN_ARG(word));
    if (n > 0) osd_say(app, rubraview_bytes_view(line, (size_t)n));
}

/* The picture on screen. */
void rating_set(app_state_t *app, int32_t rating) {
    proven_u8str_view_t path;
    if (!path_of_page(app, &path)) { osd_say(app, TU8("only a picture file can be rated")); return; }
    if (app->key_repeat) return;
    const char *why;
    if (rate_file(path, rating, &why) < 0) { osd_say(app, cstr(why)); return; }
    rate_say(app, rating, 1);
    rating_changed(app);
    app->info_key = -1;   /* its row again */
    if (rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("rate_next")) > 0.5) next_spread(app);
}

/* The file browser's: the ticked, else the one in focus. */
void rating_set_picked(app_state_t *app, int32_t rating) {
    if (app->picker_in_book || app->key_repeat) return;
    if (picker_picked_count(app) == 0 && app->picker_alone == SIZE_MAX) picker_act_alone(app, app->picker.focus);   /* R395: where the arrows went counts too */
    rubraview_fs_entry_t *entries = NULL;
    size_t n = picker_picked_entries(app, &entries), done = 0, failed = 0;
    const char *why = NULL;
    for (size_t i = 0; i < n; ++i) {
        if (entries[i].is_directory || !rubraview_xmpside_carrier(entries[i].path)) continue;
        if (rate_file(entries[i].path, rating, &why) < 0) failed++;
        else done++;
    }
    if (done + failed == 0) { osd_say(app, TU8("only a picture file can be rated")); return; }
    if (failed && done == 0) osd_say(app, cstr(why));
    else if (failed) {
        char line[128];
        int k = rubraview_fmt(line, sizeof line, T("{} rated, {} could not be"), PROVEN_ARG(done), PROVEN_ARG(failed));
        if (k > 0) osd_say(app, rubraview_bytes_view(line, (size_t)k));
    }   /* all of them: the stars in the list say it (R395) */
    rating_changed(app);
}

bool rating_of_action(proven_u8str_view_t action, int32_t *rating) {
    if (proven_u8str_view_eq(action, PROVEN_LIT("rate_0"))) *rating = 0;
    else if (proven_u8str_view_eq(action, PROVEN_LIT("rate_1"))) *rating = 1;
    else if (proven_u8str_view_eq(action, PROVEN_LIT("rate_2"))) *rating = 2;
    else if (proven_u8str_view_eq(action, PROVEN_LIT("rate_3"))) *rating = 3;
    else if (proven_u8str_view_eq(action, PROVEN_LIT("rate_4"))) *rating = 4;
    else if (proven_u8str_view_eq(action, PROVEN_LIT("rate_5"))) *rating = 5;
    else if (proven_u8str_view_eq(action, PROVEN_LIT("rate_reject"))) *rating = RUBRAVIEW_RATING_REJECT;
    else return false;
    return true;
}

/* ---- what a file's sidecar does when the file moved, was copied, renamed or removed (after it did) ---- */

typedef struct { proven_u8str_view_t name; bool found; } shared_t;
static void shared_one(void *user, const char *name) {
    shared_t *s = user;
    if (rubraview_xmpside_shares(s->name, cstr(name))) s->found = true;
}

static void follow_one(app_state_t *app, const char *from, const char *to, rubraview_xmpside_deed_t deed, bool shared, bool for_good, uint32_t batch) {
    rubraview_xmpside_travel_t t = rubraview_xmpside_travels(deed, shared);
    if (t == RUBRAVIEW_XMPSIDE_STAYS) return;
    const rubraview_fileop_fs_t *fs = rubraview_pal_fileop_fs();
    rubraview_file_action_t a = { .op = RUBRAVIEW_FILE_OP_RECYCLE, .batch = batch, .sidecar = true };
    bool ok;
    if (deed == RUBRAVIEW_XMPSIDE_REMOVE) {
        ok = for_good ? rubraview_pal_fs_delete(cstr(from)) : rubraview_pal_fs_recycle(cstr(from));
        if (ok && (for_good || rubraview_pal_fs_recycle_was_delete())) return;   /* nothing to bring back: the picture's purge says so */
    } else if (rubraview_pal_fs_exists(cstr(to))) {
        /* the same one is there (a raw file and its JPEG moved one after the other): this one goes; another is left */
        if (deed != RUBRAVIEW_XMPSIDE_MOVE || t != RUBRAVIEW_XMPSIDE_GOES || fs->same_bytes(fs->ctx, from, to) != 1) {
            app_log(app, "file", TU8("a sidecar of that name is there: it was left"));
            return;
        }
        ok = rubraview_pal_fs_recycle(cstr(from));
        if (ok && rubraview_pal_fs_recycle_was_delete()) return;
    } else {
        bool moves = deed == RUBRAVIEW_XMPSIDE_MOVE && t == RUBRAVIEW_XMPSIDE_GOES;
        ok = moves ? rubraview_pal_fs_move(cstr(from), cstr(to)) : rubraview_pal_fs_copy(cstr(from), cstr(to));
        a.op = moves ? RUBRAVIEW_FILE_OP_MOVE : RUBRAVIEW_FILE_OP_COPY;
        a.target_path = app_keep(app, cstr(to));
    }
    if (!ok) { app_log(app, "file", TU8("a picture's .xmp file could not go with it: it is where it was")); return; }
    a.source_path = app_keep(app, cstr(from));
    if (batch) app_undo_push(app, a);
}

static void follow(app_state_t *app, proven_u8str_view_t from, proven_u8str_view_t to, rubraview_xmpside_deed_t deed, bool for_good, uint32_t batch) {
    if (!rubraview_xmpside_carrier(from) || (deed != RUBRAVIEW_XMPSIDE_REMOVE && !rubraview_xmpside_carrier(to))) return;
    const rubraview_fileop_fs_t *fs = rubraview_pal_fileop_fs();
    for (int whole = 0; whole < 2; ++whole) {
        char a[RT_PATH], b[RT_PATH] = "";
        rubraview_fileop_stat_t s = { 0 };
        if (!rubraview_xmpside_name(from, whole, a, sizeof a) || !fs->stat(fs->ctx, a, &s) || !s.exists || s.is_dir || s.is_link) continue;
        if (deed != RUBRAVIEW_XMPSIDE_REMOVE) {
            if (!rubraview_xmpside_name(to, whole, b, sizeof b)) continue;
            if (rubraview_path_same(cstr(a), cstr(b))) continue;   /* only the extension changed */
        }
        bool shared = false;
        if (!whole) {
            shared_t sh = { rubraview_path_basename(from), false };
            char dir[RT_PATH];
            proven_u8str_view_t d = rubraview_path_dirname(from);
            if (d.size == 0 || d.size >= sizeof dir) continue;
            proven_sys_mem_copy(dir, d.ptr, d.size);
            dir[d.size] = '\0';
            shared = !fs->list(fs->ctx, dir, shared_one, &sh) || sh.found;
        }
        follow_one(app, a, b, deed, shared, for_good, batch);
    }
}

void sidecar_moved(app_state_t *app, proven_u8str_view_t from, proven_u8str_view_t to, uint32_t batch) { follow(app, from, to, RUBRAVIEW_XMPSIDE_MOVE, false, batch); }
void sidecar_copied(app_state_t *app, proven_u8str_view_t from, proven_u8str_view_t to, uint32_t batch) { follow(app, from, to, RUBRAVIEW_XMPSIDE_COPY, false, batch); }
void sidecar_removed(app_state_t *app, proven_u8str_view_t path, bool for_good, uint32_t batch) { follow(app, path, PROVEN_LIT(""), RUBRAVIEW_XMPSIDE_REMOVE, for_good, batch); }

/* ---- the rating inside the file (Windows' System.Rating), for the Information window: apart from ours (R389.5) ----
   Read and written by the properties window's child (RV-281), which holds whatever property handler is installed. */

#define FR_SECONDS 20.0
static struct { char path[RT_PATH]; uint32_t ticket; double asked; bool waiting, writing, has, editable, failed, due; int32_t stars; } fr;
static struct { uint32_t ticket; double asked; bool out; } fr_old;   /* a child still at work on a file left behind: no other is started until it is done */

static void fr_forget(void) { if (fr.waiting) rubraview_pal_shellhost_forget(fr.ticket); fr.waiting = fr.writing = false; }
static void fr_leave(void) {
    if (fr.waiting) { fr_old.ticket = fr.ticket; fr_old.asked = fr.asked; fr_old.out = true; }
    fr.waiting = fr.writing = false;
}

/* The shell parses no '/': the viewer's paths may hold one (the folder as it was given, then "/name"). */
static const char *fr_shell_path(void) {
    static char out[RT_PATH];
    size_t i = 0;
    for (; fr.path[i]; ++i) out[i] = fr.path[i] == '/' ? '\\' : fr.path[i];
    out[i] = '\0';
    return out;
}

static void fr_ask(void) {
    const char *paths[1] = { fr_shell_path() };
    fr.waiting = rubraview_pal_shellhost_ask("props-read", paths, 1, (proven_u8str_view_t){0}, &fr.ticket);
    fr.asked = rubraview_pal_time_now_seconds();
}

/* The picture the Information window is of; "" for none. */
void rating_file_show(proven_u8str_view_t path) {
    if (path.size >= sizeof fr.path) path.size = 0;
    if (path.size > 0 && proven_u8str_view_eq(path, cstr(fr.path))) return;
    fr_leave();
    proven_sys_mem_set(&fr, 0, sizeof fr);
    if (path.size == 0) return;
    proven_sys_mem_copy(fr.path, path.ptr, path.size);
    fr.due = true;   /* asked when the page has rested: pages turned fast start no process each */
    fr.asked = rubraview_pal_time_now_seconds();
}

/* 0 no row (not known yet, or the kind keeps none), 1 shown, 2 shown and changeable. */
int rating_file_row(int32_t *stars, bool *writing, bool *failed) {
    *stars = fr.stars;
    *writing = fr.writing;
    *failed = fr.failed;
    return !fr.has ? 0 : fr.editable ? 2 : 1;
}

bool rating_file_set(int32_t stars) {
    if (!fr.has || !fr.editable || fr.waiting) return false;
    char line[160], value[16];
    const char *paths[1] = { fr_shell_path() };
    rubraview_fmt(value, sizeof value, "{}", PROVEN_ARG((int)rubraview_props_rating_value(stars)));
    if (!rubraview_props_change_line("System.Rating", value, line, sizeof line)) return false;
    fr.failed = false;
    fr.waiting = fr.writing = rubraview_pal_shellhost_ask("props-write", paths, 1, cstr(line), &fr.ticket);
    fr.asked = rubraview_pal_time_now_seconds();
    return fr.waiting;
}

/* True when what the window shows has changed. */
bool rating_file_poll(void) {
    if (fr_old.out) {
        char *late = NULL;
        size_t ln = 0;
        if (rubraview_pal_shellhost_answer(fr_old.ticket, &late, &ln) == 1) { rubraview_free(late); fr_old.out = false; }
        else if (rubraview_pal_time_now_seconds() - fr_old.asked >= FR_SECONDS) { rubraview_pal_shellhost_forget(fr_old.ticket); fr_old.out = false; }
    }
    if (fr.due && !fr_old.out && rubraview_pal_time_now_seconds() - fr.asked >= 0.5) { fr.due = false; fr_ask(); }
    if (!fr.waiting) return false;
    char *text = NULL;
    size_t n = 0;
    if (rubraview_pal_shellhost_answer(fr.ticket, &text, &n) != 1) {
        if (rubraview_pal_time_now_seconds() - fr.asked < FR_SECONDS) return false;
        bool was = fr.writing;
        fr_forget();
        fr.failed = was;
        return was;
    }
    fr.waiting = false;
    if (fr.writing) {
        fr.writing = false;
        fr.failed = n == 0 || rubraview_cstr_str(text, "fail") != NULL;
        rubraview_free(text);
        fr_ask();   /* what the file says now, not what was asked for */
        return true;
    }
    rubraview_props_row_t *rows = rubraview_alloc_zero(256, sizeof *rows);
    size_t count = rows ? rubraview_props_rows_read(rubraview_bytes_view(text, n), rows, 256) : 0;
    fr.has = false;
    for (size_t i = 0; i < count; ++i) {
        if (!(rows[i].flags & RUBRAVIEW_PROPS_ROW_RATING)) continue;
        fr.has = true;
        fr.editable = (rows[i].flags & RUBRAVIEW_PROPS_ROW_EDITABLE) != 0;
        fr.stars = rubraview_props_rating_stars((int32_t)rubraview_parse_long(rows[i].value, NULL, 10));
        break;
    }
    rubraview_free(rows);
    rubraview_free(text);
    return true;
}
