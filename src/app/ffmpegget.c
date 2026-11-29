/* RV-341 (R384, D-418; owner, 2026-11-28: "네 shared lgpl 버젼으로 받습니다. microsoft store 판에서는 해당 기능을 끕니다."):
   Settings > External > FFmpeg's "Download and install": its builder's newest LGPL shared build of the release this
   program loads, found at GitHub (plugfetch.h), said and asked; then fetched, checked by SHA-256 against the
   release's own two digests, its DLLs unpacked into %LOCALAPPDATA%\Rubraview\ffmpeg\<version>-<digest>, tried in a
   child (--ffmpeg-probe), and named as the FFmpeg folder. Not in the Microsoft Store's copy. One job at a time, on a
   worker; the window polls it.
   RV-342 (R385; owner, 2026-11-29: "store 판에서도 켜고 7z도 같이 지원하고, 여러 빌드 중 하나를 선택하게 합시다 ... 깃허브
   릴리즈 latest 주소만 입력하면"; "lgpl만 지원하고 나머지는 권장대로"): the release asked is the page typed in
   video.ffmpeg_release (empty: FFmpeg-Builds'), its LGPL builds listed and the one picked fetched; and a .zip or .7z
   the user has is installed the same way, in every copy (the Store's too). The probe refuses a build that is not LGPL. */
#include "app.h"
#include "rubraview/plugfetch.h"
#include "rubraview/plugin.h"
#include "rubraview/pal/pal_http.h"
#include "rubraview/pal/pal_media.h"
#include "rubraview/pal/pal_process.h"
#include <windows.h>

#define ROOT_DIR  "%LOCALAPPDATA%\\Rubraview\\ffmpeg"
#define MARK_FILE "build.sha256"

enum { JOB_LOOK, JOB_GET, JOB_FILE };

typedef struct job {
    int kind;
    char root[1024];
    char exe[2048];
    rubraview_ffmpeg_build_t build;       /* JOB_GET: the build picked; JOB_FILE: the archive's name and digest */
    rubraview_ffmpeg_builds_t builds;     /* JOB_LOOK: what the release holds */
    char page[512];                       /* JOB_LOOK: the release page asked */
    char file[2048];                      /* JOB_FILE: the archive chosen */
    const char *need[RUBRAVIEW_FFMPEG_DLLS];
    int32_t major;
    volatile long done, stop;
    volatile long long got, total;
    HANDLE thread;
    bool ok, reused;
    char why[320];
    char installed[1024];                 /* JOB_GET: the folder made */
} job_t;

static job_t *g_job;
static rubraview_ffmpeg_builds_t g_list;   /* the builds listed in the chooser, waiting for a pick */
static double g_said_at;
static bool g_swept;

static proven_u8str_view_t view_of(const char *s) { return proven_u8str_view_from_cstr(s); }

static void copy_text(char *dst, size_t cap, proven_u8str_view_t s) {
    size_t n = s.size < cap - 1 ? s.size : cap - 1;
    if (n) proven_sys_mem_copy(dst, s.ptr, n);
    dst[n] = 0;
}

static bool address_ok(const char *url) { return rubraview_fetch_url_ok(view_of(url)); }

/* R385.4: the Store's copy keeps its builds in the package's own storage, apart from a portable copy's (whose folders
   it then never sweeps or removes), and Windows removes them with the package. */
static bool root_of(app_state_t *app, char *out, size_t cap) {
    char packaged[512];
    proven_u8str_view_t want = PROVEN_LIT(ROOT_DIR);
    if (app->packaged) {
        int n = app->package_family[0] ? rubraview_fmt(packaged, sizeof packaged, "%LOCALAPPDATA%\\Packages\\{}\\LocalCache\\Rubraview\\ffmpeg",
                                                       PROVEN_ARG(app->package_family)) : -1;
        if (n <= 0 || (size_t)n >= sizeof packaged) return false;
        want = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)packaged, .size = (size_t)n };
    }
    proven_u8str_view_t r = rubraview_pal_fs_expand_env(app->arena, want);
    if (r.size == 0 || r.size >= cap || r.ptr[0] == '%') return false;
    copy_text(out, cap, r);
    return true;
}

/* A name this module gives a folder or a file in its root: "<d>.<d>-<12 hex>" (fetched), "<d>-<12 hex>" (from an
   archive, RV-342), with ".part", or "download.part". */
static bool ours(proven_u8str_view_t name) {
    if (proven_u8str_view_eq(name, PROVEN_LIT("download.part"))) return true;
    size_t n = name.size;
    if (n > 5 && proven_sys_mem_cmp(name.ptr + n - 5, ".part", 5) == 0) n -= 5;
    size_t at = 0, d1 = 0, d2 = 0, h = 0;
    while (at < n && name.ptr[at] >= '0' && name.ptr[at] <= '9') { at++; d1++; }
    if (!d1 || at >= n) return false;
    if (name.ptr[at] == '.') {
        at++;
        while (at < n && name.ptr[at] >= '0' && name.ptr[at] <= '9') { at++; d2++; }
        if (!d2) return false;
    }
    if (at >= n || name.ptr[at++] != '-') return false;
    while (at < n && ((name.ptr[at] >= '0' && name.ptr[at] <= '9') || (name.ptr[at] >= 'a' && name.ptr[at] <= 'f'))) { at++; h++; }
    return h == 12 && at == n;
}

static proven_u8str_view_t chosen_dir(app_state_t *app) {
    return rubraview_pal_fs_expand_env(app->arena, rubraview_path_typed_folder(rubraview_settings_get_text(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("ffmpeg_dir"))));
}

/* The FFmpeg folder is one this module made. */
static bool chosen_is_ours(app_state_t *app, const char *root) {
    proven_u8str_view_t dir = chosen_dir(app);
    return dir.size > 0 && rubraview_path_same(rubraview_path_dirname(dir), view_of(root)) && ours(rubraview_path_basename(dir));
}

/* The digest written beside the DLLs of the build in the FFmpeg folder, "" when it is not ours. */
static void installed_digest(app_state_t *app, const char *root, char hex[65]) {
    hex[0] = 0;
    if (!chosen_is_ours(app, root)) return;
    proven_u8str_view_t mark = rubraview_path_join(app->arena, chosen_dir(app), PROVEN_LIT(MARK_FILE));
    proven_u8str_view_t text = rubraview_pal_fs_read_file(app->arena, mark, 4096);
    if (text.size >= 64) {
        proven_u8str_view_t h = { .ptr = text.ptr, .size = 64 };
        copy_text(hex, 65, h);
    }
}

/* Every folder and file of ours in the root but the one in `keep` (the FFmpeg folder: it may be loaded). */
static void sweep(app_state_t *app, const char *root, proven_u8str_view_t keep) {
    rubraview_fs_listing_t list = rubraview_pal_fs_list_dir(app->arena, view_of(root));
    for (size_t i = 0; i < list.count; ++i) {
        const rubraview_fs_entry_t *e = &list.entries[i];
        if (!ours(e->name) || (keep.size && rubraview_path_same(e->path, keep))) continue;
        if (e->is_directory) (void)rubraview_pal_fs_delete_tree(e->path);
        else (void)rubraview_pal_fs_delete(e->path);
    }
}

/* ---- the worker ---- */

static void fail(job_t *j, const char *what, const char *detail) {
    rubraview_fmt(j->why, sizeof j->why, "{}{}{}", PROVEN_ARG(what), PROVEN_ARG(detail && detail[0] ? ": " : ""), PROVEN_ARG(detail ? detail : ""));
    j->ok = false;
}

/* GitHub's answer for `url`, its builds into `out`; false (with why) when it could not be asked. */
static bool ask_release(job_t *j, const char *url, rubraview_ffmpeg_builds_t *out) {
    rubraview_http_reply_t r;
    rubraview_http_get_t how = { .url = url, .header = "Accept: application/vnd.github+json",
                                 .timeout_ms = 20000, .max_bytes = 8u * 1024u * 1024u, .address_ok = address_ok, .stop = &j->stop };
    if (!rubraview_pal_http_get(&how, &r)) {
        if (r.status == 403 || r.status == 429)   /* GitHub's limit for questions without an account: 60 an hour */
            fail(j, T("GitHub allows 60 questions an hour from one address and they are used up: try again later"), r.why);
        else fail(j, T("could not ask GitHub for FFmpeg's builds"), r.why);
        return false;
    }
    size_t room = r.size * 2 + 65536;
    uint8_t *mem = (uint8_t *)rubraview_alloc(room);
    if (mem) {
        proven_arena_t a = proven_arena_create((proven_mem_mut_t){ .ptr = mem, .size = room });
        (void)rubraview_ffmpeg_builds_list(&a, (proven_u8str_view_t){ .ptr = r.body, .size = r.size }, j->major, out);
        rubraview_free(mem);
    }
    rubraview_pal_http_free(&r);
    return true;
}

/* R385.2: the page typed, to GitHub's API; its latest release, and when that holds no build (FFmpeg-Builds' dated
   autobuilds) the newest of the ten before it that does. Only LGPL builds with a digest are listed (R385.3). */
static void look(job_t *j) {
    char api[512], list_api[512];
    if (!rubraview_github_release_api(view_of(j->page), api, list_api)) {
        fail(j, T("not a GitHub release page (github.com/<owner>/<repo>/releases/latest or .../releases/tag/<tag>)"), j->page);
        return;
    }
    if (!ask_release(j, api, &j->builds)) return;
    bool tagged = !proven_u8str_view_ends_with(view_of(api), PROVEN_LIT("/releases/latest"));
    size_t gpl = j->builds.gpl, no_digest = j->builds.no_digest;
    if (j->builds.count == 0 && !tagged) {
        if (!ask_release(j, list_api, &j->builds)) return;
        gpl += j->builds.gpl;
        no_digest += j->builds.no_digest;
    }
    if (j->builds.count == 0) {
        fail(j, gpl && !no_digest ? T("this release has only GPL builds of FFmpeg: Rubraview installs LGPL ones")
                : no_digest ? T("GitHub gives no SHA-256 for this release's LGPL builds, so they are not offered")
                : T("no LGPL shared 64-bit Windows build of FFmpeg was found in this release"), j->page);
        return;
    }
    j->ok = true;
}

static bool file_digest(const char *path, char hex[65]) {
    rubraview_fs_mapping_t m;
    if (!rubraview_pal_fs_map(view_of(path), &m)) return false;
    uint8_t d[32];
    rubraview_sha256((proven_mem_view_t){ .ptr = m.data, .size = (size_t)m.size }, d);
    rubraview_pal_fs_unmap(&m);
    rubraview_sha256_hex(d, hex);
    return true;
}

/* The VM's checks (R384.2): RUBRAVIEW_FETCH_FAULT=damage changes a byte of the download before its digest is taken,
   =noload spoils a DLL after the unpack, before the probe. Either can only make a check fail: the address, the
   digest asked for and the checks themselves stay. */
static bool fault_is(const char *word) {
    char v[16];
    DWORD n = GetEnvironmentVariableA("RUBRAVIEW_FETCH_FAULT", v, sizeof v);
    return n > 0 && n < sizeof v && rubraview_cstr_cmp(v, word) == 0;
}

static void damage(const char *path) {
    WCHAR w[1200];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1200)) return;
    HANDLE f = CreateFileW(w, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER size, at;
    uint8_t b = 0;
    DWORD io = 0;
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0) {
        at.QuadPart = size.QuadPart / 2;
        if (SetFilePointerEx(f, at, NULL, FILE_BEGIN) && ReadFile(f, &b, 1, &io, NULL) && io == 1) {
            b ^= 0xFF;
            if (SetFilePointerEx(f, at, NULL, FILE_BEGIN)) (void)WriteFile(f, &b, 1, &io, NULL);
        }
    }
    CloseHandle(f);
}

/* `dir` loads as this program's FFmpeg, tried in a child: a DLL that will not load, or breaks, ends only that process. */
static bool probe(job_t *j, proven_u8str_view_t dir, int *code) {
    char cmd[3300];
    *code = -1;
    int cn = rubraview_fmt(cmd, sizeof cmd, "\"{}\" --ffmpeg-probe \"{}\"", PROVEN_ARG(j->exe), PROVEN_ARG(dir));
    return cn > 0 && rubraview_pal_process_run_wait((proven_u8str_view_t){ .ptr = (const proven_byte_t *)cmd, .size = (size_t)cn }, 30000, code) && *code == 0;
}

/* A folder of this very build left from before (removed while its DLLs were in use, or named no longer) is whole:
   its mark gives the build's full digest and every DLL this program needs is there, and it loads. */
static bool whole(job_t *j, proven_arena_t *a, proven_u8str_view_t dir) {
    proven_u8str_view_t text = rubraview_pal_fs_read_file(a, rubraview_path_join(a, dir, PROVEN_LIT(MARK_FILE)), 4096);
    if (text.size < 64 || proven_sys_mem_cmp(text.ptr, j->build.sha256, 64) != 0) return false;
    for (size_t i = 0; i < RUBRAVIEW_FFMPEG_DLLS; ++i)
        if (!rubraview_pal_fs_exists(rubraview_path_join(a, dir, view_of(j->need[i])))) return false;
    int code;
    return probe(j, dir, &code);
}

/* The folder this build goes to; decided before anything is fetched or unpacked (R384.3): this build's folder is
   already here when it was removed while in use, or named no longer. Whole, it is named again (true, j->reused);
   else it goes, and when it cannot (a DLL of it is still loaded, in this process or a child) the job fails.
   False with `*go` set: carry on into `final_dir`. */
static bool decided(job_t *j, proven_arena_t *a, char *leaf, size_t leaf_cap, proven_u8str_view_t *final_dir, bool *go) {
    *go = false;
    proven_u8str_view_t root = view_of(j->root);
    if (!rubraview_pal_fs_make_dirs(root)) { fail(j, T("could not make the folder"), j->root); return false; }
    proven_u8str_view_t short_digest = { .ptr = (const proven_byte_t *)j->build.sha256, .size = 12 };
    if (j->kind == JOB_FILE) rubraview_fmt(leaf, leaf_cap, "{}-{}", PROVEN_ARG(j->major), PROVEN_ARG(short_digest));
    else rubraview_fmt(leaf, leaf_cap, "{}.{}-{}", PROVEN_ARG(j->build.major < 0 ? j->major : j->build.major),
                       PROVEN_ARG(j->build.minor < 0 ? 0 : j->build.minor), PROVEN_ARG(short_digest));
    *final_dir = rubraview_path_join(a, root, view_of(leaf));
    if (rubraview_pal_fs_exists(*final_dir)) {
        if (whole(j, a, *final_dir)) {
            copy_text(j->installed, sizeof j->installed, *final_dir);
            j->reused = j->ok = true;
            return true;
        }
        if (!rubraview_pal_fs_delete_tree(*final_dir)) {
            fail(j, T("this build's folder is still in use from before: start Rubraview again, then install"), leaf);
            return false;
        }
    }
    *go = true;
    return false;
}

/* The archive's DLLs into "<leaf>.part", marked, tried in a child, then named `final_dir`. */
static void install_from(job_t *j, proven_arena_t *a, proven_u8str_view_t archive, const char *leaf, proven_u8str_view_t final_dir) {
    char leaf_part[80];
    rubraview_fmt(leaf_part, sizeof leaf_part, "{}.part", PROVEN_ARG(leaf));
    proven_u8str_view_t dest = rubraview_path_join(a, view_of(j->root), view_of(leaf_part));
    if (rubraview_pal_fs_exists(dest)) (void)rubraview_pal_fs_delete_tree(dest);
    bool unpacked = false, mapped = false;
    rubraview_ffmpeg_unpacked_t u = { 0 };
    if (rubraview_pal_fs_make_dirs(dest)) {
        rubraview_fs_mapping_t m;
        if (rubraview_pal_fs_map(archive, &m)) {
            mapped = true;
            unpacked = rubraview_ffmpeg_unpack((proven_mem_view_t){ .ptr = m.data, .size = (size_t)m.size }, dest, j->need, RUBRAVIEW_FFMPEG_DLLS, &u);
            rubraview_pal_fs_unmap(&m);
        }
    }
    if (!unpacked) {
        (void)rubraview_pal_fs_delete_tree(dest);
        char ver[24];
        rubraview_fmt(ver, sizeof ver, "{}", PROVEN_ARG(j->major));
        if (!mapped) fail(j, T("could not read the archive"), j->kind == JOB_FILE ? j->file : "");
        else if (u.other_version) {
            char what[320];
            rubraview_fmt(what, sizeof what, T("this is another FFmpeg than the one this Rubraview loads ({})"), PROVEN_ARG(ver));
            fail(j, what, u.why);
        } else fail(j, T("could not unpack the build"), u.why);
        return;
    }
    char mark[256];
    int mk = rubraview_fmt(mark, sizeof mark, "{}  {}\n", PROVEN_ARG(j->build.sha256), PROVEN_ARG(j->build.name));
    (void)rubraview_pal_fs_write_file(rubraview_path_join(a, dest, PROVEN_LIT(MARK_FILE)), (proven_u8str_view_t){ .ptr = (const proven_byte_t *)mark, .size = mk > 0 ? (size_t)mk : 0 });
    if (fault_is("noload")) (void)rubraview_pal_fs_write_file(rubraview_path_join(a, dest, view_of(j->need[0])), PROVEN_LIT("MZ spoiled for a check"));
    int code;
    if (!probe(j, dest, &code)) {   /* tried in a child before it is named */
        (void)rubraview_pal_fs_delete_tree(dest);
        if (code == 4) { fail(j, T("this FFmpeg is not an LGPL build: Rubraview installs only LGPL ones (it was removed)"), j->build.name); return; }
        char c[24];
        rubraview_fmt(c, sizeof c, "{}", PROVEN_ARG(code));
        fail(j, T("the fetched FFmpeg would not load (it was removed)"), c);
        return;
    }
    if (!rubraview_pal_fs_move(dest, final_dir)) { (void)rubraview_pal_fs_delete_tree(dest); fail(j, T("could not make the folder"), leaf); return; }
    copy_text(j->installed, sizeof j->installed, final_dir);
    j->ok = true;
}

static void get(job_t *j) {
    uint8_t room[16384];
    proven_arena_t a = proven_arena_create((proven_mem_mut_t){ .ptr = room, .size = sizeof room });
    rubraview_http_reply_t r;
    if (j->build.sums_url[0]) {   /* the release's own checksums file, when it has one, must agree with GitHub's digest */
        rubraview_http_get_t sums = { .url = j->build.sums_url, .timeout_ms = 20000, .max_bytes = 1024u * 1024u, .address_ok = address_ok, .stop = &j->stop };
        if (!rubraview_pal_http_get(&sums, &r)) { fail(j, T("could not read the release's checksums"), r.why); return; }
        char hex[65];
        bool listed = rubraview_sha256_sums_find((proven_u8str_view_t){ .ptr = r.body, .size = r.size }, j->build.name, hex);
        rubraview_pal_http_free(&r);
        if (!listed || rubraview_cstr_cmp(hex, j->build.sha256) != 0) { fail(j, T("the release's two checksums of the build differ: nothing fetched"), j->build.name); return; }
    }
    char leaf[64];
    proven_u8str_view_t final_dir;
    bool go;
    if (decided(j, &a, leaf, sizeof leaf, &final_dir, &go) || !go) return;
    proven_u8str_view_t part = rubraview_path_join(&a, view_of(j->root), PROVEN_LIT("download.part"));
    char part_c[1100];
    copy_text(part_c, sizeof part_c, part);
    rubraview_http_get_t how = { .url = j->build.url, .timeout_ms = 60000, .max_bytes = j->build.size + 4096u, .to_file = part_c,
                                 .address_ok = address_ok, .got = &j->got, .total = &j->total, .stop = &j->stop };
    if (!rubraview_pal_http_get(&how, &r)) { fail(j, T("the download failed"), r.why); return; }
    if (fault_is("damage")) damage(part_c);
    char hex[65];
    if (!file_digest(part_c, hex) || rubraview_cstr_cmp(hex, j->build.sha256) != 0) {
        (void)rubraview_pal_fs_delete(part);
        fail(j, T("the downloaded file is not the one the release lists (its SHA-256 differs): it was removed"), j->build.name);
        return;
    }
    install_from(j, &a, part, leaf, final_dir);
    (void)rubraview_pal_fs_delete(part);
}

/* R385.1: an archive the user has (a zip or a 7z, read in place, never changed): no digest to check it against, its
   own names the folder; then as a fetched build. */
static void from_file(job_t *j) {
    uint8_t room[16384];
    proven_arena_t a = proven_arena_create((proven_mem_mut_t){ .ptr = room, .size = sizeof room });
    proven_u8str_view_t file = view_of(j->file);
    copy_text(j->build.name, sizeof j->build.name, rubraview_path_basename(file));
    if (!file_digest(j->file, j->build.sha256)) { fail(j, T("could not read the archive"), j->file); return; }
    char leaf[64];
    proven_u8str_view_t final_dir;
    bool go;
    if (decided(j, &a, leaf, sizeof leaf, &final_dir, &go) || !go) return;
    install_from(j, &a, file, leaf, final_dir);
}

static DWORD WINAPI job_main(LPVOID p) {
    job_t *j = (job_t *)p;
    if (j->kind == JOB_LOOK) look(j);
    else if (j->kind == JOB_FILE) from_file(j);
    else get(j);
    InterlockedExchange(&j->done, 1);
    return 0;
}

/* `build` for JOB_GET, `text` the page (JOB_LOOK) or the archive (JOB_FILE). */
static job_t *job_start(app_state_t *app, int kind, const rubraview_ffmpeg_build_t *build, proven_u8str_view_t text) {
    job_t *j = (job_t *)rubraview_alloc_zero(1, sizeof *j);
    if (!j) return NULL;
    j->kind = kind;
    j->major = rubraview_pal_ffmpeg_release_major();
    for (size_t i = 0; i < RUBRAVIEW_FFMPEG_DLLS; ++i) j->need[i] = rubraview_pal_ffmpeg_dll_name(i);
    if (!root_of(app, j->root, sizeof j->root)) { rubraview_free(j); return NULL; }
    copy_text(j->exe, sizeof j->exe, rubraview_pal_process_executable(app->arena));
    if (build) j->build = *build;
    if (kind == JOB_LOOK) copy_text(j->page, sizeof j->page, text);
    if (kind == JOB_FILE) {
        if (text.size >= sizeof j->file) { rubraview_free(j); return NULL; }
        copy_text(j->file, sizeof j->file, text);
    }
    j->thread = CreateThread(NULL, 0, job_main, j, 0, NULL);
    if (!j->thread) { rubraview_free(j); return NULL; }
    g_job = j;
    return j;
}

static void say_size(char *out, size_t cap, uint64_t bytes) {
    rubraview_fmt(out, cap, "{}.{} MB", PROVEN_ARG(bytes / 1000000u), PROVEN_ARG((bytes % 1000000u) / 100000u));
}

/* ---- the window's side ---- */

static void finished(app_state_t *app, job_t *j) {
    if (!j->ok) {
        char line[512];
        rubraview_fmt(line, sizeof line, "{}", PROVEN_ARG(j->why));
        settings_say(app, line);
        return;
    }
    if (j->kind == JOB_LOOK) {   /* R385.3: the builds, one a line; the pick is the answer */
        char have[65];
        installed_digest(app, j->root, have);
        g_list = j->builds;
        static char rows[RUBRAVIEW_FFMPEG_BUILDS_MAX][96];
        const char *ptrs[RUBRAVIEW_FFMPEG_BUILDS_MAX];
        for (size_t i = 0; i < g_list.count; ++i) {
            const rubraview_ffmpeg_build_t *b = &g_list.item[i];
            char size[32], ver[24];
            say_size(size, sizeof size, b->size);
            rubraview_fmt(ver, sizeof ver, "{}.{}", PROVEN_ARG(b->major), PROVEN_ARG(b->minor));
            const char *note = have[0] && rubraview_cstr_cmp(have, b->sha256) == 0 ? T("  (installed)")
                             : b->major != j->major ? T("  (another release: will not load)") : "";
            rubraview_fmt(rows[i], sizeof rows[i], "{}  {}{}  {}", PROVEN_ARG(ver), PROVEN_ARG(size), PROVEN_ARG(note), PROVEN_ARG(b->name));   /* the name last: only it is cut */
            ptrs[i] = rows[i];
        }
        char title[96];
        rubraview_fmt(title, sizeof title, T("FFmpeg's LGPL builds in {}: pick one"), PROVEN_ARG(g_list.tag[0] ? g_list.tag : "?"));
        chooser_open_ffbuilds(app, title, ptrs, g_list.count);
        settings_say(app, T("pick the build to install from the list (Esc: none)"));
        return;
    }
    /* Named; the folders are given to the loader at the next pass. An FFmpeg already loaded (here or in its own
       process) stays for the run, so an older build of ours is not touched now: the next start sweeps it. */
    rubraview_settings_set_text(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("ffmpeg_dir"), app_keep(app, view_of(j->installed)));   /* the job is freed next: the settings keep a view */
    settings_took_effect(app);   /* the loader and its child told now, as a folder typed in the row is */
    settings_write_if_changed(app, false);
    char line[512];
    if (j->reused)
        rubraview_fmt(line, sizeof line, T("FFmpeg from {} was still here from before, whole: named as the FFmpeg folder again, nothing fetched"),
                      PROVEN_ARG(j->build.name));
    else
        rubraview_fmt(line, sizeof line, T("FFmpeg from {} installed and named as the FFmpeg folder (one already in use stays until Rubraview starts again)"),
                      PROVEN_ARG(j->build.name));
    settings_say(app, line);
}

void ffmpegget_poll(app_state_t *app) {
    if (!g_swept && app->settings_path.size > 0) {   /* left behind: a build no longer named, a broken download */
        g_swept = true;
        char root[1024];
        if (root_of(app, root, sizeof root) && rubraview_pal_fs_exists(view_of(root)))
            sweep(app, root, chosen_is_ours(app, root) ? chosen_dir(app) : PROVEN_LIT(""));
    }
    if (!g_job) return;
    job_t *j = g_job;
    if (InterlockedCompareExchange(&j->done, 0, 0)) {
        WaitForSingleObject(j->thread, INFINITE);
        CloseHandle(j->thread);
        g_job = NULL;
        finished(app, j);
        rubraview_free(j);
        return;
    }
    double now = rubraview_pal_time_now_seconds();
    if (j->kind == JOB_GET && now - g_said_at > 0.5) {
        g_said_at = now;
        char got[32], all[32], line[256];
        long long total = j->total;
        say_size(got, sizeof got, (uint64_t)j->got);
        say_size(all, sizeof all, total > 0 ? (uint64_t)total : j->build.size);
        rubraview_fmt(line, sizeof line, T("downloading FFmpeg: {} of {} (choose Find builds and install again to stop)"), PROVEN_ARG(got), PROVEN_ARG(all));
        settings_say(app, line);
    }
}

/* A job is running: say which, and a press on Find stops a download. True when one is. */
static bool busy(app_state_t *app, bool stop_download) {
    if (!g_job) return false;
    if (g_job->kind == JOB_GET && stop_download) { InterlockedExchange(&g_job->stop, 1); settings_say(app, T("stopping the download...")); }
    else if (g_job->kind == JOB_GET) settings_say(app, T("FFmpeg is being downloaded: wait for it, or stop it first"));
    else if (g_job->kind == JOB_FILE) settings_say(app, T("an FFmpeg archive is being unpacked..."));
    else settings_say(app, T("asking GitHub for FFmpeg's builds..."));
    return true;
}

void ffmpegget_install(app_state_t *app) {
    if (app->packaged) {   /* D-418, R385.4: the Store's copy fetches no code */
        settings_say(app, T("the Microsoft Store's copy does not download FFmpeg: install it from an archive you have"));
        return;
    }
    if (busy(app, true)) return;
    proven_u8str_view_t page = rubraview_settings_get_text(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("ffmpeg_release"));
    while (page.size && (page.ptr[0] == ' ' || page.ptr[0] == '\t')) { page.ptr++; page.size--; }
    if (page.size == 0) page = PROVEN_LIT(RUBRAVIEW_FFMPEG_RELEASE_DEFAULT);
    if (job_start(app, JOB_LOOK, NULL, page)) settings_say(app, T("asking GitHub for FFmpeg's builds..."));
    else settings_say(app, T("could not start the download"));
}

/* R385.3: the row picked in the list of builds. */
void ffmpegget_pick(app_state_t *app, size_t index) {
    if (index >= g_list.count || app->packaged || busy(app, false)) return;
    const rubraview_ffmpeg_build_t *b = &g_list.item[index];
    int32_t major = rubraview_pal_ffmpeg_release_major();
    if (b->major != major) {
        char line[320];
        rubraview_fmt(line, sizeof line, T("FFmpeg {}.{} is not the release this Rubraview loads ({}): pick a {} build"),
                      PROVEN_ARG(b->major), PROVEN_ARG(b->minor), PROVEN_ARG(major), PROVEN_ARG(major));
        settings_say(app, line);
        return;
    }
    char root[1024], have[65];
    if (root_of(app, root, sizeof root)) {
        installed_digest(app, root, have);
        if (have[0] && rubraview_cstr_cmp(have, b->sha256) == 0) { settings_say(app, T("this build is the one installed")); return; }
    }
    if (job_start(app, JOB_GET, b, PROVEN_LIT(""))) settings_say(app, T("downloading FFmpeg..."));
    else settings_say(app, T("could not start the download"));
}

static void archive_chosen(app_state_t *app, void *ctx, bool accepted, const proven_u8str_view_t *paths, size_t count, uint32_t filter) {
    (void)ctx; (void)filter;
    if (!accepted || count == 0) return;
    if (busy(app, false)) return;
    if (job_start(app, JOB_FILE, NULL, paths[0])) settings_say(app, T("an FFmpeg archive is being unpacked..."));
    else settings_say(app, T("could not read the archive"));
}

/* R385.1: a .zip or .7z of an LGPL shared build the user has, chosen in Rubraview's own window; every copy. */
void ffmpegget_archive(app_state_t *app) {
    if (busy(app, false)) return;
    const rubraview_file_filter_t FILTERS[] = { { T("FFmpeg build (*.zip, *.7z)"), "*.zip;*.7z" } };
    choose_opts_t o = { .mode = RUBRAVIEW_CHOOSE_FILE, .title = T("Install FFmpeg from an archive"), .filters = FILTERS, .filter_count = 1,
                        .over = rubraview_pal_window_native_handle(app->settings_window) };
    (void)choose_ask(app, &o, archive_chosen, NULL);
}

void ffmpegget_remove(app_state_t *app) {
    char root[1024];
    if (!root_of(app, root, sizeof root) || !chosen_is_ours(app, root)) {
        settings_say(app, T("the FFmpeg folder is not one Rubraview installed: nothing removed"));
        return;
    }
    rubraview_settings_set_text(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("ffmpeg_dir"), PROVEN_LIT(""));
    settings_took_effect(app);
    settings_write_if_changed(app, false);
    sweep(app, root, PROVEN_LIT(""));   /* a DLL in use cannot be removed: what is left goes at the next start */
    settings_say(app, T("the FFmpeg Rubraview installed was removed (what is in use goes when Rubraview starts again)"));
}
