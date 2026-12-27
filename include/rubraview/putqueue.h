#ifndef RUBRAVIEW_PUTQUEUE_H
#define RUBRAVIEW_PUTQUEUE_H

/*
 * RV-415 (R466): the copies and moves of culling (the digits 1-9) and of Classify, waiting to be carried out by a
 * file job one after another, so that pressing on through a folder starts one process at a time and none is lost.
 * Every text in it is its own. Host-tested; the jobs are filejob.c's.
 */

#include "rubraview/core.h"
#include "rubraview/path.h"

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

/** RV-416 (R466.2): the files of `puts` that are being moved, added to `set`, which has room for them. */
void rubraview_put_moving(const rubraview_put_t *puts, size_t count, rubraview_pathset_t *set);

/* RV-416 (R466.3, R445.2): what went from a list and the row each had, so that an undo, or a job that could not take
   them, puts every one back in its row. The paths are the caller's and stay. */
typedef struct rubraview_gonelist {
    struct rubraview_gone { proven_u8str_view_t path; size_t at; } *rows;
    size_t count, cap;
    size_t next;    /* where the last search ended: files come back in the order they went */
} rubraview_gonelist_t;

bool   rubraview_gonelist_add(rubraview_gonelist_t *g, proven_u8str_view_t path, size_t at);
/** The row it had, or SIZE_MAX when it is none of them. */
size_t rubraview_gonelist_find(rubraview_gonelist_t *g, proven_u8str_view_t path);
/** It is in the list again. */
void   rubraview_gonelist_back(rubraview_gonelist_t *g, proven_u8str_view_t path);
void   rubraview_gonelist_clear(rubraview_gonelist_t *g);

#endif /* RUBRAVIEW_PUTQUEUE_H */
