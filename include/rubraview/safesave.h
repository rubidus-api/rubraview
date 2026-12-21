#ifndef RUBRAVIEW_SAFESAVE_H
#define RUBRAVIEW_SAFESAVE_H

#include "rubraview/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Safe file overwrite and backup recovery (RV-SAVE-01, RV-SAVE-02).
 *
 * Pure core logic over caller-supplied filesystem callbacks so every failure
 * mode — backup overflow, backup refusal, swap failure, restore failure, and
 * target-path races — is testable under ASan/UBSan without Windows.
 *
 * Rules:
 * - Backup paths are unique (never reusing or deleting another operation's backup).
 * - Image overwrite (`OVERWRITE_RECYCLE`): swap first keeping a backup, recycle
 *   the backup only after the swap succeeds; cleanup failure is distinct from
 *   save failure.
 * - Archive in-place edit (`ARCHIVE_KEEP_BACKUP`): backup must be secured before
 *   the replacement proceeds; backup path overflow or backup failure aborts
 *   with the original untouched and the staged output preserved.
 * - On any swap failure, inspect actual disk state: restore only when the
 *   target path is empty and the backup exists, using a non-overwriting move.
 *   Never overwrite a file that appeared at the target path, and never delete
 *   the backup or staged output needed for recovery.
 */

#define RUBRAVIEW_SAFESAVE_PATH_MAX 4096

typedef struct rubraview_safesave_fs {
    void *ctx;
    bool (*exists)(void *ctx, proven_u8str_view_t path);
    bool (*replace_keeping)(void *ctx, proven_u8str_view_t target,
                            proven_u8str_view_t staged, proven_u8str_view_t backup);
    bool (*move_no_overwrite)(void *ctx, proven_u8str_view_t from, proven_u8str_view_t to);
    bool (*recycle)(void *ctx, proven_u8str_view_t path, bool *out_purged);
} rubraview_safesave_fs_t;

typedef enum rubraview_safesave_mode {
    RUBRAVIEW_SAFESAVE_OVERWRITE_RECYCLE = 0,
    RUBRAVIEW_SAFESAVE_ARCHIVE_KEEP_BACKUP,
} rubraview_safesave_mode_t;

typedef enum rubraview_safesave_status {
    RUBRAVIEW_SAFESAVE_OK = 0,
    RUBRAVIEW_SAFESAVE_OK_BACKUP_PURGED,
    RUBRAVIEW_SAFESAVE_OK_BACKUP_KEPT,
    RUBRAVIEW_SAFESAVE_OK_NO_ORIGINAL,
    RUBRAVIEW_SAFESAVE_BACKUP_PATH_TOO_LONG,
    RUBRAVIEW_SAFESAVE_BACKUP_FAILED,
    RUBRAVIEW_SAFESAVE_RESTORED,
    RUBRAVIEW_SAFESAVE_RESTORE_FAILED,
    RUBRAVIEW_SAFESAVE_TARGET_OCCUPIED,
    RUBRAVIEW_SAFESAVE_STAGED_MISSING,
    RUBRAVIEW_SAFESAVE_ORIGINAL_MISSING,
} rubraview_safesave_status_t;

typedef struct rubraview_safesave_opts {
    rubraview_safesave_mode_t mode;
    const char *backup_tag;
    uint32_t start_serial;
    size_t backup_cap;
} rubraview_safesave_opts_t;

typedef struct rubraview_safesave_result {
    rubraview_safesave_status_t status;
    bool replaced;
    bool target_exists;
    bool backup_exists;
    bool staged_exists;
    bool backup_recycled;
    bool backup_purged;
    char backup_path[RUBRAVIEW_SAFESAVE_PATH_MAX];
} rubraview_safesave_result_t;

/**
 * Pick a backup path `<target><tag><n>` (starting at `start_serial`, or 1 when 0)
 * that fits in `cap` bytes (including NUL) and does not already exist.
 * Keeps `n <= 999999999` so archive `.rvold.<n>` names always satisfy
 * `rubraview_fhist_kept_name_ok`.
 */
bool rubraview_safesave_pick_backup(const rubraview_safesave_fs_t *fs,
                                    proven_u8str_view_t target,
                                    const char *tag,
                                    uint32_t start_serial,
                                    char *out,
                                    size_t cap);

/**
 * Pick a staging path beside `target` that does not already exist.
 * When `ext` is non-empty (without leading dot), replaces `target`'s extension:
 * `<stem><tag>.<ext>`, then `<stem><tag>.<k>.<ext>` (k = 2..9999).
 * When `ext` is empty, appends: `<target><tag>`, then `<target><tag>.<k>`.
 */
bool rubraview_safesave_pick_staging(const rubraview_safesave_fs_t *fs,
                                     proven_u8str_view_t target,
                                     const char *tag,
                                     proven_u8str_view_t ext,
                                     char *out,
                                     size_t cap);

/**
 * Replace `target` with `staged` safely according to `opts`.
 * Never deletes `staged` or `backup` on failure.
 */
rubraview_safesave_status_t rubraview_safesave_replace(const rubraview_safesave_fs_t *fs,
                                                       proven_u8str_view_t target,
                                                       proven_u8str_view_t staged,
                                                       const rubraview_safesave_opts_t *opts,
                                                       rubraview_safesave_result_t *out);

/**
 * Move preserved `staged` to a new, non-existing `dest` (Save As recovery).
 */
bool rubraview_safesave_save_as(const rubraview_safesave_fs_t *fs,
                                proven_u8str_view_t staged,
                                proven_u8str_view_t dest);

/**
 * Format a translated user-facing status message describing `res` and actual
 * recovery paths. Writes NUL-terminated UTF-8 into `out` and returns its
 * length (clamped to `cap - 1`).
 */
size_t rubraview_safesave_message(const rubraview_safesave_result_t *res,
                                  proven_u8str_view_t staged,
                                  bool archive,
                                  bool can_undo,
                                  char *out,
                                  size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_SAFESAVE_H */
