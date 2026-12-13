/* tp_research.c - see tp_research.h. How each tool was used: docs/RESEARCH.md. */
#include "tp_research.h"
#include "tp_char.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_platform.h"
#include "tp_ride.h"
#include "tp_spin.h"
#include "tp_watch.h"
#include "host_osd.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static int rs_on = 0;
int tp_research_on(void) { return rs_on; }
void tp_research_activate(void) { rs_on = 1; tp_log(TPL_RESEARCH, "research tools on (F5 RAM snapshot, F8 VRAM dump)"); }

/* research/disc/ in the working folder (the game folder; the project folder in a dev build), where every snapshot
 * goes: made when it isn't there. A release has no such folder, so every snapshot failed there. */
static void rs_make_dir(void) { if (tp_make_dir("research")) tp_make_dir("research/disc"); }

/* ------------------------------------------------------------ F5: RAM snapshot --
 * Numbered on from the snapshots already there, so a new session never overwrites them. */
static void tp_rs_ram_snapshot(void) {
    static tp_edge f5;
    static int n = -1;
    if (!tp_key_pressed(TP_KEY_F5, &f5)) return;
    rs_make_dir();
    char path[64], label[48];
    if (n < 0)
        for (n = 0;; ++n) {
            snprintf(path, sizeof path, "research/disc/ram_%02d.bin", n);
            FILE *f = tp_fopen(path, "rb");
            if (!f) break;
            fclose(f);
        }
    snprintf(path, sizeof path, "research/disc/ram_%02d.bin", n);
    if (!tp_dump_guest(path, 0x80000000u, 0x80200000u)) { tp_note(3000, "RAM snapshot failed: could not write %s", path); return; }
    const uint32_t slot = tp_r32(TP_LEVEL_CUR);
    tp_log(TPL_RESEARCH, "RAM snapshot %s (%s, slot %d)", path, tp_level_label(slot, label, sizeof label), (int)(int32_t)slot);
    tp_note(3000, "RAM snapshot %02d saved: %s", n, label);
    ++n;
}

/* ------------------------------------------------------------- F8: VRAM dump --
 * Read through the GPU port (GP0 C0 "copy VRAM to CPU", then GPUREAD), from the frame
 * hook. (The game's own StoreImage into GPU-DMA memory returned zeros; the port works.) */
static int rs_vram_req = 0;
static void tp_rs_vram_key(void) { static tp_edge f8; if (tp_key_pressed(TP_KEY_F8, &f8)) rs_vram_req = 1; }
void tp_research_hook(void) {
    if (!rs_vram_req) return;
    rs_vram_req = 0;
    static int n = 0;
    char path[64];
    rs_make_dir();
    snprintf(path, sizeof path, "research/disc/vram_%02d.bin", n++);
    FILE *f = tp_fopen(path, "wb");
    if (!f) { tp_note(2000, "VRAM dump failed: could not write %s", path); return; }
    tp_w32(TP_GPU_GP0, TP_GP0_COPY_FROM_VRAM);
    tp_w32(TP_GPU_GP0, 0u);                                     /* from x 0, y 0 */
    tp_w32(TP_GPU_GP0, (512u << 16) | 1024u);                   /* 1024 x 512 */
    for (uint32_t i = 0; i < 1024u * 512u / 2u; ++i) {
        const uint32_t w = tp_r32(TP_GPU_GP0);
        fwrite(&w, 4, 1, f);
    }
    fclose(f);
    tp_log(TPL_RESEARCH, "VRAM dump %s", path);
    host_osd_push("VRAM dumped", 1200);
}

/* ------------------------------------------------------------- input logger --
 * One line per change of the buttons held, the game state or the animation slot:
 * shows which slot and state each move uses, and for how many ticks. */
static void tp_rs_input(void) {
    static const char *names[16] = {"Select", "L3", "R3", "Start", "Up", "Right", "Down", "Left",
                                    "L2", "R2", "L1", "R1", "Triangle", "Circle", "Cross", "Square"};
    static unsigned prev_pad = 0xFFFFFFFFu, prev_slot = 0xFFu;
    static int prev_state = -1;
    const unsigned pad = ~(unsigned)tp_r16(TP_PAD_RAW) & 0xFFFFu;   /* active-low -> held */
    const int state = (int)tp_r32(TP_GAME_STATE);
    const unsigned slot = tp_r8(TP_ANIM_SLOT);
    if (pad == prev_pad && state == prev_state && slot == prev_slot) return;
    char held[200]; size_t k = 0; held[0] = 0;
    for (unsigned b = 0; b < 16u && k + 12 < sizeof held; ++b)
        if (pad & (1u << b)) { const int w = snprintf(held + k, sizeof held - k, "%s%s", k ? "+" : "", names[b]); if (w > 0) k += (size_t)w; }
    tp_log(TPL_INPUT, "tick %u  buttons %-24s  state %d  slot %u  (Crash %s)",
           tp_r32(TP_GAME_TICK), k ? held : "-", state, slot, tp_char()->on ? "on" : "off");
    prev_pad = pad; prev_state = state; prev_slot = slot;
}

/* ------------------------------------------------------------- hit detector --
 * Compares every entity and breakable halfword by halfword (+0x00..+0x10E) with the
 * previous game frame. Fields that change in an object's first 120 game frames (movement,
 * animation, timers) are muted; so is any field after 3 changes. Everything else is
 * logged: that is how the hit bits and the death countdown were found.
 * It runs only on frames where the game's tick steps on (its logic ran: not while a level
 * loads or the game is paused - leaving the title zeroed every object's fields at tick 555,
 * the state still play), and starts over, learning afresh, when the level slot changes. */
#define TP_HD_MAX 128u
#define TP_HD_HW  0x88u
static uint32_t hd_obj[TP_HD_MAX], hd_n = 0, hd_frame = 0, hd_slot = TP_SLOT_NONE, hd_tick = 0;
static uint16_t hd_prev[TP_HD_MAX][TP_HD_HW], hd_age[TP_HD_MAX];
static uint8_t  hd_noise[TP_HD_MAX][TP_HD_HW];
static void tp_rs_hits(void) {
    const int jx = tp_s16(TP_PLAYER_POS), jy = tp_s16(TP_PLAYER_POS + 2u), jz = tp_s16(TP_PLAYER_POS + 4u);
    const uint32_t tick = tp_r32(TP_GAME_TICK), slot = tp_r32(TP_LEVEL_CUR);
    if (slot != hd_slot) {                                     /* a new level: its objects, learnt afresh */
        hd_slot = slot; hd_n = 0; hd_frame = 0; hd_tick = tick;
        return;
    }
    if (tick == hd_tick) return;                               /* the game's logic did not run */
    hd_tick = tick;
    if (hd_frame++ % 60u == 0u) {                              /* rebuild the list every 60 game frames */
        static uint32_t found[TP_HD_MAX];
        static uint16_t prev[TP_HD_MAX][TP_HD_HW], age[TP_HD_MAX];
        static uint8_t noise[TP_HD_MAX][TP_HD_HW];
        uint32_t nf = 0;
        static const uint32_t heads[2] = { TP_ENTITY_HEAD, TP_BREAKABLE_HEAD };
        for (unsigned l = 0; l < 2u; ++l) {
            uint32_t guard = 0;
            for (uint32_t p = tp_r32(heads[l]); tp_is_ram(p) && nf < TP_HD_MAX && guard < 512u; p = tp_r32(p + TP_ENT_NEXT), ++guard)
                if (p != TP_PLAYER) found[nf++] = p;
        }
        for (uint32_t i = 0; i < hd_n; ++i) {
            uint32_t k = 0; while (k < nf && found[k] != hd_obj[i]) ++k;
            if (k == nf) tp_log(TPL_HIT, "tick %u object %08X gone", tick, hd_obj[i]);
        }
        for (uint32_t k = 0; k < nf; ++k) {
            uint32_t i = 0; while (i < hd_n && hd_obj[i] != found[k]) ++i;
            if (i < hd_n) { memcpy(prev[k], hd_prev[i], sizeof prev[k]); memcpy(noise[k], hd_noise[i], sizeof noise[k]); age[k] = hd_age[i]; continue; }
            age[k] = 0;
            for (uint32_t h = 0; h < TP_HD_HW; ++h) prev[k][h] = tp_r16(found[k] + 2u * h);
            memset(noise[k], 0, sizeof noise[k]);
            if (hd_n) tp_log(TPL_HIT, "tick %u object %08X new (brain %08X)", tick, found[k], tp_r32(found[k] + TP_ENT_BRAIN));
        }
        memcpy(hd_obj, found, sizeof found[0] * nf); memcpy(hd_prev, prev, sizeof prev[0] * nf);
        memcpy(hd_noise, noise, sizeof noise[0] * nf); memcpy(hd_age, age, sizeof age[0] * nf);
        if (!hd_n && nf) tp_log(TPL_HIT, "tick %u watching %u objects (learning for 120 game frames)", tick, nf);
        hd_n = nf;
    }
    for (uint32_t i = 0; i < hd_n; ++i) {
        const uint32_t p = hd_obj[i];
        const int learning = hd_age[i] < 120u;
        if (learning) ++hd_age[i];
        for (uint32_t h = 0; h < TP_HD_HW; ++h) {
            const uint16_t v = tp_r16(p + 2u * h);
            if (v == hd_prev[i][h]) continue;
            if (learning) hd_noise[i][h] = 3u;
            else if (hd_noise[i][h] < 3u && ++hd_noise[i][h] < 3u) {
                const double dx = tp_s16(p) - jx, dy = tp_s16(p + 2u) - jy, dz = tp_s16(p + 4u) - jz;
                tp_log(TPL_HIT, "tick %u object %08X (brain %08X, %d from Jim) +%02X: %d -> %d (%04X -> %04X)",
                       tick, p, tp_r32(p + TP_ENT_BRAIN), (int)sqrt(dx * dx + dy * dy + dz * dz),
                       2u * h, (int16_t)hd_prev[i][h], (int16_t)v, hd_prev[i][h], v);
            }
            hd_prev[i][h] = v;
        }
    }
}

/* ------------------------------------------------------- player-model report --
 * Whenever the level or the player's model changes: log level, model, vertex count,
 * animation slots and radius (tools/tour_summary.py reads these). Each new (level,
 * model) pair also gets one RAM snapshot once the game is in normal play, as
 * research/disc/player_L<slot>_<model>.bin - what jim_extract.py needs to build a
 * blob for that model. Existing snapshots are not overwritten. */
static void tp_rs_level_report(void) {
    static uint32_t last_level = 0xFFFFFFFFu, last_model = 0xFFFFFFFFu, pend_model = 0;
    const uint32_t level = tp_r32(TP_LEVEL_CUR), inst = tp_r32(TP_ANIM_INST);
    const uint32_t model = tp_is_ram(inst) ? tp_r32(inst + TP_INST_MODEL) : 0u;
    const tp_char_state *c = tp_char();
    if (pend_model && model == pend_model && !c->on && tp_r32(TP_GAME_STATE) == TP_STATE_PLAY) {
        char path[80];
        rs_make_dir();
        snprintf(path, sizeof path, "research/disc/player_L%02u_%08X.bin", level, model);
        FILE *f = tp_fopen(path, "rb");
        if (f) fclose(f);
        else if (tp_dump_guest(path, 0x80000000u, 0x80200000u)) tp_log(TPL_LEVEL, "RAM snapshot %s", path);
        pend_model = 0;
    }
    if (c->on && (model == c->model || model == tp_spin_model())) return;   /* our own swaps */
    if (model && !tp_is_model(model)) return;                              /* mid-load */
    if (level == last_level && model == last_model) return;
    last_level = level; last_model = model;
    char lvl[48];
    if (!tp_is_ram(inst) || !model) {
        tp_log(TPL_LEVEL, "%s (slot %d): no player model", tp_level_label(level, lvl, sizeof lvl), (int)(int32_t)level);
        return;
    }
    const uint32_t t = tp_r32(inst + TP_INST_TABLE), end = tp_r32(inst + TP_INST_TABLE_END);
    const uint32_t slots = (tp_is_ram(t) && tp_is_ram(end) && end > t && (end - t) / 4u <= 128u) ? (end - t) / 4u : 0u;
    tp_log(TPL_LEVEL, "%s (slot %d): player instance %08X, model %08X, %u vertices, %u animation slots, radius %u",
           tp_level_label(level, lvl, sizeof lvl), (int)(int32_t)level, inst, model, tp_r16(inst + TP_INST_NV), slots,
           tp_r16(inst + TP_INST_RADIUS));
    pend_model = model;
}

void tp_research_frame(void) {
    tp_rs_ram_snapshot();
    tp_rs_vram_key();
    tp_rs_input();
    tp_rs_hits();
    tp_rs_level_report();
}
