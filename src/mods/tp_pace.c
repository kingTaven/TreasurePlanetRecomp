/* tp_pace.c - the game's own pace.
 *
 * The game shows a picture for two screens (30 a second). When it is done early, frame_end (0x8001BCCC) waits in a loop:
 * VSync(-1), the count of screens so far, until that reaches TP_FRAME_TARGET. On a PS1 the wait is free; a recompiled game
 * runs every round of it on your computer. The framework counts those rounds instead of running them
 * (psx_game_wait_set): same clock, same memory, less work. TP_WAIT_RUN=1 runs them all, for comparing.
 *
 * In busy places (the start of Level 6, the races) the PS1's processor isn't done after two screens, and the picture stays for a third.
 * Steady Speed gives it more time: the same instructions count as fewer cycles (psx_set_cpu_overclock), while screen, sound
 * and disc keep their pace. That changes the game's timing: a mod of its own, off by default, not for timed runs.
 * It works only while the game draws one picture after another. Elsewhere some waits count the rounds of a loop instead of
 * watching a clock, and a faster processor counts too fast: in a movie the game goes on after 65,536 rounds, the picture
 * whole or not (0x800529F8), and the strips the movie chip still sends land in the next one; Sony's VSync gives up after
 * 32,768 (0x80099830), which it did once at every start with OpenBIOS. */
#include "tp_pace.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "mod_plugins.h"
#include <stdio.h>
#include <stdlib.h>

#define TP_WAIT_LOOP 0x8001BDF0u         /* frame_end: jal VSync(-1); the branch at 0x8001BE04 comes back here */
#define TP_STEADY_PERCENT 150u

static int s_run_all;
static uint32_t s_steady, s_speed;           /* Steady Speed's percent, and what the framework was told last */

static int tp_wait_only_a_vblank_ends(void) {
    return !s_run_all && (int32_t)tp_r32(TP_VBLANKS) < (int32_t)tp_r32(TP_FRAME_TARGET) &&
           tp_r32(TP_WAIT_LOOP) == 0x0C01D68Cu && tp_r32(TP_WAIT_LOOP + 0x14u) == 0x1460FFFAu;      /* the loop as it is on the disc */
}

void tp_pace_activate(void) {
    s_run_all = getenv("TP_WAIT_RUN") != NULL;
    psx_game_wait_set(TP_WAIT_LOOP, tp_wait_only_a_vblank_ends);
}

/* frame_end has just set its next target (the last picture's count + 2): not at the start, in a movie, or where nothing moves */
static int tp_one_after_another(void) {
    const int32_t target = (int32_t)tp_r32(TP_FRAME_TARGET), late = (int32_t)tp_r32(TP_VBLANKS) - target;
    return target && late >= -2 && late <= 8 && tp_r32(TP_MDEC_CALLBACK) != TP_MOVIE_STRIP_DONE;
}

void tp_pace_steady_activate(void) {
    const char *e = getenv("TP_STEADY");
    s_steady = e && atoi(e) >= 100 ? (uint32_t)atoi(e) : TP_STEADY_PERCENT;
    s_speed = 100u;
}

void tp_pace_steady_frame(void) {
    const uint32_t want = tp_one_after_another() ? s_steady : 100u;
    if (want != s_speed) psx_set_cpu_overclock(s_speed = want);
}

/* TP_PACELOG=<file>: at each game tick the count of screens, the tick, the CPU's cycles so far and those of them spent
 * waiting in frame_end, the level and the state: how full each tick is. */
void tp_pace_frame(void) {
    static FILE *f;
    static int tried;
    static uint32_t last = 0xFFFFFFFFu;
    if (!tried) { const char *e = getenv("TP_PACELOG"); tried = 1; if (e && *e) f = fopen(e, "wb"); }
    if (!f) return;
    const uint32_t r[6] = { tp_r32(TP_VBLANKS), tp_r32(TP_GAME_TICK), (uint32_t)psx_get_cycle_count(), (uint32_t)psx_game_wait_cycles(), tp_r32(TP_LEVEL_CUR), tp_r32(TP_GAME_STATE) };
    if (r[1] == last) return;
    last = r[1];
    fwrite(r, 4, 6, f);
    fflush(f);
}
