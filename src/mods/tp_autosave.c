/* tp_autosave.c - see tp_autosave.h.
 * The machine is copied at the framework's next safe point after a level's first playable frame (a few milliseconds)
 * and a thread writes the copy, so no picture waits for the disk. The files are the framework's own save states, with
 * the level's name in a .txt beside each. Loading one goes the way of every save state: its checks, its words. */
#include "tp_autosave.h"
#include "boot_state.h"
#include "input_replay.h"
#include "savestate.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "tp_platform.h"
#include "tp_watch.h"
#include "tp_widescreen.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define KEPT SAVESTATE_AUTO_SLOTS
static struct { long long when; char name[48]; } kept[KEPT];     /* newest first; when 0: none */
static int slot_of[KEPT];                                        /* the framework's slot behind each */
static int listed, wanted = -1;

/* What the thread works on. The game's thread touches it at rest only. */
enum { REST, ASKED, WRITING, WRITTEN };
static atomic_int step = REST;
static struct { uint8_t *data; size_t size; int ok; double ms; char name[48], path[700]; } job;

static double ms_now(void) { return (double)tp_time_now() * 1000.0 / tp_time_freq(); }

static void name_file(const char *state, char *out, size_t cap) {      /* ...auto1.pst: ...auto1.txt */
    snprintf(out, cap, "%s", state);
    char *dot = strrchr(out, '.');
    if (dot) snprintf(dot, cap - (size_t)(dot - out), ".txt");
}

static void list_them(void) {
    listed = 1;
    memset(kept, 0, sizeof kept);
    for (int i = 0; i < KEPT; ++i) {
        char path[700], text[720], name[48] = "";
        const int slot = SAVESTATE_AUTO_SLOT + i;
        int64_t when = 0;
        if (!savestate_slot_exists(slot) || !savestate_slot_mtime(slot, &when) || !savestate_slot_path(slot, path, sizeof path)) continue;
        name_file(path, text, sizeof text);
        FILE *f = tp_fopen(text, "r");
        if (f) { if (fgets(name, sizeof name, f)) name[strcspn(name, "\r\n")] = '\0'; fclose(f); }
        int at = 0;
        while (at < KEPT && kept[at].when >= when) ++at;
        if (at == KEPT) continue;
        memmove(&kept[at + 1], &kept[at], (size_t)(KEPT - 1 - at) * sizeof kept[0]);
        memmove(&slot_of[at + 1], &slot_of[at], (size_t)(KEPT - 1 - at) * sizeof slot_of[0]);
        kept[at].when = when ? when : 1;
        snprintf(kept[at].name, sizeof kept[at].name, "%s", name[0] ? name : "A level");
        slot_of[at] = slot;
    }
}

static int write_job(void *unused) {
    (void)unused;
    char tmp[720], text[720];
    snprintf(tmp, sizeof tmp, "%s.tmp", job.path);
    name_file(job.path, text, sizeof text);
    FILE *f = tp_fopen(tmp, "wb");
    job.ok = f && fwrite(job.data, 1, job.size, f) == job.size;
    if (f && fclose(f) != 0) job.ok = 0;
    job.ok = job.ok && tp_replace_file(tmp, job.path);
    if (!job.ok) tp_remove(tmp);
    else if ((f = tp_fopen(text, "w")) != NULL) { fprintf(f, "%s\n", job.name); fclose(f); }
    atomic_store(&step, WRITTEN);
    return 0;
}

/* At the safe point: the copy, and off to the thread. */
static void copy_machine(const CPUState *cpu, uint32_t bios, uint32_t entry) {
    const double t = ms_now();
    int slot = SAVESTATE_AUTO_SLOT;
    list_them();                                        /* a free slot, else the oldest one's */
    while (slot <= SAVESTATE_LAST_SLOT && savestate_slot_exists(slot)) ++slot;
    if (slot > SAVESTATE_LAST_SLOT) slot = slot_of[KEPT - 1];
    job.data = NULL;
    job.size = 0;
    if (!savestate_slot_path(slot, job.path, sizeof job.path) || !boot_state_save_buffer_raw(cpu, bios, entry, &job.data, &job.size)) {
        tp_log(TPL_WATCH, "autosave: no copy could be made");
        atomic_store(&step, REST);
        return;
    }
    job.ms = ms_now() - t;
    atomic_store(&step, WRITING);
    if (!tp_in_background(write_job, "tp autosave")) write_job(NULL);
}

/* 1 in the frame a level or the hub becomes playable: its data is in, and the game's tick runs on in play. */
static int playable_now(uint32_t *level) {
    static uint32_t tick_last;
    static unsigned loads;
    static int waiting;
    const uint32_t tick = tp_r32(TP_GAME_TICK), ran = tick - tick_last;
    tick_last = tick;
    *level = tp_r32(TP_LEVEL_CUR);
    if (tp_watch_loads() != loads) { loads = tp_watch_loads(); waiting = 1; return 0; }
    if (!waiting || tp_r32(TP_GAME_STATE) != TP_STATE_PLAY || !ran || ran >= 64u) return 0;
    waiting = 0;
    return 1;
}

void tp_autosave_frame(void) {
    uint32_t level;
    const int playable = playable_now(&level);
    if (atomic_load(&step) == WRITTEN) {
        free(job.data);
        job.data = NULL;
        if (job.ok) tp_log(TPL_WATCH, "autosave: %s (%.1f MB, copied in %.1f ms)", job.name, (double)job.size / 1048576.0, job.ms);
        else        tp_log(TPL_WATCH, "autosave: %s could not be written (drive full or folder not writable?)", job.name);
        listed = 0;
        atomic_store(&step, REST);
    }
    if (wanted >= 0) {
        if (atomic_load(&step) == WRITING) return;
        (void)savestate_request_load(wanted);           /* its own words when it doesn't fit */
        wanted = -1;
        return;
    }
    if (!playable || !tp_autosave_get() || g_input_replay_on || atomic_load(&step) != REST) return;
    if (level != TP_SLOT_HUB && (level < TP_SLOT_LEVEL1 || level > TP_SLOT_LEVEL14)) return;
    tp_level_label(level, job.name, sizeof job.name);
    atomic_store(&step, ASKED);
    if (!savestate_request_checkpoint(copy_machine)) atomic_store(&step, REST);
}

int tp_autosave_count(void) {
    int n = 0;
    if (!listed) list_them();
    while (n < KEPT && kept[n].when) ++n;
    return n;
}

int tp_autosave_text(int n, char *out, size_t cap) {
    if (n < 0 || n >= tp_autosave_count()) return 0;
    const time_t when = (time_t)kept[n].when, now = time(NULL);
    const struct tm *t = localtime(&when);
    char clock[24] = "";
    if (t) {
        const int day = t->tm_yday, year = t->tm_year;
        struct tm made = *t;
        t = localtime(&now);
        strftime(clock, sizeof clock, t && t->tm_yday == day && t->tm_year == year ? ", %H:%M" : ", %b %d", &made);
    }
    snprintf(out, cap, "%.*s%s", (int)strcspn(kept[n].name, "("), kept[n].name, clock);
    char *gap = strstr(out, " ,");                      /* "Level 5 (The Legacy 1)" without its second name */
    if (gap) memmove(gap, gap + 1, strlen(gap));
    return 1;
}

void tp_autosave_load(int n) {
    if (n >= 0 && n < tp_autosave_count()) wanted = slot_of[n];
}
