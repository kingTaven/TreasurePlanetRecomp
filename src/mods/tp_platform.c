/* tp_platform.c - SDL implementation of tp_platform.h (see there), and the Windows side of
 * the crash reports (tp_report.c). */
#include "tp_platform.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <io.h>
#include <direct.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#endif
#include <SDL3/SDL.h>
#include <zlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

/* ---- crash reports (tp_report.c) ---------------------------------------------------------- */
extern const char *g_psx_fatal_reason;          /* crash_trace.c: set by a fatal stop, a crash */
const char *tp_fatal_reason(void) { return g_psx_fatal_reason; }

extern void psx_fatal_halt(const char *reason);  /* crash_trace.c */
void tp_test_crash(const char *kind) {
    if (strcmp(kind, "fatal") == 0) {
        psx_fatal_halt("TP_TEST_CRASH=fatal (a crash on purpose, for a test)");
    } else if (strcmp(kind, "seh") == 0) {
        volatile int *bad = (volatile int *)(uintptr_t)0x10u;
        *bad = 1;
    } else if (strcmp(kind, "freeze") == 0) {
        for (;;) {
#ifdef _WIN32
            Sleep(1000);
#else
            sleep(1);
#endif
        }
    }
}

int tp_report_wanted(void) {
#ifdef TP_SETUP_HOST
    return 0;                                   /* the setup host: no game runs in it, and it ends with ExitProcess */
#else
    return getenv("TP_NO_CRASH_REPORTS") == NULL;
#endif
}

unsigned tp_process_id(void) {
#ifdef _WIN32
    return (unsigned)GetCurrentProcessId();
#else
    return (unsigned)getpid();
#endif
}

size_t tp_deflate(const void *in, size_t n, void *out, size_t cap) {
    z_stream zs;
    memset(&zs, 0, sizeof zs);
    if (deflateInit2(&zs, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) return 0;
    zs.next_in = (Bytef *)in;
    zs.avail_in = (uInt)n;
    zs.next_out = (Bytef *)out;
    zs.avail_out = (uInt)cap;
    const int r = deflate(&zs, Z_FINISH);
    const size_t got = zs.total_out;
    deflateEnd(&zs);
    return r == Z_STREAM_END ? got : 0;
}

#ifdef _WIN32
int tp_output_is_free(void) {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    return h == NULL || h == INVALID_HANDLE_VALUE || GetFileType(h) == FILE_TYPE_UNKNOWN;
}

int tp_output_to(const char *path) {
    if (!tp_freopen(path, "a", stdout)) return 0;
    setvbuf(stdout, NULL, _IONBF, 0);           /* a crash keeps every line written before it */
    if (tp_freopen(path, "a", stderr)) setvbuf(stderr, NULL, _IONBF, 0);
    SetStdHandle(STD_OUTPUT_HANDLE, (HANDLE)_get_osfhandle(_fileno(stdout)));
    SetStdHandle(STD_ERROR_HANDLE, (HANDLE)_get_osfhandle(_fileno(stderr)));
    return 1;
}

long long tp_output_size(void) {
    const int fd = _fileno(stdout);
    return fd >= 0 ? _filelengthi64(fd) : -1;
}

int tp_process_alive(unsigned pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
    if (!h) return 0;
    DWORD code = 0;
    int alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
    if (alive) {                                /* and the same program (an id can be reused) */
        wchar_t a[MAX_PATH], b[MAX_PATH];
        DWORD n = MAX_PATH;
        alive = QueryFullProcessImageNameW(h, 0, a, &n) && GetModuleFileNameW(NULL, b, MAX_PATH) && _wcsicmp(a, b) == 0;
    }
    CloseHandle(h);
    return alive;
}

void tp_system_summary(char *out, unsigned cap) {
    size_t n = 0;
    out[0] = '\0';
#define SUM(...) do { if (n < cap) { int k_ = snprintf(out + n, cap - n, __VA_ARGS__); if (k_ > 0) n += (size_t)k_; } } while (0)
    typedef LONG (WINAPI *rtl_get_version)(OSVERSIONINFOW *);
    OSVERSIONINFOW v;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    rtl_get_version get = (rtl_get_version)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (get && get(&v) == 0) SUM("Windows: %lu.%lu build %lu\n", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber);
    char cpu[128] = "";
    DWORD size = sizeof cpu;
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", "ProcessorNameString",
                     RRF_RT_REG_SZ, NULL, cpu, &size) == ERROR_SUCCESS)
        SUM("CPU: %s, %lu threads\n", cpu, (unsigned long)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    MEMORYSTATUSEX m;
    m.dwLength = sizeof m;
    if (GlobalMemoryStatusEx(&m))
        SUM("Memory: %.1f GB (%.1f GB free)\n", m.ullTotalPhys / 1073741824.0, m.ullAvailPhys / 1073741824.0);
    DISPLAY_DEVICEA dd;
    for (DWORD i = 0; ; ++i) {
        memset(&dd, 0, sizeof dd);
        dd.cb = sizeof dd;
        if (!EnumDisplayDevicesA(NULL, i, &dd, 0)) break;
        if (dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)
            SUM("Graphics: %s%s\n", dd.DeviceString, (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) ? " (main screen)" : "");
    }
    DEVMODEA dm;
    memset(&dm, 0, sizeof dm);
    dm.dmSize = sizeof dm;
    if (EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &dm))
        SUM("Main screen: %lux%lu at %lu Hz\n", dm.dmPelsWidth, dm.dmPelsHeight, dm.dmDisplayFrequency);
#undef SUM
}

static wchar_t *tp_wide(const char *s) {        /* UTF-8 to UTF-16, malloc'd */
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = n > 0 ? (wchar_t *)malloc((size_t)n * sizeof *w) : NULL;
    if (w) MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

int tp_ask_report(const char *text, const char *url, const char *file) {
    if (getenv("TP_NO_CRASH_PROMPT")) return 0;  /* unattended runs (tools/sanity) */
    wchar_t *t = tp_wide(text), *u = tp_wide(url);
    const int yes = t && MessageBoxW(NULL, t, L"Treasure Planet Recompiled",
                                     MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND | MB_TOPMOST) == IDYES;
    if (yes) {
        if (u) ShellExecuteW(NULL, L"open", u, NULL, NULL, SW_SHOWNORMAL);
        char args[1200];
        snprintf(args, sizeof args, "/select,\"%s\"", file);
        for (char *c = args + 1; *c; ++c) if (*c == '/') *c = '\\';   /* Explorer wants backslashes */
        wchar_t *a = tp_wide(args);
        if (a) ShellExecuteW(NULL, L"open", L"explorer.exe", a, NULL, SW_SHOWNORMAL);
        free(a);
    }
    free(t);
    free(u);
    return yes;
}
#else
int tp_output_is_free(void) { return 0; }
int tp_output_to(const char *path) { (void)path; return 0; }
long long tp_output_size(void) { return -1; }
int tp_process_alive(unsigned pid) { return pid && kill((pid_t)pid, 0) == 0; }
void tp_system_summary(char *out, unsigned cap) { snprintf(out, cap, "(not Windows)\n"); }
int tp_ask_report(const char *text, const char *url, const char *file) { (void)text; (void)url; (void)file; return 0; }
#endif
