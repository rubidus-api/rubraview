/* SPDX-License-Identifier: MIT */
/* internal.h - FultaArc internals shared by the core, the format readers and the codecs. MIT. */
#ifndef FULTA_ARC_INTERNAL_H
#define FULTA_ARC_INTERNAL_H

#include "fulta/arc.h"

#include "proven/hash.h"
#include "proven/memory.h"
#include "proven/sha2.h"
#include "proven/allocator.h"
#include "proven/heap.h"
#include "proven/u8str.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* ---- byte helpers ------------------------------------------------------------------------------------------- */

static inline uint16_t fa_le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline uint32_t fa_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint64_t fa_le64(const uint8_t *p) { return (uint64_t)fa_le32(p) | ((uint64_t)fa_le32(p + 4) << 32); }
static inline uint32_t fa_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static inline void fa_put_le16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void fa_put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static inline void fa_put_le64(uint8_t *p, uint64_t v) { fa_put_le32(p, (uint32_t)v); fa_put_le32(p + 4, (uint32_t)(v >> 32)); }

/* Slice views (proven's proven_mem_view_t / proven_mem_mut_t) over a pointer and a length. */
static inline proven_mem_view_t fa_bytes(const void *p, size_t n) {
    return (proven_mem_view_t){.ptr = (const proven_byte_t *)p, .size = n};
}
static inline proven_mem_mut_t fa_bytes_mut(void *p, size_t n) {
    return (proven_mem_mut_t){.ptr = (proven_byte_t *)p, .size = n};
}
static inline void fa_wipe(void *p, size_t n) {
    if (p && n) proven_mem_wipe(fa_bytes_mut(p, n));
}
static inline bool fa_ct_eq(const void *a, const void *b, size_t n) {
    const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
    uint8_t d = 0;
    for (size_t i = 0; i < n; i++) d |= (uint8_t)(x[i] ^ y[i]);
    return d == 0;
}

/* ---- memory ------------------------------------------------------------------------------------------------- */


#include "fa_alloc.h"

/* The allocator a caller's fulta_arc_allocator_t (all three functions, or none) stands for: the bridge, else
 * proven's heap. INVALID_ARG when one or two of the functions are set. */
fulta_arc_err_t fa_allocator_pick(const fulta_arc_allocator_t *ua, proven_allocator_t *out);


/* A per-archive memory budget for the vendored codecs' own buffers (the attacker-driven allocations: PPMd models,
 * LZMA/bzip2/zstd state and windows). `fa_budget_as_allocator(b)` exposes it as proven's allocator trait (as
 * proven_arena_as_allocator and proven_alloc_check_wrap do for their allocators), so it pairs with proven's
 * trait-generic world and with each codec's own alloc/free hook. It allocates from `backing`, counts live bytes and
 * refuses once `limit` would be passed (`limit == 0` is unlimited). A block carries an FA_ALIGN-sized size prefix so
 * the trait's free/realloc can credit the counter (proven's free_fn is handed only a pointer); the returned pointer
 * stays FA_ALIGN-aligned. Its blocks live and die inside one codec's hook, so they never meet fa_release.
 * `exceeded` marks a refusal as the budget's doing (not a backing OOM), so the dec paths report FULTA_ARC_ERR_LIMIT
 * rather than NOMEM. See D-021 and docs/plans/active/2026-10-13-proven-allocator-seam.md. */
typedef struct fa_budget {
    proven_allocator_t backing;
    uint64_t limit;
    uint64_t live;
    bool exceeded;
} fa_budget_t;

proven_allocator_t fa_budget_as_allocator(fa_budget_t *b);   /* b must not be NULL */
void fa_budget_arm(fa_budget_t *b);   /* clear the sticky `exceeded` before a fresh decode; b must not be NULL */

/* Bridge a caller-supplied allocator (public, plain-pointer) to proven's trait, for use as a budget backing. `ua`
 * must have all three functions set and must outlive the returned allocator (it points into it). */
proven_allocator_t fa_allocator_from_user(const fulta_arc_allocator_t *ua);

/* A growable byte buffer. */
/* A growing byte buffer in `alloc` (set it when the buffer is made: `(fa_buf_t){.alloc = a}`). */
typedef struct fa_buf { proven_allocator_t alloc; uint8_t *data; size_t size, cap; } fa_buf_t;
fulta_arc_err_t fa_buf_append(fa_buf_t *b, proven_mem_view_t data);
fulta_arc_err_t fa_buf_byte(fa_buf_t *b, uint8_t v);
void fa_buf_free(fa_buf_t *b);

/* ---- checksums ---------------------------------------------------------------------------------------------- */

uint32_t fa_crc32(uint32_t crc, proven_mem_view_t data);   /* ISO 3309; start with 0 */

/* ---- input: a "segment list" over one or more sources ------------------------------------------------------- */

/* A logical byte range made of pieces of sources (one volume's data, or several volumes' parts joined). */
typedef struct fa_piece { const fulta_arc_source_t *src; uint64_t offset, size; } fa_piece_t;

typedef struct fa_range {
    fa_piece_t *pieces;
    size_t count;
    uint64_t size;        /* sum of the pieces */
} fa_range_t;

fulta_arc_err_t fa_range_read(const fa_range_t *r, uint64_t offset, void *buf, size_t n, size_t *got);
fulta_arc_err_t fa_range_read_exact(const fa_range_t *r, uint64_t offset, proven_mem_mut_t buf);
fulta_arc_err_t fa_source_read_exact(const fulta_arc_source_t *s, uint64_t offset, proven_mem_mut_t buf);

/* A whole source as bytes in memory, for readers that index their input directly (RAR, ALZ, EGG): memory sources
 * as they are, files mapped (proven_c_lib's mmap), other sources read in once. */
typedef struct fa_view { proven_mem_view_t bytes; int kind; void *priv; proven_allocator_t alloc; } fa_view_t;
fulta_arc_err_t fa_view_open(proven_allocator_t a, const fulta_arc_source_t *s, fa_view_t *v);
void fa_view_close(fa_view_t *v);

/* ---- streams: every decoder is a pull stream ---------------------------------------------------------------- */

typedef struct fa_stream fa_stream_t;
struct fa_stream {
    /* Produce up to `n` bytes; *got = 0 means the end. */
    fulta_arc_err_t (*read)(fa_stream_t *s, void *buf, size_t n, size_t *got);
    void (*destroy)(fa_stream_t *s);
    proven_allocator_t alloc;   /* the stream object and its buffers live here; a decoder takes its input's */
    /* Optional (NULL: none): after the decoder's end, append to `out` the input bytes it took from its source but did
     * not use (read ahead past its end), so a container can go on after it (gzip's trailer, an xz block's check). */
    fulta_arc_err_t (*unused)(fa_stream_t *s, fa_buf_t *out);
};

/* A zeroed stream object of `size` bytes whose first member is its fa_stream_t, living in `a`, with read/destroy
 * set; NULL on failure. fa_stream_release gives the object back (from its destroy). */
void *fa_stream_new(proven_allocator_t a, size_t size, fulta_arc_err_t (*read)(fa_stream_t *, void *, size_t, size_t *),
                    void (*destroy)(fa_stream_t *));
static inline void fa_stream_release(fa_stream_t *s) { fa_release(s->alloc, s); }

fulta_arc_err_t fa_stream_read_exact(fa_stream_t *s, proven_mem_mut_t buf);   /* TRUNCATED if it ends early */
fulta_arc_err_t fa_stream_skip(fa_stream_t *s, uint64_t n);
void fa_stream_destroy(fa_stream_t *s);

/* A stream over a range (owns a copy of the piece list). */
fulta_arc_err_t fa_stream_range(proven_allocator_t a, const fa_range_t *r, uint64_t offset, uint64_t size, fa_stream_t **out);
/* A stream over memory (not copied). */
fulta_arc_err_t fa_stream_memory(proven_allocator_t a, const void *data, size_t size, fa_stream_t **out);

/* A stream that can be given bytes back (fa_stream_unread): they are read again before the rest of `in`, which it
 * owns. fa_stream_pb_pos counts the bytes taken through it (bytes given back are not counted). Forward-only readers
 * use it to go on after a decoder that read ahead (the decoder reads it through fa_stream_borrow). */
fulta_arc_err_t fa_stream_pushback(fa_stream_t *in, fa_stream_t **out);
fulta_arc_err_t fa_stream_unread(fa_stream_t *pb, proven_mem_view_t data);   /* INVALID_ARG unless pb is one */
uint64_t fa_stream_pb_pos(const fa_stream_t *pb);
/* A stream that reads `in` without owning it: destroying it leaves `in` alone (a decoder owns its input). */
fulta_arc_err_t fa_stream_borrow(fa_stream_t *in, fa_stream_t **out);
/* After a decoder over fa_stream_borrow(pb) has ended: give its unused input back to pb. */
fulta_arc_err_t fa_stream_give_back(fa_stream_t *decoder, fa_stream_t *pb);
/* Whether a decoder that has ended holds input it read ahead and did not use. Allocates nothing: safe on a worker. */
bool fa_stream_has_unused(fa_stream_t *decoder);

/* Buffered byte reader over a stream, for decoders that read byte by byte. */
typedef struct fa_bytes {
    fa_stream_t *in;
    uint8_t buf[16384];
    size_t pos, len;
    bool eof;
    fulta_arc_err_t err;
    uint64_t consumed;
} fa_bytes_t;
void fa_bytes_init(fa_bytes_t *b, fa_stream_t *in);
int fa_bytes_fill(fa_bytes_t *b);     /* the slow path of fa_bytes_get: refill the buffer, then the next byte */
/* 0..255, or -1 at the end or on error (b->err set on error). The common case stays inline: no call per byte. */
static inline int fa_bytes_get(fa_bytes_t *b) {
    if (b->pos < b->len) { b->consumed++; return b->buf[b->pos++]; }
    return fa_bytes_fill(b);
}

/* ---- decoders (src/codec) ----------------------------------------------------------------------------------- */

typedef struct fa_limits {
    uint64_t max_dictionary; int (*cancel)(void *); void *cancel_ctx;
    proven_allocator_t alloc;   /* the owning archive's allocator: decoders and streams allocate from it */
    fa_budget_t *budget;   /* the owning archive's codec memory budget; may be NULL (unlimited). A pointer, never
                              embedded by value: fa_limits_t is copied (e.g. the xz decoder keeps its own), and all
                              copies must share one live counter. */
    unsigned threads;      /* options.threads (RFC-0005): 0 = decode on the calling thread only */
    fulta_arc_executor_t executor;   /* options.executor: all-NULL = the built-in pool */
    uint64_t par_cap;      /* the bound on what parallel parts may hold, the budget's live bytes included:
                              options.max_memory, or FA_PAR_DEFAULT_CAP when that is 0 (unlimited) */
    bool lenient;          /* the running extraction recovers (arc->keep): a reader that finds a defect it can
                              decode past (the xz index reader's padding, sizes and LZMA2 end) goes on, and gives the
                              defect's error after its last byte instead of at the defect. Integrity only: never a
                              limit or a bound. */
    bool peek;             /* the open-time peek at the first 512 bytes (reprobe): a reader may take a cheaper route
                              (zstd streams instead of walking its frames). Nothing it gives is kept. */
    struct fa_damage *damage;   /* set only while a reader whose output is the whole entry runs (a plain .xz or .lz,
                              a ZIP entry of method 95): it notes there where its first damaged block or member
                              starts. NULL otherwise. Only the calling thread writes it. */
} fa_limits_t;

/* The first damage of the extraction that is running (fulta_arc_damage_t's source). */
typedef struct fa_damage {
    fulta_arc_err_t error;   /* 0: none yet */
    uint64_t verified;       /* the bytes before the damaged unit, which passed their checks */
} fa_damage_t;

/* Damage, as opposed to a limit, a resource, the source, a password or a method: the data is wrong or incomplete.
 * Only these are recovered (FULTA_ARC_DAMAGED) or reported. */
static inline bool fa_is_damage(fulta_arc_err_t e) {
    return e == FULTA_ARC_ERR_CORRUPT || e == FULTA_ARC_ERR_TRUNCATED || e == FULTA_ARC_ERR_CHECKSUM ||
           e == FULTA_ARC_ERR_VOLUME_MISSING;
}
/* Note `e` as the first damage, with `verified` bytes checked before it, unless one is noted already. */
static inline void fa_damage_note(fa_damage_t *d, fulta_arc_err_t e, uint64_t verified) {
    if (d && !d->error && fa_is_damage(e)) { d->error = e; d->verified = verified; }
}

/* ---- the parallel-decoding engine (src/core/parallel.c, RFC-0005) ----------------------------------------------
 * A task is a part of the input that decodes on its own. The calling thread allocates the task (and its buffers and
 * decoder), submits it, waits for it in order, and frees it after fa_par_free (a queued task may still be looked at
 * until the pool is joined). `run` must use nothing of the caller's: no allocator, source, sink or callback. */
#define FA_PAR_MAX_THREADS 64
#define FA_PAR_DEFAULT_CAP (UINT64_C(1) << 30)
typedef struct fa_par fa_par_t;
typedef struct fa_task {
    _Atomic int state;
    void (*run)(struct fa_task *t);
    fa_par_t *par;
    bool queued;           /* in the pool's queue, or the executor's: only its job (or the claim) runs it */
    struct fa_ticket *ticket;   /* with an executor: shared with the call the executor will make; NULL once settled */
} fa_task_t;
unsigned fa_par_threads(unsigned threads);   /* worker threads to start for options.threads (0: none) */
/* *out NULL: no pool. With ex->submit set, no thread is started: tasks go to the caller's executor. */
fulta_arc_err_t fa_par_new(proven_allocator_t a, unsigned workers, const fulta_arc_executor_t *ex, fa_par_t **out);
unsigned fa_par_workers(const fa_par_t *p);
void fa_par_free(fa_par_t *p);               /* after every task is settled (fa_par_wait); joins; NULL is a no-op */
void fa_par_abort(fa_par_t *p);
bool fa_par_aborted(const fa_par_t *p);      /* for a task's run: stop early */
void fa_par_submit(fa_par_t *p, fa_task_t *t);   /* p may be NULL: the task then runs in fa_par_wait */
void fa_par_wait(fa_par_t *p, fa_task_t *t);     /* until t is done; runs it here if the queue refused it, and
                                                    helps with the queue's jobs meanwhile */
bool fa_par_done(const fa_task_t *t);
/* Whether a part of `in_len` input and `out_len` output bytes, whose decoder allocates a window of `dict` bytes, fits
 * the bound with the `used` bytes other parts in flight hold and the budget's live bytes; its cost through *cost. The
 * cost must not be less than what the part allocates, or sibling parts could run the budget out and fail where one
 * thread succeeds (rule 9); 1 MiB covers the decoder's state and buffers. Each term is at most the cap, so the sum
 * cannot wrap. */
bool fa_par_fits(const fa_limits_t *lim, uint64_t used, uint64_t in_len, uint64_t out_len, uint64_t dict,
                 uint64_t *cost);

/* Each takes ownership of `in` (destroyed with the decoder). `out_size` is the expected output size (UINT64_MAX:
 * unknown, decode to the stream's own end). */
fulta_arc_err_t fa_dec_deflate(fa_stream_t *in, bool deflate64, uint64_t out_size, fa_stream_t **out);
/* Raw Deflate with a preset dictionary (CAB MSZIP block-to-block window; src/codec/inflate.c). `dict`/`dictlen`
 * is the previous output's tail (capped at 32768); `out_size` is this block's uncompressed size. */
fulta_arc_err_t fa_dec_deflate_dict(fa_stream_t *in, uint64_t out_size, const uint8_t *dict, size_t dictlen,
                                    fa_stream_t **out);
/* CAB LZX decompression (CFFOLDER typeCompress 3; src/codec/lzx.c). A per-folder state object, not a pull stream:
 * the LZX window, R0/R1/R2, Huffman trees and an in-progress block all span CFDATA chunks. `out`/`out_cap` is the
 * folder's cumulative output buffer (matches reference into it); fa_lzx_chunk is called once per CFDATA with its
 * payload and uncompressed size; fa_lzx_finish runs the E8 x86 post-pass. See cab.md, [MS-PATCH]. */
typedef struct fa_lzx fa_lzx_t;
fulta_arc_err_t fa_lzx_create(proven_allocator_t a, unsigned window_bits, uint8_t *out, uint64_t out_cap, fa_lzx_t **lzx);
fulta_arc_err_t fa_lzx_chunk(fa_lzx_t *lzx, const uint8_t *in, size_t in_len, uint64_t uncomp);
void fa_lzx_finish(fa_lzx_t *lzx);
void fa_lzx_destroy(fa_lzx_t *lzx);
/* CAB Quantum decompression (CFFOLDER typeCompress 2; src/cab/quantum.c, from the sibling clean room's record).
 * Same seam as LZX: one state per folder (adaptive tables and window span the CFDATAs; the arithmetic coder
 * restarts per block), `out`/`out_cap` the folder's cumulative buffer, one fa_quantum_chunk per CFDATA with its
 * payload and cbUncomp. window_bits = (typeCompress >> 8) & 0x1F, 10..21. A copy that would cross the block's
 * cbUncomp, a source before the stream start, or a block that runs out of bits is an error (the measured
 * behaviour of Windows' reader). See cab.md. */
typedef struct fa_quantum fa_quantum_t;
fulta_arc_err_t fa_quantum_create(proven_allocator_t a, unsigned window_bits, uint8_t *out, uint64_t out_cap, fa_quantum_t **q);
fulta_arc_err_t fa_quantum_chunk(fa_quantum_t *q, const uint8_t *in, size_t in_len, uint64_t uncomp);
uint64_t fa_quantum_produced(const fa_quantum_t *q);
void fa_quantum_destroy(fa_quantum_t *q);
fulta_arc_err_t fa_dec_bzip2(fa_stream_t *in, uint64_t out_size, const fa_limits_t *lim, fa_stream_t **out);
/* Unix compress (.Z) LZW decode (src/codec/compress.c); reads the 3-byte header itself. The table is maxbits-bounded
 * (<= 256 KiB), not archive-driven, so it takes no budget. */
fulta_arc_err_t fa_dec_compress(fa_stream_t *in, fa_stream_t **out);
/* As fa_dec_lzma, with the window sized for `size_hint` bytes while the output is bounded by out_size (UINT64_MAX: to
 * the end marker), as fa_dec_lzma2_hint. */
fulta_arc_err_t fa_dec_lzma_hint(fa_stream_t *in, const uint8_t props[5], uint64_t out_size, uint64_t size_hint,
                                 const fa_limits_t *lim, fa_stream_t **out);
fulta_arc_err_t fa_dec_lzma(fa_stream_t *in, const uint8_t props[5], uint64_t out_size, const fa_limits_t *lim,
                            fa_stream_t **out);
/* As fa_dec_lzma2, but the dictionary is sized for `size_hint` bytes (as fa_dec_lzma2 sizes it for out_size) while
 * the output stays bounded by out_size (UINT64_MAX: to LZMA2's end byte, so a reader can check that the end is there).
 * More than size_hint bytes of output decode only while their matches stay within that dictionary. */
fulta_arc_err_t fa_dec_lzma2_hint(fa_stream_t *in, uint8_t prop, uint64_t out_size, uint64_t size_hint,
                                  const fa_limits_t *lim, fa_stream_t **out);
fulta_arc_err_t fa_dec_lzma2(fa_stream_t *in, uint8_t prop, uint64_t out_size, const fa_limits_t *lim,
                             fa_stream_t **out);
fulta_arc_err_t fa_dec_ppmd7z(fa_stream_t *in, const uint8_t *props, size_t nprops, uint64_t out_size,
                              const fa_limits_t *lim, fa_stream_t **out);

typedef enum fa_filter_kind {
    FA_FILTER_X86, FA_FILTER_ARM, FA_FILTER_ARMT, FA_FILTER_ARM64, FA_FILTER_PPC, FA_FILTER_SPARC,
    FA_FILTER_IA64, FA_FILTER_RISCV, FA_FILTER_DELTA, FA_FILTER_SWAP2, FA_FILTER_SWAP4
} fa_filter_kind_t;
fulta_arc_err_t fa_dec_filter(fa_stream_t *in, fa_filter_kind_t kind, uint32_t param, fa_stream_t **out);
fulta_arc_err_t fa_dec_bcj2(fa_stream_t *ins[4], uint64_t out_size, fa_stream_t **out);
/* PPMd var.I rev. 1 as ZIP method 98 stores it (2-byte header first). */
fulta_arc_err_t fa_dec_ppmd8_zip(fa_stream_t *in, uint64_t out_size, const fa_limits_t *lim, fa_stream_t **out);
/* The .xz container over a byte range (ZIP method 95), blocks located through its index. */
fulta_arc_err_t fa_dec_xz_range(const fa_range_t *r, uint64_t off, uint64_t len, const fa_limits_t *lim, fa_stream_t **out);
/* AZO (EGG method 3; azo.md), decoding only. */
/* PKZIP 1.x (zip.md 6.2-6.4): Shrink, Reduce with factor 1-4, Implode with the ZIP entry's general flags and a
 * minimum match length (0: the APPNOTE's rule, 3 with a literal tree, else 2) */
fulta_arc_err_t fa_dec_unshrink(fa_stream_t *in, uint64_t out_size, fa_stream_t **out);
fulta_arc_err_t fa_dec_unreduce(fa_stream_t *in, int factor, uint64_t out_size, fa_stream_t **out);
fulta_arc_err_t fa_dec_explode(fa_stream_t *in, uint16_t flags, int min_len, uint64_t out_size, fa_stream_t **out);
fulta_arc_err_t fa_dec_zstd(fa_stream_t *in, uint64_t out_size, const fa_limits_t *lim, fa_stream_t **out);
/* One whole raw Deflate stream `in[0..n)` into `out` (at most `cap` bytes), with the decoder in `work` (of
 * fa_inflate_work_size() bytes, made by the caller): allocates nothing and calls nothing of the caller's, so a
 * worker may run it. *used: the input bytes the stream used; *out_len: the bytes it gave (also on an error, those
 * before it). More output than `cap` is CORRUPT. */
size_t fa_inflate_work_size(void);
fulta_arc_err_t fa_inflate_mem(void *work, const uint8_t *in, size_t n, uint8_t *out, size_t cap, size_t *used,
                               size_t *out_len);
/* One bzip2 stream as a parallel part (src/codec/codecs.c, D-064). fa_bz_part_new runs on the calling thread: it
 * reads the 4-byte stream header, which is where the decoder allocates (on lim's budget), and from then on the
 * decoder's allocator refuses. fa_bz_part_run allocates nothing and calls nothing of the caller's: it decodes from
 * in[*in_pos..in_len) into out (at most cap bytes) and says what came of it. */
typedef struct fa_bz_part fa_bz_part_t;
enum { FA_BZ_MORE = 1, FA_BZ_END, FA_BZ_FAIL };   /* out is full; the stream ended at in_len; anything else */
uint64_t fa_bz_part_window(uint8_t level);       /* what the decoder allocates for block size '1'..'9' */
fulta_arc_err_t fa_bz_part_new(proven_allocator_t a, const fa_limits_t *lim, const uint8_t hdr[4], fa_bz_part_t **out);
int fa_bz_part_run(fa_bz_part_t *b, const uint8_t *in, size_t in_len, size_t *in_pos, uint8_t *out, size_t cap,
                   size_t *out_len);
void fa_bz_part_free(proven_allocator_t a, fa_bz_part_t *b);
/* The bytes of the bzip2 streams that ended well before decoder `d` (fa_dec_bzip2) starts: its damage report counts
 * from there. */
void fa_dec_bzip2_base(fa_stream_t *d, uint64_t verified);
/* A zstd frame at the start of `h`, or skippable frames leading to one within its `n` bytes (src/filter/zstd.c). */
bool fa_zstd_detect(const uint8_t *h, size_t n);
/* The largest window fa_dec_zstd accepts under `lim` (its windowLogMax). */
uint64_t fa_zstd_window_max(const fa_limits_t *lim);
/* One whole zstd frame, `src` of `n` bytes, into `dst` (at most `cap`), in one pass, with a static context in `work`
 * of fa_zstd_frame_work() bytes. Allocates nothing and calls nothing of the caller's. *out_len: the bytes it gave;
 * 0 on error. Errors as fa_dec_zstd's: CORRUPT, or NOMEM. */
size_t fa_zstd_frame_work(void);
fulta_arc_err_t fa_zstd_frame(void *work, size_t work_size, const uint8_t *src, size_t n, uint8_t *dst, size_t cap,
                              size_t *out_len);
fulta_arc_err_t fa_dec_azo(fa_stream_t *in, const fa_limits_t *lim, fa_stream_t **out);   /* buffers on lim's budget */

/* Limit a stream to exactly `size` bytes (TRUNCATED if it ends sooner; the rest of the inner stream is ignored). */
fulta_arc_err_t fa_stream_limit(fa_stream_t *in, uint64_t size, fa_stream_t **out);
/* As fa_stream_limit, but validates that `in` ends cleanly right after `size` bytes (for a trailer like AZO's
 * end record that the consumer would otherwise stop short of). */
fulta_arc_err_t fa_stream_limit_strict(fa_stream_t *in, uint64_t size, fa_stream_t **out);
/* As fa_stream_limit_strict, with the end checked by the read after the last byte (pump it with UINT64_MAX). */
fulta_arc_err_t fa_stream_limit_end(fa_stream_t *in, uint64_t size, fa_stream_t **out);

/* ---- crypto (src/crypto) ------------------------------------------------------------------------------------ */

typedef struct fa_aes { uint32_t rk[60]; int rounds; int hw; uint8_t hwenc[15 * 16], hwdec[15 * 16]; } fa_aes_t;
/* AES-NI (aes_hw.c); crypto.c self-tests fa_aes_hw_supported() before using these. 128/256 only, x86 only. */
int fa_aes_hw_supported(void);
int fa_aes_hw_expand(const uint8_t *key, size_t keylen, int decrypt, uint8_t rk[15 * 16], int *rounds);
void fa_aes_hw_encrypt(const uint8_t *rk, int rounds, const uint8_t in[16], uint8_t out[16]);
void fa_aes_hw_decrypt(const uint8_t *rk, int rounds, const uint8_t in[16], uint8_t out[16]);
void fa_aes_hw_ctr8(const uint8_t *rk, int rounds, const uint8_t ctr0[16], unsigned n, uint8_t *out);
void fa_aes_hw_cbc_decrypt(const uint8_t *rk, int rounds, uint8_t iv[16], const uint8_t *in, uint8_t *out, unsigned nb);
void fa_aes_init_enc(fa_aes_t *a, const uint8_t *key, size_t keylen);
void fa_aes_init_dec(fa_aes_t *a, const uint8_t *key, size_t keylen);
void fa_aes_encrypt(const fa_aes_t *a, const uint8_t in[16], uint8_t out[16]);
/* AES-CTR (little-endian counter from 1, FA_CTR_AES_LE1) over a buffer in place; encrypt == decrypt. */
void fa_aes_ctr_le1_xor(const uint8_t *key, size_t keylen, uint8_t *buf, size_t n);
/* The same keystream in pieces of any length: begin, xor chunk after chunk, end (wipes the state). */
typedef struct fa_aes_ctr { fa_aes_t a; uint8_t ctr[16], ks[16]; unsigned used; } fa_aes_ctr_t;
void fa_aes_ctr_le1_begin(fa_aes_ctr_t *c, const uint8_t *key, size_t keylen);
void fa_aes_ctr_xor(fa_aes_ctr_t *c, uint8_t *buf, size_t n);
void fa_aes_ctr_end(fa_aes_ctr_t *c);
/* AES-CBC encrypt in place (n a multiple of 16); iv advanced to the last block. */
void fa_aes_cbc_encrypt(const uint8_t *key, size_t keylen, uint8_t iv[16], uint8_t *buf, size_t n);
/* OS CSPRNG bytes; false => no entropy, caller must refuse to encrypt. */
bool fa_random_bytes(void *buf, size_t n);
/* 16 random lowercase hex digits and a NUL into tag[17], for temporary names nobody can guess ahead (proven's fs has
 * no exclusive create, so a name planted as a link in a shared directory must be unknowable). false: no entropy. */
static inline bool fa_random_tag(char tag[17]) {
    uint8_t r[8];
    if (!fa_random_bytes(r, sizeof r)) return false;
    static const char hexd[] = "0123456789abcdef";
    for (int i = 0; i < 8; i++) { tag[2 * i] = hexd[r[i] >> 4]; tag[2 * i + 1] = hexd[r[i] & 15]; }
    tag[16] = 0;
    return true;
}

/* 7zAES key derivation: SHA-256 iterated 2^power times over (salt | password-as-UTF-16LE | counter_le64).
 * `power` <= 24; shared by the 7z reader and the writer. */
fulta_arc_err_t fa_7z_derive_key(proven_allocator_t a, const char *pw, const uint8_t *salt, size_t salt_len, uint32_t power,
                                 uint8_t key[32]);
void fa_aes_decrypt(const fa_aes_t *a, const uint8_t in[16], uint8_t out[16]);

typedef struct fa_sha1 { uint32_t h[5]; uint64_t len; uint8_t buf[64]; size_t n; } fa_sha1_t;
void fa_sha1_init(fa_sha1_t *c);
void fa_sha1_update(fa_sha1_t *c, const void *data, size_t n);
void fa_sha1_final(fa_sha1_t *c, uint8_t out[20]);

typedef struct fa_sha256 { proven_sha256_t pv; } fa_sha256_t;   /* SHA-256 is proven_crypto's (sha2.h) */
void fa_sha256_init(fa_sha256_t *c);
void fa_sha256_update(fa_sha256_t *c, const void *data, size_t n);
void fa_sha256_final(fa_sha256_t *c, uint8_t out[32]);

void fa_hmac_sha1(const uint8_t *key, size_t keylen, const uint8_t *msg, size_t n, uint8_t out[20]);
void fa_hmac_sha256(const uint8_t *key, size_t keylen, const uint8_t *msg, size_t n, uint8_t out[32]);
void fa_pbkdf2_sha1(const uint8_t *pw, size_t pwlen, const uint8_t *salt, size_t saltlen, uint32_t iter,
                    uint8_t *out, size_t outlen);
void fa_pbkdf2_sha256(const uint8_t *pw, size_t pwlen, const uint8_t *salt, size_t saltlen, uint32_t iter,
                      uint8_t *out, size_t outlen);

typedef struct fa_hmac_sha1 { fa_sha1_t in, out; } fa_hmac_sha1_t;
void fa_hmac_sha1_init(fa_hmac_sha1_t *h, const uint8_t *key, size_t keylen);
void fa_hmac_sha1_update(fa_hmac_sha1_t *h, const void *data, size_t n);
void fa_hmac_sha1_final(fa_hmac_sha1_t *h, uint8_t out[20]);
/* Pass-through stream that feeds every byte read to `mac` (which must outlive the stream). */
fulta_arc_err_t fa_stream_hmac_tap(fa_stream_t *in, fa_hmac_sha1_t *mac, fa_stream_t **out);

typedef struct fa_lea { uint32_t rk[32][6]; int rounds; } fa_lea_t;
void fa_lea_init(fa_lea_t *l, const uint8_t *key, size_t keylen);
void fa_lea_encrypt(const fa_lea_t *l, const uint8_t in[16], uint8_t out[16]);

/* Decrypting streams (each owns `in`). */
typedef struct fa_zipcrypto { uint32_t k[3]; } fa_zipcrypto_t;
void fa_zipcrypto_init(fa_zipcrypto_t *z, const uint8_t *pw, size_t n);
void fa_zipcrypto_decrypt(fa_zipcrypto_t *z, uint8_t *data, size_t n);
fulta_arc_err_t fa_dec_zipcrypto(fa_stream_t *in, const fa_zipcrypto_t *keys, fa_stream_t **out);
fulta_arc_err_t fa_dec_aes_cbc(fa_stream_t *in, const uint8_t *key, size_t keylen, const uint8_t iv[16],
                               fa_stream_t **out);
/* CTR with a 128-bit counter: little-endian starting at 1 (WinZip, EGG AES) or big-endian starting at 0 (EGG LEA). */
typedef enum fa_ctr_kind { FA_CTR_AES_LE1, FA_CTR_LEA_BE0 } fa_ctr_kind_t;
fulta_arc_err_t fa_dec_ctr(fa_stream_t *in, fa_ctr_kind_t kind, const uint8_t *key, size_t keylen, fa_stream_t **out);

/* ---- text --------------------------------------------------------------------------------------------------- */

bool fa_utf8_valid(proven_mem_view_t s);
/* Append the UTF-8 form of code point `cp` (invalid code points become U+FFFD). */
fulta_arc_err_t fa_utf8_put(fa_buf_t *b, uint32_t cp);
/* UTF-16LE (n code units) to a NUL-terminated UTF-8 string (malloc'd). */
char *fa_utf16le_to_utf8(proven_allocator_t a, proven_mem_view_t s);   /* s.size / 2 code units */
/* Bytes in a code page to a NUL-terminated UTF-8 string (malloc'd); unknown bytes become U+FFFD. */
char *fa_codepage_to_utf8(proven_allocator_t a, proven_mem_view_t s, fulta_arc_codepage_t cp,
                          fulta_arc_codepage_t fallback);
/* UTF-8 to a code page (passwords stored in an archiver's code page); NULL when a character has no mapping. */
char *fa_utf8_to_codepage(proven_allocator_t a, const char *utf8, fulta_arc_codepage_t cp);
/* Make a stored name safe: '\\' -> '/', drop leading '/', a leading drive ("C:", "C:x"), "." parts; ".." parts, also
 * as Windows reads them (".. ", ". ."), make it unsafe.
 * Returns false when nothing safe remains (the caller uses a placeholder). Edits in place. */
bool fa_sanitize_name(char *name);
/* A part Windows reads as "." or ".." after trimming trailing dots and spaces ("..", ".. ", ". ."). */
bool fa_name_part_is_dots(const char *part, size_t len);

/* ---- the archive object ------------------------------------------------------------------------------------- */

typedef struct fa_format_ops fa_format_ops_t;

typedef struct fa_entry {
    fulta_arc_entry_t pub;
    char *name_owned;
    uint8_t *raw_owned;
    char *method_owned;
} fa_entry_t;

struct fulta_arc {
    proven_allocator_t alloc;            /* every block of this archive (D-038): the caller's, else proven's heap */
    fulta_arc_format_t format;
    const fa_format_ops_t *ops;
    void *state;                         /* the format reader's own state */
    fulta_arc_options_t opt;
    char *name;                          /* copy of opt.name */
    fulta_arc_source_t **volumes;        /* volumes[0] is the source passed to open; each allocated, never moved */
    size_t nvolumes, capvolumes;
    fa_entry_t *entries;
    size_t count, cap;
    fa_limits_t limits;
    fa_budget_t budget;                  /* codec memory budget; limits.budget points here */
    /* password cache: the last good UTF-8 password */
    char *password;
    uint32_t password_attempts;
    uint64_t progress_done, progress_total;   /* reset per fulta_arc_extract; fed to opt.progress */
    bool busy;                           /* inside extract/check_password: a nested call from a callback is refused */
    bool keep;                           /* the running extraction recovers damage: options.keep_damaged, or the
                                            mode given to fulta_arc_extract_ex for that one call */
    fa_damage_t damage;                  /* the running extraction's first damage; reset by each extraction */
};

/* A reader's error at the end of an entry: noted as the entry's damage, and FULTA_ARC_DAMAGED when the running
 * extraction recovers and `e` is damage. Other errors are returned as they are. */
fulta_arc_err_t fa_damage_end(fulta_arc_t *arc, fulta_arc_err_t e);

/* The archive's budgeted allocator (options.max_memory, D-041): for every buffer whose size the archive chooses
 * (codec state, a whole decoded entry or folder, chunk buffers). Blocks from it are released through it, never
 * through arc->alloc. When an allocation fails, fa_arc_nomem says whether the budget refused it (LIMIT). */
static inline proven_allocator_t fa_arc_budget(fulta_arc_t *arc) { return fa_budget_as_allocator(&arc->budget); }
static inline fulta_arc_err_t fa_arc_nomem(const fulta_arc_t *arc) {
    return arc->budget.exceeded ? FULTA_ARC_ERR_LIMIT : FULTA_ARC_ERR_NOMEM;
}

struct fa_format_ops {
    fulta_arc_format_t format;
    /* Return true when the source starts like this format (offset: where the signature is, for SFX). */
    bool (*probe)(const uint8_t *head, size_t n, uint64_t *offset);
    fulta_arc_err_t (*open)(fulta_arc_t *arc, uint64_t offset);
    fulta_arc_err_t (*extract)(fulta_arc_t *arc, size_t index, const fulta_arc_sink_t *sink);
    void (*close)(fulta_arc_t *arc);
    /* Optional (may be NULL): check a password for entry `index` via the format's check value. See
       fulta_arc_check_password. NULL => the format has no cheap check (reported as FULTA_ARC_ERR_UNSUPPORTED). */
    fulta_arc_err_t (*check_password)(fulta_arc_t *arc, size_t index);
    /* Optional (may be NULL): the format-specific editability verdict (e.g. 7z solid detection). NULL => the
       format is editable when the generic checks in fulta_arc_editable() pass (ZIP). Only reached for a writable
       format (ZIP/7z); see fulta_arc_editable. */
    fulta_arc_editable_t (*editable)(const fulta_arc_t *arc);
};

extern const fa_format_ops_t fa_zip_ops, fa_7z_ops, fa_rar_ops, fa_alz_ops, fa_egg_ops, fa_gzip_ops, fa_bzip2_ops,
    fa_xz_ops, fa_zstd_ops, fa_tar_ops, fa_compress_ops, fa_lzip_ops, fa_ar_ops, fa_cpio_ops, fa_iso_ops, fa_cab_ops, fa_udf_ops,
    fa_lha_ops, fa_rar15_ops;

/* An internal sink-write return that means "stop, I have enough" -- used by the wrapper-reprobe peek. It is outside
 * the public fulta_arc_err_t range and fa_pump returns a sink error verbatim, so nothing maps or mistakes it. */
#define FA_SINK_STOP 0x7000


/* The member name a wrapper without one gets from the archive's name: its last part with the wrapper's suffix
 * taken off (".gz" -> "", ".tgz" -> ".tar", ...); "data" when nothing is left. In `alloc`; NULL on no memory. */
char *fa_gzip_derive_name(proven_allocator_t alloc, const char *archive_name);
char *fa_bzip2_derive_name(proven_allocator_t alloc, const char *archive_name);
char *fa_xz_derive_name(proven_allocator_t alloc, const char *archive_name);
char *fa_zstd_derive_name(proven_allocator_t alloc, const char *archive_name);
char *fa_lzip_derive_name(proven_allocator_t alloc, const char *archive_name);
char *fa_compress_derive_name(proven_allocator_t alloc, const char *archive_name);

/* Forward-only wrapper decoders for the stream API (src/core/stream.c): each takes `in` (also on failure) and reads
 * it front to back, checking what follows the payload (gzip and lzip trailers, xz block checks, index and footer).
 * The first member only, as the indexed readers. */
fulta_arc_err_t fa_gzip_forward(fa_stream_t *in, char **fname, int64_t *mtime_ns, fa_stream_t **out);
fulta_arc_err_t fa_lzip_forward(fa_stream_t *in, const fa_limits_t *lim, fa_stream_t **out);
/* A whole lzip, zstd or bzip2 file `src` decoded by its indexed reader, its parts in parallel when lim->threads
 * asks: what fulta_arc_extract gives for its one entry, as a stream (the redecode source of a compressed tar). Each
 * falls back to reading front to back where its walk or scan does not hold. */
fulta_arc_err_t fa_gzip_indexed(proven_allocator_t a, const fulta_arc_source_t *src, const fa_limits_t *lim,
                                fa_stream_t **out);   /* every member; BGZF's in parallel (D-066) */
fulta_arc_err_t fa_lzip_indexed(proven_allocator_t a, const fulta_arc_source_t *src, const fa_limits_t *lim,
                                fa_stream_t **out);
fulta_arc_err_t fa_zstd_indexed(proven_allocator_t a, const fulta_arc_source_t *src, const fa_limits_t *lim,
                                fa_stream_t **out);
fulta_arc_err_t fa_bzip2_indexed(proven_allocator_t a, const fulta_arc_source_t *src, const fa_limits_t *lim,
                                 fa_stream_t **out);
fulta_arc_err_t fa_dec_xz_forward(fa_stream_t *in, const fa_limits_t *lim, fa_stream_t **out);

/* The stream wrapper at the start of `in` (a fa_stream_pushback stream), decoded front to back: *dec takes `in`, also
 * on failure. *format: the wrapper's, or UNKNOWN when there is none (then *dec is `in`). gzip's FNAME and time go to
 * *gz_name (in in's allocator) and *gz_mtime when those are not NULL. src/core/stream.c. */
fulta_arc_err_t fa_unwrap_forward(fa_stream_t *in, const fa_limits_t *lim, fulta_arc_format_t *format, char **gz_name,
                                  int64_t *gz_mtime, fa_stream_t **dec);
/* Up to n bytes from s, fewer only at its end. */
fulta_arc_err_t fa_stream_fill(fa_stream_t *s, uint8_t *buf, size_t n, size_t *got);

/* A source over the compressed bytes `orig` (not owned until fa_redecode_own) that gives their decoded bytes: held in
 * memory while they fit `keep` bytes, else by decoding again (src/core/redecode.c). Size UINT64_MAX until
 * fa_redecode_finish has decoded to the end (and the wrapper's checks passed) and given the total. The options'
 * allocator and limits apply to its decoders. */
fulta_arc_err_t fa_source_redecode(const fulta_arc_source_t *orig, const fulta_arc_options_t *opt, uint64_t keep,
                                   fulta_arc_source_t *out);
bool fa_source_is_redecode(const fulta_arc_source_t *s);
/* *kept: every decoded byte fit `keep` and is held (read from memory from now on, no decoding again) */
fulta_arc_err_t fa_redecode_finish(const fulta_arc_source_t *s, uint64_t *total, bool *kept);
void fa_redecode_own(const fulta_arc_source_t *s);

/* True when `h` (n bytes, needs >= 512) looks like a tar header block: not all-zero and the ustar checksum matches.
 * The reprobe layer uses this to decide whether an unwrapped stream is a tar before fully decompressing it. */
bool fa_tar_detect(const uint8_t *h, size_t n);

/* ---- editing support: a ZIP entry's "copy this verbatim" descriptor (src/write/edit.c copy route) -------------
 * Only valid for an open ZIP. The packed bytes at [data_off .. data_off+csize) are the stored/deflated payload,
 * copied without re-encoding; the header is regenerated from these fields. Encrypted entries never reach here
 * (fulta_arc_editable refuses encrypted archives). */
typedef struct fa_zip_copy {
    uint16_t method, flags, time, date, made_by_host;   /* DOS time/date; flags keep bit 11, lose bit 3 on write */
    uint32_t crc, ext_attr;
    uint64_t usize, csize, data_off;
    const uint8_t *name_raw;
    size_t name_raw_len;
    int64_t mtime;                                       /* seconds since 1970, 0 if none */
    bool is_dir;
    bool has_ntfs;                                       /* the source's NTFS 0x000a times, copied as they are */
    uint64_t ntfs[3];                                    /* modification, access, creation (FILETIME) */
} fa_zip_copy_t;
/* Fill *out for ZIP entry `index`; reads the entry's local header to find the data offset. */
fulta_arc_err_t fa_zip_copy_info(fulta_arc_t *arc, size_t index, fa_zip_copy_t *out);
/* Read `n` bytes at logical offset `off` from the ZIP's joined source range (for copying packed data). */
fulta_arc_err_t fa_zip_copy_read(fulta_arc_t *arc, uint64_t off, void *buf, size_t n);

/* ---- editing support: a 7z entry's "copy this folder verbatim" descriptor (src/write/edit.c 7z copy route) -----
 * Only reachable when fulta_arc_editable == OK, i.e. every folder holds exactly one file (non-solid). The one
 * folder behind entry `index` is re-emitted byte-for-byte (its coders, bind pairs, packed-stream indices and unpack
 * sizes), and its packed bytes at [pack_off .. pack_off + Σ pack_sizes) are copied without re-encoding. An entry
 * with no data (an empty file or a directory) has has_folder == false. Encrypted archives never reach here. */
#define FA_7Z_MAX_CODERS 64
typedef struct fa_7z_coder {
    uint8_t id[8];
    uint8_t idlen;
    uint32_t nin;                 /* NumInStreams; NumOutStreams is always 1 in this reader */
    const uint8_t *props;         /* points into the open archive's parsed state (stable while it is open) */
    uint32_t nprops;
} fa_7z_coder_t;
typedef struct fa_7z_copy {
    bool has_folder;              /* false => an empty file or a directory (no stream) */
    uint32_t ncoders;
    fa_7z_coder_t coders[FA_7Z_MAX_CODERS];
    uint32_t nbinds;
    uint32_t binds[FA_7Z_MAX_CODERS][2];     /* (in index, out coder), as parsed */
    uint32_t npacked;
    uint32_t packed[FA_7Z_MAX_CODERS];       /* in-index of each packed stream, physical order */
    uint64_t unpack_sizes[FA_7Z_MAX_CODERS]; /* one per coder (kCodersUnPackSize order), ncoders of them */
    uint64_t pack_off;                       /* source offset of this folder's first packed stream */
    uint64_t pack_sizes[FA_7Z_MAX_CODERS];   /* npacked of them, physical order (contiguous from pack_off) */
    uint64_t size;                           /* the single substream's unpacked size */
    bool has_crc;
    uint32_t crc;
} fa_7z_copy_t;
/* Fill *out for 7z entry `index` (its folder, when it has one). */
fulta_arc_err_t fa_7z_copy_info(fulta_arc_t *arc, size_t index, fa_7z_copy_t *out);
/* Read `n` bytes at source offset `off` from the 7z's joined range (for copying packed data). */
fulta_arc_err_t fa_7z_copy_read(fulta_arc_t *arc, uint64_t off, void *buf, size_t n);

/* One output entry of an edit. COPY takes entry `src_index` from `src` verbatim (packed bytes copied, header
 * regenerated); ENCODE pulls `reader` and (re)compresses. `name` (UTF-8) overrides the entry's name, or is NULL to
 * keep the source name (COPY only). */
typedef struct fa_edit_item {
    bool removed;          /* the plan keeps an original in its slot and marks it; the writers never see these */
    bool is_copy;
    fulta_arc_t *src;
    size_t src_index;
    const char *name;
    fulta_arc_reader_t reader;
} fa_edit_item_t;

/* The editing writer for ZIP output (src/write/edit.c calls it). force64 forces Zip64 records. */
fulta_arc_err_t fa_write_zip_edited(const fa_edit_item_t *items, size_t count, int level, bool force64,
                                    const fulta_arc_write_options_t *opt, const fulta_arc_write_sink_t *sink);

/* The editing writer for 7z output (copy route): a non-solid 7z edited into a 7z. Untouched entries' folders are
 * copied verbatim (no re-encode); added/replaced entries become fresh one-coder folders encoded from their reader. */
fulta_arc_err_t fa_write_7z_edited(const fa_edit_item_t *items, size_t count, int level,
                                   const fulta_arc_write_options_t *opt, const fulta_arc_write_sink_t *sink);

/* The convert route for ZIP output: re-encode every item (source entries decoded via fulta_arc_extract, adds/
 * replaces pulled from their reader) into a fresh ZIP, streamed, with opt->method; used when the target format
 * differs from the source, or the source is not editable in place (solid 7z, another format). force64 forces Zip64
 * records. LZMA pulls its input, so a source entry is spilled first (`spill_hint` as for fa_write_7z_convert). */
fulta_arc_err_t fa_write_zip_convert(const fa_edit_item_t *items, size_t count, int level, bool force64,
                                     const fulta_arc_write_options_t *opt, const fulta_arc_write_sink_t *sink,
                                     const char *spill_hint);

/* The convert route for 7z output: re-encode every item into a fresh 7z. The LZMA encoder pulls its input, so each
 * entry's plaintext is spilled to a temp file (bounded memory, not bounded disk) and the encoder reads it back.
 * `spill_hint` is the output file path when writing to a file (the spill goes beside it as `<hint>.d`), or NULL to
 * place the spill in the system temp directory. */
fulta_arc_err_t fa_write_7z_convert(const fa_edit_item_t *items, size_t count, int level,
                                    const fulta_arc_write_options_t *opt, const fulta_arc_write_sink_t *sink,
                                    const char *spill_hint);

/* Split output (src/write/volumes.c). A writer's sink is a volume writer when fa_vol_of() says so; a ZIP writer then
 * keeps headers whole (fa_vol_room/fa_vol_next), records disk numbers (fa_vol_disk, fa_vol_disk_offset) and settles
 * the offset below which it patches no more (fa_vol_settle). */
typedef struct fa_vol fa_vol_t;
fulta_arc_err_t fa_vol_write(void *ctx, const void *data, size_t n);
fa_vol_t *fa_vol_of(const fulta_arc_write_sink_t *sink);
uint64_t fa_vol_room(const fa_vol_t *w);
void fa_vol_next(fa_vol_t *w);
uint32_t fa_vol_disk(const fa_vol_t *w);
uint64_t fa_vol_disk_offset(const fa_vol_t *w);
uint32_t fa_vol_count(const fa_vol_t *w);
fulta_arc_err_t fa_vol_settle(fa_vol_t *w, uint64_t off);
/* Run `body` with a volume writer over `vs` (fa_vol_run) or over files named after `path` (fa_vol_files). */
fulta_arc_err_t fa_vol_run(proven_allocator_t a, fulta_arc_format_t format, uint64_t volume_size, const fulta_arc_volume_sink_t *vs,
                           fulta_arc_err_t (*body)(void *ctx, const fulta_arc_write_sink_t *sink), void *ctx);
fulta_arc_err_t fa_vol_files(proven_allocator_t a, const char *path, fulta_arc_format_t format, uint64_t volume_size,
                             fulta_arc_err_t (*body)(void *ctx, const fulta_arc_write_sink_t *sink), void *ctx);

/* The writer's allocator for these options (the caller's fulta_arc_allocator_t, else proven's heap) and whether the
 * options' allocator is usable (not one or two of its functions set). src/write/write.c. */
proven_allocator_t fa_write_alloc(const fulta_arc_write_options_t *opt);
bool fa_write_alloc_ok(const fulta_arc_write_options_t *opt);
/* The UTC offset (seconds east) a write puts into ZIP DOS fields and takes out of MTIME_LOCAL source times (D-040);
 * fa_write_dos_ok refuses an unknown mode or an offset beyond 14 h. fa_write_mtime_utc gives a source entry's mtime
 * in UTC seconds (0 when it has none). */
int32_t fa_write_dos_offset(const fulta_arc_write_options_t *opt);
/* A name a caller may store (fulta_arc_write, and the edit routes' added and renamed entries): relative, no ".." or
 * "." part, no empty part, no control character, not a drive path. */
bool fa_write_name_ok(proven_u8str_view_t name);
bool fa_write_dos_ok(const fulta_arc_write_options_t *opt);
int64_t fa_write_mtime_utc(const fulta_arc_entry_t *e, int32_t dos_offset);

/* fulta_arc_write_file with options->volume_size set (src/write/write.c). */
fulta_arc_err_t fa_write_file_split(const char *path, fulta_arc_format_t format, const fulta_arc_write_entry_t *entries,
                                    size_t count, const fulta_arc_write_options_t *options);

/* Copy the options into `arc` (arc->alloc set to the first pick of their allocator): the name, the limits, the
 * re-bridged allocator, the budget. On failure the caller releases what was made (free_all, fa_arc_shell_free). */
fulta_arc_err_t fa_arc_setup(fulta_arc_t *arc, const fulta_arc_options_t *options);
/* Release what fa_arc_setup and fa_add_entry made in an archive object that has no reader or volumes (the stream's
 * embedded one), not the object itself. */
void fa_arc_shell_free(fulta_arc_t *arc);
void fa_free_entries(fulta_arc_t *arc);   /* the entries' strings; count = 0 (the array stays) */
/* The format whose signature `head` starts with (the readers' probes, in detection order), or UNKNOWN. */
fulta_arc_format_t fa_probe_format(const uint8_t *head, size_t n);

/* Add an entry; strings are copied. Returns the new entry or NULL (no memory). */
fa_entry_t *fa_add_entry(fulta_arc_t *arc, proven_mem_view_t raw_name, const char *utf8_name,
                         const char *method);
/* Volume `index` (0 = the first), asking the resolver when needed. */
fulta_arc_err_t fa_volume(fulta_arc_t *arc, uint32_t index, const char *name, const fulta_arc_source_t **out);
/* Ask for a password (UTF-8). attempt 0 returns the cached one if any. */
fulta_arc_err_t fa_password(fulta_arc_t *arc, uint32_t attempt, const char **out);
void fa_password_ok(fulta_arc_t *arc, const char *pw);
bool fa_cancelled(const fulta_arc_t *arc);

/* Copy a whole stream into a sink, checking the size (UINT64_MAX: unknown) and, when has_crc, the CRC-32. */
fulta_arc_err_t fa_pump(fa_stream_t *s, uint64_t size, bool has_crc, uint32_t crc, const fulta_arc_sink_t *sink,
                        fulta_arc_t *arc, bool allow_damaged);
/* Report `delta` more decoded bytes to opt.progress (also advances arc->progress_done). */
void fa_progress(fulta_arc_t *arc, uint64_t delta);
/* Decode a stored name: if its bytes are valid UTF-8 use them; else decode through opt.codepage, or, when that is
   AUTO, through opt.auto_codepage if set else `fallback`; sets *not_unicode when the code-page path was taken.
   Returns a malloc'd UTF-8 string or NULL. `unicode_flagged` true means the format marked the name UTF-8/Unicode. */
char *fa_decode_name(const fulta_arc_t *arc, proven_mem_view_t raw, bool unicode_flagged,
                     fulta_arc_codepage_t fallback, bool *not_unicode);

/* DOS date/time (local) to nanoseconds since the epoch as if UTC; FILETIME to nanoseconds since the epoch. */
int64_t fa_dos_time_ns(uint16_t date, uint16_t time);
int64_t fa_filetime_ns(uint64_t ft);

#endif
