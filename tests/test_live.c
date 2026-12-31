/* test_live.c - the mods the settings menu switches while the game runs (tp_live.c): they begin as the Mods page has
 * them, do their work once a screen while they are on, and leave nothing behind when they go off. */
#include "tp_test.h"
#include "tp_game.h"
#include "tp_live.h"
#include <string.h>

extern const char *fake_active;
extern int fake_fps, fake_fast, fake_cd;

#define OURS "treasureplanet.debug"
static void w32(uint32_t a, uint32_t v) { memcpy(fake_ram() + (a - 0x80000000u), &v, 4); }
static uint32_t r32(uint32_t a) { uint32_t v; memcpy(&v, fake_ram() + (a - 0x80000000u), 4); return v; }

void test_live(void) {
    const uint32_t option = 0x80050000u, value = option + TP_OPT_VALUE;
    tt_section("mods switched while playing");
    fake_reset();
    w32(TP_OPT_INVULN, option);
    w32(value, 0);
    fake_active = "";
    tp_live_activate();
    tp_live_frame();
    CHECK(r32(value) == 0 && tp_live_get(OURS, "invuln") == 0, "off, as the Mods page has it: nothing is touched");
    CHECK(tp_live_set(OURS, "invuln", 1) == 1 && tp_live_get(OURS, "invuln") == 1, "the menu switches it on");
    tp_live_frame();
    CHECK(r32(value) == 1, "...and the developers' option is on at the next screen");
    w32(value, 0);
    tp_live_frame();
    CHECK(r32(value) == 1, "...and stays on when the game clears it");
    CHECK(tp_live_set(OURS, "invuln", 0) == 1 && r32(value) == 0, "switched off: the option is back at once");
    tp_live_frame();
    CHECK(r32(value) == 0, "...and nothing sets it again");
    fake_active = "invuln";
    tp_live_activate();
    tp_live_frame();
    CHECK(r32(value) == 1, "a session that starts with the mod has it on from the start");
    CHECK(tp_live_set(OURS, "invuln", 1) == 1 && r32(value) == 1, "on again: no change");
    fake_active = "";
    tp_live_activate();
    CHECK(tp_live_get(OURS, "invuln") == 0, "the next session asks the Mods page again");

    fake_fps = fake_fast = fake_cd = -1;
    CHECK(tp_live_set("psx.presentation.fps-counter", "fps-counter", 1) && fake_fps == 1, "the frame counter comes on");
    CHECK(tp_live_set("psx.presentation.fps-counter", "fps-counter", 0) && fake_fps == 0, "...and goes");
    CHECK(tp_live_set("psx.enhancement.fast-loading", "fast-loading", 1) && fake_fast == 1 && fake_cd == -1, "Fast Loading alone");
    CHECK(tp_live_set("psx.enhancement.cd-speed", "cd-speed", 1) && fake_cd == 1, "CD Speed");
    CHECK(tp_live_get(OURS, "level-select") == -1 && tp_live_set(OURS, "level-select", 1) == 0, "Level Select begins with the game only");
    CHECK(tp_live_get("somebody.else", "invuln") == -1, "another package's feature is not ours");
    tp_live_activate();
}
