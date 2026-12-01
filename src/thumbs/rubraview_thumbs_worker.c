/*
 * RV-339, RV-354 (R391, D-426, D-427): rubraview_thumbs.exe makes one thumbnail and ends. It does nothing else: no file,
 * setting or registry key of ours, no window, no network. rubraview_thumbs.dll starts it (with few rights, in a job with
 * a memory limit, ended when it takes too long) and hands it the file's bytes over a pipe. It keeps nothing, so it can be
 * ended at any moment; the next thumbnail starts another.
 *
 * rubraview_thumbs.exe <read handle> <write handle> <file size> <side>
 */
#define COBJMACROS
#include "rubraview/xthumb.h"
#include "rubraview/exif.h"
#include "thumbs_wire.h"
#include <initguid.h>
#include <windows.h>
#include <wincodec.h>

#define BUDGET_MS 2000u

typedef struct link { HANDLE in, out; uint64_t size; bool broken; } link_t;

static bool get_all(HANDLE h, void *p, size_t n) {
    while (n > 0) {
        DWORD got = 0;
        if (!ReadFile(h, p, (DWORD)(n > 1u << 20 ? 1u << 20 : n), &got, NULL) || got == 0) return false;
        p = (uint8_t *)p + got;
        n -= got;
    }
    return true;
}
static bool put_all(HANDLE h, const void *p, size_t n) {
    while (n > 0) {
        DWORD put = 0;
        if (!WriteFile(h, p, (DWORD)(n > 1u << 20 ? 1u << 20 : n), &put, NULL) || put == 0) return false;
        p = (const uint8_t *)p + put;
        n -= put;
    }
    return true;
}

static fulta_arc_err_t link_read(void *ctx, uint64_t at, void *buf, size_t n, size_t *got) {
    link_t *l = ctx;
    *got = 0;
    if (at >= l->size) return FULTA_ARC_OK;
    if (n > l->size - at) n = (size_t)(l->size - at);
    while (*got < n) {
        size_t want = n - *got < THUMBS_PART ? n - *got : THUMBS_PART;
        thumbs_say_t ask = { .what = THUMBS_READ, .n = (uint32_t)want, .at = at + *got };
        uint32_t have = 0;
        if (l->broken || !put_all(l->out, &ask, sizeof ask) || !get_all(l->in, &have, sizeof have) ||
            (have != UINT32_MAX && (have > want || !get_all(l->in, (uint8_t *)buf + *got, have)))) {
            l->broken = true;
            return FULTA_ARC_ERR_IO;
        }
        if (have == UINT32_MAX) return FULTA_ARC_ERR_IO;
        if (have == 0) break;
        *got += have;
    }
    return FULTA_ARC_OK;
}

static int late(void *ctx) { return GetTickCount64() > *(const ULONGLONG *)ctx; }

/* ---- Windows' own decoders ---- */

static const CLSID *decoder_of(rubraview_xthumb_kind_t kind) {
    switch (kind) {
        case RUBRAVIEW_XTHUMB_JPEG: return &CLSID_WICJpegDecoder;
        case RUBRAVIEW_XTHUMB_PNG:  return &CLSID_WICPngDecoder;
        case RUBRAVIEW_XTHUMB_GIF:  return &CLSID_WICGifDecoder;
        case RUBRAVIEW_XTHUMB_BMP:  return &CLSID_WICBmpDecoder;
        case RUBRAVIEW_XTHUMB_TIFF: return &CLSID_WICTiffDecoder;
        default: return NULL;
    }
}

static uint8_t *windows_decode(const rubraview_xthumb_picture_t *p, UINT side, uint32_t *out_w, uint32_t *out_h) {
    const CLSID *id = decoder_of(p->kind);
    if (!id || p->size > MAXDWORD) return NULL;
    IWICImagingFactory *factory = NULL;
    IWICBitmapDecoder *decoder = NULL;
    IWICStream *stream = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICFormatConverter *convert = NULL;
    IWICBitmapScaler *scale = NULL;
    uint8_t *px = NULL;
    UINT w = 0, h = 0;
    HRESULT hr = CoCreateInstance(&CLSID_WICImagingFactory1, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&factory);
    if (SUCCEEDED(hr)) hr = CoCreateInstance(id, NULL, CLSCTX_INPROC_SERVER, &IID_IWICBitmapDecoder, (void **)&decoder);
    if (SUCCEEDED(hr)) hr = IWICImagingFactory_CreateStream(factory, &stream);
    if (SUCCEEDED(hr)) hr = IWICStream_InitializeFromMemory(stream, p->data, (DWORD)p->size);
    if (SUCCEEDED(hr)) hr = IWICBitmapDecoder_Initialize(decoder, (IStream *)stream, WICDecodeMetadataCacheOnDemand);
    if (SUCCEEDED(hr)) hr = IWICBitmapDecoder_GetFrame(decoder, 0, &frame);
    if (SUCCEEDED(hr)) hr = IWICBitmapFrameDecode_GetSize(frame, &w, &h);
    if (SUCCEEDED(hr) && (w == 0 || h == 0 || (uint64_t)w * h > RUBRAVIEW_XTHUMB_MAX_PIXELS)) hr = E_FAIL;
    if (SUCCEEDED(hr)) hr = IWICImagingFactory_CreateFormatConverter(factory, &convert);
    if (SUCCEEDED(hr)) hr = IWICFormatConverter_Initialize(convert, (IWICBitmapSource *)frame, &GUID_WICPixelFormat32bppPBGRA,
                                                           WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(hr)) hr = IWICImagingFactory_CreateBitmapScaler(factory, &scale);
    if (SUCCEEDED(hr)) {
        rubraview_xthumb_fit(w, h, side, out_w, out_h);
        hr = IWICBitmapScaler_Initialize(scale, (IWICBitmapSource *)convert, *out_w, *out_h, WICBitmapInterpolationModeFant);
    }
    if (SUCCEEDED(hr)) {
        UINT stride = *out_w * 4, bytes = stride * *out_h;   /* THUMBS_SIDE keeps both small */
        px = rubraview_alloc(bytes);
        if (px && FAILED(IWICBitmapScaler_CopyPixels(scale, NULL, stride, bytes, px))) { rubraview_free(px); px = NULL; }
    }
    if (scale) IWICBitmapScaler_Release(scale);
    if (convert) IWICFormatConverter_Release(convert);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (decoder) IWICBitmapDecoder_Release(decoder);
    if (stream) IWICStream_Release(stream);
    if (factory) IWICImagingFactory_Release(factory);
    int32_t turn = px && p->kind == RUBRAVIEW_XTHUMB_JPEG ? rubraview_exif_read_orientation(rubraview_mem_view(p->data, p->size)) : 1;
    if (turn > 1) {
        uint8_t *up = rubraview_xthumb_upright(px, out_w, out_h, turn);
        rubraview_free(px);
        px = up;
    }
    return px;
}


static uint64_t number(const wchar_t *s) {
    uint64_t v = 0;
    for (; *s >= L'0' && *s <= L'9'; ++s) v = v * 10 + (uint64_t)(*s - L'0');
    return v;
}

int WINAPI wWinMain(HINSTANCE a0, HINSTANCE a1, PWSTR a2, int a3) {
    (void)a0; (void)a1; (void)a2; (void)a3;
    int argc = __argc;
    wchar_t **argv = __wargv;
    if (argc != 5) return 2;
    link_t l = { .in = (HANDLE)(uintptr_t)number(argv[1]), .out = (HANDLE)(uintptr_t)number(argv[2]), .size = number(argv[3]) };
    uint64_t side64 = number(argv[4]);
    uint32_t side = side64 > THUMBS_SIDE ? THUMBS_SIDE : (uint32_t)side64;
    if (side == 0 || GetFileType(l.in) != FILE_TYPE_PIPE || GetFileType(l.out) != FILE_TYPE_PIPE) return 2;
    ULONGLONG until = GetTickCount64() + BUDGET_MS;
    fulta_arc_source_t source = { .ctx = &l, .size = l.size, .read_at = link_read };
    rubraview_xthumb_picture_t picture;
    uint8_t *px = NULL;
    uint32_t w = 0, h = 0;
    if (rubraview_xthumb_read(&source, late, &until, &picture)) {
        bool ours = picture.kind == RUBRAVIEW_XTHUMB_QOI || picture.kind == RUBRAVIEW_XTHUMB_AVIF;
        if (late(&until)) px = NULL;
        else if (ours) px = rubraview_xthumb_own(&picture, side, &w, &h);
        else if (SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED))) {
            px = windows_decode(&picture, side, &w, &h);
            CoUninitialize();
        }
        rubraview_free(picture.data);
    }
    thumbs_say_t say = { .what = px ? THUMBS_PIXELS : THUMBS_NONE, .w = w, .h = h };
    size_t bytes = (size_t)w * h * 4;
    for (size_t i = 3; px && i < bytes && !say.n; i += 4) say.n = px[i] != 255;
    bool ok = put_all(l.out, &say, sizeof say) && (!px || put_all(l.out, px, bytes));
    rubraview_free(px);
    return ok ? 0 : 1;
}
