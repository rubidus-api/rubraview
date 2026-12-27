/*
 * A pass of the viewer's loop: the boxes fitted to the window before the events, then the other windows'
 * queues, the timers and the polls, whether to draw, and the wait (RV-163, D-198: cut from wWinMain, its
 * lines as they were, `app.` read as `app->` and the loop's clock as `fc->`).
 */
#include "app.h"

void frame_fit_boxes(app_state_t *app) {
    /* RFC-0002 §4: the boxes open inside the window, whatever its size now. */
    int32_t view_w = 0, view_h = 0;
    rubraview_pal_window_get_size(app->window, &view_w, &view_h);
    app->toolbox.view_width = app->menubox.view_width = (double)view_w;
    app->toolbox.view_height = app->menubox.view_height = (double)view_h;
    /* With our own title bar the menu is its ☰'s, under the bar; with Windows' frame the M box stays. */
    app->menubox.headless = true;   /* 1.21.0: no M box either; the menu lives in the right click */
    if (app->menubox.headless) {
        app->menubox.anchor_x = 0.0;
        app->menubox.anchor_y = app->titlebar.height;
        app->menubox.pinned = false;   /* no pin: it folds as a menu does */
    }
    /* RV-400: a box by its anchor, or a bar along the bottom over the information bar */
    bool bar = rubraview_settings_get(&app->settings, PROVEN_LIT("ui"), PROVEN_LIT("toolbox_style")) > 0.5;
    if (!app->toolbox_bar_known) app->toolbox.bar = bar;   /* as it was left: pinned or not is layout.ini's */
    app->toolbox_bar_known = true;
    rubraview_box_set_bar(&app->toolbox, bar);
    app->toolbox.bar_gap = app->osd.always_on ? 28.0 * rubraview_pal_window_dpi_scale(app->window) : 0.0;
    boxes_place(app);
    rubraview_tile_metrics_t side_metrics = tile_metrics(rubraview_pal_window_dpi_scale(app->window));
    rubraview_box_keep_side(&app->toolbox, &side_metrics);
    rubraview_box_keep_side(&app->menubox, &side_metrics);
    aspect_refresh(app);   /* the orientation, the edit panel or the custom pair may have changed */
}

/* RV-215 (D-248): the information window's Live rows, a second at a time. */
void live_start(app_state_t *app) {
    app->stats_since = rubraview_pal_time_now_seconds();
    app->stats_frames = app->stats_dropped = app->stats_taken = app->stats_shown = 0;
    app->stats_passes = app->stats_frame_waits = 0;
    app->stats_worst = app->stats_draw = app->stats_present = app->stats_media = app->stats_late = 0.0;
    app->stats_read_known = rubraview_pal_process_read_bytes(&app->stats_read_from);
    rubraview_filmcache_stats_t cs;
    rubraview_pal_filmcache_stats(&cs);
    app->stats_copy_from = cs.from_copy;
    app->stats_network_from = cs.from_source;
    app->stats_memory_from = cs.from_memory;
    app->live = (rubraview_live_t){ .fine_timer = app->stats_fine };
}

/* The film's own rate: its size over its length, the size read once a film. */
static double live_film_bits(app_state_t *app) {
    int32_t page = app->media_page;
    if (!app->media || page < 0 || (size_t)page >= page_count(app) || !(app->media_info.duration_seconds > 0.0)) return 0.0;
    if (app->stats_size_page != page) {
        app->stats_size_page = page;
        app->stats_size_bytes = 0;
        proven_u8str_view_t path = app->source.pages[page].path;
        rubraview_fs_entry_t entry;
        if (path.size == 0) app->stats_size_bytes = rubraview_page_source_entry_size(&app->source, (size_t)page);
        else if (rubraview_pal_fs_stat(app->arena, path, &entry)) app->stats_size_bytes = entry.size_bytes;
    }
    return (double)app->stats_size_bytes * 8.0 / app->media_info.duration_seconds;
}

static void live_second(app_state_t *app, double now) {
    uint64_t read = 0;
    bool known = app->stats_read_known && rubraview_pal_process_read_bytes(&read) && read >= app->stats_read_from;
    bool film = app->media && app->media_info.has_video && !app->media_paused;
    app->live = (rubraview_live_t){
        .seconds = now - app->stats_since, .frames = app->stats_frames, .slowest = app->stats_worst,
        .draw = app->stats_draw > 0.0 ? app->stats_draw : 0.0, .present = app->stats_present,
        .film = film, .shown = app->stats_shown, .dropped = app->stats_dropped,
        .taken = app->stats_taken, .taking = app->stats_media, .late = app->stats_late,
        .ready = film ? (uint32_t)rubraview_pal_media_frames_ready(app->media) : 0,
        .read_known = known, .read_bytes = known ? read - app->stats_read_from : 0,
        .film_bits = film ? live_film_bits(app) : 0.0, .fine_timer = app->stats_fine,
        .resample = film ? app->media_resample : 1.0, .refresh_hz = film ? app->media_refresh_hz : 0.0,   /* D-271 */
        .frame_rate = film ? app->media_info.frame_rate : 0.0,
        .passes = app->stats_passes, .frame_waits = app->stats_frame_waits,   /* RV-273 */
    };
    rubraview_filmcache_stats_t cs;   /* RV-216 */
    rubraview_pal_filmcache_stats(&cs);
    app->live.cached = cs.open && cs.blocks > 0;
    app->live.from_copy = cs.from_copy >= app->stats_copy_from ? cs.from_copy - app->stats_copy_from : 0;
    app->live.from_network = cs.from_source >= app->stats_network_from ? cs.from_source - app->stats_network_from : 0;
    app->live.copy_filled = cs.filled;
    app->live.copy_blocks = cs.blocks;
    app->live.memory_held = app->media ? cs.memory_held : 0;   /* RV-261 */
    app->live.memory_room = app->media ? cs.memory_room : 0;
    app->live.from_memory = cs.from_memory >= app->stats_memory_from ? cs.from_memory - app->stats_memory_from : 0;
    rubraview_live_t keep = app->live;
    live_start(app);
    app->live = keep;
}

/* RV-273: RUBRAVIEW_WAIT_OLD keeps the 4 ms yield while a film plays alone, to compare (the Wake-ups row) */
static bool wait_old(void) {
    static int known;   /* 0 not read, 1 no, 2 yes */
    if (!known) {
        char value[4];
        known = GetEnvironmentVariableA("RUBRAVIEW_WAIT_OLD", value, (DWORD)sizeof value) > 0 ? 2 : 1;
    }
    return known == 2;
}

void frame_tick(app_state_t *app, frame_clock_t *fc, size_t handled) {
    /* §3.22 / D-13: the settings window's own queue. Polling the main
       window pumped the thread's messages into it. */
    handled += shell_requests_pump(app);
    handled += book_pump(app);   /* RV-276 */
    handled += settings_pump(app);
    handled += help_pump(app);
    handled += info_pump(app);
    handled += log_pump(app);   /* RV-256 */
    handled += props_pump(app);   /* RV-281 */
    handled += extractwin_pump(app);   /* RV-272 */
    handled += clash_pump(app);   /* RV-258 */
    handled += dupwin_pump(app);  /* RV-351 */
    rating_pump(app);   /* RV-333 */
    text_entry_pump(app);   /* R398 */
    exif_pump(app);     /* RV-336 */
    handled += filejob_pump(app);
    handled += choose_pump(app);   /* RV-314: the choosing windows' answers */
    handled += arc_fetch_poll(app);   /* R447 */
    arcadd_poll(app);   /* RV-260 */
    handled += picker_places_take(app);   /* R437.8 */
    if (app->picker_read) { picker_read_poll(app); if (!app->picker_read) handled++; }   /* RV-392: a folder read on its thread */
    if (app->view_read) { view_read_poll(app); if (!app->view_read) handled++; }        /* RV-392 P3: what the viewer opens */
    if (app->list_walk) { list_walk_poll(app); if (!app->list_walk) handled++; }        /* RV-392 P2: what the list is given */
    handled += explorer_apps_poll(app);   /* RV-308 */
    view_orientation_follow_edit(app);   /* RV-265 */
    card_watch(app);   /* RV-265 (R296): a card for what the window has left closes */
    handled += mini_pump(app);
    handled += files_pump(app);
    handled += fontpick_pump(app);
    handled += edit_pump(app);
    handled += batch_pump(app);   /* RV-194 */
    handled += subs_pump(app);

    if (app->needs_relayout) {
        int32_t page = current_page_index(app);
        rebuild_layout(app);   /* the spread on screen kept (RV-224) */
        if (page >= 0 && current_page_index(app) != page) {
            /* D-98: the page that was on screen is left out now: the one in its place is prepared as a turn would. */
            animation_prepare(app);
            media_prepare(app);
            update_window_title(app);
        }
    }
    if (strip_active(app)) {
        /* Whatever panned the page up or down — a drag, a touch, a key —
           moved the strip; with nothing to move, this keeps it inside its ends. */
        double dy = app->pan_y;
        app->pan_y = 0.0;
        strip_scroll_by(app, -dy);
    }

    double now = rubraview_pal_time_now_seconds();
    double dt = now - app->last_frame_seconds;
    if (dt < 0.0) dt = 0.0;
    app->last_frame_seconds = now;
    tick_timers(app, dt);
    scrollbar_tick(app);   /* RV-170: a scroll bar's track or button held goes on */
    sub_tile_result(app, rubraview_tap_tick(&app->sub_tap, now));   /* D-33: a tap decided, or a hold */
    if (rubraview_seekfan_tick(&app->seekfan, now)) app->toolbox_window_drawn = 0.0;   /* held: its choices open */
    /* D-34: thumbnails for the picker's tiles, a few a pass; given back when it closes. */
    shape_step(app);   /* RV-192: sizes being read for Shape */
    if (app->picker_open) {
        picker_thumbs_step(app);
    } else if (app->picker_thumbs) {
        app->picker_thumbs_arrived = false;
        picker_thumbs_free(app);
        app->picker_generation++;   /* what is still being made is for nobody */
        if (app->thumbs) rubraview_pal_thumbs_generation(app->thumbs, app->picker_generation);
    }
    strip_step(app, dt);   /* the wheel's strip: slide, fade, thumbnails */
    tiles_take_all(app);   /* D-40 */
    /* RV-393: land ready decodes, spliced siblings, and remote subtitles before rendering this frame. */
    folder_list_poll(app);
    if (!app->source_folder_pending) media_end_resume(app);   /* RV-402 */
    subtitle_job_poll(app);
    subtitle_wait_poll(app);
    iogov_rt_follow(app);
    /* The summary of the scene names the spread's pages only: a page further down the strip is drawn because it came. */
    if (decodepool_take(app, 2)) app->media_new_picture = true;
    save_job_poll(app, false);
    area_poll(app, false);   /* RV-334 */
    apply_all_poll(app, false);
    if (app->edit_reopen_at > 0 && app->edit_after[0]) {
        /* RV-270: the frame loop is over: the saved frame opened as a file is (its folder's pictures, it on
           screen). Not the folder opened again on it: opened from a film, the folder lists films, and the frame
           was never among them, so the film came back instead (and closed under the frame loop, 1.40.1's crash). */
        app->edit_reopen_at = 0;
        open_path(app, app_keep(app, cstr(app->edit_after)));
    }
    if (app->edit_after[0]) {   /* a film's frame saved for Edit: opened once it is on screen */
        int32_t page = current_page_index(app);
        if (page >= 0 && app->pages[page].loaded && rubraview_path_same(app->source.pages[page].path, cstr(app->edit_after))) {
            app->edit_after[0] = '\0';
            if (!edit_panel_open(app)) panel_open_edit(app);
        }
    }
    arc_job_poll(app, false);
    archwork_poll(app, false);   /* RV-207 */
    undo_job_poll(app);          /* RV-378 */
    dragout_poll(app, false);    /* RV-223 */
    basketarc_poll(app, false);  /* RV-320 */
    page_job_poll(app);
    print_ask_poll(app);   /* R467.2 */
    arena_refill(app);
    memory_watch(app, rubraview_pal_time_now_seconds());
    if (app->media_skip_pending) {
        /* D-9: the file nothing could open was reported; move past it. */
        app->media_skip_pending = false;
        next_spread(app);
    }
    station_job_poll(app);
    film_ahead_poll(app);      /* RV-261 */
    station_title_poll(app);   /* RV-158 */
    gmic_list_poll(app);   /* RFC-0009 C */
    double media_from = rubraview_pal_time_now_seconds();
    bool had_new = app->media_new_picture;
    media_tick(app);
    {
        bool video_on = app->media && app->media_info.has_video;
        iogov_rt_set_media_state(video_on && !app->media_paused, video_on && !app->media_has_frame);
    }
    if (app->info_open && app->media_new_picture && !had_new) {   /* RV-215: a picture taken in this pass */
        app->stats_media += rubraview_pal_time_now_seconds() - media_from;
        app->stats_taken++;
    }
    bgm_tick(app);

    /* Redraw only while something can change on screen. Without a
       GPU, Direct2D rasterises on the CPU, and a loop that redrew
       the same still image kept two cores busy doing it. */
    /* D-82: an animation is paced as a film is — a frame when it has a
       new picture, not on every pass (VM, 2026-10-09: every pass kept
       two cores busy on a GIF and the keys waited behind it). */
    bool media_playing = (app->media && !app->media_paused) || (anim_plays(app) && !app->animation.paused);
    text_tick(app, now);   /* RFC-0005: auto-scroll moves by the time since the last pass */
    /* D-154: two copies with two Windows 11 menus, said once (ever). */
    if (!app->copies_told && (app->packaged || app->other_copies.store) && app->other_copies.msi_menu) {
        app->copies_told = true;
        if (rubraview_settings_get(&app->settings, PROVEN_LIT("shell"), PROVEN_LIT("told_twice")) < 0.5) {
            rubraview_settings_set(&app->settings, PROVEN_LIT("shell"), PROVEN_LIT("told_twice"), 1.0);
            osd_say(app, TU8("Rubraview is installed twice (MSI and Store): Windows 11's menu shows two; Settings › Explorer says what to do"));
        }
    }
    bool others_moving = app->slideshow_running || text_moving(app) ||
                         app->notice_seconds > 0.0 || app->pending_decode_count > 0 ||
                         app->rename_active ||   /* the caret blinks (owner, 2026-09-23) */
                         app->picker_read || app->view_read || app->list_walk ||   /* RV-392: the reading card counts on */
                         rubraview_tap_waiting(&app->sub_tap) ||   /* D-33: a tap or a hold being decided */
                         app->seekfan.down ||                      /* a seek button held: its choices open and light up */
                         scrollbar_held(app) ||                    /* RV-170: a scroll bar held goes on moving its list */
                         app->subbox.dragging != RUBRAVIEW_SUBBOX_NONE ||
                         app->picker_thumbs_arrived ||   /* D-34: a picture came in; the thread wakes the loop */
                         app->strip_arrived ||           /* a strip thumbnail came in */
                         (!app->filmstrip.visible && strip_shown(app) > 0.0) ||   /* the wheel's strip is up or fading */
                         app->filmstrip.scroll_offset != app->strip_target ||      /* it slides */
                         app->tiles_arrived;             /* D-40: a sharper tile came in */
    if (handled > 0) { fc->last_input_seconds = now; fc->input_passes = 2; }   /* RV-262: this pass and the next draw */
    if (handled > 0 || media_playing || others_moving) fc->last_busy_seconds = now;
    bool settled = now - fc->last_busy_seconds > IDLE_REDRAW_GRACE;
    app->stats_fine = rubraview_pal_time_fine(!settled || media_playing);   /* RV-215: 1 ms waits while anything moves, the default when still */
    /* Only the film or the sound moves: draw a new picture when one
       is up and the seek bar four times a second, not on every pass
       (T058 on the VM: every pass kept 1.75 of 2 cores busy on a
       sound-only page, and the keys waited behind it). For the grace
       after an input every pass still draws, as the chrome's fades
       expect. */
    /* The analyser moves some thirty times a second while a song plays on its page. */
    if (visualizer_live(app) && now - app->viz_last >= 1.0 / 30.0) app->media_new_picture = true;
    bool paced = media_playing && !others_moving && now - fc->last_input_seconds > IDLE_REDRAW_GRACE;
    /* Settled: a frame when what it would show has changed, checked
       each pass, and one every ten seconds whatever the summary says.
       RV-262 (owner, 2026-11-08: "화면 다시 그리기는 바뀐 것이 있을때만 다시 그리기로"): in the grace after an input too,
       a frame only when the summary changed or something moves by itself — no longer every pass; the pass of an
       input and the one after it draw whatever the summary says, so a change it does not name is never left out. */
    bool input_now = fc->input_passes > 0;
    if (fc->input_passes > 0) fc->input_passes--;
    bool moving_alone = app->transition.active || others_moving;
    bool draw = paced ? rubraview_media_redraw_due(app->media_new_picture, now - fc->last_render_seconds)
                      : (input_now || (!settled && moving_alone) || now - fc->last_idle_frame_seconds >= 10.0 ||
                         app->media_new_picture || scene_signature(app) != fc->last_scene_signature);
    /* D-376 (the late frames, backlog 2026-11-07 / 2026-11-19): on the waitable chain (D-269) the VM showed a notice
       presented at once 1.5 s later, the frames after it pushing it to the screen; the last change is presented again
       three times, a refresh apart (VM T490: 1.5 s to 0 and 0.3 s; the chain without the wait showed it at once) */
    bool trailing = false;
    if (!draw && fc->trail_frames > 0 && now - fc->last_render_seconds >= 0.016 && rubraview_pal_render_trail_wanted(app->renderer)) {
        draw = true; trailing = true; fc->trail_frames--;
    }
    if (draw && app->main_hidden) draw = false;   /* RV-272: nothing to see in a window not shown */
    if (draw) {
        double drawn_at = rubraview_pal_time_now_seconds();
        if (app->info_open && fc->last_render_seconds > 0.0 && now - fc->last_render_seconds > app->stats_worst)
            app->stats_worst = now - fc->last_render_seconds;
        render_frame(app);
        /* the late-frame watch (backlog, 2026-11-07 / 2026-11-19): with RUBRAVIEW_MEDIA_LOG set, the first frame drawn
           with a notice says so, the time it took to present with it */
        if (app->notice_seconds > 0.0 && app->notice_serial != app->notice_drawn_serial) {
            app->notice_drawn_serial = app->notice_serial;
            rubraview_pal_media_log("frame: notice {} drawn and presented ({:.1} ms waiting for the screen)", PROVEN_ARG((uint64_t)app->notice_serial),
                                    PROVEN_ARG(rubraview_pal_render_present_seconds(app->renderer) * 1000.0));
        }
        if (app->info_open) {   /* RV-215 (D-248): drawing, and the wait for the screen apart */
            double present = rubraview_pal_render_present_seconds(app->renderer);
            app->stats_frames++;
            app->stats_present += present;
            app->stats_draw += rubraview_pal_time_now_seconds() - drawn_at - (present - rubraview_pal_render_ahead_seconds(app->renderer));
        }
        fc->last_scene_signature = scene_signature(app);
        fc->last_render_seconds = now;
        if (!trailing) fc->trail_frames = 3;
        app->media_new_picture = false;
        /* RV-270: the film took another size on screen; its upscaled picture is made for it, and drawn, next pass */
        if (app->media_up_retry) { app->media_up_retry = false; app->media_new_picture = true; }
        if (settled) fc->last_idle_frame_seconds = now;
    }
    app->stats_passes++;   /* RV-273 */
    if (app->info_open && now - app->stats_since >= 1.0) {   /* RV-215 (D-248): once a second, to the information window */
        live_second(app, now);
        info_live(app);
    }
    for (int k = 0; k < 2; ++k) {   /* R433: Settings and the keys window */
        settings_win_t *w = k == 0 ? &app->settings_win : &app->keys_win;
        if (w->open && now - w->info_seconds >= 1.0) {
            /* `info` lines (cache in use, the adapter) are live data: once a second. */
            w->info_seconds = now;
            w->dirty = true;
        }
    }
    draw_settings_window(app);
    draw_help_window(app);
    draw_info_window(app);
    draw_log_window(app);   /* RV-256 */
    draw_props_window(app);   /* RV-281 */
    draw_extract_window(app);   /* RV-272 */
    draw_clash_window(app);   /* RV-258 */
    draw_dupwin(app);         /* RV-351 */
    /* The strip moves while the track does, so the little window is
       redrawn each pass it is playing. */
    if (app->mini_open && !mini_paused(app)) app->mini_dirty = true;
    draw_mini_window(app);
    files_preview_step(app, now);
    draw_files_window(app);
    draw_fontpick_window(app);
    draw_edit_window(app);
    draw_batch_window(app);   /* RV-194 */
    takeout_step(app);
    putin_step(app);
    draw_subs_window(app);
    toolbox_window_pump(app);
    draw_toolbox_window(app);

    page_failure_notice(app);   /* RV-110 */
    int config_changed = rubraview_pal_instance_take_config_changed();   /* D-105 */
    if (config_changed) settings_follow(app, config_changed);
    /* RV-375 (R405.9): Windows switched light or dark; a viewer whose theme is System follows it now */
    if (rubraview_pal_take_system_colours_changed() && lround(rubraview_settings_get(&app->settings, PROVEN_LIT("general"), PROVEN_LIT("theme"))) == 2)
        theme_apply(app, false);
    settings_share(app, rubraview_pal_time_now_seconds());

    /* RV-393: flush recent.ini once idle. */
    recent_flush(app, false);

    /* Trigger settle full-res upgrades or non-folder archive fallback; sleep while workers run. */
    bool pool_busy = drain_one_pending_decode(app);
    if (settled && settings_pump(app) == 0 && !pool_busy) {
        rubraview_pal_window_wait_event(app->window, 250);
    } else if (pool_busy && settled) {
        /* Workers call rubraview_pal_window_wake when pixels arrive; wait politely instead of spinning. */
        rubraview_pal_window_wait_event(app->window, 20);
    } else if (paced && !app->media_info.has_video) {
        /* Sound only: nothing is due before the next redraw, but the
           end and the A-B point are checked at least every 20 ms. */
        double wait = rubraview_media_redraw_wait(now - fc->last_render_seconds) * 1000.0;
        rubraview_pal_window_wait_event(app->window, wait < 1.0 ? 1u : wait > 20.0 ? 20u : (uint32_t)wait);
    } else if (paced && !wait_old()) {
        /* RV-273 (D-337): a film alone wakes the pass a refresh before its next frame, not every 4 ms */
        double hud = rubraview_media_redraw_wait(rubraview_pal_time_now_seconds() - fc->last_render_seconds);
        double wait = media_wait_seconds(app);
        app->stats_frame_waits++;
        if (hud < wait) wait = hud;
        /* 1 ms at least, as the sound's wait: a due frame the next pass cannot take (its page not ready, the film
           stopping) must not spin the loop */
        rubraview_pal_window_wait_seconds(app->window, wait > 0.001 ? wait : 0.001);
    } else {
        rubraview_pal_window_wait_event(app->window, 4);   /* RV-215 (D-269): the same yield, but a key or a click wakes it */
    }
}
