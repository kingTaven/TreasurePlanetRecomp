/* tp_title.h - title-screen extras: Quit to Desktop (standard) and the Warp picker
 * (the "Start Level" feature). */
#ifndef TP_TITLE_H
#define TP_TITLE_H
void tp_title_frame(void);            /* standard vblank: always runs */
void tp_title_warp_activate(void);    /* Start Level feature activation: Warp on */
#endif
