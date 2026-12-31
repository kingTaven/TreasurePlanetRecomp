/* test_things.c - a custom level's crates, doors and robots (tp_gool.c), its sounds and songs (tp_tunes.c) and pictures that are
 * loaded when they come into view (tp_pictures.c). The file's block is made here, as tools/levels/tp_crashthings.py writes it:
 * seven zones in a row with a thing in each, two programs of a few words, two sounds, two songs. Things run while their zone is
 * near, answer events, make others and tell the player; a saved world goes on like the one it was saved from; a damaged block is
 * refused or does no harm. A note has the pitch, the loudness and the time it is written with; a sound gets quieter with the square
 * of its distance; pauses and deaths are quiet. More pictures than there is room for: the new one takes the place of the oldest. */
#include "tp_test.h"
#include "tp_game.h"
#include "tp_gool.h"
#include "tp_guest.h"
#include "tp_pictures.h"
#include "tp_tunes.h"
#include <stdlib.h>
#include <string.h>

/* ---- the framework's extra voices ---- */
typedef struct { uint32_t bank; uint16_t regs[8]; int plays, on; } voice;
static voice    fv[24];
static uint32_t fv_bytes, fv_claimed, fv_strangers;
int psx_mod_spu_sample_bank(uint32_t bank, const void *adpcm, uint32_t bytes) { (void)adpcm; fv_bytes = bytes; return bank == 2u; }     /* bank 1 is somebody else's */
uint32_t psx_mod_spu_sample_bank_epoch(void) { return 1u; }
uint32_t psx_mod_spu_private_voice_active(void) { uint32_t m = 0; for (int i = 0; i < 24; ++i) m |= (uint32_t)fv[i].on << i; return m; }
int psx_mod_spu_private_voice_claim(uint64_t owner, uint32_t mask) { (void)owner; fv_claimed = mask; return 1; }
int psx_mod_spu_private_voice_release(uint64_t owner, uint32_t mask) { (void)owner; fv_claimed &= ~mask; return 1; }
int psx_mod_spu_private_voice_play_owned(uint64_t owner, unsigned slot, uint32_t bank, const uint16_t regs[8], unsigned mode) {
    (void)owner; (void)mode;
    if (slot > 23u || !(fv_claimed >> slot & 1u)) { ++fv_strangers; return 0; }
    fv[slot].bank = bank; memcpy(fv[slot].regs, regs, 16); ++fv[slot].plays; fv[slot].on = 1;
    return 1;
}
int psx_mod_spu_private_voice_stop_owned(uint64_t owner, uint32_t mask) { (void)owner; for (int i = 0; i < 24; ++i) if (mask >> i & 1u) fv[i].on = 0; return 1; }
int psx_mod_spu_private_voice_volume_owned(uint64_t owner, unsigned slot, uint16_t left, uint16_t right) { (void)owner; fv[slot].regs[0] = left; fv[slot].regs[1] = right; return 1; }

/* ---- the block ---- */
#define ZONES 7
enum { PROGRAMS, WORDS, HALVES, STATES, PICTURES, FRAMES, POINTS, MODELS, POLYGONS, SPRITES, PARTS, ZONE, THINGS, PLACES, BESIDE, SOUNDS, SAMPLES, VOICES, NOTES, SECTIONS };
static uint32_t block[4096], used;
static uint8_t  samples[2 * 64 + 32], vab[2080 + 1024];
static void section(int k, const void *data, uint32_t count, uint32_t each) {
    block[11 + 2 * k] = used; block[12 + 2 * k] = count;
    if (count) memcpy((uint8_t *)block + used, data, (size_t)count * each);
    used += (count * each + 3u) & ~3u;
    block[2] = used;
}
#define OP(op, a, b) ((uint32_t)(op) << 24 | (uint32_t)(a) << 12 | (uint32_t)(b))
#define REG(n) (0xE00u + (n))
#define NUM(n) (0x800u | ((unsigned)(n) & 0x1FFu))           /* n << 8 */
#define POP    0xE1Fu
#define NONE   0xBE0u
#define SHOW   (0x83u << 24 | 3u << 22 | 1u << 16)           /* picture 0, one step long */
#define BACK(n) (0x82u << 24 | (0u - (n) & 0x3FFu))
#define M0 64

static void make_block(void) {
    static const uint32_t words[] = {
        /* 0: counts its steps */            OP(0x00, NUM(1), REG(M0)), OP(0x11, POP, REG(M0)), SHOW, BACK(4),
        /* 4: tells the player 42, one */    OP(0x16, NONE, NUM(1)), 0x87u << 24 | 5u << 21 | 1u << 18 | NUM(42), SHOW, BACK(2),
        /* 8: makes one of type 9 */         0x8Au << 24 | 9u << 12 | 1u, SHOW, BACK(2),
        /* 11: type 9 is gone after three */ SHOW, SHOW, SHOW, 0x82u << 24 | 2u << 22,
        /* 15: the pool */                   0u };
    static uint16_t halves[93];                               /* two programs' events and the state each begins in; a list of pictures */
    static const go_state states[] = { { 1, 0, 0, 0x3FFF, 0x3FFF, 0 }, { 1, 0, 0, 0x3FFF, 0x3FFF, 4 }, { 1, 0, 0, 0x3FFF, 0x3FFF, 8 }, { 1, 0, 0, 0x3FFF, 0x3FFF, 0 } };
    static const go_picture pictures[] = { { 2, 1, 0, 0 } };
    static const go_sprite sprites[] = { { 0, { 128, 128, 128, 0 } } };
    static go_zone zone[ZONES]; static go_thing thing[ZONES]; static go_place place[ZONES]; static uint16_t beside[2 * ZONES];
    static const go_sound sounds[] = { { 0, 64 }, { 64, 64 }, { 128, 32 } };
    go_program program[2] = { { 7, 0x300, 70, 45, 0, 11, 15, 1, 0, 46, 0, 3, 92, 1, { 0, 0 } }, { 9, 0x300, 70, 45, 11, 4, 15, 1, 46, 46, 3, 1, 92, 1, { 0, 0 } } };
    static const uint8_t notes[] = { 'p', 'Q', 'E', 'S', 0, 0,
        0, 0, 1, 0xE0, 0x07, 0xA1, 0x20, 4, 2, 0, 0, 0, 17,  0, 0x90, 60, 100, 48, 60, 0, 0, 72, 100, 48, 0x80, 72, 0, 0, 0xFF, 0x2F,      /* 480 a beat, half a second each: 16 a frame */
        0, 1, 1, 0xE0, 0x07, 0xA1, 0x20, 4, 2, 0, 0, 0, 10,  0, 0x90, 48, 127, 96, 48, 0, 0, 0xFF, 0x2F };
    uint32_t n = 0;
    memset(block, 0, sizeof block);
    memcpy(block, "TPTH", 4); block[1] = 1; ((float *)block)[9] = 1.0f; block[10] = 3;
    used = 44 + SECTIONS * 8;
    for (int i = 0; i < 92; ++i) halves[i] = 0xFF;
    halves[3] = 1; halves[4] = 2; halves[45] = 0;             /* event 3: state 1; 4: state 2; it begins in state 0 */
    halves[91] = 0; halves[92] = 0;
    for (int z = 0; z < ZONES; ++z) {
        zone[z] = (go_zone){ { 10000 * z, 0, 0 }, { 10000, 5000, 10000 }, 0, 0, (uint32_t)z, 1, n, 0, { { 0 } } };
        if (z) { beside[n++] = (uint16_t)(z - 1); ++zone[z].besides; }
        if (z < ZONES - 1) { beside[n++] = (uint16_t)(z + 1); ++zone[z].besides; }
        thing[z] = (go_thing){ (uint32_t)z, 0, (uint16_t)(z + 1), 1, { 0 }, 7, 0, 3, 0, (uint16_t)z, 0 };
        place[z] = (go_place){ { 10000 * z + 5000, 1000, 5000 } };
    }
    for (int i = 0; i < 4; ++i) { samples[16 * i + 1] = (uint8_t)(i == 1 ? 6 : i == 3 ? 3 : 2); samples[64 + 16 * i + 1] = (uint8_t)(i == 3 ? 1 : 0); }     /* the first goes round and round from its second piece */
    samples[128 + 17] = 1;
    memcpy(vab, "pBAV", 4); vab[18] = 1; vab[24] = 127; vab[32] = 1; vab[33] = 127; vab[36] = 64;
    uint8_t *t = vab + 2080; t[2] = 127; t[3] = 64; t[4] = 60; t[7] = 127; t[16] = 0xFF; t[17] = 0x80; t[18] = 0xC8; t[19] = 0x5F; t[22] = 1;
    vab[2080 + 512 + 2] = 4;
    section(PROGRAMS, program, 2, sizeof *program); section(WORDS, words, sizeof words / 4, 4); section(HALVES, halves, 93, 2); section(STATES, states, 4, sizeof *states);
    section(PICTURES, pictures, 1, sizeof *pictures); section(FRAMES, 0, 0, 1); section(POINTS, 0, 0, 1); section(MODELS, 0, 0, 1); section(POLYGONS, 0, 0, 1);
    section(SPRITES, sprites, 1, sizeof *sprites); section(PARTS, 0, 0, 1); section(ZONE, zone, ZONES, sizeof *zone); section(THINGS, thing, ZONES, sizeof *thing);
    section(PLACES, place, ZONES, sizeof *place); section(BESIDE, beside, n, 2); section(SOUNDS, sounds, 3, sizeof *sounds); section(SAMPLES, samples, sizeof samples, 1);
    section(VOICES, vab, sizeof vab, 1); section(NOTES, notes, sizeof notes, 1);
}

/* ---- the game, as the machine asks it ---- */
static int told, told_arg, saves, left_to;
static int  on_event(int from, int event, const int32_t *args, int n) { (void)from; if (event == 42) { ++told; told_arg = n ? args[0] : -1; } return 1; }
static int  on_floor(const int32_t at[3], int32_t *high) { (void)at; *high = 0; return 1; }
static int  on_sound(int from, int sound, int volume) { (void)from; (void)sound; (void)volume; return -1; }
static void on_set(int from, int what, int value, int v) { (void)from; (void)what; (void)value; (void)v; }
static void on_quiet(int from) { (void)from; }
static void on_song(int number) { (void)number; }
static void on_save(int from) { (void)from; ++saves; }
static void on_restart(void) {}
static void on_leave(int level) { left_to = level; }
static void on_trouble(const char *what, int i, int a, int b) { (void)what; (void)i; (void)a; (void)b; }
static const go_game game = { on_event, on_floor, on_sound, on_set, on_quiet, on_song, on_save, on_restart, on_leave, on_trouble };

static go_level l;
static go_world w, w2;
static void stand(go_world *a, int x) { a->o[0].r[GO_X] = x * 256; a->o[0].r[GO_Y] = 1000 * 256; a->o[0].r[GO_Z] = 5000 * 256; }
static int alive(const go_world *a, int type) { int n = 0; for (int i = 1; i < GO_OBJECTS; ++i) if (a->o[i].alive && l.program[a->o[i].program].type == (uint32_t)type) ++n; return n; }
static int of_zone(const go_world *a, int z) { for (int i = 1; i < GO_OBJECTS; ++i) if (a->o[i].alive && a->o[i].zone == z && a->o[i].r[GO_THING]) return i; return 0; }

static void machine(void) {
    const int32_t arg = 256;
    CHECK(go_open(&l, block, used, 1) && l.things == ZONES && l.programs == 2u && l.level == 3u, "the block opens: %u things, %u programs", l.things, l.programs);
    go_start(&l, &w, &game);
    stand(&w, 5000);
    for (int i = 0; i < 10; ++i) go_step();
    CHECK(alive(&w, 7) == 4, "the things of the player's zone and the three behind it run: %d", alive(&w, 7));
    int a = of_zone(&w, 0);
    CHECK(a && w.o[a].r[M0] == 10 * 256, "a program that counts its steps has counted ten: %d", w.o[a].r[M0] / 256);
    CHECK(go_close(a) && go_close(of_zone(&w, 1)) && !go_close(of_zone(&w, 2)), "heard are the player's zone and the one beside it");
    w2 = w;
    for (int i = 0; i < 40; ++i) go_step();
    const go_world after = w;
    w = w2; go_resume(&l, &w, &game);
    for (int i = 0; i < 40; ++i) go_step();
    CHECK(!memcmp(&after, &w, sizeof w), "a saved world goes on just like the one it was saved from");
    told = 0;
    (void)go_event(0, a, 0x300, 1, &arg);
    go_step();
    CHECK(w.o[a].state == 1 && told == 1 && told_arg == 256, "event 3 brings its next state, which tells the player so: state %d, told %d times", w.o[a].state, told);
    (void)go_event(0, a, 0x400, 1, &arg);
    go_step();
    CHECK(alive(&w, 9) == 1, "another one makes a thing: %d", alive(&w, 9));
    for (int i = 0; i < 12; ++i) go_step();
    CHECK(alive(&w, 9) <= 4, "...and these go when their program is over: %d", alive(&w, 9));
    stand(&w, 65000);
    for (int i = 0; i < 3; ++i) go_step();
    CHECK(alive(&w, 7) == 5 && !of_zone(&w, 0) && !of_zone(&w, 1) && of_zone(&w, 2) && of_zone(&w, 6), "at the other end the first two are gone, the last ones there: %d", alive(&w, 7));
    CHECK(alive(&w, 9) == 0, "what a thing made goes with it: %d", alive(&w, 9));
    stand(&w, 5000);
    go_step(); go_step();
    CHECK(of_zone(&w, 0) && w.o[of_zone(&w, 0)].r[M0] == 2 * 256, "back again they start anew");
    go_restart();
    go_step();
    CHECK(alive(&w, 7) == 4, "after a restart too: %d", alive(&w, 7));
    int32_t box[6];
    a = of_zone(&w, 0); w.o[a].r[GO_B] |= GO_B_TOUCH;
    go_box(a, box);
    for (int k = 0; k < 6; ++k) w.o[0].box[k] = k == 1 ? 0 : k == 4 ? 400 * 256 : (k < 3 ? -100 : 100) * 256;
    w.o[0].r[GO_Y] = box[4];
    go_step();
    CHECK(w.o[0].r[GO_COLLIDER] != 0, "the player's feet right on a thing touch it");
    w.o[0].r[GO_Y] = box[4] + 200;
    go_step();
    CHECK(w.o[0].r[GO_COLLIDER] == 0, "a hair above it they do not");
    go_stands_on(a);
    go_step();
    CHECK(w.o[0].r[GO_COLLIDER] != 0, "...but when he is known to stand on it they do");
}

static void damaged(void) {
    static uint32_t good[4096];
    int refused = 0, ran = 0;
    memcpy(good, block, sizeof block);
    CHECK(!go_open(&l, block, used - 4u, 1), "a block that is cut short is refused");
    CHECK(!go_open(&l, block, used, 0), "so is one that asks for a picture the file does not have");
    srand(3);
    for (uint32_t k = 0; k < used / 4u; k += 1u + (k > 400u ? 7u : 0u)) for (int how = 0; how < 3; ++how) {
        memcpy(block, good, sizeof block);
        block[k] = how == 0 ? 0xFFFFFFFFu : how == 1 ? block[k] ^ 1u << rand() % 32 : (uint32_t)rand() * 65537u;
        if (!go_open(&l, block, used, 1)) { ++refused; continue; }
        go_start(&l, &w, &game);
        stand(&w, 5000);
        const int32_t arg = 256;
        for (int i = 0; i < 6; ++i) { go_step(); if (i == 2) for (int j = 1; j < 6; ++j) (void)go_event(0, j, 0x300 + 0x100 * (j & 1), 1, &arg); }
        for (int i = 1; i < 8; ++i) if (w.o[i].alive) { uint32_t f; (void)go_shows(i, &f); }
        ++ran;
    }
    memcpy(block, good, sizeof block);
    CHECK(refused > 100 && ran > 100, "damaged in one place it is refused (%d) or runs without harm (%d)", refused, ran);
    CHECK(go_open(&l, block, used, 1), "whole again it opens");
}

/* ---- sounds and songs ---- */
static int plays(int slot) { return fv[slot].plays; }
static uint32_t loudness(int first, int end) { uint32_t v = 0; for (int i = first; i < end; ++i) if (fv[i].on) v += (uint32_t)fv[i].regs[0] + fv[i].regs[1]; return v; }
static void put_at(int thing, const int32_t at[3]) { memcpy(&w.o[thing].r[GO_X], at, 12); }        /* a sound comes from where its thing is */
static void vblanks(int n) { while (n--) tp_tunes_frame(); }
static void tunes(void) {
    const tunes_ear ear = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };                    /* looks along y: Crash's -z */
    static int32_t here[3] = { 0, 0, -1200 * 256 }, twice[3] = { 0, 0, -(1200 + 4096) * 256 }, right[3] = { -4096 * 256, 0, -1200 * 256 };
    memset(fv, 0, sizeof fv);
    tp_w32(TP_MUSIC_VOLUME, 127); tp_w32(TP_SFX_VOLUME_NOW, 255); tp_w8(TP_SOUND_STEREO, 1);
    go_start(&l, &w, &game); stand(&w, 5000); go_step();
    CHECK(tp_tunes_open(&l) && tp_tunes_music() && fv_bytes == sizeof samples && fv_claimed == 0xFFFFFFu, "the samples go to a bank of their own, all 24 voices are ours");
    tp_tunes_start(); tp_tunes_step(&ear, &w); vblanks(1);
    CHECK(plays(0) == 1 && fv[0].bank == 2u && fv[0].regs[2] == 0x1000 && fv[0].regs[3] == 128 / 8, "the first note: pitch %04X, sample at %u", fv[0].regs[2], fv[0].regs[3] * 8);
    CHECK(fv[0].regs[0] > 10100 && fv[0].regs[0] < 10200 && fv[0].regs[0] == fv[0].regs[1], "...and as loud as it is written: %u %u", fv[0].regs[0], fv[0].regs[1]);
    CHECK(fv[0].regs[4] == 0x80FF && fv[0].regs[5] == 0x5FC8, "...with its instrument's envelope");
    tp_tunes_step(&ear, &w); vblanks(3);
    int second = -1; for (int i = 0; i < 11; ++i) if (fv[i].plays && fv[i].regs[2] == 0x2000) second = i;
    CHECK(second >= 0, "48 ticks later the next one, an octave higher");
    int n = 0; for (int k = 0; k < 30; ++k) { tp_tunes_step(&ear, &w); vblanks(2); } for (int i = 0; i < 11; ++i) n += plays(i);
    CHECK(n > 15 && n < 25, "the song goes round and round: %d notes in a second", n);
    tp_tunes_song(1); tp_tunes_step(&ear, &w); vblanks(2);
    int low = 0; for (int i = 0; i < 11; ++i) low += fv[i].on && fv[i].regs[2] == 0x0800;
    CHECK(low == 1, "the other song starts at once, an octave lower");
    for (int k = 0; k < 10; ++k) { tp_tunes_step(&ear, &w); vblanks(2); }
    low = 0; for (int i = 0; i < 11; ++i) low += fv[i].on && fv[i].regs[2] == 0x0800;
    CHECK(!low, "...and plays once, then the first goes on");
    tp_tunes_song(-1);
    for (int k = 0; k < 40; ++k) { tp_tunes_step(&ear, &w); vblanks(2); }
    CHECK(!loudness(0, 11), "faded out nothing is heard of it: %u", loudness(0, 11));
    tp_tunes_song(0); tp_tunes_step(&ear, &w); vblanks(2);
    CHECK(loudness(0, 11) > 1000, "and it can begin again");

    tp_w32(TP_MUSIC_VOLUME, 0);
    int a = of_zone(&w, 0), v = -1;
    put_at(a, here);
    CHECK(tp_tunes_play(a, here, 0, 0, 0x3FFF) > 0, "a sound");
    tp_tunes_step(&ear, &w); vblanks(1);
    for (int i = 11; i < 24; ++i) if (fv[i].on) v = i;
    CHECK(v >= 11 && fv[v].regs[0] == 0x3FFF && fv[v].regs[1] == 0x3FFF, "near by it is as loud as asked, on one of its own voices: %d", v);
    CHECK(v >= 11 && fv[v].regs[3] == 0 && fv[v].regs[7] == 16 / 8, "...and goes round from where the sample says");
    tp_tunes_quiet(a); vblanks(1);
    CHECK(!(psx_mod_spu_private_voice_active() & ~0x7FFu), "its thing is gone: so is the sound");
    tp_w8(TP_SOUND_STEREO, 0);
    put_at(a, twice);
    (void)tp_tunes_play(a, twice, 0, 0, 0x3FFF); tp_tunes_step(&ear, &w); vblanks(1);
    v = -1; for (int i = 11; i < 24; ++i) if (fv[i].on) v = i;
    CHECK(v >= 11 && fv[v].regs[0] > 4000 && fv[v].regs[0] < 4200, "twice as far away as it carries: a quarter, %u", v < 0 ? 0 : fv[v].regs[0]);
    tp_tunes_quiet(a); tp_w8(TP_SOUND_STEREO, 1);
    put_at(a, right);
    (void)tp_tunes_play(a, right, 0, 0, 0x3FFF); tp_tunes_step(&ear, &w); vblanks(1);
    v = -1; for (int i = 11; i < 24; ++i) if (fv[i].on) v = i;
    CHECK(v >= 11 && fv[v].regs[1] > 4 * (fv[v].regs[0] + 1), "from the right it is on the right: %u %u", v < 0 ? 0 : fv[v].regs[0], v < 0 ? 0 : fv[v].regs[1]);
    uint32_t bytes; void *state = tp_tunes_state(&bytes); uint8_t *copy = malloc(bytes); memcpy(copy, state, bytes);
    vblanks(12);
    CHECK(!loudness(0, 24), "a menu is up, no steps: everything is quiet, %u", loudness(0, 24));
    memcpy(state, copy, bytes); free(copy);
    tp_tunes_step(&ear, &w); vblanks(1);
    CHECK(loudness(11, 24), "...and what goes round comes back");
    put_at(a, here);
    for (int i = 0; i < 60; ++i) (void)tp_tunes_play(a, here, 0, 1, 0x3FFF);
    tp_tunes_step(&ear, &w); vblanks(2);
    CHECK(!fv_strangers, "sixty at once: none on a voice that is not ours");
    tp_tunes_close();
    CHECK(!psx_mod_spu_private_voice_active() && !tp_tunes_music(), "closed: every voice let go");
    const int before = plays(0); vblanks(10);
    CHECK(plays(0) == before, "...and no new note");
}

/* ---- pictures ---- */
static void pictures(void) {
    enum { CELLS = 4, SHEETS = 6, WORDS_EACH = 16 * 32 };
    static uint32_t file[8 + CELLS + 2 * SHEETS + 2 + 8 + SHEETS * WORDS_EACH / 2 + 8], out[8192];
    uint8_t *p = (uint8_t *)file; uint32_t uv, page, end, words = 0;
    const uint32_t head[7] = { 0, 0, CELLS, SHEETS, 1, 16, SHEETS * WORDS_EACH };
    memcpy(p, head, 28); memcpy(p, "TPPC", 4); p += 28;
    for (int i = 0; i < CELLS; ++i) { const uint16_t c[2] = { (uint16_t)(960 + 16 * i), 256 }; memcpy(p, c, 4); p += 4; }
    for (int i = 0; i < SHEETS; ++i) { const uint16_t wh[2] = { 1, 1 }; const uint32_t at = (uint32_t)i * WORDS_EACH; memcpy(p, wh, 4); memcpy(p + 4, &at, 4); p += 8; }
    { const uint16_t row[4] = { 0, 240, 16, 0 }; memcpy(p, row, 8); p += 8; }
    memset(p, 0x11, 32); p += 32;
    for (int i = 0; i < SHEETS; ++i) { memset(p, i + 1, WORDS_EACH * 2); p += WORDS_EACH * 2; }
    file[1] = (uint32_t)(p - (uint8_t *)file);
    const int sheets = tp_pictures_open(file, file[1]);
    CHECK(sheets == SHEETS, "a file with six pictures and room for four: %d", sheets);
    if (sheets != SHEETS) return;
    tp_pictures_begin(8192);
    int had = 0; uint32_t places[4] = { 0 };
    for (uint32_t i = 0; i < 4u; ++i) { uv = 0; page = 0; had += tp_pictures_need(i, 0, &uv, &page); places[i] = uv | page << 16; }
    CHECK(had == 4 && places[0] != places[1] && places[1] != places[2] && places[2] != places[3], "four find room, each its own");
    uv = page = 0;
    CHECK(!tp_pictures_need(4, 0, &uv, &page), "a fifth in the same picture does not");
    words = tp_pictures_load(out, 0x80800000u, &end);
    CHECK(words >= 4u * WORDS_EACH / 2u, "they are loaded: %u words", words);
    tp_pictures_begin(8192);
    uv = page = 0; (void)tp_pictures_need(1, 0, &uv, &page);
    CHECK((uv | page << 16) == places[1] && tp_pictures_load(out, 0x80800000u, &end) < WORDS_EACH / 2u, "in the next one they are still there");
    tp_pictures_begin(8192);
    uv = page = 0;
    CHECK(tp_pictures_need(4, 0, &uv, &page) && (uv | page << 16) != places[1], "a new one takes the place of one not seen lately");
    words = tp_pictures_load(out, 0x80800000u, &end);
    CHECK(words >= WORDS_EACH / 2u && words < 2u * WORDS_EACH / 2u + 64u, "...and only that one is loaded: %u words", words);
    tp_pictures_again(); tp_pictures_begin(8192);
    uv = page = 0; (void)tp_pictures_need(1, 0, &uv, &page);
    CHECK(tp_pictures_load(out, 0x80800000u, &end) >= WORDS_EACH / 2u, "after a save state all is loaded anew");
    tp_pictures_close();
    file[2] = 0x10000u;
    CHECK(!tp_pictures_open(file, file[1]), "a file with a wrong number in it is refused");
}

void test_things(void) {
    fprintf(stderr, "things of a custom level\n");
    fake_reset();
    make_block();
    machine();
    damaged();
    tunes();
    pictures();
}
