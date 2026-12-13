/* test_research.c - the Research Tools' hit detector (tphit, tp_research.c): it learns an
 * object's moving fields, then logs a field that changes (a hit). It compares only on game
 * frames (the tick steps on), so a load or a pause logs nothing, and it starts over when the
 * level slot changes: no flood of "gone" and "new" objects, no junk from zeroed fields. */
#include "tp_test.h"
#include "tp_game.h"
#include "tp_log.h"
#include "tp_research.h"
#include "tp_platform.h"
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#define RMDIR(p) _rmdir(p)
#else
#include <unistd.h>
#define RMDIR(p) rmdir(p)
#endif

static void w32(uint32_t a, uint32_t v) { memcpy(fake_ram() + (a - 0x80000000u), &v, 4); }
static void w16(uint32_t a, uint16_t v) { memcpy(fake_ram() + (a - 0x80000000u), &v, 2); }
static uint32_t tick;
static void game_frame(void) { w32(TP_GAME_TICK, ++tick); tp_research_frame(); }
static int logged_since(unsigned long mark, const char *what) {
    const unsigned long n = tp_log_changes() - mark;
    for (unsigned i = 0; i < n && i < 16u && tp_log_recent(i); ++i) if (strstr(tp_log_recent(i), what)) return 1;
    return 0;
}

void test_research(void) {
    tt_section("research: the hit detector learns, logs hits, on game frames only, afresh each level");
    fake_reset();
    const uint32_t obj = 0x80150000u;
    w32(TP_LEVEL_CUR, TP_SLOT_LEVEL1);
    w32(TP_ENTITY_HEAD, obj); w32(obj + TP_ENT_NEXT, 0u); w32(obj + TP_ENT_BRAIN, 0x800EB1ACu);
    w16(TP_PAD_RAW, 0xFFFFu);                                  /* active low: nothing held */
    tick = 100u; w32(TP_GAME_TICK, tick);
    unsigned long mark = tp_log_changes();
    tp_research_frame();                                       /* the level, seen */
    for (int i = 0; i < 130; ++i) game_frame();                /* learning: 120 game frames */
    CHECK(logged_since(mark, "watching 1 objects"), "the object is watched: \"%s\"", tp_log_recent(0));
    mark = tp_log_changes();
    w16(obj + 0x40u, 7u); tp_research_frame();                 /* a field changes while the tick holds */
    CHECK(!logged_since(mark, "tphit"), "no game frame, nothing compared: \"%s\"", tp_log_recent(0));
    game_frame();
    CHECK(logged_since(mark, "+40: 0 -> 7"), "the hit, once the game runs: \"%s\"", tp_log_recent(0));

    mark = tp_log_changes();                                   /* leaving: fields zeroed, the tick held */
    memset(fake_ram() + (obj - 0x80000000u), 0, 0x110u);
    tp_research_frame();
    w32(TP_LEVEL_CUR, TP_SLOT_HUB); tp_research_frame();       /* the slot changes */
    tick = 0u;                                                 /* the new level's tick starts again */
    for (int i = 0; i < 5; ++i) game_frame();
    CHECK(!logged_since(mark, " gone") && !logged_since(mark, " new (brain") && !logged_since(mark, "tphit: tick 555"),
          "no flood and no junk across the level change: \"%s\"", tp_log_recent(0));
    CHECK(logged_since(mark, "watching 1 objects"), "learning afresh in the new level: \"%s\"", tp_log_recent(0));
    CHECK(fake_stray_writes() == 0u, "no writes outside RAM and our memory");

    tt_section("research: F5 makes research/disc when it isn't there (a release has none)");
    FILE *had = tp_fopen("research/disc/ram_00.bin", "rb");     /* the tests run in build-tests: never a real one */
    if (had) {
        fclose(had);
        CHECK(1, "skipped: a research/disc/ram_00.bin is already here (left alone)");
    } else {
        fake_key(TP_KEY_F5, 1); tp_research_frame(); fake_key(TP_KEY_F5, 0); tp_research_frame();
        FILE *f = tp_fopen("research/disc/ram_00.bin", "rb");
        long n = -1;
        if (f) { fseek(f, 0, SEEK_END); n = ftell(f); fclose(f); }
        CHECK(n == 0x200000L, "the RAM snapshot is written into the new folder (%ld bytes)", n);
        tp_remove("research/disc/ram_00.bin");
        RMDIR("research/disc");                                    /* only removes them empty */
        RMDIR("research");
    }
}
