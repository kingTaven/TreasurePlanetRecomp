#!/usr/bin/env python3
"""The program icon from the player's own disc: the game's memory-card skull.

CMakeLists.txt runs this when the game is built (configure), so nothing of the game's is in this repo
or in the download. The skull is a 16x16, 16-colour TIM picture inside D1/GLOBAL.WAD; it is scaled up
by whole steps so it stays sharp, on its own dark square, as the game draws it on the memory card.

    python scripts/game_icon.py --project-root . --out build/game_icon [--disc image.cue]

Looks for the disc in this order: --disc, game.toml's [game] disc, the copy the setup makes in the
[prepare_disc] out_dir (disc/), then disc.cfg. Reads .cue/.bin (raw 2352-byte sectors) and .iso
(2048). Writes psxrecomp.ico (16 to 256 px: the exe's icon) and psxrecomp.png (256 px: the window
icon) into --out. Exits 1 with a reason when there is no readable disc or it holds another picture
there (another version of the game): the build then keeps the framework's icon.
Standard library only (any Python 3.8+).
"""

import argparse
import glob
import hashlib
import os
import re
import struct
import sys
import zlib

WAD_PATH = ('D1', 'GLOBAL.WAD')
TIM_OFFSET = 0x229800                       # in GLOBAL.WAD (Treasure Planet, NTSC-U, SCUS-94647)
TIM_SIZE = 8 + 12 + 32 + 12 + 128           # header, CLUT block (16 colours), image block (16x16, 4 bpp)
TIM_SHA1 = '9880175c5e72aba6a696220e024f6c80d9e5a49f'   # the palette and pixels, to know it is the skull
SIZES = (256, 128, 64, 48, 32, 16)


class DiscError(Exception):
    pass


# ---- the disc ---------------------------------------------------------------------------------------

class Image:
    """A data track: raw 2352-byte sectors (user data at 24 for mode 2, 16 for mode 1) or 2048."""

    def __init__(self, path):
        self.f = open(path, 'rb')
        size = os.fstat(self.f.fileno()).st_size
        head = self.f.read(16)
        if size % 2352 == 0 and head[:12] == b'\x00' + b'\xff' * 10 + b'\x00':
            self.sector, self.user = 2352, 24 if head[15] == 2 else 16
        elif size % 2048 == 0:
            self.sector, self.user = 2048, 0
        else:
            raise DiscError('%s: not a disc image this script reads' % path)

    def read(self, lba, length):
        out = bytearray()
        while len(out) < length:
            self.f.seek(lba * self.sector + self.user)
            out += self.f.read(2048)
            lba += 1
        return bytes(out[:length])

    def read_file(self, extent, size, offset, length):
        if offset + length > size:
            raise DiscError('the file is shorter than expected')
        first = offset // 2048
        data = self.read(extent + first, offset - first * 2048 + length)
        return data[offset - first * 2048:]

    def find(self, names):
        pvd = self.read(16, 2048)
        if pvd[1:6] != b'CD001':
            raise DiscError('no ISO 9660 file system')
        extent, size = struct.unpack_from('<I', pvd, 156 + 2)[0], struct.unpack_from('<I', pvd, 156 + 10)[0]
        for i, name in enumerate(names):
            found = None
            data = self.read(extent, size)
            pos = 0
            while pos < len(data):
                n = data[pos]
                if n == 0:                          # records do not cross sectors: on to the next one
                    pos = (pos // 2048 + 1) * 2048
                    continue
                rec = data[pos:pos + n]
                ident = rec[33:33 + rec[32]].decode('ascii', 'replace').split(';')[0]
                if ident.upper() == name:
                    found = struct.unpack_from('<I', rec, 2)[0], struct.unpack_from('<I', rec, 10)[0], rec[25] & 2
                    break
                pos += n
            if not found or bool(found[2]) != (i < len(names) - 1):
                raise DiscError('%s not on the disc' % '/'.join(names[:i + 1]))
            extent, size = found[0], found[1]
        return extent, size


def data_track(path):
    """A .cue's first track file, else the path itself."""
    if path.lower().endswith('.cue'):
        text = open(path, encoding='utf-8', errors='replace').read()
        m = re.search(r'^\s*FILE\s+"([^"]+)"', text, re.M) or re.search(r'^\s*FILE\s+(\S+)', text, re.M)
        if not m:
            raise DiscError('%s names no file' % path)
        return os.path.join(os.path.dirname(path), m.group(1))
    return path


def toml_value(text, section, key):
    """One string value of a section of game.toml (enough for this file's plain keys)."""
    m = re.search(r'(?ms)^\[%s\]\s*$(.*?)(?=^\[|\Z)' % re.escape(section), text)
    if m:
        v = re.search(r'(?m)^%s\s*=\s*"((?:[^"\\]|\\.)*)"' % re.escape(key), m.group(1))
        if v:
            return v.group(1).replace('\\\\', '\\')
    return ''


def candidates(root, disc):
    out = [disc] if disc else []
    toml = os.path.join(root, 'game.toml')
    text = open(toml, encoding='utf-8', errors='replace').read() if os.path.isfile(toml) else ''
    if toml_value(text, 'game', 'disc'):
        out.append(toml_value(text, 'game', 'disc'))
    prepared = os.path.join(root, toml_value(text, 'prepare_disc', 'out_dir') or 'disc')
    out += sorted(glob.glob(os.path.join(prepared, '*.cue')))
    cfg = os.path.join(root, 'disc.cfg')
    if os.path.isfile(cfg):
        out += [l.strip() for l in open(cfg, encoding='utf-8', errors='replace') if l.strip()]
    return [p if os.path.isabs(p) else os.path.join(root, p) for p in out]


def skull_tim(path):
    image = Image(data_track(path))
    extent, size = image.find(WAD_PATH)
    tim = image.read_file(extent, size, TIM_OFFSET, TIM_SIZE)
    if hashlib.sha1(tim[20:52] + tim[64:192]).hexdigest() != TIM_SHA1:
        raise DiscError('the picture is not there (another version of the game?)')
    return tim


# ---- the picture --------------------------------------------------------------------------------------

def pixels(tim):
    """16x16 RGBA from the TIM: 16 colours of 15 bits (blue high), 4 bits a pixel, low nibble first."""
    clut = struct.unpack_from('<16H', tim, 20)
    rgba = []
    for c in clut:
        r, g, b = c & 31, (c >> 5) & 31, (c >> 10) & 31
        rgba.append(((r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2), 255))
    out = []
    for byte in tim[64:192]:
        out += [rgba[byte & 15], rgba[byte >> 4]]
    return out


def scaled(px, n):
    return [px[(y * 16 // n) * 16 + x * 16 // n] for y in range(n) for x in range(n)]


def png(n, px):
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xFFFFFFFF)
    rows = b''.join(b'\x00' + b''.join(struct.pack('4B', *p) for p in px[y * n:(y + 1) * n]) for y in range(n))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', n, n, 8, 6, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))


def dib(n, px):
    """An icon image as a 32-bit bitmap: bottom row first, BGRA, then the (all clear) AND mask."""
    head = struct.pack('<IiiHHIIiiII', 40, n, 2 * n, 1, 32, 0, 0, 0, 0, 0, 0)
    rows = b''.join(b''.join(struct.pack('4B', p[2], p[1], p[0], p[3]) for p in px[y * n:(y + 1) * n])
                    for y in range(n - 1, -1, -1))
    return head + rows + b'\x00' * (((n + 31) // 32) * 4 * n)


def ico(px):
    images = [png(n, scaled(px, n)) if n == 256 else dib(n, scaled(px, n)) for n in SIZES]
    out = struct.pack('<HHH', 0, 1, len(images))
    offset = 6 + 16 * len(images)
    for n, data in zip(SIZES, images):
        out += struct.pack('<BBBBHHII', n % 256, n % 256, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    return out + b''.join(images)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--project-root', default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    ap.add_argument('--out', required=True)
    ap.add_argument('--disc', default='')
    args = ap.parse_args()
    reasons = []
    for path in candidates(os.path.abspath(args.project_root), args.disc):
        try:
            tim = skull_tim(path)
        except (OSError, DiscError) as e:
            reasons.append('%s: %s' % (os.path.basename(path), e))
            continue
        px = pixels(tim)
        os.makedirs(args.out, exist_ok=True)
        with open(os.path.join(args.out, 'psxrecomp.ico'), 'wb') as f:
            f.write(ico(px))
        with open(os.path.join(args.out, 'psxrecomp.png'), 'wb') as f:
            f.write(png(256, scaled(px, 256)))
        print('the skull from %s' % os.path.basename(path))
        return 0
    print('no icon from the disc (%s); the framework icon stays' % ('; '.join(reasons) or 'no disc found'))
    return 1


if __name__ == '__main__':
    sys.exit(main())
