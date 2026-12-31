/* tp_debug.h - the "Debug & Practice" features: the developers' own debug options
 * (forced on while enabled) and the Debug Info overlay. */
#ifndef TP_DEBUG_H
#define TP_DEBUG_H
#include <stdint.h>
void tp_debug_option_off(uint32_t handle);
void tp_debug_all_levels(void);
void tp_debug_invuln(void);
void tp_debug_ammo(void);
void tp_debug_no_race_clock(void);
void tp_debug_overlay(void);       /* Debug Info vblank */
#endif
