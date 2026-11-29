#ifndef RUBRAVIEW_QOI_H
#define RUBRAVIEW_QOI_H

#include "rubraview/core.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * RV-338 (RFC-0011 B1, D-417; owner 2026-11-28: "자체 구현 가능한 것들만 최대한 첨가"): QOI, the "Quite OK Image"
 * format (qoiformat.org, its specification 1.0), read by our own code: a header, then runs, indexes, differences and
 * whole pixels, ended by seven zero bytes and a one.
 */

/** Whether the bytes are a QOI picture ("qoif" and a sane header); `width` and `height` given when wanted. */
bool rubraview_qoi_info(proven_mem_view_t bytes, int32_t *width, int32_t *height);

/** Its pixels as R, G, B, A (alpha not multiplied in) into `out`, rows `stride` bytes apart; false when broken. */
bool rubraview_qoi_decode(proven_mem_view_t bytes, uint8_t *out, size_t stride);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_QOI_H */
