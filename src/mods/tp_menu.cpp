/* tp_menu.cpp -- the settings menu in the game: F10, or Select + L3 on a controller.
 *
 * It implements the framework's menu contract (psx_menu_host.h). The panel takes the left of the window and leaves the
 * game's picture beside it untouched, so that a changed setting shows at once: the framework applies the picture's
 * settings to the running renderer, and the held game draws a few silent frames (PsxMenuHost.redraw). Names, choices
 * and help texts are the launcher's own (recomplauncher.json); both write the same files, so each shows what the other
 * chose. Mods that need memory or files from the start are marked: they begin with the game's next start.
 *
 * The main thread handles input and values, the drawing thread only reads the finished texts: both under one lock.
 * Without OpenGL (the Software renderer) the framework's small menu stays. */
#include "psx_menu_host.h"
#include "host_osd.h"
#include "psx_keybinds.h"
#include "psx_padmap.h"
#include "psx_player_file.h"
#include "tp_autosave.h"
#include "tp_feats.h"
#include "tp_live.h"
#include "imgui.h"
#include "backends/imgui_impl_opengl3.h"
#if defined(PSX_SDL3)
#include <SDL3/SDL.h>
#else
#include <SDL.h>
#endif
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
extern "C" {
#include "tp_log.h"
const char *tp_exe_dir(void);
int  tp_widescreen_get(void);
int  tp_wide_shape_get(void);
int  tp_wide_shape_put(int shape);
int  tp_exact_speed_get(void);
int  tp_exact_speed_put(int on);
int  tp_autosave_get(void);
int  tp_autosave_put(int on);
void tp_menu_hint_over(void);
int  psx_mod_feature_selected(const char *package_id, const char *feature_id);
}

namespace {

enum Kind { SETTING, SESSION, WIDE, EXACT, MOD, HOLD, AUTO, GOBACK, STANDARD, RESUME, RESTART, LAUNCHER, QUIT, DEVICE, BIND, UNBIND, EARNED, NEWS, FEAT };
struct Choice { const char *label, *value; };
struct Row {
    Kind kind;
    const char *label, *help;
    const char *id;                 /* the setting, the mod's package, or the button's name in keybinds.ini and input.ini */
    const char *feature;
    const Choice *choices;
    int count, session, step;
    /* What is shown, made on the main thread. */
    char text[40];
    int at;                         /* which choice, -1: another value */
    bool later;                     /* changed here, begins with the next start */
};

const Choice kOffOn[] = {{"Off", "false"}, {"On", "true"}};
const Choice kWide[] = {{"Off (4:3)", "0"}, {"On (16:9)", "1"}, {"On (16:10)", "2"}, {"On (21:9)", "3"}};
const Choice kScale[] = {{"1x (native)", "1x"}, {"2x", "2x"}, {"3x", "3x"}, {"4x", "4x"}, {"8x", "8x"}};
const Choice kEdges[] = {{"Off", "off"}, {"On", "fxaa"}, {"High quality", "fxaa_hq"}};
const Choice kFilter[] = {{"Nearest", "nearest"}, {"Bilinear", "bilinear"}};
const Choice kColors[] = {{"Raw", "raw"}, {"CRT", "crt"}, {"Composite", "composite"}, {"Trinitron", "trinitron"}};
const Choice kWindow[] = {{"Window", "0"}, {"Full screen (borderless)", "1"}, {"Full screen (exclusive)", "2"}};
const Choice kWidth[] = {{"640 wide", "640"}, {"960 wide", "960"}, {"1280 wide", "1280"}, {"1600 wide", "1600"}, {"1920 wide", "1920"}, {"2560 wide", "2560"}};
const Choice kVsync[] = {{"On", "on"}, {"Off", "immediate"}, {"Adaptive", "adaptive"}};
const Choice kAudio[] = {{"Standard", "false"}, {"High", "true"}};

#define OF(c) c, (int)(sizeof c / sizeof *c), 0, 0, "", -1, false
#define SET(label, id, c, help) {SETTING, label, help, id, nullptr, OF(c)}
#define NUM(label, what, top, step, help) {SESSION, label, help, nullptr, nullptr, nullptr, top, what, step, "", -1, false}
#define MODS(label, package, feature, help) {MOD, label, help, package, feature, OF(kOffOn)}
#define ACT(kind, label, help) {kind, label, help, nullptr, nullptr, nullptr, 0, 0, 0, "", -1, false}
#define OURS "treasureplanet.debug"
#define PS1(label, name) {BIND, label, "Press Enter or Cross, then the new one. If it already does something else, the two swap.", name, nullptr, nullptr, 0, 0, 0, "", -1, false}
const Choice kDevice[] = {{"Keyboard", "0"}, {"Controller", "1"}};

Row kPicture[] = {
    {WIDE, "Widescreen", "Wide levels, menus and HUD: 16:9, 16:10 for a Steam Deck and many laptops, or 21:9 for an ultrawide screen. Off is the PlayStation's own 4:3.", nullptr, nullptr, OF(kWide)},
    SET("Internal resolution", "video.internal_resolution", kScale, "How many times the PlayStation's resolution the game draws at. Higher is sharper and needs a faster graphics card."),
    SET("Wobble fix", "video.wobble_fix", kOffOn, "Keeps shapes and textures from swimming and bending as the view moves. Off brings the PlayStation's wobble back. The shapes need 2x or more."),
    SET("Smooth edges", "video.antialiasing_mode", kEdges, "Softens the stair steps along the edges of shapes."),
    SET("Smooth scaling", "video.antialiasing", kOffOn, "Smooths the picture when it's scaled to your window."),
    SET("Texture filtering", "video.texture_filtering", kFilter, "Nearest keeps the PlayStation's sharp pixels. Bilinear smooths them."),
    SET("Video filtering", "video.fmv_filter", kFilter, "How the cutscene videos are scaled."),
    SET("Screen colors", "video.crt_filter", kColors, "Raw shows the exact colors. The others copy a TV's look."),
    SET("Scanlines", "video.scanlines", kOffOn, "Dark lines between the picture's lines, as on an old TV."),
    ACT(STANDARD, "Back to the standard picture", "Everything on this page as it was when you first started the game. Widescreen stays as it is."),
};
Row kDisplay[] = {
    SET("Window mode", "video.fullscreen", kWindow, "Borderless covers the screen and lets you switch to other programs quickly. Under Windows, exclusive stays at 60 frames a second."),
    SET("Window size", "video.window_width", kWidth, "How big the window is when the game isn't in full screen. You can also drag its edge."),
    SET("V-Sync", "video.vsync", kVsync, "On stops tearing. Off has the least input lag. The game's speed is the same either way."),
    {EXACT, "Exact speed", "For a 60 Hz screen, which runs the game 0.3% faster than a PlayStation. On keeps the PlayStation's speed, and one picture shows twice about every 5 seconds.", nullptr, nullptr, OF(kOffOn)},
};
Row kSound[] = {
    NUM("Volume", PSX_MENU_SESSION_VOLUME, 100, 5, "How loud everything is. The game's own Options have the music and the effects apart."),
    SET("Audio quality", "audio.spu_hq", kAudio, "High smooths the sound's resampling. Standard is the PlayStation's own."),
};
Row kMods[] = {
    MODS("60 FPS (Smooth Motion)", OURS, "smooth-motion", "Everything moves at 60 frames a second instead of 30, in levels, races and menus. The game itself runs exactly as before. Not for timed runs."),
    MODS("Match the Screen", OURS, "match-screen", "With 60 FPS on, a faster screen gets as many frames a second as it can show: 90, 120, 144, 165 and more. Off stays at 60 and needs less processor time."),
    MODS("Steady Speed", OURS, "steady-speed", "Takes the PlayStation's slowdown out of busy places. It changes the game's timing a little, so not for timed runs. Experimental."),
    MODS("Level Select", OURS, "level-select", "Adds Level Select to the pause menu: any level, the Hub, the attract demos or the credits."),
    MODS("Instant Title", OURS, "instant-title", "Starts straight at the title menu, without its loading screen. Levels keep theirs."),
    MODS("Fast Loading", "psx.enhancement.fast-loading", "fast-loading", "Shorter loading screens: the game runs up to 4 times as fast while it reads from the disc."),
    MODS("CD Speed", "psx.enhancement.cd-speed", "cd-speed", "The disc drive reads 4 times as fast. It saves little time: the game keeps each loading screen up for about 9 seconds anyway."),
    MODS("FPS Counter", "psx.presentation.fps-counter", "fps-counter", "Shows the frame rate and the game speed (1.00x is normal) over the picture. F hides and shows it."),
    MODS("HD Texture Packs", "psx.enhancement.hd-textures", "hd-textures", "Shows the pictures of a texture pack from your game folder. The README says where to put them."),
    MODS("Playable Replays", "psx.integration.playable-replays", "playable-replays", "Saves what you play as a replay file in saves/replays when you quit."),
    MODS("Crash Bandicoot (F11)", OURS, "characters", "F11 swaps Jim for Crash Bandicoot. Needs your own Crash Bandicoot disc: run Add-Crash-Bandicoot in the game folder once."),
};
Row kPractice[] = {
    MODS("Unlock All Levels", OURS, "all-levels", "The developers' own option: every level is selectable."),
    MODS("Start Level", OURS, "start-level", "Adds Warp to... under Start on the title screen: Left and Right pick a level. Experimental."),
    MODS("FlyCam (L3 + R3)", OURS, "flycam", "The developers' free camera: click both sticks in a level to fly it, and again to return to Jim. Experimental."),
    MODS("Debug Info", OURS, "debug-info", "FPS, frame time, level, menu and widescreen state on top of the picture."),
    MODS("Invulnerability", OURS, "invuln", "The developers' Invuln option. Experimental."),
    MODS("Ammo", OURS, "ammo", "The game's published infinite musket ammunition cheat. Experimental."),
    MODS("No Clock on Race Levels", OURS, "no-race-clock", "The developers' option that removes the clock of the race levels. Changes gameplay. Experimental."),
    MODS("Console (` key)", OURS, "console", "A live log over the game: what it loads, how long levels take and the developers' own messages."),
    MODS("Research Tools", OURS, "research", "For reverse engineering: logs every button and unexpected change. Experimental."),
};
Row kGame[] = {
    ACT(RESUME, "Resume", "Back to the game."),
    ACT(GOBACK, "Go back to", "The start of that level, kept by the autosave; left and right show the last three. Enter or Cross goes there, and what you did since then is lost."),
    {AUTO, "Autosave", "Keeps the start of every level by itself, so you can go back there: after a crash, or when you forgot to save. It never touches your own saves.", nullptr, nullptr, OF(kOffOn)},
    {HOLD, "Pause while this menu is open", "Off lets the game run on behind the menu. Your buttons still go to the menu only.", nullptr, nullptr, OF(kOffOn)},
    ACT(RESTART, "Restart the game", "Starts again from the beginning, with every mod you switched on. What you haven't saved is lost."),
    ACT(LAUNCHER, "Back to the launcher", "Ends the game and opens the launcher: controls, memory cards and everything else. What you haven't saved is lost."),
    ACT(QUIT, "Quit to desktop", "Ends the game. What you haven't saved is lost."),
};
Row kControls[] = {
    {DEVICE, "Show", "The keyboard's keys, or the buttons of the controller you used last.", nullptr, nullptr, OF(kDevice)},
    PS1("Cross", "cross"), PS1("Circle", "circle"), PS1("Square", "square"), PS1("Triangle", "triangle"),
    PS1("L1", "l1"), PS1("R1", "r1"), PS1("L2", "l2"), PS1("R2", "r2"), PS1("L3 (left stick click)", "l3"), PS1("R3 (right stick click)", "r3"),
    PS1("Start", "start"), PS1("Select", "select"),
    PS1("D-pad up", "up"), PS1("D-pad down", "down"), PS1("D-pad left", "left"), PS1("D-pad right", "right"),
    PS1("Left stick up", "ls_up"), PS1("Left stick down", "ls_down"), PS1("Left stick left", "ls_left"), PS1("Left stick right", "ls_right"),
    PS1("Right stick up", "rs_up"), PS1("Right stick down", "rs_down"), PS1("Right stick left", "rs_left"), PS1("Right stick right", "rs_right"),
    ACT(UNBIND, "All back to the standard", "Every key or button of this list as it was when you first started the game."),
};
/* Achievements: the page's first two rows, then one for each, filled in by read_feats() */
constexpr int kFeatRows = 2;
Row kFeats[kFeatRows + TP_FEATS] = {
    {EARNED, "Earned", nullptr, nullptr, nullptr, nullptr, 0},
    {NEWS, "Messages", "A short message at the top of the picture when you earn one.", nullptr, nullptr, OF(kOffOn)},
};
char g_feat_help[TP_FEATS][160];
struct Page { const char *title; Row *rows; int count; };
#define PAGE(title, rows) {title, rows, (int)(sizeof rows / sizeof *rows)}
Page kPages[] = {PAGE("Picture", kPicture), PAGE("Display", kDisplay), PAGE("Sound", kSound), PAGE("Controls", kControls),
                 PAGE("Mods", kMods), PAGE("Practice", kPractice), PAGE("Achievements", kFeats), PAGE("Game", kGame)};
constexpr int kPageCount = (int)(sizeof kPages / sizeof *kPages), kRowsShown = 12;

std::mutex g_mu;
const PsxMenuHost *g_host;
bool g_open, g_paused, g_hold = true, g_sure, g_pad;    /* g_sure: an action was chosen once and waits for the second press */
int g_page, g_row;
unsigned g_held;                                        /* controller buttons that are down */
int g_stick;                                            /* the left stick's direction: 0, or 1 to 4 */
Row *g_wait;                                            /* this row's button waits for its new key or controller button */
unsigned long long g_wait_end;
bool g_taken;                                           /* it was given a key that the recomp itself uses */
bool g_buttons;                                         /* the Controls page shows the controller, not the keyboard */
unsigned g_pad_id;                                      /* the controller used last (SDL's number) */
PSXRecompV4::ControllerMap g_map;                       /* its buttons, as input.ini has them */
ImGuiContext *g_ctx;                                    /* the drawing thread's */
ImFont *g_font, *g_bold;
bool g_gl;
int g_font_h;

Row &row() { return kPages[g_page].rows[g_row]; }

void show(Row &r, int at, const char *other) {
    r.at = at;
    std::snprintf(r.text, sizeof r.text, "%s", at >= 0 && r.choices ? r.choices[at].label : other);
}
int find(const Row &r, const char *value) {
    for (int i = 0; i < r.count; ++i) if (!std::strcmp(r.choices[i].value, value)) return i;
    return -1;
}
/* ---- Keys and buttons ---- */
std::filesystem::path input_ini() {
    const std::string dir = tp_exe_dir();
    return std::filesystem::path(std::u8string(dir.begin(), dir.end())) / "input.ini";
}
std::string input_text() {
    std::ifstream in(input_ini(), std::ios::binary);
    const std::string t((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return t.empty() ? PSXRecompV4::input_ini_default_text() : t;
}
unsigned pad_id() {
#if defined(PSX_SDL3)
    if (g_pad_id && SDL_IsGamepad(g_pad_id)) return g_pad_id;
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    const unsigned id = ids && n > 0 ? ids[0] : 0;
    SDL_free(ids);
    return id;
#else
    return 0;
#endif
}
std::string pad_guid() {
    char g[64] = "";
#if defined(PSX_SDL3)
    if (const unsigned id = pad_id()) SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), g, (int)sizeof g);
#endif
    return g;
}
void read_map() {
    PSXRecompV4::InputIni ini = PSXRecompV4::input_ini_parse(input_text());
    const auto own = ini.own.find(pad_guid());
    g_map = own != ini.own.end() ? own->second : ini.shared;
}
/* What the button is called on this controller. */
std::string pad_name(const PSXRecompV4::ControllerSource &s) {
    static const char *const kLetters[] = {"A", "B", "X", "Y", "Back", "Guide", "Start", "Left stick click", "Right stick click", "LB", "RB",
                                           "D-pad up", "D-pad down", "D-pad left", "D-pad right"};
    static const char *const kShapes[] = {"Cross", "Circle", "Square", "Triangle", "Select", "PS", "Start", "L3", "R3", "L1", "R1"};
    static const char *const kAxes[][2] = {{"Left stick left", "Left stick right"}, {"Left stick up", "Left stick down"},
                                           {"Right stick left", "Right stick right"}, {"Right stick up", "Right stick down"}};
    using Kind = PSXRecompV4::ControllerSource::Kind;
    bool ps = false;
#if defined(PSX_SDL3)
    const SDL_GamepadType type = SDL_GetGamepadTypeForID(pad_id());
    ps = type == SDL_GAMEPAD_TYPE_PS3 || type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5;
#endif
    if (s.letter) return std::string(1, s.letter);
    if (s.kind == Kind::Button && s.id >= 0 && s.id < 15) return ps && s.id < 11 ? kShapes[s.id] : kLetters[s.id];
    if (s.id == 4 || s.id == 5) return ps ? (s.id == 4 ? "L2" : "R2") : s.id == 4 ? "LT" : "RT";
    return s.id >= 0 && s.id < 4 ? kAxes[s.id][s.kind == Kind::AxisPositive] : "?";
}
int key_index(const Row &r) {
    for (int i = 0; i < psx_keybinds_button_count(); ++i) if (!std::strcmp(psx_keybinds_button_name(i), r.id)) return i;
    return 0;
}
std::string key_name(SDL_Scancode sc) {
    if (sc == SDL_SCANCODE_UNKNOWN) return "";
    return PSXKB_IS_MOUSE_SC(sc) ? "Mouse " + std::to_string((int)sc - PSXKB_MOUSE_SC_BASE) : SDL_GetScancodeName(sc);
}
void read_bind(Row &r) {
    std::string t;
    const auto add = [&t](const std::string &name) { if (!name.empty()) t += (t.empty() ? "" : ", ") + name; };
    if (g_buttons) {
        for (const auto &e : g_map) if (!std::strcmp(e.ini_name, r.id)) for (const auto &s : e.sources) add(pad_name(s));
    } else {
        add(key_name(psx_keybinds_get_button(1, key_index(r))));
        add(key_name(psx_keybinds_get_button_alt(1, key_index(r))));
    }
    std::snprintf(r.text, sizeof r.text, "%s", t.empty() ? "None" : t.c_str());
}
void read_controls() { if (g_buttons) read_map(); for (Row &r : kControls) if (r.kind == BIND) read_bind(r); }

void bind_key(const Row &r, SDL_Scancode sc) {
    const int mine = key_index(r);
    const SDL_Scancode had = psx_keybinds_get_button(1, mine);
    if (sc == had) return;
    for (int i = 0; i < psx_keybinds_button_count(); ++i) {
        if (psx_keybinds_get_button_alt(1, i) == sc) psx_keybinds_set_button_alt(1, i, SDL_SCANCODE_UNKNOWN);
        if (psx_keybinds_get_button(1, i) == sc) psx_keybinds_set_button(1, i, had);
    }
    psx_keybinds_set_button(1, mine, sc);
    psx_keybinds_save();
    tp_log(TPL_DEBUG, "key for %s: %s", r.id, SDL_GetScancodeName(sc));
}
void save_input(const std::string &now) {
    if (now != input_text() && psx::write_player_file(input_ini(), now) && g_host->reload_bindings) g_host->reload_bindings();
}
void bind_button(const Row &r, const PSXRecompV4::ControllerSource &s) {
    save_input(PSXRecompV4::input_ini_bind(input_text(), pad_guid(), r.id, s));
    tp_log(TPL_DEBUG, "button for %s: %s", r.id, pad_name(s).c_str());
}
void standard_controls() {
    if (g_buttons) save_input(PSXRecompV4::input_ini_standard(input_text(), pad_guid()));
    else { psx_keybinds_reset_player(1); psx_keybinds_save(); }
    read_controls();
}

void read(Row &r) {
    char v[64] = "";
    int n = 0;
    switch (r.kind) {
    case WIDE: show(r, tp_wide_shape_get(), ""); break;
    case EXACT: show(r, tp_exact_speed_get() ? 1 : 0, ""); break;
    case HOLD: show(r, g_hold ? 1 : 0, ""); break;
    case AUTO: show(r, tp_autosave_get() ? 1 : 0, ""); break;
    case GOBACK: {
        const int kept = tp_autosave_count();
        r.at = kept ? std::min(std::max(r.at, 0), kept - 1) : 0;
        if (!tp_autosave_text(r.at, v, sizeof v)) std::snprintf(v, sizeof v, "None yet");
        std::snprintf(r.text, sizeof r.text, "%s", v);
        break; }
    case DEVICE: show(r, g_buttons ? 1 : 0, ""); break;
    case BIND: break;                                   /* read_controls() */
    case NEWS: show(r, tp_feats_messages_get(), ""); break;
    case EARNED: case FEAT: break;                      /* read_feats() */
    case SETTING:
        if (!g_host->setting_get || !g_host->setting_get(r.id, v, sizeof v)) std::snprintf(v, sizeof v, "?");
        show(r, find(r, v), v);
        break;
    case SESSION:
        if (g_host->session_get && g_host->session_get(r.session, &n)) std::snprintf(v, sizeof v, "%d %%", n);
        r.at = n;
        std::snprintf(r.text, sizeof r.text, "%s", v);
        break;
    case MOD: {
        const int live = tp_live_get(r.id, r.feature);
        if (!r.later) show(r, live >= 0 ? live : psx_mod_feature_selected(r.id, r.feature) ? 1 : 0, "");
        break; }
    default: r.text[0] = 0; break;
    }
}
void read_feats() {
    kFeats[0].help = tp_feats_helped() ? "None are given while Invulnerability, Ammo or No Clock is on (the Practice page)." :
                                         "The game's own record decides, so what you found with an older version counts as soon as you play that save.";
    std::snprintf(kFeats[0].text, sizeof kFeats[0].text, "%d of %d", tp_feats_done(), TP_FEATS);
    for (int i = 0; i < TP_FEATS; ++i) {
        Row &r = kFeats[kFeatRows + i];
        tp_feat_how(i, g_feat_help[i], sizeof g_feat_help[i]);
        r.kind = FEAT;
        r.label = tp_feat_name(i);
        r.help = g_feat_help[i];
        r.at = tp_feat_state(i, r.text, sizeof r.text);
    }
}
void read_all() { for (Page &p : kPages) for (int i = 0; i < p.count; ++i) read(p.rows[i]); read_controls(); read_feats(); }

/* The picture behind the menu once more, with the new setting. */
void again() { if (g_paused && g_host->redraw) g_host->redraw(); }

void hold(bool on) {
    if (on && !g_paused && g_host->set_paused) g_paused = g_host->set_paused(1) != 0;
    else if (!on && g_paused) { g_host->set_paused(0); g_paused = false; }
}
void set_open(bool open) {
    if (open == g_open || !g_host) return;
    g_open = open;
    if (open) { tp_menu_hint_over(); host_osd_push(" ", 1); }   /* no message behind the panel */
    g_sure = g_taken = false;
    g_wait = nullptr;
    if (open) { g_buttons = g_pad; read_all(); }
    hold(open && g_hold);
}

void change(Row &r, int by) {
    const int n = r.count;
    if (r.kind == SESSION) {
        const int next = std::max(0, std::min(n, r.at + by * r.step));
        if (next != r.at && g_host->session_set) (void)g_host->session_set(r.session, next);
        r.at = next;                                    /* the host takes it a moment later */
        std::snprintf(r.text, sizeof r.text, "%d %%", next);
        return;
    }
    if (r.kind == GOBACK) {
        const int kept = tp_autosave_count();
        if (kept) r.at = (r.at + by + kept) % kept;
        read(r);
        return;
    }
    if (!n) return;
    const int next = r.at < 0 ? 0 : (r.at + by + n) % n;
    switch (r.kind) {
    case WIDE: (void)tp_wide_shape_put(next); again(); break;
    case EXACT: (void)tp_exact_speed_put(next); break;
    case HOLD: g_hold = next != 0; hold(g_hold); break;
    case AUTO: (void)tp_autosave_put(next); break;
    case NEWS: (void)tp_feats_messages_put(next); break;
    case DEVICE: g_buttons = next != 0; read_controls(); break;
    case SETTING: {
        const int rc = g_host->setting_set ? g_host->setting_set(r.id, r.choices[next].value) : 0;
        if (!rc) return;
        r.later = rc == 2;
        again();
        break; }
    case MOD:
        (void)g_host->mod_set(r.id, r.feature, nullptr, r.choices[next].value);
        r.later = !tp_live_set(r.id, r.feature, next) && (psx_mod_feature_selected(r.id, r.feature) != 0) != (next != 0);
        again();
        break;
    default: return;
    }
    show(r, next, "");
}

void act(Row &r) {
    if (r.kind == EARNED || r.kind == FEAT) return;     /* only to look at */
    if (r.kind == RESUME) { set_open(false); return; }
    if (r.kind == BIND) { g_wait = &r; g_taken = false; g_wait_end = SDL_GetTicks() + 6000; return; }
    if (r.kind == STANDARD) {
        for (Row &p : kPicture) if (p.kind == SETTING && g_host->setting_reset) (void)g_host->setting_reset(p.id);
        for (Row &p : kPicture) read(p);
        again();
        return;
    }
    if (r.kind == GOBACK && !tp_autosave_count()) return;
    if (!g_sure) { g_sure = true; return; }             /* these undo more than one setting, or end the game: a second press */
    if (r.kind == UNBIND) { g_sure = false; standard_controls(); return; }
    set_open(false);
    if (r.kind == GOBACK) { g_sure = false; tp_autosave_load(r.at); return; }
    g_host->request_exit(r.kind == RESTART ? PSX_MENU_EXIT_RELAUNCH : r.kind == LAUNCHER ? PSX_MENU_EXIT_TO_FRONTEND : PSX_MENU_EXIT_QUIT);
}

enum Input { NONE, UP, DOWN, LEFT, RIGHT, ACCEPT, BACK, PREV, NEXT };
void input(Input in) {
    const bool sure = g_sure;
    if (in != ACCEPT) g_sure = false;
    const int rows = kPages[g_page].count;
    switch (in) {
    case UP: g_row = (g_row + rows - 1) % rows; break;
    case DOWN: g_row = (g_row + 1) % rows; break;
    case LEFT: change(row(), -1); break;
    case RIGHT: change(row(), 1); break;
    case ACCEPT: if (row().count) change(row(), 1); else act(row()); break;
    case BACK: if (!sure) set_open(false); break;
    case PREV: case NEXT:
        g_page = (g_page + (in == NEXT ? 1 : kPageCount - 1)) % kPageCount;
        g_row = 0;
        break;
    default: break;
    }
}

/* A row waits for its new key or button; every other input is the way out. Only the main thread. */
#if defined(PSX_SDL3)
void waited(const SDL_Event &e) {
    using Source = PSXRecompV4::ControllerSource;
    Row &r = *g_wait;
    if (e.type == SDL_EVENT_KEY_DOWN) {
        if (e.key.repeat) return;
        const SDL_Scancode k = e.key.scancode;
        if (!g_buttons && ((k >= SDL_SCANCODE_F1 && k <= SDL_SCANCODE_F12) || k == SDL_SCANCODE_GRAVE)) { g_taken = true; return; }
        g_wait = nullptr;
        if (g_buttons || k == SDL_SCANCODE_ESCAPE) return;
        bind_key(r, k);
    } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        g_wait = nullptr;
        if (!g_buttons || e.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE || e.gbutton.button > SDL_GAMEPAD_BUTTON_DPAD_RIGHT) return;
        bind_button(r, Source{Source::Kind::Button, e.gbutton.button});
    } else if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && g_buttons && std::abs((int)e.gaxis.value) > 22000) {
        g_wait = nullptr;
        if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX || e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY)
            g_stick = e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX ? (e.gaxis.value < 0 ? 3 : 4) : (e.gaxis.value < 0 ? 1 : 2);   /* still tilted: no step in the menu */
        bind_button(r, Source{e.gaxis.value < 0 ? Source::Kind::AxisNegative : Source::Kind::AxisPositive, e.gaxis.axis});
    } else return;
    read_controls();
}
#endif

int event(void *, const void *raw) {
#if defined(PSX_SDL3)
    if (!raw) return 0;
    const SDL_Event &e = *static_cast<const SDL_Event *>(raw);
    std::lock_guard<std::mutex> lk(g_mu);
    if (!g_host) return 0;
    if (e.type == SDL_EVENT_KEY_DOWN) {
        const SDL_Keycode k = e.key.key;
        const bool ctrl = (e.key.mod & SDL_KMOD_CTRL) != 0, shift = (e.key.mod & SDL_KMOD_SHIFT) != 0;
        if (!e.key.repeat && (k == SDLK_F10 || (ctrl && k == SDLK_L))) { g_pad = false; set_open(!g_open); return 1; }
        if (g_open && g_wait) { waited(e); return 1; }
        if (!g_open || (e.key.mod & SDL_KMOD_ALT)) return 0;
        g_pad = false;
        const Input in = k == SDLK_UP ? UP : k == SDLK_DOWN ? DOWN : k == SDLK_LEFT ? LEFT : k == SDLK_RIGHT ? RIGHT :
                         k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE ? ACCEPT :
                         k == SDLK_ESCAPE || k == SDLK_BACKSPACE ? BACK :
                         k == SDLK_Q || k == SDLK_PAGEUP || (k == SDLK_TAB && shift) ? PREV :
                         k == SDLK_E || k == SDLK_PAGEDOWN || k == SDLK_TAB ? NEXT : NONE;
        if (in != NONE && (!e.key.repeat || in <= RIGHT)) input(in);
        return 1;
    }
    if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
        const unsigned bit = 1u << e.gbutton.button, both = 1u << SDL_GAMEPAD_BUTTON_BACK | 1u << SDL_GAMEPAD_BUTTON_LEFT_STICK;
        const bool down = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN, had = (g_held & both) == both;
        g_held = down ? g_held | bit : g_held & ~bit;
        g_pad_id = e.gbutton.which;
        if (down && !had && (g_held & both) == both) { g_pad = true; set_open(!g_open); return 1; }
        if (!g_open) return 0;
        if (!down) return 1;
        if (g_wait) { waited(e); return 1; }
        g_pad = true;
        switch (e.gbutton.button) {
        case SDL_GAMEPAD_BUTTON_DPAD_UP: input(UP); break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: input(DOWN); break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: input(LEFT); break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: input(RIGHT); break;
        case SDL_GAMEPAD_BUTTON_SOUTH: input(ACCEPT); break;
        case SDL_GAMEPAD_BUTTON_EAST: case SDL_GAMEPAD_BUTTON_START: input(BACK); break;
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: input(PREV); break;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: input(NEXT); break;
        default: break;
        }
        return 1;
    }
    if (!g_open) return 0;
    if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
        if (g_wait) { waited(e); return 1; }
        const bool x = e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX, y = e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY;
        const int v = e.gaxis.value, size = std::abs(v);
        const int dir = x ? (v < 0 ? 3 : 4) : (v < 0 ? 1 : 2);
        if ((x || y) && size > 22000 && !g_stick) { g_stick = dir; g_pad = true; input((Input)dir); }
        else if ((x || y) && size < 12000 && g_stick && (g_stick > 2) == x) g_stick = 0;
        return 1;
    }
    switch (e.type) {                                   /* the game sees no input while the menu is open */
    case SDL_EVENT_KEY_UP: case SDL_EVENT_TEXT_INPUT: case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL: return 1;
    default: return 0;
    }
#else
    (void)raw;
    return 0;
#endif
}

/* ---- Drawing (the thread that owns the picture) ---- */
constexpr ImU32 kPanel = IM_COL32(9, 14, 27, 232), kLine = IM_COL32(222, 178, 92, 120), kGold = IM_COL32(240, 199, 116, 255),
                kText = IM_COL32(234, 238, 246, 255), kDim = IM_COL32(158, 170, 193, 255), kBar = IM_COL32(222, 178, 92, 44);

ImFont *load(const char *name, float px) {
    const std::string path = std::string(tp_exe_dir()) + "assets/fonts/" + name;
    if (std::FILE *f = std::fopen(path.c_str(), "rb")) {
        std::fclose(f);
        if (ImFont *font = ImGui::GetIO().Fonts->AddFontFromFileTTF(path.c_str(), px)) return font;
    }
    ImFontConfig c;
    c.SizePixels = px;
    return ImGui::GetIO().Fonts->AddFontDefault(&c);
}
void release() {
    if (!g_ctx) return;
    ImGuiContext *prev = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(g_ctx);
    if (g_gl) ImGui_ImplOpenGL3_Shutdown();
    ImGui::DestroyContext(g_ctx);
    ImGui::SetCurrentContext(prev == g_ctx ? nullptr : prev);
    g_ctx = nullptr;
    g_gl = false;
}
float width(ImFont *f, float px, const char *t) { return f->CalcTextSizeA(px, FLT_MAX, 0.0f, t).x; }

void panel(ImDrawList *d, float w, float h) {
    const float u = h / 720.0f, px = std::max(13.0f, std::floor(19.0f * u)), small = std::max(12.0f, std::floor(16.0f * u));
    float all = 0;                                          /* the pages' names need room in a small window, where the letters stop shrinking */
    for (const Page &p : kPages) all += width(g_bold, small, p.title);
    const float x0 = std::floor(22 * u), y0 = std::floor(22 * u), y1 = h - y0, pad = 20 * u;
    const float x1 = std::floor(std::min(x0 + std::max(500 * u, 2 * pad + all + (kPageCount - 1) * 0.7f * small), w - x0));
    d->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), kPanel, 10 * u);
    d->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), kLine, 10 * u, 0, std::max(1.0f, 1.5f * u));
    d->AddText(g_bold, px * 1.35f, ImVec2(x0 + pad, y0 + 14 * u), kGold, "Settings");
    /* the pages */
    float y = y0 + 54 * u, x = x0 + pad;
    const float gap = (x1 - x0 - 2 * pad - all) / (kPageCount - 1);
    for (int i = 0; i < kPageCount; ++i) {
        const float tw = width(g_bold, small, kPages[i].title);
        d->AddText(g_bold, small, ImVec2(x, y), i == g_page ? kGold : kDim, kPages[i].title);
        if (i == g_page) d->AddRectFilled(ImVec2(x, y + small + 5 * u), ImVec2(x + tw, y + small + 5 * u + std::max(2.0f, 2.5f * u)), kGold);
        x += tw + gap;
    }
    y += small + 7 * u;
    d->AddLine(ImVec2(x0 + pad, y), ImVec2(x1 - pad, y), kLine);
    y += 12 * u;
    /* the rows */
    const float line = std::floor(37 * u);
    bool later = false;
    const int count = kPages[g_page].count, first = std::max(0, std::min(g_row - kRowsShown / 2, count - kRowsShown)), end = std::min(count, first + kRowsShown);
    const float mx = x1 - pad * 0.5f, m = 5 * u, top = y;   /* more rows above or below: a mark at the right edge */
    if (first > 0) d->AddTriangleFilled(ImVec2(mx - m, top + m), ImVec2(mx + m, top + m), ImVec2(mx, top - m * 0.4f), kGold);
    if (end < count) d->AddTriangleFilled(ImVec2(mx + m, top + kRowsShown * line - m), ImVec2(mx - m, top + kRowsShown * line - m), ImVec2(mx, top + kRowsShown * line + m * 0.4f), kGold);
    for (int i = first; i < end; ++i, y += line) {
        const Row &r = kPages[g_page].rows[i];
        const bool here = i == g_row;
        const float ty = y + (line - px) / 2, right = x1 - pad;
        later |= r.later;
        if (here) {
            d->AddRectFilled(ImVec2(x0 + pad * 0.5f, y), ImVec2(x1 - pad * 0.5f, y + line), kBar, 6 * u);
            d->AddRectFilled(ImVec2(x0 + pad * 0.5f, y + 6 * u), ImVec2(x0 + pad * 0.5f + 3 * u, y + line - 6 * u), kGold, 2 * u);
        }
        const bool open = r.kind == FEAT && !r.at, done = r.kind == FEAT && r.at;      /* an achievement still to earn, or earned */
        d->AddText(here ? g_bold : g_font, px, ImVec2(x0 + pad, ty), open && !here ? kDim : kText, r.label);
        const bool ends = r.kind == GOBACK || r.kind == RESTART || r.kind == LAUNCHER || r.kind == QUIT || r.kind == UNBIND;
        char v[56];
        std::snprintf(v, sizeof v, "%s%s", ends && here && g_sure ? "Press again" : &r == g_wait ? (g_buttons ? "Press a button..." : "Press a key...") : r.text, r.later ? " *" : "");
        if (!v[0]) continue;
        const bool arrows = here && (r.count > 1 || (r.kind == GOBACK && tp_autosave_count() > 1)) && !g_sure;
        const float tw = width(here ? g_bold : g_font, px, v), a = 6 * u, vx = right - tw - (arrows ? 2.4f * a : 0);
        d->AddText(here ? g_bold : g_font, px, ImVec2(vx, ty), here || done ? kGold : kDim, v);
        if (arrows) {
            const float cy = y + line / 2, l = vx - 1.4f * a;
            d->AddTriangleFilled(ImVec2(l, cy - a), ImVec2(l, cy + a), ImVec2(l - a, cy), kGold);
            d->AddTriangleFilled(ImVec2(right - a, cy + a), ImVec2(right - a, cy - a), ImVec2(right, cy), kGold);
        }
    }
    /* what the row does, and the keys */
    const float foot = y1 - pad * 0.7f - small, wrap = x1 - x0 - 2 * pad;
    const char *help = !g_wait ? row().help : g_taken ? "The recomp uses that key itself. Choose another one, or press Esc to leave it as it was." :
                       g_buttons ? "The button you press now does this from now on. Esc, or waiting a moment, leaves it as it was." :
                       "The key you press now does this from now on. Esc, or waiting a moment, leaves it as it was.";
    const float hh = g_font->CalcTextSizeA(px * 0.94f, FLT_MAX, wrap, help).y;
    float hy = foot - 16 * u - hh;
    if (later) {
        const char *t = "* needs a restart: see the Game page";
        d->AddText(g_font, small, ImVec2(x0 + pad, hy - small - 10 * u), kGold, t);
    }
    d->AddText(g_font, px * 0.94f, ImVec2(x0 + pad, hy), kText, help, nullptr, wrap);
    d->AddLine(ImVec2(x0 + pad, foot - 8 * u), ImVec2(x1 - pad, foot - 8 * u), kLine);
    const char *keys = g_pad ? "D-pad: choose and change     L1 / R1: page     Circle: close" : "Arrows: choose and change     Q / E: page     Esc: close";
    d->AddText(g_font, small * std::min(1.0f, wrap / width(g_font, small, keys)), ImVec2(x0 + pad, foot), kDim, keys);
}

/* A new achievement, at the top of the picture for five seconds; while the menu is open it waits. */
char g_news_head[64], g_news_text[96];
unsigned long long g_news_from, g_news_end;
bool news_due() {
    const unsigned long long now = SDL_GetTicks();
    if (g_open) return false;
    if (now < g_news_end) return true;
    if (!tp_feats_news(g_news_head, sizeof g_news_head, g_news_text, sizeof g_news_text)) return false;
    g_news_from = now;
    g_news_end = now + 5000;
    return true;
}
void star(ImDrawList *d, float x, float y, float r, ImU32 c) {
    ImVec2 p[10];
    for (int i = 0; i < 10; ++i) { const float a = -1.5708f + 0.62832f * (float)i, l = i & 1 ? r * 0.42f : r; p[i] = ImVec2(x + l * std::cos(a), y + l * std::sin(a)); }
    for (int i = 0; i < 10; i += 2) d->AddTriangleFilled(p[(i + 9) % 10], p[i], p[i + 1], c);
    const ImVec2 in[5] = {p[1], p[3], p[5], p[7], p[9]};
    d->AddConvexPolyFilled(in, 5, c);
}
void news(ImDrawList *d, float w, float h) {
    const unsigned long long now = SDL_GetTicks();
    const float u = h / 720.0f, px = std::max(13.0f, std::floor(19.0f * u)), small = std::max(12.0f, std::floor(16.0f * u)), pad = 16 * u, mark = 17 * u;
    const float in = std::min(1.0f, std::min((float)(now - g_news_from), (float)(g_news_end - now)) / 220.0f);     /* slides in and out */
    const float tw = std::max(width(g_bold, px, g_news_head), width(g_font, small, g_news_text)), bw = std::min(w - 2 * pad, tw + 3 * pad + 2 * mark), bh = px + small + 2.2f * pad;
    const float x0 = std::floor((w - bw) / 2), y0 = std::floor(18 * u - (1 - in) * (bh + 20 * u));
    d->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + bw, y0 + bh), kPanel, 10 * u);
    d->AddRect(ImVec2(x0, y0), ImVec2(x0 + bw, y0 + bh), kLine, 10 * u, 0, std::max(1.0f, 1.5f * u));
    star(d, x0 + pad + mark, y0 + bh / 2, mark, kGold);
    d->AddText(g_bold, px, ImVec2(x0 + 2 * pad + 2 * mark, y0 + pad * 0.9f), kGold, g_news_head);
    d->AddText(g_font, small, ImVec2(x0 + 2 * pad + 2 * mark, y0 + pad * 1.2f + px), kText, g_news_text);
}

void draw(void *, int w, int h) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (w <= 0 || h <= 0 || (!news_due() && !g_open)) return;
    if (g_wait && SDL_GetTicks() > g_wait_end) g_wait = nullptr;
    if (g_ctx && g_font_h != h) release();              /* another window size: letters of the right size */
    ImGuiContext *prev = ImGui::GetCurrentContext();
    if (!g_ctx) {
        g_ctx = ImGui::CreateContext();
        ImGui::SetCurrentContext(g_ctx);
        ImGui::GetIO().IniFilename = nullptr;
        const float px = std::max(13.0f, std::floor(19.0f * (float)h / 720.0f));
        g_font = load("LatoLatin-Regular.ttf", px);
        g_bold = load("LatoLatin-Bold.ttf", px);
        g_font_h = h;
        g_gl = ImGui_ImplOpenGL3_Init(nullptr);
    }
    ImGui::SetCurrentContext(g_ctx);
    if (g_gl) {
        ImGuiIO &io = ImGui::GetIO();
        io.DisplaySize = ImVec2((float)w, (float)h);
        io.DeltaTime = 1.0f / 60.0f;
        ImGui_ImplOpenGL3_NewFrame();
        ImGui::NewFrame();
        if (g_open) panel(ImGui::GetForegroundDrawList(), (float)w, (float)h);
        else news(ImGui::GetForegroundDrawList(), (float)w, (float)h);
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    }
    ImGui::SetCurrentContext(prev);
}

int attach(void *, void *, void *, const PsxMenuHost *host) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (!host || host->abi_version != PSX_MENU_ABI_VERSION) return 0;
    g_host = host;
    return 1;
}
int is_open(void *) { std::lock_guard<std::mutex> lk(g_mu); return g_open; }
void open_it(void *, int open) { std::lock_guard<std::mutex> lk(g_mu); set_open(open != 0); }
void detach(void *) {
    std::lock_guard<std::mutex> lk(g_mu);
    release();
    set_open(false);
    g_host = nullptr;
}

const PsxMenuProvider kProvider = {PSX_MENU_ABI_VERSION, "treasure-planet", nullptr, attach, event, is_open, open_it, draw, detach};
struct Choose { Choose() { (void)psx_menu_set_provider(&kProvider); } } g_choose;

}  // namespace
