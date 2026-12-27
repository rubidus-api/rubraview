/* SPDX-License-Identifier: MIT */
/* parallel.c - FultaArc: the parallel-decoding engine's pool (RFC-0005). MIT.
 *
 * A pool of worker threads (proven's job system) that runs tasks a decoder hands it. The calling thread owns
 * everything: it allocates each task's buffers and decoder before submitting it, and frees them after the task is
 * done, so a worker touches nothing of the caller's (allocator, source, sink, callbacks). A task that went into the
 * queue is run by its job and by nothing else, so no queue entry can outlive its task; a waiting caller helps by
 * running the job at the head of the queue (proven_job_execute_one). A task the queue refused (full, or no pool) is
 * run by fa_par_wait on the calling thread. So an operation always makes progress, also when every worker is busy
 * or none could be started.
 *
 * Teardown: the decoder sets the abort flag, settles every task it submitted (fa_par_wait: the task runs and returns
 * at the flag, or is waited for), then calls fa_par_free, then frees its tasks.
 *
 * With the caller's executor (options.executor) no thread is started here. Each submitted task gets a ticket that the
 * executor's call and the task share. One compare-and-swap on the ticket decides who runs the task: the executor's
 * call (PENDING -> RUNNING), or the calling thread in fa_par_wait (PENDING -> TAKEN), which runs it itself rather than
 * wait. The loser never looks at the task. A running task is waited for on a semaphore in a small shared record
 * (`fa_wake_t`). The tickets and that record are reference-counted and come from proven's heap, because the last
 * holder may be a foreign thread after the archive is closed: a late call finds its ticket TAKEN and only drops
 * references. A foreign thread's last touch is always memory it frees itself or that is reference-counted. */
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE                                   /* sched_getaffinity, CPU_COUNT */
#endif
#include "internal.h"
#include "proven/job.h"
#include "proven_sys_thread.h"
#include <stdatomic.h>

enum { T_IDLE, T_QUEUED, T_RUNNING, T_DONE };
enum { TK_PENDING, TK_RUNNING, TK_TAKEN };

typedef struct fa_wake {                /* the executor's wake-up: shared by the pool and its tickets */
    atomic_uint refs;
    proven_sys_semaphore_t sem;         /* posted once per task an executor's call finishes */
} fa_wake_t;

typedef struct fa_ticket {
    atomic_int state;                   /* TK_PENDING, then RUNNING (the executor's call) or TAKEN (the caller) */
    atomic_uint refs;                   /* 2: the executor's call and the task */
    fa_task_t *t;                       /* read only by the claim's winner, and only while the task is alive */
    fa_wake_t *wake;                    /* a reference of its own */
} fa_ticket_t;

struct fa_par {
    proven_allocator_t alloc;
    proven_job_sys_t *sys;              /* the built-in pool; NULL with an executor */
    fulta_arc_executor_t ex;
    fa_wake_t *wake;                    /* with an executor */
    unsigned workers;
    atomic_bool abort;
    proven_sys_semaphore_t done;       /* posted once per task a worker finishes */
};

static void wake_drop(fa_wake_t *w) {
    if (atomic_fetch_sub_explicit(&w->refs, 1, memory_order_acq_rel) == 1) {
        proven_sys_semaphore_destroy(&w->sem);
        fa_release(proven_heap_allocator(), w);
    }
}

static void ticket_drop(fa_ticket_t *k) {
    if (atomic_fetch_sub_explicit(&k->refs, 1, memory_order_acq_rel) == 1) {
        wake_drop(k->wake);
        fa_release(proven_heap_allocator(), k);
    }
}

/* The executor's call: runs the task if the caller has not taken it. */
static void ticket_main(void *arg) {
    fa_ticket_t *k = arg;
    int want = TK_PENDING;
    if (atomic_compare_exchange_strong_explicit(&k->state, &want, TK_RUNNING, memory_order_acq_rel,
                                                memory_order_acquire)) {
        fa_task_t *t = k->t;
        atomic_store_explicit(&t->state, T_RUNNING, memory_order_relaxed);
        t->run(t);
        atomic_store_explicit(&t->state, T_DONE, memory_order_release);   /* t may be freed from here on */
        (void)proven_sys_semaphore_post(&k->wake->sem);
    }
    ticket_drop(k);
}

static void task_main(void *arg) {
    fa_task_t *t = arg;
    fa_par_t *p = t->par;
    atomic_store_explicit(&t->state, T_RUNNING, memory_order_relaxed);
    t->run(t);
    atomic_store_explicit(&t->state, T_DONE, memory_order_release);   /* t may be freed from here on */
    (void)proven_sys_semaphore_post(&p->done);
}

fulta_arc_err_t fa_par_new(proven_allocator_t a, unsigned workers, const fulta_arc_executor_t *ex, fa_par_t **out) {
    *out = NULL;
    if (!workers) return FULTA_ARC_OK;
    fa_par_t *p = fa_zalloc(a, 1, sizeof *p);
    if (!p) return FULTA_ARC_ERR_NOMEM;
    p->alloc = a;
    atomic_init(&p->abort, false);
    if (ex && ex->submit) {                           /* the caller's threads: none of ours */
        fa_wake_t *w = fa_zalloc(proven_heap_allocator(), 1, sizeof *w);
        if (!w || !proven_sys_semaphore_init(&w->sem)) {
            fa_release(proven_heap_allocator(), w);
            fa_release(a, p);
            return FULTA_ARC_OK;                      /* no executor to be had: the caller decodes (rule 7) */
        }
        atomic_init(&w->refs, 1);
        p->ex = *ex;
        p->wake = w;
        p->workers = workers;
        *out = p;
        return FULTA_ARC_OK;
    }
    if (!proven_sys_semaphore_init(&p->done)) { fa_release(a, p); return FULTA_ARC_OK; }
    size_t cap = 16;
    while (cap < (size_t)workers * 4) cap *= 2;
    /* Fewer threads when the system will not give as many; none is not an error (rule 7): the caller decodes. */
    for (unsigned w = workers; w; w /= 2) {
        if (proven_job_system_init(a, w, cap, &p->sys) == PROVEN_OK) { p->workers = w; break; }
        p->sys = NULL;
    }
    if (!p->sys) {
        proven_sys_semaphore_destroy(&p->done);
        fa_release(a, p);
        return FULTA_ARC_OK;
    }
    *out = p;
    return FULTA_ARC_OK;
}

unsigned fa_par_workers(const fa_par_t *p) { return p ? p->workers : 0; }

void fa_par_free(fa_par_t *p) {
    if (!p) return;
    atomic_store_explicit(&p->abort, true, memory_order_release);
    if (p->wake) wake_drop(p->wake);                  /* late calls hold their own references */
    else {
        proven_job_system_destroy(p->sys);            /* joins; queued tasks run and return at the abort flag */
        proven_sys_semaphore_destroy(&p->done);
    }
    fa_release(p->alloc, p);
}

void fa_par_abort(fa_par_t *p) { if (p) atomic_store_explicit(&p->abort, true, memory_order_release); }

bool fa_par_aborted(const fa_par_t *p) { return p && atomic_load_explicit(&p->abort, memory_order_acquire); }

void fa_par_submit(fa_par_t *p, fa_task_t *t) {
    t->par = p;
    t->ticket = NULL;
    atomic_store_explicit(&t->state, T_QUEUED, memory_order_release);
    t->queued = false;              /* not queued (no pool, a full queue, a refusal): fa_par_wait runs it here */
    if (!p) return;
    if (!p->wake) { t->queued = proven_job_submit(p->sys, task_main, t); return; }
    fa_ticket_t *k = fa_zalloc(proven_heap_allocator(), 1, sizeof *k);
    if (!k) return;
    atomic_init(&k->state, TK_PENDING);
    atomic_init(&k->refs, 2);
    k->t = t;
    k->wake = p->wake;
    atomic_fetch_add_explicit(&p->wake->refs, 1, memory_order_relaxed);
    t->ticket = k;                  /* all set before submit: the call may run inside it */
    t->queued = true;
    if (p->ex.submit(p->ex.ctx, ticket_main, k) != 0) {   /* refused: no call will come */
        t->ticket = NULL;
        t->queued = false;
        wake_drop(k->wake);
        fa_release(proven_heap_allocator(), k);
    }
}

void fa_par_wait(fa_par_t *p, fa_task_t *t) {
    if (t->queued && p && p->wake) {                  /* the executor's: claim it, or wait for its call */
        fa_ticket_t *k = t->ticket;
        if (!k) return;                               /* settled before */
        int want = TK_PENDING;
        if (atomic_compare_exchange_strong_explicit(&k->state, &want, TK_TAKEN, memory_order_acq_rel,
                                                    memory_order_acquire)) {
            t->run(t);                                /* not started: the calling thread runs it */
            atomic_store_explicit(&t->state, T_DONE, memory_order_release);
        } else {
            while (atomic_load_explicit(&t->state, memory_order_acquire) != T_DONE)
                (void)proven_sys_semaphore_wait(&p->wake->sem);   /* other tasks' posts loop again */
        }
        t->ticket = NULL;
        ticket_drop(k);
        return;
    }
    if (!t->queued) {                                 /* the queue never had it: run it here */
        if (atomic_load_explicit(&t->state, memory_order_acquire) == T_QUEUED) {
            t->run(t);
            atomic_store_explicit(&t->state, T_DONE, memory_order_release);
        }
        return;
    }
    while (atomic_load_explicit(&t->state, memory_order_acquire) != T_DONE) {
        if (proven_job_execute_one(p->sys)) continue;   /* help: the job at the head of the queue */
        if (atomic_load_explicit(&t->state, memory_order_acquire) == T_DONE) break;
        (void)proven_sys_semaphore_wait(&p->done);   /* a post per finished job; other jobs' posts loop again */
    }
}

bool fa_par_done(const fa_task_t *t) { return atomic_load_explicit(&t->state, memory_order_acquire) == T_DONE; }

/* ---- the processors this process may run on ------------------------------------------------------------------ */

#if defined(_WIN32)
#include <windows.h>
unsigned fulta_arc_cpu_count(void) {
    DWORD_PTR proc = 0, sys = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys) && proc) {
        unsigned n = 0;
        for (; proc; proc &= proc - 1) n++;
        return n;
    }
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return si.dwNumberOfProcessors ? (unsigned)si.dwNumberOfProcessors : 1;
}
#elif defined(__linux__)
#include <sched.h>
#include <unistd.h>
unsigned fulta_arc_cpu_count(void) {
    cpu_set_t set;
    if (sched_getaffinity(0, sizeof set, &set) == 0) {
        int n = CPU_COUNT(&set);
        if (n > 0) return (unsigned)n;
    }
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (unsigned)n : 1;
}
#else
#include <unistd.h>
unsigned fulta_arc_cpu_count(void) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (unsigned)n : 1;
}
#endif

bool fa_par_fits(const fa_limits_t *lim, uint64_t used, uint64_t in_len, uint64_t out_len, uint64_t dict,
                 uint64_t *cost) {
    uint64_t cap = lim->par_cap, live = lim->budget ? lim->budget->live : 0;
    if (cap > UINT64_MAX / 8 || in_len > cap || out_len > cap || dict > cap) return false;
    uint64_t c = in_len + out_len + dict + (1u << 20);
    if (c > cap || live > cap - c || used > cap - c - live) return false;
    if (c > SIZE_MAX / 2) return false;
    *cost = c;
    return true;
}

unsigned fa_par_threads(unsigned threads) {
    if (threads < 2) return 0;
    unsigned n = threads == FULTA_ARC_THREADS_MAX ? fulta_arc_cpu_count() : threads;
    if (n > FA_PAR_MAX_THREADS) n = FA_PAR_MAX_THREADS;
    return n > 1 ? n - 1 : 0;                         /* workers: the calling thread is one of the n */
}
