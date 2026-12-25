#include "rubraview/default_keymap.h"
#include "rubraview/core.h"

/* RFC-0010: past the 4095 bytes a C literal may hold, so in two parts joined once */
static const char *const KEYMAP_PARTS[] = {

    /* R432 (RFC-0013, D-439, D-440): keys of one to three strokes, written "G C C". A group's strokes run together
       ("GC" is G then C); its name heads the guide card. A repeat leaf keeps its group open: G T T T is ten pages
       three times. Two strokes of the same letter are the group's own one (F F full screen, G G the first page). */
    /* R432 (D-439, RFC-0013 §4.1, §4.6): the open-file screen's own keys, asked before common and file's ways to open;
       its letters are keys as anywhere, S finding by name as the list is typed down */
    "[browser]\n"
    "picker_filter = \"S, Ctrl+F\"\n"
    /* R436 (RFC-0013 phase 3d): the keys the screen held in code, as they were, to change in the keys window */
    "browser_refresh = \"F5\"\n"   /* R386: as Explorer */
    "browser_path = \"Ctrl+L\"\n"
    "browser_favorite = \"Ctrl+D\"\n"   /* D-43, as a browser bookmarks a page */
    "browser_new_folder = \"Ctrl+Shift+N\"\n"   /* RV-207: as Explorer */
    "browser_copy = \"Ctrl+C\"\n"
    "browser_cut = \"Ctrl+X\"\n"
    "browser_paste = \"Ctrl+V\"\n"
    "browser_select_all = \"Ctrl+A\"\n"
    "browser_undo = \"Ctrl+Z\"\n"   /* RV-376: the one history */
    "browser_redo = \"Ctrl+Y, Ctrl+Shift+Z\"\n"
    "browser_history = \"Ctrl+H\"\n"
    "browser_back = \"Alt+Left\"\n"   /* 1.24.0: as Explorer */
    "browser_forward = \"Alt+Right\"\n"
    "browser_up = \"Alt+Up\"\n"
    "\n"
    "[groups]\n"
    "G = \"Go and folders\"\n"
    "GC = \"Copy to a folder\"\n"
    "GM = \"Move to a folder\"\n"
    "F = \"File\"\n"
    "FA = \"Area of the picture\"\n"   /* RV-334 */
    "W = \"Window\"\n"   /* R433.4 (D-441): the program's windows, the keys window first */
    "P = \"Play and lists\"\n"   /* R463 (D-457, D-458): RFC-0013 phase 5 */
    "PF = \"Fine steps\"\n"
    "V = \"View\"\n"
    "S = \"Subtitles\"\n"   /* a film's and a song's, as A */
    "SF = \"Fine timing\"\n"
    "A = \"Sound\"\n"
    "[repeat]\n"
    "G = \"T, Shift+T, S, Shift+S, I, Shift+I\"\n"
    "P = \"U, Shift+U\"\n"
    "PF = \"F, Shift+F, L, E, U, Shift+U\"\n"
    "V = \"S, Shift+S\"\n"
    "S = \"E, L\"\n"
    "SF = \"E, L\"\n"
    "\n"
    ,

    /* RV-184 (D-219): a section a kind of file, asked in the order rubraview_keymap_mode_chain gives — a mode's
       own (text; a film's, playing's, a picture's), then navigation, file and common. One key means one thing
       or a like one in every kind of file: ] and [ the folder or archive, Ctrl+] and Ctrl+[ faster and slower
       (a film's speed, the slide show's wait, a text's scrolling), Plus and Minus bigger and smaller, Shift+N
       the next code page. test_default_keymap (T269) holds every key bound twice to that. */

    /* Windows, bars and the program's own (§3.7.2). D-13: every binding sits in a section (INI refuses a key
       before the first one) and every value is a quoted string (TOML needs quotes). */
    "[common]\n"
    /* RV-281 (owner, 2026-11-14: "Alt+Enter가 파일의 속성 보기 ... Alt+Enter 대신에 다른 키가 전체 화면 키가 되었으면 좋겠어요.
       좀 쉬운 단축키로요"): full screen on F and Enter (Honeyview's key); Alt+Enter, the file's properties, as Explorer's. */
    "toggle_fullscreen = \"Enter, F F, W F\"\n"
    "file_properties = \"Alt+Enter, F I\"\n"
    "toggle_toolbox = \"T\"\n"
    /* RFC-0002 Q6: pin it open, or give it a window of its own. */
    "toggle_toolbox_pin = \"Shift+T, W P\"\n"
    "toggle_toolbox_detach = \"Ctrl+T, W D\"\n"
    /* Owner, 2026-09-15: always on top, one chord away as well as in the menu and the titlebar. */
    "toggle_always_on_top = \"Ctrl+Shift+T, W T\"\n"
    /* RV-234 (owner, 2026-11-07: "타이틀바 우상단의 최대화 또는 창모드에 단축키 지정해 주세요"): beside Alt+Enter's full screen. */
    "toggle_maximize = \"Shift+Enter, W W\"\n"
    /* RV-367 (R403.6): the window-size card, as the right click on the title bar's Maximise does */
    "window_sizes = \"Ctrl+Shift+Enter, W Z\"\n"
    /* Owner, 2026-09-29: I is the file's information; the status line moves to Shift+I. */
    "toggle_osd = \"Shift+I, W O\"\n"
    /* Owner, 2026-10-16: the viewer once more, in a window of its own. */
    "new_window = \"Ctrl+N, W N\"\n"
    /* §3.22.1. RV-211 (owner, 2026-10-31: "펑션키 F1~F12 쓰는 단축키는 다른 키로 옮겨주세요"): no function keys —
       the help on ? (Shift+/), as many programs have it; F1 too, the one function key kept (owner, 2026-11-07, RV-231). */
    "open_settings = \"Ctrl+Comma, W S\"\n"
    "open_keys = \"W K\"\n"   /* R433.4: the keys window, beside Settings */
    "toggle_help = \"H, Shift+Slash, F1, W H\"\n"   /* RFC-0010 (D-367) */
    /* Owner, 2026-09-29: the file's size, pixels, codec, EXIF — in a window whose text can be copied. */
    "toggle_info = \"I, Ctrl+I\"\n"
    /* RV-256 (owner, 2026-11-08: "내부 로그 창도 있으면 좋겠어요"; asked, "Ctrl+Shift+L과 ☰ › 로그"): this window's log */
    "open_log = \"Ctrl+Shift+L, W L\"\n"
    /* RV-258 (D-310): the names already there that a copy or a move waits on, asked again after the window was closed */
    "open_clashes = \"Ctrl+Shift+K, W C\"\n"
    /* §3.14.6 (owner, 2026-09-24): the music in a window of its own — a song's, or the one behind the pictures. */
    "toggle_miniplayer = \"Shift+P, P M\"\n"
    /* RV-245 (owner, 2026-11-07: "ESC 대신에 Ctrl+Q로 종료하게 해 줘요. ESC는 그냥 최소화+Mute 까지만"): Esc closes what is
       open, and with nothing open puts the window down and the sound off at once. RV-276 (owner, 2026-11-13: "ESC 키는
       종료키로 바꾸고 숨기기(+뮤트) 키는 다른걸로 ... ` 가 좋겠어요"): Esc closes what is open, then the program;
       Backquote puts the window down and the sound off at once. */
    "quit = \"Ctrl+Q, W X\"\n"
    "close_or_quit = \"Escape\"\n"
    /* RFC-0010 (D-367): Q closes the widget on top, as Esc does, and never the program */
    "close_widget = \"Q\"\n"
    "minimize_mute = \"Backquote, W M\"\n"
    /* D-16 (owner, 2026-09-15): Ctrl + arrows size the window, Alt +
       arrows move it — everywhere, whatever is on screen. */
    "window_narrower = \"Ctrl+Left\"\n"
    "window_wider = \"Ctrl+Right\"\n"
    "window_shorter = \"Ctrl+Up\"\n"
    "window_taller = \"Ctrl+Down\"\n"
    "window_move_left = \"Alt+Left\"\n"
    "window_move_right = \"Alt+Right\"\n"
    "window_move_up = \"Alt+Up\"\n"
    "window_move_down = \"Alt+Down\"\n"
    /* RV-214 (owner, 2026-10-31: "위아래는 동영상과 이미지 둘 다 볼륨조절로"): Up and Down the volume wherever, a text's own
       lines first; with a picture it is the music behind it. */
    "media_volume_up = \"Up\"\n"   /* D-439: W and S are no longer the arrows (W the Window group to come) */
    "media_volume_down = \"Down\"\n"
    "\n"

    /* What is done to files: opening, saving, changing, keeping (RV-184: once in [ui]). */
    "[file]\n"
    "open_picker = \"O, Ctrl+O, F O\"\n"
    "open_folder = \"Ctrl+Shift+O, G O\"\n"
    "open_recent_list = \"Ctrl+Shift+R, F R\"\n"   /* the owner (2026-10-17): the recent files in a list window */
    /* §3.13 / §3.10 / §3.11 */
    "open_edit = \"E\"\n"
    "pick_colour = \"Shift+K\"\n"   /* RV-331: the colour picker */
    /* RV-334 (R459): an area marked on the picture; Ctrl+C and Ctrl+Shift+S are its own while there is one */
    "select_area = \"Shift+S, F A A\"\n"
    "area_copy = \"F A C\"\n"
    "area_text = \"F A T\"\n"   /* R462 */
    "area_save = \"F A S\"\n"
    "area_cut = \"F A X\"\n"
    "area_search = \"F A W\"\n"
    "quick_export = \"Ctrl+E, F E\"\n"
    "save_as = \"Ctrl+Shift+S, F S\"\n"
    "open_batch = \"Ctrl+B, F B\"\n"
    /* §3.18: triage. Delete is safe — it goes to the recycle bin — and
       Shift+Delete asks before it is not. */
    "delete_file = \"Delete, F D\"\n"
    "purge_file = \"Shift+Delete, F Shift+D\"\n"
    "undo = \"Z, Ctrl+Z\"\n"   /* RFC-0010 (D-367) */
    "redo = \"Ctrl+Y, Ctrl+Shift+Z\"\n"   /* RV-376 (R411.2) */
    "undo_list = \"Ctrl+H, F H\"\n"   /* RV-376 (R411.9): the history's panel */
    "rename_file = \"Ctrl+M, F2, F N\"\n"   /* RV-211: was F2; RV-293 (owner, 2026-11-15): F2 again, renaming where the name is */
    /* Owner, 2026-10-09: an Explorer window with the file on screen picked
       out — the archive itself for a page inside one. */
    "reveal_in_explorer = \"Ctrl+Enter, G R\"\n"
    /* D-86: the picture on screen through the system's print dialog. */
    "print = \"Ctrl+P, F P\"\n"
    "set_wallpaper = \"F W\"\n"   /* R432: the File group's Wallpaper */
    "open_favorites = \"G F\"\n"   /* R432: the Go group's Favourites */
    /* Owner, 2026-10-08: the file on screen copied to its folder, or moved
       to its own (Settings > Files). RV-211: C and M with Ctrl+Shift (were F6 and F7). */
    "copy_to_folder = \"Ctrl+Shift+C, G C S\"\n"
    "move_to_folder = \"Ctrl+Shift+M, G M S\"\n"
    /* Owner, 2026-10-16: any folder, typed or browsed, made when it is not there. RV-211: with Alt (were Shift+F6, F7). */
    "copy_to_other_folder = \"Alt+C, G C O\"\n"
    "move_to_other_folder = \"Alt+M, G M O\"\n"
    "toggle_classify = \"K\"\n"   /* RV-133: set files aside for the nine folders */
    /* RV-296, RV-297 (owner, 2026-11-16: "g의 파일 정리 동작을 이미지 뿐만 아니라 다른 동영상이나 음악, 텍스트파일에도"):
       the folders card for any file on screen */
    "folder_card = \"G D\"\n"   /* R432 (D-440): G is the Go group now; D its folders (Directories) */
    /* RFC-0010 (D-367): the file on screen to the folders card's default folder at once, as G C C / G M M */
    "copy_to_default = \"C, G C C\"\n"
    "move_to_default = \"X, G M M\"\n"
    /* R432 (D-440): the folders card's numbered folders, as G C 1 .. G M 9 */
    "copy_to_1 = \"G C 1\"\n"
    "copy_to_2 = \"G C 2\"\n"
    "copy_to_3 = \"G C 3\"\n"
    "copy_to_4 = \"G C 4\"\n"
    "copy_to_5 = \"G C 5\"\n"
    "copy_to_6 = \"G C 6\"\n"
    "copy_to_7 = \"G C 7\"\n"
    "copy_to_8 = \"G C 8\"\n"
    "copy_to_9 = \"G C 9\"\n"
    "move_to_1 = \"G M 1\"\n"
    "move_to_2 = \"G M 2\"\n"
    "move_to_3 = \"G M 3\"\n"
    "move_to_4 = \"G M 4\"\n"
    "move_to_5 = \"G M 5\"\n"
    "move_to_6 = \"G M 6\"\n"
    "move_to_7 = \"G M 7\"\n"
    "move_to_8 = \"G M 8\"\n"
    "move_to_9 = \"G M 9\"\n"
    /* RV-108: the frame on screen of a film or an animation, or the picture itself; a text's selection is its own Ctrl+C. */
    "copy_frame = \"Ctrl+C\"\n"
    "save_frame = \"Ctrl+Shift+E, F Shift+E\"\n"
    "\n"

    ,
    "[navigation]\n"
    /* Owner, 2026-09-09: page turning is on these keys and nothing else
       — PageDown/PageUp, Space/Enter and Backspace. The arrows, J/K and
       A/D were bound here too; they were removed on request so that what
       moves between files is a short, deliberate list. */
    /* . and , as well (owner, 2026-10-14); in a multi-page file they step its pages first ([multipage]),
       and in an animation or a film its frames ([playback]). */
    /* RV-214 (owner, 2026-10-31: "좌우키는 시간 이동이나 다음이전 페이지로 넘기는 기능으로"): Right and Left turn the page
       again; a film's own (seek) are asked first. */
    "next_page = \"PageDown, Space, Period, Right\"\n"   /* RV-281: Enter is full screen; D-439: D and A no longer the arrows */
    "prev_page = \"PageUp, Backspace, Shift+Space, Comma, Left\"\n"
    "first_page = \"Home, Ctrl+Home, G G\"\n"
    "last_page = \"End, Ctrl+End, G E\"\n"
    "skip_forward = \"Ctrl+PageDown, G T\"\n"   /* RV-214: Shift+arrows move the picture now */
    /* RV-224 (owner, 2026-11-06): two pages paired one page later or earlier; a film's own 30 s are asked first ([playback]) */
    "page_over_next = \"Shift+PageDown, G S\"\n"
    "page_over_back = \"Shift+PageUp, G Shift+S\"\n"
    "skip_backward = \"Ctrl+PageUp, G Shift+T\"\n"
    /* §3.7.2 gives "up to folder" Backspace and Alt+Up; Backspace turns a
       page (owner, 2026-09-09), Alt+Up moves the window and Ctrl+Up sizes
       it (D-16). Ctrl+Backspace: back, one step wider. */
    "up_to_folder = \"Ctrl+Backspace, G U\"\n"
    /* §3.8.1 point 4; in a folder, the folder beside (RV-179). The plain brackets, the keys used more (owner,
       2026-10-29, RV-183), in a film too (RV-184). */
    "next_archive = \"BracketRight, G N\"\n"
    "prev_archive = \"BracketLeft, G P\"\n"
    /* Owner, 2026-10-08: the list of what the archive (or the folder) holds,
       with a preview, in a window of its own. */
    "toggle_file_list = \"L, Ctrl+L\"\n"   /* RV-211: was F3 */
    "toggle_filmstrip = \"Shift+F\"\n"  /* RV-211: was F4; F is the whole screen */
    /* Owner, 2026-09-29: the playlist (or this folder's files), floating over the picture. */
    "toggle_playlist = \"P P\"\n"
    /* RV-276 (owner, 2026-11-13: "폴더를 루브라뷰에 붙여넣으면 그 밑의 동영상, 음악, 이미지, 만화파일, 압축파일 다 재생목록에"):
       files and folders copied in Explorer join the list, folders walked down */
    "list_paste = \"Ctrl+V\"\n"
    /* The open archive's names, read in the next code page (owner, 2026-10-01); a text's own is the same key. */
    "archive_names_cycle = \"Alt+N, V E\"\n"   /* RFC-0010: Shift+N is the first page alone; nowhere else to reach it */
    "\n"

    "[image]\n"
    /* RV-333 (R389, D-422): the rating; the digits alone are the fit modes */
    "rate_0 = \"Alt+0, F 0\"\n"
    "rate_1 = \"Alt+1, F 1\"\n"
    "rate_2 = \"Alt+2, F 2\"\n"
    "rate_3 = \"Alt+3, F 3\"\n"
    "rate_4 = \"Alt+4, F 4\"\n"
    "rate_5 = \"Alt+5, F 5\"\n"
    "rate_reject = \"Alt+Minus, F X\"\n"
    "fit_window = \"1\"\n"
    "fit_width = \"2\"\n"
    "fit_height = \"3\"\n"
    "actual_size = \"4\"\n"
    "zoom_reset = \"0\"\n"                 /* back to the fitted size, which is 100% (D-97); 4 is real size (owner, 2026-10-15) */
    "smart_fit = \"5\"\n"
    "fit_stretch = \"6\"\n"
    "aspect_cycle = \"Ctrl+Shift+A, V A\"\n"   /* RFC-0010: Shift+A is kept clear */       /* the shape the picture is shown in, round (D-94) */
    "toggle_fit_lock = \"Shift+L, V L\"\n"
    "zoom_in = \"Plus, Shift+Period\"\n"   /* RFC-0010 (D-367) */
    "zoom_out = \"Minus, Shift+Comma\"\n"
    /* RV-214 (owner, 2026-10-31: "쉬프트 화살표키를 동영상, 이미지 둘 다에서 화면 위에서 이동하는 키로"): Shift and an
       arrow move a picture or a film larger than the window (the arrows alone did, 2026-10-14). */
    "pan_left = \"Shift+Left\"\n"
    "pan_right = \"Shift+Right\"\n"
    "pan_up = \"Shift+Up\"\n"
    "pan_down = \"Shift+Down\"\n"
    "rotate_cw = \"Y\"\n"
    "rotate_ccw = \"Shift+Y\"\n"
    "flip_horizontal = \"B, V H\"\n"
    "flip_vertical = \"Shift+B, V V\"\n"
    "toggle_nearest = \"Shift+J, V N\"\n"   /* RFC-0010: beside the pixel grid */
    /* RV-297 (owner, 2026-11-16: "그 이전 g의 기본 동작은 j로"): the pixel grid on J (G until 1.45, Shift+G in 1.46) */
    "toggle_pixel_grid = \"J, V J\"\n"
    "toggle_layout = \"N\"\n"
    /* RV-290: a picture has no end to cycle; its Ctrl+R turns the shuffle (a film's and a song's [playback] come first) */
    "toggle_shuffle = \"Ctrl+R, P H\"\n"
    "toggle_first_page_alone = \"Shift+N, V B\"\n"
    "toggle_spread_detect = \"\"\n"
    /* R463: the View group's own */
    "center_picture = \"V C\"\n"
    "zoom_cycle = \"V Z\"\n"
    "fit_cycle = \"V F\"\n"
    "\n"

    /* §3.20.2. A multi-page TIFF or an ICO does not advance by itself,
       so its sub-pages are stepped rather than played. */
    "[multipage]\n"
    "subpage_next = \"Period, G I\"\n"
    "subpage_prev = \"Comma, G Shift+I\"\n"
    "\n"

    /* Asked first while one runs; U starts one from anywhere (asked last otherwise; F5 too until RV-211). Ctrl+] is faster —
       a shorter wait — as it is a film's speed and a text's scrolling (RV-184). */
    "[slideshow]\n"
    "toggle_slideshow = \"U, P S\"\n"   /* RFC-0010: S is down */
    "interval_down = \"Ctrl+BracketRight, P U\"\n"
    "interval_up = \"Ctrl+BracketLeft, P Shift+U\"\n"
    "interval_down_fine = \"Ctrl+Shift+BracketRight, P F U\"\n"
    "interval_up_fine = \"Ctrl+Shift+BracketLeft, P F Shift+U\"\n"
    "\n"

    /* §3.20.1: a film, music or an animated picture (D-16: once [animation], then [media]). A mode's own
       context is asked first, which lets `Space` both turn a page and play, and `.` `,` step a page or a frame. */
    "[playback]\n"
    "media_play_pause = \"Space\"\n"
    "anim_step_forward = \"Period, P F F\"\n"
    "anim_step_back = \"Comma, P F Shift+F\"\n"
    "anim_speed_up = \"Ctrl+BracketRight, P U\"\n"   /* RV-184: faster and slower, as everywhere */
    "anim_speed_down = \"Ctrl+BracketLeft, P Shift+U\"\n"
    "media_speed_reset = \"Ctrl+Backslash, P N\"\n"
    /* D-16 (owner, 2026-09-15): the arrows seek 5 s and change the volume
       5 % while a video or music page is on screen. They turn no pages
       (owner, 2026-09-09), so nothing else is lost. */
    "media_seek_forward = \"Right\"\n"   /* D-439: D and A no longer the arrows */
    "media_seek_back = \"Left\"\n"
    /* 30 s (owner, 2026-09-29); RV-214: on Shift+PageDown / PageUp, Shift+arrows moving the picture. */
    "media_seek_forward_long = \"Shift+PageDown\"\n"
    "media_seek_forward_fine = \"Ctrl+Shift+Right, P F L\"\n"
    "media_seek_back_fine = \"Ctrl+Shift+Left, P F E\"\n"
    "media_seek_back_long = \"Shift+PageUp\"\n"
    "media_mute = \"M\"\n"   /* RFC-0010 (D-367) */
    /* D-15 A-B repeat: the brackets with Shift (RV-184), the two ends marked. */
    "media_ab_a = \"Shift+BracketLeft, P A\"\n"
    "media_ab_b = \"Shift+BracketRight, P B\"\n"
    "media_ab_clear = \"Backslash, P C\"\n"
    /* The same two points, typed (owner, 2026-09-24). */
    "media_ab_edit = \"Shift+Backslash, P E\"\n"
    /* Owner, 2026-09-29: at the end of a film or a song — stop, next, this one again, all round, shuffle. */
    "media_repeat_cycle = \"Ctrl+R, P R\"\n"
    "media_stop = \"P X\"\n"   /* R463 */
    "\n"

    /* R463: under [video], which a song asks too; an animated picture has no subtitles, so U is the slide show there */
    "[video]\n"
    /* §3.16.1 / R135: an external subtitle that runs early or late is
       nudged half a second at a time; RV-369 (R404.5): a song's words too, so these are the playing keys, not only
       a film's. */
    "subtitle_earlier = \"U, S E\"\n"   /* RFC-0010: Z / X / C are the file's */
    "subtitle_later = \"Shift+U, S L\"\n"
    /* A tenth of a second at a time, and back to the file's own times (owner, 2026-10-16). */
    "subtitle_earlier_fine = \"Ctrl+U, S F E\"\n"
    "subtitle_later_fine = \"Ctrl+Shift+U, S F L\"\n"
    "subtitle_sync_reset = \"Alt+U, S R\"\n"
    /* §3.16.2 / R135: the next sound track, and the next subtitle. */
    "next_audio_track = \"R, A A\"\n"
    "next_subtitle_track = \"B, S S\"\n"
    /* RV-115: the subtitles as a list in a window of its own. */
    "toggle_subtitle_window = \"Shift+B, S W\"\n"
    /* RV-407 (R456; owner, 2026-12-25): an empty line where the film is, and its end. */
    "insert_subtitle = \"Insert\"\n"
    "end_subtitle = \"Shift+Insert\"\n"
    /* RV-270 (owner, 2026-11-11: "E를 기존의 동작으로 그대로 유지하고, 새로 생긴 필터 기능은 다른 단축키로"): beside E,
       which edits a paused film's frame; Shift+E was bound nowhere. */
    "film_adjust = \"Shift+E\"\n"
    /* R463: the Subtitles and Sound groups' own, a film's and a song's */
    "toggle_subtitles = \"S O\"\n"
    "choose_subtitle_track = \"S C\"\n"
    "extract_subtitles = \"S X\"\n"
    "audio_device = \"A O\"\n"
    "media_eq_cycle = \"A E\"\n"
    "media_eq_window = \"A B\"\n"
    "media_night_toggle = \"A N\"\n"
    "[audio]\n"
    "media_visualizer_cycle = \"A V\"\n"
    "\n"

    /* RFC-0005: a text page's own keys, before the rest (owner, 2026-10-17:
       auto-scroll first, its speed changed while it runs; the size and the
       line spacing easy to change). While auto-scroll runs, Up and Down are
       its speed too. RV-184: faster and slower on Ctrl+] and Ctrl+[, bigger and smaller on Plus and Minus,
       the spacing with Alt (as Alt+wheel), the encoding on Shift+N; E is Edit and Ctrl+L the file list here too. */
    "[text]\n"
    "text_rotate_cw = \"Y\"\n"   /* RV-385 (R421): the page turned whole, as a picture on Y */
    "text_rotate_ccw = \"Shift+Y\"\n"
    "text_autoscroll = \"Space\"\n"   /* RFC-0010 (D-367) */
    "text_reload = \"Ctrl+R\"\n"   /* S, akin to the slide show (owner, 2026-10-20); Space too (2026-10-18) */
    "text_faster = \"Ctrl+BracketRight, Shift+Up, P U\"\n"
    "text_slower = \"Ctrl+BracketLeft, Shift+Down, P Shift+U\"\n"
    "text_line_down = \"Down\"\n"
    "text_line_up = \"Up\"\n"
    "text_screen_down = \"PageDown\"\n"
    "text_screen_up = \"PageUp, Shift+Space\"\n"
    "text_top = \"Home, G G\"\n"
    "text_bottom = \"End, G E\"\n"
    "text_bigger = \"Plus, Shift+Period, Ctrl+Plus\"\n"
    "text_smaller = \"Minus, Shift+Comma, Ctrl+Minus\"\n"
    "text_spacing_more = \"Alt+Plus, V S\"\n"
    "text_spacing_less = \"Alt+Minus, V Shift+S\"\n"
    "text_breaks = \"B, V P\"\n"
    "text_indent = \"Shift+B, V I\"\n"
    "text_wrap = \"U, V W\"\n"
    "text_find = \"Ctrl+F\"\n"
    "text_find_next = \"Ctrl+G\"\n"
    "text_find_prev = \"Ctrl+Shift+G\"\n"
    "text_encoding = \"N, V E\"\n"
    "text_copy = \"Ctrl+C\"\n"
    "text_select_all = \"Ctrl+A\"\n"
};

static const char *const RETIRED_PARTS[] = {
    "[common]\n"
    "quit = \"Escape\"\n"   /* RV-245: Esc minimises and mutes now; Ctrl+Q quits */
    "minimize_mute = \"Escape\"\n"   /* RV-276: Esc closes, then quits (close_or_quit); Backquote minimises and mutes */
    "toggle_fullscreen = \"F, F11, Alt+Enter\"\n"
    "toggle_fullscreen = \"F, Alt+Enter\"\n"   /* RV-281: Alt+Enter is the file's properties, Enter full screen */
    "open_settings = \"F10, Ctrl+Comma\"\n"
    "toggle_help = \"F1\"\n"
    "[file]\n"
    "rename_file = \"F2\"\n"
    "copy_to_folder = \"F6\"\n"
    "move_to_folder = \"F7\"\n"
    "copy_to_other_folder = \"Shift+F6\"\n"
    "move_to_other_folder = \"Shift+F7\"\n"
    "[navigation]\n"
    "toggle_file_list = \"F3\"\n"
    "toggle_filmstrip = \"F4\"\n"
    "[slideshow]\n"
    "toggle_slideshow = \"S, F5\"\n"
    /* RV-214: the arrows' defaults before Shift moved the picture */
    "[image]\n"
    "toggle_pixel_grid = \"G\"\n"         /* RV-297: the grid's keys before J */
    "toggle_pixel_grid = \"Shift+G\"\n"
    "pan_left = \"Left\"\n"
    "pan_right = \"Right\"\n"
    "pan_up = \"Up\"\n"
    "pan_down = \"Down\"\n"
    "[navigation]\n"
    /* RV-231: the help as RV-211 left it, before F1 came back beside ? (a retired binding is matched by action) */
    "toggle_help = \"Shift+Slash\"\n"
    "next_page = \"PageDown, Space, Enter, Period\"\n"
    "next_page = \"PageDown, Space, Enter, Period, Right\"\n"   /* RV-281: before Enter went to full screen */
    "prev_page = \"PageUp, Backspace, Shift+Space, Comma\"\n"
    "skip_forward = \"Shift+Right, Ctrl+PageDown\"\n"
    "skip_backward = \"Shift+Left, Ctrl+PageUp\"\n"
    "[playback]\n"
    "media_seek_forward_long = \"Shift+Right\"\n"
    "media_seek_back_long = \"Shift+Left\"\n"
    "media_volume_up = \"Up\"\n"
    "media_volume_down = \"Down\"\n"
    /* RFC-0010 (D-367, owner 2026-11-18: "새 키 기준으로 ... 그대로 유지된 것은 기존 값 그대로"): 1.48's defaults; a row still
       holding one of them takes the new keys, a row the user changed stays theirs */
    "[common]\n"
    "toggle_help = \"Shift+Slash, F1\"\n"
    "media_volume_up = \"Up\"\n"
    "media_volume_down = \"Down\"\n"
    "[file]\n"
    "undo = \"Ctrl+Z\"\n"
    "[navigation]\n"
    "next_page = \"PageDown, Space, Period, Right\"\n"
    "prev_page = \"PageUp, Backspace, Shift+Space, Comma, Left\"\n"
    "toggle_file_list = \"Ctrl+L\"\n"
    "archive_names_cycle = \"Shift+N\"\n"
    "[image]\n"
    "aspect_cycle = \"Shift+A\"\n"
    "toggle_fit_lock = \"L\"\n"
    "zoom_in = \"Plus\"\n"
    "zoom_out = \"Minus\"\n"
    "rotate_cw = \"R\"\n"
    "rotate_ccw = \"Shift+R\"\n"
    "flip_horizontal = \"H\"\n"
    "flip_vertical = \"V\"\n"
    "toggle_nearest = \"N\"\n"
    "toggle_layout = \"B\"\n"
    "toggle_spread_detect = \"Shift+B\"\n"
    "[slideshow]\n"
    "toggle_slideshow = \"S\"\n"
    "[playback]\n"
    "media_seek_forward = \"Right\"\n"
    "media_seek_back = \"Left\"\n"
    "media_mute = \"Shift+M\"\n"
    "[video]\n"
    "subtitle_earlier = \"Z\"\n"
    "subtitle_later = \"X\"\n"
    "subtitle_earlier_fine = \"Shift+Z\"\n"
    "subtitle_later_fine = \"Shift+X\"\n"
    "subtitle_sync_reset = \"Alt+Z\"\n"
    "next_audio_track = \"A\"\n"
    "next_subtitle_track = \"C\"\n"
    "toggle_subtitle_window = \"Shift+C\"\n"
    "[text]\n"
    "text_autoscroll = \"S, Space\"\n"
    "text_line_down = \"Down\"\n"
    "text_line_up = \"Up\"\n"
    "text_screen_down = \"PageDown\"\n"
    "text_screen_up = \"PageUp, Shift+Space\"\n"
    "text_bigger = \"Plus, Ctrl+Plus\"\n"
    "text_smaller = \"Minus, Ctrl+Minus\"\n"
    "text_wrap = \"W\"\n"
    "text_encoding = \"Shift+N\"\n"
    /* R432 (D-439, D-440): 1.76's defaults before the G and F groups and the release of W, A, S and D; a row still
       holding one of them takes the new keys, a row the user changed stays theirs */
    "[common]\n"
    "toggle_fullscreen = \"F, Enter\"\n"
    "file_properties = \"Alt+Enter\"\n"
    "media_volume_up = \"W, Up\"\n"
    "media_volume_down = \"S, Down\"\n"
    "[file]\n"
    "open_picker = \"O, Ctrl+O\"\n"
    "open_folder = \"Ctrl+Shift+O\"\n"
    "open_recent_list = \"Ctrl+Shift+R\"\n"
    "quick_export = \"Ctrl+E\"\n"
    "save_as = \"Ctrl+Shift+S\"\n"
    "open_batch = \"Ctrl+B\"\n"
    "delete_file = \"Delete\"\n"
    "purge_file = \"Shift+Delete\"\n"
    "undo_list = \"Ctrl+H\"\n"
    "rename_file = \"Ctrl+M, F2\"\n"
    "reveal_in_explorer = \"Ctrl+Enter\"\n"
    "print = \"Ctrl+P\"\n"
    "copy_to_folder = \"Ctrl+Shift+C\"\n"
    "move_to_folder = \"Ctrl+Shift+M\"\n"
    "copy_to_other_folder = \"Alt+C\"\n"
    "move_to_other_folder = \"Alt+M\"\n"
    "folder_card = \"G\"\n"
    "copy_to_default = \"C\"\n"
    "move_to_default = \"X\"\n"
    "save_frame = \"Ctrl+Shift+E\"\n"
    "[navigation]\n"
    "next_page = \"D, PageDown, Space, Period, Right\"\n"
    "prev_page = \"A, PageUp, Backspace, Shift+Space, Comma, Left\"\n"
    "first_page = \"Home, Ctrl+Home\"\n"
    "last_page = \"End, Ctrl+End\"\n"
    "skip_forward = \"Ctrl+PageDown\"\n"
    "page_over_next = \"Shift+PageDown\"\n"
    "page_over_back = \"Shift+PageUp\"\n"
    "skip_backward = \"Ctrl+PageUp\"\n"
    "up_to_folder = \"Ctrl+Backspace\"\n"
    "next_archive = \"BracketRight\"\n"
    "prev_archive = \"BracketLeft\"\n"
    "[image]\n"
    "rate_0 = \"Alt+0\"\n"
    "rate_1 = \"Alt+1\"\n"
    "rate_2 = \"Alt+2\"\n"
    "rate_3 = \"Alt+3\"\n"
    "rate_4 = \"Alt+4\"\n"
    "rate_5 = \"Alt+5\"\n"
    "rate_reject = \"Alt+Minus\"\n"
    "[multipage]\n"
    "subpage_next = \"Period\"\n"
    "subpage_prev = \"Comma\"\n"
    "[playback]\n"
    "media_seek_forward = \"D, Right\"\n"
    "media_seek_back = \"A, Left\"\n"
    "[text]\n"
    "text_line_down = \"S, Down\"\n"
    "text_line_up = \"W, Up\"\n"
    "text_screen_down = \"D, PageDown\"\n"
    "text_screen_up = \"A, PageUp, Shift+Space\"\n"
    "text_top = \"Home\"\n"
    "text_bottom = \"End\"\n"
    ,
    /* R463 (D-457, D-458): 1.84's defaults before the P, V, S and A groups and the zoom's new pair; a row still
       holding one of them takes the new keys, a row the user changed stays theirs */
    "[common]\n"
    "toggle_fullscreen = \"Enter, F F\"\n"
    "toggle_toolbox_pin = \"Shift+T\"\n"
    "toggle_toolbox_detach = \"Ctrl+T\"\n"
    "toggle_always_on_top = \"Ctrl+Shift+T\"\n"
    "toggle_maximize = \"Shift+Enter\"\n"
    "window_sizes = \"Ctrl+Shift+Enter\"\n"
    "toggle_osd = \"Shift+I\"\n"
    "new_window = \"Ctrl+N\"\n"
    "open_settings = \"Ctrl+Comma\"\n"
    "toggle_help = \"H, Shift+Slash, F1\"\n"
    "open_log = \"Ctrl+Shift+L\"\n"
    "open_clashes = \"Ctrl+Shift+K\"\n"
    "toggle_miniplayer = \"Shift+P\"\n"
    "quit = \"Ctrl+Q\"\n"
    "minimize_mute = \"Backquote\"\n"
    "[navigation]\n"
    "toggle_playlist = \"P\"\n"
    "archive_names_cycle = \"Alt+N\"\n"
    "[image]\n"
    "aspect_cycle = \"Ctrl+Shift+A\"\n"
    "toggle_fit_lock = \"Shift+L\"\n"
    "zoom_in = \"R, Plus\"\n"
    "zoom_out = \"V, Minus\"\n"
    "flip_horizontal = \"B\"\n"
    "flip_vertical = \"Shift+B\"\n"
    "toggle_nearest = \"Shift+J\"\n"
    "toggle_pixel_grid = \"J\"\n"
    "toggle_shuffle = \"Ctrl+R\"\n"
    "toggle_first_page_alone = \"Shift+N\"\n"
    "[slideshow]\n"
    "toggle_slideshow = \"U\"\n"
    "interval_down = \"Ctrl+BracketRight\"\n"
    "interval_up = \"Ctrl+BracketLeft\"\n"
    "interval_down_fine = \"Ctrl+Shift+BracketRight\"\n"
    "interval_up_fine = \"Ctrl+Shift+BracketLeft\"\n"
    "[playback]\n"
    "anim_step_forward = \"Period\"\n"
    "anim_step_back = \"Comma\"\n"
    "anim_speed_up = \"Ctrl+BracketRight\"\n"
    "anim_speed_down = \"Ctrl+BracketLeft\"\n"
    "media_speed_reset = \"Ctrl+Backslash\"\n"
    "media_seek_forward_fine = \"Ctrl+Shift+Right\"\n"
    "media_seek_back_fine = \"Ctrl+Shift+Left\"\n"
    "media_ab_a = \"Shift+BracketLeft\"\n"
    "media_ab_b = \"Shift+BracketRight\"\n"
    "media_ab_clear = \"Backslash\"\n"
    "media_ab_edit = \"Shift+Backslash\"\n"
    "media_repeat_cycle = \"Ctrl+R\"\n"
    "subtitle_earlier = \"U\"\n"
    "subtitle_later = \"Shift+U\"\n"
    "subtitle_earlier_fine = \"Ctrl+U\"\n"
    "subtitle_later_fine = \"Ctrl+Shift+U\"\n"
    "subtitle_sync_reset = \"Alt+U\"\n"
    "[video]\n"
    "next_audio_track = \"R\"\n"
    "next_subtitle_track = \"B\"\n"
    "toggle_subtitle_window = \"Shift+B\"\n"
    "[text]\n"
    "text_faster = \"Ctrl+BracketRight, Shift+Up\"\n"
    "text_slower = \"Ctrl+BracketLeft, Shift+Down\"\n"
    "text_bigger = \"R, Plus, Ctrl+Plus\"\n"
    "text_smaller = \"V, Minus, Ctrl+Minus\"\n"
    "text_spacing_more = \"Alt+Plus\"\n"
    "text_spacing_less = \"Alt+Minus\"\n"
    "text_breaks = \"B\"\n"
    "text_indent = \"Shift+B\"\n"
    "text_wrap = \"U\"\n"
    "text_encoding = \"N\"\n"
};

/* The parts one after another; `room` is kept above what they hold (test_default_keymap reads the last line back) */
static const char *joined_once(char *out, size_t room, const char *const *parts, size_t count) {
    if (out[0] != '\0') return out;
    size_t at = 0;
    for (size_t i = 0; i < count; ++i) {
        size_t n = proven_cstr_len(parts[i]);
        if (at + n >= room) break;
        proven_sys_mem_copy(out + at, parts[i], n);
        at += n;
    }
    out[at] = '\0';
    return out;
}

const char *rubraview_default_keymap(void) {
    static char joined[16384];
    return joined_once(joined, sizeof joined, KEYMAP_PARTS, sizeof KEYMAP_PARTS / sizeof KEYMAP_PARTS[0]);
}

const char *rubraview_default_keymap_retired(void) {
    static char joined[16384];
    return joined_once(joined, sizeof joined, RETIRED_PARTS, sizeof RETIRED_PARTS / sizeof RETIRED_PARTS[0]);
}
