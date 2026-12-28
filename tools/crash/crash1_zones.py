# crash1_zones.py - a Crash 1 level's zones (ZDAT, entry type 7) and their entities: crates, fruit,
# gems, enemies, Crash's start. Formats from the c1 decompilation: src/formats/zdat.h, src/level.c
# (ZdatOnLoad: a zone's entities are its items after its paths), src/gool.c (GoolObjectInterpolate:
# where an entity is).
#   item 0, the header: u32 world count; 8 world slots of 64 bytes; at 0x204 u32 paths_idx,
#           path_count, entity_count (paths_idx + path_count + entity_count = the item count)
#   item 1, the rect: s32 x, y, z, u32 w, h, d (the zone's box, in world units), then its octree, the
#           zone's collision: u32, u16 root node, u16 depth x, y, z, then more nodes. A node is 0 (nothing),
#           an odd number (a box of one kind) or the item offset of its halves' nodes: x, y and z are halved
#           while the level is under that axis's depth, z's halves together, then y's, then x's. Bits 1-3 of
#           an odd node (measured in Cortex Power): 1 the drawn floors, 3 the slime, 0 what is solid around
#   an entity: u32 (its zone, at run time), u16 spawn_flags, group, id, path_length, 3 x s16 (init
#           flags or rotation), u8 type (the code entry's type id: 0 Crash, 3 fruit, 34 crates...),
#           u8 subtype, then path_length points of 3 x s16 - a crate or a pickup has one
#   world position of a point = the zone rect's x, y, z + point * 4 (the units of the scenery; the
#           game keeps objects in 1/256 of those). A crate is 100 entity units = 400 world units tall and
#           wide, and its point is its corner with the least x and z, not its middle (measured in Cortex
#           Power: eight in a row fill a pool of 3,200 units to the unit, twice; two stand wall to wall).
#           zones() gives the middle of its underside
# Check a level - every crate should stand on scenery, in whole crate heights:
#   python tools\crash\crash1_zones.py <extracted files>\S0\S0000003.NSF
import collections, os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from crash1_world import level_from_files, sections, world_positions, to_tp

CRATE, CRATE_SIZE = 34, 400              # a crate's type; how wide and high one is, in world units

def code_names(entries):
    """{object type id: code entry name} - an entity's type is the type of the code that runs it"""
    return {struct.unpack_from('<I', items[0], 0)[0]: n for n, (t, items) in entries.items() if t == 11 and items}

def zones(entries):
    """{zone name: {'rect': (x, y, z, w, h, d), 'entities': [...]}}; each entity's 'points' in world units"""
    out = {}
    for name, (t, items) in entries.items():
        if t != 7 or len(items) < 2: continue
        paths_idx, path_count, entity_count = struct.unpack_from('<3I', items[0], 0x204)
        if paths_idx + path_count + entity_count != len(items):
            raise ValueError(f'{name}: the zone header does not add up to its items')
        rect = struct.unpack_from('<3i3I', items[1], 0)
        ents = []
        for i in range(entity_count):
            e = items[paths_idx + path_count + i]
            spawn_flags, group, eid, path_length = struct.unpack_from('<4H', e, 4)
            pts = [struct.unpack_from('<3h', e, 20 + 6 * k) for k in range(path_length)]
            half = CRATE_SIZE // 2 if e[18] == CRATE else 0
            ents.append({'id': eid, 'type': e[18], 'subtype': e[19], 'group': group, 'spawn_flags': spawn_flags,
                         'points': [(rect[0] + 4 * x + half, rect[1] + 4 * y, rect[2] + 4 * z + half) for x, y, z in pts]})
        out[name] = {'rect': rect, 'entities': ents}
    return out

def collision_boxes(entries):
    """every zone's octree -> [(kind, (x, y, z, w, h, d))], world units; kinds: SOLID, FLOOR (a floor lies in it), SLIME, 2, and
    PIT: solid ones of subtype 1, a layer deep under the pits where Crash's run ends (read from where they lie, not from the code)"""
    out = []
    for name, (t, items) in entries.items():
        if t != 7 or len(items) < 2: continue
        item = items[1]
        root, *depth = struct.unpack_from('<4H', item, 28)
        todo = [(root, 0, struct.unpack_from('<3i3I', item, 0))]
        while todo:
            node, level, box = todo.pop()
            if node & 1:
                out.append((PIT if (node >> 1 & 7, node >> 4 & 63) == (SOLID, 1) else node >> 1 & 7, box))
                continue
            if not node: continue
            halves = [box]
            for axis in range(3):
                if level >= depth[axis]: continue
                cut = []
                for b in halves:
                    half = b[3 + axis] / 2
                    for k in (0, 1): c = list(b); c[axis] += k * half; c[3 + axis] = half; cut.append(tuple(c))
                halves = cut
            todo += [(struct.unpack_from('<H', item, node + 2 * k)[0], level + 1, b) for k, b in enumerate(halves)]
    return out

SOLID, FLOOR, SLIME, PIT = 0, 1, 3, 8                              # collision_boxes' kinds

def floor_finder(S):
    """height of the highest scenery below a world position (Crash axes, y up), or None"""
    cell, grid = 1024, collections.defaultdict(list)
    for s in S.values():
        if s['backdrop']: continue
        P = world_positions(s)
        for p in s['polygons']:
            a, b, c = p['corners']
            if max(a, b, c) >= len(P): continue
            t = (P[a], P[b], P[c])
            xs = [v[0] for v in t]; zs = [v[2] for v in t]
            for gx in range(min(xs) // cell, max(xs) // cell + 1):
                for gz in range(min(zs) // cell, max(zs) // cell + 1): grid[(gx, gz)].append(t)
    def below(x, y, z):
        best = None
        for A, B, C in grid.get((x // cell, z // cell), ()):
            d = (B[2] - C[2]) * (A[0] - C[0]) + (C[0] - B[0]) * (A[2] - C[2])
            if d == 0: continue
            l1 = ((B[2] - C[2]) * (x - C[0]) + (C[0] - B[0]) * (z - C[2])) / d
            l2 = ((C[2] - A[2]) * (x - C[0]) + (A[0] - C[0]) * (z - C[2])) / d
            if min(l1, l2, 1 - l1 - l2) < -1e-6: continue
            h = l1 * A[1] + l2 * B[1] + (1 - l1 - l2) * C[1]
            if h <= y + 64 and (best is None or h > best): best = h
        return best
    return below

def main(argv):
    if len(argv) < 2: sys.exit('usage: crash1_zones.py <extracted .NSF>')
    entries, tpages = level_from_files(argv[1])
    names, Z = code_names(entries), zones(entries)
    ents = [e for z in Z.values() for e in z['entities']]
    print(f"{os.path.basename(argv[1])}: {len(Z)} zones, {len(ents)} entities")
    count = collections.Counter((e['type'], e['subtype']) for e in ents)
    for t in sorted({t for t, s in count}):
        subs = ', '.join(f'{s}: {n}' for (tt, s), n in sorted(count.items()) if tt == t)
        print(f"  type {t:3d} {names.get(t, '?'):6s} subtypes {subs}")
    below = floor_finder(sections(entries))
    for label, t in (('crates', 34), ('Crash', 0), ('fruit', 3)):
        hs = [below(*e['points'][0]) for e in ents if e['type'] == t]
        gaps = collections.Counter(round(e['points'][0][1] - h) for e, h in
                                   zip([e for e in ents if e['type'] == t], hs) if h is not None)
        print(f"  {label}: {len(hs)}, {sum(h is not None for h in hs)} over scenery; heights above it: "
              + ', '.join(f'{g} ({n})' for g, n in sorted(gaps.items())))
    start = next((e for e in ents if e['type'] == 0), None)
    if start: print(f"  Crash starts at {start['points'][0]} - in Treasure Planet axes {to_tp(*start['points'][0])}")

if __name__ == '__main__':
    main(sys.argv)
