/* tp_mem.c - see tp_mem.h */
#include "tp_mem.h"
#include "tp_log.h"
#include "mod_plugins.h"
#include "tp_guest.h"
#include <stdio.h>
#include <string.h>

/* Sizes: the shirt Jim's blob is 508 KB with its 180-vertex buffer; Level 14's rider
 * copy, the biggest, about 140 KB (tests/test_char.c and test_ride.c check both). */
tp_arena tp_mem_blob  = { "blob",  0x88000u, 0, 0, 0, 0 };   /* 544 KB */
tp_arena tp_mem_level = { "level", 0x10000u, 0, 0, 0, 0 };   /*  64 KB */
tp_arena tp_mem_ride  = { "ride",  0x30000u, 0, 0, 0, 0 };   /* 192 KB */
tp_arena tp_mem_menu  = { "menu",  0x2000u,  0, 0, 0, 0 };   /*   8 KB */
tp_arena tp_mem_notebook = { "notes", 0x1000u, 0, 0, 0, 0 };  /*   4 KB */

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
    const int ok = tp_mem_reserve(&tp_mem_blob) & tp_mem_reserve(&tp_mem_level) & tp_mem_reserve(&tp_mem_ride) & tp_mem_reserve(&tp_mem_notebook);
    if (ok) {                                                    /* how full each is belongs to the notes too */
        tp_mem_note(&tp_mem_blob.used, 4u); tp_mem_note(&tp_mem_level.used, 4u); tp_mem_note(&tp_mem_ride.used, 4u);
    }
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

/* ------------------------------------------------------------------ the notes (tp_mem.h) --
 * The arena holds a mark, the size of all notes, then the notes one after another. */
#define TP_NOTES_MARK 0x31545054u    /* "TPT1" */
#define TP_NOTES_MAX  24u
static struct { void *data; uint32_t bytes; } tp_note_of[TP_NOTES_MAX];
static uint32_t tp_nnotes, tp_notes_bytes = 8u;
static uint32_t tp_notes_there[0x1000u / 4u];                /* what the arena holds now */

uint32_t tp_mem_notes_size(void) { return tp_notes_bytes; }

void tp_mem_note(void *data, uint32_t bytes) {
    for (uint32_t i = 0; i < tp_nnotes; ++i) if (tp_note_of[i].data == data) return;       /* a second activation */
    if (tp_nnotes >= TP_NOTES_MAX || tp_notes_bytes + bytes > tp_mem_notebook.size) {
        ++tp_mem_notebook.failed;
        tp_log(TPL_MEM, "no room for a note of %u bytes - it won't come back with a save state", bytes);
        return;
    }
    tp_note_of[tp_nnotes].data = data; tp_note_of[tp_nnotes].bytes = bytes;
    ++tp_nnotes;
    tp_notes_bytes += bytes;
}

void tp_mem_notes_keep(void) {
    static uint32_t now[0x1000u / 4u];
    if (!tp_mem_notebook.base) return;
    now[0] = TP_NOTES_MARK; now[1] = tp_notes_bytes;
    uint8_t *to = (uint8_t *)now + 8u;
    for (uint32_t i = 0; i < tp_nnotes; ++i) { memcpy(to, tp_note_of[i].data, tp_note_of[i].bytes); to += tp_note_of[i].bytes; }
    for (uint32_t w = 0; 4u * w < tp_notes_bytes; ++w)
        if (now[w] != tp_notes_there[w]) { tp_w32(tp_mem_notebook.base + 4u * w, now[w]); tp_notes_there[w] = now[w]; }
}

int tp_mem_notes_load(void) {
    if (!tp_mem_notebook.base) return 0;
    for (uint32_t w = 0; w < tp_mem_notebook.size / 4u; ++w) tp_notes_there[w] = tp_r32(tp_mem_notebook.base + 4u * w);
    if (tp_notes_there[0] != TP_NOTES_MARK || tp_notes_there[1] != tp_notes_bytes) return 0;
    const uint8_t *from = (const uint8_t *)tp_notes_there + 8u;
    for (uint32_t i = 0; i < tp_nnotes; ++i) { memcpy(tp_note_of[i].data, from, tp_note_of[i].bytes); from += tp_note_of[i].bytes; }
    if (tp_mem_blob.used > tp_mem_blob.size || tp_mem_level.used > tp_mem_level.size || tp_mem_ride.used > tp_mem_ride.size) return 0;
    return 1;
}
