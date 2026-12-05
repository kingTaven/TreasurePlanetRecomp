/* test_crash.c - the game's stop screens as crash reports (tp_crash.c). The exception report:
 * from the exception frame as the game's handler leaves it - the cause (the game's own table),
 * the program counter and the branch delay slot, the location the game last marked, the level
 * and Jim, every register, and the log before it. The render-overflow report: the bytes the
 * frame needed against the game's limit, and each render function's share. Both in
 * crash_report.txt next to the game. */
#include "tp_test.h"
#include "cpu_state.h"
#include "tp_crash.h"
#include "tp_game.h"
#include "tp_log.h"
#include "tp_platform.h"
#include <stdio.h>
#include <string.h>

static void w32(uint32_t a, uint32_t v) { memcpy(fake_ram() + (a - 0x80000000u), &v, 4); }
static void wstr(uint32_t a, const char *s) { memcpy(fake_ram() + (a - 0x80000000u), s, strlen(s) + 1u); }

static void read_report(char *text, size_t size) {
    char path[512];
    snprintf(path, sizeof path, "%scrash_report.txt", tp_exe_dir());
    text[0] = 0;
    FILE *f = fopen(path, "r");
    CHECK(f != NULL, "crash_report.txt written (%s)", path);
    if (f) { size_t got = fread(text, 1, size - 1u, f); text[got] = 0; fclose(f); remove(path); }
    snprintf(path, sizeof path, "%scrash_ram.bin", tp_exe_dir());
    f = fopen(path, "rb");
    long n = -1;
    if (f) { fseek(f, 0, SEEK_END); n = ftell(f); fclose(f); remove(path); }
    CHECK(n == 0x200000, "crash_ram.bin beside it, the 2 MB of memory (%ld bytes)", n);
}

void test_crash(void) {
    static char text[8192];
    const uint32_t gp = 0x800B6000u;
    CPUState cpu;
    memset(&cpu, 0, sizeof cpu);
    cpu.gpr[28] = gp;

    tt_section("crash report from the game's exception handler");
    fake_reset();
    wstr(0x80190000u, "AdEL  - Address error exception on load or instruction fetch");
    w32(TP_EXC_NAMES + 4u * 4u, 0x80190000u);                 /* exception code 4 */
    w32(TP_EXC_FRAME + TP_EXC_CAUSE, 0x80000000u | (4u << 2));
    w32(TP_EXC_FRAME + TP_EXC_PC, 0x800EB1ACu);
    for (unsigned r = 1; r < 32u; ++r) w32(TP_EXC_FRAME + 4u * r, 0x11110000u + r);
    wstr(0x80190100u, "level2.c");
    w32(gp + TP_GP_GOT_TO_FILE, 0x80190100u);
    w32(gp + TP_GP_GOT_TO_LINE, 321u);
    w32(TP_LEVEL_CUR, 6u);
    tp_log(TPL_GAME, "Executing LVLLOAD_ProcessLoadedData");
    tp_crash_report(&cpu, TP_HOOK_EXCEPTION);
    read_report(text, sizeof text);
    CHECK(strstr(text, "CRASH: AdEL  - Address error exception on load") != NULL, "the cause, by the game's own name");
    CHECK(strstr(text, "program counter 800EB1AC (in a branch delay slot)") != NULL, "the program counter, in a delay slot");
    CHECK(strstr(text, "the game last marked: level2.c line 321") != NULL, "the location the game marked");
    CHECK(strstr(text, "level: Level 2") != NULL && strstr(text, "(slot 6), game state") != NULL, "the level, by name");
    CHECK(strstr(text, "ra 1111001F") != NULL && strstr(text, "at 11110001") != NULL, "every register from the frame");
    CHECK(strstr(text, "tpgame: Executing LVLLOAD_ProcessLoadedData") != NULL, "the log before the crash");

    tt_section("crash report from the game's render-overflow screen");
    fake_reset();
    w32(gp + TP_GP_RENDER_USED, 150000u);
    w32(TP_RENDER_LIMIT, 117760u);
    w32(gp + TP_GP_RENDER_FUNCS, 3u);
    wstr(0x80190300u, "WORLD"); wstr(0x80190310u, "UNUSED"); wstr(0x80190320u, "OBJECTS");
    w32(TP_RENDER_TABLE + 0u, 90000u);  w32(TP_RENDER_TABLE + 4u, 0x80190300u);
    w32(TP_RENDER_TABLE + 8u, 0u);      w32(TP_RENDER_TABLE + 12u, 0x80190310u);
    w32(TP_RENDER_TABLE + 16u, 50000u); w32(TP_RENDER_TABLE + 20u, 0x80190320u);
    w32(TP_LEVEL_CUR, 6u); w32(TP_GAME_STATE, 448u); w32(TP_REGION, 100u);
    tp_crash_overflow(&cpu, TP_HOOK_RENDER_OVERFLOW);
    read_report(text, sizeof text);
    CHECK(strstr(text, "RENDERSPACE OVERFLOW: the frame needed 150000 bytes of drawing, 32240 over the game's 117760") != NULL,
          "the bytes needed against the limit");
    CHECK(strstr(text, "game state 448, region 100") != NULL, "the game state and region");
    CHECK(strstr(text, "WORLD") != NULL && strstr(text, "90000 bytes   76% of the limit") != NULL, "each render function's share");
    CHECK(strstr(text, "OBJECTS") != NULL && strstr(text, "50000 bytes   42% of the limit") != NULL, "every function that drew");
    CHECK(strstr(text, "UNUSED") == NULL, "functions that drew nothing are left out");
}
