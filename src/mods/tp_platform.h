/* tp_platform.h - the host side: keys, gamepad stick clicks, time, files next to the
 * exe, quitting. tp_platform.c is the only file that includes SDL; the tests replace
 * it with tests/fake_platform.c, so everything else can run against RAM snapshots. */
#ifndef TP_PLATFORM_H
#define TP_PLATFORM_H
#include <stdint.h>

typedef enum {
    TP_KEY_F5, TP_KEY_F7, TP_KEY_F8, TP_KEY_F11, TP_KEY_F12,
    TP_KEY_GRAVE, TP_KEY_TAB, TP_KEY_PAGEUP, TP_KEY_PAGEDOWN, TP_KEY_END,     /* the console */
    TP_KEY_COUNT
} tp_key;

/* Edge detection belongs to the caller: each call site keeps its own tp_edge, so two
 * modules watching the same key never steal each other's press. */
typedef struct { int was; } tp_edge;
int tp_key_down(tp_key k);
int tp_key_pressed(tp_key k, tp_edge *e);       /* 1 once per press */
int tp_shift_held(void);

unsigned tp_stick_clicks(void);                 /* bit 0 L3, bit 1 R3, any gamepad */

const char *tp_exe_dir(void);                   /* with a trailing separator, or "" */
uint64_t tp_time_now(void);                     /* high-resolution counter ... */
double tp_time_freq(void);                      /* ... and its ticks per second */
void tp_request_quit(void);                     /* same as closing the window */

/* CD-ROM drive interrupts since the last call, from the framework's device-event ring
 * (device_trace.h); tp_disc_known() is 0 when this build has no such ring. */
unsigned tp_disc_events(void);
int tp_disc_known(void);

#endif
