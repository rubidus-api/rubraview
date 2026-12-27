/* SPDX-License-Identifier: MIT */
/*
 * CBR / RAR archives: headers, volumes, passwords, and reading an entry through the codec
 * (rar_codec.h). Written from rar-decompression.md (sections 1-6, 13, 14) in the
 * rar-decoder clean-room session; CRC-32 as ISO 3309 describes it. MIT, like the rest of Rubraview.
 */
#include "rar.h"
#include "core/fa_once.h"
#include "rar_codec.h"
#include "container/rar_parse.h"

/* ------------------------------------------------------------------ */
/* the registered codec */

static const fa_rar_codec_t *g_codec;

void fa_rar_set_codec(const struct fa_rar_codec *codec) {
    g_codec = (codec && codec->version == FA_RAR_CODEC_VERSION) ? codec : NULL;
}

const struct fa_rar_codec *fa_rar_codec(void) { return g_codec; }

/* ------------------------------------------------------------------ */
/* small helpers */

static const uint8_t SIG4[7] = { 0x52, 0x61, 0x72, 0x21, 0x1A, 0x07, 0x00 };
static const uint8_t SIG5[8] = { 0x52, 0x61, 0x72, 0x21, 0x1A, 0x07, 0x01, 0x00 };

/* Spec 1: the signature at any offset in the first MiB. Returns 4, 5 or 0. */
static int find_signature(const uint8_t *data, size_t size, size_t *at) {
    size_t limit = size < (1u << 20) ? size : (1u << 20);
    for (size_t i = 0; i < limit && i + 7 <= size; ++i) {
        if (data[i] != 0x52) continue;
        if (i + 8 <= size && memcmp(data + i, SIG5, 8) == 0) { *at = i; return 5; }
        if (memcmp(data + i, SIG4, 7) == 0) { *at = i; return 4; }
    }
    return 0;
}

bool fa_rar_is_rar(const uint8_t *data, size_t size) {
    size_t at;
    return data && find_signature(data, size, &at) != 0;
}

/* ------------------------------------------------------------------ */
/* the archive's heap state */

static void state_free(rar_state_t *st) {
    if (!st) return;
    if (st->unpack && g_codec) g_codec->unpack_destroy(st->unpack);
    proven_allocator_t a = st->alloc;   /* the wipe below clears it */
    wipe(st, sizeof(*st));
    fa_release(a, st);
}

/* Spec 6.1.1 / 6.2.1 / 14: the password as UTF-8 and as UTF-16LE, 128 characters at most. */
static void state_set_password(rar_state_t *st, proven_u8str_view_t pw) {
    size_t i = 0, chars = 0, n8 = 0, n16 = 0;
    const uint8_t *s = (const uint8_t*)pw.ptr;
    while (i < pw.size && chars < 128) {
        uint32_t cp = s[i];
        size_t len = 1;
        if (cp >= 0xF0 && i + 3 < pw.size) { cp = (cp & 7) << 18 | (s[i + 1] & 0x3Fu) << 12 | (s[i + 2] & 0x3Fu) << 6 | (s[i + 3] & 0x3Fu); len = 4; }
        else if (cp >= 0xE0 && i + 2 < pw.size) { cp = (cp & 15) << 12 | (s[i + 1] & 0x3Fu) << 6 | (s[i + 2] & 0x3Fu); len = 3; }
        else if (cp >= 0xC0 && i + 1 < pw.size) { cp = (cp & 31) << 6 | (s[i + 1] & 0x3Fu); len = 2; }
        if (n8 + len > sizeof(st->pwd8) || n16 + 4 > sizeof(st->pwd16)) break;
        memcpy(st->pwd8 + n8, s + i, len);
        n8 += len;
        if (cp >= 0x10000) {
            uint32_t v = cp - 0x10000, hi = 0xD800 + (v >> 10), lo = 0xDC00 + (v & 0x3FF);
            st->pwd16[n16++] = (uint8_t)hi; st->pwd16[n16++] = (uint8_t)(hi >> 8);
            st->pwd16[n16++] = (uint8_t)lo; st->pwd16[n16++] = (uint8_t)(lo >> 8);
        } else {
            st->pwd16[n16++] = (uint8_t)cp; st->pwd16[n16++] = (uint8_t)(cp >> 8);
        }
        i += len;
        chars++;
    }
    st->pwd8_len = n8;
    st->pwd16_len = n16;
    st->have_password = true;
    st->k30_count = st->k50_count = 0;
}

static void state_clear_password(rar_state_t *st) {
    wipe(st->pwd8, sizeof(st->pwd8));
    wipe(st->pwd16, sizeof(st->pwd16));
    wipe(st->k30, sizeof(st->k30));
    wipe(st->k50, sizeof(st->k50));
    st->pwd8_len = st->pwd16_len = 0;
    st->k30_count = st->k50_count = 0;
    st->have_password = false;
}

/* Key derivations are slow by design: the last four are kept (spec 6.1.1). */
const key30_t *fa_rarp_keys30(rar_state_t *st, const uint8_t *salt) {
    for (size_t i = 0; i < st->k30_count; ++i) {
        const key30_t *k = &st->k30[i];
        if (k->has_salt == (salt != NULL) && (!salt || memcmp(k->salt, salt, 8) == 0)) return k;
    }
    key30_t *k = &st->k30[st->k30_next];
    st->k30_next = (st->k30_next + 1) % 4;
    if (st->k30_count < 4) st->k30_count++;
    k->has_salt = salt != NULL;
    if (salt) memcpy(k->salt, salt, 8);
    g_codec->kdf30(st->pwd16, st->pwd16_len, salt, k->key, k->iv);
    return k;
}

const key50_t *fa_rarp_keys50(rar_state_t *st, const uint8_t salt[16], uint8_t lg2) {
    for (size_t i = 0; i < st->k50_count; ++i) {
        const key50_t *k = &st->k50[i];
        if (k->lg2 == lg2 && memcmp(k->salt, salt, 16) == 0) return k;
    }
    key50_t tmp;
    memcpy(tmp.salt, salt, 16);
    tmp.lg2 = lg2;
    if (!g_codec->kdf50(st->pwd8, st->pwd8_len, salt, lg2, tmp.key, tmp.hash_key, tmp.check)) return NULL;
    key50_t *k = &st->k50[st->k50_next];
    st->k50_next = (st->k50_next + 1) % 4;
    if (st->k50_count < 4) st->k50_count++;
    *k = tmp;
    wipe(&tmp, sizeof(tmp));
    return k;
}

/* ------------------------------------------------------------------ */
/* growable arrays while parsing */

static void *vec_push(vec_t *v) {
    if (v->count == v->cap) {
        size_t cap = v->cap ? v->cap * 2 : 16;
        void *d = fa_resize(v->alloc, v->data, v->cap * v->elem, cap * v->elem);
        if (!d) return NULL;
        v->data = d;
        v->cap = cap;
    }
    void *slot = (uint8_t*)v->data + v->count * v->elem;
    memset(slot, 0, v->elem);
    v->count++;
    return slot;
}

/* ------------------------------------------------------------------ */
/* parsing */

bool fa_rarp_reserve(parser_t *p, size_t n) {
    if (n <= p->cap) return true;
    size_t cap = p->cap ? p->cap : 256;
    while (cap < n) cap *= 2;
    uint8_t *b = fa_resize(p->st->alloc, p->buf, p->cap, cap);
    if (!b) return false;
    p->buf = b;
    p->cap = cap;
    return true;
}

proven_u8str_view_t fa_rarp_arena_copy(proven_arena_t *arena, const void *src, size_t n) {
    proven_result_mem_mut_t r = proven_arena_alloc(arena, n + 1);
    if (!proven_is_ok(r.err)) return (proven_u8str_view_t){ .ptr = NULL, .size = 0 };
    if (n) memcpy(r.value.ptr, src, n);
    r.value.ptr[n] = 0;
    return (proven_u8str_view_t){ .ptr = r.value.ptr, .size = n };
}

static fa_rar_entry_t *entry_at(parser_t *p, long i) {
    return &((fa_rar_entry_t*)p->entries.data)[i];
}

static bool add_piece(parser_t *p, fa_rar_entry_t *e, uint32_t vol, uint64_t off, uint64_t size) {
    fa_rar_piece_t *pc = (fa_rar_piece_t*)vec_push(&p->pieces);
    if (!pc) return false;
    pc->volume = vol;
    pc->offset = off;
    pc->size = size;
    e->piece_count++;
    return true;
}

perr_t fa_rarp_take_part(parser_t *p, uint32_t vol, const part_t *pt, const fa_rar_entry_t *proto, bool skip) {
    if (skip) return P_OK;   /* directories and links */
    if (pt->before) {
        if (p->pending < 0) return P_OK;   /* the rest of a file that began in a volume not opened */
        fa_rar_entry_t *e = entry_at(p, p->pending);
        if (!proven_u8str_view_eq(e->name, pt->name)) {
            e->split = true;               /* "mismatch of file parts" (spec 4.2) */
            p->pending = -1;
            return P_OK;
        }
        if (!add_piece(p, e, vol, pt->data_off, pt->data_size)) return P_MEMORY;
        e->packed_size += pt->data_size;
        if (!pt->after) {
            e->crc32 = pt->crc; e->has_crc = pt->has_crc;
            memcpy(e->hash, pt->hash, 32); e->has_hash = pt->has_hash;
            if (pt->mac_set) { memcpy(e->mac_salt, pt->mac_salt, 16); e->mac_lg2 = pt->mac_lg2; }
            p->pending = -1;
        }
        return P_OK;
    }
    if (p->pending >= 0) { entry_at(p, p->pending)->split = true; p->pending = -1; }
    fa_rar_entry_t *e = (fa_rar_entry_t*)vec_push(&p->entries);
    if (!e) return P_MEMORY;
    *e = *proto;
    e->first_piece = (uint32_t)p->pieces.count;
    e->piece_count = 0;
    e->data_offset = pt->data_off;
    e->packed_size = pt->data_size;
    if (!add_piece(p, e, vol, pt->data_off, pt->data_size)) return P_MEMORY;
    if (pt->after) p->pending = (long)(p->entries.count - 1);
    else {
        e->crc32 = pt->crc; e->has_crc = pt->has_crc;
        memcpy(e->hash, pt->hash, 32); e->has_hash = pt->has_hash;
    }
    return P_OK;
}

/* ---- the whole set ---- */

static fa_rar_err_t perr_map(perr_t e) {
    switch (e) {
    case P_OK: case P_END: return FA_RAR_OK;
    case P_ENCRYPTED: return FA_RAR_ERR_ENCRYPTED;
    case P_BAD_PASSWORD: return FA_RAR_ERR_BAD_PASSWORD;
    case P_NO_CODEC: return FA_RAR_ERR_NO_CODEC;
    case P_MEMORY: return FA_RAR_ERR_OUT_OF_MEMORY;
    default: return FA_RAR_ERR_CORRUPT;
    }
}

fa_rar_result_t fa_rar_open_volumes(proven_allocator_t alloc, proven_arena_t *arena, const fa_rar_volume_t *volumes,
                                                  size_t volume_count, proven_u8str_view_t password) {
    fa_rar_result_t out = { .err = FA_RAR_ERR_NOT_A_RAR };
    if (!arena || !volumes || volume_count == 0 || !volumes[0].data) return out;
    size_t start;
    int fmt = find_signature(volumes[0].data, volumes[0].size, &start);
    if (fmt == 0) return out;

    parser_t p = { .arena = arena, .vols = volumes, .vol_count = volume_count, .pending = -1 };
    p.entries.elem = sizeof(fa_rar_entry_t);
    p.pieces.elem = sizeof(fa_rar_piece_t);
    p.entries.alloc = p.pieces.alloc = alloc;
    p.rar5 = fmt == 5;
    p.st = fa_zalloc(alloc, 1, sizeof(rar_state_t));
    if (!p.st) { out.err = FA_RAR_ERR_OUT_OF_MEMORY; return out; }
    p.st->alloc = alloc;
    p.st->next = SIZE_MAX;
    if (password.size > 0) { state_set_password(p.st, password); p.password_given = true; }

    perr_t err = P_OK;
    size_t used = 0;
    for (size_t v = 0; v < volume_count; ++v) {
        size_t vstart = start;
        if (v > 0) {
            if (!volumes[v].data || find_signature(volumes[v].data, volumes[v].size, &vstart) != fmt) break;
        }
        bool more = false;
        perr_t e = p.rar5 ? fa_rar5_volume(&p, (uint32_t)v, vstart, &more) : fa_rar4_volume(&p, (uint32_t)v, vstart, &more);
        if (e != P_END && e != P_OK) {
            if (v == 0 || e == P_MEMORY) { err = e; break; }
            break;   /* a later volume that does not read: what is in it is missing */
        }
        used = v + 1;
        if (v == 0 && !p.is_volume) break;
        if (!more && p.pending < 0) break;
    }
    if (err == P_OK && p.pending >= 0) entry_at(&p, p.pending)->split = true;
    if (err != P_OK) {
        out.err = perr_map(err);
        if (out.err == FA_RAR_OK) out.err = FA_RAR_ERR_CORRUPT;
        goto fail;
    }
    (void)used;

    fa_rar_archive_t *a = &out.value;
    a->data = volumes[0].data;
    a->size = volumes[0].size;
    proven_result_mem_mut_t vr = fa_rar_arena_alloc_array(arena, volume_count, sizeof(fa_rar_volume_t));
    proven_result_mem_mut_t er = fa_rar_arena_alloc_array(arena, p.entries.count + 1, sizeof(fa_rar_entry_t));
    proven_result_mem_mut_t pr = fa_rar_arena_alloc_array(arena, p.pieces.count + 1, sizeof(fa_rar_piece_t));
    if (!proven_is_ok(vr.err) || !proven_is_ok(er.err) || !proven_is_ok(pr.err)) { out.err = FA_RAR_ERR_OUT_OF_MEMORY; goto fail; }
    memcpy(vr.value.ptr, volumes, volume_count * sizeof(fa_rar_volume_t));
    if (p.entries.count) memcpy(er.value.ptr, p.entries.data, p.entries.count * sizeof(fa_rar_entry_t));
    if (p.pieces.count) memcpy(pr.value.ptr, p.pieces.data, p.pieces.count * sizeof(fa_rar_piece_t));
    a->volumes = (const fa_rar_volume_t*)(void*)vr.value.ptr;
    a->volume_count = volume_count;
    a->entries = (fa_rar_entry_t*)(void*)er.value.ptr;
    a->entry_count = p.entries.count;
    a->pieces = (fa_rar_piece_t*)(void*)pr.value.ptr;
    a->piece_count = p.pieces.count;
    a->rar5 = p.rar5;
    a->solid_archive = p.solid;
    /* RAR 1.5 marks a solid archive in its main header only: every compressed file after the first
       continues the stream (rar15.md 2, 6.3). */
    if (!p.rar5 && p.solid) {
        bool first = true;
        for (size_t i = 0; i < a->entry_count; ++i) {
            fa_rar_entry_t *e = &a->entries[i];
            if (e->method != 15) continue;
            if (!first) e->solid = true;
            first = false;
        }
    }
    a->headers_encrypted = p.headers_encrypted;
    a->is_volume = p.is_volume;
    a->new_numbering = p.rar5 || p.new_numbering;
    /* Headers that opened with the password prove it (RAR 4: their CRCs; RAR 5: the check value). */
    if (!p.headers_encrypted && p.st->have_password) state_clear_password(p.st);
    a->state = p.st;
    for (size_t i = 0; i < a->entry_count; ++i) {
        if (a->entries[i].first_piece + a->entries[i].piece_count > a->piece_count) a->entries[i].split = true;
    }
    fa_release(alloc, p.entries.data);
    fa_release(alloc, p.pieces.data);
    fa_release(alloc, p.buf);
    out.err = FA_RAR_OK;
    return out;

fail:
    fa_release(alloc, p.entries.data);
    fa_release(alloc, p.pieces.data);
    fa_release(alloc, p.buf);
    state_free(p.st);
    out.value = (fa_rar_archive_t){0};
    return out;
}

fa_rar_result_t fa_rar_open(proven_allocator_t alloc, proven_arena_t *arena, const uint8_t *data, size_t size) {
    fa_rar_volume_t one = { .data = data, .size = size };
    return fa_rar_open_volumes(alloc, arena, &one, 1, PROVEN_LIT(""));
}

void fa_rar_close(fa_rar_archive_t *archive) {
    if (!archive) return;
    state_free((rar_state_t*)archive->state);
    archive->state = NULL;
}

/* ------------------------------------------------------------------ */
/* questions about entries */

bool fa_rar_needs_codec(const fa_rar_archive_t *archive, size_t index) {
    if (!archive || index >= archive->entry_count) return false;
    const fa_rar_entry_t *e = &archive->entries[index];
    return !g_codec && (e->method != 0 || e->encrypted);
}

bool fa_rar_needs_password(const fa_rar_archive_t *archive) {
    if (!archive || !archive->state) return false;
    const rar_state_t *st = (const rar_state_t*)archive->state;
    if (st->have_password) return false;
    for (size_t i = 0; i < archive->entry_count; ++i) {
        const fa_rar_entry_t *e = &archive->entries[i];
        if (e->encrypted && e->crypt != FA_RAR_CRYPT_OLD) return true;
    }
    return false;
}

/* The entries decoded before `index` when it is read now (spec 7.5): from the start of its solid chain,
   or on from where the decoder stopped. */
static size_t chain_start(const fa_rar_archive_t *a, size_t index) {
    size_t s = index;
    while (a->entries[s].solid && a->entries[s].method != 0) {
        size_t q = s;
        while (q > 0 && a->entries[q - 1].method == 0) q--;
        if (q == 0) break;
        s = q - 1;
    }
    return s;
}

static size_t read_from(const fa_rar_archive_t *a, size_t index) {
    if (a->entries[index].method == 0) return index;
    const rar_state_t *st = (const rar_state_t*)a->state;
    size_t s = chain_start(a, index);
    if (st && st->next != SIZE_MAX && st->next > s && st->next <= index) return st->next;
    return s;
}

uint64_t fa_rar_read_cost(const fa_rar_archive_t *archive, size_t index) {
    if (!archive || !archive->state || index >= archive->entry_count) return 0;
    uint64_t cost = 0;
    for (size_t i = read_from(archive, index); i <= index; ++i) {
        const fa_rar_entry_t *e = &archive->entries[i];
        if (i != index && e->method == 0) continue;
        cost += e->size == FA_RAR_SIZE_UNKNOWN ? e->packed_size : e->size;
    }
    return cost;
}

void fa_rar_cancel(fa_rar_archive_t *archive, bool cancel) {
    if (archive && archive->state) atomic_store(&((rar_state_t*)archive->state)->cancel, cancel);
}

void fa_rar_progress(const fa_rar_archive_t *archive, uint64_t *out_done, uint64_t *out_total) {
    uint64_t done = 0, total = 0;
    if (archive && archive->state) {
        rar_state_t *st = (rar_state_t*)archive->state;
        done = atomic_load(&st->done);
        total = atomic_load(&st->total);
    }
    if (out_done) *out_done = done;
    if (out_total) *out_total = total;
}

/* ------------------------------------------------------------------ */
/* reading */

typedef struct src {
    const fa_rar_archive_t *a;
    const fa_rar_entry_t *e;
    uint32_t piece;
    uint64_t off;
    void *aes;
    rar_state_t *st;
} src_t;

static size_t src_raw(src_t *s, uint8_t *buf, size_t cap) {
    size_t got = 0;
    while (got < cap && s->piece < s->e->piece_count) {
        const fa_rar_piece_t *pc = &s->a->pieces[s->e->first_piece + s->piece];
        const fa_rar_volume_t *v = &s->a->volumes[pc->volume];
        uint64_t avail = pc->size - s->off;
        if (pc->offset > v->size || pc->size > v->size - pc->offset) avail = 0;   /* checked when opened; never trusted */
        if (avail == 0) { s->piece++; s->off = 0; continue; }
        size_t n = cap - got < avail ? cap - got : (size_t)avail;
        memcpy(buf + got, v->data + pc->offset + s->off, n);
        got += n;
        s->off += n;
    }
    return got;
}

static size_t src_read(void *ctx, uint8_t *buf, size_t cap) {
    src_t *s = (src_t*)ctx;
    if (atomic_load(&s->st->cancel)) return 0;
    if (!s->aes) return src_raw(s, buf, cap);
    cap &= ~(size_t)15;   /* one CBC chain over all the parts (spec 4.2) */
    size_t got = src_raw(s, buf, cap);
    got &= ~(size_t)15;
    g_codec->aes_decrypt(s->aes, buf, got);
    return got;
}

typedef struct sink {
    rar_state_t *st;
    uint32_t crc;
    void *b2;
    uint64_t written, limit;
    fa_rar_write_fn write;
    void *ctx;
    bool stopped;
} sink_t;

static bool sink_write(void *ctx, const uint8_t *data, size_t size) {
    sink_t *k = (sink_t*)ctx;
    if (atomic_load(&k->st->cancel)) { k->stopped = true; return false; }
    if (k->limit != FA_RAR_SIZE_UNKNOWN && size > k->limit - k->written) size = (size_t)(k->limit - k->written);
    k->crc = crc32_update(k->crc, data, size);
    if (k->b2) g_codec->blake2sp_update(k->b2, data, size);
    k->written += size;
    atomic_fetch_add(&k->st->done, size);
    if (k->write && size && !k->write(k->ctx, data, size)) { k->stopped = true; return false; }
    return true;
}

static fa_rar_err_t map_unpack(fa_rar_unpack_status_t s) {
    switch (s) {
    case FA_RAR_UNPACK_OK: return FA_RAR_OK;
    case FA_RAR_UNPACK_UNSUPPORTED: return FA_RAR_ERR_UNSUPPORTED;
    case FA_RAR_UNPACK_TOO_LARGE: return FA_RAR_ERR_TOO_LARGE;
    case FA_RAR_UNPACK_NO_MEMORY: return FA_RAR_ERR_OUT_OF_MEMORY;
    case FA_RAR_UNPACK_STOPPED: return FA_RAR_ERR_CANCELLED;
    default: return FA_RAR_ERR_CORRUPT_STREAM;
    }
}

/* What makes an entry unreadable before any byte of it is touched. */
static fa_rar_err_t entry_check(const fa_rar_archive_t *a, const fa_rar_entry_t *e) {
    const rar_state_t *st = (const rar_state_t*)a->state;
    if (e->split) return FA_RAR_ERR_MISSING_VOLUME;
    if (e->crypt == FA_RAR_CRYPT_OLD) return FA_RAR_ERR_UNSUPPORTED;
    if ((e->method != 0 || e->encrypted) && !g_codec) return FA_RAR_ERR_NO_CODEC;
    if (e->method != 0 && e->method != 15 && e->method != 20 && e->method != 26 && e->method != 29 && e->method != 50 && e->method != 70)
        return FA_RAR_ERR_UNSUPPORTED;   /* RAR 1.5 (spec 2.4) and the unknown */
    if (g_codec && e->method != 0 && e->dict_size > g_codec->max_dict) return FA_RAR_ERR_TOO_LARGE;
    if (e->encrypted && !st->have_password) return FA_RAR_ERR_ENCRYPTED;
    return FA_RAR_OK;
}

/* One entry, its decoder state continued (`solid`) or not, into `write` (NULL: discarded).
   Checks its CRC / BLAKE2sp. */
static fa_rar_err_t extract_one(fa_rar_archive_t *a, size_t index, bool check,
                                       fa_rar_write_fn write, void *ctx) {
    rar_state_t *st = (rar_state_t*)a->state;
    const fa_rar_entry_t *e = &a->entries[index];
    fa_rar_err_t err = entry_check(a, e);
    if (err != FA_RAR_OK) return err;

    src_t src = { .a = a, .e = e, .st = st };
    uint8_t hash_key[32];
    bool have_hash_key = false;
    if (e->encrypted) {
        if (e->crypt == FA_RAR_CRYPT_30) {
            const key30_t *k = fa_rarp_keys30(st, e->salt_set ? e->salt : NULL);
            src.aes = g_codec->aes_create(st->alloc, k->key, 128, k->iv);
        } else {
            const key50_t *k = fa_rarp_keys50(st, e->salt, e->lg2_count);
            if (!k) return FA_RAR_ERR_UNSUPPORTED;
            if (e->psw_check_set && !ct_eq(k->check, e->psw_check, 8)) {
                uint8_t sum[32];
                g_codec->sha256(e->psw_check, 8, sum);
                if (ct_eq(sum, e->psw_check_sum, 4)) return FA_RAR_ERR_BAD_PASSWORD;
            }
            src.aes = g_codec->aes_create(st->alloc, k->key, 256, e->iv);
            const key50_t *m = memcmp(e->mac_salt, e->salt, 16) == 0 && e->mac_lg2 == e->lg2_count
                                   ? k : fa_rarp_keys50(st, e->mac_salt, e->mac_lg2);
            if (m) { memcpy(hash_key, m->hash_key, 32); have_hash_key = true; }
        }
        if (!src.aes) return FA_RAR_ERR_OUT_OF_MEMORY;
    }

    sink_t sink = { .st = st, .limit = e->size, .write = write, .ctx = ctx };
    if (check && e->has_hash && g_codec) sink.b2 = g_codec->blake2sp_create(st->alloc);

    if (e->method == 0) {
        uint8_t buf[65536];
        err = FA_RAR_OK;
        for (;;) {
            if (e->size != FA_RAR_SIZE_UNKNOWN && sink.written >= e->size) break;
            size_t n = src_read(&src, buf, sizeof(buf));
            if (atomic_load(&st->cancel)) { err = FA_RAR_ERR_CANCELLED; break; }
            if (n == 0) {
                if (e->size != FA_RAR_SIZE_UNKNOWN) err = FA_RAR_ERR_CORRUPT_STREAM;
                break;
            }
            if (!sink_write(&sink, buf, n)) { err = FA_RAR_ERR_CANCELLED; break; }
        }
    } else {
        if (!st->unpack) st->unpack = g_codec->unpack_create(st->alloc);
        if (!st->unpack) err = FA_RAR_ERR_OUT_OF_MEMORY;
        else {
            /* Spec 7.5: in a solid archive the stream runs to its end; so too when the next file says it continues. */
            size_t nx = index + 1;
            while (nx < a->entry_count && a->entries[nx].method == 0) nx++;
            bool drain = a->solid_archive || (nx < a->entry_count && a->entries[nx].solid);
            fa_rar_unpack_params_t prm = {
                .method = e->method, .solid = e->solid && st->next == index, .drain = drain,
                .dict_size = e->dict_size, .dest_size = e->size,
            };
            st->next = SIZE_MAX;
            fa_rar_unpack_status_t us = g_codec->unpack_file(st->unpack, &prm, src_read, &src, sink_write, &sink);
            err = map_unpack(us);
            if (err == FA_RAR_ERR_CANCELLED && !atomic_load(&st->cancel) && !sink.stopped) err = FA_RAR_ERR_CORRUPT_STREAM;
            if (atomic_load(&st->cancel)) err = FA_RAR_ERR_CANCELLED;
            if (err == FA_RAR_OK) st->next = nx;   /* stored files between do not touch the stream */
            if (err == FA_RAR_OK && e->size != FA_RAR_SIZE_UNKNOWN && sink.written != e->size)
                err = FA_RAR_ERR_CORRUPT_STREAM;
        }
    }
    if (src.aes) g_codec->aes_destroy(src.aes);

    uint8_t digest[32];
    if (sink.b2) g_codec->blake2sp_final(sink.b2, digest);
    if (err == FA_RAR_OK && check) {
        bool mac = e->hash_mac && have_hash_key;
        if (e->has_crc) {
            uint32_t want = mac ? g_codec->crc_to_mac(sink.crc, hash_key) : sink.crc;
            if (want != e->crc32) err = FA_RAR_ERR_CORRUPT_STREAM;
        }
        if (sink.b2) {
            uint8_t m[32];
            if (mac) g_codec->hmac_sha256(hash_key, 32, digest, 32, m);
            if (!ct_eq(mac ? m : digest, e->hash, 32)) err = FA_RAR_ERR_CORRUPT_STREAM;
        }
    }
    wipe(hash_key, sizeof(hash_key));
    if (err != FA_RAR_OK && e->method != 0) st->next = SIZE_MAX;
    return err;
}

fa_rar_err_t fa_rar_extract(fa_rar_archive_t *archive, size_t index,
                                          fa_rar_write_fn write, void *ctx) {
    if (!archive || !archive->state || index >= archive->entry_count) return FA_RAR_ERR_BAD_INDEX;
    rar_state_t *st = (rar_state_t*)archive->state;
    if (atomic_load(&st->cancel)) return FA_RAR_ERR_CANCELLED;
    fa_rar_err_t err = entry_check(archive, &archive->entries[index]);
    if (err != FA_RAR_OK) return err;
    atomic_store(&st->total, fa_rar_read_cost(archive, index));
    atomic_store(&st->done, 0);
    for (size_t i = read_from(archive, index); i < index; ++i) {
        if (archive->entries[i].method == 0) continue;
        err = extract_one(archive, i, false, NULL, NULL);
        if (err != FA_RAR_OK) return err;
    }
    return extract_one(archive, index, true, write, ctx);
}

typedef struct grow { proven_allocator_t alloc; uint8_t *p; size_t len, cap; uint64_t max; bool too_large; } grow_t;

static bool grow_write(void *ctx, const uint8_t *data, size_t size) {
    grow_t *g = (grow_t*)ctx;
    if (g->len > g->max || size > g->max - g->len) { g->too_large = true; return false; }
    if (g->len + size > g->cap) {
        size_t max_cap = g->max > SIZE_MAX ? SIZE_MAX : (size_t)g->max;
        size_t need = g->len + size;
        size_t cap = g->cap ? g->cap : 65536;
        if (cap > max_cap) cap = max_cap;
        while (cap < need) cap = (cap > max_cap / 2) ? max_cap : (cap * 2);
        uint8_t *p = fa_resize(g->alloc, g->p, g->cap, cap);
        if (!p) return false;
        g->p = p;
        g->cap = cap;
    }
    memcpy(g->p + g->len, data, size);
    g->len += size;
    return true;
}

typedef struct fixed { uint8_t *p; size_t len, cap; } fixed_t;

static bool fixed_write(void *ctx, const uint8_t *data, size_t size) {
    fixed_t *f = (fixed_t*)ctx;
    if (size > f->cap - f->len) return false;
    memcpy(f->p + f->len, data, size);
    f->len += size;
    return true;
}

fa_rar_data_result_t fa_rar_read_entry(proven_arena_t *arena, fa_rar_archive_t *archive,
                                                     size_t index, uint64_t max_entry_bytes) {
    fa_rar_data_result_t out = { .err = FA_RAR_ERR_BAD_INDEX, .data = { .ptr = (const proven_byte_t*)"", .size = 0 } };
    if (!arena || !archive || !archive->state || index >= archive->entry_count) return out;
    const fa_rar_entry_t *e = &archive->entries[index];
    if (e->size != FA_RAR_SIZE_UNKNOWN) {
        if (e->size > max_entry_bytes || e->size >= SIZE_MAX) { out.err = FA_RAR_ERR_TOO_LARGE; return out; }
        proven_result_mem_mut_t r = proven_arena_alloc(arena, (size_t)e->size + 1);
        if (!proven_is_ok(r.err)) { out.err = FA_RAR_ERR_OUT_OF_MEMORY; return out; }
        fixed_t f = { r.value.ptr, 0, (size_t)e->size };
        out.err = fa_rar_extract(archive, index, fixed_write, &f);
        if (out.err != FA_RAR_OK) return out;
        r.value.ptr[f.len] = 0;
        out.data = (proven_mem_view_t){ .ptr = r.value.ptr, .size = f.len };
        return out;
    }
    grow_t g = { .alloc = ((rar_state_t *)archive->state)->alloc, .max = max_entry_bytes };
    out.err = fa_rar_extract(archive, index, grow_write, &g);
    if (out.err == FA_RAR_ERR_CANCELLED && g.too_large) out.err = FA_RAR_ERR_TOO_LARGE;
    if (out.err == FA_RAR_OK) {
        proven_u8str_view_t c = fa_rarp_arena_copy(arena, g.p ? g.p : (const uint8_t*)"", g.len);
        out.data = (proven_mem_view_t){ .ptr = c.ptr, .size = c.size };
        if (!out.data.ptr) { out.err = FA_RAR_ERR_OUT_OF_MEMORY; out.data = (proven_mem_view_t){ .ptr = (const proven_byte_t*)"", .size = 0 }; }
    }
    fa_release(g.alloc, g.p);
    return out;
}

/* ------------------------------------------------------------------ */
/* passwords */

fa_rar_err_t fa_rar_set_password(fa_rar_archive_t *archive, proven_u8str_view_t password) {
    if (!archive || !archive->state) return FA_RAR_ERR_BAD_INDEX;
    rar_state_t *st = (rar_state_t*)archive->state;
    if (!g_codec) return FA_RAR_ERR_NO_CODEC;
    state_set_password(st, password);
    /* RAR 5: the stored check values (spec 6.2.2). */
    bool any_check = false;
    for (size_t i = 0; i < archive->entry_count; ++i) {
        const fa_rar_entry_t *e = &archive->entries[i];
        if (!e->encrypted || e->crypt != FA_RAR_CRYPT_50 || !e->psw_check_set) continue;
        uint8_t sum[32];
        g_codec->sha256(e->psw_check, 8, sum);
        if (!ct_eq(sum, e->psw_check_sum, 4)) continue;   /* damaged: says nothing */
        any_check = true;
        const key50_t *k = fa_rarp_keys50(st, e->salt, e->lg2_count);
        if (k && ct_eq(k->check, e->psw_check, 8)) return FA_RAR_OK;
    }
    if (any_check) { state_clear_password(st); return FA_RAR_ERR_BAD_PASSWORD; }
    /* RAR 4: decode the smallest encrypted file that starts a stream. */
    size_t best = SIZE_MAX;
    for (size_t i = 0; i < archive->entry_count; ++i) {
        const fa_rar_entry_t *e = &archive->entries[i];
        if (!e->encrypted || e->crypt == FA_RAR_CRYPT_OLD || e->split) continue;
        if (e->method != 0 && chain_start(archive, i) != i) continue;
        if (best == SIZE_MAX || e->packed_size < archive->entries[best].packed_size) best = i;
    }
    if (best == SIZE_MAX) return FA_RAR_OK;
    atomic_store(&st->total, archive->entries[best].size);
    atomic_store(&st->done, 0);
    fa_rar_err_t err = extract_one(archive, best, true, NULL, NULL);
    if (err == FA_RAR_OK) return FA_RAR_OK;
    if (err == FA_RAR_ERR_CORRUPT_STREAM || err == FA_RAR_ERR_BAD_PASSWORD) {
        state_clear_password(st);
        return FA_RAR_ERR_BAD_PASSWORD;
    }
    if (err != FA_RAR_ERR_CANCELLED) state_clear_password(st);
    return err;
}

/* ------------------------------------------------------------------ */
/* volumes, by what the start of an archive says and by name (spec 4.1) */

bool fa_rar_volume_info(const uint8_t *data, size_t size, fa_rar_volume_info_t *out) {
    if (!out) return false;
    *out = (fa_rar_volume_info_t){0};
    size_t at;
    int fmt = data ? find_signature(data, size, &at) : 0;
    if (fmt == 4) {
        size_t pos = at + 7;
        while (pos <= size && size - pos >= 7) {
            const uint8_t *h = data + pos;
            size_t hs = rd16(h + 5);
            if (hs < 7 || hs > size - pos) return false;
            if (h[2] == 0x73) {
                uint16_t f = rd16(h + 3);
                out->is_volume = f & 0x0001;
                out->new_numbering = f & 0x0010;
                out->first = (f & 0x0100) || !(f & 0x0001);
                out->headers_encrypted = f & 0x0080;
                return true;
            }
            pos += hs;
            if (h[2] != 0x72 && (rd16(h + 3) & 0x8000) && hs >= 11) pos += rd32(h + 7);
        }
        return false;
    }
    if (fmt == 5) {
        size_t pos = at + 8;
        if (size - pos < 5) return false;
        rd5_t r = { data + pos + 4, size - pos - 4, 0, false };
        uint64_t hs = vint(&r);
        if (r.bad || hs > r.n - r.at) return false;
        rd5_t b = { r.p + r.at, (size_t)hs, 0, false };
        uint64_t type = vint(&b), hflags = vint(&b);
        if (hflags & 1) (void)vint(&b);
        if (hflags & 2) (void)vint(&b);
        out->new_numbering = true;
        if (type == 4) { out->headers_encrypted = true; out->first = true; return true; }
        if (type != 1 || b.bad) return false;
        uint64_t af = vint(&b);
        out->is_volume = af & 1;
        out->first = !(af & 2);
        return !b.bad;
    }
    return false;
}

static size_t ext_dot(proven_u8str_view_t name) {
    for (size_t i = name.size; i-- > 0;) {
        if (name.ptr[i] == '.') return i;
        if (name.ptr[i] == '/' || name.ptr[i] == '\\') break;
    }
    return SIZE_MAX;
}

static bool is_digit(proven_byte_t c) { return c >= '0' && c <= '9'; }

/* `.partN` right before the extension: where its digits are. */
static bool part_digits(proven_u8str_view_t name, size_t dot, size_t *d0, size_t *d1) {
    size_t e = dot, s = dot;
    while (s > 0 && is_digit(name.ptr[s - 1])) s--;
    if (s == e || s < 5) return false;
    proven_u8str_view_t tag = { .ptr = name.ptr + s - 5, .size = 5 };
    if (!fa_rar_u8_eq_lit_ci(tag, ".part")) return false;
    *d0 = s; *d1 = e;
    return true;
}

static bool old_ext(proven_u8str_view_t name, size_t dot) {
    if (dot == SIZE_MAX || name.size - dot != 4) return false;
    proven_byte_t c = fa_rar_ascii_lower(name.ptr[dot + 1]);
    return c >= 'r' && c <= 'z' && is_digit(name.ptr[dot + 2]) && is_digit(name.ptr[dot + 3]);
}

fa_rar_volume_name_kind_t fa_rar_volume_name_kind(proven_u8str_view_t name) {
    size_t dot = ext_dot(name), d0, d1;
    if (old_ext(name, dot)) return FA_RAR_NAME_OLD;
    if (dot != SIZE_MAX && part_digits(name, dot, &d0, &d1)) return FA_RAR_NAME_PART;
    return FA_RAR_NAME_PLAIN;
}

unsigned fa_rar_volume_number(proven_u8str_view_t name) {
    size_t dot = ext_dot(name), d0, d1;
    if (old_ext(name, dot)) {
        unsigned letter = (unsigned)(fa_rar_ascii_lower(name.ptr[dot + 1]) - 'r');
        return letter * 100 + (unsigned)(name.ptr[dot + 2] - '0') * 10 + (unsigned)(name.ptr[dot + 3] - '0') + 2;
    }
    if (dot != SIZE_MAX && part_digits(name, dot, &d0, &d1)) {
        unsigned n = 0;
        for (size_t i = d0; i < d1 && n < 100000; ++i) n = n * 10 + (unsigned)(name.ptr[i] - '0');
        return n;
    }
    if (dot != SIZE_MAX) {
        proven_u8str_view_t ext = { .ptr = name.ptr + dot, .size = name.size - dot };
        if (fa_rar_u8_eq_lit_ci(ext, ".rar") || fa_rar_u8_eq_lit_ci(ext, ".cbr")) return 1;
    }
    return 0;
}

static proven_u8str_view_t splice(proven_arena_t *arena, proven_u8str_view_t path, size_t from, size_t to, const char *mid, size_t mid_len) {
    size_t n = from + mid_len + (path.size - to);
    proven_result_mem_mut_t r = proven_arena_alloc(arena, n + 1);
    if (!proven_is_ok(r.err)) return PROVEN_LIT("");
    memcpy(r.value.ptr, path.ptr, from);
    memcpy(r.value.ptr + from, mid, mid_len);
    memcpy(r.value.ptr + from + mid_len, path.ptr + to, path.size - to);
    r.value.ptr[n] = 0;
    return (proven_u8str_view_t){ .ptr = r.value.ptr, .size = n };
}

proven_u8str_view_t fa_rar_first_volume(proven_arena_t *arena, proven_u8str_view_t path, bool old) {
    if (!arena) return PROVEN_LIT("");
    size_t dot = ext_dot(path), d0, d1;
    if (old_ext(path, dot)) {
        bool upper = path.ptr[dot + 1] >= 'A' && path.ptr[dot + 1] <= 'Z';
        return splice(arena, path, dot + 1, path.size, upper ? "RAR" : "rar", 3);
    }
    if (!old && dot != SIZE_MAX && part_digits(path, dot, &d0, &d1)) {
        char digits[32];
        size_t w = d1 - d0 < sizeof(digits) ? d1 - d0 : sizeof(digits) - 1;
        memset(digits, '0', w);
        digits[w - 1] = '1';
        return splice(arena, path, d0, d1, digits, w);
    }
    return splice(arena, path, 0, 0, "", 0);
}

proven_u8str_view_t fa_rar_next_volume(proven_arena_t *arena, proven_u8str_view_t path, bool old) {
    if (!arena) return PROVEN_LIT("");
    size_t dot = ext_dot(path);
    if (old) {
        if (old_ext(path, dot)) {
            char ext[3] = { path.ptr[dot + 1], path.ptr[dot + 2], path.ptr[dot + 3] };
            unsigned n = (unsigned)(ext[1] - '0') * 10 + (unsigned)(ext[2] - '0') + 1;
            if (n == 100) { n = 0; ext[0]++; }
            ext[1] = (char)('0' + n / 10);
            ext[2] = (char)('0' + n % 10);
            return splice(arena, path, dot + 1, path.size, ext, 3);
        }
        bool upper = dot != SIZE_MAX && dot + 1 < path.size && path.ptr[dot + 1] >= 'A' && path.ptr[dot + 1] <= 'Z';
        if (dot == SIZE_MAX) return splice(arena, path, path.size, path.size, upper ? ".R00" : ".r00", 4);
        return splice(arena, path, dot + 1, path.size, upper ? "R00" : "r00", 3);
    }
    /* New naming: the last run of digits before the extension, its width kept; in `x.part3of5.rar`
       the first of the last two numbers (spec 4.1). */
    size_t end = dot == SIZE_MAX ? path.size : dot;
    size_t e = end;
    while (e > 0 && !is_digit(path.ptr[e - 1])) e--;
    size_t s = e;
    while (s > 0 && is_digit(path.ptr[s - 1])) s--;
    if (s == e) return PROVEN_LIT("");
    if (s >= 2 && fa_rar_ascii_lower(path.ptr[s - 2]) == 'o' && fa_rar_ascii_lower(path.ptr[s - 1]) == 'f') {
        size_t e2 = s - 2, s2 = e2;
        while (s2 > 0 && is_digit(path.ptr[s2 - 1])) s2--;
        if (s2 < e2) { s = s2; e = e2; }
    }
    char digits[34];
    size_t w = e - s;
    if (w > 32) return PROVEN_LIT("");
    memcpy(digits + 1, path.ptr + s, w);
    digits[0] = '0';
    size_t i = w;
    for (;;) {
        if (digits[i] == '9') { digits[i] = '0'; i--; continue; }
        digits[i]++;
        break;
    }
    if (digits[0] != '0') return splice(arena, path, s, e, digits, w + 1);
    return splice(arena, path, s, e, digits + 1, w);
}
