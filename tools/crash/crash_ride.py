# crash_ride.py - build crash_ride.bin: Crash on the riding vehicles of the races
# (solar surfer, longboat). One SET per distinct rider animation set found in the
# ride_*.json files (tools/crash/jim_disc.py); identical sets (Level 11 and
# Demo 2) are stored once.
# Per set: Crash simplified to exactly the riding Jim's vertex count, his triangles and
# colours (within what's left of the 128 colours after the race's own), and his
# position in every frame of every riding animation, posed by ride_bones.py and packed
# in the riding format (one word per vertex, x/y/z 10/11/11 bits). The plugin builds
# each race's model and records from these at runtime, keeping the board and sail.
#   python tools\crash\crash_ride.py <crash.json> <jim.json> <jim_shirt.json> "<ride dir>\ride_*.json" <out crash_ride.bin>
import glob, json, os, struct, sys
from collections import Counter
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # not there by itself in the setup's Python
import crash_bones as cb
import ride_bones as rb
from crash_mesh import decimate
from crash_space import CrashSpace, lit

# Sail surfers: Crash faces the board's nose instead of Jim's sideways windsurfing
# stance - body turned, feet side by side, both hands still on the boom. By level slot
# (13 = Level 9, 15 = Level 11, 3 = Demo 2, which shares Level 11's set). The boards'
# nose is +x in model space: their jets (the anchor points) sit at -x.
FACE_FORWARD, TRAVEL = {13, 15, 3}, (1.0, 0.0, 0.0)

if len(sys.argv) != 6 or not sys.argv[5].lower().endswith('.bin'):
    sys.exit('usage: crash_ride.py <crash.json> <jim.json> <jim_shirt.json> "<ride dir>/ride_*.json" <out .bin>\n'
             '(quote the ride_*.json pattern, so the shell passes it as one argument)')
SRC, JIM, SHIRT, RIDES, OUT = sys.argv[1:6]
crash = CrashSpace(SRC)                              # placed and coloured as on foot (crash_space.py)
coat = json.load(open(JIM)); shirt = json.load(open(SHIRT))
polys = crash.polys
C0 = crash.rest
tris = [pl['v'] for pl in polys]
rig = cb.Rig(C0, tris, coat); Bc = rb.crash_basis(rig)
bases = [('shirt', shirt, cb.derive_lists(shirt, coat)),
         ('coat', coat, {'parts': cb.JIM_PARTS, 'wrist': cb.JIM_WRIST, 'shoulder': cb.JIM_SHOULDER})]

def crash_mesh_for(count):
    """Crash simplified to `count` vertices: kept vertices (slot order) and triangles with
    lit corner colours"""
    keep, rep = decimate(C0, tris, count, [pl['info'] for pl in polys])
    slot = {v: i for i, v in enumerate(keep)}
    out, seen = [], set()
    for pl in polys:
        vn = [slot[rep[v]] for v in pl['v']]
        if len(set(vn)) < 3 or tuple(sorted(vn)) in seen: continue
        seen.add(tuple(sorted(vn)))
        rgb = crash.colour(pl['info'])
        cs = [lit(rgb, 2)] * 3 if pl['flat'] else [lit(rgb, crash.level_for(rep[v])) for v in pl['v']]
        out.append((vn, cs))
    return keep, out
def fit_palette(tris_c, budget):
    """distinct colours, merged pairwise (closest first, weighted by use) until they fit"""
    use = Counter(c for _, cs in tris_c for c in cs)
    groups = {c: [c] for c in use}
    def dist(a, b): return sum((x - y) ** 2 for x, y in zip(a, b))
    while len(groups) > budget:
        keys = list(groups)
        a, b = min(((keys[i], keys[j]) for i in range(len(keys)) for j in range(i + 1, len(keys))), key=lambda p: dist(*p))
        wa = sum(use[c] for c in groups[a]); wb = sum(use[c] for c in groups[b])
        m = tuple(int(round((x * wa + y * wb) / (wa + wb))) for x, y in zip(a, b))
        members = groups.pop(a) + groups.pop(b)
        groups[m] = groups.get(m, []) + members
    index, colours = {}, []
    for rep_c, members in groups.items():
        for c in members: index[c] = len(colours)
        colours.append(rep_c)
    return colours, index

def pack(p):
    x, y, z = (int(round(c)) for c in p)
    if not (-512 <= x < 512 and -1024 <= y < 1024 and -1024 <= z < 1024): raise SystemExit(f"riding frame out of range: {p}")
    return (x & 0x3FF) | ((y & 0x7FF) << 10) | ((z & 0x7FF) << 21)

# ---- the sets ----
sets, keys = [], set()
meshes = {}
for path in sorted(glob.glob(RIDES), key=lambda p: ('ride_D' in os.path.basename(p), p)):   # levels before demos
    ride = json.load(open(path))
    key = (ride['nv'], ride['anchors'], tuple(len(a['frames']) for a in ride['anims']))
    if key in keys: print(f"{os.path.basename(path)}: same riding set as an earlier file - stored once"); continue
    keys.add(key)
    pick = rb.pick_base(ride, bases)
    if not pick: sys.exit(f"{path}: no on-foot Jim fits this rider (thigh rings)")
    n_ring, base_name, rider = pick
    count = ride['jim_count']
    if count not in meshes: meshes[count] = crash_mesh_for(count)
    keep, mesh = meshes[count]
    budget = 128 - len(ride['palette'])
    colours, index = fit_palette(mesh, budget)
    forward = ride['level_slot'] in FACE_FORWARD
    turn = rb.face_travel(rider, TRAVEL) if forward else None
    frames = []
    for a in range(len(rider.anims)):
        for src in rider.anim(a):
            if turn: src = rb.turned(src, turn, 'both')
            P = rb.pose(rig, src, Bc)
            frames.append([pack(tuple(c * rider.scale for c in P[v])) for v in keep])
    sets.append({'key': key, 'ride': ride, 'mesh': mesh, 'colours': colours, 'index': index, 'frames': frames,
                 'label': f"L{ride['level_slot']:02d} {ride['fingerprint']}"})
    print(f"{os.path.basename(path)}: rider {ride['fingerprint']} (built from the {base_name} Jim, {n_ring} thigh points, "
          f"scale {rider.scale:.3f}) - Crash at {count} vertices, {len(mesh)} triangles, {len(colours)} colours "
          f"(race uses {len(ride['palette'])}), {len(frames)} frames in {len(rider.anims)} animations"
          f"{', facing forward' if forward else ''}")

# ---- blob: no pointers, everything by offset ----
blob = bytearray(b'TPRD' + struct.pack('<III', 1, len(sets), 0)) + bytearray(4 * len(sets))
for i, s in enumerate(sets):
    struct.pack_into('<I', blob, 16 + 4 * i, len(blob))
    nv, anchors, counts = s['key']; ride = s['ride']
    blob += struct.pack('<8H', nv, anchors, ride['jim_first'], ride['jim_count'], len(counts), len(s['colours']), len(s['mesh']), 0)
    blob += s['label'].encode()[:16].ljust(16, b'\0')
    blob += struct.pack(f'<{len(counts)}H', *counts)
    while len(blob) % 4: blob += b'\0'
    for r, g, b in s['colours']: blob += struct.pack('<I', (0x30 << 24) | (b << 16) | (g << 8) | r)   # 0x30: GPU gouraud-triangle code, as on foot
    for vn, cs in s['mesh']:
        ci = [s['index'][c] for c in cs]
        blob += struct.pack('<II', (vn[0] << 4) | (vn[1] << 13) | (vn[2] << 22), ci[0] | (ci[1] << 7) | (ci[2] << 14))
    for fr in s['frames']: blob += struct.pack(f'<{len(fr)}I', *fr)
open(OUT, 'wb').write(blob)
print(f"{len(sets)} riding sets, {len(blob)} bytes -> {OUT}")
