/* tp_crash.h - the game's own stop screens, kept as crash reports (tp_crash.c). */
#ifndef TP_CRASH_H
#define TP_CRASH_H
#include <stdint.h>

struct CPUState;
void tp_crash_report(struct CPUState *cpu, uint32_t address);     /* entry hook: TP_HOOK_EXCEPTION */
void tp_crash_overflow(struct CPUState *cpu, uint32_t address);   /* entry hook: TP_HOOK_RENDER_OVERFLOW */

#endif
