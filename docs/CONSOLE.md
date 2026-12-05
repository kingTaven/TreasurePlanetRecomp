# The console

Tick **"Console (` key)"** on the Mods page (Debug & Practice). In game:

| Key | Does |
|---|---|
| `` ` `` | open / close |
| Tab | what to show: everything → the game → problems → the mods |
| Page Up / Page Down | scroll back / forward a page |
| End | back to the newest line |

The header shows, live: the level, the game state, the last region switch, the player's
position, how fast the game runs (its own frame counter), **how much of the game's heap
is free** (Level 1 runs with under 4 KB) and the disc drive.

Every line also goes to the run log (`Tee-Object` into `research\notes\tour_N.log`),
with its prefix, whether the console is open or not.

## What the lines are

| Tag | Prefix in the run log | What |
|---|---|---|
| game | `tpgame` | **The game's own messages.** Its loading steps ("Executing LoadLevel", "Executing PAKFILE_LoadFile (LEVEL1.PAK)", "LVLSTUB_LoadAndProcess", "Loaded overlay"), movies ("Playing \MOVIES\SEQ01.STR"), and whatever else the developers left printing. |
| sys | `tpsys` | **Sony's libraries inside the game:** the CD library ("CdSearchFile: searching \D2\LEVEL1.WAD;1..."), GPU and memory-card messages, disc errors. |
| ERROR | `tperr` | **The game's error reports**, with severity, message, source file and line: "error: HEAP OVERFLOW (Alloc.c line 210)". These are the developers' own checks; seeing one means something really went wrong. |
| watch | `tpwatch` | **What the game is doing:** level changes; for each, how long its data took to load from its first file (and the disc interrupts that took), its intro movie timed apart, and when it became playable (the first game frame in play once its data is in); game state changes (play, talk, aim, prompt, FlyCam); region switches. |
| crash, spin, ride, hud... | `tpcr`, `tpsp`, `tprd`, `tphud`... | Our mods. |

Also from the watchers:
* At the **title screen**, the developers' options with their real names, whether they
  are on, and their **button codes** (enter them at the main menu); later
  "cheat: <name> on" whenever one switches. LoadSoak (and FlyCam) need DbgCheats entered
  first. All twelve codes and what they do are in
  `docs/RESEARCH.md` ("Developer options").
* When a level ends, the least heap it ran with: "level: Level 1 (MONE) ran with as
  little as 3,212 bytes of heap free".

The level loader counts its steps out loud; those show as one line per load, "load steps
1 2 3 4 5 6". Detail lines (the widescreen HUD's panel positions, margins) are in the run
log for the tools, and in the console only under "the mods". The same line arriving several times in a row shows once with a count, "(x3)". A message
the game prints in a loop is cut at 120 lines a second; the console says how many it
left out.

## How it works

`docs/RESEARCH.md` ("Game messages") has the findings. In short: the game prints
through two BIOS routines and Sony's libraries through BIOS printf; the console hooks
those routines at their entry (`game.toml`, `mod_function_entry_funcs`) and reads each
message from the CPU registers, formatting printf's arguments itself. Code:
`tp_gamelog.c` (the messages), `tp_watch.c` (the watchers), `tp_console.c` (the screen),
`tp_screen.c` (the console and Debug Info share the text layer).
