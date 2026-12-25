#ifndef RUBRAVIEW_FILEMANAGE_H
#define RUBRAVIEW_FILEMANAGE_H

#include "rubraview/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * File management, curation and lifecycle decisions (RFC-0001 §3.18,
 * §3.19), RV-070 to RV-074.
 *
 * These are the parts of M7 that decide something rather than call
 * something: what an undo would put back, whether a filename is legal,
 * which folder a number key means, what a drop should be treated as,
 * and whether a second launch should hand over to the first. The Windows
 * calls behind them — the recycle bin, `MoveFileExW`, a named mutex,
 * `WM_COPYDATA` — are in the PAL.
 *
 * The reason to draw the line here is that these are the decisions that
 * lose a reader's files when they are wrong.
 */

/* ---- §3.18.2 renaming ---- */

typedef enum rubraview_rename_err {
    RUBRAVIEW_RENAME_OK = 0,
    RUBRAVIEW_RENAME_ERR_EMPTY,
    RUBRAVIEW_RENAME_ERR_ILLEGAL_CHAR,   /* one of \ / : * ? " < > | */
    RUBRAVIEW_RENAME_ERR_RESERVED_NAME,  /* CON, PRN, AUX, NUL, COM1..9, LPT1..9 */
    RUBRAVIEW_RENAME_ERR_TRAILING,       /* Windows silently strips a trailing dot or space */
    RUBRAVIEW_RENAME_ERR_TOO_LONG,
} rubraview_rename_err_t;

/**
 * Whether a proposed *filename* (not a path) can be written on Windows.
 * The reserved device names are the part people forget: a file called
 * `NUL.jpg` cannot exist, and the rename would fail after the old name
 * had already gone.
 */
rubraview_rename_err_t rubraview_rename_validate(proven_u8str_view_t filename);

/** A short explanation, for the rename box. */
proven_u8str_view_t rubraview_rename_error_text(rubraview_rename_err_t err);

/**
 * §3.18.2: the rename box opens with the stem selected and the extension
 * left alone, so typing immediately replaces the title without losing
 * the format. Returns the stem's length in bytes.
 */
size_t rubraview_rename_stem_length(proven_u8str_view_t filename);

/** Join a new stem to the old extension. */
proven_u8str_view_t rubraview_rename_compose(proven_arena_t *arena, proven_u8str_view_t old_filename, proven_u8str_view_t new_stem);

/**
 * The rename box's text: typed or composed text appended to `buffer`
 * (`*length` bytes used, room for `capacity` with its terminator). Only
 * whole UTF-8 characters go in — a character that would not fit is left
 * out rather than cut — and control characters are skipped. Returns the
 * bytes added. The buffer stays NUL-terminated.
 */
size_t rubraview_rename_append(char *buffer, size_t capacity, size_t *length, proven_u8str_view_t text);

/** Backspace: one whole UTF-8 character off the end (a Hangul syllable is three bytes). */
void rubraview_rename_backspace(char *buffer, size_t *length);

/* ---- §3.18.1 / §3.18.3 the undo stack ---- */

typedef enum rubraview_file_op {
    RUBRAVIEW_FILE_OP_RECYCLE = 0,  /* to the recycle bin: undoable */
    RUBRAVIEW_FILE_OP_MOVE,         /* curation move: undoable */
    RUBRAVIEW_FILE_OP_COPY,         /* curation copy: the undo is a delete of the copy */
    RUBRAVIEW_FILE_OP_RENAME,       /* undoable by renaming back */
    RUBRAVIEW_FILE_OP_PURGE,        /* Shift+Delete: NOT undoable, and recorded as such */
} rubraview_file_op_t;

typedef struct rubraview_file_action {
    rubraview_file_op_t op;
    proven_u8str_view_t source_path;      /* where it was */
    proven_u8str_view_t target_path;      /* where it went; empty for a recycle or a purge */
    size_t  playlist_index;   /* where it sat in the sequence, so undo can put it back there */
    uint32_t batch;           /* 1.23.0: not 0 for the files of one move, copy or bin of many; one undo takes them all */
    bool sidecar;             /* RV-333: a picture's sidecar, gone with it: never keeps the picture from coming back */
} rubraview_file_action_t;

#define RUBRAVIEW_UNDO_CAPACITY 64

typedef struct rubraview_undo_stack {
    rubraview_file_action_t actions[RUBRAVIEW_UNDO_CAPACITY];
    size_t count;
} rubraview_undo_stack_t;

/**
 * Record an action. A purge is recorded too — not because it can be
 * undone, but so that `Ctrl+Z` after one can say *why* it will not work
 * instead of silently undoing the action before it, which would be the
 * worst possible answer.
 */
void rubraview_undo_push(rubraview_undo_stack_t *stack, rubraview_file_action_t action);

typedef enum rubraview_undo_result {
    RUBRAVIEW_UNDO_NOTHING = 0,      /* the stack is empty */
    RUBRAVIEW_UNDO_AVAILABLE,        /* `out_action` says what to reverse */
    RUBRAVIEW_UNDO_IRREVERSIBLE,     /* the last action was a permanent delete */
} rubraview_undo_result_t;

/**
 * What `Ctrl+Z` should do. The action is only removed from the stack
 * when the caller says the reversal succeeded, so a failed undo does not
 * quietly skip to the one before it.
 */
rubraview_undo_result_t rubraview_undo_peek(const rubraview_undo_stack_t *stack,
                                            rubraview_file_action_t *out_action);
void rubraview_undo_commit(rubraview_undo_stack_t *stack);

/** 1.23.0: whether the action now on top belongs to `batch` (not 0), so the same undo goes on to it. */
bool rubraview_undo_same_batch(const rubraview_undo_stack_t *stack, uint32_t batch);

/** Whether an operation is one an undo can reverse at all. */
bool rubraview_file_op_is_undoable(rubraview_file_op_t op);

/* ---- §3.18.3 curation ---- */

typedef enum rubraview_curation_mode {
    RUBRAVIEW_CURATION_MOVE = 0,
    RUBRAVIEW_CURATION_COPY,
} rubraview_curation_mode_t;

typedef struct rubraview_curation {
    proven_u8str_view_t dirs[9];                  /* dir_1 .. dir_9; an empty slot is unbound */
    rubraview_curation_mode_t mode;
    /* Owner, 2026-10-08: the file on screen copied to one folder, or moved
       to one, each its own key (`copy_to_folder`, `move_to_folder`).
       Empty: not set. */
    proven_u8str_view_t copy_dir;
    proven_u8str_view_t move_dir;
} rubraview_curation_t;

/** Read the `[curation]` section of settings.ini (§3.18.3). */
rubraview_curation_t rubraview_curation_parse(proven_arena_t *arena, proven_u8str_view_t settings_ini);

/**
 * The folder a number key means, or an empty slice when that key is not
 * bound. `digit` is 1 to 9.
 */
proven_u8str_view_t rubraview_curation_target(const rubraview_curation_t *curation, int32_t digit);

/**
 * What the viewer should do after a curation action: a move takes the
 * file out of the sequence, so the viewer advances; a copy leaves it
 * where it is, so the viewer stays. Getting this backwards would make
 * copy mode unusable.
 */
bool rubraview_curation_advances(const rubraview_curation_t *curation);

/**
 * Where a file named `filename` goes in `dir` without replacing what is
 * there (owner, 2026-10-08): the name itself when it is free, else the
 * name with ` (2)` before its extension, ` (3)` when that is taken, and so on
 * (`page.jpg`, `page (2).jpg`, `page (3).jpg`; RV-259, D-311: it was -1, then _2). `exists` answers for a full
 * path. Empty when no free name was found in 9999 tries or the arena is
 * full.
 */
typedef bool (*rubraview_path_exists_fn)(void *ctx, proven_u8str_view_t path);
proven_u8str_view_t rubraview_filing_target(proven_arena_t *arena, proven_u8str_view_t dir, proven_u8str_view_t filename,
                                rubraview_path_exists_fn exists, void *ctx);

/**
 * The same for a copy Edit makes (RV-266; owner, 2026-11-10: "img1_edit_2.jpg 식으로 ... 빈 숫자가 나올 때까지"):
 * `img1_edit.jpg`, else `img1_edit_2.jpg`, `img1_edit_3.jpg` ... the first that is free.
 */
proven_u8str_view_t rubraview_filing_target_underscore(proven_arena_t *arena, proven_u8str_view_t dir, proven_u8str_view_t filename,
                                                       rubraview_path_exists_fn exists, void *ctx);

/**
 * A folder typed for a copy or a move (owner, 2026-10-16: "복사 및 이동할 때
 * 거기서 바로 새 폴더 추가"): what Enter does with it. A folder that is
 * there takes the files; one that is not is offered first, and made when
 * Enter comes again for the same path (`offered`); a file there, or
 * nothing typed, takes nothing.
 */
typedef enum rubraview_target_step {
    RUBRAVIEW_TARGET_NOTHING = 0,   /* nothing typed */
    RUBRAVIEW_TARGET_USE,           /* the folder is there: put the files in it */
    RUBRAVIEW_TARGET_OFFER,         /* not there yet: say it will be made on the next Enter */
    RUBRAVIEW_TARGET_MAKE,          /* offered already: make it, then put the files in it */
    RUBRAVIEW_TARGET_NOT_FOLDER,    /* a file has that name */
} rubraview_target_step_t;

rubraview_target_step_t rubraview_target_folder_step(proven_u8str_view_t path, bool exists, bool is_directory, proven_u8str_view_t offered);

/** The typed text without the spaces and quotes round it (Explorer's "Copy as path"). */
proven_u8str_view_t rubraview_target_folder_trim(proven_u8str_view_t typed);

/**
 * RV-207: whether a file or folder on the clipboard is pasted into `dir`
 * (owner, 2026-11-01): a cut into the folder it is in already is nothing to
 * do; a folder into itself or a folder under it would copy without end.
 */
typedef enum {
    RUBRAVIEW_PASTE_GO = 0,
    RUBRAVIEW_PASTE_HERE_ALREADY,   /* a cut, its folder `dir` itself */
    RUBRAVIEW_PASTE_INTO_ITSELF,    /* `dir` is `source` or under it */
} rubraview_paste_check_t;
rubraview_paste_check_t rubraview_paste_check(proven_u8str_view_t source, proven_u8str_view_t dir, bool moving);

/**
 * RV-377 (R412.3; owner, 2026-12-03: "선택된 폴더들과 하위폴더들에 대해서도 압축파일의 경로 구조가 그대로 복사되지 않고, 그
 * 선택된 폴더와 파일들이 있던 폴더 기준으로 새 폴더(혹은 압축파일 내 경로)에 들어가게요"): the name a file on disk takes in an
 * archive it is pasted into. `inner` is the archive's folder shown ("" the top, "q/r"), `top` an item picked (a file or a
 * folder), `path` the file (`top` itself, or under it): `inner` / the top's own name / what is under it, with `/`.
 * Nothing above the folder the item was picked in comes along. 0 when `path` is not `top` or under it, or `cap` is short.
 */
size_t rubraview_paste_entry_name(proven_u8str_view_t inner, proven_u8str_view_t top, proven_u8str_view_t path, char *out, size_t cap);

/* ---- §3.19.1 single instance ---- */

typedef enum rubraview_instance_action {
    RUBRAVIEW_INSTANCE_RUN = 0,     /* no other instance, or single-instance is off */
    RUBRAVIEW_INSTANCE_HAND_OVER,   /* send the path to the running one and exit 0 */
} rubraview_instance_action_t;

/**
 * §3.19.1. Handing over is only right when there is something to hand:
 * launching a second copy with no arguments while one is already running
 * should still bring that one forward, but a launch with no arguments
 * and no running instance must start normally.
 */
rubraview_instance_action_t rubraview_instance_decide(bool single_instance_enabled,
                                                      bool another_is_running);

/* ---- §3.19.3 shell registration ---- */

/**
 * The ProgID for one extension, e.g. "jpg" → "Rubraview.jpg". Written
 * once here so registering and unregistering cannot disagree about the
 * name — which is how leftover registry entries happen.
 */
proven_u8str_view_t rubraview_shell_progid(proven_arena_t *arena, proven_u8str_view_t extension);

/** The extensions made file types of ours when none is named (`--register-shell` without `--types`, the
    installer's), as a `;`-separated list: every kind but the archives (D-277). */
proven_u8str_view_t rubraview_shell_extensions(void);

/* The same list by kind, so a reader can give Rubraview the comics and
   leave the pictures with another program (owner, 2026-10-09). */
#define RUBRAVIEW_SHELL_PICTURES 1u
#define RUBRAVIEW_SHELL_COMICS   2u
#define RUBRAVIEW_SHELL_VIDEO    4u
#define RUBRAVIEW_SHELL_MUSIC    8u
#define RUBRAVIEW_SHELL_ALL      15u
/* D-86: ZIP, 7z, RAR, ALZ, EGG: the right-click menu. D-277 (owner 2026-11-05): a file type of ours too, but only
   when named (Settings › Explorer's box, `--types=zip` or `archives`), so this is not in ALL. */
#define RUBRAVIEW_SHELL_ARCHIVES 16u
/* RV-123 (RFC-0005 §9): .txt .log .nfo .md, offered both columns, off as they come. */
#define RUBRAVIEW_SHELL_TEXT     32u
/* RV-254 (owner 2026-11-08): .m3u8 .m3u .pls .rvlist, a file type of ours as they come. */
#define RUBRAVIEW_SHELL_PLAYLISTS 256u
/* RV-207 (D-252): menu items only, no extension list: any file at all, and folders. */
#define RUBRAVIEW_SHELL_ANY_FILE 64u
#define RUBRAVIEW_SHELL_FOLDERS  128u
/* D-277: the kinds that may become a file type of ours (double click), each when chosen. */
#define RUBRAVIEW_SHELL_FILE_TYPES (RUBRAVIEW_SHELL_ALL | RUBRAVIEW_SHELL_TEXT | RUBRAVIEW_SHELL_PLAYLISTS | RUBRAVIEW_SHELL_ARCHIVES)

/** The extensions of the kinds in `groups`, `;`-separated; empty for none. */
proven_u8str_view_t rubraview_shell_extensions_for(proven_arena_t *arena, uint32_t groups);

/** "pictures,comics,video,music" (any of them, any order) as a mask; 0 when a word is not one of them. */
uint32_t rubraview_shell_groups_parse(proven_u8str_view_t words);

/** Every extension the right-click menu knows: the file types and the archives. */
proven_u8str_view_t rubraview_shell_extensions_all(void);

/** The kind an extension belongs to ("jpg" or ".jpg"), 0 for one that is not ours. */
uint32_t rubraview_shell_kind_of(proven_u8str_view_t extension);

/**
 * D-255 (owner, 2026-11-02: "파일 형식은 철저하게 영어로"): the name Explorer shows for a type registered, always
 * English, never translated: the extension in capitals and its kind, as the Store package names the kinds ("JPG
 * Picture", "CBZ Comic book", "MP3 Music", "TXT Text"; "XYZ File" for one not ours). "jpg" or ".jpg". Written
 * NUL-ended when `cap` holds it; returns its length, 0 for an empty extension or one over 16 letters.
 */
size_t rubraview_shell_type_name(proven_u8str_view_t extension, char *out, size_t cap);

/**
 * D-258: does a file of this name run a program when Windows opens it ("setup.exe", "a.bat", "go.lnk", "x.ps1")?
 * The open-file screen hands any other file it cannot show to the program Windows opens it with; these it does not
 * run. By the last extension, any case.
 */
bool rubraview_shell_runs_program(proven_u8str_view_t name);

/* RV-304 (owner, 2026-11-19: "압축 파일 내부가 아니라면 exe, com, bat, ps? 등의 실행 파일들도 실행 ... 루브라뷰가 끝나도 같이
   종료되지 않고 영향을 안 주는 별개 프로세스로"; "msi, msix ... docx 같이 탐색기에 연결된 파일들은 연결 프로그램으로"): how a
   file on disk the viewer does not show is started. */
typedef enum rubraview_launch_kind {
    RUBRAVIEW_LAUNCH_SHELL = 0,    /* as Explorer's double click: the program the type is opened with (bat, msi, docx ...) */
    RUBRAVIEW_LAUNCH_PROCESS,      /* exe, com: a process of its own, out of any job Rubraview is in */
    RUBRAVIEW_LAUNCH_POWERSHELL,   /* ps1: run by PowerShell, as Explorer's "Run with PowerShell" (its default is Notepad) */
} rubraview_launch_kind_t;
rubraview_launch_kind_t rubraview_shell_launch_kind(proven_u8str_view_t name);

/**
 * D-86: a choice of extensions, written as words with commas between — an
 * extension ("jpg"), a kind ("pictures", "comics", "video", "music",
 * "archives") or "all" — as the `;`-separated list of the extensions it
 * names, in the order of the kinds. Empty when a word is none of these.
 */
proven_u8str_view_t rubraview_shell_selection_parse(proven_arena_t *arena, proven_u8str_view_t words);

/** Those of a `;`-separated list whose kind is in `kinds`. */
proven_u8str_view_t rubraview_shell_selection_of_kinds(proven_arena_t *arena, proven_u8str_view_t selection, uint32_t kinds);

/**
 * RV-403: several files to be removed at once. Where there is no Recycle Bin (a share) Windows asks before it deletes
 * for good; asked of each file by itself it asked as many times as there were files. This asks of all of those at once,
 * when they are two or more, through `purge` (rubraview_pal_fs_purge_many_asking); `has_bin` says which they are.
 * `how[i]`: RUBRAVIEW_REMOVE_RECYCLE, still to be recycled by the caller, one at a time; RUBRAVIEW_REMOVE_GONE, deleted
 * for good; RUBRAVIEW_REMOVE_LEFT, a no, or it could not go: not to be asked about again. Returns how many are gone.
 */
enum { RUBRAVIEW_REMOVE_RECYCLE = 0, RUBRAVIEW_REMOVE_GONE, RUBRAVIEW_REMOVE_LEFT };
size_t rubraview_remove_ask_once(const proven_u8str_view_t *paths, size_t n, uint8_t *how,
                                 bool (*has_bin)(proven_u8str_view_t path),
                                 size_t (*purge)(const proven_u8str_view_t *paths, size_t n, bool *done));

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_FILEMANAGE_H */
