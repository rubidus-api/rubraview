#ifndef RUBRAVIEW_WINSIZES_H
#define RUBRAVIEW_WINSIZES_H

#include "rubraview/core.h"
#include "rubraview/ui_box.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * RV-367 (R403, D-430; owner, 2026-12-03: "최대화 또는 창으로 버튼을 우클릭하면 창 크기 프리셋 화면이 나와서 ... 크기와
 * 위치(둘 중에 하나만 적용도 가능)를 프리셋대로 ... 추가나 삭제"): the window's size presets, kept in windowsizes.ini.
 *
 * A preset is a size in the window's own pixels and a place: where the window stands in the room the work area leaves
 * it, in thousandths across and down (0 the left or top edge, 1000 the right or bottom, 500 centred). Kept that way,
 * a place fits any monitor and any size. Nothing here asks Windows: the work area and the window are given.
 */

#define RUBRAVIEW_WINSIZES_MAX       32
#define RUBRAVIEW_WINSIZE_MIN_SIDE   200
#define RUBRAVIEW_WINSIZE_MAX_SIDE   16384
#define RUBRAVIEW_WINSIZE_PLACE_MAX  1000

typedef struct rubraview_winsize {
    int32_t width, height;
    int32_t across, down;   /* 0..1000 of the room left in the work area */
} rubraview_winsize_t;

typedef struct rubraview_winsizes {
    rubraview_winsize_t items[RUBRAVIEW_WINSIZES_MAX];
    size_t count;
} rubraview_winsizes_t;

/* A rectangle in screen pixels. */
typedef struct rubraview_irect {
    int32_t x, y, width, height;
} rubraview_irect_t;

typedef enum rubraview_winsize_mode {
    RUBRAVIEW_WINSIZE_BOTH = 0,   /* the size and the place */
    RUBRAVIEW_WINSIZE_SIZE,       /* the size; the top-left kept, pulled onto the work area */
    RUBRAVIEW_WINSIZE_PLACE,      /* the place; the size kept */
} rubraview_winsize_mode_t;

/** R403.4: 640x480, 800x600, 1024x768, 1280x720, 1280x800, 1920x1080, 1920x1200, 360x640, 720x1280, centred. */
rubraview_winsizes_t rubraview_winsizes_defaults(void);

/** R403.7: `[size-N]` with `width`, `height`, `x`, `y` (x and y 500 when missing). A section out of range is skipped. */
rubraview_winsizes_t rubraview_winsizes_parse(proven_arena_t *arena, proven_u8str_view_t text);
proven_u8str_view_t rubraview_winsizes_serialize(proven_arena_t *arena, const rubraview_winsizes_t *sizes);

/** Its numbers are ones a window can have. */
bool rubraview_winsize_valid(const rubraview_winsize_t *size);

/** Added at the end. False when it is not valid, the list is full, or an equal one is there. */
bool rubraview_winsizes_add(rubraview_winsizes_t *sizes, rubraview_winsize_t size);

/** The one at `index` taken out, the rest closing up. False when out of range. */
bool rubraview_winsizes_remove(rubraview_winsizes_t *sizes, size_t index);

/** R403.5: the window `window` on the work area `work` as a preset (its place as shares of the room left). */
rubraview_winsize_t rubraview_winsize_of(rubraview_irect_t work, rubraview_irect_t window);

/** It fits the work area (R403.3: a larger one is dimmed and not applied). */
bool rubraview_winsize_fits(const rubraview_winsize_t *size, rubraview_irect_t work);

/**
 * R403.2: where the window goes. In BOTH and SIZE the preset's size, in PLACE the window's own; in BOTH and PLACE
 * at the preset's place, in SIZE from the window's top-left, pulled onto the work area. False (and `out` the window)
 * when the size it would have does not fit.
 */
bool rubraview_winsize_target(const rubraview_winsize_t *size, rubraview_winsize_mode_t mode, rubraview_irect_t work,
                              rubraview_irect_t window, rubraview_irect_t *out);

/** R403.3: the tiles laid out row by row in a width. */
typedef struct rubraview_winsizes_grid {
    double tile_width, picture_height;   /* the miniature screen; the tile is the picture and its label under it */
    double label_height, gap;
    double tile_height;                  /* picture + label */
    size_t columns, rows;
    double content_height;               /* all the rows, gaps between them */
} rubraview_winsizes_grid_t;

/**
 * `count` tiles in `avail_width`. The picture has the work area's shape (`aspect` = width / height) and its shorter
 * side is `touch` at least; tiles are as many a row as fit, then widened together to fill the row, up to half as
 * large again.
 */
rubraview_winsizes_grid_t rubraview_winsizes_grid(size_t count, double avail_width, double aspect, double touch,
                                                  double label_height, double gap);

/** The largest tiles, up to `most` times the touch floor, whose rows all fit in `avail_height`; the floor itself when
    none does (the card then scrolls). */
rubraview_winsizes_grid_t rubraview_winsizes_grid_fit(size_t count, double avail_width, double avail_height, double aspect,
                                                      double touch, double most, double label_height, double gap);

/** Tile `index`'s whole rectangle (picture and label), the grid's top-left at `x0`, `y0`. */
rubraview_rect_t rubraview_winsizes_tile(const rubraview_winsizes_grid_t *grid, size_t index, double x0, double y0);

/** The window `target` drawn in `picture`, the miniature of `work`: 3 px a side at least, inside the picture. */
rubraview_rect_t rubraview_winsizes_miniature(rubraview_rect_t picture, rubraview_irect_t work, rubraview_irect_t target);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_WINSIZES_H */
