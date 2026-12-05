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
| `test_levelsel.c` | Against a pause menu laid out as the game's builder makes it: the entry goes into item 8 and nothing else changes; our pages show their items in 9-19 and the game's come back byte for byte when the menu returns to its own pages or Start closes it; picking Level 3 makes exactly the pause menu's exit calls (state restore, exit type 4) with slot 7, from the pause page, registers restored; a picked demo stays playable only while in it; an unexpected pause menu is left alone. |
| `test_hud.c` | In Levels 1 and 3 the HUD moves at 16:9 and every byte is back at 4:3. |

Files used (skipped, not failed, when missing): `research/disc/player_L05_8011CF50.bin`,
`research/disc/player_L07_8011DAAC.bin`, `research/disc/race/race_*.bin`,
`build-release/crash_tp.bin`, `crash_tp_179.bin`, `crash_ride.bin`.

## Adding a test

Write `tests/test_<name>.c` with a `void test_<name>(void)`, declare it in
`tp_test.h`, call it from `test_main.c`. Load a snapshot with `fake_load_ram`, drive the
module (`fake_key` + its frame function), and `CHECK` the result. The strongest check
is usually "after undoing, RAM equals the snapshot": `tt_ram_diff`.

## The tools

`pwsh tools\crash\check_tools.ps1` builds every Crash file with the committed tools and
with the ones in the working folder and compares them byte for byte (`tools/README.md`).
Run it after changing any tool, before committing.

## What the tests cannot see

Anything drawn, timing, and the framework's own behaviour. After changes, check in game:
Crash on and off in Levels 1 and 3
and a race, a spin, F7, FlyCam, the widescreen toggle in both Options menus, Warp and
Quit to Desktop on the title screen.
