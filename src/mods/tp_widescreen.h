/* tp_widescreen.h - the widescreen setting and everything that follows the margin.
 * A standard setting (not a mod): remembered in tp_settings.ini next to the exe,
 * switched in both Options menus ("Screen Setup" becomes "Widescreen") or with F12. */
#ifndef TP_WIDESCREEN_H
#define TP_WIDESCREEN_H
#include <stdint.h>

int  tp_widescreen_get(void);
void tp_widescreen_set(int on);
void tp_widescreen_activate(void);   /* standard activation */
void tp_widescreen_frame(void);      /* standard vblank */
void tp_widescreen_map_sides(void);  /* the level map: black beside the picture. After anything is drawn there between frames */

#endif
