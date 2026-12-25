/*
 * RV-341 (R384, D-418): FFmpeg's build picked from its builder's release list, its checksum, the addresses allowed,
 * and its DLLs unpacked; RV-342 (R385): any GitHub release page typed, its LGPL builds listed, and 7z. See plugfetch.h.
 */
#include "rubraview/plugfetch.h"
#include "rubraview/jsonscan.h"
#include "rubraview/path.h"
#include "rubraview/pal/pal_fs.h"
#include "fulta/arc.h"

#define DLL_MAX_BYTES (256u * 1024u * 1024u)

static size_t clen(const char *s) { return proven_cstr_len(s); }

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }

static bool same_nocase(proven_u8str_view_t a, const char *b) {
    size_t n = clen(b);
    if (a.size != n) return false;
    for (size_t i = 0; i < n; ++i) if (lower((char)a.ptr[i]) != lower(b[i])) return false;
    return true;
}

static bool key_is(proven_u8str_view_t k, const char *name) {
    size_t n = clen(name);
    return k.size == n && proven_sys_mem_cmp(k.ptr, name, n) == 0;
}

static void put(char *dst, size_t cap, proven_u8str_view_t s) {
    size_t n = s.size < cap - 1 ? s.size : cap - 1;
    if (n) proven_sys_mem_copy(dst, s.ptr, n);
    dst[n] = 0;
}

static bool is_hex64(proven_u8str_view_t s) {
    if (s.size != 64) return false;
    for (size_t i = 0; i < 64; ++i) {
        char c = lower((char)s.ptr[i]);
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

static void put_hex_lower(char out[65], proven_u8str_view_t s) {
    for (size_t i = 0; i < 64; ++i) out[i] = lower((char)s.ptr[i]);
    out[64] = 0;
}

/* Digits at `*at` into `*v` (at most 3, no sign); false when there are none. */
static bool digits(const char *s, size_t n, size_t *at, int32_t *v) {
    size_t start = *at;
    int32_t x = 0;
    while (*at < n && *at - start < 3 && s[*at] >= '0' && s[*at] <= '9') x = x * 10 + (s[(*at)++] - '0');
    if (*at == start) return false;
    *v = x;
    return true;
}

static bool lit_at(const char *s, size_t n, size_t *at, const char *w) {
    size_t k = clen(w);
    if (*at + k > n || proven_sys_mem_cmp(s + *at, w, k) != 0) return false;
    *at += k;
    return true;
}

static bool contains_nocase(proven_u8str_view_t s, const char *w) {
    size_t k = clen(w);
    for (size_t i = 0; k && i + k <= s.size; ++i) {
        size_t j = 0;
        while (j < k && lower((char)s.ptr[i + j]) == w[j]) j++;
        if (j == k) return true;
    }
    return false;
}

static bool ends_nocase(proven_u8str_view_t s, const char *w) {
    size_t k = clen(w);
    return s.size >= k && same_nocase((proven_u8str_view_t){ .ptr = s.ptr + s.size - k, .size = k }, w);
}

/* RV-342 (R385.3): an LGPL shared 64-bit Windows build by its name; its version from "ffmpeg-n<M>.<m>" or
   "ffmpeg-<M>.<m>" (-1 when there is none: master). 1 such a build, 2 the same but GPL, 0 neither. */
static int build_kind(proven_u8str_view_t name, int32_t *major, int32_t *minor) {
    static const char *const NOT[] = { "linux", "arm", "mac", "osx", "darwin", "src", "source" };
    if (!(ends_nocase(name, ".zip") || ends_nocase(name, ".7z")) || !contains_nocase(name, "shared")) return 0;
    if (!(contains_nocase(name, "win64") || contains_nocase(name, "windows-x64") || contains_nocase(name, "win-x64"))) return 0;
    for (size_t i = 0; i < sizeof NOT / sizeof NOT[0]; ++i) if (contains_nocase(name, NOT[i])) return 0;
    *major = *minor = -1;
    const char *s = (const char *)name.ptr;
    size_t n = name.size, at = 0;
    if (n > 7 && same_nocase((proven_u8str_view_t){ .ptr = name.ptr, .size = 7 }, "ffmpeg-")) {
        at = 7;
        if (at < n && (s[at] == 'n' || s[at] == 'N') && at + 1 < n && s[at + 1] >= '0' && s[at + 1] <= '9') at++;
        int32_t a = 0, b = 0;
        if (digits(s, n, &at, &a) && lit_at(s, n, &at, ".") && digits(s, n, &at, &b)) { *major = a; *minor = b; }
    }
    if (contains_nocase(name, "lgpl")) return 1;
    return contains_nocase(name, "gpl") ? 2 : 0;
}

typedef struct asset {
    proven_u8str_view_t name, url, digest;
    double size;
} asset_t;

static bool read_asset(rubraview_js_t *j, asset_t *a) {
    proven_sys_mem_set(a, 0, sizeof *a);
    if (!rubraview_js_take(j, '{')) return false;
    if (rubraview_js_take(j, '}')) return true;
    for (;;) {
        proven_u8str_view_t key = { 0 };
        if (!rubraview_js_string(j, true, &key) || !rubraview_js_take(j, ':')) return false;
        rubraview_js_space(j);
        bool is_null = j->at < j->n && j->p[j->at] == 'n';
        proven_u8str_view_t *text = key_is(key, "name") ? &a->name : key_is(key, "browser_download_url") ? &a->url
                                  : key_is(key, "digest") ? &a->digest : NULL;
        if (text && !is_null) {
            if (!rubraview_js_string(j, true, text)) return false;
        } else if (key_is(key, "size") && !is_null) {
            if (!rubraview_js_number(j, &a->size)) return false;
        } else if (!rubraview_js_skip(j)) {
            return false;
        }
        if (rubraview_js_take(j, ',')) continue;
        return rubraview_js_take(j, '}');
    }
}

/* Before `b` in the list: this program's FFmpeg first, then the newer version, then the name. */
static bool goes_before(const rubraview_ffmpeg_build_t *a, const rubraview_ffmpeg_build_t *b, int32_t major) {
    bool am = a->major == major, bm = b->major == major;
    if (am != bm) return am;
    if (a->major != b->major) return a->major > b->major;
    if (a->minor != b->minor) return a->minor > b->minor;
    for (size_t i = 0; a->name[i] || b->name[i]; ++i) if (a->name[i] != b->name[i]) return (unsigned char)a->name[i] < (unsigned char)b->name[i];
    return false;
}

/* One release object: its builds into `out` (emptied first). */
static bool read_release(rubraview_js_t *j, int32_t major, rubraview_ffmpeg_builds_t *out) {
    proven_sys_mem_set(out, 0, sizeof *out);
    if (!rubraview_js_take(j, '{')) return false;
    if (rubraview_js_take(j, '}')) return true;
    for (;;) {
        proven_u8str_view_t key = { 0 };
        if (!rubraview_js_string(j, true, &key) || !rubraview_js_take(j, ':')) return false;
        rubraview_js_space(j);
        bool is_null = j->at < j->n && j->p[j->at] == 'n';
        if (key_is(key, "tag_name") && !is_null) {
            proven_u8str_view_t tag = { 0 };
            if (!rubraview_js_string(j, true, &tag)) return false;
            put(out->tag, sizeof out->tag, tag);
        } else if (key_is(key, "assets") && !is_null) {
            if (!rubraview_js_take(j, '[')) return false;
            if (!rubraview_js_take(j, ']')) {
                for (;;) {
                    asset_t a;
                    if (!read_asset(j, &a)) return false;
                    int32_t ma = -1, mi = -1;
                    int kind = build_kind(a.name, &ma, &mi);
                    bool digest = a.digest.size == 71 && proven_sys_mem_cmp(a.digest.ptr, "sha256:", 7) == 0 &&
                                  is_hex64((proven_u8str_view_t){ .ptr = a.digest.ptr + 7, .size = 64 });
                    bool usable = rubraview_fetch_url_ok(a.url) && a.url.size < sizeof out->item[0].url &&
                                  a.name.size < sizeof out->item[0].name && a.size > 0 && a.size < 1e12;
                    if (kind == 2 && usable) {
                        out->gpl++;
                    } else if (kind == 1 && usable && !digest) {
                        out->no_digest++;
                    } else if (kind == 1 && usable && ma >= 0) {   /* never master (D-418): a release's own version */
                        rubraview_ffmpeg_build_t b = { 0 };
                        put(b.name, sizeof b.name, a.name);
                        put(b.url, sizeof b.url, a.url);
                        put_hex_lower(b.sha256, (proven_u8str_view_t){ .ptr = a.digest.ptr + 7, .size = 64 });
                        b.size = (uint64_t)a.size;
                        b.major = ma;
                        b.minor = mi;
                        /* kept sorted; past the room, the last (least wanted) goes */
                        size_t at = out->count;
                        while (at > 0 && goes_before(&b, &out->item[at - 1], major)) at--;
                        if (at < RUBRAVIEW_FFMPEG_BUILDS_MAX) {
                            size_t last = out->count < RUBRAVIEW_FFMPEG_BUILDS_MAX ? out->count : RUBRAVIEW_FFMPEG_BUILDS_MAX - 1;
                            for (size_t k = last; k > at; --k) out->item[k] = out->item[k - 1];
                            out->item[at] = b;
                            if (out->count < RUBRAVIEW_FFMPEG_BUILDS_MAX) out->count++;
                        }
                    }
                    if (rubraview_js_take(j, ',')) continue;
                    if (!rubraview_js_take(j, ']')) return false;
                    break;
                }
            }
        } else if (!rubraview_js_skip(j)) {
            return false;
        }
        if (rubraview_js_take(j, ',')) continue;
        if (!rubraview_js_take(j, '}')) return false;
        break;
    }
    return true;
}

bool rubraview_ffmpeg_builds_list(proven_arena_t *arena, proven_u8str_view_t json, int32_t major, rubraview_ffmpeg_builds_t *out) {
    if (!arena || !out || json.size == 0) return false;
    proven_sys_mem_set(out, 0, sizeof *out);
    rubraview_js_t j = { .p = (const uint8_t *)json.ptr, .n = json.size, .at = 0, .arena = arena };
    if (j.n >= 3 && j.p[0] == 0xEF && j.p[1] == 0xBB && j.p[2] == 0xBF) j.at = 3;
    rubraview_js_space(&j);
    if (j.at < j.n && j.p[j.at] == '{') return read_release(&j, major, out) && out->count > 0;
    if (!rubraview_js_take(&j, '[')) return false;
    if (rubraview_js_take(&j, ']')) return false;
    size_t gpl = 0, no_digest = 0;
    for (;;) {   /* newest first, as GitHub lists them: the first that holds a build */
        if (!read_release(&j, major, out)) return false;
        gpl += out->gpl;
        no_digest += out->no_digest;
        if (out->count > 0) return true;
        if (rubraview_js_take(&j, ',')) continue;
        out->gpl = gpl;
        out->no_digest = no_digest;
        return false;
    }
}

/* ---- the address typed ---- */

static bool name_char(char c, bool repo) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || (repo && (c == '_' || c == '.'));
}

/* The next part of a path, to '/' or the end. */
static proven_u8str_view_t part_at(proven_u8str_view_t s, size_t *at) {
    size_t start = *at;
    while (*at < s.size && s.ptr[*at] != '/') (*at)++;
    proven_u8str_view_t p = { .ptr = s.ptr + start, .size = *at - start };
    if (*at < s.size) (*at)++;
    return p;
}

static bool name_ok(proven_u8str_view_t p, bool repo, size_t max) {
    if (p.size == 0 || p.size > max || key_is(p, ".") || key_is(p, "..")) return false;
    for (size_t i = 0; i < p.size; ++i) if (!name_char((char)p.ptr[i], repo)) return false;
    return true;
}

static bool tag_ok(proven_u8str_view_t p) {
    if (p.size == 0 || p.size > 80 || key_is(p, ".") || key_is(p, "..")) return false;
    for (size_t i = 0; i < p.size; ++i) {
        char c = (char)p.ptr[i];
        if (!(name_char(c, true) || c == '+')) return false;
    }
    return true;
}

bool rubraview_github_release_api(proven_u8str_view_t page, char api[512], char list_api[512]) {
    if (!api || !list_api) return false;
    api[0] = list_api[0] = 0;
    while (page.size && (page.ptr[0] == ' ' || page.ptr[0] == '\t')) { page.ptr++; page.size--; }
    while (page.size && (page.ptr[page.size - 1] == ' ' || page.ptr[page.size - 1] == '\t')) page.size--;
    if (page.size == 0 || page.size > 400) return false;
    size_t at = 0;
    if (page.size > 8 && same_nocase((proven_u8str_view_t){ .ptr = page.ptr, .size = 8 }, "https://")) at = 8;
    proven_u8str_view_t rest = { .ptr = page.ptr + at, .size = page.size - at };
    if (rest.size && rest.ptr[rest.size - 1] == '/') rest.size--;
    size_t k = 0;
    proven_u8str_view_t host = part_at(rest, &k);
    if (!same_nocase(host, "github.com") && !same_nocase(host, "www.github.com")) return false;
    proven_u8str_view_t owner = part_at(rest, &k), repo = part_at(rest, &k), releases = part_at(rest, &k);
    if (!name_ok(owner, false, 39) || !name_ok(repo, true, 100) || !key_is(releases, "releases")) return false;
    proven_u8str_view_t which = { 0 }, tag = { 0 };
    if (k < rest.size) which = part_at(rest, &k);
    if (which.size && key_is(which, "tag")) {
        tag = part_at(rest, &k);
        if (!tag_ok(tag)) return false;
    } else if (which.size && !key_is(which, "latest")) {
        return false;
    }
    if (k < rest.size) return false;   /* anything after: refused */
    int n1 = tag.size ? rubraview_fmt(api, 512, "https://api.github.com/repos/{}/{}/releases/tags/{}", PROVEN_ARG(owner), PROVEN_ARG(repo), PROVEN_ARG(tag))
                      : rubraview_fmt(api, 512, "https://api.github.com/repos/{}/{}/releases/latest", PROVEN_ARG(owner), PROVEN_ARG(repo));
    int n2 = rubraview_fmt(list_api, 512, "https://api.github.com/repos/{}/{}/releases?per_page=10", PROVEN_ARG(owner), PROVEN_ARG(repo));
    if (n1 <= 0 || n2 <= 0 || n1 >= 512 || n2 >= 512) { api[0] = list_api[0] = 0; return false; }
    return true;
}

/* The version at `s` ("4.1.1") as one number to compare, its length into `*len`; -1 when it is none. */
static int64_t version_at(proven_u8str_view_t s, size_t *len) {
    int64_t v = 0;
    size_t at = 0;
    for (int part = 0; part < 3; ++part) {
        int64_t n = 0;
        size_t digits = 0;
        while (at < s.size && s.ptr[at] >= '0' && s.ptr[at] <= '9' && digits < 4) { n = n * 10 + (s.ptr[at] - '0'); at++; digits++; }
        if (digits == 0) return -1;
        v = v * 10000 + n;
        if (part < 2 && (at >= s.size || s.ptr[at++] != '.')) return -1;
    }
    *len = at;
    return v;
}

bool rubraview_gmic_download_find(proven_u8str_view_t html, char url[256], char name[96]) {
    static const char HEAD[] = "get_file.php?file=windows/gmic_", TAIL[] = "_cli_win64.zip";
    const size_t head = sizeof HEAD - 1, tail = sizeof TAIL - 1;
    if (!url || !name) return false;
    url[0] = name[0] = 0;
    int64_t best = -1;
    for (size_t i = 0; i + head < html.size; ++i) {
        if (html.ptr[i] != 'g' || proven_sys_mem_cmp(html.ptr + i, HEAD, head) != 0) continue;
        proven_u8str_view_t rest = { .ptr = html.ptr + i + head, .size = html.size - i - head };
        size_t len = 0;
        int64_t v = version_at(rest, &len);
        if (v <= best || rest.size - len < tail || proven_sys_mem_cmp(rest.ptr + len, TAIL, tail) != 0) continue;
        best = v;
        proven_u8str_view_t version = { .ptr = rest.ptr, .size = len };
        rubraview_fmt(url, 256, "https://gmic.eu/{}{}{}", PROVEN_ARG(HEAD), PROVEN_ARG(version), PROVEN_ARG(TAIL));
        rubraview_fmt(name, 96, "gmic_{}{}", PROVEN_ARG(version), PROVEN_ARG(TAIL));
    }
    return best >= 0;
}

void rubraview_sha256_hex(const uint8_t digest[32], char hex[65]) {
    static const char H[] = "0123456789abcdef";
    for (size_t i = 0; i < 32; ++i) { hex[i * 2] = H[digest[i] >> 4]; hex[i * 2 + 1] = H[digest[i] & 15]; }
    hex[64] = 0;
}

bool rubraview_fetch_host_ok(proven_u8str_view_t host) {
    static const char *const HOSTS[] = {
        "api.github.com", "github.com", "objects.githubusercontent.com", "release-assets.githubusercontent.com",
    };
    for (size_t i = 0; i < sizeof HOSTS / sizeof HOSTS[0]; ++i) if (same_nocase(host, HOSTS[i])) return true;
    return false;
}

bool rubraview_fetch_url_ok(proven_u8str_view_t url) {
    static const char HTTPS[] = "https://";
    if (url.size <= sizeof HTTPS - 1 || url.size > 2048) return false;
    for (size_t i = 0; i < sizeof HTTPS - 1; ++i) if (lower((char)url.ptr[i]) != HTTPS[i]) return false;
    size_t at = sizeof HTTPS - 1, end = at;
    while (end < url.size && url.ptr[end] != '/' && url.ptr[end] != '?' && url.ptr[end] != '#') {
        if (url.ptr[end] == '@' || url.ptr[end] == '\\' || url.ptr[end] <= ' ') return false;   /* no user name, no tricks */
        end++;
    }
    proven_u8str_view_t host = { .ptr = url.ptr + at, .size = end - at };
    for (size_t i = 0; i < host.size; ++i) {
        if (host.ptr[i] != ':') continue;
        proven_u8str_view_t port = { .ptr = host.ptr + i + 1, .size = host.size - i - 1 };
        if (!key_is(port, "443")) return false;
        host.size = i;
        break;
    }
    return rubraview_fetch_host_ok(host);
}

/* ---- the archive (zip, 7z) ---- */

typedef struct grow {
    uint8_t *p;
    size_t   n, cap;
} grow_t;

static fulta_arc_err_t grow_write(void *ctx, const void *data, size_t n) {
    grow_t *g = (grow_t *)ctx;
    if (n > g->cap - g->n) return FULTA_ARC_ERR_LIMIT;   /* never more than the entry said */
    proven_sys_mem_copy(g->p + g->n, data, n);
    g->n += n;
    return FULTA_ARC_OK;
}

static void say(rubraview_ffmpeg_unpacked_t *out, const char *what, proven_u8str_view_t name) {
    rubraview_fmt(out->why, sizeof out->why, "{}{}{}", PROVEN_ARG(what), PROVEN_ARG(name.size ? ": " : ""), PROVEN_ARG(name));
}

/* An entry of the top folder as its rest of name; -1 outside `top`, 0 the top folder itself, 1 in it. */
static int below_top(proven_u8str_view_t name, proven_u8str_view_t top, proven_u8str_view_t *rest) {
    if (name.size <= top.size + 1 || proven_sys_mem_cmp(name.ptr, top.ptr, top.size) != 0 || name.ptr[top.size] != '/') {
        bool the_folder = (name.size == top.size || (name.size == top.size + 1 && name.ptr[top.size] == '/')) &&
                          proven_sys_mem_cmp(name.ptr, top.ptr, top.size) == 0;
        return the_folder ? 0 : -1;   /* the top folder itself, as "top" or "top/" */
    }
    *rest = (proven_u8str_view_t){ .ptr = name.ptr + top.size + 1, .size = name.size - top.size - 1 };
    return 1;
}

static bool plain_dll(proven_u8str_view_t file) {
    for (size_t i = 0; i < file.size; ++i) if (file.ptr[i] == '/' || file.ptr[i] == '\\' || file.ptr[i] == ':') return false;
    return file.size > 4 && same_nocase((proven_u8str_view_t){ .ptr = file.ptr + file.size - 4, .size = 4 }, ".dll");
}

typedef int (*entry_kind_fn)(proven_u8str_view_t name, proven_u8str_view_t top, proven_u8str_view_t *leaf);

/* What an entry is: 1 a DLL of bin, 2 the licence, 0 left out; -1 outside `top` (the whole zip refused). */
static int ffmpeg_entry(proven_u8str_view_t name, proven_u8str_view_t top, proven_u8str_view_t *leaf) {
    proven_u8str_view_t rest = { 0 };
    int in = below_top(name, top, &rest);
    if (in <= 0) return in;
    if (key_is(rest, "LICENSE.txt") || key_is(rest, "LICENSE")) { *leaf = rest; return 2; }
    if (rest.size > 8 && proven_sys_mem_cmp(rest.ptr, "bin/", 4) == 0) {
        proven_u8str_view_t file = { .ptr = rest.ptr + 4, .size = rest.size - 4 };
        if (plain_dll(file)) { *leaf = file; return 1; }
    }
    return 0;
}

/* R457.2: G'MIC's: its program and DLLs beside each other in the top folder. */
static int gmic_entry(proven_u8str_view_t name, proven_u8str_view_t top, proven_u8str_view_t *leaf) {
    proven_u8str_view_t rest = { 0 };
    int in = below_top(name, top, &rest);
    if (in <= 0) return in;
    *leaf = rest;
    if (key_is(rest, "COPYING") || key_is(rest, "README")) return 2;
    return same_nocase(rest, "gmic.exe") || plain_dll(rest) ? 1 : 0;
}

static bool unpack(proven_mem_view_t archive, proven_u8str_view_t dest_dir, entry_kind_fn entry_kind, const char *const *need, size_t need_count,
                   rubraview_ffmpeg_unpacked_t *out) {
    rubraview_ffmpeg_unpacked_t none = { 0 };
    if (!out) out = &none;
    proven_sys_mem_set(out, 0, sizeof *out);
    if (archive.size == 0 || dest_dir.size == 0 || dest_dir.size > 1024) { say(out, "nothing to unpack", (proven_u8str_view_t){ 0 }); return false; }
    fulta_arc_t *arc = NULL;
    fulta_arc_format_t format = FULTA_ARC_FORMAT_UNKNOWN;
    if (fulta_arc_open_memory(archive.ptr, archive.size, NULL, &arc) != FULTA_ARC_OK ||
        ((format = fulta_arc_format(arc)) != FULTA_ARC_FORMAT_ZIP && format != FULTA_ARC_FORMAT_7Z)) {
        if (arc) fulta_arc_close(arc);
        say(out, "not a zip or a 7z", (proven_u8str_view_t){ 0 });
        return false;
    }
    size_t count = fulta_arc_count(arc);
    const fulta_arc_entry_t *first = count ? fulta_arc_entry(arc, 0) : NULL;
    proven_u8str_view_t top = { 0 };
    if (first) {
        top = proven_u8str_view_from_cstr(first->name);
        for (size_t i = 0; i < top.size; ++i) if (top.ptr[i] == '/') { top.size = i; break; }
    }
    bool ok = top.size > 0;
    if (!ok) say(out, "the archive is empty", (proven_u8str_view_t){ 0 });
    /* First every name, so a zip with one entry out of place writes nothing. */
    for (size_t i = 0; ok && i < count; ++i) {
        const fulta_arc_entry_t *e = fulta_arc_entry(arc, i);
        proven_u8str_view_t leaf = { 0 }, name = proven_u8str_view_from_cstr(e->name);
        int kind = entry_kind(name, top, &leaf);
        if (kind < 0) { say(out, "an entry outside the build's folder", name); ok = false; }
        else if (kind > 0 && (e->size > DLL_MAX_BYTES || (e->flags & FULTA_ARC_ENTRY_SYMLINK))) { say(out, "an entry too large or a link", name); ok = false; }
    }
    for (size_t k = 0; ok && k < need_count; ++k) {
        bool there = false;
        for (size_t i = 0; i < count && !there; ++i) {
            proven_u8str_view_t leaf = { 0 };
            there = entry_kind(proven_u8str_view_from_cstr(fulta_arc_entry(arc, i)->name), top, &leaf) == 1 && same_nocase(leaf, need[k]);
        }
        if (!there) {
            /* the same library of another version ("avcodec-62.dll" for "avcodec-63.dll"): another FFmpeg */
            proven_u8str_view_t want = proven_u8str_view_from_cstr(need[k]), stem = want;
            for (size_t c = want.size; c > 0; --c) if (want.ptr[c - 1] == '-') { stem.size = c; break; }
            for (size_t i = 0; i < count && !out->other_version && stem.size < want.size; ++i) {
                proven_u8str_view_t leaf = { 0 };
                if (entry_kind(proven_u8str_view_from_cstr(fulta_arc_entry(arc, i)->name), top, &leaf) == 1 && leaf.size > stem.size) {
                    bool head = true;
                    for (size_t c = 0; c < stem.size && head; ++c) head = lower((char)leaf.ptr[c]) == lower((char)stem.ptr[c]);
                    if (head) {
                        out->other_version = true;
                        rubraview_fmt(out->why, sizeof out->why, "{}, not {}", PROVEN_ARG(leaf), PROVEN_ARG(want));
                    }
                }
            }
            if (!out->other_version) say(out, "the build lacks", want);
            ok = false;
        }
    }
    for (size_t i = 0; ok && i < count; ++i) {
        const fulta_arc_entry_t *e = fulta_arc_entry(arc, i);
        proven_u8str_view_t leaf = { 0 }, name = proven_u8str_view_from_cstr(e->name);
        int kind = entry_kind(name, top, &leaf);
        if (kind <= 0) continue;
        grow_t g = { .p = (uint8_t *)rubraview_alloc(e->size ? (size_t)e->size : 1), .n = 0, .cap = (size_t)e->size };
        if (!g.p) { say(out, "no memory for", name); ok = false; break; }
        fulta_arc_sink_t sink = { .ctx = &g, .write = grow_write };
        if (fulta_arc_extract(arc, i, &sink) != FULTA_ARC_OK || g.n != e->size) {
            say(out, "could not read", name);
            ok = false;
        } else {
            uint8_t room[4096];
            proven_arena_t a = proven_arena_create((proven_mem_mut_t){ .ptr = room, .size = sizeof room });
            proven_u8str_view_t path = rubraview_path_join(&a, dest_dir, leaf);
            if (path.size == 0 || !rubraview_pal_fs_write_file(path, (proven_u8str_view_t){ .ptr = g.p, .size = g.n })) {
                say(out, "could not write", leaf);
                ok = false;
            } else if (kind == 1) {
                out->dlls++;
            } else {
                out->licence = true;
            }
        }
        rubraview_free(g.p);
    }
    fulta_arc_close(arc);
    return ok;
}

bool rubraview_ffmpeg_unpack(proven_mem_view_t archive, proven_u8str_view_t dest_dir, const char *const *need, size_t need_count,
                             rubraview_ffmpeg_unpacked_t *out) {
    return unpack(archive, dest_dir, ffmpeg_entry, need, need_count, out);
}

bool rubraview_gmic_unpack(proven_mem_view_t archive, proven_u8str_view_t dest_dir, rubraview_ffmpeg_unpacked_t *out) {
    static const char *const NEED[] = { "gmic.exe" };
    return unpack(archive, dest_dir, gmic_entry, NEED, 1, out);
}
