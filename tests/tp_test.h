/* tp_test.h - the test suite's tiny toolkit.
 *
 * The plugin modules run unchanged against a fake framework (fake_framework.c: 2 MB of
 * RAM loaded from a snapshot, our Expansion memory, recorded registrations) and a fake
 * host (fake_platform.c: keys the test presses, the blob folder). Results go to stderr;
 * the plugins' own log goes to tests.log next to the test program. */
#ifndef TP_TEST_H
#define TP_TEST_H
#include <stdint.h>
#include <stdio.h>
#include "tp_platform.h"

extern int tt_failed, tt_passed, tt_skipped;
extern const char *tt_root;                 /* the project folder */

#define CHECK(cond, ...) do { if (cond) ++tt_passed; else { ++tt_failed; \
    fprintf(stderr, "    FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

/* fake framework */
void     fake_reset(void);                              /* RAM zeroed, keys up, registrations kept */
int      fake_load_ram(const char *relpath);            /* snapshot into RAM; 0 (and SKIP printed) if missing */
uint8_t *fake_ram(void);                                /* the 2 MB */
uint8_t *fake_scratch(void);                            /* the scratchpad, 1 KB */
void     fake_set_margin(int32_t m);
unsigned fake_black_sides(void);                        /* times the strips beside the widescreen picture were made black */
uint32_t fake_pool_used(void);                          /* Expansion memory handed out so far */
#define FAKE_STATE_SIZE 0x300000u
void     fake_state_save(uint8_t *state);               /* a save state: the game's 2 MB and ours */
void     fake_state_load(const uint8_t *state);         /* ...the caller then tells the plugin, as the framework does */
uint32_t fake_stray_writes(void);                       /* writes outside RAM, our memory and the GPU port */
void     fake_gpu_dma(int on);                          /* the GPU DMA aperture: allocations succeed (1) or not */
typedef struct { uint32_t start, bytes; } fake_range;
extern fake_range fake_ranges[2];                       /* the packets of the host's own there (psx_mod_set_host_gpu_draw_range) */
typedef struct { int on; uint32_t n, wrong; } fake_exact;
extern fake_exact fake_corners;                         /* the wobble fix: on or off; corners a plugin gave, those that don't fit their packet */
void     fake_before_write(uint32_t address, void (*game)(void));   /* the game runs once, just before the next write there */
typedef struct { int kind; const char *id; uint32_t address; } fake_reg;   /* kind 0 activation, 1 vblank, 2 entry, 3 game, 4 save state */
int      fake_registrations(const fake_reg **out);
void     fake_enter(uint32_t address);                  /* the game enters a function: the standard hooks there */
extern int fake_wobble_rest;                            /* pgxp_rest / pgxp_wake: 1 at rest, 0 awake, -1 never told */
const char *fake_status(void);                          /* the text block on screen (host OSD status) */
typedef struct { uint32_t fn, a0, a1, a2; } fake_call;   /* a game routine a plugin called */
int      fake_calls(const fake_call **out);
void     fake_calls_reset(void);

/* fake host */
void fake_key(tp_key k, int down);
void fake_shift(int down);
void fake_set_exe_dir(const char *dir);                 /* where the blobs are (with a trailing separator) */
void fake_disc(unsigned events);                        /* CD-ROM interrupts for the next tp_disc_events() */
void fake_advance(double seconds);                      /* move the clock on */
void fake_report_wanted(int on);                        /* crash reports on (they are off in the tests) */
void fake_fatal(const char *reason);                    /* the framework's fatal stop (NULL: none) */
void fake_alive_pid(unsigned pid);                      /* a process id that is still running */
int  fake_report_asks(const char **text);               /* crash messages shown so far, and the last one's text */
int  fake_quit_requests(void);                         /* times the game was asked to stop (tp_request_quit) */
const char *fake_test_crash(void);                      /* the TP_TEST_CRASH kind asked for so far ("" = none) */
/* the disc (psx_mod_read_disc_file reads ../../TPData/disc from the project), the display, the tag */
void fake_disc_file(const char *path, const void *data, uint32_t size);       /* one more file on it, kept by the caller (NULL: none) */
void fake_set_level_records(const char *const (*levels)[7], int n);           /* name, wad, inf, donor, host, @package, scenery */
void fake_set_display(uint32_t w, uint32_t h);          /* psx_mod_display_width/height (0 = not set up) */
void fake_set_version(const char *v);                   /* psx_lobby_game_version */
typedef struct { int on, w, h, x, y, disp_w, disp_h, sets; uint32_t first; } fake_tag;
const fake_tag *fake_picture_tag(void);                 /* host_osd_set_picture_tag: the last call, calls so far */

/* helpers */
int  tt_file_exists(const char *relpath);
int  tt_toml_has(const char *line);                     /* game.toml has a line that starts so */
int  tt_toml_line_has(const char *key, const char *part);   /* ...the line `key = ...` holds `part` */
void tt_skip(const char *what);
void tt_section(const char *name);
unsigned tt_ram_diff(const uint8_t *before, uint32_t *first, unsigned nfirst);   /* bytes differing from `before` */

/* the tests */
void test_plugin(void);
void test_char(void);
void test_ride(void);
void test_hud(void);
void test_log(void);
void test_console(void);
void test_research(void);
void test_levelsel(void);
void test_customlevels(void);
void test_order(void);
void test_scene(void);
void test_things(void);
void test_crash(void);
void test_render(void);
void test_pace(void);
void test_live(void);
void test_autosave(void);
void test_sixty(void);
void test_rate(void);
void test_feats(void);
void test_keep(void);
void test_cull(void);
void test_report(void);
void test_title(void);
void test_tag(void);
void test_stick(void);

#endif
