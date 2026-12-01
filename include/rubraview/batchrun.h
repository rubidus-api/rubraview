#ifndef RUBRAVIEW_BATCHRUN_H
#define RUBRAVIEW_BATCHRUN_H

#include "rubraview/core.h"
#include "rubraview/batch.h"
#include "rubraview/export.h"
#include "rubraview/shellreq.h"
#include "rubraview/sort.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The batch execution engine and its command line (RFC-0001 §3.11),
 * RV-017.
 *
 * Two things live here that have no window in them, and so are checked
 * by the host suite rather than by running the program on a directory:
 *
 *  1. Turning `--batch --resize=50% --format=webp <dir>` into the job
 *     model RV-033 already defines. A mistyped flag has to be refused
 *     with a reason, not ignored — a batch run that silently skips an
 *     action would ruin a directory quietly.
 *  2. Running that job over a list of files with a bounded memory
 *     footprint: one arena per worker, reset between files (§3.11's
 *     execution engine), and the actual pixel work handed to a callback
 *     so the engine can be exercised without a decoder.
 */

/* ---- the command line ---- */

typedef enum rubraview_cli_err {
    RUBRAVIEW_CLI_OK = 0,
    RUBRAVIEW_CLI_ERR_UNKNOWN_FLAG,
    RUBRAVIEW_CLI_ERR_BAD_VALUE,
    RUBRAVIEW_CLI_ERR_NO_INPUT,
    RUBRAVIEW_CLI_ERR_TOO_MANY_ACTIONS,
} rubraview_cli_err_t;

#define RUBRAVIEW_BATCH_MAX_ACTIONS 16

typedef struct rubraview_cli_result {
    rubraview_cli_err_t err;
    proven_u8str_view_t             offending;  /* the argument that failed, for the message */

    bool                batch_mode; /* --batch was given */
    bool                register_shell;    /* §3.19.3 --register-shell */
    bool                unregister_shell;  /* §3.19.3 --unregister-shell */
    bool                register_thumbs;   /* RV-339 --register-thumbs=cbz,qoi (or none): Explorer's thumbnails */
    char                thumb_types[40];   /* its extensions, `;` between; empty: none */
    bool                wipe_shell;        /* D-110 --wipe-shell: every Rubraview entry of Explorer's menu, an older version's too */
    bool                shell_all_users;   /* --all-users: under HKLM, for every user (needs an administrator) */
    bool                shell_setup;       /* --setup: run by the installer (D-90): see rubraview_shell_setup_exit */
    proven_u8str_view_t             shell_types;       /* --types=jpg,comics,...: the extensions chosen, `;` between; empty when not given */
    proven_u8str_view_t             shell_menu_types;  /* --menu-types=...: the menu's own, when it differs (RV-120); empty: as --types */
    bool                shell_no_types;    /* --no-types: leave the file types (double click) alone */
    bool                shell_no_menu;     /* --no-menu: leave the right-click menu alone */
    bool                shell_remove_types; /* --remove-types: take the file types back while registering the rest */
    bool                shell_remove_menu;  /* --remove-menu: take the menu back while registering the rest */
    rubraview_shell_verb_t shell_verb;     /* D-86: --open, --open-only, --add, --browse, --convert, --print, --new-window */
    bool                shell_whole;       /* --whole: every selected file is on this command line */
    proven_u8str_view_t             paths_from;        /* --paths-from=FILE: more inputs, one a line */
    bool                paths_temp;        /* --paths-temp: that file was written for this launch; remove it once read */
    const proven_u8str_view_t      *inputs;            /* every input path, in order (`input` is the last) */
    size_t              input_count;
    bool                new_instance;      /* --new-instance: ignore §3.19.1 for this launch */
    int32_t             start_page;        /* --page=N: the viewer opens a book on its page N (1 the first); 0 when not given */
    bool                diagnostics;       /* --diag: report what the graphics device is and stop */
    bool                show_version;      /* --version: print the version and stop */
    bool                probe_media;       /* --probe-media: open the file with each media backend and report */
    bool                probe_gpu;         /* --probe-gpu: what graphics card is here, and will Media Foundation decode on it */
    bool                recursive;  /* --recursive */
    bool                sort_given;       /* RV-106: --sort=natural|lexical|modified|created|size|random, for the viewer */
    rubraview_sort_mode_t sort_mode;
    bool                descending_given; /* --descending / --ascending */
    bool                descending;
    bool                pause_at_end; /* --pause: wait for a key before the window closes */
    proven_u8str_view_t             input;      /* the file or directory to work on */
    proven_u8str_view_t             output_dir; /* --out=..., empty for "beside the source" */
    /* RV-129 (owner, 2026-10-17) */
    int32_t             exists;       /* --exists=replace (0, as before) | skip (1) | number (2): name-1.ext */
    bool                keep_dates;   /* --keep-dates: each file written takes its source's modified time */
    bool                subfolders;   /* --subfolders: with --recursive, the folders under the input kept under --out */
    proven_u8str_view_t steps_file;   /* RV-187: --steps=FILE, Edit's steps (.rvsteps) run on each picture first */

    rubraview_batch_job_t      job;
    rubraview_batch_action_t   actions[RUBRAVIEW_BATCH_MAX_ACTIONS];
    rubraview_export_options_t export_options;
} rubraview_cli_result_t;

/**
 * The exit code of a registration the installer runs (`--setup`, D-90).
 * An installer takes anything but 0 as a failure and puts the files back,
 * so only what leaves no menu at all fails it: a registration done
 * without Windows 11's menu (3, 4) is done, and a removal never stands
 * in the way of taking the program off.
 */
int rubraview_shell_setup_exit(int code, bool removing);

/**
 * Parse `--batch` and its flags. Arguments are taken as they arrive from
 * the OS, already UTF-8. Recognised:
 *
 *   --batch                  run without a window
 *   --recursive              descend into subdirectories
 *   --resize=50%             percentage
 *   --resize=1920x1080       bounding box
 *   --resize=w1920           fixed width
 *   --resize=h1080           fixed height
 *   --filter=lanczos3|bicubic|bilinear|nearest
 *   --format=jpg|png|webp|gif|bmp|tif|ico
 *   --quality=1..100
 *   --grayscale
 *   --privacy-clean
 *   --rotate=0|90|180|270    (--rotate=exif for the EXIF tag)
 *   --flip=h|v
 *   --sharpen=amount[,radius]
 *   --exposure=EV            (-3.0 .. +3.0)
 *   --contrast=N             (-100 .. +100)
 *   --include=*.jpg;*.png
 *   --exclude=*_thumb.*
 *   --min-size=BYTES  --max-size=BYTES
 *   --name={name}_thumb.{ext}
 *   --out=DIR
 *
 * A flag that is not on this list is an error and the run does not
 * start. This is deliberate: `--resiez=50%` must not quietly convert a
 * thousand files at full size.
 */
/*
 * The result is filled in place rather than returned. `job.actions`
 * points into `actions` in the same struct, and a returned-by-value
 * struct would leave that pointer aimed at a dead stack frame — a trap
 * this API refuses to set rather than document.
 */
void rubraview_cli_parse(rubraview_cli_result_t *out, proven_arena_t *arena,
                         int argc, const char *const *argv);

/** A one-line explanation of a parse failure, for the console. */
proven_u8str_view_t rubraview_cli_error_text(rubraview_cli_err_t err);

/* ---- the execution engine ---- */

/* RV-194: names are made by rubraview_batch_output_name; rubraview_batch_run's `date_str` is no longer read ({date}
   was always given "" by the program; {taken} is each file's own date). */
typedef struct rubraview_batch_input {
    proven_u8str_view_t  path;
    uint64_t size_bytes;
    int64_t  taken;      /* RV-194: yyyymmddhhmmss, when it was taken (else its file's time); 0 when not read */
} rubraview_batch_input_t;

/**
 * RV-194: the name `job` gives `input`, the `ordinal`-th file written (from 0): its stem with the job's replaces in
 * order, the pattern's tokens ({w} and {h} kept for later), spaces to '_' and the letters' case as asked — the
 * extension (`ext`, without its dot; empty: the file's own) untouched by either. The run and the preview both ask this.
 */
proven_u8str_view_t rubraview_batch_output_name(proven_arena_t *arena, const rubraview_batch_job_t *job, const rubraview_batch_input_t *input,
                                                size_t ordinal, proven_u8str_view_t ext);

/** RV-194: whether a name still holds {w} or {h} (the file's size, known once it is made). */
bool rubraview_batch_name_wants_size(proven_u8str_view_t name);

typedef enum rubraview_batch_status {
    RUBRAVIEW_BATCH_STATUS_OK = 0,
    RUBRAVIEW_BATCH_STATUS_SKIPPED,  /* did not pass the job's filters */
    RUBRAVIEW_BATCH_STATUS_FAILED,   /* the worker reported a failure */
} rubraview_batch_status_t;

#define RUBRAVIEW_BATCH_NAME_MAX 1024   /* a file name in UTF-8: Windows' 255 UTF-16 units are at most 765 bytes */

typedef struct rubraview_batch_item_result {
    rubraview_batch_status_t status;
    proven_u8str_view_t                  input_path;   /* the caller's, as given */
    proven_u8str_view_t                  output_name;  /* the name the pattern produced: points into `name` below */
    char                                 name[RUBRAVIEW_BATCH_NAME_MAX];   /* RV-309: kept here, not in the arena reset for the next file */
} rubraview_batch_item_result_t;

/**
 * Process one file. `arena` is that worker's arena, already reset, so
 * the callback may allocate freely without the run's footprint growing
 * with the number of files. Return false to mark the item failed.
 */
typedef bool (*rubraview_batch_process_fn)(proven_arena_t *arena,
                                           const rubraview_batch_job_t *job,
                                           const rubraview_batch_input_t *input,
                                           proven_u8str_view_t output_name,
                                           void *ctx);

typedef struct rubraview_batch_report {
    size_t total, processed, skipped, failed;
} rubraview_batch_report_t;

/**
 * Run a job over a list of inputs. Files are filtered first, named by
 * the job's pattern, and handed to `process` one at a time; `arena` is
 * reset before each file, which is what bounds the run's memory
 * regardless of how many files it holds.
 *
 * Results are written to `out_results` when it is given, up to
 * `results_capacity`; the counts in the report are complete either way. Each result's `output_name` is kept in the
 * result itself and stays valid while `out_results` does (RV-309: it pointed into the arena, which the next file
 * reset). A name that would not fit is cut at RUBRAVIEW_BATCH_NAME_MAX - 1 bytes, on a character's start.
 */
rubraview_batch_report_t rubraview_batch_run(proven_arena_t *arena,
                                             const rubraview_batch_job_t *job,
                                             const rubraview_batch_input_t *inputs, size_t input_count,
                                             proven_u8str_view_t date_str,
                                             rubraview_batch_process_fn process, void *ctx,
                                             rubraview_batch_item_result_t *out_results,
                                             size_t results_capacity);

/**
 * How much work memory one batch file needs, from its size before it is
 * decoded: the picture read as RGBA, a turned copy, the resized picture,
 * and sharpening's three at the size it runs on, with room for names.
 * `out_w` x `out_h` is the resize target (unused without `resize`). 0 for
 * a size that is not a picture; SIZE_MAX when it cannot be counted.
 */
size_t rubraview_batch_work_bytes(int32_t width, int32_t height, int32_t out_w, int32_t out_h,
                                  bool turn, bool resize, bool sharpen);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_BATCHRUN_H */
