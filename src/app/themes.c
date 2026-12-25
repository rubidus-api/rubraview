/*
 * RV-368 (R405, D-434; owner, 2026-12-03: "다크/라이트 테마와 배색 기능이 있어야 할 듯 합니다. 스킨 기능도요. 적어도 배색과
 * 글꼴 설정까지는 독립된 설정파일/패키지로 따로 주고받거나 관리할 수 있어야 할 듯 해요."): the theme in use. Settings ›
 * General › Theme: Dark (the drawing's own numbers), Light, System (Windows' apps light or dark), or a theme file
 * (`.rvtheme`, or a `.rvskin` package holding one). A theme brings its colours (core `theme`) and, when chosen, its
 * fonts (the General page's font rows). Export writes the theme in use with the fonts in use; Import copies one into
 * the `themes` folder beside the settings and uses it. A job's process reads the same settings (theme_load_for_job).
 */
#include "app.h"
#include "rubraview/theme.h"
#include "fulta/arc.h"

#define THEME_MAX_FILE (256u << 10)

static const char *const FONT_TEXT[] = { "ui_font", "font_titlebar", "font_menu", "font_name", "font_list", "font_buttons", "font_settings" };
static const char *const FONT_NUMBER[] = { "size_titlebar", "size_menu", "size_list", "size_buttons", "size_settings", "settings_spacing" };

typedef struct { uint8_t *buf; size_t at, cap; } skin_sink_t;
static fulta_arc_err_t skin_write(void *ctx, const void *data, size_t n) {
    skin_sink_t *s = (skin_sink_t *)ctx;
    if (n > s->cap - s->at) return FULTA_ARC_ERR_IO;   /* past the theme's size: refused */
    proven_sys_mem_copy(s->buf + s->at, data, n);
    s->at += n;
    return FULTA_ARC_OK;
}

/* A theme file's text: a `.rvtheme` read whole, or (R405.6) a `.rvskin` package's `theme.rvtheme`, read through
   FultaArc; nothing else in the package is read, and nothing in it is run. */
static proven_u8str_view_t theme_text(proven_arena_t *arena, proven_u8str_view_t path) {
    if (!rubraview_path_has_ext(path, ".rvskin")) return rubraview_pal_fs_read_file(arena, path, THEME_MAX_FILE);
    char p[2048];
    if (path.size >= sizeof p) return PROVEN_LIT("");
    proven_sys_mem_copy(p, path.ptr, path.size);
    p[path.size] = '\0';
    fulta_arc_t *arc = NULL;
    if (fulta_arc_open_file(p, NULL, &arc) != FULTA_ARC_OK) return PROVEN_LIT("");
    proven_u8str_view_t text = PROVEN_LIT("");
    for (size_t i = 0; i < fulta_arc_count(arc); ++i) {
        const fulta_arc_entry_t *e = fulta_arc_entry(arc, i);
        if (!e || !e->name || (e->flags & FULTA_ARC_ENTRY_DIR) || e->size > THEME_MAX_FILE) continue;
        if (rubraview_cstr_cmp(e->name, "theme.rvtheme") != 0) continue;
        proven_result_mem_mut_t res = proven_arena_alloc(arena, (size_t)e->size + 1);
        if (!proven_is_ok(res.err)) break;
        skin_sink_t s = { .buf = (uint8_t *)res.value.ptr, .at = 0, .cap = (size_t)e->size };
        fulta_arc_sink_t sink = { .ctx = &s, .write = skin_write };
        if (fulta_arc_extract(arc, i, &sink) == FULTA_ARC_OK) text = rubraview_bytes_view(s.buf, s.at);
        break;
    }
    fulta_arc_close(arc);
    return text;
}

/* The theme the settings name, into `out`: false (Dark kept) when its file does not read, `why` said. */
static bool theme_from(rubraview_settings_t *st, proven_arena_t *arena, rubraview_theme_t *out, const char **why) {
    int c = (int)lround(rubraview_settings_get(st, PROVEN_LIT("general"), PROVEN_LIT("theme")));
    *why = NULL;
    if (c == 1) { rubraview_theme_builtin(out, true); return true; }
    if (c == 2) { rubraview_theme_builtin(out, rubraview_pal_system_light()); return true; }
    rubraview_theme_builtin(out, false);
    if (c != 3) return true;
    proven_u8str_view_t path = rubraview_pal_fs_expand_env(arena, rubraview_settings_get_text(st, PROVEN_LIT("general"), PROVEN_LIT("theme_file")));
    if (path.size == 0) { *why = T("no theme file is chosen: Dark it is"); return false; }
    proven_u8str_view_t text = theme_text(arena, path);
    if (text.size == 0) { *why = T("the theme file could not be read: Dark it is"); return false; }
    rubraview_theme_t t;
    rubraview_theme_builtin(&t, false);
    rubraview_theme_result_t r = rubraview_theme_parse(text, &t);
    if (r != RUBRAVIEW_THEME_OK) {
        *why = r == RUBRAVIEW_THEME_BAD_COLOUR ? T("the theme file has a colour that is not #RRGGBB: Dark it is") : T("that file is not a theme: Dark it is");
        return false;
    }
    *out = t;
    return true;
}

/* Its fonts into the General page's rows (only when a theme is chosen, not at every start). */
static void fonts_take(app_state_t *app, const rubraview_theme_t *t) {
    for (size_t i = 0; i < t->fonts; ++i) {
        proven_u8str_view_t key = cstr(t->font_key[i]), value = app_keep(app, cstr(t->font_value[i]));   /* the settings keep views: copied */
        for (size_t k = 0; k < sizeof FONT_TEXT / sizeof *FONT_TEXT; ++k)
            if (proven_u8str_view_eq(key, cstr(FONT_TEXT[k]))) rubraview_settings_set_text(&app->settings, PROVEN_LIT("general"), key, value);
        for (size_t k = 0; k < sizeof FONT_NUMBER / sizeof *FONT_NUMBER; ++k) {
            if (!proven_u8str_view_eq(key, cstr(FONT_NUMBER[k]))) continue;
            int64_t v = 0;
            bool digits = value.size > 0 && value.size < 6;
            for (size_t d = 0; d < value.size && digits; ++d) {
                if (value.ptr[d] < '0' || value.ptr[d] > '9') digits = false;
                else v = rubraview_digit_append(v, (char)value.ptr[d]);
            }
            if (digits) rubraview_settings_set(&app->settings, PROVEN_LIT("general"), key, (double)v);   /* clamped by the settings */
        }
    }
}

/* ---- R405.12: a skin's icon pictures ---- */

void skin_icons_free(app_state_t *app) {
    for (size_t i = 0; i < app->skin_icon_count; ++i) rubraview_free(app->skin_icons[i].bytes);
    rubraview_free(app->skin_icons);
    app->skin_icons = NULL;
    app->skin_icon_count = 0;
}

static void skin_left(app_state_t *app, const char *entry) {
    char line[512];
    rubraview_fmt(line, sizeof line, T("a skin's icon was left (a PNG of 2 MB at most, 32 MB in all): {}"), PROVEN_ARG(entry));
    app_log(app, "theme", cstr(line));
}

/* The chosen skin's `icons/` read through FultaArc within their limits; anything else in it is not read, and no
   picture is decoded until a button draws it. */
static void skin_icons_load(app_state_t *app, bool read) {
    skin_icons_free(app);
    app->skin_gen++;
    if (app->renderer) rubraview_pal_render_forget_pictures(app->renderer);
    if (!read || (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("theme"))) != 3) return;
    rubraview_scratch_t sc;
    proven_arena_t *sa = scratch_begin(app, &sc, 8u << 10);
    proven_u8str_view_t path = rubraview_pal_fs_expand_env(sa, rubraview_settings_get_text(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("theme_file")));
    char p[2048];
    bool skin = rubraview_path_has_ext(path, ".rvskin") && path.size < sizeof p;
    if (skin) { proven_sys_mem_copy(p, path.ptr, path.size); p[path.size] = '\0'; }
    scratch_end(app, &sc);
    fulta_arc_t *arc = NULL;
    if (!skin || fulta_arc_open_file(p, NULL, &arc) != FULTA_ARC_OK) return;
    app->skin_icons = (struct skin_icon *)rubraview_alloc_zero(RUBRAVIEW_SKIN_ICONS_MAX, sizeof *app->skin_icons);
    size_t total = 0;
    for (size_t i = 0; app->skin_icons && i < fulta_arc_count(arc); ++i) {
        const fulta_arc_entry_t *e = fulta_arc_entry(arc, i);
        struct skin_icon *ic = &app->skin_icons[app->skin_icon_count];
        if (!e || !e->name || (e->flags & FULTA_ARC_ENTRY_DIR) || !rubraview_skin_icon_entry(cstr(e->name), ic->name, &ic->px)) continue;
        if (app->skin_icon_count >= RUBRAVIEW_SKIN_ICONS_MAX || e->size > RUBRAVIEW_SKIN_ICON_BYTES || total + e->size > RUBRAVIEW_SKIN_ICONS_BYTES) { skin_left(app, e->name); continue; }
        uint8_t *buf = (uint8_t *)rubraview_alloc((size_t)e->size + 1);
        skin_sink_t sk = { .buf = buf, .at = 0, .cap = (size_t)e->size };
        fulta_arc_sink_t sink = { .ctx = &sk, .write = skin_write };
        if (!buf || fulta_arc_extract(arc, i, &sink) != FULTA_ARC_OK || !rubraview_skin_icon_is_png((proven_mem_view_t){ buf, sk.at })) {
            rubraview_free(buf);
            skin_left(app, e->name);
            continue;
        }
        ic->bytes = buf;
        ic->size = sk.at;
        total += sk.at;
        app->skin_icon_count++;
    }
    fulta_arc_close(arc);
}

bool skin_icon_draw(app_state_t *app, rubraview_renderer_t *r, proven_u8str_view_t name, rubraview_pal_rect_t rect, double size, uint32_t argb) {
    if (!app->skin_icon_count || !r || !rubraview_skin_icon_named(name)) return false;
    size_t at[4];
    int px[4];
    size_t n = 0;
    for (size_t i = 0; i < app->skin_icon_count && n < 4; ++i) {
        const struct skin_icon *ic = &app->skin_icons[i];
        if (!ic->bad && proven_u8str_view_eq(name, cstr(ic->name))) { at[n] = i; px[n] = ic->px; n++; }
    }
    int k = rubraview_skin_icon_pick(px, n, size);
    if (k < 0) return false;
    struct skin_icon *ic = &app->skin_icons[at[k]];
    uint64_t key = ((uint64_t)app->skin_gen << 32) | at[k];
    if (rubraview_pal_render_draw_picture(r, key, (proven_mem_view_t){ ic->bytes, ic->size }, rect, size, (double)(argb >> 24) / 255.0)) return true;
    ic->bad = true;   /* said once; its glyph from now on */
    char line[256];
    rubraview_fmt(line, sizeof line, T("a skin's icon could not be read, its sign is drawn: {}"), PROVEN_ARG(ic->name));
    app_log(app, "theme", cstr(line));
    return false;
}

void theme_apply(app_state_t *app, bool chosen_now) {
    rubraview_scratch_t sc;
    proven_arena_t *sa = scratch_begin(app, &sc, THEME_MAX_FILE * 2 + (64u << 10));
    const char *why = NULL;
    rubraview_theme_t t;
    (void)theme_from(&app->settings, sa, &t, &why);
    scratch_end(app, &sc);
    g_theme = t;
    rubraview_pal_windows_dark_frames(!t.light);   /* RV-375 */
    skin_icons_load(app, why == NULL);   /* R405.12: a skin refused brings no icons either */
    if (chosen_now && t.fonts) { fonts_take(app, &t); settings_write_if_changed(app, false); }
    if (why) { osd_say(app, cstr(why)); app_log(app, "theme", cstr(why)); }
    app->settings_win.dirty = app->keys_win.dirty = true;   /* R433: both windows of the settings view */
}

/* RV-368: a job's process, which has no settings window: the same choice read from the settings file. */
void theme_load_for_job(proven_arena_t *arena, proven_u8str_view_t settings_dir) {
    if (settings_dir.size == 0) return;
    proven_u8str_view_t path = rubraview_path_join(arena, settings_dir, PROVEN_LIT("settings.ini"));
    proven_u8str_view_t text = rubraview_pal_fs_read_file(arena, path, 4u << 20);
    if (text.size == 0) return;
    rubraview_settings_t st = rubraview_settings_load(arena, text);
    const char *why = NULL;
    rubraview_theme_t t;
    if (theme_from(&st, arena, &t, &why)) g_theme = t;
    rubraview_pal_windows_dark_frames(!g_theme.light);   /* RV-375 */
}

/* ---- Export and Import (R405.4) ---- */

/* The theme in use with the fonts in use: what Export and Duplicate write. */
static void theme_in_use(app_state_t *app, rubraview_theme_t *out) {
    rubraview_theme_t t = g_theme;
    if (t.builtin_dark) rubraview_theme_builtin(&t, false);
    t.builtin_dark = false;
    t.fonts = 0;
    for (size_t k = 0; k < sizeof FONT_TEXT / sizeof *FONT_TEXT && t.fonts < RUBRAVIEW_THEME_FONTS; ++k) {
        proven_u8str_view_t v = rubraview_settings_get_text(&app->settings, PROVEN_LIT("general"), cstr(FONT_TEXT[k]));
        rubraview_fmt(t.font_key[t.fonts], sizeof t.font_key[0], "{}", PROVEN_ARG(FONT_TEXT[k]));
        rubraview_fmt(t.font_value[t.fonts], sizeof t.font_value[0], "{}", PROVEN_ARG(v));
        t.fonts++;
    }
    for (size_t k = 0; k < sizeof FONT_NUMBER / sizeof *FONT_NUMBER && t.fonts < RUBRAVIEW_THEME_FONTS; ++k) {
        double v = rubraview_settings_get(&app->settings, PROVEN_LIT("general"), cstr(FONT_NUMBER[k]));
        rubraview_fmt(t.font_key[t.fonts], sizeof t.font_key[0], "{}", PROVEN_ARG(FONT_NUMBER[k]));
        rubraview_fmt(t.font_value[t.fonts], sizeof t.font_value[0], "{}", PROVEN_ARG((int64_t)lround(v)));
        t.fonts++;
    }
    *out = t;
}

/* `t` written to `path` (a `.rvtheme`), named by the file. */
static bool theme_write_to(const rubraview_theme_t *from, proven_u8str_view_t path) {
    rubraview_theme_t t = *from;
    rubraview_fmt(t.name, sizeof t.name, "{}", PROVEN_ARG(rubraview_path_stem(path)));
    static char out[16384];
    size_t len = rubraview_theme_write(&t, out, sizeof out);
    return len > 0 && rubraview_pal_fs_write_file_atomic(path, rubraview_bytes_view(out, len));
}

static proven_u8str_view_t as_theme_file(app_state_t *app, proven_u8str_view_t path) {
    return rubraview_path_has_ext(path, ".rvtheme") ? path : rubraview_path_with_ext(app->arena, path, ".rvtheme");
}

static void export_chosen(app_state_t *app, void *ctx, bool accepted, const proven_u8str_view_t *paths, size_t n, uint32_t filter) {
    (void)ctx; (void)filter;
    if (!accepted || n == 0) return;
    rubraview_theme_t t;
    theme_in_use(app, &t);
    proven_u8str_view_t path = as_theme_file(app, paths[0]);
    bool ok = theme_write_to(&t, path);
    settings_say(app, ok ? T("the theme was written, its fonts with it") : T("the theme could not be written"));
    app_log(app, "theme", path);
    app->settings_win.dirty = app->keys_win.dirty = true;   /* R433: both windows of the settings view */
}

void theme_export(app_state_t *app) {
    const rubraview_file_filter_t FILTERS[] = { { T("Rubraview theme (*.rvtheme)"), "*.rvtheme" } };
    choose_opts_t o = { .mode = RUBRAVIEW_CHOOSE_SAVE, .title = T("Export this theme"), .name = cstr(g_theme.builtin_dark ? "Dark.rvtheme" : "My theme.rvtheme"),
                        .filters = FILTERS, .filter_count = 1, .over = app->sw->window ? rubraview_pal_window_native_handle(app->sw->window) : NULL };
    (void)choose_ask(app, &o, export_chosen, NULL);
}

static void import_chosen(app_state_t *app, void *ctx, bool accepted, const proven_u8str_view_t *paths, size_t n, uint32_t filter) {
    (void)ctx; (void)filter;
    if (!accepted || n == 0) return;
    proven_u8str_view_t from = paths[0];
    rubraview_scratch_t sc;
    proven_arena_t *sa = scratch_begin(app, &sc, THEME_MAX_FILE * 2 + (64u << 10));
    proven_u8str_view_t text = theme_text(sa, from);
    rubraview_theme_t t;
    rubraview_theme_builtin(&t, false);
    bool reads = text.size > 0 && rubraview_theme_parse(text, &t) == RUBRAVIEW_THEME_OK;
    scratch_end(app, &sc);
    if (!reads) { settings_say(app, T("that file is not a theme; nothing was changed")); return; }
    proven_u8str_view_t dir = rubraview_path_join(app->arena, rubraview_path_dirname(app->settings_path), PROVEN_LIT("themes"));
    proven_u8str_view_t to = rubraview_path_join(app->arena, dir, rubraview_path_basename(from));
    bool same = rubraview_path_same(from, to);
    if (!same && rubraview_pal_fs_exists(to)) (void)rubraview_pal_fs_recycle(to);   /* an older one of that name: to the Recycle Bin */
    bool copied = (rubraview_pal_fs_exists(dir) || rubraview_pal_fs_make_dirs(dir)) && (same || rubraview_pal_fs_copy(from, to));
    proven_u8str_view_t use = app_keep(app, copied ? to : from);
    rubraview_settings_set_text(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("theme_file"), use);
    rubraview_settings_set(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("theme"), 3.0);
    settings_write_if_changed(app, false);
    theme_apply(app, true);
    settings_say(app, copied ? T("the theme was imported and is in use") : T("the theme is in use from where it is (it could not be copied)"));
}

void theme_import(app_state_t *app) {
    const rubraview_file_filter_t FILTERS[] = { { T("Rubraview theme or skin (*.rvtheme, *.rvskin)"), "*.rvtheme;*.rvskin" } };
    choose_opts_t o = { .mode = RUBRAVIEW_CHOOSE_FILE, .title = T("Import a theme"), .filters = FILTERS, .filter_count = 1,
                        .over = app->sw->window ? rubraview_pal_window_native_handle(app->sw->window) : NULL };
    (void)choose_ask(app, &o, import_chosen, NULL);
}

/* ---- Duplicate, Rename, Delete of the user's themes (RV-375, R405.10) ---- */

static proven_u8str_view_t themes_dir(app_state_t *app) {
    return rubraview_path_join(app->arena, rubraview_path_dirname(app->settings_path), PROVEN_LIT("themes"));
}

/* The theme file in use when it is one of the user's (in the `themes` folder); "" when the theme is built in or a
   file elsewhere. */
static proven_u8str_view_t own_theme_file(app_state_t *app) {
    if (lround(rubraview_settings_get(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("theme"))) != 3) return PROVEN_LIT("");
    proven_u8str_view_t file = rubraview_pal_fs_expand_env(app->arena, rubraview_settings_get_text(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("theme_file")));
    if (file.size == 0 || !rubraview_path_same(rubraview_path_dirname(file), themes_dir(app)) || !rubraview_pal_fs_exists(file)) return PROVEN_LIT("");
    return file;
}

static void theme_choose_file(app_state_t *app, proven_u8str_view_t path) {
    rubraview_settings_set_text(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("theme_file"), app_keep(app, path));
    rubraview_settings_set(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("theme"), 3.0);
    settings_write_if_changed(app, false);
    theme_apply(app, false);
}

static void duplicate_chosen(app_state_t *app, void *ctx, bool accepted, const proven_u8str_view_t *paths, size_t n, uint32_t filter) {
    (void)ctx; (void)filter;
    if (!accepted || n == 0) return;
    rubraview_theme_t t;
    theme_in_use(app, &t);
    proven_u8str_view_t path = as_theme_file(app, paths[0]);
    if (!theme_write_to(&t, path)) { settings_say(app, T("the theme could not be written")); return; }
    theme_choose_file(app, path);
    settings_say(app, T("the copy is the theme in use; its colours can be changed below"));
    app_log(app, "theme", path);
}

void theme_duplicate(app_state_t *app) {
    proven_u8str_view_t dir = themes_dir(app);
    if (!rubraview_pal_fs_exists(dir)) (void)rubraview_pal_fs_make_dirs(dir);
    char name[RUBRAVIEW_THEME_NAME + 32];
    rubraview_fmt(name, sizeof name, T("{} copy.rvtheme"), PROVEN_ARG(g_theme.name));
    const rubraview_file_filter_t FILTERS[] = { { T("Rubraview theme (*.rvtheme)"), "*.rvtheme" } };
    choose_opts_t o = { .mode = RUBRAVIEW_CHOOSE_SAVE, .title = T("Duplicate this theme"), .start_dir = dir, .name = app_keep(app, cstr(name)),
                        .filters = FILTERS, .filter_count = 1, .over = app->sw->window ? rubraview_pal_window_native_handle(app->sw->window) : NULL };
    (void)choose_ask(app, &o, duplicate_chosen, NULL);
}

static void rename_chosen(app_state_t *app, void *ctx, bool accepted, const proven_u8str_view_t *paths, size_t n, uint32_t filter) {
    (void)ctx; (void)filter;
    if (!accepted || n == 0) return;
    proven_u8str_view_t from = own_theme_file(app);
    if (from.size == 0) return;
    bool skin = rubraview_path_has_ext(from, ".rvskin");
    proven_u8str_view_t to = rubraview_path_has_ext(paths[0], skin ? ".rvskin" : ".rvtheme") ? paths[0]
                           : rubraview_path_with_ext(app->arena, paths[0], skin ? ".rvskin" : ".rvtheme");
    to = rubraview_path_join(app->arena, themes_dir(app), rubraview_path_basename(to));   /* kept among the user's themes */
    if (rubraview_path_same(from, to)) return;
    if (rubraview_pal_fs_exists(to)) { settings_say(app, T("a theme of that name is there already; nothing was changed")); return; }
    if (!rubraview_pal_fs_move(from, to)) { settings_say(app, T("the theme could not be renamed")); return; }
    if (!skin) {   /* the name inside the file follows the file's */
        rubraview_scratch_t sc;
        proven_arena_t *sa = scratch_begin(app, &sc, THEME_MAX_FILE * 2 + (64u << 10));
        rubraview_theme_t t;
        rubraview_theme_builtin(&t, false);
        proven_u8str_view_t text = rubraview_pal_fs_read_file(sa, to, THEME_MAX_FILE);
        if (text.size > 0 && rubraview_theme_parse(text, &t) == RUBRAVIEW_THEME_OK) (void)theme_write_to(&t, to);
        scratch_end(app, &sc);
    }
    theme_choose_file(app, to);
    settings_say(app, T("the theme was renamed"));
    app_log(app, "theme", to);
}

void theme_rename(app_state_t *app) {
    proven_u8str_view_t file = own_theme_file(app);
    if (file.size == 0) { settings_say(app, T("only a theme of your own (in the themes folder) can be renamed")); return; }
    bool skin = rubraview_path_has_ext(file, ".rvskin");
    const rubraview_file_filter_t FILTERS[] = { { skin ? T("Rubraview skin (*.rvskin)") : T("Rubraview theme (*.rvtheme)"), skin ? "*.rvskin" : "*.rvtheme" } };
    choose_opts_t o = { .mode = RUBRAVIEW_CHOOSE_SAVE, .title = T("Rename this theme"), .start_dir = themes_dir(app), .name = rubraview_path_basename(file),
                        .filters = FILTERS, .filter_count = 1, .over = app->sw->window ? rubraview_pal_window_native_handle(app->sw->window) : NULL };
    (void)choose_ask(app, &o, rename_chosen, NULL);
}

void theme_delete(app_state_t *app) {
    proven_u8str_view_t file = own_theme_file(app);
    if (file.size == 0) { settings_say(app, T("only a theme of your own (in the themes folder) can be deleted")); return; }
    if (!rubraview_pal_fs_recycle(file)) { settings_say(app, T("the theme could not be deleted")); return; }
    app_log(app, "theme", file);
    rubraview_settings_set_text(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("theme_file"), PROVEN_LIT(""));
    rubraview_settings_set(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("theme"), 0.0);
    settings_write_if_changed(app, false);
    theme_apply(app, false);
    settings_say(app, T("the theme went to the Recycle Bin; Dark is in use"));
}

/* ---- The roles page (RV-375, R405.11) ---- */

/* The theme in use as a `.rvtheme` of the user's own, made first when it is not one (a built-in theme, a skin or a
   file elsewhere is copied into `themes`, named "<name> copy", and chosen): its path, or "" when it cannot be. */
static proven_u8str_view_t own_writable_theme(app_state_t *app) {
    proven_u8str_view_t file = own_theme_file(app);
    if (file.size > 0 && rubraview_path_has_ext(file, ".rvtheme")) return file;
    proven_u8str_view_t dir = themes_dir(app);
    if (!rubraview_pal_fs_exists(dir) && !rubraview_pal_fs_make_dirs(dir)) return PROVEN_LIT("");
    proven_u8str_view_t path = PROVEN_LIT("");
    for (int i = 1; i < 100; ++i) {
        char name[RUBRAVIEW_THEME_NAME + 40];
        if (i == 1) rubraview_fmt(name, sizeof name, T("{} copy.rvtheme"), PROVEN_ARG(g_theme.name));
        else rubraview_fmt(name, sizeof name, T("{} copy {}.rvtheme"), PROVEN_ARG(g_theme.name), PROVEN_ARG(i));
        path = rubraview_path_join(app->arena, dir, cstr(name));
        if (!rubraview_pal_fs_exists(path)) break;
    }
    rubraview_theme_t t;
    theme_in_use(app, &t);
    if (!theme_write_to(&t, path)) return PROVEN_LIT("");
    theme_choose_file(app, path);
    settings_say(app, T("the theme was copied into your themes, to be changed"));
    return path;
}

/* Role `role`'s colour in the theme in use set to `rgb` (`reset`: its base's), written to the user's theme file and
   drawn at once. */
static void theme_role_put(app_state_t *app, int role, uint32_t rgb, bool reset) {
    proven_u8str_view_t file = own_writable_theme(app);
    if (file.size == 0) { settings_say(app, T("the theme could not be written")); return; }
    rubraview_scratch_t sc;
    proven_arena_t *sa = scratch_begin(app, &sc, THEME_MAX_FILE * 2 + (64u << 10));
    rubraview_theme_t t;
    rubraview_theme_builtin(&t, false);
    proven_u8str_view_t text = rubraview_pal_fs_read_file(sa, file, THEME_MAX_FILE);
    bool ok = text.size > 0 && rubraview_theme_parse(text, &t) == RUBRAVIEW_THEME_OK;
    scratch_end(app, &sc);
    if (!ok) { settings_say(app, T("that file is not a theme; nothing was changed")); return; }
    if (reset) {
        rubraview_theme_t base;
        rubraview_theme_builtin(&base, t.light);
        rgb = base.rgb[role];
    }
    t.rgb[role] = rgb & 0x00FFFFFFu;
    if (!theme_write_to(&t, file)) { settings_say(app, T("the theme could not be written")); return; }
    theme_apply(app, false);
}

size_t theme_roles_row(app_state_t *app, size_t index, char *buffer, size_t capacity) {
    (void)app;
    int w = 0;
    if (index == 0) w = rubraview_fmt(buffer, capacity, "{}", PROVEN_ARG(T("Role  colour  (Enter or a click: Windows' colour box; Delete: the base's colour)")));
    else if (index <= RUBRAVIEW_ROLE_COUNT) {
        rubraview_theme_t t = g_theme;
        if (t.builtin_dark) rubraview_theme_builtin(&t, false);
        uint32_t c = t.rgb[index - 1];
        static const char HEX[] = "0123456789ABCDEF";
        char hex[8] = { '#', HEX[(c >> 20) & 15], HEX[(c >> 16) & 15], HEX[(c >> 12) & 15], HEX[(c >> 8) & 15], HEX[(c >> 4) & 15], HEX[c & 15], 0 };
        const char *name = rubraview_theme_role_name((rubraview_theme_role_t)(index - 1));
        size_t pad = 18 - (proven_cstr_len(name) < 18 ? proven_cstr_len(name) : 17);
        w = rubraview_fmt(buffer, capacity, "{}{}{}", PROVEN_ARG(name), PROVEN_ARG(rubraview_bytes_view("                  ", (int)pad)), PROVEN_ARG(hex));
    }
    return w > 0 ? (size_t)w < capacity ? (size_t)w : capacity - 1 : 0;
}

uint32_t theme_role_rgb(int role) {
    rubraview_theme_t t = g_theme;
    if (t.builtin_dark) rubraview_theme_builtin(&t, false);
    return role >= 0 && role < RUBRAVIEW_ROLE_COUNT ? t.rgb[role] : 0;
}

void theme_role_edit(app_state_t *app, int role, bool reset) {
    if (role < 0 || role >= RUBRAVIEW_ROLE_COUNT) return;
    if (reset) { theme_role_put(app, role, 0, true); return; }
    uint32_t rgb = theme_role_rgb(role), custom[2];
    size_t n = 0;
    if (app->cpick.held) custom[n++] = app->cpick.rgb & 0x00FFFFFFu;   /* the colour picker's last colour, first among the box's own */
    char clip[32];
    size_t len = rubraview_pal_clipboard_get_text(app->sw->window, clip, sizeof clip);
    uint32_t pasted = 0;
    if (len > 0 && rubraview_theme_parse_rgb(rubraview_bytes_view(clip, (int)len), &pasted)) custom[n++] = pasted;   /* a #RRGGBB copied */
    if (!rubraview_pal_choose_colour(app->sw->window ? rubraview_pal_window_native_handle(app->sw->window) : NULL, &rgb, custom, n)) return;
    theme_role_put(app, role, rgb, false);
}
