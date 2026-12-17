#include "rubraview/core.h"
#include "rubraview/settings.h"
#include "rubraview/settings_doc.h"
#include <string.h>
#include <math.h>
#include <stdio.h>

/*
 * D-13: there is no table of settings in this file any more. The settings
 * window's document (src/core/default_settings_doc.c) declares each one
 * where it places it — type, range, default — and this file reads that.
 * One list, so the window and the store cannot disagree about what exists.
 */
#define SCHEMA       (rubraview_settings_document()->defs)
#define SCHEMA_COUNT (rubraview_settings_document()->def_count)

const rubraview_setting_def_t *rubraview_settings_schema(size_t *out_count) {
    if (out_count) *out_count = SCHEMA_COUNT;
    return SCHEMA;
}

static bool same(proven_u8str_view_t a, proven_u8str_view_t b) {
    return a.size == b.size && (a.size == 0 || proven_sys_mem_cmp(a.ptr, b.ptr, a.size) == 0);
}

static int32_t index_of(proven_u8str_view_t section, proven_u8str_view_t key) {
    for (size_t i = 0; i < SCHEMA_COUNT; ++i) {
        if (same(SCHEMA[i].key, key) && same(SCHEMA[i].section, section)) return (int32_t)i;
    }
    return -1;
}

const rubraview_setting_def_t *rubraview_settings_find(proven_u8str_view_t section, proven_u8str_view_t key) {
    int32_t index = index_of(section, key);
    return index < 0 ? NULL : &SCHEMA[index];
}

size_t rubraview_settings_for_tab(rubraview_settings_tab_t tab,
                                  const rubraview_setting_def_t **out, size_t capacity) {
    size_t count = 0;
    for (size_t i = 0; i < SCHEMA_COUNT; ++i) {
        if (SCHEMA[i].tab != tab) continue;
        if (out && count < capacity) out[count] = &SCHEMA[i];
        count++;
    }
    return count;
}

proven_u8str_view_t rubraview_settings_tab_name(rubraview_settings_tab_t tab) {
    return rubraview_settings_page_title((size_t)tab);
}

/* ---- values ---- */

int32_t rubraview_setting_decimals(const rubraview_setting_def_t *def) {
    if (!def || def->type != RUBRAVIEW_SETTING_FLOAT) return 0;
    if (!(def->step > 0.0)) return 2;
    double scaled = def->step;
    for (int32_t d = 0; d <= 6; ++d) {
        if (fabs(scaled - round(scaled)) < 1e-9 * (scaled > 1.0 ? scaled : 1.0)) return d;
        scaled *= 10.0;
    }
    return 6;
}

/* RV-311: a float kept at its decimals (fixed point), so 0.1 + 0.2 is kept as 0.3 */
static double to_decimals(const rubraview_setting_def_t *def, double value) {
    if (def->type != RUBRAVIEW_SETTING_FLOAT) return value;
    double k = pow(10.0, (double)rubraview_setting_decimals(def));
    return round(value * k) / k;
}

static double clamp_to(const rubraview_setting_def_t *def, double value) {
    if (def->type == RUBRAVIEW_SETTING_PATH) return 0.0;
    if (value < def->min_value) value = def->min_value;
    if (value > def->max_value) value = def->max_value;
    if (def->step > 0.0) {
        double steps = (value - def->min_value) / def->step;
        value = def->min_value + floor(steps + 0.5) * def->step;
        if (value > def->max_value) value = def->max_value;
    }
    return to_decimals(def, value);
}

const char *rubraview_setting_number_text(const rubraview_setting_def_t *def, double value, char *out, size_t cap) {
    if (!out || cap == 0) return "";
    static const char *const FORMATS[7] = { "{:.0}", "{:.1}", "{:.2}", "{:.3}", "{:.4}", "{:.5}", "{:.6}" };
    int32_t d = rubraview_setting_decimals(def);
    if (rubraview_fmt(out, cap, FORMATS[d >= 0 && d <= 6 ? d : 2], PROVEN_ARG(value)) <= 0) out[0] = '\0';
    return out;
}

rubraview_settings_t rubraview_settings_defaults(void) {
    rubraview_settings_t settings = {0};
    settings.count = SCHEMA_COUNT;
    for (size_t i = 0; i < SCHEMA_COUNT; ++i) {
        settings.values[i] = SCHEMA[i].default_value;
        settings.texts[i] = SCHEMA[i].default_text;   /* RV-386: empty for most */
    }
    return settings;
}

/* Matches a stored word against a choice list; an unrecognised word
   keeps the default rather than becoming index 0, which would silently
   change the setting to something the file did not say. */
/* Words a choice was once stored under, read as the word it has now
   (owner, 2026-09-28: Sort by's orders named for what they do). */
static const struct { const char *section, *key, *old_word, *new_word; } CHOICE_RENAMES[] = {
    { "files", "sort_mode", "natural", "explorer" },
    { "files", "sort_mode", "lexical", "text" },
    { "files", "sort_mode", "date",    "modified" },
    /* RV-224 (D-279): the book is two pages with the first page alone; the load below turns that on */
    { "viewer", "layout", "book",      "dual" },
    { "viewer", "layout", "book-rtl",  "dual-rtl" },
    { "video",  "decoder", "windows",  "windows_ffmpeg" },
};

static bool choice_index_exact(const rubraview_setting_def_t *def, proven_u8str_view_t word, double *out);

static bool choice_index(const rubraview_setting_def_t *def, proven_u8str_view_t word, double *out) {
    if (choice_index_exact(def, word, out)) return true;
    for (size_t r = 0; r < sizeof(CHOICE_RENAMES) / sizeof(CHOICE_RENAMES[0]); ++r) {
        if (!proven_u8str_view_eq(def->section, proven_u8str_view_from_cstr(CHOICE_RENAMES[r].section)) ||
            !proven_u8str_view_eq(def->key, proven_u8str_view_from_cstr(CHOICE_RENAMES[r].key)) ||
            !proven_u8str_view_eq_ascii_ci(word, proven_u8str_view_from_cstr(CHOICE_RENAMES[r].old_word))) continue;
        proven_u8str_view_t now = { .ptr = (const proven_byte_t *)CHOICE_RENAMES[r].new_word, .size = proven_cstr_len(CHOICE_RENAMES[r].new_word) };
        return choice_index_exact(def, now, out);
    }
    return false;
}

static bool choice_index_exact(const rubraview_setting_def_t *def, proven_u8str_view_t word, double *out) {
    for (int32_t i = 0; i < def->choice_count && def->choices[i]; ++i) {
        if (proven_u8str_view_eq_ascii_ci(word, proven_u8str_view_from_cstr(def->choices[i]))) { *out = (double)i; return true; }
    }
    return false;
}

rubraview_settings_t rubraview_settings_load(proven_arena_t *arena, proven_u8str_view_t ini_text) {
    rubraview_settings_t settings = rubraview_settings_defaults();
    if (!arena || ini_text.size == 0) return settings;

    rubraview_ini_doc_t doc = rubraview_ini_parse(arena, ini_text);

    for (size_t i = 0; i < SCHEMA_COUNT; ++i) {
        const rubraview_setting_def_t *def = &SCHEMA[i];
        if (def->elsewhere) continue;   /* R433.3: another file's */
        proven_u8str_view_t section = def->section;
        const proven_u8str_view_t *raw = rubraview_ini_get(&doc, section, def->key);
        /* D-13 moved the General tab's keys under [general]; a file from
           before still has them above the first section. */
        if (!raw && proven_u8str_view_eq(section, PROVEN_LIT("general"))) {
            section = PROVEN_LIT("");
            raw = rubraview_ini_get(&doc, section, def->key);
        }
        if (!raw || raw->size == 0) continue;

        switch (def->type) {
            case RUBRAVIEW_SETTING_PATH:
                settings.texts[i] = *raw;
                break;
            case RUBRAVIEW_SETTING_CHOICE: {
                double index = def->default_value;
                if (choice_index(def, *raw, &index)) settings.values[i] = index;
                break;
            }
            case RUBRAVIEW_SETTING_BOOL:
                settings.values[i] = rubraview_ini_get_bool(&doc, section, def->key,
                                                            def->default_value > 0.5) ? 1.0 : 0.0;
                break;
            case RUBRAVIEW_SETTING_INT:
            case RUBRAVIEW_SETTING_FLOAT:
            default: {
                double value = rubraview_ini_get_float(&doc, section, def->key, def->default_value);
                /* A hand-edited file must not be able to ask for a 40 GB
                   cache: out of range is clamped, not obeyed. */
                settings.values[i] = clamp_to(def, value);
                break;
            }
        }
    }

    /* RV-224 (D-279): a file from before keeps its book — two pages, the first page alone — unless it says otherwise. */
    const proven_u8str_view_t *layout = rubraview_ini_get(&doc, PROVEN_LIT("viewer"), PROVEN_LIT("layout"));
    if (layout && !rubraview_ini_get(&doc, PROVEN_LIT("viewer"), PROVEN_LIT("first_page_alone")) &&
        (proven_u8str_view_eq_ascii_ci(*layout, PROVEN_LIT("book")) || proven_u8str_view_eq_ascii_ci(*layout, PROVEN_LIT("book-rtl")))) {
        rubraview_settings_set(&settings, PROVEN_LIT("viewer"), PROVEN_LIT("first_page_alone"), 1.0);
    }

    return settings;
}

proven_u8str_view_t rubraview_settings_save(proven_arena_t *arena, const rubraview_settings_t *settings,
                                proven_u8str_view_t existing_ini_text) {
    proven_u8str_view_t empty = PROVEN_LIT("");
    if (!arena || !settings) return empty;

    /* Start from what is already in the file so a key this version does
       not know about survives being opened by it. */
    rubraview_ini_doc_t doc = rubraview_ini_parse(arena, existing_ini_text);

    /* D-13: nothing may sit above the first section. What an older file
       kept there moves under [general] — where the General tab's keys
       live now — and when [general] already has the same key, the later
       one in the file wins, as it did when the file was read. */
    size_t kept = 0;
    for (size_t i = 0; i < doc.count; ++i) {
        rubraview_ini_entry_t e = doc.entries[i];
        if (e.section.size == 0) e.section = PROVEN_LIT("general");
        bool replaced = false;
        for (size_t k = 0; k < kept; ++k) {
            if (doc.entries[k].section.size == e.section.size &&
                proven_sys_mem_cmp(doc.entries[k].section.ptr, e.section.ptr, e.section.size) == 0 &&
                doc.entries[k].key.size == e.key.size &&
                proven_sys_mem_cmp(doc.entries[k].key.ptr, e.key.ptr, e.key.size) == 0) {
                doc.entries[k] = e;
                replaced = true;
                break;
            }
        }
        if (!replaced) doc.entries[kept++] = e;
    }
    doc.count = kept;

    for (size_t i = 0; i < SCHEMA_COUNT; ++i) {
        const rubraview_setting_def_t *def = &SCHEMA[i];
        if (def->elsewhere) continue;   /* R433.3: left as the file has it (taken out by the carry-over alone) */
        /* D-13: each value is written with its own type, so the file is
           in the INI and TOML subset — a folder is a string even when its
           name is a number, a choice is its quoted name. */
        switch (def->type) {
            case RUBRAVIEW_SETTING_PATH:
                if (settings->texts[i].size == 0) {
                    /* An unset folder is left out entirely — unless the file holds one, which is
                       emptied, or it would come back when the file is read (owner, 2026-10-16). */
                    if (rubraview_ini_get(&doc, def->section, def->key)) rubraview_ini_set_string(arena, &doc, def->section, def->key, settings->texts[i]);
                    continue;
                }
                rubraview_ini_set_string(arena, &doc, def->section, def->key, settings->texts[i]);
                break;
            case RUBRAVIEW_SETTING_CHOICE: {
                int32_t index = (int32_t)settings->values[i];
                if (index < 0 || index >= def->choice_count || !def->choices[index]) continue;
                rubraview_ini_set_string(arena, &doc, def->section, def->key,
                                         (proven_u8str_view_t){ .ptr = (const proven_byte_t *)def->choices[index], .size = proven_cstr_len(def->choices[index]) });
                break;
            }
            case RUBRAVIEW_SETTING_BOOL:
                rubraview_ini_set_bool(arena, &doc, def->section, def->key, settings->values[i] > 0.5);
                break;
            case RUBRAVIEW_SETTING_FLOAT:
                rubraview_ini_set_float(arena, &doc, def->section, def->key, settings->values[i]);
                break;
            case RUBRAVIEW_SETTING_INT:
            default:
                rubraview_ini_set_int(arena, &doc, def->section, def->key, (long long)settings->values[i]);
                break;
        }
    }

    return rubraview_ini_serialize(arena, &doc);
}

double rubraview_settings_get(const rubraview_settings_t *settings, proven_u8str_view_t section, proven_u8str_view_t key) {
    int32_t index = index_of(section, key);
    if (!settings || index < 0) return 0.0;
    return settings->values[index];
}

proven_u8str_view_t rubraview_settings_get_text(const rubraview_settings_t *settings, proven_u8str_view_t section, proven_u8str_view_t key) {
    proven_u8str_view_t empty = PROVEN_LIT("");
    int32_t index = index_of(section, key);
    if (!settings || index < 0) return empty;
    /* RV-386: emptied, a text with a default reads as its default (empty for most) */
    return settings->texts[index].size == 0 ? SCHEMA[index].default_text : settings->texts[index];
}

void rubraview_settings_set(rubraview_settings_t *settings, proven_u8str_view_t section, proven_u8str_view_t key, double value) {
    int32_t index = index_of(section, key);
    if (!settings || index < 0) return;
    double clamped = clamp_to(&SCHEMA[index], value);
    if (clamped == settings->values[index]) return;   /* not a change: nothing to redraw */
    settings->values[index] = clamped;
    settings->revision[index]++;
    settings->revision_total++;
}

void rubraview_settings_set_text(rubraview_settings_t *settings, proven_u8str_view_t section, proven_u8str_view_t key, proven_u8str_view_t text) {
    int32_t index = index_of(section, key);
    if (!settings || index < 0) return;
    const proven_u8str_view_t old = settings->texts[index];
    if (old.size == text.size && (text.size == 0 || proven_sys_mem_cmp(old.ptr, text.ptr, text.size) == 0)) return;
    settings->texts[index] = text;
    settings->revision[index]++;
    settings->revision_total++;
}

void rubraview_settings_reset(rubraview_settings_t *settings) {
    if (!settings) return;
    /* Reset is a change like any other: whatever is watching the counters
       must see it, so they move on rather than start again from zero. */
    uint32_t total = settings->revision_total;
    rubraview_settings_t fresh = rubraview_settings_defaults();
    for (size_t i = 0; i < SCHEMA_COUNT; ++i) {
        bool same_value = fresh.values[i] == settings->values[i];
        bool same_text = fresh.texts[i].size == settings->texts[i].size;
        fresh.revision[i] = settings->revision[i] + ((same_value && same_text) ? 0u : 1u);
    }
    fresh.revision_total = total + 1u;
    *settings = fresh;
}

rubraview_settings_t rubraview_settings_merge_changed(proven_arena_t *arena, const rubraview_settings_t *mine,
                                                      const rubraview_settings_t *baseline, proven_u8str_view_t existing_ini_text) {
    if (!mine) return rubraview_settings_defaults();
    if (!arena || !baseline || existing_ini_text.size == 0) return *mine;
    rubraview_settings_t merged = rubraview_settings_load(arena, existing_ini_text);
    for (size_t i = 0; i < SCHEMA_COUNT; ++i) {
        if (SCHEMA[i].elsewhere) { merged.values[i] = mine->values[i]; merged.texts[i] = mine->texts[i]; continue; }   /* R433.3: not the file's */
        if (mine->values[i] != baseline->values[i]) merged.values[i] = mine->values[i];
        if (!same(mine->texts[i], baseline->texts[i])) merged.texts[i] = mine->texts[i];
    }
    return merged;
}

bool rubraview_settings_differs(const rubraview_settings_t *a, const rubraview_settings_t *b) {
    if (!a || !b) return false;
    for (size_t i = 0; i < SCHEMA_COUNT; ++i) {
        if (SCHEMA[i].elsewhere) continue;   /* R433.3: nothing of settings.ini's to write */
        if (a->values[i] != b->values[i]) return true;
        if (!same(a->texts[i], b->texts[i])) return true;
    }
    return false;
}

/* ---- §3.22.2 tab 8: conflicts ---- */

size_t rubraview_keymap_conflicts(const rubraview_keymap_t *keymap,
                                  rubraview_key_conflict_t *out, size_t capacity) {
    if (!keymap) return 0;

    size_t found = 0;
    for (size_t i = 0; i < keymap->count; ++i) {
        const rubraview_key_binding_t *first = &keymap->bindings[i];

        for (size_t j = i + 1; j < keymap->count; ++j) {
            const rubraview_key_binding_t *second = &keymap->bindings[j];

            /* Two contexts claiming the same chord is a conflict only
               where one of them can never be reached (D-14): `Space`
               meaning one thing while a GIF plays and another everywhere
               else is by design (§3.20.1), `navigation` and `view` both
               claiming it is not. */
            /* R431.3: a key that starts another's is one of the two never reached too (G and G C C) */
            for (size_t a = 0; a < first->combo_count; ++a) {
                for (size_t b = 0; b < second->combo_count; ++b) {
                    if (!rubraview_keymap_keys_clash(first->context, first->combos[a], second->context, second->combos[b])) continue;

                    if (out && found < capacity) {
                        out[found] = (rubraview_key_conflict_t){
                            .context = first->context,
                            .chord = first->combos[a].key_name,
                            .action_a = first->action,
                            .action_b = second->action,
                        };
                    }
                    found++;
                }
            }
        }
    }
    return found;
}

static void reset_where(rubraview_settings_t *settings, int32_t tab, const rubraview_setting_def_t *only) {
    if (!settings) return;
    size_t count = 0;
    const rubraview_setting_def_t *schema = rubraview_settings_schema(&count);
    rubraview_settings_t fresh = rubraview_settings_defaults();
    for (size_t i = 0; i < count && i < RUBRAVIEW_SETTINGS_MAX; ++i) {
        const rubraview_setting_def_t *d = &schema[i];
        bool mine = only ? (d == only || (only->pair != 0 && d == &schema[only->pair])) : (int32_t)d->tab == tab;
        if (!mine) continue;
        if (d->type == RUBRAVIEW_SETTING_PATH) rubraview_settings_set_text(settings, d->section, d->key, fresh.texts[i]);
        else rubraview_settings_set(settings, d->section, d->key, fresh.values[i]);
    }
}

void rubraview_settings_reset_page(rubraview_settings_t *settings, rubraview_settings_tab_t tab) {
    reset_where(settings, (int32_t)tab, NULL);
}

void rubraview_settings_reset_one(rubraview_settings_t *settings, proven_u8str_view_t section, proven_u8str_view_t key) {
    const rubraview_setting_def_t *d = rubraview_settings_find(section, key);
    if (d) reset_where(settings, -1, d);
}

rubraview_number_typed_t rubraview_setting_number_typed(const rubraview_setting_def_t *def, proven_u8str_view_t text, double *out) {
    if (!def || !out || (def->type != RUBRAVIEW_SETTING_INT && def->type != RUBRAVIEW_SETTING_FLOAT) || !text.ptr) return RUBRAVIEW_NUMBER_NOT;
    size_t a = 0, b = text.size;
    while (a < b && (text.ptr[a] == ' ' || text.ptr[a] == '\t')) a++;
    while (b > a && (text.ptr[b - 1] == ' ' || text.ptr[b - 1] == '\t')) b--;
    if (def->unit.size > 0 && b - a > def->unit.size && proven_sys_mem_cmp(text.ptr + b - def->unit.size, def->unit.ptr, def->unit.size) == 0) {
        b -= def->unit.size;   /* "130 %", "36px" for its own unit */
        while (b > a && (text.ptr[b - 1] == ' ' || text.ptr[b - 1] == '\t')) b--;
    }
    char buf[48];
    if (b <= a || b - a >= sizeof buf) return RUBRAVIEW_NUMBER_NOT;
    for (size_t i = a; i < b; ++i) buf[i - a] = text.ptr[i] == ',' ? '.' : (char)text.ptr[i];
    buf[b - a] = '\0';
    char *end = NULL;
    double v = proven_strtod(buf, &end);
    if (!end || end == buf || *end != '\0' || !isfinite(v)) return RUBRAVIEW_NUMBER_NOT;
    if (def->type == RUBRAVIEW_SETTING_INT) v = round(v);
    rubraview_number_typed_t said = RUBRAVIEW_NUMBER_OK;
    if (v < def->min_value) { v = def->min_value; said = RUBRAVIEW_NUMBER_CLAMPED; }
    if (v > def->max_value) { v = def->max_value; said = RUBRAVIEW_NUMBER_CLAMPED; }
    *out = v;
    return said;
}

uint64_t rubraview_settings_print(const rubraview_settings_t *settings, const char *keys) {
    uint64_t h = 1469598103934665603ull;
    if (!settings || !keys) return h;
    size_t count = 0;
    const rubraview_setting_def_t *schema = rubraview_settings_schema(&count);
    for (const char *p = keys; *p;) {
        while (*p == ' ') p++;
        const char *dot = NULL, *end = p;
        while (*end && *end != ' ') { if (*end == '.' && !dot) dot = end; end++; }
        if (dot && end > dot + 1) {
            proven_u8str_view_t section = { (const proven_byte_t *)p, (size_t)(dot - p) }, key = { (const proven_byte_t *)dot + 1, (size_t)(end - dot - 1) };
            const rubraview_setting_def_t *def = rubraview_settings_find(section, key);
            if (def) {
                size_t i = (size_t)(def - schema);
                uint64_t bits = 0;
                proven_sys_mem_copy(&bits, &settings->values[i], sizeof bits);
                for (int k = 0; k < 8; ++k) h = (h ^ ((bits >> (8 * k)) & 0xFFu)) * 1099511628211ull;
                proven_u8str_view_t t = settings->texts[i];
                for (size_t k = 0; k < t.size; ++k) h = (h ^ t.ptr[k]) * 1099511628211ull;
                h = (h ^ 0xFFu) * 1099511628211ull;   /* where one ends */
            }
        }
        p = end;
    }
    return h;
}
