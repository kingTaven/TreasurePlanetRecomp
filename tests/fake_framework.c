/* fake_framework.c - the parts of the PSXRecomp framework the plugins call, faked:
 * guest memory (2 MB RAM from a snapshot, a 1 MB Expansion pool at 0x9F000000 like the
 * real one, the GPU port swallowed), on-screen messages, settings and registrations. */
#include "tp_test.h"
#include "mod_plugins.h"
#include "host_osd.h"
#include "cpu_state.h"
#include <stdlib.h>
#include <string.h>

#define RAM_SIZE  0x200000u
#define POOL_BASE 0x9F000000u
#define POOL_SIZE 0x100000u                 /* 1 MB: our arenas must fit in it */

#define APER_BASE 0x80800000u              /* the runtime's GPU DMA aperture (mod_memory.h) */
#define APER_SIZE 0x400000u                /* 4 of its 8 MB */

static uint8_t ram[RAM_SIZE];
static uint8_t pool[POOL_SIZE];
static uint8_t aper[APER_SIZE];
static uint32_t aper_used = 0;
static int aper_on = 1;
static uint32_t pool_used = 0, stray = 0;
static int32_t margin = 0;

uint8_t *fake_ram(void) { return ram; }
void fake_set_margin(int32_t m) { margin = m; }
uint32_t fake_pool_used(void) { return pool_used; }
uint32_t fake_stray_writes(void) { return stray; }

void fake_reset(void) { memset(ram, 0, sizeof ram); stray = 0; }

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
    if (a >= 0x80000000u && a + n <= 0x80000000u + RAM_SIZE) return ram + (a - 0x80000000u);
    if (a >= POOL_BASE && a + n <= POOL_BASE + pool_used) return pool + (a - POOL_BASE);
    if (a >= APER_BASE && a + n <= APER_BASE + aper_used) return aper + (a - APER_BASE);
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
    if (p) memcpy(p, v, n);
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

int psx_mod_game_started(void) { return 1; }

/* records ([[record]], format 7): a test sets the "level" records with fake_set_level_records */
static const char *const (*fake_levels)[6];
static int fake_nlevels;
void fake_set_level_records(const char *const (*levels)[6], int n) { fake_levels = levels; fake_nlevels = n; }
int psx_mod_record_count(const char *kind) { return strcmp(kind, "level") == 0 ? fake_nlevels : 0; }
int psx_mod_record_field(const char *kind, int index, const char *key, char *out, uint32_t size) {
    static const char *const keys[6] = { "name", "wad", "inf", "donor", "host", "@package" };
    if (strcmp(kind, "level") != 0 || index < 0 || index >= fake_nlevels) return 0;
    for (int k = 0; k < 6; ++k)
        if (strcmp(key, keys[k]) == 0 && fake_levels[index][k] && strlen(fake_levels[index][k]) < size) {
            strcpy(out, fake_levels[index][k]);
            return 1;
        }
    return 0;
}
int32_t psx_mod_widescreen_x_margin(void) { return margin; }
int psx_mod_option_value(const char *p, const char *f, const char *o, char *out, uint32_t n) { (void)p; (void)f; (void)o; if (n) out[0] = 0; return 0; }
int psx_mod_set_fixed_display_aspect(uint32_t a, uint32_t b) { (void)a; (void)b; return 1; }
void psx_mod_set_world_scene_predicate(PSXModWorldScenePredicate p) { (void)p; }
int psx_debug_display_aspect(int num, int den, int adaptive) { (void)adaptive; margin = num * 3 > den * 4 ? 85 : 0; return 1; }   /* a 512-wide picture */

void host_osd_push(const char *msg, int ms) { (void)msg; (void)ms; }

/* the disc: its files as extracted next to the project (../../TPData/disc), skipped without them */
int psx_mod_read_disc_file(const char *path, void *buffer, uint32_t capacity, uint32_t *size) {
    char full[1100];
    snprintf(full, sizeof full, "%s/../../TPData/disc/%s", tt_root, path);
    if (size) *size = 0;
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
int fake_calls(const fake_call **out) { *out = calls; return ncalls; }
void fake_calls_reset(void) { ncalls = 0; }
void func_8005955C(CPUState *c) { rec(0x8005955Cu, c); }
void func_8001D418(CPUState *c) { rec(0x8001D418u, c); }
void func_8002CE34(CPUState *c) { (void)c; }

/* registrations, recorded for test_plugin.c */
static fake_reg regs[64];
static int nregs = 0;
static void add(int kind, const char *id, uint32_t address) {
    if (nregs < 64) { regs[nregs].kind = kind; regs[nregs].id = id; regs[nregs].address = address; ++nregs; }
}
int fake_registrations(const fake_reg **out) { *out = regs; return nregs; }
int psx_mod_register_activation_plugin(const char *id, PSXModActivationCallback cb) { (void)cb; add(0, id, 0); return 1; }
int psx_mod_register_vblank_plugin(const char *id, PSXModVBlankCallback cb) { (void)cb; add(1, id, 0); return 1; }
int psx_mod_register_function_entry_plugin(const char *id, uint32_t a, PSXModFunctionEntryCallback cb) { (void)cb; add(2, id, a); return 1; }
uint32_t fake_wait_pc, fake_overclock;
int (*fake_wait_test)(void);
void psx_game_wait_set(uint32_t pc, int (*test)(void)) { fake_wait_pc = pc; fake_wait_test = test; }
uint64_t psx_game_wait_cycles(void) { return 0; }
uint64_t psx_get_cycle_count(void) { return 0; }
void psx_set_cpu_overclock(uint32_t percent) { fake_overclock = percent; }
int psx_game_register_activation(void (*cb)(void)) { (void)cb; add(3, "(standard activation)", 0); return 1; }
int psx_game_register_vblank(void (*cb)(void)) { (void)cb; add(3, "(standard vblank)", 0); return 1; }
