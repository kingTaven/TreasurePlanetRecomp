/* tp_widescreen.h - the widescreen setting and everything that follows the margin.
 * A standard setting (not a mod): remembered in tp_settings.ini next to the exe,
 * switched in both Options menus ("Screen Setup" becomes "Widescreen") or with F12. */
#ifndef TP_WIDESCREEN_H
#define TP_WIDESCREEN_H
#include <stdint.h>

int  tp_widescreen_get(void);
void tp_widescreen_set(int on);
int  tp_widescreen_put(int on);
int  tp_wide_shape_get(void);        /* 0: 4:3, 1: 16:9, 2: 16:10, 3: 21:9 */
int  tp_wide_shape_put(int shape);
int  tp_exact_speed_get(void);
int  tp_exact_speed_put(int on);
int  tp_autosave_get(void);              /* the start of every level kept by itself (tp_autosave.c) */
int  tp_autosave_put(int on);
void tp_menu_hint(void);             /* at the title menu: how to open the settings menu */
void tp_menu_hint_over(void);        /* it was opened */
void tp_widescreen_activate(void);   /* standard activation */
void tp_widescreen_frame(void);      /* standard vblank */
void tp_widescreen_map_sides(void);  /* the level map: black beside the picture. After anything is drawn there between frames */

#endif
