/* tp_spin.h - Crash's spin, an ACTION of the character. An action is data (tp_action): what
 * starts it, how long it plays, what it hits. The animation and its textures come from the
 * blob's "SPIN" block (written by tools/crash/crash_to_tp.py). */
#ifndef TP_SPIN_H
#define TP_SPIN_H
#include <stdint.h>

typedef struct {
    const char *name;
    uint16_t button;        /* pad bit that starts it (TP_BTN_*) */
    uint16_t delay_ticks;   /* the game must still be in normal play this many ticks later */
    uint16_t hit_bits;      /* the game's own hit bits it sets on targets (TP_HIT_*) */
    int16_t  hit_reach;     /* from the character's centre to the target's edge */
} tp_action;

extern const tp_action tp_spin_action;

/* Called by tp_char.c: */
void tp_spin_notes(void);        /* at activation: what a save state must carry (tp_mem.h) */
int  tp_spin_sane(void);         /* ...and, back from one: its counts are within our tables */
void tp_spin_none(void);         /* a save state without notes: as after the start */
void tp_spin_parse(uint32_t base, uint32_t bytes, uint32_t block_off, uint32_t nvbuf, uint32_t version);   /* blob loaded */
void tp_spin_forget(void);       /* blob unloaded */
uint32_t tp_spin_model(void);    /* 0 if the blob has no spin */
int  tp_spin_active(void);       /* playing now (the model on Jim's instance is the spin model) */
void tp_spin_frame(void);        /* every frame while the character is in */
void tp_spin_stop(void);         /* end now and put his own pose back */
void tp_spin_cancel(void);       /* the game rebuilt Jim: forget, write nothing */
int  tp_spin_is_ground_slot(unsigned slot);

/* Called from the frame hook (inside the game's frame): spin textures into VRAM. */
void tp_spin_vram_service(void);

#endif
