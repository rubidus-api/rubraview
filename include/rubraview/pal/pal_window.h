#ifndef RUBRAVIEW_PAL_WINDOW_H
#define RUBRAVIEW_PAL_WINDOW_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "rubraview/core.h"
#include "rubraview/keymap.h"
#include "rubraview/shellreq.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Windowing and input PAL (RFC-0001 §8.2, §3.21 frameless shell, §4.2
 * Per-Monitor V2 DPI). The window is an opaque handle and every event is
 * a platform-neutral value — no Win32 type appears in this header
 * (owner decision D-1, 2026-09-08).
 *
 * Key events carry a rubraview_key_combo_t (rubraview/keymap.h): the
 * Win32 backend translates virtual-key codes into the same symbolic
 * names keymap.ini uses ("Right", "PageDown", "BracketLeft", ...), so
 * the application dispatches with rubraview_keymap_find_action and never
 * sees a VK code.
 */

typedef struct rubraview_window rubraview_window_t;

typedef enum rubraview_window_event_kind {
    RUBRAVIEW_WINDOW_EVENT_NONE = 0,
    RUBRAVIEW_WINDOW_EVENT_CLOSE,
    RUBRAVIEW_WINDOW_EVENT_RESIZE,       /* client area changed; the renderer must resize its back buffer */
    RUBRAVIEW_WINDOW_EVENT_DPI_CHANGED,  /* §4.2: window moved to a monitor with a different scale factor */
    RUBRAVIEW_WINDOW_EVENT_PAINT,        /* the OS asked for a redraw */
    RUBRAVIEW_WINDOW_EVENT_KEY_DOWN,
    RUBRAVIEW_WINDOW_EVENT_MOUSE_DOWN,
    RUBRAVIEW_WINDOW_EVENT_MOUSE_UP,
    RUBRAVIEW_WINDOW_EVENT_MOUSE_MOVE,
    RUBRAVIEW_WINDOW_EVENT_MOUSE_WHEEL,
    RUBRAVIEW_WINDOW_EVENT_MOUSE_HWHEEL,   /* R393: sideways; positive is to the right */
    RUBRAVIEW_WINDOW_EVENT_GESTURE_ZOOM, /* §3.6.5 GID_ZOOM: two-finger pinch */
    RUBRAVIEW_WINDOW_EVENT_GESTURE_PAN,  /* §3.6.5 GID_PAN: two-finger drag */
    RUBRAVIEW_WINDOW_EVENT_GESTURE_END,  /* RV-107: the fingers left; a pan that went sideways was a swipe */
    RUBRAVIEW_WINDOW_EVENT_DROP,         /* §3.19.2: files dropped on the window */
    RUBRAVIEW_WINDOW_EVENT_OPEN_REQUEST, /* §3.19.1: another instance handed us a path */
    RUBRAVIEW_WINDOW_EVENT_MOVED,        /* the reader finished moving the window (RFC-0002 Q6: docking) */
    RUBRAVIEW_WINDOW_EVENT_TEXT,         /* text typed or finished by the IME, while text input is on */
    RUBRAVIEW_WINDOW_EVENT_COMPOSITION,  /* the IME's unfinished text changed (may become empty) */
    RUBRAVIEW_WINDOW_EVENT_MOUSE_LEAVE,  /* the pointer left the client area */
} rubraview_window_event_kind_t;

typedef enum rubraview_mouse_button {
    RUBRAVIEW_MOUSE_LEFT = 0,
    RUBRAVIEW_MOUSE_RIGHT,
    RUBRAVIEW_MOUSE_MIDDLE,
    RUBRAVIEW_MOUSE_X1,
    RUBRAVIEW_MOUSE_X2,
} rubraview_mouse_button_t;

typedef struct rubraview_window_event {
    rubraview_window_event_kind_t kind;

    struct {
        int32_t width, height; /* client-area pixels */
    } resize;

    struct {
        double scale;          /* DPI / 96.0, e.g. 1.5 at 150% */
    } dpi;

    struct {
        rubraview_key_combo_t combo; /* symbolic key name + modifier bitmask */
        bool repeat;                 /* RFC-0010: the key held down, Windows' auto-repeat */
    } key;

    struct {
        double x, y;                 /* client-area coordinates, pixels */
        double wheel_delta;          /* notches; positive is away from the user */
        rubraview_mouse_button_t button;
        uint32_t modifiers;          /* rubraview_key_mod_t bitmask held during the event */
    } mouse;

    struct {
        /* §3.19.2 / §3.19.1: paths arriving from outside. The strings
           point into the window's own buffer and are valid until the
           next poll, which is long enough to open them. */
        const char *paths[16];
        size_t      path_lengths[16];
        size_t      count;
        /* D-111: where in the client area they were let go (not for an
           OPEN_REQUEST, which comes from another program). */
        bool        has_point;
        double      x, y;
    } drop;

    struct {
        /* TEXT and COMPOSITION: UTF-8, held in the event itself so that
           several can wait in the queue. */
        char   utf8[64];
        size_t length;
    } text;

    struct {
        double scale_ratio;   /* pinch: >1 spreading apart, <1 pinching together; 1.0 for a pan */
        double dx, dy;        /* pan: movement since the previous gesture message, in pixels */
        double center_x, center_y; /* the gesture centroid, in client coordinates */
    } gesture;
} rubraview_window_event_t;

typedef struct rubraview_window_config {
    const char *title;
    int32_t width, height;  /* initial client size in logical pixels (scaled by DPI at creation) */
    bool    frameless;      /* §3.21.1: strip the OS caption and borders via WM_NCCALCSIZE */
    /**
     * §3.22 / D-13: a window that belongs to another — the settings
     * window. It stays above its owner, has no taskbar button of its own,
     * and closing it ends nothing but itself. NULL for the main window.
     */
    rubraview_window_t *owner;
    /**
     * RFC-0002 Q6: a detached toolbox — a small popup with no frame, on top
     * of other windows, without a taskbar button, that does not take the
     * keyboard from the viewer when clicked, and can be made see-through.
     */
    bool tool_window;
    /** RV-272: made but not shown (the viewer behind an extraction asked from Explorer); `_set_visible` shows it. */
    bool hidden;
    /** RV-272: a top-level window of its own (its own taskbar button, no owner) whose end is not the program's. */
    bool stands_alone;
    /** RV-296: shown without taking the keyboard (a job's progress: the viewer keeps the keys being pressed). */
    bool no_activate;
} rubraview_window_config_t;

/* ---- §3.19 lifecycle and shell integration ---- */

/**
 * §3.19.1: is another copy of this program already running? Taking the
 * named mutex is what answers it, and holding it for the life of the
 * process is what makes the answer true for anyone who asks later.
 */
bool rubraview_pal_instance_claim(void);
/** RV-312: this process is a helper (a job's): its windows are passed by when a request is handed over. */
void rubraview_pal_window_helper_process(void);
/** RV-314: a choosing process's answer, as it came (rubraview_free it); false when none waits. */
bool rubraview_pal_choose_take(char **out_blob, size_t *out_len);
/** RV-314: the answer sent to the asking window `to` (its native handle). */
bool rubraview_pal_choose_send(uint64_t to, proven_u8str_view_t blob);
/** RV-314: the window (a native handle) is there and answers messages. */
bool rubraview_pal_window_alive(uint64_t window);
/** RV-314: `window` sized (in 96-dpi pixels), over the middle of the window `over` (a native handle, or 0), and brought forward. */
void rubraview_pal_window_place_over(rubraview_window_t *window, uint64_t over, int32_t width, int32_t height);

/**
 * Hand a path to the running instance and bring its window forward.
 * Returns false when there is nothing to hand it to, in which case the
 * caller should start normally rather than exiting.
 */
bool rubraview_pal_instance_hand_over(proven_u8str_view_t path);

/** §3.19.2: accept files dropped on this window. */
void rubraview_pal_window_accept_drops(rubraview_window_t *window, bool accept);

/**
 * Text input on or off (RFC-0003 K5's rename-box hole, 2026-09-22). The
 * window is kept away from the IME so that shortcuts work in Hangul mode;
 * while a text field is open it gets the IME back, characters arrive as
 * TEXT events and the unfinished syllable as COMPOSITION events (the
 * field draws it; the IME draws no window of its own), and keys the IME
 * is using do not also arrive as KEY_DOWN. Off drops any unfinished text.
 */
void rubraview_pal_window_text_input(rubraview_window_t *window, bool on);
bool rubraview_pal_window_text_input_on(const rubraview_window_t *window);   /* RFC-0010: Q types in a field */
/** Bring `window` to the foreground and give it keyboard focus. */
void rubraview_pal_window_focus(rubraview_window_t *window);
/* R432: the character of the key just pressed, already queued, thrown away: a key that opened a text field (S the
   filter, F N the rename) is not typed into it, nor are its auto-repeats while it is held. */
void rubraview_pal_window_drop_typed(rubraview_window_t *window);
/* D-262: while text is taken, the IME attached (any language) or not (the keyboard's plain letters, a password's);
   text_input(true) attaches it again. */
void rubraview_pal_window_text_ime(rubraview_window_t *window, bool ime);

/**
 * §3.19.3: register or remove this program's file associations under
 * HKCU. Registering writes one ProgID per extension; unregistering must
 * leave none behind, which is why both derive the names the same way
 * (rubraview_shell_progid).
 */
bool rubraview_pal_shell_register(proven_u8str_view_t extensions_semicolon_list);
bool rubraview_pal_shell_unregister(proven_u8str_view_t extensions_semicolon_list);

/** The same for this user (HKCU) or for every user of the computer (HKLM).
 *  For every user the process must be an administrator's; false when it is not. */
bool rubraview_pal_shell_register_for(proven_u8str_view_t extensions_semicolon_list, bool all_users);
bool rubraview_pal_shell_unregister_for(proven_u8str_view_t extensions_semicolon_list, bool all_users);

/** Runs this program again as an administrator (Windows asks first) with
 *  `arguments`, waits for it, and gives its exit code. False when it did
 *  not run — the question was refused. */
bool rubraview_pal_shell_run_elevated(proven_u8str_view_t arguments, int *out_exit_code);

/* ---- D-86: Explorer's right-click menu ---- */

typedef enum rubraview_shell_menu_result {
    RUBRAVIEW_SHELL_MENU_FAILED = 0,
    RUBRAVIEW_SHELL_MENU_CLASSIC,           /* the classic menu ("Show more options") */
    RUBRAVIEW_SHELL_MENU_BOTH,              /* and the Windows 11 menu (whose package then carries both: D-116) */
    RUBRAVIEW_SHELL_MENU_CLASSIC_NO_PARTS,  /* classic; rubraview_menu.dll / .msix are not beside the program */
    RUBRAVIEW_SHELL_MENU_CLASSIC_REFUSED,   /* classic; Windows did not take the package */
    RUBRAVIEW_SHELL_MENU_CLASSIC_STORE,     /* classic; the Store's copy has the Windows 11 menu (D-154) */
} rubraview_shell_menu_result_t;

/**
 * Put Rubraview's items on the extensions of `selection` (`;` between)
 * and take them off every other extension it knows. For this user only
 * the classic menu is written; for every user (an administrator's
 * process) the Windows 11 menu is registered as well, when its two files
 * are beside the program.
 */
rubraview_shell_menu_result_t rubraview_pal_shell_menu_register(proven_u8str_view_t selection, bool all_users);

/**
 * D-154: other copies of Rubraview on this machine than the one running —
 * one installed by the MSI (found by its UpgradeCode; it is this one when
 * its registered menu runs this program), and one from the Microsoft
 * Store (a package of the user's whose folder holds rubraview.exe).
 */
typedef struct rubraview_other_copies {
    bool msi;
    bool store;
    bool msi_menu;   /* the MSI's copy has Windows 11's menu registered */
} rubraview_other_copies_t;
rubraview_other_copies_t rubraview_pal_shell_other_copies(void);

/** Take every item of ours away, and for every user the package too. */
bool rubraview_pal_shell_menu_unregister(bool all_users);

/**
 * D-110: everything of Rubraview's in Explorer's right-click menu, an older
 * version's or one registered from another folder too, for this user or
 * (an administrator's process) for every user: every verb under a `shell`
 * key that is ours (rubraview_shell_entry_is_ours) on any file type, on
 * all files, folders and drives; the `Rubraview.*` types an older list of
 * extensions left; the `Applications\rubraview*.exe` entries "Open with"
 * shows; what the Windows 11 item reads; and, for every user, every
 * package of the menu's family, not only the one remembered. What another
 * program put there is not touched. The number of things removed, or -1
 * when `all_users` is asked without the right to write there.
 */
int32_t rubraview_pal_shell_menu_wipe(bool all_users);

/**
 * RV-339 (R391): Explorer's thumbnails by rubraview_thumbs.dll for the extensions given ("cbz;qoi"; empty: none), for this
 * user or every user. An extension that has a handler, Windows' or another program's, is left to it (`left`). Ours is taken
 * off the others of RUBRAVIEW_XTHUMB_EXTS. False when it could not be written, or the DLL is not beside the program.
 */
typedef struct rubraview_thumbs_done { int32_t given, left; bool no_dll; } rubraview_thumbs_done_t;
bool rubraview_pal_shell_thumbs_register(proven_u8str_view_t extensions, bool all_users, rubraview_thumbs_done_t *out);
/** Every thumbnail registration of ours, where it is still ours. False without the right to write there. */
bool rubraview_pal_shell_thumbs_unregister(bool all_users);

/** Are the Windows 11 menu's two files beside the program? */
bool rubraview_pal_shell_menu_parts_present(void);

/**
 * Hand a request (rubraview_shellreq_pack) to the running window and
 * bring it forward. The window may still be starting: it is looked for
 * up to `wait_ms`. False when there is none, or it did not answer.
 */
bool rubraview_pal_instance_send_request(proven_u8str_view_t blob_view, uint32_t wait_ms);

/** The next request that arrived, to be freed with rubraview_free(); false when there is none. */
bool rubraview_pal_instance_take_request(char **out_blob, size_t *out_len);

/**
 * D-105: several viewers share one settings file. The one that wrote it
 * tells every other viewer's main window; each of those finds out at its
 * next turn of the loop (the message wakes a waiting one) and reads the
 * file again. Nothing is carried but which file: the settings, or the
 * keys (`keys`). What was taken is 0 for nothing, with bit 0 set for the
 * settings and bit 1 for the keys.
 */
void rubraview_pal_instance_tell_config_changed(bool keys);
int rubraview_pal_instance_take_config_changed(void);

/**
 * The system's print dialog, then the pictures on their sheets as
 * `options` says (rubraview_print_cell, rubraview_print_place; NULL for
 * the defaults). False when the reader cancelled or the job could not
 * start; `out_printed` is how many pictures went out.
 */
bool rubraview_pal_print_pictures(void *parent_window_handle, const proven_u8str_view_t *paths, size_t count,
                                  const rubraview_print_options_t *options, size_t *out_printed);

/* 1.19.0: the printers, their papers and the sheet, for Rubraview's own print panel and its preview. */
typedef struct rubraview_printer_paper {
    int32_t id;                    /* the driver's paper number (DMPAPER_*) */
    int32_t w_tenth_mm, h_tenth_mm;
    char    name[96];              /* the driver's name for it, UTF-8 */
} rubraview_printer_paper_t;

/** The printers this user can print on; `*out_default` the index of Windows' default, or -1. */
size_t rubraview_pal_printers(proven_arena_t *arena, proven_u8str_view_t *out, size_t capacity, int32_t *out_default);
/** A printer's papers; `*out_default_id` the one its driver has now (0 when not known). */
size_t rubraview_pal_printer_papers(proven_u8str_view_t printer, rubraview_printer_paper_t *out, size_t capacity, int32_t *out_default_id);
/** The sheet as the printer has it for that paper (0: its own) and that way up (0 its own, 1 portrait, 2 landscape). */
bool rubraview_pal_printer_sheet(proven_u8str_view_t printer, int32_t paper_id, int32_t orientation, rubraview_print_sheet_t *out);
/** Printed there, as chosen, with no dialog; `copies` of the document. */
bool rubraview_pal_print_pictures_on(proven_u8str_view_t printer, int32_t paper_id, int32_t orientation, int32_t copies,
                                     const proven_u8str_view_t *paths, size_t count, const rubraview_print_options_t *options,
                                     size_t *out_printed);

/** An Explorer window on the file's folder with the file picked out.
 *  False when there is no such file to show. */
bool rubraview_pal_shell_reveal(proven_u8str_view_t path);

/** An Explorer window on a folder (RV-185): a file named is picked out in its folder; a folder that is not
 *  there is made first when `make` (none of its parents need be there). False when nothing could be shown;
 *  nothing named is ever run. */
bool rubraview_pal_shell_open_folder(proven_u8str_view_t path, bool make);

/** D-258, RV-304 (D-369): a file on disk the viewer does not show, started as `kind` (rubraview_launch_kind_t)
 *  says: a program as a process of its own (out of Rubraview's job, its folder the file's; one asking to be
 *  administrator, or one from another computer, through Windows, which asks or warns); a PowerShell script by
 *  Explorer's "Run with PowerShell"; anything else as Explorer's double click (its default program, or Windows' "Open
 *  with" when it has none). Nothing waits on it or ends with Rubraview. False when not started. */
bool rubraview_pal_shell_open_file(proven_u8str_view_t path, int kind);

/** RV-255: a text file in Windows' editor for it — its type's Edit verb, or Notepad when it has none. False when
 *  neither started. */
bool rubraview_pal_shell_edit_text(proven_u8str_view_t path);

/** Windows' own Default apps page, where a type's default is chosen. */
void rubraview_pal_shell_open_default_apps(void);

/** A web page in the default browser; only an https:// address is opened. */
bool rubraview_pal_shell_open_web(const char *https_url);

/** Returns NULL if the window cannot be created (or on a host build with no windowing backend). */
rubraview_window_t *rubraview_pal_window_create(proven_arena_t *arena, const rubraview_window_config_t *config);

void rubraview_pal_window_destroy(rubraview_window_t *window);

/**
 * Drain one pending event. Returns false when the queue is empty for
 * this iteration, which is the application's cue to render a frame.
 */
bool rubraview_pal_window_poll_event(rubraview_window_t *window, rubraview_window_event_t *out_event);

/**
 * Block until the OS has input or a message for this thread, or until
 * timeout_ms passes. Returns at once if events are already queued. An
 * idle viewer calls this instead of redrawing a frame nobody asked for.
 */
void rubraview_pal_window_wait_event(rubraview_window_t *window, uint32_t timeout_ms);
/** The same, in seconds, finer than a millisecond: under 0.1 s on the high-resolution timer where Windows has one
    (RV-273, D-337). */
void rubraview_pal_window_wait_seconds(rubraview_window_t *window, double seconds);

/* Wakes a waiting rubraview_pal_window_wait_event from any thread — how a
   background worker says it has something for the loop (D-34). */
void rubraview_pal_window_wake(rubraview_window_t *window);

/* The clipboard's text (CF_UNICODETEXT), as UTF-8 into `buf`, NUL-
   terminated; returns its length, 0 when there is none. And putting text
   there. For the rename box's Ctrl+C / Ctrl+X / Ctrl+V. */
size_t rubraview_pal_clipboard_get_text(rubraview_window_t *window, char *buf, size_t cap);
bool rubraview_pal_clipboard_set_text(rubraview_window_t *window, proven_u8str_view_t text);

/* RV-331 (RFC-0011 A2): the screen's pixels as they are shown (the picture zoomed or not, a film, any window), a
   `side` x `side` square centred on the window's client point (x, y), into `out` as 0xRRGGBB, row by row. */
bool rubraview_pal_window_screen_pixels(rubraview_window_t *window, int32_t x, int32_t y, int32_t side, uint32_t *out);

/* RV-332 (RFC-0011 A4): `path` (a picture Windows reads: JPEG, PNG, BMP, ...) as the desktop's wallpaper, `position`
   0 fill, 1 fit, 2 stretch, 3 centre, 4 tile, 5 span; on every monitor, or with `only_window` (a native window) on the
   one it is on. */
bool rubraview_pal_set_wallpaper(proven_u8str_view_t path, int32_t position, void *only_window);

/* RV-331: `text` dragged out of the window to another program (a left drag, copied); true when it was dropped. */
bool rubraview_pal_drag_out_text(rubraview_window_t *window, proven_u8str_view_t text);

/** RV-207: files on the clipboard as Explorer puts them (CF_HDROP), a cut saying so ("Preferred DropEffect"
    move), so either pastes the other's. Getting them: their UTF-8 paths, each NUL-ended, into `buf`; their count
    (0 when there are none or they do not fit); `*moving` for a cut. Clearing it after a cut is pasted, as Explorer. */
bool rubraview_pal_clipboard_set_files(rubraview_window_t *window, const proven_u8str_view_t *paths, size_t count, bool moving);
size_t rubraview_pal_clipboard_get_files(rubraview_window_t *window, char *buf, size_t cap, bool *moving);
void rubraview_pal_clipboard_clear(rubraview_window_t *window);

/** RV-223 (D-278): files of ours dragged to another program (OLE). `paths` (UTF-8) are what it gets (CF_HDROP, a copy
    preferred); `allowed` RUBRAVIEW_DROP_* of dragout.h; `right` a right-button drag, which ends in Windows' menu.
    `ready` is called once, when the button is let go over something that takes them and before it does: it writes
    them (false gives the drag up). Returns what happened, RUBRAVIEW_DROP_COPY / MOVE / LINK, 0 when nothing did. While
    it runs, the window's own drop target takes nothing (rubraview_pal_dragging_out). */
uint32_t rubraview_pal_drag_out(rubraview_window_t *window, const proven_u8str_view_t *paths, size_t count, uint32_t allowed,
                                bool right, bool (*ready)(void *ctx), void *ctx);
bool rubraview_pal_dragging_out(void);
/** RV-295: the folder under the pointer, when it is an Explorer window's or the desktop's view (1: its folder, 2: a
    folder item in it); 0 elsewhere — the navigation pane, a file, another program, this one. `out` UTF-8. */
int rubraview_pal_drop_folder_here(char *out, size_t cap);
/** RV-295: a right drag let go on such a folder: Copy here, Move here (left out when its word is empty) or Cancel at
    the pointer; 1 copy, 2 move, 0 neither. */
int rubraview_pal_drop_menu(rubraview_window_t *window, proven_u8str_view_t copy_word, proven_u8str_view_t move_word, proven_u8str_view_t cancel_word);
/** RV-226 (D-283): a target that takes the drop on a thread of its own (Explorer) makes rubraview_pal_drag_out return
    RUBRAVIEW_DROP_PENDING at once; `finished` is then true once, with what it did, when it has finished; `forget` lets
    one go unheard (a long wait, the viewer closing). */
bool rubraview_pal_drag_out_pending(void);
bool rubraview_pal_drag_out_finished(uint32_t *done);
void rubraview_pal_drag_out_forget(void);
/** RV-227 (D-282): while our own drag runs, the window takes it in x, y, w, h (client pixels) — the open-file
    screen's basket button — and nowhere else; a drop there is done nothing with by the window but noted, read once
    by rubraview_pal_window_own_drop_taken after the drag. `on` false: our own drag is taken nowhere, as before. */
void rubraview_pal_window_set_own_drop(rubraview_window_t *window, bool on, double x, double y, double w, double h);
bool rubraview_pal_window_own_drop_taken(rubraview_window_t *window);
/** RV-286: besides that rectangle, wherever `hit` says yes (client pixels; a folder of the open-file screen): our own
    drag shows a move there (a copy with Ctrl, as Explorer), and a drop is noted with its point, read once after the
    drag by rubraview_pal_window_own_drop_point. NULL turns it off. */
typedef bool (*rubraview_own_drop_hit_fn)(void *ctx, double x, double y);
void rubraview_pal_window_set_own_drop_hit(rubraview_window_t *window, rubraview_own_drop_hit_fn hit, void *ctx);
bool rubraview_pal_window_own_drop_point(rubraview_window_t *window, double *x, double *y, bool *copy);
/** RV-223: the same on the clipboard as a data object of ours, so a paste tells what it did: the effect the last
    paste reported (0 none since), read once. Taking it back leaves the clipboard empty (never written out first). */
bool rubraview_pal_clipboard_set_files_told(rubraview_window_t *window, const proven_u8str_view_t *paths, size_t count, bool moving);
uint32_t rubraview_pal_clipboard_said(void);
bool rubraview_pal_clipboard_is_ours(void);
/** RV-379: at the end, ours left on the clipboard for good (flushed); false when it was not ours any more. */
bool rubraview_pal_clipboard_keep(void);
void rubraview_pal_clipboard_let_go(void);
/** Waits until `done` says so, Windows' messages going on; after half a second a small window by the pointer shows
    `text` and the share done (0..1). Esc gives up: false. */
bool rubraview_pal_wait_with_progress(rubraview_window_t *window, bool (*done)(void *ctx, double *share), void *ctx,
                                      proven_u8str_view_t text);

/** RV-108: a picture on the clipboard — BGRA rows, top first — as other programs paste it. */
bool rubraview_pal_clipboard_set_image(rubraview_window_t *window, const uint8_t *bgra,
                                       int32_t width, int32_t height, size_t stride);

/** Set the window's caption (UTF-8). Frameless windows still show it in
    the taskbar and Alt+Tab. */
void rubraview_pal_window_set_title(rubraview_window_t *window, const char *title_utf8);

void rubraview_pal_window_get_size(const rubraview_window_t *window, int32_t *out_width, int32_t *out_height);

/**
 * §3.22.1: where the window is on the desktop — its outer frame, in
 * screen pixels — so a window can come back where it was left. Returns
 * false when there is no window.
 */
bool rubraview_pal_window_get_frame(const rubraview_window_t *window,
                                    int32_t *out_x, int32_t *out_y, int32_t *out_width, int32_t *out_height);
/** RV-368 (R405.3): Windows' apps light (Settings › Personalisation › Colours), false when dark or not known. */
bool rubraview_pal_system_light(void);
/** RV-375 (R405.8): Windows' own title bars and frames of this process's windows dark or light (the theme's base);
    windows made later take the same. Dark until told. */
void rubraview_pal_windows_dark_frames(bool dark);
/** RV-375 (R405.9): true once after Windows' apps switched light or dark while the viewer ran. */
bool rubraview_pal_take_system_colours_changed(void);

/** Move and size the frame; a place off every screen is pulled back onto the nearest one. */
void rubraview_pal_window_set_frame(rubraview_window_t *window, int32_t x, int32_t y, int32_t width, int32_t height);

/** Always on top of other programs' windows, or not (owner, 2026-09-15). */
void rubraview_pal_window_set_topmost(rubraview_window_t *window, bool topmost);

/** RFC-0002 Q6: how opaque a tool window is, 30–100 %. Other windows ignore it. */
void rubraview_pal_window_set_opacity(rubraview_window_t *window, double percent);

/** Hide a window without destroying it, or show it again in front. */
void rubraview_pal_window_set_visible(rubraview_window_t *window, bool visible);

/** R427: lightweight startup / slow-path wait card (non-activating, painted immediately). */
void rubraview_pal_waitbox_show(const rubraview_window_t *owner, proven_u8str_view_t text);
void rubraview_pal_waitbox_update(proven_u8str_view_t text);
void rubraview_pal_waitbox_close(void);
bool rubraview_pal_waitbox_active(void);

/** §4.2: DPI / 96.0 for the monitor the window is currently on. */
double rubraview_pal_window_dpi_scale(const rubraview_window_t *window);

/** RV-128: the whole monitor the window is on, in pixels; false when not known. */
bool rubraview_pal_window_monitor_size(const rubraview_window_t *window, int32_t *out_width, int32_t *out_height);

/** R403: the work area of the monitor the window is on (the taskbar left out), in screen pixels; false when not known. */
bool rubraview_pal_window_work_area(const rubraview_window_t *window, int32_t *out_x, int32_t *out_y, int32_t *out_width, int32_t *out_height);

/**
 * The platform's native handle (HWND on Win32), passed opaquely to the
 * render PAL. The application never dereferences it.
 */
void *rubraview_pal_window_native_handle(const rubraview_window_t *window);

/** §3.21.3 / §3.2.5: true fullscreen covering the whole monitor, taskbar included. */
void rubraview_pal_window_set_fullscreen(rubraview_window_t *window, bool enabled);
bool rubraview_pal_window_is_fullscreen(const rubraview_window_t *window);
/** 1.25.0: the program's own icon, `size` x `size`, as blue-green-red-alpha rows (straight alpha) into `out`
    (size * size * 4 bytes). False when it cannot be had. */
bool rubraview_pal_app_icon_bgra(proven_mem_mut_t out_view);
/** 1.25.0: maximised (the title bar's [] says so). */
bool rubraview_pal_window_is_maximized(const rubraview_window_t *window);

/** §3.2.5: hide the pointer during fullscreen presentation. Idempotent. */
void rubraview_pal_window_set_cursor_visible(rubraview_window_t *window, bool visible);

/** RV-137: the pointer's shape over the window's client area: an arrow, a cross, column/card sizing or card move. */
typedef enum rubraview_cursor_shape {
    RUBRAVIEW_CURSOR_ARROW = 0,
    RUBRAVIEW_CURSOR_CROSS,
    RUBRAVIEW_CURSOR_SIZE_WE,   /* 1.25.0: a column's width, or a box's left/right edge */
    RUBRAVIEW_CURSOR_SIZE_NS,
    RUBRAVIEW_CURSOR_SIZE_NWSE,
    RUBRAVIEW_CURSOR_SIZE_NESW,
    RUBRAVIEW_CURSOR_MOVE,
} rubraview_cursor_shape_t;
void rubraview_pal_window_set_cursor_shape(rubraview_window_t *window, rubraview_cursor_shape_t shape);

/** §3.21.2: begin an OS window drag, as if the caption bar were grabbed. */
void rubraview_pal_window_begin_drag(rubraview_window_t *window);
/* The title bar's Resize button (owner, 2026-09-29): the OS sizes the
   window from its top-right corner while the button is held, so the
   button follows the pointer (owner, 2026-10-15). */
void rubraview_pal_window_begin_resize(rubraview_window_t *window);
/* Settings › General › Frameless window (owner, 2026-09-30): the zero-margin
   canvas, or Windows' own title bar and borders. Left alone in fullscreen,
   which takes the choice on its way out. */
void rubraview_pal_window_set_frameless(rubraview_window_t *window, bool frameless);

/** §3.21.3: the minimize and maximize/restore controls. */
void rubraview_pal_window_minimize(rubraview_window_t *window);
void rubraview_pal_window_toggle_maximize(rubraview_window_t *window);

bool rubraview_pal_window_should_close(const rubraview_window_t *window);
void rubraview_pal_window_request_close(rubraview_window_t *window);
/* A close asked for (the title bar's X, Alt+F4) is taken back: the window stays. */
void rubraview_pal_window_keep_open(rubraview_window_t *window);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_PAL_WINDOW_H */
