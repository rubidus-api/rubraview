#include "rubraview/core.h"
#include "rubraview/picker.h"
#include "rubraview/lang.h"
#include <stdio.h>
#include "rubraview/glob.h"
#include "rubraview/path.h"
#include "rubraview/sort.h"
#include <ctype.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

bool rubraview_picker_is_places(proven_u8str_view_t dir) {
    return proven_u8str_view_eq(dir, proven_u8str_view_from_cstr(RUBRAVIEW_PICKER_PLACES));
}

bool rubraview_picker_is_recent(proven_u8str_view_t dir) {
    return proven_u8str_view_eq(dir, proven_u8str_view_from_cstr(RUBRAVIEW_PICKER_RECENT));
}

bool rubraview_picker_is_desktop(proven_u8str_view_t dir) {
    return proven_u8str_view_eq(dir, proven_u8str_view_from_cstr(RUBRAVIEW_PICKER_DESKTOP));
}

proven_u8str_view_t rubraview_picker_parent(proven_u8str_view_t dir) {
    const proven_u8str_view_t none = PROVEN_LIT("");
    const proven_u8str_view_t places = PROVEN_LIT(RUBRAVIEW_PICKER_PLACES);
    if (!dir.ptr || dir.size == 0 || rubraview_picker_is_places(dir)) return none;
    if (rubraview_picker_is_recent(dir) || rubraview_picker_is_desktop(dir)) return places;

    size_t len = dir.size;
    while (len > 0 && rubraview_path_is_sep(dir.ptr[len - 1])) --len;
    if (len == 0) return places;                                   /* "/" */
    if (len == 2 && dir.ptr[1] == ':') return places;              /* "C:", "C:/" */
    if (dir.size >= 2 && rubraview_path_is_sep(dir.ptr[0]) && rubraview_path_is_sep(dir.ptr[1])) {
        /* "//server/share" is a root too: count the names after the "//". */
        size_t names = 0;
        bool in_name = false;
        for (size_t i = 2; i < len; ++i) {
            bool sep = rubraview_path_is_sep(dir.ptr[i]);
            if (!sep && !in_name) ++names;
            in_name = !sep;
        }
        if (names <= 1) return places;
        if (names == 2) {   /* RV-326 (R375): a share's parent is its server, listing its shares */
            proven_u8str_view_t server;
            (void)rubraview_path_unc((proven_u8str_view_t){ .ptr = dir.ptr, .size = len }, &server, NULL);
            return (proven_u8str_view_t){ .ptr = dir.ptr, .size = (size_t)(server.ptr + server.size - dir.ptr) };
        }
    }
    proven_u8str_view_t parent = rubraview_path_dirname((proven_u8str_view_t){ .ptr = dir.ptr, .size = len });
    return parent.size > 0 ? parent : places;
}

static char fold(char c) {
    if (c == '\\') return '/';
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

bool rubraview_picker_inside_archive(proven_u8str_view_t dir, proven_u8str_view_t archive_path, proven_u8str_view_t *out_inner) {
    size_t n = archive_path.size;
    while (n > 0 && rubraview_path_is_sep(archive_path.ptr[n - 1])) --n;
    if (n == 0 || !dir.ptr || dir.size < n) return false;
    for (size_t i = 0; i < n; ++i) {
        if (fold(dir.ptr[i]) != fold(archive_path.ptr[i])) return false;
    }
    if (dir.size > n && !rubraview_path_is_sep(dir.ptr[n])) return false;   /* "Big.cbz2" is another file */
    size_t start = n, end = dir.size;
    while (start < end && rubraview_path_is_sep(dir.ptr[start])) ++start;
    while (end > start && rubraview_path_is_sep(dir.ptr[end - 1])) --end;
    if (out_inner) *out_inner = (proven_u8str_view_t){ .ptr = dir.ptr + start, .size = end - start };
    return true;
}

/* The part of `name` after the folder `inner`, when the page is inside it.
   Separators alike; the book's own names are compared as they are. */
static bool after_folder(proven_u8str_view_t name, proven_u8str_view_t inner, proven_u8str_view_t *rest) {
    if (inner.size == 0) { *rest = name; return true; }
    if (name.size <= inner.size + 1) return false;
    for (size_t i = 0; i < inner.size; ++i) {
        char a = name.ptr[i], b = inner.ptr[i];
        if (a == b || (rubraview_path_is_sep(a) && rubraview_path_is_sep(b))) continue;
        return false;
    }
    if (!rubraview_path_is_sep(name.ptr[inner.size])) return false;
    *rest = (proven_u8str_view_t){ .ptr = name.ptr + inner.size + 1, .size = name.size - inner.size - 1 };
    return true;
}

static proven_u8str_view_t join3(proven_arena_t *arena, proven_u8str_view_t a, proven_u8str_view_t b, proven_u8str_view_t c) {
    proven_u8str_view_t ab = b.size > 0 ? rubraview_path_join(arena, a, b) : a;
    return rubraview_path_join(arena, ab, c);
}

rubraview_archive_level_t rubraview_picker_archive_level(proven_arena_t *arena, proven_u8str_view_t archive_path,
                                                         const rubraview_page_ref_t *pages, size_t page_count,
                                                         proven_u8str_view_t inner) {
    rubraview_archive_level_t level = {0};
    if (!arena || !pages || page_count == 0) return level;
    proven_result_mem_mut_t er = rubraview_arena_alloc_array(arena, page_count, sizeof(rubraview_fs_entry_t));
    proven_result_mem_mut_t pr = rubraview_arena_alloc_array(arena, page_count, sizeof(size_t));
    proven_result_mem_mut_t fr = rubraview_arena_alloc_array(arena, page_count, sizeof(proven_u8str_view_t));
    if (!proven_is_ok(er.err) || !proven_is_ok(pr.err) || !proven_is_ok(fr.err)) return level;
    rubraview_fs_entry_t *entries = (rubraview_fs_entry_t*)(void*)er.value.ptr;
    size_t *page_of = (size_t*)(void*)pr.value.ptr;
    proven_u8str_view_t *folders = (proven_u8str_view_t*)(void*)fr.value.ptr;

    /* Folders first, in the order the book reaches them; a folder's pages
       are together, so only the last one found needs comparing. */
    size_t folder_count = 0;
    for (size_t i = 0; i < page_count; ++i) {
        proven_u8str_view_t rest;
        if (!after_folder(pages[i].name, inner, &rest)) continue;
        size_t cut = 0;
        while (cut < rest.size && !rubraview_path_is_sep(rest.ptr[cut])) ++cut;
        if (cut == rest.size || cut == 0) continue;   /* a page here, or an empty part */
        proven_u8str_view_t folder = { .ptr = rest.ptr, .size = cut };
        if (folder_count > 0 && folders[folder_count - 1].size == cut &&
            proven_sys_mem_cmp(folders[folder_count - 1].ptr, folder.ptr, cut) == 0) continue;
        folders[folder_count++] = folder;
    }
    size_t count = 0;
    for (size_t f = 0; f < folder_count; ++f) {
        entries[count] = (rubraview_fs_entry_t){
            .name = folders[f], .path = join3(arena, archive_path, inner, folders[f]), .is_directory = true,
        };
        page_of[count++] = RUBRAVIEW_PICKER_NOT_A_PAGE;
    }
    for (size_t i = 0; i < page_count; ++i) {
        proven_u8str_view_t rest;
        if (!after_folder(pages[i].name, inner, &rest) || rest.size == 0) continue;
        bool nested = false;
        for (size_t k = 0; k < rest.size && !nested; ++k) nested = rubraview_path_is_sep(rest.ptr[k]);
        if (nested) continue;
        entries[count] = (rubraview_fs_entry_t){ .name = rest, .path = join3(arena, archive_path, inner, rest) };
        page_of[count++] = i;
    }
    level.listing = (rubraview_fs_listing_t){ .entries = entries, .count = count };
    level.page_of = page_of;
    return level;
}

static bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

proven_u8str_view_t rubraview_picker_typed_path(proven_arena_t *arena, proven_u8str_view_t typed, proven_u8str_view_t current) {
    const proven_u8str_view_t none = PROVEN_LIT("");
    if (!arena || !typed.ptr) return none;
    const char *p = (const char *)typed.ptr;
    size_t n = typed.size;
    while (n > 0 && is_space(p[0])) { ++p; --n; }
    while (n > 0 && is_space(p[n - 1])) --n;
    if (n >= 2 && p[0] == '"' && p[n - 1] == '"') { ++p; n -= 2; }
    while (n > 0 && is_space(p[0])) { ++p; --n; }
    while (n > 0 && is_space(p[n - 1])) --n;
    if (n == 0) return none;

    bool drive = n >= 2 && p[1] == ':' && ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z'));
    /* A trailing separator goes, but "/" and "C:/" are roots and keep theirs. */
    size_t keep = drive ? 3 : 1;
    while (n > keep && rubraview_path_is_sep(p[n - 1])) --n;

    proven_u8str_view_t cleaned = { .ptr = (const proven_byte_t *)p, .size = n };
    if (drive && n == 2) cleaned = rubraview_path_join(arena, cleaned, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)"/", .size = 1 });
    else if (!drive && !rubraview_path_is_sep(p[0]) && current.size > 0 && !rubraview_picker_is_places(current) &&
             !rubraview_picker_is_recent(current) && !rubraview_picker_is_desktop(current)) {
        cleaned = rubraview_path_join(arena, current, cleaned);
    }
    if ((const char *)cleaned.ptr == p) {
        /* A slice of what was typed: copied, so the OS gets its NUL. */
        proven_result_mem_mut_t res = proven_arena_alloc(arena, n + 1);
        if (!proven_is_ok(res.err)) return none;
        proven_sys_mem_copy(res.value.ptr, p, n);
        res.value.ptr[n] = '\0';
        cleaned = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)(const char*)res.value.ptr, .size = n };
    }
    return cleaned;
}

size_t rubraview_picker_crumbs_first(const double *widths, size_t n, double gap, double room, double more_w) {
    if (n == 0) return 0;
    double all = 0.0;
    for (size_t i = 0; i < n; ++i) all += widths[i] + gap;
    if (all <= room) return 0;
    double tail = more_w + gap;   /* the chip standing for those left out, then the last ones */
    size_t first = n;
    while (first > 1 && tail + widths[first - 1] + gap <= room) tail += widths[--first] + gap;
    return first < n ? first : n - 1;
}

rubraview_hstrip_t rubraview_hstrip_layout(double x, double y, double width, double height,
                                           double arrow_w, double content_w, double scroll) {
    rubraview_hstrip_t out = {
        .x = x, .y = y, .width = width > 0.0 ? width : 0.0, .height = height > 0.0 ? height : 0.0,
        .view_x = x, .view_w = width > 0.0 ? width : 0.0,
    };
    if (out.width <= 0.0 || out.height <= 0.0 || content_w <= out.width + 0.5) return out;

    double aw = arrow_w > 0.0 ? arrow_w : 0.0;
    if (aw * 2.0 > out.width * 0.5) aw = out.width * 0.25;
    out.overflow = true;
    out.arrow_w = aw;
    out.view_x = x + aw;
    out.view_w = out.width - 2.0 * aw;
    out.max_scroll = content_w > out.view_w ? content_w - out.view_w : 0.0;
    if (scroll < 0.0) scroll = 0.0;
    if (scroll > out.max_scroll) scroll = out.max_scroll;
    out.scroll = scroll;
    out.can_left = scroll > 0.5;
    out.can_right = scroll < out.max_scroll - 0.5;
    return out;
}

double rubraview_hstrip_step(const rubraview_hstrip_t *strip, int dir) {
    if (!strip || !strip->overflow) return 0.0;
    double step = strip->view_w * 0.65;
    if (step < 60.0) step = 60.0;
    double next = strip->scroll + (dir < 0 ? -step : step);
    if (next < 0.0) next = 0.0;
    if (next > strip->max_scroll) next = strip->max_scroll;
    return next;
}

int rubraview_hstrip_hit_arrow(const rubraview_hstrip_t *strip, double px, double py) {
    if (!strip || !strip->overflow) return 0;
    if (py < strip->y || py >= strip->y + strip->height) return 0;
    if (px >= strip->x && px < strip->view_x) return -1;
    if (px >= strip->view_x + strip->view_w && px < strip->x + strip->width) return 1;
    return 0;
}

rubraview_favpop_layout_t rubraview_favpop_place(double top, double win_w, double win_h, double dpi) {
    if (dpi <= 0.0) dpi = 1.0;
    double w = win_w > 0.0 ? win_w : 0.0;
    double h = win_h > top ? win_h - top : 0.0;
    double pad = 12.0 * dpi;
    double head_h = fmin(48.0 * dpi, h);
    double sub_h = 34.0 * dpi;
    double row_h = 46.0 * dpi;
    double row_gap = 6.0 * dpi;
    double sb_w = 18.0 * dpi;

    rubraview_favpop_layout_t lo = {
        .popup = { 0.0, top, w, h },
        .header = { 0.0, top, w, head_h },
        .row_h = row_h,
        .row_gap = row_gap,
        .sb_w = sb_w,
    };

    double btn_h = fmax(0.0, head_h - 8.0 * dpi);
    double close_w = fmin(48.0 * dpi, fmax(0.0, w - 2.0 * pad));
    double manage_w = fmin(112.0 * dpi, fmax(0.0, w - 2.0 * pad - close_w - 8.0 * dpi));
    lo.close_btn = (rubraview_rect_t){ fmax(0.0, w - pad - close_w), top + 4.0 * dpi, close_w, btn_h };
    lo.manage_btn = (rubraview_rect_t){ fmax(0.0, lo.close_btn.x - 8.0 * dpi - manage_w), top + 4.0 * dpi, manage_w, btn_h };

    double body_y = top + head_h;
    double body_h = fmax(0.0, h - head_h);
    double div_w = fmax(1.0, floor(dpi + 0.5));
    double div_x = floor(w * 0.5);
    if (div_x + div_w > w) div_w = fmax(0.0, w - div_x);

    lo.divider = (rubraview_rect_t){ div_x, body_y, div_w, body_h };
    lo.left_pane = (rubraview_rect_t){ 0.0, body_y, fmax(0.0, div_x), body_h };
    lo.right_pane = (rubraview_rect_t){ div_x + div_w, body_y, fmax(0.0, w - (div_x + div_w)), body_h };

    double l_pad = fmin(pad, lo.left_pane.width * 0.25);
    double l_sb_w = fmin(sb_w, fmax(0.0, lo.left_pane.width - 2.0 * l_pad));
    double l_inner_w = fmax(0.0, lo.left_pane.width - l_pad - l_sb_w - 6.0 * dpi);
    double l_head_h = fmin(sub_h, body_h);
    lo.left_heading = (rubraview_rect_t){ lo.left_pane.x + l_pad, body_y + 4.0 * dpi, l_inner_w, fmax(0.0, l_head_h - 4.0 * dpi) };
    double star_y = body_y + l_head_h;
    double star_h = fmin(row_h, fmax(0.0, body_y + body_h - star_y));
    /* R359: folder | picked files side by side; one over the other when a half would be under 200 px (VM: cut at 560 px) */
    double half_gap = 6.0 * dpi, star_w = fmax(0.0, (l_inner_w - half_gap) * 0.5);
    bool stacked = star_w < 200.0 * dpi;
    double file_y = star_y;
    if (stacked) {
        star_w = l_inner_w;
        file_y = fmin(star_y + star_h + row_gap, body_y + body_h);
    }
    double file_h = fmin(star_h, fmax(0.0, body_y + body_h - file_y));
    lo.star_btn = (rubraview_rect_t){ lo.left_pane.x + l_pad, star_y, star_w, star_h };
    lo.file_btn = (rubraview_rect_t){ lo.left_pane.x + l_pad + l_inner_w - star_w, file_y, star_w, file_h };

    double l_list_y = file_y + file_h + row_gap;
    double l_list_h = fmax(0.0, body_y + body_h - l_list_y - fmin(pad, body_h));
    lo.left_list = (rubraview_rect_t){ lo.left_pane.x + l_pad, l_list_y, l_inner_w, l_list_h };
    lo.left_sb = (rubraview_rect_t){ fmax(lo.left_pane.x, lo.left_pane.x + lo.left_pane.width - l_sb_w - 4.0 * dpi),
                                     l_list_y, l_sb_w, l_list_h };

    double r_pad = fmin(pad, lo.right_pane.width * 0.25);
    double r_sb_w = fmin(sb_w, fmax(0.0, lo.right_pane.width - 2.0 * r_pad));
    double r_inner_w = fmax(0.0, lo.right_pane.width - r_pad - r_sb_w - 6.0 * dpi);
    double r_head_h = fmin(sub_h, body_h);
    lo.right_heading = (rubraview_rect_t){ lo.right_pane.x + r_pad, body_y + 4.0 * dpi, r_inner_w, fmax(0.0, r_head_h - 4.0 * dpi) };
    double r_list_y = body_y + r_head_h;
    double r_list_h = fmax(0.0, body_y + body_h - r_list_y - fmin(pad, body_h));
    lo.right_list = (rubraview_rect_t){ lo.right_pane.x + r_pad, r_list_y, r_inner_w, r_list_h };
    lo.right_sb = (rubraview_rect_t){ fmax(lo.right_pane.x, lo.right_pane.x + lo.right_pane.width - r_sb_w - 4.0 * dpi),
                                      r_list_y, r_sb_w, r_list_h };

    double step = row_h + row_gap;
    if (l_list_h >= row_h * 0.5) {
        size_t n = (size_t)((l_list_h + row_gap) / step);
        lo.left_vis_rows = n > 0 ? n : 1;
    }
    if (r_list_h >= row_h * 0.5) {
        size_t n = (size_t)((r_list_h + row_gap) / step);
        lo.right_vis_rows = n > 0 ? n : 1;
    }
    return lo;
}

static rubraview_favpop_hit_t favpop_list_hit(rubraview_rect_t list, double row_h, double row_gap,
                                              double px, double py, size_t first, size_t count,
                                              rubraview_favpop_hit_t kind, size_t *out_index) {
    if (!rubraview_rect_contains(list, px, py) || row_h <= 0.0) return RUBRAVIEW_FAVPOP_HIT_NONE;
    double step = row_h + row_gap;
    if (step <= 0.0) return RUBRAVIEW_FAVPOP_HIT_NONE;
    double rel_y = py - list.y;
    size_t k = (size_t)(rel_y / step);
    double in_row = rel_y - (double)k * step;
    if (in_row >= row_h || first + k >= count) return RUBRAVIEW_FAVPOP_HIT_NONE;
    if (out_index) *out_index = first + k;
    return kind;
}

rubraview_favpop_hit_t rubraview_favpop_hit(const rubraview_favpop_layout_t *lo,
                                            double px, double py,
                                            size_t fav_first, size_t fav_count,
                                            size_t place_first, size_t place_count,
                                            size_t *out_index) {
    if (out_index) *out_index = 0;
    if (!lo || !rubraview_rect_contains(lo->popup, px, py)) return RUBRAVIEW_FAVPOP_HIT_NONE;
    if (rubraview_rect_contains(lo->manage_btn, px, py)) return RUBRAVIEW_FAVPOP_HIT_MANAGE;
    if (rubraview_rect_contains(lo->close_btn, px, py)) return RUBRAVIEW_FAVPOP_HIT_CLOSE;
    if (rubraview_rect_contains(lo->star_btn, px, py)) return RUBRAVIEW_FAVPOP_HIT_STAR_TOGGLE;
    if (rubraview_rect_contains(lo->file_btn, px, py)) return RUBRAVIEW_FAVPOP_HIT_FILE_STAR;
    if (rubraview_rect_contains(lo->left_sb, px, py)) return RUBRAVIEW_FAVPOP_HIT_LEFT_SB;
    if (rubraview_rect_contains(lo->right_sb, px, py)) return RUBRAVIEW_FAVPOP_HIT_RIGHT_SB;
    rubraview_favpop_hit_t hit = favpop_list_hit(lo->left_list, lo->row_h, lo->row_gap, px, py,
                                                 fav_first, fav_count, RUBRAVIEW_FAVPOP_HIT_FAV_ROW, out_index);
    if (hit != RUBRAVIEW_FAVPOP_HIT_NONE) return hit;
    return favpop_list_hit(lo->right_list, lo->row_h, lo->row_gap, px, py,
                           place_first, place_count, RUBRAVIEW_FAVPOP_HIT_PLACE_ROW, out_index);
}

size_t rubraview_flow_inline(const double *widths, size_t n, double gap, double room, uint32_t *row_of, double *x_of) {
    if (!widths || n == 0) return 0;
    uint32_t row = 0;
    double x = 0.0;
    for (size_t i = 0; i < n; ++i) {
        if (x > 0.0 && x + widths[i] > room) { ++row; x = 0.0; }
        if (row_of) row_of[i] = row;
        if (x_of) x_of[i] = x;
        x += widths[i] + gap;
    }
    return (size_t)row + 1u;
}

double rubraview_favpop_chip_row_step(double dpi) {
    if (dpi <= 0.0) dpi = 1.0;
    return (34.0 + 6.0) * dpi;
}

size_t rubraview_favpop_chips_layout(rubraview_rect_t list, const double *text_widths, size_t count, double dpi,
                                     rubraview_favchip_rect_t *out, size_t *out_vis_rows) {
    if (dpi <= 0.0) dpi = 1.0;
    double chip_h = 34.0 * dpi;
    double gap = 6.0 * dpi;
    double step = chip_h + gap;
    if (out_vis_rows) {
        size_t vis = list.height >= chip_h * 0.5 ? (size_t)((list.height + gap) / step) : 0;
        *out_vis_rows = vis > 0 ? vis : 1;
    }
    if (!text_widths || count == 0 || list.width <= 0.0) return 0;

    double pad_l = 10.0 * dpi;
    double btn_w = 26.0 * dpi;
    double inner_gap = 4.0 * dpi;
    double min_w = 84.0 * dpi;
    double widths[128];
    uint32_t rows[128];
    double xs[128];
    size_t n = count <= 128 ? count : 128;
    for (size_t i = 0; i < n; ++i) {
        double tw = text_widths[i] > 0.0 ? text_widths[i] : 0.0;
        double cw = pad_l + tw + inner_gap + 2.0 * btn_w + inner_gap;
        if (cw < min_w) cw = min_w;
        if (cw > list.width) cw = list.width;
        widths[i] = cw;
    }
    size_t total_rows = rubraview_flow_inline(widths, n, gap, list.width, rows, xs);
    if (out) {
        for (size_t i = 0; i < n; ++i) {
            double cx = list.x + xs[i];
            double cy = list.y + (double)rows[i] * step;
            double cw = widths[i];
            double bw = cw >= 2.0 * btn_w + 24.0 * dpi ? btn_w : fmax(16.0 * dpi, cw * 0.25);
            double del_x = cx + cw - bw - 2.0 * dpi;
            double edit_x = del_x - bw - 1.0 * dpi;
            double open_w = fmax(0.0, edit_x - cx);
            out[i] = (rubraview_favchip_rect_t){
                .chip     = { cx, cy, cw, chip_h },
                .open_btn = { cx, cy, open_w, chip_h },
                .edit_btn = { edit_x, cy + 2.0 * dpi, bw, chip_h - 4.0 * dpi },
                .del_btn  = { del_x, cy + 2.0 * dpi, bw, chip_h - 4.0 * dpi },
                .row      = rows[i],
            };
        }
    }
    return total_rows;
}

rubraview_favchip_part_t rubraview_favpop_chips_hit(rubraview_rect_t list, const rubraview_favchip_rect_t *chips, size_t count,
                                                    size_t first_row, double row_step, double px, double py, size_t *out_index) {
    if (out_index) *out_index = 0;
    if (!chips || count == 0 || !rubraview_rect_contains(list, px, py)) return RUBRAVIEW_FAVCHIP_NONE;
    double dy = (double)first_row * row_step;
    for (size_t i = 0; i < count; ++i) {
        rubraview_rect_t c = chips[i].chip;
        c.y -= dy;
        if (!rubraview_rect_contains(c, px, py)) continue;
        if (out_index) *out_index = i;
        rubraview_rect_t db = chips[i].del_btn; db.y -= dy;
        if (rubraview_rect_contains(db, px, py)) return RUBRAVIEW_FAVCHIP_DELETE;
        rubraview_rect_t eb = chips[i].edit_btn; eb.y -= dy;
        if (rubraview_rect_contains(eb, px, py)) return RUBRAVIEW_FAVCHIP_EDIT;
        return RUBRAVIEW_FAVCHIP_OPEN;
    }
    return RUBRAVIEW_FAVCHIP_NONE;
}

size_t rubraview_favpop_chips_drop_index(rubraview_rect_t list, const rubraview_favchip_rect_t *chips, size_t count,
                                         size_t first_row, double row_step, double px, double py) {
    (void)list;
    if (!chips || count == 0) return 0;
    double dy = (double)first_row * row_step;
    double adj_y = py + dy;
    /* Find the chip whose row matches adj_y; pick before/after by its horizontal midpoint. */
    size_t best_row_idx = SIZE_MAX;
    double best_row_dist = 1e30;
    for (size_t i = 0; i < count; ++i) {
        double mid_y = chips[i].chip.y + chips[i].chip.height * 0.5;
        double dist = fabs(adj_y - mid_y);
        if (dist < best_row_dist) { best_row_dist = dist; best_row_idx = i; }
    }
    if (best_row_idx == SIZE_MAX) return count - 1;
    uint32_t target_row = chips[best_row_idx].row;
    size_t last_in_row = best_row_idx;
    for (size_t i = 0; i < count; ++i) {
        if (chips[i].row != target_row) continue;
        last_in_row = i;
        double mid_x = chips[i].chip.x + chips[i].chip.width * 0.5;
        if (px < mid_x) return i;
    }
    return last_in_row;
}

size_t rubraview_favpop_chips_nav(const rubraview_favchip_rect_t *chips, size_t count, size_t current, int dx, int dy) {
    if (!chips || count == 0) return SIZE_MAX;
    if (current >= count) return 0;
    if (dx < 0) return current > 0 ? current - 1 : 0;
    if (dx > 0) return current + 1 < count ? current + 1 : count - 1;
    if (dy == 0) return current;
    uint32_t row = chips[current].row;
    double cx = chips[current].chip.x + chips[current].chip.width * 0.5;
    int target_row = -1;
    for (size_t i = 0; i < count; ++i) {
        int r = (int)chips[i].row;
        if (dy < 0) {
            if (r < (int)row && r > target_row) target_row = r;
        } else {
            if (r > (int)row && (target_row < 0 || r < target_row)) target_row = r;
        }
    }
    if (target_row < 0) return current;
    size_t best = current;
    double best_dist = 1e30;
    for (size_t i = 0; i < count; ++i) {
        if ((int)chips[i].row != target_row) continue;
        double mx = chips[i].chip.x + chips[i].chip.width * 0.5;
        double d = fabs(mx - cx);
        if (d < best_dist) { best_dist = d; best = i; }
    }
    return best;
}

rubraview_breadcrumbs_t rubraview_picker_breadcrumbs(proven_u8str_view_t path) {
    rubraview_breadcrumbs_t crumbs = {0};
    if (!path.ptr || path.size == 0) return crumbs;

    crumbs.items[0].label = proven_u8str_view_from_bytes(T("PC"), proven_cstr_len(T("PC")));
    crumbs.items[0].prefix = PROVEN_LIT(RUBRAVIEW_PICKER_PLACES);
    crumbs.count = 1;
    if (rubraview_picker_is_places(path)) return crumbs;
    if (rubraview_picker_is_recent(path)) {
        crumbs.items[1].label = proven_u8str_view_from_bytes(T("Recent"), proven_cstr_len(T("Recent")));
        crumbs.items[1].prefix = PROVEN_LIT(RUBRAVIEW_PICKER_RECENT);
        crumbs.count = 2;
        return crumbs;
    }
    if (rubraview_picker_is_desktop(path)) {
        crumbs.items[1].label = proven_u8str_view_from_bytes(T("Desktop"), proven_cstr_len(T("Desktop")));
        crumbs.items[1].prefix = PROVEN_LIT(RUBRAVIEW_PICKER_DESKTOP);
        crumbs.count = 2;
        return crumbs;
    }

    size_t start = 0;
    for (size_t i = 0; i <= path.size; ++i) {
        bool at_end = (i == path.size);
        if (!at_end && !rubraview_path_is_sep(path.ptr[i])) continue;

        if (i > start) {
            if (crumbs.count >= RUBRAVIEW_PICKER_MAX_CRUMBS) break;
            crumbs.items[crumbs.count].label = (proven_u8str_view_t){ .ptr = path.ptr + start, .size = i - start };
            /* The prefix runs from the start of the path through this
               segment, so tapping a crumb navigates straight there. */
            bool drive_root = (start == 0 && i == 2 && path.ptr[1] == ':' && !at_end);
            crumbs.items[crumbs.count].prefix = (proven_u8str_view_t){ .ptr = path.ptr, .size = drive_root ? i + 1 : i };
            crumbs.count++;
        }
        start = i + 1;
    }

    return crumbs;
}

rubraview_picker_t rubraview_picker_create(const rubraview_fs_listing_t *listing,
                                           double tile_extent, double viewport_extent, int32_t columns) {
    return (rubraview_picker_t){
        .listing = listing,
        .tile_extent = tile_extent > 0.0 ? tile_extent : 1.0,
        .viewport_extent = viewport_extent > 0.0 ? viewport_extent : 0.0,
        .scroll_offset = 0.0,
        .columns = columns > 0 ? columns : 1,
        .focus = 0,
        .multi_select = false,
        .selected = NULL,
        .mode = RUBRAVIEW_PICK_SINGLE,
        .range_anchor = RUBRAVIEW_PICKER_NO_ANCHOR,
    };
}

/* The grid scrolls by rows, so the virtual range works in rows and is
   then expanded back into item indices. */
static size_t row_count(const rubraview_picker_t *picker) {
    if (!picker->listing || picker->listing->count == 0) return 0;
    size_t columns = (size_t)picker->columns;
    return (picker->listing->count + columns - 1) / columns;
}

rubraview_virtual_range_t rubraview_picker_visible(const rubraview_picker_t *picker) {
    rubraview_virtual_range_t empty = { .first = 0, .count = 0 };
    if (!picker || !picker->listing || picker->listing->count == 0) return empty;

    rubraview_virtual_range_t rows = rubraview_virtual_range(row_count(picker), picker->tile_extent,
                                                             picker->viewport_extent, picker->scroll_offset, 1);
    if (rows.count == 0) return empty;

    size_t columns = (size_t)picker->columns;
    size_t first_item = rows.first * columns;
    size_t item_count = rows.count * columns;
    if (first_item >= picker->listing->count) return empty;
    if (first_item + item_count > picker->listing->count) {
        item_count = picker->listing->count - first_item;
    }

    return (rubraview_virtual_range_t){ .first = first_item, .count = item_count };
}

void rubraview_picker_scroll_by(rubraview_picker_t *picker, double delta) {
    if (!picker) return;
    picker->scroll_offset = rubraview_virtual_clamp_offset(row_count(picker), picker->tile_extent,
                                                            picker->viewport_extent,
                                                            picker->scroll_offset + delta);
}

void rubraview_picker_reveal_focus(rubraview_picker_t *picker) {
    if (!picker || !picker->listing || picker->listing->count == 0) return;

    size_t row = picker->focus / (size_t)picker->columns;
    double target = rubraview_virtual_scroll_to(row, picker->tile_extent, picker->viewport_extent, picker->scroll_offset);
    picker->scroll_offset = rubraview_virtual_clamp_offset(row_count(picker), picker->tile_extent,
                                                            picker->viewport_extent, target);
}

void rubraview_picker_page(rubraview_picker_t *picker, bool down) {
    if (!picker || !picker->listing || picker->listing->count == 0) return;
    size_t count = picker->listing->count, columns = picker->columns > 0 ? (size_t)picker->columns : 1;
    size_t rows = picker->tile_extent > 0.0 ? (size_t)(picker->viewport_extent / picker->tile_extent) : 1;
    if (rows < 1) rows = 1;
    size_t step = rows * columns;
    if (picker->focus >= count) picker->focus = count - 1;
    if (down) picker->focus = picker->focus + step < count ? picker->focus + step : count - 1;
    else      picker->focus = picker->focus >= step ? picker->focus - step : picker->focus >= columns ? picker->focus % columns : 0;
    rubraview_picker_reveal_focus(picker);
}

bool rubraview_picker_type_ahead(rubraview_picker_t *picker, char letter) {
    if (!picker || !picker->listing || picker->listing->count == 0) return false;

    int wanted = rubraview_ascii_tolower((unsigned char)letter);
    size_t count = picker->listing->count;

    /* Start after the current focus so pressing the same letter again
       steps to the next match rather than sticking on the first. */
    for (size_t step = 1; step <= count; ++step) {
        size_t index = (picker->focus + step) % count;
        proven_u8str_view_t name = picker->listing->entries[index].name;
        if (name.size == 0) continue;

        if (rubraview_ascii_tolower((unsigned char)name.ptr[0]) == wanted) {
            picker->focus = index;
            rubraview_picker_reveal_focus(picker);
            return true;
        }
    }
    return false;
}

/* 1.25.0 (owner, 2026-10-20: "하나씩 혹은 범위버튼을 눌렀을 때 ... 선택과 범위 지정의 역할만"): a folder is picked
   like a file in those modes; only `..` is still the way up. */
static bool pickable(const rubraview_picker_t *picker, size_t index) {
    if (!picker || !picker->listing || !picker->selected || index >= picker->listing->count) return false;
    proven_u8str_view_t name = picker->listing->entries[index].name;
    return !(picker->listing->entries[index].is_directory && name.size == 2 && name.ptr[0] == '.' && name.ptr[1] == '.');
}

void rubraview_picker_set_mode(rubraview_picker_t *picker, rubraview_picker_mode_t mode) {
    if (!picker) return;
    picker->mode = mode;
    picker->range_anchor = RUBRAVIEW_PICKER_NO_ANCHOR;
    picker->multi_select = mode != RUBRAVIEW_PICK_SINGLE;
}

bool rubraview_picker_tap(rubraview_picker_t *picker, size_t index) {
    if (!picker || picker->mode == RUBRAVIEW_PICK_SINGLE) return false;
    if (!pickable(picker, index)) return false;

    if (picker->mode == RUBRAVIEW_PICK_INDIVIDUAL) {
        picker->selected[index] = !picker->selected[index];
        return true;
    }

    /* A range: the first tap marks where it starts and turns that one
       over, so the reader can see it; the second turns over the rest of
       the way there. Between them, every item is inverted exactly once. */
    if (picker->range_anchor == RUBRAVIEW_PICKER_NO_ANCHOR) {
        picker->range_anchor = index;
        picker->selected[index] = !picker->selected[index];
        return true;
    }
    size_t from = picker->range_anchor < index ? picker->range_anchor : index;
    size_t to = picker->range_anchor < index ? index : picker->range_anchor;
    for (size_t i = from; i <= to; ++i) {
        if (i == picker->range_anchor) continue;   /* already turned over by the first tap */
        if (!pickable(picker, i)) continue;
        picker->selected[i] = !picker->selected[i];
    }
    picker->range_anchor = RUBRAVIEW_PICKER_NO_ANCHOR;
    return true;
}

size_t rubraview_picker_select_extension(rubraview_picker_t *picker, proven_u8str_view_t ext, bool on) {
    if (!picker || !picker->listing || !picker->selected || ext.size == 0) return 0;
    size_t changed = 0;
    for (size_t i = 0; i < picker->listing->count; ++i) {
        if (!pickable(picker, i)) continue;
        proven_u8str_view_t name = picker->listing->entries[i].name;
        if (name.size < ext.size) continue;
        bool same = proven_u8str_view_eq_ascii_ci(proven_u8str_view_slice(name, name.size - ext.size, ext.size), ext);
        if (!same || picker->selected[i] == on) continue;
        picker->selected[i] = on;
        changed++;
    }
    return changed;
}

void rubraview_picker_clear_selection(rubraview_picker_t *picker) {
    if (!picker || !picker->listing || !picker->selected) return;
    for (size_t i = 0; i < picker->listing->count; ++i) picker->selected[i] = false;
    picker->range_anchor = RUBRAVIEW_PICKER_NO_ANCHOR;
}

void rubraview_picker_toggle(rubraview_picker_t *picker, size_t index) {
    if (!picker || !picker->multi_select || !picker->selected) return;
    if (!picker->listing || index >= picker->listing->count) return;
    picker->selected[index] = !picker->selected[index];
}

uint32_t rubraview_picker_bottom_shows(const rubraview_picker_place_t *place) {
    if (!place || place->add_mode || place->in_book) return 0;
    if (place->in_archive) return RUBRAVIEW_PICKER_SHOW_EXTRACT;
    uint32_t shows = 0;
    if (place->picked_viewer > 0) shows |= RUBRAVIEW_PICKER_SHOW_LIST;
    if (place->picked_archives > 0) shows |= RUBRAVIEW_PICKER_SHOW_EXTRACT;
    if (place->picked > 0) shows |= RUBRAVIEW_PICKER_SHOW_COMPRESS | RUBRAVIEW_PICKER_SHOW_FILES;
    return shows;
}

bool rubraview_picker_can_rename(const rubraview_picker_place_t *place, bool virtual_list) {
    return place && !virtual_list && !place->in_book && !place->in_archive && !place->add_mode && place->picked == 1u;
}

void rubraview_picker_bottom_rects(double win_w, double win_h, double dpi,
                                   const double *pref_widths, int32_t count, int32_t right_count,
                                   rubraview_rect_t *out_rects) {
    if (!out_rects || !pref_widths || count <= 0) return;
    if (dpi <= 0.0) dpi = 1.0;
    double row_h = 42.0 * dpi;
    double footer_h = 64.0 * dpi;
    double top = win_h - footer_h + 3.0 * dpi;
    double bh = row_h - 6.0 * dpi;
    double gap = 6.0 * dpi;
    double avail = win_w - 2.0 * gap - (double)(count - 1) * gap;
    if (avail < 0.0) avail = 0.0;
    double sum = 0.0;
    for (int32_t i = 0; i < count; ++i) {
        sum += pref_widths[i] > 0.0 ? pref_widths[i] : 0.0;
    }
    double scale = (sum > avail && sum > 0.0) ? (avail / sum) : 1.0;
    if (right_count < 0) right_count = 0;
    if (right_count > count) right_count = count;
    int32_t left_count = count - right_count;
    double lx = gap;
    for (int32_t i = 0; i < left_count; ++i) {
        double w = (pref_widths[i] > 0.0 ? pref_widths[i] : 0.0) * scale;
        out_rects[i] = (rubraview_rect_t){ lx, top, w, bh };
        lx += w + gap;
    }
    double rx = win_w - gap;
    for (int32_t i = count - 1; i >= left_count; --i) {
        double w = (pref_widths[i] > 0.0 ? pref_widths[i] : 0.0) * scale;
        rx -= w;
        out_rects[i] = (rubraview_rect_t){ rx, top, w, bh };
        rx -= gap;
    }
}

void rubraview_picker_selection_metrics(const rubraview_picker_t *picker,
                                        size_t *out_count, uint64_t *out_total_bytes) {
    size_t count = 0;
    uint64_t bytes = 0;

    if (picker && picker->listing && picker->selected) {
        for (size_t i = 0; i < picker->listing->count; ++i) {
            if (!picker->selected[i]) continue;
            count++;
            bytes += picker->listing->entries[i].size_bytes;
        }
    }

    if (out_count) *out_count = count;
    if (out_total_bytes) *out_total_bytes = bytes;
}

size_t rubraview_picker_size_text(char *buf, size_t cap, uint64_t bytes) {
    int n;
    if (!buf || cap == 0) return 0;
    if (bytes < 1024u) n = rubraview_fmt(buf, cap, "{} B", PROVEN_ARG((unsigned)bytes));
    else if (bytes < 1024u * 1024u) n = rubraview_fmt(buf, cap, T("{:.0} KB"), PROVEN_ARG((double)bytes / 1024.0));
    else if (bytes < 1024ull * 1024ull * 1024ull) n = rubraview_fmt(buf, cap, T("{:.1} MB"), PROVEN_ARG((double)bytes / (1024.0 * 1024.0)));
    else n = rubraview_fmt(buf, cap, T("{:.2} GB"), PROVEN_ARG((double)bytes / (1024.0 * 1024.0 * 1024.0)));
    if (n <= 0 || (size_t)n >= cap) { buf[0] = '\0'; return 0; }
    return (size_t)n;
}

size_t rubraview_picker_type_text(char *buf, size_t cap, proven_u8str_view_t name, bool is_directory) {
    if (!buf || cap == 0) return 0;
    buf[0] = '\0';
    const char *word = is_directory ? T("Folder") : T("File");
    size_t dot = name.size;
    for (size_t i = name.size; !is_directory && i-- > 1;) {
        if (name.ptr[i] == '.') { dot = i; break; }
        if (name.ptr[i] == '/' || name.ptr[i] == '\\') break;
    }
    size_t ext = dot < name.size ? name.size - dot - 1 : 0;
    if (ext > 0 && ext <= 8 && ext < cap) {
        for (size_t i = 0; i < ext; ++i) {
            char c = name.ptr[dot + 1 + i];
            buf[i] = c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
        }
        buf[ext] = '\0';
        return ext;
    }
    size_t n = 0;
    while (word[n]) n++;
    if (n >= cap) return 0;
    for (size_t i = 0; i <= n; ++i) buf[i] = word[i];
    return n;
}

size_t rubraview_picker_select_all(rubraview_picker_t *picker) {
    if (!picker || !picker->selected || !picker->listing) return 0;
    size_t n = 0;
    for (size_t i = 0; i < picker->listing->count; ++i) {
        picker->selected[i] = !picker->listing->entries[i].is_directory;
        if (picker->selected[i]) n++;
    }
    picker->range_anchor = RUBRAVIEW_PICKER_NO_ANCHOR;
    return n;
}

bool rubraview_picker_all_selected(const rubraview_picker_t *picker) {
    if (!picker || !picker->selected || !picker->listing) return false;
    size_t files = 0;
    for (size_t i = 0; i < picker->listing->count; ++i) {
        if (picker->listing->entries[i].is_directory) continue;
        files++;
        if (!picker->selected[i]) return false;
    }
    return files > 0;
}

const char *rubraview_picker_select_label(const rubraview_picker_t *picker) {
    return rubraview_picker_all_selected(picker) ? T("Deselect all") : T("Select all");
}

const char *rubraview_picker_sort_name(rubraview_picker_sort_key_t key) {
    const char *const NAMES[RUBRAVIEW_PICKER_SORT_COUNT] = {
        T("Name"), T("Type"), T("Size"), T("Created"), T("Modified"), T("Resolution"), T("Length"), T("Rating"),
    };
    return key >= 0 && key < RUBRAVIEW_PICKER_SORT_COUNT ? NAMES[key] : "";
}

/* The extension, without its dot; empty for a folder or a name without one. */
static proven_u8str_view_t sort_ext(const rubraview_fs_entry_t *e) {
    if (e->is_directory) return PROVEN_LIT("");
    for (size_t k = e->name.size; k > 0; --k) {
        if (e->name.ptr[k - 1] == '.') return (proven_u8str_view_t){ .ptr = e->name.ptr + k, .size = e->name.size - k };
    }
    return PROVEN_LIT("");
}

typedef struct sort_ctx {
    const rubraview_fs_listing_t *listing;
    const rubraview_picker_media_t *media;
    rubraview_picker_sort_key_t key;
    bool descending;
    bool folders_first;
} sort_ctx_t;

static bool is_dotdot(const rubraview_fs_entry_t *e) {
    return e->is_directory && e->name.size == 2 && e->name.ptr[0] == '.' && e->name.ptr[1] == '.';
}

/* <0 when entry a goes before entry b. */
static int sort_cmp(const sort_ctx_t *c, size_t ia, size_t ib) {
    const rubraview_fs_entry_t *a = &c->listing->entries[ia], *b = &c->listing->entries[ib];
    if (is_dotdot(a) != is_dotdot(b)) return is_dotdot(a) ? -1 : 1;
    if (a->is_directory != b->is_directory) return (a->is_directory == c->folders_first) ? -1 : 1;
    int r = 0;
    bool unread_a = false, unread_b = false;
    switch (c->key) {
        case RUBRAVIEW_PICKER_SORT_TYPE: r = rubraview_str_lexcmp(sort_ext(a), sort_ext(b)); break;
        case RUBRAVIEW_PICKER_SORT_SIZE: r = a->size_bytes < b->size_bytes ? -1 : a->size_bytes > b->size_bytes; break;
        case RUBRAVIEW_PICKER_SORT_CREATED: r = a->ctime < b->ctime ? -1 : a->ctime > b->ctime; break;
        case RUBRAVIEW_PICKER_SORT_MODIFIED: r = a->mtime < b->mtime ? -1 : a->mtime > b->mtime; break;
        case RUBRAVIEW_PICKER_SORT_RESOLUTION: {
            int64_t pa = c->media ? (int64_t)c->media[ia].width * c->media[ia].height : 0;
            int64_t pb = c->media ? (int64_t)c->media[ib].width * c->media[ib].height : 0;
            unread_a = pa <= 0; unread_b = pb <= 0;
            r = pa < pb ? -1 : pa > pb;
            break;
        }
        case RUBRAVIEW_PICKER_SORT_LENGTH: {
            double sa = c->media ? c->media[ia].seconds : 0.0, sb = c->media ? c->media[ib].seconds : 0.0;
            unread_a = !(sa > 0.0); unread_b = !(sb > 0.0);
            r = sa < sb ? -1 : sa > sb;
            break;
        }
        case RUBRAVIEW_PICKER_SORT_RATING: {
            int32_t ra = c->media ? c->media[ia].rating : 0, rb = c->media ? c->media[ib].rating : 0;
            unread_a = ra == 0; unread_b = rb == 0;   /* not rated: after the rated ones, whichever way */
            r = ra < rb ? -1 : ra > rb;
            break;
        }
        case RUBRAVIEW_PICKER_SORT_NAME:
        default: r = 0; break;
    }
    /* not read yet: after the read ones, whichever way */
    if (unread_a != unread_b) return unread_a ? 1 : -1;
    if (c->descending) r = -r;
    if (r == 0) {
        r = rubraview_str_natcmp(a->name, b->name);
        if (c->descending && c->key == RUBRAVIEW_PICKER_SORT_NAME) r = -r;
    }
    return r;
}

void rubraview_picker_sort_order_ex(const rubraview_fs_listing_t *listing, const rubraview_picker_media_t *media,
                                    rubraview_picker_sort_key_t key, bool descending, bool folders_first, size_t *order) {
    if (!listing || !order) return;
    size_t n = listing->count;
    for (size_t i = 0; i < n; ++i) order[i] = i;
    sort_ctx_t c = { .listing = listing, .media = media, .key = key, .descending = descending, .folders_first = folders_first };
    size_t *tmp = n > 1 ? (size_t*)rubraview_alloc(n * sizeof(size_t)) : NULL;
    if (!tmp) {
        /* no room for the merge: insertion, stable too */
        for (size_t i = 1; i < n; ++i) {
            size_t v = order[i], j = i;
            while (j > 0 && sort_cmp(&c, order[j - 1], v) > 0) { order[j] = order[j - 1]; --j; }
            order[j] = v;
        }
        return;
    }
    /* bottom-up merge sort: stable, n log n for a folder of ten thousand */
    for (size_t width = 1; width < n; width *= 2) {
        for (size_t lo = 0; lo < n; lo += 2 * width) {
            size_t mid = lo + width < n ? lo + width : n, hi = lo + 2 * width < n ? lo + 2 * width : n;
            size_t i = lo, j = mid, k = lo;
            while (i < mid && j < hi) tmp[k++] = sort_cmp(&c, order[j], order[i]) < 0 ? order[j++] : order[i++];
            while (i < mid) tmp[k++] = order[i++];
            while (j < hi) tmp[k++] = order[j++];
        }
        proven_sys_mem_copy(order, tmp, n * sizeof(size_t));
    }
    rubraview_free(tmp);
}

void rubraview_picker_sort_order(const rubraview_fs_listing_t *listing, const rubraview_picker_media_t *media,
                                 rubraview_picker_sort_key_t key, bool descending, size_t *order) {
    rubraview_picker_sort_order_ex(listing, media, key, descending, true, order);
}

void rubraview_picker_partition_order(const rubraview_fs_listing_t *listing, bool folders_first, size_t *order) {
    if (!listing || !order) return;
    size_t n = listing->count, out = 0;
    for (size_t i = 0; i < n; ++i) {
        if (is_dotdot(&listing->entries[i])) order[out++] = i;
    }
    for (int pass = 0; pass < 2; ++pass) {
        bool want_dir = (pass == 0) ? folders_first : !folders_first;
        for (size_t i = 0; i < n; ++i) {
            const rubraview_fs_entry_t *e = &listing->entries[i];
            if (is_dotdot(e) || e->is_directory != want_dir) continue;
            order[out++] = i;
        }
    }
}

rubraview_picker_cols_t rubraview_picker_cols_layout(const double col_w[RUBRAVIEW_PICKER_SORT_COUNT],
                                                     const int order[RUBRAVIEW_PICKER_SORT_COUNT],
                                                     double win_w, double dpi) {
    static const rubraview_picker_sort_key_t DROP[] = {
        RUBRAVIEW_PICKER_SORT_RATING,   /* RV-333: first, so the others show as they did before it */
        RUBRAVIEW_PICKER_SORT_CREATED,
        RUBRAVIEW_PICKER_SORT_RESOLUTION,
        RUBRAVIEW_PICKER_SORT_LENGTH,
        RUBRAVIEW_PICKER_SORT_TYPE,
    };
    const double lead = RUBRAVIEW_PICKER_LEAD_W * dpi;
    rubraview_picker_cols_t c = { 0 };
    for (int k = 1; k < RUBRAVIEW_PICKER_SORT_COUNT; ++k) c.w[k] = col_w[k] * dpi;
    double right = win_w - 8.0 * dpi;
    for (size_t d = 0;; ++d) {
        double used = 0.0;
        for (int k = 1; k < RUBRAVIEW_PICKER_SORT_COUNT; ++k) used += c.w[k];
        if (right - used - lead >= RUBRAVIEW_PICKER_NAME_MIN_W * dpi || d >= sizeof(DROP) / sizeof(DROP[0])) break;
        c.w[DROP[d]] = 0.0;
    }
    double used = 0.0, x = lead;
    for (int k = 1; k < RUBRAVIEW_PICKER_SORT_COUNT; ++k) used += c.w[k];
    c.w[0] = fmax(0.0, right - lead - used);
    for (int j = 0; j < RUBRAVIEW_PICKER_SORT_COUNT; ++j) {
        int k = order[j];
        if (k < 0 || k >= RUBRAVIEW_PICKER_SORT_COUNT) continue;
        c.x[k] = x;
        x += c.w[k];
    }
    c.name_x = c.x[0];
    return c;
}

rubraview_picker_cols_t rubraview_picker_cols_wide(const double col_w[RUBRAVIEW_PICKER_SORT_COUNT],
                                                   const int order[RUBRAVIEW_PICKER_SORT_COUNT],
                                                   double win_w, double dpi, double scroll, double *out_total) {
    const double lead = RUBRAVIEW_PICKER_LEAD_W * dpi, tail = RUBRAVIEW_PICKER_TAIL_W * dpi;
    rubraview_picker_cols_t c = { 0 };
    double used = 0.0;
    for (int k = 1; k < RUBRAVIEW_PICKER_SORT_COUNT; ++k) used += c.w[k] = col_w[k] * dpi;
    c.w[0] = col_w[0] > 0.0 ? col_w[0] * dpi : fmax(RUBRAVIEW_PICKER_NAME_MIN_W * dpi, win_w - lead - tail - used);
    double total = lead + c.w[0] + used + tail;
    if (scroll > total - win_w) scroll = total - win_w;
    if (!(scroll > 0.0)) scroll = 0.0;
    double x = lead - scroll;
    for (int j = 0; j < RUBRAVIEW_PICKER_SORT_COUNT; ++j) {
        int k = order[j];
        if (k < 0 || k >= RUBRAVIEW_PICKER_SORT_COUNT) continue;
        c.x[k] = x;
        x += c.w[k];
    }
    c.name_x = c.x[0];
    if (out_total) *out_total = total;
    return c;
}

void rubraview_picker_cols_drag(double col_w[RUBRAVIEW_PICKER_SORT_COUNT], int left_col, int right_col,
                                double w_left0, double w_right0, double slack, double dx_logical) {
    if (!col_w || left_col < 0 || left_col >= RUBRAVIEW_PICKER_SORT_COUNT || right_col >= RUBRAVIEW_PICKER_SORT_COUNT ||
        left_col == right_col) return;
    if (slack < 0.0) slack = 0.0;
    double min = left_col ? RUBRAVIEW_PICKER_COL_MIN_W : RUBRAVIEW_PICKER_NAME_HARD_W;
    double max = left_col ? RUBRAVIEW_PICKER_COL_MAX_W : RUBRAVIEW_PICKER_NAME_MAX_W;
    double dx = round(dx_logical);
    if (dx > max - w_left0) dx = max - w_left0;
    if (dx < min - w_left0) dx = fmin(0.0, min - w_left0);
    double over = -dx - slack, room = right_col < 0 ? 0.0 : fmax(0.0, (right_col ? RUBRAVIEW_PICKER_COL_MAX_W : RUBRAVIEW_PICKER_NAME_MAX_W) - w_right0);
    if (over > room) { dx += over - room; over = room; }
    col_w[left_col] = w_left0 + dx;
    if (right_col >= 0) col_w[right_col] = w_right0 + fmax(0.0, over);
}

void rubraview_picker_cols_fit(double col_w[RUBRAVIEW_PICKER_SORT_COUNT], const double need[RUBRAVIEW_PICKER_SORT_COUNT], double win_w) {
    double room = floor(win_w) - RUBRAVIEW_PICKER_LEAD_W - RUBRAVIEW_PICKER_TAIL_W, used = 0.0, over_min = 0.0;
    for (int k = 1; k < RUBRAVIEW_PICKER_SORT_COUNT; ++k) {
        double w = ceil(need[k]);
        col_w[k] = w < RUBRAVIEW_PICKER_COL_MIN_W ? RUBRAVIEW_PICKER_COL_MIN_W : w > RUBRAVIEW_PICKER_COL_MAX_W ? RUBRAVIEW_PICKER_COL_MAX_W : w;
        used += col_w[k];
        over_min += col_w[k] - RUBRAVIEW_PICKER_COL_MIN_W;
    }
    double take = used + RUBRAVIEW_PICKER_NAME_HARD_W - room;
    if (take > 0.0 && over_min > 0.0) {
        double keep = take >= over_min ? 0.0 : 1.0 - take / over_min;
        used = 0.0;
        for (int k = 1; k < RUBRAVIEW_PICKER_SORT_COUNT; ++k)
            used += col_w[k] = RUBRAVIEW_PICKER_COL_MIN_W + floor((col_w[k] - RUBRAVIEW_PICKER_COL_MIN_W) * keep);
    }
    double name = room - used;
    col_w[0] = name >= RUBRAVIEW_PICKER_NAME_MIN_W ? 0.0 : fmax(name, RUBRAVIEW_PICKER_NAME_HARD_W);
}

double rubraview_text_width_guess(proven_u8str_view_t text) {
    double w = 0.0;
    for (size_t i = 0; i < text.size; ++i) {
        unsigned char b = text.ptr[i];
        if ((b & 0xC0) == 0x80) continue;
        w += b >= 0xE0 ? 1.9 : b >= 0x80 ? 1.1 : b == 'W' || b == 'M' || b == 'm' || b == 'w' || b == '@' ? 1.5
           : b == 'i' || b == 'l' || b == 'I' || b == 'j' || b == '.' || b == ',' || b == ' ' || b == '\'' ? 0.5 : 1.0;
    }
    return w;
}

size_t rubraview_picker_name_break(proven_u8str_view_t name, size_t fits) {
    if (fits >= name.size) return name.size;
    while (fits > 0 && (name.ptr[fits] & 0xC0) == 0x80) fits--;
    for (size_t i = fits; i > 0 && i > fits / 2; --i)
        if (name.ptr[i - 1] == ' ' || name.ptr[i - 1] == '_' || name.ptr[i - 1] == '-') return i;
    return fits;
}

bool rubraview_picker_cols_read(proven_u8str_view_t text, double col_w[RUBRAVIEW_PICKER_SORT_COUNT],
                                int order[RUBRAVIEW_PICKER_SORT_COUNT]) {
    char buf[200];
    if (text.size == 0 || text.size >= sizeof buf) return false;
    proven_sys_mem_copy(buf, text.ptr, text.size);
    buf[text.size] = '\0';
    double w[RUBRAVIEW_PICKER_SORT_COUNT] = { 0.0 };
    int ord[RUBRAVIEW_PICKER_SORT_COUNT], n = 0, k = 0;
    char *at = buf, *end = NULL;
    for (;;) {
        double v = proven_strtod(at, &end);
        if (end == at || v < 30.0 || v > 800.0 || n + 1 >= RUBRAVIEW_PICKER_SORT_COUNT) return false;
        w[++n] = v;
        at = end + 1;
        if (*end == ';') break;
        if (*end != ',') return false;
    }
    if (n < RUBRAVIEW_PICKER_SORT_COUNT - 2) return false;
    bool seen[RUBRAVIEW_PICKER_SORT_COUNT] = { false };
    int m = 0;
    for (;;) {
        long v = rubraview_parse_long(at, &end, 10);
        if (end == at || v < 0 || v > n || seen[v] || m > n) return false;
        seen[v] = true;
        ord[m++] = (int)v;
        if (*end != ',') break;
        at = end + 1;
    }
    if ((*end != '\0' && *end != ';') || m != (seen[0] ? n + 1 : n)) return false;
    if (!seen[0]) {   /* kept before R394: Name is the first */
        for (k = n; k > 0; --k) ord[k] = ord[k - 1];
        ord[0] = 0;
    }
    at = end + 1;
    double own = 0.0;
    if (*end == ';') {   /* R393 */
        own = proven_strtod(at, &end);
        if (end == at || *end != '\0' || own < RUBRAVIEW_PICKER_NAME_HARD_W || own > RUBRAVIEW_PICKER_NAME_MAX_W) return false;
    }
    if (n == RUBRAVIEW_PICKER_SORT_COUNT - 2) { w[n + 1] = col_w[n + 1]; ord[n + 1] = n + 1; }
    proven_sys_mem_copy(col_w + 1, w + 1, (RUBRAVIEW_PICKER_SORT_COUNT - 1) * sizeof *w);
    col_w[0] = own;
    proven_sys_mem_copy(order, ord, sizeof ord);
    return true;
}

int rubraview_picker_cols_left_of(const rubraview_picker_cols_t *cols,
                                  const int order[RUBRAVIEW_PICKER_SORT_COUNT], int edge_col) {
    int prev = -1;
    if (!cols || !order || edge_col < 0 || edge_col >= RUBRAVIEW_PICKER_SORT_COUNT) return -1;
    for (int j = 0; j < RUBRAVIEW_PICKER_SORT_COUNT; ++j) {
        int k = order[j];
        if (k == edge_col) return prev;
        if (k >= 0 && k < RUBRAVIEW_PICKER_SORT_COUNT && cols->w[k] > 0.0) prev = k;
    }
    return -1;
}

void rubraview_picker_cols_resize(double col_w[RUBRAVIEW_PICKER_SORT_COUNT],
                                  int left_col, int right_col,
                                  double w_left0, double w_right0,
                                  bool any_droppable_visible, double dx_logical) {
    if (!col_w || right_col < 0 || right_col >= RUBRAVIEW_PICKER_SORT_COUNT) return;
    if (left_col < 0 || left_col >= RUBRAVIEW_PICKER_SORT_COUNT || left_col == right_col) return;
    double dx = round(dx_logical);
    if (right_col == 0) {   /* R394: Name at the right takes what the left one gives up */
        double name_min = fmin(w_right0, any_droppable_visible ? RUBRAVIEW_PICKER_NAME_MIN_W : RUBRAVIEW_PICKER_NAME_HARD_W);
        dx = fmin(dx, fmin(RUBRAVIEW_PICKER_COL_MAX_W - w_left0, w_right0 - name_min));
        col_w[left_col] = w_left0 + fmax(dx, fmin(0.0, RUBRAVIEW_PICKER_COL_MIN_W - w_left0));
        return;
    }
    if (left_col > 0) {
        double dx_min = fmax(RUBRAVIEW_PICKER_COL_MIN_W - w_left0, w_right0 - RUBRAVIEW_PICKER_COL_MAX_W);
        double dx_max = fmin(RUBRAVIEW_PICKER_COL_MAX_W - w_left0, w_right0 - RUBRAVIEW_PICKER_COL_MIN_W);
        if (dx_min > dx_max) return;
        if (dx < dx_min) dx = dx_min;
        if (dx > dx_max) dx = dx_max;
        col_w[left_col] = w_left0 + dx;
        col_w[right_col] = w_right0 - dx;
    } else {
        double name_min = any_droppable_visible ? RUBRAVIEW_PICKER_NAME_MIN_W : RUBRAVIEW_PICKER_NAME_HARD_W;
        if (w_left0 < name_min) name_min = w_left0;
        double dx_min = fmax(name_min - w_left0, w_right0 - RUBRAVIEW_PICKER_COL_MAX_W);
        double dx_max = w_right0 - RUBRAVIEW_PICKER_COL_MIN_W;
        if (dx_min > dx_max) return;
        if (dx < dx_min) dx = dx_min;
        if (dx > dx_max) dx = dx_max;
        col_w[right_col] = w_right0 - dx;
    }
}

bool rubraview_picker_cols_drop_slot(const rubraview_picker_cols_t *cols,
                                     const int order[RUBRAVIEW_PICKER_SORT_COUNT],
                                     int drag_col, double x, int *out_slot, double *out_drop_x) {
    if (!cols || !order || drag_col < 0 || drag_col >= RUBRAVIEW_PICKER_SORT_COUNT) return false;
    int vis[RUBRAVIEW_PICKER_SORT_COUNT];
    int m = 0, vis_idx = -1;
    for (int j = 0; j < RUBRAVIEW_PICKER_SORT_COUNT; ++j) {
        int k = order[j];
        if (k < 0 || k >= RUBRAVIEW_PICKER_SORT_COUNT || cols->w[k] <= 0.0) continue;
        if (k == drag_col) vis_idx = m;
        vis[m++] = k;
    }
    if (vis_idx < 0 || m < 2) return false;

    double drag_l = cols->x[drag_col], drag_r = drag_l + cols->w[drag_col];
    int slot = vis_idx;
    if (x < drag_l) {
        if (vis_idx == 0) return false;
        slot = vis_idx - 1;
        for (int i = 0; i < vis_idx; ++i) {
            if (x < cols->x[vis[i]] + cols->w[vis[i]]) {
                slot = i;
                break;
            }
        }
    } else if (x >= drag_r) {
        if (vis_idx >= m - 1) return false;
        slot = vis_idx + 2;
        for (int i = m - 1; i > vis_idx; --i) {
            if (x >= cols->x[vis[i]]) {
                slot = i + 1;
                break;
            }
        }
    } else {
        return false;
    }
    if (slot == vis_idx || slot == vis_idx + 1) return false;
    if (out_slot) *out_slot = slot;
    if (out_drop_x) {
        *out_drop_x = slot < m ? cols->x[vis[slot]] : cols->x[vis[m - 1]] + cols->w[vis[m - 1]];
    }
    return true;
}

bool rubraview_picker_cols_reorder(const rubraview_picker_cols_t *cols,
                                   int order[RUBRAVIEW_PICKER_SORT_COUNT],
                                   int drag_col, double x) {
    int slot = -1;
    if (!rubraview_picker_cols_drop_slot(cols, order, drag_col, x, &slot, NULL)) return false;

    int vis[RUBRAVIEW_PICKER_SORT_COUNT];
    int m = 0;
    for (int j = 0; j < RUBRAVIEW_PICKER_SORT_COUNT; ++j) {
        int k = order[j];
        if (k >= 0 && k < RUBRAVIEW_PICKER_SORT_COUNT && cols->w[k] > 0.0) vis[m++] = k;
    }

    int rem[RUBRAVIEW_PICKER_SORT_COUNT - 1];
    int r = 0;
    for (int j = 0; j < RUBRAVIEW_PICKER_SORT_COUNT; ++j) {
        if (order[j] != drag_col && r < RUBRAVIEW_PICKER_SORT_COUNT - 1) rem[r++] = order[j];
    }
    if (r != RUBRAVIEW_PICKER_SORT_COUNT - 1) return false;

    int ins = r;
    if (slot < m) {
        int anchor = vis[slot];
        for (int i = 0; i < r; ++i) {
            if (rem[i] == anchor) { ins = i; break; }
        }
    } else if (m > 0) {
        int last_vis = vis[m - 1];
        for (int i = 0; i < r; ++i) {
            if (rem[i] == last_vis) { ins = i + 1; break; }
        }
    }
    for (int i = 0; i < ins; ++i) order[i] = rem[i];
    order[ins] = drag_col;
    for (int i = ins; i < r; ++i) order[i + 1] = rem[i];
    return true;
}

int32_t rubraview_folder_show_for(int32_t show, int32_t opened_kind, bool same_kind) {
    if (show < 0 || show > 3) show = 0;
    return show == 0 && same_kind && opened_kind >= 1 && opened_kind <= 4 ? opened_kind : show;   /* RV-253: 4 a text */
}

/* ---- RV-192: by shape ---- */

rubraview_shape_t rubraview_shape_of(int32_t width, int32_t height) {
    if (width <= 0 || height <= 0) return RUBRAVIEW_SHAPE_UNKNOWN;
    return width > height ? RUBRAVIEW_SHAPE_WIDE : width < height ? RUBRAVIEW_SHAPE_TALL : RUBRAVIEW_SHAPE_SQUARE;
}

void rubraview_shape_count(const bool *selected, const uint8_t *shapes, const size_t *rows, size_t n,
                           size_t total[RUBRAVIEW_SHAPE_COUNT], size_t picked[RUBRAVIEW_SHAPE_COUNT]) {
    for (size_t k = 0; k < RUBRAVIEW_SHAPE_COUNT; ++k) total[k] = picked[k] = 0;
    if (!shapes) return;
    for (size_t r = 0; r < n; ++r) {
        size_t i = rows ? rows[r] : r;
        uint8_t k = shapes[i] < RUBRAVIEW_SHAPE_COUNT ? shapes[i] : RUBRAVIEW_SHAPE_UNKNOWN;
        total[k]++;
        if (selected && selected[i]) picked[k]++;
    }
}

size_t rubraview_shape_toggle(bool *selected, const uint8_t *shapes, const size_t *rows, size_t n,
                              rubraview_shape_t which, bool *out_picked) {
    if (out_picked) *out_picked = false;
    if (!selected || !shapes || which <= RUBRAVIEW_SHAPE_UNKNOWN || which >= RUBRAVIEW_SHAPE_COUNT) return 0;
    size_t total[RUBRAVIEW_SHAPE_COUNT], picked[RUBRAVIEW_SHAPE_COUNT];
    rubraview_shape_count(selected, shapes, rows, n, total, picked);
    if (total[which] == 0) return 0;
    bool pick = picked[which] < total[which];
    for (size_t r = 0; r < n; ++r) {
        size_t i = rows ? rows[r] : r;
        if (shapes[i] == (uint8_t)which) selected[i] = pick;
    }
    if (out_picked) *out_picked = pick;
    return total[which];
}

struct rubraview_shape_slot {
    char *path;          /* NULL: empty */
    size_t len;
    int64_t mtime;
    uint64_t hash;       /* of the path: one slot a path (RV-210) */
    uint8_t shape;
    double seconds;      /* RV-202: below 0 not known */
    int32_t width, height;   /* RV-210: as shown; 0 not known */
    bool verified;       /* RV-210: read or its time seen this run; one from the file on disk is not, until then */
    int64_t stamp;       /* RV-210: when last put, for which ones the file keeps */
};

/* One file however it is written: case and either slash alike, as rubraview_path_same compares (the open-file
   screen's listing and a list's pages may name one file both ways). */
static uint64_t shape_hash(proven_u8str_view_t path) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < path.size; ++i) {
        uint8_t c = (uint8_t)path.ptr[i];
        if (c >= 'A' && c <= 'Z') c = (uint8_t)(c - 'A' + 'a');
        if (rubraview_path_is_sep((char)c)) c = '/';
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

/* The path's slot, or the empty one it would take; NULL when the table is full or not made. */
static struct rubraview_shape_slot *shape_find(const rubraview_shape_cache_t *cache, proven_u8str_view_t path, uint64_t h) {
    if (!cache->slots || cache->capacity == 0) return NULL;
    size_t mask = cache->capacity - 1;
    for (size_t at = (size_t)h & mask, tries = 0; tries < cache->capacity; at = (at + 1) & mask, ++tries) {
        struct rubraview_shape_slot *s = &cache->slots[at];
        if (!s->path) return s;
        if (s->hash == h && rubraview_path_same((proven_u8str_view_t){ .ptr = (const proven_byte_t *)s->path, .size = s->len }, path)) return s;
    }
    return NULL;
}

/* The slot kept for the file as it is: its time the one given, or (time 0, a list's page whose time is not
   known) one read or seen this run. */
static const struct rubraview_shape_slot *shape_known(const rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t mtime) {
    if (!cache || path.size == 0) return NULL;
    const struct rubraview_shape_slot *s = shape_find(cache, path, shape_hash(path));
    if (!s || !s->path) return NULL;
    return (mtime != 0 ? s->mtime == mtime : s->verified) ? s : NULL;
}

bool rubraview_shape_cache_get(const rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t mtime,
                               rubraview_shape_t *out) {
    const struct rubraview_shape_slot *s = shape_known(cache, path, mtime);
    if (s && out) *out = (rubraview_shape_t)s->shape;
    return s != NULL;
}

bool rubraview_shape_cache_put(rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t mtime,
                               rubraview_shape_t shape) {
    double seconds = -1.0;
    (void)rubraview_shape_cache_length(cache, path, mtime, &seconds);   /* a length kept stays */
    return rubraview_shape_cache_put_length(cache, path, mtime, shape, seconds);
}

bool rubraview_shape_cache_length(const rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t mtime, double *out_seconds) {
    const struct rubraview_shape_slot *s = shape_known(cache, path, mtime);
    if (!s || !(s->seconds >= 0.0)) return false;
    if (out_seconds) *out_seconds = s->seconds;
    return true;
}

bool rubraview_shape_cache_facts(const rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t mtime,
                                 int32_t *out_width, int32_t *out_height, double *out_seconds) {
    const struct rubraview_shape_slot *s = shape_known(cache, path, mtime);
    if (!s) return false;
    if (out_width) *out_width = s->width;
    if (out_height) *out_height = s->height;
    if (out_seconds) *out_seconds = s->seconds;
    return true;
}

bool rubraview_shape_cache_unverified(const rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t *out_mtime) {
    if (!cache || path.size == 0) return false;
    const struct rubraview_shape_slot *s = shape_find(cache, path, shape_hash(path));
    if (!s || !s->path || s->verified || s->mtime == 0) return false;
    if (out_mtime) *out_mtime = s->mtime;
    return true;
}

bool rubraview_shape_cache_confirm(rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t mtime) {
    if (!cache || path.size == 0) return false;
    struct rubraview_shape_slot *s = shape_find(cache, path, shape_hash(path));
    if (!s || !s->path || s->mtime != mtime) return false;
    s->verified = true;
    return true;
}

static struct rubraview_shape_slot *shape_slot(rubraview_shape_cache_t *cache, proven_u8str_view_t path) {
    if (!cache || path.size == 0) return NULL;
    if (cache->count >= RUBRAVIEW_SHAPE_CACHE_MAX) rubraview_shape_cache_free(cache);   /* starts over */
    if (!cache->slots || (cache->count + 1) * 10 > cache->capacity * 7) {
        size_t capacity = cache->capacity ? cache->capacity * 2 : 256;
        struct rubraview_shape_slot *slots = (struct rubraview_shape_slot*)rubraview_alloc_zero(capacity, sizeof(*slots));
        if (!slots) return NULL;
        rubraview_shape_cache_t grown = { .slots = slots, .capacity = capacity, .count = cache->count, .clock = cache->clock };
        for (size_t i = 0; i < cache->capacity; ++i) {
            if (!cache->slots[i].path) continue;
            struct rubraview_shape_slot *to = shape_find(&grown, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)cache->slots[i].path,
                                                                                        .size = cache->slots[i].len },
                                                         cache->slots[i].hash);
            *to = cache->slots[i];
        }
        rubraview_free(cache->slots);
        *cache = grown;
    }
    uint64_t h = shape_hash(path);
    struct rubraview_shape_slot *s = shape_find(cache, path, h);
    if (!s) return NULL;
    if (!s->path) {
        char *copy = (char*)rubraview_alloc(path.size);
        if (!copy) return NULL;
        proven_sys_mem_copy(copy, path.ptr, path.size);
        *s = (struct rubraview_shape_slot){ .path = copy, .len = path.size, .hash = h, .seconds = -1.0 };
        cache->count++;
    }
    return s;
}

bool rubraview_shape_cache_put_length(rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t mtime,
                                      rubraview_shape_t shape, double seconds) {
    struct rubraview_shape_slot *s = shape_slot(cache, path);
    if (!s) return false;
    if (s->mtime != mtime) { s->width = 0; s->height = 0; }   /* another file now: what was kept of the old one goes */
    s->mtime = mtime;
    s->shape = (uint8_t)shape;
    s->seconds = seconds >= 0.0 ? seconds : -1.0;
    s->verified = true;
    s->stamp = ++cache->clock;
    return true;
}

bool rubraview_shape_cache_put_facts(rubraview_shape_cache_t *cache, proven_u8str_view_t path, int64_t mtime,
                                     int32_t width, int32_t height, double seconds) {
    if (!rubraview_shape_cache_put_length(cache, path, mtime, rubraview_shape_of(width, height), seconds > 0.0 ? seconds : -1.0)) return false;
    struct rubraview_shape_slot *s = shape_slot(cache, path);
    s->width = width > 0 && height > 0 ? width : 0;
    s->height = width > 0 && height > 0 ? height : 0;
    return true;
}

/* ---- RV-210: the facts kept on disk ----
   A line a file: its time, width, height, length (- when not known), shape, path; tabs between, the newest first. */

#define FACTS_HEAD "rubraview facts 1\n"

size_t rubraview_shape_cache_parse(rubraview_shape_cache_t *cache, proven_u8str_view_t text_view) {
    const char *text = (const char *)text_view.ptr;
    size_t size = (size_t)text_view.size;
    if (!cache || !text || size < sizeof(FACTS_HEAD) - 1 || proven_sys_mem_cmp(text, FACTS_HEAD, sizeof(FACTS_HEAD) - 1) != 0) return 0;
    size_t added = 0, line = 0;
    for (size_t at = sizeof(FACTS_HEAD) - 1; at < size; ++line) {
        const char *start = text + at;
        const char *nl = rubraview_mem_chr(start, '\n', size - at);
        size_t n = nl ? (size_t)(nl - start) : size - at;
        at += n + 1;
        char buf[64];
        const char *tab = start;
        int fields = 0;
        long long values[5] = {0};
        double seconds = -1.0;
        bool ok = true;
        for (; fields < 5 && ok; ++fields) {   /* five numbers, then the path */
            const char *end = rubraview_mem_chr(tab, '\t', n - (size_t)(tab - start));
            if (!end || end == tab || (size_t)(end - tab) >= sizeof(buf)) { ok = false; break; }
            proven_sys_mem_copy(buf, tab, (size_t)(end - tab));
            buf[end - tab] = '\0';
            char *stop = NULL;
            if (fields == 3) { seconds = buf[0] == '-' ? -1.0 : proven_strtod(buf, &stop); ok = buf[0] == '-' || (stop && *stop == '\0'); }
            else { values[fields] = strtoll(buf, &stop, 10); ok = stop && *stop == '\0'; }
            tab = end + 1;
        }
        size_t path_len = n - (size_t)(tab - start);
        if (!ok || path_len == 0 || values[0] == 0 || values[4] < 0 || values[4] >= RUBRAVIEW_SHAPE_COUNT) continue;
        proven_u8str_view_t path = { .ptr = (const proven_byte_t *)tab, .size = path_len };
        if (cache->count >= RUBRAVIEW_SHAPE_CACHE_MAX - 1) break;
        struct rubraview_shape_slot *s = shape_find(cache, path, shape_hash(path));
        if (s && s->path) continue;   /* this run's own stays */
        s = shape_slot(cache, path);
        if (!s) break;
        s->mtime = values[0];
        s->width = values[1] > 0 && values[1] <= INT32_MAX && values[2] > 0 && values[2] <= INT32_MAX ? (int32_t)values[1] : 0;
        s->height = s->width ? (int32_t)values[2] : 0;
        s->seconds = seconds >= 0.0 ? seconds : -1.0;
        s->shape = (uint8_t)values[4];
        s->verified = false;
        s->stamp = -(int64_t)line - 1;   /* older than all of this run's, in the file's order */
        added++;
    }
    return added;
}

static int stamp_newer(const void *a, const void *b) {
    int64_t x = (*(const struct rubraview_shape_slot *const *)a)->stamp, y = (*(const struct rubraview_shape_slot *const *)b)->stamp;
    return x > y ? -1 : x < y ? 1 : 0;
}

char *rubraview_shape_cache_serialize(const rubraview_shape_cache_t *cache, size_t max_entries,
                                      bool (*kept_out)(void *context, proven_u8str_view_t path), void *context, size_t *out_size) {
    *out_size = 0;
    size_t n = 0;
    const struct rubraview_shape_slot **order = cache && cache->count ? (const struct rubraview_shape_slot **)rubraview_alloc(cache->count * sizeof(*order)) : NULL;
    for (size_t i = 0; order && i < cache->capacity; ++i) {
        const struct rubraview_shape_slot *s = &cache->slots[i];
        if (!s->path || s->mtime == 0 || rubraview_mem_chr(s->path, '\n', s->len) || rubraview_mem_chr(s->path, '\t', s->len)) continue;
        if (kept_out && kept_out(context, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)s->path, .size = s->len })) continue;
        order[n++] = s;
    }
    if (n > 1) qsort(order, n, sizeof(*order), stamp_newer);
    if (n > max_entries) n = max_entries;
    size_t cap = sizeof(FACTS_HEAD) + 1;
    for (size_t i = 0; i < n; ++i) cap += order[i]->len + 96;
    char *out = (char *)rubraview_alloc(cap);
    if (!out) { rubraview_free(order); return NULL; }
    size_t at = (size_t)rubraview_fmt_cut(out, cap, "{}", PROVEN_ARG(FACTS_HEAD));
    for (size_t i = 0; i < n; ++i) {
        const struct rubraview_shape_slot *s = order[i];
        char secs[32] = "-";
        if (s->seconds >= 0.0) rubraview_fmt_cut(secs, sizeof(secs), "{:.3}", PROVEN_ARG((double)s->seconds));
        int k = rubraview_fmt_cut(out + at, cap - at, "{}\t{}\t{}\t{}\t{}\t", PROVEN_ARG((long long)s->mtime), PROVEN_ARG((int)s->width), PROVEN_ARG((int)s->height), PROVEN_ARG(secs), PROVEN_ARG((int)s->shape));
        if (k < 0 || (size_t)k + s->len + 2 > cap - at) break;
        at += (size_t)k;
        proven_sys_mem_copy(out + at, s->path, s->len);
        at += s->len;
        out[at++] = '\n';
    }
    rubraview_free(order);
    out[at] = '\0';   /* text: ended, not counted */
    *out_size = at;
    return out;
}

bool rubraview_shape_cache_knows_nothing(const rubraview_shape_cache_t *cache, proven_u8str_view_t path) {
    if (!cache || path.size == 0) return false;
    const struct rubraview_shape_slot *s = shape_find(cache, path, shape_hash(path));
    return s && s->path && s->width <= 0 && s->height <= 0 && s->seconds <= 0.0 && s->shape == RUBRAVIEW_SHAPE_UNKNOWN;
}

void rubraview_shape_cache_free(rubraview_shape_cache_t *cache) {
    if (!cache) return;
    for (size_t i = 0; i < cache->capacity; ++i) rubraview_free(cache->slots[i].path);
    rubraview_free(cache->slots);
    *cache = (rubraview_shape_cache_t){0};
}

rubraview_picker_operand_t rubraview_picker_operand(const bool *ticked, size_t count, size_t focus, bool focus_usable, size_t alone) {
    rubraview_picker_operand_t op = { .ticked = false, .one = SIZE_MAX };
    if (alone < count && alone == focus) { op.one = alone; return op; }
    for (size_t i = 0; ticked && i < count; ++i) if (ticked[i]) { op.ticked = true; return op; }
    if (focus_usable && focus < count) op.one = focus;
    return op;
}

bool rubraview_picker_operand_has(const rubraview_picker_operand_t *op, const bool *ticked, size_t count, size_t index) {
    if (!op || index >= count) return false;
    if (op->ticked) return ticked && ticked[index];
    return op->one == index;
}

static uint64_t name_hash(proven_u8str_view_t name) {
    uint64_t h = 1469598103934665603ull;   /* FNV-1a */
    for (size_t i = 0; i < name.size; ++i) { h ^= name.ptr[i]; h *= 1099511628211ull; }
    return h;
}

size_t rubraview_picker_carry_ticks(proven_arena_t *scratch, const rubraview_fs_listing_t *old, const bool *old_ticked,
                                    const rubraview_fs_listing_t *now, bool *now_ticked) {
    if (!scratch || !old || !old_ticked || !now || !now_ticked) return 0;
    size_t k = 0;
    for (size_t i = 0; i < old->count; ++i) k += old_ticked[i] ? 1u : 0u;
    if (k == 0 || now->count == 0) return 0;
    size_t slots = 16;
    while (slots < 2 * k && slots < (SIZE_MAX >> 2)) slots <<= 1;
    proven_result_mem_mut_t res = rubraview_arena_alloc_array(scratch, slots, sizeof(size_t));
    if (!proven_is_ok(res.err)) return 0;
    size_t *table = (size_t *)(void *)res.value.ptr;   /* a ticked row of `old` + 1; 0 empty */
    for (size_t s = 0; s < slots; ++s) table[s] = 0;
    for (size_t i = 0; i < old->count; ++i) {
        if (!old_ticked[i]) continue;
        size_t s = (size_t)name_hash(old->entries[i].name) & (slots - 1);
        while (table[s]) s = (s + 1) & (slots - 1);
        table[s] = i + 1;
    }
    size_t carried = 0;
    for (size_t j = 0; j < now->count; ++j) {
        proven_u8str_view_t name = now->entries[j].name;
        for (size_t s = (size_t)name_hash(name) & (slots - 1); table[s]; s = (s + 1) & (slots - 1)) {
            if (!proven_u8str_view_eq(old->entries[table[s] - 1].name, name)) continue;
            if (!now_ticked[j]) { now_ticked[j] = true; carried++; }
            break;
        }
    }
    return carried;
}

size_t rubraview_picker_refind(const rubraview_fs_listing_t *listing, proven_u8str_view_t path, size_t was, bool *found) {
    if (found) *found = false;
    if (!listing || listing->count == 0) return 0;
    for (size_t i = 0; path.size > 0 && i < listing->count; ++i) {
        if (!proven_u8str_view_eq(listing->entries[i].path, path)) continue;
        if (found) *found = true;
        return i;
    }
    return was < listing->count ? was : listing->count - 1;
}

/* R392: how many bytes of a space `t` starts with: a space, a tab, U+3000; 0 when none. */
static size_t filter_space(proven_u8str_view_t t) {
    if (t.size >= 1 && (t.ptr[0] == ' ' || t.ptr[0] == '\t')) return 1;
    if (t.size >= 3 && t.ptr[0] == 0xE3 && t.ptr[1] == 0x80 && t.ptr[2] == 0x80) return 3;
    return 0;
}

bool rubraview_picker_name_holds_words(proven_u8str_view_t name, proven_u8str_view_t words) {
    while (words.size > 0) {
        size_t skip = filter_space(words), n = 0;
        if (skip > 0) { words.ptr += skip; words.size -= skip; continue; }
        while (n < words.size && filter_space(proven_u8str_view_slice(words, n, words.size - n)) == 0) n++;
        proven_u8str_view_t word = proven_u8str_view_slice(words, 0, n);
        bool held = false;
        for (size_t i = 0; !held && i + n <= name.size; ++i) held = proven_u8str_view_eq_ascii_ci(proven_u8str_view_slice(name, i, n), word);
        if (!held) return false;
        words.ptr += n;
        words.size -= n;
    }
    return true;
}

/* RV-373: `path` is `was` or one of the folders it lies in: '/' and '\\' one, ASCII letters in either case. */
static bool path_holds(proven_u8str_view_t path, proven_u8str_view_t was) {
    size_t n = path.size;
    while (n > 0 && rubraview_path_is_sep(path.ptr[n - 1])) --n;
    if (n == 0 || n > was.size) return false;
    for (size_t i = 0; i < n; ++i) {
        char a = (char)path.ptr[i], b = (char)was.ptr[i];
        if (rubraview_path_is_sep(a) && rubraview_path_is_sep(b)) continue;
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return false;
    }
    return n == was.size || rubraview_path_is_sep(was.ptr[n]);
}

size_t rubraview_picker_came_from(const rubraview_fs_listing_t *listing, proven_u8str_view_t was) {
    size_t best = SIZE_MAX, best_len = 0;
    if (!listing || was.size == 0) return best;
    for (size_t i = 0; i < listing->count; ++i) {
        const rubraview_fs_entry_t *e = &listing->entries[i];
        if (proven_u8str_view_eq(e->name, PROVEN_LIT("..")) || e->path.size <= best_len) continue;
        if (path_holds(e->path, was)) { best = i; best_len = e->path.size; }
    }
    return best;
}

rubraview_browse_mode_t rubraview_browse_mode_of(bool in_archive, bool in_book, bool choosing, bool adding) {
    return in_archive ? RUBRAVIEW_BROWSE_ARCHIVE : in_book ? RUBRAVIEW_BROWSE_BOOK : choosing ? RUBRAVIEW_BROWSE_CHOOSE
         : adding ? RUBRAVIEW_BROWSE_ADD : RUBRAVIEW_BROWSE_FOLDER;
}

uint32_t rubraview_browse_mode_colour(rubraview_browse_mode_t mode) {
    /* far apart in hue, each readable under white text when laid thin over a dark or a light bar */
    static const uint32_t COLOURS[RUBRAVIEW_BROWSE_COUNT] = {
        [RUBRAVIEW_BROWSE_FOLDER] = 0xFF3A78C8u,    /* blue */
        [RUBRAVIEW_BROWSE_ARCHIVE] = 0xFFD8901Cu,   /* amber */
        [RUBRAVIEW_BROWSE_BOOK] = 0xFF3EA05Au,      /* green */
        [RUBRAVIEW_BROWSE_CHOOSE] = 0xFF9A5CD0u,    /* violet */
        [RUBRAVIEW_BROWSE_ADD] = 0xFFD0507Au,       /* rose */
    };
    return (unsigned)mode < RUBRAVIEW_BROWSE_COUNT ? COLOURS[mode] : COLOURS[0];
}

const char *rubraview_browse_mode_words(rubraview_browse_mode_t mode) {
    static const char *const WORDS[RUBRAVIEW_BROWSE_COUNT] = {
        [RUBRAVIEW_BROWSE_FOLDER] = N_("A folder"),
        [RUBRAVIEW_BROWSE_ARCHIVE] = N_("Inside an archive"),
        [RUBRAVIEW_BROWSE_BOOK] = N_("Pages of this book"),
        [RUBRAVIEW_BROWSE_CHOOSE] = N_("Choosing for another window"),
        [RUBRAVIEW_BROWSE_ADD] = N_("Adding to the list"),
    };
    return (unsigned)mode < RUBRAVIEW_BROWSE_COUNT ? WORDS[mode] : WORDS[0];
}

size_t rubraview_picker_archive_crumb(const rubraview_breadcrumbs_t *crumbs, proven_u8str_view_t archive) {
    if (!crumbs) return 0;
    if (archive.size == 0) return crumbs->count;
    for (size_t i = 0; i < crumbs->count; ++i)
        if (rubraview_path_same(crumbs->items[i].prefix, archive)) return i;
    return crumbs->count;
}
