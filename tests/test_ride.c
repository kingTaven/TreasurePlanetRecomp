/* test_ride.c - Crash on every race vehicle, against the race snapshots:
 *   - F11 finds the rider and builds the copy; the board, sail and boat keep every
 *     vertex of every frame, only Jim's block is replaced;
 *   - the copy fits the ride arena (and shows how much it needs);
 *   - F11 again leaves the game's RAM exactly as it was;
 *   - a save state brings the rider back who was riding when it was made. */
#include "tp_test.h"
#include "tp_char.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_mem.h"
#include "tp_ride.h"
#include <string.h>

static uint8_t before[0x200000];
static void press(tp_key k) {
    const uint32_t t = tp_r32(TP_GAME_TICK);                      /* the level runs (F11 waits for that), then the counter is put back */
    tp_char_frame(); tp_w32(TP_GAME_TICK, t + 1u); tp_char_frame(); tp_w32(TP_GAME_TICK, t); tp_char_frame();
    fake_key(k, 1); tp_char_frame(); fake_key(k, 0); tp_char_frame();
}

static void race(const char *snap, const char *name) {
    if (!fake_load_ram(snap)) return;
    memcpy(before, fake_ram(), sizeof before);
    press(TP_KEY_F11);
    CHECK(tp_ride_on(), "%s: F11 did not put Crash on the rider", name);
    if (!tp_ride_on()) return;
    /* the rider instance: the one whose model now lives in the ride arena */
    uint32_t inst = 0;
    for (uint32_t p = 0x80010000u; p < 0x801FFFE0u && !inst; p += 4u)
        if (tp_mem_owns(&tp_mem_ride, tp_r32(p + TP_INST_MODEL)) && tp_is_ram(tp_r32(p + TP_INST_TABLE))) inst = p;
    CHECK(inst != 0, "%s: no instance draws the rider copy", name);
    if (inst) {
        /* every record copy: frames differ from the game's only inside one vertex block */
        const uint32_t t = tp_r32(inst + TP_INST_TABLE), m = tp_r32(inst + TP_INST_MODEL);
        const uint32_t nv = (tp_r32(m + TP_MODEL_FRAME_BYTES) & 0xFFFFu) / 4u;
        const uint8_t *ram0 = before;
        unsigned frames = 0, bad = 0, lo = 0xFFFFu, hi = 0;
        for (uint32_t i = 0; i < 64u; ++i) {
            const uint32_t r = tp_r32(t + 4u * i);
            if (!tp_mem_owns(&tp_mem_ride, r)) break;
            uint32_t orig;                                      /* the game's record, from the saved RAM */
            memcpy(&orig, ram0 + (t + 4u * i - 0x80000000u), 4);
            for (uint32_t k = 0; k < tp_rec_frames(r); ++k, ++frames) {
                const uint32_t f = tp_r32(r + 4u + 4u * k);
                uint32_t of;
                memcpy(&of, ram0 + (orig + 4u + 4u * k - 0x80000000u), 4);
                for (uint32_t v = 0; v < nv; ++v) {
                    uint32_t ow;
                    memcpy(&ow, ram0 + (of + 4u * v - 0x80000000u), 4);
                    if (tp_r32(f + 4u * v) != ow) { if (v < lo) lo = v; if (v > hi) hi = v; }
                }
            }
        }
        if (lo <= hi && hi - lo + 1u > 260u) ++bad;
        CHECK(frames >= 8u, "%s: only %u frames copied", name, frames);
        CHECK(lo <= hi && !bad, "%s: changed vertices span %u..%u - more than one Jim-sized block", name, lo, hi);
        fprintf(stderr, "    %s: %u frames; vertices %u..%u replaced; copy needs %u KB of %u\n",
                name, frames, lo, hi, tp_mem_ride.used / 1024u, tp_mem_ride.size / 1024u);
    }
    for (int i = 0; i < 10; ++i) tp_char_frame();
    CHECK(tp_ride_on(), "%s: the rider swap did not survive 10 frames", name);
    press(TP_KEY_F11);
    CHECK(!tp_ride_on(), "%s: F11 again did not restore Jim", name);
    uint32_t first[4] = { 0 };
    const unsigned n = tt_ram_diff(before, first, 4);
    CHECK(n == 0, "%s: %u bytes of RAM differ after restoring Jim (first %08X %08X)", name, n, first[0], first[1]);
}

static uint8_t st_new[FAKE_STATE_SIZE], st_jim[FAKE_STATE_SIZE], st_crash[FAKE_STATE_SIZE];
static void load_state(const uint8_t *state) { fake_state_load(state); tp_char_state_loaded(); }
static int rider_is_crash(void) {                                /* an instance draws the copy, and the copy is there */
    for (uint32_t p = 0x80010000u; p < 0x801FFFE0u; p += 4u)
        if (tp_mem_owns(&tp_mem_ride, tp_r32(p + TP_INST_MODEL)) && tp_is_ram(tp_r32(p + TP_INST_TABLE)))
            return tp_r32(tp_r32(p + TP_INST_MODEL)) == TP_MODEL_TAG && tp_mem_owns(&tp_mem_ride, tp_r32(tp_r32(p + TP_INST_TABLE)));
    return 0;
}
static void race_states(const char *snap, const char *name) {
    if (!fake_load_ram(snap)) return;
    fake_state_save(st_new);
    memset(st_new + 0x200000, 0, FAKE_STATE_SIZE - 0x200000u);
    load_state(st_new);
    tp_char_frame();
    fake_state_save(st_jim);
    memcpy(before, fake_ram(), sizeof before);
    press(TP_KEY_F11);
    if (!tp_ride_on()) { CHECK(0, "%s: F11 did not put Crash on the rider", name); return; }
    fake_state_save(st_crash);
    for (int again = 0; again < 2; ++again) {                    /* loaded as Jim, then in the game's next run */
        if (again) load_state(st_new); else press(TP_KEY_F11);
        load_state(st_crash);
        for (int i = 0; i < 10; ++i) tp_char_frame();
        CHECK(tp_ride_on() && rider_is_crash(), "%s: a state made as Crash%s: he does not ride", name, again ? ", in the next run" : "");
        press(TP_KEY_F11);
        CHECK(!tp_ride_on() && memcmp(before, fake_ram(), sizeof before) == 0, "%s: a state made as Crash%s: F11 does not give Jim back", name, again ? ", in the next run" : "");
    }
    press(TP_KEY_F11);
    load_state(st_jim);
    for (int i = 0; i < 10; ++i) tp_char_frame();
    CHECK(!tp_ride_on() && memcmp(before, fake_ram(), sizeof before) == 0, "%s: a state made as Jim: the game's memory was changed", name);
    press(TP_KEY_F11);
    CHECK(tp_ride_on() && rider_is_crash(), "%s: a state made as Jim, then F11: Crash does not ride", name);
    press(TP_KEY_F11);
}

void test_ride(void) {
    tt_section("Crash on the race vehicles");
    if (!tt_file_exists("build-release/crash_ride.bin")) { tt_skip("build-release/crash_ride.bin"); return; }
    race("research/disc/race/race_L09.bin", "Level 9 (sail surfer)");
    race("research/disc/race/race_L10.bin", "Level 10 (longboat)");
    race("research/disc/race/race_L11.bin", "Level 11 (coat Jim surfer)");
    race("research/disc/race/race_L14.bin", "Level 14 (surfer)");
    race("research/disc/race/race_D2.bin",  "Demo 2");
    tt_section("save states in the races");
    race_states("research/disc/race/race_L09.bin", "Level 9");
    race_states("research/disc/race/race_L10.bin", "Level 10");
    race_states("research/disc/race/race_L14.bin", "Level 14");
    CHECK(tp_mem_ride.peak <= tp_mem_ride.size && !tp_mem_ride.failed, "ride arena: peak %u of %u, %u failed", tp_mem_ride.peak, tp_mem_ride.size, tp_mem_ride.failed);
}
