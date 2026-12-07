/* tp_plugin.c - where every feature is wired to the framework. Nothing else registers.
 *
 * STANDARD behaviour (always on, not on the Mods page): the widescreen setting, the
 * title-screen Quit to Desktop, custom levels, the larger render space (tp_render.c) and the crash
 * reports (tp_report.c). Through the framework's game hooks (local patch).
 * The framework runs the standard vblanks first, in the order registered here, then the Mods
 * page's; the level tracker (tp_watch.c) comes first of all, so every report made as a level
 * is left still has its name (custom levels give their host slot back in tp_custom_frame).
 *
 * MODS PAGE: package "treasureplanet.debug" (mods/preloaded/packages/treasureplanet.debug/
 * 1.0.0/manifest.toml). Each [[plugin]] id there is registered here; tests/test_plugin.c
 * checks the two lists match.
 *
 * THE GAME'S MESSAGES: the console hooks the routines the game prints through
 * (TP_HOOK_PUTS, _PRINTF, _DEBUG_PRINT, _ERROR; also in game.toml), see tp_gamelog.c.
 *
 * THE MENU ENGINE: Level Select hooks the pause menu's engine (TP_HOOK_MENU; also in
 * game.toml), see tp_levelsel.c.
 *
 * THE FRAME HOOK: TP_HOOK_FRAME (game.toml mod_function_entry_funcs) runs inside the
 * game's own frame. It is registered for every feature that needs it; each piece of work
 * there is a request that the first call consumes, so it is harmless if the framework
 * calls it once per registered feature. */
#include "mod_plugins.h"
#include "cpu_state.h"
#include "tp_char.h"
#include "tp_console.h"
#include "tp_crash.h"
#include "tp_customlevels.h"
#include "tp_debug.h"
#include "tp_flycam.h"
#include "tp_gamelog.h"
#include "tp_levelsel.h"
#include "tp_render.h"
#include "tp_report.h"
#include "tp_game.h"
#include "tp_log.h"
#include "tp_research.h"
#include "tp_spin.h"
#include "tp_title.h"
#include "tp_watch.h"
#include "tp_widescreen.h"

/* Framework (local patch, patches/psxrecomp-local.patch): always-on game hooks. */
int psx_game_register_activation(void (*callback)(void));
int psx_game_register_vblank(void (*callback)(void));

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
    REG(psx_game_register_vblank(tp_custom_frame));          /* custom levels: host record back once left */
    REG(psx_game_register_activation(tp_render_activate));   /* a larger render space: its two buffers */
    REG(psx_game_register_vblank(tp_render_frame));          /* ...kept in place, and each level's peak */
    /* Mods page: Debug & Practice */
    REG(psx_mod_register_vblank_plugin(PKG "all-levels",    tp_debug_all_levels));
    REG(psx_mod_register_vblank_plugin(PKG "invuln",        tp_debug_invuln));
    REG(psx_mod_register_vblank_plugin(PKG "ammo",          tp_debug_ammo));
    REG(psx_mod_register_vblank_plugin(PKG "no-race-clock", tp_debug_no_race_clock));
    REG(psx_mod_register_vblank_plugin(PKG "debug-info",    tp_debug_overlay));
    REG(psx_mod_register_activation_plugin(PKG "start-level", tp_title_warp_activate));
    REG(psx_mod_register_vblank_plugin(PKG "flycam",         tp_flycam_frame));
    REG(psx_mod_register_function_entry_plugin(PKG "flycam", TP_HOOK_FRAME, tp_frame_hook));
    REG(psx_mod_register_activation_plugin(PKG "console", tp_console_activate));
    REG(psx_mod_register_vblank_plugin(PKG "console",     tp_console_frame));
    REG(psx_mod_register_function_entry_plugin(PKG "console", TP_HOOK_PUTS,        tp_gamelog_puts));
    REG(psx_mod_register_function_entry_plugin(PKG "console", TP_HOOK_PRINTF,      tp_gamelog_printf));
    REG(psx_mod_register_function_entry_plugin(PKG "console", TP_HOOK_DEBUG_PRINT, tp_gamelog_debug));
    REG(psx_mod_register_function_entry_plugin(PKG "console", TP_HOOK_ERROR,       tp_gamelog_error));
    REG(psx_mod_register_function_entry_plugin(PKG "console", TP_HOOK_EXCEPTION,   tp_crash_report));
    REG(psx_mod_register_function_entry_plugin(PKG "console", TP_HOOK_RENDER_OVERFLOW, tp_crash_overflow));
    REG(psx_mod_register_activation_plugin(PKG "level-select", tp_levelsel_activate));
    REG(psx_mod_register_vblank_plugin(PKG "level-select",     tp_levelsel_frame));
    REG(psx_mod_register_function_entry_plugin(PKG "level-select", TP_HOOK_MENU, tp_levelsel_menu_hook));
    /* Mods page: Characters */
    REG(psx_mod_register_activation_plugin(PKG "characters", tp_char_activate));
    REG(psx_mod_register_vblank_plugin(PKG "characters",     tp_char_frame));
    REG(psx_mod_register_function_entry_plugin(PKG "characters", TP_HOOK_FRAME, tp_frame_hook));
    /* Mods page: Research Tools */
    REG(psx_mod_register_activation_plugin(PKG "research", tp_research_activate));
    REG(psx_mod_register_vblank_plugin(PKG "research",     tp_research_frame));
    REG(psx_mod_register_function_entry_plugin(PKG "research", TP_HOOK_FRAME, tp_frame_hook));
}
