/* test_console.c - the console and what feeds it: the game's messages caught at the
 * routines it prints through (formatting with the game's own arguments, game versus
 * library, duplicates, floods), the watchers (level, load time, state, region, disc),
 * repeated lines, and the console on screen above Debug Info. */
#include "tp_test.h"
#include "cpu_state.h"
#include "tp_console.h"
#include "tp_debug.h"
#include "tp_game.h"
#include "tp_gamelog.h"
#include "tp_guest.h"
#include "tp_log.h"
#include <string.h>

#define STR_AREA 0x80180000u            /* free RAM for the test's strings */
static uint32_t str_next;
static uint32_t put_str(const char *s) {
    const uint32_t a = str_next;
    memcpy(fake_ram() + (a - 0x80000000u), s, strlen(s) + 1u);
    str_next += ((uint32_t)strlen(s) + 4u) & ~3u;
    return a;
}
static void put_word(uint32_t a, uint32_t v) { memcpy(fake_ram() + (a - 0x80000000u), &v, 4); }

static const char *newest(void) { return tp_log_recent(0); }
static int newest_is(const char *want) { const char *n = newest(); return n && strcmp(n, want) == 0; }

static CPUState cpu_call(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t ra) {
    CPUState c;
    memset(&c, 0, sizeof c);
    c.gpr[4] = a0; c.gpr[5] = a1; c.gpr[6] = a2; c.gpr[7] = a3; c.gpr[31] = ra;
    c.gpr[29] = 0x801F0000u;                     /* a stack for printf's 5th argument on */
    return c;
}
#define GAME_RA 0x8005C0A0u
#define LIB_RA  0x8009AED8u

static void check_format(const char *fmt, const uint32_t *args, unsigned n, const char *want) {
    char out[200];
    tp_guest_format(out, sizeof out, put_str(fmt), args, n);
    CHECK(strcmp(out, want) == 0, "format \"%s\" gave \"%s\", want \"%s\"", fmt, out, want);
}

static void press(tp_key k) { fake_key(k, 1); tp_console_frame(); fake_key(k, 0); tp_console_frame(); }

void test_console(void) {
    tt_section("console");
    fake_reset();
    str_next = STR_AREA;

    /* --- printf with the game's arguments --- */
    const uint32_t file = put_str("\\D2\\LEVEL1.WAD;1");
    { const uint32_t a[] = { file };                     check_format("CdSearchFile: searching %s...\n", a, 1, "CdSearchFile: searching \\D2\\LEVEL1.WAD;1...\n"); }
    { const uint32_t a[] = { 0x1234u, 7u, (uint32_t)-5 }; check_format("%08x|%d|%i", a, 3, "00001234|7|-5"); }
    { const uint32_t a[] = { 42u, 300000u };              check_format("%-5d|%ld|%%", a, 2, "42   |300000|%"); }
    { const uint32_t a[] = { 'Q', 0xBEEFu, 5u, file };    check_format("%c %X %.*s", a, 4, "Q BEEF \\D2\\L"); }
    { const uint32_t a[] = { 0x12345678u };               check_format("bad %s here", a, 1, "bad (bad pointer 12345678) here"); }
    { const uint32_t a[] = { 3u };                        check_format("unknown %q stays, %u", a, 1, "unknown %q stays, 3"); }

    /* --- the game's messages --- */
    CPUState c = cpu_call(put_str("Executing LoadLevel\n"), 0, 0, 0, GAME_RA);
    tp_gamelog_debug(&c, TP_HOOK_DEBUG_PRINT);
    CHECK(newest_is("tpgame: Executing LoadLevel"), "debug print logged as \"%s\"", newest());
    const unsigned long before = tp_log_changes();
    tp_gamelog_puts(&c, TP_HOOK_PUTS);                   /* the debug print's own puts: not again */
    CHECK(tp_log_changes() == before, "the debug print's follow-up puts was logged twice");

    c = cpu_call(put_str("Executing PAKFILE_LoadFile (LEVEL1.PAK)\n"), 0, 0, 0, GAME_RA);
    tp_gamelog_puts(&c, TP_HOOK_PUTS);
    CHECK(newest_is("tpgame: Executing PAKFILE_LoadFile (LEVEL1.PAK)"), "puts logged as \"%s\"", newest());

    c = cpu_call(put_str("CdSearchFile: searching %s...\n"), file, 0, 0, LIB_RA);
    tp_gamelog_printf(&c, TP_HOOK_PRINTF);
    CHECK(newest_is("tpsys: CdSearchFile: searching \\D2\\LEVEL1.WAD;1..."), "library printf logged as \"%s\"", newest());

    put_word(0x801F0010u, 99u); put_word(0x801F0014u, put_str("five"));   /* 4th and 5th arguments on the stack */
    c = cpu_call(put_str("%d %d %d %d %s"), 1, 2, 3, GAME_RA);
    tp_gamelog_printf(&c, TP_HOOK_PRINTF);
    CHECK(newest_is("tpgame: 1 2 3 99 five"), "stack arguments: \"%s\"", newest());

    c = cpu_call(put_str("*********************************************\n"), 0, 0, 0, GAME_RA);
    const unsigned long b2 = tp_log_changes();
    tp_gamelog_puts(&c, TP_HOOK_PUTS);
    CHECK(tp_log_changes() == b2, "a banner line of stars was logged");

    const uint32_t msg = put_str("COULD NOT MAXIMIZE RENDERSPACE AS\nTEMP MEM ALREADY ALLOCATED");
    c = cpu_call(msg, TP_ERR_ERROR, put_str("Render.c"), 412u, GAME_RA);
    tp_gamelog_error(&c, TP_HOOK_ERROR);
    CHECK(newest_is("tperr: error: COULD NOT MAXIMIZE RENDERSPACE AS / TEMP MEM ALREADY ALLOCATED (Render.c line 412)"),
          "error report logged as \"%s\"", newest());
    c = cpu_call(msg, 0, 0, 0, GAME_RA);
    const unsigned long b3 = tp_log_changes();
    tp_gamelog_puts(&c, TP_HOOK_PUTS);                   /* the report prints its message next */
    CHECK(tp_log_changes() == b3, "the error report's message was logged twice");
    c = cpu_call(put_str("Level Soak has looped, press start to exit or ignore to continue"), TP_ERR_NOTICE, put_str("Cheats.c"), 88u, GAME_RA);
    tp_gamelog_error(&c, TP_HOOK_ERROR);
    CHECK(newest_is("tperr: notice: Level Soak has looped, press start to exit or ignore to continue (Cheats.c line 88)"), "notice: \"%s\"", newest());

    /* repeated lines are counted, not repeated */
    c = cpu_call(put_str("Waiting....\n"), 0, 0, 0, GAME_RA);
    for (int i = 0; i < 3; ++i) tp_gamelog_puts(&c, TP_HOOK_PUTS);
    CHECK(tp_log_at(0) && tp_log_at(0)->repeat == 3u && newest_is("tpgame: Waiting...."), "repeat count %u for \"%s\"", tp_log_at(0) ? tp_log_at(0)->repeat : 0u, newest());

    /* a flood is cut short and counted */
    fake_advance(2.0);
    const unsigned long n0 = tp_gamelog_count();
    char line[32];
    for (int i = 0; i < 300; ++i) { snprintf(line, sizeof line, "loop %d", i); c = cpu_call(put_str(line), 0, 0, 0, GAME_RA); tp_gamelog_puts(&c, TP_HOOK_PUTS); }
    CHECK(tp_gamelog_count() - n0 <= 120u, "%lu lines of a flood were logged in one second", tp_gamelog_count() - n0);
    fake_advance(1.5);
    c = cpu_call(put_str("after the flood"), 0, 0, 0, GAME_RA);
    tp_gamelog_puts(&c, TP_HOOK_PUTS);
    CHECK(tp_log_at(1) && strstr(tp_log_at(1)->text, "more messages in one second were not logged"), "flood summary: \"%s\"", tp_log_recent(1));

    /* --- the watchers --- */
    put_word(TP_LEVEL_CUR, TP_SLOT_TITLE); put_word(TP_GAME_STATE, 2u); put_word(TP_REGION, 0u);
    tp_console_frame();                                  /* first frame: where we are */
    put_word(TP_LEVEL_CUR, TP_SLOT_LEVEL1); tp_console_frame();
    CHECK(newest_is("tpwatch: level: Title -> Level 1 (Montressor 1) (slot 5)"), "level change: \"%s\"", newest());
    fake_disc(40); tp_console_frame(); fake_advance(0.5); fake_disc(60); tp_console_frame();
    c = cpu_call(put_str("Executing LVLLOAD_ProcessLoadedData\n"), 0, 0, 0, GAME_RA);
    tp_gamelog_debug(&c, TP_HOOK_DEBUG_PRINT);
    CHECK(newest_is("tpwatch: level: Level 1 (Montressor 1) data loaded in 0.5 s (100 disc interrupts)"), "data loaded: \"%s\"", newest());
    const char *steps[] = { "1", "2", "3" };
    for (int i = 0; i < 3; ++i) { c = cpu_call(put_str(steps[i]), 0, 0, 0, GAME_RA); tp_gamelog_debug(&c, TP_HOOK_DEBUG_PRINT); }
    c = cpu_call(put_str("allocating 6 shorts for Morph\n"), 0, 0, 0, GAME_RA); tp_gamelog_puts(&c, TP_HOOK_PUTS);
    CHECK(newest_is("tpgame: allocating 6 shorts for Morph") && strcmp(tp_log_recent(1), "tpgame: load steps 1 2 3") == 0,
          "load steps before another message: \"%s\" / \"%s\"", tp_log_recent(1), newest());
    c = cpu_call(put_str("5"), 0, 0, 0, GAME_RA); tp_gamelog_debug(&c, TP_HOOK_DEBUG_PRINT);
    c = cpu_call(put_str("6"), 0, 0, 0, GAME_RA); tp_gamelog_debug(&c, TP_HOOK_DEBUG_PRINT);
    fake_advance(0.6); tp_console_frame();
    CHECK(newest_is("tpgame: load steps 5 6"), "load steps after half a second: \"%s\"", newest());
    fake_advance(2.0); put_word(TP_GAME_STATE, TP_STATE_PLAY); put_word(TP_GAME_TICK, 1u); tp_console_frame();
    int saw_playable = 0, saw_state = 0;
    for (unsigned i = 0; i < 3u; ++i) {
        const tp_log_entry *e = tp_log_at(i);
        if (!e) break;
        if (strstr(e->text, "level: Level 1 (Montressor 1) playable after 3.1 s")) saw_playable = 1;
        if (strstr(e->text, "state 2 -> 448 (play)")) saw_state = 1;
    }
    CHECK(saw_state, "no state change line");
    CHECK(saw_playable, "no load time line (newest: \"%s\" / \"%s\")", tp_log_recent(0), tp_log_recent(1));
    put_word(TP_REGION, 3u); tp_console_frame();
    CHECK(newest_is("tpwatch: region switch 0 -> 3"), "region switch: \"%s\"", newest());
    for (int i = 0; i < 30; ++i) { put_word(TP_GAME_STATE, (i & 1) ? TP_STATE_PLAY : TP_STATE_AIM); tp_console_frame(); }
    fake_advance(1.1); put_word(TP_GAME_STATE, TP_STATE_TALK); tp_console_frame();
    CHECK(strstr(tp_log_recent(1), "more changes in a second") != NULL, "rapid state changes not summarised: \"%s\"", tp_log_recent(1));

    /* --- the console on screen, above Debug Info --- */
    tp_debug_overlay();
    CHECK(strncmp(fake_status(), "FPS", 3) == 0, "Debug Info not on screen: \"%.40s\"", fake_status());
    press(TP_KEY_GRAVE);
    CHECK(strncmp(fake_status(), "CONSOLE  showing: everything", 28) == 0, "console not on screen: \"%.60s\"", fake_status());
    CHECK(strstr(fake_status(), "Level 1 (Montressor 1) | state 465 (talk) | region 3") != NULL, "header: \"%.200s\"", fake_status());
    CHECK(strstr(fake_status(), "game  Executing PAKFILE_LoadFile (LEVEL1.PAK)") == NULL, "older lines should be off the first page");
    fprintf(stdout, "==== the console as drawn\n%s\n", fake_status());   /* for a look in tests.log */
    tp_debug_overlay();                                  /* Debug Info keeps drawing underneath */
    CHECK(strncmp(fake_status(), "CONSOLE", 7) == 0, "Debug Info drew over the console");
    press(TP_KEY_TAB); press(TP_KEY_TAB);
    CHECK(strstr(fake_status(), "showing: problems") && strstr(fake_status(), "ERROR error: COULD NOT MAXIMIZE") &&
          !strstr(fake_status(), "Waiting...."), "problems filter: \"%.400s\"", fake_status());
    fprintf(stdout, "==== the console, problems only\n%s\n", fake_status());
    press(TP_KEY_TAB); press(TP_KEY_TAB);
    int pages = 0;
    while (pages < 30 && !strstr(fake_status(), "Executing PAKFILE_LoadFile (LEVEL1.PAK)")) { press(TP_KEY_PAGEUP); ++pages; }
    CHECK(strstr(fake_status(), "[scrolled back]") && strstr(fake_status(), "Executing PAKFILE_LoadFile (LEVEL1.PAK)"),
          "Page Up never reached the loading lines (%d pages): \"%.300s\"", pages, fake_status());
    press(TP_KEY_END);
    CHECK(!strstr(fake_status(), "[scrolled back]"), "End did not return to the newest lines");
    press(TP_KEY_GRAVE);
    tp_debug_overlay();
    CHECK(strncmp(fake_status(), "FPS", 3) == 0, "Debug Info did not come back: \"%.40s\"", fake_status());

    /* --- the game's heap: free bytes live, the low point when the level ends --- */
    put_word(TP_HEAP_PERM_END, 0x801C745Cu); put_word(TP_HEAP_TEMP_START, 0x801C83D0u);
    tp_console_frame();
    put_word(TP_HEAP_TEMP_START, 0x801C7C00u); tp_console_frame();     /* a temporary allocation */
    put_word(TP_HEAP_TEMP_START, 0x801C83D0u); tp_console_frame();
    press(TP_KEY_GRAVE);
    CHECK(strstr(fake_status(), "| heap 3.9 KB free |") != NULL, "heap in the header: \"%.200s\"", fake_status());
    press(TP_KEY_GRAVE);
    put_word(TP_LEVEL_CUR, TP_SLOT_TITLE); tp_console_frame();
    CHECK(strstr(tp_log_recent(1), "level: Level 1 (Montressor 1) ran with as little as 1956 bytes of heap free") != NULL,
          "heap low point: \"%s\" / \"%s\"", tp_log_recent(0), tp_log_recent(1));

    /* --- the developers' options: listed with names and codes at the title, changes logged --- */
    const uint32_t e1 = 0x801A0000u, e2 = e1 + 0x1Cu, e3 = e2 + 0x1Cu, codes = 0x801A0100u;
    const uint32_t n1 = put_str("Invuln"), n2 = put_str("FlyCam"), n3 = put_str("DebugInfo");
    put_word(codes, 0x80000100u); put_word(codes + 4u, 0x20000400u); put_word(codes + 8u, 0u);   /* L2, Square, L1, Circle */
    put_word(codes + 16u, 0x00800010u); put_word(codes + 20u, 0u);                              /* Up, Left */
    const uint32_t ents[3] = { e1, e2, e3 }, names[3] = { n1, n2, n3 }, code[3] = { codes, codes + 16u, codes + 16u };
    for (int k = 0; k < 3; ++k) {
        put_word(ents[k] + TP_OPTE_NAME, names[k]); put_word(ents[k] + TP_OPT_VALUE, 0u);
        put_word(ents[k] + TP_OPTE_CODE, code[k]);  put_word(ents[k] + TP_OPTE_KIND, 8u);
        put_word(ents[k] + TP_OPTE_PREV, k ? ents[k - 1] : 0u); put_word(ents[k] + TP_OPTE_NEXT, k < 2 ? ents[k + 1] : 0u);
    }
    put_word(TP_OPT_INVULN, e2);                          /* the handle points into the middle */
    tp_console_frame();
    int listed = 0, l1 = 0, l2 = 0;
    for (unsigned i = 0; i < 6u; ++i) {
        const char *s = tp_log_recent(i);
        if (!s) break;
        if (strstr(s, "developer options (codes for the main menu):")) listed = 1;
        if (strstr(s, "Invuln") && strstr(s, "off") && strstr(s, "L2, Square, L1, Circle")) l1 = 1;
        if (strstr(s, "DebugInfo") && strstr(s, "Up, Left")) l2 = 1;
    }
    CHECK(listed && l1 && l2, "options list: \"%s\" / \"%s\" / \"%s\"", tp_log_recent(2), tp_log_recent(1), tp_log_recent(0));
    const unsigned long before_list = tp_log_changes();
    tp_console_frame();
    CHECK(tp_log_changes() == before_list, "the options were listed twice in one visit to the title screen");
    put_word(e2 + TP_OPT_VALUE, 1u); tp_console_frame();
    CHECK(newest_is("tpwatch: cheat: FlyCam on"), "cheat entered: \"%s\"", newest());
    put_word(TP_LEVEL_CUR, TP_SLOT_LEVEL1); put_word(n2, 0x12345678u); tp_console_frame();   /* names gone from memory */
    put_word(e2 + TP_OPT_VALUE, 0u); tp_console_frame();
    CHECK(newest_is("tpwatch: cheat: FlyCam off"), "the name is kept after the title screen: \"%s\"", newest());

    /* --- boot: the game's "no level" reads as boot, with no heap line or load time for it --- */
    put_word(TP_LEVEL_CUR, TP_SLOT_NONE); tp_console_frame();
    CHECK(newest_is("tpwatch: level: Level 1 (Montressor 1) -> boot (slot -1)"), "boot label: \"%s\"", newest());
    put_word(TP_LEVEL_CUR, TP_SLOT_TITLE); tp_console_frame();
    CHECK(newest_is("tpwatch: level: boot -> Title (slot 0)"), "no heap line for boot: \"%s\" / \"%s\"", tp_log_recent(1), newest());
    fake_advance(1.0); put_word(TP_GAME_STATE, TP_STATE_TALK); tp_console_frame(); put_word(TP_GAME_STATE, TP_STATE_PLAY); tp_console_frame();
    CHECK(!strstr(tp_log_recent(0), "playable") && !strstr(tp_log_recent(1), "playable"), "the title got a load time: \"%s\"", newest());

    /* --- a level with an intro movie: the load is timed from its first file, the movie apart;
     *     "playable" only once the data is in and the game's tick steps on in play --- */
    put_word(TP_GAME_STATE, TP_STATE_TALK); put_word(TP_GAME_TICK, 555u); tp_console_frame();
    put_word(TP_LEVEL_CUR, TP_SLOT_LEVEL1 + 1u); tp_console_frame();          /* Level 2, during a talk; the tick holds */
    c = cpu_call(put_str("Playing %s\n"), put_str("\\MOVIES\\SEQ01.STR;1"), 0, 0, GAME_RA);
    { char buf[64]; tp_guest_format(buf, sizeof buf, c.gpr[4], &c.gpr[5], 1); c = cpu_call(put_str(buf), 0, 0, 0, GAME_RA); }
    tp_gamelog_puts(&c, TP_HOOK_PUTS);
    put_word(TP_GAME_STATE, TP_STATE_PLAY); tp_console_frame();               /* the old talk ends */
    CHECK(!strstr(tp_log_recent(0), "playable"), "playable before the data was in: \"%s\"", newest());
    fake_disc(500); tp_console_frame();                                       /* the movie streams */
    fake_advance(3.0);
    c = cpu_call(put_str("Opening wad\n"), 0, 0, 0, GAME_RA); tp_gamelog_debug(&c, TP_HOOK_DEBUG_PRINT);
    fake_disc(50); tp_console_frame(); fake_advance(1.0);
    c = cpu_call(put_str("Executing LVLLOAD_ProcessLoadedData\n"), 0, 0, 0, GAME_RA); tp_gamelog_debug(&c, TP_HOOK_DEBUG_PRINT);
    CHECK(newest_is("tpwatch: level: Level 2 (Montressor 2) data loaded in 1.0 s (50 disc interrupts), after the movie SEQ01.STR (3.0 s)"),
          "movie and load timed apart: \"%s\"", newest());
    put_word(TP_GAME_TICK, 0u); tp_console_frame();                           /* the new level starts its tick again */
    CHECK(!strstr(tp_log_recent(0), "playable"), "the tick starting again from 0 is not the level running: \"%s\"", newest());
    put_word(TP_GAME_STATE, TP_STATE_TALK); put_word(TP_GAME_TICK, 1u); tp_console_frame();   /* a conversation first */
    CHECK(!strstr(tp_log_recent(0), "playable") && !strstr(tp_log_recent(1), "playable"), "a conversation is not play: \"%s\"", newest());
    fake_advance(1.0); put_word(TP_GAME_STATE, TP_STATE_PLAY); put_word(TP_GAME_TICK, 2u); tp_console_frame();
    CHECK(newest_is("tpwatch: level: Level 2 (Montressor 2) playable after 5.0 s"), "playable once the data is in: \"%s\"", newest());

    /* --- load steps: a new run when the count starts again --- */
    const char *run[] = { "5", "6", "1", "2" };
    for (int i = 0; i < 4; ++i) { c = cpu_call(put_str(run[i]), 0, 0, 0, GAME_RA); tp_gamelog_debug(&c, TP_HOOK_DEBUG_PRINT); }
    fake_advance(0.6); tp_console_frame();
    CHECK(newest_is("tpgame: load steps 1 2") && strcmp(tp_log_recent(1), "tpgame: load steps 5 6") == 0,
          "two loads' steps kept apart: \"%s\" / \"%s\"", tp_log_recent(1), newest());

    /* --- a level that never leaves play (a custom level said 39.8 s, its first aim): playable
     *     once the data is in and the tick runs, with no state change at all --- */
    put_word(TP_GAME_TICK, 300u); tp_console_frame();
    put_word(TP_LEVEL_CUR, TP_SLOT_LEVEL1 + 2u); tp_console_frame();          /* Level 3; play all along */
    c = cpu_call(put_str("Opening wad\n"), 0, 0, 0, GAME_RA); tp_gamelog_debug(&c, TP_HOOK_DEBUG_PRINT);
    fake_advance(2.0); tp_console_frame();
    CHECK(!strstr(tp_log_recent(0), "playable"), "playable while loading: \"%s\"", newest());
    c = cpu_call(put_str("Executing LVLLOAD_ProcessLoadedData\n"), 0, 0, 0, GAME_RA); tp_gamelog_debug(&c, TP_HOOK_DEBUG_PRINT);
    tp_console_frame();
    CHECK(!strstr(tp_log_recent(0), "playable"), "playable with the tick still held: \"%s\"", newest());
    fake_advance(0.5); put_word(TP_GAME_TICK, 0u); tp_console_frame();
    put_word(TP_GAME_TICK, 1u); tp_console_frame();
    CHECK(newest_is("tpwatch: level: Level 3 (Spaceport 1) playable after 2.5 s"), "playable with no state change: \"%s\"", newest());

    /* --- detail lines: in the run log, shown in the console only under "the mods" --- */
    tp_log_detail(TPL_HUD, "level 5 panel 800EB754 x 10 + dx 400 = 410");
    CHECK(tp_log_at(0) && tp_log_at(0)->detail, "detail line not marked");
    press(TP_KEY_GRAVE);
    CHECK(strstr(fake_status(), "showing: everything") && !strstr(fake_status(), "panel 800EB754"), "a detail line in the everything view");
    press(TP_KEY_TAB); press(TP_KEY_TAB); press(TP_KEY_TAB);
    CHECK(strstr(fake_status(), "showing: the mods") && strstr(fake_status(), "panel 800EB754"), "the detail line missing under the mods: \"%.300s\"", fake_status());
    press(TP_KEY_TAB); press(TP_KEY_GRAVE);
}
