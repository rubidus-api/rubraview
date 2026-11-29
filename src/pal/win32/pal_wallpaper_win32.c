/* RV-332 (RFC-0011 A4, D-417; owner 2026-11-28: "좋습니다. 이건 우클릭 메뉴에 들어가는게 좋다고 생각됩니다."): a
   picture made the desktop's wallpaper through Windows' own IDesktopWallpaper: on every monitor or the one a window
   is on, filled, fitted, stretched, centred, tiled or spanned. */
#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>
#include "rubraview/core.h"
#include "rubraview/pal/pal_window.h"
#include "rubraview/pal/pal_fs.h"

static const IID RV_IID_IDesktopWallpaper = { 0xB92B56A9, 0x8B55, 0x4E14, { 0x9A, 0x89, 0x01, 0x99, 0xBB, 0xB6, 0xF9, 0x3B } };

bool rubraview_pal_set_wallpaper(proven_u8str_view_t path, int32_t position, void *only_window) {
    WCHAR wpath[4096];
    if (path.size == 0 || !rubraview_pal_path_wide(path, wpath, 4096)) return false;
    if (wpath[0] == L'\\' && wpath[1] == L'\\' && wpath[2] == L'?' && wpath[3] == L'\\') return false;   /* Windows takes the usual form only */
    static const DESKTOP_WALLPAPER_POSITION POS[6] = { DWPOS_FILL, DWPOS_FIT, DWPOS_STRETCH, DWPOS_CENTER, DWPOS_TILE, DWPOS_SPAN };
    if (position < 0 || position > 5) position = 0;
    HRESULT init = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IDesktopWallpaper *dw = NULL;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(&CLSID_DesktopWallpaper, NULL, CLSCTX_ALL, &RV_IID_IDesktopWallpaper, (void **)&dw)) && dw) {
        LPWSTR monitor = NULL;   /* NULL: every monitor */
        if (only_window) {   /* the monitor the window is on: the one whose rectangle is that monitor's */
            MONITORINFO mi = { .cbSize = sizeof mi };
            HMONITOR hm = MonitorFromWindow((HWND)only_window, MONITOR_DEFAULTTONEAREST);
            UINT n = 0;
            if (hm && GetMonitorInfoW(hm, &mi) && SUCCEEDED(IDesktopWallpaper_GetMonitorDevicePathCount(dw, &n)))
                for (UINT i = 0; i < n && !monitor; ++i) {
                    LPWSTR id = NULL;
                    RECT r;
                    if (FAILED(IDesktopWallpaper_GetMonitorDevicePathAt(dw, i, &id)) || !id) continue;
                    if (SUCCEEDED(IDesktopWallpaper_GetMonitorRECT(dw, id, &r)) && EqualRect(&r, &mi.rcMonitor)) monitor = id;
                    else CoTaskMemFree(id);
                }
        }
        ok = SUCCEEDED(IDesktopWallpaper_SetPosition(dw, POS[position])) && SUCCEEDED(IDesktopWallpaper_SetWallpaper(dw, monitor, wpath));
        if (monitor) CoTaskMemFree(monitor);
        IDesktopWallpaper_Release(dw);
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return ok;
}
