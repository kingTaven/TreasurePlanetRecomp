/* tp_flycam.h - the developers' free camera on L3 + R3 (the "FlyCam" feature). */
#ifndef TP_FLYCAM_H
#define TP_FLYCAM_H
#include <stdint.h>
struct CPUState;
void tp_flycam_frame(void);                   /* feature vblank: read the stick clicks */
void tp_flycam_hook(struct CPUState *cpu);    /* from the frame hook: switch it */
void tp_jim_place(int32_t x, int32_t y, int32_t z);    /* put Jim somewhere */
#endif
