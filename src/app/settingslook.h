/*
 * RV-310: the settings window's colours, shared by settingswin.c, fontpick.c and chooser.c (taken apart from one file).
 */
#ifndef RUBRAVIEW_APP_SETTINGSLOOK_H
#define RUBRAVIEW_APP_SETTINGSLOOK_H

#define SETTINGS_BACKGROUND  THEMED(SURFACE_SUNKEN, 0xFF161616u)
#define SETTINGS_PANE        THEMED(SURFACE, 0xFF1E1E1Eu)
#define SETTINGS_FOCUS       THEMED(SELECTION, 0xFF2D4A6Eu)
#define SETTINGS_TEXT        THEMED(TEXT, 0xFFE8E8E8u)
#define SETTINGS_DIM         THEMED(TEXT_DIM, 0xFF8A8A8Au)   /* a setting nothing reads yet (not `wired`) */
#define SETTINGS_LINK        THEMED(ACCENT, 0xFF5AAEFFu)   /* what can be pressed: an action, a button, a path's box, underlined */

#endif
