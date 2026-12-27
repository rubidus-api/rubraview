/* SPDX-License-Identifier: MIT */
/* tar.h - FultaArc: the tar member parser shared by the indexed reader (tar.c) and the forward-only stream
 * (src/core/stream.c). MIT. */
#ifndef FULTA_ARC_TAR_H
#define FULTA_ARC_TAR_H

#include "../core/internal.h"

/* The parser's input, read front to back. read: up to n bytes at `pos` (the parser's own count of bytes taken,
 * always the next byte for a stream), *got < n only at the end. skip: pass n bytes at `pos` (a stream reads and drops
 * them; a random-access source does nothing). size: the input's length, or UINT64_MAX when not known. */
typedef struct fa_tar_in {
    void *ctx;
    fulta_arc_err_t (*read)(void *ctx, uint64_t pos, void *buf, size_t n, size_t *got);
    fulta_arc_err_t (*skip)(void *ctx, uint64_t pos, uint64_t n);
    uint64_t size;
} fa_tar_in_t;

/* One member as stored (fa_tar_next fills the parser's `m`; valid until the next call). */
typedef struct fa_tar_member {
    char *name;            /* the stored name bytes, NUL added (pax path, GNU long name, or prefix/name) */
    size_t name_len;
    char *link;            /* a symlink's or hardlink's target, else NULL */
    uint8_t type;          /* the typeflag byte */
    bool is_dir;
    uint64_t data_size;    /* a regular file's bytes (0 for other types) */
    uint32_t unix_mode;
    bool has_mtime;
    int64_t mtime;         /* ns */
} fa_tar_member_t;

typedef struct fa_tar_parser {
    proven_allocator_t alloc;
    fa_tar_in_t in;
    uint64_t pos;          /* bytes of input taken: after fa_tar_next, where the member's data starts */
    uint64_t left, pad;    /* the member's data not read yet, and the padding after it */
    bool ended;
    fa_tar_member_t m;
    char *long_name, *long_link, *pax_path, *pax_link;   /* pending overrides for the next member */
    uint64_t pax_size;
    bool pax_has_size;
    int64_t pax_mtime;
    bool pax_has_mtime;
} fa_tar_parser_t;

#define FA_TAR_END 0x7001  /* internal: no more members (outside the public error range, like FA_SINK_STOP) */

void fa_tar_parser_init(fa_tar_parser_t *p, proven_allocator_t a, const fa_tar_in_t *in);
void fa_tar_parser_free(fa_tar_parser_t *p);
void fa_tar_member_free(fa_tar_parser_t *p, fa_tar_member_t *m);
/* The next member into p->m: FULTA_ARC_OK, FA_TAR_END, or an error. Skips what is left of the previous one. */
fulta_arc_err_t fa_tar_next(fa_tar_parser_t *p);
/* The current member's data, at most what is left of it; *got 0 at its end. TRUNCATED if the input ends first. */
fulta_arc_err_t fa_tar_data(fa_tar_parser_t *p, void *buf, size_t n, size_t *got);
/* Add the member as an entry of `arc` (sanitized name, flags, sizes, mode, time). NULL: no memory. */
fa_entry_t *fa_tar_add_entry(fulta_arc_t *arc, const fa_tar_member_t *m);

#endif
