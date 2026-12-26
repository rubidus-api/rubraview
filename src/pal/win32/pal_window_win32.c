#ifdef _WIN32
#include "rubraview/pal/pal_wide.h"
#include "rubraview/core.h"
#include <windows.h>
#include <math.h>
#include <limits.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <ole2.h>
#include <windowsx.h>
#include <imm.h>
#include <dwmapi.h>
#include <string.h>
#include <stdlib.h>
#include <wctype.h>
#include "rubraview/stream.h"
#include "rubraview/ui_chrome.h"
#include "rubraview/pal/pal_window.h"
#include "rubraview/pal/pal_time.h"
#include "rubraview/path.h"
#include "rubraview/filemanage.h"
#include "rubraview/audio_exts.h"
#include "rubraview/pal/pal_shellverbs.h"

#define RUBRAVIEW_WINDOW_CLASS L"Rubraview_MainWindow_Class"
#define EVENT_QUEUE_CAPACITY 128
#define FRAMELESS_RESIZE_BORDER 6 /* §3.21.1: invisible resize band, in physical pixels */

/* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 and
   SetProcessDpiAwarenessContext need Windows 10 1703+, so they are bound
   at run time rather than link time: the executable must still start on
   older systems, just without per-monitor V2 scaling. */
#ifndef DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 ((HANDLE)-4)
#endif

typedef BOOL (WINAPI *set_process_dpi_awareness_context_fn)(HANDLE);
typedef UINT (WINAPI *get_dpi_for_window_fn)(HWND);

/* D-86: requests handed over by other launches, in the order they came.
   One list for the process, whichever of its windows the message found;
   the main thread writes and reads it. */
#define IPC_REQUEST 2u
#define IPC_REQUEST_MAX 1024
#define IPC_CHOOSE 3u   /* RV-314: a choosing process's answer */
#define IPC_CHOOSE_MAX 16
static char  *g_chosen[IPC_CHOOSE_MAX];
static size_t g_chosen_sizes[IPC_CHOOSE_MAX], g_chosen_count;
static char  *g_requests[IPC_REQUEST_MAX];
static size_t g_request_sizes[IPC_REQUEST_MAX];
static size_t g_request_count;
/* D-105: posted to every other viewer's main window when this one wrote
   its settings; an application message, as only our own class is sent it. */
#define IPC_CONFIG_CHANGED (WM_APP + 0x2C4)
static volatile int g_config_changed;   /* bit 0: the settings, bit 1: the keys */
static volatile int g_system_colours_changed;   /* RV-375: Windows' apps switched light or dark */
static BOOL g_dark_frames = TRUE;   /* RV-375: the frames of this process's windows, as the theme's base (Dark at first) */

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
static void frame_dark(HWND hwnd) {
    (void)DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &g_dark_frames, sizeof g_dark_frames);
}

struct rubraview_window {
    HWND hwnd;
    bool frameless;
    bool should_close;
    bool owned;             /* §3.22: a window belonging to another; its end is not the program's */
    bool stands_alone;      /* RV-272: no owner, and its end is not the program's either */
    bool tool;              /* RFC-0002 Q6: a detached toolbox */
    bool cursor_visible;
    int cursor_shape;      /* RV-137: an area is being chosen on the picture */   /* 1.25.0: rubraview_cursor_shape_t */
    bool fullscreen;
    bool tracking_leave;    /* TrackMouseEvent asked for WM_MOUSELEAVE */
    int32_t width, height;
    double dpi_scale;

    /* Placement saved when entering fullscreen, restored on exit. */
    WINDOWPLACEMENT saved_placement;
    LONG saved_style;
    LONG saved_ex_style;

    /* §3.6.5: WM_GESTURE reports absolute values, so the previous
       sample is kept to turn them into per-message deltas. */
    ULONGLONG last_zoom_distance;
    POINT     last_pan_point;
    bool      gesture_in_progress;

    /* K5: the IME context this window was born with, taken off it so the
       shortcuts work in Hangul mode. */
    HIMC      saved_imc;
    bool      text_input;      /* a text field is open: the IME is attached */
    bool      drop_held;       /* R432: the key that opened the field is still down; its repeats are not typed */
    WCHAR     high_surrogate;  /* the first half of a character WM_CHAR split in two */

    /* §3.19: the dropped or handed-over paths of the event polled last:
       the app reads them after the poll. Those of events still in the
       queue belong to them. */
    proven_u8str_view_t *given;
    size_t given_count;
    struct rv_drop_target *drop_target;   /* §3.19.2: the OLE drop target, when registered */
    unsigned drop_serial;                 /* one temporary folder per drop of virtual files */
    bool own_drop_on, own_drop_taken;     /* RV-227: our own drag taken on the basket button only */
    double own_drop_x, own_drop_y, own_drop_w, own_drop_h;
    rubraview_own_drop_hit_fn own_hit;   /* RV-286: a folder of the open-file screen */
    void *own_hit_ctx;
    bool own_point_taken, own_point_copy;
    double own_point_x, own_point_y;

    rubraview_window_event_t queue[EVENT_QUEUE_CAPACITY];
    size_t queue_head;
    size_t queue_count;

    get_dpi_for_window_fn get_dpi_for_window;
};

/* Paths from outside, gathered one by one, then given to an event. */
typedef struct path_list { proven_u8str_view_t *at; size_t count, cap; } path_list_t;

static void paths_free(proven_u8str_view_t *paths, size_t count) {
    for (size_t i = 0; i < count; ++i) rubraview_free((void *)(uintptr_t)paths[i].ptr);
    rubraview_free(paths);
}

/* `text` (`size` bytes, no NUL needed) kept; what there is no memory for is left out. */
static void path_list_add(path_list_t *l, const char *text, size_t size) {
    if (size == 0) return;
    char *copy = rubraview_strndup_view(rubraview_bytes_view(text, size));
    if (!copy) return;
    proven_u8str_view_t *more = rubraview_grow(l->at, &l->cap, l->count + 1, 16, sizeof *more);
    if (!more) { rubraview_free(copy); return; }
    l->at = more;
    l->at[l->count++] = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)copy, .size = size };
}

static void path_list_add_wide(path_list_t *l, const WCHAR *wide) {
    int need = WideCharToMultiByte(CP_UTF8, 0, wide, -1, NULL, 0, NULL, NULL);
    char *text = need > 1 ? rubraview_alloc((size_t)need) : NULL;
    if (text && WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, need, NULL, NULL) > 1) path_list_add(l, text, (size_t)need - 1);
    rubraview_free(text);
}

/* Every file of a drop, however many and however long their paths. */
static void path_list_add_hdrop(path_list_t *l, HDROP drop) {
    UINT dropped = DragQueryFileW(drop, 0xFFFFFFFFu, NULL, 0);
    for (UINT i = 0; i < dropped; ++i) {
        UINT len = DragQueryFileW(drop, i, NULL, 0);
        WCHAR *wide = len > 0 && len < 32768 ? rubraview_malloc_product((size_t)len + 1, sizeof *wide, 1) : NULL;
        if (wide && DragQueryFileW(drop, i, wide, len + 1) != 0) path_list_add_wide(l, wide);
        rubraview_free(wide);
    }
}

static bool event_gives_paths(const rubraview_window_event_t *e) {
    return e->kind == RUBRAVIEW_WINDOW_EVENT_DROP || e->kind == RUBRAVIEW_WINDOW_EVENT_OPEN_REQUEST;
}

static void queue_push(struct rubraview_window *w, rubraview_window_event_t event) {
    if (w->queue_count == EVENT_QUEUE_CAPACITY) {
        /* Drop the oldest event rather than the newest: a stale mouse
           move matters less than the close or resize behind it. */
        if (event_gives_paths(&w->queue[w->queue_head])) paths_free(w->queue[w->queue_head].drop.paths, w->queue[w->queue_head].drop.count);
        w->queue_head = (w->queue_head + 1) % EVENT_QUEUE_CAPACITY;
        w->queue_count--;
    }
    size_t tail = (w->queue_head + w->queue_count) % EVENT_QUEUE_CAPACITY;
    w->queue[tail] = event;
    w->queue_count++;
}

static uint32_t current_modifiers(void) {
    uint32_t mods = 0;
    if (GetKeyState(VK_SHIFT) & 0x8000) mods |= RUBRAVIEW_MOD_SHIFT;
    if (GetKeyState(VK_CONTROL) & 0x8000) mods |= RUBRAVIEW_MOD_CTRL;
    if (GetKeyState(VK_MENU) & 0x8000) mods |= RUBRAVIEW_MOD_ALT;
    return mods;
}

/* Maps a Win32 virtual-key code to the symbolic name keymap.ini uses
   (§3.7.5), so the application dispatches through rubraview_keymap and
   never sees a VK code. Returns NULL for keys with no symbolic name. */
static const char *vk_to_key_name(WPARAM vk) {
    /* Distinct string literals, not a shared mutable buffer: an event
       sitting in the queue keeps pointing at a valid name even after
       later key presses arrive. */
    static const char *const LETTERS[26] = {
        "A","B","C","D","E","F","G","H","I","J","K","L","M",
        "N","O","P","Q","R","S","T","U","V","W","X","Y","Z",
    };
    static const char *const DIGITS[10] = {
        "0","1","2","3","4","5","6","7","8","9",
    };

    if (vk >= 'A' && vk <= 'Z') return LETTERS[vk - 'A'];
    if (vk >= '0' && vk <= '9') return DIGITS[vk - '0'];

    switch (vk) {
        case VK_LEFT:      return "Left";
        case VK_RIGHT:     return "Right";
        case VK_UP:        return "Up";
        case VK_DOWN:      return "Down";
        case VK_PRIOR:     return "PageUp";
        case VK_NEXT:      return "PageDown";
        case VK_HOME:      return "Home";
        case VK_END:       return "End";
        case VK_SPACE:     return "Space";
        case VK_RETURN:    return "Enter";
        case VK_ESCAPE:    return "Escape";
        case VK_TAB:       return "Tab";
        case VK_BACK:      return "Backspace";
        case VK_DELETE:    return "Delete";
        case VK_INSERT:    return "Insert";
        case VK_OEM_PERIOD: return "Period";
        case VK_OEM_COMMA:  return "Comma";
        case VK_OEM_4:      return "BracketLeft";
        case VK_OEM_6:      return "BracketRight";
        case VK_OEM_5:      return "Backslash";
        case VK_OEM_PLUS:   return "Plus";
        case VK_OEM_MINUS:  return "Minus";
        case VK_ADD:        return "Plus";
        case VK_SUBTRACT:   return "Minus";
        case VK_F1:  return "F1";
        case VK_F2:  return "F2";
        case VK_F3:  return "F3";
        case VK_F4:  return "F4";
        case VK_F5:  return "F5";
        /* F6–F9 had no name, so a key pressed to rebind (D-14) arrived
           as nothing at all. */
        case VK_F6:  return "F6";
        case VK_F7:  return "F7";
        case VK_F8:  return "F8";
        case VK_F9:  return "F9";
        case VK_OEM_1: return "Semicolon";
        case VK_OEM_2: return "Slash";
        case VK_OEM_3: return "Backquote";
        case VK_OEM_7: return "Quote";
        case VK_NUMPAD0: return "Numpad0";
        case VK_NUMPAD1: return "Numpad1";
        case VK_NUMPAD2: return "Numpad2";
        case VK_NUMPAD3: return "Numpad3";
        case VK_NUMPAD4: return "Numpad4";
        case VK_NUMPAD5: return "Numpad5";
        case VK_NUMPAD6: return "Numpad6";
        case VK_NUMPAD7: return "Numpad7";
        case VK_NUMPAD8: return "Numpad8";
        case VK_NUMPAD9: return "Numpad9";
        case VK_F10: return "F10";
        case VK_F11: return "F11";
        case VK_F12: return "F12";
        default:     return NULL;
    }
}

static void update_dpi_scale(struct rubraview_window *w) {
    if (w->get_dpi_for_window) {
        UINT dpi = w->get_dpi_for_window(w->hwnd);
        if (dpi > 0) {
            w->dpi_scale = (double)dpi / 96.0;
            return;
        }
    }
    w->dpi_scale = 1.0;
}

/* Files dropped on the window. */
static LRESULT wm_drop(struct rubraview_window *w, HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    (void)msg;
    (void)lparam;
    (void)hwnd;
    /* §3.19.2. The paths are copied out here because the drop
       handle must be freed before returning. */
    HDROP drop = (HDROP)wparam;
    rubraview_window_event_t event = { .kind = RUBRAVIEW_WINDOW_EVENT_DROP };
    POINT at;
    if (DragQueryPoint(drop, &at)) {
        event.drop.has_point = true;
        event.drop.x = (double)at.x;
        event.drop.y = (double)at.y;
    }
    path_list_t got = { 0 };
    path_list_add_hdrop(&got, drop);
    event.drop.paths = got.at;
    event.drop.count = got.count;
    DragFinish(drop);

    if (event.drop.count > 0) queue_push(w, event);
    return 0;
}

/* What another launch hands over: its command line. */
static LRESULT wm_copydata(struct rubraview_window *w, HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    (void)msg;
    (void)wparam;
    /* §3.19.1: the second instance sent us its file and exited. */
    COPYDATASTRUCT *data = (COPYDATASTRUCT*)lparam;
    if (!data || !data->lpData || data->cbData == 0) return TRUE;

    if (data->dwData == IPC_CHOOSE) {   /* RV-314: kept until the viewer's pump takes it */
        char *copy = g_chosen_count < IPC_CHOOSE_MAX ? (char*)rubraview_alloc(data->cbData) : NULL;
        if (copy) {
            proven_sys_mem_copy(copy, data->lpData, data->cbData);
            g_chosen[g_chosen_count] = copy;
            g_chosen_sizes[g_chosen_count++] = data->cbData;
        }
        return TRUE;
    }
    if (data->dwData == IPC_REQUEST) {
        /* D-86: a verb and its files, kept until the viewer asks. */
        char *copy = g_request_count < IPC_REQUEST_MAX ? (char*)rubraview_alloc(data->cbData) : NULL;
        if (copy) {
            proven_sys_mem_copy(copy, data->lpData, data->cbData);
            g_requests[g_request_count] = copy;
            g_request_sizes[g_request_count++] = data->cbData;
        }
        return TRUE;
    }

    const char *text = data->lpData;
    size_t length = 0;
    while (length < data->cbData && text[length]) length++;
    path_list_t got = { 0 };
    path_list_add(&got, text, length);
    if (got.count == 0) { rubraview_free(got.at); return TRUE; }
    rubraview_window_event_t event = { .kind = RUBRAVIEW_WINDOW_EVENT_OPEN_REQUEST };
    event.drop.paths = got.at;
    event.drop.count = got.count;
    queue_push(w, event);

    /* Bring this window forward: the reader asked for the file
       by launching the program again, and it must not be
       answered by a window they cannot see. */
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
    return TRUE;
}

/* The frameless window's client area is the whole of it. */
static LRESULT wm_nccalcsize(struct rubraview_window *w, HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    /* §3.21.1: returning 0 with wParam TRUE gives the client area
       the entire window rectangle — no caption, no borders, so
       100% of the pixels belong to the Direct2D canvas. */
    if (w->frameless && wparam == TRUE) {
        /* Maximized, Windows makes the window larger than the screen by its frame on every
           side; with no frame to take it, that was canvas off the screen — at 100 % the
           picture's edges were cut, at 90 % they showed (owner, 2026-10-14). The client is
           the monitor's work area then. Full screen places itself and is left alone. */
        if (IsZoomed(hwnd) && !w->fullscreen) {
            /* RV-295 (owner, 2026-11-16: "다른 모니터로 드래그해서 상단에 올리면 ... 테두리만 그 모니터에 최대화되어
               보이고 그 내용물은 비어있고"): the monitor is the one the window is going to, read from the rectangle
               Windows proposes — MonitorFromWindow named the one it was leaving, so a window snapped onto another
               monitor got a client on the old one, outside itself, and nothing of it showed. The client is the
               proposed rectangle cut to that monitor's work area. */
            NCCALCSIZE_PARAMS *params = (NCCALCSIZE_PARAMS*)lparam;
            MONITORINFO mi = { .cbSize = sizeof(mi) };
            RECT proposed = params->rgrc[0], inside;
            if (GetMonitorInfoW(MonitorFromRect(&proposed, MONITOR_DEFAULTTONEAREST), &mi))
                params->rgrc[0] = IntersectRect(&inside, &proposed, &mi.rcWork) ? inside : mi.rcWork;
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

/* Which edge of the frameless window the pointer is on. */
static LRESULT wm_nchittest(struct rubraview_window *w, HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (w->frameless && !w->fullscreen) {
        /* §3.21.1: with no visible border, the resize bands must
           still be hit-testable. */
        POINT pt = { GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        RECT rc;
        GetWindowRect(hwnd, &rc);

        bool left = pt.x < rc.left + FRAMELESS_RESIZE_BORDER;
        bool right = pt.x >= rc.right - FRAMELESS_RESIZE_BORDER;
        bool top = pt.y < rc.top + FRAMELESS_RESIZE_BORDER;
        bool bottom = pt.y >= rc.bottom - FRAMELESS_RESIZE_BORDER;

        if (top && left) return HTTOPLEFT;
        if (top && right) return HTTOPRIGHT;
        if (bottom && left) return HTBOTTOMLEFT;
        if (bottom && right) return HTBOTTOMRIGHT;
        if (left) return HTLEFT;
        if (right) return HTRIGHT;
        if (top) return HTTOP;
        if (bottom) return HTBOTTOM;
        return HTCLIENT;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

/* How large and how small the window may be. */
static LRESULT wm_minmax(struct rubraview_window *w, HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    /* §3.21.1: a maximized borderless window must stop at the
       work area so it does not cover the taskbar. Fullscreen
       (which intentionally covers it) bypasses this. */
    if (w->frameless && !w->fullscreen) {
        HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = { .cbSize = sizeof(mi) };
        if (GetMonitorInfoW(monitor, &mi)) {
            MINMAXINFO *mmi = (MINMAXINFO*)lparam;
            mmi->ptMaxPosition.x = mi.rcWork.left - mi.rcMonitor.left;
            mmi->ptMaxPosition.y = mi.rcWork.top - mi.rcMonitor.top;
            mmi->ptMaxSize.x = mi.rcWork.right - mi.rcWork.left;
            mmi->ptMaxSize.y = mi.rcWork.bottom - mi.rcWork.top;
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

/* A key pressed. */
static LRESULT wm_key(struct rubraview_window *w, HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    /* RFC-0003 K5: with a Korean IME in Hangul mode, every letter
       key arrives as VK_PROCESSKEY — the IME took it to compose
       with, and `F` stopped meaning fullscreen. The key the reader
       actually pressed is still there to be asked for, so the
       shortcuts work in either mode. */
    WPARAM key = wparam;
    /* A text field is open and the IME is using this key (a jamo,
       or Backspace inside a syllable): it is the IME's, and
       handing it on as a key too would delete a letter twice. */
    if (key == VK_PROCESSKEY && w->text_input) return 0;
    if (key == VK_PROCESSKEY) {
        UINT real = ImmGetVirtualKey(hwnd);
        if (real != 0 && real != VK_PROCESSKEY) key = (WPARAM)real;
    }
    const char *name = vk_to_key_name(key);
    if (name) {
        rubraview_window_event_t e = { .kind = RUBRAVIEW_WINDOW_EVENT_KEY_DOWN };
        e.key.combo.modifiers = current_modifiers();
        e.key.repeat = (lparam & (1 << 30)) != 0;
        e.key.combo.key_name = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)name, .size = proven_cstr_len(name) };
        queue_push(w, e);
    }
    if (msg == WM_SYSKEYDOWN) return DefWindowProcW(hwnd, msg, wparam, lparam); /* let Alt+F4 and friends reach DefWindowProc */
    return 0;
}

/* A letter typed. */
static LRESULT wm_char(struct rubraview_window *w, HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    (void)msg;
    (void)hwnd;
    if (!w->text_input) return 0;
    if (w->drop_held) {   /* bit 30: the key was down already, an auto-repeat of the key that opened the field */
        if (lparam & (1 << 30)) return 0;
        w->drop_held = false;
    }
    WCHAR unit = (WCHAR)wparam;
    WCHAR pair[2] = { unit, 0 };
    int units = 1;
    if (unit >= 0xD800 && unit <= 0xDBFF) { w->high_surrogate = unit; return 0; }
    if (unit >= 0xDC00 && unit <= 0xDFFF) {
        if (!w->high_surrogate) return 0;
        pair[0] = w->high_surrogate;
        pair[1] = unit;
        units = 2;
    }
    w->high_surrogate = 0;
    if (units == 1 && (unit < 0x20 || unit == 0x7F)) return 0;   /* Enter, Backspace, Esc come as keys */
    rubraview_window_event_t e = { .kind = RUBRAVIEW_WINDOW_EVENT_TEXT };
    int n = WideCharToMultiByte(CP_UTF8, 0, pair, units, e.text.utf8, (int)sizeof(e.text.utf8) - 1, NULL, NULL);
    if (n > 0) { e.text.length = (size_t)n; queue_push(w, e); }
    return 0;
}

/* What an input method has so far, and what it settled on. */
static LRESULT wm_ime_composition(struct rubraview_window *w, HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (!w->text_input) return DefWindowProcW(hwnd, msg, wparam, lparam);
    HIMC imc = ImmGetContext(hwnd);
    if (!imc) return DefWindowProcW(hwnd, msg, wparam, lparam);
    /* The finished part first, then what is still being built. */
    static const DWORD PARTS[2] = { GCS_RESULTSTR, GCS_COMPSTR };
    for (int p = 0; p < 2; ++p) {
        if (!(lparam & (LPARAM)PARTS[p]) && !(p == 1 && (lparam & (LPARAM)GCS_RESULTSTR))) continue;
        WCHAR wide[32];
        LONG bytes = ImmGetCompositionStringW(imc, PARTS[p], wide, sizeof(wide));
        int units = bytes > 0 ? (int)(bytes / (LONG)sizeof(WCHAR)) : 0;
        rubraview_window_event_t e = { .kind = p == 0 ? RUBRAVIEW_WINDOW_EVENT_TEXT : RUBRAVIEW_WINDOW_EVENT_COMPOSITION };
        int n = units > 0 ? WideCharToMultiByte(CP_UTF8, 0, wide, units, e.text.utf8, (int)sizeof(e.text.utf8) - 1, NULL, NULL) : 0;
        e.text.length = n > 0 ? (size_t)n : 0;
        if (p == 0 && e.text.length == 0) continue;
        queue_push(w, e);
    }
    ImmReleaseContext(hwnd, imc);
    return 0;   /* handled: no WM_IME_CHAR, so the text does not come twice */
}

/* The pointer moved, a button pressed or let go. */
static LRESULT wm_mouse(struct rubraview_window *w, HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    (void)wparam;
    rubraview_window_event_t e = {0};
    switch (msg) {
        case WM_MOUSEMOVE: e.kind = RUBRAVIEW_WINDOW_EVENT_MOUSE_MOVE; break;
        case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN:
            e.kind = RUBRAVIEW_WINDOW_EVENT_MOUSE_DOWN; break;
        default: e.kind = RUBRAVIEW_WINDOW_EVENT_MOUSE_UP; break;
    }
    switch (msg) {
        case WM_RBUTTONDOWN: case WM_RBUTTONUP: e.mouse.button = RUBRAVIEW_MOUSE_RIGHT; break;
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: e.mouse.button = RUBRAVIEW_MOUSE_MIDDLE; break;
        default: e.mouse.button = RUBRAVIEW_MOUSE_LEFT; break;
    }
    e.mouse.x = (double)GET_X_LPARAM(lparam);
    e.mouse.y = (double)GET_Y_LPARAM(lparam);
    e.mouse.modifiers = current_modifiers();
    queue_push(w, e);
    /* Keep hearing the pointer while a button is held, even past the
       window's edge: dragging the toolbox out is how it detaches
       (§3.6.1), and a drag let go outside must still end. */
    if (e.kind == RUBRAVIEW_WINDOW_EVENT_MOUSE_DOWN) SetCapture(hwnd);
    else if (e.kind == RUBRAVIEW_WINDOW_EVENT_MOUSE_UP && GetCapture() == hwnd) ReleaseCapture();
    /* Ask to hear when the pointer leaves: what shows only while it
       is near (the edge buttons) must go with it. */
    if (msg == WM_MOUSEMOVE && !w->tracking_leave) {
        TRACKMOUSEEVENT tme = { .cbSize = sizeof(tme), .dwFlags = TME_LEAVE, .hwndTrack = hwnd };
        w->tracking_leave = TrackMouseEvent(&tme) != FALSE;
    }
    return 0;
}

/* Two fingers apart, one drawn over the window. */
static LRESULT wm_gesture(struct rubraview_window *w, HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    GESTUREINFO gi = { .cbSize = sizeof(GESTUREINFO) };
    if (!GetGestureInfo((HGESTUREINFO)lparam, &gi)) return DefWindowProcW(hwnd, msg, wparam, lparam);

    POINT centre = { gi.ptsLocation.x, gi.ptsLocation.y };
    ScreenToClient(hwnd, &centre); /* gesture points arrive in screen space */

    switch (gi.dwID) {
        case GID_BEGIN:
            w->gesture_in_progress = true;
            w->last_zoom_distance = 0;
            w->last_pan_point = centre;
            break;

        case GID_END: {
            w->gesture_in_progress = false;
            w->last_zoom_distance = 0;
            rubraview_window_event_t e = { .kind = RUBRAVIEW_WINDOW_EVENT_GESTURE_END };
            e.gesture.scale_ratio = 1.0;
            e.gesture.center_x = (double)centre.x;
            e.gesture.center_y = (double)centre.y;
            queue_push(w, e);
            break;
        }

        case GID_ZOOM: {
            /* ullArguments carries the distance between the two
               fingers; the ratio against the previous sample is
               the zoom factor for this step. */
            if (w->last_zoom_distance != 0 && gi.ullArguments != 0) {
                rubraview_window_event_t e = { .kind = RUBRAVIEW_WINDOW_EVENT_GESTURE_ZOOM };
                e.gesture.scale_ratio = (double)gi.ullArguments / (double)w->last_zoom_distance;
                e.gesture.center_x = (double)centre.x;
                e.gesture.center_y = (double)centre.y;
                queue_push(w, e);
            }
            w->last_zoom_distance = gi.ullArguments;
            break;
        }

        case GID_PAN: {
            rubraview_window_event_t e = { .kind = RUBRAVIEW_WINDOW_EVENT_GESTURE_PAN };
            e.gesture.scale_ratio = 1.0;
            e.gesture.dx = (double)(centre.x - w->last_pan_point.x);
            e.gesture.dy = (double)(centre.y - w->last_pan_point.y);
            e.gesture.center_x = (double)centre.x;
            e.gesture.center_y = (double)centre.y;
            if (e.gesture.dx != 0.0 || e.gesture.dy != 0.0) queue_push(w, e);
            w->last_pan_point = centre;
            break;
        }

        default:
            break;
    }

    CloseGestureInfoHandle((HGESTUREINFO)lparam);
    return 0;
}

/* The pointer's shape. */
static LRESULT wm_setcursor(struct rubraview_window *w, HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    /* §3.2.5: hidden over this window's client area only. ShowCursor hid it over every
       window of the program, the settings window too, where moving it brought nothing back. */
    if (!w->cursor_visible && LOWORD(lparam) == HTCLIENT) { SetCursor(NULL); return TRUE; }
    if (w->cursor_shape != RUBRAVIEW_CURSOR_ARROW && LOWORD(lparam) == HTCLIENT) {
        LPCWSTR res = IDC_ARROW;
        switch (w->cursor_shape) {
            case RUBRAVIEW_CURSOR_CROSS:     res = IDC_CROSS; break;
            case RUBRAVIEW_CURSOR_SIZE_WE:   res = IDC_SIZEWE; break;
            case RUBRAVIEW_CURSOR_SIZE_NS:   res = IDC_SIZENS; break;
            case RUBRAVIEW_CURSOR_SIZE_NWSE: res = IDC_SIZENWSE; break;
            case RUBRAVIEW_CURSOR_SIZE_NESW: res = IDC_SIZENESW; break;
            case RUBRAVIEW_CURSOR_MOVE:      res = IDC_SIZEALL; break;
            default:                         res = IDC_ARROW; break;
        }
        SetCursor(LoadCursorW(NULL, res));
        return TRUE;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    struct rubraview_window *w = (struct rubraview_window*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    if (msg == WM_NCCREATE) {
        CREATESTRUCTW *cs = (CREATESTRUCTW*)lparam;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    if (!w) return DefWindowProcW(hwnd, msg, wparam, lparam);

    switch (msg) {
        case WM_DROPFILES: return wm_drop(w, hwnd, msg, wparam, lparam);
        case WM_SETTINGCHANGE:
            /* RV-375 (R405.9): Windows' apps switched light or dark; the viewer follows it when its theme is System. */
            if (lparam && rubraview_wcmp((const wchar_t *)lparam, L"ImmersiveColorSet") == 0) g_system_colours_changed = 1;
            break;

        case IPC_CONFIG_CHANGED:
            /* D-105: another viewer wrote settings.ini or keymap.ini. */
            g_config_changed |= wparam == 1 ? 2 : 1;
            return 0;

        case WM_COPYDATA: return wm_copydata(w, hwnd, msg, wparam, lparam);
        case WM_NCCALCSIZE: return wm_nccalcsize(w, hwnd, msg, wparam, lparam);
        case WM_NCHITTEST: return wm_nchittest(w, hwnd, msg, wparam, lparam);
        case WM_GETMINMAXINFO: return wm_minmax(w, hwnd, msg, wparam, lparam);
        case WM_SIZE: {
            w->width = (int32_t)LOWORD(lparam);
            w->height = (int32_t)HIWORD(lparam);
            rubraview_window_event_t e = { .kind = RUBRAVIEW_WINDOW_EVENT_RESIZE };
            e.resize.width = w->width;
            e.resize.height = w->height;
            queue_push(w, e);
            return 0;
        }

        case WM_DPICHANGED: {
            /* §4.2: adopt the suggested rectangle for the new monitor. */
            w->dpi_scale = (double)LOWORD(wparam) / 96.0;
            RECT *suggested = (RECT*)lparam;
            SetWindowPos(hwnd, NULL,
                         suggested->left, suggested->top,
                         suggested->right - suggested->left,
                         suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            rubraview_window_event_t e = { .kind = RUBRAVIEW_WINDOW_EVENT_DPI_CHANGED };
            e.dpi.scale = w->dpi_scale;
            queue_push(w, e);
            return 0;
        }

        case WM_PAINT: {
            /* Painting itself is the renderer's job; acknowledge the
               region so Windows stops re-posting WM_PAINT. */
            ValidateRect(hwnd, NULL);
            rubraview_window_event_t e = { .kind = RUBRAVIEW_WINDOW_EVENT_PAINT };
            queue_push(w, e);
            return 0;
        }

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: return wm_key(w, hwnd, msg, wparam, lparam);
        case WM_CHAR: return wm_char(w, hwnd, msg, wparam, lparam);
        case WM_IME_SETCONTEXT:
            /* The field draws the unfinished syllable itself. */
            lparam &= ~(LPARAM)ISC_SHOWUICOMPOSITIONWINDOW;
            return DefWindowProcW(hwnd, msg, wparam, lparam);

        case WM_IME_STARTCOMPOSITION:
            if (w->text_input) return 0;   /* no IME window of its own */
            break;

        case WM_IME_COMPOSITION: return wm_ime_composition(w, hwnd, msg, wparam, lparam);
        case WM_IME_ENDCOMPOSITION:
            if (w->text_input) {
                rubraview_window_event_t e = { .kind = RUBRAVIEW_WINDOW_EVENT_COMPOSITION };
                queue_push(w, e);   /* nothing left unfinished */
                return 0;
            }
            break;

        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN: case WM_LBUTTONUP:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP:
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: return wm_mouse(w, hwnd, msg, wparam, lparam);
        case WM_MOUSELEAVE: {
            w->tracking_leave = false;
            rubraview_window_event_t e = { .kind = RUBRAVIEW_WINDOW_EVENT_MOUSE_LEAVE };
            queue_push(w, e);
            return 0;
        }

        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP: {
            rubraview_window_event_t e = {
                .kind = (msg == WM_XBUTTONDOWN) ? RUBRAVIEW_WINDOW_EVENT_MOUSE_DOWN : RUBRAVIEW_WINDOW_EVENT_MOUSE_UP,
            };
            e.mouse.button = (GET_XBUTTON_WPARAM(wparam) == XBUTTON1) ? RUBRAVIEW_MOUSE_X1 : RUBRAVIEW_MOUSE_X2;
            e.mouse.x = (double)GET_X_LPARAM(lparam);
            e.mouse.y = (double)GET_Y_LPARAM(lparam);
            e.mouse.modifiers = current_modifiers();
            queue_push(w, e);
            return TRUE;
        }

        case WM_MOUSEHWHEEL:
        case WM_MOUSEWHEEL: {
            rubraview_window_event_t e = { .kind = msg == WM_MOUSEHWHEEL ? RUBRAVIEW_WINDOW_EVENT_MOUSE_HWHEEL : RUBRAVIEW_WINDOW_EVENT_MOUSE_WHEEL };
            e.mouse.wheel_delta = (double)GET_WHEEL_DELTA_WPARAM(wparam) / (double)WHEEL_DELTA;
            POINT pt = { GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
            ScreenToClient(hwnd, &pt); /* wheel coordinates arrive in screen space */
            e.mouse.x = (double)pt.x;
            e.mouse.y = (double)pt.y;
            e.mouse.modifiers = current_modifiers();
            queue_push(w, e);
            return 0;
        }

        /* D-33: a finger held still must arrive as a held left press, so
           the Sub tile can tell a hold from a tap. Windows' own press-and-
           hold otherwise keeps the press back and turns it into a right
           click when the finger lifts. Flicks would steal quick strokes. */
        case 0x02CC: /* WM_TABLET_QUERYSYSTEMGESTURESTATUS */
            return 0x00000001 /* TABLET_DISABLE_PRESSANDHOLD */ | 0x00010000 /* TABLET_DISABLE_FLICKS */;

        case WM_GESTURE: return wm_gesture(w, hwnd, msg, wparam, lparam);
        case WM_EXITSIZEMOVE: {
            rubraview_window_event_t e = { .kind = RUBRAVIEW_WINDOW_EVENT_MOVED };
            queue_push(w, e);
            break;
        }

        case WM_MOUSEACTIVATE:
            /* A tool window is clicked without taking the keyboard away from the viewer. */
            if (w->tool) return MA_NOACTIVATE;
            break;

        case WM_SETCURSOR: return wm_setcursor(w, hwnd, msg, wparam, lparam);
        case WM_SYSCOMMAND:
            /* RFC-0002 §6.2 / RFC-0003 §5.5: Alt pressed and released on its
               own would put the window in menu mode and eat the next key.
               lparam 0 is exactly that case; Alt+Space (the system menu)
               arrives with the space and still opens. */
            if ((wparam & 0xFFF0) == SC_KEYMENU && lparam == 0) return 0;
            return DefWindowProcW(hwnd, msg, wparam, lparam);

        case WM_CLOSE: {
            w->should_close = true;
            rubraview_window_event_t e = { .kind = RUBRAVIEW_WINDOW_EVENT_CLOSE };
            queue_push(w, e);
            return 0;
        }

        case WM_DESTROY:
            w->should_close = true;
            /* Only the main window's end is the program's end. The
               settings window closing must not take the viewer with it. */
            if (!w->owned && !w->stands_alone) PostQuitMessage(0);
            return 0;

        default:
            break;
    }

    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

/* Place a frame, pulled inside the work area of the monitor nearest to
   it: no larger than that area, no part of it past an edge or under the
   taskbar. */
static void keep_on_screen(HWND hwnd, int x, int y, int ww, int wh) {
    RECT want = { x, y, x + ww, y + wh };
    MONITORINFO mi = { .cbSize = sizeof(mi) };
    if (!GetMonitorInfoW(MonitorFromRect(&want, MONITOR_DEFAULTTONEAREST), &mi)) return;
    RECT wa = mi.rcWork;
    int aw = wa.right - wa.left, ah = wa.bottom - wa.top;
    if (ww > aw) ww = aw;
    if (wh > ah) wh = ah;
    if (x + ww > wa.right) x = wa.right - ww;
    if (y + wh > wa.bottom) y = wa.bottom - wh;
    if (x < wa.left) x = wa.left;
    if (y < wa.top) y = wa.top;
    SetWindowPos(hwnd, NULL, x, y, ww, wh, SWP_NOZORDER | SWP_NOACTIVATE);
}

/* RV-312: a job's process (or another helper) shows windows of the viewer's class; a request handed over from another
   launch must reach a viewer, not them (VM T494: a job window on top took the --browse of its own Open it here). */
static bool g_helper_process;
#define HELPER_PROP L"RubraviewHelperWindow"
void rubraview_pal_window_helper_process(void) { g_helper_process = true; }

static HWND viewer_window(void) {
    for (HWND h = FindWindowExW(NULL, NULL, RUBRAVIEW_WINDOW_CLASS, NULL); h; h = FindWindowExW(NULL, h, RUBRAVIEW_WINDOW_CLASS, NULL))
        if (!GetPropW(h, HELPER_PROP)) return h;
    return NULL;
}

rubraview_window_t *rubraview_pal_window_create(proven_arena_t *arena, const rubraview_window_config_t *config) {
    if (!arena || !config) return NULL;

    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    set_process_dpi_awareness_context_fn set_dpi_ctx = NULL;
    get_dpi_for_window_fn get_dpi = NULL;
    if (user32) {
        set_dpi_ctx = (set_process_dpi_awareness_context_fn)(void*)GetProcAddress(user32, "SetProcessDpiAwarenessContext");
        get_dpi = (get_dpi_for_window_fn)(void*)GetProcAddress(user32, "GetDpiForWindow");
    }
    if (set_dpi_ctx) {
        set_dpi_ctx(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); /* §4.2 */
    }

    proven_result_mem_mut_t res = proven_arena_alloc(arena, sizeof(struct rubraview_window));
    if (!proven_is_ok(res.err)) return NULL;
    struct rubraview_window *w = (struct rubraview_window*)(void*)res.value.ptr;
    proven_sys_mem_set(w, 0, sizeof(*w));
    w->frameless = config->frameless && !config->owner;
    w->owned = config->owner != NULL;
    w->stands_alone = config->stands_alone;
    w->tool = config->tool_window;
    w->cursor_visible = true;
    w->dpi_scale = 1.0;
    w->get_dpi_for_window = get_dpi;
    w->saved_placement.length = sizeof(WINDOWPLACEMENT);

    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSEXW wc = {
        .cbSize = sizeof(WNDCLASSEXW),
        .style = CS_HREDRAW | CS_VREDRAW,
        .lpfnWndProc = window_proc,
        .hInstance = instance,
        .hCursor = LoadCursorW(NULL, IDC_ARROW),
        /* The eye (src/app/rubraview.rc, resource 1): the taskbar, Alt+Tab
           and the title use it; a build without the resource gets NULL,
           the system's default. */
        .hIcon = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE),
        .hIconSm = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                     GetSystemMetrics(SM_CYSMICON), 0),
        .lpszClassName = RUBRAVIEW_WINDOW_CLASS,
    };
    RegisterClassExW(&wc); /* a duplicate registration is harmless here */

    int width = config->width > 0 ? config->width : 1280;
    int height = config->height > 0 ? config->height : 800;

    DWORD style = w->tool ? WS_POPUP
        : w->frameless ? (WS_POPUP | WS_THICKFRAME | WS_SYSMENU | WS_MAXIMIZEBOX | WS_MINIMIZEBOX)
        : WS_OVERLAPPEDWINDOW;
    DWORD ex_style = w->tool ? (WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_NOACTIVATE) : 0;
    /* An owned window: a parent handle on a top-level window makes it
       owned (not a child) — above its owner, no taskbar button. */
    HWND owner_hwnd = config->owner ? config->owner->hwnd : NULL;

    WCHAR wide_title[256];
    const char *title = config->title ? config->title : "Rubraview";
    if (MultiByteToWideChar(CP_UTF8, 0, title, -1, wide_title, 256) <= 0) {
        rubraview_wcopy_a(wide_title, L"Rubraview");
    }

    HWND hwnd = CreateWindowExW(ex_style, RUBRAVIEW_WINDOW_CLASS, wide_title, style,
                                CW_USEDEFAULT, CW_USEDEFAULT, width, height,
                                owner_hwnd, NULL, instance, w);
    if (!hwnd) return NULL;
    if (g_helper_process) SetPropW(hwnd, HELPER_PROP, (HANDLE)1);
    if (!w->tool) frame_dark(hwnd);   /* RV-375: Windows' title bar and frame as the theme's base */   /* RV-312: no viewer's window: a hand-over passes it by */
    if (!w->tool) {   /* RV-315: the size asked is at 100%: as large on a screen scaled up (it was not: text grew, windows did not) */
        UINT dpi = GetDpiForWindow(hwnd);
        if (dpi > 96) {
            int sw = MulDiv(width, (int)dpi, 96), sh = MulDiv(height, (int)dpi, 96);
            MONITORINFO mi = { .cbSize = sizeof mi };
            if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
                int mw = mi.rcWork.right - mi.rcWork.left, mh = mi.rcWork.bottom - mi.rcWork.top;
                if (sw > mw) sw = mw;
                if (sh > mh) sh = mh;
            }
            SetWindowPos(hwnd, NULL, 0, 0, sw, sh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    w->hwnd = hwnd;
    update_dpi_scale(w);

    /* RFC-0003 K5: with a Korean IME in Hangul mode the letters never
       reached this window at all — the IME took them to compose with, so
       `F` and `T` did nothing. Nothing here is a text field (the rename
       box draws its own characters), so the window is detached from the
       IME and the keys arrive as keys. The context is kept, so a text
       field can have it back when there is one to give it to. */
    w->saved_imc = ImmAssociateContext(hwnd, NULL);

    if (w->frameless) {
        /* §3.21.1: keep the OS drop shadow even without a visible frame. */
        MARGINS margins = { 0, 0, 1, 0 };
        DwmExtendFrameIntoClientArea(hwnd, &margins);
        SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
                     SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    /* The requested size can exceed a small screen, and CW_USEDEFAULT
       then leaves the window over the taskbar and past the edge. Keep
       the first placement inside the monitor's work area. */
    {
        RECT r;
        if (GetWindowRect(hwnd, &r)) {
            keep_on_screen(hwnd, r.left, r.top, r.right - r.left, r.bottom - r.top);
        }
    }

    /* §3.6.5: ask for pinch and two-finger pan. Configuring gestures can
       fail on a machine with no touch digitiser, which is not an error —
       mouse and keyboard remain fully operable. */
    GESTURECONFIG gesture_config[] = {
        { .dwID = GID_ZOOM, .dwWant = GC_ZOOM, .dwBlock = 0 },
        { .dwID = GID_PAN,  .dwWant = GC_PAN,  .dwBlock = 0 },
    };
    SetGestureConfig(hwnd, 0,
                     (UINT)(sizeof(gesture_config) / sizeof(gesture_config[0])),
                     gesture_config, sizeof(GESTURECONFIG));

    RECT client;
    GetClientRect(hwnd, &client);
    w->width = client.right - client.left;
    w->height = client.bottom - client.top;

    if (w->tool) SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
    if (config->hidden) return w;   /* RV-272: shown later, if ever */
    ShowWindow(hwnd, w->tool || config->no_activate ? SW_SHOWNOACTIVATE : SW_SHOW);
    UpdateWindow(hwnd);
    return w;
}


/* ---- §3.19.2 OLE drop target ----
 *
 * WM_DROPFILES only hears files that exist on disk. A browser's picture, a
 * mail attachment, a file dragged out of some archive managers exists only
 * as a stream the source hands over on request (FileGroupDescriptorW +
 * FileContents). The drop target takes both: CF_HDROP gives paths as
 * before; virtual files are written to a folder of this process under
 * %TEMP% and opened from there, and that folder is removed when the
 * window goes. Nothing is ever moved: the effect offered back is copy (or
 * link), so the source keeps its file.
 */

#define DROP_MAX_BYTES (1024ull * 1024ull * 1024ull)   /* a virtual file over 1 GB is not written */

typedef struct rv_drop_target {
    IDropTarget iface;
    LONG refs;
    struct rubraview_window *window;
    DWORD effect;   /* what DragEnter found this data could be */
} rv_drop_target_t;

static UINT cf_file_descriptor(void) {
    static UINT cf = 0;
    if (!cf) cf = RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW);
    return cf;
}

static UINT cf_file_contents(void) {
    static UINT cf = 0;
    if (!cf) cf = RegisterClipboardFormatW(CFSTR_FILECONTENTS);
    return cf;
}

static bool data_has(IDataObject *data, UINT format, DWORD tymed) {
    FORMATETC fe = { (CLIPFORMAT)format, NULL, DVASPECT_CONTENT, -1, tymed };
    return data && data->lpVtbl->QueryGetData(data, &fe) == S_OK;
}

static DWORD drop_effect_for(IDataObject *data, DWORD allowed) {
    bool usable = data_has(data, CF_HDROP, TYMED_HGLOBAL) ||
                  (data_has(data, cf_file_descriptor(), TYMED_HGLOBAL));
    if (!usable) return DROPEFFECT_NONE;
    if (allowed & DROPEFFECT_COPY) return DROPEFFECT_COPY;
    if (allowed & DROPEFFECT_LINK) return DROPEFFECT_LINK;
    return DROPEFFECT_NONE;
}

static HRESULT STDMETHODCALLTYPE dt_query_interface(IDropTarget *self, REFIID riid, void **out) {
    if (!out) return E_POINTER;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IDropTarget)) {
        *out = self;
        self->lpVtbl->AddRef(self);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE dt_add_ref(IDropTarget *self) {
    return (ULONG)InterlockedIncrement(&((rv_drop_target_t*)self)->refs);
}

static ULONG STDMETHODCALLTYPE dt_release(IDropTarget *self) {
    LONG left = InterlockedDecrement(&((rv_drop_target_t*)self)->refs);
    if (left == 0) rubraview_free(self);
    return (ULONG)left;
}

/* RV-227: our own drag over the zone the app named (the basket button)? */
static bool own_drop_at(const rv_drop_target_t *t, POINTL pt) {
    if (!t->window || !t->window->own_drop_on) return false;
    POINT at = { pt.x, pt.y };
    if (!ScreenToClient(t->window->hwnd, &at)) return false;
    const struct rubraview_window *w = t->window;
    return at.x >= w->own_drop_x && at.y >= w->own_drop_y && at.x < w->own_drop_x + w->own_drop_w && at.y < w->own_drop_y + w->own_drop_h;
}

/* RV-286: our own drag over a place the app takes it (a folder), in client pixels. */
static bool own_hit_at(const rv_drop_target_t *t, POINTL pt, double *cx, double *cy) {
    if (!t->window || !t->window->own_hit) return false;
    POINT at = { pt.x, pt.y };
    if (!ScreenToClient(t->window->hwnd, &at)) return false;
    if (cx) *cx = (double)at.x;
    if (cy) *cy = (double)at.y;
    return t->window->own_hit(t->window->own_hit_ctx, (double)at.x, (double)at.y);
}

/* The effect our own drag shows: the basket's copy, or a folder's move (Ctrl: copy; a right drag: the app's menu). */
static DWORD own_effect(const rv_drop_target_t *t, DWORD keys, POINTL pt, DWORD allowed) {
    if (own_drop_at(t, pt)) return allowed & DROPEFFECT_COPY;
    if (!own_hit_at(t, pt, NULL, NULL)) return DROPEFFECT_NONE;
    if ((keys & MK_CONTROL) && (allowed & DROPEFFECT_COPY)) return DROPEFFECT_COPY;
    if (allowed & DROPEFFECT_MOVE) return DROPEFFECT_MOVE;
    return allowed & DROPEFFECT_COPY;
}

static HRESULT STDMETHODCALLTYPE dt_drag_enter(IDropTarget *self, IDataObject *data, DWORD keys, POINTL pt, DWORD *effect) {
    rv_drop_target_t *t = (rv_drop_target_t*)self;
    /* RV-223: our own drag out takes nothing here; RV-227: but the basket button; RV-286: and the folders */
    if (rubraview_pal_dragging_out()) {
        t->effect = DROPEFFECT_NONE;
        if (effect) *effect = own_effect(t, keys, pt, *effect);
        return S_OK;
    }
    t->effect = drop_effect_for(data, effect ? *effect : 0);
    if (effect) *effect = t->effect;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dt_drag_over(IDropTarget *self, DWORD keys, POINTL pt, DWORD *effect) {
    rv_drop_target_t *t = (rv_drop_target_t*)self;
    if (rubraview_pal_dragging_out()) {
        if (effect) *effect = own_effect(t, keys, pt, *effect);
        return S_OK;
    }
    if (effect) *effect = (t->effect & *effect) ? t->effect : DROPEFFECT_NONE;
    return S_OK;
}

void rubraview_pal_window_set_own_drop(rubraview_window_t *window, bool on, double x, double y, double w, double h) {
    if (!window) return;
    window->own_drop_on = on;
    window->own_drop_x = x;
    window->own_drop_y = y;
    window->own_drop_w = w;
    window->own_drop_h = h;
    if (on) window->own_drop_taken = false;   /* turned off after the drag, what it took is still to be read */
}

void rubraview_pal_window_set_own_drop_hit(rubraview_window_t *window, rubraview_own_drop_hit_fn hit, void *ctx) {
    if (!window) return;
    window->own_hit = hit;
    window->own_hit_ctx = ctx;
    if (hit) window->own_point_taken = false;
}

bool rubraview_pal_window_own_drop_point(rubraview_window_t *window, double *x, double *y, bool *copy) {
    if (!window || !window->own_point_taken) return false;
    window->own_point_taken = false;
    if (x) *x = window->own_point_x;
    if (y) *y = window->own_point_y;
    if (copy) *copy = window->own_point_copy;
    return true;
}

bool rubraview_pal_window_own_drop_taken(rubraview_window_t *window) {
    if (!window || !window->own_drop_taken) return false;
    window->own_drop_taken = false;
    return true;
}

static HRESULT STDMETHODCALLTYPE dt_drag_leave(IDropTarget *self) {
    ((rv_drop_target_t*)self)->effect = DROPEFFECT_NONE;
    return S_OK;
}

static void drop_take_hdrop(IDataObject *data, path_list_t *got) {
    FORMATETC fe = { CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM medium = {0};
    if (data->lpVtbl->GetData(data, &fe, &medium) != S_OK) return;
    path_list_add_hdrop(got, (HDROP)medium.hGlobal);
    ReleaseStgMedium(&medium);
}

/* %TEMP%\rubraview-drop-<pid>, this process's own. */
static bool drop_root(WCHAR *out, size_t cap) {
    WCHAR temp[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, temp);
    if (n == 0 || n >= MAX_PATH) return false;
    int written = rubraview_wfmt(out, cap, "{}rubraview-drop-{}", PROVEN_ARG(rubraview_wide_view(temp)), PROVEN_ARG((unsigned long)((unsigned long)GetCurrentProcessId())));
    return written > 0 && (size_t)written < cap;
}

/* Writes one virtual file's contents to `path`; false leaves nothing behind. */
static bool drop_write_contents(IDataObject *data, LONG index, const WCHAR *path) {
    FORMATETC fe = { (CLIPFORMAT)cf_file_contents(), NULL, DVASPECT_CONTENT, index, TYMED_ISTREAM | TYMED_HGLOBAL };
    STGMEDIUM medium = {0};
    if (data->lpVtbl->GetData(data, &fe, &medium) != S_OK) return false;
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    bool ok = file != INVALID_HANDLE_VALUE;
    unsigned long long total = 0;
    if (ok && medium.tymed == TYMED_ISTREAM && medium.pstm) {
        static BYTE chunk[64 * 1024];
        for (;;) {
            ULONG got = 0;
            HRESULT hr = medium.pstm->lpVtbl->Read(medium.pstm, chunk, sizeof(chunk), &got);
            if (got > 0) {
                DWORD put = 0;
                total += got;
                if (total > DROP_MAX_BYTES || !WriteFile(file, chunk, got, &put, NULL) || put != got) { ok = false; break; }
            }
            if (hr != S_OK || got == 0) { ok = SUCCEEDED(hr) && ok; break; }
        }
    } else if (ok && medium.tymed == TYMED_HGLOBAL && medium.hGlobal) {
        SIZE_T size = GlobalSize(medium.hGlobal);
        void *bytes = GlobalLock(medium.hGlobal);
        DWORD put = 0;
        ok = bytes && size <= DROP_MAX_BYTES && WriteFile(file, bytes, (DWORD)size, &put, NULL) && put == size;
        if (bytes) GlobalUnlock(medium.hGlobal);
    } else {
        ok = false;
    }
    if (file != INVALID_HANDLE_VALUE) {
        CloseHandle(file);
        if (!ok) DeleteFileW(path);
    }
    ReleaseStgMedium(&medium);
    return ok;
}

static void drop_take_virtual(struct rubraview_window *w, IDataObject *data, path_list_t *got) {
    FORMATETC fe = { (CLIPFORMAT)cf_file_descriptor(), NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM medium = {0};
    if (data->lpVtbl->GetData(data, &fe, &medium) != S_OK) return;
    FILEGROUPDESCRIPTORW *group = (FILEGROUPDESCRIPTORW*)GlobalLock(medium.hGlobal);
    /* how many it says, and never more than its memory holds: another program wrote it (RV-414, G-45) */
    SIZE_T size = GlobalSize(medium.hGlobal), head = offsetof(FILEGROUPDESCRIPTORW, fgd);
    UINT items = group && size >= head ? group->cItems : 0;
    if (items > (size - head) / sizeof(FILEDESCRIPTORW)) items = (UINT)((size - head) / sizeof(FILEDESCRIPTORW));
    WCHAR root[MAX_PATH], folder[MAX_PATH];
    if (group && drop_root(root, MAX_PATH)) {
        /* A folder per drop, so two pictures both called image.jpg stay two. */
        w->drop_serial++;
        int n = rubraview_wfmt(folder, MAX_PATH, "{}\\{}", PROVEN_ARG(rubraview_wide_view(root)), PROVEN_ARG((unsigned)(w->drop_serial)));
        if (n > 0 && n < MAX_PATH) {
            CreateDirectoryW(root, NULL);
            CreateDirectoryW(folder, NULL);
            for (UINT i = 0; i < items; ++i) {
                const FILEDESCRIPTORW *fd = &group->fgd[i];
                if ((fd->dwFlags & FD_ATTRIBUTES) && (fd->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
                WCHAR said[MAX_PATH + 1];
                proven_sys_mem_copy(said, fd->cFileName, sizeof fd->cFileName);
                said[MAX_PATH] = L'\0';   /* its own end is not trusted */
                char raw[MAX_PATH * 4], safe[240];
                int len = WideCharToMultiByte(CP_UTF8, 0, said, -1, raw, (int)sizeof(raw), NULL, NULL);
                if (len <= 1) continue;
                proven_u8str_view_t name = rubraview_path_safe_name(safe, sizeof(safe), (proven_u8str_view_t){ .ptr = (const proven_byte_t *)raw, .size = (size_t)(len - 1) });
                WCHAR wide_name[MAX_PATH], path[MAX_PATH * 2];
                if (MultiByteToWideChar(CP_UTF8, 0, (const char *)name.ptr, -1, wide_name, MAX_PATH) <= 0) continue;
                int m = rubraview_wfmt(path, MAX_PATH * 2, "{}\\{}", PROVEN_ARG(rubraview_wide_view(folder)), PROVEN_ARG(rubraview_wide_view(wide_name)));
                if (m <= 0 || m >= MAX_PATH * 2) continue;
                if (drop_write_contents(data, (LONG)i, path)) path_list_add_wide(got, path);
            }
        }
    }
    if (group) GlobalUnlock(medium.hGlobal);
    ReleaseStgMedium(&medium);
}

static HRESULT STDMETHODCALLTYPE dt_drop(IDropTarget *self, IDataObject *data, DWORD keys, POINTL pt, DWORD *effect) {
    (void)keys;
    rv_drop_target_t *t = (rv_drop_target_t*)self;
    if (rubraview_pal_dragging_out()) {   /* RV-227: our own, on the basket button: noted, nothing done to the files */
        double cx = 0.0, cy = 0.0;
        if (own_drop_at(t, pt)) t->window->own_drop_taken = true;
        else if (own_hit_at(t, pt, &cx, &cy)) {   /* RV-286: on a folder: noted with its point; the app moves them */
            t->window->own_point_taken = true;
            t->window->own_point_x = cx;
            t->window->own_point_y = cy;
            t->window->own_point_copy = (keys & MK_CONTROL) != 0;
        }
        if (effect) *effect = DROPEFFECT_NONE;   /* nothing done by the drag itself: the source keeps its files */
        return S_OK;
    }
    DWORD chosen = drop_effect_for(data, effect ? *effect : 0);
    if (effect) *effect = chosen;
    if (chosen == DROPEFFECT_NONE || !t->window) return S_OK;

    rubraview_window_event_t event = { .kind = RUBRAVIEW_WINDOW_EVENT_DROP };
    POINT at = { pt.x, pt.y };   /* the screen's; the viewer asks in its own (D-111) */
    if (ScreenToClient(t->window->hwnd, &at)) {
        event.drop.has_point = true;
        event.drop.x = (double)at.x;
        event.drop.y = (double)at.y;
    }
    /* Real files first: a source that offers both (Explorer does) means them. */
    path_list_t got = { 0 };
    if (data_has(data, CF_HDROP, TYMED_HGLOBAL)) drop_take_hdrop(data, &got);
    if (got.count == 0 && data_has(data, cf_file_descriptor(), TYMED_HGLOBAL)) drop_take_virtual(t->window, data, &got);
    event.drop.paths = got.at;
    event.drop.count = got.count;
    if (event.drop.count > 0) queue_push(t->window, event);
    else if (effect) *effect = DROPEFFECT_NONE;
    return S_OK;
}

static IDropTargetVtbl g_drop_target_vtbl = {
    dt_query_interface, dt_add_ref, dt_release, dt_drag_enter, dt_drag_over, dt_drag_leave, dt_drop,
};

/* Removes this process's folder of dropped virtual files. */
static void drop_remove_temp(void) {
    WCHAR root[MAX_PATH + 2];
    if (!drop_root(root, MAX_PATH)) return;
    size_t n = rubraview_wlen(root);
    root[n + 1] = L'\0';   /* SHFileOperation wants a double terminator */
    if (GetFileAttributesW(root) == INVALID_FILE_ATTRIBUTES) return;
    SHFILEOPSTRUCTW op = {0};
    op.wFunc = FO_DELETE;
    op.pFrom = root;
    op.fFlags = FOF_NO_UI;
    SHFileOperationW(&op);
}

void rubraview_pal_window_destroy(rubraview_window_t *window) {
    if (!window || !window->hwnd) return;
    if (window->drop_target) {
        RevokeDragDrop(window->hwnd);            /* OLE gives back its reference */
        window->drop_target->window = NULL;
        window->drop_target->iface.lpVtbl->Release(&window->drop_target->iface);
        window->drop_target = NULL;
        drop_remove_temp();
    }
    DestroyWindow(window->hwnd);
    window->hwnd = NULL;
    for (; window->queue_count > 0; window->queue_count--, window->queue_head = (window->queue_head + 1) % EVENT_QUEUE_CAPACITY) {
        rubraview_window_event_t *e = &window->queue[window->queue_head];
        if (event_gives_paths(e)) paths_free(e->drop.paths, e->drop.count);
    }
    paths_free(window->given, window->given_count);
    window->given = NULL;
    window->given_count = 0;
    /* The struct itself belongs to the caller's arena. */
}

bool rubraview_pal_window_poll_event(rubraview_window_t *window, rubraview_window_event_t *out_event) {
    if (!window || !out_event) return false;

    /* Pump the OS queue first so WndProc can fill our own queue. */
    MSG msg;
    while (window->queue_count == 0 && PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        if (msg.message == WM_QUIT) {
            window->should_close = true;
            break;
        }
    }

    if (window->queue_count == 0) return false;

    *out_event = window->queue[window->queue_head];
    window->queue_head = (window->queue_head + 1) % EVENT_QUEUE_CAPACITY;
    window->queue_count--;
    if (event_gives_paths(out_event)) {
        paths_free(window->given, window->given_count);
        window->given = out_event->drop.paths;
        window->given_count = out_event->drop.count;
    }
    return true;
}

void rubraview_pal_window_set_title(rubraview_window_t *window, const char *title_utf8) {
    if (!window || !window->hwnd || !title_utf8) return;
    WCHAR wide[512];
    if (MultiByteToWideChar(CP_UTF8, 0, title_utf8, -1, wide, 512) <= 0) return;
    SetWindowTextW(window->hwnd, wide);
}

size_t rubraview_pal_clipboard_get_text(rubraview_window_t *window, char *buf, size_t cap) {
    if (!buf || cap == 0) return 0;
    buf[0] = '\0';
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return 0;
    if (!OpenClipboard(window ? window->hwnd : NULL)) return 0;
    size_t n = 0;
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    const WCHAR *wide = data ? (const WCHAR*)GlobalLock(data) : NULL;
    if (wide) {
        int written = WideCharToMultiByte(CP_UTF8, 0, wide, -1, buf, (int)cap, NULL, NULL);
        if (written > 1) n = (size_t)(written - 1);
        else if (written == 0 && cap > 1) {
            /* Longer than the buffer: none of it, rather than a cut character. */
            buf[0] = '\0';
        }
        GlobalUnlock(data);
    }
    CloseClipboard();
    return n;
}

bool rubraview_pal_clipboard_set_image(rubraview_window_t *window, const uint8_t *bgra,
                                       int32_t width, int32_t height, size_t stride) {
    if (!bgra || width <= 0 || height <= 0 || width > 32768 || height > 32768) return false;
    /* A device-independent bitmap: 24 bits a pixel, rows from the bottom,
       each padded to four bytes — what every program reads. */
    size_t row = (((size_t)width * 3u) + 3u) & ~(size_t)3u;
    size_t bytes = sizeof(BITMAPINFOHEADER) + row * (size_t)height;
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) return false;
    uint8_t *dib = (uint8_t*)GlobalLock(memory);
    if (!dib) { GlobalFree(memory); return false; }
    BITMAPINFOHEADER header = { .biSize = sizeof(BITMAPINFOHEADER), .biWidth = width, .biHeight = height,
                                .biPlanes = 1, .biBitCount = 24, .biCompression = BI_RGB,
                                .biSizeImage = (DWORD)(row * (size_t)height) };
    proven_sys_mem_copy(dib, &header, sizeof(header));
    for (int32_t y = 0; y < height; ++y) {
        const uint8_t *src = bgra + (size_t)(height - 1 - y) * stride;
        uint8_t *dst = dib + sizeof(header) + (size_t)y * row;
        for (int32_t x = 0; x < width; ++x) { dst[x * 3] = src[x * 4]; dst[x * 3 + 1] = src[x * 4 + 1]; dst[x * 3 + 2] = src[x * 4 + 2]; }
        for (size_t pad = (size_t)width * 3u; pad < row; ++pad) dst[pad] = 0;
    }
    GlobalUnlock(memory);
    if (!OpenClipboard(window ? window->hwnd : NULL)) { GlobalFree(memory); return false; }
    EmptyClipboard();
    bool ok = SetClipboardData(CF_DIB, memory) != NULL;
    CloseClipboard();
    if (!ok) GlobalFree(memory);   /* on success the clipboard owns it */
    return ok;
}

/* RV-331 (RFC-0011 A2): what the screen shows round a point: the desktop as composed, so a picture zoomed, a film and
   other windows alike; the pointer is not in it. */
bool rubraview_pal_window_screen_pixels(rubraview_window_t *window, int32_t x, int32_t y, int32_t side, uint32_t *out) {
    if (!window || !out || side < 1 || side > 64) return false;
    POINT p = { x, y };
    if (!ClientToScreen(window->hwnd, &p)) return false;
    HDC screen = GetDC(NULL);
    if (!screen) return false;
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi = { .bmiHeader = { .biSize = sizeof(BITMAPINFOHEADER), .biWidth = side, .biHeight = -side, .biPlanes = 1,
                                     .biBitCount = 32, .biCompression = BI_RGB } };
    void *bits = NULL;
    HBITMAP bmp = mem ? CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, NULL, 0) : NULL;
    bool ok = false;
    if (bmp && bits) {
        HGDIOBJ old = SelectObject(mem, bmp);
        ok = BitBlt(mem, 0, 0, side, side, screen, p.x - side / 2, p.y - side / 2, SRCCOPY) != 0;
        GdiFlush();
        if (ok) {
            const uint8_t *s = (const uint8_t *)bits;
            for (int32_t i = 0; i < side * side; ++i) out[i] = ((uint32_t)s[i * 4 + 2] << 16) | ((uint32_t)s[i * 4 + 1] << 8) | s[i * 4];
        }
        SelectObject(mem, old);
    }
    if (bmp) DeleteObject(bmp);
    if (mem) DeleteDC(mem);
    ReleaseDC(NULL, screen);
    return ok;
}

bool rubraview_pal_clipboard_set_text(rubraview_window_t *window, proven_u8str_view_t text) {
    if (text.size == 0 || text.size > 65536) return false;
    int wide_len = MultiByteToWideChar(CP_UTF8, 0, (LPCCH)text.ptr, (int)text.size, NULL, 0);
    if (wide_len <= 0) return false;
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, ((size_t)wide_len + 1) * sizeof(WCHAR));
    if (!memory) return false;
    WCHAR *wide = (WCHAR*)GlobalLock(memory);
    if (!wide) { GlobalFree(memory); return false; }
    MultiByteToWideChar(CP_UTF8, 0, (LPCCH)text.ptr, (int)text.size, wide, wide_len);
    wide[wide_len] = L'\0';
    GlobalUnlock(memory);
    if (!OpenClipboard(window ? window->hwnd : NULL)) { GlobalFree(memory); return false; }
    EmptyClipboard();
    bool ok = SetClipboardData(CF_UNICODETEXT, memory) != NULL;
    CloseClipboard();
    if (!ok) GlobalFree(memory);   /* on success the clipboard owns it */
    return ok;
}

/* RV-207: Explorer's way of copying files — a DROPFILES of wide paths, double-NUL-ended, and its "Preferred
   DropEffect" (DROPEFFECT_MOVE for a cut, DROPEFFECT_COPY | DROPEFFECT_LINK as Explorer gives a copy). */
bool rubraview_pal_clipboard_set_files(rubraview_window_t *window, const proven_u8str_view_t *paths, size_t count, bool moving) {
    if (!paths || count == 0 || count > 100000) return false;
    size_t chars = 1;
    for (size_t i = 0; i < count; ++i) {
        int n = MultiByteToWideChar(CP_UTF8, 0, (LPCCH)paths[i].ptr, (int)paths[i].size, NULL, 0);
        if (n <= 0) return false;
        chars += (size_t)n + 1;
    }
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + chars * sizeof(WCHAR));
    HGLOBAL effect = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
    if (!memory || !effect) { if (memory) GlobalFree(memory); if (effect) GlobalFree(effect); return false; }
    DROPFILES *head = (DROPFILES*)GlobalLock(memory);
    DWORD *said = (DWORD*)GlobalLock(effect);
    if (!head || !said) {
        if (head) GlobalUnlock(memory);
        if (said) GlobalUnlock(effect);
        GlobalFree(memory); GlobalFree(effect);
        return false;
    }
    head->pFiles = sizeof(DROPFILES);
    head->fWide = TRUE;
    WCHAR *at = (WCHAR*)((BYTE*)head + sizeof(DROPFILES)), *end = at + chars;
    for (size_t i = 0; i < count; ++i) {
        int n = MultiByteToWideChar(CP_UTF8, 0, (LPCCH)paths[i].ptr, (int)paths[i].size, at, (int)(end - at));
        for (int k = 0; k < n; ++k) if (at[k] == L'/') at[k] = L'\\';
        at += n + 1;   /* zeroed: each NUL-ended, the last twice */
    }
    *said = moving ? DROPEFFECT_MOVE : (DROPEFFECT_COPY | DROPEFFECT_LINK);
    GlobalUnlock(memory);
    GlobalUnlock(effect);
    if (!OpenClipboard(window ? window->hwnd : NULL)) { GlobalFree(memory); GlobalFree(effect); return false; }
    EmptyClipboard();
    bool ok = SetClipboardData(CF_HDROP, memory) != NULL;
    if (!ok) GlobalFree(memory);   /* on success the clipboard owns it */
    if (!ok || SetClipboardData(RegisterClipboardFormatW(L"Preferred DropEffect"), effect) == NULL) GlobalFree(effect);
    CloseClipboard();
    return ok;
}

size_t rubraview_pal_clipboard_get_files(rubraview_window_t *window, char *buf, size_t cap, bool *moving) {
    if (moving) *moving = false;
    if (!buf || cap == 0 || !IsClipboardFormatAvailable(CF_HDROP)) return 0;
    if (!OpenClipboard(window ? window->hwnd : NULL)) return 0;
    size_t count = 0, used = 0;
    HDROP drop = (HDROP)GetClipboardData(CF_HDROP);
    UINT n = drop ? DragQueryFileW(drop, 0xFFFFFFFFu, NULL, 0) : 0;
    for (UINT i = 0; i < n; ++i) {
        WCHAR wide[MAX_PATH * 4];
        if (DragQueryFileW(drop, i, wide, (UINT)(sizeof(wide) / sizeof(wide[0]))) == 0) continue;
        int written = WideCharToMultiByte(CP_UTF8, 0, wide, -1, buf + used, (int)(cap - used), NULL, NULL);
        if (written <= 0) { count = 0; break; }   /* too many to hold: none, rather than some */
        used += (size_t)written;
        count++;
    }
    HANDLE effect = count > 0 ? GetClipboardData(RegisterClipboardFormatW(L"Preferred DropEffect")) : NULL;
    const DWORD *said = effect ? (const DWORD*)GlobalLock(effect) : NULL;
    if (said) {
        if (moving) *moving = (*said & DROPEFFECT_MOVE) != 0 && (*said & DROPEFFECT_COPY) == 0;
        GlobalUnlock(effect);
    }
    CloseClipboard();
    return count;
}

void rubraview_pal_clipboard_clear(rubraview_window_t *window) {
    if (!OpenClipboard(window ? window->hwnd : NULL)) return;
    EmptyClipboard();
    CloseClipboard();
}

void rubraview_pal_window_wake(rubraview_window_t *window) {
    if (window && window->hwnd) PostMessageW(window->hwnd, WM_NULL, 0, 0);
}

void rubraview_pal_window_wait_event(rubraview_window_t *window, uint32_t timeout_ms) {
    rubraview_pal_window_wait_seconds(window, (double)timeout_ms / 1000.0);
}

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

void rubraview_pal_window_wait_seconds(rubraview_window_t *window, double seconds) {
    if (!window || window->queue_count > 0 || window->should_close) return;
    if (!(seconds > 0.0)) seconds = 0.0;
    DWORD ms = seconds < 3600.0 ? (DWORD)ceil(seconds * 1000.0) : 3600000u;   /* a part of a ms waits the whole ms */
    /* RV-273 (D-337): a short wait on the high-resolution timer, as fine as asked without the system's timer at
       1 ms; MsgWait's own timeout goes by Windows' tick. One timer for the thread that waits (the viewer's). */
    static thread_local HANDLE timer;
    static thread_local bool tried;
    if (seconds > 0.0 && seconds < 0.1 && rubraview_pal_time_high_resolution()) {
        if (!tried) {
            tried = true;
            timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        }
        LARGE_INTEGER due = { .QuadPart = -(LONGLONG)(seconds * 1e7) };   /* relative, in 100 ns */
        if (timer && SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) {
            /* MWMO_INPUTAVAILABLE also wakes for input that an earlier Peek already saw but left in the queue. */
            if (MsgWaitForMultipleObjectsEx(1, &timer, ms + 50u, QS_ALLINPUT, MWMO_INPUTAVAILABLE) != WAIT_OBJECT_0)
                CancelWaitableTimer(timer);
            return;
        }
    }
    MsgWaitForMultipleObjectsEx(0, NULL, ms, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
}

void rubraview_pal_window_get_size(const rubraview_window_t *window, int32_t *out_width, int32_t *out_height) {
    if (!window) return;
    if (out_width) *out_width = window->width;
    if (out_height) *out_height = window->height;
}

bool rubraview_pal_window_get_frame(const rubraview_window_t *window,
                                    int32_t *out_x, int32_t *out_y, int32_t *out_width, int32_t *out_height) {
    RECT r;
    if (!window || !window->hwnd || !GetWindowRect(window->hwnd, &r)) return false;
    if (IsIconic(window->hwnd)) {   /* RV-403: its place when restored; the minimised one (a title bar off the screen) kept was the next window's */
        WINDOWPLACEMENT wp = { .length = sizeof wp };
        if (!GetWindowPlacement(window->hwnd, &wp)) return false;
        r = wp.rcNormalPosition;   /* counted from the work area's corner */
        MONITORINFO mi = { .cbSize = sizeof mi };
        if (GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi)) OffsetRect(&r, mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top);
    }
    if (out_x) *out_x = r.left;
    if (out_y) *out_y = r.top;
    if (out_width) *out_width = r.right - r.left;
    if (out_height) *out_height = r.bottom - r.top;
    return true;
}

void rubraview_pal_window_set_frame(rubraview_window_t *window, int32_t x, int32_t y, int32_t width, int32_t height) {
    if (!window || !window->hwnd || width <= 0 || height <= 0) return;
    keep_on_screen(window->hwnd, x, y, width, height);
}

void rubraview_pal_window_set_topmost(rubraview_window_t *window, bool topmost) {
    if (!window || !window->hwnd) return;
    SetWindowPos(window->hwnd, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void rubraview_pal_window_set_opacity(rubraview_window_t *window, double percent) {
    if (!window || !window->hwnd || !window->tool) return;
    if (percent < 30.0) percent = 30.0;
    if (percent > 100.0) percent = 100.0;
    SetLayeredWindowAttributes(window->hwnd, 0, (BYTE)lround(percent * 2.55), LWA_ALPHA);
}

void rubraview_pal_window_set_visible(rubraview_window_t *window, bool visible) {
    if (!window || !window->hwnd) return;
    if (visible) {
        window->should_close = false;
        ShowWindow(window->hwnd, SW_SHOW);
        SetForegroundWindow(window->hwnd);
    } else {
        ShowWindow(window->hwnd, SW_HIDE);
    }
}

/* ---- R427: lightweight GDI wait card for startup and slow operations ---- */

static HWND    g_wait_hwnd = NULL;
static HFONT   g_wait_font = NULL;
static double  g_wait_dpi = 1.0;
static wchar_t g_wait_text[512];
static bool    g_wait_class_registered = false;

static void waitbox_set_text(proven_u8str_view_t text) {
    if (!text.ptr || text.size == 0) {
        g_wait_text[0] = L'\0';
        return;
    }
    int len = text.size > (size_t)INT_MAX ? INT_MAX : (int)text.size;
    int n = MultiByteToWideChar(CP_UTF8, 0, (LPCCH)text.ptr, len, g_wait_text, (int)(sizeof(g_wait_text) / sizeof(g_wait_text[0])) - 1);
    g_wait_text[n > 0 ? n : 0] = L'\0';
}

static LRESULT CALLBACK waitbox_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            COLORREF bg = g_dark_frames ? RGB(27, 30, 35) : RGB(244, 245, 247);
            COLORREF border = g_dark_frames ? RGB(58, 65, 75) : RGB(198, 204, 212);
            COLORREF fg = g_dark_frames ? RGB(230, 230, 230) : RGB(30, 34, 40);
            HBRUSH br = CreateSolidBrush(bg);
            FillRect(hdc, &rc, br);
            DeleteObject(br);
            HBRUSH frame_br = CreateSolidBrush(border);
            FrameRect(hdc, &rc, frame_br);
            DeleteObject(frame_br);
            int pad_x = (int)lround(14.0 * g_wait_dpi);
            if (rc.right - rc.left > 2 * pad_x) { rc.left += pad_x; rc.right -= pad_x; }
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, fg);
            if (!g_wait_font) {
                int hfont_px = -(int)lround(14.0 * g_wait_dpi);
                g_wait_font = CreateFontW(hfont_px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
            }
            HGDIOBJ old_font = g_wait_font ? SelectObject(hdc, g_wait_font) : NULL;
            DrawTextW(hdc, g_wait_text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            if (old_font) SelectObject(hdc, old_font);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_NCDESTROY:
            if (hwnd == g_wait_hwnd) g_wait_hwnd = NULL;
            if (g_wait_font) { DeleteObject(g_wait_font); g_wait_font = NULL; }
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
}

static void waitbox_paint_now(void) {
    if (!g_wait_hwnd) return;
    InvalidateRect(g_wait_hwnd, NULL, FALSE);
    UpdateWindow(g_wait_hwnd);
    MSG msg;
    while (PeekMessageW(&msg, g_wait_hwnd, WM_PAINT, WM_PAINT, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

void rubraview_pal_waitbox_show(const rubraview_window_t *owner, proven_u8str_view_t text) {
    waitbox_set_text(text);
    HINSTANCE inst = GetModuleHandleW(NULL);
    if (!g_wait_class_registered) {
        WNDCLASSW wc = {
            .style = CS_DROPSHADOW,
            .lpfnWndProc = waitbox_proc,
            .hInstance = inst,
            .hCursor = LoadCursorW(NULL, IDC_WAIT),
            .lpszClassName = L"RubraviewWaitBox",
        };
        if (RegisterClassW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
            g_wait_class_registered = true;
        } else {
            return;
        }
    }
    HWND owner_hwnd = (owner && owner->hwnd && IsWindowVisible(owner->hwnd)) ? owner->hwnd : NULL;
    RECT rc = { 0, 0, 1280, 800 };
    double dpi = 1.0;
    if (owner_hwnd && GetWindowRect(owner_hwnd, &rc)) {
        dpi = rubraview_pal_window_dpi_scale(owner);
        if (dpi <= 0.0) dpi = 1.0;
    } else {
        MONITORINFO mi = { .cbSize = sizeof(mi) };
        HMONITOR mon = MonitorFromPoint((POINT){ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        if (GetMonitorInfoW(mon, &mi)) rc = mi.rcWork;
        HDC sc = GetDC(NULL);
        if (sc) {
            int logpx = GetDeviceCaps(sc, LOGPIXELSX);
            if (logpx > 0) dpi = (double)logpx / 96.0;
            ReleaseDC(NULL, sc);
        }
    }
    if (g_wait_font && fabs(g_wait_dpi - dpi) > 0.01) {
        DeleteObject(g_wait_font);
        g_wait_font = NULL;
    }
    g_wait_dpi = dpi;
    rubraview_rect_t wr = rubraview_waitbox_rect((double)rc.left, (double)rc.top,
                                                 (double)(rc.right - rc.left), (double)(rc.bottom - rc.top), dpi);
    int x = (int)lround(wr.x), y = (int)lround(wr.y);
    int w = (int)lround(wr.width), h = (int)lround(wr.height);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (g_wait_hwnd && (HWND)GetWindowLongPtrW(g_wait_hwnd, GWLP_HWNDPARENT) != owner_hwnd) {
        DestroyWindow(g_wait_hwnd);
        g_wait_hwnd = NULL;
    }
    if (!g_wait_hwnd) {
        g_wait_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"RubraviewWaitBox", L"Rubraview",
                                      WS_POPUP, x, y, w, h, owner_hwnd, NULL, inst, NULL);
    } else {
        SetWindowPos(g_wait_hwnd, NULL, x, y, w, h, SWP_NOACTIVATE | SWP_NOZORDER);
    }
    if (!g_wait_hwnd) return;
    ShowWindow(g_wait_hwnd, SW_SHOWNOACTIVATE);
    waitbox_paint_now();
}

void rubraview_pal_waitbox_update(proven_u8str_view_t text) {
    waitbox_set_text(text);
    waitbox_paint_now();
}

void rubraview_pal_waitbox_close(void) {
    if (!g_wait_hwnd) return;
    HWND hwnd = g_wait_hwnd;
    g_wait_hwnd = NULL;
    DestroyWindow(hwnd);
}

bool rubraview_pal_waitbox_active(void) {
    return g_wait_hwnd != NULL;
}

double rubraview_pal_window_dpi_scale(const rubraview_window_t *window) {
    return window ? window->dpi_scale : 1.0;
}

void *rubraview_pal_window_native_handle(const rubraview_window_t *window) {
    return window ? (void*)window->hwnd : NULL;
}

void rubraview_pal_window_set_fullscreen(rubraview_window_t *window, bool enabled) {
    if (!window || !window->hwnd || window->fullscreen == enabled) return;

    if (enabled) {
        window->saved_style = GetWindowLongW(window->hwnd, GWL_STYLE);
        window->saved_ex_style = GetWindowLongW(window->hwnd, GWL_EXSTYLE);
        GetWindowPlacement(window->hwnd, &window->saved_placement);

        HMONITOR monitor = MonitorFromWindow(window->hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = { .cbSize = sizeof(mi) };
        if (!GetMonitorInfoW(monitor, &mi)) return;

        window->fullscreen = true;
        SetWindowLongW(window->hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        /* §3.21.1: true fullscreen covers rcMonitor, taskbar included. */
        SetWindowPos(window->hwnd, HWND_TOP,
                     mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    } else {
        window->fullscreen = false;
        SetWindowLongW(window->hwnd, GWL_STYLE, window->saved_style);
        SetWindowLongW(window->hwnd, GWL_EXSTYLE, window->saved_ex_style);
        SetWindowPlacement(window->hwnd, &window->saved_placement);
        SetWindowPos(window->hwnd, NULL, 0, 0, 0, 0,
                     SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER);
    }
}

bool rubraview_pal_window_is_fullscreen(const rubraview_window_t *window) {
    return window ? window->fullscreen : false;
}

bool rubraview_pal_app_icon_bgra(proven_mem_mut_t out_view) {
    uint8_t *out = (uint8_t *)out_view.ptr;
    int32_t size = (int32_t)out_view.size;
    if (!out || size <= 0 || size > 1024) return false;
    HICON icon = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, LR_DEFAULTCOLOR);
    if (!icon) return false;
    bool ok = false;
    ICONINFO info = { 0 };
    if (GetIconInfo(icon, &info) && info.hbmColor) {
        BITMAPINFO bi = { 0 };
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = size;
        bi.bmiHeader.biHeight = -size;   /* top row first */
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        HDC dc = GetDC(NULL);
        ok = dc && GetDIBits(dc, info.hbmColor, 0, (UINT)size, out, &bi, DIB_RGB_COLORS) == size;
        if (dc) ReleaseDC(NULL, dc);
    }
    if (info.hbmColor) DeleteObject(info.hbmColor);
    if (info.hbmMask) DeleteObject(info.hbmMask);
    DestroyIcon(icon);
    return ok;
}

bool rubraview_pal_window_is_maximized(const rubraview_window_t *window) {
    return window && window->hwnd && !window->fullscreen && IsZoomed(window->hwnd);
}

void rubraview_pal_window_set_cursor_visible(rubraview_window_t *window, bool visible) {
    if (!window || window->cursor_visible == visible) return;
    window->cursor_visible = visible;
    /* WM_SETCURSOR answers for this window alone; the pointer over it now is set at once. */
    POINT at;
    if (window->hwnd && GetCursorPos(&at) && WindowFromPoint(at) == window->hwnd) {
        SetCursor(visible ? LoadCursorW(NULL, IDC_ARROW) : NULL);
    }
}

void rubraview_pal_window_set_cursor_shape(rubraview_window_t *window, rubraview_cursor_shape_t shape) {
    if (!window || window->cursor_shape == (int)shape) return;
    window->cursor_shape = (int)shape;
    POINT at;   /* the pointer over it now changes at once */
    if (window->hwnd && window->cursor_visible && GetCursorPos(&at) && WindowFromPoint(at) == window->hwnd) {
        LPCWSTR res = IDC_ARROW;
        switch (shape) {
            case RUBRAVIEW_CURSOR_CROSS:     res = IDC_CROSS; break;
            case RUBRAVIEW_CURSOR_SIZE_WE:   res = IDC_SIZEWE; break;
            case RUBRAVIEW_CURSOR_SIZE_NS:   res = IDC_SIZENS; break;
            case RUBRAVIEW_CURSOR_SIZE_NWSE: res = IDC_SIZENWSE; break;
            case RUBRAVIEW_CURSOR_SIZE_NESW: res = IDC_SIZENESW; break;
            case RUBRAVIEW_CURSOR_MOVE:      res = IDC_SIZEALL; break;
            default:                         res = IDC_ARROW; break;
        }
        SetCursor(LoadCursorW(NULL, res));
    }
}

void rubraview_pal_window_begin_drag(rubraview_window_t *window) {
    if (!window || !window->hwnd) return;
    /* Hand the drag to the OS so Aero Snap keeps working (§3.21.2). */
    ReleaseCapture();
    SendMessageW(window->hwnd, WM_SYSCOMMAND, SC_MOVE | 0x0002, 0);
}

void rubraview_pal_window_begin_resize(rubraview_window_t *window) {
    if (!window || !window->hwnd || IsZoomed(window->hwnd)) return;
    /* SC_SIZE + WMSZ_TOPRIGHT: the system's own sizing loop, as if the
       top-right corner had been taken, so snapping and the minimum size
       still hold. The title bar's Size button is at the top and on the
       right: the top and the right edge follow the pointer and the button
       stays under it (owner, 2026-10-15). */
    ReleaseCapture();
    SendMessageW(window->hwnd, WM_SYSCOMMAND, SC_SIZE | WMSZ_TOPRIGHT, 0);
}

void rubraview_pal_window_set_frameless(rubraview_window_t *window, bool frameless) {
    if (!window || !window->hwnd || window->tool || window->frameless == frameless) return;
    window->frameless = frameless;
    DWORD style = frameless ? (WS_POPUP | WS_THICKFRAME | WS_SYSMENU | WS_MAXIMIZEBOX | WS_MINIMIZEBOX)
                            : WS_OVERLAPPEDWINDOW;
    if (window->fullscreen) {   /* restored with this style when fullscreen ends */
        window->saved_style = (LONG)(style | WS_VISIBLE);
        return;
    }
    LONG keep = GetWindowLongW(window->hwnd, GWL_STYLE) & (WS_VISIBLE | WS_MAXIMIZE | WS_MINIMIZE);
    SetWindowLongW(window->hwnd, GWL_STYLE, (LONG)style | keep);
    SetWindowPos(window->hwnd, NULL, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER);
}

void rubraview_pal_window_minimize(rubraview_window_t *window) {
    if (!window || !window->hwnd) return;
    ShowWindow(window->hwnd, SW_MINIMIZE);
}

void rubraview_pal_window_toggle_maximize(rubraview_window_t *window) {
    if (!window || !window->hwnd) return;
    ShowWindow(window->hwnd, IsZoomed(window->hwnd) ? SW_RESTORE : SW_MAXIMIZE);
}

bool rubraview_pal_window_should_close(const rubraview_window_t *window) {
    return window ? window->should_close : true;
}

void rubraview_pal_window_request_close(rubraview_window_t *window) {
    if (window) window->should_close = true;
}

void rubraview_pal_window_keep_open(rubraview_window_t *window) {
    if (window && window->hwnd && IsWindow(window->hwnd)) window->should_close = false;
}


/* ---- §3.19 lifecycle and shell integration ---- */

/* Held for the life of the process: the mutex existing is the signal,
   so releasing it early would make a second instance think it is the
   first. */
static HANDLE g_instance_mutex = NULL;

bool rubraview_pal_instance_claim(void) {
    if (g_instance_mutex) return true;   /* already claimed by this process */

    g_instance_mutex = CreateMutexW(NULL, FALSE, L"Local\\Rubraview_SingleInstance_Mutex");
    if (!g_instance_mutex) return true;  /* cannot tell: behave as if alone */

    /* The mutex is kept even when it already existed — releasing it
       would hand the name to nobody and confuse the next launch. */
    return GetLastError() != ERROR_ALREADY_EXISTS;
}

bool rubraview_pal_instance_hand_over(proven_u8str_view_t path) {
    HWND target = viewer_window();
    if (!target) return false;

    if (IsIconic(target)) ShowWindow(target, SW_RESTORE);
    SetForegroundWindow(target);

    /* An empty path is a legitimate hand-over: "come to the front". */
    if (path.size == 0) return true;

    char *buffer = rubraview_strndup_view(path);   /* whole: a cut one names another file */
    if (!buffer) return true;

    COPYDATASTRUCT data = {
        .dwData = 1,   /* RUBRAVIEW_IPC_CMD_OPEN */
        .cbData = (DWORD)(path.size + 1),
        .lpData = buffer,
    };
    SendMessageW(target, WM_COPYDATA, 0, (LPARAM)&data);
    rubraview_free(buffer);
    return true;
}

static BOOL CALLBACK config_tell_one(HWND hwnd, LPARAM lparam) {
    wchar_t name[64];
    DWORD process = 0;
    GetWindowThreadProcessId(hwnd, &process);
    if (process == GetCurrentProcessId()) return TRUE;
    if (GetClassNameW(hwnd, name, 64) > 0 && rubraview_wcmp(name, RUBRAVIEW_WINDOW_CLASS) == 0) {
        PostMessageW(hwnd, IPC_CONFIG_CHANGED, (WPARAM)lparam, 0);
    }
    return TRUE;
}

void rubraview_pal_instance_tell_config_changed(bool keys) {
    EnumWindows(config_tell_one, keys ? 1 : 0);
}

static BOOL CALLBACK frame_dark_one(HWND hwnd, LPARAM lparam) {
    (void)lparam;
    wchar_t name[64];
    DWORD process = 0;
    GetWindowThreadProcessId(hwnd, &process);
    if (process == GetCurrentProcessId() && GetClassNameW(hwnd, name, 64) > 0 && rubraview_wcmp(name, RUBRAVIEW_WINDOW_CLASS) == 0 &&
        !(GetWindowLongW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) {
        frame_dark(hwnd);
        if (IsWindowVisible(hwnd)) SetWindowPos(hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    return TRUE;
}

void rubraview_pal_windows_dark_frames(bool dark) {
    if ((g_dark_frames != FALSE) == dark) return;
    g_dark_frames = dark ? TRUE : FALSE;
    EnumWindows(frame_dark_one, 0);
}

bool rubraview_pal_take_system_colours_changed(void) {
    bool changed = g_system_colours_changed != 0;
    g_system_colours_changed = 0;
    return changed;
}

int rubraview_pal_instance_take_config_changed(void) {
    int changed = g_config_changed;
    g_config_changed = 0;
    return changed;
}

bool rubraview_pal_instance_send_request(proven_u8str_view_t blob_view, uint32_t wait_ms) {
    const char *blob = (const char *)blob_view.ptr;
    size_t len = (size_t)blob_view.size;
    if (!blob || len == 0 || len > 0x7FFFFFFFu) return false;
    HWND target = NULL;
    for (uint32_t waited = 0;; waited += 100) {
        target = viewer_window();
        if (target || waited >= wait_ms) break;
        Sleep(100);   /* the first of several launches is still making its window */
    }
    if (!target) return false;

    COPYDATASTRUCT data = { .dwData = IPC_REQUEST, .cbData = (DWORD)len, .lpData = (void*)blob };
    DWORD_PTR answer = 0;
    if (!SendMessageTimeoutW(target, WM_COPYDATA, 0, (LPARAM)&data, SMTO_ABORTIFHUNG, 15000, &answer)) return false;

    HWND front = GetAncestor(target, GA_ROOTOWNER);
    if (!front) front = target;
    if (IsIconic(front)) ShowWindow(front, SW_RESTORE);
    SetForegroundWindow(target);
    return true;
}

bool rubraview_pal_choose_take(char **out_blob, size_t *out_len) {
    if (!out_blob || !out_len || g_chosen_count == 0) return false;
    *out_blob = g_chosen[0];
    *out_len = g_chosen_sizes[0];
    g_chosen_count--;
    proven_sys_mem_move(g_chosen, g_chosen + 1, g_chosen_count * sizeof(g_chosen[0]));
    proven_sys_mem_move(g_chosen_sizes, g_chosen_sizes + 1, g_chosen_count * sizeof(g_chosen_sizes[0]));
    return true;
}

bool rubraview_pal_window_alive(uint64_t window) {
    HWND h = (HWND)(uintptr_t)window;
    DWORD_PTR r = 0;
    return h && IsWindow(h) && SendMessageTimeoutW(h, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 2000, &r) != 0;   /* there, and answering */
}

bool rubraview_pal_choose_send(uint64_t to, proven_u8str_view_t blob) {
    HWND target = (HWND)(uintptr_t)to;
    if (!target || !IsWindow(target) || blob.size == 0 || blob.size > 0x7FFFFFFFu) return false;
    COPYDATASTRUCT data = { .dwData = IPC_CHOOSE, .cbData = (DWORD)blob.size, .lpData = (void*)blob.ptr };
    DWORD_PTR answer = 0;
    return SendMessageTimeoutW(target, WM_COPYDATA, 0, (LPARAM)&data, SMTO_ABORTIFHUNG, 5000, &answer) != 0;
}

void rubraview_pal_window_place_over(rubraview_window_t *window, uint64_t over, int32_t width, int32_t height) {
    if (!window || !window->hwnd) return;
    HWND other = (HWND)(uintptr_t)over;
    RECT o;
    UINT dpi = GetDpiForWindow(window->hwnd);
    int w = MulDiv(width, (int)(dpi ? dpi : 96), 96), h = MulDiv(height, (int)(dpi ? dpi : 96), 96);
    if (other && IsWindow(other) && GetWindowRect(other, &o)) {
        HMONITOR mon = MonitorFromWindow(other, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = { .cbSize = sizeof mi };
        int x = (o.left + o.right - w) / 2, y = (o.top + o.bottom - h) / 2;
        if (GetMonitorInfoW(mon, &mi)) {   /* kept on the asker's screen */
            if (w > mi.rcWork.right - mi.rcWork.left) w = mi.rcWork.right - mi.rcWork.left;
            if (h > mi.rcWork.bottom - mi.rcWork.top) h = mi.rcWork.bottom - mi.rcWork.top;
            if (x + w > mi.rcWork.right) x = mi.rcWork.right - w;
            if (y + h > mi.rcWork.bottom) y = mi.rcWork.bottom - h;
            if (x < mi.rcWork.left) x = mi.rcWork.left;
            if (y < mi.rcWork.top) y = mi.rcWork.top;
        }
        SetWindowPos(window->hwnd, NULL, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    } else {
        SetWindowPos(window->hwnd, NULL, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    SetForegroundWindow(window->hwnd);
}

bool rubraview_pal_instance_take_request(char **out_blob, size_t *out_len) {
    if (!out_blob || !out_len || g_request_count == 0) return false;
    *out_blob = g_requests[0];
    *out_len = g_request_sizes[0];
    g_request_count--;
    proven_sys_mem_move(g_requests, g_requests + 1, g_request_count * sizeof(g_requests[0]));
    proven_sys_mem_move(g_request_sizes, g_request_sizes + 1, g_request_count * sizeof(g_request_sizes[0]));
    return true;
}

void rubraview_pal_window_text_input(rubraview_window_t *window, bool on) {
    if (!window || !window->hwnd || window->text_input == on) return;
    if (on) {
        window->text_input = true;
        if (window->saved_imc) ImmAssociateContext(window->hwnd, window->saved_imc);
    } else {
        HIMC imc = ImmGetContext(window->hwnd);
        if (imc) {
            ImmNotifyIME(imc, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
            ImmReleaseContext(window->hwnd, imc);
        }
        window->text_input = false;
        window->high_surrogate = 0;
        ImmAssociateContext(window->hwnd, NULL);   /* K5: keys are keys again */
    }
}

void rubraview_pal_window_drop_typed(rubraview_window_t *window) {
    if (!window || !window->hwnd) return;
    MSG msg;
    while (PeekMessageW(&msg, window->hwnd, WM_CHAR, WM_CHAR, PM_REMOVE)) {}   /* TranslateMessage queued it with the key */
    window->drop_held = true;   /* held down, it would go on typing itself: those go too, until another key types */
}

bool rubraview_pal_window_text_input_on(const rubraview_window_t *window) {
    return window && window->text_input;
}

void rubraview_pal_window_focus(rubraview_window_t *window) {
    if (!window || !window->hwnd) return;
    SetForegroundWindow(window->hwnd);
    SetFocus(window->hwnd);
}

void rubraview_pal_window_text_ime(rubraview_window_t *window, bool ime) {
    if (!window || !window->hwnd || !window->text_input) return;
    if (ime) {
        if (window->saved_imc) ImmAssociateContext(window->hwnd, window->saved_imc);
        return;
    }
    HIMC imc = ImmGetContext(window->hwnd);
    if (imc) {
        ImmNotifyIME(imc, NI_COMPOSITIONSTR, CPS_CANCEL, 0);   /* a syllable half built goes, not into the password */
        ImmReleaseContext(window->hwnd, imc);
    }
    ImmAssociateContext(window->hwnd, NULL);
}

void rubraview_pal_window_accept_drops(rubraview_window_t *window, bool accept) {
    if (!window || !window->hwnd) return;
    if (!accept) {
        if (window->drop_target) {
            RevokeDragDrop(window->hwnd);
            window->drop_target->window = NULL;
            window->drop_target->iface.lpVtbl->Release(&window->drop_target->iface);
            window->drop_target = NULL;
        }
        DragAcceptFiles(window->hwnd, FALSE);
        return;
    }
    if (window->drop_target) return;
    /* §3.19.2: OLE's drop target hears browsers and archive managers as
       well as Explorer. It needs OLE on this thread (the main thread's
       apartment is already single-threaded, so this only adds OLE). When
       it cannot be had, WM_DROPFILES still takes files from Explorer. */
    rv_drop_target_t *t = (rv_drop_target_t*)rubraview_alloc_zero(1, sizeof(*t));
    if (t && SUCCEEDED(OleInitialize(NULL))) {
        t->iface.lpVtbl = &g_drop_target_vtbl;
        t->refs = 1;
        t->window = window;
        if (SUCCEEDED(RegisterDragDrop(window->hwnd, &t->iface))) {
            window->drop_target = t;
            return;
        }
    }
    rubraview_free(t);
    DragAcceptFiles(window->hwnd, TRUE);
}

/* ---- §3.19.3 file associations ---- */

/* Writes one string value, creating the key. */
static bool write_key(HKEY root, const WCHAR *subkey, const WCHAR *value_name, const WCHAR *value) {
    HKEY key = NULL;
    if (RegCreateKeyExW(root, subkey, 0, NULL, 0, KEY_WRITE, NULL, &key, NULL) != ERROR_SUCCESS) {
        return false;
    }
    LONG result = RegSetValueExW(key, value_name, 0, REG_SZ, (const BYTE*)value,
                                 (DWORD)((rubraview_wlen(value) + 1) * sizeof(WCHAR)));
    RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

/* Splits the caller's ';'-separated list, calling `each` per extension.
   Both register and unregister walk it the same way, which is what keeps
   them from disagreeing about what was written. */
static bool for_each_extension(proven_u8str_view_t list, bool (*each)(const WCHAR *ext, const WCHAR *progid)) {
    bool all_ok = true;
    size_t start = 0;

    for (size_t i = 0; i <= list.size; ++i) {
        if (i != list.size && list.ptr[i] != ';') continue;
        size_t length = i - start;
        if (length == 0 || length > 16) { start = i + 1; continue; }

        char narrow[32];
        proven_sys_mem_copy(narrow, list.ptr + start, length);
        narrow[length] = '\0';

        WCHAR ext[64];
        WCHAR progid[128];
        ext[0] = L'.';
        int written = MultiByteToWideChar(CP_UTF8, 0, narrow, -1, ext + 1, 62);
        if (written > 0) {
            rubraview_wcopy_a(progid, L"Rubraview.");
            rubraview_wcat_a(progid, ext + 1);
            if (!each(ext, progid)) all_ok = false;
        }
        start = i + 1;
    }
    return all_ok;
}

static HKEY g_shell_root = HKEY_CURRENT_USER;   /* where the next registration writes; main thread only */

#define SHELL_WAS L"Rubraview.Was"   /* the type's default before us, kept under the extension */
#define SHELL_OURS L"Rubraview.Ours" /* RV-191: under an extension's DefaultIcon that we wrote */

/* RV-174 (RFC-0004 §4, owner 2026-10-26): Windows' Default apps lists the program by its capabilities, each type
   it registered named there with its ProgID; RegisteredApplications points at them. */
#define SHELL_CAPS  L"Software\\Rubraview\\Capabilities"
#define SHELL_ASSOC SHELL_CAPS L"\\FileAssociations"
#define SHELL_APPS  L"Software\\RegisteredApplications"

/* A key's default string; false when it has none. */
static bool read_default(HKEY root, const WCHAR *subkey, WCHAR *out, DWORD out_bytes) {
    HKEY key = NULL;
    out[0] = 0;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &key) != ERROR_SUCCESS) return false;
    DWORD type = 0, size = out_bytes;
    bool ok = RegQueryValueExW(key, NULL, NULL, &type, (BYTE*)out, &size) == ERROR_SUCCESS && type == REG_SZ;
    RegCloseKey(key);
    return ok;
}

/* Removes a key that holds no value and no key. */
static void delete_if_empty(HKEY root, const WCHAR *subkey) {
    HKEY key = NULL;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &key) != ERROR_SUCCESS) return;
    DWORD keys = 1, values = 1;
    LONG got = RegQueryInfoKeyW(key, NULL, NULL, NULL, &keys, NULL, NULL, &values, NULL, NULL, NULL, NULL);
    RegCloseKey(key);
    if (got == ERROR_SUCCESS && keys == 0 && values == 0) RegDeleteKeyW(root, subkey);
}

/* 1.25.0 (owner, 2026-10-20): the icon a type of file shows in Explorer — the resource ID in
   rubraview.rc: 2 a film, 3 text, 4 a picture, 5 a book (a comic archive, EPUB, PDF), 6 music (RV-189), 7 a box (a plain
   archive, RV-275); the program's own (1) for the rest. */
#define ICON_ROW(ext, opens, shell, lossless) ext "."
static int icon_for_ext(const WCHAR *ext) {
    static const struct { int id; const WCHAR *list; } KINDS[] = {
        { 2, L".mp4.m4v.mkv.webm.avi.mov.wmv.flv.mpg.mpeg.ts.m2ts.mts.3gp.ogv.asf.vob." },
        { 3, L".txt.text.md.log.nfo.ini.csv.json.xml.srt.ass.smi.vtt." },
        { 4, L".jpg.jpeg.jpe.jfif.png.apng.gif.webp.bmp.dib.tif.tiff.avif.heic.heif.jxl.ico.tga.psd.svg.dds.qoi." },
        { 5, L".cbz.cbr.cb7.cbt.epub.pdf." },
        { 6, L"." RUBRAVIEW_AUDIO_EXTS(ICON_ROW) },   /* RV-189; RV-319: every row of audio_exts.h */
        { 7, L".zip.rar.7z.tar.alz.egg.azo." },   /* RV-275 */
        { 8, L".m3u8.m3u.pls.rvlist." },   /* RV-282 (owner, 2026-11-14): the playlists, a list (were the music's notes) */
    };
    WCHAR probe[72];
    size_t n = rubraview_wlen(ext);
    if (n == 0 || n + 2 > sizeof(probe) / sizeof(probe[0])) return 1;
    for (size_t i = 0; i < n; ++i) probe[i] = (WCHAR)rubraview_wascii_lower(ext[i]);
    probe[n] = L'.';
    probe[n + 1] = 0;
    for (size_t k = 0; k < sizeof(KINDS) / sizeof(KINDS[0]); ++k)
        if (rubraview_wstr(KINDS[k].list, probe)) return KINDS[k].id;
    return 1;
}

static bool register_one(const WCHAR *ext, const WCHAR *progid) {
    WCHAR exe[MAX_PATH * 2];
    if (GetModuleFileNameW(NULL, exe, (DWORD)(sizeof(exe) / sizeof(exe[0]))) == 0) return false;

    WCHAR command[MAX_PATH * 3];
    rubraview_wcopy_a(command, L"\"");
    rubraview_wcat_a(command, exe);
    rubraview_wcat_a(command, L"\" \"%1\"");

    WCHAR subkey[256];

    rubraview_wcopy_a(subkey, L"Software\\Classes\\");
    rubraview_wcat_a(subkey, progid);
    rubraview_wcat_a(subkey, L"\\shell\\open\\command");
    if (!write_key(g_shell_root, subkey, NULL, command)) return false;

    /* D-255 (owner, 2026-11-02: "파일 형식은 철저하게 영어로"): the type named in English, "JPG Picture"; with no name
       Windows makes one in its own language ("JPG 파일"). The type's key's default and its FriendlyTypeName. */
    {
        char narrow[64], name[64];
        WCHAR wide[64];
        int n = WideCharToMultiByte(CP_UTF8, 0, ext, -1, narrow, (int)sizeof narrow, NULL, NULL);
        if (n > 1 && rubraview_shell_type_name(proven_u8str_view_from_bytes(narrow, (size_t)n - 1), name, sizeof name) > 0 &&
            MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, 64) > 0) {
            rubraview_wcopy_a(subkey, L"Software\\Classes\\");
            rubraview_wcat_a(subkey, progid);
            write_key(g_shell_root, subkey, NULL, wide);
            write_key(g_shell_root, subkey, L"FriendlyTypeName", wide);
        }
    }

    rubraview_wcopy_a(subkey, L"Software\\Classes\\");
    rubraview_wcat_a(subkey, progid);
    rubraview_wcat_a(subkey, L"\\DefaultIcon");
    WCHAR icon[MAX_PATH * 2 + 8];
    rubraview_wcopy_a(icon, exe);
    int id = icon_for_ext(ext);
    WCHAR which[4] = { L',', L'-', (WCHAR)(L'0' + id), 0 };   /* ",-2" to ",-8", the resource by ID; 1 is the first, ",0" */
    rubraview_wcat_a(icon, id > 1 && id <= 9 ? which : L",0");
    write_key(g_shell_root, subkey, NULL, icon);

    /* RV-191: the same icon on the extension itself. While another program also offers to open the type (Photos for
       .jxl, System Information for .nfo) and the reader has chosen none, Explorer takes no program's icon and shows a
       blank one; the extension's own DefaultIcon is what it shows then. A chosen program's icon still comes first.
       One another program put there is left alone. */
    rubraview_wcopy_a(subkey, L"Software\\Classes\\");
    rubraview_wcat_a(subkey, ext);
    rubraview_wcat_a(subkey, L"\\DefaultIcon");
    WCHAR held[MAX_PATH * 2 + 8];
    HKEY mine = NULL;
    bool ours = RegOpenKeyExW(g_shell_root, subkey, 0, KEY_READ, &mine) == ERROR_SUCCESS &&
                RegQueryValueExW(mine, SHELL_OURS, NULL, NULL, NULL, NULL) == ERROR_SUCCESS;
    if (mine) RegCloseKey(mine);
    if (ours || !read_default(g_shell_root, subkey, held, sizeof(held)) || !held[0]) {
        write_key(g_shell_root, subkey, NULL, icon);
        write_key(g_shell_root, subkey, SHELL_OURS, L"");
    }

    /* Also among the programs "Open with" offers for the type, whoever
       its default is. */
    rubraview_wcopy_a(subkey, L"Software\\Classes\\");
    rubraview_wcat_a(subkey, ext);
    rubraview_wcat_a(subkey, L"\\OpenWithProgids");
    write_key(g_shell_root, subkey, progid, L"");
    write_key(g_shell_root, SHELL_ASSOC, ext, progid);   /* RV-174: among Default apps' types */

    /* The extension points at the ProgID. Under HKCU no administrator
       rights are needed and nothing another user relies on is touched;
       under HKLM (every user) the caller has asked for exactly that. */
    rubraview_wcopy_a(subkey, L"Software\\Classes\\");
    rubraview_wcat_a(subkey, ext);
    /* Whose the type was is kept beside it, and given back on removal. */
    WCHAR was[128];
    if (read_default(g_shell_root, subkey, was, sizeof(was)) && was[0] && rubraview_wcmp(was, progid) != 0) {
        write_key(g_shell_root, subkey, SHELL_WAS, was);
    }
    return write_key(g_shell_root, subkey, NULL, progid);
}

/* Deletes a key and everything under it. */
static void delete_tree(HKEY root, const WCHAR *subkey) {
    RegDeleteTreeW(root, subkey);
}

static bool unregister_one(const WCHAR *ext, const WCHAR *progid) {
    WCHAR subkey[256];

    rubraview_wcopy_a(subkey, L"Software\\Classes\\");
    rubraview_wcat_a(subkey, progid);
    delete_tree(g_shell_root, subkey);

    /* Under the extension only what registering wrote is taken back: the
       default when it still points at us (the program it was before is
       put back), our "Open with" entry, and the note of whose it was.
       Another program's entries, and a choice made since, stay; the key
       goes only when nothing is left in it (VM, 2026-10-09: removing the
       whole key would have taken another program's entries with it). */
    rubraview_wcopy_a(subkey, L"Software\\Classes\\");
    rubraview_wcat_a(subkey, ext);

    HKEY key = NULL;
    if (RegOpenKeyExW(g_shell_root, subkey, 0, KEY_READ | KEY_SET_VALUE, &key) != ERROR_SUCCESS) return true;
    WCHAR value[128], was[128];
    DWORD size = sizeof(value), type = 0;
    bool ours = RegQueryValueExW(key, NULL, NULL, &type, (BYTE*)value, &size) == ERROR_SUCCESS &&
                type == REG_SZ && rubraview_wcmp(value, progid) == 0;
    size = sizeof(was);
    bool had = RegQueryValueExW(key, SHELL_WAS, NULL, &type, (BYTE*)was, &size) == ERROR_SUCCESS && type == REG_SZ && was[0];
    if (ours) {
        if (had) RegSetValueExW(key, NULL, 0, REG_SZ, (const BYTE*)was, (DWORD)((rubraview_wlen(was) + 1) * sizeof(WCHAR)));
        else RegDeleteValueW(key, NULL);
    }
    RegDeleteValueW(key, SHELL_WAS);
    RegCloseKey(key);

    WCHAR icon_key[300];   /* RV-191: the extension's icon, when we put it there */
    rubraview_wcopy_a(icon_key, subkey);
    rubraview_wcat_a(icon_key, L"\\DefaultIcon");
    HKEY icon = NULL;
    if (RegOpenKeyExW(g_shell_root, icon_key, 0, KEY_READ, &icon) == ERROR_SUCCESS) {
        bool mine = RegQueryValueExW(icon, SHELL_OURS, NULL, NULL, NULL, NULL) == ERROR_SUCCESS;
        RegCloseKey(icon);
        if (mine) RegDeleteTreeW(g_shell_root, icon_key);
    }

    WCHAR with[300];
    rubraview_wcopy_a(with, subkey);
    rubraview_wcat_a(with, L"\\OpenWithProgids");
    HKEY open_with = NULL;
    if (RegOpenKeyExW(g_shell_root, with, 0, KEY_SET_VALUE, &open_with) == ERROR_SUCCESS) {
        RegDeleteValueW(open_with, progid);
        RegCloseKey(open_with);
    }
    delete_if_empty(g_shell_root, with);
    delete_if_empty(g_shell_root, subkey);

    HKEY assoc = NULL;   /* RV-174 */
    if (RegOpenKeyExW(g_shell_root, SHELL_ASSOC, 0, KEY_SET_VALUE, &assoc) == ERROR_SUCCESS) {
        RegDeleteValueW(assoc, ext);
        RegCloseKey(assoc);
    }
    return true;
}

/* RV-174: the program among Default apps while it has a type registered; gone with its last. */
static void shell_capabilities(bool any) {
    if (any) {
        WCHAR exe[MAX_PATH * 2], icon[MAX_PATH * 2 + 4];
        if (GetModuleFileNameW(NULL, exe, (DWORD)(sizeof(exe) / sizeof(exe[0]))) == 0) return;
        rubraview_wcopy_a(icon, exe);
        rubraview_wcat_a(icon, L",0");
        write_key(g_shell_root, SHELL_CAPS, L"ApplicationName", L"Rubraview");
        write_key(g_shell_root, SHELL_CAPS, L"ApplicationDescription", L"Pictures, books, films, music and text in one viewer");
        write_key(g_shell_root, SHELL_CAPS, L"ApplicationIcon", icon);
        write_key(g_shell_root, SHELL_APPS, L"Rubraview", SHELL_CAPS);
        return;
    }
    HKEY key = NULL;
    DWORD values = 1;
    if (RegOpenKeyExW(g_shell_root, SHELL_ASSOC, 0, KEY_READ, &key) == ERROR_SUCCESS) {
        RegQueryInfoKeyW(key, NULL, NULL, NULL, NULL, NULL, NULL, &values, NULL, NULL, NULL, NULL);
        RegCloseKey(key);
    } else {
        values = 0;
    }
    if (values > 0) return;   /* a type of ours is left */
    delete_tree(g_shell_root, SHELL_CAPS);
    delete_if_empty(g_shell_root, L"Software\\Rubraview");
    if (RegOpenKeyExW(g_shell_root, SHELL_APPS, 0, KEY_SET_VALUE, &key) == ERROR_SUCCESS) {
        RegDeleteValueW(key, L"Rubraview");
        RegCloseKey(key);
    }
}

/* Is this process allowed to write under HKLM? */
static bool shell_can_write_machine(void) {
    HKEY key = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"Software\\Classes", 0, KEY_WRITE, &key) != ERROR_SUCCESS) return false;
    RegCloseKey(key);
    return true;
}

bool rubraview_pal_shell_register_for(proven_u8str_view_t extensions_semicolon_list, bool all_users) {
    if (all_users && !shell_can_write_machine()) return false;
    g_shell_root = all_users ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    bool ok = for_each_extension(extensions_semicolon_list, register_one);
    shell_capabilities(true);
    g_shell_root = HKEY_CURRENT_USER;
    /* Explorer caches associations; without this the change does not
       show until the next sign-in. */
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
    return ok;
}

bool rubraview_pal_shell_unregister_for(proven_u8str_view_t extensions_semicolon_list, bool all_users) {
    if (all_users && !shell_can_write_machine()) return false;
    g_shell_root = all_users ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    bool ok = for_each_extension(extensions_semicolon_list, unregister_one);
    shell_capabilities(false);
    g_shell_root = HKEY_CURRENT_USER;
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
    return ok;
}

bool rubraview_pal_shell_register(proven_u8str_view_t extensions_semicolon_list) {
    return rubraview_pal_shell_register_for(extensions_semicolon_list, false);
}

bool rubraview_pal_shell_unregister(proven_u8str_view_t extensions_semicolon_list) {
    return rubraview_pal_shell_unregister_for(extensions_semicolon_list, false);
}

bool rubraview_pal_shell_run_elevated(proven_u8str_view_t arguments, int *out_exit_code) {
    WCHAR exe[MAX_PATH * 2];
    if (GetModuleFileNameW(NULL, exe, (DWORD)(sizeof(exe) / sizeof(exe[0]))) == 0) return false;
    WCHAR args[1024];
    int n = MultiByteToWideChar(CP_UTF8, 0, (LPCCH)arguments.ptr, (int)arguments.size, args, 1023);
    if (n <= 0) return false;
    args[n] = 0;
    SHELLEXECUTEINFOW info = { .cbSize = sizeof(info) };
    info.fMask = SEE_MASK_NOCLOSEPROCESS;
    info.lpVerb = L"runas";      /* Windows asks for an administrator here */
    info.lpFile = exe;
    info.lpParameters = args;
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info) || !info.hProcess) return false;   /* refused at the prompt */
    /* Registering the menu's package can take a while. */
    WaitForSingleObject(info.hProcess, 240000);
    DWORD code = 1;
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    if (out_exit_code) *out_exit_code = (int)code;
    return true;
}

bool rubraview_pal_shell_reveal(proven_u8str_view_t path) {
    WCHAR wide[MAX_PATH * 2];
    if (path.size == 0 || path.size > INT_MAX) return false;
    if (rubraview_stream_is_address(path)) return false;   /* RV-157: a station has no folder */
    int n = MultiByteToWideChar(CP_UTF8, 0, (LPCCH)path.ptr, (int)path.size, wide, (int)(sizeof(wide) / sizeof(wide[0])) - 1);
    if (n <= 0) return false;
    wide[n] = L'\0';
    /* The shell names a file with backslashes only. */
    for (int i = 0; i < n; ++i) if (wide[i] == L'/') wide[i] = L'\\';
    PIDLIST_ABSOLUTE item = ILCreateFromPathW(wide);
    if (!item) return false;
    /* The folder's own window if one is open, a new one otherwise. */
    HRESULT hr = SHOpenFolderAndSelectItems(item, 0, NULL, 0);
    ILFree(item);
    return SUCCEEDED(hr);
}

bool rubraview_pal_shell_open_folder(proven_u8str_view_t path, bool make) {
    WCHAR wide[MAX_PATH * 2];
    if (path.size == 0 || path.size > INT_MAX) return false;
    int n = MultiByteToWideChar(CP_UTF8, 0, (LPCCH)path.ptr, (int)path.size, wide, (int)(sizeof(wide) / sizeof(wide[0])) - 1);
    if (n <= 0) return false;
    wide[n] = L'\0';
    for (int i = 0; i < n; ++i) if (wide[i] == L'/') wide[i] = L'\\';
    while (n > 3 && wide[n - 1] == L'\\') wide[--n] = L'\0';
    DWORD at = GetFileAttributesW(wide);
    if (at == INVALID_FILE_ATTRIBUTES) {
        if (!make || SHCreateDirectoryExW(NULL, wide, NULL) != ERROR_SUCCESS) return false;
        at = GetFileAttributesW(wide);
        if (at == INVALID_FILE_ATTRIBUTES) return false;
    }
    if (!(at & FILE_ATTRIBUTE_DIRECTORY)) return rubraview_pal_shell_reveal(path);   /* a file: shown, not run */
    PIDLIST_ABSOLUTE item = ILCreateFromPathW(wide);
    if (!item) return false;
    /* the folder itself opened, as Explorer's double click does */
    SHELLEXECUTEINFOW info = { .cbSize = sizeof(info), .fMask = SEE_MASK_IDLIST, .lpVerb = L"open",
                               .lpIDList = item, .nShow = SW_SHOWNORMAL };
    BOOL ok = ShellExecuteExW(&info);
    ILFree(item);
    return ok != FALSE;
}

/* RV-304: the started program's own, never Rubraview's: no handle of ours given, out of any job we are in (a job
   that does not let it go: as it is), its folder the file's. */
static bool start_command(const WCHAR *program, WCHAR *command, const WCHAR *folder) {
    const DWORD flags[2] = { CREATE_BREAKAWAY_FROM_JOB | CREATE_NEW_PROCESS_GROUP | CREATE_DEFAULT_ERROR_MODE,
                             CREATE_NEW_PROCESS_GROUP | CREATE_DEFAULT_ERROR_MODE };
    for (int k = 0; k < 2; ++k) {
        STARTUPINFOW si = { .cb = sizeof(si) };
        PROCESS_INFORMATION pi = { 0 };
        if (CreateProcessW(program, command, NULL, NULL, FALSE, flags[k], NULL, folder, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return true;
        }
        if (GetLastError() != ERROR_ACCESS_DENIED) return false;   /* refused the breakaway: once more without it */
    }
    return false;
}

static bool start_process(WCHAR *wide, size_t n, const WCHAR *folder) {
    WCHAR command[MAX_PATH * 2 + 4];
    if (n + 3 > sizeof(command) / sizeof(command[0])) return false;
    command[0] = L'"';
    for (size_t i = 0; i < n; ++i) command[i + 1] = wide[i];
    command[n + 1] = L'"';
    command[n + 2] = L'\0';
    return start_command(wide, command, folder);
}

/* RV-304: a PowerShell script as Explorer's "Run with PowerShell" runs it (SystemFileAssociations\.ps1\Shell\0): the
   policy left alone when it is AllSigned, else Bypass for this one process; the path in single quotes, each ' doubled, and each of the curly ones
   PowerShell takes for it (U+2018 to U+201B): the rest of such a name would be a command (RV-414, G-46). */
static bool start_powershell(const WCHAR *wide, size_t n, const WCHAR *folder) {
    WCHAR program[MAX_PATH], command[MAX_PATH * 4 + 256];
    UINT at = GetSystemDirectoryW(program, MAX_PATH);
    static const WCHAR tail[] = L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    if (at == 0 || at + sizeof(tail) / sizeof(tail[0]) >= MAX_PATH) return false;
    proven_sys_mem_copy(program + at, tail, sizeof(tail));
    static const WCHAR head[] = L"powershell.exe -NoLogo -Command \"if ((Get-ExecutionPolicy) -ne 'AllSigned') { Set-ExecutionPolicy -Scope Process Bypass }; & '";
    size_t k = sizeof(head) / sizeof(head[0]) - 1;
    proven_sys_mem_copy(command, head, k * sizeof(WCHAR));
    for (size_t i = 0; i < n; ++i) {
        if (k + 8 >= sizeof(command) / sizeof(command[0])) return false;
        if (wide[i] == L'\'' || (wide[i] >= 0x2018 && wide[i] <= 0x201B)) command[k++] = wide[i];
        command[k++] = wide[i];
    }
    command[k++] = L'\'';
    command[k++] = L'"';
    command[k] = L'\0';
    return start_command(program, command, folder);
}

bool rubraview_pal_shell_open_file(proven_u8str_view_t path, int kind) {
    WCHAR wide[MAX_PATH * 2], folder[MAX_PATH * 2], zone[MAX_PATH * 2 + 20];
    if (path.size == 0 || path.size > INT_MAX) return false;
    int n = MultiByteToWideChar(CP_UTF8, 0, (LPCCH)path.ptr, (int)path.size, wide, (int)(sizeof(wide) / sizeof(wide[0])) - 1);
    if (n <= 0) return false;
    wide[n] = L'\0';
    for (int i = 0; i < n; ++i) if (wide[i] == L'/') wide[i] = L'\\';
    DWORD at = GetFileAttributesW(wide);
    if (at == INVALID_FILE_ATTRIBUTES || (at & FILE_ATTRIBUTE_DIRECTORY)) return false;
    proven_sys_mem_copy(folder, wide, ((size_t)n + 1) * sizeof(WCHAR));
    WCHAR *sep = rubraview_wrchr(folder, L'\\');
    if (sep) sep[sep == folder + 2 && folder[1] == L':' ? 1 : 0] = L'\0';   /* C:\ keeps its backslash */
    /* a file from another computer goes through Windows, which warns of it as Explorer does */
    bool marked = false;
    if ((size_t)n + 17 < sizeof(zone) / sizeof(zone[0])) {
        proven_sys_mem_copy(zone, wide, (size_t)n * sizeof(WCHAR));
        proven_sys_mem_copy(zone + n, L":Zone.Identifier", 17 * sizeof(WCHAR));
        marked = GetFileAttributesW(zone) != INVALID_FILE_ATTRIBUTES;
    }
    if (kind == RUBRAVIEW_LAUNCH_PROCESS && !marked) {
        if (start_process(wide, (size_t)n, sep ? folder : NULL)) return true;
        /* one that asks to be administrator (ERROR_ELEVATION_REQUIRED): Windows starts it, UAC asking */
    }
    if (kind == RUBRAVIEW_LAUNCH_POWERSHELL && !marked && start_powershell(wide, (size_t)n, sep ? folder : NULL)) return true;
    /* RV-306 (owner, 2026-11-19: "파일 확장자도 마찬가지로 레지스트리 검색해서 우리가 직접 처리 ... 연결된 프로그램으로 바로
       열고"): the type's default verb read from the registry (rubraview_shellverbs_list, as the right-click list reads
       them) and its command line run as a process of its own; a verb only Windows can run (an app's DelegateExecute,
       no command line), or a file from another computer, goes to ShellExecuteEx below */
    if (kind == RUBRAVIEW_LAUNCH_SHELL && !marked) {
        static rubraview_shellverb_t verbs[RUBRAVIEW_SHELLVERBS_MAX];
        char utf8[MAX_PATH * 4];
        if (WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8, (int)sizeof utf8, NULL, NULL) > 0) {
            size_t count = rubraview_pal_shellverbs_list(utf8, false, false, 1, verbs, RUBRAVIEW_SHELLVERBS_MAX);
            const rubraview_shellverb_t *pick = NULL;
            for (size_t i = 0; i < count && !pick; ++i) if (verbs[i].is_default) pick = &verbs[i];
            const char *one[1] = { utf8 };
            if (pick && !pick->by_shell && rubraview_pal_shellverbs_run(pick, one, 1)) return true;
        }
    }
    /* the default verb, as a double click; no association asks "Open with" */
    SHELLEXECUTEINFOW info = { .cbSize = sizeof(info), .fMask = SEE_MASK_INVOKEIDLIST, .lpFile = wide,
                               .lpDirectory = sep ? folder : NULL, .nShow = SW_SHOWNORMAL };
    return ShellExecuteExW(&info) != FALSE;
}

bool rubraview_pal_shell_edit_text(proven_u8str_view_t path) {
    WCHAR wide[MAX_PATH * 2], quoted[MAX_PATH * 2 + 4];
    if (path.size == 0 || path.size > INT_MAX) return false;
    int n = MultiByteToWideChar(CP_UTF8, 0, (LPCCH)path.ptr, (int)path.size, wide, (int)(sizeof(wide) / sizeof(wide[0])) - 1);
    if (n <= 0) return false;
    wide[n] = L'\0';
    for (int i = 0; i < n; ++i) if (wide[i] == L'/') wide[i] = L'\\';
    DWORD at = GetFileAttributesW(wide);
    if (at == INVALID_FILE_ATTRIBUTES || (at & FILE_ATTRIBUTE_DIRECTORY)) return false;
    SHELLEXECUTEINFOW edit = { .cbSize = sizeof(edit), .fMask = SEE_MASK_FLAG_NO_UI, .lpVerb = L"edit", .lpFile = wide, .nShow = SW_SHOWNORMAL };
    if (ShellExecuteExW(&edit)) return true;
    quoted[0] = L'"';
    for (int i = 0; i < n; ++i) quoted[i + 1] = wide[i];
    quoted[n + 1] = L'"';
    quoted[n + 2] = L'\0';
    return (INT_PTR)ShellExecuteW(NULL, L"open", L"notepad.exe", quoted, NULL, SW_SHOWNORMAL) > 32;
}

void rubraview_pal_shell_open_default_apps(void) {
    ShellExecuteW(NULL, L"open", L"ms-settings:defaultapps", NULL, NULL, SW_SHOWNORMAL);
}

bool rubraview_pal_shell_open_web(const char *https_url) {
    WCHAR wide[512];
    if (!https_url || rubraview_cstr_cmp_n(https_url, rubraview_bytes_view("https://", 8)) != 0 ||
        MultiByteToWideChar(CP_UTF8, 0, https_url, -1, wide, 512) <= 0) return false;
    return (INT_PTR)ShellExecuteW(NULL, L"open", wide, NULL, NULL, SW_SHOWNORMAL) > 32;
}

#endif /* _WIN32 */

bool rubraview_pal_window_monitor_size(const rubraview_window_t *window, int32_t *out_width, int32_t *out_height) {
    if (!window || !window->hwnd || !out_width || !out_height) return false;
    MONITORINFO mi = { .cbSize = sizeof(mi) };
    if (!GetMonitorInfoW(MonitorFromWindow(window->hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return false;
    *out_width = (int32_t)(mi.rcMonitor.right - mi.rcMonitor.left);
    *out_height = (int32_t)(mi.rcMonitor.bottom - mi.rcMonitor.top);
    return *out_width > 0 && *out_height > 0;
}

bool rubraview_pal_window_work_area(const rubraview_window_t *window, int32_t *out_x, int32_t *out_y, int32_t *out_width, int32_t *out_height) {
    if (!window || !window->hwnd || !out_x || !out_y || !out_width || !out_height) return false;
    MONITORINFO mi = { .cbSize = sizeof(mi) };
    if (!GetMonitorInfoW(MonitorFromWindow(window->hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return false;
    *out_x = (int32_t)mi.rcWork.left;
    *out_y = (int32_t)mi.rcWork.top;
    *out_width = (int32_t)(mi.rcWork.right - mi.rcWork.left);
    *out_height = (int32_t)(mi.rcWork.bottom - mi.rcWork.top);
    return *out_width > 0 && *out_height > 0;
}

bool rubraview_pal_system_light(void) {   /* RV-368 */
    DWORD v = 0, size = sizeof v;
    LSTATUS r = RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
                             RRF_RT_REG_DWORD, NULL, &v, &size);
    return r == ERROR_SUCCESS && v != 0;
}
