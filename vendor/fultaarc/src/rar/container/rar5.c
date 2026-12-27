/* SPDX-License-Identifier: MIT */
/*
 * RAR 5 container headers (RAR 5.0 - 7.0). Written from rar-decompression.md (section 3) in the rar-decoder
 * clean-room session; moved out of rar.c unchanged (D-070). MIT.
 */
#include "rar_parse.h"

#define g_codec fa_rar_codec()   /* the registered codec (rar.c) */

/* ---- RAR 5 (spec 3) ---- */

static const uint8_t *bytes5(rd5_t *r, size_t n) {
    if (r->at > r->n || r->n - r->at < n) { r->bad = true; return NULL; }
    const uint8_t *q = r->p + r->at;
    r->at += n;
    return q;
}

/* Reads one header at `pos`: plain, or decrypted with the volume's header key (spec 6.2.4). */
/* A file time record (spec 3.6, type 3): its mtime, if it has one, in ns since 1970 UTC. Unix seconds, with the
 * nanoseconds that follow all the times (one per time present, mtime's first), or a Windows FILETIME. */
static bool rar5_mtime(rd5_t *r, int64_t *out) {
    uint64_t tf = vint(r);
    if (r->bad || !(tf & 2)) return false;
    bool unix_t = tf & 1;
    size_t w = unix_t ? 4 : 8;
    const uint8_t *m = bytes5(r, w);
    if (tf & 4) (void)bytes5(r, w);
    if (tf & 8) (void)bytes5(r, w);
    const uint8_t *ns = (unix_t && (tf & 0x10)) ? bytes5(r, 4) : NULL;
    if (r->bad) return false;
    if (unix_t) {
        int64_t v = (int64_t)rd32(m) * 1000000000;
        uint32_t n = ns ? rd32(ns) & 0x3FFFFFFFu : 0;
        if (n < 1000000000u) v += n;
        *out = v;
        return true;
    }
    uint64_t ft = rd32(m) | (uint64_t)rd32(m + 4) << 32;   /* 100 ns since 1601; clamped past int64 ns */
    int64_t us = (int64_t)(ft / 10) - INT64_C(11644473600000000);
    if (us >= INT64_MAX / 1000) *out = INT64_MAX;
    else if (us <= INT64_MIN / 1000) *out = INT64_MIN;
    else *out = us * 1000 + (int64_t)(ft % 10) * 100;
    return true;
}

static perr_t rar5_header(parser_t *p, uint32_t vol, size_t pos, bool enc, const uint8_t **out, size_t *len, size_t *end) {
    const uint8_t *d = p->vols[vol].data;
    size_t size = p->vols[vol].size;
    if (pos > size) return P_END;
    if (enc) {
        if (size - pos < 32) return P_END;
        if (!fa_rarp_reserve(p, 16)) return P_MEMORY;
        memcpy(p->buf, d + pos + 16, 16);
        void *aes = g_codec->aes_create(p->st->alloc, p->hkey, 256, d + pos);
        if (!aes) return P_MEMORY;
        g_codec->aes_decrypt(aes, p->buf, 16);
        rd5_t r = { p->buf + 4, 12, 0, false };
        uint64_t hs = vint(&r);
        if (r.bad || r.at > 3 || hs == 0) { g_codec->aes_destroy(aes); return P_CORRUPT; }
        size_t total = 4 + r.at + (size_t)hs;
        size_t n = (total + 15) & ~(size_t)15;
        if (n > size - pos - 16) { g_codec->aes_destroy(aes); return P_CORRUPT; }
        if (!fa_rarp_reserve(p, n)) { g_codec->aes_destroy(aes); return P_MEMORY; }
        memcpy(p->buf + 16, d + pos + 32, n - 16);
        g_codec->aes_decrypt(aes, p->buf + 16, n - 16);
        g_codec->aes_destroy(aes);
        if (crc32_update(0, p->buf + 4, total - 4) != rd32(p->buf)) return P_CORRUPT;
        *out = p->buf;
        *len = total;
        *end = pos + 16 + n;
        return P_OK;
    }
    if (size - pos < 5) return P_END;
    rd5_t r = { d + pos + 4, size - pos - 4, 0, false };
    uint64_t hs = vint(&r);
    if (r.bad || r.at > 3 || hs == 0 || hs > r.n - r.at) return P_CORRUPT;
    size_t total = 4 + r.at + (size_t)hs;
    if (crc32_update(0, d + pos + 4, total - 4) != rd32(d + pos)) return P_CORRUPT;
    *out = d + pos;
    *len = total;
    *end = pos + total;
    return P_OK;
}

perr_t fa_rar5_volume(parser_t *p, uint32_t vol, size_t start, bool *more) {
    size_t pos = start + 8;
    size_t size = p->vols[vol].size;
    bool enc = false, first_enc = false;
    *more = false;
    for (;;) {
        const uint8_t *h;
        size_t hlen, hend;
        perr_t e = rar5_header(p, vol, pos, enc, &h, &hlen, &hend);
        if (e == P_CORRUPT && first_enc) return P_BAD_PASSWORD;   /* no check value, and it does not decrypt */
        if (e != P_OK) return e;
        first_enc = false;
        rd5_t r = { h + 4, hlen - 4, 0, false };
        (void)vint(&r);
        uint64_t type = vint(&r), hflags = vint(&r);
        uint64_t extra_size = (hflags & 1) ? vint(&r) : 0;
        uint64_t data_size = (hflags & 2) ? vint(&r) : 0;
        if (r.bad || extra_size > r.n - r.at) return P_CORRUPT;
        size_t extra_at = r.n - (size_t)extra_size;
        if (data_size > size - hend) {
            if (type != 2) return P_END;
            data_size = size - hend;
        }
        pos = hend + (size_t)data_size;
        if (type == 4) {   /* spec 3.3 */
            uint64_t ver = vint(&r), eflags = vint(&r);
            const uint8_t *kdf = bytes5(&r, 1), *salt = bytes5(&r, 16);
            const uint8_t *check = (eflags & 1) ? bytes5(&r, 12) : NULL;
            if (r.bad || ver != 0) return P_CORRUPT;
            p->headers_encrypted = true;
            if (!g_codec) return P_NO_CODEC;
            if (!p->password_given) return P_ENCRYPTED;
            const key50_t *k = fa_rarp_keys50(p->st, salt, kdf[0]);
            if (!k) return P_CORRUPT;
            if (check) {
                uint8_t sum[32];
                g_codec->sha256(check, 8, sum);
                if (ct_eq(sum, check + 8, 4) && !ct_eq(check, k->check, 8)) return P_BAD_PASSWORD;
            }
            memcpy(p->hkey, k->key, 32);
            enc = true;
            first_enc = !check;
            continue;
        }
        if (type == 1) {   /* spec 3.4 */
            uint64_t aflags = vint(&r);
            uint64_t number = (aflags & 2) ? vint(&r) : 0;
            if (r.bad) return P_CORRUPT;
            if (vol == 0) {
                p->is_volume = aflags & 1;
                p->solid = aflags & 4;
            }
            if (number != vol) return P_CORRUPT;
            continue;
        }
        if (type == 5) { *more = vint(&r) & 1; return P_END; }
        if (type != 2) continue;
        /* spec 3.5 */
        uint64_t fflags = vint(&r), unp = vint(&r);
        (void)vint(&r);   /* attributes */
        const uint8_t *mt = (fflags & 2) ? bytes5(&r, 4) : NULL;
        const uint8_t *crc = (fflags & 4) ? bytes5(&r, 4) : NULL;
        uint64_t ci = vint(&r);
        (void)vint(&r);   /* host OS */
        uint64_t nlen = vint(&r);
        if (r.bad || nlen > r.n - r.at) return P_CORRUPT;
        const uint8_t *name = bytes5(&r, (size_t)nlen);
        if (r.bad) return P_CORRUPT;
        part_t pt = {0};
        fa_rar_entry_t proto = {0};
        if (mt) { proto.has_mtime = true; proto.mtime_ns = (int64_t)rd32(mt) * 1000000000; }
        bool link = false;
        rd5_t x = { r.p, r.n, extra_at, false };
        while (x.at < x.n) {   /* spec 3.6 */
            uint64_t rsize = vint(&x);
            if (x.bad || rsize == 0 || rsize > x.n - x.at) return P_CORRUPT;
            size_t rend = x.at + (size_t)rsize;
            rd5_t rr = { x.p, rend, x.at, false };
            uint64_t rtype = vint(&rr);
            if (rtype == 1) {
                uint64_t ver = vint(&rr), ef = vint(&rr);
                const uint8_t *kdf = bytes5(&rr, 1), *salt = bytes5(&rr, 16), *iv = bytes5(&rr, 16);
                const uint8_t *check = (ef & 1) ? bytes5(&rr, 12) : NULL;
                proto.encrypted = true;
                if (rr.bad || ver != 0) proto.crypt = FA_RAR_CRYPT_OLD;   /* nothing this reader knows */
                else {
                    proto.crypt = FA_RAR_CRYPT_50;
                    proto.lg2_count = kdf[0];
                    memcpy(proto.salt, salt, 16); proto.salt_set = true;
                    memcpy(proto.iv, iv, 16);
                    proto.hash_mac = ef & 2;
                    memcpy(pt.mac_salt, salt, 16); pt.mac_lg2 = kdf[0]; pt.mac_set = true;
                    memcpy(proto.mac_salt, salt, 16); proto.mac_lg2 = kdf[0];
                    if (check) {
                        memcpy(proto.psw_check, check, 8);
                        memcpy(proto.psw_check_sum, check + 8, 4);
                        proto.psw_check_set = true;
                    }
                }
            } else if (rtype == 2) {
                uint64_t ht = vint(&rr);
                const uint8_t *hv = bytes5(&rr, 32);
                if (!rr.bad && ht == 0) { memcpy(pt.hash, hv, 32); pt.has_hash = true; }
            } else if (rtype == 3 && rar5_mtime(&rr, &proto.mtime_ns)) proto.has_mtime = true;
            else if (rtype == 5) link = true;
            x.at = rend;
        }
        if (fflags & 1) link = true;   /* a directory: not listed */
        pt.name = fa_rarp_arena_copy(p->arena, name, (size_t)nlen);
        if (!pt.name.ptr) return P_MEMORY;
        pt.before = hflags & 0x0008;
        pt.after = hflags & 0x0010;
        pt.data_off = hend;
        pt.data_size = data_size;
        if (crc) { pt.crc = rd32(crc); pt.has_crc = true; }
        proto.name = pt.name;
        proto.size = (fflags & 8) ? FA_RAR_SIZE_UNKNOWN : unp;
        unsigned ver = (unsigned)(ci & 0x3F), meth = (unsigned)((ci >> 7) & 7), n = (unsigned)((ci >> 10) & 0x1F);
        proto.solid = ci & 0x40;
        if (meth == 0) proto.method = 0;
        else if (ver == 0) proto.method = n <= 15 ? 50 : 255;
        else if (ver == 1) proto.method = (ci & 0x100000) ? 50 : 70;
        else proto.method = 255;   /* unknown: refused when read */
        uint64_t dict = (uint64_t)0x20000 << n;
        if (ver == 1) dict += (dict / 32) * ((ci >> 15) & 0x1F);
        proto.dict_size = dict;
        perr_t pr = fa_rarp_take_part(p, vol, &pt, &proto, link);
        if (pr != P_OK) return pr;
    }
}
