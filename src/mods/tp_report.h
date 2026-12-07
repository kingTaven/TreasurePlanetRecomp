/* tp_report.h - crash reports a player can send (see tp_report.c). */
#ifndef TP_REPORT_H
#define TP_REPORT_H
#include <stddef.h>
#include <stdint.h>

void tp_report_start(void);     /* first thing in the plugin constructor: the last run's report, this run's log */
void tp_report_frame(void);     /* every vblank: the log's size, the kernel watch */

/* For the tests. */
void tp_report_set_root(const char *dir);                   /* where the files are ("" = the working directory) */
void tp_report_set_names(const char *user, const char *pc); /* what is taken out (default: rp_names in tp_report.c) */
void tp_report_add_name(const char *user);                  /* another form of the user's name, taken out too */
void tp_report_reset(void);                                 /* forget this run (log, marker, kernel watch) */
void tp_report_exit(void);                                  /* what the exit hook does */
/* text with the user's name (in a path, or as a word of 4 letters or more) and the PC's name replaced by
 * <user> and <pc>, and whatever folder follows \Users\ (another name, or this one written otherwise) by
 * <user> too, except Windows' own shared ones; malloc'd, *out_len its length */
char *tp_report_scrub(const char *text, size_t len, const char *user, const char *pc, size_t *out_len);
int tp_report_bundle(const char *why, char *zip_path, size_t cap);   /* this run's files into a zip now */

/* A zip in memory: deflated where tp_deflate can, stored where not. */
typedef struct {
    uint8_t *data;
    size_t len, cap;
    uint8_t *dir;               /* the central directory, written at the end */
    size_t dir_len, dir_cap;
    unsigned count;
    int failed;
} tp_zip;
void tp_zip_add(tp_zip *z, const char *name, const void *data, size_t n, long long when);
int tp_zip_save(tp_zip *z, const char *path);   /* writes it; frees either way */
void tp_zip_free(tp_zip *z);
uint32_t tp_crc32(const void *data, size_t n);

#endif
