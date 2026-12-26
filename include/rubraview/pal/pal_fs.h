#ifndef RUBRAVIEW_PAL_FS_H
#define RUBRAVIEW_PAL_FS_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "rubraview/core.h"
#include <stdatomic.h>
#include "rubraview/fhistory.h"
#include "rubraview/sort.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Filesystem enumeration PAL (RFC-0001 §8.2, §3.1 "File & Directory
 * Traversal"). Windows uses FindFirstFileW/FindNextFileW with UTF-16 to
 * UTF-8 conversion at the OS boundary; the host build uses POSIX
 * opendir/readdir/stat. Every path and name returned honours the
 * null-terminated allocation invariant (§7.2.3): allocated as len + 1
 * bytes with ptr[len] == '\0', so it can be handed straight to an OS
 * call without copying.
 */

typedef struct rubraview_fs_entry {
    proven_u8str_view_t  name;         /* basename, e.g. "page_042.webp" */
    proven_u8str_view_t  path;         /* full path, e.g. "D:/Manga/Ch01/page_042.webp" */
    uint64_t size_bytes;
    int64_t  mtime;        /* modification time, seconds since the Unix epoch */
    int64_t  ctime;        /* creation time on Windows; status-change time on POSIX (the closest available) */
    bool     is_directory;
    bool     is_offline;   /* RV-393: cloud/offline placeholder; background scans must not recall it */
} rubraview_fs_entry_t;

typedef struct rubraview_fs_listing {
    rubraview_fs_entry_t *entries;
    size_t count;
    bool unreadable;   /* RV-414 (G-29): list_dir could not open the folder, or the disk stopped answering part way */
    bool no_room;      /*   some of it did not fit in the arena: with a larger one it would be there */
} rubraview_fs_listing_t;

/**
 * List a directory's immediate children (excluding "." and ".."), in
 * whatever order the OS reports them — the caller orders them itself
 * (rubraview_fs_index_siblings, or rubraview_sort_items directly).
 * Returns an empty listing if the directory cannot be opened.
 */
rubraview_fs_listing_t rubraview_pal_fs_list_dir(proven_arena_t *arena, proven_u8str_view_t dir_path);

/**
 * RV-392 (R437): rubraview_pal_fs_list_dir for a reading off the UI thread. Once `*stop` is non-zero it ends with
 * what it has listed; each entry listed adds one to `*found`, for the reader to watch. Either may be NULL.
 */
rubraview_fs_listing_t rubraview_pal_fs_list_dir_watched(proven_arena_t *arena, proven_u8str_view_t dir_path,
                                                         atomic_int *stop, atomic_int *found);

/**
 * RV-393: list only immediate non-directory children whose name begins with
 * `stem_prefix` (case-insensitive ASCII match on Windows wildcard). Used for
 * fast subtitle discovery without enumerating an entire directory.
 */
rubraview_fs_listing_t rubraview_pal_fs_list_prefix(proven_arena_t *arena, proven_u8str_view_t dir_path,
                                                    proven_u8str_view_t stem_prefix);

/**
 * The PC page's entries (owner, 2026-09-28): the usual folders (home,
 * Desktop, Documents, Downloads, Pictures, Videos, Music) that exist,
 * then every drive (Windows) or the root "/" (POSIX), all as folders and
 * in that order. Nothing here reads a drive's contents, so an empty card
 * reader or a lost network drive does not hold the call up.
 */
rubraview_fs_listing_t rubraview_pal_fs_list_places(proven_arena_t *arena);

/**
 * R343: The real folder where the user's Desktop files live (FOLDERID_Desktop
 * on Windows, $HOME/Desktop on POSIX), used as the write target when the open-file
 * screen shows the merged special Desktop view (`RUBRAVIEW_PICKER_DESKTOP`).
 * Empty when unavailable. NUL-terminated, in `arena`.
 */
proven_u8str_view_t rubraview_pal_fs_desktop_dir(proven_arena_t *arena);

/** RV-408: the user's Downloads folder, likewise. */
proven_u8str_view_t rubraview_pal_fs_downloads_dir(proven_arena_t *arena);

/**
 * R343: The merged special Desktop view (`RUBRAVIEW_PICKER_DESKTOP`), combining
 * filesystem items shown on Windows' Shell Desktop (User Desktop, Public Desktop,
 * and other filesystem folders visible on the Desktop) while omitting `desktop.ini`
 * and virtual non-filesystem CLSIDs. Each entry keeps its real path on disk.
 */
rubraview_fs_listing_t rubraview_pal_fs_list_desktop(proven_arena_t *arena);

/** True for "desktop.ini" in any ASCII letter case. */
bool rubraview_fs_is_desktop_ini(proven_u8str_view_t name);

/**
 * Merge two listings in `arena`, deduplicating entries with identical normalized
 * paths (`rubraview_path_same`) and optionally omitting `desktop.ini` files.
 */
rubraview_fs_listing_t rubraview_fs_merge_listings(proven_arena_t *arena,
                                                   const rubraview_fs_listing_t *a,
                                                   const rubraview_fs_listing_t *b,
                                                   bool skip_desktop_ini);

/**
 * The full path of a folder or file that exists ("." becomes the folder
 * the viewer runs in), so the picker can climb above it. What cannot be
 * resolved is given back as it was. NUL-terminated, in `arena`.
 */
proven_u8str_view_t rubraview_pal_fs_absolute(proven_arena_t *arena, proven_u8str_view_t path);
/* RV-392 (R437.6): the full path by its letters alone (Windows' GetFullPathName), nothing asked of the disk or the
   network ("C:" is the drive's root): for a folder about to be read on a thread, where asking a host that is not there
   or a sleeping disk would hold the window. */
proven_u8str_view_t rubraview_pal_fs_full_path(proven_arena_t *arena, proven_u8str_view_t path);

/**
 * `path` with Windows' %VARIABLES% put in (%LOCALAPPDATA%\ffmpeg), for a
 * folder typed into the settings. What cannot be expanded is given back as
 * it was. NUL-terminated, in `arena`.
 */
proven_u8str_view_t rubraview_pal_fs_expand_env(proven_arena_t *arena, proven_u8str_view_t path);

/**
 * A file mapped read-only (owner, 2026-09-28: comics of several GB). The
 * archive readers take bytes and a size, so a mapping serves them with no
 * copy and no limit but the address space; pages are read from disk as
 * they are touched. The file is opened with full sharing and its handle
 * closed at once.
 */
typedef struct rubraview_fs_mapping {
    const uint8_t *data;
    uint64_t       size;
    void          *os;     /* the platform's handle, NULL when unmapped */
} rubraview_fs_mapping_t;

bool rubraview_pal_fs_map(proven_u8str_view_t path, rubraview_fs_mapping_t *out);
void rubraview_pal_fs_unmap(rubraview_fs_mapping_t *mapping);

/*
 * The file behind a mapping went away while mapped (a network drive, a
 * card pulled out): its reads now give zeros instead of taking the
 * viewer down, and this says so (2026-09-29).
 */
bool rubraview_pal_fs_mapping_lost(const rubraview_fs_mapping_t *mapping);

/** Metadata for a single path. Returns false if it does not exist or cannot be read. */
bool rubraview_pal_fs_stat(proven_arena_t *arena, proven_u8str_view_t path, rubraview_fs_entry_t *out_entry);

/** RV-129: give a file the modified time `mtime` (seconds since the Unix epoch); false when it cannot. */
bool rubraview_pal_fs_set_mtime(proven_u8str_view_t path, int64_t mtime);

/**
 * D-319: `local_as_utc` holds a wall-clock time of this machine's zone counted as if it were UTC (an archive's DOS
 * time: ZIP without a UTC field, ALZ, RAR 4, EGG, LHA); the same moment in seconds since the Unix epoch, UTC, as
 * Windows reads a DOS time. The zone's own rule decides an hour that a change of summer time makes twice or never.
 * `local_as_utc` itself when it cannot be converted.
 */
int64_t rubraview_pal_local_civil_to_utc(int64_t local_as_utc);

bool rubraview_pal_fs_exists(proven_u8str_view_t path);

/**
 * Read an entire file into the arena, NUL-terminated per §7.2.3 so the
 * result can be handed straight to a text parser. Returns an empty slice
 * if the file cannot be read or exceeds `max_bytes` (a bound, since this
 * reads caller-supplied paths such as keymap.ini and settings.ini).
 */
proven_u8str_view_t rubraview_pal_fs_read_file(proven_arena_t *arena, proven_u8str_view_t path, size_t max_bytes);

/**
 * §3.8.3 step 3: transcode bytes from a legacy code page into UTF-8.
 * `codepage_id` is a Windows code page number, or 0 for the host's
 * active one; rubraview/encoding.h decides which applies. Returns an
 * empty slice when the platform cannot transcode (the host build has no
 * code-page tables), so the caller keeps the raw bytes rather than
 * showing nothing.
 */
proven_u8str_view_t rubraview_pal_transcode_codepage(proven_arena_t *arena, proven_u8str_view_t bytes, uint32_t codepage_id);

/** RV-239: the host's active code page number (949 on a Korean Windows), 0 where there is none (the host build). */
uint32_t rubraview_pal_host_codepage(void);

/**
 * RFC-0005 §2: a text file's bytes in a Windows code page, as UTF-8,
 * malloc'd and NUL-terminated (a character that does not decode becomes
 * U+FFFD). NULL when the code page is not on this machine or out of memory.
 */
char *rubraview_pal_text_decode(proven_mem_view_t bytes_view, uint32_t codepage, size_t *out_len);

/**
 * The other way: UTF-8 text into a legacy code page's bytes (0 = the host's
 * active one). For a password an archive keeps in its maker's code page —
 * ALZip encrypts with the CP949 bytes of a Korean password, and the
 * password box gives UTF-8. Empty when the platform cannot transcode, or a
 * character has no exact place in that code page (no best-fit guesses).
 */
proven_u8str_view_t rubraview_pal_encode_codepage(proven_arena_t *arena, proven_u8str_view_t utf8, uint32_t codepage_id);

/**
 * Write a whole file, replacing it. Used for the small state files
 * §3.17 keeps (history.ini, settings.ini); returns false if the file
 * cannot be written, which in portable mode on read-only media is a
 * normal outcome rather than an error worth interrupting the reader.
 */
bool rubraview_pal_fs_write_file(proven_u8str_view_t path, proven_u8str_view_t contents);

/**
 * D-99: the same, for a file several viewers may read and write at once.
 * The contents go to a file of this process's own beside it, which then
 * takes its place in one step — a reader sees the old file or the new
 * one, never half of one. Falls back to writing in place where the
 * exchange is refused.
 */
bool rubraview_pal_fs_write_file_atomic(proven_u8str_view_t path, proven_u8str_view_t contents);

/**
 * A file written a piece at a time (RV-115: a film of several gigabytes
 * written again). `open` makes a new file and fails when one of that
 * name is there already — it never writes over anything; `close` says
 * whether every piece was written; `abort` closes and removes the file.
 */
typedef struct rubraview_fs_writer { void *os; bool failed; uint64_t written; } rubraview_fs_writer_t;
bool rubraview_pal_fs_writer_open(rubraview_fs_writer_t *writer, proven_u8str_view_t path);
bool rubraview_pal_fs_writer_write(rubraview_fs_writer_t *writer, proven_mem_view_t bytes_view);
bool rubraview_pal_fs_writer_close(rubraview_fs_writer_t *writer);
void rubraview_pal_fs_writer_abort(rubraview_fs_writer_t *writer, proven_u8str_view_t path);

/**
 * D-99: one viewer at a time reads a state file, puts its changes in and
 * writes it back. `lock` waits up to `wait_ms` for the others; false when
 * they did not let go in time (the caller then writes anyway, or not at
 * all). `unlock` is called from the thread that locked.
 */
bool rubraview_pal_config_lock(uint32_t wait_ms);
void rubraview_pal_config_unlock(void);

/**
 * §3.1: "Automatically indexes sibling media files when an image is
 * opened." Filters a listing to files matching `extension_filter` (a
 * ';'-separated glob list from rubraview/glob.h; empty matches every
 * file), orders them by `mode`/`ascending`, and reports where
 * `current_file_path` landed in that order.
 *
 * This is portable logic built on top of the PAL rather than part of any
 * backend — it lives in src/pal/pal_fs_common.c and is compiled into
 * both the host and the Windows build.
 */
typedef struct rubraview_sibling_index {
    proven_u8str_view_t *paths;  /* full paths, filtered and ordered */
    size_t   count;
    size_t   current; /* index of current_file_path within `paths`; 0 when not found */
    bool     found;   /* whether current_file_path was present after filtering */
} rubraview_sibling_index_t;

rubraview_sibling_index_t rubraview_fs_index_siblings(proven_arena_t *arena,
                                                      const rubraview_fs_listing_t *listing,
                                                      proven_u8str_view_t current_file_path,
                                                      proven_u8str_view_t extension_filter,
                                                      rubraview_sort_mode_t mode,
                                                      bool ascending);

/* ---- file management (§3.18), RV-070 / RV-071 ---- */

/**
 * Send a file to the recycle bin (§3.18.1). Undoable by the OS, which is
 * the whole reason to prefer it to a delete.
 */
bool rubraview_pal_fs_recycle(proven_u8str_view_t path);

/**
 * RV-329 (owner 2026-11-28: "Windows의 영구 삭제 질문 앞에 뜨게 해 주세요"): the window Windows' own questions about a
 * recycle (a delete for good where there is no bin) belong to, so they come up in front of it; used on its thread.
 */
void rubraview_pal_fs_set_owner(void *native_window);

/** RV-329: whether the last rubraview_pal_fs_recycle that succeeded deleted for good, Windows having asked and been
    told yes (a network or removable drive has no Recycle Bin). */
bool rubraview_pal_fs_recycle_was_delete(void);

/** Delete a file outright (§3.18.1's Shift+Delete). Not undoable. */
bool rubraview_pal_fs_delete(proven_u8str_view_t path);

/**
 * RV-376 (R411.7, T643): the Recycle Bin read through its own files. Each drive's bin keeps, for each user, a record
 * `$I<id>` (the original path, the time) beside the file itself `$R<id>`. Measured on the VM: a file, a folder and the
 * same name recycled twice come back whole when `$R` is moved to the original path and `$I` removed; the shell's
 * enumeration found folders but not files by their shown names.
 *
 * rubraview_pal_fs_recycled_where: the bin's file of the last rubraview_pal_fs_recycle that succeeded (the name the
 * shell was given: a staged one for a path the shell cannot take, RV-329); false when it was deleted for good or is
 * not found. rubraview_pal_fs_bin_find: the newest record of `original` made at or after `since` (FILETIME units,
 * 0: any). rubraview_pal_fs_bin_restore: the bin's file to `to`, its record removed.
 */
bool rubraview_pal_fs_recycled_where(char *bin, size_t cap);

/** RV-379: `n` files or folders to the Recycle Bin, as many at one shell call as fit (on a drive with a bin, plain
    paths); the rest one by one. `done[i]` says which went; returns how many. Where there is no bin nothing is deleted
    for good: those are left (`done` false). */
size_t rubraview_pal_fs_recycle_many(const char *const *paths, size_t n, bool *done);

/** Several files where there is no Recycle Bin (a share, owner 2026-12-17: Windows asked of each one): one shell call,
    so Windows asks once ("permanently delete these N items?") and deletes them for good on a yes. Plain paths only;
    one too long or odd goes alone, asked of by itself. `done[i]` says which are gone; returns how many. */
size_t rubraview_pal_fs_purge_many_asking(const proven_u8str_view_t *paths, size_t n, bool *done);

/** RV-380: whether `path`'s drive has a Recycle Bin (a fixed drive; not a share or a removable one). */
bool rubraview_pal_fs_has_bin(proven_u8str_view_t path);
bool rubraview_pal_fs_bin_find(proven_u8str_view_t original, uint64_t since, char *bin, size_t cap);
bool rubraview_pal_fs_bin_restore(proven_u8str_view_t bin, proven_u8str_view_t to);

/** The file a copy or a move replaced at `target` (core fileop swaps it out as `.rubraview-tmp-<n>-<name>.old` beside
    it and recycles that): the newest such record of `target`'s folder and name since `since`. */
bool rubraview_pal_fs_bin_find_replaced(proven_u8str_view_t target, uint64_t since, char *bin, size_t cap);

/** RV-379: between on and off, a drive's bin records are read once and the finds above look them up in memory (a job's
    many results taken in at once); off lets them go. */
void rubraview_pal_fs_bin_batch(bool on);

/** The time now in the units rubraview_pal_fs_bin_find takes. */
uint64_t rubraview_pal_fs_bin_now(void);

/** RV-376 (R411.5): what a file is (its volume and number, size and time); false when it is not there. A drive whose
    numbers may not stay (FAT, exFAT, a share) gives no number: size and time are compared instead. */
bool rubraview_pal_fs_identity(proven_u8str_view_t path, rubraview_fhist_id_t *out);

/** Move or rename a file. Used by both §3.18.2 and §3.18.3. */
bool rubraview_pal_fs_move(proven_u8str_view_t from, proven_u8str_view_t to);
/** Only the name changed, never the bytes copied: false on another volume, and when `to` is there (RV-415). */
bool rubraview_pal_fs_move_name(proven_u8str_view_t from, proven_u8str_view_t to);

/**
 * D-88: `from` takes `to`'s name, in one step, whether or not `to`
 * exists — how an archive written again takes the old one's place.
 */
bool rubraview_pal_fs_replace(proven_u8str_view_t from, proven_u8str_view_t to);

/**
 * RV-292: `replacement` takes `target`'s name and `target` is kept as `backup`, in one call (ReplaceFileW), so the
 * name is never without a file; with no `target` there, a plain rename. Both on one volume. `backup` must not
 * already exist (returns false rather than deleting an existing backup).
 */
bool rubraview_pal_fs_replace_keeping(proven_u8str_view_t target, proven_u8str_view_t replacement, proven_u8str_view_t backup);

/** The bytes free for this user on the volume holding `dir`. */
bool rubraview_pal_fs_free_bytes(proven_u8str_view_t dir, uint64_t *out_bytes);

/** Copy a file (§3.18.3's copy mode). Fails rather than overwriting. */
bool rubraview_pal_fs_copy(proven_u8str_view_t from, proven_u8str_view_t to);
/** 1.22.0: a folder and all in it copied to `to` (made); false when any of it could not be. */
bool rubraview_pal_fs_copy_tree(proven_u8str_view_t from, proven_u8str_view_t to);

/** 1.23.0: a folder and all in it gone for good (an undone folder copy); false when any of it stays. */
bool rubraview_pal_fs_delete_tree(proven_u8str_view_t path);

/** Create a directory, and any missing parent of it. */
bool rubraview_pal_fs_make_dirs(proven_u8str_view_t path);

#ifdef _WIN32
#include <wchar.h>
/* RV-328 (R377, D-414): a UTF-8 path as kernel32's file calls take it, in Windows' literal "\\?\" form when it needs
   it (rubraview_path_win_wants_literal): past 247 bytes, a name ending in a dot or a space, a device's name. */
bool rubraview_pal_path_wide(proven_u8str_view_t path, wchar_t *out, size_t cap);
#endif

/** RV-258 (D-310): the file system as rubraview_fileop needs it — identity by volume serial and file id, a copy that
    never overwrites (CopyFileExW), a rename never over a name, a swap that recycles what it replaced (ReplaceFileW),
    bytes compared, a file flushed to the disk. One for the program; its calls are safe from any one thread.
    RV-269: a copy of it whose `ctx` is an `_Atomic uint64_t *` has the copy store there the bytes of the file in
    hand copied so far, and 0 when that file ends (NULL, as given: nothing kept). */
struct rubraview_fileop_fs;
const struct rubraview_fileop_fs *rubraview_pal_fileop_fs(void);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_PAL_FS_H */
