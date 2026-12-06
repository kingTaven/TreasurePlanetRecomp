# Treasure Planet Recompiled

A native PC version of Disney's Treasure Planet for the PlayStation (USA, SCUS-94647),
built by static recompilation with [psxrecomp](https://github.com/mstan/psxrecomp).
The game's code is translated to C from your own disc when you build it. Nothing from
the game is in this repository: you need your own copy.

## What's added

Always on:

- Widescreen, with the HUD, menus and prompts laid out for it. Switch it in the game's
  Options menu.
- Quit to Desktop on the title screen.
- A larger render space, so busy scenes no longer stop the game with its render-overflow
  error.

On the Mods page, under Debug & Practice (each one off until you tick it):

- **Level Select** in the pause menu: every level, boss, race and attract demo, grouped by
  world, plus Restart this level.
- **Debug Info**: an overlay with the frame rate, frame time, level and menu state.
- **Start Level**: a Warp to... entry on the title screen.
- **FlyCam** (L3 + R3): the developers' free camera.
- **Instant Title**: boots straight to the title menu.
- The developers' own options: Unlock All Levels, Invulnerability, Ammo, No Clock on Race
  Levels.
- **Console** (`` ` `` key): the game's own debug messages and error reports, load times,
  the level and game state, free memory and disc activity. If the game stops itself on an
  error, it says where and why.
- **Crash Bandicoot** (F11): play as Crash on foot and on the race vehicles; Triangle spins.
  His files are built from your own Crash Bandicoot disc, see below.
- **Research Tools**: RAM and VRAM snapshots (F5, F8) and logs, for reverse engineering.

## Download (Windows)

Get `treasureplanet-<version>-windows-x64.zip` from
[Releases](https://github.com/kingTaven/TreasurePlanetRecomp/releases), unzip it anywhere
and run `TreasurePlanet_Recompiled.exe`. On first launch it asks for your disc, generates
the game's code from it and builds the game on your PC. That takes a few minutes, and the
first time it downloads a free compiler pack. You need Python 3 installed. The download
contains nothing from the game.

## Building from source

You need your own disc image of the game (the .cue and .bin), Git, Python 3, CMake 3.20
or newer, Ninja and a C/C++ compiler. psxrecomp's
[BUILDING.md](https://github.com/mstan/psxrecomp/blob/master/docs/BUILDING.md) lists the
toolchains it supports; this project is developed on Windows.

```
git clone --recurse-submodules <this repository>
cd TreasurePlanetRecomp
bash psxrecomp/tools/ci/build_emitters.sh
python psxrecomp/psxrecomp_cli.py generate --config game.toml --project-root . --disc "path/to/Disney's Treasure Planet (USA).cue"
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --target psx-runtime
```

The first configure applies `patches/psxrecomp-local.patch` (our changes to the
framework) to the psxrecomp checkout. Run `build-release/TreasurePlanet_Recompiled.exe`.
Box art for the launcher is optional: put your own at `launcher_assets/img/boxart.tga`.
The program icon is the game's memory-card skull, copied off your disc when the game is built
(`scripts/game_icon.py`); your own `psxrecomp.ico` and `psxrecomp.png` in `launcher_assets/icon/` win.

`tools/regen.ps1` regenerates the game code after a change to `game.toml`, and
`tools/run_tests.ps1` builds and runs the mod tests (see `docs/TESTING.md`).

## Crash Bandicoot

Crash comes from your own Crash Bandicoot disc (USA, SCUS-94900); Jim's animations come
from memory snapshots of this game, taken with Research Tools. The steps and scripts are in
[tools/README.md](tools/README.md). When the files are built, F11 swaps Jim for Crash and
F7 reloads them after a rebuild.

## How it's put together

The mods are C modules in `src/mods`, compiled into the game next to the recompiled code;
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) explains how they hook in.
[docs/RESEARCH.md](docs/RESEARCH.md) has what we found in the game along the way, and
[docs/FORMATS.md](docs/FORMATS.md) the data formats Crash's files use.

## Credits and license

Built on [psxrecomp](https://github.com/mstan/psxrecomp) and
[recomp-ui](https://github.com/RetroPortingToolKit/recomp-ui) by Matthew Stanley.

This project's own code is under the PolyForm Noncommercial License 1.0.0 (see
[LICENSE](LICENSE)), the same license as psxrecomp: free to use, change and share, but not
for commercial use.

Treasure Planet is a trademark of Disney. Crash Bandicoot is a trademark of Activision.
This is an unofficial fan project, not affiliated with or endorsed by Disney, Activision
or Sony.
