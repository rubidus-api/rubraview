/* Safe file overwrite and backup recovery (RV-SAVE-01, RV-SAVE-02). */
#include "rubraview/safesave.h"
#include "rubraview/path.h"
#include "rubraview/lang.h"

bool rubraview_safesave_pick_backup(const rubraview_safesave_fs_t *fs,
                                    proven_u8str_view_t target,
                                    const char *tag,
                                    uint32_t start_serial,
                                    char *out,
                                    size_t cap) {
    if (!out || cap == 0) return false;
    out[0] = '\0';
    if (!fs || !fs->exists || !target.ptr || target.size == 0 || !tag || !tag[0] || cap <= 1) return false;
    uint64_t base = start_serial ? (uint64_t)start_serial : 1u;
    for (uint32_t i = 0; i < 10000u; ++i) {
        uint64_t n = base + (uint64_t)i;
        if (n > 999999999ull) break;
        int w = rubraview_fmt(out, cap, "{}{}{}", PROVEN_ARG(target), PROVEN_ARG(tag), PROVEN_ARG(n));
        if (w <= 0 || (size_t)w >= cap) {
            out[0] = '\0';
            return false;
        }
        if (!fs->exists(fs->ctx, rubraview_bytes_view(out, w))) return true;
    }
    out[0] = '\0';
    return false;
}

bool rubraview_safesave_pick_staging(const rubraview_safesave_fs_t *fs,
                                     proven_u8str_view_t target,
                                     const char *tag,
                                     proven_u8str_view_t ext,
                                     char *out,
                                     size_t cap) {
    if (!out || cap == 0) return false;
    out[0] = '\0';
    if (!fs || !fs->exists || !target.ptr || target.size == 0 || !tag || !tag[0] || cap <= 1) return false;
    if (ext.size > 0) {
        proven_u8str_view_t orig_ext = rubraview_path_ext(target);
        proven_u8str_view_t prefix = { .ptr = target.ptr, .size = target.size - orig_ext.size };
        int w = rubraview_fmt(out, cap, "{}{}.{}", PROVEN_ARG(prefix), PROVEN_ARG(tag), PROVEN_ARG(ext));
        if (w <= 0 || (size_t)w >= cap) { out[0] = '\0'; return false; }
        if (!fs->exists(fs->ctx, rubraview_bytes_view(out, w))) return true;
        for (uint32_t k = 2u; k < 10000u; ++k) {
            w = rubraview_fmt(out, cap, "{}{}.{}.{}", PROVEN_ARG(prefix), PROVEN_ARG(tag), PROVEN_ARG(k), PROVEN_ARG(ext));
            if (w <= 0 || (size_t)w >= cap) { out[0] = '\0'; return false; }
            if (!fs->exists(fs->ctx, rubraview_bytes_view(out, w))) return true;
        }
    } else {
        int w = rubraview_fmt(out, cap, "{}{}", PROVEN_ARG(target), PROVEN_ARG(tag));
        if (w <= 0 || (size_t)w >= cap) { out[0] = '\0'; return false; }
        if (!fs->exists(fs->ctx, rubraview_bytes_view(out, w))) return true;
        for (uint32_t k = 2u; k < 10000u; ++k) {
            w = rubraview_fmt(out, cap, "{}{}.{}", PROVEN_ARG(target), PROVEN_ARG(tag), PROVEN_ARG(k));
            if (w <= 0 || (size_t)w >= cap) { out[0] = '\0'; return false; }
            if (!fs->exists(fs->ctx, rubraview_bytes_view(out, w))) return true;
        }
    }
    out[0] = '\0';
    return false;
}

rubraview_safesave_status_t rubraview_safesave_replace(const rubraview_safesave_fs_t *fs,
                                                       proven_u8str_view_t target,
                                                       proven_u8str_view_t staged,
                                                       const rubraview_safesave_opts_t *opts,
                                                       rubraview_safesave_result_t *out) {
    if (!out) return RUBRAVIEW_SAFESAVE_STAGED_MISSING;
    proven_sys_mem_set(out, 0, sizeof(*out));
    out->status = RUBRAVIEW_SAFESAVE_STAGED_MISSING;

    if (!fs || !fs->exists || !fs->move_no_overwrite || !target.ptr || target.size == 0 || !staged.ptr || staged.size == 0) {
        return out->status;
    }

    rubraview_safesave_mode_t mode = opts ? opts->mode : RUBRAVIEW_SAFESAVE_OVERWRITE_RECYCLE;
    const char *tag = (opts && opts->backup_tag && opts->backup_tag[0]) ? opts->backup_tag
                      : (mode == RUBRAVIEW_SAFESAVE_ARCHIVE_KEEP_BACKUP ? ".rvold." : ".rvbak.");
    uint32_t start_serial = opts ? opts->start_serial : 0u;
    size_t cap = (opts && opts->backup_cap > 0) ? opts->backup_cap : RUBRAVIEW_SAFESAVE_PATH_MAX;
    if (cap > RUBRAVIEW_SAFESAVE_PATH_MAX) cap = RUBRAVIEW_SAFESAVE_PATH_MAX;

    if (!fs->exists(fs->ctx, staged)) {
        out->target_exists = fs->exists(fs->ctx, target);
        out->staged_exists = false;
        return out->status = RUBRAVIEW_SAFESAVE_STAGED_MISSING;
    }

    bool had_target = fs->exists(fs->ctx, target);
    if (!had_target) {
        if (mode == RUBRAVIEW_SAFESAVE_ARCHIVE_KEEP_BACKUP) {
            out->target_exists = false;
            out->staged_exists = fs->exists(fs->ctx, staged);
            return out->status = RUBRAVIEW_SAFESAVE_ORIGINAL_MISSING;
        }
        if (fs->move_no_overwrite(fs->ctx, staged, target)) {
            out->replaced = true;
            out->target_exists = true;
            out->staged_exists = false;
            return out->status = RUBRAVIEW_SAFESAVE_OK_NO_ORIGINAL;
        }
        out->target_exists = fs->exists(fs->ctx, target);
        out->staged_exists = fs->exists(fs->ctx, staged);
        return out->status = out->target_exists ? RUBRAVIEW_SAFESAVE_TARGET_OCCUPIED : RUBRAVIEW_SAFESAVE_ORIGINAL_MISSING;
    }

    if (!rubraview_safesave_pick_backup(fs, target, tag, start_serial, out->backup_path, cap)) {
        out->target_exists = fs->exists(fs->ctx, target);
        out->backup_exists = false;
        out->staged_exists = fs->exists(fs->ctx, staged);
        return out->status = RUBRAVIEW_SAFESAVE_BACKUP_PATH_TOO_LONG;
    }

    proven_u8str_view_t backup = proven_u8str_view_from_cstr(out->backup_path);
    bool swapped = false;
    if (fs->replace_keeping) {
        swapped = fs->replace_keeping(fs->ctx, target, staged, backup);
    } else if (fs->move_no_overwrite(fs->ctx, target, backup)) {
        swapped = fs->move_no_overwrite(fs->ctx, staged, target);
    }

    if (swapped) {
        out->replaced = true;
        out->target_exists = fs->exists(fs->ctx, target);
        out->backup_exists = fs->exists(fs->ctx, backup);
        out->staged_exists = fs->exists(fs->ctx, staged);
        if (mode == RUBRAVIEW_SAFESAVE_ARCHIVE_KEEP_BACKUP) {
            return out->status = RUBRAVIEW_SAFESAVE_OK;
        }
        if (!out->backup_exists) {
            return out->status = RUBRAVIEW_SAFESAVE_OK_NO_ORIGINAL;
        }
        bool purged = false;
        bool recycled = fs->recycle ? fs->recycle(fs->ctx, backup, &purged) : false;
        out->backup_exists = fs->exists(fs->ctx, backup);
        if (recycled) {
            out->backup_recycled = true;
            out->backup_purged = purged;
            return out->status = purged ? RUBRAVIEW_SAFESAVE_OK_BACKUP_PURGED : RUBRAVIEW_SAFESAVE_OK;
        }
        out->backup_recycled = false;
        return out->status = RUBRAVIEW_SAFESAVE_OK_BACKUP_KEPT;
    }

    /* Failure path: inspect actual locations; never delete backup or staged. */
    bool target_now = fs->exists(fs->ctx, target);
    bool backup_now = fs->exists(fs->ctx, backup);
    bool staged_now = fs->exists(fs->ctx, staged);
    out->target_exists = target_now;
    out->backup_exists = backup_now;
    out->staged_exists = staged_now;

    if (!target_now && backup_now) {
        bool restored = fs->move_no_overwrite(fs->ctx, backup, target);
        out->target_exists = fs->exists(fs->ctx, target);
        out->backup_exists = fs->exists(fs->ctx, backup);
        out->staged_exists = fs->exists(fs->ctx, staged);
        if (restored && out->target_exists && !out->backup_exists) {
            out->backup_path[0] = '\0';
            return out->status = RUBRAVIEW_SAFESAVE_RESTORED;
        }
        if (out->target_exists && out->backup_exists) {
            return out->status = RUBRAVIEW_SAFESAVE_TARGET_OCCUPIED;
        }
        return out->status = RUBRAVIEW_SAFESAVE_RESTORE_FAILED;
    }

    if (target_now && backup_now) {
        return out->status = RUBRAVIEW_SAFESAVE_TARGET_OCCUPIED;
    }

    if (target_now && !backup_now) {
        out->backup_path[0] = '\0';
        return out->status = RUBRAVIEW_SAFESAVE_BACKUP_FAILED;
    }

    out->backup_path[0] = '\0';
    return out->status = RUBRAVIEW_SAFESAVE_ORIGINAL_MISSING;
}

bool rubraview_safesave_save_as(const rubraview_safesave_fs_t *fs,
                                proven_u8str_view_t staged,
                                proven_u8str_view_t dest) {
    if (!fs || !fs->exists || !fs->move_no_overwrite || !staged.ptr || staged.size == 0 || !dest.ptr || dest.size == 0) {
        return false;
    }
    if (!fs->exists(fs->ctx, staged) || fs->exists(fs->ctx, dest)) return false;
    return fs->move_no_overwrite(fs->ctx, staged, dest);
}

size_t rubraview_safesave_message(const rubraview_safesave_result_t *res,
                                  proven_u8str_view_t staged,
                                  bool archive,
                                  bool can_undo,
                                  char *out,
                                  size_t cap) {
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!res) return 0;
    proven_u8str_view_t st = staged.ptr ? staged : PROVEN_LIT("");
    proven_u8str_view_t bk = proven_u8str_view_from_cstr(res->backup_path);
    int w = 0;

    if (!archive) {
        switch (res->status) {
            case RUBRAVIEW_SAFESAVE_OK:
                w = rubraview_fmt(out, cap, "{}", PROVEN_ARG(T("saved over the original (the old file is in the Recycle Bin)")));
                break;
            case RUBRAVIEW_SAFESAVE_OK_BACKUP_PURGED:
                w = rubraview_fmt(out, cap, "{}", PROVEN_ARG(T("saved over the original (the old file was deleted for good)")));
                break;
            case RUBRAVIEW_SAFESAVE_OK_BACKUP_KEPT:
                w = rubraview_fmt(out, cap, T("saved over the original; the old file could not go to the Recycle Bin and is kept at {}"),
                                  PROVEN_ARG(bk));
                break;
            case RUBRAVIEW_SAFESAVE_OK_NO_ORIGINAL:
                w = rubraview_fmt(out, cap, "{}", PROVEN_ARG(T("saved over the original")));
                break;
            case RUBRAVIEW_SAFESAVE_BACKUP_PATH_TOO_LONG:
                w = rubraview_fmt(out, cap, T("not saved: backup path is too long; original unchanged, edited file kept at {}"),
                                  PROVEN_ARG(st));
                break;
            case RUBRAVIEW_SAFESAVE_BACKUP_FAILED:
                w = rubraview_fmt(out, cap, T("not saved: the original could not be replaced; original unchanged, edited file kept at {}"),
                                  PROVEN_ARG(st));
                break;
            case RUBRAVIEW_SAFESAVE_RESTORED:
                w = rubraview_fmt(out, cap, T("not saved: the original was restored; edited file kept at {}"),
                                  PROVEN_ARG(st));
                break;
            case RUBRAVIEW_SAFESAVE_TARGET_OCCUPIED:
                w = rubraview_fmt(out, cap, T("not saved: another file appeared at the original path; backup kept at {}, edited file at {}"),
                                  PROVEN_ARG(bk), PROVEN_ARG(st));
                break;
            case RUBRAVIEW_SAFESAVE_RESTORE_FAILED:
                w = rubraview_fmt(out, cap, T("not saved: could not restore the original; backup kept at {}, edited file at {}"),
                                  PROVEN_ARG(bk), PROVEN_ARG(st));
                break;
            case RUBRAVIEW_SAFESAVE_ORIGINAL_MISSING:
                w = rubraview_fmt(out, cap, T("not saved: the original is no longer there; edited file kept at {}"),
                                  PROVEN_ARG(st));
                break;
            case RUBRAVIEW_SAFESAVE_STAGED_MISSING:
            default:
                w = rubraview_fmt(out, cap, "{}", PROVEN_ARG(T("not saved: the original could not be replaced")));
                break;
        }
    } else {
        switch (res->status) {
            case RUBRAVIEW_SAFESAVE_OK:
                w = rubraview_fmt(out, cap, "{}", PROVEN_ARG(can_undo ? T("archive replaced  (Ctrl+Z takes it back)") : T("archive replaced")));
                break;
            case RUBRAVIEW_SAFESAVE_BACKUP_PATH_TOO_LONG:
                w = rubraview_fmt(out, cap, T("not changed: backup path is too long; original unchanged, new archive kept at {}"),
                                  PROVEN_ARG(st));
                break;
            case RUBRAVIEW_SAFESAVE_BACKUP_FAILED:
                w = rubraview_fmt(out, cap, T("not changed: backup could not be made; original unchanged, new archive kept at {}"),
                                  PROVEN_ARG(st));
                break;
            case RUBRAVIEW_SAFESAVE_RESTORED:
                w = rubraview_fmt(out, cap, T("not changed: the archive could not be replaced (original restored); new archive kept at {}"),
                                  PROVEN_ARG(st));
                break;
            case RUBRAVIEW_SAFESAVE_TARGET_OCCUPIED:
                w = rubraview_fmt(out, cap, T("archive replace failed: another file appeared at the original path; backup kept at {}, new archive at {}"),
                                  PROVEN_ARG(bk), PROVEN_ARG(st));
                break;
            case RUBRAVIEW_SAFESAVE_RESTORE_FAILED:
                w = rubraview_fmt(out, cap, T("archive replace failed and could not restore the original; backup kept at {}, new archive at {}"),
                                  PROVEN_ARG(bk), PROVEN_ARG(st));
                break;
            case RUBRAVIEW_SAFESAVE_ORIGINAL_MISSING:
                w = rubraview_fmt(out, cap, T("archive replace failed: the original is no longer there; new archive kept at {}"),
                                  PROVEN_ARG(st));
                break;
            case RUBRAVIEW_SAFESAVE_STAGED_MISSING:
            case RUBRAVIEW_SAFESAVE_OK_BACKUP_PURGED:
            case RUBRAVIEW_SAFESAVE_OK_BACKUP_KEPT:
            case RUBRAVIEW_SAFESAVE_OK_NO_ORIGINAL:
            default:
                w = rubraview_fmt(out, cap, "{}", PROVEN_ARG(T("not changed: the archive could not be replaced (is it open elsewhere?)")));
                break;
        }
    }

    if (w <= 0) { out[0] = '\0'; return 0; }
    size_t len = (size_t)w < cap ? (size_t)w : cap - 1;
    out[len] = '\0';
    return len;
}
