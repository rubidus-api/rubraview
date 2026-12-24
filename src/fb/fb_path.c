#include "rvfb_path.h"

static inline bool fb_sep(proven_byte_t c) { return c == '/' || c == '\\'; }

static inline proven_byte_t fb_lower(proven_byte_t c) {
    return c >= 'A' && c <= 'Z' ? (proven_byte_t)(c + ('a' - 'A')) : c;
}

static inline bool fb_digit(proven_byte_t c) { return c >= '0' && c <= '9'; }

static inline bool fb_ws(proven_byte_t c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

static bool fb_view_eq_ci(proven_u8str_view_t a, proven_u8str_view_t b) {
    if (a.size != b.size) return false;
    for (size_t i = 0; i < a.size; ++i) {
        if (fb_lower(a.ptr[i]) != fb_lower(b.ptr[i])) return false;
    }
    return true;
}

static size_t fb_trim_seps(proven_u8str_view_t p) {
    size_t n = p.size;
    while (n > 0 && fb_sep(p.ptr[n - 1])) {
        if (n == 1 && fb_sep(p.ptr[0])) break;                              /* POSIX "/" */
        if (n == 3 && p.ptr[1] == ':' && fb_sep(p.ptr[2])) break;           /* "C:/" */
        n--;
    }
    return n;
}

static bool fb_is_unc_share_root(proven_u8str_view_t p) {
    if (p.size < 5 || !fb_sep(p.ptr[0]) || !fb_sep(p.ptr[1])) return false;
    size_t i = 2;
    while (i < p.size && !fb_sep(p.ptr[i])) i++;
    if (i == 2 || i >= p.size) return false;
    i++;
    if (i >= p.size) return false;
    while (i < p.size && !fb_sep(p.ptr[i])) i++;
    return i == p.size;
}

bool rvfb_path_is_places(proven_u8str_view_t dir) {
    return proven_u8str_view_eq(dir, PROVEN_LIT(RVFB_PLACE_PC));
}

bool rvfb_path_is_recent(proven_u8str_view_t dir) {
    return proven_u8str_view_eq(dir, PROVEN_LIT(RVFB_PLACE_RECENT));
}

bool rvfb_path_is_desktop(proven_u8str_view_t dir) {
    return proven_u8str_view_eq(dir, PROVEN_LIT(RVFB_PLACE_DESKTOP));
}

proven_u8str_view_t rvfb_path_basename(proven_u8str_view_t path) {
    if (path.size == 0 || !path.ptr) return PROVEN_LIT("");
    size_t end = path.size;
    while (end > 1 && fb_sep(path.ptr[end - 1])) end--;
    if (end == 1 && fb_sep(path.ptr[0])) return (proven_u8str_view_t){ path.ptr, 1 };
    if (end >= 2 && end <= 3 && path.ptr[1] == ':' && (end == 2 || fb_sep(path.ptr[2])))
        return (proven_u8str_view_t){ path.ptr, 2 };
    size_t i = end;
    while (i > 0 && !fb_sep(path.ptr[i - 1])) i--;
    return (proven_u8str_view_t){ path.ptr + i, end - i };
}

proven_u8str_view_t rvfb_path_dirname(proven_u8str_view_t path) {
    if (path.size == 0 || !path.ptr) return PROVEN_LIT("");
    size_t end = fb_trim_seps(path);
    if ((end == 1 && fb_sep(path.ptr[0])) || (end == 3 && path.ptr[1] == ':' && fb_sep(path.ptr[2])))
        return PROVEN_LIT("");
    size_t i = end;
    while (i > 0 && !fb_sep(path.ptr[i - 1])) i--;
    if (i == 0) return PROVEN_LIT("");
    while (i > 1 && fb_sep(path.ptr[i - 1])) {
        if (i == 3 && path.ptr[1] == ':') break;
        i--;
    }
    return (proven_u8str_view_t){ path.ptr, i };
}

proven_u8str_view_t rvfb_path_ext(proven_u8str_view_t name) {
    proven_u8str_view_t base = rvfb_path_basename(name);
    for (size_t i = base.size; i > 0; --i) {
        if (base.ptr[i - 1] == '.') {
            if (i == 1) return PROVEN_LIT("");   /* dotfile without ext */
            return (proven_u8str_view_t){ base.ptr + i - 1, base.size - (i - 1) };
        }
    }
    return PROVEN_LIT("");
}

proven_u8str_view_t rvfb_path_join(proven_arena_t *arena, proven_u8str_view_t dir, proven_u8str_view_t name) {
    if (!arena || name.size == 0) return PROVEN_LIT("");
    if (dir.size == 0) {
        proven_result_mem_mut_t r = proven_arena_alloc(arena, name.size + 1);
        if (!proven_is_ok(r.err)) return PROVEN_LIT("");
        proven_sys_mem_copy(r.value.ptr, name.ptr, name.size);
        r.value.ptr[name.size] = '\0';
        return (proven_u8str_view_t){ (const proven_byte_t *)r.value.ptr, name.size };
    }
    size_t dlen = dir.size;
    while (dlen > 1 && fb_sep(dir.ptr[dlen - 1])) {
        if (dlen == 3 && dir.ptr[1] == ':' && fb_sep(dir.ptr[2])) break;
        dlen--;
    }
    bool need_sep = !fb_sep(dir.ptr[dlen - 1]);
    size_t total = dlen + (need_sep ? 1 : 0) + name.size;
    proven_result_mem_mut_t r = proven_arena_alloc(arena, total + 1);
    if (!proven_is_ok(r.err)) return PROVEN_LIT("");
    proven_sys_mem_copy(r.value.ptr, dir.ptr, dlen);
    size_t at = dlen;
    if (need_sep) r.value.ptr[at++] = '/';
    proven_sys_mem_copy(r.value.ptr + at, name.ptr, name.size);
    r.value.ptr[total] = '\0';
    return (proven_u8str_view_t){ (const proven_byte_t *)r.value.ptr, total };
}

static bool fb_path_fold_case(proven_u8str_view_t a, proven_u8str_view_t b) {
#ifdef _WIN32
    (void)a; (void)b;
    return true;   /* a path from the current folder too: `a.txt` made `A.txt` is not a name that is taken */
#else
    if ((a.size >= 2 && a.ptr[1] == ':') || (b.size >= 2 && b.ptr[1] == ':')) return true;
    if ((a.size >= 2 && fb_sep(a.ptr[0]) && fb_sep(a.ptr[1])) ||
        (b.size >= 2 && fb_sep(b.ptr[0]) && fb_sep(b.ptr[1]))) return true;
    return false;
#endif
}

bool rvfb_path_same(proven_u8str_view_t a, proven_u8str_view_t b) {
    if (!a.ptr || !b.ptr) return a.size == 0 && b.size == 0;
    size_t an = fb_trim_seps(a);
    size_t bn = fb_trim_seps(b);
    if (an != bn) return false;
    bool fold = fb_path_fold_case(a, b);
    for (size_t i = 0; i < an; ++i) {
        proven_byte_t ca = a.ptr[i], cb = b.ptr[i];
        if (fb_sep(ca) && fb_sep(cb)) continue;
        if (fold) {
            ca = fb_lower(ca);
            cb = fb_lower(cb);
        }
        if (ca != cb) return false;
    }
    return true;
}

bool rvfb_path_name_ok(proven_u8str_view_t name) {
    if (!name.ptr || name.size == 0 || name.size > 255) return false;
    if (proven_u8str_view_eq(name, PROVEN_LIT(".")) || proven_u8str_view_eq(name, PROVEN_LIT(".."))) return false;
    proven_byte_t last = name.ptr[name.size - 1];
    if (last == '.' || last == ' ') return false;
    for (size_t i = 0; i < name.size; ++i) {
        proven_byte_t c = name.ptr[i];
        if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' ||
            c == '?' || c == '"' || c == '<' || c == '>' || c == '|') return false;
    }
    /* Reserved DOS/Windows device names (CON, PRN, AUX, NUL, COM1..9, LPT1..9) */
    proven_u8str_view_t stem = name;
    for (size_t i = 0; i < name.size; ++i) {
        if (name.ptr[i] == '.') { stem.size = i; break; }
    }
    static const char *const DEV4[] = { "con", "prn", "aux", "nul" };
    for (size_t i = 0; i < 4; ++i) {
        if (fb_view_eq_ci(stem, proven_u8str_view_from_cstr(DEV4[i]))) return false;
    }
    if (stem.size == 4 && fb_digit(stem.ptr[3]) && stem.ptr[3] != '0') {
        proven_u8str_view_t pre = { stem.ptr, 3 };
        if (fb_view_eq_ci(pre, PROVEN_LIT("com")) || fb_view_eq_ci(pre, PROVEN_LIT("lpt"))) return false;
    }
    return true;
}

proven_u8str_view_t rvfb_path_parent(proven_u8str_view_t dir) {
    if (dir.size == 0 || rvfb_path_is_places(dir)) return PROVEN_LIT("");
    if (rvfb_path_is_recent(dir) || rvfb_path_is_desktop(dir)) return PROVEN_LIT(RVFB_PLACE_PC);
    size_t n = fb_trim_seps(dir);
    proven_u8str_view_t trimmed = { dir.ptr, n };
    if ((n == 1 && fb_sep(dir.ptr[0])) ||
        (n == 2 && dir.ptr[1] == ':') ||
        (n == 3 && dir.ptr[1] == ':' && fb_sep(dir.ptr[2])) ||
        fb_is_unc_share_root(trimmed)) {
        return PROVEN_LIT(RVFB_PLACE_PC);
    }
    proven_u8str_view_t p = rvfb_path_dirname(trimmed);
    return p.size ? p : PROVEN_LIT(RVFB_PLACE_PC);
}

proven_u8str_view_t rvfb_path_typed_clean(proven_arena_t *arena, proven_u8str_view_t typed, proven_u8str_view_t current) {
    if (!arena || !typed.ptr) return PROVEN_LIT("");
    size_t start = 0, end = typed.size;
    while (start < end && fb_ws(typed.ptr[start])) start++;
    while (end > start && fb_ws(typed.ptr[end - 1])) end--;
    if (end - start >= 2 && typed.ptr[start] == '"' && typed.ptr[end - 1] == '"') {
        start++;
        end--;
    }
    while (start < end && fb_ws(typed.ptr[start])) start++;
    while (end > start && fb_ws(typed.ptr[end - 1])) end--;
    if (start >= end) return PROVEN_LIT("");
    proven_u8str_view_t s = { typed.ptr + start, end - start };
    if (rvfb_path_is_places(s) || rvfb_path_is_recent(s) || rvfb_path_is_desktop(s)) {
        proven_result_mem_mut_t r = proven_arena_alloc(arena, s.size + 1);
        if (!proven_is_ok(r.err)) return PROVEN_LIT("");
        proven_sys_mem_copy(r.value.ptr, s.ptr, s.size);
        r.value.ptr[s.size] = '\0';
        return (proven_u8str_view_t){ (const proven_byte_t *)r.value.ptr, s.size };
    }
    if (s.size == 2 && s.ptr[1] == ':') {
        proven_result_mem_mut_t r = proven_arena_alloc(arena, 4);
        if (!proven_is_ok(r.err)) return PROVEN_LIT("");
        r.value.ptr[0] = s.ptr[0]; r.value.ptr[1] = ':'; r.value.ptr[2] = '/'; r.value.ptr[3] = '\0';
        return (proven_u8str_view_t){ (const proven_byte_t *)r.value.ptr, 3 };
    }
    bool is_abs = fb_sep(s.ptr[0]) || (s.size >= 2 && s.ptr[1] == ':');
    if (!is_abs && current.size > 0 && !rvfb_path_is_places(current) && !rvfb_path_is_recent(current)) {
        return rvfb_path_join(arena, current, s);
    }
    size_t clean_len = fb_trim_seps(s);
    proven_result_mem_mut_t r = proven_arena_alloc(arena, clean_len + 1);
    if (!proven_is_ok(r.err)) return PROVEN_LIT("");
    proven_sys_mem_copy(r.value.ptr, s.ptr, clean_len);
    r.value.ptr[clean_len] = '\0';
    return (proven_u8str_view_t){ (const proven_byte_t *)r.value.ptr, clean_len };
}

rvfb_breadcrumbs_t rvfb_path_breadcrumbs(proven_u8str_view_t path) {
    rvfb_breadcrumbs_t out = {0};
    out.items[out.count++] = (rvfb_breadcrumb_t){ PROVEN_LIT("PC"), PROVEN_LIT(RVFB_PLACE_PC) };
    if (path.size == 0 || rvfb_path_is_places(path)) return out;
    if (rvfb_path_is_recent(path)) {
        out.items[out.count++] = (rvfb_breadcrumb_t){ PROVEN_LIT("Recent"), PROVEN_LIT(RVFB_PLACE_RECENT) };
        return out;
    }
    if (rvfb_path_is_desktop(path)) {
        out.items[out.count++] = (rvfb_breadcrumb_t){ PROVEN_LIT("Desktop"), PROVEN_LIT(RVFB_PLACE_DESKTOP) };
        return out;
    }
    size_t i = 0;
    if (path.size >= 2 && path.ptr[1] == ':') {
        size_t len = (path.size >= 3 && fb_sep(path.ptr[2])) ? 3 : 2;
        out.items[out.count++] = (rvfb_breadcrumb_t){ (proven_u8str_view_t){ path.ptr, 2 }, (proven_u8str_view_t){ path.ptr, len } };
        i = len;
    } else if (path.size >= 2 && fb_sep(path.ptr[0]) && fb_sep(path.ptr[1])) {
        i = 2;
        while (i < path.size && !fb_sep(path.ptr[i])) i++;
        if (i < path.size && fb_sep(path.ptr[i])) i++;
        while (i < path.size && !fb_sep(path.ptr[i])) i++;
        out.items[out.count++] = (rvfb_breadcrumb_t){ (proven_u8str_view_t){ path.ptr, i }, (proven_u8str_view_t){ path.ptr, i } };
    } else if (fb_sep(path.ptr[0])) {
        out.items[out.count++] = (rvfb_breadcrumb_t){ PROVEN_LIT("/"), (proven_u8str_view_t){ path.ptr, 1 } };
        i = 1;
    }
    while (i < path.size && out.count < RVFB_MAX_CRUMBS) {
        while (i < path.size && fb_sep(path.ptr[i])) i++;
        if (i >= path.size) break;
        size_t start = i;
        while (i < path.size && !fb_sep(path.ptr[i])) i++;
        out.items[out.count++] = (rvfb_breadcrumb_t){
            (proven_u8str_view_t){ path.ptr + start, i - start },
            (proven_u8str_view_t){ path.ptr, i }
        };
    }
    return out;
}

size_t rvfb_path_came_from(const rvfb_listing_t *listing, proven_u8str_view_t was) {
    if (!listing || !listing->entries || listing->count == 0 || was.size == 0) return RVFB_NO_INDEX;
    size_t best = RVFB_NO_INDEX;
    size_t best_len = 0;
    bool fold = fb_path_fold_case(was, was);
    size_t was_len = fb_trim_seps(was);
    for (size_t i = 0; i < listing->count; ++i) {
        proven_u8str_view_t p = listing->entries[i].path;
        size_t plen = fb_trim_seps(p);
        if (plen == 0 || plen > was_len) continue;
        bool prefix_eq = true;
        for (size_t k = 0; k < plen; ++k) {
            proven_byte_t ca = p.ptr[k], cb = was.ptr[k];
            if (fb_sep(ca) && fb_sep(cb)) continue;
            if (fold) { ca = fb_lower(ca); cb = fb_lower(cb); }
            if (ca != cb) { prefix_eq = false; break; }
        }
        if (!prefix_eq) continue;
        if (plen == was_len || fb_sep(was.ptr[plen])) {
            if (plen > best_len) {
                best_len = plen;
                best = i;
            }
        }
    }
    return best;
}

static size_t fb_space_at(proven_u8str_view_t s, size_t at) {
    if (s.ptr[at] == ' ' || s.ptr[at] == '\t') return 1;
    if (at + 2 < s.size && s.ptr[at] == 0xE3 && s.ptr[at + 1] == 0x80 && s.ptr[at + 2] == 0x80) return 3;
    return 0;
}

static bool fb_contains_ci(proven_u8str_view_t hay, proven_u8str_view_t needle) {
    if (needle.size == 0) return true;
    if (needle.size > hay.size) return false;
    for (size_t i = 0; i + needle.size <= hay.size; ++i) {
        bool ok = true;
        for (size_t k = 0; k < needle.size; ++k) {
            if (fb_lower(hay.ptr[i + k]) != fb_lower(needle.ptr[k])) { ok = false; break; }
        }
        if (ok) return true;
    }
    return false;
}

bool rvfb_name_holds_words(proven_u8str_view_t name, proven_u8str_view_t words) {
    if (words.size == 0) return true;
    size_t i = 0;
    while (i < words.size) {
        size_t sp;
        while (i < words.size && (sp = fb_space_at(words, i)) > 0) i += sp;
        if (i >= words.size) break;
        size_t start = i;
        while (i < words.size && fb_space_at(words, i) == 0) i++;
        if (!fb_contains_ci(name, (proven_u8str_view_t){ words.ptr + start, i - start })) return false;
    }
    return true;
}

static bool fb_glob_one(proven_u8str_view_t name, proven_u8str_view_t pat) {
    size_t ni = 0, pi = 0, star_pi = RVFB_NO_INDEX, star_ni = 0;
    while (ni < name.size) {
        if (pi < pat.size && (pat.ptr[pi] == '?' || fb_lower(pat.ptr[pi]) == fb_lower(name.ptr[ni]))) {
            ni++; pi++;
        } else if (pi < pat.size && pat.ptr[pi] == '*') {
            star_pi = pi++;
            star_ni = ni;
        } else if (star_pi != RVFB_NO_INDEX) {
            pi = star_pi + 1;
            ni = ++star_ni;
        } else {
            return false;
        }
    }
    while (pi < pat.size && pat.ptr[pi] == '*') pi++;
    return pi == pat.size;
}

bool rvfb_glob_match(proven_u8str_view_t name, proven_u8str_view_t pattern_list) {
    if (pattern_list.size == 0) return true;
    size_t i = 0;
    while (i < pattern_list.size) {
        size_t start = i;
        while (i < pattern_list.size && pattern_list.ptr[i] != ';') i++;
        proven_u8str_view_t one = { pattern_list.ptr + start, i - start };
        while (one.size && fb_ws(one.ptr[0])) { one.ptr++; one.size--; }
        while (one.size && fb_ws(one.ptr[one.size - 1])) one.size--;
        if (one.size > 0 && fb_glob_one(name, one)) return true;
        if (i < pattern_list.size) i++;
    }
    return false;
}

int rvfb_natural_cmp(proven_u8str_view_t a, proven_u8str_view_t b) {
    size_t ia = 0, ib = 0;
    while (ia < a.size && ib < b.size) {
        proven_byte_t ca = a.ptr[ia], cb = b.ptr[ib];
        if (fb_digit(ca) && fb_digit(cb)) {
            size_t za = ia, zb = ib;
            while (ia < a.size && a.ptr[ia] == '0') ia++;
            while (ib < b.size && b.ptr[ib] == '0') ib++;
            size_t da = ia, db = ib;
            while (ia < a.size && fb_digit(a.ptr[ia])) ia++;
            while (ib < b.size && fb_digit(b.ptr[ib])) ib++;
            size_t la = ia - da, lb = ib - db;
            if (la != lb) return la < lb ? -1 : 1;
            for (size_t k = 0; k < la; ++k) {
                if (a.ptr[da + k] != b.ptr[db + k]) return a.ptr[da + k] < b.ptr[db + k] ? -1 : 1;
            }
            size_t total_a = ia - za, total_b = ib - zb;
            if (total_a != total_b) return total_a < total_b ? -1 : 1;
            continue;
        }
        proven_byte_t la = fb_lower(ca), lb = fb_lower(cb);
        if (la != lb) return la < lb ? -1 : 1;
        if (ca != cb) return ca < cb ? -1 : 1;
        ia++; ib++;
    }
    return (ia < a.size) - (ib < b.size);
}

static int fb_cmp_entry(const rvfb_entry_t *a, const rvfb_entry_t *b, rvfb_sort_key_t key, bool desc, bool folders_first) {
    if (a->is_dir != b->is_dir) {
        if (folders_first) return a->is_dir ? -1 : 1;
        return a->is_dir ? 1 : -1;
    }
    int c = 0;
    switch (key) {
        case RVFB_SORT_TYPE: {
            proven_u8str_view_t ea = rvfb_path_ext(a->name), eb = rvfb_path_ext(b->name);
            c = rvfb_natural_cmp(ea, eb);
            break;
        }
        case RVFB_SORT_SIZE:
            c = (a->size_bytes > b->size_bytes) - (a->size_bytes < b->size_bytes);
            break;
        case RVFB_SORT_CREATED:
            c = (a->ctime > b->ctime) - (a->ctime < b->ctime);
            break;
        case RVFB_SORT_MODIFIED:
            c = (a->mtime > b->mtime) - (a->mtime < b->mtime);
            break;
        case RVFB_SORT_NAME:
        default:
            c = rvfb_natural_cmp(a->name, b->name);
            return desc ? -c : c;
    }
    if (c == 0) return rvfb_natural_cmp(a->name, b->name);
    return desc ? -c : c;
}

static void fb_mergesort_idx(const rvfb_listing_t *listing, rvfb_sort_key_t key, bool desc, bool folders_first,
                            size_t *order, size_t *tmp, size_t lo, size_t hi) {
    if (hi - lo <= 1) return;
    size_t mid = lo + (hi - lo) / 2;
    fb_mergesort_idx(listing, key, desc, folders_first, order, tmp, lo, mid);
    fb_mergesort_idx(listing, key, desc, folders_first, order, tmp, mid, hi);
    size_t i = lo, j = mid, k = lo;
    while (i < mid && j < hi) {
        if (fb_cmp_entry(&listing->entries[order[i]], &listing->entries[order[j]], key, desc, folders_first) <= 0)
            tmp[k++] = order[i++];
        else
            tmp[k++] = order[j++];
    }
    while (i < mid) tmp[k++] = order[i++];
    while (j < hi) tmp[k++] = order[j++];
    for (size_t p = lo; p < hi; ++p) order[p] = tmp[p];
}

void rvfb_sort_order(const rvfb_listing_t *listing, rvfb_sort_key_t key, bool descending, bool folders_first, size_t *order) {
    if (!listing || !order || listing->count == 0) return;
    for (size_t i = 0; i < listing->count; ++i) order[i] = i;
    if (listing->count < 2) return;
    proven_allocator_t alloc = proven_heap_allocator();
    size_t *tmp = (size_t *)rvfb_alloc(alloc, listing->count * sizeof(size_t));
    if (tmp) {
        fb_mergesort_idx(listing, key, descending, folders_first, order, tmp, 0, listing->count);
        rvfb_free(alloc, tmp);
        return;
    }
    /* Allocation-free insertion sort fallback if heap is unavailable. */
    for (size_t i = 1; i < listing->count; ++i) {
        size_t idx = order[i];
        size_t j = i;
        while (j > 0 && fb_cmp_entry(&listing->entries[order[j - 1]], &listing->entries[idx], key, descending, folders_first) > 0) {
            order[j] = order[j - 1];
            j--;
        }
        order[j] = idx;
    }
}

void rvfb_partition_order(const rvfb_listing_t *listing, bool folders_first, size_t *order) {
    if (!listing || !order) return;
    size_t k = 0;
    for (size_t i = 0; i < listing->count; ++i)
        if (listing->entries[i].is_dir == folders_first) order[k++] = i;
    for (size_t i = 0; i < listing->count; ++i)
        if (listing->entries[i].is_dir != folders_first) order[k++] = i;
}

size_t rvfb_size_text(char *buf, size_t cap, uint64_t bytes) {
    if (!buf || cap == 0) return 0;
    static const char *const U[] = { "B", "KB", "MB", "GB", "TB" };
    if (bytes < 1024u) {
        int n = rvfb_fmt(buf, cap, "{} B", PROVEN_ARG(bytes));
        return n > 0 && (size_t)n < cap ? (size_t)n : 0;
    }
    double v = (double)bytes;
    int u = 0;
    while (v >= 1024.0 && u < 4) { v /= 1024.0; u++; }
    int n = v < 10.0 ? rvfb_fmt(buf, cap, "{:.2} {}", PROVEN_ARG(v), PROVEN_ARG(U[u]))
          : v < 100.0 ? rvfb_fmt(buf, cap, "{:.1} {}", PROVEN_ARG(v), PROVEN_ARG(U[u]))
          : rvfb_fmt(buf, cap, "{:.0} {}", PROVEN_ARG(v), PROVEN_ARG(U[u]));
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

size_t rvfb_type_text(char *buf, size_t cap, proven_u8str_view_t name, bool is_dir) {
    if (!buf || cap == 0) return 0;
    if (is_dir) {
        int n = rvfb_fmt(buf, cap, "Folder");
        return n > 0 && (size_t)n < cap ? (size_t)n : 0;
    }
    proven_u8str_view_t ext = rvfb_path_ext(name);
    if (ext.size <= 1) {
        int n = rvfb_fmt(buf, cap, "File");
        return n > 0 && (size_t)n < cap ? (size_t)n : 0;
    }
    size_t k = ext.size - 1;
    if (k + 1 > cap) return 0;
    for (size_t i = 0; i < k; ++i) {
        proven_byte_t c = ext.ptr[1 + i];
        buf[i] = (char)(c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c);
    }
    buf[k] = '\0';
    return k;
}
