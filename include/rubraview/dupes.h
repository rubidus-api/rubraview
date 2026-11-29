#ifndef RUBRAVIEW_DUPES_H
#define RUBRAVIEW_DUPES_H

#include "rubraview/core.h"
#include <stdatomic.h>

/*
 * RV-351 (R388; owner, 2026-11-29: "우선은 파일 크기별로 정렬하고 파일 크기가 같은 파일들에 대해 우선적으로 앞부분 뒷부분 4kb씩
 * 비교한 뒤, 그래도 같으면 전체 비교를 통해 동일 파일인지"): the same files among many. Files are read through
 * rubraview_dupes_fs_t, so the rules are tested with no disk. Whole contents decide, never a hash.
 */

#define RUBRAVIEW_DUPES_END 4096u

typedef struct rubraview_dupe_file {
    char    *path;                /* NUL-ended; the caller's */
    uint64_t size;
    int64_t  mtime;
    uint64_t volume, file_id;     /* its identity; 0, 0 not known */
    uint32_t group;               /* 1, 2, ...: the files alike; 0 none */
    bool     keep, gone;          /* the window's: ticked to stay; removed */
    bool     linked, unread;      /* another name of a file listed; could not be read whole */
} rubraview_dupe_file_t;

typedef struct rubraview_dupes_fs {
    void  *ctx;
    void *(*open)(void *ctx, const char *path, uint64_t *size);               /* NULL: cannot be read */
    bool  (*read)(void *ctx, void *file, uint64_t at, uint8_t *buf, size_t n);  /* all n bytes, or false */
    void  (*close)(void *ctx, void *file);
} rubraview_dupes_fs_t;

typedef struct rubraview_dupes_watch {   /* shared with the thread that shows it */
    _Atomic bool     stop;
    _Atomic uint64_t done, total;        /* files looked at, of those that share a size with another */
} rubraview_dupes_watch_t;

typedef enum { RUBRAVIEW_DUPES_DIFFER = 0, RUBRAVIEW_DUPES_SAME, RUBRAVIEW_DUPES_UNREAD_A, RUBRAVIEW_DUPES_UNREAD_B, RUBRAVIEW_DUPES_STOPPED } rubraview_dupes_cmp_t;

/** Two open files of `size` bytes each, whole, byte for byte. */
rubraview_dupes_cmp_t rubraview_dupes_compare(const rubraview_dupes_fs_t *fs, void *a, void *b, uint64_t size, const _Atomic bool *stop);

/**
 * Sorts `files` by size, gives each set of files alike a group number, and puts them in front: group by group (the
 * largest files first), in a group by path. Empty files are in no group. Returns the groups; 0 when stopped or out of
 * memory (`ok` false then).
 */
uint32_t rubraview_dupes_find(rubraview_dupe_file_t *files, size_t n, const rubraview_dupes_fs_t *fs, rubraview_dupes_watch_t *watch, bool *ok);

/** In every group only the newest (or the oldest) file not gone is ticked to stay; of equal times the first. */
void rubraview_dupes_keep(rubraview_dupe_file_t *files, size_t n, bool newest);

/** A tick turned over; false (nothing done) when it is the last tick of its group, or the file is in none or gone. */
bool rubraview_dupes_toggle(rubraview_dupe_file_t *files, size_t n, size_t index);

/** The files a Remove takes: in a group, not ticked, not gone. `bytes` what they hold. */
size_t rubraview_dupes_to_remove(const rubraview_dupe_file_t *files, size_t n, uint64_t *bytes);

/** A file that stays in `index`'s group, the first at or after `from`; SIZE_MAX when none. */
size_t rubraview_dupes_keeper(const rubraview_dupe_file_t *files, size_t n, size_t index, size_t from);

/** `path` as it is under `root` ("sub\\a.txt"); the whole path when it is not under it. */
proven_u8str_view_t rubraview_dupes_relative(proven_u8str_view_t root, proven_u8str_view_t path);

/** The list's line: "bbb.txt (=aaa.txt)\r\n", both as they are under `root`. 0 when it does not fit. */
size_t rubraview_dupes_line(proven_u8str_view_t root, proven_u8str_view_t removed, proven_u8str_view_t kept, char *out, size_t cap);

#endif
