/*
 * RV-393: Process-wide SMB-aware adaptive I/O & CPU governor runtime.
 *
 * All background I/O (decodepool workers, sibling folder facts/sizes, XMP
 * rating scans, thumbnail threads, film-ahead pre-open, and background folder
 * enumeration) shares this single arbiter so remote SMB shares and slow disks
 * never suffer concurrent request storms, and foreground image/video display
 * always preempts background work immediately.
 */
#include "app.h"
#include "rubraview/iogov.h"

static struct {
    SRWLOCK            lock;
    CONDITION_VARIABLE cv;
    bool               init;
    rubraview_iogov_t  gov;
    uint32_t           in_flight[4];
    bool               cpu_primed;
    double             cpu_sampled_at;
    uint64_t           prev_idle, prev_total, prev_proc;
    double             cpu_sys_pct, cpu_proc_pct;
    char               root_path[2048];
    size_t             root_len;
    bool               media_playing;
    bool               media_starting;
    double             media_busy_until_s;
    double             media_stalled_until_s;
} g_io = {
    .lock = SRWLOCK_INIT,
    .cv = CONDITION_VARIABLE_INIT,
};

static void io_ensure_init_locked(void) {
    if (g_io.init) return;
    g_io.init = true;
    rubraview_iogov_init(&g_io.gov, RUBRAVIEW_IO_SLOW_DISK, rubraview_pal_process_cpu_count());
    g_io.cpu_sys_pct = -1.0;
    g_io.cpu_proc_pct = -1.0;
    g_io.cpu_sampled_at = -10.0;
}

static void io_sample_cpu_locked(double now_s) {
    if (now_s - g_io.cpu_sampled_at < 0.25) return;
    g_io.cpu_sampled_at = now_s;
    uint64_t idle = 0, total = 0, proc = 0;
    if (!rubraview_pal_process_cpu_times(&idle, &total, &proc)) return;
    if (!g_io.cpu_primed) {
        g_io.prev_idle = idle;
        g_io.prev_total = total;
        g_io.prev_proc = proc;
        g_io.cpu_primed = true;
        return;
    }
    uint64_t d_total = total >= g_io.prev_total ? total - g_io.prev_total : 0;
    uint64_t d_idle = idle >= g_io.prev_idle ? idle - g_io.prev_idle : 0;
    uint64_t d_proc = proc >= g_io.prev_proc ? proc - g_io.prev_proc : 0;
    g_io.prev_idle = idle;
    g_io.prev_total = total;
    g_io.prev_proc = proc;
    if (d_total > 0) {
        uint64_t busy = d_total >= d_idle ? d_total - d_idle : 0;
        double sys_pct = (double)busy * 100.0 / (double)d_total;
        double proc_pct = (double)d_proc * 100.0 / (double)d_total;
        if (sys_pct < 0.0) sys_pct = 0.0;
        if (sys_pct > 100.0) sys_pct = 100.0;
        if (proc_pct < 0.0) proc_pct = 0.0;
        if (proc_pct > 100.0) proc_pct = 100.0;
        g_io.cpu_sys_pct = sys_pct;
        g_io.cpu_proc_pct = proc_pct;
        g_io.gov.last_cpu_pct = sys_pct > proc_pct ? sys_pct : proc_pct;
    }
}

static rubraview_iogov_sample_t io_make_sample_locked(double now_s) {
    io_sample_cpu_locked(now_s);
    return (rubraview_iogov_sample_t){
        .now_s = now_s,
        .cpu_system_pct = g_io.cpu_sys_pct,
        .cpu_process_pct = g_io.cpu_proc_pct,
        .in_flight_p0 = g_io.in_flight[RUBRAVIEW_IO_P0_CURRENT],
        .in_flight_p1 = g_io.in_flight[RUBRAVIEW_IO_P1_NEIGHBOR],
        .in_flight_bg = g_io.in_flight[RUBRAVIEW_IO_P2_DEMAND] + g_io.in_flight[RUBRAVIEW_IO_P3_BG],
        .media_playing = g_io.media_playing,
        .media_starting = g_io.media_starting || now_s < g_io.media_busy_until_s,
        .media_stalled = now_s < g_io.media_stalled_until_s,
    };
}

void iogov_rt_set_media_state(bool playing, bool starting) {
    AcquireSRWLockExclusive(&g_io.lock);
    io_ensure_init_locked();
    bool changed = (g_io.media_playing != playing) || (g_io.media_starting != starting);
    g_io.media_playing = playing;
    g_io.media_starting = starting;
    if (!playing) g_io.media_stalled_until_s = 0.0;
    if (changed && !starting) WakeAllConditionVariable(&g_io.cv);
    ReleaseSRWLockExclusive(&g_io.lock);
}

void iogov_rt_note_media_busy(double seconds) {
    if (seconds <= 0.0) return;
    double now = rubraview_pal_time_now_seconds();
    AcquireSRWLockExclusive(&g_io.lock);
    io_ensure_init_locked();
    double until = now + seconds;
    if (until > g_io.media_busy_until_s) g_io.media_busy_until_s = until;
    ReleaseSRWLockExclusive(&g_io.lock);
}

void iogov_rt_note_media_stalled(double seconds) {
    if (seconds <= 0.0) return;
    double now = rubraview_pal_time_now_seconds();
    AcquireSRWLockExclusive(&g_io.lock);
    io_ensure_init_locked();
    double until = now + seconds;
    if (until > g_io.media_stalled_until_s) g_io.media_stalled_until_s = until;
    ReleaseSRWLockExclusive(&g_io.lock);
}

void iogov_rt_set_path(proven_u8str_view_t path) {
    int32_t tier = rubraview_pal_storage_tier(path);
    AcquireSRWLockExclusive(&g_io.lock);
    io_ensure_init_locked();
    rubraview_iogov_set_base_tier(&g_io.gov, (rubraview_io_tier_t)tier);
    size_t n = path.size < sizeof(g_io.root_path) - 1 ? path.size : sizeof(g_io.root_path) - 1;
    if (n > 0) proven_sys_mem_copy(g_io.root_path, path.ptr, n);
    g_io.root_path[n] = '\0';
    g_io.root_len = n;
    WakeAllConditionVariable(&g_io.cv);
    ReleaseSRWLockExclusive(&g_io.lock);
}

void iogov_rt_note_nav(void) {
    double now = rubraview_pal_time_now_seconds();
    AcquireSRWLockExclusive(&g_io.lock);
    io_ensure_init_locked();
    rubraview_iogov_note_nav(&g_io.gov, now);
    ReleaseSRWLockExclusive(&g_io.lock);
}

bool iogov_rt_rapid_nav(void) {
    double now = rubraview_pal_time_now_seconds();
    AcquireSRWLockExclusive(&g_io.lock);
    io_ensure_init_locked();
    bool rapid = rubraview_iogov_rapid_nav(&g_io.gov, now);
    ReleaseSRWLockExclusive(&g_io.lock);
    return rapid;
}

void iogov_rt_wake_all(void) {
    AcquireSRWLockExclusive(&g_io.lock);
    io_ensure_init_locked();
    WakeAllConditionVariable(&g_io.cv);
    ReleaseSRWLockExclusive(&g_io.lock);
}

void iogov_rt_limits(size_t *max_ahead, size_t *max_behind, bool *allow_bg_crawl,
                     int32_t *effective_tier, double *ewma_latency_ms) {
    double now = rubraview_pal_time_now_seconds();
    AcquireSRWLockExclusive(&g_io.lock);
    io_ensure_init_locked();
    rubraview_iogov_sample_t s = io_make_sample_locked(now);
    rubraview_iogov_decision_t d = rubraview_iogov_decide(&g_io.gov, RUBRAVIEW_IO_P1_NEIGHBOR, &s);
    if (max_ahead) *max_ahead = d.max_ahead;
    if (max_behind) *max_behind = d.max_behind;
    if (allow_bg_crawl) *allow_bg_crawl = d.allow_bg_crawl;
    if (effective_tier) *effective_tier = (int32_t)g_io.gov.effective_tier;
    if (ewma_latency_ms) *ewma_latency_ms = g_io.gov.ewma_latency_ms;
    ReleaseSRWLockExclusive(&g_io.lock);
}

bool iogov_rt_allow_bg_crawl(void) {
    bool allow = false;
    iogov_rt_limits(NULL, NULL, &allow, NULL, NULL);
    return allow;
}

/* The governor asked once for `prio`, the lock held: counted in flight when it may read now. */
static bool io_try_locked(int32_t prio, rubraview_iogov_decision_t *d, bool *media_playing) {
    rubraview_iogov_sample_t s = io_make_sample_locked(rubraview_pal_time_now_seconds());
    *d = rubraview_iogov_decide(&g_io.gov, (rubraview_io_prio_t)prio, &s);
    if (media_playing) *media_playing = s.media_playing;
    return d->allow;
}

static int32_t io_prio(int32_t prio) { return prio < 0 ? 0 : prio > 3 ? 3 : prio; }

/* Never waits: false, and when to ask again, when `prio` may not read now. */
bool iogov_rt_try_acquire(int32_t prio, uint32_t *retry_ms) {
    prio = io_prio(prio);
    AcquireSRWLockExclusive(&g_io.lock);
    io_ensure_init_locked();
    rubraview_iogov_decision_t d;
    bool allow = io_try_locked(prio, &d, NULL);
    if (allow) g_io.in_flight[prio]++;
    if (retry_ms) *retry_ms = allow ? 0u : d.pause_ms > 0u ? d.pause_ms : 25u;
    ReleaseSRWLockExclusive(&g_io.lock);
    return allow;
}

/* `latency_ms` under 0: nothing was measured (no read of its own, or decoding and the shell in the same time). */
void iogov_rt_release(int32_t prio, double latency_ms, uint64_t bytes, bool ok) {
    prio = io_prio(prio);
    double now = rubraview_pal_time_now_seconds();
    AcquireSRWLockExclusive(&g_io.lock);
    io_ensure_init_locked();
    if (g_io.in_flight[prio] > 0) g_io.in_flight[prio]--;
    if (latency_ms >= 0.0) {
        rubraview_iogov_note_io(&g_io.gov, now, latency_ms, bytes, ok);
    }
    WakeAllConditionVariable(&g_io.cv);
    ReleaseSRWLockExclusive(&g_io.lock);
}

typedef bool (*io_stopped_fn)(void *flag);

/* A background reader's turn waited for. The flag is looked at with the lock held, and who sets it calls
   iogov_rt_wake_all after: a stop is never slept through. */
static bool io_pace(int32_t prio, io_stopped_fn stopped, void *flag, double max_wait_seconds) {
    prio = io_prio(prio);
    double until = max_wait_seconds > 0.0 ? rubraview_pal_time_now_seconds() + max_wait_seconds : 0.0;
    bool paced_delay = false, got = false;
    AcquireSRWLockExclusive(&g_io.lock);
    io_ensure_init_locked();
    while (!stopped(flag)) {
        rubraview_iogov_decision_t d;
        bool playing = false;
        if (until > 0.0 && rubraview_pal_time_now_seconds() >= until) {   /* waited long enough: read all the same */
            g_io.in_flight[prio]++;
            got = true;
            break;
        }
        if (io_try_locked(prio, &d, &playing)) {
            if (!paced_delay && d.pause_ms > 0 && (prio == RUBRAVIEW_IO_P3_BG || playing)) {
                paced_delay = true;
                SleepConditionVariableSRW(&g_io.cv, &g_io.lock, d.pause_ms > 500u ? 500u : (DWORD)d.pause_ms, 0);
                continue;
            }
            g_io.in_flight[prio]++;
            got = true;
            break;
        }
        DWORD wait_ms = d.pause_ms > 0 ? (DWORD)d.pause_ms : 25u;
        SleepConditionVariableSRW(&g_io.cv, &g_io.lock, wait_ms > 250u ? 250u : wait_ms, 0);
    }
    ReleaseSRWLockExclusive(&g_io.lock);
    return got;
}

static bool stopped_int(void *flag)  { return flag && atomic_load((atomic_int *)flag) != 0; }
static bool stopped_bool(void *flag) { return flag && atomic_load((atomic_bool *)flag); }

bool iogov_rt_pace_begin(void *ctx, bool hurried, atomic_int *stop_flag) {
    (void)ctx;
    return io_pace(hurried ? RUBRAVIEW_IO_P2_DEMAND : RUBRAVIEW_IO_P3_BG, stopped_int, stop_flag, 0.0);
}

/* RV-402: as pace_begin hurried, but no longer than that: a film that drops pictures says "stalled" as long as it
   plays, and what waited for the calm waited for its end. */
bool iogov_rt_pace_begin_within(atomic_int *stop_flag, double max_wait_seconds) {
    return io_pace(RUBRAVIEW_IO_P2_DEMAND, stopped_int, stop_flag, max_wait_seconds);
}

void iogov_rt_pace_end(void *ctx, bool hurried, double latency_ms, uint64_t bytes, bool ok) {
    (void)ctx;
    iogov_rt_release(hurried ? RUBRAVIEW_IO_P2_DEMAND : RUBRAVIEW_IO_P3_BG, latency_ms, bytes, ok);
}

bool iogov_rt_pace_bg_atomic(atomic_bool *stop_flag, int32_t prio) {
    return io_pace(prio, stopped_bool, stop_flag, 0.0);
}

/* The storage judged is the one being read: the open-file screen's folder while it is up, else what is open. */
void iogov_rt_follow(app_state_t *app) {
    proven_u8str_view_t path = { 0 };
    if (app->picker_open) {
        if (app->picker_arc_path) path = cstr(app->picker_arc_path);
        else if (!rubraview_picker_is_places(app->picker_dir) && !rubraview_picker_is_recent(app->picker_dir)) path = app->picker_dir;
    } else if (app->source.archive_path.size > 0) {
        path = app->source.archive_path;
    } else {
        path = current_file_path(app);
        if (rubraview_stream_is_address(path)) return;
        path = rubraview_path_dirname(path);
    }
    if (path.size == 0 || path.size >= sizeof g_io.root_path) return;
    if (path.size == g_io.root_len && proven_sys_mem_cmp(path.ptr, g_io.root_path, path.size) == 0) return;   /* the UI thread alone writes it */
    iogov_rt_set_path(path);
}

uint32_t iogov_rt_bg_pause_ms(void) {
    double now = rubraview_pal_time_now_seconds();
    AcquireSRWLockExclusive(&g_io.lock);
    io_ensure_init_locked();
    rubraview_iogov_sample_t s = io_make_sample_locked(now);
    rubraview_iogov_decision_t d = rubraview_iogov_decide(&g_io.gov, RUBRAVIEW_IO_P3_BG, &s);
    ReleaseSRWLockExclusive(&g_io.lock);
    return d.pause_ms;
}
