#ifndef RUBRAVIEW_PAGESOURCE_H
#define RUBRAVIEW_PAGESOURCE_H

#include "rubraview/core.h"
#include "rubraview/encoding.h"
#include "fulta/arc.h"
#include "rubraview/sort.h"
#include "rubraview/pal/pal_fs.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Where pages come from (RFC-0001 §3.1, §3.8.1). A folder of images and
 * a CBZ archive are the same thing to the reader — an ordered run of
 * pages — so they are the same thing to the viewer: one ordered list of
 * page names, and one call that produces a page's bytes.
 *
 * Archive pages never touch the disk. The bytes come out of the caller's
 * in-memory archive buffer (§3.8.1's zero-disk invariant), decoded into an
 * arena. Folder pages report a path instead, which the image PAL opens
 * directly.
 *
 * Every archive is read by FultaArc (vendor/fultaarc, `fulta/arc.h`; owner,
 * 2026-10-08, D-74): ZIP, 7z, RAR 2.0-7.0, ALZ and EGG, with their solid, split and
 * password-protected forms.
 */

typedef enum rubraview_page_source_kind {
    RUBRAVIEW_PAGE_SOURCE_FOLDER = 0,
    RUBRAVIEW_PAGE_SOURCE_ARCHIVE,     /* CBZ / ZIP */
    RUBRAVIEW_PAGE_SOURCE_ARCHIVE_7Z,  /* CB7 / 7z (§3.8.2) */
    RUBRAVIEW_PAGE_SOURCE_ARCHIVE_RAR, /* CBR / RAR (owner, 2026-09-30) */
    RUBRAVIEW_PAGE_SOURCE_ARCHIVE_ALZ, /* ALZ (D-85) */
    RUBRAVIEW_PAGE_SOURCE_ARCHIVE_EGG, /* EGG (D-85) */
} rubraview_page_source_kind_t;

typedef struct rubraview_page_ref {
    proven_u8str_view_t name;         /* the page's display name, already UTF-8 */
    proven_u8str_view_t path;         /* folder sources: the file to open. Empty for archive pages. */
    size_t  entry_index;  /* archive sources: the index within the archive */
    size_t  rank;         /* archive sources: its place by name, which the order chosen does not change (RV-399) */
} rubraview_page_ref_t;

typedef struct rubraview_page_source {
    rubraview_page_source_kind_t kind;
    rubraview_page_ref_t *pages;
    size_t page_count;

    /* Archive sources only. The archive borrows the caller's buffer and
       owns heap memory (FultaArc's index and decoder state, the volumes
       mapped for a set), which is why closing a source is not optional. */
    fulta_arc_t *arc;
    struct rubraview_page_source_io *io;
    proven_u8str_view_t archive_path;
    bool     direct;      /* no entry of it leans on another (nothing solid): any page is read at the same cost (RV-398) */

    /* The ComicInfo.xml found in the archive, if any (§3.8.5). */
    bool     has_comicinfo;
    proven_u8str_view_t  comicinfo_xml;

    /* An archive that wants a password (owner, 2026-10-01): its headers or
       its pages are encrypted and none was given (`needs_password`), or the
       one given is wrong (`password_wrong` too). It then has no pages. */
    bool     needs_password;
    bool     password_wrong;
} rubraview_page_source_t;

/**
 * Build a source from an already-listed directory: image files only, in
 * the requested order. This is what M2's sibling indexing produced,
 * expressed as a page source.
 */
rubraview_page_source_t rubraview_page_source_from_listing(proven_arena_t *arena,
                                                            const rubraview_fs_listing_t *listing,
                                                            proven_u8str_view_t extension_filter,
                                                            rubraview_sort_mode_t mode,
                                                            bool ascending);

/**
 * R447: the page a book opened again starts on: the one of the archive's entry `entry` (SIZE_MAX: not asked), else the
 * one named `name` (empty: not asked), else page `page`, or the last when there are fewer. 0 for a source with none.
 */
size_t rubraview_page_source_land(const rubraview_page_source_t *source, size_t entry, proven_u8str_view_t name, size_t page);

/**
 * R445: a folder's or a list's pages changed in place, after files were deleted, renamed, moved or brought back: the
 * disk is not asked. `rubraview_page_source_at` is the page of that very path, -1 none.
 * `..._place`: where a file of that path goes in an order by name; SIZE_MAX when the order is by something else.
 * `..._drop`: the pages of those paths taken out, how many said; `*page` (a page before) becomes the same page, or when
 * that one went the one after it, or the last.
 * `..._put`: a page for `path` before page `at` (past the end: the last); the text is the caller's to keep.
 */
int32_t rubraview_page_source_at(const rubraview_page_source_t *source, proven_u8str_view_t path);
/** RV-399: what an archive's pages are put in order by (Settings > Files > Sort archives by, in that order). */
typedef enum rubraview_archive_sort {
    RUBRAVIEW_ARCHIVE_SORT_NAME = 0,      /* folder by folder, natural: the book's own order */
    RUBRAVIEW_ARCHIVE_SORT_EXTENSION,
    RUBRAVIEW_ARCHIVE_SORT_SIZE,          /* unpacked */
    RUBRAVIEW_ARCHIVE_SORT_MODIFIED,
    RUBRAVIEW_ARCHIVE_SORT_COUNT
} rubraview_archive_sort_t;
/** An open archive's pages put in that order, in place; those alike stay in the order of their names either way.
 *  False when it is no archive. Nothing may be reading it. */
bool rubraview_page_source_sort(rubraview_page_source_t *source, rubraview_archive_sort_t by, bool descending);
/** The page whose place by name is `rank`; `rank` itself in a folder or past the end. */
size_t rubraview_page_source_at_rank(const rubraview_page_source_t *source, size_t rank);

size_t rubraview_page_source_place(const rubraview_page_source_t *source, proven_u8str_view_t path, rubraview_sort_mode_t mode, bool ascending);
size_t rubraview_page_source_drop(rubraview_page_source_t *source, const proven_u8str_view_t *paths, size_t count, size_t *page);
bool rubraview_page_source_put(proven_arena_t *arena, rubraview_page_source_t *source, proven_u8str_view_t path, size_t at);

/**
 * Build a source from a CBZ held in memory. Entries that are not images
 * are skipped, `ComicInfo.xml` is picked out for the caller, and the
 * remaining pages are ordered naturally — the numbering inside a comic
 * archive is exactly the case §3.2.3's natural sort exists for.
 *
 * `override_choice` selects how legacy filenames are read (§3.8.3); the
 * transcoding itself happens through the filesystem PAL, so a name that
 * cannot be transcoded keeps its raw bytes rather than vanishing.
 *
 * A CB7 is recognised by its own signature rather than by its extension
 * and read through the 7z path instead (§3.8.2). `max_block_bytes` is
 * the §10.2 guard that only a 7z needs: its solid block, not its file,
 * is what gets allocated. A ZIP ignores it.
 */
rubraview_page_source_t rubraview_page_source_from_archive(proven_arena_t *arena,
                                                            proven_mem_view_t data_view,
                                                            proven_u8str_view_t archive_path,
                                                            proven_u8str_view_t extension_filter,
                                                            rubraview_codepage_t override_choice,
                                                            uint32_t max_entry_bytes,
                                                            uint64_t max_block_bytes);

/**
 * The same, with a password for an encrypted archive (UTF-8; empty for none).
 * A split archive is read with its other volumes, found beside
 * `archive_path` by the names its format gives them and mapped by the
 * source. A RAR opened by a later volume's name (`x.part2.rar`, `x.r00`)
 * is opened from the set's first volume.
 */
rubraview_page_source_t rubraview_page_source_from_archive_password(proven_arena_t *arena,
                                                                     proven_mem_view_t data_view,
                                                                     proven_u8str_view_t archive_path,
                                                                     proven_u8str_view_t extension_filter,
                                                                     rubraview_codepage_t override_choice,
                                                                     uint32_t max_entry_bytes,
                                                                     uint64_t max_block_bytes,
                                                                     proven_u8str_view_t password);

/**
 * R446: a source built in one memory (a reading thread's) made to live in `arena`: its pages, their names, its path and
 * its ComicInfo copied there. The archive itself, open, goes on as it is. False when there is no room (nothing changed).
 */
bool rubraview_page_source_keep(proven_arena_t *arena, rubraview_page_source_t *source);

/** The first volume's path of a set opened by a later one (malloc'd, rubraview_free); NULL when `path` is not one. */
char *rubraview_page_source_first_of_set(proven_u8str_view_t path);

/** A RAR volume after the first of its set (`x.part2.rar`, `x.r00`): it opens as its set, so lists skip it. */
bool rubraview_page_source_is_later_volume(proven_u8str_view_t name);

/**
 * Release what an archive source holds. A CBZ holds nothing but arena
 * memory and this does nothing; a CB7 holds the SDK's index and its
 * decoded solid block on the heap, and this is what gives them back.
 * Always call it when the reader leaves an archive.
 */
void rubraview_page_source_close(rubraview_page_source_t *source);

/**
 * Produce a page's bytes. For an archive page this inflates the entry
 * into `arena` (or returns a zero-copy view when it is stored); for a
 * folder page it returns an empty slice and the caller opens
 * `pages[index].path` through the image PAL instead.
 */
typedef struct rubraview_page_bytes {
    proven_u8str_view_t data;      /* empty for a folder page, or on failure */
    bool    from_disk; /* true when the caller should open the path itself */
    bool    ok;
} rubraview_page_bytes_t;

rubraview_page_bytes_t rubraview_page_source_read(proven_arena_t *arena,
                                                   rubraview_page_source_t *source,
                                                   size_t index,
                                                   uint32_t max_entry_bytes);

/**
 * Which page is the file the reader named, or -1.
 *
 * This cannot be a byte comparison of whole paths, and assuming it
 * could is what made `rubraview.exe test.jpg` open a *different*
 * picture: the command line says `test.jpg`, the directory listing says
 * `D:\Downloads\test.jpg`, and on Windows the same file
 * is also `TEST.JPG` and may be written with either slash. None of
 * those are equal as bytes, the search found nothing, and the viewer
 * fell back to the first page in the folder.
 *
 * So the comparison is on the file's own name, with the two separators
 * treated alike and letters compared without case — which is what
 * Windows itself considers the same file.
 */
/**
 * An archive page's size once read, from the archive's index — nothing is
 * decompressed. 0 for a folder page or an index out of range.
 */
uint64_t rubraview_page_source_entry_size(const rubraview_page_source_t *source, size_t index);

/* What the archive's own index says, for the information window (nothing
   is decoded). The entry behind a page (NULL for a folder page); the
   format's name ("ZIP", "7z", "RAR"); whether a far page decodes the ones
   before it; whether anything in it is encrypted; how many volumes have
   been read, and their size together (0 and 0 when it is one file). */
const fulta_arc_entry_t *rubraview_page_source_entry(const rubraview_page_source_t *source, size_t index);
proven_u8str_view_t rubraview_page_source_format_name(const rubraview_page_source_t *source);
bool rubraview_page_source_is_solid(const rubraview_page_source_t *source);
bool rubraview_page_source_is_encrypted(const rubraview_page_source_t *source);
size_t rubraview_page_source_volumes(const rubraview_page_source_t *source, uint64_t *out_bytes);

/* D-88, for the edit of an archive (arcedit.h): the set's first volume as
   it was opened (the archive's own path for one file); an entry's name as
   the viewer reads it, which for names stored in a code page is not
   always FultaArc's reading; the reader's code page as FultaArc's. */
proven_u8str_view_t rubraview_page_source_first_volume(const rubraview_page_source_t *source);
proven_u8str_view_t rubraview_page_source_entry_name(proven_arena_t *arena, const fulta_arc_entry_t *entry,
                                         fulta_arc_format_t format, rubraview_codepage_t override_choice);
fulta_arc_codepage_t rubraview_page_source_fulta_codepage(rubraview_codepage_t choice);
/* RV-239: FultaArc's code page for a Windows code page number (949 -> CP_949 ...), AUTO when it has none; and the
   one for this machine, every archive's `auto_codepage`: names stored without saying they are Unicode are read in
   the machine's code page, as Windows' own ZIP folders and the archivers read them, not in CP437. */
fulta_arc_codepage_t rubraview_fulta_codepage_of(uint32_t windows_codepage);
fulta_arc_codepage_t rubraview_fulta_auto_codepage(void);

/**
 * How large an arena rubraview_page_source_read needs for this page (RV-085:
 * the tile thread's copy is read into one of just that size, not into the
 * app's arena). 0 when rubraview_page_source_entry_size is.
 */
size_t rubraview_page_source_read_budget(const rubraview_page_source_t *source, size_t index);

/* Owner, 2026-09-29: a page far inside a solid block is read off the main
   thread. Its cost in bytes to decode first (0 for a folder page or one
   compressed on its own; an estimate from the index for a 7z), and the
   read's cancel and progress. Cancel may be called from another thread
   while a read runs; progress counts the bytes decoded so far. */
uint64_t rubraview_page_source_read_cost(const rubraview_page_source_t *source, size_t index);
void rubraview_page_source_cancel(rubraview_page_source_t *source, bool cancel);
void rubraview_page_source_progress(const rubraview_page_source_t *source, uint64_t *out_done, uint64_t *out_total);

int32_t rubraview_page_source_find(const rubraview_page_source_t *source, proven_u8str_view_t path);

/**
 * §3.8.1 point 4: the next or previous archive in the same directory,
 * so reaching the last page of `Vol 01.cbz` continues into `Vol 02.cbz`.
 * Returns an empty slice when there is none in that direction.
 */
proven_u8str_view_t rubraview_page_source_sibling_archive(proven_arena_t *arena,
                                              const rubraview_fs_listing_t *listing,
                                              proven_u8str_view_t current_archive_path,
                                              bool forward);

/**
 * Past a folder's last file or before its first (owner, 2026-10-14): the
 * folders beside `current_dir` in its parent's `listing`, in natural order,
 * from the one after it (`forward`) or before it, outward — the caller
 * opens the first that holds something to show. At most `max` written to
 * `out`; how many. None when `current_dir` is not among them.
 */
size_t rubraview_page_source_sibling_folders(proven_arena_t *arena, const rubraview_fs_listing_t *listing,
                                             proven_u8str_view_t current_dir, bool forward, proven_u8str_view_t *out, size_t max);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_PAGESOURCE_H */
