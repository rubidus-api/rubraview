#ifndef RUBRAVIEW_GLOB_H
#define RUBRAVIEW_GLOB_H

#include "rubraview/core.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Shared glob matcher used by RV-032 (slide-show extension filter, §3.2.4)
 * and RV-033 (batch include/exclude patterns, §3.11). Case-insensitive.
 * '*' matches any run of characters (including none); '?' matches exactly
 * one character.
 */
bool rubraview_glob_match(proven_u8str_view_t name, proven_u8str_view_t pattern);

/**
 * Match against a ';'-separated list of patterns (e.g. "*.jpg;*.png").
 * An empty list matches everything (no filter configured).
 */
bool rubraview_glob_match_list(proven_u8str_view_t name, proven_u8str_view_t pattern_list);

/**
 * RV-386 (R419): whether `name` (a file's name, no folder) is of a kind in `words`: words apart by spaces, commas or
 * ';', each an extension ("c", ".c" and "*.c" alike: the name ends in ".c") or a whole name ("makefile": the name
 * is it), ASCII case aside. An empty list holds nothing.
 */
bool rubraview_name_of_kinds(proven_u8str_view_t name, proven_u8str_view_t words);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_GLOB_H */
