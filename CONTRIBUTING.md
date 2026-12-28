# Contributing

Bug reports and fixes are welcome. Crashes go on the
[issues page](https://github.com/kingTaven/TreasurePlanetRecomp/issues) with the crash form
(README, "If the game crashes").

## What is where

| Path | What it is |
|---|---|
| `src/mods/` | Everything we add to the game. Start with `tp_plugin.c` and `docs/ARCHITECTURE.md`. |
| `tests/` | The tests for `src/mods` (`docs/TESTING.md`). |
| `game.toml` | The recompiler's settings for this game: hooks, patches, video. |
| `mods/` | The Mods page's package (`treasureplanet.debug`). |
| `patches/` | Our changes to the framework, as diffs against the commits in `framework_pins.txt`. |
| `tools/`, `scripts/` | Build helpers and the release packagers (`tools/README.md`). |

## Working on it

1. Build it (README, "Building from source").
2. After a change, run `pwsh tools\run_tests.ps1`, and check in game what the tests can't
   see (the end of `docs/TESTING.md`).
3. A framework change: make it in `psxrecomp/` (or `recomp-ui/`), commit it there, then write
   the patch again from the commit `framework_pins.txt` names, e.g.
   `git -C psxrecomp diff --ignore-submodules=all 229ab6d9 HEAD > patches/psxrecomp-local.patch`, and
   add a test under `psxrecomp/runtime/tests` when you can.

## Code

- C11. Game addresses and facts go in `tp_game.h` with a name, never as bare numbers in a module.
- Follow the five rules in `docs/ARCHITECTURE.md`: put back only what is still ours, notice
  when the game rebuilds things, log with `tp_log`, SDL only in `tp_platform.c`.
- Comments are short and say why. What the code does should be clear from the code.
- No dead code, no commented-out code, no history in comments: git keeps that.
- Small commits, each with a message that says what changed and why.

## Never commit

- Anything from the game's disc: its code, sound, pictures, extracted files or disc images.
- A BIOS image. Releases use OpenBIOS.
- Logs, crash reports or settings files from your PC: they hold your folder names.

By contributing you agree that your work is published under this project's license
(`LICENSE`, PolyForm Noncommercial 1.0.0).
