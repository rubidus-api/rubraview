#ifdef _WIN32
#define COBJMACROS
#include "rubraview/pal/pal_wide.h"
#include "rubraview/core.h"
#include <windows.h>
#include <stdio.h>
#include <shobjidl.h>
#include <commdlg.h>
#include <stdbool.h>
#include "rubraview/pal/pal_file_dialog.h"

static proven_u8str_view_t win32_wstr_to_u8str(proven_arena_t *arena, const WCHAR *wstr) {
    if (!wstr || !arena) return (proven_u8str_view_t){0};
    int utf8_len = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, NULL, 0, NULL, NULL);
    if (utf8_len <= 0) return (proven_u8str_view_t){0};

    proven_result_mem_mut_t res = proven_arena_alloc(arena, (proven_size_t)utf8_len);
    if (!proven_is_ok(res.err)) return (proven_u8str_view_t){0};

    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, (char*)res.value.ptr, utf8_len, NULL, NULL);
    return (proven_u8str_view_t){
        .ptr = (const proven_byte_t *)(const char*)res.value.ptr,
        .size = (proven_size_t)(utf8_len - 1), /* Exclude null terminator from length */
    };
}

/* IShellItem's IID, here so the dialog needs no uuid library. */
static const GUID RV_IID_IShellItem_FD = {0x43826D1E, 0xE718, 0x42EE, {0xBC, 0x55, 0xA1, 0xE2, 0x61, 0xC3, 0x7B, 0xFE}};

/* RV-280: the folder the dialog starts in, over the one Windows remembers; one not there is left to Windows. */
static void apply_folder(IFileDialog *pfd, const rubraview_file_dialog_opts_t *opts) {
    if (!opts || !opts->default_dir || !opts->default_dir[0]) return;
    WCHAR wdir[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, opts->default_dir, -1, wdir, 1024) <= 0) return;
    IShellItem *folder = NULL;
    if (SUCCEEDED(SHCreateItemFromParsingName(wdir, NULL, &RV_IID_IShellItem_FD, (void **)&folder)) && folder) {
        IFileDialog_SetFolder(pfd, folder);
        IShellItem_Release(folder);
    }
}

/* The title, the file-type list and — for a save — the extension added
   when the reader types a name without one (the first filter's). */
static void apply_title_and_filters(IFileDialog *pfd, const rubraview_file_dialog_opts_t *opts, bool save) {
    if (!opts) return;
    apply_folder(pfd, opts);
    if (opts->title) {
        WCHAR wtitle[256];
        if (MultiByteToWideChar(CP_UTF8, 0, opts->title, -1, wtitle, 256) > 0) IFileDialog_SetTitle(pfd, wtitle);
    }
    enum { MAX_FILTERS = 8 };
    if (!opts->filters || opts->filter_count == 0 || opts->folder_mode) return;
    size_t n = opts->filter_count < MAX_FILTERS ? opts->filter_count : MAX_FILTERS;
    WCHAR names[MAX_FILTERS][128], specs[MAX_FILTERS][128];
    COMDLG_FILTERSPEC spec[MAX_FILTERS];
    for (size_t i = 0; i < n; ++i) {
        names[i][0] = specs[i][0] = 0;
        if (opts->filters[i].description) MultiByteToWideChar(CP_UTF8, 0, opts->filters[i].description, -1, names[i], 128);
        if (opts->filters[i].pattern) MultiByteToWideChar(CP_UTF8, 0, opts->filters[i].pattern, -1, specs[i], 128);
        spec[i].pszName = names[i];
        spec[i].pszSpec = specs[i];
    }
    IFileDialog_SetFileTypes(pfd, (UINT)n, spec);
    if (save) {
        /* "*.ini;*.txt" gives "ini" */
        WCHAR ext[16] = {0};
        const WCHAR *dot = rubraview_wchr(specs[0], L'.');
        if (dot) {
            size_t k = 0;
            for (++dot; *dot && *dot != L';' && *dot != L'*' && k + 1 < 16; ++dot) ext[k++] = *dot;
        }
        if (ext[0]) IFileDialog_SetDefaultExtension(pfd, ext);
    }
}

rubraview_file_dialog_result_t rubraview_pal_file_dialog_open(proven_arena_t *arena, const rubraview_file_dialog_opts_t *opts) {
    if (!arena) return (rubraview_file_dialog_result_t){0};

    IFileOpenDialog *pfd = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IFileOpenDialog, (void**)&pfd);
    if (FAILED(hr)) return (rubraview_file_dialog_result_t){0};

    FILEOPENDIALOGOPTIONS fos = 0;
    IFileDialog_GetOptions(pfd, &fos);
    fos |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_FILEMUSTEXIST;
    if (opts && opts->allow_multi) {
        fos |= FOS_ALLOWMULTISELECT;
    }
    if (opts && opts->folder_mode) {
        fos |= FOS_PICKFOLDERS;
    }
    IFileDialog_SetOptions(pfd, fos);

    apply_title_and_filters((IFileDialog*)pfd, opts, false);

    HWND parent = opts ? (HWND)opts->parent_window_handle : NULL;
    hr = IFileDialog_Show(pfd, parent);
    if (FAILED(hr)) {
        IFileDialog_Release(pfd);
        return (rubraview_file_dialog_result_t){ .accepted = false };
    }

    rubraview_file_dialog_result_t result = { .accepted = true };

    if (opts && opts->allow_multi) {
        IShellItemArray *pItems = NULL;
        hr = IFileOpenDialog_GetResults(pfd, &pItems);
        if (SUCCEEDED(hr)) {
            DWORD count = 0;
            IShellItemArray_GetCount(pItems, &count);
            if (count > 0) {
                proven_result_mem_mut_t mres = rubraview_arena_alloc_array(arena, count, sizeof(proven_u8str_view_t));
                if (proven_is_ok(mres.err)) {
                    proven_u8str_view_t *path_arr = (proven_u8str_view_t*)mres.value.ptr;
                    for (DWORD i = 0; i < count; ++i) {
                        IShellItem *pItem = NULL;
                        if (SUCCEEDED(IShellItemArray_GetItemAt(pItems, i, &pItem))) {
                            LPWSTR pszFilePath = NULL;
                            if (SUCCEEDED(IShellItem_GetDisplayName(pItem, SIGDN_FILESYSPATH, &pszFilePath))) {
                                path_arr[i] = win32_wstr_to_u8str(arena, pszFilePath);
                                CoTaskMemFree(pszFilePath);
                            }
                            IShellItem_Release(pItem);
                        }
                    }
                    result.paths = path_arr;
                    result.count = count;
                }
            }
            IShellItemArray_Release(pItems);
        }
    } else {
        IShellItem *pItem = NULL;
        hr = IFileDialog_GetResult(pfd, &pItem);
        if (SUCCEEDED(hr)) {
            LPWSTR pszFilePath = NULL;
            if (SUCCEEDED(IShellItem_GetDisplayName(pItem, SIGDN_FILESYSPATH, &pszFilePath))) {
                proven_result_mem_mut_t mres = proven_arena_alloc(arena, sizeof(proven_u8str_view_t));
                if (proven_is_ok(mres.err)) {
                    proven_u8str_view_t *path_arr = (proven_u8str_view_t*)mres.value.ptr;
                    path_arr[0] = win32_wstr_to_u8str(arena, pszFilePath);
                    result.paths = path_arr;
                    result.count = 1;
                }
                CoTaskMemFree(pszFilePath);
            }
            IShellItem_Release(pItem);
        }
    }

    IFileDialog_Release(pfd);
    return result;
}

rubraview_file_dialog_result_t rubraview_pal_file_dialog_save(proven_arena_t *arena, const rubraview_file_dialog_opts_t *opts) {
    if (!arena) return (rubraview_file_dialog_result_t){0};

    IFileSaveDialog *pfd = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_FileSaveDialog, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IFileSaveDialog, (void**)&pfd);
    if (FAILED(hr)) return (rubraview_file_dialog_result_t){0};

    FILEOPENDIALOGOPTIONS fos = 0;
    IFileDialog_GetOptions(pfd, &fos);
    fos |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_OVERWRITEPROMPT;
    IFileDialog_SetOptions(pfd, fos);
    apply_title_and_filters((IFileDialog*)pfd, opts, true);

    HWND parent = opts ? (HWND)opts->parent_window_handle : NULL;
    hr = IFileDialog_Show(pfd, parent);
    if (FAILED(hr)) {
        IFileDialog_Release(pfd);
        return (rubraview_file_dialog_result_t){ .accepted = false };
    }

    rubraview_file_dialog_result_t result = { .accepted = true };
    IShellItem *pItem = NULL;
    hr = IFileDialog_GetResult(pfd, &pItem);
    if (SUCCEEDED(hr)) {
        LPWSTR pszFilePath = NULL;
        if (SUCCEEDED(IShellItem_GetDisplayName(pItem, SIGDN_FILESYSPATH, &pszFilePath))) {
            proven_result_mem_mut_t mres = proven_arena_alloc(arena, sizeof(proven_u8str_view_t));
            if (proven_is_ok(mres.err)) {
                proven_u8str_view_t *path_arr = (proven_u8str_view_t*)mres.value.ptr;
                path_arr[0] = win32_wstr_to_u8str(arena, pszFilePath);
                result.paths = path_arr;
                result.count = 1;
            }
            CoTaskMemFree(pszFilePath);
        }
        IShellItem_Release(pItem);
    }

    IFileDialog_Release(pfd);
    return result;
}

rubraview_file_dialog_result_t rubraview_pal_file_dialog_pick_folder(proven_arena_t *arena, const rubraview_file_dialog_opts_t *opts) {
    rubraview_file_dialog_opts_t folder_opts;
    if (opts) {
        folder_opts = *opts;
    } else {
        folder_opts = (rubraview_file_dialog_opts_t){0};
    }
    folder_opts.folder_mode = true;
    folder_opts.allow_multi = false;
    return rubraview_pal_file_dialog_open(arena, &folder_opts);
}
#endif /* _WIN32 */

bool rubraview_pal_choose_font(void *parent_window_handle, proven_u8str_view_t current, char *out, size_t cap) {
    if (!out || cap == 0) return false;
    out[0] = '\0';
    LOGFONTW lf = { .lfHeight = -24, .lfWeight = FW_NORMAL, .lfCharSet = DEFAULT_CHARSET };
    if (current.size > 0) {
        int n = MultiByteToWideChar(CP_UTF8, 0, (const char *)current.ptr, (int)current.size, lf.lfFaceName, LF_FACESIZE - 1);
        lf.lfFaceName[n > 0 ? n : 0] = L'\0';
    }
    /* The face only: the size and the colour have settings of their own. */
    CHOOSEFONTW cf = { .lStructSize = sizeof(cf), .hwndOwner = (HWND)parent_window_handle, .lpLogFont = &lf,
                       .Flags = CF_SCREENFONTS | CF_NOSIZESEL | CF_NOSTYLESEL | CF_NOSCRIPTSEL | CF_FORCEFONTEXIST | CF_NOVERTFONTS |
                                (current.size > 0 ? CF_INITTOLOGFONTSTRUCT : 0) };
    if (!ChooseFontW(&cf) || lf.lfFaceName[0] == L'\0') {
        DWORD err = CommDlgExtendedError();   /* 0: cancelled; else why it could not open */
        if (err != 0) rubraview_fmt(out, cap, "#{}", PROVEN_ARG((unsigned long)err));
        return false;
    }
    int n = WideCharToMultiByte(CP_UTF8, 0, lf.lfFaceName, -1, out, (int)cap, NULL, NULL);
    if (n <= 0) { out[0] = '\0'; return false; }
    return true;
}

bool rubraview_pal_choose_colour(void *parent_window_handle, uint32_t *rgb, const uint32_t *custom, size_t custom_count) {
    if (!rgb) return false;
    static COLORREF kept[16];   /* the box's custom colours, kept between its openings as Windows' own programs do */
    for (size_t i = 0; i < custom_count && i < 16; ++i)
        kept[i] = RGB((custom[i] >> 16) & 0xFF, (custom[i] >> 8) & 0xFF, custom[i] & 0xFF);
    CHOOSECOLORW cc = { .lStructSize = sizeof cc, .hwndOwner = (HWND)parent_window_handle,
                        .rgbResult = RGB((*rgb >> 16) & 0xFF, (*rgb >> 8) & 0xFF, *rgb & 0xFF), .lpCustColors = kept,
                        .Flags = CC_RGBINIT | CC_FULLOPEN | CC_ANYCOLOR };
    if (!ChooseColorW(&cc)) return false;
    *rgb = ((uint32_t)GetRValue(cc.rgbResult) << 16) | ((uint32_t)GetGValue(cc.rgbResult) << 8) | GetBValue(cc.rgbResult);
    return true;
}
