/* tp_log.h - one way to log, with a category per system.
 *
 * Each line goes to stdout as "<prefix>: message" (tools read the prefixes: tphud for
 * tools/hud_audit.py, tplv for tools/tour_summary.py), flushed at once so a crash never
 * loses it, and into a ring of recent lines the console shows. A line repeated straight
 * after itself is counted, not repeated. tp_note() also shows the message on screen. */
#ifndef TP_LOG_H
#define TP_LOG_H

typedef enum {
    TPL_CHAR,      /* tpcr    character swap on foot */
    TPL_SPIN,      /* tpsp    the spin */
    TPL_RIDE,      /* tprd    characters on the race vehicles */
    TPL_HUD,       /* tphud   widescreen HUD */
    TPL_WIDE,      /* tpws    widescreen setting, menus, prompts */
    TPL_LEVEL,     /* tplv    player-model report */
    TPL_INPUT,     /* tpin    research: input logger */
    TPL_HIT,       /* tphit   research: hit detector */
    TPL_FLY,       /* tpfly   FlyCam */
    TPL_DEBUG,     /* tpdebug title menu, warp, developer options */
    TPL_MEM,       /* tpmem   guest memory arenas */
    TPL_RESEARCH,  /* tprs    research snapshots and dumps */
    TPL_GAME,      /* tpgame  the game's own messages: its debug print, puts, printf */
    TPL_SYS,       /* tpsys   messages from Sony's libraries in the game (CD, GPU, card) */
    TPL_GERR,      /* tperr   the game's error reports: message, source file, line */
    TPL_WATCH,     /* tpwatch level changes and load times, game state, regions, disc */
    TPL_CONSOLE,   /* tpcon   the console itself */
    TPL_LEVELSEL,  /* tplvl   Level Select in the pause menu */
    TPL_REPORT,    /* tprep   crash reports: the run's log, the last run's end, the kernel watch */
    TPL_SIXTY,     /* tpsixty smooth motion */
    TPL_COUNT
} tp_log_cat;

#if defined(__GNUC__) || defined(__clang__)
#define TP_PRINTF(f, a) __attribute__((format(printf, f, a)))
#else
#define TP_PRINTF(f, a)
#endif

void tp_log(tp_log_cat cat, const char *fmt, ...) TP_PRINTF(2, 3);
void tp_note(int ms, const char *fmt, ...) TP_PRINTF(2, 3);   /* on screen for ms, and logged (tpdebug) */
/* A detail line: in the run log like any other (tools read them), kept out of the
 * console's everything / game views so the story stays readable. */
void tp_log_detail(tp_log_cat cat, const char *fmt, ...) TP_PRINTF(2, 3);

/* The ring of recent lines, index 0 = newest. */
#define TP_LOG_RING 512
#define TP_LOG_LINE 160
typedef struct {
    tp_log_cat cat;
    unsigned repeat;            /* 1, or how many times this line came in a row */
    int detail;                 /* a detail line: shown only under "the mods" in the console */
    double t;                   /* seconds since the first line was logged */
    char text[TP_LOG_LINE];     /* the message, without the prefix */
} tp_log_entry;
const tp_log_entry *tp_log_at(unsigned index);      /* NULL past the end */
const char *tp_log_recent(unsigned index);          /* "prefix: message"; valid for 4 calls */
const char *tp_log_prefix(tp_log_cat cat);
unsigned long tp_log_changes(void);                 /* grows with every new or repeated line */

#endif
