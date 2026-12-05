# crash1_export.py - export Crash (model WillG) and all his animations from a
# Crash Bandicoot (SCUS-94900) CUE/BIN:
#   crash.json      model (polygons, texture/colour infos) + every animation frame
#   textures/*.png  each textured info's region, decoded with its palette
#   obj/*.obj       frame 0 of every animation, all frames of the idle, with materials
# Formats from the c1 decompilation: src/formats/tgeo.h, svtx.h, src/geom.h
# (texinfo), src/gfx.c (uv_map), src/pc/gfx/soft.c + tex.c (how they are drawn).
import json, os, struct, sys, zlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from crash1_common import Disc, eid_name, load_level

CUE, OUT = sys.argv[1], sys.argv[2]
MODEL = sys.argv[3] if len(sys.argv) > 3 else 'WillG'   # e.g. WiBlG for the spin
for d in ('textures', 'obj'): os.makedirs(os.path.join(OUT, d), exist_ok=True)

# ---- collect the model, every animation that uses it, and texture pages ----
disc = Disc(CUE)
model = model_level = None
anims, tpage_data = {}, {}
for path in sorted(p for p in disc.files if p.upper().endswith('.NSF')):
    entries, tpages = load_level(disc, path)
    for tn, tb in tpages.items(): tpage_data.setdefault(tn, tb)
    if model is None and MODEL in entries:
        model, model_level = entries[MODEL][1], path
    for name, (etype, items) in entries.items():
        if etype == 1 and items and name not in anims and \
           eid_name(struct.unpack_from('<I', items[0], 4)[0]) == MODEL:
            anims[name] = (path, items)
if model is None: sys.exit(f"{MODEL} not found")
print(f"{MODEL} from {model_level}; {len(anims)} animations; {len(tpage_data)} texture pages seen")

# ---- model: header (poly count, scale, texinfos) and polygons ----
hdr, polys_raw = model[0], model[1]
poly_count, sx, sy, sz, tcount = struct.unpack_from('<IiiiI', hdr, 0)
infos, p, word = {}, 20, 0                 # texinfos are addressed by 32-bit word index
for _ in range(tcount):
    if p + 4 > len(hdr): break              # never read past the header item
    c0 = struct.unpack_from('<I', hdr, p)[0]
    info = {'rgb': [c0 & 255, (c0 >> 8) & 255, (c0 >> 16) & 255], 'type': (c0 >> 31) & 1,
            'semi_trans': (c0 >> 29) & 3, 'no_cull': (c0 >> 28) & 1, 'clut_x': (c0 >> 24) & 15}
    size = 4
    if info['type'] == 1:                  # textured: + texture page EID + region info
        tp, rg = struct.unpack_from('<II', hdr, p + 4)
        info.update(tpage=eid_name(tp), uv_idx=(rg >> 22) & 0x3FF, color_mode=(rg >> 20) & 3,
                    segment=(rg >> 18) & 3, offs_x=(rg >> 13) & 31, clut_y=(rg >> 6) & 0x7F,
                    offs_y=rg & 31)
        size = 12
    infos[word] = info
    p += size; word += size // 4
polys = []
for i in range(poly_count):
    a, b, c, f = struct.unpack_from('<HHHH', polys_raw, 8 * i)
    polys.append({'v': [a // 6, b // 6, c // 6], 'flat': f >> 15, 'info': f & 0x7FFF})

# ---- uv_map (c1 gfx.c): 600 = 24 corner orders x 25 sizes (4..64 x 4..64) ----
PATS = ['00 10 01 11', '00 01 10 11', '10 01 00 --', '10 00 01 --', '01 00 10 --', '01 10 00 --',
        '00 10 11 --', '00 11 10 --', '10 11 00 01', '10 00 11 01', '11 00 10 --', '11 10 00 --',
        '10 11 01 --', '10 01 11 --', '11 01 10 00', '11 10 01 00', '01 10 11 --', '01 11 10 --',
        '00 11 01 --', '00 01 11 --', '11 01 00 --', '11 00 01 --', '01 00 11 10', '01 11 00 10']
def uv_quad(i):
    g, s = divmod(i, 25)
    W, H = (4 << (s % 5)) - 1, (4 << (s // 5)) - 1
    q = [None if c == '--' else (int(c[0]) * W, int(c[1]) * H) for c in PATS[g].split()]
    if i == 372: q[2] = (0, 0)             # the game's table differs from the pattern here
    return q

# ---- texture regions -> RGBA PNGs (c1 pc/gfx/tex.c TextureNew / TextureCopy) ----
def write_png_rgba(path, w, h, rows):
    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xFFFFFFFF)
    raw = b''.join(b'\x00' + r for r in rows)
    with open(path, 'wb') as fh:
        fh.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0))
                 + chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))

def rgba5551(c):
    r, g, b = c & 31, (c >> 5) & 31, (c >> 10) & 31
    return bytes(((r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2), 0 if c == 0 else 255))

def region(info):
    page = tpage_data.get(info['tpage'])
    if page is None: return None
    cm = info['color_mode']
    ppi = 2 << (2 - cm)                     # pixels per 16-bit unit: 8, 4 or 2
    q = uv_quad(info['uv_idx'])
    w = max(q[k][0] for k in range(3)) + 1
    h = max(q[k][1] for k in range(3)) + 1
    x0, y0 = (info['segment'] * 32 + info['offs_x']) * ppi, info['offs_y'] * 4
    width = 1024 >> cm                      # page width in pixels of this colour mode
    def hw(i): return struct.unpack_from('<H', page, (i * 2) & 0xFFFF)[0]
    clut = info['clut_x'] * 16 + info['clut_y'] * 256          # in 16-bit units
    rows = []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            si = (x0 + x) + (y0 + y) * width
            if cm == 0:
                bt = page[(si // 2) & 0xFFFF]
                c = hw(clut + ((bt >> 4) if si & 1 else (bt & 15)))
            elif cm == 1:
                c = hw(clut + page[si & 0xFFFF])
            else:
                c = hw(si)
            row += rgba5551(c)
        rows.append(bytes(row))
    return w, h, q, rows

tex_ok = {}
for wi, info in infos.items():
    if info['type'] != 1: continue
    r = region(info)
    if r is None: continue
    w, h, q, rows = r
    write_png_rgba(os.path.join(OUT, 'textures', f'ti{wi:03d}.png'), w, h, rows)
    tex_ok[wi] = (w, h, q)

# ---- frames: vertex = ((frame offset - 128) + byte) * 4  (c1 soft.c SwTransformSvtx) ----
def frame_data(fr):
    fx, fy, fz = struct.unpack_from('<iii', fr, 8)
    n = (len(fr) - 56) // 6
    verts = [list(struct.unpack_from('<BBBbbb', fr, 56 + 6 * k)) for k in range(n)]
    return {'offset': [fx, fy, fz], 'verts': verts}

anim_json = {}
for name, (lvl, items) in sorted(anims.items()):
    anim_json[name] = {'level': lvl, 'frames': [frame_data(fr) for fr in items]}

# ---- OBJ + MTL for looking at him in Blender ----
with open(os.path.join(OUT, 'obj', 'crash.mtl'), 'w') as m:
    for wi, info in sorted(infos.items()):
        m.write(f"newmtl ti{wi:03d}\n")
        if wi in tex_ok:
            m.write(f"Kd 1 1 1\nmap_Kd ../textures/ti{wi:03d}.png\n\n")
        else:
            r, g, b = (v / 255 for v in info['rgb'])
            m.write(f"Kd {r:.3f} {g:.3f} {b:.3f}\n\n")

def write_obj(path, frame):
    fx, fy, fz = frame['offset']
    with open(path, 'w') as o:
        o.write("mtllib crash.mtl\n")
        for x, y, z, *_ in frame['verts']:
            o.write(f"v {((fx - 128 + x) * 4) / 100:.3f} {((fy - 128 + y) * 4) / 100:.3f} {((fz - 128 + z) * 4) / 100:.3f}\n")
        vt = 0
        for pl in polys:
            if pl['info'] in tex_ok:
                w, h, q = tex_ok[pl['info']]
                for k in range(3):
                    o.write(f"vt {(q[k][0] + 0.5) / w:.4f} {1 - (q[k][1] + 0.5) / h:.4f}\n")
        cur = None
        for pl in polys:
            if pl['info'] != cur:
                o.write(f"usemtl ti{pl['info']:03d}\n"); cur = pl['info']
            a, b, c = (i + 1 for i in pl['v'])
            if pl['info'] in tex_ok:
                o.write(f"f {a}/{vt + 1} {b}/{vt + 2} {c}/{vt + 3}\n"); vt += 3
            else:
                o.write(f"f {a} {b} {c}\n")

for name, a in anim_json.items():
    write_obj(os.path.join(OUT, 'obj', f'{name}_f00.obj'), a['frames'][0])
if 'WiS1V' in anim_json:
    for k, fr in enumerate(anim_json['WiS1V']['frames']):
        write_obj(os.path.join(OUT, 'obj', f'WiS1V_f{k:02d}.obj'), fr)

with open(os.path.join(OUT, 'crash.json'), 'w') as j:
    json.dump({'model': MODEL, 'level': model_level, 'scale': [sx, sy, sz],
               'infos': {str(k): v for k, v in infos.items()}, 'polys': polys,
               'animations': anim_json}, j)

nv = len(next(iter(anim_json.values()))['frames'][0]['verts']) if anim_json else 0
tex_polys = sum(1 for pl in polys if pl['info'] in tex_ok)
used_pages = sorted({i['tpage'] for i in infos.values() if i['type'] == 1})
print(f"model: {nv} vertices, {poly_count} triangles ({tex_polys} textured), {tcount} infos "
      f"({len(tex_ok)} textures exported), scale {sx},{sy},{sz}")
print(f"texture pages used: {', '.join(used_pages)} (missing: "
      f"{', '.join(t for t in used_pages if t not in tpage_data) or 'none'})")
print("animations: " + ', '.join(f"{n}({len(a['frames'])})" for n, a in sorted(anim_json.items())))
print(f"written to {OUT}: crash.json, textures/, obj/")

# ---- diagnostics: each texture page Crash uses, with his regions outlined in red ----
diag_dir = os.path.join(OUT, 'diag')
os.makedirs(diag_dir, exist_ok=True)
poly_use = {}
for pl in polys: poly_use[pl['info']] = poly_use.get(pl['info'], 0) + 1
by_page, legend = {}, []
for wi, info in sorted(infos.items()):
    if info['type'] == 1:
        by_page.setdefault((info['tpage'], info['color_mode']), []).append(wi)
    else:
        legend.append(f"colour  ti{wi:03d}: rgb {info['rgb']} flat-uses {sum(1 for pl in polys if pl['info'] == wi and pl['flat'])}"
                      f" / {poly_use.get(wi, 0)} polys")
for (tp, cm), wis in sorted(by_page.items()):
    page = tpage_data.get(tp)
    if page is None:
        legend.append(f"page {tp} mode {cm}: MISSING"); continue
    width = 1024 >> cm
    img = []
    for y in range(128):                                  # page as index values (4/8-bit) or colour (16-bit)
        row = []
        for x in range(width):
            si = x + y * width
            if cm == 0:
                bt = page[si // 2]; v = ((bt >> 4) if si & 1 else (bt & 15)) * 17; row.append((v, v, v))
            elif cm == 1:
                v = page[si]; row.append((v, v, v))
            else:
                row.append(tuple(rgba5551(struct.unpack_from('<H', page, si * 2)[0])[:3]))
        img.append(row)
    for wi in wis:
        info = infos[wi]
        ppi = 2 << (2 - cm)
        q = uv_quad(info['uv_idx'])
        w = max(q[k][0] for k in range(3)) + 1
        h = max(q[k][1] for k in range(3)) + 1
        x0, y0 = (info['segment'] * 32 + info['offs_x']) * ppi, info['offs_y'] * 4
        for x in range(x0, min(x0 + w, width)):
            for yy in (y0, min(y0 + h - 1, 127)):
                if yy < 128: img[yy][x] = (255, 0, 0)
        for y in range(y0, min(y0 + h, 128)):
            for xx in (x0, min(x0 + w - 1, width - 1)):
                img[y][xx] = (255, 0, 0)
        legend.append(f"texture ti{wi:03d}: page {tp} mode {cm} at ({x0},{y0}) {w}x{h} clut ({info['clut_x']},{info['clut_y']}) "
                      f"uv_idx {info['uv_idx']} rgb {info['rgb']} used by {poly_use.get(wi, 0)} polys")
    write_png_rgba(os.path.join(diag_dir, f'page_{tp}_mode{cm}.png'), width, 128,
                   [bytes(b for px in row for b in (*px, 255)) for row in img])
with open(os.path.join(diag_dir, 'legend.txt'), 'w') as lf:
    lf.write('\n'.join(legend) + '\n')
unused = sorted(set(pl['info'] for pl in polys) - set(infos))
print(f"diagnostics: {len(by_page)} page view(s) in {diag_dir}; polygons pointing at no info entry: {len(unused)}")

# ---- diagnostics 2: colour-coded model, and every decoded texture on one sheet ----
DIAG = {'tex': (0.1, 0.9, 0.1), 44: (1.0, 0.0, 1.0), 15: (1.0, 1.0, 0.0),
        27: (0.0, 1.0, 1.0), 36: (1.0, 0.5, 0.0), 'other': (0.35, 0.35, 0.35)}
with open(os.path.join(diag_dir, 'diag.mtl'), 'w') as m:
    for k, (r, g, b) in DIAG.items():
        m.write(f"newmtl d_{k}\nKd {r} {g} {b}\n\n")
def dmat(i):
    if i in tex_ok: return 'd_tex'
    return f'd_{i}' if i in DIAG else 'd_other'
fr = (anim_json.get('WiS1V') or next(iter(anim_json.values())))['frames'][0]
fx, fy, fz = fr['offset']
with open(os.path.join(diag_dir, 'diag.obj'), 'w') as o:
    o.write("mtllib diag.mtl\n")
    for x, y, z, *_ in fr['verts']:
        o.write(f"v {((fx - 128 + x) * 4) / 100:.3f} {((fy - 128 + y) * 4) / 100:.3f} {((fz - 128 + z) * 4) / 100:.3f}\n")
    cur = None
    for pl in polys:
        mm = dmat(pl['info'])
        if mm != cur:
            o.write(f"usemtl {mm}\n"); cur = mm
        o.write("f %d %d %d\n" % tuple(i + 1 for i in pl['v']))

S, GAP, COLS = 4, 8, 8
items = []
for wi in sorted(tex_ok):
    w, h, q, rows = region(infos[wi])
    items.append((wi, w, h, rows))
cw = max(it[1] for it in items) * S + GAP
ch = max(it[2] for it in items) * S + GAP
nrows = (len(items) + COLS - 1) // COLS
W, H = COLS * cw, nrows * ch
canvas = [bytearray(bytes((40, 0, 40, 255)) * W) for _ in range(H)]    # dark purple background
for n, (wi, w, h, rows) in enumerate(items):
    ox, oy = (n % COLS) * cw, (n // COLS) * ch
    for y in range(h * S):
        src = rows[y // S]
        for x in range(w * S):
            px = src[(x // S) * 4:(x // S) * 4 + 4]
            if px[3] == 0: px = bytes((255, 0, 255, 255))              # transparent -> magenta
            canvas[oy + y][(ox + x) * 4:(ox + x) * 4 + 4] = px
write_png_rgba(os.path.join(diag_dir, 'textures_sheet.png'), W, H, [bytes(r) for r in canvas])
print("textures_sheet order (left to right, top to bottom): " + ', '.join(f"ti{it[0]:03d}" for it in items))
print(f"diag.obj written: green = textured, magenta = ti044, yellow = ti015, cyan = ti027, orange = ti036")
