/*
 * An archive page's bytes for its tiles and its thumbnails, read off the UI thread (R467.1, RV-420). The archive may
 * be mapped from a slow share, and its lock held by the decode pool's read-ahead: read here, the window stood still for
 * as long as both took. One read at a time for each asker; what comes for nobody now is freed by whoever takes it.
 */
#include "app.h"

struct page_fetch {
    rubraview_page_source_t *source;
    SRWLOCK *lock;
    rubraview_window_t *wake;
    HANDLE thread;
    size_t index;
    uint32_t tag;
    uint8_t *data;
    size_t size;
    volatile LONG done;
};

static DWORD WINAPI fetch_run(LPVOID param) {
    page_fetch_t *f = (page_fetch_t *)param;
    void *mem = NULL;
    rubraview_page_bytes_t bytes = page_read_owned(f->source, f->lock, f->index, &mem);
    if (bytes.ok && !bytes.from_disk && bytes.data.size > 0 && (f->data = (uint8_t *)rubraview_alloc(bytes.data.size)) != NULL) {
        proven_sys_mem_copy(f->data, bytes.data.ptr, bytes.data.size);
        f->size = bytes.data.size;
    }
    rubraview_free(mem);
    InterlockedExchange(&f->done, 1);
    rubraview_pal_window_wake(f->wake);
    return 0;
}

/* Is one reading now? One that has ended and waits to be taken reads nothing any more. */
bool page_fetch_any(const app_state_t *app) {
    for (size_t i = 0; i < PAGE_FETCH_COUNT; ++i)
        if (app->page_fetch[i] && !InterlockedCompareExchange(&app->page_fetch[i]->done, 0, 0)) return true;
    return false;
}

page_fetch_answer_t page_fetch_start(app_state_t *app, page_fetch_who_t who, size_t index, uint32_t tag) {
    if (app->page_fetch[who]) return PAGE_FETCH_LATER;
    /* A solid archive is read along one stream: where it stands can be asked only while nothing reads it. */
    if (!app->source.direct && (app->page_job || page_fetch_any(app))) return PAGE_FETCH_LATER;
    if (page_read_cost(app, index) > PAGE_JOB_MIN_COST && !app->page_job) return PAGE_FETCH_NOT;   /* far inside a streamed block */
    page_fetch_t *f = (page_fetch_t *)rubraview_alloc_zero(1, sizeof(*f));
    if (!f) return PAGE_FETCH_NOT;
    *f = (page_fetch_t){ .source = &app->source, .lock = &app->source_lock, .wake = app->window, .index = index, .tag = tag };
    f->thread = CreateThread(NULL, 0, fetch_run, f, 0, NULL);
    if (!f->thread) { rubraview_free(f); return PAGE_FETCH_NOT; }
    app->page_fetch[who] = f;
    return PAGE_FETCH_BEGUN;
}

bool page_fetch_take(app_state_t *app, page_fetch_who_t who, size_t *index, uint32_t *tag, proven_mem_mut_t *bytes) {
    page_fetch_t *f = app->page_fetch[who];
    if (!f || !InterlockedCompareExchange(&f->done, 0, 0)) return false;
    WaitForSingleObject(f->thread, INFINITE);
    CloseHandle(f->thread);
    *index = f->index;
    *tag = f->tag;
    *bytes = rubraview_mem_mut(f->data, f->size);
    rubraview_free(f);
    app->page_fetch[who] = NULL;
    return true;
}

/* Before the source is closed: the reads called off and waited for, a chunk at most. */
void page_fetch_stop(app_state_t *app) {
    bool told = page_fetch_any(app);
    if (told) rubraview_page_source_cancel(&app->source, true);
    for (size_t i = 0; i < PAGE_FETCH_COUNT; ++i) {
        page_fetch_t *f = app->page_fetch[i];
        if (!f) continue;
        WaitForSingleObject(f->thread, INFINITE);
        CloseHandle(f->thread);
        rubraview_free(f->data);
        rubraview_free(f);
        app->page_fetch[i] = NULL;
    }
    if (told) rubraview_page_source_cancel(&app->source, false);
}
