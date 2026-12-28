/* tp_ride.h - the character on the race vehicles (solar surfer, longboat). In a race the player
 * is ONE model (board or boat, sail and Jim) animated by raw frame records. crash_ride.bin
 * (tools/crash/crash_ride.py) holds one set per rider animation set. F11 finds the rider by its
 * shape (a model plus 8+ raw-frame records), picks the matching set, builds a copy with Jim's
 * vertex block replaced (ride arena) and points the rider at it. F11 again puts the originals
 * back; a race restart that puts the original model back gets the copy applied again. */
#ifndef TP_RIDE_H
#define TP_RIDE_H
#include <stdint.h>

void tp_ride_notes(void);       /* at activation: what a save state must carry (tp_mem.h) */
int  tp_ride_sane(void);        /* ...and, back from one: its counts are within our tables */
void tp_ride_none(void);        /* a save state without notes: no copy, nobody swapped */
int  tp_ride_on(void);
int  tp_ride_available(void);   /* riding, or a rider with a matching set is in RAM: F11 goes here */
void tp_ride_toggle(void);      /* F11 */
void tp_ride_frame(void);       /* every frame: keep it applied */
void tp_ride_forget(void);      /* F7: put Jim back, drop the loaded file and the copy */
void tp_ride_log_riders(void);  /* log rider-like instances (when nothing matches) */

#endif
