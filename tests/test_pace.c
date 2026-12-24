/* test_pace.c - the game's frame wait (tp_pace.c): the framework may count its rounds only while the count of screens is
 * under the game's target and the loop is the one on the disc; Steady Speed asks for 150%
 * while the game draws one picture after another, and for 100% at the start, in a movie and where nothing is drawn. */
#include "tp_test.h"
#include "tp_game.h"
#include "tp_pace.h"
#include <stdlib.h>
#include <string.h>

extern uint32_t fake_wait_pc, fake_overclock;
extern int (*fake_wait_test)(void);

static void w32(uint32_t a, uint32_t v) { memcpy(fake_ram() + (a - 0x80000000u), &v, 4); }

void test_pace(void) {
    tt_section("the frame wait: counted, not run");
    fake_reset();
    fake_wait_pc = 0; fake_wait_test = NULL;
    tp_pace_activate();
    CHECK(fake_wait_pc == 0x8001BDF0u && fake_wait_test, "the loop at 0x8001BDF0 is named");
    if (!fake_wait_test) return;
    w32(0x8001BDF0u, 0x0C01D68Cu); w32(0x8001BE04u, 0x1460FFFAu);     /* jal VSync; bne back to it */
    w32(TP_VBLANKS, 1000u); w32(TP_FRAME_TARGET, 1001u);
    CHECK(fake_wait_test() == 1, "one screen to go: only an interrupt can end the wait");
    w32(TP_VBLANKS, 1001u);
    CHECK(fake_wait_test() == 0, "the target is reached: the last round is the game's");
    w32(TP_VBLANKS, 1000u); w32(0x8001BE04u, 0);
    CHECK(fake_wait_test() == 0, "other code in the loop: left alone");
    tt_section("Steady Speed");
    fake_overclock = 7u;
    w32(TP_FRAME_TARGET, 0u); w32(TP_VBLANKS, 3u);
    tp_pace_steady_activate(); tp_pace_steady_frame();
    CHECK(fake_overclock == 7u, "the game starts up, no picture drawn yet: nothing asked for");
    w32(TP_FRAME_TARGET, 1002u); w32(TP_VBLANKS, 1000u);
    tp_pace_steady_frame();
    CHECK(fake_overclock == 150u, "pictures one after another: half as fast again");
    w32(TP_VBLANKS, 1010u);
    tp_pace_steady_frame();
    CHECK(fake_overclock == 150u, "a picture eight screens late is still play");
    w32(TP_VBLANKS, 1011u);
    tp_pace_steady_frame();
    CHECK(fake_overclock == 100u, "longer without one: the PS1's own speed");
    w32(TP_VBLANKS, 1001u);
    tp_pace_steady_frame();
    CHECK(fake_overclock == 150u, "drawing again: faster again");
    w32(TP_MDEC_CALLBACK, TP_MOVIE_STRIP_DONE);
    tp_pace_steady_frame();
    CHECK(fake_overclock == 100u, "a movie plays: the PS1's own speed, or its strips land in the next picture");
    fake_overclock = 7u;
    tp_pace_steady_frame();
    CHECK(fake_overclock == 7u, "set once, not at every screen");
    w32(TP_MDEC_CALLBACK, 0u);
    tp_pace_steady_frame();
    CHECK(fake_overclock == 150u, "the movie is over: faster again");
}
