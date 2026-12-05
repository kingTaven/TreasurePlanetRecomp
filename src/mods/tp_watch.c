/* tp_watch.c - see tp_watch.h.
 *
 * Load time: from the frame the level slot changes to the first frame, once the new level's
 * data is in, that the game's logic runs (TP_GAME_TICK steps on) in normal play
 * (TP_STATE_PLAY). The state alone can't tell: the level start sets play itself (0x8001B348)
 * before the level runs, so it reads play from the title right through a load, and a level
 * that never leaves play (a custom level) was "playable" only at its first aim. A load holds
 * the tick still and the new level starts it again from 0; neither counts. "Data loaded": from
 * the first file the level opens (after its intro movie, timed separately) to the game
 * saying the files are in, with the disc interrupts the load took (tp_gamelog.c marks). Disc: the drive's interrupts
 * (sector reads, plus the commands around them), per second in the console header. The
 * drive is rarely idle for long (music streams from it), so stretches of activity say
 * little; the count per level load does. */
#include "tp_watch.h"
#include "tp_customlevels.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_platform.h"
#include <stdio.h>
#include <string.h>

static const char *const tp_level_names[14] = {     /* slots 5-18: the game's names (0x800F0EFC), 1/2 for the two parts */
    "Montressor 1", "Montressor 2", "Spaceport 1", "Spaceport 2", "The Legacy 1", "The Legacy 2",
    "Treasure Planet 1", "Treasure Planet 2", "Spaceport Race", "Legacy Race", "Montressor Race",
    "Scroop Boss", "Silver Boss", "Treasure Planet Race",
};

/* A slot's name as things stand now: the custom-level code decides what a host slot holds. */
static const char *tp_level_label_now(uint32_t slot, char *buf, size_t n) {
    if (slot == TP_SLOT_TITLE)                                  snprintf(buf, n, "Title");
    else if (slot == TP_SLOT_HUB)                               snprintf(buf, n, "Hub");
    else if (tp_custom_active(slot))                            snprintf(buf, n, "%s", tp_custom_active(slot));
    else if (slot >= TP_SLOT_DEMO1 && slot < TP_SLOT_LEVEL1)    snprintf(buf, n, "Demo %u", slot - 1u);
    else if (slot >= TP_SLOT_LEVEL1 && slot <= TP_SLOT_LEVEL14) snprintf(buf, n, "Level %u (%s)", slot - 4u, tp_level_names[slot - TP_SLOT_LEVEL1]);
    else if (slot == TP_SLOT_CREDITS)                           snprintf(buf, n, "Credits");
    else if (slot == TP_SLOT_NONE)                              snprintf(buf, n, "boot");
    else                                                        snprintf(buf, n, "slot %d", (int)(int32_t)slot);
    return buf;
}

/* The level tracker. A custom level's host slot gets its own record back in the vblank the
 * level is left (tp_custom_frame), before the reports about that level run (the render
 * peaks, tpwatch's heap and level lines), so a name worked out then was the stock slot's
 * ("Demo 3"). The tracker is the first standard vblank tp_plugin.c registers, so it runs
 * before all of them: it keeps the current level's name up to date while it is current and,
 * when the slot changes, keeps the name of the level just left. tp_level_label answers from
 * it for that level; the current one is always named as things stand. */
static struct { int primed, left; uint32_t cur, prev; char cur_label[48], prev_label[48]; } LT;

void tp_level_track(void) {
    const uint32_t slot = tp_r32(TP_LEVEL_CUR);
    if (LT.primed && slot != LT.cur) {
        LT.prev = LT.cur;
        memcpy(LT.prev_label, LT.cur_label, sizeof LT.prev_label);
        LT.left = 1;
    }
    LT.primed = 1;
    LT.cur = slot;
    tp_level_label_now(slot, LT.cur_label, sizeof LT.cur_label);
}

const char *tp_level_label(uint32_t slot, char *buf, size_t n) {
    if (LT.left && slot == LT.prev && slot != tp_r32(TP_LEVEL_CUR)) {
        snprintf(buf, n, "%s", LT.prev_label);
        return buf;
    }
    return tp_level_label_now(slot, buf, n);
}

const char *tp_state_name(uint32_t state) {
    switch (state) {
    case TP_STATE_FLYCAM: return "FlyCam";
    case TP_STATE_PROMPT: return "prompt";
    case TP_STATE_PLAY:   return "play";
    case TP_STATE_AIM:    return "aim";
    case TP_STATE_TALK:   return "talk";
    default:              return "";
    }
}

static struct {
    int primed;
    uint32_t level, state, region;
    double t, load_start;
    int waiting_play, data_logged;
    unsigned load_disc;                      /* disc interrupts since its files started loading */
    int files_seen, movie_seen;              /* for this level */
    double files_start, movie_start, movie_len;
    char movie[40];
    unsigned state_changes, state_hushed;    /* changes this second; beyond 8 they are counted */
    double state_window;
    int busy;                                /* disc: active in the last second */
    double busy_last;
    unsigned rate_events;
    double rate_window, disc_rate;
    uint32_t tick0;                          /* game speed */
    uint32_t tick_last;                      /* the game's tick in the last frame (playable) */
    double tick_window, game_fps;
    int heap_seen;                           /* the game's heap */
    uint32_t heap_free, heap_low;
} W;

/* ---- the developers' options and their button codes -------------------------------- */
#define TP_OPTS_MAX 16
static struct { uint32_t entry, value; char name[32]; } O[TP_OPTS_MAX];
static unsigned O_n;
static int O_listed;                         /* listed during this visit to the title screen */

static const char *const tp_btn[16] = {
    "Select", "L3", "R3", "Start", "Up", "Right", "Down", "Left",
    "L2", "R2", "L1", "R1", "Triangle", "Circle", "Cross", "Square",
};

/* The list's entries, in order: from the Invulnerability handle back to the first. */
static unsigned tp_opts_find(uint32_t *out) {
    uint32_t e = tp_r32(TP_OPT_INVULN);
    if (!tp_is_ram(e)) return 0;
    for (int k = 0; k < 32; ++k) {
        const uint32_t p = tp_r32(e + TP_OPTE_PREV);
        if (!tp_is_ram(p) || p == e) break;
        e = p;
    }
    unsigned n = 0;
    while (tp_is_ram(e) && n < TP_OPTS_MAX) {
        for (unsigned k = 0; k < n; ++k) if (out[k] == e) return n;     /* a loop: stop */
        out[n++] = e;
        e = tp_r32(e + TP_OPTE_NEXT);
    }
    return n;
}

static void tp_opt_code(uint32_t code, char *out, size_t n) {
    size_t o = 0;
    out[0] = '\0';
    for (unsigned w = 0; w < 8u && tp_is_ram(code + 4u * w); ++w) {
        const uint32_t v = tp_r32(code + 4u * w);
        if (!v) break;
        for (unsigned h = 0; h < 2u; ++h) {
            const unsigned m = (v >> (16u * h)) & 0xFFFFu;
            for (unsigned b = 0, first = 1; b < 16u; ++b)
                if (m >> b & 1u) {
                    const int r = snprintf(out + o, n - o, "%s%s", first ? (o ? ", " : "") : "+", tp_btn[b]);
                    if (r > 0 && (size_t)r < n - o) o += (size_t)r;
                    first = 0;
                }
        }
    }
}

static int tp_opt_name(uint32_t entry, char *out, size_t n) {
    const int len = tp_guest_string(tp_r32(entry + TP_OPTE_NAME), out, (unsigned)n);
    if (len < 2) return 0;
    for (int i = 0; i < len; ++i) if (out[i] < 32 || out[i] > 126) return 0;
    return 1;
}

static void tp_watch_options(uint32_t level) {
    uint32_t e[TP_OPTS_MAX];
    const unsigned n = tp_opts_find(e);
    if (level != TP_SLOT_TITLE) O_listed = 0;
    if (n != O_n) {                                      /* found (or changed): start over */
        O_n = n;
        for (unsigned k = 0; k < n; ++k) { O[k].entry = e[k]; O[k].value = tp_r32(e[k] + TP_OPT_VALUE); snprintf(O[k].name, sizeof O[k].name, "option %u", k + 1u); }
    }
    if (level == TP_SLOT_TITLE && !O_listed && n) {
        char names[TP_OPTS_MAX][32];
        unsigned readable = 0;
        for (unsigned k = 0; k < n; ++k) readable += (unsigned)tp_opt_name(e[k], names[k], sizeof names[k]);
        if (readable == n) {                             /* the title screen's code is in: names read */
            O_listed = 1;
            tp_log(TPL_WATCH, "developer options (codes for the main menu):");
            for (unsigned k = 0; k < n; ++k) {
                char code[200];
                memcpy(O[k].name, names[k], sizeof O[k].name);   /* same size, NUL-terminated */
                tp_opt_code(tp_r32(e[k] + TP_OPTE_CODE), code, sizeof code);
                tp_log(TPL_WATCH, "  %-14s %-3s  %s", names[k], tp_r32(e[k] + TP_OPT_VALUE) ? "on" : "off", code);
            }
        }
    }
    for (unsigned k = 0; k < O_n; ++k) {
        const uint32_t v = tp_r32(O[k].entry + TP_OPT_VALUE);
        if (v != O[k].value) {
            tp_log(TPL_WATCH, "cheat: %s %s", O[k].name, v == 1u ? "on" : v == 0u ? "off" : "changed");
            O[k].value = v;
        }
    }
}

static void tp_state_text(uint32_t s, char *out, size_t n) {
    const char *name = tp_state_name(s);
    if (name[0]) snprintf(out, n, "%u (%s)", s, name); else snprintf(out, n, "%u", s);
}

static uint64_t tp_watch_t0 = 0;
static double tp_watch_now(void) {
    const uint64_t now = tp_time_now();
    if (!tp_watch_t0) tp_watch_t0 = now;
    return (double)(now - tp_watch_t0) / tp_time_freq();
}

/* Called by tp_gamelog.c when the game prints "Executing LVLLOAD_ProcessLoadedData": its
 * files are in, the level's data is being set up. Once per level change. */
void tp_watch_data_loaded(void) {
    if (!W.primed || W.data_logged || W.level == TP_SLOT_NONE) return;
    W.data_logged = 1;
    char a[48], movie[96] = "";
    const double from = W.files_seen ? W.files_start : W.load_start;
    if (W.movie_seen && W.files_seen) snprintf(movie, sizeof movie, ", after the movie %s (%.1f s)", W.movie, W.movie_len);
    tp_log(TPL_WATCH, "level: %s data loaded in %.1f s (%u disc interrupts)%s",
           tp_level_label(W.level, a, sizeof a), tp_watch_now() - from, W.load_disc, movie);
}

/* "Opening wad": the first one after a level change starts its load (after any movie). */
void tp_watch_load_started(void) {
    if (!W.primed || W.files_seen || W.data_logged) return;
    W.files_seen = 1;
    W.files_start = tp_watch_now();
    W.load_disc = 0;                                     /* count the load's own reads */
    if (W.movie_seen) W.movie_len = W.files_start - W.movie_start;
}

/* "Playing \MOVIES\SEQ01.STR;1": a level's intro movie. */
void tp_watch_movie(const char *name) {
    if (!W.primed || W.files_seen) return;
    W.movie_seen = 1;
    W.movie_start = tp_watch_now();
    const char *base = strrchr(name, '\\');
    snprintf(W.movie, sizeof W.movie, "%s", base ? base + 1 : name);
    char *semi = strchr(W.movie, ';');
    if (semi) *semi = '\0';
}

void tp_watch_frame(void) {
    W.t = tp_watch_now();
    const uint32_t level = tp_r32(TP_LEVEL_CUR), state = tp_r32(TP_GAME_STATE), region = tp_r32(TP_REGION);
    const uint32_t tick = tp_r32(TP_GAME_TICK);
    char a[48], b[48];
    if (!W.primed) {
        W.primed = 1; W.level = level; W.state = state; W.region = region;
        W.state_window = W.rate_window = W.tick_window = W.t; W.tick0 = W.tick_last = tick;
        tp_state_text(state, b, sizeof b);
        tp_log(TPL_WATCH, "watching: %s, state %s, region %d", tp_level_label(level, a, sizeof a), b, (int)(int32_t)region);
        return;
    }
    const uint32_t perm = tp_r32(TP_HEAP_PERM_END), temp = tp_r32(TP_HEAP_TEMP_START);
    if (tp_is_ram(perm) && tp_is_ram(temp) && temp >= perm) {
        W.heap_free = temp - perm;
        if (!W.heap_seen || W.heap_free < W.heap_low) W.heap_low = W.heap_free;
        W.heap_seen = 1;
    }
    if (level != W.level) {
        char from[48];
        if (W.heap_seen && W.level != TP_SLOT_NONE)
            tp_log(TPL_WATCH, "level: %s ran with as little as %u bytes of heap free", tp_level_label(W.level, from, sizeof from), W.heap_low);
        W.heap_seen = 0;
        tp_log(TPL_WATCH, "level: %s -> %s (slot %d)", tp_level_label(W.level, from, sizeof from), tp_level_label(level, a, sizeof a), (int)(int32_t)level);
        W.level = level; W.load_start = W.t; W.load_disc = 0; W.data_logged = 0;
        W.files_seen = W.movie_seen = 0; W.movie[0] = '\0';
        W.waiting_play = level != TP_SLOT_TITLE && level != TP_SLOT_NONE;   /* the title has no "playable" */
    }
    if (state != W.state) {
        if (W.t - W.state_window >= 1.0) {
            if (W.state_hushed) { tp_state_text(state, b, sizeof b); tp_log(TPL_WATCH, "state: %u more changes in a second, now %s", W.state_hushed, b); }
            W.state_window = W.t; W.state_changes = 0; W.state_hushed = 0;
        }
        if (++W.state_changes <= 8u) {
            tp_state_text(W.state, a, sizeof a); tp_state_text(state, b, sizeof b);
            tp_log(TPL_WATCH, "state %s -> %s", a, b);
        } else ++W.state_hushed;
        W.state = state;
    }
    /* playable (above): every frame, once the data is in, the first step of the tick in play */
    const uint32_t step = tick - W.tick_last;
    if (W.waiting_play && W.data_logged && state == TP_STATE_PLAY && step >= 1u && step < 64u) {
        W.waiting_play = 0;
        tp_log(TPL_WATCH, "level: %s playable after %.1f s", tp_level_label(level, a, sizeof a), W.t - W.load_start);
    }
    W.tick_last = tick;
    tp_watch_options(level);
    if (region != W.region) {
        tp_log(TPL_WATCH, "region switch %d -> %d", (int)(int32_t)W.region, (int)(int32_t)region);
        W.region = region;
    }
    /* disc: interrupts per second for the header, and per level load */
    const unsigned ev = tp_disc_events();
    W.rate_events += ev;
    W.load_disc += ev;
    if (ev) { W.busy = 1; W.busy_last = W.t; }
    else if (W.busy && W.t - W.busy_last > 1.0) W.busy = 0;
    if (W.t - W.rate_window >= 1.0) { W.disc_rate = W.rate_events / (W.t - W.rate_window); W.rate_events = 0; W.rate_window = W.t; }
    /* game speed: the game's own tick counter over a second */
    if (W.t - W.tick_window >= 1.0) {
        const uint32_t tick = tp_r32(TP_GAME_TICK);
        W.game_fps = (double)(uint32_t)(tick - W.tick0) / (W.t - W.tick_window);
        W.tick0 = tick; W.tick_window = W.t;
    }
}

void tp_watch_status(char *out, size_t n) {
    char lvl[48], st[48], disc[40], heap[32];
    tp_state_text(W.state, st, sizeof st);
    if (!tp_disc_known()) snprintf(disc, sizeof disc, "n/a");
    else if (W.busy)      snprintf(disc, sizeof disc, "busy %.0f/s", W.disc_rate);
    else                  snprintf(disc, sizeof disc, "idle");
    if (W.heap_seen) snprintf(heap, sizeof heap, "%.1f KB", W.heap_free / 1024.0); else snprintf(heap, sizeof heap, "?");
    snprintf(out, n, "%s | state %s | region %d | pos %d %d %d | game %.0f fps | heap %s free | disc %s",
             tp_level_label(W.level, lvl, sizeof lvl), st, (int)(int32_t)W.region,
             tp_s16(TP_PLAYER_POS), tp_s16(TP_PLAYER_POS + 2u), tp_s16(TP_PLAYER_POS + 4u), W.game_fps, heap, disc);
}
