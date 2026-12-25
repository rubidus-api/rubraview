/*
 * RV-391 (R432, RFC-0013 §4.3, §5.4; D-439, D-440): keys of several strokes, and the guide card of the group they
 * open. A stroke the keymap holds as the start of a longer key opens its group; the card at the bottom of the window
 * shows the screen, the file, the path pressed and every next stroke with what it does, and stays until a stroke
 * ends it: a leaf runs (a repeat leaf keeps the group open), Esc or Q closes it, Backspace goes up one level, a
 * stroke the group has not is said in its foot and changes nothing. A click on a choice runs it; a press outside
 * closes the card. The open-file screen asks its own chain (browser, common, file's ways to open: RV-251).
 */
#include "app.h"
#include "rubraview/keycard.h"

enum { KC_CELLS = 64 };

/* The built-in groups' names (default_keymap.c's [groups]), for the language packs; the card says them through rubraview_tr_u8 */
static const char *const BUILT_IN_GROUPS[] = { N_("Go and folders"), N_("Copy to a folder"), N_("Move to a folder"), N_("File"), N_("Area of the picture"), N_("Window"),
                                              N_("Play and lists"), N_("Fine steps"), N_("View"), N_("Subtitles"), N_("Fine timing"), N_("Sound") };

static struct {
    rubraview_keyseq_state_t st;
    bool picker;                        /* opened on the open-file screen */
    char miss[48];                      /* the stroke the group has not, said in the foot until the next one */
    rubraview_pal_rect_t card;
    double grid_x, grid_y, cell_w, cell_h;
    rubraview_keycard_grid_t grid;
    size_t count;
    rubraview_keycard_cell_t cells[KC_CELLS];
} K;

bool keycard_pending(const app_state_t *app) {
    (void)app;
    (void)BUILT_IN_GROUPS;
    return rubraview_keyseq_pending(&K.st);
}

void keycard_cancel(app_state_t *app) {
    (void)app;
    K.st = (rubraview_keyseq_state_t){0};
    K.miss[0] = '\0';
    K.count = 0;
}

static size_t chain_of(app_state_t *app, bool picker, proven_u8str_view_t *out, size_t cap) {
    return picker ? rubraview_keymap_picker_chain(out, cap) : rubraview_keymap_mode_chain(key_mode(app), app->slideshow_running, out, cap);
}

static void run(app_state_t *app, proven_u8str_view_t action, bool picker) {
    if (picker && picker_file_key(app, action)) return;   /* RV-263: Delete, rename, copy / move to a folder on its picks */
    handle_action(app, action);
}

/* One stroke through the keymap: true when the keymap took it (ran, opened or is in a group). */
bool keycard_feed(app_state_t *app, rubraview_key_combo_t combo, bool picker) {
    if (!keycard_pending(app)) K.picker = picker;
    proven_u8str_view_t chain[8];
    size_t n = chain_of(app, K.picker, chain, 8);
    rubraview_keyseq_allow_fn allow = K.picker ? rubraview_keymap_picker_allows : NULL;
    bool repeat = app->key_repeat;
    rubraview_keyseq_result_t r = rubraview_keyseq_feed(&app->keymap, chain, n, allow, NULL, &K.st, combo, repeat);
    switch (r.kind) {
        case RUBRAVIEW_KEYSEQ_NONE:
            return false;
        case RUBRAVIEW_KEYSEQ_ACTION: {
            K.miss[0] = '\0';
            bool on_picker = K.picker;
            bool typing = rubraview_pal_window_text_input_on(app->window);
            run(app, r.action, on_picker);
            /* a field it opened (S the filter, F N the rename) does not get the key's own letter */
            if (!typing && rubraview_pal_window_text_input_on(app->window)) rubraview_pal_window_drop_typed(app->window);
            return true;
        }
        case RUBRAVIEW_KEYSEQ_MISS: {
            char key[32];
            proven_u8str_view_t t = rubraview_key_combo_format(key, sizeof key, combo);
            rubraview_fmt(K.miss, sizeof K.miss, "{}", PROVEN_ARG(t));
            return true;
        }
        case RUBRAVIEW_KEYSEQ_PENDING:
        case RUBRAVIEW_KEYSEQ_CANCEL:
        case RUBRAVIEW_KEYSEQ_UP:
            K.miss[0] = '\0';
            return true;
        case RUBRAVIEW_KEYSEQ_IGNORED:
        default:
            return true;
    }
}

/* While a group is open it has every key (the open-file screen left or opened meanwhile closes it). */
bool keycard_key(app_state_t *app, rubraview_key_combo_t combo) {
    if (!keycard_pending(app)) return false;
    if (K.picker != app->picker_open) { keycard_cancel(app); return false; }
    (void)keycard_feed(app, combo, K.picker);
    return true;
}

bool keycard_press(app_state_t *app, double x, double y, bool left) {
    if (!keycard_pending(app)) return false;
    if (!left || !pal_rect_has(K.card, x, y)) { keycard_cancel(app); return true; }   /* nothing under the card is pressed */
    size_t at = rubraview_keycard_cell_at(K.grid, K.count, x - K.grid_x, y - K.grid_y, K.cell_w, K.cell_h);
    if (at == SIZE_MAX) return true;
    rubraview_key_stroke_t s = K.cells[at].stroke;
    bool was_repeat = app->key_repeat;
    app->key_repeat = false;
    (void)keycard_feed(app, (rubraview_key_combo_t){ .modifiers = s.modifiers, .key_name = s.key_name }, K.picker);
    app->key_repeat = was_repeat;
    return true;
}

uint64_t keycard_signature(const app_state_t *app) {
    if (!keycard_pending(app)) return 0;
    uint64_t h = 1469598103934665603ull;
    size_t n = rubraview_key_combo_strokes(K.st.path);
    for (size_t i = 0; i < n; ++i) {
        rubraview_key_stroke_t s = rubraview_key_combo_stroke(K.st.path, i);
        h = (h ^ s.modifiers) * 1099511628211ull;
        for (size_t c = 0; c < s.key_name.size; ++c) h = (h ^ s.key_name.ptr[c]) * 1099511628211ull;
    }
    for (size_t i = 0; K.miss[i]; ++i) h = (h ^ (unsigned char)K.miss[i]) * 1099511628211ull;
    uint64_t parts[] = { (uint64_t)n, (uint64_t)K.picker, (uint64_t)key_mode(app), (uint64_t)app->slideshow_running,
                         (uint64_t)(int64_t)app->pointer_x, (uint64_t)(int64_t)app->pointer_y };
    for (size_t i = 0; i < sizeof parts / sizeof *parts; ++i) h = (h ^ parts[i]) * 1099511628211ull;
    return h;
}

/* The screen's name and what is on it: "Pictures · photo.jpg", "The open-file screen · 3 picked" */
/* What a leaf says on the card, short: a folder's path (owner, D-440: the card shows each number's folder), the two
   other ways to a folder by name, else the head of the action's words (up to its first "(", ":", ";" or ","). */
static size_t cell_words(app_state_t *app, const rubraview_keycard_cell_t *c, char *out, size_t cap, bool *path, size_t *keep, bool after_colon) {
    *path = false;
    *keep = 0;
    const char *turn = c->repeat ? "\xE2\x86\xBB " : "";   /* ↻ */
    int row = rubraview_keycard_folder_row(c->action);
    int n;
    if (row >= 0) {
        proven_u8str_view_t dir = row == 0 ? app->curation.copy_dir : rubraview_curation_target(&app->curation, row);
        *path = dir.size > 0;
        int lead = row == 0 ? rubraview_fmt(out, cap, "{}  ", PROVEN_ARG(T("Default folder"))) : 0;   /* kept whole when the path is cut */
        *keep = lead > 0 && (size_t)lead < cap ? (size_t)lead : 0;
        n = rubraview_fmt_cut(out + *keep, cap - *keep, "{}", PROVEN_ARG(dir.size ? rubraview_bytes_view(dir.ptr, (int)dir.size) : TU8("(not set)")));
        if (n > 0) n += (int)*keep;
    } else if (proven_u8str_view_eq(c->action, PROVEN_LIT("copy_to_other_folder")) || proven_u8str_view_eq(c->action, PROVEN_LIT("move_to_other_folder"))) {
        n = rubraview_fmt(out, cap, "{}", PROVEN_ARG(T("Another folder, typed or browsed")));
    } else if (proven_u8str_view_eq(c->action, PROVEN_LIT("copy_to_folder")) || proven_u8str_view_eq(c->action, PROVEN_LIT("move_to_folder"))) {
        n = rubraview_fmt(out, cap, "{}", PROVEN_ARG(T("The folder set for it")));
    } else {
        const char *said = rubraview_action_words(c->action);
        n = said ? rubraview_fmt(out, cap, "{}{}", PROVEN_ARG(turn), PROVEN_ARG(rubraview_tr(said)))
                 : rubraview_fmt(out, cap, "{}{}", PROVEN_ARG(turn), PROVEN_ARG(rubraview_bytes_view(c->action.ptr, (int)c->action.size)));
        size_t len = n > 0 ? ((size_t)n < cap ? (size_t)n : cap - 1) : 0;
        return rubraview_keycard_short_words(out, len, proven_cstr_len(turn), after_colon);
    }
    return n > 0 ? ((size_t)n < cap ? (size_t)n : cap - 1) : 0;
}

/* A path too wide for its cell keeps its end ("…\\Pictures\\keep"): the folder's own name is what tells them apart. */
static proven_u8str_view_t fit_path_tail(rubraview_renderer_t *r, char *buf, size_t cap, proven_u8str_view_t text, size_t keep, double width, double size) {
    double w = 0.0;
    (void)rubraview_pal_render_measure_text(r, text, size, &w);
    size_t at = keep;
    while (w > width && at < text.size) {
        size_t next = at + 1;
        while (next < text.size && text.ptr[next] != '\\' && text.ptr[next] != '/') ++next;
        if (next >= text.size) break;
        at = next;
        int n = rubraview_fmt_cut(buf, cap, "{}\xE2\x80\xA6{}", PROVEN_ARG(rubraview_bytes_view(text.ptr, (int)keep)),
                              PROVEN_ARG(rubraview_bytes_view(text.ptr + at, (int)(text.size - at))));   /* … */
        proven_u8str_view_t v = { (const proven_byte_t *)buf, n > 0 ? (size_t)n : 0 };
        (void)rubraview_pal_render_measure_text(r, v, size, &w);
        if (w <= width) return v;
    }
    return text;
}

static proven_u8str_view_t head_text(app_state_t *app, char *buf, size_t cap) {
    proven_u8str_view_t chain[8];
    size_t n = chain_of(app, K.picker, chain, 8);
    proven_u8str_view_t own = PROVEN_LIT("");
    for (size_t i = 0; i < n; ++i)
        if (chain[i].size > 0 && !proven_u8str_view_eq(chain[i], PROVEN_LIT("slideshow"))) { own = chain[i]; break; }
    const rubraview_key_context_info_t *info = rubraview_keymap_context_info(own);
    const char *screen = info ? rubraview_tr(info->heading) : "";
    int w;
    if (K.picker) {
        size_t picked = picker_picked_count(app);
        w = picked > 0 ? rubraview_fmt_cut(buf, cap, T("{}  ·  {} picked"), PROVEN_ARG(screen), PROVEN_ARG(picked))
                       : rubraview_fmt_cut(buf, cap, "{}", PROVEN_ARG(screen));
    } else {
        proven_u8str_view_t name = rubraview_path_basename(current_file_path(app));
        w = name.size > 0 ? rubraview_fmt_cut(buf, cap, "{}  ·  {}", PROVEN_ARG(screen), PROVEN_ARG(name))
                          : rubraview_fmt_cut(buf, cap, "{}", PROVEN_ARG(screen));
    }
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buf, .size = w > 0 ? (size_t)w : 0 };
}

void draw_keycard(app_state_t *app, double win_w, double win_h, double dpi) {
    if (!keycard_pending(app)) return;
    if (K.picker != app->picker_open) { keycard_cancel(app); return; }
    proven_u8str_view_t chain[8];
    size_t n = chain_of(app, K.picker, chain, 8);
    rubraview_keyseq_choice_t choices[KC_CELLS];
    size_t nc = rubraview_keyseq_choices(&app->keymap, chain, n, K.picker ? rubraview_keymap_picker_allows : NULL, NULL,
                                         K.st.path, choices, KC_CELLS);
    if (nc == 0) { keycard_cancel(app); return; }   /* the screen changed under it: its group is gone */
    K.count = rubraview_keycard_cells(choices, nc, K.cells, KC_CELLS);

    rubraview_renderer_t *r = app->renderer;
    double pad = 12.0 * dpi, head_h = 24.0 * dpi, foot_h = 20.0 * dpi, gap = 6.0 * dpi;
    double w = fmin(780.0 * dpi, win_w - 16.0 * dpi);
    double inner = w - 2.0 * pad;
    K.grid = rubraview_keycard_grid(K.count, inner, 240.0 * dpi, 4);
    K.cell_w = inner / (double)K.grid.columns;
    K.cell_h = 30.0 * dpi;
    double h = pad + head_h + gap + K.cell_h * (double)K.grid.rows + gap + foot_h + pad;
    if (h > win_h - 16.0 * dpi) {   /* a short window: rows closer, never off it */
        double room = win_h - 16.0 * dpi - (pad + head_h + gap + gap + foot_h + pad);
        K.cell_h = fmax(16.0 * dpi, room / (double)K.grid.rows);
        h = pad + head_h + gap + K.cell_h * (double)K.grid.rows + gap + foot_h + pad;
    }
    K.card = (rubraview_pal_rect_t){ (win_w - w) * 0.5, fmax(8.0 * dpi, win_h - h - 28.0 * dpi), w, h };
    rubraview_pal_render_fill_rect(r, K.card, THEMED(SURFACE_RAISED, 0xF6202326u), 6.0 * dpi);
    rubraview_pal_render_stroke_rect(r, K.card, COLOR_BOX_BORDER, 1.0, 6.0 * dpi);

    double x = K.card.x + pad, y = K.card.y + pad;
    /* the head: where and on what at the left, the path pressed and its group's name at the right */
    char path_buf[96], right[192], head[400], fit[400];
    proven_u8str_view_t path = rubraview_keycard_path(path_buf, sizeof path_buf, K.st.path);
    proven_u8str_view_t title = rubraview_keycard_title(&app->keymap, K.st.path);
    int rn = title.size > 0 ? rubraview_fmt_cut(right, sizeof right, "{}  {} \xE2\x80\xBA", PROVEN_ARG(rubraview_tr_u8(title)), PROVEN_ARG(path))
                            : rubraview_fmt_cut(right, sizeof right, "{} \xE2\x80\xBA", PROVEN_ARG(path));
    proven_u8str_view_t rv = { .ptr = (const proven_byte_t *)right, .size = rn > 0 ? (size_t)rn : 0 };
    double rw = 0.0;
    (void)rubraview_pal_render_measure_text(r, rv, 14.0 * dpi, &rw);
    rw = fmin(rw + 4.0 * dpi, inner * 0.5);
    rubraview_pal_render_draw_text(r, fit_text_measured(r, fit, sizeof fit, rv, rw, 14.0 * dpi),
                                   (rubraview_pal_rect_t){ x + inner - rw, y, rw, head_h }, 14.0 * dpi, THEMED(ACCENT, 0xFF9DB0CCu), RUBRAVIEW_TEXT_RIGHT);
    proven_u8str_view_t hv = head_text(app, head, sizeof head);
    rubraview_pal_render_draw_text(r, fit_text_measured(r, fit, sizeof fit, hv, inner - rw - 12.0 * dpi, 13.0 * dpi),
                                   (rubraview_pal_rect_t){ x, y, inner - rw - 12.0 * dpi, head_h }, 13.0 * dpi, THEMED(TEXT_DIM, 0xFFB0B0B0u), RUBRAVIEW_TEXT_LEFT);
    y += head_h + gap;

    /* the choices, row by row in letter order: the stroke in a chip, then what it does */
    K.grid_x = x;
    K.grid_y = y;
    for (size_t i = 0; i < K.count; ++i) {
        const rubraview_keycard_cell_t *c = &K.cells[i];
        double cx = x + (double)(i % K.grid.columns) * K.cell_w, cy = y + (double)(i / K.grid.columns) * K.cell_h;
        rubraview_pal_rect_t cell = { cx, cy, K.cell_w - 4.0 * dpi, K.cell_h - 3.0 * dpi };
        if (pal_rect_has(cell, app->pointer_x, app->pointer_y)) rubraview_pal_render_fill_rect(r, cell, THEMED(HOVER, 0x30FFFFFFu), 4.0 * dpi);
        proven_u8str_view_t kv = proven_u8str_view_from_cstr(c->key);
        double kw = 0.0;
        (void)rubraview_pal_render_measure_text(r, kv, 13.0 * dpi, &kw);
        kw = fmax(28.0 * dpi, kw + 14.0 * dpi);
        rubraview_pal_rect_t chip = { cx + 2.0 * dpi, cy + 3.0 * dpi, kw, cell.height - 6.0 * dpi };
        rubraview_pal_render_fill_rect(r, chip, THEMED(SURFACE_SUNKEN, 0xFF101215u), 3.0 * dpi);
        rubraview_pal_render_draw_text(r, kv, chip, 13.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
        char words[512];
        size_t wn = 0;
        bool is_path = false;
        size_t keep = 0;
        if (c->group) {
            int g = rubraview_fmt_cut(words, sizeof words, "\xE2\x96\xB8 {}", PROVEN_ARG(c->label.size ? rubraview_tr_u8(c->label) : TU8("more")));   /* ▸ */
            wn = g > 0 ? (size_t)g : 0;
        } else {
            wn = cell_words(app, c, words, sizeof words, &is_path, &keep, false);
            for (size_t j = 0; j < K.count; ++j) {   /* the same short words as another leaf: say the part that differs */
                char other[512];
                bool op; size_t ok;
                if (j == i || K.cells[j].group) continue;
                size_t on = cell_words(app, &K.cells[j], other, sizeof other, &op, &ok, false);
                if (on == wn && proven_sys_mem_cmp(other, words, wn) == 0) { wn = cell_words(app, c, words, sizeof words, &is_path, &keep, true); break; }
            }
        }
        proven_u8str_view_t wv = { .ptr = (const proven_byte_t *)words, .size = wn };
        double tx = chip.x + kw + 8.0 * dpi, tw = cx + cell.width - tx - 4.0 * dpi;
        char tail[512];
        rubraview_pal_render_draw_text(r, is_path ? fit_path_tail(r, tail, sizeof tail, wv, keep, tw, 13.0 * dpi) : fit_text_measured(r, fit, sizeof fit, wv, tw, 13.0 * dpi),
                                       (rubraview_pal_rect_t){ tx, cy, tw, cell.height }, 13.0 * dpi,
                                       c->group ? THEMED(ACCENT, 0xFF9DB0CCu) : COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    }
    y += K.cell_h * (double)K.grid.rows + gap;

    /* the foot: a stroke the group has not, or how to leave it */
    char foot[160];
    int fn = K.miss[0] ? rubraview_fmt_cut(foot, sizeof foot, T("{} is not in this group  ·  Esc cancels  ·  Backspace goes up"), PROVEN_ARG(K.miss))
                       : rubraview_fmt_cut(foot, sizeof foot, "{}", PROVEN_ARG(T("Esc cancels  ·  Backspace goes up  ·  a click runs it")));
    proven_u8str_view_t fv = { .ptr = (const proven_byte_t *)foot, .size = fn > 0 ? (size_t)fn : 0 };
    rubraview_pal_render_draw_text(r, fit_text_measured(r, fit, sizeof fit, fv, inner, 12.0 * dpi), (rubraview_pal_rect_t){ x, y, inner, foot_h }, 12.0 * dpi,
                                   K.miss[0] ? THEMED(WARNING, 0xFFFFC14Du) : THEMED(TEXT_DIM, 0xFFB0B0B0u), RUBRAVIEW_TEXT_LEFT);
}
