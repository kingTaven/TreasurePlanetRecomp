/* tp_scene.h - a custom level's scenery from a file of its own (tp_scene.c). */
#ifndef TP_SCENE_H
#define TP_SCENE_H

#include <stddef.h>
#include <stdint.h>
#include "cpu_state.h"

void tp_scene_activate(void);                           /* standard activation, after tp_render_activate */
void tp_scene_draw(CPUState *cpu, uint32_t address);    /* TP_HOOK_WORLD: its polygons into the game's buckets */
void tp_scene_solid(CPUState *cpu, uint32_t address);   /* TP_HOOK_*_CELL: the solid faces a question needs */

#endif
