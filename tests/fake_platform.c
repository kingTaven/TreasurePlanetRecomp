/* fake_platform.c - tp_platform.h for the tests: keys the tests press, a blob folder, and the crash
 * reports' host side (files for real, in the folder the test picks; no message box, no deflate). */
#include "tp_test.h"
#include <string.h>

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
static int quit_requests = 0;
void tp_request_quit(void) { ++quit_requests; }
int fake_quit_requests(void) { return quit_requests; }
void fake_disc(unsigned events) { disc_pending += events; }
unsigned tp_disc_events(void) { const unsigned n = disc_pending; disc_pending = 0; return n; }
int tp_disc_known(void) { return 1; }
void fake_advance(double seconds) { clock_ticks += (uint64_t)(seconds * 1000000.0); }

static int report_wanted = 0, report_asks = 0;
static char report_asked[4096];
static const char *fatal_reason = NULL;
static unsigned alive_pid = 0;
void fake_report_wanted(int on) { report_wanted = on; }
void fake_fatal(const char *reason) { fatal_reason = reason; }
void fake_alive_pid(unsigned pid) { alive_pid = pid; }
int fake_report_asks(const char **text) { if (text) *text = report_asked; return report_asks; }
int tp_report_wanted(void) { return report_wanted; }
int tp_output_is_free(void) { return 0; }                 /* the tests keep their output */
int tp_output_to(const char *path) { (void)path; return 0; }
long long tp_output_size(void) { return -1; }
unsigned tp_process_id(void) { return 4242u; }
int tp_process_alive(unsigned pid) { return pid && pid == alive_pid; }
size_t tp_deflate(const void *in, size_t n, void *out, size_t cap) { (void)in; (void)n; (void)out; (void)cap; return 0; }
void tp_system_summary(char *out, unsigned cap) { snprintf(out, cap, "Windows: test\nGraphics: Test GPU\n"); }
const char *tp_fatal_reason(void) { return fatal_reason; }
static char crash_asked[32];
void tp_test_crash(const char *kind) { snprintf(crash_asked, sizeof crash_asked, "%s", kind); }
const char *fake_test_crash(void) { return crash_asked; }
int tp_ask_report(const char *text, const char *url, const char *file) {
    (void)url; (void)file;
    snprintf(report_asked, sizeof report_asked, "%s", text);
    ++report_asks;
    return 0;
}
/* The files themselves (tp_fopen, tp_list_dir, tp_make_dir ...) are the real ones: tp_files.c. */
int tp_in_background(int (*work)(void *), const char *name) { (void)work; (void)name; return 0; }   /* no threads here: the work is done at once */
