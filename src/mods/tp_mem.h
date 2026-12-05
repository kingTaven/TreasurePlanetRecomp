/* tp_mem.h - the extra guest memory our features use, as fixed arenas.
 *
 * The framework gives plugins memory in Expansion 1 (0x9F000000) and never frees it,
 * so allocating on demand leaked: every F7 reload and every switch between the coat
 * and shirt Jim kept the old 500 KB blob. Instead each feature gets one arena,
 * reserved once (at activation, so the memory layout is the same every run, which
 * save states rely on) and reused: an arena is reset when what it holds is replaced.
 *
 *   blob   the character blob (crash_tp*.bin) and his vertex buffer - reset when a
 *          different blob loads (another Jim, or F7)
 *   level  per swap: the empty model and the copies of Jim's attachments (hidden,
 *          weapon-only) - reset at every swap-in, so no copy outlives its level
 *   ride   the character's rider copy in a race - reset for every build
 *   menu   Level Select's pages and labels in the pause menu - built once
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

extern tp_arena tp_mem_blob, tp_mem_level, tp_mem_ride, tp_mem_menu;

int      tp_mem_reserve_all(void);                         /* the Crash feature's three: 1 if all reserved */
int      tp_mem_reserve(tp_arena *a);                      /* one arena (another feature's) */
uint32_t tp_mem_alloc(tp_arena *a, uint32_t bytes);        /* 0 if it doesn't fit (logged) */
void     tp_mem_reset(tp_arena *a);
int      tp_mem_owns(const tp_arena *a, uint32_t addr);    /* addr is inside a's reserved block */
void     tp_mem_summary(char *out, unsigned cap);          /* one line for the overlay */

#endif
