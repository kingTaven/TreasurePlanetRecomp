/* tp_sixty.h - smooth motion: a picture in between every two of the game's (tp_sixty.c). */
#ifndef TP_SIXTY_H
#define TP_SIXTY_H

#include <stdint.h>
struct CPUState;

void tp_sixty_activate(void);
void tp_sixty_projected(struct CPUState *cpu, uint32_t address);     /* function entry TP_HOOK_FRAME: draw_step is through */
void tp_sixty_ramlog(void);             /* research, always registered: nothing without TP_RAMLOG */

#endif
