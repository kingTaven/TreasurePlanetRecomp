# tools

Everything that runs outside the game: the pipeline that makes Crash and his level from two discs, checks,
and log readers. (The game-side code is `src/mods`, see `docs/ARCHITECTURE.md`.)

## Crash and Cortex Power 1

`crash\make_crash.py` does all of it, in about 25 seconds, with nothing but Python 3.11 or newer.
`Add-Crash-Bandicoot` in the game's folder starts it for a player. None of what it makes may be passed on:
it is made of both games.

```
Treasure Planet disc ── jim_disc.py ──────▶ Jim in his coat, Jim in his shirt, the riding Jims
Crash 1 disc ────────── crash1_export.py ─▶ Crash and his moves (model WillG), the spin (WiBlG)
                          ├─ crash_to_tp.py ─▶ crash_tp.bin, crash_tp_179.bin    (on foot)
                          └─ crash_ride.py ──▶ crash_ride.bin                    (the races)
Both discs ──────────── levels\tp_customlevel.py ─▶ mods\installed\treasureplanet.cortex-power-1
                          levels\cortex_power_1.toml says what the level is made of
```

## Everyday commands

| Task | Command |
|---|---|
| Make Crash and the level for the game in `build-release` | `python tools\crash\make_crash.py "Crash Bandicoot (USA).cue"`, then F7 in game reloads Crash |
| Test `make_crash.py` itself, without a disc | `python tools\crash\test_make_crash.py` |
| Prove a tool change changed nothing | the same with `--disc <Treasure Planet disc> --out <empty folder>` |
| Test the plugin | `pwsh tools\run_tests.ps1` (after a game build) |
| Regenerate the game code (after changing `game.toml`) | `pwsh tools\regen.ps1`, then rebuild |
| HUD of every level, from run logs | `python tools\hud_audit.py "<logs>\tour_*.log"` |
| Level tour table | `python tools\tour_summary.py "<logs>\tour_*.log"` |

**Changing a tool:** `make_crash.py` knows the SHA-256 of all six files (`SUMS`), which are the same on every PC.
With `--out` it changes nothing in the game and says whether they still are. If Crash or the level is meant to
change, look at it in the game, then put the new numbers in.

## The files

### `crash\` - Crash

| File | What it does |
|---|---|
| `make_crash.py` | All of the above, step by step, with a check of both discs first and of the files last. |
| `jim_disc.py` | Jim, his moves and the riding Jims of the races, straight from the Treasure Planet disc. |
| `crash_to_tp.py` | One character blob (TPCR, `docs/FORMATS.md`) for one Jim: Crash matched to Jim's vertices, his own and retargeted animations, the spin. |
| `crash_ride.py` | `crash_ride.bin` (TPRD): Crash posed on every riding Jim. |
| `crash_space.py` | Crash in Treasure Planet's space: placement, size, colors and lighting. Shared by both builds, so Crash looks the same on foot and riding. |
| `crash_mesh.py` | Simplifies Crash to a given vertex count, keeping original vertices. |
| `crash_bones.py` | The skeleton retarget of Jim's animations onto Crash. |
| `ride_bones.py` | Poses Crash on a riding Jim from a few measured control points. |
| `tpcr_blob.py` | The byte buffer the blobs are written into (offsets and relocations). |
| `crash1_export.py` | Crash (or another Crash 1 model) and his animations from the Crash 1 disc. |
| `crash1_common.py`, `crash1_nsf.py`, `crash1_inventory.py` | Readers for discs (any image the setup takes) and for the Crash 1 disc's NSF files; the inventory lists every model and animation. |
| `crash1_world.py`, `crash1_zones.py` | A Crash 1 level's scenery with its textures; its zones, crates and start. |

### `levels\` - Cortex Power 1

| File | What it does |
|---|---|
| `cortex_power_1.toml` | What the level is made of: Crash's level S0000003 at 0.28 of its size, Treasure Planet's Level 2 for everything else. |
| `tp_customlevel.py` | Builds a level from such a description: its own files, added to the disc in the game's memory, and its entry in the menus. |
| `tp_crashscene.py` | The whole Crash level at full detail in a scenery file, which `src/mods/tp_scene.c` draws and makes solid. |
| `tp_crashthings.py` | The level's own crates, robots, platforms, doors, sounds and songs, put into that file; `src/mods/tp_gool.c` runs them, `tp_tunes.c` plays them. |
| `tp_crashtex.py`, `tp_crashlevel.py`, `tp_decimate.py` | Its textures in the video memory; crates, pickups and the start in their places; fewer triangles for a smaller version of a level. |
| `tp_lpf.py`, `tp_place.py` | A level's placement file, read and written. |
| `tp_world.py`, `tp_points.py` | A level's world record and its named points (start, cameras), read and written. |
| `tp_package.py`, `tp_lpf_patch.py` | Changed or added level files as a mod package. |

### Top level

| File | What it does |
|---|---|
| `run_tests.ps1` | Builds and runs the plugin test suite (`docs/TESTING.md`). |
| `proof\proof_all.py` | Plays the demos on BizHawk and in the game and compares them step by step (`docs/PROOF.md`). |
| `regen.ps1` | Regenerates the recompiled game code with `psxrecomp\psxrecomp_cli.py` and checks every entry hook listed in `game.toml` made it in. |
| `sync_mods.ps1` | Copies the repo's mod packages into `build-release\mods\bundled`, where the game reads them. |
| `hud_audit.py` | Checks every level's widescreen HUD from run logs. |
| `tour_summary.py` | One table of a level tour from run logs (fallback slots need Research Tools ticked). |
| `sync_symbols.py` | `symbols.toml` into `psx_symbols.h` (framework naming helpers). |
