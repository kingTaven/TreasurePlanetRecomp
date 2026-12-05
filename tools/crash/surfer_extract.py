# surfer_extract.py - pull the riding Jim out of a race RAM snapshot (F5 while riding).
# In the races the player is one model of surfer + sail + Jim together, animated by 13
# records of raw frames (one 32-bit word per vertex per frame, x/y/z packed 10/11/11
# bits, flag 4). Jim is one contiguous block of vertices right after the model's
# anchor points; the board and sail come after him and differ per race.
# Writes a json with Jim's block (rest pose, triangles, every frame of the 13 riding
# animations) plus what the plugin needs to rebuild the model per race, and prints a
# summary line, including a fingerprint of Jim's part so races can be compared.
#   python tools\crash\surfer_extract.py research\disc\race\race_L09.bin CrashData\ride\ride_L09.json
import hashlib, json, struct, sys

SKIN, SHIRT, HAIR = (240, 184, 152), (120, 96, 64), (48, 32, 0)   # colours only Jim's part uses
ram = open(sys.argv[1], 'rb').read()
def w(a): return struct.unpack_from('<I', ram, a - 0x80000000)[0] if 0x80000000 <= a < 0x801FFFFC else 0
def rgb(c): return (c & 255, (c >> 8) & 255, (c >> 16) & 255)
def sx(v, b): v &= (1 << b) - 1; return v - (1 << b) if v >> (b - 1) else v
def raw_record(r): return w(r) and (w(r - 4) >> 16) == 0xFE03 and (w(r) >> 24) in (4, 5)   # raw frames (flag 5: same format)

def model_tris(m):
    tris = []
    for k in range(24):
        s, e = w(m + 0x20 + 8 * k), w(m + 0x24 + 8 * k)
        if 0x80000000 <= s <= e < 0x80200000 and e - s < 0x8000:
            for a in range(s, e, 8):
                w0, w1 = w(a), w(a + 4)
                tris.append({'v': [(w0 >> 4) & 0x1FF, (w0 >> 13) & 0x1FF, (w0 >> 22) & 0x1FF], 'list': k, 'w0': w0, 'w1': w1})
    return tris

# the rider: an instance (+8 model, +0x0C table) whose table holds raw-frame records and
# whose model has Jim's colours
best = None
for p in range(0x80010000, 0x801FFFE0, 4):
    m, t = w(p + 8), w(p + 0x0C)
    if w(m) != 0xFE070200 or not raw_record(w(t)): continue
    npal = w(m + 4) >> 16
    pal = [rgb(w(w(m + 0x1C) + 4 * i)) for i in range(min(npal, 128))]
    if SKIN in pal and (best is None or npal > best[2]): best = (p, m, npal)
if not best: sys.exit("no rider found - take the snapshot while riding")
inst, m, npal = best
pal_rgb = [rgb(w(w(m + 0x1C) + 4 * i)) for i in range(npal)]
tris = model_tris(m)
nv = max(max(t['v']) for t in tris) + 1
A = w(m + 8) & 0xFFFF                                  # anchor points before Jim's block
# Jim's part: every connected piece that uses one of his colours
par = list(range(nv))
def find(x):
    while par[x] != x: par[x] = par[par[x]]; x = par[x]
    return x
for t in tris: par[find(t['v'][0])] = find(t['v'][1]); par[find(t['v'][1])] = find(t['v'][2])
jimroots = set()
for t in tris:
    cols = {pal_rgb[(t['w1'] >> (7 * j)) & 0x7F] for j in range(3) if ((t['w1'] >> (7 * j)) & 0x7F) < npal}
    if cols & {SKIN, SHIRT, HAIR}: jimroots.add(find(t['v'][0]))
jv = sorted(v for v in range(nv) if find(v) in jimroots)
if jv != list(range(jv[0], jv[-1] + 1)): sys.exit("Jim's vertices are not one block - unexpected model layout")
J0, J1 = jv[0], jv[-1] + 1
jtris = [t for t in tris if J0 <= min(t['v']) and max(t['v']) < J1]
fp = hashlib.sha1(json.dumps([[v - J0 for v in t['v']] + [t['list'], t['w1']] for t in jtris]).encode()).hexdigest()[:12]
# records: raw frames, Jim's block of each
table = w(inst + 0x0C); recs = []
while len(recs) < 64 and raw_record(w(table + 4 * len(recs))): recs.append(w(table + 4 * len(recs)))
anims = []
for r in recs:
    n = w(r) & 0xFFFF; frames = []
    for fi in range(n):
        fa = w(r + 4 + 4 * fi)
        frames.append([[sx(x, 10), sx(x >> 10, 11), sx(x >> 21, 11)] for x in (w(fa + 4 * j) for j in range(J0, J1))])
    anims.append({'record': '%08X' % r, 'frames': frames})
out = {'snapshot': sys.argv[1], 'level_slot': w(0x800B494C), 'instance': '%08X' % inst, 'model': '%08X' % m,
       'nv': nv, 'anchors': A, 'jim_first': J0, 'jim_count': J1 - J0, 'fingerprint': fp,
       'palette': [list(c) for c in pal_rgb], 'textures': w(m + 4) & 0xFFFF,
       'jim_tris': [{'v': [v - J0 for v in t['v']], 'list': t['list'], 'w0': t['w0'], 'w1': t['w1']} for t in jtris],
       'other_tris': len(tris) - len(jtris), 'anims': anims}
json.dump(out, open(sys.argv[2], 'w'))
print(f"slot {out['level_slot']}: rider {out['instance']} model {out['model']}, {nv} vertices = {A} anchors + Jim {J1 - J0} "
      f"(from {J0}) + board/sail {nv - J1}; Jim {len(jtris)} triangles, fingerprint {fp}; {len(anims)} animations "
      f"({sum(len(a['frames']) for a in anims)} frames); palette {npal}, textures {out['textures']} -> {sys.argv[2]}")
