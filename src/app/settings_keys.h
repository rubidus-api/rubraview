/*
 * RV-310: what settingswin.c and settings_keys.c share of Settings › Keys.
 */
#ifndef RUBRAVIEW_APP_SETTINGS_KEYS_H
#define RUBRAVIEW_APP_SETTINGS_KEYS_H

#include "app.h"
#include "rubraview/keyboard.h"

#define KEY_ROWS_MAX 1024
typedef struct { size_t binding, combo; } key_combo_row_t;

extern bool g_keys_by_key;                        /* RV-184: by key, else by function */
extern bool g_keys_by_row;                        /* RV-303: by keyboard row */
extern bool g_keys_layout;                        /* RV-217: the keyboard drawn */
enum { KEYS_MORE_NONE = 0, KEYS_MORE_EFFECTIVE, KEYS_MORE_COMPARE, KEYS_MORE_TREE, KEYS_MORE_WINDOWS,
       KEYS_MORE_SUGGEST, KEYS_MORE_FILL };   /* R461: keys that suit an action; the actions without a key */
extern int g_keys_more;                           /* R434: a view to read over the ones above, KEYS_MORE_* */
extern int32_t g_keys_dot_hover;                  /* RV-252: the circle the pointer rests on */
extern int32_t g_keys_tip_hover;                  /* RV-383: the key (x8+7) or circle (x8+kind) the tip is for, -1 */
extern int32_t g_keys_layout_rows;                /* RV-383: the keyboard's rows on the page, as laid out for the window */
extern rubraview_keyrow_entry_t g_key_rows[KEY_ROWS_MAX];
extern size_t g_key_row_count;

size_t keys_table_row(app_state_t *app, size_t index, char *buffer, size_t capacity);
void keys_more_edit(app_state_t *app, int32_t row, bool clear, char *text, size_t cap);   /* R435 */
void keys_suggest_note(app_state_t *app);         /* R461.1: the action of the table's row the focus is on, kept for Suggest */
void keys_suggest_show(app_state_t *app, char *text, size_t cap);
void keys_fill_show(app_state_t *app, char *text, size_t cap);   /* R461.2 */
void keys_fill_take(app_state_t *app, char *text, size_t cap);
int32_t keymap_row_binding(int32_t row);          /* a table row's binding, -1 for a heading */
int32_t keymap_row_combo(int32_t row);            /* RV-388: which of its keys a row by function holds, -1 for none */
bool keys_layout_click(app_state_t *app, double px, double py);
int32_t keys_dot_under(app_state_t *app, double px, double py);
void keys_layout_draw(app_state_t *app);
void keys_layout_update(app_state_t *app);       /* RV-383: laid out again when the window, cell, language or lines changed */
void keys_layout_rows_refresh(app_state_t *app);
int32_t keys_hover_under(app_state_t *app, double px, double py);   /* a circle (x8+kind), a key or its words (x8+7), -1 */
size_t keys_hover_text(app_state_t *app, int32_t hover, const char *sep, bool with_label, char *out, size_t cap);
int32_t keys_tip_binding(app_state_t *app, int32_t row);   /* RV-383 (R416.1): the binding a table row's tip is for, -1 */

#endif
