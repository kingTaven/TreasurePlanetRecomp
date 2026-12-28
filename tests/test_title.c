/* test_title.c - the title menu extras (tp_title.c): Quit to Desktop and the moved Start submenu, on the
 * real FRONTEND.BIN (the disc's files extracted to ../../TPData/disc from the repo; skipped without it) with
 * the Start items written the way the game builds them (FRONTEND 0x800D98D8 and 0x800D9A3C).
 * Two traps: the Load Game screen writes FRONTEND's last variables, so no item may sit on them, and
 * Return calls its record's +0x04, so nothing of ours may go into it. */
#include "tp_test.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_title.h"
#include <stdlib.h>
#include <string.h>

#define FE_BIN   "../../TPData/disc/D1/FRONTEND.BIN"
#define FE_LOAD  0x800D8DA4u
#define FE_SIZE  0xB16Cu
#define FE_VARS  0x800E3EF8u        /* FRONTEND's last variables, up to TP_FE_BIN_END */
#define OLD_NEW_ARRAYS 0x24453F74u  /* an older package's word at 0x800D9624 */

static const uint32_t anim_words[7][3] = {      /* address, stock, now (tp_title.c, the debug package) */
    {0x800D9624u, 0x24453DC8u, 0x24453F90u}, {0x800D962Cu, 0x24643C84u, 0x24644000u},
    {0x800D96A4u, 0x28C2001Au, 0x28C20038u}, {0x800DB7A4u, 0x24423C84u, 0x24424000u},
    {0x800DBAA8u, 0x25083C84u, 0x25084000u}, {0x800DBAB4u, 0x24423DC8u, 0x24423F90u},
    {0x800DD9BCu, 0x24423DC8u, 0x24423F90u},
};
static const uint32_t old_words[7] = { 0x24453F74u, 0x24643FE2u, 0x28C20037u, 0x24423FE2u, 0x25083FE2u,
                                       0x24423F74u, 0x24423F74u };

static int frontend(void) {                     /* RAM as the title has it: FRONTEND.BIN loaded, menus built */
    fake_reset();
    tp_title_frame();                           /* FRONTEND not loaded: the extras forget the last title */
    char path[1100];
    snprintf(path, sizeof path, "%s/%s", tt_root, FE_BIN);
    FILE *f = fopen(path, "rb");
    if (!f) { tt_skip(FE_BIN); return 0; }
    const size_t n = fread(fake_ram() + (FE_LOAD & 0x1FFFFFu), 1, FE_SIZE + 1u, f);
    fclose(f);
    if (n != FE_SIZE) { tt_skip(FE_BIN " (not 45,420 bytes)"); return 0; }
    tp_w32(TP_LEVEL_CUR, TP_SLOT_TITLE);
    tp_w16(TP_PAD_RAW, 0xFFFFu);                /* no buttons held */
    return 1;
}

static void game_builds_menus(void) {           /* what 0x800D98D8 and 0x800D9A3C write (not +0x04, +0x18) */
    tp_w32(TP_FE_MENU_MAIN + 0x0Cu, 0x00000300u);
    tp_w32(TP_FE_MENU_START + 0x0Cu, 0x00040604u);
    const uint32_t i4 = TP_FE_ITEM(4), i5 = TP_FE_ITEM(5), i6 = TP_FE_ITEM(6);
    tp_w16(i4, 4u); tp_w16(i4 + 2u, 0x8000u); tp_w32(i4 + 0x08u, TP_FE_NEWGAME_HND);
    tp_w32(i4 + 0x0Cu, 0x800F4835u); tp_w32(i4 + 0x10u, 0x800F4844u); tp_w32(i4 + 0x14u, 0u);
    tp_w16(i5, 5u); tp_w16(i5 + 2u, 4u); tp_w32(i5 + 0x04u, 0x800E165Cu); tp_w32(i5 + 0x08u, 0u);
    tp_w32(i5 + 0x0Cu, 0x800F4589u); tp_w32(i5 + 0x10u, 0x800F47EEu); tp_w32(i5 + 0x14u, 0u); tp_w32(i5 + 0x18u, 0x800E3EB0u);
    tp_w16(i6, 6u); tp_w16(i6 + 2u, 2u); tp_w32(i6 + 0x08u, 0u);
    tp_w32(i6 + 0x0Cu, 0x800F45D2u); tp_w32(i6 + 0x10u, 0x800F47E9u); tp_w32(i6 + 0x14u, 0u);
}

static uint32_t first_of(uint32_t menu) { return tp_r8(menu + 0x0Cu); }
static uint32_t last_of(uint32_t menu) { return tp_r8(menu + 0x0Du); }
static int same_record(uint32_t a, const uint8_t *was) { return memcmp(fake_ram() + (a & 0x1FFFFFu), was, TP_FE_ITEM_SIZE) == 0; }
static void text_at(uint32_t a, char *out, size_t cap) {
    size_t i = 0;
    for (; i + 1 < cap && tp_r8(a + i); ++i) out[i] = (char)tp_r8(a + i);
    out[i] = '\0';
}

static int allowed(uint32_t a) {                /* where installing may write */
    if (a >= TP_FE_ITEM(52) && a < TP_FE_ITEM(55)) return 1;                         /* Start items 52-54 */
    if (a >= TP_FE_FREE_ARRAYS && a < TP_FE_FREE_LABEL) return 1;                   /* anim arrays (zeroed) */
    if (a >= TP_FE_QUIT_LABEL && a < TP_FE_FREE_END) return 1;                      /* Quit text */
    if (a >= TP_FE_ITEM(4) && a < TP_FE_ITEM(5)) return 1;                          /* item 4 becomes Quit */
    if (a >= TP_FE_MENU_MAIN + 0x0Cu && a < TP_FE_MENU_MAIN + 0x10u) return 1;     /* menu ranges */
    if (a >= TP_FE_MENU_START + 0x0Cu && a < TP_FE_MENU_START + 0x10u) return 1;
    for (int i = 0; i < 7; ++i) if (a >= anim_words[i][0] && a < anim_words[i][0] + 4u) return 1;
    if (a >= 0x800E0F40u && a < 0x800E0F9Cu) return 1;                              /* Silver's pose code */
    return 0;
}

void test_title(void) {
    uint8_t *before = malloc(0x200000u);
    uint8_t rec6[TP_FE_ITEM_SIZE];
    uint32_t diffs[4096];
    char s[64];
    if (!before) return;

    tt_section("title menu: installed past FRONTEND's own memory, nothing else touched");
    if (!frontend()) goto done;
    game_builds_menus();
    for (uint32_t a = FE_VARS; a < TP_FE_BIN_END; a += 4u) tp_w32(a, 0xA5A50000u | (a & 0xFFFFu));   /* its variables */
    memcpy(before, fake_ram(), 0x200000u);
    memcpy(rec6, fake_ram() + (TP_FE_ITEM(6) & 0x1FFFFFu), sizeof rec6);
    tp_title_frame();
    CHECK(first_of(TP_FE_MENU_START) == 52u && last_of(TP_FE_MENU_START) == 54u && tp_r8(TP_FE_MENU_START + 0x0Eu) == 52u,
          "Start submenu 52..54, got %u..%u", first_of(TP_FE_MENU_START), last_of(TP_FE_MENU_START));
    CHECK(tp_r16(TP_FE_ITEM(52)) == 4u && tp_r32(TP_FE_ITEM(52) + 0x08u) == TP_FE_NEWGAME_HND, "52 is Start New Game");
    CHECK(tp_r16(TP_FE_ITEM(53)) == 5u && tp_r32(TP_FE_ITEM(53) + 0x04u) == 0x800E165Cu, "53 is Load Game");
    CHECK(tp_r16(TP_FE_ITEM(54)) == 6u && tp_r32(TP_FE_ITEM(54) + 0x04u) == 0u, "54 is Return, nothing to call");
    unsigned bad = 0;
    for (uint32_t a = FE_VARS; a < TP_FE_BIN_END; a += 4u) bad += tp_r32(a) != (0xA5A50000u | (a & 0xFFFFu));
    CHECK(bad == 0, "FRONTEND's own variables 0x800E3EF8-0x800E3F0F untouched (%u words changed)", bad);
    CHECK(same_record(TP_FE_ITEM(6), rec6), "the game's Return record (item 6) untouched");
    CHECK(last_of(TP_FE_MENU_MAIN) == 4u && tp_r16(TP_FE_ITEM(4)) == 0x7Fu && tp_r32(TP_FE_ITEM(4) + 0x0Cu) == TP_FE_QUIT_LABEL,
          "main menu 0..4, item 4 is Quit with its text in our memory");
    text_at(TP_FE_QUIT_LABEL, s, sizeof s);
    CHECK(strcmp(s, "Quit to Desktop") == 0, "Quit text: \"%s\"", s);
    const uint32_t line2 = tp_r32(TP_FE_ITEM(4) + 0x10u);
    CHECK(line2 == TP_FE_EMPTY_LABEL && tp_r8(line2) == 0u, "its second line is an empty text (%08X), so it stands in the middle", line2);
    for (int i = 0; i < 7; ++i)
        CHECK(tp_r32(anim_words[i][0]) == anim_words[i][2], "anim code at %08X: %08X", anim_words[i][0], tp_r32(anim_words[i][0]));
    const unsigned nd = tt_ram_diff(before, diffs, 4096u);
    bad = 0;
    for (unsigned i = 0; i < nd && i < 4096u; ++i) if (!allowed(diffs[i])) { if (!bad) fprintf(stderr, "    first stray byte %08X\n", diffs[i]); ++bad; }
    CHECK(nd > 0 && nd < 4096u && bad == 0, "%u bytes changed, %u outside the expected places", nd, bad);

    tt_section("title menu: the Load Game screen's counter and icon angle leave Start New Game alone");
    memcpy(rec6, fake_ram() + (TP_FE_ITEM(52) & 0x1FFFFFu), sizeof rec6);
    tp_w32(0x800E3F04u, 1u);                    /* the card slot, frame counter and icon angle it keeps */
    tp_w32(0x800E3F08u, 224u);
    tp_w32(0x800E3F0Cu, tp_r32(0x800E3F0Cu) + 0x6F00u);
    tp_title_frame();
    CHECK(same_record(TP_FE_ITEM(52), rec6) && tp_r32(TP_FE_ITEM(52) + 0x08u) == TP_FE_NEWGAME_HND,
          "Start New Game still runs %08X", tp_r32(TP_FE_ITEM(52) + 0x08u));

    tt_section("title menu: rebuilt in place (an attract demo cancelled in its fade), Return stays clean");
    game_builds_menus();                        /* 0x800E0CD8 again, FRONTEND not reloaded */
    tp_title_frame();
    CHECK(first_of(TP_FE_MENU_START) == 52u && last_of(TP_FE_MENU_START) == 54u, "installed again");
    CHECK(tp_r16(TP_FE_ITEM(54)) == 6u && tp_r32(TP_FE_ITEM(54) + 0x04u) == 0u,
          "Return's +0x04 is %08X (0.1.1: 206F7420, \" to \", called on Return)", tp_r32(TP_FE_ITEM(54) + 0x04u));
    CHECK(tp_r16(TP_FE_ITEM(4)) == 0x7Fu && last_of(TP_FE_MENU_MAIN) == 4u, "Quit to Desktop again");

    tt_section("title menu: an older debug package's file patches (the 0.1.1 places) are moved");
    if (!frontend()) goto done;
    for (int i = 0; i < 7; ++i) tp_w32(anim_words[i][0], old_words[i]);
    game_builds_menus();
    tp_title_frame();
    bad = 0;
    for (int i = 0; i < 7; ++i) bad += tp_r32(anim_words[i][0]) != anim_words[i][2];
    CHECK(bad == 0 && first_of(TP_FE_MENU_START) == 52u, "%u anim words not moved, Start from %u", bad, first_of(TP_FE_MENU_START));

    tt_section("title menu: code that isn't the expected FRONTEND, nothing touched");
    if (!frontend()) goto done;
    tp_w32(anim_words[0][0], 0x24450000u);      /* another program's word */
    game_builds_menus();
    memcpy(before, fake_ram(), 0x200000u);
    tp_title_frame();
    CHECK(tt_ram_diff(before, diffs, 16u) == 0, "no byte written");

    tt_section("title menu: Start items that aren't the game's are not copied");
    if (!frontend()) goto done;
    game_builds_menus();
    tp_w16(TP_FE_ITEM(6), 0x7551u);             /* "Qu": an older package's Quit text over Return */
    memcpy(before, fake_ram(), 0x200000u);
    tp_title_frame();
    CHECK(first_of(TP_FE_MENU_START) == 4u && tp_r32(TP_FE_ITEM(52)) == 0u, "Start submenu left at 4..6");

    tt_section("title menu: Warp to ... (Start Level feature) fits before the anim arrays");
    if (!frontend()) goto done;
    game_builds_menus();
    tp_title_warp_activate();
    tp_title_frame();
    CHECK(first_of(TP_FE_MENU_START) == 52u && last_of(TP_FE_MENU_START) == 55u, "Start submenu 52..55, got %u..%u",
          first_of(TP_FE_MENU_START), last_of(TP_FE_MENU_START));
    text_at(tp_r32(TP_FE_ITEM(53) + 0x0Cu), s, sizeof s);
    CHECK(tp_r32(TP_FE_ITEM(53) + 0x0Cu) == TP_FE_FREE_LABEL && strcmp(s, "Warp to Level 1") == 0, "53: \"%s\"", s);
    CHECK(tp_r16(TP_FE_ITEM(55)) == 6u && TP_FE_ITEM(56) <= TP_FE_FREE_ARRAYS, "55 is Return, before the arrays");
done:
    free(before);
}
