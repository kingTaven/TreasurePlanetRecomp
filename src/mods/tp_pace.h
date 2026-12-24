/* tp_pace.h - the game's own pace: its frame wait skipped, Steady Speed (tp_pace.c). */
#ifndef TP_PACE_H
#define TP_PACE_H
void tp_pace_activate(void);             /* standard activation: the frame wait costs nothing */
void tp_pace_frame(void);                /* standard vblank, research: TP_PACELOG */
void tp_pace_steady_activate(void);      /* Steady Speed, feature activation */
void tp_pace_steady_frame(void);         /*   its vblank: faster only while the game draws */
#endif
