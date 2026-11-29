#ifndef RUBRAVIEW_JSONSCAN_H
#define RUBRAVIEW_JSONSCAN_H

#include "rubraview/core.h"

/*
 * A small JSON reader, walked by hand (RV-323, RV-341): the caller takes '{', reads a key with
 * rubraview_js_string, ':' and then the value it wants or rubraview_js_skip. Nesting deeper than 32 is refused.
 * Strings are unescaped into `arena` (\u escapes and pairs to UTF-8, a lone half as U+FFFD); numbers as doubles.
 */
typedef struct rubraview_js {
    const uint8_t  *p;
    size_t          n, at;
    proven_arena_t *arena;
    int             depth;
} rubraview_js_t;

void rubraview_js_space(rubraview_js_t *j);
/** The next byte past white space is `c`: taken, true. */
bool rubraview_js_take(rubraview_js_t *j, char c);
/** A string; its text into the arena when `keep`. */
bool rubraview_js_string(rubraview_js_t *j, bool keep, proven_u8str_view_t *out);
bool rubraview_js_number(rubraview_js_t *j, double *v);
/** The literal `w` (true, false, null) at the current place. */
bool rubraview_js_word(rubraview_js_t *j, const char *w);
/** Any one value, read past. */
bool rubraview_js_skip(rubraview_js_t *j);

#endif
