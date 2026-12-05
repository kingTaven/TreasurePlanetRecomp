# jim_extract.py - decode every one of Jim's animations from a RAM snapshot
# (taken with Jim active, Level 1) into jim.json for the Crash retargeting.
# Formats as established in-game: FE03 records, frame 0 keyframe + deltas,
# per-frame layout header [Lx, Ly, Ry, Lz, Rz, bits/vertex]; field value =
# ((w << L) >>a (R - 1)) & ~1 for keyframes, (w << L) >>a R, x2 for deltas.
#   python jim_extract.py ram_01.bin jim.json
import json, struct, sys

BASE = 0x80000000
ram = open(sys.argv[1], 'rb').read()
def w(a): return struct.unpack_from('<I', ram, a - BASE)[0]
def h(a): return struct.unpack_from('<H', ram, a - BASE)[0]
def s32(v): v &= 0xFFFFFFFF; return v - (1 << 32) if v & 0x80000000 else v
def sra(v, n): return s32(v) >> n
def shl(v, n): return (v << n) & 0xFFFFFFFF
def is_ptr(v): return BASE <= v < BASE + len(ram) - 8

def decode_record(rec, nv):
    hd = w(rec)
    n = hd & 0xFFFF
    cur, frames = [[0, 0, 0] for _ in range(nv)], []
    for k in range(n):
        fa = w(rec + 4 + 4 * k)
        H = [h(fa + 2 * i) for i in range(6)]
        bits = H[5]
        wp = fa + 12
        s0 = w(wp); wp += 4; used = 0
        for v in range(nv):
            if k == 0:                                          # keyframe: absolute
                cur[v] = [sra(shl(s0, H[0]), H[0] - 1) & ~1,
                          sra(shl(s0, H[1]), H[2] - 1) & ~1,
                          sra(shl(s0, H[3]), H[4] - 1) & ~1]
            else:                                               # delta: added to the previous frame
                cur[v] = [cur[v][0] + sra(shl(s0, H[0]), H[0] - 1),
                          cur[v][1] + sra(shl(s0, H[1]), H[2]) * 2,
                          cur[v][2] + sra(shl(s0, H[3]), H[4]) * 2]
            used += bits                                        # bit-stream: next word when 32 bits used
            if used & 31 == 0: s0 = w(wp); wp += 4
            else: s0 >>= bits
        frames.append([tuple(p) for p in cur])
    return frames, hd >> 24

inst = w(0x800C75D8)                                            # Jim's anim state +0 -> instance
table, nv = w(inst + 0x0C), h(inst + 6)
if w(w(inst + 8)) != 0xFE070200 or not (100 < nv < 512):
    sys.exit("this snapshot doesn't look like Jim (take it without swapping Crash in)")
end = w(inst + 0x18)
if is_ptr(end) and end > table:
    nslots = (end - table) // 4                                 # on-foot levels: the table ends at +0x18
else:                                                           # boss levels have no end pointer:
    nslots = 0                                                  # count entries that are records or empty
    while nslots < 128:
        v = w(table + 4 * nslots)
        if v and not (is_ptr(v) and (w(v - 4) >> 16) == 0xFE03): break
        nslots += 1
    while nslots and w(table + 4 * (nslots - 1)) == 0: nslots -= 1
if any(0x9F000000 <= w(table + 4 * s) < 0xA0000000 for s in range(nslots)):
    sys.exit("this snapshot has Crash swapped in - take one with Jim")
records, rec_index, slots = [], {}, {}
for s in range(nslots):
    rec = w(table + 4 * s)
    if not is_ptr(rec) or (w(rec - 4) >> 16) != 0xFE03: continue
    if rec not in rec_index:
        frames, flags = decode_record(rec, nv)
        rec_index[rec] = len(records)
        records.append({'addr': f'{rec:08X}', 'flags': flags, 'frames': frames})
    slots[s] = rec_index[rec]
rest = records[slots[0]]['frames'][0]
# Jim's triangles (model parts 0-2: body, arms, alternate arms), for the retarget binding.
# Each part = 2 groups of 6 pointers = 3 [start,end) lists of 8-byte polygons;
# vertex indices sit in word 0 bits 4-12, 13-21, 22-30.
model, tris = w(inst + 8), set()
for part in range(3):
    g = model + 0x20 + 48 * part
    for s, e in ((w(g), w(g + 4)), (w(g + 8), w(g + 12)), (w(g + 16), w(g + 20))):
        for a in range(s, e, 8):
            t0 = w(a)
            v = ((t0 >> 4) & 0x1FF, (t0 >> 13) & 0x1FF, (t0 >> 22) & 0x1FF)
            if max(v) < nv and len(set(v)) == 3: tris.add(v)
tris = sorted(tris)
json.dump({'nv': nv, 'nslots': nslots, 'rest': rest, 'tris': tris, 'slots': slots, 'records': records},
          open(sys.argv[2], 'w'))
print(f"Jim: {nv} vertices, {len(tris)} triangles, {nslots}-slot table, {len(slots)} slots in use, {len(records)} distinct animations "
      f"({sum(len(r['frames']) for r in records)} frames) -> {sys.argv[2]}")
