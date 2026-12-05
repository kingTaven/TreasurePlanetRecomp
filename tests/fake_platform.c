/* fake_platform.c - tp_platform.h for the tests: keys the tests press, a blob folder. */
#include "tp_test.h"

static int keys[TP_KEY_COUNT], shift = 0;
static char exe_dir[1024] = "";
static uint64_t clock_ticks = 0;
static unsigned disc_pending = 0;

void fake_key(tp_key k, int down) { if (k < TP_KEY_COUNT) keys[k] = down; }
void fake_shift(int down) { shift = down; }
void fake_set_exe_dir(const char *dir) { snprintf(exe_dir, sizeof exe_dir, "%s", dir); }

int tp_key_down(tp_key k) { return k < TP_KEY_COUNT && keys[k]; }
int tp_key_pressed(tp_key k, tp_edge *e) { const int d = tp_key_down(k), p = d && !e->was; e->was = d; return p; }
int tp_shift_held(void) { return shift; }
unsigned tp_stick_clicks(void) { return 0; }
const char *tp_exe_dir(void) { return exe_dir; }
uint64_t tp_time_now(void) { return clock_ticks += 1; }   /* 1 us per read; fake_advance moves on */
double tp_time_freq(void) { return 1000000.0; }
void tp_request_quit(void) {}
void fake_disc(unsigned events) { disc_pending += events; }
unsigned tp_disc_events(void) { const unsigned n = disc_pending; disc_pending = 0; return n; }
int tp_disc_known(void) { return 1; }
void fake_advance(double seconds) { clock_ticks += (uint64_t)(seconds * 1000000.0); }
