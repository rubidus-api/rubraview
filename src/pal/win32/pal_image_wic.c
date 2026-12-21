#ifdef _WIN32
#define COBJMACROS
#include "rubraview/pal/pal_wide.h"
#include "rubraview/core.h"
#include <stdarg.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <windows.h>
#include <wincodec.h>
#include <d2d1.h>
#include <string.h>
#include <wchar.h>
#include <stdlib.h>
#include "rubraview/pal/pal_image.h"
#include "rubraview/apng.h"
#include "rubraview/webp_write.h"
#include "rubraview/avif_read.h"
#include "rubraview/qoi.h"
#include "rubraview/bigtiff.h"
#include "rubraview/detail.h"
#include "rubraview/pal/pal_media.h"
#include "rubraview/animation.h"
#include <math.h>
#include "rubraview/jpegtran.h"
#include "rubraview/pal/pal_fs.h"
#include "rubraview/tiles.h"
#include "rubraview/pal/pal_render_d2d_internal.h"
#include "rubraview/viewport.h"
#include "rubraview/pal/pal_image_wic_internal.h"

/* A page's texture holds at most this many pixels (512 MB at four bytes
   each); a bigger picture is shown reduced, see finish_decode_frame. */
#define PAGE_MAX_PIXELS ((uint64_t)128 << 20)

/*
 * The imaging factory is created once and reused. The viewer is
 * single-threaded through M3; the pre-cache worker introduced in M4
 * (RV-044) must either create its own factory or serialise access —
 * WIC objects are not free-threaded by default.
 */
/* A diagnostic (2026-09-30): RUBRAVIEW_REFUSE_BITMAP_PIXELS=N makes the
   viewer act as a card that refuses any bitmap over N pixels, so the
   halving below can be run on a machine whose card never refuses (the
   test VM's WARP takes anything). Unset, it costs one lookup. */
static bool refused_for_test(int32_t w, int32_t h) {
    static int state = -1;          /* -1 not read yet */
    static long long limit = 0;
    if (state < 0) {
        const wchar_t *v = _wgetenv(L"RUBRAVIEW_REFUSE_BITMAP_PIXELS");
        char narrow[24] = { 0 };   /* RV-220: digits only; read as proven reads them */
        for (size_t i = 0; v && v[i] && i + 1 < sizeof narrow; ++i) narrow[i] = v[i] < 128 ? (char)v[i] : '?';
        limit = v ? (long long)rubraview_parse_long(narrow, NULL, 10) : 0;
        state = limit > 0 ? 1 : 0;
    }
    return state == 1 && (long long)w * (long long)h > limit;
}

/* One factory a thread: Save a copy decodes and writes on a thread of its
   own (owner, 2026-09-28), and a factory made in the main thread's
   apartment is not handed to another. */
static _Thread_local IWICImagingFactory *g_wic_factory = NULL;

static IWICImagingFactory *wic_factory(void);

bool rubraview_pal_image_startup(void) {
    /* See the header: this is about timing, not capability. Doing it
       here — after CoInitializeEx, before any window — is what keeps the
       first image from deadlocking an apartment nobody is pumping. */
    return wic_factory() != NULL;
}

static IWICImagingFactory *wic_factory(void) {
    if (g_wic_factory) return g_wic_factory;

    HRESULT hr = CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IWICImagingFactory, (void**)&g_wic_factory);
    if (FAILED(hr)) {
        g_wic_factory = NULL;
    }
    return g_wic_factory;
}

void rubraview_pal_image_thread_end(void) {
    if (g_wic_factory) IWICImagingFactory_Release(g_wic_factory);
    g_wic_factory = NULL;
}

/* Maps the EXIF 0x0112 orientation value (RV-029 reads the same tag from
   raw bytes) to the WIC transform that makes the image upright. WIC
   rotations are clockwise. */
static WICBitmapTransformOptions exif_to_transform(int32_t orientation) {
    switch (orientation) {
        case 2:  return WICBitmapTransformFlipHorizontal;
        case 3:  return WICBitmapTransformRotate180;
        case 4:  return WICBitmapTransformFlipVertical;
        case 5:  return WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal;
        case 6:  return WICBitmapTransformRotate90;
        case 7:  return WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal;
        case 8:  return WICBitmapTransformRotate270;
        case 1:
        default: return WICBitmapTransformRotate0;
    }
}

/* Reads the orientation tag through WIC's metadata query reader. The
   query path differs by container: JPEG nests the TIFF IFD under APP1,
   TIFF exposes it directly. Returns 1 (upright) when absent. */
static int32_t read_orientation(IWICBitmapFrameDecode *frame) {
    IWICMetadataQueryReader *reader = NULL;
    if (FAILED(IWICBitmapFrameDecode_GetMetadataQueryReader(frame, &reader)) || !reader) {
        return 1;
    }

    static const WCHAR *const QUERIES[] = {
        L"/app1/ifd/{ushort=274}", /* JPEG */
        L"/ifd/{ushort=274}",      /* TIFF */
    };

    int32_t orientation = 1;
    for (size_t i = 0; i < sizeof(QUERIES) / sizeof(QUERIES[0]); ++i) {
        PROPVARIANT value;
        PropVariantInit(&value);
        HRESULT hr = IWICMetadataQueryReader_GetMetadataByName(reader, QUERIES[i], &value);
        if (SUCCEEDED(hr) && value.vt == VT_UI2) {
            int32_t v = (int32_t)value.uiVal;
            if (v >= 1 && v <= 8) orientation = v;
            PropVariantClear(&value);
            break;
        }
        PropVariantClear(&value);
    }

    IWICMetadataQueryReader_Release(reader);
    return orientation;
}

/* The frame turned upright. The flip/rotator is never put straight on the
   frame: a quarter turn makes every output row a column of the source, and
   a JPEG frame cannot hand out a column without decoding the whole file
   again — row after row. On the VM a 1600x1200 photo with EXIF 6 took
   6.5 s that way and a 4032x3024 one 92 s; decoded into memory first, 22
   and 228 ms. The frame is decoded once, into `*out_cached`, and turned
   there. Returns the frame itself when upright or when anything fails. */
static IWICBitmapSource *upright_source(IWICImagingFactory *factory, IWICBitmapFrameDecode *frame,
                                        int32_t orientation, IWICBitmap **out_cached,
                                        IWICBitmapFlipRotator **out_rotator) {
    *out_cached = NULL;
    *out_rotator = NULL;
    IWICBitmapSource *source = (IWICBitmapSource*)frame;
    if (orientation == 1) return source;

    IWICBitmap *cached = NULL;
    if (FAILED(IWICImagingFactory_CreateBitmapFromSource(factory, source, WICBitmapCacheOnLoad, &cached)) || !cached) {
        return source;
    }
    IWICBitmapFlipRotator *rotator = NULL;
    if (FAILED(IWICImagingFactory_CreateBitmapFlipRotator(factory, &rotator)) || !rotator ||
        FAILED(IWICBitmapFlipRotator_Initialize(rotator, (IWICBitmapSource*)cached, exif_to_transform(orientation)))) {
        if (rotator) IWICBitmapFlipRotator_Release(rotator);
        IWICBitmap_Release(cached);
        return source;
    }
    *out_cached = cached;
    *out_rotator = rotator;
    return (IWICBitmapSource*)rotator;
}

/*
 * §4.3: a photo from a modern camera or phone often carries a Display P3
 * or Adobe RGB profile. Ignoring it is what makes such pictures look
 * dull on an sRGB monitor, so the frame is converted through WIC's own
 * colour transform when it declares a profile that is not already sRGB.
 *
 * A file with no profile, or one WIC cannot build a transform for, is
 * passed through untouched — showing the picture slightly off is better
 * than not showing it.
 */
/*
 * §4.3's colour transform.
 *
 * Anything that does not work exactly is skipped rather than forced: a
 * picture with slightly wrong colours beats a picture of noise. The
 * checks after Initialize exist because succeeding and being right are
 * not the same thing — a transform that disagrees with its own source
 * about the size or the pixel format is not used.
 */
static volatile LONG g_color_management = 1;   /* read by the decoding threads too */
void rubraview_pal_image_set_color_management(bool on) { InterlockedExchange(&g_color_management, on ? 1 : 0); }

static IWICBitmapSource *apply_color_management(IWICImagingFactory *factory,
                                                IWICBitmapFrameDecode *frame,
                                                IWICBitmapSource *source,
                                                IWICColorTransform **out_transform) {
    *out_transform = NULL;
    if (!g_color_management) return source;   /* the file's numbers, as they are */

    UINT context_count = 0;
    if (FAILED(IWICBitmapFrameDecode_GetColorContexts(frame, 0, NULL, &context_count)) || context_count == 0) {
        return source; /* no embedded profile: already sRGB by convention */
    }

    IWICColorContext *embedded = NULL;
    if (FAILED(IWICImagingFactory_CreateColorContext(factory, &embedded)) || !embedded) return source;

    IWICColorContext *contexts[1] = { embedded };
    UINT actual = 0;
    if (FAILED(IWICBitmapFrameDecode_GetColorContexts(frame, 1, contexts, &actual)) || actual == 0) {
        IWICColorContext_Release(embedded);
        return source;
    }

    /* RV-393: skip redundant sRGB -> sRGB or uninitialized colour transforms. */
    WICColorContextType ctx_type = WICColorContextUninitialized;
    if (SUCCEEDED(IWICColorContext_GetType(embedded, &ctx_type))) {
        if (ctx_type == WICColorContextUninitialized) {
            IWICColorContext_Release(embedded);
            return source;
        }
        if (ctx_type == WICColorContextExifColorSpace) {
            UINT exif_cs = 0;
            if (SUCCEEDED(IWICColorContext_GetExifColorSpace(embedded, &exif_cs)) && exif_cs == 1u) {
                IWICColorContext_Release(embedded);
                return source;
            }
        }
    }

    IWICColorContext *destination = NULL;
    if (FAILED(IWICImagingFactory_CreateColorContext(factory, &destination)) || !destination) {
        IWICColorContext_Release(embedded);
        return source;
    }
    /* sRGB is the destination: the canvas and the swap chain are sRGB
       until the wide-gamut display path arrives. */
    if (FAILED(IWICColorContext_InitializeFromExifColorSpace(destination, 1))) {
        IWICColorContext_Release(destination);
        IWICColorContext_Release(embedded);
        return source;
    }

    IWICColorTransform *transform = NULL;
    if (FAILED(IWICImagingFactory_CreateColorTransformer(factory, &transform)) || !transform) {
        IWICColorContext_Release(destination);
        IWICColorContext_Release(embedded);
        return source;
    }

    HRESULT hr = IWICColorTransform_Initialize(transform, source, embedded, destination,
                                               &GUID_WICPixelFormat32bppPBGRA);
    IWICColorContext_Release(destination);
    IWICColorContext_Release(embedded);

    if (FAILED(hr)) {
        IWICColorTransform_Release(transform);
        return source;
    }

    /* Succeeding is not the same as being right. If the transform does
       not describe the same picture it was given, it is not used —
       that mismatch is what produced noise instead of a photograph. */
    UINT in_w = 0, in_h = 0, out_w = 0, out_h = 0;
    if (FAILED(IWICBitmapSource_GetSize(source, &in_w, &in_h)) ||
        FAILED(IWICColorTransform_GetSize(transform, &out_w, &out_h)) ||
        in_w != out_w || in_h != out_h || out_w == 0 || out_h == 0) {
        IWICColorTransform_Release(transform);
        return source;
    }

    WICPixelFormatGUID out_format;
    if (FAILED(IWICColorTransform_GetPixelFormat(transform, &out_format)) ||
        !IsEqualGUID(&out_format, &GUID_WICPixelFormat32bppPBGRA)) {
        IWICColorTransform_Release(transform);
        return source;
    }

    *out_transform = transform;
    return (IWICBitmapSource*)transform;
}

/* Shared tail: frame -> (optional orientation transform) -> colour
   management -> 32bppPBGRA -> ID2D1Bitmap (§4.1.1's WIC-to-Direct2D
   interop, §4.3's colour transform). */
static rubraview_image_load_result_t finish_decode_frame(rubraview_renderer_t *renderer,
                                                          IWICBitmapDecoder *decoder,
                                                          UINT frame_index,
                                                          bool apply_exif_orientation) {
    rubraview_image_load_result_t result = { .texture = NULL, .width = 0, .height = 0, .exif_orientation = 1, .ok = false };

    IWICImagingFactory *factory = wic_factory();
    ID2D1RenderTarget *rt = rubraview_d2d_render_target(renderer);
    if (!factory || !rt) return result;

    IWICBitmapFrameDecode *frame = NULL;
    if (FAILED(IWICBitmapDecoder_GetFrame(decoder, frame_index, &frame)) || !frame) return result;

    result.exif_orientation = read_orientation(frame);

    /* The source handed to the converter is either the frame itself or
       the frame decoded and turned upright. */
    IWICBitmap *cached = NULL;
    IWICBitmapFlipRotator *rotator = NULL;
    IWICBitmapSource *source = upright_source(factory, frame, apply_exif_orientation ? result.exif_orientation : 1,
                                              &cached, &rotator);

    IWICColorTransform *color_transform = NULL;
    source = apply_color_management(factory, frame, source, &color_transform);

    if (color_transform) {
        /* apply_color_management already produces 32bppPBGRA; keep converter only when needed. */
        IWICBitmapSource *base_feed = (IWICBitmapSource*)color_transform;
        UINT decoded_w = 0, decoded_h = 0;
        if (SUCCEEDED(IWICBitmapSource_GetSize(base_feed, &decoded_w, &decoded_h)) &&
            decoded_w > 0 && decoded_h > 0 && decoded_w <= INT32_MAX && decoded_h <= INT32_MAX) {
            result.full_width = (int32_t)decoded_w;
            result.full_height = (int32_t)decoded_h;
            int32_t tw = 0, th = 0;
            UINT32 max_side = ID2D1RenderTarget_GetMaximumBitmapSize(rt);
            rubraview_fit_within_limits(result.full_width, result.full_height,
                                        max_side > 0 && max_side <= INT32_MAX ? (int32_t)max_side : 16384,
                                        PAGE_MAX_PIXELS, &tw, &th);
            if (tw == result.full_width && th == result.full_height && !refused_for_test(tw, th)) {
                ID2D1Bitmap *bitmap = NULL;
                HRESULT bhr = ID2D1RenderTarget_CreateBitmapFromWicBitmap(rt, base_feed, NULL, &bitmap);
                if (SUCCEEDED(bhr) && bitmap) {
                    rubraview_texture_t *texture = rubraview_d2d_texture_wrap(renderer, bitmap, tw, th);
                    if (texture) {
                        rubraview_pal_texture_size(texture, &result.width, &result.height);
                        result.texture = texture;
                        result.ok = true;
                        IWICColorTransform_Release(color_transform);
                        if (rotator) IWICBitmapFlipRotator_Release(rotator);
                        if (cached) IWICBitmap_Release(cached);
                        IWICBitmapFrameDecode_Release(frame);
                        return result;
                    }
                    ID2D1Bitmap_Release(bitmap);
                }
            }
        }
    }

    IWICFormatConverter *converter = NULL;
    if (FAILED(IWICImagingFactory_CreateFormatConverter(factory, &converter)) || !converter) {
        if (color_transform) IWICColorTransform_Release(color_transform);
        if (rotator) IWICBitmapFlipRotator_Release(rotator);
        if (cached) IWICBitmap_Release(cached);
        IWICBitmapFrameDecode_Release(frame);
        return result;
    }

    HRESULT hr = IWICFormatConverter_Initialize(converter, source,
                                                &GUID_WICPixelFormat32bppPBGRA,
                                                WICBitmapDitherTypeNone, NULL, 0.0,
                                                WICBitmapPaletteTypeMedianCut);
    if (SUCCEEDED(hr)) {
        /* Ask WIC for the size, through out-parameters. This is the
           number the texture carries from here on; the Direct2D call
           that returns a struct by value is not used, because on the
           owner's machine it produced 1435680840x390 for a 4032x3024
           photograph (see pal_render_d2d_internal.h). */
        UINT decoded_w = 0, decoded_h = 0;
        HRESULT size_hr = IWICFormatConverter_GetSize(converter, &decoded_w, &decoded_h);
        if (SUCCEEDED(size_hr) && decoded_w > 0 && decoded_h > 0 &&
            decoded_w <= INT32_MAX && decoded_h <= INT32_MAX) {
            result.full_width = (int32_t)decoded_w;
            result.full_height = (int32_t)decoded_h;

            /* The very large picture's fall-back. A bitmap over the
               device's largest side, or past the pixel budget, cannot be
               made at all — the page used to fail. It is decoded through
               WIC's scaler to what fits instead, and when even that is
               refused (the card's memory), at half again, a few times. */
            int32_t tw = 0, th = 0;
            UINT32 max_side = ID2D1RenderTarget_GetMaximumBitmapSize(rt);
            rubraview_fit_within_limits(result.full_width, result.full_height,
                                        max_side > 0 && max_side <= INT32_MAX ? (int32_t)max_side : 16384,
                                        PAGE_MAX_PIXELS, &tw, &th);
            for (int attempt = 0; attempt < 5 && tw > 0 && th > 0; ++attempt) {
                bool reduce = tw != result.full_width || th != result.full_height;
                IWICBitmapScaler *scaler = NULL;
                IWICFormatConverter *scaled = NULL;
                IWICBitmapSource *feed = (IWICBitmapSource*)converter;
                if (reduce) {
                    /* The scaler goes on the source and the conversion
                       after it: a scaler's output format is its own
                       choice, and PBGRA is what the bitmap must be. */
                    if (FAILED(IWICImagingFactory_CreateBitmapScaler(factory, &scaler)) || !scaler) break;
                    if (FAILED(IWICBitmapScaler_Initialize(scaler, source, (UINT)tw, (UINT)th,
                                                           WICBitmapInterpolationModeFant)) ||
                        FAILED(IWICImagingFactory_CreateFormatConverter(factory, &scaled)) || !scaled ||
                        FAILED(IWICFormatConverter_Initialize(scaled, (IWICBitmapSource*)scaler,
                                                              &GUID_WICPixelFormat32bppPBGRA,
                                                              WICBitmapDitherTypeNone, NULL, 0.0,
                                                              WICBitmapPaletteTypeMedianCut))) {
                        if (scaled) IWICFormatConverter_Release(scaled);
                        IWICBitmapScaler_Release(scaler);
                        break;
                    }
                    feed = (IWICBitmapSource*)scaled;
                }
                ID2D1Bitmap *bitmap = NULL;
                if (refused_for_test(tw, th)) hr = E_OUTOFMEMORY;   /* as a card short of memory says it */
                else hr = ID2D1RenderTarget_CreateBitmapFromWicBitmap(rt, feed, NULL, &bitmap);
                if (scaled) IWICFormatConverter_Release(scaled);
                if (scaler) IWICBitmapScaler_Release(scaler);
                if (SUCCEEDED(hr) && bitmap) {
                    rubraview_texture_t *texture = rubraview_d2d_texture_wrap(renderer, bitmap, tw, th);
                    if (texture) {
                        rubraview_pal_texture_size(texture, &result.width, &result.height);
                        result.texture = texture;
                        result.reduced = reduce;
                        result.ok = true;
                    } else {
                        ID2D1Bitmap_Release(bitmap);
                    }
                    break;
                }
                /* A device that is gone will not take a smaller one either. */
                if (hr == (HRESULT)D2DERR_RECREATE_TARGET || tw <= 1024 || th <= 1) break;
                tw /= 2;
                th = th / 2 > 0 ? th / 2 : 1;
            }
        }
        /* A bitmap whose size is unknown is not made at all: it would be
           laid out against a number nobody measured. */
    }

    IWICFormatConverter_Release(converter);
    if (color_transform) IWICColorTransform_Release(color_transform);
    if (rotator) IWICBitmapFlipRotator_Release(rotator);
    if (cached) IWICBitmap_Release(cached);
    IWICBitmapFrameDecode_Release(frame);
    return result;
}

static rubraview_image_load_result_t finish_decode(rubraview_renderer_t *renderer,
                                                   IWICBitmapDecoder *decoder,
                                                   bool apply_exif_orientation) {
    rubraview_image_load_result_t r = finish_decode_frame(renderer, decoder, 0, apply_exif_orientation);
    UINT count = 0;
    if (r.ok && SUCCEEDED(IWICBitmapDecoder_GetFrameCount(decoder, &count))) {
        r.frame_count = (uint32_t)count;
        if (count > 1) {
            GUID container = {0};
            static const GUID WEBP_GUID = { 0xe094b0e2, 0x67f2, 0x45b3, { 0xb0, 0xea, 0x11, 0x53, 0x37, 0xca, 0x7c, 0xf3 } };
            if (SUCCEEDED(IWICBitmapDecoder_GetContainerFormat(decoder, &container)) &&
                (IsEqualGUID(&container, &GUID_ContainerFormatGif) || IsEqualGUID(&container, &WEBP_GUID))) {
                r.animated = true;
            }
        }
    }
    return r;
}

/* The largest file a page may be. Reading a file whole is what keeps it
   unlocked, so the size has to be bounded somewhere. */
#define MAX_IMAGE_FILE_BYTES ((DWORD)1 << 30)

/* Opens a decoder for a path, converting at the OS boundary only.
 *
 * WIC is never given the file. A decoder made by CreateDecoderFromFilename
 * kept its handle open — without write or delete sharing — for as long
 * as anything held it, and on the Win11 VM every page the viewer had
 * decoded, neighbours included, could then not be renamed, deleted or
 * saved over. Instead the file is read whole with full sharing, the
 * handle closed at once, and WIC decodes from a stream that owns the
 * bytes. Nothing the viewer keeps can lock a user's file. */
/* RV-110: an AVIF this Windows has no codec for is decoded by the vendored
   libavif and handed to WIC as an uncompressed TIFF in memory — so every
   road a picture takes here (a texture, a region for the tiles, pixels for
   an export, a description) goes on as for any other file. The stream owns
   the memory and the decoder holds the stream. */
#define AVIF_MAX_SIDE 16384

static void tiff_u16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void tiff_u32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint8_t *tiff_tag(uint8_t *p, uint32_t tag, uint32_t type, uint32_t count, uint32_t value) {
    tiff_u16(p, tag); tiff_u16(p + 2, type); tiff_u32(p + 4, count);
    if (type == 3 && count == 1) { tiff_u16(p + 8, value); tiff_u16(p + 10, 0); } else tiff_u32(p + 8, value);
    return p + 12;
}

/* An AVIF is read by the vendored decoder first: Windows' own (the HEIF
   and AV1 extensions) drops the alpha and doubles the chroma's pixels
   where ours filters them — measured on Windows 11 25H2, 2026-10-12 —
   and is no faster. Windows' is tried when ours refuses the file. A
   diagnostic: RUBRAVIEW_AVIF_OWN=0 goes to Windows first. */
static bool avif_own_first(void) {
    static int state = -1;
    if (state < 0) {
        const wchar_t *v = _wgetenv(L"RUBRAVIEW_AVIF_OWN");
        state = v && v[0] == L'0' ? 0 : 1;
    }
    return state == 1;
}

/* Room for width x height pixels of four bytes, behind eight bytes of
   TIFF header; NULL when it is too much. */
static uint8_t *tiff_room(int32_t width, int32_t height, HGLOBAL *out_memory) {
    enum { TAGS = 12 };
    *out_memory = NULL;
    if (width <= 0 || height <= 0) return NULL;
    uint64_t pixel_bytes = (uint64_t)width * (uint64_t)height * 4u;
    uint64_t total = 8u + pixel_bytes + 2u + TAGS * 12u + 4u + 8u;
    HGLOBAL memory = pixel_bytes <= 0x7F000000u ? GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)total) : NULL;
    uint8_t *tiff = memory ? (uint8_t*)GlobalLock(memory) : NULL;
    if (!tiff) { if (memory) GlobalFree(memory); return NULL; }
    *out_memory = memory;
    return tiff + 8;
}

/* The pixels (R, G, B, A; alpha not multiplied in) are in the room: the
   TIFF is written around them. The memory comes back unlocked, or is
   freed and NULL comes back. `ok` false only lets it go. */
static HGLOBAL tiff_finish(HGLOBAL memory, bool ok, int32_t width, int32_t height, uint32_t orientation) {
    enum { TAGS = 12 };
    if (!memory) return NULL;
    uint8_t *tiff = (uint8_t*)GlobalLock(memory);   /* a second lock on the room's: the same address */
    uint64_t pixel_bytes = (uint64_t)width * (uint64_t)height * 4u;
    ok = ok && tiff;
    if (ok) {
        uint32_t ifd = 8u + (uint32_t)pixel_bytes;
        uint32_t bits_at = ifd + 2u + TAGS * 12u + 4u;
        proven_sys_mem_copy(tiff, "II*\0", 4);
        tiff_u32(tiff + 4, ifd);
        uint8_t *p = tiff + ifd;
        tiff_u16(p, TAGS); p += 2;
        p = tiff_tag(p, 256, 4, 1, (uint32_t)width);
        p = tiff_tag(p, 257, 4, 1, (uint32_t)height);
        p = tiff_tag(p, 258, 3, 4, bits_at);          /* BitsPerSample: 8, 8, 8, 8 */
        p = tiff_tag(p, 259, 3, 1, 1);                /* no compression */
        p = tiff_tag(p, 262, 3, 1, 2);                /* RGB */
        p = tiff_tag(p, 273, 4, 1, 8);                /* the one strip */
        p = tiff_tag(p, 274, 3, 1, orientation);      /* the container's turn and mirroring, for the viewer to apply */
        p = tiff_tag(p, 277, 3, 1, 4);
        p = tiff_tag(p, 278, 4, 1, (uint32_t)height);
        p = tiff_tag(p, 279, 4, 1, (uint32_t)pixel_bytes);
        p = tiff_tag(p, 284, 3, 1, 1);
        p = tiff_tag(p, 338, 3, 1, 2);                /* the fourth sample is alpha, not multiplied in */
        tiff_u32(p, 0);
        for (int i = 0; i < 4; ++i) tiff_u16(tiff + bits_at + (uint32_t)i * 2u, 8);
    }
    if (tiff) GlobalUnlock(memory);
    GlobalUnlock(memory);                            /* the room's lock */
    if (!ok) { GlobalFree(memory); return NULL; }
    return memory;
}

/* WIC opens the finished TIFF. The memory is the stream's from here, or freed. */
static IWICBitmapDecoder *tiff_decoder(IWICImagingFactory *factory, HGLOBAL memory) {
    if (!memory) return NULL;
    IStream *stream = NULL;
    if (!factory || FAILED(CreateStreamOnHGlobal(memory, TRUE, &stream)) || !stream) {
        GlobalFree(memory);
        return NULL;
    }
    IWICBitmapDecoder *decoder = NULL;
    HRESULT hr = IWICImagingFactory_CreateDecoderFromStream(factory, stream, NULL, WICDecodeMetadataCacheOnDemand, &decoder);
    IStream_Release(stream);
    return SUCCEEDED(hr) ? decoder : NULL;
}

static HGLOBAL tiff_from_avif(proven_mem_view_t data_view) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    int32_t width = 0, height = 0;
    size_t frames = 0;
    rubraview_avif_t *avif = rubraview_avif_open(rubraview_mem_view(data, size), AVIF_MAX_SIDE, &width, &height, &frames);
    if (!avif) return NULL;

    uint32_t orientation = (uint32_t)rubraview_avif_orientation(avif);
    HGLOBAL memory = NULL;
    uint8_t *pixels = tiff_room(width, height, &memory);
    bool ok = pixels && rubraview_avif_frame(avif, 0, pixels, (size_t)width * 4u, false, NULL);
    rubraview_avif_close(avif);
    if (ok) {
        /* B, G, R, A as it was decoded: a TIFF's samples are R, G, B, A. */
        for (uint8_t *p = pixels, *end = p + (size_t)width * (size_t)height * 4u; p < end; p += 4) { uint8_t b = p[0]; p[0] = p[2]; p[2] = b; }
    }
    return tiff_finish(memory, ok, width, height, orientation);
}

static IWICBitmapDecoder *decoder_from_avif(IWICImagingFactory *factory, proven_mem_view_t data_view) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    return tiff_decoder(factory, tiff_from_avif(rubraview_mem_view(data, size)));
}

/* RV-110: a JPEG XL that Windows has no codec for is read by the FFmpeg
   beside the program, when there is one with libjxl in it, and handed on
   the same way. By the file's first bytes only: FFmpeg is not asked to
   guess at anything else Windows refused. */
static uint8_t *jxl_room(void *context, int32_t width, int32_t height) {
    HGLOBAL *memory = (HGLOBAL*)context;
    if (*memory) return NULL;                        /* asked once */
    return tiff_room(width, height, memory);
}

static HGLOBAL tiff_from_jxl(proven_mem_view_t data_view) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    if (!rubraview_image_is_jxl(rubraview_mem_view(data, size))) return NULL;
    HGLOBAL memory = NULL;
    int32_t width = 0, height = 0;
    bool ok = rubraview_pal_ffmpeg_jxl_decode(rubraview_mem_view(data, size), AVIF_MAX_SIDE, jxl_room, &memory, &width, &height);
    return tiff_finish(memory, ok, width, height, 1);
}

static IWICBitmapDecoder *decoder_from_jxl(IWICImagingFactory *factory, proven_mem_view_t data_view) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    return tiff_decoder(factory, tiff_from_jxl(rubraview_mem_view(data, size)));
}

/* RV-110: Windows' TIFF codec does not read BigTIFF. One under 4 GB is
   written out with an ordinary TIFF's directories (bigtiff.h) and read
   by that same codec: its strips, compressed as they are, stay put. */
static HGLOBAL tiff_from_bigtiff(proven_mem_view_t data_view) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    size_t extra = rubraview_bigtiff_classic_extra(rubraview_mem_view(data, size));
    if (extra == 0 || (uint64_t)size + extra > 0x7F000000u) return NULL;
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size + extra);
    uint8_t *out = memory ? (uint8_t*)GlobalLock(memory) : NULL;
    bool ok = out && rubraview_bigtiff_to_classic(rubraview_mem_view(data, size), rubraview_mem_mut(out, size + extra));
    if (out) GlobalUnlock(memory);
    if (!ok) { if (memory) GlobalFree(memory); return NULL; }
    return memory;
}

/* RV-338 (RFC-0011 B1): a QOI read by our own code, handed on as the same uncompressed TIFF. */
static HGLOBAL tiff_from_qoi(proven_mem_view_t data) {
    int32_t width = 0, height = 0;
    if (!rubraview_qoi_info(data, &width, &height)) return NULL;
    HGLOBAL memory = NULL;
    uint8_t *pixels = tiff_room(width, height, &memory);
    bool ok = pixels && rubraview_qoi_decode(data, pixels, (size_t)width * 4u);
    return tiff_finish(memory, ok, width, height, 1);
}

/* What Windows has no codec for and is not an AVIF: a JPEG XL, a BigTIFF, a QOI. */
static IWICBitmapDecoder *decoder_from_other(IWICImagingFactory *factory, proven_mem_view_t data_view) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    if (rubraview_bigtiff_is(rubraview_mem_view(data, size))) return tiff_decoder(factory, tiff_from_bigtiff(rubraview_mem_view(data, size)));
    if (rubraview_qoi_info(data_view, NULL, NULL)) return tiff_decoder(factory, tiff_from_qoi(data_view));
    return decoder_from_jxl(factory, rubraview_mem_view(data, size));
}

static IWICBitmapDecoder *decoder_for_path(proven_u8str_view_t path) {
    IWICImagingFactory *factory = wic_factory();
    if (!factory || path.size == 0) return NULL;

    WCHAR wide[4096];
    if (!rubraview_pal_path_wide(path, wide, 4096)) return NULL;   /* RV-328: Windows' literal form when needed */

    HANDLE file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (file == INVALID_HANDLE_VALUE) return NULL;

    LARGE_INTEGER file_size;
    if (!GetFileSizeEx(file, &file_size) || file_size.QuadPart <= 0 ||
        file_size.QuadPart > (LONGLONG)MAX_IMAGE_FILE_BYTES) {
        CloseHandle(file);
        return NULL;
    }
    DWORD size = (DWORD)file_size.QuadPart;

    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!memory) { CloseHandle(file); return NULL; }

    BYTE *bytes = (BYTE*)GlobalLock(memory);
    DWORD total = 0;
    while (bytes && total < size) {
        DWORD got = 0;
        if (!ReadFile(file, bytes + total, size - total, &got, NULL) || got == 0) break;
        total += got;
    }
    if (bytes) GlobalUnlock(memory);
    CloseHandle(file);
    if (!bytes || total != size) { GlobalFree(memory); return NULL; }

    /* fDeleteOnRelease: the stream frees the memory when the last
       reference — ours or the decoder's — goes away. */
    IStream *stream = NULL;
    if (FAILED(CreateStreamOnHGlobal(memory, TRUE, &stream)) || !stream) {
        GlobalFree(memory);
        return NULL;
    }
    ULARGE_INTEGER stream_size = { .QuadPart = size };
    IStream_SetSize(stream, stream_size);

    IWICBitmapDecoder *decoder = NULL;
    bool avif = false;
    const uint8_t *again = (const uint8_t*)GlobalLock(memory);
    if (again) {
        avif = rubraview_avif_is(rubraview_mem_view(again, size));
        if (avif && avif_own_first()) decoder = decoder_from_avif(factory, rubraview_mem_view(again, size));
        GlobalUnlock(memory);
    }
    if (!decoder &&
        (FAILED(IWICImagingFactory_CreateDecoderFromStream(factory, stream, NULL,
                                                           WICDecodeMetadataCacheOnDemand, &decoder)) || !decoder)) {
        /* RV-110: no codec in Windows for it — an AVIF is read by ours. */
        decoder = NULL;
        again = (const uint8_t*)GlobalLock(memory);
        if (again) {
            decoder = avif ? (avif_own_first() ? NULL : decoder_from_avif(factory, rubraview_mem_view(again, size)))
                           : decoder_from_other(factory, rubraview_mem_view(again, size));
            GlobalUnlock(memory);
        }
    }
    IStream_Release(stream); /* the decoder holds its own reference */
    return decoder;
}

/* Opens a decoder over bytes already in memory — the path an archive
   page takes, since it has no filename to give WIC. The stream must
   outlive the decoder, so the caller is handed both. */
IWICBitmapDecoder *rubraview_wic_decoder_for_bytes(IWICImagingFactory *factory, proven_mem_view_t data_view,
                                                   IWICStream **out_stream) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    *out_stream = NULL;
    if (!factory || !data || size == 0 || size > UINT32_MAX) return NULL;

    IWICStream *stream = NULL;
    if (FAILED(IWICImagingFactory_CreateStream(factory, &stream)) || !stream) return NULL;
    if (FAILED(IWICStream_InitializeFromMemory(stream, (BYTE*)(uintptr_t)data, (DWORD)size))) {
        IWICStream_Release(stream);
        return NULL;
    }

    IWICBitmapDecoder *decoder = NULL;
    bool avif = rubraview_avif_is(rubraview_mem_view(data, size));
    /* RV-110: as for a path. A decoder of ours owns what it reads: no stream to hand back. */
    if (avif && avif_own_first() && (decoder = decoder_from_avif(factory, rubraview_mem_view(data, size))) != NULL) {
        IWICStream_Release(stream);
        return decoder;
    }
    if (FAILED(IWICImagingFactory_CreateDecoderFromStream(factory, (IStream*)stream, NULL,
                                                          WICDecodeMetadataCacheOnDemand, &decoder)) || !decoder) {
        IWICStream_Release(stream);
        if (avif) return avif_own_first() ? NULL : decoder_from_avif(factory, rubraview_mem_view(data, size));
        return decoder_from_other(factory, rubraview_mem_view(data, size));
    }
    *out_stream = stream;
    return decoder;
}

static IWICBitmapDecoder *decoder_for_memory(proven_mem_view_t data_view, IWICStream **out_stream) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    return rubraview_wic_decoder_for_bytes(wic_factory(), rubraview_mem_view(data, size), out_stream);
}

/* RV-110: the tiles read a picture band by band, and a decoder of ours
   would decode the whole of it for every band. So what ours reads is
   turned once into the same uncompressed TIFF and the bands are read from
   that; a BigTIFF likewise, as the ordinary TIFF it is read as. NULL when
   the bytes are not ours to read, or Windows reads them itself (as the
   page then did). */
uint8_t *rubraview_wic_own_tiff(IWICImagingFactory *factory, proven_mem_view_t data_view,
                                size_t *out_size, void **out_owner) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    *out_size = 0;
    *out_owner = NULL;
    if (!factory || !data || size == 0 || size > UINT32_MAX) return NULL;
    bool avif = rubraview_avif_is(rubraview_mem_view(data, size));
    bool bigtiff = rubraview_bigtiff_is(rubraview_mem_view(data, size));
    bool qoi = rubraview_qoi_info(data_view, NULL, NULL);   /* RV-338 */
    if (!avif && !bigtiff && !qoi && !rubraview_image_is_jxl(rubraview_mem_view(data, size))) return NULL;
    if (!(avif && avif_own_first())) {
        IWICStream *stream = NULL;
        IWICBitmapDecoder *windows = NULL;
        bool reads = SUCCEEDED(IWICImagingFactory_CreateStream(factory, &stream)) && stream &&
                     SUCCEEDED(IWICStream_InitializeFromMemory(stream, (BYTE*)(uintptr_t)data, (DWORD)size)) &&
                     SUCCEEDED(IWICImagingFactory_CreateDecoderFromStream(factory, (IStream*)stream, NULL,
                                                                          WICDecodeMetadataCacheOnDemand, &windows)) && windows;
        if (windows) IWICBitmapDecoder_Release(windows);
        if (stream) IWICStream_Release(stream);
        if (reads) return NULL;
    }
    HGLOBAL memory = avif ? tiff_from_avif(rubraview_mem_view(data, size)) : bigtiff ? tiff_from_bigtiff(rubraview_mem_view(data, size))
                   : qoi ? tiff_from_qoi(data_view) : tiff_from_jxl(rubraview_mem_view(data, size));
    uint8_t *tiff = memory ? (uint8_t*)GlobalLock(memory) : NULL;
    if (!tiff) { if (memory) GlobalFree(memory); return NULL; }
    *out_size = GlobalSize(memory);
    *out_owner = memory;
    return tiff;
}

void rubraview_wic_own_tiff_free(void *owner) {
    if (!owner) return;
    GlobalUnlock((HGLOBAL)owner);
    GlobalFree((HGLOBAL)owner);
}

/* One entry point for both: a path when there is one, bytes otherwise. */
static IWICBitmapDecoder *decoder_for_source(proven_u8str_view_t path, proven_mem_view_t data_view,
                                             IWICStream **out_stream) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    *out_stream = NULL;
    if (path.size > 0) return decoder_for_path(path);
    return decoder_for_memory(rubraview_mem_view(data, size), out_stream);
}

/* §3.20.1: GIF stores a frame's delay in hundredths of a second under
   the graphic control extension. Other containers state none, which the
   animation clock replaces with its own minimum. */
static double frame_delay_seconds(IWICBitmapDecoder *decoder, UINT frame_index) {
    IWICBitmapFrameDecode *frame = NULL;
    if (FAILED(IWICBitmapDecoder_GetFrame(decoder, frame_index, &frame)) || !frame) return 0.0;

    double seconds = 0.0;
    IWICMetadataQueryReader *reader = NULL;
    if (SUCCEEDED(IWICBitmapFrameDecode_GetMetadataQueryReader(frame, &reader)) && reader) {
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(IWICMetadataQueryReader_GetMetadataByName(reader, L"/grctlext/Delay", &value)) &&
            value.vt == VT_UI2) {
            seconds = (double)value.uiVal / 100.0;
        }
        PropVariantClear(&value);
        IWICMetadataQueryReader_Release(reader);
    }

    IWICBitmapFrameDecode_Release(frame);
    return seconds;
}

size_t rubraview_pal_image_frame_info(proven_u8str_view_t path,
                                      proven_mem_view_t data_view,
                                      rubraview_frame_t *out_frames, size_t cap) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    IWICStream *stream = NULL;
    IWICBitmapDecoder *decoder = decoder_for_source(path, rubraview_mem_view(data, size), &stream);
    if (!decoder) {
        if (stream) IWICStream_Release(stream);
        return 0;
    }

    UINT count = 0;
    HRESULT hr = IWICBitmapDecoder_GetFrameCount(decoder, &count);
    if (FAILED(hr)) count = 0;

    for (UINT i = 0; out_frames && i < count && (size_t)i < cap; ++i) {
        out_frames[i] = (rubraview_frame_t){ 0 };
        out_frames[i].delay_seconds = frame_delay_seconds(decoder, i);
        out_frames[i].width = 0;
        out_frames[i].height = 0;

        /* An ICO's frames differ in size and nothing else, so the size
           is not a detail here — it is how the largest one is found. */
        IWICBitmapFrameDecode *frame = NULL;
        if (SUCCEEDED(IWICBitmapDecoder_GetFrame(decoder, i, &frame)) && frame) {
            UINT w = 0, h = 0;
            if (SUCCEEDED(IWICBitmapFrameDecode_GetSize(frame, &w, &h))) {
                out_frames[i].width = (int32_t)w;
                out_frames[i].height = (int32_t)h;
            }
            IWICBitmapFrameDecode_Release(frame);
        }
    }

    IWICBitmapDecoder_Release(decoder);
    if (stream) IWICStream_Release(stream);
    return (size_t)count;
}

rubraview_image_load_result_t rubraview_pal_image_load_frame(rubraview_renderer_t *renderer,
                                                             proven_u8str_view_t path,
                                                             proven_mem_view_t data_view,
                                                             size_t frame_index,
                                                             bool apply_exif_orientation,
                                                             double *out_delay_seconds) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    rubraview_image_load_result_t result = { .texture = NULL, .width = 0, .height = 0, .exif_orientation = 1, .ok = false };
    if (out_delay_seconds) *out_delay_seconds = 0.0;

    IWICStream *stream = NULL;
    IWICBitmapDecoder *decoder = decoder_for_source(path, rubraview_mem_view(data, size), &stream);
    if (!decoder || !renderer) {
        if (decoder) IWICBitmapDecoder_Release(decoder);
        if (stream) IWICStream_Release(stream);
        return result;
    }

    UINT count = 0;
    if (FAILED(IWICBitmapDecoder_GetFrameCount(decoder, &count)) || frame_index >= (size_t)count) {
        IWICBitmapDecoder_Release(decoder);
        if (stream) IWICStream_Release(stream);
        return result;
    }

    if (out_delay_seconds) *out_delay_seconds = frame_delay_seconds(decoder, (UINT)frame_index);
    result = finish_decode_frame(renderer, decoder, (UINT)frame_index, apply_exif_orientation);

    IWICBitmapDecoder_Release(decoder);
    if (stream) IWICStream_Release(stream);
    return result;
}

/* ---- an animation kept open (D-82) ---- */

static double anim_delay(double seconds);

struct rubraview_anim_reader {
    IWICBitmapDecoder *decoder;  /* a GIF or a WebP; NULL for an APNG */
    IWICStream        *stream;   /* over `owned` */
    uint8_t           *owned;    /* the file */
    rubraview_frame_t *frames;
    /* D-84: an APNG, whose frames are each written out as a PNG of their own. */
    rubraview_apng_t   apng;
    uint8_t           *png;
    size_t             png_cap;
    /* RV-110: an AVIF that moves, read by the vendored libavif (Windows shows its first picture only). */
    rubraview_avif_t  *avif;
    /* RV-110: a JPEG XL that moves, read whole by FFmpeg when it was opened: R, G, B, A of each picture. */
    uint8_t          **jxl;
    size_t             jxl_count, jxl_bytes;
    int32_t            jxl_w, jxl_h;
    bool               jxl_cut;         /* more pictures than the limits let in */
};

/* All of a JPEG XL's pictures are held at once: no more of it than this. */
#define JXL_ANIM_BYTES ((size_t)768 << 20)
#define JXL_ANIM_FRAMES 4096

static uint8_t *anim_jxl_room(void *context, int32_t width, int32_t height, double seconds) {
    rubraview_anim_reader_t *reader = (rubraview_anim_reader_t*)context;
    size_t bytes = (size_t)width * (size_t)height * 4u;
    if (reader->jxl_count == 0) { reader->jxl_w = width; reader->jxl_h = height; }
    if (width != reader->jxl_w || height != reader->jxl_h) return NULL;
    if (reader->jxl_count >= JXL_ANIM_FRAMES || reader->jxl_bytes + bytes > JXL_ANIM_BYTES) {
        reader->jxl_cut = true;
        return NULL;
    }
    if ((reader->jxl_count & (reader->jxl_count + 1)) == 0) {       /* 0, 1, 3, 7: room for twice as many */
        size_t room = (reader->jxl_count + 1) * 2;
        uint8_t **more = (uint8_t**)rubraview_realloc(rubraview_mem_mut(reader->jxl, room * sizeof(uint8_t*)));
        rubraview_frame_t *frames = more ? (rubraview_frame_t*)rubraview_realloc(rubraview_mem_mut(reader->frames, room * sizeof(rubraview_frame_t))) : NULL;
        if (more) reader->jxl = more;
        if (frames) reader->frames = frames;
        if (!more || !frames) return NULL;
    }
    uint8_t *pixels = (uint8_t*)rubraview_alloc(bytes);
    if (!pixels) return NULL;
    reader->frames[reader->jxl_count] = (rubraview_frame_t){ .delay_seconds = anim_delay(seconds), .width = width, .height = height,
                                                             .disposal = RUBRAVIEW_FRAME_KEEP, .replaces = true };
    reader->jxl[reader->jxl_count++] = pixels;
    reader->jxl_bytes += bytes;
    return pixels;
}

/* The WebP codec ships apart from Windows' own; its GUID is not in every SDK's headers. */
static const GUID ANIM_CONTAINER_WEBP = { 0xe094b0e2, 0x67f2, 0x45b3, { 0xb0, 0xea, 0x11, 0x53, 0x37, 0xca, 0x7c, 0xf3 } };

static bool query_uint(IWICMetadataQueryReader *reader, const WCHAR *name, uint32_t *out) {
    PROPVARIANT value;
    PropVariantInit(&value);
    bool ok = false;
    if (SUCCEEDED(IWICMetadataQueryReader_GetMetadataByName(reader, name, &value))) {
        ok = true;
        switch (value.vt) {
            case VT_UI1: *out = value.bVal; break;
            case VT_UI2: *out = value.uiVal; break;
            case VT_UI4: *out = value.ulVal; break;
            case VT_I4:  *out = value.lVal > 0 ? (uint32_t)value.lVal : 0; break;
            case VT_BOOL: *out = value.boolVal ? 1 : 0; break;
            default: ok = false; break;
        }
    }
    PropVariantClear(&value);
    return ok;
}

/* A delay of a hundredth of a second or less is not meant: writers leave
   it so for "as fast as it goes", and every browser shows a tenth. */
static double anim_delay(double seconds) {
    return seconds <= 0.0101 ? 0.1 : seconds;
}

/* The file whole, read with full sharing and closed at once (see decoder_for_path). */
static uint8_t *file_read_whole(proven_u8str_view_t path, size_t *out_size) {
    *out_size = 0;
    if (path.size == 0) return NULL;
    WCHAR wide[4096];
    if (!rubraview_pal_path_wide(path, wide, 4096)) return NULL;   /* RV-328 */

    HANDLE file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (file == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER file_size;
    if (!GetFileSizeEx(file, &file_size) || file_size.QuadPart <= 0 ||
        file_size.QuadPart > (LONGLONG)MAX_IMAGE_FILE_BYTES) {
        CloseHandle(file);
        return NULL;
    }
    DWORD size = (DWORD)file_size.QuadPart;
    uint8_t *bytes = (uint8_t*)rubraview_alloc(size);
    DWORD total = 0;
    while (bytes && total < size) {
        DWORD got = 0;
        if (!ReadFile(file, bytes + total, size - total, &got, NULL) || got == 0) break;
        total += got;
    }
    CloseHandle(file);
    if (!bytes || total != size) { rubraview_free(bytes); return NULL; }
    *out_size = size;
    return bytes;
}

bool rubraview_pal_anim_cut(const rubraview_anim_reader_t *reader) {
    return reader && reader->jxl_cut;
}

void rubraview_pal_anim_close(rubraview_anim_reader_t *reader) {
    if (!reader) return;
    if (reader->decoder) IWICBitmapDecoder_Release(reader->decoder);
    if (reader->stream) IWICStream_Release(reader->stream);
    rubraview_apng_free(&reader->apng);
    rubraview_avif_close(reader->avif);
    for (size_t i = 0; i < reader->jxl_count; ++i) rubraview_free(reader->jxl[i]);
    rubraview_free(reader->jxl);
    rubraview_free(reader->png);
    rubraview_free(reader->frames);
    rubraview_free(reader->owned);
    rubraview_free(reader);
}

/* D-84: the frames of an APNG, from the file's own chunks. */
static bool anim_open_apng(rubraview_anim_reader_t *reader, size_t size, size_t *out_count,
                           uint32_t *canvas_w, uint32_t *canvas_h) {
    if (!rubraview_apng_parse(rubraview_mem_view(reader->owned, size), &reader->apng) || reader->apng.frame_count <= 1) return false;
    size_t count = reader->apng.frame_count;
    reader->frames = (rubraview_frame_t*)rubraview_alloc_zero(count, sizeof(rubraview_frame_t));
    if (!reader->frames) return false;
    for (size_t i = 0; i < count; ++i) {
        const rubraview_apng_frame_t *in = &reader->apng.frames[i];
        reader->frames[i] = (rubraview_frame_t){
            .delay_seconds = anim_delay(in->delay_seconds),
            .width = (int32_t)in->width, .height = (int32_t)in->height,
            .left = (int32_t)in->left, .top = (int32_t)in->top,
            .disposal = in->dispose == RUBRAVIEW_APNG_DISPOSE_BACKGROUND ? RUBRAVIEW_FRAME_CLEAR
                      : in->dispose == RUBRAVIEW_APNG_DISPOSE_PREVIOUS ? RUBRAVIEW_FRAME_RESTORE
                      : RUBRAVIEW_FRAME_KEEP,
            .replaces = in->replaces,
        };
    }
    *out_count = count;
    *canvas_w = reader->apng.width;
    *canvas_h = reader->apng.height;
    return true;
}

rubraview_anim_reader_t *rubraview_pal_anim_open(proven_u8str_view_t path, proven_mem_view_t data_view,
                                                 const rubraview_frame_t **out_frames, size_t *out_count,
                                                 int32_t *out_canvas_width, int32_t *out_canvas_height) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    if (!out_frames || !out_count || !out_canvas_width || !out_canvas_height) return NULL;
    *out_frames = NULL;
    *out_count = 0;
    *out_canvas_width = *out_canvas_height = 0;

    rubraview_anim_reader_t *reader = (rubraview_anim_reader_t*)rubraview_alloc_zero(1, sizeof(*reader));
    if (!reader) return NULL;
    /* The reader reads the bytes for as long as it lives, so it has its own. */
    if (path.size > 0) {
        reader->owned = file_read_whole(path, &size);
    } else if (data && size > 0) {
        reader->owned = (uint8_t*)rubraview_alloc(size);
        if (reader->owned) proven_sys_mem_copy(reader->owned, data, size);
    }
    if (!reader->owned) { rubraview_pal_anim_close(reader); return NULL; }

    uint32_t canvas_w = 0, canvas_h = 0;
    size_t described = 0;
    if (rubraview_avif_is(rubraview_mem_view(reader->owned, size))) {
        int32_t w = 0, h = 0;
        size_t count = 0;
        reader->avif = rubraview_avif_open(rubraview_mem_view(reader->owned, size), AVIF_MAX_SIDE, &w, &h, &count);
        reader->frames = reader->avif && count > 1 ? (rubraview_frame_t*)rubraview_alloc_zero(count, sizeof(rubraview_frame_t)) : NULL;
        if (!reader->frames) { rubraview_pal_anim_close(reader); return NULL; }
        /* The times are in the container: no picture is decoded to learn them. */
        for (size_t i = 0; i < count; ++i) {
            reader->frames[i] = (rubraview_frame_t){ .delay_seconds = anim_delay(rubraview_avif_frame_seconds(reader->avif, i)),
                                                     .width = w, .height = h,
                                                     .disposal = RUBRAVIEW_FRAME_KEEP, .replaces = true };
        }
        described = count;
        canvas_w = (uint32_t)w;
        canvas_h = (uint32_t)h;
    } else if (rubraview_image_is_jxl(rubraview_mem_view(reader->owned, size))) {
        /* Windows' codec, where there is one, shows its first picture only. */
        if (!rubraview_pal_ffmpeg_jxl_frames(rubraview_mem_view(reader->owned, size), AVIF_MAX_SIDE, anim_jxl_room, reader) ||
            reader->jxl_count <= 1) {
            rubraview_pal_anim_close(reader);
            return NULL;
        }
        described = reader->jxl_count;
        canvas_w = (uint32_t)reader->jxl_w;
        canvas_h = (uint32_t)reader->jxl_h;
    } else if (rubraview_apng_is_png(rubraview_mem_view(reader->owned, size))) {
        /* Windows' PNG codec shows an APNG as its one still picture. */
        if (!anim_open_apng(reader, size, &described, &canvas_w, &canvas_h)) {
            rubraview_pal_anim_close(reader);
            return NULL;
        }
    } else {
        reader->decoder = decoder_for_memory(rubraview_mem_view(reader->owned, size), &reader->stream);
        GUID container;
        UINT count = 0;
        if (!reader->decoder ||
            FAILED(IWICBitmapDecoder_GetContainerFormat(reader->decoder, &container)) ||
            FAILED(IWICBitmapDecoder_GetFrameCount(reader->decoder, &count)) || count <= 1) {
            rubraview_pal_anim_close(reader);
            return NULL;
        }
        bool gif = IsEqualGUID(&container, &GUID_ContainerFormatGif);
        bool webp = IsEqualGUID(&container, &ANIM_CONTAINER_WEBP);
        if (!gif && !webp) {
            rubraview_pal_anim_close(reader);
            return NULL;
        }
        reader->frames = (rubraview_frame_t*)rubraview_alloc_zero(count, sizeof(rubraview_frame_t));
        if (!reader->frames) { rubraview_pal_anim_close(reader); return NULL; }

        /* A GIF says the whole picture's size apart from its frames'. */
        if (gif) {
            IWICMetadataQueryReader *whole = NULL;
            if (SUCCEEDED(IWICBitmapDecoder_GetMetadataQueryReader(reader->decoder, &whole)) && whole) {
                (void)query_uint(whole, L"/logscrdesc/Width", &canvas_w);
                (void)query_uint(whole, L"/logscrdesc/Height", &canvas_h);
                IWICMetadataQueryReader_Release(whole);
            }
        }

        for (UINT i = 0; i < count; ++i) {
            IWICBitmapFrameDecode *frame = NULL;
            if (FAILED(IWICBitmapDecoder_GetFrame(reader->decoder, i, &frame)) || !frame) break;
            UINT w = 0, h = 0;
            if (FAILED(IWICBitmapFrameDecode_GetSize(frame, &w, &h)) || w == 0 || h == 0 || w > INT32_MAX || h > INT32_MAX) {
                IWICBitmapFrameDecode_Release(frame);
                break;
            }
            rubraview_frame_t *out = &reader->frames[described];
            *out = (rubraview_frame_t){ .delay_seconds = 0.1, .width = (int32_t)w, .height = (int32_t)h,
                                        .disposal = RUBRAVIEW_FRAME_KEEP, .replaces = webp };
            IWICMetadataQueryReader *meta = NULL;
            if (SUCCEEDED(IWICBitmapFrameDecode_GetMetadataQueryReader(frame, &meta)) && meta) {
                uint32_t v = 0;
                if (gif) {
                    if (query_uint(meta, L"/grctlext/Delay", &v)) out->delay_seconds = anim_delay((double)v / 100.0);
                    if (query_uint(meta, L"/grctlext/Disposal", &v)) {
                        out->disposal = v == 2 ? RUBRAVIEW_FRAME_CLEAR : v == 3 ? RUBRAVIEW_FRAME_RESTORE : RUBRAVIEW_FRAME_KEEP;
                    }
                    if (query_uint(meta, L"/imgdesc/Left", &v)) out->left = (int32_t)v;
                    if (query_uint(meta, L"/imgdesc/Top", &v)) out->top = (int32_t)v;
                } else {
                    /* The WebP codec hands each frame over as the whole picture
                       already laid together; only its time is read. */
                    if (query_uint(meta, L"/ANMF/FrameDuration", &v)) out->delay_seconds = anim_delay((double)v / 1000.0);
                }
                IWICMetadataQueryReader_Release(meta);
            }
            IWICBitmapFrameDecode_Release(frame);
            if (described == 0 && (canvas_w == 0 || canvas_h == 0)) { canvas_w = w; canvas_h = h; }
            ++described;
        }
    }
    if (described <= 1 || canvas_w == 0 || canvas_h == 0 || canvas_w > 32767 || canvas_h > 32767) {
        rubraview_pal_anim_close(reader);
        return NULL;
    }
    *out_frames = reader->frames;
    *out_count = described;
    *out_canvas_width = (int32_t)canvas_w;
    *out_canvas_height = (int32_t)canvas_h;
    return reader;
}

/* One decoded frame as premultiplied BGRA. */
static bool anim_copy_frame(IWICBitmapFrameDecode *frame, uint8_t *dst, size_t stride, int32_t rows) {
    IWICImagingFactory *factory = wic_factory();
    bool ok = false;
    IWICFormatConverter *converter = NULL;
    if (factory && SUCCEEDED(IWICImagingFactory_CreateFormatConverter(factory, &converter)) && converter) {
        UINT w = 0, h = 0;
        if (SUCCEEDED(IWICFormatConverter_Initialize(converter, (IWICBitmapSource*)frame,
                                                     &GUID_WICPixelFormat32bppPBGRA,
                                                     WICBitmapDitherTypeNone, NULL, 0.0,
                                                     WICBitmapPaletteTypeCustom)) &&
            SUCCEEDED(IWICFormatConverter_GetSize(converter, &w, &h)) &&
            w > 0 && h > 0 && (size_t)w * 4 <= stride && h <= (UINT)rows &&
            stride <= UINT_MAX && stride * (size_t)h <= UINT_MAX) {
            ok = SUCCEEDED(IWICFormatConverter_CopyPixels(converter, NULL, (UINT)stride, (UINT)(stride * h), dst));
        }
        IWICFormatConverter_Release(converter);
    }
    return ok;
}

bool rubraview_pal_anim_read(rubraview_anim_reader_t *reader, size_t index, uint8_t *dst, size_t stride, int32_t rows) {
    if (!reader || !dst || rows <= 0 || index > UINT_MAX) return false;

    if (reader->avif) {
        return rows >= reader->frames[index].height && rubraview_avif_frame(reader->avif, index, dst, stride, true, NULL);
    }
    if (reader->jxl) {
        if (index >= reader->jxl_count || rows < reader->jxl_h || stride < (size_t)reader->jxl_w * 4u) return false;
        const uint8_t *from = reader->jxl[index];
        for (int32_t y = 0; y < reader->jxl_h; ++y) {
            uint8_t *to = dst + (size_t)y * stride;
            for (int32_t x = 0; x < reader->jxl_w; ++x, from += 4, to += 4) {
                uint32_t a = from[3];                 /* B, G, R with the alpha multiplied in */
                to[0] = (uint8_t)((from[2] * a + 127u) / 255u);
                to[1] = (uint8_t)((from[1] * a + 127u) / 255u);
                to[2] = (uint8_t)((from[0] * a + 127u) / 255u);
                to[3] = (uint8_t)a;
            }
        }
        return true;
    }
    if (!reader->decoder) {
        /* An APNG's frame: as a PNG of its own, which the PNG codec reads. */
        size_t need = rubraview_apng_frame_png_size(&reader->apng, index);
        if (need == 0) return false;
        if (need > reader->png_cap) {
            uint8_t *more = (uint8_t*)rubraview_realloc(rubraview_mem_mut(reader->png, need));
            if (!more) return false;
            reader->png = more;
            reader->png_cap = need;
        }
        if (rubraview_apng_frame_png(&reader->apng, index, reader->png, reader->png_cap) != need) return false;
        IWICStream *stream = NULL;
        IWICBitmapDecoder *decoder = decoder_for_memory(rubraview_mem_view(reader->png, need), &stream);
        bool ok = false;
        if (decoder) {
            IWICBitmapFrameDecode *frame = NULL;
            if (SUCCEEDED(IWICBitmapDecoder_GetFrame(decoder, 0, &frame)) && frame) {
                ok = anim_copy_frame(frame, dst, stride, rows);
                IWICBitmapFrameDecode_Release(frame);
            }
            IWICBitmapDecoder_Release(decoder);
        }
        if (stream) IWICStream_Release(stream);
        return ok;
    }

    IWICBitmapFrameDecode *frame = NULL;
    if (FAILED(IWICBitmapDecoder_GetFrame(reader->decoder, (UINT)index, &frame)) || !frame) return false;
    bool ok = anim_copy_frame(frame, dst, stride, rows);
    IWICBitmapFrameDecode_Release(frame);
    return ok;
}

rubraview_image_load_result_t rubraview_pal_image_load_texture(rubraview_renderer_t *renderer,
                                                               proven_u8str_view_t path,
                                                               bool apply_exif_orientation) {
    rubraview_image_load_result_t result = { .texture = NULL, .width = 0, .height = 0, .exif_orientation = 1, .ok = false };

    if (!renderer) return result;

    /* decoder_for_path reads the file whole so WIC never holds it open. */
    IWICBitmapDecoder *decoder = decoder_for_path(path);
    if (!decoder) return result;

    result = finish_decode(renderer, decoder, apply_exif_orientation);
    IWICBitmapDecoder_Release(decoder);
    return result;
}

rubraview_image_load_result_t rubraview_pal_image_load_texture_from_memory(rubraview_renderer_t *renderer,
                                                                           proven_mem_view_t data_view,
                                                                           bool apply_exif_orientation) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    rubraview_image_load_result_t result = { .texture = NULL, .width = 0, .height = 0, .exif_orientation = 1, .ok = false };

    IWICImagingFactory *factory = wic_factory();
    if (!factory || !renderer || !data || size == 0 || size > UINT32_MAX) return result;

    /* The bytes are not copied: `data` must stay valid for the duration
       of this call, which it does since decoding completes before
       returning. This is the path CBZ pages take in M4 — and, RV-110, an
       AVIF or a JPEG XL in an archive is read as one in a folder is. */
    IWICStream *stream = NULL;
    IWICBitmapDecoder *decoder = decoder_for_memory(rubraview_mem_view(data, size), &stream);
    if (!decoder) return result;

    result = finish_decode(renderer, decoder, apply_exif_orientation);
    IWICBitmapDecoder_Release(decoder);
    if (stream) IWICStream_Release(stream);
    return result;
}

/* ---- RV-393: single-read off-thread decode to premultiplied BGRA32 ---- */

static uint8_t *file_read_timed(proven_u8str_view_t path, size_t *out_size, double *out_ms, uint64_t *out_bytes) {
    *out_size = 0;
    if (out_ms) *out_ms = 0.0;
    if (out_bytes) *out_bytes = 0;
    if (path.size == 0) return NULL;
    WCHAR wide[4096];
    if (!rubraview_pal_path_wide(path, wide, 4096)) return NULL;

    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    HANDLE file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        QueryPerformanceCounter(&t1);
        if (out_ms && freq.QuadPart > 0) *out_ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
        return NULL;
    }
    LARGE_INTEGER file_size;
    if (!GetFileSizeEx(file, &file_size) || file_size.QuadPart <= 0 ||
        file_size.QuadPart > (LONGLONG)MAX_IMAGE_FILE_BYTES) {
        CloseHandle(file);
        QueryPerformanceCounter(&t1);
        if (out_ms && freq.QuadPart > 0) *out_ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
        return NULL;
    }
    DWORD size = (DWORD)file_size.QuadPart;
    uint8_t *bytes = (uint8_t*)rubraview_alloc(size);
    DWORD total = 0;
    while (bytes && total < size) {
        DWORD got = 0;
        if (!ReadFile(file, bytes + total, size - total, &got, NULL) || got == 0) break;
        total += got;
    }
    CloseHandle(file);
    QueryPerformanceCounter(&t1);
    if (out_ms && freq.QuadPart > 0) *out_ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
    if (!bytes || total != size) {
        rubraview_free(bytes);
        return NULL;
    }
    *out_size = size;
    if (out_bytes) *out_bytes = (uint64_t)size;
    return bytes;
}

static void rgba_to_pbgra_inplace(uint8_t *px, size_t pixels) {
    for (size_t i = 0; i < pixels; ++i, px += 4) {
        uint32_t r = px[0], g = px[1], b = px[2], a = px[3];
        if (a == 255u) {
            px[0] = (uint8_t)b;
            px[2] = (uint8_t)r;
        } else if (a == 0u) {
            px[0] = px[1] = px[2] = 0u;
        } else {
            px[0] = (uint8_t)((b * a + 127u) / 255u);
            px[1] = (uint8_t)((g * a + 127u) / 255u);
            px[2] = (uint8_t)((r * a + 127u) / 255u);
        }
    }
}

static uint8_t *bgra_apply_orientation(uint8_t *src, int32_t w, int32_t h, int32_t orientation,
                                       int32_t *out_w, int32_t *out_h) {
    if (orientation <= 1 || orientation > 8) { *out_w = w; *out_h = h; return src; }
    bool swap = (orientation >= 5 && orientation <= 8);
    int32_t dw = swap ? h : w;
    int32_t dh = swap ? w : h;
    uint8_t *dst = (uint8_t*)rubraview_malloc_product((size_t)dw, (size_t)dh, 4u);
    if (!dst) { *out_w = w; *out_h = h; return src; }
    for (int32_t y = 0; y < h; ++y) {
        for (int32_t x = 0; x < w; ++x) {
            int32_t dx = x, dy = y;
            switch (orientation) {
                case 2: dx = w - 1 - x; dy = y; break;
                case 3: dx = w - 1 - x; dy = h - 1 - y; break;
                case 4: dx = x; dy = h - 1 - y; break;
                case 5: dx = y; dy = x; break;
                case 6: dx = h - 1 - y; dy = x; break;
                case 7: dx = h - 1 - y; dy = w - 1 - x; break;
                case 8: dx = y; dy = w - 1 - x; break;
                default: break;
            }
            proven_sys_mem_copy(dst + ((size_t)dy * (size_t)dw + (size_t)dx) * 4u,
                                src + ((size_t)y * (size_t)w + (size_t)x) * 4u, 4u);
        }
    }
    rubraview_free(src);
    *out_w = dw;
    *out_h = dh;
    return dst;
}

static uint8_t *bgra_downsample_nearest(uint8_t *src, int32_t sw, int32_t sh, int32_t tw, int32_t th) {
    if (tw <= 0 || th <= 0 || (tw == sw && th == sh)) return src;
    uint8_t *dst = (uint8_t*)rubraview_malloc_product((size_t)tw, (size_t)th, 4u);
    if (!dst) return src;
    for (int32_t y = 0; y < th; ++y) {
        int32_t sy = (int32_t)(((int64_t)y * sh) / th);
        const uint8_t *srow = src + (size_t)sy * (size_t)sw * 4u;
        uint8_t *drow = dst + (size_t)y * (size_t)tw * 4u;
        for (int32_t x = 0; x < tw; ++x) {
            int32_t sx = (int32_t)(((int64_t)x * sw) / tw);
            proven_sys_mem_copy(drow + (size_t)x * 4u, srow + (size_t)sx * 4u, 4u);
        }
    }
    rubraview_free(src);
    return dst;
}

static uint8_t *jxl_direct_room(void *ctx, int32_t width, int32_t height) {
    uint8_t **out = (uint8_t**)ctx;
    if (*out || width <= 0 || height <= 0) return NULL;
    *out = (uint8_t*)rubraview_malloc_product((size_t)width, (size_t)height, 4u);
    return *out;
}

static void target_fit(int32_t fw, int32_t fh, int32_t max_side, int32_t max_gpu_side,
                       int32_t *out_w, int32_t *out_h, bool *out_preview, bool *out_reduced) {
    int32_t gpu = max_gpu_side > 0 ? max_gpu_side : 16384;
    rubraview_fit_within_limits(fw, fh, gpu, PAGE_MAX_PIXELS, out_w, out_h);
    bool preview = false;
    if (max_side > 0 && (fw > max_side || fh > max_side) &&
        (uint64_t)fw * (uint64_t)fh > (uint64_t)max_side * (uint64_t)max_side) {
        double k = (double)max_side / (double)(fw > fh ? fw : fh);
        int32_t pw = (int32_t)((double)fw * k + 0.5);
        int32_t ph = (int32_t)((double)fh * k + 0.5);
        if (pw < 1) pw = 1;
        if (ph < 1) ph = 1;
        if (pw < *out_w || ph < *out_h) {
            *out_w = pw;
            *out_h = ph;
            preview = true;
        }
    }
    *out_preview = preview;
    *out_reduced = (*out_w != fw || *out_h != fh);
}

static bool is_webp_bytes(const uint8_t *d, size_t n) {
    return n >= 12 && proven_sys_mem_cmp(d, "RIFF", 4) == 0 && proven_sys_mem_cmp(d + 8, "WEBP", 4) == 0;
}

void rubraview_pal_image_decoded_free(rubraview_decoded_image_t *img) {
    if (!img) return;
    rubraview_free(img->bgra);
    proven_sys_mem_set(img, 0, sizeof(*img));
}

rubraview_decoded_image_t rubraview_pal_image_decode_bgra(proven_u8str_view_t path,
                                                          proven_mem_view_t data_view,
                                                          bool apply_exif_orientation,
                                                          int32_t max_side,
                                                          int32_t max_gpu_side) {
    rubraview_decoded_image_t out = { .exif_orientation = 1 };
    uint8_t *owned = NULL;
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;

    if (path.size > 0) {
        owned = file_read_timed(path, &size, &out.io_ms, &out.io_bytes);
        if (!owned || size == 0 || size > UINT32_MAX) {
            rubraview_free(owned);
            return out;
        }
        data = owned;
    } else if (!data || size == 0 || size > UINT32_MAX) {
        return out;
    }

    proven_mem_view_t mv = rubraview_mem_view(data, size);

    /* Fast path 1: direct libwebp SSE2 PBGRA32 (non-animated, no ICCP when colour-managed). */
    if (is_webp_bytes(data, size)) {
        uint8_t *px = NULL;
        int32_t w = 0, h = 0, fw = 0, fh = 0;
        bool anim = false;
        if (rubraview_webp_decode_pbgra(data, size, max_side, g_color_management != 0,
                                        &px, &w, &h, &fw, &fh, &anim)) {
            int32_t tw = w, th = h;
            if (max_gpu_side > 0 && (tw > max_gpu_side || th > max_gpu_side)) {
                bool prev = false, red = false;
                target_fit(w, h, 0, max_gpu_side, &tw, &th, &prev, &red);
                if (red) px = bgra_downsample_nearest(px, w, h, tw, th);
            }
            out.bgra = px;
            out.width = tw;
            out.height = th;
            out.full_width = fw;
            out.full_height = fh;
            out.frame_count = 1u;
            out.animated = false;
            out.preview = (max_side > 0 && (fw > max_side || fh > max_side) && (tw < fw || th < fh));
            out.reduced = (tw != fw || th != fh);
            out.ok = (px != NULL);
            rubraview_free(owned);
            return out;
        }
        if (anim) {
            out.animated = true;
            out.frame_count = 2u;
        }
    }

    /* Fast path 2: direct AVIF -> premultiplied BGRA32 (no TIFF round-trip). */
    if (rubraview_avif_is(mv) && avif_own_first()) {
        int32_t aw = 0, ah = 0;
        size_t frames = 0;
        rubraview_avif_t *avif = rubraview_avif_open(mv, AVIF_MAX_SIDE, &aw, &ah, &frames);
        if (avif && aw > 0 && ah > 0) {
            int32_t ori = rubraview_avif_orientation(avif);
            uint8_t *px = (uint8_t*)rubraview_malloc_product((size_t)aw, (size_t)ah, 4u);
            bool ok = px && rubraview_avif_frame(avif, 0, px, (size_t)aw * 4u, true, NULL);
            rubraview_avif_close(avif);
            if (ok) {
                int32_t fw = aw, fh = ah;
                if (apply_exif_orientation && ori > 1) {
                    px = bgra_apply_orientation(px, aw, ah, ori, &fw, &fh);
                }
                int32_t tw = fw, th = fh;
                bool preview = false, reduced = false;
                target_fit(fw, fh, max_side, max_gpu_side, &tw, &th, &preview, &reduced);
                if (reduced) px = bgra_downsample_nearest(px, fw, fh, tw, th);
                out.bgra = px;
                out.width = tw;
                out.height = th;
                out.full_width = fw;
                out.full_height = fh;
                out.exif_orientation = ori;
                out.frame_count = frames > 0 ? (uint32_t)frames : 1u;
                out.animated = frames > 1u;
                out.preview = preview;
                out.reduced = reduced;
                out.ok = true;
                rubraview_free(owned);
                return out;
            }
            rubraview_free(px);
        } else if (avif) {
            rubraview_avif_close(avif);
        }
    }

    /* Fast path 3: direct QOI -> premultiplied BGRA32 (no TIFF round-trip). */
    {
        int32_t qw = 0, qh = 0;
        if (rubraview_qoi_info(mv, &qw, &qh) && qw > 0 && qh > 0 && qw <= AVIF_MAX_SIDE && qh <= AVIF_MAX_SIDE) {
            uint8_t *px = (uint8_t*)rubraview_malloc_product((size_t)qw, (size_t)qh, 4u);
            if (px && rubraview_qoi_decode(mv, px, (size_t)qw * 4u)) {
                rgba_to_pbgra_inplace(px, (size_t)qw * (size_t)qh);
                int32_t tw = qw, th = qh;
                bool preview = false, reduced = false;
                target_fit(qw, qh, max_side, max_gpu_side, &tw, &th, &preview, &reduced);
                if (reduced) px = bgra_downsample_nearest(px, qw, qh, tw, th);
                out.bgra = px;
                out.width = tw;
                out.height = th;
                out.full_width = qw;
                out.full_height = qh;
                out.frame_count = 1u;
                out.preview = preview;
                out.reduced = reduced;
                out.ok = true;
                rubraview_free(owned);
                return out;
            }
            rubraview_free(px);
        }
    }

    /* Optimized WIC path (JPEG, PNG, BMP, TIFF, GIF, ICO, HEIF, ICC-WebP, animated WebP first frame). */
    IWICImagingFactory *factory = wic_factory();
    IWICStream *stream = NULL;
    IWICBitmapDecoder *decoder = NULL;
    if (factory && SUCCEEDED(IWICImagingFactory_CreateStream(factory, &stream)) && stream &&
        SUCCEEDED(IWICStream_InitializeFromMemory(stream, (BYTE*)(uintptr_t)data, (DWORD)size))) {
        if (FAILED(IWICImagingFactory_CreateDecoderFromStream(factory, (IStream*)stream, NULL,
                                                              WICDecodeMetadataCacheOnDemand, &decoder)) || !decoder) {
            decoder = NULL;
        }
    }
    if (!decoder && factory) {
        if (stream) { IWICStream_Release(stream); stream = NULL; }
        /* Fallback: direct JXL without TIFF round-trip */
        if (rubraview_image_is_jxl(mv)) {
            uint8_t *px = NULL;
            int32_t jw = 0, jh = 0;
            if (rubraview_pal_ffmpeg_jxl_decode(mv, AVIF_MAX_SIDE, jxl_direct_room, &px, &jw, &jh) && px && jw > 0 && jh > 0) {
                rgba_to_pbgra_inplace(px, (size_t)jw * (size_t)jh);
                bool anim = rubraview_image_is_animated(mv);
                int32_t tw = jw, th = jh;
                bool preview = false, reduced = false;
                target_fit(jw, jh, max_side, max_gpu_side, &tw, &th, &preview, &reduced);
                if (reduced) px = bgra_downsample_nearest(px, jw, jh, tw, th);
                out.bgra = px;
                out.width = tw;
                out.height = th;
                out.full_width = jw;
                out.full_height = jh;
                out.frame_count = anim ? 2u : 1u;
                out.animated = anim;
                out.preview = preview;
                out.reduced = reduced;
                out.ok = true;
                rubraview_free(owned);
                return out;
            }
            rubraview_free(px);
        }
        /* BigTIFF / AVIF fallback */
        decoder = rubraview_avif_is(mv) ? decoder_from_avif(factory, mv) : decoder_from_other(factory, mv);
    }

    if (!decoder || !factory) {
        if (decoder) IWICBitmapDecoder_Release(decoder);
        if (stream) IWICStream_Release(stream);
        rubraview_free(owned);
        return out;
    }

    UINT count = 0;
    if (SUCCEEDED(IWICBitmapDecoder_GetFrameCount(decoder, &count))) {
        out.frame_count = (uint32_t)count;
    }
    if (out.frame_count > 1u) {
        GUID container = {0};
        static const GUID WEBP_GUID = { 0xe094b0e2, 0x67f2, 0x45b3, { 0xb0, 0xea, 0x11, 0x53, 0x37, 0xca, 0x7c, 0xf3 } };
        if (SUCCEEDED(IWICBitmapDecoder_GetContainerFormat(decoder, &container)) &&
            (IsEqualGUID(&container, &GUID_ContainerFormatGif) || IsEqualGUID(&container, &WEBP_GUID))) {
            out.animated = true;
        }
    } else if (rubraview_apng_is_png(mv) && rubraview_image_is_animated(mv)) {
        out.animated = true;
        if (out.frame_count < 2u) out.frame_count = 2u;
    }

    IWICBitmapFrameDecode *frame = NULL;
    if (FAILED(IWICBitmapDecoder_GetFrame(decoder, 0, &frame)) || !frame) {
        IWICBitmapDecoder_Release(decoder);
        if (stream) IWICStream_Release(stream);
        rubraview_free(owned);
        return out;
    }

    int32_t ori = read_orientation(frame);
    out.exif_orientation = ori;
    int32_t eff_ori = apply_exif_orientation ? ori : 1;
    bool swaps = (eff_ori >= 5 && eff_ori <= 8);

    UINT nw = 0, nh = 0;
    if (FAILED(IWICBitmapFrameDecode_GetSize(frame, &nw, &nh)) || nw == 0 || nh == 0 ||
        nw > INT32_MAX || nh > INT32_MAX) {
        IWICBitmapFrameDecode_Release(frame);
        IWICBitmapDecoder_Release(decoder);
        if (stream) IWICStream_Release(stream);
        rubraview_free(owned);
        return out;
    }

    int32_t fw = swaps ? (int32_t)nh : (int32_t)nw;
    int32_t fh = swaps ? (int32_t)nw : (int32_t)nh;
    out.full_width = fw;
    out.full_height = fh;

    int32_t tw = fw, th = fh;
    bool preview = false, reduced = false;
    target_fit(fw, fh, max_side, max_gpu_side, &tw, &th, &preview, &reduced);

    /* Scale BEFORE rotating so WIC JPEG uses fast DCT downscaling and caches the small bitmap! */
    IWICBitmapSource *src = (IWICBitmapSource*)frame;
    IWICBitmapScaler *scaler = NULL;
    if (reduced) {
        UINT snw = swaps ? (UINT)th : (UINT)tw;
        UINT snh = swaps ? (UINT)tw : (UINT)th;
        if (snw < 1) snw = 1;
        if (snh < 1) snh = 1;
        WICBitmapInterpolationMode imode = preview ? WICBitmapInterpolationModeLinear : WICBitmapInterpolationModeFant;
        if (SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(factory, &scaler)) && scaler &&
            SUCCEEDED(IWICBitmapScaler_Initialize(scaler, (IWICBitmapSource*)frame, snw, snh, imode))) {
            src = (IWICBitmapSource*)scaler;
        } else {
            if (scaler) { IWICBitmapScaler_Release(scaler); scaler = NULL; }
            reduced = false;
            preview = false;
            tw = fw;
            th = fh;
        }
    }

    IWICBitmap *cached = NULL;
    IWICBitmapFlipRotator *rotator = NULL;
    if (eff_ori != 1) {
        if (SUCCEEDED(IWICImagingFactory_CreateBitmapFromSource(factory, src, WICBitmapCacheOnLoad, &cached)) && cached &&
            SUCCEEDED(IWICImagingFactory_CreateBitmapFlipRotator(factory, &rotator)) && rotator &&
            SUCCEEDED(IWICBitmapFlipRotator_Initialize(rotator, (IWICBitmapSource*)cached, exif_to_transform(eff_ori)))) {
            src = (IWICBitmapSource*)rotator;
        } else {
            if (rotator) { IWICBitmapFlipRotator_Release(rotator); rotator = NULL; }
            if (cached) { IWICBitmap_Release(cached); cached = NULL; }
        }
    }

    IWICColorTransform *ct = NULL;
    src = apply_color_management(factory, frame, src, &ct);

    IWICFormatConverter *conv = NULL;
    IWICBitmapSource *feed = src;
    if (!ct) {
        if (SUCCEEDED(IWICImagingFactory_CreateFormatConverter(factory, &conv)) && conv &&
            SUCCEEDED(IWICFormatConverter_Initialize(conv, src, &GUID_WICPixelFormat32bppPBGRA,
                                                     WICBitmapDitherTypeNone, NULL, 0.0,
                                                     WICBitmapPaletteTypeMedianCut))) {
            feed = (IWICBitmapSource*)conv;
        } else {
            if (conv) { IWICFormatConverter_Release(conv); conv = NULL; }
            feed = NULL;
        }
    }

    if (feed) {
        UINT out_w = 0, out_h = 0;
        if (SUCCEEDED(IWICBitmapSource_GetSize(feed, &out_w, &out_h)) && out_w > 0 && out_h > 0 &&
            (uint64_t)out_w * 4u * (uint64_t)out_h <= (uint64_t)UINT_MAX) {
            uint8_t *px = (uint8_t*)rubraview_malloc_product((size_t)out_w, (size_t)out_h, 4u);
            UINT stride = out_w * 4u;
            if (px && SUCCEEDED(IWICBitmapSource_CopyPixels(feed, NULL, stride, stride * out_h, px))) {
                out.bgra = px;
                out.width = (int32_t)out_w;
                out.height = (int32_t)out_h;
                out.reduced = reduced || ((int32_t)out_w != fw || (int32_t)out_h != fh);
                out.preview = preview;
                out.ok = true;
            } else {
                rubraview_free(px);
            }
        }
    }

    if (conv) IWICFormatConverter_Release(conv);
    if (ct) IWICColorTransform_Release(ct);
    if (rotator) IWICBitmapFlipRotator_Release(rotator);
    if (cached) IWICBitmap_Release(cached);
    if (scaler) IWICBitmapScaler_Release(scaler);
    IWICBitmapFrameDecode_Release(frame);
    IWICBitmapDecoder_Release(decoder);
    if (stream) IWICStream_Release(stream);
    rubraview_free(owned);
    return out;
}

/* ---- reading pixels back, and writing them out (§3.10, §3.13) ---- */

/* The viewing path never brings pixels to the CPU (§4.1.1). The editing
   workbench has to: its commit layer runs the core engine on a real
   buffer, not on a GPU texture. */
static rubraview_pixbuf_t read_pixels_within(proven_arena_t *arena, proven_u8str_view_t path,
                                             proven_mem_view_t data_view,
                                             bool apply_exif_orientation, int32_t max_w, int32_t max_h) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    rubraview_pixbuf_t empty = {0};
    IWICImagingFactory *factory = wic_factory();
    if (!factory || !arena) return empty;

    IWICStream *stream = NULL;
    IWICBitmapDecoder *decoder = decoder_for_source(path, rubraview_mem_view(data, size), &stream);
    if (!decoder) { if (stream) IWICStream_Release(stream); return empty; }

    IWICBitmapFrameDecode *frame = NULL;
    if (FAILED(IWICBitmapDecoder_GetFrame(decoder, 0, &frame)) || !frame) {
        IWICBitmapDecoder_Release(decoder);
        if (stream) IWICStream_Release(stream);
        return empty;
    }

    IWICBitmap *cached = NULL;
    IWICBitmapFlipRotator *rotator = NULL;
    int32_t orientation = read_orientation(frame);
    IWICBitmapSource *source = upright_source(factory, frame, apply_exif_orientation ? orientation : 1,
                                              &cached, &rotator);

    /* The core engine works in RGBA8, so the conversion happens here
       rather than being a special case inside every filter. */
    IWICFormatConverter *converter = NULL;
    rubraview_pixbuf_t out = empty;
    if (SUCCEEDED(IWICImagingFactory_CreateFormatConverter(factory, &converter)) && converter &&
        SUCCEEDED(IWICFormatConverter_Initialize(converter, source, &GUID_WICPixelFormat32bppRGBA,
                                                 WICBitmapDitherTypeNone, NULL, 0.0,
                                                 WICBitmapPaletteTypeMedianCut))) {
        UINT w = 0, h = 0;
        IWICBitmapSource *feed = (IWICBitmapSource*)converter;
        IWICBitmapScaler *scaler = NULL;
        IWICFormatConverter *scaled = NULL;
        if (SUCCEEDED(IWICFormatConverter_GetSize(converter, &w, &h)) && w > 0 && h > 0 &&
            w <= INT32_MAX && h <= INT32_MAX && max_w > 0 && max_h > 0 &&
            (w > (UINT)max_w || h > (UINT)max_h)) {
            /* Asked for no more than a box: WIC's scaler reads the source
               a band at a time, so the full size is never held. */
            double k = (double)max_w / (double)w;
            if ((double)max_h / (double)h < k) k = (double)max_h / (double)h;
            UINT sw = (UINT)((double)w * k), sh = (UINT)((double)h * k);
            if (sw < 1) sw = 1;
            if (sh < 1) sh = 1;
            /* Scaler on the source, RGBA after it: a scaler picks its
               own output format (BGRA here), which would swap red and
               blue if it came last. */
            if (SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(factory, &scaler)) && scaler &&
                SUCCEEDED(IWICBitmapScaler_Initialize(scaler, source, sw, sh, WICBitmapInterpolationModeFant)) &&
                SUCCEEDED(IWICImagingFactory_CreateFormatConverter(factory, &scaled)) && scaled &&
                SUCCEEDED(IWICFormatConverter_Initialize(scaled, (IWICBitmapSource*)scaler,
                                                         &GUID_WICPixelFormat32bppRGBA,
                                                         WICBitmapDitherTypeNone, NULL, 0.0,
                                                         WICBitmapPaletteTypeMedianCut))) {
                feed = (IWICBitmapSource*)scaled;
                w = sw;
                h = sh;
            } else {
                w = h = 0;
            }
        }
        /* CopyPixels takes the buffer's size as a UINT. */
        if (w > 0 && h > 0 && w <= INT32_MAX && h <= INT32_MAX &&
            (uint64_t)w * 4u * (uint64_t)h <= (uint64_t)UINT_MAX) {
            rubraview_pixbuf_t pb = rubraview_pixbuf_create(arena, (int32_t)w, (int32_t)h,
                                                            RUBRAVIEW_PIXFMT_RGBA8);
            if (rubraview_pixbuf_is_valid(&pb)) {
                UINT stride = (UINT)pb.stride;
                UINT buffer_size = stride * h;
                if (SUCCEEDED(IWICBitmapSource_CopyPixels(feed, NULL, stride, buffer_size, pb.pixels))) {
                    out = pb;
                }
            }
        }
        if (scaled) IWICFormatConverter_Release(scaled);
        if (scaler) IWICBitmapScaler_Release(scaler);
    }

    if (converter) IWICFormatConverter_Release(converter);
    if (rotator) IWICBitmapFlipRotator_Release(rotator);
    if (cached) IWICBitmap_Release(cached);
    IWICBitmapFrameDecode_Release(frame);
    IWICBitmapDecoder_Release(decoder);
    if (stream) IWICStream_Release(stream);
    return out;
}

static const char *container_name(const GUID *g) {
    static const struct { const GUID *guid; const char *name; } NAMES[] = {
        { &GUID_ContainerFormatJpeg, "JPEG" }, { &GUID_ContainerFormatPng, "PNG" },
        { &GUID_ContainerFormatGif, "GIF" }, { &GUID_ContainerFormatBmp, "BMP" },
        { &GUID_ContainerFormatTiff, "TIFF" }, { &GUID_ContainerFormatIco, "ICO" },
        { &GUID_ContainerFormatWmp, "JPEG XR" }, { &GUID_ContainerFormatDds, "DDS" },
    };
    for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); ++i) {
        if (IsEqualGUID(g, NAMES[i].guid)) return NAMES[i].name;
    }
    /* WebP, HEIF and AVIF come from codecs that ship apart from Windows'
       own; their GUIDs are not in every SDK's headers. */
    static const GUID webp = { 0xe094b0e2, 0x67f2, 0x45b3, { 0xb0, 0xea, 0x11, 0x53, 0x37, 0xca, 0x7c, 0xf3 } };
    static const GUID heif = { 0xe1e62521, 0x6787, 0x405b, { 0xa3, 0x39, 0x50, 0x07, 0x15, 0xb5, 0x76, 0x3f } };
    static const GUID avif = { 0x1ee4c3f2, 0x5b9e, 0x4d7a, { 0x8e, 0x9e, 0x47, 0xd8, 0x9a, 0x9f, 0x4f, 0x3a } };
    if (IsEqualGUID(g, &webp)) return "WebP";
    if (IsEqualGUID(g, &heif)) return "HEIF";
    if (IsEqualGUID(g, &avif)) return "AVIF";
    return "an image";
}

/* D-117: a colour context is not always a profile. A codec may hand over
   only the name of a colour space (the WebP codec does, for a file with
   no profile in it), and that is not "embedded". */
static bool frame_has_profile(IWICImagingFactory *factory, IWICBitmapFrameDecode *frame, UINT count) {
    enum { MOST = 4 };
    if (count == 0) return false;
    if (count > MOST) count = MOST;
    IWICColorContext *contexts[MOST] = {0};
    for (UINT i = 0; i < count; ++i) {
        if (FAILED(IWICImagingFactory_CreateColorContext(factory, &contexts[i])) || !contexts[i]) count = i;
    }
    bool found = false;
    UINT got = 0;
    if (count > 0 && SUCCEEDED(IWICBitmapFrameDecode_GetColorContexts(frame, count, contexts, &got))) {
        for (UINT i = 0; i < count && i < got; ++i) {
            WICColorContextType type = WICColorContextUninitialized;
            UINT bytes = 0;
            if (SUCCEEDED(IWICColorContext_GetType(contexts[i], &type)) && type == WICColorContextProfile &&
                SUCCEEDED(IWICColorContext_GetProfileBytes(contexts[i], 0, NULL, &bytes)) && bytes > 0) found = true;
        }
    }
    for (UINT i = 0; i < MOST; ++i) if (contexts[i]) IWICColorContext_Release(contexts[i]);
    return found;
}

bool rubraview_pal_image_describe(proven_u8str_view_t path, proven_mem_view_t data_view, rubraview_image_desc_t *out) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    if (!out) return false;
    proven_sys_mem_set(out, 0, sizeof(*out));
    IWICImagingFactory *factory = wic_factory();
    IWICStream *stream = NULL;
    IWICBitmapDecoder *decoder = factory ? decoder_for_source(path, rubraview_mem_view(data, size), &stream) : NULL;
    if (!decoder) { if (stream) IWICStream_Release(stream); return false; }

    GUID container = {0};
    if (SUCCEEDED(IWICBitmapDecoder_GetContainerFormat(decoder, &container))) {
        rubraview_fmt(out->format, sizeof(out->format), "{}", PROVEN_ARG(container_name(&container)));
    }
    UINT frames = 0;
    (void)IWICBitmapDecoder_GetFrameCount(decoder, &frames);
    out->frames = frames;

    IWICBitmapFrameDecode *frame = NULL;
    bool ok = SUCCEEDED(IWICBitmapDecoder_GetFrame(decoder, 0, &frame)) && frame;
    if (ok) {
        UINT w = 0, h = 0;
        if (SUCCEEDED(IWICBitmapFrameDecode_GetSize(frame, &w, &h))) { out->width = (int32_t)w; out->height = (int32_t)h; }
        (void)IWICBitmapFrameDecode_GetResolution(frame, &out->dpi_x, &out->dpi_y);
        UINT profiles = 0;
        if (SUCCEEDED(IWICBitmapFrameDecode_GetColorContexts(frame, 0, NULL, &profiles))) out->color_profile = frame_has_profile(factory, frame, profiles);
        WICPixelFormatGUID format;
        IWICComponentInfo *component = NULL;
        IWICPixelFormatInfo *info = NULL;
        if (SUCCEEDED(IWICBitmapFrameDecode_GetPixelFormat(frame, &format)) &&
            SUCCEEDED(IWICImagingFactory_CreateComponentInfo(factory, &format, &component)) && component &&
            SUCCEEDED(IWICComponentInfo_QueryInterface(component, &IID_IWICPixelFormatInfo, (void**)&info)) && info) {
            UINT bpp = 0, channels = 0;
            (void)IWICPixelFormatInfo_GetBitsPerPixel(info, &bpp);
            (void)IWICPixelFormatInfo_GetChannelCount(info, &channels);
            out->bits_per_pixel = bpp;
            out->channels = channels;
            const char *kind = channels == 1 ? "grey" : channels == 2 ? "grey with transparency"
                             : channels == 4 ? "colour with transparency" : "colour";
            /* D-117: a palette picture has one channel too (a GIF read "8-bit grey"). */
            bool indexed = IsEqualGUID(&format, &GUID_WICPixelFormat8bppIndexed) || IsEqualGUID(&format, &GUID_WICPixelFormat4bppIndexed) ||
                           IsEqualGUID(&format, &GUID_WICPixelFormat2bppIndexed) || IsEqualGUID(&format, &GUID_WICPixelFormat1bppIndexed);
            if (bpp > 0 && (indexed || (bpp <= 8 && channels != 1))) rubraview_fmt(out->pixels, sizeof(out->pixels), "{}-bit indexed colour", PROVEN_ARG((unsigned)bpp));
            else if (bpp > 0) rubraview_fmt(out->pixels, sizeof(out->pixels), "{}-bit {}", PROVEN_ARG((unsigned)bpp), PROVEN_ARG(kind));
        }
        if (info) IWICPixelFormatInfo_Release(info);
        if (component) IWICComponentInfo_Release(component);
        IWICBitmapFrameDecode_Release(frame);
    }
    IWICBitmapDecoder_Release(decoder);
    if (stream) IWICStream_Release(stream);
    return ok;
}

bool rubraview_pal_image_size(proven_u8str_view_t path, int32_t *out_width, int32_t *out_height) {
    if (!out_width || !out_height) return false;
    IWICBitmapDecoder *decoder = decoder_for_path(path);
    if (!decoder) return false;
    IWICBitmapFrameDecode *frame = NULL;
    UINT w = 0, h = 0;
    bool ok = SUCCEEDED(IWICBitmapDecoder_GetFrame(decoder, 0, &frame)) && frame &&
              SUCCEEDED(IWICBitmapFrameDecode_GetSize(frame, &w, &h)) &&
              w > 0 && h > 0 && w <= INT32_MAX && h <= INT32_MAX;
    if (frame) IWICBitmapFrameDecode_Release(frame);
    IWICBitmapDecoder_Release(decoder);
    if (ok) { *out_width = (int32_t)w; *out_height = (int32_t)h; }
    return ok;
}

rubraview_pixbuf_t rubraview_pal_image_read_pixels(proven_arena_t *arena,
                                                   proven_u8str_view_t path,
                                                   proven_mem_view_t data_view,
                                                   bool apply_exif_orientation) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    return read_pixels_within(arena, path, rubraview_mem_view(data, size), apply_exif_orientation, 0, 0);
}

rubraview_pixbuf_t rubraview_pal_image_read_pixels_within(proven_arena_t *arena,
                                                          proven_u8str_view_t path,
                                                          proven_mem_view_t data_view,
                                                          bool apply_exif_orientation,
                                                          int32_t max_width, int32_t max_height) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    return read_pixels_within(arena, path, rubraview_mem_view(data, size), apply_exif_orientation, max_width, max_height);
}

bool rubraview_wic_region_pbgra(IWICImagingFactory *factory, proven_mem_view_t data_view,
                                bool apply_exif_orientation,
                                int32_t x, int32_t y, int32_t w, int32_t h,
                                int32_t out_w, int32_t out_h, uint8_t *dst, uint32_t stride) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    if (!factory || !data || size == 0 || size > UINT32_MAX || !dst || x < 0 || y < 0 ||
        w <= 0 || h <= 0 || out_w <= 0 || out_h <= 0 ||
        (uint64_t)stride < (uint64_t)out_w * 4u || (uint64_t)stride * (uint64_t)out_h > (uint64_t)UINT_MAX) {
        return false;
    }
    bool ok = false;
    IWICStream *stream = NULL;
    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICBitmapFlipRotator *rotator = NULL;
    IWICColorTransform *color_transform = NULL;
    IWICBitmapClipper *clipper = NULL;
    IWICBitmapScaler *scaler = NULL;
    IWICFormatConverter *converter = NULL;
    uint8_t *piece = NULL;   /* a turned picture's tile, as stored, before it is turned */

    decoder = rubraview_wic_decoder_for_bytes(factory, rubraview_mem_view(data, size), &stream);
    if (!decoder || FAILED(IWICBitmapDecoder_GetFrame(decoder, 0, &frame)) || !frame) goto done;

    IWICBitmapSource *source = (IWICBitmapSource*)frame;
    int32_t orientation = apply_exif_orientation ? read_orientation(frame) : 1;
    if (orientation < 1 || orientation > 8) orientation = 1;
    source = apply_color_management(factory, frame, source, &color_transform);

    /* A turned picture (owner, 2026-09-28: a minute to sharpen a 160 MP
       EXIF-6 JPEG through a rotator over the whole picture): the tile's
       rectangle is read from the picture as stored, at the turned size,
       and only that small piece is turned — by WIC's own flip-rotator, so
       it turns exactly as the page does. */
    UINT stored_w = 0, stored_h = 0;
    if (FAILED(IWICBitmapSource_GetSize(source, &stored_w, &stored_h)) ||
        stored_w > INT32_MAX || stored_h > INT32_MAX) goto done;
    int32_t upright_w = 0, upright_h = 0;
    rubraview_exif_upright_size(orientation, (int32_t)stored_w, (int32_t)stored_h, &upright_w, &upright_h);
    if ((int64_t)x + w > upright_w || (int64_t)y + h > upright_h) goto done;
    bool turned = orientation >= 5;
    int32_t read_w = turned ? out_h : out_w, read_h = turned ? out_w : out_h;
    int32_t rx = x, ry = y, rw = w, rh = h;
    rubraview_exif_rect_to_stored(orientation, (int32_t)stored_w, (int32_t)stored_h, x, y, w, h, &rx, &ry, &rw, &rh);
    uint32_t piece_stride = (uint32_t)read_w * 4u;
    if (orientation != 1) {
        piece = (uint8_t*)rubraview_malloc_product((size_t)piece_stride, (size_t)read_h, 1);
        if (!piece) goto done;
    }
    x = rx; y = ry; w = rw; h = rh;
    WICRect rect = { .X = x, .Y = y, .Width = w, .Height = h };
    if (FAILED(IWICImagingFactory_CreateBitmapClipper(factory, &clipper)) || !clipper ||
        FAILED(IWICBitmapClipper_Initialize(clipper, source, &rect))) {
        goto done;
    }
    source = (IWICBitmapSource*)clipper;
    if (read_w != w || read_h != h) {
        if (FAILED(IWICImagingFactory_CreateBitmapScaler(factory, &scaler)) || !scaler ||
            FAILED(IWICBitmapScaler_Initialize(scaler, source, (UINT)read_w, (UINT)read_h,
                                               WICBitmapInterpolationModeFant))) {
            goto done;
        }
        source = (IWICBitmapSource*)scaler;
    }
    if (FAILED(IWICImagingFactory_CreateFormatConverter(factory, &converter)) || !converter ||
        FAILED(IWICFormatConverter_Initialize(converter, source, &GUID_WICPixelFormat32bppPBGRA,
                                              WICBitmapDitherTypeNone, NULL, 0.0,
                                              WICBitmapPaletteTypeMedianCut))) {
        goto done;
    }
    if (!piece) {
        ok = SUCCEEDED(IWICFormatConverter_CopyPixels(converter, NULL, stride, stride * (UINT)out_h, dst));
    } else if (SUCCEEDED(IWICFormatConverter_CopyPixels(converter, NULL, piece_stride, piece_stride * (UINT)read_h, piece))) {
        IWICBitmap *small = NULL;
        if (SUCCEEDED(IWICImagingFactory_CreateBitmapFromMemory(factory, (UINT)read_w, (UINT)read_h,
                                                                &GUID_WICPixelFormat32bppPBGRA, piece_stride,
                                                                piece_stride * (UINT)read_h, piece, &small)) && small &&
            SUCCEEDED(IWICImagingFactory_CreateBitmapFlipRotator(factory, &rotator)) && rotator &&
            SUCCEEDED(IWICBitmapFlipRotator_Initialize(rotator, (IWICBitmapSource*)small, exif_to_transform(orientation)))) {
            ok = SUCCEEDED(IWICBitmapFlipRotator_CopyPixels(rotator, NULL, stride, stride * (UINT)out_h, dst));
        }
        if (small) IWICBitmap_Release(small);
    }

done:
    rubraview_free(piece);
    if (converter) IWICFormatConverter_Release(converter);
    if (scaler) IWICBitmapScaler_Release(scaler);
    if (clipper) IWICBitmapClipper_Release(clipper);
    if (color_transform) IWICColorTransform_Release(color_transform);
    if (rotator) IWICBitmapFlipRotator_Release(rotator);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (decoder) IWICBitmapDecoder_Release(decoder);
    if (stream) IWICStream_Release(stream);
    return ok;
}

static const GUID *container_for_format(rubraview_export_format_t format) {
    switch (format) {
        case RUBRAVIEW_EXPORT_JPEG: return &GUID_ContainerFormatJpeg;
        case RUBRAVIEW_EXPORT_PNG:  return &GUID_ContainerFormatPng;
        case RUBRAVIEW_EXPORT_GIF:  return &GUID_ContainerFormatGif;
        case RUBRAVIEW_EXPORT_BMP:  return &GUID_ContainerFormatBmp;
        case RUBRAVIEW_EXPORT_TIFF: return &GUID_ContainerFormatTiff;
        case RUBRAVIEW_EXPORT_ICO:  return &GUID_ContainerFormatIco;
        default: return NULL;
    }
}

/* Opens a file stream for writing, converting the path at the boundary. */
static IWICStream *writable_stream(IWICImagingFactory *factory, proven_u8str_view_t path) {
    if (!factory || path.size == 0) return NULL;

    WCHAR wide[4096];
    if (!rubraview_pal_path_wide(path, wide, 4096)) return NULL;   /* RV-328: Windows' literal form when needed */

    IWICStream *stream = NULL;
    if (FAILED(IWICImagingFactory_CreateStream(factory, &stream)) || !stream) return NULL;
    if (FAILED(IWICStream_InitializeFromFilename(stream, wide, GENERIC_WRITE))) {
        IWICStream_Release(stream);
        return NULL;
    }
    return stream;
}

/* Sets the per-format knobs §3.10 exposes. A property WIC does not know
   is simply not set: an encoder that ignores a quality hint still writes
   a correct file, and refusing to save over it would help nobody. */
static void apply_encoder_options(IPropertyBag2 *bag,
                                  const rubraview_export_options_t *options,
                                  rubraview_export_format_t format) {
    if (!bag || !options) return;

    PROPBAG2 option = {0};
    VARIANT value;

    if (format == RUBRAVIEW_EXPORT_JPEG) {
        option.pstrName = (LPOLESTR)L"ImageQuality";
        VariantInit(&value);
        value.vt = VT_R4;
        value.fltVal = (float)options->jpeg_quality / 100.0f;
        IPropertyBag2_Write(bag, 1, &option, &value);

        /* RV-140: the colour's resolution against the brightness' (WIC numbers them as we do). */
        if (options->jpeg_subsampling != RUBRAVIEW_JPEG_SUBSAMPLING_AUTO && !options->jpeg_grey) {
            option.pstrName = (LPOLESTR)L"JpegYCrCbSubsampling";
            VariantInit(&value);
            value.vt = VT_UI1;
            value.bVal = (BYTE)options->jpeg_subsampling;
            IPropertyBag2_Write(bag, 1, &option, &value);
        }

        /* WIC's encoder writes baseline JPEG only; a progressive one, its
           own tables or restart markers are made from its output afterwards
           (jpeg_rewrite). */
    } else if (format == RUBRAVIEW_EXPORT_PNG) {
        /* WIC's PNG encoder has no compression *level*; what it exposes
           is the filter, and interlacing. Level 0 is taken as "do not
           spend time", which is what the filter choice controls. */
        static const BYTE FILTERS[] = { 0, WICPngFilterNone, WICPngFilterSub, WICPngFilterUp,
                                        WICPngFilterAverage, WICPngFilterPaeth, WICPngFilterAdaptive };
        option.pstrName = (LPOLESTR)L"FilterOption";
        VariantInit(&value);
        value.vt = VT_UI1;
        value.bVal = options->png_filter > RUBRAVIEW_PNG_FILTER_BY_LEVEL && options->png_filter <= RUBRAVIEW_PNG_FILTER_ADAPTIVE
                       ? FILTERS[options->png_filter]
                       : (options->png_compression == 0 ? WICPngFilterNone : WICPngFilterAdaptive);
        IPropertyBag2_Write(bag, 1, &option, &value);
        if (options->png_interlace) {   /* RV-140: Adam7 */
            option.pstrName = (LPOLESTR)L"InterlaceOption";
            VariantInit(&value);
            value.vt = VT_BOOL;
            value.boolVal = VARIANT_TRUE;
            IPropertyBag2_Write(bag, 1, &option, &value);
        }
    } else if (format == RUBRAVIEW_EXPORT_TIFF) {
        option.pstrName = (LPOLESTR)L"CompressionQuality";
        VariantInit(&value);
        value.vt = VT_R4;
        value.fltVal = 1.0f;
        IPropertyBag2_Write(bag, 1, &option, &value);
        if (options->tiff_compression != RUBRAVIEW_TIFF_AUTO) {   /* RV-140 */
            option.pstrName = (LPOLESTR)L"TiffCompressionMethod";
            VariantInit(&value);
            value.vt = VT_UI1;
            value.bVal = options->tiff_compression == RUBRAVIEW_TIFF_NONE ? WICTiffCompressionNone
                       : options->tiff_compression == RUBRAVIEW_TIFF_LZW ? WICTiffCompressionLZW : WICTiffCompressionZIP;
            IPropertyBag2_Write(bag, 1, &option, &value);
        }
    }
}

/* Writes one frame of `pixels`, scaled to `width` x `height` when those
   differ from the buffer's own size (which is how the ICO writer makes
   its mipmaps). */
static bool write_frame(IWICImagingFactory *factory, IWICBitmapEncoder *encoder,
                        const rubraview_pixbuf_t *pixels,
                        const rubraview_export_options_t *options,
                        rubraview_export_format_t format,
                        UINT width, UINT height) {
    IWICBitmapFrameEncode *frame = NULL;
    IPropertyBag2 *bag = NULL;
    if (FAILED(IWICBitmapEncoder_CreateNewFrame(encoder, &frame, &bag)) || !frame) return false;

    apply_encoder_options(bag, options, format);
    if (FAILED(IWICBitmapFrameEncode_Initialize(frame, bag))) {
        if (bag) IPropertyBag2_Release(bag);
        IWICBitmapFrameEncode_Release(frame);
        return false;
    }
    if (bag) IPropertyBag2_Release(bag);

    /* The source is a WIC bitmap over the caller's buffer; nothing is
       copied unless a scale is asked for. */
    IWICBitmap *bitmap = NULL;
    HRESULT hr = IWICImagingFactory_CreateBitmapFromMemory(
        factory, (UINT)pixels->width, (UINT)pixels->height,
        pixels->format == RUBRAVIEW_PIXFMT_BGRA8 ? &GUID_WICPixelFormat32bppBGRA : &GUID_WICPixelFormat32bppRGBA,
        (UINT)pixels->stride,
        (UINT)pixels->stride * (UINT)pixels->height, pixels->pixels, &bitmap);
    if (FAILED(hr) || !bitmap) {
        IWICBitmapFrameEncode_Release(frame);
        return false;
    }

    IWICBitmapSource *source = (IWICBitmapSource*)bitmap;
    IWICBitmapScaler *scaler = NULL;
    if (width != (UINT)pixels->width || height != (UINT)pixels->height) {
        if (SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(factory, &scaler)) && scaler &&
            SUCCEEDED(IWICBitmapScaler_Initialize(scaler, (IWICBitmapSource*)bitmap, width, height,
                                                  WICBitmapInterpolationModeFant))) {
            source = (IWICBitmapSource*)scaler;
        }
    }

    /* WIC picks the nearest pixel format the container supports; asking
       for one it cannot write and then insisting is how encoders fail. */
    WICPixelFormatGUID pixel_format = GUID_WICPixelFormat32bppBGRA;
    /* RV-140: a palette of the size asked for, and the smallest indexed depth that holds it. */
    bool paletted = options && ((format == RUBRAVIEW_EXPORT_PNG && options->png_depth == RUBRAVIEW_PNG_PALETTE8) ||
                                format == RUBRAVIEW_EXPORT_GIF ||
                                (format == RUBRAVIEW_EXPORT_BMP && options->bmp_depth == RUBRAVIEW_BMP_8));
    UINT colours = (UINT)rubraview_export_palette_size(options);
    if (paletted) {
        pixel_format = GUID_WICPixelFormat8bppIndexed;
        if (format == RUBRAVIEW_EXPORT_PNG) {   /* PNG holds 1, 2 and 4 bits too; BMP's and GIF's writers keep to 8 */
            if (colours <= 2) pixel_format = GUID_WICPixelFormat1bppIndexed;
            else if (colours <= 4) pixel_format = GUID_WICPixelFormat2bppIndexed;
            else if (colours <= 16) pixel_format = GUID_WICPixelFormat4bppIndexed;
        }
    } else if (format == RUBRAVIEW_EXPORT_JPEG || format == RUBRAVIEW_EXPORT_PNG) {
        if (options && format == RUBRAVIEW_EXPORT_PNG &&
            (options->png_depth == RUBRAVIEW_PNG_RGB24 || options->png_depth == RUBRAVIEW_PNG_GRAY8)) {
            pixel_format = options->png_depth == RUBRAVIEW_PNG_GRAY8
                             ? GUID_WICPixelFormat8bppGray
                             : GUID_WICPixelFormat24bppBGR;
        } else if (format == RUBRAVIEW_EXPORT_JPEG) {
            /* JPEG has no alpha; RV-140: one channel when grey is asked for */
            pixel_format = options && options->jpeg_grey ? GUID_WICPixelFormat8bppGray : GUID_WICPixelFormat24bppBGR;
        }
    } else if (format == RUBRAVIEW_EXPORT_BMP && options && options->bmp_depth == RUBRAVIEW_BMP_24) {
        pixel_format = GUID_WICPixelFormat24bppBGR;
    } else if (format == RUBRAVIEW_EXPORT_TIFF && options && options->tiff_cmyk) {
        pixel_format = GUID_WICPixelFormat32bppCMYK;   /* 1.17.0: WIC's own conversion, no colour profile */
    }
    IWICBitmapFrameEncode_SetPixelFormat(frame, &pixel_format);
    IWICBitmapFrameEncode_SetSize(frame, width, height);
    if (options && options->dpi > 0.0) IWICBitmapFrameEncode_SetResolution(frame, options->dpi, options->dpi);   /* RV-134 */

    /* The palette made from the picture itself, of that size; the frame told it, and the converter maps to it. */
    IWICPalette *palette = NULL;
    bool indexed = IsEqualGUID(&pixel_format, &GUID_WICPixelFormat8bppIndexed) || IsEqualGUID(&pixel_format, &GUID_WICPixelFormat4bppIndexed) ||
                   IsEqualGUID(&pixel_format, &GUID_WICPixelFormat2bppIndexed) || IsEqualGUID(&pixel_format, &GUID_WICPixelFormat1bppIndexed);
    if (indexed && options && SUCCEEDED(IWICImagingFactory_CreatePalette(factory, &palette)) && palette) {
        bool alpha = format != RUBRAVIEW_EXPORT_BMP;
        if (FAILED(IWICPalette_InitializeFromBitmap(palette, source, colours, alpha ? TRUE : FALSE))) {
            IWICPalette_Release(palette);
            palette = NULL;
        } else {
            IWICBitmapFrameEncode_SetPalette(frame, palette);
        }
    }
    WICBitmapDitherType dither = options && !options->dither && palette ? WICBitmapDitherTypeNone : WICBitmapDitherTypeErrorDiffusion;

    bool ok = false;
    IWICFormatConverter *converter = NULL;
    if (SUCCEEDED(IWICImagingFactory_CreateFormatConverter(factory, &converter)) && converter &&
        SUCCEEDED(IWICFormatConverter_Initialize(converter, source, &pixel_format,
                                                 dither, palette, 0.0,
                                                 palette ? WICBitmapPaletteTypeCustom : WICBitmapPaletteTypeMedianCut))) {
        if (SUCCEEDED(IWICBitmapFrameEncode_WriteSource(frame, (IWICBitmapSource*)converter, NULL)) &&
            SUCCEEDED(IWICBitmapFrameEncode_Commit(frame))) {
            ok = true;
        }
    }

    if (converter) IWICFormatConverter_Release(converter);
    if (palette) IWICPalette_Release(palette);
    if (scaler) IWICBitmapScaler_Release(scaler);
    IWICBitmap_Release(bitmap);
    IWICBitmapFrameEncode_Release(frame);
    return ok;
}

static bool save_frames(proven_u8str_view_t path, const rubraview_pixbuf_t *pixels,
                        const rubraview_export_options_t *options,
                        rubraview_export_format_t format,
                        const int32_t *sizes, size_t size_count) {
    IWICImagingFactory *factory = wic_factory();
    if (!factory || !rubraview_pixbuf_is_valid(pixels)) return false;

    const GUID *container = container_for_format(format);
    if (!container) return false;

    IWICStream *stream = writable_stream(factory, path);
    if (!stream) return false;

    IWICBitmapEncoder *encoder = NULL;
    if (FAILED(IWICImagingFactory_CreateEncoder(factory, container, NULL, &encoder)) || !encoder) {
        IWICStream_Release(stream);
        return false;
    }
    if (FAILED(IWICBitmapEncoder_Initialize(encoder, (IStream*)stream, WICBitmapEncoderNoCache))) {
        IWICBitmapEncoder_Release(encoder);
        IWICStream_Release(stream);
        return false;
    }

    bool ok = true;
    if (sizes && size_count > 0) {
        for (size_t i = 0; i < size_count && ok; ++i) {
            if (sizes[i] <= 0) continue;
            ok = write_frame(factory, encoder, pixels, options, format,
                             (UINT)sizes[i], (UINT)sizes[i]);
        }
    } else {
        ok = write_frame(factory, encoder, pixels, options, format,
                         (UINT)pixels->width, (UINT)pixels->height);
    }

    if (ok) ok = SUCCEEDED(IWICBitmapEncoder_Commit(encoder));

    IWICBitmapEncoder_Release(encoder);
    IWICStream_Release(stream);
    return ok;
}

/* RV-108: the JPEG just written, rewritten as a progressive one — its
   coefficients as they are (RV-140: and with its own tables, restart
   markers). A file that cannot be read back or rewritten is left as the
   baseline JPEG it is. */
static void jpeg_rewrite(proven_u8str_view_t path, const rubraview_export_options_t *options) {
    rubraview_fs_entry_t entry;
    size_t room = 64u * 1024u * 1024u;
    void *memory = rubraview_alloc(room);
    if (!memory) return;
    proven_arena_t arena = proven_arena_create((proven_mem_mut_t){ .ptr = (proven_byte_t*)memory, .size = room });
    if (rubraview_pal_fs_stat(&arena, path, &entry) && entry.size_bytes > 0 && entry.size_bytes < room / 4u) {
        proven_u8str_view_t bytes = rubraview_pal_fs_read_file(&arena, path, (size_t)entry.size_bytes);
        if (bytes.size > 0) {
            rubraview_jpegtran_result_t made = rubraview_jpegtran_rewrite(&arena, rubraview_mem_view((const uint8_t*)bytes.ptr, bytes.size),
                                                                          options->jpeg_progressive, options->jpeg_optimise,
                                                                          options->jpeg_restart_rows, true);
            if (made.err == RUBRAVIEW_JPEGTRAN_OK && made.data.size > 0) (void)rubraview_pal_fs_write_file(path, made.data);
        }
    }
    rubraview_free(memory);
}

/* RV-109: Windows has no WebP encoder; the vendored libwebp writes it. */
static rubraview_webp_options_t webp_options_from(const rubraview_export_options_t *options) {
    return (rubraview_webp_options_t){
        .lossless = options->webp_lossless,
        .quality = options->webp_quality,
        .effort = options->webp_effort,
        .near_lossless = options->webp_near_lossless,   /* RV-140 */
        .alpha_quality = options->webp_alpha_quality,
        .sharp_yuv = options->webp_sharp_yuv,
        .preset = options->webp_preset,   /* 1.17.0 */
        .target_bytes = options->target_kb > 0 && options->target_kb < 2000000 ? options->target_kb * 1024 : 0,
    };
}

static bool webp_bytes_to_file(proven_u8str_view_t path, proven_mem_mut_t bytes_view) {
    uint8_t *bytes = (uint8_t *)bytes_view.ptr;
    size_t len = (size_t)bytes_view.size;
    bool written = rubraview_pal_fs_write_file(path, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)bytes, .size = len });
    rubraview_webp_free(bytes);
    return written;
}

static bool save_webp(proven_u8str_view_t path, const rubraview_pixbuf_t *pixels, const rubraview_export_options_t *options) {
    if (!rubraview_pixbuf_is_valid(pixels)) return false;
    if (pixels->format != RUBRAVIEW_PIXFMT_BGRA8 && pixels->format != RUBRAVIEW_PIXFMT_RGBA8) return false;
    rubraview_webp_options_t webp = webp_options_from(options);
    webp.rgba = pixels->format == RUBRAVIEW_PIXFMT_RGBA8;
    uint8_t *bytes = NULL;
    size_t len = 0;
    if (!rubraview_webp_write(pixels->pixels, pixels->width, pixels->height, pixels->stride, &webp, &bytes, &len)) return false;
    return webp_bytes_to_file(path, rubraview_mem_mut(bytes, len));
}

static bool anim_webp_read(void *ctx, size_t index, uint8_t *dst, size_t stride) {
    rubraview_anim_reader_t *reader = (rubraview_anim_reader_t*)ctx;
    return rubraview_pal_anim_read(reader, index, dst, stride, reader->frames[index].height);
}

static _Thread_local const char *g_save_why;   /* RV-139: why the last save on this thread failed */
static rubraview_ffmpeg_still_t ffmpeg_how(const rubraview_export_options_t *options, bool avif);

/* RV-139 (D-185): an animation's pictures as FFmpeg asks for them, made straight (the canvas multiplies alpha in). */
typedef struct anim_ffmpeg {
    rubraview_frame_canvas_t canvas;
    rubraview_anim_reader_t *reader;
    const rubraview_frame_t *frames;
    size_t bytes;
} anim_ffmpeg_t;

static bool anim_ffmpeg_picture(void *context, size_t index, uint8_t *bgra, double *seconds) {
    anim_ffmpeg_t *a = (anim_ffmpeg_t*)context;
    if (!rubraview_frame_canvas_show(&a->canvas, index, anim_webp_read, a->reader)) return false;
    const uint8_t *in = a->canvas.pixels;
    for (size_t k = 0; k < a->bytes; k += 4) {
        unsigned al = in[k + 3];
        for (int c = 0; c < 3; ++c) {
            unsigned v = al == 0 ? 0u : (in[k + c] * 255u + al / 2u) / al;
            bgra[k + c] = (uint8_t)(v > 255u ? 255u : v);
        }
        bgra[k + 3] = (uint8_t)al;
    }
    *seconds = a->frames[index].delay_seconds;
    return true;
}

static _Thread_local const char *g_anim_why;

int rubraview_pal_image_save_animation_ffmpeg(proven_u8str_view_t out_path, proven_u8str_view_t source_path, proven_mem_view_t data_view,
                                              const rubraview_export_options_t *options, bool avif) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    g_save_why = NULL;
    if (!options) return -1;
    const rubraview_frame_t *frames = NULL;
    size_t count = 0;
    int32_t width = 0, height = 0;
    rubraview_anim_reader_t *reader = rubraview_pal_anim_open(source_path, rubraview_mem_view(data, size), &frames, &count, &width, &height);
    if (!reader) return 0;
    if (count <= 1 || width <= 0 || height <= 0) { rubraview_pal_anim_close(reader); return 0; }
    /* JPEG XL that moves needs libjxl_anim: without it the first picture is written, as a still one */
    if (!avif && !(rubraview_pal_ffmpeg_image_encoders(rubraview_mem_mut(NULL, 0)) & RUBRAVIEW_FFMPEG_WRITES_JXL_ANIM)) { rubraview_pal_anim_close(reader); return 0; }
    int result = -1;
    anim_ffmpeg_t a = { .reader = reader, .frames = frames, .bytes = (size_t)width * (size_t)height * 4u };
    uint8_t *buffers = (uint8_t*)rubraview_alloc_zero(3, a.bytes);
    if (buffers) {
        rubraview_frame_canvas_init(&a.canvas, frames, count, width, height, buffers, buffers + a.bytes, buffers + a.bytes * 2u);
        rubraview_ffmpeg_still_t how = ffmpeg_how(options, avif);
        size_t len = 0;
        uint8_t *bytes = rubraview_pal_ffmpeg_pictures_encode(width, height, count, anim_ffmpeg_picture, &a, &how, &len, &g_anim_why);
        if (bytes) {
            if (rubraview_pal_fs_write_file(out_path, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)bytes, .size = len })) result = 1;
            rubraview_free(bytes);
        }
        g_save_why = g_anim_why;
    }
    rubraview_free(buffers);
    rubraview_pal_anim_close(reader);
    return result;
}

int rubraview_pal_image_save_animation_webp(proven_u8str_view_t out_path, proven_u8str_view_t source_path,
                                            proven_mem_view_t data_view,
                                            const rubraview_export_options_t *options) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    if (!options) return -1;
    const rubraview_frame_t *frames = NULL;
    size_t count = 0;
    int32_t width = 0, height = 0;
    rubraview_anim_reader_t *reader = rubraview_pal_anim_open(source_path, rubraview_mem_view(data, size), &frames, &count, &width, &height);
    if (!reader) return 0;
    if (count <= 1 || width <= 0 || height <= 0) { rubraview_pal_anim_close(reader); return 0; }

    int result = -1;
    size_t bytes = (size_t)width * (size_t)height * 4u;
    uint8_t *buffers = (uint8_t*)rubraview_alloc_zero(3, bytes);
    rubraview_webp_options_t webp = webp_options_from(options);
    webp.premultiplied = true;   /* what the reader gives */
    rubraview_webp_anim_t *anim = buffers ? rubraview_webp_anim_begin(width, height, 0, &webp) : NULL;
    if (anim) {
        rubraview_frame_canvas_t canvas;
        rubraview_frame_canvas_init(&canvas, frames, count, width, height, buffers, buffers + bytes, buffers + bytes * 2u);
        bool ok = true;
        for (size_t i = 0; i < count && ok; ++i) {
            ok = rubraview_frame_canvas_show(&canvas, i, anim_webp_read, reader) &&
                 rubraview_webp_anim_add(anim, canvas.pixels, width * 4, (int32_t)lround(frames[i].delay_seconds * 1000.0));
        }
        uint8_t *out = NULL;
        size_t len = 0;
        if (!ok) rubraview_webp_anim_abort(anim);
        else if (rubraview_webp_anim_end(anim, &out, &len) && webp_bytes_to_file(out_path, rubraview_mem_mut(out, len))) result = 1;
    }
    rubraview_free(buffers);
    rubraview_pal_anim_close(reader);
    return result;
}

/* 1.17.0: one JPEG written at a quality, as the options ask it rewritten; its size, or 0. */
static uint64_t jpeg_written_at(proven_u8str_view_t path, const rubraview_pixbuf_t *pixels, rubraview_export_options_t *o, int32_t quality) {
    o->jpeg_quality = quality;
    if (!save_frames(path, pixels, o, RUBRAVIEW_EXPORT_JPEG, NULL, 0)) return 0;
    if (o->jpeg_progressive || o->jpeg_optimise || o->jpeg_restart_rows > 0) jpeg_rewrite(path, o);
    uint8_t probe_mem[4096];
    proven_arena_t probe = proven_arena_create((proven_mem_mut_t){ .ptr = probe_mem, .size = sizeof(probe_mem) });
    rubraview_fs_entry_t entry;
    return rubraview_pal_fs_stat(&probe, path, &entry) ? entry.size_bytes : 0;
}

/* The best quality, at most the one asked for, whose file is no larger than the target:
   halving the range, eight tries at most; the smallest (quality 1) when none is. */
static bool save_jpeg_to_size(proven_u8str_view_t path, const rubraview_pixbuf_t *pixels, const rubraview_export_options_t *options) {
    rubraview_export_options_t o = *options;
    uint64_t want = (uint64_t)options->target_kb * 1024u;
    int32_t lo = 1, hi = options->jpeg_quality > 0 ? options->jpeg_quality : 90, best = 0, last = 0;
    for (int round = 0; round < 8 && lo <= hi; ++round) {
        int32_t q = round == 0 ? hi : lo + (hi - lo) / 2;
        uint64_t size = jpeg_written_at(path, pixels, &o, q);
        if (size == 0) return false;
        last = q;
        if (size <= want) { best = q; lo = q + 1; if (round == 0) break; }
        else hi = q - 1;
    }
    if (best == 0) best = 1;
    if (best != last && jpeg_written_at(path, pixels, &o, best) == 0) return false;
    return true;
}

/* RV-139: why the last save on this thread failed, when it can say (g_save_why, above) */
const char *rubraview_pal_image_save_why(void) { return g_save_why; }

/* RV-139 (D-184): AVIF and JPEG XL are the user's FFmpeg's to write. */
static rubraview_ffmpeg_still_t ffmpeg_how(const rubraview_export_options_t *options, bool avif) {
    return (rubraview_ffmpeg_still_t){ .avif = avif, .quality = options->jpeg_quality,
                                       .chroma444 = options->avif_chroma == 1, .bits = options->avif_bits == 10 ? 10 : 8 };
}

static bool save_by_ffmpeg(proven_u8str_view_t path, const rubraview_pixbuf_t *pixels, const rubraview_export_options_t *options, bool avif) {
    size_t size = 0;
    rubraview_ffmpeg_still_t how = ffmpeg_how(options, avif);
    uint8_t *bytes = rubraview_pal_ffmpeg_image_encode(pixels, &how, &size, &g_save_why);
    if (!bytes) return false;
    bool written = rubraview_pal_fs_write_file(path, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)bytes, .size = size });
    rubraview_free(bytes);
    if (!written) g_save_why = NULL;
    return written;
}

bool rubraview_pal_image_save(proven_u8str_view_t path,
                              const rubraview_pixbuf_t *pixels,
                              const rubraview_export_options_t *options) {
    g_save_why = NULL;
    if (!options) return false;

    rubraview_export_format_t format = options->format;
    if (format == RUBRAVIEW_EXPORT_SAME_AS_SOURCE) {
        /* No source to be the same as: the filename decides. */
        format = rubraview_export_format_for_name(path);
    }
    if (format == RUBRAVIEW_EXPORT_SAME_AS_SOURCE) return false;

    if (format == RUBRAVIEW_EXPORT_ICO && options->ico_multi_size) {
        int32_t sizes[8] = {0};
        size_t n = rubraview_export_ico_sizes(sizes, 8);
        return save_frames(path, pixels, options, format, sizes, n);
    }

    if (format == RUBRAVIEW_EXPORT_WEBP) return save_webp(path, pixels, options);
    if (format == RUBRAVIEW_EXPORT_AVIF || format == RUBRAVIEW_EXPORT_JXL)
        return save_by_ffmpeg(path, pixels, options, format == RUBRAVIEW_EXPORT_AVIF);

    if (format == RUBRAVIEW_EXPORT_JPEG && options->target_kb > 0) return save_jpeg_to_size(path, pixels, options);

    bool saved = save_frames(path, pixels, options, format, NULL, 0);
    if (saved && format == RUBRAVIEW_EXPORT_JPEG &&
        (options->jpeg_progressive || options->jpeg_optimise || options->jpeg_restart_rows > 0)) jpeg_rewrite(path, options);
    return saved;
}

bool rubraview_pal_image_save_ico(proven_u8str_view_t path,
                                  const rubraview_pixbuf_t *pixels,
                                  const int32_t *sizes, size_t size_count) {
    rubraview_export_options_t options = rubraview_export_defaults();
    options.format = RUBRAVIEW_EXPORT_ICO;
    return save_frames(path, pixels, &options, RUBRAVIEW_EXPORT_ICO, sizes, size_count);
}

/* ---- telling the reader why an image did not appear ---- */

/* Appends to a fixed buffer, never past its end. */
static void diag_add_args(proven_mem_mut_t buffer_view, size_t *used, const char *fmt, const proven_arg_t *fmt_args, size_t fmt_count) {
    char *buffer = (char *)buffer_view.ptr;
    size_t size = (size_t)buffer_view.size;
    if (*used + 1 >= size) return;
    int n = rubraview_fmt_length(proven_fmt_to_internal(buffer + *used, size - *used, fmt, fmt_args, fmt_count));
    if (n > 0) *used += (size_t)n;
    if (*used >= size) *used = size - 1;
}
#define diag_add(buffer, size, used, fmt, ...) diag_add_args(rubraview_mem_mut(buffer, size), used, fmt, RUBRAVIEW_FMT_ARGS(__VA_ARGS__))

proven_u8str_view_t rubraview_pal_image_diagnose(rubraview_renderer_t *renderer, proven_u8str_view_t path,
                                     proven_mem_mut_t buffer_view) {
    char *buffer = (char *)buffer_view.ptr;
    size_t buffer_size = (size_t)buffer_view.size;
    proven_u8str_view_t empty = PROVEN_LIT("");
    if (!buffer || buffer_size < 128) return empty;

    size_t used = 0;
    buffer[0] = '\0';

    IWICImagingFactory *factory = wic_factory();
    diag_add(buffer, buffer_size, &used, "WIC factory: {}\r\n", PROVEN_ARG(factory ? "ok" : "FAILED"));
    if (!factory) return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = used };

    ID2D1RenderTarget *rt = rubraview_d2d_render_target(renderer);
    diag_add(buffer, buffer_size, &used, "render target: {}\r\n", PROVEN_ARG(rt ? "ok" : "FAILED (no renderer)"));
    if (!rt) return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = used };

    IWICBitmapDecoder *decoder = decoder_for_path(path);
    diag_add(buffer, buffer_size, &used, "opening the file: {}\r\n",
             PROVEN_ARG(decoder ? "ok" : "FAILED (no codec for this format, or the path is wrong)"));
    if (!decoder) return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = used };

    UINT frame_count = 0;
    IWICBitmapDecoder_GetFrameCount(decoder, &frame_count);
    diag_add(buffer, buffer_size, &used, "frames in the file: {}\r\n", PROVEN_ARG((unsigned)frame_count));

    IWICBitmapFrameDecode *frame = NULL;
    HRESULT hr = IWICBitmapDecoder_GetFrame(decoder, 0, &frame);
    diag_add(buffer, buffer_size, &used, "getting frame 0: {} (0x{:08X})\r\n",
             PROVEN_ARG(SUCCEEDED(hr) ? "ok" : "FAILED"), PROVEN_ARG((unsigned long)hr));
    if (FAILED(hr) || !frame) { IWICBitmapDecoder_Release(decoder); return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = used }; }

    UINT w = 0, h = 0;
    IWICBitmapFrameDecode_GetSize(frame, &w, &h);
    diag_add(buffer, buffer_size, &used, "size: {}x{}\r\n", PROVEN_ARG((unsigned)w), PROVEN_ARG((unsigned)h));

    int32_t orientation = read_orientation(frame);
    diag_add(buffer, buffer_size, &used, "EXIF orientation: {}\r\n", PROVEN_ARG((int)orientation));

    UINT contexts = 0;
    IWICBitmapFrameDecode_GetColorContexts(frame, 0, NULL, &contexts);
    diag_add(buffer, buffer_size, &used, "embedded colour profiles: {}\r\n", PROVEN_ARG((unsigned)contexts));

    /* Each stage separately, so a failure names itself rather than
       disappearing into a single "could not load". */
    IWICBitmapSource *source = (IWICBitmapSource*)frame;
    IWICColorTransform *transform = NULL;
    IWICBitmapSource *managed = apply_color_management(factory, frame, source, &transform);
    diag_add(buffer, buffer_size, &used, "colour management: {}\r\n",
             PROVEN_ARG(transform ? "applied" : (contexts > 0 ? "skipped (could not build a transform)" : "not needed")));
    source = managed;

    IWICFormatConverter *converter = NULL;
    hr = IWICImagingFactory_CreateFormatConverter(factory, &converter);
    diag_add(buffer, buffer_size, &used, "creating the converter: {} (0x{:08X})\r\n",
             PROVEN_ARG(SUCCEEDED(hr) ? "ok" : "FAILED"), PROVEN_ARG((unsigned long)hr));

    if (SUCCEEDED(hr) && converter) {
        hr = IWICFormatConverter_Initialize(converter, source, &GUID_WICPixelFormat32bppPBGRA,
                                            WICBitmapDitherTypeNone, NULL, 0.0,
                                            WICBitmapPaletteTypeMedianCut);
        diag_add(buffer, buffer_size, &used, "converting to 32bppPBGRA: {} (0x{:08X})\r\n",
                 PROVEN_ARG(SUCCEEDED(hr) ? "ok" : "FAILED"), PROVEN_ARG((unsigned long)hr));

        if (SUCCEEDED(hr)) {
            ID2D1Bitmap *bitmap = NULL;
            hr = ID2D1RenderTarget_CreateBitmapFromWicBitmap(rt, (IWICBitmapSource*)converter, NULL, &bitmap);
            diag_add(buffer, buffer_size, &used, "uploading to the GPU: {} (0x{:08X})\r\n",
                     PROVEN_ARG(SUCCEEDED(hr) ? "ok" : "FAILED"), PROVEN_ARG((unsigned long)hr));
            if (SUCCEEDED(hr) && bitmap) {
                /* Three ways of asking the same question. They should
                   agree; when they do not, the one that disagrees is
                   the bug, and printing all three says which. */
                UINT cw = 0, ch = 0;
                IWICFormatConverter_GetSize(converter, &cw, &ch);
                diag_add(buffer, buffer_size, &used, "size from WIC converter: {}x{}\r\n", PROVEN_ARG((unsigned)cw), PROVEN_ARG((unsigned)ch));

                /* RV-164: the method takes a hidden pointer to its result,
                   whatever the C header says; called by value it wrote
                   through a stray register and this report crashed. */
                typedef D2D1_SIZE_U *(STDMETHODCALLTYPE *pixel_size_fn)(ID2D1Bitmap *, D2D1_SIZE_U *);
                D2D1_SIZE_U by_pointer = {0};
                ((pixel_size_fn)(void (*)(void))bitmap->lpVtbl->GetPixelSize)(bitmap, &by_pointer);
                diag_add(buffer, buffer_size, &used,
                         "size from D2D GetPixelSize (its result by pointer): {}x{}{}\r\n",
                         PROVEN_ARG((unsigned)by_pointer.width), PROVEN_ARG((unsigned)by_pointer.height),
                         PROVEN_ARG((by_pointer.width == cw && by_pointer.height == ch)
                           ? "" : "   <-- DISAGREES, this call's ABI is wrong here"));

                ID2D1Bitmap_Release(bitmap);
            } else if (hr == (HRESULT)D2DERR_UNSUPPORTED_PIXEL_FORMAT) {
                diag_add(buffer, buffer_size, &used,
                         "  the target's pixel format does not accept this bitmap\r\n");
            }
        }
        IWICFormatConverter_Release(converter);
    }

    if (transform) IWICColorTransform_Release(transform);
    IWICBitmapFrameDecode_Release(frame);
    IWICBitmapDecoder_Release(decoder);
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = used };
}

#endif /* _WIN32 */

static rubraview_pixbuf_t text_mask_in(proven_arena_t *arena, proven_u8str_view_t text, proven_u8str_view_t font, int32_t px, int32_t box_w, int32_t box_h, int weight,
                                       bool italic, bool smooth);

rubraview_pixbuf_t rubraview_pal_text_mask(proven_arena_t *arena, proven_u8str_view_t text, proven_u8str_view_t font, int32_t px) {
    return text_mask_in(arena, text, font, px, 0, 0, FW_SEMIBOLD, false, true);
}

/* RV-324 (R372): Edit's words, normal or bold */
rubraview_pixbuf_t rubraview_pal_text_mask_weight(proven_arena_t *arena, proven_u8str_view_t text, proven_u8str_view_t font, int32_t px, bool bold) {
    return text_mask_in(arena, text, font, px, 0, 0, bold ? FW_BOLD : FW_NORMAL, false, true);
}

/* RV-330 (R378): Edit's words in the weight and slant the font picker gave, smoothed or not */
rubraview_pixbuf_t rubraview_pal_text_mask_style(proven_arena_t *arena, proven_u8str_view_t text, proven_u8str_view_t font, int32_t px,
                                                 int32_t weight, bool italic, bool smooth) {
    return text_mask_in(arena, text, font, px, 0, 0, weight >= 100 && weight <= 900 ? weight : FW_NORMAL, italic, smooth);
}

rubraview_pixbuf_t rubraview_pal_text_mask_box(proven_arena_t *arena, proven_u8str_view_t text, proven_u8str_view_t font, int32_t px,
                                               int32_t width, int32_t height) {
    if (width < 8 || height < 8) return (rubraview_pixbuf_t){0};
    return text_mask_in(arena, text, font, px, width, height, FW_NORMAL, false, true);
}

static rubraview_pixbuf_t text_mask_in(proven_arena_t *arena, proven_u8str_view_t text, proven_u8str_view_t font, int32_t px, int32_t box_w, int32_t box_h, int weight,
                                       bool italic, bool smooth) {
    rubraview_pixbuf_t none = {0};
    if (!arena || text.size == 0 || text.size > 4000 || px < 4 || px > 2000) return none;
    WCHAR wtext[4096], face[LF_FACESIZE] = L"Segoe UI";
    int wn = MultiByteToWideChar(CP_UTF8, 0, (const char *)text.ptr, (int)text.size, wtext, 4095);
    if (wn <= 0) return none;
    wtext[wn] = 0;
    if (font.size > 0) {
        int fn = MultiByteToWideChar(CP_UTF8, 0, (LPCCH)font.ptr, (int)font.size, face, LF_FACESIZE - 1);
        face[fn > 0 ? fn : 0] = 0;
        if (fn <= 0) rubraview_wcopy_a(face, L"Segoe UI");
    }
    HDC dc = CreateCompatibleDC(NULL);
    if (!dc) return none;
    HFONT hf = CreateFontW(-px, 0, 0, 0, weight, italic ? TRUE : FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                           CLIP_DEFAULT_PRECIS, smooth ? ANTIALIASED_QUALITY : NONANTIALIASED_QUALITY, DEFAULT_PITCH, face);
    HGDIOBJ old_font = hf ? SelectObject(dc, hf) : NULL;
    RECT r = { 0, 0, 0, 0 };
    UINT wrap = 0;
    if (box_w > 0) { wrap = DT_WORDBREAK | DT_EDITCONTROL; r.right = box_w - 2; }   /* RV-135: wrapped, then cut */
    DrawTextW(dc, wtext, wn, &r, DT_CALCRECT | DT_NOPREFIX | wrap);
    int32_t w = (int32_t)(r.right - r.left) + 2, h = (int32_t)(r.bottom - r.top) + 2;
    if (box_w > 0) { w = box_w; if (h > box_h) h = box_h; }
    else if (italic) w += px / 4 + 1;   /* RV-330: a slant leans past the width DrawText measures */
    rubraview_pixbuf_t out = none;
    if (w > 2 && h > 2 && w <= 20000 && h <= 20000) {
        BITMAPINFO bi = { .bmiHeader = { .biSize = sizeof(BITMAPINFOHEADER), .biWidth = w, .biHeight = -h, .biPlanes = 1,
                                         .biBitCount = 32, .biCompression = BI_RGB } };
        void *bits = NULL;
        HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (bmp && bits) {
            HGDIOBJ old_bmp = SelectObject(dc, bmp);
            proven_sys_mem_set(bits, 0, (size_t)w * (size_t)h * 4u);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(255, 255, 255));
            RECT dr = { 1, 1, w - 1, h - 1 };
            DrawTextW(dc, wtext, wn, &dr, DT_NOPREFIX | wrap);
            GdiFlush();
            out = rubraview_pixbuf_create(arena, w, h, RUBRAVIEW_PIXFMT_GRAY8);
            if (out.pixels) {
                for (int32_t y = 0; y < h; ++y) {
                    const uint8_t *s = (const uint8_t *)bits + (size_t)y * (size_t)w * 4u;
                    uint8_t *d = out.pixels + (size_t)y * (size_t)out.stride;
                    for (int32_t x = 0; x < w; ++x) d[x] = s[(size_t)x * 4u + 1];   /* grey antialiasing: one channel is the cover */
                }
            }
            SelectObject(dc, old_bmp);
        }
        if (bmp) DeleteObject(bmp);
    }
    if (old_font) SelectObject(dc, old_font);
    if (hf) DeleteObject(hf);
    DeleteDC(dc);
    return out;
}
