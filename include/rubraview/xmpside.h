#ifndef RUBRAVIEW_XMPSIDE_H
#define RUBRAVIEW_XMPSIDE_H

#include "rubraview/core.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * RV-333 (owner, 2026-11-28: "평점기능 도입은 좋습니다만 표준 또는 다른 앱에서 널리 이용되는 파일 형식을 이용합니다 ... 파일 자체에는
 * 평점을 넣지 않도록 합니다"; R389, D-422): a picture's rating kept beside it in an XMP sidecar, as `xmp:Rating`, the
 * field Lightroom, Bridge, digiKam, darktable and Capture One read. Only the rating is ever changed: every other byte
 * of a sidecar another program wrote stays as it was.
 */

#define RUBRAVIEW_RATING_NONE   (-2)   /* no rating: never one of the values below */
#define RUBRAVIEW_RATING_REJECT (-1)   /* as Lightroom and Bridge have it */
#define RUBRAVIEW_RATING_MAX    5
#define RUBRAVIEW_XMPSIDE_MAX   (4u << 20)   /* a larger sidecar is neither read nor written */

/**
 * The rating in a sidecar's text: -1..5, or RATING_NONE. False when the text is not one this module can read (not
 * UTF-8, a DOCTYPE, tags that do not match, no rdf:Description); such a file is never written either.
 */
bool rubraview_xmpside_read(proven_u8str_view_t text, int32_t *rating);

/**
 * The text with the rating set, allocated (rubraview_free), `*out_size` bytes and a NUL after them. An empty `text`
 * makes a new packet. NULL when the text cannot be read, the rating is not -1..5, or there is no memory.
 */
char *rubraview_xmpside_write(proven_u8str_view_t text, int32_t rating, size_t *out_size);

/** The two names a sidecar goes by: "photo.xmp" (written), and "photo.jpg.xmp" (darktable's: read and written to when
    it is the one there). False when it does not fit, the name has no extension, or the file is a sidecar itself. */
bool rubraview_xmpside_name(proven_u8str_view_t picture, bool whole_name, char *out, size_t cap);

/** A picture's name (a raw file's too): the kinds a sidecar is taken to belong to. Nothing else carries one along. */
bool rubraview_xmpside_carrier(proven_u8str_view_t name);

/** A name ending in ".xmp". */
bool rubraview_xmpside_is(proven_u8str_view_t name);

/** The file browser's filter: "★3+" at its start (three stars or more; "★0": no rating; "★✕": rejected), a name's part
    after it in `rest`. False, and the whole text in `rest`, when it does not begin so. `min`: 1..5, 0 or -1. */
bool rubraview_rating_filter(proven_u8str_view_t text, int32_t *min, proven_u8str_view_t *rest);
/** A file rated `rating` (0: none) passes it. */
bool rubraview_rating_passes(int32_t rating, int32_t min);

typedef enum rubraview_xmpside_travel {
    RUBRAVIEW_XMPSIDE_STAYS = 0,
    RUBRAVIEW_XMPSIDE_GOES,     /* it is this file's alone: it does what the file does */
    RUBRAVIEW_XMPSIDE_COPIED,   /* another file of its stem stays: a move or a rename leaves it and takes a copy */
} rubraview_xmpside_travel_t;

typedef enum rubraview_xmpside_deed { RUBRAVIEW_XMPSIDE_MOVE = 0, RUBRAVIEW_XMPSIDE_COPY, RUBRAVIEW_XMPSIDE_REMOVE } rubraview_xmpside_deed_t;

/** What a sidecar does when its file is moved or renamed, copied, or removed. `shared`: it is named by the stem and
    another picture of that stem stays in the folder. */
rubraview_xmpside_travel_t rubraview_xmpside_travels(rubraview_xmpside_deed_t deed, bool shared);

/** `other` is a picture that the sidecar of `name` ("photo.xmp") also belongs to: the same stem, another
    name. Names without a folder; letters in either case. */
bool rubraview_xmpside_shares(proven_u8str_view_t name, proven_u8str_view_t other);

/** `sidecar` is a sidecar of the picture `file` by either name (names without a folder, letters in either case). */
bool rubraview_xmpside_of(proven_u8str_view_t sidecar, proven_u8str_view_t file);

#ifdef __cplusplus
}
#endif

#endif
