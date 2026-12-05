/* tp_gamelog.h - the game's own messages, caught where they are printed.
 * Function-entry hooks (game.toml mod_function_entry_funcs), part of the console feature. */
#ifndef TP_GAMELOG_H
#define TP_GAMELOG_H
#include <stdint.h>
struct CPUState;
void tp_gamelog_puts(struct CPUState *cpu, uint32_t address);
void tp_gamelog_printf(struct CPUState *cpu, uint32_t address);
void tp_gamelog_debug(struct CPUState *cpu, uint32_t address);
void tp_gamelog_error(struct CPUState *cpu, uint32_t address);
unsigned long tp_gamelog_count(void);      /* messages logged so far */
void tp_gamelog_frame(void);               /* once a frame: writes out a finished run of load steps */
#endif
