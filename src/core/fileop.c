/* RV-258 (D-310): a copy or a move into a folder as items — every name checked first, the taken ones parked and
   asked, the rest carried out; the rules as rubraman's (../rubraman, spec-04), the suffix as the owner's (_2). */
#include "rubraview/fileop.h"
#include "rubraview/path.h"
#include "rubraview/xmpside.h"

static char *dup_cstr(const char *s) { return rubraview_strdup(s ? s : ""); }

static bool is_sep(char c) { return c == '/' || c == '\\'; }

/* `dir` and `name` joined with the separator `dir` uses. */
static char *join(const char *dir, const char *name) {
    size_t a = proven_cstr_len(dir), b = proven_cstr_len(name);
    char sep = '/';
    for (size_t i = 0; i < a; ++i) if (dir[i] == '\\') { sep = '\\'; break; }
    bool has = a > 0 && is_sep(dir[a - 1]);
    char *out = (char *)rubraview_alloc(a + b + 2);
    if (!out) return NULL;
    proven_sys_mem_copy(out, dir, a);
    size_t at = a;
    if (!has && a > 0) out[at++] = sep;
    proven_sys_mem_copy(out + at, name, b);
    out[at + b] = '\0';
    return out;
}

/* The last part of `path`, trailing separators left out, as a view into it. */
static proven_u8str_view_t base_of(const char *path) {
    size_t n = proven_cstr_len(path);
    while (n > 1 && is_sep(path[n - 1])) --n;
    size_t start = n;
    while (start > 0 && !is_sep(path[start - 1])) --start;
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)path + start, .size = n - start };
}

static proven_u8str_view_t dir_of(const char *path) {
    proven_u8str_view_t b = base_of(path);
    size_t n = (size_t)((const char *)b.ptr - path);
    while (n > 1 && is_sep(path[n - 1])) --n;
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)path, .size = n };
}

static bool view_same(proven_u8str_view_t a, proven_u8str_view_t b) {
    if (a.size != b.size) return false;
    for (size_t i = 0; i < a.size; ++i) {
        char x = (char)a.ptr[i], y = (char)b.ptr[i];
        if (is_sep(x) && is_sep(y)) continue;
        if (rubraview_ascii_tolower((unsigned char)x) != rubraview_ascii_tolower((unsigned char)y)) return false;
    }
    return true;
}

bool rubraview_fileop_suffix_name(const char *path, bool is_dir, unsigned n, char *out, size_t cap) {
    if (!path || !out || cap == 0) return false;
    size_t len = proven_cstr_len(path);
    proven_u8str_view_t b = base_of(path);
    size_t bstart = (size_t)((const char *)b.ptr - path), end = bstart + b.size, dot = end;
    if (!is_dir) for (size_t i = end; i > bstart + 1; --i) if (path[i - 1] == '.') { dot = i - 1; break; }   /* ".hidden" keeps no extension */
    /* RV-259 (owner, 2026-11-08: "겹칠때 이름을 윈도 스타일로 (2) (3) ... (10) (11) 이렇게 하는게 더 좋아보여요"): "name (2).ext", as Windows names one */
    int w = rubraview_fmt(out, cap, "{} ({}){}", PROVEN_ARG(rubraview_bytes_view(path, (int)dot)), PROVEN_ARG(n),
                          PROVEN_ARG(rubraview_bytes_view(path + dot, (int)(len - dot))));
    return w > 0 && (size_t)w < cap;
}

rubraview_fileop_answer_t rubraview_fileop_answer_of_checks(bool keep_coming, bool keep_there) {
    if (keep_coming && keep_there) return RUBRAVIEW_FILEOP_ANSWER_KEEP_BOTH;
    if (keep_coming) return RUBRAVIEW_FILEOP_ANSWER_OVERWRITE;
    return RUBRAVIEW_FILEOP_ANSWER_SKIP;
}

rubraview_fileop_ticks_t rubraview_fileop_ticks_of(size_t ticked, size_t rows) {
    if (rows == 0 || ticked == 0) return RUBRAVIEW_FILEOP_TICKS_NONE;
    return ticked >= rows ? RUBRAVIEW_FILEOP_TICKS_ALL : RUBRAVIEW_FILEOP_TICKS_SOME;
}

bool rubraview_fileop_ticks_pressed(size_t ticked, size_t rows) {
    return rubraview_fileop_ticks_of(ticked, rows) != RUBRAVIEW_FILEOP_TICKS_ALL;
}

void rubraview_fileop_init(rubraview_fileop_t *op, rubraview_fileop_kind_t kind, const rubraview_fileop_fs_t *fs, const char *dir) {
    *op = (rubraview_fileop_t){ .kind = kind };
    if (fs) op->fs = *fs;
    op->dir = dup_cstr(dir);
}

void rubraview_fileop_free(rubraview_fileop_t *op) {
    if (!op) return;
    for (size_t i = 0; i < op->count; ++i) { rubraview_free(op->items[i].source); rubraview_free(op->items[i].target); }
    rubraview_free(op->items);
    rubraview_free(op->dir);
    *op = (rubraview_fileop_t){ 0 };
}

/* An item at the end; its index, or -1. The array may move: callers hold indexes, not pointers, across it. */
static ptrdiff_t push(rubraview_fileop_t *op, char *source, char *target, int32_t parent, bool merged_child) {
    if (!source || !target) { rubraview_free(source); rubraview_free(target); return -1; }
    rubraview_fileop_item_t *grown = rubraview_grow(op->items, &op->capacity, op->count + 1, 16, sizeof *grown);
    if (!grown) { rubraview_free(source); rubraview_free(target); return -1; }
    op->items = grown;
    op->items[op->count] = (rubraview_fileop_item_t){ .source = source, .target = target, .parent = parent, .merged_child = merged_child };
    return (ptrdiff_t)op->count++;
}

bool rubraview_fileop_add(rubraview_fileop_t *op, const char *source) {
    if (!op || !source || !*source) return false;
    proven_u8str_view_t b = base_of(source);
    char name[1024];
    if (b.size == 0 || b.size >= sizeof name) return false;
    proven_sys_mem_copy(name, b.ptr, b.size);
    name[b.size] = '\0';
    return push(op, dup_cstr(source), join(op->dir, name), -1, false) >= 0;
}

/* RV-370 (R409.2): a file or folder with its own target. */
bool rubraview_fileop_add_to(rubraview_fileop_t *op, const char *source, const char *target) {
    if (!op || !source || !*source || !target || !*target) return false;
    ptrdiff_t at = push(op, dup_cstr(source), dup_cstr(target), -1, false);
    if (at < 0) return false;
    op->items[at].explicit_target = true;
    return true;
}

bool rubraview_fileop_reroot(const char *target, const char *old_dir, const char *new_dir, char *out, size_t cap) {
    if (!target || !old_dir || !new_dir || !out || cap == 0) return false;
    size_t t = proven_cstr_len(target), o = proven_cstr_len(old_dir), n = proven_cstr_len(new_dir);
    while (o > 0 && is_sep(old_dir[o - 1])) --o;
    while (n > 0 && is_sep(new_dir[n - 1])) --n;
    if (o == 0 || n == 0 || t <= o + 1 || !is_sep(target[o]) ||
        !view_same((proven_u8str_view_t){ .ptr = (const proven_byte_t *)target, .size = o }, (proven_u8str_view_t){ .ptr = (const proven_byte_t *)old_dir, .size = o }))
        return false;
    size_t rest = t - o;   /* from the separator on */
    if (n + rest + 1 > cap) return false;
    proven_sys_mem_copy(out, new_dir, n);
    proven_sys_mem_copy(out + n, target + o, rest);
    char sep = '/';
    for (size_t i = 0; i < n; ++i) if (new_dir[i] == '\\') { sep = '\\'; break; }
    for (size_t i = n; i < n + rest; ++i) if (is_sep(out[i])) out[i] = sep;
    out[n + rest] = '\0';
    return true;
}

/* RV-370: the folders above `path` that are not there, made, from the top down. */
static bool make_parents(rubraview_fileop_t *op, const char *path) {
    proven_u8str_view_t d = dir_of(path);
    char buf[4096];
    if (d.size == 0 || d.size >= sizeof buf) return d.size == 0;
    proven_sys_mem_copy(buf, d.ptr, d.size);
    buf[d.size] = '\0';
    rubraview_fileop_stat_t s = { 0 };
    if (op->fs.stat(op->fs.ctx, buf, &s) && s.exists) return s.is_dir;
    if (!make_parents(op, buf)) return false;
    return op->fs.make_dir && op->fs.make_dir(op->fs.ctx, buf);
}

rubraview_fileop_cause_t rubraview_fileop_cause_of(uint32_t error, const char *why) {
    if (why && rubraview_cstr_cmp(why, "it is not there any more") == 0) return RUBRAVIEW_FILEOP_CAUSE_GONE;
    if (why && rubraview_cstr_cmp(why, "the copy did not match its source: the source is kept") == 0) return RUBRAVIEW_FILEOP_CAUSE_MISMATCH;
    switch (error) {   /* Windows' numbers (winerror.h) */
        case 32: case 33: return RUBRAVIEW_FILEOP_CAUSE_IN_USE;              /* SHARING_VIOLATION, LOCK_VIOLATION */
        case 5: case 1920: return RUBRAVIEW_FILEOP_CAUSE_DENIED;            /* ACCESS_DENIED, CANT_ACCESS_FILE */
        case 19: return RUBRAVIEW_FILEOP_CAUSE_READ_ONLY;                    /* WRITE_PROTECT */
        case 39: case 112: case 1295: return RUBRAVIEW_FILEOP_CAUSE_DISK_FULL;   /* HANDLE_DISK_FULL, DISK_FULL, DISK_QUOTA_EXCEEDED */
        case 206: return RUBRAVIEW_FILEOP_CAUSE_TOO_LONG;                    /* FILENAME_EXCED_RANGE */
        case 123: case 161: return RUBRAVIEW_FILEOP_CAUSE_BAD_NAME;          /* INVALID_NAME, BAD_PATHNAME */
        case 2: return RUBRAVIEW_FILEOP_CAUSE_GONE;                          /* FILE_NOT_FOUND */
        case 3: return RUBRAVIEW_FILEOP_CAUSE_NO_FOLDER;                     /* PATH_NOT_FOUND */
        case 51: case 53: case 59: case 64: case 67: case 1231: return RUBRAVIEW_FILEOP_CAUSE_NETWORK;   /* REM_NOT_LIST, BAD_NETPATH, UNEXP_NET_ERR, NETNAME_DELETED, BAD_NET_NAME, NETWORK_UNREACHABLE */
        case 21: case 55: case 1167: return RUBRAVIEW_FILEOP_CAUSE_NOT_READY;   /* NOT_READY, DEV_NOT_EXIST, DEVICE_NOT_CONNECTED */
        case 23: case 25: case 27: case 29: case 30: case 1117: return RUBRAVIEW_FILEOP_CAUSE_DATA;   /* CRC, SEEK, SECTOR_NOT_FOUND, WRITE_FAULT, READ_FAULT, IO_DEVICE */
        default: break;
    }
    return RUBRAVIEW_FILEOP_CAUSE_OTHER;
}

bool rubraview_fileop_failed_top(const rubraview_fileop_t *op, size_t i) {
    if (!op || i >= op->count || op->items[i].state != RUBRAVIEW_FILEOP_FAILED || op->items[i].sidecar) return false;
    for (int32_t p = op->items[i].parent, hops = 0; p >= 0 && (size_t)p < op->count && hops < 4096; p = op->items[p].parent, ++hops)
        if (op->items[p].state == RUBRAVIEW_FILEOP_FAILED) return false;
    return true;
}

typedef struct { rubraview_fileop_t *op; size_t parent; bool merged; bool ok; } expand_ctx_t;

static void expand_one(void *user, const char *name) {
    expand_ctx_t *e = (expand_ctx_t *)user;
    rubraview_fileop_t *op = e->op;
    char *src = join(op->items[e->parent].source, name), *dst = join(op->items[e->parent].target, name);
    if (push(op, src, dst, (int32_t)e->parent, e->merged) < 0) e->ok = false;
}

/* A folder's entries as items of their own under it. */
static bool expand(rubraview_fileop_t *op, size_t i, bool merged) {
    if (!op->fs.list) return false;
    expand_ctx_t e = { op, i, merged, true };
    char *src = dup_cstr(op->items[i].source);   /* the array may move while it is listed */
    bool listed = src && op->fs.list(op->fs.ctx, src, expand_one, &e);
    rubraview_free(src);
    return listed && e.ok;
}

static bool same_identity(const rubraview_fileop_stat_t *a, const rubraview_fileop_stat_t *b) {
    return a->file_id != 0 && a->volume == b->volume && a->file_id == b->file_id;
}

/* RV-370: the system's error kept with it, for its likely cause */
static void fail(rubraview_fileop_t *op, rubraview_fileop_item_t *it, const char *why) {
    it->state = RUBRAVIEW_FILEOP_FAILED;
    it->why = why;
    it->error = op->fs.error ? op->fs.error(op->fs.ctx) : 0;
}
static void skip(rubraview_fileop_item_t *it, const char *why) { it->state = RUBRAVIEW_FILEOP_SKIPPED; it->why = why; }

static void recount(rubraview_fileop_t *op) {
    op->done = op->skipped = op->failed = op->parked = 0;
    for (size_t i = 0; i < op->count; ++i) {
        switch (op->items[i].state) {
            case RUBRAVIEW_FILEOP_DONE:    op->done++; break;
            case RUBRAVIEW_FILEOP_SKIPPED: op->skipped++; break;
            case RUBRAVIEW_FILEOP_FAILED:  op->failed++; break;
            case RUBRAVIEW_FILEOP_PARKED:  op->parked++; break;
            default: break;
        }
    }
}

/* One item's names checked: pending, parked, merged (its entries added), skipped or failed. */
static void prepare_one(rubraview_fileop_t *op, size_t i) {
    rubraview_fileop_item_t *it = &op->items[i];
    it->prepared = true;
    rubraview_fileop_stat_t s = { 0 }, t = { 0 };
    if (!op->fs.stat || !op->fs.stat(op->fs.ctx, it->source, &s) || !s.exists) { fail(op, it, "it is not there any more"); return; }
    it->is_dir = s.is_dir;
    it->size = s.size;
    if (s.is_link) { skip(it, "a link or a junction is not followed"); return; }
    if (it->parent < 0) {
        proven_u8str_view_t src = { .ptr = (const proven_byte_t *)it->source, .size = proven_cstr_len(it->source) };
        proven_u8str_view_t dir = it->explicit_target ? dir_of(it->target)   /* RV-370: its own place */
                                                      : (proven_u8str_view_t){ .ptr = (const proven_byte_t *)op->dir, .size = proven_cstr_len(op->dir) };
        while (src.size > 1 && is_sep((char)src.ptr[src.size - 1])) src.size--;
        while (dir.size > 1 && is_sep((char)dir.ptr[dir.size - 1])) dir.size--;
        if (s.is_dir && dir.size >= src.size && view_same((proven_u8str_view_t){ .ptr = dir.ptr, .size = src.size }, src) &&
            (dir.size == src.size || is_sep((char)dir.ptr[src.size]))) { skip(it, "a folder into itself"); return; }
        if (op->kind == RUBRAVIEW_FILEOP_MOVE && view_same(dir_of(it->source), dir)) { skip(it, "it is in this folder already"); return; }
    }
    if (it->explicit_target && !make_parents(op, it->target)) { fail(op, it, "the folder could not be made"); return; }   /* RV-370 */
    bool there = op->fs.stat(op->fs.ctx, it->target, &t) && t.exists;
    if (!there) {
        bool moved_whole = op->kind == RUBRAVIEW_FILEOP_MOVE && op->fs.same_volume && op->fs.same_volume(op->fs.ctx, it->source, op->dir);
        if (s.is_dir && !moved_whole) {   /* made at the destination, its entries copied one by one */
            it->expanded = true;
            if (!expand(op, i, false)) fail(op, &op->items[i], "the folder could not be listed");
        }
        return;   /* pending */
    }
    proven_u8str_view_t sv = { .ptr = (const proven_byte_t *)it->source, .size = proven_cstr_len(it->source) };
    proven_u8str_view_t tv = { .ptr = (const proven_byte_t *)it->target, .size = proven_cstr_len(it->target) };
    if (same_identity(&s, &t) || view_same(sv, tv)) {
        if (op->kind == RUBRAVIEW_FILEOP_COPY) it->answer = RUBRAVIEW_FILEOP_ANSWER_KEEP_BOTH;   /* a copy onto itself: beside it */
        else skip(it, "it is there already");
        return;
    }
    if (s.is_dir && t.is_dir) {   /* merged: its entries go into the one there, asked about one by one */
        it->state = RUBRAVIEW_FILEOP_MERGED;
        if (!expand(op, i, true)) fail(op, &op->items[i], "the folder could not be listed");
        return;
    }
    it->kind_differs = s.is_dir != t.is_dir;
    it->state = RUBRAVIEW_FILEOP_PARKED;
}

/* RV-415: an item waiting for an answer is given its own, where nobody is to be asked. */
static void keep_unasked(rubraview_fileop_t *op, size_t i) {
    if (op->keep_both && op->items[i].state == RUBRAVIEW_FILEOP_PARKED) (void)rubraview_fileop_answer(op, i, RUBRAVIEW_FILEOP_ANSWER_KEEP_BOTH);
}

size_t rubraview_fileop_prepare(rubraview_fileop_t *op) {
    if (!op) return 0;
    for (size_t i = 0; i < op->count; ++i)   /* the count grows as folders are expanded: their entries are checked too */
        if (!op->items[i].prepared) { prepare_one(op, i); keep_unasked(op, i); }
    recount(op);
    return op->parked;
}

/* A staging name beside `target` in its folder. */
static char *staging_name(rubraview_fileop_t *op, const char *target) {
    char name[96];
    proven_u8str_view_t b = base_of(target);
    int w = rubraview_fmt(name, sizeof name, ".rubraview-tmp-{}-{}", PROVEN_ARG(++op->serial),
                          PROVEN_ARG(rubraview_bytes_view((const char *)b.ptr, (int)(b.size < 40 ? b.size : 40))));
    if (w <= 0) return NULL;
    proven_u8str_view_t d = dir_of(target);
    char *dir = (char *)rubraview_alloc(d.size + 1);
    if (!dir) return NULL;
    proven_sys_mem_copy(dir, d.ptr, d.size);
    dir[d.size] = '\0';
    char *out = join(dir, name);
    rubraview_free(dir);
    return out;
}

/* The first free name_2, _3 ... for the item's target. */
static bool keep_beside(rubraview_fileop_t *op, rubraview_fileop_item_t *it) {
    char buf[4096];
    for (unsigned n = 2; n < 100000; ++n) {
        if (!rubraview_fileop_suffix_name(it->target, it->is_dir, n, buf, sizeof buf)) return false;
        rubraview_fileop_stat_t t = { 0 };
        if (op->fs.stat(op->fs.ctx, buf, &t) && t.exists) continue;
        char *named = dup_cstr(buf);
        if (!named) return false;
        rubraview_free(it->target);
        it->target = named;
        return true;
    }
    return false;
}

static void gone(rubraview_fileop_t *op, const char *staged) { if (staged && op->fs.remove) (void)op->fs.remove(op->fs.ctx, staged); }

/* A file's bytes into place: staged, checked when the source is to go, then renamed (or swapped) in. */
/* RV-313: what the job removes, to the Recycle Bin or (the reader's choice) deleted for good */
/* T661: where there is no Recycle Bin (a share), what the job removes is deleted: Windows would ask of each file, and
   no answer could keep it */
static bool no_bin(rubraview_fileop_t *op, const char *path) { return op->fs.has_bin && op->fs.remove && !op->fs.has_bin(op->fs.ctx, path); }
static bool discards_for_good(rubraview_fileop_t *op, const char *path) { return (op->deletes_for_good && op->fs.remove) || no_bin(op, path); }
static bool discard(rubraview_fileop_t *op, const char *path) {
    if (discards_for_good(op, path)) return op->fs.remove(op->fs.ctx, path);
    return op->fs.recycle(op->fs.ctx, path);
}

/* RV-416: a rename refused because it is another device after all (a share of this computer's own drive, a cloned
   disk: the volume's number is the same): it is copied, as between any two. */
static bool other_device(rubraview_fileop_t *op) { return op->fs.error && op->fs.error(op->fs.ctx) == 17; }   /* ERROR_NOT_SAME_DEVICE */

static void put_file(rubraview_fileop_t *op, size_t i, bool overwrite) {
    rubraview_fileop_item_t *it = &op->items[i];
    bool moving = op->kind == RUBRAVIEW_FILEOP_MOVE && !it->copies;
    bool same_vol = moving && op->fs.same_volume && op->fs.same_volume(op->fs.ctx, it->source, it->target);
    if (same_vol && !overwrite) {   /* a rename: atomic, never over a name */
        if (op->fs.rename(op->fs.ctx, it->source, it->target)) { it->state = RUBRAVIEW_FILEOP_DONE; it->did = RUBRAVIEW_FILEOP_DID_MOVE; return; }
        if (!other_device(op)) { fail(op, it, "it could not be moved"); return; }
        same_vol = false;
    }
    char *staged = staging_name(op, it->target);
    if (!staged) { fail(op, it, "out of memory"); return; }
    bool ok = false;
    if (same_vol) {   /* moved beside it, then swapped in */
        ok = op->fs.rename(op->fs.ctx, it->source, staged);
        if (!ok && other_device(op)) same_vol = false;
    }
    if (!same_vol) {
        ok = op->fs.copy(op->fs.ctx, it->source, staged);
        if (ok && moving) {   /* the source goes only when the copy is checked and on the disk */
            ok = op->fs.same_bytes && op->fs.same_bytes(op->fs.ctx, it->source, staged) == 1 && (!op->fs.flush || op->fs.flush(op->fs.ctx, staged));
            if (!ok) { gone(op, staged); fail(op, it, "the copy did not match its source: the source is kept"); rubraview_free(staged); return; }
        }
    }
    if (!ok) { gone(op, staged); fail(op, it, same_vol ? "it could not be moved" : "it could not be copied"); rubraview_free(staged); return; }
    bool for_good = overwrite && op->fs.replace_deleting && (op->deletes_for_good || no_bin(op, it->target));
    bool placed = !overwrite ? op->fs.rename(op->fs.ctx, staged, it->target)
                : for_good ? op->fs.replace_deleting(op->fs.ctx, it->target, staged) : op->fs.replace(op->fs.ctx, it->target, staged);
    if (!placed) {
        if (same_vol) (void)op->fs.rename(op->fs.ctx, staged, it->source);   /* back where it was */
        else gone(op, staged);
        rubraview_fileop_stat_t t = { 0 };
        if (!overwrite && op->fs.stat(op->fs.ctx, it->target, &t) && t.exists) it->state = RUBRAVIEW_FILEOP_PARKED;   /* taken meanwhile: asked */
        else fail(op, it, overwrite ? "the file there could not be replaced (is it open, or not for the Recycle Bin?)" : "it could not be put in place");
        rubraview_free(staged);
        return;
    }
    rubraview_free(staged);
    it->overwrote = overwrite;
    it->gone_for_good = for_good;
    it->state = RUBRAVIEW_FILEOP_DONE;
    it->did = moving && same_vol ? RUBRAVIEW_FILEOP_DID_MOVE : RUBRAVIEW_FILEOP_DID_COPY;
    if (moving && !same_vol) {
        bool source_for_good = discards_for_good(op, it->source);
        if (discard(op, it->source)) { it->did = RUBRAVIEW_FILEOP_DID_MOVE; it->gone_for_good = it->gone_for_good || source_for_good; }
        else it->why = "copied, but the source could not be removed: both are kept";
    }
}

/* ---- RV-333 (R389): a picture's sidecar goes with it ---- */

typedef struct { rubraview_fileop_t *op; proven_u8str_view_t dir, name; bool found; } shared_ctx_t;

static void shared_one(void *user, const char *name) {
    shared_ctx_t *s = (shared_ctx_t *)user;
    if (s->found || !rubraview_xmpside_shares(s->name, proven_u8str_view_from_cstr(name))) return;
    for (size_t i = 0; i < s->op->count; ++i) {   /* one that goes too, or is to go, does not stay */
        const rubraview_fileop_item_t *it = &s->op->items[i];
        if (it->parent >= 0 || it->state == RUBRAVIEW_FILEOP_SKIPPED || it->state == RUBRAVIEW_FILEOP_FAILED) continue;
        if (view_same(base_of(it->source), proven_u8str_view_from_cstr(name)) && view_same(dir_of(it->source), s->dir)) return;
    }
    s->found = true;
}

static void add_sidecars(rubraview_fileop_t *op, size_t i) {
    if (op->items[i].parent >= 0 || op->items[i].is_dir || (op->items[i].did != RUBRAVIEW_FILEOP_DID_COPY && op->items[i].did != RUBRAVIEW_FILEOP_DID_MOVE)) return;
    char from[4096], to[4096];
    for (int whole = 0; whole < 2; ++whole) {
        proven_u8str_view_t src = proven_u8str_view_from_cstr(op->items[i].source), dst = proven_u8str_view_from_cstr(op->items[i].target);
        if (!rubraview_xmpside_carrier(src) || !rubraview_xmpside_carrier(dst)) return;
        if (!rubraview_xmpside_name(src, whole, from, sizeof from) || !rubraview_xmpside_name(dst, whole, to, sizeof to)) continue;
        rubraview_fileop_stat_t s = { 0 };
        if (!op->fs.stat(op->fs.ctx, from, &s) || !s.exists || s.is_dir || s.is_link) continue;
        bool asked = false;   /* the user's own choice: it is an item already */
        for (size_t k = 0; k < op->count && !asked; ++k) asked = view_same(proven_u8str_view_from_cstr(op->items[k].source), proven_u8str_view_from_cstr(from));
        if (asked) continue;
        bool shared = false;
        if (!whole && op->fs.list) {
            shared_ctx_t c = { op, dir_of(op->items[i].source), base_of(op->items[i].source), false };
            proven_u8str_view_t d = c.dir;
            char *dir = rubraview_strndup_view(d);
            shared = !dir || !op->fs.list(op->fs.ctx, dir, shared_one, &c) || c.found;   /* not known: it stays, a copy goes */
            rubraview_free(dir);
        }
        rubraview_xmpside_travel_t t = rubraview_xmpside_travels(op->kind == RUBRAVIEW_FILEOP_MOVE ? RUBRAVIEW_XMPSIDE_MOVE : RUBRAVIEW_XMPSIDE_COPY, shared);
        bool over = op->items[i].overwrote;
        ptrdiff_t at = push(op, dup_cstr(from), dup_cstr(to), (int32_t)i, false);
        if (at < 0) return;
        rubraview_fileop_item_t *it = &op->items[at];
        it->prepared = it->sidecar = true;
        it->size = s.size;
        it->copies = t == RUBRAVIEW_XMPSIDE_COPIED;
        rubraview_fileop_stat_t there = { 0 };
        if (op->fs.stat(op->fs.ctx, to, &there) && there.exists) {   /* nothing asked: it does as its picture did */
            if (over && !there.is_dir && !there.is_link) it->answer = RUBRAVIEW_FILEOP_ANSWER_OVERWRITE;
            else fail(op, it, "a sidecar of that name is there: it was left");
        }
    }
}

/* The one there is kept: the source goes, to the Recycle Bin or for good. */
static void drop_source(rubraview_fileop_t *op, rubraview_fileop_item_t *it, const char *kept, const char *bin_kept) {
    bool for_good = discards_for_good(op, it->source);
    if (!discard(op, it->source)) { fail(op, it, for_good ? kept : bin_kept); return; }
    it->state = RUBRAVIEW_FILEOP_DONE;
    it->did = for_good ? RUBRAVIEW_FILEOP_DID_DELETE_SOURCE : RUBRAVIEW_FILEOP_DID_RECYCLE_SOURCE;
    it->gone_for_good = for_good;
}

static void execute(rubraview_fileop_t *op, size_t i) {
    rubraview_fileop_item_t *it = &op->items[i];
    if (it->parent >= 0) {
        rubraview_fileop_state_t ps = op->items[it->parent].state;
        if (ps == RUBRAVIEW_FILEOP_FAILED || ps == RUBRAVIEW_FILEOP_SKIPPED) { skip(it, "its folder was not made"); return; }
    }
    rubraview_fileop_answer_t a = it->answer;
    if (a == RUBRAVIEW_FILEOP_ANSWER_SKIP) { skip(it, "kept as it was there"); return; }
    if (a == RUBRAVIEW_FILEOP_ANSWER_DROP_COMING) {   /* RV-409: only while another file is there to be kept */
        rubraview_fileop_stat_t s = { 0 }, t = { 0 };
        bool there = op->fs.stat(op->fs.ctx, it->source, &s) && s.exists && !s.is_dir && op->fs.stat(op->fs.ctx, it->target, &t) && t.exists && !t.is_dir;
        if (!there || same_identity(&s, &t)) { skip(it, "no other file is there any more: the source is left"); return; }
        drop_source(op, it, "the one there is kept; the source could not be deleted", "the one there is kept; the source could not go to the Recycle Bin");
        return;
    }
    if (a == RUBRAVIEW_FILEOP_ANSWER_SAME_ONLY) {
        rubraview_fileop_stat_t s = { 0 }, t = { 0 };
        bool same = op->fs.stat(op->fs.ctx, it->source, &s) && op->fs.stat(op->fs.ctx, it->target, &t) && t.exists && !t.is_dir &&
                    (same_identity(&s, &t) || (s.size == t.size && op->fs.same_bytes && op->fs.same_bytes(op->fs.ctx, it->source, it->target) == 1));
        if (same) {
            if (op->kind == RUBRAVIEW_FILEOP_MOVE || op->same_recycles_copy)
                drop_source(op, it, "the same file is there; the source could not be deleted", "the same file is there; the source could not go to the Recycle Bin");
            else skip(it, "the same file is there");
            return;
        }
        a = RUBRAVIEW_FILEOP_ANSWER_KEEP_BOTH;   /* different: both kept */
    }
    if (a == RUBRAVIEW_FILEOP_ANSWER_KEEP_BOTH && !keep_beside(op, it)) { fail(op, it, "no free name beside it"); return; }
    it = &op->items[i];
    if (a == RUBRAVIEW_FILEOP_ANSWER_NONE) {   /* a name taken since the check: asked, as any */
        rubraview_fileop_stat_t t = { 0 };
        if (!it->expanded && op->fs.stat(op->fs.ctx, it->target, &t) && t.exists) {
            if (it->sidecar) { fail(op, it, "a sidecar of that name is there: it was left"); return; }
            if (!(it->is_dir && t.is_dir)) { it->kind_differs = it->is_dir != t.is_dir; it->state = RUBRAVIEW_FILEOP_PARKED; return; }
        }
    }
    if (it->is_dir) {
        bool moving = op->kind == RUBRAVIEW_FILEOP_MOVE;
        bool same_vol = moving && op->fs.same_volume && op->fs.same_volume(op->fs.ctx, it->source, it->target);
        if (moving && same_vol && !it->expanded) {
            if (op->fs.rename(op->fs.ctx, it->source, it->target)) { it->state = RUBRAVIEW_FILEOP_DONE; it->did = RUBRAVIEW_FILEOP_DID_MOVE; return; }
            if (!other_device(op)) { fail(op, it, "the folder could not be moved"); return; }
        }
        if (!it->expanded) {   /* kept beside the one there: made, its entries under the new name */
            it->expanded = true;
            if (!expand(op, i, false)) { fail(op, &op->items[i], "the folder could not be listed"); return; }
            for (size_t k = i + 1; k < op->count; ++k) if (!op->items[k].prepared && op->items[k].parent == (int32_t)i) prepare_one(op, k);
            it = &op->items[i];
        }
        if (op->fs.make_dir(op->fs.ctx, it->target)) { it->state = RUBRAVIEW_FILEOP_DONE; it->did = RUBRAVIEW_FILEOP_DID_MAKE_DIR; }
        else fail(op, it, "the folder could not be made");
        return;
    }
    put_file(op, i, a == RUBRAVIEW_FILEOP_ANSWER_OVERWRITE);
    it = &op->items[i];
    if (it->sidecar && it->state == RUBRAVIEW_FILEOP_PARKED) fail(op, it, "a sidecar of that name is there: it was left");
}

/* A move's source folders that are empty now, deepest first. */
static void tidy_sources(rubraview_fileop_t *op) {
    if (op->kind != RUBRAVIEW_FILEOP_MOVE || !op->fs.remove_empty_dir) return;
    for (size_t k = op->count; k > 0; --k) {
        rubraview_fileop_item_t *it = &op->items[k - 1];
        if (it->is_dir && (it->state == RUBRAVIEW_FILEOP_MERGED || (it->expanded && it->state == RUBRAVIEW_FILEOP_DONE)))
            (void)op->fs.remove_empty_dir(op->fs.ctx, it->source);
    }
}

bool rubraview_fileop_step(rubraview_fileop_t *op, size_t max) {
    if (!op) return false;
    size_t n = 0;
    for (size_t i = 0; i < op->count && n < max; ++i) {
        if (!op->items[i].prepared) prepare_one(op, i);
        keep_unasked(op, i);
        if (op->items[i].state != RUBRAVIEW_FILEOP_PENDING) continue;
        execute(op, i);
        keep_unasked(op, i);   /* a name taken since the check: the next step carries it out */
        if (op->items[i].state == RUBRAVIEW_FILEOP_DONE) add_sidecars(op, i);
        n++;
    }
    bool left = false;
    for (size_t i = 0; i < op->count && !left; ++i) left = op->items[i].state == RUBRAVIEW_FILEOP_PENDING || !op->items[i].prepared;
    recount(op);
    if (!left && op->parked == 0) tidy_sources(op);
    return left;
}

bool rubraview_fileop_answer(rubraview_fileop_t *op, size_t index, rubraview_fileop_answer_t answer) {
    if (!op || index >= op->count || op->items[index].state != RUBRAVIEW_FILEOP_PARKED || answer == RUBRAVIEW_FILEOP_ANSWER_NONE) return false;
    rubraview_fileop_item_t *it = &op->items[index];
    if (it->kind_differs && (answer == RUBRAVIEW_FILEOP_ANSWER_OVERWRITE || answer == RUBRAVIEW_FILEOP_ANSWER_SAME_ONLY ||
                             answer == RUBRAVIEW_FILEOP_ANSWER_DROP_COMING)) return false;
    it->answer = answer;
    it->state = RUBRAVIEW_FILEOP_PENDING;
    recount(op);
    return true;
}

size_t rubraview_fileop_answer_all(rubraview_fileop_t *op, rubraview_fileop_answer_t answer) {
    size_t n = 0;
    for (size_t i = 0; op && i < op->count; ++i) {
        if (op->items[i].state != RUBRAVIEW_FILEOP_PARKED) continue;
        rubraview_fileop_answer_t a = answer;
        if (op->items[i].kind_differs && (a == RUBRAVIEW_FILEOP_ANSWER_OVERWRITE || a == RUBRAVIEW_FILEOP_ANSWER_SAME_ONLY))
            a = RUBRAVIEW_FILEOP_ANSWER_KEEP_BOTH;   /* a file and a folder: both kept */
        if (op->items[i].kind_differs && a == RUBRAVIEW_FILEOP_ANSWER_DROP_COMING) a = RUBRAVIEW_FILEOP_ANSWER_SKIP;   /* not the same thing: left */
        if (rubraview_fileop_answer(op, i, a)) n++;
    }
    return n;
}

void rubraview_fileop_stop(rubraview_fileop_t *op) {
    if (!op) return;
    for (size_t i = 0; i < op->count; ++i) {
        rubraview_fileop_item_t *it = &op->items[i];
        if (it->prepared && it->state != RUBRAVIEW_FILEOP_PENDING && it->state != RUBRAVIEW_FILEOP_PARKED) continue;
        it->prepared = true;
        it->state = RUBRAVIEW_FILEOP_SKIPPED;
        it->why = "stopped";
    }
    recount(op);
}

bool rubraview_fileop_finished(const rubraview_fileop_t *op) {
    for (size_t i = 0; op && i < op->count; ++i)
        if (op->items[i].state == RUBRAVIEW_FILEOP_PENDING || op->items[i].state == RUBRAVIEW_FILEOP_PARKED || !op->items[i].prepared) return false;
    return true;
}

void rubraview_fileop_bytes(const rubraview_fileop_t *op, uint64_t *done, uint64_t *total) {
    uint64_t d = 0, t = 0;
    for (size_t i = 0; i < op->count; ++i) {
        const rubraview_fileop_item_t *it = &op->items[i];
        if (!it->prepared || it->is_dir || it->state == RUBRAVIEW_FILEOP_MERGED) continue;
        t += it->size;
        if (it->state == RUBRAVIEW_FILEOP_DONE || it->state == RUBRAVIEW_FILEOP_SKIPPED || it->state == RUBRAVIEW_FILEOP_FAILED) d += it->size;
    }
    *done = d;
    *total = t;
}

/* ---- RV-286: a drop on a folder ---- */

static uint8_t fold(uint8_t c) {
    if (c == '\\') return '/';
    return c >= 'A' && c <= 'Z' ? (uint8_t)(c - 'A' + 'a') : c;
}

static proven_u8str_view_t trim_slash(proven_u8str_view_t p) {
    while (p.size > 1 && (p.ptr[p.size - 1] == '/' || p.ptr[p.size - 1] == '\\')) p.size--;
    return p;
}

/* `a` is `b`, or `a` lies inside `b` (`inside` false: only the same). */
static bool path_at_or_in(proven_u8str_view_t a, proven_u8str_view_t b, bool inside) {
    a = trim_slash(a);
    b = trim_slash(b);
    if (a.size < b.size) return false;
    for (size_t i = 0; i < b.size; ++i) if (fold(a.ptr[i]) != fold(b.ptr[i])) return false;
    if (a.size == b.size) return true;
    return inside && (fold(a.ptr[b.size]) == '/' || (b.size > 0 && fold(b.ptr[b.size - 1]) == '/'));
}

static proven_u8str_view_t parent_of(proven_u8str_view_t p) {
    p = trim_slash(p);
    size_t i = p.size;
    while (i > 0 && p.ptr[i - 1] != '/' && p.ptr[i - 1] != '\\') --i;
    return proven_u8str_view_slice(p, 0, i);
}

rubraview_drop_check_t rubraview_fileop_drop_check(proven_u8str_view_t dest, const proven_u8str_view_t *sources, size_t count) {
    if (!sources || count == 0 || dest.size == 0) return RUBRAVIEW_DROP_NONE;
    bool all_here = true;
    for (size_t i = 0; i < count; ++i) {
        if (path_at_or_in(dest, sources[i], true)) return RUBRAVIEW_DROP_INTO_ITSELF;
        if (!path_at_or_in(parent_of(sources[i]), dest, false)) all_here = false;
    }
    return all_here ? RUBRAVIEW_DROP_SAME_FOLDER : RUBRAVIEW_DROP_OK;
}
