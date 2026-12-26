#include "rubraview/dupes.h"
#include <stdlib.h>

#define BLOCK (256u * 1024u)

static bool stopped(const _Atomic bool *stop) { return stop && atomic_load(stop); }

rubraview_dupes_cmp_t rubraview_dupes_compare(const rubraview_dupes_fs_t *fs, void *a, void *b, uint64_t size, const _Atomic bool *stop) {
    uint8_t *mem = rubraview_alloc(2u * BLOCK);
    if (!mem) return RUBRAVIEW_DUPES_STOPPED;
    rubraview_dupes_cmp_t r = RUBRAVIEW_DUPES_SAME;
    for (uint64_t at = 0; at < size && r == RUBRAVIEW_DUPES_SAME;) {
        size_t n = size - at < BLOCK ? (size_t)(size - at) : BLOCK;
        if (stopped(stop)) r = RUBRAVIEW_DUPES_STOPPED;
        else if (!fs->read(fs->ctx, a, at, mem, n)) r = RUBRAVIEW_DUPES_UNREAD_A;
        else if (!fs->read(fs->ctx, b, at, mem + BLOCK, n)) r = RUBRAVIEW_DUPES_UNREAD_B;
        else if (proven_sys_mem_cmp(mem, mem + BLOCK, n) != 0) r = RUBRAVIEW_DUPES_DIFFER;
        at += n;
    }
    rubraview_free(mem);
    return r;
}

static int path_order(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a < (unsigned char)*b ? -1 : (unsigned char)*a > (unsigned char)*b;
}

static int by_size(const void *pa, const void *pb) {
    const rubraview_dupe_file_t *a = pa, *b = pb;
    if (a->size != b->size) return a->size > b->size ? -1 : 1;
    return path_order(a->path, b->path);
}

static int by_group(const void *pa, const void *pb) {
    const rubraview_dupe_file_t *a = pa, *b = pb;
    uint32_t ga = a->group ? a->group : UINT32_MAX, gb = b->group ? b->group : UINT32_MAX;
    if (ga != gb) return ga < gb ? -1 : 1;
    return by_size(pa, pb);
}

typedef struct ends_key { size_t file; bool read; size_t n; uint8_t bytes[2u * RUBRAVIEW_DUPES_END]; } ends_key_t;

static int by_ends(const void *pa, const void *pb) {
    const ends_key_t *a = *(ends_key_t *const *)pa, *b = *(ends_key_t *const *)pb;
    int c = proven_sys_mem_cmp(a->bytes, b->bytes, a->n);
    return c ? c : a->file < b->file ? -1 : a->file > b->file;
}

/* The first and the last 4 KB; all of it when it is 8 KB or less. */
static bool ends_read(const rubraview_dupes_fs_t *fs, const rubraview_dupe_file_t *f, ends_key_t *k) {
    uint64_t size = 0;
    void *h = fs->open(fs->ctx, f->path, &size);
    if (!h) return false;
    bool ok = size == f->size;
    if (f->size <= sizeof k->bytes) {
        k->n = (size_t)f->size;
        ok = ok && fs->read(fs->ctx, h, 0, k->bytes, k->n);
    } else {
        k->n = sizeof k->bytes;
        ok = ok && fs->read(fs->ctx, h, 0, k->bytes, RUBRAVIEW_DUPES_END) &&
             fs->read(fs->ctx, h, f->size - RUBRAVIEW_DUPES_END, k->bytes + RUBRAVIEW_DUPES_END, RUBRAVIEW_DUPES_END);
    }
    fs->close(fs->ctx, h);
    return ok;
}

/* Files whose sizes and ends are alike, put in groups by their whole contents. */
static bool whole(rubraview_dupe_file_t *f, ends_key_t **k, size_t n, const rubraview_dupes_fs_t *fs, rubraview_dupes_watch_t *w, uint32_t *next) {
    uint64_t size = f[k[0]->file].size;
    bool all_read = size <= 2u * RUBRAVIEW_DUPES_END;
    if (all_read) {   /* their ends are their whole contents */
        for (size_t i = 0; i < n; ++i) f[k[i]->file].group = *next;
        ++*next;
        return true;
    }
    for (size_t i = 0; i < n; ++i) {
        rubraview_dupe_file_t *one = &f[k[i]->file];
        if (one->group || one->unread) continue;
        uint32_t mine = 0;
        for (size_t j = i + 1; j < n; ++j) {
            rubraview_dupe_file_t *other = &f[k[j]->file];
            if (other->group || other->unread) continue;
            if (stopped(&w->stop)) return false;
            uint64_t sa = 0, sb = 0;
            void *a = fs->open(fs->ctx, one->path, &sa), *b = a ? fs->open(fs->ctx, other->path, &sb) : NULL;
            rubraview_dupes_cmp_t r = !a || sa != size ? RUBRAVIEW_DUPES_UNREAD_A : !b || sb != size ? RUBRAVIEW_DUPES_UNREAD_B
                                    : rubraview_dupes_compare(fs, a, b, size, &w->stop);
            if (b) fs->close(fs->ctx, b);
            if (a) fs->close(fs->ctx, a);
            if (r == RUBRAVIEW_DUPES_STOPPED) return false;
            if (r == RUBRAVIEW_DUPES_UNREAD_A) { one->unread = true; break; }
            if (r == RUBRAVIEW_DUPES_UNREAD_B) { other->unread = true; continue; }
            if (r != RUBRAVIEW_DUPES_SAME) continue;
            if (!mine) mine = (*next)++;
            other->group = mine;
        }
        one->group = mine;   /* what was found alike before it could not be read stays alike */
    }
    return true;
}

/* One size's files. */
static bool run_of(rubraview_dupe_file_t *f, size_t from, size_t to, const rubraview_dupes_fs_t *fs, rubraview_dupes_watch_t *w, uint32_t *next) {
    size_t n = to - from;
    ends_key_t **k = rubraview_alloc_zero(n, sizeof *k);
    if (!k) return false;
    bool ok = true;
    size_t m = 0;
    for (size_t i = from; ok && i < to; ++i) {
        atomic_fetch_add(&w->done, 1);
        if (stopped(&w->stop)) { ok = false; break; }
        if (f[i].linked) continue;
        ends_key_t *e = rubraview_alloc(sizeof *e);
        if (!e) { ok = false; break; }
        e->file = i;
        if (ends_read(fs, &f[i], e)) k[m++] = e;
        else { f[i].unread = true; rubraview_free(e); }
    }
    if (ok && m > 1) {
        qsort(k, m, sizeof *k, by_ends);
        for (size_t i = 0; ok && i < m;) {
            size_t j = i + 1;
            while (j < m && proven_sys_mem_cmp(k[i]->bytes, k[j]->bytes, k[i]->n) == 0) j++;
            if (j - i > 1) ok = whole(f, k + i, j - i, fs, w, next);
            i = j;
        }
    }
    for (size_t i = 0; i < m; ++i) rubraview_free(k[i]);
    rubraview_free(k);
    return ok;
}

static int by_identity(const void *pa, const void *pb) {
    const rubraview_dupe_file_t *a = pa, *b = pb;
    if (a->size != b->size) return a->size > b->size ? -1 : 1;
    if (a->volume != b->volume) return a->volume < b->volume ? -1 : 1;
    if (a->file_id != b->file_id) return a->file_id < b->file_id ? -1 : 1;
    return path_order(a->path, b->path);
}

uint32_t rubraview_dupes_find(rubraview_dupe_file_t *files, size_t n, const rubraview_dupes_fs_t *fs, rubraview_dupes_watch_t *watch, bool *ok) {
    uint32_t next = 1;
    bool good = true;
    if (n > 1) qsort(files, n, sizeof *files, by_identity);
    for (size_t i = 0; i < n; ++i) {   /* another name of a file already there is that file, not its duplicate */
        files[i].group = 0;
        files[i].unread = false;
        files[i].linked = i > 0 && files[i].file_id && files[i].size == files[i - 1].size &&
                          files[i].file_id == files[i - 1].file_id && files[i].volume == files[i - 1].volume;
    }
    if (n > 1) qsort(files, n, sizeof *files, by_size);
    uint64_t total = 0;
    for (int pass = 0; pass < 2 && good; ++pass) {
        for (size_t i = 0; good && i < n;) {
            size_t j = i + 1;
            while (j < n && files[j].size == files[i].size) j++;
            if (j - i > 1 && files[i].size > 0) {
                if (pass == 0) total += j - i;
                else good = run_of(files, i, j, fs, watch, &next);
            }
            i = j;
        }
        if (pass == 0) atomic_store(&watch->total, total);
    }
    if (!good) for (size_t i = 0; i < n; ++i) files[i].group = 0;   /* half of the groups are no answer */
    if (good && n > 1) qsort(files, n, sizeof *files, by_group);
    *ok = good;
    return good ? next - 1 : 0;
}

void rubraview_dupes_keep(rubraview_dupe_file_t *files, size_t n, bool newest) {
    for (size_t i = 0; i < n;) {
        size_t j = i, best = SIZE_MAX;
        for (; j < n && files[j].group == files[i].group; ++j) {
            files[j].keep = false;
            if (files[j].gone || !files[j].group) continue;
            if (best == SIZE_MAX || (newest ? files[j].mtime > files[best].mtime : files[j].mtime < files[best].mtime)) best = j;
        }
        if (best != SIZE_MAX) files[best].keep = true;
        i = j;
    }
}

size_t rubraview_dupes_keeper(const rubraview_dupe_file_t *files, size_t n, size_t index, size_t from) {
    if (index >= n || !files[index].group) return SIZE_MAX;
    for (size_t i = from; i < n; ++i)
        if (i != index && files[i].group == files[index].group && files[i].keep && !files[i].gone) return i;
    return SIZE_MAX;
}

bool rubraview_dupes_toggle(rubraview_dupe_file_t *files, size_t n, size_t index) {
    if (index >= n || !files[index].group || files[index].gone) return false;
    if (files[index].keep && rubraview_dupes_keeper(files, n, index, 0) == SIZE_MAX) return false;
    files[index].keep = !files[index].keep;
    return true;
}

size_t rubraview_dupes_to_remove(const rubraview_dupe_file_t *files, size_t n, uint64_t *bytes) {
    size_t k = 0;
    uint64_t b = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!files[i].group || files[i].keep || files[i].gone) continue;
        k++;
        b += files[i].size;
    }
    if (bytes) *bytes = b;
    return k;
}

static bool sep(uint8_t c) { return c == '\\' || c == '/'; }

proven_u8str_view_t rubraview_dupes_relative(proven_u8str_view_t root, proven_u8str_view_t path) {
    size_t r = root.size;
    while (r > 0 && sep(root.ptr[r - 1])) r--;
    if (r == 0 || path.size <= r + 1 || !sep(path.ptr[r])) return path;
    for (size_t i = 0; i < r; ++i)
        if (path.ptr[i] != root.ptr[i] && !(sep(path.ptr[i]) && sep(root.ptr[i]))) return path;
    size_t at = r + 1;
    return (proven_u8str_view_t){ .ptr = path.ptr + at, .size = path.size - at };
}

size_t rubraview_dupes_line(proven_u8str_view_t root, proven_u8str_view_t removed, proven_u8str_view_t kept, char *out, size_t cap) {
    proven_u8str_view_t a = rubraview_dupes_relative(root, removed), b = rubraview_dupes_relative(root, kept);
    int n = cap ? rubraview_fmt(out, cap, "{} (={})\r\n", PROVEN_ARG(a), PROVEN_ARG(b)) : 0;
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}
