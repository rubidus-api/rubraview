/* RV-415 (R466): the copies and moves of culling and Classify, waiting for their job. See the header. */
#include "rubraview/putqueue.h"
#include "rubraview/path.h"

void rubraview_put_free(rubraview_put_t *put) {
    if (!put) return;
    for (size_t i = 0; i < put->count; ++i) rubraview_free(put->paths[i]);
    rubraview_free(put->paths);
    rubraview_free(put->dir);
    *put = (rubraview_put_t){ 0 };
}

bool rubraview_putqueue_add(rubraview_putqueue_t *q, proven_u8str_view_t dir, const proven_u8str_view_t *paths, size_t count,
                            bool moving, int32_t folder, uint32_t batch) {
    if (!q || dir.size == 0 || count == 0) return false;
    rubraview_put_t put = { .moving = moving, .folder = folder, .batch = batch };
    put.dir = rubraview_strndup_view(dir);
    put.paths = (char **)rubraview_alloc_zero(count, sizeof *put.paths);
    bool ok = put.dir && put.paths;
    for (size_t i = 0; ok && i < count; ++i) {
        put.paths[i] = rubraview_strndup_view(paths[i]);
        if (put.paths[i]) put.count++; else ok = false;
    }
    rubraview_put_t *more = ok ? rubraview_grow(q->puts, &q->cap, q->count + 1, 8, sizeof *more) : NULL;
    if (!more) { rubraview_put_free(&put); return false; }
    q->puts = more;
    q->puts[q->count++] = put;
    return true;
}

bool rubraview_putqueue_take(rubraview_putqueue_t *q, rubraview_put_t *out) {
    if (!q || q->count == 0) return false;
    *out = q->puts[0];
    q->count--;
    proven_sys_mem_move(q->puts, q->puts + 1, q->count * sizeof *q->puts);
    return true;
}

void rubraview_putqueue_join(rubraview_putqueue_t *q) {
    if (!q) return;
    size_t kept = 0;
    for (size_t i = 0; i < q->count; ++i) {
        rubraview_put_t *from = &q->puts[i], *into = NULL;
        for (size_t k = 0; k < kept && !into; ++k)
            if (q->puts[k].moving == from->moving && rubraview_path_same(proven_u8str_view_from_cstr(q->puts[k].dir), proven_u8str_view_from_cstr(from->dir)))
                into = &q->puts[k];
        size_t cap = into ? into->count : 0;
        char **more = into ? rubraview_grow(into->paths, &cap, into->count + from->count, 8, sizeof *more) : NULL;
        if (!more) {   /* the first of its folder, or no memory: it stays a put of its own */
            if (kept != i) q->puts[kept] = *from;
            kept++;
            continue;
        }
        into->paths = more;
        for (size_t p = 0; p < from->count; ++p) into->paths[into->count++] = from->paths[p];
        from->count = 0;   /* its paths are the other's now */
        rubraview_put_free(from);
    }
    q->count = kept;
}

size_t rubraview_putqueue_classified(const rubraview_putqueue_t *q) {
    size_t n = 0;
    for (size_t i = 0; q && i < q->count; ++i) n += q->puts[i].folder > 0;
    return n;
}

void rubraview_putqueue_free(rubraview_putqueue_t *q) {
    if (!q) return;
    for (size_t i = 0; i < q->count; ++i) rubraview_put_free(&q->puts[i]);
    rubraview_free(q->puts);
    *q = (rubraview_putqueue_t){ 0 };
}

size_t rubraview_put_left(const rubraview_put_t *put, const proven_u8str_view_t *went, size_t went_n, bool *left) {
    if (!put) return 0;
    rubraview_pathset_t set;
    bool quick = rubraview_pathset_init(&set, went_n);
    for (size_t i = 0; quick && i < went_n; ++i) (void)rubraview_pathset_put(&set, went[i], i);
    size_t n = 0;
    for (size_t i = 0; i < put->count; ++i) {
        proven_u8str_view_t path = proven_u8str_view_from_cstr(put->paths[i]);
        bool there = quick && rubraview_pathset_find(&set, path) != SIZE_MAX;
        for (size_t k = 0; !quick && !there && k < went_n; ++k) there = rubraview_path_same(went[k], path);
        left[i] = !there;
        n += left[i];
    }
    if (quick) rubraview_pathset_free(&set);
    return n;
}

void rubraview_put_moving(const rubraview_put_t *puts, size_t count, rubraview_pathset_t *set) {
    for (size_t i = 0; i < count; ++i)
        for (size_t k = 0; puts[i].moving && k < puts[i].count; ++k)
            (void)rubraview_pathset_put(set, proven_u8str_view_from_cstr(puts[i].paths[k]), k);
}

/* ---- RV-416: what went from a list ---- */

bool rubraview_gonelist_add(rubraview_gonelist_t *g, proven_u8str_view_t path, size_t at) {
    struct rubraview_gone *more = rubraview_grow(g->rows, &g->cap, g->count + 1, 64, sizeof *more);
    if (!more) return false;
    g->rows = more;
    g->rows[g->count++] = (struct rubraview_gone){ .path = path, .at = at };
    return true;
}

static size_t gone_index(rubraview_gonelist_t *g, proven_u8str_view_t path) {
    for (size_t k = 0; k < g->count; ++k) {
        size_t i = (g->next + k) % g->count;
        if (g->rows[i].path.size == 0 || !rubraview_path_same(g->rows[i].path, path)) continue;
        g->next = i;   /* asked of again at once, then the one after it */
        return i;
    }
    return SIZE_MAX;
}

size_t rubraview_gonelist_find(rubraview_gonelist_t *g, proven_u8str_view_t path) {
    size_t i = g && path.size ? gone_index(g, path) : SIZE_MAX;
    return i == SIZE_MAX ? SIZE_MAX : g->rows[i].at;
}

void rubraview_gonelist_back(rubraview_gonelist_t *g, proven_u8str_view_t path) {
    size_t i = g && path.size ? gone_index(g, path) : SIZE_MAX;
    if (i == SIZE_MAX) return;
    g->rows[i].path = (proven_u8str_view_t){ 0 };
    while (g->count > 0 && g->rows[g->count - 1].path.size == 0) g->count--;
    if (g->next >= g->count) g->next = 0;
}

void rubraview_gonelist_clear(rubraview_gonelist_t *g) {
    if (!g) return;
    rubraview_free(g->rows);
    *g = (rubraview_gonelist_t){ 0 };
}
