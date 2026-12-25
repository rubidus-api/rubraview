#ifndef RUBRAVIEW_OCRTEXT_H
#define RUBRAVIEW_OCRTEXT_H

#include "rubraview/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * R462 (RV-335, D-456): the part of reading an area's text that is not Windows': the picture made ready for the
 * recogniser, and its words joined into text to copy. No Win32.
 */

typedef struct rubraview_ocrword {
    proven_u8str_view_t text;
    bool line_end;                /* the last of its line */
} rubraview_ocrword_t;

/** The words as text: a line a line ("\n"), a space between two words, but none where Chinese or Japanese letters
    meet (Windows gives each as a word of its own). Bytes written (at most cap, whole letters). */
size_t rubraview_ocrtext_join(const rubraview_ocrword_t *words, size_t count, char *out, size_t cap);

typedef struct rubraview_ocrsize {
    int32_t width, height;        /* the picture given to the recogniser */
    int32_t inner_w, inner_h;     /* the area in it, larger or smaller than it was */
    int32_t x, y;                 /* and where: a margin of the area's own ground around it */
} rubraview_ocrsize_t;

/** How an area is given to a recogniser that takes at most `max_side`: `by` times as large, smaller when it would not
    fit, with a margin for the letters at its very edge. False for no picture. */
bool rubraview_ocr_size(int32_t width, int32_t height, int32_t max_side, double by, rubraview_ocrsize_t *out);

#define RUBRAVIEW_OCR_AGAIN 2.5
/** Whether an area read as large as it is, its words' boxes `heights` pixels high, is worth a second reading
    RUBRAVIEW_OCR_AGAIN times as large: its letters are small, or none were found. Letters of an ordinary size are read
    no better larger, and a little worse (measured, RV-335's plan). Sorts `heights`. */
bool rubraview_ocr_again(double *heights, size_t count);

/** The area (BGRA) drawn so into `out`, `size->width` * `size->height` * 4 bytes, opaque. */
bool rubraview_ocr_picture(proven_mem_view_t bgra, int32_t width, int32_t height, const rubraview_ocrsize_t *size, proven_mem_mut_t out);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_OCRTEXT_H */
