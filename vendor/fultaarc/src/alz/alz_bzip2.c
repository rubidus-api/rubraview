/* SPDX-License-Identifier: MIT */
/* alz_bzip2.c - FultaArc: ALZ's bzip2 through the alzegg clean room's decoder (bzip2/ae_bzip2.c, byte-identical; D-072).
 * MIT. The room's file is included, not compiled apart, so that its CRC table (which ALZ's blocks do not use, but
 * bz_new builds on first use without a lock) can be built under fa_once before any thread decodes. */
#include "alz_bzip2.h"
#include "../core/fa_once.h"

#include "bzip2/ae_bzip2.c"

static fa_once_t g_once;

fa_alz_bz_t fa_alz_bunzip2(proven_allocator_t alloc, size_t (*next)(void *ctx, const uint8_t **p), void *ctx, uint8_t *out,
                           uint64_t size) {
    fa_once(&g_once, bz_crc_init);
    ae_reader_t in = {.next = next, .ctx = ctx};
    ae_out_t o = {.p = out, .limit = size};
    ae_err_t e = ae_alz_bz_blocks(&in, &o, alloc);
    if (e == AE_ERR_NOMEM) return FA_ALZ_BZ_NOMEM;
    return e == AE_OK && o.total == size ? FA_ALZ_BZ_OK : FA_ALZ_BZ_CORRUPT;
}
