#ifndef RUBRAVIEW_DECODEQ_H
#define RUBRAVIEW_DECODEQ_H

#include "rubraview/core.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Fixed-capacity, zero-heap priority decode queue (RV-393).
 *
 * Priorities (smaller = higher urgency):
 *   0 = current page (quick preview or full)
 *   1 = immediate next page in travel direction (+dir * 1)
 *   2 = immediate opposite neighbor (-dir * 1)
 *   3 = current page full-res upgrade (when quick preview is shown)
 *   4 = further precache pages (+dir * 2.., -dir * 2..)
 */

#define RUBRAVIEW_DECODEQ_CAP 64

typedef struct rubraview_decode_req {
    uint32_t generation;
    size_t   page_index;
    int32_t  max_side;   /* 0 = full resolution, > 0 = quick preview cap */
    uint8_t  priority;
    bool     upgrade;
} rubraview_decode_req_t;

typedef struct rubraview_decodeq {
    rubraview_decode_req_t items[RUBRAVIEW_DECODEQ_CAP];
    size_t   count;
    uint32_t generation;
    size_t   current_page;
} rubraview_decodeq_t;

typedef bool (*rubraview_decodeq_query_fn)(void *ctx, size_t page_index);

void rubraview_decodeq_init(rubraview_decodeq_t *q);
uint32_t rubraview_decodeq_bump_gen(rubraview_decodeq_t *q, size_t current_page);
bool rubraview_decodeq_push(rubraview_decodeq_t *q, const rubraview_decode_req_t *req);
bool rubraview_decodeq_pop(rubraview_decodeq_t *q, rubraview_decode_req_t *out);
/* What pop would give, left in the queue: a request waits for its turn at the disk there, where a page turned to
   can still go before it. Requests of an earlier generation are dropped on the way. */
bool rubraview_decodeq_peek(rubraview_decodeq_t *q, rubraview_decode_req_t *out);

/**
 * Build an ordered decode plan around `current` honoring `direction` (+1 or -1),
 * `max_ahead`, `max_behind`, and optional `preview_side`.
 * Returns the number of requests written to `out` (at most `out_cap`).
 */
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
                                   size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_DECODEQ_H */
