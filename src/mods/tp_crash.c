/* tp_crash.c - when the game stops itself, say exactly why and where (docs/RESEARCH.md,
 * "Crash reports").
 *
 * Treasure Planet kept two of its developers' stop screens, and both end the session:
 *   * a CPU exception (a bad address, a bus error) ends in its exception report
 *     (TP_HOOK_EXCEPTION): the cause, the last place the game marked ("Got to: <file> line
 *     <n>"), the program counter and every register, from the exception frame;
 *   * a frame that needs more drawing space than the game has (its "renderspace",
 *     TP_RENDER_LIMIT bytes) ends in its render-overflow report (TP_HOOK_RENDER_OVERFLOW):
 *     the bytes needed, the level and position, and what each render function used.
 * Both draw with the debug font, and the session can end before they show. With the console
 * feature on, each report's entry writes crash_report.txt next to the game at once, from the
 * same values the game reads, with the level (a custom level by name), Jim's position and
 * facing, and the log's last lines - and crash_ram.bin beside it, the game's 2 MB of memory at
 * that moment (as an F5 snapshot), so every crash can be looked into afterwards. */
#include "tp_crash.h"
#include "cpu_state.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_platform.h"
#include "tp_watch.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define CR_LOG_LINES    40u
#define CR_RENDER_FUNCS 64u

static const char *const cr_reg[32] = {
    "zr", "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
    "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra" };

static char cr_before[CR_LOG_LINES][TP_LOG_LINE + 16];    /* the log as it was, oldest first */
static unsigned cr_nbefore;

static void cr_keep_log(void) {                           /* before our own lines enter it */
    unsigned n = 0;
    while (n < CR_LOG_LINES && tp_log_recent(n)) ++n;
    for (unsigned i = 0; i < n; ++i) snprintf(cr_before[i], sizeof cr_before[i], "%s", tp_log_recent(n - 1u - i));
    cr_nbefore = n;
}

static FILE *cr_open(char *path, size_t size) {
    snprintf(path, size, "%scrash_report.txt", tp_exe_dir());
    return tp_fopen(path, "w");
}

static void cr_line(FILE *f, const char *fmt, ...) {      /* the file and the log */
    char s[TP_LOG_LINE];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    if (f) fprintf(f, "%s\n", s);
    tp_log(TPL_GERR, "%s", s);
}

static void cr_where(FILE *f) {                           /* the level and Jim */
    char lvl[64];
    const uint32_t slot = tp_r32(TP_LEVEL_CUR);
    cr_line(f, "  level: %s (slot %d), game state %u, region %d", tp_level_label(slot, lvl, sizeof lvl), (int)(int32_t)slot,
            tp_r32(TP_GAME_STATE), (int)(int32_t)tp_r32(TP_REGION));
    cr_line(f, "  Jim at %d %d %d, facing %d %d %d", (int16_t)tp_r16(TP_PLAYER_POS), (int16_t)tp_r16(TP_PLAYER_POS + 2u),
            (int16_t)tp_r16(TP_PLAYER_POS + 4u), (int16_t)tp_r16(TP_PLAYER_FACE), (int16_t)tp_r16(TP_PLAYER_FACE + 2u),
            (int16_t)tp_r16(TP_PLAYER_FACE + 4u));
}

static void cr_close(FILE *f, const char *path) {
    if (f) {
        fprintf(f, "\nthe log before it, oldest first:\n");
        for (unsigned i = 0; i < cr_nbefore; ++i) fprintf(f, "  %s\n", cr_before[i]);
        fclose(f);
    }
    tp_log(TPL_GERR, f ? "crash report written to %s" : "could not write %s", path);
    char ram[512];
    snprintf(ram, sizeof ram, "%scrash_ram.bin", tp_exe_dir());
    tp_log(TPL_GERR, tp_dump_guest(ram, 0x80000000u, 0x80200000u) ? "the game's memory saved to %s" : "could not write %s", ram);
}

void tp_crash_report(struct CPUState *cpu, uint32_t address) {
    (void)address;
    cr_keep_log();
    const uint32_t cause = tp_r32(TP_EXC_FRAME + TP_EXC_CAUSE), pc = tp_r32(TP_EXC_FRAME + TP_EXC_PC);
    char what[64] = "unknown exception", file[64], where[96], path[512];
    const uint32_t name = tp_r32(TP_EXC_NAMES + 4u * ((cause >> 2) & 31u));
    if (tp_is_ram(name)) tp_guest_string(name, what, sizeof what);
    const uint32_t gp = cpu->gpr[28], at = tp_is_ram(gp) ? tp_r32(gp + TP_GP_GOT_TO_FILE) : 0u;
    if (tp_is_ram(at) && tp_guest_string(at, file, sizeof file) > 0)
        snprintf(where, sizeof where, "%s line %u", file, tp_r32(gp + TP_GP_GOT_TO_LINE));
    else
        snprintf(where, sizeof where, "no location set");
    FILE *f = cr_open(path, sizeof path);
    cr_line(f, "CRASH: %s", what);
    cr_line(f, "  program counter %08X%s", pc, (cause & 0x80000000u) ? " (in a branch delay slot)" : "");
    cr_line(f, "  the game last marked: %s", where);
    cr_where(f);
    for (unsigned r = 0; r < 32u; r += 4u)
        cr_line(f, "  %s %08X  %s %08X  %s %08X  %s %08X", cr_reg[r], tp_r32(TP_EXC_FRAME + 4u * r),
                cr_reg[r + 1u], tp_r32(TP_EXC_FRAME + 4u * (r + 1u)), cr_reg[r + 2u], tp_r32(TP_EXC_FRAME + 4u * (r + 2u)),
                cr_reg[r + 3u], tp_r32(TP_EXC_FRAME + 4u * (r + 3u)));
    cr_close(f, path);
}

void tp_crash_overflow(struct CPUState *cpu, uint32_t address) {
    (void)address;
    cr_keep_log();
    const uint32_t gp = cpu->gpr[28];
    const uint32_t used = tp_is_ram(gp) ? tp_r32(gp + TP_GP_RENDER_USED) : 0u, limit = tp_r32(TP_RENDER_LIMIT);
    char path[512];
    FILE *f = cr_open(path, sizeof path);
    cr_line(f, "RENDERSPACE OVERFLOW: the frame needed %u bytes of drawing, %u over the game's %u",
            used, used > limit ? used - limit : 0u, limit);
    cr_line(f, "  about %u triangles (GT3) or %u quads (GT4); the limit allows %u or %u",
            used / 40u, used / 52u, limit / 40u, limit / 52u);
    cr_where(f);
    cr_line(f, "  drawing per render function:");
    const uint32_t count = tp_is_ram(gp) ? tp_r32(gp + TP_GP_RENDER_FUNCS) : 0u;
    for (uint32_t i = 0; i < count && i < CR_RENDER_FUNCS; ++i) {
        const uint32_t bytes = tp_r32(TP_RENDER_TABLE + 8u * i), name = tp_r32(TP_RENDER_TABLE + 8u * i + 4u);
        char func[24] = "?";
        if (!bytes) continue;
        if (tp_is_ram(name)) tp_guest_string(name, func, sizeof func);
        cr_line(f, "    %-12s %7u bytes  %3u%% of the limit", func, bytes,
                limit ? (unsigned)((uint64_t)bytes * 100u / limit) : 0u);
    }
    cr_close(f, path);
}
