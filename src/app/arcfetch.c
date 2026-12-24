/*
 * RV-392 P4b (R447): what is read of an archive before it is written, off the UI thread: its entries (arclist.c, by a
 * process of their own) before files are put in, taken out or extracted from a basket, and what the reader needs of the
 * disk with them. The folder reading's card shows it (pickernav.c, draw_read_card), Esc or Cancel gives it up.
 *
 * The asker's `ctx` belongs to the asking until it is taken: a thread still held by a share that is gone may be reading
 * it, so a given up asking frees it (`gone`) when that thread ends, not before.
 */
#include "app.h"

typedef struct arc_asked {
    atomic_int refs, stop, found, done;
    HWND hwnd;
    HANDLE thread;
    double since;
    arc_fetch_t ask;
    char *archive;
    arc_keys_t keys;
    rubraview_archive_index_t ix;
    rubraview_archive_result_t result;
    bool broke;
    struct arc_asked *next;
} arc_asked_t;

static arc_asked_t *g_asked;   /* the oldest first; the UI thread's */

static void asked_release(arc_asked_t *r) {
    if (atomic_fetch_sub(&r->refs, 1) != 1) return;
    if (r->thread) CloseHandle(r->thread);
    if (r->ask.ctx && r->ask.gone) r->ask.gone(r->ask.ctx);
    rubraview_archive_index_free(&r->ix);
    arc_keys_wipe(&r->keys);
    rubraview_free(r->archive);
    rubraview_free(r);
}

static DWORD WINAPI asked_main(LPVOID p) {
    arc_asked_t *r = p;
    bool ok = !r->ask.first || r->ask.first(r->ask.ctx, &r->stop, &r->found);
    if (!ok) r->result = RUBRAVIEW_ARCHIVE_CANNOT_READ;
    else if (r->ask.entries) r->result = arclist_read(proven_u8str_view_from_cstr(r->archive), r->ask.names, &r->keys, &r->stop, &r->found, &r->ix, &r->broke);
    else r->result = RUBRAVIEW_ARCHIVE_DONE;
    atomic_store(&r->done, 1);
    PostMessageW(r->hwnd, WM_NULL, 0, 0);
    asked_release(r);
    return 0;
}

/* `ctx` is taken either way: false, it is gone already and nothing is told. */
bool arc_fetch(app_state_t *app, const arc_fetch_t *ask) {
    arc_asked_t *r = rubraview_alloc_zero(1, sizeof *r);
    if (r) {
        r->ask = *ask;
        r->archive = rubraview_strndup_view(ask->archive);
        r->hwnd = (HWND)rubraview_pal_window_native_handle(app->window);
        r->since = rubraview_pal_time_now_seconds();
        arc_keys_take(app, &r->keys);
        atomic_init(&r->refs, 2);
        r->thread = r->archive ? CreateThread(NULL, 0, asked_main, r, 0, NULL) : NULL;
        if (!r->thread) { atomic_store(&r->refs, 1); asked_release(r); return false; }
        arc_asked_t **end = &g_asked;
        while (*end) end = &(*end)->next;
        *end = r;
        return true;
    }
    if (ask->ctx && ask->gone) ask->gone(ask->ctx);
    return false;
}

/* What was read, to who asked: `took` has the ctx from here on. */
size_t arc_fetch_poll(app_state_t *app) {
    size_t n = 0;
    for (arc_asked_t **at = &g_asked; *at;) {
        arc_asked_t *r = *at;
        if (!atomic_load(&r->done)) { at = &r->next; continue; }
        *at = r->next;
        if (r->broke) app_log(app, "read", PROVEN_LIT("an archive ended the process that read it; the viewer goes on"));
        void *ctx = r->ask.ctx;
        r->ask.ctx = NULL;
        r->ask.took(app, ctx, r->result, &r->ix);
        asked_release(r);
        n++;
        at = &g_asked;   /* `took` may have asked for more */
    }
    return n;
}

static void asked_stop(arc_asked_t *r) {
    atomic_store(&r->stop, 1);
    if (!atomic_load(&r->done)) CancelSynchronousIo(r->thread);
}

/* Esc or Cancel: the oldest, the one on the card, is given up. */
bool arc_fetch_cancel(app_state_t *app) {
    arc_asked_t *r = g_asked;
    if (!r) return false;
    g_asked = r->next;
    asked_stop(r);
    osd_say(app, TU8("reading stopped"));
    r->ask.given_up(app, r->ask.ctx);   /* the thread may still be at it: only what it does not write may be read */
    asked_release(r);
    return true;
}

bool arc_fetch_pending(void) { return g_asked != NULL; }

bool arc_fetch_card(proven_u8str_view_t *what, size_t *found, int32_t *seconds) {
    const arc_asked_t *r = g_asked;
    if (!r) return false;
    *what = proven_u8str_view_from_cstr(r->archive);
    *found = (size_t)atomic_load(&r->found);
    *seconds = (int32_t)(rubraview_pal_time_now_seconds() - r->since);
    return true;
}

/* The viewer ends: nobody is told. */
void arc_fetch_quit(void) {
    while (g_asked) {
        arc_asked_t *r = g_asked;
        g_asked = r->next;
        asked_stop(r);
        asked_release(r);
    }
}
