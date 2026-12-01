#include "rubraview/xthumb.h"
#include "rubraview/core.h"
#include "rubraview/batchrun.h"
#include "rubraview/effects.h"
#include "rubraview/plugin.h"
#include "rubraview/ffilter.h"
#include "rubraview/filemanage.h"
#include "rubraview/number.h"
#include "rubraview/path.h"
#include <limits.h>
#include <string.h>
#include <stdlib.h>

/* ---- small parsing helpers ---- */

static proven_u8str_view_t cstr(const char *s) {
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)s, .size = s ? proven_cstr_len(s) : 0 };
}

static bool starts_with(proven_u8str_view_t s, const char *prefix, proven_u8str_view_t *out_rest) {
    size_t n = proven_cstr_len(prefix);
    if (s.size < n || proven_sys_mem_cmp(s.ptr, prefix, n) != 0) return false;
    if (out_rest) *out_rest = (proven_u8str_view_t){ .ptr = s.ptr + n, .size = s.size - n };
    return true;
}

/* Parses a decimal integer. Refuses anything with a stray character in
   it — "--quality=90abc" is a typo, not the number 90. */
static bool parse_int(proven_u8str_view_t s, long *out) {
    int64_t value = 0;
    if (!rubraview_parse_i64(s, &value) || value < LONG_MIN || value > LONG_MAX) return false;
    *out = (long)value;
    return true;
}

static bool parse_double(proven_u8str_view_t s, double *out) {
    return rubraview_parse_double(s, out);
}

static bool parse_filter(proven_u8str_view_t s, rubraview_resample_filter_t *out) {
    if (proven_u8str_view_eq(s, PROVEN_LIT("lanczos3")) || proven_u8str_view_eq(s, PROVEN_LIT("lanczos"))) { *out = RUBRAVIEW_FILTER_LANCZOS3; return true; }
    if (proven_u8str_view_eq(s, PROVEN_LIT("bicubic"))) { *out = RUBRAVIEW_FILTER_BICUBIC; return true; }
    if (proven_u8str_view_eq(s, PROVEN_LIT("bilinear"))) { *out = RUBRAVIEW_FILTER_BILINEAR; return true; }
    if (proven_u8str_view_eq(s, PROVEN_LIT("nearest"))) { *out = RUBRAVIEW_FILTER_NEAREST; return true; }
    return false;
}

/* ---- action list ---- */

/* Actions of the same kind are merged rather than appended, so
   `--exposure=1 --contrast=20` is one colour stage and not two passes
   over the pixels. */
static rubraview_batch_action_t *action_for(rubraview_cli_result_t *result,
                                            rubraview_batch_action_kind_t kind) {
    for (size_t i = 0; i < result->job.action_count; ++i) {
        if (result->actions[i].kind == kind) return &result->actions[i];
    }
    if (result->job.action_count >= RUBRAVIEW_BATCH_MAX_ACTIONS) return NULL;

    rubraview_batch_action_t *action = &result->actions[result->job.action_count++];
    *action = (rubraview_batch_action_t){ .kind = kind };
    if (kind == RUBRAVIEW_BATCH_RESIZE) {
        action->params.resize.filter = RUBRAVIEW_FILTER_LANCZOS3;
    }
    return action;
}

/* ---- --resize= ---- */

static bool parse_resize(proven_u8str_view_t value, rubraview_batch_resize_params_t *out) {
    /* "50%" */
    if (value.size > 1 && value.ptr[value.size - 1] == '%') {
        double percent = 0.0;
        if (!parse_double((proven_u8str_view_t){ .ptr = value.ptr, .size = value.size - 1 }, &percent)) return false;
        if (percent <= 0.0) return false;
        out->mode = RUBRAVIEW_RESIZE_PERCENT;
        out->value_a = percent;
        return true;
    }

    /* RV-129: "l1920" the long side, "s1080" the short one, "2mp" (or "2.5mp") megapixels */
    if (value.size > 2 && (value.ptr[value.size - 1] == 'p' || value.ptr[value.size - 1] == 'P') &&
        (value.ptr[value.size - 2] == 'm' || value.ptr[value.size - 2] == 'M')) {
        double mp = 0.0;
        if (!parse_double((proven_u8str_view_t){ .ptr = value.ptr, .size = value.size - 2 }, &mp) || mp <= 0.0 || mp > 4000.0) return false;
        out->mode = RUBRAVIEW_RESIZE_MEGAPIXELS;
        out->value_a = mp;
        return true;
    }
    if (value.size > 1 && (value.ptr[0] == 'l' || value.ptr[0] == 's')) {
        long n = 0;
        if (!parse_int((proven_u8str_view_t){ .ptr = value.ptr + 1, .size = value.size - 1 }, &n) || n <= 0 || n > 65535) return false;
        out->mode = value.ptr[0] == 'l' ? RUBRAVIEW_RESIZE_LONG_SIDE : RUBRAVIEW_RESIZE_SHORT_SIDE;
        out->value_a = (double)n;
        return true;
    }

    /* "w1920" / "h1080" */
    if (value.size > 1 && (value.ptr[0] == 'w' || value.ptr[0] == 'h')) {
        long n = 0;
        if (!parse_int((proven_u8str_view_t){ .ptr = value.ptr + 1, .size = value.size - 1 }, &n) || n <= 0) return false;
        out->mode = value.ptr[0] == 'w' ? RUBRAVIEW_RESIZE_FIXED_WIDTH : RUBRAVIEW_RESIZE_FIXED_HEIGHT;
        out->value_a = (double)n;
        return true;
    }

    /* "1920x1080" */
    for (size_t i = 0; i < value.size; ++i) {
        if (value.ptr[i] != 'x' && value.ptr[i] != 'X') continue;
        long w = 0, h = 0;
        if (!parse_int((proven_u8str_view_t){ .ptr = value.ptr, .size = i }, &w)) return false;
        if (!parse_int((proven_u8str_view_t){ .ptr = value.ptr + i + 1, .size = value.size - i - 1 }, &h)) return false;
        if (w <= 0 || h <= 0) return false;
        out->mode = RUBRAVIEW_RESIZE_BOUNDING_BOX;
        out->value_a = (double)w;
        out->value_b = (double)h;
        return true;
    }
    return false;
}

/* ---- RV-129: the extra steps ---- */

/* "RRGGBB" (a # in front allowed) */
static bool parse_rgb(proven_u8str_view_t v, uint32_t *out) {
    if (v.size > 0 && v.ptr[0] == '#') { v.ptr++; v.size--; }
    if (v.size != 6) return false;
    uint32_t c = 0;
    for (size_t i = 0; i < 6; ++i) {
        char ch = v.ptr[i];
        int d = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
        if (d < 0) return false;
        c = c << 4 | (uint32_t)d;
    }
    *out = c;
    return true;
}

/* The comma-separated pieces of `v`, at most `cap`; how many there were. */
static size_t split_commas(proven_u8str_view_t v, proven_u8str_view_t *parts, size_t cap) {
    size_t n = 0, start = 0;
    for (size_t i = 0; i <= v.size; ++i) {
        if (i < v.size && v.ptr[i] != ',') continue;
        if (n < cap) parts[n] = (proven_u8str_view_t){ .ptr = v.ptr + start, .size = i - start };
        ++n;
        start = i + 1;
    }
    return n;
}

static bool parse_extra(proven_u8str_view_t arg, proven_u8str_view_t value, rubraview_batch_extra_params_t *x) {
    proven_u8str_view_t p[4];
    long a = 0, b = 0, c = 0, d = 0;
    if (proven_u8str_view_eq(arg, PROVEN_LIT("--autocrop"))) { x->autocrop = true; return true; }
    if (proven_u8str_view_eq(arg, PROVEN_LIT("--auto-colour"))) { x->auto_colour = true; return true; }
    if (proven_u8str_view_eq(arg, PROVEN_LIT("--negative"))) { x->negative = true; return true; }
    if (starts_with(arg, "--crop=", &value)) {   /* X,Y,W,H */
        if (split_commas(value, p, 4) != 4 || !parse_int(p[0], &a) || !parse_int(p[1], &b) || !parse_int(p[2], &c) || !parse_int(p[3], &d) ||
            a < 0 || b < 0 || c < 1 || d < 1 || c > 65535 || d > 65535) return false;
        x->crop = true; x->crop_x = (int32_t)a; x->crop_y = (int32_t)b; x->crop_w = (int32_t)c; x->crop_h = (int32_t)d;
        return true;
    }
    if (starts_with(arg, "--effect=", &value)) {   /* NAME or NAME:AMOUNT, the name as the edit window says it, lower case */
        size_t k = 0;
        while (k < value.size && value.ptr[k] != ':') ++k;
        proven_u8str_view_t name = { .ptr = value.ptr, .size = k };
        for (int e = 1; e < RUBRAVIEW_EFFECT_COUNT; ++e) {
            const char *n = rubraview_effect_key((rubraview_effect_t)e);
            if (!proven_u8str_view_eq(name, proven_u8str_view_from_cstr(n))) continue;
            double lo = 0, hi = 0, start = 0;
            rubraview_effect_range((rubraview_effect_t)e, &lo, &hi, &start);
            double amount = start;
            if (k < value.size && (!parse_double((proven_u8str_view_t){ .ptr = value.ptr + k + 1, .size = value.size - k - 1 }, &amount) || amount < lo || amount > hi)) return false;
            x->effect = e;
            x->effect_amount = amount;
            return true;
        }
        return false;
    }
    if (starts_with(arg, "--plugin=", &value))   /* RFC-0007: NAME or NAME:V1,V2,... */
        return rubraview_plugin_arg_parse(value, x->plugin, sizeof(x->plugin), x->plugin_params, &x->plugin_param_count);
    if (starts_with(arg, "--gmic=", &value)) {   /* RFC-0009 C: "COMMAND ARGS ...", a step's length at most */
        if (proven_u8str_view_trim(value).size == 0 || value.size >= 1024) return false;
        x->gmic = value;
        return true;
    }
    if (starts_with(arg, "--ffmpeg-filter=", &value)) {   /* RFC-0009 D: a graph, a step's length at most, no refused filter */
        if (proven_u8str_view_trim(value).size == 0 || value.size >= 1024 || rubraview_ffilter_refused(value)) return false;
        x->ffmpeg_filter = value;
        return true;
    }
    if (starts_with(arg, "--gmic-exe=", &value)) {
        if (value.size == 0) return false;
        x->gmic_exe = value;
        return true;
    }
    if (starts_with(arg, "--plugin-folder=", &value)) {
        if (value.size == 0) return false;
        x->plugin_folder = value;
        return true;
    }
    if (starts_with(arg, "--border=", &value)) {   /* PX or PX,RRGGBB (white) */
        size_t n = split_commas(value, p, 2);
        x->border_rgb = 0xFFFFFF;
        if (n < 1 || n > 2 || !parse_int(p[0], &a) || a < 1 || a > 10000 || (n == 2 && !parse_rgb(p[1], &x->border_rgb))) return false;
        x->border_px = (int32_t)a;
        return true;
    }
    if (starts_with(arg, "--canvas=", &value)) {   /* WxH or WxH,RRGGBB (black) */
        size_t n = split_commas(value, p, 2);
        x->canvas_rgb = 0;
        size_t k = 0;
        while (k < p[0].size && p[0].ptr[k] != 'x' && p[0].ptr[k] != 'X') ++k;
        if (n < 1 || n > 2 || k == p[0].size || !parse_int((proven_u8str_view_t){ p[0].ptr, k }, &a) || !parse_int((proven_u8str_view_t){ p[0].ptr + k + 1, p[0].size - k - 1 }, &b) ||
            a < 1 || b < 1 || a > 65535 || b > 65535 || (n == 2 && !parse_rgb(p[1], &x->canvas_rgb))) return false;
        x->canvas_w = (int32_t)a; x->canvas_h = (int32_t)b;
        return true;
    }
    if (starts_with(arg, "--text-font=", &value)) {   /* RV-134 */
        if (value.size == 0 || value.size > 64) return false;
        x->text_font = value;
        return true;
    }
    if (starts_with(arg, "--text=", &value)) {   /* TEXT, TEXT,CORNER, TEXT,CORNER,SIZE or TEXT,CORNER,SIZE,RRGGBB: the last pieces read, the text's own commas kept */
        static const char *const CORNERS[] = { "br", "bl", "tr", "tl", "c" };
        proven_u8str_view_t words = value;
        x->text_corner = RUBRAVIEW_CORNER_BOTTOM_RIGHT;
        x->text_size = 4;
        x->text_rgb = 0xFFFFFF;
        bool got_corner = false, got_size = false, got_rgb = false;
        for (int piece = 0; piece < 3; ++piece) {
            size_t k = words.size;
            while (k > 0 && words.ptr[k - 1] != ',') --k;
            if (k == 0) break;
            proven_u8str_view_t tail = { .ptr = words.ptr + k, .size = words.size - k };
            int corner = -1;
            for (int i = 0; i < 5; ++i) if (proven_u8str_view_eq(tail, proven_u8str_view_from_cstr(CORNERS[i]))) corner = i;
            long sz = 0;
            uint32_t rgb = 0;
            if (corner >= 0 && !got_corner) { x->text_corner = (rubraview_batch_corner_t)corner; got_corner = true; }
            else if (!got_size && !got_corner && !got_rgb && tail.size == 6 && parse_rgb(tail, &rgb)) { x->text_rgb = rgb; got_rgb = true; }
            else if (!got_size && !got_corner && parse_int(tail, &sz) && sz >= 1 && sz <= 50) { x->text_size = (int32_t)sz; got_size = true; }
            else break;
            words.size = k - 1;
        }
        if (words.size == 0) return false;
        x->text = words;
        return true;
    }
    if (starts_with(arg, "--watermark=", &value)) {   /* FILE or FILE,CORNER or FILE,CORNER,OPACITY; the file's own commas: the last two pieces only are read */
        static const char *const CORNERS[] = { "br", "bl", "tr", "tl", "c" };
        proven_u8str_view_t file = value;
        x->watermark_corner = RUBRAVIEW_CORNER_BOTTOM_RIGHT;
        x->watermark_opacity = 50;
        for (int piece = 0; piece < 2; ++piece) {
            size_t k = file.size;
            while (k > 0 && file.ptr[k - 1] != ',') --k;
            if (k == 0) break;
            proven_u8str_view_t tail = { .ptr = file.ptr + k, .size = file.size - k };
            int corner = -1;
            for (int i = 0; i < 5; ++i) if (proven_u8str_view_eq(tail, proven_u8str_view_from_cstr(CORNERS[i]))) corner = i;
            long o = 0;
            if (corner >= 0) x->watermark_corner = (rubraview_batch_corner_t)corner;
            else if (parse_int(tail, &o) && o >= 1 && o <= 100) x->watermark_opacity = (int32_t)o;
            else break;
            file.size = k - 1;
        }
        if (file.size == 0) return false;
        x->watermark = file;
        return true;
    }
    return false;
}

/* ---- the parser ---- */

void rubraview_cli_parse(rubraview_cli_result_t *out, proven_arena_t *arena,
                         int argc, const char *const *argv) {
    if (!out) return;
    rubraview_cli_result_t result = {0};
    /* Every argument could be a path: room for them all. */
    proven_u8str_view_t *inputs = NULL;
    if (arena && argc > 1) {
        proven_result_mem_mut_t res = proven_arena_alloc(arena, (size_t)argc * sizeof(proven_u8str_view_t));
        if (proven_is_ok(res.err)) inputs = (proven_u8str_view_t*)(void*)res.value.ptr;
    }
    result.inputs = inputs;
    result.export_options = rubraview_export_defaults();
    result.job.actions = result.actions;
    result.job.naming_pattern = PROVEN_LIT("{name}.{ext}");

    for (int i = 1; i < argc; ++i) {
        proven_u8str_view_t arg = cstr(argv[i]);
        proven_u8str_view_t value = {0};

        if (arg.size == 0) continue;

        /* Anything that is not a flag is the input path. The last one
           wins rather than being silently ignored. */
        if (arg.ptr[0] != '-') {
            result.input = arg;
            if (inputs) inputs[result.input_count++] = arg;
            continue;
        }

        if (rubraview_shell_verb_for_flag(arg) != RUBRAVIEW_SHELL_VERB_NONE) {
            result.shell_verb = rubraview_shell_verb_for_flag(arg);
            continue;
        }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--whole"))) { result.shell_whole = true; continue; }
        if (starts_with(arg, "--paths-from=", &value)) { result.paths_from = value; continue; }
        if (starts_with(arg, "--steps=", &value)) {   /* RV-187: Edit's steps, read when the run starts */
            if (value.size == 0) { result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            result.steps_file = value;
            continue;
        }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--paths-temp"))) { result.paths_temp = true; continue; }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--no-types"))) { result.shell_no_types = true; continue; }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--no-menu"))) { result.shell_no_menu = true; continue; }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--remove-types"))) { result.shell_remove_types = true; continue; }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--remove-menu"))) { result.shell_remove_menu = true; continue; }

        if (proven_u8str_view_eq(arg, PROVEN_LIT("--batch"))) { result.batch_mode = true; continue; }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--register-shell"))) { result.register_shell = true; continue; }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--unregister-shell"))) { result.unregister_shell = true; continue; }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--all-users"))) { result.shell_all_users = true; continue; }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--wipe-shell"))) { result.wipe_shell = true; continue; }
        if (starts_with(arg, "--register-thumbs=", &value)) {   /* RV-339 */
            result.register_thumbs = true;
            if (!rubraview_xthumb_types(value, result.thumb_types)) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            continue;
        }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--setup"))) { result.shell_setup = true; continue; }
        if (starts_with(arg, "--menu-types=", &value)) {
            result.shell_menu_types = rubraview_shell_selection_parse(arena, value);
            if (result.shell_menu_types.size == 0) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            continue;
        }
        if (starts_with(arg, "--types=", &value)) {
            result.shell_types = rubraview_shell_selection_parse(arena, value);
            if (result.shell_types.size == 0) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            continue;
        }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--new-instance"))) { result.new_instance = true; continue; }
        if (starts_with(arg, "--page=", &value)) {
            long n = 0;
            if (!parse_int(value, &n) || n < 1 || n > INT32_MAX) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            result.start_page = (int32_t)n;
            continue;
        }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--diag"))) { result.diagnostics = true; continue; }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--version")) || proven_u8str_view_eq(arg, PROVEN_LIT("-v"))) { result.show_version = true; continue; }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--probe-media"))) { result.probe_media = true; continue; }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--probe-gpu"))) { result.probe_gpu = true; continue; }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--recursive"))) { result.recursive = true; continue; }
        if (starts_with(arg, "--sort=", &value)) {
            static const struct { const char *word; rubraview_sort_mode_t mode; } SORTS[] = {
                { "natural", RUBRAVIEW_SORT_NAME_NATURAL }, { "lexical", RUBRAVIEW_SORT_NAME_LEXICAL },
                { "modified", RUBRAVIEW_SORT_DATE_MODIFIED }, { "created", RUBRAVIEW_SORT_DATE_CREATED },
                { "size", RUBRAVIEW_SORT_FILE_SIZE }, { "random", RUBRAVIEW_SORT_RANDOM },
            };
            bool known = false;
            for (size_t k = 0; k < sizeof(SORTS) / sizeof(SORTS[0]) && !known; ++k) {
                if (proven_u8str_view_eq(value, proven_u8str_view_from_cstr(SORTS[k].word))) { result.sort_mode = SORTS[k].mode; known = true; }
            }
            if (!known) { result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            result.sort_given = true;
            continue;
        }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--descending"))) { result.descending_given = true; result.descending = true; continue; }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--ascending"))) { result.descending_given = true; result.descending = false; continue; }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--pause"))) { result.pause_at_end = true; continue; }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--grayscale"))) {
            rubraview_batch_action_t *a = action_for(&result, RUBRAVIEW_BATCH_COLOR_ADJUST);
            if (!a) { result.err = RUBRAVIEW_CLI_ERR_TOO_MANY_ACTIONS; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            a->params.color.grayscale = true;
            continue;
        }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--privacy-clean"))) {
            rubraview_batch_action_t *a = action_for(&result, RUBRAVIEW_BATCH_PRIVACY_SCRUB);
            if (!a) { result.err = RUBRAVIEW_CLI_ERR_TOO_MANY_ACTIONS; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            a->params.privacy.strip_all_exif = true;
            a->params.privacy.strip_xmp = true;
            a->params.privacy.strip_iptc = true;
            result.export_options.privacy_clean = true;
            continue;
        }

        if (starts_with(arg, "--resize=", &value)) {
            rubraview_batch_action_t *a = action_for(&result, RUBRAVIEW_BATCH_RESIZE);
            if (!a) { result.err = RUBRAVIEW_CLI_ERR_TOO_MANY_ACTIONS; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            rubraview_resample_filter_t keep = a->params.resize.filter;
            if (!parse_resize(value, &a->params.resize)) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            a->params.resize.filter = keep;
            continue;
        }

        if (starts_with(arg, "--filter=", &value)) {
            rubraview_batch_action_t *a = action_for(&result, RUBRAVIEW_BATCH_RESIZE);
            if (!a) { result.err = RUBRAVIEW_CLI_ERR_TOO_MANY_ACTIONS; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            if (!parse_filter(value, &a->params.resize.filter)) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            continue;
        }

        if (starts_with(arg, "--format=", &value)) {
            /* The format is named the way a filename names it, so
               "--format=jpg" and a ".jpg" output agree by construction. */
            char dotted[16];
            if (value.size == 0 || value.size > 8) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            dotted[0] = 'x'; dotted[1] = '.';
            proven_sys_mem_copy(dotted + 2, value.ptr, value.size);
            rubraview_export_format_t format =
                rubraview_export_format_for_name((proven_u8str_view_t){ .ptr = (const proven_byte_t *)dotted, .size = value.size + 2 });
            if (format == RUBRAVIEW_EXPORT_SAME_AS_SOURCE) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            result.export_options.format = format;

            rubraview_batch_action_t *a = action_for(&result, RUBRAVIEW_BATCH_CONVERT);
            if (!a) { result.err = RUBRAVIEW_CLI_ERR_TOO_MANY_ACTIONS; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            a->params.convert.target_ext = rubraview_export_extension(format);
            continue;
        }

        if (starts_with(arg, "--quality=", &value)) {
            long q = 0;
            if (!parse_int(value, &q) || q < 1 || q > 100) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            result.export_options.jpeg_quality = (int32_t)q;
            result.export_options.webp_quality = (int32_t)q;
            rubraview_batch_action_t *a = action_for(&result, RUBRAVIEW_BATCH_CONVERT);
            if (a) a->params.convert.quality = (int32_t)q;
            continue;
        }

        /* RV-108 (§3.10): the two choices of the writers. */
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--progressive"))) { result.export_options.jpeg_progressive = true; continue; }
        if (starts_with(arg, "--png-depth=", &value)) {
            static const char *const DEPTHS[] = { "rgba", "rgb", "palette", "gray" };
            int found = -1;
            for (int k = 0; k < 4 && found < 0; ++k) if (proven_u8str_view_eq(value, proven_u8str_view_from_cstr(DEPTHS[k]))) found = k;
            if (found < 0) { result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            result.export_options.png_depth = (rubraview_png_depth_t)found;
            continue;
        }

        /* RV-140: more of what the writers take. */
        {
            static const char *const SUBSAMPLINGS[] = { "auto", "420", "422", "444" };
            static const char *const PNG_FILTERS[] = { "level", "none", "sub", "up", "average", "paeth", "adaptive" };
            static const char *const TIFFS[] = { "auto", "none", "lzw", "zip" };
            static const char *const BMPS[] = { "32", "24", "8" };
            static const char *const DETAILS[] = { "drop", "file", "txt" };
            static const char *const PRESETS[] = { "none", "picture", "photo", "drawing", "icon", "text" };
            static const char *const CHROMAS[] = { "420", "444" }, *const AVIF_BITS[] = { "8", "10" };   /* 1.31.0 */
            static const struct { const char *flag; const char *const *words; int count; int which; } WORDS[] = {
                { "--subsampling=", SUBSAMPLINGS, 4, 0 }, { "--png-filter=", PNG_FILTERS, 7, 1 },
                { "--tiff=", TIFFS, 4, 2 }, { "--bmp=", BMPS, 3, 3 }, { "--details=", DETAILS, 3, 4 }, { "--webp-preset=", PRESETS, 6, 5 },
                { "--avif-chroma=", CHROMAS, 2, 6 }, { "--avif-bits=", AVIF_BITS, 2, 7 },
            };
            bool took = false, bad = false;
            for (size_t k = 0; k < sizeof(WORDS) / sizeof(WORDS[0]) && !took; ++k) {
                if (!starts_with(arg, WORDS[k].flag, &value)) continue;
                took = true;
                int found = -1;
                for (int w = 0; w < WORDS[k].count && found < 0; ++w) if (proven_u8str_view_eq(value, proven_u8str_view_from_cstr(WORDS[k].words[w]))) found = w;
                if (found < 0) { bad = true; break; }
                switch (WORDS[k].which) {
                    case 0: result.export_options.jpeg_subsampling = (rubraview_jpeg_subsampling_t)found; break;
                    case 1: result.export_options.png_filter = (rubraview_png_filter_t)found; break;
                    case 2: result.export_options.tiff_compression = (rubraview_tiff_compression_t)found; break;
                    case 3: result.export_options.bmp_depth = (rubraview_bmp_depth_t)found; break;
                    case 4: result.export_options.keep_details = found; break;   /* 1.17.0 */
                    case 6: result.export_options.avif_chroma = found; break;     /* 1.31.0 */
                    case 7: result.export_options.avif_bits = found == 1 ? 10 : 8; break;
                    default: result.export_options.webp_preset = found; break;
                }
            }
            static const struct { const char *flag; long lo, hi; int which; } NUMBERS[] = {
                { "--restart=", 0, 64, 0 }, { "--colours=", 2, 256, 1 }, { "--near-lossless=", 0, 100, 2 }, { "--alpha-quality=", 0, 100, 3 },
                { "--target-kb=", 1, 1000000, 4 },
            };
            for (size_t k = 0; k < sizeof(NUMBERS) / sizeof(NUMBERS[0]) && !took; ++k) {
                if (!starts_with(arg, NUMBERS[k].flag, &value)) continue;
                took = true;
                long n = 0;
                if (!parse_int(value, &n) || n < NUMBERS[k].lo || n > NUMBERS[k].hi) { bad = true; break; }
                switch (NUMBERS[k].which) {
                    case 0: result.export_options.jpeg_restart_rows = (int32_t)n; break;
                    case 1: result.export_options.colours = (int32_t)n; break;
                    case 2: result.export_options.webp_near_lossless = (int32_t)n; break;
                    case 3: result.export_options.webp_alpha_quality = (int32_t)n; break;
                    default: result.export_options.target_kb = (int32_t)n; break;   /* 1.17.0 */
                }
            }
            if (bad) { result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            if (took) continue;
            if (proven_u8str_view_eq(arg, PROVEN_LIT("--grey-jpeg"))) { result.export_options.jpeg_grey = true; continue; }
            if (proven_u8str_view_eq(arg, PROVEN_LIT("--optimise")) || proven_u8str_view_eq(arg, PROVEN_LIT("--optimize"))) { result.export_options.jpeg_optimise = true; continue; }
            if (proven_u8str_view_eq(arg, PROVEN_LIT("--interlace"))) { result.export_options.png_interlace = true; continue; }
            if (proven_u8str_view_eq(arg, PROVEN_LIT("--no-dither"))) { result.export_options.dither = false; continue; }
            if (proven_u8str_view_eq(arg, PROVEN_LIT("--sharp-yuv"))) { result.export_options.webp_sharp_yuv = true; continue; }
            if (proven_u8str_view_eq(arg, PROVEN_LIT("--cmyk"))) { result.export_options.tiff_cmyk = true; continue; }   /* 1.17.0 */
        }

        /* RV-109: how a WebP is written. */
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--lossless"))) { result.export_options.webp_lossless = true; continue; }
        if (starts_with(arg, "--effort=", &value)) {
            int64_t effort = -1;
            if (!rubraview_parse_i64(value, &effort) || effort < 0 || effort > 6) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            result.export_options.webp_effort = (int32_t)effort;
            continue;
        }

        if (starts_with(arg, "--rotate=", &value)) {
            rubraview_batch_action_t *a = action_for(&result, RUBRAVIEW_BATCH_ORIENT);
            if (!a) { result.err = RUBRAVIEW_CLI_ERR_TOO_MANY_ACTIONS; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            if (proven_u8str_view_eq(value, PROVEN_LIT("exif"))) {
                a->params.orient.use_exif_auto_orient = true;
            } else {
                long deg = 0;
                if (!parse_int(value, &deg) || (deg != 0 && deg != 90 && deg != 180 && deg != 270)) {
                    result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
                }
                a->params.orient.rotate_degrees = (int32_t)deg;
            }
            continue;
        }

        if (starts_with(arg, "--flip=", &value)) {
            rubraview_batch_action_t *a = action_for(&result, RUBRAVIEW_BATCH_ORIENT);
            if (!a) { result.err = RUBRAVIEW_CLI_ERR_TOO_MANY_ACTIONS; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            if (proven_u8str_view_eq(value, PROVEN_LIT("h"))) a->params.orient.flip_horizontal = true;
            else if (proven_u8str_view_eq(value, PROVEN_LIT("v"))) a->params.orient.flip_vertical = true;
            else { result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            continue;
        }

        if (starts_with(arg, "--sharpen=", &value)) {
            rubraview_batch_action_t *a = action_for(&result, RUBRAVIEW_BATCH_COLOR_ADJUST);
            if (!a) { result.err = RUBRAVIEW_CLI_ERR_TOO_MANY_ACTIONS; result.offending = arg; *out = result; out->job.actions = out->actions; return; }

            proven_u8str_view_t amount_str = value, radius_str = {0};
            for (size_t k = 0; k < value.size; ++k) {
                if (value.ptr[k] != ',') continue;
                amount_str = (proven_u8str_view_t){ .ptr = value.ptr, .size = k };
                radius_str = (proven_u8str_view_t){ .ptr = value.ptr + k + 1, .size = value.size - k - 1 };
                break;
            }

            double amount = 0.0, radius = 1.0;
            if (!parse_double(amount_str, &amount) || amount < 0.0) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            if (radius_str.size > 0 && (!parse_double(radius_str, &radius) || radius <= 0.0)) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            a->params.color.has_unsharp = true;
            a->params.color.amount = (float)(amount / 100.0);
            a->params.color.sigma = (float)radius;
            continue;
        }

        if (starts_with(arg, "--exposure=", &value) || starts_with(arg, "--contrast=", &value)) {
            bool is_exposure = arg.ptr[2] == 'e';
            double v = 0.0;
            if (!parse_double(value, &v)) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            if (is_exposure && (v < -3.0 || v > 3.0)) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            if (!is_exposure && (v < -100.0 || v > 100.0)) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }

            rubraview_batch_action_t *a = action_for(&result, RUBRAVIEW_BATCH_COLOR_ADJUST);
            if (!a) { result.err = RUBRAVIEW_CLI_ERR_TOO_MANY_ACTIONS; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            if (!a->params.color.has_color_adjust) {
                a->params.color.has_color_adjust = true;
                a->params.color.adjust.saturation = 1.0f;
                a->params.color.adjust.gamma = 1.0f;
            }
            if (is_exposure) a->params.color.adjust.exposure_ev = (float)v;
            else a->params.color.adjust.contrast = (float)v;
            continue;
        }

        /* ---- RV-129 ---- */
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--no-enlarge")) || proven_u8str_view_eq(arg, PROVEN_LIT("--linear"))) {
            rubraview_batch_action_t *a = action_for(&result, RUBRAVIEW_BATCH_RESIZE);
            if (!a) { result.err = RUBRAVIEW_CLI_ERR_TOO_MANY_ACTIONS; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            if (arg.ptr[2] == 'n') a->params.resize.no_enlarge = true; else a->params.resize.linear = true;
            continue;
        }
        if (starts_with(arg, "--crop=", &value) || proven_u8str_view_eq(arg, PROVEN_LIT("--autocrop")) || proven_u8str_view_eq(arg, PROVEN_LIT("--auto-colour")) ||
            proven_u8str_view_eq(arg, PROVEN_LIT("--negative")) || starts_with(arg, "--effect=", &value) || starts_with(arg, "--border=", &value) ||
            starts_with(arg, "--plugin=", &value) || starts_with(arg, "--plugin-folder=", &value) ||
            starts_with(arg, "--gmic=", &value) || starts_with(arg, "--gmic-exe=", &value) || starts_with(arg, "--ffmpeg-filter=", &value) ||
            starts_with(arg, "--canvas=", &value) || starts_with(arg, "--watermark=", &value) ||
            starts_with(arg, "--text=", &value) || starts_with(arg, "--text-font=", &value)) {
            rubraview_batch_action_t *a = action_for(&result, RUBRAVIEW_BATCH_EXTRA);
            if (!a) { result.err = RUBRAVIEW_CLI_ERR_TOO_MANY_ACTIONS; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            if (!parse_extra(arg, value, &a->params.extra)) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            continue;
        }
        if (starts_with(arg, "--start=", &value)) {
            long n = 0;
            if (!parse_int(value, &n) || n < 0 || n > 999999999) { result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            result.job.counter_start = (int32_t)n;
            continue;
        }
        if (starts_with(arg, "--replace=", &value)) {
            /* FROM,TO: the first comma divides them; TO may be empty */
            size_t k = 0;
            while (k < value.size && value.ptr[k] != ',') ++k;
            if (k == 0 || k == value.size) { result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            if (result.job.replace_count >= RUBRAVIEW_BATCH_MAX_REPLACES) { result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            result.job.replaces[result.job.replace_count++] = (rubraview_batch_replace_t){
                .from = (proven_u8str_view_t){ .ptr = value.ptr, .size = k },
                .to = (proven_u8str_view_t){ .ptr = value.ptr + k + 1, .size = value.size - k - 1 } };   /* RV-194: again for more */
            continue;
        }
        if (starts_with(arg, "--n-step=", &value)) {   /* RV-194 */
            long n = 0;
            if (!parse_int(value, &n) || n < 1 || n > 1000000) { result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            result.job.counter_step = (int32_t)n;
            continue;
        }
        if (starts_with(arg, "--case=", &value)) {   /* RV-194 */
            if (proven_u8str_view_eq(value, PROVEN_LIT("lower"))) result.job.name_case = 1;
            else if (proven_u8str_view_eq(value, PROVEN_LIT("upper"))) result.job.name_case = 2;
            else { result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            continue;
        }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--no-spaces"))) { result.job.spaces_to_underscore = true; continue; }   /* RV-194 */
        if (starts_with(arg, "--exists=", &value)) {
            if (proven_u8str_view_eq(value, PROVEN_LIT("replace"))) result.exists = 0;
            else if (proven_u8str_view_eq(value, PROVEN_LIT("skip"))) result.exists = 1;
            else if (proven_u8str_view_eq(value, PROVEN_LIT("number"))) result.exists = 2;
            else { result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            continue;
        }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--keep-dates"))) { result.keep_dates = true; continue; }
        if (starts_with(arg, "--dpi=", &value)) {   /* RV-134: the DPI written into each file */
            long d = 0;
            if (!parse_int(value, &d) || d < 1 || d > 10000) { result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return; }
            result.export_options.dpi = (double)d;
            continue;
        }
        if (proven_u8str_view_eq(arg, PROVEN_LIT("--subfolders"))) { result.subfolders = true; continue; }

        if (starts_with(arg, "--include=", &value)) { result.job.include_pattern = value; continue; }
        if (starts_with(arg, "--exclude=", &value)) { result.job.exclude_pattern = value; continue; }
        if (starts_with(arg, "--name=", &value)) { result.job.naming_pattern = value; continue; }
        if (starts_with(arg, "--out=", &value)) { result.output_dir = value; continue; }

        if (starts_with(arg, "--min-size=", &value) || starts_with(arg, "--max-size=", &value)) {
            long n = 0;
            if (!parse_int(value, &n) || n < 0) {
                result.err = RUBRAVIEW_CLI_ERR_BAD_VALUE; result.offending = arg; *out = result; out->job.actions = out->actions; return;
            }
            if (arg.ptr[2] == 'm' && arg.ptr[3] == 'i') result.job.min_size_bytes = (uint64_t)n;
            else result.job.max_size_bytes = (uint64_t)n;
            continue;
        }

        /* Not recognised. Refusing here is the whole point: a typo must
           not turn into a directory processed the wrong way. */
        result.err = RUBRAVIEW_CLI_ERR_UNKNOWN_FLAG;
        result.offending = arg;
        *out = result; out->job.actions = out->actions; return;
    }

    rubraview_export_clamp(&result.export_options);

    if (result.batch_mode && result.input.size == 0 && result.paths_from.size == 0) {
        result.err = RUBRAVIEW_CLI_ERR_NO_INPUT;
        *out = result; out->job.actions = out->actions; return;
    }
    *out = result; out->job.actions = out->actions; return;
}

proven_u8str_view_t rubraview_cli_error_text(rubraview_cli_err_t err) {
    switch (err) {
        case RUBRAVIEW_CLI_OK: return PROVEN_LIT("");
        case RUBRAVIEW_CLI_ERR_UNKNOWN_FLAG: return PROVEN_LIT("unknown option");
        case RUBRAVIEW_CLI_ERR_BAD_VALUE: return PROVEN_LIT("the value is not one this option accepts");
        case RUBRAVIEW_CLI_ERR_NO_INPUT: return PROVEN_LIT("--batch needs a file or directory to work on");
        case RUBRAVIEW_CLI_ERR_TOO_MANY_ACTIONS: return PROVEN_LIT("too many actions in one run");
        default: return PROVEN_LIT("bad command line");
    }
}

/* ---- the engine ---- */

proven_u8str_view_t rubraview_batch_output_name(proven_arena_t *arena, const rubraview_batch_job_t *job, const rubraview_batch_input_t *input,
                                                size_t ordinal, proven_u8str_view_t ext) {
    if (!arena || !job || !input) return PROVEN_LIT("");
    proven_u8str_view_t name = rubraview_path_basename(input->path);
    proven_u8str_view_t stem = rubraview_path_stem(name);
    if (ext.size == 0) {
        ext = rubraview_path_ext(name);
        if (ext.size > 0 && ext.ptr[0] == '.') { ext.ptr++; ext.size--; }
    }
    for (size_t r = 0; r < job->replace_count && r < RUBRAVIEW_BATCH_MAX_REPLACES; ++r)
        stem = rubraview_batch_replace_all(arena, stem, job->replaces[r].from, job->replaces[r].to);
    int64_t step = job->counter_step > 0 ? job->counter_step : 1;
    rubraview_batch_name_facts_t facts = {
        .stem = stem, .ext = ext, .parent = rubraview_path_basename(rubraview_path_dirname(input->path)), .date = PROVEN_LIT(""),
        .width = -1, .height = -1, .counter = (int64_t)(job->counter_start > 0 ? job->counter_start : 1) + (int64_t)ordinal * step,
        .taken = input->taken };
    proven_u8str_view_t pattern = job->naming_pattern.size > 0 ? job->naming_pattern : PROVEN_LIT("{name}.{ext}");
    proven_u8str_view_t made = rubraview_batch_format_name_facts(arena, pattern, &facts);
    if (made.size == 0 || (!job->spaces_to_underscore && job->name_case == 0)) return made;
    proven_result_mem_mut_t res = proven_arena_alloc(arena, made.size + 1);
    if (!proven_is_ok(res.err)) return made;
    char *p = (char *)res.value.ptr;
    proven_sys_mem_copy(p, made.ptr, made.size);
    p[made.size] = '\0';
    size_t body = made.size;   /* the extension (after the last dot) keeps its letters */
    for (size_t i = made.size; i > 0; --i) if (p[i - 1] == '.') { body = i - 1; break; }
    for (size_t i = 0; i < made.size; ++i) {
        if (i + 2 < made.size && p[i] == '{' && (p[i + 1] == 'w' || p[i + 1] == 'h') && p[i + 2] == '}') { i += 2; continue; }   /* for later */
        if (job->spaces_to_underscore && p[i] == ' ') p[i] = '_';
        if (i < body && job->name_case == 1 && p[i] >= 'A' && p[i] <= 'Z') p[i] = (char)(p[i] - 'A' + 'a');
        if (i < body && job->name_case == 2 && p[i] >= 'a' && p[i] <= 'z') p[i] = (char)(p[i] - 'a' + 'A');
    }
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)p, .size = made.size };
}

bool rubraview_batch_name_wants_size(proven_u8str_view_t name) {
    for (size_t i = 0; i + 2 < name.size; ++i)
        if (name.ptr[i] == '{' && (name.ptr[i + 1] == 'w' || name.ptr[i + 1] == 'h') && name.ptr[i + 2] == '}') return true;
    return false;
}

/* RV-309: a result kept with its own copy of the name, since the arena it was made in is reset for the next file */
static void result_keep(rubraview_batch_item_result_t *out, const rubraview_batch_item_result_t *item) {
    out->status = item->status;
    out->input_path = item->input_path;
    size_t n = item->output_name.size < RUBRAVIEW_BATCH_NAME_MAX - 1 ? item->output_name.size : RUBRAVIEW_BATCH_NAME_MAX - 1;
    while (n > 0 && n < item->output_name.size && (item->output_name.ptr[n] & 0xC0u) == 0x80u) n--;   /* not inside a character */
    if (n > 0) proven_sys_mem_copy(out->name, item->output_name.ptr, n);
    out->name[n] = '\0';
    out->output_name = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)out->name, .size = n };
}

rubraview_batch_report_t rubraview_batch_run(proven_arena_t *arena,
                                             const rubraview_batch_job_t *job,
                                             const rubraview_batch_input_t *inputs, size_t input_count,
                                             proven_u8str_view_t date_str,
                                             rubraview_batch_process_fn process, void *ctx,
                                             rubraview_batch_item_result_t *out_results,
                                             size_t results_capacity) {
    rubraview_batch_report_t report = {0};
    if (!arena || !job || !inputs) return report;

    report.total = input_count;

    for (size_t i = 0; i < input_count; ++i) {
        const rubraview_batch_input_t *input = &inputs[i];
        proven_u8str_view_t name = rubraview_path_basename(input->path);

        rubraview_batch_item_result_t item = {
            .status = RUBRAVIEW_BATCH_STATUS_SKIPPED,
            .input_path = input->path,
            .output_name = PROVEN_LIT(""),
        };

        if (!rubraview_batch_file_matches(job, name, input->size_bytes)) {
            report.skipped++;
            if (out_results && i < results_capacity) result_keep(&out_results[i], &item);
            continue;
        }

        /* §3.11: the arena is reset before every file, so the memory a
           run holds is the memory one file needs — not the sum of them.
           This is also why the output name is built after the reset. */
        proven_arena_reset(arena);

        proven_u8str_view_t stem = rubraview_path_stem(name);
        proven_u8str_view_t ext = rubraview_path_ext(name);
        if (ext.size > 0 && ext.ptr[0] == '.') { ext.ptr++; ext.size--; }

        /* A convert action decides the extension; without one the file
           keeps the one it had. */
        for (size_t a = 0; a < job->action_count; ++a) {
            if (job->actions[a].kind == RUBRAVIEW_BATCH_CONVERT &&
                job->actions[a].params.convert.target_ext.size > 0) {
                ext = job->actions[a].params.convert.target_ext;
            }
        }

        /* RV-129, RV-194: the stem's words replaced, the counter, the folder's name, the date; {w} and {h} later */
        (void)stem; (void)date_str;
        item.output_name = rubraview_batch_output_name(arena, job, input, report.processed + report.failed, ext);

        bool ok = process ? process(arena, job, input, item.output_name, ctx) : true;
        item.status = ok ? RUBRAVIEW_BATCH_STATUS_OK : RUBRAVIEW_BATCH_STATUS_FAILED;
        if (ok) report.processed++; else report.failed++;

        if (out_results && i < results_capacity) result_keep(&out_results[i], &item);
    }

    return report;
}

size_t rubraview_batch_work_bytes(int32_t width, int32_t height, int32_t out_w, int32_t out_h,
                                  bool turn, bool resize, bool sharpen) {
    if (width <= 0 || height <= 0) return 0;
    uint64_t source = (uint64_t)width * (uint64_t)height * 4u;
    uint64_t target = resize && out_w > 0 && out_h > 0 ? (uint64_t)out_w * (uint64_t)out_h * 4u : source;
    uint64_t total = source;                    /* read_pixels: one RGBA picture */
    if (turn) total += source;                  /* rubraview_pixbuf_orient's copy */
    if (resize) total += target;                /* the resampler's destination (its intermediate is on the stack) */
    if (sharpen) total += 3u * target;          /* blur's two and unsharp's result */
    total += 16u * 1024u * 1024u;               /* names, arena alignment */
    return total > (uint64_t)SIZE_MAX ? SIZE_MAX : (size_t)total;
}

int rubraview_shell_setup_exit(int code, bool removing) {
    if (removing) return 0;
    return code == 1 ? 1 : 0;
}
