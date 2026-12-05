/* tp_platform.c - SDL implementation of tp_platform.h (see there). */
#include "tp_platform.h"
#include <SDL3/SDL.h>
#ifdef TP_HAVE_DEVICE_TRACE      /* set by CMakeLists.txt when the framework has the ring */
#include "device_trace.h"
#endif

static const SDL_Scancode tp_scancodes[TP_KEY_COUNT] = {
    SDL_SCANCODE_F5, SDL_SCANCODE_F7, SDL_SCANCODE_F8, SDL_SCANCODE_F11, SDL_SCANCODE_F12,
    SDL_SCANCODE_GRAVE, SDL_SCANCODE_TAB, SDL_SCANCODE_PAGEUP, SDL_SCANCODE_PAGEDOWN, SDL_SCANCODE_END,
};

int tp_key_down(tp_key k) {
    const bool *ks = SDL_GetKeyboardState(NULL);
    return ks && k < TP_KEY_COUNT && ks[tp_scancodes[k]];
}
int tp_key_pressed(tp_key k, tp_edge *e) {
    const int down = tp_key_down(k), pressed = down && !e->was;
    e->was = down;
    return pressed;
}
int tp_shift_held(void) { return (SDL_GetModState() & SDL_KMOD_SHIFT) != 0; }

unsigned tp_stick_clicks(void) {
    int n = 0;
    unsigned b = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    if (!ids) return 0;
    for (int i = 0; i < n; ++i) {
        SDL_Gamepad *g = SDL_GetGamepadFromID(ids[i]);
        if (!g) continue;
        if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_LEFT_STICK))  b |= 1u;
        if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_RIGHT_STICK)) b |= 2u;
    }
    SDL_free(ids);
    return b;
}

const char *tp_exe_dir(void) {
    const char *p = SDL_GetBasePath();              /* SDL3: cached, not freed */
    return p ? p : "";
}
uint64_t tp_time_now(void) { return SDL_GetPerformanceCounter(); }
double tp_time_freq(void) { return (double)SDL_GetPerformanceFrequency(); }

void tp_request_quit(void) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_QUIT;
    (void)SDL_PushEvent(&ev);
}

#ifdef TP_HAVE_DEVICE_TRACE
int tp_disc_known(void) { return 1; }
unsigned tp_disc_events(void) {
    static int primed = 0;
    static uint64_t last = 0;
    static DevEvent ev[256];
    if (!device_trace_is_armed()) device_trace_arm(1);
    const uint32_t n = device_trace_get(ev, 256u);
    unsigned count = 0;
    uint64_t newest = last;
    for (uint32_t i = 0; i < n; ++i) {                /* oldest first; seq grows by one per event */
        if (ev[i].seq > newest) newest = ev[i].seq;
        if (primed && ev[i].seq > last && ev[i].source == DEV_IRQ_CDROM) ++count;
    }
    if (n) { last = newest; primed = 1; }            /* the first call only finds where we are */
    return count;
}
#else
int tp_disc_known(void) { return 0; }
unsigned tp_disc_events(void) { return 0; }
#endif
