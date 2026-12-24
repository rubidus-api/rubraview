#ifndef RUBRAVIEW_READJOB_H
#define RUBRAVIEW_READJOB_H

#include "rubraview/core.h"
#include "rubraview/pal/pal_fs.h"
#include "rubraview/pal/pal_net.h"
#include "rubraview/playlist.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * RV-392 (R437, D-443; owner, 2026-12-17: "디렉토리를 열거나 파일 및 폴더 목록을 볼 때, 항상 매우 오래 걸릴 수 있다는걸 염두에
 * 두고 ... 창이 프리징되지 않도록, 중간에 사용자가 취소할 수 있도록, 미리 여는 중이란 창의 띄워놓고 작업에 들어가고"): one
 * reading of a folder (or a list) at a time, done off the UI thread. The UI thread asks for it, may cancel it, and
 * takes its result only if it is still the reading asked last: a result of one cancelled or overtaken is stale and
 * dropped. Nothing the reader sees changes until a result is taken, so a cancel leaves them where they were.
 */
typedef struct rubraview_readjob {
    uint32_t generation;   /* the reading asked last */
    bool     reading;      /* one is going (and its card shown) */
    double   started;      /* when, the caller's clock */
} rubraview_readjob_t;

/* A new reading: its generation. The one before, if one was going, is overtaken. */
uint32_t rubraview_readjob_begin(rubraview_readjob_t *rj, double now);
/* The reading going is cancelled: true when one was. Its result, if it comes, is stale. */
bool rubraview_readjob_cancel(rubraview_readjob_t *rj);
/* The result of reading `generation` arrived: true (once) when it is the one going, which is then over. */
bool rubraview_readjob_take(rubraview_readjob_t *rj, uint32_t generation);
/* Whole seconds since the reading going started; 0 when none is. */
int32_t rubraview_readjob_seconds(const rubraview_readjob_t *rj, double now);

/*
 * RV-392 (R437.6): what a folder reading asks of the network, on its own thread. Before listing, a network place
 * (`remote`) entered from elsewhere: not the share or the drive (`root`) the browser shows (`was_root`; "" when it
 * shows none). After a server's folder (`unc`) listed nothing: whether it is there, then the network, unless it was
 * signed into (`reached`), asked before listing (`probed`) or the reading was stopped.
 */
bool rubraview_readjob_probe_first(bool remote, proven_u8str_view_t root, proven_u8str_view_t was_root);
bool rubraview_readjob_probe_after(bool unc, bool reached, bool probed, size_t listed, bool stopped);
/* What the window does with the network's answer: show the listing, ask Windows' sign-in there and read again, or
   say why and leave everything as it was. */
typedef enum rubraview_read_net {
    RUBRAVIEW_READ_NET_SHOW = 0,
    RUBRAVIEW_READ_NET_SIGN_IN,
    RUBRAVIEW_READ_NET_SAY,
} rubraview_read_net_t;
rubraview_read_net_t rubraview_readjob_after_probe(rubraview_net_reach_t probed);

/* A listing copied into `arena`, each entry's name kept inside its own copied path when it lay inside the path
   (as rubraview_pal_fs_list_dir makes them), else copied apart. An empty listing when there is no room. */
rubraview_fs_listing_t rubraview_fs_listing_copy(proven_arena_t *arena, const rubraview_fs_listing_t *from);

/*
 * RV-392 P2 (R438): paths given to a list, walked: a file is kept with its facts, a folder gives the files under it
 * (folders walked down `depth` levels; 0, its own files only), each folder's run sorted folder by folder, by name,
 * a level's files first. An address (a station) is kept as given, not asked about. It stops at `max` files, when
 * `arena` has less than `spare` bytes left (both set `capped`), and as soon as `*stop` is set. `found` counts on for
 * another thread. Kinds are not judged here: the caller keeps those it takes. Entries on the heap, texts in `arena`.
 */
typedef struct rubraview_walk {
    proven_arena_t        *arena;
    atomic_int            *stop, *found;   /* either may be NULL */
    int32_t                depth;
    size_t                 max, spare;
    rubraview_fs_entry_t  *entries;
    size_t                 n, cap;
    bool                   capped;
    bool                   files_only;     /* rubraview_walk_paths: a folder given is left out, not walked (a drop of several) */
} rubraview_walk_t;

void rubraview_walk_paths(rubraview_walk_t *w, const proven_u8str_view_t *paths, size_t count);
/*
 * RV-392 P2 (R438.6): a list file's rows (`list`, parsed from its text) as entries, in the list's order. A station is
 * kept by the title the list gives it (its address shown when none) and counted in `stations`; a row that is not a
 * whole path is taken from the list's own folder (`list_path`'s); each file is asked about. A row that is a folder,
 * another kind of address or not there is counted in `missing`. Kinds are not judged here. Stops, caps (`max`,
 * `spare`) and counts as rubraview_walk_paths does.
 */
void rubraview_walk_list(rubraview_walk_t *w, proven_u8str_view_t list_path, const rubraview_playlist_t *list,
                         size_t *missing, size_t *stations);
/*
 * RV-392 P3 (R444): what the viewer opens. rubraview_walk_folder: the files of `dir` and of the folders under it
 * (`depth` levels), as listed, each one under a folder named by its path from `dir`, so that a sort by name goes
 * folder by folder. rubraview_walk_sibling: the folder beside `dir`, after or before it by name, the first (of 64
 * looked into) with a file of its own whose name `kinds` takes; its files are then the walk's as
 * rubraview_walk_folder gives them, and its path is `found_dir`. False when there is none or the walk was stopped.
 */
void rubraview_walk_folder(rubraview_walk_t *w, proven_u8str_view_t dir);
bool rubraview_walk_sibling(rubraview_walk_t *w, proven_u8str_view_t dir, bool forward, proven_u8str_view_t kinds,
                            proven_u8str_view_t *found_dir);
/* The entries freed; the walk can be used again. */
void rubraview_walk_free(rubraview_walk_t *w);

#ifdef __cplusplus
}
#endif

#endif
