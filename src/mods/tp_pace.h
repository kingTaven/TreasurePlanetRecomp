/* tp_pace.h - the game's own pace: Steady Speed, and a log of how full each tick is (tp_pace.c). */
#ifndef TP_PACE_H
#define TP_PACE_H
void tp_pace_frame(void);                /* standard vblank, research: TP_PACELOG */
void tp_pace_steady_frame(void);         /* Steady Speed, its vblank: faster only while the game draws */
#endif
