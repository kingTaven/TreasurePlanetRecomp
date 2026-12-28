# crash1_common.py - shared readers for Crash Bandicoot (SCUS-94900):
# disc images + ISO 9660, NSF pages/entries, page decompression.
# Formats from the c1 decompilation: src/ns.h, src/ns.c.
import os, re, struct, sys

# the setup's own readers of disc images (.chd, .pbp, .ccd, .mds, .m3u ...); last on the path, so that no name of ours is hidden
SETUP_TOOLS = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), 'psxrecomp', 'tools')
if SETUP_TOOLS not in sys.path: sys.path.append(SETUP_TOOLS)

ALPHA = '0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_!'

def eid_name(e):
    """Entry names pack 5 characters (6 bits each) above a set low bit."""
    if not e & 1: return f'[{e:X}]'
    e >>= 1; s = ''
    for _ in range(5): s = ALPHA[e & 63] + s; e >>= 6
    return s

class DiscError(Exception):
    """what is wrong with a disc image, in words for the player"""

def cue_track(cue):
    """the first file a .cue names, beside it"""
    text = open(cue, encoding='utf-8', errors='replace').read()
    m = re.search(r'FILE\s+"([^"]+)"', text) or re.search(r'FILE\s+(\S+)', text)
    if not m: raise DiscError(f'{os.path.basename(cue)} names no disc file.')
    path = os.path.join(os.path.dirname(os.path.abspath(cue)), m.group(1))
    if not os.path.exists(path): raise DiscError(f'{os.path.basename(cue)} names {m.group(1)}, which is not beside it.')
    return path

def data_of(raw):
    """a whole sector's 2048 bytes of data: its mode byte picks the place (Mode 1: 16, Mode 2: 24)"""
    return raw[16:16 + 2048] if raw[15] == 1 else raw[24:24 + 2048]

def sectors_of(path):
    """read(lba) -> the 2048 bytes of a sector's data, for any image the setup takes"""
    if not os.path.isfile(path): raise DiscError(f'There is no file {path}')
    import pathlib, disc_diagnose, psx_chd, psx_pbp
    try: path = str(disc_diagnose.image_for(pathlib.Path(path)))                     # .m3u, .ccd, .mds: the image they name
    except FileNotFoundError as e: raise DiscError(str(e)) from e
    name = os.path.basename(path)
    if path.lower().endswith('.cue'): path = cue_track(path)
    packed = disc_diagnose.archive_kind(pathlib.Path(path))
    if packed: raise DiscError(f'{name} is a {packed} file: unpack it first, then give the .cue (or .chd) in it.')
    if psx_pbp.is_pbp(pathlib.Path(path)):
        try: return psx_pbp.PbpDisc(pathlib.Path(path)).user_data
        except psx_pbp.PbpError as e: raise DiscError(str(e)) from e
    if path.lower().endswith('.chd'):
        lib = psx_chd.find_libchdr(None, pathlib.Path(SETUP_TOOLS).parent)
        if lib is None: raise DiscError(psx_chd.unsupported_message(pathlib.Path(path)))
        try: chd = psx_chd.ChdDisc(pathlib.Path(path), psx_chd.LibChdr(lib))
        except psx_chd.ChdError as e: raise DiscError(str(e)) from e
        size, first = psx_chd.CD_FRAME_SIZE, chd.tracks[0].chd_frame_start
        def packed_sector(lba):
            hunk, at = divmod(first + lba, chd.frames_per_hunk)
            return data_of(chd._hunk(hunk)[at * size:at * size + 2352])
        return packed_sector
    stride = {'raw2352': 2352, 'raw2448': 2448, 'cooked2048': 2048}.get(disc_diagnose.sector_layout(pathlib.Path(path)))
    if stride is None: raise DiscError(f'{name} is not a PlayStation disc image.')
    f = open(path, 'rb')
    def sector(lba):
        f.seek(lba * stride)
        return f.read(2048) if stride == 2048 else data_of(f.read(2352))
    return sector

class Disc:
    def __init__(self, image):
        self.image, self.sector, self.files = image, sectors_of(image), {}
        pvd = self.sector(16)
        if pvd[1:6] != b'CD001': raise DiscError(f'{os.path.basename(image)} is not a PlayStation disc image.')
        self._walk(pvd[156:156 + 34], '/')

    def serial(self):
        """what is printed on the disc, by the program it starts: SCUS-94900"""
        text = self.read('/SYSTEM.CNF').decode('latin1') if '/SYSTEM.CNF' in self.files else ''
        m = re.search(r'([A-Z]{4})[_-](\d{3})\.?(\d{2})', text.upper())
        return f'{m.group(1)}-{m.group(2)}{m.group(3)}' if m else ''

    def read_extent(self, lba, size):
        out = bytearray()
        for i in range((size + 2047) // 2048): out += self.sector(lba + i)
        return bytes(out[:size])

    def read(self, path):
        return self.read_extent(*self.files[path])

    def _walk(self, rec, path):
        lba, size = struct.unpack_from('<I', rec, 2)[0], struct.unpack_from('<I', rec, 10)[0]
        data, o = self.read_extent(lba, size), 0
        while o < len(data):
            ln = data[o]
            if ln == 0: o = (o // 2048 + 1) * 2048; continue
            r = data[o:o + ln]; name = r[33:33 + r[32]]
            if name not in (b'\x00', b'\x01'):
                nm = name.decode('latin1').split(';')[0]
                if r[25] & 2: self._walk(r, path + nm + '/')
                else: self.files[path + nm] = (struct.unpack_from('<I', r, 2)[0], struct.unpack_from('<I', r, 10)[0])
            o += ln

def decompress(slot):
    """NSPageDecompress (c1 ns.c)."""
    _, _, length, skip = struct.unpack_from('<HHII', slot, 0)
    src, dst = 12, bytearray()
    while len(dst) < length:
        prefix = slot[src]; src += 1
        if prefix & 0x80:
            data = (prefix << 8) | slot[src]; src += 1
            span = data & 7
            seek = (data >> 3) & 0xFFF
            span = 0x40 if span == 7 else span + 3
            for _ in range(span): dst.append(dst[-seek])
        else:
            dst += slot[src:src + prefix]; src += prefix
    src += skip
    dst += slot[src:src + (0x10000 - length)]
    return bytes(dst[:0x10000])

def parse_nsf(data):
    """-> entries {name: (type, [item bytes])}, texture pages {name: 64 KB bytes}."""
    entries, tpages = {}, {}
    for p in range(len(data) // 0x10000):
        page = data[p * 0x10000:(p + 1) * 0x10000]
        magic = struct.unpack_from('<H', page, 0)[0]
        if magic == 0x1235:
            try: page = decompress(page)
            except (IndexError, ValueError): continue
            magic = struct.unpack_from('<H', page, 0)[0]
        if magic != 0x1234: continue
        if struct.unpack_from('<H', page, 2)[0] == 1:        # texture page
            tpages[eid_name(struct.unpack_from('<I', page, 4)[0])] = page
            continue
        count = struct.unpack_from('<I', page, 8)[0]
        if count > 256: continue
        offs = struct.unpack_from(f'<{count + 1}I', page, 16)
        for i in range(count):
            e = page[offs[i]:offs[i + 1]]
            if len(e) < 16 or struct.unpack_from('<I', e, 0)[0] != 0x0100FFFF: continue
            eid, etype, nitems = struct.unpack_from('<IiI', e, 4)
            if nitems > 256: continue
            io = struct.unpack_from(f'<{nitems + 1}I', e, 16)
            entries[eid_name(eid)] = (etype, [e[io[k]:io[k + 1]] for k in range(nitems)])
    return entries, tpages

def load_level(disc, nsf_path):
    """The uncompressed page set starts at the NSD's pages_offset (u32 at 0x418);
    a few levels read correctly only from the start of the file, so fall back."""
    data = disc.read(nsf_path)
    nsd = nsf_path[:-4] + '.NSD'
    off = struct.unpack_from('<I', disc.read(nsd), 0x418)[0] * 2048 if nsd in disc.files else 0
    entries, tpages = parse_nsf(data[off:])
    if not entries and off:
        entries, tpages = parse_nsf(data)
    return entries, tpages


# ---- textures shared by models and scenery (c1 geom.h colinfo/rgninfo, gfx.c uv_map, pc/gfx/tex.c) ----
UV_PATS = ['00 10 01 11', '00 01 10 11', '10 01 00 --', '10 00 01 --', '01 00 10 --', '01 10 00 --',
           '00 10 11 --', '00 11 10 --', '10 11 00 01', '10 00 11 01', '11 00 10 --', '11 10 00 --',
           '10 11 01 --', '10 01 11 --', '11 01 10 00', '11 10 01 00', '01 10 11 --', '01 11 10 --',
           '00 11 01 --', '00 01 11 --', '11 01 00 --', '11 00 01 --', '01 00 11 10', '01 11 00 10']

def uv_quad(i):
    """uv_map entry i (600 = 24 corner orders x 25 sizes, 4..64 x 4..64): the corners' (u, v)"""
    g, s = divmod(i, 25)
    W, H = (4 << (s % 5)) - 1, (4 << (s // 5)) - 1
    q = [None if c == '--' else (int(c[0]) * W, int(c[1]) * H) for c in UV_PATS[g].split()]
    if i == 372: q[2] = (0, 0)             # the game's table differs from the pattern here
    return q

def colinfo(w):
    """a texinfo's first word: colour, textured bit, semi-transparency, no-cull, clut x"""
    return {'rgb': (w & 255, (w >> 8) & 255, (w >> 16) & 255), 'textured': (w >> 31) & 1,
            'semi_trans': (w >> 29) & 3, 'no_cull': (w >> 28) & 1, 'clut_x': (w >> 24) & 15}

def rgninfo(w):
    """a texture region word: uv_map index, colour mode (4/8/15-bit), segment, offsets, clut y"""
    return {'uv_idx': (w >> 22) & 0x3FF, 'color_mode': (w >> 20) & 3, 'segment': (w >> 18) & 3,
            'offs_x': (w >> 13) & 31, 'clut_y': (w >> 6) & 0x7F, 'offs_y': w & 31}

def rgba5551(c):
    r, g, b = c & 31, (c >> 5) & 31, (c >> 10) & 31
    return ((r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2), 0 if c == 0 else 255)

def texture_region(page, clut_x, rgn):
    """a region of a 64 KB texture page as RGBA rows (TextureNew / TextureCopy): -> w, h, corners, rows"""
    cm = rgn['color_mode']
    ppi = 2 << (2 - cm)                     # pixels per 16-bit unit: 8, 4 or 2
    q = uv_quad(rgn['uv_idx'])
    w = max(c[0] for c in q if c) + 1; h = max(c[1] for c in q if c) + 1
    x0, y0 = (rgn['segment'] * 32 + rgn['offs_x']) * ppi, rgn['offs_y'] * 4
    width = 1024 >> cm                      # page width in pixels of this colour mode
    hw = lambda i: struct.unpack_from('<H', page, (i * 2) & 0xFFFF)[0]
    clut = clut_x * 16 + rgn['clut_y'] * 256          # in 16-bit units
    rows = []
    for y in range(h):
        row = []
        for x in range(w):
            si = (x0 + x) + (y0 + y) * width
            if cm == 0:
                bt = page[(si // 2) & 0xFFFF]; c = hw(clut + ((bt >> 4) if si & 1 else (bt & 15)))
            elif cm == 1: c = hw(clut + page[si & 0xFFFF])
            else: c = hw(si)
            row.append(rgba5551(c))
        rows.append(row)
    return w, h, q, rows
