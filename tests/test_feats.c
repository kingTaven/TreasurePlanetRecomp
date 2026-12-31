/* test_feats.c - achievements (tp_feats.c): the rules over the game's record, when they are looked at, the file, the messages;
 * and the worlds' totals against the game's own table in the EXE. */
#include "tp_test.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_platform.h"
#include "tp_feats.h"
#include "tp_live.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DIR "feats_test/"
#define LEVELS 0x800C4984u
extern const char *fake_active;

static void put(unsigned slot, int what, int v) { fake_ram()[(LEVELS + (slot - 1u) * 8u + (uint32_t)what) & 0x1FFFFFu] = (uint8_t)v; }
static void play(unsigned slot, int looks) {            /* the game runs in this level for so many looks */
    tp_w32(TP_LEVEL_CUR, slot);
    for (int i = 0; i < looks * 32; ++i) { tp_w32(TP_GAME_TICK, tp_r32(TP_GAME_TICK) + (uint32_t)(i & 1)); tp_feats_frame(); }
}
static int said(char *head) { char text[96]; int n = 0; head[0] = 0; while (tp_feats_news(head, 64, text, sizeof text)) ++n; return n; }
static int done(int k) { char t[40]; return tp_feat_state(k, t, sizeof t); }
static const char *file(void) {
    static char s[2048]; s[0] = 0;
    FILE *f = fopen(DIR "achievements.ini", "r");
    if (f) { s[fread(s, 1, sizeof s - 1, f)] = 0; fclose(f); }
    return s;
}

void test_feats(void) {
    char head[64], text[160];
    tt_section("achievements");
    tp_make_dir(DIR); fake_set_exe_dir(DIR); tp_remove(DIR "achievements.ini");
    { FILE *f = fopen(DIR "achievements.ini", "w"); if (f) { fputs("messages = 1\nof-a-newer-version = 2027-03-01\n", f); fclose(f); } }
    fake_reset(); tp_live_activate();
    play(5, 5); CHECK(tp_feats_done() == 0 && !said(head), "an empty record earns %d (%s)", tp_feats_done(), head);

    put(5, 4, 1);                                       /* a token in Montressor 1 */
    play(TP_SLOT_TITLE, 5); play(3, 5); CHECK(tp_feats_done() == 0, "the title or a demo counts");
    tp_w32(TP_LEVEL_CUR, 5u); for (int i = 0; i < 320; ++i) tp_feats_frame();
    CHECK(tp_feats_done() == 0, "the record is read while the game stands still");
    fake_active = "invuln"; tp_live_activate(); play(5, 5); CHECK(tp_feats_helped() && tp_feats_done() == 0, "it counts with a practice option on");
    fake_active = ""; tp_live_activate(); play(5, 5);
    CHECK(tp_feats_done() == 1 && done(0) && said(head) == 1 && !strcmp(head, "Achievement: A Good Start"), "the first token: %d earned, \"%s\"", tp_feats_done(), head);
    CHECK(strstr(file(), "first-token = 2") && strstr(file(), "messages = 1"), "the file: %s", file());
    CHECK(strstr(file(), "of-a-newer-version = 2027-03-01\n"), "one of a newer version's is gone: %s", file());
    tp_feat_state(1, text, sizeof text); CHECK(!strcmp(text, "1 of 16"), "16 tokens: %s", text);
    tp_feat_how(0, text, sizeof text); CHECK(strstr(text, "Earn your first token. Earned on 2"), "how: %s", text);
    put(5, 4, 0); play(5, 5); CHECK(done(0), "a new game takes an achievement away");

    put(15, 1, 2); play(5, 5); CHECK(done(7) && !done(8) && said(head) == 1, "a silver medal"); put(15, 1, 3); play(5, 5); CHECK(done(8) && said(head) == 1 && !strcmp(head, "Achievement: Montressor Gold"), "gold: %s", head);
    CHECK(tp_feats_messages_put(0) && strstr(file(), "messages = 0"), "the switch isn't kept"); put(16, 1, 1); play(1, 5);
    CHECK(done(12) && !said(head), "Scroop: %d, a message although they are off: %s", done(12), head); tp_feats_messages_put(1);

    /* a card with everything on it: all but the credits at once, one message */
    static const struct { int slot, d, t, b; } all[] = { { 5, 150, 3, 3 }, { 6, 150, 2, 3 }, { 7, 200, 5, 6 }, { 8, 100, 0, 0 }, { 9, 0, 0, 0 }, { 10, 255, 5, 6 }, { 9, 45, 0, 0 }, { 11, 200, 1, 1 }, { 12, 100, 4, 5 },
                                                         { 15, 150, 3, 3 }, { 13, 200, 3, 3 }, { 14, 200, 3, 3 }, { 18, 250, 3, 3 } };
    for (size_t i = 0; i < sizeof all / sizeof *all; ++i) { put((unsigned)all[i].slot, 3, all[i].d); put((unsigned)all[i].slot, 4, all[i].t); put((unsigned)all[i].slot, 5, all[i].b); }
    put(12, 5, 4); put(17, 1, 1); for (int s = 13; s <= 18; ++s) if (s < 16 || s == 18) put((unsigned)s, 1, 3);
    play(5, 5); CHECK(!done(17) && !done(6) && !done(19), "one movie clip is missing and it counts"); (void)said(head);
    tp_feat_state(17, text, sizeof text); CHECK(!strcmp(text, "98%"), "Treasure Planet without its last one: %s", text);
    put(12, 5, 5); play(5, 5); CHECK(tp_feats_done() == TP_FEATS - 1 && !done(18) && said(head) == 1 && strstr(head, "3 achievements"), "everything: %d, \"%s\"", tp_feats_done(), head);
    play(TP_SLOT_CREDITS, 5); CHECK(!done(18), "the credits out of Montressor count");
    play(TP_SLOT_LEVEL14, 5); play(TP_SLOT_CREDITS, 5); CHECK(done(18) && tp_feats_done() == TP_FEATS && said(head) == 1, "the last race, then the credits");

    /* the totals, from the game's own table of its levels */
    char path[1024]; FILE *f = NULL; const char *where[] = { "disc/SCUS_946.47", "../../TPData/disc/SCUS_946.47" };
    for (int i = 0; i < 2 && !f; ++i) { snprintf(path, sizeof path, "%s/%s", tt_root, where[i]); f = fopen(path, "rb"); }
    if (!f) tt_skip("SCUS_946.47 (disc/ or ../../TPData/disc/)");
    else {
        int16_t e[10]; int sum[3] = { 0, 0, 0 };
        fseek(f, 0x800 + 0x9E938, SEEK_SET);
        while (fread(e, sizeof e, 1, f) == 1 && e[0] >= 5 && e[0] <= 18) { sum[0] += e[6]; sum[1] += e[7]; sum[2] += e[5]; }
        fclose(f);
        CHECK(sum[0] == 2000 && sum[1] == 32 && sum[2] == 36, "the game's own totals: %d drubloons, %d tokens, %d movie clips", sum[0], sum[1], sum[2]);
    }
    tp_remove(DIR "achievements.ini"); fake_reset();
}
