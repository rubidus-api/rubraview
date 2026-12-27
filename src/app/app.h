/*
 * The program's shared state, types and the functions its files call across (RV-163, D-197).
 * Lines 16-1302 of the old main.c as they were; its file-scope variables are declared here and defined
 * in main.c, its small helpers are static inline.
 */
#ifndef RUBRAVIEW_APP_H
#define RUBRAVIEW_APP_H

#ifdef _WIN32
#define COBJMACROS
#include <windows.h>
#include <wincodec.h>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>
/* --probe-gpu only: the graphics device and Media Foundation's own
   interfaces, asked about directly rather than through a PAL, because
   the question it answers is about this machine, not about the app. */
#include <d3d11_4.h>   /* ID3D11Multithread lives here in mingw-w64 */
#include <dxgi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#endif

#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>
#include <string.h>
#include <math.h>
#include <time.h>

#include "rubraview/xthumb.h"
#include "rubraview/number.h"
#include "rubraview/archive_exts.h"
#include "rubraview/lang.h"
#include "rubraview/subbox.h"
#include "rubraview/aspect.h"
#include "rubraview/detail.h"
#include "rubraview/basket.h"
#include "rubraview/thumb.h"
#include "rubraview/textedit.h"
#include "rubraview/pal/pal_ocr.h"
#include "rubraview/pal/pal_thumbs.h"
#include "rubraview/pal/pal_tiles.h"
#include "rubraview/pal/pal_gpu_resample.h"
#include "rubraview/shellverbs.h"
#include "rubraview/resample_mt.h"
#include "rubraview/core.h"
#include "rubraview/path.h"
#include "rubraview/keymap.h"
#include "rubraview/layout.h"
#include "rubraview/viewport.h"
#include "rubraview/compositor.h"
#include "rubraview/tiles.h"
#include "rubraview/transform.h"
#include "rubraview/slideshow.h"
#include "rubraview/subtitle.h"
#include "rubraview/subwrite.h"
#include "rubraview/encoding.h"
#include "rubraview/glob.h"
#include "rubraview/archive_job.h"
#include "rubraview/ui_scrollbar.h"
#include "rubraview/shellreq.h"
#include "rubraview/arcedit.h"
#include "rubraview/safesave.h"
#include "rubraview/ui_input.h"
#include "rubraview/ui_box.h"
#include "rubraview/ui_menu.h"
#include "rubraview/ui_actions.h"
#include "rubraview/vobsub.h"
#include "rubraview/pgs.h"
#include "rubraview/tags.h"
#include "rubraview/audio_exts.h"
#include "rubraview/music.h"
#include "rubraview/boxes_doc.h"
#include "rubraview/ui_chrome.h"
#include "rubraview/ui_edgenav.h"
#include "rubraview/ui_navbox.h"
#include "rubraview/ui_subwin.h"
#include "rubraview/vgrade.h"
#include "rubraview/ui_ctxmenu.h"
#include "rubraview/ui_chooser.h"
#include "rubraview/action_words.h"
#include "rubraview/ui_slidepop.h"
#include "rubraview/matroska.h"
#include "rubraview/mp4.h"
#include "rubraview/ui_listwin.h"
#include "rubraview/classify.h"
#include "rubraview/fontspec.h"
#include "rubraview/memory.h"
#include "rubraview/ui_eqwin.h"
#include "rubraview/ui_card.h"
#include "rubraview/progress.h"
#include "rubraview/editctl.h"
#include "rubraview/jobwire.h"
#include "rubraview/pal/pal_render.h"
typedef struct editbox_clicks { double at, x, y; int count; } editbox_clicks_t;   /* RV-293 */
/* RV-315: a small window's page (dlgpage.c) */
#define DLGPAGE_BAR 14.0
typedef struct dlgpage {
    double scroll;
    bool   bar;                          /* the last pass needed a bar */
    rubraview_scrollbar_t sb;
    rubraview_scrollbar_hold_t hold;
} dlgpage_t;

typedef struct editbox_view {   /* RV-293 E2: a field as drawn: its box, the size of its words, how far scrolled, from where */
    rubraview_pal_rect_t box;
    double size, scroll, x0;
    bool   secret, dragging;
    editbox_clicks_t clicks;
} editbox_view_t;

/* RV-265: the kinds of question the input card asks, each with its place kept, and the windows it is drawn in. */
enum { CARD_RENAME, CARD_ARCHIVE_PAGE, CARD_PICKER_NAME, CARD_EXTENSIONS, CARD_TARGET, CARD_EXTRACT, CARD_PASSWORD,
       CARD_FIND, CARD_LIST_FILTER, CARD_ADDRESS, CARD_LYRICS, CARD_EXIF, CARD_COPIES, CARD_VALUE, CARD_FAVORITE, CARD_SIZE, CARD_PROGRESS, CARD_VOLUME, CARD_DELAY, CARD_REPEAT, CARD_KINDS };
enum { NUMBER_VOLUME = 1, NUMBER_DELAY };   /* RV-267 */
/* RV-268: who fills the progress card */
enum { PROGRESS_NONE = 0, PROGRESS_ARCHWORK, PROGRESS_ARCEDIT, PROGRESS_UNDO };   /* RV-378: an undo in a job's process */   /* RV-289: a copy's progress is in its own process's window */
typedef struct progress_view {
    int32_t source;              /* PROGRESS_* */
    char title[600];
    char note[300];              /* a line under the title: what Esc does, names waiting */
    uint64_t done, total;        /* bytes, when `bytes` */
    bool bytes;
    uint32_t files_at, files_total;   /* files_total 0: not counted */
    bool stopping, can_stop;
    bool windowed;               /* RV-272: drawn in the extraction's own window, not the main one */
} progress_view_t;
enum { CARD_HOST_NONE = 0, CARD_HOST_MAIN, CARD_HOST_EDIT, CARD_HOST_BATCH, CARD_HOST_NAMES };
#include "rubraview/repeat.h"
#include "rubraview/lyrics.h"
#include "rubraview/lyricbox.h"
#include "rubraview/noticelist.h"
#include "rubraview/readjob.h"
#include "rubraview/theme.h"
#include "rvfb/rvfb.h"
#include "rubraview/filmstrip.h"
#include "rubraview/picker.h"
#include "rubraview/choose.h"
#include "rubraview/favorites.h"
#include "rubraview/fileinfo.h"
#include "rubraview/notices.h"
#include <time.h>
#include "rubraview/playlist.h"
#include "rubraview/stream.h"
#include "rubraview/help.h"
#include "rubraview/default_keymap.h"
#include "rubraview/pagesource.h"
#include "rubraview/precache.h"
#include "rubraview/history.h"
#include "rubraview/batchrun.h"
#include "rubraview/filter.h"
#include "rubraview/edit.h"
#include "rubraview/ui_panel.h"
#include "rubraview/filemanage.h"
#include "rubraview/fhistory.h"
#include "rubraview/heldq.h"
#include "rubraview/log.h"
#include "rubraview/fileop.h"
#include "rubraview/settings.h"
#include "rubraview/settings_doc.h"
#include "rubraview/ui_settings.h"
#include "rubraview/pal/pal_file_dialog.h"
#include "rubraview/pal/pal_process.h"
#include "rubraview/version.h"
#include "rubraview/export.h"
#include "rubraview/keepinfo.h"
#include "rubraview/jpegtran.h"
#include "rubraview/comicinfo.h"
#include "proven/job.h"
#include "rubraview/pal/pal_window.h"
#include "rubraview/pal/pal_render.h"
#include "rubraview/pal/pal_image.h"
#include "rubraview/pal/pal_fs.h"
#include "rubraview/pal/pal_net.h"
#include "rubraview/pal/pal_time.h"
#include "rubraview/pal/pal_media.h"
#include "rubraview/pal/pal_audio.h"
#include "rubraview/mediaclock.h"
#include "rubraview/tonemap.h"
#include "rubraview/plugin.h"
#include "rubraview/plugin_filter.h"
#include "rubraview/pal/pal_plugin.h"
#include "rubraview/pal/pal_media_host.h"
#include "rubraview/pal/pal_shellverbs.h"
#include "rubraview/pal/pal_gmic.h"
#include "rubraview/gmic.h"
#include "rubraview/pal/pal_ffilter.h"
#include "rubraview/pal/pal_filmcache.h"
#include "rubraview/filmcache.h"   /* RV-261: the next film's head */
#include "rubraview/ffilter.h"
#include "rubraview/playback.h"
#include "rubraview/textenc.h"
#include "rubraview/textview.h"
#include "rubraview/effects.h"
#include "rubraview/putqueue.h"

#define IMAGE_FILTER "*.jpg;*.jpeg;*.png;*.apng;*.webp;*.gif;*.bmp;*.tif;*.tiff;*.ico;*.avif;*.jxl;*.qoi"   /* RV-338: .qoi, ours */
/* M5: video and sound files join the folder as pages (sound since slice 2, RV-084). */
#define VIDEO_FILTER "*.mp4;*.m4v;*.mov;*.mkv;*.webm;*.avi;*.wmv;*.asf;*.ts;*.m2ts;*.mts;*.mpg;*.mpeg;*.flv;*.ogv;*.3gp"
#define AUDIO_FILTER RUBRAVIEW_AUDIO_FILTER   /* RV-319: the table in audio_exts.h */
#define MEDIA_FILTER VIDEO_FILTER ";" AUDIO_FILTER
/* Playlists; RV-157: and the lists internet radio comes in (.pls, and Windows Media's .asx, .wax, .wvx). */
#define LIST_FILTER "*.m3u8;*.m3u;*.rvlist;*.pls;*.asx;*.wax;*.wvx"
/* RV-276: books a list takes as rows (rubraview_list_row_kind's, which decides) */
#define LIST_BOOK_FILTER RUBRAVIEW_ARCHIVE_BOOKS ";*.7z.001"   /* R383: the book kinds of archive_exts.h */
/* RFC-0005: text files are pages too (the owner, 2026-10-17: .txt, .log, .nfo, .md). */
#define TEXT_FILTER "*.txt;*.log;*.nfo;*.md"
/* 1.25.0 (owner, 2026-10-20: "텍스트 뷰어를 사용할지 안할지 ... 텍스트 파일을 목록 등에서도 받지 않고 보여주지도 않음"):
   Settings › Text › Show text files; off, the text kinds are left out wherever files are listed or opened. */
extern bool g_text_on;
#define TEXT_KINDS (g_text_on ? ";" TEXT_FILTER : "")
/* `base` with the text kinds after it when they are shown; `buf` holds it. */
static inline proven_u8str_view_t kinds_with_text(char *buf, size_t cap, const char *base) {
    int n = rubraview_fmt(buf, cap, "{}{}", PROVEN_ARG(base), PROVEN_ARG(TEXT_KINDS));
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buf, .size = n > 0 && (size_t)n < cap ? (size_t)n : 0 };
}
/* How far the picture's clock may run on from the last thing the sound
   thread reported, before it waits for the next report. */
#define MEDIA_AUDIO_EXTRAPOLATION 0.2
#define MEDIA_SEEK_STEP 5.0
#define MEDIA_SEEK_FINE 1.0    /* RV-107: Ctrl+Shift + an arrow */
#define MEDIA_SEEK_LONG 30.0   /* the edge buttons' second step, Shift + an arrow (owner, 2026-09-29) */
#define MEDIA_NOTICE_SECONDS 5.0
#define BROWSER_NOTICE_SECONDS 5.0   /* R415.1 (owner, 2026-12-11): a notice's box in the file browser, then the bottom row's i */
/* How far the picture may fall behind the clock before the clock is
   moved to the picture instead: on a machine that cannot decode in
   real time, playing a little slow beats a slideshow of jumps. */
#define MEDIA_RESYNC_SECONDS 0.25
#define PIXEL_GRID_MIN_SCALE 4.0 /* §3.5: the grid appears from 400% zoom */
/* Settings › Viewer › Zoom step (owner, 2026-09-30): 10 % a step unless set. */
extern double g_zoom_step;
/* RV-106 (RFC-0004 §1). */
extern bool g_whole_zoom;
extern int  g_cli_sort;
extern int  g_cli_descending;
extern bool g_cli_subfolders;
extern rubraview_transition_pose_t g_pose;
extern bool g_pose_on;
/* RV-107 (RFC-0004 §2). */
extern uint32_t g_canvas;
extern uint32_t g_subtitle_argb;
extern unsigned g_subtitle_style;
#define ZOOM_STEP g_zoom_step
#define PAN_STEP 60.0
/* Settings › Viewer › Gutter: the gap between two pages, in pixels. */
extern double g_gutter;
#define GUTTER g_gutter
#define KEYMAP_MAX_BYTES (256u * 1024u)
#define FILMSTRIP_THUMB 120.0
#define ARCHIVE_FILTER RUBRAVIEW_ARCHIVE_BOOKS ";*.7z.0??"   /* D-263: a 7z set's volumes (the later ones go to the first); R383 */
/* RV-207: what can be extracted (FultaArc reads these too, though the viewer does not open them as books) */
#define ARCHIVE_FILTER_ALL ARCHIVE_FILTER ";" RUBRAVIEW_ARCHIVE_EXTRACT_ONLY
#define MAX_ARCHIVE_BYTES (2048u * 1024u * 1024u)  /* the whole CBZ, held in memory (§3.8.1) */
#define MAX_PAGE_BYTES (512u * 1024u * 1024u)      /* §10.2's per-page zip-bomb guard */
#define BATCH_WORK_ARENA_BYTES (256u * 1024u * 1024u)  /* §3.11: one file's worth, reset per file */
#define PAGE_CACHE_BUDGET (512u * 1024u * 1024u)   /* §7.4's default budget */
#define ESTIMATED_PAGE_BYTES (12u * 1024u * 1024u)
#define PENDING_DECODE_MAX 32
/* Seconds of redrawing after the last input or animation. Longer than
   every fade the chrome runs (OSD 2.0 + 0.5, box grace 0.5), so none is
   cut off when the loop stops drawing. */
#define IDLE_REDRAW_GRACE 3.0
#define HISTORY_MAX_ENTRIES 512
#define RECENT_KEPT 30          /* D-104: files in recent.ini; the menu shows the newest ten */
#define RECENT_SKIP_DIRS 264   /* the list, as many as wanted, and the eight of before (owner, 2026-10-16) */
#define MENU_MAX_TILES 16   /* 4 x 4; the owner chose a larger grid over splitting File (2026-09-21) */
#define PICKER_HIST 24
#define PICKER_HIST_PATH 1024

/* Metro palette (§3.6.4): flat, high-contrast, no gradients. */
#define COLOR_CANVAS      g_canvas
/* RV-368 (R405.1, D-434): each colour the drawing uses names its role; the built-in Dark draws the number itself,
   another theme its role's colour with the number's alpha (theme.h). */
extern rubraview_theme_t g_theme;
#define THEMED(role, number) rubraview_theme_colour(&g_theme, RUBRAVIEW_ROLE_##role, (number))
#define COLOR_BOX_FILL    THEMED(SURFACE, 0xE01A1A1Au)
#define COLOR_BOX_BORDER  THEMED(HOVER, 0x30FFFFFFu)
#define COLOR_TILE_FILL   THEMED(SURFACE_RAISED, 0xE0242424u)
#define COLOR_GROUP_FILL   THEMED(GROUP, 0xE0303A4Au)   /* a toolbox group's ground (owner, 2026-10-15) */
#define COLOR_GROUP_BORDER THEMED(GROUP_BORDER, 0xA08A9BB8u)
#define COLOR_TEXT        THEMED(TEXT, 0xFFF0F0F0u)
#define COLOR_BAR_FILL    THEMED(SURFACE_SUNKEN, 0xE1141414u)
#define COLOR_CLOSE_HOVER THEMED(DANGER, 0xFFE81123u)
/* The choice in use among several (a layout, a fit): Settings › Display ›
   Accent colour (owner, 2026-09-30), crimson as the icon unless chosen. */
extern uint32_t g_accent;
#define COLOR_TILE_CURRENT g_accent

/* Settings › Display › Touch tile size (owner, 2026-09-30): 48, 64 or 96
   pixels a menu tile; the anchors and the toolbox's buttons grow with it. */
extern double g_tile_base;
/* RV-178 (owner, 2026-10-26): Settings › Display › Floating Icon Group size, the wheel over R: F, T, P and R themselves */
extern double g_widget_scale;
static inline rubraview_tile_metrics_t tile_metrics(double dpi_scale) {
    rubraview_tile_metrics_t m = rubraview_tile_metrics_default(dpi_scale);
    double k = g_tile_base / 64.0;
    m.tile_size *= k;
    m.anchor_size *= k * g_widget_scale;
    m.button_size *= k;
    return m;
}



/* The boxes' tiles and menu tree come from their document (RFC-0002,
   D-15): src/core/default_boxes_doc.c. */

/* PROVEN_LIT() only works on string literals; this is its runtime counterpart. */
static inline proven_u8str_view_t cstr(const char *s) {
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)s, .size = proven_cstr_len(s) };
}

/* D-99: how long one viewer waits for another to finish with a state file
   before writing anyway — the files are exchanged whole, so the worst is
   one change lost, never a broken file. */
#define CONFIG_LOCK_MS 2000u

/* RV-400: the Toolbar's name as it was drawn last, and what of it is selected (byte offsets in `shown`). */
typedef struct strip_sel {
    bool   on, dragging, detached;
    size_t a, b;
    double pressed_at;
    rubraview_rect_t rect;
    double size;
    char   shown[1024];
    size_t shown_len;
} strip_sel_t;

typedef struct app_page {
    rubraview_texture_t *texture;
    int32_t width, height;             /* the texture's */
    int32_t full_width, full_height;   /* the picture's, when the texture is reduced */
    bool reduced;                      /* too large for the device: held smaller (the fall-back) */
    uint32_t frame_count;              /* RV-393: frame count known from the single decode */
    bool preview;                      /* RV-393: quick-preview bitmap waiting for full-res upgrade */
    bool preview_upgrading;            /* RV-393: full-res upgrade already submitted */
    double drawn_scale;                /* RV-398: pixels on screen for one of the texture's when last drawn; 0: not drawn */
    bool upgrade_failed;               /* RV-395: the full picture could not be had; the preview stays, not asked again */
    bool meta_known;                   /* RV-393: frame_count & animated already determined */
    bool loaded;
    bool failed;
    bool failure_said;                 /* RV-110: why it is empty was said once */
    bool animated;                     /* D-98: a picture that moves, found when it was read */
    bool skipped;                      /* D-98: left out of the layout now (rebuild_layout) */
    /* 1.25.0 (owner, 2026-10-20: "Shift+B의 펼침면 설정이 자꾸 풀림"): the shape it had when last read, kept when its
       texture goes, so a wide page put out of memory is not laid out as a narrow one and paired */
    int32_t seen_w, seen_h;
} app_page_t;

/* A page's texture let go; its shape remembered. */
static inline void page_forget(app_page_t *page) {
    int32_t w = page->seen_w, h = page->seen_h;
    *page = (app_page_t){0};
    page->seen_w = w;
    page->seen_h = h;
}

/* The size a page is laid out, zoomed and cropped at: the picture's own,
   even when its texture had to be reduced — so actual size, the crop and
   the status line all speak of the real picture. */
static inline void page_picture_size(const app_page_t *page, int32_t *out_w, int32_t *out_h);
static inline int32_t picture_w(const app_page_t *page) { int32_t w = 0, h = 0; page_picture_size(page, &w, &h); return w; }
static inline int32_t picture_h(const app_page_t *page) { int32_t w = 0, h = 0; page_picture_size(page, &w, &h); return h; }

/* The file's own pixels: what editing, saving and the information speak of. */
static inline void page_real_size(const app_page_t *page, int32_t *out_w, int32_t *out_h) {
    bool full = page->reduced && page->full_width > 0 && page->full_height > 0;
    *out_w = full ? page->full_width : page->width;
    *out_h = full ? page->full_height : page->height;
}
static inline int32_t real_w(const app_page_t *page) { int32_t w = 0, h = 0; page_real_size(page, &w, &h); return w; }
static inline int32_t real_h(const app_page_t *page) { int32_t w = 0, h = 0; page_real_size(page, &w, &h); return h; }

/* D-94: the shape chosen to look at pictures in (0: their own), and
   whether they are shown turned a quarter — set by aspect_refresh. The
   layout size is the real one stretched to it; the texture is drawn to
   the layout size by page_texture_prescale, as a reduced one already was. */
extern double g_view_ratio;
extern bool g_view_turned;

static inline void page_picture_size(const app_page_t *page, int32_t *out_w, int32_t *out_h) {
    int32_t w = 0, h = 0;
    page_real_size(page, &w, &h);
    rubraview_aspect_apply(g_view_ratio, g_view_turned, w, h, out_w, out_h);
}

/* Texture pixels to picture pixels: identity unless the page is reduced. */
static inline rubraview_mat3x2_t page_texture_prescale(const app_page_t *page) {
    int32_t w = 0, h = 0;
    page_picture_size(page, &w, &h);
    if (page->width <= 0 || page->height <= 0) return rubraview_mat3x2_scale(1.0, 1.0);
    return rubraview_mat3x2_scale((double)w / (double)page->width, (double)h / (double)page->height);
}

/* A page far inside a streamed 7z block, read on a thread of its own
   (owner, 2026-09-29, plan far-jump-off-main). The thread holds the
   source's lock while it reads; the main thread cancels it before it
   reads anything itself, and never waits long. */
typedef struct page_job {
    rubraview_page_source_t *source;
    SRWLOCK *lock;
    size_t index;
    void *mem;                  /* the page's own memory, handed over */
    rubraview_page_bytes_t bytes;
    HANDLE thread;
    rubraview_window_t *wake;
    volatile LONG done;
} page_job_t;

/* R467.1: an archive page's bytes for its tiles or its thumbnail, read on a thread (pagefetch.c) */
typedef struct page_fetch page_fetch_t;
typedef enum { PAGE_FETCH_TILES_A, PAGE_FETCH_TILES_B, PAGE_FETCH_PICKER, PAGE_FETCH_STRIP, PAGE_FETCH_COUNT } page_fetch_who_t;
typedef enum { PAGE_FETCH_NOT, PAGE_FETCH_LATER, PAGE_FETCH_BEGUN } page_fetch_answer_t;   /* cannot be read so; not yet; on its way */

/* R467.2: what a printer is asked (printask.c), each with all that is above it */
typedef struct print_ask print_ask_t;
typedef enum { PRINT_ASK_NONE, PRINT_ASK_SHEET, PRINT_ASK_PAPERS, PRINT_ASK_DEVICES } print_ask_kind_t;

#define PAGE_JOB_MIN_COST (32u * 1024u * 1024u)   /* bytes to decode first before a page goes to the thread */

/* D-88: an archive written again with one page deleted, renamed, replaced
   or added, on a thread of its own; the main thread then puts the new file
   in the old one's place and opens it. */
typedef struct arc_job {
    rubraview_arcedit_job_t job;
    char archive[2048];      /* the set's first volume: what is read, and what an in-place edit replaces */
    char opened[2048];       /* the path the viewer opened (a later volume, for a set opened by one) */
    char out[2048];
    char name[512];
    char land[1024];         /* the page to be on afterwards, by its name; empty: by its number */
    size_t page;
    uint8_t *data;
    bool convert;
    rubraview_window_t *wake;
    HANDLE thread;
    volatile LONG done;
    int result;
} arc_job_t;

/* What is asked before an archive is written again. */
typedef enum { ARC_ASK_NONE = 0, ARC_ASK_DELETE, ARC_ASK_FORMAT } arc_ask_t;

typedef struct save_job {
    /* D-88: the page of an archive, edited: the copy is made between two
       temporary files and then put into the archive. */
    bool into_archive;
    rubraview_arcedit_op_t arc_op;
    size_t arc_entry;
    char arc_path[1024];
    char arc_name[512];
    char source[2048], out[2048];
    rubraview_edit_session_t edit;
    rubraview_edit_steps_t steps;   /* the owner's edit: the steps in force, applied in order */
    bool over_original;             /* written beside it, then put in its place (the old one to the Recycle Bin) */
    bool apply_edit;
    rubraview_export_options_t options;
    rubraview_export_format_t source_format;
    int route;
    int32_t width, height;
    rubraview_window_t *wake;
    HANDLE thread;
    volatile LONG done;
    int result;
    const char *why;   /* RV-139: SAVE_UNWRITABLE, when the writer said why (an N_ literal) */
    bool source_temp;  /* RV-334: `source` is an archive page put there for this, removed after */
    char taken[512];   /* RV-266: the copy's name that was already there ("" when it was free) */
} save_job_t;

/* The owner (2026-10-18): Edit's steps onto every picture of the list, each
   written as a copy beside it, named with a prefix or a suffix. */
typedef struct apply_all_job {
    char **paths;
    size_t count;
    rubraview_edit_steps_t steps;
    char prefix[64], suffix[64];
    bool over;   /* RV-137: written over each original (the old one to the Recycle Bin), not beside it */
    rubraview_export_options_t options;
    rubraview_window_t *wake;
    HANDLE thread;
    volatile LONG done, failed, finished, cancel;
    char **said;            /* RV-395 (R439.5): of each original not replaced, or whose old file stayed: what is where (the worker's until it ends) */
    size_t said_count;
} apply_all_job_t;

/* 1.24.0 (owner, 2026-10-19): the list a one-of-many choice opens, in the window where it was pressed. */
enum { CHOOSE_TILE = 1, CHOOSE_PANEL, CHOOSE_SETTING, CHOOSE_SORT, CHOOSE_LISTEXT, CHOOSE_LISTSORT, CHOOSE_SHAPE,
       CHOOSE_PICKEXT /* RV-204 */, CHOOSE_PICKER_SELECT /* RV-317 */, CHOOSE_PICKER_VIEW /* RV-317 */,
       CHOOSE_BASKET /* RV-227 */, CHOOSE_BASKET_FILES /* D-286 */, CHOOSE_DROP /* RV-286 */, CHOOSE_EDITMENU /* RV-293 */,
       CHOOSE_LYRICS /* RV-323 */, CHOOSE_WALLPAPER /* RV-332 */ };
enum { SHAPE_FOR_PICKER = 1, SHAPE_FOR_LIST };   /* RV-192 */
/* RV-202: what a reading of sizes and lengths is for: the shape's choice, the list sorted by length, the open-file
   screen sorted by length or by resolution */
enum { FACTS_THEN_SHAPE = 0, FACTS_THEN_LIST_SORT, FACTS_THEN_PICKER_SORT,
       FACTS_THEN_AHEAD /* RV-210: read ahead, for nothing asked yet: every picture, film and song */ };
enum { CHOOSE_IN_MAIN = 0, CHOOSE_IN_SETTINGS, CHOOSE_IN_EDIT, CHOOSE_IN_FILES, CHOOSE_IN_BATCH, CHOOSE_IN_NAMES, CHOOSE_IN_KEYS };   /* RV-194: the last two */
#define CHOOSE_MAX 48
typedef struct chooser {
    bool    open;
    int     kind, where;
    char    action[40];                    /* a tile's action */
    int32_t panel, row;                    /* a panel's (1 the panel, 2 the selection's) row */
    const rubraview_setting_def_t *def;    /* a setting */
    size_t  count;
    int32_t current, focus;
    char    title[96];
    char    words[CHOOSE_MAX][96];
    double  values[CHOOSE_MAX];            /* what each sets, where a number does */
    rubraview_chooser_layout_t layout;
} chooser_t;

/* RV-170 (owner, 2026-10-25): the lists whose scroll bar moves them, each in its own window. RV-172 (owner,
   2026-10-26): the panels too — Edit's (a bar to each of its columns), its selection box and its list of edits,
   Export, Print, Batch, the steps, Classify — and the text page. */
enum { RVSB_NONE = 0, RVSB_LIST, RVSB_RECENT, RVSB_FAVS, RVSB_FAVPOP_LEFT, RVSB_FAVPOP_RIGHT, RVSB_PICKER, RVSB_PICKER_H, RVSB_CHOOSER, RVSB_FILES, RVSB_SUBS, RVSB_SETTINGS, RVSB_KEYS, RVSB_FONTPICK, RVSB_INFO, RVSB_HELP,
       RVSB_TEXT, RVSB_CHANGES, RVSB_SEL, RVSB_STEPS, RVSB_CLASSIFY, RVSB_LOG,
       RVSB_PANEL, RVSB_PANEL_END = RVSB_PANEL + RUBRAVIEW_PANEL_MAX_COLUMNS, RVSB_COUNT = RVSB_PANEL_END };

/* RV-391 3a (R433, D-441): a window laid out by the settings view — Settings, and the keys window — with its own
   picture, layout, tips, typing box and copyable text; `app->sw` is the one being worked on (its pump, its drawing,
   what it opened). */
typedef struct settings_win {
    bool                   keys;              /* R433: the keys window (the Keys page alone), not Settings */
    bool                   spath_active;
    bool                   spath_number;      /* 1.24.0: the box takes a number for a slider's setting */
    double                 px, py;   /* 1.25.0: the pointer over the settings window */
    rubraview_pal_rect_t   spath_btn[3];      /* inline right-side buttons (Browse, ✓, ✕) as last drawn */
    int32_t                spath_btn_kind[3];
    int32_t                spath_btn_n;
    rubraview_card_t       spath_card;        /* movable & resizable inline container inside window */
    editbox_view_t         spath_view;
    bool                   spath_blink_on;
    rubraview_editctl_t    spath_ec;      /* RV-293: the settings window's typing box, its undo */
    char                   spath_buffer[1024];
    char                   spath_composing[64];
    size_t                 spath_composing_length;
    proven_u8str_view_t                spath_section, spath_key;
    uint8_t                            spath_kind;   /* RV-311: rubraview_text_kind_t of what is typed */
    proven_u8str_view_t                spath_before; /* RV-311: a search's value when the box opened, for Esc */
    int32_t                spath_list_index;   /* a folder of a list (`recent.skip_dirs`) being typed, or -1 */
    int32_t                spath_list;         /* which of FOLDER_LISTS that list is */
    bool                     open;
    int32_t                  last_setting;   /* the def the settings' focus was last on, -1 none */
    rubraview_window_t        *window;
    rubraview_renderer_t      *renderer;
    rubraview_settings_view_t  view;
    double                     font, cell_w, cell_h;
    double                     content_top;
    int32_t                    page_scroll;
    rubraview_pal_rect_t       btn[RUBRAVIEW_BUTTON_COUNT];
    int32_t                    tip_row;   /* the keys table's row the pointer rests on; -1 (owner, 2026-10-14) */
    int32_t                    tip_key;   /* RV-383: on the keyboard, the key (x8+7) or circle (x8+kind) the pointer rests on; -1 */
    double                     tip_since, tip_x, tip_y;
    bool                       tip_shown;
    int32_t                    tip_help;  /* the def whose name the pointer rests on, for its help; -1 */
    bool                       dirty;       /* its picture is out of date */
    double                     info_seconds; /* when `info` lines were last redrawn */
    int32_t                    frame[4];     /* x, y, width, height in screen pixels */
    bool                       mouse_down;
    char                       grid_text[96][400];
    uint16_t                   grid_len[96];
    rubraview_grid_selection_t sel;
    bool                       selecting;
    char                       message[512]; /* the last action's result, under the page (RV-341: a path and a question in Korean) */
} settings_win_t;

typedef struct app_state {
    proven_arena_t *arena;    /* RFC-0006: &mem->persist.arena, the region of what lasts */
    rubraview_mem_t *mem;
    /* RFC-0006: a window that opens and closes is made, with its renderer, in a block of the
       windows pool, given back when it closes. */
    struct window_block { void *block; proven_arena_t arena; } mini_block, toolbox_block, info_block, help_block, files_block, fontpick_block, subs_block, edit_block,
                                                               batch_block, names_block, log_block, clash_block, xw_block, props_block, dup_block;
    rubraview_window_t *window;
    rubraview_renderer_t *renderer;
    rubraview_keymap_t keymap;
    /* §3.22.2 / D-14: keymap.ini sits with settings.ini; what it held when
       the settings window opened is what Revert goes back to. */
    rubraview_keymap_t keymap_saved;
    /* R433.3: keymap.ini says `use = false`: the built-in keys are in force (`keymap`), the file's are kept here, and
       that is what is written; no key is changed until it is used again. */
    bool               keymap_off;
    rubraview_keymap_t keymap_file;
    proven_u8str_view_t            keymap_path;
    int32_t            key_capture;       /* a Keys row waiting for its new key (1..), or 0 */

    /* Pages come from a folder or a CBZ through the same source (§3.8.1). */
    rubraview_page_source_t source;
    proven_u8str_view_t                 source_dir;   /* the directory the source lives in */
    proven_u8str_view_t                 archive_bytes;/* the archive's bytes (its mapping), empty for a folder */
    rubraview_fs_mapping_t  archive_map;  /* the archive, mapped read-only (owner, 2026-09-28: comics of several GB) */
    app_page_t *pages;

    /* M4 */
    proven_job_sys_t       *jobs;
    rubraview_lru_cache_t   page_cache;
    rubraview_precache_t    precache;
    /* Pages the ring asked for, decoded one per loop pass on this thread:
       WIC, Direct2D and the arena all belong to the main thread. */
    size_t                  pending_decode[PENDING_DECODE_MAX];
    size_t                  pending_decode_count;
    int32_t                 decode_direction;      /* RV-393: +1 forward, -1 backward */
    double                  nav_last_at;           /* RV-393: last page turn / open / seek timestamp */
    bool                    source_folder_pending; /* RV-393: 1-page open awaiting sibling listing */
    bool                    source_folder_failed;  /* RV-393/M2: background listing failed; retryable */
    char                    source_folder_retry_keep[2048];
    size_t                  source_folder_retry_keep_len;
    int32_t                 pending_turn_delta;    /* RV-393: queued +1/-1 while folder listing runs */
    void                   *folder_list_job;       /* RV-393: background sibling folder listing */
    char                    recent_pending_path[2048]; /* RV-393: deferred recent.ini write */
    size_t                  recent_pending_len;
    double                  recent_pending_at;
    int32_t                 subtitle_wait;         /* RV-404: the track inside the film being read, counted from 1; 0 none */
    double                  subtitle_wait_next;    /* when it is asked about again */
    void                   *subtitle_job;          /* RV-393: async remote subtitle discovery */
    rubraview_history_t     history;
    proven_u8str_view_t                 history_path;
    rubraview_recent_t      recent;         /* D-104: File > Recent, kept in recent.ini */
    proven_u8str_view_t                 recent_path;
    rubraview_config_mode_t config_mode;
    rubraview_page_info_t  *comic_page_flags; /* §3.8.5 cover marks, applied on every relayout */

    /* §3.20: the animation or sub-page set belonging to the page on
       screen. Only one page animates at a time — the one being read. */
    rubraview_animation_t  animation;
    rubraview_frame_t     *anim_frames;
    int32_t                anim_page;    /* which page these frames describe; -1 for none */
    bool                   anim_active;
    /* D-82: an animated GIF or WebP is kept open and laid together frame
       by frame; a short one keeps every picture it has shown. */
    rubraview_anim_reader_t *anim_reader;
    rubraview_frame_canvas_t anim_canvas;
    uint8_t               *anim_buffers;  /* the canvas's three, in one piece */
    uint8_t              **anim_cache;    /* the picture as it stood after a frame, or NULL; `animation.frame_count` of them */
    size_t                 anim_keep_stride;  /* D-84: how far apart kept pictures lie; 1 keeps every frame */
    uint64_t               anim_kept_bytes;
    rubraview_texture_t   *anim_texture;  /* the page's texture while it is one this made */

    /* M5: the video on the current page, when it is one (D-8, D-9). */
    rubraview_media_t      *media;
    rubraview_media_info_t  media_info;
    rubraview_hdr_display_t media_hdr_screen;  /* RV-153: the screen as it was when the film opened */
    const char             *hdr_output_why;    /* the window could not go out as HDR (an N_ literal) */
    bool                    hdr_output_refused;/* ...so films open for SDR until the screen changes */
    double                  hdr_screen_check;  /* seconds since the screen was last looked at */
    int32_t                 media_no_ffmpeg_page;   /* RV-176: page + 1 whose FFmpeg stopped: Windows' decoder only; 0 none */
    int32_t                 media_hdr_handed;  /* RV-150: 1 Windows' decoder found it HDR and FFmpeg took it, to tone map it;
                                                  RV-152: 2 Windows named nothing (VP9, AV1) and FFmpeg found it HDR */
    rubraview_media_clock_t media_clock;
    int32_t                media_page;        /* -1 when no video is open */
    bool                   media_paused;
    bool                   media_has_frame;   /* false until the first picture after opening or seeking */
    bool                   media_new_picture; /* a picture went up since the last redraw */
    bool                   media_skip_pending;/* D-9: a file nothing could open; move past it */
    double                 media_position;    /* pts of the picture on screen; the clock where there is none for now */
    double                 media_shown_pts;   /* the picture on screen: its time and length */
    double                 media_shown_duration;
    bool                   media_sought;      /* the picture awaited is a seek's, not the film's first */
    /* RV-402: how a film started, for the media log: until when it is watched (0: not), the latest picture, the dropped */
    double   media_start_until, media_start_late;
    int32_t  media_start_dropped, media_start_shown;
    /* RV-402 (R452): the sound of a film just opened or sought waits for its picture; since when, and when that came */
    bool     media_hold;
    double   media_hold_since, media_hold_shown;
    bool     media_end_waits;   /* the film ended before its folder's list was in: gone on from when it is */
    bool                   subtitle_user_chose; /* RV-393/M3: late auto subtitle never overrides manual pick/off */
    rubraview_seek_coalescer_t seek_coalescer;  /* RV-393/M3: coalesce rapid arrows & settle to exact */
    double                 media_seek_started_at;
    bool                   media_seek_preview_logged;
    bool                   toolbox_seek_drag;
    bool                   toolbox_win_seek_drag;
    int64_t                media_title_tenth; /* the tenth of a second the title last showed */
    rubraview_clock_master_t media_master;    /* §5.3: the sound when it is heard, else the wall clock */
    rubraview_decoder_mode_t media_decoder;   /* §3.22 [video] decoder (D-9, D-391) */

    /* §3.6: an anchor is a button and a handle at once; which one a press
       turns out to be is known only when it is released. */
    rubraview_box_t       *box_drag;          /* the box a press landed on, NULL when none */
    double                 box_grab_dx, box_grab_dy;   /* where inside the anchor it was grabbed */
    /* Where the two boxes are, as shares of the window ([0] the toolbox, [1] the menu box; x, y),
       and where that last put them: an anchor found elsewhere was moved by hand. */
    double                 box_share[2][2], box_put[2][2];
    bool                   box_share_known[2];
    double                 widget_wheel_until;  /* RV-236: sized by the wheel over F, kept under the pointer until then */
    double                 box_press_x, box_press_y;
    bool                   box_drag_moved;
    bool                   nav_drag;          /* 1.25.0: a press on T: dragged, it turns files (up/down) or folders (sideways) */
    int32_t                nav_done_x, nav_done_y;   /* the steps it has taken */
    rubraview_box_t       *box_sizing;        /* a box whose grip is being dragged (owner, 2026-09-29) */
    rubraview_titlebar_button_t titlebar_held;  /* the caption or Resize pressed, until the pointer moves or lets go */
    double                 titlebar_held_x, titlebar_held_y;
    rubraview_titlebar_button_t titlebar_armed;     /* RV-257: X, _, [] or full screen pressed, carried out on its release */
    /* The playlist window (owner, 2026-09-29): what is open, floating over the picture. */
    rubraview_listwin_t    listwin;
    /* The owner (2026-10-17): the recent files in a list window of their own */
    rubraview_listwin_t    recentwin;
    rubraview_listwin_t    favwin;                 /* 1.24.0: the favourites, files and folders */
    uint8_t                fav_kind[RUBRAVIEW_FAVORITES_MAX];   /* 0 gone, 1 folder, 2 file */
    bool                   fav_checked[RUBRAVIEW_FAVORITES_MAX];
    size_t                 fav_checked_n;
    size_t                 fav_focus, fav_anchor, fav_span_end;
    struct recent_row { proven_u8str_view_t path; int64_t opened; uint64_t size; bool there; bool checked; bool remote; } recent_rows[RECENT_KEPT];
    size_t                 recent_row_count;
    size_t                 recent_focus, recent_anchor, recent_span_end;
    int32_t                listwin_shown_page;   /* the page it last scrolled to, to follow a new one */
    int32_t                listwin_focus;        /* R424: row focused by keys/clicks in floating playlist; -1: none */
    /* D-111: the list changed from its window. */
    bool                  *list_checked;         /* one a page: its row is checked */
    size_t                 list_checked_count;
    size_t                 list_anchor, list_span_end;
    bool                   list_row_pressed, list_row_dragging;   /* a row's name held; moved, the row is being carried */
    bool                   list_held_in_files;  /* RV-117: that row is the file window's (F3), not the floating list's */
    size_t                 list_ctx_row;        /* RV-117: the row a right click opened its list for */
    size_t                 list_press_row, list_drop_at;
    double                 list_press_y;
    /* 1.25.0 (owner, 2026-10-20): the rows shown — those whose names hold the filter, of the
       extensions not let go (.ext) — and how the list was last sorted. `list_map[row]` is a page. */
    char                   list_filter[128];
    bool                   list_filter_in_files;   /* the file window's filter being typed (its own keys) */
    char                   list_ext_off[32][16];   /* ".jpg": extensions not shown */
    char                   list_ext_seen[48][16];  /* the .ext list's rows, as last opened */
    char                   picker_ext_seen[48][16];  /* RV-204: the open-file screen's .ext rows, as last opened */
    size_t                 list_ext_off_n;
    size_t                *list_map, list_map_n, list_map_cap;
    const void            *list_map_pages;
    size_t                 list_map_count;
    uint32_t               list_map_gen, list_view_gen;
    int                    list_sort_key;          /* 0 none, 1 name, 2 extension, 3 size, 4 modified, 5 created */
    bool                   list_sort_desc;
    int32_t                list_tip_page;          /* 1.25.0: the row the pointer rests on, for its thumbnail; -1 */
    rubraview_eqwin_t      eqwin;                /* the equaliser's ten sliders (owner, 2026-10-01) */
    /* The `.cue` sheets in the folder of the song playing, listed once a
       folder: a listing each track grew the working arena, which is never
       given back. */
    char                   cue_scan_dir[1024];
    size_t                 cue_scan_dir_len;
    proven_u8str_view_t               *cue_scan_paths;
    size_t                 cue_scan_count;
    rubraview_gonelist_t   set_gone;             /* R445.2: files of this list deleted or moved, and their rows: an undo puts them back */
    bool                   list_is_set;          /* the pages are a playlist or picked files, not a folder or a book */
    /* RV-276 (D-341): a book (a comic, an archive) that is a row of the list, read in the row's place */
    rubraview_fs_entry_t  *book_list;            /* the list's rows while one of its books is open or opening; NULL: none */
    size_t                 book_list_n;
    size_t                 book_row;             /* the book's row in them */
    bool                   book_active;          /* the book open is that row's: past its ends the list goes on */
    bool                   book_list_pages;      /* RV-276: while book_active, true shows this book's pages in list windows */
    bool                   book_wanted;          /* that row's book being opened (its password may be asked) */
    bool                   book_back;            /* reached going back: it opens at its last page */
    bool                   book_restoring;       /* the list opened again, leaving a book */
    bool                   book_settle;          /* a turn landed: is it on a book's row? (looked at once a pass) */
    bool                   book_settle_back;
    size_t                 book_hold;            /* a row (+1) not entered again until another page is turned to; 0: none */
    bool                   book_ask;             /* an archive's row reached: read it as a book, or skip it? */
    int32_t                book_ask_page;
    bool                   book_ask_back;
    rubraview_pal_rect_t   book_ask_btn[4];
    /* RV-277: the navigator in the middle of the window */
    bool                   navbox_shown;
    rubraview_navbox_t     navbox;
    double                 navbox_near_at;       /* the pointer last in the box or the middle */
    double                 navbox_opened_at;     /* RV-285: when a click opened it */
    bool                   navbox_hint;          /* RV-285: the middle's see-through hint shows */
    bool                   navbox_vol_drag;      /* R358: its volume bar held */
    bool                   navbox_seek_drag;     /* RV-393/M3: its seek bar held */
    int32_t                folder_opened_kind;   /* RV-168/169: the kind of the file the folder came with (1 pictures, 2 films, 3 music; 0 a folder) */
    /* D-86: what Explorer's menu asked, gathered until the selection is whole. */
    rubraview_shellreq_collector_t shell_requests;
    proven_u8str_view_t               *batch_list;           /* "Convert..." on chosen files: the batch panel runs on these */
    size_t                 batch_list_count;
    /* What plays after a film or a song ends (owner, 2026-09-29): the page
       decided for `follow_for` in `follow_mode`, and the shuffle's flags. */
    int32_t                follow_page, follow_for;
    int32_t                follow_mode;
    size_t                 follow_count;
    rubraview_shuffle_t    shuffle;
    uint8_t               *shuffle_flags;
    size_t                 shuffle_flags_count;
    /* RV-288: the pages shown in the shuffle, Back and Forward over them; the page last noted; a page taken out of
       the list by the viewer (pages_follow), for the flags and the history to follow, else -1 */
    rubraview_shuffle_history_t shuffle_hist;
    int32_t               *shuffle_hist_slots;
    int32_t                shuffle_seen, shuffle_removed, shuffle_picked;   /* picked: the page a film's end picked anew, pushed when reached */
    bool                   media_ended;       /* reached the end; Space plays it again from the start */
    double                 media_progress_pos, media_progress_at;   /* 1.25.2: the last picture's time plus the sound heard, and when it last changed */
    double                 sound_dry_since;   /* when the sound device last ran empty; 0 while it plays */
    double                 media_speed;       /* D-15: 0.25–4.0, kept across files for the session */
    double                 media_resample;    /* D-271: the film matched to the screen (1 when not); played at speed × this */
    double                 media_refresh_hz;  /* the refresh it was matched to */
    /* D-272 (RV-215 step 4, mpv's interpolation): with Blend frames on, the frame before the one shown, drawn under it
       at media_blend_weight (the share of the refresh that is still the earlier frame's) for the refresh it was chosen
       for; media_blend_at is that refresh's film time, so the next refresh shows the new frame alone. */
    rubraview_texture_t   *media_prev_texture;
    double                 media_blend_weight;
    double                 media_blend_at;
    /* RV-270 (D-330): the film's adjustment (filmadjust.c): its values, what the card's passes take, the frame as
       decoded (graded into the page's texture), the upscaled picture and the size on screen it was made for. */
    rubraview_vgrade_t     film_adjust;
    rubraview_vgrade_prepared_t film_adjust_prep;
    bool                   film_adjust_film;      /* a pass at the film's size does something */
    bool                   film_grade_refused, film_up_refused;   /* said once; not tried again for this film (D-332) */
    rubraview_texture_t   *media_raw_texture;
    bool                   media_raw_valid;       /* it holds the frame on screen */
    rubraview_texture_t   *media_up_texture;
    bool                   media_up_ready, media_up_dirty, media_up_retry;
    double                 media_up_scale;
    double                 ab_a, ab_b;        /* D-15 A-B repeat points in file seconds, -1 when unset */
    /* The same two points, typed (owner, 2026-09-24). The box holds one
       field per point; a key stamps the playhead into the one in hand,
       and what is typed goes back to the points when it closes. */
    bool                   ab_edit_open;
    int32_t                ab_edit_field;     /* 0 = A, 1 = B */
    int32_t                ab_edit_part;      /* 0 hours, 1 minutes, 2 seconds (owner, 2026-10-15) */
    bool                   ab_edit_fresh;     /* the field in hand was just come to: the first digit replaces it */
    char                   ab_edit_text[2][3][12];
    size_t                 ab_edit_length[2][3];
    /* The Adjust panel's size in pixels (owner, 2026-10-15): width and height typed,
       the other following the shape. */
    bool                   px_edit_open;
    /* RV-265 (R296; owner: "크기 설정하는 버튼 누르면, 확인 또는 취소가 버튼이 있어야"): the size / crop numbers in a card
       of their own, the same model as the text box's: moved, sized, OK and Cancel, modeless */
    rubraview_card_t       px_card;
    rubraview_card_t       ab_card;            /* RV-267: the A-B repeat's numbers, the size card's kind */
    rubraview_pal_rect_t   ab_btn[2];          /* its OK, Cancel, as last drawn */
    /* RV-268: a long job's progress in a card of the main window (moved by its title, kept where it was left) */
    progress_view_t        prog;
    rubraview_card_t       prog_card;
    rubraview_progress_t   prog_rate;
    double                 prog_host_w, prog_host_h, prog_seen_at;
    rubraview_pal_rect_t   prog_stop;
    int32_t                px_card_host;
    double                 px_card_host_w, px_card_host_h;
    rubraview_pal_rect_t   px_btn[2];          /* OK, Cancel, as last drawn */
    rubraview_crop_rect_t  px_crop_was;        /* the selection before the crop's numbers moved it: Cancel puts it back */
    bool                   px_crop_active_was;
    bool                   px_edit_crop;      /* the crop's corner and size instead (owner, 2026-10-15) */
    int32_t                px_edit_field;     /* 0 = width, 1 = height; for the crop 0..3 = x, y, width, height */
    char                   px_edit_text[4][16];   /* RV-128: a size may carry its unit, "21cm" */
    /* RV-187 (D-220): the box's fields as ratios of the picture (a bit a field) */
    uint32_t               px_edit_ratio;
    /* Which sizes a step is made with in pixels (RUBRAVIEW_RATIO_* bits set: pixels); none set, ratios — an area
       drawn on the picture is that part of it. A ratio typed is kept exactly (unit_frac) while its pixels stand. */
    uint32_t               unit_px;
    double                 unit_frac[6];
    int32_t                unit_frac_px[6];
    uint32_t               unit_frac_set;
    int32_t                edit_tab;          /* RV-188: the Edit window's tab — adjust, effects, size, the edits */
    int32_t                edit_tab_hover;    /* a tab bar's part under the pointer, -1 none */
    size_t                 px_edit_length[4];
    /* D-44: the page bar held and dragged (owner, 2026-09-28), in the
       main window or the detached toolbox's, with the bar where it was pressed. */
    bool                   pagebar_dragging, pagebar_detached;
    double                 pagebar_x, pagebar_width, pagebar_last;
    /* RFC-0002 Q6: the toolbox as a window of its own once dragged out. */
    rubraview_window_t    *toolbox_window;
    rubraview_renderer_t  *toolbox_renderer;
    double                 toolbox_window_drawn;
    double                 toolbox_window_pointer_x, toolbox_window_pointer_y;   /* for the hovered button's caption */
    double                 toolbox_window_opacity;
    /* §3.16.1 / R135: the external subtitle file that goes with the
       video on screen. Empty when the film has none. */
    rubraview_subtitle_track_t subtitle;
    proven_u8str_view_t                    subtitle_name;   /* what to say in the OSD */
    /* A DVD's picture subtitles (owner, 2026-09-23). The index is held
       whole; one picture at a time is decoded into `vobsub_pixels` and
       uploaded, and the texture is kept while that subtitle is up. */
    rubraview_vobsub_track_t   vobsub;
    proven_u8str_view_t                    vobsub_sub;          /* the `.sub` file's bytes (its mapping) */
    rubraview_fs_mapping_t     vobsub_map;
    uint8_t                   *vobsub_pixels;
    rubraview_texture_t       *vobsub_texture;
    int32_t                    vobsub_texture_cue;  /* which one the texture holds, -1 for none */
    int32_t                    vobsub_texture_w, vobsub_texture_h;
    rubraview_vobsub_cue_t     vobsub_cue;
    /* A Blu-ray's picture subtitles (owner, 2026-09-24). The same shape
       as the DVD's above, over a `.sup` file instead of an index pair. */
    rubraview_pgs_track_t      pgs;
    proven_u8str_view_t                    pgs_bytes;           /* the `.sup` file itself (its mapping) */
    rubraview_fs_mapping_t     pgs_map;
    uint8_t                   *pgs_pixels;
    rubraview_texture_t       *pgs_texture;
    int32_t                    pgs_texture_cue;
    int32_t                    pgs_texture_w, pgs_texture_h;
    rubraview_pgs_cue_t        pgs_cue;
    /* RV-076: what a music file says about itself, and the backdrop made
       from its cover. Both belong to the track on screen. */
    rubraview_tags_t           music_tags;
    bool                       music_tags_read;
    /* The music features (owner, 2026-09-30): the lines of a `.lrc` beside
       the song, a `.cue` cutting it into tracks, the analyser's bands and
       their falling peaks, and where each lyric line was drawn (a click
       there goes to it). */
    rubraview_lyrics_t         music_lyrics;
    rubraview_lyrics_t         music_own_lyrics;       /* RV-406: its .lrc's or its tags', while a subtitle file's words are shown */
    bool                       music_lrc_beside;       /* they are its .lrc's: they come before a subtitle file */
    rubraview_cue_sheet_t      music_cue;
    float                      viz_bands[RUBRAVIEW_SPECTRUM_BANDS], viz_peaks[RUBRAVIEW_SPECTRUM_BANDS];
    double                     viz_last;
    int32_t                    lyric_row_index[7];
    /* RV-369 (R404.3-R404.5): the lyrics box (lyricbox.c) */
    rubraview_lyricbox_share_t lyricbox_share;
    bool                       lyricbox_selected;
    int32_t                    lyricbox_drag;          /* 0 none, 1 moved, 2 sized */
    double                     lyricbox_grab_x, lyricbox_grab_y;
    rubraview_rect_t           lyricbox_grab_rect, lyricbox_bar, lyricbox_icons[RUBRAVIEW_LYRICBOX_ICONS];
    /* RV-371 (R410): the notices in a box of their own (noticebox.c) */
    rubraview_noticelist_t     notices;
    rubraview_lyricbox_share_t notice_share;
    double                     notice_icon_x, notice_icon_y;   /* the minimised icon's centre, shares of the window */
    bool                       notice_icon_known, notice_moved;
    int32_t                    notice_drag;                    /* 0 none, 1 moved, 2 sized, 3 the icon */
    bool                       notice_history;                 /* R415.2: the file browser's list of this run's notices, open */
    double                     notice_grab_x, notice_grab_y;
    rubraview_rect_t           notice_grab_rect;
    double                     lyrics_shift;           /* earlier / later while the song is open (R404.5) */
    rubraview_rect_t           lyric_row_rect[7];
    rubraview_texture_t       *music_backdrop;
    /* RV-075: the next track, opened while this one still plays, so one
       runs into the next without a gap — and, when the reader asks for
       one, across a crossfade. */
    rubraview_media_t         *next_media;
    rubraview_media_info_t     next_info;
    int32_t                    next_page;
    bool                       next_playing;
    bool                       music_overlapping;  /* both tracks are sounding */
    /* RV-081: music that outlives the page it came from — the background
       music of §3.14.6. It is the same player, moved out of the page's
       hands rather than opened again. */
    rubraview_media_t         *bgm_media;
    struct station_job        *station_job;   /* RV-157: a station being connected to, off this thread */
    /* RV-261 (owner, 2026-11-08): the next film opened ahead, off this thread, at a steady moment, and kept paused
       until its page comes; the film before closed off this thread too. */
    struct film_ahead         *film_ahead;
    double                     film_ahead_asked_at;   /* D-333: when the playing film's memory was last asked */
    double                     media_settled_at;   /* when the first picture after an open or a seek was shown; 0 none */
    bool                       media_closing_for_next;   /* media_close keeps the film ahead and closes off this thread */
    char                      station_title[256];   /* RV-158: what the station playing says is on (ICY); "" none */
    bool                      rename_is_address;    /* RV-158: the box takes an address and its title for the list */
    bool                      rename_is_exif;       /* RV-336: the box takes a date, a place or a time to move by */
    bool                      rename_is_lyrics;     /* RV-323: the box takes words to look a song's lyrics up by */
    bool                      rename_is_mark;       /* RV-324: the box takes the words Edit's Text puts on the picture */
    rubraview_media_info_t     bgm_info;
    int32_t                    bgm_page;
    double                     bgm_position;
    bool                       bgm_paused;
    rubraview_bgm_t            bgm;
    rubraview_tags_t           bgm_tags;        /* what the background track says about itself */
    /* §3.14.6: the mini player — its own small window, on top, showing
       whichever track is sounding and driving it. */
    rubraview_window_t        *mini_window;
    rubraview_renderer_t      *mini_renderer;
    rubraview_texture_t       *mini_cover;
    int32_t                    mini_cover_w, mini_cover_h;
    bool                       mini_open;
    bool                       mini_dirty;
    int32_t                    mini_frame[4];
    /* The file list window (owner, 2026-10-08): a window of its own beside
       the viewer — the archive's (or the folder's) files on the left, a
       preview on the right; a row clicked or Enter turns the viewer to it. */
    /* The subtitle window (owner, 2026-10-14, RV-115): the film's subtitles
       a row each in a window of its own; a click goes there, the boxes
       choose rows, and the bar above moves the chosen ones in time. */
    rubraview_window_t        *subs_window;
    rubraview_renderer_t      *subs_renderer;
    bool                       subs_open, subs_dirty;
    rubraview_confirm_t        subs_leave;         /* leaving with changes not saved: the second try goes on */
    double                     subs_leave_through; /* until then the rest of a going let through goes on */
    bool                       subs_leave_unasked; /* the going is the film's end or the slide show: held, never armed */
    /* RV-116: a right click on the picture — the list for what is on screen,
       or, while the slide show runs, its settings */
    bool                       ctx_open;
    bool                       ctx_in_files;       /* RV-117: open in the file window (F3), over its rows */
    double                     files_px, files_py; /* the pointer in that window */
    double                     ctx_x, ctx_y;
    const rubraview_toolbox_profile_t *ctx_list;
    int32_t                    ctx_focus;          /* the row the arrow keys are on, -1 */
    /* 1.21.0 (owner, 2026-10-18: "우클릭 컨텍스트 메뉴의 '메뉴' 항목과 그 자체를 다 없애주세요 ... 다른 경로로
       접근 불가능한 기능이 있다면 ... 우클릭 컨텍스트 메뉴 쪽으로"): the menu's tree is the right click's lower
       rows, entered in place: the menu item shown (-1: the list itself), and the way back */
    bool                       ctx_on_picture;   /* opened on the picture: what the toolbox has is left out */
    bool                       ctx_pkg_mode;
    uint64_t                   notice_serial, notice_drawn_serial;   /* the late-frame watch (media log) */     /* RV-308: the list shows the apps' Windows 11 items */
    /* RV-279: the files the right-click list is about, on disk (an archive for its pages), and their registry verbs */
    char                     **shell_targets;
    size_t                     shell_target_count;
    bool                       shell_folder;
    rubraview_shellverb_t     *shell_verbs;      /* RUBRAVIEW_SHELLVERBS_MAX, from the heap the first time */
    /* RV-308: the apps' Windows 11 items, asked of the child when the list's row for them is chosen; the list then
       shows them in its place. 0 not asked, 1 waiting, 2 read, 3 failed */
    int32_t                    pkg_state;
    uint32_t                   pkg_ticket;
    double                     pkg_asked_at;
    rubraview_pkgcmd_t        *pkg_cmds;         /* RUBRAVIEW_PKGCMDS_MAX, from the heap the first time */
    size_t                     pkg_count;
    char                       pkg_cache_type[32];   /* the type the items were read for ("" none): asked once a type */
    /* RV-281: Rubraview's own properties window (propswin.c; its state is that file's) */
    bool                       props_open, props_dirty;
    rubraview_window_t        *props_window;
    rubraview_renderer_t      *props_renderer;
    int32_t                    props_frame[4];
    double                     props_px, props_py;
    void                      *props;
    size_t                     shell_verb_count;
    chooser_t                  chooser;          /* 1.24.0 */
    rubraview_texture_t       *logo_tex;         /* 1.25.0: the icon on an empty window */
    bool                       logo_failed;
    uint32_t                   logo_back;
    bool                       tmenu_open;       /* 1.25.0: the title bar's ☰ pull-down */
    int32_t                    tmenu_focus;
    double                     tmenu_scroll;     /* RV-287: how far its lines are scrolled */
    rubraview_confirm_t        ctx_confirm;        /* Delete asks twice, as in the menu */
    bool                       slidepop_open;
    proven_u8str_view_t                    hint;               /* RV-116: what the box part under the pointer does */
    char                       hint_text[320];     /* what `hint` points at: a tile's words and keys */
    double                     hint_since;         /* when the pointer came to rest on it */
    double                     slidepop_x, slidepop_y;
    /* RV-237: the volume's bar by the Toolbar's volume button, and the percent shown a moment by it after a wheel */
    bool                       volpop_open, volpop_drag;
    rubraview_rect_t           volpop_button;
    double                     vol_flash_until;
    rubraview_rect_t           vol_flash_at;
    int32_t                    subs_frame[4];
    rubraview_listwin_t        subs_list;
    uint32_t                  *subs_rows;          /* the cue of each row (text subtitles) */
    bool                      *subs_chosen;        /* a row's box */
    bool                      *subs_marks;         /* room for moving: a flag a cue */
    size_t                     subs_count, subs_room, subs_marks_room;
    const void                *subs_for;           /* the track the rows were made for */
    size_t                     subs_for_count;
    const char                *subs_for_language;
    uint32_t                subs_for_generation;   /* RFC-0006: the subtitle memory emptied since: another track at the same place */
    size_t                     subs_anchor;        /* the row last clicked */
    size_t                     subs_focus, subs_span_end;
    int32_t                    subs_hover, subs_now;
    double                     subs_scrolled_at;   /* the reader moved the list: it does not follow for a while */
    /* RV-170: the scroll bar held (`sb_which`, RVSB_NONE for none), by what, and the pointer in its window */
    int32_t                    sb_which;
    double                     info_px, info_py;   /* the pointer over the information window */
    double                     subs_px, subs_py;   /* and over the subtitle window */
    rubraview_scrollbar_hold_t sb_hold;
    double                     sb_x, sb_y;
    char                       subs_amount[16];    /* the seconds a press of Earlier / Later moves */
    size_t                     subs_amount_len;
    bool                       subs_amount_focus;
    /* RV-115 stage 3: the text subtitles of a Matroska film written out
       beside it, by our own reader; the film is walked a slice a frame. */
    struct {
        bool                   running;
        rubraview_fs_mapping_t map;
        rubraview_mkv_t        mkv;
        rubraview_mkv_walk_t   walk;
        rubraview_mp4_t        mp4;            /* an MP4 film's tracks (D-129) */
        char                   film[1024];
        struct { char *data; size_t len, cap; unsigned cues; } out[RUBRAVIEW_MKV_MAX_TRACKS];
        double                 said_at;
        int                    percent;
    } takeout;
    /* RV-115 stage 4 (D-128): the subtitle on screen put into the film.
       Asked first; written to a temporary file beside the film, checked
       against it, and only then the film renamed (kept, in its folder)
       and the new file given its name (the owner, 2026-10-14). */
    struct {
        int                    phase;          /* 0 idle, 1 writing, 2 checking */
        double                 armed_at;       /* the first press; the second within six seconds goes on */
        rubraview_fs_mapping_t map, made_map;
        rubraview_mkv_t        mkv;
        rubraview_mkv_put_t    put;
        rubraview_mkv_check_t  check;
        bool                   is_mp4;         /* D-130: an MP4 film, by `mp4.c` */
        rubraview_mp4_t        mp4;
        rubraview_mp4_put_t    mp4_put;
        rubraview_mp4_check_t  mp4_check;
        rubraview_fs_writer_t  writer;
        char                   film[1024], temp[1100];
        int                    percent;
        double                 said_at;
    } putin;
    int32_t                    subs_edit_row;      /* the row whose text is being typed; -1 */
    bool                       subs_edit_time;     /* RV-115: its times are typed, not its words */
    double                     subs_utf8_armed;    /* RV-115: UTF-8 offered for a save its code page cannot hold */
    rubraview_editctl_t        subs_ec;      /* RV-293: the text being typed (its lines kept), its undo */
    editbox_view_t             subs_view;
    char                       subs_edit_buffer[1024];
    char                       subs_edit_composing[64];   /* the IME's unfinished part */
    size_t                     subs_edit_composing_len;
    int32_t                    subs_click_row;     /* for a double click */
    double                     subs_click_at;
    bool                       subs_new_line;      /* RV-406: the row typed is a line just made: given up, it goes */
    bool                       subs_timing;        /* RV-406: Enter gives the line picked the time playing */
    char                       subs_as_said[640];  /* what the format chosen cannot hold, in the window's head */
    double                     subs_as_armed;      /* Save as: what is lost was said; again writes it */
    char                       subs_as_path[2048], subs_as_of[2048];   /* the file chosen, and the film or song it was for */
    rubraview_pal_rect_t       subs_part_rect[12];  /* RV-316: wrapped header/toolbar parts (subs_part_t) */
    rubraview_window_t        *files_window;
    /* RV-136: the font picker, a window of its own over the settings */
    rubraview_window_t        *fontpick_window;
    rubraview_renderer_t      *fontpick_renderer;
    bool                       fontpick_open, fontpick_dirty;
    proven_u8str_view_t                    fontpick_section, fontpick_key;   /* the setting it chooses for */
    bool                       fontpick_for_words;               /* RV-330: for Edit's words, not a setting */
    /* RV-331 (R380): the colour picker: on, the pixels seen round the pointer, the colour under it and the one taken,
       a row pressed (to copy, or dragged out) */
    struct {
        bool     on, held, seen, dragged;
        uint32_t live, rgb;
        uint32_t block[11 * 11];
        int32_t  row_down;
        double   down_x, down_y;
    } cpick;
    rubraview_font_family_t   *fontpick_all;
    size_t                     fontpick_all_count;
    uint32_t                  *fontpick_list;                    /* the families the words typed find */
    size_t                     fontpick_list_count, fontpick_first;
    uint8_t                   *fontpick_drawn;                   /* a family's row drawn in its own face yet */
    int32_t                    fontpick_sel, fontpick_hover, fontpick_weight;
    bool                       fontpick_italic;
    char                       fontpick_find[96];
    size_t                     fontpick_find_len;
    double                     fontpick_px, fontpick_py;
    void                      *fontpick_mem;
    dlgpage_t                  fontpick_page;                    /* RV-316: scrolls when window is very short */
    rubraview_pal_rect_t       fontpick_btn[5];                  /* RV-316: wrapped bottom buttons (FONTPICK_PLACES) */
    /* RV-194: Batch, and its names, in windows of their own, each with its own panel (swapped into `panel` while
       they are handled, so the panel code serves them as it serves the viewer's) */
    rubraview_window_t        *batch_window, *names_window;
    rubraview_renderer_t      *batch_renderer, *names_renderer;
    rubraview_panel_t          batch_panel, names_panel;
    int32_t                    batch_frame[4], names_frame[4];
    double                     batch_px, batch_py, names_px, names_py;
    bool                       batch_dirty, names_dirty, batch_text_on, names_text_on;
    int32_t                    batch_after;        /* a button's action, run once the panel is put back */
    bool                       panel_is_names;
    int64_t                    names_taken[12];    /* the preview's files' dates, read when it opens */
    proven_u8str_view_t        names_files[12];
    size_t                     names_file_count;
    dlgpage_t                  names_pv_page;                    /* RV-316: scrollable Names preview */
    rubraview_rect_t           names_pv_rect;
    /* RV-137: Edit in a window of its own (owner, 2026-10-18) */
    rubraview_window_t        *edit_window;
    rubraview_renderer_t      *edit_renderer;
    int32_t                    edit_frame[4];
    double                     edit_px, edit_py, edit_drawn_at;
    int32_t                    edit_mode;          /* its columns less one; -1 before the first layout */
    size_t                     edit_firsts[3];
    bool                       edit_dirty, edit_text_on;
    uint64_t                   edit_sig;
    rubraview_rect_t           edit_bar_rects[8];                /* RV-316: dynamic/wrapping Edit bar (EDIT_BAR_PARTS) */
    double                     edit_bar_h;
    bool                       edit_bar_is_icons;
    rubraview_listwin_t        changes;            /* the change list, rows as the playlist's */
    bool                       change_checked[RUBRAVIEW_EDIT_MAX_STEPS];
    int32_t                    change_press;       /* the change whose name is held, or -1 */
    double                     change_press_y;
    bool                       change_dragging;    /* moved far enough: let go, it goes there */
    bool                       sel_mode;           /* RV-137: a drag on the picture chooses an area (else it moves the picture) */
    int32_t                    effect_group;       /* the kind of effect offered (owner, 2026-10-18) */
    bool                       export_from_edit;   /* Export opened from Edit: the edits are in what it writes, and Edit comes back */
    bool                       edit_kept;          /* Edit opened again with the edits it had */
    char                       edit_after[1024];   /* a film's frame saved to be edited: Edit opens when it is on screen */
    size_t                     edit_reopen_at;     /* RV-270: nonzero: edit_after to be opened, after the frame loop */
    rubraview_renderer_t      *files_renderer;
    bool                       files_open, files_dirty;
    int32_t                    files_frame[4];
    rubraview_listwin_t        files_list;         /* the rows, in that window's own pixels */
    rubraview_rect_t           files_preview_rect;
    double                     files_title_h, files_head_h;      /* RV-316: wrapped bar & tools in narrow files window */
    rubraview_rect_t           files_bar_rect[8];
    rubraview_rect_t           files_tool_rect[5];
    bool                       files_wrapped_bar;
    const void                *files_pages;       /* the list it was last drawn for: another one resets it */
    size_t                     files_count;
    int32_t                    files_selected;     /* the row the keys moved to; -1: none */
    int32_t                    files_hover;        /* the row under the pointer; -1 */
    int32_t                    files_followed;     /* the file on screen it last scrolled to */
    int32_t                    files_book_page;    /* RV-276: open book's page last reflected in outer playlist row */
    int32_t                    files_want;         /* the file whose preview is wanted */
    double                     files_want_since;
    bool                       files_want_now;     /* chosen by a key: no waiting for the pointer to rest */
    rubraview_texture_t       *files_preview;      /* belongs to files_renderer */
    int32_t                    files_preview_page, files_preview_w, files_preview_h;
    int32_t                    files_preview_state;
    int32_t                    mini_hover;      /* which button the pointer is on, -1 for none */
    double                     music_end_seen;     /* wall time the backend first said "finished", or 0 */
    rubraview_mat3x2_t         video_transform;     /* where the film was last drawn */
    bool                       video_transform_ok;
    int32_t                    video_page_w, video_page_h;
    /* §3.16.2: the sound tracks the file holds and the subtitle files
       beside it, in one list — what the reader cycles through. */
    rubraview_track_set_t         tracks;
    rubraview_subtitle_candidate_t subtitle_files[8];
    /* A DVD index holds one list per language, so one file can be several
       tracks; this says which language each track reads (D-22's backlog). */
    int32_t                    subtitle_vobsub_stream[8];
    size_t                         subtitle_count;
    /* §3.16.1: a sync the reader set by hand belongs to that film, not
       to the moment — playing it again must not throw it away. */
    proven_u8str_view_t                        subtitle_offset_for;
    double                         subtitle_offset_seconds;
    char                           subtitle_label[96];   /* what the OSD calls the track in use */
    /* D-33: the subtitle box, the Sub tile's taps, and the list of tracks
       a double tap or a held press opens. */
    rubraview_subbox_t             subbox;
    rubraview_tap_t                sub_tap;
    /* Owner, 2026-10-09: the seek buttons — a tap is 5 s, held they offer
       5 s to 5 min to drag onto. */
    rubraview_seekfan_t            seekfan;
    bool                           seekfan_detached;   /* pressed in the toolbox's own window */
    int32_t                        subtitle_last;        /* the track the Sub tile turns back on, -1 for none */
    bool                           sub_list_open;
    double                         sub_list_anchor_x, sub_list_anchor_y;
    bool                    resume_offer;   /* §3.17.1: the prompt is showing */
    int32_t                 resume_page;
    int32_t                 launch_page;    /* --page=N (1 the first): taken by the first thing opened, 0 after */

    rubraview_layout_opts_t layout_opts;
    rubraview_layout_result_t layout;
    size_t spread_index;
    size_t prev_spread_index;   /* the one the cross-fade is fading out (§3.2.5) */
    bool   prev_spread_valid;

    rubraview_fit_mode_t fit_mode;
    double zoom;
    double pan_x, pan_y;
    bool   view_pressed;       /* D-109: the left button went down on the picture; what it meant is known on release */
    double view_press_x, view_press_y;
    double last_click_at, last_click_x, last_click_y;   /* 1.25.0: a double click centres the picture */
    double view_press_at;
    rubraview_fit_mode_t fit_beside_real;   /* D-109: the fit that real size was entered from, to go back to */
    bool   view_dragging;      /* the left button held on a picture larger than the window: it follows the pointer */
    double view_drag_x, view_drag_y;
    double strip_offset;       /* the strip (webtoon layout): how far into the top page the window's top edge is */
    double strip_base_w;       /* the picture width every page of the strip is drawn at, before the window and zoom */
    size_t strip_base_count;   /* the page count it was taken for */
    bool pixel_grid;
    bool force_nearest;
    bool needs_relayout;
    bool fit_lock;       /* §3.4: keep the fit mode and zoom across page changes */
    bool spread_detect;  /* §3.3.4 / Shift+B: AR >= threshold treated as a pre-merged spread */
    /* Settings read since 2026-09-30 (owner: every setting on the window does something). */
    bool frameless;                        /* General › Frameless window */
    rubraview_codepage_t archive_codepage; /* Files › Archive filenames, for the next archive */
    /* The names of the archive open now, read in a code page chosen for it
       alone (owner, 2026-10-01: Shift-JIS, GBK, Big5 ... once, not the
       global setting); AUTO-and-unset is -1. Reset by the next archive. */
    int32_t                names_codepage;
    size_t cache_budget;                   /* Cache › Memory cap, for the next source opened */

    /* M3 additions */
    rubraview_orientation_t orientation;   /* RV-041, per view rather than per file */
    int32_t                 text_turn;     /* RV-385 (R421): a text page turned whole, quarter turns clockwise, 0..3 */
    bool   orient_set_aside;               /* RV-265 (D-321): Edit open, the page drawn as it saves; read view_orientation() */
    bool   frame_area, area_to_web;        /* RV-334: that frame cut to the area marked; the search page opened once it is copied */
    int    frame_wanted;                   /* RV-108: FRAME_COPY or FRAME_SAVE, until the next frame is shown */
    bool   swipe_going;                    /* RV-107: a pan gesture under way, and how far it has gone */
    double swipe_dx, swipe_dy, swipe_pan_x, swipe_pan_y;
    double added_shown_at;                 /* D-100: when a file added from Explorer was last turned to */
    int32_t layout_exempt;                 /* D-98: the film or animation the reader asked for by name: shown in any layout; -1 none */
    rubraview_aspect_t aspect;             /* D-94: the shape pictures are shown in, for the session */
    bool aspect_side;                      /* that shape on its side */
    rubraview_osd_t osd;                   /* RV-039 */
    int32_t         osd_size_page;         /* the page whose size the bar holds, -1 none (owner, 2026-10-16) */
    uint64_t        osd_size_bytes;
    rubraview_titlebar_t titlebar;         /* RV-040 */
    rubraview_box_t toolbox;               /* RV-020 */
    bool            toolbox_bar_known;     /* RV-400: ui.toolbox_style was looked at once: a change after that is the reader's */
    strip_sel_t     strip_sel;             /* RV-400: the Toolbar's name selected */
    rubraview_box_t menubox;
    bool            menubox_was_open;   /* for rubraview_box_just_opened */
    rubraview_menu_state_t menu;
    /* RFC-0002: the menu tree for this moment and the toolbox's tiles for
       what is on screen, both built from the boxes' document. */
    rubraview_menu_tree_t  menu_tree;
    uint32_t               menu_when;          /* RUBRAVIEW_BOXES_WHEN_* the tree was built for */
    rubraview_box_tile_t   toolbox_tiles[RUBRAVIEW_TOOLBOX_MAX_TILES];
    int32_t                toolbox_tile_count;
    rubraview_filmstrip_t filmstrip;       /* RV-042 */
    /* The wheel's strip (owner, 2026-10-15): the filmstrip shown for a while after
       the wheel turns a page, sliding to keep the page in the middle; a click on a
       thumbnail goes to it. Its thumbnails come from a thread of their own. */
    double                 strip_peek_until;   /* shown until then, then fades */
    double                 strip_target;       /* the offset it slides to */
    struct picker_thumb   *strip_cells;        /* one a page: state and texture */
    size_t                 strip_cell_count;
    rubraview_thumbs_t    *strip_thumbs;
    uint32_t               strip_generation;   /* one per book or folder opened */
    bool                   strip_arrived;      /* a thumbnail came in this pass: draw */
    rubraview_slideshow_t slideshow;       /* RV-015, state machine from RV-032 */
    rubraview_slideshow_item_t *slides;
    bool slideshow_running;
    rubraview_transition_t transition;
    rubraview_cursor_hide_t cursor;
    double last_frame_seconds;
    double pointer_x, pointer_y;
    bool   pointer_inside;   /* false after the pointer left the window (the edge buttons go with it) */
    rubraview_edge_press_t edge_press;   /* RV-285: a press at a side, decided when let go */
    int32_t edge_plain_side;  /* RV-285: the side of the last plain press (rubraview_edge_side_t; 0 when zeroed is harmless: */
    double  edge_plain_at;    /*   edge_plain_at 0 is long past), and when it was let go */
    int32_t edge_side;        /* RV-206: the side the pointer is at (rubraview_edge_side_t), and since when */
    double  edge_since;

    /* §3.13 / §3.10 / §3.11: the workbench and the two dialogs. All
       three are the same panel model with different rows. */
    rubraview_panel_t         panel;
    bool                      panel_is_export;   /* which of the three the panel currently is */
    bool                      panel_is_batch;
    /* RV-129: the batch window's choices, kept between openings (and in settings.ini as batch.last) */
    struct batch_ui {
        bool    loaded;
        int32_t size_by;              /* 0 as it is, 1 %, 2 long side, 3 short side, 4 width, 5 height, 6 box, 7 megapixels */
        double  size_value, box_h;
        int32_t filter;
        bool    linear, no_enlarge;
        double  sharpen;
        int32_t rotate, flip;         /* rotate: 0 none, 1 90, 2 180, 3 270, 4 by EXIF; flip: 0 none, 1 h, 2 v */
        char    crop[48];
        bool    autocrop, auto_colour, grayscale, negative;
        int32_t effect;
        double  effect_amount;
        char    canvas[24];
        double  border;
        int32_t frame_colour;         /* 0 white, 1 black, 2 grey */
        char    mark[1024];
        int32_t mark_corner;
        double  mark_opacity;
        int32_t format;
        double  quality;
        bool    privacy;
        rubraview_export_options_t more;   /* the format's own choices and the details kept (RV-140, 1.17.0), as Export has them */
        char    name[256];
        double  start;
        char    replace[RUBRAVIEW_BATCH_MAX_REPLACES][160];   /* RV-194: "from,to", in order; "" unused */
        int32_t exists;               /* 0 replace, 1 skip, 2 number */
        /* RV-194: the names window — the parts the pattern is made of, and what is done to the name after */
        double  n_step, digits;
        int32_t name_case;            /* 0 as they are, 1 lower, 2 upper */
        bool    no_spaces;
        bool    p_name, p_parent, p_counter, p_size, p_taken;
        int32_t taken_form, sep;      /* sep: 0 '_', 1 '-', 2 ' ', 3 none */
        char    before[64], after[64];
        bool    own_pattern;          /* typed as a whole: the parts left as they were until one is changed */
        bool    keep_dates, recursive, subfolders;
        char    out[1024];
        /* RV-134 */
        char    text[256];
        int32_t text_corner, text_colour;   /* text_colour: 0 white, 1 black, 2 yellow */
        double  text_size, dpi;
        /* RV-187 (D-220): Edit's steps first — 0 none, 1 the steps in Edit now (written to batch-steps.rvsteps
           beside the settings), 2 a .rvsteps file */
        int32_t steps_from;
        char    steps_file[1024];
    } batch;
    int32_t                   batch_typing;   /* RV-129: the panel row whose text the rename box holds; 0 none;
                                                 BATCH_TYPING_VALUE / NAMES_TYPING_VALUE: a slider's value (RV-200) */
    bool                      panel_is_print;    /* D-87: a fourth, the choices made when printing */
    /* D-88: editing inside an archive */
    arc_job_t                *arc_job;           /* the archive is being written again, or NULL */
    arc_ask_t                 arc_ask;           /* a question about it is on screen */
    rubraview_arcedit_op_t    arc_ask_op;
    size_t                    arc_ask_entry;
    char                      arc_ask_name[512];
    uint8_t                  *arc_ask_data;
    size_t                    arc_ask_size;
    char                      arc_choice_path[1024];   /* the archive the format was chosen for, this session */
    rubraview_arcedit_target_t arc_choice;
    bool                      rename_is_archive; /* the rename box holds an archive page's name */
    bool                      panel_is_convert;  /* D-89: a fifth panel, what an archive becomes */
    char                      arc_ask_path[1024];      /* the book the question is about */
    /* RV-212: Delete inside an archive asks: this page, the whole archive, or neither */
    bool                      arc_ask_page_ok, arc_ask_whole_ok, arc_ask_purge;
    char                      arc_ask_why[160];        /* why the page cannot go alone, when it cannot */
    rubraview_pal_rect_t      arc_ask_btn[3];
    int32_t                   arc_ask_btn_kind[3], arc_ask_btn_n;
    char                      print_temp[1024];        /* D-89: an archive page laid out as a file to print */
    bool                      print_going;
    bool                      print_with_dialog;   /* 1.19.0: Windows' dialog asked for */
    proven_u8str_view_t                  *print_list;        /* what the print panel's button prints */
    size_t                    print_list_count;
    /* 1.19.0: the printer, paper and way up chosen in the panel, and its preview */
    char                      print_printer_names[32][256];
    size_t                    print_printer_count;
    int32_t                   print_printer;            /* index; -1 none */
    rubraview_printer_paper_t print_papers[160];
    size_t                    print_paper_count;
    int32_t                   print_paper;              /* index; -1 the printer's own */
    rubraview_print_sheet_t   print_sheet;
    bool                      print_sheet_ok;
    print_ask_t              *print_ask;                /* R467.2: a printer being asked, or NULL */
    print_ask_kind_t          print_asking, print_ask_next;   /* what is not known yet; what to ask after it */
    int32_t                   print_preview_sheet;      /* which sheet the preview shows, 0 first */
    rubraview_texture_t      *print_thumbs[9];
    int32_t                   print_thumb_w[9], print_thumb_h[9];
    size_t                    print_thumb_count;
    /* §3.13: a crop being dragged on the picture — where it started, in image pixels. */
    bool                      crop_dragging;
    /* §3.13: the curve widget — which point is being dragged, or -1. */
    int32_t                   curve_dragging;
    int32_t                   crop_drag_x0, crop_drag_y0;
    rubraview_edit_session_t  edit;            /* the step being made: its values, and the selection (crop rect) */
    /* The owner's edit (2026-10-17): steps on a selection, undone and redone until saved. */
    rubraview_edit_steps_t    edit_steps;
    rubraview_area_shape_t    sel_shape;       /* the selection: a rectangle or an ellipse in the crop's box */
    int32_t                   sel_feather;
    rubraview_panel_t         sel_panel;       /* the selection's numbers, a box of its own */
    rubraview_panel_t         steps_panel;     /* the undo list */
    apply_all_job_t          *apply_job;       /* the owner (2026-10-18): the steps onto the whole list */
    bool                      rename_is_apply; /* the rename box holds the copies' name: *_edit */
    LONG                      apply_said;      /* how many were said done */
    /* The owner (2026-10-18): a change is a step at once. While one kind of change
       goes on over one area, the last step is that change, set again as it moves. */
    bool                      edit_live;
    int32_t                   edit_live_kind;  /* RUBRAVIEW_STEP_ADJUST or _EFFECT */
    rubraview_edit_area_t     edit_live_area;
    bool                      edit_live_busy;  /* a live step is being set: the selection's own sync does not end it */
    /* RV-133: classifying, the files set aside for the nine folders (made on first use) */
    rubraview_classify_t     *classify;
    rubraview_panel_t         classify_panel;
    rubraview_panel_t         film_panel;          /* RV-270: Adjust film */
    int32_t                   classify_shown_page;
    int32_t                   sel_grab;        /* 0 none; 2 moving; 3..10 a handle */
    int32_t                   sel_grab_x, sel_grab_y;
    rubraview_crop_rect_t     sel_grab_rect;
    uint32_t                  edit_rev, edit_shown_rev;
    int32_t                   typed_panel, typed_id;   /* a value typed: 1 the edit panel, 2 the numbers; its row */
    int32_t                   effect_choice;           /* the effect chosen (effects.h), shown on the preview until applied */
    /* RV-324 (R371, R372): Adjust's mark: the tool (0 box, 1 text, 2 mosaic), the box's outline or fill, a colour of
       MARK_COLOURS, its line and see-through, the words, their size, weight and background (0 none,
       else a colour + 1), the mosaic's block */
    int32_t                   mark_tool, mark_fill, mark_colour, mark_back;
    double                    mark_stroke, mark_opacity, mark_size, mark_block;
    bool                      mark_bold;
    /* RV-330 (R378): the words' font as the font picker gave it (any family, its weight 100..900, italic), an outline
       (on, its width, a colour of MARK_COLOURS) and hard edges (no smoothing) */
    char                      mark_face[96];
    int32_t                   mark_weight, mark_line_colour;
    bool                      mark_italic, mark_outline, mark_jagged;
    double                    mark_line;
    char                      mark_text[RUBRAVIEW_EDIT_COMMAND_MAX];
    /* RV-325 (R374): the mark taken again (on the picture, or just put): its step's index + 1, 0 none; while held, a
       drag of the selection moves or sizes it and the rows change it. The words' size when its corner was taken. */
    int32_t                   mark_hand;
    double                    mark_hand_size0;
    int32_t                   plugin_choice;           /* RFC-0007: 1.. a usable plug-in in the Edit window's list; 0 none */
    double                    plugin_values[8];        /* its parameters as set there */
    /* RFC-0009 C: G'MIC in the Edit window */
    int32_t                   gmic_category;           /* 1.. a category of the filter list; 0 none */
    int32_t                   gmic_filter;             /* the filter within it, from 0 */
    double                    gmic_values[RUBRAVIEW_GMIC_MAX_SHOWN];
    char                      gmic_texts[RUBRAVIEW_GMIC_MAX_SHOWN][256];
    int32_t                   gmic_typing;             /* the box takes a parameter's text (its index), or -1 a whole command */
    bool                      rename_is_gmic;
    char                      gmic_last_typed[RUBRAVIEW_EDIT_COMMAND_MAX];
    /* RFC-0009 D: FFmpeg's filters in the Edit window */
    int32_t                   ffmpeg_group;            /* 1.. a group of the list; 0 none */
    int32_t                   ffmpeg_filter;           /* the filter within it, from 0 */
    double                    ffmpeg_values[RUBRAVIEW_FFILTER_MAX_SHOWN];
    char                      ffmpeg_texts[RUBRAVIEW_FFILTER_MAX_SHOWN][256];
    int32_t                   ffmpeg_typing;           /* the box takes an option's text (its index), or -1 a whole graph */
    bool                      rename_is_ffmpeg;
    char                      ffmpeg_last_typed[RUBRAVIEW_EDIT_COMMAND_MAX];
    double                    effect_amount;
    bool                      edit_compare;            /* the original shown instead, to compare */
    rubraview_export_options_t export_options;
    rubraview_batch_job_t      batch_job;
    rubraview_batch_action_t   batch_actions[8];

    /* §3.18: triage. The undo history is what makes Delete safe to press
       quickly, which is the point of the whole section. RV-376 (R411): one history of the window's file
       operations, undone and redone, listed in a panel (undohist.c). */
    rubraview_fhist_t      fhist;
    bool                   undo_list_open;
    rubraview_lyricbox_share_t undo_share;   /* the panel's place, shares of the window */
    int                    undo_drag;        /* 1 moving, 2 sizing */
    double                 undo_grab_x, undo_grab_y, undo_scroll;
    rubraview_rect_t       undo_grab_rect;
    char                 (*picker_hist)[PICKER_HIST_PATH]; /* 1.24.0: the way back, then the way forward (PICKER_HIST each) */
    int32_t                picker_back_n, picker_fwd_n;
    size_t                 picker_anchor, picker_span_end; /* 1.24.0 / R424: where a Shift range starts and last ended */
    /* R364 (D-410): the check boxes and the focus apart. A row acted on alone while the focus stays on it (a right
       click or a drag on a row not ticked, a file key with none ticked); SIZE_MAX none. The focus chosen (a click or a
       key) since the folder was read: only then is it what the actions act on when nothing is ticked. */
    size_t                 picker_alone;
    bool                   picker_focus_set;
    int32_t                col_drag, col_drag_k, col_drag_left; /* 1.25.0: 1 a column's width, 2 a column's place; which column (-1: the table's end) */
    int32_t                col_click_edge;       /* R394: the edge last pressed + 1, 0 none, and when: pressed twice it is sized */
    double                 col_click_at, col_drag_name0;
    double                 col_drag_x0, col_drag_w0, col_drag_w_left0;
    bool                   col_drag_moved, col_drag_drop_guard;
    double                 col_drag_slack;       /* R393: how much wider than the window the table was as the drag began */
    uint32_t               ui_font_serial;       /* R393: the program's face was set this often: what was measured before is not kept */
    double                 picker_hscroll;       /* R393: the details table's sideways scroll, px */
    uint64_t               title_key;            /* 1.24.0: what the window's title was last made for */
    uint32_t               undo_batch;   /* 1.23.0: the last batch number given to a move, copy or bin of many */
    rubraview_curation_t   curation;
    bool                   rename_active;
    bool                   key_repeat;          /* RFC-0010: the key now dispatched is Windows' auto-repeat */
    bool                   close_widget_only;   /* RFC-0010: Q is Esc that never ends the program */
    struct save_job       *save_job;   /* Save a copy in progress on its own thread, or NULL */
    page_fetch_t          *page_fetch[PAGE_FETCH_COUNT];   /* R467.1 */
    bool                   source_remote;   /* the open archive is on a share */
    struct page_job       *page_job;   /* a far page being read on its own thread, or NULL */
    SRWLOCK                source_lock;/* held around every read of the page source */
    bool                   rename_is_extension;   /* the box is taking an extension for the picked files */
    bool                   rename_is_picker;      /* 1.23.0: the box is naming a file or folder of the open-file screen */
    bool                   rename_is_newfolder;   /* RV-327 (R376): the box names a folder to be made in newfolder_dir */
    char                   newfolder_dir[1024];
    /* 1.24.0 (owner, 2026-10-19): Change extensions, a row an extension the picked files have; the box edits row ext_at */
    char                   ext_from[16][24];
    char                   ext_to[16][64];
    int32_t                ext_n, ext_at;
    /* 1.24.0: the box's own buttons (OK, Cancel, Browse...), as last drawn, in the window it was drawn in */
    rubraview_pal_rect_t   rename_btn[4];
    int32_t                rename_btn_kind[4];
    int32_t                rename_btn_n;
    /* RV-265 (R296): the box as a modeless card, moved by its title and sized by its edges inside the window it is
       drawn in (its host); one at a time. Where each kind was left is kept (layout.ini [cards]). */
    rubraview_card_t       card;
    rubraview_card_share_t card_kept[CARD_KINDS];
    int32_t                card_kind;          /* CARD_*, while open */
    int32_t                card_inline_mode;   /* 0 = titled, 1 = path, 2 = filter, 3 = inplace */
    int32_t                card_host;          /* CARD_HOST_*: the window it was last drawn in */
    double                 card_host_w, card_host_h;
    uint64_t               card_subject;       /* what was on screen when it opened, to tell the window moved on */
    char                   card_for[1024];     /* the file a plain rename is for (the card names it) */
    size_t                 card_for_len;
    double                 card_checked_at;    /* when card_for was last looked for on the disk */
    rubraview_pal_rect_t   ext_row_rect[16];
    size_t                 rename_picker_at;      /* which, in its listing */
    bool                   rename_is_path;        /* the box is the picker's typed path (owner, 2026-09-28) */
    bool                   rename_is_filter;      /* 1.22.0: the picker's filter on names */
    bool                   rename_is_listfilter;  /* 1.25.0: the playlist window's filter on names */
    /* The box takes the folder to copy or move to (owner, 2026-10-16): the
       picked files, or the file on screen; a folder not there yet is
       offered once and made on the next Enter. */
    bool                   rename_is_target;
    bool                   rename_is_find;         /* RFC-0005: the text page's Find (Ctrl+F) */
    bool                   rename_is_value;        /* the owner's edit: a panel's value typed */
    bool                   rename_is_number;       /* RV-267: the volume or the slide show's delay typed (number_target) */
    int32_t                number_target;          /* NUMBER_VOLUME, NUMBER_DELAY */
    struct text_page      *text;                   /* RFC-0005: the text page on screen, or NULL */
    bool                   target_moving;
    bool                   target_from_picker;
    char                   target_offered[1024];
    size_t                 target_offered_len;
    int32_t                rename_favorite;       /* the box renames this favourite, or -1 (owner, 2026-09-30) */
    /* An encrypted RAR (owner, 2026-10-01): the box takes its password,
       shown as dots, for the archive named here. The passwords that opened
       something this session are tried first on the next one; they live in
       memory only — never the settings, a log or the clipboard — and are
       wiped when the viewer closes. */
    bool                   rename_is_password;
    bool                   rename_is_extract;       /* RV-240: the box asks where an extraction goes */
    bool                   extract_done;            /* RV-240: an extraction ended; its card asks what next */
    char                   extract_done_line[512];  /* what it said */
    char                   extract_done_path[RUBRAVIEW_ARCHIVE_PATH];   /* the folder it wrote */
    rubraview_pal_rect_t   extract_done_btn[3];
    bool                   playlist_ask;            /* RV-255: a playlist chosen in the open-file screen: how is it opened? */
    char                   playlist_ask_path[RUBRAVIEW_ARCHIVE_PATH];
    rubraview_pal_rect_t   playlist_ask_btn[4];
    bool                   password_shown;          /* D-262: the eye: an unpacking password shown, any letter taken */
    int32_t                pack_level;              /* the kept Compress choices, handed to its job's window (D-266, RV-294): the level step 0 store ... 5 ultra */
    int32_t                pack_method;             /* its codec (rubraview_pack_method_t; DEFAULT = the format's first) */
    bool                   pack_solid_off;          /* 7z: one block a file */
    char                   pack_split[32];          /* RV-248: its split size as typed ("700M", "10,000,000"; empty none) */
    size_t                 pack_split_len;
    bool                   pack_names_hidden;       /* 7z: its names behind the password (not written yet) */
    bool                   pack_ask;                /* D-267: an older split set's parts in the way: recycle them? */
    size_t                 pack_ask_parts;
    char                   pack_ask_set[RUBRAVIEW_ARCHIVE_PATH];
    rubraview_pal_rect_t   pack_ask_btn[2];
    struct archwork       *archwork;                /* the extracting or compressing under way */
    char                   password_for[1024];
    size_t                 password_for_len;
    char                   passwords[8][512];
    size_t                 password_lens[8];
    size_t                 password_count;
    const char            *open_password;         /* for the open under way, or NULL */
    size_t                 open_password_len;
    /* A favourite chip pressed: opened on release, or dragged to a new place. */
    /* RV-317: full-window two-column Favourites + Places popup state (left = favs, right = Recent/PC/folders/drives). */
    bool                   favpop_open;
    size_t                 favpop_fav_first;
    size_t                 favpop_place_first;
    int                    favpop_drag_pane;   /* 0 = none, 1 = left favs, 2 = right places */
    double                 favpop_drag_x0, favpop_drag_y0;
    double                 favpop_drag_cx, favpop_drag_cy;
    size_t                 favpop_drag_first0;
    size_t                 favpop_drag_idx;    /* SIZE_MAX when none; chip index being dragged */
    size_t                 favpop_drop_idx;    /* live insertion target during chip drag-reorder */
    size_t                 favpop_focus;       /* keyboard-focused chip index in favpop */
    bool                   favpop_drag_moved;
    /* RV-313 / RV-317: Row 1 breadcrumb strip (1) and Row 2 tool strip (2) scroll sideways via arrows, drag, or wheel. */
    double                 picker_crumbs_scroll, picker_tools_scroll;
    int                    strip_press;
    double                 strip_press_x, strip_press_y, strip_scroll0;
    bool                   strip_moved;
    char                   rename_buffer[1024];
    /* A folder typed in the settings window (owner, 2026-09-30): the box
       over the focused path row, its setting, and an unfinished IME syllable. */
    rubraview_editctl_t    rename_ec;     /* RV-293: the text in rename_buffer, its caret and selection, its undo */
    rubraview_pal_rect_t   rename_field;  /* where its text is drawn, and from where (for the pointer) */
    double                 rename_field_x0, rename_field_size, rename_scroll;
    bool                   rename_dragging;
    bool                   rename_inplace;      /* RV-293 E3: typed where the name is shown (a tile, the title bar), no card */
    rubraview_pal_rect_t   rename_inplace_rect; /* there, as last drawn */
    double                 rename_inplace_dpi;  /* RV-394/B1: re-anchor on DPI change */
    uint64_t               rename_picker_generation;
    char                   rename_picker_path[2048];
    size_t                 rename_picker_path_len;
    editbox_clicks_t       rename_clicks;
    /* RV-065: the adjust panel's live preview — a reduced copy of the page
       run through the same commit code as Save a copy — and its histogram. */
    void                  *edit_small_mem, *edit_work_mem;
    size_t                 edit_small_bytes, edit_work_bytes;
    rubraview_pixbuf_t     edit_small;
    int32_t                edit_page;          /* the page the copy is of, -1 for none */
    rubraview_texture_t   *edit_preview;
    int32_t                edit_preview_w, edit_preview_h;
    rubraview_edit_params_t edit_shown_params;
    rubraview_edit_curve_t edit_shown_curves[5];
    rubraview_edit_session_t edit_shown_session;   /* blur and sharpen, outside params (owner, 2026-10-15) */
    double                 edit_preview_tried;     /* when the reduced copy was last asked for and not had */
    int32_t                edit_preview_tries;     /* how often, since the panel opened: twenty at most */
    bool                   edit_shown_valid;
    uint32_t               edit_hist[4][256];  /* R, G, B, luminance of the preview */
    bool                   edit_hist_ok;
    char                   rename_composing[64];   /* the IME's unfinished syllable, drawn after the text */
    size_t                 rename_composing_length;
    bool                   confirm_purge;   /* §3.18.1's Y/N dialog is showing */
    bool                   confirm_restart; /* RFC-0006: a restart offered, Y / N */
    bool                   restart_offered; /* once a session */
    double                 memory_checked_at;

    /* A short-lived message: "moved to Best", "cannot be brought back".
       §3.18.3 calls it a notification badge; it is a line of text with a
       timer, drawn over the canvas. */
    char                   notice[192];
    size_t                 notice_length;
    double                 notice_seconds;

    /* §3.22: the settings window. It is the same panel model again,
       with a tab strip above it — one tab's settings at a time. */
    rubraview_settings_t     settings;
    rubraview_settings_t     settings_saved;   /* what settings.ini held when it was last read or written by this viewer */
    rubraview_settings_t     settings_opened;  /* D-105: as they were when the settings window opened — Revert goes back to it */
    uint32_t                 share_seen_total; /* D-105: the settings' revision when they were last seen to change */
    double                   share_changed_at;
    bool                     share_failed;     /* the file could not be written: not tried again until something changes */
    proven_u8str_view_t                  settings_path;
    proven_u8str_view_t                  config_beside;   /* the executable's own folder: portable mode's home */
    bool                     packaged;        /* RV-113 (2): run from the Store's MSIX */
    rubraview_other_copies_t other_copies;    /* D-154: the MSI's or the Store's copy beside this one */
    bool                     copies_told;
    char                     package_family[160];
    proven_u8str_view_t                  layout_path;      /* §3.6: where the floating boxes were left */
    /* §3.22.1 / D-13: a window of its own, laid out by the interpreter
       from the settings document. */
    /* The help (owner, 2026-09-23): a window of its own that the reader
       can leave open while using the viewer, holding the keys in force. */
    rubraview_window_t        *help_window;
    rubraview_renderer_t      *help_renderer;
    bool                       help_open;
    /* The file's information (owner, 2026-09-29): a window of its own,
       its text marked with the pointer and copied. */
    bool                       info_open, info_dirty;
    rubraview_window_t        *info_window;
    rubraview_renderer_t      *info_renderer;
    double                     info_font, info_cell_w, info_cell_h;
    int32_t                    info_frame[4];
    int32_t                    info_scroll;
    void                      *info_mem;
    proven_arena_t             info_arena;       /* the rows, made again when the file changes */
    proven_u8str_view_t                   *info_rows;
    bool                      *info_heading;
    size_t                     info_count;
    int64_t                    info_key;         /* which page and film the rows are of */
    rubraview_grid_selection_t info_sel;
    proven_u8str_view_t       *info_static_rows;  /* the file's rows, below the Live ones (D-248) */
    bool                      *info_static_heading;
    size_t                     info_static_count;
    size_t                     info_summary_at;     /* the first of the folder's rows among them; SIZE_MAX: none */
    void                      *info_count_job;      /* the thread counting the folder (infowin.c) */
    void                      *info_live_mem;     /* the Live rows, made again once a second */
    proven_arena_t             info_live_arena;
    proven_u8str_view_t       *info_all_rows;     /* Live rows then the file's: what is drawn and copied */
    bool                      *info_all_heading;
    bool                       info_selecting;
    char                       info_message[220];
    double                     info_foot_h;
    int32_t                    info_rate_row;    /* RV-333: the row of the file's own rating among the file's rows, -1 none */
    /* the folder's summary, kept while the folder stays the same */
    char                       info_folder[1024];
    uint64_t                   info_counts[7], info_bytes[7];   /* pictures, films, songs, archives, folders, other, all */
    bool                       help_dirty;
    int32_t                    help_scroll;      /* the first line on screen */
    double                     help_font, help_cell_w, help_cell_h;
    double                     help_foot_h, help_px, help_py;
    rubraview_help_line_t      help_lines[2048];   /* the keys, then the licence notices */
    size_t                     help_count;
    int32_t                    help_key_cols;    /* the widest key list, so nothing overlaps */
    /* Its text as rows on the grid it is drawn on, for marking and copying
       (owner, 2026-09-29), as the settings and information windows do. */
    char                     (*help_row_text)[256];
    proven_u8str_view_t                    help_rows[2048];
    rubraview_grid_selection_t help_sel;
    bool                       help_selecting;
    char                       help_message[48];
    int32_t                    help_frame[4];    /* where it was last put */

    settings_win_t             settings_win;   /* the Settings window (R433: the keys window is another) */
    settings_win_t             keys_win;       /* R433: the keys window, the same machinery on the Keys page */
    settings_win_t            *sw;             /* the one being worked on: its pump, its drawing, its actions */

    /* Where the window was left (layout.ini); width 0 until known. Closing
       hides the window rather than destroying it, so it is made once. */
    /* The window's text as last drawn, row by row from the page's first
       column, and the block marked on it (owner, 2026-09-28: copyable). */

    /* In-app Metro file picker (§3.15.2), RV-043 */
    bool                   picker_open;
    bool                   chrome_hidden;           /* D-110: the title bar and the boxes are away until a click */
    /* D-124: the strip's name on several rows. What was measured last, and what it gave. */
    uint64_t               strip_title_key;
    int32_t                strip_title_lines;
    char                   strip_name[768];                /* the name cut to its three rows, "..." at its end; empty when it fits */
    bool                   strip_place_below;              /* the place or the time on a row of its own, under the name */
    bool                   speed_press_interval;           /* D-123: it is the slide show's Delay tile that is held */
    bool                   speed_pressed, speed_dragged;   /* D-110: the speed tile held; dragged, it is not a tap */
    bool                   speed_press_detached;
    double                 speed_press_y, speed_press_base;
    proven_u8str_view_t                picker_dir;
    proven_u8str_view_t    picker_last;     /* RV-207: the folder it was left in last time (layout.ini), kept */
    rubraview_fs_listing_t picker_places;   /* the places bar: the usual folders and the drives */
    /* The picker's own memory (2026-09-29): every folder shown took a
       listing from the working arena for good. Two arenas take turns: a
       listing is built in the idle one, which becomes the shown one only
       when the change succeeds, so a folder that cannot be shown leaves
       the one on screen whole. */
    proven_arena_t         picker_arenas[2];
    void                  *picker_arena_mem[2];
    int                    picker_side;
    bool                   picker_in_book;  /* the picker is inside the archive being read */
    size_t                *picker_page_of;  /* then: each tile's page, NOT_A_PAGE for a folder */
    size_t                 picker_page_skip;/* tiles before the book's own (`..`) */
    char                  *picker_arc_path; /* RV-207: the archive whose whole tree is listed (malloc'd), or NULL */
    struct rubraview_archive_index *picker_arc_index;   /* its entries (malloc'd); NULL: read again before it is gone about in */
    struct rubraview_archive_index *book_index;  /* R446: the open book's entries (malloc'd), when `book_index_serial` is the source's */
    uint32_t               book_index_serial;
    /* RV-392 (R437, D-443): the folder being read off the UI thread, its card, and what is done once it is listed */
    struct picker_read    *picker_read;
    struct picker_after   *picker_read_after;
    bool                   picker_open_adding;   /* picker_open's next listing opens it to pick what the list gets */
    struct list_walk      *list_walk;            /* RV-392 P2: what is put into the list, being walked */
    struct list_walk      *list_walk_queue;      /* and what waits behind it, in order */
    uint32_t               source_serial;        /* one per source closed: what a walk was asked for */
    rubraview_readjob_t    list_walkjob;
    struct view_read      *view_read;            /* RV-392 P3 (R444): what the viewer is reading to open (viewread.c) */
    rubraview_readjob_t    view_readjob;
    bool                   picker_relist_owed;   /* RV-392: a job's refresh of the folder on screen was dropped during a reading */
    rubraview_readjob_t    picker_readjob;
    rubraview_card_t       read_card;
    rubraview_pal_rect_t   read_cancel;
    char                  *open_wanted_archive; /* RV-207: a book to open at the page named below (malloc'd), */
    char                  *open_wanted_entry;   /* once it opens, after its password too */
    rubraview_favorites_t  favorites;       /* D-43: the reader's own, first on the places bar */
    proven_u8str_view_t                favorites_path;
    bool                               favorites_learned;   /* R402.2: a kind found by reading, not written yet */
    rubraview_fs_listing_t picker_listing;
    rubraview_confirm_t    menu_confirm;    /* a destructive menu item asks first */
    rubraview_picker_t     picker;
    bool                  *picker_selected;   /* one per listed item, remade on every folder */
    /* 1.22.0: the picker's own work (owner, 2026-10-19) */
    bool                   picker_add_mode;          /* opened from a list's Add: what is picked joins the list */
    char                   picker_filter[128];       /* the names shown hold this; empty: all */
    rubraview_fs_listing_t picker_full;              /* the folder as read, before the filter */
    bool                  *picker_full_selected;
    size_t                *picker_map;               /* a shown row's row in picker_full; NULL without a filter */
    rubraview_fs_entry_t  *picker_filtered;          /* the rows shown under a filter */
    bool                  *picker_filtered_selected;
    size_t                 picker_ctx_index;         /* the tile a right click was on */
    char                   picker_ctx_crumb[PICKER_HIST_PATH]; /* path behind right-clicked crumb */
    char                   picker_ctx_disk[PICKER_HIST_PATH];  /* resolved disk path (empty for PC/Recent) */
    bool                   picker_hold;              /* a left press on a tile, not yet a tap or a long press */
    size_t                 picker_hold_index;
    double                 picker_hold_x, picker_hold_y, picker_hold_at;
    bool                   picker_rhold;             /* RV-223: a right press on a tile: its list when let go, a drag when moved */
    size_t                 picker_rhold_index;
    double                 picker_rhold_x, picker_rhold_y;
    /* RV-227 (D-282): five baskets of paths, for this run; what a tap or a drag is about to put in one */
    rubraview_baskets_t    baskets;
    rubraview_heldq_t      heldq;
    /* RV-256 (D-308): this window's log, a ring on the heap of its own, and the window that shows it */
    rubraview_log_t        log;
    double                 log_t0;
    bool                   log_open, log_dirty, log_follow;
    rubraview_window_t    *log_window;
    /* RV-272: an extraction asked from Explorer, in a window of its own (extractwin.c) */
    bool                   main_hidden;          /* the viewer's window made but not shown: this launch was for that */
    int32_t                wait_depth;           /* R427: nested startup / slow-path wait card depth */
    bool                   xw_open;
    rubraview_window_t    *xw_window;
    rubraview_renderer_t  *xw_renderer;
    int32_t                xw_state;             /* XW_* */
    bool                   xw_dirty, xw_close_after, xw_ok;
    double                 xw_px, xw_py, xw_drawn_at;
    char                   xw_title[300];
    char                   xw_line[512];
    char                   xw_path[RUBRAVIEW_ARCHIVE_PATH];
    rubraview_pal_rect_t   xw_box, xw_stop, xw_eye, xw_btn[3];
    dlgpage_t              xw_page;   /* RV-315: it scrolls when shorter than it holds */
    int32_t                xw_btn_n;
    char                   xw_pw[256];           /* a password typed in it (wiped when used) */
    size_t                 xw_pw_len;
    char                   xw_composing[64];
    size_t                 xw_composing_len;
    bool                   xw_pw_shown;
    rubraview_renderer_t  *log_renderer;
    int32_t                log_frame[4];
    double                 log_font, log_cell_w, log_cell_h, log_px, log_py;
    int32_t                log_scroll;
    char                  *log_text;                /* the log as text, made again when it grew */
    proven_u8str_view_t   *log_rows;
    size_t                 log_row_count, log_built;
    char                   log_message[160];
    double                 log_foot_h;
    rubraview_pal_rect_t   log_btn[3];
    rubraview_grid_selection_t log_sel;             /* RV-264: what is marked, as in the information window */
    bool                   log_selecting;
    bool                   list_del_in_files;       /* RV-403: asked from the files window, on a card there */
    bool                   list_del_ask;            /* RV-256: a file of the list to the Recycle Bin? asked on a card */
    size_t                 list_del_row;
    char                   list_del_path[1024];
    rubraview_pal_rect_t   list_del_btn[2];                   /* RV-256: requests waiting while the window asks or takes input */
    proven_u8str_view_t   *basket_pending;
    size_t                 basket_pending_count;
    char                   basket_pending_archive[1024];   /* RV-320: the pending are this archive's entries ("" files on disk) */
    bool                   basket_move_ask;          /* RV-320: Move here takes entries out of their archives: asked first */
    int                    basket_move_which;
    size_t                 basket_move_entries;
    rubraview_pal_rect_t   basket_move_btn[2];
    proven_u8str_view_t   *drop_pending;           /* RV-286: right-dragged onto a folder, waiting for Move here / Copy here */
    size_t                 drop_pending_count;
    proven_u8str_view_t    drop_dir;
    bool                   basket_moving;            /* the list's Move here, Copy here each time it opens */
    double                 picker_tap_at;          /* RV-213: the last tap, for a second one that opens */
    /* RV-215 (D-248): measured while the information window is open, listed at its top once a second */
    double                 stats_since, stats_worst, stats_draw, stats_present;
    uint32_t               stats_frames, stats_dropped, stats_taken, stats_shown;
    double                 stats_media;            /* time taking a film's picture in (its copy or upload) */
    double                 stats_late;             /* summed: how far behind the clock a picture was shown */
    uint32_t               stats_passes, stats_frame_waits;   /* RV-273: the loop's passes, and those that waited for a frame */
    int32_t                stats_fine;             /* rubraview_timer_kind_t in the last pass (RV-273) */
    bool                   stats_read_known;
    uint64_t               stats_read_from;        /* bytes read when the second began */
    int32_t                stats_size_page;        /* the page whose size is in stats_size_bytes, -1 none */
    uint64_t               stats_size_bytes;
    uint64_t               stats_copy_from, stats_network_from;   /* RV-216: the cache's counts when the second began */
    uint64_t               stats_memory_from;   /* RV-261: the bytes read from a film in memory when the second began */
    rubraview_live_t       live;                   /* the last second's */
    size_t                 picker_tap_index;
    uint32_t               picker_tap_generation;
    /* D-34: one picture per listed item, made on a thread of its own for
       the tiles on screen and added as each arrives. 0 = not asked for,
       1 = ready, 2 = none to show, 3 = asked for. */
    struct picker_thumb { uint8_t state; rubraview_texture_t *texture; rubraview_picker_media_t media; } *picker_thumbs;   /* state: 0 not asked, 1 there, 2 none, 3 being made, 4 its bytes being read */
    size_t                 picker_fetch_row;   /* the row PAGE_FETCH_PICKER reads for */
    size_t                 picker_thumb_count;
    rubraview_thumbs_t    *thumbs;              /* the thread, started with the first picker */
    uint32_t               picker_generation;   /* one per listing: late results are known by it */
    bool                   picker_thumbs_arrived;   /* a picture came in this pass: draw */
    /* RV-192: picking by shape — sizes read once, kept by path; a reading under way, and for what */
    rubraview_shape_cache_t shape_cache;
    rubraview_sizes_t     *shape_reader;
    int64_t               *shape_reader_mtime;     /* the reader's n-th file's modified time */
    int32_t                shape_for;              /* SHAPE_FOR_PICKER, SHAPE_FOR_LIST */
    uint32_t               shape_generation;       /* the open-file screen's listing it was read for */
    const void            *shape_pages;            /* the list's pages it was read for */
    int32_t                shape_where;            /* where its choice opens, and at what */
    double                 shape_x, shape_y, shape_above, shape_said;
    int32_t                shape_then;             /* RV-202: FACTS_THEN_* */
    int32_t                shape_sort_key;         /* the sort it waits to make, and its way */
    bool                   shape_sort_desc;
    /* RV-210: the answers taken so far; a reading ahead (nothing asked), and what was last read ahead */
    uint8_t               *shape_taken;
    bool                   shape_ahead;
    uint32_t               facts_ahead_for;        /* the open-file screen's listing + 1; 0 none */
    const void            *facts_ahead_pages;      /* the list's pages */
    /* RV-210: the facts kept on disk (media-facts.txt, beside history.ini): read once, written after a reading */
    bool                   facts_loaded, facts_dirty;
    double                 facts_saved_at;
    char                   facts_path[1024];
    /* Move and Copy wait for the digit that names a curation folder;
       Recycle waits to be pressed a second time (§3.18.1's rule). */
    int32_t                picker_pending;     /* a picker_button_t, waiting for its digit */

    /* D-40: sharper tiles over a page shown reduced (D-39), decoded on a
       thread from the file and drawn over the reduced texture. */
    /* Two sets, one for each page of a pair (owner, 2026-10-09: enlarged
       pages get tiles too, and both pages of a spread must match). */
    struct tile_set {
        rubraview_tiles_t     *tiles;          /* the thread, started with the first page that needs it */
        uint32_t               generation;     /* one per page: late tiles are known by it */
        int32_t                page;           /* the page the tiles are for, -1 none */
        bool                   wants_bytes;    /* R467.1: an archive's page: its bytes still to be asked for */
        rubraview_texture_t   *page_texture;   /* ...and its texture then: reloaded is a new page */
        struct tile_slot {
            rubraview_tile_key_t key;
            rubraview_texture_t *texture;
            uint64_t used;
            bool live, failed;
        } slots[96];
        uint64_t               clock;
        rubraview_tile_key_t   asked[128];     /* the last request, so an unchanged view asks nothing */
        size_t                 asked_count;
    } tile_sets[2];
    bool                   tiles_arrived;      /* a tile came in this pass: draw */
    bool                   picker_has_pending;
    rubraview_confirm_t    picker_confirm;
    /* R405.12: a skin's icon pictures (themes.c), read when the skin is applied; `skin_gen` names this reading */
    struct skin_icon { char name[RUBRAVIEW_SKIN_ICON_NAME]; int px; uint8_t *bytes; size_t size; bool bad; } *skin_icons;
    size_t skin_icon_count;
    uint32_t skin_gen;
} app_state_t;


/* Moved from main.c's body and the media run: both files use them. */
enum { FRAME_NOT = 0, FRAME_COPY, FRAME_SAVE, FRAME_EDIT, FRAME_TEXT };   /* FRAME_TEXT: the area's words read (R462) */   /* FRAME_EDIT: saved beside the film, then edited (RV-137) */
/* RV-076: the head of a music file is where its tags and its cover live,
   so a 300 MB record is not read to find out who is singing. */
#define MUSIC_MAX_HEAD_BYTES (4u * 1024u * 1024u)
rubraview_tags_t music_tags_of(rubraview_region_t *region, proven_arena_t *fallback, proven_u8str_view_t path, bool *read);   /* RV-319: media.c */
#define SUBTITLE_MAX_BYTES (2u * 1024u * 1024u)

/* Defined in media.c. */
extern uint32_t g_subs_generation;


/* Moved from main.c: more than one file uses them (RV-163). */
#define SUB_LIST_MAX 16
#define SUB_LIST_ROW 40.0
#define AB_LABEL_W 28.0
#define AB_UNIT_W 14.0
#define FILES_BACKGROUND THEMED(SURFACE_SUNKEN, 0xFF181818u)


/* Moved from main.c: more than one file uses them (RV-163). */
enum {
    PANEL_EXPOSURE = 1, PANEL_BRIGHTNESS, PANEL_CONTRAST, PANEL_SATURATION,
    PANEL_TEMPERATURE, PANEL_TINT, PANEL_BLACK, PANEL_WHITE, PANEL_GAMMA,
    PANEL_BLUR, PANEL_SHARPEN, PANEL_CROP_RATIO, PANEL_RESET, PANEL_APPLY, PANEL_SAVE_COPY, PANEL_SAVE_OVER,
    /* RV-108: the adjust panel's second page, and two more of Export's rows. */
    PANEL_EDIT_PAGE, PANEL_BLUR_KIND, PANEL_SHARPEN_KIND, PANEL_SHARPEN_RADIUS, PANEL_SHARPEN_THRESHOLD,
    PANEL_RESIZE, PANEL_RESIZE_PX, PANEL_CROP_PX, PANEL_TRIM, PANEL_PROGRESSIVE, PANEL_PNG_DEPTH, PANEL_WEBP_LOSSLESS, PANEL_WEBP_EFFORT,
    PANEL_FORMAT, PANEL_QUALITY, PANEL_PNG_LEVEL, PANEL_PRIVACY, PANEL_EXPORT_NOW,
    /* RV-140: Export's rows for what the writers take */
    PANEL_JPEG_SUBSAMPLING, PANEL_JPEG_GREY, PANEL_JPEG_OPTIMISE, PANEL_JPEG_RESTART, PANEL_PNG_FILTER, PANEL_PNG_INTERLACE,
    PANEL_COLOURS, PANEL_DITHER, PANEL_TIFF_COMPRESSION, PANEL_BMP_DEPTH, PANEL_WEBP_NEAR, PANEL_WEBP_ALPHA, PANEL_WEBP_SHARP,
    PANEL_KEEP_DETAILS, PANEL_WEBP_PRESET, PANEL_TARGET_KB, PANEL_TIFF_CMYK,   /* 1.17.0 */
    PANEL_AVIF_CHROMA, PANEL_AVIF_BITS,   /* 1.31.0 */
    PANEL_BATCH_RESIZE, PANEL_BATCH_FILTER, PANEL_BATCH_FORMAT, PANEL_BATCH_GRAY, PANEL_BATCH_RUN,
    /* RV-129 */
    PANEL_BATCH_SIZE_BY, PANEL_BATCH_BOX_H, PANEL_BATCH_LINEAR, PANEL_BATCH_NO_ENLARGE, PANEL_BATCH_SHARPEN,
    PANEL_BATCH_ROTATE, PANEL_BATCH_FLIP, PANEL_BATCH_CROP, PANEL_BATCH_AUTOCROP, PANEL_BATCH_AUTOCOLOUR, PANEL_BATCH_NEGATIVE,
    PANEL_BATCH_EFFECT, PANEL_BATCH_EFFECT_AMOUNT, PANEL_BATCH_CANVAS, PANEL_BATCH_BORDER, PANEL_BATCH_FRAME_COLOUR,
    PANEL_BATCH_MARK, PANEL_BATCH_MARK_CORNER, PANEL_BATCH_MARK_OPACITY, PANEL_BATCH_QUALITY,
    PANEL_BATCH_NAME, PANEL_BATCH_START, PANEL_BATCH_REPLACE, PANEL_BATCH_EXISTS, PANEL_BATCH_KEEP_DATES,
    PANEL_BATCH_RECURSIVE, PANEL_BATCH_SUBFOLDERS, PANEL_BATCH_OUT, PANEL_BATCH_TEST, PANEL_BATCH_SAVE, PANEL_BATCH_LOAD,
    PANEL_BATCH_TEXT, PANEL_BATCH_TEXT_CORNER, PANEL_BATCH_TEXT_SIZE, PANEL_BATCH_TEXT_COLOUR, PANEL_BATCH_DPI,   /* RV-134 */
    PANEL_BATCH_STEPS, PANEL_BATCH_STEPS_FILE, PANEL_STEPS_SAVE, PANEL_STEPS_LOAD,   /* RV-187 */
    /* RV-194: Batch's window and its names window */
    PANEL_BATCH_SHOW_LIST, PANEL_BATCH_OPEN_EDIT, PANEL_BATCH_NAMES, PANEL_BATCH_CLOSE,
    PANEL_NAMES_NAME, PANEL_NAMES_PARENT, PANEL_NAMES_COUNTER, PANEL_NAMES_SIZE, PANEL_NAMES_TAKEN, PANEL_NAMES_TAKEN_FORM,
    PANEL_NAMES_SEP, PANEL_NAMES_BEFORE, PANEL_NAMES_AFTER, PANEL_NAMES_STEP, PANEL_NAMES_DIGITS, PANEL_NAMES_CASE,
    PANEL_NAMES_SPACES, PANEL_NAMES_ADD_REPLACE, PANEL_NAMES_PATTERN, PANEL_NAMES_PREVIEW, PANEL_NAMES_DONE,
    PANEL_NAMES_REPLACE0, PANEL_NAMES_REPLACE7 = PANEL_NAMES_REPLACE0 + 7,
    PANEL_PRINT_TURN, PANEL_PRINT_SIZE, PANEL_PRINT_SCALE, PANEL_PRINT_PLACE, PANEL_PRINT_MARGIN,
    PANEL_PRINT_PER_SHEET, PANEL_PRINT_NOW,
    PANEL_PRINT_PRINTER, PANEL_PRINT_PAPER, PANEL_PRINT_ORIENT, PANEL_PRINT_COPIES, PANEL_PRINT_SHEET, PANEL_PRINT_DIALOG,   /* 1.19.0 */
    PANEL_CONV_FORMAT, PANEL_CONV_METHOD, PANEL_CONV_LEVEL, PANEL_CONV_NOW,
    /* The owner's edit (2026-10-17) */
    PANEL_APPLY_SEL, PANEL_CROP_SEL, PANEL_RESIZE_APPLY, PANEL_TURN_LEFT, PANEL_TURN_RIGHT, PANEL_TURN_OVER, PANEL_MIRROR_H, PANEL_MIRROR_V, PANEL_UNDO, PANEL_REDO, PANEL_STEPS, PANEL_SEL_BOX,
    PANEL_SAVE_ORIGINAL, PANEL_SEL_SHAPE, PANEL_SEL_X, PANEL_SEL_Y, PANEL_SEL_W, PANEL_SEL_H, PANEL_SEL_FEATHER,
    PANEL_SEL_ALL, PANEL_SEL_TYPE,
    PANEL_BAL_R, PANEL_BAL_G, PANEL_BAL_B, PANEL_AUTO_COLOUR, PANEL_EFFECT, PANEL_EFFECT_AMOUNT, PANEL_EFFECT_APPLY, PANEL_COMPARE,
    /* RV-128 */
    PANEL_RESIZE_PRESET, PANEL_RESIZE_LOCK, PANEL_RESIZE_FILTER, PANEL_RESIZE_LINEAR, PANEL_RESIZE_SHARPEN, PANEL_RESIZE_DPI,
    /* RV-133 */
    PANEL_CLS_HERE, PANEL_CLS_COPY, PANEL_CLS_MOVE, PANEL_CLS_CLEAR, PANEL_CLS_SETTINGS,
    /* RV-137: the Edit window's rooms and the change list's buttons */
    PANEL_SP_CURVE, PANEL_SP_SEL, PANEL_SP_CHANGES, PANEL_CHANGES_REMOVE, PANEL_ALL_COPIES, PANEL_ALL_ORIGINALS,
    PANEL_SEL_MODE, PANEL_SEL_COPY, PANEL_EFFECT_GROUP,
    PANEL_PLUGIN, PANEL_PLUGIN_P0, PANEL_PLUGIN_P1, PANEL_PLUGIN_P2, PANEL_PLUGIN_P3,   /* RFC-0007 */
    PANEL_PLUGIN_P4, PANEL_PLUGIN_P5, PANEL_PLUGIN_P6, PANEL_PLUGIN_P7, PANEL_PLUGIN_APPLY,
    PANEL_GMIC_CATEGORY, PANEL_GMIC_FILTER, PANEL_GMIC_TYPE, PANEL_GMIC_APPLY,   /* RFC-0009 C */
    PANEL_FFMPEG_GROUP, PANEL_FFMPEG_FILTER, PANEL_FFMPEG_TYPE, PANEL_FFMPEG_APPLY,   /* RFC-0009 D */
    /* RV-324: Adjust's box, text and mosaic */
    PANEL_MARK_TOOL, PANEL_MARK_SHAPE, PANEL_MARK_FILL, PANEL_MARK_COLOUR, PANEL_MARK_STROKE, PANEL_MARK_OPACITY,
    PANEL_MARK_TEXT, PANEL_MARK_FONT, PANEL_MARK_SIZE, PANEL_MARK_BOLD, PANEL_MARK_BACK, PANEL_MARK_BLOCK, PANEL_MARK_APPLY, PANEL_MARK_DONE, PANEL_MARK_REMOVE,
    PANEL_MARK_ITALIC, PANEL_MARK_OUTLINE, PANEL_MARK_LINE, PANEL_MARK_LINE_COLOUR, PANEL_MARK_SMOOTH,   /* RV-330 */
    PANEL_GMIC_P0 = 800,       /* + the parameter's row, below PANEL_FFMPEG_P0 */
    PANEL_FFMPEG_P0 = 850,     /* + the option's row, below PANEL_CLS_FOLDER */
    PANEL_CLS_FOLDER = 900,    /* + 1 .. 9: a curation folder's row */
    PANEL_STEP_FIRST = 1000,   /* the undo list's rows: PANEL_STEP_FIRST + how many steps are in force */
};
enum { EDIT_TAB_ADJUST = 0, EDIT_TAB_EFFECTS, EDIT_TAB_SIZE, EDIT_TAB_EDITS, EDIT_TABS };   /* RV-188 */
#define PANEL_GMIC_ROWS 24   /* parameters shown; the rest run at their defaults */
typedef struct gmic_list_job {
    HANDLE thread;
    volatile LONG done;
    rubraview_window_t *wake;
    char exe[520], out[600];
    bool ok;
    char said[512];
    /* RV-186: where it is, for the settings' line — 1 fetching, 2 listing; when each began; how long each took */
    volatile LONG step;
    double started, step_started, took[2];
    double last_wake;
} gmic_list_job_t;
/* RV-186: "step 2 of 2: listing the filters, 1:12 (about 60 %)", the percentage from the last run's times */
size_t gmic_list_progress(char *buffer, size_t capacity, const app_state_t *app);
/* RV-186: the list made, as text beside the settings, opened in a viewer of its own */
void gmic_list_show(app_state_t *app);
void new_window_open(app_state_t *app, proven_u8str_view_t path);
void new_window_browse(app_state_t *app, proven_u8str_view_t dir);
#define PANEL_FFMPEG_ROWS 24   /* options shown; the rest keep FFmpeg's defaults */
typedef struct batch_tokens {
    const char *v[64];
    size_t      n;
    char        store[8192];
    size_t      used;
} batch_tokens_t;
#define SETTINGS_ACCENT      THEMED(WARNING, 0xFFE0B46Au)   /* headings: warm, so that blue means "press it" (owner, 2026-10-17) */

/* Shared variables, defined in the file that owns them. */
extern rubraview_ffilter_catalog_t g_ffm;
extern rubraview_gmic_catalog_t g_gmic;
extern char g_gmic_exe[520];
extern gmic_list_job_t *g_gmic_job;
extern const char *g_gmic_list_why;
extern char g_gmic_where[520];
extern size_t g_plugin_count;
extern char g_plugin_folder[520];
extern _Thread_local const char *g_plugin_why;
extern rubraview_plugin_t g_plugins[RUBRAVIEW_PLUGIN_MAX];


/* Moved from main.c: more than one file uses them (RV-163). */
enum { PF_NONE = 0, PF_TITLE, PF_MENU, PF_NAME, PF_LIST, PF_BUTTONS };
#define PICKER_CRUMB_HEIGHT 48.0
#define PICKER_HEADER_HEIGHT PICKER_CRUMB_HEIGHT
#define PICKER_TOOL_HEIGHT 48.0     /* RV-317: two-row touch header (48 + 48) */
#define PICKER_NAV_W 44.0           /* RV-317: refresh, back, up and forward at the path bar's left, touch width */
#define PICKER_STRIP_ARROW_W 38.0   /* RV-317: left/right scroll arrows on overflowing strips */
#define PICKER_PATH_EDIT_W 44.0     /* R364: the Edit path button, a pen, right after Back/Up/Forward */
#define PICKER_TICKED_TINT THEMED(ACCENT, 0x502E7BD6u)   /* R364: a ticked row not under the focus (the check box's blue, faint) */
#define PICKER_DETAIL_ROW 30.0
#define PICKER_HBAR 16.0   /* R393: the sideways scroll bar's room, over the bottom's buttons */
#define PICKER_DETAIL_HEAD 26.0   /* the line naming the columns */
#define PICKER_HEAD_CHECK_ROOM 30.0   /* 1.23.0: the heads' check box, before Name */
#define PICKER_TILE 160.0
#define PICKER_TILE_WIDE 230.0
typedef struct picker_bar_item { proven_u8str_view_t label, path; bool favorite; } picker_bar_item_t;
#define PICKER_ACTION_HEIGHT 64.0   /* two rows: the buttons (42), then what is picked (22) */
#define PICKER_DOUBLE_TAP 0.45      /* RV-213: seconds between two taps that open */
#define PICKER_BUTTON_ROW 42.0      /* matches top toolbar button height (36 + 6 pad) */
typedef enum picker_button {
    PICKER_BTN_OPEN = 0,     /* 1.23.0: what is picked, or the one with the focus */
    PICKER_BTN_INDIVIDUAL,
    PICKER_BTN_RANGE,
    PICKER_BTN_SAME_TYPE,
    PICKER_BTN_MEDIA,        /* 1.22.0: the pictures, films, music and text here, picked at once or let go */
    PICKER_BTN_EXTENSION,
    PICKER_BTN_PLAYLIST,
    PICKER_BTN_RECYCLE,
    PICKER_BTN_MOVE,
    PICKER_BTN_COPY,
    PICKER_BTN_CLEAR,
    PICKER_BTN_VIEW,         /* D-110: tiles or details */
    PICKER_BTN_CANCEL,       /* 1.25.0: back to what was on screen before */
    PICKER_BTN_EXTRACT,      /* RV-207: the picked archives, or what is picked inside one, the way Settings says */
    PICKER_BTN_COMPRESS,     /* RV-207: the picked files and folders, through the Compress box */
    PICKER_BTN_WINDOWS,      /* RV-314: choosing: Windows' own window instead */
    PICKER_BTN_NEWFOLDER,    /* RV-327 (owner, 2026-11-27: "파일 브라우저 아래의 기능 버튼에 새 폴더") */
    PICKER_BTN_RENAME,       /* Rename single selected/focused item */
    PICKER_BTN_COUNT,
} picker_button_t;

static const char *const PICKER_BUTTON_LABEL[PICKER_BTN_COUNT] = {
    N_("Open"), N_("Individual"), N_("Range"), N_("Same type"), N_("Media"), N_("Change ext"),
    N_("Playlist"), N_("Recycle"), N_("Move to"), N_("Copy to"), N_("Deselect all"), N_("Details"), N_("Cancel"),
    N_("Extract"), N_("Compress"), N_("Windows' window"), N_("New folder"), N_("Rename"),
};
/* RV-207 (owner: "파일 관리자를 더 중심적인 기능으로"): the list, the archiver, the file moves, then Cancel and Open */
static const picker_button_t PICKER_BOTTOM[] = { PICKER_BTN_PLAYLIST, PICKER_BTN_EXTRACT, PICKER_BTN_COMPRESS, PICKER_BTN_RENAME,
                                                 PICKER_BTN_RECYCLE, PICKER_BTN_MOVE, PICKER_BTN_COPY, PICKER_BTN_NEWFOLDER,
                                                 PICKER_BTN_CANCEL, PICKER_BTN_OPEN };
#define PICKER_BOTTOM_COUNT ((int32_t)(sizeof(PICKER_BOTTOM) / sizeof(PICKER_BOTTOM[0])))
#define PICKER_CRUMB_START (8.0 + (double)PICKER_NAV_COUNT * (PICKER_NAV_W + 4.0) + 6.0)
enum { PICKER_NAV_REFRESH = 0, PICKER_NAV_BACK, PICKER_NAV_UP, PICKER_NAV_FORWARD, PICKER_NAV_COUNT };   /* R386 */
enum { PICKER_TOOL_ALL = 0,   /* All/None: its check box alone, first (R387) */
       PICKER_TOOL_FIT,       /* R394: every column sized, Name the rest of the window */
       PICKER_TOOL_SELECT,    /* RV-317: 2-step selection chooser */
       PICKER_TOOL_FAVS,      /* R387: [star | book]: this folder a favourite or not | the Favourites + Places popup (RV-317) */
       PICKER_TOOL_SORT,      /* RV-317 / R346: sort column chooser */
       PICKER_TOOL_SORT_DIR,  /* R346: ascending/descending arrow toggle */
       PICKER_TOOL_VIEW,      /* RV-317: unified view layout + file filter chooser */
       PICKER_TOOL_FIRST,     /* R387: [Folders | Files], which come first; the lit half is the one */
       PICKER_TOOL_FILTER,    /* RV-317: filter field (omitted inside a book) */
       PICKER_TOOL_COUNT };
enum {
    FILES_PREVIEW_NONE = 0,   /* nothing asked for yet */
    FILES_PREVIEW_SHOWN,
    FILES_PREVIEW_FAILED,     /* it could not be read or is not a picture */
    FILES_PREVIEW_FAR,        /* deep in a solid archive: read only when it is opened */
    FILES_PREVIEW_MEDIA,      /* a film or a sound */
    FILES_PREVIEW_BOOK,       /* a comic book or archive row in the list */
};


/* Moved from main.c: more than one file uses them (RV-163). */
enum { SHELL_DONE = 0, SHELL_FAILED = 1, SHELL_DONE_NO_PARTS = 3, SHELL_DONE_REFUSED = 4, SHELL_DONE_STORE = 5,
       SHELL_THUMBS = 100 };   /* RV-339: --register-thumbs done: 100 + given * 10 + left to others */
typedef enum { SHELL_PART_LEAVE = 0, SHELL_PART_APPLY, SHELL_PART_REMOVE } shell_part_t;

/* Shared variables, defined in the file that owns them. */
extern const char *const LANG_PACKS[];


/* Moved from main.c: more than one file uses them (RV-163). */
enum { DETAILS_NONE = 0, DETAILS_IN_FILE, DETAILS_TXT, DETAILS_FAILED };
#define TEXT_KEEP_BLOCKS 400                   /* laid-out paragraphs kept round the view */
typedef struct text_page {
    int32_t page;                      /* the page it is */
    proven_u8str_view_t key;                       /* its path, for the place kept (malloc'd) */
    char *source;                      /* the file's text, cleaned (§2.3) */
    size_t source_len;
    rubraview_textenc_t enc;
    bool enc_by_hand;
    rubraview_text_view_t view;
    int built_breaks;                  /* what the view was built with */
    bool built_trim;
    bool built_headings;   /* RV-123 */
    rubraview_text_block_t **blocks;   /* per paragraph, NULL until laid out */
    /* 1.25.0 (owner, 2026-10-20: "한줄로 ... 전체가 다 개행이 안되게"): a piece joined to the one before begins with that
       one's last line, so the run flows on; how many bytes it carries (TEXT_CARRY_UNKNOWN until worked out) */
    size_t *carry;
    double *heights;                   /* per paragraph: measured, or guessed until it is */
    double *tops;                      /* where each begins; `total` is where the last ends */
    bool tops_dirty;
    double total;
    size_t laid_out;                   /* blocks alive */
    /* what the blocks were laid out for */
    double lay_width, lay_size, lay_spacing;
    bool lay_wrap;
    uint64_t lay_family;
    /* where the view is: a paragraph and how far into it, so heights
       measured above or below do not move what is being read */
    size_t anchor;
    double anchor_dy;
    double view_h;
    double x_scroll;                   /* no wrap: how far to the right */
    /* auto-scroll (§5): smooth, by pixels; its speed in lines a minute */
    bool autoscroll;
    double press_x, press_y;   /* where the last press on the text was: a click in the middle is auto-scroll */
    double autoscroll_last;
    double autoscroll_carry;
    double autoscroll_frame;   /* the frame begun last that it moved for (smooth kind) */
    /* the selection, in the view's text: from `sel_a` to `sel_b` */
    bool selecting;
    size_t sel_a, sel_b;
    /* find */
    char find[256];
    size_t find_len;
    size_t match_at, match_len;
    bool match;
    /* drawing, for the pointer */
    double col_x, col_w, top_pad;
} text_page_t;
#define TEXT_CARRY_UNKNOWN ((size_t)-1)

/* Shared variables, defined in the file that owns them. */
extern size_t         g_launch_count;
extern int32_t        g_launch_page;
extern const proven_u8str_view_t *g_launch_paths;
extern rubraview_shell_verb_t g_launch_verb;
extern bool           g_launch_whole;



/* Moved from main.c: more than one file uses them (RV-163). */
#define TITLEBAR_ON THEMED(SELECTION, 0xFF2D4A6Eu)   /* 1.25.0: the ground of a title bar or widget button that is on */
typedef rubraview_picker_cols_t picker_columns_t;
#define SUBBOX_BUTTON 30.0
#define SUBBOX_GAP 4.0

/* Shared variables, defined in the file that owns them. */
extern const app_state_t *g_caption_app;
extern double g_col_w[RUBRAVIEW_PICKER_SORT_COUNT];


/* Moved from main.c: more than one file uses them (RV-163). */
enum { RENAME_BTN_OK = 1, RENAME_BTN_CANCEL, RENAME_BTN_BROWSE, RENAME_BTN_BACK, RENAME_BTN_EYE /* D-262 */, RENAME_BTN_COPY /* RV-317 */ };


/* Shared variables, defined in the file that owns them. */
extern bool g_conv_is_7z;
extern bool g_edit_page_two;


/* Moved from main.c: more than one file uses them (RV-163). */
#define TILE_SETS 2

/* The loop's clock (D-198): kept by wWinMain, seen only by frame_tick. */
typedef struct frame_clock {
    double   last_busy_seconds;
    double   last_idle_frame_seconds;
    uint64_t last_scene_signature;   /* the settled screen last drawn (see scene_signature) */
    double   last_render_seconds;
    double   last_input_seconds;
    int32_t  input_passes;   /* RV-262: passes left that draw whatever the summary says, after an input */
    int32_t  trail_frames;   /* the late-frame watch: frames drawn again after the last change, a frame apart */
} frame_clock_t;

/* ---- functions called across files ---- */
rubraview_pal_rect_t ab_box_button(const app_state_t *app, int32_t which);
rubraview_pal_rect_t ab_box_rect(const app_state_t *app);
void ab_edit_begin(app_state_t *app);
void ab_edit_close(app_state_t *app);
void ab_edit_goto(app_state_t *app, int32_t side, int32_t part);
bool ab_edit_handle_key(app_state_t *app, rubraview_key_combo_t combo);
void ab_edit_take(app_state_t *app, int32_t f);
void ab_edit_text_typed(app_state_t *app, proven_u8str_view_t text);
proven_u8str_view_t ab_part(const app_state_t *app, int32_t side, int32_t part);
rubraview_pal_rect_t ab_part_rect(const app_state_t *app, int32_t side, int32_t part);
rubraview_action_facts_t action_facts(const app_state_t *app);
void address_begin(app_state_t *app);
void address_typed(app_state_t *app);
bool net_place_reach(app_state_t *app, proven_u8str_view_t path);   /* RV-326 */
bool net_place_said(app_state_t *app, rubraview_net_reach_t reached, const char *why);   /* RV-392 */
bool net_place_sign_in(app_state_t *app, proven_u8str_view_t path);   /* RV-392 (R437.6) */
rvfb_fs_vtable_t rubraview_fb_fs(app_state_t *app);                 /* RV-390 */
void picker_new_folder_typed(app_state_t *app);   /* RV-327 */
proven_u8str_view_t adjust_row_text(const app_state_t *app, const rubraview_panel_row_t *row, proven_mem_mut_t buffer_view);
int anim_end_mode(const app_state_t *app);
bool anim_plays(const app_state_t *app);
void animation_prepare(app_state_t *app);
void animation_tick(app_state_t *app, double dt);
void app_end(app_state_t *app);
proven_u8str_view_t app_keep(app_state_t *app, proven_u8str_view_t text);
bool app_start(app_state_t *app, rubraview_mem_t *mem);
void app_wait_begin(app_state_t *app, const char *prefix, proven_u8str_view_t path);
void app_wait_update(app_state_t *app, const char *prefix, proven_u8str_view_t path);
void app_wait_end(app_state_t *app);
void append_arg(char *buf, size_t cap, size_t *pos, proven_u8str_view_t text);
void append_arg_cstr(char *buf, size_t cap, size_t *pos, const char *text);
void append_number(char *buf, size_t cap, size_t *pos, size_t value);
void append_text(char *buf, size_t cap, size_t *pos, const char *text);
void apply_all_begin(app_state_t *app);
void apply_all_originals(app_state_t *app);
void apply_all_poll(app_state_t *app, bool quitting);
void apply_all_start(app_state_t *app, apply_all_job_t *job);
void apply_all_typed(app_state_t *app);
void apply_intent(app_state_t *app, rubraview_pointer_intent_t intent);
void arc_ask_clear(app_state_t *app);
bool arc_ask_key(app_state_t *app, rubraview_key_combo_t combo);
void arc_delete_ask(app_state_t *app, bool purge);   /* RV-212 */
bool arc_ask_press(app_state_t *app, double x, double y);
enum { ARC_DEL_PAGE = 1, ARC_DEL_WHOLE, ARC_DEL_CANCEL };
rubraview_arcedit_target_t arc_convert_target(const app_state_t *app);
void arc_edit_on_page(app_state_t *app, rubraview_arcedit_op_t op, const char *name);
void arc_edit_request(app_state_t *app, rubraview_arcedit_op_t op, size_t entry, const char *name, proven_mem_mut_t data_view);
void arc_edit_start(app_state_t *app, rubraview_arcedit_target_t target);
void arc_job_poll(app_state_t *app, bool quitting);
bool arc_temp_path(char *dst, size_t cap, const char *tag, proven_u8str_view_t leaf);
void archive_names_reread(app_state_t *app, rubraview_codepage_t codepage);
void arena_refill(app_state_t *app);
void aspect_refresh(app_state_t *app);
bool at_real_size(const app_state_t *app);
void audio_chain_update(app_state_t *app);
void audio_track_set(app_state_t *app, int32_t next);
void batch_save_or_load(app_state_t *app, bool saving);
proven_u8str_view_t batch_text(app_state_t *app);
void batch_tokens(const struct batch_ui *b, batch_tokens_t *tk);
/* RV-187: the steps in Edit written where Batch reads them (batch-steps.rvsteps beside the settings); false when none */
bool batch_steps_write(app_state_t *app);
proven_u8str_view_t batch_steps_path(app_state_t *app);
/* RV-187: Edit's steps saved to a .rvsteps file, or loaded from one (each G'MIC, plug-in and FFmpeg step named) */
void edit_steps_save_or_load(app_state_t *app, bool saving);
void edit_steps_say_programs(app_state_t *app, const rubraview_edit_steps_t *steps);
/* RV-194: Batch and its names in windows of their own */
void batch_window_toggle(app_state_t *app, bool from_explorer);
void panel_button(app_state_t *app, int32_t index);
void batch_window_close(app_state_t *app);
void batch_refresh(app_state_t *app);
size_t batch_pump(app_state_t *app);
void draw_batch_window(app_state_t *app);
void batch_after(app_state_t *app, int32_t what);
void owned_panel_in(app_state_t *app, int which);
void owned_panel_out(app_state_t *app);
bool owned_panel_active(void);
bool owned_panel_relayout(app_state_t *app);
void names_window_open(app_state_t *app);
void names_window_close(app_state_t *app);
void names_panel_build(app_state_t *app);
const char *names_choice_word(int32_t id, int32_t index);
void draw_names_preview(app_state_t *app, double win_w, double win_h, double dpi);
void batch_compose_name(app_state_t *app);
void batch_replaces_pack(struct batch_ui *b);
size_t batch_list_pictures(app_state_t *app, proven_u8str_view_t *out, size_t cap, size_t *total);
int64_t batch_taken_of(proven_arena_t *arena, proven_u8str_view_t path);
void batch_preview_files(app_state_t *app);
proven_u8str_view_t batch_preview_name(app_state_t *app, size_t i, proven_arena_t *arena);
void batch_type_begin(app_state_t *app, int32_t id);
enum { BATCH_TYPING_VALUE = -1, NAMES_TYPING_VALUE = -2 };   /* RV-200: app->batch_typing for a typed slider value */
void batch_typed(app_state_t *app);
void bgm_close(app_state_t *app);
void bgm_do(app_state_t *app, rubraview_bgm_action_t action);
bool bgm_pause_for_sound(const app_state_t *app);
void bgm_tick(app_state_t *app);
void box_drag_motion(app_state_t *app, double x, double y);
double box_opacity(const app_state_t *app, const rubraview_box_t *box);
bool box_press(app_state_t *app, double x, double y);
void box_release(app_state_t *app, double x, double y);
bool box_wheel_opacity(app_state_t *app, double x, double y, double notches, uint32_t modifiers);
void boxes_apply_size(app_state_t *app);
void boxes_place(app_state_t *app);
void build_slides(app_state_t *app);
size_t bytes_scaled(size_t n, size_t k, size_t extra);
void changes_remove_checked(app_state_t *app);
void chooser_close(app_state_t *app);
bool chooser_key(app_state_t *app, int where, rubraview_key_combo_t combo);
double chooser_main_x(app_state_t *app);
double chooser_main_y(app_state_t *app);
void chooser_open_listext(app_state_t *app, int where, double x, double y, double above_y);
void chooser_open_listsort(app_state_t *app, int where, double x, double y, double above_y, bool pages);
void chooser_open_panel(app_state_t *app, int32_t which, int32_t row, double x, double y, double above_y);
void chooser_open_setting(app_state_t *app);
void chooser_open_shape(app_state_t *app, int where, double x, double y, double above_y);
void chooser_open_pickext(app_state_t *app, double x, double y, double above_y);   /* RV-204 */
void chooser_open_sort(app_state_t *app, double x, double y, double above_y);
void chooser_open_picker_select(app_state_t *app, double x, double y, double above_y);
void chooser_open_picker_view(app_state_t *app, double x, double y, double above_y);
bool chooser_open_tile(app_state_t *app, proven_u8str_view_t action, double x, double y, double above_y);
bool chooser_press(app_state_t *app, int where, double x, double y);
bool chooser_wheel(app_state_t *app, int where, double notches);
bool chooser_wheel_tile(app_state_t *app, proven_u8str_view_t action, double notches);
void chrome_hide(app_state_t *app, bool hide);
void classify_build(app_state_t *app);
void classify_mark(app_state_t *app, int32_t digit);
bool classify_press(app_state_t *app, double px, double py);
void classify_toggle(app_state_t *app);
double content_top(const app_state_t *app);   /* RV-195: the pinned title bar's height, else 0 */
rubraview_composition_t compose_view(app_state_t *app, const rubraview_spread_t *spread,
                                            const rubraview_page_size_t *left, const rubraview_page_size_t *right,
                                            double win_w, double win_h);
void console_line(const char *text);
proven_u8str_view_t crop_button_label(const app_state_t *app);
bool crop_point_to_image(app_state_t *app, double px, double py, int32_t *out_x, int32_t *out_y);
void crop_shown_again(app_state_t *app);
void ctx_close(app_state_t *app);
void ctx_open_at(app_state_t *app, double x, double y);
proven_u8str_view_t cue_audio_path(proven_arena_t *arena, proven_u8str_view_t cue_path);   /* any thread */
bool cue_step(app_state_t *app, int direction);
bool curation_has_numbers(const app_state_t *app);
proven_u8str_view_t current_file_path(app_state_t *app);
int32_t current_page_index(const app_state_t *app);
void curve_widget_drag(app_state_t *app, double px, double py);
bool curve_widget_press(app_state_t *app, double px, double py, bool remove);
rubraview_pal_rect_t curve_widget_rect(const app_state_t *app);
bool details_beside(proven_arena_t *arena, proven_u8str_view_t picture, rubraview_details_src_t *out, proven_u8str_view_t *out_path);
int details_keep(proven_u8str_view_t source, proven_u8str_view_t written, proven_u8str_view_t named, rubraview_export_format_t format,
                        const rubraview_export_options_t *options);
void dispatch_key(app_state_t *app, rubraview_key_combo_t combo);
rubraview_key_mode_t key_mode(const app_state_t *app);   /* RV-184: what is on screen, for the keys */
void keymap_table_refresh(app_state_t *app);              /* RV-184: the Keys table's rows */
bool drain_one_pending_decode(app_state_t *app);
void draw_ab_edit_box(app_state_t *app, double win_w, double win_h, double dpi);
void draw_box(app_state_t *app, const rubraview_box_t *box, const rubraview_tile_metrics_t *metrics,
                     const char *const *captions, int32_t caption_count,
                     const rubraview_menu_state_t *menu);
void draw_box_grip(app_state_t *app, const rubraview_box_t *box, const rubraview_tile_metrics_t *metrics,
                          uint32_t fill, uint32_t border);
void draw_chooser(app_state_t *app, rubraview_renderer_t *r, int where, double px, double py);
void draw_chrome(app_state_t *app, double win_w, double win_h);
void draw_chrome_answers(app_state_t *app, double win_w, double win_h);
void draw_crop_overlay(app_state_t *app);
void draw_ctxmenu(app_state_t *app);
void draw_ctxmenu_on(app_state_t *app, rubraview_renderer_t *r, double px, double py);
void draw_curve_widget(app_state_t *app);
void draw_edge_nav(app_state_t *app, double win_w, double win_h);
void draw_edit_preview(app_state_t *app);
void draw_edit_window(app_state_t *app);
void draw_eqwin(app_state_t *app, double win_w, double win_h);
void draw_favwin(app_state_t *app, double win_w, double win_h);
void draw_files_window(app_state_t *app);
void draw_fontpick_window(app_state_t *app);
void draw_help_window(app_state_t *app);
void draw_hint(app_state_t *app, double win_w, double win_h);
void draw_info_window(app_state_t *app);
void draw_list_bar(app_state_t *app, rubraview_renderer_t *rr, const rubraview_listwin_t *lw, double px, double py);
void draw_list_drop_line(app_state_t *app, rubraview_renderer_t *rr, const rubraview_listwin_t *lw, bool in_files);
void draw_list_row_parts(app_state_t *app, rubraview_renderer_t *rr, const rubraview_listwin_t *lw, size_t i, size_t count,
                                double px, double py, size_t page);
void draw_list_tools(app_state_t *app, rubraview_renderer_t *rr, const rubraview_listwin_t *lw, double px, double py, bool in_files);
void draw_listwin(app_state_t *app, double win_w, double win_h);
void draw_mini_window(app_state_t *app);
void draw_music_backdrop(app_state_t *app, int32_t win_w, int32_t win_h);
void draw_music_extras(app_state_t *app, int32_t win_w, int32_t win_h, double words_more);
double draw_music_words(app_state_t *app, int32_t win_w, int32_t win_h);
void draw_notice(app_state_t *app, double win_w, double win_h, double chrome_dpi);
void draw_outlined_text(rubraview_renderer_t *renderer, proven_u8str_view_t text, rubraview_pal_rect_t rect,
                               double size, double outline, uint32_t argb);
void draw_outlined_text_aligned(rubraview_renderer_t *renderer, proven_u8str_view_t text, rubraview_pal_rect_t rect,
                                       double size, double outline, uint32_t argb, rubraview_text_align_t align);
void draw_page_tiles(app_state_t *app, int which, int32_t index, const app_page_t *page,
                            rubraview_mat3x2_t place, double scale, int32_t win_w, int32_t win_h,
                            double opacity, rubraview_interpolation_t interp);
void draw_panel(app_state_t *app);
void draw_panel_of(app_state_t *app, const rubraview_panel_t *panel, bool numbers);
void draw_picker_check(app_state_t *app, size_t index, double win_w, double dpi);
void draw_print_preview(app_state_t *app);
void draw_px_edit_box(app_state_t *app, int32_t host, double win_w, double win_h, double dpi);
bool px_has_keys(const app_state_t *app);
void px_edit_ok(app_state_t *app);
void px_edit_cancel(app_state_t *app);
void draw_recentwin(app_state_t *app, double win_w, double win_h);
void draw_rename_box(app_state_t *app, int32_t host, double win_w, double win_h, double dpi);
int32_t card_kind_now(const app_state_t *app);
const char *card_kind_key(int32_t kind);
bool rename_has_keys(const app_state_t *app);
bool rename_has_keys_in(const app_state_t *app, int32_t host);
void card_close_keep(app_state_t *app);
bool card_motion(app_state_t *app, int32_t host, double x, double y);
bool card_release(app_state_t *app, int32_t host);
double draw_card_frame(app_state_t *app, rubraview_pal_rect_t c, const char *title, const char *hint, bool focused, double dpi);
void draw_card_buttons(app_state_t *app, rubraview_pal_rect_t c, const char *const *words, int32_t n, rubraview_pal_rect_t *out, double dpi);
rubraview_cursor_shape_t card_cursor_for_part(int32_t part);
rubraview_cursor_shape_t card_hover_cursor(const app_state_t *app, int32_t host, double x, double y);
void draw_editbar_grip(rubraview_renderer_t *r, rubraview_pal_rect_t grip, bool hovered, bool dragging, double dpi);
void draw_editbar_button(rubraview_renderer_t *r, rubraview_pal_rect_t b, int style, uint32_t icon, const char *fallback,
                         const char *word, bool hovered, bool active, double dpi);
void number_card_begin(app_state_t *app, int32_t target);
void volume_set(app_state_t *app, double percent);
void number_typed(app_state_t *app);
bool ab_card_press(app_state_t *app, double x, double y);
bool ab_has_keys(const app_state_t *app);
void progress_show(app_state_t *app, const progress_view_t *view);
void progress_end(app_state_t *app, int32_t source);
void draw_progress_card(app_state_t *app, double win_w, double win_h, double dpi);
bool progress_card_press(app_state_t *app, double x, double y);
void card_watch(app_state_t *app);
void draw_seekfan(app_state_t *app, rubraview_renderer_t *r, bool detached);
void draw_settings_window(app_state_t *app);
void draw_slidepop(app_state_t *app);
void draw_spread(app_state_t *app, size_t spread_index, double opacity,
                        int32_t win_w, int32_t win_h);
void draw_strip(app_state_t *app, int32_t win_w, int32_t win_h);
void draw_strip_button(app_state_t *app, rubraview_renderer_t *r, rubraview_pal_rect_t tile, int32_t i,
                              const rubraview_action_facts_t *facts, bool hovered, uint32_t fill, uint32_t border);
void draw_strip_head(app_state_t *app, rubraview_renderer_t *r, const rubraview_toolbox_layout_t *l,
                            double ox, double oy, int32_t hovered, double opacity);
void draw_subs_window(app_state_t *app);
void draw_subtitle(app_state_t *app, int32_t win_w, int32_t win_h);
void draw_text_page(app_state_t *app, int32_t win_w, int32_t win_h);
void draw_text_weight(app_state_t *app, proven_u8str_view_t text, rubraview_pal_rect_t r, double size, uint32_t argb, bool bold);
void draw_titlebar(app_state_t *app, double win_w);
void draw_titlebar_menu(app_state_t *app, double win_w);   /* RV-321 */
proven_u8str_view_t action_first_key(const app_state_t *app, proven_u8str_view_t action, char *buffer, size_t capacity);
void draw_toolbox_window(app_state_t *app);
rubraview_edgenav_t edge_nav_layout(app_state_t *app, double view_w);
rubraview_edge_side_t edge_nav_side(app_state_t *app, double x, double y);
bool edge_column_shown(app_state_t *app);   /* RV-206 */
bool edit_apply_pending(app_state_t *app, bool say);
void edit_auto_colour(app_state_t *app);
void edit_copy_area(app_state_t *app);
void edit_crop_to_selection(app_state_t *app);
void edit_cur_size(const app_state_t *app, int32_t *w, int32_t *h);
bool edit_denies(proven_u8str_view_t action);
void edit_effect_apply(app_state_t *app);
void edit_live_close(app_state_t *app);
void edit_live_update(app_state_t *app, int32_t kind);
bool edit_panel_open(const app_state_t *app);
rubraview_edit_step_t edit_pending(const app_state_t *app);
void edit_plugin_apply(app_state_t *app);
void edit_preview_close(app_state_t *app);
void edit_preview_open(app_state_t *app);
void edit_preview_update(app_state_t *app);
size_t edit_pump(app_state_t *app);
void edit_resize_apply(app_state_t *app);
void edit_save_over(app_state_t *app);
void edit_sel_apply_row(app_state_t *app, int32_t index);
void edit_sel_sync(app_state_t *app);
void edit_sel_toggle(app_state_t *app);
bool edit_side_press(app_state_t *app, double px, double py);
void edit_steps_changed(app_state_t *app);
void edit_steps_toggle(app_state_t *app);
void edit_undo(app_state_t *app, bool redo);
void edit_value_typed(app_state_t *app);
bool panel_type_value_at(app_state_t *app, double px, double py);   /* RV-200 */
void edit_values_fresh(app_state_t *app);
bool edit_view_rect(app_state_t *app, rubraview_pal_rect_t *out, double *out_scale, bool *changed);
rubraview_orientation_t view_orientation(const app_state_t *app);   /* RV-265: the view's turn, none while Edit is open */
void view_orientation_follow_edit(app_state_t *app);                /* RV-265: once a pass */
void edit_turn_apply(app_state_t *app, int32_t kind, int32_t value);
rubraview_edit_session_t edit_whole(const app_state_t *app);
void edit_window_close(app_state_t *app);
void edit_window_layout(app_state_t *app);
void edit_window_show(app_state_t *app);
const char *effect_word(int32_t e);
app_page_t *ensure_page_loaded(app_state_t *app, int32_t index);
bool source_pooled(const app_state_t *app);   /* RV-398 */
bool page_pooled(const app_state_t *app, size_t index);
app_page_t *ensure_page_loaded_how(app_state_t *app, int32_t index, bool on_screen);
double eq_band_db(const app_state_t *app, size_t band);
proven_u8str_view_t eq_band_key(size_t band);
proven_u8str_view_t eq_preset_label(int preset);
int eq_preset_now(const app_state_t *app);
void eq_shown_gains(const app_state_t *app, float *out);
bool eqwin_press(app_state_t *app, double x, double y, bool right);
void eqwin_set_band(app_state_t *app, size_t band, double db);
void eqwin_toggle(app_state_t *app);
bool eqwin_wheel(app_state_t *app, double x, double y, double delta);
bool export_more_apply(rubraview_export_options_t *o, int32_t id, double v);
void export_more_rows(rubraview_panel_t *pn, const rubraview_export_options_t *o, uint32_t rows);
void ext_switch(app_state_t *app, int32_t row);
void favorite_rename_begin(app_state_t *app, size_t index);
void favorite_rename_commit(app_state_t *app);
bool favorite_toggle_path(app_state_t *app, proven_u8str_view_t path);
rubraview_favorites_result_t favorites_change(app_state_t *app, const rubraview_favorites_change_t *change);
void favorites_read_locked(app_state_t *app);
bool favorite_remove_at(app_state_t *app, size_t index);
bool favorite_move_to(app_state_t *app, size_t index, size_t to);
void picker_activate_file(app_state_t *app, proven_u8str_view_t path);
void favorites_reload(app_state_t *app);
bool favorite_is_folder(app_state_t *app, proven_u8str_view_t path);
bool favorite_reach(app_state_t *app, proven_u8str_view_t path);
void favorite_learn_kind(app_state_t *app, proven_u8str_view_t path, bool folder); /* R402.2 */
bool favorites_grouped(app_state_t *app);
void favorites_add_picked(app_state_t *app);
size_t favpop_picked_files(const app_state_t *app, size_t *out, size_t cap);
void favwin_build(app_state_t *app);
void favwin_motion(app_state_t *app, double x, double y);
bool favwin_press(app_state_t *app, double x, double y, uint32_t modifiers);
bool favwin_key(app_state_t *app, rubraview_key_combo_t combo);
bool favwin_release(app_state_t *app);
void favwin_toggle(app_state_t *app);
bool ffmpeg_button(app_state_t *app, int32_t id);
bool ffmpeg_list_ready(void);
bool ffmpeg_row_changed(app_state_t *app, int32_t id, double v);
void ffmpeg_typed(app_state_t *app);
void files_close(app_state_t *app);
proven_u8str_view_t files_fit_text(char *buf, size_t cap, proven_u8str_view_t text, double width, double size);
proven_u8str_view_t fit_text_measured(rubraview_renderer_t *r, char *buf, size_t cap, proven_u8str_view_t text, double width, double size);
void files_go_to(app_state_t *app, int32_t index);
void files_layout(app_state_t *app);
void files_preview_drop(app_state_t *app);
void files_preview_step(app_state_t *app, double now);
size_t files_pump(app_state_t *app);
void files_show(app_state_t *app);
int files_size_text(char *buf, size_t cap, uint64_t bytes);
int32_t files_target(const app_state_t *app);
bool filing_exists(void *ctx, proven_u8str_view_t path);
void filing_put(app_state_t *app, bool moving);
void filing_put_to(app_state_t *app, proven_u8str_view_t dir, bool moving);
void finish_open(app_state_t *app, size_t start_page);
const char *fit_action_of(rubraview_fit_mode_t fit);
void folder_relist(app_state_t *app);
rubraview_sort_mode_t folder_sort_mode(const app_state_t *app, bool *out_ascending);
void fontpick_close(app_state_t *app);
size_t fontpick_pump(app_state_t *app);
void fontpick_reveal(app_state_t *app);
void fontpick_show(app_state_t *app, proven_u8str_view_t section, proven_u8str_view_t key);
void fontpick_show_words(app_state_t *app);   /* RV-330 */
void cpick_toggle(app_state_t *app);           /* RV-331 */
void wallpaper_set(app_state_t *app, int32_t position, bool this_monitor);   /* RV-332 */
void chooser_open_wallpaper(app_state_t *app);   /* RV-332 */
bool cpick_escape(app_state_t *app);
bool cpick_motion(app_state_t *app, double x, double y);
bool cpick_press(app_state_t *app, double x, double y, bool left);
bool cpick_release(app_state_t *app, double x, double y);
void draw_cpick(app_state_t *app);
void edit_mark_font_chosen(app_state_t *app, proven_u8str_view_t family, int32_t weight, bool italic);   /* RV-330 */
void frame_event(app_state_t *app, const rubraview_window_event_t *event);
void frame_fit_boxes(app_state_t *app);
void frame_take(app_state_t *app, const uint8_t *bgra, int32_t width, int32_t height, size_t stride);
void frame_tick(app_state_t *app, frame_clock_t *fc, size_t handled);
bool gmic_button(app_state_t *app, int32_t id);
void gmic_from_settings(app_state_t *app);
void gmic_list_make(app_state_t *app);
void gmic_list_poll(app_state_t *app);
bool gmic_row_changed(app_state_t *app, int32_t id, double v);
const char *gmic_step_name(const rubraview_edit_step_t *step);
void gmic_typed(app_state_t *app);
void go_to_spread(app_state_t *app, size_t index);
void handle_action(app_state_t *app, proven_u8str_view_t action);
bool handle_chrome_click(app_state_t *app, double x, double y);
void handle_drop(app_state_t *app, const rubraview_window_event_t *event);
void hdr_screen_tick(app_state_t *app, double dt);
void draw_sign(rubraview_renderer_t *r, uint32_t icon, const char *letter, rubraview_pal_rect_t box, double size, uint32_t argb);   /* RV-181 */
void listwin_sign_button(app_state_t *app, rubraview_renderer_t *rr, rubraview_rect_t r, uint32_t icon, const char *letter, double size, bool on);
void media_stopped_tick(app_state_t *app);   /* RV-176 */
void help_close(app_state_t *app);
size_t help_pump(app_state_t *app);
void help_show(app_state_t *app);
bool hint_shown(const app_state_t *app);
proven_u8str_view_t hint_with_keys(app_state_t *app, proven_u8str_view_t action, const char *said, char *buffer, size_t capacity);
void history_load(app_state_t *app);
void history_remember(app_state_t *app);
void info_close(app_state_t *app);
void info_local_time(char *buf, size_t cap, int64_t unix_seconds);
size_t info_pump(app_state_t *app);
void info_show(app_state_t *app);
void info_live(app_state_t *app);   /* RV-215 (D-248): the Live rows again */
/* RV-207 (D-252): archwork.c */
bool archwork_busy(const app_state_t *app);
bool archwork_stop(app_state_t *app);
void archwork_poll(app_state_t *app, bool quitting);
void archwork_extract(app_state_t *app, int mode, bool choose_folder);
void archwork_extract_paths(app_state_t *app, const proven_u8str_view_t *paths, size_t count, int mode, bool choose_folder);
void archwork_compress_paths(app_state_t *app, const proven_u8str_view_t *paths, size_t count, bool ask);
/* RV-320: how an extraction ended, for who started it */
typedef struct archwork_told {
    int result;                        /* rubraview_archive_result_t */
    uint32_t written, skipped, failed;
    size_t asked;                      /* names already there, asked in the clashes window */
} archwork_told_t;
bool archwork_extract_into(app_state_t *app, const char *archive, const char *inner, const size_t *only, size_t only_count, const char *dest,
                           void (*told)(app_state_t *app, const archwork_told_t *how, void *ctx), void *ctx);
bool dragout_cut_busy(const app_state_t *app);   /* RV-320: an archive being written again (a move out, an add) */
bool dragout_take_out(app_state_t *app, const char *archive, const proven_u8str_view_t *names, size_t n,
                      void (*told)(app_state_t *app, bool ok, void *ctx), void *ctx);
int archwork_dest_wait_mode(void);   /* RV-320 */
void archwork_extract_inside(app_state_t *app, int mode, bool choose_folder);
bool picker_in_archive(const app_state_t *app);
/* RV-279: Explorer's menu inside Rubraview (explorermenu.c) */
void explorer_targets_page(app_state_t *app);
void explorer_targets_picker(app_state_t *app, size_t index);
void explorer_targets_path(app_state_t *app, proven_u8str_view_t path);
void explorer_targets_list_row(app_state_t *app, size_t row);
bool explorer_rows_shown(const app_state_t *app);
void explorer_apps_begin(app_state_t *app);          /* RV-308: the apps' Windows 11 items asked of the child (once a type) */
size_t explorer_apps_poll(app_state_t *app);         /* their answer taken; 1 when the list changes */
void explorer_apps_run(app_state_t *app, size_t i);  /* one run by the child on the targets */
void explorer_menu_from_list(app_state_t *app, bool classic, rubraview_window_t *window, double x, double y);
void explorer_menu_action(app_state_t *app, bool classic);
bool explorer_shift_click_page(app_state_t *app, double x, double y);
bool explorer_shift_click_picker(app_state_t *app, size_t index, double x, double y);
bool explorer_shift_click_path(app_state_t *app, proven_u8str_view_t path, double x, double y);
bool explorer_shift_click_row(app_state_t *app, size_t row, rubraview_window_t *window, double x, double y);
void explorer_verb_run(app_state_t *app, size_t verb);
/* RV-281: the properties window (propswin.c); where it was asked from, for its Rename */
enum { PROPS_FROM_NONE = 0, PROPS_FROM_PAGE, PROPS_FROM_PICKER, PROPS_FROM_LIST };
void props_show(app_state_t *app, const char *const *paths, size_t count, int32_t origin, size_t origin_index);
void props_close(app_state_t *app);
size_t props_pump(app_state_t *app);
void draw_props_window(app_state_t *app);
void props_action(app_state_t *app);
void props_from_list(app_state_t *app, int32_t origin, size_t index);
void rename_picker_begin(app_state_t *app, size_t at);
void picker_enter_archive(app_state_t *app, proven_u8str_view_t path);
bool picker_read_opens(const app_state_t *app);
bool open_archive_tree(app_state_t *app, proven_u8str_view_t path, bool close_picker);
bool picker_viewer_opens(proven_u8str_view_t name);
bool picker_every_file(const app_state_t *app);
bool shape_waiting(const app_state_t *app, size_t *done, size_t *count, bool *sizes);
void shape_stop(app_state_t *app);
void draw_reading(app_state_t *app, double win_w, double win_h, double dpi);
void picker_toggle_every_file(app_state_t *app);
void picker_open_file(app_state_t *app, proven_u8str_view_t path);
void open_path_or_tree(app_state_t *app, proven_u8str_view_t path);
void picker_leave_archive(app_state_t *app);
bool picker_archive_rel(const app_state_t *app, proven_u8str_view_t path, char *out, size_t cap);
void archwork_compress_quick(app_state_t *app);
void archwork_compress_ask(app_state_t *app);
/* RV-391 (R432): keys of several strokes and their guide card (keycard.c) */
bool keycard_pending(const app_state_t *app);
void keycard_cancel(app_state_t *app);
bool keycard_feed(app_state_t *app, rubraview_key_combo_t combo, bool picker);
bool keycard_key(app_state_t *app, rubraview_key_combo_t combo);
bool keycard_press(app_state_t *app, double x, double y, bool left);
uint64_t keycard_signature(const app_state_t *app);
void draw_keycard(app_state_t *app, double win_w, double win_h, double dpi);
/* RV-296: the folders card (foldercard.c) */
bool foldercard_open(const app_state_t *app);
uint64_t foldercard_signature(const app_state_t *app);
void foldercard_show(app_state_t *app);
void foldercard_close(app_state_t *app);
void foldercard_put_default(app_state_t *app, bool moving);   /* RV-299 */
void foldercard_put_to(app_state_t *app, int row, bool moving);   /* R432 */
proven_u8str_view_t foldercard_default_dir(const app_state_t *app);
bool foldercard_key(app_state_t *app, rubraview_key_combo_t combo);
bool foldercard_text(app_state_t *app, const rubraview_window_event_t *event);
bool foldercard_press(app_state_t *app, double x, double y, bool shift);
bool foldercard_motion(app_state_t *app, double x);
void foldercard_release(app_state_t *app);
void draw_foldercard(app_state_t *app, double win_w, double win_h, double dpi);
/* RV-367 (R403): the window-size card (sizecard.c) */
bool sizecard_open(const app_state_t *app);
void sizecard_show(app_state_t *app);
void sizecard_close(app_state_t *app);
bool sizecard_titlebar_press(app_state_t *app, double x, double y);
uint64_t sizecard_signature(const app_state_t *app);
bool sizecard_press(app_state_t *app, double x, double y);
bool sizecard_motion(app_state_t *app, double x, double y);
bool sizecard_release(app_state_t *app);
bool sizecard_wheel(app_state_t *app, double x, double y, double delta);
bool sizecard_key(app_state_t *app, rubraview_key_combo_t combo);
void draw_sizecard(app_state_t *app, double win_w, double win_h, double dpi);
bool archwork_extract_then(app_state_t *app, const char *archive, const char *inner, const size_t *only, size_t only_count, const char *dest,
                           void (*then)(app_state_t *app, bool ok, void *ctx), void *ctx);   /* RV-295 */
void archwork_pack_choices_taken(app_state_t *app, bool sevenz, int32_t level, int32_t method, bool solid_off, uint64_t split, bool names_hidden);
bool password_plain_only(const app_state_t *app);              /* D-262: the box takes only `!` to `~` */
void rename_take_text(app_state_t *app, proven_u8str_view_t text);
void password_eye_toggle(app_state_t *app);
void archwork_pack_ask_answer(app_state_t *app, bool yes);     /* D-267 */
/* RV-240: where an extraction goes, asked in a card; what to do when it is done */
void archwork_password_typed(app_state_t *app, proven_u8str_view_t password);
void archwork_extract_dest_typed(app_state_t *app);
void archwork_extract_dest_dropped(app_state_t *app);
void archwork_extract_dest_browse(app_state_t *app);
void extract_done_answer(app_state_t *app, int which);
bool extract_done_press(app_state_t *app, double x, double y);
bool pack_ask_press(app_state_t *app, double x, double y);
bool basket_move_ask_press(app_state_t *app, double x, double y);   /* RV-320 */
void list_add_paths(app_state_t *app, const proven_u8str_view_t *paths, size_t count, bool show);
void list_add_entries(app_state_t *app, const rubraview_fs_entry_t *got, size_t count, bool show);
void playlist_add(app_state_t *app, proven_u8str_view_t path, bool close_picker);   /* RV-255: a playlist's files to the end of the list */
void playlist_ask_open(app_state_t *app, proven_u8str_view_t path); /* RV-255: the card: as text, added, or in place */
void playlist_ask_answer(app_state_t *app, int which);              /* 0 as text, 1 added, 2 in place, 3 nothing */
bool playlist_ask_press(app_state_t *app, double x, double y);
void filmcache_for(app_state_t *app, proven_u8str_view_t path);   /* RV-216 (D-249): the cache's settings for a film about to open */
void live_start(app_state_t *app);  /* RV-215: a fresh second's measuring */
void interval_set(app_state_t *app, double seconds);
bool is_media_path(proven_u8str_view_t path);
bool is_station_path(proven_u8str_view_t path);
bool is_text_path(proven_u8str_view_t path);
bool text_forced(proven_u8str_view_t path);
void text_forced_turn(void);
void text_open_any(app_state_t *app, proven_u8str_view_t path);
bool text_kind_listed(const app_state_t *app, proven_u8str_view_t name);   /* RV-386: Settings › Text › Also text */
bool text_forced_in_memory(proven_u8str_view_t path);
void text_open_entry(app_state_t *app, proven_u8str_view_t archive, proven_u8str_view_t inner);
void text_entry_pump(app_state_t *app);
void text_entry_stop(void);
void text_entry_asked_forget(void);
bool text_entry_password(app_state_t *app, proven_u8str_view_t archive, proven_u8str_view_t typed);
void picker_open_as_text(app_state_t *app, size_t index);
bool picker_archive_allows(proven_u8str_view_t action);
void picker_context_page(app_state_t *app, size_t index, double x, double y);
bool key_is(rubraview_key_combo_t combo, const char *name);
void launch_paths_gather(proven_arena_t *arena, const rubraview_cli_result_t *cli);
void layout_load(app_state_t *app);
const char *layout_said(rubraview_layout_choice_t choice);
void layout_save(app_state_t *app);
void layout_set(app_state_t *app, rubraview_layout_choice_t choice, bool say);
void list_apply(app_state_t *app, const size_t *order, size_t n, const rubraview_fs_entry_t *added, const char *said);
void list_button(rubraview_renderer_t *rr, double px, double py, rubraview_rect_t r, const char *label, double size,
                        bool on, uint32_t color);
void list_check_mark(rubraview_renderer_t *rr, rubraview_rect_t c, bool every, bool some);
size_t list_checked_total(const app_state_t *app);
void list_delete_row(app_state_t *app, size_t row, rubraview_window_t *owner);
void list_delete_answer(app_state_t *app, bool yes);   /* RV-256 */
/* RV-276 (listbook.c): books as rows of the list, folders pasted into it */
bool path_is_book_row(proven_u8str_view_t path);
bool path_is_list_row_kind(proven_u8str_view_t path);
bool list_row_is_book(const app_state_t *app, size_t page);
void book_settle_request(app_state_t *app, bool back);
void book_after_open(app_state_t *app);
bool book_leave(app_state_t *app, bool forward);
size_t book_pump(app_state_t *app);
void book_forget(app_state_t *app);
void book_jump(app_state_t *app, size_t row);
void book_restore_entries(app_state_t *app, rubraview_fs_entry_t *entries, size_t n, size_t to, const char *said);
bool book_add_entries(app_state_t *app, const rubraview_fs_entry_t *got, size_t count);
void book_ask_answer(app_state_t *app, int which);
bool book_ask_press(app_state_t *app, double x, double y);
void draw_book_ask(app_state_t *app, double win_w, double win_h, double dpi);
/* RV-392 P2 (R438): what is put into the list, walked on a thread (listwalk.c), then done with its files' facts */
/* LIST_FILE_OPEN, LIST_FILE_ADD (R438.6): the one path given is a list file, read and its rows asked about */
enum { LIST_THEN_INSERT = 0, LIST_THEN_ADD, LIST_THEN_PASTE, LIST_THEN_PICKED, LIST_THEN_LIST_FILE_OPEN, LIST_THEN_LIST_FILE_ADD,
       LIST_THEN_DROPPED };   /* R444: several files dropped, opened as a set of exactly those; folders among them left out */
typedef struct list_then {
    uint8_t what;      /* LIST_THEN_* */
    bool    show;      /* ADD: turn to the first of them */
    bool    shallow;   /* PICKED: a folder's own files, not those under its folders */
    int32_t depth;     /* how deep folders are walked (0: as Include subfolders) */
    size_t  to;        /* INSERT: before this row */
    bool    capped;    /* the walk stopped at its cap */
    bool    close_picker;   /* LIST_FILE_*: the open-file screen it was chosen in closes once it is done, not before */
} list_then_t;
/* What a list file's reading gave (listwalk.c), done with on the UI thread (opening.c). `failed`: 1 unread, 2 no rows. */
typedef struct list_file_got {
    proven_u8str_view_t path;
    rubraview_fs_entry_t *entries;
    size_t n, missing, stations;
    const rubraview_playlist_t *list;
    int failed;
} list_file_got_t;
void playlist_apply(app_state_t *app, const list_then_t *then, const list_file_got_t *got);
void list_walk_then(app_state_t *app, const proven_u8str_view_t *paths, size_t count, const list_then_t *then);
void list_then_entries(app_state_t *app, const rubraview_fs_entry_t *entries, size_t count, const list_then_t *then);
bool list_walk_pending(const app_state_t *app);
bool list_walk_adding(const app_state_t *app);
bool list_walk_card(const app_state_t *app, proven_u8str_view_t *what, size_t *found, bool *list_file, bool *dropped);
void open_dropped_files(app_state_t *app, const rubraview_fs_entry_t *got, size_t n);
bool list_walk_cancel(app_state_t *app);
void list_walk_drop(app_state_t *app);
void list_walk_poll(app_state_t *app);
void list_paste(app_state_t *app);
/* RV-277 (navbox.c) */
void navbox_tick(app_state_t *app);
bool navbox_press(app_state_t *app, double x, double y);
bool navbox_right_press(app_state_t *app, double x, double y);
bool navbox_motion(app_state_t *app, double x);
bool navbox_release(app_state_t *app);
bool navbox_click(app_state_t *app, double x, double y);
bool navbox_escape(app_state_t *app);
bool edge_press_motion(app_state_t *app, double x, double y);
bool edge_press_release(app_state_t *app, double x, double y);
void draw_navbox(app_state_t *app);
bool list_del_press(app_state_t *app, double x, double y);
bool list_del_key(app_state_t *app, rubraview_key_combo_t combo);
void draw_list_del(app_state_t *app, rubraview_renderer_t *r, double win_w, double win_h, double dpi, double px, double py);
bool list_editable(const app_state_t *app);
bool list_showing_outer(const app_state_t *app);
bool list_has_book_switch(const app_state_t *app);
size_t list_item_count(const app_state_t *app);
const void *list_item_identity(const app_state_t *app);
proven_u8str_view_t list_item_path(const app_state_t *app, size_t index);
proven_u8str_view_t list_item_name(const app_state_t *app, size_t index);
int32_t list_current_item(const app_state_t *app);
void list_toggle_book_view(app_state_t *app);
bool list_ext_is_off(const app_state_t *app, proven_u8str_view_t ext);
void list_filter_files_end(app_state_t *app);
void list_filter_follow(app_state_t *app);
void list_filter_set(app_state_t *app, proven_u8str_view_t text);
void list_insert_paths(app_state_t *app, const proven_u8str_view_t *paths, size_t count, size_t to);
void list_insert_entries(app_state_t *app, const rubraview_fs_entry_t *got, size_t count, size_t to);
void list_motion(app_state_t *app, double x, double y, bool in_files);
size_t list_page(app_state_t *app, size_t row);
bool list_press(app_state_t *app, rubraview_listwin_t *lw, double x, double y, bool right, bool in_files, uint32_t modifiers);
void listwin_maximize_toggle(app_state_t *app, rubraview_listwin_t *lw);   /* RV-197 */
void draw_listwin_maximize(app_state_t *app, rubraview_renderer_t *rr, const rubraview_listwin_t *lw);
void list_remove(app_state_t *app, const bool *gone);
void list_empty(app_state_t *app);
void list_row_menu(app_state_t *app, size_t row, double x, double y, bool in_files);
size_t list_row_of(app_state_t *app, size_t page);
size_t list_rows(app_state_t *app);
bool list_saves_whole_paths(const app_state_t *app);
void list_sort(app_state_t *app, int key, bool desc);
const char *list_sort_word(int key);
#define LIST_SORT_SHUFFLE 7   /* RV-399: list_sort_word's word for the shuffle */
int list_sort_state(const app_state_t *app, bool pages, bool *out_desc);
const char *list_sort_label(const app_state_t *app);
void pages_sort(app_state_t *app, int key, bool desc, bool pages);
void folder_sort_choose(app_state_t *app, int choice, bool ascending);
rubraview_archive_sort_t archive_sort_by(const app_state_t *app, bool *descending);
void archive_resort(app_state_t *app);
char *list_text_decode(proven_u8str_view_t raw, size_t *len);
void list_view_changed(app_state_t *app);
bool list_viewed(const app_state_t *app);
void listwin_button(app_state_t *app, rubraview_rect_t r, const char *label, double size, bool on, uint32_t color);
void listwin_motion(app_state_t *app, double x, double y);
void listwin_place_clear(app_state_t *app, double win_w, double win_h);
bool listwin_press(app_state_t *app, double x, double y, bool right, uint32_t modifiers);
bool listwin_key(app_state_t *app, rubraview_key_combo_t combo);
bool listwin_release(app_state_t *app);
void listwin_sync(app_state_t *app);
void listwin_toggle(app_state_t *app);
void load_keymap(app_state_t *app);
void media_ab_check(app_state_t *app);
void media_close(app_state_t *app);
void media_prepare(app_state_t *app);
void media_reopen_on_new_device(app_state_t *app);
void media_seek_to(app_state_t *app, double seconds);
void media_seek_to_mode(app_state_t *app, double seconds, rubraview_seek_mode_t mode);   /* RV-261 */
void media_seek_arrow(app_state_t *app, double delta);   /* RV-261: Left / Right, to the keyframe when set */
void media_step(app_state_t *app, bool forward);
void media_tick(app_state_t *app);
double media_wait_seconds(app_state_t *app);   /* RV-273: the pass's wait with a film playing alone */
void media_toggle_pause(app_state_t *app);
void memory_watch(app_state_t *app, double now);
void menu_rebuild(app_state_t *app);
proven_u8str_view_t menu_tile_caption(const rubraview_menu_state_t *menu, int32_t tile, proven_mem_mut_t scratch_view,
                                 bool *out_enabled, bool *out_current);
void mini_close(app_state_t *app);
bool mini_paused(const app_state_t *app);
size_t mini_pump(app_state_t *app);
void mini_show(app_state_t *app);
void music_make_backdrop(app_state_t *app, const rubraview_tags_t *tags);
bool name_holds(proven_u8str_view_t name, proven_u8str_view_t part);
double name_scale(const app_state_t *app);
void new_window(app_state_t *app);
void next_spread(app_state_t *app);
void note_activity(app_state_t *app);
bool on_archive_page(const app_state_t *app);
void open_path(app_state_t *app, proven_u8str_view_t path);
void open_paths_as_set(app_state_t *app, const proven_u8str_view_t *paths, size_t count, const char *what);
void open_entries_as_set(app_state_t *app, rubraview_fs_entry_t *entries, size_t n, const char *what);
void open_playlist(app_state_t *app, proven_u8str_view_t path);
void open_set_from_entries(app_state_t *app, rubraview_fs_entry_t *entries, size_t count, proven_u8str_view_t said);
void open_set_ordered(app_state_t *app, rubraview_fs_entry_t *entries, size_t count, proven_u8str_view_t said,
                             bool as_given, proven_u8str_view_t start);
void open_sibling(app_state_t *app, bool forward, bool count_on, proven_u8str_view_t none);
/* RV-392 P3 (R444): what the viewer reads to open something, on a thread (viewread.c), then done with (opening.c) */
/* R446 (RV-392 P4): an archive's entries listed in a process of its own (arclist.c), with the passwords to try */
typedef struct arc_keys {
    char   text[8][512];
    size_t len[8];
    size_t n;
    bool   given;           /* one the reader just typed, alone; else the ones that worked this session */
} arc_keys_t;
void arc_keys_take(const app_state_t *app, arc_keys_t *keys);
void arc_keys_wipe(arc_keys_t *keys);
rubraview_archive_result_t arclist_read(proven_u8str_view_t path, rubraview_codepage_t codepage, const arc_keys_t *keys,
                                        atomic_int *stop, atomic_int *found, rubraview_archive_index_t *ix, bool *broke);
int arclist_main(const wchar_t *in_text, const wchar_t *out_text);
/* This program again, `verb` and two pipes on its command line, ended with the viewer (arclist.c) */
typedef struct app_child { HANDLE process, job, in, out; } app_child_t;   /* in: what it reads; out: what it says */
bool app_child_start(app_child_t *c, const wchar_t *verb);
void app_child_close(app_child_t *c);
/* R462 (RV-335): the words in a picture (BGRA, rows of width * 4), read by Windows in a process of its own, on a
   thread of the caller's; *text is the caller's to free (ocrchild.c) */
rubraview_ocr_state_t ocr_read_apart(proven_mem_view_t bgra, int32_t width, int32_t height, const char *language, atomic_int *stop,
                                     char **text, size_t *size, char used[32]);
int ocr_main(const wchar_t *in_text, const wchar_t *out_text);
/* R447 (RV-392 P4b): an archive read on a thread before it is written, for what goes on once it is known (arcfetch.c) */
typedef struct arc_fetch {
    proven_u8str_view_t archive;
    rubraview_codepage_t names;
    bool entries;                                                      /* its entries are read, after `first` */
    void *ctx;                                                         /* the asking's until `took` has it */
    bool (*first)(void *ctx, atomic_int *stop, atomic_int *found);     /* on the thread; may be NULL */
    void (*took)(app_state_t *app, void *ctx, rubraview_archive_result_t result, const rubraview_archive_index_t *ix);
    void (*given_up)(app_state_t *app, const void *ctx);               /* Esc: the thread may still write in ctx */
    void (*gone)(void *ctx);                                           /* frees ctx, on whichever thread is last */
} arc_fetch_t;
bool arc_fetch(app_state_t *app, const arc_fetch_t *ask);
size_t arc_fetch_poll(app_state_t *app);
bool arc_fetch_cancel(app_state_t *app);
bool arc_fetch_pending(void);
bool arc_fetch_card(proven_u8str_view_t *what, size_t *found, int32_t *seconds);
void arc_fetch_quit(void);

enum { VIEW_THEN_OPEN = 0, VIEW_THEN_SIBLING, VIEW_THEN_RELIST, VIEW_THEN_BOOK /* the archive of the list's row `at` */,
       VIEW_THEN_REOPEN /* R447: the archive that was open, written again, on the page named `go` or numbered `at` */,
       VIEW_THEN_NAMES /* the archive open, its names read in another code page, on the entry `entry` */ };
enum { VIEW_FAILED_MISSING = 1, VIEW_FAILED_CUE, VIEW_FAILED_NONE,
       VIEW_FAILED_ARCHIVE,   /* it cannot be read */
       VIEW_FAILED_LOCKED,    /* it wants a password, or another than the one typed */
       VIEW_FAILED_EMPTY };   /* no page in it */
typedef struct view_then {
    uint8_t what;           /* VIEW_THEN_* */
    bool    close_picker;   /* the open-file screen it was chosen in closes once it is read, not before */
    bool    browse;         /* an archive's tree over it, once it is open (Explorer's Look inside) */
    int32_t step;           /* SIBLING: +1 the one after, -1 the one before (from its last page) */
    char    none[200];      /* SIBLING: said when there is none */
    bool    gone;           /* SIBLING: the archive it is beside was deleted: either side, else the open-file screen */
    proven_u8str_view_t go; /* RELIST: the file to be on after it, if page `at` is still the one on screen */
    int32_t at;
    size_t  entry;          /* NAMES: the entry on screen */
    rubraview_codepage_t names;
} view_then_t;
/* What it gave: in the reading's memory, copied by what takes it. */
typedef struct view_got {
    rubraview_fs_entry_t entry;      /* what is opened, its facts */
    proven_u8str_view_t dir;         /* the folder listed */
    rubraview_fs_entry_t *entries;   /* its files, unfiltered */
    size_t n;
    bool listed, capped, deep;
    int failed;                      /* VIEW_FAILED_* */
    /* R446: an archive, open, and its entries; what takes them leaves nothing here */
    rubraview_page_source_t source;
    rubraview_fs_mapping_t map;
    rubraview_archive_index_t *index;
    bool key_given, broke;           /* it was tried with the password typed; its reader ended on it */
} view_got_t;
int  archive_open_here(view_got_t *got, proven_arena_t *arena, proven_u8str_view_t path, proven_u8str_view_t kinds,
                       rubraview_codepage_t names, const arc_keys_t *keys);
void archive_got_drop(view_got_t *got);
bool archive_take(app_state_t *app, view_got_t *got, proven_u8str_view_t path);
void book_opened(app_state_t *app, view_got_t *got, const view_then_t *then, proven_u8str_view_t path);
void view_read_again(app_state_t *app, proven_u8str_view_t path, const view_then_t *then);
int32_t view_read_names(const app_state_t *app);
void view_reopened(app_state_t *app, view_got_t *got, const view_then_t *then, proven_u8str_view_t path);
void view_read_book(app_state_t *app, proven_u8str_view_t path, size_t row, bool back);
void open_path_then(app_state_t *app, proven_u8str_view_t path, const view_then_t *then);
void view_opened(app_state_t *app, view_got_t *got, const view_then_t *then);
void view_relisted(app_state_t *app, const view_got_t *got, const view_then_t *then);
bool view_deep(const app_state_t *app);
void view_read_open(app_state_t *app, proven_u8str_view_t path, bool want_folder, const view_then_t *then);
void view_read_relist(app_state_t *app, proven_u8str_view_t dir, proven_u8str_view_t go);
void view_read_follow(app_state_t *app, uint32_t before);
void view_read_after_archive(app_state_t *app, proven_u8str_view_t path);
bool view_read_pending(const app_state_t *app);
bool view_read_from_picker(const app_state_t *app);
bool view_read_card(const app_state_t *app, proven_u8str_view_t *what, size_t *found, bool *opening);
bool view_read_cancel(app_state_t *app);
void view_read_drop(app_state_t *app);
void view_read_poll(app_state_t *app);
void osd_say(app_state_t *app, proven_u8str_view_t text);
size_t page_count(const app_state_t *app);
proven_u8str_view_t page_display_name(const app_state_t *app, size_t index);
void page_failure_notice(app_state_t *app);
rubraview_interpolation_t page_interpolation(const app_state_t *app);
rubraview_interpolation_t film_interpolation(const app_state_t *app);   /* RV-271 */
rubraview_interpolation_t page_draw_interpolation(const app_state_t *app, int32_t index);
void page_job_poll(app_state_t *app);
void page_job_stop(app_state_t *app);
bool page_fetch_any(const app_state_t *app);
page_fetch_answer_t page_fetch_start(app_state_t *app, page_fetch_who_t who, size_t index, uint32_t tag);
bool page_fetch_take(app_state_t *app, page_fetch_who_t who, size_t *index, uint32_t *tag, proven_mem_mut_t *bytes);
void page_fetch_stop(app_state_t *app);
bool page_moves(app_state_t *app, size_t index, const rubraview_page_bytes_t *bytes);
uint64_t page_read_cost(app_state_t *app, size_t index);
rubraview_page_bytes_t page_read_owned(rubraview_page_source_t *source, SRWLOCK *lock, size_t index, void **out_mem);
bool page_screen_rect(app_state_t *app, rubraview_pal_rect_t *out_rect, double *out_scale);
void pagebar_drag(app_state_t *app, double x, bool released);
void pagebar_press(app_state_t *app, double bar_x, double bar_width, double x, bool detached);
bool pagebar_shown(const app_state_t *app);
bool pal_rect_has(rubraview_pal_rect_t r, double x, double y);
void panel_apply_row(app_state_t *app, int32_t index);
void panel_build_edit(app_state_t *app);
void panel_close(app_state_t *app);
bool panel_handle_press(app_state_t *app, double px, double py);
void panel_open_batch(app_state_t *app);
void panel_open_edit(app_state_t *app);
void panel_open_export(app_state_t *app);
void panel_open_print(app_state_t *app);
void panel_relayout(app_state_t *app);
void panel_run_batch(app_state_t *app);
void panel_write_archive_page(app_state_t *app, bool over);
void panel_write_current(app_state_t *app, bool apply_edit);
void password_ask(app_state_t *app, proven_u8str_view_t archive_path, bool wrong);
void password_commit(app_state_t *app);
void password_remember(app_state_t *app, proven_u8str_view_t password);
bool path_is_listed_kind(proven_u8str_view_t path);
bool path_is_playlist(proven_u8str_view_t path);
void picker_activate(app_state_t *app, size_t index);
int picker_taps(app_state_t *app, size_t index);
/* R364 (D-410): what the actions act on: the ticked rows, else the focus (picker_operand); `..` never */
rubraview_picker_operand_t picker_operand(const app_state_t *app);
bool picker_operand_has(const app_state_t *app, const rubraview_picker_operand_t *op, size_t index);
size_t picker_operand_count(const app_state_t *app);
void picker_act_alone(app_state_t *app, size_t index);
void picker_alone_forget(app_state_t *app);
/* RV-323 (R369, R370, D-411): a song's words looked for, edited and uploaded at LRCLIB (src/app/lyricsnet.c) */
void music_lyrics_take(app_state_t *app, proven_u8str_view_t text);
void music_words_from_track(app_state_t *app);   /* RV-406: the subtitle in use as the song's words */
void subs_insert_here(app_state_t *app);          /* RV-407 (R456): an empty line where the film is */
void subs_end_here(app_state_t *app);
void subs_new_file(app_state_t *app);
void subs_blank_file(app_state_t *app, proven_u8str_view_t path);
void subs_make(app_state_t *app, rubraview_subtitle_format_t format, proven_u8str_view_t words, proven_u8str_view_t path);
bool lyrics_track_load(app_state_t *app, proven_u8str_view_t lrc_path);   /* RV-369: media.c */
/* RV-369: the lyrics box (lyricbox.c) */
void lyrics_sync(app_state_t *app, double seconds, bool reset);
bool lyricbox_press(app_state_t *app, double x, double y);
bool lyricbox_motion(app_state_t *app, double x, double y);
bool lyricbox_release(app_state_t *app);
bool lyricbox_wheel(app_state_t *app, double x, double y, double delta);
bool lyricbox_pinch(app_state_t *app, double x, double y, double ratio);
void draw_lyricbox(app_state_t *app, int32_t win_w, int32_t win_h);
void draw_lyricbox_bar(app_state_t *app, int32_t win_w, int32_t win_h);
uint64_t lyricbox_signature(const app_state_t *app);
/* RV-368: the theme in use (themes.c) */
void theme_apply(app_state_t *app, bool chosen_now);
void theme_load_for_job(proven_arena_t *arena, proven_u8str_view_t settings_dir);
void theme_export(app_state_t *app);
void theme_import(app_state_t *app);
void theme_duplicate(app_state_t *app);   /* RV-375 */
void theme_rename(app_state_t *app);
void theme_delete(app_state_t *app);
size_t theme_roles_row(app_state_t *app, size_t index, char *buffer, size_t capacity);
uint32_t theme_role_rgb(int role);
void theme_role_edit(app_state_t *app, int role, bool reset);
/* R405.12: the skin's picture for `name` (an action's, or pin, fullscreen, minimize, maximize, restore, resize, close)
   drawn in a square of `size` in `rect`; false when the skin has none for it (the caller draws the glyph). */
bool skin_icon_draw(app_state_t *app, rubraview_renderer_t *r, proven_u8str_view_t name, rubraview_pal_rect_t rect, double size, uint32_t argb);
void skin_icons_free(app_state_t *app);
/* RV-371: the notices' box (noticebox.c) */
/* RV-376 (R411): the undo history (undohist.c) */
void app_undo_push(app_state_t *app, rubraview_file_action_t a);
void app_undo_job_step(app_state_t *app, uint32_t batch, rubraview_fhist_op_t op, proven_u8str_view_t from, proven_u8str_view_t to,
                       uint64_t since, bool sidecar);
bool app_undo_archive(app_state_t *app, proven_u8str_view_t archive, proven_u8str_view_t kept, uint32_t batch);
rubraview_safesave_fs_t pagesave_fs(void);
void app_undo_job_replaced(app_state_t *app, uint32_t batch, proven_u8str_view_t target, uint64_t since, bool sidecar);
void app_undo_quit(app_state_t *app);
void app_undo_sweep(app_state_t *app);   /* RV-378: kept files a crashed viewer left */
size_t undo_entry_label(const rubraview_fhist_entry_t *e, char *out, size_t cap);
void undo_step(app_state_t *app, bool redo);
void undo_list_toggle(app_state_t *app);
bool undo_list_press(app_state_t *app, double x, double y);
bool undo_list_motion(app_state_t *app, double x, double y);
bool undo_list_release(app_state_t *app);
bool undo_list_wheel(app_state_t *app, double x, double y, double delta);
void draw_undo_list(app_state_t *app, double win_w, double win_h, double dpi);
uint64_t undo_list_signature(const app_state_t *app);
void noticebox_add(app_state_t *app, proven_u8str_view_t text);
bool noticebox_press(app_state_t *app, double x, double y);
bool noticebox_motion(app_state_t *app, double x, double y);
bool noticebox_release(app_state_t *app);
bool noticebox_wheel(app_state_t *app, double x, double y, double delta);
void draw_noticebox(app_state_t *app, double win_w, double win_h, double dpi);
uint64_t noticebox_signature(const app_state_t *app);
void draw_notice_info_button(app_state_t *app, double win_w, double win_h, double dpi);   /* Row 1 right end: the notices' i */
rubraview_pal_rect_t picker_info_rect(const app_state_t *app, double win_w, double dpi);
void subs_show_lyrics(app_state_t *app, proven_u8str_view_t lrc_path);     /* RV-369: subtitles.c */
void edit_mark_typed(app_state_t *app);   /* RV-324 */
void edit_mark_text_begin(app_state_t *app);
void edit_mark_apply(app_state_t *app);
void edit_mark_changed(app_state_t *app);               /* RV-325: a row of the mark moved: the mark in hand follows */
bool edit_mark_held(const app_state_t *app);
bool edit_mark_take_at(app_state_t *app, double px, double py);   /* a press on the picture: a mark taken, or the one held let go */
void edit_mark_let_go(app_state_t *app);
void edit_mark_remove(app_state_t *app);
bool edit_text_runner(void *user, proven_arena_t *arena, const char *text, const char *font, double px, const rubraview_words_style_t *style,
                      rubraview_text_mask_t *out);   /* RV-324, RV-330 */
void lyricsnet_song(app_state_t *app, proven_u8str_view_t path, bool has_words);
void lyricsnet_poll(app_state_t *app);
/* RV-408 (R457): FFmpeg and G'MIC from their makers' files */
enum { TOOL_FFMPEG, TOOL_GMIC, TOOL_COUNT };
void toolget_poll(app_state_t *app);
void toolget_download(app_state_t *app, int tool);
void toolget_page(app_state_t *app, int tool);
void toolget_install(app_state_t *app, int tool);
void toolget_remove(app_state_t *app, int tool);
void lyricsnet_find(app_state_t *app);
void lyricsnet_typed(app_state_t *app);
void lyricsnet_pick(app_state_t *app, size_t index);
void lyricsnet_edit(app_state_t *app);
void lyricsnet_upload(app_state_t *app);
void chooser_open_lyrics(app_state_t *app, const char *const *rows, size_t count);
void picker_add_to_list(app_state_t *app);
void picker_button(app_state_t *app, picker_button_t button);
rubraview_pal_rect_t picker_button_rect(double win_w, double win_h, double dpi, int32_t index);
void picker_bottom_layout(const app_state_t *app, double win_w, double win_h, double dpi,
                          const picker_button_t *shown, int32_t shown_n, rubraview_pal_rect_t *out_rects);
int32_t picker_bottom_list(const app_state_t *app, picker_button_t *out);   /* D-260: the buttons shown, in order */
int32_t picker_bottom_slot(int32_t index, int32_t shown);                    /* where the shown one `index` sits */
rubraview_pal_rect_t picker_check_rect(const app_state_t *app, size_t index, double win_w, double dpi);
double picker_chip_width(proven_u8str_view_t label, double dpi);
int picker_column_at(const picker_columns_t *c, double x);
int picker_column_edge(const picker_columns_t *c, double x, double dpi);
bool picker_columns_press(app_state_t *app, const picker_columns_t *cols, double x, double win_w, double dpi);
void picker_columns_fit(app_state_t *app);
int picker_column_left_of(const picker_columns_t *c, int edge_col);
int32_t picker_columns(const app_state_t *app);
bool picker_columns_motion(app_state_t *app, double x, double y);
void picker_columns_read(proven_u8str_view_t text);
bool picker_columns_release(app_state_t *app, double x);
void picker_context(app_state_t *app, size_t index, double x, double y);
void picker_context_here(app_state_t *app, double x, double y);
void picker_context_crumb(app_state_t *app, proven_u8str_view_t crumb_path, double x, double y);
void picker_copy_paths(app_state_t *app);
void picker_curate(app_state_t *app, int32_t digit, bool moving);
void picker_curate_to(app_state_t *app, proven_u8str_view_t target_dir, bool moving);
picker_columns_t picker_detail_columns(const app_state_t *app, double win_w, double dpi);
double picker_table_width(const app_state_t *app, double win_w, double dpi);
double picker_hbar_height(const app_state_t *app, double dpi);
void picker_hscroll_to(app_state_t *app, double x);
bool picker_details(const app_state_t *app);
bool picker_folders_first(const app_state_t *app);
rubraview_pal_rect_t picker_tool_half(const app_state_t *app, int which, int half, double dpi);   /* R387 */
bool picker_enter_book(app_state_t *app, size_t index);
rubraview_pal_rect_t picker_path_edit_rect(double dpi, double win_w, double top);
rubraview_hstrip_t picker_crumbs_strip(const app_state_t *app, const rubraview_breadcrumbs_t *crumbs, double dpi, double win_w);
rubraview_pal_rect_t picker_crumb_rect(const app_state_t *app, const rubraview_breadcrumbs_t *crumbs, size_t index, double dpi, double win_w);
int32_t picker_crumb_at(const app_state_t *app, const rubraview_breadcrumbs_t *crumbs, double x, double y, double dpi, double win_w);
void picker_filter_begin(app_state_t *app);
bool picker_filter_clear_rect(const app_state_t *app, double dpi, rubraview_pal_rect_t tool_rect, rubraview_pal_rect_t *out);
/* RV-227, D-286: the basket's two icons at the tool row's right end — 0 both, 1 the basket (put in, see), 2 the arrow (put here) */
rubraview_pal_rect_t picker_basket_rect(const app_state_t *app, double dpi, double win_w, int part);
double picker_tools_end(const app_state_t *app, double dpi, double win_w);
rubraview_hstrip_t picker_tools_strip(const app_state_t *app, double dpi, double win_w);
/* RV-313 / RV-317: Row 1 breadcrumb strip (1) or Row 2 tool strip (2) scroll offset and slide */
double picker_strip_scroll(const app_state_t *app, int which, double dpi, double win_w);
void   picker_strip_slide(app_state_t *app, int which, double to, double dpi, double win_w);
rubraview_pal_rect_t picker_tool_rect(const app_state_t *app, int which, double dpi);
void favpop_toggle(app_state_t *app);
void favpop_close(app_state_t *app);
size_t favpop_fav_count(const app_state_t *app);
size_t favpop_place_count(const app_state_t *app);
bool favpop_place_item(const app_state_t *app, size_t index, picker_bar_item_t *out);
bool favpop_sb(const app_state_t *app, int pane, rubraview_scrollbar_t *sb, double win_w, double win_h, double dpi);
void favpop_sb_to(app_state_t *app, int pane, size_t first, double win_w, double win_h, double dpi);
bool favpop_press(app_state_t *app, double x, double y, bool right);
bool favpop_motion(app_state_t *app, double x, double y);
bool favpop_release(app_state_t *app);
bool favpop_wheel(app_state_t *app, double x, double y, double notches);
bool favpop_key(app_state_t *app, rubraview_key_combo_t combo);
rubraview_rect_t favpop_chip_area(rubraview_favpop_layout_t lo, double dpi);
size_t favpop_chips_measure(app_state_t *app, rubraview_rect_t list, double dpi,
                            rubraview_favchip_rect_t *out, size_t *out_vis_rows);
/* Two-field favourite editor (name + full path) */
void favedit_begin(app_state_t *app, size_t index);
bool favedit_open(const app_state_t *app);
void draw_favedit(app_state_t *app, double win_w, double win_h, double dpi);
bool favedit_press(app_state_t *app, double x, double y, int button, uint32_t modifiers);
bool favedit_motion(app_state_t *app, double x, double y);
bool favedit_release(app_state_t *app);
bool favedit_key(app_state_t *app, rubraview_key_combo_t combo);
bool favedit_text(app_state_t *app, const rubraview_window_event_t *event);
uint64_t favedit_signature(const app_state_t *app);
bool picker_basket_shown(const app_state_t *app);
void basket_add_picked(app_state_t *app, double x, double y, double above_y);
void basket_put_open(app_state_t *app, double x, double y, double above_y);
void basket_chosen(app_state_t *app, int which);   /* from the list: into it, or out of it here */
void basket_put_here(app_state_t *app, int which, bool moving);   /* RV-320 */
proven_u8str_view_t basket_item_name(const app_state_t *app, int which, size_t i);   /* RV-320 */
void basket_move_answer(app_state_t *app, bool yes);             /* RV-320 */
bool basketarc_start(app_state_t *app, int which, proven_u8str_view_t dir, bool moving);   /* RV-320, basketarc.c */
void basketarc_poll(app_state_t *app, bool quitting);
bool basketarc_busy(void);
size_t basket_total(const app_state_t *app);
enum { BASKET_LIST_PUT_IN = 0, BASKET_LIST_PUT_HERE, BASKET_LIST_SEE };   /* D-286: the last, a basket chosen to see its files */
void chooser_open_basket(app_state_t *app, int mode, double x, double y, double above_y);
void chooser_open_drop(app_state_t *app, double x, double y);   /* RV-286: Move here / Copy here / Cancel */
void chooser_open_basket_files(app_state_t *app, int which, double x, double y, double above_y);
void picker_filter_follow(app_state_t *app);
void picker_filter_forget(app_state_t *app);
void picker_filter_set(app_state_t *app, proven_u8str_view_t text);
proven_u8str_view_t picker_focus_extension(const app_state_t *app);
void picker_go_up(app_state_t *app);
double picker_grid_top(const app_state_t *app, double dpi);
void picker_history_go(app_state_t *app, bool forward);
void picker_hold_tick(app_state_t *app);
bool picker_is_up(const app_state_t *app, size_t index);
bool picker_file_key(app_state_t *app, proven_u8str_view_t action);   /* RV-263 */
void picker_layout(app_state_t *app);
void picker_make_playlist(app_state_t *app);
rubraview_pal_rect_t picker_nav_rect(const app_state_t *app, double dpi, int which);
void picker_navigate(app_state_t *app, proven_u8str_view_t dir);
/* RV-392 (R437): what a caller does with a folder once it is listed, done when the listing is applied, not after the
   call returns (a reading may finish later, or be cancelled and leave everything as it was). */
enum { PICKER_FOCUS_KEEP = 0,       /* the listing's own: the first file, or the folder just left (R407) */
       PICKER_FOCUS_TOP,            /* the first row, unless the folder just left was lit (most callers) */
       PICKER_FOCUS_FIRST,          /* the first row */
       PICKER_FOCUS_NAME,           /* the row named `text` lit and in view; FIRST and nothing said when it is not there */
       PICKER_FOCUS_NAME_CHOSEN,    /* R359: the row named `text` lit and chosen; FIRST and said when it is not there */
       PICKER_FOCUS_BOOK_PAGE,      /* the row of the book's page `page`, in view */
       PICKER_FOCUS_REFRESH };      /* R386: the row whose path is `text` (else near `was`), the filter, scroll and choice kept */
enum { PICKER_SHOW_KEEP = 0,
       PICKER_SHOW_IF_LISTED,       /* the browser shown when anything is listed (an empty folder leaves it as it was) */
       PICKER_SHOW_ON };            /* shown */
enum {   /* what a reading of the browser's reads: R446 */
    PICKER_ARC_NONE = 0,            /* a folder */
    PICKER_ARC_ENTER,               /* the archive's tree shown */
    PICKER_ARC_BOOK,                /* the open book's entries, for Every file */
};
typedef enum picker_target_mode {
    PICKER_TARGET_DIR = 0,          /* standard directory navigation */
    PICKER_TARGET_OPEN_FILE,        /* resolve off-thread: open if file, browse if folder */
    PICKER_TARGET_REVEAL_FILE,      /* resolve off-thread: browse parent+focus if file, browse if folder */
    PICKER_TARGET_OPEN_VIEWER,      /* resolve off-thread: stat target (file or folder), then open directly in viewer via open_path_or_tree */
} picker_target_mode_t;
typedef struct picker_after {
    uint8_t focus;          /* PICKER_FOCUS_* */
    uint8_t show;           /* PICKER_SHOW_*; a navigation that overtakes a reading which was to show the browser shows it */
    int8_t  hist;           /* -1 Back, +1 Forward: the history stacks turned when the listing is applied */
    bool    chosen;         /* REFRESH: the focus was chosen */
    bool    add_mode;       /* 1.22.0: the browser opened to pick what is added to the list */
    uint8_t target_mode;    /* PICKER_TARGET_* (RV-392 P1e / B5) */
    bool    learn_fav_kind; /* update favorite kind once resolved */
    bool    close_favwin_on_ok;
    bool    close_recentwin_on_ok;
    uint8_t arc;            /* PICKER_ARC_*: an archive's entries read, not a folder (R446) */
    bool    else_book;      /* ENTER: opened as a book when they cannot be listed (its names locked: that asks the password) */
    bool    else_close;     /* and the browser closes then */
    char    inside[PICKER_HIST_PATH];   /* the folder in the archive to be in ("" its top) */
    int32_t page;           /* BOOK_PAGE */
    size_t  was;            /* REFRESH: the row the focus was on */
    double  scroll;         /* REFRESH */
    char    filter[128];    /* REFRESH */
    char    text[PICKER_HIST_PATH];
} picker_after_t;
void picker_navigate_then(app_state_t *app, proven_u8str_view_t dir, const picker_after_t *after);
void picker_archive_read(app_state_t *app, proven_u8str_view_t archive, proven_u8str_view_t inside, const picker_after_t *after);
void picker_archive_again(app_state_t *app, proven_u8str_view_t archive, proven_u8str_view_t inside);
void picker_archive_show(app_state_t *app, proven_u8str_view_t archive, struct rubraview_archive_index *index,
                         proven_u8str_view_t inside, const picker_after_t *after);
void picker_open_target_async(app_state_t *app, proven_u8str_view_t path, const picker_after_t *after);
void picker_rename_begin(app_state_t *app);
bool picker_read_pending(const app_state_t *app);   /* RV-392: a folder is being read */
bool picker_read_cancel(app_state_t *app);          /* RV-392: Cancel or Esc: true when one was being read */
void picker_read_drop(app_state_t *app);            /* RV-392: let go of without a word (quitting) */
void picker_read_poll(app_state_t *app);            /* RV-392: its result taken when it has come */
void picker_places_ask(app_state_t *app);   /* R437.8 */
size_t picker_places_take(app_state_t *app);
void draw_read_card(app_state_t *app, double win_w, double win_h, double dpi);
bool read_card_press(app_state_t *app, double x, double y);
void picker_refresh(app_state_t *app);   /* R386: F5 and the path bar's first button */
void picker_new_folder(app_state_t *app);
proven_u8str_view_t picker_write_dir(app_state_t *app);
void picker_clip_put(app_state_t *app, bool moving);
void picker_clip_paste(app_state_t *app);
void picker_open(app_state_t *app);
void picker_path_begin(app_state_t *app);
size_t picker_picked_entries(app_state_t *app, rubraview_fs_entry_t **out);
size_t picker_picked_count(const app_state_t *app);
void picker_recycle(app_state_t *app);
void picker_select_everything(app_state_t *app);
/* RV-192 (shapes.c) */
void shape_begin(app_state_t *app, int32_t target, int where, double x, double y, double above_y);
bool facts_read_for_sort(app_state_t *app, int32_t target, int32_t then, int key, bool desc);   /* RV-202 */
bool facts_has_length(proven_u8str_view_t path);
void shape_step(app_state_t *app);
void shape_free(app_state_t *app);
void shape_pick(app_state_t *app, int32_t which);
const char *shape_name(int32_t shape);
bool shape_table(app_state_t *app, int32_t target, uint8_t **out_shapes, size_t **out_rows, size_t *out_n, bool **out_selected);
void picker_sort_by(app_state_t *app, int key);
void picker_sort_set(app_state_t *app, int key, bool desc);
void picker_toggle_sort_dir(app_state_t *app);
void picker_toggle_folders_first(app_state_t *app);
void picker_resort(app_state_t *app);   /* RV-210 */
bool picker_can_favorite_current(const app_state_t *app);
void picker_thumbs_free(app_state_t *app);
void picker_thumbs_step(app_state_t *app);
int32_t picker_tile_columns(const app_state_t *app);
void picker_tile_size(app_state_t *app, double *out_w, double *out_h);
void picker_toggle_favorite(app_state_t *app);
proven_u8str_view_t picker_tool_label(const app_state_t *app, int which, char *buf, size_t cap);
double picker_top(const app_state_t *app);
size_t picture_bytes(size_t w, size_t h, size_t per_pixel, size_t extra);
void picture_copy(app_state_t *app);
/* RV-334 (R459): the area marked on the picture (area.c), and what of the page's copying and saving it uses */
bool picture_copy_part(app_state_t *app, int32_t page, const rubraview_crop_rect_t *part);
bool picture_read_part(app_state_t *app, int32_t page, const rubraview_crop_rect_t *part);   /* R462 */
void page_write_area(app_state_t *app, int32_t page, rubraview_crop_rect_t area);
proven_u8str_view_t area_out_path(app_state_t *app, int32_t page, proven_u8str_view_t ext);
void *page_read_whole(app_state_t *app, int32_t page, size_t *size);
proven_u8str_view_t save_read_whole(proven_u8str_view_t path, void **out_mem);
void area_toggle(app_state_t *app);
bool area_action(app_state_t *app, proven_u8str_view_t action);
bool area_key(app_state_t *app, rubraview_key_combo_t combo);
bool area_box_press(app_state_t *app, double x, double y, bool left);
bool area_press(app_state_t *app, double x, double y, bool left);
bool area_motion(app_state_t *app, double x, double y);
bool area_release(app_state_t *app);
bool area_export(app_state_t *app);
bool area_marking(void);
bool area_takes(app_state_t *app, double x, double y);
bool area_frame_part(app_state_t *app, int32_t width, int32_t height, rubraview_crop_rect_t *out);
void area_web_open(app_state_t *app);
void area_text_begin(app_state_t *app, const uint8_t *bgra, int32_t width, int32_t height, size_t stride);   /* R462 */
void area_poll(app_state_t *app, bool wait);
void draw_area(app_state_t *app, double win_w, double win_h, double dpi);
int place_font_begin(app_state_t *app, int which, double *size);
void place_font_end(app_state_t *app, int before);
double place_size(app_state_t *app, int which);
double play_duration(const app_state_t *app);
double play_position(const app_state_t *app);
void play_seek(app_state_t *app, double seconds);
rubraview_pixbuf_t plugin_runner(void *user, proven_arena_t *arena, const rubraview_edit_step_t *step, const rubraview_pixbuf_t *src);
void plugins_from_settings(app_state_t *app);
void plugins_look(proven_u8str_view_t folder);
size_t plugins_usable(const rubraview_plugin_t **out, size_t capacity);
bool point_in_curve_widget(const app_state_t *app, double px, double py);
rubraview_pointer_context_t pointer_context(const app_state_t *app);
bool popups_key(app_state_t *app, rubraview_key_combo_t combo);
bool popups_press(app_state_t *app, double x, double y, bool right);
rubraview_decoder_mode_t decoder_mode_from_ini(proven_arena_t *arena, proven_u8str_view_t settings_path);
void prev_spread(app_state_t *app);
void print_archive_page(app_state_t *app);
void print_now(app_state_t *app);
void print_ask(app_state_t *app, print_ask_kind_t kind);
void print_ask_poll(app_state_t *app);
void print_ask_quit(app_state_t *app);
void print_paths(app_state_t *app, const proven_u8str_view_t *paths, size_t count);
proven_u8str_view_t print_printer_name(const app_state_t *app);
proven_u8str_view_t print_row_text(const rubraview_panel_row_t *row, proven_mem_mut_t buffer_view);
void print_temp_drop(app_state_t *app);
void print_thumbs_load(app_state_t *app);
int probe_gpu_file(proven_arena_t *arena, proven_u8str_view_t path);
void probe_gpu_resize(void);
int probe_media_file(proven_arena_t *arena, proven_u8str_view_t path);
void pump_messages(void);
void putin_end(app_state_t *app, bool swapped);
void putin_step(app_state_t *app);
rubraview_pal_rect_t px_box_rect(const app_state_t *app);
proven_u8str_view_t px_button_label(const app_state_t *app);
void px_edit_begin(app_state_t *app);
void px_edit_begin_crop(app_state_t *app);
void px_edit_close(app_state_t *app);
int32_t px_edit_fields(const app_state_t *app);
void px_edit_fill_crop(app_state_t *app);
bool px_edit_handle_key(app_state_t *app, rubraview_key_combo_t combo);
void px_edit_text_typed(app_state_t *app, proven_u8str_view_t text);
void px_edit_toggle_unit(app_state_t *app, int32_t field);   /* RV-187 */
rubraview_pal_rect_t px_unit_rect(const app_state_t *app, int32_t field);
rubraview_pal_rect_t px_fields_rect(const app_state_t *app);
bool px_box_press(app_state_t *app, double x, double y);
bool edit_push(app_state_t *app, rubraview_edit_step_t *s);   /* RV-187: a step pushed in its units */
void rebuild_layout(app_state_t *app);
void recent_forget(app_state_t *app, const proven_u8str_view_t *paths, size_t count);
bool recent_kept_out(const app_state_t *app, proven_u8str_view_t path);
void recent_note(app_state_t *app, proven_u8str_view_t path);
void recent_note_shown(app_state_t *app);
size_t recent_skip_dirs(const app_state_t *app, proven_u8str_view_t *out);
void recent_sync(app_state_t *app, proven_u8str_view_t opened, bool clear);
void recentwin_build(app_state_t *app);
void recentwin_motion(app_state_t *app, double x, double y);
bool recentwin_press(app_state_t *app, double x, double y, uint32_t modifiers);
bool recentwin_key(app_state_t *app, rubraview_key_combo_t combo);
bool recentwin_release(app_state_t *app);
void recentwin_toggle(app_state_t *app);
void rename_begin(app_state_t *app);
bool rename_box_press(app_state_t *app, int32_t host, double x, double y);
void rename_commit(app_state_t *app);
void rename_end(app_state_t *app);
void rename_extension_apply(app_state_t *app);
void rename_extension_begin(app_state_t *app);
void rename_insert(app_state_t *app, proven_u8str_view_t text);
void rename_field_begin(app_state_t *app);   /* RV-293 */
bool rename_field_press(app_state_t *app, double x, double y, int button, uint32_t modifiers);
bool rename_field_drag(app_state_t *app, double x, double y);
void chooser_open_editmenu(app_state_t *app, double x, double y);
void chooser_open_editmenu_in(app_state_t *app, int where, double x, double y);
void rename_picker_begin(app_state_t *app, size_t at);
void rename_picker_commit(app_state_t *app);
void rename_text(app_state_t *app, const rubraview_window_event_t *event);
void render_frame(app_state_t *app);
void pages_follow(app_state_t *app, const proven_u8str_view_t *gone, size_t gone_n, const proven_u8str_view_t *came, size_t came_n,
                  size_t at, bool show);
void pages_empty(app_state_t *app);
int32_t set_gone_at(app_state_t *app, proven_u8str_view_t path);
rubraview_repeat_mode_t repeat_mode(const app_state_t *app);
void report_startup_failure(void);
void reset_view(app_state_t *app);
void restart_now(app_state_t *app);
int run_batch(proven_arena_t *arena, const rubraview_cli_result_t *cli);
bool run_command_line(proven_arena_t *arena, int *exit_code);
int run_diagnostics(proven_arena_t *arena, proven_u8str_view_t image_path);
void save_job_poll(app_state_t *app, bool wait);
uint64_t scene_signature(const app_state_t *app);
proven_arena_t *scratch_begin(app_state_t *app, rubraview_scratch_t *s, size_t bytes);
void scratch_end(app_state_t *app, rubraview_scratch_t *s);
void secure_wipe(proven_mem_mut_t p_view);
/* RV-223 (D-278): dragged, copied and cut out of the open-file screen (dragout.c) */
void picker_drag_out(app_state_t *app, size_t pressed, bool right);
void picker_clip_put_archive(app_state_t *app, bool moving);
bool dragout_clip_paste_into(app_state_t *app, proven_u8str_view_t dir);   /* RV-380 */
bool dragout_clip_writing(void);   /* RV-381 */
void dragout_clip_pasted(app_state_t *app);
bool dragout_stop(app_state_t *app);
bool dragout_busy(void);
void dragout_poll(app_state_t *app, bool quitting);
void dragout_quit(app_state_t *app);
void dragout_sweep(app_state_t *app);
bool seek_tile_action(proven_u8str_view_t action, bool *out_forward);
void seekfan_let_go(app_state_t *app);
void seekfan_pointer(app_state_t *app, double x, double y);
void sel_drag_to(app_state_t *app, int32_t ix, int32_t iy);
int32_t sel_hit(app_state_t *app, double px, double py);
void sel_mode_set(app_state_t *app, bool on);
void settings_close(app_state_t *app);
/* R433: the keys window (open_keys, W K): opened, or brought forward when it is; closed (its keys written) */
void keys_window_open(app_state_t *app);
void keys_window_close(app_state_t *app);
bool settings_any_open(const app_state_t *app);   /* Settings or the keys window */
void keys_take_file(app_state_t *app, const rubraview_keymap_t *file);   /* R433.3: a keymap.ini's keys in force */
#define SW_CHOOSE(app) ((app)->sw->keys ? CHOOSE_IN_KEYS : CHOOSE_IN_SETTINGS)
#define SW_BAR(app)    ((app)->sw->keys ? RVSB_KEYS : RVSB_SETTINGS)
bool settings_copy_key(app_state_t *app, rubraview_key_combo_t combo);
void settings_follow(app_state_t *app, int what);
void settings_number_begin(app_state_t *app);
void settings_open(app_state_t *app);
void settings_path_begin(app_state_t *app, const rubraview_setting_def_t *def);
size_t settings_pump(app_state_t *app);
void settings_read_file(app_state_t *app);
double settings_row_y(const app_state_t *app, int32_t row);
bool settings_row_is_text(const app_state_t *app, int32_t row);
void settings_say(app_state_t *app, const char *text);
void settings_event(app_state_t *app, rubraview_settings_event_t event);   /* RV-310: chooser.c answers a setting's list */
bool settings_sb(app_state_t *app, rubraview_scrollbar_t *sb, double bw, double dpi);
void settings_sb_to(app_state_t *app, size_t first);
/* RV-170: the lists' scroll bars (scrollbars.c) and what each list says of its own */
bool scrollbar_of(app_state_t *app, int which, rubraview_scrollbar_t *sb);
bool scrollbar_press(app_state_t *app, int which, double x, double y);
bool scrollbar_motion(app_state_t *app, rubraview_window_t *win, double x, double y);
bool scrollbar_release(app_state_t *app, rubraview_window_t *win);
void scrollbar_tick(app_state_t *app);
bool scrollbar_held(const app_state_t *app);
bool scrollbar_hover(app_state_t *app, int which, double x, double y);
void draw_scrollbar(app_state_t *app, rubraview_renderer_t *r, int which, double px, double py);
/* RV-172: a panel's bars, whichever panel and window it is: pressed, and drawn */
bool scrollbar_press_panel(app_state_t *app, const rubraview_panel_t *panel, double x, double y);
void draw_panel_scrollbars(app_state_t *app, const rubraview_panel_t *panel);
bool text_sb(app_state_t *app, rubraview_scrollbar_t *sb, double bw, double dpi);
void text_sb_to(app_state_t *app, double first);
bool chooser_sb(app_state_t *app, rubraview_scrollbar_t *sb, double bw, double dpi);
void chooser_sb_to(app_state_t *app, size_t first);
rubraview_window_t *chooser_sb_window(app_state_t *app);
bool fontpick_sb(app_state_t *app, rubraview_scrollbar_t *sb, double bw, double dpi);
void fontpick_sb_to(app_state_t *app, size_t first);
bool info_sb(app_state_t *app, rubraview_scrollbar_t *sb, double bw, double dpi);
void info_sb_to(app_state_t *app, size_t first);
bool help_sb(app_state_t *app, rubraview_scrollbar_t *sb, double bw, double dpi);
void help_sb_to(app_state_t *app, size_t first);
void files_bar_layout(app_state_t *app);
rubraview_rect_t files_part_rect(const app_state_t *app, rubraview_listwin_part_t part);
rubraview_rect_t list_part_rect(const app_state_t *app, const rubraview_listwin_t *lw, rubraview_listwin_part_t part);
rubraview_listwin_part_t list_hit(const app_state_t *app, const rubraview_listwin_t *lw, double x, double y, size_t count, size_t *out_index);
void settings_share(app_state_t *app, double now);
void settings_took_effect(app_state_t *app);
void settings_write_if_changed(app_state_t *app, bool say);
int shell_apply(proven_arena_t *arena, proven_u8str_view_t selection, proven_u8str_view_t menu_selection, shell_part_t types, shell_part_t menu,
                       bool all_users);
void shell_menu_take_old(app_state_t *app, proven_u8str_view_t text);
int shell_remove(bool all_users);
void shell_request_take(app_state_t *app, rubraview_shell_verb_t verb, bool whole, const proven_u8str_view_t *paths, size_t count);
void shell_requests_flush(app_state_t *app);
size_t shell_requests_pump(app_state_t *app);
bool window_asks(const app_state_t *app, bool text);   /* a card or a box up; `text`: a text box too */
bool window_taking_input(const app_state_t *app);   /* RV-256: a card or a box up: requests wait */
void app_log(app_state_t *app, const char *kind, proven_u8str_view_t text);   /* RV-256: a line in this window's log */
/* RV-374 (R406): a job's files said in the log: `words` a format of two arguments, the files said short (one path
   whole, else "N items in <folder>") and `where` (the folder or archive they go to). */
void app_log_paths(app_state_t *app, const char *kind, const char *words, const proven_u8str_view_t *paths, size_t n, proven_u8str_view_t where);
void app_log_start(app_state_t *app);
void app_log_limit(app_state_t *app);   /* general.log_limit_mb applied */
void log_show(app_state_t *app);
void log_close(app_state_t *app);
void draw_log_window(app_state_t *app);
/* RV-272: extractwin.c */
enum { XW_WORKING = 0, XW_PASSWORD, XW_DONE };
bool shell_verb_extracts(rubraview_shell_verb_t verb);
void extractwin_request(app_state_t *app, rubraview_shell_verb_t verb, const proven_u8str_view_t *paths, size_t count);
void extractwin_ask_password(app_state_t *app, proven_u8str_view_t archive, bool wrong);
void extractwin_finished(app_state_t *app, bool succeeded, bool names_asked, proven_u8str_view_t line, proven_u8str_view_t root);
size_t extractwin_pump(app_state_t *app);
void draw_extract_window(app_state_t *app);
void extractwin_check_end(app_state_t *app);
void extractwin_window_close(app_state_t *app);
void main_window_show(app_state_t *app);
void archwork_extract_windowed(app_state_t *app, const proven_u8str_view_t *paths, size_t count, int mode, proven_u8str_view_t dest);
bool archwork_windowed(const app_state_t *app);
double progress_rows(app_state_t *app, rubraview_pal_rect_t c, double y, double dpi);
size_t log_pump(app_state_t *app);
bool log_sb(app_state_t *app, rubraview_scrollbar_t *sb, double bw, double dpi);   /* RV-264 */
void log_sb_to(app_state_t *app, size_t first);
bool filejob_start(app_state_t *app, proven_u8str_view_t dir, const proven_u8str_view_t *sources, size_t n, bool moving, int basket, bool from_cut);   /* RV-258 */
bool filejob_start_viewer(app_state_t *app, proven_u8str_view_t dir, proven_u8str_view_t path, bool moving, int32_t page, proven_u8str_view_t temp_dir);   /* RV-259 */
bool filejob_busy(void);
bool filejob_moving(rubraview_pathset_t *set);   /* RV-416 */
bool filejob_put(app_state_t *app, proven_u8str_view_t dir, const proven_u8str_view_t *paths, size_t n, bool moving, int32_t folder, uint32_t batch);   /* RV-415 */
void filejob_classify_count(size_t done, size_t failed);
void filejob_classify_said(app_state_t *app, bool moving);
bool page_belongs(app_state_t *app, proven_u8str_view_t path);   /* a file there is one of the folder or list open */
const char *lang_file_in_use(void);   /* RV-289 */
void jobnotes_check(app_state_t *app);
int32_t filejob_archive_start(app_state_t *app, const rubraview_jobwire_archive_t *a, const proven_u8str_view_t *names, const size_t *only, const uint8_t *rules);
int filejob_archive_state(int32_t id, rubraview_jobwire_progress_t *p, const uint8_t **fields, size_t *len);
void filejob_archive_stop(int32_t id);
void filejob_archive_record(app_state_t *app, int32_t id);   /* RV-378: its rows into the undo history */
rubraview_fhist_fs_t fhist_fs_platform(proven_arena_t *arena);   /* RV-378: fhistfs.c */
int32_t filejob_undo_start(app_state_t *app, const rubraview_fhist_entry_t *e, bool redo);   /* RV-378: -1 not started */
int filejob_undo_state(int32_t id, rubraview_jobwire_progress_t *p, rubraview_fhist_entry_t **entry, rubraview_jobwire_undo_done_t *d);
void undo_job_poll(app_state_t *app);   /* RV-378: each pass */
void filejob_archive_forget(int32_t id);   /* RV-292: notes of jobs that did not end as they should, said in the log */
int jobproc_main(const wchar_t *pipe_name);   /* RV-289: `--file-job <pipe>` */
size_t time_left_text(char *out, size_t cap, double seconds);   /* "About 3 min 5 s left" (progresscard.c) */
bool filejob_same_recycles_copy(void);
/* RV-260 (D-312): files into the archive the open-file screen shows */
typedef struct arcadd_row { size_t index; const char *source, *archive, *name; uint64_t ssize, tsize; int64_t smtime, tmtime; } arcadd_row_t;
void arcadd_paths(app_state_t *app, const proven_u8str_view_t *paths, size_t n, bool moving);
void arc_reopen_at(app_state_t *app, proven_u8str_view_t path, size_t page);
size_t arcadd_rows(arcadd_row_t *out, size_t cap);
uint32_t arcadd_version(void);
bool arcadd_busy(void);
void arcadd_answer(app_state_t *app, size_t index, rubraview_fileop_answer_t answer);
void arcadd_answer_all(app_state_t *app, rubraview_fileop_answer_t answer);
void arcadd_poll(app_state_t *app);
/* RV-258's last step: names taken by an extraction (archwork.c), asked in the clashes window */
typedef struct xclash_row { size_t index; const char *coming, *there; uint64_t csize, tsize; int64_t cmtime, tmtime; } xclash_row_t;
size_t archwork_clash_rows(xclash_row_t *out, size_t cap);
uint32_t archwork_clash_version(void);
void archwork_clash_answer(app_state_t *app, size_t id, rubraview_fileop_answer_t answer);
void archwork_clash_answer_all(app_state_t *app, rubraview_fileop_answer_t answer);
void archwork_clash_shutdown(void);
void arcadd_quit(void);
bool arcadd_asking(void);
void arcadd_format_answer(app_state_t *app, int which);
bool arcadd_press(app_state_t *app, double x, double y);
void draw_arcadd_card(app_state_t *app, double win_w, double win_h, double dpi);
size_t filejob_pump(app_state_t *app);
void filejob_shutdown(app_state_t *app);
void clashwin_show(app_state_t *app);
void clashwin_close(app_state_t *app);
void clashwin_toggle(app_state_t *app);
void draw_clash_window(app_state_t *app);
/* RV-333 (R389): ratings in XMP sidecars, and the sidecar going with its picture (rating.c) */
int32_t rating_of(proven_u8str_view_t path);                           /* 1..5, -1 rejected, 0 none or not known yet */
size_t rating_text(char *buf, size_t cap, int32_t rating);             /* stars, "✕", "" */
bool rating_of_action(proven_u8str_view_t action, int32_t *rating);
void rating_set(app_state_t *app, int32_t rating);                     /* the picture on screen */
void rating_set_picked(app_state_t *app, int32_t rating);              /* the file browser's */
void rating_changed(app_state_t *app);
void rating_pump(app_state_t *app);
void rating_free(void);
void rating_file_show(proven_u8str_view_t path);   /* the rating inside the file, for the Information window */
int rating_file_row(int32_t *stars, bool *writing, bool *failed);
bool rating_file_set(int32_t stars);
bool rating_file_poll(void);
void sidecar_moved(app_state_t *app, proven_u8str_view_t from, proven_u8str_view_t to, uint32_t batch);
void sidecar_copied(app_state_t *app, proven_u8str_view_t from, proven_u8str_view_t to, uint32_t batch);
void sidecar_removed(app_state_t *app, proven_u8str_view_t path, bool for_good, uint32_t batch);

/* RV-336 (R390): the date taken and the position changed (exifwork.c) */
enum { EXIF_TYPE_DATE = 0, EXIF_TYPE_PLACE, EXIF_TYPE_SHIFT };
bool exif_can_edit(proven_u8str_view_t path);
bool exif_undo_there(app_state_t *app, proven_u8str_view_t path);
void exif_type_begin(app_state_t *app, int target, proven_u8str_view_t path, proven_u8str_view_t now);
int exif_type_target(void);
void exif_typed(app_state_t *app);
void exif_clear(app_state_t *app, int target, proven_u8str_view_t path);
void exif_undo(app_state_t *app, proven_u8str_view_t path);
void exif_pump(app_state_t *app);
bool exif_busy(void);
void exif_free(void);

/* RV-351 (R388): the same files of the folder shown (dupwin.c) */
void dupwin_show(app_state_t *app);
void dupwin_close(app_state_t *app);
size_t dupwin_pump(app_state_t *app);
void draw_dupwin(app_state_t *app);
bool dupwin_can(const app_state_t *app);
size_t clash_pump(app_state_t *app);
int shell_wipe(bool all_users);
void show_frame(app_state_t *app, size_t frame_index);
void skip_dirs_table_rows(app_state_t *app);
void skip_dirs_take_old(app_state_t *app);
bool slide_ready(const app_state_t *app);
void slidepop_close(app_state_t *app);
/* RV-237: the volume's bar */
void volpop_open_at(app_state_t *app, rubraview_rect_t button);
void volpop_open_main(app_state_t *app);
void volpop_close(app_state_t *app);
void draw_volpop(app_state_t *app);
bool volpop_press(app_state_t *app, double x, double y);
bool volpop_motion(app_state_t *app, double x, double y);
bool volpop_release(app_state_t *app);
bool volpop_key(app_state_t *app, rubraview_key_combo_t combo);
bool volume_tile_wheel(app_state_t *app, double x, double y, double notches);
int volume_percent(const app_state_t *app);
void slides_follow_screen(app_state_t *app);
void source_close(app_state_t *app);
void speed_set(app_state_t *app, double speed);
double media_rate(const app_state_t *app);   /* D-271: the speed asked times the match to the screen */
void media_resample_follow(app_state_t *app);
void media_blend_drop(app_state_t *app);
/* RV-270 (D-330): filmadjust.c */
void film_adjust_load(app_state_t *app);
bool film_adjust_on(const app_state_t *app);
void film_adjust_changed(app_state_t *app);
void film_grade_drop(app_state_t *app);
bool film_grade_frame(app_state_t *app, app_page_t *page, const rubraview_video_frame_t *frame);
void film_upscale_prepare(app_state_t *app);
bool film_upscale_draw(app_state_t *app, const app_page_t *page, rubraview_mat3x2_t oriented, double opacity);
void film_panel_toggle(app_state_t *app);
void film_panel_relayout(app_state_t *app);
bool film_panel_press(app_state_t *app, double px, double py);
bool film_panel_drag(app_state_t *app, double px, double py);
void film_panel_draw(app_state_t *app);
proven_u8str_view_t film_adjust_caption(const app_state_t *app);
int speed_text(proven_mem_mut_t buffer_view, double speed);
void speed_tile_move(app_state_t *app, double y, bool detached);
void speed_tile_press(app_state_t *app, double y, bool detached, bool interval);
void speed_tile_release(app_state_t *app, bool detached);
bool spread_composition(app_state_t *app, rubraview_composition_t *out);
size_t spread_for_chosen_page(app_state_t *app, int32_t page);
void page_over(app_state_t *app, bool forward);
size_t spread_for_first_page(app_state_t *app);   /* Home and round again: paired from the first picture */   /* RV-224: two pages paired one page later or earlier */
size_t spread_index_for_page(const app_state_t *app, int32_t page_index);
void startup_without_file(app_state_t *app, bool no_file);
void station_alts_note(const rubraview_playlist_entry_t *e);
int32_t station_connecting_page(const app_state_t *app);
void station_job_poll(app_state_t *app);
void film_ahead_poll(app_state_t *app);   /* RV-261: the next film opened ahead at a steady moment */
void media_next_drop(app_state_t *app);   /* RV-416 */
void film_ahead_drop(app_state_t *app);   /* RV-261: let the film opened ahead go (off this thread) */
void media_close_wait(void);             /* RV-261: the films being closed off the UI thread, waited for */
void station_title_poll(app_state_t *app);
bool strip_active(const app_state_t *app);
void strip_cells_free(app_state_t *app);
void strip_cells_reset(app_state_t *app);
uint32_t strip_fade(uint32_t argb, double k);
void strip_follow(app_state_t *app, size_t page);
double strip_page_height(void *context, size_t index);
void strip_peek(app_state_t *app);
bool strip_press(app_state_t *app, double x, double y);
rubraview_pal_rect_t strip_rect(const app_state_t *app);
double strip_scroll_by(app_state_t *app, double delta);
double strip_shown(const app_state_t *app);
void strip_step(app_state_t *app, double dt);
void strip_title_plan(app_state_t *app);
double strip_width(app_state_t *app, double win_w);
void sub_list_choose(app_state_t *app, int32_t row);
void sub_list_open_at(app_state_t *app, double x, double y);
rubraview_rect_t sub_list_rect(const app_state_t *app, size_t *out_rows);
bool sub_tile_anchor(app_state_t *app, double *x, double *y);
void sub_tile_result(app_state_t *app, rubraview_tap_result_t r);
void subbox_drag_motion(app_state_t *app, double x, double y);
rubraview_rect_t subbox_geometry(app_state_t *app, double win_w, double win_h, double *out_font);
bool subbox_live(app_state_t *app);
rubraview_subbox_place_t subbox_place(app_state_t *app);
bool subbox_press(app_state_t *app, double x, double y, bool buttons_only);
proven_arena_t *subs_arena(app_state_t *app, size_t need);
void subs_close(app_state_t *app);
size_t subs_edit_room(const app_state_t *app);
bool subs_may_leave(app_state_t *app);
size_t subs_pump(app_state_t *app);
void subs_show(app_state_t *app);
rubraview_subtitle_track_t subtitle_find(proven_arena_t *arena, proven_u8str_view_t video_path,
                                                proven_u8str_view_t *out_name, const char **out_why);
void subtitle_say(app_state_t *app);
void subtitle_select(app_state_t *app, int32_t index);
size_t subtitle_track_indices(const app_state_t *app, int32_t *out, size_t capacity);
void subtitles_toggle(app_state_t *app);
void sync_menubox_tiles(app_state_t *app);
void takeout_begin(app_state_t *app);
void takeout_end(app_state_t *app);
void takeout_step(app_state_t *app);
void target_begin(app_state_t *app, bool moving, bool from_picker);
void target_browse(app_state_t *app);
const char *browse_start_dir(app_state_t *app, bool from_picker);   /* RV-313 */

/* RV-315: a small window's page that scrolls when the window is shorter than it, and its buttons in wrapping rows (dlgpage.c) */
/* The width the content has: the window's, less the bar when one is shown. */
double dlgpage_width(const dlgpage_t *p, double w, double dpi);
/* After the content (drawn at y - scroll): how tall it came out; the bar drawn when needed. True: draw again (the bar came or went). */
bool dlgpage_end(dlgpage_t *p, rubraview_renderer_t *r, double w, double h, double content, double px, double py, double dpi);
bool dlgpage_end_in(dlgpage_t *p, rubraview_renderer_t *r, double x, double y, double w, double h, double content, double px, double py, double dpi);
bool dlgpage_wheel(dlgpage_t *p, double delta, double dpi);
bool dlgpage_press(dlgpage_t *p, double x, double y);
bool dlgpage_held(dlgpage_t *p, double x, double y);
bool dlgpage_release(dlgpage_t *p);
/* Buttons sized to their words, in rows that wrap, against `right` from `y`; their rectangles to `out`; returns how tall. */
double dlgpage_buttons(rubraview_renderer_t *r, const char *const *words, size_t n, double left, double right, double y, double size,
                       double pad_x, double min_w, double bh, double gap, rubraview_pal_rect_t *out);

/* RV-314: Rubraview's own window for choosing a folder, files or where to save (choose.c, D-384) */
typedef void (*choose_done_fn)(app_state_t *app, void *ctx, bool accepted, const proven_u8str_view_t *paths, size_t count, uint32_t filter);
typedef struct choose_opts {
    int mode;                               /* a rubraview_choose_mode_t */
    const char *title;
    proven_u8str_view_t start_dir, name;    /* where it opens ("" where it was left), the name offered (saving) */
    const rubraview_file_filter_t *filters;
    size_t filter_count;
    uint32_t filter;
    void *over;                             /* the asking window's native handle (NULL: the main window) */
} choose_opts_t;
bool choose_ask(app_state_t *app, const choose_opts_t *o, choose_done_fn done, void *ctx);
size_t choose_pump(app_state_t *app);
bool choose_mode_take(const wchar_t *hex);
bool choose_mode_on(void);
bool choose_lists(proven_u8str_view_t name, bool is_directory);
void choose_begin(app_state_t *app);
void choose_end(app_state_t *app);
bool choose_title(app_state_t *app);
bool choose_button(app_state_t *app, picker_button_t button);
bool choose_activate(app_state_t *app, const rubraview_fs_entry_t *entry);
const char *choose_open_word(void);
int32_t choose_bottom_list(picker_button_t *out);
void choose_draw_foot(app_state_t *app, double win_w, double win_h, double dpi);
bool choose_event(app_state_t *app, const rubraview_window_event_t *event);
size_t choose_watch(app_state_t *app);
void target_commit(app_state_t *app);
bool text_action(app_state_t *app, proven_u8str_view_t action);
bool text_active(const app_state_t *app);
size_t text_block_start(const text_page_t *t, size_t i);
void text_close(app_state_t *app);
uint32_t text_colour(app_state_t *app, const char *key, uint32_t fallback);
double text_dpi(app_state_t *app);
void text_drag(app_state_t *app, double x, double y);
int text_enc_now(const app_state_t *app);
void text_encoding_set(app_state_t *app, rubraview_textenc_t next);
const char *text_encoding_shown(const app_state_t *app);
void text_find_step(app_state_t *app, bool forward);
void text_free_blocks(text_page_t *t);
uint32_t text_ink(app_state_t *app, uint32_t *paper);
double text_line_h(app_state_t *app);
bool text_moving(const app_state_t *app);
bool text_next_joined(const text_page_t *t, size_t i);
bool text_pages_mode(const app_state_t *app);
size_t text_para_at_y(text_page_t *t, double y);
int text_percent(const app_state_t *app);
void text_prepare(app_state_t *app);
bool text_press(app_state_t *app, double x, double y, uint32_t mods);
double text_px(app_state_t *app);
bool text_rebuild(app_state_t *app);
bool text_release(app_state_t *app, double x, double y);
void text_reset_heights(app_state_t *app, text_page_t *t);
void text_scroll_by(app_state_t *app, double dy);
double text_scroll_max(text_page_t *t);
void text_scroll_to(text_page_t *t, double y);
double text_scroll_y(text_page_t *t);
double text_spacing(app_state_t *app);
void text_tick(app_state_t *app, double now);
void text_tops(text_page_t *t);
bool text_wheel(app_state_t *app, double notches, uint32_t mods);
bool text_with_bytes(app_state_t *app, int32_t index, rubraview_textenc_t want, bool by_hand);
bool text_wraps(app_state_t *app);
/* RV-293: the one edit control's keys, typing and pointer (editbox.c) */
enum { EDITBOX_UNDO = 1, EDITBOX_CUT, EDITBOX_COPY, EDITBOX_PASTE, EDITBOX_DELETE, EDITBOX_ALL };
void editbox_text(rubraview_editctl_t *ec, proven_u8str_view_t text, bool typed);
bool editbox_key(rubraview_window_t *window, rubraview_editctl_t *ec, rubraview_key_combo_t combo, bool secret);
size_t editbox_shown_at(rubraview_renderer_t *r, proven_u8str_view_t shown, double size, double x0, double x);
int editbox_clicks(editbox_clicks_t *c, double x, double y, double now);
void editbox_press(rubraview_editctl_t *ec, size_t at, int clicks, bool shift);
void editbox_menu_do(rubraview_window_t *window, rubraview_editctl_t *ec, int what, bool secret);
void editbox_draw(rubraview_renderer_t *r, const rubraview_editctl_t *ec, editbox_view_t *v, proven_u8str_view_t comp, bool focused, uint32_t text_argb, double dpi);
size_t editbox_hit(rubraview_renderer_t *r, const rubraview_editctl_t *ec, const editbox_view_t *v, double x);
bool editbox_pointer_down(rubraview_renderer_t *r, rubraview_editctl_t *ec, editbox_view_t *v, double x, double y, bool shift);
bool editbox_pointer_move(rubraview_renderer_t *r, rubraview_editctl_t *ec, editbox_view_t *v, double x);
void editbox_begin(rubraview_editctl_t *ec, char *buf, size_t cap, bool lines);
void thumbs_wake(void *context);
void tick_timers(app_state_t *app, double dt);
void tiles_reset(app_state_t *app);
void tiles_take_all(app_state_t *app);
bool titlebar_click(app_state_t *app, double x, double y);
bool titlebar_release(app_state_t *app, double x, double y);   /* RV-257 */
bool tmenu_key(app_state_t *app, rubraview_key_combo_t combo);
bool tmenu_press(app_state_t *app, double x, double y);
bool tmenu_wheel(app_state_t *app, double x, double y, double delta);
bool shuffle_step(app_state_t *app, int direction);
void shuffle_note_screen(app_state_t *app);
int32_t tmenu_win_w(const app_state_t *app);
void toggle_slideshow(app_state_t *app);
proven_u8str_view_t toolbox_caption(const app_state_t *app, const rubraview_box_tile_t *tile_in, bool *out_enabled);
void toolbox_detach(app_state_t *app, int32_t screen_x, int32_t screen_y, bool follow_pointer);
void toolbox_dock(app_state_t *app, double client_x, double client_y);
const char *toolbox_profile_name(const app_state_t *app);
void toolbox_refresh(app_state_t *app);
void toolbox_window_pump(app_state_t *app);
void tracks_prepare(app_state_t *app, proven_u8str_view_t video_path);
void triage_curate(app_state_t *app, int32_t digit);
void triage_delete(app_state_t *app, bool permanent);
void ui_font_apply_all(app_state_t *app);
void unload_all_pages(app_state_t *app);
void update_precache(app_state_t *app);
void update_window_title(app_state_t *app);
/* RV-393: SMB-aware adaptive I/O governor runtime */
void iogov_rt_set_path(proven_u8str_view_t path);
void iogov_rt_set_media_state(bool playing, bool starting);
void iogov_rt_note_media_busy(double seconds);
void iogov_rt_note_media_stalled(double seconds);
void iogov_rt_note_nav(void);
bool iogov_rt_rapid_nav(void);
void iogov_rt_wake_all(void);
void iogov_rt_limits(size_t *max_ahead, size_t *max_behind, bool *allow_bg_crawl,
                     int32_t *effective_tier, double *ewma_latency_ms);
bool iogov_rt_allow_bg_crawl(void);
bool iogov_rt_try_acquire(int32_t prio, uint32_t *retry_ms);
void iogov_rt_follow(app_state_t *app);
void iogov_rt_release(int32_t prio, double latency_ms, uint64_t bytes, bool ok);
bool iogov_rt_pace_begin(void *ctx, bool hurried, atomic_int *stop_flag);
void read_slow_played(atomic_int *stop);   /* the VM checks' slow share (viewread.c) */
bool iogov_rt_pace_begin_within(atomic_int *stop_flag, double max_wait_seconds);
void media_end_resume(app_state_t *app);
void iogov_rt_pace_end(void *ctx, bool hurried, double latency_ms, uint64_t bytes, bool ok);
bool iogov_rt_pace_bg_atomic(atomic_bool *stop_flag, int32_t prio);
uint32_t iogov_rt_bg_pause_ms(void);
/* RV-393: async image decode worker pool */
void decodepool_stop(void);
void decodepool_reset_source(app_state_t *app);
bool strip_name_press(app_state_t *app, bool detached, double x, double y);   /* RV-400 */
bool strip_name_drag(app_state_t *app, bool detached, double x, double y);
bool strip_name_release(app_state_t *app);
void strip_name_let_go(app_state_t *app);
bool strip_name_key(app_state_t *app, rubraview_key_combo_t combo);
void decodepool_leave_archive(app_state_t *app);   /* RV-398 */
bool preview_suffices(const app_state_t *app, int32_t index);   /* RV-398 */
bool decodepool_submit_one(app_state_t *app, size_t page_index, int32_t max_side, uint8_t priority, bool upgrade);
void decodepool_plan(app_state_t *app, size_t current, int32_t direction, size_t want_ahead, size_t want_behind);
bool decodepool_wait_brief(app_state_t *app, size_t page_index, uint32_t timeout_ms);
bool decodepool_take(app_state_t *app, size_t max_uploads);
bool decodepool_has_pending(void);
int32_t decodepool_preview_side(app_state_t *app);
void decodepool_remap_index(app_state_t *app, size_t old_index, size_t new_index);
/* RV-393: instant single-file open, deferred recent, async remote subtitles, scrub seek */
void folder_list_poll(app_state_t *app);
void folder_list_drop(app_state_t *app);
bool folder_list_retry(app_state_t *app);
void recent_flush(app_state_t *app, bool force);
void subtitle_job_poll(app_state_t *app);
void subtitle_wait_poll(app_state_t *app);
int32_t subtitle_wanted(const app_state_t *app);   /* the track shown, or being read; -1 none */
void subtitle_job_drop(app_state_t *app);
void subtitle_job_remap_page(app_state_t *app, int32_t old_page, int32_t new_page);
void shuffle_reset_after_splice(app_state_t *app);
void play_seek_scrub(app_state_t *app, double seconds, bool dragging);
void view_hold_tick(app_state_t *app);
bool visualizer_live(const app_state_t *app);
proven_arena_t *window_block_arena(app_state_t *app, struct window_block *wb);
void window_block_give(app_state_t *app, struct window_block *wb);
proven_arena_t *window_block_take(app_state_t *app, struct window_block *wb);
void zoom_cycle(app_state_t *app);
void zoom_leave_real_fit(app_state_t *app);
void zoom_say(app_state_t *app);
void zoom_step(app_state_t *app, bool larger);
bool zoom_tile_wheel(app_state_t *app, double x, double y, double notches);

#endif
