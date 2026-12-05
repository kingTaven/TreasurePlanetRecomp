/* tp_flycam.c - the developers' free camera (developer option "FlyCam").
 *
 * Click both sticks to fly the camera; both again to return to Jim; the right stick
 * alone (while flying) brings Jim to the camera. The game switches FlyCam only when the
 * pause menu closes (0x8006C660), with these calls, which we repeat from the frame hook
 * (inside the game's frame, registers saved and restored around them):
 *   enter: 0x80038D60(), then set game state 0x8005955C(3, 0, 0)
 *   exit:  0x80038E5C(), then set game state 0x8005955C(448, 0, 0)
 *   both:  0x8002CE34() - which also puts Jim back where FlyCam started, so the
 *          teleport writes his position after the whole exit sequence. */
#include "tp_flycam.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_platform.h"
#include "cpu_state.h"
#include <string.h>

void func_80038D60(CPUState *cpu);   /* FlyCam enter */
void func_80038E5C(CPUState *cpu);   /* FlyCam exit */
void func_8005955C(CPUState *cpu);   /* set game state (a0) */
void func_8002CE34(CPUState *cpu);   /* after either */

static int fly_request = 0;          /* 1 toggle, 2 exit and bring Jim; set by vblank, consumed by the hook */
static int fly_wait = 0;

/* FlyCam is on when the game is in its FlyCam state; TP_FLY_ACTIVE is only set when it
 * was entered through the pause menu, so it is a second signal. */
static int tp_fly_on(void) { return tp_r32(TP_GAME_STATE) == TP_STATE_FLYCAM || tp_r32(TP_FLY_ACTIVE) != 0u; }

static void tp_fly_call(CPUState *cpu, void (*fn)(CPUState *), uint32_t a0) {
    cpu->gpr[4] = a0; cpu->gpr[5] = 0u; cpu->gpr[6] = 0u;
    fn(cpu);
}

static void tp_jim_place(int32_t x, int32_t y, int32_t z) {    /* every copy of Jim's position */
    static const uint32_t s16s[] = { TP_PLAYER_POS, TP_PLAYER_PREV_POS, TP_JIM_POS_S16_3 };
    static const uint32_t fx12[] = { TP_JIM_POS_FX_1, TP_JIM_POS_FX_2 };
    for (unsigned i = 0; i < sizeof s16s / sizeof s16s[0]; ++i) {
        tp_w16(s16s[i], (uint16_t)x); tp_w16(s16s[i] + 2u, (uint16_t)y); tp_w16(s16s[i] + 4u, (uint16_t)z);
    }
    for (unsigned i = 0; i < sizeof fx12 / sizeof fx12[0]; ++i) {
        tp_w32(fx12[i], (uint32_t)(x * 4096)); tp_w32(fx12[i] + 4u, (uint32_t)(y * 4096)); tp_w32(fx12[i] + 8u, (uint32_t)(z * 4096));
    }
}

void tp_flycam_hook(CPUState *cpu) {
    if (!fly_request) return;
    const int teleport = fly_request == 2;
    fly_request = 0;
    const int was_on = tp_fly_on();
    if (teleport && !was_on) return;                          /* already left FlyCam */
    const int32_t h  = (int32_t)tp_r32(TP_JIM_HEIGHT);         /* camera position before the exit moves anything */
    const int32_t cx = tp_s16(TP_CAMERA_POS), cy = tp_s16(TP_CAMERA_POS + 2u),
                  cz = tp_s16(TP_CAMERA_POS + 4u) - ((h + (int32_t)((uint32_t)h >> 31)) >> 1);
    uint32_t gpr[32];
    const uint32_t pc = cpu->pc, hi = cpu->hi, lo = cpu->lo;
    memcpy(gpr, cpu->gpr, sizeof gpr);
    if (!was_on) { tp_fly_call(cpu, func_80038D60, 0u); tp_fly_call(cpu, func_8005955C, TP_STATE_FLYCAM); }
    else         { tp_fly_call(cpu, func_80038E5C, 0u); tp_fly_call(cpu, func_8005955C, TP_STATE_PLAY); }
    tp_fly_call(cpu, func_8002CE34, 0u);
    if (teleport) tp_jim_place(cx, cy, cz);
    memcpy(cpu->gpr, gpr, sizeof gpr);
    cpu->pc = pc; cpu->hi = hi; cpu->lo = lo;
    const int now_on = teleport ? 0 : !was_on;                /* the game applies it a frame later */
    tp_note(1500, "%s", teleport ? "FlyCam: Jim moved to camera" : (now_on ? "FlyCam: On" : "FlyCam: Off"));
    tp_log(TPL_FLY, "%s -> %s%s (camera %d %d %d)", was_on ? "on" : "off", now_on ? "on" : "off",
           teleport ? " [teleport]" : "", (int)cx, (int)cy, (int)cz);
}

void tp_flycam_frame(void) {
    static unsigned prev = 0;
    static int r3_with_l3 = 0;                                /* L3 was down during this R3 hold */
    const unsigned b = tp_stick_clicks();
    const unsigned pressed = b & ~prev, released = prev & ~b;
    prev = b;
    if (fly_request && ++fly_wait > 30) {                     /* the hook never ran: drop it */
        fly_request = 0;
        tp_log(TPL_FLY, "request dropped (frame hook not reached)");
    }
    int want = 0;
    if (pressed & 2u) r3_with_l3 = (b & 1u) != 0u;
    if ((b & 3u) == 3u) { r3_with_l3 = 1; if (pressed & 3u) want = 1; }   /* both sticks: toggle */
    if ((released & 2u) && !r3_with_l3) want = 2;             /* R3 alone: exit at the camera */
    if (!want || fly_request) return;
    if (want == 2 && !tp_fly_on()) return;
    const uint32_t slot = tp_r32(TP_LEVEL_CUR), page = tp_r32(TP_MENU_PAGE), state = tp_r32(TP_GAME_STATE);
    const int ok = slot >= TP_SLOT_HUB && slot <= TP_SLOT_CREDITS && page == 0u &&
                   (tp_fly_on() || (state == TP_STATE_PLAY && tp_r8(TP_FLY_BLOCK) == 0u));
    if (!ok) {
        tp_log(TPL_FLY, "refused (slot %u, page %08X, state %u, flag %u, block %u)", slot, page, state, tp_r32(TP_FLY_ACTIVE), tp_r8(TP_FLY_BLOCK));
        tp_note(1200, "FlyCam: not available here");
        return;
    }
    fly_request = want;
    fly_wait = 0;
}
