# tp_crashscene.py - a whole Crash 1 level at full detail, as a scenery file of its own next to the
# custom level's WAD and INF (\D1\<FILE>.GEO), drawn and made solid by src/mods/tp_scene.c.
# tp_customlevel.py uses it for [source] kind = "crash1" with full = true.
#
# Why a file of its own: the game's world record, its renderer and its collision each hold a small part
# of a Crash level - 8,190 polygons, 256 of them near the camera a frame, 12,288 solid faces, about 6
# faces a grid cell before a query gets slow (Cortex Power: 31,935 triangles, 200 solid faces a cell).
# So nothing of the scenery goes into the world record: the triangles, their textures and the solid
# faces are in this file, which the recomp's own C code reads. The world record keeps the game's tables
# at a fixed small size (SLOTS faces); tp_scene.c puts the faces near each question there.
#
#   * nothing is left out, merged or moved: every Crash triangle with its own corner colors, texture
#     region at its own depth (4 or 8 bits), blending and texture animation; places are exact (floats)
#   * textures: into the VRAM only the donor's scenery drew from (free_vram; the crates and pickups keep
#     theirs), and SPARE, a texture page most levels leave empty. A picture of 16 colors or fewer is stored
#     in 4 bits with its own palette, the others in 8 bits; 8-bit pictures share 256-color palettes where
#     their colors fit together. Colors are kept bit for bit, the blending bit too. tp_scene.c draws them,
#     so the rules of the game's renderer (u under 128, fogged palette rows under each palette) do not apply.
#   * solid: every triangle that is not see-through, and the see-through ones Crash walks on (the gratings:
#     ground_pictures), from its outer side, which the order of its corners tells; walls from both sides where
#     Jim can get behind them (outer_sides). Then three things that are not drawn: walls where Crash's own
#     collision has one, or nothing to fall to, and the file draws nothing (rails), floors over the gaps between
#     pipes and the like that would hold Jim fast (bridges), and walls down from a pipe that hangs too low (skirts)
#
# The file (little-endian; tp_scene.c checks the size against the counts):
#   header    char[4] "TPSC", u32 version, then u32 counts: vertices, triangles, textures, frames,
#             clusters, sky clusters (the last ones), rooms, solid vertices, solid faces, solid normals
#   vertices  f32 x, y, z; u8 r, g, b, 0                               world units; the sky's: from the camera
#   triangles u16 a, b, c (vertices of its cluster), u16 texture
#   textures  u8 command (0x30 color only, 0x34 textured, + 2 blended, + 0x80 nothing behind it shows), u8 mask,
#             u8 period, u8 phase, u32 first frame: the frame shown is (phase + (ticks >> period)) & mask
#   frames    u16 uv a, uv b, uv c, palette (clut), page (tpage), 0    as the GPU's packets hold them
#   clusters  f32 x, y, z, radius; u32 first vertex, vertices, first triangle, triangles. A sky cluster with a
#             radius under 0 stands in the level, not around the camera: the black of the rooms next to a sky
#   rooms     f32 x0, y0, z0, x1, y1, z1; u8 r, g, b, sky (1 = shown): while the camera is inside, what
#             is behind everything; outside every room it is black and there is no sky
#   solid     vertices s16 x, y, z, 0; faces u16 v0, v1, v2, normal, 3 neighbors (across the edges 0-1,
#             1-2, 2-0; 0xFFFF none), surface (0xFFFF); normals s16 x, y, z (4096 = 1), 0
import collections, itertools, math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), 'crash'))
import crash1_world as CW, crash1_zones as CZ
from crash1_common import colinfo, eid_name, rgninfo, uv_quad
from tp_crashlevel import START_ABOVE_FLOOR, cross, norm, solid_from_drawn, sub
from tp_crashthings import Things
from tp_crashtex import raw_region

MAGIC = b'TPSC'                                                     # version 1; 2: with its pictures (Pictures.block) and things (tp_crashthings.py) after the tables
SPARE = (960, 256, 64, 256)                                        # x, y, width, height in VRAM halfwords and rows
EMPTY = ((960, 160, 64, 96), (928, 256, 32, 224))                  # nothing is ever there in a level (looked at in Level 2, playing and paused)
STRIPS = ((128, 240, 384, 16), (0, 497, 512, 15))                  # nor under the game's two pictures: room for palettes, but for what Crash's spin keeps there (tools/crash/crash_to_tp.py, SPIN_TEX_Y)
CELL = (16, 32)                                                    # pictures loaded when they come into view: a place's halfwords and rows
FOG_ROWS = 16                                                      # a 4-bit scenery palette and its fogged copies under it
CLUSTER = 512                                                      # world units: triangles drawn or left out together
OPAQUE = 3                                                         # colinfo's semi_trans: 0 average, 1 add, 2 subtract
SLOTS = 2048                                                       # solid faces in the game's own tables at a time
SLOT_LIST = 1024                                                   # and in one question's list
HIDES = 0x80                                                       # in a texture's command: tp_scene.c leaves out what is behind it
FLOOR_NEAR = 30                                                    # world units a floor may lie off its collision box
PIECE, RAIL_HIGH = 32, 560                                         # undrawn walls and floors are worked out in pieces this long; over Jim's highest jump
BRIDGE = 112                                                       # the widest gap an undrawn floor goes over
PAST_TABLE = (8, 3, 0)                                             # a picture number over 599 (one triangle, by y 13,500): Crash reads on past its table, and it comes out this dark
FILL_COLOR = 0x30C                                                 # a zone header's r, g, b behind everything
THIN = 80                                                          # Jim's body is 64 wide: what is thinner has no room for it inside
UNDER = 100                                                        # and under a top this near, Jim is inside a thing too: a plate, a pipe's end
SLIT = 60                                                          # nor between two walls this near
LEAN = 0.2                                                         # what leans out by more than this (its normal's z below the level) hangs over
GROUND, FLAT = 0x707 / 4096, 0.8                                   # the game walks on what is flatter than this; where Jim stands and does not slide


def spare_page(pages):
    """SPARE if none of the donor's page files ((x, y, width, height) each) reaches it, else None"""
    x, y, w, h = SPARE
    return None if any(px < x + w and px + pw > x and py < y + h and py + ph > y for px, py, pw, ph in pages) else SPARE


def free_vram(m, extra):
    """the VRAM a level without the donor's scenery has free, as its largest rectangles: what the scenery's
    textures (t6, t7) cover and its 4-bit palettes, and extra (spare_page's). The scenery's 8-bit palettes are
    left alone: other things keep palettes in their unused ends"""
    free = [bytearray(1024) for _ in range(512)]
    def mark(x, y, w, h):
        for row in free[y:y + h]: row[x:x + w] = b'\1' * w
    def texture(clut, page, us, vs):
        bits = 4 << (page >> 7 & 3)
        x, y = (page & 15) * 64, (page >> 4 & 1) * 256
        x0, x1 = x + min(us) * bits // 16, x + max(us) * bits // 16
        mark(x0, y + min(vs), x1 + 1 - x0, max(vs) + 1 - min(vs))
        if bits == 4: mark((clut & 63) * 16, clut >> 6 & 511, 16, FOG_ROWS)
    uv = lambda word: (word & 255, word >> 8 & 255)
    for e in m['t7']:                                              # the far and the near tile of a quad
        w = struct.unpack('<4I', e)
        for k, size in ((0, 31), (2, 63)):
            u, v = uv(w[k]); texture(w[k] >> 16, w[k + 1] >> 16, (u, u + size), (v, v + size))
    for e in m['t6']:                                              # and of a triangle
        w = struct.unpack('<6I', e)
        for k in (0, 3): texture(w[k] >> 16, w[k + 1] >> 16, *zip(*map(uv, w[k:k + 3])))
    if extra: mark(*extra)
    out, high = set(), [0] * 1025                                  # free rows ending at this one, a column
    for y, row in enumerate(free):
        for x in range(1024): high[x] = high[x] + 1 if row[x] else 0
        open_ = []                                                 # (first column, rows), growing
        for x in range(1025):
            first = x
            while open_ and open_[-1][1] > high[x]:
                first, h = open_.pop()
                if y == 511 or not all(free[y + 1][first:x]): out.add((first, y + 1 - h, x - first, h))
            if high[x] and (not open_ or open_[-1][1] < high[x]): open_.append((first, high[x]))
    return sorted(out)


class Packer:
    """rectangles into the free areas, the free space kept as its largest rectangles. The pictures are 4 to
    64 rows high, most of them 32: palettes (one row each) go first, into the rows left over past a multiple
    of 32, then the pictures, highest first, each where the fewest rows are left under it"""
    def __init__(self, areas):
        self.free = list(areas)
        self.used = 0

    def palette(self, n):
        best = min(((fh % 32 == 0, fw - n, fy), fx, fy + fh - 1) for fx, fy, fw, fh in self.free if fw >= n and fx % 16 == 0)
        return self.take(best[1], best[2], n, 1)

    def picture(self, w, h, page=0):
        """page: a 4-bit picture must not cross a multiple of it (64, a page's width)"""
        best = None
        for fx, fy, fw, fh in self.free:
            x = fx if not page or fx // page == (fx + w - 1) // page else (fx // page + 1) * page
            if x + w <= fx + fw and h <= fh and (best is None or (fh - h, fw - w) < best[0]): best = ((fh - h, fw - w), x, fy)
        if best is None: raise ValueError(f'a {w} x {h} picture does not fit the free VRAM')
        return self.take(best[1], best[2], w, h)

    def take(self, x, y, w, h):
        out = []
        for fx, fy, fw, fh in self.free:                           # what is left of every free rectangle it touches
            if x >= fx + fw or x + w <= fx or y >= fy + fh or y + h <= fy: out.append((fx, fy, fw, fh)); continue
            if x > fx: out.append((fx, fy, x - fx, fh))
            if x + w < fx + fw: out.append((x + w, fy, fx + fw - x - w, fh))
            if y > fy: out.append((fx, fy, fw, y - fy))
            if y + h < fy + fh: out.append((fx, y + h, fw, fy + fh - y - h))
        inside = lambda a, b: a[0] >= b[0] and a[1] >= b[1] and a[0] + a[2] <= b[0] + b[2] and a[1] + a[3] <= b[1] + b[3]
        out = list(dict.fromkeys(out))
        self.free = [a for a in out if not any(a != b and inside(a, b) for b in out)]
        self.used += w * h
        return x, y


class Textures:
    """every texture region the level names -> its place in VRAM; the pictures and palettes as VRAM edits"""
    def __init__(self, S, tpages, areas, more=()):
        """more: [(region key, rgninfo)] beside the scenery's"""
        self.areas = areas
        self.regions = {}                                          # region key -> (width, height, rows of 15-bit colors)
        self.where = {}                                            # rows -> (x, y, bits, clut)
        for used in itertools.chain((self.frames(s, p) for s in S.values() for p in s['polygons']), [more]):
            for key, rgn in used:
                if key and key not in self.regions and key[0] in tpages:
                    w, h, _, rows = raw_region(tpages[key[0]], key[1], rgn, uv_quad)
                    self.regions[key] = (w, h, tuple(map(tuple, rows)))
        self.edits = []
        self.pack()

    @staticmethod
    def frames(s, p):
        """[(region key, rgninfo)] a polygon shows, one a frame of its animation; [] for colors only"""
        col = colinfo(s['words'][p['tinf']])
        if not col['textured'] or p['tpag'] >= len(s['pages']): return []
        out = []
        for f in range((p['anim_mask'] << 1 | 1) + 1 if p['anim_mask'] else 1):
            if p['tinf'] + 1 + f >= len(s['words']): return []
            r = rgninfo(s['words'][p['tinf'] + 1 + f])
            if r['uv_idx'] >= 600: return []
            out.append(((s['pages'][p['tpag']], col['clut_x'], r['clut_y'], r['color_mode'], r['segment'], r['offs_x'],
                         r['offs_y'], r['uv_idx'] % 25), r))
        return out

    def indexed(self, room):
        """room(n) -> x, y in VRAM for a palette of n colors. -> {picture: (bits, palette, rows of halfwords)}; the palettes as VRAM edits"""
        pictures = {r: (w, h) for w, h, r in self.regions.values()}
        colors = {r: frozenset(c for row in r for c in row) for r in pictures}
        self.holes = {r for r in pictures if 0 in colors[r]}       # color 0 is not drawn: what is behind shows there
        small = [r for r in pictures if len(colors[r]) <= 16]
        large = sorted((r for r in pictures if len(colors[r]) > 16), key=lambda r: -len(colors[r]))
        shared, member = [], {}                                    # 256-color palettes; a picture's
        for r in large:                                            # where the fewest new colors are needed
            fits = [(len(p | colors[r]) - len(p), i) for i, p in enumerate(shared) if len(p | colors[r]) <= 256]
            if fits: i = min(fits)[1]; shared[i] |= colors[r]
            else: i = len(shared); shared.append(set(colors[r]))
            member[r] = i
        own = {}                                                   # 16-color palettes: equal sets share one
        for r in small: own.setdefault(colors[r], None)
        clut = lambda x, y: x >> 4 | y << 6
        order = lambda cs, n: sorted(cs) + [0] * (n - len(cs))
        tables = []
        for cs in shared:
            pal = order(cs, 256); x, y = room(256)
            self.edits.append((x, y, [pal])); tables.append((clut(x, y), {c: i for i, c in reversed(list(enumerate(pal)))}))
        for cs in own:
            pal = order(cs, 16); x, y = room(16)
            self.edits.append((x, y, [pal])); own[cs] = (clut(x, y), {c: i for i, c in reversed(list(enumerate(pal)))})
        out = {}
        for r in sorted(pictures, key=lambda r: (-pictures[r][1], -pictures[r][0], r)):
            w = pictures[r][0]
            if r in member:
                at, index = tables[member[r]]
                out[r] = 8, at, [[index[row[k]] | index[row[k + 1]] << 8 for k in range(0, w, 2)] for row in r]
            else:
                at, index = own[colors[r]]
                out[r] = 4, at, [[index[row[k]] | index[row[k + 1]] << 4 | index[row[k + 2]] << 8 | index[row[k + 3]] << 12
                                  for k in range(0, w, 4)] for row in r]
        self.report = f'{len(pictures)} pictures ({len(small)} in 4 bits, {len(large)} in 8) with {len(own)} + {len(shared)} palettes'
        return out

    def pack(self):
        packer = Packer(self.areas)
        for r, (bits, at, rows) in self.indexed(packer.palette).items():
            x, y = packer.picture(len(rows[0]), len(rows), 64 if bits == 4 else 0)
            self.where[r] = (x, y, bits, at)
            self.edits.append((x, y, rows))
        self.report += (f', {packer.used} of {len({(i, j) for x, y, w, h in self.areas for j in range(y, y + h) for i in range(x, x + w)})} '
                        f'free halfwords of VRAM')

    def frame(self, key, rgn, blend):
        """one frame's packet words: the corners' u | v << 8, the palette, the page"""
        x, y, bits, at = self.where[self.regions[key][2]]
        base, row = x // 64 * 64, y // 256 * 256
        u0, v0 = (x - base) * (16 // bits), y - row
        q = uv_quad(rgn['uv_idx'])[:3]
        page = base // 64 | row // 256 << 4 | (blend if blend != OPAQUE else 0) << 5 | (1 if bits == 8 else 0) << 7
        return struct.pack('<6H', *(u0 + u | v0 + v << 8 for u, v in q), at, page, 0)


class Pictures(Textures):
    """the same for a level with more pictures than VRAM has room for: they stay in the file, and tp_scene.c loads each when
    it comes into view, into one or more of the places of CELL size. Only the palettes keep a place"""
    def pack(self):
        cw, ch = CELL
        free = [bytearray(1024) for _ in range(512)]
        def mark(places, what):
            for x, y, w, h in places:
                for row in free[y:y + h]: row[x:x + w] = what * w
        mark(self.areas, b'\1')
        self.cells = [(x, y) for y in range(0, 512, ch) for x in range(0, 1024, cw) if all(all(row[x:x + cw]) for row in free[y:y + ch])]
        mark(((x, y, cw, ch) for x, y in self.cells), b'\0'); mark(STRIPS, b'\1')
        room = {256: [], 16: []}                                   # palettes: in the strips first, then in what is too low for a picture's place
        for y in sorted(range(512), key=lambda y: not any(a <= y < a + h for _, a, _, h in STRIPS)):
            x = 0
            while x < 1024:
                n = next((n for n in room if x + n <= 1024 and all(free[y][x:x + n])), 0)
                if n: room[n].append((x, y))
                x += n or 16
        def palette(n):
            if not room[n] and n == 16 and room[256]: x, y = room[256].pop(0); room[16] = [(x + k, y) for k in range(0, 256, 16)]
            if not room[n]: raise ValueError('no room for the palettes')
            return room[n].pop(0)
        self.sheets, shelves = [], []                              # a sheet: (cells wide, cells high, rows); small pictures share one
        for r, (bits, at, rows) in self.indexed(palette).items():
            w, h = len(rows[0]), len(rows)
            wide, high = -(-w // cw), -(-h // ch)
            if wide > 2 or high > 2: raise ValueError(f'a picture of {w} x {h} halfwords: more than 2 x 2 places')
            spot = next((s for s in shelves if s[1] + w <= cw and s[2] + h <= ch and h <= s[3]), None) if wide == high == 1 else None
            if not spot and wide == high == 1 and (w <= cw // 2 or h <= ch // 2):
                low = next((s for s in shelves if s[4] and s[2] + s[3] + h <= ch), None)          # a new row in a sheet that has room under its last one
                if low: spot = [low[0], 0, low[2] + low[3], h, True]; low[4] = False; shelves.append(spot)
            if spot: n, x, y = spot[:3]; spot[1] += w
            else:
                n, x, y = len(self.sheets), 0, 0
                self.sheets.append((wide, high, [[0] * (wide * cw) for _ in range(high * ch)]))
                if wide == high == 1: shelves.append([n, w, 0, h, True])
            for k, row in enumerate(rows): self.sheets[n][2][y + k][x:x + w] = row
            self.where[r] = (n, x, y, bits, at)
        self.report += f' on {len(self.sheets)} sheets, {sum(w * h for w, h, _ in self.sheets)} places of {cw} x {ch} in all, {len(self.cells)} of them at a time'

    def frame(self, key, rgn, blend):
        """its numbers as Textures has them, but from the corner of its sheet, which the last one names"""
        n, x, y, bits, at = self.where[self.regions[key][2]]
        q = uv_quad(rgn['uv_idx'])[:3]
        page = (blend if blend != OPAQUE else 0) << 5 | (1 if bits == 8 else 0) << 7
        return struct.pack('<6H', *(x * (16 // bits) + u | y + v << 8 for u, v in q), at, page, n + 1)

    def block(self):
        """"TPPC", u32 bytes, cells, sheets, palettes, colors, halfwords; the cells (u16 x, y), the sheets (u16 cells wide, high, u32 first halfword), the palettes (u16 x, y, colors, 0),
        their colors, the pictures"""
        colors, table, sheets, words = [], [], [], []
        for x, y, (row,) in self.edits: table.append(struct.pack('<4H', x, y, len(row), 0)); colors += row
        for w, h, rows in self.sheets: sheets.append(struct.pack('<2HI', w, h, len(words))); words += itertools.chain(*rows)
        body = (b''.join(struct.pack('<2H', *c) for c in self.cells) + b''.join(sheets) + b''.join(table) + struct.pack(f'<{len(colors)}H', *colors)
                + struct.pack(f'<{len(words)}H', *words))
        return struct.pack('<4s6I', b'TPPC', 28 + len(body), len(self.cells), len(self.sheets), len(table), len(colors), len(words)) + body


def drawn(S, tpages, place, sky_scale, areas, black, things=None):
    """black: rooms' boxes that are black from outside; things: a tp_crashthings.Things. -> the drawing tables: (vertices, triangles, textures, frames, clusters, sky clusters,
    Textures, [(positions, None or the see-through picture)], the texture for a thing's picture)"""
    tx = Pictures(S, tpages, areas, things.regions) if things else Textures(S, tpages, areas)
    frames, frame_at, textures, texture_at = [], {}, [], {}
    def texture(s, p): return number(colinfo(s['words'][p['tinf']]), tx.frames(s, p), p)
    def number(col, fr, p):
        if not fr or any(k not in tx.regions for k, _ in fr): cmd, run, mask, period, phase = 0x30 | HIDES, (), 0, 0, 0
        else:
            blend = col['semi_trans']
            cmd = 0x34 | (2 if blend != OPAQUE else HIDES if all(tx.regions[k][2] not in tx.holes for k, _ in fr) else 0)
            run = tuple(tx.frame(k, r, blend) for k, r in fr)
            mask, period, phase = (len(run) - 1, p['anim_period'], p['anim_phase'] & (len(run) - 1)) if len(run) > 1 else (0, 0, 0)
        if run not in frame_at: frame_at[run] = len(frames); frames.extend(run)
        rec = struct.pack('<4BI', cmd, mask, period, phase, frame_at[run])
        if rec not in texture_at: texture_at[rec] = len(textures); textures.append(rec)
        return texture_at[rec]
    vertices, triangles, clusters, solid = [], [], [], []
    def cluster(tris, stands=1):
        local, first_v, first_t = {}, len(vertices), len(triangles)
        for corners, colors, t in tris:
            ids = []
            for p, c in zip(corners, colors):
                k = (p, c)
                if k not in local: local[k] = len(local); vertices.append(struct.pack('<3f4B', *p, *c, 0))
                ids.append(local[k])
            triangles.append(struct.pack('<4H', *ids, t))
        pts = [p for p, _ in local]
        lo = [min(p[k] for p in pts) for k in range(3)]; hi = [max(p[k] for p in pts) for k in range(3)]
        c = [(lo[k] + hi[k]) / 2 for k in range(3)]
        clusters.append(struct.pack('<4f4I', *c, stands * max(norm(sub(p, c)) for p in pts), first_v, len(local), first_t, len(tris)))
    cells = collections.defaultdict(list)
    for name in sorted((n for n in S if not S[n]['backdrop']), key=lambda n: -S[n]['trans'][2]):    # along the level
        s = S[name]
        P = [place(*p) for p in CW.world_positions(s)]
        for p in s['polygons']:
            if max(p['corners']) >= len(P): continue
            corners = [P[c] for c in p['corners']]
            t = texture(s, p)
            known = tx.frames(s, p) or not colinfo(s['words'][p['tinf']])['textured']
            mid = [sum(c[k] for c in corners) / 3 for k in range(3)]
            cells[(int(mid[1] // CLUSTER), int(mid[0] // CLUSTER), int(mid[2] // CLUSTER))].append(
                (corners, [s['vertices'][c]['rgb'] if known else PAST_TABLE for c in p['corners']], t))
            solid.append((corners, tx.frames(s, p)[0][0][:-1] if textures[t][0] & 2 else None))
    for key in sorted(cells): cluster(cells[key])
    nsky = 0
    for lo, hi in black:                                           # over the sky: its first is drawn last
        p = [tuple((hi if i >> k & 1 else lo)[k] for k in range(3)) for i in range(8)]
        textures.append(struct.pack('<4BI', 0x30, 0, 0, 0, 0))
        cluster([([p[i] for i in t], [(0, 0, 0)] * 3, len(textures) - 1) for a, b, c, d in
                 ((0, 1, 3, 2), (4, 5, 7, 6), (0, 1, 5, 4), (2, 3, 7, 6), (0, 2, 6, 4), (1, 3, 7, 5)) for t in ((a, b, c), (a, c, d))], -1)
        nsky += 1
    for s in (S[n] for n in sorted(S) if S[n]['backdrop']):        # around the camera, turned as the level is
        P = [(-x * sky_scale, -z * sky_scale, y * sky_scale) for x, y, z in CW.world_positions(s)]
        cluster([([P[c] for c in p['corners']], [s['vertices'][c]['rgb'] for c in p['corners']], texture(s, p)) for p in s['polygons']])
        nsky += 1
    return vertices, triangles, textures, frames, clusters, nsky, tx, solid, lambda picture, color: number(colinfo(color), [picture] if picture else [], None)


class Crash:
    """Crash's own collision in the converted level's places: boxes of one kind each (crash1_zones.collision_boxes)"""
    def __init__(self, boxes, place):
        self.squares = collections.defaultdict(list)               # 128 x 128 units -> (kind, lowest corner, highest corner)
        for kind, (x, y, z, w, h, d) in boxes:
            lo, hi = zip(*map(sorted, zip(place(x, y, z), place(x + w, y + h, z + d))))
            for sq in squares(lo, hi): self.squares[sq].append((kind, lo, hi))

    def at(self, x, y, z, off=0):
        """the kinds of the boxes around a place, or within `off` above or below it"""
        return {kind for kind, lo, hi in self.squares.get((int(x // 128), int(y // 128)), ())
                if lo[0] <= x <= hi[0] and lo[1] <= y <= hi[1] and lo[2] - off <= z <= hi[2] + off}

    def level(self, x, y, z):
        """has Crash a floor or slime at this height within about 400 units?"""
        a, b = int(x // 128), int(y // 128)
        return any(kind in (CZ.FLOOR, CZ.SLIME) and lo[2] - 45 <= z <= hi[2] + 45
                   for i in range(a - 3, a + 4) for j in range(b - 3, b + 4) for kind, lo, hi in self.squares.get((i, j), ()))

    def below(self, x, y, z, way):
        """off the edge of a floor, what Crash would fall to: the kind of a lower floor's box, or a pit's (not one over the floor
        itself), or None"""
        for d in range(60, 260, 40):
            u, v = x + d * way[0], y + d * way[1]
            under = [(hi[2], kind) for kind, lo, hi in self.squares.get((int(u // 128), int(v // 128)), ())
                     if lo[0] <= u <= hi[0] and lo[1] <= v <= hi[1] and lo[2] <= z + 45]
            if not under: return None
            top, kind = max(under)
            if top < (z if kind == CZ.PIT else z - 45): return kind
        return None


def squares(lo, hi):
    return [(x, y) for x in range(int(lo[0] // 128), int(hi[0] // 128) + 1) for y in range(int(lo[1] // 128), int(hi[1] // 128) + 1)]


def ground_pictures(tris, crash):
    """the see-through pictures that are ground: nine in ten of their triangles lie on a floor of Crash's own
    collision. In Cortex Power only the grating is: 128 of its 134"""
    on = collections.defaultdict(list)
    for corners, picture in tris:
        if picture is not None: on[picture].append(CZ.FLOOR in crash.at(*(sum(c[k] for c in corners) / 3 for k in range(3)), FLOOR_NEAR))
    return {p for p, hits in on.items() if sum(hits) >= 0.9 * len(hits)}


class Ground:
    """solid faces by squares of 128 units: floors, their normal's z over `flat`, and walls, which is everything else"""
    def __init__(self, tris, flat):
        self.floors, self.walls, self.across = (collections.defaultdict(list) for _ in range(3))
        for t in dict.fromkeys(tuple(tuple(round(c) for c in p) for p in t) for t in tris):
            n = cross(sub(t[1], t[0]), sub(t[2], t[0])); l = norm(n)
            if l < 1: continue
            up = n[2] / l > flat
            self.put(self.floors if up else self.walls, t, n)
            for k in range(3): self.across[frozenset((t[k], t[(k + 1) % 3]))].append((t, up))

    @staticmethod
    def put(where, t, n):
        for sq in squares([min(p[k] for p in t) for k in range(2)], [max(p[k] for p in t) for k in range(2)]): where[sq].append((t, n))

    def heights(self, x, y):
        """the floors over and under a place"""
        out = []
        for (a, b, c), _ in self.floors.get((int(x // 128), int(y // 128)), ()):
            d = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1])
            if not d: continue
            i = ((b[1] - c[1]) * (x - c[0]) + (c[0] - b[0]) * (y - c[1])) / d
            j = ((c[1] - a[1]) * (x - c[0]) + (a[0] - c[0]) * (y - c[1])) / d
            if min(i, j, 1 - i - j) > -1e-6: out.append(i * a[2] + j * b[2] + (1 - i - j) * c[2])
        return out

    def walled(self, p, q):
        """how much of the straight way from p to q is free until a wall's front stands across it, 0 to 1; None = all of it"""
        dot, first = lambda a, b: a[0] * b[0] + a[1] * b[1] + a[2] * b[2], None
        for sq in squares([min(p[k], q[k]) for k in range(2)], [max(p[k], q[k]) for k in range(2)]):
            for t, n in self.walls.get(sq, ()):
                a, b = dot(n, sub(p, t[0])), dot(n, sub(q, t[0]))
                if a <= 0 or b >= 0 or (first is not None and a / (a - b) >= first): continue
                m = [p[k] + (q[k] - p[k]) * a / (a - b) for k in range(3)]
                if all(dot(cross(n, sub(t[(k + 1) % 3], t[k])), sub(m, t[k])) >= 0 for k in range(3)): first = a / (a - b)
        return first

    def edges(self):
        """where a floor ends, in pieces: (from, to, the way off the floor)"""
        for t in {t: 0 for ts in self.across.values() for t, up in ts if up}:
            for k in range(3):
                a, b = t[k], t[(k + 1) % 3]
                l = math.hypot(b[0] - a[0], b[1] - a[1])
                if l < 1: continue
                out, n = ((b[1] - a[1]) / l, (a[0] - b[0]) / l), max(1, round(l / PIECE))
                if any(u and max((c[0] - a[0]) * out[0] + (c[1] - a[1]) * out[1] for c in s) > 1 for s, u in self.across[frozenset((a, b))]): continue
                along = lambda s: tuple(a[j] + (b[j] - a[j]) * s for j in range(3))
                for i in range(n): yield along(i / n), along((i + 1) / n), out


def bridges(tris, crash):
    """floors that are not drawn over the gaps that would hold Jim fast. Jim's body is a ball 64 wide: between two pipes it comes to
    rest on both sides without a floor under it, and Jim falls on the spot forever. Crash's own collision is made of boxes, which fill
    such gaps. From the edge of a flat floor to the next one at about the same height, or to a wall: always when the gap is thinner
    than Jim, and up to BRIDGE where Crash's collision is solid between them. -> (triangle, how wide the gap was)"""
    flat, ground, made, out = Ground(tris, FLAT), Ground(tris, GROUND), Ground([], FLAT), []
    for a, b, way in flat.edges():
        m = [(p + q) / 2 for p, q in zip(a, b)]
        at = lambda p, d: (p[0] + d * way[0], p[1] + d * way[1])
        for wide in range(16, BRIDGE + 1, 8):
            there = [h for h in (flat if wide <= 64 else ground).heights(*at(m, wide)) if abs(h - m[2]) <= max(40, 0.6 * wide)]
            if there: break
        else:                                                      # a wall at shin and at chest height
            free = [ground.walled((*m[:2], m[2] + h), (*at(m, 72), m[2] + h)) for h in (24, 60)]
            if None in free or 72 * max(free) < 12: continue
            wide, there = 72 * max(free), [m[2]]
        far, mid = max(there), at(m, wide / 2)
        low = min(m[2], far)
        if any(low - 25 <= h <= low + 45 for h in ground.heights(*mid)): continue            # something to stand on between them
        if wide > 64 and not all({CZ.SOLID, CZ.FLOOR} & crash.at(*at(m, wide / 2 + d), low - 10, 20) for d in (-16, 0, 16)): continue
        if any(abs(h - low) < 45 for h in made.heights(*mid)): continue                      # done from the other side
        c, d = (*at(b, wide), far), (*at(a, wide), far)
        for t in ((a, d, c), (a, c, b)):
            t = tuple(tuple(round(v) for v in p) for p in t)
            n = cross(sub(t[1], t[0]), sub(t[2], t[0]))
            if n[2] < 0: t, n = t[::-1], tuple(-v for v in n)
            if n[2]: out.append((t, wide)); made.put(made.floors, t, n)
    return out


def rails(tris, strips, crash):
    """solid walls that are not drawn, so that Jim can't walk out of the level where Crash can't. The file draws nothing where Crash's
    camera never looks. A rail stands on the edge of a floor with nothing beyond, solid from the floor's side: where Crash walks if
    Crash's own collision has a wall there or nothing Crash could fall to (else it is a pit, as in Crash), and beside that, on ground
    at the same height, always: the slime (it kills Crash, so no wall was needed), the ground past Crash's walls. strips: undrawn
    floors too narrow for a rail at their ends, where it would hold Jim in a corner"""
    ground, out, last = Ground(tris + strips, GROUND), [], None
    def top(p, way):                                               # of the rail on the edge at p, None where none belongs
        x, y, z = p
        at = lambda d: (x + d * way[0], y + d * way[1])
        if any(-60 <= h - z <= 45 for d in (14, 30, 45, 60) for h in ground.heights(*at(d))): return None      # a gap Jim is too wide for
        if not all(any(abs(h - z) <= 45 for h in ground.heights(*at(-d))) for d in (25, 50, 70)): return None        # a pipe, a ledge, a steep slope: a wall there would hold Jim
        if ground.walled((*at(-1), z + 45), (*at(-70), z + 45)) is not None: return None      # nor here: Jim can't stand at this edge
        if any(h < z for h in ground.heights(*at(14))): return None                          # a lower floor
        high = min([h for d in (0, 14, 30, 60, 100) for h in ground.heights(*at(d)) if h > z + 45] + [z + RAIL_HIGH])        # what Jim can jump back onto stays open
        up = max([h - z for d in range(50, 700, 50) for h in ground.heights(*at(-d)) if 45 < h - z < 290], default=0)       # higher ground Jim can jump from
        if all(ground.walled((*at(-10), z + h), (*at(55), z + h)) is not None for h in (45, 90, 200, 320, up + 320) if z + h < high): return None       # a wall is drawn
        if CZ.FLOOR in crash.at(x, y, z, FLOOR_NEAR): kept_in = any(all(CZ.SOLID in crash.at(*at(d), z + h) for h in (50, 100)) for d in (0, 15, 30, 45, 60))
        else: kept_in = crash.level(x, y, z)
        down = None if kept_in else crash.below(x, y, z, way)
        if down == CZ.SLIME and not any(h < z for d in (30, 45) for h in ground.heights(*at(d))): down = None                    # slime nobody drew
        if not kept_in and down is None:                                                     # and no gap to jump over
            kept_in = not any(-60 <= h - z <= 45 for d in range(75, 400, 25) for h in ground.heights(*at(d)))
        return round(high) if kept_in else None
    for a, b, way in Ground(tris, GROUND).edges():
        high = top([(p + q) / 2 for p, q in zip(a, b)], way)
        if high is None: last = None; continue
        if last and last[1] == a and last[2:] == (way, high): out[-1] = last = (last[0], b, way, high)       # one wall for pieces in a row
        else: last = (a, b, way, high); out.append(last)
    return [t for a, b, _, high in out for t in ((b, a, (*a[:2], high)), (b, (*a[:2], high), (*b[:2], high)))]


class Sides:
    """triangles with their normals by cubes of 128 units, to ask what a straight line goes through"""
    def __init__(self, tris):
        t = [(t, cross(sub(t[1], t[0]), sub(t[2], t[0]))) for t in tris]
        self.tri, self.cells = [(t, tuple(c / norm(n) for c in n)) for t, n in t if norm(n)], collections.defaultdict(list)
        for i, (t, _) in enumerate(self.tri):
            for c in self.cubes(*([f(p[k] for p in t) for k in range(3)] for f in (min, max))): self.cells[c].append(i)

    @staticmethod
    def cubes(lo, hi):
        return itertools.product(*(range(int(a // 128), int(b // 128) + 1) for a, b in zip(lo, hi)))

    def slopes(self, p, way, far):
        """of every triangle crossed on the way from p, `far` long: its normal along the way, over 0 = out through its outer side"""
        q = [p[k] + far * way[k] for k in range(3)]; lo, hi = zip(*map(sorted, zip(p, q)))
        for i in {i for c in self.cubes(lo, hi) for i in self.cells.get(c, ())}:
            u, n = self.tri[i]; slope = sum(n[k] * way[k] for k in range(3))
            if abs(slope) <= 0.1: continue
            d = sum(n[k] * (u[0][k] - p[k]) for k in range(3)) / slope
            if not 1 < d < far: continue
            at = [p[k] + d * way[k] for k in range(3)]
            if all(sum(cross(sub(u[(j + 1) % 3], u[j]), sub(at, u[j]))[k] * n[k] for k in range(3)) >= -1e-6 for j in range(3)): yield slope


def outer_sides(solid, drawn):
    """solid_from_drawn's faces, put right with what Crash's file tells: the order of a triangle's corners shows its
    outer side (all 917 floor pieces along the ways face up, every piece of a pipe out). An underside faces down: as
    floors inside the pipes they let Jim's body in from below and held it there. And no wall of a thing too thin for
    that body (pipes, rails, panels) is solid from inside. Walls that face each other closer than Jim is wide are not
    solid either: Jim can't get between them, and at the mouth of the gap they pushed Jim back and forth"""
    sides = Sides(drawn)
    def inside(t, n):
        """is there no room for Jim behind this side: the thing's other side is near, or its top is over Jim's head"""
        m = [sum(p[k] for p in t) / 3 for k in range(3)]
        return any(s > 0 for s in sides.slopes(m, [-c for c in n], THIN)) or any(s > 0 for s in sides.slopes([m[k] - THIN / 2 * n[k] for k in range(3)], (0, 0, 1), UNDER))
    own = dict(sides.tri)
    out = []
    for t in solid:
        n = own.get(t)
        if n: out.append(t)
        else:                                                      # turned round: a floor from an underside, or a wall's back
            t = (t[0], t[2], t[1]); n = own[t]
            if n[2] > 0.5 or n[2] < -0.2: out.append(t)            # and what leans out: from inside it would be a funnel
            elif not inside(t, n): out.append((t[0], t[2], t[1]))
    sides = Sides(out)
    def slit(t, n):
        m = [sum(p[k] for p in t) / 3 for k in range(3)]
        return abs(n[2]) < 0.5 and all(any(s < -0.7 for s in sides.slopes([(m[k] + p[k]) / 2 for k in range(3)], n, SLIT)) for p in (m, *t))
    return [t for t, n in sides.tri if not slit(t, n)]


def skirts(drawn):
    """walls that are not drawn under what hangs over the ground too low for Jim, like a pipe across the way at Jim's chest: pushed
    against it Jim's body got half under it, and a jump ended at the pipe. They go from where it stands out furthest to the ground"""
    ground, under = Ground(drawn, GROUND), Ground([t[::-1] for t in drawn], LEAN)
    sides, out = collections.defaultdict(list), []
    for t in dict.fromkeys(tuple(tuple(round(c) for c in p) for p in t) for t in drawn):
        n = cross(sub(t[1], t[0]), sub(t[2], t[0])); l = norm(n)
        for k in range(3):
            if l >= 1: sides[frozenset((t[k], t[(k + 1) % 3]))].append(tuple(c / l for c in n))
    for edge, ns in sides.items():
        if len(edge) < 2 or not (max(n[2] for n in ns) > -LEAN > min(n[2] for n in ns)): continue
        a, b = edge
        way = [sum(n[k] for n in ns) for k in range(2)]; l = math.hypot(*way)
        if l < 0.5 or math.hypot(b[0] - a[0], b[1] - a[1]) < 1: continue
        way = [w / l for w in way]
        n = max(1, round(math.dist(a, b) / PIECE)); on = lambda i: tuple(a[j] + (b[j] - a[j]) * i / n for j in range(3))
        def foot(m):                                               # the ground in front of a place on the edge, None where Jim walks under
            at = lambda d: (m[0] + d * way[0], m[1] + d * way[1])
            low = max((h for h in ground.heights(*at(12)) if h <= m[2]), default=None)
            if low is None or not 12 < m[2] - low < 110: return None
            head = [min((h for h in under.heights(*at(-d)) if h > low + 4), default=1e9) - low for d in (8, 16, 32)]
            return round(low) if min(head) < 72 else None
        i = 0
        for low, run in itertools.groupby(foot(on(i + 0.5)) for i in range(n)):
            i, j = i + len(list(run)), i
            if low is None: continue
            p, q = on(j), on(i); c, d = (*p[:2], low), (*q[:2], low)
            for t in ((p, q, c), (q, d, c)):
                f = cross(sub(t[1], t[0]), sub(t[2], t[0]))
                out.append(t if f[0] * way[0] + f[1] * way[1] > 0 else t[::-1])
    return out


def solid_mesh(tris, surface=lambda t: 0xFFFF):
    """triangles (three corner places each) -> (vertices, faces, normals) as the game's collision tables hold
    them, each face with the ones across its edges; whole numbers, flat ones left out. surface: (a face's corners) -> its kind"""
    index, vertices, faces, normals = {}, [], [], []
    for t in dict.fromkeys(tuple(tuple(round(c) for c in p) for p in t) for t in tris):
        n = cross(sub(t[1], t[0]), sub(t[2], t[0])); l = norm(n)
        if l < 1: continue
        for p in t:
            if p not in index: index[p] = len(vertices); vertices.append(p)
        faces.append([index[p] for p in t]); normals.append([x / l for x in n])
    if max(len(vertices), len(faces)) >= 0xFFFF: raise ValueError(f'{len(faces)} solid faces: the file numbers at most 65,534')
    runs = collections.defaultdict(list)                           # (from, to) -> the faces whose edge runs so
    for f, v in enumerate(faces):
        for k in range(3): runs[(v[k], v[(k + 1) % 3])].append(f)
    out = []
    for f, v in enumerate(faces):
        near = []
        for k in range(3):                                         # the same surface continued: its edge runs the other
            a, b = v[k], v[(k + 1) % 3]                            # way; not this face's own back; the flattest first
            c = [g for g in runs[(b, a)] if set(faces[g]) != set(v)]
            near.append(max(c, key=lambda g: sum(normals[f][j] * normals[g][j] for j in range(3))) if c else 0xFFFF)
        out.append(struct.pack('<8H', *v, f, *near, surface([vertices[p] for p in v])))
    return ([struct.pack('<4h', *p, 0) for p in vertices], out, [struct.pack('<4h', *(round(4096 * x) for x in n), 0) for n in normals])


def rooms(entries, S, place):
    """what is behind everything, by zone: Crash fills the screen with the zone's own color, and shows the
    sky where the zone names its section; black and no sky need no entry. -> (the entries, the boxes of the
    zones without one next to those: at the level's start there is a door between them in Crash, not here)"""
    out, plain, boxes = [], [], []
    for name, z in CZ.zones(entries).items():
        h = entries[name][1][0]
        worlds = [eid_name(struct.unpack_from('<I', h, 4 + 64 * k)[0]) for k in range(struct.unpack_from('<I', h, 0)[0])]
        sky = any(w in S and S[w]['backdrop'] for w in worlds)
        r, g, b = h[FILL_COLOR:FILL_COLOR + 3]
        x, y, zz, w, ht, d = z['rect']
        a, c = place(x, y, zz), place(x + w, y + ht, zz + d)
        lo, hi = [min(a[k], c[k]) for k in range(3)], [max(a[k], c[k]) for k in range(3)]
        if not sky and (r, g, b) == (0, 0, 0): plain.append((lo, hi)); continue
        boxes.append((lo, hi)); out.append(struct.pack('<6f4B', *lo, *hi, r, g, b, int(sky)))
    return out, [(lo, hi) for lo, hi in plain if any(all(lo[k] <= to[k] + 1 and hi[k] >= at[k] - 1 for k in range(3)) for at, to in boxes)]


def write_file(vertices, triangles, textures, frames, clusters, nsky, room, sv, sf, sn, things=b''):
    """things: the blocks of version 2"""
    head = MAGIC + struct.pack('<11I', 2 if things else 1, len(vertices), len(triangles), len(textures), len(frames), len(clusters), nsky,
                               len(room), len(sv), len(sf), len(sn))
    return head + b''.join(b''.join(t) for t in (vertices, triangles, textures, frames, clusters, room, sv, sf, sn)) + things


def slots(m):
    """the world record as tp_scene.c expects it: no scenery, and collision tables of SLOTS faces, each with
    three vertices and a normal of its own (its fourth number is the face's in the file, 0xFFFF for none),
    empty until a question fills them; every grid cell shares the one list"""
    m['vertices'] = [bytes(8)] * (3 * SLOTS)
    m['triangles'] = [struct.pack('<4H3hH', 3 * k, 3 * k + 1, 3 * k + 2, k, -1, -1, -1, 0xFFFF) for k in range(SLOTS)]
    m['t5'] = [struct.pack('<3hH', 0, 0, 4096, 0xFFFF)] * SLOTS
    shared = [0] * SLOT_LIST                                       # the room for a list; its end mark follows
    m['grid'] = {cell: shared for cell in range(8192)}
    for k in ('objects', 'chunks', 't1', 't6', 't7', 't8', 't9', 't10', 't11', 't12', '_t12_order'): m[k] = []


def build(nsf, at, scale, areas, things=False, level=0):
    """areas: free_vram's; things: Crash's own crates, doors, robots and so on too, from Crash's level of that number -> (scenery file, VRAM edits, entities, place(x, y, z) -> whole world units, (x0, y0, z0,
    x1, y1, z1), what was built)"""
    entries, tpages = CW.level_from_files(nsf)
    S = CW.sections(entries)
    ents = [e for z in CZ.zones(entries).values() for e in z['entities']]
    start = next((e['points'][0] for e in ents if e['type'] == 0), None)
    if start is None: sys.exit('the Crash level has no start (no entity of type 0)')
    floor = CZ.floor_finder(S)(*start)
    if floor is None: floor = start[1] - 164                       # nothing drawn there (some bosses' places): as far under it as in Cortex Power
    def place(x, y, z):                                            # tp_crashlevel.placer, not rounded
        return (at[0] - (x - start[0]) * scale, at[1] - (z - start[2]) * scale, at[2] - START_ABOVE_FLOOR + (y - floor) * scale)
    room, black = rooms(entries, S, place)
    own = Things(entries, tpages) if things else None
    vertices, triangles, textures, frames, clusters, nsky, tx, tris, texture = drawn(S, tpages, place, scale, areas, black, own)
    block = own.write(texture, place(start[0], floor, start[2]), (start[0], floor, start[2]), scale, level) if own else b''
    crash = Crash(CZ.collision_boxes(entries), place)
    ground = ground_pictures(tris, crash)
    seen = [tuple(tuple(p) for p in t) for t, picture in tris if picture is None or picture in ground]
    solid = outer_sides(solid_from_drawn(seen), seen)
    bridge = bridges(solid, crash)
    rail = rails(solid + [t for t, wide in bridge if wide > 40], [t for t, wide in bridge if wide <= 40], crash) + skirts(seen)
    bridge = [t for t, _ in bridge]
    def slime(t):
        kinds = crash.at(*(sum(p[k] for p in t) / 3 for k in range(3)), FLOOR_NEAR)
        return CZ.SLIME if CZ.SLIME in kinds and CZ.FLOOR not in kinds else 0xFFFF
    sv, sf, sn = solid_mesh(solid + bridge + rail, slime) if things else solid_mesh(solid + bridge + rail)
    geo = write_file(vertices, triangles, textures, frames, clusters, nsky, room, sv, sf, sn, tx.block() + block if own else b'')
    pts = [p for t, _ in tris for p in t]
    extent = tuple(min(p[k] for p in pts) for k in range(3)) + tuple(max(p[k] for p in pts) for k in range(3))
    what = (f'{len(tris)} triangles, all of them, in {len(clusters)} clusters, {len(textures)} textures ({len(frames)} frames); {tx.report}; '
            f'{len(sf)} solid faces, {len(ground)} see-through picture(s) and {len(rail)} faces of undrawn walls and {len(bridge)} of undrawn floors among them; '
            f'{len(room)} zones with a sky or a color behind; scenery file {len(geo)} bytes')
    if own: what += '; ' + own.report
    return geo, [] if own else tx.edits, ents, lambda *p: tuple(round(v) for v in place(*p)), extent, what
