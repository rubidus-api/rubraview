#ifndef RUBRAVIEW_PAL_PROCESS_H
#define RUBRAVIEW_PAL_PROCESS_H

#include "rubraview/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Starting another copy of this program to do a long job (§3.11 batch,
 * owner 2026-09-20: "배치 작업은 별개 프로세스로 새 창에서").
 *
 * A run started this way has its own process and its own console window,
 * so it keeps going when the viewer is closed, and a viewer that hangs
 * does not take the conversion with it.
 */

/** Windows' display language as a tag ("ko-KR", "zh-TW"), into `buf`; false
    when it cannot be had (and on hosts other than Windows). RV-114. */
bool rubraview_pal_process_ui_language(char *buf, size_t cap);

/** This program's own executable, as a full path. Empty when it cannot be had. */
proven_u8str_view_t rubraview_pal_process_executable(proven_arena_t *arena);

/**
 * RV-113 (2): whether this copy runs from an MSIX package (the Microsoft
 * Store's). Its family name ("Publisher.Name_hash") goes into `family`
 * when there is room; "" otherwise.
 */
bool rubraview_pal_process_packaged(char *family, size_t cap);

/**
 * Start `command_line` as a separate process with a console window of its
 * own, not waited for. The first token must be the executable, quoted if
 * it holds spaces. False when the process could not be started.
 */
bool rubraview_pal_process_start_console(proven_u8str_view_t command_line);

/**
 * Start `command_line` as a separate process with no console, not waited
 * for: a window program such as this one again. As above otherwise.
 */
bool rubraview_pal_process_start(proven_u8str_view_t command_line);

/**
 * RV-341: run `command_line` with no window and wait for it, at most `timeout_ms` (then it is ended); its exit code
 * into `*exit_code`. False when it could not be started or did not end in time.
 */
bool rubraview_pal_process_run_wait(proven_u8str_view_t command_line, uint32_t timeout_ms, int *exit_code);

/**
 * RV-289: as rubraview_pal_process_start, and out of any job object this program was started in (when that job
 * lets it go), so a file job is not ended with whatever ends the viewer's job.
 */
bool rubraview_pal_process_start_apart(proven_u8str_view_t command_line);

/**
 * RV-292: whether process `pid` is running, and when it started (`*started`, Windows' 100 ns count since 1601;
 * a pid used again by another process has another start). False: not running, or not to be asked.
 */
bool rubraview_pal_process_started(uint32_t pid, uint64_t *started);
/** This process's id, and its start time into `*started`. */
uint32_t rubraview_pal_process_self(uint64_t *started);

/**
 * RV-215 (D-248): bytes this program has read since it started, its FFmpeg
 * children's included (those ended counted as they were at the end), from
 * any file or drive, the system's cache included. False when it cannot be had.
 */
bool rubraview_pal_process_read_bytes(uint64_t *bytes);
/** R428: bytes written by this process so far. False when unavailable. */
bool rubraview_pal_process_write_bytes(uint64_t *bytes);

/**
 * RV-393: sample cumulative system idle/total and process CPU times (100 ns units).
 * Windows `sys_total` is kernel + user (kernel already includes idle).
 */
bool rubraview_pal_process_cpu_times(uint64_t *sys_idle, uint64_t *sys_total, uint64_t *proc_total);

/** RV-393: logical CPU count (>= 1). */
uint32_t rubraview_pal_process_cpu_count(void);

/**
 * RV-393: probe base storage tier for `path` (0 = FAST_SSD, 1 = SLOW_DISK, 2 = REMOTE_SMB).
 * Fixed-drive seek-penalty queries are cached per drive letter so hot paths never hit IOCTL repeatedly.
 */
int32_t rubraview_pal_storage_tier(proven_u8str_view_t path);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_PAL_PROCESS_H */
