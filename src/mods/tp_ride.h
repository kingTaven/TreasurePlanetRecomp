/* tp_ride.h - the character on the race vehicles (solar surfer, longboat).
 *
 * In a race the player is ONE model: board or boat, sail, and Jim, animated by raw
 * frame records. crash_ride.bin (tools/crash/crash_ride.py) holds one SET per rider
 * animation set: the character's triangles and colours for Jim's vertex block and his
 * position in every frame of every record. F11 in a race finds the rider by its shape
 * (a model plus 8+ raw-frame records), picks the set whose vertex count, anchors and
 * frame counts match, builds a copy of the model and records with Jim's block replaced
 * (ride arena) and points the rider at it. F11 again puts the originals back; a race
 * restart that puts the original model back gets the copy applied again. */
#ifndef TP_RIDE_H
#define TP_RIDE_H
#include <stdint.h>

int  tp_ride_on(void);
int  tp_ride_available(void);   /* riding, or a rider with a matching set is in RAM: F11 goes here */
void tp_ride_toggle(void);      /* F11 */
void tp_ride_frame(void);       /* every frame: keep it applied */
void tp_ride_forget(void);      /* F7: put Jim back, drop the loaded file and the copy */
void tp_ride_log_riders(void);  /* log rider-like instances (when nothing matches) */

#endif
