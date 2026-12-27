/* SPDX-License-Identifier: MIT */
/* ae.h - what ae_bzip2.c needs of the alzegg clean room's header, over FultaArc's reader, sink and allocation. MIT.
 * ae_bzip2.c is the room's file, byte-identical (src/alz/bzip2.sha256, tests/tools/alz-bzip2-pin.sh; D-072); it is
 * compiled only by being included in src/alz/alz_bzip2.c. This header is FultaArc's. */
#ifndef FA_ALZ_AE_H
#define FA_ALZ_AE_H

#include "../../core/fa_alloc.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* the file's two functions under the library's prefix; the first (a whole .bz2 stream) is not called */
#define ae_bunzip2 fa_alz_room_bunzip2
#define ae_alz_bz_blocks fa_alz_room_bz_blocks

typedef enum ae_err { AE_OK = 0, AE_ERR_TRUNCATED, AE_ERR_CORRUPT, AE_ERR_CRC, AE_ERR_UNSUPPORTED, AE_ERR_NOMEM, AE_ERR_LIMIT } ae_err_t;

typedef struct ae_reader ae_reader_t;
struct ae_reader {
    const uint8_t *cur, *end, *start;        /* the piece at hand; `start` is where it begins */
    size_t (*next)(void *ctx, const uint8_t **p);   /* the next piece; 0: none */
    void *ctx;
};

static inline int ae_rd_get(ae_reader_t *r) {
    if (r->cur == r->end) {
        const uint8_t *p = NULL;
        size_t n = r->next(r->ctx, &p);
        if (n == 0) return -1;
        r->start = r->cur = p;
        r->end = p + n;
    }
    return *r->cur++;
}

typedef struct ae_out { uint8_t *p; uint64_t total, limit; } ae_out_t;
static inline ae_err_t ae_out_write(ae_out_t *o, const uint8_t *p, size_t n) {
    if (n == 0) return AE_OK;
    if (n > o->limit - o->total) return AE_ERR_LIMIT;
    memcpy(o->p + o->total, p, n);
    o->total += n;
    return AE_OK;
}

static inline uint32_t ae_be32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
}

ae_err_t ae_bunzip2(ae_reader_t *in, ae_out_t *out, proven_allocator_t al);
ae_err_t ae_alz_bz_blocks(ae_reader_t *in, ae_out_t *out, proven_allocator_t al);

#define ae_alloc fa_alloc
#define ae_free fa_release

#endif
