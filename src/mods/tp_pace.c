/* tp_pace.c - the game's own pace.
 *
 * The game shows a picture for two screens (30 a second). When it is done early, frame_end (0x8001BCCC) waits in a loop:
 * VSync(-1), the count of screens so far, until that reaches TP_FRAME_TARGET. On a PS1 the wait is free; a recompiled game
 * runs every round of it on your computer. The framework goes straight to the next screen instead: idle_skip and
 * idle_skip_poll_sites in game.toml, the loop's address. Same clock, same memory, less work; PSX_IDLE_SKIP=0 runs every
 * round, for comparing.
 *
 * In busy places (the start of Level 6, the races) the PS1's processor isn't done after two screens, and the picture stays for a third.
 * Steady Speed gives it more time: the same instructions count as fewer cycles (guest_cycle_scale in game.toml, [timing]), while
 * screen, sound and disc keep their pace. That changes the game's timing: a mod of its own, off by default, not for timed runs.
 * It works only while the game draws one picture after another. Elsewhere some waits count the rounds of a loop instead of
 * watching a clock, and a faster processor counts too fast: in a movie the game goes on after 65,536 rounds, the picture
 * whole or not (0x800529F8), and the strips the movie chip still sends land in the next one; Sony's VSync gives up after
 * 32,768 (0x80099830), which it did once at every start with OpenBIOS. */
#include "tp_pace.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "mod_plugins.h"
#include "psx_cycles.h"
#include <stdio.h>
#include <stdlib.h>

/* frame_end has just set its next target (the last picture's count + 2): not at the start, in a movie, or where nothing moves */
static int tp_one_after_another(void) {
    const int32_t target = (int32_t)tp_r32(TP_FRAME_TARGET), late = (int32_t)tp_r32(TP_VBLANKS) - target;
    return target && late >= -2 && late <= 8 && tp_r32(TP_MDEC_CALLBACK) != TP_MOVIE_STRIP_DONE;
}

/* The framework shuts the gate whenever the mods start again; a loaded save state brings its own, so it is said every screen. */
void tp_pace_steady_frame(void) {
    psx_mod_set_guest_cycle_scale_gate(tp_one_after_another());
}

/* TP_PACELOG=<file>: at each game tick the count of screens, the tick, the CPU's cycles so far and those of them spent
 * waiting (idle_skip), the level and the state: how full each tick is. */
void tp_pace_frame(void) {
    static FILE *f;
    static int tried;
    static uint32_t last = 0xFFFFFFFFu;
    if (!tried) { const char *e = getenv("TP_PACELOG"); tried = 1; if (e && *e) f = fopen(e, "wb"); }
    if (!f) return;
    const uint32_t r[6] = { tp_r32(TP_VBLANKS), tp_r32(TP_GAME_TICK), (uint32_t)psx_get_cycle_count(), (uint32_t)g_idle_skip_cycles, tp_r32(TP_LEVEL_CUR), tp_r32(TP_GAME_STATE) };
    if (r[1] == last) return;
    last = r[1];
    fwrite(r, 4, 6, f);
    fflush(f);
}
