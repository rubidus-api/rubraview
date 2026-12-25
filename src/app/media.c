/*
 * Video and sound pages, music that outlives its page, stations, what plays after an end, a track into
 * the next (RV-163, D-197: moved from main.c as it was).
 */
#include "app.h"

/* RV-216 (D-249): the network film cache's settings, given again before each film opens (the FFmpeg child takes
   them with the open): nothing copied of a folder kept out of Recent, nor anything when Recent keeps nothing. */
void filmcache_for(app_state_t *app, proven_u8str_view_t path) {
    double gb = rubraview_settings_get(&app->settings, PROVEN_LIT("cache"), PROVEN_LIT("film_gb"));
    bool keep = rubraview_settings_get(&app->settings, PROVEN_LIT("recent"), PROVEN_LIT("keep")) >= 0.5 &&
                (path.size == 0 || !recent_kept_out(app, path));
    uint64_t limit = keep && gb > 0.0 ? (uint64_t)(gb * 1073741824.0) : 0;
    rubraview_pal_filmcache_configure(rubraview_settings_get_text(&app->settings, PROVEN_LIT("cache"), PROVEN_LIT("film_folder")),
                                      limit, rubraview_settings_get(&app->settings, PROVEN_LIT("cache"), PROVEN_LIT("film_ahead")) >= 0.5);
    /* RV-261: a film read into memory, up to this much (Settings › Cache) */
    double mb = rubraview_settings_get(&app->settings, PROVEN_LIT("cache"), PROVEN_LIT("film_memory_mb"));
    rubraview_pal_filmcache_configure_memory(mb > 0.0 ? (uint64_t)mb << 20 : 0);
}

/* ---- video pages (M5 slice 1: D-8, D-9) ---- */

void osd_say(app_state_t *app, proven_u8str_view_t text);

static void vobsub_clear(app_state_t *app);
static void pgs_clear(app_state_t *app);
int details_keep(proven_u8str_view_t source, proven_u8str_view_t written, proven_u8str_view_t named, rubraview_export_format_t format,
                        const rubraview_export_options_t *options);
static void subs_drop(app_state_t *app);
proven_arena_t *subs_arena(app_state_t *app, size_t need);
static void music_clear(app_state_t *app);
static void music_next_close(app_state_t *app);
static bool bgm_adopt(app_state_t *app);
static void music_transition_tick(app_state_t *app);
static void music_promote_next(app_state_t *app);
void go_to_spread(app_state_t *app, size_t index);
void update_precache(app_state_t *app);
static void media_after_end(app_state_t *app);
void ab_edit_close(app_state_t *app);

static void station_job_leave(app_state_t *app);

static void media_close_later(rubraview_media_t *media);   /* RV-261 */

void media_close(app_state_t *app) {
    station_job_leave(app);   /* RV-157: a station still connecting belongs to the page being left */
    /* §3.14.6: a track that is still playing does not die because its
       page is leaving — it becomes the background music. This is here
       rather than in the caller so that no path can forget it. */
    if (bgm_adopt(app)) return;
    app->subbox.selected = false;
    rubraview_subbox_end_drag(&app->subbox);
    app->sub_list_open = false;
    app->sub_tap = (rubraview_tap_t){0};
    vobsub_clear(app);
    pgs_clear(app);
    music_clear(app);
    music_next_close(app);
    /* Nothing is playing now, so there is nothing for the points to be
       in: a box left open would apply them to the next file. */
    if (app->ab_edit_open) ab_edit_close(app);
    app->video_transform_ok = false;
    if (app->media) {
        /* RV-261: moving to another page, the film is closed off this thread and the film opened ahead kept */
        if (app->media_closing_for_next) media_close_later(app->media);
        else rubraview_pal_media_close(app->media);
        app->media = NULL;
    }
    if (!app->media_closing_for_next) film_ahead_drop(app);
    app->media_settled_at = 0.0;
    if (app->media_page >= 0 && (size_t)app->media_page < page_count(app)) {
        app_page_t *page = &app->pages[app->media_page];
        if (page->texture) rubraview_pal_texture_destroy(page->texture);
        *page = (app_page_t){0};
    }
    media_blend_drop(app);
    app->media_page = -1;
    app->media_paused = false;
    app->media_hold = app->media_end_waits = false;
    app->media_has_frame = false;
    app->media_sought = false;
    app->media_position = 0.0;
    app->media_title_tenth = -1;
    app->media_ended = false;
    app->subtitle_user_chose = false;
    rubraview_seek_coalescer_init(&app->seek_coalescer, 0.16);
    app->media_seek_started_at = 0.0;
    app->media_seek_preview_logged = false;
    app->media_progress_pos = -1.0;   /* 1.25.2: counted from now, not from the film before */
    app->media_progress_at = rubraview_pal_time_now_seconds();
    subtitle_job_drop(app);
    /* Otherwise the still page after a film would keep drawing its last
       line of dialogue. */
    vobsub_clear(app);
    pgs_clear(app);
    app->subtitle = (rubraview_subtitle_track_t){0};
    subs_drop(app);
    app->subtitle_name = PROVEN_LIT("");
    app->tracks = rubraview_tracks_create();
    app->subtitle_count = 0;
}


/* RV-084: what a file that is only sound shows — the album art Windows'
   own shell finds in it (ID3, MP4 and FLAC tags alike), or a plain dark
   square when it has none. Main thread only: the shell wants the
   apartment this thread already runs. */

void audio_chain_update(app_state_t *app);
static void music_clear(app_state_t *app) {
    if (app->music_backdrop) rubraview_pal_texture_destroy(app->music_backdrop);
    app->music_backdrop = NULL;
    app->music_tags = (rubraview_tags_t){0};
    app->music_tags_read = false;
    app->music_lyrics = app->music_own_lyrics = (rubraview_lyrics_t){0};
    app->music_lrc_beside = false;
    app->lyrics_shift = 0.0;   /* RV-369: the sync is the song's */
    app->music_cue = (rubraview_cue_sheet_t){0};
    proven_sys_mem_set(app->viz_peaks, 0, sizeof(app->viz_peaks));
    /* RFC-0006: what a track carried, given back for the next one. A track that went on
       as the background music took its region with it (bgm_adopt). */
    if (app->mem) rubraview_region_reset(&app->mem->media);
}

/* RFC-0006: a window's block from the windows pool (the session's arena when none can be had). */
proven_arena_t *window_block_take(app_state_t *app, struct window_block *wb) {
    if (wb->block) return &wb->arena;   /* already its own */
    if (!app->mem || !rubraview_block_take(&app->mem->windows, &wb->arena, &wb->block)) return app->arena;
    return &wb->arena;
}

proven_arena_t *window_block_arena(app_state_t *app, struct window_block *wb) {
    return wb->block ? &wb->arena : app->arena;
}

/* After the window and its renderer are gone. */
void window_block_give(app_state_t *app, struct window_block *wb) {
    if (wb->block && app->mem) rubraview_block_give(&app->mem->windows, wb->block);
    wb->block = NULL;
}

/* RFC-0006: memory for a moment, from scratch — the session's arena when none can be had
   (then `give` does nothing). */
proven_arena_t *scratch_begin(app_state_t *app, rubraview_scratch_t *s, size_t bytes) {
    *s = (rubraview_scratch_t){ .cls = -1 };
    if (app->mem && rubraview_scratch_take(app->mem, bytes, s)) return &s->arena;
    return app->arena;
}

void scratch_end(app_state_t *app, rubraview_scratch_t *s) {
    if (app->mem && s->block) rubraview_scratch_give(app->mem, s);
}

/* RFC-0006: the film's subtitle — read, edited and saved — is in `subs`, emptied as
   it is put away (another chosen, the film closed). The one in use has room for `need`. */
uint32_t g_subs_generation;   /* a new one for each emptying: what was drawn from the one before is not reused */

proven_arena_t *subs_arena(app_state_t *app, size_t need) {
    proven_arena_t *a = app->mem ? rubraview_halves_live(&app->mem->subs, need) : NULL;
    return a ? a : app->arena;   /* past its limit: the session's, as before */
}

/* Room for one change to the subtitle in use: its cues copied once (an added cue, the offset folded), and some. */
size_t subs_edit_room(const app_state_t *app) {
    size_t cues = 0;
    if (!rubraview_size_product(&cues, app->subtitle.count + 1u, sizeof(rubraview_subtitle_cue_t), 1u)) cues = 64u << 20;   /* past any file read */
    return cues + (1u << 20);
}

static void subs_drop(app_state_t *app) {
    if (app->mem) rubraview_halves_reset(&app->mem->subs);
    g_subs_generation++;
}

/* The media region with room for `need` more (RFC-0006): a track's head, tags, words and sheet. */
static proven_arena_t *media_arena(app_state_t *app, size_t need) {
    if (!app->mem) return app->arena;
    if (!rubraview_region_ensure(&app->mem->media, need)) return app->arena;   /* past its limit: the session's, as before */
    return &app->mem->media.arena;
}

/* The equaliser window's bands (owner, 2026-10-01): `audio.eq_band1..10`
   in the settings, the Custom preset's gains. */
proven_u8str_view_t eq_band_key(size_t band) {
    static const char *const KEYS[RUBRAVIEW_EQ_BANDS] = {
        "eq_band1", "eq_band2", "eq_band3", "eq_band4", "eq_band5",
        "eq_band6", "eq_band7", "eq_band8", "eq_band9", "eq_band10",
    };
    return cstr(KEYS[band < RUBRAVIEW_EQ_BANDS ? band : 0]);
}

double eq_band_db(const app_state_t *app, size_t band) {
    return rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), eq_band_key(band));
}

int eq_preset_now(const app_state_t *app) {
    int preset = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("eq_preset")));
    return preset >= 0 && preset < RUBRAVIEW_EQWIN_PRESETS ? preset : 0;
}

proven_u8str_view_t eq_preset_label(int preset) {
    return preset == RUBRAVIEW_EQWIN_CUSTOM ? TU8("Custom") : rubraview_eq_preset_name((rubraview_eq_preset_t)preset);
}

/* What the sliders show: the Custom gains, or the named preset's. */
void eq_shown_gains(const app_state_t *app, float *out) {
    int preset = eq_preset_now(app);
    if (preset == RUBRAVIEW_EQWIN_CUSTOM) {
        for (size_t b = 0; b < RUBRAVIEW_EQ_BANDS; ++b) out[b] = (float)eq_band_db(app, b);
    } else {
        rubraview_eq_preset_gains((rubraview_eq_preset_t)preset, out);
    }
}

/* The equaliser, ReplayGain's gain for the song playing and night mode,
   handed to the sound output (owner, 2026-09-30). */
void audio_chain_update(app_state_t *app) {
    rubraview_audio_chain_config_t config = { .eq_preset = RUBRAVIEW_EQ_FLAT, .night_mode = false, .gain = 1.0 };
    int preset = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("eq_preset")));
    config.eq_preset = preset >= 0 && preset < RUBRAVIEW_EQ_PRESET_COUNT ? (rubraview_eq_preset_t)preset : RUBRAVIEW_EQ_FLAT;
    if (preset == RUBRAVIEW_EQWIN_CUSTOM) {   /* the window's own ten gains (owner, 2026-10-01) */
        config.eq_custom = true;
        for (size_t b = 0; b < RUBRAVIEW_EQ_BANDS; ++b) config.eq_gains_db[b] = (float)eq_band_db(app, b);
    }
    config.night_mode = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("night_mode")) > 0.5;
    int rg = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("replaygain")));
    const rubraview_tags_t *tags = app->bgm_media && !app->media ? &app->bgm_tags : &app->music_tags;
    if (rg > 0) config.gain = rubraview_replaygain_factor(&tags->replaygain, (rubraview_replaygain_mode_t)rg, 0.0);
    rubraview_pal_audio_set_chain(&config);
}

/* The cover, blurred: a small copy of it, softened, and left for the
   renderer to stretch — which is the blur a backdrop actually wants and
   costs a few thousand pixels rather than a few million. */
void music_make_backdrop(app_state_t *app, const rubraview_tags_t *tags) {
    if (!tags->art || tags->art_size == 0) return;
    rubraview_pixbuf_t art = rubraview_pal_image_read_pixels(app->arena, PROVEN_LIT(""),
                                                             rubraview_mem_view(tags->art, tags->art_size), false);
    if (!rubraview_pixbuf_is_valid(&art)) return;

    rubraview_pixbuf_t small = rubraview_pixbuf_resample(app->arena, &art, 64, 64, RUBRAVIEW_FILTER_BILINEAR);
    if (!rubraview_pixbuf_is_valid(&small)) return;
    rubraview_pixbuf_t soft = rubraview_filter_box_blur(app->arena, &small, 6);
    if (!rubraview_pixbuf_is_valid(&soft)) soft = small;
    rubraview_pixbuf_t bgra = soft.format == RUBRAVIEW_PIXFMT_BGRA8
        ? soft : rubraview_pixbuf_convert(app->arena, &soft, RUBRAVIEW_PIXFMT_BGRA8);
    if (!rubraview_pixbuf_is_valid(&bgra)) return;

    app->music_backdrop = rubraview_pal_texture_create_bgra(app->renderer, bgra.width, bgra.height);
    if (!app->music_backdrop) return;
    if (!rubraview_pal_texture_upload_bgra(app->music_backdrop, bgra.pixels, bgra.stride)) {
        rubraview_pal_texture_destroy(app->music_backdrop);
        app->music_backdrop = NULL;
    }
}

/* RV-319 (R362): a song's tags, from the file mapped: its first 4 MB as the head (a song of any size; one
   over 4 MB used to have no tags at all) and the whole of it for an MPEG-4
   file's moov and chapters. The cover is copied and the file let go at once, so a song playing can still be
   moved or deleted. The words go into `region` (2 MB made room for; the cover's own size after), or into
   `fallback` when it has no room or is NULL. `*read` is false when the file could not be mapped. */
rubraview_tags_t music_tags_of(rubraview_region_t *region, proven_arena_t *fallback, proven_u8str_view_t path, bool *read) {
    rubraview_tags_t tags = {0};
    *read = false;
    proven_arena_t *arena = region && rubraview_region_ensure(region, 2u << 20) ? &region->arena : fallback;
    rubraview_fs_mapping_t map = {0};
    if (path.size == 0 || !rubraview_pal_fs_map(path, &map)) return tags;
    if (map.size >= 12 && map.size <= (uint64_t)SIZE_MAX) {
        size_t size = (size_t)map.size;
        size_t head = size < MUSIC_MAX_HEAD_BYTES ? size : MUSIC_MAX_HEAD_BYTES;
        tags = rubraview_tags_read(arena, (rubraview_tags_source_t){
            .head = map.data, .head_size = head,   /* no tail: ID3v1's bytes are a code page's, not UTF-8 */
            .file_size = map.size, .whole = map.data, .whole_size = size });
        if (tags.art && tags.art_size > 0) {
            if (region && arena == &region->arena && !rubraview_region_ensure(region, tags.art_size)) arena = fallback;
            proven_result_mem_mut_t res = proven_arena_alloc(arena, tags.art_size);
            if (proven_is_ok(res.err)) {
                proven_sys_mem_copy(res.value.ptr, tags.art, tags.art_size);
                tags.art = (const uint8_t *)res.value.ptr;
            } else {
                tags.art = NULL;
                tags.art_size = 0;
            }
        }
        *read = true;
    }
    rubraview_pal_fs_unmap(&map);
    return tags;
}

/* RV-323 (R369): words for the song on screen from elsewhere (found online, or its .lrc edited): read as LRC, or as
   plain lines when they carry no times. */
void music_lyrics_take(app_state_t *app, proven_u8str_view_t text) {
    proven_arena_t *ma = media_arena(app, text.size * 4u + (64u << 10));
    /* The lines are views into the text: it is kept with them, for the caller's goes (RV-323: a reply freed after this
       showed what came to lie in its memory, the sound's samples). */
    proven_result_mem_mut_t keep = proven_arena_alloc(ma, text.size + 1);
    if (!proven_is_ok(keep.err)) return;
    if (text.size) proven_sys_mem_copy(keep.value.ptr, text.ptr, text.size);
    keep.value.ptr[text.size] = '\0';
    text = (proven_u8str_view_t){ .ptr = keep.value.ptr, .size = text.size };
    rubraview_lyrics_t l = rubraview_lyrics_parse(ma, text);
    if (l.count == 0) l = rubraview_lyrics_from_text(ma, text);
    app->music_lyrics = app->music_own_lyrics = l;
    app->lyrics_shift = 0.0;   /* RV-369: new words (saved with the sync in them, or another text) */
}

/* RV-406 (R455.1): the subtitle file in use is the song's words. */
void music_words_from_track(app_state_t *app) {
    size_t need = 4096;
    for (size_t i = 0; i < app->subtitle.count; ++i) need += app->subtitle.cues[i].text.size + 2 * sizeof(rubraview_lyric_line_t) + 32;
    rubraview_lyrics_t l = rubraview_subtitle_as_lyrics(media_arena(app, need), &app->subtitle);
    if (l.count == 0) return;
    app->music_lyrics = l;
    app->lyrics_shift = app->subtitle.offset_seconds;
}

/* Read the file's own words once per track. */
static void music_load(app_state_t *app, proven_u8str_view_t path) {
    music_clear(app);
    if (path.size == 0) return;
    bool read = false;
    app->music_tags = music_tags_of(app->mem ? &app->mem->media : NULL, app->arena, path, &read);
    if (!read) return;               /* not a file that can be mapped: no tags, and it still plays */
    app->music_tags_read = true;
    music_make_backdrop(app, &app->music_tags);
    /* A `.lrc` of the same name beside it: the words, in time. Else the
       words the file carries (owner, 2026-10-01): SYLT's timed lines,
       then USLT / LYRICS / ©lyr text, which is read as LRC when it is. */
    proven_arena_t *ma = media_arena(app, 3u << 20);   /* the words: a megabyte at most, and their parse */
    proven_u8str_view_t lrc = rubraview_pal_fs_read_file(ma, rubraview_path_with_ext(ma, path, ".lrc"), 1024u * 1024u);
    if (lrc.size > 0) app->music_lyrics = rubraview_lyrics_parse(ma, lrc);
    app->music_lrc_beside = app->music_lyrics.count > 0;
    if (app->music_lyrics.count == 0 && app->music_tags.synced_lyrics_count > 0) {
        app->music_lyrics = rubraview_lyrics_from_lines(ma, app->music_tags.synced_lyrics,
                                                        app->music_tags.synced_lyrics_count);
    }
    if (app->music_lyrics.count == 0 && app->music_tags.lyrics_text.size > 0) {
        app->music_lyrics = rubraview_lyrics_from_text(ma, app->music_tags.lyrics_text);
    }
    app->music_own_lyrics = app->music_lyrics;   /* RV-323: none here, nor in a subtitle file beside it (subtitle_load): looked for online */
    ma = media_arena(app, 3u << 20);   /* the sheet: the same */
    /* A `.cue` of the same name: one file cut into the record's tracks.
       Else a sheet of any name beside it whose FILE names this file
       (owner, 2026-10-01: `CDImage.cue` for `Album.flac`). */
    proven_u8str_view_t cue = rubraview_pal_fs_read_file(ma, rubraview_path_with_ext(ma, path, ".cue"), 1024u * 1024u);
    if (cue.size > 0) app->music_cue = rubraview_cue_parse(ma, cue, app->music_tags.duration_seconds);
    if (app->music_cue.count < 2) {
        app->music_cue = (rubraview_cue_sheet_t){0};
        proven_u8str_view_t dir = rubraview_path_dirname(path);
        if (dir.size == 0) dir = PROVEN_LIT(".");
        if (dir.size >= sizeof(app->cue_scan_dir) || dir.size != app->cue_scan_dir_len ||
            proven_sys_mem_cmp(dir.ptr, app->cue_scan_dir, dir.size) != 0) {
            /* A folder not listed yet: its sheets, kept for the tracks after this one. */
            app->cue_scan_count = 0;
            app->cue_scan_paths = NULL;
            app->cue_scan_dir_len = 0;
            rubraview_fs_listing_t beside = {0};
            /* The disk is asked: the open-file screen's list may be old. On a share, only what that has is used. */
            if (!rubraview_pal_net_is_remote(dir)) {
                beside = rubraview_pal_fs_list_dir(app->arena, dir);
            } else if (!app->picker_in_book && !picker_in_archive(app) && !app->picker_filter[0] &&
                       app->picker_listing.count > 0 && rubraview_path_same(app->picker_dir, dir)) {
                beside = app->picker_listing;
            }
            size_t sheets = 0;
            for (size_t i = 0; i < beside.count; ++i) {
                if (!beside.entries[i].is_directory && rubraview_glob_match_list(beside.entries[i].name, PROVEN_LIT("*.cue"))) sheets++;
            }
            if (sheets > 64) sheets = 64;
            proven_result_mem_mut_t res = sheets ? rubraview_arena_alloc_array(app->arena, sheets, sizeof(proven_u8str_view_t))
                                                 : (proven_result_mem_mut_t){ .err = PROVEN_OK };
            if (sheets && proven_is_ok(res.err)) {
                app->cue_scan_paths = (proven_u8str_view_t*)(void*)res.value.ptr;
                for (size_t i = 0; i < beside.count && app->cue_scan_count < sheets; ++i) {
                    const rubraview_fs_entry_t *e = &beside.entries[i];
                    if (e->is_directory || !rubraview_glob_match_list(e->name, PROVEN_LIT("*.cue"))) continue;
                    app->cue_scan_paths[app->cue_scan_count++] = app_keep(app, e->path);
                }
            }
            if (dir.size < sizeof(app->cue_scan_dir)) {
                proven_sys_mem_copy(app->cue_scan_dir, dir.ptr, dir.size);
                app->cue_scan_dir_len = dir.size;
            }
        }
        for (size_t i = 0; i < app->cue_scan_count; ++i) {
            proven_arena_t *sa = media_arena(app, 3u << 20);   /* each sheet read for this track only */
            proven_u8str_view_t text = rubraview_pal_fs_read_file(sa, app->cue_scan_paths[i], 1024u * 1024u);
            rubraview_cue_sheet_t sheet = rubraview_cue_parse(sa, text, app->music_tags.duration_seconds);
            if (sheet.count >= 2 && rubraview_cue_names_audio(&sheet, rubraview_path_basename(path))) {
                app->music_cue = sheet;
                break;
            }
        }
    }
    /* RV-319 (R362): no sheet, but the file's own chapters (an audiobook's): they are its tracks, the book's
       title and reader the album's; the page keys go from one to the next as with a sheet's. */
    if (app->music_cue.count < 2 && app->music_tags.chapter_count >= 2) {
        const rubraview_tags_t *t = &app->music_tags;
        app->music_cue = (rubraview_cue_sheet_t){ .album_title = t->album.size > 0 ? t->album : t->title,
                                                  .album_performer = t->artist, .audio_file = PROVEN_LIT(""),
                                                  .tracks = t->chapters, .count = t->chapter_count };
    }
    audio_chain_update(app);
}

/* A `.cue` opened on its own (owner, 2026-10-01) plays the audio it
   names — beside it, or with another extension of that name when the
   record was converted after the sheet was written. "" when there is none. */
proven_u8str_view_t cue_audio_path(proven_arena_t *arena, proven_u8str_view_t cue_path) {
    proven_u8str_view_t text = rubraview_pal_fs_read_file(arena, cue_path, 1024u * 1024u);
    rubraview_cue_sheet_t sheet = rubraview_cue_parse(arena, text, 0.0);
    if (sheet.audio_file.size == 0) return PROVEN_LIT("");
    proven_u8str_view_t named = sheet.audio_file;
    for (size_t i = named.size; i > 0; --i) {
        if (named.ptr[i - 1] == '/' || named.ptr[i - 1] == '\\') { named = (proven_u8str_view_t){ named.ptr + i, named.size - i }; break; }
    }
    proven_u8str_view_t dir = rubraview_path_dirname(cue_path);
    proven_u8str_view_t audio = rubraview_path_join(arena, dir, named);
    rubraview_fs_entry_t found;
    if (rubraview_pal_fs_stat(arena, audio, &found) && !found.is_directory) return audio;
    /* RV-319: every sound file's extension, the lossless first */
    for (size_t i = 0; rubraview_tags_cue_sibling_ext(i) != NULL; ++i) {
        proven_u8str_view_t other = rubraview_path_with_ext(arena, audio, rubraview_tags_cue_sibling_ext(i));
        if (rubraview_pal_fs_stat(arena, other, &found) && !found.is_directory) return other;
    }
    return PROVEN_LIT("");
}

static rubraview_texture_t *audio_page_picture(app_state_t *app, proven_u8str_view_t path, int32_t *out_w, int32_t *out_h) {
    rubraview_texture_t *texture = NULL;
    int32_t w = 0, h = 0;
    uint8_t *pixels = rubraview_pal_shell_thumbnail_bgra(path, 512, &w, &h);
    if (pixels) {
        texture = rubraview_pal_texture_create_bgra(app->renderer, w, h);
        if (texture && !rubraview_pal_texture_upload_bgra(texture, pixels, w * 4)) {
            rubraview_pal_texture_destroy(texture);
            texture = NULL;
        }
        if (texture) { *out_w = w; *out_h = h; }
        rubraview_free(pixels);
    }
    /* The shell knows the common formats; when it does not (FLAC and
       Opus often), the cover this file carries is read here instead. */
    if (!texture && app->music_tags_read && app->music_tags.art_size > 0) {
        rubraview_image_load_result_t art = rubraview_pal_image_load_texture_from_memory(
            app->renderer, rubraview_mem_view(app->music_tags.art, app->music_tags.art_size), false);
        if (art.texture) {
            texture = art.texture;
            *out_w = art.width;
            *out_h = art.height;
        }
    }
    if (!texture) {
        enum { SIDE = 512 };
        uint32_t *pixels = (uint32_t*)rubraview_malloc_product((size_t)SIDE, SIDE, 4u);
        if (pixels) {
            for (size_t k = 0; k < (size_t)SIDE * SIDE; ++k) pixels[k] = 0xFF262626u;
            texture = rubraview_pal_texture_create_bgra(app->renderer, SIDE, SIDE);
            if (texture && !rubraview_pal_texture_upload_bgra(texture, (const uint8_t*)(const void*)pixels, SIDE * 4)) {
                rubraview_pal_texture_destroy(texture);
                texture = NULL;
            }
            if (texture) { *out_w = SIDE; *out_h = SIDE; }
            rubraview_free(pixels);
        }
    }
    return texture;
}

/* The media page with its texture, made again after a lost device: a
   frame-sized one for video, the album picture for sound only. */
static app_page_t *media_page_ready(app_state_t *app) {
    if (!app->media || app->media_page < 0 || (size_t)app->media_page >= page_count(app)) return NULL;
    app_page_t *page = &app->pages[app->media_page];
    if (!page->texture) {
        media_blend_drop(app);   /* D-272: the earlier frame's texture is made again to the new one's size */
        int32_t w = app->media_info.width, h = app->media_info.height;
        /* RV-062: a film decoded on the card gets a texture on the card,
           and its frames are copied into it there; so does one tone mapped there (RV-150). */
        page->texture = !app->media_info.has_video
            ? audio_page_picture(app, app->source.pages[app->media_page].path, &w, &h)
            : app->media_info.hdr_output ? rubraview_pal_texture_create_video_hdr(app->renderer, w, h)   /* RV-153 */
            : app->media_info.hardware_decode || app->media_info.hdr_tone_mapped || app->media_info.sdr_gpu
                ? rubraview_pal_texture_create_video(app->renderer, w, h)
                : rubraview_pal_texture_create_bgra(app->renderer, w, h);
        if (!page->texture) return NULL;
        rubraview_pal_media_log("app: page {} texture {}x{} made {} (hdr_output {}, hw {}, tone {}, sdr_gpu {})", PROVEN_ARG((int64_t)app->media_page),
                                PROVEN_ARG((int64_t)w), PROVEN_ARG((int64_t)h),
                                PROVEN_ARG(rubraview_pal_texture_is_hdr(page->texture) ? "FP16" : rubraview_pal_texture_on_card(page->texture) ? "BGRA on the card" : "BGRA"),
                                PROVEN_ARG((int64_t)app->media_info.hdr_output), PROVEN_ARG((int64_t)app->media_info.hardware_decode),
                                PROVEN_ARG((int64_t)app->media_info.hdr_tone_mapped), PROVEN_ARG((int64_t)app->media_info.sdr_gpu));
        page->width = w;
        page->height = h;
        page->loaded = true;
        page->failed = false;
        page->failure_said = false;
        /* A sound-only page's picture is already on it; a video's first
           frame is still to come. */
        app->media_has_frame = !app->media_info.has_video;
        app->needs_relayout = true;
        if (app->media_info.has_video) {
            film_adjust_load(app);   /* RV-270: the values kept for every film */
            app->film_grade_refused = app->film_up_refused = false;   /* D-332: a refusal is the film's, said once for it */
        }
    }
    return page;
}

/* What reading one takes at most: the text, its code page turned to UTF-8, the words and the cues (RFC-0006). */
#define SUBTITLE_PARSE_BYTES (8u * SUBTITLE_MAX_BYTES)
/* A DVD's index is text, its pictures are not: a feature film's worth of
   subpictures runs to a few tens of megabytes. */
#define VOBSUB_MAX_IDX_BYTES (4u * 1024u * 1024u)
/* Mapped, not read into the 64 MB working arena, where anything over about
   60 MB could never load (found 2026-09-29): the cap is a sanity bound now. */
#define VOBSUB_MAX_SUB_BYTES (1024ull * 1024u * 1024u)
#define PGS_MAX_SUP_BYTES    (1024ull * 1024u * 1024u)

/* A subtitle picture file, mapped; empty when it cannot be, or is too large. */
static proven_u8str_view_t map_subtitle_file(proven_u8str_view_t path, rubraview_fs_mapping_t *map, uint64_t cap) {
    rubraview_pal_fs_unmap(map);
    if (!rubraview_pal_fs_map(path, map)) return PROVEN_LIT("");
    if (map->size > cap) { rubraview_pal_fs_unmap(map); return PROVEN_LIT(""); }
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)map->data, .size = (size_t)map->size };
}
#define SUBTITLE_MAX_CANDIDATES 8

/* §3.16.1 / R135: the subtitle files that share the film's name. The
   folder is listed rather than reused from the page list, because a
   .srt is not a page — the page source never saw it. */
static proven_u8str_view_t video_stem_prefix(proven_u8str_view_t path) {
    proven_u8str_view_t base = rubraview_path_basename(path);
    size_t dot = base.size;
    for (size_t i = base.size; i > 0; --i) {
        if (base.ptr[i - 1u] == '.') { dot = i - 1u; break; }
    }
    return (dot > 0 && dot < base.size) ? (proven_u8str_view_t){ base.ptr, dot } : base;
}

static size_t subtitle_candidates(proven_arena_t *arena, proven_u8str_view_t video_path,
                                  rubraview_subtitle_candidate_t *out, size_t capacity,
                                  const char **out_why) {
    if (out_why) *out_why = T("no subtitle file beside the video");
    /* RV-393: the names that begin as the film's does, asked of the disk (the open-file screen's list may be old, or
       hold only what the viewer opens). */
    proven_u8str_view_t dir = rubraview_path_dirname(video_path);
    proven_u8str_view_t stem = video_stem_prefix(video_path);
    rubraview_fs_listing_t listing = stem.size > 0 ? rubraview_pal_fs_list_prefix(arena, dir, stem)
                                                   : rubraview_pal_fs_list_dir(arena, dir);
    if (listing.count == 0) { if (out_why) *out_why = T("no subtitle file beside the video"); return 0; }

    proven_result_mem_mut_t res = rubraview_arena_alloc_array(arena, listing.count, sizeof(proven_u8str_view_t));
    if (!proven_is_ok(res.err)) { if (out_why) *out_why = T("out of memory"); return 0; }
    proven_u8str_view_t *paths = (proven_u8str_view_t*)(void*)res.value.ptr;
    size_t sibling_count = 0;
    for (size_t i = 0; i < listing.count; ++i) {
        if (listing.entries[i].is_directory) continue;
        paths[sibling_count++] = listing.entries[i].path;
    }
    return rubraview_subtitle_discover(video_path, paths, sibling_count, out, capacity);
}

/* Reads and parses one of them. */
static rubraview_subtitle_track_t subtitle_read(proven_arena_t *arena,
                                                rubraview_subtitle_candidate_t candidate,
                                                const char **out_why) {
    rubraview_subtitle_track_t empty = {0};
    proven_u8str_view_t text = rubraview_pal_fs_read_file(arena, candidate.path, SUBTITLE_MAX_BYTES);
    if (text.size == 0) { if (out_why) *out_why = T("the subtitle file could not be read"); return empty; }
    /* A Korean .smi is nearly always CP949, and the parser reads UTF-8.
       The archive-name check is a UTF-8 validator, so it answers this
       question too; bytes that are not UTF-8 are read in the machine's
       own code page (0). */
    bool transcoded = false;
    if (rubraview_archive_filename_detect(text, false) == RUBRAVIEW_ENCODING_NEEDS_FALLBACK) {
        proven_u8str_view_t converted = rubraview_pal_transcode_codepage(arena, text, 0);
        if (converted.size > 0) { text = converted; transcoded = true; }
    }
    rubraview_subtitle_track_t track = rubraview_subtitle_parse(arena, text, candidate.format);
    /* RV-115: where it came from and how it was read, for saving it again. */
    track.source_path = candidate.path;
    track.source_transcoded = transcoded;
    if (track.count == 0) { if (out_why) *out_why = T("the subtitle file held no usable lines"); return empty; }
    if (out_why) *out_why = NULL;
    return track;
}

/* RV-369 (R404.2): a song's .lrc (RV-406: or a subtitle just written somewhere), read as the subtitle editor's track (the subtitle region emptied first). */
bool lyrics_track_load(app_state_t *app, proven_u8str_view_t lrc_path) {
    subs_drop(app);
    proven_arena_t *a = subs_arena(app, SUBTITLE_PARSE_BYTES + lrc_path.size + 1);
    proven_result_mem_mut_t kept = proven_arena_alloc(a, lrc_path.size + 1);   /* the path outlives the caller's buffer */
    if (!proven_is_ok(kept.err)) return false;
    proven_sys_mem_copy(kept.value.ptr, lrc_path.ptr, lrc_path.size);
    kept.value.ptr[lrc_path.size] = 0;
    rubraview_subtitle_candidate_t one = { .path = { .ptr = kept.value.ptr, .size = lrc_path.size }, .format = rubraview_subtitle_format_for_name(lrc_path) };
    rubraview_subtitle_track_t track = subtitle_read(a, one, NULL);
    if (track.count == 0) return false;
    app->subtitle = track;
    return true;
}

/* What `--probe-media` reports: the first subtitle file, read. */
rubraview_subtitle_track_t subtitle_find(proven_arena_t *arena, proven_u8str_view_t video_path,
                                                proven_u8str_view_t *out_name, const char **out_why) {
    rubraview_subtitle_track_t empty = {0};
    if (out_name) *out_name = PROVEN_LIT("");
    rubraview_subtitle_candidate_t found[SUBTITLE_MAX_CANDIDATES];
    size_t count = subtitle_candidates(arena, video_path, found, SUBTITLE_MAX_CANDIDATES, out_why);
    if (count == 0) return empty;
    rubraview_subtitle_track_t track = subtitle_read(arena, found[0], out_why);
    if (track.count > 0 && out_name) *out_name = rubraview_path_basename(found[0].path);
    return track;
}

/* One entry of the track list a subtitle file gives: a text file is one, a DVD index and a SAMI file one for each
   language they hold, so `C` walks them like any other track. */
typedef struct sub_entry {
    rubraview_subtitle_candidate_t file;
    int32_t which;                    /* the language's place in the file */
    proven_u8str_view_t language;
} sub_entry_t;

/* The subtitle files beside the film, each looked into for its languages; the strings are `keep`'s. It touches nothing
   of the viewer's, so it runs on the share's thread too. `song`: an .lrc is the song's lyrics, not a track (RV-369). */
static size_t subtitle_entries(proven_arena_t *keep, proven_u8str_view_t video_path, bool song, const atomic_bool *stop,
                               sub_entry_t out[SUBTITLE_MAX_CANDIDATES]) {
    rubraview_subtitle_candidate_t found[SUBTITLE_MAX_CANDIDATES];
    size_t found_count = subtitle_candidates(keep, video_path, found, SUBTITLE_MAX_CANDIDATES, NULL), n = 0;
    void *mem = found_count ? rubraview_alloc(SUBTITLE_PARSE_BYTES) : NULL;
    for (size_t i = 0; i < found_count && n < SUBTITLE_MAX_CANDIDATES; ++i) {
        if (stop && atomic_load(stop)) break;
        rubraview_subtitle_format_t format = found[i].format;
        if (song && format == RUBRAVIEW_SUBTITLE_LRC) continue;
        proven_u8str_view_t named = rubraview_subtitle_language_tag(video_path, found[i].path), tags[SUBTITLE_MAX_CANDIDATES];
        size_t languages = 0;
        if (mem && format != RUBRAVIEW_SUBTITLE_PGS) {   /* one `.sup` is one language, and it is not text */
            proven_arena_t look = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t *)mem, .size = SUBTITLE_PARSE_BYTES });
            if (format == RUBRAVIEW_SUBTITLE_VOBSUB) {
                languages = rubraview_vobsub_languages(rubraview_pal_fs_read_file(&look, found[i].path, VOBSUB_MAX_IDX_BYTES), tags, SUBTITLE_MAX_CANDIDATES);
            } else {
                rubraview_subtitle_track_t peek = subtitle_read(&look, found[i], NULL);
                languages = rubraview_subtitle_languages(&peek, tags, SUBTITLE_MAX_CANDIDATES);
            }
        }
        for (size_t k = 0; k < (languages ? languages : 1) && n < SUBTITLE_MAX_CANDIDATES; ++k) {
            /* A DVD index names its own languages, a SAMI file too; the others go by the file's name. */
            bool own = k < languages && tags[k].size > 0 &&
                       (k > 0 || format == RUBRAVIEW_SUBTITLE_VOBSUB || format == RUBRAVIEW_SUBTITLE_SMI);
            proven_u8str_view_t language = own ? tags[k] : named;
            proven_result_mem_mut_t copy = proven_arena_alloc(keep, language.size + 1);
            if (!proven_is_ok(copy.err)) language = PROVEN_LIT("");
            else {
                proven_sys_mem_copy(copy.value.ptr, language.ptr, language.size);
                copy.value.ptr[language.size] = 0;
                language.ptr = copy.value.ptr;
            }
            out[n++] = (sub_entry_t){ .file = found[i], .which = (int32_t)k, .language = language };
        }
    }
    rubraview_free(mem);
    return n;
}

/* They join the film's tracks; what is kept of them goes to the session's memory. */
static void subtitle_entries_add(app_state_t *app, const sub_entry_t *entries, size_t count) {
    static const char *const FORMAT_NAME[] = { "?", "srt", "smi", "vtt", "ass", "idx", "sup" };
    for (size_t i = 0; i < count && app->subtitle_count < SUBTITLE_MAX_CANDIDATES; ++i) {
        size_t at = app->subtitle_count++;
        app->subtitle_files[at] = entries[i].file;
        app->subtitle_files[at].path = app_keep(app, entries[i].file.path);
        app->subtitle_vobsub_stream[at] = entries[i].which;
        size_t format = (size_t)entries[i].file.format;
        rubraview_track_t track = {
            .kind = RUBRAVIEW_TRACK_SUBTITLE,
            .is_external = true,          /* a file beside the video, not a stream in it */
            .stream_index = (int32_t)at,  /* into app->subtitle_files, not the container */
            .language = app_keep(app, entries[i].language),
            .title = rubraview_path_basename(app->subtitle_files[at].path),
            .codec = cstr(FORMAT_NAME[format < sizeof FORMAT_NAME / sizeof *FORMAT_NAME ? format : 0]),
        };
        rubraview_tracks_add(&app->tracks, track);
    }
}

/* Puts the film's tracks — its own sound, and every subtitle file beside
   it — into one list, and turns on the subtitle the reader would want
   (§3.16.2). Subtitles are "off" as well as every file: that is a
   choice, so it is in the cycle. */
void tracks_prepare(app_state_t *app, proven_u8str_view_t video_path) {
    app->tracks = rubraview_tracks_create();
    app->subtitle_last = -1;
    app->subtitle_count = 0;
    if (app->media) rubraview_pal_media_tracks(app->media, &app->tracks);

    /* RFC-0006: the folder listed and each file looked into, for the moment. */
    rubraview_scratch_t sc;
    proven_arena_t *sa = scratch_begin(app, &sc, 4u << 20);
    sub_entry_t entries[SUBTITLE_MAX_CANDIDATES];
    size_t n = subtitle_entries(sa, video_path, app->media && !app->media_info.has_video, NULL, entries);
    subtitle_entries_add(app, entries, n);   /* kept before the block goes back: a block given back holds the pool's own links */
    scratch_end(app, &sc);
}

/* Shows one subtitle track, or none when `index` is -1. */
/* The picture subtitles go with the film they belong to. */
static void vobsub_clear(app_state_t *app) {
    if (app->vobsub_texture) rubraview_pal_texture_destroy(app->vobsub_texture);
    app->vobsub_texture = NULL;
    app->vobsub_texture_cue = -1;
    app->vobsub_texture_w = app->vobsub_texture_h = 0;
    app->vobsub = (rubraview_vobsub_track_t){0};
    app->vobsub_sub = PROVEN_LIT("");
    rubraview_pal_fs_unmap(&app->vobsub_map);
}

/* `movie.idx` names the index; its pictures are in `movie.sub` beside it. */
static void vobsub_load(app_state_t *app, proven_u8str_view_t idx_path, size_t language) {
    vobsub_clear(app);
    proven_arena_t *sa = subs_arena(app, 4u * VOBSUB_MAX_IDX_BYTES);
    proven_u8str_view_t idx_text = rubraview_pal_fs_read_file(sa, idx_path, VOBSUB_MAX_IDX_BYTES);
    if (idx_text.size == 0) return;

    /* The whole path, not just the name: the viewer is not always
       started in the film's folder. */
    proven_u8str_view_t sub_path = rubraview_path_with_ext(sa, idx_path, ".sub");
    if (sub_path.size == 0) return;
    app->vobsub_sub = map_subtitle_file(sub_path, &app->vobsub_map, VOBSUB_MAX_SUB_BYTES);
    if (app->vobsub_sub.size == 0) {
        osd_say(app, TU8("the .sub file beside the index is missing"));
        return;
    }
    if (!app->vobsub_pixels) {
        proven_result_mem_mut_t mem = proven_arena_alloc(app->arena, RUBRAVIEW_VOBSUB_MAX_PIXELS);
        if (!proven_is_ok(mem.err)) return;
        app->vobsub_pixels = (uint8_t*)mem.value.ptr;
    }
    app->vobsub = rubraview_vobsub_index(sa, idx_text, language);
}

/* `movie.sup` is the whole of it: no index, no second file. */
static void pgs_clear(app_state_t *app) {
    if (app->pgs_texture) rubraview_pal_texture_destroy(app->pgs_texture);
    app->pgs_texture = NULL;
    app->pgs_texture_cue = -1;
    app->pgs_texture_w = app->pgs_texture_h = 0;
    app->pgs = (rubraview_pgs_track_t){0};
    app->pgs_bytes = PROVEN_LIT("");
    rubraview_pal_fs_unmap(&app->pgs_map);
}

static void pgs_load(app_state_t *app, proven_u8str_view_t sup_path) {
    pgs_clear(app);
    app->pgs_bytes = map_subtitle_file(sup_path, &app->pgs_map, PGS_MAX_SUP_BYTES);
    if (app->pgs_bytes.size == 0) {
        osd_say(app, TU8("the subtitle file could not be read"));
        return;
    }
    if (!app->pgs_pixels) {
        proven_result_mem_mut_t mem = proven_arena_alloc(app->arena, RUBRAVIEW_PGS_MAX_PIXELS);
        if (!proven_is_ok(mem.err)) return;
        app->pgs_pixels = (uint8_t*)mem.value.ptr;
    }
    app->pgs = rubraview_pgs_index(subs_arena(app, 16u << 20), rubraview_mem_view((const uint8_t*)app->pgs_bytes.ptr, app->pgs_bytes.size));
}

/* The sync the reader set by hand for this film comes back — for a text
   track and for a picture one alike, since one offset moves them all. */
static void subtitle_restore_offset(app_state_t *app) {
    if (app->media_page >= 0 && (size_t)app->media_page < page_count(app) &&
        proven_u8str_view_eq(app->subtitle_offset_for, app->source.pages[app->media_page].path)) {
        app->subtitle.offset_seconds = app->subtitle_offset_seconds;
    }
}

static void subtitle_shown(app_state_t *app, int32_t index);
void subs_blank_file(app_state_t *app, proven_u8str_view_t path);

/* RV-404: a track inside the film no longer wanted. */
static void subtitle_wait_drop(app_state_t *app) {
    if (!app->subtitle_wait) return;
    app->subtitle_wait = 0;
    char *text = NULL;
    size_t len = 0;
    (void)rubraview_pal_media_subtitle_read(app->media, -1, &text, &len);
    rubraview_free(text);
}

int32_t subtitle_wanted(const app_state_t *app) { return app->subtitle_wait ? app->subtitle_wait - 1 : app->tracks.current_subtitle; }

/* RV-404: a track inside the film, asked for by subtitle_select, shown once the player's thread has read it. */
void subtitle_wait_poll(app_state_t *app) {
    if (!app->subtitle_wait) return;
    int32_t index = app->subtitle_wait - 1;
    double now = rubraview_pal_time_now_seconds();
    if (!app->media || (size_t)index >= app->tracks.count) { app->subtitle_wait = 0; return; }
    if (now < app->subtitle_wait_next) return;
    app->subtitle_wait_next = now + 0.2;
    char *text = NULL;
    size_t len = 0;
    rubraview_subtitle_reading_t state = rubraview_pal_media_subtitle_read(app->media, app->tracks.tracks[index].stream_index, &text, &len);
    if (state == RUBRAVIEW_SUBTITLE_READ_WAIT) return;
    app->subtitle_wait = 0;
    if (state == RUBRAVIEW_SUBTITLE_READ_READY) {
        proven_arena_t *sa = subs_arena(app, SUBTITLE_PARSE_BYTES + len + 1);
        proven_result_mem_mut_t kept = proven_arena_alloc(sa, len + 1);   /* the cues point into it */
        if (proven_is_ok(kept.err)) {
            proven_sys_mem_copy(kept.value.ptr, text, len + 1);
            app->subtitle = rubraview_subtitle_parse(sa, (proven_u8str_view_t){ .ptr = kept.value.ptr, .size = len }, RUBRAVIEW_SUBTITLE_SRT);
            subtitle_shown(app, index);
        }
    }
    rubraview_free(text);
    if (app->tracks.current_subtitle == index) subtitle_say(app);
    else osd_say(app, TU8("this backend cannot read that subtitle stream"));
}

void subtitle_select(app_state_t *app, int32_t index) {
    /* RV-115: moved or edited and not saved — said, since it cannot be asked here. */
    if (rubraview_subtitle_changed(&app->subtitle)) osd_say(app, TU8("the subtitle's changes were not saved"));
    subtitle_wait_drop(app);
    vobsub_clear(app);
    pgs_clear(app);
    app->subtitle = (rubraview_subtitle_track_t){0};
    subs_drop(app);
    app->subtitle_name = PROVEN_LIT("");
    app->tracks.current_subtitle = -1;
    app->subs_timing = false;
    if (app->media && !app->media_info.has_video) { app->music_lyrics = app->music_own_lyrics; app->lyrics_shift = 0.0; }   /* RV-406 */
    if (index < 0 || (size_t)index >= app->tracks.count) return;
    const rubraview_track_t *track = &app->tracks.tracks[index];
    if (track->kind != RUBRAVIEW_TRACK_SUBTITLE) return;

    if (track->is_external) {
        if (track->stream_index < 0 || (size_t)track->stream_index >= app->subtitle_count) return;
        if (app->subtitle_files[track->stream_index].format == RUBRAVIEW_SUBTITLE_VOBSUB) {
            vobsub_load(app, app->subtitle_files[track->stream_index].path,
                        (size_t)app->subtitle_vobsub_stream[track->stream_index]);
            if (app->vobsub.count == 0) return;
            proven_u8str_view_t picture_label = rubraview_track_label(rubraview_mem_mut(app->subtitle_label, sizeof(app->subtitle_label)),
                                                          &app->tracks, index);
            app->subtitle_name = track->title.size > 0 ? track->title : picture_label;
            app->tracks.current_subtitle = index;
            subtitle_restore_offset(app);
            return;
        }
        if (app->subtitle_files[track->stream_index].format == RUBRAVIEW_SUBTITLE_PGS) {
            pgs_load(app, app->subtitle_files[track->stream_index].path);
            if (app->pgs.count == 0) return;
            proven_u8str_view_t picture_label = rubraview_track_label(rubraview_mem_mut(app->subtitle_label, sizeof(app->subtitle_label)),
                                                          &app->tracks, index);
            app->subtitle_name = track->title.size > 0 ? track->title : picture_label;
            app->tracks.current_subtitle = index;
            subtitle_restore_offset(app);
            return;
        }
        app->subtitle = subtitle_read(subs_arena(app, SUBTITLE_PARSE_BYTES), app->subtitle_files[track->stream_index], NULL);
        if (app->subtitle.count == 0) subs_blank_file(app, app->subtitle_files[track->stream_index].path);   /* RV-407 */
        /* One file, several languages: show the one this track stands for. */
        proven_u8str_view_t tags[SUBTITLE_MAX_CANDIDATES];
        size_t n = rubraview_subtitle_languages(&app->subtitle, tags, SUBTITLE_MAX_CANDIDATES);
        size_t which = (size_t)app->subtitle_vobsub_stream[track->stream_index];
        if (n > 1 && which < n) app->subtitle.shown_language = tags[which];
    } else {
        /* §3.16.1 / D-12: a stream inside the file. Reading it walks the
           whole container once: RV-404, a thread of the player's does, and
           subtitle_wait_poll shows it when it is read. */
        char *text = NULL;
        size_t len = 0;
        if (rubraview_pal_media_subtitle_read(app->media, track->stream_index, &text, &len) != RUBRAVIEW_SUBTITLE_READ_WAIT) {
            rubraview_free(text);
            osd_say(app, TU8("this backend cannot read that subtitle stream"));
            return;
        }
        app->subtitle_wait = index + 1;
        app->subtitle_wait_next = 0.0;
        osd_say(app, TU8("reading the subtitles out of the file"));
        return;
    }
    subtitle_shown(app, index);
}

/* The track read is the one on: its name, and the sync set for the film. */
static void subtitle_shown(app_state_t *app, int32_t index) {
    const rubraview_track_t *track = &app->tracks.tracks[index];
    if (app->subtitle.count == 0 && !app->subtitle.made) return;
    /* A stream inside a file often has no name of its own, so the OSD
       uses the same label the track menu shows. */
    proven_u8str_view_t label = rubraview_track_label(rubraview_mem_mut(app->subtitle_label, sizeof(app->subtitle_label)),
                                          &app->tracks, index);
    app->subtitle_name = track->title.size > 0 ? track->title : label;
    app->tracks.current_subtitle = index;
    subtitle_restore_offset(app);
    if (app->media && !app->media_info.has_video) music_words_from_track(app);   /* RV-406 (R455.1) */
}

/* RV-406 (R455.1): the subtitle to turn on by itself. A song's own .lrc comes first, and only a file beside it counts. */
static int32_t subtitle_first(app_state_t *app) {
    bool song = app->media && !app->media_info.has_video;
    if (song && app->music_lrc_beside) return -1;
    int32_t want = rubraview_tracks_choose(&app->tracks, RUBRAVIEW_TRACK_SUBTITLE,
                                           rubraview_settings_get_text(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("subtitle_language")));
    if (song && want >= 0 && (size_t)want < app->tracks.count && !app->tracks.tracks[want].is_external) return -1;
    return want;
}

/* Every file beside the song has been looked at: with no words at all, LRCLIB is asked (RV-323). */
static void song_words_settled(app_state_t *app, proven_u8str_view_t path) {
    if (app->media && !app->media_info.has_video && !app->media_info.live) lyricsnet_song(app, path, app->music_lyrics.count > 0);
}

#define SUB_JOB_ARENA_BYTES (1u << 20)

typedef struct sub_job {
    atomic_bool stop;
    atomic_int  done;
    atomic_int refs;
    uint32_t   serial;
    int32_t    page;
    char       path[2048];
    size_t     path_len;
    HWND       hwnd;
    HANDLE     thread;
    void      *mem;
    proven_arena_t arena;
    bool       song;
    sub_entry_t entries[SUBTITLE_MAX_CANDIDATES];
    size_t     entry_count;
} sub_job_t;

static void sub_job_free(sub_job_t *j) {
    if (!j) return;
    if (j->thread) CloseHandle(j->thread);
    rubraview_free(j->mem);
    rubraview_free(j);
}

static void sub_job_release(sub_job_t *j) {
    if (j && atomic_fetch_sub(&j->refs, 1) == 1) sub_job_free(j);
}

static DWORD WINAPI sub_job_run(LPVOID arg) {
    sub_job_t *j = (sub_job_t*)arg;
    proven_u8str_view_t vp = rubraview_bytes_view(j->path, j->path_len);
    if (!atomic_load(&j->stop) && iogov_rt_pace_bg_atomic(&j->stop, 2)) {
        j->entry_count = subtitle_entries(&j->arena, vp, j->song, &j->stop, j->entries);
        iogov_rt_release(2, -1.0, 0, true);   /* a listing and some whole files: no measure of one read */
    }
    atomic_store(&j->done, 1);
    if (j->hwnd) PostMessageW(j->hwnd, WM_NULL, 0, 0);
    sub_job_release(j);
    return 0;
}

void subtitle_job_drop(app_state_t *app) {
    subtitle_wait_drop(app);
    sub_job_t *j = (sub_job_t*)app->subtitle_job;
    if (!j) return;
    app->subtitle_job = NULL;
    atomic_store(&j->stop, 1);
    iogov_rt_wake_all();
    if (!atomic_load(&j->done) && j->thread) CancelSynchronousIo(j->thread);
    sub_job_release(j);
}

void subtitle_job_remap_page(app_state_t *app, int32_t old_page, int32_t new_page) {
    sub_job_t *j = (sub_job_t*)app->subtitle_job;
    if (j && j->page == old_page) j->page = new_page;
}

void subtitle_job_poll(app_state_t *app) {
    sub_job_t *j = (sub_job_t*)app->subtitle_job;
    if (!j || !atomic_load(&j->done)) return;
    app->subtitle_job = NULL;
    proven_u8str_view_t video_path = rubraview_bytes_view(j->path, j->path_len);
    bool same_page = app->media && app->media_page >= 0 && (size_t)app->media_page < page_count(app) &&
                     (j->page == app->media_page || rubraview_path_same(app->source.pages[app->media_page].path, video_path));
    if (j->serial == app->source_serial && same_page) {
        subtitle_entries_add(app, j->entries, j->entry_count);
        /* Never override a manual subtitle pick or explicit off state with late discovery. */
        if (!app->subtitle_user_chose && subtitle_wanted(app) < 0) {
            int32_t want = subtitle_first(app);
            /* One inside the film is read by walking the whole file: over a share that is minutes with the film
               standing still, so it is said to be there and left to the reader. */
            if (want >= 0 && (size_t)want < app->tracks.count && !app->tracks.tracks[want].is_external)
                osd_say(app, TU8("this film has subtitles inside it; on a network drive they are read only when chosen"));
            else subtitle_select(app, want);
            if (app->subtitle.count > 0) {
                char line[256];
                int n = rubraview_fmt(line, sizeof(line), T("subtitles: {}"),
                                 PROVEN_ARG(rubraview_bytes_view(app->subtitle_name.ptr, (int)app->subtitle_name.size)));
                if (n > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)n });
            }
        }
        song_words_settled(app, video_path);
    }
    sub_job_release(j);
}

static void subtitle_load(app_state_t *app, proven_u8str_view_t video_path) {
    subtitle_job_drop(app);
    if (rubraview_pal_net_is_remote(video_path) && video_path.size < 2048) {
        /* RV-393: keep remote video startup instant — discover beside-file subtitles off-thread. */
        rubraview_pal_media_tracks(app->media, &app->tracks);
        proven_u8str_view_t sound = rubraview_settings_get_text(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("audio_language"));
        if (sound.size > 0 && app->media) {
            int32_t want = rubraview_tracks_choose(&app->tracks, RUBRAVIEW_TRACK_AUDIO, sound);
            if (want >= 0 && want != app->tracks.current_audio && (size_t)want < app->tracks.count &&
                rubraview_pal_media_select_audio_track(app->media, app->tracks.tracks[want].stream_index)) {
                app->tracks.current_audio = want;
            }
        }
        sub_job_t *j = (sub_job_t*)rubraview_alloc_zero(1, sizeof(*j));
        void *mem = j ? rubraview_alloc(SUB_JOB_ARENA_BYTES) : NULL;
        if (j && mem) {
            j->mem = mem;
            j->arena = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t*)mem, .size = SUB_JOB_ARENA_BYTES });
            proven_sys_mem_copy(j->path, video_path.ptr, video_path.size);
            j->path[video_path.size] = '\0';
            j->path_len = video_path.size;
            j->serial = app->source_serial;
            j->page = app->media_page;
            j->song = app->media && !app->media_info.has_video;
            j->hwnd = (HWND)rubraview_pal_window_native_handle(app->window);
            atomic_init(&j->refs, 2);
            j->thread = CreateThread(NULL, 0, sub_job_run, j, 0, NULL);
            if (j->thread) { app->subtitle_job = j; return; }
        }
        sub_job_free(j);
        song_words_settled(app, video_path);
        return;
    }
    tracks_prepare(app, video_path);
    /* §3.16.2: the preferred language decides; with none set, the first
       file wins. Parsing happens now, and only for the one chosen. */
    subtitle_select(app, subtitle_first(app));
    song_words_settled(app, video_path);
    /* RV-107: and the sound in the language asked for, when the film has one. */
    proven_u8str_view_t sound = rubraview_settings_get_text(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("audio_language"));
    if (sound.size > 0 && app->media) {
        int32_t want = rubraview_tracks_choose(&app->tracks, RUBRAVIEW_TRACK_AUDIO, sound);
        if (want >= 0 && want != app->tracks.current_audio && (size_t)want < app->tracks.count &&
            rubraview_pal_media_select_audio_track(app->media, app->tracks.tracks[want].stream_index)) {
            app->tracks.current_audio = want;
        }
    }
}

/* ---- RV-081: music that outlives its page ---- */

bool bgm_pause_for_sound(const app_state_t *app) {
    return rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("bgm_pause_on_video")) != 0.0;
}

void bgm_do(app_state_t *app, rubraview_bgm_action_t action) {
    if (!app->bgm_media) return;
    if (action == RUBRAVIEW_BGM_DO_PAUSE && !app->bgm_paused) {
        rubraview_pal_media_set_paused(app->bgm_media, true);
        app->bgm_paused = true;
    } else if (action == RUBRAVIEW_BGM_DO_RESUME && app->bgm_paused) {
        rubraview_pal_media_set_paused(app->bgm_media, false);
        app->bgm_paused = false;
    }
}

void bgm_close(app_state_t *app) {
    if (app->bgm_media) rubraview_pal_media_close(app->bgm_media);
    app->bgm_media = NULL;
    app->bgm_info = (rubraview_media_info_t){0};
    app->bgm_page = -1;
    app->bgm_position = 0.0;
    app->bgm_paused = false;
    app->bgm_tags = (rubraview_tags_t){0};   /* RFC-0006: its words given back with it */
    if (app->mem) rubraview_region_reset(&app->mem->bgm);
    (void)rubraview_bgm_event(&app->bgm, RUBRAVIEW_BGM_MUSIC_CLOSED, bgm_pause_for_sound(app));
}

/* The page is leaving but the track is not: the player is moved out of
   the page's hands and goes on playing behind whatever is opened next.
   Nothing is opened or decoded again — it is the same player. */
static bool bgm_adopt(app_state_t *app) {
    if (!app->media || app->media_info.has_video || app->media_ended) return false;
    if (!app->media_info.has_audio) return false;
    if (app->media_page < 0 || (size_t)app->media_page >= page_count(app)) return false;
    if (!rubraview_tags_is_music_name(rubraview_path_basename(app->source.pages[app->media_page].path))) return false;

    bgm_close(app);                 /* only one piece of background music at a time */
    music_next_close(app);          /* and no track waiting behind it */

    app->bgm_media = app->media;
    app->bgm_info = app->media_info;
    app->bgm_page = app->media_page;
    app->bgm_position = app->media_position;
    app->bgm_tags = app->music_tags;   /* its words outlive the page too */
    if (app->mem) {
        /* RFC-0006: and the region they are in goes with them — the media and the background
           music's regions change places whole, nothing copied (VM, 2026-10-18: turning through
           thirty songs kept every one, as each became the background music for a moment). */
        rubraview_region_t held = app->mem->bgm;
        app->mem->bgm = app->mem->media;
        app->mem->media = held;
    }
    app->bgm_paused = app->media_paused;
    app->media = NULL;
    app->media_page = -1;
    app->media_ended = false;
    app->media_progress_pos = -1.0;   /* 1.25.2: counted from now, not from the film before */
    app->media_progress_at = rubraview_pal_time_now_seconds();
    app->media_has_frame = false;
    app->media_sought = false;

    /* The page it came from is gone, so nothing is sounding on screen —
       otherwise the arbiter would see the track's own page as a rival
       and stand the music aside from itself. */
    (void)rubraview_bgm_event(&app->bgm, RUBRAVIEW_BGM_PAGE_QUIET, bgm_pause_for_sound(app));
    bgm_do(app, rubraview_bgm_event(&app->bgm, RUBRAVIEW_BGM_MUSIC_OPENED, bgm_pause_for_sound(app)));
    return true;
}

/* Back to the page the music came from: the same player takes its place
   again, at the moment it has reached. */
static bool bgm_release_to_page(app_state_t *app, int32_t index) {
    if (!app->bgm_media || index < 0 || index != app->bgm_page) return false;
    app->media = app->bgm_media;
    app->media_info = app->bgm_info;
    app->media_page = index;
    app->media_paused = app->bgm_paused;
    app->media_position = app->bgm_position;
    app->media_ended = false;
    app->media_progress_pos = -1.0;   /* 1.25.2: counted from now, not from the film before */
    app->media_progress_at = rubraview_pal_time_now_seconds();
    app->media_has_frame = false;
    app->media_sought = false;
    app->media_title_tenth = -1;
    app->media_master = rubraview_media_master_for(app->media_info.has_audio, app->media_info.audio_output);
    app->media_clock = rubraview_media_clock_create(app->media_master, app->bgm_position,
                                                    rubraview_pal_time_now_seconds());
    rubraview_media_clock_set_rate(&app->media_clock, media_rate(app), rubraview_pal_time_now_seconds());
    if (!app->media_paused) rubraview_media_clock_resume(&app->media_clock, rubraview_pal_time_now_seconds());

    app->bgm_media = NULL;
    app->bgm_page = -1;
    app->bgm_paused = false;
    (void)rubraview_bgm_event(&app->bgm, RUBRAVIEW_BGM_MUSIC_CLOSED, bgm_pause_for_sound(app));

    music_load(app, app->source.pages[index].path);
    subtitle_load(app, app->source.pages[index].path);
    (void)media_page_ready(app);
    return true;
}

/* Once a pass: keep the background music's own position, and notice when
   it has played itself out. */
void bgm_tick(app_state_t *app) {
    if (!app->bgm_media) return;
    if (!app->bgm_paused) {
        double heard = 0.0, at = 0.0;
        if (rubraview_pal_media_audio_position(app->bgm_media, &heard, &at)) app->bgm_position = heard;
        /* The backend says "finished" before the device has been heard
           out (the same early word the crossfade ran into, T084), so the
           track is only let go once it has actually reached its end. */
        if (rubraview_pal_media_stopped(app->bgm_media) ||   /* RV-176: its FFmpeg stopped: on to the next */
            (rubraview_pal_media_finished(app->bgm_media) &&
             (app->bgm_info.duration_seconds <= 0.0 ||
              app->bgm_position >= app->bgm_info.duration_seconds - 0.25))) {
            bgm_close(app);
        }
    }
}

typedef struct film_open film_open_t;
static void media_adopt(app_state_t *app, int32_t index, proven_u8str_view_t path, rubraview_media_open_result_t opened,
                        rubraview_media_failure_t why, const film_open_t *fo);

/* ---- RV-157: a station connected to off the main thread ----
   A station that does not answer holds FFmpeg for up to its time limit; the window does not wait with it. The
   job is the page's: turning away lets it go, and a player it opens after that is closed by its own thread. */
typedef struct station_job {
    HANDLE thread;
    volatile LONG state;              /* 0 connecting, 1 done (the main thread's to take), 2 let go (the thread's to close) */
    int32_t page;
    rubraview_window_t *wake;
    rubraview_media_open_result_t result;
    /* RV-158: the addresses tried, in order: the station's, its list's fall-backs, those of a list one of them names */
    char tries[RUBRAVIEW_STREAM_MAX_TRIES][RUBRAVIEW_STREAM_URL_MAX];
    bool fetched[RUBRAVIEW_STREAM_MAX_TRIES];   /* came out of a fetched list: a list it names is not followed */
    size_t count;
    bool sniffed, nested;
} station_job_t;

/* RV-158: the fall-backs an .asx gave a station's address, kept while the program runs (the page has only one). */
#define STATION_ALTS_MAX 128
typedef struct station_alts {
    char *primary;
    char *alts[RUBRAVIEW_PLAYLIST_MAX_ALTERNATES];
    size_t count;
} station_alts_t;
static station_alts_t g_station_alts[STATION_ALTS_MAX];
static size_t g_station_alts_next;

static char *dup_view(proven_u8str_view_t v) {
    char *s = (char *)rubraview_alloc(v.size + 1);
    if (s) { proven_sys_mem_copy(s, v.ptr, v.size); s[v.size] = '\0'; }
    return s;
}

void station_alts_note(const rubraview_playlist_entry_t *e) {
    if (e->alternate_count == 0) return;
    station_alts_t *slot = &g_station_alts[g_station_alts_next++ % STATION_ALTS_MAX];
    rubraview_free(slot->primary);
    for (size_t i = 0; i < slot->count; ++i) rubraview_free(slot->alts[i]);
    *slot = (station_alts_t){ .primary = dup_view(e->path) };
    for (size_t i = 0; i < e->alternate_count && i < RUBRAVIEW_PLAYLIST_MAX_ALTERNATES; ++i)
        if ((slot->alts[slot->count] = dup_view(e->alternates[i])) != NULL) slot->count++;
}

static const station_alts_t *station_alts_of(proven_u8str_view_t primary) {
    for (size_t i = 0; i < STATION_ALTS_MAX; ++i) {
        const station_alts_t *s = &g_station_alts[i];
        if (s->primary && proven_u8str_view_eq(proven_u8str_view_from_cstr(s->primary), primary)) return s;
    }
    return NULL;
}

static bool station_try_add(station_job_t *job, proven_u8str_view_t address, bool fetched) {
    if (job->count >= RUBRAVIEW_STREAM_MAX_TRIES || address.size >= RUBRAVIEW_STREAM_URL_MAX || !rubraview_stream_is_address(address)) return false;
    for (size_t i = 0; i < job->count; ++i) if (proven_u8str_view_eq(proven_u8str_view_from_cstr(job->tries[i]), address)) return false;
    proven_sys_mem_copy(job->tries[job->count], address.ptr, address.size);
    job->tries[job->count][address.size] = '\0';
    job->fetched[job->count++] = fetched;
    return true;
}

char *list_text_decode(proven_u8str_view_t raw, size_t *len);

/* RV-158: the list an address names (or, `sniffing`, what an address that would not play answers with), fetched
   and read as a list file is; its stations join the tries. A list it names in turn is not followed. */
static void station_list_take(station_job_t *job, proven_u8str_view_t address, bool sniffing) {
    uint8_t *raw = (uint8_t *)rubraview_alloc(RUBRAVIEW_STREAM_LIST_MAX);
    int64_t got = raw ? rubraview_pal_ffmpeg_fetch(address, raw, RUBRAVIEW_STREAM_LIST_MAX) : -1;
    size_t room = 1u << 20;
    void *mem = got > 0 ? rubraview_alloc(room) : NULL;
    if (mem) {
        size_t len = 0;
        proven_u8str_view_t bytes = proven_u8str_view_from_bytes(raw, (size_t)got);
        char *text = list_text_decode(bytes, &len);
        proven_arena_t arena = proven_arena_create((proven_mem_mut_t){ .ptr = mem, .size = room });
        /* by its text: the address's name may carry a query, and one that answered a list has none to go by */
        rubraview_playlist_t pl = rubraview_playlist_parse_named(&arena, sniffing ? PROVEN_LIT("") : rubraview_path_basename(address),
                                                                 text ? proven_u8str_view_from_bytes(text, len) : bytes);
        for (size_t i = 0; i < pl.count; ++i) {
            const rubraview_playlist_entry_t *e = &pl.entries[i];
            for (size_t k = 0; k <= e->alternate_count; ++k) {
                proven_u8str_view_t a = k == 0 ? e->path : e->alternates[k - 1];
                if (rubraview_stream_is_list_address(a)) { job->nested = true; continue; }
                (void)station_try_add(job, a, true);
            }
        }
        rubraview_free(text);
    }
    rubraview_free(mem);
    rubraview_free(raw);
}

static DWORD WINAPI station_job_run(LPVOID arg) {
    station_job_t *job = (station_job_t*)arg;
    job->result = (rubraview_media_open_result_t){ .media = NULL, .failure = RUBRAVIEW_MEDIA_FAIL_STATION };
    for (size_t i = 0; i < job->count && !job->result.media; ++i) {
        if (InterlockedCompareExchange(&job->state, 2, 2) == 2) break;   /* let go: no more tries */
        proven_u8str_view_t address = proven_u8str_view_from_cstr(job->tries[i]);
        if (rubraview_stream_is_list_address(address)) {
            if (job->fetched[i]) job->nested = true;
            else station_list_take(job, address, false);
            continue;
        }
        rubraview_media_open_result_t r = rubraview_pal_media_open(address, RUBRAVIEW_BACKEND_FFMPEG, NULL);
        if (r.media) { job->result = r; break; }
        if (r.failure != RUBRAVIEW_MEDIA_OPENED) job->result.failure = r.failure;
        /* the station's own address answered with something that is not a stream: a list, perhaps */
        if (!job->fetched[i] && !job->sniffed) { job->sniffed = true; station_list_take(job, address, true); }
    }
    if (InterlockedCompareExchange(&job->state, 1, 0) == 2) {
        if (job->result.media) rubraview_pal_media_close(job->result.media);
        rubraview_free(job);
        return 0;
    }
    rubraview_pal_window_wake(job->wake);
    return 0;
}

static void station_job_leave(app_state_t *app) {
    station_job_t *job = app->station_job;
    if (!job) return;
    app->station_job = NULL;
    HANDLE thread = job->thread;
    if (InterlockedCompareExchange(&job->state, 2, 0) == 1) {   /* it had finished: closed here */
        WaitForSingleObject(thread, INFINITE);
        if (job->result.media) rubraview_pal_media_close(job->result.media);
        rubraview_free(job);
    }
    CloseHandle(thread);   /* otherwise the thread closes what it opens, and frees the job */
}

static void station_job_start(app_state_t *app, int32_t index, proven_u8str_view_t path) {
    station_job_leave(app);
    station_job_t *job = (station_job_t*)rubraview_alloc_zero(1, sizeof(*job));
    if (job && station_try_add(job, path, false)) {
        const station_alts_t *alts = station_alts_of(path);   /* RV-158 */
        for (size_t i = 0; alts && i < alts->count; ++i) (void)station_try_add(job, proven_u8str_view_from_cstr(alts->alts[i]), false);
        job->page = index;
        job->wake = app->window;
        job->thread = CreateThread(NULL, 0, station_job_run, job, 0, NULL);
    }
    if (!job || !job->thread) {
        rubraview_free(job);
        media_adopt(app, index, path, (rubraview_media_open_result_t){ .media = NULL, .failure = RUBRAVIEW_MEDIA_FAIL_STATION },
                    RUBRAVIEW_MEDIA_FAIL_STATION, NULL);
        return;
    }
    app->station_job = job;
    osd_say(app, TU8("connecting to the station..."));
}

int32_t station_connecting_page(const app_state_t *app) {
    return app->station_job ? app->station_job->page : -1;
}

/* Once a pass: a station that has answered (or not) becomes its page's player, when its page is still on screen. */
void station_job_poll(app_state_t *app) {
    station_job_t *job = app->station_job;
    if (!job || InterlockedCompareExchange(&job->state, 1, 1) != 1) return;
    app->station_job = NULL;
    WaitForSingleObject(job->thread, INFINITE);
    CloseHandle(job->thread);
    rubraview_media_open_result_t opened = job->result;
    int32_t page = job->page;
    bool nested = job->nested && !opened.media;
    rubraview_free(job);
    if (nested) osd_say(app, TU8("the station's list names another list; that one is not followed"));   /* RV-158 */
    if (page != current_page_index(app) || app->media || (size_t)page >= page_count(app)) {
        if (opened.media) rubraview_pal_media_close(opened.media);
        return;
    }
    media_adopt(app, page, app->source.pages[page].path, opened, RUBRAVIEW_MEDIA_FAIL_STATION, NULL);
    update_window_title(app);
}

/* RV-158: what the station playing says is on, into the title when it changes. */
void station_title_poll(app_state_t *app) {
    char now[sizeof(app->station_title)] = "";
    if (app->media && app->media_info.live) (void)rubraview_pal_media_stream_title(app->media, now, sizeof(now));
    if (rubraview_cstr_cmp(now, app->station_title) == 0) return;
    proven_sys_mem_copy(app->station_title, now, sizeof(now));
    update_window_title(app);
}

/* ---- opening a film, on this thread or ahead on another (RV-261) ---- */

typedef struct film_open {
    char path[MAX_PATH * 4];
    size_t path_size;
    rubraview_decoder_mode_t decoder_mode;
    rubraview_media_backend_t order[2];
    size_t count;
    bool no_ffmpeg, ffmpeg_here, ffmpeg_remote;
    int ffmpeg_place;
    rubraview_ffmpeg_refusal_t ffmpeg_refused;
    size_t tried;
    rubraview_media_backend_t tried_backend[2];
    bool tried_ok[2];
    rubraview_media_failure_t tried_failure[2];
    char tried_detail[2][256];
    rubraview_media_gpu_t gpu;
    /* what came of it */
    rubraview_media_open_result_t opened;
    rubraview_media_failure_t why;
    int32_t hdr_handed;
    bool sound_ffmpeg_tried;   /* RV-318: FFmpeg was asked for a sound Windows could not decode, and played none */
} film_open_t;

static void media_fourcc_str(uint32_t fourcc, char out[16]) {
    if (!fourcc) { rubraview_fmt(out, 16, "none"); return; }
    char c[4] = { (char)(fourcc & 0xFFu), (char)((fourcc >> 8) & 0xFFu),
                  (char)((fourcc >> 16) & 0xFFu), (char)((fourcc >> 24) & 0xFFu) };
    bool ascii = true;
    for (int i = 0; i < 4; ++i) if (c[i] < 0x20 || c[i] > 0x7E) ascii = false;
    if (ascii) { proven_sys_mem_copy(out, c, 4); out[4] = '\0'; }
    else rubraview_fmt(out, 16, "0x{:08X}", PROVEN_ARG((unsigned long)fourcc));
}

/* What the open needs from the viewer's state, taken on the UI thread. */
static void film_open_make(app_state_t *app, int32_t index, proven_u8str_view_t path, film_open_t *fo) {
    *fo = (film_open_t){ .opened = { .media = NULL, .failure = RUBRAVIEW_MEDIA_FAIL_FILE }, .why = RUBRAVIEW_MEDIA_FAIL_FILE };
    fo->path_size = path.size < sizeof fo->path - 1 ? path.size : 0;
    proven_sys_mem_copy(fo->path, path.ptr, fo->path_size);
    /* D-9, D-391: decoder mode and optional fallback. */
    fo->no_ffmpeg = app->media_no_ffmpeg_page == index + 1;   /* RV-176: it stopped on this one */
    fo->decoder_mode = fo->no_ffmpeg ? RUBRAVIEW_DECODER_WINDOWS_ONLY : app->media_decoder;
    fo->ffmpeg_remote = rubraview_pal_ffmpeg_remote();
    fo->ffmpeg_here = !fo->no_ffmpeg && fo->decoder_mode != RUBRAVIEW_DECODER_WINDOWS_ONLY &&
                      rubraview_pal_media_backend_available(RUBRAVIEW_BACKEND_FFMPEG);
    fo->ffmpeg_place = fo->ffmpeg_here ? rubraview_pal_ffmpeg_place() : 0;
    fo->ffmpeg_refused = fo->ffmpeg_here ? RUBRAVIEW_FFMPEG_NOT_REFUSED : rubraview_pal_ffmpeg_refused();
    fo->count = rubraview_media_decoder_order(fo->decoder_mode, fo->ffmpeg_here, fo->order);
    if (fo->count == 0) fo->why = RUBRAVIEW_MEDIA_FAIL_FFMPEG_MISSING;
    /* RV-062: decoding on the graphics card, as [video] hardware_decode
       says — off (the default until it has been measured on a real card),
       on where the card offers decoders, or always (diagnostic). */
    rubraview_media_gpu_t *gpu = &fo->gpu;
    gpu->start_paused = true;   /* RV-402: media_adopt starts it */
    gpu->mode = (int32_t)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("hardware_decode")));
    if (gpu->mode > 0) gpu->device = rubraview_pal_render_video_device(app->renderer, &gpu->decoder_profiles);
    /* RV-150: an HDR film is tone mapped by our shader on the renderer's decode device;
       D-334 follow-up: 8-bit SDR planar YUV also runs there on non-software adapters (or RUBRAVIEW_SDR_GPU). */
    gpu->tone_mapping = (int32_t)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("hdr_tone_mapping")));
    char sdr_env[8] = "";
    DWORD sdr_n = GetEnvironmentVariableA("RUBRAVIEW_SDR_GPU", sdr_env, sizeof(sdr_env));
    if (sdr_n == 0 || sdr_n >= sizeof(sdr_env)) sdr_env[0] = '\0';
    rubraview_render_facts_t rf;
    bool sw_adapter = !rubraview_pal_render_facts(app->renderer, &rf) || rf.warp || rf.screen_copies;
    bool sdr_want = rubraview_sdr_gpu_want(sw_adapter, rubraview_sdr_gpu_env(sdr_env));
    if (gpu->tone_mapping > 0 || sdr_want)
        gpu->shader_device = gpu->device ? gpu->device : rubraview_pal_render_video_device(app->renderer, NULL);
    /* RV-153: [video] hdr_output — an HDR film tone mapped for the HDR screen the window is on (always: any screen) */
    int32_t hdr_out = (int32_t)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("hdr_output")));
    rubraview_pal_render_hdr_display(app->renderer, &app->media_hdr_screen);
    if (gpu->tone_mapping > 0 && !app->hdr_output_refused && (hdr_out == 2 || (hdr_out == 1 && app->media_hdr_screen.hdr))) {
        gpu->hdr_screen_peak = !app->media_hdr_screen.hdr ? app->media_hdr_screen.sdr_white_nits
                             : app->media_hdr_screen.peak_nits > 0.0 ? app->media_hdr_screen.peak_nits : RUBRAVIEW_HDR_DEFAULT_PEAK;
        gpu->hdr_sdr_white = app->media_hdr_screen.sdr_white_nits;
    }
    filmcache_for(app, path);
}

/* The open itself: any thread. */
static void film_open_run(film_open_t *fo) {
    proven_u8str_view_t path = rubraview_bytes_view(fo->path, fo->path_size);
    for (size_t i = 0; i < fo->count; ++i) {
        rubraview_pal_media_log("app: open {} by {}", PROVEN_ARG(path), PROVEN_ARG(fo->order[i] == RUBRAVIEW_BACKEND_FFMPEG ? "FFmpeg" : "Media Foundation"));
        fo->opened = rubraview_pal_media_open(path, fo->order[i], &fo->gpu);
        rubraview_pal_media_log("app: open returned, {}", PROVEN_ARG(fo->opened.media ? "opened" : "failed"));
        if (fo->tried < 2) {
            size_t k = fo->tried++;
            fo->tried_backend[k] = fo->order[i];
            fo->tried_ok[k] = fo->opened.media != NULL;
            fo->tried_failure[k] = fo->opened.media ? RUBRAVIEW_MEDIA_OPENED : fo->opened.failure;
            if (!fo->opened.media) {
                const char *err = rubraview_pal_media_last_error(fo->order[i]);
                if (err && err[0]) rubraview_fmt(fo->tried_detail[k], sizeof(fo->tried_detail[k]), "{}", PROVEN_ARG(err));
            }
        }
        if (fo->opened.media) break;
        fo->why = i == 0 ? fo->opened.failure : rubraview_media_failure_pick(fo->why, fo->opened.failure);
    }
    /* RV-150 (owner, 2026-10-21): Windows' decoder does not tone map an HDR film; FFmpeg does, when it is here */
    fo->hdr_handed = 0;
    rubraview_media_open_result_t opened = fo->opened;
    if (opened.media && opened.info.backend == RUBRAVIEW_BACKEND_MEDIA_FOUNDATION &&
        fo->decoder_mode != RUBRAVIEW_DECODER_WINDOWS_ONLY &&
        rubraview_media_hdr_ask_ffmpeg(opened.info.hdr_transfer, opened.info.video_fourcc) &&
        fo->gpu.tone_mapping > 0 && fo->ffmpeg_here) {
        rubraview_media_open_result_t other = rubraview_pal_media_open(path, RUBRAVIEW_BACKEND_FFMPEG, &fo->gpu);
        /* not when FFmpeg would lose the sound Windows plays */
        if (other.media && other.info.hdr_tone_mapped && (other.info.audio_output || !opened.info.audio_output)) {
            rubraview_pal_media_close(opened.media);
            fo->hdr_handed = opened.info.hdr_transfer ? 1 : 2;
            fo->opened = other;
        } else if (other.media) {
            rubraview_pal_media_close(other.media);
        }
    }
    /* RV-318 (D-397): a song whose sound Windows has no decoder for (IMA ADPCM in a recorder's WAV) opened all
       the same, silent; FFmpeg is asked for it, and kept only when it is heard there */
    opened = fo->opened;
    if (opened.media && opened.info.backend == RUBRAVIEW_BACKEND_MEDIA_FOUNDATION &&
        fo->decoder_mode != RUBRAVIEW_DECODER_WINDOWS_ONLY && fo->ffmpeg_here &&
        rubraview_media_sound_ask_ffmpeg(opened.info.has_video, opened.info.has_audio, opened.info.audio_output,
                                         opened.info.audio_undecodable)) {
        rubraview_pal_media_log("app: Windows cannot decode the sound of {}; open by FFmpeg", PROVEN_ARG(path));
        rubraview_media_open_result_t other = rubraview_pal_media_open(path, RUBRAVIEW_BACKEND_FFMPEG, &fo->gpu);
        if (other.media && other.info.audio_output) {
            rubraview_pal_media_close(opened.media);
            fo->opened = other;
        } else {
            if (other.media) rubraview_pal_media_close(other.media);
            fo->sound_ffmpeg_tried = true;
        }
    }
}

/* ---- films closed off the UI thread (RV-261) ---- */

static volatile LONG g_closing;   /* closers still running */

static DWORD WINAPI media_close_run(LPVOID arg) {
    rubraview_pal_media_close((rubraview_media_t *)arg);
    rubraview_pal_media_log("app: a film closed off the UI thread");
    InterlockedDecrement(&g_closing);
    return 0;
}

/* `media` closed on a thread of its own; on this one when no thread can be made. */
static void media_close_later(rubraview_media_t *media) {
    if (!media) return;
    InterlockedIncrement(&g_closing);
    HANDLE t = CreateThread(NULL, 0, media_close_run, media, 0, NULL);
    if (t) { CloseHandle(t); return; }
    InterlockedDecrement(&g_closing);
    rubraview_pal_media_close(media);
}

void media_close_wait(void) {
    for (int i = 0; i < 1000 && InterlockedCompareExchange(&g_closing, 0, 0) > 0; ++i) Sleep(10);
}

/* ---- the next film opened ahead (RV-261) ---- */

typedef struct film_ahead {
    film_open_t fo;
    int32_t page;
    HANDLE thread;
    volatile LONG state;   /* 0 opening, 1 opened (the UI thread takes it), 2 let go (the thread closes what it opened) */
    void *wake;
} film_ahead_t;

static DWORD WINAPI film_ahead_run(LPVOID arg) {
    film_ahead_t *fa = (film_ahead_t *)arg;
    rubraview_pal_media_log("app: the next film opening ahead");
    film_open_run(&fa->fo);
    if (fa->fo.opened.media) {   /* silent and still until its page comes */
        rubraview_pal_media_set_gain(fa->fo.opened.media, 0.0);
        rubraview_pal_media_set_paused(fa->fo.opened.media, true);
        /* its head in memory: about 20 s of it (owner: "속도를 빠르게 할 수 있는 유의미한 크기로") */
        rubraview_pal_media_read_limit(fa->fo.opened.media, rubraview_filmbuf_head_bytes((double)fa->fo.opened.info.bitrate_kbps * 1000.0));
    }
    rubraview_pal_media_log("app: the next film opened ahead, {}", PROVEN_ARG(fa->fo.opened.media ? "ready" : "failed"));
    if (InterlockedCompareExchange(&fa->state, 1, 0) == 2) {
        if (fa->fo.opened.media) rubraview_pal_media_close(fa->fo.opened.media);
        rubraview_free(fa);
    }
    return 0;
}

void film_ahead_drop(app_state_t *app) {
    film_ahead_t *fa = app->film_ahead;
    if (!fa) return;
    app->film_ahead = NULL;
    HANDLE thread = fa->thread;
    if (InterlockedCompareExchange(&fa->state, 2, 0) == 1) {   /* it had finished: closed off this thread */
        WaitForSingleObject(thread, INFINITE);
        media_close_later(fa->fo.opened.media);
        rubraview_free(fa);
    }
    CloseHandle(thread);   /* otherwise the thread closes what it opens, and frees it */
}

/* The film opened ahead for page `index`, when there is one: waited for while it opens, then made the page's player.
   False: open it as before (another page, or it failed). */
static bool film_ahead_take(app_state_t *app, int32_t index, proven_u8str_view_t path) {
    film_ahead_t *fa = app->film_ahead;
    if (!fa) return false;
    if (fa->page != index || !proven_u8str_view_eq(rubraview_bytes_view(fa->fo.path, fa->fo.path_size), path)) {
        film_ahead_drop(app);
        return false;
    }
    app->film_ahead = NULL;
    WaitForSingleObject(fa->thread, INFINITE);   /* at most what opening it here would take */
    CloseHandle(fa->thread);
    film_open_t fo = fa->fo;
    rubraview_free(fa);
    if (!fo.opened.media) return false;
    rubraview_pal_media_log("app: the film opened ahead taken");
    rubraview_pal_media_set_gain(fo.opened.media, 1.0);
    rubraview_pal_media_read_limit(fo.opened.media, UINT64_MAX);   /* its page has come: memory reads on to the end */
    app->media_hdr_handed = fo.hdr_handed;
    media_adopt(app, index, path, fo.opened, fo.why, &fo);
    return true;
}

/* D-333: the film in memory far enough past where it plays for the next to be opened: 30 s of it (at most three
   quarters of its room, a window smaller than 30 s), or on to its end; a film not in memory waits for nothing more. */
static bool film_ahead_memory_ready(const app_state_t *app) {
    rubraview_filmcache_stats_t cs;
    rubraview_pal_filmcache_stats(&cs);
    if (cs.memory_room == 0 || cs.memory_ahead == UINT64_MAX) return true;
    double per_second = app->media_info.bitrate_kbps > 0 ? (double)app->media_info.bitrate_kbps * 1000.0 / 8.0
                                                         : (double)rubraview_filmbuf_head_bytes(0.0) / 20.0;
    double need = per_second * 30.0, cap = (double)cs.memory_room * 0.75;
    return (double)cs.memory_ahead >= (need < cap ? need : cap);
}

static int32_t media_follow_page(app_state_t *app);
/* Once a pass: at a steady moment of a film (its picture shown for 3 s since the open or the last seek, and D-333 its
   memory 30 s ahead), the next page, when it is a film, is opened ahead on a thread of its own and kept paused (owner,
   2026-11-08: "적절하게 안정적인 타이밍에 다음 파일 버퍼링 해두게 합시다"). */
void film_ahead_poll(app_state_t *app) {
    if (!app->media || !app->media_info.has_video || app->media_info.live) return;
    double now = rubraview_pal_time_now_seconds();
    if (!(app->media_settled_at > 0.0) || now - app->media_settled_at < 3.0) return;
    if (now - app->film_ahead_asked_at < 0.5) return;   /* the memory asked twice a second */
    app->film_ahead_asked_at = now;
    /* RV-402: where the end of this one leads (the shuffle's pick, the first after the last), not always the next
       in the list; decided again when the mode changes, and what was opened for another page let go */
    int32_t next = rubraview_media_ahead_page(media_follow_page(app), app->media_page, page_count(app));
    if (app->film_ahead) {
        if (app->film_ahead->page == next) return;
        film_ahead_drop(app);
    }
    /* RV-393: do not pre-open the next film on congested or slow SMB links or during rapid navigation. */
    {
        int32_t tier = 0;
        double lat_ms = 0.0;
        iogov_rt_limits(NULL, NULL, NULL, &tier, &lat_ms);
        if (tier >= 3 || (tier == 2 && lat_ms > 20.0) || iogov_rt_rapid_nav()) return;
    }
    if (!film_ahead_memory_ready(app)) return;
    if (next < 0 || app->pages[next].skipped || app->pages[next].failed) return;
    proven_u8str_view_t path = app->source.pages[next].path;
    if (!is_media_path(path) || is_station_path(path) || rubraview_tags_is_music_name(rubraview_path_basename(path))) return;
    film_ahead_t *fa = (film_ahead_t *)rubraview_alloc_zero(1, sizeof *fa);
    if (!fa) return;
    film_open_make(app, next, path, &fa->fo);
    fa->fo.gpu.open_ahead = true;   /* memory reads only its head until its page comes */
    fa->page = next;
    fa->thread = fa->fo.path_size ? CreateThread(NULL, 0, film_ahead_run, fa, 0, NULL) : NULL;
    if (!fa->thread) { rubraview_free(fa); app->media_settled_at = 0.0; return; }   /* not again for this film */
    app->film_ahead = fa;
}

/* Opens the video when the page on screen is one, and closes the old one. */
void media_prepare(app_state_t *app) {
    text_prepare(app);   /* RFC-0005: a text page is read here too */
    int32_t index = current_page_index(app);
    if (app->media && index == app->media_page) return;
    if (!app->media && app->station_job && app->station_job->page == index) return;   /* RV-157: still connecting */

    rubraview_pal_media_log("app: page {} wanted, the film before closing", PROVEN_ARG((long long)index));   /* RV-261 */
    app->media_closing_for_next = true;
    media_close(app);   /* which hands a playing track to the background */
    app->media_closing_for_next = false;
    if (app->film_ahead && app->film_ahead->page != index) film_ahead_drop(app);   /* RV-261: not the page it was for */
    rubraview_pal_media_log("app: the film before closed");

    /* Back on the music's own page: the same player, where it had got to. */
    if (bgm_release_to_page(app, index)) return;

    if (index < 0 || (size_t)index >= page_count(app)) {
        bgm_do(app, rubraview_bgm_event(&app->bgm, RUBRAVIEW_BGM_PAGE_QUIET, bgm_pause_for_sound(app)));
        return;
    }
    proven_u8str_view_t path = app->source.pages[index].path;
    if (!is_media_path(path) || app->pages[index].skipped) {
        /* A picture or a comic makes no sound: the music has the floor. (D-98: nor does a film the layout leaves out.) */
        bgm_do(app, rubraview_bgm_event(&app->bgm, RUBRAVIEW_BGM_PAGE_QUIET, bgm_pause_for_sound(app)));
        return;
    }
    iogov_rt_note_media_busy(1.5);   /* keep background metadata quiet until video reaches smooth playback */

    /* RV-157: a station is FFmpeg's alone, connected to in the background */
    if (is_station_path(path)) {
        if (!rubraview_pal_media_backend_available(RUBRAVIEW_BACKEND_FFMPEG)) {   /* (this also loads FFmpeg here, not on the job's thread) */
            media_adopt(app, index, path, (rubraview_media_open_result_t){ .media = NULL, .failure = RUBRAVIEW_MEDIA_FAIL_STATION_NEEDS_FFMPEG },
                        RUBRAVIEW_MEDIA_FAIL_STATION_NEEDS_FFMPEG, NULL);
            return;
        }
        station_job_start(app, index, path);
        return;
    }

    /* RV-261: the film opened ahead for this page is taken as it is; one still opening is waited for. */
    if (film_ahead_take(app, index, path)) return;
    film_open_t fo;
    film_open_make(app, index, path, &fo);
    film_open_run(&fo);
    app->media_hdr_handed = fo.hdr_handed;
    media_adopt(app, index, path, fo.opened, fo.why, &fo);
}

/* RV-402 (R452; owner, 2026-12-17: "the sound runs on while the picture lags, then the picture races to catch up"): the
   clock is the sound's, so a sound started before the picture leaves the picture behind by that much. The sound of a
   film just opened or sought waits, its clock with it, until the first picture is up and the next is decoded.
   False: nothing to hold (no picture, no sound heard, or paused by the user). */
static bool media_hold_begin(app_state_t *app) {
    if (!app->media || app->media_paused || !app->media_info.has_video || app->media_info.live ||
        app->media_master != RUBRAVIEW_CLOCK_AUDIO) return false;
    double now = rubraview_pal_time_now_seconds();
    app->media_hold = true;
    app->media_hold_since = now;
    app->media_hold_shown = -1.0;
    rubraview_media_clock_pause(&app->media_clock, now);
    rubraview_pal_media_set_paused(app->media, true);
    return true;
}

static void media_hold_tick(app_state_t *app, double now) {
    if (!app->media_hold) return;
    if (app->media_has_frame && app->media_hold_shown < 0.0) app->media_hold_shown = now;
    if (rubraview_media_sound_waits(now - app->media_hold_since, app->media_hold_shown < 0.0 ? -1.0 : now - app->media_hold_shown,
                                    rubraview_pal_media_frames_ready(app->media))) return;
    app->media_hold = false;
    app->sound_dry_since = 0.0;
    rubraview_media_clock_resume(&app->media_clock, now);
    rubraview_pal_media_set_paused(app->media, false);
    rubraview_pal_media_log("app: sound let go after {:.0} ms, {}", PROVEN_ARG((now - app->media_hold_since) * 1000.0),
                            PROVEN_ARG(app->media_has_frame ? "its picture shown" : "no picture yet"));
}

static void media_log_open(app_state_t *app, proven_u8str_view_t path, const film_open_t *fo,
                           const rubraview_media_open_result_t *opened, rubraview_media_failure_t why) {
    char line[512];
    const char *mode_name = rubraview_decoder_mode_name(fo ? fo->decoder_mode : app->media_decoder);
    if (opened && opened->media) {
        const char *bname = opened->info.backend == RUBRAVIEW_BACKEND_FFMPEG ? "FFmpeg" : "Media Foundation";
        char fcc[16];
        media_fourcc_str(opened->info.video_fourcc, fcc);
        int n = rubraview_fmt(line, sizeof(line), "opened by {} [mode={}, {}x{}, fourcc={}{}{}] {}",
                              PROVEN_ARG(bname), PROVEN_ARG(mode_name),
                              PROVEN_ARG((int)opened->info.width), PROVEN_ARG((int)opened->info.height),
                              PROVEN_ARG(fcc),
                              PROVEN_ARG(opened->info.hardware_decode ? ", gpu" : ""),
                              PROVEN_ARG(fo && fo->hdr_handed ? ", hdr->ffmpeg" : ""),
                              PROVEN_ARG(rubraview_path_basename(path)));
        if (n > 0) app_log(app, "media", rubraview_bytes_view(line, (size_t)n < sizeof(line) ? (size_t)n : sizeof(line) - 1));
        if (fo && fo->tried > 1 && !fo->tried_ok[0]) {
            const char *first = fo->tried_backend[0] == RUBRAVIEW_BACKEND_FFMPEG ? "FFmpeg" : "Media Foundation";
            n = rubraview_fmt(line, sizeof(line), "  fallback after {} failed: {}",
                              PROVEN_ARG(first), PROVEN_ARG(fo->tried_detail[0][0] ? fo->tried_detail[0] : "open failed"));
            if (n > 0) app_log(app, "media", rubraview_bytes_view(line, (size_t)n < sizeof(line) ? (size_t)n : sizeof(line) - 1));
        }
        return;
    }
    const char *ff_state = !fo ? "unknown"
        : fo->ffmpeg_here ? (fo->ffmpeg_place == 3 ? "chosen-folder" : fo->ffmpeg_place == 1 ? "beside-exe" : "imported")
        : fo->ffmpeg_refused == RUBRAVIEW_FFMPEG_OTHER_VERSION ? "wrong-version"
        : fo->ffmpeg_refused == RUBRAVIEW_FFMPEG_NOT_WHOLE ? "incomplete-set" : "not-found";
    const char *pwhy = (!fo || fo->ffmpeg_here || !fo->ffmpeg_remote) ? "" : rubraview_pal_media_host_probe_why();
    int n = rubraview_fmt(line, sizeof(line), "failed [mode={}, ffmpeg={}{}{} (isolated={})] {}",
                          PROVEN_ARG(mode_name), PROVEN_ARG(ff_state),
                          PROVEN_ARG(pwhy[0] ? ": " : ""),
                          PROVEN_ARG(pwhy[0] ? pwhy : ""),
                          PROVEN_ARG(fo && fo->ffmpeg_remote ? "on" : "off"),
                          PROVEN_ARG(rubraview_path_basename(path)));
    if (n > 0) app_log(app, "media", rubraview_bytes_view(line, (size_t)n < sizeof(line) ? (size_t)n : sizeof(line) - 1));
    if (fo && fo->count == 0) {
        app_log(app, "media", PROVEN_LIT("  skipped Media Foundation (decoder=ffmpeg_only)"));
    }
    for (size_t i = 0; fo && i < fo->tried; ++i) {
        if (fo->tried_ok[i]) continue;
        const char *bname = fo->tried_backend[i] == RUBRAVIEW_BACKEND_FFMPEG ? "FFmpeg" : "Media Foundation";
        proven_u8str_view_t reason = fo->tried_detail[i][0]
            ? rubraview_bytes_view(fo->tried_detail[i], proven_cstr_len(fo->tried_detail[i]))
            : rubraview_media_failure_text(fo->tried_failure[i]);
        n = rubraview_fmt(line, sizeof(line), "  {} failed: {}", PROVEN_ARG(bname), PROVEN_ARG(reason));
        if (n > 0) app_log(app, "media", rubraview_bytes_view(line, (size_t)n < sizeof(line) ? (size_t)n : sizeof(line) - 1));
    }
    (void)why;
}

/* What was opened for page `index` becomes the page's player; nothing opened, and it is said why and passed. */
static void media_adopt(app_state_t *app, int32_t index, proven_u8str_view_t path, rubraview_media_open_result_t opened,
                        rubraview_media_failure_t why, const film_open_t *fo) {
    bool sound_ffmpeg_tried = fo && fo->sound_ffmpeg_tried;
    media_log_open(app, path, fo, &opened, why);
    if (!opened.media) {
        osd_say(app, (why == RUBRAVIEW_MEDIA_FAIL_STATION || why == RUBRAVIEW_MEDIA_FAIL_STATION_NEEDS_FFMPEG)
                     ? rubraview_media_failure_text(why)
                     : rubraview_media_failure_text_with(why, rubraview_pal_ffmpeg_refused()));
        app->notice_seconds = MEDIA_NOTICE_SECONDS;   /* long enough to read the HEVC line */
        app->pages[index].failed = true;
        app->media_skip_pending = true;   /* D-9: say so, then move on */
        return;
    }

    app->media = opened.media;
    app->media_info = opened.info;
    app->media_page = index;
    app->media_paused = false;
    app->media_has_frame = false;
    app->media_sought = false;
    app->media_start_until = 0.0;
    app->media_position = 0.0;
    app->media_title_tenth = -1;
    app->media_ended = false;
    app->subtitle_user_chose = false;
    rubraview_seek_coalescer_init(&app->seek_coalescer, 0.16);
    app->media_seek_started_at = 0.0;
    app->media_seek_preview_logged = false;
    app->media_progress_pos = -1.0;   /* 1.25.2: counted from now, not from the film before */
    app->media_progress_at = rubraview_pal_time_now_seconds();
    /* §5.3: the sound is the master clock when it reaches a device;
       otherwise — a silent file, or no device, as on the test VM — the
       wall clock is. */
    app->media_master = rubraview_media_master_for(opened.info.has_audio, opened.info.audio_output);
    app->media_clock = rubraview_media_clock_create(app->media_master, 0.0, rubraview_pal_time_now_seconds());
    app->media_hold = app->media_end_waits = false;
    if (fo && fo->gpu.start_paused && !media_hold_begin(app)) rubraview_pal_media_set_paused(app->media, false);
    if (app->media_speed <= 0.0) app->media_speed = 1.0;
    app->media_resample = 1.0;   /* D-271: matched again once its pictures' rate is known */
    rubraview_media_clock_set_rate(&app->media_clock, media_rate(app), rubraview_pal_time_now_seconds());
    rubraview_pal_audio_set_speed(media_rate(app));
    app->ab_a = app->ab_b = -1.0;   /* a repeat belongs to the file it was set in */
    /* §3.2.6 / RV-061: a slide holding a film or a track waits for the
       whole of it, not for the still-image interval. */
    if (app->slides && (size_t)app->spread_index < app->layout.count) {
        app->slides[app->spread_index].kind = RUBRAVIEW_MEDIA_VIDEO;
        app->slides[app->spread_index].duration_seconds = opened.info.duration_seconds;
    }
    /* A file whose sound cannot be played looks exactly like a file with
       no sound, which is how three measurements were misread on
       2026-09-24. Say which call failed instead. */
    rubraview_no_sound_t no_sound = rubraview_media_no_sound(opened.info.has_audio, opened.info.audio_undecodable, opened.info.audio_output);
    if (no_sound == RUBRAVIEW_NO_SOUND_UNDECODABLE) {
        /* RV-318: the decoder, not the device; FFmpeg's DLLs named when they are not here to try */
        char line[256];
        proven_u8str_view_t codec = proven_u8str_view_from_cstr(opened.info.audio_codec[0] ? opened.info.audio_codec : "?");
        int n = sound_ffmpeg_tried
            ? rubraview_fmt(line, sizeof(line), T("no sound: neither Windows nor FFmpeg decodes this sound ({})"), PROVEN_ARG(codec))
            : rubraview_fmt(line, sizeof(line), T("no sound: Windows has no decoder for this sound ({}) — FFmpeg's DLLs would play it (Settings › External)"), PROVEN_ARG(codec));
        if (n > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)n });
    } else if (no_sound == RUBRAVIEW_NO_SOUND_DEVICE) {
        char why[128], line[192];
        int n = rubraview_pal_audio_last_failure(why, sizeof(why))
            ? rubraview_fmt(line, sizeof(line), T("no sound: the device would not open ({})"), PROVEN_ARG(why))
            : rubraview_fmt(line, sizeof(line), T("no sound: the device would not open"));
        if (n > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)n });
    }
    /* §3.14.6: something with sound of its own is on screen now. */
    if (opened.info.has_audio) {
        bgm_do(app, rubraview_bgm_event(&app->bgm, RUBRAVIEW_BGM_PAGE_SOUNDS, bgm_pause_for_sound(app)));
    }
    if (!opened.info.has_video && !opened.info.live) music_load(app, path);   /* RV-157: a station has no tags or words to read */
    if (!opened.info.live) subtitle_load(app, path);
    if (opened.info.live) osd_say(app, TU8("live: an internet radio station"));
    if (app->subtitle.count > 0) {
        char line[256];
        int n = rubraview_fmt(line, sizeof(line), T("subtitles: {}"),
                         PROVEN_ARG(rubraview_bytes_view(app->subtitle_name.ptr, (int)app->subtitle_name.size)));
        if (n > 0) osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)n });
    }
    if (!media_page_ready(app)) {
        media_close(app);
        osd_say(app, TU8("could not make room to show that video"));
        app->pages[index].failed = true;
        app->media_skip_pending = true;
        return;
    }
    app->needs_relayout = true;   /* the page has a size now */
}

/* D-272: the frame on the page kept as the earlier one, and the page given the other texture for the new frame. */
static bool media_blend_swap(app_state_t *app, app_page_t *page) {
    if (!app->media_prev_texture) {
        int32_t w = page->width, h = page->height;
        /* RV-270: of the page's own kind (on the card when the adjustment made it so) */
        app->media_prev_texture = app->media_info.hardware_decode || app->media_info.hdr_tone_mapped ||
                                  app->media_info.sdr_gpu || rubraview_pal_texture_on_card(page->texture)
            ? rubraview_pal_texture_create_video(app->renderer, w, h)
            : rubraview_pal_texture_create_bgra(app->renderer, w, h);
        if (!app->media_prev_texture) return false;
    }
    rubraview_texture_t *t = page->texture; page->texture = app->media_prev_texture; app->media_prev_texture = t;
    return true;
}

void media_blend_drop(app_state_t *app) {
    if (app->media_prev_texture) rubraview_pal_texture_destroy(app->media_prev_texture);
    app->media_prev_texture = NULL;
    app->media_blend_weight = 0.0;
    film_grade_drop(app);   /* RV-270: the raw frame and the upscaled one go with the page's texture */
}

static bool media_blend_on(const app_state_t *app) {
    return app->media_info.has_video && !app->media_info.hdr_output &&
           rubraview_settings_get(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("blend_frames")) > 0.5;
}

static void media_show_blended(app_state_t *app, app_page_t *page, const rubraview_video_frame_t *frame, double weight,
                               double display_at);

static void media_show(app_state_t *app, app_page_t *page, const rubraview_video_frame_t *frame) {
    media_show_blended(app, page, frame, 0.0, 0.0);
}

static void media_show_blended(app_state_t *app, app_page_t *page, const rubraview_video_frame_t *frame, double weight,
                               double display_at) {
    static int32_t logged_page = -2, logged_n = 0;   /* the first frames of each film, to the media log */
    if (logged_page != app->media_page) { logged_page = app->media_page; logged_n = 0; }
    if (logged_n < 3) {
        logged_n++;
        rubraview_pal_media_log("app: frame to page {} ({}x{} {}): {} {}x{} stride {}{}", PROVEN_ARG((int64_t)app->media_page),
                                PROVEN_ARG((int64_t)page->width), PROVEN_ARG((int64_t)page->height),
                                PROVEN_ARG(rubraview_pal_texture_is_hdr(page->texture) ? "FP16" : rubraview_pal_texture_on_card(page->texture) ? "BGRA on the card" : "BGRA"),
                                PROVEN_ARG(frame->gpu_texture ? "on the card" : "in memory"), PROVEN_ARG((int64_t)frame->width),
                                PROVEN_ARG((int64_t)frame->height), PROVEN_ARG((int64_t)frame->stride), PROVEN_ARG(frame->preview ? ", preview" : ""));
    }
    if (frame->preview) {
        /* RV-261: a seek's keyframe, drawn while the exact frame is decoded: neither the position, the clock,
           a frame asked to be saved nor the blend take it. */
        app->media_blend_weight = 0.0;
        if (film_grade_frame(app, page, frame)) {}   /* RV-270: adjusted on the card */
        else if (frame->gpu_texture) rubraview_pal_texture_copy_video_frame(page->texture, frame->gpu_texture, frame->gpu_subresource);
        else rubraview_pal_texture_upload_bgra(page->texture, frame->pixels, frame->stride);
        app->media_new_picture = true;
        return;
    }
    if (weight > 0.0 && app->media_has_frame && !app->media_sought && media_blend_swap(app, page)) {   /* not with a frame from before a seek */
        app->media_blend_weight = weight;
        app->media_blend_at = display_at;
    } else {
        app->media_blend_weight = 0.0;
    }
    bool graded = film_grade_frame(app, page, frame);   /* RV-270: adjusted on the card, read back from there */
    if (graded || frame->gpu_texture) {
        if (!graded) rubraview_pal_texture_copy_video_frame(page->texture, frame->gpu_texture, frame->gpu_subresource);
        if (app->frame_wanted && frame->width > 0 && frame->height > 0) {
            /* RV-108: a frame on the card is read back from the page's texture. */
            size_t stride = (size_t)page->width * 4u;
            uint8_t *back = (uint8_t*)rubraview_malloc_product(stride, (size_t)page->height, 1);
            if (back && rubraview_pal_texture_read_video(page->texture, back, stride)) {
                frame_take(app, back, page->width, page->height, stride);
            } else {
                app->frame_wanted = FRAME_NOT;
                osd_say(app, TU8("the frame could not be read back from the graphics card"));
            }
            rubraview_free(back);
        }
    } else {
        rubraview_pal_texture_upload_bgra(page->texture, frame->pixels, frame->stride);
        if (app->frame_wanted) frame_take(app, frame->pixels, frame->width, frame->height, (size_t)frame->stride);
    }
    app->media_has_frame = true;
    app->media_new_picture = true;
    app->media_position = frame->pts;
    app->media_shown_pts = frame->pts;
    app->media_shown_duration = frame->duration;
    app->media_sought = false;
    int64_t tenth = (int64_t)(frame->pts * 10.0);
    if (app->media_paused || tenth != app->media_title_tenth) {
        app->media_title_tenth = tenth;
        update_window_title(app);
    }
}

/* Once per loop pass: follow the sound, put the due frame on the page,
   and notice the end. */
/* D-271 (RV-215 step 3, mpv's display-resample; owner 2026-11-03: "진행 바랍니다"): a film played a little faster or
   slower — under 1 %, the sound with it — so each frame lasts a whole number of the screen's refreshes. */
double media_rate(const app_state_t *app) {
    double speed = app->media_speed > 0.0 ? app->media_speed : 1.0;
    double match = app->media_resample > 0.0 ? app->media_resample : 1.0;
    return speed * match;
}

void media_resample_follow(app_state_t *app) {
    double match = 1.0, hz = 0.0;
    if (app->media && app->media_info.has_video &&
        rubraview_settings_get(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("display_resample")) > 0.5) {
        double period = rubraview_pal_render_refresh_seconds(app->renderer);
        hz = period > 0.0 ? 1.0 / period : 0.0;
        match = rubraview_media_display_resample(app->media_info.frame_rate, hz, 0.01);
    }
    app->media_refresh_hz = hz;
    if (fabs(match - (app->media_resample > 0.0 ? app->media_resample : 1.0)) < 1e-9) return;
    app->media_resample = match;
    if (!app->media) return;
    rubraview_media_clock_set_rate(&app->media_clock, media_rate(app), rubraview_pal_time_now_seconds());
    rubraview_pal_audio_set_speed(media_rate(app));
}

/* RV-273 (D-337): how long the pass may wait with a film playing alone: until a refresh before its next frame can
   be shown, the end and the A-B point looked at every 20 ms at least, each refresh with frames blended (the one
   after a blended frame shows the new one alone). No frame waiting, or none shown yet: the short wait as before. */
double media_wait_seconds(app_state_t *app) {
    rubraview_media_t *m = app->media;
    double period = rubraview_pal_render_refresh_seconds(app->renderer);
    bool blend = media_blend_on(app);
    double cap = blend && period < 0.020 ? period : 0.020, lead = NAN;
    rubraview_video_frame_t frame;
    if (m && app->media_info.has_video && app->media_has_frame && rubraview_pal_media_peek_frame(m, &frame) && !frame.preview) {
        double clock = rubraview_media_clock_now(&app->media_clock, rubraview_pal_time_now_seconds());
        lead = rubraview_media_frame_lead(frame.pts, frame.duration, clock, blend, period * media_rate(app));
    }
    return rubraview_media_next_wait(lead, media_rate(app), period, cap);
}

void media_tick(app_state_t *app) {
    app_page_t *page = media_page_ready(app);
    if (!page) return;
    media_ab_check(app);
    rubraview_media_t *m = app->media;
    double now = rubraview_pal_time_now_seconds();

    /* D-120: the sound may be played at another rate than the file was
       opened with (another track, a format that changed while decoding);
       the information window and the analyser go by what is played. */
    uint32_t played_rate = 0, played_channels = 0;
    if (app->media_info.audio_output && rubraview_pal_media_audio_format(m, &played_rate, &played_channels)) {
        app->media_info.audio_sample_rate = played_rate;
        app->media_info.audio_channels = played_channels;
    }
    /* And the pictures' rate is what their times say: Windows' Matroska
       source names half of it, and a frame step went two pictures. */
    double measured_rate = 0.0;
    if (rubraview_pal_media_picture_rate(m, &measured_rate) &&
        rubraview_media_rate_differs(app->media_info.frame_rate, measured_rate)) {
        app->media_info.frame_rate = measured_rate;
    }
    media_resample_follow(app);   /* D-271: the rate or the screen may have changed */

    /* §5.3: with the sound as master, the clock follows what is heard. */
    /* When the sound has run out before the picture (a film whose picture
       runs longer), the clock goes on by the wall: held at the last sound
       heard, the pictures after it never came due and the film never
       ended, so To Next did not go on (owner, 2026-10-16). */
    media_hold_tick(app, now);
    bool dry = !app->media_paused && !app->media_hold && rubraview_pal_media_sound_over(m);
    if (!app->media_paused) {
        if (dry) iogov_rt_note_media_stalled(1.0);
        rubraview_filmcache_stats_t cs = {0};
        rubraview_pal_filmcache_stats(&cs);
        if (cs.memory_room > 0 && cs.memory_ahead != UINT64_MAX && cs.memory_ahead < cs.memory_room / 16u) {
            iogov_rt_note_media_stalled(1.0);
        }
    }
    {
        double settle_target = 0.0;
        bool dragging = app->navbox_seek_drag || app->toolbox_seek_drag || app->toolbox_win_seek_drag;
        if (rubraview_seek_coalescer_poll(&app->seek_coalescer, now, dragging, &settle_target)) {
            media_seek_to_mode(app, settle_target, RUBRAVIEW_SEEK_EXACT);
        }
    }
    if (!dry) app->sound_dry_since = 0.0;
    else if (app->sound_dry_since == 0.0) app->sound_dry_since = now;
    bool sound_runs = !dry || now - app->sound_dry_since < 0.25;   /* a moment's gap is not the end */
    if (app->media_master == RUBRAVIEW_CLOCK_AUDIO && sound_runs) {
        double heard = 0.0, at = 0.0;
        if (rubraview_pal_media_audio_position(m, &heard, &at)) {
            rubraview_media_clock_sync_audio(&app->media_clock,
                rubraview_audio_position_now_at_rate(heard, at, now, !app->media_paused, MEDIA_AUDIO_EXTRAPOLATION,
                                                     media_rate(app)),
                now);
        }
    }
    double clock = rubraview_media_clock_now(&app->media_clock, now);
    if (app->media_paused && app->media_blend_weight > 0.0) {
        app->media_blend_weight = 0.0;   /* D-272: a paused film shows its frame alone */
        app->media_new_picture = true;
    }

    if (!app->media_info.has_video) {
        /* Only sound: the position is the clock. */
        app->media_position = clock;
        int64_t tenth = (int64_t)(clock * 10.0);
        if (tenth != app->media_title_tenth) {
            app->media_title_tenth = tenth;
            update_window_title(app);
        }
    } else if (!(app->media_paused && app->media_has_frame)) {
        rubraview_video_frame_t frame;
        /* RV-215 step 2 (D-270, owner 2026-11-03: "A가 좋겠네요"): the screen's free buffer waited for first, then the
           picture chosen for the refresh it will be seen at, one period on; RUBRAVIEW_PACING_WAITABLE unset (D-376: no waitable chain)
           chooses for now as before. A picture already waiting to be shown is not waited for again. */
        double ahead = 0.0;
        if (app->media_has_frame && rubraview_pal_render_paced(app->renderer) && !app->media_new_picture &&
            rubraview_pal_media_peek_frame(m, &frame) && rubraview_pal_render_wait_frame(app->renderer,
                (uint32_t)(rubraview_pal_render_refresh_seconds(app->renderer) * 1000.0) + 4u)) {
            ahead = rubraview_pal_render_seen_in_seconds(app->renderer);
            clock = rubraview_media_clock_now(&app->media_clock, rubraview_pal_time_now_seconds());
        }
        /* D-272 (RV-215 step 4; owner 2026-11-03: "프레임 섞기"): with Blend frames on, a frame shown as soon as it starts
           within the refresh it is seen at, drawn over the one before by the share of that refresh that is its own. */
        bool blend = media_blend_on(app) && app->media_has_frame;
        double period = rubraview_pal_render_refresh_seconds(app->renderer) * media_rate(app), weight = 0.0;
        if (!blend && app->media_prev_texture) media_blend_drop(app);
        if (app->media_blend_weight > 0.0 && clock + ahead >= app->media_blend_at + period * 0.5) {
            app->media_blend_weight = 0.0;   /* the refresh after a blended one: the new frame alone */
            app->media_new_picture = true;
        }
        while (rubraview_pal_media_peek_frame(m, &frame)) {
            if (frame.preview) {   /* RV-261: drawn at once; the exact frame still to come */
                if (!app->media_seek_preview_logged && app->media_seek_started_at > 0.0) {
                    app->media_seek_preview_logged = true;
                    rubraview_pal_media_log("app: seek preview in {:.1} ms at {:.3} s",
                                            PROVEN_ARG((now - app->media_seek_started_at) * 1000.0), PROVEN_ARG(frame.pts));
                }
                rubraview_pal_media_log("app: keyframe shown at {:.3} s while the exact frame is decoded", PROVEN_ARG(frame.pts));
                media_show(app, page, &frame);
                rubraview_pal_media_pop_frame(m);
                break;
            }
            /* The first picture after opening or seeking shows at once. */
            rubraview_frame_decision_t decision = !app->media_has_frame ? RUBRAVIEW_FRAME_SHOW
                : blend ? rubraview_media_schedule_blend(frame.pts, frame.duration, clock + ahead, period, &weight)
                : rubraview_media_schedule_at(frame.pts, frame.duration, clock, ahead);
            if (decision == RUBRAVIEW_FRAME_WAIT) break;
            if (decision == RUBRAVIEW_FRAME_DROP && rubraview_pal_media_frames_ready(m) > 1) {
                rubraview_pal_media_pop_frame(m);
                app->stats_dropped++;   /* RV-215 */
                app->media_start_dropped++;
                iogov_rt_note_media_stalled(1.0);
                continue;
            }
            bool first = !app->media_has_frame;
            if (first && app->media_sought && app->media_seek_started_at > 0.0) {
                rubraview_pal_media_log("app: seek landed in {:.1} ms at {:.3} s",
                                        PROVEN_ARG((now - app->media_seek_started_at) * 1000.0), PROVEN_ARG(frame.pts));
                app->media_seek_started_at = 0.0;
            }
            if (first) rubraview_pal_media_log("app: first picture shown at {:.3} s{}, the clock at {:.0} ms", PROVEN_ARG(frame.pts),
                                               PROVEN_ARG(app->media_sought ? " (after a seek)" : ""), PROVEN_ARG(clock * 1000.0));
            if (first && !app->media_sought) {   /* RV-402 */
                app->media_start_until = now + 2.0;
                app->media_start_late = 0.0;
                app->media_start_dropped = app->media_start_shown = 0;
            }
            if (app->media_start_until > 0.0) {
                app->media_start_shown++;
                if (clock - frame.pts > app->media_start_late) app->media_start_late = clock - frame.pts;
            }
            if (first) app->media_settled_at = now;   /* RV-261: the steady moment counts from here */
            if (app->info_open && !first) { app->stats_shown++; app->stats_late += clock - frame.pts; }   /* RV-215 (D-248) */
            media_show_blended(app, page, &frame, blend ? weight : 0.0, clock + ahead);
            rubraview_pal_media_pop_frame(m);
            /* Only a wall clock may be moved to the picture. The sound is
               the truth when it is the master; a late picture is dropped. */
            if (app->media_master == RUBRAVIEW_CLOCK_WALL &&
                (first || clock - frame.pts > MEDIA_RESYNC_SECONDS)) {
                rubraview_media_clock_seek(&app->media_clock, frame.pts, now);
            }
            break;
        }
        /* RV-111: sound before the first picture or after the last — the
           film is where its clock is, not where its picture stands. With
           no picture yet since opening, that is where the sound is heard
           to be (after a seek the place asked for stands until it lands). */
        bool heard_first = !app->media_has_frame && !app->media_sought && app->media_master == RUBRAVIEW_CLOCK_AUDIO;
        if (!app->media_paused && (app->media_has_frame || heard_first)) {
            double at = rubraview_media_position_running(app->media_has_frame ? app->media_shown_pts : -1e9,
                                                         app->media_shown_duration,
                                                         rubraview_media_clock_now(&app->media_clock, now),
                                                         app->media_info.duration_seconds);
            if (at != app->media_position) {
                app->media_position = at;
                int64_t tenth = (int64_t)(at * 10.0);
                if (tenth != app->media_title_tenth) {
                    app->media_title_tenth = tenth;
                    update_window_title(app);
                }
            }
        }
    }

    if (app->media_start_until > 0.0 && now >= app->media_start_until) {   /* RV-402 */
        app->media_start_until = 0.0;
        rubraview_pal_media_log("app: the first 2 s: {} pictures shown, {} dropped, the latest {:.0} ms behind the sound",
                                PROVEN_ARG(app->media_start_shown), PROVEN_ARG(app->media_start_dropped), PROVEN_ARG(app->media_start_late * 1000.0));
    }

    /* RV-075: the next track is opened while this one still plays, and
       takes over when it is due. */
    music_transition_tick(app);
    if (app->media != m) return;      /* it took over; the rest is the new track's */
    if (rubraview_pal_media_stopped(m)) { media_stopped_tick(app); return; }   /* RV-176: before its end is judged */

    if (app->media_paused) app->media_progress_at = now;   /* 1.25.2: a pause is no stall */
    if (!app->media_paused) {
        /* A sound-only file with no device decodes nothing; its end is its duration. */
        bool at_end = (app->media_info.has_video || app->media_info.audio_output)
            ? rubraview_pal_media_finished(m)
            : (app->media_info.duration_seconds > 0.0 && clock >= app->media_info.duration_seconds);
        /* 1.25.2: the end nobody announced — a last picture waiting on a stopped clock, a device that never
           empties — found at the length with nothing new: no picture shown, no sound heard, for 3 s */
        double heard = 0.0, heard_at = 0.0;
        double progress = (app->media_has_frame ? app->media_shown_pts : 0.0) +
                          (rubraview_pal_media_audio_position(m, &heard, &heard_at) ? heard : 0.0);
        if (fabs(progress - app->media_progress_pos) > 0.001) {
            app->media_progress_pos = progress;
            app->media_progress_at = now;
        }
        if (!at_end && rubraview_media_end_overdue(app->media_position, app->media_info.duration_seconds,
                                                   now - app->media_progress_at)) at_end = true;
        if (at_end && app->next_media && app->next_playing) {
            /* One was already playing under it: hand over rather than
               stop — but not in the middle of a crossfade. The backend
               says "finished" when its decoder has run out, which is
               about a second before the sound the device still holds has
               been heard; handing over there closes the output and cuts
               both the tail and the fade (measured, T084). So the
               overlap is allowed to finish, with a wall-clock guard in
               case the position stops moving. */
            if (app->music_end_seen == 0.0) app->music_end_seen = now;
            double waited = now - app->music_end_seen;
            double crossfade = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("crossfade_seconds"));
            if (!app->music_overlapping || waited > crossfade + 1.0) {
                music_promote_next(app);
                return;
            }
        } else if (!at_end) {
            app->music_end_seen = 0.0;
        }
        if (at_end && app->music_overlapping) return;   /* the overlap has the floor */
        if (at_end) {
            /* The end: hold the last picture. Slice 4 hands this to the slide show. */
            rubraview_media_clock_pause(&app->media_clock, now);
            rubraview_pal_media_set_paused(m, true);
            app->media_paused = true;
            app->media_ended = true;
            app->media_hold = false;
            /* §3.14.6: the film is over; the music that stood aside for
               it may come back. */
            bgm_do(app, rubraview_bgm_event(&app->bgm, RUBRAVIEW_BGM_PAGE_QUIET, bgm_pause_for_sound(app)));
            if (!app->media_info.has_video && app->media_info.duration_seconds > 0.0 &&
                app->media_position > app->media_info.duration_seconds) {
                app->media_position = app->media_info.duration_seconds;   /* the clock overshoots by a pass */
            }
            update_window_title(app);
            media_after_end(app);
        }
    }
}

/* ---- What plays after a film or a song ends (owner, 2026-09-29) ---- */

static bool page_plays(void *ctx, size_t index) {
    const app_state_t *app = (const app_state_t *)ctx;
    return index < page_count(app) && is_media_path(app->source.pages[index].path);
}

rubraview_repeat_mode_t repeat_mode(const app_state_t *app) {
    int mode = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("at_end")));
    return mode >= 0 && mode < RUBRAVIEW_REPEAT_MODE_COUNT ? (rubraview_repeat_mode_t)mode : RUBRAVIEW_REPEAT_NEXT;
}

/* ---- RV-288 (owner, 2026-11-15: "동영상이나 음악, 이미지 파일 등을 목록에서 랜덤하게 볼 때, 뒤로가기 앞으로가기가
   어느정도까지는 재생순서를 따라갈 수가 있어야"; "그림과 동영상 음악 모두 넣고 기록 길이는 재생목록 길이만큼"): in the
   shuffle, Back and Forward go over the pages shown in the order shown (a browser's history as long as the list);
   Forward past its end is a new pick among every page; the end of a film or a song goes Forward too. ---- */

static bool page_any(void *ctx, size_t index) { return index < page_count((const app_state_t *)ctx); }

/* The shuffle's flags and history for the list as it is: a page the viewer took out moves them along; another
   length is a new list, a new shuffle. */
static bool shuffle_ready(app_state_t *app) {
    size_t count = page_count(app);
    if (count == 0) return false;
    if (app->shuffle_flags && app->shuffle_flags_count == count && app->shuffle_hist_slots) return true;
    uint8_t *flags = (uint8_t *)rubraview_alloc_zero(count, 1);
    int32_t *slots = (int32_t *)rubraview_alloc_zero(count, sizeof *slots);
    if (!flags || !slots) { rubraview_free(flags); rubraview_free(slots); return false; }
    int32_t gone = app->shuffle_removed;
    app->shuffle_removed = -1;
    bool follows = gone >= 0 && app->shuffle_flags && app->shuffle_hist_slots && app->shuffle_flags_count == count + 1;
    rubraview_shuffle_history_t hist;
    rubraview_shuffle_history_reset(&hist, slots, count);
    if (follows) {
        for (size_t i = 0, k = 0; i < app->shuffle_flags_count; ++i) if ((int32_t)i != gone) flags[k++] = app->shuffle_flags[i];
        rubraview_shuffle_history_removed(&app->shuffle_hist, (size_t)gone);
        rubraview_shuffle_history_copy(&hist, &app->shuffle_hist);
        rubraview_shuffle_t sh = app->shuffle;
        sh.played = flags; sh.count = count; sh.played_count = 0;
        for (size_t i = 0; i < count; ++i) sh.played_count += flags[i] ? 1u : 0u;
        sh.last = sh.last == gone ? -1 : (sh.last > gone ? sh.last - 1 : sh.last);
        app->shuffle = sh;
    } else {
        double t = rubraview_pal_time_now_seconds();
        uint64_t seed = 0;
        proven_sys_mem_copy(&seed, &t, sizeof(seed) < sizeof(t) ? sizeof(seed) : sizeof(t));
        rubraview_shuffle_reset(&app->shuffle, rubraview_mem_mut(flags, count), seed ^ 0xA5A5A5A5u);
        app->shuffle_seen = -1;
    }
    rubraview_free(app->shuffle_flags);
    rubraview_free(app->shuffle_hist_slots);
    app->shuffle_flags = flags;
    app->shuffle_flags_count = count;
    app->shuffle_hist_slots = slots;
    app->shuffle_hist = hist;
    return true;
}

void shuffle_reset_after_splice(app_state_t *app) {
    rubraview_free(app->shuffle_flags);
    rubraview_free(app->shuffle_hist_slots);
    app->shuffle_flags = NULL;
    app->shuffle_flags_count = 0;
    app->shuffle_hist_slots = NULL;
    app->shuffle_seen = -1;
    app->shuffle_removed = -1;
    app->shuffle_picked = -1;
    shuffle_note_screen(app);
}

/* Each pass while the shuffle is on: the page on screen, however it came, is noted in the history (the one
   ahead or behind is a step along it; any other cuts what was ahead) and flagged as played with its spread's other. */
void shuffle_note_screen(app_state_t *app) {
    if (repeat_mode(app) != RUBRAVIEW_REPEAT_SHUFFLE) { app->shuffle_seen = -1; return; }
    int32_t page = current_page_index(app);
    if (page < 0 || !shuffle_ready(app)) return;
    if (page == app->shuffle_seen && rubraview_shuffle_history_current(&app->shuffle_hist) == page) return;
    app->shuffle_seen = page;
    if (page == app->shuffle_picked) rubraview_shuffle_history_push(&app->shuffle_hist, page);   /* a film's or song's new pick */
    else rubraview_shuffle_history_note(&app->shuffle_hist, page);
    app->shuffle_picked = -1;
    rubraview_shuffle_mark(&app->shuffle, (size_t)page);
    int32_t other = app->layout.spreads[app->spread_index].right_index;
    if (other >= 0 && (size_t)other < app->shuffle_flags_count && !app->shuffle_flags[other]) {
        app->shuffle_flags[other] = 1;
        app->shuffle.played_count++;
    }
}

/* Next (+1) and Previous (-1) in the shuffle: along the history, a new pick past its end. False when the shuffle
   is not what they do here (not on, a strip, one page): they go by the list. */
bool shuffle_step(app_state_t *app, int direction) {
    if (repeat_mode(app) != RUBRAVIEW_REPEAT_SHUFFLE || strip_active(app) || page_count(app) < 2) return false;
    shuffle_note_screen(app);
    int32_t now = current_page_index(app);
    int32_t to = direction < 0 ? rubraview_shuffle_history_back(&app->shuffle_hist) : rubraview_shuffle_history_forward(&app->shuffle_hist);
    if (to < 0 && direction > 0) {
        to = rubraview_shuffle_pick(&app->shuffle, now, page_any, app);
        /* a pick on the screen's own spread (its other page) is passed: it is shown already */
        for (int tries = 0; to >= 0 && spread_index_for_page(app, to) == app->spread_index && tries < 8; ++tries) {
            if ((size_t)to < app->shuffle_flags_count && !app->shuffle_flags[to]) { app->shuffle_flags[to] = 1; app->shuffle.played_count++; }
            to = rubraview_shuffle_pick(&app->shuffle, now, page_any, app);
        }
    }
    if (to < 0) {
        if (direction < 0) osd_say(app, TU8("the first of the shuffle's history"));
        return true;
    }
    bool along = direction < 0 || rubraview_shuffle_history_forward(&app->shuffle_hist) == to;
    go_to_spread(app, spread_index_for_page(app, to));
    update_precache(app);
    /* said to the history as what it is — a step along it, or a new page — never guessed from the page */
    int32_t shown = current_page_index(app);
    if (shown == now) return true;   /* it did not go (a subtitle not saved held it) */
    if (along) rubraview_shuffle_history_step(&app->shuffle_hist, direction);
    else rubraview_shuffle_history_push(&app->shuffle_hist, shown);
    if (rubraview_shuffle_history_current(&app->shuffle_hist) != shown) rubraview_shuffle_history_note(&app->shuffle_hist, shown);
    app->shuffle_seen = shown;
    rubraview_shuffle_mark(&app->shuffle, (size_t)shown);
    int32_t other = app->layout.spreads[app->spread_index].right_index;
    if (other >= 0 && (size_t)other < app->shuffle_flags_count && !app->shuffle_flags[other]) { app->shuffle_flags[other] = 1; app->shuffle.played_count++; }
    return true;
}

/* The page to play when this one ends, decided once for it (a shuffle's
   pick must not change between preparing the next track and reaching it). */
static int32_t media_follow_page(app_state_t *app) {
    if (!app->media || app->media_page < 0) return -1;
    rubraview_repeat_mode_t mode = repeat_mode(app);
    size_t count = page_count(app);
    if (app->follow_for == app->media_page && app->follow_mode == (int32_t)mode && app->follow_count == count) {
        return app->follow_page;
    }
    if (mode == RUBRAVIEW_REPEAT_SHUFFLE && shuffle_ready(app)) {
        shuffle_note_screen(app);
        rubraview_shuffle_mark(&app->shuffle, (size_t)app->media_page);
        /* RV-288: Forward's page when the history has one past here and it plays; else a pick among those that play */
        int32_t ahead = rubraview_shuffle_history_current(&app->shuffle_hist) == app->media_page ? rubraview_shuffle_history_forward(&app->shuffle_hist) : -1;
        bool along = ahead >= 0 && page_plays(app, (size_t)ahead);
        app->follow_page = along ? ahead : rubraview_shuffle_pick_within(&app->shuffle, app->media_page, page_plays, app);
        app->shuffle_picked = along ? -1 : app->follow_page;
    } else {
        app->follow_page = rubraview_repeat_follow(mode, app->media_page, count, page_plays, app, &app->shuffle);
    }
    app->follow_for = app->media_page;
    app->follow_mode = (int32_t)mode;
    app->follow_count = count;
    return app->follow_page;
}

/* The film or the song has ended and is holding its last moment: go on as
   the mode says. A slide show decides for itself; A-B repeat never ends. */
void media_toggle_pause(app_state_t *app);
static void media_after_end(app_state_t *app) {
    if (app->slideshow_running || repeat_mode(app) == RUBRAVIEW_REPEAT_STOP || app->subs_timing) return;   /* RV-406: a line is being timed */
    /* RV-402: a short film can end before the files beside it are known */
    app->media_end_waits = app->source_folder_pending && repeat_mode(app) != RUBRAVIEW_REPEAT_ONE;
    if (app->media_end_waits) return;
    int32_t next = media_follow_page(app);
    if (next < 0) return;
    if (next == app->media_page) {
        media_toggle_pause(app);   /* ended: it plays again from the start */
        return;
    }
    app->follow_for = -1;
    app->subs_leave_unasked = true;
    go_to_spread(app, spread_for_chosen_page(app, next));
    app->subs_leave_unasked = false;
    update_precache(app);
}

void media_end_resume(app_state_t *app) {
    if (!app->media_end_waits) return;
    app->media_end_waits = false;
    if (app->media && app->media_ended) media_after_end(app);
}

/* ---- RV-075: one track running into the next ---- */

/* The page after this one, when it is a music file. A folder holds
   pictures and films too, and neither is something to slide into: the
   next track is the next *page*, and only when it is a track. */
static int32_t media_follow_page(app_state_t *app);
static int32_t music_next_page(app_state_t *app) {
    /* What plays next is the end-of-file mode's choice (owner, 2026-09-29);
       it is prepared under this one only when it is a track, not the same one. */
    int32_t next = media_follow_page(app);
    if (next < 0 || next == app->media_page) return -1;
    proven_u8str_view_t path = app->source.pages[next].path;
    if (!is_media_path(path) || !rubraview_tags_is_music_name(rubraview_path_basename(path))) return -1;
    return next;
}

static void music_next_close(app_state_t *app) {
    if (app->next_media) rubraview_pal_media_close(app->next_media);
    app->next_media = NULL;
    app->next_info = (rubraview_media_info_t){0};
    app->next_page = -1;
    app->next_playing = false;
    app->music_overlapping = false;
    app->music_end_seen = 0.0;
}

/* The one that was waiting becomes the one that is playing. Nothing is
   opened here — that is the whole point — so the page moves to it with
   the player it already has. */
static void music_promote_next(app_state_t *app) {
    if (!app->next_media) return;
    int32_t page = app->next_page;

    if (app->media) rubraview_pal_media_close(app->media);
    vobsub_clear(app);
    pgs_clear(app);
    music_clear(app);

    app->media = app->next_media;
    app->media_info = app->next_info;
    app->media_page = page;
    app->next_media = NULL;
    app->next_page = -1;
    app->next_playing = false;
    app->music_overlapping = false;
    app->music_end_seen = 0.0;

    rubraview_pal_media_set_gain(app->media, 1.0);
    app->media_paused = false;
    app->media_ended = false;
    app->media_progress_pos = -1.0;   /* 1.25.2: counted from now, not from the film before */
    app->media_progress_at = rubraview_pal_time_now_seconds();
    app->media_has_frame = false;
    app->media_sought = false;
    app->media_position = 0.0;
    app->media_title_tenth = -1;
    app->media_master = rubraview_media_master_for(app->media_info.has_audio, app->media_info.audio_output);
    app->media_clock = rubraview_media_clock_create(app->media_master, 0.0, rubraview_pal_time_now_seconds());
    rubraview_media_clock_set_rate(&app->media_clock, media_rate(app), rubraview_pal_time_now_seconds());
    app->ab_a = app->ab_b = -1.0;      /* a repeat belongs to the track it was set in */

    music_load(app, app->source.pages[page].path);
    subtitle_load(app, app->source.pages[page].path);
    (void)media_page_ready(app);

    /* And the page on screen follows. `media_prepare` sees that the
       player is already this page's and leaves it alone. */
    go_to_spread(app, spread_index_for_page(app, page));
    update_precache(app);
}

/* Called once a tick while a track plays: open the next one in time,
   start it when it is due, and hold both at the levels the plan says. */
static void music_transition_tick(app_state_t *app) {
    if (!app->media || app->media_info.has_video || app->media_paused) return;
    if (app->media_info.live) return;   /* RV-157: a station never ends on its own, so nothing follows it in time */

    rubraview_track_change_t how = {
        .gapless = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("gapless")) != 0.0,
        .crossfade_seconds = rubraview_settings_get(&app->settings, PROVEN_LIT("audio"), PROVEN_LIT("crossfade_seconds")),
    };
    /* RV-406 (R455.5): its lines are being worked on: it is not handed over; its end asks as any leaving does */
    int32_t next = app->subs_timing || rubraview_subtitle_changed(&app->subtitle) ? -1 : music_next_page(app);
    /* The track that was waiting is no longer the one that follows —
       the reader moved on by hand — so it is let go. */
    if (app->next_media && app->next_page != next) music_next_close(app);

    rubraview_track_plan_t plan = rubraview_track_plan(how, app->media_position,
                                                       app->media_info.duration_seconds, next >= 0);

    if (plan.open_next && !app->next_media && next >= 0 && is_station_path(app->source.pages[next].path)) {
        app->next_page = next;   /* RV-157: a station is not opened ahead; it is joined when it is reached */
    } else if (plan.open_next && !app->next_media && next >= 0) {
        proven_u8str_view_t path = app->source.pages[next].path;
        rubraview_media_backend_t order[2];
        size_t count = rubraview_media_decoder_order(app->media_decoder,
                                                     rubraview_pal_media_backend_available(RUBRAVIEW_BACKEND_FFMPEG),
                                                     order);
        for (size_t i = 0; i < count; ++i) {
            /* No graphics card for a track: there are no pictures in it. */
            filmcache_for(app, path);
            rubraview_media_open_result_t opened = rubraview_pal_media_open(path, order[i], NULL);
            if (opened.media) {
                app->next_media = opened.media;
                app->next_info = opened.info;
                app->next_page = next;
                app->next_playing = false;
                rubraview_pal_media_set_gain(app->next_media, 0.0);
                rubraview_pal_media_set_paused(app->next_media, true);
                break;
            }
        }
        /* One that cannot be opened is not tried again every tick: the
           end of this track will move to it in the ordinary way. */
        if (!app->next_media) app->next_page = next;
    }

    if (plan.start_next && app->next_media && !app->next_playing) {
        rubraview_pal_media_set_paused(app->next_media, false);
        app->next_playing = true;
    }

    rubraview_pal_media_set_gain(app->media, plan.gain_current);
    if (app->next_media) rubraview_pal_media_set_gain(app->next_media, plan.gain_next);
    app->music_overlapping = app->next_playing && !plan.close_current;

    if (plan.close_current && app->next_playing) music_promote_next(app);
}

/* D-15 A-B repeat: past B, back to A. */
void media_seek_to(app_state_t *app, double seconds);
void media_ab_check(app_state_t *app) {
    if (!app->media || app->media_paused || app->ab_a < 0.0 || app->ab_b <= app->ab_a) return;
    if (app->media_position >= app->ab_b) {
        media_seek_to(app, app->ab_a);
        /* The picture still shown is from past B until the next frame
           comes; without this every tick would seek again and it would
           never play on. */
        app->media_position = app->ab_a;
    }
}

void media_seek_to(app_state_t *app, double seconds) {
    rubraview_seek_coalescer_reset(&app->seek_coalescer);
    media_seek_to_mode(app, seconds, RUBRAVIEW_SEEK_EXACT);
}

/* RV-261, RV-393: Left / Right and the long seeks: keyframe seek when Settings › Video says so,
   when holding the key, or on rapid consecutive taps (< 0.35 s). Exact mode settles after preview. */
void media_seek_arrow(app_state_t *app, double delta) {
    bool keyframe_only = rubraview_settings_get(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("arrow_seek_keyframes")) > 0.5;
    bool rapid = app->key_repeat || iogov_rt_rapid_nav();
    bool use_kf = false;
    double now = rubraview_pal_time_now_seconds();
    double target = rubraview_seek_coalescer_arrow(&app->seek_coalescer, app->media_position, app->media_info.duration_seconds,
                                                   delta, now, keyframe_only, rapid, &use_kf);
    media_seek_to_mode(app, target,
                       !use_kf ? RUBRAVIEW_SEEK_EXACT : delta > 0.0 ? RUBRAVIEW_SEEK_KEY_FORWARD : RUBRAVIEW_SEEK_KEY_BACK);
}

void media_seek_to_mode(app_state_t *app, double seconds, rubraview_seek_mode_t mode) {
    if (!app->media) return;
    if (app->media_info.live) { osd_say(app, TU8("a live station cannot be wound")); return; }   /* RV-157 */
    double duration = app->media_info.duration_seconds;
    if (duration > 0.0 && seconds > duration) seconds = duration;
    if (seconds < 0.0) seconds = 0.0;
    rubraview_pal_media_log("app: seek to {:.3} s", PROVEN_ARG(seconds));
    /* RV-393: pause background I/O immediately and accumulate rapid arrow seeks from target position. */
    iogov_rt_note_nav();
    double now = rubraview_pal_time_now_seconds();
    app->nav_last_at = now;
    app->media_seek_started_at = now;
    app->media_seek_preview_logged = false;
    app->media_position = seconds;
    app->media_settled_at = 0.0;
    rubraview_pal_media_seek_mode(app->media, seconds, mode);
    rubraview_media_clock_seek(&app->media_clock, seconds, now);
    /* The landing frame shows at once, even while paused; a sound-only
       page keeps its picture. */
    app->media_has_frame = !app->media_info.has_video;
    app->media_sought = true;
    app->media_ended = false;
    app->media_end_waits = false;
    (void)media_hold_begin(app);   /* RV-402: heard again when its picture lands */
    app->media_progress_pos = -1.0;   /* 1.25.2: counted from now, not from the film before */
    app->media_progress_at = rubraview_pal_time_now_seconds();
}

void media_toggle_pause(app_state_t *app) {
    if (!app->media) return;
    double now = rubraview_pal_time_now_seconds();
    if (app->media_paused) {
        /* At the end, playing again starts from the beginning. */
        if (app->media_ended) media_seek_to(app, 0.0);
        app->media_paused = false;
        /* RV-402: played again from the start, or from a place whose picture has not landed: with its picture */
        if (app->media_has_frame || !media_hold_begin(app)) {
            rubraview_media_clock_resume(&app->media_clock, now);
            rubraview_pal_media_set_paused(app->media, false);
        }
    } else {
        rubraview_media_clock_pause(&app->media_clock, now);
        rubraview_pal_media_set_paused(app->media, true);
        app->media_paused = true;
        app->media_hold = false;
    }
    update_window_title(app);
}

static double media_frame_seconds(const app_state_t *app) {
    return app->media_info.frame_rate > 0.0 ? 1.0 / app->media_info.frame_rate : 1.0 / 30.0;
}

/* §5.3 frame stepping. Forward takes the next decoded frame; back seeks
   into the middle of the previous frame's interval, which the exact seek
   turns into that frame. Either way playback is paused first. */
void media_step(app_state_t *app, bool forward) {
    if (!app->media || !app->media_info.has_video) return;   /* sound has no frames to step */
    if (!app->media_paused) {
        rubraview_media_clock_pause(&app->media_clock, rubraview_pal_time_now_seconds());
        rubraview_pal_media_set_paused(app->media, true);
        app->media_paused = true;
        app->media_hold = false;
    }
    if (!forward) {
        media_seek_to(app, app->media_position - media_frame_seconds(app) * 0.5);
        update_window_title(app);
        return;
    }
    app_page_t *page = media_page_ready(app);
    rubraview_video_frame_t frame;
    for (int i = 0; i < 100; ++i) {
        if (rubraview_pal_media_peek_frame(app->media, &frame)) {
            if (!frame.preview) break;
            rubraview_pal_media_pop_frame(app->media);   /* RV-261: a seek's keyframe is not a step */
            continue;
        }
        rubraview_pal_time_sleep_ms(5);   /* the decoder is at most one frame behind */
    }
    if (page && rubraview_pal_media_peek_frame(app->media, &frame)) {
        media_show(app, page, &frame);
        rubraview_pal_media_pop_frame(app->media);
        rubraview_media_clock_seek(&app->media_clock, frame.pts, rubraview_pal_time_now_seconds());
    }
}
