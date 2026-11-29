#ifndef RUBRAVIEW_COLOURPICK_H
#define RUBRAVIEW_COLOURPICK_H

#include "rubraview/core.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * RV-331 (RFC-0011 A2, D-417, owner 2026-11-28: "여러 색 지정 방식으로 다 표현하고, 각각에 대해 따로 복사하거나 드래그
 * 할 수 있으며, oklch 방식도 지원바랍니다."): a colour picked from the screen, written in each of the usual forms, as
 * CSS writes them where CSS has the form.
 */
typedef enum rubraview_colour_form {
    RUBRAVIEW_COLOUR_HEX,     /* #E53935 */
    RUBRAVIEW_COLOUR_RGB,     /* rgb(229, 57, 53) */
    RUBRAVIEW_COLOUR_HSL,     /* hsl(1, 77%, 55%) */
    RUBRAVIEW_COLOUR_HSV,     /* hsv(1, 77%, 90%) */
    RUBRAVIEW_COLOUR_OKLCH,   /* oklch(62.8% 0.208 27.3) */
    RUBRAVIEW_COLOUR_FORMS
} rubraview_colour_form_t;

/** The form's short name ("HEX", "RGB", "HSL", "HSV", "OKLCH"); "" past the last. */
const char *rubraview_colour_form_name(rubraview_colour_form_t form);

/** The colour `rgb` (0xRRGGBB, sRGB) written in `form` into `out` (NUL ended); its length, 0 when it does not fit. */
size_t rubraview_colour_text(uint32_t rgb, rubraview_colour_form_t form, char *out, size_t cap);

/** sRGB to OKLCH (Björn Ottosson's OKLab): lightness 0..1, chroma, hue in degrees 0..360 (0 for a grey). */
void rubraview_colour_oklch(uint32_t rgb, double *lightness, double *chroma, double *hue);

/** HSL and HSV: hue in degrees 0..360, the rest 0..1. */
void rubraview_colour_hsl(uint32_t rgb, double *hue, double *saturation, double *lightness);
void rubraview_colour_hsv(uint32_t rgb, double *hue, double *saturation, double *value);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_COLOURPICK_H */
