#include "rubraview/core.h"
#include "rubraview/favorites.h"
#include "rubraview/ini.h"
#include "rubraview/path.h"
#include <stdio.h>
#include <string.h>

rubraview_favorites_t rubraview_favorites_parse(proven_arena_t *arena, proven_u8str_view_t text) {
    rubraview_favorites_t favorites = {0};
    if (!arena || text.size == 0) return favorites;
    rubraview_ini_doc_t doc = rubraview_ini_parse(arena, text);
    proven_u8str_view_t sections[RUBRAVIEW_FAVORITES_MAX];
    for (size_t i = 0; i < doc.count && favorites.count < RUBRAVIEW_FAVORITES_MAX; ++i) {
        const rubraview_ini_entry_t *e = &doc.entries[i];
        if (!proven_u8str_view_starts_with(e->section, PROVEN_LIT("favorite-")) || !proven_u8str_view_eq(e->key, PROVEN_LIT("path"))) continue;
        if (e->value.size == 0 || rubraview_favorites_contains(&favorites, e->value)) continue;
        sections[favorites.count] = e->section;
        favorites.names[favorites.count] = PROVEN_LIT("");
        favorites.kinds[favorites.count] = RUBRAVIEW_FAVORITE_KIND_UNKNOWN;
        favorites.paths[favorites.count++] = e->value;
    }
    /* A name and a kind (R402.2) belong to the path in their own section, wherever they stand in it. */
    for (size_t i = 0; i < doc.count; ++i) {
        const rubraview_ini_entry_t *e = &doc.entries[i];
        int which = proven_u8str_view_eq(e->key, PROVEN_LIT("name")) ? 1 : proven_u8str_view_eq(e->key, PROVEN_LIT("kind")) ? 2 : 0;
        if (!which) continue;
        for (size_t f = 0; f < favorites.count; ++f) {
            if (!proven_u8str_view_eq(sections[f], e->section)) continue;
            if (which == 1) favorites.names[f] = e->value;
            else favorites.kinds[f] = proven_u8str_view_eq(e->value, PROVEN_LIT("folder")) ? RUBRAVIEW_FAVORITE_KIND_FOLDER
                                    : proven_u8str_view_eq(e->value, PROVEN_LIT("file")) ? RUBRAVIEW_FAVORITE_KIND_FILE
                                    : RUBRAVIEW_FAVORITE_KIND_UNKNOWN;
        }
    }
    return favorites;
}

proven_u8str_view_t rubraview_favorites_serialize(proven_arena_t *arena, const rubraview_favorites_t *favorites) {
    if (!arena || !favorites) return PROVEN_LIT("");
    /* Through the configuration writer, so the file is in the subset by construction. */
    rubraview_ini_doc_t doc = {0};
    for (size_t i = 0; i < favorites->count; ++i) {
        char name[32];
        int n = rubraview_fmt_cut(name, sizeof(name), "favorite-{}", PROVEN_ARG((size_t)(i + 1)));
        if (n <= 0) continue;
        proven_result_mem_mut_t res = proven_arena_alloc(arena, (size_t)n + 1);
        if (!proven_is_ok(res.err)) break;
        proven_sys_mem_copy(res.value.ptr, name, (size_t)n + 1);
        proven_u8str_view_t section = { .ptr = (const proven_byte_t *)(const char*)res.value.ptr, .size = (size_t)n };
        rubraview_ini_set_string(arena, &doc, section, PROVEN_LIT("path"), favorites->paths[i]);
        if (favorites->names[i].size > 0) rubraview_ini_set_string(arena, &doc, section, PROVEN_LIT("name"), favorites->names[i]);
        if (favorites->kinds[i] == RUBRAVIEW_FAVORITE_KIND_FOLDER || favorites->kinds[i] == RUBRAVIEW_FAVORITE_KIND_FILE)
            rubraview_ini_set_string(arena, &doc, section, PROVEN_LIT("kind"),
                                     favorites->kinds[i] == RUBRAVIEW_FAVORITE_KIND_FOLDER ? PROVEN_LIT("folder") : PROVEN_LIT("file"));
    }
    return rubraview_ini_serialize(arena, &doc);
}

bool rubraview_favorites_contains(const rubraview_favorites_t *favorites, proven_u8str_view_t path) {
    if (!favorites || path.size == 0) return false;
    for (size_t i = 0; i < favorites->count; ++i) {
        if (rubraview_path_same(favorites->paths[i], path)) return true;
    }
    return false;
}

bool rubraview_favorites_toggle(proven_arena_t *arena, rubraview_favorites_t *favorites, proven_u8str_view_t path) {
    (void)arena;
    if (!favorites || path.size == 0 || proven_u8str_view_starts_with(path, PROVEN_LIT("::"))) return false;
    for (size_t i = 0; i < favorites->count; ++i) {
        if (!rubraview_path_same(favorites->paths[i], path)) continue;
        proven_sys_mem_move(&favorites->paths[i], &favorites->paths[i + 1], (favorites->count - i - 1) * sizeof(favorites->paths[0]));
        proven_sys_mem_move(&favorites->names[i], &favorites->names[i + 1], (favorites->count - i - 1) * sizeof(favorites->names[0]));
        proven_sys_mem_move(&favorites->kinds[i], &favorites->kinds[i + 1], (favorites->count - i - 1) * sizeof(favorites->kinds[0]));
        favorites->count--;
        return false;
    }
    if (favorites->count >= RUBRAVIEW_FAVORITES_MAX) return false;
    favorites->names[favorites->count] = PROVEN_LIT("");
    favorites->kinds[favorites->count] = RUBRAVIEW_FAVORITE_KIND_UNKNOWN;
    favorites->paths[favorites->count++] = path;
    return true;
}

proven_u8str_view_t rubraview_favorites_label(proven_u8str_view_t path) {
    size_t len = path.size;
    while (len > 1 && rubraview_path_is_sep(path.ptr[len - 1])) --len;
    proven_u8str_view_t trimmed = { .ptr = path.ptr, .size = len };
    proven_u8str_view_t name = rubraview_path_basename(trimmed);
    return name.size > 0 ? name : trimmed;
}

bool rubraview_favorites_named_folder(proven_u8str_view_t path) {
    proven_u8str_view_t last = rubraview_favorites_label(path);
    if (last.size == 0 || rubraview_path_is_sep((char)last.ptr[last.size - 1]) || last.ptr[last.size - 1] == ':') return true;
    for (size_t i = last.size; i-- > 1;) {
        if (last.ptr[i] == '.') return i + 1 == last.size;   /* "a." is no extension */
        if (rubraview_path_is_sep((char)last.ptr[i])) break;
    }
    return true;
}

proven_u8str_view_t rubraview_favorites_title(const rubraview_favorites_t *favorites, size_t index) {
    if (!favorites || index >= favorites->count) return PROVEN_LIT("");
    return favorites->names[index].size > 0 ? favorites->names[index] : rubraview_favorites_label(favorites->paths[index]);
}

bool rubraview_favorites_rename(rubraview_favorites_t *favorites, size_t index, proven_u8str_view_t name) {
    if (!favorites || index >= favorites->count) return false;
    while (name.size > 0 && (name.ptr[0] == ' ' || name.ptr[0] == '\t')) { name.ptr++; name.size--; }
    while (name.size > 0 && (name.ptr[name.size - 1] == ' ' || name.ptr[name.size - 1] == '\t')) name.size--;
    /* The folder's own name, typed back, is no name of the reader's. */
    if (proven_u8str_view_eq(name, rubraview_favorites_label(favorites->paths[index]))) name.size = 0;
    favorites->names[index] = name;
    return true;
}

bool rubraview_favorites_remove(rubraview_favorites_t *favorites, size_t index) {
    if (!favorites || index >= favorites->count) return false;
    size_t tail = favorites->count - index - 1;
    if (tail > 0) {
        proven_sys_mem_move(&favorites->paths[index], &favorites->paths[index + 1], tail * sizeof(favorites->paths[0]));
        proven_sys_mem_move(&favorites->names[index], &favorites->names[index + 1], tail * sizeof(favorites->names[0]));
        proven_sys_mem_move(&favorites->kinds[index], &favorites->kinds[index + 1], tail * sizeof(favorites->kinds[0]));
    }
    favorites->count--;
    return true;
}

bool rubraview_favorites_edit(rubraview_favorites_t *favorites, size_t index,
                              proven_u8str_view_t name, proven_u8str_view_t path) {
    if (!favorites || index >= favorites->count) return false;
    while (path.size > 0 && (path.ptr[0] == ' ' || path.ptr[0] == '\t')) { path.ptr++; path.size--; }
    while (path.size > 0 && (path.ptr[path.size - 1] == ' ' || path.ptr[path.size - 1] == '\t')) path.size--;
    if (path.size == 0 || proven_u8str_view_starts_with(path, PROVEN_LIT("::"))) return false;
    for (size_t i = 0; i < favorites->count; ++i) {
        if (i != index && rubraview_path_same(favorites->paths[i], path)) return false;
    }
    if (!rubraview_path_same(favorites->paths[index], path)) {
        favorites->kinds[index] = RUBRAVIEW_FAVORITE_KIND_UNKNOWN;
    }
    favorites->paths[index] = path;
    return rubraview_favorites_rename(favorites, index, name);
}

bool rubraview_favorites_move(rubraview_favorites_t *favorites, size_t from, size_t to) {
    if (!favorites || from >= favorites->count || to >= favorites->count) return false;
    proven_u8str_view_t path = favorites->paths[from], name = favorites->names[from];
    uint8_t kind = favorites->kinds[from];
    if (from < to) {
        proven_sys_mem_move(&favorites->paths[from], &favorites->paths[from + 1], (to - from) * sizeof(path));
        proven_sys_mem_move(&favorites->names[from], &favorites->names[from + 1], (to - from) * sizeof(name));
        proven_sys_mem_move(&favorites->kinds[from], &favorites->kinds[from + 1], (to - from) * sizeof(kind));
    } else if (from > to) {
        proven_sys_mem_move(&favorites->paths[to + 1], &favorites->paths[to], (from - to) * sizeof(path));
        proven_sys_mem_move(&favorites->names[to + 1], &favorites->names[to], (from - to) * sizeof(name));
        proven_sys_mem_move(&favorites->kinds[to + 1], &favorites->kinds[to], (from - to) * sizeof(kind));
    }
    favorites->paths[to] = path;
    favorites->names[to] = name;
    favorites->kinds[to] = kind;
    return true;
}

bool rubraview_favorites_group(rubraview_favorites_t *favorites, const bool *is_folder) {
    if (!favorites || !is_folder) return false;
    proven_u8str_view_t paths[RUBRAVIEW_FAVORITES_MAX], names[RUBRAVIEW_FAVORITES_MAX];
    uint8_t kinds[RUBRAVIEW_FAVORITES_MAX];
    size_t n = favorites->count < RUBRAVIEW_FAVORITES_MAX ? favorites->count : RUBRAVIEW_FAVORITES_MAX, k = 0;
    bool changed = false;
    for (int pass = 0; pass < 2; ++pass)
        for (size_t i = 0; i < n; ++i) {
            if (is_folder[i] != (pass == 0)) continue;
            changed |= k != i;
            paths[k] = favorites->paths[i];
            kinds[k] = favorites->kinds[i];
            names[k++] = favorites->names[i];
        }
    for (size_t i = 0; i < n; ++i) {
        favorites->paths[i] = paths[i]; favorites->names[i] = names[i]; favorites->kinds[i] = kinds[i];
    }
    return changed;
}

size_t rubraview_favorites_find(const rubraview_favorites_t *favorites, proven_u8str_view_t path) {
    if (!favorites) return 0;
    for (size_t i = 0; i < favorites->count; ++i)
        if (path.size > 0 && rubraview_path_same(favorites->paths[i], path)) return i;
    return favorites->count;
}

bool rubraview_favorites_set_kind(rubraview_favorites_t *favorites, proven_u8str_view_t path, int kind) {
    size_t i = rubraview_favorites_find(favorites, path);
    if (!favorites || i >= favorites->count) return false;
    if ((kind != RUBRAVIEW_FAVORITE_KIND_FOLDER && kind != RUBRAVIEW_FAVORITE_KIND_FILE) || favorites->kinds[i] == kind) return false;
    favorites->kinds[i] = (uint8_t)kind;
    return true;
}

rubraview_favorites_result_t rubraview_favorites_apply(rubraview_favorites_t *favorites, const rubraview_favorites_change_t *change) {
    if (!favorites || !change) return RUBRAVIEW_FAVORITES_REFUSED;
    if (change->what == RUBRAVIEW_FAVORITES_KINDS) {
        bool any = false;
        for (size_t i = 0; change->known && i < change->known->count; ++i) {
            size_t at = rubraview_favorites_find(favorites, change->known->paths[i]);
            if (at < favorites->count && favorites->kinds[at] == RUBRAVIEW_FAVORITE_KIND_UNKNOWN)
                any |= rubraview_favorites_set_kind(favorites, change->known->paths[i], change->known->kinds[i]);
        }
        return any ? RUBRAVIEW_FAVORITES_CHANGED : RUBRAVIEW_FAVORITES_SAME;
    }
    size_t at = rubraview_favorites_find(favorites, change->path);
    if (at >= favorites->count) return RUBRAVIEW_FAVORITES_GONE;
    switch (change->what) {
        case RUBRAVIEW_FAVORITES_REMOVE:
            return rubraview_favorites_remove(favorites, at) ? RUBRAVIEW_FAVORITES_CHANGED : RUBRAVIEW_FAVORITES_GONE;
        case RUBRAVIEW_FAVORITES_MOVE: {
            size_t to = rubraview_favorites_find(favorites, change->to);
            if (to >= favorites->count) to = favorites->count - 1;
            if (to == at) return RUBRAVIEW_FAVORITES_SAME;
            return rubraview_favorites_move(favorites, at, to) ? RUBRAVIEW_FAVORITES_CHANGED : RUBRAVIEW_FAVORITES_REFUSED;
        }
        case RUBRAVIEW_FAVORITES_RENAME:
            return rubraview_favorites_rename(favorites, at, change->name) ? RUBRAVIEW_FAVORITES_CHANGED : RUBRAVIEW_FAVORITES_REFUSED;
        case RUBRAVIEW_FAVORITES_EDIT:
            return rubraview_favorites_edit(favorites, at, change->name, change->to) ? RUBRAVIEW_FAVORITES_CHANGED : RUBRAVIEW_FAVORITES_REFUSED;
        case RUBRAVIEW_FAVORITES_KIND:
            return rubraview_favorites_set_kind(favorites, change->path, change->kind) ? RUBRAVIEW_FAVORITES_CHANGED : RUBRAVIEW_FAVORITES_SAME;
        default:
            return RUBRAVIEW_FAVORITES_REFUSED;
    }
}
