/* tp_sixty.h - smooth motion: a picture in between every two of the game's (tp_sixty.c). */
#ifndef TP_SIXTY_H
#define TP_SIXTY_H

#include <stdint.h>
struct CPUState;

void tp_sixty_activate(void);
void tp_sixty_off(void);
void tp_sixty_every(void);              /* as many pictures as the screen shows, not only one in between */
void tp_sixty_every_off(void);
void tp_sixty_projected(struct CPUState *cpu, uint32_t address);     /* TP_HOOK_LOGIC: everything is drawn, the logic begins */
void tp_sixty_ramlog(void);             /* research, always registered: nothing without TP_RAMLOG */

#endif
