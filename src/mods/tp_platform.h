/* tp_platform.h - the host side: keys, gamepad stick clicks, time, files next to the
 * exe, quitting. tp_platform.c is the only file that includes SDL; the tests replace
 * it with tests/fake_platform.c, so everything else can run against RAM snapshots. */
#ifndef TP_PLATFORM_H
#define TP_PLATFORM_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef enum {
    TP_KEY_F5, TP_KEY_F7, TP_KEY_F8, TP_KEY_F9, TP_KEY_F11, TP_KEY_F12,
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

/* Crash reports (tp_report.c). */
int tp_report_wanted(void);                     /* 0 in the setup host (no game in it) and the tests */
int tp_output_is_free(void);                    /* nobody reads this run's stdout/stderr (a windowed start) */
int tp_output_to(const char *path);             /* stdout and stderr appended to this file, unbuffered */
long long tp_output_size(void);                 /* the size of the file stdout goes to, -1 if unknown */
unsigned tp_process_id(void);
int tp_in_background(int (*work)(void *), const char *name);   /* on a thread of its own; 0: there was none to be had */
int tp_process_alive(unsigned pid);             /* a running copy of this same program */
size_t tp_deflate(const void *in, size_t n, void *out, size_t cap);   /* raw deflate; 0 = store it */
void tp_system_summary(char *out, unsigned cap);    /* Windows, CPU, memory, graphics card, screen */
const char *tp_fatal_reason(void);              /* the framework's fatal stop, if this run had one */
/* The message after a crash: 1 if the player wants to report it (then the issue page and the folder with
 * the file are opened). */
int tp_ask_report(const char *text, const char *url, const char *file);
/* TP_TEST_CRASH: a crash on purpose, to prove the reports in a player's build. "fatal": the framework's
 * fatal stop; "seh": a Windows exception (a write to address 0x10); "stack": a stack overflow; "freeze":
 * the game stops (its thread sleeps for good). Anything else does nothing. */
void tp_test_crash(const char *kind);

/* Files by UTF-8 path (tp_files.c, built into the tests too). Every path the mods open goes through these:
 * tp_exe_dir() is UTF-8, and Windows' fopen reads paths in the ANSI code page. */
FILE *tp_fopen(const char *path, const char *mode);
FILE *tp_freopen(const char *path, const char *mode, FILE *stream);
int tp_file_info(const char *path, long long *mtime, long long *size);   /* 1 if it is there; -1s if not */
int tp_remove(const char *path);                /* 1 if removed */
int tp_rename(const char *from, const char *to);   /* 1 if renamed (Windows: not over an existing file) */
/* 1 if from now has to's name, replacing a file that was there in one step (a settings file written to a .tmp
 * first, then put in place: a crash leaves the old file or the new one, never an empty one). */
int tp_replace_file(const char *from, const char *to);
int tp_make_dir(const char *path);              /* 1 if it is there now */
int tp_full_path(const char *path, char *out, unsigned cap);   /* absolute, UTF-8 */
/* Calls each(name) for the files in dir whose names start with prefix (names in UTF-8). */
void tp_list_dir(const char *dir, const char *prefix, void (*each)(const char *name, void *ctx), void *ctx);
int tp_env_utf8(const char *name, char *out, size_t cap);   /* an environment variable in UTF-8; 0 if unset */

#endif
