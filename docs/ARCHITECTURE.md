# How the Treasure Planet mods are put together

Everything we add to the game is C code in `src/mods` (the tools that build its data
files are in `tools`, see `tools/README.md`), compiled into the game
executable next to the recompiled game. It talks to the game only through the
framework's plugin API (`psxrecomp/runtime/include/mod_plugins.h`): reading and
writing the game's memory, being called once per frame, being called when the game
enters one chosen function.

## Where to start reading

| File | What it is |
|---|---|
| `tp_plugin.c` | **Start here.** The one place every feature is connected to the framework. |
| `tp_game.h` | Every game address and fact we use, named, with how we know it. |
| `tp_char.c`, `tp_char_attach.c` | Playing as Crash on foot (F11, F7); Jim's head and weapon arms while Crash is in. |
| `tp_spin.c` | Crash's spin - the first character *action*. |
| `tp_ride.c` | Crash on the race vehicles. |
| `tp_hud.c`, `tp_widescreen.c` | The widescreen setting, the HUD, menus and prompts. |
| `tp_menu.cpp`, `tp_live.c` | The settings menu in the game (F10, Select + L3); the mods it switches while you play. |
| `tp_autosave.c` | The start of every level, kept by itself. |
| `tp_feats.c` | Achievements, from the game's own record of what was found, won and beaten; the settings menu shows them. |
| `tp_title.c` | Quit to Desktop and the Warp picker on the title screen. |
| `tp_tag.c` | The version tag ("TPR 0.1.4") on every loading screen, in the game's own font. |
| `tp_debug.c`, `tp_flycam.c` | Developer options, the Debug Info overlay, FlyCam. |
| `tp_research.c` | Reverse-engineering tools (off unless "Research Tools" is ticked). |
| `tp_console.c`, `tp_gamelog.c`, `tp_watch.c` | The console (`docs/CONSOLE.md`): the screen, the game's own messages, what the game is doing. |
| `tp_screen.c` | The text layer over the picture, shared by the console and Debug Info. |
| `tp_levelsel.c` | Level Select in the pause menu (`docs/LEVEL_SELECT.md`). |
| `tp_sixty.c` | 60 FPS (Smooth Motion): a picture in between every two of the game's, from the framework's record of what the game's 3D chip projected (`psx_motion.h`). On a screen faster than 60 Hz it makes a whole row between two of the game's, one for every refresh (Match the Screen): `psx_motion_rate.h` plans when each is due and which moment it shows, a thread hands each over at its time. |
| `tp_pace.c` | The game's own pace: its wait for the next screen costs nothing (always on); Steady Speed. |
| `tp_customlevels.c` | Custom levels from packages, played in a spare level slot. |
| `tp_scene.c`, `tp_order.c` | Scenery too large for the game (Cortex Power 1): drawn and made solid from a file of its own; which polygon is drawn before which. |
| `tp_gool.c`, `tp_goolview.c`, `tp_things.c`, `tp_tunes.c` | What lives in Cortex Power 1: the machine that runs the programs from Crash's disc, how the things look, Jim in Crash's place, the sounds and songs. |
| `tp_render.c` | The larger render space (always on). |
| `tp_report.c`, `tp_crash.c` | Crash reports a player can send; why and where the game stopped itself. |
| `tp_log`, `tp_guest`, `tp_mem`, `tp_platform`, `tp_files` | Small foundations, see below. |

The levels' own code comes from the disc, like the rest of the game's. `aot/overlays.json` tells the
setup which files hold code, where the game loads them and where their functions begin, so the setup
turns all of it into C and builds it into the game. If that step fails, the setup goes on without it
and the levels are compiled while they are played.

Each `.c` file starts with a comment explaining what it does and how. Each `.h`
file is the module's interface: what other modules may call.

## Features: standard and Mods page

**Standard** behavior has no Mods-page entry: the widescreen setting (off until
switched on in the game's own Options menus or with F12), Quit to Desktop, the
version tag on loading screens, custom levels (nothing happens without a level
package), the larger render space, the wobble fix, the game's own messages in the run log and
the crash reports. These use the framework's game hooks
`psx_game_register_activation/vblank/function_entry` (a local framework patch). A Mods-page
feature's hooks run only while the feature is on: what has to work in every game goes here.

**Mods-page features** come from the package
`mods/preloaded/packages/treasureplanet.debug/1.0.0/manifest.toml`. Each
`[[feature]]` there has a `[[plugin]]` id, and `tp_plugin.c` registers that id:

| Feature | Plugin id | Code | Keys |
|---|---|---|---|
| Unlock All Levels, Invulnerability, Ammo, No Race Clock | `all-levels` ... | `tp_debug.c` | |
| Debug Info | `debug-info` | `tp_debug_overlay` | |
| Start Level (Warp) | `start-level` | `tp_title.c` | Left/Right on "Warp to" |
| FlyCam | `flycam` | `tp_flycam.c` | L3+R3, R3 |
| Crash Bandicoot | `characters` | `tp_char.c`, `tp_spin.c`, `tp_ride.c` | F11, Shift+F11, F7, Triangle |
| Research Tools | `research` | `tp_research.c` | F5, F8 |
| Console | `console` | `tp_console.c`, `tp_gamelog.c`, `tp_watch.c` | `` ` ``, Tab, PgUp, PgDn, End |
| Level Select (pause menu) | `level-select` | `tp_levelsel.c` | |
| 60 FPS (Smooth Motion) | `smooth-motion` | `tp_sixty.c` | |
| Match the Screen (more than 60 FPS; on from the start, but only does something with Smooth Motion) | `match-screen` | `tp_sixty.c`; the framework's `main.cpp` (`many_row`), `psx_motion_rate.h`, `present_thread.c` | |
| Steady Speed | `steady-speed` | `tp_pace.c` | |
| Instant Title | none: a patch in the manifest | | |

A feature runs **only** when ticked. No feature depends on another: Crash does not
need Debug Info, the spin's textures do not need FlyCam. (`tests/test_plugin.c`
checks that the manifest and the registrations list the same ids.)

## What happens each frame

The framework calls each ticked feature's *vblank* function once per frame, between
frames of the game. That is where nearly everything happens: reading keys, checking
what the game did, swapping models.

Some work must happen *inside* the game's frame: calling the game's own routines
(FlyCam) or writing video memory (the spin's textures, the VRAM dump). For that the
game's per-frame debug-text routine `0x8001D048` is compiled with a function-entry
hook (`game.toml`, `mod_function_entry_funcs`), and `tp_frame_hook` in `tp_plugin.c`
runs there. The vblank side only *asks* (sets a request); the hook does the work and
clears the request, so it does not matter how many features registered the hook.

The console hooks four more routines the same way, the ones the game prints its
messages through (`tp_gamelog.c`): there the hook only reads the message from the CPU
registers. Level Select hooks the pause menu's engine (`0x8006BD40`), so its pages are in
place before the engine reads input or draws. A new hook address goes into `game.toml`
and needs `pwsh tools\regen.ps1` once.

## Guest memory

Models and animations we add must live in memory the game can read. The framework
hands out memory in Expansion 1 (`0x9F000000`) and never takes it back, so
`tp_mem.c` reserves fixed **arenas**, each once, when its feature activates, and
reuses them:

| Arena | Size | Holds | Emptied when |
|---|---|---|---|
| blob | 544 KB | Crash's blob and his vertex buffer | a different blob loads (other Jim, F7) |
| level | 64 KB | copies of Jim's attachments | every swap-in |
| ride | 192 KB | the rider copy in a race | every rider build |
| menu | 8 KB | Level Select's pause-menu pages | never (built once) |
| notes | 4 KB | what the Crash feature remembers about the above, so a save state carries it | written after each frame |

The Debug Info overlay shows how full each one is. A request that does not fit is
refused and logged; nothing overflows. The test suite checks the real blobs and all
race sets fit.

## The rules every module follows

1. **No bare addresses.** Game facts live in `tp_game.h`. (Tables of patched
   instructions stay in the module that applies them.)
2. **Only write what we can put back.** Before changing a game value, keep the
   original; when restoring, only put it back if our value is still there (the game
   may have rebuilt the data meanwhile). The tests check restores leave RAM exactly
   as it was.
3. **Notice when the game rebuilds things.** Death and level changes rebuild Jim
   and the HUD; modules check every frame that what they changed is still theirs,
   and stop managing it otherwise - never writing into data the game has replaced.
   A save state or a rewind replaces all of the game's memory at once, and may have been
   made with other settings: read what a value is from the memory itself, not from what
   we wrote last (`tp_hud.c`, `tp_widescreen.c`). What has to be remembered goes into our guest
   memory, which a state brings along (`tp_levelsel.c`: the menu items it borrows).
4. **One way to log.** `tp_log(category, ...)` prints `tpcr: ...`, `tphud: ...` and
   so on, flushed immediately, and keeps the last 512 lines (category, time, repeat
   count) for the console. `tp_note()` also puts a message on screen. Detailed logs that only help
   reverse engineering are written only when Research Tools is ticked
   (`tp_research_on()`).
5. **SDL only in `tp_platform.c`.** Keys, gamepad clicks, files next to the exe and
   time all go through `tp_platform.h`, so the tests can run every other module
   against RAM snapshots. Files by path go through `tp_files.c` (UTF-8 paths on
   Windows too).

## Adding a character action

An action is data (`tp_action` in `tp_spin.h`): the button, how many ticks the game
must still be in normal play before it starts, the game's hit bits it applies, and
its reach. The spin shows the whole pattern: wait for the button in a ground
animation, swap in the action's model and frames from the character blob, apply the
hits once per target, put everything back when it ends. A new action (a slide, a
belly flop) is a new `tp_action` plus its animation in the blob.
