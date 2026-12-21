#ifndef RUBRAVIEW_UTF8_H
#define RUBRAVIEW_UTF8_H

#include "rubraview/core.h"
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Shared UTF-8 primitives used by RV-024 (NFC fold) and RV-026 (archive
 * filename encoding detection): strict decode/encode and validation.
 */

#define RUBRAVIEW_UTF8_INVALID ((uint32_t)0xFFFFFFFFu)

/**
 * Decode one codepoint starting at s[0]. On success returns the codepoint
 * and writes the number of bytes consumed (1-4) to *out_len. On any
 * malformed sequence (bad leading byte, truncated input, missing/extra
 * continuation bytes, overlong encoding, surrogate half, or a codepoint
 * beyond U+10FFFF) returns RUBRAVIEW_UTF8_INVALID and *out_len is set to 1
 * so callers can skip forward without looping.
 */
uint32_t rubraview_utf8_decode(proven_mem_view_t s_view, size_t *out_len);

/* RV-160: whole-text validation and encoding are proven's (`proven_utf8_validate`, `proven_utf8_encode_one`). */

/** Measure the rendered width of a UTF-8 slice. Returns false if measurement is unavailable. */
typedef bool (*rubraview_utf8_measure_fn)(void *ctx, proven_u8str_view_t text, double *out_width);

/**
 * Largest byte offset <= min(max_bytes, text.size) ending on a complete valid
 * UTF-8 codepoint boundary (never inside a multi-byte sequence or truncated tail).
 */
size_t rubraview_utf8_floor(proven_u8str_view_t text, size_t max_bytes);

/**
 * Fit `text` within `max_width` using `measure`, appending "..." on a safe
 * UTF-8 cluster boundary (with trailing spaces trimmed before "...").
 * Returns `text` unchanged when it already fits; returns empty view with
 * ptr == NULL when `measure` fails.
 */
proven_u8str_view_t rubraview_utf8_fit_ellipsis(proven_mem_mut_t buf, proven_u8str_view_t text,
                                                double max_width, rubraview_utf8_measure_fn measure, void *ctx);

/**
 * Estimate-based fallback fitting without a renderer: keeps whole UTF-8
 * clusters within `width` at `font_size`, treating wide East Asian/emoji
 * glyphs as double width, trimming trailing spaces before "...".
 */
proven_u8str_view_t rubraview_utf8_fit_estimate(proven_mem_mut_t buf, proven_u8str_view_t text,
                                                double width, double font_size);

/**
 * Wrap `text` into up to `max_lines` NUL-terminated lines in `out_lines`
 * (each `line_stride` bytes), breaking on spaces first, then UTF-8 cluster
 * boundaries (preferring clean ASCII punctuation breaks), and ellipsizing
 * the final line safely via `rubraview_utf8_fit_ellipsis`.
 */
size_t rubraview_utf8_wrap_measured(proven_u8str_view_t text, double max_width, size_t max_lines,
                                    char *out_lines, size_t line_stride,
                                    rubraview_utf8_measure_fn measure, void *ctx);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_UTF8_H */
