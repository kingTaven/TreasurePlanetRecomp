# jim_disc.py - Jim and all his moves straight from the Treasure Planet disc (USA, SCUS-94647), for Crash's build.
# The same, value for value, as what the game holds in memory while it runs (compared with snapshots of seven levels, 2026-12-28):
#   coat(disc)   Level 1's Jim, 207 vertices         D2\STUB1_2
#   shirt(disc)  the Jim of the later levels, 179    D2\STUB3_4 and the moves only the boss fights have, D3\STUB12
#   riders(disc) the riding Jim of each race         LEVEL9, 10, 11, 14 and DEMO2
# A PAK (docs/FORMATS.md) lists its models by name, each a row of records: one animation per slot (type 3, 0 = none),
# texture animations (6), then the model (2). Offsets in an animation count from its second word; the model's
# lists lie one after the other behind its colours, the far lists of all parts first, then the near ones.
import hashlib, json, struct

RACES = (('L09', 'D3/LEVEL9', 'JIM_SURF', 13), ('L10', 'D3/LEVEL10', 'JIM+BOAT_ANIM', 14), ('L11', 'D4/LEVEL11', 'JIM_SURF', 15),
         ('L14', 'D4/LEVEL14', 'MAKESHIFT_SURF', 18), ('D2', 'D1/DEMO2', 'JIM_SURF', 3))
SKIN, SHIRT, HAIR = (240, 184, 152), (120, 96, 64), (48, 32, 0)   # colours only Jim's part of a riding model uses


def u32(b, o): return struct.unpack_from('<I', b, o)[0]
def u16(b, o): return struct.unpack_from('<H', b, o)[0]
def text(b): return b.split(b'\0')[0].decode('latin1')
def signed(v, bits): v &= (1 << bits) - 1; return v - (1 << bits) if v >> (bits - 1) else v
def s32(v): v &= 0xFFFFFFFF; return v - (1 << 32) if v & 0x80000000 else v
def rgb(c): return (c & 255, (c >> 8) & 255, (c >> 16) & 255)


def pak_of(disc, level):
    """the level's PAK, out of its WAD (the INF lists what is in there: u32 sector, u32 size, name[16])"""
    inf, wad = disc.read(f'/{level}.INF'), disc.read(f'/{level}.WAD')
    for k in range(len(inf) // 24):
        if text(inf[24 * k + 8:24 * k + 24]).upper().endswith('.PAK'):
            at = u32(inf, 24 * k) * 2048
            return wad[at:at + u32(inf, 24 * k + 4)]
    raise ValueError(f'{level} has no PAK')


def records(pak, name):
    """the records of one entry of the PAK: their offsets, 0 where there is none"""
    n, at = u32(pak, 4), u32(pak, 8)
    for k in range(at, at + 40 * n, 40):
        if text(pak[k + 8:k + 24]) == name: return struct.unpack_from(f'<{u32(pak, k)}I', pak, u32(pak, k + 4))
    raise ValueError(f'no {name} in the PAK')


def kind(pak, rec): return pak[rec + 1] if rec else 3                 # an empty slot counts as an animation


def model(pak, recs):
    """(vertices, anchors, texture entries, colours, near lists): lists[part][0-2] of (word 0, word 1)"""
    m = next(r for r in recs if r and kind(pak, r) == 2)
    textures, ncol, parts = u16(pak, m + 4), u16(pak, m + 6), pak[m + 10]
    at = m + 32 + 48 * parts + 12 * textures
    colours = [rgb(u32(pak, at + 4 * i)) for i in range(ncol)]
    at += 4 * ncol
    lists = [[None] * 3 for _ in range(parts)]
    for near in (0, 1):
        for k in range(3):
            for p in range(parts):
                n = u32(pak, m + 32 + 48 * p + (0 if near else 24) + 8 * k)
                if near: lists[p][k] = [(u32(pak, at + 8 * i), u32(pak, at + 8 * i + 4)) for i in range(n)]
                at += 8 * n
    return u16(pak, m + 24), u16(pak, m + 8), textures, colours, lists


def corners(w0): return ((w0 >> 4) & 0x1FF, (w0 >> 13) & 0x1FF, (w0 >> 22) & 0x1FF)


def packed_frames(pak, rec, nv):
    """an animation of packed frames (flag 2): the first one whole, the others as changes"""
    hd = rec + 4
    cur, frames = [[0, 0, 0] for _ in range(nv)], []
    for k in range(u32(pak, hd) & 0xFFFF):
        at = hd + u32(pak, hd + 4 + 4 * k)
        lx, ly, ry, lz, rz, bits = struct.unpack_from('<6H', pak, at)
        at += 12
        word, used = u32(pak, at), 0
        at += 4
        for v in range(nv):
            x, y, z = s32(word << lx), s32(word << ly), s32(word << lz)
            if k == 0: cur[v] = [(x >> (lx - 1)) & ~1, (y >> (ry - 1)) & ~1, (z >> (rz - 1)) & ~1]
            else: cur[v] = [cur[v][0] + (x >> (lx - 1)), cur[v][1] + (y >> ry) * 2, cur[v][2] + (z >> rz) * 2]
            used += bits
            if used & 31 == 0: word = u32(pak, at) if at + 4 <= len(pak) else 0; at += 4
            else: word >>= bits
        frames.append([tuple(p) for p in cur])
    return frames, u32(pak, hd) >> 24


def on_foot(pak):
    """one Jim and every move he has in this PAK, by slot"""
    recs = records(pak, 'PLAYER')
    nv, _, _, _, lists = model(pak, recs)
    nslots = next((i for i, r in enumerate(recs) if kind(pak, r) != 3), len(recs))
    out, index, slots = [], {}, {}
    for s, r in enumerate(recs[:nslots]):
        if not r: continue
        if r not in index:
            frames, flags = packed_frames(pak, r, nv)
            index[r] = len(out)
            out.append({'flags': flags, 'frames': frames})
        slots[str(s)] = index[r]
    tris = set()                                                    # body, arms, the other arms
    for part in lists[:3]:
        for w0, _ in (t for k in part for t in k):
            v = corners(w0)
            if max(v) < nv and len(set(v)) == 3: tris.add(v)
    return {'nv': nv, 'nslots': nslots, 'rest': out[slots[min(slots, key=int)]]['frames'][0], 'tris': sorted(tris), 'slots': slots, 'records': out}


def with_moves_of(jim, other):
    """the moves `jim` lacks from another PAK's copy of the same Jim"""
    if (jim['nv'], jim['rest']) != (other['nv'], other['rest']): raise ValueError('two different Jims')
    for s in sorted(other['slots'], key=int):
        if s in jim['slots']: continue
        jim['records'].append(other['records'][other['slots'][s]])
        jim['slots'][s] = len(jim['records']) - 1
    jim['nslots'] = max(jim['nslots'], 1 + max(int(s) for s in jim['slots']))
    return jim


def coat(disc): return on_foot(pak_of(disc, 'D2/STUB1_2'))
def shirt(disc): return with_moves_of(on_foot(pak_of(disc, 'D2/STUB3_4')), on_foot(pak_of(disc, 'D3/STUB12')))


def rider(pak, name, slot):
    """a race's rider: one model of vehicle, sail and Jim, with Jim's part of it and its place in every frame"""
    recs = records(pak, name)
    _, anchors, textures, palette, lists = model(pak, recs)
    tris = [{'v': list(corners(w0)), 'list': 6 * p + k, 'w0': w0, 'w1': w1}
            for p, part in enumerate(lists) for k, l in enumerate(part) for w0, w1 in l]
    nv = max(max(t['v']) for t in tris) + 1
    par = list(range(nv))                                           # Jim: every connected piece that uses one of his colours
    def find(x):
        while par[x] != x: par[x] = par[par[x]]; x = par[x]
        return x
    for t in tris: par[find(t['v'][0])] = find(t['v'][1]); par[find(t['v'][1])] = find(t['v'][2])
    his = set()
    for t in tris:
        cols = {palette[(t['w1'] >> (7 * j)) & 0x7F] for j in range(3) if ((t['w1'] >> (7 * j)) & 0x7F) < len(palette)}
        if cols & {SKIN, SHIRT, HAIR}: his.add(find(t['v'][0]))
    block = [v for v in range(nv) if find(v) in his]
    if not block or block != list(range(block[0], block[-1] + 1)): raise ValueError(f'{name}: Jim is not one block of vertices')
    first, end = block[0], block[-1] + 1
    jtris = [t for t in tris if first <= min(t['v']) and max(t['v']) < end]
    mark = hashlib.sha1(json.dumps([[v - first for v in t['v']] + [t['list'], t['w1']] for t in jtris]).encode()).hexdigest()[:12]
    anims = []
    for r in recs:
        if not r or kind(pak, r) != 3 or pak[r + 7] not in (4, 5): break                   # raw frames: one word a vertex
        frames = []
        for f in range(u32(pak, r + 4) & 0xFFFF):
            at = r + 4 + u32(pak, r + 8 + 4 * f)
            frames.append([[signed(x, 10), signed(x >> 10, 11), signed(x >> 21, 11)] for x in struct.unpack_from(f'<{end - first}I', pak, at + 4 * first)])
        anims.append({'frames': frames})
    return {'level_slot': slot, 'nv': nv, 'anchors': anchors, 'jim_first': first, 'jim_count': end - first, 'fingerprint': mark,
            'palette': [list(c) for c in palette], 'textures': textures,
            'jim_tris': [{'v': [v - first for v in t['v']], 'list': t['list'], 'w0': t['w0'], 'w1': t['w1']} for t in jtris],
            'other_tris': len(tris) - len(jtris), 'anims': anims}


def riders(disc): return {race: rider(pak_of(disc, level), name, slot) for race, level, name, slot in RACES}
