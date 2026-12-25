#include "rubraview/core.h"
#include "rubraview/playback.h"
#include "rubraview/lang.h"
#include <string.h>
#include <stdio.h>
#include <math.h>

static double clampd(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

/* ---- §5.5 A-B looping ---- */

rubraview_ab_loop_t rubraview_ab_create(void) {
    return (rubraview_ab_loop_t){ .point_a = -1.0, .point_b = -1.0, .active = false };
}

/* Both points set and in the right order is the only state that loops. */
static void refresh(rubraview_ab_loop_t *loop) {
    loop->active = loop->point_a >= 0.0 && loop->point_b > loop->point_a;
}

void rubraview_ab_set_a(rubraview_ab_loop_t *loop, double seconds) {
    if (!loop || seconds < 0.0) return;
    loop->point_a = seconds;

    /* Setting A past B means the two were set the other way round.
       Swapping is kinder than refusing: the region between them is
       plainly what was meant. */
    if (loop->point_b >= 0.0 && loop->point_b < loop->point_a) {
        double swap = loop->point_a;
        loop->point_a = loop->point_b;
        loop->point_b = swap;
    }
    refresh(loop);
}

void rubraview_ab_set_b(rubraview_ab_loop_t *loop, double seconds) {
    if (!loop || seconds < 0.0) return;
    loop->point_b = seconds;
    if (loop->point_a >= 0.0 && loop->point_b < loop->point_a) {
        double swap = loop->point_a;
        loop->point_a = loop->point_b;
        loop->point_b = swap;
    }
    refresh(loop);
}

void rubraview_ab_clear(rubraview_ab_loop_t *loop) {
    if (!loop) return;
    *loop = rubraview_ab_create();
}

double rubraview_ab_wrap(const rubraview_ab_loop_t *loop, double position_seconds) {
    if (!loop || !loop->active) return -1.0;

    /* Past the end of the loop, or before its start — which happens when
       the reader seeks away and then the loop should pull them back. */
    if (position_seconds >= loop->point_b) return loop->point_a;
    if (position_seconds < loop->point_a) return loop->point_a;
    return -1.0;
}

bool rubraview_ab_bar_region(const rubraview_ab_loop_t *loop, double duration_seconds,
                             double *out_start_fraction, double *out_end_fraction) {
    if (!loop || !loop->active || duration_seconds <= 0.0) return false;
    if (out_start_fraction) *out_start_fraction = clampd(loop->point_a / duration_seconds, 0.0, 1.0);
    if (out_end_fraction) *out_end_fraction = clampd(loop->point_b / duration_seconds, 0.0, 1.0);
    return true;
}

/* ---- §5.3 seeking ---- */

double rubraview_seek_target(double position_seconds, double duration_seconds,
                             const rubraview_ab_loop_t *loop,
                             rubraview_seek_kind_t kind, double amount,
                             double frame_rate) {
    double target = position_seconds;

    switch (kind) {
        case RUBRAVIEW_SEEK_ABSOLUTE:
            target = amount;
            break;
        case RUBRAVIEW_SEEK_FRAME: {
            /* A file that does not state its rate still steps: a
               twenty-fifth of a second is close enough to be useful and
               never zero, which is what would freeze the step key. */
            double rate = frame_rate > 0.0 ? frame_rate : 25.0;
            target = position_seconds + amount / rate;
            break;
        }
        case RUBRAVIEW_SEEK_RELATIVE:
        default:
            target = position_seconds + amount;
            break;
    }

    if (duration_seconds > 0.0) target = clampd(target, 0.0, duration_seconds);
    else if (target < 0.0) target = 0.0;

    /* With a loop set, seeking stays inside it. Letting a seek leave the
       loop would cancel a thing the reader deliberately set up, without
       ever saying so. */
    if (loop && loop->active) target = clampd(target, loop->point_a, loop->point_b);

    return target;
}

double rubraview_seekbar_time(double bar_x, double bar_width, double click_x, double duration_seconds) {
    if (bar_width <= 0.0 || duration_seconds <= 0.0) return 0.0;
    double fraction = clampd((click_x - bar_x) / bar_width, 0.0, 1.0);
    return fraction * duration_seconds;
}

double rubraview_seekbar_fraction(double position_seconds, double duration_seconds) {
    if (duration_seconds <= 0.0) return 0.0;
    return clampd(position_seconds / duration_seconds, 0.0, 1.0);
}

proven_u8str_view_t rubraview_format_timecode(proven_mem_mut_t buffer_view, double seconds, bool with_milliseconds) {
    char *buffer = (char *)buffer_view.ptr;
    size_t buffer_size = (size_t)buffer_view.size;
    proven_u8str_view_t empty = PROVEN_LIT("");
    if (!buffer || buffer_size < 16) return empty;

    if (seconds < 0.0) seconds = 0.0;

    long long total_ms = (long long)(seconds * 1000.0 + 0.5);
    long long ms = total_ms % 1000;
    long long total = total_ms / 1000;
    long long s = total % 60;
    long long m = (total / 60) % 60;
    long long h = total / 3600;

    int written;
    if (h > 0) {
        written = with_milliseconds
            ? rubraview_fmt_cut(buffer, buffer_size, "{}:{:02}:{:02}.{:03}", PROVEN_ARG((long long)h), PROVEN_ARG((long long)m), PROVEN_ARG((long long)s), PROVEN_ARG((long long)ms))
            : rubraview_fmt_cut(buffer, buffer_size, "{}:{:02}:{:02}", PROVEN_ARG((long long)h), PROVEN_ARG((long long)m), PROVEN_ARG((long long)s));
    } else {
        /* Under an hour the hours field is noise: `01:14.200` reads
           faster than `0:01:14.200`. */
        written = with_milliseconds
            ? rubraview_fmt_cut(buffer, buffer_size, "{:02}:{:02}.{:03}", PROVEN_ARG((long long)m), PROVEN_ARG((long long)s), PROVEN_ARG((long long)ms))
            : rubraview_fmt_cut(buffer, buffer_size, "{:02}:{:02}", PROVEN_ARG((long long)m), PROVEN_ARG((long long)s));
    }

    if (written <= 0) return empty;
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = (size_t)written };
}

bool rubraview_parse_timecode(proven_u8str_view_t text, double *out_seconds) {
    if (!out_seconds || text.size == 0) return false;

    /* Up to three parts divided by colons — seconds, or minutes and
       seconds, or hours, minutes and seconds — and the last of them may
       carry a fraction. */
    double part[3] = { 0.0, 0.0, 0.0 };
    size_t count = 0;
    size_t i = 0;
    while (i < text.size && (text.ptr[i] == ' ' || text.ptr[i] == '\t')) i++;

    bool any_digit = false;
    while (i <= text.size) {
        double whole = 0.0;
        bool digits = false;
        while (i < text.size && text.ptr[i] >= '0' && text.ptr[i] <= '9') {
            whole = whole * 10.0 + (double)(text.ptr[i] - '0');
            digits = true;
            any_digit = true;
            i++;
        }
        if (i < text.size && (text.ptr[i] == '.' || text.ptr[i] == ',')) {
            i++;
            double scale = 0.1;
            while (i < text.size && text.ptr[i] >= '0' && text.ptr[i] <= '9') {
                whole += (double)(text.ptr[i] - '0') * scale;
                scale *= 0.1;
                digits = true;
                any_digit = true;
                i++;
            }
        }
        if (!digits) return false;
        if (count >= 3) return false;
        part[count++] = whole;
        if (i < text.size && text.ptr[i] == ':') { i++; continue; }
        break;
    }
    while (i < text.size && (text.ptr[i] == ' ' || text.ptr[i] == '\t')) i++;
    if (i != text.size || !any_digit) return false;   /* something else is in there */

    double seconds = 0.0;
    for (size_t k = 0; k < count; ++k) {
        seconds = seconds * 60.0 + part[k];
    }
    if (seconds < 0.0) seconds = 0.0;
    *out_seconds = seconds;
    return true;
}

/* ---- §3.16.2 tracks ---- */

rubraview_track_set_t rubraview_tracks_create(void) {
    rubraview_track_set_t set = {0};
    set.current_video = -1;
    set.current_audio = -1;
    set.current_subtitle = -1;
    return set;
}

bool rubraview_tracks_add(rubraview_track_set_t *set, rubraview_track_t track) {
    if (!set || set->count >= RUBRAVIEW_MAX_TRACKS) return false;
    set->tracks[set->count++] = track;
    return true;
}

static bool language_matches(proven_u8str_view_t a, proven_u8str_view_t b) {
    if (a.size == 0 || b.size == 0) return false;

    /* Containers write "kor", "ko", "kor-KR" for the same thing, so the
       shorter tag is compared as a prefix of the longer. */
    return a.size < b.size ? proven_u8str_view_starts_with_ascii_ci(b, a) : proven_u8str_view_starts_with_ascii_ci(a, b);
}

int32_t rubraview_tracks_choose(const rubraview_track_set_t *set, rubraview_track_kind_t kind,
                                proven_u8str_view_t preferred_language) {
    if (!set) return -1;

    int32_t by_language = -1, by_default = -1, first = -1;

    for (size_t i = 0; i < set->count; ++i) {
        const rubraview_track_t *track = &set->tracks[i];
        if (track->kind != kind) continue;

        /* A forced subtitle track captions the signs in a film being
           watched in its own language. It is not the track someone
           asking for subtitles wants. */
        if (kind == RUBRAVIEW_TRACK_SUBTITLE && track->is_forced) continue;

        if (first < 0) first = (int32_t)i;
        if (by_default < 0 && track->is_default) by_default = (int32_t)i;
        if (by_language < 0 && language_matches(track->language, preferred_language)) {
            by_language = (int32_t)i;
        }
    }

    if (by_language >= 0) return by_language;
    if (by_default >= 0) return by_default;
    return first;
}

size_t rubraview_tracks_count(const rubraview_track_set_t *set, rubraview_track_kind_t kind) {
    if (!set) return 0;
    size_t count = 0;
    for (size_t i = 0; i < set->count; ++i) {
        if (set->tracks[i].kind == kind) count++;
    }
    return count;
}

int32_t rubraview_tracks_next(const rubraview_track_set_t *set, rubraview_track_kind_t kind,
                              int32_t current) {
    if (!set || set->count == 0) return -1;

    /* Walk forward, past the end of the list, to the *next* track of
       this kind. Starting from -1 finds the first one. */
    int32_t found = -1;
    for (int32_t i = current + 1; i < (int32_t)set->count; ++i) {
        if (set->tracks[i].kind == kind) { found = i; break; }
    }

    if (found >= 0) return found;

    /* Past the last one. Subtitles turn off here — that is what a reader
       usually reaches for next, and a cycle that cannot do it sends them
       hunting for a menu. Audio wraps to the first instead: silence is
       not one of its options. */
    if (kind == RUBRAVIEW_TRACK_SUBTITLE) return -1;

    for (int32_t i = 0; i < (int32_t)set->count; ++i) {
        if (set->tracks[i].kind == kind) return i;
    }
    return current;
}

proven_u8str_view_t rubraview_track_label(proven_mem_mut_t buffer_view,
                              const rubraview_track_set_t *set, int32_t index) {
    char *buffer = (char *)buffer_view.ptr;
    size_t buffer_size = (size_t)buffer_view.size;
    proven_u8str_view_t empty = PROVEN_LIT("");
    if (!buffer || buffer_size < 8) return empty;

    if (!set || index < 0 || (size_t)index >= set->count) {
        int written = rubraview_fmt_cut(buffer, buffer_size, T("Off"));
        return written > 0 ? (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = (size_t)written } : empty;
    }

    const rubraview_track_t *track = &set->tracks[index];

    /* Which number the reader sees is its position among tracks of its
       own kind, not its stream index: "#2 of the audio tracks" is what a
       menu means, and a container's stream numbering counts video too. */
    int32_t ordinal = 0;
    for (size_t i = 0; i <= (size_t)index && i < set->count; ++i) {
        if (set->tracks[i].kind == track->kind) ordinal++;
    }

    char language[32];
    size_t n = track->language.size < sizeof(language) - 1 ? track->language.size : sizeof(language) - 1;
    if (n > 0) proven_sys_mem_copy(language, track->language.ptr, n);
    language[n] = '\0';

    char codec[32];
    size_t c = track->codec.size < sizeof(codec) - 1 ? track->codec.size : sizeof(codec) - 1;
    if (c > 0) proven_sys_mem_copy(codec, track->codec.ptr, c);
    codec[c] = '\0';

    int written;
    if (track->kind == RUBRAVIEW_TRACK_AUDIO && track->channels > 0) {
        written = rubraview_fmt(buffer, buffer_size, "#{} {} ({} {}.{})", PROVEN_ARG((int)ordinal),
                           PROVEN_ARG(n > 0 ? language : "unlabelled"), PROVEN_ARG(c > 0 ? codec : "?"),
                           PROVEN_ARG((int)(track->channels > 2 ? track->channels - 1 : track->channels)),
                           PROVEN_ARG((int)(track->channels > 2 ? 1 : 0)));
    } else {
        written = rubraview_fmt(buffer, buffer_size, "#{} {} ({})", PROVEN_ARG((int)ordinal),
                           PROVEN_ARG(n > 0 ? language : "unlabelled"), PROVEN_ARG(c > 0 ? codec : "?"));
    }

    if (written <= 0) return empty;
    if ((size_t)written >= buffer_size) written = (int)buffer_size - 1;
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = (size_t)written };
}

double rubraview_pagebar_fraction(size_t index, size_t count) {
    if (count == 0) return 0.0;
    if (index >= count) return 1.0;
    return (double)(index + 1) / (double)count;
}

size_t rubraview_pagebar_page(double bar_x, double bar_width, double click_x, size_t count) {
    if (count == 0 || !(bar_width > 0.0)) return 0;
    double f = (click_x - bar_x) / bar_width;
    if (!(f > 0.0)) return 0;
    size_t page = (size_t)(f * (double)count);
    return page < count ? page : count - 1;
}

proven_u8str_view_t rubraview_media_status(proven_mem_mut_t buffer_view, double position, double duration,
                               int volume, bool muted, double speed, double ab_a, double ab_b) {
    char *buffer = (char *)buffer_view.ptr;
    size_t buffer_size = (size_t)buffer_view.size;
    if (!buffer || buffer_size == 0) return PROVEN_LIT("");
    char at[32], total[32], sp[16] = "";
    proven_u8str_view_t a = rubraview_format_timecode(rubraview_mem_mut(at, sizeof(at)), position, false);
    proven_u8str_view_t t = rubraview_format_timecode(rubraview_mem_mut(total, sizeof(total)), duration, false);
    if (speed > 0.0 && fabs(speed - 1.0) > 1e-6) {
        int n = rubraview_fmt_cut(sp, sizeof(sp), "{:.2}", PROVEN_ARG((double)speed));
        while (n > 0 && sp[n - 1] == '0') sp[--n] = '\0';
        if (n > 0 && sp[n - 1] == '.') sp[--n] = '\0';
    }
    char vol[24];
    if (muted) rubraview_fmt(vol, sizeof(vol), "muted");
    else rubraview_fmt(vol, sizeof(vol), "vol {}%", PROVEN_ARG((int)volume));
    int n = rubraview_fmt(buffer, buffer_size, "{} / {}   {}{}{}{}{}", PROVEN_ARG(rubraview_bytes_view(a.ptr, (int)a.size)), PROVEN_ARG(rubraview_bytes_view(t.ptr, (int)t.size)), PROVEN_ARG(vol),
                     PROVEN_ARG(sp[0] ? "   " : ""), PROVEN_ARG(sp), PROVEN_ARG(sp[0] ? "x" : ""),
                     PROVEN_ARG(ab_a >= 0.0 ? (ab_b > ab_a ? "   A-B" : "   A-") : ""));
    if (n < 0) { buffer[0] = '\0'; return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = 0 }; }
    size_t len = (size_t)n < buffer_size ? (size_t)n : buffer_size - 1;
    return (proven_u8str_view_t){ .ptr = (const proven_byte_t *)buffer, .size = len };
}

void rubraview_timecode_split(double seconds, int32_t *out_hours, int32_t *out_minutes, double *out_seconds) {
    if (!(seconds > 0.0)) seconds = 0.0;
    long long ms = llround(seconds * 1000.0);
    if (out_hours) *out_hours = (int32_t)(ms / 3600000);
    if (out_minutes) *out_minutes = (int32_t)((ms / 60000) % 60);
    if (out_seconds) *out_seconds = (double)(ms % 60000) / 1000.0;
}

/* One field: digits, and for the seconds one point (or comma) and up to three decimals. */
static bool timecode_field(proven_u8str_view_t text, bool fraction, double *out) {
    double value = 0.0, scale = 0.0;
    for (size_t i = 0; i < text.size; ++i) {
        char c = text.ptr[i];
        if (c >= '0' && c <= '9') {
            if (scale > 0.0) {
                if (scale < 0.0005) return false;   /* past the millisecond */
                value += (double)(c - '0') * scale;
                scale *= 0.1;
            } else {
                value = value * 10.0 + (double)(c - '0');
            }
        } else if ((c == '.' || c == ',') && fraction && scale == 0.0) {
            scale = 0.1;
        } else {
            return false;
        }
    }
    *out = value;
    return true;
}

bool rubraview_timecode_join(proven_u8str_view_t hours, proven_u8str_view_t minutes, proven_u8str_view_t seconds, double *out) {
    if (!out) return false;
    if (hours.size == 0 && minutes.size == 0 && seconds.size == 0) { *out = -1.0; return true; }
    double h = 0.0, m = 0.0, s = 0.0;
    if (!timecode_field(hours, false, &h) || !timecode_field(minutes, false, &m) || !timecode_field(seconds, true, &s)) return false;
    *out = h * 3600.0 + m * 60.0 + s;
    return true;
}

void rubraview_seek_coalescer_init(rubraview_seek_coalescer_t *c, double settle_delay_s) {
    if (!c) return;
    c->exact_pending = false;
    c->exact_target = 0.0;
    c->last_input_s = 0.0;
    c->settle_delay_s = settle_delay_s > 0.0 ? settle_delay_s : 0.16;
}

void rubraview_seek_coalescer_reset(rubraview_seek_coalescer_t *c) {
    if (!c) return;
    c->exact_pending = false;
    c->exact_target = 0.0;
    c->last_input_s = 0.0;
}

double rubraview_seek_coalescer_arrow(rubraview_seek_coalescer_t *c, double current_pos, double duration,
                                      double delta, double now_s, bool keyframe_only, bool rapid_or_repeat,
                                      bool *out_use_keyframe) {
    double base = (c && c->exact_pending) ? c->exact_target : current_pos;
    double target = base + delta;
    if (duration > 0.0) target = clampd(target, 0.0, duration);
    else if (target < 0.0) target = 0.0;

    bool use_kf = keyframe_only || rapid_or_repeat;
    if (out_use_keyframe) *out_use_keyframe = use_kf;

    if (c) {
        if (keyframe_only) {
            c->exact_pending = false;
        } else if (rapid_or_repeat) {
            c->exact_pending = true;
            c->exact_target = target;
            c->last_input_s = now_s;
        } else {
            c->exact_pending = false;
        }
    }
    return target;
}

bool rubraview_seek_coalescer_poll(rubraview_seek_coalescer_t *c, double now_s, bool dragging, double *out_target) {
    if (!c || !c->exact_pending || dragging) return false;
    if (now_s - c->last_input_s < c->settle_delay_s) return false;
    c->exact_pending = false;
    if (out_target) *out_target = c->exact_target;
    return true;
}
