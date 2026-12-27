/* SPDX-License-Identifier: MIT */
/*
 * Rubraview's RAR codec (MIT): the RAR 5 key derivation. Written from rar-decompression.md (section 6)
 * and the standards it names; moved out of codec/crypto.c (D-070), with a
 * copy of its two little-endian helpers.
 */
#include "../../codec/rc_internal.h"
#include <string.h>

static uint32_t load32le(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static void store32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* Spec 6.2.1: one PBKDF2-HMAC-SHA-256 chain, read at 2^n, 2^n + 16 and 2^n + 32 iterations. */
bool rc_kdf50(const uint8_t *pwd8, size_t pwd8_len, const uint8_t salt[16], unsigned lg2_count,
              uint8_t key[32], uint8_t hash_key[32], uint8_t psw_check[8]) {
    if (lg2_count > 24) return false;
    hmac_ctx_t c;
    rc_hmac_setup(&c, pwd8, pwd8_len);
    uint8_t msg[20], u[32], acc[32];
    memcpy(msg, salt, 16);
    msg[16] = 0; msg[17] = 0; msg[18] = 0; msg[19] = 1;
    rc_hmac_run(&c, msg, 20, u);
    memcpy(acc, u, 32);
    uint64_t total = ((uint64_t)1 << lg2_count) + 32;
    for (uint64_t j = 2; j <= total; ++j) {
        if (j - 1 == ((uint64_t)1 << lg2_count)) memcpy(key, acc, 32);
        if (j - 1 == ((uint64_t)1 << lg2_count) + 16) memcpy(hash_key, acc, 32);
        rc_hmac_run(&c, u, 32, u);
        for (int i = 0; i < 32; ++i) acc[i] ^= u[i];
    }
    uint8_t check[8] = {0};
    for (int j = 0; j < 32; ++j) check[j & 7] ^= acc[j];
    memcpy(psw_check, check, 8);
    rc_wipe(&c, sizeof(c)); rc_wipe(u, sizeof(u)); rc_wipe(acc, sizeof(acc));
    return true;
}

/* Spec 6.2.5: the HMAC of the CRC folded to 32 bits. */
uint32_t rc_crc_to_mac(uint32_t crc, const uint8_t hash_key[32]) {
    uint8_t raw[4], mac[32];
    store32le(raw, crc);
    rc_hmac_sha256(hash_key, 32, raw, 4, mac);
    uint8_t m[4] = { mac[0], mac[1], mac[2], mac[3] };
    for (int j = 4; j < 32; ++j) m[j & 3] ^= mac[j];
    return load32le(m);
}
