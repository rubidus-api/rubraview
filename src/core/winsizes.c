#include "rubraview/core.h"
#include "rubraview/winsizes.h"
#include "rubraview/ini.h"
#include <math.h>

static const rubraview_winsize_t DEFAULTS[] = {
    { 640, 480, 500, 500 },   { 800, 600, 500, 500 },   { 1024, 768, 500, 500 },
    { 1280, 720, 500, 500 },  { 1280, 800, 500, 500 },  { 1920, 1080, 500, 500 },
    { 1920, 1200, 500, 500 }, { 360, 640, 500, 500 },   { 720, 1280, 500, 500 },
};

rubraview_winsizes_t rubraview_winsizes_defaults(void) {
    rubraview_winsizes_t s = {0};
    for (size_t i = 0; i < sizeof DEFAULTS / sizeof DEFAULTS[0]; ++i) s.items[s.count++] = DEFAULTS[i];
    return s;
}

bool rubraview_winsize_valid(const rubraview_winsize_t *size) {
    return size && size->width >= RUBRAVIEW_WINSIZE_MIN_SIDE && size->width <= RUBRAVIEW_WINSIZE_MAX_SIDE &&
           size->height >= RUBRAVIEW_WINSIZE_MIN_SIDE && size->height <= RUBRAVIEW_WINSIZE_MAX_SIDE &&
           size->across >= 0 && size->across <= RUBRAVIEW_WINSIZE_PLACE_MAX &&
           size->down >= 0 && size->down <= RUBRAVIEW_WINSIZE_PLACE_MAX;
}

static bool same(const rubraview_winsize_t *a, const rubraview_winsize_t *b) {
    return a->width == b->width && a->height == b->height && a->across == b->across && a->down == b->down;
}

rubraview_winsizes_t rubraview_winsizes_parse(proven_arena_t *arena, proven_u8str_view_t text) {
    rubraview_winsizes_t sizes = {0};
    if (!arena || text.size == 0) return sizes;
    rubraview_ini_doc_t doc = rubraview_ini_parse(arena, text);
    for (size_t i = 0; i < doc.count && sizes.count < RUBRAVIEW_WINSIZES_MAX; ++i) {
        const rubraview_ini_entry_t *e = &doc.entries[i];
        /* a section once, at its width */
        if (!proven_u8str_view_starts_with(e->section, PROVEN_LIT("size-")) || !proven_u8str_view_eq(e->key, PROVEN_LIT("width"))) continue;
        long long w = rubraview_ini_get_int(&doc, e->section, PROVEN_LIT("width"), -1);
        long long h = rubraview_ini_get_int(&doc, e->section, PROVEN_LIT("height"), -1);
        long long x = rubraview_ini_get_int(&doc, e->section, PROVEN_LIT("x"), 500);
        long long y = rubraview_ini_get_int(&doc, e->section, PROVEN_LIT("y"), 500);
        if (w < 0 || h < 0 || w > RUBRAVIEW_WINSIZE_MAX_SIDE || h > RUBRAVIEW_WINSIZE_MAX_SIDE || x < 0 || y < 0 ||
            x > RUBRAVIEW_WINSIZE_PLACE_MAX || y > RUBRAVIEW_WINSIZE_PLACE_MAX) continue;
        rubraview_winsize_t s = { (int32_t)w, (int32_t)h, (int32_t)x, (int32_t)y };
        (void)rubraview_winsizes_add(&sizes, s);   /* not valid or the same as one before: skipped */
    }
    return sizes;
}

proven_u8str_view_t rubraview_winsizes_serialize(proven_arena_t *arena, const rubraview_winsizes_t *sizes) {
    if (!arena || !sizes) return PROVEN_LIT("");
    rubraview_ini_doc_t doc = {0};
    for (size_t i = 0; i < sizes->count; ++i) {
        char name[24];
        int n = rubraview_fmt_cut(name, sizeof name, "size-{}", PROVEN_ARG((size_t)(i + 1)));
        if (n <= 0) continue;
        proven_result_mem_mut_t res = proven_arena_alloc(arena, (size_t)n + 1);
        if (!proven_is_ok(res.err)) break;
        proven_sys_mem_copy(res.value.ptr, name, (size_t)n + 1);
        proven_u8str_view_t section = { .ptr = (const proven_byte_t *)res.value.ptr, .size = (size_t)n };
        rubraview_ini_set_int(arena, &doc, section, PROVEN_LIT("width"), sizes->items[i].width);
        rubraview_ini_set_int(arena, &doc, section, PROVEN_LIT("height"), sizes->items[i].height);
        rubraview_ini_set_int(arena, &doc, section, PROVEN_LIT("x"), sizes->items[i].across);
        rubraview_ini_set_int(arena, &doc, section, PROVEN_LIT("y"), sizes->items[i].down);
    }
    return rubraview_ini_serialize(arena, &doc);
}

bool rubraview_winsizes_add(rubraview_winsizes_t *sizes, rubraview_winsize_t size) {
    if (!sizes || !rubraview_winsize_valid(&size) || sizes->count >= RUBRAVIEW_WINSIZES_MAX) return false;
    for (size_t i = 0; i < sizes->count; ++i) if (same(&sizes->items[i], &size)) return false;
    sizes->items[sizes->count++] = size;
    return true;
}

bool rubraview_winsizes_remove(rubraview_winsizes_t *sizes, size_t index) {
    if (!sizes || index >= sizes->count) return false;
    for (size_t i = index; i + 1 < sizes->count; ++i) sizes->items[i] = sizes->items[i + 1];
    sizes->count--;
    return true;
}

/* Where a side of `length` stands in `room_from`..+`room` as thousandths, and back. */
static int32_t share_of(int32_t at, int32_t from, int32_t room) {
    if (room <= 0) return 500;
    long long v = llround((double)(at - from) * 1000.0 / (double)room);
    return (int32_t)(v < 0 ? 0 : v > 1000 ? 1000 : v);
}
static int32_t place_of(int32_t share, int32_t from, int32_t room) {
    return room <= 0 ? from : from + (int32_t)llround((double)room * (double)share / 1000.0);
}

rubraview_winsize_t rubraview_winsize_of(rubraview_irect_t work, rubraview_irect_t window) {
    return (rubraview_winsize_t){
        .width = window.width, .height = window.height,
        .across = share_of(window.x, work.x, work.width - window.width),
        .down = share_of(window.y, work.y, work.height - window.height),
    };
}

bool rubraview_winsize_fits(const rubraview_winsize_t *size, rubraview_irect_t work) {
    return size && size->width <= work.width && size->height <= work.height;
}

static int32_t clamp_into(int32_t at, int32_t length, int32_t from, int32_t room_len) {
    if (at + length > from + room_len) at = from + room_len - length;
    if (at < from) at = from;
    return at;
}

bool rubraview_winsize_target(const rubraview_winsize_t *size, rubraview_winsize_mode_t mode, rubraview_irect_t work,
                              rubraview_irect_t window, rubraview_irect_t *out) {
    if (out) *out = window;
    if (!size || !out || work.width <= 0 || work.height <= 0) return false;
    int32_t w = mode == RUBRAVIEW_WINSIZE_PLACE ? window.width : size->width;
    int32_t h = mode == RUBRAVIEW_WINSIZE_PLACE ? window.height : size->height;
    if (w > work.width || h > work.height || w <= 0 || h <= 0) return false;
    rubraview_irect_t r = { .width = w, .height = h };
    if (mode == RUBRAVIEW_WINSIZE_SIZE) {
        r.x = clamp_into(window.x, w, work.x, work.width);
        r.y = clamp_into(window.y, h, work.y, work.height);
    } else {
        r.x = place_of(size->across, work.x, work.width - w);
        r.y = place_of(size->down, work.y, work.height - h);
    }
    *out = r;
    return true;
}

rubraview_winsizes_grid_t rubraview_winsizes_grid(size_t count, double avail_width, double aspect, double touch,
                                                  double label_height, double gap) {
    rubraview_winsizes_grid_t g = { .label_height = label_height, .gap = gap };
    if (!(aspect > 0.0)) aspect = 16.0 / 9.0;
    if (!(touch > 0.0)) touch = 44.0;
    /* the shorter side at the touch floor */
    double w = aspect >= 1.0 ? touch * aspect : touch;
    double ph = aspect >= 1.0 ? touch : touch / aspect;
    size_t cols = avail_width + gap >= w + gap ? (size_t)floor((avail_width + gap) / (w + gap)) : 1;
    if (cols < 1) cols = 1;
    if (count > 0 && cols > count) cols = count;
    double grown = cols > 0 ? (avail_width - gap * (double)(cols - 1)) / (double)cols : w;
    if (grown > w * 1.5) grown = w * 1.5;
    if (grown > w) { ph *= grown / w; w = grown; }   /* widened together, the shape kept */
    g.tile_width = w;
    g.picture_height = ph;
    g.tile_height = ph + label_height;
    g.columns = cols;
    g.rows = count == 0 ? 0 : (count + cols - 1) / cols;
    g.content_height = g.rows == 0 ? 0.0 : (double)g.rows * g.tile_height + (double)(g.rows - 1) * gap;
    return g;
}

rubraview_winsizes_grid_t rubraview_winsizes_grid_fit(size_t count, double avail_width, double avail_height, double aspect,
                                                      double touch, double most, double label_height, double gap) {
    if (!(most > 1.0)) most = 1.0;
    for (int step = 40; step > 0; --step) {   /* from `most` down to the floor, in fortieths */
        double t = touch * (1.0 + (most - 1.0) * (double)step / 40.0);
        rubraview_winsizes_grid_t g = rubraview_winsizes_grid(count, avail_width, aspect, t, label_height, gap);
        if (g.content_height <= avail_height && g.tile_width <= avail_width) return g;
    }
    return rubraview_winsizes_grid(count, avail_width, aspect, touch, label_height, gap);
}

rubraview_rect_t rubraview_winsizes_tile(const rubraview_winsizes_grid_t *grid, size_t index, double x0, double y0) {
    if (!grid || grid->columns == 0) return (rubraview_rect_t){0};
    size_t col = index % grid->columns, row = index / grid->columns;
    return (rubraview_rect_t){ x0 + (double)col * (grid->tile_width + grid->gap), y0 + (double)row * (grid->tile_height + grid->gap),
                               grid->tile_width, grid->tile_height };
}

rubraview_rect_t rubraview_winsizes_miniature(rubraview_rect_t picture, rubraview_irect_t work, rubraview_irect_t target) {
    if (work.width <= 0 || work.height <= 0) return picture;
    double sx = picture.width / (double)work.width, sy = picture.height / (double)work.height;
    double w = fmax(3.0, (double)target.width * sx), h = fmax(3.0, (double)target.height * sy);
    if (w > picture.width) w = picture.width;
    if (h > picture.height) h = picture.height;
    double x = picture.x + (double)(target.x - work.x) * sx, y = picture.y + (double)(target.y - work.y) * sy;
    if (x + w > picture.x + picture.width) x = picture.x + picture.width - w;
    if (y + h > picture.y + picture.height) y = picture.y + picture.height - h;
    if (x < picture.x) x = picture.x;
    if (y < picture.y) y = picture.y;
    return (rubraview_rect_t){ x, y, w, h };
}
