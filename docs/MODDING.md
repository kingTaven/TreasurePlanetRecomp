# Make your own mod

For Treasure Planet Recompiled 1.0.0, tried on Windows with the US disc.

## What you can do

| You want to | What it takes |
|---|---|
| Change how a surface or a picture looks | A texture pack: a picture editor, no code (part 1) |
| Change a few numbers or bytes of the game | A small text file, and knowing where they are (part 2) |
| New moves, menus or other behavior | Code, built from source (part 3) |

There is no level editor, and these steps don't cover new models, sounds, music or films.

**Never share the game's own pictures or other data.** They aren't yours or ours to give away.
Share only what you made yourself.

## 1. A texture pack

A texture is a picture the game wraps around things: floor boards, walls, clothes, letters. The
game can save the ones it uses, and show your picture in place of any of them.

Your pack lives in `build-release\mods\texture-packs\SCUS-94647` inside the game folder. It has
two folders: `dumps` (what the game saved) and `replacements` (your pictures).

### Try the ready example

This puts a blue and white checker with pink stars on the deck behind the title menu.

1. Start the game's launcher and open **Mods**. Tick **HD Texture Packs** (under Visual). Use
   **Open folder** there: it makes the folders and shows them.
2. Download the PNG file from
   [examples/first-texture-pack/replacements](https://github.com/kingTaven/TreasurePlanetRecomp/tree/main/examples/first-texture-pack/replacements)
   on GitHub into your `replacements` folder. Don't rename it.
3. Leave **Load replacements** on and **Dump textures** off. Keep the renderer on OpenGL, which is
   what the game uses unless you changed it.
4. Press Play. The deck at the bottom of the title screen is now checkered.

To undo it, untick the mod or delete the file.

### Make your own

1. In **Mods**, turn **Dump textures** on and **Load replacements** off.
2. Play to the place with the thing you want to change, then quit the game. The `dumps` folder
   now holds PNG files. The title screen and its menu alone gave 378.
3. In File Explorer, choose View, then Large icons, and find your texture. One surface can use
   several pictures that look alike. If you can't tell which is which, copy a few into
   `replacements`, paint each one a different plain color, and see which color turns up.
4. Copy your texture into `replacements` and paint over it. **Keep the file name exactly**: the
   game finds the picture by its name. Keep the size, or make it exactly 2 or 4 times as wide
   and as high. (`64x64` in the name means 64 by 64; 4 times is 256 by 256.)
5. Turn **Load replacements** on and **Dump textures** off, then press Play. The game reads your
   pictures when it starts, so restart it after every change.

The game still adds its light and shade on top, so your colors can look warmer or darker than in
the editor. To share your pack, send only the files you drew yourself.

The example picture was drawn by `examples\first-texture-pack\draw.py`. You don't need it. To run
it you need Python with the Pillow library: `python draw.py NAME-OF-THE-TEXTURE.png`.

## 2. A mod that changes bytes

A mod can be one text file that tells the game: "at this address there should be these bytes;
put those there instead." No compiling. The hard part is knowing an address. This example turns
the loading bar of the first level green.

1. Open PowerShell in the game folder. These two lines read what the file needs from **your**
   copy of the game. The first gives a long fingerprint, the second three bytes:

   ```powershell
   (Get-FileHash disc\SCUS_946.47).Hash.ToLower()
   ([IO.File]::ReadAllBytes("$pwd\disc\SCUS_946.47")[0x9AA40..0x9AA42] | % { "{0:x2}" -f $_ }) -join " "
   ```

2. Make the folders `build-release\mods\installed\example.green-bar\1.0.0` and, in the last one,
   a file named `manifest.toml` with this inside. Put your two results where the capitals are:

   ```toml
   format_version = 15
   id = "example.green-bar"
   version = "1.0.0"
   name = "Green loading bar"
   author = "you"
   description = "The first level's loading bar is green."
   resolver = "declarative"
   save_compatibility = "shared"

   [[target]]
   game_id = "SCUS-94647"
   [target.disc_files]
   "SCUS_946.47" = "YOUR FINGERPRINT"

   [[feature]]
   id = "bar"
   name = "Green loading bar"
   description = "The first level's loading bar is green."
   default_enabled = true

   [[patch]]
   feature = "bar"
   target = "main_exe"
   address = 0x800AA240
   expected = "YOUR THREE BYTES"
   replace = "00 ff 00"
   ```

3. Start a new game. The bar on the first level's loading screen fills in green (`replace` is
   red, green, blue). To remove the mod, delete the `example.green-bar` folder.

`expected` is a safety check: it must match what the game has. Don't share a mod that carries long
runs of the game's own bytes. Changed bytes can also change how the game plays.

The launcher's Mods page also has **Install .psxmod**, for mods packed into one file; packing one
is not covered here. The full format: `psxrecomp\docs\MOD_PACKAGES.md`.

## 3. Mods with code

New behavior is written in C, in `src/mods` of the source repository, and built into the game
together with it: see "Building from source" in the README. A mod package can't bring its own
program code. A new level is code and data too: `tools/crash` and `tools/levels` show how Cortex
Power 1 is made.
