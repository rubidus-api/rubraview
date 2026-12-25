#ifndef RUBRAVIEW_PAL_OCR_H
#define RUBRAVIEW_PAL_OCR_H

#include "rubraview/core.h"

/*
 * R462 (RV-335, D-456): the words in a picture, read on this computer by Windows (Windows.Media.Ocr). Nothing is sent
 * anywhere. A picture from outside goes into a component of Windows here, so the viewer calls it in a process of its
 * own (src/app/ocrchild.c).
 */

typedef enum rubraview_ocr_state {
    RUBRAVIEW_OCR_OK = 0,
    RUBRAVIEW_OCR_NOTHING,          /* read, and no words in it */
    RUBRAVIEW_OCR_NO_LANGUAGE,      /* Windows has no recogniser for the language, or none at all */
    RUBRAVIEW_OCR_FAILED,
} rubraview_ocr_state_t;

/** The text of a BGRA picture (rows of width * 4 bytes), read as `language` ("ja"; "" for the languages Windows is
    set to), into `text`, `*size` bytes of it; `used` the language it was read as ("" when none). Blocks. */
rubraview_ocr_state_t rubraview_pal_ocr_read(proven_mem_view_t bgra, int32_t width, int32_t height, const char *language,
                                             proven_mem_mut_t text, size_t *size, char used[32]);

/** Windows' page where a language is added. False when it did not open. */
bool rubraview_pal_shell_open_language_settings(void);

#endif /* RUBRAVIEW_PAL_OCR_H */
