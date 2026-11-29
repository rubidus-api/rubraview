/* RV-331 (RFC-0011 A2, D-417): a picked colour in HEX, RGB, HSL, HSV and OKLCH. */
#include "rubraview/colourpick.h"
#include <math.h>

static const char *const FORM_NAMES[RUBRAVIEW_COLOUR_FORMS] = { "HEX", "RGB", "HSL", "HSV", "OKLCH" };

const char *rubraview_colour_form_name(rubraview_colour_form_t form) {
    return (unsigned)form < RUBRAVIEW_COLOUR_FORMS ? FORM_NAMES[form] : "";
}

static void channels(uint32_t rgb, double *r, double *g, double *b) {
    *r = ((rgb >> 16) & 0xFF) / 255.0;
    *g = ((rgb >> 8) & 0xFF) / 255.0;
    *b = (rgb & 0xFF) / 255.0;
}

/* The hue of r, g, b (0..1) in degrees, from the largest and the spread. */
static double hue_of(double r, double g, double b, double hi, double spread) {
    if (spread <= 0.0) return 0.0;
    double h = hi == r ? fmod((g - b) / spread, 6.0) : hi == g ? (b - r) / spread + 2.0 : (r - g) / spread + 4.0;
    h *= 60.0;
    return h < 0.0 ? h + 360.0 : h;
}

void rubraview_colour_hsl(uint32_t rgb, double *hue, double *saturation, double *lightness) {
    double r, g, b;
    channels(rgb, &r, &g, &b);
    double hi = fmax(r, fmax(g, b)), lo = fmin(r, fmin(g, b)), spread = hi - lo, l = (hi + lo) * 0.5;
    if (hue) *hue = hue_of(r, g, b, hi, spread);
    if (saturation) *saturation = spread <= 0.0 ? 0.0 : spread / (1.0 - fabs(2.0 * l - 1.0));
    if (lightness) *lightness = l;
}

void rubraview_colour_hsv(uint32_t rgb, double *hue, double *saturation, double *value) {
    double r, g, b;
    channels(rgb, &r, &g, &b);
    double hi = fmax(r, fmax(g, b)), lo = fmin(r, fmin(g, b)), spread = hi - lo;
    if (hue) *hue = hue_of(r, g, b, hi, spread);
    if (saturation) *saturation = hi <= 0.0 ? 0.0 : spread / hi;
    if (value) *value = hi;
}

static double linear(double c) { return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }

void rubraview_colour_oklch(uint32_t rgb, double *lightness, double *chroma, double *hue) {
    double r, g, b;
    channels(rgb, &r, &g, &b);
    r = linear(r); g = linear(g); b = linear(b);
    double l = cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    double m = cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    double s = cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    double L = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s;
    double A = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s;
    double B = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s;
    double C = sqrt(A * A + B * B);
    double H = C < 1e-4 ? 0.0 : atan2(B, A) * 180.0 / 3.14159265358979323846;
    if (H < 0.0) H += 360.0;
    if (lightness) *lightness = L;
    if (chroma) *chroma = C < 1e-4 ? 0.0 : C;
    if (hue) *hue = H;
}

static int pct(double v) { return (int)lround(v * 100.0); }
static int deg(double v) { int d = (int)lround(v); return d >= 360 ? d - 360 : d; }

size_t rubraview_colour_text(uint32_t rgb, rubraview_colour_form_t form, char *out, size_t cap) {
    if (!out || cap == 0) return 0;
    unsigned R = (rgb >> 16) & 0xFF, G = (rgb >> 8) & 0xFF, B = rgb & 0xFF;
    double h, s, v;
    int n = 0;
    switch (form) {
        case RUBRAVIEW_COLOUR_HEX: n = rubraview_fmt(out, cap, "#{:06X}", PROVEN_ARG((unsigned)(rgb & 0xFFFFFFu))); break;
        case RUBRAVIEW_COLOUR_RGB: n = rubraview_fmt(out, cap, "rgb({}, {}, {})", PROVEN_ARG(R), PROVEN_ARG(G), PROVEN_ARG(B)); break;
        case RUBRAVIEW_COLOUR_HSL:
            rubraview_colour_hsl(rgb, &h, &s, &v);
            n = rubraview_fmt(out, cap, "hsl({}, {}%, {}%)", PROVEN_ARG(deg(h)), PROVEN_ARG(pct(s)), PROVEN_ARG(pct(v)));
            break;
        case RUBRAVIEW_COLOUR_HSV:
            rubraview_colour_hsv(rgb, &h, &s, &v);
            n = rubraview_fmt(out, cap, "hsv({}, {}%, {}%)", PROVEN_ARG(deg(h)), PROVEN_ARG(pct(s)), PROVEN_ARG(pct(v)));
            break;
        case RUBRAVIEW_COLOUR_OKLCH: {
            rubraview_colour_oklch(rgb, &h, &s, &v);   /* lightness, chroma, hue */
            n = rubraview_fmt(out, cap, "oklch({:.1}% {:.3} {:.1})", PROVEN_ARG(h * 100.0), PROVEN_ARG(s), PROVEN_ARG(v));
            break;
        }
        default: break;
    }
    if (n <= 0 || (size_t)n >= cap) { out[0] = '\0'; return 0; }
    return (size_t)n;
}
