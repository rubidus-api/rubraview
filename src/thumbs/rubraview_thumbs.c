/*
 * RV-339, RV-354 (R391, D-426, D-427): what Windows asks Explorer's thumbnails of. Windows takes a thumbnail handler only
 * as a DLL (measured 2026-11-30: a class with a program alone is refused), and loads this one in its own thumbnail process
 * (dllhost.exe), which other programs' handlers share. So nothing is decoded here: each thumbnail is made by
 * rubraview_thumbs.exe, a process of its own that does only that and ends (thumbs_wire.h). It is given the file's bytes,
 * never a path: low integrity, no privileges, a job that limits its memory, lets it start nothing and ends it with this
 * process or when it takes too long.
 */
#define COBJMACROS
#include "rubraview/xthumb.h"
#include "rubraview/pal/pal_wide.h"
#include "thumbs_wire.h"
#include <initguid.h>
#include <windows.h>
#include <shlobj.h>
#include <propsys.h>
#include <thumbcache.h>

#ifndef PROC_THREAD_ATTRIBUTE_JOB_LIST
#define PROC_THREAD_ATTRIBUTE_JOB_LIST 0x0002000D   /* in the job from its first moment (Windows 10) */
#endif

#define PATIENCE_MS  4000u                  /* the EXE stops itself at 2 s; a decoder that hangs is ended here */
#define JOB_MEMORY   ((SIZE_T)512 << 20)

static LONG live;   /* objects and locks: DllCanUnloadNow */
static HMODULE self;

DEFINE_GUID(CLSID_RUBRAVIEW_THUMBS, 0xD5EC3D0D, 0xECDC, 0x4DFD, 0xA6, 0xC4, 0x2F, 0x88, 0x52, 0x44, 0x2F, 0x47);   /* RUBRAVIEW_XTHUMB_CLSID */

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

/* Our own token with no privilege but the one every process has, at low integrity. */
static HANDLE low_token(void) {
    HANDLE mine = NULL, low = NULL;
    SID_IDENTIFIER_AUTHORITY label = SECURITY_MANDATORY_LABEL_AUTHORITY;
    PSID sid = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ASSIGN_PRIMARY | TOKEN_ADJUST_DEFAULT, &mine)) return NULL;
    bool ok = CreateRestrictedToken(mine, DISABLE_MAX_PRIVILEGE, 0, NULL, 0, NULL, 0, NULL, &low) &&
              AllocateAndInitializeSid(&label, 1, SECURITY_MANDATORY_LOW_RID, 0, 0, 0, 0, 0, 0, 0, &sid);
    if (ok) {
        TOKEN_MANDATORY_LABEL l = { .Label = { .Sid = sid, .Attributes = SE_GROUP_INTEGRITY } };
        ok = SetTokenInformation(low, TokenIntegrityLevel, &l, (DWORD)(sizeof l + GetLengthSid(sid)));
    }
    if (sid) FreeSid(sid);
    CloseHandle(mine);
    if (!ok && low) { CloseHandle(low); low = NULL; }
    return low;
}

static HANDLE limits(void) {
    HANDLE job = CreateJobObjectW(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION j = { .ProcessMemoryLimit = JOB_MEMORY };
    j.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_PROCESS_MEMORY |
                                         JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
    j.BasicLimitInformation.ActiveProcessLimit = 1;
    if (job && !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &j, sizeof j)) { CloseHandle(job); job = NULL; }
    return job;
}

/* A number after the command line's end. */
static void add_number(wchar_t *line, size_t cap, uint64_t v) {
    wchar_t d[24];
    int i = 23;
    d[23] = 0;
    do { d[--i] = (wchar_t)(L'0' + v % 10); v /= 10; } while (v);
    d[--i] = L' ';
    (void)rubraview_wcat(line, cap, d + i);
}

/* The EXE beside this DLL, started in `job` with its two pipe ends and no other handle of ours. */
static bool start(HANDLE job, HANDLE in, HANDLE out, uint64_t size, UINT side) {
    wchar_t exe[MAX_PATH * 2], line[MAX_PATH * 2 + 160];
    DWORD n = GetModuleFileNameW(self, exe, MAX_PATH * 2);
    if (n == 0 || n >= MAX_PATH * 2) return false;
    wchar_t *slash = rubraview_wrchr(exe, L'\\');
    if (!slash) return false;
    slash[1] = 0;
    if (!rubraview_wcat_a(exe, L"rubraview_thumbs.exe")) return false;
    (void)rubraview_wcopy_a(line, L"\"");
    (void)rubraview_wcat_a(line, exe);
    (void)rubraview_wcat_a(line, L"\"");
    add_number(line, MAX_PATH * 2 + 160, (uint64_t)(uintptr_t)in);
    add_number(line, MAX_PATH * 2 + 160, (uint64_t)(uintptr_t)out);
    add_number(line, MAX_PATH * 2 + 160, size);
    add_number(line, MAX_PATH * 2 + 160, side);
    alignas(max_align_t) uint8_t room[256];
    SIZE_T need = sizeof room;
    LPPROC_THREAD_ATTRIBUTE_LIST list = (LPPROC_THREAD_ATTRIBUTE_LIST)(void *)room;
    if (!InitializeProcThreadAttributeList(list, 2, 0, &need)) return false;
    HANDLE give[2] = { in, out };
    HANDLE token = low_token();
    PROCESS_INFORMATION pi = { 0 };
    STARTUPINFOEXW si = { .StartupInfo = { .cb = sizeof si }, .lpAttributeList = list };
    bool ok = token && UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, give, sizeof give, NULL, NULL) &&
              UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof job, NULL, NULL) &&
              CreateProcessAsUserW(token, exe, line, NULL, NULL, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                                   NULL, NULL, &si.StartupInfo, &pi);
    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    DeleteProcThreadAttributeList(list);
    if (token) CloseHandle(token);
    return ok;
}

static bool answer_read(IStream *s, HANDLE to, const thumbs_say_t *ask, uint8_t *part) {
    uint32_t have = 0;
    LARGE_INTEGER at = { .QuadPart = (LONGLONG)ask->at };
    if (ask->n > THUMBS_PART) return false;
    if (FAILED(IStream_Seek(s, at, STREAM_SEEK_SET, NULL))) have = UINT32_MAX;
    while (have < ask->n) {   /* a stream may give less than asked */
        ULONG got = 0;
        HRESULT hr = IStream_Read(s, part + have, ask->n - have, &got);
        if (FAILED(hr) || got > ask->n - have) { have = UINT32_MAX; break; }
        if (got == 0) break;
        have += got;
    }
    return put_all(to, &have, sizeof have) && (have == UINT32_MAX || put_all(to, part, have));
}

static void CALLBACK too_long(void *job, BOOLEAN fired) { (void)fired; TerminateJobObject((HANDLE)job, 1); }

typedef enum made { MADE, MADE_NONE, MADE_ENDED } made_t;   /* ENDED: the EXE went before it said anything */

static made_t make(IStream *s, uint64_t size, UINT side, HBITMAP *out, WTS_ALPHATYPE *alpha) {
    SECURITY_ATTRIBUTES share = { .nLength = sizeof share, .bInheritHandle = TRUE };
    HANDLE in_r = NULL, in_w = NULL, out_r = NULL, out_w = NULL, timer = NULL, job = limits();
    uint8_t *part = HeapAlloc(GetProcessHeap(), 0, THUMBS_PART);
    made_t made = MADE_NONE;
    bool ok = job && part && CreatePipe(&in_r, &in_w, &share, THUMBS_PART) && CreatePipe(&out_r, &out_w, &share, THUMBS_PART) &&
              SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0) && SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0) &&
              start(job, in_r, out_w, size, side);
    if (in_r) CloseHandle(in_r);
    if (out_w) CloseHandle(out_w);
    ULONGLONG t0 = GetTickCount64();
    if (ok) ok = CreateTimerQueueTimer(&timer, NULL, too_long, job, PATIENCE_MS, 0, WT_EXECUTEONLYONCE);
    while (ok) {
        thumbs_say_t say;
        if (!get_all(out_r, &say, sizeof say)) { made = GetTickCount64() - t0 < PATIENCE_MS - 500 ? MADE_ENDED : MADE_NONE; break; }
        if (say.what == THUMBS_READ && answer_read(s, in_w, &say, part)) continue;
        if (say.what == THUMBS_READ) { made = MADE_ENDED; break; }
        if (say.what != THUMBS_PIXELS || say.w == 0 || say.h == 0 || say.w > side || say.h > side) break;
        BITMAPINFO bi = { .bmiHeader = { .biSize = sizeof(BITMAPINFOHEADER), .biWidth = (LONG)say.w, .biHeight = -(LONG)say.h, .biPlanes = 1,
                                         .biBitCount = 32, .biCompression = BI_RGB } };
        void *bits = NULL;
        HBITMAP bmp = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (bmp && bits && get_all(out_r, bits, (size_t)say.w * say.h * 4)) {
            *out = bmp;
            *alpha = say.n ? WTSAT_ARGB : WTSAT_RGB;
            made = MADE;
        } else if (bmp) { DeleteObject(bmp); made = MADE_ENDED; }
        break;
    }
    if (timer) DeleteTimerQueueTimer(NULL, timer, INVALID_HANDLE_VALUE);
    if (job) { TerminateJobObject(job, 0); CloseHandle(job); }
    if (in_w) CloseHandle(in_w);
    if (out_r) CloseHandle(out_r);
    if (part) HeapFree(GetProcessHeap(), 0, part);
    return made;
}

/* ---- the object ---- */

typedef struct provider {
    IInitializeWithStream init;
    IThumbnailProvider    thumb;
    LONG                  refs;
    IStream              *stream;
} provider_t;

static provider_t *of_thumb(IThumbnailProvider *p) { return (provider_t *)(void *)((char *)p - offsetof(provider_t, thumb)); }

static HRESULT p_query(provider_t *p, REFIID iid, void **out) {
    if (!out) return E_POINTER;
    *out = NULL;
    if (IsEqualIID(iid, &IID_IUnknown) || IsEqualIID(iid, &IID_IInitializeWithStream)) *out = &p->init;
    else if (IsEqualIID(iid, &IID_IThumbnailProvider)) *out = &p->thumb;
    else return E_NOINTERFACE;
    InterlockedIncrement(&p->refs);
    return S_OK;
}
static ULONG p_release(provider_t *p) {
    LONG n = InterlockedDecrement(&p->refs);
    if (n == 0) {
        if (p->stream) IStream_Release(p->stream);
        HeapFree(GetProcessHeap(), 0, p);
        InterlockedDecrement(&live);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE i_query(IInitializeWithStream *t, REFIID iid, void **out) { return p_query((provider_t *)(void *)t, iid, out); }
static ULONG STDMETHODCALLTYPE i_addref(IInitializeWithStream *t) { return (ULONG)InterlockedIncrement(&((provider_t *)(void *)t)->refs); }
static ULONG STDMETHODCALLTYPE i_release(IInitializeWithStream *t) { return p_release((provider_t *)(void *)t); }
static HRESULT STDMETHODCALLTYPE i_init(IInitializeWithStream *t, IStream *s, DWORD mode) {
    (void)mode;
    provider_t *p = (provider_t *)(void *)t;
    if (!s) return E_INVALIDARG;
    if (p->stream) return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);
    IStream_AddRef(s);
    p->stream = s;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE t_query(IThumbnailProvider *t, REFIID iid, void **out) { return p_query(of_thumb(t), iid, out); }
static ULONG STDMETHODCALLTYPE t_addref(IThumbnailProvider *t) { return (ULONG)InterlockedIncrement(&of_thumb(t)->refs); }
static ULONG STDMETHODCALLTYPE t_release(IThumbnailProvider *t) { return p_release(of_thumb(t)); }

static HRESULT STDMETHODCALLTYPE t_get(IThumbnailProvider *t, UINT side, HBITMAP *out, WTS_ALPHATYPE *alpha) {
    provider_t *p = of_thumb(t);
    if (!out || !alpha) return E_POINTER;
    *out = NULL;
    *alpha = WTSAT_UNKNOWN;
    if (!p->stream || side == 0) return E_FAIL;
    if (side > THUMBS_SIDE) side = THUMBS_SIDE;
    STATSTG st = { 0 };
    if (FAILED(IStream_Stat(p->stream, &st, STATFLAG_NONAME))) return E_FAIL;
    made_t made = make(p->stream, st.cbSize.QuadPart, side, out, alpha);
    if (made == MADE_ENDED) made = make(p->stream, st.cbSize.QuadPart, side, out, alpha);   /* ended from outside: once more */
    return made == MADE ? S_OK : E_FAIL;
}

static const IInitializeWithStreamVtbl i_vtbl = { i_query, i_addref, i_release, i_init };
static const IThumbnailProviderVtbl t_vtbl = { t_query, t_addref, t_release, t_get };

/* ---- the class factory: one for the DLL's life ---- */

static HRESULT STDMETHODCALLTYPE f_query(IClassFactory *f, REFIID iid, void **out) {
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualIID(iid, &IID_IUnknown) && !IsEqualIID(iid, &IID_IClassFactory)) return E_NOINTERFACE;
    InterlockedIncrement(&live);
    *out = f;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE f_addref(IClassFactory *f) { (void)f; InterlockedIncrement(&live); return 2; }
static ULONG STDMETHODCALLTYPE f_release(IClassFactory *f) { (void)f; InterlockedDecrement(&live); return 1; }
static HRESULT STDMETHODCALLTYPE f_create(IClassFactory *f, IUnknown *outer, REFIID iid, void **out) {
    (void)f;
    if (!out) return E_POINTER;
    *out = NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    provider_t *p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *p);
    if (!p) return E_OUTOFMEMORY;
    p->init.lpVtbl = (IInitializeWithStreamVtbl *)&i_vtbl;
    p->thumb.lpVtbl = (IThumbnailProviderVtbl *)&t_vtbl;
    p->refs = 1;
    InterlockedIncrement(&live);
    HRESULT hr = p_query(p, iid, out);
    p_release(p);
    return hr;
}
static HRESULT STDMETHODCALLTYPE f_lock(IClassFactory *f, BOOL lock) {
    (void)f;
    if (lock) InterlockedIncrement(&live);
    else InterlockedDecrement(&live);
    return S_OK;
}
static const IClassFactoryVtbl f_vtbl = { f_query, f_addref, f_release, f_create, f_lock };
static IClassFactory factory = { (IClassFactoryVtbl *)&f_vtbl };

STDAPI DllGetClassObject(REFCLSID clsid, REFIID iid, void **out) {
    if (!out) return E_POINTER;
    *out = NULL;
    return IsEqualCLSID(clsid, &CLSID_RUBRAVIEW_THUMBS) ? f_query(&factory, iid, out) : CLASS_E_CLASSNOTAVAILABLE;
}
STDAPI DllCanUnloadNow(void) { return live == 0 ? S_OK : S_FALSE; }
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        self = inst;
        DisableThreadLibraryCalls(inst);
    }
    return TRUE;
}
