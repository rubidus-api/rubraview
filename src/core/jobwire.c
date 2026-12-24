/* RV-289: the file job's pipe, written and read (include/rubraview/jobwire.h). */
#include "rubraview/jobwire.h"

/* ---- writing ---- */

static bool grow(rubraview_jobwire_out_t *out, size_t more) {
    if (out->failed) return false;
    if (more > RUBRAVIEW_JOBWIRE_MAX || out->len > SIZE_MAX - more) { out->failed = true; return false; }
    size_t need = out->len + more;
    if (need <= out->cap) return true;
    size_t cap = out->cap ? out->cap : 256;
    while (cap < need) {
        if (cap > SIZE_MAX / 2) { out->failed = true; return false; }
        cap *= 2;
    }
    uint8_t *bigger = (uint8_t *)rubraview_realloc((proven_mem_mut_t){ .ptr = (proven_byte_t *)out->data, .size = cap });
    if (!bigger) { out->failed = true; return false; }
    out->data = bigger;
    out->cap = cap;
    return true;
}

static void put_le(rubraview_jobwire_out_t *out, uint64_t v, size_t bytes) {
    if (!grow(out, bytes)) return;
    for (size_t i = 0; i < bytes; ++i) out->data[out->len++] = (uint8_t)(v >> (8 * i));
}

void rubraview_jobwire_begin(rubraview_jobwire_out_t *out, uint8_t type) {
    if (!out) return;
    out->start = out->len;
    put_le(out, 0, 4);   /* the length, written by finish */
    put_le(out, type, 1);
}

void rubraview_jobwire_put_u8(rubraview_jobwire_out_t *out, uint8_t v) { if (out) put_le(out, v, 1); }
void rubraview_jobwire_put_u32(rubraview_jobwire_out_t *out, uint32_t v) { if (out) put_le(out, v, 4); }
void rubraview_jobwire_put_u64(rubraview_jobwire_out_t *out, uint64_t v) { if (out) put_le(out, v, 8); }
void rubraview_jobwire_put_i32(rubraview_jobwire_out_t *out, int32_t v) { if (out) put_le(out, (uint32_t)v, 4); }
void rubraview_jobwire_put_i64(rubraview_jobwire_out_t *out, int64_t v) { if (out) put_le(out, (uint64_t)v, 8); }

void rubraview_jobwire_put_str(rubraview_jobwire_out_t *out, proven_u8str_view_t s) {
    if (!out) return;
    if (s.size > RUBRAVIEW_JOBWIRE_MAX) { out->failed = true; return; }
    put_le(out, (uint32_t)s.size, 4);
    if (s.size == 0 || !grow(out, s.size)) return;
    proven_sys_mem_copy(out->data + out->len, s.ptr, s.size);
    out->len += s.size;
}

bool rubraview_jobwire_finish(rubraview_jobwire_out_t *out) {
    if (!out) return false;
    size_t body = out->len >= out->start + 4 ? out->len - out->start - 4 : 0;
    if (out->failed || body == 0 || body > RUBRAVIEW_JOBWIRE_MAX) {   /* taken back whole */
        out->len = out->start;
        out->failed = false;
        return false;
    }
    for (size_t i = 0; i < 4; ++i) out->data[out->start + i] = (uint8_t)(body >> (8 * i));
    out->start = out->len;
    return true;
}

void rubraview_jobwire_out_drop(rubraview_jobwire_out_t *out, size_t n) {
    if (!out || n == 0) return;
    if (n >= out->len) { out->len = 0; out->start = 0; return; }
    proven_sys_mem_move(out->data, out->data + n, out->len - n);
    out->len -= n;
    out->start = out->start > n ? out->start - n : 0;
}

void rubraview_jobwire_out_free(rubraview_jobwire_out_t *out) {
    if (!out) return;
    rubraview_free(out->data);
    *out = (rubraview_jobwire_out_t){0};
}

/* ---- reading ---- */

static uint64_t le(const uint8_t *p, size_t bytes) {
    uint64_t v = 0;
    for (size_t i = 0; i < bytes; ++i) v |= (uint64_t)p[i] << (8 * i);
    return v;
}

int rubraview_jobwire_take(const uint8_t *data, size_t len, rubraview_jobwire_msg_t *msg, size_t *used) {
    if (!data || len < 4) return 0;
    uint64_t body = le(data, 4);
    if (body == 0 || body > RUBRAVIEW_JOBWIRE_MAX) return -1;
    if (len - 4 < body) return 0;
    if (msg) *msg = (rubraview_jobwire_msg_t){ .type = data[4], .p = data + 5, .left = (size_t)body - 1 };
    if (used) *used = 4 + (size_t)body;
    return 1;
}

static uint64_t get_le(rubraview_jobwire_msg_t *msg, size_t bytes) {
    if (!msg || msg->bad || msg->left < bytes) { if (msg) msg->bad = true; return 0; }
    uint64_t v = le(msg->p, bytes);
    msg->p += bytes;
    msg->left -= bytes;
    return v;
}

uint8_t  rubraview_jobwire_get_u8(rubraview_jobwire_msg_t *msg)  { return (uint8_t)get_le(msg, 1); }
uint32_t rubraview_jobwire_get_u32(rubraview_jobwire_msg_t *msg) { return (uint32_t)get_le(msg, 4); }
uint64_t rubraview_jobwire_get_u64(rubraview_jobwire_msg_t *msg) { return get_le(msg, 8); }
int32_t  rubraview_jobwire_get_i32(rubraview_jobwire_msg_t *msg) { return (int32_t)(uint32_t)get_le(msg, 4); }
int64_t  rubraview_jobwire_get_i64(rubraview_jobwire_msg_t *msg) { return (int64_t)get_le(msg, 8); }

proven_u8str_view_t rubraview_jobwire_get_str(rubraview_jobwire_msg_t *msg) {
    uint32_t n = rubraview_jobwire_get_u32(msg);
    if (!msg || msg->bad || msg->left < n) { if (msg) msg->bad = true; return (proven_u8str_view_t){0}; }
    proven_u8str_view_t s = { .ptr = (const proven_byte_t *)msg->p, .size = n };
    msg->p += n;
    msg->left -= n;
    return s;
}

bool rubraview_jobwire_done(const rubraview_jobwire_msg_t *msg) { return msg && !msg->bad && msg->left == 0; }

/* ---- the messages ---- */

void rubraview_jobwire_put_start(rubraview_jobwire_out_t *out, const rubraview_jobwire_start_t *s,
                                 const proven_u8str_view_t *sources, size_t count) {
    if (!out || !s || count > UINT32_MAX) return;
    rubraview_jobwire_begin(out, RUBRAVIEW_JOBWIRE_START);
    rubraview_jobwire_put_u8(out, (uint8_t)((s->moving ? 1u : 0u) | (s->quiet ? 2u : 0u) | (s->close_when_done ? 4u : 0u)));
    rubraview_jobwire_put_str(out, s->dir);
    rubraview_jobwire_put_i32(out, s->basket);
    rubraview_jobwire_put_u8(out, s->from_cut);
    rubraview_jobwire_put_i32(out, s->viewer_page);
    rubraview_jobwire_put_str(out, s->viewer_path);
    rubraview_jobwire_put_str(out, s->temp_dir);
    rubraview_jobwire_put_u8(out, s->same_recycles_copy);
    rubraview_jobwire_put_str(out, s->lang_file);
    rubraview_jobwire_put_str(out, s->ui_font);
    rubraview_jobwire_put_str(out, s->journal_dir);
    rubraview_jobwire_put_u32(out, s->close_after);
    rubraview_jobwire_put_u32(out, (uint32_t)count);
    for (size_t i = 0; i < count; ++i) rubraview_jobwire_put_str(out, sources[i]);
    (void)rubraview_jobwire_finish(out);
}

void rubraview_jobwire_get_start(rubraview_jobwire_msg_t *msg, rubraview_jobwire_start_t *s) {
    if (!s) return;
    uint8_t m = rubraview_jobwire_get_u8(msg);
    s->moving = (m & 1u) != 0;
    s->quiet = (m & 2u) != 0;
    s->close_when_done = (m & 4u) != 0;
    s->dir = rubraview_jobwire_get_str(msg);
    s->basket = rubraview_jobwire_get_i32(msg);
    s->from_cut = rubraview_jobwire_get_u8(msg) != 0;
    s->viewer_page = rubraview_jobwire_get_i32(msg);
    s->viewer_path = rubraview_jobwire_get_str(msg);
    s->temp_dir = rubraview_jobwire_get_str(msg);
    s->same_recycles_copy = rubraview_jobwire_get_u8(msg) != 0;
    s->lang_file = rubraview_jobwire_get_str(msg);
    s->ui_font = rubraview_jobwire_get_str(msg);
    s->journal_dir = rubraview_jobwire_get_str(msg);
    s->close_after = rubraview_jobwire_get_u32(msg);
    s->count = rubraview_jobwire_get_u32(msg);
}

void rubraview_jobwire_put_progress(rubraview_jobwire_out_t *out, const rubraview_jobwire_progress_t *p) {
    if (!out || !p) return;
    rubraview_jobwire_begin(out, RUBRAVIEW_JOBWIRE_PROGRESS);
    const uint64_t v[7] = { p->total, p->done, p->failed, p->skipped, p->bytes_total, p->bytes_done, p->clashes };
    for (size_t i = 0; i < 7; ++i) rubraview_jobwire_put_u64(out, v[i]);
    (void)rubraview_jobwire_finish(out);
}

void rubraview_jobwire_get_progress(rubraview_jobwire_msg_t *msg, rubraview_jobwire_progress_t *p) {
    if (!p) return;
    p->total = rubraview_jobwire_get_u64(msg);
    p->done = rubraview_jobwire_get_u64(msg);
    p->failed = rubraview_jobwire_get_u64(msg);
    p->skipped = rubraview_jobwire_get_u64(msg);
    p->bytes_total = rubraview_jobwire_get_u64(msg);
    p->bytes_done = rubraview_jobwire_get_u64(msg);
    p->clashes = rubraview_jobwire_get_u64(msg);
}

void rubraview_jobwire_put_item(rubraview_jobwire_out_t *out, const rubraview_jobwire_item_t *it) {
    if (!out || !it) return;
    rubraview_jobwire_put_str(out, it->source);
    rubraview_jobwire_put_str(out, it->target);
    rubraview_jobwire_put_str(out, it->why);
    rubraview_jobwire_put_u8(out, it->did);
    rubraview_jobwire_put_u8(out, it->state);
    rubraview_jobwire_put_u8(out, it->overwrote);
    rubraview_jobwire_put_u8(out, it->gone_for_good);
    rubraview_jobwire_put_i32(out, it->parent);
}

void rubraview_jobwire_get_item(rubraview_jobwire_msg_t *msg, rubraview_jobwire_item_t *it) {
    if (!it) return;
    it->source = rubraview_jobwire_get_str(msg);
    it->target = rubraview_jobwire_get_str(msg);
    it->why = rubraview_jobwire_get_str(msg);
    it->did = rubraview_jobwire_get_u8(msg);
    it->state = rubraview_jobwire_get_u8(msg);
    it->overwrote = rubraview_jobwire_get_u8(msg) != 0;
    it->gone_for_good = rubraview_jobwire_get_u8(msg) != 0;
    it->parent = rubraview_jobwire_get_i32(msg);
}

void rubraview_jobwire_put_end(rubraview_jobwire_out_t *out, const rubraview_jobwire_end_t *e) {
    if (!out || !e) return;
    rubraview_jobwire_begin(out, RUBRAVIEW_JOBWIRE_END);
    rubraview_jobwire_put_u8(out, e->moving);
    rubraview_jobwire_put_u64(out, e->skipped);
    rubraview_jobwire_put_u64(out, e->failed);
    rubraview_jobwire_put_u8(out, e->stopped);
    (void)rubraview_jobwire_finish(out);
}

void rubraview_jobwire_get_end(rubraview_jobwire_msg_t *msg, rubraview_jobwire_end_t *e) {
    if (!e) return;
    e->moving = rubraview_jobwire_get_u8(msg) != 0;
    e->skipped = rubraview_jobwire_get_u64(msg);
    e->failed = rubraview_jobwire_get_u64(msg);
    e->stopped = rubraview_jobwire_get_u8(msg) != 0;
}

void rubraview_jobwire_put_row(rubraview_jobwire_out_t *out, const rubraview_jobwire_row_t *r) {
    if (!out || !r) return;
    rubraview_jobwire_put_u32(out, r->owner);
    rubraview_jobwire_put_u64(out, r->index);
    rubraview_jobwire_put_str(out, r->source);
    rubraview_jobwire_put_str(out, r->target);
    rubraview_jobwire_put_u64(out, r->ssize);
    rubraview_jobwire_put_u64(out, r->tsize);
    rubraview_jobwire_put_i64(out, r->smtime);
    rubraview_jobwire_put_i64(out, r->tmtime);
}

void rubraview_jobwire_get_row(rubraview_jobwire_msg_t *msg, rubraview_jobwire_row_t *r) {
    if (!r) return;
    r->owner = rubraview_jobwire_get_u32(msg);
    r->index = rubraview_jobwire_get_u64(msg);
    r->source = rubraview_jobwire_get_str(msg);
    r->target = rubraview_jobwire_get_str(msg);
    r->ssize = rubraview_jobwire_get_u64(msg);
    r->tsize = rubraview_jobwire_get_u64(msg);
    r->smtime = rubraview_jobwire_get_i64(msg);
    r->tmtime = rubraview_jobwire_get_i64(msg);
}

void rubraview_jobwire_put_answer(rubraview_jobwire_out_t *out, const rubraview_jobwire_answer_t *a) {
    if (!out || !a) return;
    rubraview_jobwire_begin(out, RUBRAVIEW_JOBWIRE_ANSWER);
    rubraview_jobwire_put_u32(out, a->owner);
    rubraview_jobwire_put_u64(out, a->index);
    rubraview_jobwire_put_u8(out, a->all);
    rubraview_jobwire_put_u8(out, a->answer);
    (void)rubraview_jobwire_finish(out);
}

void rubraview_jobwire_get_answer(rubraview_jobwire_msg_t *msg, rubraview_jobwire_answer_t *a) {
    if (!a) return;
    a->owner = rubraview_jobwire_get_u32(msg);
    a->index = rubraview_jobwire_get_u64(msg);
    a->all = rubraview_jobwire_get_u8(msg) != 0;
    a->answer = rubraview_jobwire_get_u8(msg);
}

/* ---- RV-292: an extraction or a compression ---- */

void rubraview_jobwire_put_archive(rubraview_jobwire_out_t *out, const rubraview_jobwire_archive_t *a, const proven_u8str_view_t *names,
                                   const size_t *only, const uint8_t *rules) {
    if (!out || !a) return;
    rubraview_jobwire_begin(out, RUBRAVIEW_JOBWIRE_ARCHIVE);
    rubraview_jobwire_put_u8(out, a->kind);
    rubraview_jobwire_put_u8(out, (uint8_t)((a->quiet ? 1u : 0u) | (a->step ? 2u : 0u) | (a->close_when_done ? 4u : 0u)));
    rubraview_jobwire_put_str(out, a->journal_dir);
    rubraview_jobwire_put_str(out, a->lang_file);
    rubraview_jobwire_put_str(out, a->ui_font);
    rubraview_jobwire_put_u32(out, a->count);
    rubraview_jobwire_put_str(out, a->dest);
    rubraview_jobwire_put_u8(out, a->mode);
    rubraview_jobwire_put_u32(out, a->only_count);
    rubraview_jobwire_put_str(out, a->inner);
    rubraview_jobwire_put_u32(out, a->rules_count);
    rubraview_jobwire_put_i32(out, a->codepage);
    rubraview_jobwire_put_str(out, a->output);
    rubraview_jobwire_put_u8(out, a->format);
    rubraview_jobwire_put_u8(out, a->method);
    rubraview_jobwire_put_i32(out, a->level);
    rubraview_jobwire_put_u8(out, a->solid_off);
    rubraview_jobwire_put_u8(out, a->names_hidden);
    rubraview_jobwire_put_u64(out, a->volume_bytes);
    rubraview_jobwire_put_str(out, a->password);
    rubraview_jobwire_put_u32(out, a->close_after);
    for (uint32_t i = 0; names && i < a->count; ++i) rubraview_jobwire_put_str(out, names[i]);
    for (uint32_t i = 0; only && i < a->only_count; ++i) rubraview_jobwire_put_u64(out, only[i]);
    for (uint32_t i = 0; rules && i < a->rules_count; ++i) rubraview_jobwire_put_u8(out, rules[i]);
    (void)rubraview_jobwire_finish(out);
}

void rubraview_jobwire_get_archive(rubraview_jobwire_msg_t *msg, rubraview_jobwire_archive_t *a) {
    if (!a) return;
    a->kind = rubraview_jobwire_get_u8(msg);
    uint8_t q = rubraview_jobwire_get_u8(msg);
    a->quiet = (q & 1u) != 0;
    a->step = (q & 2u) != 0;
    a->close_when_done = (q & 4u) != 0;
    a->journal_dir = rubraview_jobwire_get_str(msg);
    a->lang_file = rubraview_jobwire_get_str(msg);
    a->ui_font = rubraview_jobwire_get_str(msg);
    a->count = rubraview_jobwire_get_u32(msg);
    a->dest = rubraview_jobwire_get_str(msg);
    a->mode = rubraview_jobwire_get_u8(msg);
    a->only_count = rubraview_jobwire_get_u32(msg);
    a->inner = rubraview_jobwire_get_str(msg);
    a->rules_count = rubraview_jobwire_get_u32(msg);
    a->codepage = rubraview_jobwire_get_i32(msg);
    a->output = rubraview_jobwire_get_str(msg);
    a->format = rubraview_jobwire_get_u8(msg);
    a->method = rubraview_jobwire_get_u8(msg);
    a->level = rubraview_jobwire_get_i32(msg);
    a->solid_off = rubraview_jobwire_get_u8(msg) != 0;
    a->names_hidden = rubraview_jobwire_get_u8(msg) != 0;
    a->volume_bytes = rubraview_jobwire_get_u64(msg);
    a->password = rubraview_jobwire_get_str(msg);
    a->close_after = rubraview_jobwire_get_u32(msg);
}

void rubraview_jobwire_begin_archive_done(rubraview_jobwire_out_t *out, const rubraview_jobwire_archive_done_t *d) {
    if (!out || !d) return;
    rubraview_jobwire_begin(out, RUBRAVIEW_JOBWIRE_ARCHIVE_DONE);
    rubraview_jobwire_put_u8(out, d->result);
    rubraview_jobwire_put_u32(out, d->written);
    rubraview_jobwire_put_u32(out, d->skipped);
    rubraview_jobwire_put_u32(out, d->failed);
    rubraview_jobwire_put_u32(out, d->at);
    rubraview_jobwire_put_str(out, d->root);
    rubraview_jobwire_put_str(out, d->why);
    rubraview_jobwire_put_str(out, d->made);
    rubraview_jobwire_put_str(out, d->set_name);
    rubraview_jobwire_put_u32(out, d->files);
    rubraview_jobwire_put_u32(out, d->folders);
    rubraview_jobwire_put_u8(out, d->older_parts);
    rubraview_jobwire_put_u32(out, d->parked);
}

void rubraview_jobwire_get_archive_done(rubraview_jobwire_msg_t *msg, rubraview_jobwire_archive_done_t *d) {
    if (!d) return;
    d->result = rubraview_jobwire_get_u8(msg);
    d->written = rubraview_jobwire_get_u32(msg);
    d->skipped = rubraview_jobwire_get_u32(msg);
    d->failed = rubraview_jobwire_get_u32(msg);
    d->at = rubraview_jobwire_get_u32(msg);
    d->root = rubraview_jobwire_get_str(msg);
    d->why = rubraview_jobwire_get_str(msg);
    d->made = rubraview_jobwire_get_str(msg);
    d->set_name = rubraview_jobwire_get_str(msg);
    d->files = rubraview_jobwire_get_u32(msg);
    d->folders = rubraview_jobwire_get_u32(msg);
    d->older_parts = rubraview_jobwire_get_u8(msg) != 0;
    d->parked = rubraview_jobwire_get_u32(msg);
}

/* ---- RV-378: an archive job's rows ---- */

bool rubraview_jobwire_put_made(rubraview_jobwire_out_t *out, const uint8_t *kinds, const char *const *paths, size_t n) {
    if (!out || (n && (!kinds || !paths))) return false;
    for (size_t at = 0; at < n; at += RUBRAVIEW_JOBWIRE_MADE_ROWS) {
        size_t k = n - at < RUBRAVIEW_JOBWIRE_MADE_ROWS ? n - at : RUBRAVIEW_JOBWIRE_MADE_ROWS;
        rubraview_jobwire_begin(out, RUBRAVIEW_JOBWIRE_MADE);
        rubraview_jobwire_put_u32(out, (uint32_t)k);
        for (size_t i = at; i < at + k; ++i) {
            rubraview_jobwire_put_u8(out, kinds[i]);
            rubraview_jobwire_put_str(out, proven_u8str_view_from_cstr(paths[i] ? paths[i] : ""));
        }
        if (!rubraview_jobwire_finish(out)) return false;
    }
    return true;
}

uint32_t rubraview_jobwire_get_made_count(rubraview_jobwire_msg_t *msg) {
    uint32_t n = rubraview_jobwire_get_u32(msg);
    if (n > RUBRAVIEW_JOBWIRE_MADE_ROWS) { msg->bad = true; return 0; }   /* never sent so: not ours */
    return n;
}

void rubraview_jobwire_get_made_row(rubraview_jobwire_msg_t *msg, uint8_t *kind, proven_u8str_view_t *path) {
    uint8_t k = rubraview_jobwire_get_u8(msg);
    proven_u8str_view_t p = rubraview_jobwire_get_str(msg);
    if (kind) *kind = k;
    if (path) *path = p;
}

/* ---- RV-378 (R411.13): an entry undone by a job ---- */

void rubraview_jobwire_put_undo(rubraview_jobwire_out_t *out, const rubraview_jobwire_undo_t *u) {
    if (!out || !u) return;
    rubraview_jobwire_begin(out, RUBRAVIEW_JOBWIRE_UNDO);
    rubraview_jobwire_put_u8(out, u->redo ? 1 : 0);
    rubraview_jobwire_put_u32(out, u->serial);
    rubraview_jobwire_put_u32(out, u->count);
    (void)rubraview_jobwire_finish(out);
}

void rubraview_jobwire_get_undo(rubraview_jobwire_msg_t *msg, rubraview_jobwire_undo_t *u) {
    u->redo = rubraview_jobwire_get_u8(msg) != 0;
    u->serial = rubraview_jobwire_get_u32(msg);
    u->count = rubraview_jobwire_get_u32(msg);
}

static proven_u8str_view_t or_empty(const char *s) { return proven_u8str_view_from_cstr(s ? s : ""); }

bool rubraview_jobwire_put_steps(rubraview_jobwire_out_t *out, const rubraview_fhist_step_t *steps, size_t n) {
    if (!out || (n && !steps)) return false;
    for (size_t at = 0; at < n;) {
        rubraview_jobwire_begin(out, RUBRAVIEW_JOBWIRE_STEPS);
        size_t count_at = out->len;
        rubraview_jobwire_put_u32(out, 0);   /* the count, written below */
        uint32_t k = 0;
        while (at < n && k < RUBRAVIEW_JOBWIRE_STEPS_MOST && out->len - out->start < RUBRAVIEW_JOBWIRE_STEPS_BYTES) {
            const rubraview_fhist_step_t *s = &steps[at++];
            rubraview_jobwire_put_u8(out, (uint8_t)s->op);
            rubraview_jobwire_put_u8(out, (uint8_t)s->state);
            rubraview_jobwire_put_u8(out, (uint8_t)s->why);
            rubraview_jobwire_put_u8(out, (uint8_t)((s->sidecar ? 1 : 0) | (s->renamed ? 2 : 0) | (s->id.folder ? 4 : 0) | (s->id.known ? 8 : 0)));
            rubraview_jobwire_put_str(out, or_empty(s->from));
            rubraview_jobwire_put_str(out, or_empty(s->to));
            rubraview_jobwire_put_str(out, or_empty(s->bin));
            rubraview_jobwire_put_u64(out, s->id.volume);
            rubraview_jobwire_put_u64(out, s->id.file);
            rubraview_jobwire_put_u64(out, s->id.size);
            rubraview_jobwire_put_u64(out, s->id.mtime);
            rubraview_jobwire_put_u64(out, s->bytes);
            k++;
        }
        if (out->failed || out->len < count_at + 4) { (void)rubraview_jobwire_finish(out); return false; }
        for (size_t i = 0; i < 4; ++i) out->data[count_at + i] = (uint8_t)(k >> (8 * i));
        if (!rubraview_jobwire_finish(out)) return false;
    }
    return true;
}

static char *text_of(proven_u8str_view_t v, bool *ok) {
    if (v.size == 0) return NULL;
    char *s = rubraview_strndup_view(v);
    if (!s) *ok = false;
    return s;
}

bool rubraview_jobwire_get_steps(rubraview_jobwire_msg_t *msg, rubraview_fhist_entry_t *e, size_t most) {
    if (!msg || !e) return false;
    uint32_t n = rubraview_jobwire_get_u32(msg);
    if (msg->bad || n > RUBRAVIEW_JOBWIRE_STEPS_MOST || e->count + n > most) { msg->bad = true; return false; }
    for (uint32_t i = 0; i < n; ++i) {
        rubraview_fhist_step_t s = { 0 };
        uint8_t op = rubraview_jobwire_get_u8(msg), state = rubraview_jobwire_get_u8(msg), why = rubraview_jobwire_get_u8(msg);
        uint8_t flags = rubraview_jobwire_get_u8(msg);
        proven_u8str_view_t from = rubraview_jobwire_get_str(msg), to = rubraview_jobwire_get_str(msg), bin = rubraview_jobwire_get_str(msg);
        s.id.volume = rubraview_jobwire_get_u64(msg);
        s.id.file = rubraview_jobwire_get_u64(msg);
        s.id.size = rubraview_jobwire_get_u64(msg);
        s.id.mtime = rubraview_jobwire_get_u64(msg);
        s.bytes = rubraview_jobwire_get_u64(msg);
        if (msg->bad || op > RUBRAVIEW_FHIST_ARCHIVE || state > RUBRAVIEW_FHIST_STEP_CANNOT || why > RUBRAVIEW_FHIST_WHY_NO_BIN) { msg->bad = true; return false; }
        s.op = (rubraview_fhist_op_t)op;
        s.state = (rubraview_fhist_step_state_t)state;
        s.why = (rubraview_fhist_why_t)why;
        s.sidecar = (flags & 1) != 0;
        s.renamed = (flags & 2) != 0;
        s.id.folder = (flags & 4) != 0;
        s.id.known = (flags & 8) != 0;
        bool ok = true;
        char *f = text_of(from, &ok), *t = text_of(to, &ok), *b = text_of(bin, &ok);
        s.from = f; s.to = t; s.bin = b;
        bool added = ok && rubraview_fhist_entry_append(e, &s);
        rubraview_free(f); rubraview_free(t); rubraview_free(b);
        if (!added) return false;
    }
    return true;
}

void rubraview_jobwire_put_undo_done(rubraview_jobwire_out_t *out, const rubraview_jobwire_undo_done_t *d) {
    if (!out || !d) return;
    rubraview_jobwire_begin(out, RUBRAVIEW_JOBWIRE_UNDO_DONE);
    rubraview_jobwire_put_u8(out, d->result);
    rubraview_jobwire_put_u8(out, d->state);
    rubraview_jobwire_put_u64(out, d->done);
    rubraview_jobwire_put_u64(out, d->failed);
    rubraview_jobwire_put_u64(out, d->renamed);
    rubraview_jobwire_put_u8(out, d->why);
    rubraview_jobwire_put_u64(out, d->why_step);
    (void)rubraview_jobwire_finish(out);
}

void rubraview_jobwire_get_undo_done(rubraview_jobwire_msg_t *msg, rubraview_jobwire_undo_done_t *d) {
    d->result = rubraview_jobwire_get_u8(msg);
    d->state = rubraview_jobwire_get_u8(msg);
    d->done = rubraview_jobwire_get_u64(msg);
    d->failed = rubraview_jobwire_get_u64(msg);
    d->renamed = rubraview_jobwire_get_u64(msg);
    d->why = rubraview_jobwire_get_u8(msg);
    d->why_step = rubraview_jobwire_get_u64(msg);
    if (d->result > RUBRAVIEW_FHIST_NONE || d->state > RUBRAVIEW_FHIST_PASSED || d->why > RUBRAVIEW_FHIST_WHY_NO_BIN) msg->bad = true;
}

/* ---- RV-392 P4 (R446): an archive's entries ---- */

void rubraview_jobwire_put_list(rubraview_jobwire_out_t *out, proven_u8str_view_t archive, int32_t codepage,
                                const proven_u8str_view_t *keys, size_t count) {
    if (!out) return;
    if (count > RUBRAVIEW_JOBWIRE_LIST_KEYS) count = RUBRAVIEW_JOBWIRE_LIST_KEYS;
    rubraview_jobwire_begin(out, RUBRAVIEW_JOBWIRE_LIST);
    rubraview_jobwire_put_str(out, archive);
    rubraview_jobwire_put_i32(out, codepage);
    rubraview_jobwire_put_u32(out, (uint32_t)count);
    for (size_t i = 0; i < count; ++i) rubraview_jobwire_put_str(out, keys[i]);
    (void)rubraview_jobwire_finish(out);
}

bool rubraview_jobwire_get_list(rubraview_jobwire_msg_t *msg, proven_u8str_view_t *archive, int32_t *codepage,
                                proven_u8str_view_t keys[RUBRAVIEW_JOBWIRE_LIST_KEYS], size_t *count) {
    if (!msg || msg->type != RUBRAVIEW_JOBWIRE_LIST) return false;
    *archive = rubraview_jobwire_get_str(msg);
    *codepage = rubraview_jobwire_get_i32(msg);
    uint32_t n = rubraview_jobwire_get_u32(msg);
    if (msg->bad || n > RUBRAVIEW_JOBWIRE_LIST_KEYS) return false;
    for (uint32_t i = 0; i < n; ++i) keys[i] = rubraview_jobwire_get_str(msg);
    *count = n;
    return rubraview_jobwire_done(msg) && archive->size > 0;
}

bool rubraview_jobwire_put_listed(rubraview_jobwire_out_t *out, const rubraview_archive_index_t *ix, size_t *at, size_t bytes) {
    if (!out || !ix || !at) return false;
    size_t from = out->len;
    while (*at < ix->count && out->len - from < bytes) {
        rubraview_jobwire_begin(out, RUBRAVIEW_JOBWIRE_LISTED);
        size_t count_at = out->len;
        rubraview_jobwire_put_u32(out, 0);   /* the count, written below */
        uint32_t k = 0;
        while (*at < ix->count && k < RUBRAVIEW_JOBWIRE_LISTED_ROWS && out->len - out->start < RUBRAVIEW_JOBWIRE_LISTED_BYTES) {
            const rubraview_archive_item_t *it = &ix->items[(*at)++];
            rubraview_jobwire_put_u8(out, (uint8_t)((it->is_dir ? 1u : 0u) | (it->encrypted ? 2u : 0u)));
            rubraview_jobwire_put_u64(out, it->size);
            rubraview_jobwire_put_i64(out, it->mtime);
            rubraview_jobwire_put_str(out, or_empty(it->name));
            k++;
        }
        if (out->failed || out->len < count_at + 4) { (void)rubraview_jobwire_finish(out); return false; }
        for (size_t i = 0; i < 4; ++i) out->data[count_at + i] = (uint8_t)(k >> (8 * i));
        if (!rubraview_jobwire_finish(out)) return false;
    }
    return true;
}

void rubraview_jobwire_put_listed_end(rubraview_jobwire_out_t *out, rubraview_archive_result_t result, size_t count) {
    if (!out) return;
    rubraview_jobwire_begin(out, RUBRAVIEW_JOBWIRE_LISTED_END);
    rubraview_jobwire_put_u8(out, (uint8_t)result);
    rubraview_jobwire_put_u32(out, (uint32_t)count);
    (void)rubraview_jobwire_finish(out);
}

bool rubraview_jobwire_take_listed(rubraview_jobwire_msg_t *msg, rubraview_jobwire_listing_t *l) {
    if (!msg || !l || l->ended) return false;
    if (msg->type == RUBRAVIEW_JOBWIRE_LISTED_END) {
        uint8_t result = rubraview_jobwire_get_u8(msg);
        uint32_t count = rubraview_jobwire_get_u32(msg);
        if (!rubraview_jobwire_done(msg) || count != l->ix.count || result >= RUBRAVIEW_ARCHIVE_RESULT_COUNT) return false;
        l->result = (rubraview_archive_result_t)result;
        l->ended = true;
        return true;
    }
    if (msg->type != RUBRAVIEW_JOBWIRE_LISTED) return false;
    uint32_t n = rubraview_jobwire_get_u32(msg);
    if (msg->bad || n == 0 || n > RUBRAVIEW_JOBWIRE_LISTED_ROWS || l->ix.count + n > RUBRAVIEW_JOBWIRE_LISTED_MOST) return false;
    if (l->ix.count + n > l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 256;
        while (cap < l->ix.count + n) cap *= 2;
        rubraview_archive_item_t *more = rubraview_realloc((proven_mem_mut_t){ .ptr = (proven_byte_t *)(void *)l->ix.items, .size = cap * sizeof *more });
        if (!more) return false;
        l->ix.items = more;
        l->cap = cap;
    }
    for (uint32_t i = 0; i < n; ++i) {
        uint8_t flags = rubraview_jobwire_get_u8(msg);
        rubraview_archive_item_t it = { .is_dir = (flags & 1u) != 0, .encrypted = (flags & 2u) != 0 };
        it.size = rubraview_jobwire_get_u64(msg);
        it.mtime = rubraview_jobwire_get_i64(msg);
        proven_u8str_view_t name = rubraview_jobwire_get_str(msg);
        if (msg->bad || flags > 3u) return false;
        for (size_t k = 0; k < name.size; ++k) if (name.ptr[k] == 0) return false;   /* a name ends where it says */
        it.name = rubraview_strndup_view(name);
        if (!it.name) return false;
        l->ix.items[l->ix.count++] = it;
    }
    return rubraview_jobwire_done(msg);
}
