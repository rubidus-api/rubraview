/* RV-338 (RFC-0011 B1, D-417): QOI read by our own code (the format's specification 1.0). */
#include "rubraview/qoi.h"

#define QOI_MAX_PIXELS 400000000u   /* as the reference decoder's limit */

static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

bool rubraview_qoi_info(proven_mem_view_t bytes, int32_t *width, int32_t *height) {
    const uint8_t *b = (const uint8_t *)bytes.ptr;
    if (!b || bytes.size < 14 + 8 || proven_sys_mem_cmp(b, "qoif", 4) != 0) return false;
    uint32_t w = be32(b + 4), h = be32(b + 8);
    if (w == 0 || h == 0 || w > 0x7FFFFFFFu || h > 0x7FFFFFFFu || (uint64_t)w * h > QOI_MAX_PIXELS) return false;
    if ((b[12] != 3 && b[12] != 4) || b[13] > 1) return false;   /* channels, colour space */
    if (width) *width = (int32_t)w;
    if (height) *height = (int32_t)h;
    return true;
}

bool rubraview_qoi_decode(proven_mem_view_t bytes, uint8_t *out, size_t stride) {
    int32_t w = 0, h = 0;
    if (!out || !rubraview_qoi_info(bytes, &w, &h) || stride < (size_t)w * 4u) return false;
    const uint8_t *b = (const uint8_t *)bytes.ptr;
    size_t at = 14, end = (size_t)bytes.size - 8;   /* the last eight bytes are the end marker */
    uint8_t seen[64][4];
    proven_sys_mem_set(seen, 0, sizeof seen);
    uint8_t px[4] = { 0, 0, 0, 255 };
    uint32_t run = 0;
    for (int32_t y = 0; y < h; ++y) {
        uint8_t *row = out + (size_t)y * stride;
        for (int32_t x = 0; x < w; ++x) {
            if (run > 0) {
                run--;
            } else {
                if (at >= end) return false;   /* the data stops before the picture does */
                uint8_t op = b[at++];
                if (op == 0xFE) {   /* QOI_OP_RGB */
                    if (at + 3 > end) return false;
                    px[0] = b[at]; px[1] = b[at + 1]; px[2] = b[at + 2];
                    at += 3;
                } else if (op == 0xFF) {   /* QOI_OP_RGBA */
                    if (at + 4 > end) return false;
                    px[0] = b[at]; px[1] = b[at + 1]; px[2] = b[at + 2]; px[3] = b[at + 3];
                    at += 4;
                } else if ((op & 0xC0) == 0x00) {   /* QOI_OP_INDEX */
                    proven_sys_mem_copy(px, seen[op & 0x3F], 4);
                } else if ((op & 0xC0) == 0x40) {   /* QOI_OP_DIFF */
                    px[0] = (uint8_t)(px[0] + ((op >> 4) & 3) - 2);
                    px[1] = (uint8_t)(px[1] + ((op >> 2) & 3) - 2);
                    px[2] = (uint8_t)(px[2] + (op & 3) - 2);
                } else if ((op & 0xC0) == 0x80) {   /* QOI_OP_LUMA */
                    if (at >= end) return false;
                    uint8_t next = b[at++];
                    int vg = (op & 0x3F) - 32;
                    px[0] = (uint8_t)(px[0] + vg - 8 + ((next >> 4) & 0x0F));
                    px[1] = (uint8_t)(px[1] + vg);
                    px[2] = (uint8_t)(px[2] + vg - 8 + (next & 0x0F));
                } else {   /* QOI_OP_RUN: this pixel and `run` more */
                    run = (uint32_t)(op & 0x3F);
                }
                uint32_t hash = ((uint32_t)px[0] * 3u + (uint32_t)px[1] * 5u + (uint32_t)px[2] * 7u + (uint32_t)px[3] * 11u) % 64u;
                proven_sys_mem_copy(seen[hash], px, 4);
            }
            proven_sys_mem_copy(row + (size_t)x * 4u, px, 4);
        }
    }
    return true;
}
