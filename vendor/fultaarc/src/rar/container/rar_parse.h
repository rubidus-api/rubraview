/* SPDX-License-Identifier: MIT */
/* rar_parse.h - what the RAR 4 and RAR 5 header readers (rar4.c, rar5.c) share with rar.c. Internal to src/rar/. MIT.
 * Moved out of rar.c unchanged (D-070): the archive's state, the parser and the small helpers. */
#ifndef FA_RAR_PARSE_H
#define FA_RAR_PARSE_H

#include "../rar.h"
#include "../rar_codec.h"
#include "proven/hash.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

static inline uint32_t crc32_update(uint32_t crc, const uint8_t *p, size_t n) {
    return proven_crc32_update(crc, (proven_mem_view_t){.ptr = p, .size = n});
}

static inline bool ct_eq(const uint8_t *a, const uint8_t *b, size_t n) {
    uint8_t d = 0;
    for (size_t i = 0; i < n; ++i) d |= (uint8_t)(a[i] ^ b[i]);
    return d == 0;
}

static inline uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static inline uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline void wipe(void *p, size_t n) {
    volatile uint8_t *v = (volatile uint8_t*)p;
    while (n--) *v++ = 0;
}

typedef struct key30 { uint8_t salt[8]; bool has_salt; uint8_t key[16], iv[16]; } key30_t;
typedef struct key50 { uint8_t salt[16]; uint8_t lg2; uint8_t key[32], hash_key[32], check[8]; } key50_t;

typedef struct rar_state {
    proven_allocator_t alloc;      /* this state, the parse buffers and the codec objects live here (D-038) */
    void *unpack;
    size_t next;                   /* the entry a solid stream continues with; SIZE_MAX when none */
    bool have_password;
    uint8_t pwd8[512];  size_t pwd8_len;
    uint8_t pwd16[256]; size_t pwd16_len;
    key30_t k30[4]; size_t k30_count, k30_next;
    key50_t k50[4]; size_t k50_count, k50_next;
    atomic_bool cancel;
    _Atomic uint64_t done, total;
} rar_state_t;

typedef struct vec { void *data; size_t count, cap, elem; proven_allocator_t alloc; } vec_t;

typedef struct parser {
    proven_arena_t *arena;
    rar_state_t *st;
    const fa_rar_volume_t *vols;
    size_t vol_count;
    vec_t entries, pieces;
    long pending;                  /* the entry whose next part is due, or -1 */
    bool rar5, solid, headers_encrypted, is_volume, new_numbering;
    bool av_announced;   /* RAR 4 main header flag 0x0020: authenticity information present */
    bool password_given;
    uint8_t hkey[32];              /* RAR 5 header key of the current volume */
    uint8_t *buf; size_t cap;      /* one header, decrypted */
} parser_t;

typedef enum perr { P_OK = 0, P_END, P_CORRUPT, P_ENCRYPTED, P_BAD_PASSWORD, P_NO_CODEC, P_MEMORY } perr_t;

/* A file part, after its header is parsed. `cont` is a part that continues one before it. */
typedef struct part {
    proven_u8str_view_t name;                  /* raw, for matching parts */
    bool before, after;
    uint64_t data_off, data_size;
    uint32_t crc; bool has_crc;
    uint8_t hash[32]; bool has_hash;
    uint8_t mac_salt[16]; uint8_t mac_lg2; bool mac_set;
} part_t;

/* a RAR 5 header being read */
typedef struct rd5 { const uint8_t *p; size_t n, at; bool bad; } rd5_t;

static inline uint64_t vint(rd5_t *r) {
    uint64_t v = 0;
    for (int i = 0; i < 10; ++i) {
        if (r->at >= r->n) { r->bad = true; return 0; }
        uint8_t b = r->p[r->at++];
        v |= (uint64_t)(b & 0x7F) << (7 * i);
        if (!(b & 0x80)) return v;
    }
    r->bad = true;
    return 0;
}

/* rar.c */
const key30_t *fa_rarp_keys30(rar_state_t *st, const uint8_t *salt);
const key50_t *fa_rarp_keys50(rar_state_t *st, const uint8_t salt[16], uint8_t lg2);
bool fa_rarp_reserve(parser_t *p, size_t n);
proven_u8str_view_t fa_rarp_arena_copy(proven_arena_t *arena, const void *src, size_t n);
perr_t fa_rarp_take_part(parser_t *p, uint32_t vol, const part_t *pt, const fa_rar_entry_t *proto, bool skip);

/* rar4.c, rar5.c: one volume's headers, from the signature at `start` */
perr_t fa_rar4_volume(parser_t *p, uint32_t vol, size_t start, bool *more);
perr_t fa_rar5_volume(parser_t *p, uint32_t vol, size_t start, bool *more);

#endif
