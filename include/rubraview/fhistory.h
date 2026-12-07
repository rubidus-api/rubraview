#ifndef RUBRAVIEW_FHISTORY_H
#define RUBRAVIEW_FHISTORY_H

#include "rubraview/core.h"
#include <stdatomic.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * RV-376 (R411; owner, 2026-12-03: "파일 삭제한거 Ctrl+Z로 되돌리는 기능 ... 제대로 된 Undo/Redo List ... 되돌릴 수 없는
 * 일이 있을 경우에는 안내 메시지를 내고 Ctrl+Z를 일회 소모"): one history of what the viewer did to files, undone and
 * redone. An entry is one thing the user did (a batch); its steps are one file each. A cursor parts what is done from
 * what is undone; a new entry drops what was undone after it.
 *
 * Ctrl+Z always moves the cursor back one entry: the steps that can be undone are, and an entry none of whose steps
 * can be (a purge, a file gone since) is passed over with its reason — the press is used up, as the owner asked.
 * Redo goes forward over the steps that were undone; a passed-over entry it goes past, nothing of it having been undone.
 *
 * The calls that touch files are the caller's (`rubraview_fhist_fs_t`): the PAL in the app, a fake in the test.
 * Strings are this module's own heap blocks, never an arena's.
 */

typedef enum rubraview_fhist_op {
    RUBRAVIEW_FHIST_MOVE = 0,     /* from → to (a move, a rename, an extension fixed): back and forth */
    RUBRAVIEW_FHIST_COPY,         /* to made from from: undone to the Recycle Bin, redone from it */
    RUBRAVIEW_FHIST_MADE,         /* to made from nothing on disk (an extraction, a new archive): as a copy */
    RUBRAVIEW_FHIST_RECYCLE,      /* from to the Recycle Bin, there as `bin`: undone from the bin, redone to it */
    RUBRAVIEW_FHIST_PURGE,        /* from gone for good: never undone */
    RUBRAVIEW_FHIST_NEW_FOLDER,   /* to made empty: taken away while still empty, made again */
    RUBRAVIEW_FHIST_ARCHIVE,      /* from (an archive) written again, `to` the file it was before: the two swapped */
} rubraview_fhist_op_t;

/* What a file is, to know it is still the one a step left there. */
typedef struct rubraview_fhist_id {
    uint64_t volume, file;   /* file 0: none known (FAT, a share): size and time are compared instead */
    uint64_t size, mtime;
    bool folder;
    bool known;
} rubraview_fhist_id_t;

typedef enum rubraview_fhist_why {
    RUBRAVIEW_FHIST_WHY_NONE = 0,
    RUBRAVIEW_FHIST_WHY_PURGED,       /* deleted for good */
    RUBRAVIEW_FHIST_WHY_GONE,         /* not where the step left it */
    RUBRAVIEW_FHIST_WHY_CHANGED,      /* another file is there now */
    RUBRAVIEW_FHIST_WHY_NOT_IN_BIN,   /* the Recycle Bin no longer has it */
    RUBRAVIEW_FHIST_WHY_NOT_EMPTY,    /* a folder made has files now */
    RUBRAVIEW_FHIST_WHY_SNAPSHOT,     /* an archive's earlier file let go (the space kept for undo) */
    RUBRAVIEW_FHIST_WHY_FAILED,       /* Windows refused */
    RUBRAVIEW_FHIST_WHY_NO_BIN,       /* the Recycle Bin did not take it (deleted for good: no redo) */
} rubraview_fhist_why_t;

typedef enum rubraview_fhist_step_state {
    RUBRAVIEW_FHIST_STEP_DONE = 0,
    RUBRAVIEW_FHIST_STEP_UNDONE,
    RUBRAVIEW_FHIST_STEP_CANNOT,   /* stays as it is: not undone, nor redone */
} rubraview_fhist_step_state_t;

typedef struct rubraview_fhist_step {
    rubraview_fhist_op_t op;
    char *from, *to;           /* UTF-8, own blocks; NULL where the op has none */
    char *bin;                 /* the Recycle Bin's file of a recycle, or of a copy undone */
    rubraview_fhist_id_t id;   /* what is at `to` (a recycle: at `bin`) while the step is done */
    uint64_t bytes;            /* an archive's earlier file, kept: its size */
    rubraview_fhist_step_state_t state;
    rubraview_fhist_why_t why;
    bool sidecar;              /* RV-333: a picture's .xmp: never what is counted or said */
    bool renamed;              /* undone into "name (2)": `from` is that name now */
} rubraview_fhist_step_t;

typedef enum rubraview_fhist_state {
    RUBRAVIEW_FHIST_DONE = 0,
    RUBRAVIEW_FHIST_UNDONE,
    RUBRAVIEW_FHIST_PARTLY,     /* undone, some steps not */
    RUBRAVIEW_FHIST_PASSED,     /* undone, no step could be: passed over */
} rubraview_fhist_state_t;

typedef struct rubraview_fhist_entry {
    uint32_t serial;            /* the entry's own number, never used again */
    uint32_t batch;             /* the caller's batch: its later steps join this entry */
    double   when;              /* seconds, the caller's clock */
    size_t   playlist_index;    /* where the first file sat, for the screen after an undo */
    rubraview_fhist_step_t *steps;
    size_t   count, cap;
    rubraview_fhist_state_t state;
} rubraview_fhist_entry_t;

#define RUBRAVIEW_FHIST_MAX 1000

typedef struct rubraview_fhist {
    rubraview_fhist_entry_t *entries;   /* oldest first */
    size_t count, cap;
    size_t cursor;                      /* entries before it are done (or passed over), from it on undone */
    uint32_t next_serial;
    uint64_t kept_bytes;                /* the archives' earlier files kept */
} rubraview_fhist_t;

typedef struct rubraview_fhist_fs {
    void *ctx;
    bool (*move)(void *ctx, const char *from, const char *to);         /* a file or a folder, another drive too */
    bool (*exists)(void *ctx, const char *path);
    bool (*identity)(void *ctx, const char *path, rubraview_fhist_id_t *out);
    /* To the Recycle Bin: true with the bin's file in `bin` (empty when the bin did not take it: deleted for good). */
    bool (*recycle)(void *ctx, const char *path, char *bin, size_t cap);
    bool (*restore)(void *ctx, const char *bin, const char *to);       /* the bin's file back, its record gone */
    bool (*remove_dir)(void *ctx, const char *path);                   /* an empty folder */
    bool (*make_dir)(void *ctx, const char *path);
    bool (*remove)(void *ctx, const char *path);                       /* an archive's earlier file let go */
} rubraview_fhist_fs_t;

/* ---- recording ---- */

/** A step done, `batch` (not 0) joining the newest entry when that is the batch's and still done; else a new entry,
    which drops every undone entry after the cursor (their kept files removed through `fs`). Copies the strings.
    `when` and `playlist_index` are the entry's when it is new. False when out of memory (nothing recorded). */
bool rubraview_fhist_add(rubraview_fhist_t *h, const rubraview_fhist_fs_t *fs, uint32_t batch, double when, size_t playlist_index,
                         const rubraview_fhist_step_t *step);

/** R411.8, R411.11: the most Settings' "Kept for undo" takes, in megabytes (64 GB). */
#define RUBRAVIEW_FHIST_BUDGET_MAX_MB 65536ull

/** The bytes the archives' earlier files may take: `setting_mb` megabytes (clamped to the most), and never past a
    tenth of `free_bytes` when that is known. 0 keeps none. */
uint64_t rubraview_fhist_budget(uint64_t setting_mb, bool have_free, uint64_t free_bytes);

/** The kept archive files past `budget` bytes, oldest first, let go: their steps cannot be undone after that. */
void rubraview_fhist_trim(rubraview_fhist_t *h, const rubraview_fhist_fs_t *fs, uint64_t budget);

/** Everything forgotten; the kept archive files removed (the end of the program). */
void rubraview_fhist_clear(rubraview_fhist_t *h, const rubraview_fhist_fs_t *fs);

/* ---- RV-378 (R411.14): the kept files' record, for a viewer that crashed ----
   A viewer keeping any archive's earlier file writes `<settings folder>\jobs\<pid>-<started>.kept`: "pid=",
   "started=", then a "kept=<path>" line each. The next viewer removes the files of a record whose process is gone. */

/** How many archive files `h` keeps now (steps of an archive written again whose earlier file is still kept). */
size_t rubraview_fhist_kept_count(const rubraview_fhist_t *h);

/** The record's text into `out` (when it fits); its length (0 when `h` keeps none). */
size_t rubraview_fhist_kept_text(const rubraview_fhist_t *h, uint32_t pid, uint64_t started, char *out, size_t cap);

/** The record's process: false when the text has no pid. */
bool rubraview_fhist_kept_owner(proven_u8str_view_t text, uint32_t *pid, uint64_t *started);

/** The next "kept=" path from `*at` on (moved past it); false when there is none. */
bool rubraview_fhist_kept_next(proven_u8str_view_t text, size_t *at, proven_u8str_view_t *path);

/** Whether a path is one of ours to remove: it ends in ".rvold." and digits, with a name before. */
bool rubraview_fhist_kept_name_ok(proven_u8str_view_t path);

/* ---- undo and redo ---- */

typedef enum rubraview_fhist_result {
    RUBRAVIEW_FHIST_NOTHING = 0,   /* nothing to undo (redo) */
    RUBRAVIEW_FHIST_ALL,           /* every step that could be */
    RUBRAVIEW_FHIST_SOME,          /* some steps, not all: the press used up */
    RUBRAVIEW_FHIST_NONE,          /* not one: passed over, the press used up */
} rubraview_fhist_result_t;

typedef struct rubraview_fhist_report {
    const rubraview_fhist_entry_t *entry;   /* the entry gone over (valid until the history changes) */
    size_t done, failed;                    /* steps, sidecars not counted */
    size_t renamed;                         /* undone into "name (2)" */
    rubraview_fhist_why_t why;              /* the first failure's */
    const char *why_path;                   /* and its file */
    size_t why_step;                        /* RV-378: and its step in the entry (SIZE_MAX: none) */
} rubraview_fhist_report_t;

rubraview_fhist_result_t rubraview_fhist_undo(rubraview_fhist_t *h, const rubraview_fhist_fs_t *fs, rubraview_fhist_report_t *out);
rubraview_fhist_result_t rubraview_fhist_redo(rubraview_fhist_t *h, const rubraview_fhist_fs_t *fs, rubraview_fhist_report_t *out);

/* ---- RV-378 (R411.13): a large entry undone (redone) by a job process ----
   `rubraview_fhist_begin` moves the cursor as a press does, the files not yet touched; the job runs a copy of the entry
   (`rubraview_fhist_run`, the code a press runs); `rubraview_fhist_settle` takes what came of it back into the entry of
   that serial, when the history still has it. */

#define RUBRAVIEW_FHIST_JOB_STEPS 200

/** The entry the next undo (redo) goes over, or NULL. */
const rubraview_fhist_entry_t *rubraview_fhist_next(const rubraview_fhist_t *h, bool redo);

/** Whether an entry is one for a job: more than RUBRAVIEW_FHIST_JOB_STEPS steps and no archive among them. */
bool rubraview_fhist_for_job(const rubraview_fhist_entry_t *e);

/** The cursor moved past the next entry (its state UNDONE or DONE until settled); that entry, or NULL. */
rubraview_fhist_entry_t *rubraview_fhist_begin(rubraview_fhist_t *h, bool redo);

/** An entry's steps undone (redone) through `fs`, as a press does; `*at` (when given) the steps gone over so far. An
    archive step is refused (FAILED): those stay with the history. */
rubraview_fhist_result_t rubraview_fhist_run(rubraview_fhist_entry_t *e, bool redo, const rubraview_fhist_fs_t *fs,
                                             rubraview_fhist_report_t *out, _Atomic size_t *at);

/** The entry of `serial`, or NULL. */
rubraview_fhist_entry_t *rubraview_fhist_find(rubraview_fhist_t *h, uint32_t serial);

/** What a job did (`from`, a copy of the entry run) taken into the entry of `serial`: each step's state, why, paths,
    bin and identity, and the entry's state. False (nothing changed) when the history has it no more or its steps are
    not the same ops. */
bool rubraview_fhist_settle(rubraview_fhist_t *h, uint32_t serial, const rubraview_fhist_entry_t *from);

/** A step added to an entry as it is (state, why and all), its strings copied; false when out of memory. */
bool rubraview_fhist_entry_append(rubraview_fhist_entry_t *e, const rubraview_fhist_step_t *s);
/** An entry outside a history let go (it keeps no archive file). */
void rubraview_fhist_entry_free(rubraview_fhist_entry_t *e);

/** Whether two identities are the same file (R411.5): the file's number where both have one, else size and time. */
bool rubraview_fhist_same(const rubraview_fhist_id_t *a, const rubraview_fhist_id_t *b);

/** "name (2).ext" beside `path`, the first free one (D-311); false when none is free in 9999 or `cap` is short. */
bool rubraview_fhist_free_name(const rubraview_fhist_fs_t *fs, const char *path, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_FHISTORY_H */
