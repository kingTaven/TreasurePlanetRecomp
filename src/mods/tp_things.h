/* tp_things.h - Crash Bandicoot's own crates, doors, robots and platforms in a custom level (tp_things.c). */
#ifndef TP_THINGS_H
#define TP_THINGS_H
#include <stdint.h>
#include "cpu_state.h"
#include "tp_gool.h"

void tp_things_activate(void);               /* standard activation, after tp_scene_activate: their place in the game's memory */
int  tp_things_open(const void *block, uint32_t bytes, uint32_t textures);   /* the scenery file's block "TPTH" */
void tp_things_close(void);
void tp_things_left(void);                   /* Jim is in another level */
void tp_things_step(CPUState *cpu, uint32_t address);        /* TP_HOOK_LOGIC: a thirtieth of a second, before Jim moves */
int  tp_things_ball(int i, float mid[3], float *radius);     /* where thing i is; 0: nothing to see */
int  tp_things_mesh(int i, const go_view *view, float (*place)[3], int places, go_triangle *t, int triangles, int *corners, uint32_t *which);

#endif
