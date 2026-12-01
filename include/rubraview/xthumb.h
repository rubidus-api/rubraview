#ifndef RUBRAVIEW_XTHUMB_H
#define RUBRAVIEW_XTHUMB_H

#include "rubraview/core.h"
#include "fulta/arc.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * RV-339 (R391, D-426): what Explorer's thumbnail of a comic, a QOI or an AVIF is made of. Run in Windows' own thumbnail
 * process by rubraview_thumbs.dll: the bytes come through a random-access source (Explorer hands a stream, never a
 * path), only the first page of an archive is taken out, and every size and time has a limit. Nothing here touches a file.
 */
#define RUBRAVIEW_XTHUMB_CLSID     "D5EC3D0D-ECDC-4DFD-A6C4-2F8852442F47"
#define RUBRAVIEW_XTHUMB_DLL_FILE  "rubraview_thumbs.dll"
#define RUBRAVIEW_XTHUMB_EXE_FILE  "rubraview_thumbs.exe"   /* RV-354: what makes them, one process a thumbnail */
/** The extensions asked for, where Windows has no handler; the settings' shell.thumb_<ext>. */
#define RUBRAVIEW_XTHUMB_EXTS      "cbz;cb7;cbr;qoi;avif"
/** The pictures a book's page can be: the viewer's IMAGE_FILTER (a test compares the first page picked). */
#define RUBRAVIEW_XTHUMB_PAGES     "*.jpg;*.jpeg;*.png;*.apng;*.webp;*.gif;*.bmp;*.tif;*.tiff;*.ico;*.avif;*.jxl;*.qoi"

#define RUBRAVIEW_XTHUMB_MAX_BYTES   ((size_t)64 << 20)      /* a page, a QOI or an AVIF */
#define RUBRAVIEW_XTHUMB_MAX_MEMORY  ((size_t)96 << 20)      /* all that reading an archive may hold */
#define RUBRAVIEW_XTHUMB_MAX_PIXELS  ((uint64_t)100000000)   /* decoded by Windows, row by row */
#define RUBRAVIEW_XTHUMB_OWN_PIXELS  ((uint64_t)40000000)    /* decoded by us, whole in memory */

typedef enum rubraview_xthumb_kind {
    RUBRAVIEW_XTHUMB_NONE = 0,
    RUBRAVIEW_XTHUMB_JPEG, RUBRAVIEW_XTHUMB_PNG, RUBRAVIEW_XTHUMB_GIF, RUBRAVIEW_XTHUMB_BMP, RUBRAVIEW_XTHUMB_TIFF,   /* Windows' decoders */
    RUBRAVIEW_XTHUMB_QOI, RUBRAVIEW_XTHUMB_AVIF,                                                                     /* ours */
} rubraview_xthumb_kind_t;

/** `words` ("cbz,qoi", "all", "none") as "cbz;qoi" in the order of RUBRAVIEW_XTHUMB_EXTS; false when one is not known. */
bool rubraview_xthumb_types(proven_u8str_view_t words, char out[40]);

/** The picture's kind by its first bytes, never by its name. */
rubraview_xthumb_kind_t rubraview_xthumb_kind(proven_mem_view_t bytes);

typedef struct rubraview_xthumb_picture {
    rubraview_xthumb_kind_t kind;
    uint8_t *data;      /* rubraview_free */
    size_t   size;
    size_t   entry;     /* an archive's entry it was; SIZE_MAX otherwise */
} rubraview_xthumb_picture_t;

/**
 * The picture a file's thumbnail is made of: the file itself (QOI, AVIF), or the first page of a ZIP, 7z or RAR as the
 * viewer orders them (what a Mac adds, "._name", left out). The source is closed here, whatever comes of it. `cancel`
 * (may be NULL) is asked while reading; nonzero stops. False: an icon.
 */
bool rubraview_xthumb_read(const fulta_arc_source_t *source, int (*cancel)(void *ctx), void *cancel_ctx, rubraview_xthumb_picture_t *out);

/** The size `w` x `h` is shown at in a square of `side`: its shape kept, never enlarged, 1 at least. */
void rubraview_xthumb_fit(uint32_t w, uint32_t h, uint32_t side, uint32_t *out_w, uint32_t *out_h);

/**
 * A QOI or an AVIF decoded and made small: BGRA, alpha multiplied in, rows from the top, out_w * 4 apart, upright;
 * rubraview_free. NULL when broken or past RUBRAVIEW_XTHUMB_OWN_PIXELS.
 */
uint8_t *rubraview_xthumb_own(const rubraview_xthumb_picture_t *picture, uint32_t side, uint32_t *out_w, uint32_t *out_h);

/** BGRA rows turned upright for an Exif orientation (1..8), in a new block (rubraview_free); `w` and `h` become the result's. */
uint8_t *rubraview_xthumb_upright(const uint8_t *bgra, uint32_t *w, uint32_t *h, int32_t orientation);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_XTHUMB_H */
