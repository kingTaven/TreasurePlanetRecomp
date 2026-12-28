/* test_pace.c - the game's own pace (tp_pace.c): the loop game.toml names for the framework's idle_skip is the game's
 * frame wait on the disc; Steady Speed opens the gate for a faster processor only while the game draws one picture after
 * another, not at the start, in a movie or where nothing is drawn. */
#include "tp_test.h"
#include "tp_game.h"
#include "tp_pace.h"
#include <stdlib.h>
#include <string.h>

extern int fake_faster;

static void w32(uint32_t a, uint32_t v) { memcpy(fake_ram() + (a - 0x80000000u), &v, 4); }

void test_pace(void) {
    tt_section("the frame wait: named in game.toml");
    fake_reset();
    CHECK(tt_toml_has("idle_skip = true") && tt_toml_has("idle_skip_poll_sites = [\"0x8001BDF0\"]"), "game.toml names the loop at 0x8001BDF0");
    char path[1024];
    uint32_t loop[2] = { 0, 0 };
    snprintf(path, sizeof path, "%s/disc/SCUS_946.47", tt_root);
    FILE *f = fopen(path, "rb");
    if (!f) tt_skip("disc/SCUS_946.47");
    else {
        fseek(f, 0x800 + 0xBDF0, SEEK_SET); if (fread(&loop[0], 4, 1, f) != 1) loop[0] = 0;
        fseek(f, 0x800 + 0xBE04, SEEK_SET); if (fread(&loop[1], 4, 1, f) != 1) loop[1] = 0;
        fclose(f);
        CHECK(loop[0] == 0x0C01D68Cu && loop[1] == 0x1460FFFAu, "it is jal VSync ... bne back to it (%08X %08X)", loop[0], loop[1]);
    }
    tt_section("Steady Speed");
    CHECK(tt_toml_has("guest_cycle_scale_gated = true"), "the processor is faster only when the mod says so");
    fake_faster = -1;
    w32(TP_FRAME_TARGET, 0u); w32(TP_VBLANKS, 3u);
    tp_pace_steady_frame();
    CHECK(fake_faster == 0, "the game starts up, no picture drawn yet: the PS1's own speed");
    w32(TP_FRAME_TARGET, 1002u); w32(TP_VBLANKS, 1000u);
    tp_pace_steady_frame();
    CHECK(fake_faster == 1, "pictures one after another: faster");
    w32(TP_VBLANKS, 1010u);
    tp_pace_steady_frame();
    CHECK(fake_faster == 1, "a picture eight screens late is still play");
    w32(TP_VBLANKS, 1011u);
    tp_pace_steady_frame();
    CHECK(fake_faster == 0, "longer without one: the PS1's own speed");
    w32(TP_VBLANKS, 1001u);
    tp_pace_steady_frame();
    CHECK(fake_faster == 1, "drawing again: faster again");
    w32(TP_MDEC_CALLBACK, TP_MOVIE_STRIP_DONE);
    tp_pace_steady_frame();
    CHECK(fake_faster == 0, "a movie plays: the PS1's own speed, or its strips land in the next picture");
    fake_faster = 7;
    tp_pace_steady_frame();
    CHECK(fake_faster == 0, "said at every screen: a loaded save state brings its own gate");
    w32(TP_MDEC_CALLBACK, 0u);
    tp_pace_steady_frame();
    CHECK(fake_faster == 1, "the movie is over: faster again");
}
