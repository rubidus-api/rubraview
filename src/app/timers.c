/*
 * The per-frame timers (RV-163, D-197: moved from main.c as it was).
 */
#include <math.h>
#include "app.h"

/* ---- per-frame timers ---- */

void tick_timers(app_state_t *app, double dt) {
    {   /* RV-206: the side the pointer is at, and since when: its column shows after RUBRAVIEW_EDGE_COLUMN_DELAY */
        int32_t side = (int32_t)edge_nav_side(app, app->pointer_x, app->pointer_y);
        if (side != app->edge_side) { app->edge_side = side; app->edge_since = rubraview_pal_time_now_seconds(); }
    }
    navbox_tick(app);   /* RV-277 */
    lyricsnet_poll(app);   /* RV-323: an answer from LRCLIB, or the .lrc saved in Notepad */
    ffmpegget_poll(app);   /* RV-341: FFmpeg being fetched */
    shuffle_note_screen(app);   /* RV-288: the page on screen into the shuffle's history, however it came */
    rubraview_osd_tick(&app->osd, dt);
    hdr_screen_tick(app, dt);   /* RV-153 */
    media_stopped_tick(app);    /* RV-176 */
    picker_hold_tick(app);   /* 1.22.0 */
    view_hold_tick(app);     /* 1.25.0 */
    /* Where the pointer is now, not where it last moved — the same reason
       as the boxes below: a pointer resting on the titlebar must keep it. */
    /* With Windows' own title bar (Settings › General › Frameless window off) ours stays away. */
    if (app->frameless && !app->chrome_hidden) rubraview_titlebar_pointer_moved(&app->titlebar, app->pointer_y);
    else app->titlebar.shown = false;
    if (app->frameless && !app->chrome_hidden && app->menubox.headless && app->menubox.state != RUBRAVIEW_BOX_COLLAPSED) {
        app->titlebar.shown = true;   /* the bar stays while its menu is open (owner, 2026-10-15) */
        app->titlebar.idle_seconds = 0.0;
    }
    if (app->frameless && !app->chrome_hidden &&
        (app->picker_open || app->tmenu_open || (app->rename_active && app->rename_inplace && !app->rename_is_picker) ||   /* RV-293 E3: the name typed there */
         rubraview_settings_get(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("titlebar_pinned")) > 0.5)) {
        app->titlebar.shown = true;   /* 1.20.0: pinned; 1.24.0: and always over the open-file screen */
        app->titlebar.idle_seconds = 0.0;
    }
    {   /* 1.24.0: the window's title follows the open-file screen's folder, and goes back when it closes */
        uint64_t key = app->picker_open ? 1469598103934665603ull : 0;
        for (size_t i = 0; app->picker_open && i < app->picker_dir.size; ++i) key = (key ^ (unsigned char)app->picker_dir.ptr[i]) * 1099511628211ull;
        if (key != app->title_key) { app->title_key = key; update_window_title(app); }
    }
    rubraview_titlebar_tick(&app->titlebar, dt);
    rubraview_transition_tick(&app->transition, dt);
    animation_tick(app, dt);

    if (!app->picker_open) app->notice_history = false;   /* R415.2: the list is the file browser's */
    if (app->notice_seconds > 0.0) {
        /* A frame that waited on a long act (a save, a decode) must not
           spend the notice that act just raised before it is drawn. */
        app->notice_seconds -= dt > 0.25 ? 0.25 : dt;
        if (app->notice_seconds < 0.0) app->notice_seconds = 0.0;
    }

    double grace = 0.5; /* §3.6.3 */
    /* Where the pointer *is*, not where it last moved: a pointer resting
       on a box must hold it open. Pointer events stop arriving the moment
       the mouse stops, and the box used to fold up under it half a second
       later. */
    rubraview_tile_metrics_t box_metrics =
        tile_metrics(rubraview_pal_window_dpi_scale(app->window));
    rubraview_box_pointer(&app->toolbox, &box_metrics, app->pointer_x, app->pointer_y);
    rubraview_box_pointer(&app->menubox, &box_metrics, app->pointer_x, app->pointer_y);
    char hint_scratch[320];
    {
        /* RV-116: resting on a box's anchor, pin, grip or seek bar says what they do */
        rubraview_tile_metrics_t base = tile_metrics(rubraview_pal_window_dpi_scale(app->window));
        bool free_pointer = app->pointer_inside && !app->box_drag && !app->box_sizing && !app->ctx_open && !app->slidepop_open;
        proven_u8str_view_t hint = free_pointer && !app->picker_open ? rubraview_box_hint(&app->menubox, &base, app->pointer_x, app->pointer_y) : PROVEN_LIT("");
        const char *keys_of = NULL;   /* the owner (2026-10-18): every tooltip with its keys; the menu box is gone (1.21.0) */
        if (hint.size == 0 && free_pointer && !app->picker_open) {   /* R386: the boxes are not on the open-file screen */
            hint = rubraview_box_hint(&app->toolbox, &base, app->pointer_x, app->pointer_y);
            keys_of = rubraview_rect_contains(rubraview_box_pin_rect(&app->toolbox, &base), app->pointer_x, app->pointer_y) ? "toggle_toolbox_pin" : "toggle_toolbox";
        }
        if (hint.size > 0 && keys_of) hint = hint_with_keys(app, cstr(keys_of), (const char *)hint.ptr, hint_scratch, sizeof(hint_scratch));
        if (hint.size == 0 && free_pointer && app->titlebar.shown) {   /* 1.25.0: every title bar button says what it does */
            int32_t bw = 0, bh = 0;
            rubraview_pal_window_get_size(app->window, &bw, &bh);
            static const struct { rubraview_titlebar_button_t b; const char *action, *words; } TIPS[] = {
                { RUBRAVIEW_TITLEBAR_MENU, "", N_("Menu") },
                { RUBRAVIEW_TITLEBAR_SETTINGS, "open_settings", N_("Settings") },
                { RUBRAVIEW_TITLEBAR_BARPIN, "toggle_titlebar_pin", N_("Keep the title bar shown") },
                { RUBRAVIEW_TITLEBAR_HIDE, "hide_boxes", N_("Hide the title bar and the Floating Icon Group") },
                { RUBRAVIEW_TITLEBAR_PIN, "toggle_always_on_top", N_("Always on top") },
                { RUBRAVIEW_TITLEBAR_FULLSCREEN, "toggle_fullscreen", N_("Full screen") },
                { RUBRAVIEW_TITLEBAR_MINIMIZE, "", N_("Minimise") },
                { RUBRAVIEW_TITLEBAR_MAXIMIZE, "toggle_maximize", N_("Maximise, or back to a window") },
                { RUBRAVIEW_TITLEBAR_RESIZE, "", N_("Drag to size the window") },
                { RUBRAVIEW_TITLEBAR_CLOSE, "quit", N_("Close Rubraview") },
            };
            rubraview_titlebar_button_t over = rubraview_titlebar_hit(&app->titlebar, app->pointer_x, app->pointer_y, (double)bw);
            for (size_t k = 0; k < sizeof(TIPS) / sizeof(TIPS[0]) && hint.size == 0; ++k) {
                if (TIPS[k].b != over) continue;
                hint = TIPS[k].action[0] ? hint_with_keys(app, cstr(TIPS[k].action), rubraview_tr(TIPS[k].words), hint_scratch, sizeof(hint_scratch))
                                         : cstr(rubraview_tr(TIPS[k].words));
            }
        }
        if (hint.size == 0 && !app->picker_open && app->pointer_inside && app->toolbox.state != RUBRAVIEW_BOX_COLLAPSED &&
            app->toolbox.state != RUBRAVIEW_BOX_DETACHED && !app->ctx_open && !app->slidepop_open) {
            /* the layout's icon says which it is, as words, when the pointer rests on it (owner, 2026-10-14) */
            int32_t tile = rubraview_box_tile_at(&app->toolbox, &base, app->pointer_x, app->pointer_y);
            if (tile >= 0 && tile < app->toolbox_tile_count && proven_u8str_view_eq(app->toolbox_tiles[tile].action, PROVEN_LIT("toggle_layout"))) {
                hint = hint_with_keys(app, PROVEN_LIT("toggle_layout"), layout_said(rubraview_layout_choice_of(app->layout_opts.mode, app->layout_opts.direction)),
                                      hint_scratch, sizeof(hint_scratch));
            }
            if (tile >= 0 && tile < app->toolbox_tile_count && proven_u8str_view_eq(app->toolbox_tiles[tile].action, PROVEN_LIT("fit_cycle"))) {
                /* the fit it is in, in words (owner, 2026-10-15), and its keys */
                hint = hint_with_keys(app, cstr(fit_action_of(app->fit_mode)), rubraview_fit_tile_hint(app->fit_mode), hint_scratch, sizeof(hint_scratch));
            }
            if (tile >= 0 && tile < app->toolbox_tile_count && proven_u8str_view_eq(app->toolbox_tiles[tile].action, PROVEN_LIT("media_volume"))) {
                /* RV-237: resting on the volume says it */
                bool muted = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("mute")) > 0.5;
                int n = rubraview_fmt(hint_scratch, sizeof(hint_scratch), muted ? T("Volume {}% (muted)") : T("Volume {}%"), PROVEN_ARG(volume_percent(app)));
                if (n > 0) hint = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)hint_scratch, .size = (size_t)n };
            }
            if (hint.size == 0 && tile >= 0 && tile < app->toolbox_tile_count) {
                const char *said = rubraview_action_hint(app->toolbox_tiles[tile].action);
                hint = hint_with_keys(app, app->toolbox_tiles[tile].action, said, hint_scratch, sizeof(hint_scratch));
            }
        }
        if (hint.size == 0 && !app->picker_open && app->pointer_inside && app->menubox.state != RUBRAVIEW_BOX_COLLAPSED && !app->ctx_open) {
            /* A menu item whose name does not explain itself says what it does (owner, 2026-10-15: Crisp, Grid). */
            int32_t tile = rubraview_box_tile_at(&app->menubox, &base, app->pointer_x, app->pointer_y);
            const rubraview_menu_item_t *item = tile >= 0 ? rubraview_menu_item_at(&app->menu, tile) : NULL;
            const char *said = item ? rubraview_action_hint(item->action) : NULL;
            if (item) hint = hint_with_keys(app, item->action, said, hint_scratch, sizeof(hint_scratch));
        }
        if (hint.size == 0 && app->picker_open && app->pointer_inside && !app->ctx_open && !app->favpop_open && !app->rename_active) {
            int32_t pw = 0, ph = 0;
            rubraview_pal_window_get_size(app->window, &pw, &ph);
            double dpi = rubraview_pal_window_dpi_scale(app->window);
            if (!app->picker_in_book && pal_rect_has(picker_nav_rect(app, dpi, PICKER_NAV_REFRESH), app->pointer_x, app->pointer_y)) {   /* R386 */
                int n = rubraview_fmt(hint_scratch, sizeof(hint_scratch), "{} (F5)", PROVEN_ARG(T("Refresh")));
                if (n > 0) hint = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)hint_scratch, .size = (size_t)n };
            }
            rubraview_hstrip_t strip = picker_tools_strip(app, dpi, (double)pw);   /* R387: the tools with no words */
            if (app->pointer_x >= strip.view_x && app->pointer_x < strip.view_x + strip.view_w) {
                const char *say = NULL;
                if (pal_rect_has(picker_tool_rect(app, PICKER_TOOL_ALL, dpi), app->pointer_x, app->pointer_y)) say = T("Tick everything here, or nothing (Ctrl+A)");
                else if (pal_rect_has(picker_tool_rect(app, PICKER_TOOL_FIT, dpi), app->pointer_x, app->pointer_y)) say = T("Fit every column to the window");
                else if (picker_can_favorite_current(app) && pal_rect_has(picker_tool_half(app, PICKER_TOOL_FAVS, 0, dpi), app->pointer_x, app->pointer_y))
                    say = rubraview_favorites_contains(&app->favorites, app->picker_dir) ? T("Take this folder out of the favourites (Ctrl+D)")
                                                                                        : T("Add this folder to the favourites (Ctrl+D)");
                else if (pal_rect_has(picker_tool_half(app, PICKER_TOOL_FAVS, 1, dpi), app->pointer_x, app->pointer_y)) say = T("Favourites");
                else if (pal_rect_has(picker_tool_half(app, PICKER_TOOL_FIRST, 0, dpi), app->pointer_x, app->pointer_y)) say = T("Folders first");
                else if (pal_rect_has(picker_tool_half(app, PICKER_TOOL_FIRST, 1, dpi), app->pointer_x, app->pointer_y)) say = T("Files first");
                else if (pal_rect_has(picker_tool_rect(app, PICKER_TOOL_SORT_DIR, dpi), app->pointer_x, app->pointer_y) ||
                         pal_rect_has(picker_tool_rect(app, PICKER_TOOL_SORT, dpi), app->pointer_x, app->pointer_y)) {   /* R387.1: said here, not by a message */
                    int key = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort"))) - 1;
                    bool desc = rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("picker_sort_desc")) > 0.5;
                    int k = rubraview_fmt(hint_scratch, sizeof(hint_scratch), T("by {}, {}"),
                                          PROVEN_ARG(rubraview_picker_sort_name((rubraview_picker_sort_key_t)(key < 0 ? 0 : key))), PROVEN_ARG(desc ? T("Falling") : T("Rising")));
                    if (k > 0) hint = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)hint_scratch, .size = (size_t)k };
                }
                int n = say ? rubraview_fmt(hint_scratch, sizeof(hint_scratch), "{}", PROVEN_ARG(say)) : 0;
                if (n > 0) hint = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)hint_scratch, .size = (size_t)n };
            }
            rubraview_pal_rect_t edit_r = picker_path_edit_rect(dpi, (double)pw, picker_top(app));
            if (pal_rect_has(edit_r, app->pointer_x, app->pointer_y)) {
                int n = rubraview_fmt(hint_scratch, sizeof(hint_scratch), "{} (Ctrl+L)", PROVEN_ARG(T("Edit path")));
                if (n > 0) hint = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)hint_scratch, .size = (size_t)n };
            }
        }
        /* Kept in the app's own buffer, so it is the same text however it was made. */
        if (hint.size >= sizeof(app->hint_text)) hint.size = sizeof(app->hint_text) - 1;
        if (hint.size != app->hint.size || proven_sys_mem_cmp(hint.ptr, app->hint_text, hint.size) != 0) {
            proven_sys_mem_move(app->hint_text, hint.ptr, hint.size);
            app->hint_text[hint.size] = '\0';
            app->hint = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)app->hint_text, .size = hint.size };
            app->hint_since = rubraview_pal_time_now_seconds();
        }
    }
    rubraview_box_tick(&app->toolbox, dt, grace);
    rubraview_box_tick(&app->menubox, dt, grace);
    /* However it was opened, the menu opens at its root, Recent as it is now. */
    if (rubraview_box_just_opened(&app->menubox, &app->menubox_was_open)) menu_rebuild(app);

    if (app->slideshow_running) {
        /* §3.2.5: the pointer goes away over the slides only — not while something is open to be
           pointed at (the slide show's settings, a list, a box, the settings window). */
        bool pointing = app->slidepop_open || app->ctx_open || settings_any_open(app) || app->panel.open || app->listwin.open ||
                        app->sub_list_open || app->menubox.state != RUBRAVIEW_BOX_COLLAPSED ||
                        (app->toolbox.state != RUBRAVIEW_BOX_COLLAPSED && app->toolbox.state != RUBRAVIEW_BOX_DETACHED);
        if (pointing) {
            if (rubraview_cursor_hide_notify_motion(&app->cursor)) rubraview_pal_window_set_cursor_visible(app->window, true);
        } else if (rubraview_cursor_hide_tick(&app->cursor, dt)) {
            rubraview_pal_window_set_cursor_visible(app->window, false);
        }
        /* What the slide show steps through is what is on screen (owner, 2026-10-14: it skipped files):
           the spreads as they are now, from the one shown, timed from when it is drawn. */
        slides_follow_screen(app);
        rubraview_slideshow_event_t event = slide_ready(app) ? rubraview_slideshow_tick(&app->slideshow, app->slides, dt)
                                                             : RUBRAVIEW_SLIDESHOW_NONE;
        bool shuffled = repeat_mode(app) == RUBRAVIEW_REPEAT_SHUFFLE && page_count(app) > 1;   /* RV-288: the slides in the shuffle */
        if (event == RUBRAVIEW_SLIDESHOW_ADVANCED || (shuffled && event == RUBRAVIEW_SLIDESHOW_ENDED)) {
            app->subs_leave_unasked = true;
            if (!shuffled || !shuffle_step(app, +1)) go_to_spread(app, app->slideshow.current_index);
            app->subs_leave_unasked = false;
        } else if (event == RUBRAVIEW_SLIDESHOW_ENDED) {
            app->slideshow_running = false;
            rubraview_pal_window_set_cursor_visible(app->window, true);
        }
    }
}
