#include "rubraview/decodeq.h"

static size_t page_dist(size_t a, size_t b) {
    return a >= b ? a - b : b - a;
}

void rubraview_decodeq_init(rubraview_decodeq_t *q) {
    if (!q) return;
    proven_sys_mem_set(q, 0, sizeof(*q));
    q->generation = 1u;
}

uint32_t rubraview_decodeq_bump_gen(rubraview_decodeq_t *q, size_t current_page) {
    if (!q) return 0u;
    q->generation++;
    if (q->generation == 0u) q->generation = 1u;
    q->current_page = current_page;
    q->count = 0u;
    return q->generation;
}

bool rubraview_decodeq_push(rubraview_decodeq_t *q, const rubraview_decode_req_t *req) {
    if (!q || !req) return false;
    if (req->generation != q->generation) return false;

    /* Deduplicate by page_index: keep higher priority, or promote preview -> full. */
    for (size_t i = 0; i < q->count; ++i) {
        if (q->items[i].page_index != req->page_index) continue;
        bool better_prio = req->priority < q->items[i].priority;
        bool promotes_full = (q->items[i].max_side > 0 && req->max_side == 0);
        if (better_prio) {
            q->items[i].priority = req->priority;
            if (promotes_full || req->max_side < q->items[i].max_side) {
                q->items[i].max_side = req->max_side;
                q->items[i].upgrade = req->upgrade;
            }
        } else if (promotes_full) {
            q->items[i].max_side = 0;
            q->items[i].upgrade = req->upgrade;
        }
        return true;
    }

    if (q->count < RUBRAVIEW_DECODEQ_CAP) {
        q->items[q->count++] = *req;
        return true;
    }

    /* Full: replace the worst (largest priority, then furthest distance) item. */
    size_t worst = 0;
    for (size_t i = 1; i < q->count; ++i) {
        const rubraview_decode_req_t *a = &q->items[i];
        const rubraview_decode_req_t *b = &q->items[worst];
        if (a->priority > b->priority ||
            (a->priority == b->priority &&
             page_dist(a->page_index, q->current_page) > page_dist(b->page_index, q->current_page))) {
            worst = i;
        }
    }
    const rubraview_decode_req_t *w = &q->items[worst];
    if (req->priority < w->priority ||
        (req->priority == w->priority &&
         page_dist(req->page_index, q->current_page) < page_dist(w->page_index, q->current_page))) {
        q->items[worst] = *req;
        return true;
    }
    return false;
}

/* The place of the most urgent request; count when there is none. Stale ones go. */
static size_t best_at(rubraview_decodeq_t *q) {
    for (size_t i = 0; i < q->count; ) {
        if (q->items[i].generation != q->generation) q->items[i] = q->items[--q->count];
        else ++i;
    }
    size_t best = 0;
    for (size_t i = 1; i < q->count; ++i) {
        const rubraview_decode_req_t *a = &q->items[i];
        const rubraview_decode_req_t *b = &q->items[best];
        if (a->priority < b->priority ||
            (a->priority == b->priority &&
             page_dist(a->page_index, q->current_page) < page_dist(b->page_index, q->current_page))) {
            best = i;
        }
    }
    return best;
}

bool rubraview_decodeq_peek(rubraview_decodeq_t *q, rubraview_decode_req_t *out) {
    if (!q || !out) return false;
    size_t at = best_at(q);
    if (at >= q->count) return false;
    *out = q->items[at];
    return true;
}

bool rubraview_decodeq_pop(rubraview_decodeq_t *q, rubraview_decode_req_t *out) {
    if (!q || !out) return false;
    size_t at = best_at(q);
    if (at >= q->count) return false;
    *out = q->items[at];
    q->items[at] = q->items[--q->count];
    return true;
}

static void emit_req(rubraview_decode_req_t *out, size_t cap, size_t *n,
                     uint32_t gen, size_t idx, int32_t max_side, uint8_t prio, bool upgrade) {
    if (*n >= cap) return;
    out[(*n)++] = (rubraview_decode_req_t){
        .generation = gen,
        .page_index = idx,
        .max_side = max_side,
        .priority = prio,
        .upgrade = upgrade,
    };
}

size_t rubraview_decodeq_plan_ring(size_t current,
                                   size_t page_count,
                                   int32_t direction,
                                   size_t max_ahead,
                                   size_t max_behind,
                                   int32_t preview_side,
                                   uint32_t generation,
                                   rubraview_decodeq_query_fn is_loaded_full,
                                   rubraview_decodeq_query_fn is_loaded_preview,
                                   void *ctx,
                                   rubraview_decode_req_t *out,
                                   size_t out_cap) {
    if (!out || out_cap == 0 || page_count == 0 || current >= page_count) return 0;

    int32_t dir = direction < 0 ? -1 : 1;
    size_t n = 0;

    bool cur_full = is_loaded_full && is_loaded_full(ctx, current);
    bool cur_prev = is_loaded_preview && is_loaded_preview(ctx, current);

    /* 1. Current page (preview first if requested, else full). */
    if (!cur_full && !cur_prev) {
        emit_req(out, out_cap, &n, generation, current, preview_side > 0 ? preview_side : 0, 0u, false);
    }

    /* 2. Immediate page in travel direction (+dir * 1). */
    if (max_ahead >= 1u) {
        bool ok = (dir > 0) ? (current + 1u < page_count) : (current >= 1u);
        if (ok) {
            size_t idx = (dir > 0) ? (current + 1u) : (current - 1u);
            bool full = is_loaded_full && is_loaded_full(ctx, idx);
            bool prev = is_loaded_preview && is_loaded_preview(ctx, idx);
            if (!full && !prev) {
                emit_req(out, out_cap, &n, generation, idx, preview_side > 0 ? preview_side : 0, 1u, false);
            }
        }
    }

    /* 3. Immediate opposite page (-dir * 1). */
    if (max_behind >= 1u) {
        bool ok = (dir > 0) ? (current >= 1u) : (current + 1u < page_count);
        if (ok) {
            size_t idx = (dir > 0) ? (current - 1u) : (current + 1u);
            bool full = is_loaded_full && is_loaded_full(ctx, idx);
            bool prev = is_loaded_preview && is_loaded_preview(ctx, idx);
            if (!full && !prev) {
                emit_req(out, out_cap, &n, generation, idx, preview_side > 0 ? preview_side : 0, 2u, false);
            }
        }
    }

    /* 4. Current page full-res upgrade (if currently preview-only). */
    if (cur_prev && !cur_full) {
        emit_req(out, out_cap, &n, generation, current, 0, 3u, true);
    }

    /* 5. Further pages alternating forward (+dir) and back (-dir). */
    size_t fwd = 2u, bwd = 2u;
    while (n < out_cap && (fwd <= max_ahead || bwd <= max_behind)) {
        if (fwd <= max_ahead) {
            bool ok = (dir > 0) ? (current + fwd < page_count) : (current >= fwd);
            if (ok) {
                size_t idx = (dir > 0) ? (current + fwd) : (current - fwd);
                bool full = is_loaded_full && is_loaded_full(ctx, idx);
                bool prev = is_loaded_preview && is_loaded_preview(ctx, idx);
                if (!full && !prev) {
                    emit_req(out, out_cap, &n, generation, idx, preview_side > 0 ? preview_side : 0, 4u, false);
                }
            }
            fwd++;
            if (n >= out_cap) break;
        }
        if (bwd <= max_behind) {
            bool ok = (dir > 0) ? (current >= bwd) : (current + bwd < page_count);
            if (ok) {
                size_t idx = (dir > 0) ? (current - bwd) : (current + bwd);
                bool full = is_loaded_full && is_loaded_full(ctx, idx);
                bool prev = is_loaded_preview && is_loaded_preview(ctx, idx);
                if (!full && !prev) {
                    emit_req(out, out_cap, &n, generation, idx, preview_side > 0 ? preview_side : 0, 4u, false);
                }
            }
            bwd++;
        }
    }

    return n;
}
