/* tp_console.h - the in-game console: a live log over the game (feature "console").
 * ` opens and closes it, Tab changes the filter, Page Up / Page Down scroll back, End
 * returns to the newest line. */
#ifndef TP_CONSOLE_H
#define TP_CONSOLE_H
void tp_console_activate(void);
void tp_console_frame(void);
void tp_console_off(void);
int tp_console_open(void);
#endif
