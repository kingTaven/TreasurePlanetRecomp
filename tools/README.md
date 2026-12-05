# tools

Everything that runs outside the game: the pipeline that builds Crash's files, checks,
and log readers. (The game-side code is `src/mods`, see `docs/ARCHITECTURE.md`.)

## The Crash pipeline

```
Crash 1 disc ──crash1_export.py──────────▶ crash\crash.json + textures   (Crash, model WillG)
             ──crash1_export.py ... WiBlG─▶ spin\crash.json  + textures   (his spin)
RAM snapshot ──jim_extract.py────────────▶ jim.json, jim_L07.json ...     (a Jim and all his moves)
jim_*.json   ──jim_merge.py──────────────▶ jim_shirt.json                 (one Jim, moves from several levels)
race snapshot──surfer_extract.py─────────▶ ride\ride_L09.json ...         (a riding Jim)
                                              │
                       build_crash.ps1 ◀──────┘
                         ├─ crash_to_tp.py ─▶ crash_tp.bin, crash_tp_179.bin    (on foot)
                         └─ crash_ride.py ──▶ crash_ride.bin                     (the races)
                                              └─▶ copied to build-release; F7 in game reloads
```

The data lives outside the repo, in a folder of your choice (pass `-Data`, or set
`TP_CRASH_DATA` once):

```
CrashData\
  disc\Crash Bandicoot (USA).cue/.bin
  crash\crash.json, crash\textures\     (outputs are built here too)
  spin\crash.json,  spin\textures\
  jim.json, jim_shirt.json, ...
  ride\ride_*.json
```

RAM snapshots come from the game with **Research Tools** ticked on the Mods page: F5 saves
`research\disc\ram_NN.bin`, and the player-model report saves one
`research\disc\player_L<slot>_<model>.bin` per new player model.

## Everyday commands

| Task | Command |
|---|---|
| Rebuild Crash's files | `pwsh tools\crash\build_crash.ps1`, then F7 in game |
| Prove a tool change changed nothing | `pwsh tools\crash\check_tools.ps1` |
| Test the plugin | `pwsh tools\run_tests.ps1` (after a game build) |
| Regenerate the game code (after changing `game.toml`) | `pwsh tools\regen.ps1`, then rebuild |
| HUD of every level, from run logs | `python tools\hud_audit.py "research\notes\tour_*.log"` |
| Level tour table | `python tools\tour_summary.py research\notes\tour_*.log` |

**Changing a tool:** run `check_tools.ps1` before committing. It builds every output with
the committed tools and with yours and compares them byte for byte. `IDENTICAL` means the
game gets exactly the same files. `DIFFERENT` is expected when changing Crash is the point;
then rebuild with `build_crash.ps1` and check in game.

## The files

### `crash\` - the Crash pipeline

| File | What it does |
|---|---|
| `build_crash.ps1` | Builds all of Crash's files from the data folder and copies them next to the game. Picks, for each Jim vertex count, the `jim_*.json` with the most moves. |
| `check_tools.ps1` | The byte-for-byte proof described above (`-Ref` to compare with another commit). |
| `crash_to_tp.py` | One character blob (TPCR, `docs/FORMATS.md`) for one Jim: Crash matched to Jim's vertices, his own and retargeted animations, the spin. |
| `crash_ride.py` | `crash_ride.bin` (TPRD): Crash posed on every riding Jim. |
| `crash_space.py` | Crash in Treasure Planet's space: placement, size, colours and lighting. Shared by both builds, so he looks the same on foot and riding. |
| `crash_mesh.py` | Simplifies Crash to a given vertex count, keeping original vertices. |
| `crash_bones.py` | The skeleton retarget of Jim's animations onto Crash. |
| `ride_bones.py` | Poses Crash on a riding Jim from a few measured control points. |
| `tpcr_blob.py` | The byte buffer the blobs are written into (offsets and relocations). |
| `jim_extract.py` | A Jim and all his animations from a RAM snapshot. |
| `jim_merge.py` | Adds moves from another snapshot of the same Jim. |
| `surfer_extract.py` | The riding Jim from a race RAM snapshot. |
| `crash1_export.py` | Crash (or another Crash 1 model) and his animations from the Crash 1 disc. |
| `crash1_common.py`, `crash1_nsf.py`, `crash1_inventory.py` | Readers for the Crash 1 disc and its NSF files; the inventory lists every model and animation. |

### Top level

| File | What it does |
|---|---|
| `run_tests.ps1` | Builds and runs the plugin test suite (`docs/TESTING.md`). |
| `regen.ps1` | Regenerates the recompiled game code with `psxrecomp\psxrecomp_cli.py` and checks every entry hook listed in `game.toml` made it in. |
| `sync_mods.ps1` | Copies the repo's mod packages into `build-release\mods\bundled`, where the game reads them. |
| `hud_audit.py` | Checks every level's widescreen HUD from run logs. |
| `tour_summary.py` | One table of a level tour from run logs (fallback slots need Research Tools ticked). |
| `sync_symbols.py` | `symbols.toml` into `psx_symbols.h` (framework naming helpers). |
