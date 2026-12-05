/* tp_levelsel.h - "Level Select" in the pause menu (feature "level-select"). */
#ifndef TP_LEVELSEL_H
#define TP_LEVELSEL_H
#include <stdint.h>
struct CPUState;
void tp_levelsel_activate(void);
void tp_levelsel_frame(void);                                   /* vblank */
void tp_levelsel_menu_hook(struct CPUState *cpu, uint32_t address);   /* entry of the menu engine */
#endif
