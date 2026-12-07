#ifndef RUBRAVIEW_LYRICBOX_H
#define RUBRAVIEW_LYRICBOX_H

#include "rubraview/core.h"
#include "rubraview/ui_box.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * RV-369 (R404.3, R404.4, D-431): a song's words in a box of their own inside the window. Its place is kept as
 * shares of the window, so a resize or full screen keeps it where it was. Inside: a padding round the lines (its
 * "edge": a click there selects the box and brings up its icon bar, a drag there moves it), the lines (a click on
 * one moves the song to it), and a grip at its bottom-right corner that sizes it. Geometry only: the window draws it.
 */

#define RUBRAVIEW_LYRICBOX_SIZE_MIN  8
#define RUBRAVIEW_LYRICBOX_SIZE_MAX  96
#define RUBRAVIEW_LYRICBOX_ICONS     13

typedef struct rubraview_lyricbox_share {
    double left, top, width, height;   /* 0..1 of the window */
    bool known;
} rubraview_lyricbox_share_t;

typedef enum rubraview_lyricbox_part {
    RUBRAVIEW_LYRICBOX_OUTSIDE = 0,
    RUBRAVIEW_LYRICBOX_EDGE,    /* the padding round the lines */
    RUBRAVIEW_LYRICBOX_LINES,   /* where the lines are */
    RUBRAVIEW_LYRICBOX_GRIP,    /* the bottom-right corner */
} rubraview_lyricbox_part_t;

/** The icons of the bar, in their order (R404.4). */
typedef enum rubraview_lyricbox_icon {
    RUBRAVIEW_LYRICBOX_SMALLER = 0, RUBRAVIEW_LYRICBOX_LARGER, RUBRAVIEW_LYRICBOX_TIGHTER, RUBRAVIEW_LYRICBOX_LOOSER,
    RUBRAVIEW_LYRICBOX_FONT, RUBRAVIEW_LYRICBOX_BOLD, RUBRAVIEW_LYRICBOX_ITALIC, RUBRAVIEW_LYRICBOX_OUTLINE,
    RUBRAVIEW_LYRICBOX_SHADOW, RUBRAVIEW_LYRICBOX_TIMES, RUBRAVIEW_LYRICBOX_EDIT, RUBRAVIEW_LYRICBOX_EARLIER,
    RUBRAVIEW_LYRICBOX_LATER,
} rubraview_lyricbox_icon_t;

/** The box in a window of `win_w` x `win_h`: where `share` says, else the default (the band the words had: across
    the middle eight tenths, from 8 % down, seven rows of `row_h`); at least `min_w` x `min_h`, inside the window. */
rubraview_rect_t rubraview_lyricbox_rect(const rubraview_lyricbox_share_t *share, double win_w, double win_h, double row_h,
                                         double min_w, double min_h);

/** The share a box `r` is of the window. */
rubraview_lyricbox_share_t rubraview_lyricbox_share_of(rubraview_rect_t r, double win_w, double win_h);

/** How many lines fit in `height` less the padding twice: odd (the sung one in the middle), one at least. */
int32_t rubraview_lyricbox_rows(double height, double row_h, double pad);

/** What is under a point. `pad` the edge's width, `grip` the corner's side. */
rubraview_lyricbox_part_t rubraview_lyricbox_hit(rubraview_rect_t box, double x, double y, double pad, double grip);

/** A drag: the box moved by (dx, dy) from `start`, or (`sizing`) its right and bottom edges moved, never under
    `min_w` x `min_h`; kept inside the window. */
rubraview_rect_t rubraview_lyricbox_drag(rubraview_rect_t start, double dx, double dy, bool sizing, double win_w, double win_h,
                                         double min_w, double min_h);

/** The type size after `steps` of the wheel (one point each) or a pinch's `factor` (1 when none), kept 8 to 96. */
double rubraview_lyricbox_zoom(double size, double steps, double factor);

/** The icon bar: `count` icons of `icon` square, `gap` apart, in one row above the box when there is room under
    `top` (the title bar's foot), else below, else inside its top; wrapped into rows when the window is narrower;
    inside the window and never above `top`. Icon `i`'s rectangle into `out[i]`; the whole bar returned. */
rubraview_rect_t rubraview_lyricbox_bar(rubraview_rect_t box, double top, double win_w, double win_h, size_t count, double icon,
                                        double gap, rubraview_rect_t *out);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_LYRICBOX_H */
