/* tp_console.c - the in-game console.
 *
 * It shows the log ring (tp_log.h): every module's lines, the game's own messages
 * (tp_gamelog.c) and what the game is doing (tp_watch.c), newest at the bottom, each
 * with its time since start. The header has the live state: level, game state, region,
 * player position, game speed and disc activity. Drawn as the top layer of the shared
 * text block (tp_screen.h), so Debug Info returns when it closes.
 *
 * Filters (Tab): everything / the game (its messages, errors, library messages, watch) /
 * problems (error reports, and any line about an error, failure or refusal) / the mods
 * (our own modules). Page Up / Page Down move a page through the filtered lines; End
 * jumps back to the newest. */
#include "tp_console.h"
#include "tp_gamelog.h"
#include "tp_log.h"
#include "tp_platform.h"
#include "tp_screen.h"
#include "tp_watch.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define TP_CON_LINES 22         /* log lines on screen */
#define TP_CON_WIDTH 118        /* characters per log line */

enum { TP_F_ALL, TP_F_GAME, TP_F_PROBLEMS, TP_F_MODS, TP_F_COUNT };
static const char *const tp_filter_name[TP_F_COUNT] = { "everything", "the game", "problems", "the mods" };
static const char *const tp_cat_tag[TPL_COUNT] = {
    "crash", "spin", "ride", "hud", "wide", "level", "input", "hit", "fly", "debug", "mem", "rsrch",
    "game", "sys", "ERROR", "watch", "con", "lvsel", "report",
};

static struct { int open, filter; unsigned scroll; tp_edge k_toggle, k_tab, k_up, k_down, k_end; } C;

int tp_console_open(void) { return C.open; }

void tp_console_activate(void) {
    tp_log(TPL_CONSOLE, "console ready: ` opens it (disc activity %s)", tp_disc_known() ? "on" : "not available in this build");
}

static int tp_contains_ci(const char *s, const char *word) {
    const size_t n = strlen(word);
    for (; *s; ++s) {
        size_t k = 0;
        while (k < n && s[k] && tolower((unsigned char)s[k]) == word[k]) ++k;
        if (k == n) return 1;
    }
    return 0;
}

static int tp_wanted(const tp_log_entry *e) {
    if (e->detail && C.filter != TP_F_MODS) return 0;           /* detail: only under "the mods" */
    switch (C.filter) {
    case TP_F_GAME:     return e->cat == TPL_GAME || e->cat == TPL_SYS || e->cat == TPL_GERR || e->cat == TPL_WATCH;
    case TP_F_PROBLEMS: return e->cat == TPL_GERR || tp_contains_ci(e->text, "error") || tp_contains_ci(e->text, "fail")
                               || tp_contains_ci(e->text, "refused") || tp_contains_ci(e->text, "not found")
                               || tp_contains_ci(e->text, "timeout") || tp_contains_ci(e->text, "overflow");
    case TP_F_MODS:     return e->cat < TPL_GAME || e->cat >= TPL_CONSOLE;
    default:            return 1;
    }
}

static void tp_console_render(char *out, size_t n) {
    char status[256];
    tp_watch_status(status, sizeof status);
    size_t o = (size_t)snprintf(out, n, "CONSOLE  showing: %s (Tab)   PgUp/PgDn scroll, End newest, ` close%s\n%s\n",
                                tp_filter_name[C.filter], C.scroll ? "   [scrolled back]" : "", status);
    /* the wanted lines, newest first, skipping `scroll` of them */
    const tp_log_entry *shown[TP_CON_LINES];
    unsigned k = 0, skipped = 0, total = 0;
    for (unsigned i = 0; ; ++i) {
        const tp_log_entry *e = tp_log_at(i);
        if (!e) break;
        if (!tp_wanted(e)) continue;
        ++total;
        if (skipped < C.scroll) { ++skipped; continue; }
        if (k < TP_CON_LINES) shown[k++] = e;
    }
    if (C.scroll && C.scroll >= total) C.scroll = total ? total - 1u : 0u;   /* can't scroll past the oldest */
    if (!k && o < n) o += (size_t)snprintf(out + o, n - o, "(nothing yet)\n");
    while (k-- > 0 && o < n) {                         /* oldest of the page first */
        const tp_log_entry *e = shown[k];
        const unsigned mins = (unsigned)(e->t / 60.0);
        const double secs = e->t - 60.0 * mins;
        char rep[16] = "";
        if (e->repeat > 1u) snprintf(rep, sizeof rep, "  (x%u)", e->repeat);
        o += (size_t)snprintf(out + o, n - o, "%02u:%04.1f %-5s %.*s%s\n", mins, secs, tp_cat_tag[e->cat],
                              TP_CON_WIDTH, e->text, rep);
    }
    if (o >= n) o = n - 1u;
    while (o > 0 && out[o - 1] == '\n') out[--o] = '\0';
}

void tp_console_frame(void) {
    tp_gamelog_frame();                                /* a finished run of load steps */
    tp_watch_frame();                                  /* the watchers log whether open or not */
    if (tp_key_pressed(TP_KEY_GRAVE, &C.k_toggle)) {
        C.open = !C.open;
        C.scroll = 0;
        if (!C.open) tp_screen_hide(TP_SCREEN_CONSOLE);
    }
    const int tab = tp_key_pressed(TP_KEY_TAB, &C.k_tab), up = tp_key_pressed(TP_KEY_PAGEUP, &C.k_up);
    const int down = tp_key_pressed(TP_KEY_PAGEDOWN, &C.k_down), end = tp_key_pressed(TP_KEY_END, &C.k_end);
    if (!C.open) return;
    if (tab)  { C.filter = (C.filter + 1) % TP_F_COUNT; C.scroll = 0; }
    if (up)   C.scroll += TP_CON_LINES - 2u;
    if (down) C.scroll = C.scroll > TP_CON_LINES - 2u ? C.scroll - (TP_CON_LINES - 2u) : 0u;
    if (end)  C.scroll = 0;
    static char text[4096];
    tp_console_render(text, sizeof text);
    tp_screen_show(TP_SCREEN_CONSOLE, text);
}
