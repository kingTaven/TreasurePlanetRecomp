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
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <unistd.h>
#include <dirent.h>
extern char **environ;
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
    SDL_SCANCODE_F5, SDL_SCANCODE_F7, SDL_SCANCODE_F8, SDL_SCANCODE_F9, SDL_SCANCODE_F11, SDL_SCANCODE_F12,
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
static volatile int tp_never_depth = -1;         /* never a depth: the runaway below can't be optimised away */
static int tp_runaway(int depth) {
    volatile char pad[512];
    pad[0] = (char)depth;
    if (depth == tp_never_depth) return 0;
    return tp_runaway(depth + 1) + pad[0];
}
void tp_test_crash(const char *kind) {
    if (strcmp(kind, "fatal") == 0) {
        psx_fatal_halt("TP_TEST_CRASH=fatal (a crash on purpose, for a test)");
    } else if (strcmp(kind, "seh") == 0) {
        volatile int *bad = (volatile int *)(uintptr_t)0x10u;
        *bad = 1;
    } else if (strcmp(kind, "stack") == 0) {
        tp_runaway(0);                          /* a runaway recursion: the stack runs out */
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
    if (getenv("TP_NO_CRASH_PROMPT")) return 0;  /* unattended test runs */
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
/* Linux (and the other POSIX systems): the same reports as on Windows. Nobody reads the output of a game
 * started from the desktop (it goes to the session's journal or nowhere) or from RecompLauncher (its pipe;
 * the Windows build never gets one): the log file takes it. A terminal, a test tool's pipe or a file the
 * player chose keep it. */
int tp_output_is_free(void) {
    struct stat st;
    if (fstat(STDOUT_FILENO, &st) != 0) return 1;                /* closed */
    if (isatty(STDOUT_FILENO)) return 0;                         /* a terminal */
    if (S_ISREG(st.st_mode)) return 0;                           /* game > file.txt */
    if (S_ISFIFO(st.st_mode)) return getenv("RECOMPLAUNCHER") != NULL;   /* a test tool's pipe, or the launcher's */
    return 1;                                                    /* /dev/null, the journal's socket */
}

int tp_output_to(const char *path) {
    const int fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    fflush(stdout);
    fflush(stderr);
    /* The descriptors themselves, not only the C streams: a crash handler's write(2) lands in the log too. */
    const int ok = dup2(fd, STDOUT_FILENO) >= 0 && dup2(fd, STDERR_FILENO) >= 0;
    close(fd);
    setvbuf(stdout, NULL, _IONBF, 0);           /* a crash keeps every line written before it */
    setvbuf(stderr, NULL, _IONBF, 0);
    return ok;
}

long long tp_output_size(void) {
    struct stat st;
    return fstat(STDOUT_FILENO, &st) == 0 && S_ISREG(st.st_mode) ? (long long)st.st_size : -1;
}

int tp_process_alive(unsigned pid) {
    /* Another user's process (EPERM) is never this game: after a crash and a reboot the old id often belongs to
     * a system process, and counting it alive would skip every later start's report and log. */
    if (!pid || kill((pid_t)pid, 0) != 0) return 0;
    char link[64], a[1024], b[1024];             /* and the same program (an id can be reused) */
    snprintf(link, sizeof link, "/proc/%u/exe", pid);
    const ssize_t na = readlink(link, a, sizeof a - 1u), nb = readlink("/proc/self/exe", b, sizeof b - 1u);
    if (na <= 0 || nb <= 0) return 1;            /* no /proc to ask: alive is all we know */
    a[na] = b[nb] = '\0';
    return strcmp(a, b) == 0;
}

static int tp_read_small(const char *path, char *out, size_t cap) {   /* a small text file; 0 if missing */
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    const size_t n = fread(out, 1, cap - 1u, f);
    fclose(f);
    out[n] = '\0';
    return n > 0;
}

static int tp_line_value(const char *text, const char *key, char *out, size_t cap) {   /* "key<sep>value" */
    const size_t kl = strlen(key);
    for (const char *p = text; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) {
        if (strncmp(p, key, kl) != 0) continue;
        const char *v = p + kl;
        while (*v == ' ' || *v == '\t' || *v == ':' || *v == '=') ++v;
        if (*v == '"') ++v;
        size_t n = 0;
        while (v[n] && v[n] != '\n' && n + 1u < cap) { out[n] = v[n]; ++n; }
        while (n && (out[n - 1] == '"' || out[n - 1] == ' ' || out[n - 1] == '\r')) --n;
        out[n] = '\0';
        return n > 0;
    }
    return 0;
}

static unsigned tp_hex_file(const char *path) {
    char t[32];
    return tp_read_small(path, t, sizeof t) ? (unsigned)strtoul(t, NULL, 16) : 0u;
}

void tp_system_summary(char *out, unsigned cap) {
    size_t n = 0;
    out[0] = '\0';
#define SUM(...) do { if (n < cap) { int k_ = snprintf(out + n, cap - n, __VA_ARGS__); if (k_ > 0) n += (size_t)k_; } } while (0)
    char *buf = (char *)malloc(65536);
    if (!buf) return;
    char v[256], w[256];
    struct utsname u;
    const int have_u = uname(&u) == 0;
    if (tp_read_small("/etc/os-release", buf, 4096) && tp_line_value(buf, "PRETTY_NAME", v, sizeof v))
        SUM("Linux: %s", v);
    else
        SUM("Linux: (unknown distribution)");
    if (have_u) SUM(", kernel %s %s", u.release, u.machine);
    SUM("\n");
    if (tp_read_small("/sys/devices/virtual/dmi/id/product_name", w, sizeof w)) {
        w[strcspn(w, "\r\n")] = '\0';
        if (strcmp(w, "Jupiter") == 0 || strcmp(w, "Galileo") == 0) SUM("Device: Steam Deck (%s)\n", w);
    }
    const char *de = getenv("XDG_CURRENT_DESKTOP"), *st = getenv("XDG_SESSION_TYPE");
    SUM("Desktop: %s, %s session%s%s\n", de && de[0] ? de : "(none)", st && st[0] ? st : "unknown",
        getenv("WAYLAND_DISPLAY") ? ", Wayland" : "", getenv("DISPLAY") ? ", X11" : "");
    if (getenv("WSL_DISTRO_NAME")) SUM("Running in: WSL (Windows Subsystem for Linux)\n");
    if (getenv("SteamDeck") || getenv("SteamGameId") || getenv("SteamAppId")) SUM("Started from: Steam\n");
    else if (getenv("RECOMPLAUNCHER")) SUM("Started from: RecompLauncher\n");
    if (getenv("APPIMAGE") || getenv("TPR_APPIMAGE")) SUM("Package: AppImage\n");
    else if (getenv("FLATPAK_ID")) SUM("Package: Flatpak\n");
    if (SDL_WasInit(SDL_INIT_VIDEO)) {
        const char *drv = SDL_GetCurrentVideoDriver();
        if (drv) SUM("Video driver (SDL): %s\n", drv);
    }
    if (tp_read_small("/proc/cpuinfo", buf, 65536) && tp_line_value(buf, "model name", v, sizeof v))
        SUM("CPU: %s, %ld threads\n", v, sysconf(_SC_NPROCESSORS_ONLN));
    if (tp_read_small("/proc/meminfo", buf, 8192)) {
        const long long total = tp_line_value(buf, "MemTotal", v, sizeof v) ? strtoll(v, NULL, 10) : 0;
        const long long avail = tp_line_value(buf, "MemAvailable", w, sizeof w) ? strtoll(w, NULL, 10) : 0;
        if (total > 0) SUM("Memory: %.1f GB (%.1f GB free)\n", total / 1048576.0, avail / 1048576.0);
    }
    DIR *d = opendir("/sys/class/drm");                     /* every graphics card: maker, chip, driver */
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (strncmp(e->d_name, "card", 4) != 0 || strchr(e->d_name, '-')) continue;   /* not card0-DP-1 */
            char p[512], link[512];
            snprintf(p, sizeof p, "/sys/class/drm/%s/device/vendor", e->d_name);
            const unsigned ven = tp_hex_file(p);
            snprintf(p, sizeof p, "/sys/class/drm/%s/device/device", e->d_name);
            const unsigned dev = tp_hex_file(p);
            if (!ven) continue;
            snprintf(p, sizeof p, "/sys/class/drm/%s/device/driver", e->d_name);
            const ssize_t ln = readlink(p, link, sizeof link - 1u);
            const char *drv = "?";
            if (ln > 0) { link[ln] = '\0'; drv = strrchr(link, '/') ? strrchr(link, '/') + 1 : link; }
            SUM("Graphics: %s (PCI %04x:%04x, driver %s)\n",
                ven == 0x1002u ? "AMD" : ven == 0x10DEu ? "NVIDIA" : ven == 0x8086u ? "Intel" : "other", ven, dev, drv);
        }
        closedir(d);
    }
    if (SDL_WasInit(SDL_INIT_VIDEO)) {
        const SDL_DisplayMode *m = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
        if (m) SUM("Main screen: %dx%d at %.0f Hz\n", m->w, m->h, (double)m->refresh_rate);
    }
    free(buf);
#undef SUM
}

/* A program and its arguments, waited for; 1 if it ran and ended with code 0. The game's own environment
 * minus what an AppImage or the compiler pack put in front (a browser started by xdg-open must not load
 * their libraries). */
static int tp_run_wait(char *const argv[]) {
    pid_t pid;
    const char *keep = getenv("LD_LIBRARY_PATH");
    char *saved = keep ? strdup(keep) : NULL;
    unsetenv("LD_LIBRARY_PATH");
    const int rc = posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ);
    if (saved) { setenv("LD_LIBRARY_PATH", saved, 1); free(saved); }
    if (rc != 0) return 0;
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) { }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static void tp_file_url(const char *path, char *out, size_t cap) {   /* file:///a%20b/c */
    static const char hex[] = "0123456789ABCDEF";
    size_t o = (size_t)snprintf(out, cap, "file://");
    for (const unsigned char *p = (const unsigned char *)path; *p && o + 4u < cap; ++p) {
        if (isalnum(*p) || strchr("/-._~", *p)) out[o++] = (char)*p;
        else { out[o++] = '%'; out[o++] = hex[*p >> 4]; out[o++] = hex[*p & 15u]; }
    }
    out[o] = '\0';
}

/* The folder with the zip selected (the desktop's file manager over D-Bus, as Dolphin, Nautilus and Thunar
 * answer), else the folder itself. */
static void tp_show_file(const char *file) {
    char url[2048], arg[2100];
    tp_file_url(file, url, sizeof url);
    snprintf(arg, sizeof arg, "array:string:%s", url);
    char *show[] = { "dbus-send", "--session", "--print-reply", "--dest=org.freedesktop.FileManager1",
                     "--type=method_call", "/org/freedesktop/FileManager1", "org.freedesktop.FileManager1.ShowItems",
                     arg, "string:", NULL };
    if (tp_run_wait(show)) return;
    char *cut = strrchr(url, '/');
    if (cut) cut[1] = '\0';
    char *open_dir[] = { "xdg-open", url, NULL };
    if (!tp_run_wait(open_dir)) (void)SDL_OpenURL(url);
}

static void tp_open_url(const char *url) {
    char *open_url[] = { "xdg-open", (char *)url, NULL };
    if (!tp_run_wait(open_url)) (void)SDL_OpenURL(url);
}

/* Yes or No. SDL's own box (X11, or zenity under Wayland); where neither works, as on a KDE desktop with
 * Wayland only, kdialog. -1: no box could be shown. */
static int tp_yes_no(const char *title, const char *text) {
    const SDL_MessageBoxButtonData buttons[] = {
        { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Yes" },
        { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "No" },
    };
    SDL_MessageBoxData box;
    SDL_zero(box);
    box.flags = SDL_MESSAGEBOX_WARNING;
    box.title = title;
    box.message = text;
    box.numbuttons = 2;
    box.buttons = buttons;
    int hit = -1;
    if (SDL_ShowMessageBox(&box, &hit)) return hit == 1;
    char *kd[] = { "kdialog", "--title", (char *)title, "--warningyesno", (char *)text, NULL };
    pid_t pid;
    if (posix_spawnp(&pid, kd[0], NULL, NULL, kd, environ) != 0) return -1;
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) { }
    if (!WIFEXITED(status) || WEXITSTATUS(status) > 1) return -1;   /* not there (127) or failed */
    return WEXITSTATUS(status) == 0;
}

int tp_ask_report(const char *text, const char *url, const char *file) {
    if (getenv("TP_NO_CRASH_PROMPT")) return 0;  /* unattended test runs */
    const int yes = tp_yes_no("Treasure Planet Recompiled", text);
    if (yes < 0) {                               /* no way to ask: the log says where the zip is */
        fprintf(stderr, "TreasurePlanet: a crash report was saved: %s\n  report it at %s\n", file, url);
        return 0;
    }
    if (yes) {
        tp_open_url(url);
        tp_show_file(file);
    }
    return yes;
}
#endif

int tp_in_background(int (*work)(void *), const char *name) {
    SDL_Thread *t = SDL_CreateThread(work, name, NULL);
    if (!t) return 0;
    SDL_DetachThread(t);
    return 1;
}
