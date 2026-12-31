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
    int                many;                            /* psx_motion_set_rate */
    float              share;                           /* the moment between the two that is asked for; 0: halfway */
    int                same;                            /* another one between the same two (psx_motion_same_two) */
    uint32_t           draw[FAKE_COMMANDS][12];
    int                drawn, agains;                   /* commands in the last pass; how often it began again */
    int                kept;                            /* it asked for the textures as they were before it */
    int                fine;                            /* the wobble fix is on (stays so): the pictures have exact corners */
    PsxMotionExact     exact[FAKE_COMMANDS];            /* what came with draw[]; known: 0 when nothing did */
    uint32_t           addr[FAKE_COMMANDS];
    int32_t            thin[64][3][2];                  /* the thin faces it told of */
    int                thins, rests;
} fake_motion;
extern fake_motion fm;
typedef struct { uint32_t last[3], addr[4096], sxy[4096]; int vertices, words; } fake_told;
extern fake_told ft;                                    /* vertices a plugin told the record of, and where it put them */
void fake_motion_reset(void);
#endif
