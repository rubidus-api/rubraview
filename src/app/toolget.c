/* RV-408 (R457, D-454; owner, 2026-12-25: "gmic와 ffmpeg 둘 다 파일을 링크로 바로 내려받고, 그 파일을 파일 선택기로 선택하게
   하여 자동 설치하는 방향으로 갑시다"): Settings > External: FFmpeg's and G'MIC's Download asks the maker for the newest
   file's address and gives it to the browser; Install takes the file the user picks, unpacks it into the folder named
   (tools.folder; empty: %LOCALAPPDATA%\Rubraview), tries it in a process of its own, and names it. Rubraview downloads
   no program, so every copy works the same, the Microsoft Store's too. One job at a time, on a worker; the window
   polls it. FFmpeg's builds are LGPL ones only (R385: the probe asks the DLLs). */
#include "app.h"
#include "rubraview/plugfetch.h"
#include "rubraview/plugin.h"
#include "rubraview/pal/pal_http.h"
#include "rubraview/pal/pal_gmic.h"
#include "rubraview/pal/pal_media.h"
#include "rubraview/pal/pal_process.h"
#include <windows.h>

#define BASE_DIR  "%LOCALAPPDATA%\\Rubraview"
#define MARK_FILE "build.sha256"

enum { JOB_LINK, JOB_FILE };

/* The two tools: their folder's name in the base, and the setting that names the one in use. */
typedef struct tool {
    const char *name, *folder, *section, *key;
} tool_t;
static const tool_t TOOLS[TOOL_COUNT] = {
    [TOOL_FFMPEG] = { "FFmpeg", "ffmpeg", "video", "ffmpeg_dir" },
    [TOOL_GMIC]   = { "G'MIC",  "gmic",   "gmic",  "path" },
};

typedef struct job {
    int kind, tool;
    char root[1024];
    char exe[2048];
    char page[512];                       /* JOB_LINK: the page asked; opened itself when it names no file */
    char url[512];                        /* JOB_LINK: the file's address */
    char file[2048];                      /* JOB_FILE: the archive chosen */
    char name[160], sha256[65];           /* the file's name; its digest (as GitHub gives it, or as it is) */
    const char *need[RUBRAVIEW_FFMPEG_DLLS];
    int32_t major;
    volatile long done, stop;
    HANDLE thread;
    bool ok, reused, refused;             /* refused: the page typed is no release page, nothing is opened */
    char why[320];
    char installed[1024];                 /* JOB_FILE: the folder made */
} job_t;

static job_t *g_job;
static char g_listed[65];                 /* the digest GitHub gave the FFmpeg last sent to the browser */
static bool g_swept;

static proven_u8str_view_t view_of(const char *s) { return proven_u8str_view_from_cstr(s); }

static void copy_text(char *dst, size_t cap, proven_u8str_view_t s) {
    size_t n = s.size < cap - 1 ? s.size : cap - 1;
    if (n) proven_sys_mem_copy(dst, s.ptr, n);
    dst[n] = 0;
}

static bool address_ok(const char *url) { return rubraview_fetch_url_ok(view_of(url)); }

/* Where `tool`'s builds go: in the folder the user names (tools.folder), else in Local AppData; there the Store's copy
   uses the package's own storage by its real path (R385.4), which Windows removes with the package. */
static bool root_of(app_state_t *app, int tool, char *out, size_t cap) {
    proven_u8str_view_t base = rubraview_pal_fs_expand_env(app->arena,
        rubraview_path_typed_folder(rubraview_settings_get_text(&app->settings, PROVEN_LIT("tools"), PROVEN_LIT("folder"))));
    if (base.size == 0) {
        char packaged[512];
        proven_u8str_view_t want = PROVEN_LIT(BASE_DIR);
        if (app->packaged) {
            int n = app->package_family[0] ? rubraview_fmt(packaged, sizeof packaged, "%LOCALAPPDATA%\\Packages\\{}\\LocalCache\\Rubraview",
                                                           PROVEN_ARG(app->package_family)) : -1;
            if (n <= 0 || (size_t)n >= sizeof packaged) return false;
            want = (proven_u8str_view_t){ .ptr = (const proven_byte_t *)packaged, .size = (size_t)n };
        }
        base = rubraview_pal_fs_expand_env(app->arena, want);
    }
    if (base.size == 0 || base.ptr[0] == '%') return false;
    proven_u8str_view_t r = rubraview_path_join(app->arena, base, view_of(TOOLS[tool].folder));
    if (r.size == 0 || r.size >= cap) return false;
    copy_text(out, cap, r);
    for (char *p = out; *p; ++p) if (*p == '/') *p = '\\';
    return true;
}

/* A name this module gives a build's folder: "<d>-<12 hex>", or "<d>.<d>-<12 hex>" as older versions fetched it. */
static bool build_name(proven_u8str_view_t name) {
    size_t n = name.size, at = 0, d1 = 0, d2 = 0, h = 0;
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

/* `dir` is a build this module installed, wherever: its name, its parent's and the mark in it. */
static bool ours(app_state_t *app, int tool, proven_u8str_view_t dir) {
    return dir.size > 0 && build_name(rubraview_path_basename(dir)) &&
           proven_u8str_view_eq_ascii_ci(rubraview_path_basename(rubraview_path_dirname(dir)), view_of(TOOLS[tool].folder)) &&
           rubraview_pal_fs_exists(rubraview_path_join(app->arena, dir, PROVEN_LIT(MARK_FILE)));
}

static proven_u8str_view_t chosen_dir(app_state_t *app, int tool) {
    return rubraview_pal_fs_expand_env(app->arena, rubraview_path_typed_folder(rubraview_settings_get_text(&app->settings, view_of(TOOLS[tool].section), view_of(TOOLS[tool].key))));
}

static void choose_dir(app_state_t *app, int tool, proven_u8str_view_t dir) {
    rubraview_settings_set_text(&app->settings, view_of(TOOLS[tool].section), view_of(TOOLS[tool].key), dir);
    settings_took_effect(app);   /* the loader and its child told now, as a folder typed in the row is */
}

/* A build of ours no longer named goes. FFmpeg's DLLs may be loaded for the rest of the run: noted, and deleted at the
   next start. Only this one folder: another copy of Rubraview may use the others. */
static void discard(app_state_t *app, int tool, proven_u8str_view_t dir) {
    if (!ours(app, tool, dir) || rubraview_path_same(dir, chosen_dir(app, tool))) return;
    if (tool != TOOL_FFMPEG) { (void)rubraview_pal_fs_delete_tree(dir); return; }
    proven_u8str_view_t noted = rubraview_settings_get_text(&app->settings, PROVEN_LIT("tools"), PROVEN_LIT("ffmpeg_old"));
    char list[2048];   /* "|" between them: no path holds one */
    int n = rubraview_fmt(list, sizeof list, "{}{}{}", PROVEN_ARG(noted), PROVEN_ARG(noted.size ? "|" : ""), PROVEN_ARG(dir));
    if (n > 0 && (size_t)n < sizeof list) rubraview_settings_set_text(&app->settings, PROVEN_LIT("tools"), PROVEN_LIT("ffmpeg_old"), app_keep(app, view_of(list)));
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
    if (!rubraview_pal_http_get(&how, &r)) { fail(j, T("could not ask GitHub for FFmpeg's builds"), r.why); return false; }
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
   autobuilds) the newest of the ten before it that does. The first build listed is the newest this program loads. */
static void link_ffmpeg(job_t *j) {
    char api[512], list_api[512];
    if (!rubraview_github_release_api(view_of(j->page), api, list_api)) {
        fail(j, T("not a GitHub release page (github.com/<owner>/<repo>/releases/latest or .../releases/tag/<tag>)"), j->page);
        j->refused = true;
        return;
    }
    rubraview_ffmpeg_builds_t *b = (rubraview_ffmpeg_builds_t *)rubraview_alloc_zero(1, sizeof *b);
    if (!b) { fail(j, T("could not ask GitHub for FFmpeg's builds"), ""); return; }
    bool asked = ask_release(j, api, b);
    if (asked && b->count == 0 && proven_u8str_view_ends_with(view_of(api), PROVEN_LIT("/releases/latest"))) asked = ask_release(j, list_api, b);
    if (asked && b->count > 0 && b->item[0].major == j->major) {
        copy_text(j->url, sizeof j->url, view_of(b->item[0].url));
        copy_text(j->name, sizeof j->name, view_of(b->item[0].name));
        copy_text(j->sha256, sizeof j->sha256, view_of(b->item[0].sha256));
        j->ok = true;
    } else if (asked) {
        fail(j, T("no LGPL shared 64-bit Windows build of the FFmpeg this Rubraview loads was found in this release"), "");
    }
    rubraview_free(b);
}

static bool gmic_address_ok(const char *url) { return rubraview_cstr_cmp(url, RUBRAVIEW_GMIC_PAGE) == 0; }

/* R457.1: gmic.eu's download page names the newest file; its address carries the version. */
static void link_gmic(job_t *j) {
    rubraview_http_reply_t r;
    rubraview_http_get_t how = { .url = RUBRAVIEW_GMIC_PAGE, .timeout_ms = 20000, .max_bytes = 4u * 1024u * 1024u, .address_ok = gmic_address_ok, .stop = &j->stop };
    if (!rubraview_pal_http_get(&how, &r)) { fail(j, T("could not ask gmic.eu for the newest file"), r.why); return; }
    char url[256], name[96];
    j->ok = rubraview_gmic_download_find((proven_u8str_view_t){ .ptr = r.body, .size = r.size }, url, name);
    rubraview_pal_http_free(&r);
    if (!j->ok) { fail(j, T("could not ask gmic.eu for the newest file"), ""); return; }
    copy_text(j->url, sizeof j->url, view_of(url));
    copy_text(j->name, sizeof j->name, view_of(name));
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

/* The VM's check (R384.2): RUBRAVIEW_FETCH_FAULT=noload spoils a file after the unpack, before the try. It can only make
   the check fail. */
static bool fault_is(const char *word) {
    char v[16];
    DWORD n = GetEnvironmentVariableA("RUBRAVIEW_FETCH_FAULT", v, sizeof v);
    return n > 0 && n < sizeof v && rubraview_cstr_cmp(v, word) == 0;
}

/* `dir` loads as this program's FFmpeg, tried in a child: a DLL that will not load, or breaks, ends only that process. */
static bool probe(job_t *j, proven_u8str_view_t dir, int *code) {
    char cmd[3300];
    *code = -1;
    if (j->tool == TOOL_GMIC) {   /* G'MIC is a program of its own: asked its version */
        uint8_t room[4096];
        proven_arena_t a = proven_arena_create((proven_mem_mut_t){ .ptr = room, .size = sizeof room });
        const proven_u8str_view_t ask[] = { PROVEN_LIT("version") };
        rubraview_gmic_exec_t r = rubraview_pal_gmic_exec(rubraview_path_join(&a, dir, PROVEN_LIT("gmic.exe")), ask, 1, 30000, NULL, NULL);
        *code = r.exit_code;
        return r.ok;
    }
    cmd[0] = '\0';
    return rubraview_command_add(cmd, sizeof cmd, proven_u8str_view_from_cstr(j->exe)) && rubraview_command_add(cmd, sizeof cmd, PROVEN_LIT("--ffmpeg-probe")) &&
           rubraview_command_add(cmd, sizeof cmd, dir) && rubraview_pal_process_run_wait(proven_u8str_view_from_cstr(cmd), 30000, code) && *code == 0;
}

/* A folder of this very build left from before (removed while its DLLs were in use, or named no longer) is whole:
   its mark gives the build's full digest and every DLL this program needs is there, and it loads. */
static bool whole(job_t *j, proven_arena_t *a, proven_u8str_view_t dir) {
    proven_u8str_view_t text = rubraview_pal_fs_read_file(a, rubraview_path_join(a, dir, PROVEN_LIT(MARK_FILE)), 4096);
    if (text.size < 64 || proven_sys_mem_cmp(text.ptr, j->sha256, 64) != 0) return false;
    if (j->tool == TOOL_GMIC && !rubraview_pal_fs_exists(rubraview_path_join(a, dir, PROVEN_LIT("gmic.exe")))) return false;
    for (size_t i = 0; j->tool == TOOL_FFMPEG && i < RUBRAVIEW_FFMPEG_DLLS; ++i)
        if (!rubraview_pal_fs_exists(rubraview_path_join(a, dir, view_of(j->need[i])))) return false;
    int code;
    return probe(j, dir, &code);
}

/* The folder this build goes to; decided before anything is unpacked (R384.3): this build's folder is
   already here when it was removed while in use, or named no longer. Whole, it is named again (true, j->reused);
   else it goes, and when it cannot (a DLL of it is still loaded, in this process or a child) the job fails.
   False with `*go` set: carry on into `final_dir`. */
static bool decided(job_t *j, proven_arena_t *a, char *leaf, size_t leaf_cap, proven_u8str_view_t *final_dir, bool *go) {
    *go = false;
    proven_u8str_view_t root = view_of(j->root);
    if (!rubraview_pal_fs_make_dirs(root)) { fail(j, T("could not make the folder (name another, or start Rubraview as administrator)"), j->root); return false; }
    proven_u8str_view_t short_digest = { .ptr = (const proven_byte_t *)j->sha256, .size = 12 };
    rubraview_fmt(leaf, leaf_cap, "{}-{}", PROVEN_ARG(j->major), PROVEN_ARG(short_digest));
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
            proven_mem_view_t all = { .ptr = m.data, .size = (size_t)m.size };
            unpacked = j->tool == TOOL_GMIC ? rubraview_gmic_unpack(all, dest, &u)
                                            : rubraview_ffmpeg_unpack(all, dest, j->need, RUBRAVIEW_FFMPEG_DLLS, &u);
            rubraview_pal_fs_unmap(&m);
        }
    }
    if (!unpacked) {
        (void)rubraview_pal_fs_delete_tree(dest);
        char ver[24];
        rubraview_fmt(ver, sizeof ver, "{}", PROVEN_ARG(j->major));
        if (!mapped) fail(j, T("could not read the archive"), j->file);
        else if (u.other_version) {
            char what[320];
            rubraview_fmt(what, sizeof what, T("this is another FFmpeg than the one this Rubraview loads ({})"), PROVEN_ARG(ver));
            fail(j, what, u.why);
        } else fail(j, j->tool == TOOL_GMIC ? T("this is not G'MIC's command-line archive (gmic_<version>_cli_win64.zip)") : T("could not unpack the build"), u.why);
        return;
    }
    char mark[256];
    int mk = rubraview_fmt_cut(mark, sizeof mark, "{}  {}\n", PROVEN_ARG(j->sha256), PROVEN_ARG(j->name));
    (void)rubraview_pal_fs_write_file(rubraview_path_join(a, dest, PROVEN_LIT(MARK_FILE)), (proven_u8str_view_t){ .ptr = (const proven_byte_t *)mark, .size = mk > 0 ? (size_t)mk : 0 });
    if (fault_is("noload")) (void)rubraview_pal_fs_write_file(rubraview_path_join(a, dest, view_of(j->tool == TOOL_GMIC ? "gmic.exe" : j->need[0])), PROVEN_LIT("MZ spoiled for a check"));
    int code;
    if (!probe(j, dest, &code)) {   /* tried in a child before it is named */
        (void)rubraview_pal_fs_delete_tree(dest);
        if (j->tool == TOOL_FFMPEG && code == 4) { fail(j, T("this FFmpeg is not an LGPL build: Rubraview installs only LGPL ones (it was removed)"), j->name); return; }
        char c[24];
        rubraview_fmt(c, sizeof c, "{}", PROVEN_ARG(code));
        fail(j, T("what was unpacked would not run on this PC (it was removed)"), c);
        return;
    }
    if (!rubraview_pal_fs_move(dest, final_dir)) { (void)rubraview_pal_fs_delete_tree(dest); fail(j, T("could not make the folder"), leaf); return; }
    copy_text(j->installed, sizeof j->installed, final_dir);
    j->ok = true;
}

/* R385.1: an archive the user has (a zip or a 7z, read in place, never changed): no digest to check it against, its
   own names the folder; then unpacked and tried. */
static void from_file(job_t *j) {
    uint8_t room[16384];
    proven_arena_t a = proven_arena_create((proven_mem_mut_t){ .ptr = room, .size = sizeof room });
    proven_u8str_view_t file = view_of(j->file);
    copy_text(j->name, sizeof j->name, rubraview_path_basename(file));
    if (!file_digest(j->file, j->sha256)) { fail(j, T("could not read the archive"), j->file); return; }
    char leaf[64];
    proven_u8str_view_t final_dir;
    bool go;
    if (decided(j, &a, leaf, sizeof leaf, &final_dir, &go) || !go) return;
    install_from(j, &a, file, leaf, final_dir);
}

static DWORD WINAPI job_main(LPVOID p) {
    job_t *j = (job_t *)p;
    if (j->kind == JOB_FILE) from_file(j);
    else if (j->tool == TOOL_GMIC) link_gmic(j);
    else link_ffmpeg(j);
    InterlockedExchange(&j->done, 1);
    return 0;
}

/* `text`: the page (JOB_LINK) or the archive (JOB_FILE). */
static bool job_start(app_state_t *app, int kind, int tool, proven_u8str_view_t text) {
    job_t *j = (job_t *)rubraview_alloc_zero(1, sizeof *j);
    if (!j) return false;
    j->kind = kind;
    j->tool = tool;
    j->major = tool == TOOL_GMIC ? 0 : rubraview_pal_ffmpeg_release_major();
    for (size_t i = 0; i < RUBRAVIEW_FFMPEG_DLLS; ++i) j->need[i] = rubraview_pal_ffmpeg_dll_name(i);
    char *to = kind == JOB_FILE ? j->file : j->page;
    size_t cap = kind == JOB_FILE ? sizeof j->file : sizeof j->page;
    if (text.size >= cap || (kind == JOB_FILE && !root_of(app, tool, j->root, sizeof j->root))) { rubraview_free(j); return false; }
    copy_text(to, cap, text);
    copy_text(j->exe, sizeof j->exe, rubraview_pal_process_executable(app->arena));
    j->thread = CreateThread(NULL, 0, job_main, j, 0, NULL);
    if (!j->thread) { rubraview_free(j); return false; }
    g_job = j;
    return true;
}

/* ---- the window's side ---- */

/* The maker's page for `tool`: the release page typed (when it is GitHub's), else FFmpeg-Builds'; gmic.eu's. */
static bool page_open(int tool, const char *typed) {
    char url[512], api[512], list_api[512];
    rubraview_fmt(url, sizeof url, "{}", PROVEN_ARG(tool == TOOL_GMIC ? RUBRAVIEW_GMIC_PAGE : RUBRAVIEW_FFMPEG_RELEASE_PAGE));
    if (tool == TOOL_FFMPEG && typed[0] && rubraview_github_release_api(view_of(typed), api, list_api))
        rubraview_fmt(url, sizeof url, "{}{}", PROVEN_ARG(rubraview_cstr_cmp_n(typed, rubraview_bytes_view("https://", 8)) == 0 ? "" : "https://"), PROVEN_ARG(typed));
    return rubraview_pal_shell_open_web(url);
}

static void finished(app_state_t *app, job_t *j) {
    char line[640];
    if (j->kind == JOB_LINK) {
        if (j->ok && rubraview_pal_shell_open_web(j->url)) {
            if (j->tool == TOOL_FFMPEG) copy_text(g_listed, sizeof g_listed, view_of(j->sha256));
            rubraview_fmt(line, sizeof line, T("your browser is downloading {}: when it is done, press 2. Install the downloaded file"), PROVEN_ARG(j->name));
        } else if (j->ok) {
            rubraview_fmt(line, sizeof line, "{}", PROVEN_ARG(T("the browser could not be started")));
        } else if (j->refused || !page_open(j->tool, j->page)) {
            rubraview_fmt(line, sizeof line, "{}", PROVEN_ARG(j->why));
        } else {
            rubraview_fmt(line, sizeof line, T("{}: the download page is opening instead"), PROVEN_ARG(j->why));
        }
        settings_say(app, line);
        return;
    }
    if (!j->ok) {
        rubraview_fmt(line, sizeof line, "{}", PROVEN_ARG(j->why));
        settings_say(app, line);
        return;
    }
    /* Named; an FFmpeg already loaded (here or in its own process) stays for the run. */
    proven_u8str_view_t before = app_keep(app, chosen_dir(app, j->tool));
    choose_dir(app, j->tool, app_keep(app, view_of(j->installed)));   /* the job is freed next: the settings keep a view */
    if (j->tool != TOOL_GMIC || !g_gmic_job) discard(app, j->tool, before);   /* a list being made runs the one before */
    settings_write_if_changed(app, false);
    if (j->tool == TOOL_GMIC)
        rubraview_fmt(line, sizeof line, g_gmic.filter_count > 0 ? T("G'MIC from {} installed and named below")
                                                                 : T("G'MIC from {} installed and named below: now press Make the filter list"), PROVEN_ARG(j->name));
    else if (g_listed[0] && rubraview_cstr_cmp(g_listed, j->sha256) == 0)
        rubraview_fmt(line, sizeof line, T("FFmpeg from {} installed, its SHA-256 the one the release lists (one already in use stays until Rubraview starts again)"), PROVEN_ARG(j->name));
    else
        rubraview_fmt(line, sizeof line, T("FFmpeg from {} installed and named as the FFmpeg folder (one already in use stays until Rubraview starts again)"), PROVEN_ARG(j->name));
    settings_say(app, line);
}

void toolget_poll(app_state_t *app) {
    if (!g_swept && app->settings_path.size > 0) {   /* the FFmpeg replaced or removed in the run before */
        g_swept = true;
        proven_u8str_view_t old = rubraview_settings_get_text(&app->settings, PROVEN_LIT("tools"), PROVEN_LIT("ffmpeg_old"));
        for (size_t at = 0; at < old.size; ++at) {
            size_t end = at;
            while (end < old.size && old.ptr[end] != '|') end++;
            proven_u8str_view_t dir = app_keep(app, (proven_u8str_view_t){ .ptr = old.ptr + at, .size = end - at });
            if (ours(app, TOOL_FFMPEG, dir) && !rubraview_path_same(dir, chosen_dir(app, TOOL_FFMPEG))) (void)rubraview_pal_fs_delete_tree(dir);
            at = end;
        }
        if (old.size > 0) rubraview_settings_set_text(&app->settings, PROVEN_LIT("tools"), PROVEN_LIT("ffmpeg_old"), PROVEN_LIT(""));
    }
    if (!g_job || !InterlockedCompareExchange(&g_job->done, 0, 0)) return;
    job_t *j = g_job;
    WaitForSingleObject(j->thread, INFINITE);
    CloseHandle(j->thread);
    g_job = NULL;
    finished(app, j);
    rubraview_free(j);
}

/* A job is running: say which. */
static bool busy(app_state_t *app) {
    if (!g_job) return false;
    settings_say(app, g_job->kind == JOB_FILE ? T("the file is being unpacked and tried...") : T("asking for the newest file..."));
    return true;
}

static proven_u8str_view_t release_page(app_state_t *app) {
    proven_u8str_view_t page = rubraview_settings_get_text(&app->settings, PROVEN_LIT("video"), PROVEN_LIT("ffmpeg_release"));
    while (page.size && (page.ptr[0] == ' ' || page.ptr[0] == '\t')) { page.ptr++; page.size--; }
    return page;
}

/* R457.1: the newest file, to the browser. */
void toolget_download(app_state_t *app, int tool) {
    if (busy(app)) return;
    proven_u8str_view_t page = tool == TOOL_FFMPEG ? release_page(app) : PROVEN_LIT("");
    if (tool == TOOL_FFMPEG && page.size == 0) page = PROVEN_LIT(RUBRAVIEW_FFMPEG_RELEASE_DEFAULT);
    settings_say(app, job_start(app, JOB_LINK, tool, page) ? T("asking for the newest file...") : T("the browser could not be started"));
}

void toolget_page(app_state_t *app, int tool) {
    char typed[512] = "";
    proven_u8str_view_t page = release_page(app);
    if (page.size < sizeof typed) copy_text(typed, sizeof typed, page);
    settings_say(app, page_open(tool, typed) ? T("the download page is opening in the browser") : T("the browser could not be started"));
}

static void archive_chosen(app_state_t *app, void *ctx, bool accepted, const proven_u8str_view_t *paths, size_t count, uint32_t filter) {
    (void)filter;
    if (!accepted || count == 0 || busy(app)) return;
    settings_say(app, job_start(app, JOB_FILE, ctx ? TOOL_GMIC : TOOL_FFMPEG, paths[0]) ? T("the file is being unpacked and tried...")
                                                                                       : T("could not make the folder (name another, or start Rubraview as administrator)"));
}

/* R457.2: the downloaded .zip or .7z, picked in Rubraview's own window, which opens at the Downloads folder. */
void toolget_install(app_state_t *app, int tool) {
    static char gmic_tag;
    if (busy(app)) return;
    if (tool == TOOL_GMIC && g_gmic_job) { settings_say(app, T("the filter list is being made")); return; }
    const rubraview_file_filter_t FILTERS[] = { { tool == TOOL_GMIC ? T("G'MIC's command-line archive (*.zip, *.7z)") : T("FFmpeg build (*.zip, *.7z)"),
                                               tool == TOOL_GMIC ? "gmic*.zip;gmic*.7z" : "ffmpeg*.zip;ffmpeg*.7z" },
                                             { T("Any archive (*.zip, *.7z)"), "*.zip;*.7z" } };
    choose_opts_t o = { .mode = RUBRAVIEW_CHOOSE_FILE, .title = tool == TOOL_GMIC ? T("Install G'MIC from the downloaded file") : T("Install FFmpeg from the downloaded file"),
                        .start_dir = rubraview_pal_fs_downloads_dir(app->arena), .filters = FILTERS, .filter_count = 2,
                        .over = rubraview_pal_window_native_handle(app->sw->window) };
    (void)choose_ask(app, &o, archive_chosen, tool == TOOL_GMIC ? &gmic_tag : NULL);
}

void toolget_remove(app_state_t *app, int tool) {
    proven_u8str_view_t dir = app_keep(app, chosen_dir(app, tool));
    if (busy(app)) return;
    if (tool == TOOL_GMIC && g_gmic_job) { settings_say(app, T("the filter list is being made")); return; }
    if (!ours(app, tool, dir)) { settings_say(app, T("the folder named is not one Rubraview installed: nothing removed")); return; }
    choose_dir(app, tool, PROVEN_LIT(""));
    discard(app, tool, dir);
    settings_write_if_changed(app, false);
    settings_say(app, tool == TOOL_GMIC ? T("the G'MIC Rubraview installed was removed")
                                        : T("the FFmpeg Rubraview installed is no longer named; its files go when Rubraview starts again"));
}
