#include "rubraview/progress.h"
#include <math.h>

/* RV-268: a long job's speed and the time it has left; see the header. */

void rubraview_progress_begin(rubraview_progress_t *p, double now) {
    *p = (rubraview_progress_t){ .started = now, .last_t = now };
}

void rubraview_progress_sample(rubraview_progress_t *p, uint64_t done, double now) {
    if (done < p->last_done) {   /* a new phase from 0: its own speed */
        p->started = p->last_t = now;
        p->last_done = done;
        p->have_rate = false;
        p->rate = 0.0;
        p->instant_rate = 0.0;
        return;
    }
    double dt = now - p->last_t;
    if (dt < 0.5) return;
    double rate = (double)(done - p->last_done) / dt;
    p->instant_rate = rate;
    p->rate = p->have_rate ? p->rate * 0.7 + rate * 0.3 : rate;   /* a stretch moves it a little at a time */
    p->have_rate = true;
    p->last_t = now;
    p->last_done = done;
}

double rubraview_progress_left(const rubraview_progress_t *p, uint64_t done, uint64_t total, double now) {
    if (total == 0 || done >= total) return done >= total && total > 0 ? 0.0 : -1.0;
    if (!p->have_rate || p->rate <= 0.0) return -1.0;
    if (now - p->started < 1.0 || done * 100u < total) return -1.0;   /* too early to say */
    return (double)(total - done) / p->rate;
}

int rubraview_progress_percent(uint64_t done, uint64_t total) {
    if (total == 0) return 0;
    if (done >= total) return 100;
    return (int)((double)done * 100.0 / (double)total);
}

void rubraview_progress_split(double seconds, int *hours, int *minutes, int *secs) {
    if (seconds < 0.0) seconds = 0.0;
    if (seconds > 359999.0) seconds = 359999.0;
    long s = (long)seconds;
    if ((double)s < seconds) s++;   /* rounded up */
    *hours = (int)(s / 3600);
    *minutes = (int)(s / 60 % 60);
    *secs = (int)(s % 60);
}

double rubraview_progress_average(const rubraview_progress_t *p, uint64_t done, double now) {
    if (!p || now - p->started < 0.05) return -1.0;
    return (double)done / (now - p->started);
}

size_t rubraview_progress_speed_text(char *buf, size_t cap, double bytes_per_sec) {
    if (!buf || cap == 0) return 0;
    if (bytes_per_sec < 0.0) {
        int n = rubraview_fmt(buf, cap, "-");
        return n > 0 ? ((size_t)n < cap ? (size_t)n : cap - 1) : 0;
    }
    static const char *const UNIT[] = { "B/s", "KB/s", "MB/s", "GB/s", "TB/s" };
    double v = bytes_per_sec;
    int u = 0;
    while (v >= 1024.0 && u < 4) { v /= 1024.0; u++; }
    int n = u == 0 ? rubraview_fmt(buf, cap, "{:.0} {}", PROVEN_ARG(v), PROVEN_ARG(UNIT[u]))
          : v < 10.0 ? rubraview_fmt(buf, cap, "{:.2} {}", PROVEN_ARG(v), PROVEN_ARG(UNIT[u]))
          : v < 100.0 ? rubraview_fmt(buf, cap, "{:.1} {}", PROVEN_ARG(v), PROVEN_ARG(UNIT[u]))
          : rubraview_fmt(buf, cap, "{:.0} {}", PROVEN_ARG(v), PROVEN_ARG(UNIT[u]));
    return n > 0 ? ((size_t)n < cap ? (size_t)n : cap - 1) : 0;
}

double rubraview_progress_wrapped_height(double measured_h, double min_line_h, double extra_pad) {
    if (min_line_h < 0.0) min_line_h = 0.0;
    if (extra_pad < 0.0) extra_pad = 0.0;
    if (measured_h <= 0.0) return min_line_h;
    return fmax(min_line_h, ceil(measured_h) + extra_pad);
}

bool rubraview_progress_footer_inline(double checkbox_w, double buttons_w, size_t button_rows, double gap, double avail_w) {
    if (button_rows != 1 || checkbox_w <= 0.0 || buttons_w <= 0.0) return false;
    if (gap < 0.0) gap = 0.0;
    return checkbox_w + gap + buttons_w <= avail_w;
}
