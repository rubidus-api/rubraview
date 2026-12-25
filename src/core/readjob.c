/* RV-392 (R437): one reading off the UI thread at a time, its result taken only when it is still wanted (readjob.h). */
#include "rubraview/readjob.h"
#include "rubraview/memory.h"
#include "rubraview/path.h"
#include "rubraview/pagesource.h"
#include "rubraview/glob.h"
#include "rubraview/sort.h"
#include "rubraview/stream.h"

uint32_t rubraview_readjob_begin(rubraview_readjob_t *rj, double now) {
    if (!rj) return 0;
    rj->generation++;
    if (rj->generation == 0) rj->generation = 1;   /* 0 is never a reading */
    rj->reading = true;
    rj->started = now;
    return rj->generation;
}

bool rubraview_readjob_cancel(rubraview_readjob_t *rj) {
    if (!rj || !rj->reading) return false;
    rj->reading = false;
    rj->generation++;   /* its result, when it comes, is of no reading asked */
    if (rj->generation == 0) rj->generation = 1;
    return true;
}

bool rubraview_readjob_take(rubraview_readjob_t *rj, uint32_t generation) {
    if (!rj || !rj->reading || generation == 0 || generation != rj->generation) return false;
    rj->reading = false;
    return true;
}

int32_t rubraview_readjob_seconds(const rubraview_readjob_t *rj, double now) {
    if (!rj || !rj->reading || now <= rj->started) return 0;
    return (int32_t)(now - rj->started);
}

static proven_u8str_view_t copy_text(proven_arena_t *arena, proven_u8str_view_t text, bool *ok) {
    proven_result_mem_mut_t res = proven_arena_alloc(arena, text.size + 1);
    if (!proven_is_ok(res.err)) { *ok = false; return (proven_u8str_view_t){ 0 }; }
    if (text.size) proven_sys_mem_copy(res.value.ptr, text.ptr, text.size);
    res.value.ptr[text.size] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)res.value.ptr, .size = text.size };
}

bool rubraview_readjob_probe_first(bool remote, proven_u8str_view_t root, proven_u8str_view_t was_root) {
    return remote && (root.size == 0 || was_root.size == 0 || !rubraview_path_same(root, was_root));
}

bool rubraview_readjob_probe_after(bool unc, bool reached, bool probed, size_t listed, bool stopped) {
    return unc && !reached && !probed && listed == 0 && !stopped;
}

rubraview_read_net_t rubraview_readjob_after_probe(rubraview_net_reach_t probed) {
    switch (probed) {
        case RUBRAVIEW_NET_NOT_UNC: case RUBRAVIEW_NET_OPEN: case RUBRAVIEW_NET_LOGGED_IN: return RUBRAVIEW_READ_NET_SHOW;
        case RUBRAVIEW_NET_ASK: return RUBRAVIEW_READ_NET_SIGN_IN;
        case RUBRAVIEW_NET_CANCELLED: case RUBRAVIEW_NET_NOT_FOUND: case RUBRAVIEW_NET_FAILED: default: return RUBRAVIEW_READ_NET_SAY;
    }
}

rubraview_fs_listing_t rubraview_fs_listing_copy(proven_arena_t *arena, const rubraview_fs_listing_t *from) {
    rubraview_fs_listing_t none = { 0 };
    if (!arena || !from || from->count == 0 || !from->entries) return none;
    proven_result_mem_mut_t res = proven_arena_alloc(arena, from->count * sizeof(rubraview_fs_entry_t));
    if (!proven_is_ok(res.err)) return none;
    rubraview_fs_entry_t *e = (rubraview_fs_entry_t *)(void *)res.value.ptr;
    bool ok = true;
    for (size_t i = 0; i < from->count && ok; ++i) {
        const rubraview_fs_entry_t *s = &from->entries[i];
        e[i] = *s;
        e[i].path = copy_text(arena, s->path, &ok);
        bool inside = s->name.size <= s->path.size && s->name.ptr >= s->path.ptr &&
                      s->name.ptr + s->name.size <= s->path.ptr + s->path.size;
        if (inside && ok) e[i].name = (proven_u8str_view_t){ .ptr = e[i].path.ptr + (s->name.ptr - s->path.ptr), .size = s->name.size };
        else if (ok) e[i].name = copy_text(arena, s->name, &ok);
    }
    if (!ok) return none;
    return (rubraview_fs_listing_t){ .entries = e, .count = from->count };
}

/* ---- RV-392 P2 (R438): paths walked for a list ---- */

static bool walk_stopped(const rubraview_walk_t *w) { return w->stop && atomic_load(w->stop); }

static bool walk_push(rubraview_walk_t *w, const rubraview_fs_entry_t *e) {
    if (w->n >= w->max) { w->capped = true; return false; }
    if (w->n == w->cap) {
        size_t cap = w->cap ? w->cap * 2 : 256;
        rubraview_fs_entry_t *grown = (rubraview_fs_entry_t *)rubraview_realloc(rubraview_mem_mut(w->entries, cap * sizeof *grown));
        if (!grown) { w->capped = true; return false; }
        w->entries = grown;
        w->cap = cap;
    }
    w->entries[w->n++] = *e;
    if (w->found) atomic_fetch_add(w->found, 1);
    return true;
}

static void walk_folder(rubraview_walk_t *w, proven_u8str_view_t dir, int32_t level) {
    if (walk_stopped(w) || w->capped) return;
    if (w->arena->backing.size - w->arena->offset < w->spare) { w->capped = true; return; }
    rubraview_fs_listing_t listing = rubraview_pal_fs_list_dir_watched(w->arena, dir, w->stop, NULL);
    for (size_t i = 0; i < listing.count && !walk_stopped(w) && !w->capped; ++i) {
        const rubraview_fs_entry_t *e = &listing.entries[i];
        if (e->is_directory) { if (level < w->depth) walk_folder(w, e->path, level + 1); continue; }
        if (rubraview_path_is_mac_sidecar(e->path)) continue;   /* RV-403 */
        (void)walk_push(w, e);
    }
}

/* Stable: folder by folder, each part natural, a level's files before its folders. */
static void sort_by_path(rubraview_fs_entry_t *e, size_t n) {
    if (n < 2) return;
    rubraview_fs_entry_t *tmp = (rubraview_fs_entry_t *)rubraview_malloc_product(n, sizeof *tmp, 1);
    if (!tmp) return;
    for (size_t width = 1; width < n; width *= 2) {
        for (size_t lo = 0; lo < n; lo += 2 * width) {
            size_t mid = lo + width < n ? lo + width : n, hi = lo + 2 * width < n ? lo + 2 * width : n;
            size_t a = lo, b = mid, k = lo;
            while (a < mid && b < hi) tmp[k++] = rubraview_path_natcmp(e[b].path, e[a].path) < 0 ? e[b++] : e[a++];
            while (a < mid) tmp[k++] = e[a++];
            while (b < hi) tmp[k++] = e[b++];
        }
        proven_sys_mem_copy(e, tmp, n * sizeof *e);
    }
    rubraview_free(tmp);
}

void rubraview_walk_paths(rubraview_walk_t *w, const proven_u8str_view_t *paths, size_t count) {
    if (!w || !w->arena) return;
    for (size_t i = 0; i < count && !walk_stopped(w) && !w->capped; ++i) {
        if (rubraview_stream_is_address(paths[i])) {   /* RV-157: a station, not asked about */
            rubraview_fs_entry_t e = { .name = paths[i], .path = paths[i] };
            (void)walk_push(w, &e);
            continue;
        }
        rubraview_fs_entry_t e;
        if (!rubraview_pal_fs_stat(w->arena, paths[i], &e)) continue;
        if (e.is_directory && w->files_only) continue;
        if (!e.is_directory) { e.name = rubraview_path_basename(e.path); (void)walk_push(w, &e); continue; }
        size_t from = w->n;
        walk_folder(w, e.path, 0);
        sort_by_path(w->entries + from, w->n - from);
    }
}

void rubraview_walk_list(rubraview_walk_t *w, proven_u8str_view_t list_path, const rubraview_playlist_t *list,
                         size_t *missing, size_t *stations) {
    size_t lost = 0, heard = 0;
    if (w && w->arena && list) {
        proven_u8str_view_t dir = rubraview_path_dirname(list_path);
        for (size_t i = 0; i < list->count && !walk_stopped(w) && !w->capped; ++i) {
            proven_u8str_view_t item = list->entries[i].path;
            if (item.size == 0) continue;
            if (w->arena->backing.size - w->arena->offset < w->spare) { w->capped = true; break; }
            if (rubraview_stream_is_address(item)) {   /* RV-157: a station, by the title the list gives it */
                proven_u8str_view_t title = list->entries[i].title;
                rubraview_fs_entry_t e = { .name = title.size > 0 ? title : rubraview_stream_display_name(item), .path = item };
                if (walk_push(w, &e)) heard++;
                continue;
            }
            if (rubraview_glob_match(item, PROVEN_LIT("*://*"))) { lost++; continue; }   /* not ours to open */
            bool whole = item.ptr[0] == '/' || item.ptr[0] == '\\' || (item.size > 2 && item.ptr[1] == ':');
            if (!whole) item = rubraview_path_join(w->arena, dir, item);
            rubraview_fs_entry_t e;
            if (!rubraview_pal_fs_stat(w->arena, item, &e) || e.is_directory) { lost++; continue; }
            e.name = rubraview_path_basename(e.path);
            (void)walk_push(w, &e);
        }
    }
    if (missing) *missing = lost;
    if (stations) *stations = heard;
}

/* ---- RV-392 P3 (R444): what the viewer opens ---- */

void rubraview_walk_folder(rubraview_walk_t *w, proven_u8str_view_t dir) {
    if (!w || !w->arena || dir.size == 0) return;
    size_t from = w->n;
    walk_folder(w, dir, 0);
    for (size_t i = from; i < w->n; ++i) {
        rubraview_fs_entry_t *e = &w->entries[i];
        size_t skip = dir.size;
        if (e->path.size <= skip + 1) continue;
        if (rubraview_path_is_sep(e->path.ptr[skip])) skip++;
        e->name = (proven_u8str_view_t){ .ptr = e->path.ptr + skip, .size = e->path.size - skip };
    }
}

#define SIBLINGS_LOOKED_INTO 64

bool rubraview_walk_sibling(rubraview_walk_t *w, proven_u8str_view_t dir, bool forward, proven_u8str_view_t kinds,
                            proven_u8str_view_t *found_dir) {
    if (!w || !w->arena || !found_dir || dir.size == 0) return false;
    proven_u8str_view_t parent = rubraview_path_dirname(dir);
    if (parent.size == 0 || rubraview_path_same(parent, dir)) return false;
    rubraview_fs_listing_t listing = rubraview_pal_fs_list_dir_watched(w->arena, parent, w->stop, NULL);
    proven_u8str_view_t beside[SIBLINGS_LOOKED_INTO];
    size_t n = rubraview_page_source_sibling_folders(w->arena, &listing, dir, forward, beside, SIBLINGS_LOOKED_INTO);
    int32_t depth = w->depth;
    size_t mark = w->arena->offset;
    for (size_t i = 0; i < n && !walk_stopped(w); ++i) {
        w->n = 0;
        w->capped = false;
        w->arena->offset = mark;   /* the folder passed over is not kept */
        w->depth = 0;              /* its own files say whether it shows anything */
        rubraview_walk_folder(w, beside[i]);
        w->depth = depth;
        bool shows = false;
        for (size_t k = 0; k < w->n && !shows; ++k) shows = rubraview_glob_match_list(rubraview_path_basename(w->entries[k].path), kinds);
        if (!shows || walk_stopped(w)) continue;
        if (depth > 0) {
            w->n = 0;
            w->capped = false;
            w->arena->offset = mark;
            rubraview_walk_folder(w, beside[i]);
            if (walk_stopped(w)) break;
        }
        *found_dir = beside[i];
        return true;
    }
    w->n = 0;
    return false;
}

void rubraview_walk_free(rubraview_walk_t *w) {
    if (!w) return;
    rubraview_free(w->entries);
    w->entries = NULL;
    w->n = w->cap = 0;
    w->capped = false;
}
