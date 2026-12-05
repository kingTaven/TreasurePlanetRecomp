/* test_hud.c - the widescreen HUD on real snapshots: in normal play the scan finds the
 * level's HUD panels, a 16:9 margin moves their elements, and margin 0 puts every
 * byte back (the mode can switch while the game runs). */
#include "tp_test.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_hud.h"
#include <string.h>

static uint8_t before[0x200000];

static void hud(const char *snap, const char *name) {
    if (!fake_load_ram(snap)) return;
    tp_w32(TP_GAME_STATE, TP_STATE_PLAY);
    memcpy(before, fake_ram(), sizeof before);
    for (int i = 0; i < 12; ++i) tp_hud_frame(85);              /* 5 calm frames, scan, apply */
    uint32_t first[4] = { 0 };
    const unsigned moved = tt_ram_diff(before, first, 4);
    CHECK(moved >= 6u, "%s: the HUD did not move at 16:9 (%u bytes changed)", name, moved);
    for (int i = 0; i < 3; ++i) tp_hud_frame(0);
    const unsigned left = tt_ram_diff(before, first, 4);
    CHECK(left == 0, "%s: %u bytes still differ at 4:3 (first %08X %08X)", name, left, first[0], first[1]);
    fprintf(stderr, "    %s: %u bytes of HUD offsets moved at 16:9, all back at 4:3\n", name, moved);
    tp_w32(TP_LEVEL_CUR, TP_SLOT_TITLE); tp_hud_frame(0);       /* leave the level: the next test scans afresh */
}

void test_hud(void) {
    tt_section("widescreen HUD");
    hud("research/disc/player_L05_8011CF50.bin", "Level 1");
    hud("research/disc/player_L07_8011DAAC.bin", "Level 3");
}
