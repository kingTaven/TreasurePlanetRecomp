/* tp_mem.h - the extra guest memory our features use, as fixed arenas.
 *
 * The framework gives plugins memory in Expansion 1 (0x9F000000) and never frees it,
 * so each feature gets one arena, reserved once (at activation, so the layout is the
 * same every run, which save states rely on) and reset when what it holds is replaced.
 *
 *   blob   the character blob (crash_tp*.bin) and his vertex buffer - reset when a
 *          different blob loads (another Jim, or F7)
 *   level  per swap: the empty model and the copies of Jim's attachments (hidden,
 *          weapon-only) - reset at every swap-in, so no copy outlives its level
 *   ride   the character's rider copy in a race - reset for every build
 *   menu   Level Select's pages and labels in the pause menu - built once
 *   notes  what the Crash feature remembers about all this (below)
 *
 * Allocations are 16-byte aligned. A request that doesn't fit fails (returns 0) and
 * says so in the log; nothing silently overflows into a neighbour. */
#ifndef TP_MEM_H
#define TP_MEM_H
#include <stdint.h>

typedef struct {
    const char *name;
    uint32_t size;      /* bytes to reserve */
    uint32_t base;      /* 0 until reserved */
    uint32_t used;      /* bytes in use now */
    uint32_t peak;      /* most ever in use */
    uint32_t failed;    /* requests that did not fit */
} tp_arena;

extern tp_arena tp_mem_blob, tp_mem_level, tp_mem_ride, tp_mem_menu, tp_mem_notebook;

int      tp_mem_reserve_all(void);                         /* the Crash feature's four: 1 if all reserved */
int      tp_mem_reserve(tp_arena *a);                      /* one arena (another feature's) */
uint32_t tp_mem_alloc(tp_arena *a, uint32_t bytes);        /* 0 if it doesn't fit (logged) */
void     tp_mem_reset(tp_arena *a);
int      tp_mem_owns(const tp_arena *a, uint32_t addr);    /* addr is inside a's reserved block */
void     tp_mem_summary(char *out, unsigned cap);          /* one line for the overlay */

/* Notes. A module's own variables say what lies in an arena, which of the game's words it changed and what they held. A save
 * state brings the game's memory and the arenas back, but not those variables: so they are written into the notes arena too,
 * after each frame, and read back when a state is loaded, in this run of the game or in a later one. */
void     tp_mem_note(void *data, uint32_t bytes);          /* at activation, always in the same order */
void     tp_mem_notes_keep(void);                          /* after each frame: only what changed is written */
int      tp_mem_notes_load(void);                          /* a state was loaded: 1, or 0 when it holds no notes */
uint32_t tp_mem_notes_size(void);

#endif
