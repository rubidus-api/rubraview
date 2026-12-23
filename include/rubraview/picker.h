#ifndef RUBRAVIEW_PICKER_H
#define RUBRAVIEW_PICKER_H

#include "rubraview/core.h"
#include "rubraview/pal/pal_fs.h"
#include "rubraview/ui_virtual.h"
#include "rubraview/ui_box.h"
#include "rubraview/pagesource.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The in-app Metro tile file picker (RFC-0001 §3.15.2), modelled without
 * a renderer: breadcrumb segmentation, the virtualised tile grid,
 * type-ahead jumping (§3.15.4 point 1), and multi-select with its
 * selection metrics. The native COM dialog (§3.15.1) already exists as a
 * PAL backend; this is the touch-first alternative for mobile Remote
 * Desktop, where a 12 px list font is unusable.
 */

#define RUBRAVIEW_PICKER_MAX_CRUMBS 32

/**
 * §3.15.2: every path segment becomes its own tappable tile. Each crumb
 * carries the prefix that navigating to it would open, so tapping
 * "Comics" in "C:/Comics/Berserk" opens "C:/Comics".
 */
typedef struct rubraview_breadcrumb {
    proven_u8str_view_t label;  /* the segment itself, e.g. "Comics" */
    proven_u8str_view_t prefix; /* the path up to and including it */
} rubraview_breadcrumb_t;

typedef struct rubraview_breadcrumbs {
    rubraview_breadcrumb_t items[RUBRAVIEW_PICKER_MAX_CRUMBS];
    size_t count;
} rubraview_breadcrumbs_t;

/**
 * The PC page (owner, 2026-09-28: "시스템 전체 다 볼 수 있게"): every
 * drive and the usual folders, listed by rubraview_pal_fs_list_places.
 * The picker keeps it as its folder under this name, which no real path
 * can spell.
 */
#define RUBRAVIEW_PICKER_PLACES "::pc"

/**
 * R392: whether `name` holds every word of `words`, in any order, the case of ASCII letters aside; words are parted by
 * spaces, tabs and the ideographic space. No word at all: it does.
 */
bool rubraview_picker_name_holds_words(proven_u8str_view_t name, proven_u8str_view_t words);

bool rubraview_picker_is_places(proven_u8str_view_t dir);

/**
 * The recent files as a place of their own (owner, 2026-10-16): the same
 * screen, tiles or details, sorting and choosing as a folder. Its crumbs
 * are PC > Recent, and `..` is the PC page.
 */
#define RUBRAVIEW_PICKER_RECENT "::recent"

bool rubraview_picker_is_recent(proven_u8str_view_t dir);

/**
 * Special merged Desktop place (R343, D-390): lists filesystem items shown
 * on the Desktop (user Desktop, Public Desktop, and other filesystem Desktop
 * folders), each keeping its real path on disk. Navigating to an absolute
 * folder path lists only that directory.
 */
#define RUBRAVIEW_PICKER_DESKTOP "::desktop"

bool rubraview_picker_is_desktop(proven_u8str_view_t dir);

/**
 * The folder `..` opens: the parent, or the PC page from a root ("C:",
 * "C:/", "/", "//server/share") or a bare relative name. Empty for the
 * PC page itself and for an empty path.
 */
proven_u8str_view_t rubraview_picker_parent(proven_u8str_view_t dir);

/**
 * RV-373 (R407): the row of `listing` that the folder `was` (left by Up, Back, a breadcrumb, an archive left) is or
 * lies in: the folder or archive just left, to be lit and brought into sight. Its index, `..` never; SIZE_MAX when
 * none is (a sibling, a folder further in). The longest such path wins.
 */
size_t rubraview_picker_came_from(const rubraview_fs_listing_t *listing, proven_u8str_view_t was);

/**
 * Inside the archive being read (owner, 2026-09-28: moving around a comic
 * quickly). The picker names a place in it as the archive's own path and
 * the folder inside, "D:/Comics/Big.cbz/Vol 1"; the archive's path alone
 * is its top. True when `dir` is such a place; `inner` is the part after
 * the archive, without separators at its ends. Either separator, and
 * letters in either case, as Windows compares paths.
 */
bool rubraview_picker_inside_archive(proven_u8str_view_t dir, proven_u8str_view_t archive_path, proven_u8str_view_t *out_inner);

#define RUBRAVIEW_PICKER_NOT_A_PAGE ((size_t)-1)

typedef struct rubraview_archive_level {
    rubraview_fs_listing_t listing;   /* its folders, then its pages, in the book's order */
    size_t *page_of;                  /* one per entry: the page's index, or NOT_A_PAGE for a folder */
} rubraview_archive_level_t;

/**
 * One level of an open archive: the folders and pages directly in
 * `inner`, from the source's pages (which are in the book's order, a
 * folder's pages together). Paths are the archive's path joined with the
 * inside, NUL-terminated in `arena`.
 */
rubraview_archive_level_t rubraview_picker_archive_level(proven_arena_t *arena, proven_u8str_view_t archive_path,
                                                         const rubraview_page_ref_t *pages, size_t page_count,
                                                         proven_u8str_view_t inner);

/**
 * A path typed into the picker's path box (owner, 2026-09-28), cleaned:
 * spaces and the quotes Explorer's "Copy as path" adds are dropped, a
 * trailing separator goes (not a root's), a bare drive "C:" becomes
 * "C:/", and a relative name is joined to `current` unless that is the
 * PC page. Empty when nothing is left. NUL-terminated, in `arena`.
 */
proven_u8str_view_t rubraview_picker_typed_path(proven_arena_t *arena, proven_u8str_view_t typed, proven_u8str_view_t current);

/**
 * Split a path into tappable segments, after a first "PC" chip that
 * opens the PC page. Slices point into `path`.
 */
rubraview_breadcrumbs_t rubraview_picker_breadcrumbs(proven_u8str_view_t path);

/** RV-387 (R420): what the file browser is doing, said by its path bar's colour and in its status line. */
typedef enum rubraview_browse_mode {
    RUBRAVIEW_BROWSE_FOLDER,    /* a folder of the disk */
    RUBRAVIEW_BROWSE_ARCHIVE,   /* inside an archive looked into */
    RUBRAVIEW_BROWSE_BOOK,      /* the pages of the book being read */
    RUBRAVIEW_BROWSE_CHOOSE,    /* choosing a file or a folder for another window */
    RUBRAVIEW_BROWSE_ADD,       /* picking what to add to the list */
    RUBRAVIEW_BROWSE_COUNT
} rubraview_browse_mode_t;

/** RV-387: the mode, the most particular first: an archive, a book, choosing, adding, else a folder. */
rubraview_browse_mode_t rubraview_browse_mode_of(bool in_archive, bool in_book, bool choosing, bool adding);

/** RV-387: the mode's colour (0xAARRGGBB, opaque): laid thin over the path bar, whole under its line. */
uint32_t rubraview_browse_mode_colour(rubraview_browse_mode_t mode);

/** RV-387: the mode in words, for the status line ("Inside an archive" ...; English, translated by the caller). */
const char *rubraview_browse_mode_words(rubraview_browse_mode_t mode);

/** RV-387: the first of `crumbs` inside `archive` (its own chip: the one whose path is it), or `crumbs->count`. */
size_t rubraview_picker_archive_crumb(const rubraview_breadcrumbs_t *crumbs, proven_u8str_view_t archive);

/**
 * RV-229: the first of `n` chips (`widths[i]` wide, `gap` after each) shown in `room` when they do not all fit — the
 * last ones kept, after a chip `more_w` wide standing for those left out. 0 when they all fit; the last one alone
 * (n - 1) when not even it and that chip fit.
 */
size_t rubraview_picker_crumbs_first(const double *widths, size_t n, double gap, double room, double more_w);

/**
 * RV-317 (D-388): overflowing horizontal strip with left/right scroll arrow buttons.
 * When content_w <= width + 0.5, overflow is false and view_x..view_x+view_w occupies
 * the full strip width with no arrows. Otherwise arrow_w is reserved at both ends
 * (clamped if width is very small) and scroll is clamped to [0, max_scroll].
 */
typedef struct rubraview_hstrip {
    double x, y, width, height;
    double view_x, view_w;
    double arrow_w;
    double scroll, max_scroll;
    bool overflow;
    bool can_left, can_right;
} rubraview_hstrip_t;

rubraview_hstrip_t rubraview_hstrip_layout(double x, double y, double width, double height,
                                           double arrow_w, double content_w, double scroll);

/** Steps strip scroll left (dir < 0) or right (dir > 0) by ~65% of the viewport (min 60 px). */
double rubraview_hstrip_step(const rubraview_hstrip_t *strip, int dir);

/** Returns -1 on the left scroll arrow, +1 on the right scroll arrow, or 0 otherwise. */
int rubraview_hstrip_hit_arrow(const rubraview_hstrip_t *strip, double px, double py);

/**
 * RV-317 (D-388): full-window two-column Favourites + Places popup layout below `top`:
 * left column holds the current-folder star toggle and favourites; right column holds
 * Recent, PC, special folders, and drives.
 */
typedef enum rubraview_favpop_hit {
    RUBRAVIEW_FAVPOP_HIT_NONE = 0,
    RUBRAVIEW_FAVPOP_HIT_MANAGE,
    RUBRAVIEW_FAVPOP_HIT_CLOSE,
    RUBRAVIEW_FAVPOP_HIT_STAR_TOGGLE,
    RUBRAVIEW_FAVPOP_HIT_FAV_ROW,
    RUBRAVIEW_FAVPOP_HIT_PLACE_ROW,
    RUBRAVIEW_FAVPOP_HIT_LEFT_SB,
    RUBRAVIEW_FAVPOP_HIT_RIGHT_SB,
    RUBRAVIEW_FAVPOP_HIT_FILE_STAR,   /* R359: the picked files added */
} rubraview_favpop_hit_t;

typedef struct rubraview_favpop_layout {
    rubraview_rect_t popup;
    rubraview_rect_t header;
    rubraview_rect_t manage_btn;
    rubraview_rect_t close_btn;
    rubraview_rect_t left_pane;
    rubraview_rect_t right_pane;
    rubraview_rect_t divider;
    rubraview_rect_t left_heading;
    rubraview_rect_t star_btn;        /* the folder on screen in or out: the star row's left half */
    rubraview_rect_t file_btn;        /* R359: the picked files added: its right half */
    rubraview_rect_t left_list;
    rubraview_rect_t left_sb;
    rubraview_rect_t right_heading;
    rubraview_rect_t right_list;
    rubraview_rect_t right_sb;
    double row_h;
    double row_gap;
    double sb_w;
    size_t left_vis_rows;
    size_t right_vis_rows;
} rubraview_favpop_layout_t;

rubraview_favpop_layout_t rubraview_favpop_place(double top, double win_w, double win_h, double dpi);

rubraview_favpop_hit_t rubraview_favpop_hit(const rubraview_favpop_layout_t *lo,
                                            double px, double py,
                                            size_t fav_first, size_t fav_count,
                                            size_t place_first, size_t place_count,
                                            size_t *out_index);

typedef enum rubraview_favchip_part {
    RUBRAVIEW_FAVCHIP_NONE = 0,
    RUBRAVIEW_FAVCHIP_OPEN,
    RUBRAVIEW_FAVCHIP_EDIT,
    RUBRAVIEW_FAVCHIP_DELETE,
} rubraview_favchip_part_t;

typedef struct rubraview_favchip_rect {
    rubraview_rect_t chip;
    rubraview_rect_t open_btn;   /* label portion: activates / drags */
    rubraview_rect_t edit_btn;   /* pen icon */
    rubraview_rect_t del_btn;    /* X icon */
    uint32_t         row;
} rubraview_favchip_rect_t;

/** Inline wrapped chip layout for `favpop` left pane. Populates `out[i]` in un-scrolled coordinates relative to `list.y`;
    subtract `first_row * row_step` to draw. Returns total wrapped row count, writes visible row count to `out_vis_rows`. */
size_t rubraview_favpop_chips_layout(rubraview_rect_t list, const double *text_widths, size_t count, double dpi,
                                     rubraview_favchip_rect_t *out, size_t *out_vis_rows);
double rubraview_favpop_chip_row_step(double dpi);
rubraview_favchip_part_t rubraview_favpop_chips_hit(rubraview_rect_t list, const rubraview_favchip_rect_t *chips, size_t count,
                                                    size_t first_row, double row_step, double px, double py, size_t *out_index);
size_t rubraview_favpop_chips_drop_index(rubraview_rect_t list, const rubraview_favchip_rect_t *chips, size_t count,
                                         size_t first_row, double row_step, double px, double py);
size_t rubraview_favpop_chips_nav(const rubraview_favchip_rect_t *chips, size_t count, size_t current, int dx, int dy);

/** RV-248: items laid left to right as a line of inline words wraps: one that does not fit what is left of its line
    starts the next (one wider than the whole room stands alone on its own). row_of[i] gets each item's line, x_of[i]
    its left within the room; either may be NULL. The number of lines, 0 for no items. */
size_t rubraview_flow_inline(const double *widths, size_t n, double gap, double room, uint32_t *row_of, double *x_of);

/*
 * How a tap picks (owner, 2026-09-23: "쉬프트나 컨트롤 입력 없이"). A mode
 * is turned on by its own button and stays on until it is turned off, so
 * a reader on a touch screen never holds a modifier down.
 */
typedef enum rubraview_picker_mode {
    RUBRAVIEW_PICK_SINGLE = 0,   /* a tap opens the item */
    RUBRAVIEW_PICK_INDIVIDUAL,   /* a tap turns one item's selection on or off */
    RUBRAVIEW_PICK_RANGE,        /* two taps invert everything between them */
} rubraview_picker_mode_t;

/** No range is being marked out. */
#define RUBRAVIEW_PICKER_NO_ANCHOR ((size_t)-1)

typedef struct rubraview_picker {
    const rubraview_fs_listing_t *listing; /* the current directory, already sorted by the caller */
    double tile_extent;      /* one tile's height plus gutter, along the scroll axis */
    double viewport_extent;
    double scroll_offset;
    int32_t columns;         /* tiles per row */
    size_t  focus;           /* the item type-ahead and the keyboard move */
    bool    multi_select;
    bool   *selected;        /* caller-owned, listing->count entries, or NULL when single-select */
    rubraview_picker_mode_t mode;
    size_t  range_anchor;    /* the first tap of a range, or RUBRAVIEW_PICKER_NO_ANCHOR */
} rubraview_picker_t;

rubraview_picker_t rubraview_picker_create(const rubraview_fs_listing_t *listing,
                                           double tile_extent, double viewport_extent, int32_t columns);

/** The rows currently on screen, expressed as an item range. */
rubraview_virtual_range_t rubraview_picker_visible(const rubraview_picker_t *picker);

void rubraview_picker_scroll_by(rubraview_picker_t *picker, double delta);

/** Scroll so the focused item is on screen. */
void rubraview_picker_reveal_focus(rubraview_picker_t *picker);

/** RV-249: PgDn (down) or PgUp moves the focus by the rows a screen holds (one at least), in its column; past the
    end it stops on the last item, before the start on the first. The focus is then revealed. */
void rubraview_picker_page(rubraview_picker_t *picker, bool down);

/**
 * §3.15.4 point 1: pressing a letter jumps to the next entry starting
 * with it, wrapping around, so repeated presses cycle through matches.
 * Returns true when the focus moved.
 */
bool rubraview_picker_type_ahead(rubraview_picker_t *picker, char letter);

/** Toggle one item's selection; a no-op outside multi-select mode. */
void rubraview_picker_toggle(rubraview_picker_t *picker, size_t index);

/** Turn a mode on or off. Switching forgets a half-marked range; the selection stays. */
void rubraview_picker_set_mode(rubraview_picker_t *picker, rubraview_picker_mode_t mode);

/**
 * A tap on an item. True when the tap picked (so the caller does not open
 * it): in `INDIVIDUAL` it turned that one on or off; in `RANGE` it either
 * marked the start — which is inverted at once, so the reader sees it —
 * or inverted the rest of the way to it. False in `SINGLE`, and for a
 * folder, which is opened rather than picked.
 */
bool rubraview_picker_tap(rubraview_picker_t *picker, size_t index);

/**
 * Every file whose name ends in `ext` (".jpg", case does not matter) is
 * turned on, or off. Returns how many changed.
 */
size_t rubraview_picker_select_extension(rubraview_picker_t *picker, proven_u8str_view_t ext, bool on);

/** Nothing selected, and no range half-marked. */
void rubraview_picker_clear_selection(rubraview_picker_t *picker);

/** Every file selected (folders are opened, not picked); returns how many are. */
size_t rubraview_picker_select_all(rubraview_picker_t *picker);

/** True when every file is selected (and there is at least one). */
bool rubraview_picker_all_selected(const rubraview_picker_t *picker);

/**
 * The one button that selects all and lets all go (owner, 2026-10-16):
 * "Select all" until every file is selected, then "Deselect all".
 */
const char *rubraview_picker_select_label(const rubraview_picker_t *picker);

/* ---- The details view's columns and their order (owner, 2026-10-16) ---- */

typedef enum rubraview_picker_sort_key {
    RUBRAVIEW_PICKER_SORT_NAME = 0,
    RUBRAVIEW_PICKER_SORT_TYPE,        /* the extension */
    RUBRAVIEW_PICKER_SORT_SIZE,
    RUBRAVIEW_PICKER_SORT_CREATED,
    RUBRAVIEW_PICKER_SORT_MODIFIED,
    RUBRAVIEW_PICKER_SORT_RESOLUTION,  /* width x height, as pixels */
    RUBRAVIEW_PICKER_SORT_LENGTH,      /* a film's or a song's */
    RUBRAVIEW_PICKER_SORT_RATING,      /* RV-333: last, so a number kept in settings keeps its meaning */
    RUBRAVIEW_PICKER_SORT_COUNT,
} rubraview_picker_sort_key_t;

/** What a file is, once it has been opened for its thumbnail; zero until then. */
typedef struct rubraview_picker_media {
    int32_t width, height;
    double  seconds;
    int32_t rating;   /* RV-333: 1..5, -1 rejected, 0 none */
} rubraview_picker_media_t;

/** The column's heading ("Name", "Type", ...). */
const char *rubraview_picker_sort_name(rubraview_picker_sort_key_t key);

/**
 * The order to show `listing` in, by `key`, ascending or not, written into
 * `order` (a permutation of 0..count-1). ".." stays first and folders come
 * before files whichever way; names break ties in the viewer's natural
 * order. `media` (one per entry, or NULL) gives resolution and length; a
 * file not read yet goes after the read ones in both directions.
 */
void rubraview_picker_sort_order(const rubraview_fs_listing_t *listing, const rubraview_picker_media_t *media,
                                 rubraview_picker_sort_key_t key, bool descending, size_t *order);

/**
 * Same as `rubraview_picker_sort_order`, with explicit control over whether
 * folders come before files (`folders_first == true`) or files come before
 * folders (`folders_first == false`). `".."` always stays first either way.
 */
void rubraview_picker_sort_order_ex(const rubraview_fs_listing_t *listing, const rubraview_picker_media_t *media,
                                    rubraview_picker_sort_key_t key, bool descending, bool folders_first, size_t *order);

/**
 * Stably partition `listing` into `".."`, then folders/files (or files/folders
 * when `folders_first` is false), preserving each group's existing order.
 */
void rubraview_picker_partition_order(const rubraview_fs_listing_t *listing, bool folders_first, size_t *order);

#define RUBRAVIEW_PICKER_COL_MIN_W   40.0
#define RUBRAVIEW_PICKER_COL_MAX_W   600.0
#define RUBRAVIEW_PICKER_NAME_MIN_W  240.0
#define RUBRAVIEW_PICKER_NAME_HARD_W 120.0

typedef struct rubraview_picker_cols {
    double name_x;
    double x[RUBRAVIEW_PICKER_SORT_COUNT];      /* where each begins; Name's end is the first visible column after it */
    double w[RUBRAVIEW_PICKER_SORT_COUNT];      /* how wide (scaled px), 0 when auto-dropped */
} rubraview_picker_cols_t;

/* R394: every `order` holds all the columns left to right, Name (0) among them. Before the first: the check boxes' room. */
#define RUBRAVIEW_PICKER_LEAD_W   36.0
#define RUBRAVIEW_PICKER_TAIL_W   18.0   /* details: the scroll bar's room at the right */

/** Compute column x/w geometry (scaled pixels) from logical widths `col_w` and left-to-right `order`. */
rubraview_picker_cols_t rubraview_picker_cols_layout(const double col_w[RUBRAVIEW_PICKER_SORT_COUNT],
                                                     const int order[RUBRAVIEW_PICKER_SORT_COUNT],
                                                     double win_w, double dpi);

/** A name's column wider than this is not kept (logical px). */
#define RUBRAVIEW_PICKER_NAME_MAX_W  4000.0

/**
 * R393: the details table, which may be wider than the window: every column is shown, at its width. Name is `col_w[0]`
 * wide; 0: what is left of the window, never less than RUBRAVIEW_PICKER_NAME_MIN_W. `scroll` (scaled px) moves it all to
 * the left, kept within what there is. `out_total`: the table's width (scaled px).
 */
rubraview_picker_cols_t rubraview_picker_cols_wide(const double col_w[RUBRAVIEW_PICKER_SORT_COUNT],
                                                   const int order[RUBRAVIEW_PICKER_SORT_COUNT],
                                                   double win_w, double dpi, double scroll, double *out_total);

/**
 * R393: the edge between `left_col` and `right_col` (either may be Name, 0; -1 at the right: the table's end) dragged by `dx_logical`
 * from where the drag began (`w_left0`, `w_right0`; `slack`: how much wider than the window the table was, logical px).
 * To the right the left column grows and the rest moves along; to the left it shrinks, and once the table is as wide
 * as the window the right column takes the room instead.
 */
void rubraview_picker_cols_drag(double col_w[RUBRAVIEW_PICKER_SORT_COUNT], int left_col, int right_col,
                                double w_left0, double w_right0, double slack, double dx_logical);

/**
 * R394: every column as wide as `need` (logical px) says and Name what is left of the window, so that nothing is beyond
 * its edge: where too little is left for Name, the others give up room, the widest most.
 */
void rubraview_picker_cols_fit(double col_w[RUBRAVIEW_PICKER_SORT_COUNT], const double need[RUBRAVIEW_PICKER_SORT_COUNT], double win_w);

/** R394: about how wide a text is, in letters (a Hangul or Han one nearly two): for choosing which ones to measure. */
double rubraview_text_width_guess(proven_u8str_view_t text);

/**
 * R393: where a name is parted into two lines: `fits` bytes fit on the first. At a space, '_' or '-' of the first line's
 * second half when there is one (it stays on the first line), else where it no longer fits, never inside a letter.
 */
size_t rubraview_picker_name_break(proven_u8str_view_t name, size_t fits);

/**
 * RV-333: the columns kept in settings ("62,84,...;1,2,3,...") into widths and order. One column fewer than there are
 * now (kept before the rating's) is taken, the last column at the end as it was given; anything else leaves both, and
 * is false. R393: ";<width>" after the order is Name's own width (col_w[0]), 0 without it.
 * R394: the order may hold 0 (Name); kept before that, Name is the first.
 */
bool rubraview_picker_cols_read(proven_u8str_view_t text, double col_w[RUBRAVIEW_PICKER_SORT_COUNT],
                                int order[RUBRAVIEW_PICKER_SORT_COUNT]);

/** The visible column immediately left of `edge_col`, or -1 when it is the first. */
int rubraview_picker_cols_left_of(const rubraview_picker_cols_t *cols,
                                  const int order[RUBRAVIEW_PICKER_SORT_COUNT], int edge_col);

/**
 * Resize the single boundary between `left_col` and `right_col` by `dx_logical`
 * without shifting any other boundary. `w_left0` and `w_right0` are logical px
 * at drag start (`w_left0` for `left_col == 0` is `cols.w[0] / dpi`).
 */
void rubraview_picker_cols_resize(double col_w[RUBRAVIEW_PICKER_SORT_COUNT],
                                  int left_col, int right_col,
                                  double w_left0, double w_right0,
                                  bool any_droppable_visible, double dx_logical);

/**
 * Compute the insertion slot among visible non-Name columns and its visual x
 * coordinate when dragging `drag_col` to `x`. Returns false when no move occurs.
 */
bool rubraview_picker_cols_drop_slot(const rubraview_picker_cols_t *cols,
                                     const int order[RUBRAVIEW_PICKER_SORT_COUNT],
                                     int drag_col, double x, int *out_slot, double *out_drop_x);

/** Apply a completed column drag of `drag_col` released at `x` to `order`. Returns true if changed. */
bool rubraview_picker_cols_reorder(const rubraview_picker_cols_t *cols,
                                   int order[RUBRAVIEW_PICKER_SORT_COUNT],
                                   int drag_col, double x);


/** §3.15.2: the bottom bar's "N files (M bytes)" metrics. */
void rubraview_picker_selection_metrics(const rubraview_picker_t *picker,
                                        size_t *out_count, uint64_t *out_total_bytes);

/**
 * D-110, the details view's cells. A size short enough for a column
 * ("1.2 MB"), and what kind of thing an entry is: "Folder", or its
 * extension in capitals ("JPG"), "File" without one. Both return the
 * length written, NUL-terminated, 0 when `cap` is too small.
 */
size_t rubraview_picker_size_text(char *buf, size_t cap, uint64_t bytes);
size_t rubraview_picker_type_text(char *buf, size_t cap, proven_u8str_view_t name, bool is_directory);

/**
 * RV-168, RV-169 (D-201): which of Settings > Files > Show's kinds (0 all, 1 pictures, 2 films, 3 music) a folder is
 * listed with when something of it is opened. `opened_kind` is the file's kind in the same numbers (0 for a folder);
 * with `same_kind` on and Show "all", a file brings its own kind only. A Show the reader chose stays. Out of range
 * is "all". RV-253: 4 is a text, which brings the texts (a kind of its own here, not one of Show's).
 */
int32_t rubraview_folder_show_for(int32_t show, int32_t opened_kind, bool same_kind);

/**
 * RV-192 (owner, 2026-10-30: "가로로 긴 파일, 세로로 긴 파일, 정사각형 비율 파일 등만 선택하거나 해제"):
 * files picked or let go by their shape, in the open-file screen and the list windows. A shape is
 * the size as shown (a photo turned as its EXIF says); square only when width and height are the
 * same to the pixel (the owner's choice).
 */
typedef enum rubraview_shape {
    RUBRAVIEW_SHAPE_UNKNOWN = 0,   /* not a picture or a film, or its size could not be read */
    RUBRAVIEW_SHAPE_WIDE,
    RUBRAVIEW_SHAPE_TALL,
    RUBRAVIEW_SHAPE_SQUARE,
    RUBRAVIEW_SHAPE_COUNT,
} rubraview_shape_t;

rubraview_shape_t rubraview_shape_of(int32_t width, int32_t height);

/* Over `n` rows — the indices in `rows`, or 0..n-1 when `rows` is NULL — into `selected` and
   `shapes`: how many of each shape there are, and how many of those are picked. */
void rubraview_shape_count(const bool *selected, const uint8_t *shapes, const size_t *rows, size_t n,
                           size_t total[RUBRAVIEW_SHAPE_COUNT], size_t picked[RUBRAVIEW_SHAPE_COUNT]);
/* The rows of shape `which` all picked, or, when they all already are, all let go. Returns how
   many there are; `*out_picked` (may be NULL) says which way they went. Others are not touched. */
size_t rubraview_shape_toggle(bool *selected, const uint8_t *shapes, const size_t *rows, size_t n,
                              rubraview_shape_t which, bool *out_picked);

/* Shapes already read, by path and modification time, so a second press or another order of the
   same files reads nothing again. Starts zeroed; grows as needed and starts over past a limit. */
typedef struct rubraview_shape_cache {
    struct rubraview_shape_slot *slots;
    size_t capacity, count;
    int64_t clock;   /* RV-210: counts the puts, newest highest */
} rubraview_shape_cache_t;

#define RUBRAVIEW_SHAPE_CACHE_MAX 65536u

bool rubraview_shape_cache_get(const rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t mtime,
                               rubraview_shape_t *out);
bool rubraview_shape_cache_put(rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t mtime,
                               rubraview_shape_t shape);
/* RV-202: a shape and a length (seconds; below 0 not known) kept together, the reader giving both at once. */
bool rubraview_shape_cache_put_length(rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t mtime,
                                      rubraview_shape_t shape, double seconds);
/* The length kept for the file: false when it was never read or its length is not known. */
bool rubraview_shape_cache_length(const rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t mtime, double *out_seconds);
/* RV-210: one slot a path, its time the file's; a time of 0 (a list's page) finds one read or seen this run. */
/* A picture's or a film's size as shown (its shape from it) and a length (0 or below: not known), read this run. */
bool rubraview_shape_cache_put_facts(rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t mtime,
                                     int32_t width, int32_t height, double seconds);
/* All kept for the file: false when it was never read. Width and height 0 when not known; seconds below 0 likewise. */
bool rubraview_shape_cache_facts(const rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t mtime,
                                 int32_t *out_width, int32_t *out_height, double *out_seconds);
/* One taken from the disk and not seen yet this run: its time, for the reader to check the file against. */
bool rubraview_shape_cache_unverified(const rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t *out_mtime);
/* The file's time is still `mtime`: what is kept for it stands. False when nothing with that time is kept. */
bool rubraview_shape_cache_confirm(rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t mtime);
/* The file on disk (rubraview facts 1): its lines taken in where this run has none for the path, not seen yet.
   Returns how many. */
size_t rubraview_shape_cache_parse(rubraview_shape_cache_t *cache, proven_u8str_view_t text_view);
/* The newest `max_entries` with a time, but those `kept_out` says (may be NULL), as the file's text (malloc'ed, ended by a NUL not counted in `*out_size`). */
char *rubraview_shape_cache_serialize(const rubraview_shape_cache_t *cache, size_t max_entries,
                                      bool (*kept_out)(void *context, proven_u8str_view_t path), void *context, size_t *out_size);
/* Kept for `path`, but with neither a size nor a length: nothing could be read from it. */
bool rubraview_shape_cache_knows_nothing(const rubraview_shape_cache_t *cache, proven_u8str_view_t path);
void rubraview_shape_cache_free(rubraview_shape_cache_t *cache);

/* D-260: the bottom row by place and by what is picked. Cancel and Open (OK) always show; these the rest. Nothing
   picked on disk shows none of them; in a book none; inside an archive only Extract (all of it when nothing is picked). */
enum {
    RUBRAVIEW_PICKER_SHOW_LIST     = 1u << 0,   /* Add to the list: something the viewer opens is picked */
    RUBRAVIEW_PICKER_SHOW_EXTRACT  = 1u << 1,   /* an archive is picked, or the screen is inside one */
    RUBRAVIEW_PICKER_SHOW_COMPRESS = 1u << 2,   /* files or folders of the disk are picked */
    RUBRAVIEW_PICKER_SHOW_FILES    = 1u << 3,   /* Recycle, Move to, Copy to: the same */
};
typedef struct rubraview_picker_place {
    bool in_book, in_archive, add_mode;
    size_t picked, picked_archives, picked_viewer;   /* the up entry never counted */
} rubraview_picker_place_t;
uint32_t rubraview_picker_bottom_shows(const rubraview_picker_place_t *place);
/** True when the bottom bar should offer a single-item Rename button. */
bool rubraview_picker_can_rename(const rubraview_picker_place_t *place, bool virtual_list);
/** Non-overlapping bottom bar button rects: action buttons left, `right_count` anchored right. */
void rubraview_picker_bottom_rects(double win_w, double win_h, double dpi,
                                   const double *pref_widths, int32_t count, int32_t right_count,
                                   rubraview_rect_t *out_rects);

/* R364 (D-410): what the open-file screen's actions act on. The check boxes and the focus are apart: a click moves
   the focus only. `one` is SIZE_MAX when the ticked ones are meant (`ticked` true), or when there is nothing. */
typedef struct rubraview_picker_operand {
    bool ticked;   /* the ticked rows */
    size_t one;    /* else this row alone, or SIZE_MAX: none */
} rubraview_picker_operand_t;
/* `alone` (a right click or a drag on a row not ticked, or a file key) wins while the focus is still on it; else the
   ticked rows when any is; else the focus when `focus_usable` (chosen by a click or a key, not `..`); else none. */
rubraview_picker_operand_t rubraview_picker_operand(const bool *ticked, size_t count, size_t focus, bool focus_usable, size_t alone);
bool rubraview_picker_operand_has(const rubraview_picker_operand_t *op, const bool *ticked, size_t count, size_t index);
/* R364: the same folder read again (after a file job, a refresh): `now_ticked[i]` set for each row of `now` whose name
   was ticked in `old` (names as bytes). Its table in `scratch`. Returns how many; 0 and nothing set without room. */
size_t rubraview_picker_carry_ticks(proven_arena_t *scratch, const rubraview_fs_listing_t *old, const bool *old_ticked,
                                    const rubraview_fs_listing_t *now, bool *now_ticked);

/** R386: the row of `listing` whose path is `path`; when none is (the file gone), the row `was` held, or the last one.
    0 in an empty listing. `found`, when given, says which. */
size_t rubraview_picker_refind(const rubraview_fs_listing_t *listing, proven_u8str_view_t path, size_t was, bool *found);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_PICKER_H */
