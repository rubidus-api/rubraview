#include "rvfb_choose.h"

static proven_u8str_view_t fb_first_ext(proven_u8str_view_t pattern) {
    size_t i = 0;
    while (i < pattern.size) {
        size_t start = i;
        while (i < pattern.size && pattern.ptr[i] != ';') i++;
        proven_u8str_view_t one = { pattern.ptr + start, i - start };
        while (one.size && (one.ptr[0] == ' ' || one.ptr[0] == '\t')) { one.ptr++; one.size--; }
        while (one.size && (one.ptr[one.size - 1] == ' ' || one.ptr[one.size - 1] == '\t')) one.size--;
        if (one.size >= 3 && one.ptr[0] == '*' && one.ptr[1] == '.') {
            bool plain = true;
            for (size_t k = 2; k < one.size; ++k) {
                if (one.ptr[k] == '*' || one.ptr[k] == '?') { plain = false; break; }
            }
            if (plain) return (proven_u8str_view_t){ one.ptr + 1, one.size - 1 };   /* includes '.' */
        }
        if (i < pattern.size) i++;
    }
    return PROVEN_LIT("");
}

bool rvfb_choose_allows(const rvfb_choose_spec_t *spec, proven_u8str_view_t name, bool is_dir) {
    if (is_dir) return true;
    if (!spec) return true;
    if (spec->mode == RVFB_CHOOSE_FOLDER) return false;
    if (spec->filter_count == 0 || spec->active_filter >= spec->filter_count) return true;
    proven_u8str_view_t pat = spec->filters[spec->active_filter].pattern;
    if (pat.size == 0 || proven_u8str_view_eq(pat, PROVEN_LIT("*.*")) || proven_u8str_view_eq(pat, PROVEN_LIT("*")))
        return true;
    return rvfb_glob_match(name, pat);
}

size_t rvfb_choose_save_name(proven_u8str_view_t typed, proven_u8str_view_t pattern, char *out, size_t cap) {
    if (!out || cap == 0 || !typed.ptr) return 0;
    size_t a = 0, z = typed.size;
    while (a < z && (typed.ptr[a] == ' ' || typed.ptr[a] == '\t')) a++;
    while (z > a && (typed.ptr[z - 1] == ' ' || typed.ptr[z - 1] == '\t')) z--;
    if (a >= z) return 0;
    proven_u8str_view_t clean = { typed.ptr + a, z - a };
    if (!rvfb_path_name_ok(clean)) return 0;

    bool has_ext = false;
    if (pattern.size == 0 || proven_u8str_view_eq(pattern, PROVEN_LIT("*.*")) || proven_u8str_view_eq(pattern, PROVEN_LIT("*"))) {
        has_ext = true;
    } else if (rvfb_glob_match(clean, pattern)) {
        has_ext = true;
    } else if (rvfb_path_ext(clean).size > 0) {
        has_ext = true;   /* user typed an explicit extension */
    }

    proven_u8str_view_t add = has_ext ? PROVEN_LIT("") : fb_first_ext(pattern);
    size_t total = clean.size + add.size;
    if (total + 1 > cap) return 0;
    proven_sys_mem_copy(out, clean.ptr, clean.size);
    if (add.size) proven_sys_mem_copy(out + clean.size, add.ptr, add.size);
    out[total] = '\0';
    return total;
}

static bool fb_keep_view(proven_arena_t *arena, proven_u8str_view_t src, proven_u8str_view_t *dst) {
    if (!arena || !dst) return false;
    proven_result_mem_mut_t r = proven_arena_alloc(arena, src.size + 1);
    if (!proven_is_ok(r.err)) return false;
    if (src.size) proven_sys_mem_copy(r.value.ptr, src.ptr, src.size);
    r.value.ptr[src.size] = '\0';
    *dst = (proven_u8str_view_t){ (const proven_byte_t *)r.value.ptr, src.size };
    return true;
}

rvfb_choose_action_t rvfb_choose_accept(const rvfb_browser_t *b, const rvfb_choose_spec_t *spec,
                                        proven_u8str_view_t typed_save_name, proven_arena_t *out_arena,
                                        proven_u8str_view_t *out_paths, size_t out_cap, size_t *out_count) {
    if (out_count) *out_count = 0;
    if (!b || !spec || !out_arena || !out_paths || out_cap == 0) return RVFB_CHOOSE_NONE;

    bool in_places = rvfb_path_is_places(b->dir);
    if (spec->mode == RVFB_CHOOSE_SAVE) {
        if (in_places || b->dir.size == 0) return RVFB_CHOOSE_NEED_TARGET;
        proven_u8str_view_t pat = (spec->active_filter < spec->filter_count) ? spec->filters[spec->active_filter].pattern : PROVEN_LIT("");
        char name_buf[512];
        size_t n = rvfb_choose_save_name(typed_save_name, pat, name_buf, sizeof name_buf);
        if (n == 0) return RVFB_CHOOSE_INVALID_NAME;
        proven_u8str_view_t joined = rvfb_path_join(out_arena, b->dir, (proven_u8str_view_t){ (const proven_byte_t *)name_buf, n });
        if (joined.size == 0) return RVFB_CHOOSE_NONE;
        out_paths[0] = joined;
        if (out_count) *out_count = 1;
        return RVFB_CHOOSE_ACCEPT;
    }

    rvfb_operand_t op = rvfb_browser_operand(b);
    if (spec->mode == RVFB_CHOOSE_FOLDER) {
        proven_u8str_view_t chosen = b->dir;
        for (size_t i = 0; i < b->view.count; ++i) {
            if (rvfb_browser_operand_has(b, &op, i) && b->view.entries[i].is_dir) {
                chosen = b->view.entries[i].path;
                break;
            }
        }
        if (chosen.size == 0 || rvfb_path_is_places(chosen)) return RVFB_CHOOSE_NEED_TARGET;
        if (!fb_keep_view(out_arena, chosen, &out_paths[0])) return RVFB_CHOOSE_NONE;
        if (out_count) *out_count = 1;
        return RVFB_CHOOSE_ACCEPT;
    }

    /* FILE or FILES */
    size_t got = 0;
    for (size_t i = 0; i < b->view.count && got < out_cap; ++i) {
        if (!rvfb_browser_operand_has(b, &op, i)) continue;
        const rvfb_entry_t *e = &b->view.entries[i];
        if (e->is_dir) continue;
        if (!fb_keep_view(out_arena, e->path, &out_paths[got])) break;
        got++;
        if (spec->mode == RVFB_CHOOSE_FILE) break;
    }
    if (got == 0 && b->focus < b->view.count && b->view.entries[b->focus].is_dir) {
        return RVFB_CHOOSE_ENTER_DIR;
    }
    if (got == 0) return RVFB_CHOOSE_NEED_TARGET;
    if (out_count) *out_count = got;
    return RVFB_CHOOSE_ACCEPT;
}
