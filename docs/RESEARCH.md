# What we found, and how

The facts are in `src/mods/tp_game.h`. This is the story behind the less obvious ones,
and how to find more.

## Tools (feature "Research Tools", experimental)

| Tool | Use |
|---|---|
| F5 | RAM snapshot to `research/disc/ram_NN.bin`. Two snapshots around an event, compared offline, show what it changed. |
| F8 | VRAM dump to `research/disc/vram_NN.bin` (1024 x 512, 16-bit) through the GPU port. |
| `tpin` log | Every change of buttons, game state, animation slot: which slot and state a move uses. |
| `tphit` log | Every unexpected change to enemies and breakables (fields that move on their own are learned and muted). |
| `tplv` log | The player model per level, with one RAM snapshot per new model (`player_L<slot>_<model>.bin`). |

Launch from the project folder (the tools write to `research/disc`).

## The hit system (October 2026)

Question: how do attacks hurt enemies and break crates, so the spin can do the same?

1. `tpin` showed the sword is animation 72 -> 68 -> 73 and the plasma shot 67.
2. `tphit`, watching every enemy, caught the flying enemy of Level 3 dying from a
   plasma shot: at the hit `+0x72` |= `0x8001`, `+0x8C` = 48, `+0x94` = 85, a
   knockback vector at `+0xAC`; 13 ticks later it left the entity list.
3. The only store of the constant 48 into `+0x8C` is in `0x8008186C`, called by the
   enemy update `0x8007FD90` when `(flags +0x16 & 0x2F0) != 0`. So attacks only *set
   bits*; the target reacts in its own update (its hit handler, brain `+4`, decides
   damage and immunity).
4. The setters of those bits: `0x8007EA04` (0x10, Jim's body), `0x8007E39C` (0x20, the
   projectile loop), `0x8004E01C` (0x40 / 0x140 / 0x80 by attack type), called from
   Jim's melee pass `0x8004EB7C`, which tests the entity list `0x800B6480` **and** the
   breakables list `0x800B53D4`.
5. The spin sets those bits on everything within reach - tested in Levels 1 and 3:
   the plasma-only flyer, shielded brutes, crates, barrels.

## Game messages (October 2026)

Question: what did the developers leave printing, and how do we see it?

1. The main program holds ~7,000 strings; some 330 are messages and file names
   ("Executing LoadLevel", "TRIED TO TEMPALLOC %ld BYTES WITH ONLY %ld BYTES FREE",
   "CdSearchFile: searching %s...", the exception names of a "Magenta Debug Exception").
2. Following every `lui`/`addiu` pair that loads one of them to the next call (709
   references) groups them by the routine they are passed to:
   * `0x8003C600` **debug print**: `if (*0x800B4154 == 0 || *0x800B4158 == 1) puts(a0)`.
     Both are 0 in every snapshot: the retail game prints its loading steps.
   * `0x8003C784` / `0x8003C7EC` / `0x8003C854` **error(message, file, line)** at
     severity 0, 1, 2, all into `0x8003BB74`: puts the message between `*****` banners,
     then a box "file line N" with "(press start to continue)".
   * `0x8009D69C` = `li t2, 0xB0; jr t2; li t1, 0x3F`: **BIOS puts**. `0x8009D6B4` =
     the A0 table's 0x3F: **BIOS printf**, used by Sony's libraries (libgpu ResetGraph...,
     libcd CdSearchFile...). Formatted loading lines ("Executing PAKFILE_LoadFile (%s)",
     "Playing %s") are sprintf'd and then puts'd.
3. The console hooks the debug print, the error report and both BIOS routines at
   entry, so every message is seen whatever the BIOS does with it.

Also found:
* **Render functions.** A name table at `0x800B4048` lists the game's render passes for
  its render profiler ("RENDER FUNC SIZE PERCENT TOTAL"): DEBUGMESSAGE, CUTSCENE, REPLAY,
  WIDESCR, LEVEL, ENEMIES, PLATFORMS, CONTAINER, PICKUP, PROXIMITY, ENEMY SHADOWS, DEBUG
  DISPLAY, PARTICLES, FADE, **LEVEL EDITOR**, HUD, INFO, TOKEN VENDOR, COMMS, AUTOTEXT,
  MINIGAME.
* **The heap.** Permanent allocations grow up to `*0x800B6230`, temporary ones down from
  `*0x800B6234`; the gap is free ("HEAP OVERFLOW" when they cross). In the snapshots:
  **Level 1 3,956 bytes free**, Level 3 14 KB, the races 23-113 KB. The check at
  `0x80072420` that keeps a low-water mark runs only on 8 MB development kits. Our mods
  never use the game's heap (they use Expansion memory), and must not.

## Developer options and their codes (October 2026)

The developers' options are a linked list of 0x1C-byte entries made at boot (handles at
`0x800B6028`-`0x800B6064`, each a pointer to an entry; see `tp_game.h`). Each entry has a
**button code** (masks, two per word, zero-terminated) that turns it on when entered at
the main menu, and optionally a callback. The names live in the title screen's code, so
they read only there; the console lists them at the title screen (names below are the
game's own, from that list). Decoded from the table, six match published codes exactly
(confirming the decoding); the other six appear in no public listing we found:

| Code | Name | What it does |
|---|---|---|
| L2, Square, L1, Circle, R2, Square, L1, Circle | Invuln | Invincibility (published) |
| Left, L1, L1, Right, R1, R1, Up, Down | DbgInfo | Debug information (published): the developers' readout, `0x8001D048` |
| R2 ×4, R1, Up, Down, Down, Circle, Square ×2, L2 ×3 | DbgCheats | **unpublished**: the debug-cheat master switch (kind 0xE). LoadSoak and FlyCam do nothing without it |
| R2, Left, Right, R1, L1, Up, Down, L2 | AllLevels | Level select (published) |
| Square, L1, R1, Up, Circle, L2, R2, Down | Ammo | Infinite musket ammunition (published) |
| Right, Circle, Square, Square, R1, R2, Left, L2 | LoadSoak | "View all intermission sequences" (published) = **Level Soak**: callback `0x800580D0` sets exit type 14; needs DbgCheats on first |
| Up, L1, Down, R1, R2, Down, L2, Up | FlyCam | FlyCam option (published) |
| L1, L1, R2, L2, R1, R1, L2, R2 | No clock on race levels | **unpublished** (our "No Race Clock" feature forces it) |
| L2, L2, L1, L1, Circle, R2, Circle, Triangle | Add100C | **unpublished**: +100 drubloons (`0x8007ADBC(100)` adds to `0x800C4980`) |
| L2, L2, L1, L1, Circle, Square, Square, Circle | AddScroll | **unpublished**: +1 scroll (`0x8007AE14`, byte +6 of the level record) |
| L2, L2, L1, L1, Circle, Left, Square, Circle | VendToken | **unpublished**: +1 vending token (`0x8007AEC8`, byte +7) |
| L2, L1, Left, L2, Circle, Left, Square, Circle | Credits | **unpublished**: straight to the credits (`0x800581A8`: next level 19, exit type 4) |

Tried on the original disc with buttons only (BizHawk, 2026-12-22): Credits works at the main menu (0.7 s after the last press) and also in a level's and a race's pause menu; +100 drubloons and +1 crystal
(VendToken) work in a level's pause menu, and +1 scroll six times gives that level's token. The codes are read by `0x80057A8C`, called from the menus (`0x80069AC8`). They are cheat codes, so they don't count in a speedrun.

**Level Soak.** The level exit handler `0x8001D0DC` dispatches on the exit type
(`0x800B4138`, 15 cases, table `0x80015248`). Type 14 calls `0x80057C54`, which picks the
next level (slot + 1, wrapping at 25, skipping empty entries of the level table
`0x800AA05C`, or a list at `gp+0x924`), and type 14 is sticky: every following level exit
continues the soak. "Level Soak has looped, press start to exit" when it is back at the
start. With the console, it is a ready-made automatic tour of every level, with load
times. Enter DbgCheats, then LoadSoak: the soak's callback declines while DbgCheats is off
(the code is still accepted, with the horn, but the option stays off).

**A full soak, measured** (console, October 2026). It goes Title, Hub, Demo 1-3, Levels
1-14, Credits, playing each level's intro movie and loading it completely, then moving
on: a loader stress test. Times from the level change to "data loaded" (movies included;
the console now times the load from its first file and the movie apart), and the least
heap each level ran with:

| Level | Loaded after | Disc interrupts | Heap low point |
|---|---|---|---|
| Title / Hub | 5.0 / 3.5 s | 701 / 507 | 46,736 / 257,840 |
| Demo 1 / 2 / 3 | 9.4 / 15.5 / 9.3 s | 1,278 / 2,101 / 1,228 | 36,872 / 82,660 / 71,988 |
| Level 1 / 2 | 13.1 / 12.4 s | 1,731 / 1,598 | **3,956** / 57,192 |
| Level 3 / 4 | 12.6 / 12.4 s | 1,661 / 1,635 | 14,468 / **1,808** |
| Level 5 / 6 | 12.4 / 12.0 s | 1,643 / 1,578 | 23,424 / 36,936 |
| Level 7 / 8 | 11.9 / 11.8 s | 1,578 / 1,545 | **3,724** / **4,972** |
| Level 9 / 10 | 10.2 / 10.5 s | 1,409 / 1,452 | 112,868 / 33,088 |
| Level 11 / 12 | 9.9 / 9.3 s | 1,380 / 1,165 | 88,204 / 332,812 |
| Level 13 / 14 | 8.5 / 10.8 s | 1,047 / 1,494 | 197,568 / 23,424 |
| Credits | 6.1 s | 818 | 571,260 |

At the end, the game's notice: "Level Soak has looped, press start to exit or ignore to
continue" (Cheats.c line 433), in its notice screen.

**The notice screen** (`0x8003BB74`, the error report). A box cleared in the severity's
colour - **red** for errors, **green** for warnings, **blue** for notices - with "file line
N" and the message centred in the game's font; warnings add "(press start to continue)".
It is not modal: each call draws it for four frames (with VSync, holding the game) and
returns; the soak calls it each frame while it waits for Start. Without its usual font it
falls back to Sony's debug font (FntOpen/FntPrint, `0x8009CCF4`/`0x8009D2CC`).

First run with the console (Level 1): every file the game opens, in order (`\LANG.PAR`,
`\D1\GLOBAL.WAD`, `\GLOBAL.PAR`, `\D1\FRONTEND.WAD`, `\D2\STUB1_2.WAD`, `\D2\LEVEL1.WAD`,
`\MOVIES\SEQ01.STR`); Level 1 playable 17-21 s after leaving the menu (intro movie and
first conversation included), the Hub after 4 s; the heap at its low point: Title 46,736
bytes free, Demo 1 36,872, **Level 1 3,956**, Hub 257,840.

## Level names, and a level editor's menu (October 2026)

The language text (loaded once at boot, the same address in every level) has the
levels' names by slot at `0x800F0EFC` ("INVALID", Hub, three "INVALID" for the demos,
then Montressor, Montressor, Spaceport, Spaceport, The Legacy, The Legacy, Treasure
Planet, Treasure Planet, Spaceport Race, Legacy Race, Montressor Race, Scroop Boss,
Silver Boss, Treasure Planet Race) and a second list by world at `0x800F10E1`
(Montressor, Montressor Race, Spaceport, Scroop Boss, Spaceport Race, The Legacy, Legacy
Race, Treasure Planet, Silver Boss, Treasure Planet Race). Level Select and the console
use them.

Just before them, at `0x800F0E6A`: **File, Edit, View, Options, Sky, Flycam, World,
Objects, Enemies, Dead Objects, Pickups, Load, Save** and three slider bars - the menu of
a level editor, matching the render profiler's LEVEL EDITOR pass (whose table entry at
`0x800C3E68` pairs the name with bytes drawn per frame, 0 in play). The text shipped;
whether the editor's code did is the next question for custom levels.

## Intro movies (October 2026)

The level start (`0x8001B3B4`, the end of the routine that sets the play state at `0x8001B348`)
plays the current slot's intro movie: the level record's `+0x34` (`TP_LR_MOVIE`), a pointer to a
movie record (0x24 bytes each from `0x800A9B68`, the path first: DI_LOGO, SEQ13, MGN_15A, SEQ01,
SEQ02 ...), through `0x8005290C` and the player `0x80051CB8` ("Playing %s"). It is skipped when
`0x800B5A2C` is 4: the exit handler writes 8 there for exit type 1 (the title's load path; New Game is type 3) and 4 for type 2.

| Slot | Movie | Slot | Movie |
|---|---|---|---|
| Levels 1, 2 | SEQ01 | Level 10 | SEQ07 |
| Levels 3, 4 | SEQ03 | Level 11, Demo 2 | SEQ02 |
| Levels 5, 6 | SEQ06 | Level 12 | SEQ04 |
| Levels 7, 8 | SEQ08 | Level 13 | SEQ09 |
| Level 9 | SEQ05 | Level 14 | SEQ10 |
| Credits | SEQ11 | Title, Hub, Demos 1, 3 | none |

The title's FRONTEND plays movies itself too (`0x800DF948`, from a table at `0x800E3614`).

## The pause menu (October 2026)

For Level Select. The pause menu is built each time the game pauses by `0x8006B530`
(reconstructed by following its stores with the constants it writes):

* **Pages**, 0x24 bytes from `0x800C4FE0`: `+0x04` title label, `+0x0C`/`+0x0D`/`+0x0E`
  first, last and selected item, `+0x10` flags, `+0x12` transition counter, `+0x18`
  the engine `0x8006BD40` (called every frame for the open page), `+0x20` the pool.
  Page 0 is the pause page (items 0-7), page 2 Options (13-17), page 1 a page inside
  Options (9-12), pages 3 and 4 single-item confirmations (19, 18).
* **Items**, 20 records in the pool `0x800C4DB0`: word 0 = flags << 16 | index; flags
  0x0001 slider, 0x0002 back, 0x0004 submenu, 0x0008 toggle, 0x8000 handler; `+0x08`
  handler, `+0x0C` label, `+0x14` value, `+0x18` the page a submenu item opens (item 4 ->
  Options, item 15 -> page 1). **Item 8 is never written**: free, right after the pause
  page's last item.
* **The engine** finds the selected item as `0x800C4DB0 + sel * 0x1C` (hard-wired, not
  through the page's pool pointer), so every page's items must be in this pool. A back or
  submenu item runs an 8-frame slide (`+0x12`); then a submenu pushes the page
  (`0x8006AFC8`, stack of four at `0x800C4D9C`, depth `0x800B4F20`) and initialises the
  new one (`0x8006AF34`, which picks its selected item), and a back item pops
  (`0x8006B028`). Leaving the Options pages applies their settings (special-cased by
  address).
* **The sound samples go by an item's number, not by the page**: after drawing, the engine goes through the open
  page's items; the one just selected (flags 0x10 and 0x80) starts the looping effect if word 0's low half is 10
  (slot in `0x800B4F8C`), the music sample if 11, the speech sample if 12 (step, track and flags at `0x800B4F44`,
  `48`, `4C`), and only 9 asks which page is open. The title's menu does the same with 12, 13 and 14 (11 stops them).
  So an item of ours in a borrowed place needs a number of its own.
* **Leaving the level**: item 7's handler `0x8006D8F4`, on confirm, closes the page
  (flags `| 3`, `& ~0x200`), restores the state from before the pause
  (`0x8005955C(*0x800B6190, 0x8006B0B8, 0)` - the engine's own close path does the same),
  and requests exit type 7. Exit type 4 goes to the slot in `0x800B4950` and does nothing
  else (types: 1 that plus a new-game flag, 2/3 a level with the progress data reset, 4
  plain, 5 the next level after this one, 14 Level Soak).

## Earlier findings worth knowing

* **Seam tables.** Jim's body and attachments share screen positions through a table
  after the model's lists; a model copy without it made the game copy garbage over
  his weapon arms every frame (the "stray bytes" bug).
* **The HUD.** Moving panel x fed back into the game's easing and ran panels away;
  moving each element's draw offset does not. Live panels end with the HUD's empty
  routine; leftovers of earlier levels do not.
* **Riders.** In races Jim is a block of vertices inside the vehicle's model; his
  frames are raw words, one per vertex.
* **The write watch** (`PSX_PARITY_TRACE` / `PSX_PARITY_WATCH`) never armed in this
  build; static search of the code in RAM snapshots found the writers instead.

## Reading code from a snapshot

The game's code is in every RAM snapshot (main program from `0x80010000`, the level's
code from `0x800D8DA4`). The Python `capstone` package disassembles it; searching for
stores to a field offset (`sh rt, 0x16(rs)`) or for constants (`li rt, 48`) finds the
code that writes what a snapshot comparison showed changing.
