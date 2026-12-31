/* test_hud.c - the widescreen HUD and the other widened values on real snapshots: 16:9 moves the level's HUD
 * panels, 4:3 puts every byte back (the shape can change while the game runs), and a save state made in either
 * shape comes out right in both: in a game just started, from another level and in the same one. On the level map
 * the strips beside the picture are black and everything stands as at 4:3. */
#include "tp_test.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_platform.h"
#include "tp_widescreen.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RAM 0x200000u
#define DIR "hud_test/"                                         /* the settings file goes here, not into the build */
#define OVL (TP_OVL_LO & (RAM - 1u))
#define OVL_SIZE (TP_OVL_HI - TP_OVL_LO)

enum { SHAPES = 4 };
static const char *const shape_names[SHAPES] = { "4:3", "16:9", "16:10", "21:9" };
static const int margins[SHAPES] = { 0, 85, 51, 199 };
typedef struct { const char *name; uint8_t as[SHAPES][RAM]; } level;   /* its memory at each shape */
static level normal, race, boss, paused;

static void frames(int n) { while (n-- > 0) tp_widescreen_frame(); }
static void load(const uint8_t *state) { memcpy(fake_ram(), state, RAM); }
static int16_t half(const uint8_t *p) { int16_t v; memcpy(&v, p, 2); return v; }

/* The snapshots were taken before our HUD moved: their own offsets are the game's. */
static int make(level *l, const char *snap, const char *name, unsigned panels) {
    static uint8_t own[OVL_SIZE];
    l->name = name;
    if (!fake_load_ram(snap)) return 0;
    memcpy(own, fake_ram() + OVL, sizeof own);
    tp_w32(TP_GAME_STATE, TP_STATE_PLAY);
    for (int on = SHAPES - 1; on >= 0; --on) { tp_wide_shape_put(on); frames(12); memcpy(l->as[on], fake_ram(), RAM); }
    unsigned moved = 0;
    for (uint32_t i = 0; i < OVL_SIZE; i += 2) moved += half(l->as[0] + OVL + i) != half(l->as[1] + OVL + i);
    CHECK(moved == panels, "%s: %u HUD panels moved at 16:9, not %u", name, moved, panels);
    for (int on = 2; on < SHAPES; ++on) {                       /* at the other shapes the same ones, by their margin instead of 85 */
        unsigned same = 0;
        for (uint32_t i = 0; i < OVL_SIZE; i += 2) {
            const int a = half(l->as[0] + OVL + i), b = half(l->as[1] + OVL + i) - a, c = half(l->as[on] + OVL + i) - a, m = margins[on];
            same += b && abs(c * 85 - b * m) <= 85 + (m > 85 ? m : 0);   /* half a margin is rounded */
            CHECK(b || !c, "%s: %08X moved at %s only", name, (unsigned)(TP_OVL_LO + i), shape_names[on]);
        }
        CHECK(same == panels, "%s: %u HUD panels moved at %s, not %u", name, same, shape_names[on], panels);
    }
    CHECK(memcmp(l->as[0] + OVL, own, sizeof own) == 0, "%s: the HUD at 4:3 is not the game's own", name);
    fprintf(stderr, "    %s: %u HUD panels moved at 16:9, all back at 4:3\n", name, moved);
    return 1;
}

static void check_load(const level *l, const uint8_t *state, int on, const char *what) {
    load(state); frames(12);
    uint32_t first[1] = { 0 };
    const unsigned off = tt_ram_diff(l->as[on], first, 1);
    CHECK(off == 0, "%s: %s, in %s: %u bytes wrong (first %08X)", l->name, what, shape_names[on], off, first[0]);
    CHECK(tp_wide_shape_get() == on, "%s: %s: the player's setting changed to %d", l->name, what, tp_wide_shape_get());
}

static void loads(const level *l, const level *other) {
    static uint8_t twice[RAM];                                  /* saved by 0.1.5 after it had moved the HUD a second time */
    memcpy(twice, l->as[1], RAM);
    for (uint32_t i = OVL; i < OVL + OVL_SIZE; i += 2) {
        const int16_t v = (int16_t)(2 * half(l->as[1] + i) - half(l->as[0] + i));
        memcpy(twice + i, &v, 2);
    }
    for (int on = 0; on < SHAPES; ++on) {
        tp_wide_shape_put(on);
        for (int made = 0; made < SHAPES; ++made) {
            char what[80], shape[24];
            snprintf(shape, sizeof shape, "a %s state", shape_names[made]);
            fake_reset(); frames(12);
            snprintf(what, sizeof what, "%s in a game just started", shape); check_load(l, l->as[made], on, what);
            load(other->as[on]); frames(12);
            snprintf(what, sizeof what, "%s from another level", shape);     check_load(l, l->as[made], on, what);
            snprintf(what, sizeof what, "%s from the same level", shape);    check_load(l, l->as[made], on, what);
        }
        fake_reset(); frames(12);
        check_load(l, twice, on, "an old state with the HUD moved twice");
    }
}

/* A frame of the game: its tick runs, or the loading screen's count does; are the sides black after it? */
static int black(uint32_t slot, int plays, int loads_screen) {
    const unsigned was = fake_black_sides();
    tp_w32(TP_LEVEL_CUR, slot);
    tp_w32(TP_GAME_TICK, tp_r32(TP_GAME_TICK) + (plays ? 1u : 0u));
    tp_w32(TP_LOADSCREEN_FRAMES, tp_r32(TP_LOADSCREEN_FRAMES) + (loads_screen ? 1u : 0u));
    tp_widescreen_frame();
    return fake_black_sides() != was;
}
static void on_the_map(void) {
    fake_reset(); tp_w16(TP_CLIP2D + 4u, 512); tp_w16(TP_CLIP2D + 6u, 240);
    tp_wide_shape_put(1);
    CHECK(!black(TP_SLOT_LEVEL1, 1, 0) && !black(TP_SLOT_LEVEL1, 1, 0), "a level has black sides at 16:9");
    CHECK(tp_s16(TP_CLIP2D) == -85, "a level's 2D clip is not wide at 16:9");
    CHECK(!black(TP_SLOT_HUB, 0, 0) && !black(TP_SLOT_HUB, 0, 0), "the level's last picture lost its sides before the loading screen");
    CHECK(black(TP_SLOT_HUB, 0, 1) && black(TP_SLOT_HUB, 0, 0) && black(TP_SLOT_HUB, 1, 0), "the map's sides are not black");
    CHECK(tp_s16(TP_CLIP2D) == 0 && tp_s16(TP_CLIP2D + 4u) == 512, "the map's 2D clip is not the game's own");
    CHECK(black(TP_SLOT_LEVEL1 + 1u, 0, 0), "the map's last picture shows its sides");
    CHECK(!black(TP_SLOT_LEVEL1 + 1u, 0, 1) && !black(TP_SLOT_LEVEL1 + 1u, 1, 0), "a level after the map has black sides");
    CHECK(tp_s16(TP_CLIP2D) == -85, "the 2D clip is not wide again after the map");
    CHECK((black(TP_SLOT_HUB, 1, 0), black(TP_SLOT_HUB, 1, 0)), "the map from a save state: its sides are not black");
    tp_widescreen_set(0);
    CHECK(!black(TP_SLOT_HUB, 1, 0), "at 4:3 there are no sides");
    tp_widescreen_set(1);
    CHECK(black(TP_SLOT_HUB, 1, 0), "back at 16:9 on the map: its sides are not black");
    CHECK((black(TP_SLOT_LEVEL14, 1, 0), !black(TP_SLOT_LEVEL14, 1, 0)), "a level from a save state, loaded on the map: black sides");
}

void test_hud(void) {
    tt_section("widescreen HUD, live and from save states");
    tp_make_dir(DIR); fake_set_exe_dir(DIR);
    fake_reset(); frames(1);
    const int a = make(&normal, "research/disc/player_L05_8011CF50.bin", "Level 1", 9);
    const int b = make(&race, "research/disc/race/race_L14.bin", "a race", 12);
    const int c = make(&boss, "research/disc/player_L16_80124FD8.bin", "a boss", 11);
    if (a && b) { loads(&normal, &race); loads(&race, &normal); }
    if (a && b) {                                               /* saved in a race's pause menu, its HUD behind it */
        paused = race; paused.name = "a paused race";
        for (int on = 0; on < SHAPES; ++on) { load(paused.as[on]); tp_w32(TP_GAME_STATE, TP_STATE_PROMPT); memcpy(paused.as[on], fake_ram(), RAM); }
        loads(&paused, &normal);
    }
    if (b && c) loads(&boss, &race);

    /* straight from a race to a boss: the level's number changes first, and the race's panels (from 0x800EDEB8)
     * stay in memory above the boss level, which ends below 0x800E8000 */
    if (b && c) {
        static uint8_t want[RAM];
        const uint32_t above = 0xE8000u, rest = OVL + OVL_SIZE - above;
        tp_wide_shape_put(1); load(race.as[1]); tp_w32(TP_LEVEL_CUR, 16u); frames(12);
        load(boss.as[1]); memcpy(fake_ram() + above, race.as[1] + above, rest); memcpy(want, fake_ram(), RAM);
        memcpy(fake_ram() + OVL, boss.as[0] + OVL, above - OVL);          /* the boss's HUD as the game sets it up */
        frames(12);
        uint32_t first[1] = { 0 };
        const unsigned off = tt_ram_diff(want, first, 1);
        CHECK(off == 0, "a boss straight after a race: %u bytes wrong (first %08X)", off, first[0]);
    }

    /* the menu text's clip: while the game has its x moved (a sliding menu), it is left to finish */
    if (b) {
        load(race.as[1]); tp_wide_shape_put(1); frames(1);
        tp_w16(TP_INGAME_CLIP, (uint16_t)(30 - 85 + 7)); tp_w16(TP_INGAME_CLIP + 4u, 452 + 170);
        tp_widescreen_set(0); frames(2);
        CHECK(tp_s16(TP_INGAME_CLIP) == 30 - 85 + 7 && tp_s16(TP_INGAME_CLIP + 4u) == 452 + 170, "the clip was changed under the game");
        tp_w16(TP_INGAME_CLIP, (uint16_t)(30 - 85)); frames(1);
        CHECK(tp_s16(TP_INGAME_CLIP) == 30 && tp_s16(TP_INGAME_CLIP + 4u) == 452, "the clip did not follow once the game was done");
    }
    on_the_map();
    fake_reset(); tp_widescreen_set(0); frames(1);

    /* the hint about the settings menu: once a start, counted in the settings file; over for good once the menu was opened */
    extern char fake_osd[]; extern int fake_osd_count;
    char ini[256] = "";
    fake_osd_count = 0; tp_menu_hint(); tp_menu_hint();
    CHECK(fake_osd_count == 1 && strstr(fake_osd, "F10"), "the menu's hint came %d times (%s)", fake_osd_count, fake_osd);
    FILE *f = fopen(DIR "tp_settings.ini", "r");
    if (f) { ini[fread(ini, 1, sizeof ini - 1, f)] = 0; fclose(f); }
    CHECK(strstr(ini, "menu_hints = 1") && strstr(ini, "widescreen = 0"), "the hint is not counted: %s", ini);
    extern int fake_exact_speed;
    tp_wide_shape_put(2); tp_widescreen_set(0); CHECK(tp_wide_shape_get() == 0, "16:10 does not go off");
    tp_widescreen_set(1); CHECK(tp_wide_shape_get() == 2, "on again is not 16:10 any more");
    tp_wide_shape_put(3); ini[0] = 0; f = fopen(DIR "tp_settings.ini", "r");
    if (f) { ini[fread(ini, 1, sizeof ini - 1, f)] = 0; fclose(f); }
    CHECK(tp_wide_shape_get() == 3 && strstr(ini, "widescreen_shape = 21:9"), "21:9 is not in the settings file: %s", ini);
    tp_wide_shape_put(1); tp_widescreen_set(0);
    tp_exact_speed_put(1); ini[0] = 0; f = fopen(DIR "tp_settings.ini", "r");
    if (f) { ini[fread(ini, 1, sizeof ini - 1, f)] = 0; fclose(f); }
    CHECK(fake_exact_speed == 1 && tp_exact_speed_get() == 1 && strstr(ini, "exact_speed = 1"), "Exact speed: framework %d, file %s", fake_exact_speed, ini);
    tp_exact_speed_put(0); CHECK(fake_exact_speed == 0 && !tp_exact_speed_get(), "Exact speed does not go off again");
    tp_menu_hint_over(); ini[0] = 0; f = fopen(DIR "tp_settings.ini", "r");
    if (f) { ini[fread(ini, 1, sizeof ini - 1, f)] = 0; fclose(f); }
    CHECK(strstr(ini, "menu_hints = 3"), "the hint is not over once the menu was opened: %s", ini);
    tp_remove(DIR "tp_settings.ini");
    char exe[1100];
    snprintf(exe, sizeof exe, "%s/build-release/", tt_root);
    fake_set_exe_dir(exe);
}
