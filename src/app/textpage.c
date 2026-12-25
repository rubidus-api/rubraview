/*
 * A text file as a page: its colours, blocks, scrolling, decoding and opening (RFC-0005;
 * RV-163, D-197: moved from main.c as it was).
 */
#include "app.h"

/* ---- RFC-0005: a text file as a page ---- */

#define TEXT_MAX_BYTES (64u * 1024u * 1024u)   /* §2.3: bigger is refused for now (owner, 2026-10-17) */


/* R398: the one file shown as text whatever its kind, while the set it was opened as is on screen. */
static char g_forced[2048], g_forced_next[2048];
/* ... and, when it is inside an archive, its bytes: they are read to memory alone, nothing of it goes to the disk. */
static uint8_t *g_mem, *g_mem_next;
static size_t g_mem_size, g_mem_next_size;

typedef struct arc_text {
    atomic_int refs;             /* RV-411: the window's and the thread's; the last frees it */
    HANDLE thread;
    rubraview_window_t *wake;
    _Atomic bool done, stop;
    SRWLOCK lock;
    rubraview_page_source_t *src;   /* being read, under the lock: told to stop when no longer wanted */
    char *archive, *inner;
    char passwords[9][257];      /* none first, then the session's, newest first */
    size_t password_count;
    bool typed;                  /* passwords[1] was typed for this: kept for the session when it opens */
    rubraview_codepage_t codepage;
    uint8_t *data;               /* allocated, when read */
    size_t size;
    int why;                     /* 0 read, 1 not read, 2 too large, 3 locked */
} arc_text_t;
static char g_asked_inner[2048];   /* its password is asked: the entry; the archive is the box's */
static arc_text_t *g_arc;        /* being read; one asked for since takes its place */

/* The file shown as text is inside an archive: it has no file of its own on the disk. */
bool text_forced_in_memory(proven_u8str_view_t path) { return g_mem && text_forced(path); }

bool text_forced(proven_u8str_view_t path) { return g_forced[0] && path.size > 0 && rubraview_path_same(path, cstr(g_forced)); }

/* A set is left: the next one is as usual, or the file just asked for. */
void text_forced_turn(void) {
    proven_sys_mem_copy(g_forced, g_forced_next, sizeof g_forced);
    g_forced_next[0] = '\0';
    rubraview_free(g_mem);
    g_mem = g_mem_next;
    g_mem_size = g_mem_next_size;
    g_mem_next = NULL;
    g_mem_next_size = 0;
}

static void arc_text_let_go(arc_text_t *j);

static void arc_text_free(arc_text_t *j) {
    if (!j) return;
    AcquireSRWLockExclusive(&j->lock);
    atomic_store(&j->stop, true);
    if (j->src) rubraview_page_source_cancel(j->src, true);
    ReleaseSRWLockExclusive(&j->lock);
    /* RV-411 (RFC-0017 F-15): never waited for here, on the window's thread: a network place may hold the read long */
    if (j->thread) { (void)CancelSynchronousIo(j->thread); CloseHandle(j->thread); j->thread = NULL; }
    arc_text_let_go(j);
}

static void arc_text_let_go(arc_text_t *j) {
    if (atomic_fetch_sub(&j->refs, 1) != 1) return;
    secure_wipe(rubraview_mem_mut(j->passwords, sizeof j->passwords));
    rubraview_free(j->archive);
    rubraview_free(j->inner);
    rubraview_free(j->data);
    rubraview_free(j);
}

/* The entry's bytes, in a thread: an entry far inside a solid block takes a while. */
static DWORD WINAPI arc_text_main(void *arg) {
    arc_text_t *j = arg;
    const size_t room = 48u << 20;   /* the names of the archive's entries */
    rubraview_fs_mapping_t map = {0};
    void *mem = rubraview_alloc(room);
    j->why = 1;
    if (mem && rubraview_pal_fs_map(cstr(j->archive), &map) && map.size <= SIZE_MAX) {
        for (size_t k = 0; k < j->password_count && !atomic_load(&j->stop); ++k) {
            proven_arena_t arena = proven_arena_create((proven_mem_mut_t){ .ptr = mem, .size = room });
            rubraview_page_source_t src = rubraview_page_source_from_archive_password(&arena, rubraview_mem_view(map.data, (size_t)map.size), cstr(j->archive),
                                                                                       PROVEN_LIT("*"), j->codepage, TEXT_MAX_BYTES, (uint64_t)1 << 30, cstr(j->passwords[k]));
            AcquireSRWLockExclusive(&j->lock);
            j->src = &src;
            if (atomic_load(&j->stop)) rubraview_page_source_cancel(&src, true);
            ReleaseSRWLockExclusive(&j->lock);
            bool locked = src.needs_password;
            for (size_t i = 0; i < src.page_count; ++i) {
                if (!rubraview_path_same(src.pages[i].name, cstr(j->inner))) continue;
                uint64_t size = rubraview_page_source_entry_size(&src, i);
                if (size > TEXT_MAX_BYTES) { j->why = 2; break; }
                size_t budget = rubraview_page_source_read_budget(&src, i);
                if (budget == 0) { j->data = rubraview_alloc(1); j->why = j->data ? 0 : 1; break; }   /* an empty one */
                void *block = rubraview_alloc(budget);
                if (!block) break;
                proven_arena_t scratch = proven_arena_create((proven_mem_mut_t){ .ptr = block, .size = budget });
                rubraview_page_bytes_t b = rubraview_page_source_read(&scratch, &src, i, TEXT_MAX_BYTES);
                if (b.ok && (j->data = rubraview_alloc(b.data.size + 1)) != NULL) {
                    proven_sys_mem_copy(j->data, b.data.ptr, b.data.size);
                    j->size = b.data.size;
                    j->why = 0;
                }
                rubraview_free(block);
                break;
            }
            AcquireSRWLockExclusive(&j->lock);
            j->src = NULL;
            ReleaseSRWLockExclusive(&j->lock);
            rubraview_page_source_close(&src);
            if (!locked) break;
            j->why = 3;
        }
    }
    if (map.data) rubraview_pal_fs_unmap(&map);
    rubraview_free(mem);
    atomic_store(&j->done, true);
    AcquireSRWLockExclusive(&j->lock);
    if (!atomic_load(&j->stop)) rubraview_pal_window_wake(j->wake);   /* the window may be gone once it let go */
    ReleaseSRWLockExclusive(&j->lock);
    arc_text_let_go(j);
    return 0;
}

/* R398: an entry of an archive as text, whatever its kind ("a/b.jpg" in "C:/x.zip"). */
static void arc_text_start(app_state_t *app, proven_u8str_view_t archive, proven_u8str_view_t inner, proven_u8str_view_t typed) {
    if (archive.size + inner.size + 2 > sizeof g_forced) return;
    arc_text_free(g_arc);
    g_arc = NULL;
    arc_text_t *j = rubraview_alloc_zero(1, sizeof *j);
    if (!j) return;
    j->archive = rubraview_strndup_view(archive);
    j->inner = rubraview_strndup_view(inner);
    j->wake = app->window;
    j->codepage = app->archive_codepage;
    j->password_count = 1;
    if (typed.size > 0 && typed.size < sizeof j->passwords[0]) {
        proven_sys_mem_copy(j->passwords[j->password_count++], typed.ptr, typed.size);
        j->typed = true;
    }
    for (size_t k = app->password_count; k > 0 && j->password_count < sizeof j->passwords / sizeof j->passwords[0]; --k)
        rubraview_fmt(j->passwords[j->password_count++], sizeof j->passwords[0], "{}", PROVEN_ARG(rubraview_bytes_view(app->passwords[k - 1], (int)app->password_lens[k - 1])));
    atomic_init(&j->refs, 2);
    j->thread = j->archive && j->inner ? CreateThread(NULL, 0, arc_text_main, j, 0, NULL) : NULL;
    if (!j->thread) { atomic_store(&j->refs, 1); arc_text_free(j); return; }
    g_arc = j;
}

void text_open_entry(app_state_t *app, proven_u8str_view_t archive, proven_u8str_view_t inner) {
    arc_text_start(app, archive, inner, PROVEN_LIT(""));
}

/* Another password is asked, or ours was answered: what it was asked for is forgotten. */
void text_entry_asked_forget(void) { g_asked_inner[0] = '\0'; }

/* The password typed, when it was asked for an entry to be shown as text. */
bool text_entry_password(app_state_t *app, proven_u8str_view_t archive, proven_u8str_view_t typed) {
    if (!g_asked_inner[0]) return false;
    char inner[sizeof g_asked_inner];
    proven_sys_mem_copy(inner, g_asked_inner, sizeof inner);
    text_entry_asked_forget();
    arc_text_start(app, archive, cstr(inner), typed);
    return true;
}

void text_entry_pump(app_state_t *app) {
    if (!g_arc || !atomic_load(&g_arc->done)) return;
    arc_text_t *j = g_arc;
    g_arc = NULL;
    if (j->why == 0 && j->typed) password_remember(app, cstr(j->passwords[1]));
    if (j->why == 3) {
        password_ask(app, cstr(j->archive), j->typed);
        rubraview_fmt(g_asked_inner, sizeof g_asked_inner, "{}", PROVEN_ARG(j->inner));
    } else if (j->why != 0) {
        osd_say(app, j->why == 2 ? TU8("this file is over 64 MB: not shown as text") : TU8("it could not be read from the archive"));
    } else if (subs_may_leave(app)) {
        rubraview_fs_entry_t *e = NULL;
        proven_result_mem_mut_t res = rubraview_arena_alloc_array(app->arena, 1, sizeof *e);
        char path[sizeof g_forced];
        int n = rubraview_fmt(path, sizeof path, "{}\\{}", PROVEN_ARG(j->archive), PROVEN_ARG(j->inner));
        if (proven_is_ok(res.err) && n > 0 && (size_t)n < sizeof path) {
            e = (rubraview_fs_entry_t *)(void *)res.value.ptr;
            proven_u8str_view_t kept = app_keep(app, rubraview_bytes_view(path, n)), dir = app_keep(app, rubraview_path_dirname(cstr(j->archive)));
            *e = (rubraview_fs_entry_t){ .path = kept, .name = rubraview_path_basename(kept), .size_bytes = j->size };
            proven_sys_mem_copy(g_forced_next, path, (size_t)n + 1);
            g_mem_next = j->data;
            g_mem_next_size = j->size;
            j->data = NULL;
            open_set_from_entries(app, e, 1, TU8("file shown as text"));
            app->source_dir = dir;
        }
    }
    arc_text_free(j);
}

void text_entry_stop(void) {
    arc_text_free(g_arc);
    g_arc = NULL;
    g_forced_next[0] = '\0';
    text_forced_turn();
}

void text_open_any(app_state_t *app, proven_u8str_view_t path) {
    rubraview_fs_entry_t e;
    if (path.size == 0 || path.size >= sizeof g_forced_next) return;
    if (rubraview_pal_fs_stat(app->arena, path, &e) && e.size_bytes > TEXT_MAX_BYTES) { osd_say(app, TU8("this file is over 64 MB: not shown as text")); return; }
    proven_u8str_view_t kept = app_keep(app, path);
    proven_sys_mem_copy(g_forced_next, kept.ptr, kept.size);
    g_forced_next[kept.size] = '\0';
    open_paths_as_set(app, &kept, 1, T("file shown as text"));
    g_forced_next[0] = '\0';   /* not opened after all */
}

/* RV-386 (R419): a name of the kinds in Settings › Text › Also text */
bool text_kind_listed(const app_state_t *app, proven_u8str_view_t name) {
    return rubraview_name_of_kinds(rubraview_path_basename(name), rubraview_settings_get_text(&app->settings, PROVEN_LIT("text"), PROVEN_LIT("kinds")));
}

bool is_text_path(proven_u8str_view_t path) {
    if (text_forced(path)) return true;
    return g_text_on && path.size > 0 && rubraview_glob_match_list(rubraview_path_basename(path), PROVEN_LIT(TEXT_FILTER));
}

/* A page that is neither a picture nor played: the text ones. */
bool text_active(const app_state_t *app) {
    return app->text && app->text->page == current_page_index(app) && !app->picker_open;
}

double text_dpi(app_state_t *app) { return rubraview_pal_window_dpi_scale(app->window); }

/* The size in pixels, the line's height, from Settings › Text. */
double text_px(app_state_t *app) {
    double pt = rubraview_settings_get(&app->settings, PROVEN_LIT("text"), PROVEN_LIT("size"));
    return (pt > 1.0 ? pt : 18.0) * 96.0 / 72.0 * text_dpi(app);
}

double text_spacing(app_state_t *app) {
    double pct = rubraview_settings_get(&app->settings, PROVEN_LIT("text"), PROVEN_LIT("line_spacing"));
    return (pct >= 80.0 ? pct : 160.0) / 100.0;
}

double text_line_h(app_state_t *app) { return text_px(app) * text_spacing(app); }

bool text_wraps(app_state_t *app) { return rubraview_settings_get(&app->settings, PROVEN_LIT("text"), PROVEN_LIT("wrap")) > 0.5; }

/* 1.25.0: "#RRGGBB" (or "RRGGBB") as an opaque colour; false for anything else. */
static bool hex_colour(proven_u8str_view_t text, uint32_t *out) {
    while (text.size > 0 && text.ptr[0] == ' ') { text.ptr++; text.size--; }
    while (text.size > 0 && text.ptr[text.size - 1] == ' ') text.size--;
    if (text.size > 0 && text.ptr[0] == '#') { text.ptr++; text.size--; }
    if (text.size != 6) return false;
    uint32_t v = 0;
    for (size_t i = 0; i < 6; ++i) {
        char c = text.ptr[i];
        uint32_t d = c >= '0' && c <= '9' ? (uint32_t)(c - '0') : c >= 'a' && c <= 'f' ? (uint32_t)(c - 'a' + 10)
                   : c >= 'A' && c <= 'F' ? (uint32_t)(c - 'A' + 10) : 16u;
        if (d > 15) return false;
        v = v * 16u + d;
    }
    *out = 0xFF000000u | v;
    return true;
}

/* A colour of Settings › Text, or `fallback` when it is empty or not a colour. */
uint32_t text_colour(app_state_t *app, const char *key, uint32_t fallback) {
    uint32_t c = 0;
    /* spelled out: check-settings.py finds reads by their literal keys */
    proven_u8str_view_t v = rubraview_cstr_cmp(key, "color_text") == 0 ? rubraview_settings_get_text(&app->settings, PROVEN_LIT("text"), PROVEN_LIT("color_text"))
              : rubraview_cstr_cmp(key, "color_back") == 0 ? rubraview_settings_get_text(&app->settings, PROVEN_LIT("text"), PROVEN_LIT("color_back"))
              : rubraview_cstr_cmp(key, "color_link") == 0 ? rubraview_settings_get_text(&app->settings, PROVEN_LIT("text"), PROVEN_LIT("color_link"))
                                               : rubraview_settings_get_text(&app->settings, PROVEN_LIT("text"), PROVEN_LIT("color_mark"));
    return hex_colour(v, &c) ? c : fallback;
}

uint32_t text_ink(app_state_t *app, uint32_t *paper) {
    static const uint32_t PAPER[] = { 0xFF1B1B1Bu, 0xFFF4ECD8u, 0xFFFFFFFFu, 0xFF000000u };
    static const uint32_t INK[]   = { 0xFFDADADAu, 0xFF433422u, 0xFF202020u, 0xFFC8C8C8u };
    int k = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("text"), PROVEN_LIT("paper")));
    if (k < 0 || k > 3) k = 0;
    if (paper) *paper = text_colour(app, "color_back", PAPER[k]);   /* 1.25.0 (owner, 2026-10-20) */
    return text_colour(app, "color_text", INK[k]);
}


void text_free_blocks(text_page_t *t) {
    if (!t->blocks) return;
    for (size_t i = 0; i < t->view.count; ++i) {
        if (t->blocks[i]) { rubraview_pal_text_block_free(t->blocks[i]); t->blocks[i] = NULL; }
        if (t->carry) t->carry[i] = TEXT_CARRY_UNKNOWN;   /* laid out again: where lines end may differ */
    }
    t->laid_out = 0;
}

/* Where a paragraph's block begins in the view's text: before the paragraph by what it carries. */
size_t text_block_start(const text_page_t *t, size_t i) {
    size_t c = t->carry && t->carry[i] != TEXT_CARRY_UNKNOWN ? t->carry[i] : 0;
    return t->view.paras[i].start - c;
}

/* The next paragraph goes on in this one's last line (a one-run piece). */
bool text_next_joined(const text_page_t *t, size_t i) {
    return i + 1 < t->view.count && t->view.paras[i + 1].joined;
}

/* A paragraph's height before it is laid out: its characters at about
   half the size each (CJK and Hangul at the whole size), over the width. */
static double text_guess_height(app_state_t *app, const text_page_t *t, size_t i) {
    const rubraview_text_para_t *p = &t->view.paras[i];
    double px = text_px(app), line = text_line_h(app);
    double gap = p->gap ? line * 0.6 : 0.0;
    if (!text_wraps(app) || t->lay_width < px) return line + gap;
    double cells = 0.0;
    for (size_t j = p->start; j < p->start + p->len;) {
        uint32_t cp = rubraview_text_next_cp(rubraview_bytes_view(t->view.text, p->start + p->len), &j);
        cells += rubraview_codepoint_is_wide(cp) ? 2.0 : 1.0;
    }
    double lines = ceil(cells * px * 0.5 / t->lay_width);
    return (lines < 1.0 ? 1.0 : lines) * line + gap;
}

void text_reset_heights(app_state_t *app, text_page_t *t) {
    for (size_t i = 0; i < t->view.count; ++i) t->heights[i] = text_guess_height(app, t, i);
    t->tops_dirty = true;
}

void text_tops(text_page_t *t) {
    if (!t->tops_dirty) return;
    double y = 0.0;
    for (size_t i = 0; i < t->view.count; ++i) { t->tops[i] = y; y += t->heights[i]; }
    t->total = y;
    t->tops_dirty = false;
}

size_t text_para_at_y(text_page_t *t, double y) {
    text_tops(t);
    size_t lo = 0, hi = t->view.count ? t->view.count - 1 : 0;
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        if (t->tops[mid] <= y) lo = mid; else hi = mid - 1;
    }
    return lo;
}

double text_scroll_y(text_page_t *t) {
    text_tops(t);
    return t->view.count ? t->tops[t->anchor] + t->anchor_dy : 0.0;
}

double text_scroll_max(text_page_t *t) {
    text_tops(t);
    double m = t->total - t->view_h * 0.5;
    return m > 0.0 ? m : 0.0;
}

void text_scroll_to(text_page_t *t, double y) {
    double max = text_scroll_max(t);
    if (y > max) y = max;
    if (y < 0.0) y = 0.0;
    t->anchor = text_para_at_y(t, y);
    t->anchor_dy = y - t->tops[t->anchor];
}

void text_scroll_by(app_state_t *app, double dy) {
    if (!app->text) return;
    text_scroll_to(app->text, text_scroll_y(app->text) + dy);
}

/* The place kept for this file (§6): where the paragraph at the top began in the file. */
static void text_remember(app_state_t *app) {
    text_page_t *t = app->text;
    if (!t || t->key.size == 0 || t->view.count == 0) return;
    if (rubraview_settings_get(&app->settings, PROVEN_LIT("files"), PROVEN_LIT("reading_history")) < 0.5) return;
    if (recent_kept_out(app, t->key)) return;
    size_t source = t->view.paras[t->anchor].source;
    /* The history keeps the path it is given: a copy that outlives the page. */
    rubraview_history_record(app->arena, &app->history, app_keep(app, t->key), (int32_t)source, (int32_t)t->source_len, (int64_t)time(NULL));
    if (t->enc_by_hand) {
        char key[1100];
        int n = rubraview_fmt(key, sizeof(key), "{}|encoding", PROVEN_ARG(rubraview_bytes_view(t->key.ptr, (int)t->key.size)));
        if (n > 0 && (size_t)n < sizeof(key)) {
            rubraview_history_record(app->arena, &app->history, app_keep(app, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)key, .size = (size_t)n }),
                                     (int32_t)t->enc, 0, (int64_t)time(NULL));
        }
    }
}

void text_close(app_state_t *app) {
    text_page_t *t = app->text;
    if (!t) return;
    text_remember(app);
    text_free_blocks(t);
    rubraview_text_view_free(&t->view);
    rubraview_free(t->blocks);
    rubraview_free(t->carry);
    rubraview_free(t->heights);
    rubraview_free(t->tops);
    rubraview_free(t->source);
    rubraview_free((void *)t->key.ptr);
    rubraview_free(t);
    app->text = NULL;
    if (app->rename_active && app->rename_is_find) rename_end(app);
}

/* The view again after its breaks or leading spaces changed: the same place in the file at the top. */
bool text_rebuild(app_state_t *app) {
    text_page_t *t = app->text;
    size_t source = t->view.count ? t->view.paras[t->anchor].source : 0;
    text_free_blocks(t);
    rubraview_free(t->blocks); rubraview_free(t->heights); rubraview_free(t->tops); rubraview_free(t->carry);
    t->blocks = NULL; t->heights = NULL; t->tops = NULL; t->carry = NULL;
    rubraview_text_view_free(&t->view);
    int breaks = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("text"), PROVEN_LIT("breaks")));
    bool trim = rubraview_settings_get(&app->settings, PROVEN_LIT("text"), PROVEN_LIT("trim_lead")) > 0.5;
    if (breaks < 0 || breaks >= RUBRAVIEW_TEXT_BREAKS_COUNT) breaks = 0;
    bool headings = rubraview_settings_get(&app->settings, PROVEN_LIT("text"), PROVEN_LIT("headings")) > 0.5;
    if (!rubraview_text_view_build_ex(&t->view, rubraview_bytes_view(t->source, t->source_len), (rubraview_text_breaks_t)breaks, trim, headings)) return false;
    t->built_breaks = breaks;
    t->built_trim = trim;
    t->built_headings = headings;
    t->blocks = (rubraview_text_block_t **)rubraview_alloc_zero(t->view.count, sizeof(*t->blocks));
    t->heights = (double *)rubraview_alloc_zero(t->view.count, sizeof(double));
    t->tops = (double *)rubraview_alloc_zero(t->view.count, sizeof(double));
    t->carry = (size_t *)rubraview_alloc(t->view.count * sizeof(size_t));
    if (!t->blocks || !t->heights || !t->tops || !t->carry) return false;
    for (size_t i = 0; i < t->view.count; ++i) t->carry[i] = TEXT_CARRY_UNKNOWN;
    t->lay_width = 0.0;   /* laid out again on the next frame */
    text_reset_heights(app, t);
    t->anchor = rubraview_text_view_para_of_source(&t->view, source);
    t->anchor_dy = 0.0;
    t->selecting = false;
    t->sel_a = t->sel_b = 0;
    t->match = false;
    return true;
}

/* §2: the bytes read in an encoding, made ready to show. */
static bool text_decode(text_page_t *t, proven_mem_view_t bytes_view, rubraview_textenc_t enc, size_t bom) {
    const uint8_t *bytes = (const uint8_t *)bytes_view.ptr;
    size_t size = (size_t)bytes_view.size;
    char *raw = NULL;
    size_t raw_len = 0;
    bytes += bom; size -= bom;
    if (enc == RUBRAVIEW_TEXTENC_UTF8) {
        raw = (char *)rubraview_alloc(size + 1);
        if (raw) { proven_sys_mem_copy(raw, bytes, size); raw[size] = '\0'; raw_len = size; }
    } else if (enc == RUBRAVIEW_TEXTENC_UTF16LE || enc == RUBRAVIEW_TEXTENC_UTF16BE) {
        raw = rubraview_textenc_utf16_to_utf8(rubraview_mem_view(bytes, size), enc == RUBRAVIEW_TEXTENC_UTF16BE, &raw_len);
    } else {
        raw = rubraview_pal_text_decode(rubraview_mem_view(bytes, size), rubraview_textenc_codepage(enc), &raw_len);
    }
    if (!raw) return false;
    char *clean = rubraview_text_clean(rubraview_bytes_view(raw, raw_len), &t->source_len);
    rubraview_free(raw);
    if (!clean) return false;
    rubraview_free(t->source);
    t->source = clean;
    t->enc = enc;
    return true;
}

/* The bytes of page `index`: mapped from the folder, or read out of the archive. */
bool text_with_bytes(app_state_t *app, int32_t index, rubraview_textenc_t want, bool by_hand) {
    text_page_t *t = app->text;
    proven_u8str_view_t path = app->source.pages[index].path;
    rubraview_fs_mapping_t map = {0};
    void *mem = NULL;
    const uint8_t *bytes = NULL;
    size_t size = 0;
    if (text_forced_in_memory(path)) {   /* R398: an archive's entry */
        bytes = g_mem;
        size = g_mem_size;
    } else if (app->source.kind == RUBRAVIEW_PAGE_SOURCE_FOLDER && path.size > 0) {
        if (!rubraview_pal_fs_map(path, &map)) return false;
        if (map.size > TEXT_MAX_BYTES) { rubraview_pal_fs_unmap(&map); osd_say(app, TU8("this text file is over 64 MB: not shown")); return false; }
        bytes = (const uint8_t *)map.data;
        size = (size_t)map.size;
    } else {
        rubraview_page_bytes_t b = page_read_owned(&app->source, &app->source_lock, (size_t)index, &mem);
        if (!b.ok) { rubraview_free(mem); return false; }
        bytes = (const uint8_t *)b.data.ptr;
        size = b.data.size;
    }
    size_t bom = 0;
    char tag[96];
    const char *lang = rubraview_pal_process_ui_language(tag, sizeof(tag)) ? rubraview_lang_pick(tag, LANG_PACKS, 5) : NULL;
    rubraview_textenc_t guessed = rubraview_textenc_guess(rubraview_mem_view(bytes, size), lang, &bom);
    rubraview_textenc_t enc = want != RUBRAVIEW_TEXTENC_AUTO ? want : guessed;
    if (want != RUBRAVIEW_TEXTENC_AUTO && enc != guessed) bom = 0;
    /* A .nfo's art is drawn in DOS's box characters. */
    if (want == RUBRAVIEW_TEXTENC_AUTO && enc == RUBRAVIEW_TEXTENC_CP1252 && rubraview_path_has_ext(path.size ? path : app->source.pages[index].name, ".nfo")) {
        enc = RUBRAVIEW_TEXTENC_CP437;
    }
    /* R398: a file of another kind has zeros that look like UTF-16's: its words are readable as bytes */
    if (want == RUBRAVIEW_TEXTENC_AUTO && bom == 0 && text_forced(path) && (enc == RUBRAVIEW_TEXTENC_UTF16LE || enc == RUBRAVIEW_TEXTENC_UTF16BE))
        enc = RUBRAVIEW_TEXTENC_CP1252;
    bool ok = text_decode(t, rubraview_mem_view(bytes, size), enc, bom);
    if (map.data) rubraview_pal_fs_unmap(&map);
    rubraview_free(mem);
    t->enc_by_hand = by_hand;
    return ok;
}

static void text_open(app_state_t *app, int32_t index) {
    text_page_t *t = (text_page_t *)rubraview_alloc_zero(1, sizeof(*t));
    if (!t) return;
    app->text = t;
    t->page = index;
    proven_u8str_view_t path = app->source.pages[index].path.size > 0 ? app->source.pages[index].path : app->source.pages[index].name;
    proven_u8str_view_t key = app->source.archive_path.size > 0 && app->source.pages[index].path.size == 0
        ? rubraview_path_join(app->arena, app->source.archive_path, app->source.pages[index].name) : path;
    char *k = (char *)rubraview_alloc(key.size + 1);
    if (k) { proven_sys_mem_copy(k, key.ptr, key.size); k[key.size] = '\0'; t->key = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)k, .size = key.size }; }

    /* An encoding chosen by hand for this file, else the setting's, else the guess. */
    rubraview_textenc_t want = RUBRAVIEW_TEXTENC_AUTO;
    bool by_hand = false;
    char hk[1100];
    int hn = rubraview_fmt(hk, sizeof(hk), "{}|encoding", PROVEN_ARG(rubraview_bytes_view(key.ptr, (int)key.size)));
    const rubraview_history_entry_t *chosen = hn > 0 && (size_t)hn < sizeof(hk)
        ? rubraview_history_find(&app->history, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)hk, .size = (size_t)hn }) : NULL;
    if (chosen && chosen->page > 0 && chosen->page < RUBRAVIEW_TEXTENC_COUNT) { want = (rubraview_textenc_t)chosen->page; by_hand = true; }
    else {
        int s = (int)lround(rubraview_settings_get(&app->settings, PROVEN_LIT("text"), PROVEN_LIT("encoding")));
        if (s > 0 && s < RUBRAVIEW_TEXTENC_COUNT) want = (rubraview_textenc_t)s;
    }
    if (!text_with_bytes(app, index, want, by_hand) || !text_rebuild(app)) {
        osd_say(app, TU8("this text file could not be read"));
        text_close(app);
        return;
    }
    /* Where it was left (§6). */
    const rubraview_history_entry_t *was = rubraview_history_find(&app->history, key);
    if (was && was->page > 0 && (size_t)was->total == t->source_len) {
        t->anchor = rubraview_text_view_para_of_source(&t->view, (size_t)was->page);
        osd_say(app, TU8("back where it was left (Home: the start)"));
    }
    update_window_title(app);
    app->needs_relayout = true;
}

/* media_prepare's other half: the text page on screen is the one open. */
void text_prepare(app_state_t *app) {
    int32_t index = current_page_index(app);
    if (app->text && app->text->page == index && index >= 0 && (size_t)index < page_count(app)) {
        /* The same page of the same set: a new set may have a text page at the same place. */
        proven_u8str_view_t path = app->source.pages[index].path.size > 0 ? app->source.pages[index].path : app->source.pages[index].name;
        size_t n = path.size;
        if (app->text->key.size >= n && proven_sys_mem_cmp(app->text->key.ptr + app->text->key.size - n, path.ptr, n) == 0) return;
    }
    text_close(app);
    if (index >= 0 && (size_t)index < page_count(app)) {
        proven_u8str_view_t path = app->source.pages[index].path.size > 0 ? app->source.pages[index].path : app->source.pages[index].name;
        if (is_text_path(path)) text_open(app, index);
    }
    toolbox_refresh(app);
}
