/* test_char.c - Crash on foot, against real snapshots and the real blobs:
 *   - F11 swaps him in on Level 1's coat Jim and Level 3's shirt Jim (model, buffer, slots, attachments);
 *   - F11 again restores every byte of RAM except the restarted animation frame;
 *   - the spin starts on Triangle, hits an enemy in reach once, ends and leaves nothing behind;
 *   - F7 reloads and switching Jims take no more guest memory than activation reserved;
 *   - F11 while a level loads waits until it runs, and never moves the allocator's marks;
 *   - a save state brings back whoever was in when it was made, in this run of the game and in a later one. */
#include "tp_test.h"
#include "tp_char.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_mem.h"
#include "tp_spin.h"
#include <string.h>

#define SNAP_COAT  "research/disc/player_L05_8011CF50.bin"
#define SNAP_SHIRT "research/disc/player_L07_8011DAAC.bin"

static uint8_t before[0x200000];

/* The game's own steps count on: F11 waits for that after every change of level. The counter is put back. */
static void level_runs(void) {
    const uint32_t t = tp_r32(TP_GAME_TICK);
    tp_char_frame(); tp_w32(TP_GAME_TICK, t + 1u); tp_char_frame(); tp_w32(TP_GAME_TICK, t); tp_char_frame();
}

static void tap(tp_key k) { fake_key(k, 1); tp_char_frame(); fake_key(k, 0); tp_char_frame(); }
static void press(tp_key k) { level_runs(); tap(k); }

/* RAM differences, ignoring bytes the test itself or the restart wrote */
static unsigned diff_except(const uint32_t *ignore, unsigned nignore, uint32_t *first) {
    uint32_t addr[64];
    const unsigned n = tt_ram_diff(before, addr, 64);
    unsigned real = 0;
    for (unsigned i = 0; i < n && i < 64u; ++i) {
        int skip = 0;
        for (unsigned k = 0; k < nignore; ++k) if (addr[i] == ignore[k]) skip = 1;
        if (!skip) { if (real < 4u) first[real] = addr[i]; ++real; }
    }
    return n > 64u ? real + (n - 64u) : real;
}

static int swapped_in_checks(const char *who) {
    const tp_char_state *c = tp_char();
    CHECK(c->on, "%s: F11 did not swap Crash in", who);
    if (!c->on) return 0;
    const uint32_t inst = tp_r32(TP_ANIM_INST);
    CHECK(tp_r32(inst + TP_INST_MODEL) == c->model, "%s: instance draws %08X, not his model %08X", who, tp_r32(inst + TP_INST_MODEL), c->model);
    CHECK(tp_r16(inst + TP_INST_NV) == c->nv, "%s: vertex count %u, his is %u", who, tp_r16(inst + TP_INST_NV), c->nv);
    CHECK(tp_r32(TP_ANIM_BUF) == c->buf, "%s: decoded buffer %08X, his is %08X", who, tp_r32(TP_ANIM_BUF), c->buf);
    unsigned jims = 0;
    for (uint32_t s = 0; s < c->nslots; ++s) {
        const uint32_t rec = tp_r32(c->table + 4u * s);
        if (tp_is_ram(rec)) ++jims;                              /* still one of Jim's records */
    }
    CHECK(jims == 0, "%s: %u animation slots still point at Jim's records", who, jims);
    unsigned atts = 0, copies = 0;
    const uint32_t list = tp_r32(TP_PLAYER_ATT_LIST);
    for (unsigned k = 0; k < TP_ATT_MAX && tp_is_ram(list); ++k) {
        const uint32_t ai = tp_r32(list + TP_ATT_ENTRY_SIZE * k);
        if (!tp_is_ram(ai) || !tp_is_model(tp_r32(ai + TP_INST_MODEL))) continue;
        ++atts;
        if (tp_mem_owns(&tp_mem_level, tp_r32(ai + TP_INST_MODEL))) ++copies;
    }
    CHECK(atts >= 1 && copies == atts, "%s: %u of %u attachments draw our copies", who, copies, atts);
    return 1;
}

static void roundtrip(const char *snap, const char *who) {
    if (!fake_load_ram(snap)) return;
    memcpy(before, fake_ram(), sizeof before);
    press(TP_KEY_F11);
    if (!swapped_in_checks(who)) return;
    for (int i = 0; i < 30; ++i) tp_char_frame();               /* the per-frame watch must keep it */
    CHECK(tp_char()->on, "%s: the swap did not survive 30 frames", who);
    press(TP_KEY_F11);
    CHECK(!tp_char()->on, "%s: F11 again did not restore Jim", who);
    const uint32_t ignore[] = { TP_ANIM_FRAME2 };
    uint32_t first[4] = { 0 };
    const unsigned n = diff_except(ignore, 1, first);
    CHECK(n == 0, "%s: %u bytes of RAM differ after restoring Jim (first %08X %08X %08X %08X)", who, n, first[0], first[1], first[2], first[3]);
}

/* The next level comes in: its slot is set, Jim is there, and the allocator stands right where his buffer begins. */
static void while_loading(void) {
    if (!fake_load_ram(SNAP_COAT)) return;
    level_runs();
    const uint32_t buf = tp_r32(TP_ANIM_BUF), bottom_before = 0x800B6224u;
    uint32_t addr[64];
    tp_w32(TP_LEVEL_CUR, tp_r32(TP_LEVEL_CUR) + 1u);
    tp_w32(TP_HEAP_PERM_END, buf); tp_w32(bottom_before, buf - 8u);
    memcpy(before, fake_ram(), sizeof before);
    tap(TP_KEY_F11);
    for (int i = 0; i < 100; ++i) tp_char_frame();
    CHECK(!tp_char()->on, "F11 swapped Crash in while a level was loading");
    CHECK(tt_ram_diff(before, addr, 64) == 0, "F11 while a level was loading changed the game's memory");
    tp_w32(TP_GAME_TICK, 0u); tp_char_frame();
    CHECK(!tp_char()->on, "Crash came in before the level ran");
    tp_w32(TP_GAME_TICK, 1u); tp_char_frame();
    CHECK(tp_char()->on, "F11 pressed while loading did not bring Crash in when the level ran");
    CHECK(tp_r32(TP_HEAP_PERM_END) == buf && tp_r32(bottom_before) == buf - 8u, "the swap moved the allocator's marks (%08X, %08X)", tp_r32(TP_HEAP_PERM_END), tp_r32(bottom_before));
    press(TP_KEY_F11);
    CHECK(!tp_char()->on, "Jim did not come back");
    tp_w32(TP_LEVEL_CUR, tp_r32(TP_LEVEL_CUR) + 1u);               /* pressed twice: a change of mind */
    tap(TP_KEY_F11); tap(TP_KEY_F11); level_runs();
    CHECK(!tp_char()->on, "F11 twice while loading brought Crash in");
}

/* The same level once more (restart, a lost race): its number never changes. From the wish to leave to the first step nothing may move. */
static void same_level_again(void) {
    if (!fake_load_ram(SNAP_COAT)) return;
    press(TP_KEY_F11);
    CHECK(tp_char()->on, "Crash did not come in");
    if (!tp_char()->on) return;
    const uint32_t buf = tp_r32(TP_ANIM_BUF), t = tp_r32(TP_GAME_TICK), bottom_before = 0x800B6224u;
    uint32_t addr[64];
    tp_w32(TP_EXIT_TYPE, 1u);
    for (uint32_t i = 1; i <= 16u; ++i) { tp_w32(TP_GAME_TICK, t + i); tp_char_frame(); tp_char_frame(); }
    CHECK(tp_char()->on, "Crash left before the picture was dark");
    tp_w32(TP_EXIT_TYPE, 0u);                                          /* the game let go of the level; its memory is handed out anew */
    if (!fake_load_ram(SNAP_COAT)) return;
    tp_w32(TP_GAME_TICK, t + 16u); tp_w32(TP_HEAP_PERM_END, buf); tp_w32(bottom_before, buf - 8u);
    memcpy(before, fake_ram(), sizeof before);
    for (int i = 0; i < 4; ++i) tp_char_frame();
    tap(TP_KEY_F11);
    for (int i = 0; i < 100; ++i) tp_char_frame();
    CHECK(tt_ram_diff(before, addr, 64) == 0, "the game's memory changed while the same level loaded again");
    tp_w32(TP_GAME_TICK, t + 17u); tp_char_frame();
    CHECK(tp_char()->on, "F11 pressed while the same level loaded did not bring Crash in when it ran");
    CHECK(tp_r32(TP_HEAP_PERM_END) == buf && tp_r32(bottom_before) == buf - 8u, "the swap moved the allocator's marks");
    press(TP_KEY_F11);
    CHECK(!tp_char()->on, "Jim did not come back");
}

static void spin(void) {
    if (!fake_load_ram(SNAP_SHIRT)) return;
    press(TP_KEY_F11);
    if (!tp_char()->on) return;
    if (!tp_spin_model()) { tt_skip("a spin block in crash_tp_179.bin (blob built without the spin)"); press(TP_KEY_F11); return; }
    memcpy(before, fake_ram(), sizeof before);                  /* compared after the spin, Crash still in */
    unsigned ground = 0;
    while (ground < 128u && !tp_spin_is_ground_slot(ground)) ++ground;
    tp_w8(TP_ANIM_SLOT, (uint8_t)ground);
    tp_w32(TP_GAME_STATE, TP_STATE_PLAY);
    /* an enemy right next to Jim, and the first breakable far away */
    uint32_t enemy = 0;
    for (uint32_t p = tp_r32(TP_ENTITY_HEAD), g = 0; tp_is_ram(p) && g < 512u; p = tp_r32(p + TP_ENT_NEXT), ++g)
        if (p != TP_PLAYER && tp_r32(p + TP_ENT_BRAIN) && !tp_r8(p + TP_ENT_DYING)) { enemy = p; break; }
    const uint32_t far = tp_r32(TP_BREAKABLE_HEAD);
    CHECK(enemy != 0, "no enemy in the snapshot's entity list");
    if (enemy) {
        tp_w16(enemy, (uint16_t)(tp_s16(TP_PLAYER_POS) + 200)); tp_w16(enemy + 2u, (uint16_t)tp_s16(TP_PLAYER_POS + 2u));
        tp_w16(enemy + 4u, (uint16_t)(tp_s16(TP_PLAYER_POS + 4u) + 60));
    }
    const uint16_t far_flags = tp_is_ram(far) ? tp_r16(far + TP_ENT_FLAGS) : 0;
    const uint16_t enemy_flags = enemy ? tp_r16(enemy + TP_ENT_FLAGS) : 0;
    const uint32_t t0 = tp_r32(TP_GAME_TICK);
    tp_w16(TP_PAD_RAW, 0xFFFFu); tp_char_frame();               /* nothing held */
    tp_w16(TP_PAD_RAW, (uint16_t)~TP_BTN_TRIANGLE); tp_char_frame();   /* Triangle */
    CHECK(!tp_spin_active(), "the spin started before its 2-tick check");
    tp_w32(TP_GAME_TICK, t0 + 2u); tp_char_frame();
    CHECK(tp_spin_active(), "Triangle in a ground animation did not start the spin");
    const uint32_t inst = tp_r32(TP_ANIM_INST);
    CHECK(tp_r32(inst + TP_INST_MODEL) == tp_spin_model(), "the spin model is not drawn");
    tp_w32(TP_GAME_TICK, t0 + 3u); tp_char_frame();             /* hits apply from the spin's first playing frame */
    if (enemy) CHECK((tp_r16(enemy + TP_ENT_FLAGS) & tp_spin_action.hit_bits) == tp_spin_action.hit_bits,
                     "the enemy 200 away was not hit (flags %04X)", tp_r16(enemy + TP_ENT_FLAGS));
    if (enemy) tp_w16(enemy + TP_ENT_FLAGS, enemy_flags);       /* as if the game consumed the hit */
    tp_w32(TP_GAME_TICK, t0 + 4u); tp_char_frame();
    if (enemy) CHECK(tp_r16(enemy + TP_ENT_FLAGS) == enemy_flags, "the enemy was hit twice in one spin");
    if (tp_is_ram(far)) CHECK(tp_r16(far + TP_ENT_FLAGS) == far_flags, "a breakable far away was hit");
    tp_w32(TP_GAME_TICK, t0 + 200u); tp_char_frame();
    CHECK(!tp_spin_active(), "the spin did not end");
    CHECK(tp_r32(inst + TP_INST_MODEL) == tp_char()->model, "after the spin the instance draws %08X", tp_r32(inst + TP_INST_MODEL));
    tp_w16(TP_PAD_RAW, 0xFFFFu); tp_char_frame();
    /* undo what the test itself wrote (enemy position, slot, state), then compare */
    uint8_t *ram = fake_ram();
    if (enemy) memcpy(ram + (enemy - 0x80000000u), before + (enemy - 0x80000000u), 6);
    memcpy(ram + (TP_ANIM_SLOT - 0x80000000u), before + (TP_ANIM_SLOT - 0x80000000u), 1);
    memcpy(ram + (TP_GAME_STATE - 0x80000000u), before + (TP_GAME_STATE - 0x80000000u), 4);
    const uint32_t ignore[] = { TP_ANIM_FRAME2, TP_GAME_TICK, TP_GAME_TICK + 1u, TP_GAME_TICK + 2u, TP_GAME_TICK + 3u,
                                TP_PAD_RAW, TP_PAD_RAW + 1u };
    uint32_t first[4] = { 0 };
    const unsigned n = diff_except(ignore, 7, first);
    CHECK(n == 0, "the spin left %u bytes changed (first %08X %08X %08X %08X)", n, first[0], first[1], first[2], first[3]);
    press(TP_KEY_F11);
}

static void reload_and_switch(void) {
    if (!fake_load_ram(SNAP_COAT)) return;
    press(TP_KEY_F11);
    if (!tp_char()->on) return;
    const uint32_t used = tp_mem_blob.used, pool = fake_pool_used();
    for (int i = 0; i < 3; ++i) { press(TP_KEY_F7); }
    CHECK(tp_char()->on, "F7 did not swap Crash back in");
    CHECK(tp_mem_blob.used == used, "F7 grew the blob arena: %u -> %u bytes", used, tp_mem_blob.used);
    CHECK(fake_pool_used() == pool, "F7 took more guest memory: %u -> %u bytes", pool, fake_pool_used());
    press(TP_KEY_F11);
    if (fake_load_ram(SNAP_SHIRT)) {                            /* the other Jim: his blob replaces the first */
        press(TP_KEY_F11);
        CHECK(tp_char()->on && tp_char()->src_nv == 179u, "shirt Jim: blob for %u vertices", tp_char()->src_nv);
        CHECK(fake_pool_used() == pool, "switching Jims took more guest memory: %u -> %u bytes", pool, fake_pool_used());
        press(TP_KEY_F11);
    }
}

/* A save state is the game's memory and ours; what the code itself remembers is not in it. */
static uint8_t st_new[FAKE_STATE_SIZE], st_jim[FAKE_STATE_SIZE], st_crash[FAKE_STATE_SIZE];
static void load_state(const uint8_t *state) { fake_state_load(state); tp_char_state_loaded(); }
static void crash_from_state(const char *what) {
    if (!swapped_in_checks(what)) return;
    CHECK(tp_is_model(tp_char()->model) && tp_spin_model() && tp_is_model(tp_spin_model()), "%s: his model and his spin are not there", what);
    for (int i = 0; i < 30; ++i) tp_char_frame();
    CHECK(tp_char()->on, "%s: he did not stay for 30 frames", what);
    press(TP_KEY_F11);
    CHECK(!tp_char()->on, "%s: F11 did not bring Jim back", what);
    const uint32_t ignore[] = { TP_ANIM_FRAME2 };
    uint32_t first[4] = { 0 };
    const unsigned n = diff_except(ignore, 1, first);
    CHECK(n == 0, "%s: after F11 %u bytes are not Jim's own (first %08X %08X)", what, n, first[0], first[1]);
    press(TP_KEY_F11);                                          /* and once more: the files are still known */
    (void)swapped_in_checks(what);
}
static void save_states(const char *snap, const char *other) {
    if (!fake_load_ram(snap)) return;
    fake_state_save(st_new);
    memset(st_new + 0x200000, 0, FAKE_STATE_SIZE - 0x200000u);  /* the game just started: nothing in our memory */
    load_state(st_new);
    CHECK(!tp_char()->on && !tp_char()->base && !tp_spin_model() && !tp_mem_blob.used, "a state from before our first frame: something of Crash is still taken for loaded");
    tp_char_frame();
    fake_state_save(st_jim);                                    /* Jim, before the first F11 */
    memcpy(before, fake_ram(), sizeof before);
    press(TP_KEY_F11);
    if (!tp_char()->on) { CHECK(0, "F11 did not swap Crash in"); return; }
    fake_state_save(st_crash);                                  /* Crash is in */
    press(TP_KEY_F11);
    load_state(st_crash);
    crash_from_state("made as Crash, loaded as Jim");
    load_state(st_new);                                         /* the game started anew */
    load_state(st_crash);
    crash_from_state("made as Crash, loaded in the next run");
    load_state(st_jim);
    CHECK(!tp_char()->on, "made as Jim, loaded as Crash: still taken for Crash");
    for (int i = 0; i < 3; ++i) tp_char_frame();
    CHECK(memcmp(before, fake_ram(), sizeof before) == 0, "made as Jim, loaded as Crash: something was written into the game's memory");
    press(TP_KEY_F11);
    crash_from_state("made before the first F11, then F11");
    load_state(st_new);
    if (other && fake_load_ram(other)) {                        /* a level with the other Jim, his files loaded; then the state */
        press(TP_KEY_F11); press(TP_KEY_F11);
        load_state(st_crash);
        crash_from_state("made as Crash, loaded in a level with the other Jim");
    }
    press(TP_KEY_F11);
}

/* A damaged state: every word of the notes wrong in turn. Nothing may crash or hang, and F11 still works afterwards. */
static void damaged_states(const char *snap) {
    static uint8_t bad[FAKE_STATE_SIZE];
    static const uint32_t wrong[] = { 0xFFFFFFFFu, 0x7FFFFFFFu, 0x80000000u, 0u, 129u };
    const uint32_t at = 0x200000u + (tp_mem_notebook.base - 0x9F000000u), words = tp_mem_notes_size() / 4u;
    if (!fake_load_ram(snap)) return;
    load_state(st_new); tp_char_frame();
    if (!fake_load_ram(snap)) return;
    press(TP_KEY_F11);
    if (!tp_char()->on) { CHECK(0, "F11 did not swap Crash in"); return; }
    tp_w16(TP_PAD_RAW, (uint16_t)~TP_BTN_TRIANGLE); tp_char_frame(); tp_w32(TP_GAME_TICK, tp_r32(TP_GAME_TICK) + 2u); tp_char_frame();
    fake_state_save(st_crash);                                  /* in the middle of a spin where the snapshot allows one */
    uint32_t mark;
    memcpy(&mark, st_crash + at, 4);
    CHECK(mark == 0x31545054u, "the notes are not where this test looks for them (%08X)", mark);
    for (uint32_t w = 0; w < words; ++w) for (unsigned k = 0; k < sizeof wrong / sizeof wrong[0]; ++k) {
        memcpy(bad, st_crash, sizeof bad);
        memcpy(bad + at + 4u * w, &wrong[k], 4);
        load_state(bad);
        for (int i = 0; i < 2; ++i) tp_char_frame();
        press(TP_KEY_F11); press(TP_KEY_F11);
    }
    load_state(st_crash);
    CHECK(tp_char()->on && tp_is_model(tp_char()->model), "after %u damaged states a good one does not bring Crash back", words * 5u);
    fake_reset();                                               /* damaged addresses were written to: not the plugin's own doing */
    load_state(st_new);
}

void test_char(void) {
    tt_section("memory arenas reserved once");
    tp_char_activate();
    const uint32_t reserved = tp_mem_blob.size + tp_mem_level.size + tp_mem_ride.size + tp_mem_notebook.size;
    CHECK(tp_mem_notes_size() <= tp_mem_notebook.size && !tp_mem_notebook.failed, "the notes need %u bytes of %u", tp_mem_notes_size(), tp_mem_notebook.size);
    { const uint32_t was = tp_mem_notes_size(); tp_char_activate(); CHECK(tp_mem_notes_size() == was, "a second activation notes everything twice"); }
    CHECK(tp_mem_blob.base && tp_mem_level.base && tp_mem_ride.base && tp_mem_notebook.base, "arenas not reserved (pool 1 MB, wanted %u KB)", reserved / 1024u);
    tt_section("Crash on Level 1's coat Jim");
    if (tt_file_exists("build-release/crash_tp.bin")) { roundtrip(SNAP_COAT, "coat Jim"); while_loading(); same_level_again(); } else tt_skip("build-release/crash_tp.bin");
    tt_section("Crash on Level 3's shirt Jim");
    if (tt_file_exists("build-release/crash_tp_179.bin")) roundtrip(SNAP_SHIRT, "shirt Jim"); else tt_skip("build-release/crash_tp_179.bin");
    tt_section("the spin");
    if (tt_file_exists("build-release/crash_tp_179.bin")) spin();
    tt_section("F7 reload and switching Jims don't leak");
    if (tt_file_exists("build-release/crash_tp.bin")) reload_and_switch();
    tt_section("save states and Crash");
    if (tt_file_exists("build-release/crash_tp.bin") && tt_file_exists("build-release/crash_tp_179.bin")) { save_states(SNAP_COAT, SNAP_SHIRT); save_states(SNAP_SHIRT, SNAP_COAT); damaged_states(SNAP_SHIRT); }
    else tt_skip("build-release/crash_tp.bin");
    CHECK(tp_mem_blob.peak <= tp_mem_blob.size && !tp_mem_blob.failed, "blob arena: peak %u of %u, %u failed", tp_mem_blob.peak, tp_mem_blob.size, tp_mem_blob.failed);
    CHECK(!tp_mem_level.failed, "level arena: %u requests failed", tp_mem_level.failed);
    CHECK(fake_stray_writes() == 0, "%u writes outside RAM and our memory", fake_stray_writes());
    fprintf(stderr, "    blob arena peak %u KB of %u, level arena peak %u KB of %u\n",
            tp_mem_blob.peak / 1024u, tp_mem_blob.size / 1024u, tp_mem_level.peak / 1024u, tp_mem_level.size / 1024u);
}
