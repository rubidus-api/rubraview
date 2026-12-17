#include "rubraview/core.h"
#include "rubraview/keycard.h"

/* R432 (RFC-0013 §5.4): the guide card's content and grid. */

size_t rubraview_keycard_cells(const rubraview_keyseq_choice_t *choices, size_t count, rubraview_keycard_cell_t *out, size_t cap) {
    size_t n = 0;
    for (size_t i = 0; choices && out && i < count && n < cap; ++i) {
        rubraview_keycard_cell_t *c = &out[n++];
        *c = (rubraview_keycard_cell_t){ .stroke = choices[i].stroke, .group = choices[i].group, .repeat = choices[i].repeat,
                                         .action = choices[i].action, .label = choices[i].label };
        (void)rubraview_key_combo_format(c->key, sizeof c->key,
                                         (rubraview_key_combo_t){ .modifiers = choices[i].stroke.modifiers, .key_name = choices[i].stroke.key_name });
    }
    return n;
}

proven_u8str_view_t rubraview_keycard_path(char *buf, size_t cap, rubraview_key_combo_t path) {
    if (!buf || cap == 0) return PROVEN_LIT("");
    size_t used = 0, n = rubraview_key_combo_strokes(path);
    buf[0] = '\0';
    for (size_t i = 0; i < n; ++i) {
        rubraview_key_stroke_t s = rubraview_key_combo_stroke(path, i);
        char one[32];
        proven_u8str_view_t t = rubraview_key_combo_format(one, sizeof one, (rubraview_key_combo_t){ .modifiers = s.modifiers, .key_name = s.key_name });
        int w = rubraview_fmt(buf + used, cap - used, i == 0 ? "{}" : " \xE2\x80\xBA {}", PROVEN_ARG(t));   /* › */
        if (w <= 0 || (size_t)w >= cap - used) break;
        used += (size_t)w;
    }
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buf, .size = used };
}

proven_u8str_view_t rubraview_keycard_title(const rubraview_keymap_t *keymap, rubraview_key_combo_t path) {
    for (size_t n = rubraview_key_combo_strokes(path); keymap && n > 0; --n) {
        rubraview_key_combo_t head = path;
        head.more = (uint32_t)(n - 1);
        for (size_t i = n - 1; i < RUBRAVIEW_KEY_STROKES_MAX - 1; ++i) head.rest[i] = (rubraview_key_stroke_t){0};
        const rubraview_key_group_t *g = rubraview_keymap_group(keymap, head);
        if (g && g->label.size > 0) return g->label;
    }
    return PROVEN_LIT("");
}

rubraview_keycard_grid_t rubraview_keycard_grid(size_t count, double width, double cell_width, size_t max_columns) {
    rubraview_keycard_grid_t g = { .columns = 1, .rows = 0 };
    if (count == 0) return g;
    if (cell_width > 0.0 && width > cell_width) g.columns = (size_t)(width / cell_width);
    if (max_columns > 0 && g.columns > max_columns) g.columns = max_columns;
    if (g.columns > count) g.columns = count;
    if (g.columns == 0) g.columns = 1;
    g.rows = (count + g.columns - 1) / g.columns;
    return g;
}

size_t rubraview_keycard_cell_at(rubraview_keycard_grid_t grid, size_t count, double x, double y, double cell_width, double cell_height) {
    if (x < 0.0 || y < 0.0 || cell_width <= 0.0 || cell_height <= 0.0 || grid.columns == 0) return SIZE_MAX;
    size_t col = (size_t)(x / cell_width), row = (size_t)(y / cell_height);
    if (col >= grid.columns || row >= grid.rows) return SIZE_MAX;
    size_t at = row * grid.columns + col;
    return at < count ? at : SIZE_MAX;
}

int rubraview_keycard_folder_row(proven_u8str_view_t action) {
    if (proven_u8str_view_eq(action, PROVEN_LIT("copy_to_default")) || proven_u8str_view_eq(action, PROVEN_LIT("move_to_default"))) return 0;
    if (action.size != 9 || !action.ptr || action.ptr[8] < '1' || action.ptr[8] > '9') return -1;
    proven_u8str_view_t stem = { action.ptr, 8 };
    return proven_u8str_view_eq(stem, PROVEN_LIT("copy_to_")) || proven_u8str_view_eq(stem, PROVEN_LIT("move_to_")) ? action.ptr[8] - '0' : -1;
}

size_t rubraview_keycard_short_words(char *text, size_t len, size_t from, bool after_colon) {
    if (!text) return 0;
    if (from > len) from = len;
    if (after_colon) {
        size_t colon = from;
        while (colon < len && text[colon] != ':') ++colon;
        if (colon + 1 < len) {
            size_t at = colon + 1;
            while (at < len && text[at] == ' ') ++at;
            for (size_t i = 0; at + i < len; ++i) text[from + i] = text[at + i];
            len -= at - from;
        }
    }
    size_t cut = len;
    for (size_t i = from + 1; i < len && cut == len; ++i)
        if (text[i] == '(' || (!after_colon && text[i] == ':') || text[i] == ';' || text[i] == ',') cut = i;
    while (cut > from && text[cut - 1] == ' ') --cut;
    text[cut] = 0;
    return cut;
}
