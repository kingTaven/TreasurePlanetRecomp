/* tp_plugin.c - where every feature is wired to the framework. Nothing else registers.
 *
 * Standard (always on, not on the Mods page), through the framework's game hooks (local patch): their
 * vblanks run first, in the order registered, the level tracker (tp_watch.c) first of all so a report
 * made as a level is left still has its name. Mods page: each [[plugin]] id of the treasureplanet.debug
 * manifest is registered here (tests/test_plugin.c checks the lists match). Each function-entry hook
 * (TP_HOOK_*) must also be in game.toml's mod_function_entry_funcs. TP_HOOK_FRAME is registered per
 * feature: each piece of work there is a request the first call consumes, so extra calls are harmless. */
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
    REG(psx_game_register_vblank(tp_custom_frame));          /* custom levels: host record back once left */
    REG(psx_game_register_activation(tp_render_activate));   /* a larger render space: its two buffers */
    REG(psx_game_register_vblank(tp_render_frame));          /* ...kept in place, and each level's peak */
    REG(psx_game_register_vblank(tp_sixty_ramlog));          /* research: compares runs (TP_RAMLOG) */
    REG(psx_game_register_activation(tp_pace_activate));     /* the game's frame wait costs nothing */
    REG(psx_game_register_vblank(tp_pace_frame));            /* research: how full each tick is (TP_PACELOG) */
    /* Mods page: Debug & Practice */
    REG(psx_mod_register_activation_plugin(PKG "smooth-motion", tp_sixty_activate));
    REG(psx_mod_register_function_entry_plugin(PKG "smooth-motion", TP_HOOK_FRAME, tp_sixty_projected));
    REG(psx_mod_register_activation_plugin(PKG "steady-speed", tp_pace_steady_activate));
    REG(psx_mod_register_vblank_plugin(PKG "steady-speed",  tp_pace_steady_frame));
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
