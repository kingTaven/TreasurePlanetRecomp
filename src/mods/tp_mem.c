/* tp_mem.c - see tp_mem.h */
#include "tp_mem.h"
#include "tp_log.h"
#include "mod_plugins.h"
#include <stdio.h>

/* Sizes: the shirt Jim's blob is 508 KB with its 180-vertex buffer; Level 14's rider
 * copy, the biggest, about 140 KB (tests/test_memory.c checks both against these). */
tp_arena tp_mem_blob  = { "blob",  0x88000u, 0, 0, 0, 0 };   /* 544 KB */
tp_arena tp_mem_level = { "level", 0x10000u, 0, 0, 0, 0 };   /*  64 KB */
tp_arena tp_mem_ride  = { "ride",  0x30000u, 0, 0, 0, 0 };   /* 192 KB */
tp_arena tp_mem_menu  = { "menu",  0x2000u,  0, 0, 0, 0 };   /*   8 KB */

int tp_mem_reserve(tp_arena *a) {
    if (a->base) return 1;
    a->base = psx_mod_alloc_guest_memory(a->size, 16u);
    if (!a->base) {
        tp_log(TPL_MEM, "could not reserve the %s arena (%u KB) - its feature will not work", a->name, a->size / 1024u);
        return 0;
    }
    tp_log(TPL_MEM, "%s arena: %u KB at %08X", a->name, a->size / 1024u, a->base);
    return 1;
}

int tp_mem_reserve_all(void) {
    const int ok = tp_mem_reserve(&tp_mem_blob) & tp_mem_reserve(&tp_mem_level) & tp_mem_reserve(&tp_mem_ride);
    return ok;
}

uint32_t tp_mem_alloc(tp_arena *a, uint32_t bytes) {
    if (!a->base && !tp_mem_reserve(a)) { ++a->failed; return 0; }   /* reservation failed at activation: try once more */
    const uint32_t at = (a->used + 15u) & ~15u;
    if (bytes > a->size || at > a->size - bytes) {
        ++a->failed;
        tp_log(TPL_MEM, "%s arena full: %u bytes wanted, %u of %u in use", a->name, bytes, a->used, a->size);
        return 0;
    }
    a->used = at + bytes;
    if (a->used > a->peak) a->peak = a->used;
    return a->base + at;
}

void tp_mem_reset(tp_arena *a) { a->used = 0; }

int tp_mem_owns(const tp_arena *a, uint32_t addr) {
    return a->base && addr >= a->base && addr < a->base + a->size;
}

void tp_mem_summary(char *out, unsigned cap) {
    snprintf(out, cap, "Mem blob %u/%uK level %u/%uK ride %u/%uK",
             tp_mem_blob.used / 1024u, tp_mem_blob.size / 1024u,
             tp_mem_level.used / 1024u, tp_mem_level.size / 1024u,
             tp_mem_ride.used / 1024u, tp_mem_ride.size / 1024u);
}
