#ifndef RUBRAVIEW_EXIFEDIT_H
#define RUBRAVIEW_EXIFEDIT_H

#include "rubraview/core.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * RV-336 (owner, 2026-11-28: "편집기능 도입합니다. 정보 I 화면에서 편집 가능하면 좋겠네요."; R390, D-422): the date taken and
 * the position in a JPEG's or a TIFF's EXIF changed without touching anything else. Nothing in the block moves (a
 * maker note's offsets stay right): a value of the same size is written in place, a changed table is written anew
 * after the end. What is taken away or replaced is zeroed, unless something else uses those bytes.
 */

#define RUBRAVIEW_EXIFEDIT_MAX (512u << 20)

typedef enum rubraview_exifedit_what { RUBRAVIEW_EXIFEDIT_KEEP = 0, RUBRAVIEW_EXIFEDIT_SET, RUBRAVIEW_EXIFEDIT_CLEAR, RUBRAVIEW_EXIFEDIT_SHIFT } rubraview_exifedit_what_t;

typedef struct rubraview_exifedit {
    rubraview_exifedit_what_t date;   /* keep, set, clear or shift */
    char    when[20];                 /* set: "2024:05:01 13:22:07" */
    int64_t shift_seconds;            /* shift: DateTimeOriginal and DateTimeDigitized, each from its own */
    rubraview_exifedit_what_t gps;    /* keep, set or clear */
    double  latitude, longitude;      /* degrees, south and west negative */
    bool    has_altitude;
    double  altitude;                 /* metres, below the sea negative */
} rubraview_exifedit_t;

typedef enum rubraview_exifedit_err {
    RUBRAVIEW_EXIFEDIT_OK = 0,
    RUBRAVIEW_EXIFEDIT_NOTHING,       /* the file says that already */
    RUBRAVIEW_EXIFEDIT_KIND,          /* neither a JPEG nor a TIFF we write */
    RUBRAVIEW_EXIFEDIT_BROKEN,        /* its EXIF cannot be followed: left alone */
    RUBRAVIEW_EXIFEDIT_TOO_BIG,
    RUBRAVIEW_EXIFEDIT_NO_DATE,       /* a shift of a date it does not have */
    RUBRAVIEW_EXIFEDIT_VALUE,         /* what was asked is not a date or a place */
    RUBRAVIEW_EXIFEDIT_MEMORY,
} rubraview_exifedit_err_t;

typedef struct rubraview_exifedit_result {
    rubraview_exifedit_err_t err;
    uint8_t *data;                    /* the whole file, from the heap (rubraview_free); NULL unless OK */
    size_t   size;
    bool     xmp_has_gps;             /* its XMP packet names a position too, and was not changed */
} rubraview_exifedit_result_t;

rubraview_exifedit_result_t rubraview_exifedit_apply(proven_mem_view_t file, const rubraview_exifedit_t *edit);

/** "2024-05-01 13:22:07", "2024:05:01 13:22", "2024-05-01" (00:00:00) into EXIF's form; false when it is no date. */
bool rubraview_exifedit_date(proven_u8str_view_t typed, char out[20]);
/** "+1h", "-9h30m", "+2d", "-15s", "+1d 2h" into seconds, at most ten years; false for anything else or nothing. */
bool rubraview_exifedit_shift(proven_u8str_view_t typed, int64_t *seconds);
/** A date moved by seconds, across days, months and years; false when it leaves the years 1 to 9999. */
bool rubraview_exifedit_date_moved(const char when[20], int64_t seconds, char out[20]);
/** "37.5665, 126.9780", with an altitude ("..., 38.2"), or "37.5665N 126.9780E"; false when it is no place. */
bool rubraview_exifedit_place(proven_u8str_view_t typed, double *latitude, double *longitude, bool *has_altitude, double *altitude);

#ifdef __cplusplus
}
#endif

#endif
