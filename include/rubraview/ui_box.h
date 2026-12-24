#ifndef RUBRAVIEW_UI_BOX_H
#define RUBRAVIEW_UI_BOX_H

#include "rubraview/core.h"
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The Dual Floating Box UI (RFC-0001 §3.6): two draggable,
 * semi-transparent anchors that expand into grids of Metro square tiles.
 * This module is the geometry and state machine — tile layout, hit
 * testing, dragging with clamping, hover expansion with an idle
 * collapse delay, pinning, and the toolbox's detach threshold. Painting
 * is the renderer's job; nothing here touches a window.
 *
 * The two boxes differ in one rule (§3.6.2): the Menu Box is clamped
 * strictly inside the client area and never becomes its own window,
 * while the Toolbox may be dragged out to become a detached tool window.
 */

typedef struct rubraview_rect {
    double x, y, width, height;
} rubraview_rect_t;

static inline bool rubraview_rect_contains(rubraview_rect_t r, double px, double py) {
    return px >= r.x && px < r.x + r.width && py >= r.y && py < r.y + r.height;
}

typedef enum rubraview_box_kind {
    RUBRAVIEW_BOX_TOOLBOX = 0, /* §3.6.1: may detach into its own window */
    RUBRAVIEW_BOX_MENU,        /* §3.6.2: strictly inside the client area */
} rubraview_box_kind_t;

/*
 * The collapsed anchor is a bar twice as wide as it is tall: two square
 * halves that behave differently (owner, 2026-09-10).
 *
 * The two ways a box can open used to be one control, which meant the
 * pointer merely passing over it opened something the reader did not
 * ask for. Splitting them means each half does exactly one thing, and
 * the reader can see which is which before touching it.
 */
typedef enum rubraview_anchor_half {
    RUBRAVIEW_ANCHOR_NONE = -1,
    RUBRAVIEW_ANCHOR_CLICK = 0,  /* the left square: opens only when clicked */
    RUBRAVIEW_ANCHOR_HOVER = 1,  /* the right square: opens when the pointer rests on it */
} rubraview_anchor_half_t;

/*
 * Where a box goes when the reader asks for it back.
 *
 * A floating box that has been dragged somewhere unhelpful — behind
 * another monitor's edge, or off the window entirely — is a box the
 * reader cannot get to. Each box has a corner it belongs to, and one
 * button puts both of them back there.
 */
typedef enum rubraview_box_home {
    RUBRAVIEW_BOX_HOME_TOP_LEFT = 0,
    RUBRAVIEW_BOX_HOME_BOTTOM_RIGHT,
} rubraview_box_home_t;

typedef enum rubraview_box_state {
    RUBRAVIEW_BOX_COLLAPSED = 0, /* the compact anchor tile */
    RUBRAVIEW_BOX_EXPANDED,      /* unfolded by hover; collapses again when the pointer leaves */
    RUBRAVIEW_BOX_LOCKED_OPEN,   /* click-to-lock: stays until dismissed */
    RUBRAVIEW_BOX_DETACHED,      /* toolbox only: now an independent window */
} rubraview_box_state_t;

/** §3.6.4 tile metrics, in physical pixels (the caller scales by DPI). */
typedef struct rubraview_tile_metrics {
    double anchor_size;  /* collapsed anchor, e.g. 40 */
    double tile_size;    /* expanded tile, 48 (touch minimum) to 64 */
    double gutter;       /* spacing between tiles, e.g. 8 */
    double padding;      /* box padding around the grid */
    int32_t columns;     /* tiles per row when expanded */
    /* The toolbox strip and the boxes' header row (owner, 2026-09-22). */
    double button_size;  /* a toolbox button: half a tile wide, a quarter of its area */
    double header_height;/* the toolbox's seek-bar row */
    double title_height; /* the toolbox row with the file's name */
    int32_t strip_columns; /* toolbox buttons per row */
    bool sized;            /* a box's own size is already applied (rubraview_box_metrics) */
} rubraview_tile_metrics_t;

rubraview_tile_metrics_t rubraview_tile_metrics_default(double dpi_scale);

#define RUBRAVIEW_TOOLBOX_MAX_GROUPS 12
#define RUBRAVIEW_TOOLBOX_MAX_NAME_LINES 3    /* the file's name */
#define RUBRAVIEW_TOOLBOX_MAX_TITLE_LINES 4   /* and the place or the time on a row of its own under it */

typedef struct rubraview_box {
    rubraview_box_kind_t kind;
    rubraview_box_state_t state;
    double anchor_x, anchor_y;   /* the anchor's top-left, in client coordinates */
    bool   pinned;               /* §3.6.1: pinned boxes ignore the idle collapse timer */
    double idle_seconds;         /* time since the pointer left the box */
    int32_t tile_count;          /* how many tiles the expanded grid holds */
    rubraview_box_home_t home;   /* the corner "put it back" returns it to */
    double home_top;             /* a top corner's room kept clear above it: the title bar's (owner, 2026-10-15) */
    /* The client area the box opens in, set by the caller each frame; 0
       when unknown. Known, an open grid sits beside its anchor instead of
       over it — below, or above when there is no room below — and is
       shifted to stay inside (RFC-0002 §4: ten tiles by a corner). */
    double view_width, view_height;
    /* Which side of its anchor the open grid took: 1 below, -1 above, 0 not
       yet (rubraview_box_keep_side). Kept while it stays open, so a grid
       that grows — a longer name, another layout — does not jump to the
       other side (owner, 2026-10-15). */
    int32_t open_side;
    /* No anchor, pin or grip (owner, 2026-10-15: the menu opens from the
       title bar's ☰): the box is opened and folded by its owner, and its
       grid's top-left is the anchor's place itself, kept inside the view. */
    bool headless;
    /* RV-400 (owner, 2026-12-18): the toolbox as a bar along the bottom instead of a box by its anchor: no anchor and no
       grip, as wide as its buttons and the window let it, `bar_gap` above the view's bottom. Pinned it stays; let go
       it folds as the box does and opens for a pointer at the bottom edge. Detached it is a window as ever. */
    bool   bar;
    double bar_gap;
    bool timeline;               /* toolbox: a seek bar in the header row (a film or music) */
    /* D-124: the strip in groups. The name's rows (0 is 1), and how many
       buttons each group holds, in order (group_count 0: all in one). */
    int32_t title_lines;
    int32_t group_count;
    int32_t group_sizes[RUBRAVIEW_TOOLBOX_MAX_GROUPS];
    /* The box's own size, set with its grip (owner, 2026-09-29): tiles or
       buttons a row (0: the metrics' own) and their size (1.0 as designed). */
    int32_t columns;
    double  scale;
    /* A grip drag under way: where it started, what the size was, and which
       way is "outward" (the side away from the grid's middle) on each axis. */
    bool    grip_active;
    double  grip_x0, grip_y0, grip_scale0, grip_sx, grip_sy;
    int32_t grip_columns0;
} rubraview_box_t;

/*
 * The toolbox strip (owner, 2026-09-22): for a film or music, the seek
 * bar on the top row; the file's name under it; then
 * the buttons in their groups, up to `strip_columns` to a line. All
 * rectangles are relative to the body's top-left, so the detached window
 * lays itself out with the same numbers.
 */
typedef struct rubraview_toolbox_layout {
    double width, height;
    rubraview_rect_t timeline, title;
    double buttons_y;
    int32_t columns, rows;
    /* D-124: the name's rows and one row's height. The groups (owner,
       2026-10-15) go along a line while its buttons are no more than
       `columns`, then on the next, as words do; a group longer than a line
       has lines of its own. Each is framed: `group_rects` (relative to the
       body) hold its buttons `group_pad` in, `group_gap` apart. `rows` counts
       the rows of buttons. The strip is as wide as its widest line, and
       never narrower than `columns` buttons in one frame. */
    int32_t title_lines;
    double title_line_height;
    double group_gap;
    double group_pad;
    int32_t group_count;
    int32_t group_sizes[RUBRAVIEW_TOOLBOX_MAX_GROUPS];
    int32_t group_columns[RUBRAVIEW_TOOLBOX_MAX_GROUPS];
    rubraview_rect_t group_rects[RUBRAVIEW_TOOLBOX_MAX_GROUPS];
} rubraview_toolbox_layout_t;

/* What the strip holds (D-124): `count` buttons in `group_count` groups
   (0: one group of them all; buttons the groups do not cover make a last
   group), under a name of `title_lines` rows (under 1 is 1). */
typedef struct rubraview_toolbox_shape {
    int32_t count;
    bool timeline;
    int32_t title_lines;
    int32_t group_count;
    int32_t group_sizes[RUBRAVIEW_TOOLBOX_MAX_GROUPS];
} rubraview_toolbox_shape_t;

rubraview_toolbox_shape_t rubraview_box_toolbox_shape(const rubraview_box_t *box);
rubraview_toolbox_layout_t rubraview_toolbox_layout_shaped(const rubraview_tile_metrics_t *metrics,
                                                          const rubraview_toolbox_shape_t *shape);

/* ---- A box's own size (owner, 2026-09-29) ---- */
#define RUBRAVIEW_BOX_SCALE_MIN 0.75
#define RUBRAVIEW_BOX_SCALE_MAX 2.0
/** The metrics with the box's columns and scale applied; the anchor keeps its size. */
rubraview_tile_metrics_t rubraview_box_metrics(const rubraview_box_t *box, const rubraview_tile_metrics_t *base);
/** Columns and scale kept within what the box can show; 0 columns stays "the default". */
void rubraview_box_set_size(rubraview_box_t *box, int32_t columns, double scale);
/**
 * The grip: a square on the anchor's row, beside the pin, while the box is
 * open and docked. Pressed there, a drag sizes the box: sideways changes
 * how many a row, up or down how big they are, pulling away from the box
 * making it bigger. begin returns false when the point is not on the grip;
 * drag returns true when the size changed.
 */
rubraview_rect_t rubraview_box_grip_rect(const rubraview_box_t *box, const rubraview_tile_metrics_t *metrics);
bool rubraview_box_grip_begin(rubraview_box_t *box, const rubraview_tile_metrics_t *metrics, double px, double py);
bool rubraview_box_grip_drag(rubraview_box_t *box, const rubraview_tile_metrics_t *metrics, double px, double py);
void rubraview_box_grip_end(rubraview_box_t *box);

rubraview_toolbox_layout_t rubraview_toolbox_layout(const rubraview_tile_metrics_t *metrics, int32_t count, bool timeline);
rubraview_rect_t rubraview_toolbox_button_rect(const rubraview_toolbox_layout_t *layout,
                                               const rubraview_tile_metrics_t *metrics, int32_t index);

rubraview_box_t rubraview_box_create(rubraview_box_kind_t kind, double anchor_x, double anchor_y, int32_t tile_count);

/**
 * The collapsed anchor bar: two squares side by side, so twice
 * `anchor_size` wide and one `anchor_size` tall.
 */
rubraview_rect_t rubraview_box_anchor_rect(const rubraview_box_t *box, const rubraview_tile_metrics_t *metrics);

/** RV-400: is the box a bar along the bottom now (asked for, and not in a window of its own)? */
bool rubraview_box_is_bar(const rubraview_box_t *box);
/** RV-400: a bar or a box from now on: a bar is pinned at first (it is there to be seen), a box folds again. */
void rubraview_box_set_bar(rubraview_box_t *box, bool bar);

/** RV-400: what a selection [a, b) of the name as the strip shows it copies, `shown` being `whole` or its beginning and
 *  an ellipsis: up to where it was cut the name's own bytes, past it the rest of the name too. */
proven_u8str_view_t rubraview_strip_selected(proven_u8str_view_t shown, proven_u8str_view_t whole, size_t a, size_t b);

/** One half of that bar, for painting the two buttons. */
rubraview_rect_t rubraview_box_anchor_half_rect(const rubraview_box_t *box,
                                                const rubraview_tile_metrics_t *metrics,
                                                rubraview_anchor_half_t half);

/** Which half the point is over, or NONE. */
rubraview_anchor_half_t rubraview_box_anchor_half_at(const rubraview_box_t *box,
                                                      const rubraview_tile_metrics_t *metrics,
                                                      double px, double py);

/**
 * Feed the pointer. Only the hover half opens the box; resting on the
 * click half does nothing, which is the point of having two.
 * Returns true when the state changed.
 */
bool rubraview_box_pointer(rubraview_box_t *box, const rubraview_tile_metrics_t *metrics,
                           double px, double py);

/**
 * Feed a click. The click half toggles the box open and locked; the
 * hover half pins what hovering already opened, so it stays when the
 * pointer leaves. A click anywhere else is not this box's business.
 * Returns true when the click was taken.
 */
bool rubraview_box_click(rubraview_box_t *box, const rubraview_tile_metrics_t *metrics,
                         double px, double py);

/**
 * A box's place as a share of the room it can move in (owner, 2026-10-11):
 * 0 against the left or top `margin`, 1 against the right or bottom one.
 * A window of another size puts the box the same part of the way across,
 * and always inside. `size` is the anchor's along that axis.
 */
double rubraview_box_share_place(double share, double window, double size, double margin);
/** The share that puts a box at `position` — brought inside when it is not. */
double rubraview_box_share_of(double position, double window, double size, double margin);

/**
 * Put the box back in its corner, fully inside the window, and dock it
 * if it had been dragged out. This is the answer to a floating box that
 * has wandered somewhere the reader cannot reach.
 */
void rubraview_box_snap_home(rubraview_box_t *box, const rubraview_tile_metrics_t *metrics,
                             double window_width, double window_height);

/**
 * Once a frame: an open box keeps the side of its anchor it opened on; a
 * folded one (or one in a window of its own) forgets it.
 */
void rubraview_box_keep_side(rubraview_box_t *box, const rubraview_tile_metrics_t *metrics);

/** The box's current outer rectangle: the anchor when collapsed, the whole grid when expanded. */
rubraview_rect_t rubraview_box_bounds(const rubraview_box_t *box, const rubraview_tile_metrics_t *metrics);

/** The rectangle of one tile in the expanded grid, in client coordinates. */
rubraview_rect_t rubraview_box_tile_rect(const rubraview_box_t *box, const rubraview_tile_metrics_t *metrics, int32_t tile_index);

/** Which tile is under the point, or -1 for none (including when collapsed). */
int32_t rubraview_box_tile_at(const rubraview_box_t *box, const rubraview_tile_metrics_t *metrics, double px, double py);

/**
 * §3.6.3: move the anchor. The Menu Box is clamped so its whole
 * expanded body stays inside the client area; the Toolbox may be
 * dragged past the edge, which is how it detaches.
 */
void rubraview_box_drag_to(rubraview_box_t *box, const rubraview_tile_metrics_t *metrics,
                           double new_x, double new_y, double window_width, double window_height);

/**
 * §3.6.1: the toolbox becomes a detached window once dragged more than
 * `threshold` pixels beyond the client edge. Returns true if the state
 * changed. The menu box never detaches.
 */
bool rubraview_box_update_detach(rubraview_box_t *box, const rubraview_tile_metrics_t *metrics,
                                 double window_width, double window_height, double threshold);

/* The pin, a square beside the anchor while the box is open (owner,
   2026-09-22: right of it, left when the window has no room), in client
   coordinates; empty while the box is folded or detached. The toolbox's seek bar and
   name rows likewise (empty for the menu, or with no film). */
rubraview_rect_t rubraview_box_pin_rect(const rubraview_box_t *box, const rubraview_tile_metrics_t *metrics);
rubraview_rect_t rubraview_box_timeline_rect(const rubraview_box_t *box, const rubraview_tile_metrics_t *metrics);
rubraview_rect_t rubraview_box_title_rect(const rubraview_box_t *box, const rubraview_tile_metrics_t *metrics);

/** The pin reads "on" for a pinned box and for one the left half's click opened. */
bool rubraview_box_pin_shown_on(const rubraview_box_t *box);

/**
 * A click on the pin: on, the box stays open when the pointer leaves;
 * off, it is an ordinary hover-opened box again and folds when left.
 * False (nothing done) when the click is not on the pin.
 */
bool rubraview_box_pin_click(rubraview_box_t *box, const rubraview_tile_metrics_t *metrics, double px, double py);

/**
 * What the part of the box under a point does, said when the pointer rests
 * there (owner, 2026-10-14, RV-116): the anchor's two halves, the pin, the
 * grip, the seek bar. Empty over a button (its name is said in the strip)
 * and away from the box.
 */
proven_u8str_view_t rubraview_box_hint(const rubraview_box_t *box, const rubraview_tile_metrics_t *metrics, double px, double py);

/** Dragging a detached toolbox back over the canvas docks it again. */
bool rubraview_box_dock(rubraview_box_t *box);

void rubraview_box_hover_enter(rubraview_box_t *box);
void rubraview_box_hover_leave(rubraview_box_t *box);
void rubraview_box_click_anchor(rubraview_box_t *box); /* toggles the click-to-lock state */
/* 1.25.0 (owner, 2026-10-20: "F 아이콘 클릭해도 Pin 상태가 되지 않게"): open as a hover opens it, or fold it
   (the pin with it); never locked, so the pin stays as it was asked. */
void rubraview_box_click_open(rubraview_box_t *box);
void rubraview_box_dismiss(rubraview_box_t *box);      /* Esc, or a click outside; a pinned box stays */

/** §3.6.1 pin: pinned, the box is open and stays open — no idle collapse, no dismissal. */
void rubraview_box_set_pinned(rubraview_box_t *box, bool pinned);

/**
 * True once for each time the box goes from collapsed to open, however it
 * was opened (a click, hovering, a key). `was_open` is the caller's memory
 * of the last answer. The menu box starts again at its root there: a menu
 * that reopened where it was left put the reader's next tap on whatever
 * sat in that place one level down (Delete, where the root had Show).
 */
bool rubraview_box_just_opened(const rubraview_box_t *box, bool *was_open);

/**
 * §3.6.3: advance the idle timer; an unpinned, hover-expanded box
 * collapses after `grace_seconds` (0.5 s in the RFC). Returns true when
 * this call collapsed it.
 */
bool rubraview_box_tick(rubraview_box_t *box, double delta_seconds, double grace_seconds);

/* ---- D-15: how see-through a box is ---- */

#define RUBRAVIEW_BOX_OPACITY_MIN 30.0    /* percent: never so faint the box cannot be found */
#define RUBRAVIEW_BOX_OPACITY_MAX 100.0
#define RUBRAVIEW_BOX_OPACITY_STEP 5.0

/**
 * Alt + wheel over a box: `notches` wheel notches (positive away from the
 * reader, more opaque) from `percent`, on the 5 % grid, kept within
 * 30–100 %.
 */
double rubraview_box_opacity_step(double percent, double notches);

/* The Floating Icon Group's own buttons (F, T, P, R), as a percent of their size (owner, 2026-10-26, RV-178). */
#define RUBRAVIEW_WIDGET_SIZE_MIN 50.0
#define RUBRAVIEW_WIDGET_SIZE_MAX 250.0
#define RUBRAVIEW_WIDGET_SIZE_STEP 10.0

/** The wheel over R: `notches` (positive away from the reader, larger) from `percent`, on the 10 % grid, 50–250 %. */
double rubraview_box_widget_size_step(double percent, double notches);
/** A saved or typed size kept within 50–250 % (100 for anything that is not a number). */
double rubraview_box_widget_size_clamp(double percent);

/** A colour with its alpha scaled by `percent` (of what it had); red, green and blue untouched. */
uint32_t rubraview_box_fade(uint32_t argb, double percent);

/*
 * The seek buttons' choices (owner, 2026-10-09). A tap on "back" or
 * "forward" seeks five seconds. Held, a row of longer steps opens over the
 * button — 5 s, 10 s, 30 s, 1 min, 5 min — and the pointer, still down, is
 * dragged onto one; letting go there seeks by it, letting go anywhere else
 * does nothing. For "back" the row is mirrored, so further from the button
 * is further back.
 */
#define RUBRAVIEW_SEEKFAN_COUNT 5
#define RUBRAVIEW_SEEKFAN_HOLD_SECONDS 0.4

typedef struct rubraview_seekfan {
    bool    down;        /* a seek button is being pressed */
    bool    open;        /* held long enough: the row is up */
    bool    forward;
    double  pressed_at;
    rubraview_rect_t tile;   /* the button that was pressed */
    int32_t hover;       /* the choice under the pointer, -1 none */
} rubraview_seekfan_t;

/** The step of choice `i` in seconds, and its caption ("5s" ... "5m"). */
double rubraview_seekfan_seconds(int32_t i);
const char *rubraview_seekfan_label(int32_t i);

void rubraview_seekfan_press(rubraview_seekfan_t *fan, bool forward, double now, rubraview_rect_t tile);

/** Each pass while a button is down. True the moment the row opens. */
bool rubraview_seekfan_tick(rubraview_seekfan_t *fan, double now);

/**
 * Where choice `i` is drawn: a row of buttons the tile's size over the
 * tile, centred on it and kept inside `bounds_width`; under the tile when
 * there is no room over it.
 */
rubraview_rect_t rubraview_seekfan_button(const rubraview_seekfan_t *fan, int32_t i, double gap,
                                          double bounds_width, double bounds_height);

/** The pointer moved (still down): which choice it is over. */
void rubraview_seekfan_pointer(rubraview_seekfan_t *fan, double x, double y, double gap,
                               double bounds_width, double bounds_height);

/**
 * The button was let go. The seconds to seek by, signed: five for a tap,
 * the chosen step from the open row, 0 when the row was open and the
 * pointer on none of it (or nothing was down).
 */
double rubraview_seekfan_release(rubraview_seekfan_t *fan);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_UI_BOX_H */
