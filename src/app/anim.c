/*
 * Animated images and sub-pages: their frames read, shown and kept, a frame copied or taken, the clock that
 * steps them, and seeking (§3.20; RV-163, D-197: moved from main.c as it was).
 */
#include "app.h"
#include "rubraview/areasel.h"

/* ---- animated images and sub-pages (§3.20) ---- */

/* A TIFF's pages or an ICO's sizes; an animation's frames are as many as the file has. */
#define ANIM_MAX_FRAMES 8192
/* Every frame's picture is kept while all of them together fit in this.
   Of a longer animation (D-84) every so-manieth is kept, and the frames
   between are drawn again from the nearest kept one before them. */
#define ANIM_CACHE_BYTES ((uint64_t)384 << 20)

void next_spread(app_state_t *app);

/* D-82: an animation that plays by itself, and so is handled as a film
   is — a place in seconds, a seek bar, A-B, speed, stop. */
bool anim_plays(const app_state_t *app) {
    return app->anim_active && !app->media && app->animation.kind == RUBRAVIEW_FRAMES_ANIMATION;
}

/* What happens at its end: 0 round again, 1 stop there, 2 the next file. */
int anim_end_mode(const app_state_t *app) {
    int mode = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("viewer"), PROVEN_LIT("animation_end")));
    return mode >= 0 && mode <= 2 ? mode : 0;
}

static void anim_close(app_state_t *app) {
    if (app->anim_cache) {
        for (size_t i = 0; i < app->animation.frame_count; ++i) rubraview_free(app->anim_cache[i]);
        rubraview_free(app->anim_cache);
        app->anim_cache = NULL;
    }
    app->anim_kept_bytes = 0;
    rubraview_free(app->anim_buffers);
    app->anim_buffers = NULL;
    if (app->anim_reader) {
        /* The frame list was the reader's. */
        app->animation.frames = NULL;
        app->animation.frame_count = 0;
        app->anim_canvas.frames = NULL;
        app->anim_canvas.frame_count = 0;
    }
    rubraview_pal_anim_close(app->anim_reader);
    app->anim_reader = NULL;
    app->anim_texture = NULL;   /* the page owns it */
}

static bool anim_read_frame(void *ctx, size_t index, uint8_t *dst, size_t stride) {
    app_state_t *app = (app_state_t*)ctx;
    return rubraview_pal_anim_read(app->anim_reader, index, dst, stride, app->animation.frames[index].height);
}

/* One frame of the open animation as the whole picture, on the page. */
/* RV-108 (RFC-0001 §5.3, §3.20.1): the picture on screen of a film or an
   animation, copied to the clipboard or written as a PNG beside its file.
   It is asked for (`frame_wanted`) and taken where the next frame's
   pixels are at hand: a paused film is asked for its frame again. */
double play_position(const app_state_t *app);

/* RV-141 (5): a buffer's size from a picture's, checked — SIZE_MAX, which malloc refuses,
   when it does not fit (a width and a height come out of a file). */
size_t picture_bytes(size_t w, size_t h, size_t per_pixel, size_t extra) {
    size_t n = 0;
    if (!rubraview_size_product(&n, w, h, per_pixel) || PROVEN_CKD_ADD(&n, n, extra)) return SIZE_MAX;
    return n;
}

size_t bytes_scaled(size_t n, size_t k, size_t extra) {
    size_t out = 0;
    if (n == SIZE_MAX || PROVEN_CKD_MUL(&out, n, k) || PROVEN_CKD_ADD(&out, out, extra)) return SIZE_MAX;
    return out;
}

/* RV-116 (owner, 2026-10-14): Ctrl+C, or Copy picture, on a still picture — the
   picture as its file holds it, at its own size (not turned or adjusted as it is
   shown), read again into memory of its own that is given back at once. */
void picture_copy(app_state_t *app) { (void)picture_copy_part(app, current_page_index(app), NULL); }

/* RV-334: or the `part` of it marked. */
/* `read`: the part goes to the words' reading, not to the clipboard (R462) */
static bool picture_part(app_state_t *app, int32_t page, const rubraview_crop_rect_t *part, bool read) {
    if (page < 0 || (size_t)page >= page_count(app) || !app->pages[page].loaded) {
        osd_say(app, TU8("there is no picture to copy"));
        return false;
    }
    int32_t w = real_w(&app->pages[page]), h = real_h(&app->pages[page]);
    if (w <= 0 || h <= 0 || (uint64_t)w * (uint64_t)h > (uint64_t)200000000u) {
        osd_say(app, TU8("this picture is too large to copy"));
        return false;
    }
    size_t big = picture_bytes((size_t)w, (size_t)h, 4u * 3u, 16u << 20);
    void *memory = rubraview_alloc(big);
    if (!memory) { osd_say(app, TU8("there is not memory enough to copy this picture")); return false; }
    proven_arena_t scratch = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t*)memory, .size = big });
    rubraview_pixbuf_t full = {0};
    proven_u8str_view_t path = app->source.pages[page].path;
    if (path.size > 0) {
        full = rubraview_pal_image_read_pixels_within(&scratch, path, rubraview_mem_view(NULL, 0), true, 0, 0);
    } else {
        rubraview_page_bytes_t bytes = { .ok = false };
        AcquireSRWLockExclusive(&app->source_lock);
        bytes = rubraview_page_source_read(&scratch, &app->source, (size_t)page, MAX_PAGE_BYTES);
        ReleaseSRWLockExclusive(&app->source_lock);
        if (bytes.ok && bytes.data.size > 0) {
            full = rubraview_pal_image_read_pixels_within(&scratch, PROVEN_LIT(""),
                                                          rubraview_mem_view((const uint8_t*)bytes.data.ptr, bytes.data.size), true, 0, 0);
        }
    }
    rubraview_pixbuf_t bgra = !rubraview_pixbuf_is_valid(&full) || full.format == RUBRAVIEW_PIXFMT_BGRA8
        ? full : rubraview_pixbuf_convert(&scratch, &full, RUBRAVIEW_PIXFMT_BGRA8);
    bool copied = false;
    if (rubraview_pixbuf_is_valid(&bgra)) {
        rubraview_crop_rect_t r = part ? rubraview_areasel_scaled(*part, w, h, bgra.width, bgra.height)
                                       : (rubraview_crop_rect_t){ 0, 0, bgra.width, bgra.height };
        const uint8_t *at = bgra.pixels + (size_t)r.y * (size_t)bgra.stride + (size_t)r.x * 4u;
        if (read && r.width > 0) {
            area_text_begin(app, at, r.width, r.height, (size_t)bgra.stride);
            rubraview_free(memory);
            return true;
        }
        copied = r.width > 0 && rubraview_pal_clipboard_set_image(app->window, at,
                                                                  r.width, r.height, (size_t)bgra.stride);
    }
    rubraview_free(memory);
    osd_say(app, read ? TU8("the area could not be read") : !copied ? TU8("the picture could not be copied") : part ? TU8("the area is on the clipboard") : TU8("the picture is on the clipboard"));
    return copied;
}

bool picture_copy_part(app_state_t *app, int32_t page, const rubraview_crop_rect_t *part) { return picture_part(app, page, part, false); }
bool picture_read_part(app_state_t *app, int32_t page, const rubraview_crop_rect_t *part) { return picture_part(app, page, part, true); }

/* RV-332 (RFC-0011 A4, R381; owner 2026-11-28: "좋습니다. 이건 우클릭 메뉴에 들어가는게 좋다고 생각됩니다."): the picture
   on screen as the desktop's wallpaper, `position` 0..5 (fill, fit, stretch, centre, tile, span), on every monitor or
   only the one this window is on. A JPEG, PNG or BMP on disk is given to Windows as it is; any other picture (WebP,
   AVIF, JPEG XL, a page in an archive, ...) is written first as %LOCALAPPDATA%\Rubraview\wallpaper.png. */
void wallpaper_set(app_state_t *app, int32_t position, bool this_monitor) {
    int32_t page = current_page_index(app);
    if (page < 0 || (size_t)page >= page_count(app) || !app->pages[page].loaded || app->media) {
        osd_say(app, TU8("there is no picture to make the wallpaper"));
        return;
    }
    proven_u8str_view_t path = app->source.pages[page].path;
    bool as_is = path.size > 0 && app->source.archive_path.size == 0 && !rubraview_path_win_wants_literal(path) &&
                 (rubraview_path_has_ext(path, ".jpg") || rubraview_path_has_ext(path, ".jpeg") ||
                  rubraview_path_has_ext(path, ".png") || rubraview_path_has_ext(path, ".bmp"));
    void *memory = NULL;
    char kept[1024];
    if (!as_is) {   /* decoded and written where Windows can read it */
        int32_t w = real_w(&app->pages[page]), h = real_h(&app->pages[page]);
        if (w <= 0 || h <= 0 || (uint64_t)w * (uint64_t)h > (uint64_t)200000000u) { osd_say(app, TU8("this picture is too large for a wallpaper")); return; }
        size_t big = picture_bytes((size_t)w, (size_t)h, 4u * 3u, 16u << 20);
        memory = rubraview_alloc(big);
        if (!memory) { osd_say(app, TU8("there is not memory enough for this picture")); return; }
        proven_arena_t scratch = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t*)memory, .size = big });
        rubraview_pixbuf_t full = {0};
        if (path.size > 0 && app->source.archive_path.size == 0) {
            full = rubraview_pal_image_read_pixels_within(&scratch, path, rubraview_mem_view(NULL, 0), true, 0, 0);
        } else {
            AcquireSRWLockExclusive(&app->source_lock);
            rubraview_page_bytes_t bytes = rubraview_page_source_read(&scratch, &app->source, (size_t)page, MAX_PAGE_BYTES);
            ReleaseSRWLockExclusive(&app->source_lock);
            if (bytes.ok && bytes.data.size > 0)
                full = rubraview_pal_image_read_pixels_within(&scratch, PROVEN_LIT(""), rubraview_mem_view((const uint8_t*)bytes.data.ptr, bytes.data.size), true, 0, 0);
        }
        proven_u8str_view_t dir = rubraview_pal_fs_expand_env(&scratch, PROVEN_LIT("%LOCALAPPDATA%\\Rubraview"));
        int n = rubraview_fmt(kept, sizeof kept, "{}\\wallpaper.png", PROVEN_ARG(dir));
        rubraview_export_options_t options = rubraview_export_defaults();
        options.format = RUBRAVIEW_EXPORT_PNG;
        if (n <= 0 || !rubraview_pixbuf_is_valid(&full) || !rubraview_pal_fs_make_dirs(dir) ||
            !rubraview_pal_image_save((proven_u8str_view_t){ (const proven_byte_t *)kept, (size_t)n }, &full, &options)) {
            rubraview_free(memory);
            osd_say(app, TU8("the picture could not be written for the wallpaper"));
            return;
        }
        path = (proven_u8str_view_t){ (const proven_byte_t *)kept, (size_t)n };
    }
    bool ok = rubraview_pal_set_wallpaper(path, position, this_monitor ? rubraview_pal_window_native_handle(app->window) : NULL);
    rubraview_free(memory);
    osd_say(app, ok ? TU8("the wallpaper is set") : TU8("Windows did not take it as the wallpaper"));
}

void frame_take(app_state_t *app, const uint8_t *bgra, int32_t width, int32_t height, size_t stride) {
    int wanted = app->frame_wanted;
    bool of_area = app->frame_area, to_web = app->area_to_web;   /* RV-334 */
    app->frame_wanted = FRAME_NOT;
    app->frame_area = app->area_to_web = false;
    if (wanted == FRAME_NOT || !bgra || width <= 0 || height <= 0) return;
    if (of_area) {
        rubraview_crop_rect_t r;
        if (!area_frame_part(app, width, height, &r)) return;   /* let go of since */
        bgra += (size_t)r.y * stride + (size_t)r.x * 4u;
        width = r.width;
        height = r.height;
    }
    if (wanted == FRAME_TEXT) { area_text_begin(app, bgra, width, height, stride); return; }
    if (wanted == FRAME_COPY) {
        bool copied = rubraview_pal_clipboard_set_image(app->window, bgra, width, height, stride);
        if (copied && to_web) { area_web_open(app); return; }
        osd_say(app, !copied ? TU8("the frame could not be copied") : of_area ? TU8("the area is on the clipboard") : TU8("the frame is on the clipboard"));
        return;
    }
    int32_t page = app->media ? app->media_page : app->anim_page;
    if (page < 0 || (size_t)page >= page_count(app) || app->source.archive_path.size > 0) {
        osd_say(app, TU8("a frame is saved beside its file; this one is in an archive (Ctrl+C copies it)"));
        return;
    }
    proven_u8str_view_t path = app->source.pages[page].path;
    proven_u8str_view_t name = rubraview_path_basename(path);
    size_t stem = name.size;
    for (size_t i = name.size; i > 0; --i) if (name.ptr[i - 1] == '.') { stem = i - 1; break; }
    double at = app->media ? app->media_position : play_position(app);
    char file[512];
    int n = rubraview_fmt(file, sizeof(file), "{}_{:02}-{:02}-{:03}{}.png", PROVEN_ARG(rubraview_bytes_view(name.ptr, (int)(stem < 400 ? stem : 400))),
                     PROVEN_ARG((int)(at / 60.0)), PROVEN_ARG((int)fmod(at, 60.0)), PROVEN_ARG((int)(fmod(at, 1.0) * 1000.0)), PROVEN_ARG(of_area ? "_area" : ""));
    if (n <= 0) return;
    proven_u8str_view_t target = rubraview_path_join(app->arena, rubraview_path_dirname(path), (proven_u8str_view_t){ .ptr = (const proven_byte_t *)file, .size = (size_t)n });
    /* The frame as the writer wants it: its own rows, alpha full. */
    uint8_t *copy = (uint8_t*)rubraview_malloc_product((size_t)width, 4u, (size_t)height);
    if (!copy) return;
    for (int32_t y = 0; y < height; ++y) {
        proven_sys_mem_copy(copy + (size_t)y * (size_t)width * 4u, bgra + (size_t)y * stride, (size_t)width * 4u);
        for (int32_t x = 0; x < width; ++x) copy[((size_t)y * (size_t)width + (size_t)x) * 4u + 3u] = 255;
    }
    rubraview_pixbuf_t pixels = { .pixels = copy, .width = width, .height = height, .stride = width * 4,
                                  .format = RUBRAVIEW_PIXFMT_BGRA8 };
    rubraview_export_options_t options = rubraview_export_defaults();
    options.format = RUBRAVIEW_EXPORT_PNG;
    bool written = rubraview_pal_image_save(target, &pixels, &options);
    rubraview_free(copy);
    if (wanted == FRAME_EDIT && written && target.size < sizeof(app->edit_after)) {
        proven_sys_mem_copy(app->edit_after, target.ptr, target.size);   /* Edit opens once it is the page on screen */
        app->edit_after[target.size] = '\0';
        /* RV-270: not here: this runs inside the film's frame loop, and opening the folder again closes the film
           the loop goes on to take the frame from (1.40.1 crashed in rubraview_pal_media_pop_frame) */
        app->edit_reopen_at = (size_t)page + 2;
    }
    char line[600];
    rubraview_fmt(line, sizeof(line), written ? T("frame saved: {}") : T("could not write {}"), PROVEN_ARG(file));
    osd_say(app, cstr(line));
}

static void anim_show(app_state_t *app, size_t frame_index) {
    app_page_t *page = &app->pages[app->anim_page];
    rubraview_frame_canvas_t *canvas = &app->anim_canvas;
    size_t stride = (size_t)canvas->width * 4;
    size_t whole = stride * (size_t)canvas->height;

    const uint8_t *picture = app->anim_cache ? app->anim_cache[frame_index] : NULL;
    if (!picture) {
        /* From the nearest kept picture before it, unless the canvas
           already stands nearer. */
        size_t start = rubraview_frame_canvas_start(canvas, frame_index);
        size_t near_kept = frame_index;
        bool kept_before = false;
        if (app->anim_cache) {
            while (near_kept > start) {
                --near_kept;
                if (app->anim_cache[near_kept]) { kept_before = true; break; }
            }
        }
        bool canvas_nearer = canvas->shown >= 0 && (size_t)canvas->shown <= frame_index &&
                             (!kept_before || (size_t)canvas->shown >= near_kept);
        if (kept_before && !canvas_nearer) rubraview_frame_canvas_seed(canvas, near_kept, app->anim_cache[near_kept]);
        if (!rubraview_frame_canvas_show(canvas, frame_index, anim_read_frame, app)) return;
        picture = canvas->pixels;
        /* Kept when it is far enough from the last kept one, and there is room. */
        size_t apart = kept_before ? frame_index - near_kept : frame_index - start + app->anim_keep_stride;
        if (app->anim_cache && apart >= app->anim_keep_stride &&
            rubraview_frame_canvas_keepable(canvas, frame_index) &&
            app->anim_kept_bytes + whole <= ANIM_CACHE_BYTES) {
            uint8_t *kept = (uint8_t*)rubraview_alloc(whole);
            if (kept) {
                proven_sys_mem_copy(kept, canvas->pixels, whole);
                app->anim_cache[frame_index] = kept;
                app->anim_kept_bytes += whole;
            }
        }
    }
    {
        /* The texture has no see-through: what shows through is the
           window's own colour, as around any picture. */
        const uint8_t back[3] = { (uint8_t)(COLOR_CANVAS & 0xFF), (uint8_t)((COLOR_CANVAS >> 8) & 0xFF), (uint8_t)((COLOR_CANVAS >> 16) & 0xFF) };
        uint8_t *flat = canvas->scratch;
        for (size_t i = 0; i < whole; i += 4) {
            uint32_t a = picture[i + 3];
            if (a == 255) { proven_sys_mem_copy(flat + i, picture + i, 4); continue; }
            uint32_t keep = 255 - a;
            for (int c = 0; c < 3; ++c) {
                uint32_t v = picture[i + c] + (back[c] * keep + 127) / 255;
                flat[i + c] = (uint8_t)(v > 255 ? 255 : v);
            }
            flat[i + 3] = 255;
        }
        picture = flat;
    }

    if (!page->texture || page->texture != app->anim_texture) {
        rubraview_texture_t *texture = rubraview_pal_texture_create_bgra(app->renderer, canvas->width, canvas->height);
        if (!texture) return;
        if (page->texture) rubraview_pal_texture_destroy(page->texture);
        page->texture = texture;
        app->anim_texture = texture;
        if (page->width != canvas->width || page->height != canvas->height) app->needs_relayout = true;
        page->width = page->full_width = canvas->width;
        page->height = page->full_height = canvas->height;
        page->reduced = false;
        page->loaded = true;
    }
    (void)rubraview_pal_texture_upload_bgra(page->texture, picture, (int32_t)stride);
    if (app->frame_wanted) frame_take(app, picture, canvas->width, canvas->height, stride);
}

/* Replaces the page's texture with one frame of it. The page keeps its
   own dimensions from the frame, because an ICO's mipmaps genuinely
   differ in size and the layout has to follow. */
void show_frame(app_state_t *app, size_t frame_index) {
    if (app->anim_page < 0) return;
    if (app->anim_reader) { anim_show(app, frame_index); return; }
    app_page_t *page = &app->pages[app->anim_page];

    proven_u8str_view_t path = app->source.pages[app->anim_page].path;
    rubraview_page_bytes_t bytes = { .data = PROVEN_LIT(""), .from_disk = true, .ok = false };
    void *mem = NULL;
    if (path.size == 0) {
        if (page_read_cost(app, (size_t)app->anim_page) > PAGE_JOB_MIN_COST) return;
        bytes = page_read_owned(&app->source, &app->source_lock, (size_t)app->anim_page, &mem);
        if (!bytes.ok) return;
    }

    double delay = 0.0;
    rubraview_image_load_result_t loaded = rubraview_pal_image_load_frame(
        app->renderer, path, rubraview_mem_view((const uint8_t*)bytes.data.ptr, bytes.data.size),
        frame_index, true, &delay);
    rubraview_free(mem);
    if (!loaded.ok) return;

    if (page->texture) rubraview_pal_texture_destroy(page->texture);
    page->texture = loaded.texture;
    page->width = loaded.width;
    page->height = loaded.height;
    page->full_width = loaded.full_width;
    page->full_height = loaded.full_height;
    page->reduced = loaded.reduced;
    page->loaded = true;
    app->needs_relayout = true;
}

/* Called whenever the page on screen changes. Most pages are ordinary
   images and this costs one frame-count query; the rest set up the
   clock, or — for an ICO — jump straight to the biggest mipmap, which
   §3.20.2 says is the one worth showing. */
void animation_prepare(app_state_t *app) {
    anim_close(app);
    app->anim_active = false;
    app->anim_page = -1;

    int32_t page_index = current_page_index(app);
    if (page_index < 0 || (size_t)page_index >= page_count(app)) return;

    if (app->pages[page_index].skipped) return;   /* D-98 */
    /* RV-393: a still image whose single decode already confirmed frame_count <= 1 needs ZERO extra disk reads. */
    if (app->pages[page_index].meta_known && !app->pages[page_index].animated &&
        app->pages[page_index].frame_count <= 1u) return;
    /* RV-395: a folder's picture not here yet is on its way in the decode pool; looking for its frames now would read
       the whole file on this thread. decodepool_take calls again when it came and has more than one. */
    if (page_pooled(app, (size_t)page_index) &&
        !app->pages[page_index].loaded && !app->pages[page_index].failed) return;
    proven_u8str_view_t path = app->source.pages[page_index].path;
    /* A film or a track is no picture to look for frames in. Looking read
       the whole file, twice, before it played — minutes over a network
       share (owner, 2026-10-11; since D-82, 0.0.39). */
    if (is_media_path(path) || is_text_path(path) || is_text_path(app->source.pages[page_index].name)) return;
    if (list_row_is_book(app, page_index)) return;   /* RV-276 */
    rubraview_page_bytes_t bytes = { .data = PROVEN_LIT(""), .from_disk = true, .ok = false };
    void *mem = NULL;
    if (path.size == 0) {
        /* A far page in a streamed block is not read twice to look for frames. */
        if (page_read_cost(app, (size_t)page_index) > PAGE_JOB_MIN_COST) return;
        bytes = page_read_owned(&app->source, &app->source_lock, (size_t)page_index, &mem);
        if (!bytes.ok) return;
    }

    /* D-98: in a layout for pictures a picture that moves is not played but
       left out — unless it is the one the reader asked for by name. */
    if (app->layout_opts.mode != RUBRAVIEW_PAGE_LAYOUT_SINGLE && page_index != app->layout_exempt &&
        page_moves(app, (size_t)page_index, &bytes)) {
        bool others = false;
        for (size_t i = 0; i < page_count(app) && !others; ++i) {
            others = !is_media_path(app->source.pages[i].path) && !is_text_path(app->source.pages[i].path) &&
                     !app->pages[i].animated && (int32_t)i != page_index;
        }
        app->pages[page_index].animated = true;
        if (others) {
            rubraview_free(mem);
            app->needs_relayout = true;
            return;
        }
    }

    /* D-82, D-84: an animated GIF, WebP or PNG first — kept open, laid
       together and played as a film is. */
    size_t timed_count = 0;
    int32_t canvas_w = 0, canvas_h = 0;
    const rubraview_frame_t *timed_frames = NULL;
    app->anim_reader = rubraview_pal_anim_open(path, rubraview_mem_view((const uint8_t*)bytes.data.ptr, bytes.data.size),
                                               &timed_frames, &timed_count, &canvas_w, &canvas_h);
    if (app->anim_reader) {
        rubraview_free(mem);
        size_t whole = picture_bytes((size_t)canvas_w, (size_t)canvas_h, 4u, 0);
        app->anim_buffers = (uint8_t*)rubraview_malloc_product(whole, 3, 1);
        if (!app->anim_buffers) { anim_close(app); return; }
        rubraview_frame_canvas_init(&app->anim_canvas, timed_frames, timed_count, canvas_w, canvas_h,
                                    app->anim_buffers, app->anim_buffers + whole, app->anim_buffers + whole * 2);
        app->animation = rubraview_animation_create(RUBRAVIEW_FRAMES_ANIMATION, timed_frames, timed_count);
        app->anim_keep_stride = rubraview_frame_keep_stride(whole, timed_count, ANIM_CACHE_BYTES);
        app->anim_kept_bytes = 0;
        app->anim_cache = (uint8_t**)rubraview_alloc_zero(timed_count, sizeof(uint8_t*));
        app->animation.speed = app->media_speed > 0.0 ? app->media_speed : 1.0;
        app->anim_page = page_index;
        app->anim_active = true;
        app->ab_a = app->ab_b = -1.0;   /* a repeat belongs to the file it was set in */
        if (app->slides && app->spread_index < app->layout.count) {
            app->slides[app->spread_index].kind = RUBRAVIEW_MEDIA_ANIMATED;
            app->slides[app->spread_index].duration_seconds = rubraview_animation_cycle_seconds(&app->animation);
        }
        /* The first frame as the whole picture: the page's own decode is
           the container's first frame alone, which may be a part of it. */
        show_frame(app, 0);
        if (rubraview_pal_anim_cut(app->anim_reader)) {
            char line[128];
            int n = rubraview_fmt(line, sizeof(line), T("showing the first {} pictures — the rest does not fit in memory"),
                             PROVEN_ARG((size_t)timed_count));
            if (n > 0) {
                osd_say(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)line, .size = (size_t)n });
                app->notice_seconds = MEDIA_NOTICE_SECONDS;
            }
        }
        return;
    }

    if (!app->anim_frames) {
        /* Kept for the session: one list, for whichever page has sub-pages. */
        app->anim_frames = (rubraview_frame_t*)rubraview_alloc_zero(ANIM_MAX_FRAMES, sizeof(rubraview_frame_t));
        if (!app->anim_frames) { rubraview_free(mem); return; }
    }
    size_t count = rubraview_pal_image_frame_info(path, rubraview_mem_view((const uint8_t*)bytes.data.ptr, bytes.data.size),
                                                  app->anim_frames, ANIM_MAX_FRAMES);
    rubraview_free(mem);
    if (count <= 1) return;               /* an ordinary image */
    if (count > ANIM_MAX_FRAMES) count = ANIM_MAX_FRAMES;

    rubraview_frame_kind_t kind = rubraview_animation_classify(app->anim_frames, count);
    bool timed = kind == RUBRAVIEW_FRAMES_ANIMATION;

    app->animation = rubraview_animation_create(kind, app->anim_frames, count);
    app->anim_page = page_index;
    app->anim_active = true;

    /* §3.2.6: a slide holding an animation waits for one full pass
       rather than the fixed interval, so a slide show does not cut a
       GIF off halfway. */
    if (timed && app->slides && app->spread_index < app->layout.count) {
        app->slides[app->spread_index].kind = RUBRAVIEW_MEDIA_ANIMATED;
        app->slides[app->spread_index].duration_seconds = rubraview_animation_cycle_seconds(&app->animation);
    }

    if (!timed) {
        /* §3.20.2: open an ICO at its largest layer. */
        size_t largest = rubraview_animation_largest_frame(&app->animation);
        if (largest != 0) {
            app->animation.current = largest;
            show_frame(app, largest);
        }
    }
}

void animation_tick(app_state_t *app, double dt) {
    if (!app->anim_active) return;
    app->animation.ab_a = app->ab_a;
    app->animation.ab_b = app->ab_b;
    int at_end = anim_end_mode(app);
    /* A slide show turns the page itself, after one pass. */
    app->animation.once = at_end != 0 && !app->slideshow_running;
    rubraview_animation_event_t event = rubraview_animation_tick(&app->animation, dt);
    if (event == RUBRAVIEW_ANIMATION_NONE) return;
    show_frame(app, app->animation.current);
    app->media_new_picture = true;
    /* The title is not rewritten for every frame: Windows answers each
       change with a message, and the loop would never rest (a film's is
       not either). It says the time when paused, stepped or sought. */
    if (event == RUBRAVIEW_ANIMATION_ENDED) update_window_title(app);
    if (event == RUBRAVIEW_ANIMATION_ENDED && at_end == 2 && app->spread_index + 1 < app->layout.count) next_spread(app);
}

/* D-82: where what plays is, how long it is, and going there — a film, a
   song or an animation alike. */
void media_seek_to(app_state_t *app, double seconds);
double play_position(const app_state_t *app) {
    return app->media ? app->media_position : anim_plays(app) ? rubraview_animation_position(&app->animation) : 0.0;
}
double play_duration(const app_state_t *app) {
    return app->media ? app->media_info.duration_seconds
         : anim_plays(app) ? rubraview_animation_cycle_seconds(&app->animation) : 0.0;
}
void play_seek(app_state_t *app, double seconds) {
    play_seek_scrub(app, seconds, false);
}

void play_seek_scrub(app_state_t *app, double seconds, bool dragging) {
    if (app->media) {
        if (app->media_info.has_video) iogov_rt_note_media_busy(0.8);
        media_seek_to_mode(app, seconds, dragging ? RUBRAVIEW_SEEK_KEY_BACK : RUBRAVIEW_SEEK_EXACT);
        return;
    }
    if (!anim_plays(app)) return;
    double duration = rubraview_animation_cycle_seconds(&app->animation);
    if (seconds > duration) seconds = duration;
    rubraview_animation_seek(&app->animation, seconds);
    show_frame(app, app->animation.current);
    update_window_title(app);
}
