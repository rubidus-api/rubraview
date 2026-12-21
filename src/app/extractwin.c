/* RV-272 (owner, 2026-11-12: "압축파일을 루브라뷰로 바로 풀어버릴 때, 메인 창 없이 카드만 보이게(카드는 외부 창으로 독립시키는게
   맞을 듯 합니다) 하고 압축 푸는 것이 끝나면 (창에 바로 종료 체크박스가 있으며, 기존 설정을 기억하고, 설정창에서도 옵션 설정
   가능) 옵션에 따라 바로 꺼지던가 아니면 미리 지정한 동작(바로 끄기, 카드 상태로 대기하기, 압축 푼 폴더 열기)을 수행"; asked:
   stay by default, the folder in Explorer or in Rubraview by choice, its own window when a viewer is open too):
   Explorer's Extract here, into a folder of its name, Smart extract and Extract to... run in a small window of their own, the progress card's rows,
   Stop and a "Close when done" box in it. A launch for them alone makes the viewer's window without showing it, and
   ends when this window closes. A locked archive's password is asked in it; names already there go to the clashes
   window. What follows is `archive.after_extract` (`rubraview_extract_after`); a failure or a stop stays. */
#include "app.h"
#include "rubraview/archive_job.h"

void archwork_password_typed(app_state_t *app, proven_u8str_view_t password);   /* archwork.c */

#define XW_W 420
#define XW_H 224
#define XW_QUEUE 8

typedef struct { rubraview_shell_verb_t verb; char **paths; size_t count; } xw_req_t;
static xw_req_t g_queue[XW_QUEUE];
static size_t g_queued;

bool shell_verb_extracts(rubraview_shell_verb_t verb) {
    return rubraview_shell_extract_mode(verb) >= 0;
}

void main_window_show(app_state_t *app) {
    if (!app->main_hidden) return;
    app->main_hidden = false;
    rubraview_pal_window_set_visible(app->window, true);
    app_log(app, "window", PROVEN_LIT("the viewer's window shown"));
}

static rubraview_extract_after_t after_setting(const app_state_t *app, const char *key) {
    bool kept = key[proven_cstr_len("after_extract")] != '\0';   /* "after_extract_open" */
    return (rubraview_extract_after_t)lround(kept ? rubraview_settings_get(&app->settings, PROVEN_LIT("archive"), PROVEN_LIT("after_extract_open"))
                                                  : rubraview_settings_get(&app->settings, PROVEN_LIT("archive"), PROVEN_LIT("after_extract")));
}

static bool xw_make(app_state_t *app) {
    if (app->xw_open) return true;
    rubraview_window_config_t config = { .title = T("Rubraview - extract"), .width = XW_W, .height = XW_H, .stands_alone = true, .hidden = true };
    app->xw_window = rubraview_pal_window_create(window_block_take(app, &app->xw_block), &config);
    if (!app->xw_window) return false;
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->xw_window, &w, &h);
    app->xw_renderer = rubraview_pal_render_create(window_block_arena(app, &app->xw_block), rubraview_pal_window_native_handle(app->xw_window), w, h);
    ui_font_apply_all(app);
    if (!app->xw_renderer) {
        rubraview_pal_window_destroy(app->xw_window);
        window_block_give(app, &app->xw_block);
        app->xw_window = NULL;
        return false;
    }
    app->xw_open = true;
    app->xw_dirty = true;
    return true;
}

static void xw_wipe_password(app_state_t *app) {
    secure_wipe(rubraview_mem_mut(app->xw_pw, sizeof app->xw_pw));
    secure_wipe(rubraview_mem_mut(app->xw_composing, sizeof app->xw_composing));
    app->xw_pw_len = app->xw_composing_len = 0;
    app->xw_pw_shown = false;
}

/* The window goes; with the viewer's window never shown, so does this launch. */
static void xw_close(app_state_t *app) {
    if (app->xw_open) {
        if (app->xw_renderer) rubraview_pal_render_destroy(app->xw_renderer);
        if (app->xw_window) rubraview_pal_window_destroy(app->xw_window);
        window_block_give(app, &app->xw_block);
    }
    app->xw_renderer = NULL;
    app->xw_window = NULL;
    app->xw_open = false;
    app->xw_close_after = false;
    xw_wipe_password(app);
    settings_write_if_changed(app, false);   /* the box's choice, kept for the next */
    extractwin_check_end(app);
}

/* The viewer ends: the window goes with it, nothing else asked. */
void extractwin_window_close(app_state_t *app) {
    if (!app->xw_open) return;
    if (app->xw_renderer) rubraview_pal_render_destroy(app->xw_renderer);
    if (app->xw_window) rubraview_pal_window_destroy(app->xw_window);
    window_block_give(app, &app->xw_block);
    app->xw_renderer = NULL;
    app->xw_window = NULL;
    app->xw_open = false;
    xw_wipe_password(app);
}

void extractwin_check_end(app_state_t *app) {
    if (app->main_hidden && !app->xw_open && !archwork_busy(app) && g_queued == 0) {
        app_log(app, "window", PROVEN_LIT("the extraction's window closed: this launch ends"));
        rubraview_pal_window_request_close(app->window);
    }
}

static void free_req(xw_req_t *r) {
    for (size_t i = 0; r->paths && i < r->count; ++i) rubraview_free(r->paths[i]);
    rubraview_free(r->paths);
    r->paths = NULL;
    r->count = 0;
}

static xw_req_t g_to;   /* RV-314: Extract to...'s archives while its folder is chosen */

static void extract_to_chosen(app_state_t *app, void *ctx, bool accepted, const proven_u8str_view_t *dirs, size_t n, uint32_t filter) {
    (void)ctx; (void)filter;
    if (!accepted || n == 0 || g_to.count == 0) {
        free_req(&g_to);
        extractwin_finished(app, false, false, TU8("no folder was chosen"), PROVEN_LIT(""));
        return;
    }
    proven_u8str_view_t *views = (proven_u8str_view_t *)rubraview_malloc_product(g_to.count, sizeof *views, 1);
    for (size_t i = 0; views && i < g_to.count; ++i) views[i] = proven_u8str_view_from_cstr(g_to.paths[i]);
    if (views) archwork_extract_windowed(app, views, g_to.count, rubraview_shell_extract_mode(g_to.verb), dirs[0]);
    rubraview_free(views);
    free_req(&g_to);
}

static void start(app_state_t *app, rubraview_shell_verb_t verb, const proven_u8str_view_t *paths, size_t count) {
    if (!xw_make(app)) {   /* no window of its own: the viewer's card, as before */
        main_window_show(app);
        archwork_extract_paths(app, paths, count, rubraview_shell_extract_mode(verb), verb == RUBRAVIEW_SHELL_VERB_EXTRACT_TO);
        return;
    }
    app->xw_state = XW_WORKING;
    app->xw_ok = false;
    app->xw_line[0] = app->xw_path[0] = '\0';
    rubraview_fmt(app->xw_title, sizeof app->xw_title, "{}", PROVEN_ARG(T("Extracting")));
    app->xw_dirty = true;
    draw_extract_window(app);
    rubraview_pal_window_set_visible(app->xw_window, true);
    if (verb == RUBRAVIEW_SHELL_VERB_EXTRACT_TO) {   /* RV-314: Rubraview's own folder window, over this one; the archives kept till it answers */
        free_req(&g_to);
        g_to.paths = (char **)rubraview_malloc_product(count ? count : 1, sizeof(char *), 1);
        for (size_t i = 0; g_to.paths && i < count; ++i) if ((g_to.paths[g_to.count] = rubraview_strndup_view(paths[i]))) g_to.count++;
        g_to.verb = verb;
        proven_u8str_view_t first = count ? rubraview_path_dirname(paths[0]) : PROVEN_LIT("");
        choose_opts_t o = { .mode = RUBRAVIEW_CHOOSE_FOLDER, .title = T("Extract into which folder"), .start_dir = first,
                            .over = rubraview_pal_window_native_handle(app->xw_window) };
        if (!g_to.paths || !choose_ask(app, &o, extract_to_chosen, NULL)) {
            free_req(&g_to);
            extractwin_finished(app, false, false, TU8("no folder was chosen"), PROVEN_LIT(""));
        }
        return;
    }
    archwork_extract_windowed(app, paths, count, rubraview_shell_extract_mode(verb), PROVEN_LIT(""));
}

/* Explorer's Extract: now, or after the one under way (in the order asked). */
void extractwin_request(app_state_t *app, rubraview_shell_verb_t verb, const proven_u8str_view_t *paths, size_t count) {
    bool busy = archwork_busy(app) || archwork_windowed(app) || (app->xw_open && app->xw_state != XW_DONE);
    if (!busy) { start(app, verb, paths, count); return; }
    if (g_queued >= XW_QUEUE) { osd_say(app, TU8("too much is waiting: that request was dropped")); return; }
    xw_req_t *r = &g_queue[g_queued];
    r->verb = verb;
    r->paths = rubraview_alloc_zero(count ? count : 1, sizeof *r->paths);
    if (!r->paths) return;
    for (size_t i = 0; i < count; ++i) {
        r->paths[i] = rubraview_alloc(paths[i].size + 1);
        if (!r->paths[i]) { free_req(r); return; }
        proven_sys_mem_copy(r->paths[i], paths[i].ptr, paths[i].size);
        r->paths[i][paths[i].size] = '\0';
        r->count = i + 1;
    }
    g_queued++;
    app_log(app, "extract", PROVEN_LIT("waits for the one under way"));
}

static bool start_next(app_state_t *app) {
    if (g_queued == 0 || archwork_busy(app)) return false;
    xw_req_t r = g_queue[0];
    for (size_t i = 1; i < g_queued; ++i) g_queue[i - 1] = g_queue[i];
    g_queued--;
    proven_u8str_view_t views[64] = {0};
    size_t n = r.count < 64 ? r.count : 64;
    for (size_t i = 0; i < n; ++i) views[i] = proven_u8str_view_from_cstr(r.paths[i]);
    start(app, r.verb, views, n);
    free_req(&r);
    return true;
}

void extractwin_ask_password(app_state_t *app, proven_u8str_view_t archive, bool wrong) {
    if (!xw_make(app)) return;
    xw_wipe_password(app);
    proven_u8str_view_t name = rubraview_path_basename(archive);
    rubraview_fmt(app->xw_title, sizeof app->xw_title, wrong ? T("Wrong password for {}") : T("{} is locked"),
                  PROVEN_ARG(rubraview_bytes_view((const char *)name.ptr, (int)name.size)));
    app->xw_state = XW_PASSWORD;
    rubraview_pal_window_text_input(app->xw_window, true);
    rubraview_pal_window_text_ime(app->xw_window, false);   /* D-262: hidden, plain letters; the eye brings the IME */
    app->xw_dirty = true;
    draw_extract_window(app);
    rubraview_pal_window_set_visible(app->xw_window, true);
}

static void password_answer(app_state_t *app, bool given) {
    rubraview_pal_window_text_input(app->xw_window, false);
    app->xw_state = XW_WORKING;
    rubraview_fmt(app->xw_title, sizeof app->xw_title, "{}", PROVEN_ARG(T("Extracting")));
    app->xw_dirty = true;
    if (given && app->xw_pw_len > 0) {
        archwork_password_typed(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)app->xw_pw, .size = app->xw_pw_len });
        xw_wipe_password(app);
        return;
    }
    xw_wipe_password(app);
    archwork_password_typed(app, PROVEN_LIT(""));   /* let go */
    extractwin_finished(app, false, false, TU8("not extracted: it needs its password"), PROVEN_LIT(""));
}

static void open_in_viewer(app_state_t *app, proven_u8str_view_t path) {
    main_window_show(app);
    if (picker_in_archive(app)) picker_leave_archive(app);
    if (!app->picker_open) handle_action(app, PROVEN_LIT("open_picker"));
    picker_navigate_then(app, path, &(picker_after_t){ .focus = PICKER_FOCUS_FIRST });
}

void extractwin_finished(app_state_t *app, bool succeeded, bool names_asked, proven_u8str_view_t line, proven_u8str_view_t root) {
    app_log(app, "extract", line);
    rubraview_fmt(app->xw_line, sizeof app->xw_line, "{}", PROVEN_ARG(rubraview_bytes_view((const char *)line.ptr, (int)line.size)));
    rubraview_fmt(app->xw_path, sizeof app->xw_path, "{}", PROVEN_ARG(rubraview_bytes_view((const char *)root.ptr, (int)root.size)));
    app->xw_ok = succeeded;
    if (app->xw_close_after) { xw_close(app); if (!start_next(app)) extractwin_check_end(app); return; }   /* closed while it worked */
    if (start_next(app)) return;   /* more asked meanwhile: the last one's result decides */
    proven_u8str_view_t path = app_keep(app, cstr(app->xw_path));
    rubraview_extract_after_t after = rubraview_extract_after(after_setting(app, "after_extract"), succeeded && path.size > 0, names_asked);
    switch (after) {
        case RUBRAVIEW_AFTER_CLOSE:
            xw_close(app);
            return;
        case RUBRAVIEW_AFTER_EXPLORER:
            if (!rubraview_pal_shell_open_folder(path, false)) break;   /* it could not: the card stays to say so */
            xw_close(app);
            return;
        case RUBRAVIEW_AFTER_RUBRAVIEW:
            open_in_viewer(app, path);
            xw_close(app);
            return;
        case RUBRAVIEW_AFTER_STAY:
        default:
            break;
    }
    if (!app->xw_open && !xw_make(app)) { extractwin_check_end(app); return; }
    app->xw_state = XW_DONE;
    rubraview_fmt(app->xw_title, sizeof app->xw_title, "{}", PROVEN_ARG(succeeded ? T("Extracted") : app->xw_path[0] ? T("Extracted, not all of it") : T("Not extracted")));
    app->xw_dirty = true;
    draw_extract_window(app);
    rubraview_pal_window_set_visible(app->xw_window, true);
}

/* ---- the box ---- */

static bool box_ticked(const app_state_t *app) { return after_setting(app, "after_extract") == RUBRAVIEW_AFTER_CLOSE; }

static void box_toggle(app_state_t *app) {
    rubraview_extract_after_t now = after_setting(app, "after_extract");
    bool tick = now != RUBRAVIEW_AFTER_CLOSE;
    if (tick) rubraview_settings_set(&app->settings, PROVEN_LIT("archive"), PROVEN_LIT("after_extract_open"), (double)now);
    rubraview_extract_after_t next = rubraview_extract_after_box(now, tick, after_setting(app, "after_extract_open"));
    rubraview_settings_set(&app->settings, PROVEN_LIT("archive"), PROVEN_LIT("after_extract"), (double)next);
    settings_write_if_changed(app, false);
    app->sw->dirty = true;
    app->xw_dirty = true;
}

/* ---- drawing ---- */

static void draw_button(app_state_t *app, rubraview_pal_rect_t b, const char *word, bool first, double dpi) {
    bool over = pal_rect_has(b, app->xw_px, app->xw_py);
    rubraview_pal_render_fill_rect(app->renderer, b, first ? COLOR_TILE_CURRENT : over ? THEMED(HOVER, 0x50FFFFFFu) : COLOR_TILE_FILL, 4.0 * dpi);
    if (first && over) rubraview_pal_render_fill_rect(app->renderer, b, THEMED(HOVER, 0x30FFFFFFu), 4.0 * dpi);
    if (!first) rubraview_pal_render_stroke_rect(app->renderer, b, COLOR_BOX_BORDER, 1.0, 4.0 * dpi);
    rubraview_pal_render_draw_text(app->renderer, cstr(word), b, 12.5 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
}

static double xw_wrap(app_state_t *app, proven_u8str_view_t text, double x, double y, double width, double size, uint32_t argb, double dpi, bool bold) {
    if (text.size == 0 || width <= 1.0) return 0.0;
    double tw = 0.0, th = 0.0;
    bool ok = rubraview_pal_render_measure_text_wrapped(app->renderer, text, size, width, &tw, &th);
    double h = rubraview_progress_wrapped_height(ok ? th : 0.0, ceil(size * 1.35), 2.0 * dpi);
    rubraview_pal_rect_t rect = { x, y, width, h };
    rubraview_pal_render_draw_text(app->renderer, text, rect, size, argb, RUBRAVIEW_TEXT_LEFT);
    if (bold) rubraview_pal_render_draw_text(app->renderer, text, (rubraview_pal_rect_t){ rect.x + 0.5 * dpi, rect.y, rect.width, rect.height }, size, argb, RUBRAVIEW_TEXT_LEFT);
    return h;
}

/* "Close when done", its row's top at `y`; returns its width (draws only when `draw`). */
static double draw_done_box(app_state_t *app, double y, double dpi, bool draw) {
    double pad = 12.0 * dpi, side = 15.0 * dpi;
    const char *word = T("Close when done");
    double tw = 0.0;
    (void)rubraview_pal_render_measure_text(app->renderer, cstr(word), 12.5 * dpi, &tw);
    double cb_w = side + 8.0 * dpi + tw + 4.0 * dpi;
    if (!draw) return cb_w;
    rubraview_pal_rect_t sq = { pad, y, side, side };
    app->xw_box = (rubraview_pal_rect_t){ pad - 4.0 * dpi, y - 5.0 * dpi, side + 14.0 * dpi + tw, side + 10.0 * dpi };
    bool on = box_ticked(app);
    rubraview_pal_render_fill_rect(app->renderer, sq, on ? COLOR_TILE_CURRENT : THEMED(SURFACE_SUNKEN, 0xFF141414u), 3.0 * dpi);
    rubraview_pal_render_stroke_rect(app->renderer, sq, pal_rect_has(app->xw_box, app->xw_px, app->xw_py) ? COLOR_TEXT : COLOR_BOX_BORDER, 1.0 * dpi, 3.0 * dpi);
    if (on) rubraview_pal_render_draw_text(app->renderer, PROVEN_LIT("\xE2\x9C\x93"), sq, 12.5 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    rubraview_pal_render_draw_text(app->renderer, cstr(word), (rubraview_pal_rect_t){ pad + side + 8.0 * dpi, y - 3.0 * dpi, tw + 6.0 * dpi, side + 6.0 * dpi },
                                   12.5 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
    return cb_w;
}

/* RV-315 / R429: compact footer — inline "Close when done" with 1-row buttons when room allows, else stacked;
   returns page height. */
static double draw_foot(app_state_t *app, double cw, double h, double above, double sy, const char *const *words, int n,
                        rubraview_pal_rect_t *out, bool box, double dpi) {
    double pad = 12.0 * dpi, bh = 32.0 * dpi, gap = 6.0 * dpi, width = fmax(80.0 * dpi, cw - 2.0 * pad);
    rubraview_pal_rect_t r[3] = { 0 };
    double block = n > 0 ? dlgpage_buttons(app->renderer, words, (size_t)n, pad, cw - pad, 0.0, 12.5 * dpi, 14.0 * dpi, 64.0 * dpi, bh, gap, r) : 0.0;
    size_t button_rows = 0;
    double buttons_w = 0.0;
    if (n > 0) {
        button_rows = 1;
        for (int i = 1; i < n; ++i) if (fabs(r[i].y - r[i - 1].y) > 0.5) button_rows++;
        if (button_rows == 1) buttons_w = (r[n - 1].x + r[n - 1].width) - r[0].x;
    }
    double cb_w = box ? draw_done_box(app, 0.0, dpi, false) : 0.0;
    bool inline_foot = box && rubraview_progress_footer_inline(cb_w, buttons_w, button_rows, 10.0 * dpi, width);
    double cb_h = box && !inline_foot ? 22.0 * dpi : 0.0;
    double cb_gap = box && !inline_foot && n > 0 ? 6.0 * dpi : 0.0;
    double foot_h = inline_foot ? block : cb_h + cb_gap + block;
    double foot = fmax(above + 10.0 * dpi, h - pad - foot_h);
    if (box) (void)draw_done_box(app, inline_foot ? foot - sy + (bh - 15.0 * dpi) * 0.5 : foot - sy + 2.0 * dpi, dpi, true);
    double btn_top = foot + (inline_foot ? 0.0 : cb_h + cb_gap);
    for (int i = 0; i < n; ++i) {
        out[i] = (rubraview_pal_rect_t){ r[i].x, r[i].y + btn_top - sy, r[i].width, r[i].height };
        draw_button(app, out[i], words[i], i == 0, dpi);
    }
    return foot + foot_h + pad;
}

void draw_extract_window(app_state_t *app) {
    if (!app->xw_open) return;
    double now = rubraview_pal_time_now_seconds();
    if (app->xw_state == XW_WORKING && now - app->xw_drawn_at >= 0.25) app->xw_dirty = true;   /* the bar moves */
    if (!app->xw_dirty) return;
    app->xw_dirty = false;
    app->xw_drawn_at = now;
    int32_t iw = 0, ih = 0;
    rubraview_pal_window_get_size(app->xw_window, &iw, &ih);
    double w = (double)iw, h = (double)ih, dpi = rubraview_pal_window_dpi_scale(app->xw_window), pad = 12.0 * dpi;
    double cw = dlgpage_width(&app->xw_page, w, dpi), width = fmax(80.0 * dpi, cw - 2.0 * pad), sy = app->xw_page.scroll;   /* RV-315 */
    rubraview_renderer_t *main_renderer = app->renderer;
    app->renderer = app->xw_renderer;   /* the cards' drawing helpers draw with app->renderer */
    rubraview_pal_render_begin(app->renderer, THEMED(SURFACE_RAISED, 0xFF242424u));
    rubraview_pal_rect_t c = { 0.0, -sy, cw, h };
    double y = pad - sy;
    bool working = app->xw_state == XW_WORKING && app->prog.source == PROGRESS_ARCHWORK && app->prog.windowed;
    const char *title = working ? app->prog.title : app->xw_title;
    y += xw_wrap(app, cstr(title), pad, y, width, 15.0 * dpi, COLOR_TEXT, dpi, true) + 6.0 * dpi;   /* on screen; y + sy on the page */
    double page = 0.0;
    app->xw_btn_n = 0;
    app->xw_stop = app->xw_eye = app->xw_box = (rubraview_pal_rect_t){0};   /* only what is drawn now answers */
    for (int i = 0; i < 3; ++i) app->xw_btn[i] = (rubraview_pal_rect_t){0};
    if (app->xw_state == XW_PASSWORD) {
        const char *hint = app->xw_pw_shown ? T("Type its password, then Enter (shown: any letter)")
                                            : T("Type its password, then Enter (English letters, digits and symbols)");
        y += xw_wrap(app, cstr(hint), pad, y, width, 12.5 * dpi, THEMED(TEXT, 0xB0F0F0F0u), dpi, false) + 8.0 * dpi;
        double eye_w = 56.0 * dpi;
        rubraview_pal_rect_t field = { pad, y, fmax(40.0 * dpi, width - eye_w - 6.0 * dpi), 32.0 * dpi };
        rubraview_pal_render_fill_rect(app->renderer, field, THEMED(SURFACE_SUNKEN, 0xFF141414u), 4.0 * dpi);
        rubraview_pal_render_stroke_rect(app->renderer, field, COLOR_TILE_CURRENT, 1.5 * dpi, 4.0 * dpi);
        char shown[600];
        size_t n = 0;
        if (app->xw_pw_shown) {
            n = (size_t)rubraview_fmt(shown, sizeof shown, "{}{}", PROVEN_ARG(rubraview_bytes_view(app->xw_pw, (int)app->xw_pw_len)),
                                      PROVEN_ARG(rubraview_bytes_view(app->xw_composing, (int)app->xw_composing_len)));
        } else {
            for (size_t i = 0; i < app->xw_pw_len && n + 3 < sizeof shown; ++i) { shown[n++] = (char)0xE2; shown[n++] = (char)0x97; shown[n++] = (char)0x8F; }
        }
        if (n + 2 < sizeof shown) { shown[n++] = '|'; shown[n] = '\0'; }
        rubraview_pal_render_draw_text(app->renderer, (proven_u8str_view_t){ (const proven_byte_t *)shown, n },
                                       (rubraview_pal_rect_t){ field.x + 8.0 * dpi, field.y, field.width - 16.0 * dpi, field.height }, 14.0 * dpi, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
        secure_wipe(rubraview_mem_mut(shown, sizeof shown));
        app->xw_eye = (rubraview_pal_rect_t){ field.x + field.width + 6.0 * dpi, y, eye_w, field.height };
        draw_button(app, app->xw_eye, app->xw_pw_shown ? T("Hide") : T("Show"), false, dpi);
        const char *words[2] = { T("OK"), T("Cancel") };
        page = draw_foot(app, cw, h, y + field.height + sy, sy, words, 2, app->xw_btn, false, dpi);
        app->xw_btn_n = 2;
    } else if (working) {
        const char *note = app->prog.stopping ? T("stopping...") : T("Esc or Stop stops it");
        y += xw_wrap(app, cstr(note), pad, y, width, 12.5 * dpi, THEMED(TEXT, 0xB0F0F0F0u), dpi, false) + 6.0 * dpi;
        double end_y = progress_rows(app, c, y, dpi);
        double below = end_y + sy;
        const char *words[1] = { T("Stop") };
        page = draw_foot(app, cw, h, below, sy, words, app->prog.stopping ? 0 : 1, &app->xw_stop, true, dpi);
    } else if (app->xw_state == XW_WORKING) {
        y += xw_wrap(app, cstr(T("Starting...")), pad, y, width, 13.0 * dpi, COLOR_TEXT, dpi, false);
        page = draw_foot(app, cw, h, y + sy, sy, NULL, 0, app->xw_btn, true, dpi);
    } else {   /* done */
        y += xw_wrap(app, cstr(app->xw_line), pad, y, width, 13.0 * dpi, COLOR_TEXT, dpi, false);
        double below = y + sy;
        if (app->xw_path[0]) {
            y += 4.0 * dpi;
            y += xw_wrap(app, cstr(app->xw_path), pad, y, width, 12.0 * dpi, THEMED(TEXT, 0xB0F0F0F0u), dpi, false);
            below = y + sy;
            const char *words[3] = { T("Open it here"), T("Show in Explorer"), T("Close") };
            page = draw_foot(app, cw, h, below, sy, words, 3, app->xw_btn, true, dpi);
            app->xw_btn_n = 3;
        } else {
            const char *words[1] = { T("Close") };
            page = draw_foot(app, cw, h, below, sy, words, 1, app->xw_btn, true, dpi);
            app->xw_btn_n = 1;
        }
    }
    if (dlgpage_end(&app->xw_page, app->renderer, w, h, page, app->xw_px, app->xw_py, dpi)) app->xw_dirty = true;
    if (!rubraview_pal_render_end(app->renderer)) app->xw_dirty = true;
    app->renderer = main_renderer;
}

/* ---- events ---- */

static void done_button(app_state_t *app, int i) {
    proven_u8str_view_t path = app_keep(app, cstr(app->xw_path));
    if (app->xw_btn_n == 3 && i == 0) { open_in_viewer(app, path); xw_close(app); return; }
    if (app->xw_btn_n == 3 && i == 1) {
        if (!rubraview_pal_shell_open_folder(path, false)) { rubraview_fmt(app->xw_line, sizeof app->xw_line, "{}", PROVEN_ARG(T("Explorer could not show the folder"))); app->xw_dirty = true; return; }
        xw_close(app);
        return;
    }
    xw_close(app);
}

static void password_key(app_state_t *app, rubraview_key_combo_t k) {
    if (key_is(k, "Enter")) { password_answer(app, true); return; }
    if (key_is(k, "Escape")) { password_answer(app, false); return; }
    if (key_is(k, "Backspace") && app->xw_pw_len > 0) {
        size_t n = app->xw_pw_len - 1;
        while (n > 0 && ((unsigned char)app->xw_pw[n] & 0xC0u) == 0x80u) n--;   /* a whole letter */
        secure_wipe(rubraview_mem_mut(app->xw_pw + n, app->xw_pw_len - n));
        app->xw_pw_len = n;
        app->xw_dirty = true;
    }
}

static void password_text(app_state_t *app, proven_u8str_view_t text) {
    char kept[256];
    bool dropped = false;
    size_t n = app->xw_pw_shown ? (text.size < sizeof kept ? text.size : sizeof kept - 1) : rubraview_password_keep_plain(text, kept, sizeof kept, &dropped);
    if (app->xw_pw_shown) proven_sys_mem_copy(kept, text.ptr, n);
    for (size_t i = 0; i < n; ++i) if ((unsigned char)kept[i] < 0x20u) { n = i; break; }   /* no control characters */
    if (app->xw_pw_len + n < sizeof app->xw_pw) {
        proven_sys_mem_copy(app->xw_pw + app->xw_pw_len, kept, n);
        app->xw_pw_len += n;
    }
    secure_wipe(rubraview_mem_mut(kept, sizeof kept));
    app->xw_composing_len = 0;
    app->xw_dirty = true;
}

size_t extractwin_pump(app_state_t *app) {
    size_t handled = 0;
    rubraview_window_event_t event;
    while (app->xw_open && rubraview_pal_window_poll_event(app->xw_window, &event)) {
        handled++;
        switch (event.kind) {
            case RUBRAVIEW_WINDOW_EVENT_CLOSE:
                if (app->xw_state == XW_PASSWORD) { password_answer(app, false); if (app->xw_open) xw_close(app); return handled; }
                if (archwork_busy(app) && archwork_windowed(app)) {   /* closed while it works: stopped, then gone */
                    app->xw_close_after = true;
                    (void)archwork_stop(app);
                    rubraview_pal_window_set_visible(app->xw_window, false);
                    return handled;
                }
                xw_close(app);
                return handled;
            case RUBRAVIEW_WINDOW_EVENT_RESIZE:
                rubraview_pal_render_resize(app->xw_renderer, event.resize.width, event.resize.height);
                app->xw_dirty = true;
                break;
            case RUBRAVIEW_WINDOW_EVENT_PAINT:
                app->xw_dirty = true;
                break;
            case RUBRAVIEW_WINDOW_EVENT_MOUSE_MOVE:
                app->xw_px = event.mouse.x;
                app->xw_py = event.mouse.y;
                (void)dlgpage_held(&app->xw_page, app->xw_px, app->xw_py);   /* RV-315 */
                app->xw_dirty = true;
                break;
            case RUBRAVIEW_WINDOW_EVENT_MOUSE_WHEEL:
                if (dlgpage_wheel(&app->xw_page, event.mouse.wheel_delta, rubraview_pal_window_dpi_scale(app->xw_window))) app->xw_dirty = true;
                break;
            case RUBRAVIEW_WINDOW_EVENT_MOUSE_UP:
                if (dlgpage_release(&app->xw_page)) app->xw_dirty = true;
                break;
            case RUBRAVIEW_WINDOW_EVENT_MOUSE_DOWN: {
                if (event.mouse.button != RUBRAVIEW_MOUSE_LEFT) break;
                double x = event.mouse.x, y = event.mouse.y;
                app->xw_dirty = true;
                if (dlgpage_press(&app->xw_page, x, y)) break;   /* RV-315: its bar */
                if (app->xw_state == XW_PASSWORD) {
                    if (pal_rect_has(app->xw_eye, x, y)) {
                        app->xw_pw_shown = !app->xw_pw_shown;
                        rubraview_pal_window_text_ime(app->xw_window, app->xw_pw_shown);
                    } else if (app->xw_btn_n == 2 && pal_rect_has(app->xw_btn[0], x, y)) {
                        password_answer(app, true);
                    } else if (app->xw_btn_n == 2 && pal_rect_has(app->xw_btn[1], x, y)) {
                        password_answer(app, false);
                    }
                    if (!app->xw_open) return handled;
                    break;
                }
                if (pal_rect_has(app->xw_stop, x, y) && archwork_busy(app)) { (void)archwork_stop(app); break; }
                if (pal_rect_has(app->xw_box, x, y) && app->xw_box.width > 0.0) { box_toggle(app); break; }
                if (app->xw_state == XW_DONE) {
                    for (int i = 0; i < app->xw_btn_n; ++i) if (pal_rect_has(app->xw_btn[i], x, y)) { done_button(app, i); return handled; }
                }
                break;
            }
            case RUBRAVIEW_WINDOW_EVENT_TEXT:
                if (app->xw_state == XW_PASSWORD) password_text(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)event.text.utf8, .size = event.text.length });
                break;
            case RUBRAVIEW_WINDOW_EVENT_COMPOSITION:
                if (app->xw_state == XW_PASSWORD && app->xw_pw_shown) {
                    size_t n = event.text.length < sizeof app->xw_composing ? event.text.length : sizeof app->xw_composing - 1;
                    proven_sys_mem_copy(app->xw_composing, event.text.utf8, n);
                    app->xw_composing_len = n;
                    app->xw_dirty = true;
                }
                break;
            case RUBRAVIEW_WINDOW_EVENT_KEY_DOWN: {
                rubraview_key_combo_t k = event.key.combo;
                if (app->xw_state == XW_PASSWORD) { password_key(app, k); if (!app->xw_open) return handled; break; }
                if (key_is(k, "Escape")) {
                    if (archwork_busy(app)) (void)archwork_stop(app);
                    else { xw_close(app); return handled; }
                } else if (key_is(k, "Enter") && app->xw_state == XW_DONE && app->xw_btn_n > 0) {
                    done_button(app, 0);
                    return handled;
                }
                app->xw_dirty = true;
                break;
            }
            default:
                break;
        }
    }
    return handled;
}
