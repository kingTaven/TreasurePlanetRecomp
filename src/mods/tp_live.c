/* tp_live.c -- the mods that can be switched while the game runs: the settings menu (tp_menu.cpp) turns them on and off
 * here. The Mods page's switch decides how a session starts; what a mod does each screen is done from this one place,
 * and only while it is on. The others need memory or files of their own from the start and begin with the game. */
#include "tp_live.h"
#include "tp_console.h"
#include "tp_debug.h"
#include "tp_game.h"
#include "tp_log.h"
#include "tp_screen.h"
#include "tp_sixty.h"
#include <string.h>

int  psx_mod_feature_active(const char *package_id, const char *feature_id);
void psx_mod_set_fps_counter(int enabled);
void psx_builtin_fast_loading(int on);
void psx_builtin_cd_speed(int on);

static void fps_on(void)     { psx_mod_set_fps_counter(1); }
static void fps_off(void)    { psx_mod_set_fps_counter(0); }
static void fast_on(void)    { psx_builtin_fast_loading(1); }
static void fast_off(void)   { psx_builtin_fast_loading(0); }
static void cd_on(void)      { psx_builtin_cd_speed(1); }
static void cd_off(void)     { psx_builtin_cd_speed(0); }
static void levels_off(void) { tp_debug_option_off(TP_OPT_ALL_LEVELS); }
static void invuln_off(void) { tp_debug_option_off(TP_OPT_INVULN); }
static void ammo_off(void)   { tp_debug_option_off(TP_OPT_AMMO); }
static void clock_off(void)  { tp_debug_option_off(TP_OPT_NO_RACE_CLOCK); }
static void info_off(void)   { tp_screen_hide(TP_SCREEN_INFO); }

#define OURS "treasureplanet.debug"
static struct { const char *package, *feature; void (*frame)(void), (*begin)(void), (*end)(void); int on; } mods[] = {
    { OURS, "smooth-motion", NULL, tp_sixty_activate, tp_sixty_off, -1 },
    { OURS, "match-screen", NULL, tp_sixty_every, tp_sixty_every_off, -1 },
    { OURS, "all-levels", tp_debug_all_levels, NULL, levels_off, -1 },
    { OURS, "invuln", tp_debug_invuln, NULL, invuln_off, -1 },
    { OURS, "ammo", tp_debug_ammo, NULL, ammo_off, -1 },
    { OURS, "no-race-clock", tp_debug_no_race_clock, NULL, clock_off, -1 },
    { OURS, "debug-info", tp_debug_overlay, NULL, info_off, -1 },
    { OURS, "console", tp_console_frame, NULL, tp_console_off, -1 },
    { "psx.presentation.fps-counter", "fps-counter", NULL, fps_on, fps_off, -1 },
    { "psx.enhancement.fast-loading", "fast-loading", NULL, fast_on, fast_off, -1 },
    { "psx.enhancement.cd-speed", "cd-speed", NULL, cd_on, cd_off, -1 },
};
#define N (sizeof mods / sizeof *mods)

/* -1 until it is asked for: then as the session started with it. */
static int live_on(size_t i) {
    if (mods[i].on < 0) mods[i].on = psx_mod_feature_active(mods[i].package, mods[i].feature) ? 1 : 0;
    return mods[i].on;
}

void tp_live_activate(void) { for (size_t i = 0; i < N; ++i) mods[i].on = -1; }
void tp_live_started(void) {}
void tp_live_frame(void) { for (size_t i = 0; i < N; ++i) if (live_on(i) && mods[i].frame) mods[i].frame(); }

static size_t live_find(const char *package, const char *feature) {
    size_t i = 0;
    while (i < N && (strcmp(mods[i].package, package) || strcmp(mods[i].feature, feature))) ++i;
    return i;
}
int tp_live_get(const char *package, const char *feature) {
    const size_t i = live_find(package, feature);
    return i < N ? live_on(i) : -1;
}
int tp_live_set(const char *package, const char *feature, int on) {
    const size_t i = live_find(package, feature);
    if (i >= N) return 0;
    on = on != 0;
    if (live_on(i) == on) return 1;
    mods[i].on = on;
    if (on ? mods[i].begin != NULL : mods[i].end != NULL) (on ? mods[i].begin : mods[i].end)();
    tp_log(TPL_DEBUG, "%s: switched %s while playing", feature, on ? "on" : "off");
    return 1;
}
