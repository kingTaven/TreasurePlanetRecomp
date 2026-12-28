# Data formats

All values little-endian. Addresses `0x80xxxxxx` are main RAM, `0x9Fxxxxxx` our
Expansion memory.

## The game's model record (FE07)

| Offset | Content |
|---|---|
| +0x00 | tag `0xFE070200` |
| +0x04 | u16 texture entries, u16 colors (at most 128) |
| +0x08 | u8 first seam entry, u8 -, u8 parts, u8 seam entries used |
| +0x10, +0x18 | u16,u16 bytes per frame (vertices x 4) |
| +0x14 | -> texture entries, 12 bytes: `clut|v0u0`, `tpage|v1u1`, `pad|v2u2` |
| +0x1C | -> colors, 4 bytes: GPU command byte, then B, G, R |
| +0x20 | 48 pointers: 4 parts x 2 variants x 3 `[start, end)` triangle lists: 0 colored (G3), 1 G3 + draw mode, 2 textured (GT3) |

Triangle, 8 bytes: word 0 bits 4-12 / 13-21 / 22-30 vertex indices, bit 31 cull back
face, bits 0-1 depth bias; word 1 bits 0-6 / 7-13 / 14-20 color indices, 21-31
texture entry. A color word **must** carry the GPU command byte (`0x30` for G3):
without it the triangles draw nothing.

**Seam table**: 4-byte entries right after the last part's lists (the end pointer of
that part's third list). Every frame the game copies screen positions through it
(Jim's body -> his attachments), so every model copy must carry it.

## Animation records (FE03)

Animation tables point at the header word; the tag word sits just before it.

| Offset | Content |
|---|---|
| -4 | tag `0xFE03....` |
| +0 | flags << 24, frame count in the low 16 bits |
| +4 | one pointer per frame; with flag bit 0, then one root-motion word per frame |

Frame formats by flag:
* **2** - Jim's own: a header `[Lx, Ly, Ry, Lz, Rz, bits]` (6 halfwords), then the
  vertices as a bit stream; field = `((w << L) >>a (R - 1)) & ~1`. Frame 0 is a
  keyframe, later frames are changes (decoders `0x80024FE4`, `0x80025068`).
* **4, 5** - raw: one word per vertex, x / y / z in 10 / 11 / 11 bits (5 loops).
  The races use these.
* **Crash's blob** - raw keyframes after a 12-byte layout header: x bits 0-10,
  y 11-21, z 22-31, each times 2.

The game decodes the playing frame into the **decoded vertex buffer** (8 bytes per
vertex: s16 x, y, z, pad; its address is at player object +0x48) that the model draws from.

## TPCR - the character blob (`crash_tp*.bin`)

Written by `tools/crash/crash_to_tp.py`, read by `tp_char.c`. Header, 12 u32:

| # | Content |
|---|---|
| 0 | `"TPCR"` |
| 1 | version (1-5) |
| 2 | vertex count (Jim's + 1 spare) |
| 3 | model offset (an FE07 record) |
| 4, 5 | record count, record table offset |
| 6 | slot map offset: one byte per Jim slot, the record index or `0xFF` |
| 7, 8 | relocation count, relocation list offset |
| 9 | bounding radius |
| 10 | slot map length (v2+) |
| 11 | spin block offset (v4+, 0 = none) |

Every offset in the file that must become an address is listed in the relocation
list; the loader adds the load address to each. Version 3+ leaves room after the
model's lists for Jim's seam table, copied in at swap time.

**Spin block** (`"SPIN"`): +4 model, +8 frames (s16 x, y, z, pad per vertex), +12
frame count, +16 ticks, +20 n, then n x {ground slot, hold record}. Version 5 then
adds the spin model's vertex count and up to 4 VRAM images
{x | y << 16, w | h << 16, pixels}, written to video memory at spin start.

The blob is named for the Jim it was built for: `crash_tp.bin` for Level 1's coat Jim
(207 vertices), `crash_tp_<n>.bin` for a Jim with n vertices (`crash_tp_179.bin`: the
shirt Jim of Levels 3-8, the demos and the bosses).

## TPRD - the riding sets (`crash_ride.bin`)

Written by `tools/crash/crash_ride.py`, read by `tp_ride.c`.
Header: `"TPRD"`, u32 version 1, u32 set count, u32 -, then one u32 offset per set.

A set:

| Offset | Content |
|---|---|
| +0 | u16 model vertex count |
| +2 | u16 anchors (model +0x08 low half) |
| +4, +6 | u16 first vertex of Jim's block, its length |
| +8 | u16 record count |
| +10, +12 | u16 colors, triangles |
| +16 | 16-character label |
| +32 | u16 frame count per record (padded to 4 bytes) |
| then | colors (u32, with the GPU command byte), triangles (8 bytes, vertex indices relative to Jim's block), frames (u32 per Jim vertex, every frame of every record in order) |

A rider matches a set when vertex count, anchors, record count and every record's
frame count are equal.

## Level files

How the game's level files are laid out is described at the top of the tools that read and write them, in `tools/levels`:
`tp_lpf.py` (the files a level consists of), `tp_place.py` (its placement file), `tp_world.py` (its world), `tp_crashtex.py`
(textures and palettes) and `tp_points.py` (named points). `tp_crashscene.py` describes the scenery file of Cortex Power 1.
