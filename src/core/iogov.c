#include "rubraview/iogov.h"

#define IOGOV_RAPID_NAV_SECONDS   0.35
#define IOGOV_COOLDOWN_SSD_S      0.20
#define IOGOV_COOLDOWN_SLOW_S     0.35
#define IOGOV_COOLDOWN_SMB_S      1.00
#define IOGOV_CPU_SOFT_PCT        45.0
#define IOGOV_CPU_HARD_PCT        75.0
#define IOGOV_SLOW_LATENCY_MS     3.0
#define IOGOV_SMB_LATENCY_MS      15.0
#define IOGOV_CONGESTED_MS        100.0
#define IOGOV_SMB_SLOW_MS         40.0
#define IOGOV_SMB_FAST_MS         5.0
#define IOGOV_SMB_FAST_MBPS       20.0
#define IOGOV_SMB_SLOW_MBPS       3.0
#define IOGOV_LATENCY_BYTES       (256.0 * 1024.0)   /* a longer read's time is taken for each so many bytes */

static uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

static uint32_t max_u32(uint32_t a, uint32_t b) {
    return a > b ? a : b;
}

static uint32_t next_backoff(uint32_t current) {
    if (current < 500u) return 500u;
    if (current < 2000u) return 2000u;
    return 5000u;
}

static void refresh_effective_tier(rubraview_iogov_t *g) {
    if (g->base_tier == RUBRAVIEW_IO_REMOTE_SMB) {
        g->effective_tier = (g->ewma_latency_ms > IOGOV_CONGESTED_MS || g->consecutive_errors >= 2u)
            ? RUBRAVIEW_IO_CONGESTED
            : RUBRAVIEW_IO_REMOTE_SMB;
        return;
    }
    if (g->ewma_latency_ms > IOGOV_CONGESTED_MS || g->consecutive_errors >= 3u) {
        g->effective_tier = RUBRAVIEW_IO_CONGESTED;
    } else if (g->ewma_latency_ms > IOGOV_SMB_LATENCY_MS) {
        g->effective_tier = RUBRAVIEW_IO_REMOTE_SMB;
    } else if (g->base_tier == RUBRAVIEW_IO_SLOW_DISK || g->ewma_latency_ms > IOGOV_SLOW_LATENCY_MS) {
        g->effective_tier = RUBRAVIEW_IO_SLOW_DISK;
    } else {
        g->effective_tier = RUBRAVIEW_IO_FAST_SSD;
    }
}

void rubraview_iogov_init(rubraview_iogov_t *g, rubraview_io_tier_t base_tier, uint32_t cpu_cores) {
    if (!g) return;
    proven_sys_mem_set(g, 0, sizeof(*g));
    g->base_tier = (base_tier >= RUBRAVIEW_IO_FAST_SSD && base_tier <= RUBRAVIEW_IO_CONGESTED)
        ? base_tier : RUBRAVIEW_IO_SLOW_DISK;
    g->effective_tier = g->base_tier;
    g->cpu_cores = cpu_cores > 0 ? cpu_cores : 4u;
    g->last_nav_s = -10.0;
    g->prev_nav_s = -20.0;
}

void rubraview_iogov_set_base_tier(rubraview_iogov_t *g, rubraview_io_tier_t base_tier) {
    if (!g) return;
    rubraview_io_tier_t next = (base_tier >= RUBRAVIEW_IO_FAST_SSD && base_tier <= RUBRAVIEW_IO_CONGESTED)
        ? base_tier : RUBRAVIEW_IO_SLOW_DISK;
    if (next == g->base_tier) return;
    g->base_tier = next;
    /* Reset latency history when switching storage roots (e.g. SMB -> local SSD)
       so old remote measurements do not pin a fast drive in a slow tier. */
    g->ewma_latency_ms = 0.0;
    g->ewma_mbps = 0.0;
    g->consecutive_slow = 0;
    g->consecutive_errors = 0;
    g->backoff_ms = 0;
    g->has_io_sample = false;
    g->last_io_s = 0.0;
    g->effective_tier = next;
}

void rubraview_iogov_note_nav(rubraview_iogov_t *g, double now_s) {
    if (!g) return;
    g->prev_nav_s = g->last_nav_s;
    g->last_nav_s = now_s;
    double gap = g->last_nav_s - g->prev_nav_s;
    g->rapid_nav = (gap >= 0.0 && gap < IOGOV_RAPID_NAV_SECONDS);
}

bool rubraview_iogov_rapid_nav(const rubraview_iogov_t *g, double now_s) {
    if (!g || !g->rapid_nav) return false;
    double since = now_s - g->last_nav_s;
    return since >= 0.0 && since < IOGOV_RAPID_NAV_SECONDS;
}

void rubraview_iogov_note_io(rubraview_iogov_t *g, double now_s, double latency_ms, uint64_t bytes, bool ok) {
    if (!g) return;
    if (latency_ms < 0.0) latency_ms = 0.0;
    /* A sample got after the backoff speaks for the storage as it is now; what was measured before it is old. */
    bool probed = g->effective_tier == RUBRAVIEW_IO_CONGESTED && g->backoff_ms > 0u &&
                  (now_s - g->last_io_s) * 1000.0 >= (double)g->backoff_ms;
    g->last_io_s = now_s;
    double whole_ms = latency_ms;
    if ((double)bytes > IOGOV_LATENCY_BYTES) latency_ms *= IOGOV_LATENCY_BYTES / (double)bytes;
    if (!ok) {
        g->consecutive_errors++;
        g->backoff_ms = next_backoff(g->backoff_ms);
        refresh_effective_tier(g);
        return;
    }
    g->consecutive_errors = 0;
    if (!g->has_io_sample || probed) {
        g->ewma_latency_ms = latency_ms;
        g->has_io_sample = true;
    } else {
        g->ewma_latency_ms = (g->ewma_latency_ms * 3.0 + latency_ms) * 0.25;
    }
    if (bytes > 0 && whole_ms > 0.05) {
        double mbps = ((double)bytes / (1024.0 * 1024.0)) / (whole_ms / 1000.0);
        if (g->ewma_mbps <= 0.0) g->ewma_mbps = mbps;
        else g->ewma_mbps = (g->ewma_mbps * 3.0 + mbps) * 0.25;
    }
    if (latency_ms > IOGOV_CONGESTED_MS) {
        g->consecutive_slow++;
        g->backoff_ms = next_backoff(g->backoff_ms);
    } else {
        g->consecutive_slow = 0;
        if (g->ewma_latency_ms <= IOGOV_SMB_LATENCY_MS) g->backoff_ms = 0;
        else if (g->backoff_ms > 500u) g->backoff_ms /= 2u;
    }
    refresh_effective_tier(g);
}

rubraview_io_tier_t rubraview_iogov_effective_tier(const rubraview_iogov_t *g) {
    return g ? g->effective_tier : RUBRAVIEW_IO_SLOW_DISK;
}

static double effective_cpu(const rubraview_iogov_t *g, const rubraview_iogov_sample_t *s) {
    double cpu = -1.0;
    if (s) {
        if (s->cpu_system_pct >= 0.0) cpu = s->cpu_system_pct;
        if (s->cpu_process_pct > cpu) cpu = s->cpu_process_pct;
    }
    if (cpu < 0.0) cpu = g->last_cpu_pct;
    return cpu;
}

rubraview_iogov_decision_t rubraview_iogov_decide(const rubraview_iogov_t *g,
                                                  rubraview_io_prio_t prio,
                                                  const rubraview_iogov_sample_t *s) {
    rubraview_iogov_decision_t d = {
        .allow = true,
        .pause_ms = 0,
        .max_decode_workers = 1,
        .max_bg_workers = 1,
        .max_ahead = 1,
        .max_behind = 0,
        .allow_bg_crawl = false,
    };
    if (!g) return d;

    double now_s = s ? s->now_s : g->last_nav_s;
    double since_nav = now_s - g->last_nav_s;
    uint32_t p0 = s ? s->in_flight_p0 : 0;
    uint32_t p1 = s ? s->in_flight_p1 : 0;
    uint32_t bg = s ? s->in_flight_bg : 0;
    uint32_t total = p0 + p1 + bg;
    double cpu = effective_cpu(g, s);
    rubraview_io_tier_t tier = g->effective_tier;

    /* Fill baseline limits by storage tier. */
    if (tier == RUBRAVIEW_IO_FAST_SSD) {
        d.max_decode_workers = clamp_u32(g->cpu_cores / 2u, 2u, 4u);
        d.max_bg_workers = clamp_u32(g->cpu_cores / 4u, 2u, 4u);
        d.max_ahead = 8u;
        d.max_behind = 4u;
        d.allow_bg_crawl = true;
    } else if (tier == RUBRAVIEW_IO_SLOW_DISK) {
        d.max_decode_workers = 1u;
        d.max_bg_workers = 1u;
        d.max_ahead = 4u;
        d.max_behind = 2u;
        d.allow_bg_crawl = true;
    } else if (tier == RUBRAVIEW_IO_REMOTE_SMB) {
        d.max_decode_workers = 1u;
        d.max_bg_workers = 1u;
        d.allow_bg_crawl = false;
        if (g->has_io_sample && g->ewma_mbps >= IOGOV_SMB_FAST_MBPS && g->ewma_latency_ms < IOGOV_SMB_FAST_MS) {
            d.max_ahead = 2u;
            d.max_behind = 1u;
        } else if (g->ewma_latency_ms > IOGOV_SMB_SLOW_MS || (g->ewma_mbps > 0.0 && g->ewma_mbps < IOGOV_SMB_SLOW_MBPS)) {
            d.max_ahead = 1u;
            d.max_behind = 0u;
        } else {
            d.max_ahead = 1u;
            d.max_behind = 1u;
        }
    } else { /* RUBRAVIEW_IO_CONGESTED */
        d.max_decode_workers = 1u;
        d.max_bg_workers = 0u;
        d.max_ahead = 0u;
        d.max_behind = 0u;
        d.allow_bg_crawl = false;
    }

    /* P0 is never throttled. */
    if (prio == RUBRAVIEW_IO_P0_CURRENT) {
        d.allow = true;
        d.pause_ms = 0u;
        return d;
    }

    /* Active video start / seek grace or underrun stall: pause all background & speculative I/O. */
    if (s && (s->media_starting || s->media_stalled)) {
        d.allow_bg_crawl = false;
        d.allow = false;
        d.pause_ms = max_u32(d.pause_ms, 250u);
        return d;
    }

    /* Active video playback: enforce strict low-QoS background pacing so playback never stutters. */
    if (s && s->media_playing) {
        d.max_bg_workers = 1u;
        if (tier == RUBRAVIEW_IO_REMOTE_SMB) d.allow_bg_crawl = false;
        if (prio == RUBRAVIEW_IO_P3_BG) {
            if (p0 > 0u || cpu >= IOGOV_CPU_SOFT_PCT || bg >= 1u) {
                d.allow = false;
                d.pause_ms = 250u;
                return d;
            }
            d.pause_ms = (tier == RUBRAVIEW_IO_FAST_SSD) ? 120u
                       : (tier == RUBRAVIEW_IO_SLOW_DISK) ? 250u : 500u;
        } else if (prio == RUBRAVIEW_IO_P2_DEMAND) {
            if (p0 > 0u || bg >= 1u) {
                d.allow = false;
                d.pause_ms = 80u;
                return d;
            }
            if (tier != RUBRAVIEW_IO_FAST_SSD) d.pause_ms = 40u;
        }
    }

    /* Congested: everything except P0 waits, but one read at a time is tried once the backoff is over. Without it
       nothing would ever be measured again, and one slow read would hold everything back for good. */
    if (tier == RUBRAVIEW_IO_CONGESTED) {
        double wait_ms = (double)(g->backoff_ms ? g->backoff_ms : 500u);
        double since_ms = (now_s - g->last_io_s) * 1000.0;
        if (since_ms >= wait_ms || since_ms < 0.0) {
            d.max_ahead = 1u;
            d.max_bg_workers = 1u;
            d.allow = total == 0u;
            d.pause_ms = d.allow ? 0u : 50u;
            return d;
        }
        d.allow = false;
        double left = wait_ms - since_ms;
        d.pause_ms = left < 1.0 ? 1u : (uint32_t)(left + 0.5);
        return d;
    }

    /* Strict global single-flight on REMOTE_SMB. */
    if (tier == RUBRAVIEW_IO_REMOTE_SMB) {
        if (total >= 1u) {
            d.allow = false;
            d.pause_ms = max_u32(d.pause_ms, 50u);
            return d;
        }
        if (prio == RUBRAVIEW_IO_P3_BG) {
            if (since_nav < IOGOV_COOLDOWN_SMB_S) {
                d.allow = false;
                d.pause_ms = max_u32(d.pause_ms, 250u);
                return d;
            }
            if (cpu >= IOGOV_CPU_HARD_PCT) {
                d.allow = false;
                d.pause_ms = max_u32(d.pause_ms, 250u);
                return d;
            }
            double p = g->ewma_latency_ms * 2.0;
            uint32_t want = p < 50.0 ? 50u : (p > 500.0 ? 500u : (uint32_t)p);
            d.pause_ms = max_u32(d.pause_ms, want);
        }
        return d;
    }

    /* SLOW_DISK (HDD / removable): avoid competing seeks. */
    if (tier == RUBRAVIEW_IO_SLOW_DISK) {
        if (prio == RUBRAVIEW_IO_P1_NEIGHBOR) {
            if (p0 > 0u) {
                d.allow = false;
                d.pause_ms = max_u32(d.pause_ms, 25u);
            }
            return d;
        }
        if (prio == RUBRAVIEW_IO_P2_DEMAND) {
            if (p0 > 0u || bg >= d.max_bg_workers) {
                d.allow = false;
                d.pause_ms = max_u32(d.pause_ms, 25u);
            } else if (cpu >= IOGOV_CPU_HARD_PCT) {
                d.pause_ms = max_u32(d.pause_ms, 50u);
            }
            return d;
        }
        /* P3_BG */
        if (p0 + p1 > 0u || since_nav < IOGOV_COOLDOWN_SLOW_S || bg >= d.max_bg_workers) {
            d.allow = false;
            d.pause_ms = max_u32(d.pause_ms, 50u);
            return d;
        }
        if (cpu >= IOGOV_CPU_HARD_PCT) {
            d.allow = false;
            d.pause_ms = max_u32(d.pause_ms, 250u);
            return d;
        }
        d.pause_ms = max_u32(d.pause_ms, cpu >= IOGOV_CPU_SOFT_PCT ? 60u : 25u);
        return d;
    }

    /* FAST_SSD: responsive foreground + CPU-aware background. */
    if (prio == RUBRAVIEW_IO_P1_NEIGHBOR) {
        if (p1 >= d.max_decode_workers) {
            d.allow = false;
            d.pause_ms = max_u32(d.pause_ms, 10u);
        }
        return d;
    }
    if (prio == RUBRAVIEW_IO_P2_DEMAND) {
        if (cpu >= IOGOV_CPU_HARD_PCT) {
            d.max_bg_workers = 1u;
            d.pause_ms = max_u32(d.pause_ms, 50u);
        } else if (cpu >= IOGOV_CPU_SOFT_PCT) {
            d.max_bg_workers = 1u;
            d.pause_ms = max_u32(d.pause_ms, 20u);
        }
        if (bg >= d.max_bg_workers) {
            d.allow = false;
            d.pause_ms = max_u32(d.pause_ms, 20u);
        }
        return d;
    }
    /* P3_BG on FAST_SSD */
    if (p0 > 0u || since_nav < IOGOV_COOLDOWN_SSD_S) {
        d.allow = false;
        d.pause_ms = max_u32(d.pause_ms, 50u);
        return d;
    }
    if (cpu >= IOGOV_CPU_HARD_PCT) {
        d.allow = false;
        d.pause_ms = max_u32(d.pause_ms, 250u);
        return d;
    }
    if (cpu >= IOGOV_CPU_SOFT_PCT) {
        d.max_bg_workers = 1u;
        d.pause_ms = max_u32(d.pause_ms, 30u);
    }
    if (bg >= d.max_bg_workers) {
        d.allow = false;
        d.pause_ms = max_u32(d.pause_ms, 20u);
    }
    return d;
}
