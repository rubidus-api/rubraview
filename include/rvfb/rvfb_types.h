#ifndef RVFB_TYPES_H
#define RVFB_TYPES_H

/*
 * Core value types, virtual-place identifiers, and allocation/format helpers for
 * the standalone reusable file browser module (`rvfb`). Depends ONLY on `proven`.
 */

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "proven/allocator.h"
#include "proven/arena.h"
#include "proven/error.h"
#include "proven/fmt.h"
#include "proven/heap.h"
#include "proven/u8str.h"
#include "proven_sys_mem.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RVFB_PLACE_PC      "::pc"
#define RVFB_PLACE_RECENT  "::recent"
#define RVFB_PLACE_DESKTOP "::desktop"

#define RVFB_NO_INDEX      ((size_t)-1)
#define RVFB_MAX_CRUMBS    32
#define RVFB_HIST_MAX      32
#define RVFB_FILTER_MAX    256
#define RVFB_PATH_MAX      1024

typedef enum rvfb_known_dir {
    RVFB_DIR_HOME = 0,
    RVFB_DIR_DESKTOP,
    RVFB_DIR_DOCUMENTS,
    RVFB_DIR_DOWNLOADS,
    RVFB_DIR_PICTURES,
    RVFB_DIR_VIDEOS,
    RVFB_DIR_MUSIC,
    RVFB_DIR_CONFIG,
    RVFB_DIR_CACHE,
    RVFB_DIR_COUNT
} rvfb_known_dir_t;

typedef struct rvfb_entry {
    proven_u8str_view_t name;
    proven_u8str_view_t path;
    uint64_t            size_bytes;
    int64_t             mtime;
    int64_t             ctime;
    bool                is_dir;
    bool                is_symlink;
    bool                is_remote;
    uint32_t            user_flags;
} rvfb_entry_t;

typedef struct rvfb_listing {
    rvfb_entry_t *entries;
    size_t        count;
} rvfb_listing_t;

typedef enum rvfb_sort_key {
    RVFB_SORT_NAME = 0,
    RVFB_SORT_TYPE,
    RVFB_SORT_SIZE,
    RVFB_SORT_CREATED,
    RVFB_SORT_MODIFIED,
    RVFB_SORT_COUNT
} rvfb_sort_key_t;

typedef enum rvfb_pick_mode {
    RVFB_PICK_SINGLE = 0,
    RVFB_PICK_INDIVIDUAL,
    RVFB_PICK_RANGE
} rvfb_pick_mode_t;

typedef enum rvfb_err {
    RVFB_OK = 0,
    RVFB_ERR_INVALID,
    RVFB_ERR_NOMEM,
    RVFB_ERR_NOT_FOUND,
    RVFB_ERR_EXISTS,
    RVFB_ERR_DENIED,
    RVFB_ERR_IO,
    RVFB_ERR_CANCELLED,
    RVFB_ERR_UNSUPPORTED,
    RVFB_ERR_NO_SPACE
} rvfb_err_t;

typedef enum rvfb_clash_policy {
    RVFB_CLASH_FAIL = 0,
    RVFB_CLASH_SKIP,
    RVFB_CLASH_OVERWRITE,
    RVFB_CLASH_RENAME_FREE
} rvfb_clash_policy_t;

typedef struct rvfb_ops_summary {
    size_t     succeeded;
    size_t     skipped;
    size_t     failed;
    rvfb_err_t last_err;
    size_t     links_left_out;   /* links inside a copied folder the system would not make */
} rvfb_ops_summary_t;

static inline int rvfb_fmt_len(proven_fmt_result_t r) {
    if (!proven_is_ok(r.err) && r.err != PROVEN_ERR_OUT_OF_BOUNDS) return -1;
    return r.required <= (proven_size_t)INT_MAX ? (int)r.required : -1;
}

/* RV-396: rvfb's one way to proven's formatter; `buf` always ends in a NUL (cap 0 only measures). */
static inline int rvfb_fmt_args(char *buf, proven_size_t cap, const char *fmt, const proven_arg_t *args, proven_size_t count) {
    if (!buf || cap == 0) return rvfb_fmt_len(proven_fmt_to_v2_internal(buf, cap, fmt, args, count));
    proven_fmt_result_t r = proven_fmt_to_v2_internal(buf, cap - 1, fmt, args, count);   /* the last byte is the NUL's */
    int n = rvfb_fmt_len(r);
    buf[n >= 0 && r.written < cap ? r.written : 0] = 0;
    return n;
}

#define rvfb_fmt(buf, cap, fmt, ...) \
    rvfb_fmt_args((char *)(buf), (cap), (fmt), \
                  ((const proven_arg_t[]){ proven_arg_none() __VA_OPT__(,) __VA_ARGS__ }), \
                  (sizeof((proven_arg_t[]){ proven_arg_none() __VA_OPT__(,) __VA_ARGS__ }) / sizeof(proven_arg_t)))

static inline proven_result_mem_mut_t rvfb_arena_array(proven_arena_t *arena, size_t count, size_t elem_size) {
    if (!arena || elem_size == 0) return (proven_result_mem_mut_t){ .err = PROVEN_ERR_INVALID_ARG };
    if (count == 0) count = 1;
    if (count > SIZE_MAX / elem_size) return (proven_result_mem_mut_t){ .err = PROVEN_ERR_OUT_OF_BOUNDS };
    return proven_arena_alloc_aligned(arena, count * elem_size, _Alignof(max_align_t));
}

static inline proven_allocator_t rvfb_resolve_allocator(proven_allocator_t alloc) {
    if (proven_alloc_is_valid(alloc)) return alloc;
    return proven_heap_allocator();
}

static inline void *rvfb_alloc(proven_allocator_t alloc, size_t size) {
    if (size == 0) return NULL;
    proven_result_mem_mut_t r = alloc.alloc_fn(alloc.ctx, size, _Alignof(max_align_t));
    return proven_is_ok(r.err) ? (void *)r.value.ptr : NULL;
}

static inline void *rvfb_alloc_zero(proven_allocator_t alloc, size_t count, size_t elem_size) {
    if (elem_size == 0) return NULL;
    if (count == 0) count = 1;
    if (count > SIZE_MAX / elem_size) return NULL;
    size_t total = count * elem_size;
    void *p = rvfb_alloc(alloc, total);
    if (p) proven_sys_mem_zero(p, total);
    return p;
}

static inline void rvfb_free(proven_allocator_t alloc, void *ptr) {
    if (ptr && alloc.free_fn) alloc.free_fn(alloc.ctx, ptr);
}

#ifdef __cplusplus
}
#endif

#endif /* RVFB_TYPES_H */
