/* fake_framework.c - the parts of the PSXRecomp framework the plugins call, faked:
 * guest memory (2 MB RAM from a snapshot, a 1 MB Expansion pool at 0x9F000000 like the
 * real one, the GPU port swallowed), on-screen messages, settings and registrations. */
#include "tp_test.h"
#include "mod_plugins.h"
#include "host_osd.h"
#include "cpu_state.h"
#include "pgxp.h"
#include <stdlib.h>
#include <string.h>

#define RAM_SIZE  0x200000u
#define POOL_BASE 0x9F000000u
#define POOL_SIZE 0x100000u                 /* 1 MB: our arenas must fit in it */

#define APER_BASE 0x80800000u              /* the runtime's GPU DMA aperture (mod_memory.h) */
#define APER_SIZE 0x800000u

static uint8_t ram[RAM_SIZE];
static uint8_t pool[POOL_SIZE];
static uint8_t aper[APER_SIZE];
static uint8_t scratch[0x400];             /* the scratchpad: a test fills it in, a plugin only reads it */
static uint32_t aper_used = 0;
static int aper_on = 1;
static uint32_t pool_used = 0, stray = 0;
static int32_t margin = 0;

uint8_t *fake_ram(void) { return ram; }
uint8_t *fake_scratch(void) { return scratch; }
void fake_set_margin(int32_t m) { margin = m; }
uint32_t fake_pool_used(void) { return pool_used; }
uint32_t fake_stray_writes(void) { return stray; }
void fake_state_save(uint8_t *state) { memcpy(state, ram, RAM_SIZE); memcpy(state + RAM_SIZE, pool, POOL_SIZE); }
void fake_state_load(const uint8_t *state) { memcpy(ram, state, RAM_SIZE); memcpy(pool, state + RAM_SIZE, POOL_SIZE); }

void fake_reset(void) { memset(ram, 0, sizeof ram); memset(scratch, 0, sizeof scratch); stray = 0; }

int fake_load_ram(const char *relpath) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", tt_root, relpath);
    FILE *f = fopen(path, "rb");
    if (!f) { tt_skip(relpath); return 0; }
    const size_t n = fread(ram, 1, sizeof ram, f);
    fclose(f);
    if (n != sizeof ram) { tt_skip(relpath); return 0; }
    return 1;
}

static uint8_t *at(uint32_t a, unsigned n) {
    if (a + n < a) return NULL;                                  /* past the end of all addresses */
    if (a >= 0x80000000u && a + n <= 0x80000000u + RAM_SIZE) return ram + (a - 0x80000000u);
    if (a >= POOL_BASE && a + n <= POOL_BASE + pool_used) return pool + (a - POOL_BASE);
    if (a >= APER_BASE && a + n <= APER_BASE + aper_used) return aper + (a - APER_BASE);
    if (a >= 0x1F800000u && a + n <= 0x1F800000u + sizeof scratch) return scratch + (a - 0x1F800000u);
    return NULL;
}
uint8_t psx_mod_read_byte(uint32_t a)  { uint8_t *p = at(a, 1); return p ? *p : 0; }
uint16_t psx_mod_read_half(uint32_t a) { uint8_t *p = at(a, 2); uint16_t v = 0; if (p) memcpy(&v, p, 2); return v; }
uint32_t psx_mod_read_word(uint32_t a) { uint8_t *p = at(a, 4); uint32_t v = 0; if (p) memcpy(&v, p, 4); return v; }
static uint32_t race_at;                     /* fake_before_write: the game's step that races a write */
static void (*race_game)(void);
void fake_before_write(uint32_t address, void (*game)(void)) { race_at = address; race_game = game; }
static void wr(uint32_t a, const void *v, unsigned n) {
    if (race_game && a == race_at) { void (*g)(void) = race_game; race_game = NULL; g(); }
    uint8_t *p = at(a, n);
    if (p && (a < 0x1F800000u || a >= 0x1F800400u)) memcpy(p, v, n);
    else if (a != 0x1F801810u) ++stray;                          /* the GPU port is fine */
}
void psx_mod_write_byte(uint32_t a, uint8_t v)  { wr(a, &v, 1); }
void psx_mod_write_half(uint32_t a, uint16_t v) { wr(a, &v, 2); }
void psx_mod_write_word(uint32_t a, uint32_t v) { wr(a, &v, 4); }
void psx_mod_write_code_word(uint32_t a, uint32_t v) { wr(a, &v, 4); }

uint32_t psx_mod_alloc_guest_memory(uint32_t size, uint32_t alignment) {
    const uint32_t start = (pool_used + alignment - 1u) & ~(alignment - 1u);
    if (start + size > POOL_SIZE) return 0;
    pool_used = start + size;
    return POOL_BASE + start;
}

void fake_gpu_dma(int on) { aper_on = on; }
uint32_t psx_mod_alloc_gpu_dma_memory(uint32_t size, uint32_t alignment) {
    const uint32_t start = (aper_used + alignment - 1u) & ~(alignment - 1u);
    if (!aper_on || start + size > APER_SIZE) return 0;
    aper_used = start + size;
    return APER_BASE + start;
}

int psx_mod_write_gpu_draw_memory(uint32_t address, const void *data, uint32_t bytes) {
    uint8_t *p = address >= APER_BASE ? at(address, bytes) : NULL;
    if (p) memcpy(p, data, bytes);
    return p != NULL;
}
fake_range fake_ranges[2];
int psx_mod_set_host_gpu_draw_range(unsigned slot, uint32_t start, uint32_t bytes) {
    if (slot > 1u) return 0;
    fake_ranges[slot].start = start; fake_ranges[slot].bytes = bytes;
    return 1;
}

int psx_mod_game_started(void) { return 1; }

/* records ([[record]], format 7): a test sets the "level" records with fake_set_level_records */
static const char *const (*fake_levels)[7];
static int fake_nlevels;
void fake_set_level_records(const char *const (*levels)[7], int n) { fake_levels = levels; fake_nlevels = n; }
int psx_mod_record_count(const char *kind) { return strcmp(kind, "level") == 0 ? fake_nlevels : 0; }
int psx_mod_record_field(const char *kind, int index, const char *key, char *out, uint32_t size) {
    static const char *const keys[7] = { "name", "wad", "inf", "donor", "host", "@package", "scenery" };
    if (strcmp(kind, "level") != 0 || index < 0 || index >= fake_nlevels) return 0;
    for (int k = 0; k < 7; ++k)
        if (strcmp(key, keys[k]) == 0 && fake_levels[index][k] && strlen(fake_levels[index][k]) < size) {
            strcpy(out, fake_levels[index][k]);
            return 1;
        }
    return 0;
}
int32_t psx_mod_widescreen_x_margin(void) { return margin; }
static unsigned black_sides;
unsigned fake_black_sides(void) { return black_sides; }
void gr_wide_clear_margins(int base_x, int y, int h, uint16_t color, int sides) { if (base_x == 0 && y == 0 && h == 512 && color == 0 && sides == 3) ++black_sides; }
int psx_mod_option_value(const char *p, const char *f, const char *o, char *out, uint32_t n) { (void)p; (void)f; (void)o; if (n) out[0] = 0; return 0; }
int psx_mod_set_fixed_display_aspect(uint32_t a, uint32_t b) { (void)a; (void)b; return 1; }
int fake_ws_same_place;
void ws_same_place_copies(int on) { fake_ws_same_place = on; }                  /* the last picture as a trail of quads, for the bands */
void psx_mod_set_world_scene_predicate(PSXModWorldScenePredicate p) { (void)p; }
int psx_debug_display_aspect(int num, int den, int adaptive) { (void)adaptive; margin = num * 3 <= den * 4 ? 0 : den == 10 ? 51 : num == 64 ? 199 : 85; return 1; }   /* a 512-wide picture */

int fake_exact_speed;
void psx_host_exact_speed(int on) { fake_exact_speed = on; }
char fake_osd[160]; int fake_osd_count;                      /* the last message, and how many there were */
void host_osd_push(const char *msg, int ms) { (void)ms; snprintf(fake_osd, sizeof fake_osd, "%s", msg); ++fake_osd_count; }

/* the disc: its files as extracted next to the project (../../TPData/disc), skipped without them; and one a test makes */
static const char *made_path;
static const void *made;
static uint32_t made_size;
void fake_disc_file(const char *path, const void *data, uint32_t size) { made_path = path; made = data; made_size = size; }
int psx_mod_read_disc_file(const char *path, void *buffer, uint32_t capacity, uint32_t *size) {
    char full[1100];
    snprintf(full, sizeof full, "%s/../../TPData/disc/%s", tt_root, path);
    if (size) *size = 0;
    if (made_path && strcmp(path, made_path) == 0) {
        if (buffer && made_size > capacity) return 0;
        if (buffer) memcpy(buffer, made, made_size);
        if (size) *size = made_size;
        return 1;
    }
    FILE *f = fopen(full, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    int ok = n > 0;
    if (ok && buffer) ok = (uint32_t)n <= capacity && fread(buffer, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    if (ok && size) *size = (uint32_t)n;
    return ok;
}
static uint32_t disp_w = 512u, disp_h = 240u;
void fake_set_display(uint32_t w, uint32_t h) { disp_w = w; disp_h = h; }
uint32_t psx_mod_display_width(void) { return disp_w; }
uint32_t psx_mod_display_height(void) { return disp_h; }
static const char *version = "0.1.4";
void fake_set_version(const char *v) { version = v; }
const char *psx_lobby_game_version(void) { return version; }
static fake_tag tag;
const fake_tag *fake_picture_tag(void) { return &tag; }
void host_osd_set_picture_tag(const uint32_t *argb, int w, int h, int x, int y, int dw, int dh) {
    tag.on = argb && w > 0 && h > 0;
    tag.w = w; tag.h = h; tag.x = x; tag.y = y; tag.disp_w = dw; tag.disp_h = dh;
    tag.first = tag.on ? argb[0] : 0u;
    tag.sets++;
}
static char status[8192];
void host_osd_set_status(const char *msg) { snprintf(status, sizeof status, "%s", msg ? msg : ""); }
const char *fake_status(void) { return status; }

/* FlyCam's game routines: never called by the tests */
void func_80038D60(CPUState *c) { (void)c; }
void func_80038E5C(CPUState *c) { (void)c; }
/* game routines the plugins call, recorded */
static fake_call calls[16];
static int ncalls = 0;
static void rec(uint32_t fn, const CPUState *c) {
    if (ncalls < 16) { calls[ncalls].fn = fn; calls[ncalls].a0 = c->gpr[4]; calls[ncalls].a1 = c->gpr[5]; calls[ncalls].a2 = c->gpr[6]; ++ncalls; }
}
uint32_t psx_mod_call_guest(struct CPUState *c, uint32_t fn, uint32_t back, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    (void)c; (void)back; (void)a3;
    if (ncalls < 16) calls[ncalls++] = (fake_call){ fn, a0, a1, a2 };
    return 0u;
}
int fake_calls(const fake_call **out) { *out = calls; return ncalls; }
void fake_calls_reset(void) { ncalls = 0; }
void func_8005955C(CPUState *c) { rec(0x8005955Cu, c); }
void func_8001D418(CPUState *c) { rec(0x8001D418u, c); }
void func_8002CE34(CPUState *c) { (void)c; }

/* registrations, recorded for test_plugin.c */
static fake_reg regs[96];
static int nregs = 0;
static void add(int kind, const char *id, uint32_t address) {
    if (nregs < 96) { regs[nregs].kind = kind; regs[nregs].id = id; regs[nregs].address = address; ++nregs; }
}
int fake_registrations(const fake_reg **out) { *out = regs; return nregs; }
int psx_mod_register_activation_plugin(const char *id, PSXModActivationCallback cb) { (void)cb; add(0, id, 0); return 1; }
int psx_mod_register_vblank_plugin(const char *id, PSXModVBlankCallback cb) { (void)cb; add(1, id, 0); return 1; }
int psx_mod_register_savestate_plugin(const char *id, PSXModActivationCallback cb) { (void)cb; add(4, id, 0); return 1; }
int psx_mod_register_function_entry_plugin(const char *id, uint32_t a, PSXModFunctionEntryCallback cb) { (void)cb; add(2, id, a); return 1; }
int fake_faster = -1;                                    /* the last word to the cycle scale's gate, -1: none */
uint64_t g_idle_skip_cycles;
uint64_t psx_get_cycle_count(void) { return 0; }
void psx_mod_set_guest_cycle_scale_gate(int open) { fake_faster = open; }
const char *fake_active = "";                            /* the one feature the session started with */
int psx_mod_feature_active(const char *package_id, const char *feature_id) { (void)package_id; return !strcmp(fake_active, feature_id); }
int fake_fps = -1, fake_fast = -1, fake_cd = -1;         /* the framework's own mods: the last word to each */
void psx_mod_set_fps_counter(int on) { fake_fps = on; }
void psx_builtin_fast_loading(int on) { fake_fast = on; }
void psx_builtin_cd_speed(int on) { fake_cd = on; }
int fake_wobble_rest = -1;                               /* the wobble fix: 1 at rest, 0 awake, -1 never told */
void pgxp_rest(void) { fake_wobble_rest = 1; }
void pgxp_wake(void) { fake_wobble_rest = 0; }
fake_exact fake_corners;                                 /* the exact places a plugin gave with its own packets */
int pgxp_active(void) { return fake_corners.on; }
int pgxp_native_capture_words(const uint32_t *addresses, const uint32_t *values, PGXPNativeWord *out, uint32_t count) {
    memset(out, 0, count * sizeof *out);
    for (uint32_t k = 0; k < count; ++k) { out[k].word.address = addresses[k] & 0x1FFFFFFFu; out[k].word.value = values[k]; }
    return 1;
}
int pgxp_native_publish_words(const uint32_t *destinations, const PGXPNativeWord *words, uint32_t count) {
    for (uint32_t k = 0; k < count; ++k) {
        const PGXPWordShadow *w = &words[k].word;
        const int near_it = abs((int16_t)w->value - (w->x16 >> 16)) + abs((int16_t)(w->value >> 16) - (w->y16 >> 16)) == 0;
        if (w->address != (destinations[k] & 0x1FFFFFFFu) || !w->valid || !near_it || w->projection.z <= 0.0f) ++fake_corners.wrong;
        ++fake_corners.n;
    }
    return 1;
}
int psx_game_register_activation(void (*cb)(void)) { (void)cb; add(3, "(standard activation)", 0); return 1; }
int psx_game_register_vblank(void (*cb)(void)) { (void)cb; add(3, "(standard vblank)", 0); return 1; }
static struct { uint32_t address; void (*cb)(CPUState *, uint32_t); } entries[32];
static int nentries;
int psx_game_register_function_entry(uint32_t a, void (*cb)(CPUState *, uint32_t)) {
    if (nentries < 32) { entries[nentries].address = a; entries[nentries++].cb = cb; }
    add(3, "(standard function entry)", a);
    return 1;
}
void fake_enter(uint32_t a) {                            /* the game enters a function: its standard hooks */
    CPUState c;
    memset(&c, 0, sizeof c);
    for (int i = 0; i < nentries; ++i) if (entries[i].address == a) entries[i].cb(&c, a);
}
