#ifndef RUBRAVIEW_UI_SETTINGS_H
#define RUBRAVIEW_UI_SETTINGS_H

#include "rubraview/core.h"
#include "rubraview/settings.h"
#include "rubraview/settings_doc.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The settings window's interpreter (§3.22, D-13): what is on screen,
 * what has focus, and what a key or a click does — worked out from the
 * page document, with no drawing in it.
 *
 * The window is a grid of fixed-width character cells. Every position
 * here is a cell (column, row); the drawing side multiplies by the
 * font's cell size. That is what lets one interpreter lay out every page
 * without a line of per-control code: a label is so many cells, a value
 * so many more, a slider a run of cells that fill.
 *
 *   col 0        list_cols     content_col
 *   ┌───────────┬──────────────────────────────────────────────┐ row 0
 *   │ General   │ Video                                        │
 *   │ Viewer    │                                              │
 *   │ …         │ ── Subtitles ─────────────────────────────── │
 *   │ > Video   │ Subtitle size     [########------------] 24 pt│
 *   │           │ Subtitle outline  [#####---------------]  2 px│
 *   │           │ (preview, 3 rows)                            │
 *   │           │                                              │
 *   │           │  [ Revert ]  [ Defaults ]  [ Close ]         │ rows - 1
 *   └───────────┴──────────────────────────────────────────────┘
 */

/* The window's rows (owner, 2026-10-18: the buttons at the top, where they
   are easy to reach and never cut off under a tall script): the page's
   title, the buttons, a blank row, the page; the last row is what the last
   action did. */
#define RUBRAVIEW_SETTINGS_TOP_ROWS   3
#define RUBRAVIEW_SETTINGS_BUTTON_ROW 1

typedef enum rubraview_settings_line_kind {
    RUBRAVIEW_LINE_SECTION = 0,
    RUBRAVIEW_LINE_SETTING,
    RUBRAVIEW_LINE_INFO,
    RUBRAVIEW_LINE_PREVIEW,
    RUBRAVIEW_LINE_TABLE,
    RUBRAVIEW_LINE_ACTION,
    RUBRAVIEW_LINE_NOTE,
} rubraview_settings_line_kind_t;

/** One laid-out line of the current page, in content rows (before scrolling). */
typedef struct rubraview_settings_line {
    rubraview_settings_line_kind_t kind;
    int32_t node;      /* index into the document's nodes */
    int32_t row;       /* first content row it occupies */
    int32_t height;    /* rows */
} rubraview_settings_line_t;

typedef enum rubraview_settings_button {
    RUBRAVIEW_BUTTON_NONE = -1,
    RUBRAVIEW_BUTTON_REVERT = 0,    /* back to what the file held when the window opened */
    RUBRAVIEW_BUTTON_DEFAULTS,      /* every setting (owner, 2026-10-17: three ways) */
    RUBRAVIEW_BUTTON_DEFAULTS_PAGE, /* the page's */
    RUBRAVIEW_BUTTON_DEFAULTS_ONE,  /* the setting the focus is on */
    RUBRAVIEW_BUTTON_CLOSE,         /* the file is written as the window closes */
    RUBRAVIEW_BUTTON_COUNT,
} rubraview_settings_button_t;

#define RUBRAVIEW_SETTINGS_VIEW_MAX_LINES 96
#define RUBRAVIEW_TABLE_ROWS 12   /* how tall a `table` line is until the viewer says how many rows it has */
#define RUBRAVIEW_TABLE_ROWS_MAX 1024

typedef struct rubraview_settings_view {
    const rubraview_settings_doc_t *doc;
    int32_t cols, rows;              /* the window, in cells */
    int32_t list_cols;               /* the page list on the left */
    int32_t content_col;             /* where the page starts */
    int32_t label_cols;              /* a setting's label column */
    int32_t page;
    /* R433 (RV-391 3a): the pages this view shows, `page_first` and `page_shown` of them (0: from there to the end);
       one page alone has no page list. The Settings window shows the pages before Keys, the keys window Keys. */
    int32_t page_first, page_shown;
    int32_t focus_line;              /* index into `lines`, or -1 when a button has focus */
    int32_t focus_button;            /* a button, or RUBRAVIEW_BUTTON_NONE */
    int32_t focus_part;              /* RV-120: on a row of two boxes, 0 the first, 1 the second; kept from row to row */
    int32_t scroll;                  /* the first content row shown */
    int32_t dragging_line;           /* a number being dragged, or -1 */
    int32_t table_rows;              /* how tall a `table` line is, in rows (the key bindings) */
    /* Other tables by name, as tall as the viewer says (owner, 2026-10-16: the folders kept out of Recent). */
    struct { proven_u8str_view_t name; int32_t rows; } named_tables[6];
    int32_t named_table_count;
    int32_t focus_row;               /* on a focused table line: which row (1.., row 0 is its heading) */

    rubraview_settings_line_t lines[RUBRAVIEW_SETTINGS_VIEW_MAX_LINES];
    size_t line_count;
    int32_t content_height;          /* rows the page needs */
    /* 1.30.1: what information lines say, so a long one is laid out over as many rows as it needs */
    void *info_user;
    size_t (*info)(void *user, proven_u8str_view_t source, char *buffer, size_t capacity);
} rubraview_settings_view_t;

rubraview_settings_view_t rubraview_settings_view_create(const rubraview_settings_doc_t *doc,
                                                         int32_t cols, int32_t rows);
/** R433: a view of `shown` pages from `first` (0 shown: to the document's end), on the first of them. */
rubraview_settings_view_t rubraview_settings_view_create_pages(const rubraview_settings_doc_t *doc, int32_t first,
                                                               int32_t shown, int32_t cols, int32_t rows);
/** R433: how many pages the view shows (from `page_first`); 0 without a document. */
int32_t rubraview_settings_view_page_count(const rubraview_settings_view_t *view);

/** 1.30.1: where information lines' values come from (the same as rubraview_settings_sources_t.info), so the
    layout gives a long one the rows it needs; laid out again. */
void rubraview_settings_view_set_info(rubraview_settings_view_t *view, void *user,
                                      size_t (*info)(void *user, proven_u8str_view_t source, char *buffer, size_t capacity));

/** The window changed size: lay the page out again, keeping the focus in sight. */
void rubraview_settings_view_resize(rubraview_settings_view_t *view, int32_t cols, int32_t rows);

/**
 * How many rows `table` lines have (a heading and the keymap's bindings,
 * say), so every row can be scrolled to rather than the first dozen.
 * Clamped to 1..RUBRAVIEW_TABLE_ROWS_MAX.
 */
void rubraview_settings_view_set_table_rows(rubraview_settings_view_t *view, int32_t rows);

/** How tall the table named `name` is (heading included); other tables keep `table_rows`. */
void rubraview_settings_view_set_named_table_rows(rubraview_settings_view_t *view, proven_u8str_view_t name, int32_t rows);

/** The name of the table line in focus (its `source`), empty when the focus is not on a table. */
proven_u8str_view_t rubraview_settings_view_focused_table(const rubraview_settings_view_t *view);

/** Focus row `row` (1 = the first below the heading) of the table named `name`, scrolled into sight; false when there is no such table. */
bool rubraview_settings_view_focus_table_row(rubraview_settings_view_t *view, proven_u8str_view_t name, int32_t row);

/** The screen row of row `row` of the table named `name`, or -1 when it is not on the page or scrolled out of sight. */
int32_t rubraview_settings_view_table_screen_row(const rubraview_settings_view_t *view, proven_u8str_view_t name, int32_t row);

/** Go to a page; focus its first setting. */
void rubraview_settings_view_set_page(rubraview_settings_view_t *view, int32_t page);

/** How many content rows are visible between the title and the buttons. */
int32_t rubraview_settings_view_visible_rows(const rubraview_settings_view_t *view);

/** A laid-out line's screen row, or -1 when it is scrolled out of sight. */
int32_t rubraview_settings_view_screen_row(const rubraview_settings_view_t *view, size_t line);

/** Where a button is: its first column and width, on the last row. */
void rubraview_settings_view_button_cells(const rubraview_settings_view_t *view,
                                          rubraview_settings_button_t button,
                                          int32_t *out_col, int32_t *out_width);

typedef enum rubraview_settings_key {
    RUBRAVIEW_SKEY_UP = 0, RUBRAVIEW_SKEY_DOWN, RUBRAVIEW_SKEY_LEFT, RUBRAVIEW_SKEY_RIGHT,
    RUBRAVIEW_SKEY_PAGE_UP, RUBRAVIEW_SKEY_PAGE_DOWN,   /* a value by ten steps */
    RUBRAVIEW_SKEY_SPACE, RUBRAVIEW_SKEY_ENTER,
    RUBRAVIEW_SKEY_TAB, RUBRAVIEW_SKEY_SHIFT_TAB,       /* the next / previous page */
    RUBRAVIEW_SKEY_HOME, RUBRAVIEW_SKEY_END,
    RUBRAVIEW_SKEY_ESCAPE,
    RUBRAVIEW_SKEY_DELETE,                              /* empties a path */
} rubraview_settings_key_t;

typedef enum rubraview_settings_event {
    RUBRAVIEW_SEVENT_NONE = 0,
    RUBRAVIEW_SEVENT_MOVED,      /* focus, scroll or page changed: redraw */
    RUBRAVIEW_SEVENT_CHANGED,    /* a value changed: apply it and redraw */
    RUBRAVIEW_SEVENT_EDIT_TEXT,  /* the focused setting is a path: let the reader pick it */
    RUBRAVIEW_SEVENT_CLEAR_TEXT, /* the focused path is to be emptied (Delete) */
    RUBRAVIEW_SEVENT_ACTION,     /* the focused action line was pressed: do what it names */
    RUBRAVIEW_SEVENT_TABLE_EDIT, /* Enter on a table row, or a click on the focused one: change it (a key binding) */
    RUBRAVIEW_SEVENT_TABLE_CLEAR,/* Delete on a table row: take its last value off */
    RUBRAVIEW_SEVENT_REVERT,
    RUBRAVIEW_SEVENT_DEFAULTS,
    RUBRAVIEW_SEVENT_DEFAULTS_PAGE,
    RUBRAVIEW_SEVENT_DEFAULTS_ONE,
    RUBRAVIEW_SEVENT_CLOSE,
    RUBRAVIEW_SEVENT_CHOOSE,     /* 1.24.0: a choice was clicked: list its words to pick from (the focused line's) */
    RUBRAVIEW_SEVENT_TYPE_NUMBER,/* 1.24.0: a number's value clicked, or Enter on it: let it be typed */
} rubraview_settings_event_t;

/** 1.24.0: a choice's word `index`, as the settings window shows it (a language by its own name). */
proven_u8str_view_t rubraview_settings_choice_word(const rubraview_setting_def_t *def, int32_t index);

/** How many cells of the grid `text` takes: a Hangul or CJK character two, a bidi mark none (RV-193: a column after it). */
int32_t rubraview_settings_text_cells(proven_u8str_view_t text);

rubraview_settings_event_t rubraview_settings_view_key(rubraview_settings_view_t *view,
                                                        rubraview_settings_t *settings,
                                                        rubraview_settings_key_t key);

/** On a focused table line, the row in focus as the `table_row` source counts it (1 = the first below the heading); otherwise -1. */
int32_t rubraview_settings_view_focused_table_row(const rubraview_settings_view_t *view);

/** The table row (1 = the first below the heading) under a cell, as a press would take it; -1 for none. */
int32_t rubraview_settings_view_table_row_at(const rubraview_settings_view_t *view, int32_t col, int32_t row);

/** The focused line's document node, or NULL when a button has focus. */
const rubraview_settings_node_t *rubraview_settings_view_focused_node(const rubraview_settings_view_t *view);
/** 1.24.0: the focused line's setting, or NULL when it is not a setting. */
const rubraview_setting_def_t *rubraview_settings_view_focused_def(const rubraview_settings_view_t *view);

/** A click, in cells. */
rubraview_settings_event_t rubraview_settings_view_press(rubraview_settings_view_t *view,
                                                          rubraview_settings_t *settings,
                                                          int32_t col, int32_t row);
/** The pointer moved with the button down: a dragged number follows it. */
rubraview_settings_event_t rubraview_settings_view_drag(rubraview_settings_view_t *view,
                                                         rubraview_settings_t *settings,
                                                         int32_t col);
void rubraview_settings_view_release(rubraview_settings_view_t *view);

/** A wheel turn over the page scrolls it. */
rubraview_settings_event_t rubraview_settings_view_scroll(rubraview_settings_view_t *view, int32_t rows);

/**
 * Live data for `info` lines and rows for `table` lines, from the viewer.
 * Both may be NULL; a line with no source shows a dash.
 */
typedef struct rubraview_settings_sources {
    void *user;
    /** Write the value of `source` into `buffer`; return its length. */
    size_t (*info)(void *user, proven_u8str_view_t source, char *buffer, size_t capacity);
    /** Write row `index` of table `source`; return its length, or 0 past the last row. */
    size_t (*table_row)(void *user, proven_u8str_view_t source, size_t index, char *buffer, size_t capacity);
} rubraview_settings_sources_t;

/**
 * The text of one laid-out line, exactly `width` cells (UTF-8, so possibly
 * more bytes), padded with spaces. A preview line is blank here — the
 * viewer paints it. `table_index` picks the row of a table line.
 */
proven_u8str_view_t rubraview_settings_line_text(const rubraview_settings_view_t *view,
                                      const rubraview_settings_t *settings,
                                      const rubraview_settings_sources_t *sources,
                                      size_t line, int32_t table_index,
                                      char *buffer, size_t capacity);

/** A page's entry in the list on the left, `width` cells, the current one marked. */
proven_u8str_view_t rubraview_settings_page_text(const rubraview_settings_view_t *view, int32_t page,
                                     char *buffer, size_t capacity);

/**
 * Where a line's text goes on the grid, run by run. A font's wide glyphs
 * (Hangul, CJK) are rarely exactly two of its narrow cells, so a line
 * drawn in one piece drifts after the first of them. Split here, each
 * narrow run and each wide character is drawn at its own column and the
 * grid holds. Returns how many runs; past `capacity` the last run takes
 * the rest of the text.
 */
typedef struct rubraview_cell_run {
    size_t  offset, length;   /* bytes of the text */
    int32_t col;              /* the cell it starts in */
} rubraview_cell_run_t;
size_t rubraview_cell_runs(proven_u8str_view_t text, rubraview_cell_run_t *out, size_t capacity);

/**
 * A block of the window's text marked with the pointer (owner, 2026-09-28:
 * "설정의 텍스트는 블럭설정 또는 복사 가능하게"): a stream of cells from the
 * anchor to the pointer, either way round, as a terminal marks text.
 */
typedef struct rubraview_grid_selection {
    bool    active;
    int32_t anchor_row, anchor_col;   /* where the drag began, in cells */
    int32_t end_row, end_col;         /* where the pointer is */
} rubraview_grid_selection_t;

/** The cells of `row` that are marked, both ends included (INT32_MAX: to the row's end). False when none. */
bool rubraview_grid_selection_row(const rubraview_grid_selection_t *selection, int32_t row,
                                  int32_t *out_first, int32_t *out_last);

/**
 * The marked text of `rows` (each as drawn, starting at cell 0): a wide
 * character touched by the block is taken whole, each row's trailing
 * spaces go, rows are joined by CRLF. NUL-terminated; returns its length.
 */
size_t rubraview_grid_selection_copy(const rubraview_grid_selection_t *selection,
                                     const proven_u8str_view_t *rows, int32_t row_count, char *out, size_t capacity);

/** A button's label, as drawn: "[ Revert ]". */
proven_u8str_view_t rubraview_settings_button_text(rubraview_settings_button_t button);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_UI_SETTINGS_H */
