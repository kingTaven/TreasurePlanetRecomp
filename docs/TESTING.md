# Testing

    pwsh tools\run_tests.ps1        (after a game build: it reuses build-release's compiler)

`tests/` builds every plugin module except `tp_platform.c` into `tp_tests`, with a
fake framework underneath: the game's 2 MB of RAM loaded from a snapshot, a 1 MB
Expansion pool like the real one, keys the tests press. So the tests run the exact
code the game runs, against real game memory. Results print on the console; the
plugins' own log goes to `build-tests/tests.log`.

## What is checked

| Test | Proves |
|---|---|
| `test_plugin.c` | Every `[[plugin]]` id in the manifest is registered, and nothing else is. |
| `test_log.c` | The log ring keeps the newest lines in order. |
| `test_console.c` | printf with the game's own arguments; each hooked routine logs the right line in the right category (game or library by caller); the follow-up puts of the debug print and error report are not logged twice; banners dropped; repeats counted; a flood cut at 120 lines a second and counted; level change, load time, state, region and disc lines; the console's filters, scrolling and its place above Debug Info. Writes the console as drawn into `tests.log`. |
| `test_char.c` | Crash swaps in on Level 1's coat Jim and Level 3's shirt Jim (model, buffer, every slot his, attachments copied); swapping back leaves **every byte** of RAM as it was; the spin starts on Triangle, hits an enemy in reach once, ends and leaves nothing behind; F7 and switching Jims use no more memory. |
| `test_ride.c` | On every race snapshot Crash goes on the rider; the vehicle keeps every vertex of every frame; the copy fits the ride arena; restoring is exact. |
| `test_levelsel.c` | Against a pause menu laid out as the game's builder makes it: the entry goes into item 8 and nothing else changes; our pages show their items in 9-19, none with a number the game's menu plays a sound sample by, and the game's come back byte for byte when the menu returns to its own pages or Start closes it; picking Level 3 makes exactly the pause menu's exit calls (state restore, exit type 4) with slot 7, from the pause page, registers restored; a picked demo stays playable only while in it; an unexpected pause menu is left alone; a save state made while one of our pages is open, or loaded while one is, ends with the state's own items in the game's pages. |
| `test_hud.c` | In a level, a race and a boss the HUD moves at 16:9 and every byte is back at 4:3; a save state made in either shape comes out right in both, in a game just started, from another level and in the same one. |
| `test_title.c` | Quit to Desktop and Warp go into the title menu past FRONTEND's own memory and touch nothing else; a rebuilt menu stays clean; an older debug package's patches are moved; code that isn't the expected FRONTEND is left alone. |
| `test_stick.c` | A controller's stick through the framework's conversion with `game.toml`'s `stick_reach`, judged by the game's own rule: a full push runs and half a push walks in every one of 360 directions, running starts at the same push whichever way it goes, and the boards get full steering with the stick held a corner off. |
| `test_sixty.c` | 60 FPS (Smooth Motion): made-up pictures go in as the framework's record would have kept them, and what is drawn between them is checked corner by corner: scenery, models that bend, trails, sparks, text, panels and fades; camera jumps and scenes that change at once get no picture of their own. The whole set runs a second time at the races' double size. The made-up numbers are the same on every system; `TP_SEED=<n>` tries others. |
| `test_pace.c` | The game's wait for the next screen is skipped only under the game's own target and while the loop is the one on the disc; Steady Speed gives the emulated processor 150% while the game draws one picture after another, and the PS1's own speed at the start, in a movie and where nothing is drawn. |
| `test_tag.c` | The loading-screen tag: the game's own font found in `D1/GLOBAL.WAD` and the text drawn the way the game draws it (size, colours, shadow); up from a loading screen's first frame to its last and at no other time, also when a save state lands on one. |
| `test_render.c` | The larger render space: the two buffers move one at a time and the limit rises only once both have; nothing moves on the title, in the credits or before the game sets its buffers up; a swap racing a move gets its old base back; game.toml's big-polygon patches point at the bigger list. |
| `test_cull.c` | Every widescreen culling site game.toml names is the expected instruction in the game's own EXE. |
| `test_crash.c` | The game's two stop screens (CPU exception, render overflow) each write a crash report. |
| `test_report.c` | Crash reports: user and PC names out of every path, a zip any tool opens, a run that ended on an error reported at the next start and one that just stopped not reported, a second copy left alone, the kernel memory repair reported once. |
| `test_customlevels.c` | A custom level's record goes into its host slot and the host's own comes back. |
| `test_research.c` | The hit detector, and F5 making `research/disc` when it isn't there. |

Files used (skipped, not failed, when missing): `research/disc/player_L05_8011CF50.bin`,
`research/disc/player_L07_8011DAAC.bin`, `research/disc/race/race_*.bin`,
`build-release/crash_tp.bin`, `crash_tp_179.bin`, `crash_ride.bin`, and the game's own
files (`disc/SCUS_946.47`, `FRONTEND.BIN`, `GLOBAL.INF` and `GLOBAL.WAD`) from an extracted disc. Read the SKIP lines.

## Adding a test

Write `tests/test_<name>.c` with a `void test_<name>(void)`, declare it in
`tp_test.h`, call it from `test_main.c`. Load a snapshot with `fake_load_ram`, drive the
module (`fake_key` + its frame function), and `CHECK` the result. The strongest check
is usually "after undoing, RAM equals the snapshot": `tt_ram_diff`.

## The framework's own tests

Our framework changes (`patches/`) come with tests in `psxrecomp/runtime/tests`: configure
`psxrecomp/runtime` with `-DBUILD_TESTING=ON`, build, and run them (`ctest`). Some fail on the
framework's own pinned code as well; compare with a run before your change.

## The tools

`pwsh tools\crash\check_tools.ps1` builds every Crash file with the committed tools and
with the ones in the working folder and compares them byte for byte (`tools/README.md`).
Run it after changing any tool, before committing.

## What the tests cannot see

Anything drawn, timing, and the framework's own behaviour. After changes, check in game:
Crash on and off in Levels 1 and 3
and a race, a spin, F7, FlyCam, the widescreen toggle in both Options menus, Warp and
Quit to Desktop on the title screen, and the version tag in the bottom right corner of a
loading screen (and gone once the level is on).
