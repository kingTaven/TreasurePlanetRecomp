/* test_levelsel.c - Level Select in the pause menu, against the pause menu as the game's
 * builder (0x8006B530) lays it out: the entry goes into item 8; each of our pages shows
 * its items in 9..19 and the game's items come back, byte for byte, when the menu returns
 * to its own pages (or Start closes it); picking a level leaves the level the way the
 * pause menu's exit item does, with exit type 4 to the level's slot. */
#include "tp_test.h"
#include "cpu_state.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_levelsel.h"
#include "tp_mem.h"
#include <string.h>

static void w32(uint32_t a, uint32_t v) { memcpy(fake_ram() + (a - 0x80000000u), &v, 4); }
static void w16(uint32_t a, uint16_t v) { memcpy(fake_ram() + (a - 0x80000000u), &v, 2); }
static uint32_t r32(uint32_t a) { return tp_r32(a); }
static int label_is(uint32_t item, const char *want) {
    char s[48];
    return tp_guest_string(tp_r32(item + TP_MI_LABEL), s, sizeof s) > 0 && strcmp(s, want) == 0;
}

/* The pause menu as built: pages 0-4, items 0-19 (item 8 never written). Labels are
 * strings at 0x80180000+; every item gets distinct bytes so a restore can be checked. */
static void build_pause_menu(void) {
    static const char *labels[20] = { "Continue", "FlyCam", "Map", "Inventory", "Options", "Save", "Restart", "Quit",
                                      NULL, "Sound", "Music", "Effects", "Speech", "Done", "Vibration", "Audio",
                                      "Screen Setup", "Subtitles", "Confirm", "Quit?" };
    static const uint16_t flags[20] = { 2, 8, 0x8000, 0x8000, 4, 0x8000, 0x8000, 0x8000, 0, 2, 1, 1, 1, 2, 8, 4, 0x8000, 8, 0x8000, 0x8000 };
    uint32_t s = 0x80180000u;
    for (unsigned i = 0; i < 20; ++i) {
        if (i == TP_PM_FREE_ITEM) continue;
        const uint32_t it = TP_PM_ITEM(i);
        w32(it, ((uint32_t)flags[i] << 16) | i);
        w32(it + 4u, 0x11110000u + i); w32(it + 0x10u, 0x22220000u + i); w32(it + 0x14u, 0x33330000u + i);
        memcpy(fake_ram() + (s - 0x80000000u), labels[i], strlen(labels[i]) + 1u);
        w32(it + TP_MI_LABEL, s); s += 32u;
    }
    w32(TP_PM_ITEM(TP_PM_EXIT_ITEM) + TP_MI_HANDLER, TP_PM_EXIT_HND);
    w32(TP_PM_ITEM(4) + TP_MI_PAGE, TP_PM_PAGE_OPTIONS);
    const uint8_t ranges[5][2] = { {0, 7}, {9, 12}, {13, 17}, {19, 19}, {18, 18} };
    for (unsigned p = 0; p < 5; ++p) {
        const uint32_t pg = TP_PM_PAGE0 + p * TP_PM_PAGE_SIZE;
        w16(pg, (uint16_t)p);
        w32(pg + TP_PG_TITLE, 0x80180000u + p * 32u);
        fake_ram()[pg + TP_PG_FIRST - 0x80000000u] = ranges[p][0];
        fake_ram()[pg + TP_PG_LAST - 0x80000000u] = ranges[p][1];
        fake_ram()[pg + TP_PG_SEL - 0x80000000u] = ranges[p][0];
        w32(pg + 0x18u, TP_HOOK_MENU);
        w32(pg + TP_PG_POOL, TP_PM_POOL);
    }
    w32(TP_MENU_PAGE, TP_PM_PAGE0);
    w16(TP_PAD_RAW, 0xFFFFu);                                    /* no buttons */
    w32(TP_PREPAUSE_STATE, TP_STATE_PLAY);
}

/* rows of `page` that would play a sample: the engine goes by an item's number, not by the page (0x8006BD40) */
static int rows_that_play(uint32_t page) {
    int n = 0;
    for (unsigned i = tp_r8(page + TP_PG_FIRST); i <= tp_r8(page + TP_PG_LAST); ++i) {
        const uint32_t id = r32(TP_PM_ITEM(i)) & 0xFFFFu;
        n += id >= 10u && id <= 12u;
    }
    return n;
}

static CPUState cpu;
static void engine_frame(void) { tp_levelsel_menu_hook(&cpu, TP_HOOK_MENU); tp_levelsel_frame(); }
static void open_page(uint32_t page) { w32(TP_MENU_PAGE, page); engine_frame(); }

/* a save state holds the RAM and the plugins' guest memory */
static uint8_t state_ram[0x200000], state_mem[0x2000];
static void save_state(void) {
    memcpy(state_ram, fake_ram(), sizeof state_ram);
    for (uint32_t k = 0; k < sizeof state_mem; ++k) state_mem[k] = tp_r8(tp_mem_menu.base + k);
}
static void load_state(void) {
    memcpy(fake_ram(), state_ram, sizeof state_ram);
    for (uint32_t k = 0; k < sizeof state_mem; ++k) tp_w8(tp_mem_menu.base + k, state_mem[k]);
}

void test_levelsel(void) {
    tt_section("level select in the pause menu");
    fake_reset();
    build_pause_menu();
    static uint8_t built[0x200000];
    memcpy(built, fake_ram(), sizeof built);
    tp_levelsel_activate();
    CHECK(tp_mem_menu.base && !tp_mem_menu.failed, "menu arena: base %08X, %u failed", tp_mem_menu.base, tp_mem_menu.failed);

    /* the entry */
    engine_frame();
    const uint32_t e = TP_PM_ITEM(TP_PM_FREE_ITEM);
    CHECK((r32(e) >> 16) == TP_MI_SUBMENU && (r32(e) & 0xFFFFu) == TP_PM_FREE_ITEM && label_is(e, "Level Select"),
          "item 8: %08X", r32(e));
    CHECK(tp_r8(TP_PM_PAGE0 + TP_PG_LAST) == TP_PM_FREE_ITEM, "the pause page ends at %u", tp_r8(TP_PM_PAGE0 + TP_PG_LAST));
    uint32_t first[8];
    w32(e, 0); w32(e + TP_MI_LABEL, 0); w32(e + TP_MI_PAGE, 0); fake_ram()[TP_PM_PAGE0 + TP_PG_LAST - 0x80000000u] = 7u;
    CHECK(tt_ram_diff(built, first, 8) == 0, "the entry changed more than item 8 and the page's last item (first at %08X)", first[0]);
    engine_frame();                                              /* back in for the rest */

    /* the root page */
    const uint32_t root = r32(e + TP_MI_PAGE);
    open_page(root);
    CHECK(tp_r8(root + TP_PG_FIRST) == 9u && tp_r8(root + TP_PG_LAST) == 15u && r32(root + TP_PG_POOL) == TP_PM_POOL
          && r32(root + 0x18u) == TP_HOOK_MENU, "root page fields: %u..%u", tp_r8(root + TP_PG_FIRST), tp_r8(root + TP_PG_LAST));
    CHECK((r32(TP_PM_ITEM(9)) >> 16) == TP_MI_BACK && label_is(TP_PM_ITEM(9), "Done"), "root back item: the game's own label");
    CHECK(label_is(TP_PM_ITEM(10), "Restart this level") && label_is(TP_PM_ITEM(11), "Montressor") && label_is(TP_PM_ITEM(12), "Spaceport")
          && label_is(TP_PM_ITEM(13), "The Legacy") && label_is(TP_PM_ITEM(14), "Treasure Planet") && label_is(TP_PM_ITEM(15), "Hub and extras"),
          "root: Restart, then the worlds in the game's order");

    CHECK(rows_that_play(root) == 0, "root: %d rows play the Sound page's samples", rows_that_play(root));

    /* a world's page */
    const uint32_t g1 = r32(TP_PM_ITEM(12) + TP_MI_PAGE);         /* Spaceport */
    open_page(g1);
    CHECK(tp_r8(g1 + TP_PG_LAST) == 13u && label_is(TP_PM_ITEM(10), "Spaceport 1") && label_is(TP_PM_ITEM(12), "Scroop Boss")
          && label_is(TP_PM_ITEM(13), "Spaceport Race") && (r32(TP_PM_ITEM(13)) >> 16) == TP_MI_SUBMENU, "Spaceport page: items 10-13");
    CHECK(rows_that_play(g1) == 0, "Spaceport page: %d rows play the Sound page's samples", rows_that_play(g1));
    open_page(root);
    CHECK(label_is(TP_PM_ITEM(12), "Spaceport"), "back on the root page, its items are back");

    /* back to the game's pages: every byte of 9..19 as built */
    open_page(TP_PM_PAGE0);
    CHECK(memcmp(fake_ram() + (TP_PM_ITEM(9) - 0x80000000u), built + (TP_PM_ITEM(9) - 0x80000000u), 11u * TP_PM_ITEM_SIZE) == 0,
          "items 9-19 not restored exactly");
    open_page(TP_PM_PAGE_OPTIONS);
    CHECK(label_is(TP_PM_ITEM(16), "Screen Setup"), "the Options page shows its own items");
    CHECK(rows_that_play(TP_PM_PAGE0 + TP_PM_PAGE_SIZE) == 3, "the Sound page's own three rows no longer play their samples");

    /* Start on one of our pages: the game's items go back before the menu closes */
    open_page(root);
    w16(TP_PAD_RAW, (uint16_t)~TP_BTN_START);
    engine_frame();
    CHECK(label_is(TP_PM_ITEM(16), "Screen Setup") && label_is(TP_PM_ITEM(10), "Music"), "Start: stock items not back");
    w16(TP_PAD_RAW, 0xFFFFu);
    engine_frame();
    CHECK(label_is(TP_PM_ITEM(12), "Spaceport"), "after Start was released (menu still open), our items are back");

    /* a save state made while one of our pages is open, loaded with the menu closed (a game just started
     * is the same): the page shows its items, and back on the game's pages theirs are there */
    CHECK(tp_mem_menu.size == sizeof state_mem, "the menu arena is %u bytes, the test copies %u", tp_mem_menu.size, (unsigned)sizeof state_mem);
    save_state();
    open_page(TP_PM_PAGE0);
    w32(TP_MENU_PAGE, 0u); tp_levelsel_frame();
    load_state();
    engine_frame();
    CHECK(label_is(TP_PM_ITEM(12), "Spaceport") && label_is(TP_PM_ITEM(9), "Done"), "a loaded state: the root page's items");
    open_page(TP_PM_PAGE0);
    CHECK(memcmp(fake_ram() + (TP_PM_ITEM(9) - 0x80000000u), built + (TP_PM_ITEM(9) - 0x80000000u), 11u * TP_PM_ITEM_SIZE) == 0,
          "a loaded state: the Options page did not get its items back");

    /* the other way round: a state made on the game's own page, loaded while one of ours is open, keeps its items */
    w32(TP_PM_ITEM(16) + 0x10u, 0x5A5A5A5Au);                    /* another pause: another value in there */
    save_state();
    w32(TP_PM_ITEM(16) + 0x10u, 0x22220010u);
    open_page(root);
    load_state();
    engine_frame();
    CHECK(r32(TP_PM_ITEM(16) + 0x10u) == 0x5A5A5A5Au, "a loaded state got the items of the pause before it (%08X)", r32(TP_PM_ITEM(16) + 0x10u));
    w32(TP_PM_ITEM(16) + 0x10u, 0x22220010u);
    open_page(root);

    /* picking Spaceport 1 (Level 3) */
    open_page(g1);
    const uint32_t warp = r32(TP_PM_ITEM(10) + TP_MI_PAGE);
    w16(TP_PM_STACK_DEPTH, 2u);
    for (int i = 0; i < 32; ++i) cpu.gpr[i] = 0x5000u + (uint32_t)i;
    fake_calls_reset();
    open_page(warp);
    const fake_call *calls;
    const int n = fake_calls(&calls);
    CHECK(n == 2 && calls[0].fn == 0x8005955Cu && calls[0].a0 == TP_STATE_PLAY && calls[0].a1 == TP_UNPAUSE_CB && calls[0].a2 == 0u
          && calls[1].fn == 0x8001D418u && calls[1].a0 == TP_EXIT_GOTO_LEVEL, "game calls: %d (first %08X a0 %X)", n, n ? calls[0].fn : 0u, n ? calls[0].a0 : 0u);
    CHECK(r32(TP_LEVEL_NEXT) == 7u, "next level %u, want 7 (Level 3)", r32(TP_LEVEL_NEXT));
    CHECK(r32(TP_MENU_PAGE) == TP_PM_PAGE0 && tp_r16(TP_PM_STACK_DEPTH) == 0u && (tp_r16(TP_PM_PAGE0 + TP_PG_FLAGS) & 3u) == 3u,
          "menu not closed from the pause page");
    CHECK(memcmp(fake_ram() + (TP_PM_ITEM(9) - 0x80000000u), built + (TP_PM_ITEM(9) - 0x80000000u), 11u * TP_PM_ITEM_SIZE) == 0,
          "items 9-19 not restored before leaving");
    int regs_ok = 1;
    for (int i = 0; i < 32; ++i) if (cpu.gpr[i] != 0x5000u + (uint32_t)i) regs_ok = 0;
    CHECK(regs_ok, "the game's registers were not restored");

    /* a demo picked here stays playable once reached, and only there */
    fake_ram()[TP_PM_PAGE0 + TP_PG_LAST - 0x80000000u] = 7u;      /* the next pause: a fresh build */
    open_page(TP_PM_PAGE0);
    open_page(r32(TP_PM_ITEM(TP_PM_FREE_ITEM) + TP_MI_PAGE));
    open_page(r32(TP_PM_ITEM(15) + TP_MI_PAGE));                 /* Hub and extras */
    CHECK(label_is(TP_PM_ITEM(12), "Demo: Montressor Race"), "extras page");
    enum { REC = 0xC4970, OWN = 0x1A0000 };                      /* the player's record; the recording, with a save of its own */
    uint8_t mine[164], *const rec = fake_ram() + REC;
    for (int i = 0; i < 164; ++i) { mine[i] = rec[i] = (uint8_t)(i * 3 + 1); fake_ram()[OWN + 4 + i] = (uint8_t)(i * 7 + 5); }
    w32(0x800B60D4u, 0x80000000u + OWN);
    open_page(r32(TP_PM_ITEM(12) + TP_MI_PAGE));                 /* Demo 2 */
    CHECK(r32(TP_LEVEL_NEXT) == 3u, "next level %u, want 3 (Demo 2)", r32(TP_LEVEL_NEXT));
    w32(TP_MENU_PAGE, 0u);
    w32(TP_LEVEL_CUR, 7u); w32(TP_DEMO_ACTIVE, 1u); tp_levelsel_frame();
    CHECK(r32(TP_DEMO_ACTIVE) == 1u, "the demo flag was touched before the demo");
    w32(TP_LEVEL_CUR, 3u); tp_levelsel_frame();
    CHECK(r32(TP_DEMO_ACTIVE) == 0u, "the demo flag is still on in the picked demo");
    for (int tries = 0; tries < 2; ++tries) {                    /* the demo lays its own save over the player's, at a new try again */
        CHECK(memcmp(rec, mine, 164) == 0, "the player's record was touched before the demo's save came");
        memcpy(rec, fake_ram() + OWN + 4, 164); rec[40] ^= 1;
        tp_levelsel_frame();
        CHECK(memcmp(rec, mine, 164) == 0, "the demo's own save stays in the player's record");
    }
    rec[7] = 99; tp_levelsel_frame();
    CHECK(rec[7] == 99, "a record that isn't the demo's save is put back all the time");
    w32(TP_LEVEL_CUR, 5u); tp_levelsel_frame(); w32(TP_DEMO_ACTIVE, 1u); tp_levelsel_frame();
    CHECK(r32(TP_DEMO_ACTIVE) == 1u, "the demo flag is still held off after leaving the demo");
    CHECK(memcmp(rec, mine, 164) == 0, "the demo left: the player's record isn't back");
    rec[9] = 77; tp_levelsel_frame();
    CHECK(rec[9] == 77, "the kept record goes in again and again after the demo");

    /* Restart this level: the level we are in */
    w32(TP_LEVEL_CUR, 9u);                                       /* The Legacy 1 */
    fake_ram()[TP_PM_PAGE0 + TP_PG_LAST - 0x80000000u] = 7u;
    open_page(TP_PM_PAGE0);
    open_page(r32(TP_PM_ITEM(TP_PM_FREE_ITEM) + TP_MI_PAGE));
    open_page(r32(TP_PM_ITEM(10) + TP_MI_PAGE));                 /* Restart this level */
    CHECK(r32(TP_LEVEL_NEXT) == 9u && r32(TP_MENU_PAGE) == TP_PM_PAGE0, "restart: next level %u, want 9", r32(TP_LEVEL_NEXT));

    /* a pause menu not as expected: nothing is installed */
    fake_reset();
    build_pause_menu();
    w32(TP_PM_ITEM(TP_PM_EXIT_ITEM) + TP_MI_HANDLER, 0x80012345u);
    memcpy(built, fake_ram(), sizeof built);
    engine_frame();
    CHECK(tt_ram_diff(built, first, 8) == 0, "an unexpected pause menu was changed (first at %08X)", first[0]);
}
