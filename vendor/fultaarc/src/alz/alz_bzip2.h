/* SPDX-License-Identifier: MIT */
/* alz_bzip2.h - ALZ method 1: bzip2 blocks between "DLZ" marks. Internal to src/alz/. MIT. */
#ifndef FA_ALZ_BZIP2_H
#define FA_ALZ_BZIP2_H

#include "../core/fa_alloc.h"

#include <stdint.h>

typedef enum fa_alz_bz { FA_ALZ_BZ_OK = 0, FA_ALZ_BZ_CORRUPT, FA_ALZ_BZ_NOMEM } fa_alz_bz_t;

/* Decodes one entry of exactly `size` bytes into `out`. `next` gives the packed bytes a piece at a time (0: no more);
 * a piece stays valid until the next call. A stream that ends early, has no end mark or makes another size is corrupt. */
fa_alz_bz_t fa_alz_bunzip2(proven_allocator_t alloc, size_t (*next)(void *ctx, const uint8_t **p), void *ctx, uint8_t *out,
                           uint64_t size);

#endif
