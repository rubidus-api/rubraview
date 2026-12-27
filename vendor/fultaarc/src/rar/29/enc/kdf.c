/* SPDX-License-Identifier: MIT */
/*
 * Rubraview's RAR codec (MIT): the RAR 3 key derivation. Written from rar-decompression.md (section 6)
 * and the standards it names; moved out of codec/crypto.c unchanged (D-070).
 */
#include "../../codec/rc_internal.h"
#include <string.h>

/* Spec 6.1.1: RAR 3's SHA-1 key derivation, 2^18 rounds. */
void rc_kdf30(const uint8_t *pwd16, size_t pwd16_len, const uint8_t *salt, uint8_t key[16], uint8_t iv[16]) {
    uint8_t p[256 + 8];
    size_t plen = pwd16_len > 256 ? 256 : pwd16_len;
    memcpy(p, pwd16, plen);
    if (salt) { memcpy(p + plen, salt, 8); plen += 8; }
    rc_sha1_t s;
    rc_sha1_init(&s);
    for (uint32_t i = 0; i < 0x40000; ++i) {
        rc_sha1_update(&s, p, plen);
        uint8_t n[3] = { (uint8_t)i, (uint8_t)(i >> 8), (uint8_t)(i >> 16) };
        rc_sha1_update(&s, n, 3);
        if (i % 0x4000 == 0) {
            uint8_t d[20];
            rc_sha1_final(&s, d);
            iv[i / 0x4000] = d[19];
        }
    }
    uint8_t d[20];
    rc_sha1_final(&s, d);
    for (int g = 0; g < 4; ++g)
        for (int k = 0; k < 4; ++k) key[4 * g + k] = d[4 * g + 3 - k];
    rc_wipe(&s, sizeof(s)); rc_wipe(d, sizeof(d)); rc_wipe(p, sizeof(p));
}
