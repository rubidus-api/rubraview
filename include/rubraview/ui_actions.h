#ifndef RUBRAVIEW_UI_ACTIONS_H
#define RUBRAVIEW_UI_ACTIONS_H

#include "rubraview/core.h"
#include "rubraview/layout.h"
#include "rubraview/viewport.h"
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * What a menu item or a toolbox tile tells the reader about its action
 * before it is tapped: whether it can do anything on the page on screen,
 * whether a toggle is on, and which of several choices is the one in
 * use. The same rules serve both boxes, so a tile and a menu item for
 * the same action never disagree.
 */

typedef enum rubraview_tile_mark {
    RUBRAVIEW_MARK_NONE = 0,
    RUBRAVIEW_MARK_ON,        /* a toggle that is on: "Crisp: on" */
    RUBRAVIEW_MARK_OFF,       /* a toggle that is off */
    RUBRAVIEW_MARK_CURRENT,   /* the choice in use among several (a layout, a fit) */
} rubraview_tile_mark_t;

/* What the viewer knows about the page on screen, as plain facts. */
typedef struct rubraview_action_facts {
    bool has_page;            /* something is shown */
    bool archive_series;      /* reading an archive: there are archives to step through */
    bool folder_series;       /* RV-179: reading a folder (not a set of files): there are folders to step through */
    bool media;               /* a film or a sound is open */
    bool video;               /* ... and it has pictures */
    bool frames;              /* an animation or a multi-page file */
    bool other_audio_track;   /* `A` would change the sound track */
    bool other_subtitle;      /* `C` would change the subtitles */
    bool subtitle_shown;      /* subtitles are being drawn */
    bool has_subtitles;       /* the film has a subtitle track to turn on (D-33) */
    /* toggles */
    bool slideshow, filmstrip, osd, notices, toolbox_pinned, toolbox_bar, toolbox_detached, fullscreen;
    bool nearest, pixel_grid, spread_detect, fit_lock, always_on_top, muted;
    bool titlebar_pinned;     /* 1.20.0: the title bar kept shown */
    bool wheel_strip;         /* 1.22.0: thumbnails come up while the wheel turns pages */
    bool rtl;                 /* pages read right to left */
    bool first_alone;         /* RV-224: two pages with the first page alone (the book) */
    bool playing;             /* a film, music or animation is running (not paused) */
    int32_t repeat_mode;      /* rubraview_repeat_mode_t: what the end of a film or a song does */
    /* choices */
    rubraview_page_layout_t layout;
    rubraview_fit_mode_t fit;
    int32_t aspect;           /* rubraview_aspect_t: the shape the picture is shown in */
    bool aspect_on_its_side;
} rubraview_action_facts_t;

typedef struct rubraview_action_state {
    bool enabled;                 /* false: the tile is dimmed and a tap does nothing */
    rubraview_tile_mark_t mark;
    const char *value;            /* a setting the caption names, "L>R"; NULL for none */
} rubraview_action_state_t;

/** An action nobody lists here is enabled and unmarked. */
rubraview_action_state_t rubraview_action_state(proven_u8str_view_t action, const rubraview_action_facts_t *facts);

/**
 * The caption a tile shows: "File >" for a submenu, "Order: R>L" when
 * `value` names a setting, "Crisp: on" or "Crisp: off" for a toggle, the
 * label itself otherwise. Written into `buffer`; when it does not fit,
 * the plain label is returned instead.
 */
proven_u8str_view_t rubraview_tile_caption(proven_u8str_view_t label, bool submenu, rubraview_tile_mark_t mark, const char *value,
                               proven_mem_mut_t buffer_view);

/**
 * The zoom tile's caption (D-97): the zoom against the size the fit
 * option gives, which is 100% — "43%", "100%", "1250%", a whole percent
 * and never less than "1%". Empty when `scale` is not above zero or the
 * buffer is too small.
 */
proven_u8str_view_t rubraview_scale_caption(proven_mem_mut_t buffer_view, double scale);

/**
 * The icon a toolbox button draws (owner, 2026-09-22): a code point in the
 * Segoe MDL2 Assets font, chosen by what a tap will do now (the pause sign
 * while playing, the play sign while paused). 0 for an action whose short
 * caption says it better ("1x", "1:1", "A-B"); the caller draws that.
 */
uint32_t rubraview_action_icon(proven_u8str_view_t action, const rubraview_action_facts_t *facts);

/**
 * What a menu item or a tile does, said when the pointer rests on it, for
 * the ones whose short name does not explain itself (owner, 2026-10-15:
 * Crisp and Grid). NULL for the rest.
 */
const char *rubraview_action_hint(proven_u8str_view_t action);
/** The pin at a box's top-left: an outline when off, filled when on. */
uint32_t rubraview_pin_icon(bool on);

/*
 * A destructive menu item asks first (owner, 2026-09-21): the first tap
 * arms it and its caption asks ("Delete?"); a second tap on the same item
 * within RUBRAVIEW_CONFIRM_SECONDS acts. Tapping anything else, or
 * waiting, disarms it.
 */
#define RUBRAVIEW_CONFIRM_SECONDS 5.0
typedef struct rubraview_confirm {
    int64_t key;       /* which item is armed; meaningful while `until` > now */
    double until;
} rubraview_confirm_t;

/** True when this press should act; otherwise it arms `key`. */
bool rubraview_confirm_press(rubraview_confirm_t *confirm, int64_t key, double now);
bool rubraview_confirm_armed(const rubraview_confirm_t *confirm, int64_t key, double now);
void rubraview_confirm_clear(rubraview_confirm_t *confirm);

/* RV-181 (owner, 2026-10-29: "F, T 등으로 알파벳으로 표기된 아이콘들이 좀 개선이 되면 좋겠네요. 플로팅 바나 타이틀 바의
   아이콘들이요"; "타이틀바의 설정 아이콘도 톱니바퀴로"): the window's own buttons as icons of Segoe MDL2 Assets, chosen
   from the font drawn on the VM; where the font is missing the letter stays. */
#define RUBRAVIEW_ICON_SETTINGS   0xE713u   /* a gear */
#define RUBRAVIEW_ICON_PIN        0xE840u   /* a pushpin: the title bar kept shown, the Toolbar kept open */
#define RUBRAVIEW_ICON_HIDE       0xED1Au   /* an eye struck through */
#define RUBRAVIEW_ICON_VIEW       0xE890u   /* an eye: a password shown (D-262) */
#define RUBRAVIEW_ICON_ON_TOP     0xE81Eu   /* layers: always on top */
#define RUBRAVIEW_ICON_FULLSCREEN 0xE740u   /* arrows out to two corners */
/* RV-234 (owner, 2026-11-07: "큰 사각형 테두리 안에 왼쪽 아래에 작은 꽉찬 사각형"): the title bar's full screen, the
   glyph the resize button had */
#define RUBRAVIEW_ICON_WHOLE_SCREEN 0xE744u
#define RUBRAVIEW_ICON_MINIMIZE   0xE921u
#define RUBRAVIEW_ICON_MAXIMIZE   0xE922u
#define RUBRAVIEW_ICON_RESTORE    0xE923u
#define RUBRAVIEW_ICON_RESIZE     0xE740u   /* RV-234 (owner, 2026-11-07): arrows out to two corners, the diagonal two-headed arrow a window is sized with */
#define RUBRAVIEW_ICON_CLOSE      0xE8BBu
#define RUBRAVIEW_ICON_TOOLBAR    0xE80Au   /* a grid of buttons: the Floating Icon Group's F */
#define RUBRAVIEW_ICON_MOVE       0xE7C2u   /* arrows four ways: T (its drag goes through files and folders), the box moved */
#define RUBRAVIEW_ICON_MENU       0xE700u   /* three lines */
#define RUBRAVIEW_ICON_BASKET     0xE7BFu   /* a shopping cart: the open-file screen's baskets (D-286) */
#define RUBRAVIEW_ICON_PUT_HERE   0xE896u   /* an arrow down to a line: a basket's files put here */
#define RUBRAVIEW_ICON_CHECK      0xE73Eu   /* checkmark: inline confirm */
#define RUBRAVIEW_ICON_COPY       0xE8C8u   /* copy pages: inline path copy */
#define RUBRAVIEW_ICON_BROWSE     0xE838u   /* folder open: inline browse */
#define RUBRAVIEW_ICON_FOLDER     0xE8B7u   /* folder: folders first */
#define RUBRAVIEW_ICON_FILE       0xE7C3u   /* page/file: files first */
#define RUBRAVIEW_ICON_UP         0xE70Eu   /* chevron up: find previous */

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_UI_ACTIONS_H */
