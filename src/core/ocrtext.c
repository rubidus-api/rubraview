/* R462 (RV-335): an area made ready for Windows' recogniser, and its words joined into text */
#include "rubraview/ocrtext.h"
#include "rubraview/resample.h"
#include "rubraview/utf8.h"

#define RUBRAVIEW_OCR_SMALL 13.0   /* a word's box, in the picture's pixels */

/* Letters of a writing that puts no space between words. Korean does, so Hangul is not among them. */
static bool unspaced(uint32_t c) {
    return (c >= 0x2E80u && c <= 0x2FDFu) || (c >= 0x3000u && c <= 0x30FFu) || (c >= 0x31F0u && c <= 0x31FFu) || (c >= 0x3400u && c <= 0x4DBFu) ||
           (c >= 0x4E00u && c <= 0x9FFFu) || (c >= 0xF900u && c <= 0xFAFFu) || (c >= 0xFF01u && c <= 0xFF9Fu) || (c >= 0x20000u && c <= 0x3FFFFu);
}

static uint32_t first_letter(proven_u8str_view_t t) {
    size_t used = 0;
    return rubraview_utf8_decode(rubraview_mem_view(t.ptr, t.size), &used);
}

static uint32_t last_letter(proven_u8str_view_t t) {
    size_t at = t.size - 1, used = 0;
    while (at > 0 && (t.ptr[at] & 0xC0u) == 0x80u) at--;
    return rubraview_utf8_decode(rubraview_mem_view(t.ptr + at, t.size - at), &used);
}

size_t rubraview_ocrtext_join(const rubraview_ocrword_t *words, size_t count, char *out, size_t cap) {
    if (!words || !out) return 0;
    size_t n = 0;
    uint32_t before = 0;   /* the letter before on this line; 0 at its start */
    bool line_due = false;
    for (size_t i = 0; i < count; ++i) {
        proven_u8str_view_t t = words[i].text;
        if (t.size > 0) {
            char between = '\0';
            if (line_due && n > 0) between = '\n';
            else if (before != 0 && !(unspaced(before) && unspaced(first_letter(t)))) between = ' ';
            size_t need = between ? 1u : 0u;
            if (n + need >= cap) return n;
            size_t room = cap - n - need, take = t.size <= room ? t.size : rubraview_utf8_floor(t, room);
            if (take == 0) return n;
            if (between) out[n++] = between;
            proven_sys_mem_copy(out + n, t.ptr, take);
            n += take;
            if (take < t.size) return n;
            before = last_letter(t);
            line_due = false;
        }
        if (words[i].line_end) { line_due = true; before = 0; }
    }
    return n;
}

bool rubraview_ocr_size(int32_t width, int32_t height, int32_t max_side, double by, rubraview_ocrsize_t *out) {
    if (!out || width <= 0 || height <= 0 || max_side < 64 || !(by > 0.0 && by <= 8.0)) return false;
    const int32_t margin = 24, room = max_side - 2 * margin > 0 ? max_side - 2 * margin : 1;
    int32_t longer = width > height ? width : height;
    if ((double)longer * by > (double)room) by = (double)room / (double)longer;
    int32_t w = (int32_t)((double)width * by + 0.5), h = (int32_t)((double)height * by + 0.5);
    w = w < 1 ? 1 : w > room ? room : w;
    h = h < 1 ? 1 : h > room ? room : h;
    *out = (rubraview_ocrsize_t){ .width = w + 2 * margin, .height = h + 2 * margin, .inner_w = w, .inner_h = h, .x = margin, .y = margin };
    return true;
}

bool rubraview_ocr_again(double *heights, size_t count) {
    if (!heights || count == 0) return true;
    for (size_t i = 1; i < count; ++i) {   /* a page has some hundred words */
        double h = heights[i];
        size_t k = i;
        for (; k > 0 && heights[k - 1] > h; --k) heights[k] = heights[k - 1];
        heights[k] = h;
    }
    return heights[count / 2] < RUBRAVIEW_OCR_SMALL;
}

/* The ground's colour: of the four corners' the one nearest to the other three */
static uint32_t ground(const uint8_t *p, int32_t w, int32_t h) {
    size_t stride = (size_t)w * 4u;
    const uint8_t *c[4] = { p, p + stride - 4u, p + stride * (size_t)(h - 1), p + stride * (size_t)h - 4u };
    int best = 0, least = 0x7FFFFFFF;
    for (int i = 0; i < 4; ++i) {
        int far = 0;
        for (int k = 0; k < 4; ++k)
            for (int b = 0; b < 3; ++b) far += c[i][b] > c[k][b] ? c[i][b] - c[k][b] : c[k][b] - c[i][b];
        if (far < least) { least = far; best = i; }
    }
    return (uint32_t)c[best][0] | (uint32_t)c[best][1] << 8 | (uint32_t)c[best][2] << 16 | 0xFF000000u;
}

bool rubraview_ocr_picture(proven_mem_view_t bgra, int32_t width, int32_t height, const rubraview_ocrsize_t *size, proven_mem_mut_t out) {
    if (!size || width <= 0 || height <= 0 || size->inner_w <= 0 || size->inner_h <= 0 || size->x < 0 || size->y < 0 ||
        size->inner_w > size->width - size->x || size->inner_h > size->height - size->y) return false;
    size_t in = 0, whole = 0;
    if (PROVEN_CKD_MUL(&in, (size_t)width * 4u, (size_t)height) || bgra.size < in ||
        PROVEN_CKD_MUL(&whole, (size_t)size->width * 4u, (size_t)size->height) || out.size < whole) return false;
    uint32_t back = ground(bgra.ptr, width, height);
    for (size_t i = 0; i < whole; i += 4) for (int b = 0; b < 4; ++b) out.ptr[i + (size_t)b] = (uint8_t)(back >> (8 * b));
    size_t work = 0;
    if (PROVEN_CKD_MUL(&work, (size_t)size->inner_w * 4u, (size_t)size->inner_h) || PROVEN_CKD_ADD(&work, work, (size_t)(1u << 20))) return false;
    if (PROVEN_CKD_MUL(&work, work, (size_t)4)) return false;
    void *memory = rubraview_alloc(work);
    if (!memory) return false;
    proven_arena_t arena = proven_arena_create((proven_mem_mut_t){ .ptr = memory, .size = work });
    rubraview_pixbuf_t src = { .pixels = (uint8_t *)(uintptr_t)bgra.ptr, .width = width, .height = height, .stride = width * 4, .format = RUBRAVIEW_PIXFMT_BGRA8 };
    bool same = size->inner_w == width && size->inner_h == height;
    rubraview_pixbuf_t made = same ? src : rubraview_pixbuf_resample(&arena, &src, size->inner_w, size->inner_h, RUBRAVIEW_FILTER_BICUBIC);
    bool ok = rubraview_pixbuf_is_valid(&made);
    for (int32_t y = 0; ok && y < size->inner_h; ++y) {
        uint8_t *to = out.ptr + ((size_t)(size->y + y) * (size_t)size->width + (size_t)size->x) * 4u;
        proven_sys_mem_copy(to, made.pixels + (size_t)y * (size_t)made.stride, (size_t)size->inner_w * 4u);
        for (int32_t x = 0; x < size->inner_w; ++x) to[(size_t)x * 4u + 3u] = 255;
    }
    rubraview_free(memory);
    return ok;
}
