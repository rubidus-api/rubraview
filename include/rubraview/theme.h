#ifndef RUBRAVIEW_THEME_H
#define RUBRAVIEW_THEME_H

#include "rubraview/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * RV-368 (R405, owner, 2026-12-03: "다크/라이트 테마와 배색 기능이 있어야 할 듯 합니다. 스킨 기능도요. 적어도 배색과 글꼴
 * 설정까지는 독립된 설정파일/패키지로 따로 주고받거나 관리할 수 있어야 할 듯 해요."; answered: all five phases, fonts in the
 * theme, `.rvtheme` and `.rvskin`): a theme is its colours by role and its fonts, in a file of its own.
 *
 * The drawing code keeps its numbers and names a role beside each: rubraview_theme_colour(theme, role, number). The
 * built-in Dark answers the number itself, so Dark is today's look to the pixel; any other theme answers its role's
 * colour with the number's alpha. Roles say what a colour is for, not its value: a hover's white over a card is
 * HOVER (black in Light), a mark over the picture is ON_PICTURE (light in every theme).
 */

typedef enum rubraview_theme_role {
    RUBRAVIEW_ROLE_SURFACE = 0,     /* cards, menus, panels, windows' ground */
    RUBRAVIEW_ROLE_SURFACE_RAISED,  /* tiles, buttons, rows on a surface */
    RUBRAVIEW_ROLE_SURFACE_SUNKEN,  /* fields, wells, a bar's ground */
    RUBRAVIEW_ROLE_BORDER,
    RUBRAVIEW_ROLE_TEXT,
    RUBRAVIEW_ROLE_TEXT_DIM,        /* hints, second lines */
    RUBRAVIEW_ROLE_TEXT_ON_ACCENT,
    RUBRAVIEW_ROLE_ACCENT,          /* the blue of a button to press, a bar done, a focus */
    RUBRAVIEW_ROLE_ACCENT_HOVER,
    RUBRAVIEW_ROLE_SELECTION,       /* a row or tile chosen */
    RUBRAVIEW_ROLE_HOVER,           /* a wash under the pointer, a line: the text's colour, light */
    RUBRAVIEW_ROLE_SHADE,           /* a shadow, a scrim behind a card */
    RUBRAVIEW_ROLE_DANGER,          /* close, delete, an error */
    RUBRAVIEW_ROLE_WARNING,         /* a mark, a star, a caution */
    RUBRAVIEW_ROLE_SUCCESS,
    RUBRAVIEW_ROLE_GROUP,           /* a toolbox group's ground */
    RUBRAVIEW_ROLE_GROUP_BORDER,
    RUBRAVIEW_ROLE_ON_PICTURE,      /* text and marks drawn over the picture: light in every theme */
    RUBRAVIEW_ROLE_PICTURE_GROUND,  /* the ground of what is drawn over the picture (notices, subtitles): dark in every theme */
    RUBRAVIEW_ROLE_COUNT
} rubraview_theme_role_t;

#define RUBRAVIEW_THEME_FONTS 24
#define RUBRAVIEW_THEME_NAME  64

typedef struct rubraview_theme {
    char     name[RUBRAVIEW_THEME_NAME];
    bool     light;                                   /* its base: what a role it leaves out takes, Windows' title bar */
    bool     builtin_dark;                            /* the built-in Dark: the drawing's own numbers */
    uint32_t rgb[RUBRAVIEW_ROLE_COUNT];               /* 0x00RRGGBB */
    size_t   fonts;
    char     font_key[RUBRAVIEW_THEME_FONTS][32];     /* general.font_*, general.size_*, general.ui_font */
    char     font_value[RUBRAVIEW_THEME_FONTS][96];
} rubraview_theme_t;

/** The role's name in a theme file ("surface", "text-dim" ...); NULL past the last. */
const char *rubraview_theme_role_name(rubraview_theme_role_t role);

/** The built-in Dark (today's colours) or Light. */
void rubraview_theme_builtin(rubraview_theme_t *out, bool light);

/** The colour to draw: `number` (0xAARRGGBB, as the drawing code has it) in the built-in Dark, else the role's colour
    with `number`'s alpha. */
static inline uint32_t rubraview_theme_colour(const rubraview_theme_t *t, rubraview_theme_role_t role, uint32_t number) {
    if (!t || t->builtin_dark || (unsigned)role >= RUBRAVIEW_ROLE_COUNT) return number;
    return (number & 0xFF000000u) | (t->rgb[role] & 0x00FFFFFFu);
}

/** "#RRGGBB" (or "RRGGBB") into 0x00RRGGBB; false when it is not one. */
bool rubraview_theme_parse_rgb(proven_u8str_view_t text, uint32_t *out);

typedef enum {
    RUBRAVIEW_THEME_OK = 0,
    RUBRAVIEW_THEME_NOT_A_THEME,    /* no [theme] section */
    RUBRAVIEW_THEME_BAD_COLOUR,     /* a known role with a value that is not #RRGGBB */
    RUBRAVIEW_THEME_TOO_BIG,
} rubraview_theme_result_t;

/**
 * A `.rvtheme` read (R405.2):
 *   [theme]   name = "...", base = dark | light, version = 1
 *   [colours] <role> = "#RRGGBB"   (a role left out takes its base's; a name not known is passed over)
 *   [fonts]   font_title = "...", size_menu = 14, ui_font = "..." ... (kept as they are, at most RUBRAVIEW_THEME_FONTS)
 * `out` is left as it was unless it reads.
 */
rubraview_theme_result_t rubraview_theme_parse(proven_u8str_view_t text, rubraview_theme_t *out);

/** The theme as a `.rvtheme` into `out` (NUL-ended); its length, or 0 when `cap` is short. */
size_t rubraview_theme_write(const rubraview_theme_t *t, char *out, size_t cap);

/** WCAG contrast ratio of two colours (0x00RRGGBB), 1 to 21. */
double rubraview_theme_contrast(uint32_t a, uint32_t b);

/* ---- R405.12: a skin's icon pictures ---- */

#define RUBRAVIEW_SKIN_ICON_NAME   49u            /* an action's or a title bar button's name, NUL-ended */
#define RUBRAVIEW_SKIN_ICON_BYTES  (2u << 20)     /* one picture at most */
#define RUBRAVIEW_SKIN_ICONS_BYTES (32u << 20)    /* all of a skin's together */
#define RUBRAVIEW_SKIN_ICONS_MAX   256u

/** A `.rvskin` entry that is an icon: `icons/<name>.png` (`*px` 0: drawn at any size) or `icons/<32|48|64>/<name>.png`
    (`*px` that size); `name` an action's or a title bar button's, of a-z, 0-9 and `_`. False for anything else. */
bool rubraview_skin_icon_entry(proven_u8str_view_t entry, char name[RUBRAVIEW_SKIN_ICON_NAME], int *px);

/** Of one icon's pictures (their `px`, 0 for the one of any size), the one a button `side` pixels high takes: the
    smallest sized one at least as big, else the one of any size, else the biggest; -1 when there is none. */
int rubraview_skin_icon_pick(const int *px, size_t n, double side);

/** Whether the bytes begin as a PNG does (a skin's icons are PNG only). */
bool rubraview_skin_icon_is_png(proven_mem_view_t bytes);

/** Whether a skin may give `name` a picture: not the buttons whose glyph shows a state (play or pause, mute, the
    layout, the fit, full screen, the slide show), which one picture could not. */
bool rubraview_skin_icon_named(proven_u8str_view_t name);

#ifdef __cplusplus
}
#endif

#endif /* RUBRAVIEW_THEME_H */
