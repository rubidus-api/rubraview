/* RV-376 (R411): what the viewer did to files, undone and redone (fhistory.h). */
#include "rubraview/fhistory.h"

static char *dup_or_null(const char *s) { return s && s[0] ? rubraview_strdup(s) : NULL; }

static void step_free(rubraview_fhist_step_t *s) {
    rubraview_free(s->from);
    rubraview_free(s->to);
    rubraview_free(s->bin);
    s->from = s->to = s->bin = NULL;
}

static void set_text(char **slot, const char *s) {
    char *d = dup_or_null(s);
    if (!d && s && s[0]) return;   /* out of memory: the old text stays, which is still a path */
    rubraview_free(*slot);
    *slot = d;
}

/* An entry let go: its archive's kept file (either one: the earlier, or the later after an undo) is removed. */
static void entry_free(rubraview_fhist_t *h, const rubraview_fhist_fs_t *fs, rubraview_fhist_entry_t *e) {
    for (size_t i = 0; i < e->count; ++i) {
        rubraview_fhist_step_t *s = &e->steps[i];
        if (s->op == RUBRAVIEW_FHIST_ARCHIVE && s->to && s->bytes) {
            if (fs && fs->remove) (void)fs->remove(fs->ctx, s->to);
            h->kept_bytes -= s->bytes <= h->kept_bytes ? s->bytes : h->kept_bytes;
        }
        step_free(s);
    }
    rubraview_free(e->steps);
    *e = (rubraview_fhist_entry_t){ 0 };
}

bool rubraview_fhist_same(const rubraview_fhist_id_t *a, const rubraview_fhist_id_t *b) {
    if (!a || !b || !a->known || !b->known) return false;
    if (a->file && b->file) return a->volume == b->volume && a->file == b->file;
    if (a->folder || b->folder) return a->folder == b->folder;   /* a folder's time moves with what is put in it */
    return a->size == b->size && a->mtime == b->mtime;
}

bool rubraview_fhist_free_name(const rubraview_fhist_fs_t *fs, const char *path, char *out, size_t cap) {
    if (!fs || !path || !out) return false;
    size_t n = 0;
    while (path[n]) n++;
    size_t leaf = n;
    while (leaf > 0 && path[leaf - 1] != '/' && path[leaf - 1] != '\\') leaf--;
    size_t dot = n;
    for (size_t i = n; i > leaf + 1; --i) if (path[i - 1] == '.') { dot = i - 1; break; }
    for (int k = 2; k < 10000; ++k) {
        int w = rubraview_fmt(out, cap, "{} ({}){}", PROVEN_ARG(rubraview_bytes_view(path, (int)dot)), PROVEN_ARG(k),
                              PROVEN_ARG(rubraview_bytes_view(path + dot, (int)(n - dot))));
        if (w <= 0 || (size_t)w >= cap) return false;
        if (!fs->exists(fs->ctx, out)) return true;
    }
    return false;
}

/* What is at `path` still the step's: when the step knows none, its being there is enough. */
static rubraview_fhist_why_t still_there(const rubraview_fhist_fs_t *fs, const char *path, const rubraview_fhist_id_t *id) {
    if (!path || !fs->exists(fs->ctx, path)) return RUBRAVIEW_FHIST_WHY_GONE;
    if (!id->known || !fs->identity) return RUBRAVIEW_FHIST_WHY_NONE;
    rubraview_fhist_id_t now = { 0 };
    if (!fs->identity(fs->ctx, path, &now)) return RUBRAVIEW_FHIST_WHY_GONE;
    return rubraview_fhist_same(id, &now) ? RUBRAVIEW_FHIST_WHY_NONE : RUBRAVIEW_FHIST_WHY_CHANGED;
}

static void note_id(const rubraview_fhist_fs_t *fs, const char *path, rubraview_fhist_id_t *id) {
    rubraview_fhist_id_t now = { 0 };
    if (path && fs->identity && fs->identity(fs->ctx, path, &now)) *id = now;
    else *id = (rubraview_fhist_id_t){ 0 };
}

/* `want` free, or "name (2)" beside it: into `place` (cap 2048). Sets *renamed. */
static bool place_for(const rubraview_fhist_fs_t *fs, const char *want, char *place, size_t cap, bool *renamed) {
    *renamed = false;
    if (!fs->exists(fs->ctx, want)) {
        int w = rubraview_fmt(place, cap, "{}", PROVEN_ARG(want));
        return w > 0 && (size_t)w < cap;
    }
    *renamed = true;
    return rubraview_fhist_free_name(fs, want, place, cap);
}

/* The archive and its kept file change places: `from` gets what `to` held. */
static bool swap(const rubraview_fhist_fs_t *fs, const char *from, const char *to) {
    char tmp[2100];
    int w = rubraview_fmt(tmp, sizeof tmp, "{}.swap", PROVEN_ARG(to));
    if (w <= 0 || (size_t)w >= sizeof tmp) return false;
    if (!fs->move(fs->ctx, from, tmp)) return false;
    if (!fs->move(fs->ctx, to, from)) { (void)fs->move(fs->ctx, tmp, from); return false; }
    if (!fs->move(fs->ctx, tmp, to)) { (void)fs->move(fs->ctx, from, to); (void)fs->move(fs->ctx, tmp, from); return false; }
    return true;
}

static rubraview_fhist_why_t undo_step(rubraview_fhist_t *h, const rubraview_fhist_fs_t *fs, rubraview_fhist_step_t *s) {
    char place[2048], bin[2048];
    bool renamed = false;
    rubraview_fhist_why_t why;
    switch (s->op) {
        case RUBRAVIEW_FHIST_MOVE:
            if ((why = still_there(fs, s->to, &s->id)) != RUBRAVIEW_FHIST_WHY_NONE) return why;
            if (!s->from || !place_for(fs, s->from, place, sizeof place, &renamed)) return RUBRAVIEW_FHIST_WHY_FAILED;
            if (!fs->move(fs->ctx, s->to, place)) return RUBRAVIEW_FHIST_WHY_FAILED;
            if (renamed) set_text(&s->from, place);
            s->renamed = renamed;
            note_id(fs, s->from, &s->id);
            return RUBRAVIEW_FHIST_WHY_NONE;
        case RUBRAVIEW_FHIST_COPY:
        case RUBRAVIEW_FHIST_MADE:
            if ((why = still_there(fs, s->to, &s->id)) != RUBRAVIEW_FHIST_WHY_NONE) return why;
            bin[0] = '\0';
            if (!fs->recycle(fs->ctx, s->to, bin, sizeof bin)) return RUBRAVIEW_FHIST_WHY_FAILED;
            set_text(&s->bin, bin);
            note_id(fs, s->bin, &s->id);
            return RUBRAVIEW_FHIST_WHY_NONE;
        case RUBRAVIEW_FHIST_RECYCLE:
            if (!s->bin) return RUBRAVIEW_FHIST_WHY_NOT_IN_BIN;
            if (still_there(fs, s->bin, &s->id) != RUBRAVIEW_FHIST_WHY_NONE) return RUBRAVIEW_FHIST_WHY_NOT_IN_BIN;
            if (!s->from || !place_for(fs, s->from, place, sizeof place, &renamed)) return RUBRAVIEW_FHIST_WHY_FAILED;
            if (!fs->restore(fs->ctx, s->bin, place)) return RUBRAVIEW_FHIST_WHY_FAILED;
            if (renamed) set_text(&s->from, place);
            s->renamed = renamed;
            set_text(&s->bin, NULL);
            note_id(fs, s->from, &s->id);
            return RUBRAVIEW_FHIST_WHY_NONE;
        case RUBRAVIEW_FHIST_PURGE:
            return RUBRAVIEW_FHIST_WHY_PURGED;
        case RUBRAVIEW_FHIST_NEW_FOLDER:
            if (!s->to || !fs->exists(fs->ctx, s->to)) return RUBRAVIEW_FHIST_WHY_GONE;
            return fs->remove_dir(fs->ctx, s->to) ? RUBRAVIEW_FHIST_WHY_NONE : RUBRAVIEW_FHIST_WHY_NOT_EMPTY;
        case RUBRAVIEW_FHIST_ARCHIVE: {
            if (!h) return RUBRAVIEW_FHIST_WHY_FAILED;   /* RV-378: never in a job */
            if (!s->to || !s->bytes || !fs->exists(fs->ctx, s->to)) return RUBRAVIEW_FHIST_WHY_SNAPSHOT;
            if ((why = still_there(fs, s->from, &s->id)) != RUBRAVIEW_FHIST_WHY_NONE) return why;
            rubraview_fhist_id_t later = { 0 };
            note_id(fs, s->from, &later);
            if (!swap(fs, s->from, s->to)) return RUBRAVIEW_FHIST_WHY_FAILED;
            note_id(fs, s->from, &s->id);
            uint64_t kept = later.known ? later.size : s->bytes;   /* the later file is the one kept now */
            h->kept_bytes = h->kept_bytes - (s->bytes <= h->kept_bytes ? s->bytes : h->kept_bytes) + kept;
            s->bytes = kept ? kept : 1;
            return RUBRAVIEW_FHIST_WHY_NONE;
        }
    }
    return RUBRAVIEW_FHIST_WHY_FAILED;
}

static rubraview_fhist_why_t redo_step(rubraview_fhist_t *h, const rubraview_fhist_fs_t *fs, rubraview_fhist_step_t *s) {
    char place[2048], bin[2048];
    bool renamed = false;
    rubraview_fhist_why_t why;
    switch (s->op) {
        case RUBRAVIEW_FHIST_MOVE:
            if ((why = still_there(fs, s->from, &s->id)) != RUBRAVIEW_FHIST_WHY_NONE) return why;
            if (!s->to || !place_for(fs, s->to, place, sizeof place, &renamed)) return RUBRAVIEW_FHIST_WHY_FAILED;
            if (!fs->move(fs->ctx, s->from, place)) return RUBRAVIEW_FHIST_WHY_FAILED;
            if (renamed) set_text(&s->to, place);
            note_id(fs, s->to, &s->id);
            return RUBRAVIEW_FHIST_WHY_NONE;
        case RUBRAVIEW_FHIST_COPY:
        case RUBRAVIEW_FHIST_MADE:
            if (!s->bin || still_there(fs, s->bin, &s->id) != RUBRAVIEW_FHIST_WHY_NONE) return RUBRAVIEW_FHIST_WHY_NOT_IN_BIN;
            if (!s->to || !place_for(fs, s->to, place, sizeof place, &renamed)) return RUBRAVIEW_FHIST_WHY_FAILED;
            if (!fs->restore(fs->ctx, s->bin, place)) return RUBRAVIEW_FHIST_WHY_FAILED;
            if (renamed) set_text(&s->to, place);
            set_text(&s->bin, NULL);
            note_id(fs, s->to, &s->id);
            return RUBRAVIEW_FHIST_WHY_NONE;
        case RUBRAVIEW_FHIST_RECYCLE:
            if ((why = still_there(fs, s->from, &s->id)) != RUBRAVIEW_FHIST_WHY_NONE) return why;
            bin[0] = '\0';
            if (!fs->recycle(fs->ctx, s->from, bin, sizeof bin)) return RUBRAVIEW_FHIST_WHY_FAILED;
            set_text(&s->bin, bin);   /* empty: deleted for good, its undo will say the bin has it not */
            note_id(fs, s->bin, &s->id);
            return RUBRAVIEW_FHIST_WHY_NONE;
        case RUBRAVIEW_FHIST_PURGE:
            return RUBRAVIEW_FHIST_WHY_PURGED;
        case RUBRAVIEW_FHIST_NEW_FOLDER:
            return s->to && fs->make_dir(fs->ctx, s->to) ? RUBRAVIEW_FHIST_WHY_NONE : RUBRAVIEW_FHIST_WHY_FAILED;
        case RUBRAVIEW_FHIST_ARCHIVE:
            return undo_step(h, fs, s);   /* the same swap, the other way */
    }
    return RUBRAVIEW_FHIST_WHY_FAILED;
}

static void drop_after_cursor(rubraview_fhist_t *h, const rubraview_fhist_fs_t *fs) {
    while (h->count > h->cursor) entry_free(h, fs, &h->entries[--h->count]);
}

static void drop_oldest(rubraview_fhist_t *h, const rubraview_fhist_fs_t *fs) {
    if (h->count == 0) return;
    entry_free(h, fs, &h->entries[0]);
    proven_sys_mem_move(h->entries, h->entries + 1, (h->count - 1) * sizeof *h->entries);
    h->count--;
    if (h->cursor > 0) h->cursor--;
}

bool rubraview_fhist_add(rubraview_fhist_t *h, const rubraview_fhist_fs_t *fs, uint32_t batch, double when, size_t playlist_index,
                         const rubraview_fhist_step_t *step) {
    if (!h || !step) return false;
    rubraview_fhist_entry_t *e = NULL;
    if (batch && h->count > 0 && h->cursor == h->count && h->entries[h->count - 1].batch == batch &&
        h->entries[h->count - 1].state == RUBRAVIEW_FHIST_DONE)
        e = &h->entries[h->count - 1];
    if (!e) {
        drop_after_cursor(h, fs);
        if (h->count >= RUBRAVIEW_FHIST_MAX) drop_oldest(h, fs);
        if (h->count == h->cap) {
            size_t more = h->cap ? h->cap * 2 : 32;
            if (more > RUBRAVIEW_FHIST_MAX) more = RUBRAVIEW_FHIST_MAX;
            rubraview_fhist_entry_t *grown = (rubraview_fhist_entry_t *)rubraview_realloc(
                (proven_mem_mut_t){ .ptr = (proven_byte_t *)h->entries, .size = more * sizeof *grown });
            if (!grown) return false;
            h->entries = grown;
            h->cap = more;
        }
        e = &h->entries[h->count++];
        *e = (rubraview_fhist_entry_t){ .serial = ++h->next_serial, .batch = batch, .when = when, .playlist_index = playlist_index };
        h->cursor = h->count;
    }
    if (e->count == e->cap) {
        size_t more = e->cap ? e->cap * 2 : 4;
        rubraview_fhist_step_t *grown = (rubraview_fhist_step_t *)rubraview_realloc(
            (proven_mem_mut_t){ .ptr = (proven_byte_t *)e->steps, .size = more * sizeof *grown });
        if (!grown) {
            if (e->count == 0) { h->count--; h->cursor = h->count; }
            return false;
        }
        e->steps = grown;
        e->cap = more;
    }
    rubraview_fhist_step_t s = *step;
    s.from = dup_or_null(step->from);
    s.to = dup_or_null(step->to);
    s.bin = dup_or_null(step->bin);
    s.state = step->op == RUBRAVIEW_FHIST_PURGE ? RUBRAVIEW_FHIST_STEP_CANNOT : RUBRAVIEW_FHIST_STEP_DONE;
    s.why = step->op == RUBRAVIEW_FHIST_PURGE ? RUBRAVIEW_FHIST_WHY_PURGED : RUBRAVIEW_FHIST_WHY_NONE;
    s.renamed = false;
    if (s.op == RUBRAVIEW_FHIST_ARCHIVE) {
        if (!s.bytes) s.bytes = 1;   /* an empty archive's kept file is still one to remove */
        h->kept_bytes += s.bytes;
    }
    e->steps[e->count++] = s;
    return true;
}

uint64_t rubraview_fhist_budget(uint64_t setting_mb, bool have_free, uint64_t free_bytes) {
    uint64_t budget = (setting_mb < RUBRAVIEW_FHIST_BUDGET_MAX_MB ? setting_mb : RUBRAVIEW_FHIST_BUDGET_MAX_MB) << 20;
    if (have_free && free_bytes / 10 < budget) budget = free_bytes / 10;
    return budget;
}

void rubraview_fhist_trim(rubraview_fhist_t *h, const rubraview_fhist_fs_t *fs, uint64_t budget) {
    if (!h) return;
    for (size_t i = 0; i < h->count && h->kept_bytes > budget; ++i) {
        rubraview_fhist_entry_t *e = &h->entries[i];
        for (size_t k = 0; k < e->count && h->kept_bytes > budget; ++k) {
            rubraview_fhist_step_t *s = &e->steps[k];
            if (s->op != RUBRAVIEW_FHIST_ARCHIVE || !s->bytes) continue;
            if (s->to && fs && fs->remove) (void)fs->remove(fs->ctx, s->to);
            h->kept_bytes -= s->bytes <= h->kept_bytes ? s->bytes : h->kept_bytes;
            s->bytes = 0;
            s->state = RUBRAVIEW_FHIST_STEP_CANNOT;
            s->why = RUBRAVIEW_FHIST_WHY_SNAPSHOT;
        }
    }
}

void rubraview_fhist_clear(rubraview_fhist_t *h, const rubraview_fhist_fs_t *fs) {
    if (!h) return;
    for (size_t i = 0; i < h->count; ++i) entry_free(h, fs, &h->entries[i]);
    rubraview_free(h->entries);
    uint32_t serial = h->next_serial;
    *h = (rubraview_fhist_t){ .next_serial = serial };
}

static rubraview_fhist_result_t verdict(const rubraview_fhist_report_t *r) {
    if (r->done && !r->failed) return RUBRAVIEW_FHIST_ALL;
    return r->done ? RUBRAVIEW_FHIST_SOME : RUBRAVIEW_FHIST_NONE;
}

static void fail(rubraview_fhist_report_t *r, const rubraview_fhist_entry_t *e, rubraview_fhist_step_t *s, rubraview_fhist_why_t why) {
    if (s->sidecar) return;
    r->failed++;
    if (r->why == RUBRAVIEW_FHIST_WHY_NONE) {
        r->why = why;
        r->why_path = s->from ? s->from : s->to;
        r->why_step = (size_t)(s - e->steps);
    }
}

/* One entry gone over, undone or redone (`h` NULL in a job: an archive step refused); the entry's state set. */
static rubraview_fhist_result_t run_entry(rubraview_fhist_t *h, rubraview_fhist_entry_t *e, bool redo, const rubraview_fhist_fs_t *fs,
                                          rubraview_fhist_report_t *r, _Atomic size_t *at) {
    *r = (rubraview_fhist_report_t){ .entry = e, .why_step = SIZE_MAX };
    if (at) atomic_store(at, 0);
    if (!redo) {
        for (size_t i = e->count; i-- > 0;) {
            rubraview_fhist_step_t *s = &e->steps[i];
            if (at) atomic_fetch_add(at, 1);
            if (s->state == RUBRAVIEW_FHIST_STEP_CANNOT) { fail(r, e, s, s->why); continue; }
            if (s->state != RUBRAVIEW_FHIST_STEP_DONE) continue;
            rubraview_fhist_why_t why = undo_step(h, fs, s);
            if (why == RUBRAVIEW_FHIST_WHY_NONE) {
                s->state = RUBRAVIEW_FHIST_STEP_UNDONE;
                if (!s->sidecar) { r->done++; r->renamed += s->renamed ? 1u : 0u; }
            } else {
                s->state = RUBRAVIEW_FHIST_STEP_CANNOT;
                s->why = why;
                fail(r, e, s, why);
            }
        }
        rubraview_fhist_result_t v = verdict(r);
        e->state = v == RUBRAVIEW_FHIST_ALL ? RUBRAVIEW_FHIST_UNDONE : v == RUBRAVIEW_FHIST_SOME ? RUBRAVIEW_FHIST_PARTLY : RUBRAVIEW_FHIST_PASSED;
        return v;
    }
    for (size_t i = 0; i < e->count; ++i) {
        rubraview_fhist_step_t *s = &e->steps[i];
        if (at) atomic_fetch_add(at, 1);
        if (s->state != RUBRAVIEW_FHIST_STEP_UNDONE) continue;   /* what was never undone stays as it is */
        rubraview_fhist_why_t why = redo_step(h, fs, s);
        if (why == RUBRAVIEW_FHIST_WHY_NONE) {
            s->state = RUBRAVIEW_FHIST_STEP_DONE;
            if (!s->sidecar) r->done++;
        } else {
            s->state = RUBRAVIEW_FHIST_STEP_CANNOT;
            s->why = why;
            fail(r, e, s, why);
        }
    }
    e->state = RUBRAVIEW_FHIST_DONE;
    return verdict(r);
}

const rubraview_fhist_entry_t *rubraview_fhist_next(const rubraview_fhist_t *h, bool redo) {
    if (!h) return NULL;
    if (redo) return h->cursor < h->count ? &h->entries[h->cursor] : NULL;
    return h->cursor ? &h->entries[h->cursor - 1] : NULL;
}

bool rubraview_fhist_for_job(const rubraview_fhist_entry_t *e) {
    if (!e || e->count <= RUBRAVIEW_FHIST_JOB_STEPS) return false;
    for (size_t i = 0; i < e->count; ++i) if (e->steps[i].op == RUBRAVIEW_FHIST_ARCHIVE) return false;
    return true;
}

rubraview_fhist_entry_t *rubraview_fhist_begin(rubraview_fhist_t *h, bool redo) {
    rubraview_fhist_entry_t *e = (rubraview_fhist_entry_t *)rubraview_fhist_next(h, redo);
    if (!e) return NULL;
    if (redo) { h->cursor++; e->state = RUBRAVIEW_FHIST_DONE; }
    else { h->cursor--; e->state = RUBRAVIEW_FHIST_UNDONE; }   /* the press used up, whatever comes of it */
    return e;
}

rubraview_fhist_result_t rubraview_fhist_run(rubraview_fhist_entry_t *e, bool redo, const rubraview_fhist_fs_t *fs,
                                             rubraview_fhist_report_t *out, _Atomic size_t *at) {
    rubraview_fhist_report_t r = { .why_step = SIZE_MAX };
    if (out) *out = r;
    if (!e || !fs) return RUBRAVIEW_FHIST_NOTHING;
    rubraview_fhist_result_t v = run_entry(NULL, e, redo, fs, &r, at);
    if (out) *out = r;
    return v;
}

rubraview_fhist_result_t rubraview_fhist_undo(rubraview_fhist_t *h, const rubraview_fhist_fs_t *fs, rubraview_fhist_report_t *out) {
    rubraview_fhist_report_t r = { .why_step = SIZE_MAX };
    if (out) *out = r;
    if (!h || !fs || h->cursor == 0) return RUBRAVIEW_FHIST_NOTHING;
    rubraview_fhist_entry_t *e = &h->entries[h->cursor - 1];
    rubraview_fhist_result_t v = run_entry(h, e, false, fs, &r, NULL);
    h->cursor--;   /* the owner's rule: the press is used up, whatever came of it */
    if (out) *out = r;
    return v;
}

rubraview_fhist_result_t rubraview_fhist_redo(rubraview_fhist_t *h, const rubraview_fhist_fs_t *fs, rubraview_fhist_report_t *out) {
    rubraview_fhist_report_t r = { .why_step = SIZE_MAX };
    if (out) *out = r;
    if (!h || !fs || h->cursor >= h->count) return RUBRAVIEW_FHIST_NOTHING;
    rubraview_fhist_entry_t *e = &h->entries[h->cursor];
    rubraview_fhist_result_t v = run_entry(h, e, true, fs, &r, NULL);
    h->cursor++;
    if (out) *out = r;
    return v;
}

rubraview_fhist_entry_t *rubraview_fhist_find(rubraview_fhist_t *h, uint32_t serial) {
    for (size_t i = 0; h && i < h->count; ++i) if (h->entries[i].serial == serial) return &h->entries[i];
    return NULL;
}

bool rubraview_fhist_settle(rubraview_fhist_t *h, uint32_t serial, const rubraview_fhist_entry_t *from) {
    rubraview_fhist_entry_t *e = rubraview_fhist_find(h, serial);
    if (!e || !from || from->count != e->count) return false;
    for (size_t i = 0; i < e->count; ++i) if (e->steps[i].op != from->steps[i].op) return false;
    for (size_t i = 0; i < e->count; ++i) {
        rubraview_fhist_step_t *s = &e->steps[i];
        const rubraview_fhist_step_t *f = &from->steps[i];
        set_text(&s->from, f->from);
        set_text(&s->to, f->to);
        set_text(&s->bin, f->bin);
        s->id = f->id;
        s->state = f->state;
        s->why = f->why;
        s->renamed = f->renamed;
    }
    e->state = from->state;
    return true;
}

bool rubraview_fhist_entry_append(rubraview_fhist_entry_t *e, const rubraview_fhist_step_t *s) {
    if (!e || !s) return false;
    if (e->count == e->cap) {
        size_t more = e->cap ? e->cap * 2 : 64;
        rubraview_fhist_step_t *grown = (rubraview_fhist_step_t *)rubraview_realloc(
            (proven_mem_mut_t){ .ptr = (proven_byte_t *)e->steps, .size = more * sizeof *grown });
        if (!grown) return false;
        e->steps = grown;
        e->cap = more;
    }
    rubraview_fhist_step_t c = *s;
    c.from = dup_or_null(s->from);
    c.to = dup_or_null(s->to);
    c.bin = dup_or_null(s->bin);
    if ((s->from && s->from[0] && !c.from) || (s->to && s->to[0] && !c.to) || (s->bin && s->bin[0] && !c.bin)) { step_free(&c); return false; }
    e->steps[e->count++] = c;
    return true;
}

void rubraview_fhist_entry_free(rubraview_fhist_entry_t *e) {
    if (!e) return;
    for (size_t i = 0; i < e->count; ++i) step_free(&e->steps[i]);
    rubraview_free(e->steps);
    *e = (rubraview_fhist_entry_t){ 0 };
}

/* ---- RV-378 (R411.14): the kept files' record ---- */

static bool kept_step(const rubraview_fhist_step_t *s) { return s->op == RUBRAVIEW_FHIST_ARCHIVE && s->to && s->bytes; }

size_t rubraview_fhist_kept_count(const rubraview_fhist_t *h) {
    size_t n = 0;
    for (size_t i = 0; h && i < h->count; ++i)
        for (size_t k = 0; k < h->entries[i].count; ++k) n += kept_step(&h->entries[i].steps[k]) ? 1u : 0u;
    return n;
}

size_t rubraview_fhist_kept_text(const rubraview_fhist_t *h, uint32_t pid, uint64_t started, char *out, size_t cap) {
    if (rubraview_fhist_kept_count(h) == 0) return 0;
    char line[2200];
    size_t len = 0;
    int w = rubraview_fmt(line, sizeof line, "pid={}\nstarted={}\n", PROVEN_ARG(pid), PROVEN_ARG(started));
    if (w <= 0) return 0;
    if (out && (size_t)w < cap) proven_sys_mem_copy(out, line, (size_t)w);
    len = (size_t)w;
    for (size_t i = 0; i < h->count; ++i) {
        for (size_t k = 0; k < h->entries[i].count; ++k) {
            const rubraview_fhist_step_t *s = &h->entries[i].steps[k];
            if (!kept_step(s)) continue;
            w = rubraview_fmt(line, sizeof line, "kept={}\n", PROVEN_ARG(s->to));
            if (w <= 0 || (size_t)w >= sizeof line) continue;
            if (out && len + (size_t)w < cap) proven_sys_mem_copy(out + len, line, (size_t)w);
            len += (size_t)w;
        }
    }
    if (out && cap) out[len < cap ? len : cap - 1] = '\0';
    return len;
}

/* The line at `*at` (without its break), `*at` moved past it; false at the end. */
static bool next_line(proven_u8str_view_t text, size_t *at, proven_u8str_view_t *line) {
    if (*at >= text.size) return false;
    size_t b = *at, e = b;
    while (e < text.size && text.ptr[e] != '\n') e++;
    *at = e < text.size ? e + 1 : e;
    while (e > b && text.ptr[e - 1] == '\r') e--;
    *line = (proven_u8str_view_t){ .ptr = text.ptr + b, .size = e - b };
    return true;
}

static bool starts(proven_u8str_view_t s, const char *key, proven_u8str_view_t *rest) {
    size_t n = proven_cstr_len(key);
    if (s.size < n) return false;
    for (size_t i = 0; i < n; ++i) if (s.ptr[i] != (proven_byte_t)key[i]) return false;
    *rest = (proven_u8str_view_t){ .ptr = s.ptr + n, .size = s.size - n };
    return true;
}

static bool number_of(proven_u8str_view_t s, uint64_t *v) {
    if (s.size == 0 || s.size > 20) return false;
    uint64_t n = 0;
    for (size_t i = 0; i < s.size; ++i) {
        if (s.ptr[i] < '0' || s.ptr[i] > '9') return false;
        uint64_t d = (uint64_t)(s.ptr[i] - '0');
        if (n > (UINT64_MAX - d) / 10) return false;
        n = n * 10 + d;
    }
    *v = n;
    return true;
}

bool rubraview_fhist_kept_owner(proven_u8str_view_t text, uint32_t *pid, uint64_t *started) {
    size_t at = 0;
    proven_u8str_view_t line, rest;
    bool have_pid = false;
    uint64_t p = 0, s = 0;
    while (next_line(text, &at, &line)) {
        if (starts(line, "pid=", &rest)) have_pid = number_of(rest, &p) && p > 0 && p <= UINT32_MAX;
        else if (starts(line, "started=", &rest)) (void)number_of(rest, &s);
    }
    if (!have_pid) return false;
    if (pid) *pid = (uint32_t)p;
    if (started) *started = s;
    return true;
}

bool rubraview_fhist_kept_next(proven_u8str_view_t text, size_t *at, proven_u8str_view_t *path) {
    proven_u8str_view_t line, rest;
    while (at && next_line(text, at, &line)) {
        if (starts(line, "kept=", &rest) && rest.size > 0) { if (path) *path = rest; return true; }
    }
    return false;
}

bool rubraview_fhist_kept_name_ok(proven_u8str_view_t path) {
    size_t n = path.size, d = n;
    while (d > 0 && path.ptr[d - 1] >= '0' && path.ptr[d - 1] <= '9') d--;
    if (d == n || n - d > 10) return false;   /* no number, or one no serial reaches */
    static const char tail[] = ".rvold.";
    size_t t = sizeof tail - 1;
    if (d < t + 1) return false;   /* a name before it */
    for (size_t i = 0; i < t; ++i) if (path.ptr[d - t + i] != (proven_byte_t)tail[i]) return false;
    proven_byte_t before = path.ptr[d - t - 1];
    return before != '/' && before != '\\';
}
