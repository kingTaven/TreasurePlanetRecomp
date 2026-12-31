# Treasure Planet Recompiled

A native PC version of Disney's Treasure Planet for the PlayStation (USA, SCUS-94647),
built by static recompilation with [psxrecomp](https://github.com/RetroPortingToolKit/psxrecomp).
The game's code is translated to C from your own disc when you build it. None of the
game's code, sound or pictures is in this repository (the one exception is the launcher's
box art, the US cover): you need your own copy.

## How to play

1. You need your own copy of Disney's Treasure Planet for the PlayStation, the USA version (SCUS-94647), as a disc
   image: the .cue with its .bin.
2. Get the game with [RecompLauncher](https://recomplauncher.com/game/treasureplanetrecomp), or as a download for
   Windows or Linux (below).
3. Start it and pick your disc. The game is then built on your PC, which takes a few minutes. The first time, it also
   downloads a free compiler pack.
4. Press Play. A controller is picked up by itself. On the keyboard:

| Key | Button | On foot | In the races |
|---|---|---|---|
| Arrow keys | Left stick, D-pad | Walk and run | Steer |
| X | Cross | Jump, and jump again in the air | Go faster |
| Z | Square | Sword | Hop |
| S | Circle | Shoot | Brake |
| A | Triangle | Talk; in the air, open and close the glider | |
| E, R | L2, R2 | | Turn tighter |
| Enter | Start | Pause | Pause |

Down turns the page in a text box, X closes it. F10, or Select + L3 on the controller, opens the settings while you play:
the picture, the sound, and under Controls every key and button.

## How close is it to the PlayStation?

The demos on the title screen are button presses recorded on the disc. We let a PlayStation emulator and this version
play all three and compared them after every step of the game: Jim was in exactly the same place all 2,247 times.
Then a stretch of Level 1, a race and the fight with Scroop, with buttons of our own: the same in every step, too
(for the fight, both had the same PlayStation BIOS). What isn't the same, what else we test, and how to run the
comparison yourself: [docs/PROOF.md](docs/PROOF.md).

## What's added

Always on:

- Quit to Desktop on the title screen.
- "TPR" and the version (for example "TPR 1.0.0") in the bottom right corner of every
  loading screen, in the game's own gold font, so a recording shows which version it was.
  It shows only on loading screens, never while you play.
- A larger render space, so busy scenes no longer stop the game with its render-overflow
  error.
- Copies of your memory cards: when you start the game and there are new saves since last time, it
  puts a copy of the card in `saves\backup`, and keeps the last ten. If a save ever goes wrong, close
  the game, copy one of them into `saves` and name it `card1.mcd`.
- Crash reports (see below).

On from the start, and yours to change on the launcher's Settings page, under Display, or while
you play (F10, Picture):

- **Wobble fix**: on a PlayStation, walls, floors and textures swim and bend a little as the view
  moves. The fix keeps them steady. It changes the picture only, the game itself runs exactly as
  before. Untick it if you want the wobble back, or if the game runs slowly on your PC.
- **A sharper picture**: the 3D is drawn at four times the PlayStation's size (Internal resolution).
  The same page has smoother edges, softer textures, glow, sharpening, the look of an old TV with
  its scanlines and more, and two buttons that set everything at once: Faithful, close to a
  PlayStation, and Best.

Off until you switch it on:

- Widescreen, with the HUD, menus and prompts laid out for it: the game's Options menu, or F12.

On the Mods page, off until you tick them (only Match the Screen starts ticked, and it does nothing without 60 FPS).
Want to make a mod yourself? See [docs/MODDING.md](docs/MODDING.md). At the top, under 60 FPS:

- **60 FPS (Smooth Motion)**: levels, races, scenes and menus move at 60 frames a second instead
  of 30. The PlayStation game draws 30 pictures a second; the mod draws more between every two of
  them, from where things are in the game's own 3D world. So nothing smears, and the game itself
  runs exactly as before. It works in 4:3 and in widescreen. If your PC can't keep up, the mod
  takes a break by itself rather than slow the game down. Films stay as they are.
- **Match the Screen**: on from the start, for 60 FPS on a faster screen. It draws a new picture
  every time the screen can show one: 120 a second at 120 Hz, 165 at 165 Hz, up to 250. Where a
  scene is too much for your PC, it draws fewer for a while, then tries again. Untick
  it to stay at 60, which is also easier on a laptop's battery. Under Windows it works in a window and in borderless full screen; exclusive
  full screen stays at 60.
- **Steady Speed**: takes the PlayStation's own slowdown out of busy places, like the start of the
  second Legacy level and the races. It gives the emulated processor more time, which changes the
  game's timing a little.

Under Quality of Life:

- **Fast Loading** and **CD Speed**: shorter loading screens.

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

Under Characters and Custom Levels, if you also have the first Crash Bandicoot on disc
([see below](#crash-bandicoot-and-cortex-power-1)):

- **Crash Bandicoot** (F11): play as Crash on foot and on the race vehicles; Triangle spins.
- **Cortex Power 1**: Crash's level Cortex Power, with its crates, robots, platforms and music, to
  play as Jim or as Crash.

Under Visual:

- **HD Texture Packs**: shows the pictures of a texture pack in place of the game's own, or
  collects the game's own so you can make one. PNG and JPEG.
- **FPS Counter**: the frame rate and the game's speed over the picture; F hides and shows it.
- **Bezel Artwork**: a picture of your own beside a 4:3 game.

And under Diagnostics, **Playable Replays**: saves what you play as a replay file in `saves\replays`
when you quit. To watch one, drag the file onto `TreasurePlanet_Recompiled.exe` (on Linux, start
the game with `--replay <the file>`): the same version of the game plays it back from the start.

Level Select, Crash Bandicoot and Cortex Power 1 keep a part of the game's memory for themselves. So
a save state only loads with the same of these three switched on as when you made it; if it doesn't
fit, the game says so and nothing changes. Save states made before version 0.3.0 don't load any
more, nor do those made with Cortex Power 1 switched on before 1.0.0, so save in the game itself (on
its memory card) before you update.

## While you play

| Key | What it does |
|---|---|
| F10, or Select + L3 on the controller | The settings menu |
| Alt + Enter | Full screen |
| F1 | Save states: twelve slots, each with a picture |
| Shift + F1, Ctrl + F1 | Quick save, quick load |
| Tab, F3 | Fast forward: while you hold Tab, or on and off with F3 |
| F2 | Rewind, once you switched it on (Settings, General) |
| F4 | Scanlines |
| F9 | Takes a picture, just as you see it, and puts it in the `screenshots` folder |
| F12 | Widescreen |
| + and - on the number pad | Volume |

The launcher's Settings page lists most of them under Hotkeys, where you can change them.

### The settings menu

F10, or Select + L3 on the controller, opens it beside the game, which waits meanwhile. What you
change shows right away and stays for the next time:

- **Picture**: widescreen (16:9, 16:10 for a Steam Deck, or 21:9), internal resolution, wobble fix,
  smooth edges, texture filtering, the colors and lines of an old TV, and a way back to the
  standard picture.
- **Display** and **Sound**: full screen, window size, V-Sync, volume, and Exact speed: a 60 Hz
  screen runs the game 0.3% faster than a PlayStation, and this keeps the PlayStation's speed.
- **Controls**: the keys, or your controller's buttons. Pick one, press Enter or Cross, then the
  new key or button. If that one is already in use, the two swap. So if you'd like the camera to turn
  the other way: pick "Right stick left" and push the stick to the right.
- **Mods** and **Practice**: a switch for each. Those with a star next to them after you change
  them begin with the next start.
- **Achievements**: 20 of them, from the first token to 100%, with how far you are. They go by the
  game's own record, so what you found with an older version counts as soon as you play that save.
  None are given while Invulnerability, Ammo or No Clock on Race Levels is on. They stay on your PC,
  in `achievements.ini`.
- **Game**: resume, restart the game, back to the launcher, quit to desktop. **Go back to** takes
  you to the start of one of the last three levels you played: the game keeps them by itself
  (Autosave, which you can switch off here). You can also let the game run on while the menu is
  open.

It needs the OpenGL renderer, which the game uses unless you choose another. With the Software
renderer, F10 opens a small menu with the window size and the volume.

## Download (Windows)

Get `treasureplanet-<version>-windows-x64.zip` from
[Releases](https://github.com/kingTaven/TreasurePlanetRecomp/releases), unzip it into a
folder of its own and run `TreasurePlanet_Recompiled.exe` there. The first page, "Build tools",
downloads a free compiler pack, which brings its own Python: press Next, there's nothing else to
install. Then pick your disc, an image of the US release (SCUS-94647): the .cue with its .bin, or
a .chd, .pbp, .iso or .m3u. Last, press "Generate & rebuild": it makes the game's code from your
disc and builds the game on your PC, which takes a few minutes.
It also keeps a copy of the disc in the game folder (`disc`, about 560 MB), so your own file
can be moved or deleted afterwards. What only the setup needed goes away by itself when the game
starts for the first time.
The download holds none of the game's code, sound or pictures, only the launcher's box art.

- Windows SmartScreen may stop the first start ("Windows protected your PC"): More info, then
  Run anyway.
- Keep the folder somewhere short and local, like `C:\Games\TreasurePlanet`, not in a
  OneDrive folder.
- The compiler pack (a 210 MB download, 0.8 GB unpacked) goes to
  `%LOCALAPPDATA%\retcomm\toolchains`, and its `bin` folder is added to your user PATH.
  Delete both to remove it.

To update, unzip the new version over your game folder, replacing the files, and run
`TreasurePlanet_Recompiled.exe` in the main folder. The setup window opens with your disc
already filled in: press "Generate & rebuild", and it builds the game again. Your memory cards,
settings and mods stay. Save states made before version 0.3.0 don't load any more: save in the
game itself first.

## Download (Linux, test build)

The Linux build is still a test build. It is tested on Ubuntu 24.04 running inside Windows (WSL),
and so far one player has it on a Linux PC, with Bazzite. If it crashes or won't start, please
report it (see below).

Get `treasureplanet-<version>-linux-x64.AppImage` from
[Releases](https://github.com/kingTaven/TreasurePlanetRecomp/releases), make it executable
(its Properties, Permissions, "Allow executing file as program", or
`chmod +x treasureplanet-*-linux-x64.AppImage`) and double-click it. It is built for 64-bit Linux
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

To update, double-click the new AppImage (or unpack the new `.tar.xz` over the old folder and run
`./AppRun`): it updates the files, and "Generate & rebuild" builds the game again. Your saves and
settings stay.

## With RecompLauncher (Windows and Linux)

[RecompLauncher](https://recomplauncher.com/game/treasureplanetrecomp) installs the game,
updates it and starts it for you. It asks for your disc once and builds the game from it, as the
downloads above do. The game's settings there have:

- **Picture** and **Sound**.
- **Mods** and **Debug & Practice**: a switch for most mods, off at first (Match the Screen is on, but does nothing without 60 FPS). Bezel Artwork and
  Cortex Power 1 are only on the game's own Mods page.
- **Controls**: "Keyboard keys" and "Controller buttons". Click a button of the PlayStation
  controller there, then press the key or button you want for it. "Controller sticks" turns the
  sticks and the vibration off, as on the first PlayStation controller.
- **Play opens**: the game, or the game's own menu first. Its Mods page also has the options of
  each mod, and "Configure" on its first page gives each of your controllers its own buttons.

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

To go on from the start of the level you were in, press F10 (or Select + L3) and choose "Go back
to" on the Game page.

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

## Known issues

- With the 60 FPS mod, three small marks show for a fraction of a second: a thin orange line far away in
  Level 12, a small hole at the end of Level 2, and a medal between two rows in Level 14's results. The
  game itself isn't touched by them.
- Nobody has tried the game on a Steam Deck, on an ultrawide, 120 Hz or 144 Hz screen, on a screen with a
  variable refresh rate, or on a slow PC yet. If you have one of those, tell us how it runs on the
  [issues page](https://github.com/kingTaven/TreasurePlanetRecomp/issues).
- Loading takes 0.6 to 1.9 seconds less than on the PlayStation emulator we compared with ([docs/PROOF.md](docs/PROOF.md)).

## Building from source

You need your own disc image of the game (the .cue and .bin), Git, Python 3, CMake 3.20
or newer, Ninja and a C/C++ compiler. psxrecomp's
[BUILDING.md](https://github.com/RetroPortingToolKit/psxrecomp/blob/master/docs/BUILDING.md) lists the
toolchains it supports; this project is developed on Windows.

```
git clone --recurse-submodules <this repository>
cd TreasurePlanetRecomp
git -C psxrecomp apply --whitespace=nowarn ../patches/psxrecomp-local.patch
git -C psxrecomp/external/shared-cores/recomp-image-core apply --whitespace=nowarn ../../../../patches/recomp-image-core-local.patch
git -C recomp-ui apply --whitespace=nowarn ../patches/recomp-ui-local.patch
bash psxrecomp/tools/ci/build_emitters.sh
python psxrecomp/psxrecomp_cli.py generate --config game.toml --project-root . --disc "path/to/Disney's Treasure Planet (USA).cue"
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --target psx-runtime
```

The three patches are our changes to the framework, its disc reader and the launcher. They go in
before the first build, because the recompiler has some of them too. Run
`build-release/TreasurePlanet_Recompiled.exe`.
The launcher's box art is `launcher_assets/img/boxart.tga` (the USA cover, from
[libretro-thumbnails](https://github.com/libretro-thumbnails/libretro-thumbnails)); put your own there to change it.
The program icon is the game's memory-card skull, copied off your disc when the game is built
(`scripts/game_icon.py`); your own `psxrecomp.ico` and `psxrecomp.png` in `launcher_assets/icon/` win.

`tools/regen.ps1` regenerates the game code after a change to `game.toml`, and
`tools/run_tests.ps1` builds and runs the mod tests (see `docs/TESTING.md`).

## Crash Bandicoot and Cortex Power 1

Do you also have the first Crash Bandicoot on disc (USA, SCUS-94900)? Then you can play as Crash,
and run through his level Cortex Power. None of his game is in the download: your PC makes both,
once, from your own two discs.

1. Start the game once, so that it gets built, and close it again.
2. On Windows, double-click `Add-Crash-Bandicoot.bat` in the game's folder (should Windows stop it:
   More info, then Run anyway). On Linux, open a terminal there and run `./Add-Crash-Bandicoot.sh`
   (with the AppImage, the game's folder is `~/.local/share/TreasurePlanetRecompiled`).
3. Drag your Crash Bandicoot disc (its .cue, .chd or .pbp file) into the window and press Enter. It
   takes less than a minute.

In the game, F11 swaps Jim for Crash. The level is on the title screen: Start Game, down to "Warp to
Level 1", then Left. The programs on Crash's disc run what is in it: crates, fruit, masks, robots,
doors and platforms, with his sounds and the level's music. The way out at the end leads back to the
title screen. Both stay when you update the game, and both can be switched off on the Mods page.

Did you make the level with version 0.3.0? It was empty then, and stays that way until you start
`Add-Crash-Bandicoot` once more.

The programs that make them are in `tools/crash` and `tools/levels`; on GitHub,
[tools/README.md](tools/README.md) says what each one does.

## How it's put together

The mods are C modules in `src/mods`, compiled into the game next to the recompiled code;
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) explains how they hook in.
[docs/RESEARCH.md](docs/RESEARCH.md) has what we found in the game along the way, and
[docs/FORMATS.md](docs/FORMATS.md) the data formats Crash's files use. To help, see
[CONTRIBUTING.md](CONTRIBUTING.md).

## Credits and license

Built on [psxrecomp](https://github.com/RetroPortingToolKit/psxrecomp) and
[recomp-ui](https://github.com/RetroPortingToolKit/recomp-ui) by Matthew Stanley.

This project is made with AI assistance. Contributors: Taven and Claude (Anthropic).

This project's own code is under the PolyForm Noncommercial License 1.0.0 (see
[LICENSE](LICENSE)), the same license as psxrecomp: free to use, change and share, but not
for commercial use.

Treasure Planet is a trademark of Disney. Crash Bandicoot is a trademark of Activision.
This is an unofficial fan project, not affiliated with or endorsed by Disney, Activision
or Sony.
