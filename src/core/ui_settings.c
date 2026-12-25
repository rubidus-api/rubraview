#include "rubraview/core.h"
#include "rubraview/ui_settings.h"
#include "rubraview/lang.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/*
 * The settings window's interpreter (§3.22, D-13). Everything is in
 * character cells; nothing draws. The document says what is on a page,
 * this file says where it goes and what a key or a click does to it, and
 * the Windows side prints the lines this file writes.
 */

#define TITLE_ROWS RUBRAVIEW_SETTINGS_TOP_ROWS   /* the page title, the buttons, a blank row */
#define FOOTER_ROWS 1     /* what the last action did */
#define PAGE_LIST_TOP 2   /* the first page's row in the list */

/* ---- cells: how wide text is on a fixed-width grid ---- */

/* One code point from UTF-8; returns how many bytes it took (at least 1). */
static size_t next_code_point(proven_u8str_view_t p_view, uint32_t *out) {
    const char *p = (const char *)p_view.ptr;
    size_t len = (size_t)p_view.size;
    unsigned char c = (unsigned char)p[0];
    size_t n = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
    if (n > len) n = 1;
    uint32_t cp = n == 1 ? c : n == 2 ? (c & 0x1Fu) : n == 3 ? (c & 0x0Fu) : (c & 0x07u);
    for (size_t i = 1; i < n; ++i) cp = (cp << 6) | ((unsigned char)p[i] & 0x3Fu);
    *out = cp;
    return n;
}

/* East Asian wide characters take two cells: Hangul, CJK, fullwidth forms. */
static int cell_width(uint32_t cp) {
    /* Bidi controls and Arabic vowel marks take no cell (RV-114). */
    if ((cp >= 0x2066 && cp <= 0x2069) || (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x064B && cp <= 0x065F) || cp == 0x0670) return 0;
    if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) ||
        (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
        (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
        (cp >= 0xFFE0 && cp <= 0xFFE6)) {
        return 2;
    }
    return 1;
}

static int32_t cells_of(proven_u8str_view_t text) {
    int32_t cells = 0;
    for (size_t i = 0; i < text.size;) {
        uint32_t cp = 0;
        i += next_code_point(rubraview_bytes_view((const char *)text.ptr + i, text.size - i), &cp);
        cells += cell_width(cp);
    }
    return cells;
}

int32_t rubraview_settings_text_cells(proven_u8str_view_t text) { return cells_of(text); }

/* The document's texts in the language in use (RV-114): labels, titles and
   notes as they are, a choice's word and a unit with a context, since the
   same short word means other things elsewhere. */
static proven_u8str_view_t tr(proven_u8str_view_t text) { return rubraview_tr_u8(text); }
static proven_u8str_view_t tr_unit(proven_u8str_view_t unit) { return rubraview_tr_ctx_u8("unit", unit); }
static const char *tr_choice_word(const char *word) { return rubraview_tr_ctx("choice", word); }
/* T664: a word two settings share in two senses takes the setting's own context: 7z blocks' "file" is one block per
   file, Theme's a theme file. */
static const char *tr_choice(const rubraview_setting_def_t *def, const char *word) {
    if (proven_u8str_view_eq(def->section, PROVEN_LIT("archive")) && proven_u8str_view_eq(def->key, PROVEN_LIT("pack_solid")) &&
        proven_cstr_len(word) == 4 && proven_sys_mem_cmp(word, "file", 4) == 0)
        return TC("choice.pack_solid", "file");
    return tr_choice_word(word);
}

proven_u8str_view_t rubraview_settings_choice_word(const rubraview_setting_def_t *def, int32_t index) {
    if (!def || index < 0 || index >= def->choice_count) return PROVEN_LIT("");
    const char *word = tr_choice(def, def->choices[index]);
    if (proven_u8str_view_eq(def->section, PROVEN_LIT("general")) && proven_u8str_view_eq(def->key, PROVEN_LIT("language")) &&
        rubraview_lang_native_name(def->choices[index])) word = rubraview_lang_native_name(def->choices[index]);
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)word, .size = proven_cstr_len(word) };
}

size_t rubraview_cell_runs(proven_u8str_view_t text, rubraview_cell_run_t *out, size_t capacity) {
    if (!out || capacity == 0) return 0;
    size_t count = 0;
    int32_t col = 0;
    bool open_narrow = false;
    for (size_t i = 0; i < text.size;) {
        uint32_t cp = 0;
        size_t n = next_code_point(rubraview_bytes_view((const char *)text.ptr + i, text.size - i), &cp);
        int w = cell_width(cp);
        bool isolate = cp >= 0x2066 && cp <= 0x2069;   /* drawn apart: what it sets apart is a run of its own */
        if (!isolate && ((w == 1 && open_narrow) || (w == 0 && count > 0))) {
            out[count - 1].length += n;      /* a joiner or a mark stays with the letters around it */
        } else if (count == capacity) {
            out[count - 1].length += n;      /* out of room: the rest rides on the last run */
        } else {
            out[count++] = (rubraview_cell_run_t){ .offset = i, .length = n, .col = col };
            open_narrow = w <= 1 && !isolate;
        }
        if (count == capacity) open_narrow = true;
        col += w;
        i += n;
    }
    return count;
}

/* Writes into a buffer by cells: text cut to fit, then spaces to fill. */
typedef struct cell_writer {
    char  *buffer;
    size_t capacity, used;
    int32_t cells;
} cell_writer_t;

static void put_bytes(cell_writer_t *w, proven_u8str_view_t p_view, int32_t cells) {
    const char *p = (const char *)p_view.ptr;
    size_t n = (size_t)p_view.size;
    if (w->used + n + 1 > w->capacity) return;
    proven_sys_mem_copy(w->buffer + w->used, p, n);
    w->used += n;
    w->cells += cells;
}

/* At most `limit` cells of `text`. */
static void put_text(cell_writer_t *w, proven_u8str_view_t text, int32_t limit) {
    int32_t written = 0;
    for (size_t i = 0; i < text.size;) {
        uint32_t cp = 0;
        size_t n = next_code_point(rubraview_bytes_view((const char *)text.ptr + i, text.size - i), &cp);
        int cw = cell_width(cp);
        if (written + cw > limit) break;
        put_bytes(w, rubraview_bytes_view((const char *)text.ptr + i, n), cw);
        written += cw;
        i += n;
    }
}

/* A text in a right-to-left script (Persian) is set apart with a first-strong
   isolate, so the grid's line keeps its columns left to right around it. */
static bool has_rtl(proven_u8str_view_t text) {
    for (size_t i = 0; i < text.size;) {
        uint32_t cp = 0;
        i += next_code_point(rubraview_bytes_view((const char *)text.ptr + i, text.size - i), &cp);
        if ((cp >= 0x0590 && cp <= 0x08FF) || (cp >= 0xFB1D && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFF)) return true;
    }
    return false;
}

static void put_words(cell_writer_t *w, proven_u8str_view_t text, int32_t limit) {
    if (!has_rtl(text)) { put_text(w, text, limit); return; }
    put_bytes(w, rubraview_bytes_view("\xE2\x81\xA8", 3), 0);   /* FSI */
    put_text(w, text, limit);
    put_bytes(w, rubraview_bytes_view("\xE2\x81\xA9", 3), 0);   /* PDI */
}

/* A note's rows (owner, 2026-10-18: a long explanation ran off the window):
   its words wrapped at `width` cells, broken at a space or before a wide
   character, a word longer than a row cut. Returns how many rows there are;
   `*out` is row `k`'s text when there is one. */
static int32_t note_row(proven_u8str_view_t text, int32_t width, int32_t k, proven_u8str_view_t *out) {
    if (out) *out = (proven_u8str_view_t){ .ptr = text.ptr, .size = 0 };
    if (width < 4) width = 4;
    int32_t rows = 0;
    size_t start = 0;
    while (start < text.size) {
        while (start < text.size && text.ptr[start] == ' ') start++;
        if (start >= text.size) break;
        size_t i = start, cut = start, end = text.size;
        int32_t cells = 0;
        while (i < text.size) {
            uint32_t cp = 0;
            size_t n = next_code_point(rubraview_bytes_view((const char *)text.ptr + i, text.size - i), &cp);
            int c = cell_width(cp);
            if (cp == ' ') cut = i;                       /* a break before the space */
            else if (c == 2 && i > start) cut = i;        /* or before a wide character */
            if (cells + c > width) { end = cut > start ? cut : i; break; }
            cells += c;
            i += n;
            if (c == 2) cut = i;                          /* and after one */
        }
        if (end <= start) end = i > start ? i : start + 1;
        if (rows == k && out) *out = (proven_u8str_view_t){ .ptr = text.ptr + start, .size = end - start };
        rows++;
        start = end;
    }
    return rows > 0 ? rows : 1;
}

/* 1.30.1 (owner, 2026-10-21: the window froze on a 4K screen): a full buffer stops the padding — it
   used to wait for cells that a buffer with no room never adds. */
static void pad_to(cell_writer_t *w, int32_t cells) {
    while (w->cells < cells) {
        int32_t before = w->cells;
        put_bytes(w, rubraview_bytes_view(" ", 1), 1);
        if (w->cells == before) break;
    }
}

static void repeat(cell_writer_t *w, proven_u8str_view_t glyph_view) {
    const char *glyph = (const char *)glyph_view.ptr;
    int32_t count = (int32_t)glyph_view.size;
    size_t n = proven_cstr_len(glyph);
    for (int32_t i = 0; i < count; ++i) {
        int32_t before = w->cells;
        put_bytes(w, rubraview_bytes_view(glyph, n), 1);
        if (w->cells == before) break;
    }
}

static proven_u8str_view_t finish(cell_writer_t *w) {
    if (w->capacity == 0) return PROVEN_LIT("");
    w->buffer[w->used] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)w->buffer, .size = w->used };
}

/* ---- layout ---- */

static const rubraview_settings_node_t *node_of(const rubraview_settings_view_t *view, size_t line) {
    return &view->doc->nodes[view->lines[line].node];
}

static const rubraview_setting_def_t *def_of(const rubraview_settings_view_t *view, size_t line) {
    const rubraview_settings_node_t *node = node_of(view, line);
    return node->kind == RUBRAVIEW_NODE_SETTING ? &view->doc->defs[node->setting] : NULL;
}

int32_t rubraview_settings_view_visible_rows(const rubraview_settings_view_t *view) {
    int32_t visible = view->rows - TITLE_ROWS - FOOTER_ROWS;
    return visible > 1 ? visible : 1;
}

static void layout(rubraview_settings_view_t *view) {
    const rubraview_settings_doc_t *doc = view->doc;
    view->line_count = 0;
    view->content_height = 0;

    int32_t longest_title = 0;
    int32_t shown = rubraview_settings_view_page_count(view);
    for (size_t i = 0; i < doc->node_count; ++i) {
        if (doc->nodes[i].kind == RUBRAVIEW_NODE_PAGE && doc->nodes[i].page >= view->page_first &&
            doc->nodes[i].page < view->page_first + shown) {
            int32_t c = cells_of(tr(doc->nodes[i].text));
            if (c > longest_title) longest_title = c;
        }
    }
    view->list_cols = longest_title + 4;
    if (view->list_cols < 12) view->list_cols = 12;
    if (view->list_cols > view->cols / 3) view->list_cols = view->cols / 3;
    if (shown <= 1) view->list_cols = 0;   /* R433: one page, no list of them */
    view->content_col = view->list_cols + 2;

    /* the label column first: an information line's value wraps in what is left of the row (1.30.1) */
    int32_t row = 0, longest_label = 0;
    for (size_t i = 0; i < doc->node_count; ++i) {
        const rubraview_settings_node_t *node = &doc->nodes[i];
        if (node->page != view->page) continue;
        int32_t c = node->kind == RUBRAVIEW_NODE_SETTING ? cells_of(tr(doc->defs[node->setting].label))
                  : node->kind == RUBRAVIEW_NODE_INFO ? cells_of(tr(node->text)) : 0;
        if (c > longest_label) longest_label = c;
    }
    int32_t content_width = view->cols - view->content_col - 1;
    view->label_cols = longest_label + 2;
    if (view->label_cols > (content_width * 45) / 100) view->label_cols = (content_width * 45) / 100;
    if (view->label_cols < 8) view->label_cols = 8;
    bool first = true;
    for (size_t i = 0; i < doc->node_count && view->line_count < RUBRAVIEW_SETTINGS_VIEW_MAX_LINES; ++i) {
        const rubraview_settings_node_t *node = &doc->nodes[i];
        if (node->page != view->page || node->kind == RUBRAVIEW_NODE_PAGE) continue;

        rubraview_settings_line_t line = { .node = (int32_t)i, .height = 1 };
        switch (node->kind) {
            case RUBRAVIEW_NODE_SECTION:
                if (!first) row++;   /* a blank row before every heading but the first */
                line.kind = RUBRAVIEW_LINE_SECTION;
                break;
            case RUBRAVIEW_NODE_SETTING:
                line.kind = RUBRAVIEW_LINE_SETTING;
                break;
            case RUBRAVIEW_NODE_INFO: {
                line.kind = RUBRAVIEW_LINE_INFO;
                char value[256];
                size_t n = view->info ? view->info(view->info_user, node->name, value, sizeof(value)) : 0;
                if (n > 0) line.height = note_row((proven_u8str_view_t){ .ptr = (const proven_byte_t *)value, .size = n }, content_width - view->label_cols, -1, NULL);
                break;
            }
            case RUBRAVIEW_NODE_PREVIEW:
                line.kind = RUBRAVIEW_LINE_PREVIEW;
                line.height = node->rows > 0 ? node->rows : 1;
                break;
            case RUBRAVIEW_NODE_TABLE:
                line.kind = RUBRAVIEW_LINE_TABLE;
                line.height = view->table_rows > 0 ? view->table_rows : RUBRAVIEW_TABLE_ROWS;
                for (int32_t t = 0; t < view->named_table_count; ++t) {
                    if (proven_u8str_view_eq(view->named_tables[t].name, node->name)) line.height = view->named_tables[t].rows;
                }
                break;
            case RUBRAVIEW_NODE_ACTION:
                line.kind = RUBRAVIEW_LINE_ACTION;
                break;
            case RUBRAVIEW_NODE_NOTE:
                line.kind = RUBRAVIEW_LINE_NOTE;
                line.height = note_row(tr(node->text), view->cols - view->content_col - 1, -1, NULL);
                break;
            default:
                continue;
        }
        first = false;
        line.row = row;
        row += line.height;
        view->lines[view->line_count++] = line;
    }
    view->content_height = row;
}

static void keep_focus_visible(rubraview_settings_view_t *view) {
    int32_t visible = rubraview_settings_view_visible_rows(view);
    if (view->focus_line >= 0) {
        const rubraview_settings_line_t *line = &view->lines[view->focus_line];
        int32_t top = line->row, bottom = line->row + line->height;
        if (line->kind == RUBRAVIEW_LINE_TABLE) {
            /* The row in focus, and the heading with the first one. */
            top = line->row + (view->focus_row <= 1 ? 0 : view->focus_row);
            bottom = line->row + view->focus_row + 1;
        }
        if (top < view->scroll) view->scroll = top;
        if (bottom > view->scroll + visible) view->scroll = bottom - visible;
    }
    int32_t max_scroll = view->content_height - visible;
    if (max_scroll < 0) max_scroll = 0;
    if (view->scroll > max_scroll) view->scroll = max_scroll;
    if (view->scroll < 0) view->scroll = 0;
}

/* What the focus can rest on: a setting, an action, or a row of a table. */
static bool focusable(rubraview_settings_line_kind_t kind) {
    return kind == RUBRAVIEW_LINE_SETTING || kind == RUBRAVIEW_LINE_ACTION || kind == RUBRAVIEW_LINE_TABLE;
}

/* Focus a line; a table is entered at its first row or, from below, its last. */
static void focus_on(rubraview_settings_view_t *view, int32_t line, bool from_below) {
    view->focus_line = line;
    view->focus_button = RUBRAVIEW_BUTTON_NONE;
    if (line >= 0 && view->lines[line].kind == RUBRAVIEW_LINE_TABLE) {
        view->focus_row = from_below && view->lines[line].height > 1 ? view->lines[line].height - 1 : 1;
    }
}

int32_t rubraview_settings_view_focused_table_row(const rubraview_settings_view_t *view) {
    if (!view || view->focus_line < 0 || (size_t)view->focus_line >= view->line_count) return -1;
    return view->lines[view->focus_line].kind == RUBRAVIEW_LINE_TABLE ? view->focus_row : -1;
}

const rubraview_settings_node_t *rubraview_settings_view_focused_node(const rubraview_settings_view_t *view) {
    if (!view || !view->doc || view->focus_line < 0 || (size_t)view->focus_line >= view->line_count) return NULL;
    return &view->doc->nodes[view->lines[view->focus_line].node];
}

const rubraview_setting_def_t *rubraview_settings_view_focused_def(const rubraview_settings_view_t *view) {
    const rubraview_settings_node_t *node = rubraview_settings_view_focused_node(view);
    return node && node->kind == RUBRAVIEW_NODE_SETTING ? &view->doc->defs[node->setting] : NULL;
}

static int32_t first_setting(const rubraview_settings_view_t *view) {
    for (size_t i = 0; i < view->line_count; ++i) {
        if (focusable(view->lines[i].kind)) return (int32_t)i;
    }
    return -1;
}

static int32_t last_setting(const rubraview_settings_view_t *view) {
    for (size_t i = view->line_count; i > 0; --i) {
        if (focusable(view->lines[i - 1].kind)) return (int32_t)(i - 1);
    }
    return -1;
}

int32_t rubraview_settings_view_page_count(const rubraview_settings_view_t *view) {
    if (!view || !view->doc) return 0;
    int32_t all = (int32_t)view->doc->page_count - view->page_first;
    if (all < 0) return 0;
    return view->page_shown > 0 && view->page_shown < all ? view->page_shown : all;
}

rubraview_settings_view_t rubraview_settings_view_create(const rubraview_settings_doc_t *doc,
                                                         int32_t cols, int32_t rows) {
    return rubraview_settings_view_create_pages(doc, 0, 0, cols, rows);
}

rubraview_settings_view_t rubraview_settings_view_create_pages(const rubraview_settings_doc_t *doc, int32_t first,
                                                               int32_t shown, int32_t cols, int32_t rows) {
    if (first < 0) first = 0;
    rubraview_settings_view_t view = {
        .doc = doc, .cols = cols, .rows = rows, .page = first, .page_first = first, .page_shown = shown > 0 ? shown : 0,
        .focus_line = -1, .focus_button = RUBRAVIEW_BUTTON_NONE, .dragging_line = -1,
        .table_rows = RUBRAVIEW_TABLE_ROWS,
    };
    if (!doc || doc->page_count == 0) return view;
    layout(&view);
    focus_on(&view, first_setting(&view), false);
    if (view.focus_line < 0) view.focus_button = RUBRAVIEW_BUTTON_CLOSE;
    return view;
}

void rubraview_settings_view_set_info(rubraview_settings_view_t *view, void *user,
                                      size_t (*info)(void *user, proven_u8str_view_t source, char *buffer, size_t capacity)) {
    if (!view) return;
    view->info_user = user;
    view->info = info;
    if (view->doc) layout(view);
}

void rubraview_settings_view_resize(rubraview_settings_view_t *view, int32_t cols, int32_t rows) {
    if (!view || !view->doc) return;
    view->cols = cols;
    view->rows = rows;
    layout(view);
    keep_focus_visible(view);
}

void rubraview_settings_view_set_named_table_rows(rubraview_settings_view_t *view, proven_u8str_view_t name, int32_t rows) {
    if (!view || !view->doc) return;
    if (rows < 1) rows = 1;
    if (rows > RUBRAVIEW_TABLE_ROWS_MAX) rows = RUBRAVIEW_TABLE_ROWS_MAX;
    int32_t at = -1;
    for (int32_t t = 0; t < view->named_table_count; ++t) if (proven_u8str_view_eq(view->named_tables[t].name, name)) at = t;
    if (at < 0) {
        if (view->named_table_count >= (int32_t)(sizeof(view->named_tables) / sizeof(view->named_tables[0]))) return;
        at = view->named_table_count++;
        view->named_tables[at].name = name;
    }
    view->named_tables[at].rows = rows;
    layout(view);
    if (view->focus_line >= 0 && (size_t)view->focus_line < view->line_count &&
        view->lines[view->focus_line].kind == RUBRAVIEW_LINE_TABLE && view->focus_row >= view->lines[view->focus_line].height) {
        view->focus_row = view->lines[view->focus_line].height > 1 ? view->lines[view->focus_line].height - 1 : 1;
    }
    keep_focus_visible(view);
}

proven_u8str_view_t rubraview_settings_view_focused_table(const rubraview_settings_view_t *view) {
    proven_u8str_view_t none = PROVEN_LIT("");
    if (!view || !view->doc || view->focus_line < 0 || (size_t)view->focus_line >= view->line_count) return none;
    const rubraview_settings_line_t *ln = &view->lines[view->focus_line];
    if (ln->kind != RUBRAVIEW_LINE_TABLE) return none;
    return view->doc->nodes[ln->node].name;
}

static int32_t table_line(const rubraview_settings_view_t *view, proven_u8str_view_t name) {
    for (size_t i = 0; i < view->line_count; ++i) {
        if (view->lines[i].kind == RUBRAVIEW_LINE_TABLE && proven_u8str_view_eq(view->doc->nodes[view->lines[i].node].name, name)) return (int32_t)i;
    }
    return -1;
}

bool rubraview_settings_view_focus_table_row(rubraview_settings_view_t *view, proven_u8str_view_t name, int32_t row) {
    if (!view || !view->doc) return false;
    int32_t line = table_line(view, name);
    if (line < 0) return false;
    int32_t height = view->lines[line].height;
    focus_on(view, line, false);
    view->focus_row = row < 1 ? 1 : row >= height ? (height > 1 ? height - 1 : 1) : row;
    keep_focus_visible(view);
    return true;
}

int32_t rubraview_settings_view_table_screen_row(const rubraview_settings_view_t *view, proven_u8str_view_t name, int32_t row) {
    if (!view || !view->doc) return -1;
    int32_t line = table_line(view, name);
    if (line < 0 || row < 0 || row >= view->lines[line].height) return -1;
    int32_t at = view->lines[line].row + row - view->scroll;
    if (at < 0 || at >= rubraview_settings_view_visible_rows(view)) return -1;
    return TITLE_ROWS + at;
}

void rubraview_settings_view_set_table_rows(rubraview_settings_view_t *view, int32_t rows) {
    if (!view || !view->doc) return;
    if (rows < 1) rows = 1;
    if (rows > RUBRAVIEW_TABLE_ROWS_MAX) rows = RUBRAVIEW_TABLE_ROWS_MAX;
    view->table_rows = rows;
    layout(view);
    if (view->focus_row >= rows) view->focus_row = rows > 1 ? rows - 1 : 1;
    keep_focus_visible(view);
}

void rubraview_settings_view_set_page(rubraview_settings_view_t *view, int32_t page) {
    int32_t count = rubraview_settings_view_page_count(view);
    if (count <= 0) return;
    int32_t at = page - view->page_first;   /* R433: round within the pages this view shows */
    view->page = view->page_first + ((at % count) + count) % count;
    view->scroll = 0;
    view->dragging_line = -1;
    layout(view);
    focus_on(view, first_setting(view), false);
    view->focus_button = view->focus_line < 0 ? RUBRAVIEW_BUTTON_CLOSE : RUBRAVIEW_BUTTON_NONE;
}

int32_t rubraview_settings_view_screen_row(const rubraview_settings_view_t *view, size_t line) {
    if (!view || line >= view->line_count) return -1;
    int32_t row = view->lines[line].row - view->scroll;
    if (row < 0 || row >= rubraview_settings_view_visible_rows(view)) return -1;
    return TITLE_ROWS + row;
}

/* 1.30.1 (owner, 2026-10-21): "Reset:" says what the three do (they read "Defaults: all", "this page", "this setting") */
static const char *const BUTTON_TEXT[RUBRAVIEW_BUTTON_COUNT] = { N_("[ Revert ]"), N_("[ Reset: all ]"), N_("[ Reset: this page ]"),
                                                                  N_("[ Reset: this setting ]"), N_("[ Close ]") };

proven_u8str_view_t rubraview_settings_button_text(rubraview_settings_button_t button) {
    if (button < 0 || button >= RUBRAVIEW_BUTTON_COUNT) return PROVEN_LIT("");
    const char *text = rubraview_tr(BUTTON_TEXT[button]);
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)text, .size = proven_cstr_len(text) };
}

void rubraview_settings_view_button_cells(const rubraview_settings_view_t *view,
                                          rubraview_settings_button_t button,
                                          int32_t *out_col, int32_t *out_width) {
    int32_t col = view->content_col;
    for (int32_t b = 0; b < RUBRAVIEW_BUTTON_COUNT; ++b) {
        int32_t width = cells_of(rubraview_settings_button_text((rubraview_settings_button_t)b));
        if (b == (int32_t)button) {
            *out_col = col;
            *out_width = width;
            return;
        }
        col += width + 2;
    }
    *out_col = -1;
    *out_width = 0;
}

/* ---- values ---- */

static rubraview_settings_event_t nudge(rubraview_settings_view_t *view, rubraview_settings_t *settings,
                                        size_t line, int direction, double times, bool wrap) {
    const rubraview_setting_def_t *def = def_of(view, line);
    if (!def) return RUBRAVIEW_SEVENT_NONE;
    uint32_t before = settings->revision_total;
    double value = rubraview_settings_get(settings, def->section, def->key);

    switch (def->type) {
        case RUBRAVIEW_SETTING_BOOL:
            rubraview_settings_set(settings, def->section, def->key, value > 0.5 ? 0.0 : 1.0);
            break;
        case RUBRAVIEW_SETTING_CHOICE: {
            double next = value + (double)direction;
            if (wrap && next > def->max_value) next = 0.0;
            if (wrap && next < 0.0) next = def->max_value;
            rubraview_settings_set(settings, def->section, def->key, next);
            break;
        }
        case RUBRAVIEW_SETTING_INT:
        case RUBRAVIEW_SETTING_FLOAT:
            rubraview_settings_set(settings, def->section, def->key, value + (double)direction * def->step * times);
            break;
        case RUBRAVIEW_SETTING_PATH:
        default:
            return RUBRAVIEW_SEVENT_EDIT_TEXT;
    }
    return settings->revision_total != before ? RUBRAVIEW_SEVENT_CHANGED : RUBRAVIEW_SEVENT_NONE;
}

/* RV-120: the def a row's toggle box `part` stands for: the row's own, or
   the pair drawn as its second box. */
static const rubraview_setting_def_t *part_def(const rubraview_settings_view_t *view, const rubraview_setting_def_t *def,
                                               int32_t part) {
    return def && def->pair != 0 && part == 1 ? &view->doc->defs[def->pair] : def;
}

static rubraview_settings_event_t flip(rubraview_settings_t *settings, const rubraview_setting_def_t *def) {
    uint32_t before = settings->revision_total;
    double value = rubraview_settings_get(settings, def->section, def->key);
    rubraview_settings_set(settings, def->section, def->key, value > 0.5 ? 0.0 : 1.0);
    return settings->revision_total != before ? RUBRAVIEW_SEVENT_CHANGED : RUBRAVIEW_SEVENT_NONE;
}

/* Where a row of two boxes puts its second box: ">[x] first  >[x] second". */
static int32_t pair_column(const rubraview_settings_view_t *view, const rubraview_setting_def_t *def) {
    const rubraview_setting_def_t *second = &view->doc->defs[def->pair];
    return view->content_col + view->label_cols + 1 + 4 + cells_of(tr(second->unit)) + 2;
}

/* The slider's inner cells, for a number line: first column and count. */
static void slider_cells(const rubraview_settings_view_t *view, const rubraview_setting_def_t *def,
                         int32_t *out_col, int32_t *out_cells) {
    int32_t width = view->cols - view->content_col - 1 - view->label_cols;
    char lo[48], hi[48];   /* RV-311: room for the widest end, written with the setting's decimals */
    size_t lw = proven_cstr_len(rubraview_setting_number_text(def, def->min_value, lo, sizeof lo));
    size_t hw = proven_cstr_len(rubraview_setting_number_text(def, def->max_value, hi, sizeof hi));
    int n = 1 + (int)(lw > hw ? lw : hw);
    int32_t value_cells = (n > 0 ? n : 0) + (def->unit.size > 0 ? cells_of(tr_unit(def->unit)) + 1 : 0);
    int32_t inner = width - 2 - value_cells;
    if (inner < 4) inner = 4;
    *out_col = view->content_col + view->label_cols + 1;
    *out_cells = inner;
}

static rubraview_settings_event_t set_from_column(rubraview_settings_view_t *view, rubraview_settings_t *settings,
                                                  size_t line, int32_t col) {
    const rubraview_setting_def_t *def = def_of(view, line);
    if (!def || (def->type != RUBRAVIEW_SETTING_INT && def->type != RUBRAVIEW_SETTING_FLOAT)) {
        return RUBRAVIEW_SEVENT_NONE;
    }
    int32_t first = 0, cells = 0;
    slider_cells(view, def, &first, &cells);
    double fraction = cells > 1 ? (double)(col - first) / (double)(cells - 1) : 0.0;
    if (fraction < 0.0) fraction = 0.0;
    if (fraction > 1.0) fraction = 1.0;
    uint32_t before = settings->revision_total;
    rubraview_settings_set(settings, def->section, def->key,
                           def->min_value + fraction * (def->max_value - def->min_value));
    return settings->revision_total != before ? RUBRAVIEW_SEVENT_CHANGED : RUBRAVIEW_SEVENT_NONE;
}

/* ---- keys ---- */

static rubraview_settings_event_t move_focus(rubraview_settings_view_t *view, int direction) {
    if (view->focus_button != RUBRAVIEW_BUTTON_NONE) {
        if (direction < 0) {
            int32_t last = last_setting(view);
            if (last < 0) return RUBRAVIEW_SEVENT_NONE;
            focus_on(view, last, true);
            keep_focus_visible(view);
            return RUBRAVIEW_SEVENT_MOVED;
        }
        return RUBRAVIEW_SEVENT_NONE;
    }
    const rubraview_settings_line_t *here = view->focus_line >= 0 ? &view->lines[view->focus_line] : NULL;
    if (here && here->kind == RUBRAVIEW_LINE_TABLE) {
        int32_t next = view->focus_row + direction;
        if (next >= 1 && next < here->height) {
            view->focus_row = next;
            keep_focus_visible(view);
            return RUBRAVIEW_SEVENT_MOVED;
        }
    }
    for (int32_t i = view->focus_line + direction; i >= 0 && i < (int32_t)view->line_count; i += direction) {
        if (!focusable(view->lines[i].kind)) continue;
        focus_on(view, i, direction < 0);
        keep_focus_visible(view);
        return RUBRAVIEW_SEVENT_MOVED;
    }
    if (direction > 0) {
        /* Past the last setting, the buttons. */
        view->focus_line = -1;
        view->focus_button = RUBRAVIEW_BUTTON_REVERT;
        view->scroll = view->content_height;   /* the end of the page, clamped below */
        keep_focus_visible(view);
        return RUBRAVIEW_SEVENT_MOVED;
    }
    return RUBRAVIEW_SEVENT_NONE;
}

static rubraview_settings_event_t press_button(rubraview_settings_button_t button) {
    switch (button) {
        case RUBRAVIEW_BUTTON_REVERT:   return RUBRAVIEW_SEVENT_REVERT;
        case RUBRAVIEW_BUTTON_DEFAULTS: return RUBRAVIEW_SEVENT_DEFAULTS;
        case RUBRAVIEW_BUTTON_DEFAULTS_PAGE: return RUBRAVIEW_SEVENT_DEFAULTS_PAGE;
        case RUBRAVIEW_BUTTON_DEFAULTS_ONE: return RUBRAVIEW_SEVENT_DEFAULTS_ONE;
        case RUBRAVIEW_BUTTON_CLOSE:    return RUBRAVIEW_SEVENT_CLOSE;
        default:                        return RUBRAVIEW_SEVENT_NONE;
    }
}

rubraview_settings_event_t rubraview_settings_view_key(rubraview_settings_view_t *view,
                                                        rubraview_settings_t *settings,
                                                        rubraview_settings_key_t key) {
    if (!view || !view->doc || !settings) return RUBRAVIEW_SEVENT_NONE;
    bool on_button = view->focus_button != RUBRAVIEW_BUTTON_NONE;

    switch (key) {
        case RUBRAVIEW_SKEY_ESCAPE:
            return RUBRAVIEW_SEVENT_CLOSE;
        case RUBRAVIEW_SKEY_DELETE: {
            if (on_button || view->focus_line < 0) return RUBRAVIEW_SEVENT_NONE;
            if (view->lines[view->focus_line].kind == RUBRAVIEW_LINE_TABLE) return RUBRAVIEW_SEVENT_TABLE_CLEAR;
            const rubraview_setting_def_t *def = def_of(view, (size_t)view->focus_line);
            return def && def->type == RUBRAVIEW_SETTING_PATH ? RUBRAVIEW_SEVENT_CLEAR_TEXT : RUBRAVIEW_SEVENT_NONE;
        }
        case RUBRAVIEW_SKEY_TAB:
            rubraview_settings_view_set_page(view, view->page + 1);
            return RUBRAVIEW_SEVENT_MOVED;
        case RUBRAVIEW_SKEY_SHIFT_TAB:
            rubraview_settings_view_set_page(view, view->page - 1);
            return RUBRAVIEW_SEVENT_MOVED;
        case RUBRAVIEW_SKEY_UP:
            return move_focus(view, -1);
        case RUBRAVIEW_SKEY_DOWN:
            return move_focus(view, +1);
        case RUBRAVIEW_SKEY_HOME:
        case RUBRAVIEW_SKEY_END: {
            int32_t target = key == RUBRAVIEW_SKEY_HOME ? first_setting(view) : last_setting(view);
            if (target < 0) return RUBRAVIEW_SEVENT_NONE;
            focus_on(view, target, key == RUBRAVIEW_SKEY_END);
            keep_focus_visible(view);
            return RUBRAVIEW_SEVENT_MOVED;
        }
        case RUBRAVIEW_SKEY_LEFT:
        case RUBRAVIEW_SKEY_RIGHT: {
            int direction = key == RUBRAVIEW_SKEY_LEFT ? -1 : +1;
            if (on_button) {
                int32_t next = view->focus_button + direction;
                if (next < 0 || next >= RUBRAVIEW_BUTTON_COUNT) return RUBRAVIEW_SEVENT_NONE;
                view->focus_button = next;
                return RUBRAVIEW_SEVENT_MOVED;
            }
            if (view->focus_line < 0) return RUBRAVIEW_SEVENT_NONE;
            const rubraview_setting_def_t *def = def_of(view, (size_t)view->focus_line);
            if (!def || def->type == RUBRAVIEW_SETTING_PATH) return RUBRAVIEW_SEVENT_NONE;
            if (def->pair != 0) {
                int32_t part = direction < 0 ? 0 : 1;
                if (part == view->focus_part) return RUBRAVIEW_SEVENT_NONE;
                view->focus_part = part;
                return RUBRAVIEW_SEVENT_MOVED;
            }
            return nudge(view, settings, (size_t)view->focus_line, direction, 1.0, false);
        }
        case RUBRAVIEW_SKEY_PAGE_UP:
        case RUBRAVIEW_SKEY_PAGE_DOWN:
            if (on_button || view->focus_line < 0 || !def_of(view, (size_t)view->focus_line)) return RUBRAVIEW_SEVENT_NONE;
            return nudge(view, settings, (size_t)view->focus_line,
                         key == RUBRAVIEW_SKEY_PAGE_DOWN ? -1 : +1, 10.0, false);
        case RUBRAVIEW_SKEY_SPACE:
        case RUBRAVIEW_SKEY_ENTER:
            if (on_button) return press_button((rubraview_settings_button_t)view->focus_button);
            if (view->focus_line < 0) return RUBRAVIEW_SEVENT_NONE;
            if (view->lines[view->focus_line].kind == RUBRAVIEW_LINE_ACTION) return RUBRAVIEW_SEVENT_ACTION;
            if (view->lines[view->focus_line].kind == RUBRAVIEW_LINE_TABLE) return RUBRAVIEW_SEVENT_TABLE_EDIT;
            {
                const rubraview_setting_def_t *def = def_of(view, (size_t)view->focus_line);
                if (def && def->pair != 0) return flip(settings, part_def(view, def, view->focus_part));
                /* 1.24.0: a choice lists its words; a number is typed (the arrows still step either) */
                if (def && def->type == RUBRAVIEW_SETTING_CHOICE) return RUBRAVIEW_SEVENT_CHOOSE;
                if (def && (def->type == RUBRAVIEW_SETTING_INT || def->type == RUBRAVIEW_SETTING_FLOAT)) return RUBRAVIEW_SEVENT_TYPE_NUMBER;
            }
            return nudge(view, settings, (size_t)view->focus_line, +1, 1.0, true);
    }
    return RUBRAVIEW_SEVENT_NONE;
}

/* ---- the pointer ---- */

rubraview_settings_event_t rubraview_settings_view_press(rubraview_settings_view_t *view,
                                                          rubraview_settings_t *settings,
                                                          int32_t col, int32_t row) {
    if (!view || !view->doc || !settings) return RUBRAVIEW_SEVENT_NONE;

    if (col < view->list_cols) {
        int32_t page = row - PAGE_LIST_TOP;
        if (page < 0 || page >= rubraview_settings_view_page_count(view)) return RUBRAVIEW_SEVENT_NONE;
        page += view->page_first;
        if (page == view->page) return RUBRAVIEW_SEVENT_NONE;
        rubraview_settings_view_set_page(view, page);
        return RUBRAVIEW_SEVENT_MOVED;
    }

    if (row == RUBRAVIEW_SETTINGS_BUTTON_ROW) {
        for (int32_t b = 0; b < RUBRAVIEW_BUTTON_COUNT; ++b) {
            int32_t first = 0, width = 0;
            rubraview_settings_view_button_cells(view, (rubraview_settings_button_t)b, &first, &width);
            if (col >= first && col < first + width) {
                view->focus_line = -1;
                view->focus_button = b;
                return press_button((rubraview_settings_button_t)b);
            }
        }
        return RUBRAVIEW_SEVENT_NONE;
    }

    int32_t content_row = row - TITLE_ROWS;
    if (content_row < 0 || content_row >= rubraview_settings_view_visible_rows(view)) return RUBRAVIEW_SEVENT_NONE;
    content_row += view->scroll;
    for (size_t i = 0; i < view->line_count; ++i) {
        const rubraview_settings_line_t *line = &view->lines[i];
        if (content_row < line->row || content_row >= line->row + line->height) continue;
        if (!focusable(line->kind)) return RUBRAVIEW_SEVENT_NONE;
        if (line->kind == RUBRAVIEW_LINE_TABLE) {
            int32_t k = content_row - line->row;
            if (k == 0) return RUBRAVIEW_SEVENT_NONE;           /* the heading */
            if (view->focus_line == (int32_t)i && view->focus_row == k) return RUBRAVIEW_SEVENT_TABLE_EDIT;
            view->focus_line = (int32_t)i;
            view->focus_button = RUBRAVIEW_BUTTON_NONE;
            view->focus_row = k;
            return RUBRAVIEW_SEVENT_MOVED;
        }
        if (line->kind == RUBRAVIEW_LINE_ACTION) {
            view->focus_line = (int32_t)i;
            view->focus_button = RUBRAVIEW_BUTTON_NONE;
            return RUBRAVIEW_SEVENT_ACTION;
        }

        bool moved = view->focus_line != (int32_t)i;
        view->focus_line = (int32_t)i;
        view->focus_button = RUBRAVIEW_BUTTON_NONE;
        if (col < view->content_col + view->label_cols) return moved ? RUBRAVIEW_SEVENT_MOVED : RUBRAVIEW_SEVENT_NONE;

        const rubraview_setting_def_t *def = def_of(view, i);
        if (def->pair != 0) {
            /* The box under the pointer, and the focus goes with it. */
            view->focus_part = col >= pair_column(view, def) - 1 ? 1 : 0;
            return flip(settings, part_def(view, def, view->focus_part));
        }
        switch (def->type) {
            case RUBRAVIEW_SETTING_BOOL:
                return nudge(view, settings, i, +1, 1.0, true);
            case RUBRAVIEW_SETTING_CHOICE:
                /* 1.24.0 (owner, 2026-10-19): a click lists the words to pick from; the arrow keys still step */
                return RUBRAVIEW_SEVENT_CHOOSE;
            case RUBRAVIEW_SETTING_INT:
            case RUBRAVIEW_SETTING_FLOAT: {
                int32_t first = 0, cells = 0;
                slider_cells(view, def, &first, &cells);
                if (col >= first + cells) return RUBRAVIEW_SEVENT_TYPE_NUMBER;   /* 1.24.0: its number, typed */
                view->dragging_line = (int32_t)i;
                rubraview_settings_event_t e = set_from_column(view, settings, i, col);
                return e == RUBRAVIEW_SEVENT_NONE && moved ? RUBRAVIEW_SEVENT_MOVED : e;
            }
            case RUBRAVIEW_SETTING_PATH:
            default:
                return RUBRAVIEW_SEVENT_EDIT_TEXT;
        }
    }
    return RUBRAVIEW_SEVENT_NONE;
}

rubraview_settings_event_t rubraview_settings_view_drag(rubraview_settings_view_t *view,
                                                         rubraview_settings_t *settings,
                                                         int32_t col) {
    if (!view || !settings || view->dragging_line < 0) return RUBRAVIEW_SEVENT_NONE;
    return set_from_column(view, settings, (size_t)view->dragging_line, col);
}

void rubraview_settings_view_release(rubraview_settings_view_t *view) {
    if (view) view->dragging_line = -1;
}

rubraview_settings_event_t rubraview_settings_view_scroll(rubraview_settings_view_t *view, int32_t rows) {
    if (!view) return RUBRAVIEW_SEVENT_NONE;
    int32_t before = view->scroll;
    view->scroll += rows;
    int32_t focus = view->focus_line;
    view->focus_line = -1;              /* scrolling does not drag the focus along */
    keep_focus_visible(view);
    view->focus_line = focus;
    return view->scroll != before ? RUBRAVIEW_SEVENT_MOVED : RUBRAVIEW_SEVENT_NONE;
}

/* ---- text ---- */

proven_u8str_view_t rubraview_settings_page_text(const rubraview_settings_view_t *view, int32_t page,
                                     char *buffer, size_t capacity) {
    cell_writer_t w = { .buffer = buffer, .capacity = capacity };
    if (!view || !view->doc || capacity == 0) return finish(&w);
    put_text(&w, page == view->page ? PROVEN_LIT(" > ") : PROVEN_LIT("   "), 3);
    put_words(&w, tr(rubraview_settings_page_title((size_t)page)), view->list_cols - 4);
    pad_to(&w, view->list_cols - 1);
    return finish(&w);
}

proven_u8str_view_t rubraview_settings_line_text(const rubraview_settings_view_t *view,
                                      const rubraview_settings_t *settings,
                                      const rubraview_settings_sources_t *sources,
                                      size_t line, int32_t table_index,
                                      char *buffer, size_t capacity) {
    cell_writer_t w = { .buffer = buffer, .capacity = capacity };
    if (!view || !view->doc || line >= view->line_count || capacity == 0) return finish(&w);
    const rubraview_settings_node_t *node = node_of(view, line);
    int32_t width = view->cols - view->content_col - 1;
    if (width < 1) return finish(&w);

    switch (view->lines[line].kind) {
        case RUBRAVIEW_LINE_SECTION:
            repeat(&w, rubraview_bytes_view("\xE2\x94\x80", 2));                 /* ── */
            put_bytes(&w, rubraview_bytes_view(" ", 1), 1);
            put_words(&w, tr(node->text), width - 4);
            put_bytes(&w, rubraview_bytes_view(" ", 1), 1);
            repeat(&w, rubraview_bytes_view("\xE2\x94\x80", width - w.cells));
            break;

        case RUBRAVIEW_LINE_INFO: {   /* 1.30.1: the value wrapped under itself, the label on its first row */
            int32_t k = table_index < 0 ? 0 : table_index;
            if (k == 0) put_words(&w, tr(node->text), view->label_cols - 1);
            pad_to(&w, view->label_cols);
            char value[256];
            size_t n = sources && sources->info ? sources->info(sources->user, node->name, value, sizeof(value)) : 0;
            proven_u8str_view_t piece = { .ptr = (const proven_byte_t *)value, .size = 0 };
            if (n > 0) note_row((proven_u8str_view_t){ .ptr = (const proven_byte_t *)value, .size = n }, width - view->label_cols, k, &piece);
            put_text(&w, n > 0 ? piece : k == 0 ? PROVEN_LIT("-") : PROVEN_LIT(""), width - w.cells);
            break;
        }

        case RUBRAVIEW_LINE_NOTE: {
            proven_u8str_view_t piece;
            note_row(tr(node->text), width, table_index < 0 ? 0 : table_index, &piece);
            put_words(&w, piece, width);
            break;
        }

        case RUBRAVIEW_LINE_TABLE: {
            char row[512];
            size_t n = sources && sources->table_row
                ? sources->table_row(sources->user, node->name, (size_t)(table_index < 0 ? 0 : table_index), row, sizeof(row))
                : 0;
            put_text(&w, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)row, .size = n }, width);
            break;
        }

        case RUBRAVIEW_LINE_PREVIEW:
            break;   /* the viewer paints it */

        case RUBRAVIEW_LINE_ACTION:
            pad_to(&w, view->label_cols);
            put_bytes(&w, rubraview_bytes_view("<", 1), 1);
            put_bytes(&w, rubraview_bytes_view(" ", 1), 1);
            put_words(&w, tr(node->text), width - w.cells - 2);
            put_bytes(&w, rubraview_bytes_view(" ", 1), 1);
            put_bytes(&w, rubraview_bytes_view(">", 1), 1);
            break;

        case RUBRAVIEW_LINE_SETTING: {
            const rubraview_setting_def_t *def = &view->doc->defs[node->setting];
            put_words(&w, tr(def->label), view->label_cols - 1);
            pad_to(&w, view->label_cols);
            int32_t room = width - view->label_cols;
            double value = settings ? rubraview_settings_get(settings, def->section, def->key) : def->default_value;

            if (def->pair != 0) {
                /* RV-120: two boxes, each with its caption; ">" before the one the keys work on. */
                const rubraview_setting_def_t *second = &view->doc->defs[def->pair];
                double other = settings ? rubraview_settings_get(settings, second->section, second->key) : second->default_value;
                bool focused = view->focus_line == (int32_t)line && view->focus_button == RUBRAVIEW_BUTTON_NONE;
                int32_t start = w.cells;
                put_bytes(&w, rubraview_bytes_view(focused && view->focus_part == 0 ? ">" : " ", 1), 1);
                put_bytes(&w, rubraview_bytes_view(value > 0.5 ? "[x] " : "[ ] ", 4), 4);
                put_text(&w, tr(second->unit), room - (w.cells - start));
                pad_to(&w, view->label_cols + 1 + 4 + cells_of(tr(second->unit)) + 1);
                put_bytes(&w, rubraview_bytes_view(focused && view->focus_part == 1 ? ">" : " ", 1), 1);
                put_bytes(&w, rubraview_bytes_view(other > 0.5 ? "[x] " : "[ ] ", 4), 4);
                put_text(&w, tr(second->label), room - (w.cells - start));
                break;
            }
            switch (def->type) {
                case RUBRAVIEW_SETTING_BOOL:
                    put_text(&w, value > 0.5 ? TU8("[x] on") : TU8("[ ] off"), room);
                    break;
                case RUBRAVIEW_SETTING_CHOICE: {
                    int32_t index = (int32_t)value;
                    const char *word = index >= 0 && index < def->choice_count ? tr_choice(def, def->choices[index]) : "?";
                    /* The languages by their own names, so each is found whatever is on screen. */
                    if (index >= 0 && index < def->choice_count && proven_u8str_view_eq(def->section, PROVEN_LIT("general")) &&
                        proven_u8str_view_eq(def->key, PROVEN_LIT("language")) && rubraview_lang_native_name(def->choices[index])) {
                        word = rubraview_lang_native_name(def->choices[index]);
                    }
                    char text[96];
                    bool rtl = has_rtl((proven_u8str_view_t){ .ptr = (const proven_byte_t *)word, .size = proven_cstr_len(word) });
                    int n = rubraview_fmt_cut(text, sizeof(text), rtl ? "< \xE2\x81\xA8{}\xE2\x81\xA9 >  {}/{}" : "< {} >  {}/{}",
                                     PROVEN_ARG(word), PROVEN_ARG((int)(index + 1)), PROVEN_ARG((int)def->choice_count));
                    put_text(&w, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)text, .size = n > 0 ? (size_t)n : 0 }, room);
                    break;
                }
                case RUBRAVIEW_SETTING_INT:
                case RUBRAVIEW_SETTING_FLOAT: {
                    int32_t first = 0, cells = 0;
                    slider_cells(view, def, &first, &cells);
                    double span = def->max_value - def->min_value;
                    int32_t filled = span > 0.0 ? (int32_t)floor((value - def->min_value) / span * (double)cells + 0.5) : 0;
                    if (filled < 0) filled = 0;
                    if (filled > cells) filled = cells;
                    put_bytes(&w, rubraview_bytes_view("[", 1), 1);
                    repeat(&w, rubraview_bytes_view("#", filled));
                    repeat(&w, rubraview_bytes_view("-", cells - filled));
                    put_bytes(&w, rubraview_bytes_view("]", 1), 1);
                    char text[64], digits[48];   /* RV-311: an int bare, a float with its decimals */
                    int n = rubraview_fmt_cut(text, sizeof(text), " {}", PROVEN_ARG(rubraview_setting_number_text(def, value, digits, sizeof digits)));
                    put_text(&w, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)text, .size = n > 0 ? (size_t)n : 0 }, width - w.cells);
                    if (def->unit.size > 0) {
                        put_bytes(&w, rubraview_bytes_view(" ", 1), 1);
                        put_words(&w, tr_unit(def->unit), width - w.cells);
                    }
                    break;
                }
                case RUBRAVIEW_SETTING_PATH:
                default: {
                    proven_u8str_view_t text = settings ? rubraview_settings_get_text(settings, def->section, def->key)
                                            : PROVEN_LIT("");
                    put_bytes(&w, rubraview_bytes_view("[", 1), 1);
                    int32_t inner = room - 2;
                    put_text(&w, text.size > 0 ? text : TU8("(not set)"), inner);
                    pad_to(&w, view->label_cols + room - 1);
                    put_bytes(&w, rubraview_bytes_view("]", 1), 1);
                    break;
                }
            }
            break;
        }
    }
    pad_to(&w, width);
    return finish(&w);
}

/* ---- a marked block of the grid (owner, 2026-09-28) ---- */

static bool selection_bounds(const rubraview_grid_selection_t *sel, int32_t *r0, int32_t *c0, int32_t *r1, int32_t *c1) {
    if (!sel || !sel->active) return false;
    bool forward = sel->anchor_row < sel->end_row ||
                   (sel->anchor_row == sel->end_row && sel->anchor_col <= sel->end_col);
    *r0 = forward ? sel->anchor_row : sel->end_row;
    *c0 = forward ? sel->anchor_col : sel->end_col;
    *r1 = forward ? sel->end_row : sel->anchor_row;
    *c1 = forward ? sel->end_col : sel->anchor_col;
    return true;
}

bool rubraview_grid_selection_row(const rubraview_grid_selection_t *selection, int32_t row,
                                  int32_t *out_first, int32_t *out_last) {
    int32_t r0, c0, r1, c1;
    if (!selection_bounds(selection, &r0, &c0, &r1, &c1) || row < r0 || row > r1) return false;
    *out_first = row == r0 ? c0 : 0;
    *out_last = row == r1 ? c1 : INT32_MAX;
    return true;
}

size_t rubraview_grid_selection_copy(const rubraview_grid_selection_t *selection,
                                     const proven_u8str_view_t *rows, int32_t row_count, char *out, size_t capacity) {
    if (!out || capacity == 0) return 0;
    out[0] = '\0';
    int32_t r0, c0, r1, c1;
    if (!rows || !selection_bounds(selection, &r0, &c0, &r1, &c1)) return 0;
    size_t len = 0;
    for (int32_t row = r0 < 0 ? 0 : r0; row <= r1 && row < row_count; ++row) {
        int32_t first = 0, last = 0;
        (void)rubraview_grid_selection_row(selection, row, &first, &last);
        if (row > r0 && row > 0) {
            if (len + 2 >= capacity) break;
            out[len++] = '\r';
            out[len++] = '\n';
        }
        size_t row_start = len;
        int32_t cell = 0;
        proven_u8str_view_t text = rows[row];
        for (size_t i = 0; i < text.size;) {
            uint32_t cp = 0;
            size_t n = next_code_point(rubraview_bytes_view((const char *)text.ptr + i, text.size - i), &cp);
            int w = cell_width(cp);
            if (cell > last) break;
            if (cell + w - 1 >= first) {
                if (len + n >= capacity) { out[len] = '\0'; return len; }
                proven_sys_mem_copy(out + len, text.ptr + i, n);
                len += n;
            }
            cell += w;
            i += n;
        }
        while (len > row_start && out[len - 1] == ' ') --len;   /* the row's padding is not text */
    }
    out[len] = '\0';
    return len;
}

int32_t rubraview_settings_view_table_row_at(const rubraview_settings_view_t *view, int32_t col, int32_t row) {
    if (!view || !view->doc || col < view->list_cols || row >= view->rows - 1) return -1;
    int32_t content_row = row - TITLE_ROWS;
    if (content_row < 0 || content_row >= rubraview_settings_view_visible_rows(view)) return -1;
    content_row += view->scroll;
    for (size_t i = 0; i < view->line_count; ++i) {
        const rubraview_settings_line_t *line = &view->lines[i];
        if (content_row < line->row || content_row >= line->row + line->height) continue;
        if (line->kind != RUBRAVIEW_LINE_TABLE) return -1;
        int32_t k = content_row - line->row;
        return k > 0 ? k : -1;   /* row 0 is the heading */
    }
    return -1;
}
