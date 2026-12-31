/* tp_debug.c - the developers' debug options and the Debug Info overlay.
 * Each option feature forces one of the developers' own options on every frame (tp_game.h).
 * The overlay is the framework's host OSD over the finished frame: always on top, independent of
 * widescreen, resolution and the game's draw order. Status only: nothing else depends on it. */
#include "tp_debug.h"
#include "tp_char.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_mem.h"
#include "tp_platform.h"
#include "tp_render.h"
#include "tp_ride.h"
#include "tp_spin.h"
#include "tp_screen.h"
#include "tp_watch.h"
#include "tp_widescreen.h"
#include <stdio.h>
#include <string.h>

static void tp_force_option(uint32_t handle) {
    const uint32_t h = tp_r32(handle);
    if (tp_is_ram(h) && tp_r32(h + TP_OPT_VALUE) != 1u) tp_w32(h + TP_OPT_VALUE, 1u);
}
void tp_debug_option_off(uint32_t handle) {
    const uint32_t h = tp_r32(handle);
    if (tp_is_ram(h)) tp_w32(h + TP_OPT_VALUE, 0u);
}
void tp_debug_all_levels(void)    { tp_force_option(TP_OPT_ALL_LEVELS); }
void tp_debug_invuln(void)        { tp_force_option(TP_OPT_INVULN); }
void tp_debug_ammo(void)          { tp_force_option(TP_OPT_AMMO); }
void tp_debug_no_race_clock(void) { tp_force_option(TP_OPT_NO_RACE_CLOCK); }

/* FPS and frame time: host time between our vblank calls (one per present), averaged
 * over half-second windows; "worst" is the longest single frame in the last window.
 * Game rate: how fast the game's own tick counter advanced over the same window. */
void tp_debug_overlay(void) {
    static uint64_t last = 0, win_start = 0;
    static uint32_t frames = 0, tick_start = 0;
    static double win_max = 0.0, fps = 0.0, avg_ms = 0.0, worst_ms = 0.0, tick_rate = 0.0;
    const uint64_t now = tp_time_now();
    const double freq = tp_time_freq();
    const uint32_t tick = tp_r32(TP_GAME_TICK);
    if (last) { const double dt = (double)(now - last) * 1000.0 / freq; if (dt > win_max) win_max = dt; }
    else { win_start = now; tick_start = tick; }
    last = now;
    ++frames;
    const double win = (double)(now - win_start) / freq;
    if (win >= 0.5) {
        fps = frames / win; avg_ms = win * 1000.0 / frames; worst_ms = win_max;
        tick_rate = (double)(uint32_t)(tick - tick_start) / win;
        frames = 0; win_max = 0.0; win_start = now; tick_start = tick;
    }

    char lvl[16], menu[16], who[48], mem[96], rnd[64], rq[96], buf[672];
    const uint32_t slot = tp_r32(TP_LEVEL_CUR), page = tp_r32(TP_MENU_PAGE);
    if (page) snprintf(menu, sizeof menu, "%08X", page); else snprintf(menu, sizeof menu, "closed");
    const tp_char_state *c = tp_char();
    snprintf(who, sizeof who, "%s", tp_ride_on() ? "Crash (riding)" : c->on ? (tp_spin_active() ? "Crash (spinning)" : "Crash") : "Jim");
    tp_mem_summary(mem, sizeof mem);
    tp_render_summary(rnd, sizeof rnd);
    tp_render_queues(rq, sizeof rq);
    /* twelve lines: the framework's status block shows no more */
    snprintf(buf, sizeof buf,
             "FPS %5.1f  %5.2f ms\n"
             "Worst %5.2f ms  Game %4.1f fps\n"
             "%s (slot %d)\n"
             "State %d  Region %d\n"
             "Pos %d %d %d\n"
             "Cam %d %d %d\n"
             "Face %d %d %d\n"
             "Flycam %s  Menu %s\n"
             "Widescreen %s (%d px)  Player %s\n"
             "%s\n"
             "%s\n"
             "%s",
             fps, avg_ms, worst_ms, tick_rate,
             tp_level_label(slot, lvl, sizeof lvl), (int)(int32_t)slot,
             (int)(int32_t)tp_r32(TP_GAME_STATE), (int)(int32_t)tp_r32(TP_REGION),
             tp_s16(TP_PLAYER_POS), tp_s16(TP_PLAYER_POS + 2u), tp_s16(TP_PLAYER_POS + 4u),
             tp_s16(TP_CAMERA_POS), tp_s16(TP_CAMERA_POS + 2u), tp_s16(TP_CAMERA_POS + 4u),
             tp_s16(TP_PLAYER_FACE), tp_s16(TP_PLAYER_FACE + 2u), tp_s16(TP_PLAYER_FACE + 4u),
             (tp_r32(TP_GAME_STATE) == TP_STATE_FLYCAM || tp_r32(TP_FLY_ACTIVE)) ? "On" : "Off",
             menu, tp_widescreen_get() ? "On" : "Off", (int)psx_mod_widescreen_x_margin(),
             who, rnd, rq, mem);
    tp_screen_show(TP_SCREEN_INFO, buf);                  /* under the console, if it is open */
}
