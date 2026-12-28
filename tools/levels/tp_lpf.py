# tp_lpf.py - read every level's placement file (LEVELn.LPF inside LEVELn.WAD) and its
# world (the LEVEL record of LEVELn.PAK), check both, and export them as JSON for charts:
# the markers, the ground mesh and the scenery with its textures.
#   python tools\levels\tp_lpf.py <disc folder> <folder for the JSON>
#
# The disc folder holds the disc's files (D1..D4 with the .INF/.WAD pairs). For each
# level: the INF is the WAD's table of contents (24-byte entries: u32 sector, u32 size,
# char name[16]); the .LPF entry is the placement file (its layout: tp_place.py). A file passes when its markers, walked by their own lengths, end exactly at
# table D, and its triggers (table E) end exactly at the end of the file - or, in a level
# with no triggers (Level 14), when table D lies inside the file.
import base64, json, os, struct, sys, zlib

TYPES = {2: 'enemy', 3: 'pickup', 4: 'breakable', 5: 'actor'}


def inf_entries(inf):
    for i in range(len(inf) // 24):
        sec, size = struct.unpack_from('<II', inf, i * 24)
        yield inf[i * 24 + 8:i * 24 + 24].split(b'\0')[0].decode('latin1'), sec * 2048, size


def marker(d, o):
    """one marker: the 32-byte header and its sub-records"""
    x, y, z = struct.unpack_from('<3h', d, o)
    dx, dy = struct.unpack_from('<2h', d, o + 8)
    mid = struct.unpack_from('<H', d, o + 0x0E)[0]
    length = struct.unpack_from('<H', d, o + 0x16)[0]
    m = {'id': mid, 'offset': o, 'type': d[o + 6] & 0x3F, 'type_hi': d[o + 6] >> 6, 'kind': d[o + 7],
         'pos': [x, y, z], 'dir': [dx, dy], 'length': length,
         'd_offset': struct.unpack_from('<I', d, o + 0x18)[0], 'd_count': struct.unpack_from('<I', d, o + 0x1C)[0],
         'raw': d[o:o + length].hex()}
    m['name'] = TYPES.get(m['type'], f"type {m['type']}")
    body = d[o + 0x20:o + length]
    if m['type'] == 4:                                    # a breakable: its drops are nested markers
        m['contents'], p = [], 0
        while p + 0x20 <= len(body):
            n = struct.unpack_from('<H', body, p + 0x16)[0]
            if n < 0x20 or p + n > len(body): break
            m['contents'].append(marker(body, p) | {'offset': o + 0x20 + p}); p += n
    elif m['type'] == 2 and body[:1] == b'\x05':          # an enemy with a patrol path: kind 5, count, points
        count = body[2]
        pts = [list(struct.unpack_from('<3h', body, 4 + 12 * k)) for k in range(count) if 4 + 12 * k + 6 <= len(body)]
        m['path'] = pts
    return m


def parse(d):
    if struct.unpack_from('<I', d, 0)[0] & 0xFFFFFF != 0x7000: raise ValueError('not a placement file (type word)')
    nA, nB, nC, nE = struct.unpack_from('<4H', d, 4)
    offD, offE = struct.unpack_from('<2I', d, 0x0C)
    o, markers = 0x14 + nA * 0x24 + nB * 0x1C, []
    for _ in range(nC):
        m = marker(d, o)
        if m['length'] < 0x20: raise ValueError(f'marker at {o:#x} has length {m["length"]}')
        markers.append(m); o += m['length']
    triggers = []
    for k in range(nE):
        e = d[offE + k * 0x24:offE + (k + 1) * 0x24]
        triggers.append({'name': e[:16].split(b'\0')[0].decode('latin1'), 'class': e[16:32].split(b'\0')[0].decode('latin1'),
                         'params': list(e[32:36])})
    checks = {'markers end at table D': o == offD}
    if nE: checks['triggers end the file'] = offE + nE * 0x24 == len(d)
    else:  checks['table D inside the file'] = offD <= len(d)
    return {'tables': {'A': nA, 'B': nB, 'markers': nC, 'triggers': nE, 'D': offD, 'E': offE, 'size': len(d)},
            'markers': markers, 'triggers': triggers, 'checks': checks}


# ---- the world: LEVELn.PAK's LEVEL record (its layout: tp_world.py) ----
WORLD_TABLES = [('chunks', 0, 24), ('t1', 13, 24), ('t2', 1, 36), ('vertices', 2, 8), ('triangles', 3, 16),
                ('t5', 4, 8), ('t6', 5, 24), ('t7', 6, 16), ('t8', 7, 4), ('t9', 8, 8), ('t10', 9, 4),
                ('t11', 10, 4), ('t12', 11, 32)]          # name, which header count, entry size

def pak_directory(pak):
    n, diro = struct.unpack_from('<II', pak, 4)
    for i in range(n):
        e = pak[diro + i * 40:diro + (i + 1) * 40]
        cnt, off = struct.unpack_from('<II', e)
        yield (e[8:24].split(b'\0')[0].decode('latin1'), e[24:40].split(b'\0')[0].decode('latin1'),
               list(struct.unpack_from(f'<{cnt}I', pak, off)))

def world(pak):
    """the LEVEL record: counts, tables, the ground mesh, the scenery, the chunks"""
    if pak[1:3] != b'\xf0\x03': raise ValueError('not a PAK (type F0 v3)')
    items = next((it for name, cls, it in pak_directory(pak) if name == 'LEVEL' and not cls), None)
    if not items: raise ValueError('no LEVEL entry')
    rec = items[0]
    if pak[rec + 1] != 0x10: raise ValueError(f'LEVEL record type {pak[rec + 1]:#x}, expected 0x10')
    R = rec + 4
    counts = struct.unpack_from('<14H', pak, R)
    o, tables = R + 0x24, {}
    for name, ci, size in WORLD_TABLES:
        tables[name] = (o, counts[ci], size); o += counts[ci] * size
    tail = struct.unpack_from('<I', pak, R + 0x1C)[0]
    vo, nv, _ = tables['vertices']; to, nt, _ = tables['triangles']
    verts = [struct.unpack_from('<3h', pak, vo + 8 * i) for i in range(nv)]
    tris = [struct.unpack_from('<3H3h', pak, to + 16 * i) for i in range(nt)]
    used = sorted({v for t in tris for v in t[:3]})
    remap = {v: k for k, v in enumerate(used)}
    # the scenery: t2's objects, each a list of parts (vertex range, triangles then quads)
    so, ns, _ = tables['t2']
    s_used, s_polys, s_sizes, objects, bad_poly, bad_objects = {}, [], [], [], 0, []
    s_tex, s_flag, s_cols, s_cmd = [], [], [], []
    po, npal, _ = tables['t8']                          # corner colours: r, g, b, GPU command
    palette = [pak[po + 4 * i:po + 4 * i + 4] for i in range(npal)]
    for k in range(ns):
        off, idw, sxy, szr, cnt = struct.unpack_from('<5I', pak, so + 36 * k)
        nparts, flag, extra = (cnt >> 24) & 0xFF, (cnt >> 16) & 0xFF, (cnt >> 8) & 0xFF
        base = R + off + 16 * extra + 24 * flag         # 16-byte records, then 24-byte ones, then the part headers
        objects.append({'id': idw >> 16, 'sphere': list(struct.unpack_from('<4h', pak, so + 36 * k + 8)),
                        'parts': nparts, 'flags': flag, 'extra': extra})
        if base + 40 * nparts > len(pak):
            bad_objects.append({'index': k, 'id': idw >> 16, 'flags': flag, 'parts': nparts, 'why': 'part headers past the end'}); continue
        for p in range(nparts):
            poff, _, _, _, _, vb, pnv, _, ntri, nquad = struct.unpack_from('<10I', pak, base + 40 * p)
            if vb + pnv > nv or R + poff + 20 * (ntri + nquad) > len(pak):
                bad_objects.append({'index': k, 'id': idw >> 16, 'flags': flag, 'parts': nparts,
                                    'why': f'part {p}: vertices {vb}+{pnv}, polygons at {poff:#x}'}); break
            for r in range(ntri + nquad):
                b = pak[R + poff + 20 * r:R + poff + 20 * r + 4]
                quad = r >= ntri
                idx = [b[0], b[1], b[3], b[2]] if quad else [b[0], b[1], b[2]]   # quads in Z order -> outline
                if any(i >= pnv for i in idx): bad_poly += 1; continue
                s_polys += [s_used.setdefault(vb + i, len(s_used)) for i in idx]; s_sizes.append(len(idx))
                wa, wb = struct.unpack_from('<2I', pak, R + poff + 20 * r + 4)
                cols = [(wa >> 2) & 0xFFF, (wa >> 20) & 0xFFF, wb & 0xFFF] + ([(wb >> 20) & 0xFFF] if quad else [])
                if quad: cols = [cols[0], cols[1], cols[3], cols[2]]                  # same outline order as idx
                s_tex.append(((wb >> 12) & 0xFF) if quad else (wb >> 12) // 24)   # t7 entry / t6 entry
                s_flag.append(wa & 1)
                s_cmd.append(palette[cols[0]][3] if cols[0] < len(palette) else 0)    # GPU command: bit 1 = blended
                s_cols += [c for k in cols for c in palette[k][:3]] if all(k < len(palette) for k in cols) else [128] * (3 * len(cols))
    s_verts = [0] * (3 * len(s_used))
    for v, k in s_used.items(): s_verts[3 * k:3 * k + 3] = verts[v]
    co, nc, _ = tables['chunks']
    chunks = []
    for i in range(nc):
        off, _, cid, x, y, z, r, a, b, n3, n4 = struct.unpack_from('<I2H4h4H', pak, co + 24 * i)
        chunks.append({'id': cid, 'sphere': [x, y, z, r], 'shaded_triangles': n3, 'shaded_quads': n4})
    return {'record': f'{rec:#x}', 'version': pak[rec + 2], 'counts': list(counts),
            'tables': {k: {'offset': f'{v[0]:#x}', 'count': v[1], 'size': v[2]} for k, v in tables.items()},
            'checks': {'tables end at the record\'s tail pointer': (o - R == tail) if tail else
                           all(struct.unpack_from('<I', pak, so + 36 * k)[0] >= o - R for k in range(ns)),
                       'triangles index real vertices': all(v < nv for t in tris for v in t[:3]),
                       'scenery polygons index their part\'s vertices': bad_poly == 0,
                       'scenery objects read exactly': not bad_objects},
            'bad_objects': bad_objects,
            'mesh': {'vertices': [c for v in used for c in verts[v]],
                     'triangles': [remap[v] for t in tris for v in t[:3]],
                     'neighbours': [n for t in tris for n in t[3:]]},
            'scenery': {'vertices': s_verts, 'polygons': s_polys, 'sizes': s_sizes, 'objects': objects,
                        'textures': s_tex, 'flags': s_flag, 'colours': s_cols, 'commands': s_cmd},
            'texture_entries': [list(struct.unpack_from('<4I', pak, tables['t7'][0] + 16 * i)) for i in range(tables['t7'][1])],
            'triangle_uvs': [list(struct.unpack_from('<6I', pak, tables['t6'][0] + 24 * i)) for i in range(tables['t6'][1])],
            'chunks': chunks}


# ---- textures: the level's VRAM (LEVELn.C00-C03) and its texture entries (world table t7) ----
def vram_from(files):
    """each .C0n file: u32 how many there are, u16 x, y, w, h (VRAM halfwords), then the pixels"""
    vram, rects = bytearray(1024 * 512 * 2), []
    for name in sorted(n for n in files if n.upper()[-4:-1] == '.C0'):
        d = files[name]
        _, x, y, w, h = struct.unpack_from('<I4H', d, 0)
        if 12 + 2 * w * h != len(d) or x + w > 1024 or y + h > 512: raise ValueError(f'{name}: not one VRAM rectangle')
        for row in range(h):
            o = 2 * ((y + row) * 1024 + x); vram[o:o + 2 * w] = d[12 + 2 * w * row:12 + 2 * w * (row + 1)]
        rects.append((name, x, y, w, h))
    return vram, rects

def texel_reader(vram):
    """texel(tpage, clut, u, v) -> RGBA, as the GPU reads a texture page (4-bit, 8-bit or 15-bit)"""
    hw = lambda x, y: struct.unpack_from('<H', vram, 2 * ((y & 511) * 1024 + (x & 1023)))[0]
    def texel(tpage, clut, u, v):
        tx, ty, mode = (tpage & 15) * 64, ((tpage >> 4) & 1) * 256, (tpage >> 7) & 3
        cx, cy = (clut & 0x3F) * 16, (clut >> 6) & 0x1FF
        if mode == 0:   c = hw(cx + ((hw(tx + u // 4, ty + v) >> (4 * (u % 4))) & 15), cy)
        elif mode == 1: c = hw(cx + ((hw(tx + u // 2, ty + v) >> (8 * (u % 2))) & 255), cy)
        else:           c = hw(tx + u, ty + v)
        return bytes(((c & 31) << 3, ((c >> 5) & 31) << 3, ((c >> 10) & 31) << 3, 0 if c == 0 else 255))
    return texel

def png(width, height, rgba):
    rows = b''.join(b'\0' + rgba[4 * width * y:4 * width * (y + 1)] for y in range(height))
    chunk = lambda kind, data: struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))

def corner_uvs(wd):
    """each scenery corner's (texture page, colour table, u, v), the way the renderer picks them:
    quads from their t7 entry's near tile (flag set: corners 1 and 2 swap), triangles from their t6 entry"""
    sc, t7, t6 = wd['scenery'], wd['texture_entries'], wd['triangle_uvs']
    QUAD, WALL = [(0, 0), (63, 0), (63, 63), (0, 63)], [(0, 0), (0, 63), (63, 63), (63, 0)]   # outline order 0, 1, 3, 2
    out = []
    for n, tex, flag in zip(sc['sizes'], sc['textures'], sc['flags']):
        if n == 4 and tex < len(t7):
            w2, w3 = t7[tex][2], t7[tex][3]
            u0, v0 = w2 & 0xFF, (w2 >> 8) & 0xFF
            out.append([(w3 >> 16, w2 >> 16, u0 + du, v0 + dv) for du, dv in (WALL if flag else QUAD)])
        elif n == 3 and tex < len(t6):
            e = t6[tex]                                  # near half: words 3, 4, 5
            out.append([(e[4] >> 16, e[3] >> 16, w & 0xFF, (w >> 8) & 0xFF) for w in (e[3], e[4], e[5])])
        else:
            out.append(None)
    return out

def atlas(vram, wd, width=1024):
    """every texture page + colour table pair the scenery uses, cut to the texels it uses, packed in
    shelves into one image; each scenery corner gets its position in the image (pixel centres)"""
    texel, corners = texel_reader(vram), corner_uvs(wd)
    rects = {}
    for poly in corners:
        for tp, cl, u, v in poly or []:
            r = rects.setdefault((tp, cl), [u, v, u, v])
            r[0], r[1], r[2], r[3] = min(r[0], u), min(r[1], v), max(r[2], u), max(r[3], v)
    place, x, y, shelf = {}, 0, 0, 0                     # shelf packing, tallest first
    for key, (u0, v0, u1, v1) in sorted(rects.items(), key=lambda kv: -(kv[1][3] - kv[1][1])):
        w, h = u1 - u0 + 1, v1 - v0 + 1
        if x + w > width: x, y, shelf = 0, y + shelf, 0
        place[key] = (x, y); x += w; shelf = max(shelf, h)
    height = 1
    while height < y + shelf: height *= 2
    img = bytearray(4 * width * height)
    for key, (u0, v0, u1, v1) in rects.items():
        px, py = place[key]
        for v in range(v0, v1 + 1):
            row = b''.join(texel(key[0], key[1], u, v) for u in range(u0, u1 + 1))
            o = 4 * ((py + v - v0) * width + px); img[o:o + len(row)] = row
    uvs = []
    for poly, n in zip(corners, wd['scenery']['sizes']):
        for tp, cl, u, v in poly or []:
            px, py = place[(tp, cl)]; r = rects[(tp, cl)]
            uvs += [px + u - r[0] + 0.5, py + v - r[1] + 0.5]
        if poly is None: uvs += [-1, -1] * n               # no texture: the viewer draws colour only
    blend = [((tp >> 5) & 3) for tp in (poly[0][0] if poly else 0 for poly in corners)]
    return {'png': base64.b64encode(png(width, height, bytes(img))).decode(), 'width': width, 'height': height,
            'uvs': uvs, 'blend_modes': blend, 'textures': len(rects)}


def main(argv):
    if len(argv) < 2: sys.exit('usage: tp_lpf.py <disc folder> [json out folder]')
    disc, out = argv[1], (argv[2] if len(argv) > 2 else None)
    if out: os.makedirs(out, exist_ok=True)
    bad = 0
    for folder, _, files in sorted(os.walk(disc)):
        for inf_name in sorted(f for f in files if f.upper().endswith('.INF')):
            wad_path = os.path.join(folder, inf_name[:-4] + '.WAD')
            if not os.path.exists(wad_path): continue
            inf = open(os.path.join(folder, inf_name), 'rb').read()
            wad = None
            for name, off, size in inf_entries(inf):
                if not name.upper().endswith('.LPF'): continue
                if wad is None: wad = open(wad_path, 'rb').read()
                try:
                    r = parse(wad[off:off + size])
                except (ValueError, struct.error) as e:
                    print(f"{inf_name[:-4]:10s} {name:12s} FAILED: {e}"); bad += 1; continue
                ok = all(r['checks'].values())
                bad += not ok
                counts = {}
                for m in r['markers']: counts[m['name']] = counts.get(m['name'], 0) + 1
                drops = sum(len(m.get('contents', [])) for m in r['markers'])
                paths = sum(1 for m in r['markers'] if m.get('path'))
                print(f"{inf_name[:-4]:10s} {name:12s} {'ok    ' if ok else 'CHECK!'} {len(r['markers']):3d} markers "
                      + ', '.join(f"{v} {k}" for k, v in sorted(counts.items()))
                      + f"; {drops} drops in breakables, {paths} patrol paths, {len(r['triggers'])} triggers"
                      + ('' if ok else f"\n           {r['checks']}; D at {r['tables']['D']:#x}, E at {r['tables']['E']:#x}, file {r['tables']['size']:#x} bytes"))
                pak = next(((n, o, s) for n, o, s in inf_entries(inf) if n.upper().endswith('.PAK')), None)
                if pak:                                       # the level's world, from its PAK
                    try:
                        wd = world(wad[pak[1]:pak[1] + pak[2]])
                        wok = all(wd['checks'].values())
                        bad += not wok
                        print(f"{'':10s} {pak[0]:12s} {'ok    ' if wok else 'CHECK!'} world v{wd['version']}: "
                              f"{len(wd['mesh']['triangles']) // 3} ground triangles, {len(wd['mesh']['vertices']) // 3} of "
                              f"{wd['counts'][2]} vertices, {len(wd['scenery']['sizes'])} scenery polygons in "
                              f"{len(wd['scenery']['objects'])} objects, {len(wd['chunks'])} chunks" + ('' if wok else f"  {wd['checks']}"))
                        for b in wd['bad_objects'][:3]:
                            print(f"{'':23s} object {b['index']} id {b['id']:#x} flags {b['flags']} parts {b['parts']}: {b['why']}")
                        r['world'] = wd
                        files = {n: wad[o:o + s] for n, o, s in inf_entries(inf) if n.upper()[-4:-1] == '.C0'}
                        if files:
                            vram, rects = vram_from(files)
                            wd['atlas'] = atlas(vram, wd)
                            print(f"{'':10s} {'textures':12s} ok     {len(rects)} VRAM rectangles, "
                                  f"{wd['atlas']['textures']} textures ({len(wd['texture_entries'])} quad, {len(wd['triangle_uvs'])} triangle UV entries) "
                                  f"in a {wd['atlas']['width']}x{wd['atlas']['height']} atlas, {len(wd['atlas']['png']) * 3 // 4 // 1024} KB")
                    except Exception as e:                    # a variant we don't know: report it, keep going
                        bad += 1
                        print(f"{'':10s} {pak[0]:12s} world: {type(e).__name__}: {e}")
                if out:
                    r['level'] = inf_name[:-4]; r['file'] = name
                    json.dump(r, open(os.path.join(out, inf_name[:-4] + '.json'), 'w'), separators=(',', ':'))
    print(f"\n{'everything read exactly' if not bad else str(bad) + ' check(s) failed - see CHECK! above'}"
          + (f"; JSON in {out}" if out else ''))


if __name__ == '__main__':
    main(sys.argv)
