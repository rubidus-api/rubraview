#ifdef _WIN32
#include "rubraview/pal/pal_wide.h"
#include "rubraview/core.h"
#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <roapi.h>
#include <winstring.h>
#include <asyncinfo.h>
#include <windows.globalization.h>
#include <windows.graphics.imaging.h>
#include "rubraview/pal/pal_ocr.h"
#include "rubraview/ocrtext.h"

/*
 * R462: Windows.Media.Ocr from C. The toolchain has no header for it, so its interfaces are declared here from
 * Windows' own metadata (Windows.Media.winmd), each up to the last function used. combase.dll is loaded at run time:
 * without it only this is missing.
 */

typedef __x_ABI_CWindows_CGraphics_CImaging_CISoftwareBitmap bitmap_t;
typedef __x_ABI_CWindows_CGraphics_CImaging_CISoftwareBitmapFactory bitmap_factory_t;
typedef __x_ABI_CWindows_CGraphics_CImaging_CIBitmapBuffer bitmap_buffer_t;
typedef __x_ABI_CWindows_CGlobalization_CILanguage language_t;
typedef __x_ABI_CWindows_CGlobalization_CILanguageFactory language_factory_t;

#define INSPECTABLE(self) \
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(self *, REFIID, void **); \
    ULONG (STDMETHODCALLTYPE *AddRef)(self *); \
    ULONG (STDMETHODCALLTYPE *Release)(self *); \
    HRESULT (STDMETHODCALLTYPE *GetIids)(self *, ULONG *, IID **); \
    HRESULT (STDMETHODCALLTYPE *GetRuntimeClassName)(self *, HSTRING *); \
    HRESULT (STDMETHODCALLTYPE *GetTrustLevel)(self *, TrustLevel *);

typedef struct vview vview_t;            /* IVectorView<T> of any class */
typedef struct vview_vtbl { INSPECTABLE(vview_t)
    HRESULT (STDMETHODCALLTYPE *GetAt)(vview_t *, UINT32, void **);
    HRESULT (STDMETHODCALLTYPE *get_Size)(vview_t *, UINT32 *);
} vview_vtbl_t;
struct vview { const vview_vtbl_t *v; };

typedef struct orect { FLOAT x, y, width, height; } orect_t;   /* Windows.Foundation.Rect */
typedef struct oword oword_t;            /* IOcrWord */
typedef struct oword_vtbl { INSPECTABLE(oword_t)
    HRESULT (STDMETHODCALLTYPE *get_BoundingRect)(oword_t *, orect_t *);
    HRESULT (STDMETHODCALLTYPE *get_Text)(oword_t *, HSTRING *);
} oword_vtbl_t;
struct oword { const oword_vtbl_t *v; };

typedef struct oline oline_t;            /* IOcrLine */
typedef struct oline_vtbl { INSPECTABLE(oline_t)
    HRESULT (STDMETHODCALLTYPE *get_Words)(oline_t *, vview_t **);
} oline_vtbl_t;
struct oline { const oline_vtbl_t *v; };

typedef struct oresult oresult_t;        /* IOcrResult */
typedef struct oresult_vtbl { INSPECTABLE(oresult_t)
    HRESULT (STDMETHODCALLTYPE *get_Lines)(oresult_t *, vview_t **);
} oresult_vtbl_t;
struct oresult { const oresult_vtbl_t *v; };

typedef struct oasync oasync_t;          /* IAsyncOperation<OcrResult> */
typedef struct oasync_vtbl { INSPECTABLE(oasync_t)
    HRESULT (STDMETHODCALLTYPE *put_Completed)(oasync_t *, void *);
    HRESULT (STDMETHODCALLTYPE *get_Completed)(oasync_t *, void **);
    HRESULT (STDMETHODCALLTYPE *GetResults)(oasync_t *, oresult_t **);
} oasync_vtbl_t;
struct oasync { const oasync_vtbl_t *v; };

typedef struct oengine oengine_t;        /* IOcrEngine */
typedef struct oengine_vtbl { INSPECTABLE(oengine_t)
    HRESULT (STDMETHODCALLTYPE *RecognizeAsync)(oengine_t *, bitmap_t *, oasync_t **);
    HRESULT (STDMETHODCALLTYPE *get_RecognizerLanguage)(oengine_t *, language_t **);
} oengine_vtbl_t;
struct oengine { const oengine_vtbl_t *v; };

typedef struct ostatics ostatics_t;      /* IOcrEngineStatics */
typedef struct ostatics_vtbl { INSPECTABLE(ostatics_t)
    HRESULT (STDMETHODCALLTYPE *get_MaxImageDimension)(ostatics_t *, UINT32 *);
    HRESULT (STDMETHODCALLTYPE *get_AvailableRecognizerLanguages)(ostatics_t *, vview_t **);
    HRESULT (STDMETHODCALLTYPE *IsLanguageSupported)(ostatics_t *, language_t *, boolean *);
    HRESULT (STDMETHODCALLTYPE *TryCreateFromLanguage)(ostatics_t *, language_t *, oengine_t **);
    HRESULT (STDMETHODCALLTYPE *TryCreateFromUserProfileLanguages)(ostatics_t *, oengine_t **);
} ostatics_vtbl_t;
struct ostatics { const ostatics_vtbl_t *v; };

typedef struct bytes_access bytes_access_t;   /* IMemoryBufferByteAccess: of IUnknown, not IInspectable */
typedef struct bytes_access_vtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(bytes_access_t *, REFIID, void **);
    ULONG (STDMETHODCALLTYPE *AddRef)(bytes_access_t *);
    ULONG (STDMETHODCALLTYPE *Release)(bytes_access_t *);
    HRESULT (STDMETHODCALLTYPE *GetBuffer)(bytes_access_t *, BYTE **, UINT32 *);
} bytes_access_vtbl_t;
struct bytes_access { const bytes_access_vtbl_t *v; };

static const IID OCR_STATICS = { 0x5bffa85a, 0x3384, 0x3540, { 0x99, 0x40, 0x69, 0x91, 0x20, 0xd4, 0x28, 0xa8 } };
static const IID LANGUAGE_FACTORY = { 0x9b0252ac, 0x0c27, 0x44f8, { 0xb7, 0x92, 0x97, 0x93, 0xfb, 0x66, 0xc6, 0x3e } };
static const IID BITMAP_FACTORY = { 0xc99feb69, 0x2d62, 0x4d47, { 0xa6, 0xb3, 0x4f, 0xdb, 0x6a, 0x07, 0xfd, 0xf8 } };
static const IID MEMORY_BUFFER = { 0xfbc4dd2a, 0x245b, 0x11e4, { 0xaf, 0x98, 0x68, 0x94, 0x23, 0x26, 0x0c, 0xf8 } };
static const IID BYTES_ACCESS = { 0x5b0d3235, 0x4dba, 0x4d44, { 0x86, 0x5e, 0x8f, 0x1d, 0x0e, 0x4f, 0xd0, 0x4d } };
static const IID ASYNC_INFO = { 0x00000036, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };

static struct {
    HRESULT (WINAPI *RoInitialize)(RO_INIT_TYPE);
    HRESULT (WINAPI *RoGetActivationFactory)(HSTRING, REFIID, void **);
    HRESULT (WINAPI *WindowsCreateString)(PCNZWCH, UINT32, HSTRING *);
    HRESULT (WINAPI *WindowsDeleteString)(HSTRING);
    PCWSTR (WINAPI *WindowsGetStringRawBuffer)(HSTRING, UINT32 *);
} W;

static bool winrt_load(void) {
    HMODULE m = LoadLibraryExW(L"combase.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) return false;
#define TAKE(name) (W.name = (__typeof__(W.name))(void *)GetProcAddress(m, #name)) != NULL
    return TAKE(RoInitialize) && TAKE(RoGetActivationFactory) && TAKE(WindowsCreateString) && TAKE(WindowsDeleteString) &&
           TAKE(WindowsGetStringRawBuffer) && SUCCEEDED(W.RoInitialize(RO_INIT_MULTITHREADED));
#undef TAKE
}

static bool factory(const WCHAR *name, const IID *iid, void **out) {
    HSTRING s = NULL;
    *out = NULL;
    UINT32 n = 0;
    while (name[n]) n++;
    if (FAILED(W.WindowsCreateString(name, n, &s))) return false;
    HRESULT hr = W.RoGetActivationFactory(s, iid, out);
    (void)W.WindowsDeleteString(s);
    return SUCCEEDED(hr) && *out;
}

/* A string of Windows' as UTF-8 into `out`; how many bytes, 0 when it does not fit */
static size_t take_string(HSTRING s, char *out, size_t cap) {
    UINT32 n = 0;
    const WCHAR *w = W.WindowsGetStringRawBuffer(s, &n);
    int got = w && n > 0 && cap > 0 && cap < INT32_MAX ? WideCharToMultiByte(CP_UTF8, 0, w, (int)n, out, (int)cap, NULL, NULL) : 0;
    (void)W.WindowsDeleteString(s);
    return got > 0 ? (size_t)got : 0;
}

/* The picture as Windows keeps one, opaque. */
static bitmap_t *bitmap_of(proven_mem_view_t bgra, int32_t width, int32_t height) {
    bitmap_factory_t *f = NULL;
    bitmap_t *b = NULL;
    if (!factory(L"Windows.Graphics.Imaging.SoftwareBitmap", &BITMAP_FACTORY, (void **)&f)) return NULL;
    if (FAILED(f->lpVtbl->Create(f, BitmapPixelFormat_Bgra8, width, height, &b))) b = NULL;
    f->lpVtbl->Release(f);
    if (!b) return NULL;
    bitmap_buffer_t *held = NULL;
    __x_ABI_CWindows_CFoundation_CIMemoryBuffer *memory = NULL;
    __x_ABI_CWindows_CFoundation_CIMemoryBufferReference *ref = NULL;
    bytes_access_t *access = NULL;
    BYTE *to = NULL;
    UINT32 room = 0;
    __x_ABI_CWindows_CGraphics_CImaging_CBitmapPlaneDescription plane = { 0 };
    bool ok = SUCCEEDED(b->lpVtbl->LockBuffer(b, BitmapBufferAccessMode_Write, &held)) && held &&
              SUCCEEDED(held->lpVtbl->GetPlaneDescription(held, 0, &plane)) &&
              SUCCEEDED(held->lpVtbl->QueryInterface(held, &MEMORY_BUFFER, (void **)&memory)) &&
              SUCCEEDED(memory->lpVtbl->CreateReference(memory, &ref)) && ref &&
              SUCCEEDED(ref->lpVtbl->QueryInterface(ref, &BYTES_ACCESS, (void **)&access)) &&
              SUCCEEDED(access->v->GetBuffer(access, &to, &room)) && to;
    size_t row = (size_t)width * 4u;
    ok = ok && plane.StartIndex >= 0 && plane.Stride >= (INT32)row &&
         (size_t)plane.StartIndex + (size_t)plane.Stride * (size_t)(height - 1) + row <= room;
    for (int32_t y = 0; ok && y < height; ++y)
        proven_sys_mem_copy(to + (size_t)plane.StartIndex + (size_t)y * (size_t)plane.Stride, bgra.ptr + (size_t)y * row, row);
    if (access) access->v->Release(access);
    if (ref) ref->lpVtbl->Release(ref);
    if (memory) memory->lpVtbl->Release(memory);
    if (held) held->lpVtbl->Release(held);   /* the bitmap is locked until all of these are let go */
    if (!ok) { b->lpVtbl->Release(b); return NULL; }
    return b;
}

static oengine_t *engine_of(ostatics_t *ocr, const char *language) {
    oengine_t *e = NULL;
    if (!language || !language[0]) return SUCCEEDED(ocr->v->TryCreateFromUserProfileLanguages(ocr, &e)) ? e : NULL;
    WCHAR tag[32];
    HSTRING s = NULL;
    language_factory_t *f = NULL;
    language_t *l = NULL;
    int n = MultiByteToWideChar(CP_UTF8, 0, language, -1, tag, 32);
    if (n <= 1 || !factory(L"Windows.Globalization.Language", &LANGUAGE_FACTORY, (void **)&f)) return NULL;
    if (SUCCEEDED(W.WindowsCreateString(tag, (UINT32)(n - 1), &s))) {
        if (FAILED(f->lpVtbl->CreateLanguage(f, s, &l))) l = NULL;
        (void)W.WindowsDeleteString(s);
    }
    f->lpVtbl->Release(f);
    if (!l) return NULL;
    if (FAILED(ocr->v->TryCreateFromLanguage(ocr, l, &e))) e = NULL;
    l->lpVtbl->Release(l);
    return e;
}

/* Waited for here: this process does nothing else. */
static oresult_t *recognised(oengine_t *engine, bitmap_t *picture) {
    oasync_t *op = NULL;
    IAsyncInfo *info = NULL;
    oresult_t *result = NULL;
    if (FAILED(engine->v->RecognizeAsync(engine, picture, &op)) || !op) return NULL;
    if (SUCCEEDED(op->v->QueryInterface(op, &ASYNC_INFO, (void **)&info))) {
        AsyncStatus state = Started;
        for (int i = 0; i < 12000 && SUCCEEDED(info->lpVtbl->get_Status(info, &state)) && state == Started; ++i) Sleep(5);
        if (state != Completed || FAILED(op->v->GetResults(op, &result))) result = NULL;
        info->lpVtbl->Release(info);
    }
    op->v->Release(op);
    return result;
}

#define WORDS_MAX 20000u
#define WORD_BYTES (1u << 20)
#define HEIGHTS_MAX 1000u

/* The result's words, line by line, joined into `out`; `heights` their boxes', at most HEIGHTS_MAX */
static size_t words_joined(oresult_t *result, proven_mem_mut_t out, double *heights, size_t *height_count) {
    vview_t *lines = NULL;
    UINT32 line_count = 0;
    size_t count = 0, used = 0, n = 0;
    rubraview_ocrword_t *words = (rubraview_ocrword_t *)rubraview_alloc_zero(WORDS_MAX, sizeof *words);
    char *text = (char *)rubraview_alloc(WORD_BYTES);
    if (words && text && SUCCEEDED(result->v->get_Lines(result, &lines)) && lines && SUCCEEDED(lines->v->get_Size(lines, &line_count)))
        for (UINT32 i = 0; i < line_count && count < WORDS_MAX; ++i) {
            oline_t *line = NULL;
            vview_t *in = NULL;
            UINT32 word_count = 0;
            if (FAILED(lines->v->GetAt(lines, i, (void **)&line)) || !line) continue;
            if (SUCCEEDED(line->v->get_Words(line, &in)) && in && SUCCEEDED(in->v->get_Size(in, &word_count)))
                for (UINT32 k = 0; k < word_count && count < WORDS_MAX; ++k) {
                    oword_t *word = NULL;
                    HSTRING s = NULL;
                    orect_t box = { 0 };
                    if (FAILED(in->v->GetAt(in, k, (void **)&word)) || !word) continue;
                    size_t got = SUCCEEDED(word->v->get_Text(word, &s)) ? take_string(s, text + used, WORD_BYTES - used) : 0;
                    if (got > 0) {
                        words[count++].text = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)text + used, .size = got };
                        used += got;
                        if (*height_count < HEIGHTS_MAX && SUCCEEDED(word->v->get_BoundingRect(word, &box))) heights[(*height_count)++] = box.height;
                    }
                    word->v->Release(word);
                }
            if (count > 0) words[count - 1].line_end = true;
            if (in) in->v->Release(in);
            line->v->Release(line);
        }
    if (lines) lines->v->Release(lines);
    if (words && text) n = rubraview_ocrtext_join(words, count, (char *)out.ptr, out.size);
    rubraview_free(words);
    rubraview_free(text);
    return n;
}

/* The area read `by` times as large */
static rubraview_ocr_state_t read_once(oengine_t *engine, proven_mem_view_t bgra, int32_t width, int32_t height, int32_t side, double by,
                                       proven_mem_mut_t text, size_t *size, double *heights, size_t *height_count) {
    rubraview_ocrsize_t as;
    size_t whole = 0;
    *size = *height_count = 0;
    if (!rubraview_ocr_size(width, height, side, by, &as) || PROVEN_CKD_MUL(&whole, (size_t)as.width * 4u, (size_t)as.height)) return RUBRAVIEW_OCR_FAILED;
    uint8_t *made = (uint8_t *)rubraview_alloc(whole);
    bitmap_t *picture = made && rubraview_ocr_picture(bgra, width, height, &as, rubraview_mem_mut(made, whole))
                            ? bitmap_of(rubraview_mem_view(made, whole), as.width, as.height) : NULL;
    rubraview_free(made);
    if (!picture) return RUBRAVIEW_OCR_FAILED;
    rubraview_ocr_state_t state = RUBRAVIEW_OCR_FAILED;
    oresult_t *result = recognised(engine, picture);
    if (result) {
        *size = words_joined(result, text, heights, height_count);
        state = *size > 0 ? RUBRAVIEW_OCR_OK : RUBRAVIEW_OCR_NOTHING;
        result->v->Release(result);
    }
    picture->lpVtbl->Release(picture);
    return state;
}

rubraview_ocr_state_t rubraview_pal_ocr_read(proven_mem_view_t bgra, int32_t width, int32_t height, const char *language,
                                             proven_mem_mut_t text, size_t *size, char used[32]) {
    *size = 0;
    used[0] = '\0';
    ostatics_t *ocr = NULL;
    if (width <= 0 || height <= 0 || bgra.size / 4u / (size_t)width < (size_t)height || !winrt_load() ||
        !factory(L"Windows.Media.Ocr.OcrEngine", &OCR_STATICS, (void **)&ocr)) return RUBRAVIEW_OCR_FAILED;
    rubraview_ocr_state_t state = RUBRAVIEW_OCR_NO_LANGUAGE;
    oengine_t *engine = engine_of(ocr, language);
    if (engine) {
        state = RUBRAVIEW_OCR_FAILED;
        language_t *l = NULL;
        HSTRING tag = NULL;
        if (SUCCEEDED(engine->v->get_RecognizerLanguage(engine, &l)) && l) {
            if (SUCCEEDED(l->lpVtbl->get_LanguageTag(l, &tag))) used[take_string(tag, used, 31)] = '\0';
            l->lpVtbl->Release(l);
        }
        UINT32 most = 0;
        size_t height_count = 0;
        double *heights = (double *)rubraview_alloc_zero(HEIGHTS_MAX, sizeof *heights);
        if (heights && SUCCEEDED(ocr->v->get_MaxImageDimension(ocr, &most))) {
            int32_t side = most > 16000 ? 16000 : (int32_t)most;
            state = read_once(engine, bgra, width, height, side, 1.0, text, size, heights, &height_count);
            if (state != RUBRAVIEW_OCR_FAILED && (uint64_t)width * (uint64_t)height <= (uint64_t)16000000u && rubraview_ocr_again(heights, height_count)) {
                size_t again = 0;
                uint8_t *larger = (uint8_t *)rubraview_alloc(text.size);
                if (larger && read_once(engine, bgra, width, height, side, RUBRAVIEW_OCR_AGAIN, rubraview_mem_mut(larger, text.size), &again, heights,
                                        &height_count) == RUBRAVIEW_OCR_OK) {
                    proven_sys_mem_copy(text.ptr, larger, again);
                    *size = again;
                    state = RUBRAVIEW_OCR_OK;
                }
                rubraview_free(larger);
            }
        }
        rubraview_free(heights);
        engine->v->Release(engine);
    }
    ocr->v->Release(ocr);
    return state;
}

bool rubraview_pal_shell_open_language_settings(void) {
    return (INT_PTR)ShellExecuteW(NULL, L"open", L"ms-settings:regionlanguage", NULL, NULL, SW_SHOWNORMAL) > 32;
}

#endif /* _WIN32 */
