/* tp_widescreen.h - the widescreen setting and everything that follows the margin.
 * A standard setting (not a mod): remembered in tp_settings.ini next to the exe,
 * switched in both Options menus ("Screen Setup" becomes "Widescreen") or with F12. */
#ifndef TP_WIDESCREEN_H
#define TP_WIDESCREEN_H
#include <stdint.h>

#define TP_WS_UNSET ((int16_t)0x7FFF)

int  tp_widescreen_get(void);
void tp_widescreen_set(int on);
void tp_widescreen_activate(void);   /* standard activation */
void tp_widescreen_frame(void);      /* standard vblank */

/* Set a halfword to `want` if it holds its stock value or the value we wrote last time
 * (*prev); anything else belongs to the game and is left alone. want == stock undoes. */
void tp_ws_field(uint32_t addr, int16_t stock, int16_t want, int16_t *prev);

#endif
