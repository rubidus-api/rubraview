#ifndef RUBRAVIEW_AREASEL_H
#define RUBRAVIEW_AREASEL_H

#include "rubraview/core.h"
#include "rubraview/edit.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * RV-334 (RFC-0011 A5, B3; owner 2026-12-25): an area of the picture on screen, marked while it is viewed. Kept in the
 * picture's own pixels, so zoom, rotation and fit do not move it. Pure geometry: the app draws it and routes the presses.
 */

typedef enum rubraview_area_part {
    RUBRAVIEW_AREA_PART_NONE = 0,
    RUBRAVIEW_AREA_PART_INSIDE,
    RUBRAVIEW_AREA_PART_TOP_LEFT,      /* the eight grips, clockwise */
    RUBRAVIEW_AREA_PART_TOP,
    RUBRAVIEW_AREA_PART_TOP_RIGHT,
    RUBRAVIEW_AREA_PART_RIGHT,
    RUBRAVIEW_AREA_PART_BOTTOM_RIGHT,
    RUBRAVIEW_AREA_PART_BOTTOM,
    RUBRAVIEW_AREA_PART_BOTTOM_LEFT,
    RUBRAVIEW_AREA_PART_LEFT,
} rubraview_area_part_t;

/** The area between two corners, both pixels inside it, in any order, kept inside a picture of `w` x `h`. */
rubraview_crop_rect_t rubraview_areasel_between(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w, int32_t h);

/**
 * `from` with `part` dragged by dx, dy: inside moves it whole and keeps its size; an edge or a corner sizes it, stopping
 * one pixel short of the opposite side. Always inside the picture.
 */
rubraview_crop_rect_t rubraview_areasel_drag(rubraview_crop_rect_t from, rubraview_area_part_t part,
                                             int32_t dx, int32_t dy, int32_t w, int32_t h);

/** The same part of the picture at another size, `w` x `h` becoming `to_w` x `to_h`: every pixel it touches. */
rubraview_crop_rect_t rubraview_areasel_scaled(rubraview_crop_rect_t area, int32_t w, int32_t h, int32_t to_w, int32_t to_h);

/** Which part of an area drawn at x, y, w, h (screen) a press meets; a grip within `reach` wins over the inside. */
rubraview_area_part_t rubraview_areasel_hit(double x, double y, double w, double h, double px, double py, double reach);

/**
 * What a lossless JPEG crop gives for `area`: its left and top moved out to the block boundary, the right and the bottom
 * where they are. Blocks of less than one pixel are read as one.
 */
rubraview_crop_rect_t rubraview_areasel_to_blocks(rubraview_crop_rect_t area, int32_t mcu_w, int32_t mcu_h);

/**
 * RV-334 slice B: `area` of the upright picture as it lies in the JPEG as stored, `w` x `h` there, whose EXIF orientation
 * is 1..8 (anything else: 1). A lossless crop cuts what is stored and keeps the orientation.
 */
rubraview_crop_rect_t rubraview_areasel_as_stored(rubraview_crop_rect_t area, int32_t w, int32_t h, int32_t orientation);

/** The other way: an area of what is stored, `w` x `h` there, as it lies in the upright picture. */
rubraview_crop_rect_t rubraview_areasel_upright(rubraview_crop_rect_t stored, int32_t w, int32_t h, int32_t orientation);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_AREASEL_H */
