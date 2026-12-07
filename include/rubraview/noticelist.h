#ifndef RUBRAVIEW_NOTICELIST_H
#define RUBRAVIEW_NOTICELIST_H

#include "rubraview/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * RV-371 (R410, owner, 2026-12-03: "안내 메시지 팝업이 화면을 가리는게 거슬리는데 이것도 정식 위젯으로 만들어서 크기 이동 및
 * 최소화(플로팅 아이콘 박스. 클릭하면 다시 볼 수 있음. 동작이나 작업은 계속 진행. 표시 시간 지나면 자동으로 사라짐) 할 수
 * 있게 해 주세요(단, 무조건 메인 창 안에 위치). 여러개 메시지가 쌓여도 하나의 위젯 창에서 위아래 스크롤하며 볼 수 있게"):
 * the notices of this run, the last RUBRAVIEW_NOTICES_MAX, oldest first, in memory only (the log keeps them all). A
 * notice equal to the newest only counts again. The widget shows while the newest notice's time lasts; how far the
 * list is scrolled, in rows from its foot, and how many came while it was minimised, are kept here too.
 */

#define RUBRAVIEW_NOTICES_MAX  50
#define RUBRAVIEW_NOTICE_TEXT  192

typedef struct rubraview_notice {
    char     text[RUBRAVIEW_NOTICE_TEXT];
    size_t   len;
    double   when;      /* seconds, the caller's clock, when it was said last */
    uint32_t count;     /* said this many times in a row */
    uint64_t serial;    /* which saying it is (the newest saying's) */
} rubraview_notice_t;

typedef struct rubraview_noticelist {
    rubraview_notice_t items[RUBRAVIEW_NOTICES_MAX];
    size_t   start, count;
    uint64_t serial;    /* the last given */
    uint32_t unseen;    /* said while minimised */
    bool     minimised;
    double   scroll;    /* rows up from the foot; 0 follows the newest */
} rubraview_noticelist_t;

/** A notice added (or the newest counted again when it is the same text); its serial. A text past
    RUBRAVIEW_NOTICE_TEXT - 1 bytes is cut at a whole character. */
uint64_t rubraview_noticelist_add(rubraview_noticelist_t *n, proven_u8str_view_t text, double now);

/** Notice `i`, 0 the oldest; NULL past the end. */
const rubraview_notice_t *rubraview_noticelist_at(const rubraview_noticelist_t *n, size_t i);

/** Minimised or opened: opening forgets the unseen count. */
void rubraview_noticelist_minimise(rubraview_noticelist_t *n, bool minimised);

/** The scroll moved by `rows` (up positive), kept between 0 (the newest at the foot) and count - `visible`. */
void rubraview_noticelist_scroll(rubraview_noticelist_t *n, double rows, size_t visible);

/** The first notice drawn when `visible` rows fit, given the scroll: the newest `visible` at the foot. */
size_t rubraview_noticelist_first(const rubraview_noticelist_t *n, size_t visible);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_NOTICELIST_H */
