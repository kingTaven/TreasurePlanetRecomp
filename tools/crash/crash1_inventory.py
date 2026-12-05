# crash1_inventory.py - every model (TGEO) and animation (SVTX) in the Crash 1
# levels that contain Crash (WillG), with how many of each model's colour/texture
# infos use semi-transparency, plus every other entry whose name starts with "Wi".
# Used to find Crash's spin: in the game his body turns into a translucent swirl
# with his head on top, which is a separate model with its own short animation.
#   python crash1_inventory.py "Crash Bandicoot (USA).cue" research\disc\crash1_models.txt
import os, struct, sys
from collections import defaultdict
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from crash1_common import Disc, eid_name, load_level

CUE, OUT = sys.argv[1], sys.argv[2]
LEVELS = 2                                  # Crash's levels to list in full (the rest only counted)
disc = Disc(CUE)
lines, listed = [], 0
def out(s=''): print(s); lines.append(s)

for path in sorted(p for p in disc.files if p.upper().endswith('.NSF')):
    entries, _ = load_level(disc, path)
    models = {n: items for n, (t, items) in entries.items() if t == 2 and items}
    if 'WillG' not in models: continue
    listed += 1
    if listed > LEVELS: continue
    types = defaultdict(int)
    for n, (t, items) in entries.items(): types[t] += 1
    anims = defaultdict(list)
    for n, (t, items) in entries.items():
        if t == 1 and items:
            anims[eid_name(struct.unpack_from('<I', items[0], 4)[0])].append((n, len(items), (len(items[0]) - 56) // 6))
    out(f"==== {path}: {len(entries)} entries; per type: " + ', '.join(f"{t}:{c}" for t, c in sorted(types.items())))
    for m, items in sorted(models.items(), key=lambda kv: (not kv[0].startswith('Wi'), kv[0])):
        hdr = items[0]
        pc, sx, sy, sz, tc = struct.unpack_from('<IiiiI', hdr, 0)
        p, tex, semi = 20, 0, 0
        for _ in range(tc):                 # same info layout as crash1_export.py
            if p + 4 > len(hdr): break
            c0 = struct.unpack_from('<I', hdr, p)[0]
            if (c0 >> 29) & 3: semi += 1
            if (c0 >> 31) & 1: tex += 1; p += 12
            else: p += 4
        al = sorted(anims.get(m, []))
        out(f"  model {m}: {pc} polys, {tc} infos ({tex} textured, {semi} semi-transparent), "
            f"scale {sx},{sy},{sz}, {len(al)} animations")
        for a, nf, nv in al:
            out(f"      {a}: {nf} frames x {nv} verts")
    others = sorted(n for n, (t, _) in entries.items() if t not in (1, 2) and n.startswith('Wi'))
    if others: out("  other Wi* entries: " + ', '.join(f"{n} (type {entries[n][0]})" for n in others))
out(f"\n{listed} levels contain WillG; the first {min(listed, LEVELS)} are listed above.")
os.makedirs(os.path.dirname(os.path.abspath(OUT)), exist_ok=True)
open(OUT, 'w').write('\n'.join(lines) + '\n')
