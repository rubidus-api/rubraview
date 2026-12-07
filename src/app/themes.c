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

void theme_apply(app_state_t *app, bool chosen_now) {
    rubraview_scratch_t sc;
    proven_arena_t *sa = scratch_begin(app, &sc, THEME_MAX_FILE * 2 + (64u << 10));
    const char *why = NULL;
    rubraview_theme_t t;
    (void)theme_from(&app->settings, sa, &t, &why);
    scratch_end(app, &sc);
    g_theme = t;
    if (chosen_now && t.fonts) { fonts_take(app, &t); settings_write_if_changed(app, false); }
    if (why) { osd_say(app, cstr(why)); app_log(app, "theme", cstr(why)); }
    app->settings_dirty = true;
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
}

/* ---- Export and Import (R405.4) ---- */

static void export_chosen(app_state_t *app, void *ctx, bool accepted, const proven_u8str_view_t *paths, size_t n, uint32_t filter) {
    (void)ctx; (void)filter;
    if (!accepted || n == 0) return;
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
    proven_u8str_view_t path = paths[0];
    if (!rubraview_path_has_ext(path, ".rvtheme")) path = rubraview_path_with_ext(app->arena, path, ".rvtheme");
    proven_u8str_view_t stem = rubraview_path_stem(path);
    rubraview_fmt(t.name, sizeof t.name, "{}", PROVEN_ARG(stem));
    static char out[16384];
    size_t len = rubraview_theme_write(&t, out, sizeof out);
    bool ok = len > 0 && rubraview_pal_fs_write_file(path, rubraview_bytes_view(out, len));
    settings_say(app, ok ? T("the theme was written, its fonts with it") : T("the theme could not be written"));
    app_log(app, "theme", path);
    app->settings_dirty = true;
}

void theme_export(app_state_t *app) {
    const rubraview_file_filter_t FILTERS[] = { { T("Rubraview theme (*.rvtheme)"), "*.rvtheme" } };
    choose_opts_t o = { .mode = RUBRAVIEW_CHOOSE_SAVE, .title = T("Export this theme"), .name = cstr(g_theme.builtin_dark ? "Dark.rvtheme" : "My theme.rvtheme"),
                        .filters = FILTERS, .filter_count = 1, .over = app->settings_window ? rubraview_pal_window_native_handle(app->settings_window) : NULL };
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
                        .over = app->settings_window ? rubraview_pal_window_native_handle(app->settings_window) : NULL };
    (void)choose_ask(app, &o, import_chosen, NULL);
}
