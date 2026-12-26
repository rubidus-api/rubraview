#ifndef RUBRAVIEW_PUTQUEUE_H
#define RUBRAVIEW_PUTQUEUE_H

/*
 * RV-415 (R466): the copies and moves of culling (the digits 1-9) and of Classify, waiting to be carried out by a
 * file job one after another, so that pressing on through a folder starts one process at a time and none is lost.
 * Every text in it is its own. Host-tested; the jobs are filejob.c's.
 */

#include "rubraview/core.h"

typedef struct rubraview_put {
    char   *dir;        /* the folder they go into */
    char  **paths;
    size_t  count;
    bool    moving;
    int32_t folder;     /* Classify's folder, 1 .. 9, which a file that did not go is set aside for again; 0 culling's */
    uint32_t batch;     /* its entry of the undo history; the puts of one Classify share it */
} rubraview_put_t;

typedef struct rubraview_putqueue {
    rubraview_put_t *puts;   /* the oldest first */
    size_t count, cap;
} rubraview_putqueue_t;

/** One more at the end; false (nothing changed) for no paths, no folder or no memory. */
bool rubraview_putqueue_add(rubraview_putqueue_t *q, proven_u8str_view_t dir, const proven_u8str_view_t *paths, size_t count,
                            bool moving, int32_t folder, uint32_t batch);
/** The oldest out of the queue, the caller's to free; false when it is empty. */
bool rubraview_putqueue_take(rubraview_putqueue_t *q, rubraview_put_t *out);
/** The viewer is ending: those of one folder and one kind made into one, in their order, so that few jobs carry all. */
void rubraview_putqueue_join(rubraview_putqueue_t *q);
/** Classify's puts still in it. */
size_t rubraview_putqueue_classified(const rubraview_putqueue_t *q);
void rubraview_putqueue_free(rubraview_putqueue_t *q);
void rubraview_put_free(rubraview_put_t *put);

/** Which of the put's files are not in `went` (the sources that were carried out): `left[i]` for each, and how many.
    With no memory to look them up quickly it still answers. */
size_t rubraview_put_left(const rubraview_put_t *put, const proven_u8str_view_t *went, size_t went_n, bool *left);

#endif /* RUBRAVIEW_PUTQUEUE_H */
