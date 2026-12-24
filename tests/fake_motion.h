/* tests/fake_motion.h - two pictures as the motion record keeps them, and what Smooth Motion drew between them */
#ifndef FAKE_MOTION_H
#define FAKE_MOTION_H
#include "psx_motion.h"
#define FAKE_VERTICES 4096
#define FAKE_BATCHES  64
#define FAKE_COMMANDS 4096
typedef struct {
    PsxMotionPicture   p[2];                            /* on screen, the next one */
    PsxMotionPresentFn present;
    uint32_t           presents, serial;                /* the older picture's number for the next pair */
    uint32_t           draw[FAKE_COMMANDS][12];
    int                drawn, agains;                   /* commands in the last pass; how often it began again */
    int                kept;                            /* it asked for the textures as they were before it */
} fake_motion;
extern fake_motion fm;
void fake_motion_reset(void);
#endif
