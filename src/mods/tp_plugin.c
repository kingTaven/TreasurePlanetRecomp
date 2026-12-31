/* tp_plugin.c - where every feature is wired to the framework. Nothing else registers.
 *
 * Standard (always on, not on the Mods page), through the framework's game hooks (local patch): their
 * vblanks run first, in the order registered, the level tracker (tp_watch.c) first of all so a report
 * made as a level is left still has its name. Mods page: each [[plugin]] id of the treasureplanet.debug
 * manifest is registered here (tests/test_plugin.c checks the lists match). Each function-entry hook
 * (TP_HOOK_*) must also be in game.toml's mod_function_entry_funcs. TP_HOOK_FRAME is registered per
 * feature: each piece of work there is a request the first call consumes, so extra calls are harmless. */
#include <stdlib.h>
#include "mod_plugins.h"
#include "cpu_state.h"
#include "pgxp.h"
#include "tp_char.h"
#include "tp_console.h"
#include "tp_crash.h"
#include "tp_customlevels.h"
#include "tp_debug.h"
#include "tp_flycam.h"
#include "tp_gamelog.h"
#include "tp_levelsel.h"
#include "tp_live.h"
#include "tp_autosave.h"
#include "tp_keep.h"
#include "tp_feats.h"
#include "tp_render.h"
#include "tp_report.h"
#include "tp_game.h"
#include "tp_log.h"
#include "tp_research.h"
#include "tp_scene.h"
#include "tp_things.h"
#include "tp_tunes.h"
#include "tp_pace.h"
#include "tp_sixty.h"
#include "tp_spin.h"
#include "tp_tag.h"
#include "tp_title.h"
#include "tp_watch.h"
#include "tp_widescreen.h"

/* Framework (local patch, patches/psxrecomp-local.patch): always-on game hooks. */
int psx_game_register_activation(void (*callback)(void));
int psx_game_register_vblank(void (*callback)(void));
int psx_game_register_function_entry(uint32_t address, void (*callback)(CPUState *cpu, uint32_t address));

/* The wobble fix and Smooth Motion follow the numbers a picture is made of from draw_step to the next frame_logic
 * only: the rest of a frame is the game's logic, which draws nothing and would cost as much again. */
static void tp_draw_begins(CPUState *cpu, uint32_t address) { (void)cpu; (void)address; pgxp_wake(); }
static void tp_draw_ends(CPUState *cpu, uint32_t address) {
    static int never = -1;                                   /* TP_WOBBLE_NOREST: research, follow all of it */
    if (never < 0) never = getenv("TP_WOBBLE_NOREST") != NULL;
    if (!never) pgxp_rest();
    tp_sixty_projected(cpu, address);
}

static void tp_frame_hook(CPUState *cpu, uint32_t address) {
    static int seen = 0;
    (void)address;
    if (!seen) { seen = 1; tp_log(TPL_DEBUG, "frame hook reached"); }
    tp_spin_vram_service();      /* Crash's spin textures, when asked */
    tp_research_hook();          /* F8 VRAM dump, when asked */
    tp_flycam_hook(cpu);         /* FlyCam switch, when asked */
}

/* A registration the framework refuses would silently disable a feature: say so. */
static void tp_reg(int ok, const char *what) { if (!ok) tp_log(TPL_DEBUG, "registration REFUSED by the framework: %s", what); }
#define REG(call) tp_reg((call) != 0, #call)

#define PKG "treasureplanet.debug."
PSX_MOD_CONSTRUCTOR(tp_register_plugins) {
    tp_report_start();                                       /* first: the last run's crash report, this run's log */
    /* standard */
    REG(psx_game_register_vblank(tp_level_track));           /* first: level names (above) */
    REG(psx_game_register_vblank(tp_report_frame));          /* the log's size, the kernel watch */
    REG(psx_game_register_activation(tp_widescreen_activate));
    REG(psx_game_register_vblank(tp_widescreen_frame));
    REG(psx_game_register_vblank(tp_title_frame));
    REG(psx_game_register_vblank(tp_tag_frame));            /* the version tag on loading screens */
    REG(psx_game_register_activation(tp_custom_activate));   /* custom levels: their memory, so that save states fit */
    REG(psx_game_register_vblank(tp_custom_frame));          /* ...the host's record back once left */
    REG(psx_game_register_activation(tp_render_activate));   /* a larger render space: its two buffers */
    REG(psx_game_register_vblank(tp_render_frame));          /* ...kept in place, and each level's peak */
    REG(psx_game_register_activation(tp_scene_activate));    /* custom levels with a scenery file: its packets */
    REG(psx_game_register_activation(tp_things_activate));   /* ...and Crash's crates, doors and robots in it */
    REG(psx_game_register_vblank(tp_tunes_frame));           /* ...and his music */
    REG(psx_game_register_function_entry(TP_HOOK_WORLD, tp_scene_draw));             /* ...drawn */
    REG(psx_game_register_function_entry(TP_HOOK_SWEEP_CELL, tp_scene_solid));       /* ...and solid */
    REG(psx_game_register_function_entry(TP_HOOK_RAY_CELL,   tp_scene_solid));
    REG(psx_game_register_function_entry(TP_HOOK_PROBE_CELL, tp_scene_solid));
    REG(psx_game_register_function_entry(TP_HOOK_TOUCH_CELL, tp_scene_solid));
    /* The game's own messages for every run's log, and its crashes for the reports: always on. A mod's hook runs only
     * while its feature is on, and these hung on the console. */
    REG(psx_game_register_function_entry(TP_HOOK_PUTS,        tp_gamelog_puts));
    REG(psx_game_register_function_entry(TP_HOOK_PRINTF,      tp_gamelog_printf));
    REG(psx_game_register_function_entry(TP_HOOK_DEBUG_PRINT, tp_gamelog_debug));
    REG(psx_game_register_function_entry(TP_HOOK_ERROR,       tp_gamelog_error));
    REG(psx_game_register_function_entry(TP_HOOK_EXCEPTION,   tp_crash_report));
    REG(psx_game_register_function_entry(TP_HOOK_RENDER_OVERFLOW, tp_crash_overflow));
    REG(psx_game_register_function_entry(TP_HOOK_DRAW,  tp_draw_begins));    /* the wobble fix: awake */
    REG(psx_game_register_function_entry(TP_HOOK_LOGIC, tp_draw_ends));      /* ...and at rest */
    REG(psx_game_register_function_entry(TP_HOOK_LOGIC, tp_things_step));    /* a custom level's crates, doors and robots, before Jim moves */
    REG(psx_game_register_vblank(tp_sixty_ramlog));          /* research: compares runs (TP_RAMLOG) */
    REG(psx_game_register_activation(tp_live_activate));    /* the mods that can be switched while playing */
    REG(psx_game_register_vblank(tp_live_frame));
    REG(psx_game_register_vblank(tp_autosave_frame));        /* the start of every level, kept by itself */
    REG(psx_game_register_vblank(tp_feats_frame));           /* achievements */
    REG(psx_game_register_vblank(tp_keep_frame));            /* copies of the memory cards; F9: a picture of the game */
    REG(psx_game_register_vblank(tp_pace_frame));            /* research: how full each tick is (TP_PACELOG) */
    /* Mods page: Debug & Practice */
    REG(psx_mod_register_activation_plugin(PKG "smooth-motion", tp_sixty_activate));
    REG(psx_mod_register_activation_plugin(PKG "match-screen", tp_sixty_every));
    REG(psx_mod_register_vblank_plugin(PKG "steady-speed",  tp_pace_steady_frame));
    REG(psx_mod_register_activation_plugin(PKG "all-levels", tp_live_started));
    REG(psx_mod_register_activation_plugin(PKG "invuln", tp_live_started));
    REG(psx_mod_register_activation_plugin(PKG "ammo", tp_live_started));
    REG(psx_mod_register_activation_plugin(PKG "no-race-clock", tp_live_started));
    REG(psx_mod_register_activation_plugin(PKG "debug-info", tp_live_started));
    REG(psx_mod_register_activation_plugin(PKG "start-level", tp_title_warp_activate));
    REG(psx_mod_register_vblank_plugin(PKG "flycam",         tp_flycam_frame));
    REG(psx_mod_register_function_entry_plugin(PKG "flycam", TP_HOOK_FRAME, tp_frame_hook));
    REG(psx_mod_register_activation_plugin(PKG "console", tp_console_activate));
    REG(psx_mod_register_activation_plugin(PKG "level-select", tp_levelsel_activate));
    REG(psx_mod_register_vblank_plugin(PKG "level-select",     tp_levelsel_frame));
    REG(psx_mod_register_function_entry_plugin(PKG "level-select", TP_HOOK_MENU, tp_levelsel_menu_hook));
    /* Mods page: Characters */
    REG(psx_mod_register_activation_plugin(PKG "characters", tp_char_activate));
    REG(psx_mod_register_vblank_plugin(PKG "characters",     tp_char_frame));
    REG(psx_mod_register_savestate_plugin(PKG "characters",  tp_char_state_loaded));
    REG(psx_mod_register_function_entry_plugin(PKG "characters", TP_HOOK_FRAME, tp_frame_hook));
    /* Mods page: Research Tools */
    REG(psx_mod_register_activation_plugin(PKG "research", tp_research_activate));
    REG(psx_mod_register_vblank_plugin(PKG "research",     tp_research_frame));
    REG(psx_mod_register_function_entry_plugin(PKG "research", TP_HOOK_FRAME, tp_frame_hook));
}
