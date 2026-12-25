#ifndef RUBRAVIEW_SUBWRITE_H
#define RUBRAVIEW_SUBWRITE_H

#include "rubraview/core.h"
#include "rubraview/lyrics.h"
#include "rubraview/subtitle.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * RV-406 (R455): a track written whole in any of the five text formats, a
 * track made from nothing, and its lines timed by tapping as the film or
 * the song plays. (A file edited and saved in its own format is patched
 * instead: `rubraview_subtitle_patched`.)
 */

/* What the format written cannot hold of what the track has: bits. */
enum {
    RUBRAVIEW_SUBLOSS_ENDS      = 1,    /* when a line goes away (LRC holds a pause of three seconds or more only) */
    RUBRAVIEW_SUBLOSS_STYLE     = 2,    /* SubStation's styles, places and effects; WebVTT's places */
    RUBRAVIEW_SUBLOSS_LOOK      = 4,    /* bold, italic, underline or colours */
    RUBRAVIEW_SUBLOSS_BREAKS    = 8,    /* two lines of one subtitle made one (LRC) */
    RUBRAVIEW_SUBLOSS_LANGUAGES = 16,   /* only the language shown is written */
    RUBRAVIEW_SUBLOSS_WORDS     = 32,   /* an enhanced LRC's word times */
};

/** The whole pauses an LRC keeps, as an empty line with a time. */
#define RUBRAVIEW_SUBWRITE_PAUSE 3.0

typedef struct rubraview_subwrite_names {
    proven_u8str_view_t title, artist, album;   /* LRC's tag lines; the title is SAMI's and SubStation's too. May be empty */
} rubraview_subwrite_names_t;

/** ".srt", ".smi", ".vtt", ".ass", ".lrc"; "" for a format not of text. */
const char *rubraview_subtitle_format_ext(rubraview_subtitle_format_t format);

/**
 * The lines shown (the language shown, none taken out, the sync in their times) as a whole file of `format`, UTF-8 with
 * a BOM and CRLF. `losses` (may be NULL) gets what the format cannot hold. Empty when there is nothing to write or no room.
 */
proven_u8str_view_t rubraview_subtitle_written_as(proven_arena_t *arena, const rubraview_subtitle_track_t *track,
                                                  rubraview_subtitle_format_t format, const rubraview_subwrite_names_t *names,
                                                  uint32_t *losses);

/**
 * A track made here, of SubRip or LRC, not of any file yet (`made`): one line for each line of `words` that says
 * something, spread over `length_seconds`, to be timed; none for empty words. Words that are themselves a subtitle or
 * an LRC keep their times.
 */
rubraview_subtitle_track_t rubraview_subtitle_make(proven_arena_t *arena, rubraview_subtitle_format_t format,
                                                   proven_u8str_view_t words, double length_seconds);

/** How long a subtitle of these words stays to be read: 1.2 to 7 seconds. */
double rubraview_subtitle_reading_seconds(proven_u8str_view_t text);

/**
 * The line `index` begins at `at`: the one before it ends there at the latest (and `at` is moved after its start), the
 * later ones that would come before it are spread between it and the first that does not, or `length_seconds`. The
 * index of the next line with words, or -1 when it was the last. Other languages are not touched.
 */
int32_t rubraview_subtitle_tap(rubraview_subtitle_track_t *track, size_t index, double at, double length_seconds);

/** The line `index` goes away at `at` (LRC: an empty line there). False when it has not begun by then. */
bool rubraview_subtitle_tap_end(proven_arena_t *arena, rubraview_subtitle_track_t *track, size_t index, double at);

/** The words of a line put in to be written later (RV-407, R456). */
#define RUBRAVIEW_SUBTITLE_EMPTY "empty"

/**
 * A line of the word "empty" that begins at `at`, two seconds long or to the next line. One like it still on screen ends
 * there; one that begins there is given instead of a second. Its index, or -1 (no room, or `rubraview_subtitle_cue_add`'s refusal).
 */
int32_t rubraview_subtitle_insert_empty(proven_arena_t *arena, rubraview_subtitle_track_t *track, double at);

/** The last line with words that has begun by `at`, or -1. */
int32_t rubraview_subtitle_begun(const rubraview_subtitle_track_t *track, double at);

/** The lines shown as a song's words, a pause of three seconds or more as an empty line. */
rubraview_lyrics_t rubraview_subtitle_as_lyrics(proven_arena_t *arena, const rubraview_subtitle_track_t *track);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_SUBWRITE_H */
