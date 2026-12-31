/* test_customlevels.c - custom levels from package records (tp_customlevels.c): only valid
 * records are listed; picking one writes the host slot's level-table record as the donor's
 * with the level's own WAD, INF, name (the WAD's: the game opens <name>.PAK in it) and
 * placement file, every cached disc position and the donor's intro movie cleared; the host's
 * own record comes back, word for word, once the level has been left - or at once when a
 * stock level is picked instead, or after a save state made in the level was loaded in a
 * game just started, whose memory it fits. */
#include "tp_test.h"
#include "tp_customlevels.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_watch.h"
#include <string.h>

static void w32(uint32_t a, uint32_t v) { memcpy(fake_ram() + (a - 0x80000000u), &v, 4); }
static int str_at(uint32_t ptr, const char *want) {
    char s[64];
    return tp_guest_string(ptr, s, sizeof s) > 0 && strcmp(s, want) == 0;
}

void test_customlevels(void) {
    tt_section("custom levels from package records");
    fake_reset();
    static const char *const levels[4][7] = {
        { "testlevel", "\\D1\\TESTLVL.WAD;1", "\\D1\\TESTLVL.INF;1", "6", NULL, "treasureplanet.levels" },
        { "bad donor", "\\D1\\BAD.WAD;1", "\\D1\\BAD.INF;1", "40", NULL, "other.pkg" },
        { "no inf", "\\D1\\NOINF.WAD;1", NULL, "6", NULL, "other.pkg" },
        { "bad scenery", "\\D1\\SCENE.WAD;1", "\\D1\\SCENE.INF;1", "6", NULL, "other.pkg", "SCENE.GEO" },
    };
    fake_set_level_records(levels, 4);
    uint32_t host_words[TP_LR_SIZE / 4u], donor_words[TP_LR_SIZE / 4u];
    for (uint32_t k = 0; k < TP_LR_SIZE / 4u; ++k) {                    /* slot 4 and slot 6, distinct */
        host_words[k] = 0x44440000u + k; donor_words[k] = 0x66660000u + k;
        w32(TP_LR(4) + 4u * k, host_words[k]); w32(TP_LR(6) + 4u * k, donor_words[k]);
    }
    fake_set_level_records(NULL, 0);
    uint32_t used = fake_pool_used();
    tp_custom_activate();
    CHECK(fake_pool_used() == used, "without a custom level no memory is set aside");
    fake_set_level_records(levels, 4);
    tp_custom_activate();
    used = fake_pool_used();
    CHECK(tp_custom_count() == 1, "only the valid record is listed (%d)", tp_custom_count());
    CHECK(strcmp(tp_custom_label(0), "testlevel") == 0, "its name");
    CHECK(!tp_custom_has_scenery(), "none with a scenery file");
    CHECK(tp_custom_prepare(0) == 4u, "it loads through slot 4");
    const uint32_t rec = TP_LR(4);
    CHECK(str_at(tp_r32(rec + TP_LR_NAME), "TESTLVL"), "record name: the WAD's (the game opens TESTLVL.PAK in it)");
    CHECK(str_at(tp_r32(rec + TP_LR_LPF), "TESTLVL.LPF"), "its own placement file");
    CHECK(str_at(tp_r32(rec + TP_LR_WAD), "\\D1\\TESTLVL.WAD;1"), "its own WAD");
    CHECK(str_at(tp_r32(rec + TP_LR_INF), "\\D1\\TESTLVL.INF;1"), "its own INF");
    CHECK(tp_r32(rec + TP_LR_BIN) == donor_words[TP_LR_BIN / 4u], "the donor's BIN");
    int cleared = 1, donor_rest = 1;
    for (uint32_t f = TP_LR_WAD; f <= TP_LR_BIN; f += 0x0Cu)
        cleared = cleared && tp_r32(rec + f + 4u) == 0u && tp_r32(rec + f + 8u) == 0u;
    for (uint32_t k = TP_LR_ENTRY / 4u; k < TP_LR_SIZE / 4u; ++k)
        if (4u * k != TP_LR_LPF && 4u * k != TP_LR_MOVIE) donor_rest = donor_rest && tp_r32(rec + 4u * k) == donor_words[k];
    CHECK(cleared, "WAD, INF and BIN disc positions cleared, so they are looked up again");
    CHECK(donor_rest, "entry point, loading screen and the rest: the donor's");
    CHECK(tp_r32(rec + TP_LR_MOVIE) == 0u, "no intro movie: the donor's is its own");
    CHECK(tp_custom_active(4) && strcmp(tp_custom_active(4), "testlevel") == 0 && !tp_custom_active(5), "slot 4 is the custom level");
    w32(TP_LEVEL_CUR, 0u); tp_level_track();                 /* the framework's order: the tracker first */
    w32(TP_LEVEL_CUR, 4u); tp_level_track(); tp_custom_frame();
    CHECK(tp_custom_active(4) != NULL, "kept while the level runs (Restart reloads it)");
    w32(TP_LEVEL_CUR, 1u); tp_level_track(); tp_custom_frame();
    int restored = 1;
    for (uint32_t k = 0; k < TP_LR_SIZE / 4u; ++k) restored = restored && tp_r32(rec + 4u * k) == host_words[k];
    CHECK(restored && !tp_custom_active(4), "left: slot 4's own record back, word for word");
    char lbl[48];
    tp_level_label(4u, lbl, sizeof lbl);
    CHECK(strcmp(lbl, "testlevel") == 0, "reports on the level just left still name it (\"%s\", not the stock slot's)", lbl);
    tp_level_label(1u, lbl, sizeof lbl);
    CHECK(strcmp(lbl, "Hub") == 0, "the current level: \"%s\"", lbl);
    w32(TP_LEVEL_CUR, 4u); tp_level_track();
    tp_level_label(4u, lbl, sizeof lbl);
    CHECK(strcmp(lbl, "Demo 3") == 0, "slot 4 again, its own level: \"%s\"", lbl);
    CHECK(tp_custom_prepare(0) == 4u, "picked again");
    tp_custom_release();
    restored = 1;
    for (uint32_t k = 0; k < TP_LR_SIZE / 4u; ++k) restored = restored && tp_r32(rec + 4u * k) == host_words[k];
    CHECK(restored, "a stock pick before playing it puts slot 4 back at once");

    static uint8_t state[0x200000];                          /* a save state: the game's memory and ours */
    uint32_t ours[49];
    CHECK(tp_custom_prepare(0) == 4u && fake_pool_used() == used, "no pick takes more memory: a state made in the level fits a game just started");
    const uint32_t block = tp_r32(rec + TP_LR_NAME);
    w32(TP_LEVEL_CUR, 4u); tp_custom_frame();
    memcpy(state, fake_ram(), sizeof state);
    for (uint32_t k = 0; k < 49u; ++k) ours[k] = tp_r32(block + 4u * k);
    w32(TP_LEVEL_CUR, 1u); tp_custom_frame();                /* left, and the game started anew: nothing picked, nothing of ours in memory */
    for (uint32_t k = 0; k < 49u; ++k) tp_w32(block + 4u * k, 0u);
    tp_custom_frame();
    CHECK(!tp_custom_active(4), "a game just started: slot 4 is its own");
    memcpy(fake_ram(), state, sizeof state);
    for (uint32_t k = 0; k < 49u; ++k) tp_w32(block + 4u * k, ours[k]);
    tp_custom_frame();
    CHECK(tp_custom_active(4) && str_at(tp_r32(rec + TP_LR_WAD), "\\D1\\TESTLVL.WAD;1"), "the state made in the level loaded: slot 4 is the level");
    w32(TP_LEVEL_CUR, 1u); tp_custom_frame();
    restored = 1;
    for (uint32_t k = 0; k < TP_LR_SIZE / 4u; ++k) restored = restored && tp_r32(rec + 4u * k) == host_words[k];
    CHECK(restored && !tp_custom_active(4), "left after that: slot 4's own record back, word for word");
    CHECK(tp_custom_prepare(0) == 4u && str_at(tp_r32(rec + TP_LR_WAD), "\\D1\\TESTLVL.WAD;1"), "and it can be picked again");
    tp_custom_release();

    enum { ENTRIES = 0x800C4984 };                           /* the save record's levels, eight bytes each, from slot 1 on */
    for (uint32_t s = 1u; s <= 18u; ++s) { w32(ENTRIES + 8u * (s - 1u), 0x3C000001u); w32(ENTRIES + 8u * (s - 1u) + 4u, s); }
    CHECK(tp_custom_prepare(0) == 4u, "picked once more");
    w32(TP_LEVEL_CUR, 4u); tp_custom_frame();
    CHECK(tp_r32(ENTRIES + 24u) == 0x3C000001u && tp_r32(ENTRIES + 28u) == 4u, "in the level its finds stay in the save record");
    w32(TP_LEVEL_CUR, 0u); tp_custom_frame();
    CHECK(tp_r32(ENTRIES + 24u) == 0x3C000001u, "at the title the record is left alone");
    w32(TP_LEVEL_CUR, 1u); tp_custom_frame();
    int gone = 1, own = 1;
    for (uint32_t s = 1u; s <= 18u; ++s) {
        const uint32_t a = tp_r32(ENTRIES + 8u * (s - 1u)), b = tp_r32(ENTRIES + 8u * (s - 1u) + 4u);
        if (s >= 2u && s <= 4u) gone = gone && !a && !b;
        else own = own && a == 0x3C000001u && b == s;
    }
    CHECK(gone, "in the hub the spare slots' entries are empty: a custom level's finds don't count for the percentage");
    CHECK(own, "the hub's and all 14 levels' entries are as they were");
    CHECK(fake_stray_writes() == 0u, "no writes outside RAM and our memory");
}
