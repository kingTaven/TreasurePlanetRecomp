# How close is it to the PlayStation?

This version is made with a lot of help from AI, and it's fair to be careful with projects like that. So here is what we compared, what isn't the
same, and how you can check it yourself.

## The same buttons, the same game

Leave the title screen alone for a while and the game shows three demos. They aren't films: they are button presses recorded on the disc, and the
game plays them back live every time. That makes them a perfect test. One wrong number somewhere, and Jim would soon run into a wall.

We let a PlayStation emulator (BizHawk) and Treasure Planet Recompiled 1.0.0 play all three, and then a stretch of Level 1, a race and a boss with
buttons of our own. After every step of the game (there are up to 30 a second) we wrote down where Jim is, which way he faces, what he is doing, his
health and lives, and where the camera is. In the race also his speed, the clock and the piece of track he is on, and in the fight where Scroop is, his
health, and the barrels and grenades.

| | Steps compared | The same |
|---|---|---|
| Demo 1 | 749 | 749 |
| Demo 2 | 749 | 749 |
| Demo 3 | 749 | 749 |
| Level 1, 30 seconds of walking, jumping and slashing | 890 | 890 |
| The Montressor Race, 40 seconds from the countdown on: hard turns, two jumps over gaps, five bumps into barriers and walls, a brake | 1,190 | 1,190 |
| The fight with Scroop, 35 seconds: dodging barrels, throwing grenades, two hits on him and two on Jim | 1,055 | 1,055 |

"The same" means the same whole numbers, with nothing rounded. Played twice, each side wrote exactly the same file both times. And to be sure that
this test can fail, we also compared one side with itself, shifted by a single step. Then only 2 to 27 of the 748 steps of a demo were still the same
(moments in which nothing moves), and in the race not one from the start signal on.

The race and the fight start from a normal save, loaded in the game's own menu. For the fight both sides used the same PlayStation BIOS, because
that's where the game gets its dice for Scroop: which way he runs, and where the barrels come from. See "Scroop has a mind of his own" below.

## What isn't the same

- **Loading is shorter.** Before the demos it takes 0.6 to 0.9 seconds less than on the emulator (for Demo 1 that's 12.4 seconds instead of 13.3),
  and before Level 1, the race and the fight 1.5 to 1.9 seconds less.
- **Slowdown is very close, not exact.** In busy places the game slows down like it does on a PlayStation. Each demo takes 25 seconds and ended
  within 1 or 2 sixtieths of a second of the emulator, and so did the 40 seconds of the race. The fight took exactly as long. But some single steps
  are a little shorter or longer.
- **Morph, sparks and smoke** move a little differently, and an enemy with a gun may fire a moment sooner or later. The game rolls dice for these,
  and it makes the first number out of how long it took to start up. So on a PlayStation they can change from one start to the next, too.
- **Scroop has a mind of his own.** With the free BIOS that comes with this version, his dice fall differently than with a PlayStation's BIOS, so
  after a few seconds he runs another way. Two PlayStation models can differ in the same way: with the BIOS of an SCPH-1001 and of an SCPH-5501 the
  same fight went apart on the emulator, too.
- **A hair faster on a 60 Hz screen.** The game keeps step with your screen, and that makes it 0.3% faster than a PlayStation. Exact speed on the
  settings page brings the console's pace back.
- **The picture is sharper on purpose.** The Faithful button on the settings page brings the old look back.
- We compared with an emulator, not with a real PlayStation, and not every level yet: with buttons of our own it's one level, one race and one boss
  so far.

## Check it yourself

You need your own disc (.cue and .bin), BizHawk with a PlayStation BIOS, Python, and the game built from source (see "Building from source" in the
README; the copy from the download has no test connection). Then:

    python tools/proof/proof_all.py --bizhawk FOLDER --cue FILE.cue --out EMPTY_FOLDER

It takes about eight minutes and tells you how many steps are the same, or the first one that isn't. You can add more, about five minutes each:

- `--level` for the stretch of Level 1.
- `--card FILE` for the race. FILE is your own memory card (.mcd, or .SaveRAM from BizHawk; it's only read). The first save on it needs 2 tokens or
  more, so that the Montressor Race is open.
- `--card FILE --bios FILE` for the race and the fight. The save needs 6 tokens or more, so that Scroop is open, and Jim should have most of his
  health. The BIOS is the one of an SCPH-1001, and both sides use it.

## What else we test before a release

- About 390,000 small checks of the code we added.
- Ten installs on Windows: fresh ones, updates over the last version, without internet, in a folder that was moved, and more. Then the same on Linux.
- A tour by script through every level, race, boss and demo, looking for errors, crashes and stops.
- Save states from the last version still load, except the ones made with Cortex Power 1 switched on.
- The download is searched for files of the game. There are none in it.

## What it asks of your PC

Measured on one fast PC (Intel Core i7-14700K, GeForce RTX 3060), in Level 1, shortly before the last speedups. It is a little less now:

| | One processor core is busy |
|---|---|
| The plain game, 30 frames a second | about 30% |
| 60 FPS mod, 60 a second | about 37% |
| 60 FPS mod, 165 a second | about 73% |

It uses about 200 MB of memory. The download is 26 MB, the finished game about 770 MB, and the compiler that builds it 800 MB more. From a button
press to the picture it takes 67 to 83 thousandths of a second. All of that is the game's own code. We haven't measured a PlayStation.

## What nobody has checked yet

No one has played this version to 100% by hand. And we haven't seen it on a Steam Deck, on an ultrawide, 120 Hz or 144 Hz screen, on a
screen with a variable refresh rate, or on a slow PC. If you have one of those, please tell us how it runs on the [issues page](https://github.com/kingTaven/TreasurePlanetRecomp/issues).
