# Treasure Planet Recompiled

A native PC version of Disney's Treasure Planet for the PlayStation (USA, SCUS-94647),
built by static recompilation with [psxrecomp](https://github.com/mstan/psxrecomp).
The game's code is translated to C from your own disc when you build it. None of the
game's code, sound or pictures is in this repository (the one exception is the launcher's
box art, the US cover): you need your own copy.

## What's added

Always on:

- Quit to Desktop on the title screen.
- "TPR" and the version (for example "TPR 0.1.4") in the bottom right corner of every
  loading screen, in the game's own gold font, so a recording shows which version it was.
  It shows only on loading screens, never while you play.
- A larger render space, so busy scenes no longer stop the game with its render-overflow
  error.
- Crash reports (see below).

Off until you switch it on:

- Widescreen, with the HUD, menus and prompts laid out for it: the game's Options menu.

On the Mods page, each one off until you tick it. At the top, under 60 FPS:

- **60 FPS (Smooth Motion)**: levels, races, scenes and menus move at 60 frames a second instead
  of 30. The PlayStation game draws 30 pictures a second; the mod draws one more between every
  two of them, from where things are in the game's own 3D world. So nothing smears, there is no
  added delay, and the game itself runs exactly as before. It works with both renderers
  (Software and OpenGL), in 4:3 and in widescreen. If your PC can't keep up, the mod takes a
  break by itself rather than slow the game down. Films stay as they are.
- **Steady Speed**: takes the PlayStation's own slowdown out of busy places, like the start of the
  second Legacy level and the races. It gives the emulated processor more time, which changes the
  game's timing a little.

Under Debug & Practice:

- **Level Select** in the pause menu: every level, boss, race and attract demo, grouped by
  world, plus Restart this level.
- **Debug Info**: an overlay with the frame rate, frame time, level and menu state.
- **Start Level**: a Warp to... entry on the title screen.
- **FlyCam** (L3 + R3): the developers' free camera.
- **Instant Title**: boots straight to the title menu.
- The developers' own options: Unlock All Levels, Invulnerability, Ammo (the game's published
  infinite musket ammunition cheat), No Clock on Race Levels.
- **Console** (`` ` `` key): the game's own debug messages and error reports, load times,
  the level and game state, free memory and disc activity. If the game stops itself on an
  error, it says where and why.
- **Research Tools**: RAM and VRAM snapshots (F5, F8, into `research\disc`) and logs, for
  reverse engineering.

Under Characters:

- **Crash Bandicoot** (F11): play as Crash on foot and on the race vehicles; Triangle spins.
  His files are built from your own Crash Bandicoot disc, see below.

Level Select and Crash Bandicoot keep a part of the game's memory for themselves. So a save state
only loads with the same of these two switched on as when you made it; if it doesn't fit, the game
says so and nothing changes.

## Download (Windows)

Get `treasureplanet-<version>-windows-x64.zip` from
[Releases](https://github.com/kingTaven/TreasurePlanetRecomp/releases), unzip it into a
folder of its own and run `TreasurePlanet_Recompiled.exe` there. On first launch it asks for
your disc: an image of the US release (SCUS-94647), the .cue with its .bin. It generates the
game's code from it and builds the game on your PC. That takes a few minutes, and the first
time it downloads a free compiler pack, which brings its own Python: nothing else to install.
The download holds none of the game's code, sound or pictures, only the launcher's box art.

- Windows SmartScreen may stop the first start ("Windows protected your PC"): More info, then
  Run anyway.
- Keep the folder somewhere short and local, like `C:\Games\TreasurePlanet`, not in a
  OneDrive folder.
- The compiler pack (a 210 MB download, 0.8 GB unpacked) goes to
  `%LOCALAPPDATA%\retcomm\toolchains`, and its `bin` folder is added to your user PATH.
  Delete both to remove it.

To update, unzip the new version over your game folder, replacing the files, and run
`TreasurePlanet_Recompiled.exe` in the main folder: it sees the new version and builds the
game again. Your saves and settings stay.

## Download (Linux, test build)

The Linux build is still a test build. It is tested on Ubuntu 24.04 running inside Windows (WSL),
and so far one player has it on a Linux PC, with Bazzite. If it crashes or won't start, please
report it (see below).

Get `treasureplanet-<version>-linux-x64.AppImage` from
[Releases](https://github.com/kingTaven/TreasurePlanetRecomp/releases), make it executable
(its Properties, Permissions, "Allow executing file as program", or
`chmod +x treasureplanet-*-linux-x64.AppImage`) and double-click it. It runs on 64-bit Linux
with glibc 2.35 or newer: Ubuntu 22.04 and newer, Debian 12+, Fedora 36+, Arch, Mint 21+,
SteamOS 3 in desktop mode and Bazzite, on Wayland or X11. Nothing to install: it uses `curl`,
`python3` and your OpenGL driver, which desktop Linux has.

- The first start copies the game into `~/.local/share/TreasurePlanetRecompiled` (start it
  with `TPR_HOME=<folder>` for another place), asks for your disc and builds the game there.
  The first time it downloads a compiler pack (830 MB, 2.6 GB unpacked) into
  `~/.local/share/retcomm/toolchains` (`$XDG_DATA_HOME/retcomm/toolchains` if you set that):
  delete that folder to remove it.
- Your saves, settings, logs and crash reports are in that folder. Keep it on a Linux drive
  (your home folder is one): on an exFAT drive, as many USB sticks are, the game builds but
  runs slower.
- If the AppImage doesn't open (no FUSE on the system), start it with
  `--appimage-extract-and-run`.

Or the `.tar.xz`: unpack it into a folder in your home and run `./AppRun` inside
`TreasurePlanetRecompiled`. Everything then stays in that folder.

To update, double-click the new AppImage (or unpack the new `.tar.xz` over the old folder): it
updates the files and builds the game again. Your saves and settings stay.

## With RecompLauncher (Windows and Linux)

[RecompLauncher](https://recomplauncher.com/game/treasureplanetrecomp) installs the game,
updates it and starts it for you. It asks for your disc once and builds the game from it, as the
downloads above do. The game's settings there have:

- **Picture** and **Sound**.
- **Mods** and **Debug & Practice**: a switch for each mod, all off until you turn them on.
- **Controls**: "Keyboard keys" and "Controller buttons". Click a button of the PlayStation
  controller there, then press the key or button you want for it. "Controller sticks" turns the
  sticks and the vibration off, as on the first PlayStation controller.
- **Play opens**: the game, or the game's own menu first. Its Mods page also has the options of
  each mod, and its Controls page can give each of your controllers its own buttons.

A change in the launcher shows in the game's own menu, and the other way round: the last one
counts.

## If the game crashes

If the game crashes, freezes or closes by itself, it saves a report,
`crash-reports\crash-<date>.zip` in the game folder, and asks whether you want to report it.
Some crashes close the game at once, and a frozen game is one you close yourself: then the
report comes the next time you start the game. The zip holds the game's logs and settings and
your PC's specs (Windows or Linux, CPU, memory, graphics card), and for a crash or freeze the
emulated CPU's registers with small pieces of the game's memory from that moment (its 1 KB scratch
memory and a few hundred bytes around where it stopped). No saves and none of the game's files,
and your user and PC names are taken out.

Please report crashes on the [issues page](https://github.com/kingTaven/TreasurePlanetRecomp/issues)
(you need a free GitHub account):

1. Press Yes in the crash message. The
   [bug report form](https://github.com/kingTaven/TreasurePlanetRecomp/issues/new?template=crash_report.yml)
   opens, and a folder with the zip selected. (Later: open the issues page, press New issue, then
   "Crash, freeze or error"; the zips are in `crash-reports`, with these steps in `HOW TO REPORT.txt`.)
2. Sign in, then say what you were doing when it happened.
3. Drag the zip into the "Crash report" box, wait until it has uploaded, then submit the issue.

No zip? `logs\last_run.log` in the game folder is the last run's log. If the setup fails,
`logs\setup.log` has what it printed: drag that in instead.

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
The launcher's box art is `launcher_assets/img/boxart.tga` (the USA cover, from
[libretro-thumbnails](https://github.com/libretro-thumbnails/libretro-thumbnails)); put your own there to change it.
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
[docs/FORMATS.md](docs/FORMATS.md) the data formats Crash's files use. To help, see
[CONTRIBUTING.md](CONTRIBUTING.md).

## Credits and license

Built on [psxrecomp](https://github.com/mstan/psxrecomp) and
[recomp-ui](https://github.com/RetroPortingToolKit/recomp-ui) by Matthew Stanley.

This project is made with AI assistance. Contributors: Taven and Claude (Anthropic).

This project's own code is under the PolyForm Noncommercial License 1.0.0 (see
[LICENSE](LICENSE)), the same license as psxrecomp: free to use, change and share, but not
for commercial use.

Treasure Planet is a trademark of Disney. Crash Bandicoot is a trademark of Activision.
This is an unofficial fan project, not affiliated with or endorsed by Disney, Activision
or Sony.
