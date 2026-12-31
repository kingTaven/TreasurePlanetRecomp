"""tp_crashthings.py - a Crash Bandicoot 1 level's things (crates, doors, robots, platforms, fruit, the way out) and its
sound and music, as one block at the end of a level's scenery file (tp_crashscene.py). Part of tp_customlevel.py.

On Crash's disc every kind of thing is a little program of its own with models, pictures and sounds. Nothing is worked out
again here: programs, models, frames, pictures, sounds and notes go over as they are, with the names of one entry in another
replaced by numbers. src/mods/tp_gool.c runs the programs, src/mods/tp_things.c brings them into the game.

The block, everything little-endian and at multiples of 4:
  "TPTH", u32 version, u32 bytes in all, 3 f32 Treasure Planet place of Crash's place 3 f32, f32 scale, u32 Crash's level number
  then u32 offset (from the block's start), u32 count for each table of TABLES, in that order
"""
import struct, sys, os

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'crash'))
from crash1_common import colinfo, eid_name, rgninfo

MAGIC, VERSION = b'TPTH', 1
TABLES = ('programs', 'words', 'halves', 'states', 'pictures', 'frames', 'points', 'models', 'polygons', 'sprites', 'parts', 'zones', 'things',
          'places', 'neighbors', 'sounds', 'samples', 'voices', 'notes')
LEFT_OUT = (0, 4, 55)                                              # Crash (Jim plays him), Crash's panels, splashes nobody makes here
SOUND, PROGRAM, OTHER = 0xE1000000, 0xE2000000, 0xE0000000         # what an entry's name in a program's pool becomes
NONE = 0xFFFF
T_FRAMES, T_MODEL, T_ZONE, T_PROGRAM, T_SOUND, T_MUSIC, T_SAMPLES, T_COLORED = 1, 2, 7, 11, 12, 13, 14, 20
OPAQUE = 3
START_FLAGS = 3                                                    # an entity of this group is placed by its zone


def words(b): return struct.unpack(f'<{len(b) // 4}I', b[:len(b) // 4 * 4])


def pictures_of(anims):
    """a program's list of animations -> [(byte offset, kind, frames, entry name, parts a frame, data offset)]"""
    out, o = [], 0
    while o + 8 <= len(anims):
        kind, n = anims[o], anims[o + 2] | anims[o + 3] << 8
        name = eid_name(struct.unpack_from('<I', anims, o + 4)[0])
        if kind == 1: out.append((o, kind, n, name, 0, 0)); o += 8
        elif kind == 2: out.append((o, kind, n, name, 1, o + 8)); o += 8 + 8 * n
        elif kind == 3: o += 8 + 12 * n + 16                      # a font: Crash's panels only
        elif kind == 5:
            c = struct.unpack_from('<I', anims, o + 8)[0]
            out.append((o, kind, n, name, c, o + 12)); o += 12 + 16 * c * n
        else: break                                               # 4: a text, always the last
    return out


class Things:
    def __init__(self, entries, tpages):
        self.E, self.T = entries, tpages
        self.programs = sorted((n for n, (t, items) in entries.items() if t == T_PROGRAM and len(items) >= 5
                                and struct.unpack_from('<I', items[0], 0)[0] not in LEFT_OUT))
        self.sounds = sorted(n for n, (t, _) in entries.items() if t == T_SOUND)
        self.anims = {n: pictures_of(entries[n][1][5]) if len(entries[n][1]) > 5 else [] for n in self.programs}
        self.sets, self.models = [], []                           # frame entries and models the programs name
        for n in self.programs:
            for _, kind, count, name, _, _ in self.anims[n]:
                if kind == 1 and name in entries and entries[name][0] in (T_FRAMES, T_COLORED) and name not in self.sets:
                    self.sets.append(name)
        for name in self.sets:
            for f in entries[name][1]:
                g = eid_name(struct.unpack_from('<I', f, 4)[0])
                if g in entries and entries[g][0] == T_MODEL and g not in self.models: self.models.append(g)
        self.regions = [r for r in self.all_regions() if r is not None]

    def region(self, page, color, region):
        """a picture's key as tp_crashscene.Textures has them, or None (a page this level lacks, colors only)"""
        c, r = colinfo(color), rgninfo(region)
        if page not in self.T or r['uv_idx'] >= 600: return None
        return (page, c['clut_x'], r['clut_y'], r['color_mode'], r['segment'], r['offs_x'], r['offs_y'], r['uv_idx'] % 25), r

    def model_polygons(self, name):
        """[(three corner numbers, color word, (key, region) or None, flat)]"""
        items = self.E[name][1]; info = words(items[0])[5:]
        out = []
        for k in range(struct.unpack_from('<I', items[0], 0)[0]):
            a, b, c, w = struct.unpack_from('<4H', items[1], 8 * k)
            i = w & 0x7FFF
            color = info[i]; tex = None
            if color >> 31 and i + 2 < len(info): tex = self.region(eid_name(info[i + 1]), color, info[i + 2])
            out.append(((a // 6, b // 6, c // 6), color, tex, w >> 15))
        return out

    def program_pictures(self, n):
        """a program's flat pictures: [(anims entry, frame, part, color word, region word)]"""
        anims = self.E[n][1][5] if len(self.E[n][1]) > 5 else b''
        for a in self.anims[n]:
            o, kind, count, name, parts, at = a
            if kind not in (2, 5): continue
            size = 8 if kind == 2 else 16
            for f in range(count):
                for p in range(parts):
                    q = at + size * (f * parts + p)
                    if q + size <= len(anims): yield a, f, p, *struct.unpack_from('<2I', anims, q), struct.unpack_from('<4h', anims, q + 8) if kind == 5 else None

    def all_regions(self):
        for g in self.models: yield from (tex for _, _, tex, _ in self.model_polygons(g))
        for n in self.programs:
            for (o, kind, count, name, parts, at), f, p, color, region, box in self.program_pictures(n):
                if color >> 31 or kind in (2, 5): yield self.region(name, color, region)

    def write(self, texture, at, start, scale, level):
        """texture((key, region) or None, color word) -> the texture's number in the scenery file; at, start: the same place
        in Treasure Planet and in Crash; level: Crash's number of it -> the block's bytes"""
        E = self.E
        number = {n: i for i, n in enumerate(self.programs)}
        sound = {n: i for i, n in enumerate(self.sounds)}
        W, H, states, programs = [], [], [], []
        frames, points, models, polygons, sprites, parts, pictures = [], bytearray(), [], [], [], [], []
        def flat(rgb): return struct.pack('<4B', *rgb, 0)
        for g in self.models:
            items = E[g][1]; head = words(items[0]); polys = self.model_polygons(g)
            models.append(struct.pack('<3i3I', *struct.unpack_from('<3i', items[0], 4), len(polygons), len(polys), 0))
            for corners, color, tex, is_flat in polys:
                c = colinfo(color)
                polygons.append(struct.pack('<4H4B', *corners, texture(tex, color), *c['rgb'], is_flat | c['no_cull'] << 1))
        first = {}
        for name in self.sets:
            t, items = E[name]; first[name] = len(frames)
            for f in items:
                g = eid_name(struct.unpack_from('<I', f, 4)[0])
                off, box, col = struct.unpack_from('<3i', f, 8), struct.unpack_from('<6i', f, 0x14), struct.unpack_from('<3i', f, 0x2C)
                n = struct.unpack_from('<I', f, 0)[0]
                frames.append(struct.pack('<3i6i3i4I', *off, *box, *col, self.models.index(g) if g in self.models else 0xFFFFFFFF, len(points) // 6, n, int(t == T_COLORED)))
                points += f[0x38:0x38 + 6 * n].ljust(6 * n, b'\0')
        for n in self.programs:
            items = E[n][1]; head = words(items[0]); code = words(items[1]); pool = list(words(items[2]))
            for i, v in enumerate(pool):                          # the names of entries -> numbers
                if not v & 1 or v >> 31: continue
                m = eid_name(v)
                if m in sound: pool[i] = SOUND | sound[m]
                elif m in number: pool[i] = PROGRAM | number[m]
                elif m in E: pool[i] = OTHER
            events = struct.unpack(f'<{len(items[3]) // 2}H', items[3])
            rec = [head[0], head[1], head[3], head[4], len(W), len(code)]; W += code
            rec += [len(W), len(pool)]; W += pool
            rec += [len(H), len(events)]; H += events
            rec += [len(states), len(items[4]) // 16]
            for k in range(len(items[4]) // 16):
                flags, blocked, x, ev, each, main = struct.unpack_from('<2I4H', items[4], 16 * k)
                own = pool[x] if x < len(pool) else 0
                states.append(struct.pack('<2I4H', flags, blocked, own & 0xFFFF if own >> 24 == PROGRAM >> 24 else NONE, ev, each, main))
            size = len(items[5]) // 4 if len(items) > 5 else 0     # where in the list -> which picture
            table = [NONE] * size
            flats = {}
            for a, f, p, color, region, box in self.program_pictures(n): flats.setdefault(a[0], []).append((a, color, region, box))
            for o, kind, count, name, np, at_ in self.anims[n]:
                if kind == 1:
                    if name not in first: continue
                    where = first[name]
                else:
                    into = sprites if kind == 2 else parts
                    where = len(into)
                    for a, color, region, box in flats.get(o, ()):
                        rec2 = struct.pack('<I', texture(self.region(name, color, region), color | 1 << 31)) + flat(colinfo(color)['rgb'])
                        into.append(rec2 if kind == 2 else rec2 + struct.pack('<4h', *box))
                    if len(into) - where != count * np: del into[where:]; continue
                table[o // 4] = len(pictures); pictures.append(struct.pack('<4I', kind, count, where, np))
            rec += [len(H), size]; H += table
            programs.append(struct.pack('<16I', *rec, 0, 0))
        zones, things, places, neighbors = [], [], [], []
        names = [n for n, (t, items) in E.items() if t == T_ZONE and len(items) >= 2]
        for z in names:
            items = E[z][1]; h = items[0]
            index, paths, ents = struct.unpack_from('<3I', h, 0x204)
            x, y, zz, w, ht, d = struct.unpack_from('<3i3I', items[1], 0)
            near = [names.index(m) for m in (eid_name(v) for v in struct.unpack_from(f'<{struct.unpack_from("<I", h, 0x210)[0]}I', h, 0x214)) if m in names]
            flags, water = struct.unpack_from('<Ii', h, 0x2FC); flags = flags & 0xFFFF | (struct.unpack_from('<I', h, 0x2DC)[0] & 0xFFFF) << 16
            zones.append(struct.pack('<6i2I4I', x, y, zz, w, ht, d, flags, water & 0xFFFFFFFF, len(things), ents, len(neighbors), len(near)) + h[0x318:0x378])
            neighbors += near
            for k in range(ents):
                e = items[index + paths + k]
                spawn, group, _, eid, length, a, b, c, kind, sub = struct.unpack_from('<H2B2H3h2B', e, 4)
                things.append(struct.pack('<I3H3h4B2H', len(places), spawn, eid, length, a, b, c, kind, sub, group, 0, len(zones) - 1, 0))
                for q in range(length):
                    px, py, pz = struct.unpack_from('<3h', e, 20 + 6 * q); places.append(struct.pack('<3i', x + 4 * px, y + 4 * py, zz + 4 * pz))
        samples, table = bytearray(), []
        for n in self.sounds:
            b = E[n][1][0]; table.append(struct.pack('<2I', len(samples), len(b))); samples += b.ljust(-(-len(b) // 16) * 16, b'\0')
        head, notes = b'', b''
        music = next((items for t, items in E.values() if t == T_MUSIC and len(items) >= 3), None)
        if music:                                                  # its instruments' samples follow the sounds
            head, notes = music[1], music[2]
            table.append(struct.pack('<2I', len(samples), 0))
            for v in words(music[0]):
                n = eid_name(v)
                if n in E and E[n][0] == T_SAMPLES: samples += E[n][1][-1]
        tables = dict(programs=b''.join(programs), words=struct.pack(f'<{len(W)}I', *W), halves=struct.pack(f'<{len(H)}H', *H), states=b''.join(states),
                      pictures=b''.join(pictures), frames=b''.join(frames), points=bytes(points), models=b''.join(models), polygons=b''.join(polygons),
                      sprites=b''.join(sprites), parts=b''.join(parts), zones=b''.join(zones), things=b''.join(things), places=b''.join(places),
                      neighbors=struct.pack(f'<{len(neighbors)}H', *neighbors), sounds=b''.join(table), samples=bytes(samples), voices=head, notes=notes)
        sizes = dict(programs=64, words=4, halves=2, states=16, pictures=16, frames=64, points=6, models=24, polygons=12, sprites=8, parts=16, zones=144,
                     things=24, places=12, neighbors=2, sounds=8, samples=1, voices=1, notes=1)
        out = bytearray(MAGIC + struct.pack('<2I7fI', VERSION, 0, *at, *start, scale, level) + bytes(8 * len(TABLES)))
        for k, t in enumerate(TABLES):
            b = tables[t]
            if len(b) % sizes[t]: raise ValueError(f'the table {t} does not come out even: {len(b)} bytes')
            struct.pack_into('<2I', out, 44 + 8 * k, len(out), len(b) // sizes[t])
            out += b + bytes(-len(b) % 4)
        struct.pack_into('<I', out, 8, len(out))
        self.report = (f'{len(things)} things of {len(programs)} kinds, {len(models)} models with {len(polygons)} faces and {len(frames)} frames, '
                       f'{len(sprites) + len(parts)} flat pictures, {len(self.sounds)} sounds, {"music" if music else "no music"}: {len(out)} bytes')
        return bytes(out)
