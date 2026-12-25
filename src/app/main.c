/*
 * Rubraview application entry point (RFC-0001 §11 milestones M2 and M3).
 *
 * M2 brought up the window, the Direct2D canvas and WIC decoding. M3
 * adds the reading UI on top: the dual floating boxes (RV-020), pointer
 * and wheel semantics (RV-037), keymap.ini loaded from disk (RV-038),
 * the OSD (RV-039), the hover titlebar (RV-040), the slide show
 * (RV-015), non-destructive rotation (RV-041) and the filmstrip
 * (RV-042).
 *
 * Everything the UI decides — hit testing, timers, menu navigation,
 * pointer intent — lives in the portable core and is covered by the host
 * test suite; this file is the wiring, and the drawing calls behind the
 * PAL.
 */

#include "rubraview/pal/pal_wide.h"
#include "app.h"

/* The file-scope variables app.h declares (RV-163). */
bool g_text_on = true;
double g_zoom_step = 1.1;
bool g_whole_zoom = false;          /* Settings > Viewer > Enlarge by whole steps only */
int  g_cli_sort = -1;               /* --sort= for this run; -1: the setting */
int  g_cli_descending = -1;         /* --descending / --ascending; -1: the setting */
bool g_cli_subfolders = false;      /* --recursive, without --batch */
rubraview_transition_pose_t g_pose = { 0.0, 1.0, 1.0 };   /* where draw_spread puts what it draws */
bool g_pose_on = false;
uint32_t g_canvas = 0xFF101010u;    /* Settings > Viewer > Behind and between pages */
rubraview_theme_t g_theme = { .builtin_dark = true, .name = "Dark" };   /* RV-368: the theme in use; Dark draws the numbers */
uint32_t g_subtitle_argb = 0xFFFFFFFFu;
unsigned g_subtitle_style = 0;      /* stepped when the subtitle's font changes: a kept layout is measured again */
double g_gutter = 8.0;
uint32_t g_accent = 0xFFC0304Au;
double g_tile_base = 64.0;
double g_widget_scale = 1.0;   /* RV-178 */
double g_view_ratio = 0.0;
bool g_view_turned = false;

#ifdef _WIN32

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR command_line, int show) {
    (void)instance; (void)previous; (void)command_line; (void)show;

    /* The picker's PC page lists every drive: an empty card reader or DVD
       opened from it must read as an empty folder, not stop the viewer
       behind Windows' "There is no disk in the drive" box. */
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS);

    {   /* RFC-0007: a plug-in runs in a child of this program, and nothing else starts in that child */
        int argc = 0;
        LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (wargv && argc == 4 && rubraview_wcmp(wargv[1], L"--filter-host") == 0) {
            int code = rubraview_pal_plugin_host_main(wargv[2], wargv[3]);
            LocalFree(wargv);
            return code;
        }
        if (wargv && argc == 6 && rubraview_wcmp(wargv[1], L"--media-host") == 0) {   /* RV-176: FFmpeg's child (D-208); RV-274: the room event */
            int code = rubraview_pal_media_host_main(wargv[2], wargv[3], wargv[4], wargv[5]);
            LocalFree(wargv);
            return code;
        }
        if (wargv && argc == 6 && rubraview_wcmp(wargv[1], L"--shell-menu-host") == 0) {   /* RV-279: Explorer's own menus, away from the viewer */
            int code = rubraview_pal_shellmenu_host_main(wargv[2], wargv[3], wargv[4], wargv[5]);
            LocalFree(wargv);
            return code;
        }
        if (wargv && argc == 4 && rubraview_wcmp(wargv[1], L"--arc-list") == 0) {   /* R446: an archive's entries, away from the viewer */
            int code = arclist_main(wargv[2], wargv[3]);
            LocalFree(wargv);
            return code;
        }
        if (wargv && argc == 4 && rubraview_wcmp(wargv[1], L"--ocr") == 0) {   /* R462: a picture's words read by Windows, away from the viewer */
            int code = ocr_main(wargv[2], wargv[3]);
            LocalFree(wargv);
            return code;
        }
        if (wargv && argc == 3 && rubraview_wcmp(wargv[1], L"--ffmpeg-probe") == 0) {   /* RV-341: a fetched FFmpeg tried apart */
            int code = rubraview_pal_ffmpeg_probe_main(wargv[2]);
            LocalFree(wargv);
            return code;
        }
        if (wargv && argc == 3 && rubraview_wcmp(wargv[1], L"--choose") == 0 && !choose_mode_take(wargv[2])) {   /* RV-314 */
            LocalFree(wargv);
            return 2;
        }
        if (wargv && argc == 3 && rubraview_wcmp(wargv[1], L"--file-job") == 0) {   /* RV-289: a copy or a move in a process of its own */
            int code = jobproc_main(wargv[2]);
            LocalFree(wargv);
            return code;
        }
        if (wargv) LocalFree(wargv);
    }
    rubraview_edit_set_plugin_runner(plugin_runner, NULL);
    rubraview_edit_set_text_runner(edit_text_runner, NULL);   /* RV-324: Edit's words, drawn by DirectWrite */

    if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
        return 1;
    }

    /* Before any window exists. A single-threaded apartment that is not
       pumping messages can deadlock while activating a COM object, and
       the first image is opened before the message loop has run once —
       so this has to happen while there is no window to deadlock
       against. Without it the program hangs on the first picture, which
       from the outside looks like an image that will not render. */
    rubraview_pal_image_startup();

    /* RFC-0006: the program's memory by use, every part of it on the heap. What lasts
       for the session is `persist`, a region of heap chunks: when the one in use runs
       low the next turn of the loop moves on to a new one, and the older ones stay. */
    static rubraview_mem_t mem;
    if (!rubraview_mem_init(&mem)) {
        CoUninitialize();
        return 1;
    }
    proven_arena_t *const arena = &mem.persist.arena;

    /* §3.11: the command line is read before a window is created,
       because `--batch` must not open one. */
    {
        int code = 0;
        if (run_command_line(arena, &code)) {   /* D-198 Q3-B: it ended the run */
            rubraview_mem_release(&mem);
            CoUninitialize();
            return code;
        }
    }

    app_state_t app = {0};
    if (!app_start(&app, &mem)) {   /* D-198 Q3: the window or its renderer could not be made */
        rubraview_mem_release(&mem);
        CoUninitialize();
        return 1;
    }

    app.last_frame_seconds = rubraview_pal_time_now_seconds();
    frame_clock_t frame_clock = {
        .last_busy_seconds = app.last_frame_seconds,
        .last_idle_frame_seconds = app.last_frame_seconds,
        .last_scene_signature = 0,
        .last_render_seconds = app.last_frame_seconds,
        .last_input_seconds = app.last_frame_seconds,
    };

    while (!rubraview_pal_window_should_close(app.window)) {
        rubraview_window_event_t event;
        size_t handled = 0;
        frame_fit_boxes(&app);
        while (rubraview_pal_window_poll_event(app.window, &event)) {
            handled++;
            if (choose_event(&app, &event)) continue;   /* RV-314: the choosing window's own parts first */
            frame_event(&app, &event);
        }

        frame_tick(&app, &frame_clock, handled);
    }

    choose_end(&app);   /* RV-314: a choosing window closed without an answer says so */
    app_end(&app);
    rubraview_mem_release(&mem);
    CoUninitialize();
    return 0;
}

#else

/*
 * The host build has no windowing backend (D-1: Windows only until 1.0).
 * The core and the POSIX filesystem/clock PALs are exercised by the test
 * suite instead; this entry point exists so the file compiles anywhere.
 */
int main(void) {
    return 0;
}

#endif /* _WIN32 */
