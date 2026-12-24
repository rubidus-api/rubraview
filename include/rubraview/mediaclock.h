#ifndef RUBRAVIEW_MEDIACLOCK_H
#define RUBRAVIEW_MEDIACLOCK_H

#include <stdatomic.h>
#include "rubraview/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * What a media player decides, apart from decoding (RFC-0001 §5.3, D-8,
 * D-9): which frame to show now, what time it is in the file, which
 * clock that time comes from, how frames cross from the decode thread to
 * the drawing thread, and which backend a file is handed to.
 *
 * None of it touches a decoder, a window or a thread of its own, so the
 * host suite covers it. The Windows backends only feed it numbers.
 */

/* ---- when the sound starts (RV-402, R452) ---- */

/** No picture after this long: the sound starts all the same (a file whose pictures begin much later than its sound). */
#define RUBRAVIEW_MEDIA_HOLD_SECONDS 3.0
/** The first picture is up: this long at most for the next one to be decoded too. */
#define RUBRAVIEW_MEDIA_HOLD_NEXT_SECONDS 0.25

/**
 * Whether a film just opened or sought still keeps its sound waiting for its picture. `held_for` is the time since
 * the open or the seek, `shown_for` since its first picture was shown (negative: none yet), `frames_ready` how many
 * decoded pictures wait behind it.
 */
bool rubraview_media_sound_waits(double held_for, double shown_for, size_t frames_ready);

/**
 * The page whose film is worth opening ahead while `page` of `count` plays. `follow` is where the film's end leads
 * (the shuffle's pick, the first after the last); -1 or `page` itself (stop, repeat one): the next in the list, which
 * is where Next goes. -1: none.
 */
int32_t rubraview_media_ahead_page(int32_t follow, int32_t page, size_t count);

/* ---- which frame to show ---- */

typedef enum rubraview_frame_decision {
    RUBRAVIEW_FRAME_WAIT = 0,   /* its time has not come: keep it, draw nothing new */
    RUBRAVIEW_FRAME_SHOW,       /* draw it now */
    RUBRAVIEW_FRAME_DROP,       /* its whole display interval has passed: skip it */
} rubraview_frame_decision_t;

/**
 * Decide what to do with the oldest decoded frame, given its presentation
 * time and how long it is meant to stay on screen.
 *
 * A frame whose interval is already over is dropped so the picture
 * catches up with the clock instead of running behind it for ever. The
 * caller still shows a dropped frame when it is the last one it has —
 * a late picture beats none — which is why this only advises.
 */
rubraview_frame_decision_t rubraview_media_schedule(double frame_pts, double frame_duration,
                                                     double clock_seconds);

/**
 * RV-215 step 2 (D-270): the same, for the moment the frame will be seen: `ahead` seconds after the clock (one
 * refresh, when the frame is begun as the screen frees a buffer and shown at the next refresh). Out of 0..0.1 s it
 * counts as 0 (the decision for now).
 */
rubraview_frame_decision_t rubraview_media_schedule_at(double frame_pts, double frame_duration,
                                                        double clock_seconds, double ahead_seconds);

/**
 * RV-215 step 3 (D-271), mpv's display-resample: the speed a film is played at so that each of its frames lasts a
 * whole number of the screen's refreshes — 29.97 on 60 Hz 1.001, 23.976 on 24 Hz 1.001, 25 on 50 Hz 1 — rounded to
 * a thousandth (the sound's step, so the clock and the sound go alike). 1 when no whole number is within `max_change`
 * (0.01: 24 frames on 60 Hz stay 3:2), or a rate is not known.
 */
double rubraview_media_display_resample(double frame_rate, double refresh_hz, double max_change);

/**
 * RV-215 (D-272), mpv's interpolation (oversample): the frame for the refresh seen from `display_at` to
 * `display_at + period`, shown as soon as it starts within that refresh, and `*prev_weight` how much of the refresh
 * still belongs to the frame before it (0 when it began by `display_at`): the two are drawn blended by that, so a
 * film whose frames do not land on refreshes moves evenly instead of three refreshes, then two. DROP and WAIT as
 * rubraview_media_schedule.
 */
rubraview_frame_decision_t rubraview_media_schedule_blend(double frame_pts, double frame_duration, double display_at,
                                                           double period, double *prev_weight);

/**
 * Redraw pacing while a film or a sound plays and nothing else on screen
 * moves. A new picture is drawn at once; otherwise only the seek bar and
 * the time (minutes and seconds) change, and four times a second is plenty
 * for them. Redrawing on every pass of the loop instead kept 1.75 of the
 * VM's 2 cores busy on a sound-only page: Direct2D rasterises on the CPU
 * there, about 0.1 s of CPU a frame, so even ten a second cost a core. A negative or
 * NaN interval counts as due: better one redraw too many than a frozen bar.
 */
#define RUBRAVIEW_MEDIA_HUD_REDRAW_SECONDS 0.25
bool   rubraview_media_redraw_due(bool new_picture, double seconds_since_render);
/* How long the loop may wait for input before that redraw is due (0 = now). */
double rubraview_media_redraw_wait(double seconds_since_render);

/**
 * RV-273 (D-337): how long the pass may wait while a film plays and nothing else moves, in the wall's seconds,
 * instead of a 4 ms yield. `lead` is how far the next waiting frame is from being shown at once, in the film's
 * seconds (rubraview_media_frame_lead). The pass comes back one refresh (`period`, the wall's) before the frame
 * could be shown with that refresh ahead, so the screen's free buffer is waited for there; within that last refresh
 * no sooner than RUBRAVIEW_MEDIA_WAIT_FLOOR, and never past the moment it is due. Due or late: 0. NaN (no frame
 * waiting, the decoder behind): RUBRAVIEW_MEDIA_WAIT_EMPTY. Never past `cap` (NaN or below 0: 0). A nonsense
 * `rate` counts as 1, a nonsense `period` as 1/60.
 */
#define RUBRAVIEW_MEDIA_WAIT_FLOOR 0.002
#define RUBRAVIEW_MEDIA_WAIT_EMPTY 0.004
double rubraview_media_next_wait(double lead, double rate, double period, double cap);
/** The lead of a frame for rubraview_media_next_wait: as rubraview_media_schedule_at (within half the frame) or, with
    `blend`, rubraview_media_schedule_blend (within `blend_period`, the refresh in the film's seconds). */
double rubraview_media_frame_lead(double frame_pts, double frame_duration, double clock_seconds, bool blend,
                                  double blend_period);

/**
 * RV-062: whether to hand the graphics card to the decoder. `mode` is
 * [video] hardware_decode: 0 off, 1 on where the card offers decoders
 * (`decoder_profiles` > 0), 2 always (diagnostic). Anything else is off.
 */
bool rubraview_media_gpu_attach(int32_t mode, bool has_device, uint32_t decoder_profiles);

/**
 * 1.25.1: the sound's first second counted. `per_second` floats came a second at what the decoder named
 * `rate` x `channels`. True with the format to play at when the count is the decoder's mistake — off by a
 * factor of 2 or 4 (a rate or a channel count doubled, or both) — the header's (`header_rate` x
 * `header_channels`) when it fits the count, else the same channels at the counted rate. False when the
 * count agrees (within a tenth) or is off by anything else (a gap in the sound), or the result is no rate.
 */
/**
 * 1.25.2 (owner, 2026-10-21: "mp4에서, 연속으로 재생이 안되고 마지막에 끊기는 일이 가끔"): the end, when the
 * decoder and the sound never say so: the position within 1.5 s of `duration` (or past it) and nothing new —
 * no picture shown, no sound heard — for 3 s (`stalled_seconds`). A film longer than its header says keeps
 * showing pictures, so it is not cut. False without a duration.
 */
/**
 * RV-149: why FFmpeg does not decode a film on the graphics card (an English N_ literal, translated where
 * shown), or NULL when it may: [video] hardware_decode `mode` off, no decode device, no decoders offered
 * (mode 1), an HDR film that is not tone mapped (`hdr`, below), or DLLs without the hardware calls.
 * RV-151 (D-181): an HDR film our shader tone maps goes to the card as well; one shown as before stays.
 */
#define RUBRAVIEW_HW_SDR 0           /* not an HDR film */
#define RUBRAVIEW_HW_HDR_TONED 1     /* PQ or HLG, tone mapped by our shader */
#define RUBRAVIEW_HW_HDR_UNTONED 2   /* PQ or HLG, not tone mapped: kept on the processor */
const char *rubraview_ffmpeg_hw_refusal(int32_t mode, bool has_device, uint32_t decoder_profiles, int32_t hdr, bool api);

/**
 * RV-152 (D-182): whether a film Windows' decoder opened is worth asking FFmpeg about, to tone map it: Windows
 * named its transfer PQ or HLG (`windows_transfer` 1 or 2), or named none and the codec is one it never names
 * one for (VP9, AV1), where FFmpeg reads the stream's own colour tags.
 */
bool rubraview_media_hdr_ask_ffmpeg(int32_t windows_transfer, uint32_t video_fourcc);

/**
 * RV-318 (D-397): whether a file Windows opened is worth opening again with FFmpeg for its sound: a song (no
 * picture) whose sound Windows has no decoder for (`audio_undecodable`; IMA ADPCM in a recorder's WAV), and so
 * nothing heard. A film keeps the picture Windows plays; a device that failed would fail FFmpeg's sound too.
 */
bool rubraview_media_sound_ask_ffmpeg(bool has_video, bool has_audio, bool audio_output, bool audio_undecodable);

/* RV-318: why a file with sound is not heard, for the notice */
typedef enum rubraview_no_sound {
    RUBRAVIEW_NO_SOUND_NONE = 0,       /* heard, or nothing to hear */
    RUBRAVIEW_NO_SOUND_DEVICE,         /* decoded; the sound device would not open */
    RUBRAVIEW_NO_SOUND_UNDECODABLE,    /* no decoder for the sound */
} rubraview_no_sound_t;

rubraview_no_sound_t rubraview_media_no_sound(bool has_audio, bool audio_undecodable, bool audio_output);

bool rubraview_media_end_overdue(double position, double duration, double stalled_seconds);

bool rubraview_audio_count_fix(double per_second, uint32_t rate, uint32_t channels, uint32_t header_rate,
                               uint32_t header_channels, uint32_t *out_rate, uint32_t *out_channels);

/* ---- the playback clock ---- */

typedef enum rubraview_clock_master {
    RUBRAVIEW_CLOCK_WALL = 0,   /* the system clock: no audio, or no device to play it */
    RUBRAVIEW_CLOCK_AUDIO,      /* the audio device's own position (§5.3) */
} rubraview_clock_master_t;

/**
 * §5.3 makes audio the master. With nothing to hear — a silent file, or a
 * machine with no audio endpoint — the wall clock takes over, so video
 * still plays at its own speed.
 */
rubraview_clock_master_t rubraview_media_master_for(bool file_has_audio, bool audio_device_ready);

typedef struct rubraview_media_clock {
    rubraview_clock_master_t master;
    double anchor_media;   /* file time at the anchor */
    double anchor_wall;    /* wall time at the anchor */
    bool   paused;
    double rate;           /* D-15 playback speed: file seconds per wall second; 0 reads as 1 */
} rubraview_media_clock_t;

/** A clock that reads `media_seconds` at `wall_now` and runs from there. */
rubraview_media_clock_t rubraview_media_clock_create(rubraview_clock_master_t master,
                                                     double media_seconds, double wall_now);

/**
 * Where a running film is: the time of the picture on screen while the
 * clock is in it or near it, and the clock where no picture belongs to
 * now — sound before the first picture (shown ahead of its time) or after
 * the last (RV-111: the title and the seek bar stood still there). The
 * clock is kept inside the file's length when that is known.
 */
double rubraview_media_position_running(double shown_pts, double shown_duration, double clock_seconds,
                                        double file_seconds);

/*
 * D-120: how many pictures a second really come, from their own times.
 * A container may name another rate than its pictures have (Windows'
 * Matroska source names half). Fed each picture's time in order; after
 * sixteen steps forward of under half a second it gives the rate, once,
 * and starts again. A step back or a jump (a seek) starts it again too.
 */
typedef struct rubraview_rate_meter {
    double last;
    double sum;
    uint32_t steps;
    bool primed;
} rubraview_rate_meter_t;

bool rubraview_rate_meter_add(rubraview_rate_meter_t *meter, double pts, double *out_rate);
/* The measured rate is to be believed over the named one: more than a twentieth apart. */
bool rubraview_media_rate_differs(double named, double measured);

/** File time now. A wall clock that steps backwards counts as no time passing. */
double rubraview_media_clock_now(const rubraview_media_clock_t *clock, double wall_now);

void rubraview_media_clock_pause(rubraview_media_clock_t *clock, double wall_now);
void rubraview_media_clock_resume(rubraview_media_clock_t *clock, double wall_now);
void rubraview_media_clock_seek(rubraview_media_clock_t *clock, double media_seconds, double wall_now);

/** D-15: run at `rate` from now on (0.25–4.0 in the viewer); the time read now does not jump. */
void rubraview_media_clock_set_rate(rubraview_media_clock_t *clock, double rate, double wall_now);

/**
 * With audio as master, the device's position is the truth: re-anchor on
 * it. A wall-clock master ignores the call.
 */
void rubraview_media_clock_sync_audio(rubraview_media_clock_t *clock, double audio_seconds,
                                      double wall_now);

/* ---- frames crossing threads ---- */

#define RUBRAVIEW_SPSC_MAX_SLOTS 16

/**
 * A single-producer, single-consumer ring of slot numbers. The decode
 * thread fills a slot and commits it; the drawing thread reads it and
 * releases it. The ring only hands out numbers — the frames themselves
 * live in an array the caller owns, so nothing is copied twice and
 * nothing is allocated while playing.
 *
 * Exactly one thread may call the write side and one the read side.
 * `reset` is for when both sides are stopped (after a seek has flushed
 * the decoder), never while either runs.
 */
typedef struct rubraview_spsc {
    _Atomic size_t head;   /* next slot the producer fills; written by the producer */
    _Atomic size_t tail;   /* next slot the consumer reads; written by the consumer */
    size_t capacity;
} rubraview_spsc_t;

bool   rubraview_spsc_init(rubraview_spsc_t *ring, size_t capacity);
void   rubraview_spsc_reset(rubraview_spsc_t *ring);
size_t rubraview_spsc_count(rubraview_spsc_t *ring);

/** Producer: the slot to fill, or false when every slot is waiting to be read. */
bool rubraview_spsc_acquire_write(rubraview_spsc_t *ring, size_t *out_slot);
/** Producer: publish the slot just filled. */
void rubraview_spsc_commit_write(rubraview_spsc_t *ring);

/** Consumer: the oldest filled slot, or false when there is none. */
bool rubraview_spsc_peek_read(rubraview_spsc_t *ring, size_t *out_slot);
/** Consumer: give the slot back to the producer. */
void rubraview_spsc_release_read(rubraview_spsc_t *ring);

/* ---- audio samples crossing threads (M5 slice 2) ---- */

/**
 * A single-producer, single-consumer ring of float samples: the decode
 * thread writes decoded audio, the audio device thread reads it. The
 * storage belongs to the caller; the ring only counts. Writes and reads
 * move as many samples as fit and say how many that was, so neither side
 * ever blocks the other.
 *
 * `discard` is the consumer throwing away everything written so far — a
 * seek, done while the producer is known to be waiting (see pal_audio).
 */
typedef struct rubraview_pcm_ring {
    float *samples;
    size_t capacity;          /* in samples, not frames */
    _Atomic size_t written;   /* total ever written; producer only */
    _Atomic size_t read;      /* total ever read; consumer only */
    void *room;               /* RV-274: the PAL's event the reader sets after it reads (room made); NULL: none */
} rubraview_pcm_ring_t;

bool   rubraview_pcm_ring_init(rubraview_pcm_ring_t *ring, float *storage, size_t capacity);
size_t rubraview_pcm_ring_count(rubraview_pcm_ring_t *ring);   /* samples waiting */
size_t rubraview_pcm_ring_space(rubraview_pcm_ring_t *ring);   /* samples that fit */
size_t rubraview_pcm_ring_write(rubraview_pcm_ring_t *ring, const float *src, size_t count);
size_t rubraview_pcm_ring_read(rubraview_pcm_ring_t *ring, float *dst, size_t count);
void   rubraview_pcm_ring_discard(rubraview_pcm_ring_t *ring);

/**
 * Where the listener is, in file time: the seek base plus the frames
 * handed to the device minus the frames still waiting in its buffer.
 * Never before the base, whatever the numbers say.
 */
double rubraview_audio_heard_seconds(double base_seconds, uint64_t frames_submitted,
                                     uint64_t frames_pending, uint32_t sample_rate);

/**
 * The audio thread records (position, wall time) when it can; the
 * drawing thread asks where playback is *now*. Between two records the
 * position runs on with the wall clock — but not while paused, and not
 * by more than `max_extrapolation`, so a stalled device freezes the
 * picture instead of racing ahead of the sound.
 */
double rubraview_audio_position_now(double recorded_position, double recorded_wall,
                                    double wall_now, bool playing, double max_extrapolation);

/** The same, for playback at `rate`: between records the file runs `rate` seconds per second. */
double rubraview_audio_position_now_at_rate(double recorded_position, double recorded_wall,
                                            double wall_now, bool playing, double max_extrapolation,
                                            double rate);

/**
 * D-15: where in the file the listener is when playback runs at `speed`:
 * `source_frames` of the file have gone to the device, and `pending_frames`
 * of *device* frames are still queued — each of those stands for `speed`
 * file frames.
 */
double rubraview_audio_heard_media_seconds(double base_seconds, double source_frames,
                                           uint64_t pending_frames, double speed, uint32_t sample_rate);

/* ---- which backend opens a file (D-8, D-9) ---- */

typedef enum rubraview_media_backend {
    RUBRAVIEW_BACKEND_MEDIA_FOUNDATION = 0,
    RUBRAVIEW_BACKEND_FFMPEG,
} rubraview_media_backend_t;

typedef enum rubraview_decoder_mode {
    RUBRAVIEW_DECODER_WINDOWS_FFMPEG = 0, /* Windows first, FFmpeg fallback when Windows cannot open */
    RUBRAVIEW_DECODER_WINDOWS_ONLY,       /* Windows Media Foundation only (never FFmpeg) */
    RUBRAVIEW_DECODER_FFMPEG_WINDOWS,     /* FFmpeg first, Windows fallback when FFmpeg unavailable or fails */
    RUBRAVIEW_DECODER_FFMPEG_ONLY,        /* FFmpeg only (never Windows) */
} rubraview_decoder_mode_t;

rubraview_decoder_mode_t rubraview_decoder_mode_from_name(proven_u8str_view_t name);
const char *rubraview_decoder_mode_name(rubraview_decoder_mode_t mode);
size_t rubraview_media_decoder_order(rubraview_decoder_mode_t mode, bool ffmpeg_available,
                                     rubraview_media_backend_t out_order[2]);

/**
 * D-9: the preferred backend first, then the other one — so a file the
 * preferred backend cannot open is retried automatically. FFmpeg is
 * skipped when its DLLs are not there. Returns how many were written.
 */
size_t rubraview_media_backend_order(rubraview_media_backend_t preferred, bool ffmpeg_available,
                                     rubraview_media_backend_t out_order[2]);

typedef enum rubraview_media_failure {
    RUBRAVIEW_MEDIA_OPENED = 0,
    RUBRAVIEW_MEDIA_FAIL_FILE,        /* could not be read at all */
    RUBRAVIEW_MEDIA_FAIL_CONTAINER,   /* no backend knows the container */
    RUBRAVIEW_MEDIA_FAIL_CODEC,       /* the container opened, a stream has no decoder */
    RUBRAVIEW_MEDIA_FAIL_HEVC,        /* ...and that stream is HEVC (D-9: name both remedies) */
    RUBRAVIEW_MEDIA_FAIL_STATION,     /* RV-157: an internet radio address that did not answer with sound */
    RUBRAVIEW_MEDIA_FAIL_STATION_NEEDS_FFMPEG,   /* RV-157: a station, and no FFmpeg to play it with */
    RUBRAVIEW_MEDIA_FAIL_FFMPEG_MISSING,         /* decoder=ffmpeg_only, and FFmpeg 9.0 DLLs were not loaded */
} rubraview_media_failure_t;

/** Four-character codes as backends report them, first byte in the low bits. */
#define RUBRAVIEW_FOURCC(a, b, c, d) \
    ((uint32_t)(uint8_t)(a) | ((uint32_t)(uint8_t)(b) << 8) | \
     ((uint32_t)(uint8_t)(c) << 16) | ((uint32_t)(uint8_t)(d) << 24))

/** Whether a video codec code names HEVC (`HEVC`, `hvc1`, `hev1`, `H265`). */
bool rubraview_media_is_hevc(uint32_t video_fourcc);

/**
 * Why the last backend tried gave up. `readable` is false when the file
 * itself could not be read; `container_opened` is false when no backend
 * recognised it; `video_decodable` is false when the video stream has no
 * decoder, and `video_fourcc` says which codec that was.
 */
rubraview_media_failure_t rubraview_media_classify(bool readable, bool container_opened,
                                                   bool video_decodable, uint32_t video_fourcc);

/**
 * The on-screen line for a failure (D-9: say so, then move to the next
 * file). HEVC names both remedies. Empty for RUBRAVIEW_MEDIA_OPENED.
 */
proven_u8str_view_t rubraview_media_failure_text(rubraview_media_failure_t failure);

/** FFmpeg DLLs beside the program that were not taken, and why. */
typedef enum rubraview_ffmpeg_refusal {
    RUBRAVIEW_FFMPEG_NOT_REFUSED = 0,   /* loaded, or none there */
    RUBRAVIEW_FFMPEG_OTHER_VERSION,     /* an avcodec DLL, not this build's */
    RUBRAVIEW_FFMPEG_NOT_WHOLE          /* this build's avcodec, and the set did not load */
} rubraview_ffmpeg_refusal_t;

/**
 * The same, for a program with FFmpeg DLLs beside it that it could not
 * take: "put FFmpeg beside the program" would be advice already followed,
 * so the text names the version that is wanted, or that all five DLLs are.
 */
proven_u8str_view_t rubraview_media_failure_text_with(rubraview_media_failure_t failure, rubraview_ffmpeg_refusal_t refusal);

/** What is said of a JPEG XL that could not be shown: by what is known of FFmpeg
 * (`jxl_state` as rubraview_pal_ffmpeg_jxl_state gives it). */
proven_u8str_view_t rubraview_jxl_failure_text(int jxl_state, rubraview_ffmpeg_refusal_t refusal);

/**
 * When both backends fail, the more specific reason is the one worth
 * reporting: Media Foundation saying "HEVC without the extension" must
 * not be buried under FFmpeg saying it is not installed.
 * HEVC > codec > container > file.
 */
rubraview_media_failure_t rubraview_media_failure_pick(rubraview_media_failure_t a,
                                                       rubraview_media_failure_t b);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_MEDIACLOCK_H */
