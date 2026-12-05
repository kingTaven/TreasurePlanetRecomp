/* tp_guest.h - small helpers for reading and writing the game's memory.
 * All guest access goes through the framework's psx_mod_read_* / write_*. */
#ifndef TP_GUEST_H
#define TP_GUEST_H
#include <stdint.h>
#include "mod_plugins.h"

static inline uint8_t  tp_r8(uint32_t a)  { return psx_mod_read_byte(a); }
static inline uint16_t tp_r16(uint32_t a) { return psx_mod_read_half(a); }
static inline int16_t  tp_s16(uint32_t a) { return (int16_t)psx_mod_read_half(a); }
static inline uint32_t tp_r32(uint32_t a) { return psx_mod_read_word(a); }
static inline void tp_w8(uint32_t a, uint8_t v)   { psx_mod_write_byte(a, v); }
static inline void tp_w16(uint32_t a, uint16_t v) { psx_mod_write_half(a, v); }
static inline void tp_w32(uint32_t a, uint32_t v) { psx_mod_write_word(a, v); }

/* An address in main RAM (KSEG0, 2 MB) / in our Expansion 1 memory. */
static inline int tp_is_ram(uint32_t a)     { return (a & 0xFFE00000u) == 0x80000000u; }
static inline int tp_is_mod_mem(uint32_t a) { return (a & 0xFFF00000u) == 0x9F000000u; }

void tp_copy_words(uint32_t dst, uint32_t src, uint32_t bytes);
void tp_fill_words(uint32_t dst, uint32_t value, uint32_t bytes);
void tp_write_string(uint32_t dst, const char *s, uint32_t field_size);   /* NUL-padded */

/* An FE07 model record at m (in RAM or our memory). */
int tp_is_model(uint32_t m);
/* The FE03 animation record r (header word) and its frame count / flags. */
int tp_is_record(uint32_t r);
static inline uint32_t tp_rec_frames(uint32_t r) { return psx_mod_read_word(r) & 0xFFFFu; }
static inline uint32_t tp_rec_flags(uint32_t r)  { return psx_mod_read_word(r) >> 24; }

/* A model's seam table (see tp_game.h, model records) and its entry count. */
uint32_t tp_model_seam_ptr(uint32_t model);
uint32_t tp_model_seam_words(uint32_t model);

/* Read a whole file that sits next to the exe into a malloc'd buffer (caller frees).
 * NULL if missing or unreadable; *size gets its length. */
uint8_t *tp_read_exe_file(const char *name, long *size, char *path_out, unsigned path_cap);

/* A NUL-terminated string from guest RAM or our Expansion memory into out (at most n-1
 * characters). Returns its length, or -1 if addr is in neither. */
int tp_guest_string(uint32_t addr, char *out, unsigned n);

/* printf with a format string in guest RAM and the game's own arguments (32-bit words,
 * in order): %d %i %u %x %X %o %c %s %p %% with flags, width and precision (also
 * '*'), length modifiers accepted and ignored. %s reads guest strings. Returns the
 * length written (always NUL-terminated). */
int tp_guest_format(char *out, unsigned n, uint32_t fmt, const uint32_t *args, unsigned nargs);

/* Save guest memory [from, to) to a host file. */
int tp_dump_guest(const char *path, uint32_t from, uint32_t to);

#endif
