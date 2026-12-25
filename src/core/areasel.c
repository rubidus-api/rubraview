#include "rubraview/areasel.h"

static int32_t held(int64_t v, int32_t low, int32_t high) {
    return v < low ? low : v > high ? high : (int32_t)v;
}

rubraview_crop_rect_t rubraview_areasel_between(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w, int32_t h) {
    if (w < 1 || h < 1) return (rubraview_crop_rect_t){ 0, 0, 0, 0 };
    x0 = held(x0, 0, w - 1); x1 = held(x1, 0, w - 1);
    y0 = held(y0, 0, h - 1); y1 = held(y1, 0, h - 1);
    int32_t left = x0 < x1 ? x0 : x1, right = x0 < x1 ? x1 : x0;
    int32_t top = y0 < y1 ? y0 : y1, bottom = y0 < y1 ? y1 : y0;
    return (rubraview_crop_rect_t){ left, top, right - left + 1, bottom - top + 1 };
}

rubraview_crop_rect_t rubraview_areasel_drag(rubraview_crop_rect_t from, rubraview_area_part_t part,
                                             int32_t dx, int32_t dy, int32_t w, int32_t h) {
    if (part == RUBRAVIEW_AREA_PART_NONE || from.width < 1 || from.height < 1 || from.x < 0 || from.y < 0 ||
        from.width > w || from.height > h || from.x > w - from.width || from.y > h - from.height) return from;
    rubraview_crop_rect_t r = from;
    if (part == RUBRAVIEW_AREA_PART_INSIDE) {
        r.x = held((int64_t)from.x + dx, 0, w - from.width);
        r.y = held((int64_t)from.y + dy, 0, h - from.height);
        return r;
    }
    int32_t x1 = from.x + from.width, y1 = from.y + from.height;   /* just past the right and the bottom */
    switch (part) {
        case RUBRAVIEW_AREA_PART_TOP_LEFT: case RUBRAVIEW_AREA_PART_LEFT: case RUBRAVIEW_AREA_PART_BOTTOM_LEFT:
            r.x = held((int64_t)from.x + dx, 0, x1 - 1); break;
        case RUBRAVIEW_AREA_PART_TOP_RIGHT: case RUBRAVIEW_AREA_PART_RIGHT: case RUBRAVIEW_AREA_PART_BOTTOM_RIGHT:
            x1 = held((int64_t)x1 + dx, from.x + 1, w); break;
        default: break;
    }
    switch (part) {
        case RUBRAVIEW_AREA_PART_TOP_LEFT: case RUBRAVIEW_AREA_PART_TOP: case RUBRAVIEW_AREA_PART_TOP_RIGHT:
            r.y = held((int64_t)from.y + dy, 0, y1 - 1); break;
        case RUBRAVIEW_AREA_PART_BOTTOM_LEFT: case RUBRAVIEW_AREA_PART_BOTTOM: case RUBRAVIEW_AREA_PART_BOTTOM_RIGHT:
            y1 = held((int64_t)y1 + dy, from.y + 1, h); break;
        default: break;
    }
    r.width = x1 - r.x;
    r.height = y1 - r.y;
    return r;
}

rubraview_crop_rect_t rubraview_areasel_scaled(rubraview_crop_rect_t area, int32_t w, int32_t h, int32_t to_w, int32_t to_h) {
    if (w <= 0 || h <= 0 || to_w <= 0 || to_h <= 0 || area.width <= 0 || area.height <= 0) return (rubraview_crop_rect_t){0};
    int64_t x1 = (((int64_t)area.x + area.width) * to_w + w - 1) / w - 1, y1 = (((int64_t)area.y + area.height) * to_h + h - 1) / h - 1;
    return rubraview_areasel_between((int32_t)((int64_t)area.x * to_w / w), (int32_t)((int64_t)area.y * to_h / h),
                                     held(x1, 0, to_w - 1), held(y1, 0, to_h - 1), to_w, to_h);
}

rubraview_area_part_t rubraview_areasel_hit(double x, double y, double w, double h, double px, double py, double reach) {
    if (!(w > 0.0) || !(h > 0.0)) return RUBRAVIEW_AREA_PART_NONE;
    const double grip[8][2] = { { x, y }, { x + w / 2, y }, { x + w, y }, { x + w, y + h / 2 },
                                { x + w, y + h }, { x + w / 2, y + h }, { x, y + h }, { x, y + h / 2 } };
    /* the nearest one: on a small area the grips' reaches lie over each other */
    int best = -1;
    double least = 0.0;
    for (int i = 0; i < 8; ++i) {
        double gx = px - grip[i][0], gy = py - grip[i][1];
        if (gx < -reach || gx > reach || gy < -reach || gy > reach) continue;
        double d = gx * gx + gy * gy;
        if (best < 0 || d < least) { best = i; least = d; }
    }
    if (best >= 0) return (rubraview_area_part_t)(RUBRAVIEW_AREA_PART_TOP_LEFT + best);
    return px >= x && px < x + w && py >= y && py < y + h ? RUBRAVIEW_AREA_PART_INSIDE : RUBRAVIEW_AREA_PART_NONE;
}

rubraview_crop_rect_t rubraview_areasel_to_blocks(rubraview_crop_rect_t area, int32_t mcu_w, int32_t mcu_h) {
    if (mcu_w < 1) mcu_w = 1;
    if (mcu_h < 1) mcu_h = 1;
    int32_t ox = area.x % mcu_w, oy = area.y % mcu_h;
    return (rubraview_crop_rect_t){ area.x - ox, area.y - oy, area.width + ox, area.height + oy };
}

/* EXIF's eight: 2 mirrored, 3 half a turn, 4 upside down mirrored, 5 transposed, 6 shown a quarter clockwise,
   7 transposed the other way, 8 shown a quarter counter-clockwise. */
rubraview_crop_rect_t rubraview_areasel_as_stored(rubraview_crop_rect_t a, int32_t w, int32_t h, int32_t orientation) {
    const int32_t right = w - a.x - a.width, bottom = h - a.y - a.height;           /* 2..4: the axes as they are */
    const int32_t across = w - a.y - a.height, down = h - a.x - a.width;            /* 5..8: the axes changed over */
    switch (orientation) {
        case 2: return (rubraview_crop_rect_t){ right, a.y, a.width, a.height };
        case 3: return (rubraview_crop_rect_t){ right, bottom, a.width, a.height };
        case 4: return (rubraview_crop_rect_t){ a.x, bottom, a.width, a.height };
        case 5: return (rubraview_crop_rect_t){ a.y, a.x, a.height, a.width };
        case 6: return (rubraview_crop_rect_t){ a.y, down, a.height, a.width };
        case 7: return (rubraview_crop_rect_t){ across, down, a.height, a.width };
        case 8: return (rubraview_crop_rect_t){ across, a.x, a.height, a.width };
        default: return a;
    }
}

rubraview_crop_rect_t rubraview_areasel_upright(rubraview_crop_rect_t s, int32_t w, int32_t h, int32_t orientation) {
    /* the turn undone is the same sum on the upright size, 6 and 8 changing places */
    if (orientation == 6) return rubraview_areasel_as_stored(s, h, w, 8);
    if (orientation == 8) return rubraview_areasel_as_stored(s, h, w, 6);
    if (orientation == 5 || orientation == 7) return rubraview_areasel_as_stored(s, h, w, orientation);
    return rubraview_areasel_as_stored(s, w, h, orientation);
}
