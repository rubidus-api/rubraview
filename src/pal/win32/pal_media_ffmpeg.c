#ifdef _WIN32
#define COBJMACROS
#include "rubraview/pal/pal_time.h"
#include "rubraview/pal/pal_wide.h"
#include "rubraview/core.h"
#include <windows.h>
#include <d3d11.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/imgutils.h>
#include <libavutil/mastering_display_metadata.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include "rubraview/pal/pal_media_backend.h"
#include "rubraview/pal/pal_media.h"
#include "rubraview/lang.h"
#include "rubraview/mediaclock.h"
#include <stdio.h>
#include "rubraview/pal/pal_audio.h"
#include "rubraview/fileinfo.h"
#include "rubraview/tonemap.h"
#include "rubraview/pal/pal_hdr.h"
#include "rubraview/export.h"
#include "rubraview/stream.h"
#include "rubraview/path.h"
#include "rubraview/pal/pal_media_host.h"
#include "rubraview/pal/pal_filmcache.h"

#define FF_PATH 8192   /* a film's path in UTF-8, NUL and all (RFC-0017 F-14) */

/*
 * The FFmpeg backend (D-8, RV-016). The DLLs are loaded at run time and
 * nothing of FFmpeg is linked in, so rubraview still runs where they are
 * absent — then this backend simply reports itself unavailable and files
 * it would have opened go to Media Foundation, or are reported (D-9).
 *
 * The vendored headers describe one FFmpeg version. A different major
 * version lays its structures out differently, so the loader asks each
 * library for its own version and refuses a mismatch rather than reading
 * another build's memory as if it were this one's.
 *
 * Threads are as in the Media Foundation backend: one decode thread owns
 * everything FFmpeg hands out and reaches the caller only through the
 * frame ring, the PCM ring and a few atomics.
 */

#define SLOT_COUNT 4
#define MAX_DIMENSION 16384
#define OPEN_TIMEOUT_MS 15000
#define NO_GENERATION UINT64_MAX
#define PCM_RING_SECONDS 2
#define PENDING_PICTURES 64    /* pictures read ahead of their decoding while the sound is fed (D-118) */
#define VIDEO_ROOM_WAIT_MS 300   /* then the frame is dropped, so the sound never waits on the picture */

typedef struct ff_slot {
    uint8_t *pixels;
    double pts, duration;
    uint64_t generation;
    bool preview;   /* RV-261: the keyframe a seek landed on, before the exact frame */
    /* RV-149: a picture decoded on the card is turned into BGRA there, into this texture — shared with the
       renderer's device under a keyed mutex, as Media Foundation's are; made on first use */
    ID3D11Texture2D *texture;
    IDXGIKeyedMutex *mutex;
    ID3D11VideoProcessorOutputView *vp_out;   /* the decode thread's, released when it ends */
    bool on_gpu;
    uint64_t shared;   /* RV-176: the texture's shared handle, for a viewer in another process */
} ff_slot_t;

#define VP_INPUTS 48   /* the decoder's pool slices a view was made for */

typedef struct ff_media {
    atomic_int refs;              /* RV-411: the caller's and the decode thread's; the last frees it */
    bool sound_stuck;             /* a sound thread that would not end still reads `pcm`: never freed */
    HANDLE thread, opened;
    struct ff_subread *subread;   /* RV-404: a subtitle stream being read, or NULL */
    char path[FF_PATH];

    bool ok;
    rubraview_media_failure_t failure;
    rubraview_media_info_t info;

    int video_stream, audio_stream;
    int32_t width, height;
    uint32_t audio_rate, audio_channels;

    rubraview_spsc_t ring;
    rubraview_spsc_t *ringp;                 /* RV-176: `ring`, or the one in the block a viewer reads */
    ff_slot_t slots[SLOT_COUNT];
    rubraview_ffmpeg_hosting_t host;         /* RV-176: in a child, where the pictures go; zero in the viewer */
    bool hosted, pixels_shared;
    _Atomic uint64_t pictures;               /* stored so far */
    rubraview_pcm_ring_t pcm;
    float *pcm_storage;
    rubraview_audio_out_t *audio;

    _Atomic bool quit, paused;
    HANDLE room;        /* RV-274: set when room is made, a seek, a pause, quit; a child's is the viewer's too */
    bool   room_owned;
    _Atomic uint32_t played_rate, played_channels;   /* D-120: what `audio` plays at now, for the caller */
    _Atomic int32_t audio_gain_millionths;  /* what the caller last asked of the device, for one opened later */
    /* D-119: held exclusively by the decode thread while it exchanges the
       device for one of another format (a track switch), shared by the
       caller's thread around every use of `audio`. */
    SRWLOCK audio_lock;
    _Atomic int32_t pending_audio_stream;   /* §3.16.2: -1 when nothing was asked */
    _Atomic int64_t seek_target_100ns;
    _Atomic int32_t seek_mode;   /* RV-261: rubraview_seek_mode_t, written with the target */
    _Atomic uint64_t read_limit; /* RV-261: asked of the film's memory; 0 nothing asked */
    _Atomic uint64_t seek_generation, end_generation;
    uint64_t consumer_generation;

    /* §3.16.2: the container's tracks, read once while opening. */
    rubraview_track_set_t tracks;
    char track_text[RUBRAVIEW_MAX_TRACKS][3][64];   /* language, title, codec */
    rubraview_details_t details;            /* written before `opened`, read-only afterwards */

    /* RV-149 (owner, 2026-10-20): decoding on the graphics card, D3D11VA, on the renderer's decode device */
    rubraview_media_gpu_t gpu;               /* what the caller offered; the device AddRef'd while open */
    AVBufferRef *hw_device;                  /* the decode thread's */
    bool hw_attached;                        /* the decoder was given the card */
    _Atomic bool hw_used;                    /* it chose the card's pictures (get_format) */
    ID3D11VideoProcessorEnumerator *vp_enum; /* NV12 / P010 to BGRA, made for the first picture's size */
    ID3D11VideoProcessor *vp;
    int vp_w, vp_h, vp_space;
    struct { ID3D11Texture2D *texture; UINT slice; ID3D11VideoProcessorInputView *view; } vp_in[VP_INPUTS];
    int vp_in_count;
    const char *hw_why;                      /* on the processor: why (an N_ literal); NULL on the card */
    /* RV-150 (D-180): an HDR film tone mapped to SDR by our shader, into the same shared slot textures */
    rubraview_hdr_pass_t *hdr_pass;          /* the decode thread's; NULL when not tone mapped */
    rubraview_tonemap_t tone;
    int tone_format;                         /* the film's AVPixelFormat (the decoder's own, in memory) */
    int tone_test_p010;                      /* RV-151's VM check: RUBRAVIEW_HDR_P010=1 a texture array, 2 memory */
    bool tone_peak_read;                     /* the first picture's metadata was looked at */
    _Atomic(double) tone_peak;               /* what the caller is told */
    const char *hdr_why;                     /* HDR not tone mapped: why (an N_ literal) */
    /* D-334 follow-up: 8-bit SDR planar YUV converted by our shader into the shared slot textures */
    rubraview_hdr_pass_t *sdr_pass;
    int sdr_colorspace, sdr_color_range;
    /* RV-157: an internet radio station, opened over the network */
    bool station;
    ULONGLONG open_deadline_ms;              /* while opening one: when to give up (the decode thread's own) */
    /* RV-158: what it says is playing (ICY StreamTitle), written by the decode thread under the lock */
    SRWLOCK icy_lock;
    char icy_title[256];
    ULONGLONG icy_looked_ms;                 /* the decode thread's */
    char open_why[256];                      /* technical failure reason, for logs and --probe-media */
} ff_media_t;

static _Thread_local char g_ff_open_why[256];

const char *rubraview_ffmpeg_local_last_error(void) { return g_ff_open_why; }

/* ---- the DLLs ---- */

typedef struct ff_api {
    bool tried, ok;
    /* avformat */
    unsigned (*avformat_version)(void);
    int (*avformat_open_input)(AVFormatContext**, const char*, const AVInputFormat*, AVDictionary**);
    void (*avformat_close_input)(AVFormatContext**);
    int (*avformat_find_stream_info)(AVFormatContext*, AVDictionary**);
    int (*av_read_frame)(AVFormatContext*, AVPacket*);
    int (*av_seek_frame)(AVFormatContext*, int, int64_t, int);
    int (*av_find_best_stream)(AVFormatContext*, enum AVMediaType, int, int, const struct AVCodec**, int);
    /* RV-110, a picture read from memory; any may be missing, and then no picture is read. */
    AVFormatContext *(*avformat_alloc_context)(void);
    AVIOContext *(*avio_alloc_context)(unsigned char*, int, int, void*,
                                       int (*)(void*, uint8_t*, int), int (*)(void*, const uint8_t*, int),
                                       int64_t (*)(void*, int64_t, int));
    void (*avio_context_free)(AVIOContext**);
    void *(*av_malloc)(size_t);
    void (*av_free)(void*);
    /* RV-157, stations; any may be missing, and then a station is not opened */
    int (*avformat_network_init)(void);
    int (*av_dict_set)(AVDictionary**, const char*, const char*, int);
    void (*av_dict_free)(AVDictionary**);
    /* RV-158: a station's playing title, a list fetched; any may be missing, and then there is neither */
    int (*av_opt_get)(void*, const char*, int, uint8_t**);
    int (*avio_open2)(AVIOContext**, const char*, int, const AVIOInterruptCB*, AVDictionary**);
    int (*avio_read)(AVIOContext*, unsigned char*, int);
    int (*avio_closep)(AVIOContext**);
    /* avcodec */
    unsigned (*avcodec_version)(void);
    const char *(*avcodec_license)(void);   /* RV-342 (R385): asked by the probe, LGPL only */
    const AVCodec *(*avcodec_find_decoder)(enum AVCodecID);
    AVCodecContext *(*avcodec_alloc_context3)(const AVCodec*);
    void (*avcodec_free_context)(AVCodecContext**);
    int (*avcodec_parameters_to_context)(AVCodecContext*, const AVCodecParameters*);
    int (*avcodec_open2)(AVCodecContext*, const AVCodec*, AVDictionary**);
    int (*avcodec_send_packet)(AVCodecContext*, const AVPacket*);
    int (*avcodec_receive_frame)(AVCodecContext*, AVFrame*);
    void (*avcodec_flush_buffers)(AVCodecContext*);
    AVPacket *(*av_packet_alloc)(void);
    void (*av_packet_free)(AVPacket**);
    void (*av_packet_unref)(AVPacket*);
    /* avutil */
    /* RV-149, decoding on the card; any may be missing, and then FFmpeg decodes on the processor */
    AVBufferRef *(*av_hwdevice_ctx_alloc)(enum AVHWDeviceType);
    int (*av_hwdevice_ctx_init)(AVBufferRef*);
    AVBufferRef *(*av_buffer_ref)(const AVBufferRef*);
    void (*av_buffer_unref)(AVBufferRef**);
    int (*av_hwframe_transfer_data)(AVFrame*, const AVFrame*, int);
    enum AVPixelFormat (*avcodec_default_get_format)(struct AVCodecContext*, const enum AVPixelFormat*);
    unsigned (*avutil_version)(void);
    AVFrame *(*av_frame_alloc)(void);
    void (*av_frame_free)(AVFrame**);
    void (*av_frame_unref)(AVFrame*);
    void (*av_log_set_level)(int);
    void (*av_channel_layout_default)(AVChannelLayout*, int);
    AVDictionaryEntry *(*av_dict_get)(const AVDictionary*, const char*, const AVDictionaryEntry*, int);
    const char *(*avcodec_get_name)(enum AVCodecID);
    int (*av_strerror)(int, char*, size_t);
    /* For the information window only; any of these may be missing. */
    const char *(*avcodec_profile_name)(enum AVCodecID, int);
    const AVCodecDescriptor *(*avcodec_descriptor_get)(enum AVCodecID);
    const char *(*av_get_pix_fmt_name)(enum AVPixelFormat);
    const char *(*av_get_sample_fmt_name)(enum AVSampleFormat);
    const char *(*av_color_range_name)(enum AVColorRange);
    const char *(*av_color_primaries_name)(enum AVColorPrimaries);
    const char *(*av_color_transfer_name)(enum AVColorTransferCharacteristic);
    const char *(*av_color_space_name)(enum AVColorSpace);
    const char *(*av_chroma_location_name)(enum AVChromaLocation);
    int (*av_channel_layout_describe)(const AVChannelLayout*, char*, size_t);
    /* swscale, swresample */
    unsigned (*swscale_version)(void);
    struct SwsContext *(*sws_getContext)(int, int, enum AVPixelFormat, int, int, enum AVPixelFormat,
                                         int, SwsFilter*, SwsFilter*, const double*);
    int (*sws_scale)(struct SwsContext*, const uint8_t *const[], const int[], int, int,
                     uint8_t *const[], const int[]);
    void (*sws_freeContext)(struct SwsContext*);
    unsigned (*swresample_version)(void);
    int (*swr_alloc_set_opts2)(struct SwrContext**, const AVChannelLayout*, enum AVSampleFormat, int,
                               const AVChannelLayout*, enum AVSampleFormat, int, int, void*);
    int (*swr_init)(struct SwrContext*);
    int (*swr_convert)(struct SwrContext*, uint8_t *const*, int, const uint8_t *const*, int);
    void (*swr_free)(struct SwrContext**);
    /* RV-139 (D-184): still pictures written (all optional: a build without them only cannot write) */
    const AVCodec *(*avcodec_find_encoder_by_name)(const char*);
    int (*avcodec_send_frame)(AVCodecContext*, const AVFrame*);
    int (*avcodec_receive_packet)(AVCodecContext*, AVPacket*);
    int (*avcodec_parameters_from_context)(AVCodecParameters*, const AVCodecContext*);
    int (*av_frame_get_buffer)(AVFrame*, int);
    int (*av_opt_set)(void*, const char*, const char*, int);
    const AVOutputFormat *(*av_guess_format)(const char*, const char*, const char*);
    int (*avformat_alloc_output_context2)(AVFormatContext**, const AVOutputFormat*, const char*, const char*);
    AVStream *(*avformat_new_stream)(AVFormatContext*, const AVCodec*);
    void (*avformat_free_context)(AVFormatContext*);
    int (*avformat_write_header)(AVFormatContext*, AVDictionary**);
    int (*av_write_frame)(AVFormatContext*, AVPacket*);
    int (*av_write_trailer)(AVFormatContext*);
    int (*avio_open_dyn_buf)(AVIOContext**);
    int (*avio_close_dyn_buf)(AVIOContext*, uint8_t**);
} ff_api_t;

static ff_api_t g_ff;

/* The five, in the order they need one another: each finds the ones it
   imports already in the process instead of searching for them. */
#define FF_DLLS 5
static const char *const FF_VERSIONED[FF_DLLS] = {
    "avutil-" AV_STRINGIFY(LIBAVUTIL_VERSION_MAJOR) ".dll",
    "swresample-" AV_STRINGIFY(LIBSWRESAMPLE_VERSION_MAJOR) ".dll",
    "swscale-" AV_STRINGIFY(LIBSWSCALE_VERSION_MAJOR) ".dll",
    "avcodec-" AV_STRINGIFY(LIBAVCODEC_VERSION_MAJOR) ".dll",
    "avformat-" AV_STRINGIFY(LIBAVFORMAT_VERSION_MAJOR) ".dll",
};
static const char *const FF_PLAIN[FF_DLLS] = {
    "avutil.dll", "swresample.dll", "swscale.dll", "avcodec.dll", "avformat.dll",
};

/* The other places they may be besides the program's own folder: [0] the
   one an older version's Import copied them to (the settings folder's
   ffmpeg), [1] the one the user named (video.ffmpeg_dir), looked in first;
   L"" for none. And the two the last failed load looked in. All under
   g_ff_lock. */
static SRWLOCK g_ff_lock = SRWLOCK_INIT;
static WCHAR g_ff_dirs[2][MAX_PATH];
static WCHAR g_ff_tried_dirs[2][MAX_PATH];
static atomic_bool g_ff_ready;
static int g_ff_place;   /* 1: beside the program, 2: an older Import's copy, 3: the chosen folder */

/* `dir` NULL: beside the program (and the system's folders), as before
   there was a choice. Otherwise only that folder, by full path, and
   System32 for what the DLLs import from Windows. */
static HMODULE load_one(const WCHAR *dir, const char *versioned, const char *plain) {
    const char *names[2] = { versioned, plain };
    for (int i = 0; i < 2; i++) {
        WCHAR wide[MAX_PATH + 64];
        size_t at = 0;
        if (dir) {
            at = rubraview_wlen(dir);
            if (at == 0 || at >= MAX_PATH) return NULL;
            proven_sys_mem_copy(wide, dir, at * sizeof(WCHAR));
            wide[at++] = L'\\';
        }
        if (MultiByteToWideChar(CP_UTF8, 0, names[i], -1, wide + at, 64) <= 0) continue;
        if (dir && GetFileAttributesW(wide) == INVALID_FILE_ATTRIBUTES) continue;
        HMODULE module = dir
            ? LoadLibraryExW(wide, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)
            : LoadLibraryExW(wide, NULL, LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (module) return module;
    }
    return NULL;
}

/* All five of the folder there before any of them is loaded: never half a
   set from here and the rest found elsewhere. */
static bool folder_has_all(const WCHAR *dir) {
    size_t n = rubraview_wlen(dir);
    if (n == 0 || n >= MAX_PATH) return false;
    for (int i = 0; i < FF_DLLS; i++) {
        bool found = false;
        const char *names[2] = { FF_VERSIONED[i], FF_PLAIN[i] };
        for (int k = 0; k < 2 && !found; k++) {
            WCHAR wide[MAX_PATH + 64];
            proven_sys_mem_copy(wide, dir, n * sizeof(WCHAR));
            wide[n] = L'\\';
            if (MultiByteToWideChar(CP_UTF8, 0, names[k], -1, wide + n + 1, 64) <= 0) continue;
            found = GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES;
        }
        if (!found) return false;
    }
    return true;
}

#define BIND(module, name) do { \
    g_ff.name = (void*)GetProcAddress(module, #name); \
    if (!g_ff.name) return false; \
} while (0)

static bool bind_all(HMODULE fmt, HMODULE codec, HMODULE util, HMODULE sws, HMODULE swr) {
    BIND(fmt, avformat_version); BIND(fmt, avformat_open_input); BIND(fmt, avformat_close_input);
    BIND(fmt, avformat_find_stream_info); BIND(fmt, av_read_frame); BIND(fmt, av_seek_frame);
    BIND(fmt, av_find_best_stream);
    BIND(codec, avcodec_version); BIND(codec, avcodec_find_decoder); BIND(codec, avcodec_alloc_context3);
    BIND(codec, avcodec_free_context); BIND(codec, avcodec_parameters_to_context); BIND(codec, avcodec_open2);
    BIND(codec, avcodec_send_packet); BIND(codec, avcodec_receive_frame); BIND(codec, avcodec_flush_buffers);
    BIND(codec, av_packet_alloc); BIND(codec, av_packet_free); BIND(codec, av_packet_unref);
    BIND(util, avutil_version); BIND(util, av_frame_alloc); BIND(util, av_frame_free);
    BIND(util, av_frame_unref); BIND(util, av_log_set_level); BIND(util, av_channel_layout_default);
    BIND(util, av_dict_get); BIND(codec, avcodec_get_name);
#define BIND_OPTIONAL(module, name) g_ff.name = (void*)GetProcAddress(module, #name)
    BIND_OPTIONAL(util, av_strerror);
    BIND_OPTIONAL(codec, avcodec_license);
    BIND_OPTIONAL(codec, avcodec_profile_name); BIND_OPTIONAL(codec, avcodec_descriptor_get);
    BIND_OPTIONAL(util, av_get_pix_fmt_name); BIND_OPTIONAL(util, av_get_sample_fmt_name);
    BIND_OPTIONAL(util, av_color_range_name); BIND_OPTIONAL(util, av_color_primaries_name);
    BIND_OPTIONAL(util, av_color_transfer_name); BIND_OPTIONAL(util, av_color_space_name);
    BIND_OPTIONAL(util, av_chroma_location_name); BIND_OPTIONAL(util, av_channel_layout_describe);
    BIND_OPTIONAL(fmt, avformat_alloc_context); BIND_OPTIONAL(fmt, avio_alloc_context);
    BIND_OPTIONAL(fmt, avio_context_free); BIND_OPTIONAL(util, av_malloc); BIND_OPTIONAL(util, av_free);
    BIND_OPTIONAL(fmt, avformat_network_init); BIND_OPTIONAL(util, av_dict_set); BIND_OPTIONAL(util, av_dict_free);
    BIND_OPTIONAL(util, av_opt_get); BIND_OPTIONAL(fmt, avio_open2); BIND_OPTIONAL(fmt, avio_read); BIND_OPTIONAL(fmt, avio_closep);
    BIND_OPTIONAL(util, av_hwdevice_ctx_alloc); BIND_OPTIONAL(util, av_hwdevice_ctx_init);
    BIND_OPTIONAL(util, av_buffer_ref); BIND_OPTIONAL(util, av_buffer_unref);
    BIND_OPTIONAL(util, av_hwframe_transfer_data); BIND_OPTIONAL(codec, avcodec_default_get_format);
    BIND(sws, swscale_version); BIND(sws, sws_getContext); BIND(sws, sws_scale); BIND(sws, sws_freeContext);
    BIND(swr, swresample_version); BIND(swr, swr_alloc_set_opts2); BIND(swr, swr_init);
    BIND(swr, swr_convert); BIND(swr, swr_free);
    BIND_OPTIONAL(codec, avcodec_find_encoder_by_name); BIND_OPTIONAL(codec, avcodec_send_frame);
    BIND_OPTIONAL(codec, avcodec_receive_packet); BIND_OPTIONAL(codec, avcodec_parameters_from_context);
    BIND_OPTIONAL(util, av_frame_get_buffer); BIND_OPTIONAL(util, av_opt_set);
    BIND_OPTIONAL(fmt, av_guess_format); BIND_OPTIONAL(fmt, avformat_alloc_output_context2);
    BIND_OPTIONAL(fmt, avformat_new_stream); BIND_OPTIONAL(fmt, avformat_free_context);
    BIND_OPTIONAL(fmt, avformat_write_header); BIND_OPTIONAL(fmt, av_write_frame);
    BIND_OPTIONAL(fmt, av_write_trailer); BIND_OPTIONAL(fmt, avio_open_dyn_buf); BIND_OPTIONAL(fmt, avio_close_dyn_buf);
    return true;
}

/* The headers here describe one version; a different major lays its
   structures out differently, and reading those would be reading another
   program's idea of memory. */
static bool versions_match(void) {
    return AV_VERSION_MAJOR(g_ff.avformat_version()) == LIBAVFORMAT_VERSION_MAJOR &&
           AV_VERSION_MAJOR(g_ff.avcodec_version()) == LIBAVCODEC_VERSION_MAJOR &&
           AV_VERSION_MAJOR(g_ff.avutil_version()) == LIBAVUTIL_VERSION_MAJOR &&
           AV_VERSION_MAJOR(g_ff.swscale_version()) == LIBSWSCALE_VERSION_MAJOR &&
           AV_VERSION_MAJOR(g_ff.swresample_version()) == LIBSWRESAMPLE_VERSION_MAJOR;
}

static bool ff_load_from(const WCHAR *dir) {
    HMODULE m[FF_DLLS] = {0};
    bool whole = true;
    for (int i = 0; i < FF_DLLS && whole; i++) whole = (m[i] = load_one(dir, FF_VERSIONED[i], FF_PLAIN[i])) != NULL;
    if (whole && bind_all(m[4], m[3], m[0], m[2], m[1]) && versions_match()) return true;
    /* Not this place: nothing of it is kept, so the next one starts clean. */
    bool tried = g_ff.tried;
    proven_sys_mem_set(&g_ff, 0, sizeof(g_ff));
    g_ff.tried = tried;
    for (int i = FF_DLLS - 1; i >= 0; i--) if (m[i]) FreeLibrary(m[i]);
    return false;
}

/* Resolve `dir` or its `\bin` subfolder when all five DLLs live there (e.g. an unpacked zip folder). */
static bool folder_resolve(const WCHAR *dir, WCHAR out[MAX_PATH]) {
    if (!dir || !dir[0]) return false;
    size_t n = rubraview_wlen(dir);
    if (n == 0 || n >= MAX_PATH) return false;
    if (folder_has_all(dir)) {
        proven_sys_mem_copy(out, dir, (n + 1) * sizeof(WCHAR));
        return true;
    }
    if (n + 4 >= MAX_PATH) return false;
    proven_sys_mem_copy(out, dir, n * sizeof(WCHAR));
    out[n] = L'\\';
    out[n + 1] = L'b';
    out[n + 2] = L'i';
    out[n + 3] = L'n';
    out[n + 4] = L'\0';
    return folder_has_all(out);
}

/* RFC-0009 (owner 2026-10-22: "위치 지정 방법으로 통일"): the folder the
   user named first, then beside the program, then the settings folder's
   copy an Import of an older version made (none is made any more). */
static bool ff_load_once(void) {
    int place = 0;
    WCHAR resolved[MAX_PATH];
    if (folder_resolve(g_ff_dirs[1], resolved) && ff_load_from(resolved)) place = 3;
    if (!place && ff_load_from(NULL)) place = 1;
    if (!place && g_ff_dirs[0][0] && folder_has_all(g_ff_dirs[0]) && ff_load_from(g_ff_dirs[0])) place = 2;
    if (!place) return false;
    g_ff.av_log_set_level(AV_LOG_ERROR);
    g_ff_place = place;
    g_ff.ok = true;
    return true;
}

/* Whoever asks first: the film's thread, or (RV-110) any of the threads
   that read pictures ahead. A load that worked holds for the run; one that
   did not is tried again only when the folders are given again (a setting
   changed), so the settings page, which asks on every frame, does
   not knock each time. */
static bool ff_load(void) {
    if (atomic_load_explicit(&g_ff_ready, memory_order_acquire)) return true;
    AcquireSRWLockExclusive(&g_ff_lock);
    if (!g_ff.ok && (!g_ff.tried || proven_sys_mem_cmp(g_ff_dirs, g_ff_tried_dirs, sizeof(g_ff_dirs)) != 0)) {
        g_ff.tried = true;
        proven_sys_mem_copy(g_ff_tried_dirs, g_ff_dirs, sizeof(g_ff_dirs));
        if (ff_load_once()) atomic_store_explicit(&g_ff_ready, true, memory_order_release);
    }
    bool ok = g_ff.ok;
    ReleaseSRWLockExclusive(&g_ff_lock);
    return ok;
}

static bool ff_available(void) { return ff_load(); }

static void folder_wide(proven_u8str_view_t folder, WCHAR wide[MAX_PATH]) {
    proven_sys_mem_set(wide, 0, MAX_PATH * sizeof(WCHAR));
    int n = folder.size > 0 && folder.size < MAX_PATH
        ? MultiByteToWideChar(CP_UTF8, 0, (const char *)folder.ptr, (int)folder.size, wide, MAX_PATH - 1) : 0;
    wide[n > 0 ? n : 0] = L'\0';
    for (WCHAR *c = wide; *c; c++) if (*c == L'/') *c = L'\\';
}

void rubraview_pal_ffmpeg_set_folders(proven_u8str_view_t imported, proven_u8str_view_t chosen) {
    rubraview_mhost_remote_folders(imported, chosen);   /* RV-176: the children are told; a changed place starts them again */
    WCHAR wide[2][MAX_PATH];
    folder_wide(imported, wide[0]);
    folder_wide(chosen, wide[1]);
    AcquireSRWLockExclusive(&g_ff_lock);
    proven_sys_mem_copy(g_ff_dirs, wide, sizeof(wide));
    /* Told again, as after the folder was named or filled: none is
       loaded, so the next ask looks once more. */
    if (!g_ff.ok) g_ff.tried = false;
    ReleaseSRWLockExclusive(&g_ff_lock);
}

const char *rubraview_pal_ffmpeg_dll_name(size_t index) {
    return index < FF_DLLS ? FF_VERSIONED[index] : NULL;
}

int rubraview_ffmpeg_local_place(void) {
    return ff_load() ? g_ff_place : 0;
}

/* FFmpeg's DLLs are beside the program and were not taken: another
   version than the headers here know (the owner's VM, 2026-10-12: a set
   of 8.x looked exactly like none at all). Looked for once. */
static rubraview_ffmpeg_refusal_t refusal_in(WCHAR *path, size_t n) {
    static const WCHAR pattern[] = L"avcodec*.dll";
    static const WCHAR ours[] = L"avcodec-" AV_STRINGIFY(LIBAVCODEC_VERSION_MAJOR) L".dll";
    rubraview_ffmpeg_refusal_t state = RUBRAVIEW_FFMPEG_NOT_REFUSED;
    proven_sys_mem_copy(path + n, pattern, sizeof(pattern));
    WIN32_FIND_DATAW found;
    HANDLE find = FindFirstFileW(path, &found);
    if (find != INVALID_HANDLE_VALUE) { state = RUBRAVIEW_FFMPEG_OTHER_VERSION; FindClose(find); }
    proven_sys_mem_copy(path + n, ours, sizeof(ours));
    /* This build's own avcodec is there: one of its four fellows is not, or would not load. */
    if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) state = RUBRAVIEW_FFMPEG_NOT_WHOLE;
    return state;
}

rubraview_ffmpeg_refusal_t rubraview_ffmpeg_local_refused(void) {
    if (ff_load()) return RUBRAVIEW_FFMPEG_NOT_REFUSED;
    WCHAR path[MAX_PATH + 32];
    rubraview_ffmpeg_refusal_t state = RUBRAVIEW_FFMPEG_NOT_REFUSED;
    /* In the order they are loaded from: the chosen folder (and its \bin), beside the program, an older Import's copy. */
    static const int ORDER[3] = { 1, -1, 0 };
    for (int k = 0; k < 3 && state == RUBRAVIEW_FFMPEG_NOT_REFUSED; k++) {
        size_t d = 0;
        if (ORDER[k] < 0) {
            DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);
            while (n > 0 && n < MAX_PATH && path[n - 1] != L'\\') --n;
            d = n > 0 && n < MAX_PATH ? n : 0;
        } else {
            AcquireSRWLockShared(&g_ff_lock);
            d = rubraview_wlen(g_ff_dirs[ORDER[k]]);
            if (d > 0 && d < MAX_PATH - 1) { proven_sys_mem_copy(path, g_ff_dirs[ORDER[k]], d * sizeof(WCHAR)); path[d++] = L'\\'; }
            else d = 0;
            ReleaseSRWLockShared(&g_ff_lock);
        }
        if (d) {
            state = refusal_in(path, d);
            if (state == RUBRAVIEW_FFMPEG_NOT_REFUSED && ORDER[k] == 1 && d + 4 < MAX_PATH) {
                static const WCHAR BIN_DIR[] = L"bin\\";
                proven_sys_mem_copy(path + d, BIN_DIR, 4 * sizeof(WCHAR));
                state = refusal_in(path, d + 4);
            }
        }
    }
    return state;
}

/* ---- RV-110: one still picture, from memory ---- */

typedef struct ff_bytes {
    const uint8_t *data;
    size_t size, at;
} ff_bytes_t;

static int ff_bytes_read(void *opaque, uint8_t *buffer, int count) {
    ff_bytes_t *b = (ff_bytes_t*)opaque;
    size_t left = b->size - b->at;
    if (left == 0 || count <= 0) return AVERROR_EOF;
    size_t n = (size_t)count < left ? (size_t)count : left;
    proven_sys_mem_copy(buffer, b->data + b->at, n);
    b->at += n;
    return (int)n;
}

static int64_t ff_bytes_seek(void *opaque, int64_t offset, int whence) {
    ff_bytes_t *b = (ff_bytes_t*)opaque;
    if (whence & AVSEEK_SIZE) return (int64_t)b->size;
    int64_t to = offset;
    whence &= ~AVSEEK_FORCE;
    if (whence == SEEK_CUR) to += (int64_t)b->at;
    else if (whence == SEEK_END) to += (int64_t)b->size;
    else if (whence != SEEK_SET) return AVERROR(EINVAL);
    if (to < 0 || (uint64_t)to > b->size) return AVERROR(EINVAL);
    b->at = (size_t)to;
    return to;
}

int rubraview_ffmpeg_local_jxl_state(void) {
    if (!ff_load() || !g_ff.avformat_alloc_context || !g_ff.avio_alloc_context || !g_ff.avio_context_free ||
        !g_ff.av_malloc || !g_ff.av_free) return 0;
    return g_ff.avcodec_find_decoder(AV_CODEC_ID_JPEGXL) ? 2 : 1;
}

/* Only a JPEG XL: FFmpeg guesses at whatever it is given, and a damaged
   file of another kind is not to be handed to that guess. The first frame
   of one that moves. libjxl turns the picture upright itself, so what
   comes out is as it is to be seen. Everything of FFmpeg's is let go
   before returning.

   `all`: every picture of one that moves, each laid together by libjxl
   as it is to be seen, with the time it stays; `room` returning NULL
   ends the reading there. */
static bool jxl_read(proven_mem_view_t data_view, int32_t max_side, bool all,
                     uint8_t *(*room)(void *context, int32_t width, int32_t height, double seconds),
                     void *context, int32_t *out_width, int32_t *out_height) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    enum { IO_BYTES = 64 * 1024 };
    if (!data || size == 0 || !room || rubraview_ffmpeg_local_jxl_state() != 2) return false;

    bool ok = false;
    ff_bytes_t bytes = { .data = data, .size = size, .at = 0 };
    AVFormatContext *format = NULL;
    AVCodecContext *codec = NULL;
    AVPacket *packet = NULL;
    AVFrame *frame = NULL;
    struct SwsContext *sws = NULL;
    unsigned char *io_buffer = (unsigned char*)g_ff.av_malloc(IO_BYTES + AV_INPUT_BUFFER_PADDING_SIZE);
    AVIOContext *io = io_buffer
        ? g_ff.avio_alloc_context(io_buffer, IO_BYTES, 0, &bytes, ff_bytes_read, NULL, ff_bytes_seek) : NULL;
    if (!io) { if (io_buffer) g_ff.av_free(io_buffer); return false; }

    format = g_ff.avformat_alloc_context();
    if (!format) goto done;
    format->pb = io;
    format->flags |= AVFMT_FLAG_CUSTOM_IO;
    /* On failure the context is freed and set to NULL; the I/O is ours either way. */
    if (g_ff.avformat_open_input(&format, NULL, NULL, NULL) < 0 || !format) { format = NULL; goto done; }
    if (g_ff.avformat_find_stream_info(format, NULL) < 0) goto done;

    int stream = g_ff.av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    if (stream < 0) goto done;
    const AVCodecParameters *par = format->streams[stream]->codecpar;
    if (par->codec_id != AV_CODEC_ID_JPEGXL && par->codec_id != AV_CODEC_ID_JPEGXL_ANIM) goto done;
    const AVCodec *decoder = g_ff.avcodec_find_decoder(par->codec_id);
    if (!decoder) decoder = g_ff.avcodec_find_decoder(AV_CODEC_ID_JPEGXL);
    codec = decoder ? g_ff.avcodec_alloc_context3(decoder) : NULL;
    if (!codec || g_ff.avcodec_parameters_to_context(codec, par) < 0) goto done;
    codec->pkt_timebase = format->streams[stream]->time_base;   /* a frame's time is counted in it */
    if (g_ff.avcodec_open2(codec, decoder, NULL) < 0) goto done;

    packet = g_ff.av_packet_alloc();
    frame = g_ff.av_frame_alloc();
    if (!packet || !frame) goto done;

    bool got = false, drained = false;
    int64_t packet_duration = 0;                    /* of the packet last sent: a frame that names no time of its own */
next:
    got = false;
    while (!got) {
        int received = g_ff.avcodec_receive_frame(codec, frame);
        if (received >= 0) { got = true; break; }
        if (received != AVERROR(EAGAIN) || drained) break;
        int read = g_ff.av_read_frame(format, packet);
        if (read < 0) {
            drained = true;
            if (g_ff.avcodec_send_packet(codec, NULL) < 0) break;
            continue;
        }
        if (packet->stream_index == stream && packet->duration > 0) packet_duration = packet->duration;
        int sent = packet->stream_index == stream ? g_ff.avcodec_send_packet(codec, packet) : 0;
        g_ff.av_packet_unref(packet);
        if (sent < 0 && sent != AVERROR(EAGAIN)) break;
    }
    if (!got || frame->width <= 0 || frame->height <= 0 ||
        frame->width > max_side || frame->height > max_side) goto done;

    int64_t stays = frame->duration > 0 ? frame->duration : packet_duration;
    double seconds = stays > 0 ? (double)stays * av_q2d(format->streams[stream]->time_base) : 0.0;
    uint8_t *pixels = room(context, frame->width, frame->height, seconds);
    if (!pixels) goto done;
    sws = g_ff.sws_getContext(frame->width, frame->height, (enum AVPixelFormat)frame->format,
                              frame->width, frame->height, AV_PIX_FMT_RGBA, SWS_POINT, NULL, NULL, NULL);
    if (!sws) goto done;
    uint8_t *planes[4] = { pixels, NULL, NULL, NULL };
    int strides[4] = { frame->width * 4, 0, 0, 0 };
    if (g_ff.sws_scale(sws, (const uint8_t *const*)frame->data, frame->linesize, 0, frame->height,
                       planes, strides) != frame->height) goto done;
    *out_width = frame->width;
    *out_height = frame->height;
    ok = true;
    if (all) {
        g_ff.sws_freeContext(sws);
        sws = NULL;
        g_ff.av_frame_unref(frame);
        goto next;
    }

done:
    if (sws) g_ff.sws_freeContext(sws);
    if (frame) g_ff.av_frame_free(&frame);
    if (packet) g_ff.av_packet_free(&packet);
    if (codec) g_ff.avcodec_free_context(&codec);
    if (format) g_ff.avformat_close_input(&format);
    /* FFmpeg may have put another buffer in the context than the one it was given. */
    if (io->buffer) g_ff.av_free(io->buffer);
    io->buffer = NULL;
    g_ff.avio_context_free(&io);
    return ok;
}

typedef struct jxl_one {
    uint8_t *(*room)(void *context, int32_t width, int32_t height);
    void *context;
} jxl_one_t;

static uint8_t *jxl_one_room(void *context, int32_t width, int32_t height, double seconds) {
    jxl_one_t *one = (jxl_one_t*)context;
    (void)seconds;
    return one->room(one->context, width, height);
}

bool rubraview_pal_ffmpeg_jxl_decode(proven_mem_view_t data_view, int32_t max_side,
                                     uint8_t *(*room)(void *context, int32_t width, int32_t height),
                                     void *context, int32_t *out_width, int32_t *out_height) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    if (rubraview_pal_ffmpeg_remote()) return rubraview_mhost_remote_jxl_decode(rubraview_mem_view(data, size), max_side, room, context, out_width, out_height);
    jxl_one_t one = { .room = room, .context = context };
    if (!room) return false;
    return jxl_read(rubraview_mem_view(data, size), max_side, false, jxl_one_room, &one, out_width, out_height);
}

bool rubraview_pal_ffmpeg_jxl_frames(proven_mem_view_t data_view, int32_t max_side,
                                     uint8_t *(*room)(void *context, int32_t width, int32_t height, double seconds),
                                     void *context) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    if (rubraview_pal_ffmpeg_remote()) return rubraview_mhost_remote_jxl_frames(rubraview_mem_view(data, size), max_side, room, context);
    int32_t width = 0, height = 0;
    return jxl_read(rubraview_mem_view(data, size), max_side, true, room, context, &width, &height);
}

/* ---- decode thread ---- */

static bool ff_hw_api(void);
static bool ff_hw_attach(ff_media_t *m, AVCodecContext *video);
static void ff_tone_setup(ff_media_t *m, const AVCodecParameters *par);
static void ff_sdr_setup(ff_media_t *m, const AVCodecContext *video, const AVCodecParameters *par);

typedef struct ff_decode {
    AVFormatContext *format;
    AVCodecContext *video, *audio;
    struct SwsContext *sws;
    int sws_w, sws_h, sws_format;             /* 1.25.1: the pictures `sws` was made for, kept while they stay so */
    struct SwrContext *swr;
    int swr_rate, swr_channels, swr_format;   /* what the resampler was told it would be given */
    AVPacket *packet;
    AVFrame *frame;
    AVFrame *swframe;   /* RV-149: a picture of the card's brought back, when the card could not turn it */
    /* D-120: where the heard position was told to start (0, or a seek's
       target), and whether its first sound has come since. */
    double audio_base;
    bool audio_begun;
    bool landing;        /* RV-261: a keyframe seek waits for its first picture to say where the sound starts */
    uint32_t skipped;    /* RV-261: pictures passed over since the seek */
    /* RV-216 (D-249): a film on a network drive read through its local copy */
    rubraview_filmcache_stream_t *cache;
    AVIOContext *cache_io;
    uint64_t cache_at;
} ff_decode_t;

static int ff_cache_read(void *opaque, uint8_t *buf, int size) {
    ff_decode_t *d = (ff_decode_t *)opaque;
    uint32_t got = 0;
    if (size <= 0) return 0;
    if (!rubraview_pal_filmcache_read(d->cache, d->cache_at, rubraview_mem_mut(buf, (uint32_t)size), &got)) return AVERROR(EIO);
    if (got == 0) return AVERROR_EOF;
    d->cache_at += got;
    return (int)got;
}

static int64_t ff_cache_seek(void *opaque, int64_t offset, int whence) {
    ff_decode_t *d = (ff_decode_t *)opaque;
    int64_t size = (int64_t)rubraview_pal_filmcache_size(d->cache);
    if (whence & AVSEEK_SIZE) return size;
    whence &= ~AVSEEK_FORCE;
    int64_t to = offset;
    if (whence == SEEK_CUR) to += (int64_t)d->cache_at;
    else if (whence == SEEK_END) to += size;
    else if (whence != SEEK_SET) return AVERROR(EINVAL);
    if (to < 0) return AVERROR(EINVAL);
    d->cache_at = (uint64_t)to;
    return to;
}

static void cache_let_go(ff_decode_t *d) {
    if (d->cache_io) {
        if (d->cache_io->buffer) g_ff.av_free(d->cache_io->buffer);   /* FFmpeg may have put another there */
        d->cache_io->buffer = NULL;
        g_ff.avio_context_free(&d->cache_io);
    }
    if (d->cache) rubraview_pal_filmcache_close(d->cache);
    d->cache = NULL;
}

/* The format opened on the copy's stream; false (nothing kept) to open the path as before. */
static bool open_cached(ff_media_t *m, ff_decode_t *d) {
    enum { IO_BYTES = 256 * 1024 };
    if (!g_ff.avformat_alloc_context || !g_ff.avio_alloc_context || !g_ff.avio_context_free || !g_ff.av_malloc || !g_ff.av_free) return false;
    WCHAR wide[FF_PATH / 2];
    if (MultiByteToWideChar(CP_UTF8, 0, m->path, -1, wide, FF_PATH / 2) <= 0) return false;
    d->cache = rubraview_pal_filmcache_open_ex(wide, m->gpu.open_ahead);   /* RV-261: memory too */
    if (!d->cache) return false;
    d->cache_at = 0;
    unsigned char *buffer = (unsigned char *)g_ff.av_malloc(IO_BYTES + AV_INPUT_BUFFER_PADDING_SIZE);
    d->cache_io = buffer ? g_ff.avio_alloc_context(buffer, IO_BYTES, 0, d, ff_cache_read, NULL, ff_cache_seek) : NULL;
    if (!d->cache_io) { if (buffer) g_ff.av_free(buffer); cache_let_go(d); return false; }
    d->format = g_ff.avformat_alloc_context();
    if (!d->format) { cache_let_go(d); return false; }
    d->format->pb = d->cache_io;
    d->format->flags |= AVFMT_FLAG_CUSTOM_IO;
    /* the path still given: its ending helps the probe; the bytes come from the stream */
    if (g_ff.avformat_open_input(&d->format, m->path, NULL, NULL) < 0 || !d->format) { d->format = NULL; cache_let_go(d); return false; }
    return true;
}

static double stream_seconds(AVFormatContext *format, int index, int64_t pts) {
    if (pts == AV_NOPTS_VALUE || index < 0) return 0.0;
    return (double)pts * av_q2d(format->streams[index]->time_base);
}

/* D-118: where the file's own time begins. A transport stream starts at
   whatever its clock read when it was cut (1.4 s as FFmpeg writes one,
   hours in a recording); a film's time here is counted from that, so the
   first picture and the first sound are at 0, where the sound device's
   clock starts. Without it the first picture waited for a clock that the
   waiting itself had stopped. */
static double file_start_seconds(const AVFormatContext *format) {
    return format->start_time != AV_NOPTS_VALUE ? (double)format->start_time / AV_TIME_BASE : 0.0;
}

/* A stream's time stamp as the film's time: never before 0. */
static double stream_time(AVFormatContext *format, int index, int64_t pts) {
    double seconds = stream_seconds(format, index, pts) - file_start_seconds(format);
    return seconds > 0.0 ? seconds : 0.0;
}

/* Opens one audio stream's decoder and the resampler that turns it into
   the float samples the output wants. Used when the file is opened and
   again when another sound track is chosen (§3.16.2). */
static bool ff_open_audio_stream(ff_media_t *m, ff_decode_t *d, int stream_index) {
    if (stream_index < 0 || (unsigned)stream_index >= d->format->nb_streams) return false;
    AVCodecParameters *par = d->format->streams[stream_index]->codecpar;
    const AVCodec *decoder = g_ff.avcodec_find_decoder(par->codec_id);
    if (!decoder || par->sample_rate <= 0 || par->ch_layout.nb_channels <= 0 ||
        par->ch_layout.nb_channels > 8) return false;

    AVCodecContext *context = g_ff.avcodec_alloc_context3(decoder);
    if (!context || g_ff.avcodec_parameters_to_context(context, par) < 0 ||
        g_ff.avcodec_open2(context, decoder, NULL) < 0) {
        if (context) g_ff.avcodec_free_context(&context);
        return false;
    }

    struct SwrContext *swr = NULL;
    AVChannelLayout out_layout;
    g_ff.av_channel_layout_default(&out_layout, par->ch_layout.nb_channels);
    if (g_ff.swr_alloc_set_opts2(&swr, &out_layout, AV_SAMPLE_FMT_FLT, par->sample_rate,
                                 &context->ch_layout, context->sample_fmt,
                                 context->sample_rate, 0, NULL) < 0 || !swr ||
        g_ff.swr_init(swr) < 0) {
        if (swr) g_ff.swr_free(&swr);
        g_ff.avcodec_free_context(&context);
        return false;
    }

    if (d->audio) g_ff.avcodec_free_context(&d->audio);
    if (d->swr) g_ff.swr_free(&d->swr);
    d->audio = context;
    d->swr = swr;
    d->swr_rate = context->sample_rate;
    d->swr_channels = context->ch_layout.nb_channels;
    d->swr_format = (int)context->sample_fmt;
    m->audio_rate = (uint32_t)par->sample_rate;
    m->audio_channels = (uint32_t)par->ch_layout.nb_channels;
    atomic_store_explicit(&m->played_rate, m->audio_rate, memory_order_release);
    atomic_store_explicit(&m->played_channels, m->audio_channels, memory_order_release);
    return true;
}

/* §3.16.1 / D-12: the subtitle formats that are text. A picture-based
   one (DVD, Blu-ray, DVB) would need a second image path to draw, so it
   is not offered at all rather than offered and then refused. */
static bool ff_subtitle_is_text(enum AVCodecID id) {
    return id == AV_CODEC_ID_SUBRIP || id == AV_CODEC_ID_TEXT ||
           id == AV_CODEC_ID_WEBVTT || id == AV_CODEC_ID_MOV_TEXT ||
           id == AV_CODEC_ID_ASS || id == AV_CODEC_ID_SSA;
}

/* ---- what the container holds (§3.16.2) ---- */

static proven_u8str_view_t ff_copy(char *buffer, size_t capacity, const char *text) {
    buffer[0] = '\0';
    if (!text || !text[0]) return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = 0 };
    size_t len = proven_cstr_len(text);
    if (len >= capacity) len = capacity - 1;
    proven_sys_mem_copy(buffer, text, len);
    buffer[len] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = len };
}

/* Text subtitle streams are deliberately left out: nothing displays
   them yet (D-10), and a track nobody can pick is not a choice. */
static void ff_collect_tracks(ff_media_t *m, AVFormatContext *format) {
    m->tracks = rubraview_tracks_create();
    for (unsigned i = 0; i < format->nb_streams && m->tracks.count < RUBRAVIEW_MAX_TRACKS; ++i) {
        const AVStream *stream = format->streams[i];
        const AVCodecParameters *par = stream->codecpar;
        rubraview_track_kind_t kind;
        if (par->codec_type == AVMEDIA_TYPE_VIDEO) kind = RUBRAVIEW_TRACK_VIDEO;
        else if (par->codec_type == AVMEDIA_TYPE_AUDIO) kind = RUBRAVIEW_TRACK_AUDIO;
        else if (par->codec_type == AVMEDIA_TYPE_SUBTITLE && ff_subtitle_is_text(par->codec_id))
            kind = RUBRAVIEW_TRACK_SUBTITLE;
        else continue;   /* picture-based subtitles are not listed: nothing can draw them (D-12) */

        size_t slot = m->tracks.count;
        const AVDictionaryEntry *language = g_ff.av_dict_get(stream->metadata, "language", NULL, 0);
        const AVDictionaryEntry *title = g_ff.av_dict_get(stream->metadata, "title", NULL, 0);
        rubraview_track_t track = {
            .kind = kind,
            .stream_index = (int32_t)i,
            .language = ff_copy(m->track_text[slot][0], sizeof(m->track_text[slot][0]),
                                language ? language->value : NULL),
            .title = ff_copy(m->track_text[slot][1], sizeof(m->track_text[slot][1]),
                             title ? title->value : NULL),
            .codec = ff_copy(m->track_text[slot][2], sizeof(m->track_text[slot][2]),
                             g_ff.avcodec_get_name(par->codec_id)),
            .channels = kind == RUBRAVIEW_TRACK_AUDIO ? par->ch_layout.nb_channels : 0,
            .is_default = (stream->disposition & AV_DISPOSITION_DEFAULT) != 0,
            .is_forced = (stream->disposition & AV_DISPOSITION_FORCED) != 0,
        };
        rubraview_tracks_add(&m->tracks, track);
    }
    for (size_t i = 0; i < m->tracks.count; ++i) {
        if (m->tracks.tracks[i].stream_index == m->video_stream &&
            m->tracks.tracks[i].kind == RUBRAVIEW_TRACK_VIDEO) m->tracks.current_video = (int32_t)i;
        if (m->tracks.tracks[i].stream_index == m->audio_stream &&
            m->tracks.tracks[i].kind == RUBRAVIEW_TRACK_AUDIO) m->tracks.current_audio = (int32_t)i;
    }
}

/* ---- what the file says about itself, for the information window ---- */

/* Every tag of a dictionary, a line each: "Tag: title". */
static void ff_detail_tags(rubraview_details_t *d, const AVDictionary *tags) {
    const AVDictionaryEntry *e = NULL;
    int shown = 0;
    while (tags && shown < 24 && (e = g_ff.av_dict_get(tags, "", e, AV_DICT_IGNORE_SUFFIX)) != NULL) {
        if (!e->key || !e->value || !e->value[0]) continue;
        char label[24];
        rubraview_fmt(label, sizeof(label), "Tag: {:.17}", PROVEN_ARG(e->key));
        rubraview_details_add(d, label, "{}", PROVEN_ARG(e->value));
        shown++;
    }
}

static void ff_detail_stream(ff_media_t *m, AVFormatContext *format, unsigned index) {
    rubraview_details_t *d = &m->details;
    const AVStream *stream = format->streams[index];
    const AVCodecParameters *par = stream->codecpar;
    char b[136];
    bool video = par->codec_type == AVMEDIA_TYPE_VIDEO, audio = par->codec_type == AVMEDIA_TYPE_AUDIO;
    const char *kind = video ? "Picture" : audio ? "Sound" : par->codec_type == AVMEDIA_TYPE_SUBTITLE ? "Subtitle"
                     : par->codec_type == AVMEDIA_TYPE_ATTACHMENT ? "Attachment" : "Data";
    rubraview_details_heading(d, "{} stream {}", PROVEN_ARG(kind), PROVEN_ARG((unsigned)index));
    const AVCodecDescriptor *desc = g_ff.avcodec_descriptor_get ? g_ff.avcodec_descriptor_get(par->codec_id) : NULL;
    if (desc && desc->long_name) rubraview_details_add(d, "Codec", "{} ({})", PROVEN_ARG(desc->long_name), PROVEN_ARG(g_ff.avcodec_get_name(par->codec_id)));
    else rubraview_details_add(d, "Codec", "{}", PROVEN_ARG(g_ff.avcodec_get_name(par->codec_id)));
    if (par->codec_tag) {
        uint32_t tag = par->codec_tag;
        char four[5] = { (char)(tag & 0xFF), (char)((tag >> 8) & 0xFF), (char)((tag >> 16) & 0xFF), (char)((tag >> 24) & 0xFF), 0 };
        bool printable = true;
        for (int i = 0; i < 4; ++i) if (four[i] < 0x20 || four[i] > 0x7E) printable = false;
        if (printable) rubraview_details_add(d, "Codec tag", "{}", PROVEN_ARG(four));
        else rubraview_details_add(d, "Codec tag", "0x{:04X}", PROVEN_ARG((unsigned)tag));
    }
    const char *profile = g_ff.avcodec_profile_name ? g_ff.avcodec_profile_name(par->codec_id, par->profile) : NULL;
    if (profile && par->level > 0 && par->codec_id == AV_CODEC_ID_H264) rubraview_details_add(d, "Profile", "{}, level {}.{}", PROVEN_ARG(profile), PROVEN_ARG((int)(par->level / 10)), PROVEN_ARG((int)(par->level % 10)));
    else if (profile && par->level > 0 && par->codec_id == AV_CODEC_ID_HEVC) rubraview_details_add(d, "Profile", "{}, level {}.{}", PROVEN_ARG(profile), PROVEN_ARG((int)(par->level / 30)), PROVEN_ARG((int)(par->level % 30 / 3)));
    else if (profile && par->level > 0) rubraview_details_add(d, "Profile", "{}, level {}", PROVEN_ARG(profile), PROVEN_ARG((int)par->level));
    else if (profile) rubraview_details_add(d, "Profile", "{}", PROVEN_ARG(profile));
    if (desc && (video || audio)) {
        rubraview_details_add(d, "Kind of coding", "{}{}{}", PROVEN_ARG((desc->props & AV_CODEC_PROP_LOSSLESS) && (desc->props & AV_CODEC_PROP_LOSSY) ? "lossy or lossless"
                              : (desc->props & AV_CODEC_PROP_LOSSLESS) ? "lossless" : (desc->props & AV_CODEC_PROP_LOSSY) ? "lossy" : ""),
                              PROVEN_ARG((desc->props & AV_CODEC_PROP_INTRA_ONLY) ? ", every frame on its own" : ""),
                              PROVEN_ARG((desc->props & AV_CODEC_PROP_REORDER) ? ", frames reordered (B-frames allowed)" : ""));
    }
    double seconds = stream->duration != AV_NOPTS_VALUE ? (double)stream->duration * av_q2d(stream->time_base)
                   : format->duration != AV_NOPTS_VALUE ? (double)format->duration / AV_TIME_BASE : 0.0;
    double fps = 0.0;
    if (video) {
        rubraview_details_add(d, "Frame", "{} x {}", PROVEN_ARG((int)par->width), PROVEN_ARG((int)par->height));
        AVRational sar = par->sample_aspect_ratio.num ? par->sample_aspect_ratio : stream->sample_aspect_ratio;
        if (sar.num > 0 && sar.den > 0) {
            if (sar.num == sar.den) rubraview_details_add(d, "Pixel shape", "square (1:1)");
            else rubraview_details_add(d, "Pixel shape", "{}:{}, shown as {:.0} x {}", PROVEN_ARG((int)sar.num), PROVEN_ARG((int)sar.den),
                                       PROVEN_ARG((double)par->width * sar.num / sar.den), PROVEN_ARG((int)par->height));
        }
        if (stream->avg_frame_rate.num > 0 && stream->avg_frame_rate.den > 0) {
            fps = av_q2d(stream->avg_frame_rate);
            rubraview_details_add(d, "Frame rate", "{:.3} a second ({}/{})", PROVEN_ARG((double)fps), PROVEN_ARG((int)stream->avg_frame_rate.num), PROVEN_ARG((int)stream->avg_frame_rate.den));
        }
        if (stream->r_frame_rate.num > 0 && stream->r_frame_rate.den > 0 && fabs(av_q2d(stream->r_frame_rate) - fps) > 0.01) {
            rubraview_details_add(d, "Base frame rate", "{:.3} a second (the rate varies)", PROVEN_ARG((double)(av_q2d(stream->r_frame_rate))));
        }
        if (stream->nb_frames > 0) rubraview_details_add(d, "Frames", "{}", PROVEN_ARG((long long)stream->nb_frames));
        const char *pix = g_ff.av_get_pix_fmt_name ? g_ff.av_get_pix_fmt_name((enum AVPixelFormat)par->format) : NULL;
        if (pix) rubraview_details_add(d, "Pixel format", "{}", PROVEN_ARG(pix));
        if (par->bits_per_raw_sample > 0) rubraview_details_add(d, "Bit depth", "{} bits", PROVEN_ARG((int)par->bits_per_raw_sample));
        static const char *const FIELD[6] = { "", "progressive", "interlaced, top field first", "interlaced, bottom field first",
                                              "interlaced, top coded first, bottom shown first", "interlaced, bottom coded first, top shown first" };
        if (par->field_order > 0 && par->field_order < 6) rubraview_details_add(d, "Scan", "{}", PROVEN_ARG(FIELD[par->field_order]));
        const char *name = NULL;
        if (par->color_range != AVCOL_RANGE_UNSPECIFIED && g_ff.av_color_range_name && (name = g_ff.av_color_range_name(par->color_range)) != NULL) {
            rubraview_details_add(d, "Colour range", "{}", PROVEN_ARG(par->color_range == AVCOL_RANGE_JPEG ? "full (0-255)" : par->color_range == AVCOL_RANGE_MPEG ? "limited (16-235)" : name));
        }
        if (par->color_primaries != AVCOL_PRI_UNSPECIFIED && g_ff.av_color_primaries_name && (name = g_ff.av_color_primaries_name(par->color_primaries)) != NULL) {
            rubraview_details_add(d, "Colour primaries", "{}", PROVEN_ARG(name));
        }
        if (par->color_trc != AVCOL_TRC_UNSPECIFIED && g_ff.av_color_transfer_name && (name = g_ff.av_color_transfer_name(par->color_trc)) != NULL) {
            rubraview_details_add(d, "Transfer", "{}{}", PROVEN_ARG(name), PROVEN_ARG(par->color_trc == AVCOL_TRC_SMPTE2084 ? " (PQ, HDR10)" : par->color_trc == AVCOL_TRC_ARIB_STD_B67 ? " (HLG)" : ""));
        }
        if (par->color_space != AVCOL_SPC_UNSPECIFIED && g_ff.av_color_space_name && (name = g_ff.av_color_space_name(par->color_space)) != NULL) {
            rubraview_details_add(d, "Colour matrix", "{}", PROVEN_ARG(name));
        }
        if (par->chroma_location != AVCHROMA_LOC_UNSPECIFIED && g_ff.av_chroma_location_name && (name = g_ff.av_chroma_location_name(par->chroma_location)) != NULL) {
            rubraview_details_add(d, "Chroma siting", "{}", PROVEN_ARG(name));
        }
        if (par->video_delay > 0) rubraview_details_add(d, "Reordering", "up to {} frame{}", PROVEN_ARG((int)par->video_delay), PROVEN_ARG(par->video_delay == 1 ? "" : "s"));
    } else if (audio) {
        rubraview_details_add(d, "Sample rate", "{} Hz", PROVEN_ARG((int)par->sample_rate));
        char layout[64] = "";
        if (g_ff.av_channel_layout_describe) g_ff.av_channel_layout_describe(&par->ch_layout, layout, sizeof(layout));
        rubraview_details_add(d, "Channels", "{}{}{}", PROVEN_ARG((int)par->ch_layout.nb_channels), PROVEN_ARG(layout[0] ? ": " : ""), PROVEN_ARG(layout));
        const char *fmt = g_ff.av_get_sample_fmt_name ? g_ff.av_get_sample_fmt_name((enum AVSampleFormat)par->format) : NULL;
        if (fmt) rubraview_details_add(d, "Sample format", "{}", PROVEN_ARG(fmt));
        if (par->bits_per_raw_sample > 0) rubraview_details_add(d, "Bit depth", "{} bits", PROVEN_ARG((int)par->bits_per_raw_sample));
        else if (par->bits_per_coded_sample > 0) rubraview_details_add(d, "Bits a coded sample", "{}", PROVEN_ARG((int)par->bits_per_coded_sample));
        if (par->frame_size > 0) rubraview_details_add(d, "Samples a frame", "{}", PROVEN_ARG((int)par->frame_size));
        if (par->block_align > 0) rubraview_details_add(d, "Block", "{} bytes", PROVEN_ARG((int)par->block_align));
        if (par->initial_padding > 0) rubraview_details_add(d, "Encoder delay", "{} samples", PROVEN_ARG((int)par->initial_padding));
    }
    if (par->bit_rate > 0) {
        rubraview_detail_bitrate(b, sizeof(b), (double)par->bit_rate);
        rubraview_details_add(d, "Bit rate", "{}", PROVEN_ARG(b));
        if (video && par->width > 0 && par->height > 0 && fps > 0.0) {
            double per_pixel = (double)par->bit_rate / ((double)par->width * par->height * fps);
            rubraview_details_add(d, "Compression", "{:.3} bits a pixel, 1 : {:.0} of 8-bit 4:2:0", PROVEN_ARG((double)per_pixel), PROVEN_ARG((double)(12.0 / per_pixel)));
        } else if (audio && par->sample_rate > 0 && par->ch_layout.nb_channels > 0) {
            double pcm = (double)par->sample_rate * par->ch_layout.nb_channels * 16.0;
            rubraview_details_add(d, "Compression", "1 : {:.1} of 16-bit PCM ({:.0} %)", PROVEN_ARG((double)(pcm / (double)par->bit_rate)), PROVEN_ARG((double)par->bit_rate * 100.0 / pcm));
        }
        if (seconds > 0.0) rubraview_details_add(d, "Stream size", "about {:.1} MB", PROVEN_ARG((double)par->bit_rate / 8.0 * seconds / 1048576.0));
    }
    if (seconds > 0.0) rubraview_details_add(d, "Length", "{:.3} s", PROVEN_ARG((double)seconds));
    if (stream->start_time != AV_NOPTS_VALUE && stream->start_time != 0) {
        rubraview_details_add(d, "Starts at", "{:.3} s", PROVEN_ARG((double)stream->start_time * av_q2d(stream->time_base)));
    }
    if (par->extradata_size > 0) rubraview_details_add(d, "Codec setup", "{} bytes", PROVEN_ARG((int)par->extradata_size));
    if (stream->disposition) {
        rubraview_details_add(d, "Marked", "{}{}{}{}{}", PROVEN_ARG((stream->disposition & AV_DISPOSITION_DEFAULT) ? "default " : ""),
                              PROVEN_ARG((stream->disposition & AV_DISPOSITION_FORCED) ? "forced " : ""),
                              PROVEN_ARG((stream->disposition & AV_DISPOSITION_ATTACHED_PIC) ? "cover-picture " : ""),
                              PROVEN_ARG((stream->disposition & AV_DISPOSITION_HEARING_IMPAIRED) ? "for-the-hard-of-hearing " : ""),
                              PROVEN_ARG((stream->disposition & AV_DISPOSITION_COMMENT) ? "commentary " : ""));
    }
    if (video || audio) rubraview_details_add(d, "Played", "{}", PROVEN_ARG((int)index == m->video_stream || (int)index == m->audio_stream ? "yes" : "no"));
    /* D-95 says what a played stream is decoded as; this backend did not (D-117). */
    if (video && (int)index == m->video_stream) {
        rubraview_details_add(d, "Decoded as", "{} x {}, 32-bit BGRA", PROVEN_ARG((int)par->width), PROVEN_ARG((int)par->height));
    }
    if (audio && (int)index == m->audio_stream && par->sample_rate > 0) {
        rubraview_details_add(d, "Decoded as", "{} Hz, {} channel{}, 32-bit float", PROVEN_ARG((int)par->sample_rate),
                              PROVEN_ARG((int)par->ch_layout.nb_channels), PROVEN_ARG(par->ch_layout.nb_channels == 1 ? "" : "s"));
    }
    ff_detail_tags(d, stream->metadata);
}

static void ff_collect_details(ff_media_t *m, AVFormatContext *format) {
    rubraview_details_t *d = &m->details;
    char b[136];
    rubraview_details_heading(d, "Container");
    if (format->iformat) {
        rubraview_details_add(d, "Format", "{} ({})", PROVEN_ARG(format->iformat->long_name ? format->iformat->long_name : ""), PROVEN_ARG(format->iformat->name));
    }
    if (format->bit_rate > 0) {
        rubraview_detail_bitrate(b, sizeof(b), (double)format->bit_rate);
        rubraview_details_add(d, "Bit rate", "{} (everything together)", PROVEN_ARG(b));
    }
    if (format->start_time != AV_NOPTS_VALUE && format->start_time != 0) {
        rubraview_details_add(d, "Starts at", "{:.3} s", PROVEN_ARG((double)format->start_time / AV_TIME_BASE));
    }
    rubraview_details_add(d, "Streams", "{}", PROVEN_ARG((unsigned)format->nb_streams));
    if (format->nb_chapters) rubraview_details_add(d, "Chapters", "{}", PROVEN_ARG((unsigned)format->nb_chapters));
    if (format->nb_programs > 1) rubraview_details_add(d, "Programmes", "{}", PROVEN_ARG((unsigned)format->nb_programs));
    ff_detail_tags(d, format->metadata);
    for (unsigned i = 0; i < format->nb_streams && i < 24; ++i) ff_detail_stream(m, format, i);
}

/* RV-157: FFmpeg asks this while it waits on the network; non-zero stops it. Closing the player, or a
   station that has not answered in time, does. */
static int ff_interrupt(void *opaque) {
    ff_media_t *m = (ff_media_t*)opaque;
    if (atomic_load_explicit(&m->quit, memory_order_acquire)) return 1;
    return m->open_deadline_ms != 0 && GetTickCount64() > m->open_deadline_ms;
}

#define STATION_OPEN_MS 8000u            /* all tries together, and reading enough to know the streams */
#define STATION_RW_TIMEOUT_US "10000000" /* a station silent this long once playing is gone */

/* A station: only the network's protocols (never file, pipe, concat or subfile, whatever a redirect or the
   stream's own playlist names), a time limit, HTTP's reconnects; `mms://` tried as mmsh and then mmst. */
static bool open_station(ff_media_t *m, ff_decode_t *d) {
    static atomic_flag network_ready = ATOMIC_FLAG_INIT;
    m->failure = RUBRAVIEW_MEDIA_FAIL_STATION;
    if (!g_ff.avformat_alloc_context || !g_ff.av_dict_set || !g_ff.av_dict_free) return false;
    if (g_ff.avformat_network_init && !atomic_flag_test_and_set(&network_ready)) g_ff.avformat_network_init();
    char urls[2][RUBRAVIEW_STREAM_URL_MAX];
    size_t n = rubraview_stream_ffmpeg_urls((proven_u8str_view_t){ .ptr = (const proven_byte_t *)m->path, .size = proven_cstr_len(m->path) }, urls);
    m->open_deadline_ms = GetTickCount64() + STATION_OPEN_MS;
    for (size_t i = 0; i < n && !d->format && !ff_interrupt(m); ++i) {
        AVFormatContext *format = g_ff.avformat_alloc_context();
        if (!format) break;
        format->interrupt_callback.callback = ff_interrupt;
        format->interrupt_callback.opaque = m;
        AVDictionary *options = NULL;
        g_ff.av_dict_set(&options, "protocol_whitelist", RUBRAVIEW_STREAM_PROTOCOLS, 0);
        g_ff.av_dict_set(&options, "rw_timeout", STATION_RW_TIMEOUT_US, 0);
        g_ff.av_dict_set(&options, "reconnect", "1", 0);
        g_ff.av_dict_set(&options, "reconnect_streamed", "1", 0);
        g_ff.av_dict_set(&options, "reconnect_delay_max", "5", 0);
        if (g_ff.avformat_open_input(&format, urls[i], NULL, &options) >= 0 && format) d->format = format;
        g_ff.av_dict_free(&options);   /* what no protocol took */
    }
    bool read = d->format && g_ff.avformat_find_stream_info(d->format, NULL) >= 0;
    m->open_deadline_ms = 0;   /* playing: only rw_timeout and closing stop it now */
    return read;
}

/* RV-158: a list an address names, fetched: the same protocols and limits as a station's, at most `cap` bytes. */
typedef struct fetch_clock { ULONGLONG deadline_ms; } fetch_clock_t;

static int fetch_interrupt(void *opaque) {
    return GetTickCount64() > ((const fetch_clock_t *)opaque)->deadline_ms;
}

int64_t rubraview_pal_ffmpeg_fetch(proven_u8str_view_t address, uint8_t *out, size_t cap) {
    if (rubraview_pal_ffmpeg_remote()) return rubraview_mhost_remote_fetch(address, out, cap);
    static atomic_flag network_ready = ATOMIC_FLAG_INIT;
    if (!out || cap == 0 || !ff_load() || !g_ff.avio_open2 || !g_ff.avio_read || !g_ff.avio_closep || !g_ff.av_dict_set ||
        !g_ff.av_dict_free) return -1;
    char urls[2][RUBRAVIEW_STREAM_URL_MAX];
    if (rubraview_stream_ffmpeg_urls(address, urls) != 1 || rubraview_cstr_cmp_n(urls[0], rubraview_bytes_view("http", 4)) != 0) return -1;   /* http and https only */
    if (g_ff.avformat_network_init && !atomic_flag_test_and_set(&network_ready)) g_ff.avformat_network_init();
    fetch_clock_t clock = { GetTickCount64() + STATION_OPEN_MS };
    AVIOInterruptCB cb = { .callback = fetch_interrupt, .opaque = &clock };
    AVDictionary *options = NULL;
    g_ff.av_dict_set(&options, "protocol_whitelist", RUBRAVIEW_STREAM_PROTOCOLS, 0);
    g_ff.av_dict_set(&options, "rw_timeout", STATION_RW_TIMEOUT_US, 0);
    g_ff.av_dict_set(&options, "icy", "0", 0);   /* a list, not a stream: no metadata woven into it */
    AVIOContext *io = NULL;
    int opened = g_ff.avio_open2(&io, urls[0], AVIO_FLAG_READ, &cb, &options);
    g_ff.av_dict_free(&options);
    if (opened < 0 || !io) return -1;
    size_t got = 0;
    while (got < cap) {
        int want = cap - got > 65536 ? 65536 : (int)(cap - got);
        int n = g_ff.avio_read(io, out + got, want);
        if (n <= 0) break;
        got += (size_t)n;
    }
    g_ff.avio_closep(&io);
    return (int64_t)got;
}

static void ff_err_text(int err, char buf[96]) {
    buf[0] = '\0';
    if (g_ff.av_strerror && g_ff.av_strerror(err, buf, 96) == 0 && buf[0]) return;
    rubraview_fmt(buf, 96, "err {}", PROVEN_ARG(err));
}

/* The short probe was not enough: no picture and no sound found, or one found whose size or rate is not known yet
   (a transport stream, a film whose first keyframe is far in). */
static bool probe_wants_more(AVFormatContext *format) {
    int video = g_ff.av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    int audio = g_ff.av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (video < 0 && audio < 0) return true;
    for (unsigned i = 0; i < format->nb_streams; ++i) {
        const AVCodecParameters *par = format->streams[i]->codecpar;
        if (par->codec_type == AVMEDIA_TYPE_VIDEO && (par->width <= 0 || par->height <= 0)) return true;
        if (par->codec_type == AVMEDIA_TYPE_AUDIO && (par->sample_rate <= 0 || par->ch_layout.nb_channels <= 0)) return true;
    }
    return false;
}

static bool open_input(ff_media_t *m, ff_decode_t *d) {
    if (m->station) {
        if (!open_station(m, d)) {
            rubraview_fmt(m->open_why, sizeof(m->open_why), "station open failed");
            return false;
        }
    } else {
        rubraview_pal_media_log("ffmpeg: format opening");   /* RV-261 step 1 */
        bool from_cache = open_cached(m, d);
        int err = 0;
        if (!from_cache && ((err = g_ff.avformat_open_input(&d->format, m->path, NULL, NULL)) < 0 || !d->format)) {
            WCHAR wide[FF_PATH / 2];
            bool exists = MultiByteToWideChar(CP_UTF8, 0, m->path, -1, wide, FF_PATH / 2) > 0 &&
                          GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES;
            char eb[96];
            ff_err_text(err, eb);
            rubraview_fmt(m->open_why, sizeof(m->open_why), "avformat_open_input failed ({}, exists={})",
                          PROVEN_ARG(eb), PROVEN_ARG(exists ? "yes" : "no"));
            m->failure = exists ? RUBRAVIEW_MEDIA_FAIL_CONTAINER : RUBRAVIEW_MEDIA_FAIL_FILE;
            return false;
        }
        rubraview_pal_media_log("ffmpeg: format open, streams probing");
        if (!from_cache) {
            /* RV-393: fast-start probe (512 KB / 0.5 s) with fallback to full 5 MB / 5 s. */
            d->format->probesize = 512 * 1024;
            d->format->max_analyze_duration = 500000;
        }
        if ((err = g_ff.avformat_find_stream_info(d->format, NULL)) < 0) {
            char eb[96];
            ff_err_text(err, eb);
            rubraview_fmt(m->open_why, sizeof(m->open_why), "avformat_find_stream_info failed ({})", PROVEN_ARG(eb));
            m->failure = RUBRAVIEW_MEDIA_FAIL_CONTAINER;
            return false;
        }
        if (!from_cache && probe_wants_more(d->format)) {
            rubraview_pal_media_log("ffmpeg: the short probe left a stream unknown, probing further");
            d->format->probesize = 5 * 1024 * 1024;
            d->format->max_analyze_duration = 5000000;
            (void)g_ff.avformat_find_stream_info(d->format, NULL);
        }
        rubraview_pal_media_log("ffmpeg: streams probed");
    }

    m->video_stream = g_ff.av_find_best_stream(d->format, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    /* The sound: the file's first track that can be decoded, in the
       file's own order (owner, 2026-09-22) — not FFmpeg's "best", which
       weighs flags and bit rates. */
    m->audio_stream = -1;
    for (unsigned i = 0; i < d->format->nb_streams && m->audio_stream < 0; ++i) {
        AVCodecParameters *par = d->format->streams[i]->codecpar;
        if (par->codec_type == AVMEDIA_TYPE_AUDIO && g_ff.avcodec_find_decoder(par->codec_id)) m->audio_stream = (int)i;
    }
    if (m->video_stream < 0 && m->audio_stream < 0) {
        rubraview_fmt(m->open_why, sizeof(m->open_why), "no decodable video or audio stream");
        m->failure = RUBRAVIEW_MEDIA_FAIL_CODEC;
        return false;
    }
    ff_collect_tracks(m, d->format);
    ff_collect_details(m, d->format);

    if (m->video_stream >= 0) {
        AVCodecParameters *par = d->format->streams[m->video_stream]->codecpar;
        const AVCodec *decoder = g_ff.avcodec_find_decoder(par->codec_id);
        const char *cname = g_ff.avcodec_get_name ? g_ff.avcodec_get_name(par->codec_id) : "unknown";
        uint32_t fourcc = par->codec_tag ? (uint32_t)par->codec_tag
                        : (par->codec_id == AV_CODEC_ID_HEVC ? RUBRAVIEW_FOURCC('H', 'E', 'V', 'C') : 0);
        if (!decoder || par->width <= 0 || par->height <= 0 ||
            par->width > MAX_DIMENSION || par->height > MAX_DIMENSION) {
            rubraview_fmt(m->open_why, sizeof(m->open_why), "{} for codec {} ({}x{})",
                          PROVEN_ARG(!decoder ? "no FFmpeg decoder" : "invalid video size"),
                          PROVEN_ARG(cname ? cname : "unknown"),
                          PROVEN_ARG((int)par->width), PROVEN_ARG((int)par->height));
            m->failure = rubraview_media_classify(true, true, false, fourcc);
            return false;
        }
        /* RV-149: on the card where it is offered and can. RV-151 (D-181): an HDR film our shader tone maps too,
           when the card gives it as P010 (10-bit 4:2:0); one shown as before stays on the processor. Anything
           refused is decoded on the processor. */
        bool hdr = par->color_trc == AVCOL_TRC_SMPTE2084 || par->color_trc == AVCOL_TRC_ARIB_STD_B67;
        if (hdr) ff_tone_setup(m, par);
        m->hw_why = rubraview_ffmpeg_hw_refusal(m->gpu.mode, m->gpu.device != NULL, m->gpu.decoder_profiles,
                                                !hdr ? RUBRAVIEW_HW_SDR : m->hdr_pass ? RUBRAVIEW_HW_HDR_TONED : RUBRAVIEW_HW_HDR_UNTONED,
                                                ff_hw_api());
        if (!m->hw_why && m->hdr_pass && par->format != AV_PIX_FMT_YUV420P10LE)
            m->hw_why = N_("an HDR film other than 10-bit 4:2:0 is decoded on the processor");
        bool opened_video = false;
        if (!m->hw_why) {
            d->video = g_ff.avcodec_alloc_context3(decoder);
            if (d->video && g_ff.avcodec_parameters_to_context(d->video, par) >= 0 && ff_hw_attach(m, d->video)) {
                d->video->thread_count = 1;   /* D3D11VA decodes on one thread */
                opened_video = g_ff.avcodec_open2(d->video, decoder, NULL) >= 0;
            }
            if (opened_video) {
                m->hw_attached = true;
            } else {
                if (d->video) g_ff.avcodec_free_context(&d->video);
                if (m->hw_device) g_ff.av_buffer_unref(&m->hw_device);
                m->hw_why = N_("FFmpeg could not take the graphics card for this film");
            }
        }
        if (!opened_video) {
            d->video = g_ff.avcodec_alloc_context3(decoder);
            if (d->video) {   /* 1.25.1: every core of the processor (it decoded on one) */
                d->video->thread_count = 0;
                d->video->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
            }
            int v_err = (!d->video || g_ff.avcodec_parameters_to_context(d->video, par) < 0)
                      ? AVERROR(ENOMEM) : g_ff.avcodec_open2(d->video, decoder, NULL);
            if (v_err < 0) {
                char eb[96];
                ff_err_text(v_err, eb);
                rubraview_fmt(m->open_why, sizeof(m->open_why), "avcodec_open2 failed for {} ({})",
                              PROVEN_ARG(cname ? cname : "unknown"), PROVEN_ARG(eb));
                m->failure = rubraview_media_classify(true, true, false, fourcc);
                return false;
            }
            if (!hdr) ff_sdr_setup(m, d->video, par);
        }
        m->width = par->width;
        m->height = par->height;
        if (m->hosted && m->host.pixels) {   /* RV-176: the four pictures in memory the viewer maps too */
            size_t each = 0;
            uint8_t *base = rubraview_size_product(&each, (size_t)m->width, (size_t)m->height, 4u) ? m->host.pixels(m->host.context, each) : NULL;
            if (!base) {
                rubraview_fmt(m->open_why, sizeof(m->open_why), "shared frame memory allocation failed ({}x{})", PROVEN_ARG((int)m->width), PROVEN_ARG((int)m->height));
                m->failure = RUBRAVIEW_MEDIA_FAIL_FILE;
                return false;
            }
            for (int i = 0; i < SLOT_COUNT; ++i) m->slots[i].pixels = base + (size_t)i * each;
            m->pixels_shared = true;
        }
        for (int i = 0; i < SLOT_COUNT && !m->pixels_shared; ++i) {
            m->slots[i].pixels = (uint8_t*)rubraview_malloc_product((size_t)m->width, (size_t)m->height, 4u);
            if (!m->slots[i].pixels) {
                rubraview_fmt(m->open_why, sizeof(m->open_why), "out of memory allocating frame buffers ({}x{})", PROVEN_ARG((int)m->width), PROVEN_ARG((int)m->height));
                m->failure = RUBRAVIEW_MEDIA_FAIL_FILE;
                return false;
            }
        }
    }

    if (m->audio_stream >= 0) {
        bool ready = ff_open_audio_stream(m, d, m->audio_stream);
        if (ready) {
            size_t capacity = (size_t)m->audio_rate * m->audio_channels * PCM_RING_SECONDS;
            m->pcm_storage = (float*)rubraview_malloc_product(capacity, sizeof(float), 1);
            if (m->pcm_storage && rubraview_pcm_ring_init(&m->pcm, m->pcm_storage, capacity)) {
                m->audio = rubraview_pal_audio_open(m->audio_rate, m->audio_channels, &m->pcm);
            }
        }
        if (!m->audio) {
            /* No device, or a sound we cannot decode: the picture plays alone. */
            m->audio_stream = -1;
            rubraview_free(m->pcm_storage);
            m->pcm_storage = NULL;
        }
    }

    AVRational rate = m->video_stream >= 0 ? d->format->streams[m->video_stream]->avg_frame_rate
                                           : (AVRational){0, 1};
    double fps = (m->video_stream >= 0 && rate.den > 0) ? av_q2d(rate) : 0.0;
    if (!(isfinite(fps) && fps >= 0.0 && fps <= 1000.0)) {
        AVRational r = m->video_stream >= 0 ? d->format->streams[m->video_stream]->r_frame_rate : (AVRational){0, 1};
        double rfps = r.den > 0 ? av_q2d(r) : 0.0;
        fps = (isfinite(rfps) && rfps >= 0.0 && rfps <= 1000.0) ? rfps : 0.0;
    }
    m->ok = true;
    m->failure = RUBRAVIEW_MEDIA_OPENED;
    m->info = (rubraview_media_info_t){
        .backend = RUBRAVIEW_BACKEND_FFMPEG,
        .duration_seconds = d->format->duration > 0 ? (double)d->format->duration / AV_TIME_BASE : 0.0,
        .frame_rate = fps,
        .width = m->width,
        .height = m->height,
        .has_video = m->video_stream >= 0,
        .has_audio = m->audio_stream >= 0 || g_ff.av_find_best_stream(d->format, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0) >= 0,
        .audio_output = m->audio != NULL,
        /* D-117: Matroska gives no code; the codec's name stands in for it. */
        .video_fourcc = m->video_stream >= 0
            ? rubraview_info_fourcc_or_name((uint32_t)d->format->streams[m->video_stream]->codecpar->codec_tag,
                                            g_ff.avcodec_get_name(d->format->streams[m->video_stream]->codecpar->codec_id))
            : 0,
        .audio_sample_rate = m->audio_rate,
        .audio_channels = m->audio_channels,
        .bitrate_kbps = d->format->bit_rate > 0 ? (uint32_t)(d->format->bit_rate / 1000) : 0,
        .live = m->station,
    };
    if (m->station) m->info.duration_seconds = 0.0;   /* a guess from the bit rate would be wrong for a live one */
    if (m->video_stream >= 0) {   /* 1.25.1: the way to the screen, for the information window */
        rubraview_media_info_t *in = &m->info;
        in->hardware_decode = m->hw_attached;
        if (m->hw_attached) {   /* RV-149 */
            in->decode_threads = 0;
            rubraview_fmt(in->path_decoder, sizeof(in->path_decoder), "{}", PROVEN_ARG(N_("FFmpeg's decoder on the graphics card (D3D11VA)")));
            rubraview_fmt(in->path_colours, sizeof(in->path_colours), "{}", PROVEN_ARG(N_("the card's video processor (Direct3D 11), to BGRA")));
            rubraview_fmt(in->path_handover, sizeof(in->path_handover), "{}", PROVEN_ARG(N_("a shared texture (keyed mutex), copied on the card into the page's")));
        } else {
            in->decode_threads = d->video->thread_count > 0 ? d->video->thread_count : -1;
            rubraview_fmt(in->path_decoder, sizeof(in->path_decoder), "{}", PROVEN_ARG(N_("FFmpeg's decoder on the processor")));
            if (m->sdr_pass) {
                in->sdr_gpu = true;
                rubraview_fmt(in->path_colours, sizeof(in->path_colours), "{}", PROVEN_ARG(N_("our shader on the graphics card (Direct3D 11), 8-bit YUV to BGRA")));
                rubraview_fmt(in->path_handover, sizeof(in->path_handover), "{}", PROVEN_ARG(N_("the planes uploaded as they are; a shared texture (keyed mutex), copied on the card into the page's")));
            } else {
                rubraview_fmt(in->path_colours, sizeof(in->path_colours), "{}", PROVEN_ARG(N_("swscale on the processor, bilinear, to BGRA")));
                rubraview_fmt(in->path_handover, sizeof(in->path_handover), "{}", PROVEN_ARG(N_("pixels written into the page's texture, a picture at a time")));
            }
            rubraview_fmt(in->path_why_software, sizeof(in->path_why_software), "{}", PROVEN_ARG(m->hw_why ? m->hw_why : ""));
        }
        in->hdr_transfer = (int32_t)m->tone.transfer;
        rubraview_fmt(in->path_hdr_why, sizeof(in->path_hdr_why), "{}", PROVEN_ARG(m->hdr_why ? m->hdr_why : ""));
        if (m->hdr_pass) {   /* RV-150 */
            in->hdr_tone_mapped = true;
            in->hdr_output = m->tone.screen_peak_nits > 0.0;   /* RV-153 */
            rubraview_fmt(in->path_colours, sizeof(in->path_colours), "{}", PROVEN_ARG(N_("our shader on the graphics card (Direct3D 11): BT.2390 tone mapping, BT.2020 to sRGB")));
            rubraview_fmt(in->path_handover, sizeof(in->path_handover), "{}",
                     PROVEN_ARG(m->hw_attached ? N_("the card's picture (P010) copied on the card for the shader; a shared texture (keyed mutex), copied on the card into the page's")   /* RV-151 */
                     : m->tone_test_p010 == 1 ? "RUBRAVIEW_HDR_P010: the planes packed as P010 into a texture array, then as the card's"
                     : m->tone_test_p010 == 2 ? "RUBRAVIEW_HDR_P010: the planes packed as P010 in memory, then as the card's brought back"
                     : N_("the planes uploaded as they are; a shared texture (keyed mutex), copied on the card into the page's")));
        }
    }
    return true;
}

static void free_decode(ff_decode_t *d) {
    if (d->sws) g_ff.sws_freeContext(d->sws);
    if (d->swr) g_ff.swr_free(&d->swr);
    if (d->video) g_ff.avcodec_free_context(&d->video);
    if (d->audio) g_ff.avcodec_free_context(&d->audio);
    if (d->frame) g_ff.av_frame_free(&d->frame);
    if (d->swframe) g_ff.av_frame_free(&d->swframe);
    if (d->packet) g_ff.av_packet_free(&d->packet);
    if (d->format) g_ff.avformat_close_input(&d->format);
    cache_let_go(d);   /* RV-216: after the format, which reads through it to the end */
}

/* Puts one decoded picture in the ring, waiting for room while playing
   but never longer than VIDEO_ROOM_WAIT_MS: the sound must not end up
   waiting on the picture. Returns false when the caller should stop. */
/* ---- RV-139 (D-184, D-185): pictures written by the user's FFmpeg ---- */

static const char *const AV1_ENCODERS[] = { "libaom-av1", "libsvtav1", "librav1e" };

static bool ff_encode_api(void) {
    return g_ff.avcodec_find_encoder_by_name && g_ff.avcodec_send_frame && g_ff.avcodec_receive_packet &&
           g_ff.av_frame_get_buffer && g_ff.av_opt_set;
}

static bool ff_mux_api(void) {
    return g_ff.avcodec_parameters_from_context && g_ff.av_guess_format && g_ff.avformat_alloc_output_context2 &&
           g_ff.avformat_new_stream && g_ff.avformat_free_context && g_ff.avformat_write_header && g_ff.av_write_frame &&
           g_ff.av_write_trailer && g_ff.avio_open_dyn_buf && g_ff.avio_close_dyn_buf && g_ff.av_free;
}

/* The AV1 encoder for this picture: libaom for 4:4:4 or transparency (it codes both), else the first there is. */
static const AVCodec *ff_av1_encoder(bool needs_aom) {
    const AVCodec *aom = g_ff.avcodec_find_encoder_by_name("libaom-av1");
    if (needs_aom && aom) return aom;
    for (size_t i = 0; i < sizeof(AV1_ENCODERS) / sizeof(AV1_ENCODERS[0]); ++i) {
        const AVCodec *c = g_ff.avcodec_find_encoder_by_name(AV1_ENCODERS[i]);
        if (c) return c;
    }
    return NULL;
}

uint32_t rubraview_ffmpeg_local_image_encoders(proven_mem_mut_t names_view) {
    char *names = (char *)names_view.ptr;
    size_t size = (size_t)names_view.size;
    if (names && size) names[0] = '\0';
    if (!ff_available() || !ff_encode_api()) return 0;
    uint32_t found = 0;
    const AVCodec *jxl = g_ff.avcodec_find_encoder_by_name("libjxl");
    const AVCodec *av1 = ff_av1_encoder(false);
    if (jxl) found |= RUBRAVIEW_FFMPEG_WRITES_JXL;
    if (g_ff.avcodec_find_encoder_by_name("libjxl_anim")) found |= RUBRAVIEW_FFMPEG_WRITES_JXL_ANIM;
    if (av1 && ff_mux_api() && g_ff.av_guess_format("avif", NULL, NULL)) found |= RUBRAVIEW_FFMPEG_WRITES_AVIF;
    if ((found & RUBRAVIEW_FFMPEG_WRITES_AVIF) && g_ff.avcodec_find_encoder_by_name("libaom-av1")) found |= RUBRAVIEW_FFMPEG_WRITES_AVIF_ALPHA;
    if (names && size) rubraview_fmt(names, size, "{}{}{}", PROVEN_ARG(jxl ? "libjxl" : ""), PROVEN_ARG(jxl && av1 ? ", " : ""), PROVEN_ARG(av1 ? av1->name : ""));
    return found;
}

/* One picture of straight BGRA (the caller's rows made straight and, `flatten`, laid over white) into `frame`. */
static bool ff_fill_frame(AVFrame *frame, const uint8_t *bgra, int32_t width, int32_t height, bool flatten, struct SwsContext **sws) {
    const uint8_t *rows = bgra;
    uint8_t *flat = NULL;
    if (flatten) {
        flat = (uint8_t*)rubraview_malloc_product((size_t)width, (size_t)height, 4u);
        if (!flat) return false;
        for (size_t k = 0; k < (size_t)width * (size_t)height; ++k) {
            unsigned a = bgra[k * 4 + 3];
            for (int c = 0; c < 3; ++c) flat[k * 4 + c] = (uint8_t)((bgra[k * 4 + c] * a + 255u * (255u - a) + 127u) / 255u);
            flat[k * 4 + 3] = 255;
        }
        rows = flat;
    }
    if (!*sws) *sws = g_ff.sws_getContext(width, height, AV_PIX_FMT_BGRA, width, height, (enum AVPixelFormat)frame->format,
                                          SWS_BICUBIC | SWS_ACCURATE_RND | SWS_FULL_CHR_H_INT, NULL, NULL, NULL);
    bool ok = *sws != NULL;
    if (ok) {
        const uint8_t *src[4] = { rows, NULL, NULL, NULL };
        int stride[4] = { width * 4, 0, 0, 0 };
        ok = g_ff.sws_scale(*sws, src, stride, 0, height, frame->data, frame->linesize) == height;
    }
    rubraview_free(flat);
    return ok;
}

/* The alpha of straight BGRA as a grey plane (8 or 10 bits). */
static void ff_fill_alpha(AVFrame *frame, const uint8_t *bgra, int32_t width, int32_t height) {
    bool ten = frame->format == AV_PIX_FMT_GRAY10LE;
    for (int32_t y = 0; y < height; ++y) {
        uint8_t *row = frame->data[0] + (size_t)y * (size_t)frame->linesize[0];
        const uint8_t *in = bgra + (size_t)y * (size_t)width * 4u;
        for (int32_t x = 0; x < width; ++x) {
            unsigned a = in[x * 4 + 3];
            if (ten) { uint16_t v = (uint16_t)((a * 1023u + 127u) / 255u); row[x * 2] = (uint8_t)v; row[x * 2 + 1] = (uint8_t)(v >> 8); }
            else row[x] = (uint8_t)a;
        }
    }
}

static AVCodecContext *ff_still_codec(const AVCodec *encoder, int32_t width, int32_t height, enum AVPixelFormat format,
                                      const rubraview_ffmpeg_still_t *how, bool alpha_plane, bool global_header) {
    AVCodecContext *codec = g_ff.avcodec_alloc_context3(encoder);
    if (!codec) return NULL;
    char value[32];
    codec->width = width;
    codec->height = height;
    codec->pix_fmt = format;
    codec->time_base = (AVRational){ 1, 1000 };   /* a picture's time in milliseconds */
    codec->framerate = (AVRational){ 0, 1 };
    if (how->avif) {
        if (alpha_plane) {
            codec->color_range = AVCOL_RANGE_JPEG;
        } else {   /* swscale's default: BT.601, limited range; said so, with sRGB's primaries and curve */
            codec->colorspace = AVCOL_SPC_SMPTE170M;
            codec->color_range = AVCOL_RANGE_MPEG;
            codec->color_primaries = AVCOL_PRI_BT709;
            codec->color_trc = AVCOL_TRC_IEC61966_2_1;
        }
        if (global_header) codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        rubraview_fmt(value, sizeof(value), "{}", PROVEN_ARG((int)rubraview_export_av1_crf(how->quality)));
        g_ff.av_opt_set(codec, "crf", value, AV_OPT_SEARCH_CHILDREN);
        if (how->moving) g_ff.av_opt_set(codec, "g", "120", AV_OPT_SEARCH_CHILDREN);
        else g_ff.av_opt_set(codec, "still-picture", "1", AV_OPT_SEARCH_CHILDREN);   /* libaom */
        g_ff.av_opt_set(codec, "cpu-used", "6", AV_OPT_SEARCH_CHILDREN);        /* libaom: quick enough */
        g_ff.av_opt_set(codec, "row-mt", "1", AV_OPT_SEARCH_CHILDREN);
        g_ff.av_opt_set(codec, "preset", "8", AV_OPT_SEARCH_CHILDREN);          /* SVT-AV1 */
        g_ff.av_opt_set(codec, "speed", "6", AV_OPT_SEARCH_CHILDREN);           /* rav1e */
    } else {
        rubraview_fmt(value, sizeof(value), "{:.3}", PROVEN_ARG((double)(rubraview_export_jxl_distance(how->quality))));
        g_ff.av_opt_set(codec, "distance", value, AV_OPT_SEARCH_CHILDREN);
        g_ff.av_opt_set(codec, "effort", "7", AV_OPT_SEARCH_CHILDREN);
    }
    if (g_ff.avcodec_open2(codec, encoder, NULL) < 0) g_ff.avcodec_free_context(&codec);
    return codec;
}

/* Each picture's start and length in milliseconds, so a packet keeps its picture's time (the last one too). */
typedef struct ff_times { const int64_t *at, *ms; size_t count; } ff_times_t;

/* What a codec has ready: into the muxer's stream `stream`, or (no muxer) onto `bytes`. */
static bool ff_drain(AVCodecContext *codec, AVPacket *packet, AVFormatContext *mux, int stream, uint8_t **bytes, size_t *size,
                     const ff_times_t *times) {
    for (;;) {
        int r = g_ff.avcodec_receive_packet(codec, packet);
        if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) return true;
        if (r < 0) return false;
        bool ok = true;
        for (size_t k = 0; times && k < times->count; ++k)
            if (times->at[k] == packet->pts) { packet->duration = times->ms[k]; break; }
        if (mux) {
            AVRational from = codec->time_base, to = mux->streams[stream]->time_base;
            if (to.num > 0 && to.den > 0 && (from.num != to.num || from.den != to.den)) {
                if (packet->pts != AV_NOPTS_VALUE) packet->pts = packet->pts * (int64_t)from.num * to.den / ((int64_t)from.den * to.num);
                if (packet->dts != AV_NOPTS_VALUE) packet->dts = packet->dts * (int64_t)from.num * to.den / ((int64_t)from.den * to.num);
                packet->duration = packet->duration * (int64_t)from.num * to.den / ((int64_t)from.den * to.num);
            }
            packet->stream_index = stream;
            ok = g_ff.av_write_frame(mux, packet) >= 0;
        } else {
            uint8_t *grown = (uint8_t*)rubraview_realloc(*bytes, *size + (size_t)packet->size);
            if (grown) { proven_sys_mem_copy(grown + *size, packet->data, (size_t)packet->size); *bytes = grown; *size += (size_t)packet->size; }
            ok = grown != NULL;
        }
        g_ff.av_packet_unref(packet);
        if (!ok) return false;
    }
}

uint8_t *rubraview_pal_ffmpeg_pictures_encode(int32_t width, int32_t height, size_t count,
                                              bool (*picture)(void *context, size_t index, uint8_t *bgra, double *seconds),
                                              void *context, const rubraview_ffmpeg_still_t *how,
                                              size_t *out_size, const char **why) {
    if (rubraview_pal_ffmpeg_remote()) return rubraview_mhost_remote_pictures_encode(width, height, count, picture, context, how, out_size, why);
    const char *dummy;
    if (!why) why = &dummy;
    *why = NULL;
    if (!picture || !how || !out_size || width <= 0 || height <= 0 || count == 0) { *why = N_("no picture to write"); return NULL; }
    if (!ff_available()) { *why = N_("it is written by FFmpeg, which is not set up (Settings > Video)"); return NULL; }
    if (!ff_encode_api() || (how->avif && !ff_mux_api())) { *why = N_("these FFmpeg DLLs cannot write pictures"); return NULL; }
    size_t frame_bytes = (size_t)width * (size_t)height * 4u;
    uint8_t *bgra = (uint8_t*)rubraview_malloc_product(frame_bytes, 1, 1);
    if (!bgra) { *why = N_("out of memory"); return NULL; }

    /* first: is anything see-through (every picture of a moving one looked at) */
    bool alpha = false;
    double seconds = 0.0;
    for (size_t i = 0; i < count && !alpha; ++i) {
        if (!picture(context, i, bgra, &seconds)) { rubraview_free(bgra); *why = N_("a picture of it could not be read"); return NULL; }
        for (size_t k = 3; k < frame_bytes; k += 4) if (bgra[k] != 255) { alpha = true; break; }
    }
    bool ten = how->avif && how->bits == 10;
    const AVCodec *encoder = how->avif ? ff_av1_encoder(alpha || how->chroma444)
                           : g_ff.avcodec_find_encoder_by_name(count > 1 ? "libjxl_anim" : "libjxl");
    if (!encoder) {
        rubraview_free(bgra);
        *why = how->avif ? N_("this FFmpeg has no AV1 encoder (libaom, SVT-AV1 or rav1e)")
             : count > 1 ? N_("this FFmpeg cannot write a moving JPEG XL (libjxl_anim)") : N_("this FFmpeg has no JPEG XL encoder (libjxl)");
        return NULL;
    }
    bool aom = rubraview_cstr_cmp(encoder->name, "libaom-av1") == 0;
    bool alpha_plane = how->avif && alpha && aom;      /* AVIF's transparency: libaom's grey second picture */
    bool flatten = how->avif && alpha && !aom;         /* else laid over white */
    bool chroma444 = how->avif && how->chroma444 && rubraview_cstr_cmp(encoder->name, "libsvtav1") != 0;
    const AVOutputFormat *muxer = how->avif ? g_ff.av_guess_format("avif", NULL, NULL) : NULL;
    if (how->avif && !muxer) { rubraview_free(bgra); *why = N_("this FFmpeg cannot write AVIF files"); return NULL; }
    enum AVPixelFormat format = how->avif ? (chroma444 ? (ten ? AV_PIX_FMT_YUV444P10LE : AV_PIX_FMT_YUV444P)
                                                       : (ten ? AV_PIX_FMT_YUV420P10LE : AV_PIX_FMT_YUV420P))
                              : alpha ? AV_PIX_FMT_RGBA : AV_PIX_FMT_RGB24;

    rubraview_ffmpeg_still_t used = *how;
    used.moving = count > 1;
    bool global = muxer && (muxer->flags & AVFMT_GLOBALHEADER);
    AVCodecContext *colour = ff_still_codec(encoder, width, height, format, &used, false, global);
    AVCodecContext *grey = alpha_plane ? ff_still_codec(encoder, width, height, ten ? AV_PIX_FMT_GRAY10LE : AV_PIX_FMT_GRAY8, &used, true, global) : NULL;
    AVFrame *frame = NULL, *aframe = NULL;   /* a new one each picture: an encoder may hold the last one it was given */
    AVPacket *packet = g_ff.av_packet_alloc();
    AVFormatContext *mux = NULL;
    struct SwsContext *sws = NULL;
    uint8_t *bytes = NULL;
    size_t size = 0;
    bool ok = false;
    int64_t *starts = NULL, *lengths = NULL;
    ff_times_t times = { 0 };
    *why = N_("the encoder refused the picture");
    if (!colour || (alpha_plane && !grey) || !packet) goto done;
    if (muxer) {   /* the AV1 pictures into the HEIF boxes as they come */
        *why = N_("FFmpeg could not make the AVIF file");
        if (g_ff.avformat_alloc_output_context2(&mux, muxer, NULL, NULL) < 0 || !mux) { mux = NULL; goto done; }
        AVCodecContext *codecs[2] = { colour, grey };
        for (int k = 0; k < (alpha_plane ? 2 : 1); ++k) {
            AVStream *stream = g_ff.avformat_new_stream(mux, NULL);
            if (!stream || g_ff.avcodec_parameters_from_context(stream->codecpar, codecs[k]) < 0) goto done;
            stream->time_base = codecs[k]->time_base;
        }
        if (g_ff.avio_open_dyn_buf(&mux->pb) < 0) { mux->pb = NULL; goto done; }
        if (g_ff.avformat_write_header(mux, NULL) < 0) goto done;
        *why = N_("the encoder refused the picture");
    }
    int64_t at = 0;
    bool fed = true;
    starts = (int64_t*)rubraview_alloc_zero(count, sizeof(int64_t));
    lengths = (int64_t*)rubraview_alloc_zero(count, sizeof(int64_t));
    times = (ff_times_t){ .at = starts, .ms = lengths, .count = starts && lengths ? count : 0 };
    for (size_t i = 0; i < count && fed; ++i) {
        if (frame) g_ff.av_frame_free(&frame);
        if (aframe) g_ff.av_frame_free(&aframe);
        frame = g_ff.av_frame_alloc();
        aframe = alpha_plane ? g_ff.av_frame_alloc() : NULL;
        if (!frame || (alpha_plane && !aframe)) { fed = false; break; }
        frame->format = format; frame->width = width; frame->height = height;
        if (alpha_plane) { aframe->format = grey->pix_fmt; aframe->width = width; aframe->height = height; }
        fed = g_ff.av_frame_get_buffer(frame, 0) >= 0 && (!alpha_plane || g_ff.av_frame_get_buffer(aframe, 0) >= 0);
        fed = fed && picture(context, i, bgra, &seconds) && ff_fill_frame(frame, bgra, width, height, flatten, &sws);
        int64_t ms = (int64_t)llround((seconds > 0.0 ? seconds : 0.1) * 1000.0);
        frame->pts = at;
        frame->duration = ms;
        if (times.count) { starts[i] = at; lengths[i] = ms; }
        fed = fed && g_ff.avcodec_send_frame(colour, frame) >= 0 && ff_drain(colour, packet, mux, 0, &bytes, &size, &times);
        if (fed && alpha_plane) {
            ff_fill_alpha(aframe, bgra, width, height);
            aframe->pts = at;
            aframe->duration = ms;
            fed = g_ff.avcodec_send_frame(grey, aframe) >= 0 && ff_drain(grey, packet, mux, 1, &bytes, &size, &times);
        }
        at += ms;
    }
    if (!fed) goto done;
    if (g_ff.avcodec_send_frame(colour, NULL) < 0 || !ff_drain(colour, packet, mux, 0, &bytes, &size, &times)) goto done;
    if (alpha_plane && (g_ff.avcodec_send_frame(grey, NULL) < 0 || !ff_drain(grey, packet, mux, 1, &bytes, &size, &times))) goto done;
    if (mux) {
        *why = N_("FFmpeg could not make the AVIF file");
        bool written = g_ff.av_write_trailer(mux) >= 0;
        uint8_t *buffer = NULL;
        int length = g_ff.avio_close_dyn_buf(mux->pb, &buffer);
        mux->pb = NULL;
        rubraview_free(bytes);
        bytes = NULL;
        size = 0;
        if (written && buffer && length > 0 && (bytes = (uint8_t*)rubraview_alloc((size_t)length)) != NULL) {
            proven_sys_mem_copy(bytes, buffer, (size_t)length);
            size = (size_t)length;
        }
        if (buffer) g_ff.av_free(buffer);
    }
    ok = bytes != NULL && size > 0;
done:
    if (mux) {
        if (mux->pb) { uint8_t *buffer = NULL; g_ff.avio_close_dyn_buf(mux->pb, &buffer); if (buffer) g_ff.av_free(buffer); }
        g_ff.avformat_free_context(mux);
    }
    if (sws) g_ff.sws_freeContext(sws);
    rubraview_free(starts);
    rubraview_free(lengths);
    if (packet) g_ff.av_packet_free(&packet);
    if (frame) g_ff.av_frame_free(&frame);
    if (aframe) g_ff.av_frame_free(&aframe);
    if (colour) g_ff.avcodec_free_context(&colour);
    if (grey) g_ff.avcodec_free_context(&grey);
    rubraview_free(bgra);
    if (!ok) { rubraview_free(bytes); return NULL; }
    *why = NULL;
    *out_size = size;
    return bytes;
}

/* One picture: the pixbuf's rows, straight BGRA. */
typedef struct ff_one { const rubraview_pixbuf_t *px; } ff_one_t;

static bool ff_one_picture(void *context, size_t index, uint8_t *bgra, double *seconds) {
    const rubraview_pixbuf_t *px = ((ff_one_t*)context)->px;
    (void)index;
    *seconds = 0.0;
    bool rgba = px->format == RUBRAVIEW_PIXFMT_RGBA8;
    for (int32_t y = 0; y < px->height; ++y) {
        const uint8_t *in = px->pixels + (size_t)y * (size_t)px->stride;
        uint8_t *out = bgra + (size_t)y * (size_t)px->width * 4u;
        if (!rgba) { proven_sys_mem_copy(out, in, (size_t)px->width * 4u); continue; }
        for (int32_t x = 0; x < px->width; ++x) {
            out[x * 4] = in[x * 4 + 2]; out[x * 4 + 1] = in[x * 4 + 1]; out[x * 4 + 2] = in[x * 4]; out[x * 4 + 3] = in[x * 4 + 3];
        }
    }
    return true;
}

uint8_t *rubraview_pal_ffmpeg_image_encode(const rubraview_pixbuf_t *px, const rubraview_ffmpeg_still_t *how,
                                           size_t *out_size, const char **why) {
    if (rubraview_pal_ffmpeg_remote()) return rubraview_mhost_remote_image_encode(px, how, out_size, why);
    if (!px || !px->pixels || px->width <= 0 || px->height <= 0 ||
        (px->format != RUBRAVIEW_PIXFMT_BGRA8 && px->format != RUBRAVIEW_PIXFMT_RGBA8)) {
        if (why) *why = N_("no picture to write");
        return NULL;
    }
    ff_one_t one = { .px = px };
    return rubraview_pal_ffmpeg_pictures_encode(px->width, px->height, 1, ff_one_picture, &one, how, out_size, why);
}

/* ---- RV-149: decoding on the graphics card (D3D11VA) ---- */

static const GUID FF_IID_IDXGIKeyedMutex = { 0x9d8e1289, 0xd7b3, 0x465f, { 0x81, 0x26, 0x25, 0x0e, 0x34, 0x9a, 0xf8, 0x5d } };
static const GUID FF_IID_IDXGIResource = { 0x035f3ab4, 0x482e, 0x4e50, { 0xb4, 0x1f, 0x8a, 0x7f, 0x8b, 0xd8, 0x96, 0x0b } };

/* The decoder offers its formats: the card's when it is among them, else what it would pick itself. */
static enum AVPixelFormat ff_get_format(struct AVCodecContext *c, const enum AVPixelFormat *formats) {
    ff_media_t *m = (ff_media_t*)c->opaque;
    for (const enum AVPixelFormat *p = formats; *p != AV_PIX_FMT_NONE; ++p) {
        if (*p == AV_PIX_FMT_D3D11) {
            if (m) atomic_store_explicit(&m->hw_used, true, memory_order_release);
            return *p;
        }
    }
    if (m) atomic_store_explicit(&m->hw_used, false, memory_order_release);
    return g_ff.avcodec_default_get_format(c, formats);
}

static bool ff_hw_api(void) {
    return g_ff.av_hwdevice_ctx_alloc && g_ff.av_hwdevice_ctx_init && g_ff.av_buffer_ref && g_ff.av_buffer_unref &&
           g_ff.av_hwframe_transfer_data && g_ff.avcodec_default_get_format;
}

/* The renderer's decode device handed to FFmpeg — AddRef'd, since FFmpeg releases what it is given. False:
   the card is not taken, and the film decodes on the processor. */
static bool ff_hw_attach(ff_media_t *m, AVCodecContext *video) {
    ID3D11Device *device = (ID3D11Device*)m->gpu.device;
    AVBufferRef *ref = g_ff.av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
    if (!ref) return false;
    AVD3D11VADeviceContext *hw = (AVD3D11VADeviceContext*)((AVHWDeviceContext*)(void*)ref->data)->hwctx;
    ID3D11Device_AddRef(device);
    hw->device = device;
    ID3D11Device_GetImmediateContext(device, &hw->device_context);   /* a reference of its own, FFmpeg's to release */
    if (!hw->device_context || g_ff.av_hwdevice_ctx_init(ref) < 0) {
        g_ff.av_buffer_unref(&ref);   /* releases the device and its context */
        return false;
    }
    video->hw_device_ctx = g_ff.av_buffer_ref(ref);
    if (!video->hw_device_ctx) { g_ff.av_buffer_unref(&ref); return false; }
    video->get_format = ff_get_format;
    video->opaque = m;
    m->hw_device = ref;
    return true;
}

/* What the card was given for turning pictures, let go on the decode thread before FFmpeg's device goes. */
static void ff_hw_release(ff_media_t *m) {
    for (int i = 0; i < m->vp_in_count; ++i) if (m->vp_in[i].view) ID3D11VideoProcessorInputView_Release(m->vp_in[i].view);
    m->vp_in_count = 0;
    for (int i = 0; i < SLOT_COUNT; ++i) {
        if (m->slots[i].vp_out) { ID3D11VideoProcessorOutputView_Release(m->slots[i].vp_out); m->slots[i].vp_out = NULL; }
    }
    if (m->vp) { ID3D11VideoProcessor_Release(m->vp); m->vp = NULL; }
    if (m->vp_enum) { ID3D11VideoProcessorEnumerator_Release(m->vp_enum); m->vp_enum = NULL; }
    if (m->hw_device) g_ff.av_buffer_unref(&m->hw_device);
}

/* BT.709 for high definition and when the film says so, BT.601 otherwise; the film's range. */
static int ff_frame_space(const AVFrame *f) {
    bool bt709 = f->colorspace == AVCOL_SPC_BT709 ||
                 (f->colorspace != AVCOL_SPC_BT470BG && f->colorspace != AVCOL_SPC_SMPTE170M && f->height >= 720);
    bool full = f->color_range == AVCOL_RANGE_JPEG;
    return (bt709 ? 1 : 0) | (full ? 2 : 0);
}

/* The slot's texture: shared with the renderer's device, ordered by the keyed mutex; made on first use. */
static bool ff_slot_texture(ff_media_t *m, ff_slot_t *s, ID3D11Device *device) {
    if (s->texture) return s->mutex != NULL && (!m->hosted || s->shared != 0);   /* RV-176: one a viewer can open */
    D3D11_TEXTURE2D_DESC own = {
        .Width = (UINT)m->width, .Height = (UINT)m->height, .MipLevels = 1, .ArraySize = 1,
        .Format = m->tone.screen_peak_nits > 0.0 ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_B8G8R8A8_UNORM,   /* RV-153 */
        .SampleDesc = { .Count = 1, .Quality = 0 },
        .Usage = D3D11_USAGE_DEFAULT, .BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET,
        .MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX,
    };
    if (FAILED(ID3D11Device_CreateTexture2D(device, &own, NULL, &s->texture))) s->texture = NULL;
    if (s->texture && FAILED(ID3D11Texture2D_QueryInterface(s->texture, &FF_IID_IDXGIKeyedMutex, (void**)&s->mutex))) s->mutex = NULL;
    if (s->texture && m->hosted) {   /* RV-176: the handle the viewer opens it by, in its own process */
        IDXGIResource *resource = NULL;
        HANDLE shared = NULL;
        if (SUCCEEDED(ID3D11Texture2D_QueryInterface(s->texture, &FF_IID_IDXGIResource, (void**)&resource)) && resource) {
            IDXGIResource_GetSharedHandle(resource, &shared);
            IDXGIResource_Release(resource);
        }
        s->shared = (uint64_t)(uintptr_t)shared;
        if (!s->shared) return false;   /* a picture the viewer could not open: turned in memory instead */
    }
    return s->texture && s->mutex;
}

/* ---- RV-150 (D-180): HDR tone mapped on the card ---- */

/* The planes the shader reads: 10- or 12-bit, 4:2:0, 4:2:2 or 4:4:4, as FFmpeg's software decoders give them. */
static bool ff_tone_format(int format, int *bits, int *shift_x, int *shift_y) {
    switch (format) {
    case AV_PIX_FMT_YUV420P10LE: *bits = 10; *shift_x = 1; *shift_y = 1; return true;
    case AV_PIX_FMT_YUV422P10LE: *bits = 10; *shift_x = 1; *shift_y = 0; return true;
    case AV_PIX_FMT_YUV444P10LE: *bits = 10; *shift_x = 0; *shift_y = 0; return true;
    case AV_PIX_FMT_YUV420P12LE: *bits = 12; *shift_x = 1; *shift_y = 1; return true;
    case AV_PIX_FMT_YUV422P12LE: *bits = 12; *shift_x = 1; *shift_y = 0; return true;
    case AV_PIX_FMT_YUV444P12LE: *bits = 12; *shift_x = 0; *shift_y = 0; return true;
    default: return false;
    }
}

/* MaxCLL and the mastering display's brightest, from side data of either kind; 0 where absent. */
static void ff_light_levels(int type, proven_mem_view_t data_view, double *max_cll, double *mastering) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    size_t size = (size_t)data_view.size;
    if (!data) return;
    if (type == 0 && size >= sizeof(AVContentLightMetadata)) {
        const AVContentLightMetadata *c = (const AVContentLightMetadata*)(const void*)data;
        if (c->MaxCLL > 0) *max_cll = (double)c->MaxCLL;
    } else if (type == 1 && size >= sizeof(AVMasteringDisplayMetadata)) {
        const AVMasteringDisplayMetadata *md = (const AVMasteringDisplayMetadata*)(const void*)data;
        if (md->has_luminance && md->max_luminance.den > 0) *mastering = av_q2d(md->max_luminance);
    }
}

static const char *ff_tone_open(ff_media_t *m, const AVCodecParameters *par) {
    if (m->gpu.tone_mapping <= RUBRAVIEW_TONEMAP_OFF) return N_("HDR tone mapping is off (Settings > Video)");
    int bits = 0, sx = 0, sy = 0;
    if (!ff_tone_format(par->format, &bits, &sx, &sy)) return N_("this HDR film's picture format is not tone mapped");
    m->tone.bits = bits;
    m->tone_format = par->format;
    const wchar_t *test = _wgetenv(L"RUBRAVIEW_HDR_P010");
    m->tone_test_p010 = test && (test[0] == L'1' || test[0] == L'2') ? (int)(test[0] - L'0') : 0;
    const char *why = NULL;
    m->hdr_pass = rubraview_pal_hdr_pass_create(m->gpu.shader_device, &why);
    return m->hdr_pass ? NULL : why;
}

/* Called once the decoder is open: what the film says of itself, and the pass when it can be had. */
static void ff_tone_setup(ff_media_t *m, const AVCodecParameters *par) {
    m->tone.transfer = par->color_trc == AVCOL_TRC_SMPTE2084 ? RUBRAVIEW_HDR_PQ : RUBRAVIEW_HDR_HLG;
    m->tone.full_range = par->color_range == AVCOL_RANGE_JPEG;
    m->tone.white_nits = RUBRAVIEW_SDR_WHITE_NITS;
    double max_cll = 0.0, mastering = 0.0;
    for (int i = 0; i < par->nb_coded_side_data; ++i) {
        const AVPacketSideData *sd = &par->coded_side_data[i];
        if (sd->type == AV_PKT_DATA_CONTENT_LIGHT_LEVEL) ff_light_levels(0, rubraview_mem_view(sd->data, sd->size), &max_cll, &mastering);
        if (sd->type == AV_PKT_DATA_MASTERING_DISPLAY_METADATA) ff_light_levels(1, rubraview_mem_view(sd->data, sd->size), &max_cll, &mastering);
    }
    m->tone.peak_nits = m->tone.transfer == RUBRAVIEW_HDR_HLG ? 1000.0 : rubraview_hdr_peak(max_cll, mastering);
    m->tone_peak_read = max_cll > 0.0 || mastering > 0.0;
    m->hdr_why = ff_tone_open(m, par);
    if (m->hdr_pass && m->gpu.hdr_screen_peak > 0.0) {   /* RV-153: for an HDR screen, 1.0 its SDR white */
        m->tone.screen_peak_nits = m->gpu.hdr_screen_peak;
        m->tone.white_nits = m->gpu.hdr_sdr_white > 0.0 ? m->gpu.hdr_sdr_white : 80.0;
    }
    atomic_store_explicit(&m->tone_peak, m->tone.peak_nits, memory_order_release);
}

/* One HDR picture through the shader into the slot's texture: the decoder's planes in memory, or (RV-151) the
   card's P010, in place or brought back. False: it goes the old way. */
static bool ff_tone_blit(ff_media_t *m, const AVFrame *f, ff_slot_t *s) {
    if (f->width != m->width || f->height != m->height || !f->data[0]) return false;
    int bits = 10, sx = 1, sy = 1;
    bool card = f->format == AV_PIX_FMT_D3D11;
    if (card) {
        const AVHWFramesContext *frames = f->hw_frames_ctx ? (const AVHWFramesContext*)(const void*)f->hw_frames_ctx->data : NULL;
        if (!frames || frames->sw_format != AV_PIX_FMT_P010 || !m->hw_device) return false;
    } else if (f->format != AV_PIX_FMT_P010 && !ff_tone_format(f->format, &bits, &sx, &sy)) {
        return false;
    }
    if (!m->tone_peak_read && m->tone.transfer == RUBRAVIEW_HDR_PQ) {   /* the film said nothing in its header */
        m->tone_peak_read = true;
        double max_cll = 0.0, mastering = 0.0;
        for (int i = 0; i < f->nb_side_data; ++i) {
            const AVFrameSideData *sd = f->side_data[i];
            if (sd->type == AV_FRAME_DATA_CONTENT_LIGHT_LEVEL) ff_light_levels(0, rubraview_mem_view(sd->data, sd->size), &max_cll, &mastering);
            if (sd->type == AV_FRAME_DATA_MASTERING_DISPLAY_METADATA) ff_light_levels(1, rubraview_mem_view(sd->data, sd->size), &max_cll, &mastering);
        }
        m->tone.peak_nits = rubraview_hdr_peak(max_cll, mastering);
        atomic_store_explicit(&m->tone_peak, m->tone.peak_nits, memory_order_release);
    }
    if (!ff_slot_texture(m, s, (ID3D11Device*)m->gpu.shader_device)) return false;
    rubraview_tonemap_t tone = m->tone;
    tone.bits = bits;
    rubraview_hdr_planes_t planes = {
        .data = { f->data[0], f->data[1], f->data[2] },
        .stride = { f->linesize[0], f->linesize[1], f->linesize[2] },
        .width = f->width, .height = f->height,
        .chroma_width = (f->width + (1 << sx) - 1) >> sx, .chroma_height = (f->height + (1 << sy) - 1) >> sy,
    };
    rubraview_hdr_p010_t p010 = {
        .data = { f->data[0], f->data[1] }, .stride = { f->linesize[0], f->linesize[1] },
        .width = f->width, .height = f->height,
    };
    if (card) {
        p010.texture = (void*)f->data[0];
        p010.slice = (uint32_t)(intptr_t)f->data[1];
        p010.data[0] = p010.data[1] = NULL;
    } else if (f->format != AV_PIX_FMT_P010 && (planes.stride[0] <= 0 || planes.stride[1] <= 0 || planes.stride[2] <= 0)) {
        return false;
    }
    AVD3D11VADeviceContext *hw = card ? (AVD3D11VADeviceContext*)((AVHWDeviceContext*)(void*)m->hw_device->data)->hwctx : NULL;
    bool ok = false;
    if (IDXGIKeyedMutex_AcquireSync(s->mutex, 0, 500) == S_OK) {
        if (card) {
            hw->lock(hw->lock_ctx);   /* FFmpeg's decoder uses the same context */
            ok = rubraview_pal_hdr_pass_run_p010(m->hdr_pass, &p010, &tone, s->texture);
            hw->unlock(hw->lock_ctx);
        } else if (f->format == AV_PIX_FMT_P010) {
            ok = rubraview_pal_hdr_pass_run_p010(m->hdr_pass, &p010, &tone, s->texture);
        } else if (m->tone_test_p010) {
            ok = rubraview_pal_hdr_pass_run_as_p010(m->hdr_pass, &planes, &tone, s->texture, m->tone_test_p010 == 2);
        } else {
            ok = rubraview_pal_hdr_pass_run(m->hdr_pass, &planes, &tone, s->texture);
        }
        IDXGIKeyedMutex_ReleaseSync(s->mutex, 0);
    }
    return ok;
}

/* ---- D-334 follow-up: 8-bit SDR planar YUV on the graphics card ---- */

static bool ff_sdr_format(int format, int *shift_x, int *shift_y) {
    switch (format) {
    case AV_PIX_FMT_YUV420P:
    case AV_PIX_FMT_YUVJ420P: *shift_x = 1; *shift_y = 1; return true;
    case AV_PIX_FMT_YUV422P:
    case AV_PIX_FMT_YUVJ422P: *shift_x = 1; *shift_y = 0; return true;
    case AV_PIX_FMT_YUV444P:
    case AV_PIX_FMT_YUVJ444P: *shift_x = 0; *shift_y = 0; return true;
    default: return false;
    }
}

static rubraview_sdr_yuv_t ff_sdr_yuv_of(const AVFrame *f, int fallback_space, int fallback_range) {
    int spc = f->colorspace != AVCOL_SPC_UNSPECIFIED ? (int)f->colorspace : fallback_space;
    int rng = f->color_range != AVCOL_RANGE_UNSPECIFIED ? (int)f->color_range : fallback_range;
    rubraview_yuv_matrix_t matrix = RUBRAVIEW_YUV_BT601;
    if (spc == AVCOL_SPC_BT2020_NCL || spc == AVCOL_SPC_BT2020_CL) matrix = RUBRAVIEW_YUV_BT2020;
    else if (spc == AVCOL_SPC_BT709) matrix = RUBRAVIEW_YUV_BT709;
    else if (spc == AVCOL_SPC_BT470BG || spc == AVCOL_SPC_SMPTE170M || spc == AVCOL_SPC_SMPTE240M || spc == AVCOL_SPC_FCC)
        matrix = RUBRAVIEW_YUV_BT601;
    else if (f->height >= 720)
        matrix = RUBRAVIEW_YUV_BT709;
    bool jfmt = f->format == AV_PIX_FMT_YUVJ420P || f->format == AV_PIX_FMT_YUVJ422P || f->format == AV_PIX_FMT_YUVJ444P;
    return (rubraview_sdr_yuv_t){ .matrix = matrix, .full_range = jfmt || rng == AVCOL_RANGE_JPEG };
}

static void ff_sdr_setup(ff_media_t *m, const AVCodecContext *video, const AVCodecParameters *par) {
    if (!m->gpu.shader_device) return;
    char env[8] = "";
    DWORD en = GetEnvironmentVariableA("RUBRAVIEW_SDR_GPU", env, sizeof(env));
    if (en == 0 || en >= sizeof(env)) env[0] = '\0';
    bool sw = rubraview_pal_hdr_device_is_software(m->gpu.shader_device);
    if (!rubraview_sdr_gpu_want(sw, rubraview_sdr_gpu_env(env))) return;
    int fmt = video && video->pix_fmt != AV_PIX_FMT_NONE ? (int)video->pix_fmt : (int)par->format;
    int sx = 0, sy = 0;
    if (!ff_sdr_format(fmt, &sx, &sy)) return;
    const char *why = NULL;
    m->sdr_pass = rubraview_pal_hdr_pass_create(m->gpu.shader_device, &why);
    m->sdr_colorspace = (int)par->color_space;
    m->sdr_color_range = (int)par->color_range;
    rubraview_pal_media_log("ffmpeg: SDR 8-bit YUV shader {}{}",
                            PROVEN_ARG(m->sdr_pass ? "ready" : "refused: "),
                            PROVEN_ARG(m->sdr_pass ? "" : (why ? why : "unknown")));
}

static bool ff_sdr_blit(ff_media_t *m, const AVFrame *f, ff_slot_t *s) {
    int sx = 0, sy = 0;
    if (!m->sdr_pass || !m->gpu.shader_device || f->width != m->width || f->height != m->height ||
        !f->data[0] || !f->data[1] || !f->data[2] || !ff_sdr_format(f->format, &sx, &sy))
        return false;
    int32_t cw = (f->width + (1 << sx) - 1) >> sx, ch = (f->height + (1 << sy) - 1) >> sy;
    if (f->linesize[0] < f->width || f->linesize[1] < cw || f->linesize[2] < cw) return false;
    if (!ff_slot_texture(m, s, (ID3D11Device *)m->gpu.shader_device)) return false;
    rubraview_hdr_planes_t planes = {
        .data = { f->data[0], f->data[1], f->data[2] },
        .stride = { f->linesize[0], f->linesize[1], f->linesize[2] },
        .width = f->width, .height = f->height, .chroma_width = cw, .chroma_height = ch,
    };
    rubraview_sdr_yuv_t sdr = ff_sdr_yuv_of(f, m->sdr_colorspace, m->sdr_color_range);
    bool ok = false;
    if (IDXGIKeyedMutex_AcquireSync(s->mutex, 0, 500) == S_OK) {
        ok = rubraview_pal_hdr_pass_run_sdr8(m->sdr_pass, &planes, &sdr, s->texture);
        IDXGIKeyedMutex_ReleaseSync(s->mutex, 0);
    }
    return ok;
}

/* One picture of the card's turned into BGRA by its video processor, into the slot's own texture. */
static bool ff_vp_blit(ff_media_t *m, const AVFrame *f, ff_slot_t *s) {
    if (!m->hw_device || !f->data[0]) return false;
    AVD3D11VADeviceContext *hw = (AVD3D11VADeviceContext*)((AVHWDeviceContext*)(void*)m->hw_device->data)->hwctx;
    ID3D11Device *device = hw->device;
    ID3D11VideoDevice *vd = hw->video_device;
    ID3D11VideoContext *vc = hw->video_context;
    if (!device || !vd || !vc) return false;
    ID3D11Texture2D *source = (ID3D11Texture2D*)(void*)f->data[0];
    UINT slice = (UINT)(intptr_t)f->data[1];

    if (!ff_slot_texture(m, s, device)) return false;
    if (!m->vp || m->vp_w != f->width || m->vp_h != f->height) {
        for (int i = 0; i < SLOT_COUNT; ++i) {
            if (m->slots[i].vp_out) { ID3D11VideoProcessorOutputView_Release(m->slots[i].vp_out); m->slots[i].vp_out = NULL; }
        }
        for (int i = 0; i < m->vp_in_count; ++i) if (m->vp_in[i].view) ID3D11VideoProcessorInputView_Release(m->vp_in[i].view);
        m->vp_in_count = 0;
        if (m->vp) { ID3D11VideoProcessor_Release(m->vp); m->vp = NULL; }
        if (m->vp_enum) { ID3D11VideoProcessorEnumerator_Release(m->vp_enum); m->vp_enum = NULL; }
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC content = {
            .InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE,
            .InputFrameRate = { 25, 1 }, .InputWidth = (UINT)f->width, .InputHeight = (UINT)f->height,
            .OutputFrameRate = { 25, 1 }, .OutputWidth = (UINT)m->width, .OutputHeight = (UINT)m->height,
            .Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL,
        };
        if (FAILED(ID3D11VideoDevice_CreateVideoProcessorEnumerator(vd, &content, &m->vp_enum))) { m->vp_enum = NULL; return false; }
        if (FAILED(ID3D11VideoDevice_CreateVideoProcessor(vd, m->vp_enum, 0, &m->vp))) { m->vp = NULL; return false; }
        m->vp_w = f->width;
        m->vp_h = f->height;
        m->vp_space = -1;
    }
    if (!s->vp_out) {
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC out = { .ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D };
        if (FAILED(ID3D11VideoDevice_CreateVideoProcessorOutputView(vd, (ID3D11Resource*)s->texture, m->vp_enum, &out, &s->vp_out))) {
            s->vp_out = NULL;
            return false;
        }
    }
    ID3D11VideoProcessorInputView *in = NULL;
    for (int i = 0; i < m->vp_in_count && !in; ++i)
        if (m->vp_in[i].texture == source && m->vp_in[i].slice == slice) in = m->vp_in[i].view;
    if (!in) {
        if (m->vp_in_count >= VP_INPUTS) {   /* another pool: the views start again */
            for (int i = 0; i < m->vp_in_count; ++i) if (m->vp_in[i].view) ID3D11VideoProcessorInputView_Release(m->vp_in[i].view);
            m->vp_in_count = 0;
        }
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC desc = { .FourCC = 0, .ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D };
        desc.Texture2D.MipSlice = 0;
        desc.Texture2D.ArraySlice = slice;
        if (FAILED(ID3D11VideoDevice_CreateVideoProcessorInputView(vd, (ID3D11Resource*)source, m->vp_enum, &desc, &in))) return false;
        m->vp_in[m->vp_in_count].texture = source;
        m->vp_in[m->vp_in_count].slice = slice;
        m->vp_in[m->vp_in_count].view = in;
        m->vp_in_count++;
    }

    hw->lock(hw->lock_ctx);   /* FFmpeg's decoder uses the same context */
    int space = ff_frame_space(f);
    if (space != m->vp_space) {
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE input = { 0 }, output = { 0 };
        input.YCbCr_Matrix = (space & 1) ? 1 : 0;
        input.Nominal_Range = (space & 2) ? D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255 : D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        output.RGB_Range = 0;   /* full range RGB */
        ID3D11VideoContext_VideoProcessorSetStreamColorSpace(vc, m->vp, 0, &input);
        ID3D11VideoContext_VideoProcessorSetOutputColorSpace(vc, m->vp, &output);
        ID3D11VideoContext_VideoProcessorSetStreamFrameFormat(vc, m->vp, 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        ID3D11VideoContext_VideoProcessorSetStreamAutoProcessingMode(vc, m->vp, 0, FALSE);
        m->vp_space = space;
    }
    bool ok = false;
    if (IDXGIKeyedMutex_AcquireSync(s->mutex, 0, 500) == S_OK) {
        D3D11_VIDEO_PROCESSOR_STREAM stream = { .Enable = TRUE, .pInputSurface = in };
        ok = SUCCEEDED(ID3D11VideoContext_VideoProcessorBlt(vc, m->vp, s->vp_out, 0, 1, &stream));
        IDXGIKeyedMutex_ReleaseSync(s->mutex, 0);
    }
    hw->unlock(hw->lock_ctx);
    return ok;
}

static bool store_video(ff_media_t *m, ff_decode_t *d, double pts, double duration, uint64_t generation, bool preview) {
    size_t slot = 0;
    /* RV-273: the wait counted on the clock, not in sleeps. RV-274: it waits on the room event, set as the viewer takes
       a picture (and by a seek, a pause, quit), 50 ms at most; RUBRAVIEW_ROOM_SLEEP gives D-338's short sleeps */
    ULONGLONG since = GetTickCount64(), waited = 0;
    for (; !rubraview_spsc_acquire_write(m->ringp, &slot); waited = GetTickCount64() - since) {
        if (atomic_load_explicit(&m->quit, memory_order_acquire) ||
            atomic_load_explicit(&m->seek_generation, memory_order_acquire) != generation) return false;
        bool paused = atomic_load_explicit(&m->paused, memory_order_acquire);
        if (paused) { since = GetTickCount64(); waited = 0; }   /* a pause is no wait for room */
        if (!paused && waited >= VIDEO_ROOM_WAIT_MS) return true;   /* drop this picture */
        rubraview_pal_time_wait_room(m->room, paused ? 100 : 50, 5);   /* RV-274: until a picture is taken */
    }

    /* RV-149: a picture of the card's is turned there; when the card cannot, it is brought back and turned here */
    const AVFrame *src = d->frame;
    m->slots[slot].on_gpu = false;
    if (m->hdr_pass && ff_tone_blit(m, d->frame, &m->slots[slot])) {
        m->slots[slot].on_gpu = true;   /* RV-150; RV-151 the card's P010 where it is */
    } else if (m->sdr_pass && ff_sdr_blit(m, d->frame, &m->slots[slot])) {
        m->slots[slot].on_gpu = true;   /* D-334 follow-up: 8-bit SDR planar YUV on the card */
    } else if (d->frame->format == AV_PIX_FMT_D3D11) {
        if (!m->hdr_pass && ff_vp_blit(m, d->frame, &m->slots[slot])) {   /* the video processor knows no PQ */
            m->slots[slot].on_gpu = true;
        } else {
            if (!d->swframe) d->swframe = g_ff.av_frame_alloc();
            if (!d->swframe) return true;
            g_ff.av_frame_unref(d->swframe);
            if (g_ff.av_hwframe_transfer_data(d->swframe, d->frame, 0) < 0) return true;   /* this picture is dropped */
            src = d->swframe;
            if (m->hdr_pass && ff_tone_blit(m, src, &m->slots[slot])) m->slots[slot].on_gpu = true;   /* RV-151 */
        }
    }
    if (!m->slots[slot].on_gpu) {
        /* 1.25.1: one converter while the pictures keep their size and format (one was made and freed a picture) */
        if (d->sws && (d->sws_w != src->width || d->sws_h != src->height || d->sws_format != src->format)) {
            g_ff.sws_freeContext(d->sws);
            d->sws = NULL;
        }
        if (!d->sws) {
            d->sws = g_ff.sws_getContext(src->width, src->height, (enum AVPixelFormat)src->format,
                                         m->width, m->height, AV_PIX_FMT_BGRA, SWS_BILINEAR, NULL, NULL, NULL);
            d->sws_w = src->width;
            d->sws_h = src->height;
            d->sws_format = src->format;
        }
        if (!d->sws) return true;
        uint8_t *dst[4] = { m->slots[slot].pixels, NULL, NULL, NULL };
        int stride[4] = { m->width * 4, 0, 0, 0 };
        g_ff.sws_scale(d->sws, (const uint8_t *const*)src->data, src->linesize, 0, src->height, dst, stride);
    }

    m->slots[slot].pts = pts;
    m->slots[slot].duration = duration;
    m->slots[slot].generation = generation;
    m->slots[slot].preview = preview;
    if (m->hosted && m->host.slots) {   /* RV-176: what the viewer reads of it, before it is published */
        m->host.slots[slot] = (rubraview_mhost_slot_t){
            .pts = pts, .duration = duration, .generation = generation, .flags = preview ? RUBRAVIEW_MHOST_SLOT_PREVIEW : 0u,
            .on_gpu = m->slots[slot].on_gpu ? 1u : 0u, .shared_handle = m->slots[slot].on_gpu ? m->slots[slot].shared : 0,
        };
    }
    atomic_fetch_add_explicit(&m->pictures, 1, memory_order_relaxed);
    rubraview_spsc_commit_write(m->ringp);
    return true;
}

/* The decoder found out, from the sound itself, that it is not what the
   header said (HE-AAC written as its 24 kHz core, one channel that is
   two): the resampler is told, or the sound is heard at the wrong speed.
   What goes to the device stays as it was opened. */
static bool audio_matches_resampler(ff_media_t *m, ff_decode_t *d) {
    const AVFrame *f = d->frame;
    if (f->sample_rate <= 0 || f->ch_layout.nb_channels <= 0) return true;
    if (f->sample_rate == d->swr_rate && f->ch_layout.nb_channels == d->swr_channels && f->format == d->swr_format) return true;
    struct SwrContext *swr = NULL;
    AVChannelLayout out_layout;
    g_ff.av_channel_layout_default(&out_layout, (int)m->audio_channels);
    if (g_ff.swr_alloc_set_opts2(&swr, &out_layout, AV_SAMPLE_FMT_FLT, (int)m->audio_rate,
                                 &f->ch_layout, (enum AVSampleFormat)f->format, f->sample_rate, 0, NULL) < 0 ||
        !swr || g_ff.swr_init(swr) < 0) {
        if (swr) g_ff.swr_free(&swr);
        return false;
    }
    g_ff.swr_free(&d->swr);
    d->swr = swr;
    d->swr_rate = f->sample_rate;
    d->swr_channels = f->ch_layout.nb_channels;
    d->swr_format = f->format;
    return true;
}

static void store_audio(ff_media_t *m, ff_decode_t *d, double pts, double *skip_until, uint64_t generation) {
    if (!audio_matches_resampler(m, d)) return;
    /* Room for the frame at the device's rate, which may be the higher one. */
    int max_out = (int)((int64_t)d->frame->nb_samples * (int64_t)m->audio_rate / (d->swr_rate > 0 ? d->swr_rate : 1)) + 256;
    float *converted = (float*)rubraview_malloc_product((size_t)max_out, m->audio_channels, sizeof(float));
    if (!converted) return;
    uint8_t *out[1] = { (uint8_t*)(void*)converted };
    int frames = g_ff.swr_convert(d->swr, out, max_out, (const uint8_t *const*)d->frame->extended_data,
                                  d->frame->nb_samples);
    if (frames > 0) {
        size_t skip = 0;
        if (*skip_until >= 0.0) {
            double end = pts + (double)frames / (double)m->audio_rate;
            if (end <= *skip_until + 1e-4) skip = (size_t)frames;
            else {
                if (pts < *skip_until) skip = (size_t)((*skip_until - pts) * (double)m->audio_rate);
                *skip_until = -1.0;
            }
        }
        if ((size_t)frames > skip && !d->audio_begun) {
            /* The first sound is not always where the film's time begins
               or where a seek asked: a sound track that starts half a
               second after the pictures was heard half a second early,
               the device counting from the time asked for. As Media
               Foundation's reader does since D-115. */
            double starts = pts + (double)skip / (double)m->audio_rate;
            d->audio_begun = true;
            if (m->audio && (starts - d->audio_base > 0.05 || d->audio_base - starts > 0.05)) rubraview_pal_audio_flush(m->audio, starts);
        }
        const float *data = converted + skip * m->audio_channels;
        size_t count = ((size_t)frames > skip ? (size_t)frames - skip : 0) * m->audio_channels;
        while (count > 0) {
            size_t n = rubraview_pcm_ring_write(&m->pcm, data, count);
            data += n;
            count -= n;
            if (count == 0) break;
            if (atomic_load_explicit(&m->quit, memory_order_acquire) ||
                atomic_load_explicit(&m->seek_generation, memory_order_acquire) != generation) break;
            rubraview_pal_time_wait_room(m->room, 50, 2);   /* RV-274: until the sound thread reads */
        }
    }
    rubraview_free(converted);
}

/* One packet through its decoder, and what comes out to the slots or the ring. */
static void decode_packet(ff_media_t *m, ff_decode_t *d, AVPacket *packet, double *skip_video, double *skip_audio,
                          uint64_t generation) {
    bool is_video = packet->stream_index == m->video_stream && d->video;
    bool is_audio = packet->stream_index == m->audio_stream && d->audio;
    AVCodecContext *decoder = is_video ? d->video : is_audio ? d->audio : NULL;
    if (!decoder) return;
    /* RV-393: skip decoding audio packets well before an active seek target. */
    if (is_audio && *skip_audio >= 0.0 && packet->pts != AV_NOPTS_VALUE) {
        double pkt_t = stream_time(d->format, packet->stream_index, packet->pts);
        if (pkt_t + 0.15 < *skip_audio) return;
    }
    /* RV-393: non-reference pictures are dropped while catching up after the preview keyframe. Judged by the time of
       the packet going in: the pictures coming out are behind it by as many as the decoder's threads hold. */
    if (is_video && !d->landing) {
        bool drop = false;
        if (*skip_video >= 0.0 && d->skipped >= 1 && packet->pts != AV_NOPTS_VALUE) {
            double lasts = packet->duration > 0 ? stream_seconds(d->format, m->video_stream, packet->duration) : 0.0;
            drop = stream_time(d->format, packet->stream_index, packet->pts) + (lasts > 0.15 ? lasts : 0.15) < *skip_video;
        }
        d->video->skip_frame = drop ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
    }
    if (g_ff.avcodec_send_packet(decoder, packet) < 0) return;
    while (g_ff.avcodec_receive_frame(decoder, d->frame) >= 0) {
        if (atomic_load_explicit(&m->seek_generation, memory_order_acquire) != generation) {
            g_ff.av_frame_unref(d->frame);
            break;
        }
        double pts = stream_time(d->format, packet->stream_index, d->frame->best_effort_timestamp);
        if (is_video) {
            double duration = d->frame->duration > 0
                ? stream_seconds(d->format, m->video_stream, d->frame->duration)
                : (m->info.frame_rate > 0.0 ? 1.0 / m->info.frame_rate : 1.0 / 30.0);
            if (d->landing) {
                /* RV-261: a keyframe seek has landed: the sound starts where the picture does. */
                d->landing = false;
                *skip_audio = pts;
                d->audio_base = pts;
                d->video->skip_frame = AVDISCARD_DEFAULT;
                if (m->audio) rubraview_pal_audio_flush(m->audio, pts);
                rubraview_pal_media_log("ffmpeg: landed on the keyframe at {:.3} s", PROVEN_ARG(pts));
            }
            bool before = *skip_video >= 0.0 && pts + duration <= *skip_video + 1e-4;
            /* RV-261: the first picture short of the target is shown at once, marked as a preview */
            if (before && ++d->skipped == 1) {
                rubraview_pal_media_log("ffmpeg: keyframe at {:.3} s shown ahead of {:.3} s", PROVEN_ARG(pts), PROVEN_ARG(*skip_video));
                if (!store_video(m, d, pts, duration, generation, true)) { g_ff.av_frame_unref(d->frame); break; }
            }
            if (!before) {
                if (*skip_video >= 0.0) rubraview_pal_media_log("ffmpeg: picture at {:.3} s decoded after the seek, {} passed over", PROVEN_ARG(pts), PROVEN_ARG(d->skipped));
                *skip_video = -1.0;
                if (!store_video(m, d, pts, duration, generation, false)) { g_ff.av_frame_unref(d->frame); break; }
            }
        } else {
            store_audio(m, d, pts, skip_audio, generation);
        }
        g_ff.av_frame_unref(d->frame);
    }
}

/* The sound waiting for the device is under a quarter of a second, and
   there is a sound to feed: reading on matters more than the pictures. */
static bool sound_runs_low(ff_media_t *m, const ff_decode_t *d) {
    if (!m->audio || !d->audio || m->audio_stream < 0) return false;
    if (atomic_load_explicit(&m->paused, memory_order_acquire)) return false;
    return rubraview_pcm_ring_count(&m->pcm) < (size_t)m->audio_rate * m->audio_channels / 4u;
}

static void decode_loop(ff_media_t *m, ff_decode_t *d) {
    uint64_t generation = atomic_load_explicit(&m->seek_generation, memory_order_acquire);
    double skip_video = -1.0, skip_audio = -1.0;
    bool ended = false, read_out = false;
    AVPacket *pending[PENDING_PICTURES] = {0};
    size_t first = 0, waiting = 0;
    bool pending_ready = true;
    for (size_t i = 0; i < PENDING_PICTURES; ++i) {
        pending[i] = g_ff.av_packet_alloc();
        if (!pending[i]) pending_ready = false;
    }

    while (!atomic_load_explicit(&m->quit, memory_order_acquire)) {
        /* RV-158: what a station says is playing, looked at once a second */
        if (m->station && d->format && d->format->pb && g_ff.av_opt_get && GetTickCount64() - m->icy_looked_ms >= 1000) {
            m->icy_looked_ms = GetTickCount64();
            uint8_t *packet = NULL;
            if (g_ff.av_opt_get(d->format->pb, "icy_metadata_packet", AV_OPT_SEARCH_CHILDREN, &packet) >= 0 && packet) {
                char title[sizeof(m->icy_title)];
                size_t n = rubraview_stream_icy_title(proven_u8str_view_from_cstr((const char *)packet), title, sizeof(title));
                if (n > 0) {
                    AcquireSRWLockExclusive(&m->icy_lock);
                    proven_sys_mem_copy(m->icy_title, title, n + 1);
                    ReleaseSRWLockExclusive(&m->icy_lock);
                }
            }
            if (packet && g_ff.av_free) g_ff.av_free(packet);
        }
        /* §3.16.2: another sound track was asked for. Only this thread
           may touch the decoder, so the request is applied here. */
        int32_t asked = atomic_exchange_explicit(&m->pending_audio_stream, -1, memory_order_acq_rel);
        if (asked >= 0 && asked != m->audio_stream) {
            uint32_t old_rate = m->audio_rate, old_channels = m->audio_channels;
            if (ff_open_audio_stream(m, d, asked)) {
                m->audio_stream = asked;
                for (size_t i = 0; i < m->tracks.count; ++i) {
                    if (m->tracks.tracks[i].kind == RUBRAVIEW_TRACK_AUDIO &&
                        m->tracks.tracks[i].stream_index == asked) m->tracks.current_audio = (int32_t)i;
                }
                if (m->audio_rate != old_rate || m->audio_channels != old_channels) {
                    /* A different format is a different device and a
                       different ring; the old sound is dropped, not mixed. */
                    AcquireSRWLockExclusive(&m->audio_lock);
                    if (!rubraview_pal_audio_close(m->audio)) m->sound_stuck = true;   /* its ring is not ours to make anew */
                    else rubraview_free(m->pcm_storage);
                    m->audio = NULL;
                    size_t capacity = (size_t)m->audio_rate * m->audio_channels * PCM_RING_SECONDS;
                    m->pcm_storage = m->sound_stuck ? NULL : (float*)rubraview_malloc_product(capacity, sizeof(float), 1);
                    if (m->pcm_storage && rubraview_pcm_ring_init(&m->pcm, m->pcm_storage, capacity)) {
                        m->audio = rubraview_pal_audio_open(m->audio_rate, m->audio_channels, &m->pcm);
                    }
                    if (!m->audio) {
                        rubraview_free(m->pcm_storage);
                        m->pcm_storage = NULL;
                        m->audio_stream = -1;
                    } else {
                        /* The new device is as the old one was left: it was
                           opened silent and at full level, so a track of
                           another format was not heard and its clock stood. */
                        rubraview_pal_audio_set_gain(m->audio, (double)atomic_load_explicit(&m->audio_gain_millionths, memory_order_acquire) / 1e6);
                        rubraview_pal_audio_set_playing(m->audio, !atomic_load_explicit(&m->paused, memory_order_acquire));
                        /* A new device counts from 0: its first sound says where the film is. */
                        d->audio_begun = false;
                        d->audio_base = -1.0e9;
                    }
                    ReleaseSRWLockExclusive(&m->audio_lock);
                }
            }
        }

        uint64_t limit = atomic_exchange_explicit(&m->read_limit, 0, memory_order_acq_rel);   /* RV-261 */
        if (limit && d->cache) rubraview_pal_filmcache_read_limit(d->cache, limit);
        uint64_t wanted = atomic_load_explicit(&m->seek_generation, memory_order_acquire);
        if (wanted != generation) {
            generation = wanted;
            int64_t target = atomic_load_explicit(&m->seek_target_100ns, memory_order_relaxed);
            double seconds = (double)target / 1e7;
            int32_t mode = d->video ? atomic_load_explicit(&m->seek_mode, memory_order_relaxed) : RUBRAVIEW_SEEK_EXACT;
            if (m->audio) rubraview_pal_audio_flush(m->audio, seconds);
            rubraview_pal_media_log("ffmpeg: seek to {:.3} s taken{}", PROVEN_ARG(seconds),
                                    PROVEN_ARG(mode == RUBRAVIEW_SEEK_EXACT ? "" : mode == RUBRAVIEW_SEEK_KEY_BACK ? ", to the keyframe before" : ", to the keyframe after"));
            /* RV-261: forward, the keyframe at or after the place (the index's next one); otherwise the one before */
            int64_t at = (int64_t)((seconds + file_start_seconds(d->format)) * AV_TIME_BASE);
            if (mode != RUBRAVIEW_SEEK_KEY_FORWARD || g_ff.av_seek_frame(d->format, -1, at, 0) < 0)
                g_ff.av_seek_frame(d->format, -1, at, AVSEEK_FLAG_BACKWARD);
            if (d->video) {
                d->video->skip_frame = AVDISCARD_DEFAULT;
                g_ff.avcodec_flush_buffers(d->video);
            }
            if (d->audio) g_ff.avcodec_flush_buffers(d->audio);
            skip_video = skip_audio = seconds;
            d->skipped = 0;
            d->landing = mode != RUBRAVIEW_SEEK_EXACT;
            if (d->landing) {
                skip_video = -1.0;   /* the first picture is where it lands */
                skip_audio = 1e18;   /* no sound until then */
            }
            d->audio_base = seconds;
            d->audio_begun = false;
            ended = false;
            while (waiting > 0) {
                g_ff.av_packet_unref(pending[first]);
                first = (first + 1) % PENDING_PICTURES;
                --waiting;
            }
            read_out = false;
        }
        if (ended) { rubraview_pal_time_wait_room(m->room, 100, 5); continue; }   /* RV-274: a seek wakes it */

        /* D-118: pictures read but not yet decoded. A transport stream
           holds a third of a second of pictures, then the sound for them;
           decoding each picture as it was read, the four slots filled and
           the thread waited on them while the sound it had not reached ran
           out (and with the sound, the clock the pictures waited for). */
        if (waiting > 0) {
            bool room = rubraview_spsc_count(m->ringp) < SLOT_COUNT;
            if (room || waiting == PENDING_PICTURES || read_out) {
                decode_packet(m, d, pending[first], &skip_video, &skip_audio, generation);
                g_ff.av_packet_unref(pending[first]);
                first = (first + 1) % PENDING_PICTURES;
                --waiting;
                continue;
            }
            if (!sound_runs_low(m, d)) { rubraview_pal_time_wait_room(m->room, 50, 2); continue; }   /* RV-274 */
        }
        if (read_out) {
            atomic_store_explicit(&m->end_generation, generation, memory_order_release);
            ended = true;
            continue;
        }

        if (g_ff.av_read_frame(d->format, d->packet) < 0) {
            read_out = true;
            continue;
        }
        if (d->packet->stream_index == m->video_stream && d->video && pending_ready) {
            /* Kept as it is, in the order it came: the two change places. */
            size_t last = (first + waiting) % PENDING_PICTURES;
            AVPacket *free_one = pending[last];
            pending[last] = d->packet;
            d->packet = free_one;
            ++waiting;
            continue;
        }
        decode_packet(m, d, d->packet, &skip_video, &skip_audio, generation);
        g_ff.av_packet_unref(d->packet);
    }
    for (size_t i = 0; i < PENDING_PICTURES; ++i) if (pending[i]) g_ff.av_packet_free(&pending[i]);
}

static void ff_let_go(ff_media_t *m);

static DWORD WINAPI decode_thread(LPVOID arg) {
    ff_media_t *m = (ff_media_t*)arg;
    ff_decode_t d = {0};
    d.packet = g_ff.av_packet_alloc();
    d.frame = g_ff.av_frame_alloc();
    bool opened = d.packet && d.frame && open_input(m, &d);
    SetEvent(m->opened);
    if (opened) decode_loop(m, &d);
    free_decode(&d);       /* the decoder's hold on the card first ... */
    ff_hw_release(m);      /* ... then the processor's views and the device (RV-149) */
    rubraview_pal_hdr_pass_free(m->hdr_pass);   /* RV-150 */
    m->hdr_pass = NULL;
    rubraview_pal_hdr_pass_free(m->sdr_pass);   /* D-334 follow-up */
    m->sdr_pass = NULL;
    ff_let_go(m);
    return 0;
}

/* ---- the caller's thread ---- */

static void subread_drop(ff_media_t *m);

/* RV-411 (RFC-0017 F-8): the last of the two that hold the film frees it, as Media Foundation's (mf_let_go). */
static void ff_let_go(ff_media_t *m) {
    if (atomic_fetch_sub_explicit(&m->refs, 1, memory_order_acq_rel) != 1) return;
    if (m->opened) CloseHandle(m->opened);
    if (!rubraview_pal_audio_close(m->audio) || m->sound_stuck) return;
    rubraview_free(m->pcm_storage);
    if (m->room && m->room_owned) CloseHandle(m->room);   /* a child's stays with the child, for its next film */
    for (int i = 0; i < SLOT_COUNT; ++i) {
        if (!m->pixels_shared) rubraview_free(m->slots[i].pixels);
        if (m->slots[i].mutex) IDXGIKeyedMutex_Release(m->slots[i].mutex);
        if (m->slots[i].texture) ID3D11Texture2D_Release(m->slots[i].texture);
    }
    if (m->gpu.device) IUnknown_Release((IUnknown*)m->gpu.device);
    if (m->gpu.shader_device) IUnknown_Release((IUnknown*)m->gpu.shader_device);
    rubraview_free(m);
}

static void ff_leave(ff_media_t *m, DWORD wait_ms) {
    subread_drop(m);
    atomic_store_explicit(&m->quit, true, memory_order_release);
    rubraview_pal_time_room_made(m->room);
    if (m->thread) {
        if (WaitForSingleObject(m->thread, wait_ms) != WAIT_OBJECT_0) rubraview_pal_media_log("ff: closed while its thread is still held");
        CloseHandle(m->thread);
    }
    ff_let_go(m);
}

static void ff_close(void *handle) {
    if (handle) ff_leave((ff_media_t*)handle, 10000);
}

static void *ff_open_with(proven_u8str_view_t path, rubraview_media_failure_t *out_failure, rubraview_media_info_t *out_info,
                          const rubraview_media_gpu_t *gpu, const rubraview_ffmpeg_hosting_t *hosting) {
    *out_failure = RUBRAVIEW_MEDIA_FAIL_FILE;
    g_ff_open_why[0] = '\0';
    if (!ff_load()) {
        rubraview_fmt(g_ff_open_why, sizeof(g_ff_open_why), "FFmpeg DLLs not loaded");
        return NULL;
    }
    if (path.size == 0 || path.size >= FF_PATH - 16) {   /* 16: the literal form's head */
        rubraview_fmt(g_ff_open_why, sizeof(g_ff_open_why), "path empty or too long");
        return NULL;
    }

    ff_media_t *m = (ff_media_t*)rubraview_alloc_zero(1, sizeof(*m));
    if (m) {
        InitializeSRWLock(&m->audio_lock);
        InitializeSRWLock(&m->icy_lock);   /* RV-158 */
        atomic_store_explicit(&m->audio_gain_millionths, 1000000, memory_order_release);
    }
    if (!m) return NULL;
    /* RV-149: the card the renderer offers; held while the film is open */
    if (gpu) m->gpu = *gpu;
    if (m->gpu.device) IUnknown_AddRef((IUnknown*)m->gpu.device);
    if (m->gpu.shader_device) IUnknown_AddRef((IUnknown*)m->gpu.shader_device);   /* RV-150, the same way */
    /* FFmpeg takes UTF-8 paths on Windows; a long one, or a name Windows would change, in its literal form (F-14) */
    if (rubraview_stream_is_address(path) || !rubraview_path_win_wants_literal(path) || rubraview_path_win_literal(path, m->path, sizeof m->path) == 0) {
        proven_sys_mem_copy(m->path, path.ptr, path.size);
        m->path[path.size] = '\0';
    }
    m->station = rubraview_stream_is_address(path);
    m->video_stream = -1;
    m->audio_stream = -1;
    m->failure = RUBRAVIEW_MEDIA_FAIL_FILE;
    atomic_init(&m->quit, false);
    atomic_init(&m->paused, gpu && gpu->start_paused);   /* RV-402 */
    atomic_init(&m->seek_target_100ns, 0);
    atomic_init(&m->seek_generation, 0);
    atomic_init(&m->seek_mode, RUBRAVIEW_SEEK_EXACT);
    atomic_init(&m->end_generation, NO_GENERATION);
    atomic_init(&m->pending_audio_stream, -1);
    if (hosting) {   /* RV-176: a child's: the ring and the pictures where the viewer reads them */
        m->host = *hosting;
        m->hosted = true;
    }
    m->ringp = hosting && hosting->ring ? hosting->ring : &m->ring;
    rubraview_spsc_init(m->ringp, SLOT_COUNT);
    /* RV-274: a child's event is the one the viewer sets as it takes a picture; in the viewer, its own */
    m->room = hosting && hosting->room ? (HANDLE)hosting->room : CreateEventW(NULL, FALSE, FALSE, NULL);
    m->room_owned = !(hosting && hosting->room);
    m->pcm.room = m->room;

    m->opened = CreateEventW(NULL, TRUE, FALSE, NULL);
    atomic_init(&m->refs, 2);
    m->thread = m->opened ? CreateThread(NULL, 0, decode_thread, m, 0, NULL) : NULL;
    if (!m->thread) atomic_store_explicit(&m->refs, 1, memory_order_release);
    if (!m->thread || WaitForSingleObject(m->opened, OPEN_TIMEOUT_MS) != WAIT_OBJECT_0) {
        rubraview_fmt(g_ff_open_why, sizeof(g_ff_open_why), "{}", PROVEN_ARG(m->thread ? "FFmpeg open timed out (15 s)" : "FFmpeg decode thread could not be started"));
        ff_leave(m, 0);   /* 15 s were waited already */
        return NULL;
    }
    *out_failure = m->failure;
    if (!m->ok) {
        rubraview_fmt(g_ff_open_why, sizeof(g_ff_open_why), "{}", PROVEN_ARG(m->open_why[0] ? m->open_why : "FFmpeg failed"));
        ff_close(m);
        return NULL;
    }
    *out_info = m->info;
    rubraview_pal_audio_set_playing(m->audio, !m->gpu.start_paused);
    return m;
}

static void *ff_open(proven_u8str_view_t path, rubraview_media_failure_t *out_failure, rubraview_media_info_t *out_info,
                     const rubraview_media_gpu_t *gpu) {
    return ff_open_with(path, out_failure, out_info, gpu, NULL);
}

static bool ff_stream_title(void *handle, char *out, size_t cap) {
    ff_media_t *m = (ff_media_t*)handle;
    if (!m || !m->station || !out || cap == 0) return false;
    AcquireSRWLockShared(&m->icy_lock);
    rubraview_fmt(out, cap, "{}", PROVEN_ARG(m->icy_title));
    ReleaseSRWLockShared(&m->icy_lock);
    return out[0] != '\0';
}

static bool ff_hdr_peak(void *handle, double *out_nits) {
    ff_media_t *m = (ff_media_t*)handle;
    if (!m || !m->info.hdr_tone_mapped) return false;
    *out_nits = atomic_load_explicit(&m->tone_peak, memory_order_acquire);
    return true;
}

static bool ff_peek_frame(void *handle, rubraview_video_frame_t *out_frame) {
    ff_media_t *m = (ff_media_t*)handle;
    if (!m || !out_frame) return false;
    for (;;) {
        size_t slot;
        if (!rubraview_spsc_peek_read(m->ringp, &slot)) return false;
        const ff_slot_t *s = &m->slots[slot];
        if (s->generation != m->consumer_generation) {
            rubraview_spsc_release_read(m->ringp);   /* decoded before the latest seek */
            rubraview_pal_time_room_made(m->room);
            continue;
        }
        *out_frame = (rubraview_video_frame_t){
            .pixels = s->on_gpu ? NULL : s->pixels, .width = m->width, .height = m->height,
            .stride = m->width * 4, .pts = s->pts, .duration = s->duration, .preview = s->preview,
            .gpu_texture = s->on_gpu ? (const void*)s->texture : NULL,   /* RV-149 */
            .gpu_subresource = 0,
        };
        return true;
    }
}

static void ff_pop_frame(void *handle) {
    ff_media_t *m = (ff_media_t*)handle;
    size_t slot;
    if (m && rubraview_spsc_peek_read(m->ringp, &slot)) rubraview_spsc_release_read(m->ringp);
    if (m) rubraview_pal_time_room_made(m->room);   /* RV-274 */
}

static size_t ff_frames_ready(void *handle) {
    ff_media_t *m = (ff_media_t*)handle;
    return m ? rubraview_spsc_count(m->ringp) : 0;
}

static void ff_seek(void *handle, double seconds, rubraview_seek_mode_t mode) {
    ff_media_t *m = (ff_media_t*)handle;
    if (!m || m->station) return;   /* RV-157: a live station has nowhere to wind to */
    if (!(seconds > 0.0)) seconds = 0.0;
    atomic_store_explicit(&m->seek_target_100ns, (int64_t)llround(seconds * 1e7), memory_order_relaxed);
    atomic_store_explicit(&m->seek_mode, (int32_t)mode, memory_order_relaxed);
    m->consumer_generation = atomic_fetch_add_explicit(&m->seek_generation, 1, memory_order_release) + 1;
    rubraview_pal_time_room_made(m->room);
}

static void ff_read_limit(void *handle, uint64_t bytes) {
    ff_media_t *m = (ff_media_t*)handle;
    if (m && bytes) atomic_store_explicit(&m->read_limit, bytes, memory_order_release);   /* the decode thread applies it */
    if (m) rubraview_pal_time_room_made(m->room);
}

static bool ff_finished(void *handle) {
    ff_media_t *m = (ff_media_t*)handle;
    if (!m) return true;
    rubraview_video_frame_t frame;
    if (ff_peek_frame(m, &frame)) return false;
    if (atomic_load_explicit(&m->end_generation, memory_order_acquire) != m->consumer_generation) return false;
    AcquireSRWLockShared(&m->audio_lock);
    bool drained = rubraview_pal_audio_drained(m->audio);
    ReleaseSRWLockShared(&m->audio_lock);
    return drained;
}

static bool ff_sound_over(void *handle) {
    ff_media_t *m = (ff_media_t*)handle;
    if (!m || !m->audio) return false;
    /* Not the file's end: the decoder may be held up by pictures not yet
       due, and those come due only when the clock moves on. */
    AcquireSRWLockShared(&m->audio_lock);
    bool drained = rubraview_pal_audio_drained(m->audio);
    ReleaseSRWLockShared(&m->audio_lock);
    return drained;
}

static void ff_set_paused(void *handle, bool paused) {
    ff_media_t *m = (ff_media_t*)handle;
    if (!m) return;
    AcquireSRWLockShared(&m->audio_lock);
    atomic_store_explicit(&m->paused, paused, memory_order_release);
    rubraview_pal_audio_set_playing(m->audio, !paused);
    ReleaseSRWLockShared(&m->audio_lock);
    rubraview_pal_time_room_made(m->room);
}

static bool ff_audio_format(void *handle, uint32_t *out_rate, uint32_t *out_channels) {
    ff_media_t *m = (ff_media_t*)handle;
    if (!m) return false;
    *out_rate = atomic_load_explicit(&m->played_rate, memory_order_acquire);
    *out_channels = atomic_load_explicit(&m->played_channels, memory_order_acquire);
    return *out_rate > 0 && *out_channels > 0;
}

static bool ff_audio_position(void *handle, double *out_position, double *out_wall) {
    ff_media_t *m = (ff_media_t*)handle;
    if (!m) return false;
    AcquireSRWLockShared(&m->audio_lock);
    bool known = m->audio && rubraview_pal_audio_position(m->audio, out_position, out_wall);
    ReleaseSRWLockShared(&m->audio_lock);
    return known;
}

/* §3.16.1 / D-12: read one text subtitle stream out of the file and
   write it as SubRip, which the core parser already knows. No subtitle
   *decoder* is involved: in every text format the packet's payload is
   the line itself (Matroska's S_TEXT/UTF8 verbatim, ASS as its comma
   fields, MP4 text behind a two-byte length).

   The file is opened a second time on purpose. The decode thread owns
   the first context and is reading from it; a second reader walking the
   same one would move its position under it. */
#define SUBTITLE_BLOB_MAX (4u * 1024u * 1024u)
#define SUBTITLE_MAX_CUE_SECONDS 10.0

static size_t ff_timecode(char *out, size_t capacity, double seconds) {
    if (seconds < 0.0) seconds = 0.0;
    int total_ms = (int)(seconds * 1000.0 + 0.5);
    int ms = total_ms % 1000, total_s = total_ms / 1000;
    int sec = total_s % 60, total_m = total_s / 60;
    int min = total_m % 60, hour = total_m / 60;
    int written = rubraview_fmt_cut(out, capacity, "{:02}:{:02}:{:02},{:03}", PROVEN_ARG((int)hour), PROVEN_ARG((int)min), PROVEN_ARG((int)sec), PROVEN_ARG((int)ms));
    return written > 0 ? (size_t)written : 0;
}

/* The text inside one packet, whatever wrapping its format uses. */
static void ff_subtitle_payload(enum AVCodecID id, proven_mem_view_t data_view,
                                const uint8_t **out_text, int *out_len) {
    const uint8_t *data = (const uint8_t *)data_view.ptr;
    int size = (int)data_view.size;
    *out_text = data;
    *out_len = size;
    if (size <= 0) { *out_len = 0; return; }

    if (id == AV_CODEC_ID_MOV_TEXT) {
        /* Two bytes of length, then the text. */
        if (size < 2) { *out_len = 0; return; }
        int inner = (data[0] << 8) | data[1];
        if (inner > size - 2) inner = size - 2;
        *out_text = data + 2;
        *out_len = inner;
        return;
    }
    if (id == AV_CODEC_ID_ASS || id == AV_CODEC_ID_SSA) {
        /* ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text
           — eight commas, then the line. */
        int commas = 0, i = 0;
        for (; i < size && commas < 8; ++i) {
            if (data[i] == ',') commas++;
        }
        if (commas == 8) {
            *out_text = data + i;
            *out_len = size - i;
        }
    }
}

/* RV-404: one stream's text read by a thread of its own. Two hold it, the player and the thread; the last to let go
   frees it, so a thread held up by a share that does not answer is not waited for. */
typedef struct ff_subread {
    atomic_int  refs;
    atomic_bool stop, done;
    int32_t stream;
    char    path[FF_PATH];
    char   *text;
    size_t  len;
} ff_subread_t;

static void subread_release(ff_subread_t *r) {
    if (!r || atomic_fetch_sub(&r->refs, 1) != 1) return;
    rubraview_free(r->text);
    rubraview_free(r);
}

static int subread_interrupt(void *opaque) { return atomic_load_explicit(&((ff_subread_t *)opaque)->stop, memory_order_acquire) ? 1 : 0; }

static void subread_walk(ff_subread_t *r) {
    AVFormatContext *format = g_ff.avformat_alloc_context ? g_ff.avformat_alloc_context() : NULL;
    if (format) {
        format->interrupt_callback.callback = subread_interrupt;
        format->interrupt_callback.opaque = r;
    }
    if (g_ff.avformat_open_input(&format, r->path, NULL, NULL) < 0 || !format) return;
    if (g_ff.avformat_find_stream_info(format, NULL) < 0 || (unsigned)r->stream >= format->nb_streams ||
        format->streams[r->stream]->codecpar->codec_type != AVMEDIA_TYPE_SUBTITLE ||
        !ff_subtitle_is_text(format->streams[r->stream]->codecpar->codec_id)) {
        g_ff.avformat_close_input(&format);
        return;
    }
    const AVStream *stream = format->streams[r->stream];
    /* the others' data is not wanted: an MP4 passes over it without reading it */
    for (unsigned i = 0; i < format->nb_streams; ++i) if ((int32_t)i != r->stream) format->streams[i]->discard = AVDISCARD_ALL;

    char *blob = (char *)rubraview_alloc(SUBTITLE_BLOB_MAX);
    if (!blob) { g_ff.avformat_close_input(&format); return; }
    size_t used = 0;
    int32_t number = 0;

    AVPacket *packet = g_ff.av_packet_alloc();
    ULONGLONG since = GetTickCount64();
    while (packet && !atomic_load_explicit(&r->stop, memory_order_acquire) && g_ff.av_read_frame(format, packet) >= 0) {
        ULONGLONG took = GetTickCount64() - since;
        if (took >= 50) {   /* half the time: what plays reads from the same disk or share */
            Sleep(took > 500 ? 500 : (DWORD)took);
            since = GetTickCount64();
        }
        if (packet->stream_index != r->stream || packet->size <= 0 ||
            packet->pts == AV_NOPTS_VALUE) {
            g_ff.av_packet_unref(packet);
            continue;
        }
        double start = stream_time(format, r->stream, packet->pts);
        double length = packet->duration > 0
            ? (double)packet->duration * av_q2d(stream->time_base) : SUBTITLE_MAX_CUE_SECONDS;
        const uint8_t *text = NULL;
        int text_len = 0;
        ff_subtitle_payload(stream->codecpar->codec_id, rubraview_mem_view(packet->data, packet->size), &text, &text_len);

        char from[32], to[32];
        size_t from_len = ff_timecode(from, sizeof(from), start);
        size_t to_len = ff_timecode(to, sizeof(to), start + length);
        /* number, times, the line, a blank line — and the line itself
           must hold no blank line of its own or the parser would read
           one cue as two. */
        if (text_len > 0 && used + (size_t)text_len + 64 < SUBTITLE_BLOB_MAX) {
            used += (size_t)rubraview_fmt_cut(blob + used, SUBTITLE_BLOB_MAX - used, "{}\n{} --> {}\n",
                                     PROVEN_ARG((int)(++number)), PROVEN_ARG(rubraview_bytes_view(from, (int)from_len)), PROVEN_ARG(rubraview_bytes_view(to, (int)to_len)));
            for (int i = 0; i < text_len; ++i) {
                char c = (char)text[i];
                if (c == '\r') continue;
                if (c == '\n' && used > 0 && blob[used - 1] == '\n') continue;
                blob[used++] = c;
            }
            if (used > 0 && blob[used - 1] != '\n') blob[used++] = '\n';
            blob[used++] = '\n';
        }
        g_ff.av_packet_unref(packet);
    }
    if (packet) g_ff.av_packet_free(&packet);
    g_ff.avformat_close_input(&format);
    if (used == 0) { rubraview_free(blob); return; }
    blob[used] = '\0';   /* §7.2.3: allocated with room for it */
    r->text = blob;
    r->len = used;
}

static DWORD WINAPI subread_main(LPVOID arg) {
    ff_subread_t *r = (ff_subread_t *)arg;
    subread_walk(r);
    atomic_store_explicit(&r->done, true, memory_order_release);
    subread_release(r);
    return 0;
}

static void subread_drop(ff_media_t *m) {
    ff_subread_t *r = m->subread;
    m->subread = NULL;
    if (!r) return;
    atomic_store_explicit(&r->stop, true, memory_order_release);
    subread_release(r);
}

static rubraview_subtitle_reading_t ff_subtitle_read(void *handle, int32_t stream_index, char **out_text, size_t *out_len) {
    ff_media_t *m = (ff_media_t *)handle;
    if (!m) return RUBRAVIEW_SUBTITLE_READ_NONE;
    ff_subread_t *r = m->subread;
    if (r && r->stream == stream_index) {
        if (!atomic_load_explicit(&r->done, memory_order_acquire)) return RUBRAVIEW_SUBTITLE_READ_WAIT;
        *out_text = r->text;
        *out_len = r->len;
        r->text = NULL;
        subread_drop(m);
        return *out_text ? RUBRAVIEW_SUBTITLE_READ_READY : RUBRAVIEW_SUBTITLE_READ_NONE;
    }
    subread_drop(m);
    if (stream_index < 0 || !g_ff.ok || m->station) return RUBRAVIEW_SUBTITLE_READ_NONE;   /* RV-157: not a second connection */
    r = (ff_subread_t *)rubraview_alloc_zero(1, sizeof *r);
    if (!r) return RUBRAVIEW_SUBTITLE_READ_NONE;
    atomic_init(&r->refs, 2);
    r->stream = stream_index;
    proven_sys_mem_copy(r->path, m->path, sizeof r->path);
    /* no lower priority: under a film decoded on two cores it never had its turn (VM, 2026-12-25); it rests instead */
    HANDLE thread = CreateThread(NULL, 0, subread_main, r, 0, NULL);
    if (!thread) { rubraview_free(r); return RUBRAVIEW_SUBTITLE_READ_NONE; }
    CloseHandle(thread);
    m->subread = r;
    return RUBRAVIEW_SUBTITLE_READ_WAIT;
}

static bool ff_select_audio_track(void *handle, int32_t stream_index) {
    ff_media_t *m = (ff_media_t*)handle;
    if (!m || stream_index < 0) return false;
    AcquireSRWLockShared(&m->audio_lock);
    bool silent = !m->audio || m->audio_stream < 0;
    ReleaseSRWLockShared(&m->audio_lock);
    if (silent) return false;   /* nothing is being played */
    if (stream_index == m->audio_stream) return true;
    bool known = false;
    for (size_t i = 0; i < m->tracks.count; ++i) {
        if (m->tracks.tracks[i].kind == RUBRAVIEW_TRACK_AUDIO &&
            m->tracks.tracks[i].stream_index == stream_index) known = true;
    }
    if (!known) return false;
    atomic_store_explicit(&m->pending_audio_stream, stream_index, memory_order_release);
    rubraview_pal_time_room_made(m->room);
    return true;
}

static const rubraview_details_t *ff_details(void *handle) {
    ff_media_t *m = (ff_media_t*)handle;
    return m ? &m->details : NULL;
}

static bool ff_tracks(void *handle, rubraview_track_set_t *out_set) {
    ff_media_t *m = (ff_media_t*)handle;
    if (!m || !out_set) return false;
    /* Written on the decode thread before `opened` was signalled. */
    *out_set = m->tracks;
    return m->tracks.count > 0;
}


/* RV-075: this player's own level, so two tracks can cross over. */
static void ff_set_gain(void *handle, double gain) {
    ff_media_t *m = (ff_media_t*)handle;
    if (!m) return;
    AcquireSRWLockShared(&m->audio_lock);
    atomic_store_explicit(&m->audio_gain_millionths, (int32_t)(gain * 1e6), memory_order_release);
    rubraview_pal_audio_set_gain(m->audio, gain);
    ReleaseSRWLockShared(&m->audio_lock);
}

/* ---- RV-176 (D-208): in a child, for a viewer in another process ---- */

bool rubraview_ffmpeg_local_available(void) { return ff_load(); }

int rubraview_pal_ffmpeg_place(void) {
    return rubraview_pal_ffmpeg_remote() ? rubraview_mhost_remote_place() : rubraview_ffmpeg_local_place();
}

rubraview_ffmpeg_refusal_t rubraview_pal_ffmpeg_refused(void) {
    return rubraview_pal_ffmpeg_remote() ? rubraview_mhost_remote_refused() : rubraview_ffmpeg_local_refused();
}

/* RV-341 (R384): the release whose DLLs these headers name. FFmpeg 9.x is avcodec 63; a change of headers changes both. */
_Static_assert(LIBAVCODEC_VERSION_MAJOR == 63, "the FFmpeg release fetched (rubraview_pal_ffmpeg_release_major) follows the headers");
int32_t rubraview_pal_ffmpeg_release_major(void) { return 9; }

int rubraview_pal_ffmpeg_probe_main(const wchar_t *dir) {
    char utf8[MAX_PATH * 3];
    if (!dir || WideCharToMultiByte(CP_UTF8, 0, dir, -1, utf8, (int)sizeof utf8, NULL, NULL) <= 0) return 2;
    rubraview_pal_ffmpeg_set_folders(PROVEN_LIT(""), proven_u8str_view_from_cstr(utf8));
    int state = rubraview_ffmpeg_local_jxl_state();   /* loads it, here, as the viewer would */
    if (state == 0) return 1;
    if (rubraview_ffmpeg_local_place() != 3) return 3;   /* another FFmpeg (beside the program) was taken first */
    /* RV-342 (R385, owner 2026-11-29: "lgpl만 지원"): what Rubraview installs is an LGPL build; a GPL or nonfree one
       says so in its configuration's licence ("GPL version 2 or later", "nonfree and unredistributable"). */
    const char *licence = g_ff.avcodec_license ? g_ff.avcodec_license() : NULL;
    return licence && licence[0] == 'L' && licence[1] == 'G' && licence[2] == 'P' && licence[3] == 'L' ? 0 : 4;
}

int rubraview_pal_ffmpeg_jxl_state(void) {
    return rubraview_pal_ffmpeg_remote() ? rubraview_mhost_remote_jxl_state() : rubraview_ffmpeg_local_jxl_state();
}

uint32_t rubraview_pal_ffmpeg_image_encoders(proven_mem_mut_t names_view) {
    char *names = (char *)names_view.ptr;
    size_t size = (size_t)names_view.size;
    return rubraview_pal_ffmpeg_remote() ? rubraview_mhost_remote_image_encoders(rubraview_mem_mut(names, size)) : rubraview_ffmpeg_local_image_encoders(rubraview_mem_mut(names, size));
}

void *rubraview_ffmpeg_host_open(proven_u8str_view_t path, const rubraview_media_gpu_t *gpu,
                                 const rubraview_ffmpeg_hosting_t *hosting, rubraview_media_failure_t *out_failure,
                                 rubraview_media_info_t *out_info) {
    return ff_open_with(path, out_failure, out_info, gpu, hosting);
}

void rubraview_ffmpeg_host_apply(void *handle, rubraview_mhost_wanted_t *wanted, rubraview_ffmpeg_applied_t *applied) {
    ff_media_t *m = (ff_media_t*)handle;
    if (!m || !wanted || !applied) return;
    int32_t paused = atomic_load_explicit(&wanted->paused, memory_order_acquire) != 0;
    if (paused != applied->paused) { ff_set_paused(m, paused); applied->paused = paused; }
    uint64_t limit = atomic_exchange_explicit(&wanted->read_limit, 0, memory_order_acq_rel);   /* RV-261 */
    if (limit) ff_read_limit(m, limit);
    int32_t gain = atomic_load_explicit(&wanted->gain_millionths, memory_order_acquire);
    if (gain != applied->gain_millionths && gain >= 0 && gain <= 4000000) { ff_set_gain(m, gain / 1e6); applied->gain_millionths = gain; }
    uint32_t audio = atomic_load_explicit(&wanted->audio_serial, memory_order_acquire);
    if (audio != applied->audio_serial) {
        applied->audio_serial = audio;
        (void)ff_select_audio_track(m, atomic_load_explicit(&wanted->audio_stream, memory_order_acquire));
    }
    uint64_t generation = atomic_load_explicit(&wanted->seek_generation, memory_order_acquire);
    if (generation != applied->seek_generation && !m->station) {
        int64_t target = atomic_load_explicit(&wanted->seek_100ns, memory_order_acquire);
        int32_t mode = atomic_load_explicit(&wanted->seek_mode, memory_order_acquire);
        atomic_store_explicit(&m->seek_target_100ns, target > 0 ? target : 0, memory_order_relaxed);
        atomic_store_explicit(&m->seek_mode, mode >= RUBRAVIEW_SEEK_EXACT && mode <= RUBRAVIEW_SEEK_KEY_FORWARD ? mode : RUBRAVIEW_SEEK_EXACT, memory_order_relaxed);
        atomic_store_explicit(&m->seek_generation, generation, memory_order_release);   /* the viewer's own number */
        applied->seek_generation = generation;
    }
}

void rubraview_ffmpeg_host_observe(void *handle, rubraview_mhost_seen_t *out) {
    ff_media_t *m = (ff_media_t*)handle;
    if (!m || !out) return;
    *out = (rubraview_mhost_seen_t){ 0 };
    double position = 0.0, wall = 0.0;
    out->position_known = ff_audio_position(m, &position, &wall);
    out->position = position;
    out->wall = wall;
    out->end_generation = atomic_load_explicit(&m->end_generation, memory_order_acquire);
    AcquireSRWLockShared(&m->audio_lock);
    out->drained = rubraview_pal_audio_drained(m->audio);
    ReleaseSRWLockShared(&m->audio_lock);
    (void)ff_audio_format(m, &out->played_rate, &out->played_channels);
    double peak = 0.0;
    if (ff_hdr_peak(m, &peak)) out->tone_peak = peak;
    if (ff_stream_title(m, out->icy_title, sizeof out->icy_title)) out->icy_serial = 1;
}

uint64_t rubraview_ffmpeg_host_pictures(void *handle) {
    ff_media_t *m = (ff_media_t*)handle;
    return m ? atomic_load_explicit(&m->pictures, memory_order_relaxed) : 0;
}

static const rubraview_media_backend_api_t FFMPEG_API = {
    .available = ff_available,
    .open = ff_open,
    .close = ff_close,
    .peek_frame = ff_peek_frame,
    .pop_frame = ff_pop_frame,
    .frames_ready = ff_frames_ready,
    .seek = ff_seek,
    .read_limit = ff_read_limit,
    .finished = ff_finished,
    .sound_over = ff_sound_over,
    .set_paused = ff_set_paused,
    .audio_position = ff_audio_position,
    .audio_format = ff_audio_format,
    .hdr_peak = ff_hdr_peak,
    .stream_title = ff_stream_title,   /* RV-158 */
    .tracks = ff_tracks,
    .details = ff_details,
    .select_audio_track = ff_select_audio_track,
    .set_gain = ff_set_gain,
    .subtitle_read = ff_subtitle_read,
};

const rubraview_media_backend_api_t *rubraview_media_backend_ffmpeg(void) {
    return &FFMPEG_API;
}

#endif /* _WIN32 */
