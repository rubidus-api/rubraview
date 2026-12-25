#ifdef _WIN32
#define COBJMACROS
#include "rubraview/pal/pal_time.h"
#include "rubraview/core.h"
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <d3d11.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "rubraview/pal/pal_media.h"
#include "rubraview/pal/pal_audio.h"
#include "rubraview/pal/pal_media_backend.h"
#include "rubraview/lang.h"
#include "rubraview/mediaclock.h"
#include "rubraview/media_head.h"   /* RV-319: rubraview_media_mf_content_type */
#include "rubraview/adpcm.h"        /* RV-319 (R366) */
#include "rubraview/pal/pal_filmcache.h"
#include "rubraview/pal/pal_fs.h"
#include <stdio.h>

#define MF_PATH 4096   /* a film's path in UTF-16, NUL and all (RFC-0017 F-14) */

/*
 * Media Foundation backend for the media PAL (D-8). Video comes out of the
 * reader's own video processor as 32-bit RGB; sound comes out as 32-bit
 * float and goes to the WASAPI output (pal_audio) through a PCM ring
 * (slice 2). On a machine with no audio device the sound stream is not
 * decoded at all and the caller plays on the wall clock.
 *
 * The decode thread owns everything Media Foundation hands out. It
 * starts COM and Media Foundation for itself, opens the reader itself,
 * and talks to the caller's thread only through the ring, the slot
 * array and a few atomics — never through the imaging, drawing or arena
 * code, which is the mistake the 0.0.2 pre-cache made.
 *
 * FFmpeg is the second backend (D-8, slice 3). Until it lands, it
 * reports itself unavailable, and rubraview_media_backend_order never
 * offers it.
 */

#define SLOT_COUNT 4
#define MAX_DIMENSION 16384
#define OPEN_TIMEOUT_MS 15000
#define NO_GENERATION UINT64_MAX
/* A reader that answers every number with another error than "no such stream" is not asked for ever. */
#define STREAMS_MAX 256u
#define NO_STREAM ((DWORD)-1)
#define PCM_RING_SECONDS 2          /* more than the audio/video interleave of any sane file */
#define AUDIO_ROOM_SAMPLES 16384    /* room wanted before reading the next sample */

typedef struct media_slot {
    uint8_t *pixels;       /* width * height * 4, top row first */
    ID3D11Texture2D *texture;   /* RV-062: the picture kept on the card; made on first use,
                                   shared with the renderer's device under a keyed mutex */
    IDXGIKeyedMutex *mutex;
    bool on_gpu;                /* this frame is in `texture`, not in `pixels` */
    double pts, duration;
    uint64_t generation;   /* which seek this frame belongs to */
    bool preview;          /* RV-261: the keyframe a seek landed on, before the exact frame */
} media_slot_t;

typedef struct mf_media {
    atomic_int refs;                        /* RV-411: the caller's and the decode thread's; the last frees it */
    bool sound_stuck;                       /* a sound thread that would not end still reads `pcm`: never freed */
    HANDLE thread;
    HANDLE opened;                          /* set by the thread once it has said yes or no */
    WCHAR path[MF_PATH];
    /* Written by the thread before `opened`. */
    bool ok;
    rubraview_media_failure_t failure;
    rubraview_media_info_t info;

    DWORD video_stream;                     /* NO_STREAM for a file with no picture */
    DWORD audio_stream;                     /* NO_STREAM when the sound is not played */
    uint32_t audio_rate, audio_channels;
    /* 1.25.1 (owner, 2026-10-20: AAC-LC 22050 Hz mono heard fast and high): the samples the decoder hands over in
       the first second, counted against their times; the header's own format, the likeliest true one */
    uint32_t header_rate, header_channels;
    double   heard_first_pts;
    uint64_t heard_frames;
    bool     heard_checked;
    _Atomic uint32_t heard_corrected;     /* the rate the device was moved to by the count; 0 when it agreed */
    rubraview_pcm_ring_t pcm;
    float *pcm_storage;
    rubraview_audio_out_t *audio;           /* NULL: no sound (no device, or no audio stream) */
    /* D-119: the decode thread closes the device and opens another when
       the sound's format changes or another track is chosen. It holds this
       exclusively for the whole exchange; the caller's thread holds it
       shared around every use of `audio`. The device's own thread takes
       neither, so nothing waits in a circle. */
    SRWLOCK audio_lock;
    _Atomic uint32_t measured_millihertz;            /* D-120: the pictures' rate from their own times; 0 until known */
    _Atomic uint32_t played_rate, played_channels;   /* D-120: what `audio` plays at now, for the caller */
    int32_t width, height;
    LONG default_stride;                    /* the negotiated type's stride; negative = bottom-up */

    rubraview_spsc_t ring;
    media_slot_t slots[SLOT_COUNT];

    _Atomic bool quit;
    HANDLE room;   /* RV-274: set when room is made (a picture taken, sound read), a seek, a pause, quit */
    _Atomic bool audio_playing;             /* what the caller last asked of the device, for one opened later */
    _Atomic int32_t audio_gain_millionths;  /* RV-075, likewise */
    _Atomic int32_t pending_audio_stream;   /* §3.16.2: -1 when nothing was asked */
    _Atomic int64_t seek_target_100ns;      /* written before seek_generation is bumped */
    _Atomic int32_t seek_mode;              /* RV-261: rubraview_seek_mode_t, written with the target */
    rubraview_filmcache_stream_t *film;     /* RV-261: the stream the reader reads (its IStream holds it); NULL none */
    _Atomic uint64_t read_limit;            /* RV-261: asked of the film's memory; 0 nothing asked */
    _Atomic uint64_t seek_generation;
    _Atomic uint64_t end_generation;        /* the generation whose decode reached the end */

    uint64_t consumer_generation;           /* caller's thread only */

    /* RV-062: decoding on the graphics card. */
    rubraview_media_gpu_t gpu;              /* what the caller offered */
    IMFDXGIDeviceManager *manager;          /* NULL unless the device was handed over */
    bool gpu_active;                        /* the reader decodes on the card */
    int32_t hdr_transfer;                   /* RV-150: the played picture's PQ (1) or HLG (2), from its type */

    /* §3.16.2: what the container holds, worked out once while opening.
       The strings live here so the set can be copied out by value. */
    rubraview_track_set_t tracks;
    char track_text[RUBRAVIEW_MAX_TRACKS][3][64];   /* language, title, codec */
    rubraview_details_t details;            /* written before `opened`, read-only afterwards */
    char open_why[256];                     /* technical reason open failed, for logs and --probe-media */
} mf_media_t;

static _Thread_local char g_mf_open_why[256];

const char *rubraview_mf_last_error(void) { return g_mf_open_why; }

/*
 * Media Foundation is loaded at run time, not linked. A Windows "N"
 * edition ships without it until the Media Feature Pack is installed;
 * importing MFPlat.dll directly would stop rubraview from starting there
 * at all — the image viewer included. Only System32 is searched, so a
 * look-alike DLL placed beside the executable is never picked up.
 */
typedef HRESULT (WINAPI *mf_startup_fn)(ULONG, DWORD);
typedef HRESULT (WINAPI *mf_shutdown_fn)(void);
typedef HRESULT (WINAPI *mf_create_attributes_fn)(IMFAttributes**, UINT32);
typedef HRESULT (WINAPI *mf_create_media_type_fn)(IMFMediaType**);
typedef HRESULT (WINAPI *mf_create_reader_fn)(LPCWSTR, IMFAttributes*, IMFSourceReader**);
typedef HRESULT (WINAPI *mf_create_file_fn)(int, int, int, LPCWSTR, IMFByteStream**);
typedef HRESULT (WINAPI *mf_create_reader_stream_fn)(IMFByteStream*, IMFAttributes*, IMFSourceReader**);
typedef HRESULT (WINAPI *mf_create_dxgi_manager_fn)(UINT*, IMFDXGIDeviceManager**);
typedef HRESULT (WINAPI *mf_stream_on_istream_fn)(IStream*, IMFByteStream**);   /* RV-216 */

/* RV-062. Spelled out here: the import libraries do not carry all of them. */
static const GUID RV_IID_IMFDXGIBuffer = { 0xe7174cfa, 0x1c9e, 0x48b1, { 0x88, 0x66, 0x62, 0x62, 0x26, 0xbf, 0xc2, 0x58 } };
static const GUID RV_IID_ID3D11Texture2D = { 0x6f15aaf2, 0xd208, 0x4e89, { 0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c } };
static const GUID RV_IID_IDXGIKeyedMutex = { 0x9d8e1289, 0xd7b3, 0x465f, { 0x81, 0x26, 0x25, 0x0e, 0x34, 0x9a, 0xf8, 0x5d } };

static struct {
    bool tried, ok;
    mf_startup_fn startup;
    mf_shutdown_fn shutdown;
    mf_create_attributes_fn create_attributes;
    mf_create_media_type_fn create_media_type;
    mf_create_reader_fn create_reader;
    mf_create_file_fn create_file;                   /* optional: see open_reader */
    mf_create_reader_stream_fn create_reader_stream;
    mf_create_dxgi_manager_fn create_dxgi_manager;   /* optional: without it, no GPU decode */
    mf_stream_on_istream_fn stream_on_istream;       /* RV-216, optional: a network film read through its copy */
} g_mf;

/* Called on the caller's thread before any decode thread exists, so the
   thread start is what publishes these pointers to it. */
static bool mf_load(void) {
    if (g_mf.tried) return g_mf.ok;
    g_mf.tried = true;
    HMODULE plat = LoadLibraryExW(L"mfplat.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE rw = LoadLibraryExW(L"mfreadwrite.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!plat || !rw) return false;
    g_mf.startup = (mf_startup_fn)(void*)GetProcAddress(plat, "MFStartup");
    g_mf.shutdown = (mf_shutdown_fn)(void*)GetProcAddress(plat, "MFShutdown");
    g_mf.create_attributes = (mf_create_attributes_fn)(void*)GetProcAddress(plat, "MFCreateAttributes");
    g_mf.create_media_type = (mf_create_media_type_fn)(void*)GetProcAddress(plat, "MFCreateMediaType");
    g_mf.create_reader = (mf_create_reader_fn)(void*)GetProcAddress(rw, "MFCreateSourceReaderFromURL");
    g_mf.create_file = (mf_create_file_fn)(void*)GetProcAddress(plat, "MFCreateFile");
    g_mf.create_reader_stream = (mf_create_reader_stream_fn)(void*)GetProcAddress(rw, "MFCreateSourceReaderFromByteStream");
    g_mf.create_dxgi_manager = (mf_create_dxgi_manager_fn)(void*)GetProcAddress(plat, "MFCreateDXGIDeviceManager");
    g_mf.stream_on_istream = (mf_stream_on_istream_fn)(void*)GetProcAddress(plat, "MFCreateMFByteStreamOnStream");
    g_mf.ok = g_mf.startup && g_mf.shutdown && g_mf.create_attributes &&
              g_mf.create_media_type && g_mf.create_reader;
    return g_mf.ok;
}

static bool mf_available(void) {
    return mf_load();
}

/* ---- decode thread ---- */

static void fail(mf_media_t *m, rubraview_media_failure_t failure) {
    m->ok = false;
    m->failure = failure;
}

static void mf_format_fourcc(uint32_t fourcc, char out[16]) {
    char c[4] = { (char)(fourcc & 0xFFu), (char)((fourcc >> 8) & 0xFFu),
                  (char)((fourcc >> 16) & 0xFFu), (char)((fourcc >> 24) & 0xFFu) };
    bool ascii = true;
    for (int i = 0; i < 4; ++i) if (c[i] < 0x20 || c[i] > 0x7E) ascii = false;
    if (ascii) {
        proven_sys_mem_copy(out, c, 4);
        out[4] = '\0';
    } else {
        rubraview_fmt(out, 16, "0x{:08X}", PROVEN_ARG((unsigned long)fourcc));
    }
}

/* ---- what the container holds (§3.16.2) ---- */

/* Media Foundation speaks UTF-16 everywhere; the rest of the program
   speaks UTF-8. An empty or over-long name comes back empty rather than
   cut in the middle of a character. */
static proven_u8str_view_t mf_utf8(char *buffer, size_t capacity, const WCHAR *wide) {
    proven_u8str_view_t empty = { .ptr = (const proven_byte_t *)buffer, .size = 0 };
    buffer[0] = '\0';
    if (!wide || !wide[0]) return empty;
    int n = WideCharToMultiByte(CP_UTF8, 0, wide, -1, buffer, (int)capacity, NULL, NULL);
    if (n <= 1) return empty;
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = (size_t)(n - 1) };
}

/* A stream attribute that is a string, or nothing. */
static proven_u8str_view_t mf_stream_string(IMFSourceReader *reader, DWORD stream, const GUID *key,
                                char *buffer, size_t capacity) {
    proven_u8str_view_t empty = { .ptr = (const proven_byte_t *)buffer, .size = 0 };
    buffer[0] = '\0';
    PROPVARIANT pv;
    PropVariantInit(&pv);
    HRESULT hr = IMFSourceReader_GetPresentationAttribute(reader, stream, key, &pv);
    proven_u8str_view_t out = empty;
    if (SUCCEEDED(hr) && pv.vt == VT_LPWSTR) out = mf_utf8(buffer, capacity, pv.pwszVal);
    PropVariantClear(&pv);
    return out;
}

/* The codec, for a label. Video subtypes carry a printable FOURCC in
   their first field; audio subtypes carry a small number instead, so
   those are named from a short table. */
static proven_u8str_view_t mf_codec_name(const GUID *subtype, char *buffer, size_t capacity) {
    static const struct { uint32_t id; const char *name; } AUDIO[] = {
        { 0x0001, "pcm" },   { 0x0003, "float" }, { 0x0055, "mp3" },
        { 0x0160, "wma" },   { 0x0161, "wma" },   { 0x0162, "wma" }, { 0x0163, "wma" },
        { 0x1610, "aac" },   { 0x2000, "ac3" },   { 0x2001, "dts" },
        { 0xF1AC, "flac" },  { 0x704F, "opus" },  { 0x6C61, "alac" },
    };
    uint32_t id = (uint32_t)subtype->Data1;
    for (size_t i = 0; i < sizeof(AUDIO) / sizeof(AUDIO[0]); ++i) {
        if (AUDIO[i].id == id) {
            size_t len = proven_cstr_len(AUDIO[i].name);
            if (len >= capacity) len = capacity - 1;
            proven_sys_mem_copy(buffer, AUDIO[i].name, len);
            buffer[len] = '\0';
            return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = len };
        }
    }
    char chars[4] = { (char)(id & 0xFF), (char)((id >> 8) & 0xFF),
                      (char)((id >> 16) & 0xFF), (char)((id >> 24) & 0xFF) };
    for (size_t i = 0; i < 4; ++i) {
        if (chars[i] < 0x20 || chars[i] > 0x7E) {
            buffer[0] = '\0';
            return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = 0 };
        }
    }
    if (capacity < 5) { buffer[0] = '\0'; return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = 0 }; }
    proven_sys_mem_copy(buffer, chars, 4);
    buffer[4] = '\0';
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = 4 };
}

/* ---- what the file says about itself, for the information window ---- */

/* Presentation attributes the headers here do not name. */
static const GUID RV_MF_PD_AUDIO_ENCODING_BITRATE = { 0x6c990d35, 0xbb8e, 0x477a, { 0x85, 0x98, 0x0d, 0x5d, 0x96, 0xfc, 0xd8, 0x8a } };
static const GUID RV_MF_PD_VIDEO_ENCODING_BITRATE = { 0x6c990d36, 0xbb8e, 0x477a, { 0x85, 0x98, 0x0d, 0x5d, 0x96, 0xfc, 0xd8, 0x8a } };
static const GUID RV_MF_PD_MIME_TYPE = { 0x6c990d37, 0xbb8e, 0x477a, { 0x85, 0x98, 0x0d, 0x5d, 0x96, 0xfc, 0xd8, 0x8a } };

static bool mf_u32(IMFMediaType *type, const GUID *key, UINT32 *out) {
    *out = 0;
    return SUCCEEDED(IMFMediaType_GetUINT32(type, key, out));
}

static bool mf_pair(IMFMediaType *type, const GUID *key, UINT32 *high, UINT32 *low) {
    UINT64 packed = 0;
    *high = *low = 0;
    if (FAILED(IMFMediaType_GetUINT64(type, key, &packed))) return false;
    *high = (UINT32)(packed >> 32);
    *low = (UINT32)packed;
    return true;
}

static const char *mf_codec_words(const GUID *subtype) {
    static const struct { uint32_t id; const char *words; } KNOWN[] = {
        { 0x34363248, "H.264 / AVC" }, { 0x31435641, "H.264 / AVC (avc1)" }, { 0x43564548, "H.265 / HEVC" },
        { 0x31435648, "H.265 / HEVC (hvc1)" }, { 0x30395056, "VP9" }, { 0x30385056, "VP8" }, { 0x31305641, "AV1" },
        { 0x3253344D, "MPEG-4 Part 2 (M4S2)" }, { 0x5634504D, "MPEG-4 Part 2 (MP4V)" }, { 0x44495658, "MPEG-4 Part 2 (Xvid)" },
        { 0x58564944, "MPEG-4 Part 2 (DivX)" }, { 0x30355844, "MPEG-4 Part 2 (DX50)" }, { 0x3334504D, "Microsoft MPEG-4 v3" },
        { 0x33564D57, "Windows Media Video 9" }, { 0x32564D57, "Windows Media Video 8" }, { 0x31564D57, "Windows Media Video 7" },
        { 0x31435657, "VC-1" }, { 0x47504A4D, "Motion JPEG" }, { 0x3147504D, "MPEG-1 video" }, { 0x64737664, "DV" },
        { 0x33363248, "H.263" },
        { 0x1610, "AAC" }, { 0x00FF, "AAC (raw)" }, { 0x1600, "AAC (ADTS)" }, { 0x1602, "AAC (LOAS)" }, { 0x0055, "MPEG audio layer 3 (MP3)" },
        { 0x0050, "MPEG audio layer 1 or 2" }, { 0x0001, "PCM, integers" }, { 0x0003, "PCM, floating point" },
        { 0x2000, "Dolby Digital (AC-3)" }, { 0x0161, "Windows Media Audio 9" }, { 0x0162, "Windows Media Audio 9 Professional" },
        { 0x0163, "Windows Media Audio Lossless" }, { 0x0160, "Windows Media Audio 1" }, { 0x2001, "DTS" }, { 0x0008, "DTS" },
        { 0xF1AC, "FLAC" }, { 0x704F, "Opus" }, { 0x6C61, "Apple Lossless (ALAC)" }, { 0x0002, "Microsoft ADPCM" },
        { 0x0006, "A-law" }, { 0x0007, "mu-law" }, { 0x0011, "IMA ADPCM" }, { 0x566F, "Vorbis" }, { 0x0031, "GSM 6.10" },
    };
    for (size_t i = 0; i < sizeof(KNOWN) / sizeof(KNOWN[0]); ++i) if (KNOWN[i].id == (uint32_t)subtype->Data1) return KNOWN[i].words;
    /* Dolby Digital Plus and the others Media Foundation names by a GUID of their own. */
    static const GUID EAC3 = { 0xa7fb87af, 0x2d02, 0x42fb, { 0xa4, 0xd4, 0x05, 0xcd, 0x93, 0x84, 0x3b, 0xdd } };
    static const GUID AC3 = { 0xe06d802c, 0xdb46, 0x11cf, { 0xb4, 0xd1, 0x00, 0x80, 0x5f, 0x6c, 0xbb, 0xea } };
    static const GUID MPEG2 = { 0xe06d8026, 0xdb46, 0x11cf, { 0xb4, 0xd1, 0x00, 0x80, 0x5f, 0x6c, 0xbb, 0xea } };
    if (IsEqualGUID(subtype, &EAC3)) return "Dolby Digital Plus (E-AC-3)";
    if (IsEqualGUID(subtype, &AC3)) return "Dolby Digital (AC-3)";
    if (IsEqualGUID(subtype, &MPEG2)) return "MPEG-2 video";
    return NULL;
}

static void mf_detail_codec(rubraview_details_t *d, const GUID *subtype, bool video) {
    char code[16];
    proven_u8str_view_t four = mf_codec_name(subtype, code, sizeof(code));
    const char *words = mf_codec_words(subtype);
    if (words && four.size && video) rubraview_details_add(d, "Codec", "{} ({})", PROVEN_ARG(words), PROVEN_ARG(code));
    else if (words) rubraview_details_add(d, "Codec", "{}", PROVEN_ARG(words));
    else if (four.size) rubraview_details_add(d, "Codec", "{}", PROVEN_ARG(code));
    if (!video && (uint32_t)subtype->Data1 <= 0xFFFF) rubraview_details_add(d, "Format tag", "0x{:04X}", PROVEN_ARG((unsigned)subtype->Data1));
    if (!words && !four.size) {
        rubraview_details_add(d, "Codec", "{{{:08X}-{:04X}-{:04X}-{:02X}{:02X}-{:02X}{:02X}{:02X}{:02X}{:02X}{:02X}}}", PROVEN_ARG((unsigned long)subtype->Data1),
                              PROVEN_ARG((unsigned)subtype->Data2), PROVEN_ARG((unsigned)subtype->Data3), PROVEN_ARG((unsigned)subtype->Data4[0]), PROVEN_ARG((unsigned)subtype->Data4[1]), PROVEN_ARG((unsigned)subtype->Data4[2]),
                              PROVEN_ARG((unsigned)subtype->Data4[3]), PROVEN_ARG((unsigned)subtype->Data4[4]), PROVEN_ARG((unsigned)subtype->Data4[5]), PROVEN_ARG((unsigned)subtype->Data4[6]), PROVEN_ARG((unsigned)subtype->Data4[7]));
    }
}

static void mf_detail_video(mf_media_t *m, IMFMediaType *type, const GUID *subtype, double seconds) {
    rubraview_details_t *d = &m->details;
    char b[136];
    UINT32 a = 0, c = 0, v = 0;
    mf_detail_codec(d, subtype, true);
    uint32_t id = (uint32_t)subtype->Data1;
    bool avc = id == 0x34363248 || id == 0x31435641, hevc = id == 0x43564548 || id == 0x31435648;
    UINT32 profile = 0, level = 0;
    mf_u32(type, &MF_MT_MPEG2_PROFILE, &profile);
    mf_u32(type, &MF_MT_MPEG2_LEVEL, &level);
    if (avc && rubraview_detail_h264_profile(b, sizeof(b), profile, level)) rubraview_details_add(d, "Profile", "{}", PROVEN_ARG(b));
    else if (hevc && rubraview_detail_hevc_profile(b, sizeof(b), profile, level)) rubraview_details_add(d, "Profile", "{}", PROVEN_ARG(b));
    else if (profile || level) rubraview_details_add(d, "Profile", "profile {}, level {}", PROVEN_ARG((unsigned)profile), PROVEN_ARG((unsigned)level));
    UINT32 width = 0, height = 0;
    if (mf_pair(type, &MF_MT_FRAME_SIZE, &width, &height)) rubraview_details_add(d, "Frame", "{} x {}", PROVEN_ARG((unsigned)width), PROVEN_ARG((unsigned)height));
    if (mf_pair(type, &MF_MT_PIXEL_ASPECT_RATIO, &a, &c) && a && c) {
        if (a == c) rubraview_details_add(d, "Pixel shape", "square (1:1)");
        else rubraview_details_add(d, "Pixel shape", "{}:{}, shown as {:.0} x {}", PROVEN_ARG((unsigned)a), PROVEN_ARG((unsigned)c),
                                   PROVEN_ARG((double)width * (double)a / (double)c), PROVEN_ARG((unsigned)height));
    }
    UINT32 num = 0, den = 0;
    double fps = 0.0;
    if (mf_pair(type, &MF_MT_FRAME_RATE, &num, &den) && num && den) {
        fps = (double)num / (double)den;
        rubraview_details_add(d, "Frame rate", "{:.3} a second ({}/{})", PROVEN_ARG((double)fps), PROVEN_ARG((unsigned)num), PROVEN_ARG((unsigned)den));
    }
    if (mf_u32(type, &MF_MT_INTERLACE_MODE, &v) && v) {
        static const char *const MODE[8] = { "", "", "progressive", "interlaced, upper field first", "interlaced, lower field first",
                                             "one field a sample, upper first", "one field a sample, lower first", "mixed" };
        if (v < 8) rubraview_details_add(d, "Scan", "{}", PROVEN_ARG(MODE[v]));
    }
    UINT32 bitrate = 0;
    if (mf_u32(type, &MF_MT_AVG_BITRATE, &bitrate) && bitrate) {
        rubraview_detail_bitrate(b, sizeof(b), (double)bitrate);
        rubraview_details_add(d, "Bit rate", "{}", PROVEN_ARG(b));
        if (width && height && fps > 0.0) {
            double per_pixel = (double)bitrate / ((double)width * (double)height * fps);
            /* Against 4:2:0 at eight bits, twelve bits a pixel: what most films are before they are packed. */
            rubraview_details_add(d, "Compression", "{:.3} bits a pixel, 1 : {:.0} of 8-bit 4:2:0", PROVEN_ARG((double)per_pixel), PROVEN_ARG((double)(12.0 / per_pixel)));
        }
        if (seconds > 0.0) rubraview_details_add(d, "Stream size", "about {:.1} MB", PROVEN_ARG((double)bitrate / 8.0 * seconds / 1048576.0));
    }
    if (mf_u32(type, &MF_MT_MAX_KEYFRAME_SPACING, &v) && v) rubraview_details_add(d, "Key frames", "at most {} frames apart", PROVEN_ARG((unsigned)v));
    if (mf_u32(type, &MF_MT_VIDEO_NOMINAL_RANGE, &v) && v) {
        static const char *const RANGE[5] = { "", "full (0-255)", "limited (16-235)", "48-208", "64-127" };
        if (v < 5) rubraview_details_add(d, "Colour range", "{}", PROVEN_ARG(RANGE[v]));
    }
    if (mf_u32(type, &MF_MT_VIDEO_PRIMARIES, &v) && v) {
        static const char *const NAME[] = { "", "reserved", "BT.709", "BT.470-2 System M", "BT.470-2 System B/G", "SMPTE 170M", "SMPTE 240M",
                                            "EBU 3213", "SMPTE C", "BT.2020", "CIE XYZ", "DCI-P3", "ACES" };
        if (v < sizeof(NAME) / sizeof(NAME[0])) rubraview_details_add(d, "Colour primaries", "{}", PROVEN_ARG(NAME[v]));
        else rubraview_details_add(d, "Colour primaries", "{}", PROVEN_ARG((unsigned)v));
    }
    if (mf_u32(type, &MF_MT_TRANSFER_FUNCTION, &v) && v) {
        static const char *const NAME[] = { "", "linear", "gamma 1.8", "gamma 2.0", "gamma 2.2", "BT.709", "SMPTE 240M", "sRGB", "gamma 2.8",
                                            "log 100:1", "log 316:1", "BT.709 symmetric", "BT.2020 constant luminance", "BT.2020",
                                            "gamma 2.6", "SMPTE ST 2084 (PQ, HDR10)", "HLG (BT.2100)", "gamma 2.4 (BT.1886)" };
        if (v < sizeof(NAME) / sizeof(NAME[0])) rubraview_details_add(d, "Transfer", "{}", PROVEN_ARG(NAME[v]));
        else rubraview_details_add(d, "Transfer", "{}", PROVEN_ARG((unsigned)v));
    }
    if (mf_u32(type, &MF_MT_YUV_MATRIX, &v) && v) {
        static const char *const NAME[] = { "", "BT.709", "BT.601", "SMPTE 240M", "BT.2020", "BT.2020 constant luminance" };
        if (v < sizeof(NAME) / sizeof(NAME[0])) rubraview_details_add(d, "Colour matrix", "{}", PROVEN_ARG(NAME[v]));
    }
    if (mf_u32(type, &MF_MT_VIDEO_CHROMA_SITING, &v) && v) rubraview_details_add(d, "Chroma siting", "0x{:X}", PROVEN_ARG((unsigned)v));
    if (mf_u32(type, &MF_MT_VIDEO_ROTATION, &v) && v) rubraview_details_add(d, "Rotation", "{} degrees", PROVEN_ARG((unsigned)v));
    UINT32 blob = 0;
    if (SUCCEEDED(IMFMediaType_GetBlobSize(type, &MF_MT_MPEG_SEQUENCE_HEADER, &blob)) && blob) {
        rubraview_details_add(d, "Codec setup", "{} bytes of headers (parameter sets)", PROVEN_ARG((unsigned)blob));
    }
}

static void mf_detail_audio(mf_media_t *m, IMFMediaType *type, const GUID *subtype, double seconds) {
    rubraview_details_t *d = &m->details;
    char b[136];
    UINT32 v = 0, rate = 0, channels = 0, bits = 0, bytes = 0, mask = 0;
    mf_detail_codec(d, subtype, false);
    uint32_t id = (uint32_t)subtype->Data1;
    if (id == 0x1610 || id == 0x00FF || id == 0x1600 || id == 0x1602) {
        if (mf_u32(type, &MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION, &v) && rubraview_detail_aac_profile(b, sizeof(b), v)) {
            rubraview_details_add(d, "Profile", "{}", PROVEN_ARG(b));
        }
        if (mf_u32(type, &MF_MT_AAC_PAYLOAD_TYPE, &v)) {
            static const char *const PAYLOAD[4] = { "raw AAC frames", "ADTS", "ADIF", "LOAS / LATM" };
            if (v < 4) rubraview_details_add(d, "Framing", "{}", PROVEN_ARG(PAYLOAD[v]));
        }
    }
    mf_u32(type, &MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
    mf_u32(type, &MF_MT_AUDIO_NUM_CHANNELS, &channels);
    mf_u32(type, &MF_MT_AUDIO_BITS_PER_SAMPLE, &bits);
    mf_u32(type, &MF_MT_AUDIO_CHANNEL_MASK, &mask);
    if (rate) rubraview_details_add(d, "Sample rate", "{} Hz (as the header says)", PROVEN_ARG((unsigned)rate));
    if (channels && rubraview_detail_channels(b, sizeof(b), channels, mask)) rubraview_details_add(d, "Channels", "{}: {}", PROVEN_ARG((unsigned)channels), PROVEN_ARG(b));
    if (bits) rubraview_details_add(d, "Bits a sample", "{}", PROVEN_ARG((unsigned)bits));
    if (mf_u32(type, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, &bytes) && bytes) {
        rubraview_detail_bitrate(b, sizeof(b), (double)bytes * 8.0);
        rubraview_details_add(d, "Bit rate", "{}", PROVEN_ARG(b));
        if (rate && channels) {
            /* Against sixteen-bit PCM at the same rate and channels. */
            double pcm = (double)rate * (double)channels * 16.0;
            rubraview_details_add(d, "Compression", "1 : {:.1} of 16-bit PCM ({:.0} %)", PROVEN_ARG((double)(pcm / ((double)bytes * 8.0))), PROVEN_ARG((double)bytes * 800.0 / pcm));
        }
        if (seconds > 0.0) rubraview_details_add(d, "Stream size", "about {:.1} MB", PROVEN_ARG((double)bytes * seconds / 1048576.0));
    }
    if (mf_u32(type, &MF_MT_AUDIO_BLOCK_ALIGNMENT, &v) && v > 1) rubraview_details_add(d, "Block", "{} bytes", PROVEN_ARG((unsigned)v));
    if (mf_u32(type, &MF_MT_AUDIO_SAMPLES_PER_BLOCK, &v) && v) rubraview_details_add(d, "Samples a block", "{}", PROVEN_ARG((unsigned)v));
    UINT32 blob = 0;
    if (SUCCEEDED(IMFMediaType_GetBlobSize(type, &MF_MT_USER_DATA, &blob)) && blob) {
        rubraview_details_add(d, "Codec setup", "{} bytes", PROVEN_ARG((unsigned)blob));
    }
}

/* One stream's heading and lines, from the type the file itself gives. */
static void mf_detail_stream(mf_media_t *m, IMFSourceReader *reader, DWORD stream, IMFMediaType *type, bool playing, double seconds) {
    rubraview_details_t *d = &m->details;
    GUID major = {0}, subtype = {0};
    IMFMediaType_GetGUID(type, &MF_MT_MAJOR_TYPE, &major);
    IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &subtype);
    bool video = IsEqualGUID(&major, &MFMediaType_Video), audio = IsEqualGUID(&major, &MFMediaType_Audio);
    rubraview_details_heading(d, "{} stream {}", PROVEN_ARG(video ? "Picture" : audio ? "Sound" : "Other"), PROVEN_ARG((unsigned)stream));
    char text[64];
    proven_u8str_view_t language = mf_stream_string(reader, stream, &MF_SD_LANGUAGE, text, sizeof(text));
    if (language.size) rubraview_details_add(d, "Language", "{}", PROVEN_ARG(text));
    proven_u8str_view_t title = mf_stream_string(reader, stream, &MF_SD_STREAM_NAME, text, sizeof(text));
    if (title.size) rubraview_details_add(d, "Name", "{}", PROVEN_ARG(text));
    if (audio || video) rubraview_details_add(d, "Played", "{}", PROVEN_ARG(playing ? "yes" : "no"));
    if (video) mf_detail_video(m, type, &subtype, seconds);
    else if (audio) mf_detail_audio(m, type, &subtype, seconds);
    UINT32 transfer = 0;
    if (video && playing && mf_u32(type, &MF_MT_TRANSFER_FUNCTION, &transfer))   /* RV-150: 15 ST 2084, 16 HLG */
        m->hdr_transfer = transfer == 15 ? 1 : transfer == 16 ? 2 : 0;
}

static void mf_track_add(mf_media_t *m, IMFSourceReader *reader, DWORD stream,
                         rubraview_track_kind_t kind, IMFMediaType *type, const GUID *subtype) {
    size_t slot = m->tracks.count;
    if (slot >= RUBRAVIEW_MAX_TRACKS) return;

    UINT32 channels = 0;
    if (kind == RUBRAVIEW_TRACK_AUDIO) {
        IMFMediaType_GetUINT32(type, &MF_MT_AUDIO_NUM_CHANNELS, &channels);
    }
    rubraview_track_t track = {
        .kind = kind,
        .stream_index = (int32_t)stream,
        .language = mf_stream_string(reader, stream, &MF_SD_LANGUAGE,
                                     m->track_text[slot][0], sizeof(m->track_text[slot][0])),
        .title = mf_stream_string(reader, stream, &MF_SD_STREAM_NAME,
                                  m->track_text[slot][1], sizeof(m->track_text[slot][1])),
        .codec = mf_codec_name(subtype, m->track_text[slot][2], sizeof(m->track_text[slot][2])),
        .channels = (int32_t)channels,
    };
    rubraview_tracks_add(&m->tracks, track);
}

/* Puts one audio stream into float samples and says what came out.
   Used when the file is opened and again when the reader switches to
   another sound track (§3.16.2). */
static bool mf_negotiate_audio(IMFSourceReader *reader, DWORD stream,
                               UINT32 *out_rate, UINT32 *out_channels) {
    *out_rate = 0; *out_channels = 0;
    IMFMediaType *want = NULL;
    bool decodable = false;
    if (SUCCEEDED(g_mf.create_media_type(&want)) && want) {
        IMFMediaType_SetGUID(want, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
        IMFMediaType_SetGUID(want, &MF_MT_SUBTYPE, &MFAudioFormat_Float);
        decodable = SUCCEEDED(IMFSourceReader_SetCurrentMediaType(reader, stream, NULL, want));
        IMFMediaType_Release(want);
    }
    if (!decodable) return false;
    IMFMediaType *current = NULL;
    if (SUCCEEDED(IMFSourceReader_GetCurrentMediaType(reader, stream, &current)) && current) {
        IMFMediaType_GetUINT32(current, &MF_MT_AUDIO_SAMPLES_PER_SECOND, out_rate);
        IMFMediaType_GetUINT32(current, &MF_MT_AUDIO_NUM_CHANNELS, out_channels);
        IMFMediaType_Release(current);
    }
    return *out_rate > 0 && *out_channels > 0 && *out_channels <= 8;
}

/* D-120: the reader's video processor makes the pictures come at the rate
   the stream's type names, and Windows' Matroska source names half the
   real one (12 for a film of 24): every second picture was thrown away,
   since 0.0.56 in software and always on the card. The processor is told
   to leave the rate alone; the pictures keep their own times. */
static void video_processor_keeps_every_picture(IMFSourceReader *reader, DWORD stream) {
    static const GUID DISABLE_FRC = { 0x2c0afa19, 0x7a97, 0x4d5a, { 0x9e, 0xe8, 0x16, 0xd4, 0xfc, 0x51, 0x8d, 0x8c } };   /* MF_XVP_DISABLE_FRC */
    IMFSourceReaderEx *ex = NULL;
    if (FAILED(IMFSourceReader_QueryInterface(reader, &IID_IMFSourceReaderEx, (void**)&ex)) || !ex) return;
    for (DWORD i = 0; i < 8; ++i) {
        GUID category = {0};
        IMFTransform *transform = NULL;
        if (FAILED(IMFSourceReaderEx_GetTransformForStream(ex, stream, i, &category, &transform)) || !transform) break;
        if (IsEqualGUID(&category, &MFT_CATEGORY_VIDEO_PROCESSOR)) {
            IMFAttributes *attributes = NULL;
            if (SUCCEEDED(IMFTransform_GetAttributes(transform, &attributes)) && attributes) {
                IMFAttributes_SetUINT32(attributes, &DISABLE_FRC, TRUE);
                IMFAttributes_Release(attributes);
            }
        }
        IMFTransform_Release(transform);
    }
    IMFSourceReaderEx_Release(ex);
}

/* ---- RV-319 (R365, R366): a WAVE Media Foundation cannot read, read as one it can ----
   Media Foundation has no handler for Sony's Wave64 (".w64") and no decoder for the ADPCM voice recorders write.
   The stream below is a RIFF WAVE head (RF64 past 4 GB) and then the sound: a Wave64's own bytes, read where they
   lie (rubraview_media_w64_wave), or an ADPCM file's blocks decoded to 16-bit PCM as they are read, a block at a
   time (rubraview_adpcm_wave). */
typedef struct w64_istream {
    IStream face;
    LONG refs;
    HANDLE file;
    bool adpcm, aiff;
    rubraview_aiff_wave_t fw;         /* R367: an AIFF's head and sound, its samples turned as they are read */
    rubraview_w64_wave_t w;           /* the Wave64's head and sound, when not ADPCM */
    rubraview_adpcm_wave_t aw;        /* the ADPCM's, when it is */
    const uint8_t *head;
    uint32_t head_len;
    uint64_t body_len;
    uint64_t at;
    uint8_t *block;                   /* ADPCM: a block's bytes, and what it decodes to */
    int16_t *pcm;
    uint64_t pcm_block;               /* the block in `pcm`; UINT64_MAX none */
    uint32_t pcm_frames;
    WCHAR name[MF_PATH + 8];   /* the path with ".wav" after it: the kind Media Foundation reads it as */
} w64_istream_t;

static uint64_t w64_size(const w64_istream_t *c) { return c->head_len + c->body_len; }

/* AIFF: `want` bytes of the sound at `off` (past the head) into `to`, its samples turned; read from a sample's start
   through `block` (64 KB); how many (0 at a read fault). */
static size_t w64_aiff(w64_istream_t *c, uint64_t off, uint8_t *to, size_t want) {
    uint64_t b = c->fw.sample_bytes, from = off - off % b, skip = off - from;
    uint64_t room = 65536 - 65536 % b, end = off + want;
    if (end > c->fw.data_len) end = c->fw.data_len;
    if (end <= off) return 0;
    uint64_t span = end - from;
    span += (b - span % b) % b;   /* to a sample's end */
    if (span > room) span = room;
    if (from + span > c->fw.data_len) span = c->fw.data_len - from;
    uint64_t at = c->fw.data_at + from;
    DWORD got = 0;
    OVERLAPPED ov = { 0 };
    ov.Offset = (DWORD)at;
    ov.OffsetHigh = (DWORD)(at >> 32);
    if (!ReadFile(c->file, c->block, (DWORD)span, &got, &ov) || got <= skip) return 0;
    rubraview_media_aiff_fix(&c->fw, c->block, got - got % b);
    size_t n = (size_t)(got - skip);
    if (n > want) n = want;
    proven_sys_mem_copy(to, c->block + skip, n);
    return n;
}

/* ADPCM: `want` bytes of the PCM at `off` (past the head) into `to`; how many (0 at a read fault). */
static size_t w64_pcm(w64_istream_t *c, uint64_t off, uint8_t *to, size_t want) {
    const rubraview_adpcm_t *a = &c->aw.a;
    uint64_t frame_bytes = 2u * a->channels, per_block = (uint64_t)a->frames_per_block * frame_bytes;
    uint64_t b = off / per_block;
    if (b != c->pcm_block) {
        uint64_t from = c->aw.data_at + b * a->block_align, end = c->aw.data_at + c->aw.data_len;
        DWORD len = from >= end ? 0 : (DWORD)(end - from < a->block_align ? end - from : a->block_align), got = 0;
        OVERLAPPED ov = { 0 };
        ov.Offset = (DWORD)from;
        ov.OffsetHigh = (DWORD)(from >> 32);
        if (len && !ReadFile(c->file, c->block, len, &got, &ov)) return 0;
        c->pcm_frames = rubraview_adpcm_decode_block(a, c->block, got, c->pcm);
        c->pcm_block = b;
    }
    uint64_t in = off - b * per_block, have = (uint64_t)c->pcm_frames * frame_bytes;
    size_t n = (size_t)(per_block - in < want ? per_block - in : want);
    for (size_t i = 0; i < n; ++i) {   /* past what the block held (a short last one): silence */
        uint64_t k = in + i;
        to[i] = k < have ? ((const uint8_t *)c->pcm)[k] : 0;
    }
    return n;
}

static HRESULT STDMETHODCALLTYPE w64_query(IStream *self, REFIID riid, void **out) {
    if (!out) return E_POINTER;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_ISequentialStream) || IsEqualIID(riid, &IID_IStream)) {
        *out = self;
        IStream_AddRef(self);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE w64_addref(IStream *self) { return (ULONG)InterlockedIncrement(&((w64_istream_t *)self)->refs); }
static ULONG STDMETHODCALLTYPE w64_release(IStream *self) {
    w64_istream_t *c = (w64_istream_t *)self;
    LONG left = InterlockedDecrement(&c->refs);
    if (left == 0) { CloseHandle(c->file); rubraview_free(c->block); rubraview_free(c->pcm); rubraview_free(c); }
    return (ULONG)left;
}
static HRESULT STDMETHODCALLTYPE w64_read(IStream *self, void *dst, ULONG len, ULONG *read) {
    w64_istream_t *c = (w64_istream_t *)self;
    uint8_t *to = (uint8_t *)dst;
    ULONG done = 0;
    uint64_t size = w64_size(c);
    while (done < len && c->at < size) {
        if (c->at < c->head_len) {   /* the WAVE head made for it */
            size_t n = (size_t)(c->head_len - c->at);
            if (n > len - done) n = len - done;
            proven_sys_mem_copy(to + done, c->head + c->at, n);
            done += (ULONG)n;
            c->at += n;
            continue;
        }
        uint64_t left = size - c->at;
        if (c->adpcm || c->aiff) {
            size_t want = (size_t)((uint64_t)(len - done) < left ? (uint64_t)(len - done) : left);
            size_t n = c->adpcm ? w64_pcm(c, c->at - c->head_len, to + done, want) : w64_aiff(c, c->at - c->head_len, to + done, want);
            if (n == 0) { if (read) *read = done; return STG_E_READFAULT; }
            done += (ULONG)n;
            c->at += n;
            continue;
        }
        uint64_t off = c->w.data_at + (c->at - c->head_len);
        DWORD want = (DWORD)((uint64_t)(len - done) < left ? (uint64_t)(len - done) : left), got = 0;
        OVERLAPPED ov = { 0 };
        ov.Offset = (DWORD)off;
        ov.OffsetHigh = (DWORD)(off >> 32);
        if (!ReadFile(c->file, to + done, want, &got, &ov)) { if (read) *read = done; return STG_E_READFAULT; }
        if (got == 0) break;
        done += got;
        c->at += got;
    }
    if (read) *read = done;
    return done < len ? S_FALSE : S_OK;
}
static HRESULT STDMETHODCALLTYPE w64_write(IStream *self, const void *src, ULONG len, ULONG *written) {
    (void)self; (void)src; (void)len;
    if (written) *written = 0;
    return STG_E_ACCESSDENIED;
}
static HRESULT STDMETHODCALLTYPE w64_seek(IStream *self, LARGE_INTEGER move, DWORD origin, ULARGE_INTEGER *now) {
    w64_istream_t *c = (w64_istream_t *)self;
    int64_t base = origin == STREAM_SEEK_SET ? 0 : origin == STREAM_SEEK_CUR ? (int64_t)c->at
                 : origin == STREAM_SEEK_END ? (int64_t)w64_size(c) : -1;
    if (base < 0 && origin != STREAM_SEEK_SET) return STG_E_INVALIDFUNCTION;
    int64_t to = base + move.QuadPart;
    if (to < 0) return STG_E_INVALIDFUNCTION;
    c->at = (uint64_t)to;
    if (now) now->QuadPart = c->at;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE w64_setsize(IStream *self, ULARGE_INTEGER size) { (void)self; (void)size; return STG_E_ACCESSDENIED; }
static HRESULT STDMETHODCALLTYPE w64_copyto(IStream *self, IStream *to, ULARGE_INTEGER n, ULARGE_INTEGER *r, ULARGE_INTEGER *w) {
    (void)self; (void)to; (void)n; (void)r; (void)w; return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE w64_commit(IStream *self, DWORD flags) { (void)self; (void)flags; return S_OK; }
static HRESULT STDMETHODCALLTYPE w64_revert(IStream *self) { (void)self; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE w64_lock(IStream *self, ULARGE_INTEGER at, ULARGE_INTEGER n, DWORD kind) {
    (void)self; (void)at; (void)n; (void)kind; return STG_E_INVALIDFUNCTION;
}
static HRESULT STDMETHODCALLTYPE w64_stat(IStream *self, STATSTG *st, DWORD flags) {
    w64_istream_t *c = (w64_istream_t *)self;
    if (!st) return STG_E_INVALIDPOINTER;
    proven_sys_mem_set(st, 0, sizeof *st);
    st->type = STGTY_STREAM;
    st->cbSize.QuadPart = w64_size(c);
    st->grfMode = STGM_READ;
    if (!(flags & STATFLAG_NONAME)) {
        size_t n = 0;
        while (c->name[n]) n++;
        st->pwcsName = (LPOLESTR)CoTaskMemAlloc((n + 1) * sizeof(WCHAR));
        if (st->pwcsName) proven_sys_mem_copy(st->pwcsName, c->name, (n + 1) * sizeof(WCHAR));
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE w64_clone(IStream *self, IStream **out) { (void)self; if (out) *out = NULL; return E_NOTIMPL; }

static IStreamVtbl g_w64_vtbl = {
    w64_query, w64_addref, w64_release, w64_read, w64_write, w64_seek, w64_setsize, w64_copyto,
    w64_commit, w64_revert, w64_lock, w64_lock, w64_stat, w64_clone,
};

/* The stream for `path` when it is a Wave64 or an ADPCM WAVE ("*.w64", "*.wav") Media Foundation can read as a WAVE
   this way; NULL otherwise. */
static w64_istream_t *w64_open(const WCHAR *path) {
    size_t len = 0;
    while (path[len]) len++;
    if (len < 5) return NULL;
    bool w64 = path[len - 4] == L'.' && (path[len - 3] | 0x20) == L'w' && path[len - 2] == L'6' && path[len - 1] == L'4';
    bool wav = path[len - 4] == L'.' && (path[len - 3] | 0x20) == L'w' && (path[len - 2] | 0x20) == L'a' && (path[len - 1] | 0x20) == L'v';
    bool aif = path[len - 4] == L'.' && (path[len - 3] | 0x20) == L'a' && (path[len - 2] | 0x20) == L'i' && (path[len - 1] | 0x20) == L'f';
    bool aiff = len >= 5 && path[len - 5] == L'.' && (path[len - 4] | 0x20) == L'a' && (path[len - 3] | 0x20) == L'i' &&
                (path[len - 2] | 0x20) == L'f' && (path[len - 1] | 0x20) == L'f';
    if (!w64 && !wav && !aif && !aiff) return NULL;
    if (len + 5 > MF_PATH + 8) return NULL;
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER size;
    w64_istream_t *c = (w64_istream_t *)rubraview_alloc_zero(1, sizeof *c);
    uint8_t *head = (uint8_t *)rubraview_alloc(65536);
    DWORD got = 0;
    bool ok = c && head && GetFileSizeEx(file, &size) && ReadFile(file, head, 65536, &got, NULL);
    if (ok && rubraview_adpcm_wave(head, got, (uint64_t)size.QuadPart, &c->aw)) {   /* R366: our decoder */
        c->adpcm = true;
        c->head = c->aw.header;
        c->head_len = c->aw.header_len;
        c->body_len = c->aw.frames * 2u * c->aw.a.channels;
        c->pcm_block = UINT64_MAX;
        c->block = (uint8_t *)rubraview_alloc(c->aw.a.block_align);
        c->pcm = (int16_t *)rubraview_alloc((size_t)c->aw.a.frames_per_block * c->aw.a.channels * sizeof(int16_t));
        ok = c->block && c->pcm;
    } else if (ok && (aif || aiff) && rubraview_media_aiff_wave(head, got, (uint64_t)size.QuadPart, &c->fw)) {   /* R367 */
        c->aiff = true;
        c->head = c->fw.header;
        c->head_len = c->fw.header_len;
        c->body_len = c->fw.data_len;
        c->block = (uint8_t *)rubraview_alloc(65536);
        ok = c->block != NULL;
    } else if (ok && w64 && rubraview_media_w64_wave(head, got, (uint64_t)size.QuadPart, &c->w)) {   /* R365 */
        c->head = c->w.header;
        c->head_len = c->w.header_len;
        c->body_len = c->w.data_len;
    } else {
        ok = false;
    }
    rubraview_free(head);
    if (!ok) { CloseHandle(file); if (c) { rubraview_free(c->block); rubraview_free(c->pcm); } rubraview_free(c); return NULL; }
    c->face.lpVtbl = &g_w64_vtbl;
    c->refs = 1;
    c->file = file;
    proven_sys_mem_copy(c->name, path, len * sizeof(WCHAR));
    proven_sys_mem_copy(c->name + len, L".wav", 5 * sizeof(WCHAR));
    return c;
}

static bool open_reader_now(mf_media_t *m, IMFSourceReader **out_reader, bool on_gpu);
/* RV-261 step 1: each opening of the reader timed in the media log. */
static bool open_reader(mf_media_t *m, IMFSourceReader **out_reader, bool on_gpu) {
    rubraview_pal_media_log("mf: reader opening{}", PROVEN_ARG(on_gpu ? " (on the card)" : ""));
    bool ok = open_reader_now(m, out_reader, on_gpu);
    rubraview_pal_media_log("mf: reader {}", PROVEN_ARG(ok ? "open" : "failed"));
    return ok;
}

static bool open_reader_now(mf_media_t *m, IMFSourceReader **out_reader, bool on_gpu) {
    *out_reader = NULL;

    IMFAttributes *attrs = NULL;
    if (FAILED(g_mf.create_attributes(&attrs, 3)) || !attrs) {
        rubraview_fmt(m->open_why, sizeof(m->open_why), "MFCreateAttributes failed");
        fail(m, RUBRAVIEW_MEDIA_FAIL_FILE);
        return false;
    }
    if (on_gpu) {
        /* RV-062: decode on the card, and let the reader's video processor
           turn the picture into BGRA there too. */
        IMFAttributes_SetUnknown(attrs, &MF_SOURCE_READER_D3D_MANAGER, (IUnknown*)m->manager);
        IMFAttributes_SetUINT32(attrs, &MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
        IMFAttributes_SetUINT32(attrs, &MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    } else {
        /* Lets the reader convert YUV to RGB32 itself, so the caller gets
           pixels Direct2D can take as they are. */
        IMFAttributes_SetUINT32(attrs, &MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
    }

    IMFSourceReader *reader = NULL;
    HRESULT hr = E_FAIL;
    /* RV-319 (R362): an ending Media Foundation has no handler for (".m4b") is read by the handler its MIME
       type names, told on the byte stream; the name's last letters are ASCII when it is one of those. */
    WCHAR hint_type[24] = { 0 };
    {
        size_t len = 0;
        while (len < sizeof(m->path) / sizeof(m->path[0]) && m->path[len] != L'\0') len++;
        size_t from = len > 12 ? len - 12 : 0;
        char tail[16];
        size_t t = 0;
        for (size_t i = from; i < len; ++i) tail[t++] = m->path[i] < 0x80 ? (char)m->path[i] : '?';
        const char *mime = rubraview_media_mf_content_type((proven_u8str_view_t){ (const proven_byte_t *)tail, t });
        for (size_t i = 0; mime && mime[i] && i + 1 < sizeof(hint_type) / sizeof(hint_type[0]); ++i) hint_type[i] = (WCHAR)mime[i];
    }
    static const GUID CONTENT_TYPE = { 0xfc358289, 0x3cb6, 0x460c, { 0xa4, 0x24, 0xb6, 0x68, 0x12, 0x60, 0x37, 0x5a } };   /* MF_BYTESTREAM_CONTENT_TYPE */
    m->film = NULL;
    /* RV-319 (R365, R366, R367): a Wave64, an ADPCM WAVE or an AIFF, read as the PCM WAVE file it is */
    w64_istream_t *w64 = g_mf.stream_on_istream && g_mf.create_reader_stream ? w64_open(m->path) : NULL;
    if (w64) {
        IMFByteStream *stream = NULL;
        if (SUCCEEDED(g_mf.stream_on_istream(&w64->face, &stream)) && stream) {
            static const GUID ORIGIN_NAME = { 0xfc358288, 0x3cb6, 0x460c, { 0xa4, 0x24, 0xb6, 0x68, 0x12, 0x60, 0x37, 0x5a } };   /* MF_BYTESTREAM_ORIGIN_NAME */
            IMFAttributes *named = NULL;
            if (SUCCEEDED(IMFByteStream_QueryInterface(stream, &IID_IMFAttributes, (void **)&named)) && named) {
                IMFAttributes_SetString(named, &ORIGIN_NAME, w64->name);
                IMFAttributes_SetString(named, &CONTENT_TYPE, L"audio/wav");
                IMFAttributes_Release(named);
            }
            hr = g_mf.create_reader_stream(stream, attrs, &reader);
            IMFByteStream_Release(stream);
        }
        IStream_Release(&w64->face);   /* the byte stream holds it while the reader is */
        if (FAILED(hr)) reader = NULL;
    }
    /* RV-216 (D-249): a film on a network drive is read through its local copy, which fills as it is read. */
    rubraview_filmcache_stream_t *cached = !reader && g_mf.stream_on_istream && g_mf.create_reader_stream ? rubraview_pal_filmcache_open_ex(m->path, m->gpu.open_ahead) : NULL;
    if (cached) {
        IStream *is = (IStream *)rubraview_pal_filmcache_istream(cached);
        rubraview_pal_filmcache_close(cached);   /* the IStream holds it now */
        IMFByteStream *stream = NULL;
        if (is && SUCCEEDED(g_mf.stream_on_istream(is, &stream)) && stream) {
            static const GUID ORIGIN_NAME = { 0xfc358288, 0x3cb6, 0x460c, { 0xa4, 0x24, 0xb6, 0x68, 0x12, 0x60, 0x37, 0x5a } };   /* MF_BYTESTREAM_ORIGIN_NAME */
            IMFAttributes *named = NULL;
            if (SUCCEEDED(IMFByteStream_QueryInterface(stream, &IID_IMFAttributes, (void **)&named)) && named) {
                IMFAttributes_SetString(named, &ORIGIN_NAME, m->path);   /* its ending names the kind */
                if (hint_type[0]) IMFAttributes_SetString(named, &CONTENT_TYPE, hint_type);
                IMFAttributes_Release(named);
            }
            hr = g_mf.create_reader_stream(stream, attrs, &reader);
            if (SUCCEEDED(hr)) m->film = cached;   /* RV-261: alive while the reader is */
            IMFByteStream_Release(stream);
        }
        if (is) IStream_Release(is);
        if (FAILED(hr)) { reader = NULL; m->film = NULL; }
    }
    if (!reader) hr = g_mf.create_reader(m->path, attrs, &reader);
    if ((FAILED(hr) || !reader) && g_mf.create_file && g_mf.create_reader_stream) {
        /* A path Media Foundation does not take as a URL — `\\server\share\film.avi`
           was "cannot play this kind of file" (2026-10-11) — is opened as a
           file and read through its byte stream, which reads as it plays. */
        WCHAR native[sizeof(m->path) / sizeof(m->path[0])];
        size_t n = 0;
        for (; m->path[n] != L'\0'; ++n) native[n] = m->path[n] == L'/' ? L'\\' : m->path[n];
        native[n] = L'\0';
        IMFByteStream *stream = NULL;
        /* MF_ACCESSMODE_READ, MF_OPENMODE_FAIL_IF_NOT_EXIST, MF_FILEFLAGS_NONE */
        if (SUCCEEDED(g_mf.create_file(1, 0, 0, native, &stream)) && stream) {
            reader = NULL;
            IMFAttributes *typed = NULL;
            if (hint_type[0] && SUCCEEDED(IMFByteStream_QueryInterface(stream, &IID_IMFAttributes, (void **)&typed)) && typed) {
                IMFAttributes_SetString(typed, &CONTENT_TYPE, hint_type);
                IMFAttributes_Release(typed);
            }
            hr = g_mf.create_reader_stream(stream, attrs, &reader);
            IMFByteStream_Release(stream);
        }
    }
    IMFAttributes_Release(attrs);
    if (FAILED(hr) || !reader) {
        bool readable = GetFileAttributesW(m->path) != INVALID_FILE_ATTRIBUTES;
        rubraview_fmt(m->open_why, sizeof(m->open_why), "MFCreateSourceReader failed (hr=0x{:08X}, readable={})",
                      PROVEN_ARG((unsigned long)hr), PROVEN_ARG(readable ? "yes" : "no"));
        fail(m, rubraview_media_classify(readable, false, false, 0));
        return false;
    }

    /* Find the first stream of each kind, and note every one of them
       for the track menu on the way past (§3.16.2).
       The sound is the one the file puts first (owner, 2026-09-22: "그냥
       트랙 순서로"). Media Foundation does not number streams in the
       file's order — for two_audio.mp4 (tracks: video, eng, kor) it gave
       kor, eng, video, on a Korean Windows — but the stream it selects by
       itself is the file's first sound track (eng there). So that one
       plays and is listed first; the rest follow in the reader's order. */
    m->tracks = rubraview_tracks_create();
    DWORD video_stream = NO_STREAM, audio_stream = NO_STREAM, first_audio = NO_STREAM;
    uint32_t fourcc = 0;
    for (DWORD s = 0; s < STREAMS_MAX; ++s) {
        IMFMediaType *type = NULL;
        hr = IMFSourceReader_GetNativeMediaType(reader, s, 0, &type);
        if (hr == (HRESULT)MF_E_INVALIDSTREAMNUMBER) break;
        if (FAILED(hr) || !type) continue;
        GUID major = {0};
        IMFMediaType_GetGUID(type, &MF_MT_MAJOR_TYPE, &major);
        IMFMediaType_Release(type);
        if (!IsEqualGUID(&major, &MFMediaType_Audio)) continue;
        if (first_audio == NO_STREAM) first_audio = s;
        BOOL selected = FALSE;
        if (audio_stream == NO_STREAM && SUCCEEDED(IMFSourceReader_GetStreamSelection(reader, s, &selected)) && selected) {
            audio_stream = s;
        }
    }
    if (audio_stream == NO_STREAM) audio_stream = first_audio;
    for (int pass = 0; pass < 2; ++pass) {   /* the chosen sound first, then everything else */
        for (DWORD s = 0; s < STREAMS_MAX; ++s) {
            IMFMediaType *type = NULL;
            hr = IMFSourceReader_GetNativeMediaType(reader, s, 0, &type);
            if (hr == (HRESULT)MF_E_INVALIDSTREAMNUMBER) break;
            if (FAILED(hr) || !type) continue;
            if ((pass == 0) != (s == audio_stream)) { IMFMediaType_Release(type); continue; }
            GUID major = {0}, subtype = {0};
            IMFMediaType_GetGUID(type, &MF_MT_MAJOR_TYPE, &major);
            IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &subtype);
            if (IsEqualGUID(&major, &MFMediaType_Video)) {
                mf_track_add(m, reader, s, RUBRAVIEW_TRACK_VIDEO, type, &subtype);
                if (video_stream == NO_STREAM) {
                    video_stream = s;
                    fourcc = (uint32_t)subtype.Data1;   /* Media Foundation subtypes carry the FOURCC here */
                }
            } else if (IsEqualGUID(&major, &MFMediaType_Audio)) {
                mf_track_add(m, reader, s, RUBRAVIEW_TRACK_AUDIO, type, &subtype);
            }
            IMFMediaType_Release(type);
        }
    }
    for (size_t i = 0; i < m->tracks.count; ++i) {
        if (m->tracks.tracks[i].kind == RUBRAVIEW_TRACK_VIDEO &&
            m->tracks.tracks[i].stream_index == (int32_t)video_stream) {
            m->tracks.current_video = (int32_t)i;
        }
        if (m->tracks.tracks[i].kind == RUBRAVIEW_TRACK_AUDIO &&
            m->tracks.tracks[i].stream_index == (int32_t)audio_stream) {
            m->tracks.current_audio = (int32_t)i;
        }
    }

    bool has_audio = audio_stream != NO_STREAM;
    if (video_stream == NO_STREAM && !has_audio) {
        IMFSourceReader_Release(reader);
        rubraview_fmt(m->open_why, sizeof(m->open_why), "no video or audio stream found");
        fail(m, RUBRAVIEW_MEDIA_FAIL_CODEC);
        return false;
    }

    IMFSourceReader_SetStreamSelection(reader, (DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);

    int32_t width = 0, height = 0;
    UINT64 frame_rate = 0;
    if (video_stream != NO_STREAM) {
        IMFSourceReader_SetStreamSelection(reader, video_stream, TRUE);
        IMFMediaType *want = NULL;
        HRESULT hr_set = E_FAIL;
        bool decodable = false;
        if (SUCCEEDED(g_mf.create_media_type(&want)) && want) {
            IMFMediaType_SetGUID(want, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
            /* On the card, ARGB32 is B8G8R8A8 — the format Direct2D's
               bitmaps take, so a frame can be copied into one as it is. */
            IMFMediaType_SetGUID(want, &MF_MT_SUBTYPE, on_gpu ? &MFVideoFormat_ARGB32 : &MFVideoFormat_RGB32);
            hr_set = IMFSourceReader_SetCurrentMediaType(reader, video_stream, NULL, want);
            decodable = SUCCEEDED(hr_set);
            IMFMediaType_Release(want);
        }
        if (!decodable) {
            char cc[16];
            mf_format_fourcc(fourcc, cc);
            IMFSourceReader_Release(reader);
            rubraview_fmt(m->open_why, sizeof(m->open_why), "SetCurrentMediaType failed for video codec {} (hr=0x{:08X})",
                          PROVEN_ARG(cc), PROVEN_ARG((unsigned long)hr_set));
            fail(m, rubraview_media_classify(true, true, false, fourcc));
            return false;
        }
        video_processor_keeps_every_picture(reader, video_stream);

        IMFMediaType *current = NULL;
        UINT64 frame_size = 0;
        UINT32 stride = 0;
        if (SUCCEEDED(IMFSourceReader_GetCurrentMediaType(reader, video_stream, &current)) && current) {
            IMFMediaType_GetUINT64(current, &MF_MT_FRAME_SIZE, &frame_size);
            IMFMediaType_GetUINT64(current, &MF_MT_FRAME_RATE, &frame_rate);
            if (FAILED(IMFMediaType_GetUINT32(current, &MF_MT_DEFAULT_STRIDE, &stride))) stride = 0;
            IMFMediaType_Release(current);
        }
        width = (int32_t)(frame_size >> 32);
        height = (int32_t)(frame_size & 0xFFFFFFFFu);
        if (width <= 0 || height <= 0 || width > MAX_DIMENSION || height > MAX_DIMENSION) {
            IMFSourceReader_Release(reader);
            rubraview_fmt(m->open_why, sizeof(m->open_why), "invalid video frame size {}x{}", PROVEN_ARG((int)width), PROVEN_ARG((int)height));
            fail(m, RUBRAVIEW_MEDIA_FAIL_CODEC);
            return false;
        }
        for (int i = 0; i < SLOT_COUNT; ++i) {
            m->slots[i].pixels = (uint8_t*)rubraview_malloc_product((size_t)width, (size_t)height, 4u);
            if (!m->slots[i].pixels) {
                IMFSourceReader_Release(reader);
                rubraview_fmt(m->open_why, sizeof(m->open_why), "out of memory allocating video slots ({}x{})", PROVEN_ARG((int)width), PROVEN_ARG((int)height));
                fail(m, RUBRAVIEW_MEDIA_FAIL_FILE);
                return false;
            }
        }
        m->default_stride = (LONG)(INT32)stride;
    }

    /* The sound: float samples, at whatever rate and layout the file has. */
    UINT32 audio_rate = 0, audio_channels = 0;
    bool audio_undecodable = false;   /* RV-318 */
    char audio_codec[48] = "";
    if (has_audio) {
        IMFSourceReader_SetStreamSelection(reader, audio_stream, TRUE);
        UINT32 rate = 0, channels = 0;
        bool decodable = mf_negotiate_audio(reader, audio_stream, &rate, &channels);
        audio_rate = rate;
        audio_channels = channels;
        audio_undecodable = !decodable;
        IMFMediaType *native = NULL;
        if (SUCCEEDED(IMFSourceReader_GetNativeMediaType(reader, audio_stream, 0, &native)) && native) {
            GUID sub;
            if (!decodable && SUCCEEDED(IMFMediaType_GetGUID(native, &MF_MT_SUBTYPE, &sub))) {
                /* RV-318: named for the notice; a tag the table does not know by its number */
                const char *words = mf_codec_words(&sub);
                if (words) rubraview_fmt(audio_codec, sizeof audio_codec, "{}", PROVEN_ARG(words));
                else if ((uint32_t)sub.Data1 <= 0xFFFF) rubraview_fmt(audio_codec, sizeof audio_codec, "format tag 0x{:04X}", PROVEN_ARG((unsigned)sub.Data1));
            }
            UINT32 hr_ = 0, hc_ = 0;
            IMFMediaType_GetUINT32(native, &MF_MT_AUDIO_SAMPLES_PER_SECOND, &hr_);
            IMFMediaType_GetUINT32(native, &MF_MT_AUDIO_NUM_CHANNELS, &hc_);
            m->header_rate = hr_;
            m->header_channels = hc_;
            IMFMediaType_Release(native);
        }
        m->heard_first_pts = -1.0;
        size_t capacity = (size_t)rate * channels * PCM_RING_SECONDS;
        if (decodable) {
            m->pcm_storage = m->sound_stuck ? NULL : (float*)rubraview_malloc_product(capacity, sizeof(float), 1);
            if (m->pcm_storage && rubraview_pcm_ring_init(&m->pcm, m->pcm_storage, capacity)) {
                m->audio = rubraview_pal_audio_open(rate, channels, &m->pcm);
            }
        }
        if (m->audio) {
            m->audio_stream = audio_stream;
            m->audio_rate = rate;
            m->audio_channels = channels;
            atomic_store_explicit(&m->played_rate, rate, memory_order_release);
            atomic_store_explicit(&m->played_channels, channels, memory_order_release);
        } else {
            /* No device, or a sound we cannot decode: the picture plays
               alone. A file that is only sound still "plays" — on the
               wall clock, silently — so its time and its end are right. */
            IMFSourceReader_SetStreamSelection(reader, audio_stream, FALSE);
            rubraview_free(m->pcm_storage);
            m->pcm_storage = NULL;
        }
    }

    double duration = 0.0;
    PROPVARIANT var;
    PropVariantInit(&var);
    if (SUCCEEDED(IMFSourceReader_GetPresentationAttribute(reader, (DWORD)MF_SOURCE_READER_MEDIASOURCE,
                                                           &MF_PD_DURATION, &var)) && var.vt == VT_UI8) {
        duration = (double)var.uhVal.QuadPart / 1e7;
    }
    PropVariantClear(&var);

    UINT32 rate_num = (UINT32)(frame_rate >> 32), rate_den = (UINT32)(frame_rate & 0xFFFFFFFFu);

    m->video_stream = video_stream;
    m->width = width;
    m->height = height;
    m->ok = true;
    /* What the file says about itself, a stream at a time. */
    rubraview_details_heading(&m->details, "Container");
    {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        if (SUCCEEDED(IMFSourceReader_GetPresentationAttribute(reader, (DWORD)MF_SOURCE_READER_MEDIASOURCE, &RV_MF_PD_MIME_TYPE, &pv)) &&
            pv.vt == VT_LPWSTR && pv.pwszVal) {
            char mime[96];
            if (WideCharToMultiByte(CP_UTF8, 0, pv.pwszVal, -1, mime, sizeof(mime), NULL, NULL) > 0) {
                rubraview_details_add(&m->details, "Kind", "{}", PROVEN_ARG(mime));
            }
        }
        PropVariantClear(&pv);
        static const struct { const GUID *key; const char *label; } RATES[] = {
            { &RV_MF_PD_VIDEO_ENCODING_BITRATE, "Picture bit rate" }, { &RV_MF_PD_AUDIO_ENCODING_BITRATE, "Sound bit rate" },
        };
        for (size_t i = 0; i < sizeof(RATES) / sizeof(RATES[0]); ++i) {
            PropVariantInit(&pv);
            if (SUCCEEDED(IMFSourceReader_GetPresentationAttribute(reader, (DWORD)MF_SOURCE_READER_MEDIASOURCE, RATES[i].key, &pv)) &&
                pv.vt == VT_UI4 && pv.ulVal) {
                char rate[48];
                rubraview_detail_bitrate(rate, sizeof(rate), (double)pv.ulVal);
                rubraview_details_add(&m->details, RATES[i].label, "{}", PROVEN_ARG(rate));
            }
            PropVariantClear(&pv);
        }
        DWORD count = 0;
        for (DWORD s = 0; s < STREAMS_MAX; ++s) {
            IMFMediaType *type = NULL;
            hr = IMFSourceReader_GetNativeMediaType(reader, s, 0, &type);
            if (hr == (HRESULT)MF_E_INVALIDSTREAMNUMBER) break;
            count++;
            if (type) IMFMediaType_Release(type);
        }
        rubraview_details_add(&m->details, "Streams", "{}", PROVEN_ARG((unsigned)count));
        for (DWORD s = 0; s < count; ++s) {
            IMFMediaType *type = NULL;
            if (FAILED(IMFSourceReader_GetNativeMediaType(reader, s, 0, &type)) || !type) continue;
            mf_detail_stream(m, reader, s, type, s == video_stream || s == m->audio_stream, duration);
            if (s == m->audio_stream && audio_rate) {
                rubraview_details_add(&m->details, "Decoded as", "{} Hz, {} channel{}, 32-bit float", PROVEN_ARG((unsigned)audio_rate),
                                      PROVEN_ARG((unsigned)audio_channels), PROVEN_ARG(audio_channels == 1 ? "" : "s"));
            }
            if (s == video_stream) {
                rubraview_details_add(&m->details, "Decoded as", "{} x {}, 32-bit BGRA", PROVEN_ARG((int)width), PROVEN_ARG((int)height));
            }
            IMFMediaType_Release(type);
        }
    }

    m->failure = RUBRAVIEW_MEDIA_OPENED;
    m->info = (rubraview_media_info_t){
        .backend = RUBRAVIEW_BACKEND_MEDIA_FOUNDATION,
        .duration_seconds = duration,
        .frame_rate = rate_den ? (double)rate_num / (double)rate_den : 0.0,
        .width = width,
        .height = height,
        .has_video = video_stream != NO_STREAM,
        .has_audio = has_audio,
        .audio_output = m->audio != NULL,
        .video_fourcc = fourcc,
        .audio_sample_rate = audio_rate,
        .audio_channels = audio_channels,
        .bitrate_kbps = 0,   /* the window works it out from the size and the duration */
        .hdr_transfer = m->hdr_transfer,
        .audio_undecodable = has_audio && m->audio == NULL && audio_undecodable,
    };
    proven_sys_mem_copy(m->info.audio_codec, audio_codec, sizeof audio_codec);
    *out_reader = reader;
    return true;
}

/* Copies one decoded sample into a slot, top row first. */
static bool copy_sample(mf_media_t *m, IMFSample *sample, uint8_t *dst) {
    IMFMediaBuffer *buffer = NULL;
    if (FAILED(IMFSample_ConvertToContiguousBuffer(sample, &buffer)) || !buffer) return false;

    const size_t row = (size_t)m->width * 4u;
    bool ok = false;

    IMF2DBuffer *two_d = NULL;
    if (SUCCEEDED(IMFMediaBuffer_QueryInterface(buffer, &IID_IMF2DBuffer, (void**)&two_d)) && two_d) {
        /* Lock2D hands over the first row and the pitch between rows,
           negative for a bottom-up image — the case that is otherwise
           easy to get upside down. */
        BYTE *scan0 = NULL;
        LONG pitch = 0;
        /* RV-411 (RFC-0017 F-9): a film whose picture shrinks on the way hands over a smaller buffer than the size it
           opened with; its picture is left out rather than read past its end. */
        DWORD whole = 0;
        bool known = SUCCEEDED(IMF2DBuffer_GetContiguousLength(two_d, &whole));
        if (SUCCEEDED(IMF2DBuffer_Lock2D(two_d, &scan0, &pitch)) && scan0) {
            size_t step = pitch < 0 ? (size_t)-(ptrdiff_t)pitch : (size_t)pitch;
            if (step >= row && (!known || (uint64_t)whole >= (uint64_t)row * (uint64_t)m->height)) {
                for (int32_t y = 0; y < m->height; ++y) {
                    proven_sys_mem_copy(dst + (size_t)y * row, scan0 + (ptrdiff_t)y * pitch, row);
                }
                ok = true;
            }
            IMF2DBuffer_Unlock2D(two_d);
        }
        IMF2DBuffer_Release(two_d);
    } else {
        BYTE *data = NULL;
        DWORD max_len = 0, cur_len = 0;
        if (SUCCEEDED(IMFMediaBuffer_Lock(buffer, &data, &max_len, &cur_len)) && data) {
            LONG stride = m->default_stride != 0 ? m->default_stride : (LONG)row;
            size_t abs_stride = (size_t)(stride < 0 ? -stride : stride);
            if (abs_stride >= row && (size_t)cur_len >= abs_stride * (size_t)m->height) {
                for (int32_t y = 0; y < m->height; ++y) {
                    int32_t src_y = stride < 0 ? (m->height - 1 - y) : y;
                    proven_sys_mem_copy(dst + (size_t)y * row, data + (size_t)src_y * abs_stride, row);
                }
                ok = true;
            }
            IMFMediaBuffer_Unlock(buffer);
        }
    }
    IMFMediaBuffer_Release(buffer);
    return ok;
}

/* RV-062: a picture decoded on the card goes into the slot's own texture
   there, and the sample goes straight back to the decoder (holding it
   would starve the decoder's small pool of surfaces). A texture in some
   other format is read back into the slot's pixels instead. */
static bool store_gpu_picture(mf_media_t *m, media_slot_t *slot, ID3D11Texture2D *source, UINT subresource) {
    ID3D11Device *device = (ID3D11Device*)m->gpu.device;
    D3D11_TEXTURE2D_DESC desc;
    ID3D11Texture2D_GetDesc(source, &desc);
    if ((int32_t)desc.Width < m->width || (int32_t)desc.Height < m->height) return false;
    ID3D11DeviceContext *context = NULL;
    ID3D11Device_GetImmediateContext(device, &context);
    if (!context) return false;
    D3D11_BOX box = { .left = 0, .top = 0, .front = 0, .right = (UINT)m->width, .bottom = (UINT)m->height, .back = 1 };
    bool ok = false;
    if (desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM) {
        if (!slot->texture) {
            /* Shared: the renderer draws with a device of its own and opens
               this one by its handle; the keyed mutex orders the two. */
            D3D11_TEXTURE2D_DESC own = {
                .Width = (UINT)m->width, .Height = (UINT)m->height, .MipLevels = 1, .ArraySize = 1,
                .Format = DXGI_FORMAT_B8G8R8A8_UNORM, .SampleDesc = { .Count = 1, .Quality = 0 },
                .Usage = D3D11_USAGE_DEFAULT, .BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET,
                .MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX,
            };
            if (FAILED(ID3D11Device_CreateTexture2D(device, &own, NULL, &slot->texture))) slot->texture = NULL;
            if (slot->texture &&
                FAILED(ID3D11Texture2D_QueryInterface(slot->texture, &RV_IID_IDXGIKeyedMutex, (void**)&slot->mutex))) {
                slot->mutex = NULL;
            }
        }
        if (slot->texture && slot->mutex && IDXGIKeyedMutex_AcquireSync(slot->mutex, 0, 500) == S_OK) {
            ID3D11DeviceContext_CopySubresourceRegion(context, (ID3D11Resource*)slot->texture, 0, 0, 0, 0,
                                                      (ID3D11Resource*)source, subresource, &box);
            IDXGIKeyedMutex_ReleaseSync(slot->mutex, 0);
            slot->on_gpu = true;
            ok = true;
        }
    } else if (desc.Format == DXGI_FORMAT_B8G8R8X8_UNORM) {
        D3D11_TEXTURE2D_DESC staging = {
            .Width = (UINT)m->width, .Height = (UINT)m->height, .MipLevels = 1, .ArraySize = 1,
            .Format = desc.Format, .SampleDesc = { .Count = 1, .Quality = 0 },
            .Usage = D3D11_USAGE_STAGING, .CPUAccessFlags = D3D11_CPU_ACCESS_READ,
        };
        ID3D11Texture2D *copy = NULL;
        if (SUCCEEDED(ID3D11Device_CreateTexture2D(device, &staging, NULL, &copy)) && copy) {
            ID3D11DeviceContext_CopySubresourceRegion(context, (ID3D11Resource*)copy, 0, 0, 0, 0,
                                                      (ID3D11Resource*)source, subresource, &box);
            D3D11_MAPPED_SUBRESOURCE mapped;
            if (SUCCEEDED(ID3D11DeviceContext_Map(context, (ID3D11Resource*)copy, 0, D3D11_MAP_READ, 0, &mapped))) {
                const size_t row = (size_t)m->width * 4u;
                for (int32_t y = 0; y < m->height; ++y) {
                    proven_sys_mem_copy(slot->pixels + (size_t)y * row, (const uint8_t*)mapped.pData + (size_t)y * mapped.RowPitch, row);
                }
                ID3D11DeviceContext_Unmap(context, (ID3D11Resource*)copy, 0);
                slot->on_gpu = false;
                ok = true;
            }
            ID3D11Texture2D_Release(copy);
        }
    }
    ID3D11DeviceContext_Release(context);
    return ok;
}

static bool store_picture(mf_media_t *m, IMFSample *sample, media_slot_t *slot) {
    if (m->gpu_active) {
        IMFMediaBuffer *buffer = NULL;
        if (SUCCEEDED(IMFSample_GetBufferByIndex(sample, 0, &buffer)) && buffer) {
            IMFDXGIBuffer *dxgi = NULL;
            bool on_card = SUCCEEDED(IMFMediaBuffer_QueryInterface(buffer, &RV_IID_IMFDXGIBuffer, (void**)&dxgi)) && dxgi;
            bool ok = false;
            if (on_card) {
                ID3D11Texture2D *source = NULL;
                UINT subresource = 0;
                ok = SUCCEEDED(IMFDXGIBuffer_GetResource(dxgi, &RV_IID_ID3D11Texture2D, (void**)&source)) && source &&
                     SUCCEEDED(IMFDXGIBuffer_GetSubresourceIndex(dxgi, &subresource)) &&
                     store_gpu_picture(m, slot, source, subresource);
                if (source) ID3D11Texture2D_Release(source);
                IMFDXGIBuffer_Release(dxgi);
            }
            IMFMediaBuffer_Release(buffer);
            if (on_card) return ok;
        }
    }
    slot->on_gpu = false;
    return copy_sample(m, sample, slot->pixels);
}

/* Writes decoded samples to the ring, waiting for room. A seek or quit
   makes the rest unwanted, so it stops there. */
static void push_audio(mf_media_t *m, const float *data, size_t count, uint64_t generation) {
    while (count > 0) {
        size_t n = rubraview_pcm_ring_write(&m->pcm, data, count);
        data += n;
        count -= n;
        if (count == 0) break;
        if (atomic_load_explicit(&m->quit, memory_order_acquire) ||
            atomic_load_explicit(&m->seek_generation, memory_order_acquire) != generation) return;
        rubraview_pal_time_wait_room(m->room, 50, 2);   /* RV-274: until the sound thread reads */
    }
}

/* One decoded audio sample into the ring. After a seek, packets wholly
   before the target are dropped and the one that straddles it is cut, so
   the sound starts where the picture does. */
static bool mf_reopen_audio(mf_media_t *m, UINT32 rate, UINT32 channels);

/* 1.25.1: Windows' AAC decoder names 44100 Hz stereo for some AAC-LC at 22050 Hz mono and hands over fewer
   samples than that a second; played at what it named, the sound ran fast and high. The samples of the first
   second are counted against their times; when they disagree with the device by more than a tenth, the
   device is opened again at the format they fit — the header's when it fits, else the same channels at the
   rate counted. */
static void audio_count_check(mf_media_t *m, double pts, size_t floats) {
    if (m->heard_checked || m->audio_channels == 0) return;
    double span = pts - m->heard_first_pts;
    if (m->heard_first_pts < 0.0 || span < 0.0 || span > 5.0) {   /* the first, or a seek: counted from here */
        m->heard_first_pts = pts;
        m->heard_frames = floats / m->audio_channels;
        return;
    }
    if (span < 1.0) { m->heard_frames += floats / m->audio_channels; return; }
    m->heard_checked = true;
    double per_second = (double)m->heard_frames * (double)m->audio_channels / span;   /* floats a second */
    UINT32 rate = 0, channels = 0;
    if (!rubraview_audio_count_fix(per_second, m->audio_rate, m->audio_channels, m->header_rate, m->header_channels,
                                   &rate, &channels)) return;
    if (mf_reopen_audio(m, rate, channels)) {
        m->heard_checked = true;   /* the reopen counts afresh; this one is settled */
        rubraview_pal_audio_flush(m->audio, pts);
        atomic_store_explicit(&m->heard_corrected, rate, memory_order_release);
    }
}

static void deliver_audio(mf_media_t *m, IMFSample *sample, double pts, double *skip_until,
                          uint64_t generation, double base, bool *begun) {
    IMFMediaBuffer *buffer = NULL;
    if (FAILED(IMFSample_ConvertToContiguousBuffer(sample, &buffer)) || !buffer) return;
    BYTE *data = NULL;
    DWORD max_len = 0, len = 0;
    if (SUCCEEDED(IMFMediaBuffer_Lock(buffer, &data, &max_len, &len)) && data) {
        audio_count_check(m, pts, len / sizeof(float));
        if (!m->audio) { IMFMediaBuffer_Unlock(buffer); IMFMediaBuffer_Release(buffer); return; }
        size_t frames = len / ((size_t)m->audio_channels * sizeof(float));
        size_t skip = 0;
        if (*skip_until >= 0.0) {
            double end = pts + (double)frames / (double)m->audio_rate;
            if (end <= *skip_until + 1e-4) {
                skip = frames;
            } else {
                if (pts < *skip_until) skip = (size_t)((*skip_until - pts) * (double)m->audio_rate);
                *skip_until = -1.0;
            }
        }
        if (skip < frames && !*begun) {
            /* RV-111: the first sound after opening or a seek is not
               always where it was asked for — a rewind of an MKV lands on
               its first picture, 30 s in for one with that much sound
               before it. The heard position counted from where it was
               asked for, the pictures waited for a time the clock never
               reached, and the film stood still. */
            double starts = pts + (double)skip / (double)m->audio_rate;
            *begun = true;
            if (starts - base > 0.05 || base - starts > 0.05) rubraview_pal_audio_flush(m->audio, starts);
        }
        if (skip < frames) {
            push_audio(m, (const float*)(const void*)data + skip * m->audio_channels,
                       (frames - skip) * m->audio_channels, generation);
        }
        IMFMediaBuffer_Unlock(buffer);
    }
    IMFMediaBuffer_Release(buffer);
}

/* The sound comes at another rate or in another number of channels: a
   different device format and a different ring size. The new device is
   put in the state the caller asked of the old one. On the decode thread. */
static bool mf_reopen_audio(mf_media_t *m, UINT32 rate, UINT32 channels) {
    AcquireSRWLockExclusive(&m->audio_lock);
    if (!rubraview_pal_audio_close(m->audio)) {   /* its ring is not ours to make anew */
        m->audio = NULL;
        m->pcm_storage = NULL;
        m->sound_stuck = true;
        m->audio_stream = NO_STREAM;
        ReleaseSRWLockExclusive(&m->audio_lock);
        return false;
    }
    m->audio = NULL;
    rubraview_free(m->pcm_storage);
    size_t capacity = (size_t)rate * channels * PCM_RING_SECONDS;
    m->pcm_storage = m->sound_stuck ? NULL : (float*)rubraview_malloc_product(capacity, sizeof(float), 1);
    if (m->pcm_storage && rubraview_pcm_ring_init(&m->pcm, m->pcm_storage, capacity)) {
        m->audio = rubraview_pal_audio_open(rate, channels, &m->pcm);
    }
    if (!m->audio) {
        rubraview_free(m->pcm_storage);
        m->pcm_storage = NULL;
        m->audio_stream = NO_STREAM;
        ReleaseSRWLockExclusive(&m->audio_lock);
        return false;
    }
    m->audio_rate = rate;
    m->audio_channels = channels;
    m->heard_checked = false;   /* 1.25.1: a new format, counted again */
    m->heard_first_pts = -1.0;
    atomic_store_explicit(&m->played_rate, rate, memory_order_release);
    atomic_store_explicit(&m->played_channels, channels, memory_order_release);
    rubraview_pal_audio_set_gain(m->audio, (double)atomic_load_explicit(&m->audio_gain_millionths, memory_order_acquire) / 1e6);
    rubraview_pal_audio_set_playing(m->audio, atomic_load_explicit(&m->audio_playing, memory_order_acquire));
    ReleaseSRWLockExclusive(&m->audio_lock);
    return true;
}

/* The decoder found out, from the sound itself, that it is not what the
   file's header said — HE-AAC written as its 24 kHz core and decoded at
   48 kHz, or one channel that turns out to be two. Played on at the old
   format it is heard at the wrong speed (owner, 2026-10-11: "음성이
   제대로 제 속도로 나오지 않는"). The device is opened again at the new
   one, its position starting where this sample is. */
static void mf_audio_type_changed(mf_media_t *m, IMFSourceReader *reader, bool native, double pts) {
    UINT32 rate = 0, channels = 0;
    bool known = false;
    if (native) {
        known = mf_negotiate_audio(reader, m->audio_stream, &rate, &channels);
    } else {
        IMFMediaType *current = NULL;
        if (SUCCEEDED(IMFSourceReader_GetCurrentMediaType(reader, m->audio_stream, &current)) && current) {
            IMFMediaType_GetUINT32(current, &MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
            IMFMediaType_GetUINT32(current, &MF_MT_AUDIO_NUM_CHANNELS, &channels);
            IMFMediaType_Release(current);
        }
        known = rate > 0 && channels > 0 && channels <= 8;
    }
    if (!known) { m->audio_stream = NO_STREAM; return; }   /* samples of an unknown shape are not played */
    if (rate == m->audio_rate && channels == m->audio_channels) return;
    if (mf_reopen_audio(m, rate, channels)) rubraview_pal_audio_flush(m->audio, pts);
}

/* §3.16.2, on the decode thread: stop reading one sound track and start
   reading another. The caller seeks straight afterwards, which is what
   empties what the old track had already handed to the device. */
static bool mf_apply_audio_switch(mf_media_t *m, IMFSourceReader *reader, DWORD wanted) {
    DWORD previous = m->audio_stream;
    if (wanted == previous) return false;

    IMFSourceReader_SetStreamSelection(reader, previous, FALSE);
    IMFSourceReader_SetStreamSelection(reader, wanted, TRUE);
    UINT32 rate = 0, channels = 0;
    if (!mf_negotiate_audio(reader, wanted, &rate, &channels)) {
        /* Put the old one back — a track that cannot be decoded must not
           cost the sound that was playing. */
        IMFSourceReader_SetStreamSelection(reader, wanted, FALSE);
        IMFSourceReader_SetStreamSelection(reader, previous, TRUE);
        mf_negotiate_audio(reader, previous, &rate, &channels);
        return false;
    }

    m->audio_stream = wanted;
    if ((rate != m->audio_rate || channels != m->audio_channels) && !mf_reopen_audio(m, rate, channels)) return false;
    for (size_t i = 0; i < m->tracks.count; ++i) {
        if (m->tracks.tracks[i].kind == RUBRAVIEW_TRACK_AUDIO &&
            m->tracks.tracks[i].stream_index == (int32_t)wanted) {
            m->tracks.current_audio = (int32_t)i;
        }
    }
    return true;
}

/* RV-261: the first keyframe at or after `target` (100 ns), found by moving the reader and decoding only the picture
   it lands on: further on each time, by 1, 2, 4 ... s, until it lands at or past the target. None found (the end
   of the film): the target itself, which lands on the keyframe before it. */
static LONGLONG mf_keyframe_after(mf_media_t *m, IMFSourceReader *reader, LONGLONG target) {
    LONGLONG at = target, step = 10000000;
    for (int tries = 0; tries < 6; ++tries) {
        PROPVARIANT position;
        PropVariantInit(&position);
        position.vt = VT_I8;
        position.hVal.QuadPart = at;
        if (FAILED(IMFSourceReader_SetCurrentPosition(reader, &GUID_NULL, &position))) break;
        LONGLONG landed = -1;
        for (int reads = 0; reads < 64 && landed < 0; ++reads) {
            DWORD actual = 0, flags = 0;
            LONGLONG timestamp = 0;
            IMFSample *sample = NULL;
            HRESULT hr = IMFSourceReader_ReadSample(reader, m->video_stream, 0, &actual, &flags, &timestamp, &sample);
            if (sample) { landed = timestamp; IMFSample_Release(sample); }
            if (FAILED(hr) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM))) break;
        }
        if (landed < 0) break;
        if (landed >= target - 10000) return landed;
        at = (at > landed ? at : landed) + step;
        step *= 2;
    }
    return target;
}

static void decode_loop(mf_media_t *m, IMFSourceReader *reader) {
    uint64_t generation = atomic_load_explicit(&m->seek_generation, memory_order_acquire);
    double skip_video = -1.0, skip_audio = -1.0;
    uint32_t skipped = 0;   /* RV-261: pictures decoded and passed over since the seek */
    bool landing = false;   /* RV-261: a keyframe seek waits for its first picture to say where the sound starts */
    rubraview_rate_meter_t rate_meter = {0};
    double audio_base = 0.0;      /* where the heard position was told to start */
    bool audio_begun = false;     /* its first sound has come */
    const bool want_video = m->video_stream != NO_STREAM;
    bool video_done = false, audio_done = false, ended = false;

    while (!atomic_load_explicit(&m->quit, memory_order_acquire)) {
        /* §3.16.2: another sound track was asked for. Reading it is this
           thread's business, so the request waits here for it. */
        int32_t asked = atomic_exchange_explicit(&m->pending_audio_stream, -1, memory_order_acq_rel);
        if (asked >= 0) {
            if (mf_apply_audio_switch(m, reader, (DWORD)asked)) audio_done = false;
        }
        const bool want_audio = m->audio_stream != NO_STREAM;
        uint64_t limit = atomic_exchange_explicit(&m->read_limit, 0, memory_order_acq_rel);   /* RV-261 */
        if (limit && m->film) rubraview_pal_filmcache_read_limit(m->film, limit);

        uint64_t wanted = atomic_load_explicit(&m->seek_generation, memory_order_acquire);
        if (wanted != generation) {
            generation = wanted;
            int64_t target = atomic_load_explicit(&m->seek_target_100ns, memory_order_relaxed);
            /* Empty the sound first: this thread is not writing while the
               output thread discards, so nothing new is lost. */
            if (m->audio) rubraview_pal_audio_flush(m->audio, (double)target / 1e7);
            PROPVARIANT position;
            PropVariantInit(&position);
            position.vt = VT_I8;
            position.hVal.QuadPart = target;
            /* The reader lands on the keyframe before the target; what lies
               between is decoded and skipped below. */
            int32_t mode = atomic_load_explicit(&m->seek_mode, memory_order_relaxed);
            if (!want_video) mode = RUBRAVIEW_SEEK_EXACT;   /* sound alone has no keyframes */
            rubraview_pal_media_log("mf: seek to {:.3} s taken{}", PROVEN_ARG((double)target / 1e7),
                                    PROVEN_ARG(mode == RUBRAVIEW_SEEK_EXACT ? "" : mode == RUBRAVIEW_SEEK_KEY_BACK ? ", to the keyframe before" : ", to the keyframe after"));
            if (mode == RUBRAVIEW_SEEK_KEY_FORWARD) position.hVal.QuadPart = mf_keyframe_after(m, reader, target);
            IMFSourceReader_SetCurrentPosition(reader, &GUID_NULL, &position);
            rubraview_pal_media_log("mf: reader moved");
            skip_video = skip_audio = (double)target / 1e7;
            skipped = 0;
            landing = mode != RUBRAVIEW_SEEK_EXACT;
            if (landing) {
                skip_video = -1.0;   /* the first picture is where it lands */
                skip_audio = 1e18;   /* no sound until then */
            }
            audio_base = (double)target / 1e7;
            audio_begun = false;
            video_done = audio_done = ended = false;
        }
        if (ended || (!want_video && !want_audio)) { rubraview_pal_time_wait_room(m->room, 100, 5); continue; }   /* RV-274 */

        /* Read only what there is room for. With the picture's ring full
           the sound is still read, and the other way round — otherwise a
           full picture ring waiting on a sound clock that has run dry
           would wait for ever. */
        /* A stream is read only when it is wanted, not finished, and has
           room. "Not wanted" must never count as room: a film whose sound
           is not played (no device, as on the VM) asked for its missing
           audio stream as soon as the picture ring filled, Media
           Foundation refused, and playback stopped at the fourth frame. */
        size_t slot = 0;
        bool video_can = want_video && !video_done && rubraview_spsc_acquire_write(&m->ring, &slot);
        bool audio_can = want_audio && !audio_done &&
                         rubraview_pcm_ring_space(&m->pcm) >= AUDIO_ROOM_SAMPLES;
        if (!video_can && !audio_can) { rubraview_pal_time_wait_room(m->room, 50, 2); continue; }   /* RV-274: until room is made */
        /* RV-393: during exact video seek catch-up, read only video until target frame lands. */
        DWORD which = (skip_video >= 0.0 && video_can) ? m->video_stream
                    : (video_can && audio_can) ? (DWORD)MF_SOURCE_READER_ANY_STREAM
                    : video_can ? m->video_stream : m->audio_stream;

        DWORD actual = 0, flags = 0;
        LONGLONG timestamp = 0;
        IMFSample *sample = NULL;
        HRESULT hr = IMFSourceReader_ReadSample(reader, which, 0, &actual, &flags, &timestamp, &sample);
        if (atomic_load_explicit(&m->seek_generation, memory_order_acquire) != generation) {
            if (sample) IMFSample_Release(sample);
            continue;
        }
        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ERROR)) {
            if (sample) IMFSample_Release(sample);
            video_done = audio_done = true;
        } else {
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
                if (actual == m->video_stream) video_done = true;
                if (actual == m->audio_stream) audio_done = true;
            }
            if (want_audio && actual == m->audio_stream &&
                (flags & (MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED | MF_SOURCE_READERF_NATIVEMEDIATYPECHANGED))) {
                mf_audio_type_changed(m, reader, (flags & MF_SOURCE_READERF_NATIVEMEDIATYPECHANGED) != 0,
                                      (double)timestamp / 1e7);
            }
            if (sample) {
                double pts = (double)timestamp / 1e7;
                if (video_can && actual == m->video_stream) {
                    LONGLONG duration = 0;
                    IMFSample_GetSampleDuration(sample, &duration);
                    double frame_duration = (double)duration / 1e7;
                    /* Skip frames that end at or before the target; the
                       0.1 ms of slack is for a target on a frame boundary,
                       where pts + duration lands a hair above it (seen on
                       the VM: 0.083 s + 5 s stopped at 5.042, not 5.083). */
                    bool before = skip_video >= 0.0 &&
                        pts + (frame_duration > 0.0 ? frame_duration : 1e-3) <= skip_video + 1e-4;
                    if (landing) {
                        /* RV-261: a keyframe seek has landed: the sound starts where the picture does. */
                        landing = false;
                        skip_audio = pts;
                        audio_base = pts;
                        if (m->audio) rubraview_pal_audio_flush(m->audio, pts);
                        rubraview_pal_media_log("mf: landed on the keyframe at {:.3} s", PROVEN_ARG(pts));
                    }
                    if (before) ++skipped;
                    /* RV-261: the first picture after a seek that is still short of the target is shown at once,
                       marked as a preview; the ones after it are passed over until the target. */
                    if (before && skipped == 1 && store_picture(m, sample, &m->slots[slot])) {
                        m->slots[slot].pts = pts;
                        m->slots[slot].duration = frame_duration;
                        m->slots[slot].generation = generation;
                        m->slots[slot].preview = true;
                        rubraview_spsc_commit_write(&m->ring);
                        rubraview_pal_media_log("mf: keyframe at {:.3} s shown ahead of {:.3} s", PROVEN_ARG(pts), PROVEN_ARG(skip_video));
                    }
                    if (!before) {
                        if (skip_video >= 0.0) rubraview_pal_media_log("mf: picture at {:.3} s decoded after the seek, {} passed over", PROVEN_ARG(pts), PROVEN_ARG(skipped));
                        skip_video = -1.0;
                        double measured = 0.0;
                        if (rubraview_rate_meter_add(&rate_meter, pts, &measured) && measured > 0.5 && measured < 1000.0) {
                            atomic_store_explicit(&m->measured_millihertz, (uint32_t)(measured * 1000.0 + 0.5), memory_order_release);
                        }
                        if (store_picture(m, sample, &m->slots[slot])) {
                            m->slots[slot].pts = pts;
                            m->slots[slot].duration = frame_duration;
                            m->slots[slot].generation = generation;
                            m->slots[slot].preview = false;
                            rubraview_spsc_commit_write(&m->ring);   /* publishes the pixels above */
                        }
                    }
                } else if (want_audio && actual == m->audio_stream && m->audio) {
                    deliver_audio(m, sample, pts, &skip_audio, generation, audio_base, &audio_begun);
                }
                IMFSample_Release(sample);
            }
        }

        if ((!want_video || video_done) && (!want_audio || audio_done)) {
            atomic_store_explicit(&m->end_generation, generation, memory_order_release);
            ended = true;
        }
    }
}

static bool gpu_wanted(const mf_media_t *m) {
    return g_mf.create_dxgi_manager &&
           rubraview_media_gpu_attach(m->gpu.mode, m->gpu.device != NULL, m->gpu.decoder_profiles);
}

static bool make_manager(mf_media_t *m) {
    UINT token = 0;
    if (FAILED(g_mf.create_dxgi_manager(&token, &m->manager)) || !m->manager) { m->manager = NULL; return false; }
    if (FAILED(IMFDXGIDeviceManager_ResetDevice(m->manager, (IUnknown*)m->gpu.device, token))) {
        IMFDXGIDeviceManager_Release(m->manager);
        m->manager = NULL;
        return false;
    }
    return true;
}

/* Whatever a failed open_reader left behind, so it can be tried again. */
static void undo_open(mf_media_t *m) {
    if (!rubraview_pal_audio_close(m->audio)) m->sound_stuck = true;
    else rubraview_free(m->pcm_storage);
    m->audio = NULL;
    m->pcm_storage = NULL;
    for (int i = 0; i < SLOT_COUNT; ++i) {
        rubraview_free(m->slots[i].pixels);
        m->slots[i].pixels = NULL;
    }
    m->video_stream = NO_STREAM;
    m->audio_stream = NO_STREAM;
    m->ok = false;
    m->failure = RUBRAVIEW_MEDIA_FAIL_FILE;
}

/* Reads until the first picture comes out, then goes back to the start.
   `refused` is set when the reader itself gave up — an error, or the
   picture's end with none shown — and not merely when 200 samples of
   sound came first. `rewound` is set when the reader is back at the
   start: not when the first picture lies later than a second in, or was
   not reached — a rewind lands on the first picture (an MKV's), and the
   sound before it would be lost (RV-111). The caller opens it again. */
#define FIRST_PICTURE_NEAR_100NS 10000000
static bool first_picture_arrives_now(mf_media_t *m, IMFSourceReader *reader, bool *refused, bool *rewound);
static bool first_picture_arrives(mf_media_t *m, IMFSourceReader *reader, bool *refused, bool *rewound) {
    bool arrives = first_picture_arrives_now(m, reader, refused, rewound);
    rubraview_pal_media_log("mf: first picture {}{}", PROVEN_ARG(arrives ? "arrived" : "did not arrive"),
                            PROVEN_ARG(arrives && !*rewound ? ", late: the reader opens again" : ""));
    return arrives;
}

static bool first_picture_arrives_now(mf_media_t *m, IMFSourceReader *reader, bool *refused, bool *rewound) {
    *refused = true;
    *rewound = false;
    for (int i = 0; i < 200; ++i) {
        DWORD actual = 0, flags = 0;
        LONGLONG timestamp = 0;
        IMFSample *sample = NULL;
        HRESULT hr = IMFSourceReader_ReadSample(reader, (DWORD)MF_SOURCE_READER_ANY_STREAM, 0, &actual, &flags,
                                                &timestamp, &sample);
        bool picture = sample && actual == m->video_stream;
        if (sample) IMFSample_Release(sample);
        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ERROR)) return false;
        if (picture) {
            if (timestamp <= FIRST_PICTURE_NEAR_100NS) {
                PROPVARIANT start;
                PropVariantInit(&start);
                start.vt = VT_I8;
                start.hVal.QuadPart = 0;
                *rewound = SUCCEEDED(IMFSourceReader_SetCurrentPosition(reader, &GUID_NULL, &start));
            }
            return true;
        }
        if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) && actual == m->video_stream) return false;
    }
    *refused = false;
    return false;
}

static void mf_let_go(mf_media_t *media);

static DWORD WINAPI decode_thread(LPVOID arg) {
    mf_media_t *m = (mf_media_t*)arg;

    bool com = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED));
    bool mf = SUCCEEDED(g_mf.startup(MF_VERSION, MFSTARTUP_LITE));

    IMFSourceReader *reader = NULL;
    bool opened = false;
    /* RV-062: the card, where it was offered and it has decoders (or the
       diagnostic mode says to try anyway). If the reader will not open
       with it, or no picture comes out of it (T065 on the VM: a card with
       no decoders stops the decode), the film opens again without it. */
    bool wanted_gpu = mf && gpu_wanted(m), tried_gpu = false;
    if (wanted_gpu && make_manager(m)) {
        tried_gpu = true;
        opened = open_reader(m, &reader, true);
        bool refused = false, rewound = false;
        if (opened && m->video_stream != NO_STREAM) {
            bool arrives = first_picture_arrives(m, reader, &refused, &rewound);
            if (!arrives || !rewound) {
                IMFSourceReader_Release(reader);
                reader = NULL;
                undo_open(m);
                opened = arrives && open_reader(m, &reader, true);   /* a late first picture: from the start again */
            }
        }
        if (opened) {
            m->gpu_active = m->video_stream != NO_STREAM;
            m->info.hardware_decode = m->gpu_active;
        } else {
            undo_open(m);
            IMFDXGIDeviceManager_Release(m->manager);
            m->manager = NULL;
        }
    }
    if (mf && !opened) {
        opened = open_reader(m, &reader, false);
        /* RV-110: a film whose kind Windows names but cannot decode (VP9
           4:4:4) opened, played its sound and stayed black without a word.
           No picture out of the reader is a codec that is missing, said so
           — and the caller goes on to FFmpeg when it is there. */
        bool refused = false, rewound = false;
        if (opened && m->video_stream != NO_STREAM) {
            bool arrives = first_picture_arrives(m, reader, &refused, &rewound);
            if (!arrives && refused) {
                IMFSourceReader_Release(reader);
                reader = NULL;
                undo_open(m);
                rubraview_fmt(m->open_why, sizeof(m->open_why), "first video frame refused by decoder");
                fail(m, RUBRAVIEW_MEDIA_FAIL_CODEC);
                opened = false;
            } else if (!rewound) {
                /* Sound for a long while first, or a first picture far in:
                   read from the start by a reader that has read nothing. */
                IMFSourceReader_Release(reader);
                reader = NULL;
                undo_open(m);
                opened = open_reader(m, &reader, false);
            }
        }
    }
    if (!mf) {
        rubraview_fmt(m->open_why, sizeof(m->open_why), "MFStartup failed");
        fail(m, RUBRAVIEW_MEDIA_FAIL_FILE);
    }
    /* 1.25.1: the way to the screen, for the information window */
    if (opened && m->video_stream != NO_STREAM) {
        rubraview_media_info_t *in = &m->info;
        if (m->gpu_active) {
            rubraview_fmt(in->path_decoder, sizeof(in->path_decoder), "{}", PROVEN_ARG(N_("Media Foundation's decoder on the graphics card (DXVA, Direct3D 11)")));
            rubraview_fmt(in->path_colours, sizeof(in->path_colours), "{}", PROVEN_ARG(N_("Media Foundation's video processor, on the card, to BGRA")));
            rubraview_fmt(in->path_handover, sizeof(in->path_handover), "{}", PROVEN_ARG(N_("a shared texture (keyed mutex), copied on the card into the page's")));
        } else {
            rubraview_fmt(in->path_decoder, sizeof(in->path_decoder), "{}", PROVEN_ARG(N_("Media Foundation's decoder on the processor")));
            rubraview_fmt(in->path_colours, sizeof(in->path_colours), "{}", PROVEN_ARG(N_("Media Foundation's video processor, on the processor, to RGB32")));
            rubraview_fmt(in->path_handover, sizeof(in->path_handover), "{}", PROVEN_ARG(N_("pixels written into the page's texture, a picture at a time")));
            rubraview_fmt(in->path_why_software, sizeof(in->path_why_software), "{}",
                     PROVEN_ARG(m->gpu.mode <= 0 ? N_("GPU decoding is off (Settings > Video)")
                     : !m->gpu.device ? N_("no Direct3D 11 device for decoding was made")
                     : !wanted_gpu ? N_("the graphics card offers no video decoders")
                     : !tried_gpu ? N_("Media Foundation's device manager could not take the card")
                     : N_("the card could not decode this film; decoded on the processor instead")));
        }
    }
    SetEvent(m->opened);

    if (opened) decode_loop(m, reader);

    if (reader) IMFSourceReader_Release(reader);
    if (mf) g_mf.shutdown();
    if (com) CoUninitialize();
    mf_let_go(m);
    return 0;
}

/* RV-411 (RFC-0017 F-8): the last of the two that hold the film frees it. A thread kept inside Windows by a network
   place that does not answer goes on using all of this after the film was closed. */
static void mf_let_go(mf_media_t *media) {
    if (atomic_fetch_sub_explicit(&media->refs, 1, memory_order_acq_rel) != 1) return;
    if (media->opened) CloseHandle(media->opened);
    /* The output thread reads the PCM storage, so it goes before the storage does. */
    if (!rubraview_pal_audio_close(media->audio) || media->sound_stuck) return;
    rubraview_free(media->pcm_storage);
    if (media->room) CloseHandle(media->room);   /* after the sound thread, which sets it */
    for (int i = 0; i < SLOT_COUNT; ++i) {
        rubraview_free(media->slots[i].pixels);
        if (media->slots[i].mutex) IDXGIKeyedMutex_Release(media->slots[i].mutex);
        if (media->slots[i].texture) ID3D11Texture2D_Release(media->slots[i].texture);
    }
    if (media->manager) IMFDXGIDeviceManager_Release(media->manager);
    /* The decoder's device outlives a renderer rebuilt meanwhile: held here. */
    if (media->gpu.device) IUnknown_Release((IUnknown*)media->gpu.device);
    rubraview_free(media);
}

/* ---- caller's thread ---- */

static void mf_leave(mf_media_t *media, DWORD wait_ms) {
    atomic_store_explicit(&media->quit, true, memory_order_release);
    rubraview_pal_time_room_made(media->room);
    if (media->thread) {
        if (WaitForSingleObject(media->thread, wait_ms) != WAIT_OBJECT_0) rubraview_pal_media_log("mf: closed while its thread is still held");
        CloseHandle(media->thread);
    }
    mf_let_go(media);
}

static void mf_close(void *handle) {
    if (handle) mf_leave((mf_media_t*)handle, 10000);
}

static void *mf_open(proven_u8str_view_t path, rubraview_media_failure_t *out_failure, rubraview_media_info_t *out_info,
                     const rubraview_media_gpu_t *gpu) {
    *out_failure = RUBRAVIEW_MEDIA_FAIL_FILE;
    g_mf_open_why[0] = '\0';
    if (!mf_load()) {
        rubraview_fmt(g_mf_open_why, sizeof(g_mf_open_why), "Media Foundation DLLs unavailable");
        return NULL;
    }
    if (path.size == 0) {
        rubraview_fmt(g_mf_open_why, sizeof(g_mf_open_why), "path empty");
        return NULL;
    }

    mf_media_t *m = (mf_media_t*)rubraview_alloc_zero(1, sizeof(*m));
    if (m) InitializeSRWLock(&m->audio_lock);
    if (!m) return NULL;
    if (gpu) m->gpu = *gpu;
    if (m->gpu.device) IUnknown_AddRef((IUnknown*)m->gpu.device);

    if (!rubraview_pal_path_wide(path, m->path, MF_PATH)) {   /* RFC-0017 F-14: a long one in Windows' literal form */
        rubraview_fmt(g_mf_open_why, sizeof(g_mf_open_why), "path too long, or not UTF-8");
        rubraview_free(m);
        return NULL;
    }

    atomic_init(&m->quit, false);
    atomic_init(&m->seek_target_100ns, 0);
    atomic_init(&m->seek_mode, RUBRAVIEW_SEEK_EXACT);
    atomic_init(&m->seek_generation, 0);
    atomic_init(&m->end_generation, NO_GENERATION);
    atomic_init(&m->pending_audio_stream, -1);
    atomic_init(&m->audio_gain_millionths, 1000000);
    m->consumer_generation = 0;
    m->video_stream = NO_STREAM;
    m->audio_stream = NO_STREAM;
    rubraview_spsc_init(&m->ring, SLOT_COUNT);
    m->failure = RUBRAVIEW_MEDIA_FAIL_FILE;

    m->room = CreateEventW(NULL, FALSE, FALSE, NULL);   /* RV-274; none: the sleeps of before */
    m->pcm.room = m->room;
    m->opened = CreateEventW(NULL, TRUE, FALSE, NULL);
    atomic_init(&m->refs, 2);
    m->thread = m->opened ? CreateThread(NULL, 0, decode_thread, m, 0, NULL) : NULL;
    if (!m->thread) atomic_store_explicit(&m->refs, 1, memory_order_release);
    if (!m->thread || WaitForSingleObject(m->opened, OPEN_TIMEOUT_MS) != WAIT_OBJECT_0) {
        rubraview_fmt(g_mf_open_why, sizeof(g_mf_open_why), "{}", PROVEN_ARG(m->thread ? "Media Foundation open timed out (15 s)" : "decode thread could not be started"));
        mf_leave(m, 0);   /* 15 s were waited already */
        return NULL;
    }

    *out_failure = m->failure;
    if (!m->ok) {
        rubraview_fmt(g_mf_open_why, sizeof(g_mf_open_why), "{}", PROVEN_ARG(m->open_why[0] ? m->open_why : "Media Foundation failed"));
        mf_close(m);
        return NULL;
    }
    *out_info = m->info;
    atomic_store_explicit(&m->audio_playing, !m->gpu.start_paused, memory_order_release);   /* RV-402 */
    rubraview_pal_audio_set_playing(m->audio, !m->gpu.start_paused);   /* NULL-safe: no sound, nothing to start */
    return m;
}

static bool mf_peek_frame(void *handle, rubraview_video_frame_t *out_frame) {
    mf_media_t *media = (mf_media_t*)handle;
    if (!media || !out_frame) return false;
    for (;;) {
        size_t slot;
        if (!rubraview_spsc_peek_read(&media->ring, &slot)) return false;
        const media_slot_t *s = &media->slots[slot];
        if (s->generation != media->consumer_generation) {
            /* Decoded before the latest seek: nobody wants it now. */
            rubraview_spsc_release_read(&media->ring);
            rubraview_pal_time_room_made(media->room);
            continue;
        }
        *out_frame = (rubraview_video_frame_t){
            .pixels = s->on_gpu ? NULL : s->pixels,
            .gpu_texture = s->on_gpu ? (const void*)s->texture : NULL,
            .gpu_subresource = 0,
            .width = media->width,
            .height = media->height,
            .stride = media->width * 4,
            .pts = s->pts,
            .duration = s->duration,
            .preview = s->preview,
        };
        return true;
    }
}

static void mf_pop_frame(void *handle) {
    mf_media_t *media = (mf_media_t*)handle;
    if (!media) return;
    size_t slot;
    if (rubraview_spsc_peek_read(&media->ring, &slot)) rubraview_spsc_release_read(&media->ring);
    rubraview_pal_time_room_made(media->room);   /* RV-274 */
}

static size_t mf_frames_ready(void *handle) {
    mf_media_t *media = (mf_media_t*)handle;
    return media ? rubraview_spsc_count(&media->ring) : 0;
}

static void mf_seek(void *handle, double seconds, rubraview_seek_mode_t mode) {
    mf_media_t *media = (mf_media_t*)handle;
    if (!media) return;
    if (!(seconds > 0.0)) seconds = 0.0;
    atomic_store_explicit(&media->seek_target_100ns, (int64_t)llround(seconds * 1e7), memory_order_relaxed);
    atomic_store_explicit(&media->seek_mode, (int32_t)mode, memory_order_relaxed);
    /* The release on the generation is what carries the target with it. */
    media->consumer_generation =
        atomic_fetch_add_explicit(&media->seek_generation, 1, memory_order_release) + 1;
    rubraview_pal_time_room_made(media->room);
}

static void mf_read_limit(void *handle, uint64_t bytes) {
    mf_media_t *media = (mf_media_t*)handle;
    if (media && bytes) atomic_store_explicit(&media->read_limit, bytes, memory_order_release);   /* the decode thread applies it */
    if (media) rubraview_pal_time_room_made(media->room);
}

static bool mf_finished(void *handle) {
    mf_media_t *media = (mf_media_t*)handle;
    if (!media) return true;
    rubraview_video_frame_t frame;
    if (mf_peek_frame(media, &frame)) return false;
    if (atomic_load_explicit(&media->end_generation, memory_order_acquire) != media->consumer_generation) return false;
    AcquireSRWLockShared(&media->audio_lock);
    bool drained = rubraview_pal_audio_drained(media->audio);
    ReleaseSRWLockShared(&media->audio_lock);
    return drained;
}

static bool mf_sound_over(void *handle) {
    mf_media_t *media = (mf_media_t*)handle;
    if (!media || !media->audio) return false;
    /* Not the file's end: the decoder may be held up by pictures not yet
       due, and those come due only when the clock moves on. */
    AcquireSRWLockShared(&media->audio_lock);
    bool drained = rubraview_pal_audio_drained(media->audio);
    ReleaseSRWLockShared(&media->audio_lock);
    return drained;
}

static void mf_set_paused(void *handle, bool paused) {
    mf_media_t *media = (mf_media_t*)handle;
    if (!media) return;
    /* The wish is written inside the lock: a device opened meanwhile reads it after. */
    AcquireSRWLockShared(&media->audio_lock);
    atomic_store_explicit(&media->audio_playing, !paused, memory_order_release);
    rubraview_pal_audio_set_playing(media->audio, !paused);
    ReleaseSRWLockShared(&media->audio_lock);
    rubraview_pal_time_room_made(media->room);
}

static bool mf_audio_position(void *handle, double *out_position, double *out_wall) {
    mf_media_t *media = (mf_media_t*)handle;
    if (!media) return false;
    AcquireSRWLockShared(&media->audio_lock);
    bool known = media->audio && rubraview_pal_audio_position(media->audio, out_position, out_wall);
    ReleaseSRWLockShared(&media->audio_lock);
    return known;
}

static bool mf_picture_rate(void *handle, double *out_rate) {
    mf_media_t *media = (mf_media_t*)handle;
    uint32_t milli = media ? atomic_load_explicit(&media->measured_millihertz, memory_order_acquire) : 0;
    if (milli == 0) return false;
    *out_rate = (double)milli / 1000.0;
    return true;
}

static bool mf_audio_format(void *handle, uint32_t *out_rate, uint32_t *out_channels) {
    mf_media_t *media = (mf_media_t*)handle;
    if (!media) return false;
    *out_rate = atomic_load_explicit(&media->played_rate, memory_order_acquire);
    *out_channels = atomic_load_explicit(&media->played_channels, memory_order_acquire);
    return *out_rate > 0 && *out_channels > 0;
}

static bool mf_select_audio_track(void *handle, int32_t stream_index) {
    mf_media_t *m = (mf_media_t*)handle;
    if (!m || stream_index < 0) return false;
    /* Nothing is being played: there is no sound to switch (the VM has
       no audio device, and the stream was never even selected). */
    AcquireSRWLockShared(&m->audio_lock);
    bool silent = !m->audio || m->audio_stream == NO_STREAM;
    ReleaseSRWLockShared(&m->audio_lock);
    if (silent) return false;
    if ((DWORD)stream_index == m->audio_stream) return true;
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

static const rubraview_details_t *mf_details(void *handle) {
    mf_media_t *media = (mf_media_t*)handle;
    return media ? &media->details : NULL;
}

static bool mf_tracks(void *handle, rubraview_track_set_t *out_set) {
    mf_media_t *media = (mf_media_t*)handle;
    if (!media || !out_set) return false;
    /* Filled on the decode thread before `opened` was signalled, and
       never touched again — so this copy needs no lock. */
    *out_set = media->tracks;
    return media->tracks.count > 0;
}


/* RV-075: this player's own level, so two tracks can cross over. */
static void mf_set_gain(void *handle, double gain) {
    mf_media_t *media = (mf_media_t*)handle;
    if (!media) return;
    AcquireSRWLockShared(&media->audio_lock);
    atomic_store_explicit(&media->audio_gain_millionths, (int32_t)(gain * 1e6), memory_order_release);
    rubraview_pal_audio_set_gain(media->audio, gain);
    ReleaseSRWLockShared(&media->audio_lock);
}

static const rubraview_media_backend_api_t MF_API = {
    .available = mf_available,
    .open = mf_open,
    .close = mf_close,
    .peek_frame = mf_peek_frame,
    .pop_frame = mf_pop_frame,
    .frames_ready = mf_frames_ready,
    .seek = mf_seek,
    .read_limit = mf_read_limit,
    .finished = mf_finished,
    .sound_over = mf_sound_over,
    .set_paused = mf_set_paused,
    .audio_position = mf_audio_position,
    .audio_format = mf_audio_format,
    .picture_rate = mf_picture_rate,
    .tracks = mf_tracks,
    .details = mf_details,
    .select_audio_track = mf_select_audio_track,
    .set_gain = mf_set_gain,
};

const rubraview_media_backend_api_t *rubraview_media_backend_mf(void) {
    return &MF_API;
}

#endif /* _WIN32 */
