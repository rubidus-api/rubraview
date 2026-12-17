#include "rvfb_browser.h"

#define RVFB_DEFAULT_ARENA_BYTES (4u * 1024u * 1024u)

static proven_arena_t *fb_next_arena(rvfb_browser_t *b) {
    int next = b->side ^ 1;
    if (!b->arena_mem[next]) {
        b->arena_mem[next] = rvfb_alloc(b->alloc, b->arena_bytes);
        if (!b->arena_mem[next]) return NULL;
        b->arenas[next] = proven_arena_create((proven_mem_mut_t){
            .ptr = (proven_byte_t *)b->arena_mem[next],
            .size = b->arena_bytes,
        });
    }
    proven_arena_reset(&b->arenas[next]);
    return &b->arenas[next];
}

static void fb_hist_push(char hist[RVFB_HIST_MAX][RVFB_PATH_MAX], size_t lens[RVFB_HIST_MAX], size_t *n, proven_u8str_view_t dir) {
    if (dir.size == 0 || dir.size >= RVFB_PATH_MAX) return;
    if (*n == RVFB_HIST_MAX) {
        for (size_t i = 1; i < RVFB_HIST_MAX; ++i) {
            proven_sys_mem_copy(hist[i - 1], hist[i], lens[i] + 1);
            lens[i - 1] = lens[i];
        }
        (*n)--;
    }
    proven_sys_mem_copy(hist[*n], dir.ptr, dir.size);
    hist[*n][dir.size] = '\0';
    lens[*n] = dir.size;
    (*n)++;
}

static bool fb_hist_pop(char hist[RVFB_HIST_MAX][RVFB_PATH_MAX], size_t lens[RVFB_HIST_MAX], size_t *n, char *out, size_t cap, size_t *out_len) {
    if (*n == 0) return false;
    (*n)--;
    size_t len = lens[*n];
    if (len + 1 > cap) return false;
    proven_sys_mem_copy(out, hist[*n], len + 1);
    *out_len = len;
    return true;
}

static bool fb_rebuild_view(rvfb_browser_t *b) {
    size_t n = b->full.count;
    rvfb_free(b->alloc, b->view_to_full);
    rvfb_free(b->alloc, b->view_selected);
    rvfb_free(b->alloc, b->view.entries);
    b->view_to_full = NULL;
    b->view_selected = NULL;
    b->view.entries = NULL;
    b->view.count = 0;

    if (n == 0) {
        b->focus = 0;
        b->focus_usable = false;
        b->anchor = RVFB_NO_INDEX;
        b->range_anchor = RVFB_NO_INDEX;
        b->alone = RVFB_NO_INDEX;
        return true;
    }

    size_t *order = (size_t *)rvfb_alloc(b->alloc, n * sizeof(size_t));
    size_t *kept = (size_t *)rvfb_alloc(b->alloc, n * sizeof(size_t));
    if (!order || !kept) { rvfb_free(b->alloc, order); rvfb_free(b->alloc, kept); return false; }

    if (rvfb_path_is_places(b->dir)) {
        for (size_t i = 0; i < n; ++i) order[i] = i;
    } else {
        rvfb_sort_order(&b->full, b->sort_key, b->sort_desc, b->folders_first, order);
    }

    proven_u8str_view_t fwords = { (const proven_byte_t *)b->filter_buf, b->filter_len };
    size_t m = 0;
    for (size_t i = 0; i < n; ++i) {
        size_t fi = order[i];
        const rvfb_entry_t *e = &b->full.entries[fi];
        if (fwords.size > 0 && !rvfb_name_holds_words(e->name, fwords)) continue;
        if (b->fs.filter_entry && !b->fs.filter_entry(b->fs.ctx, e)) continue;
        kept[m++] = fi;
    }
    rvfb_free(b->alloc, order);

    if (m > 0) {
        b->view.entries = (rvfb_entry_t *)rvfb_alloc(b->alloc, m * sizeof(rvfb_entry_t));
        b->view_to_full = (size_t *)rvfb_alloc(b->alloc, m * sizeof(size_t));
        b->view_selected = (bool *)rvfb_alloc_zero(b->alloc, m, sizeof(bool));
        if (!b->view.entries || !b->view_to_full || !b->view_selected) {
            rvfb_free(b->alloc, b->view.entries);
            rvfb_free(b->alloc, b->view_to_full);
            rvfb_free(b->alloc, b->view_selected);
            rvfb_free(b->alloc, kept);
            b->view.entries = NULL;
            b->view_to_full = NULL;
            b->view_selected = NULL;
            return false;
        }
        for (size_t i = 0; i < m; ++i) {
            size_t fi = kept[i];
            b->view.entries[i] = b->full.entries[fi];
            b->view_to_full[i] = fi;
            b->view_selected[i] = b->full_selected ? b->full_selected[fi] : false;
        }
        b->view.count = m;
    }
    rvfb_free(b->alloc, kept);

    if (b->view.count == 0) {
        b->focus = 0;
        b->focus_usable = false;
        b->anchor = RVFB_NO_INDEX;
        b->range_anchor = RVFB_NO_INDEX;
        b->alone = RVFB_NO_INDEX;
    } else if (b->focus >= b->view.count) {
        b->focus = b->view.count - 1;
    }
    return true;
}

static size_t fb_carry_ticks(const rvfb_listing_t *old_full, const bool *old_sel,
                             const rvfb_listing_t *new_full, bool *new_sel) {
    if (!old_full || !old_sel || !new_full || !new_sel) return 0;
    size_t kept = 0;
    for (size_t i = 0; i < new_full->count; ++i) {
        for (size_t j = 0; j < old_full->count; ++j) {
            if (!old_sel[j]) continue;
            if (proven_u8str_view_eq(old_full->entries[j].name, new_full->entries[i].name)) {
                new_sel[i] = true;
                kept++;
                break;
            }
        }
    }
    return kept;
}

static bool fb_load_dir(rvfb_browser_t *b, proven_u8str_view_t raw_dir, bool record_history, bool restore_came_from) {
    if (!b || !b->fs.list_dir) return false;
    proven_arena_t *pa = fb_next_arena(b);
    if (!pa) return false;

    char was_buf[RVFB_PATH_MAX];
    size_t was_len = b->dir_len < sizeof was_buf ? b->dir_len : 0;
    if (was_len > 0) proven_sys_mem_copy(was_buf, b->dir_buf, was_len);
    was_buf[was_len] = '\0';
    proven_u8str_view_t was = { (const proven_byte_t *)was_buf, was_len };
    bool same_dir = was.size > 0 && rvfb_path_same(was, raw_dir);

    proven_u8str_view_t dir = raw_dir;
    bool places = rvfb_path_is_places(dir);
    bool recent = rvfb_path_is_recent(dir);
    bool desktop = rvfb_path_is_desktop(dir);
    if (!places && !recent && !desktop && b->fs.absolute) {
        proven_u8str_view_t abs_p = b->fs.absolute(b->fs.ctx, pa, dir);
        if (abs_p.size > 0) dir = abs_p;
    }
    if (dir.size >= RVFB_PATH_MAX) return false;

    bool remote = !places && !recent && !desktop && b->fs.is_remote && b->fs.is_remote(b->fs.ctx, dir);
    if (remote && b->fs.reach_remote) {
        char why[256] = {0};
        if (!b->fs.reach_remote(b->fs.ctx, dir, why, sizeof why)) return false;
    }
    if (remote && b->fs.wait_begin) b->fs.wait_begin(b->fs.ctx, PROVEN_LIT("Reading folder..."), dir);

    rvfb_listing_t listing = {0};
    if (places) {
        listing = b->fs.list_places ? b->fs.list_places(b->fs.ctx, pa) : (rvfb_listing_t){0};
    } else if ((recent || desktop) && b->fs.list_virtual) {
        (void)b->fs.list_virtual(b->fs.ctx, pa, dir, &listing);
    } else {
        listing = b->fs.list_dir(b->fs.ctx, pa, dir);
    }

    if (remote && b->fs.wait_end) b->fs.wait_end(b->fs.ctx);

    if (record_history && b->dir_len > 0 && !same_dir) {
        fb_hist_push(b->back_hist, b->back_len, &b->back_n, b->dir);
        b->fwd_n = 0;
    }

    bool *new_sel = listing.count ? (bool *)rvfb_alloc_zero(b->alloc, listing.count, sizeof(bool)) : NULL;
    if (listing.count && !new_sel) return false;
    if (same_dir && b->full_selected) {
        (void)fb_carry_ticks(&b->full, b->full_selected, &listing, new_sel);
    }

    rvfb_free(b->alloc, b->full_selected);
    b->full = listing;
    b->full_selected = new_sel;
    b->side ^= 1;

    proven_sys_mem_copy(b->dir_buf, dir.ptr, dir.size);
    b->dir_buf[dir.size] = '\0';
    b->dir_len = dir.size;
    b->dir = (proven_u8str_view_t){ (const proven_byte_t *)b->dir_buf, b->dir_len };

    if (!same_dir) b->filter_len = 0;
    b->filter_buf[b->filter_len] = '\0';

    b->anchor = RVFB_NO_INDEX;
    b->range_anchor = RVFB_NO_INDEX;
    b->alone = RVFB_NO_INDEX;
    b->focus = 0;
    b->focus_usable = false;

    if (!fb_rebuild_view(b)) return false;

    if (restore_came_from && was.size > 0 && !same_dir && b->view.count > 0) {
        size_t hit = rvfb_path_came_from(&b->view, was);
        if (hit != RVFB_NO_INDEX) {
            b->focus = hit;
            b->focus_usable = true;
            b->anchor = hit;
        }
    }
    return true;
}

bool rvfb_browser_init(rvfb_browser_t *b, const rvfb_browser_config_t *cfg) {
    if (!b) return false;
    proven_sys_mem_zero(b, sizeof *b);
    b->alloc = rvfb_resolve_allocator(cfg ? cfg->alloc : (proven_allocator_t){0});
    if (!proven_alloc_is_valid(b->alloc)) return false;
    b->fs = (cfg && cfg->fs.list_dir) ? cfg->fs : rvfb_fs_proven_default();
    b->arena_bytes = (cfg && cfg->arena_bytes > 0) ? cfg->arena_bytes : RVFB_DEFAULT_ARENA_BYTES;
    b->folders_first = true;
    b->sort_key = RVFB_SORT_NAME;
    b->anchor = RVFB_NO_INDEX;
    b->range_anchor = RVFB_NO_INDEX;
    b->alone = RVFB_NO_INDEX;
    return true;
}

void rvfb_browser_free(rvfb_browser_t *b) {
    if (!b) return;
    rvfb_free(b->alloc, b->arena_mem[0]);
    rvfb_free(b->alloc, b->arena_mem[1]);
    rvfb_free(b->alloc, b->view_to_full);
    rvfb_free(b->alloc, b->full_selected);
    rvfb_free(b->alloc, b->view_selected);
    rvfb_free(b->alloc, b->view.entries);
    proven_sys_mem_zero(b, sizeof *b);
}

bool rvfb_browser_open(rvfb_browser_t *b, proven_u8str_view_t dir, bool record_history) {
    if (!b || dir.size == 0) return false;
    return fb_load_dir(b, dir, record_history, false);
}

bool rvfb_browser_up(rvfb_browser_t *b) {
    if (!b || b->dir.size == 0) return false;
    proven_u8str_view_t parent = rvfb_path_parent(b->dir);
    if (parent.size == 0) return false;
    char pbuf[RVFB_PATH_MAX];
    if (parent.size >= sizeof pbuf) return false;
    proven_sys_mem_copy(pbuf, parent.ptr, parent.size);
    pbuf[parent.size] = '\0';
    return fb_load_dir(b, (proven_u8str_view_t){ (const proven_byte_t *)pbuf, parent.size }, true, true);
}

bool rvfb_browser_back(rvfb_browser_t *b) {
    if (!b || b->back_n == 0) return false;
    char dst[RVFB_PATH_MAX];
    size_t dlen = 0;
    if (!fb_hist_pop(b->back_hist, b->back_len, &b->back_n, dst, sizeof dst, &dlen)) return false;
    if (b->dir_len > 0) fb_hist_push(b->fwd_hist, b->fwd_len, &b->fwd_n, b->dir);
    return fb_load_dir(b, (proven_u8str_view_t){ (const proven_byte_t *)dst, dlen }, false, true);
}

bool rvfb_browser_forward(rvfb_browser_t *b) {
    if (!b || b->fwd_n == 0) return false;
    char dst[RVFB_PATH_MAX];
    size_t dlen = 0;
    if (!fb_hist_pop(b->fwd_hist, b->fwd_len, &b->fwd_n, dst, sizeof dst, &dlen)) return false;
    if (b->dir_len > 0) fb_hist_push(b->back_hist, b->back_len, &b->back_n, b->dir);
    return fb_load_dir(b, (proven_u8str_view_t){ (const proven_byte_t *)dst, dlen }, false, false);
}

bool rvfb_browser_refresh(rvfb_browser_t *b) {
    if (!b || b->dir_len == 0) return false;
    char cur[RVFB_PATH_MAX];
    proven_sys_mem_copy(cur, b->dir_buf, b->dir_len + 1);
    return fb_load_dir(b, (proven_u8str_view_t){ (const proven_byte_t *)cur, b->dir_len }, false, false);
}

bool rvfb_browser_can_back(const rvfb_browser_t *b) { return b && b->back_n > 0; }
bool rvfb_browser_can_forward(const rvfb_browser_t *b) { return b && b->fwd_n > 0; }

bool rvfb_browser_set_filter(rvfb_browser_t *b, proven_u8str_view_t words) {
    if (!b) return false;
    size_t len = words.ptr ? words.size : 0;
    if (len >= RVFB_FILTER_MAX) len = RVFB_FILTER_MAX - 1;
    if (len > 0) proven_sys_mem_copy(b->filter_buf, words.ptr, len);
    b->filter_buf[len] = '\0';
    b->filter_len = len;
    return fb_rebuild_view(b);
}

void rvfb_browser_set_sort(rvfb_browser_t *b, rvfb_sort_key_t key, bool desc, bool folders_first) {
    if (!b) return;
    b->sort_key = key;
    b->sort_desc = desc;
    b->folders_first = folders_first;
    (void)fb_rebuild_view(b);
}

void rvfb_browser_set_pick_mode(rvfb_browser_t *b, rvfb_pick_mode_t mode) {
    if (!b) return;
    b->pick_mode = mode;
    b->range_anchor = RVFB_NO_INDEX;
}

static void fb_set_sel(rvfb_browser_t *b, size_t view_idx, bool on) {
    if (!b || view_idx >= b->view.count || !b->view_selected) return;
    b->view_selected[view_idx] = on;
    if (b->full_selected && b->view_to_full && b->view_to_full[view_idx] < b->full.count) {
        b->full_selected[b->view_to_full[view_idx]] = on;
    }
}

void rvfb_browser_move_focus(rvfb_browser_t *b, size_t target) {
    if (!b || b->view.count == 0) return;
    if (target >= b->view.count) target = b->view.count - 1;
    b->focus = target;
    b->focus_usable = true;
    b->anchor = target;
    b->alone = RVFB_NO_INDEX;
}

bool rvfb_browser_range_key(rvfb_browser_t *b, size_t target) {
    if (!b || b->view.count == 0) return false;
    if (target >= b->view.count) target = b->view.count - 1;
    size_t anchor = (b->anchor < b->view.count) ? b->anchor : (b->focus < b->view.count ? b->focus : 0);
    size_t lo = anchor < target ? anchor : target;
    size_t hi = anchor > target ? anchor : target;
    for (size_t i = lo; i <= hi; ++i) fb_set_sel(b, i, true);
    b->anchor = anchor;
    b->focus = target;
    b->focus_usable = true;
    b->alone = RVFB_NO_INDEX;
    return true;
}

bool rvfb_browser_click(rvfb_browser_t *b, size_t index, bool ctrl, bool shift) {
    if (!b || index >= b->view.count) return false;
    if (shift) {
        size_t anchor = b->anchor < b->view.count ? b->anchor : index;
        if (!ctrl) rvfb_browser_clear_selection(b);
        size_t lo = anchor < index ? anchor : index;
        size_t hi = anchor > index ? anchor : index;
        for (size_t i = lo; i <= hi; ++i) fb_set_sel(b, i, true);
        b->anchor = anchor;
        b->focus = index;
        b->focus_usable = true;
        b->alone = RVFB_NO_INDEX;
        return true;
    }
    if (ctrl) {
        bool cur = b->view_selected && b->view_selected[index];
        fb_set_sel(b, index, !cur);
        b->anchor = index;
        b->focus = index;
        b->focus_usable = true;
        b->alone = RVFB_NO_INDEX;
        return true;
    }
    rvfb_browser_move_focus(b, index);
    return true;
}

bool rvfb_browser_toggle(rvfb_browser_t *b, size_t index) {
    if (!b || index >= b->view.count || !b->view_selected) return false;
    fb_set_sel(b, index, !b->view_selected[index]);
    b->anchor = index;
    b->focus = index;
    b->focus_usable = true;
    b->alone = RVFB_NO_INDEX;
    return true;
}

bool rvfb_browser_tap(rvfb_browser_t *b, size_t index) {
    if (!b || index >= b->view.count || !b->view_selected) return false;
    b->focus = index;
    b->focus_usable = true;
    b->alone = RVFB_NO_INDEX;
    if (b->pick_mode == RVFB_PICK_SINGLE) {
        b->anchor = index;
        return false;   /* caller opens folder / activates item */
    }
    if (b->pick_mode == RVFB_PICK_INDIVIDUAL) {
        fb_set_sel(b, index, !b->view_selected[index]);
        b->anchor = index;
        return true;
    }
    /* RVFB_PICK_RANGE */
    if (b->range_anchor == RVFB_NO_INDEX || b->range_anchor >= b->view.count) {
        fb_set_sel(b, index, !b->view_selected[index]);
        b->range_anchor = index;
        b->anchor = index;
        return true;
    }
    size_t a = b->range_anchor;
    if (index == a) {
        b->range_anchor = RVFB_NO_INDEX;
        return true;
    }
    size_t lo = a < index ? a : index;
    size_t hi = a > index ? a : index;
    for (size_t i = lo; i <= hi; ++i) {
        if (i != a) fb_set_sel(b, i, !b->view_selected[i]);
    }
    b->range_anchor = RVFB_NO_INDEX;
    b->anchor = index;
    return true;
}

size_t rvfb_browser_select_all(rvfb_browser_t *b, bool include_dirs) {
    if (!b || !b->view_selected) return 0;
    size_t n = 0;
    for (size_t i = 0; i < b->view.count; ++i) {
        if (!include_dirs && b->view.entries[i].is_dir) continue;
        fb_set_sel(b, i, true);
        n++;
    }
    return n;
}

void rvfb_browser_clear_selection(rvfb_browser_t *b) {
    if (!b) return;
    if (b->view_selected && b->view.count) proven_sys_mem_zero(b->view_selected, b->view.count * sizeof(bool));
    if (b->full_selected && b->full.count) proven_sys_mem_zero(b->full_selected, b->full.count * sizeof(bool));
    b->range_anchor = RVFB_NO_INDEX;
}

bool rvfb_browser_type_ahead(rvfb_browser_t *b, char ch) {
    if (!b || b->view.count == 0) return false;
    proven_byte_t c = (proven_byte_t)ch;
    if (c >= 'A' && c <= 'Z') c = (proven_byte_t)(c + ('a' - 'A'));
    size_t start = (b->focus + 1) % b->view.count;
    for (size_t step = 0; step < b->view.count; ++step) {
        size_t idx = (start + step) % b->view.count;
        proven_u8str_view_t nm = b->view.entries[idx].name;
        if (nm.size == 0) continue;
        proven_byte_t first = nm.ptr[0];
        if (first >= 'A' && first <= 'Z') first = (proven_byte_t)(first + ('a' - 'A'));
        if (first == c) {
            b->focus = idx;
            b->focus_usable = true;
            b->anchor = idx;
            return true;
        }
    }
    return false;
}

rvfb_operand_t rvfb_browser_operand(const rvfb_browser_t *b) {
    rvfb_operand_t none = { .ticked = false, .one = RVFB_NO_INDEX };
    if (!b || b->view.count == 0) return none;
    if (b->alone < b->view.count && b->focus == b->alone && b->view_selected && !b->view_selected[b->alone]) {
        return (rvfb_operand_t){ .ticked = false, .one = b->alone };
    }
    if (b->view_selected) {
        for (size_t i = 0; i < b->view.count; ++i) {
            if (b->view_selected[i]) return (rvfb_operand_t){ .ticked = true, .one = RVFB_NO_INDEX };
        }
    }
    if (b->focus_usable && b->focus < b->view.count) return (rvfb_operand_t){ .ticked = false, .one = b->focus };
    return none;
}

bool rvfb_browser_operand_has(const rvfb_browser_t *b, const rvfb_operand_t *op, size_t index) {
    if (!b || !op || index >= b->view.count) return false;
    if (op->ticked) return b->view_selected && b->view_selected[index];
    return op->one == index;
}

void rvfb_browser_selection_metrics(const rvfb_browser_t *b, size_t *out_count, uint64_t *out_bytes) {
    if (out_count) *out_count = 0;
    if (out_bytes) *out_bytes = 0;
    if (!b || !b->view_selected) return;
    size_t cnt = 0;
    uint64_t bytes = 0;
    for (size_t i = 0; i < b->view.count; ++i) {
        if (!b->view_selected[i]) continue;
        cnt++;
        if (!b->view.entries[i].is_dir) bytes += b->view.entries[i].size_bytes;
    }
    if (out_count) *out_count = cnt;
    if (out_bytes) *out_bytes = bytes;
}
