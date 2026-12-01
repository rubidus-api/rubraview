#ifndef RUBRAVIEW_THUMBS_WIRE_H
#define RUBRAVIEW_THUMBS_WIRE_H

#include <stdint.h>

/*
 * RV-354 (D-427): what rubraview_thumbs.dll (Windows' thumbnail process) and rubraview_thumbs.exe (one per thumbnail) say
 * over two pipes. The EXE asks for parts of the file; it ends with PIXELS (then w * h * 4 bytes: BGRA, alpha multiplied
 * in, rows from the top) or NONE. A pipe that breaks before either is an EXE that was ended.
 */
#define THUMBS_READ    1u   /* at, n: answered by a uint32_t count (0: the end; UINT32_MAX: failed) and that many bytes */
#define THUMBS_PIXELS  2u   /* n: alpha (0 or 1); w, h */
#define THUMBS_NONE    3u

#define THUMBS_PART    (1024u * 1024u)
#define THUMBS_SIDE    2560u

typedef struct thumbs_say { uint32_t what, n, w, h; uint64_t at; } thumbs_say_t;

#endif
