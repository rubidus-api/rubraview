#ifndef RUBRAVIEW_PLUGFETCH_H
#define RUBRAVIEW_PLUGFETCH_H

#include "rubraview/core.h"

/*
 * RV-408 (R457, D-454; before it RV-341, RV-342): FFmpeg and G'MIC installed from a file the user downloaded. Rubraview
 * downloads no program: it asks the maker (GitHub's release list, gmic.eu's download page) for the newest file's
 * address, which the browser is given; the archive the user then picks is unpacked here (zip or 7z).
 */

#define RUBRAVIEW_FFMPEG_RELEASE_PAGE "https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases"
#define RUBRAVIEW_GMIC_PAGE           "https://gmic.eu/download.html"

/* RV-342 (R385): the release page asked when the address row is empty. */
#define RUBRAVIEW_FFMPEG_RELEASE_DEFAULT "https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases/tag/latest"
#define RUBRAVIEW_FFMPEG_BUILDS_MAX   24

typedef struct rubraview_ffmpeg_build {
    char     name[128];       /* "ffmpeg-n9.0-latest-win64-lgpl-shared-9.0.zip" */
    char     url[512];        /* its browser_download_url */
    char     sha256[65];      /* lower-case hex, from the asset's "digest" */
    uint64_t size;
    int32_t  major, minor;    /* from the name */
} rubraview_ffmpeg_build_t;

typedef struct rubraview_ffmpeg_builds {
    rubraview_ffmpeg_build_t item[RUBRAVIEW_FFMPEG_BUILDS_MAX];
    size_t count;
    char   tag[96];           /* the release they are of */
    size_t gpl, no_digest;    /* Windows shared builds left out: GPL ones, and LGPL ones GitHub gives no digest for */
} rubraview_ffmpeg_builds_t;

/**
 * RV-342 (R385.2): the GitHub API addresses for a release page typed by the user: "https://github.com/<owner>/<repo>/
 * releases", ".../releases/latest" or ".../releases/tag/<tag>" (the scheme may be left out, a trailing '/' is
 * allowed). `api` is ".../releases/latest" or ".../releases/tags/<tag>"; `list_api` the ten newest releases, asked
 * when the latest holds no build. False for anything else (another host, a query, a port, '%', a name GitHub does not
 * allow), before any request.
 */
bool rubraview_github_release_api(proven_u8str_view_t page, char api[512], char list_api[512]);

/**
 * RV-342 (R385.3): the LGPL shared 64-bit Windows builds of FFmpeg in GitHub's answer for a release (an object) or a
 * list of releases (an array: the first, newest, that holds one). A build is an asset whose name ends ".zip" or ".7z"
 * and holds "lgpl", "shared" and a 64-bit Windows word ("win64", "windows-x64", "win-x64"), none of linux, arm, mac,
 * src, source; whose name gives its version (never master); with a "sha256:" digest and an address the fetch allows. Sorted: FFmpeg `major` first, then newer
 * versions, then by name; at most RUBRAVIEW_FFMPEG_BUILDS_MAX. False when the answer does not parse or holds none.
 */
bool rubraview_ffmpeg_builds_list(proven_arena_t *arena, proven_u8str_view_t json, int32_t major, rubraview_ffmpeg_builds_t *out);

/**
 * RV-408 (R457.1): the newest "get_file.php?file=windows/gmic_<version>_cli_win64.zip" in gmic.eu's download page (never
 * a prerelease): its whole address into `url`, the file's name into `name`. False when the page names none.
 */
bool rubraview_gmic_download_find(proven_u8str_view_t html, char url[256], char name[96]);

/** Lower-case hex of a digest. */
void rubraview_sha256_hex(const uint8_t digest[32], char hex[65]);

/** A host the fetch may talk to, after any redirect: GitHub's API, its pages and where it serves release files. */
bool rubraview_fetch_host_ok(proven_u8str_view_t host);

/** An address the fetch may ask: https, an allowed host, no user name, no port but 443. */
bool rubraview_fetch_url_ok(proven_u8str_view_t url);

typedef struct rubraview_ffmpeg_unpacked {
    size_t dlls;              /* DLLs (and G'MIC's program) written */
    bool   licence;           /* LICENSE.txt or LICENSE (G'MIC's COPYING) written */
    bool   other_version;     /* a needed DLL missing, the same library of another version there ("avcodec-62.dll"); `why` then "<it>, not <the one needed>" */
    char   why[160];          /* what was wrong, when false */
} rubraview_ffmpeg_unpacked_t;

/**
 * The build's DLLs into `dest_dir` (which exists), from a zip or (RV-342, R385.1) a 7z: every "<top>/bin/<name>.dll"
 * and "<top>/LICENSE.txt" or "<top>/LICENSE", nothing else (no programs, headers or libraries). Refused whole when an
 * entry is outside one top folder, a DLL is larger than 256 MB or a link, or one of the `need` names (as this build
 * loads them, "avcodec-63.dll") is missing. False with `why`.
 */
bool rubraview_ffmpeg_unpack(proven_mem_view_t archive, proven_u8str_view_t dest_dir, const char *const *need, size_t need_count,
                             rubraview_ffmpeg_unpacked_t *out);

/**
 * RV-408 (R457.2): G'MIC's command-line archive (zip or 7z) likewise: "<top>/gmic.exe", every "<top>/<name>.dll",
 * "<top>/COPYING" and "<top>/README". Refused whole without gmic.exe (its GIMP, Qt and other downloads).
 */
bool rubraview_gmic_unpack(proven_mem_view_t archive, proven_u8str_view_t dest_dir, rubraview_ffmpeg_unpacked_t *out);

#endif
