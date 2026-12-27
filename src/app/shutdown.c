/*
 * The program's end: the windows closed, places and history written, the threads stopped and the pages,
 * the film and the window let go (RV-163, D-198: cut from wWinMain, its lines as they were, `app.` read
 * as `app->`).
 */
#include "app.h"

void app_end(app_state_t *app) {
    proven_arena_t *const arena = app->arena;

    /* §3.22: closing the viewer with the settings window open still
       writes what was changed in it. Every other window of the viewer's
       goes as its own X takes it, before the viewer's renderer does
       (owner, 2026-10-24): the font picker before the settings it belongs
       to, Edit's window with its panel. */
    fontpick_close(app);
    settings_close(app);
    keys_window_close(app);   /* R433: its keys written to keymap.ini */
    files_close(app);
    subs_close(app);
    batch_window_close(app);   /* RV-194: and its names window */
    if (app->panel.open || app->edit_window) panel_close(app);
    info_close(app);
    log_close(app);   /* RV-256 */
    props_close(app);   /* RV-281 */
    extractwin_window_close(app);   /* RV-272 */
    clashwin_close(app);     /* RV-258: the questions window */
    filejob_shutdown(app);   /* RV-258: the worker stopped after its item */
    arc_fetch_quit();   /* R447 */
    arcadd_quit();   /* RV-260: a writing into an archive stopped, the archive as it was */
    dupwin_close(app);   /* RV-351 */
    picker_read_drop(app);   /* RV-392: a reading left to end by itself */
    list_walk_drop(app);
    view_read_drop(app);
    if (app->book_index) { rubraview_archive_index_free(app->book_index); rubraview_free(app->book_index); app->book_index = NULL; }
    subtitle_job_drop(app);
    recent_flush(app, true);
    decodepool_stop();
    rating_free();   /* RV-333 */
    text_entry_stop();   /* R398 */
    exif_free();     /* RV-336: the file in hand is finished */
    help_close(app);
    mini_close(app);
    takeout_end(app);
    putin_end(app, false);
    settings_write_if_changed(app, false);   /* a volume or opacity changed with the window shut */
    if (app->toolbox_window) {
        rubraview_pal_render_destroy(app->toolbox_renderer);
        rubraview_pal_window_destroy(app->toolbox_window);
    }
    for (int k = 0; k < 2; ++k) {   /* R433: Settings and the keys window */
        settings_win_t *w = k == 0 ? &app->settings_win : &app->keys_win;
        if (!w->window) continue;
        rubraview_pal_render_destroy(w->renderer);
        rubraview_pal_window_destroy(w->window);
    }

    /* §3.6 / §3.17.1: remember where the reader stopped, and where the
       boxes were left, before shutting down. */
    layout_save(app);
    text_close(app);   /* RFC-0005: its place is kept */
    history_remember(app);
    folder_list_drop(app);   /* RV-393; RV-410: after the place, which is not written while the folder is still being listed */
    if (app->history_path.size > 0 && app->history.count > 0) {
        /* D-99: other viewers wrote their places since this one read the file:
           theirs and this one's are put together, each book at its newer place. */
        bool locked = rubraview_pal_config_lock(CONFIG_LOCK_MS);
        rubraview_history_t all = rubraview_history_parse(arena, rubraview_pal_fs_read_file(arena, app->history_path, 1024u * 1024u));
        rubraview_history_merge(arena, &all, &app->history);
        proven_u8str_view_t skip_dirs[RECENT_SKIP_DIRS];
        (void)rubraview_history_drop_within(&all, skip_dirs, recent_skip_dirs(app, skip_dirs));   /* D-104 */
        rubraview_history_prune(&all, HISTORY_MAX_ENTRIES);
        rubraview_pal_fs_write_file_atomic(app->history_path, rubraview_history_serialize(arena, &all));
        if (locked) rubraview_pal_config_unlock();
    }

    picker_thumbs_free(app);
    shape_free(app);   /* RV-192: its reader stopped before the window goes */
    rubraview_pal_thumbs_stop(app->thumbs);   /* D-34: before the renderer and the window go */
    rubraview_pal_thumbs_stop(app->strip_thumbs);
    strip_cells_free(app);
    tiles_reset(app);                       /* D-40: its textures, then its thread */
    area_poll(app, true);       /* RV-334: a cut being written is finished */
    save_job_poll(app, true);   /* a copy being written is finished, not cut off */
    apply_all_poll(app, true);  /* the copy in hand is finished, the rest left */
    arc_job_poll(app, true);    /* D-88: an archive being written again is stopped; the old one stands */
    archwork_poll(app, true);   /* RV-207: an extracting or a compressing stopped; nothing half-written stays */
    basketarc_poll(app, true);  /* RV-320: a basket put out of its archives forgotten */
    dragout_quit(app);
    rubraview_heldq_free(&app->heldq);
    rubraview_log_free(&app->log);   /* RV-256: never written unless saved */   /* RV-256: what still waited is not acted on */
    rubraview_baskets_free(&app->baskets);   /* RV-227: for this run only */          /* RV-223: ours off the clipboard, our folders gone */
    app_undo_quit(app);         /* RV-376 (D-89): the archives' earlier files kept for undo go with the program */
    print_temp_drop(app);
    print_ask_quit(app);        /* R467.2 */
    for (size_t i = 0; i < TILE_SETS; ++i) rubraview_pal_tiles_stop(app->tile_sets[i].tiles);
    rubraview_pal_gpu_resample_stop();       /* D-38 */
    app->thumbs = NULL;
    if (app->jobs) {
        proven_job_system_close(app->jobs);
        proven_job_system_destroy(app->jobs);
        app->jobs = NULL;
    }

    media_close(app);
    film_ahead_drop(app);
    media_close_wait();   /* RV-261: the films still closing off the UI thread */
    unload_all_pages(app);
    source_close(app);
    secure_wipe(rubraview_mem_mut(app->passwords, sizeof(app->passwords)));   /* owner, 2026-10-01: memory only, and not after */
    rubraview_pal_render_destroy(app->renderer);
    rubraview_pal_window_destroy(app->window);
}
