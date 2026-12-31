# tp_crashtex.py - Crash 1's own textures for a converted level (tp_crashlevel.py, version 4).
#
# Every Crash triangle names a texture region of one of the level's 64 KB pages (crash1_world.py
# texture_of: page, colinfo, rgninfo) and its corners' UVs in it (uv_quad). The regions a level uses
# are re-packed as 4-bit images, each with its own 16-colour palette (a 4-bit region's own palette;
# an 8-bit region's colours cut down to 16, transparent kept as entry 0), into the part of the
# donor's VRAM its own scenery textures held: the scenery is all ours, so nothing else reads there.
#   TEX_PAGES   4-bit texture pages (x in 64-halfword steps, y 0 or 256) and the rows of each used;
#               only their left half, u 0-127 (version 4.1, below)
#   PAL_AREAS   where the palettes go: blocks of 16 x 16 halfwords, one palette and its fog rows each
#               (version 4.3, below)
# Version 4.1: the renderer's near-camera pass splits a triangle at its edges' middles and takes a
# middle's UV as (uvA + uvB) >> 1 on the packed u | v << 8, masked with 0xFF7F (0x80064178,
# 0x80065C5C): right only while u stays under 128, as the game's own textures keep it. Version 4 packed
# across whole pages, and triangles near the camera drew from the region 128 texels to their left -
# the swirls. So every region now lies at u 0-127.
# A triangle keeps its region and corner UVs through the decimation (tp_decimate keeps whole
# triangles and moves corners), so each texture stretches with its triangle. Untextured Crash
# triangles (vertex colours only) get a white region, so their colours show as they are. Triangles
# Crash draws from both sides (colinfo's no-cull bit) get a second, reversed copy (version 4.1): the
# game draws only a polygon's front.
# Version 4.3: the renderer fogs a far polygon by its palette - it draws with the palette 1 to 15 rows
# below the one its record names (seen in the game's own frames: GP0 captures of Level 2 and
# of Cortex Power 1), and the game's own levels keep each palette's 16 fogged copies in those rows.
# Version 4 packed other palettes there, so far triangles drew in other textures' colours. Each
# palette now gets its block: row k is it faded toward the level's fog colour by FOG_STEP * k (the
# game's own fade, measured from Level 2's palettes: 0.57 at row 15). Equal palettes share a block.
# Records: t6, 24 bytes a triangle - the far and the near UV triple, the same (the regions are small).
import struct
CW_SIZES = None
TEX_PAGES = [(640, 256, 0, 256), (704, 256, 0, 256), (768, 256, 0, 256), (896, 256, 0, 256),   # page x, y,
             (832, 256, 0, 192), (576, 256, 0, 124),                                         # first and last
             (576, 0, 70, 197), (640, 0, 70, 197), (704, 0, 70, 197), (768, 0, 70, 197), (832, 0, 70, 197)]   # row + 1
PAGE_U = 128                                 # u stays under 128 (version 4.1)
PAL_AREAS = [(672, 256, 2, 16), (736, 256, 2, 16), (800, 256, 2, 16), (608, 256, 2, 4),    # x, y, columns,
             (608, 70, 2, 7), (672, 70, 2, 7), (736, 70, 2, 7), (800, 70, 2, 9)]          # blocks in each
FOG_ROWS, FOG_STEP = 16, 0.038               # palette rows the renderer reaches, and the fade a row (version 4.3)


def fogged(pal, fog, k):
    """palette pal faded toward fog (5-bit r, g, b) by FOG_STEP * k; transparent stays transparent"""
    t = min(1.0, FOG_STEP * k)
    out = []
    for c in pal:
        if c == 0: out.append(0); continue
        ch = [(c >> s) & 31 for s in (0, 5, 10)]
        v = sum(round(ch[j] + (fog[j] - ch[j]) * t) << (5 * j) for j in range(3)) | (c & 0x8000)
        out.append(v or 0x8000)
    return out


def raw_region(page, clut_x, rgn, uv_quad):
    """the region's texels as 15-bit colours (rows), and its corner UVs - like crash1_common.texture_region"""
    cm = rgn['color_mode']
    ppi = 2 << (2 - cm)
    q = uv_quad(rgn['uv_idx'])
    w = max(c[0] for c in q if c) + 1; h = max(c[1] for c in q if c) + 1
    x0, y0 = (rgn['segment'] * 32 + rgn['offs_x']) * ppi, rgn['offs_y'] * 4
    width = 1024 >> cm
    hw = lambda i: struct.unpack_from('<H', page, (i * 2) & 0xFFFF)[0]
    clut = clut_x * 16 + rgn['clut_y'] * 256
    rows = []
    for y in range(h):
        row = []
        for x in range(w):
            si = (x0 + x) + (y0 + y) * width
            if cm == 0: bt = page[(si // 2) & 0xFFFF]; c = hw(clut + ((bt >> 4) if si & 1 else (bt & 15)))
            elif cm == 1: c = hw(clut + page[si & 0xFFFF])
            else: c = hw(si)
            row.append(c)
        rows.append(row)
    return w, h, q, rows


def sixteen(rows):
    """-> (4-bit index rows, 16 15-bit colours): transparent (0x0000) is entry 0 when present; the
    rest cut down to the colours left by median cut"""
    flat = [c for r in rows for c in r]
    clear = 0 in flat
    cols = sorted({c for c in flat if c})
    room = 16 - (1 if clear else 0)
    rgb = lambda c: (c & 31, (c >> 5) & 31, (c >> 10) & 31)
    if len(cols) <= room:
        pal = cols
    else:
        count = {}
        for c in flat:
            if c: count[c] = count.get(c, 0) + 1
        boxes = [cols]
        while len(boxes) < room:
            k = max(range(len(boxes)), key=lambda i: (len(boxes[i]) > 1) * max(max(rgb(c)[j] for c in boxes[i]) - min(rgb(c)[j] for c in boxes[i]) for j in range(3)))
            b = boxes[k]
            if len(b) < 2: break
            j = max(range(3), key=lambda j: max(rgb(c)[j] for c in b) - min(rgb(c)[j] for c in b))
            b = sorted(b, key=lambda c: rgb(c)[j])
            half, acc, tot = 0, 0, sum(count[c] for c in b)
            while half < len(b) - 1 and acc + count[b[half]] <= tot / 2: acc += count[b[half]]; half += 1
            half = max(1, half)
            boxes[k:k + 1] = [b[:half], b[half:]]
        pal = []
        for b in boxes:
            n = sum(count[c] for c in b)
            avg = [round(sum(rgb(c)[j] * count[c] for c in b) / n) for j in range(3)]
            v = avg[0] | (avg[1] << 5) | (avg[2] << 10) | (0x8000 if any(c & 0x8000 for c in b) else 0)
            pal.append(v or 0x8000)
    full = ([0] if clear else []) + pal
    full += [0x8000] * (16 - len(full))
    near = {}
    def index(c):
        if c == 0 and clear: return 0
        if c not in near:
            r = rgb(c)
            near[c] = min(range(1 if clear else 0, 16), key=lambda i: sum((r[j] - rgb(full[i])[j]) ** 2 for j in range(3)) + (0 if (full[i] & 0x8000) == (c & 0x8000) else 1))
        return near[c]
    return [[index(c) for c in r] for r in rows], full


class Atlas:
    """regions packed into 4-bit pages (shelves), their palettes in CLUT_AREA"""
    def __init__(self, fog=(0, 0, 0)):
        self.where, self.edits, self.pals = {}, [], {}
        self.fog = [c >> 3 for c in fog]                       # 8-bit r, g, b -> 5-bit
        self.page, self.x, self.y, self.shelf, self.cluts = 0, 0, TEX_PAGES[0][2], 0, 0
    def palette(self, pal):
        """the (x, y) of pal's block, its fog rows written under it (version 4.3)"""
        key = tuple(pal)
        if key not in self.pals:
            n = self.cluts
            for x0, y0, cols, blocks in PAL_AREAS:
                if n < cols * blocks: break
                n -= cols * blocks
            else:
                raise ValueError('too many palettes for PAL_AREAS')
            cx, cy = x0 + 16 * (n % cols), y0 + FOG_ROWS * (n // cols)
            self.cluts += 1
            self.edits.append((cx, cy, [fogged(pal, self.fog, k) for k in range(FOG_ROWS)]))
            self.pals[key] = (cx, cy)
        return self.pals[key]
    def place(self, key, idx_rows, pal):
        if key in self.where: return self.where[key]
        h, w = len(idx_rows), len(idx_rows[0])
        if self.x + w > PAGE_U: self.x, self.y, self.shelf = 0, self.y + self.shelf, 0
        if self.y + h > TEX_PAGES[self.page][3]:
            self.page, self.x, self.shelf = self.page + 1, 0, 0
            if self.page >= len(TEX_PAGES): raise ValueError('the textures do not fit the pages given (TEX_PAGES)')
            self.y = TEX_PAGES[self.page][2]
        px, py = TEX_PAGES[self.page][:2]
        u, v = self.x, self.y
        self.x += w + (-w % 4); self.shelf = max(self.shelf, h)      # 4 texels = one halfword
        cx, cy = self.palette(pal)
        rows = []
        for r in idx_rows:
            r = r + [0] * (-len(r) % 4)
            rows.append([r[k] | (r[k + 1] << 4) | (r[k + 2] << 8) | (r[k + 3] << 12) for k in range(0, len(r), 4)])
        self.edits.append((px + u // 4, py + v, rows))
        tpage = (px // 64) | ((py // 256) << 4)                       # 4-bit, no blending
        clut = (cx >> 4) | (cy << 6)
        self.where[key] = (u, v, tpage, clut)
        return self.where[key]
    def used(self):
        return {'pages': self.page + 1, 'palettes': self.cluts}


def record(uvs, tpage, clut):
    """a t6 record: the far UV triple, then the near one (the same)"""
    (u0, v0), (u1, v1), (u2, v2) = uvs
    w0, w1, w2 = u0 | (v0 << 8) | (clut << 16), u1 | (v1 << 8) | (tpage << 16), u2 | (v2 << 8)
    return struct.pack('<6I', w0, w1, w2, w0, w1, w2)


def apply(vram, edits):
    """write the atlas's rectangles into a VRAM image (1024 x 512 halfwords)"""
    for x, y, rows in edits:
        for k, r in enumerate(rows):
            struct.pack_into(f'<{len(r)}H', vram, 2 * ((y + k) * 1024 + x), *r)


_REGIONS = {}                                    # decoded and cut to 16 colours, by key (shared by every build)
WHITE = ('white',)


def triangle(atlas, tpages, tx):
    """a triangle's t6 record: its Crash region placed in the atlas (white for vertex colours only)"""
    from crash1_common import uv_quad
    if tx is None:
        key, uvs = WHITE, [(0, 0), (3, 0), (0, 3)]
        if key not in _REGIONS: _REGIONS[key] = sixteen([[0x7FFF] * 4 for _ in range(4)])
    else:
        page, col, rgn = tx
        key = (page, col['clut_x'], rgn['clut_y'], rgn['color_mode'], rgn['segment'], rgn['offs_x'], rgn['offs_y'], rgn['uv_idx'] % 25)
        q = uv_quad(rgn['uv_idx'])
        uvs = [q[0], q[1], q[2]]
        if key not in _REGIONS:
            w, h, _, rows = raw_region(tpages[page], col['clut_x'], rgn, uv_quad)
            _REGIONS[key] = sixteen(rows)
    u, v, tpage, clut = atlas.place(key, *_REGIONS[key])
    return record([(u + a, v + b) for a, b in uvs], tpage, clut)


def back(rec):
    """the record for the reversed copy of a triangle (corners 1 and 2 swapped)"""
    w = struct.unpack('<6I', rec)
    swap = lambda a, b, c: (a & 0xFFFF0000 | c & 0xFFFF, b, c & 0xFFFF0000 | a & 0xFFFF)
    return struct.pack('<6I', w[0] & 0xFFFF0000 | w[0] & 0xFFFF, w[1] & 0xFFFF0000 | w[2] & 0xFFFF, w[1] & 0xFFFF,
                       w[3] & 0xFFFF0000 | w[3] & 0xFFFF, w[4] & 0xFFFF0000 | w[5] & 0xFFFF, w[4] & 0xFFFF)


def two_sided(tx):
    """does Crash draw this triangle from both sides (colinfo's no-cull bit)"""
    return bool(tx) and bool(tx[1]['no_cull'])


PICTURE, SIGN = 0xF5F8, (432, 144)                                    # a level's loading picture, at the end of its .NSD: 248 bytes, 256 colors, a byte a dot
SCREEN = 512, 240                                                     # one of Treasure Planet's (.R16): 16 bits a dot, no header
BAR = 67, 189, 447, 209                                               # where the game draws the bar that grows (0x8005BBA8)


def loading_picture(nsd):
    """a Crash 1 level's loading picture as Treasure Planet has them: Crash's sign, and under it a wooden frame for the bar"""
    with open(nsd, 'rb') as f: d = f.read()[-PICTURE:]
    if len(d) != PICTURE: raise ValueError(f'{nsd}: no loading picture')
    colors, (w, h), (sw, sh) = struct.unpack_from('<256H', d, 248), SIGN, SCREEN
    out = [[0] * sw for _ in range(sh)]
    for y in range(h): out[y + 24][(sw - w) // 2:(sw + w) // 2] = [colors[c] & 0x7FFF for c in d[760 + y * w:760 + (y + 1) * w]]
    dark, wood, light = (r | g << 5 | b << 10 for r, g, b in ((6, 2, 1), (15, 5, 2), (22, 10, 4)))
    for edge, color in ((7, dark), (6, light), (5, wood), (3, dark), (2, 0)):
        for y in range(BAR[1] - edge, BAR[3] + edge): out[y][BAR[0] - edge:BAR[2] + edge] = [color] * (BAR[2] - BAR[0] + 2 * edge)
    return b''.join(struct.pack(f'<{sw}H', *row) for row in out)
