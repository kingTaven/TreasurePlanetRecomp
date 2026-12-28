/* tp_char.h - playing as another character (Crash) on foot. F11 points Jim's instance, animation
 * slots and decoded-vertex buffer at the character's model, records and buffer, from a blob built
 * by tools/crash/crash_to_tp.py (crash_tp.bin for Level 1's coat Jim, crash_tp_<n>.bin for a Jim
 * with n vertices); Jim's head and weapon arms get hidden or weapon-only copies. F11 again restores
 * Jim exactly; in a race it goes to the rider (tp_ride.h). F7 reloads the files from disk.
 * Structure: docs/ARCHITECTURE.md. */
#ifndef TP_CHAR_H
#define TP_CHAR_H
#include <stdint.h>

/* What is loaded and swapped, read-only for other modules. */
typedef struct {
    /* the blob in guest memory (blob arena); 0 = none loaded */
    uint32_t base;      /* start of the relocated blob */
    uint32_t buf;       /* his decoded-vertex buffer (its 8-byte header just before) */
    uint32_t nv;        /* vertices in his model */
    uint32_t nvbuf;     /* vertices the buffer holds (the spin model may have more) */
    uint32_t model;     /* his FE07 model */
    uint32_t nanim, atab, smap, nslotmap;   /* his records, their table, Jim-slot -> record map */
    uint32_t radius, version;
    uint32_t src_nv;    /* the Jim (vertex count) the blob was built for */
    /* the swap; valid while on */
    int on;
    uint32_t inst, table, nslots;           /* Jim's instance, animation table, slots in it */
    uint32_t jim_model, jim_buf;            /* Jim's own, to restore */
} tp_char_state;

const tp_char_state *tp_char(void);

void tp_char_activate(void);   /* feature activation: reserve memory */
void tp_char_frame(void);      /* every frame (feature vblank): keys, keep the swap right */
void tp_char_state_loaded(void);   /* a save state was loaded: whoever was in when it was made is in now */

/* For the spin: decode frame 0 of one of his records into his vertex buffer. */
void tp_char_write_key(uint32_t rec);
/* Is a record pointer one of his (inside the loaded blob)? */
int tp_char_owns(uint32_t addr);

/* Attachments (tp_char_attach.c): Jim's head and weapon arms, see there. */
void tp_att_notes(void);           /* at activation: what a save state must carry (tp_mem.h) */
int  tp_att_sane(void);            /* ...and, back from one: its counts are within our tables */
void tp_att_begin(void);           /* a new swap: forget all copies */
void tp_att_scan(void);            /* add attachments the game created since */
void tp_att_update(int spinning);  /* hide them / show only the weapon in action */
void tp_att_restore(void);         /* Jim's own models back (same level only) */
void tp_att_forget(void);          /* the game rebuilt Jim: drop everything, write nothing */
unsigned tp_att_count(void);

#endif
