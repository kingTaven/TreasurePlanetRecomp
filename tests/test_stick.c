/* test_stick.c - a controller's stick as Jim gets it: the framework's psx_stick.c with game.toml's stick_reach, judged
 * by the game's own rules.
 *   - The game (0x80042ABC, jim_input_mode): Jim runs when one axis is 1C or less, or E4 or more; else he walks.
 *     Before that (0x800737DC, pad_record_update) an axis from 54 to AC counts as the middle.
 *   - A push all the way runs in every direction, half a push walks in every direction, and running starts at the
 *     same push whichever way it goes. 2026-12-23: a full push up-right read DA/25 with every controller, and he walked.
 *   - The boards steer by the square of the sideways axis: a corner must be full there too. */
#include "tp_test.h"
#include "tp_guest.h"
#include "psx_stick.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846

/* game.toml, [controller]: stick_reach; 0 when it isn't there */
static int stick_reach(void) {
    char path[1024], line[1024];
    snprintf(path, sizeof path, "%s/game.toml", tt_root);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    int in = 0, n = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '[') in = strncmp(line, "[controller]", 12) == 0;
        else if (in) sscanf(line, "stick_reach = %d", &n);
    }
    fclose(f);
    return n;
}

/* The bytes for a push of `push` (0 to 1) at `deg` degrees: 0 right, 90 up. */
static void bytes(double deg, double push, int dz, int reach, uint8_t *x, uint8_t *y) {
    const double r = deg * PI / 180.0;
    psx_stick_to_dualshock_reach((int16_t)lround(32767.0 * push * cos(r)), (int16_t)lround(-32767.0 * push * sin(r)),
                                 dz, 0, reach, x, y);
}

/* The game's two rules: 0 stands, 1 walks, 2 runs. */
static int jim(uint8_t x, uint8_t y) {
    if (x >= 0x54 && x <= 0xAC) x = 0x80;
    if (y >= 0x54 && y <= 0xAC) y = 0x80;
    if (x == 0x80 && y == 0x80) return 0;
    return (x >= 0x1D && x <= 0xE3 && y >= 0x1D && y <= 0xE3) ? 1 : 2;
}

/* The least push, in percent, that runs at `deg` degrees (101: none does). */
static int runs_from(double deg, int dz, int reach) {
    for (int p = 0; p <= 100; ++p) {
        uint8_t x, y;
        bytes(deg, p / 100.0, dz, reach, &x, &y);
        if (jim(x, y) == 2) return p;
    }
    return 101;
}

void test_stick(void) {
    static const int zones[] = { 0, 3277, 6553, 9830 };      /* the launcher's dead zone: 0, 10, 20 and 30 percent */
    const int reach = stick_reach();
    tt_section("a controller's stick");

    /* the rules above are the game's: the compares in its code */
    if (fake_load_ram("research/disc/player_L05_8011CF50.bin")) {
        CHECK(tp_r32(0x80042AF4u) == 0x2442FFE3u && tp_r32(0x80042AFCu) == 0x2C4200C7u, "jim_input_mode's x compare moved");
        CHECK(tp_r32(0x80042B10u) == 0x2C62001Du && tp_r32(0x80042B1Cu) == 0x2C6200E4u, "jim_input_mode's y compare moved");
        CHECK(tp_r32(0x80073820u) == 0x2462FFACu && tp_r32(0x80073824u) == 0x2C420059u, "pad_record_update's dead zone moved");
    }

    CHECK(reach >= 100, "game.toml: [controller] stick_reach is %d", reach);
    for (int z = 0; z < 4; ++z) {
        const int dz = zones[z];
        int lo = 101, hi = 0;
        for (int deg = 0; deg < 360; ++deg) {
            uint8_t x, y;
            bytes(deg, 1.0, dz, reach, &x, &y);
            CHECK(jim(x, y) == 2, "dead zone %d, %d degrees: a full push reads %02X/%02X and Jim doesn't run", dz, deg, x, y);
            bytes(deg, 0.5, dz, reach, &x, &y);
            CHECK(jim(x, y) == 1, "dead zone %d, %d degrees: half a push reads %02X/%02X and Jim doesn't walk", dz, deg, x, y);
            const int from = runs_from(deg, dz, reach);
            if (from < lo) lo = from;
            if (from > hi) hi = from;
        }
        CHECK(hi - lo <= 2, "dead zone %d: running starts at %d to %d percent, by the direction", dz, lo, hi);
        CHECK(hi <= 80, "dead zone %d: running needs %d percent of a push", dz, hi);
    }

    /* the boards: full steering with the stick held up or down beside it */
    for (int deg = -45; deg <= 45; deg += 5) {
        uint8_t x, y;
        bytes(deg, 1.0, 3277, reach, &x, &y);
        CHECK(x == 0xFF, "%d degrees: the board steers with %02X, not FF", deg, x);
        bytes(180 + deg, 1.0, 3277, reach, &x, &y);
        CHECK(x <= 1, "%d degrees: the board steers with %02X, not 00", 180 + deg, x);
    }

    /* what it was without the setting, so this test can tell */
    uint8_t x, y;
    bytes(45, 1.0, 3277, 0, &x, &y);
    CHECK(jim(x, y) == 1, "up-right without the setting: %02X/%02X was a walk", x, y);
}
