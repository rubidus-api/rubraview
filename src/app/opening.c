/*
 * Reading history and the window's layout kept, recent files, and opening: a source closed, an archive's names
 * read again, a RAR's password, what a folder lists, a playlist, a path, the next folder or archive
 * (§3.17, RV-106; RV-163, D-197: moved from main.c as it was).
 */
#include "app.h"

/* ---- reading history (§3.17) ---- */

void history_load(app_state_t *app) {
    /* The settings are read first: they decide portable mode, and the
       reader's settings apply from the first frame rather than from the
       first time the settings window is opened. */
    settings_read_file(app);

    proven_u8str_view_t appdata = PROVEN_LIT(".");
#ifdef _WIN32
    char appdata_utf8[1024];
    DWORD written = GetEnvironmentVariableA("APPDATA", appdata_utf8, (DWORD)sizeof(appdata_utf8));
    if (written > 0 && written < sizeof(appdata_utf8)) {
        appdata = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)appdata_utf8, .size = written };
    }
#endif
    app->history_path = rubraview_config_path(app->arena, app->config_mode,
                                              app->config_beside, appdata, PROVEN_LIT("history.ini"));
    app->layout_path = rubraview_config_path(app->arena, app->config_mode,
                                             app->config_beside, appdata, PROVEN_LIT("layout.ini"));
    proven_u8str_view_t text = rubraview_pal_fs_read_file(app->arena, app->history_path, 1024u * 1024u);
    app->history = rubraview_history_parse(app->arena, text);
    for (size_t i = 0; i < app->history.count; ++i)
        app->history.entries[i].path = rubraview_path_normalize_win(app->arena, app->history.entries[i].path);
    app->recent_path = rubraview_config_path(app->arena, app->config_mode,
                                             app->config_beside, appdata, PROVEN_LIT("recent.ini"));
    app->recent = rubraview_recent_parse(app->arena, rubraview_pal_fs_read_file(app->arena, app->recent_path, 256u * 1024u));
    for (size_t i = 0; i < app->recent.list.count; ++i)
        app->recent.list.entries[i].path = rubraview_path_normalize_win(app->arena, app->recent.list.entries[i].path);

    /* D-43: the picker's favourites, beside the history. */
    app->favorites_path = rubraview_config_path(app->arena, app->config_mode,
                                                app->config_beside, appdata, PROVEN_LIT("favorites.ini"));
    app->favorites = rubraview_favorites_parse(app->arena,
                                               rubraview_pal_fs_read_file(app->arena, app->favorites_path, 64u * 1024u));
    for (size_t i = 0; i < app->favorites.count; ++i)
        app->favorites.paths[i] = rubraview_path_normalize_win(app->arena, app->favorites.paths[i]);
}

/* §3.6: "Positions persisted across sessions". The two floating boxes
   are not settings the reader edits in a dialog — they are where the
   hands left them — so they live in their own small file beside the
   reading history, under the same portable-or-AppData rule. */
static double ini_number(const rubraview_ini_doc_t *doc, proven_u8str_view_t section, proven_u8str_view_t key, double fallback) {
    const proven_u8str_view_t *text = rubraview_ini_get(doc, section, key);
    double value = 0.0;
    return (text && rubraview_parse_double_prefix(*text, &value, NULL)) ? value : fallback;
}

/* A place kept as text (a folder), not a setting either. */
static const proven_u8str_view_t *ini_text(const rubraview_ini_doc_t *doc, proven_u8str_view_t section, proven_u8str_view_t key) {
    return rubraview_ini_get(doc, section, key);
}

/* A box saved on a larger screen, or left near the edge of a window that
   then shrank, must not be out of reach: each anchor stays inside the
   window with room to grab it. A toolbox that is its own window is not
   in this window at all. */
static void boxes_keep_in_reach(app_state_t *app) {
    int32_t win_w = 0, win_h = 0;
    rubraview_pal_window_get_size(app->window, &win_w, &win_h);
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    /* the room an anchor takes, as toolbox_dock leaves it */
    double max_x = (double)win_w - 88.0 * dpi, max_y = (double)win_h - 48.0 * dpi;
    rubraview_box_t *boxes[] = { &app->toolbox, &app->menubox };
    for (size_t i = 0; i < 2; ++i) {
        rubraview_box_t *box = boxes[i];
        if (box->state == RUBRAVIEW_BOX_DETACHED) continue;
        if (box->anchor_x < 0.0) box->anchor_x = 0.0;
        if (box->anchor_y < 0.0) box->anchor_y = 0.0;
        if (max_x > 0.0 && box->anchor_x > max_x) box->anchor_x = max_x;
        if (max_y > 0.0 && box->anchor_y > max_y) box->anchor_y = max_y;
    }
}

/* Owner, 2026-10-11: the two boxes are always inside the window, and a
   window of another size keeps each the same part of the way across. An
   anchor that is not where this put it was moved — dragged, docked, sent
   home — and its new place is taken, brought inside. A toolbox that is a
   window of its own, or is being dragged (past the edge is how it becomes
   one), is left alone. */
void boxes_place(app_state_t *app) {
    int32_t win_w = 0, win_h = 0;
    rubraview_pal_window_get_size(app->window, &win_w, &win_h);
    if (win_w <= 0 || win_h <= 0) return;
    double dpi = rubraview_pal_window_dpi_scale(app->window);
    rubraview_tile_metrics_t metrics = tile_metrics(dpi);
    double margin = 8.0 * dpi;
    rubraview_box_t *boxes[2] = { &app->toolbox, &app->menubox };
    for (int i = 0; i < 2; ++i) {
        rubraview_box_t *box = boxes[i];
        if (box->state == RUBRAVIEW_BOX_DETACHED || app->box_drag == box || box->headless) continue;
        /* RV-236: while the wheel over F sizes it, F's centre stays under the pointer even past the edge; after, it is
           brought inside as a box let go is */
        if (i == 0 && rubraview_pal_time_now_seconds() < app->widget_wheel_until) continue;
        rubraview_rect_t anchor = rubraview_box_anchor_rect(box, &metrics);
        if (!app->box_share_known[i] || box->anchor_x != app->box_put[i][0] || box->anchor_y != app->box_put[i][1]) {
            app->box_share[i][0] = rubraview_box_share_of(box->anchor_x, (double)win_w, anchor.width, margin);
            app->box_share[i][1] = rubraview_box_share_of(box->anchor_y, (double)win_h, anchor.height, margin);
            app->box_share_known[i] = true;
        }
        box->anchor_x = app->box_put[i][0] = floor(rubraview_box_share_place(app->box_share[i][0], (double)win_w, anchor.width, margin) + 0.5);
        box->anchor_y = app->box_put[i][1] = floor(rubraview_box_share_place(app->box_share[i][1], (double)win_h, anchor.height, margin) + 0.5);
    }
}

void layout_load(app_state_t *app) {
    if (app->layout_path.size == 0) return;
    proven_u8str_view_t text = rubraview_pal_fs_read_file(app->arena, app->layout_path, 8u * 1024u);
    if (text.size == 0) return;
    rubraview_ini_doc_t doc = rubraview_ini_parse(app->arena, text);

    struct { rubraview_box_t *box; const char *x_key, *y_key; } BOXES[] = {
        { &app->toolbox, "toolbox_x", "toolbox_y" },
        { &app->menubox, "menubox_x", "menubox_y" },
    };
    for (size_t i = 0; i < sizeof(BOXES) / sizeof(BOXES[0]); ++i) {
        BOXES[i].box->anchor_x = ini_number(&doc, PROVEN_LIT("boxes"), cstr(BOXES[i].x_key), BOXES[i].box->anchor_x);
        BOXES[i].box->anchor_y = ini_number(&doc, PROVEN_LIT("boxes"), cstr(BOXES[i].y_key), BOXES[i].box->anchor_y);
    }
    boxes_keep_in_reach(app);
    /* Since 0.0.48 the places are shares of the window; a file from before has pixels, which are taken once. */
    static const char *const SHARE_KEYS[2][2] = { { "toolbox_share_x", "toolbox_share_y" }, { "menubox_share_x", "menubox_share_y" } };
    for (int i = 0; i < 2; ++i) {
        double sx = ini_number(&doc, PROVEN_LIT("boxes"), cstr(SHARE_KEYS[i][0]), -1.0), sy = ini_number(&doc, PROVEN_LIT("boxes"), cstr(SHARE_KEYS[i][1]), -1.0);
        if (sx >= 0.0 && sx <= 1.0 && sy >= 0.0 && sy <= 1.0) {
            app->box_share[i][0] = sx;
            app->box_share[i][1] = sy;
            app->box_share_known[i] = true;
            app->box_put[i][0] = BOXES[i].box->anchor_x;   /* not "moved by hand": the share stands */
            app->box_put[i][1] = BOXES[i].box->anchor_y;
        } else if (rubraview_ini_get(&doc, PROVEN_LIT("boxes"), cstr(BOXES[i].x_key))) {
            app->box_share_known[i] = false;
        }
    }
    /* Where the boxes were left, not a setting: layout.ini, read like the positions. */
    if (ini_number(&doc, PROVEN_LIT("boxes"), PROVEN_LIT("toolbox_pinned"), 0.0) > 0.5) rubraview_box_set_pinned(&app->toolbox, true);

    /* D-33: the subtitle box, as fractions of the window. */
    if (ini_number(&doc, PROVEN_LIT("subtitle_box"), PROVEN_LIT("placed"), 0.0) > 0.5) {
        double left = ini_number(&doc, PROVEN_LIT("subtitle_box"), PROVEN_LIT("left"), -1.0);
        double bottom = ini_number(&doc, PROVEN_LIT("subtitle_box"), PROVEN_LIT("bottom"), -1.0);
        double width = ini_number(&doc, PROVEN_LIT("subtitle_box"), PROVEN_LIT("width"), -1.0);
        if (left >= 0.0 && left < 1.0 && bottom > 0.0 && bottom <= 1.0 && width > 0.0 && width <= 1.0) {
            app->subbox.placed = true;
            app->subbox.left = left;
            app->subbox.bottom = bottom;
            app->subbox.width = width;
        }
    }

    /* RV-369 (R404.3): the lyrics box, as shares of the window. */
    {
        double l = ini_number(&doc, PROVEN_LIT("lyrics_box"), PROVEN_LIT("left"), -1.0), t = ini_number(&doc, PROVEN_LIT("lyrics_box"), PROVEN_LIT("top"), -1.0);
        double w = ini_number(&doc, PROVEN_LIT("lyrics_box"), PROVEN_LIT("width"), -1.0), h = ini_number(&doc, PROVEN_LIT("lyrics_box"), PROVEN_LIT("height"), -1.0);
        if (l >= 0.0 && l < 1.0 && t >= 0.0 && t < 1.0 && w > 0.0 && w <= 1.0 && h > 0.0 && h <= 1.0)
            app->lyricbox_share = (rubraview_lyricbox_share_t){ l, t, w, h, true };
    }
    /* RV-371 (R410.3, R410.4): the notices' box and its icon, as shares of the window. */
    {
        double l = ini_number(&doc, PROVEN_LIT("notices"), PROVEN_LIT("left"), -1.0), t = ini_number(&doc, PROVEN_LIT("notices"), PROVEN_LIT("top"), -1.0);
        double w = ini_number(&doc, PROVEN_LIT("notices"), PROVEN_LIT("width"), -1.0), h = ini_number(&doc, PROVEN_LIT("notices"), PROVEN_LIT("height"), -1.0);
        if (l >= 0.0 && l < 1.0 && t >= 0.0 && t < 1.0 && w > 0.0 && w <= 1.0 && h > 0.0 && h <= 1.0)
            app->notice_share = (rubraview_lyricbox_share_t){ l, t, w, h, true };
        double ix = ini_number(&doc, PROVEN_LIT("notices"), PROVEN_LIT("icon_x"), -1.0), iy = ini_number(&doc, PROVEN_LIT("notices"), PROVEN_LIT("icon_y"), -1.0);
        if (ix >= 0.0 && ix <= 1.0 && iy >= 0.0 && iy <= 1.0) { app->notice_icon_x = ix; app->notice_icon_y = iy; app->notice_icon_known = true; }
        app->notices.minimised = ini_number(&doc, PROVEN_LIT("notices"), PROVEN_LIT("minimised"), 0.0) > 0.5;
    }

    /* The settings window's frame; the PAL pulls it onto a screen when it is placed. */
    static const char *const FRAME_KEYS[4] = { "x", "y", "width", "height" };
    for (int k = 0; k < 2; ++k) {   /* R433: and the keys window's, kept as the other windows' are (not in keymap.ini) */
        settings_win_t *w = k == 0 ? &app->settings_win : &app->keys_win;
        proven_u8str_view_t section = k == 0 ? PROVEN_LIT("settings_window") : PROVEN_LIT("keys_window");
        int32_t frame[4];
        for (size_t i = 0; i < 4; ++i) {
            double v = ini_number(&doc, section, cstr(FRAME_KEYS[i]), 0.0);
            frame[i] = (v > -100000.0 && v < 100000.0) ? (int32_t)v : 0;
        }
        if (frame[2] >= 200 && frame[3] >= 150) proven_sys_mem_copy(w->frame, frame, sizeof(frame));
    }

    /* RV-265 (R296): where each kind of input card was left, as shares of the window it was in */
    for (int32_t k = 0; k < CARD_KINDS; ++k) {
        char key[48];
        static const char *const PART[5] = { "left", "top", "width", "height", "sized" };
        double v[5];
        for (int p = 0; p < 5; ++p) {
            rubraview_fmt(key, sizeof key, "{}_{}", PROVEN_ARG(card_kind_key(k)), PROVEN_ARG(PART[p]));
            v[p] = ini_number(&doc, PROVEN_LIT("cards"), cstr(key), -1.0);
        }
        rubraview_card_share_t s = { v[0], v[1], v[2], v[3], true, v[4] > 0.5 };
        if (rubraview_card_share_valid(&s)) app->card_kept[k] = s;
    }

    /* RV-207: the folder the open-file screen was left in, if it is still there */
    const proven_u8str_view_t *last = ini_text(&doc, PROVEN_LIT("picker"), PROVEN_LIT("last_dir"));
    rubraview_fs_entry_t entry;
    if (last && last->size > 0 &&
        (rubraview_picker_is_places(*last) || rubraview_picker_is_recent(*last) ||
         rubraview_picker_is_desktop(*last) || rubraview_pal_net_is_remote(*last) ||
         (rubraview_pal_fs_stat(app->arena, *last, &entry) && entry.is_directory)))
        app->picker_last = app_keep(app, *last);
}

/* RV-207: where the open-file screen is, as a folder it can be opened at again: an archive's tree or a book read
   leaves the folder the archive is in. */
static proven_u8str_view_t picker_folder_to_keep(app_state_t *app) {
    if (app->picker_dir.size == 0) return app->picker_last;   /* not opened this time: the one from before stays */
    if (picker_in_archive(app)) return rubraview_path_dirname(proven_u8str_view_from_cstr(app->picker_arc_path));
    if (app->picker_in_book) return rubraview_path_dirname(app->source.archive_path);
    return app->picker_dir;
}

void layout_save(app_state_t *app) {
    if (app->layout_path.size == 0 || choose_mode_on()) return;   /* RV-314 */
    /* Through the configuration writer, so the file is in the INI and
       TOML subset (D-13). */
    rubraview_ini_doc_t doc = {0};
    boxes_place(app);   /* a box let go a moment ago has its share taken */
    rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("boxes"), PROVEN_LIT("toolbox_share_x"), app->box_share[0][0]);
    rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("boxes"), PROVEN_LIT("toolbox_share_y"), app->box_share[0][1]);
    rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("boxes"), PROVEN_LIT("menubox_share_x"), app->box_share[1][0]);
    rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("boxes"), PROVEN_LIT("menubox_share_y"), app->box_share[1][1]);
    rubraview_ini_set_int(app->arena, &doc, PROVEN_LIT("boxes"), PROVEN_LIT("toolbox_pinned"), app->toolbox.pinned ? 1 : 0);
    if (app->subbox.placed) {
        rubraview_ini_set_int(app->arena, &doc, PROVEN_LIT("subtitle_box"), PROVEN_LIT("placed"), 1);
        rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("subtitle_box"), PROVEN_LIT("left"), app->subbox.left);
        rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("subtitle_box"), PROVEN_LIT("bottom"), app->subbox.bottom);
        rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("subtitle_box"), PROVEN_LIT("width"), app->subbox.width);
    }
    if (app->lyricbox_share.known) {   /* RV-369 */
        rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("lyrics_box"), PROVEN_LIT("left"), app->lyricbox_share.left);
        rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("lyrics_box"), PROVEN_LIT("top"), app->lyricbox_share.top);
        rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("lyrics_box"), PROVEN_LIT("width"), app->lyricbox_share.width);
        rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("lyrics_box"), PROVEN_LIT("height"), app->lyricbox_share.height);
    }
    if (app->notice_share.known) {   /* RV-371 */
        rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("notices"), PROVEN_LIT("left"), app->notice_share.left);
        rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("notices"), PROVEN_LIT("top"), app->notice_share.top);
        rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("notices"), PROVEN_LIT("width"), app->notice_share.width);
        rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("notices"), PROVEN_LIT("height"), app->notice_share.height);
    }
    if (app->notice_icon_known) {
        rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("notices"), PROVEN_LIT("icon_x"), app->notice_icon_x);
        rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("notices"), PROVEN_LIT("icon_y"), app->notice_icon_y);
    }
    rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("notices"), PROVEN_LIT("minimised"), app->notices.minimised ? 1.0 : 0.0);
    for (int k = 0; k < 2; ++k) {   /* R433: Settings and the keys window */
        const settings_win_t *w = k == 0 ? &app->settings_win : &app->keys_win;
        proven_u8str_view_t section = k == 0 ? PROVEN_LIT("settings_window") : PROVEN_LIT("keys_window");
        if (w->frame[2] <= 0 || w->frame[3] <= 0) continue;
        rubraview_ini_set_int(app->arena, &doc, section, PROVEN_LIT("x"), w->frame[0]);
        rubraview_ini_set_int(app->arena, &doc, section, PROVEN_LIT("y"), w->frame[1]);
        rubraview_ini_set_int(app->arena, &doc, section, PROVEN_LIT("width"), w->frame[2]);
        rubraview_ini_set_int(app->arena, &doc, section, PROVEN_LIT("height"), w->frame[3]);
    }
    if (app->card.open) card_close_keep(app);   /* an open card's place too: the program is closing */
    for (int32_t k = 0; k < CARD_KINDS; ++k) {
        if (!rubraview_card_share_valid(&app->card_kept[k])) continue;
        static const char *const PART[4] = { "left", "top", "width", "height" };
        const double v[4] = { app->card_kept[k].left, app->card_kept[k].top, app->card_kept[k].width, app->card_kept[k].height };
        for (int p = 0; p < 5; ++p) {
            char key[48];
            int n = rubraview_fmt(key, sizeof key, "{}_{}", PROVEN_ARG(card_kind_key(k)), PROVEN_ARG(p < 4 ? PART[p] : "sized"));
            proven_u8str_view_t kv = app_keep(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)key, .size = n > 0 ? (size_t)n : 0 });
            if (p < 4) rubraview_ini_set_float(app->arena, &doc, PROVEN_LIT("cards"), kv, v[p]);
            else rubraview_ini_set_int(app->arena, &doc, PROVEN_LIT("cards"), kv, app->card_kept[k].sized ? 1 : 0);
        }
    }
    proven_u8str_view_t last = picker_folder_to_keep(app);
    if (last.size > 0) rubraview_ini_set_string(app->arena, &doc, PROVEN_LIT("picker"), PROVEN_LIT("last_dir"), last);
    proven_u8str_view_t text = rubraview_ini_serialize(app->arena, &doc);
    if (text.size > 0) rubraview_pal_fs_write_file_atomic(app->layout_path, text);   /* D-99: the last viewer closed leaves its places */
}

/* D-104: Settings > Files > "Folders that are not written down". */
size_t recent_skip_dirs(const app_state_t *app, proven_u8str_view_t *out) {
    /* Each by its own name, so the settings check sees every row is read. */
    const rubraview_settings_t *st = &app->settings;
    size_t n = rubraview_folder_list_split(rubraview_settings_get_text(st, PROVEN_LIT("recent"), PROVEN_LIT("skip_dirs")), out + 8, RECENT_SKIP_DIRS - 8);
    out[0] = rubraview_settings_get_text(st, PROVEN_LIT("recent"), PROVEN_LIT("skip_dir_1"));
    out[1] = rubraview_settings_get_text(st, PROVEN_LIT("recent"), PROVEN_LIT("skip_dir_2"));
    out[2] = rubraview_settings_get_text(st, PROVEN_LIT("recent"), PROVEN_LIT("skip_dir_3"));
    out[3] = rubraview_settings_get_text(st, PROVEN_LIT("recent"), PROVEN_LIT("skip_dir_4"));
    out[4] = rubraview_settings_get_text(st, PROVEN_LIT("recent"), PROVEN_LIT("skip_dir_5"));
    out[5] = rubraview_settings_get_text(st, PROVEN_LIT("recent"), PROVEN_LIT("skip_dir_6"));
    out[6] = rubraview_settings_get_text(st, PROVEN_LIT("recent"), PROVEN_LIT("skip_dir_7"));
    out[7] = rubraview_settings_get_text(st, PROVEN_LIT("recent"), PROVEN_LIT("skip_dir_8"));
    return 8 + n;
}

bool recent_kept_out(const app_state_t *app, proven_u8str_view_t path) {
    proven_u8str_view_t dirs[RECENT_SKIP_DIRS];
    return rubraview_recent_is_kept_out(path, dirs, recent_skip_dirs(app, dirs));
}

/* D-104: recent.ini and this viewer's list are made one, under the lock
   every viewer takes: what another opened since is taken in, `opened`
   (if any) becomes the newest, or the list is emptied. The file is
   written only when that changed it. */
/* RFC-0006: the recent list is built in the idle half of its two, emptied first
   (the list before the one in use: nobody holds it now). */
static proven_arena_t *recent_arena(app_state_t *app) {
    if (!app->mem) return app->arena;
    proven_arena_t *a = rubraview_mem_recent_next(app->mem);
    if (!rubraview_region_ensure(&app->mem->recent[app->mem->recent_live ^ 1], 2u << 20)) return app->arena;
    return a;
}

/* ... and moved there whole before it becomes the list, so the half before can go. */
static void recent_settle(app_state_t *app, proven_arena_t *built, rubraview_recent_t *all) {
    if (!app->mem || built == app->arena) return;
    if (rubraview_recent_rehome(built, all)) { rubraview_mem_recent_swap(app->mem); return; }
    if (!rubraview_recent_rehome(app->arena, all)) app->mem->full = true;   /* no room there: kept with the session's */
}

void recent_sync(app_state_t *app, proven_u8str_view_t opened, bool clear) {
    if (app->recent_path.size == 0) return;
    proven_arena_t *ra = recent_arena(app);
    proven_u8str_view_t dirs[RECENT_SKIP_DIRS];
    size_t dir_count = recent_skip_dirs(app, dirs);
    bool locked = rubraview_pal_config_lock(CONFIG_LOCK_MS);
    proven_u8str_view_t before = rubraview_pal_fs_read_file(ra, app->recent_path, 256u * 1024u);
    rubraview_recent_t all = rubraview_recent_parse(ra, before);
    rubraview_recent_merge(ra, &all, &app->recent, RECENT_KEPT);
    if (clear) rubraview_recent_clear(&all, (int64_t)time(NULL));
    if (opened.size > 0) {
        opened = rubraview_path_normalize_win(ra, opened);
        rubraview_recent_add(ra, &all, opened, (int64_t)time(NULL), RECENT_KEPT);   /* copied into its home below */
    }
    (void)rubraview_history_drop_within(&all.list, dirs, dir_count);
    proven_u8str_view_t after = rubraview_recent_serialize(ra, &all);
    bool same = after.size == before.size && (after.size == 0 || proven_sys_mem_cmp(after.ptr, before.ptr, after.size) == 0);
    if (!same && (before.size > 0 || all.list.count > 0 || all.cleared > 0)) {
        (void)rubraview_pal_fs_write_file_atomic(app->recent_path, after);
    }
    if (locked) rubraview_pal_config_unlock();
    recent_settle(app, ra, &all);
    app->recent = all;
}

/* The owner (2026-10-17): files taken off the recent list (not off the disk),
   under the same lock, so the other viewers do not bring them back. */
void recent_forget(app_state_t *app, const proven_u8str_view_t *paths, size_t count) {
    if (app->recent_path.size == 0 || count == 0) return;
    proven_arena_t *ra = recent_arena(app);
    bool locked = rubraview_pal_config_lock(CONFIG_LOCK_MS);
    proven_u8str_view_t before = rubraview_pal_fs_read_file(ra, app->recent_path, 256u * 1024u);
    rubraview_recent_t all = rubraview_recent_parse(ra, before);
    rubraview_recent_merge(ra, &all, &app->recent, RECENT_KEPT);
    int64_t now = (int64_t)time(NULL);
    for (size_t i = 0; i < count; ++i) {
        rubraview_recent_remove(ra, &all, paths[i], now);
        rubraview_pal_filmcache_forget(paths[i]);   /* RV-216: and its copy, a network film's */
    }
    (void)rubraview_pal_fs_write_file_atomic(app->recent_path, rubraview_recent_serialize(ra, &all));
    if (locked) rubraview_pal_config_unlock();
    recent_settle(app, ra, &all);
    app->recent = all;
}

/* The reader opened `path` by name: a file, a book, a folder, a playlist.
   RV-393: defer the lock+read+write-through disk flush until idle or exit so
   opening a file never stalls the UI thread. */
void recent_note(app_state_t *app, proven_u8str_view_t path) {
    if (path.size == 0) return;
    if (rubraview_settings_get(&app->settings, PROVEN_LIT("recent"), PROVEN_LIT("keep")) < 0.5) return;
    if (recent_kept_out(app, path)) return;
    if (app->recent_pending_len > 0 &&
        !rubraview_path_same(path, rubraview_bytes_view(app->recent_pending_path, app->recent_pending_len)))
        recent_flush(app, true);   /* one opened just before is not lost to this one */
    if (path.size < sizeof(app->recent_pending_path)) {
        proven_sys_mem_copy(app->recent_pending_path, path.ptr, path.size);
        app->recent_pending_path[path.size] = '\0';
        app->recent_pending_len = path.size;
        app->recent_pending_at = rubraview_pal_time_now_seconds();
        return;
    }
    recent_sync(app, path, false);
}

void recent_flush(app_state_t *app, bool force) {
    if (app->recent_pending_len == 0) return;
    double now = rubraview_pal_time_now_seconds();
    if (!force && (now - app->recent_pending_at < 1.5 || now - app->nav_last_at < 1.0)) return;
    char buf[2048];
    size_t len = app->recent_pending_len < sizeof(buf) - 1 ? app->recent_pending_len : sizeof(buf) - 1;
    proven_sys_mem_copy(buf, app->recent_pending_path, len);
    buf[len] = '\0';
    app->recent_pending_len = 0;
    recent_sync(app, rubraview_bytes_view(buf, len), false);
}

/* Of a set of files the reader named, the one it opened on is the one opened. */
void recent_note_shown(app_state_t *app) {
    int32_t at = current_page_index(app);
    if (at >= 0 && (size_t)at < page_count(app) && app->source.archive_path.size == 0) recent_note(app, app->source.pages[at].path);
}

void history_remember(app_state_t *app) {
    if (choose_mode_on()) return;   /* RV-314 */
    if (app->source_dir.size == 0 || page_count(app) == 0) return;
    /* RV-395: the folder's files are not listed (yet): page 1 of 1 is no place in it, and what is kept stays */
    if (app->source.archive_path.size == 0 && (app->source_folder_pending || app->source_folder_failed)) return;
    /* Settings › Files › Remember the page: off, nothing is written down. */
    if (rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("reading_history")) < 0.5) return;

    int32_t current = current_page_index(app);
    if (current < 0) return;

    /* An archive is remembered by its own path; a folder by the folder. */
    proven_u8str_view_t key = app->source.archive_path.size > 0 ? app->source.archive_path : app->source_dir;
    key = rubraview_path_normalize_win(app->arena, key);
    if (recent_kept_out(app, key)) return;   /* D-104: nothing of such a folder is written down */
    rubraview_history_record(app->arena, &app->history, key, current, (int32_t)page_count(app),
                             (int64_t)time(NULL));   /* a date: pal_time is a monotonic clock, which restarts with the machine */
    rubraview_history_prune(&app->history, HISTORY_MAX_ENTRIES);
}

/* ---- opening ---- */

/* The source is let go of: a CB7's decoded block (heap), and the archive's
   mapping. Every way out of a source comes through here. */
void source_close(app_state_t *app) {
    app->source_serial++;   /* RV-392 P2: a walk asked for what was open is for nobody now */
    folder_list_drop(app);  /* RV-393: cancel pending sibling listing */
    app->source_folder_failed = false;
    app->source_folder_retry_keep_len = 0;
    subtitle_job_drop(app); /* RV-393: cancel pending remote subtitle lookup */
    decodepool_reset_source(app); /* RV-393: drop queued/ready decodes for old source */
    text_forced_turn();   /* R398 */
    page_job_stop(app);   /* the thread reads this source */
    rubraview_page_source_close(&app->source);
    rubraview_pal_fs_unmap(&app->archive_map);
    app->archive_bytes = PROVEN_LIT("");
}

/* ---- the open archive's names, read again (owner, 2026-10-01) ---- */

/* "shift-jis 나 중국, 대만에서 널리 사용되는 인코딩으로 ... 특정 파일 열 때마다
   일회성으로": the archive on screen is opened again with its names read in
   `codepage`, the same page kept on screen; the global setting is not
   touched, and the next archive goes back to it. Only names an archive
   stores without saying they are UTF-8 change (ZIP without the flag, RAR 4
   without Unicode); 7z's are always Unicode. */
void archive_names_reread(app_state_t *app, rubraview_codepage_t codepage) {
    if (app->source.kind == RUBRAVIEW_PAGE_SOURCE_FOLDER || app->source.archive_path.size == 0) {
        osd_say(app, TU8("names: only an archive's can be read again"));
        return;
    }
    proven_u8str_view_t path = app_keep(app, app->source.archive_path);
    int32_t current = current_page_index(app);
    size_t entry = current >= 0 && (size_t)current < page_count(app) ? app->source.pages[current].entry_index : SIZE_MAX;
    app->names_codepage = (int32_t)codepage;
    history_remember(app);
    unload_all_pages(app);
    if (!open_archive(app, path)) return;
    size_t start = 0;
    for (size_t i = 0; i < page_count(app); ++i) if (app->source.pages[i].entry_index == entry) { start = i; break; }
    app->resume_offer = false;
    finish_open(app, start);
    char line[512];
    proven_u8str_view_t label = rubraview_codepage_label(codepage);
    proven_u8str_view_t name = page_count(app) > 0 ? app->source.pages[start].name : PROVEN_LIT("");
    int n = rubraview_fmt(line, sizeof(line), T("names read as {}:  {}"), PROVEN_ARG(rubraview_bytes_view(label.ptr, (int)label.size)),
                     PROVEN_ARG(rubraview_bytes_view(name.ptr, (int)(name.size < 300 ? name.size : 300))));
    if (n > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)(n < (int)sizeof(line) ? n : (int)sizeof(line) - 1) });
}

/* ---- a RAR's password (owner, 2026-10-01) ---- */

void secure_wipe(proven_mem_mut_t p_view) {
    void *p = (void *)p_view.ptr;
    size_t n = (size_t)p_view.size;
    volatile unsigned char *v = (volatile unsigned char*)p;
    while (n--) *v++ = 0;
}

void password_remember(app_state_t *app, proven_u8str_view_t password) {
    if (password.size == 0 || password.size >= sizeof(app->passwords[0])) return;
    for (size_t i = 0; i < app->password_count; ++i) {
        if (app->password_lens[i] == password.size && proven_sys_mem_cmp(app->passwords[i], password.ptr, password.size) == 0) return;
    }
    size_t slot = app->password_count < 8 ? app->password_count++ : 7;   /* full: the newest takes the last place */
    secure_wipe(rubraview_mem_mut(app->passwords[slot], sizeof(app->passwords[slot])));
    proven_sys_mem_copy(app->passwords[slot], password.ptr, password.size);
    app->password_lens[slot] = password.size;
}

/* The box, empty, over a locked archive; `wrong` when the last one typed was not it. */
void password_ask(app_state_t *app, proven_u8str_view_t archive_path, bool wrong) {
    if (archive_path.size >= sizeof(app->password_for)) return;
    text_entry_asked_forget();   /* R398 */
    proven_sys_mem_copy(app->password_for, archive_path.ptr, archive_path.size);
    app->password_for_len = archive_path.size;
    if (app->rename_active) rename_end(app);
    rename_field_begin(app);
    app->rename_active = true;
    app->rename_is_password = true;
    app->rename_composing_length = 0;
    rubraview_pal_window_text_input(app->window, true);
    rubraview_pal_window_text_ime(app->window, false);   /* D-262: hidden, plain letters; the eye brings the IME */
    osd_say(app, wrong ? TU8("wrong password") : TU8("this archive is locked: type its password, then Enter"));
}

/* Enter in the password box: the archive is opened again with it. */
void password_commit(app_state_t *app) {
    rename_insert(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)app->rename_composing, .size = app->rename_composing_length });
    app->rename_composing_length = 0;
    char typed[sizeof(app->rename_buffer)];
    proven_u8str_view_t text = rubraview_textedit_text(&app->rename_ec.te);
    size_t n = text.size < sizeof(typed) ? text.size : sizeof(typed) - 1;
    proven_sys_mem_copy(typed, text.ptr, n);
    char path[sizeof(app->password_for)];
    proven_sys_mem_copy(path, app->password_for, app->password_for_len);
    size_t path_len = app->password_for_len;
    rename_end(app);                                      /* wipes the box */
    if (archwork_password_box(app, true, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)typed, .size = n })) {   /* RV-207 */
        secure_wipe(rubraview_mem_mut(typed, sizeof(typed)));
        return;
    }
    if (n == 0) { secure_wipe(rubraview_mem_mut(typed, sizeof(typed))); return; }
    if (text_entry_password(app, rubraview_bytes_view(path, path_len), rubraview_bytes_view(typed, n))) {   /* R398 */
        secure_wipe(rubraview_mem_mut(typed, sizeof(typed)));
        return;
    }
    app->open_password = typed;
    app->open_password_len = n;
    open_path(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)path, .size = path_len });
    app->open_password = NULL;
    app->open_password_len = 0;
    secure_wipe(rubraview_mem_mut(typed, sizeof(typed)));
}

bool open_archive(app_state_t *app, proven_u8str_view_t archive_path) {
    if (app->arc_job) return false;   /* D-88: the archive on screen is being written again */
    /* Leaving one archive for another gives back what the old one held;
       a CB7's decoded solid block is heap memory, not arena memory. */
    source_close(app);

    /* Mapped, not read into the 64 MB working arena: an archive over
       about 60 MB did not open at all, each one kept its bytes for the
       rest of the session, and nothing over 2 GB was read (owner,
       2026-09-28: comics of several GB). */
    if (!rubraview_pal_fs_map(archive_path, &app->archive_map)) return false;
    if (app->archive_map.size > (uint64_t)SIZE_MAX) { rubraview_pal_fs_unmap(&app->archive_map); return false; }
    proven_u8str_view_t bytes = { .ptr = (const proven_byte_t *)(const char*)app->archive_map.data, .size = (size_t)app->archive_map.size };

    app->archive_bytes = bytes;
    app->list_is_set = false;
    static char kinds_buf[512];   /* lasting: the source may keep the kinds it was opened with */
    proven_u8str_view_t given = proven_u8str_view_from_bytes(app->open_password ? app->open_password : "", app->open_password ? app->open_password_len : 0);
    rubraview_codepage_t names = app->names_codepage >= 0 ? (rubraview_codepage_t)app->names_codepage : app->archive_codepage;
    app->source = rubraview_page_source_from_archive_password(app->arena,
                                                              rubraview_mem_view((const uint8_t*)bytes.ptr, bytes.size),
                                                              archive_path, kinds_with_text(kinds_buf, sizeof(kinds_buf), IMAGE_FILTER),
                                                              names, MAX_PAGE_BYTES,
                                                              PAGE_CACHE_BUDGET, given);
    /* Locked (owner, 2026-10-01): the passwords that worked this session
       first, then the reader is asked. */
    for (size_t i = 0; app->source.needs_password && given.size == 0 && i < app->password_count; ++i) {
        rubraview_page_source_close(&app->source);
        app->source = rubraview_page_source_from_archive_password(app->arena,
                                                                  rubraview_mem_view((const uint8_t*)bytes.ptr, bytes.size),
                                                                  archive_path, kinds_with_text(kinds_buf, sizeof(kinds_buf), IMAGE_FILTER),
                                                                  names, MAX_PAGE_BYTES, PAGE_CACHE_BUDGET,
                                                                  (proven_u8str_view_t){ .ptr = (const proven_byte_t *)app->passwords[i], .size = app->password_lens[i] });
    }
    app->source_dir = rubraview_path_dirname(archive_path);
    if (app->source.needs_password) {
        password_ask(app, archive_path, given.size > 0);
        return false;
    }
    if (given.size > 0) password_remember(app, given);
    return app->source.page_count > 0;
}

/* ---- RV-106: what a folder lists ---- */

#define SUBFOLDER_DEPTH 8
#define SUBFOLDER_FILES 200000

typedef struct folder_files {
    rubraview_fs_entry_t *entries;
    size_t count, cap;
} folder_files_t;

/* Settings > Files > Show and Only names like: the kinds listed, and the names among them. */
static bool folder_lists(const app_state_t *app, proven_u8str_view_t name, bool filtered) {
    char kinds_buf[1024];
    const char *const KINDS[] = { (const char *)kinds_with_text(kinds_buf, sizeof(kinds_buf), IMAGE_FILTER ";" MEDIA_FILTER).ptr, IMAGE_FILTER, VIDEO_FILTER, AUDIO_FILTER,
                                  TEXT_FILTER };   /* RV-253: a text opened brings the texts */
    name = rubraview_path_basename(name);
    if (!filtered) return rubraview_glob_match_list(name, cstr(KINDS[0]));
    int show = (int)rubraview_folder_show_for((int32_t)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("show"))),
                                              app->folder_opened_kind,
                                              rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("same_kind")) > 0.5);
    if (!rubraview_glob_match_list(name, cstr(KINDS[show]))) return false;
    proven_u8str_view_t pattern = rubraview_settings_get_text(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("pattern"));
    return pattern.size == 0 || rubraview_glob_match_list(name, pattern);
}

/* The files of `dir` (and, with subfolders, of the folders under it), each
   named by its path from `root` so that a sort by name goes folder by folder. */
static void folder_gather(app_state_t *app, proven_u8str_view_t root, proven_u8str_view_t dir, int depth, bool deep, folder_files_t *out) {
    rubraview_fs_listing_t listing = rubraview_pal_fs_list_dir(app->arena, dir);
    for (size_t i = 0; i < listing.count && out->count < SUBFOLDER_FILES; ++i) {
        rubraview_fs_entry_t e = listing.entries[i];
        if (e.is_directory) {
            if (deep && depth < SUBFOLDER_DEPTH) folder_gather(app, root, e.path, depth + 1, true, out);
            continue;
        }
        if (out->count == out->cap) {
            size_t cap = out->cap ? out->cap * 2 : 256;
            rubraview_fs_entry_t *grown = (rubraview_fs_entry_t*)rubraview_realloc(rubraview_mem_mut(out->entries, cap * sizeof(*grown)));
            if (!grown) return;
            out->entries = grown;
            out->cap = cap;
        }
        if (depth > 0 && e.path.size > root.size + 1) {
            size_t skip = root.size;
            if (e.path.ptr[skip] == '/' || e.path.ptr[skip] == '\\') skip++;
            e.name = (proven_u8str_view_t){ .ptr = e.path.ptr + skip, .size = e.path.size - skip };
        }
        out->entries[out->count++] = e;
    }
}

/* Another order each time: the fixed seed of the listing's shuffle is for tests. */
static void source_shuffle(app_state_t *app) {
    uint64_t state = (uint64_t)(rubraview_pal_time_now_seconds() * 1000000.0) ^ ((uint64_t)GetCurrentProcessId() << 32);
    for (size_t i = app->source.page_count; i > 1; --i) {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        size_t j = (size_t)((state >> 33) % (uint64_t)i);
        rubraview_page_ref_t tmp = app->source.pages[i - 1];
        app->source.pages[i - 1] = app->source.pages[j];
        app->source.pages[j] = tmp;
    }
}

/* ---- RV-393: instant single-file open with background sibling folder listing ---- */

#define FOLDER_LIST_ARENA_BYTES (16u * 1024u * 1024u)

typedef struct folder_list_job {
    atomic_int stop;
    atomic_int done;
    atomic_int refs;
    uint32_t   serial;
    HWND       hwnd;
    HANDLE     thread;
    char       dir[2048];
    size_t     dir_len;
    char       keep[2048];
    size_t     keep_len;
    void      *mem;
    proven_arena_t arena;
    rubraview_fs_listing_t listing;
} folder_list_job_t;

static void fl_job_free(folder_list_job_t *j) {
    if (!j) return;
    if (j->thread) CloseHandle(j->thread);
    rubraview_free(j->mem);
    rubraview_free(j);
}

static void fl_job_release(folder_list_job_t *j) {
    if (j && atomic_fetch_sub(&j->refs, 1) == 1) fl_job_free(j);
}

static DWORD WINAPI fl_job_run(LPVOID arg) {
    folder_list_job_t *j = (folder_list_job_t*)arg;
    proven_u8str_view_t dir = rubraview_bytes_view(j->dir, j->dir_len);
    /* The listing yields while a film starts or seeks, and to the page on screen on a share. */
    if (!iogov_rt_pace_begin(NULL, true, &j->stop)) {
        atomic_store(&j->done, 1);
        if (j->hwnd) PostMessageW(j->hwnd, WM_NULL, 0, 0);
        fl_job_release(j);
        return 0;
    }
    j->listing = rubraview_pal_fs_list_dir_watched(&j->arena, dir, &j->stop, NULL);
    iogov_rt_pace_end(NULL, true, -1.0, 0, true);   /* a whole folder's time is no measure of one read, an empty one no error */
    atomic_store(&j->done, 1);
    if (j->hwnd) PostMessageW(j->hwnd, WM_NULL, 0, 0);
    fl_job_release(j);
    return 0;
}

void folder_list_drop(app_state_t *app) {
    folder_list_job_t *j = (folder_list_job_t*)app->folder_list_job;
    app->source_folder_pending = false;
    app->pending_turn_delta = 0;
    if (!j) return;
    app->folder_list_job = NULL;
    atomic_store(&j->stop, 1);
    iogov_rt_wake_all();
    if (!atomic_load(&j->done) && j->thread) CancelSynchronousIo(j->thread);
    fl_job_release(j);
}

static bool folder_list_start(app_state_t *app, proven_u8str_view_t dir, proven_u8str_view_t keep) {
    folder_list_drop(app);
    if (dir.size == 0 || dir.size >= 2048 || keep.size == 0 || keep.size >= 2048) return false;
    folder_list_job_t *j = (folder_list_job_t*)rubraview_alloc_zero(1, sizeof(*j));
    void *mem = j ? rubraview_alloc(FOLDER_LIST_ARENA_BYTES) : NULL;
    if (!j || !mem) { rubraview_free(mem); rubraview_free(j); return false; }
    j->mem = mem;
    j->arena = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t*)mem, .size = FOLDER_LIST_ARENA_BYTES });
    proven_sys_mem_copy(j->dir, dir.ptr, dir.size);
    j->dir[dir.size] = '\0';
    j->dir_len = dir.size;
    proven_sys_mem_copy(j->keep, keep.ptr, keep.size);
    j->keep[keep.size] = '\0';
    j->keep_len = keep.size;
    j->serial = app->source_serial;
    j->hwnd = (HWND)rubraview_pal_window_native_handle(app->window);
    atomic_init(&j->refs, 2);
    j->thread = CreateThread(NULL, 0, fl_job_run, j, 0, NULL);
    if (!j->thread) { fl_job_free(j); return false; }
    SetThreadPriority(j->thread, THREAD_PRIORITY_LOWEST);
    app->folder_list_job = j;
    app->source_folder_pending = true;
    return true;
}

void folder_list_poll(app_state_t *app) {
    folder_list_job_t *j = (folder_list_job_t*)app->folder_list_job;
    if (!j || !atomic_load(&j->done)) return;
    app->folder_list_job = NULL;
    app->source_folder_pending = false;
    int32_t turn_delta = app->pending_turn_delta;
    app->pending_turn_delta = 0;

    if (j->serial != app->source_serial || atomic_load(&j->stop) ||
        app->source.kind != RUBRAVIEW_PAGE_SOURCE_FOLDER || app->source.page_count != 1u || !app->pages ||
        !rubraview_path_same(app->source.pages[0].path, rubraview_bytes_view(j->keep, j->keep_len))) {
        fl_job_release(j);
        return;
    }

    if (j->listing.count == 0) {
        app->source_folder_failed = true;
        size_t kl = j->keep_len < sizeof(app->source_folder_retry_keep) - 1 ? j->keep_len : sizeof(app->source_folder_retry_keep) - 1;
        proven_sys_mem_copy(app->source_folder_retry_keep, j->keep, kl);
        app->source_folder_retry_keep[kl] = '\0';
        app->source_folder_retry_keep_len = kl;
        osd_say(app, TU8("could not list the folder (F5 or next/prev retries)"));
        fl_job_release(j);
        return;
    }
    app->source_folder_failed = false;
    app->source_folder_retry_keep_len = 0;

    proven_u8str_view_t keep = rubraview_bytes_view(j->keep, j->keep_len);
    size_t cap = j->listing.count;
    rubraview_fs_entry_t *filtered = (rubraview_fs_entry_t*)rubraview_malloc_product(cap, sizeof(*filtered), 1);
    if (!filtered) { fl_job_release(j); return; }

    size_t kept = 0;
    for (int pass = 0; pass < 2 && kept == 0; ++pass) {
        for (size_t i = 0; i < j->listing.count; ++i) {
            const rubraview_fs_entry_t *e = &j->listing.entries[i];
            if (e->is_directory) continue;
            if (folder_lists(app, e->name, pass == 0) ||
                (rubraview_path_same(e->path, keep) && folder_lists(app, e->name, false))) {
                filtered[kept++] = *e;
            }
        }
    }
    if (kept <= 1u) {
        rubraview_free(filtered);
        fl_job_release(j);
        return;
    }

    /* Copy filtered entry strings into app->arena so they outlive the job's arena. */
    rubraview_fs_listing_t sub = { .entries = filtered, .count = kept };
    rubraview_fs_listing_t copied = rubraview_fs_listing_copy(app->arena, &sub);
    rubraview_free(filtered);
    fl_job_release(j);
    if (copied.count == 0) return;

    bool ascending = true;
    rubraview_sort_mode_t mode = folder_sort_mode(app, &ascending);
    rubraview_page_source_t new_source = rubraview_page_source_from_listing(app->arena, &copied, PROVEN_LIT("*"), mode, ascending);
    if (new_source.page_count == 0) return;

    int32_t new_idx = rubraview_page_source_find(&new_source, keep);
    if (new_idx < 0) return;

    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, new_source.page_count, sizeof(app_page_t));
    if (!proven_is_ok(res.err)) return;
    app_page_t *new_pages = (app_page_t*)(void*)res.value.ptr;
    proven_sys_mem_set(new_pages, 0, new_source.page_count * sizeof(app_page_t));

    /* Seamless splice: move the live page/texture/media/animation state straight to new_idx! */
    new_pages[new_idx] = app->pages[0];
    if (app->media_page == 0) app->media_page = new_idx;
    if (app->anim_page == 0) app->anim_page = new_idx;
    if (app->layout_exempt == 0) app->layout_exempt = new_idx;
    if (app->text && app->text->page == 0) app->text->page = new_idx;
    subtitle_job_remap_page(app, 0, new_idx);
    decodepool_remap_index(app, 0u, (size_t)new_idx);

    app->source = new_source;
    if (mode == RUBRAVIEW_SORT_RANDOM) source_shuffle(app);
    /* Re-locate after shuffle so new_idx matches actual position. */
    if (mode == RUBRAVIEW_SORT_RANDOM) {
        int32_t after = rubraview_page_source_find(&app->source, keep);
        if (after >= 0 && after != new_idx) {
            app_page_t tmp = new_pages[after];
            new_pages[after] = new_pages[new_idx];
            new_pages[new_idx] = tmp;
            if (app->media_page == new_idx) app->media_page = after;
            if (app->anim_page == new_idx) app->anim_page = after;
            if (app->layout_exempt == new_idx) app->layout_exempt = after;
            if (app->text && app->text->page == new_idx) app->text->page = after;
            subtitle_job_remap_page(app, new_idx, after);
            decodepool_remap_index(app, (size_t)new_idx, (size_t)after);
            new_idx = after;
        }
    }
    app->pages = new_pages;
    app->prev_spread_valid = false;
    shuffle_reset_after_splice(app);

    app->page_cache = rubraview_lru_create(app->arena, new_source.page_count + 8u,
                                           app->cache_budget > 0 ? app->cache_budget : PAGE_CACHE_BUDGET);
    {
        uint64_t scratch[4];
        (void)rubraview_lru_touch(&app->page_cache, (uint64_t)new_idx, ESTIMATED_PAGE_BYTES, scratch, 4);
    }
    app->precache = rubraview_precache_create(app->jobs, &app->page_cache, new_source.page_count, ESTIMATED_PAGE_BYTES);
    app->precache.want_ahead = app->precache.lookahead = (size_t)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("cache"), PROVEN_LIT("lookahead")));
    app->precache.want_behind = app->precache.lookbehind = (size_t)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("cache"), PROVEN_LIT("lookbehind")));

    app->layout_opts.anchor = new_idx;
    app->layout.count = 0;
    rebuild_layout(app);
    app->spread_index = spread_for_chosen_page(app, new_idx);

    int32_t win_w = 0, win_h = 0;
    rubraview_pal_window_get_size(app->window, &win_w, &win_h);
    double scale = rubraview_pal_window_dpi_scale(app->window);
    bool strip_kept = app->filmstrip.visible;
    app->filmstrip = rubraview_filmstrip_create(new_source.page_count, FILMSTRIP_THUMB * scale, (double)win_w);
    app->filmstrip.visible = strip_kept;
    app->osd_size_page = -1;
    strip_cells_reset(app);
    app->strip_peek_until = 0.0;
    strip_follow(app, (size_t)new_idx);
    app->filmstrip.scroll_offset = app->strip_target;
    build_slides(app);
    update_window_title(app);
    update_precache(app);

    if (turn_delta != 0 && app->layout.count > 1) {
        int64_t dst = (int64_t)app->spread_index + (int64_t)turn_delta;
        if (dst < 0) dst = 0;
        if ((size_t)dst >= app->layout.count) dst = (int64_t)app->layout.count - 1;
        if ((size_t)dst != app->spread_index) go_to_spread(app, (size_t)dst);
    }
}

bool folder_list_retry(app_state_t *app) {
    if (!app->source_folder_failed || app->source_folder_pending || app->source.page_count != 1u ||
        app->source.kind != RUBRAVIEW_PAGE_SOURCE_FOLDER || app->source_dir.size == 0 ||
        app->source_folder_retry_keep_len == 0) return false;
    app->source_folder_failed = false;
    return folder_list_start(app, app->source_dir,
                             rubraview_bytes_view(app->source_folder_retry_keep, app->source_folder_retry_keep_len));
}

static bool open_from_cached_picker(app_state_t *app, proven_u8str_view_t folder, proven_u8str_view_t keep) {
    if (app->arc_job || app->picker_in_book || picker_in_archive(app) || app->picker_filter[0]) return false;
    if (app->picker_listing.count <= 1 || !rubraview_path_same(app->picker_dir, folder)) return false;
    size_t cap = app->picker_listing.count;
    rubraview_fs_entry_t *filtered = (rubraview_fs_entry_t*)rubraview_malloc_product(cap, sizeof(*filtered), 1);
    if (!filtered) return false;
    bool here = false;   /* a file made since the folder was listed: another would be shown in its place */
    for (size_t i = 0; i < cap && !here; ++i)
        here = !app->picker_listing.entries[i].is_directory && rubraview_path_same(app->picker_listing.entries[i].path, keep);
    if (!here) { rubraview_free(filtered); return false; }
    size_t kept = 0;
    for (int pass = 0; pass < 2 && kept == 0; ++pass) {
        for (size_t i = 0; i < cap; ++i) {
            const rubraview_fs_entry_t *e = &app->picker_listing.entries[i];
            if (e->is_directory) continue;
            if (folder_lists(app, e->name, pass == 0) ||
                (rubraview_path_same(e->path, keep) && folder_lists(app, e->name, false))) {
                filtered[kept++] = *e;
            }
        }
    }
    if (kept == 0) { rubraview_free(filtered); return false; }
    source_close(app);
    rubraview_fs_listing_t sub = { .entries = filtered, .count = kept };
    rubraview_fs_listing_t copied = rubraview_fs_listing_copy(app->arena, &sub);
    rubraview_free(filtered);
    if (copied.count == 0) return false;
    app->archive_bytes = PROVEN_LIT("");
    bool ascending = true;
    rubraview_sort_mode_t mode = folder_sort_mode(app, &ascending);
    app->list_is_set = false;
    app->source = rubraview_page_source_from_listing(app->arena, &copied, PROVEN_LIT("*"), mode, ascending);
    if (mode == RUBRAVIEW_SORT_RANDOM) source_shuffle(app);
    app->source_dir = app_keep(app, folder);
    return app->source.page_count > 0;
}

static bool open_single_instant(app_state_t *app, proven_u8str_view_t folder, const rubraview_fs_entry_t *entry) {
    if (app->arc_job) return false;
    source_close(app);
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, 1, sizeof(rubraview_fs_entry_t));
    if (!proven_is_ok(res.err)) return false;
    rubraview_fs_entry_t *one = (rubraview_fs_entry_t*)(void*)res.value.ptr;
    *one = *entry;
    one->path = app_keep(app, entry->path);
    one->name = app_keep(app, rubraview_path_basename(entry->path));
    app->archive_bytes = PROVEN_LIT("");
    app->list_is_set = false;
    rubraview_fs_listing_t listing = { .entries = one, .count = 1 };
    app->source = rubraview_page_source_from_listing(app->arena, &listing, PROVEN_LIT("*"),
                                                     RUBRAVIEW_SORT_NAME_NATURAL, true);
    app->source_dir = app_keep(app, folder);
    return app->source.page_count == 1u;
}

/* `keep` is a file listed whatever the filters say: the one that was opened by name. */
static bool open_folder_keeping(app_state_t *app, proven_u8str_view_t dir, proven_u8str_view_t keep) {
    if (app->arc_job) return false;   /* D-88 */
    source_close(app);

    bool deep = g_cli_subfolders || rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("subfolders")) > 0.5;
    bool waited = deep || rubraview_pal_net_is_remote(dir);
    if (waited) app_wait_begin(app, T("Reading folder..."), dir);
    folder_files_t all = {0};
    folder_gather(app, dir, dir, 0, deep, &all);
    if (waited) app_wait_end(app);
    if (all.count == 0) { rubraview_free(all.entries); return false; }

    /* The filters; when they leave nothing, the folder as it is — and a word about it. */
    size_t kept = 0;
    for (int pass = 0; pass < 2 && kept == 0; ++pass) {
        for (size_t i = 0; i < all.count; ++i) {
            const rubraview_fs_entry_t *e = &all.entries[i];
            if (folder_lists(app, e->name, pass == 0) ||
                (keep.size > 0 && rubraview_path_same(e->path, keep) && folder_lists(app, e->name, false))) {
                all.entries[kept++] = *e;
            }
        }
        if (kept > 0 && pass == 1) osd_say(app, TU8("nothing here passes Settings > Files > Show: everything is shown"));
    }
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, kept ? kept : 1, sizeof(rubraview_fs_entry_t));
    if (kept == 0 || !proven_is_ok(res.err)) { rubraview_free(all.entries); return false; }
    rubraview_fs_entry_t *entries = (rubraview_fs_entry_t*)(void*)res.value.ptr;
    proven_sys_mem_copy(entries, all.entries, kept * sizeof(*entries));
    rubraview_free(all.entries);

    app->archive_bytes = PROVEN_LIT("");
    bool ascending = true;
    rubraview_sort_mode_t mode = folder_sort_mode(app, &ascending);
    /* By name through folders: folder by folder, each in its own order. */
    if (deep && (mode == RUBRAVIEW_SORT_NAME_NATURAL || mode == RUBRAVIEW_SORT_NAME_LEXICAL)) mode = RUBRAVIEW_SORT_PATH_NATURAL;
    app->list_is_set = false;
    rubraview_fs_listing_t listing = { .entries = entries, .count = kept };
    app->source = rubraview_page_source_from_listing(app->arena, &listing, PROVEN_LIT("*"), mode, ascending);
    if (mode == RUBRAVIEW_SORT_RANDOM) source_shuffle(app);
    app->source_dir = dir;
    return app->source.page_count > 0;
}

bool open_folder(app_state_t *app, proven_u8str_view_t dir) {
    return open_folder_keeping(app, dir, PROVEN_LIT(""));
}

/* The folder being read, listed again — its order or its filters changed —
   and back on the file it was on. A set of files and a book are left alone. */
void folder_relist(app_state_t *app) {
    if (page_count(app) == 0 || app->list_is_set || app->source.archive_path.size > 0 ||
        app->source.kind != RUBRAVIEW_PAGE_SOURCE_FOLDER || app->source_dir.size == 0 || app->arc_job) return;
    int32_t at = current_page_index(app);
    proven_u8str_view_t reading = at >= 0 ? app_keep(app, app->source.pages[at].path) : PROVEN_LIT("");
    proven_u8str_view_t dir = app_keep(app, app->source_dir);
    if (!open_folder_keeping(app, dir, reading)) return;
    int32_t page = reading.size > 0 ? rubraview_page_source_find(&app->source, reading) : -1;
    finish_open(app, page > 0 ? (size_t)page : 0);
}

/* A playlist file (`.m3u8`, `.m3u`, `.rvlist`): its files, in its order.
   A path that is not whole is from the playlist's own folder. */
bool path_is_playlist(proven_u8str_view_t path) {
    return rubraview_glob_match_list(rubraview_path_basename(path), PROVEN_LIT(LIST_FILTER));
}

/* RV-157: a list's text as UTF-8 — a .pls or .m3u from a station's site is often in its country's code page,
   or UTF-16. Into the arena; empty when it cannot be read. */
/* The text decoded to UTF-8, malloc'd; NULL when it is UTF-8 already (a BOM is the parser's to pass over) or cannot
   be. Any thread (RV-158: a list fetched by a station's job). */
char *list_text_decode(proven_u8str_view_t raw, size_t *len) {
    size_t bom = 0;
    char tag[96];
    const char *lang = rubraview_pal_process_ui_language(tag, sizeof(tag)) ? rubraview_lang_pick(tag, LANG_PACKS, 5) : NULL;
    rubraview_textenc_t enc = rubraview_textenc_guess(rubraview_mem_view((const uint8_t*)raw.ptr, raw.size), lang, &bom);
    *len = 0;
    if (enc == RUBRAVIEW_TEXTENC_UTF8) return NULL;
    if (enc == RUBRAVIEW_TEXTENC_UTF16LE || enc == RUBRAVIEW_TEXTENC_UTF16BE)
        return rubraview_textenc_utf16_to_utf8(rubraview_mem_view((const uint8_t*)raw.ptr + bom, raw.size - bom), enc == RUBRAVIEW_TEXTENC_UTF16BE, len);
    return rubraview_pal_text_decode(rubraview_mem_view((const uint8_t*)raw.ptr + bom, raw.size - bom), rubraview_textenc_codepage(enc), len);
}

/* RV-255, RV-392 P2 (R438.6): a list file opened in place of what is open, read on the walk's thread (listwalk.c);
   what was being added to the list it replaces is called off. */
void open_playlist(app_state_t *app, proven_u8str_view_t path) {
    if (list_walk_adding(app)) osd_say(app, TU8("adding stopped: the list is as it was"));
    list_walk_drop(app);
    list_walk_then(app, &path, 1, &(list_then_t){ .what = LIST_THEN_LIST_FILE_OPEN, .close_picker = app->picker_open });
}

/* RV-255: "Add to the current list": a playlist's files after those being read (stations cannot be added). */
void playlist_add(app_state_t *app, proven_u8str_view_t path, bool close_picker) {
    list_walk_then(app, &path, 1, &(list_then_t){ .what = LIST_THEN_LIST_FILE_ADD, .close_picker = close_picker });
}

/* R438.6: what a list file's rows gave, on the UI thread: the kinds a list takes kept (the rest counted not found),
   a station's other addresses noted (RV-158), then opened in its order or its files added. */
void playlist_apply(app_state_t *app, const list_then_t *then, const list_file_got_t *got) {
    if (got->failed == 1) { osd_say(app, TU8("the playlist is empty or could not be read")); return; }
    if (got->failed == 2) { osd_say(app, TU8("the playlist names no file")); return; }
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, got->n ? got->n : 1, sizeof(rubraview_fs_entry_t));
    if (!proven_is_ok(res.err)) return;
    rubraview_fs_entry_t *kept = (rubraview_fs_entry_t *)(void *)res.value.ptr;
    size_t n = 0, missing = got->missing, stations = 0;
    for (size_t i = 0; i < got->n; ++i) {
        rubraview_fs_entry_t e = got->entries[i];
        bool station = is_station_path(e.path);
        if (!station && !path_is_list_row_kind(e.path)) { missing++; continue; }
        e.path = app_keep(app, e.path);
        e.name = station ? app_keep(app, e.name) : rubraview_path_basename(e.path);
        if (station) stations++;
        kept[n++] = e;
    }
    for (size_t i = 0; got->list && i < got->list->count; ++i)   /* RV-158: tried when it does not answer */
        if (is_station_path(got->list->entries[i].path)) station_alts_note(&got->list->entries[i]);
    if (n == 0) { osd_say(app, TU8("none of the playlist's files is there")); return; }
    if (then->what == LIST_THEN_LIST_FILE_ADD) {
        size_t k = 0;
        for (size_t i = 0; i < n; ++i) if (!is_station_path(kept[i].path)) kept[k++] = kept[i];
        if (k == 0) { osd_say(app, TU8("the playlist holds only stations: open it in place of the list")); return; }
        if (then->close_picker) app->picker_open = false;
        list_then_entries(app, kept, k, &(list_then_t){ .what = LIST_THEN_ADD, .capped = then->capped });
        return;
    }
    char line[128];
    if (stations > 0 && missing > 0) rubraview_fmt(line, sizeof(line), T("playlist: {} files and stations ({} stations), {} not found"), PROVEN_ARG((size_t)n), PROVEN_ARG((size_t)stations), PROVEN_ARG((size_t)missing));
    else if (stations > 0) rubraview_fmt(line, sizeof(line), T("playlist: {} files and stations ({} stations)"), PROVEN_ARG((size_t)n), PROVEN_ARG((size_t)stations));
    else if (missing > 0) rubraview_fmt(line, sizeof(line), T("playlist: {} files, {} not found"), PROVEN_ARG((size_t)n), PROVEN_ARG((size_t)missing));
    else rubraview_fmt(line, sizeof(line), T("playlist: {} files"), PROVEN_ARG((size_t)n));
    /* the viewer stayed usable while the list was read: what open_path asks first is asked again */
    if (app->arc_job) { osd_say(app, TU8("the archive is being written (Esc stops it)")); return; }
    if (!subs_may_leave(app)) return;
    if (then->close_picker) app->picker_open = false;
    proven_u8str_view_t path = app_keep(app, got->path);
    open_set_ordered(app, kept, n, cstr(line), true, PROVEN_LIT(""));
    if (then->capped) {
        char capped[128];
        rubraview_fmt(capped, sizeof(capped), T("only the first {} files are taken"), PROVEN_ARG(n));
        osd_say(app, cstr(capped));
    }
    if (page_count(app) > 0) {
        if (stations > 0) app->source_dir = rubraview_path_dirname(path);   /* a station has no folder: the list's own is where Rename and the rest look */
        recent_note(app, path);
    }
}

/* Finishes opening whichever source was just built: allocate the page
   table, apply any ComicInfo, lay out, and start the ring. */
void finish_open(app_state_t *app, size_t start_page) {
    media_close(app); /* the playing video belongs to the source being replaced */
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, page_count(app), sizeof(app_page_t));
    if (!proven_is_ok(res.err)) {
        app->source.page_count = 0;
        return;
    }
    app->pages = (app_page_t*)(void*)res.value.ptr;
    proven_sys_mem_set(app->pages, 0, page_count(app) * sizeof(app_page_t));
    app->layout_exempt = -1;       /* D-98: it named a page of the old source */
    app->pending_decode_count = 0; /* those indices named the old source's pages */

    app->page_cache = rubraview_lru_create(app->arena, page_count(app) + 8,
                                           app->cache_budget > 0 ? app->cache_budget : PAGE_CACHE_BUDGET);
    app->precache = rubraview_precache_create(app->jobs, &app->page_cache,
                                              page_count(app), ESTIMATED_PAGE_BYTES);
    /* Settings › Cache: how many pages are read ahead and kept behind. */
    app->precache.want_ahead = app->precache.lookahead = (size_t)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("cache"), PROVEN_LIT("lookahead")));
    app->precache.want_behind = app->precache.lookbehind = (size_t)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("cache"), PROVEN_LIT("lookbehind")));

    if (start_page >= page_count(app)) start_page = 0;
    ensure_page_loaded(app, (int32_t)start_page);
    /* the old source's spreads name none of these pages: two pages are paired from the page opened (RV-224) */
    app->layout.count = 0;
    app->spread_index = 0;
    app->layout_opts.anchor = (int32_t)start_page;
    rebuild_layout(app);

    /* §3.8.5: let the archive's own manifest set the reading direction
       and mark its covers before the first spread is chosen. */
    if (app->source.has_comicinfo && rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("comicinfo")) > 0.5) {
        rubraview_comicinfo_t info = rubraview_comicinfo_parse(app->arena, app->source.comicinfo_xml);
        proven_result_mem_mut_t infos_res =
            rubraview_arena_alloc_array(app->arena, page_count(app), sizeof(rubraview_page_info_t));
        if (proven_is_ok(infos_res.err)) {
            rubraview_page_info_t *infos = (rubraview_page_info_t*)(void*)infos_res.value.ptr;
            proven_sys_mem_set(infos, 0, page_count(app) * sizeof(rubraview_page_info_t));
            rubraview_comicinfo_apply(&info, &app->layout_opts, infos, page_count(app));
            app->comic_page_flags = infos;
            rebuild_layout(app);
        }
    }

    app->spread_index = spread_for_chosen_page(app, (int32_t)start_page);

    int32_t win_w = 0, win_h = 0;
    rubraview_pal_window_get_size(app->window, &win_w, &win_h);
    double scale = rubraview_pal_window_dpi_scale(app->window);
    bool strip_kept = app->filmstrip.visible;   /* the menu's toggle outlives a book */
    app->filmstrip = rubraview_filmstrip_create(page_count(app), FILMSTRIP_THUMB * scale, (double)win_w);
    app->filmstrip.visible = strip_kept;
    app->osd_size_page = -1;
    strip_cells_reset(app);
    app->strip_peek_until = 0.0;
    strip_follow(app, start_page);
    app->filmstrip.scroll_offset = app->strip_target;
    build_slides(app);
    update_precache(app);
    /* A file opened straight onto an animation: it plays from the start,
       not only once a page has been turned (found 2026-10-09, D-82). */
    animation_prepare(app);
    media_prepare(app);
    update_window_title(app);
    book_after_open(app);   /* RV-276: a book of the list, or the list again */
}

void open_path(app_state_t *app, proven_u8str_view_t path) {
    if (app->arc_job) { osd_say(app, TU8("the archive is being written (Esc stops it)")); return; }
    if (!subs_may_leave(app)) return;
    /* The path may be a picker listing's, which goes two folders later;
       the source keeps it (its folder, its archive's path). */
    path = app_keep(app, path);
    app_log(app, "open", path);   /* RV-256 */
    app->names_codepage = -1;   /* a code page chosen for one archive's names stays with it */
    if (rubraview_glob_match_list(rubraview_path_basename(path), PROVEN_LIT("*.cue"))) {
        proven_u8str_view_t audio = cue_audio_path(app, path);
        if (audio.size == 0) { osd_say(app, TU8("the cue sheet's audio file is not beside it")); return; }
        path = app_keep(app, audio);
    }
    if (is_station_path(path)) {   /* RV-157: an address given on its own (the command line): a list of one station */
        proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, 1, sizeof(rubraview_fs_entry_t));
        if (!proven_is_ok(res.err)) return;
        rubraview_fs_entry_t *one = (rubraview_fs_entry_t*)(void*)res.value.ptr;
        *one = (rubraview_fs_entry_t){ .name = rubraview_stream_display_name(path), .path = path };
        open_set_ordered(app, one, 1, TU8("live: an internet radio station"), true, PROVEN_LIT(""));
        return;
    }
    if (path_is_playlist(path)) { open_playlist(app, path); return; }   /* RV-106; R438.6: read on a thread, not asked about here */
    bool waited = rubraview_pal_net_is_remote(path) ||
                  rubraview_glob_match_list(rubraview_path_basename(path), PROVEN_LIT(ARCHIVE_FILTER));
    if (waited) app_wait_begin(app, T("Opening..."), path);
    rubraview_fs_entry_t entry;
    if (!rubraview_pal_fs_stat(app->arena, path, &entry)) { if (waited) app_wait_end(app); return; }

    /* Remember where the reader was in whatever was open before. */
    history_remember(app);

    bool opened = false;
    /* The path is spelt as the caller gave it — backslashes from the
       shell, '/' from a folder listing — so every lookup by it compares
       with rubraview_path_same, never byte for byte. */
    proven_u8str_view_t key = entry.path;

    app->folder_opened_kind = 0;
    iogov_rt_set_path(entry.path);
    iogov_rt_note_nav();
    app->nav_last_at = rubraview_pal_time_now_seconds();
    bool instant_single = false;
    proven_u8str_view_t instant_folder = PROVEN_LIT("");
    if (entry.is_directory) {
        opened = open_folder(app, entry.path);
        key = entry.path;
    } else if (rubraview_glob_match_list(rubraview_path_basename(entry.path), PROVEN_LIT(ARCHIVE_FILTER))) {
        opened = open_archive(app, entry.path);
    } else {
        /* `rubraview.exe test.jpg` has no directory part at all, and
           listing "" lists nothing. The folder it means is the one the
           command was run in. */
        proven_u8str_view_t folder = rubraview_path_dirname(entry.path);
        if (folder.size == 0) folder = PROVEN_LIT(".");
        /* RV-169: Show's numbers; an animated picture is a picture (its extension is among IMAGE_FILTER's). */
        proven_u8str_view_t base = rubraview_path_basename(entry.path);
        app->folder_opened_kind = rubraview_glob_match_list(base, PROVEN_LIT(IMAGE_FILTER)) ? 1
                                : rubraview_glob_match_list(base, PROVEN_LIT(VIDEO_FILTER)) ? 2
                                : rubraview_glob_match_list(base, PROVEN_LIT(AUDIO_FILTER)) ? 3
                                : rubraview_glob_match_list(base, PROVEN_LIT(TEXT_FILTER)) ? 4 : 0;   /* RV-253 */
        bool deep = g_cli_subfolders || rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("subfolders")) > 0.5;
        if (!deep && app->launch_page == 0 && open_from_cached_picker(app, folder, entry.path)) {
            /* RV-393/M2: reuse valid unfiltered picker listing with zero extra enumeration. */
            opened = true;
        } else if (!deep && app->launch_page == 0 && open_single_instant(app, folder, &entry)) {
            /* RV-393: show this file on Frame 1; enumerate siblings on a background thread. */
            opened = true;
            instant_single = true;
            instant_folder = app_keep(app, folder);
        } else {
            opened = open_folder_keeping(app, folder, entry.path);
        }
        key = folder;
    }
    if (!opened) { if (waited) app_wait_end(app); return; }
    recent_note(app, entry.path);

    /* §3.17.1: reopening something read before starts where it stopped,
       rather than dropping the reader back on page one. */
    size_t start_page = 0;
    const rubraview_history_entry_t *seen =
        rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("reading_history")) > 0.5
            ? rubraview_history_find(&app->history, key) : NULL;
    if (seen && rubraview_history_should_offer_resume(seen)) {
        /* Settings › Files › Offer to resume: off, it simply opens there. */
        app->resume_offer = rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("resume_prompt")) > 0.5;
        app->resume_page = seen->page;
        if ((size_t)seen->page < app->source.page_count) start_page = (size_t)seen->page;
    } else {
        app->resume_offer = false;
    }

    /* A file that was opened directly wins over the remembered spot. */
    if (!entry.is_directory && app->source.kind == RUBRAVIEW_PAGE_SOURCE_FOLDER) {
        int32_t named = rubraview_page_source_find(&app->source, entry.path);
        if (named >= 0) {
            start_page = (size_t)named;
            app->resume_offer = false;
        }
    }
    /* RV-207: a page chosen inside the archive in the open-file screen, now that the book is open */
    if (app->open_wanted_entry && app->source.kind != RUBRAVIEW_PAGE_SOURCE_FOLDER && app->open_wanted_archive &&
        rubraview_path_same(app->source.archive_path, proven_u8str_view_from_cstr(app->open_wanted_archive))) {
        const char *want = app->open_wanted_entry;
        size_t wn = proven_cstr_len(want);
        for (size_t i = 0; i < app->source.page_count; ++i) {
            proven_u8str_view_t name = app->source.pages[i].name;
            bool same = name.size == wn;
            for (size_t k = 0; same && k < wn; ++k)
                same = name.ptr[k] == (proven_byte_t)want[k] || (rubraview_path_is_sep(name.ptr[k]) && rubraview_path_is_sep(want[k]));
            if (!same) continue;
            start_page = i;
            app->resume_offer = false;
            break;
        }
    }
    rubraview_free(app->open_wanted_archive);
    rubraview_free(app->open_wanted_entry);
    app->open_wanted_archive = app->open_wanted_entry = NULL;
    /* --page=N (a restart asks for the page it was on): that page of a book, and no offer to resume; a folder's file is named itself. */
    if (app->launch_page > 0) {
        if (app->source.kind != RUBRAVIEW_PAGE_SOURCE_FOLDER && (size_t)(app->launch_page - 1) < app->source.page_count) {
            start_page = (size_t)(app->launch_page - 1);
            app->resume_offer = false;
        }
        app->launch_page = 0;
    }

    finish_open(app, start_page);
    if (instant_single) {
        (void)folder_list_start(app, instant_folder, entry.path);
    }
    if (waited) app_wait_end(app);
}

/* §3.8.1 point 4: reaching the end of a volume continues into the next
   archive in the same directory. */
bool open_sibling_archive(app_state_t *app, bool forward) {
    if (app->source.archive_path.size == 0 || app->source_dir.size == 0) return false;

    rubraview_fs_listing_t listing = rubraview_pal_fs_list_dir(app->arena, app->source_dir);
    proven_u8str_view_t next = rubraview_page_source_sibling_archive(app->arena, &listing,
                                                          app->source.archive_path, forward);
    if (next.size == 0) return false;
    if (!subs_may_leave(app)) return true;   /* held: it said why */
    open_path(app, next);
    if (!forward && app->layout.count > 1) go_to_spread(app, app->layout.count - 1);   /* going back: its last page */
    return true;
}

/* The folder beside this one, after or before it, that has something to show (owner, 2026-10-14). */
bool open_sibling_folder(app_state_t *app, bool forward) {
    proven_u8str_view_t dir = app->source_dir;
    if (dir.size == 0) return false;
    proven_u8str_view_t parent = rubraview_path_dirname(dir);
    if (parent.size == 0 || rubraview_path_same(parent, dir)) return false;
    rubraview_fs_listing_t listing = rubraview_pal_fs_list_dir(app->arena, parent);
    proven_u8str_view_t beside[64];
    size_t n = rubraview_page_source_sibling_folders(app->arena, &listing, dir, forward, beside, 64);
    for (size_t i = 0; i < n; ++i) {
        rubraview_fs_listing_t inside = rubraview_pal_fs_list_dir(app->arena, beside[i]);
        bool shows = false;
        for (size_t k = 0; k < inside.count && !shows; ++k) {
            shows = !inside.entries[k].is_directory && path_is_listed_kind(inside.entries[k].path);
        }
        if (!shows) continue;   /* empty, or nothing the viewer opens: the one after it */
        if (!subs_may_leave(app)) return true;
        open_path(app, beside[i]);
        if (!forward && app->layout.count > 1) go_to_spread(app, app->layout.count - 1);
        char line[400];
        proven_u8str_view_t name = rubraview_path_basename(beside[i]);
        int m = rubraview_fmt(line, sizeof(line), forward ? T("next folder: {}") : T("previous folder: {}"), PROVEN_ARG(rubraview_bytes_view(name.ptr, (int)(name.size < 300 ? name.size : 300))));
        if (m > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)m < sizeof(line) ? (size_t)m : sizeof(line) - 1 });
        return true;
    }
    return false;
}
