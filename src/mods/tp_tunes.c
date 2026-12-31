/* tp_tunes.c - Crash Bandicoot's own sounds and music in a custom level.
 *
 * The level's scenery file brings them along as they are on Crash's disc (tools/levels/tp_crashthings.py): sounds and the
 * instruments' samples in the PlayStation's own format, the songs as notes, with the table of their instruments. They play on
 * the framework's extra voices, so the game's own 24 and its sound memory are left alone. As in Crash the music steps sixty
 * times a second and the sounds thirty times, eleven voices are the music's, and loudness, pitch and distance are worked out
 * by the same rules. The game's volume options and its pause hold for them too. */
#include "tp_tunes.h"
#include "tp_game.h"
#include "tp_guest.h"
#include "tp_log.h"
#include "mod_plugins.h"
#include <math.h>
#include <string.h>

#define OWNER    0x5450547565734331ull       /* whose voices they are, for the framework */
#define VOICES   24
#define MUSIC    11
#define SLOTS    32                          /* sounds that go on, heard or not */
#define TICK     1470                        /* samples in a thirtieth of a second */
#define SONGS    4
#define FULL     48                          /* steps of a fade */
#define EAR      1200.0f                     /* Crash's units: it listens that far in front of the camera */
#define CLOSE    2048.0f                     /* ...and up to that distance nothing gets quieter; beyond, by its square */
enum { STOPS = 1, STOPS_THEN = 2, GLIDES = 4, ON = 8, WAITS = 0x10, GETS_LOUD = 0x40, BENDS = 0x80, FOLLOWS = 0x200, ON_SCREEN = 0x10000 };

typedef struct { int32_t number, voice, flags, again, weight, from, sound, volume, pitch, wait, at[3], rate, to, steps, by, pitch_to, pitch_steps, pitch_by, moved; } sound;
typedef struct { int32_t on, channel, note, program, tone, velocity, since; } note;
typedef struct { int32_t plays, at, left, part, status, program[16], volume[16], pan[16]; } song;

/* all that changes, in words: a save state holds it */
static struct {
    sound next, s[SLOTS];
    note n[MUSIC];
    song song[SONGS];
    int32_t now, count, playing, fade, out, turn;
} S;

static struct {
    const go_level *l;
    int open, songs, live, quiet, level;
    uint32_t bank, epoch, base;              /* the samples' bank; where the instruments' begin in it */
    struct { const uint8_t *d; int bytes, beat, speed; } song[SONGS];      /* notes; ticks in a quarter; ticks a step, in 1/65536 */
    uint8_t block[128];                      /* a program's place among the tables of tones */
    uint32_t sample[257];
    struct { int end, back; } play[256];     /* a sound's last block of 28 samples; the one it goes back to, -1: it ends */
    tunes_ear ear;
} T;

static uint32_t le16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t be(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | *p++; return v; }

/* ---- the files ---- */
static int bind(void)                                        /* the samples, to a bank nobody else has */
{
    T.epoch = psx_mod_spu_sample_bank_epoch();
    T.bank = 0;
    for (uint32_t b = 1; b < 32u && !T.bank; ++b) if (psx_mod_spu_sample_bank(b, T.l->sample, T.l->samples)) T.bank = b;
    if (T.bank && !psx_mod_spu_private_voice_claim(OWNER, (1u << VOICES) - 1u)) T.bank = 0;
    if (!T.bank) tp_log(TPL_LEVELSEL, "no room for the level's own sounds");
    return T.bank != 0;
}

static int instruments(void)                                 /* the table of programs, tones and samples ("VAB") */
{
    const uint8_t *v = T.l->voices;
    const uint32_t n = T.l->voices_bytes;
    if (n < 2080u + 512u || memcmp(v, "pBAV", 4)) return 0;
    const uint32_t programs = le16(v + 18);
    if (n < 2080u + 512u * programs + 512u) return 0;
    for (int i = 0, k = 0; i < 128; ++i) T.block[i] = v[32 + 16 * i] && k < (int)programs ? (uint8_t)k++ : 0xFFu;
    T.base = T.l->sound[T.l->sounds - 1u].at;
    T.sample[0] = T.sample[1] = T.base;
    for (int i = 1; i < 256; ++i) T.sample[i + 1] = T.sample[i] + le16(v + 2080u + 512u * programs + 2 * i) * 8u;
    return 1;
}

static void loops(void)                                      /* which sounds go round and round: a block's second byte says so */
{
    for (uint32_t i = 0; i < T.l->sounds && i < 256u; ++i) {
        const uint8_t *p = T.l->sample + T.l->sound[i].at;
        const int blocks = (int)(T.l->sound[i].bytes / 16u);
        int k = 0, back = -1;
        while (k < blocks && !(p[16 * k + 1] & 1)) { if (p[16 * k + 1] & 4) back = k; ++k; }
        T.play[i].end = k; T.play[i].back = k < blocks && p[16 * k + 1] & 2 ? back : -1;
    }
}

static void songs(void)                                      /* one file, several songs ("SEP") */
{
    const uint8_t *d = T.l->notes;
    const uint32_t n = T.l->notes_bytes;
    T.songs = 0;
    if (n < 19u || memcmp(d, "pQES", 4)) return;
    for (uint32_t i = 6; i + 13u <= n && T.songs < SONGS;) {
        const uint32_t beat = be(d + i + 2, 2), tempo = be(d + i + 4, 3), bytes = be(d + i + 9, 4);
        if (!beat || !tempo || !bytes || bytes > n - i - 13u) break;
        T.song[T.songs].d = d + i + 13; T.song[T.songs].bytes = (int)bytes; T.song[T.songs].beat = (int)beat;
        T.song[T.songs++].speed = (int)((uint64_t)beat * 1000000u * 65536u / tempo / 60u);
        i += 13u + bytes;
    }
}

int tp_tunes_open(const go_level *l)
{
    tp_tunes_close();
    T.l = l;
    if (l->sounds < 1u || !l->samples || l->samples > 512u * 1024u || !bind()) return 0;
    T.songs = 0;
    if (instruments()) songs();
    loops();
    T.open = 1;
    tp_log(TPL_LEVELSEL, "sounds: %u, songs: %d, samples in bank %u", l->sounds - 1u, T.songs, T.bank);
    return 1;
}

void tp_tunes_close(void)
{
    if (!T.open) return;
    (void)psx_mod_spu_private_voice_stop_owned(OWNER, (1u << VOICES) - 1u);
    T.open = 0;
}

int tp_tunes_music(void) { return T.open && T.songs > 0; }
void *tp_tunes_state(uint32_t *bytes) { *bytes = sizeof S; return &S; }

/* ---- the music ---- */
static const uint8_t *tone_of(int program, int k) { return T.l->voices + 2080 + 512 * T.block[program & 127] + 32 * k; }

static void loud(const note *n, uint16_t v[2])               /* as Sony's library has it: every volume, then the square of them */
{
    const uint8_t *vab = T.l->voices, *p = vab + 32 + 16 * n->program, *t = tone_of(n->program, n->tone);
    const uint32_t pan[3] = { t[3], p[4], (uint32_t)S.song[S.playing].pan[n->channel] };
    uint32_t a = (uint32_t)(n->velocity * S.song[S.playing].volume[n->channel] / 127), l, r;
    a = a * vab[24] * 0x3FFFu / 0x3F01u * p[1] / 127u * t[2] / 127u;
    l = r = a;
    for (int i = 0; i < 3; ++i) { if (pan[i] < 64u) r = r * pan[i] / 63u; else l = l * (127u - pan[i]) / 63u; }
    if (!tp_r8(TP_SOUND_STEREO)) l = r = l > r ? l : r;
    v[0] = (uint16_t)(l * l / 0x3FFFu * (uint32_t)T.level / 127u); v[1] = (uint16_t)(r * r / 0x3FFFu * (uint32_t)T.level / 127u);
}

static void strike(int channel, int key, int velocity)
{
    const int program = S.song[S.playing].program[channel];
    const uint8_t *p = T.l->voices + 32 + 16 * program;
    if (T.block[program] == 0xFFu) return;
    for (int k = 0; k < p[0] && k < 16; ++k) {
        const uint8_t *t = tone_of(program, k);
        const uint32_t sample = le16(t + 22), active = psx_mod_spu_private_voice_active();
        int best = 0;
        if (key < t[6] || key > t[7] || !sample || sample > 255u) continue;
        for (int i = 0; i < MUSIC; ++i) {                    /* a free voice, else the one let go first, else the oldest */
            const note *a = &S.n[i], *b = &S.n[best];
            if (!(active >> i & 1u)) { best = i; break; }
            if (a->on < b->on || (a->on == b->on && a->since < b->since)) best = i;
        }
        note *n = &S.n[best];
        *n = (note){ 1, channel, key, program, k, velocity, S.now };
        const int semi = 16 * (key - t[4]) + (t[5] >> 3) + 16 * 120;         /* sixteenths of a semitone; an octave is a shift */
        const uint32_t high = (uint32_t)(4096.0f * powf(2.0f, (float)(semi % 192) / 192.0f)), start = T.sample[sample] >> 3;
        const uint32_t pitch = semi / 192 >= 10 ? high << (semi / 192 - 10) : high >> (10 - semi / 192);
        uint16_t regs[8] = { 0, 0, (uint16_t)(pitch > 0x3FFFu ? 0x3FFFu : pitch), (uint16_t)start, (uint16_t)le16(t + 16), (uint16_t)le16(t + 18), 0, (uint16_t)start };
        loud(n, regs);
        (void)psx_mod_spu_private_voice_play_owned(OWNER, (unsigned)best, T.bank, regs, 0u);
    }
}

static void let_go(int channel, int key)                     /* -1: any */
{
    uint32_t mask = 0;
    for (int i = 0; i < MUSIC; ++i)
        if (S.n[i].on && (channel < 0 || (S.n[i].channel == channel && S.n[i].note == key))) { S.n[i].on = 0; mask |= 1u << i; }
    if (mask) (void)psx_mod_spu_private_voice_stop_owned(OWNER, mask);
}

static int byte(int k) { song *s = &S.song[k]; return s->at < T.song[k].bytes ? T.song[k].d[s->at++] : 0; }
static int delta(int k) { int v = 0, c, n = 4; do { c = byte(k); v = v << 7 | (c & 127); } while (c & 128 && --n); return v; }

static void rewind_song(int k, int plays)
{
    song *s = &S.song[k];
    memset(s, 0, sizeof *s);
    s->plays = plays;
    for (int i = 0; i < 16; ++i) { s->program[i] = i; s->volume[i] = 127; s->pan[i] = 64; }
    s->left = delta(k);
}

static void event(int k)
{
    song *s = &S.song[k];
    int c = s->at < T.song[k].bytes ? T.song[k].d[s->at] : 0xFF, a, b;
    if (c & 128) { s->status = c; ++s->at; }
    const int channel = s->status & 15;
    switch (s->status >> 4) {
    case 8: a = byte(k); (void)byte(k); let_go(channel, a); break;
    case 9: a = byte(k); b = byte(k); if (b) strike(channel, a, b); else let_go(channel, a); break;
    case 11: a = byte(k); b = byte(k); if (a == 7) s->volume[channel] = b; else if (a == 10) s->pan[channel] = b; break;
    case 12: s->program[channel] = byte(k) & 127; break;
    case 13: (void)byte(k); break;
    case 15:
        if (s->status == 0xFF && byte(k) == 0x51) { (void)byte(k); (void)byte(k); (void)byte(k); break; }        /* a new speed: none of the songs known has one */
        let_go(-1, 0);                                       /* the end: a level's song goes on from its beginning */
        if (k) { s->plays = 0; S.playing = 0; } else rewind_song(k, 1);
        return;
    default: (void)byte(k); (void)byte(k); break;
    }
    s->left = delta(k);
}

void tp_tunes_song(int number)
{
    if (!tp_tunes_music()) return;
    if (number < 0) { S.out = 1; return; }
    if (S.out) { S.out = 0; S.fade = FULL; let_go(-1, 0); rewind_song(0, 1); S.playing = 0; }
    if (number >= T.songs) number = 0;
    if (number == S.playing) return;
    let_go(-1, 0);
    if (number) rewind_song(number, 1);
    S.playing = number;
}

static void sing(void)                                       /* a sixtieth of a second */
{
    int guard = 4096;
    S.song[S.playing].part += T.song[S.playing].speed;
    while (S.song[S.playing].part >= 65536) {
        const int k = S.playing;
        S.song[k].part -= 65536;
        while (S.song[k].plays && !S.song[k].left && --guard > 0) event(k);
        if (k != S.playing || guard <= 0) return;
        --S.song[k].left;
    }
}

void tp_tunes_frame(void)
{
    if (!T.open) return;
    if (T.epoch != psx_mod_spu_sample_bank_epoch() && !bind()) { T.open = 0; return; }
    const int on = T.live > 0;
    if (on) --T.live;
    if (!on && !T.quiet) {                                   /* a pause, or Jim has left: all is silent until the next step */
        for (int i = MUSIC; i < VOICES; ++i) (void)psx_mod_spu_private_voice_volume_owned(OWNER, (unsigned)i, 0, 0);
        T.quiet = 1;
    }
    if (!tp_tunes_music()) return;
    S.fade += on && !S.out ? (S.fade < FULL ? 4 : 0) : S.out && on ? -1 : -8;
    if (S.fade < 0) S.fade = 0;
    if (S.fade > FULL) S.fade = FULL;
    const int level = (int)(tp_r32(TP_MUSIC_VOLUME) & 127u) * S.fade / FULL;
    if (level != T.level) {
        uint16_t v[2];
        T.level = level;
        for (int i = 0; i < MUSIC; ++i) if (S.n[i].on) { loud(&S.n[i], v); (void)psx_mod_spu_private_voice_volume_owned(OWNER, (unsigned)i, v[0], v[1]); }
    }
    ++S.now;
    if (on) sing();
    else if (!S.fade) let_go(-1, 0);
}

/* ---- the sounds ---- */
static void heard(const sound *s, uint16_t v[2])
{
    const int most = (int)((uint32_t)s->volume * tp_r32(TP_SFX_VOLUME_NOW) / 255u);
    float l = (float)most, r = l;
    if (!(s->flags & ON_SCREEN)) {
        const float c[3] = { (float)s->at[0], (float)s->at[1], (float)s->at[2] };
        float p[3], x = 0.0f, z = 0.0f;
        go_to_game(T.l, c, p);
        for (int k = 0; k < 3; ++k) { x += (p[k] - T.ear.eye[k]) * T.ear.right[k]; z += (p[k] - T.ear.eye[k]) * T.ear.ahead[k]; }
        x /= T.l->scale; z = z / T.l->scale - EAR;
        const float away = x * x + z * z;
        if (away > CLOSE * CLOSE) {
            const float left = (float)most * CLOSE * CLOSE / away, side = x / sqrtf(away);
            const int stereo = tp_r8(TP_SOUND_STEREO);
            l = stereo ? 2.0f * left * (1.0f - side) : left; r = stereo ? 2.0f * left * (1.0f + side) : left;
            if (l > (float)most) l = (float)most;
            if (r > (float)most) r = (float)most;
        }
    }
    v[0] = (uint16_t)(l < 0.0f ? 0.0f : l); v[1] = (uint16_t)(r < 0.0f ? 0.0f : r);
}

static void begin(sound *s)                                  /* from where it is: a bent one starts anew all the time */
{
    const int back = T.play[s->sound].back, end = T.play[s->sound].end;
    int block = s->moved / 28;
    if (block > end) block = back < 0 ? end : back + (block - back) % (end + 1 - back);
    const uint32_t at = T.l->sound[s->sound].at, start = (at + 16u * (uint32_t)block) >> 3;
    uint16_t regs[8] = { 0, 0, (uint16_t)(s->pitch < 0 ? 0 : s->pitch > 0x3FFF ? 0x3FFF : s->pitch), (uint16_t)start, 0x000F, 0, 0,
                         (uint16_t)((at + 16u * (uint32_t)(back < 0 ? 0 : back)) >> 3) };
    heard(s, regs);
    (void)psx_mod_spu_private_voice_play_owned(OWNER, (unsigned)s->voice, T.bank, regs, 0u);
}

static void hush(sound *s)
{
    if (s->voice >= 0) (void)psx_mod_spu_private_voice_stop_owned(OWNER, 1u << s->voice);
    s->voice = -1;
}

static void over(sound *s) { hush(s); s->flags = 0; }
static void lost(sound *s) { if (T.play[s->sound].back < 0) over(s); else hush(s); }        /* one that goes round and round comes back */

static void plain(void)                                      /* what the next sound is like if nobody says */
{
    memset(&S.next, 0, sizeof S.next);
    S.next.voice = -1; S.next.flags = FOLLOWS; S.next.again = 1; S.next.weight = 0x80; S.next.volume = 0x3FFF; S.next.pitch = 0x1000;
}

static int voice_for(int weight)                             /* a free one, else the quietest of those that matter least; 256: a free one or none */
{
    uint32_t used = 0;
    sound *best = 0;
    int least = 256, quiet = 1 << 30;
    uint16_t v[2];
    for (int i = 0; i < SLOTS; ++i) if (S.s[i].flags & ON && S.s[i].voice >= 0) { used |= 1u << S.s[i].voice; if (S.s[i].weight < least) least = S.s[i].weight; }
    for (int i = MUSIC; i < VOICES; ++i) if (!(used >> i & 1u)) return i;
    if (weight > 255 || least > weight) return -1;
    for (int i = 0; i < SLOTS; ++i) {
        sound *s = &S.s[i];
        if (!(s->flags & ON) || s->voice < 0 || s->weight != least) continue;
        heard(s, v);
        const int high = v[0] > v[1] ? v[0] : v[1];
        if (high < quiet) { quiet = high; best = s; }
    }
    if (!best || (least == weight && quiet > 0x7FF && (S.turn ^= 1))) return -1;             /* as important, and loud: every second time */
    const int voice = best->voice;
    lost(best);
    return voice;
}

int tp_tunes_play(int from, const int32_t at[3], int on_screen, int which, int volume)
{
    if (!T.open || which < 0 || which + 1 >= (int)T.l->sounds || which > 255) return -1;
    const int round = T.play[which].back >= 0, voice = go_close(from) ? voice_for(S.next.weight) : -1;
    sound *s = 0;
    if (voice >= 0 || round) for (int i = 0; i < SLOTS && !s; ++i) if (!(S.s[i].flags & ON)) s = &S.s[i];
    if (!s) { plain(); return -1; }
    *s = S.next;
    s->number = ++S.count; s->voice = voice; s->from = from; s->sound = which; s->volume = volume < 0 ? 0 : volume > 0x3FFF ? 0x3FFF : volume;
    s->flags |= ON | (on_screen ? ON_SCREEN : 0);
    memcpy(s->at, at, sizeof s->at);
    if (s->flags & GETS_LOUD) s->by = (s->to - s->volume) / s->steps;
    plain();
    if (!(s->flags & WAITS) && voice >= 0) begin(s);
    return s->number;
}

static void set(sound *s, int what, int32_t value, const int32_t at[3])
{
    const int steps = s->rate > 0 ? s->rate : 1;
    if (what >> 2 == 15) s->flags |= STOPS;
    if (what & 1) s->flags |= STOPS_THEN;
    switch (what >> 2) {
    case 0: if (what & 2) { s->to = value; s->steps = steps; s->by = (value - s->volume) / steps; s->flags |= GETS_LOUD; } else s->volume = value; break;
    case 1: if (what & 2) { s->pitch_to = value; s->pitch_steps = steps; s->pitch_by = (value - s->pitch) / steps; } else { s->pitch_to = value; s->pitch_steps = 1; s->pitch_by = 0; }
        if (s->flags & ON) s->flags |= BENDS; else s->pitch = value;
        break;
    case 2: case 3: memcpy(s->at, at, sizeof s->at); break;
    case 4: s->again = value >> 8 > 0 ? value >> 8 : 1; break;
    case 5: s->from = go_link(value) > 0 ? go_link(value) : -1; break;        /* nobody's: it goes on without the thing */
    case 6: s->rate = value; break;
    case 7: s->wait = value; s->flags |= WAITS; break;
    case 8: s->flags |= FOLLOWS; break;
    case 9: s->flags &= ~FOLLOWS; break;
    case 12: s->weight = value & 255; break;
    default: break;                                          /* 11, an echo: this level has none */
    }
}

void tp_tunes_set(int from, int what, int32_t value, const int32_t at[3], int number)
{
    if (!T.open) return;
    if (!number) { set(&S.next, what, value, at); return; }
    for (int i = 0; i < SLOTS; ++i) if (S.s[i].flags & ON && (number == -1 ? S.s[i].from == from : S.s[i].number == number)) set(&S.s[i], what, value, at);
}

void tp_tunes_quiet(int from)
{
    for (int i = 0; T.open && i < SLOTS; ++i) if (S.s[i].flags & ON && S.s[i].from == from) over(&S.s[i]);
}

void tp_tunes_step(const tunes_ear *ear, const go_world *w)
{
    if (!T.open) return;
    const uint32_t active = psx_mod_spu_private_voice_active();
    T.ear = *ear; T.live = 8; T.quiet = 0;
    if (T.songs && tp_r32(TP_STREAM_LAYER)) tp_w32(TP_STREAM_LAYER, 0u);     /* the title's music: the game would go on with it after a menu */
    for (int i = 0; i < SLOTS; ++i) {
        sound *s = &S.s[i];
        uint16_t v[2];
        if (!(s->flags & ON)) continue;
        if (s->from > 0 && s->flags & FOLLOWS) memcpy(s->at, &w->o[s->from].r[GO_X], sizeof s->at);
        if (s->flags & WAITS) {
            if (--s->wait > 0) continue;
            s->flags &= ~WAITS;
            if (s->voice >= 0) begin(s);
        } else if (s->voice >= 0 && !(active >> s->voice & 1u)) {              /* over: again, or free */
            if (--s->again <= 0) { over(s); continue; }
            s->moved = 0;
            begin(s);
        }
        if (s->flags & GETS_LOUD) {
            s->volume += s->by;
            if (--s->steps <= 0) { s->volume = s->to; s->flags &= ~GETS_LOUD; }
            if (s->volume < 0) s->volume = 0;
        }
        s->moved += TICK * (s->pitch & 0x3FFF) >> 12;
        if (s->flags & BENDS) {
            s->pitch += s->pitch_by;
            if (--s->pitch_steps <= 0) { s->pitch = s->pitch_to; s->flags &= ~BENDS; }
            if (s->voice >= 0) begin(s);
        }
        if (s->from > 0) {                                   /* what Crash himself would not have there makes no sound */
            const int close = go_close(s->from);
            if (!close && s->voice >= 0) { lost(s); if (!(s->flags & ON)) continue; }
            else if (close && s->voice < 0 && (s->voice = voice_for(256)) >= 0) begin(s);
        }
        if (s->flags & STOPS || (s->flags & STOPS_THEN && !(s->flags & (GETS_LOUD | BENDS)))) { over(s); continue; }
        if (s->voice < 0) continue;
        heard(s, v);
        (void)psx_mod_spu_private_voice_volume_owned(OWNER, (unsigned)s->voice, v[0], v[1]);
    }
}

void tp_tunes_start(void)
{
    if (!T.open) return;
    (void)psx_mod_spu_private_voice_stop_owned(OWNER, (1u << VOICES) - 1u);
    memset(&S, 0, sizeof S);
    plain();
    S.fade = FULL;
    T.level = -1; T.quiet = T.live = 0;
    if (T.songs) rewind_song(0, 1);
}
