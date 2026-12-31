/* test_autosave.c - the start of every level kept by itself (tp_autosave.c): when a copy is made and when not, which of
 * the three files it takes, what the settings menu lists, and the way back. The save states are
 * small files beside the test, whose times the test sets. */
#include "tp_test.h"
#include "boot_state.h"
#include "input_replay.h"
#include "savestate.h"
#include "tp_autosave.h"
#include "tp_game.h"
#include "tp_watch.h"
#include "tp_widescreen.h"
#include <stdlib.h>
#include <string.h>

/* The framework's part, faked here: its headers bring the whole cpu_state.h, which the other tests replace. */
int g_input_replay_on;
static savestate_checkpoint_fn fake_checkpoint;                     /* what waits for the safe point */
static int fake_state_asked = -1, fake_state_broken;                /* the slot last asked for; no copy can be made */
static int64_t fake_state_time[SAVESTATE_LAST_SLOT + 1];     /* each file's time */
static int fake_state_named;                                 /* the slot whose path was asked for last */
int savestate_request_checkpoint(savestate_checkpoint_fn fn) { if (!fn || fake_checkpoint) return 0; fake_checkpoint = fn; return 1; }
int savestate_slot_path(int slot, char *out, size_t cap) { fake_state_named = slot; return snprintf(out, cap, "%sfake_auto%d.pst", tp_exe_dir(), slot - SAVESTATE_AUTO_SLOT + 1) > 0; }
int savestate_slot_exists(int slot) { char p[1100]; long long t, n = 0; return savestate_slot_path(slot, p, sizeof p) && tp_file_info(p, &t, &n) && n > 0; }
int savestate_slot_mtime(int slot, int64_t *out) { *out = fake_state_time[slot]; return 1; }
int savestate_request_load(int slot) { fake_state_asked = slot; return 1; }
int boot_state_save_buffer_raw(const CPUState *cpu, uint32_t bios, uint32_t entry, uint8_t **data, size_t *n) {
    (void)cpu; (void)bios; (void)entry;
    if (fake_state_broken || !(*data = malloc(4))) return 0;
    memcpy(*data, "TEST", 4);
    *n = 4;
    return 1;
}
static void w32(uint32_t a, uint32_t v) { memcpy(fake_ram() + (a - 0x80000000u), &v, 4); }

static uint32_t tick;
static void screens(uint32_t level, uint32_t state, int n) {
    w32(TP_LEVEL_CUR, level);
    w32(TP_GAME_STATE, state);
    while (n--) { w32(TP_GAME_TICK, ++tick); tp_autosave_frame(); }
}
/* A level is loaded and starts; 1 if a copy was asked for. The safe point comes, the copy is written. */
static int play(uint32_t level, int64_t now) {
    CPUState cpu;
    memset(&cpu, 0, sizeof cpu);
    screens(level, TP_STATE_PLAY, 3);                   /* on its way: play is set before the data is in */
    if (fake_checkpoint) return -1;
    tp_watch_data_loaded();
    screens(level, TP_STATE_TALK, 5);
    if (fake_checkpoint) return -2;                     /* the opening talk isn't play yet */
    screens(level, TP_STATE_PLAY, 3);
    if (!fake_checkpoint) return 0;
    const savestate_checkpoint_fn copy = fake_checkpoint;
    fake_checkpoint = NULL;
    copy(&cpu, 1, 2);
    if (!fake_state_broken) fake_state_time[fake_state_named] = now;    /* the slot it wrote to */
    screens(level, TP_STATE_PLAY, 2);
    return 1;
}
static int row(int n, const char *start) { char t[64]; return tp_autosave_text(n, t, sizeof t) && !strncmp(t, start, strlen(start)); }

void test_autosave(void) {
    char path[1100];
    tt_section("autosave");
    fake_reset();
    for (int s = SAVESTATE_AUTO_SLOT; s <= SAVESTATE_LAST_SLOT; ++s) { savestate_slot_path(s, path, sizeof path); tp_remove(path); }
    tick = 100;
    CHECK(tp_autosave_get() == 1, "on, unless the player switches it off");
    screens(TP_SLOT_TITLE, TP_STATE_PLAY, 5);
    CHECK(tp_autosave_count() == 0 && !row(0, ""), "nothing kept yet");
    CHECK(play(TP_SLOT_TITLE, 1000) == 0, "the title is no level");
    CHECK(play(TP_SLOT_DEMO1, 1000) == 0, "nor is a demo");
    CHECK(play(TP_SLOT_LEVEL1, 1000) == 1 && tp_autosave_count() == 1 && row(0, "Level 1, "), "Level 1's start is kept, by its short name");
    screens(TP_SLOT_LEVEL1, TP_STATE_PLAY, 50);
    CHECK(!fake_checkpoint, "once a level, not again while it is played");
    CHECK(play(TP_SLOT_HUB, 1001) == 1 && play(TP_SLOT_LEVEL1 + 1u, 1002) == 1 && tp_autosave_count() == 3, "the hub and the next level");
    CHECK(row(0, "Level 2, ") && row(1, "Hub, ") && row(2, "Level 1, "), "the newest first");
    CHECK(play(TP_SLOT_LEVEL1 + 2u, 1003) == 1 && tp_autosave_count() == 3 && row(0, "Level 3, ") && row(2, "Hub, "), "a fourth takes the oldest one's place");
    tp_autosave_load(1);
    CHECK(fake_state_asked < 0, "going back waits for the game to run on");
    screens(TP_SLOT_LEVEL1 + 2u, TP_STATE_PLAY, 1);
    CHECK(fake_state_asked == SAVESTATE_LAST_SLOT, "...and asks for the second newest's slot (%d)", fake_state_asked);
    tp_autosave_load(3);
    fake_state_asked = -1;
    screens(TP_SLOT_LEVEL1 + 2u, TP_STATE_PLAY, 2);
    CHECK(fake_state_asked < 0, "there is no fourth");
    CHECK(tp_autosave_put(0) && play(TP_SLOT_LEVEL14, 1004) == 0 && row(0, "Level 3, "), "switched off: nothing new, the old ones stay");
    CHECK(tp_autosave_put(1) && play(TP_SLOT_LEVEL14, 1005) == 1 && row(0, "Level 14, "), "and on again");
    g_input_replay_on = 1;
    CHECK(play(TP_SLOT_LEVEL1, 1006) == 0, "not while a replay is recorded or played");
    g_input_replay_on = 0;
    fake_state_broken = 1;
    CHECK(play(TP_SLOT_LEVEL1, 1007) == 1 && row(0, "Level 14, ") && tp_autosave_count() == 3, "no copy to be had: the others stay");
    fake_state_broken = 0;
    CHECK(play(TP_SLOT_LEVEL1, 1008) == 1 && row(0, "Level 1, "), "...and the next level is kept again");
    for (int s = SAVESTATE_AUTO_SLOT; s <= SAVESTATE_LAST_SLOT; ++s) { savestate_slot_path(s, path, sizeof path); tp_remove(path); }
}
