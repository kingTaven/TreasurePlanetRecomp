/* tp_screen.h - the text block the framework draws over the picture (host OSD status)
 * is shared: Debug Info underneath, the console on top. Each frame a layer that wants
 * to be seen calls tp_screen_show with its text; the top one is drawn. A layer that
 * stops calling (its feature is off) is dropped after a quarter of a second. */
#ifndef TP_SCREEN_H
#define TP_SCREEN_H
typedef enum { TP_SCREEN_INFO, TP_SCREEN_CONSOLE, TP_SCREEN_LAYERS } tp_screen_layer;
void tp_screen_show(tp_screen_layer layer, const char *text);
void tp_screen_hide(tp_screen_layer layer);
#endif
