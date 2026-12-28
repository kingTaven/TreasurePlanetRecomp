# tp_points.py - read each level's named points: the LEVEL entry's second record in LEVELn.PAK
# (type 0x01), and find the points near a position.
#   python tools\levels\tp_points.py <disc folder>                    (every level: start, facing, counts)
#   python tools\levels\tp_points.py <disc folder> --near 14522 2717   (points within 400 units)
#   python tools\levels\tp_points.py <disc folder> --level LEVEL1      (every point of one level)
#
# The record: u32 type word (00 01 01 00); u16 camera count; u16 point count; u16; u16 count of
# 32-byte entries; the cameras (36 bytes each: u16 number, u16 setting, a 3x3 rotation matrix of
# s16 with 4096 = 1.0, s16 pad, s32 x, y, z); the points (s16 x, y, z, s16 id); one s16 per point;
# the 32-byte entries; padding to 4 bytes. Point -1 is where Jim starts (his position is about 31
# units higher) and point -2 the point he starts facing; 409x points may be checkpoints (not
# confirmed). The race levels have no cameras; their points run in long numbered sequences (the track).
import math, os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tp_lpf import inf_entries


def points_record(pak):
    """the LEVEL entry's second record: it runs to the next item"""
    n, diro = struct.unpack_from('<II', pak, 4)
    items, level = set(), None
    for i in range(n):
        e = pak[diro + 40 * i:diro + 40 * (i + 1)]
        cnt, off = struct.unpack_from('<II', e)
        its = struct.unpack_from(f'<{cnt}I', pak, off)
        items.update(x for x in its if x)
        if e[8:24].split(b'\0')[0] == b'LEVEL' and not e[24:40].split(b'\0')[0]: level = its
    if not level or len(level) < 2: raise ValueError('no LEVEL entry with a second record')
    end = min([x for x in items if x > level[1]] + [diro])
    return pak[level[1]:end]


def points_at(pak):
    """(offset in the PAK, bytes) of the LEVEL entry's second record - the named points"""
    r = points_record(pak)
    n, diro = struct.unpack_from('<II', pak, 4)
    for i in range(n):
        e = pak[diro + 40 * i:diro + 40 * (i + 1)]
        cnt, off = struct.unpack_from('<II', e)
        its = struct.unpack_from(f'<{cnt}I', pak, off)
        if e[8:24].split(b'\0')[0] == b'LEVEL' and not e[24:40].split(b'\0')[0]: return its[1], r
    raise ValueError('no LEVEL entry')


def with_points(pak, moves):
    """the PAK with named points moved, in place (same size): moves = {point id: (x, y, z)} -
    a custom level's start (point -1) and the spot Jim faces (point -2)"""
    at, r = points_at(pak)
    ncam, count = struct.unpack_from('<2H', r, 4)
    o = 12 + 36 * ncam
    out, left = bytearray(pak), dict(moves)
    for k in range(count):
        pid = struct.unpack_from('<h', r, o + 8 * k + 6)[0]
        if pid in left:
            struct.pack_into('<3h', out, at + o + 8 * k, *(int(v) for v in left.pop(pid)))
    if left: raise ValueError(f'no point {sorted(left)} in this level')
    return bytes(out)


def read_points(r):
    if r[:4] != b'\x00\x01\x01\x00': raise ValueError(f'type word {r[:4].hex()}, expected 00010100')
    ncam, count, unk, n32 = struct.unpack_from('<4H', r, 4)
    o, cams = 12, []
    for _ in range(ncam):
        number, setting = struct.unpack_from('<2H', r, o)
        matrix = [struct.unpack_from('<3h', r, o + 4 + 6 * k) for k in range(3)]
        cams.append({'number': number, 'setting': setting, 'matrix': matrix, 'pos': struct.unpack_from('<3i', r, o + 24)})
        o += 36
    pts = [struct.unpack_from('<4h', r, o + 8 * k) for k in range(count)]
    o += 8 * count
    extra = list(struct.unpack_from(f'<{count}h', r, o)); o += 2 * count
    entries = [r[o + 32 * k:o + 32 * (k + 1)] for k in range(n32)]; o += 32 * n32
    size_ok = len(r) == o + (-o % 4)
    return {'cameras': cams, 'points': [{'id': p[3], 'pos': list(p[:3]), 'value': v} for p, v in zip(pts, extra)],
            'entries': entries, 'unknown': unk, 'checks': {'record size matches its counts': size_ok}}


def levels(disc):
    for folder, _, files in sorted(os.walk(disc)):
        for inf_name in sorted(f for f in files if f.upper().endswith('.INF')):
            wad_path = os.path.join(folder, inf_name[:-4] + '.WAD')
            if not os.path.exists(wad_path): continue
            inf = open(os.path.join(folder, inf_name), 'rb').read()
            pak = next(((n, o, s) for n, o, s in inf_entries(inf) if n.upper().endswith('.PAK')), None)
            if pak: yield inf_name[:-4], open(wad_path, 'rb').read()[pak[1]:pak[1] + pak[2]]


def main(argv):
    if len(argv) < 2: sys.exit('usage: tp_points.py <disc folder> [--near X Y] [--level LEVELn]')
    near = level_only = None
    if '--near' in argv: i = argv.index('--near'); near = (int(argv[i + 1]), int(argv[i + 2]))
    if '--level' in argv: level_only = argv[argv.index('--level') + 1].upper()
    bad = 0
    for name, pak in levels(argv[1]):
        if level_only and name.upper() != level_only: continue
        try:
            p = read_points(points_record(pak))
        except (ValueError, struct.error) as e:
            print(f'{name:10s} no points ({e})'); continue
        bad += not all(p['checks'].values())
        ids = {q['id']: q['pos'] for q in p['points']}
        if near:
            for q in p['points']:
                d = math.hypot(q['pos'][0] - near[0], q['pos'][1] - near[1])
                if d <= 400: print(f"{name:10s} point {q['id']:6d} at {tuple(q['pos'])}, value {q['value']}, {d:.0f} units away")
            continue
        if level_only:
            for q in p['points']: print(f"{name:10s} point {q['id']:6d} at {tuple(q['pos'])}, value {q['value']}")
            continue
        start, look = ids.get(-1), ids.get(-2)
        face = ''
        if start and look:
            dx, dy = look[0] - start[0], look[1] - start[1]; l = math.hypot(dx, dy) or 1
            face = f', facing ({round(dx / l * 4096)}, {round(dy / l * 4096)})'
        print(f"{name:10s} {'ok    ' if all(p['checks'].values()) else 'CHECK!'} {len(p['points']):4d} points, "
              f"{len(p['entries'])} 32-byte entries, {len(p['cameras'])} camera(s); "
              f"start {tuple(start) if start else '-'}{face}")
    if not near and not level_only:
        print(f"\n{'every points record reads exactly' if not bad else str(bad) + ' record(s) need a look'}")


if __name__ == '__main__':
    main(sys.argv)
