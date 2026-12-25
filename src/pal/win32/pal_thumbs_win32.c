/*
 * The picker's thumbnails, made on a thread of their own (D-34). See
 * pal_thumbs.h. Everything this thread touches is its own: its COM
 * apartment, its WIC factory, its scratch arena, the file handles it
 * opens. The main thread and it share only the two queues below, under
 * one lock.
 */
#ifdef _WIN32
#define COBJMACROS
#include "rubraview/core.h"
#include <windows.h>
#include <wincodec.h>
#include <objbase.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <shlwapi.h>
#include "rubraview/history.h"
#include "rubraview/settings.h"
#include <stdlib.h>
#include <string.h>

#include "rubraview/stream.h"
#include "rubraview/pal/pal_thumbs.h"
#include "rubraview/pal/pal_fs.h"
#include "rubraview/pal/pal_time.h"
#include "rubraview/thumbq.h"
#include "rubraview/thumb.h"
#include "rubraview/pagesource.h"
#include "rubraview/glob.h"
#include "rubraview/path.h"
#include "rubraview/detail.h"
#include "rubraview/avif_read.h"
#include "rubraview/qoi.h"
#include "rubraview/bigtiff.h"
#include "rubraview/pal/pal_image_wic_internal.h"
#include "rubraview/pal/pal_image.h"
#include "rubraview/textenc.h"
#include "rubraview/media_head.h"
#include <winioctl.h>

#define FILE_PATH 4096   /* a path for kernel32's own calls, UTF-16; the shell's stay short (RFC-0017 F-14) */

#define TEXT_TILE_W 192   /* RV-135: a text file's tile, a page */
#define TEXT_TILE_H 256
static uint8_t *text_page_small(proven_arena_t *scratch, proven_u8str_view_t path, double aspect, int32_t *out_w, int32_t *out_h);

/* Defined here so the link does not depend on which MinGW carries it. */
static const GUID RV_IID_IShellItemImageFactory_T = {0xBCC18B79, 0xBA16, 0x442F, {0x80, 0xC4, 0x8A, 0x59, 0xC3, 0x0C, 0x46, 0x3B}};

#define THUMB_JOBS 256
#define THUMB_RESULTS 64
#define THUMB_SCRATCH_BYTES (48u << 20)   /* a comic page inflated, plus its list */
#define THUMB_MAX_WIDTH 96
#define THUMB_BLUR 1
#define THUMB_KEEP 0.78
#define THUMB_DECODE_SIDE 256
#define FOLDER_TRIES 3
#define OWN_FILE_MAX (64u << 20)             /* an AVIF, a JPEG XL or a BigTIFF read whole for its small picture */

/* Owner, 2026-09-25: an archive's first page within a time limit, given up
   when the reading looks too slow to finish in it. */
#define ARCHIVE_7Z_MAX_FILE (24u << 20)        /* a solid block past this is streamed, not held */
#define ARCHIVE_MAX_ENTRY (24u << 20)
#define ARCHIVE_MAX_COST (64u << 20)           /* bytes decoded before the first page, at most */

struct rubraview_thumbs {
    SRWLOCK lock;
    CONDITION_VARIABLE wake_worker;
    HANDLE thread;
    bool stop;
    bool working;

    rubraview_thumbq_t queue;
    rubraview_thumb_job_t jobs[THUMB_JOBS];
    rubraview_thumb_result_t results[THUMB_RESULTS];
    size_t result_count;

    char pictures[512], films[512], archives[512];
    size_t pictures_len, films_len, archives_len;
    char keep_out[4096];   /* R396, under the lock */
    size_t keep_out_len;
    rubraview_io_pace_begin_fn pace_begin;
    rubraview_io_pace_end_fn   pace_end;
    void                      *pace_ctx;
    atomic_int                 stop_atomic;
    rubraview_thumbs_wake_fn wake;
    void *context;
};

/* ---- the shell's picture ---- */

static uint8_t *shell_picture(proven_u8str_view_t path, int32_t side, SIIGBF how, int32_t *out_w, int32_t *out_h) {
    uint8_t *result = NULL;
    char narrow[MAX_PATH * 4];
    WCHAR wide[MAX_PATH * 2];
    if (path.size == 0 || path.size >= sizeof(narrow)) return NULL;
    if (rubraview_stream_is_address(path)) return NULL;   /* RV-157: a station is not the shell's to look at */
    proven_sys_mem_copy(narrow, path.ptr, path.size);
    narrow[path.size] = '\0';
    /* The shell's parser, unlike CreateFile, does not take '/' for a
       separator — and a listing joins the folder and the name with '/'. */
    for (size_t i = 0; i < path.size; ++i) {
        if (narrow[i] == '/') narrow[i] = '\\';
    }
    IShellItemImageFactory *factory = NULL;
    if (MultiByteToWideChar(CP_UTF8, 0, narrow, -1, wide, MAX_PATH * 2) > 0 &&
        SUCCEEDED(SHCreateItemFromParsingName(wide, NULL, &RV_IID_IShellItemImageFactory_T, (void**)&factory)) &&
        factory) {
        SIZE size = { side, side };
        HBITMAP bitmap = NULL;
        if (SUCCEEDED(factory->lpVtbl->GetImage(factory, size, how, &bitmap)) &&
            bitmap) {
            BITMAP info;
            if (GetObjectW(bitmap, sizeof(info), &info) && info.bmWidth > 0 && info.bmHeight > 0 &&
                info.bmWidth <= 4096 && info.bmHeight <= 4096) {
                int32_t w = info.bmWidth, h = info.bmHeight;
                uint8_t *pixels = (uint8_t*)rubraview_malloc_product((size_t)w, (size_t)h, 4u);
                BITMAPINFO bi = {0};
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = w;
                bi.bmiHeader.biHeight = -h;   /* top row first */
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;
                HDC dc = GetDC(NULL);
                if (pixels && dc && GetDIBits(dc, bitmap, 0, (UINT)h, pixels, &bi, DIB_RGB_COLORS) == h) {
                    result = pixels;
                    pixels = NULL;
                    *out_w = w;
                    *out_h = h;
                }
                if (dc) ReleaseDC(NULL, dc);
                rubraview_free(pixels);
            }
            DeleteObject(bitmap);
        }
        factory->lpVtbl->Release(factory);
    }
    return result;
}

uint8_t *rubraview_pal_shell_thumbnail_bgra(proven_u8str_view_t path, int32_t side, int32_t *out_w, int32_t *out_h) {
    /* THUMBNAILONLY: the picture itself, never the generic icon. */
    return shell_picture(path, side, SIIGBF_BIGGERSIZEOK | SIIGBF_THUMBNAILONLY, out_w, out_h);
}

/* ---- what the file is: its size as shown, its length (owner, 2026-10-16; RV-210: by our own parsers) ---- */

#define FILETIME_UNIX_EPOCH 116444736000000000LL

static int64_t unix_seconds(FILETIME ft) {
    int64_t ticks = (int64_t)(((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime);
    return (ticks - FILETIME_UNIX_EPOCH) / 10000000LL;   /* as pal_fs_win32 gives a listing's times */
}

/* The source's reads: at an offset, a handle opened for no particular order. */
static bool handle_read(void *context, uint64_t at, uint8_t *dst, size_t len, size_t *out_got) {
    HANDLE file = (HANDLE)context;
    size_t total = 0;
    while (total < len) {
        OVERLAPPED where = { .Offset = (DWORD)(at + total), .OffsetHigh = (DWORD)((at + total) >> 32) };
        DWORD want = len - total > (1u << 30) ? (1u << 30) : (DWORD)(len - total), got = 0;
        if (!ReadFile(file, dst + total, want, &got, &where) || got == 0) break;
        total += got;
    }
    *out_got = total;
    return total > 0;
}

static bool wide_path(proven_u8str_view_t path, WCHAR *wide, int cap) {
    char narrow[MAX_PATH * 4];
    if (path.size == 0 || path.size >= sizeof(narrow)) return false;
    proven_sys_mem_copy(narrow, path.ptr, path.size);
    narrow[path.size] = '\0';
    for (size_t i = 0; i < path.size; ++i) if (narrow[i] == '/') narrow[i] = '\\';
    return MultiByteToWideChar(CP_UTF8, 0, narrow, -1, wide, cap) > 0;
}

/* A file's facts by media_head over `src` (the calling thread's own); its time too. False when it cannot be opened. */
static void (*g_pace_wake)(void);

void rubraview_pal_io_pace_set_wake(void (*wake_all)(void)) { g_pace_wake = wake_all; }

/* Kept online only (a cloud drive's placeholder, a tape's): reading it would fetch it. */
#define ATTR_NOT_HERE (FILE_ATTRIBUTE_OFFLINE | 0x00040000u /* RECALL_ON_OPEN */ | 0x00400000u /* RECALL_ON_DATA_ACCESS */)

static bool head_facts(rubraview_head_src_t *src, proven_u8str_view_t path, rubraview_media_facts_t *out, int64_t *out_mtime) {
    *out = (rubraview_media_facts_t){0};
    WCHAR wide[FILE_PATH];
    if (!rubraview_pal_path_wide(path, wide, FILE_PATH)) return false;   /* RFC-0017 F-14: a long one too */
    HANDLE file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                              FILE_FLAG_RANDOM_ACCESS | FILE_FLAG_OPEN_NO_RECALL, NULL);   /* not sequential: the cache would read on far past 64 KB */
    if (file == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION info;
    bool ok = GetFileInformationByHandle(file, &info) != 0;
    if (ok) {
        if (out_mtime) *out_mtime = unix_seconds(info.ftLastWriteTime);
        if (!(info.dwFileAttributes & ATTR_NOT_HERE)) {   /* R440.6: one kept online stays there, its facts not known */
            rubraview_head_src_reset(src, handle_read, rubraview_mem_mut(file, ((uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow));
            (void)rubraview_media_head_read(src, rubraview_path_basename(path), out);
        }
    }
    CloseHandle(file);
    return ok;
}

static _Thread_local rubraview_head_src_t g_thumb_head;   /* the thumbnail thread's */

/* ---- a picture in memory, decoded small ---- */

/* An archive's page is bytes, not a file the shell can see: WIC decodes
   it, scaled down on the way (a comic page at full size is tens of MB). */
static _Thread_local int32_t g_decoded_w, g_decoded_h;   /* the last decoded picture's own size, each thumbnail thread its own */

static uint8_t *decode_small_bgra(IWICImagingFactory *factory, proven_mem_view_t data_view, int32_t side,
                                  int32_t *out_w, int32_t *out_h) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    g_decoded_w = g_decoded_h = 0;
    if (!factory || !data || size == 0 || size > 0xFFFFFFFFu) return NULL;
    uint8_t *result = NULL;
    IWICStream *stream = NULL;
    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICBitmapScaler *scaler = NULL;
    IWICFormatConverter *converter = NULL;
    UINT w = 0, h = 0;
    /* RV-110: by the road a page takes, so an AVIF or a JPEG XL Windows has
       no codec for gets its small picture too. Ours decode at full size. */
    if ((decoder = rubraview_wic_decoder_for_bytes(factory, rubraview_mem_view(data, size), &stream)) != NULL &&
        SUCCEEDED(IWICBitmapDecoder_GetFrame(decoder, 0, &frame)) && frame &&
        SUCCEEDED(IWICBitmapFrameDecode_GetSize(frame, &w, &h)) && w > 0 && h > 0) {
        if (w < 0x7FFFFFFF && h < 0x7FFFFFFF) { g_decoded_w = (int32_t)w; g_decoded_h = (int32_t)h; }
        double scale = (double)side / (double)(w > h ? w : h);
        if (scale > 1.0) scale = 1.0;
        UINT sw = (UINT)((double)w * scale + 0.5), sh = (UINT)((double)h * scale + 0.5);
        if (sw < 1) sw = 1;
        if (sh < 1) sh = 1;
        if (SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(factory, &scaler)) && scaler &&
            SUCCEEDED(IWICBitmapScaler_Initialize(scaler, (IWICBitmapSource*)frame, sw, sh, WICBitmapInterpolationModeFant)) &&
            SUCCEEDED(IWICImagingFactory_CreateFormatConverter(factory, &converter)) && converter &&
            SUCCEEDED(IWICFormatConverter_Initialize(converter, (IWICBitmapSource*)scaler, &GUID_WICPixelFormat32bppBGRA,
                                                     WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom))) {
            uint8_t *pixels = (uint8_t*)rubraview_malloc_product((size_t)sw, (size_t)sh, 4u);
            if (pixels && SUCCEEDED(IWICFormatConverter_CopyPixels(converter, NULL, sw * 4u, sw * sh * 4u, pixels))) {
                result = pixels;
                pixels = NULL;
                *out_w = (int32_t)sw;
                *out_h = (int32_t)sh;
            }
            rubraview_free(pixels);
        }
    }
    if (converter) IWICFormatConverter_Release(converter);
    if (scaler) IWICBitmapScaler_Release(scaler);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (decoder) IWICBitmapDecoder_Release(decoder);
    if (stream) IWICStream_Release(stream);
    return result;
}

/* RV-110: a file the shell has no picture for, when it is one the
   viewer reads without Windows' codec (the shell needs it; an AVIF, a
   JPEG XL) or by rewriting it first (a BigTIFF); RV-328: any picture at a path the shell cannot take. */
static uint8_t *own_file_small(IWICImagingFactory *factory, proven_u8str_view_t path, int32_t *out_w, int32_t *out_h) {
    uint8_t *result = NULL;
    rubraview_fs_mapping_t map = {0};
    if (!rubraview_pal_fs_map(path, &map)) return NULL;
    if (map.size <= OWN_FILE_MAX &&
        (rubraview_path_win_wants_literal(path) ||   /* RV-328: a path the shell cannot take (long, a name ending in a dot) */
         rubraview_avif_is(rubraview_mem_view(map.data, (size_t)map.size)) || rubraview_image_is_jxl(rubraview_mem_view(map.data, (size_t)map.size)) ||
         rubraview_bigtiff_is(rubraview_mem_view(map.data, (size_t)map.size)) ||
         rubraview_qoi_info(rubraview_mem_view(map.data, (size_t)map.size), NULL, NULL))) {   /* RV-338 */
        result = decode_small_bgra(factory, rubraview_mem_view(map.data, (size_t)map.size), THUMB_DECODE_SIDE, out_w, out_h);
    }
    rubraview_pal_fs_unmap(&map);
    return result;
}

/* ---- an archive's first page ----
   Mapped (owner, 2026-09-29): its index is read where it lies and only the
   first page's bytes are touched, so a book of several GB gets its cover
   as quickly as a small one. It used to be read in timed pieces into a
   buffer committed at the archive's whole size, which a large book did
   not finish within 1.5 s — or could not even commit. A first page that
   needs more than ARCHIVE_MAX_COST decoded before it (deep in a solid 7z
   block) is let go, so one book cannot hold the queue up. */
static uint8_t *archive_first_page(proven_arena_t *scratch, IWICImagingFactory *factory, proven_u8str_view_t path,
                                   proven_u8str_view_t picture_filter, int32_t *out_w, int32_t *out_h) {
    uint8_t *result = NULL;
    rubraview_fs_mapping_t map = {0};
    if (!rubraview_pal_fs_map(path, &map)) return NULL;
    if (map.size <= (uint64_t)SIZE_MAX) {
        rubraview_page_source_t source = rubraview_page_source_from_archive(
            scratch, rubraview_mem_view(map.data, (size_t)map.size), path, picture_filter, RUBRAVIEW_CODEPAGE_AUTO,
            ARCHIVE_MAX_ENTRY, ARCHIVE_7Z_MAX_FILE);
        if (source.page_count > 0 && rubraview_page_source_read_cost(&source, 0) <= ARCHIVE_MAX_COST) {
            rubraview_page_bytes_t page = rubraview_page_source_read(scratch, &source, 0, ARCHIVE_MAX_ENTRY);
            if (page.ok && page.data.size > 0) {
                result = decode_small_bgra(factory, rubraview_mem_view((const uint8_t*)page.data.ptr, page.data.size),
                                           THUMB_DECODE_SIDE, out_w, out_h);
            }
        }
        rubraview_page_source_close(&source);
    }
    rubraview_pal_fs_unmap(&map);
    return result;
}

/* RV-207: a picture inside an archive listed in the open-file screen — found by its name among the archive's
   pictures, read under the same limits as a cover (one deep in a solid 7z block is let go). */
static uint8_t *archive_entry_page(proven_arena_t *scratch, IWICImagingFactory *factory, proven_u8str_view_t path,
                                   proven_u8str_view_t inner, proven_u8str_view_t picture_filter, int32_t *out_w, int32_t *out_h) {
    uint8_t *result = NULL;
    rubraview_fs_mapping_t map = {0};
    if (!rubraview_pal_fs_map(path, &map)) return NULL;
    if (map.size <= (uint64_t)SIZE_MAX) {
        rubraview_page_source_t source = rubraview_page_source_from_archive(
            scratch, rubraview_mem_view(map.data, (size_t)map.size), path, picture_filter, RUBRAVIEW_CODEPAGE_AUTO,
            ARCHIVE_MAX_ENTRY, ARCHIVE_7Z_MAX_FILE);
        for (size_t i = 0; i < source.page_count; ++i) {
            if (!rubraview_path_same(source.pages[i].name, inner)) continue;
            if (rubraview_page_source_read_cost(&source, i) <= ARCHIVE_MAX_COST) {
                rubraview_page_bytes_t page = rubraview_page_source_read(scratch, &source, i, ARCHIVE_MAX_ENTRY);
                if (page.ok && page.data.size > 0) {
                    result = decode_small_bgra(factory, rubraview_mem_view((const uint8_t*)page.data.ptr, page.data.size),
                                               THUMB_DECODE_SIDE, out_w, out_h);
                }
            }
            break;
        }
        rubraview_page_source_close(&source);
    }
    rubraview_pal_fs_unmap(&map);
    return result;
}

/* ---- R396: a shortcut (.lnk) ---- */

static const GUID RV_IID_IShellLinkW_T = {0x000214F9, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
static const GUID RV_IID_IPersistFile_T = {0x0000010B, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

/* On another machine, or on a drive that is not there now: asking it may take long, and the one thread makes every tile. */
static bool far_away(const WCHAR *path) {
    if (PathIsUNCW(path) || PathIsURLW(path)) return true;
    int drive = PathGetDriveNumberW(path);
    if (drive < 0) return false;
    UINT kind = GetDriveTypeW((WCHAR[]){ (WCHAR)(L'A' + drive), L':', L'\\', 0 });
    return kind != DRIVE_FIXED && kind != DRIVE_RAMDISK && kind != DRIVE_REMOVABLE;
}

/* What the shortcut names, and where its icon is from. Read from the file alone: the target is not looked for (no
   Resolve). False when it cannot be read. */
static bool link_read(proven_u8str_view_t path, WCHAR target[MAX_PATH * 2], WCHAR icon[MAX_PATH * 2]) {
    WCHAR wide[MAX_PATH * 2];
    IShellLinkW *link = NULL;
    IPersistFile *file = NULL;
    target[0] = icon[0] = 0;
    if (!wide_path(path, wide, MAX_PATH * 2) ||
        FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &RV_IID_IShellLinkW_T, (void **)&link))) return false;
    bool ok = SUCCEEDED(IShellLinkW_QueryInterface(link, &RV_IID_IPersistFile_T, (void **)&file)) &&
              SUCCEEDED(IPersistFile_Load(file, wide, STGM_READ | STGM_SHARE_DENY_NONE));
    if (ok) {
        WCHAR raw[MAX_PATH * 2];
        int at = 0;
        if (FAILED(IShellLinkW_GetPath(link, target, MAX_PATH * 2, NULL, 0))) target[0] = 0;
        if (SUCCEEDED(IShellLinkW_GetIconLocation(link, raw, MAX_PATH * 2, &at)) && raw[0])
            if (ExpandEnvironmentStringsW(raw, icon, MAX_PATH * 2) == 0) icon[0] = 0;
    }
    if (file) IPersistFile_Release(file);
    IShellLinkW_Release(link);
    return ok;
}

/* An icon in the middle of a tile (over where the name comes when the tile is wide), on the tiles' own grey. */
static uint8_t *icon_on_tile(uint8_t *icon, int32_t iw, int32_t ih, double aspect, int32_t *out_w, int32_t *out_h) {
    int32_t h = 144, w = (int32_t)((double)h * (aspect > 0.2 && aspect < 5.0 ? aspect : 1.0) + 0.5);
    bool row = aspect < 1.1;   /* the details view's small square: the icon fills it */
    int32_t side = row ? h - 8 : 84, x0 = (w - side) / 2, y0 = row ? 4 : 6;
    uint8_t *px = rubraview_malloc_product((size_t)w, (size_t)h, 4u);
    if (!px || iw <= 0 || ih <= 0) { rubraview_free(px); return NULL; }
    for (int32_t y = 0; y < h; ++y) for (int32_t x = 0; x < w; ++x) {
        uint8_t *q = px + ((size_t)y * (size_t)w + (size_t)x) * 4u;
        uint32_t c[4] = { 0 }, n = 0;
        if (x >= x0 && x < x0 + side && y >= y0 && y < y0 + side) {
            int32_t sx0 = (x - x0) * iw / side, sx1 = (x - x0 + 1) * iw / side, sy0 = (y - y0) * ih / side, sy1 = (y - y0 + 1) * ih / side;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sy1 <= sy0) sy1 = sy0 + 1;
            for (int32_t sy = sy0; sy < sy1 && sy < ih; ++sy) for (int32_t sx = sx0; sx < sx1 && sx < iw; ++sx, ++n)
                for (int k = 0; k < 4; ++k) c[k] += icon[((size_t)sy * (size_t)iw + (size_t)sx) * 4u + (size_t)k];
        }
        uint32_t a = n ? c[3] / n : 0;
        for (int k = 0; k < 3; ++k) {   /* Windows gives them with alpha multiplied in */
            uint32_t v = (n ? c[k] / n : 0) + 0x24u * (255u - a) / 255u;
            q[k] = (uint8_t)(v > 255u ? 255u : v);
        }
        q[3] = 255;
    }
    *out_w = w;
    *out_h = h;
    return px;
}

static bool link_kept_out(rubraview_thumbs_t *t, proven_u8str_view_t path, bool folder) {
    char text[sizeof t->keep_out];
    proven_u8str_view_t dirs[64];
    AcquireSRWLockExclusive(&t->lock);
    size_t len = t->keep_out_len;
    proven_sys_mem_copy(text, t->keep_out, len);
    ReleaseSRWLockExclusive(&t->lock);
    size_t n = rubraview_folder_list_split(rubraview_bytes_view(text, len), dirs, 64);
    return rubraview_thumb_folder_kept_out(path, folder, dirs, n > 64 ? 64 : n);
}

/* ---- one job ---- */

static uint8_t *make_one(rubraview_thumbs_t *t, proven_arena_t *scratch, IWICImagingFactory *factory,
                         const rubraview_thumb_job_t *job, int32_t *out_w, int32_t *out_h, rubraview_thumb_result_t *meta) {
    proven_u8str_view_t path = { .ptr = (const proven_byte_t *)job->path, .size = job->path_len };
    proven_u8str_view_t pictures = { .ptr = (const proven_byte_t *)t->pictures, .size = t->pictures_len };
    proven_u8str_view_t films = { .ptr = (const proven_byte_t *)t->films, .size = t->films_len };
    proven_u8str_view_t archives = { .ptr = (const proven_byte_t *)t->archives, .size = t->archives_len };
    int32_t w = 0, h = 0;
    uint8_t *raw = NULL;
    bool is_text = false;

    /* R396: a shortcut shows what it names, as a tile of that would; a program's, or one that is far away, its icon */
    rubraview_thumb_job_t *named = NULL;
    bool is_icon = false;
    if (!job->bytes && job->inner_at == 0 && !job->folder && rubraview_glob_match_list(rubraview_path_basename(path), PROVEN_LIT("*.lnk"))) {
        WCHAR target[MAX_PATH * 2], icon[MAX_PATH * 2];
        if (!link_read(path, target, icon)) return NULL;
        bool away = target[0] && far_away(target);
        DWORD attr = target[0] && !away ? GetFileAttributesW(target) : INVALID_FILE_ATTRIBUTES;
        named = attr != INVALID_FILE_ATTRIBUTES ? rubraview_alloc_zero(1, sizeof *named) : NULL;
        if (named) {
            int n = WideCharToMultiByte(CP_UTF8, 0, target, -1, named->path, (int)sizeof named->path, NULL, NULL);
            named->path_len = n > 1 ? (size_t)n - 1 : 0;
            named->folder = (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
            named->aspect = job->aspect;
            proven_u8str_view_t to = { .ptr = (const proven_byte_t *)named->path, .size = named->path_len }, base = rubraview_path_basename(to);
            bool shows = named->folder || rubraview_glob_match_list(base, pictures) || rubraview_glob_match_list(base, films) || rubraview_glob_match_list(base, archives) ||
                         rubraview_glob_match_list(base, PROVEN_LIT("*.txt;*.log;*.nfo;*.md"));
            if (n <= 1 || !shows || rubraview_glob_match_list(base, PROVEN_LIT("*.lnk")) || link_kept_out(t, to, named->folder)) { rubraview_free(named); named = NULL; }
        }
        if (named) {
            rubraview_thumb_result_t other = { 0 };   /* its size and length are the target's, not the shortcut's */
            uint8_t *made = make_one(t, scratch, factory, named, out_w, out_h, &other);
            rubraview_free(named);
            if (made) return made;
        }
        if (!away && !far_away(icon)) raw = shell_picture(path, 256, SIIGBF_BIGGERSIZEOK | SIIGBF_ICONONLY, &w, &h);
        if (raw) {
            uint8_t *tile = icon_on_tile(raw, w, h, job->aspect, &w, &h);
            rubraview_free(raw);
            raw = tile;
            is_icon = true;
        }
    } else if (job->bytes) {
        /* a page inside a book: decoded small from its bytes */
        raw = decode_small_bgra(factory, rubraview_mem_view(job->bytes, job->bytes_len), THUMB_DECODE_SIDE, &w, &h);
        meta->source_width = g_decoded_w;
        meta->source_height = g_decoded_h;
    } else if (job->inner_at > 0 && job->inner_at < job->path_len) {
        proven_u8str_view_t archive = { .ptr = path.ptr, .size = job->inner_at };
        proven_u8str_view_t inner = { .ptr = path.ptr + job->inner_at, .size = path.size - job->inner_at };
        raw = archive_entry_page(scratch, factory, archive, inner, pictures, &w, &h);
        if (raw) { meta->source_width = g_decoded_w; meta->source_height = g_decoded_h; }
    } else if (job->folder) {
        /* Its first picture in the order it would open, else its first film;
           when the shell has nothing for one, the next — three at most, so
           a folder of odd files does not hold the queue up. */
        rubraview_fs_listing_t inside = rubraview_pal_fs_list_dir(scratch, path);
        proven_u8str_view_t none = PROVEN_LIT("");
        proven_u8str_view_t kinds[2] = { pictures, films };
        int tries = 0;
        for (int k = 0; k < 2 && !raw && tries < FOLDER_TRIES; ++k) {
            rubraview_sibling_index_t found = rubraview_fs_index_siblings(scratch, &inside, none, kinds[k],
                                                                          RUBRAVIEW_SORT_NAME_NATURAL, true);
            for (size_t i = 0; i < found.count && !raw && tries < FOLDER_TRIES; ++i, ++tries) {
                raw = rubraview_pal_shell_thumbnail_bgra(found.paths[i], 192, &w, &h);
                if (!raw) raw = own_file_small(factory, found.paths[i], &w, &h);
            }
        }
    } else if (rubraview_glob_match_list(rubraview_path_basename(path), archives)) {
        raw = archive_first_page(scratch, factory, path, pictures, &w, &h);
    } else if (rubraview_glob_match_list(rubraview_path_basename(path), (proven_u8str_view_t){ .ptr = (const proven_byte_t *)"*.txt;*.log;*.nfo;*.md", .size = 22 })) {
        raw = text_page_small(scratch, path, job->aspect, &w, &h);   /* RV-135 */
        is_text = raw != NULL;
    } else {
        /* RV-202, RV-210: its own head, read by our parsers: its size as shown, its length */
        rubraview_media_facts_t facts;
        if (head_facts(&g_thumb_head, path, &facts, NULL)) {
            meta->source_width = facts.width;
            meta->source_height = facts.height;
            meta->seconds = facts.seconds;
        }
        raw = rubraview_pal_shell_thumbnail_bgra(path, 192, &w, &h);
        if (!raw) {
            raw = own_file_small(factory, path, &w, &h);
            if (raw && meta->source_width == 0) { meta->source_width = g_decoded_w; meta->source_height = g_decoded_h; }
        }
    }
    if (!raw) return NULL;

    rubraview_pixbuf_t shell = { .pixels = raw, .width = w, .height = h, .stride = w * 4,
                                 .format = RUBRAVIEW_PIXFMT_BGRA8 };
    /* a page of text keeps its size and its sharpness, only a little darker, so its words can be read */
    rubraview_pixbuf_t thumb = is_icon ? rubraview_thumb_make(scratch, &shell, job->aspect, TEXT_TILE_W, 0, 1.0)
                             : is_text ? rubraview_thumb_make(scratch, &shell, job->aspect, TEXT_TILE_W, 0, 0.92)
                                       : rubraview_thumb_make(scratch, &shell, job->aspect, THUMB_MAX_WIDTH, THUMB_BLUR, THUMB_KEEP);
    uint8_t *out = NULL;
    if (rubraview_pixbuf_is_valid(&thumb)) {
        size_t bytes = (size_t)thumb.width * (size_t)thumb.height * 4u;
        out = (uint8_t*)rubraview_alloc(bytes);
        if (out) {
            for (int32_t y = 0; y < thumb.height; ++y) {
                proven_sys_mem_copy(out + (size_t)y * (size_t)thumb.width * 4u, thumb.pixels + (ptrdiff_t)y * thumb.stride,
                       (size_t)thumb.width * 4u);
            }
            *out_w = thumb.width;
            *out_h = thumb.height;
        }
    }
    rubraview_free(raw);
    return out;
}


/* RV-135 (2026-10-18): a text file's tile is a page of its first lines, dark on
   light paper, so text files are told apart at a glance. The first 4 KB are read,
   the encoding guessed as the viewer guesses it. */
static uint8_t *text_page_small(proven_arena_t *scratch, proven_u8str_view_t path, double aspect, int32_t *out_w, int32_t *out_h) {
    rubraview_fs_mapping_t map;
    if (!rubraview_pal_fs_map(path, &map)) return NULL;
    size_t n = map.size < 4096u ? (size_t)map.size : 4096u;
    size_t bom = 0;
    rubraview_textenc_t enc = rubraview_textenc_guess(rubraview_mem_view(map.data, n), NULL, &bom);
    const uint8_t *b = map.data + bom;
    size_t len = n - bom, raw_len = 0;
    char *raw = NULL;
    if (enc == RUBRAVIEW_TEXTENC_UTF8) {
        while (len > 0 && (b[len - 1] & 0xC0u) == 0x80u) --len;   /* a character cut by the 4 KB: left out */
        if (len > 0 && b[len - 1] >= 0xC0u) --len;
        raw = (char *)rubraview_alloc(len + 1);
        if (raw) { proven_sys_mem_copy(raw, b, len); raw[len] = '\0'; raw_len = len; }
    } else if (enc == RUBRAVIEW_TEXTENC_UTF16LE || enc == RUBRAVIEW_TEXTENC_UTF16BE) {
        raw = rubraview_textenc_utf16_to_utf8(rubraview_mem_view(b, len & ~(size_t)1), enc == RUBRAVIEW_TEXTENC_UTF16BE, &raw_len);
    } else {
        raw = rubraview_pal_text_decode(rubraview_mem_view(b, len), rubraview_textenc_codepage(enc), &raw_len);
    }
    rubraview_pal_fs_unmap(&map);
    if (!raw) return NULL;
    size_t clean_len = 0;
    char *clean = rubraview_text_clean(rubraview_bytes_view(raw, raw_len), &clean_len);
    rubraview_free(raw);
    if (!clean) return NULL;
    for (size_t i = 0; i < clean_len; ++i) if (clean[i] == '\t') clean[i] = ' ';
    /* The page is made in the tile's own shape, so nothing is cut from it: the first lines stay at its top. */
    if (!(aspect > 0.2 && aspect < 5.0)) aspect = (double)TEXT_TILE_W / TEXT_TILE_H;
    int32_t tw = TEXT_TILE_W, th = (int32_t)((double)TEXT_TILE_W / aspect + 0.5);
    if (th > TEXT_TILE_H * 2) { th = TEXT_TILE_H * 2; tw = (int32_t)((double)th * aspect + 0.5); }
    if (th < 48) th = 48;
    const int32_t pad = 10;
    rubraview_pixbuf_t mask = rubraview_pal_text_mask_box(scratch, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)clean, .size = clean_len }, PROVEN_LIT(""),
                                                          14, tw - 2 * pad, th - 2 * pad);
    rubraview_free(clean);
    uint8_t *out = (uint8_t *)rubraview_alloc((size_t)tw * (size_t)th * 4u);
    if (!out) return NULL;
    const uint8_t paper[3] = { 0xE6, 0xEB, 0xEE }, ink[3] = { 0x2A, 0x2A, 0x2A };   /* BGR */
    for (int32_t y = 0; y < th; ++y) {
        for (int32_t x = 0; x < tw; ++x) {
            uint8_t *q = out + ((size_t)y * (size_t)tw + (size_t)x) * 4u;
            int32_t mx = x - pad, my = y - pad;
            uint32_t a = mask.pixels && mx >= 0 && my >= 0 && mx < mask.width && my < mask.height
                       ? mask.pixels[(size_t)my * (size_t)mask.stride + (size_t)mx] : 0u;
            for (int c = 0; c < 3; ++c) q[c] = (uint8_t)((paper[c] * (255u - a) + ink[c] * a) / 255u);
            q[3] = 255;
        }
    }
    *out_w = tw;
    *out_h = th;
    return out;
}

static DWORD WINAPI thumbs_thread(LPVOID param) {
    rubraview_thumbs_t *t = (rubraview_thumbs_t*)param;
    bool com = SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    IWICImagingFactory *factory = NULL;
    if (com) {
        (void)CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                               &IID_IWICImagingFactory, (void**)&factory);
    }
    void *memory = rubraview_alloc(THUMB_SCRATCH_BYTES);

    for (;;) {
        rubraview_thumb_job_t job;
        AcquireSRWLockExclusive(&t->lock);
        while (!t->stop && t->queue.count == 0) SleepConditionVariableSRW(&t->wake_worker, &t->lock, INFINITE, 0);
        if (t->stop) { ReleaseSRWLockExclusive(&t->lock); break; }
        (void)rubraview_thumbq_take(&t->queue, &job);
        t->working = true;
        ReleaseSRWLockExclusive(&t->lock);

        rubraview_thumb_result_t result = { .generation = job.generation, .index = job.index };
        rubraview_io_pace_begin_fn pb = NULL;
        rubraview_io_pace_end_fn pe = NULL;
        void *pctx = NULL;
        AcquireSRWLockExclusive(&t->lock);
        pb = t->pace_begin; pe = t->pace_end; pctx = t->pace_ctx;
        ReleaseSRWLockExclusive(&t->lock);
        bool paced = false;
        if (pb) {
            if (!pb(pctx, true, &t->stop_atomic)) { rubraview_free(job.bytes); break; }
            paced = true;
        }
        if (memory && com) {
            proven_arena_t scratch = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t*)memory,
                                                                             .size = THUMB_SCRATCH_BYTES });
            result.bgra = make_one(t, &scratch, factory, &job, &result.width, &result.height, &result);
        }
        /* Not measured: the time is the shell's and the decoder's as much as the disk's, and no picture is no error. */
        if (paced && pe) pe(pctx, true, -1.0, 0, true);
        rubraview_free(job.bytes);   /* taken: the thread's */

        AcquireSRWLockExclusive(&t->lock);
        t->working = false;
        if (job.generation == t->queue.generation) {
            if (t->result_count == THUMB_RESULTS) {   /* nobody is reading: the oldest goes */
                rubraview_free(t->results[0].bgra);
                proven_sys_mem_move(&t->results[0], &t->results[1], (THUMB_RESULTS - 1) * sizeof(t->results[0]));
                t->result_count--;
            }
            t->results[t->result_count++] = result;
        } else {
            rubraview_free(result.bgra);   /* made for a listing that is gone */
        }
        ReleaseSRWLockExclusive(&t->lock);
        if (t->wake) t->wake(t->context);
    }

    rubraview_free(memory);
    rubraview_head_src_free(&g_thumb_head);
    if (factory) IWICImagingFactory_Release(factory);
    if (com) CoUninitialize();
    return 0;
}

/* ---- the main thread's side ---- */

static size_t copy_filter(char *to, size_t cap, proven_u8str_view_t from) {
    size_t n = from.size < cap ? from.size : cap;
    if (n) proven_sys_mem_copy(to, from.ptr, n);
    return n;
}

rubraview_thumbs_t *rubraview_pal_thumbs_start(proven_u8str_view_t picture_filter, proven_u8str_view_t film_filter, proven_u8str_view_t archive_filter,
                                               rubraview_thumbs_wake_fn wake, void *context) {
    rubraview_thumbs_t *t = (rubraview_thumbs_t*)rubraview_alloc_zero(1, sizeof(*t));
    if (!t) return NULL;
    InitializeSRWLock(&t->lock);
    InitializeConditionVariable(&t->wake_worker);
    t->queue = (rubraview_thumbq_t){ .jobs = t->jobs, .capacity = THUMB_JOBS };
    t->pictures_len = copy_filter(t->pictures, sizeof(t->pictures), picture_filter);
    t->films_len = copy_filter(t->films, sizeof(t->films), film_filter);
    t->archives_len = copy_filter(t->archives, sizeof(t->archives), archive_filter);
    t->wake = wake;
    t->context = context;
    t->thread = CreateThread(NULL, 0, thumbs_thread, t, 0, NULL);
    if (!t->thread) { rubraview_free(t); return NULL; }
    /* Below the viewer: a thumbnail must never slow a page turn or a film. */
    SetThreadPriority(t->thread, THREAD_PRIORITY_BELOW_NORMAL);
    return t;
}

void rubraview_pal_thumbs_stop(rubraview_thumbs_t *t) {
    if (!t) return;
    AcquireSRWLockExclusive(&t->lock);
    t->stop = true;
    atomic_store(&t->stop_atomic, 1);
    ReleaseSRWLockExclusive(&t->lock);
    WakeAllConditionVariable(&t->wake_worker);
    if (g_pace_wake) g_pace_wake();
    /* A shell or disk call may be in flight; it is waited for, briefly. */
    if (WaitForSingleObject(t->thread, 3000) == WAIT_OBJECT_0) {
        CloseHandle(t->thread);
        for (size_t i = 0; i < t->result_count; ++i) rubraview_free(t->results[i].bgra);
        rubraview_thumbq_set_generation(&t->queue, t->queue.generation + 1);   /* frees what is still queued */
        rubraview_free(t);
    }
    /* Otherwise the thread still holds `t`; it is left, not freed under it. */
}

void rubraview_pal_thumbs_generation(rubraview_thumbs_t *t, uint32_t generation) {
    if (!t) return;
    AcquireSRWLockExclusive(&t->lock);
    rubraview_thumbq_set_generation(&t->queue, generation);
    for (size_t i = 0; i < t->result_count; ++i) rubraview_free(t->results[i].bgra);
    t->result_count = 0;
    ReleaseSRWLockExclusive(&t->lock);
}

bool rubraview_pal_thumbs_request(rubraview_thumbs_t *t, uint32_t generation, size_t index,
                                  bool folder, double aspect, proven_u8str_view_t path) {
    if (!t || rubraview_stream_is_address(path)) return false;   /* RV-157: no picture made of a station */
    AcquireSRWLockExclusive(&t->lock);
    bool ok = rubraview_thumbq_push(&t->queue, generation, index, folder, aspect, path);
    ReleaseSRWLockExclusive(&t->lock);
    if (ok) WakeConditionVariable(&t->wake_worker);
    return ok;
}

bool rubraview_pal_thumbs_request_entry(rubraview_thumbs_t *t, uint32_t generation, size_t index, double aspect,
                                        proven_u8str_view_t archive, proven_u8str_view_t inner) {
    if (!t) return false;
    AcquireSRWLockExclusive(&t->lock);
    bool ok = rubraview_thumbq_push_entry(&t->queue, generation, index, aspect, archive, inner);
    ReleaseSRWLockExclusive(&t->lock);
    if (ok) WakeConditionVariable(&t->wake_worker);
    return ok;
}

bool rubraview_pal_thumbs_request_bytes(rubraview_thumbs_t *t, uint32_t generation, size_t index,
                                        double aspect, proven_mem_mut_t bytes_view) {
    uint8_t *bytes = (uint8_t *)bytes_view.ptr;
    size_t len = (size_t)bytes_view.size;
    if (!t) { rubraview_free(bytes); return false; }
    AcquireSRWLockExclusive(&t->lock);
    bool ok = rubraview_thumbq_push_bytes(&t->queue, generation, index, aspect, rubraview_mem_mut(bytes, len));
    ReleaseSRWLockExclusive(&t->lock);
    if (ok) WakeConditionVariable(&t->wake_worker);
    return ok;
}

bool rubraview_pal_thumbs_take(rubraview_thumbs_t *t, rubraview_thumb_result_t *out) {
    if (!t || !out) return false;
    bool got = false;
    AcquireSRWLockExclusive(&t->lock);
    if (t->result_count > 0) {
        *out = t->results[0];
        proven_sys_mem_move(&t->results[0], &t->results[1], (t->result_count - 1) * sizeof(t->results[0]));
        t->result_count--;
        got = true;
    }
    ReleaseSRWLockExclusive(&t->lock);
    return got;
}

void rubraview_pal_thumbs_keep_out(rubraview_thumbs_t *t, proven_u8str_view_t folders) {
    if (!t) return;
    AcquireSRWLockExclusive(&t->lock);
    t->keep_out_len = folders.size <= sizeof t->keep_out ? folders.size : 0;
    proven_sys_mem_copy(t->keep_out, folders.ptr, t->keep_out_len);
    ReleaseSRWLockExclusive(&t->lock);
}

void rubraview_pal_thumbs_set_pacer(rubraview_thumbs_t *t,
                                    rubraview_io_pace_begin_fn begin_fn,
                                    rubraview_io_pace_end_fn end_fn,
                                    void *ctx) {
    if (!t) return;
    AcquireSRWLockExclusive(&t->lock);
    t->pace_begin = begin_fn;
    t->pace_end = end_fn;
    t->pace_ctx = ctx;
    ReleaseSRWLockExclusive(&t->lock);
}

bool rubraview_pal_thumbs_busy(rubraview_thumbs_t *t) {
    if (!t) return false;
    AcquireSRWLockExclusive(&t->lock);
    bool busy = t->working || t->queue.count > 0 || t->result_count > 0;
    ReleaseSRWLockExclusive(&t->lock);
    return busy;
}

/* ---- RV-192, RV-210: the facts of many files ---- */

#define SIZES_THREADS_MAX 4

struct rubraview_sizes {
    HANDLE threads[SIZES_THREADS_MAX];
    unsigned thread_count;
    atomic_int stop;
    atomic_int hurried;
    volatile LONG next, done;
    size_t count;
    char **paths;
    size_t *lens;
    int64_t *expect;          /* the time kept on disk, or 0 */
    int64_t *known_mtime;     /* RV-393: mtime already obtained from dir listing, or 0 */
    int32_t *w, *h;
    double *seconds;
    int64_t *mtime;
    uint8_t *confirmed;
    volatile LONG *ready;     /* set after the rest of the answer, by a full barrier */
    rubraview_io_pace_begin_fn pace_begin;
    rubraview_io_pace_end_fn   pace_end;
    void                      *pace_ctx;
    rubraview_thumbs_wake_fn wake;
    void *context;
};

/* Readers side by side only where seeking costs nothing: a fixed drive that says it has no seek penalty. */
static unsigned sizes_threads_for(proven_u8str_view_t path) {
    WCHAR wide[MAX_PATH * 2], volume[MAX_PATH];
    if (!wide_path(path, wide, MAX_PATH * 2) || !GetVolumePathNameW(wide, volume, MAX_PATH)) return 1;
    if (GetDriveTypeW(volume) != DRIVE_FIXED || !(volume[0] && volume[1] == L':')) return 1;
    WCHAR device[8] = { L'\\', L'\\', L'.', L'\\', volume[0], L':', 0 };
    HANDLE drive = CreateFileW(device, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);   /* no rights needed to ask */
    if (drive == INVALID_HANDLE_VALUE) return 1;
    STORAGE_PROPERTY_QUERY query = { .PropertyId = StorageDeviceSeekPenaltyProperty, .QueryType = PropertyStandardQuery };
    DEVICE_SEEK_PENALTY_DESCRIPTOR answer = {0};
    DWORD got = 0;
    bool ok = DeviceIoControl(drive, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), &answer, sizeof(answer), &got, NULL) &&
              got >= sizeof(answer);
    CloseHandle(drive);
    return ok && !answer.IncursSeekPenalty ? SIZES_THREADS_MAX : 1;
}

static DWORD WINAPI sizes_thread(LPVOID param) {
    rubraview_sizes_t *s = (rubraview_sizes_t*)param;
    rubraview_head_src_t src = {0};
    double told = rubraview_pal_time_now_seconds();
    for (;;) {
        if (atomic_load(&s->stop)) break;
        size_t i = (size_t)InterlockedIncrement(&s->next) - 1;
        if (i >= s->count) break;
        proven_u8str_view_t path = { .ptr = (const proven_byte_t *)s->paths[i], .size = s->lens[i] };
        rubraview_media_facts_t facts = {0};
        int64_t mtime = 0;
        WCHAR wide[FILE_PATH];
        WIN32_FILE_ATTRIBUTE_DATA attrs;
        if (s->lens[i] == 0) {
            /* nothing to read */
        } else if (s->expect && s->expect[i] && s->known_mtime && s->known_mtime[i] == s->expect[i]) {
            /* RV-393: listing already gave this mtime — ZERO remote GetFileAttributesExW round-trips! */
            mtime = s->expect[i];
            s->confirmed[i] = 1;
        } else {
            bool hurried = atomic_load(&s->hurried) != 0;
            bool paced = false;
            double t0 = 0.0;
            if (s->pace_begin) {
                if (!s->pace_begin(s->pace_ctx, hurried, &s->stop)) break;
                paced = true;
                t0 = rubraview_pal_time_now_seconds();
            }
            bool io_ok = true;
            if (s->expect && s->expect[i] && rubraview_pal_path_wide(path, wide, FILE_PATH) &&
                GetFileAttributesExW(wide, GetFileExInfoStandard, &attrs)) {
                mtime = unix_seconds(attrs.ftLastWriteTime);
                if (mtime == s->expect[i]) {
                    s->confirmed[i] = 1;   /* what is kept holds, wherever the file is */
                } else if (!(attrs.dwFileAttributes & ATTR_NOT_HERE)) {
                    io_ok = head_facts(&src, path, &facts, &mtime);
                }
            } else {
                io_ok = head_facts(&src, path, &facts, &mtime);
            }
            if (paced && s->pace_end) {
                s->pace_end(s->pace_ctx, hurried, (rubraview_pal_time_now_seconds() - t0) * 1000.0, 0, io_ok);
            }
        }
        s->w[i] = facts.width;
        s->h[i] = facts.height;
        s->seconds[i] = facts.seconds;
        s->mtime[i] = mtime;
        InterlockedExchange(&s->ready[i], 1);   /* a full barrier: the answer is written before it is said ready */
        LONG done = InterlockedIncrement(&s->done);
        double now = rubraview_pal_time_now_seconds();
        if (s->wake && ((size_t)done == s->count || now - told > 0.2)) { told = now; s->wake(s->context); }
    }
    rubraview_head_src_free(&src);
    return 0;
}

static void sizes_free(rubraview_sizes_t *s) {
    for (size_t i = 0; s->paths && i < s->count; ++i) rubraview_free(s->paths[i]);
    rubraview_free(s->paths); rubraview_free(s->lens); rubraview_free(s->expect); rubraview_free(s->known_mtime);
    rubraview_free(s->w); rubraview_free(s->h); rubraview_free(s->seconds); rubraview_free(s->mtime);
    rubraview_free(s->confirmed); rubraview_free((void *)s->ready);
    rubraview_free(s);
}

rubraview_sizes_t *rubraview_pal_sizes_start(const proven_u8str_view_t *paths, const int64_t *expect, size_t count,
                                             bool background, rubraview_thumbs_wake_fn wake, void *context) {
    return rubraview_pal_sizes_start_ex(paths, expect, NULL, count, background, NULL, NULL, NULL, wake, context);
}

rubraview_sizes_t *rubraview_pal_sizes_start_ex(const proven_u8str_view_t *paths, const int64_t *expect,
                                                const int64_t *known_mtime, size_t count, bool background,
                                                rubraview_io_pace_begin_fn pace_begin,
                                                rubraview_io_pace_end_fn pace_end, void *pace_ctx,
                                                rubraview_thumbs_wake_fn wake, void *context) {
    if (count > 0 && !paths) return NULL;
    rubraview_sizes_t *s = (rubraview_sizes_t*)rubraview_alloc_zero(1, sizeof(*s));
    if (!s) return NULL;
    size_t n = count ? count : 1;
    s->paths = (char**)rubraview_alloc_zero(n, sizeof(char*));
    s->lens = (size_t*)rubraview_alloc_zero(n, sizeof(size_t));
    s->expect = expect ? (int64_t*)rubraview_alloc_zero(n, sizeof(int64_t)) : NULL;
    s->known_mtime = known_mtime ? (int64_t*)rubraview_alloc_zero(n, sizeof(int64_t)) : NULL;
    s->w = (int32_t*)rubraview_alloc_zero(n, sizeof(int32_t));
    s->h = (int32_t*)rubraview_alloc_zero(n, sizeof(int32_t));
    s->seconds = (double*)rubraview_alloc_zero(n, sizeof(double));
    s->mtime = (int64_t*)rubraview_alloc_zero(n, sizeof(int64_t));
    s->confirmed = (uint8_t*)rubraview_alloc_zero(n, 1);
    s->ready = (volatile LONG*)rubraview_alloc_zero(n, sizeof(LONG));
    s->count = count;
    atomic_init(&s->stop, 0);
    atomic_init(&s->hurried, background ? 0 : 1);
    s->pace_begin = pace_begin;
    s->pace_end = pace_end;
    s->pace_ctx = pace_ctx;
    bool ok = s->paths && s->lens && (!expect || s->expect) && (!known_mtime || s->known_mtime) &&
              s->w && s->h && s->seconds && s->mtime && s->confirmed && s->ready;
    for (size_t i = 0; ok && i < count; ++i) {
        if (expect) s->expect[i] = expect[i];
        if (known_mtime) s->known_mtime[i] = known_mtime[i];
        if (paths[i].size == 0) continue;
        s->paths[i] = (char*)rubraview_alloc(paths[i].size);
        if (!s->paths[i]) { ok = false; break; }
        proven_sys_mem_copy(s->paths[i], paths[i].ptr, paths[i].size);
        s->lens[i] = paths[i].size;
    }
    if (!ok) { sizes_free(s); return NULL; }
    s->wake = wake;
    s->context = context;
    unsigned want = 1;
    for (size_t i = 0; i < count; ++i) if (s->lens[i]) { want = sizes_threads_for(paths[i]); break; }
    if ((size_t)want > count) want = count ? (unsigned)count : 1;
    for (unsigned k = 0; k < want; ++k) {
        s->threads[k] = CreateThread(NULL, 0, sizes_thread, s, 0, NULL);
        if (!s->threads[k]) break;
        /* Ahead, the lowest CPU priority, but not Windows' background mode: its disk priority let a film playing
           beside it hold 388 heads back past 4 s, where they take 0.45 s (the VM, 2026-10-31). */
        SetThreadPriority(s->threads[k], background ? THREAD_PRIORITY_LOWEST : THREAD_PRIORITY_BELOW_NORMAL);
        s->thread_count++;
    }
    if (s->thread_count == 0) { sizes_free(s); return NULL; }
    if (count == 0 && wake) wake(context);
    return s;
}

size_t rubraview_pal_sizes_done(rubraview_sizes_t *s) {
    return s ? (size_t)InterlockedCompareExchange(&s->done, 0, 0) : 0;
}

size_t rubraview_pal_sizes_count(const rubraview_sizes_t *s) {
    return s ? s->count : 0;
}

bool rubraview_pal_sizes_get(const rubraview_sizes_t *s, size_t index, int32_t *out_width, int32_t *out_height,
                             double *out_seconds, int64_t *out_mtime, bool *out_confirmed) {
    if (!s || index >= s->count || !InterlockedCompareExchange((volatile LONG*)&s->ready[index], 0, 0)) return false;
    if (out_width) *out_width = s->w[index];
    if (out_height) *out_height = s->h[index];
    if (out_seconds) *out_seconds = s->seconds[index];
    if (out_mtime) *out_mtime = s->mtime[index];
    if (out_confirmed) *out_confirmed = s->confirmed[index] != 0;
    return true;
}

proven_u8str_view_t rubraview_pal_sizes_path(const rubraview_sizes_t *s, size_t index) {
    if (!s || index >= s->count || !s->paths[index]) return (proven_u8str_view_t){0};
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)s->paths[index], .size = s->lens[index] };
}

void rubraview_pal_sizes_hurry(rubraview_sizes_t *s) {
    if (!s) return;
    atomic_store(&s->hurried, 1);
    for (unsigned k = 0; k < s->thread_count; ++k) SetThreadPriority(s->threads[k], THREAD_PRIORITY_BELOW_NORMAL);
}

void rubraview_pal_sizes_stop(rubraview_sizes_t *s) {
    if (!s) return;
    atomic_store(&s->stop, 1);
    if (g_pace_wake) g_pace_wake();
    /* A read may be in flight on each; they are waited for, briefly. */
    if (WaitForMultipleObjects(s->thread_count, s->threads, TRUE, 3000) == WAIT_OBJECT_0) {
        for (unsigned k = 0; k < s->thread_count; ++k) CloseHandle(s->threads[k]);
        sizes_free(s);
    }
    /* Otherwise a thread still holds `s`; it is left, not freed under it. */
}

#endif /* _WIN32 */
