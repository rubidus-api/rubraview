/*
 * RV-393: Asynchronous off-UI-thread image decode worker pool.
 *
 * Workers own their own COM apartment (COINIT_MULTITHREADED) and their own
 * _Thread_local IWICImagingFactory (pal_image_wic.c). They read, decode,
 * orient, colour-manage, and optionally downscale folder images into
 * premultiplied BGRA32 buffers, handing finished pixels to the UI thread for
 * a single-shot Direct2D bitmap upload.
 *
 * All I/O passes through iogov_rt so SMB shares stay strictly single-flight
 * and background precache always yields to foreground page turns and seeks.
 */
#include "app.h"
#include "rubraview/decodeq.h"
#include "rubraview/iogov.h"

#define DECODE_WORKERS_MAX   4
#define DECODE_RESULTS_MAX   16
#define DECODE_RESULT_BUDGET (128u * 1024u * 1024u)

typedef struct dp_path {
    uint32_t generation;
    size_t   page_index;
    char     path[2048];
    size_t   path_len;
    bool     used;
} dp_path_t;

typedef struct dp_result {
    uint32_t                  source_serial;
    uint32_t                  generation;
    size_t                    page_index;
    bool                      upgrade;
    char                      path[2048];
    size_t                    path_len;
    rubraview_decoded_image_t img;
} dp_result_t;

typedef struct decode_pool {
    SRWLOCK            lock;
    CONDITION_VARIABLE wake_worker;
    CONDITION_VARIABLE wake_ui_wait;
    HANDLE             threads[DECODE_WORKERS_MAX];
    int                thread_count;
    volatile LONG      stop;
    uint32_t           source_serial;
    int32_t            max_gpu_side;
    rubraview_window_t *window;

    rubraview_decodeq_t queue;
    dp_path_t           paths[RUBRAVIEW_DECODEQ_CAP];
    size_t              in_flight_pages[DECODE_WORKERS_MAX];
    bool                in_flight_upgrade[DECODE_WORKERS_MAX];
    bool                in_flight_used[DECODE_WORKERS_MAX];
    bool                in_flight_arc[DECODE_WORKERS_MAX];   /* RV-398: reading the open archive (its source, under its lock) */
    app_state_t        *app;                                 /* for that archive alone */

    dp_result_t results[DECODE_RESULTS_MAX];
    size_t      result_head;
    size_t      result_count;
    size_t      result_bytes;
} decode_pool_t;

static decode_pool_t *g_pool = NULL;

static int32_t prio_to_iogov(uint8_t qprio) {
    if (qprio == 0u) return RUBRAVIEW_IO_P0_CURRENT;
    if (qprio <= 3u) return RUBRAVIEW_IO_P1_NEIGHBOR;
    return RUBRAVIEW_IO_P3_BG;
}

static bool dp_page_in_flight_locked(const decode_pool_t *p, size_t page_index, bool want_upgrade) {
    for (int i = 0; i < DECODE_WORKERS_MAX; ++i) {
        if (!p->in_flight_used[i] || p->in_flight_pages[i] != page_index) continue;
        if (!want_upgrade || p->in_flight_upgrade[i]) return true;
    }
    return false;
}

static bool dp_page_in_results_locked(const decode_pool_t *p, size_t page_index, uint32_t serial, bool want_upgrade) {
    for (size_t i = 0; i < p->result_count; ++i) {
        const dp_result_t *r = &p->results[(p->result_head + i) % DECODE_RESULTS_MAX];
        if (r->source_serial != serial || r->page_index != page_index) continue;
        if (!want_upgrade || r->upgrade || !r->img.preview) return true;
    }
    return false;
}

static void dp_store_path_locked(decode_pool_t *p, uint32_t gen, size_t page_index, proven_u8str_view_t path) {
    if (path.size >= sizeof(p->paths[0].path)) return;   /* empty: a page of the open archive */
    int free_slot = -1;
    for (int i = 0; i < RUBRAVIEW_DECODEQ_CAP; ++i) {
        if (p->paths[i].used && p->paths[i].generation == gen && p->paths[i].page_index == page_index) {
            return;
        }
        if (!p->paths[i].used && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) {
        for (int i = 0; i < RUBRAVIEW_DECODEQ_CAP; ++i) {
            if (p->paths[i].generation != gen) { free_slot = i; break; }
        }
    }
    if (free_slot < 0) return;
    if (path.size > 0) proven_sys_mem_copy(p->paths[free_slot].path, path.ptr, path.size);
    p->paths[free_slot].path[path.size] = '\0';
    p->paths[free_slot].path_len = path.size;
    p->paths[free_slot].generation = gen;
    p->paths[free_slot].page_index = page_index;
    p->paths[free_slot].used = true;
}

static bool dp_take_path_locked(decode_pool_t *p, uint32_t gen, size_t page_index,
                                char out_path[2048], size_t *out_len) {
    for (int i = 0; i < RUBRAVIEW_DECODEQ_CAP; ++i) {
        if (p->paths[i].used && p->paths[i].generation == gen && p->paths[i].page_index == page_index) {
            proven_sys_mem_copy(out_path, p->paths[i].path, p->paths[i].path_len + 1u);
            *out_len = p->paths[i].path_len;
            p->paths[i].used = false;
            return true;
        }
    }
    return false;
}

static void dp_drop_results_locked(decode_pool_t *p, uint32_t min_serial) {
    size_t kept = 0;
    size_t new_bytes = 0;
    dp_result_t tmp[DECODE_RESULTS_MAX];
    for (size_t i = 0; i < p->result_count; ++i) {
        dp_result_t r = p->results[(p->result_head + i) % DECODE_RESULTS_MAX];
        if (r.source_serial < min_serial) {
            rubraview_pal_image_decoded_free(&r.img);
        } else {
            if (r.img.bgra) new_bytes += (size_t)r.img.width * (size_t)r.img.height * 4u;
            tmp[kept++] = r;
        }
    }
    for (size_t i = 0; i < kept; ++i) p->results[i] = tmp[i];
    p->result_head = 0;
    p->result_count = kept;
    p->result_bytes = new_bytes;
}

/* One worker is always left for the page on screen: the others never all read ahead. */
static bool dp_worker_free_for_locked(const decode_pool_t *p, uint8_t priority) {
    if (priority == 0u || p->thread_count < 2) return true;
    int busy = 0;
    for (int i = 0; i < DECODE_WORKERS_MAX; ++i) busy += p->in_flight_used[i] ? 1 : 0;
    return busy + 1 < p->thread_count;
}

static int32_t dp_gpu_side(app_state_t *app) {
    int32_t side = rubraview_pal_render_max_bitmap_side(app->renderer);
    return side > 0 ? side : 16384;
}

static size_t dp_busy_locked(const decode_pool_t *p) {
    size_t busy = 0;
    for (int i = 0; i < DECODE_WORKERS_MAX; ++i) busy += p->in_flight_used[i] ? 1u : 0u;
    return busy;
}

static DWORD WINAPI dp_worker(LPVOID arg) {
    int slot = (int)(uintptr_t)arg;
    decode_pool_t *p = g_pool;
    HRESULT com = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    for (;;) {
        rubraview_decode_req_t req;
        char path_buf[2048];
        size_t path_len = 0;
        uint32_t serial = 0;
        int32_t max_gpu = 16384;
        bool have = false;

        int32_t io_prio = 0;
        AcquireSRWLockExclusive(&p->lock);
        while (!InterlockedCompareExchange(&p->stop, 0, 0)) {
            DWORD wait_ms = 100;
            /* RV-411 (RFC-0017 F-17): a place is kept for what each worker has in hand, so none is made and dropped */
            if (p->result_count + dp_busy_locked(p) < DECODE_RESULTS_MAX && p->result_bytes < DECODE_RESULT_BUDGET &&
                rubraview_decodeq_peek(&p->queue, &req) && dp_worker_free_for_locked(p, req.priority)) {
                /* The disk's turn is asked for with the request still queued: refused, it waits there, where a page
                   turned to goes before it and a new plan can drop it; no worker is held by it. */
                uint32_t retry_ms = 0;
                io_prio = prio_to_iogov(req.priority);
                if (iogov_rt_try_acquire(io_prio, &retry_ms)) {
                    (void)rubraview_decodeq_pop(&p->queue, &req);
                    if (dp_take_path_locked(p, req.generation, req.page_index, path_buf, &path_len)) {
                        serial = p->source_serial;
                        max_gpu = p->max_gpu_side;
                        p->in_flight_pages[slot] = req.page_index;
                        p->in_flight_upgrade[slot] = req.upgrade;
                        p->in_flight_used[slot] = true;
                        p->in_flight_arc[slot] = path_len == 0;
                        have = true;
                        break;
                    }
                    iogov_rt_release(io_prio, -1.0, 0, true);
                    continue;
                }
                wait_ms = retry_ms < 10u ? 10u : retry_ms > 50u ? 50u : (DWORD)retry_ms;
            }
            SleepConditionVariableSRW(&p->wake_worker, &p->lock, wait_ms, 0);
        }
        ReleaseSRWLockExclusive(&p->lock);

        if (!have) break;

        rubraview_decoded_image_t img = { .exif_orientation = 1 };
        if (path_len > 0) {
            img = rubraview_pal_image_decode_bgra(rubraview_bytes_view(path_buf, path_len), (proven_mem_view_t){0},
                                                  true, req.max_side, max_gpu);
            /* Bytes read that are no picture are no fault of the storage. */
            iogov_rt_release(io_prio, img.io_ms, img.io_bytes, img.ok || img.io_bytes > 0);
        } else {
            /* RV-398: a page of the archive: its bytes taken out here, then the source let go before they are decoded.
               Unpacking is in that time, so it says nothing of the storage. */
            void *mem = NULL;
            rubraview_page_bytes_t bytes = page_read_owned(&p->app->source, &p->app->source_lock, req.page_index, &mem);
            iogov_rt_release(io_prio, -1.0, 0, true);
            AcquireSRWLockExclusive(&p->lock);
            p->in_flight_arc[slot] = false;
            WakeAllConditionVariable(&p->wake_ui_wait);
            ReleaseSRWLockExclusive(&p->lock);
            if (bytes.ok) {
                proven_mem_view_t data = rubraview_mem_view((const uint8_t *)bytes.data.ptr, bytes.data.size);
                img = rubraview_pal_image_decode_bgra(PROVEN_LIT(""), data, true, req.max_side, max_gpu);
                /* Windows counts one frame of an APNG, an AVIF or a JPEG XL that moves: the bytes say (D-98). */
                if (!img.animated && img.frame_count <= 1u) img.animated = rubraview_image_is_animated(data);
            }
            rubraview_free(mem);
        }

        rubraview_window_t *wake = NULL;
        AcquireSRWLockExclusive(&p->lock);
        size_t page_index = p->in_flight_pages[slot];   /* where the page is now: decodepool_remap_index may have moved it */
        p->in_flight_used[slot] = false;
        p->in_flight_upgrade[slot] = false;
        if (!InterlockedCompareExchange(&p->stop, 0, 0) && p->source_serial == serial && p->result_count < DECODE_RESULTS_MAX) {
            size_t tail = (p->result_head + p->result_count) % DECODE_RESULTS_MAX;
            dp_result_t *slot_res = &p->results[tail];
            slot_res->source_serial = serial;
            slot_res->generation = req.generation;
            slot_res->page_index = page_index;
            slot_res->upgrade = req.upgrade;
            slot_res->img = img;
            slot_res->path_len = path_len;
            if (path_len > 0) proven_sys_mem_copy(slot_res->path, path_buf, path_len + 1u);
            else slot_res->path[0] = '\0';
            p->result_count++;
            if (img.bgra) p->result_bytes += (size_t)img.width * (size_t)img.height * 4u;
            wake = p->window;
            img.bgra = NULL;
        } else {
            rubraview_pal_image_decoded_free(&img);
        }
        WakeAllConditionVariable(&p->wake_ui_wait);
        WakeAllConditionVariable(&p->wake_worker);   /* its turn at the disk is free */
        ReleaseSRWLockExclusive(&p->lock);

        if (wake) rubraview_pal_window_wake(wake);
    }

    rubraview_pal_image_thread_end();
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}

static bool dp_ensure_started(app_state_t *app) {
    if (g_pool) return true;
    decode_pool_t *p = (decode_pool_t*)rubraview_alloc_zero(1, sizeof(*p));
    if (!p) return false;
    InitializeSRWLock(&p->lock);
    InitializeConditionVariable(&p->wake_worker);
    InitializeConditionVariable(&p->wake_ui_wait);
    rubraview_decodeq_init(&p->queue);
    p->window = app->window;
    p->app = app;
    p->max_gpu_side = dp_gpu_side(app);
    p->source_serial = app->source_serial;
    g_pool = p;

    uint32_t cores = rubraview_pal_process_cpu_count();
    int want = (int)(cores / 2u);
    if (want < 2) want = 2;
    if (want > DECODE_WORKERS_MAX) want = DECODE_WORKERS_MAX;
    for (int i = 0; i < want; ++i) {
        p->threads[i] = CreateThread(NULL, 0, dp_worker, (LPVOID)(uintptr_t)i, 0, NULL);
        if (!p->threads[i]) break;
        SetThreadPriority(p->threads[i], THREAD_PRIORITY_BELOW_NORMAL);
        AcquireSRWLockExclusive(&p->lock);   /* the ones begun already read it */
        p->thread_count++;
        ReleaseSRWLockExclusive(&p->lock);
    }
    if (p->thread_count == 0) {
        rubraview_free(p);
        g_pool = NULL;
        return false;
    }
    return true;
}

void decodepool_stop(void) {
    decode_pool_t *p = g_pool;
    if (!p) return;
    InterlockedExchange(&p->stop, 1);
    AcquireSRWLockExclusive(&p->lock);
    WakeAllConditionVariable(&p->wake_worker);
    WakeAllConditionVariable(&p->wake_ui_wait);
    ReleaseSRWLockExclusive(&p->lock);
    iogov_rt_wake_all();
    if (p->thread_count > 0) {
        /* A read stuck on a share is cut short; asked again, as a worker may only now be starting one. */
        bool ended = false;
        for (int tries = 0; tries < 30 && !ended; ++tries) {
            ended = WaitForMultipleObjects((DWORD)p->thread_count, p->threads, TRUE, 100) == WAIT_OBJECT_0;
            for (int i = 0; !ended && i < p->thread_count; ++i) (void)CancelSynchronousIo(p->threads[i]);
        }
        for (int i = 0; i < p->thread_count; ++i) CloseHandle(p->threads[i]);
        if (!ended) { g_pool = NULL; return; }   /* a worker still holds `p`: left, not freed under it */
    }
    dp_drop_results_locked(p, UINT32_MAX);
    rubraview_free(p);
    g_pool = NULL;
}

void decodepool_reset_source(app_state_t *app) {
    if (!g_pool) return;
    AcquireSRWLockExclusive(&g_pool->lock);
    g_pool->source_serial = app->source_serial;
    g_pool->window = app->window;
    rubraview_decodeq_bump_gen(&g_pool->queue, 0);
    for (int i = 0; i < RUBRAVIEW_DECODEQ_CAP; ++i) g_pool->paths[i].used = false;
    dp_drop_results_locked(g_pool, app->source_serial);
    WakeAllConditionVariable(&g_pool->wake_worker);
    ReleaseSRWLockExclusive(&g_pool->lock);
}

/* RV-398: no worker reads the open archive any more. Called with its queue emptied (decodepool_reset_source), before
   the archive is closed; a read under way is cut short, a chunk at most. */
void decodepool_leave_archive(app_state_t *app) {
    decode_pool_t *p = g_pool;
    if (!p) return;
    bool told = false;
    AcquireSRWLockExclusive(&p->lock);
    for (;;) {
        bool busy = false;
        for (int i = 0; i < DECODE_WORKERS_MAX; ++i) busy = busy || p->in_flight_arc[i];
        if (!busy) break;
        if (!told) { rubraview_page_source_cancel(&app->source, true); told = true; }
        SleepConditionVariableSRW(&p->wake_ui_wait, &p->lock, 50, 0);
    }
    ReleaseSRWLockExclusive(&p->lock);
    if (told) rubraview_page_source_cancel(&app->source, false);
}

/* RV-398: a quick preview with half as many pixels again a side as it covers on screen is as good as the whole picture
   there: the whole one is read when it is shown larger. Not drawn yet: nothing says it is wanted. */
bool preview_suffices(const app_state_t *app, int32_t index) {
    if (index < 0 || (size_t)index >= page_count(app)) return true;
    const app_page_t *pg = &app->pages[index];
    return pg->preview && pg->drawn_scale * 1.5 <= 1.0;
}

int32_t decodepool_preview_side(app_state_t *app) {
    int32_t w = 0, h = 0;
    rubraview_pal_window_get_size(app->window, &w, &h);
    int32_t m = w > h ? w : h;
    if (m < 1280) m = 1280;
    if (m > 1920) m = 1920;
    return m;
}

static bool dp_query_full(void *ctx, size_t idx) {
    const app_state_t *app = (const app_state_t*)ctx;
    if (idx >= page_count(app)) return true;
    const app_page_t *pg = &app->pages[idx];
    if (pg->failed) return true;
    if (is_media_path(app->source.pages[idx].path)) return true;
    if (is_text_path(app->source.pages[idx].path) || is_text_path(app->source.pages[idx].name)) return true;
    if (list_row_is_book(app, idx)) return true;
    return pg->loaded && (!pg->preview || pg->upgrade_failed);   /* RV-395: what is had is all there is */
}

static bool dp_query_preview(void *ctx, size_t idx) {
    const app_state_t *app = (const app_state_t*)ctx;
    if (idx >= page_count(app)) return false;
    const app_page_t *pg = &app->pages[idx];
    return pg->loaded && pg->preview;
}

bool decodepool_submit_one(app_state_t *app, size_t page_index, int32_t max_side, uint8_t priority, bool upgrade) {
    if (page_index >= page_count(app)) return false;
    proven_u8str_view_t path = app->source.pages[page_index].path;
    if (!page_pooled(app, page_index) || path.size >= sizeof(((decode_pool_t *)0)->paths[0].path)) return false;
    if (is_media_path(path) || is_text_path(path) || is_text_path(app->source.pages[page_index].name)) return false;
    if (list_row_is_book(app, page_index)) return false;
    if (!dp_ensure_started(app)) return false;

    AcquireSRWLockExclusive(&g_pool->lock);
    if (g_pool->source_serial != app->source_serial) {
        g_pool->source_serial = app->source_serial;
        dp_drop_results_locked(g_pool, app->source_serial);
    }
    if (dp_page_in_flight_locked(g_pool, page_index, upgrade) ||
        dp_page_in_results_locked(g_pool, page_index, app->source_serial, upgrade)) {
        ReleaseSRWLockExclusive(&g_pool->lock);
        return true;
    }
    uint32_t gen = g_pool->queue.generation;
    rubraview_decode_req_t req = {
        .generation = gen,
        .page_index = page_index,
        .max_side = max_side,
        .priority = priority,
        .upgrade = upgrade,
    };
    bool pushed = rubraview_decodeq_push(&g_pool->queue, &req);
    if (pushed) dp_store_path_locked(g_pool, gen, page_index, path);
    WakeAllConditionVariable(&g_pool->wake_worker);
    ReleaseSRWLockExclusive(&g_pool->lock);
    return pushed;
}

void decodepool_plan(app_state_t *app, size_t current, int32_t direction, size_t want_ahead, size_t want_behind) {
    if (page_count(app) == 0 || current >= page_count(app)) return;
    if (!source_pooled(app)) return;
    if (!dp_ensure_started(app)) return;

    size_t cap_ahead = want_ahead, cap_behind = want_behind;
    int32_t tier = 0;
    iogov_rt_limits(&cap_ahead, &cap_behind, NULL, &tier, NULL);
    if (want_ahead > cap_ahead) want_ahead = cap_ahead;
    if (want_behind > cap_behind) want_behind = cap_behind;

    int32_t pside = decodepool_preview_side(app);
    /* Wait briefly before queuing current full-res upgrade while rapidly flipping */
    bool rapid = iogov_rt_rapid_nav();

    AcquireSRWLockExclusive(&g_pool->lock);
    g_pool->source_serial = app->source_serial;
    g_pool->window = app->window;
    g_pool->max_gpu_side = dp_gpu_side(app);
    for (size_t i = 0; i < g_pool->queue.count; ++i) {   /* an upgrade dropped with the old plan can be asked for again */
        size_t idx = g_pool->queue.items[i].page_index;
        if (g_pool->queue.items[i].upgrade && idx < page_count(app)) app->pages[idx].preview_upgrading = false;
    }
    uint32_t gen = rubraview_decodeq_bump_gen(&g_pool->queue, current);
    for (int i = 0; i < RUBRAVIEW_DECODEQ_CAP; ++i) g_pool->paths[i].used = false;

    rubraview_decode_req_t plan[RUBRAVIEW_DECODEQ_CAP];
    size_t n = rubraview_decodeq_plan_ring(current, page_count(app), direction,
                                           want_ahead, want_behind, pside, gen,
                                           dp_query_full, dp_query_preview, app,
                                           plan, RUBRAVIEW_DECODEQ_CAP);
    for (size_t i = 0; i < n; ++i) {
        size_t idx = plan[i].page_index;
        if (plan[i].upgrade && ((rapid && app->zoom <= 1.05) || preview_suffices(app, (int32_t)idx))) continue;
        proven_u8str_view_t path = app->source.pages[idx].path;
        if (!page_pooled(app, idx) || path.size >= sizeof(g_pool->paths[0].path)) continue;
        if (is_media_path(path) || is_text_path(path) || is_text_path(app->source.pages[idx].name)) continue;
        if (list_row_is_book(app, idx)) continue;
        if (dp_page_in_flight_locked(g_pool, idx, plan[i].upgrade) ||
            dp_page_in_results_locked(g_pool, idx, app->source_serial, plan[i].upgrade)) continue;
        if (rubraview_decodeq_push(&g_pool->queue, &plan[i])) {
            dp_store_path_locked(g_pool, gen, idx, path);
        }
    }
    WakeAllConditionVariable(&g_pool->wake_worker);
    ReleaseSRWLockExclusive(&g_pool->lock);
}

bool decodepool_wait_brief(app_state_t *app, size_t page_index, uint32_t timeout_ms) {
    if (!g_pool || timeout_ms == 0) return false;
    double deadline = rubraview_pal_time_now_seconds() + (double)timeout_ms / 1000.0;
    AcquireSRWLockExclusive(&g_pool->lock);
    for (;;) {
        if (dp_page_in_results_locked(g_pool, page_index, app->source_serial, false)) {
            ReleaseSRWLockExclusive(&g_pool->lock);
            return true;
        }
        double left = deadline - rubraview_pal_time_now_seconds();
        if (left <= 0.0) break;
        DWORD ms = (DWORD)(left * 1000.0 + 0.5);
        if (ms < 1u) ms = 1u;
        SleepConditionVariableSRW(&g_pool->wake_ui_wait, &g_pool->lock, ms, 0);
    }
    ReleaseSRWLockExclusive(&g_pool->lock);
    return false;
}

bool decodepool_take(app_state_t *app, size_t max_uploads) {
    if (!g_pool || max_uploads == 0) return false;
    size_t uploaded = 0;
    bool took_any = false;
    while (uploaded < max_uploads) {
        dp_result_t r;
        AcquireSRWLockExclusive(&g_pool->lock);
        if (g_pool->result_count == 0) {
            ReleaseSRWLockExclusive(&g_pool->lock);
            break;
        }
        r = g_pool->results[g_pool->result_head];
        g_pool->result_head = (g_pool->result_head + 1u) % DECODE_RESULTS_MAX;
        g_pool->result_count--;
        if (r.img.bgra) {
            size_t b = (size_t)r.img.width * (size_t)r.img.height * 4u;
            g_pool->result_bytes = g_pool->result_bytes >= b ? g_pool->result_bytes - b : 0;
        }
        WakeAllConditionVariable(&g_pool->wake_worker);
        ReleaseSRWLockExclusive(&g_pool->lock);

        took_any = true;
        if (r.source_serial != app->source_serial || r.page_index >= page_count(app)) {
            rubraview_pal_image_decoded_free(&r.img);
            continue;
        }
        bool of_archive = app->source.kind != RUBRAVIEW_PAGE_SOURCE_FOLDER;   /* the serial says it is this one */
        if (of_archive ? r.path_len != 0 : r.path_len == 0 || !rubraview_path_same(app->source.pages[r.page_index].path, rubraview_bytes_view(r.path, r.path_len))) {
            rubraview_pal_image_decoded_free(&r.img);
            continue;
        }

        app_page_t *page = &app->pages[r.page_index];
        if (!r.img.ok || !r.img.bgra) {
            bool moves = r.img.animated;
            if (!page->loaded) page->failed = true;
            else page->upgrade_failed = true;
            page->preview_upgrading = false;
            rubraview_pal_image_decoded_free(&r.img);
            if (of_archive && rubraview_pal_fs_mapping_lost(&app->archive_map))
                osd_say(app, TU8("the archive is no longer there (its drive went away)"));
            if (moves && !page->loaded && (int32_t)r.page_index == current_page_index(app)) {
                /* Windows has no codec for its first picture; the animation's own reader may. */
                page->animated = true;
                animation_prepare(app);
                if (page->loaded) page->failed = false;
            }
            continue;
        }

        /* Don't downgrade a loaded full-res page with a late preview result. */
        if (page->loaded && !page->preview && r.img.preview) {
            rubraview_pal_image_decoded_free(&r.img);
            continue;
        }

        rubraview_texture_t *tex = rubraview_pal_texture_create_pbgra(
            app->renderer, r.img.width, r.img.height, r.img.bgra, r.img.width * 4);
        if (!tex) {
            /* The card would not take it: a smaller one once, and then no larger one is asked for. */
            int32_t side = decodepool_preview_side(app);
            bool smaller = !page->loaded && !page->upgrade_failed && (r.img.width > side || r.img.height > side);
            rubraview_pal_image_decoded_free(&r.img);
            page->upgrade_failed = true;
            page->preview_upgrading = false;
            if (!page->loaded && !(smaller && decodepool_submit_one(app, r.page_index, side, 0u, false))) page->failed = true;
            continue;
        }

        if (page->texture) rubraview_pal_texture_destroy(page->texture);
        page->texture = tex;
        page->width = r.img.width;
        page->height = r.img.height;
        page->full_width = r.img.full_width;
        page->full_height = r.img.full_height;
        page->reduced = r.img.reduced;
        page->preview = r.img.preview;
        page->preview_upgrading = false;
        page->frame_count = r.img.frame_count;
        page->animated = r.img.animated;
        page->meta_known = true;
        page->loaded = true;
        page->failed = false;
        rubraview_pal_image_decoded_free(&r.img);

        int32_t pw = picture_w(page), ph = picture_h(page);
        if (app->layout_opts.mode != RUBRAVIEW_PAGE_LAYOUT_SINGLE &&
            (page->seen_w != pw || page->seen_h != ph || page->animated)) {
            app->needs_relayout = true;
        }
        page->seen_w = pw;
        page->seen_h = ph;

        if ((int32_t)r.page_index == current_page_index(app)) {
            app->media_new_picture = true;
            if (page->animated || page->frame_count > 1u) {
                if (!app->anim_active || app->anim_page != (int32_t)r.page_index) animation_prepare(app);
            }
        }
        uploaded++;
    }
    return took_any;
}

bool decodepool_has_pending(void) {
    if (!g_pool) return false;
    AcquireSRWLockExclusive(&g_pool->lock);
    bool busy = (g_pool->queue.count > 0 || g_pool->result_count > 0);
    for (int i = 0; !busy && i < DECODE_WORKERS_MAX; ++i) busy = g_pool->in_flight_used[i];
    ReleaseSRWLockExclusive(&g_pool->lock);
    return busy;
}

void decodepool_remap_index(app_state_t *app, size_t old_index, size_t new_index) {
    if (!g_pool) return;
    AcquireSRWLockExclusive(&g_pool->lock);
    for (size_t i = 0; i < g_pool->result_count; ++i) {
        dp_result_t *r = &g_pool->results[(g_pool->result_head + i) % DECODE_RESULTS_MAX];
        if (r->source_serial == app->source_serial && r->page_index == old_index) {
            r->page_index = new_index;
        }
    }
    if (g_pool->source_serial == app->source_serial) {
        for (int i = 0; i < DECODE_WORKERS_MAX; ++i) {
            if (g_pool->in_flight_used[i] && g_pool->in_flight_pages[i] == old_index) {
                g_pool->in_flight_pages[i] = new_index;
            }
        }
        if (g_pool->queue.current_page == old_index) g_pool->queue.current_page = new_index;
        for (size_t i = 0; i < g_pool->queue.count; ++i) {
            if (g_pool->queue.items[i].page_index == old_index) {
                g_pool->queue.items[i].page_index = new_index;
            }
        }
        for (int i = 0; i < RUBRAVIEW_DECODEQ_CAP; ++i) {
            if (g_pool->paths[i].used && g_pool->paths[i].page_index == old_index) {
                g_pool->paths[i].page_index = new_index;
            }
        }
    }
    ReleaseSRWLockExclusive(&g_pool->lock);
}
