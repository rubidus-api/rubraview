/* SPDX-License-Identifier: MIT */
/*
 * RAR 4 container headers (RAR 2.0 - 4.x). Written from rar-decompression.md (section 2) in the rar-decoder
 * clean-room session; moved out of rar.c unchanged (D-070). MIT.
 */
#include "rar_parse.h"

#define g_codec fa_rar_codec()   /* the registered codec (rar.c) */

static size_t utf8_put(uint8_t *o, uint32_t cp) {
    if (cp < 0x80) { o[0] = (uint8_t)cp; return 1; }
    if (cp < 0x800) { o[0] = (uint8_t)(0xC0 | cp >> 6); o[1] = (uint8_t)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) {
        o[0] = (uint8_t)(0xE0 | cp >> 12); o[1] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F)); o[2] = (uint8_t)(0x80 | (cp & 0x3F));
        return 3;
    }
    o[0] = (uint8_t)(0xF0 | cp >> 18); o[1] = (uint8_t)(0x80 | ((cp >> 12) & 0x3F));
    o[2] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F)); o[3] = (uint8_t)(0x80 | (cp & 0x3F));
    return 4;
}

/* Spec 2.4: the narrow name, then the encoded UTF-16 one; to UTF-8 with '/' separators. */
static proven_u8str_view_t rar4_name(proven_allocator_t alloc, proven_arena_t *arena, const uint8_t *name, size_t len, bool unicode, bool *legacy) {
    *legacy = false;
    const uint8_t *zero = unicode ? memchr(name, 0, len) : NULL;
    uint8_t *tmp = NULL;
    size_t out_len = 0;
    if (zero) {
        size_t nlen = (size_t)(zero - name);
        const uint8_t *enc = zero + 1;
        size_t elen = len - nlen - 1;
        uint16_t *u = fa_alloc(alloc, (nlen + 1) * sizeof(uint16_t));
        tmp = fa_alloc(alloc, nlen * 4 + 4);
        if (!u || !tmp) { fa_release(alloc, u); fa_release(alloc, tmp); return (proven_u8str_view_t){ .ptr = NULL, .size = 0 }; }
        size_t n = 0;
        if (elen > 0) {
            uint8_t high = enc[0], flags = 0;
            size_t pos = 1;
            int flagbits = 0;
            while (pos < elen && n < nlen) {
                if (flagbits == 0) {
                    flags = enc[pos++];
                    flagbits = 8;
                    if (pos == elen) break;
                }
                flagbits -= 2;
                int mode = (flags >> flagbits) & 3;
                if (mode == 0) u[n++] = enc[pos++];
                else if (mode == 1) u[n++] = (uint16_t)(high << 8 | enc[pos++]);
                else if (mode == 2) {
                    if (pos + 2 > elen) break;
                    u[n++] = (uint16_t)(enc[pos] | enc[pos + 1] << 8);
                    pos += 2;
                } else {
                    uint8_t l = enc[pos++];
                    size_t count = (size_t)(l & 0x7F) + 2;
                    if (l & 0x80) {
                        if (pos >= elen) break;
                        uint8_t corr = enc[pos++];
                        for (size_t k = 0; k < count && n < nlen; ++k) u[n] = (uint16_t)(high << 8 | ((name[n] + corr) & 0xFF)), n++;
                    } else {
                        for (size_t k = 0; k < count && n < nlen; ++k) u[n] = name[n], n++;
                    }
                }
            }
        }
        for (size_t i = 0; i < n; ++i) {
            uint32_t cp = u[i];
            if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < n && u[i + 1] >= 0xDC00 && u[i + 1] < 0xE000) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (u[i + 1] - 0xDC00u);
                i++;
            } else if (cp >= 0xD800 && cp < 0xE000) cp = 0xFFFD;
            out_len += utf8_put(tmp + out_len, cp);
        }
        fa_release(alloc, u);
        if (n == 0) { memcpy(tmp, name, nlen); out_len = nlen; }   /* nothing encoded: the narrow name */
    } else {
        tmp = fa_alloc(alloc, len + 1);
        if (!tmp) return (proven_u8str_view_t){ .ptr = NULL, .size = 0 };
        memcpy(tmp, name, len);
        out_len = len;
        *legacy = !unicode;
    }
    for (size_t i = 0; i < out_len; ++i) if (tmp[i] == '\\') tmp[i] = '/';
    proven_u8str_view_t r = fa_rarp_arena_copy(arena, tmp, out_len);
    fa_release(alloc, tmp);
    return r;
}

/* ---- RAR 4 (spec 2) ---- */

perr_t fa_rar4_volume(parser_t *p, uint32_t vol, size_t start, bool *more) {
    const uint8_t *d = p->vols[vol].data;
    size_t size = p->vols[vol].size;
    size_t pos = start + 7;
    bool enc = false, first_block = true;
    *more = false;
    for (;;) {
        size_t hsize, block_end;
        const uint8_t *h;
        if (enc) {
            if (pos > size || size - pos < 8 + 16) return P_END;
            if (!g_codec) return P_NO_CODEC;
            const uint8_t *salt = d + pos;
            const key30_t *k = fa_rarp_keys30(p->st, salt);
            if (!fa_rarp_reserve(p, 16)) return P_MEMORY;
            memcpy(p->buf, d + pos + 8, 16);
            void *aes = g_codec->aes_create(p->st->alloc, k->key, 128, k->iv);
            if (!aes) return P_MEMORY;
            g_codec->aes_decrypt(aes, p->buf, 16);
            hsize = rd16(p->buf + 5);
            size_t n = (hsize + 15) & ~(size_t)15;
            if (hsize < 7 || n > size - pos - 8) {
                g_codec->aes_destroy(aes);
                return first_block ? P_BAD_PASSWORD : P_CORRUPT;
            }
            if (!fa_rarp_reserve(p, n)) { g_codec->aes_destroy(aes); return P_MEMORY; }
            memcpy(p->buf + 16, d + pos + 8 + 16, n - 16);
            g_codec->aes_decrypt(aes, p->buf + 16, n - 16);
            g_codec->aes_destroy(aes);
            h = p->buf;
            block_end = pos + 8 + n;
            if ((crc32_update(0, h + 2, hsize - 2) & 0xFFFF) != rd16(h)) return first_block ? P_BAD_PASSWORD : P_CORRUPT;
        } else {
            if (pos > size || size - pos < 7) {
                *more = p->is_volume;   /* RAR 1.55 writes no end block; a volume's end says nothing (rar15.md 2) */
                return P_END;
            }
            h = d + pos;
            hsize = rd16(h + 5);
            if (hsize < 7 || hsize > size - pos) return P_CORRUPT;
            block_end = pos + hsize;
        }
        first_block = false;
        uint8_t type = h[2];
        uint16_t flags = rd16(h + 3);
        uint64_t add = 0;
        if ((flags & 0x8000) && hsize >= 11) add = rd32(h + 7);
        if (!enc) {
            uint32_t crc;
            if (type == 0x75) crc = crc32_update(0, h + 2, hsize < 13 ? hsize - 2 : 11);
            else if (type == 0x73 && (flags & 0x0002) && hsize > 13) crc = crc32_update(0, h + 2, 11);
            else crc = crc32_update(0, h + 2, hsize - 2);
            if ((crc & 0xFFFF) != rd16(h)) {
                bool ok = false;   /* spec 15 #18: a skippable block may count its data too */
                if (type != 0x73 && type != 0x74 && type != 0x7A && (flags & 0x8000) && add <= size - block_end) {
                    crc = crc32_update(crc32_update(0, h + 2, hsize - 2), d + block_end, (size_t)add);
                    ok = (crc & 0xFFFF) == rd16(h);
                }
                /* policy: an AV_HEAD the main header announced is skipped unread; the sources give no rule for its
                 * HEAD_CRC, and RAR 2.00's and 2.50's own installers carry one that matches neither rule above */
                if (!ok && type == 0x76 && p->av_announced) ok = true;
                if (!ok) return P_CORRUPT;
            }
        }
        switch (type) {
        case 0x73:
            p->is_volume = flags & 0x0001;
            p->av_announced = flags & 0x0020;
            p->solid = flags & 0x0008;
            p->new_numbering = flags & 0x0010;
            if (flags & 0x0080) {
                p->headers_encrypted = true;
                if (!p->password_given) return P_ENCRYPTED;
                enc = true;
                first_block = true;
            }
            if (!enc && (flags & 0x0002) && hsize > 13) block_end = pos + 13;   /* spec 2.2: old comment follows */
            pos = block_end;
            continue;
        case 0x74: case 0x7A: {
            if (hsize < 32) return P_CORRUPT;
            uint64_t pack = rd32(h + 7), unp = rd32(h + 11);
            uint8_t host = h[15];
            uint32_t fcrc = rd32(h + 16);
            uint32_t ftime = rd32(h + 20);
            uint8_t unp_ver = h[24], method = h[25];
            size_t name_size = rd16(h + 26);
            uint32_t attr = rd32(h + 28);
            size_t at = 32;
            bool unknown = false;
            if (flags & 0x0100) {
                if (hsize < 40) return P_CORRUPT;
                pack |= (uint64_t)rd32(h + 32) << 32;
                uint32_t hi = rd32(h + 36);
                unknown = unp == 0xFFFFFFFFu && hi == 0xFFFFFFFFu;
                unp |= (uint64_t)hi << 32;
                at = 40;
                if (!unknown && (unp >> 63)) return P_CORRUPT;
                if (pack >> 63) return P_CORRUPT;
            } else unknown = unp == 0xFFFFFFFFu;
            if (name_size > hsize - at) return P_CORRUPT;
            const uint8_t *name = h + at;
            at += name_size;
            const uint8_t *salt = NULL;
            if (flags & 0x0400) {
                if (hsize - at < 8) return P_CORRUPT;
                salt = h + at;
                at += 8;
            }
            int64_t ext_ns = 0;   /* EXT_TIME (spec 2.5): only mtime's part is read, the base is FTIME */
            if ((flags & 0x1000) && hsize - at >= 2) {
                unsigned r = rd16(h + at) >> 12, c = r & 3;
                if ((r & 8) && hsize - at - 2 >= c) {
                    uint32_t frac = 0;
                    for (unsigned k = 0; k < c; k++) frac |= (uint32_t)h[at + 2 + k] << (8 * (3 - c + k));
                    ext_ns = (r & 4 ? 1000000000 : 0) + (int64_t)frac * 100;
                }
            }
            if (pack > size - block_end) {
                if (type == 0x7A) return P_END;
                pack = size - block_end;   /* cut short: reading it will say so */
            }
            uint64_t data_off = block_end;
            pos = block_end + (size_t)pack;
            if (type == 0x7A) continue;
            bool dir = (flags & 0x00E0) == 0x00E0;
            bool link = host >= 3 && host <= 5 && (attr & 0xF000) == 0xA000;
            size_t nlen = name_size;
            if (flags & 0x0800) {   /* ";n" version suffix */
                for (size_t i = nlen; i-- > 0;) {
                    if (name[i] == ';') { nlen = i; break; }
                    if (name[i] < '0' || name[i] > '9') break;
                }
            }
            fa_rar_entry_t proto = {0};
            bool legacy = false;
            proto.name = rar4_name(p->st->alloc, p->arena, name, nlen, flags & 0x0200, &legacy);
            if (!proto.name.ptr) return P_MEMORY;
            part_t pt = {0};
            pt.name = proto.name;
            pt.before = flags & 0x0001;
            pt.after = flags & 0x0002;
            pt.data_off = data_off;
            pt.data_size = pack;
            pt.crc = fcrc;
            pt.has_crc = true;
            proto.name_is_legacy = legacy;
            proto.has_mtime = proto.mtime_dos = true;
            proto.dos_time = ftime;
            proto.mtime_ns = ext_ns;
            proto.size = unknown ? FA_RAR_SIZE_UNKNOWN : unp;
            proto.method = method == 0x30 ? 0 : unp_ver;
            proto.dict_size = (uint64_t)0x10000 << ((flags >> 5) & 7);
            proto.solid = flags & 0x0010;
            if (flags & 0x0004) {
                proto.encrypted = true;
                proto.crypt = salt ? FA_RAR_CRYPT_30 : FA_RAR_CRYPT_OLD;
                if (salt) { memcpy(proto.salt, salt, 8); proto.salt_set = true; }
            }
            perr_t r = fa_rarp_take_part(p, vol, &pt, &proto, dir || link);
            if (r != P_OK) return r;
            continue;
        }
        case 0x7B:
            *more = flags & 0x0001;
            return P_END;
        default:
            pos = block_end;
            if (flags & 0x8000) {
                if (add > size - pos) return P_END;
                pos += (size_t)add;
            }
            continue;
        }
    }
}
