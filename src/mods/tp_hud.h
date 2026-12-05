/* tp_hud.h - the level HUD at 16:9 (see tp_hud.c). */
#ifndef TP_HUD_H
#define TP_HUD_H
#include <stdint.h>
void tp_hud_frame(int32_t margin);    /* every frame, from the widescreen vblank */
#endif
