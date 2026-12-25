#ifdef _WIN32
#define COBJMACROS
#include "rubraview/core.h"
#include <windows.h>
#include <mmreg.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include "rubraview/pal/pal_audio.h"
#include "rubraview/pal/pal_media_host.h"
#include "rubraview/pal/pal_time.h"
#include "rubraview/audio_dsp.h"

/*
 * WASAPI shared-mode output (RFC-0001 §5.4). One thread per output owns
 * COM, the device and the render client; it wakes on the device's event,
 * tops the device buffer up from the PCM ring, and publishes where the
 * listener is. Windows converts the sample rate and channel layout
 * (AUTOCONVERTPCM), so the decoder hands over whatever the file has.
 */

/* Older MinGW headers lack these two flags; the values are Windows'. */
#ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
#define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 0x80000000
#endif
#ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
#define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#endif

/* Defined here rather than taken from an import library, so the link does
   not depend on which MinGW happens to carry them. */
static const GUID RV_CLSID_MMDeviceEnumerator = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const GUID RV_IID_IMMDeviceEnumerator  = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const GUID RV_IID_IAudioClient         = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
static const GUID RV_IID_ISimpleAudioVolume   = {0x87CE5498, 0x68D6, 0x44E5, {0x92, 0x15, 0x6D, 0xA4, 0x7E, 0xF8, 0x83, 0xD8}};
static const GUID RV_IID_IAudioClock          = {0xCD63314F, 0x3FBA, 0x4A1B, {0x81, 0x2C, 0xEF, 0x96, 0x35, 0x87, 0x28, 0xE7}};
static const GUID RV_IID_IAudioRenderClient   = {0xF294ACFC, 0x3146, 0x4483, {0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2}};
static const GUID RV_SUBTYPE_IEEE_FLOAT       = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};

#define DEVICE_BUFFER_100NS_DEFAULT 400000   /* 40 ms, Settings › Audio's default */
static volatile LONG g_device_buffer_100ns = DEVICE_BUFFER_100NS_DEFAULT;
#define DEVICE_BUFFER_100NS ((REFERENCE_TIME)g_device_buffer_100ns)

static SRWLOCK g_chain_lock = SRWLOCK_INIT;
static rubraview_audio_chain_config_t g_chain_config = { .eq_preset = RUBRAVIEW_EQ_FLAT, .night_mode = false, .gain = 1.0 };
static volatile LONG g_chain_version = 1;
static SRWLOCK g_tap_lock = SRWLOCK_INIT;
static rubraview_audio_tap_t g_tap;

void rubraview_pal_audio_set_chain(const rubraview_audio_chain_config_t *config) {
    if (!config) return;
    AcquireSRWLockExclusive(&g_chain_lock);
    g_chain_config = *config;
    ReleaseSRWLockExclusive(&g_chain_lock);
    InterlockedIncrement(&g_chain_version);
    rubraview_mhost_note_chain(config);   /* RV-176: FFmpeg's children play with it too */
}

size_t rubraview_pal_audio_tap_read(float *out, size_t count) {
    size_t remote = 0;
    if (rubraview_mhost_remote_tap(out, count, &remote)) return remote;   /* RV-176: a film's child plays the sound */
    AcquireSRWLockShared(&g_tap_lock);
    size_t n = rubraview_audio_tap_latest(&g_tap, out, count);
    ReleaseSRWLockShared(&g_tap_lock);
    return n;
}

void rubraview_pal_audio_set_latency_ms(uint32_t milliseconds) {
    if (milliseconds < 20) milliseconds = 20;
    if (milliseconds > 100) milliseconds = 100;
    InterlockedExchange(&g_device_buffer_100ns, (LONG)(milliseconds * 10000u));
    rubraview_mhost_note_latency(milliseconds);
}
#define OPEN_TIMEOUT_MS 3000
#define FLUSH_TIMEOUT_MS 2000

/* D-15: the session volume, for every output of this process. A change
   bumps the generation; each output thread applies it when it sees a
   generation newer than the one it applied. */
static _Atomic uint32_t volume_permille = 1000;
static _Atomic bool volume_muted = false;
static _Atomic uint32_t volume_generation = 1;

static _Atomic uint32_t speed_permille = 1000;

/* RV-237: the device chosen for this app's sound (empty: Windows' default), and a generation each output thread
   compares with the one it opened under. */
static SRWLOCK device_lock = SRWLOCK_INIT;
static WCHAR device_chosen[256];
static _Atomic uint32_t device_generation = 1;
static INIT_ONCE device_env_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK device_from_env(PINIT_ONCE once, PVOID param, PVOID *context) {
    (void)once; (void)param; (void)context;
    WCHAR id[256];
    DWORD n = GetEnvironmentVariableW(L"RUBRAVIEW_AUDIO_DEVICE", id, 256);
    if (n > 0 && n < 256) {
        AcquireSRWLockExclusive(&device_lock);
        lstrcpynW(device_chosen, id, 256);
        ReleaseSRWLockExclusive(&device_lock);
    }
    return TRUE;
}

static void device_chosen_copy(WCHAR out[256]) {
    InitOnceExecuteOnce(&device_env_once, device_from_env, NULL, NULL);
    AcquireSRWLockShared(&device_lock);
    lstrcpynW(out, device_chosen, 256);
    ReleaseSRWLockShared(&device_lock);
}

void rubraview_pal_audio_use_device(const char *id) {
    InitOnceExecuteOnce(&device_env_once, device_from_env, NULL, NULL);
    WCHAR wide[256] = {0};
    if (id && id[0]) MultiByteToWideChar(CP_UTF8, 0, id, -1, wide, 256);
    AcquireSRWLockExclusive(&device_lock);
    lstrcpynW(device_chosen, wide, 256);
    ReleaseSRWLockExclusive(&device_lock);
    SetEnvironmentVariableW(L"RUBRAVIEW_AUDIO_DEVICE", wide[0] ? wide : NULL);   /* the FFmpeg child started next */
    atomic_fetch_add_explicit(&device_generation, 1, memory_order_release);
}

void rubraview_pal_audio_set_speed(double speed) {
    if (!(speed >= 0.25)) speed = 0.25;
    if (speed > 4.0) speed = 4.0;
    atomic_store_explicit(&speed_permille, (uint32_t)lround(speed * 1000.0), memory_order_release);
    rubraview_mhost_note_speed(speed);
}

void rubraview_pal_audio_set_volume(double volume, bool muted) {
    if (!(volume >= 0.0)) volume = 0.0;
    if (volume > 1.0) volume = 1.0;
    atomic_store_explicit(&volume_permille, (uint32_t)lround(volume * 1000.0), memory_order_relaxed);
    atomic_store_explicit(&volume_muted, muted, memory_order_relaxed);
    atomic_fetch_add_explicit(&volume_generation, 1, memory_order_release);
    rubraview_mhost_note_volume(volume, muted);
}

struct rubraview_audio_out {
    HANDLE thread;
    HANDLE ready;                 /* set once the thread has opened, or failed to open, the device */
    HANDLE wake;                  /* the device's event; also set by us to wake the thread */
    uint32_t rate, channels;
    rubraview_pcm_ring_t *ring;
    bool opened;                  /* written by the thread before `ready` */
    bool switching;               /* RV-237: the output thread's own: left the device for another, try it at once */

    _Atomic bool quit;
    _Atomic bool playing;
    _Atomic uint32_t gain_permille;   /* RV-075: this output's own level */
    _Atomic uint64_t flush_request;
    _Atomic uint64_t flush_ack;
    _Atomic int64_t flush_base_100ns;

    /* The heard position, published under a sequence counter so a reader
       never pairs one record's position with another's time. */
    _Atomic uint32_t seq;
    _Atomic int64_t heard_100ns;
    _Atomic int64_t heard_wall_us;
    _Atomic bool drained;
};

static DWORD channel_mask(uint32_t channels) {
    switch (channels) {
        case 1: return 0x4;     /* front centre */
        case 2: return 0x3;     /* front left, front right */
        case 6: return 0x3F;    /* 5.1 */
        case 8: return 0x63F;   /* 7.1 */
        default: return 0;      /* let Windows decide */
    }
}

static void publish(rubraview_audio_out_t *out, double heard_seconds) {
    uint32_t s = atomic_load_explicit(&out->seq, memory_order_relaxed);
    atomic_store_explicit(&out->seq, s + 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    atomic_store_explicit(&out->heard_100ns, (int64_t)llround(heard_seconds * 1e7), memory_order_relaxed);
    atomic_store_explicit(&out->heard_wall_us, (int64_t)llround(rubraview_pal_time_now_seconds() * 1e6),
                          memory_order_relaxed);
    atomic_store_explicit(&out->seq, s + 2, memory_order_release);
}

static void apply_volume(ISimpleAudioVolume *volume, uint32_t *applied) {
    uint32_t generation = atomic_load_explicit(&volume_generation, memory_order_acquire);
    if (!volume || generation == *applied) return;
    float level = (float)atomic_load_explicit(&volume_permille, memory_order_relaxed) / 1000.0f;
    bool muted = atomic_load_explicit(&volume_muted, memory_order_relaxed);
    ISimpleAudioVolume_SetMasterVolume(volume, level, NULL);
    ISimpleAudioVolume_SetMute(volume, muted ? TRUE : FALSE, NULL);
    *applied = generation;
}

/* The device went away: unplugged, disabled, or a remote session's sound
   turned off. Not every audio call says so the same way. */
#define RV_AUDCLNT_E_DEVICE_INVALIDATED ((HRESULT)0x88890004L)
#define RV_AUDCLNT_E_SERVICE_NOT_RUNNING ((HRESULT)0x88890010L)
static bool device_gone(HRESULT hr) {
    return hr == RV_AUDCLNT_E_DEVICE_INVALIDATED || hr == RV_AUDCLNT_E_SERVICE_NOT_RUNNING;
}

typedef struct device {
    IMMDeviceEnumerator *enumerator;
    IMMDevice *device;
    IAudioClient *client;
    IAudioRenderClient *render;
    ISimpleAudioVolume *volume;
    IAudioClock *clock;           /* where the device is playing; NULL where not given */
    UINT64 clock_frequency;
    UINT32 buffer_frames;
    WCHAR id[256];                /* RV-237: the endpoint it opened */
    bool follows_default;         /* opened as Windows' default: moves when the default does */
    uint32_t generation;          /* device_generation when it was opened */
} device_t;

static void close_device(device_t *d) {
    if (d->clock) IAudioClock_Release(d->clock);
    if (d->volume) ISimpleAudioVolume_Release(d->volume);
    if (d->render) IAudioRenderClient_Release(d->render);
    if (d->client) IAudioClient_Release(d->client);
    if (d->device) IMMDevice_Release(d->device);
    if (d->enumerator) IMMDeviceEnumerator_Release(d->enumerator);
    *d = (device_t){0};
}

/* The default output device, opened in our format. */
/* Why the last attempt to open the device failed, for the viewer to say
   out loud: a silent failure looks exactly like a file with no sound
   (2026-09-24 — three VM measurements were read wrongly because of it). */
static _Atomic uint32_t last_open_hr;
static const char *volatile last_open_step;   /* a literal: safe to hand about */

static bool step_ok(HRESULT hr, const char *step) {
    if (SUCCEEDED(hr)) return true;
    atomic_store_explicit(&last_open_hr, (uint32_t)hr, memory_order_relaxed);
    last_open_step = step;
    return false;
}

bool rubraview_pal_audio_last_failure(char *buffer, size_t capacity) {
    uint32_t hr = atomic_load_explicit(&last_open_hr, memory_order_relaxed);
    const char *step = last_open_step;
    if (!buffer || capacity == 0 || hr == 0 || !step) return false;
    rubraview_fmt(buffer, capacity, "{} 0x{:08X}", PROVEN_ARG(step), PROVEN_ARG((unsigned long)hr));
    return true;
}

static bool open_device(rubraview_audio_out_t *out, device_t *d) {
    *d = (device_t){0};
    HRESULT hr = CoCreateInstance(&RV_CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
                                  &RV_IID_IMMDeviceEnumerator, (void**)&d->enumerator);
    bool ok = step_ok(hr, "CoCreateInstance(MMDeviceEnumerator)") && d->enumerator;
    if (ok) {
        WCHAR chosen[256];
        device_chosen_copy(chosen);
        d->generation = atomic_load_explicit(&device_generation, memory_order_acquire);
        /* RV-237: this app's own device when one is chosen and still there; else Windows' default */
        if (chosen[0] && SUCCEEDED(IMMDeviceEnumerator_GetDevice(d->enumerator, chosen, &d->device)) && d->device) {
            DWORD state = 0;
            if (FAILED(IMMDevice_GetState(d->device, &state)) || state != DEVICE_STATE_ACTIVE) { IMMDevice_Release(d->device); d->device = NULL; }
        }
        d->follows_default = !d->device;
        if (!d->device) {
            hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(d->enumerator, eRender, eConsole, &d->device);
            ok = step_ok(hr, "GetDefaultAudioEndpoint") && d->device;
        }
        LPWSTR id = NULL;
        if (ok && SUCCEEDED(IMMDevice_GetId(d->device, &id)) && id) { lstrcpynW(d->id, id, 256); CoTaskMemFree(id); }
    }
    if (ok) {
        hr = IMMDevice_Activate(d->device, &RV_IID_IAudioClient, CLSCTX_ALL, NULL, (void**)&d->client);
        ok = step_ok(hr, "IMMDevice_Activate") && d->client;
    }
    if (ok) {
        WAVEFORMATEXTENSIBLE format = {0};
        format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        format.Format.nChannels = (WORD)out->channels;
        format.Format.nSamplesPerSec = out->rate;
        format.Format.wBitsPerSample = 32;
        format.Format.nBlockAlign = (WORD)(out->channels * 4u);
        format.Format.nAvgBytesPerSec = out->rate * format.Format.nBlockAlign;
        format.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
        format.Samples.wValidBitsPerSample = 32;
        format.dwChannelMask = channel_mask(out->channels);
        format.SubFormat = RV_SUBTYPE_IEEE_FLOAT;

        DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                      AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        hr = IAudioClient_Initialize(d->client, AUDCLNT_SHAREMODE_SHARED, flags, DEVICE_BUFFER_100NS, 0,
                                     (WAVEFORMATEX*)&format, NULL);
        ok = step_ok(hr, "IAudioClient_Initialize");
        if (ok) ok = step_ok(IAudioClient_SetEventHandle(d->client, out->wake), "SetEventHandle");
        if (ok) {
            hr = IAudioClient_GetBufferSize(d->client, &d->buffer_frames);
            ok = step_ok(hr, "GetBufferSize") && d->buffer_frames > 0;
        }
        if (ok) {
            hr = IAudioClient_GetService(d->client, &RV_IID_IAudioRenderClient, (void**)&d->render);
            ok = step_ok(hr, "GetService(IAudioRenderClient)") && d->render;
        }
        /* Volume is a nicety: an output that cannot give it still plays. */
        if (ok && FAILED(IAudioClient_GetService(d->client, &RV_IID_ISimpleAudioVolume, (void**)&d->volume))) d->volume = NULL;
        /* The clock too: without it the heard position leaves out what the
           engine and the device still hold. */
        if (ok && SUCCEEDED(IAudioClient_GetService(d->client, &RV_IID_IAudioClock, (void**)&d->clock)) && d->clock &&
            (FAILED(IAudioClock_GetFrequency(d->clock, &d->clock_frequency)) || d->clock_frequency == 0)) {
            IAudioClock_Release(d->clock);
            d->clock = NULL;
        }
    }
    if (!ok) close_device(d);
    return ok;
}

/* Feeds the device until quit (false) or until the device goes away
   (true). `io_base` comes in as the position to start from and goes out
   as the position of the first sound not yet read from the ring. */
static bool run(rubraview_audio_out_t *out, device_t *d, double *io_base) {
    IAudioClient *client = d->client;
    IAudioRenderClient *render = d->render;
    ISimpleAudioVolume *volume = d->volume;
    UINT32 buffer_frames = d->buffer_frames;
    uint64_t submitted = 0;
    double source_frames = 0.0;   /* file frames read for what went to the device (D-15) */
    double base = *io_base;
    bool started = false, lost = false;
    uint32_t volume_applied = 0;
    double step = 1.0;
    /* After the device was emptied (a seek) the sound fades in over 5 ms
       instead of starting mid-wave (T058 on the VM: a click). */
    const uint32_t fade_length = out->rate / 200u;
    uint32_t fade_left = 0;
    /* Speed reads up to 4 file frames per device frame; one buffer's worth, read ahead. */
    rubraview_speed_resampler_t resampler = rubraview_speed_resampler_create(out->channels);
    size_t scratch_frames = (size_t)buffer_frames * 4u + 2u;
    float *scratch = (float*)rubraview_malloc_product(scratch_frames, out->channels, sizeof(float));
    if (!scratch) return false;
    /* The equaliser, the gain and night mode, owned by this thread. */
    rubraview_audio_chain_t *chain = (rubraview_audio_chain_t*)rubraview_alloc(sizeof(*chain));
    if (!chain) { rubraview_free(scratch); return false; }
    rubraview_audio_chain_init(chain, (double)out->rate, out->channels);
    LONG chain_seen = 0;
    double next_device_check = rubraview_pal_time_now_seconds() + 1.0;
    publish(out, base);

    while (!atomic_load_explicit(&out->quit, memory_order_acquire)) {
        apply_volume(volume, &volume_applied);   /* before the wait: a new output starts at the right level */
        WaitForSingleObject(out->wake, 50);

        /* RV-237: another device chosen, or Windows' default moved under one that follows it: open it there */
        if (atomic_load_explicit(&device_generation, memory_order_acquire) != d->generation) { lost = true; out->switching = true; break; }
        double now_check = rubraview_pal_time_now_seconds();
        if (d->follows_default && now_check >= next_device_check) {
            next_device_check = now_check + 1.0;
            IMMDevice *def = NULL;
            LPWSTR id = NULL;
            bool moved = false;
            if (SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(d->enumerator, eRender, eConsole, &def)) && def) {
                if (SUCCEEDED(IMMDevice_GetId(def, &id)) && id) { moved = lstrcmpW(id, d->id) != 0; CoTaskMemFree(id); }
                IMMDevice_Release(def);
            }
            if (moved) { lost = true; out->switching = true; break; }
        }

        uint64_t request = atomic_load_explicit(&out->flush_request, memory_order_acquire);
        if (request != atomic_load_explicit(&out->flush_ack, memory_order_relaxed)) {
            /* A seek. The producer is waiting for our answer and not
               writing, so emptying the ring cannot lose new samples. */
            /* Stopped and left alone, the stream ends quietly (every pause
               measured on the VM ended at 0); reset at once, it was cut
               mid-wave. So the engine gets a few periods to finish before
               what was queued is thrown away (T058). */
            if (started) { IAudioClient_Stop(client); started = false; Sleep(30); }
            IAudioClient_Reset(client);
            rubraview_pcm_ring_discard(out->ring);
            submitted = 0;
            source_frames = 0.0;
            resampler = rubraview_speed_resampler_create(out->channels);
            rubraview_audio_chain_reset(chain);
            base = (double)atomic_load_explicit(&out->flush_base_100ns, memory_order_relaxed) / 1e7;
            fade_left = fade_length;
            publish(out, base);
            atomic_store_explicit(&out->flush_ack, request, memory_order_release);
        }

        UINT32 padding = 0;
        HRESULT hr = IAudioClient_GetCurrentPadding(client, &padding);
        if (FAILED(hr)) {
            if (device_gone(hr)) { lost = true; break; }
            padding = 0;
        }

        bool want = atomic_load_explicit(&out->playing, memory_order_acquire);
        if (want) {
            step = (double)atomic_load_explicit(&speed_permille, memory_order_acquire) / 1000.0;
            UINT32 space = buffer_frames > padding ? buffer_frames - padding : 0;
            size_t ready_frames = rubraview_pcm_ring_count(out->ring) / out->channels;
            /* Every write goes through the resampler; at speed 1 it hands the samples through. */
            size_t k = rubraview_speed_source_needed(&resampler, space, step, ready_frames);
            if (k > scratch_frames) k = scratch_frames;
            if (space > 0 && k > 0) {
                BYTE *data = NULL;
                hr = IAudioRenderClient_GetBuffer(render, space, &data);
                if (SUCCEEDED(hr) && data) {
                    rubraview_pcm_ring_read(out->ring, scratch, k * out->channels);
                    rubraview_pal_time_room_made(out->ring->room);   /* RV-274: once a period, the decoder may write */
                    size_t m = rubraview_speed_resample(&resampler, scratch, k, step, (float*)(void*)data, space);
                    LONG version = InterlockedCompareExchange(&g_chain_version, 0, 0);
                    if (version != chain_seen) {
                        AcquireSRWLockShared(&g_chain_lock);
                        rubraview_audio_chain_config_t config = g_chain_config;
                        ReleaseSRWLockShared(&g_chain_lock);
                        rubraview_audio_chain_configure(chain, &config);
                        chain_seen = version;
                    }
                    rubraview_audio_chain_process(chain, (float*)(void*)data, m);
                    rubraview_fade_in((float*)(void*)data, m, out->channels, &fade_left, fade_length);
                    AcquireSRWLockExclusive(&g_tap_lock);
                    rubraview_audio_tap_write(&g_tap, (const float*)(void*)data, m, out->channels);
                    ReleaseSRWLockExclusive(&g_tap_lock);
                    /* RV-075: this output's own level, for a crossfade
                       between two tracks that are both playing. */
                    uint32_t gain_permille = atomic_load_explicit(&out->gain_permille, memory_order_relaxed);
                    if (gain_permille != 1000u) {
                        float gain = (float)gain_permille / 1000.0f;
                        float *samples = (float*)(void*)data;
                        size_t count = m * out->channels;
                        for (size_t i = 0; i < count; ++i) samples[i] *= gain;
                    }
                    IAudioRenderClient_ReleaseBuffer(render, (UINT32)m, 0);
                    submitted += m;
                    padding += (UINT32)m;
                    source_frames += (double)k;
                } else if (device_gone(hr)) {
                    lost = true;
                    break;
                }
            }
            /* Started only after the first fill, so playback begins with
               sound rather than a buffer of silence. */
            if (!started) { IAudioClient_Start(client); started = true; }
        } else if (started) {
            IAudioClient_Stop(client);   /* what is buffered stays, and plays on resume */
            started = false;
        }

        /* What is not heard yet: everything sent that the device has not
           played. The padding alone left out what the engine and the device
           hold, and the picture ran that far ahead of the sound (T058 on
           the VM: a flash 37 ms before its beep). */
        uint64_t pending = padding;
        UINT64 played_at = 0, played_qpc = 0;
        if (d->clock && SUCCEEDED(IAudioClock_GetPosition(d->clock, &played_at, &played_qpc))) {
            double played = (double)played_at * (double)out->rate / (double)d->clock_frequency;
            if (played >= 0.0 && played <= (double)submitted) pending = (uint64_t)((double)submitted - played);
        }
        publish(out, rubraview_audio_heard_media_seconds(base, source_frames, pending, step, out->rate));
        atomic_store_explicit(&out->drained,
                              rubraview_pcm_ring_count(out->ring) == 0 && padding == 0,
                              memory_order_release);
    }
    if (started && !lost) IAudioClient_Stop(client);
    rubraview_free(chain);
    rubraview_free(scratch);
    /* What the device had queued is gone with it: go on from the ring. */
    *io_base = base + source_frames / (double)out->rate;
    return lost;
}

/* No device (T058 on the VM: with the remote session's sound turned off
   mid-film, the position froze, since the clock follows the sound). The
   sound is used up on the wall clock instead, so the clock, the picture
   and the end of the file go on, silently; seeks are still answered.
   Once a second the default device is tried again, and playing carries
   on there. Returns true with `d` open, false on quit. */
static bool run_silent(rubraview_audio_out_t *out, device_t *d, double *io_base) {
    enum { CHUNK = 4096 };
    float scratch[CHUNK];
    double base = *io_base, used = 0.0, carry = 0.0;
    double last = rubraview_pal_time_now_seconds(), next_try = out->switching ? last : last + 1.0;   /* RV-237: a switch at once */
    out->switching = false;
    publish(out, base);
    while (!atomic_load_explicit(&out->quit, memory_order_acquire)) {
        WaitForSingleObject(out->wake, 10);
        uint64_t request = atomic_load_explicit(&out->flush_request, memory_order_acquire);
        if (request != atomic_load_explicit(&out->flush_ack, memory_order_relaxed)) {
            rubraview_pcm_ring_discard(out->ring);
            base = (double)atomic_load_explicit(&out->flush_base_100ns, memory_order_relaxed) / 1e7;
            used = 0.0;
            carry = 0.0;
            publish(out, base);
            atomic_store_explicit(&out->flush_ack, request, memory_order_release);
        }
        double now = rubraview_pal_time_now_seconds();
        double elapsed = now - last;
        last = now;
        if (atomic_load_explicit(&out->playing, memory_order_acquire)) {
            double step = (double)atomic_load_explicit(&speed_permille, memory_order_acquire) / 1000.0;
            size_t due = rubraview_silent_frames_due(elapsed, (double)out->rate, step, &carry);
            size_t ready = rubraview_pcm_ring_count(out->ring) / out->channels;
            if (due > ready) due = ready;
            while (due > 0) {
                size_t n = due < CHUNK / out->channels ? due : CHUNK / out->channels;
                rubraview_pcm_ring_read(out->ring, scratch, n * out->channels);
                rubraview_pal_time_room_made(out->ring->room);   /* RV-274 */
                due -= n;
                used += (double)n;
            }
        } else {
            carry = 0.0;
        }
        publish(out, base + used / (double)out->rate);
        atomic_store_explicit(&out->drained, rubraview_pcm_ring_count(out->ring) == 0, memory_order_release);
        if (now >= next_try) {
            next_try = now + 1.0;
            if (open_device(out, d)) {
                *io_base = base + used / (double)out->rate;
                return true;
            }
        }
    }
    return false;
}

static DWORD WINAPI audio_thread(LPVOID arg) {
    rubraview_audio_out_t *out = (rubraview_audio_out_t*)arg;
    bool com = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED));

    /* Windows' multimedia scheduler (MMCSS) gives the thread that feeds
       the device the CPU ahead of ordinary work. Without it, a busy
       machine let the 100 ms buffer run dry (T058 on the 2-core VM, while
       a helper script compiled: 10 ms of silence, a click). avrt.dll is
       looked up by name, so a Windows without it still plays, at a raised
       priority instead. */
    typedef HANDLE (WINAPI *mmcss_set_fn)(LPCWSTR, LPDWORD);
    typedef BOOL (WINAPI *mmcss_revert_fn)(HANDLE);
    HMODULE avrt = LoadLibraryW(L"avrt.dll");
    mmcss_set_fn mmcss_set = avrt ? (mmcss_set_fn)(void*)GetProcAddress(avrt, "AvSetMmThreadCharacteristicsW") : NULL;
    mmcss_revert_fn mmcss_revert = avrt ? (mmcss_revert_fn)(void*)GetProcAddress(avrt, "AvRevertMmThreadCharacteristics") : NULL;
    DWORD mmcss_task = 0;
    HANDLE mmcss = mmcss_set ? mmcss_set(L"Playback", &mmcss_task) : NULL;
    if (!mmcss) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);

    device_t d = {0};
    bool ok = open_device(out, &d);
    out->opened = ok;
    SetEvent(out->ready);
    double base = 0.0;
    while (ok) {
        if (!run(out, &d, &base)) break;   /* quit */
        close_device(&d);                  /* the device went away */
        ok = run_silent(out, &d, &base);
    }
    close_device(&d);

    if (com) CoUninitialize();
    if (mmcss && mmcss_revert) mmcss_revert(mmcss);
    if (avrt) FreeLibrary(avrt);
    return 0;
}

bool rubraview_pal_audio_close(rubraview_audio_out_t *out) {
    if (!out) return true;
    atomic_store_explicit(&out->quit, true, memory_order_release);
    if (out->wake) SetEvent(out->wake);
    if (out->thread) {
        /* RV-411 (RFC-0017 F-8): a driver that holds the thread longer still has `out` and its ring in hand: both are left */
        bool ended = WaitForSingleObject(out->thread, 5000) == WAIT_OBJECT_0;
        CloseHandle(out->thread);
        if (!ended) return false;
    }
    if (out->ready) CloseHandle(out->ready);
    if (out->wake) CloseHandle(out->wake);
    rubraview_free(out);
    return true;
}

rubraview_audio_out_t *rubraview_pal_audio_open(uint32_t sample_rate, uint32_t channels,
                                                rubraview_pcm_ring_t *ring) {
    if (!ring || sample_rate == 0 || channels == 0 || channels > 8) return NULL;
    rubraview_audio_out_t *out = (rubraview_audio_out_t*)rubraview_alloc_zero(1, sizeof(*out));
    if (!out) return NULL;
    out->rate = sample_rate;
    out->channels = channels;
    out->ring = ring;
    atomic_init(&out->quit, false);
    atomic_init(&out->playing, false);
    atomic_init(&out->gain_permille, 1000u);   /* whole, until a crossfade says otherwise */
    atomic_init(&out->flush_request, 0);
    atomic_init(&out->flush_ack, 0);
    atomic_init(&out->flush_base_100ns, 0);
    atomic_init(&out->seq, 0);
    atomic_init(&out->heard_100ns, 0);
    atomic_init(&out->heard_wall_us, 0);
    atomic_init(&out->drained, true);

    out->ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    out->wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    out->thread = (out->ready && out->wake) ? CreateThread(NULL, 0, audio_thread, out, 0, NULL) : NULL;
    if (!out->thread || WaitForSingleObject(out->ready, OPEN_TIMEOUT_MS) != WAIT_OBJECT_0 || !out->opened) {
        rubraview_pal_audio_close(out);
        return NULL;
    }
    return out;
}

void rubraview_pal_audio_set_playing(rubraview_audio_out_t *out, bool playing) {
    if (!out) return;
    atomic_store_explicit(&out->playing, playing, memory_order_release);
    SetEvent(out->wake);
}

void rubraview_pal_audio_set_gain(rubraview_audio_out_t *out, double gain) {
    if (!out) return;
    if (!(gain >= 0.0)) gain = 0.0;      /* a NaN is not a level */
    if (gain > 1.0) gain = 1.0;
    atomic_store_explicit(&out->gain_permille, (uint32_t)lround(gain * 1000.0), memory_order_relaxed);
}

void rubraview_pal_audio_flush(rubraview_audio_out_t *out, double base_seconds) {
    if (!out) return;
    atomic_store_explicit(&out->flush_base_100ns, (int64_t)llround(base_seconds * 1e7), memory_order_relaxed);
    uint64_t request = atomic_fetch_add_explicit(&out->flush_request, 1, memory_order_release) + 1;
    SetEvent(out->wake);
    for (int waited = 0; waited < FLUSH_TIMEOUT_MS; ++waited) {
        if (atomic_load_explicit(&out->flush_ack, memory_order_acquire) == request) return;
        Sleep(1);
    }
}

bool rubraview_pal_audio_position(rubraview_audio_out_t *out, double *out_position, double *out_wall) {
    if (!out || !out_position || !out_wall) return false;
    for (int tries = 0; tries < 1000; ++tries) {
        uint32_t before = atomic_load_explicit(&out->seq, memory_order_acquire);
        if (before & 1u) continue;   /* a record is being written */
        int64_t position = atomic_load_explicit(&out->heard_100ns, memory_order_relaxed);
        int64_t wall = atomic_load_explicit(&out->heard_wall_us, memory_order_relaxed);
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&out->seq, memory_order_relaxed) == before) {
            *out_position = (double)position / 1e7;
            *out_wall = (double)wall / 1e6;
            return true;
        }
    }
    return false;
}

bool rubraview_pal_audio_drained(rubraview_audio_out_t *out) {
    return !out || atomic_load_explicit(&out->drained, memory_order_acquire);
}

#endif /* _WIN32 */

/* ---- RV-237: the output devices, and Windows' default ---- */
static const PROPERTYKEY RV_PKEY_Device_FriendlyName = { {0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 14 };

size_t rubraview_pal_audio_devices(rubraview_audio_device_t *out, size_t max) {
    if (!out || max == 0) return 0;
    bool com = SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED));
    IMMDeviceEnumerator *e = NULL;
    IMMDeviceCollection *all = NULL;
    size_t n = 0;
    WCHAR def_id[256] = {0};
    if (SUCCEEDED(CoCreateInstance(&RV_CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &RV_IID_IMMDeviceEnumerator, (void**)&e)) && e) {
        IMMDevice *def = NULL;
        LPWSTR id = NULL;
        if (SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(e, eRender, eConsole, &def)) && def) {
            if (SUCCEEDED(IMMDevice_GetId(def, &id)) && id) { lstrcpynW(def_id, id, 256); CoTaskMemFree(id); }
            IMMDevice_Release(def);
        }
        UINT count = 0;
        if (SUCCEEDED(IMMDeviceEnumerator_EnumAudioEndpoints(e, eRender, DEVICE_STATE_ACTIVE, &all)) && all &&
            SUCCEEDED(IMMDeviceCollection_GetCount(all, &count))) {
            for (UINT i = 0; i < count && n < max; ++i) {
                IMMDevice *dev = NULL;
                if (FAILED(IMMDeviceCollection_Item(all, i, &dev)) || !dev) continue;
                rubraview_audio_device_t *d = &out[n];
                *d = (rubraview_audio_device_t){0};
                LPWSTR wid = NULL;
                if (SUCCEEDED(IMMDevice_GetId(dev, &wid)) && wid) {
                    WideCharToMultiByte(CP_UTF8, 0, wid, -1, d->id, (int)sizeof(d->id), NULL, NULL);
                    d->is_default = lstrcmpW(wid, def_id) == 0;
                    CoTaskMemFree(wid);
                }
                IPropertyStore *props = NULL;
                if (SUCCEEDED(IMMDevice_OpenPropertyStore(dev, STGM_READ, &props)) && props) {
                    PROPVARIANT v;
                    PropVariantInit(&v);
                    if (SUCCEEDED(IPropertyStore_GetValue(props, &RV_PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal)
                        WideCharToMultiByte(CP_UTF8, 0, v.pwszVal, -1, d->name, (int)sizeof(d->name), NULL, NULL);
                    PropVariantClear(&v);
                    IPropertyStore_Release(props);
                }
                if (!d->name[0]) lstrcpynA(d->name, d->id, (int)sizeof(d->name));
                IMMDevice_Release(dev);
                if (d->id[0]) n++;
            }
        }
    }
    if (all) IMMDeviceCollection_Release(all);
    if (e) IMMDeviceEnumerator_Release(e);
    if (com) CoUninitialize();
    return n;
}

/* Windows' sound settings set the default through IPolicyConfig: not in the SDK, the same on Windows 7 to 11, and
   what every program that switches the output uses. Only SetDefaultEndpoint is called; the slots before it are
   kept for their place in the table. */
typedef struct rv_policy_config rv_policy_config_t;
typedef struct rv_policy_config_vtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(rv_policy_config_t *, REFIID, void **);
    ULONG (STDMETHODCALLTYPE *AddRef)(rv_policy_config_t *);
    ULONG (STDMETHODCALLTYPE *Release)(rv_policy_config_t *);
    void *GetMixFormat, *GetDeviceFormat, *ResetDeviceFormat, *SetDeviceFormat, *GetProcessingPeriod,
         *SetProcessingPeriod, *GetShareMode, *SetShareMode, *GetPropertyValue, *SetPropertyValue;
    HRESULT (STDMETHODCALLTYPE *SetDefaultEndpoint)(rv_policy_config_t *, LPCWSTR, ERole);
    void *SetEndpointVisibility;
} rv_policy_config_vtbl_t;
struct rv_policy_config { const rv_policy_config_vtbl_t *lpVtbl; };
static const GUID RV_CLSID_PolicyConfigClient = {0x870AF99C, 0x171D, 0x4F9E, {0xAF, 0x0D, 0xE6, 0x3D, 0xF4, 0x0C, 0x2B, 0xC9}};
static const GUID RV_IID_IPolicyConfig = {0xF8679F50, 0x850A, 0x41CF, {0x9C, 0x72, 0x43, 0x0F, 0x29, 0x02, 0x90, 0xC8}};

bool rubraview_pal_audio_set_system_default(const char *id) {
    if (!id || !id[0]) return false;
    WCHAR wide[256] = {0};
    if (!MultiByteToWideChar(CP_UTF8, 0, id, -1, wide, 256)) return false;
    bool com = SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED));
    rv_policy_config_t *policy = NULL;
    bool ok = SUCCEEDED(CoCreateInstance(&RV_CLSID_PolicyConfigClient, NULL, CLSCTX_ALL, &RV_IID_IPolicyConfig, (void**)&policy)) && policy;
    if (ok) {
        ok = SUCCEEDED(policy->lpVtbl->SetDefaultEndpoint(policy, wide, eConsole)) &&
             SUCCEEDED(policy->lpVtbl->SetDefaultEndpoint(policy, wide, eMultimedia));
        (void)policy->lpVtbl->SetDefaultEndpoint(policy, wide, eCommunications);
        policy->lpVtbl->Release(policy);
    }
    if (com) CoUninitialize();
    return ok;
}
