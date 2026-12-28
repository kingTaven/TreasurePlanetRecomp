#ifndef TP_ORDER_H
#define TP_ORDER_H
/* Which polygons of a picture show, and which is drawn before which (tp_order.c). For what a mod draws itself */
#include <stdint.h>

#define TP_ORDER_DOT  2                      /* worked out in dots of 2 x 2 of the screen's */
#define TP_ORDER_WIDE 704                    /* at most: 1,408 of the screen's, more than 32:9 has */
#define TP_ORDER_HIGH 120

enum { TP_ORDER_HIDES = 1,                   /* nothing behind it shows through */
       TP_ORDER_KEEP = 2,                    /* drawn even where it is hidden */
       TP_ORDER_SKY = 4 };                   /* behind everything, in TP_BUCKET_LAST */

int      tp_order_room(uint32_t polygons);   /* once: for so many a picture. 0: no memory */
void     tp_order_start(int wide, float cx, float cy, float h);      /* a new picture, in dots; a place in front of the camera (right, down, ahead)
                                              * is seen at cx + right * h / ahead, cy + down * h / ahead */
int      tp_order_covered(const float (*corner)[3]);                 /* a box in front of the camera: hidden by the polygons there are so far */
/* A triangle: where its corners are on screen, their depth, its bucket by that, its number in the file. Its number here: 0, 1, 2, ... */
uint32_t tp_order_add(const float (*at)[2], const float *depth, uint32_t bucket, uint32_t file, uint32_t how);
/* Something the game draws itself: the box around it, in front of the camera; bit 0, 1, 2 of a corner's number: its x, y, z. reach: how far
 * into it a wall may stand and still be behind it */
void     tp_order_thing(const float (*corner)[3], float reach);
uint32_t tp_order_make(void);                /* the order: how many are drawn */
uint32_t tp_order_at(uint32_t place);        /* which one is drawn at that place */
uint32_t tp_order_bucket(uint32_t polygon);  /* the bucket it gets */
int      tp_order_shows(uint32_t polygon);   /* some of it can be seen */
#endif
