#ifndef RUBRAVIEW_IOGOV_H
#define RUBRAVIEW_IOGOV_H

#include "rubraview/core.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Lightweight, deterministic SMB-aware adaptive I/O & CPU governor (RV-393).
 *
 * Pure C23 with zero OS dependencies. Keeps decisions O(1) so foreground
 * image display, page turns, and video seeks always respond immediately while
 * background folder info, ratings, thumbnails, and far precache automatically
 * defer, throttle, or pause on high disk latency, remote SMB links, or CPU load.
 */

typedef enum rubraview_io_tier {
    RUBRAVIEW_IO_FAST_SSD   = 0,  /* fixed drive, no seek penalty, low latency */
    RUBRAVIEW_IO_SLOW_DISK  = 1,  /* HDD / removable / optical / moderate latency */
    RUBRAVIEW_IO_REMOTE_SMB = 2,  /* UNC / mapped network drive / high latency (> 15 ms) */
    RUBRAVIEW_IO_CONGESTED  = 3,  /* severe latency (> 100 ms) or repeated I/O errors */
} rubraview_io_tier_t;

typedef enum rubraview_io_prio {
    RUBRAVIEW_IO_P0_CURRENT  = 0, /* current image/video/seek — never throttled */
    RUBRAVIEW_IO_P1_NEIGHBOR = 1, /* immediate next/prev page or full-res upgrade */
    RUBRAVIEW_IO_P2_DEMAND   = 2, /* user-requested sort/shape/visible thumb/folder list */
    RUBRAVIEW_IO_P3_BG       = 3, /* background folder facts, XMP scan, far precache */
} rubraview_io_prio_t;

typedef struct rubraview_iogov_sample {
    double   now_s;
    double   cpu_system_pct;      /* 0..100; < 0 means unknown */
    double   cpu_process_pct;     /* 0..100; < 0 means unknown */
    uint32_t in_flight_p0;
    uint32_t in_flight_p1;
    uint32_t in_flight_bg;        /* P2 + P3 active I/O count */
    bool     media_playing;       /* active video playback — throttle background metadata to low QoS */
    bool     media_starting;      /* video opening / seeking / waiting for first frame — pause BG work */
    bool     media_stalled;       /* playback buffer underrun / dropped late frame / audio dry — pause BG work */
} rubraview_iogov_sample_t;

typedef struct rubraview_iogov_decision {
    bool     allow;
    uint32_t pause_ms;
    uint32_t max_decode_workers;
    uint32_t max_bg_workers;
    size_t   max_ahead;
    size_t   max_behind;
    bool     allow_bg_crawl;
} rubraview_iogov_decision_t;

typedef struct rubraview_iogov {
    rubraview_io_tier_t base_tier;
    rubraview_io_tier_t effective_tier;
    double              ewma_latency_ms;
    double              ewma_mbps;
    uint32_t            consecutive_slow;
    uint32_t            consecutive_errors;
    uint32_t            backoff_ms;
    double              last_nav_s;
    double              prev_nav_s;
    bool                rapid_nav;
    double              last_cpu_pct;
    uint32_t            cpu_cores;
    bool                has_io_sample;
    double              last_io_s;      /* when the last sample came: CONGESTED tries again backoff_ms after it */
} rubraview_iogov_t;

void rubraview_iogov_init(rubraview_iogov_t *g, rubraview_io_tier_t base_tier, uint32_t cpu_cores);
void rubraview_iogov_set_base_tier(rubraview_iogov_t *g, rubraview_io_tier_t base_tier);
void rubraview_iogov_note_nav(rubraview_iogov_t *g, double now_s);
/* One finished read at `now_s`. `latency_ms` is the time of the whole read of `bytes` (0: not counted in bytes);
   it is judged for its size, so a large file on a healthy disk is not a slow disk. `ok` false: the storage failed,
   not that what was read was no picture. */
void rubraview_iogov_note_io(rubraview_iogov_t *g, double now_s, double latency_ms, uint64_t bytes, bool ok);
bool rubraview_iogov_rapid_nav(const rubraview_iogov_t *g, double now_s);
rubraview_io_tier_t rubraview_iogov_effective_tier(const rubraview_iogov_t *g);
rubraview_iogov_decision_t rubraview_iogov_decide(const rubraview_iogov_t *g,
                                                  rubraview_io_prio_t prio,
                                                  const rubraview_iogov_sample_t *s);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_IOGOV_H */
