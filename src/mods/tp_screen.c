/* tp_screen.c - see tp_screen.h */
#include "tp_screen.h"
#include "tp_platform.h"
#include "host_osd.h"
#include <stdio.h>
#include <string.h>

#define TP_SCREEN_TEXT 4096

static struct { int on; uint64_t stamp; char text[TP_SCREEN_TEXT]; } tp_layers[TP_SCREEN_LAYERS];
static char tp_shown[TP_SCREEN_TEXT];

static void tp_screen_present(void) {
    const uint64_t now = tp_time_now();
    const double fresh = 0.25 * tp_time_freq();
    const char *text = "";
    for (int l = TP_SCREEN_LAYERS - 1; l >= 0; --l)
        if (tp_layers[l].on && (double)(now - tp_layers[l].stamp) <= fresh) { text = tp_layers[l].text; break; }
    if (strcmp(text, tp_shown) != 0) {                    /* the framework re-renders on every call */
        snprintf(tp_shown, sizeof tp_shown, "%s", text);
        host_osd_set_status(tp_shown[0] ? tp_shown : NULL);
    }
}

void tp_screen_show(tp_screen_layer layer, const char *text) {
    if ((unsigned)layer >= TP_SCREEN_LAYERS) return;
    tp_layers[layer].on = 1;
    tp_layers[layer].stamp = tp_time_now();
    snprintf(tp_layers[layer].text, sizeof tp_layers[layer].text, "%s", text);
    tp_screen_present();
}

void tp_screen_hide(tp_screen_layer layer) {
    if ((unsigned)layer >= TP_SCREEN_LAYERS) return;
    tp_layers[layer].on = 0;
    tp_screen_present();
}
