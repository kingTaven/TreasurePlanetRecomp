/* tp_gamelog.c - the game's own messages, caught where they are printed.
 *
 * The retail game still prints (docs/RESEARCH.md, "Game messages"): its loading steps
 * ("Executing LoadLevel", "Executing PAKFILE_LoadFile (LEVEL1.PAK)", "Loaded overlay"),
 * movie names, debug notes, and error reports go to BIOS puts; Sony's libraries
 * ("CdSearchFile: searching \D2\LEVEL1.WAD;1...", disc and GPU errors) use BIOS printf.
 * Each routine is hooked at its entry, so the message is read from the CPU registers
 * before the BIOS sees it - whatever the BIOS then does with it.
 *
 * A line is a game message (tpgame) or a library message (tpsys) by who called the
 * routine: the return address lies in Sony's library code or not. Error reports
 * (tperr) carry their severity, source file and line. The debug print and the error
 * report both print through puts afterwards; those follow-up puts are recognised and
 * not logged twice. A burst of more than TP_GL_BURST lines in one second is cut short
 * and counted, so a message printed in a loop cannot flood the log.
 *
 * The level loader counts its steps out loud ("1", "2", ... "6"); those come out as one
 * line, "load steps 1 2 3 4 5 6", written when another message arrives, when the count
 * starts again, or half a second after the last step. Three messages time the loads in
 * tp_watch.c: "Playing <movie>" (a level's intro movie starts), "Opening wad" (its files
 * start loading) and "Executing LVLLOAD_ProcessLoadedData" (they are in). */
#include "tp_gamelog.h"
#include "cpu_state.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_platform.h"
#include "tp_watch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TP_GL_BURST 120u          /* lines per second, at most */

static unsigned long tp_gl_count = 0;
static uint32_t tp_gl_skip[4];    /* string addresses whose next puts is a duplicate */

unsigned long tp_gamelog_count(void) { return tp_gl_count; }

/* Room for this line? Counts lines per second; reports what was dropped. */
static int tp_gl_admit(void) {
    static uint64_t window = 0;
    static unsigned in_window = 0, dropped = 0;
    const uint64_t now = tp_time_now();
    if (!window || (double)(now - window) / tp_time_freq() >= 1.0) {
        if (dropped) tp_log(TPL_GAME, "(%u more messages in one second were not logged)", dropped);
        window = now; in_window = 0; dropped = 0;
    }
    if (in_window >= TP_GL_BURST) { ++dropped; return 0; }
    ++in_window;
    return 1;
}

/* One line for the log, at most cap bytes: line breaks become " / ", tabs spaces, edges
 * trimmed. Empty when nothing but whitespace and banner stars is left. Written through a
 * separate buffer: " / " is longer than the line break it replaces. */
static void tp_gl_clean(char *s, size_t cap) {
    char out[3 * TP_LOG_LINE + 8];
    size_t w = 0;
    for (const char *r = s; *r && w + 4u < sizeof out; ++r) {
        if (*r == '\n' || *r == '\r') {
            if (w && out[w - 1] != ' ' && r[1] && r[1] != '\n' && r[1] != '\r') { out[w++] = ' '; out[w++] = '/'; out[w++] = ' '; }
        } else out[w++] = (*r == '\t') ? ' ' : *r;
    }
    while (w && (out[w - 1] == ' ' || out[w - 1] == '/')) --w;
    out[w] = '\0';
    const char *b = out;
    while (*b == ' ') ++b;
    int only_stars = 1;
    for (const char *r = b; *r; ++r) if (*r != '*' && *r != ' ') { only_stars = 0; break; }
    const char *keep = only_stars ? "" : b;
    size_t len = strlen(keep);
    if (len >= cap) len = cap - 1u;                   /* cut to the caller's buffer */
    memmove(s, keep, len);
    s[len] = '\0';
}

static int tp_gl_is_library(uint32_t ra) { return ra >= TP_LIB_CODE_START && ra < TP_LIB_CODE_END; }

static char tp_gl_steps[64];
static uint64_t tp_gl_steps_at;
static int tp_gl_last_step;

static int tp_gl_is_step(const char *s) {
    const size_t n = strlen(s);
    if (!n || n > 3u) return 0;
    for (; *s; ++s) if (*s < '0' || *s > '9') return 0;
    return 1;
}

static void tp_gl_flush_steps(void) {
    if (!tp_gl_steps[0]) return;
    ++tp_gl_count;
    tp_log(TPL_GAME, "load steps%s", tp_gl_steps);
    tp_gl_steps[0] = '\0';
}

void tp_gamelog_frame(void) {
    if (tp_gl_steps[0] && (double)(tp_time_now() - tp_gl_steps_at) / tp_time_freq() >= 0.5) tp_gl_flush_steps();
}

static void tp_gl_emit(tp_log_cat cat, char *text, size_t cap) {
    tp_gl_clean(text, cap);
    if (!text[0]) return;
    if (cat == TPL_GAME && tp_gl_is_step(text)) {                  /* the loader's step counter */
        const int step = atoi(text);
        if (tp_gl_steps[0] && step <= tp_gl_last_step) tp_gl_flush_steps();   /* counting again: a new load */
        tp_gl_last_step = step;
        const size_t used = strlen(tp_gl_steps);
        if (used + strlen(text) + 2u < sizeof tp_gl_steps) { tp_gl_steps[used] = ' '; memcpy(tp_gl_steps + used + 1u, text, strlen(text) + 1u); }
        tp_gl_steps_at = tp_time_now();
        return;
    }
    tp_gl_flush_steps();
    if (!tp_gl_admit()) return;
    ++tp_gl_count;
    tp_log(cat, "%s", text);
    if (cat == TPL_GAME) {                                          /* marks for the load timing */
        if (strncmp(text, "Executing LVLLOAD_ProcessLoadedData", 35) == 0) tp_watch_data_loaded();
        else if (strncmp(text, "Opening wad", 11) == 0)                  tp_watch_load_started();
        else if (strncmp(text, "Playing ", 8) == 0)                      tp_watch_movie(text + 8);
    }
}

static void tp_gl_expect_puts(uint32_t addr) {
    memmove(tp_gl_skip + 1, tp_gl_skip, sizeof tp_gl_skip - sizeof tp_gl_skip[0]);
    tp_gl_skip[0] = addr;
}

void tp_gamelog_puts(CPUState *cpu, uint32_t address) {
    (void)address;
    const uint32_t s = cpu->gpr[4];
    for (unsigned k = 0; k < 4u; ++k)
        if (tp_gl_skip[k] && tp_gl_skip[k] == s) { tp_gl_skip[k] = 0; return; }   /* already logged */
    char text[TP_LOG_LINE];
    if (tp_guest_string(s, text, sizeof text) < 0) return;
    tp_gl_emit(tp_gl_is_library(cpu->gpr[31]) ? TPL_SYS : TPL_GAME, text, sizeof text);
}

void tp_gamelog_printf(CPUState *cpu, uint32_t address) {
    (void)address;
    uint32_t args[12];
    const uint32_t sp = cpu->gpr[29];
    args[0] = cpu->gpr[5]; args[1] = cpu->gpr[6]; args[2] = cpu->gpr[7];
    for (unsigned k = 3; k < 12u; ++k) args[k] = tp_r32(sp + 4u * (k + 1u));   /* 5th argument on at sp+16 */
    char text[TP_LOG_LINE];
    tp_guest_format(text, sizeof text, cpu->gpr[4], args, 12u);
    tp_gl_emit(tp_gl_is_library(cpu->gpr[31]) ? TPL_SYS : TPL_GAME, text, sizeof text);
}

void tp_gamelog_debug(CPUState *cpu, uint32_t address) {
    (void)address;
    char text[TP_LOG_LINE];
    if (tp_guest_string(cpu->gpr[4], text, sizeof text) < 0) return;
    tp_gl_expect_puts(cpu->gpr[4]);                       /* it prints this through puts next */
    tp_gl_emit(TPL_GAME, text, sizeof text);
}

void tp_gamelog_error(CPUState *cpu, uint32_t address) {
    (void)address;
    static const char *const kind[3] = { "error", "warning", "notice" };
    char msg[TP_LOG_LINE], file[64], line[TP_LOG_LINE + 96];
    if (tp_guest_string(cpu->gpr[4], msg, sizeof msg) < 0) snprintf(msg, sizeof msg, "?");
    tp_gl_clean(msg, sizeof msg);
    const uint32_t sev = cpu->gpr[5] & 0xFFu;
    const int has_file = tp_guest_string(cpu->gpr[6], file, sizeof file) > 0;
    tp_gl_expect_puts(cpu->gpr[4]);                       /* it prints the message through puts next */
    if (has_file) snprintf(line, sizeof line, "%s: %s (%s line %d)", sev < 3u ? kind[sev] : "report", msg, file, (int)(int32_t)cpu->gpr[7]);
    else          snprintf(line, sizeof line, "%s: %s", sev < 3u ? kind[sev] : "report", msg);
    tp_gl_emit(TPL_GERR, line, sizeof line);
}
