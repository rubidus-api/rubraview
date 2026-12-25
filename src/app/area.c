/*
 * RV-334 (RFC-0011 A5 and B3, R459, D-455): an area of the picture or the film's frame on screen, marked while it is
 * viewed. Select area turns a drag into an area; let go, a small box beside it copies it, saves it, cuts a JPEG to it
 * without writing its pixels again, or takes it to a web search. The area is kept in the picture's own pixels
 * (core/areasel.c), so the zoom and the view's turn do not move it; another page or Edit drops it.
 */
#include "app.h"
#include "rubraview/areasel.h"
#include "rubraview/jpegtran.h"
#include "rubraview/exif.h"
#include "rubraview/utf8.h"
#include <math.h>

enum { AREA_COPY = 0, AREA_TEXT, AREA_SAVE, AREA_CUT, AREA_SEARCH, AREA_DROP, AREA_ROWS };
enum { CUT_NOT = 0, CUT_UNREAD, CUT_NOT_JPEG, CUT_REFUSED, CUT_UNWRITTEN, CUT_READY, CUT_WRITTEN };

/* The cut made on a thread of its own: read and cut first, written when what it takes is known (and agreed to). */
typedef struct area_cut {
    char source[2048], out[2048];
    void *mem;                       /* an archive page's bytes, read before; else the file is read here */
    size_t size;
    rubraview_crop_rect_t want, got; /* of the upright picture: what was marked, what the blocks give */
    int32_t width, height;           /* the picture it was marked on */
    proven_u8str_view_t made;        /* in `mem` or `work` */
    void *work;
    bool writing;
    rubraview_window_t *wake;
    HANDLE thread;
    volatile LONG done;
    int result;
} area_cut_t;

/* R462 (RV-335): the area's words being read, by Windows in a process of its own, waited for on a thread */
typedef struct area_text {
    uint8_t *bgra;
    int32_t width, height;
    char language[16], used[32];
    char *text;
    size_t size;
    rubraview_ocr_state_t state;
    rubraview_window_t *wake;
    HANDLE thread;
    atomic_int stop, done;
} area_text_t;

static struct {
    bool marking;                    /* a drag marks an area */
    bool has, box;                   /* there is one; its box of icons is shown */
    int32_t page;
    char name[512];                  /* the page's name: another one in its place drops the area */
    int32_t width, height;           /* the picture's own pixels */
    rubraview_crop_rect_t rect, from;
    rubraview_area_part_t held;
    bool making, moved;
    int32_t x0, y0;                  /* where the drag began, in the picture's pixels */
    double down_x, down_y;
    bool exporting;                  /* Export was opened for the area */
    int ask;                         /* 1: the web search asked about; 2: the cut's block edge; 3: a language Windows cannot read */
    rubraview_pal_rect_t rows[AREA_ROWS], frame, buttons[2];
    area_cut_t *cut;
    area_text_t *text;
} A;

static double area_dpi(const app_state_t *app) { return rubraview_pal_window_dpi_scale(app->window); }

static bool area_page_ok(app_state_t *app, int32_t page) {
    return page >= 0 && (size_t)page < page_count(app) && app->pages[page].loaded && real_w(&app->pages[page]) > 0 && real_h(&app->pages[page]) > 0;
}

static bool area_possible(app_state_t *app) {
    return !app->picker_open && !text_active(app) && !app->panel.open && page_count(app) > 0 && !(app->media && !app->media_info.has_video);
}

/* A film's or an animation's frame: taken from what is on screen, not from the file. */
static bool area_of_frame(app_state_t *app) {
    return (app->media && app->media_info.has_video && A.page == app->media_page) || (anim_plays(app) && A.page == app->anim_page);
}

/* The picture's own pixels to the window's, for a page on screen. */
static bool area_place(app_state_t *app, int32_t page, rubraview_mat3x2_t *out) {
    if (!area_page_ok(app, page)) return false;
    const app_page_t *p = &app->pages[page];
    double pw = picture_w(p), ph = picture_h(p);   /* the shape it is shown in (D-94) */
    rubraview_mat3x2_t own = rubraview_mat3x2_multiply(rubraview_mat3x2_scale(pw / real_w(p), ph / real_h(p)),
                                                       rubraview_orientation_matrix(view_orientation(app), pw, ph));
    if (strip_active(app)) {   /* as draw_strip places them */
        int32_t ww = 0, wh = 0;
        rubraview_pal_window_get_size(app->window, &ww, &wh);
        double width = strip_width(app, (double)ww), y = content_top(app) - app->strip_offset;
        for (size_t i = app->spread_index; i < page_count(app) && y < (double)wh; ++i) {
            if ((int32_t)i == page) {
                double ow = 0.0, oh = 0.0;
                rubraview_orientation_apply_size(view_orientation(app), pw, ph, &ow, &oh);
                if (ow <= 0.0 || app->pages[i].skipped) return false;
                *out = rubraview_mat3x2_multiply(rubraview_mat3x2_multiply(own, rubraview_mat3x2_scale(width / ow, width / ow)),
                                                 rubraview_mat3x2_translate(((double)ww - width) / 2.0 + app->pan_x, y));
                return true;
            }
            y += strip_page_height(app, i);
        }
        return false;
    }
    rubraview_composition_t comp;
    if (!spread_composition(app, &comp)) return false;
    for (size_t i = 0; i < comp.count; ++i) {
        const rubraview_draw_command_t *c = &comp.commands[i];
        if (c->page_index != page) continue;
        *out = rubraview_mat3x2_multiply(rubraview_mat3x2_multiply(own, rubraview_mat3x2_translate(-c->src_left, -c->src_top)), c->transform);
        return true;
    }
    return false;
}

static bool area_undo(rubraview_mat3x2_t m, double x, double y, double *px, double *py) {
    double det = m.a * m.d - m.b * m.c;
    if (fabs(det) < 1e-12) return false;
    x -= m.e; y -= m.f;
    *px = (x * m.d - y * m.c) / det;
    *py = (y * m.a - x * m.b) / det;
    return true;
}

/* A rectangle of the picture as it lies in the window. */
static rubraview_pal_rect_t area_on_screen(rubraview_mat3x2_t m, rubraview_crop_rect_t r) {
    double x0 = r.x * m.a + r.y * m.c + m.e, y0 = r.x * m.b + r.y * m.d + m.f;
    double rx = r.x + r.width, by = r.y + r.height;
    double x1 = rx * m.a + by * m.c + m.e, y1 = rx * m.b + by * m.d + m.f;
    return (rubraview_pal_rect_t){ fmin(x0, x1), fmin(y0, y1), fabs(x1 - x0), fabs(y1 - y0) };
}

/* The page under the pointer, and the picture's pixel there. */
static int32_t area_page_at(app_state_t *app, double x, double y, int32_t *ix, int32_t *iy) {
    for (size_t i = app->spread_index, n = 0; i < page_count(app) && n < 64; ++i, ++n) {
        int32_t page = (int32_t)i;
        if (!strip_active(app)) {
            if (n > 1 || app->spread_index >= app->layout.count) return -1;
            page = n == 0 ? app->layout.spreads[app->spread_index].left_index : app->layout.spreads[app->spread_index].right_index;
        }
        rubraview_mat3x2_t m;
        double px = 0.0, py = 0.0;
        if (!area_place(app, page, &m) || !area_undo(m, x, y, &px, &py)) continue;
        if (px < 0.0 || py < 0.0 || px >= real_w(&app->pages[page]) || py >= real_h(&app->pages[page])) continue;
        *ix = (int32_t)px;
        *iy = (int32_t)py;
        return page;
    }
    return -1;
}

static void area_cursor(app_state_t *app) {
    rubraview_pal_window_set_cursor_shape(app->window, A.marking ? RUBRAVIEW_CURSOR_CROSS : RUBRAVIEW_CURSOR_ARROW);
}

static void area_drop(app_state_t *app) {
    A.has = A.box = A.making = false;
    A.held = RUBRAVIEW_AREA_PART_NONE;
    A.exporting = false;
    if (A.ask == 1) A.ask = 0;
    area_cursor(app);
}

static bool area_name_same(app_state_t *app) {
    proven_u8str_view_t name = page_display_name(app, (size_t)A.page);
    size_t n = name.size < sizeof A.name - 1 ? name.size : sizeof A.name - 1;
    return proven_cstr_len(A.name) == n && proven_sys_mem_cmp(A.name, name.ptr, n) == 0;
}

/* The area goes with its page: turned away, another file, Edit or the open-file screen. */
static void area_follow(app_state_t *app) {
    if (A.marking && !area_possible(app)) { A.marking = false; area_cursor(app); }
    A.exporting = A.exporting && app->panel.open && app->panel_is_export;
    if (!A.has && !A.making) return;
    rubraview_mat3x2_t m;
    bool export_open = A.exporting;
    if ((!export_open && !area_possible(app)) || !area_place(app, A.page, &m) || !area_name_same(app) ||
        real_w(&app->pages[A.page]) != A.width || real_h(&app->pages[A.page]) != A.height) area_drop(app);
}

void area_toggle(app_state_t *app) {
    area_follow(app);
    if (A.marking) { A.marking = false; area_cursor(app); return; }
    if (!area_possible(app)) { osd_say(app, TU8("an area is marked on a picture or a film")); return; }
    A.marking = true;
    A.box = false;
    area_cursor(app);
    osd_say(app, TU8("drag over the picture to mark an area; Esc leaves"));
}

bool area_marking(void) { return A.marking; }

static bool area_have(app_state_t *app) {
    area_follow(app);
    if (A.has) return true;
    osd_say(app, TU8("mark an area first (Select area)"));
    return false;
}

/* ---- what is done with it ---- */

/* RV-108's frame, cut to the area: the size asked is the frame's, not the page's when it was reduced. */
bool area_frame_part(app_state_t *app, int32_t width, int32_t height, rubraview_crop_rect_t *out) {
    area_follow(app);
    if (!A.has || A.width <= 0 || A.height <= 0) return false;
    *out = rubraview_areasel_scaled(A.rect, A.width, A.height, width, height);
    return out->width > 0 && out->height > 0;
}

static void area_frame(app_state_t *app, int wanted) {
    app->frame_area = true;
    app->frame_wanted = wanted;
    if (app->media) { if (app->media_paused) media_seek_to(app, app->media_position); }
    else show_frame(app, app->animation.current);
}

static bool area_copy(app_state_t *app) {
    if (area_of_frame(app)) { area_frame(app, FRAME_COPY); return true; }
    return picture_copy_part(app, A.page, &A.rect);
}

static void area_save(app_state_t *app) {
    if (area_of_frame(app)) { area_frame(app, FRAME_SAVE); return; }
    A.box = false;
    A.exporting = true;
    app->export_from_edit = false;
    panel_open_export(app);
}

/* Export's button, while it is open for the area. */
bool area_export(app_state_t *app) {
    if (!A.exporting || !A.has) return false;
    A.exporting = false;
    page_write_area(app, A.page, A.rect);
    return true;
}

static const struct { const char *name, *url; } SITES[] = {
    { "Google", "https://images.google.com/" }, { "Bing", "https://www.bing.com/visualsearch" },
    { "TinEye", "https://tineye.com/" },        { "Yandex", "https://yandex.com/images/" },
};
static size_t area_site(app_state_t *app) {
    long k = lround(rubraview_settings_get(&app->settings, PROVEN_LIT("viewer"), PROVEN_LIT("search_site")));
    return k >= 0 && (size_t)k < sizeof SITES / sizeof SITES[0] ? (size_t)k : 0;
}

static void area_search_go(app_state_t *app) {
    A.ask = 0;
    if (!A.has) return;
    app->area_to_web = area_of_frame(app);   /* a frame comes with the next one drawn: the page opens then */
    if (!area_copy(app)) return;
    if (!app->area_to_web) area_web_open(app);
}
void area_web_open(app_state_t *app) {
    app->area_to_web = false;
    if (!rubraview_pal_shell_open_web(SITES[area_site(app)].url)) { osd_say(app, TU8("the page could not be opened")); return; }
    osd_say(app, TU8("the area is on the clipboard: paste it into the search page (Ctrl+V)"));
}

/* ---- the words in it (R462) ---- */

static const struct { const char *tag, *name; } READ_AS[] = {   /* viewer.ocr_language; the names as each language writes its own */
    { "", "" }, { "ko", "한국어" }, { "ja", "日本語" }, { "en", "English" }, { "zh-Hans", "简体中文" }, { "zh-Hant", "繁體中文" },
};
static size_t area_language(app_state_t *app) {
    long k = lround(rubraview_settings_get(&app->settings, PROVEN_LIT("viewer"), PROVEN_LIT("ocr_language")));
    return k >= 0 && (size_t)k < sizeof READ_AS / sizeof READ_AS[0] ? (size_t)k : 0;
}

static DWORD WINAPI area_text_run(LPVOID param) {
    area_text_t *t = (area_text_t *)param;
    t->state = ocr_read_apart(rubraview_mem_view(t->bgra, (size_t)t->width * 4u * (size_t)t->height), t->width, t->height, t->language, &t->stop,
                              &t->text, &t->size, t->used);
    atomic_store(&t->done, 1);
    rubraview_pal_window_wake(t->wake);
    return 0;
}

static void area_text_free(void) {
    if (!A.text) return;
    rubraview_free(A.text->bgra);
    rubraview_free(A.text->text);
    rubraview_free(A.text);
    A.text = NULL;
}

void area_text_begin(app_state_t *app, const uint8_t *bgra, int32_t width, int32_t height, size_t stride) {
    if (A.text) { osd_say(app, TU8("still reading the last area")); return; }
    if (!bgra || width <= 0 || height <= 0) return;
    if ((uint64_t)width * (uint64_t)height > (uint64_t)100000000u) { osd_say(app, TU8("this area is too large to read")); return; }
    area_text_t *t = (area_text_t *)rubraview_alloc_zero(1, sizeof *t);
    if (t) t->bgra = (uint8_t *)rubraview_malloc_product((size_t)width, 4u, (size_t)height);
    if (!t || !t->bgra) { rubraview_free(t); osd_say(app, TU8("the area could not be read")); return; }
    for (int32_t y = 0; y < height; ++y)
        proven_sys_mem_copy(t->bgra + (size_t)y * (size_t)width * 4u, bgra + (size_t)y * stride, (size_t)width * 4u);
    t->width = width;
    t->height = height;
    rubraview_fmt(t->language, sizeof t->language, "{}", PROVEN_ARG(READ_AS[area_language(app)].tag));
    t->wake = app->window;
    A.text = t;
    t->thread = CreateThread(NULL, 0, area_text_run, t, 0, NULL);
    if (!t->thread) { area_text_free(); osd_say(app, TU8("the area could not be read")); return; }
    osd_say(app, TU8("reading the text..."));
}

static void area_read(app_state_t *app) {
    if (A.text) { osd_say(app, TU8("still reading the last area")); return; }
    if (area_of_frame(app)) area_frame(app, FRAME_TEXT);
    else (void)picture_read_part(app, A.page, &A.rect);
}

static void area_text_poll(app_state_t *app, bool leaving) {
    area_text_t *t = A.text;
    if (!t || !t->thread || (!leaving && !atomic_load(&t->done))) return;
    if (leaving) atomic_store(&t->stop, 1);
    WaitForSingleObject(t->thread, INFINITE);
    CloseHandle(t->thread);
    t->thread = NULL;
    if (leaving) { area_text_free(); return; }
    if (t->state == RUBRAVIEW_OCR_OK && rubraview_pal_clipboard_set_text(app->window, rubraview_bytes_view(t->text, (int)t->size))) {
        char start[128], line[256];   /* the words said on one line, as many as fit */
        size_t n = rubraview_utf8_floor(rubraview_bytes_view(t->text, (int)t->size), sizeof start - 1);
        for (size_t i = 0; i < n; ++i) start[i] = t->text[i] == '\n' ? ' ' : t->text[i];
        rubraview_fmt(line, sizeof line, T("text copied ({}): {}{}"), PROVEN_ARG(t->used), PROVEN_ARG(rubraview_bytes_view(start, (int)n)),
                      PROVEN_ARG(n < t->size ? "..." : ""));
        osd_say(app, cstr(line));
    } else if (t->state == RUBRAVIEW_OCR_OK) {
        osd_say(app, TU8("the clipboard could not be written"));
    } else if (t->state == RUBRAVIEW_OCR_NOTHING) {
        char line[160];
        rubraview_fmt(line, sizeof line, T("no text was found in the area (read as {}; Settings > Viewer chooses the language)"), PROVEN_ARG(t->used));
        osd_say(app, cstr(line));
    } else if (t->state == RUBRAVIEW_OCR_NO_LANGUAGE && !A.ask) {
        A.ask = 3;
    } else {
        osd_say(app, TU8("the area could not be read"));
    }
    area_text_free();
}

/* ---- the lossless cut ---- */

static DWORD WINAPI area_cut_run(LPVOID param) {
    area_cut_t *c = (area_cut_t *)param;
    if (c->writing) {
        c->result = rubraview_pal_fs_write_file_atomic(cstr(c->out), c->made) ? CUT_WRITTEN : CUT_UNWRITTEN;
    } else {
        c->result = CUT_UNREAD;
        proven_u8str_view_t bytes = c->mem ? (proven_u8str_view_t){ (const proven_byte_t *)c->mem, c->size } : save_read_whole(cstr(c->source), &c->mem);
        int32_t w = 0, h = 0, mw = 0, mh = 0;
        proven_mem_view_t view = rubraview_mem_view((const uint8_t *)bytes.ptr, bytes.size);
        size_t room = 0;
        if (bytes.size == 0 || PROVEN_CKD_MUL(&room, bytes.size, (size_t)2) || PROVEN_CKD_ADD(&room, room, (size_t)(1u << 20))) {
        } else if (!rubraview_jpegtran_probe(view, &w, &h, &mw, &mh)) {
            c->result = CUT_NOT_JPEG;
        } else {
            int32_t turn = (int32_t)rubraview_exif_read_orientation(view);
            bool over = turn >= 5 && turn <= 8;
            c->result = CUT_REFUSED;
            c->work = rubraview_alloc(room);
            /* the picture marked and the file read now are the same one */
            if (c->work && (over ? h : w) == c->width && (over ? w : h) == c->height) {
                rubraview_crop_rect_t stored = rubraview_areasel_to_blocks(rubraview_areasel_as_stored(c->want, w, h, turn), mw, mh);
                proven_arena_t arena = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t *)c->work, .size = room });
                rubraview_jpegtran_result_t r = rubraview_jpegtran_crop(&arena, view, stored.x, stored.y, stored.width, stored.height);
                size_t left = r.err == RUBRAVIEW_JPEGTRAN_OK
                    ? rubraview_jpeg_forget_previews(rubraview_mem_mut((uint8_t *)(uintptr_t)r.data.ptr, r.data.size)) : 0;
                if (left > 0) {
                    c->made = (proven_u8str_view_t){ r.data.ptr, left };
                    c->got = rubraview_areasel_upright(stored, w, h, turn);
                    c->result = CUT_READY;
                }
            }
        }
    }
    InterlockedExchange(&c->done, 1);
    rubraview_pal_window_wake(c->wake);
    return 0;
}

static void area_cut_free(void) {
    if (!A.cut) return;
    rubraview_free(A.cut->mem);
    rubraview_free(A.cut->work);
    rubraview_free(A.cut);
    A.cut = NULL;
    if (A.ask == 2) A.ask = 0;
}

static bool area_cut_start(app_state_t *app, bool writing) {
    A.cut->writing = writing;
    A.cut->done = 0;
    A.cut->thread = CreateThread(NULL, 0, area_cut_run, A.cut, 0, NULL);
    if (A.cut->thread) return true;
    area_cut_free();
    osd_say(app, TU8("not saved: could not start"));
    return false;
}

static void area_cut_begin(app_state_t *app) {
    if (A.cut) { osd_say(app, TU8("still saving the last copy")); return; }
    if (area_of_frame(app)) { osd_say(app, TU8("only a JPEG picture can be cut without loss")); return; }
    area_cut_t *c = (area_cut_t *)rubraview_alloc_zero(1, sizeof *c);
    if (!c) { osd_say(app, TU8("not saved: not enough memory")); return; }
    c->want = A.rect;
    c->width = A.width;
    c->height = A.height;
    c->wake = app->window;
    A.cut = c;
    proven_u8str_view_t out = area_out_path(app, A.page, PROVEN_LIT("jpg"));
    proven_u8str_view_t path = app->source.pages[A.page].path;
    if (out.size == 0 || out.size >= sizeof c->out || path.size >= sizeof c->source) {
        area_cut_free();
        osd_say(app, TU8("not saved: no free name for the copy"));
        return;
    }
    proven_sys_mem_copy(c->out, out.ptr, out.size);
    if (path.size > 0) proven_sys_mem_copy(c->source, path.ptr, path.size);
    else c->mem = page_read_whole(app, A.page, &c->size);
    if (path.size == 0 && !c->mem) { area_cut_free(); osd_say(app, TU8("not saved: the page could not be read")); return; }
    if (area_cut_start(app, false)) osd_say(app, TU8("cutting..."));
}

/* Each pass; `wait`: the program is leaving, a file being written is finished. */
void area_poll(app_state_t *app, bool wait) {
    area_follow(app);
    area_text_poll(app, wait);
    area_cut_t *c = A.cut;
    if (!c || !c->thread || (!wait && !InterlockedCompareExchange(&c->done, 0, 0))) return;
    WaitForSingleObject(c->thread, INFINITE);
    CloseHandle(c->thread);
    c->thread = NULL;
    if (wait) { area_cut_free(); return; }
    if (c->result == CUT_READY) {
        bool same = c->got.x == c->want.x && c->got.y == c->want.y && c->got.width == c->want.width && c->got.height == c->want.height;
        if (same) { (void)area_cut_start(app, true); return; }
        if (A.has) { A.rect = c->got; A.box = false; }   /* shown before it is written */
        A.ask = 2;
        return;
    }
    if (c->result == CUT_WRITTEN) {
        char line[1200];
        proven_u8str_view_t as = rubraview_path_basename(cstr(c->out));
        int n = rubraview_fmt(line, sizeof line, T("the area is saved: {}"), PROVEN_ARG(rubraview_bytes_view(as.ptr, (int)as.size)));
        if (n > 0) osd_say(app, cstr(line));
    } else {
        osd_say(app, c->result == CUT_NOT_JPEG ? TU8("only a JPEG picture can be cut without loss")
                     : c->result == CUT_UNREAD ? TU8("not saved: the picture could not be read")
                     : c->result == CUT_UNWRITTEN ? TU8("not saved: the file could not be written")
                                                  : TU8("this JPEG cannot be cut without loss: Save writes the area as a new picture"));
    }
    area_cut_free();
}

static void area_ask_answer(app_state_t *app, bool yes) {
    int asked = A.ask;
    A.ask = 0;
    if (asked == 1) { if (yes) area_search_go(app); return; }
    if (asked == 3) {
        if (yes && !rubraview_pal_shell_open_language_settings()) osd_say(app, TU8("the page could not be opened"));
        return;
    }
    if (asked != 2 || !A.cut) return;
    if (yes) (void)area_cut_start(app, true);
    else { if (A.has) A.rect = A.cut->want; area_cut_free(); }
}

/* The area's own actions, and the copy and the save keys while there is one. */
bool area_action(app_state_t *app, proven_u8str_view_t action) {
    if (proven_u8str_view_eq(action, PROVEN_LIT("select_area"))) { area_toggle(app); return true; }
    bool own = proven_u8str_view_starts_with(action, PROVEN_LIT("area_"));
    bool copy = proven_u8str_view_eq(action, PROVEN_LIT("area_copy")), save = proven_u8str_view_eq(action, PROVEN_LIT("area_save"));
    if (!own) {
        area_follow(app);
        if (!A.has || A.exporting) return false;
        copy = proven_u8str_view_eq(action, PROVEN_LIT("copy_frame"));
        save = proven_u8str_view_eq(action, PROVEN_LIT("save_as"));
        if (!copy && !save) return false;
    }
    if (!area_have(app)) return true;
    if (copy) (void)area_copy(app);
    else if (save) area_save(app);
    else if (proven_u8str_view_eq(action, PROVEN_LIT("area_text"))) area_read(app);
    else if (proven_u8str_view_eq(action, PROVEN_LIT("area_cut"))) area_cut_begin(app);
    else if (proven_u8str_view_eq(action, PROVEN_LIT("area_search"))) A.ask = 1;
    else return false;
    return true;
}

static void area_row(app_state_t *app, int row) {
    static const char *const ACTIONS[AREA_DROP] = { "area_copy", "area_text", "area_save", "area_cut", "area_search" };
    if (row == AREA_DROP) area_drop(app);
    else { A.box = false; (void)area_action(app, cstr(ACTIONS[row])); }
}

/* ---- the keyboard and the pointer ---- */

bool area_key(app_state_t *app, rubraview_key_combo_t combo) {
    bool esc = key_is(combo, "Escape");
    if (A.ask) {
        if (esc) area_ask_answer(app, false);
        else if (key_is(combo, "Enter")) area_ask_answer(app, true);
        return true;
    }
    if (!esc || app->panel.open) return false;
    if (A.making) { A.making = false; return true; }
    if (A.marking) { A.marking = false; area_cursor(app); return true; }
    if (A.has) { area_drop(app); return true; }
    return false;
}

static int area_row_at(double x, double y) {
    for (int i = 0; A.box && i < AREA_ROWS; ++i) if (pal_rect_has(A.rows[i], x, y)) return i;
    return -1;
}

/* Over everything of the page's: the question and the box. */
bool area_box_press(app_state_t *app, double x, double y, bool left) {
    if (A.ask) {
        for (int i = 0; left && i < 2; ++i) if (pal_rect_has(A.buttons[i], x, y)) { area_ask_answer(app, i == 0); break; }
        return true;
    }
    if (!A.box || !pal_rect_has(A.frame, x, y)) return false;
    int row = area_row_at(x, y);
    if (left && row >= 0) area_row(app, row);
    return true;
}

/* A press here is the area's before it is the edge buttons'. */
bool area_takes(app_state_t *app, double x, double y) {
    area_follow(app);
    if (A.marking) return true;
    rubraview_mat3x2_t m;
    if (!A.has || A.exporting || !area_place(app, A.page, &m)) return false;
    rubraview_pal_rect_t s = area_on_screen(m, A.rect);
    return rubraview_areasel_hit(s.x, s.y, s.width, s.height, x, y, 11.0 * area_dpi(app)) != RUBRAVIEW_AREA_PART_NONE;
}

/* Under the bars and boxes: a new area, or the one there taken hold of. */
bool area_press(app_state_t *app, double x, double y, bool left) {
    area_follow(app);
    if (!left) {
        if (!A.marking) return false;
        A.marking = false;
        area_cursor(app);
        return true;
    }
    if (A.has && !A.exporting) {
        rubraview_mat3x2_t m;
        double px = 0.0, py = 0.0;
        if (area_place(app, A.page, &m) && area_undo(m, x, y, &px, &py)) {
            rubraview_pal_rect_t s = area_on_screen(m, A.rect);
            rubraview_area_part_t part = rubraview_areasel_hit(s.x, s.y, s.width, s.height, x, y, 11.0 * area_dpi(app));
            if (part != RUBRAVIEW_AREA_PART_NONE && !(A.marking && part == RUBRAVIEW_AREA_PART_INSIDE)) {
                A.held = part;
                A.from = A.rect;
                A.moved = false;
                A.x0 = (int32_t)floor(px);
                A.y0 = (int32_t)floor(py);
                A.down_x = x;
                A.down_y = y;
                return true;
            }
        }
    }
    if (!A.marking) { A.box = false; return false; }
    int32_t ix = 0, iy = 0, page = area_page_at(app, x, y, &ix, &iy);
    if (page < 0) return true;
    proven_u8str_view_t name = page_display_name(app, (size_t)page);
    size_t n = name.size < sizeof A.name - 1 ? name.size : sizeof A.name - 1;
    proven_sys_mem_copy(A.name, name.ptr, n);
    A.name[n] = '\0';
    A.page = page;
    A.width = real_w(&app->pages[page]);
    A.height = real_h(&app->pages[page]);
    A.x0 = ix;
    A.y0 = iy;
    A.down_x = x;
    A.down_y = y;
    A.rect = rubraview_areasel_between(ix, iy, ix, iy, A.width, A.height);
    A.has = A.box = A.moved = false;
    A.making = true;
    return true;
}

/* A grip as it is drawn is one of what is stored when the view is turned: the drag is turned back with it. */
static rubraview_area_part_t area_part_stored(rubraview_mat3x2_t m, rubraview_area_part_t part) {
    if (part < RUBRAVIEW_AREA_PART_TOP_LEFT) return part;
    static const int SIDE[8][2] = { { -1, -1 }, { 0, -1 }, { 1, -1 }, { 1, 0 }, { 1, 1 }, { 0, 1 }, { -1, 1 }, { -1, 0 } };
    const int *s = SIDE[part - RUBRAVIEW_AREA_PART_TOP_LEFT];
    double px = 0.0, py = 0.0;
    m.e = m.f = 0.0;
    if (!area_undo(m, s[0], s[1], &px, &py)) return part;
    double small = 1e-6 * (fabs(px) + fabs(py));
    int sx = px > small ? 1 : px < -small ? -1 : 0, sy = py > small ? 1 : py < -small ? -1 : 0;
    for (int i = 0; i < 8; ++i) if (SIDE[i][0] == sx && SIDE[i][1] == sy) return (rubraview_area_part_t)(RUBRAVIEW_AREA_PART_TOP_LEFT + i);
    return part;
}

bool area_motion(app_state_t *app, double x, double y) {
    if (A.ask) { app->pointer_x = x; app->pointer_y = y; return true; }
    if (!A.making && A.held == RUBRAVIEW_AREA_PART_NONE) {
        if (A.box && pal_rect_has(A.frame, x, y)) { app->pointer_x = x; app->pointer_y = y; return true; }
        return false;
    }
    app->pointer_x = x;
    app->pointer_y = y;
    if (!A.moved && hypot(x - A.down_x, y - A.down_y) < 4.0 * area_dpi(app)) return true;
    A.moved = true;
    A.box = false;
    rubraview_mat3x2_t m;
    double px = 0.0, py = 0.0;
    if (!area_place(app, A.page, &m) || !area_undo(m, x, y, &px, &py)) { area_drop(app); return true; }
    px = fmin(fmax(px, -1e6), 1e6);
    py = fmin(fmax(py, -1e6), 1e6);
    int32_t ix = (int32_t)floor(px), iy = (int32_t)floor(py);
    if (A.making) A.rect = rubraview_areasel_between(A.x0, A.y0, ix, iy, A.width, A.height);
    else A.rect = rubraview_areasel_drag(A.from, area_part_stored(m, A.held), ix - A.x0, iy - A.y0, A.width, A.height);
    return true;
}

bool area_release(app_state_t *app) {
    if (A.ask) return true;
    if (A.making) {
        A.making = false;
        if (!A.moved) return true;   /* a click marks nothing: the next drag does */
        A.has = A.box = true;
        A.marking = false;
        area_cursor(app);
        return true;
    }
    if (A.held == RUBRAVIEW_AREA_PART_NONE) return false;
    A.box = A.moved || !A.box;   /* a click on it shows the box, or puts it away */
    A.held = RUBRAVIEW_AREA_PART_NONE;
    return true;
}

/* ---- drawn ---- */

static void area_draw_ask(app_state_t *app, double win_w, double win_h, double d) {
    rubraview_renderer_t *r = app->renderer;
    char head[200], line[400];
    const char *words[2];
    if (A.ask == 1) {
        const char *site = SITES[area_site(app)].name;
        rubraview_fmt(head, sizeof head, T("Search the web for this area with {}?"), PROVEN_ARG(site));
        rubraview_fmt(line, sizeof line, T("The area goes to the clipboard and {}'s page opens in your browser. What you paste there leaves this computer; Rubraview sends nothing itself."), PROVEN_ARG(site));
        words[0] = T("Copy and open the page  (Enter)");
    } else if (A.ask == 3) {
        size_t k = area_language(app);
        if (k > 0) rubraview_fmt(head, sizeof head, T("Windows cannot read text in {} yet"), PROVEN_ARG(READ_AS[k].name));
        else rubraview_fmt(head, sizeof head, "{}", PROVEN_ARG(T("Windows has no language it can read text in")));
        rubraview_fmt(line, sizeof line, "{}", PROVEN_ARG(T("The text is read by Windows on this computer, in the languages it has the text recognition of. Add the language in Windows' settings with its optional features; it may ask for an administrator and take some minutes.")));
        words[0] = T("Open Windows' language settings  (Enter)");
    } else {
        rubraview_fmt(head, sizeof head, T("The cut will be {} x {}"), PROVEN_ARG((int)A.cut->got.width), PROVEN_ARG((int)A.cut->got.height));
        rubraview_fmt(line, sizeof line, T("A JPEG is cut without loss only at the edges of its blocks, so it takes a little more than was marked ({} x {}). The original stays as it is."),
                      PROVEN_ARG((int)A.cut->want.width), PROVEN_ARG((int)A.cut->want.height));
        words[0] = T("Save the cut  (Enter)");
    }
    words[1] = T("Cancel  (Esc)");
    double w = fmin(620.0 * d, win_w - 16.0 * d), tw = 0.0, th = 40.0 * d;
    (void)rubraview_pal_render_measure_text_wrapped(r, cstr(line), 13.0 * d, w - 32.0 * d, &tw, &th);
    double h = 58.0 * d + th + 70.0 * d;
    rubraview_pal_rect_t box = { (win_w - w) * 0.5, fmax(8.0 * d, win_h - h - 90.0 * d), w, h };   /* low, the area seen over it */
    rubraview_pal_render_fill_rect(r, box, COLOR_BOX_FILL, 4.0 * d);
    rubraview_pal_render_stroke_rect(r, box, COLOR_BOX_BORDER, 1.0, 4.0 * d);
    rubraview_pal_render_draw_text(r, cstr(head), (rubraview_pal_rect_t){ box.x + 16.0 * d, box.y + 10.0 * d, w - 32.0 * d, 32.0 * d }, 16.0 * d, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    rubraview_pal_render_draw_text(r, cstr(line), (rubraview_pal_rect_t){ box.x + 16.0 * d, box.y + 46.0 * d, w - 32.0 * d, th + 6.0 * d }, 13.0 * d, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    double bw = (w - 36.0 * d) / 2.0, by = box.y + h - 56.0 * d;
    for (int i = 0; i < 2; ++i) {
        rubraview_pal_rect_t b = { box.x + 12.0 * d + i * (bw + 12.0 * d), by, bw, 44.0 * d };
        A.buttons[i] = b;
        rubraview_pal_render_fill_rect(r, b, pal_rect_has(b, app->pointer_x, app->pointer_y) ? THEMED(HOVER, 0x50FFFFFFu) : COLOR_BOX_FILL, 3.0 * d);
        rubraview_pal_render_stroke_rect(r, b, COLOR_BOX_BORDER, 1.0, 3.0 * d);
        rubraview_pal_render_draw_text(r, cstr(words[i]), b, 14.0 * d, COLOR_TEXT, RUBRAVIEW_TEXT_CENTER);
    }
}

void draw_area(app_state_t *app, double win_w, double win_h, double d) {
    area_follow(app);
    rubraview_renderer_t *r = app->renderer;
    rubraview_mat3x2_t m;
    if ((A.has || (A.making && A.moved)) && area_place(app, A.page, &m)) {
        rubraview_pal_rect_t s = area_on_screen(m, A.rect);
        rubraview_pal_render_stroke_rect(r, (rubraview_pal_rect_t){ s.x - 1.0, s.y - 1.0, s.width + 2.0, s.height + 2.0 }, THEMED(SHADE, 0xC0000000u), 1.0, 0.0);
        rubraview_pal_render_stroke_rect(r, s, THEMED(ON_PICTURE, 0xFFFFFFFFu), 1.0, 0.0);
        double g = 9.0 * d;
        for (int i = 0; A.has && i < 9; ++i) {
            if (i == 4) continue;
            rubraview_pal_rect_t grip = { s.x + s.width * (i % 3) * 0.5 - g * 0.5, s.y + s.height * (i / 3) * 0.5 - g * 0.5, g, g };
            rubraview_pal_render_fill_rect(r, grip, THEMED(ON_PICTURE, 0xFFFFFFFFu), 0.0);
            rubraview_pal_render_stroke_rect(r, grip, THEMED(PICTURE_GROUND, 0xFF000000u), 1.0, 0.0);
        }
        char size[64];
        double tw = 80.0 * d;
        if (rubraview_fmt(size, sizeof size, "{} x {}", PROVEN_ARG((int)A.rect.width), PROVEN_ARG((int)A.rect.height)) > 0) {
            (void)rubraview_pal_render_measure_text(r, cstr(size), 13.0 * d, &tw);
            rubraview_pal_rect_t label = { fmax(0.0, s.x), s.y - 26.0 * d, tw + 14.0 * d, 20.0 * d };
            if (label.y < content_top(app)) label.y = fmax(content_top(app), s.y) + 6.0 * d;
            rubraview_pal_render_fill_rect(r, label, THEMED(SHADE, 0xC0000000u), 2.0 * d);
            rubraview_pal_render_draw_text(r, cstr(size), label, 13.0 * d, THEMED(ON_PICTURE, 0xFFFFFFFFu), RUBRAVIEW_TEXT_CENTER);
        }
        if (A.has && A.box && !A.ask) {
            static const uint32_t ICONS[AREA_ROWS] = { 0xE8C8, 0xE8D2, 0xE74E, 0xE7A8, 0xE721, 0xE711 };
            const char *words[AREA_ROWS] = { T("Copy the area"), T("Copy its text"), T("Save the area..."), T("Cut the JPEG without loss..."), T("Search the web..."), T("Let the area go") };
            double row = 34.0 * d, w = 0.0;
            for (int i = 0; i < AREA_ROWS; ++i) if (rubraview_pal_render_measure_text(r, cstr(words[i]), 14.0 * d, &tw) && tw > w) w = tw;
            w = fmin(w + 60.0 * d, win_w - 8.0 * d);
            double h = row * AREA_ROWS + 8.0 * d, x = s.x + s.width + 12.0 * d, y = s.y;
            if (x + w > win_w - 4.0 * d) x = s.x - w - 12.0 * d;
            if (x < 4.0 * d) x = fmin(fmax(4.0 * d, s.x + s.width - w - 12.0 * d), win_w - w - 4.0 * d);   /* no room beside it: inside */
            y = fmax(content_top(app) + 4.0 * d, fmin(y, win_h - h - 4.0 * d));
            A.frame = (rubraview_pal_rect_t){ x, y, w, h };
            rubraview_pal_render_fill_rect(r, A.frame, COLOR_BOX_FILL, 5.0 * d);
            rubraview_pal_render_stroke_rect(r, A.frame, COLOR_BOX_BORDER, 1.0, 5.0 * d);
            for (int i = 0; i < AREA_ROWS; ++i) {
                rubraview_pal_rect_t b = { x + 4.0 * d, y + 4.0 * d + i * row, w - 8.0 * d, row };
                A.rows[i] = b;
                if (pal_rect_has(b, app->pointer_x, app->pointer_y)) rubraview_pal_render_fill_rect(r, b, THEMED(HOVER, 0x50FFFFFFu), 3.0 * d);
                (void)rubraview_pal_render_draw_icon(r, ICONS[i], (rubraview_pal_rect_t){ b.x + 4.0 * d, b.y, 28.0 * d, row }, 16.0 * d, COLOR_TEXT);
                rubraview_pal_render_draw_text(r, cstr(words[i]), (rubraview_pal_rect_t){ b.x + 40.0 * d, b.y, b.width - 44.0 * d, row }, 14.0 * d, COLOR_TEXT, RUBRAVIEW_TEXT_LEFT);
            }
        }
    }
    if (A.ask) area_draw_ask(app, win_w, win_h, d);
}
