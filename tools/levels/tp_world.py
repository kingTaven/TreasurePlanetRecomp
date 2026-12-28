# tp_world.py - read a level's world record (the LEVEL entry of LEVELn.PAK) into a model and
# write one back, laying out every block and computing every offset itself. The check rebuilds
# each level's record from its model and compares it byte for byte with the original:
#   python tools\levels\tp_world.py <disc folder>
#
# Layout written (the order the game's own files use): tag word; 14 u16 counts; u32 offset of
# the tail (0 = no grid); u32 Y (kept); the 13 tables; the collision grid and its lists (in
# cell order, padded to 4 bytes); every chunk's display list; each scenery object's prefix
# records and part headers, followed by its parts' polygons; t12's blocks. Offsets are from
# R = the record + 4. Kept as raw bytes, because their meaning is not mapped yet: t1, t12's
# blocks, the objects' 16- and 24-byte prefix records, and - kept, though now mapped (EDGES, below;
# link_neighbours fills them for a built world) - the last 8 bytes of each polygon. Chunk
# polygons are kept as vertex numbers and colours; their GPU packets are built here.
import collections, struct, sys, os

TABLES = [('chunks', 0, 24), ('t1', 13, 24), ('t2', 1, 36), ('vertices', 2, 8), ('triangles', 3, 16),
          ('t5', 4, 8), ('t6', 5, 24), ('t7', 6, 16), ('t8', 7, 4), ('t9', 8, 8), ('t10', 9, 4),
          ('t11', 10, 4), ('t12', 11, 32)]
RAW_TABLES = ('t1', 'vertices', 'triangles', 't5', 't6', 't7', 't8', 't9', 't10', 't11')


def read(rec_bytes):
    """the record (starting at its tag word) -> model"""
    d, R = rec_bytes, 4
    counts = list(struct.unpack_from('<14H', d, R))
    tail, y_word = struct.unpack_from('<2I', d, R + 0x1C)
    m = {'tag': d[:4], 'y_word': y_word, 'counts_m': counts[12]}
    o, tab = R + 0x24, {}
    for name, ci, size in TABLES:
        tab[name] = [d[o + size * i:o + size * (i + 1)] for i in range(counts[ci])]
        o += size * counts[ci]
    for name in RAW_TABLES: m[name] = tab[name]
    # the grid: per cell, its list of ground triangles
    if tail:
        X = R + tail
        grid = struct.unpack_from('<8192H', d, X)
        L, cells, runs = X + 0x4000, {}, {}
        for cell, start in enumerate(grid):
            if start == 0xFFFF: continue
            if start not in runs:
                i, run = start, []
                while True:
                    t = struct.unpack_from('<H', d, L + 2 * i)[0]
                    if t == 0xFFFF: break
                    run.append(t); i += 1
                runs[start] = run
            cells[cell] = runs[start]                      # one list, the same object, where cells share it
        m['grid'] = cells
    else:
        m['grid'] = None
    # chunks: header fields + polygons (vertex numbers, packet colours)
    m['chunks'] = []
    for e in tab['chunks']:
        off, unk, cid, x, y, z, r, first, count, n3, n4 = struct.unpack_from('<I2H4h4H', e)
        p, polys = R + off, []
        for kind, n, size in (('tri', n3, 60), ('quad', n4, 76)):
            for _ in range(n):
                item = d[p:p + size]; p += size
                corners = 3 if kind == 'tri' else 4
                words = struct.unpack_from(f'<{2 * corners + 1}I', item, 4)
                polys.append({'kind': kind, 'verts': list(item[:corners]),
                              'colours': [words[1 + 2 * k] & 0xFFFFFF for k in range(corners)]})
                if chunk_item(polys[-1]) != item: raise ValueError(f'chunk polygon at {p - size:#x} is not a plain G3/G4 packet pair')
        m['chunks'].append({'unk': unk, 'id': cid, 'sphere': (x, y, z, r), 'first': first, 'count': count, 'polys': polys})
    # scenery objects: entry fields, prefix records, parts, polygons
    m['objects'] = []
    for e in tab['t2']:
        off, idw, sxy, szr, cw = struct.unpack_from('<5I', e)
        slots = e[20:36]
        nparts, n24, n16 = (cw >> 24) & 0xFF, (cw >> 16) & 0xFF, (cw >> 8) & 0xFF
        prefix = d[R + off:R + off + 16 * n16 + 24 * n24]
        hb, parts = R + off + len(prefix), []
        for k in range(nparts):
            h = d[hb + 40 * k:hb + 40 * (k + 1)]
            poff, w4, w8, s1, s2, vb, nv, x1, ntri, nquad = struct.unpack_from('<10I', h)
            parts.append({'w4': w4, 'w8': w8, 'sphere': (s1, s2), 'first_vertex': vb, 'vertex_count': nv, 'x1': x1,
                          'triangles': ntri, 'quads': nquad, 'polygons': d[R + poff:R + poff + 20 * (ntri + nquad)]})
        m['objects'].append({'idw': idw, 'sphere': (sxy, szr), 'cw_low': cw & 0xFF, 'slots': slots,
                             'n16': n16, 'n24': n24, 'prefix': prefix, 'parts': parts})
    # t12: five words, three blocks (their sizes: up to the next block, which the layout makes exact)
    entries = [struct.unpack_from('<8I', e) for e in tab['t12']]
    offs = sorted({R + o for e in entries for o in e[5:8]})
    end = len(d)
    size_of = {a: (offs[i + 1] if i + 1 < len(offs) else end) - a for i, a in enumerate(offs)}
    m['t12'] = [{'words': e[:5], 'blocks': [d[R + o:R + o + size_of[R + o]] for o in e[5:8]]} for e in entries]
    m['_t12_order'] = [(j, k) for a in offs for j, e in enumerate(entries) for k in range(3) if R + e[5 + k] == a][:len(offs)]
    return m


# a polygon record's last 8 bytes: the world-order numbers of the polygons across its edges, 13 bits
# each (bits 0-12 and 13-25 of two words), 8191 for none - edges in this order, each as the polygon's
# own winding runs it (a triangle's fourth number is 0). Where several polygons share an edge, the one
# running it the other way - the same surface, continued - is the neighbour, as in the game's own.
# The renderer splits polygons near the camera (0x800634E0) and reads, through these, whether each
# neighbour was split too, so a shared edge is split alike and never cracks. Polygons
# are numbered object by object, part by part, triangles before quads, at most MAX_POLYGONS (one
# state byte each in an 8 KB array the renderer resets every frame; 8191 is its "none" byte).
EDGES = {3: ((0, 1), (1, 2), (2, 0)), 4: ((0, 1), (1, 3), (3, 2), (2, 0))}
MAX_POLYGONS = 8190


def link_neighbours(m):
    """fill every scenery polygon's last 8 bytes from the geometry (the game's own levels hold exactly
    this for 97-99% of their polygons); a world built here needs it before it is written"""
    V = [struct.unpack_from('<3h', v) for v in m['vertices']]
    order = []
    for ob in m['objects']:
        for p in ob['parts']:
            d, vb = p['polygons'], p['first_vertex']
            for r in range(p['triangles'] + p['quads']):
                order.append([V[vb + d[20 * r + k]] for k in range(3 if r < p['triangles'] else 4)])
    if len(order) > MAX_POLYGONS:
        raise ValueError(f'{len(order)} polygons: the renderer numbers at most {MAX_POLYGONS}')
    runs = collections.defaultdict(list)                     # (from, to) -> the polygons whose edge runs so
    for g, cs in enumerate(order):
        for a, b in EDGES[len(cs)]: runs[(cs[a], cs[b])].append(g)
    g = 0
    for ob in m['objects']:
        for p in ob['parts']:
            d = bytearray(p['polygons'])
            for r in range(p['triangles'] + p['quads']):
                cs = order[g]
                n = [next((u for u in runs[(cs[b], cs[a])] if u != g), next((u for u in runs[(cs[a], cs[b])] if u != g), 8191))
                     for a, b in EDGES[len(cs)]] + [0]
                struct.pack_into('<2I', d, 20 * r + 12, n[0] | n[1] << 13, n[2] | n[3] << 13)
                g += 1
            p['polygons'] = bytes(d)
    return len(order)


def chunk_item(poly):
    """a chunk polygon: 4 bytes of vertex numbers (from the chunk's first vertex), then its GPU packet
    twice, one per screen buffer: a length tag, then for each corner its colour (the first with the
    command, 0x30 gouraud triangle / 0x38 gouraud quad) and a screen position the game fills in"""
    tri = poly['kind'] == 'tri'
    words = [(6 if tri else 8) << 24]
    for k, c in enumerate(poly['colours']):
        words += [c | ((0x30 if tri else 0x38) << 24 if k == 0 else 0), 0]
    packet = struct.pack(f'<{len(words)}I', *words)
    return bytes(poly['verts'] + [0] * (4 - len(poly['verts']))) + packet * 2


def write(m):
    """model -> record bytes; every offset computed here"""
    counts = [len(m['chunks']), len(m['objects']), len(m['vertices']), len(m['triangles']), len(m['t5']),
              len(m['t6']), len(m['t7']), len(m['t8']), len(m['t9']), len(m['t10']), len(m['t11']),
              len(m['t12']), m['counts_m'], len(m['t1'])]
    R = 4
    tables_at = R + 0x24
    sizes = dict((n, s) for n, _, s in TABLES)
    order = [n for n, _, _ in TABLES]
    tab_len = {'chunks': 24 * counts[0], 't1': 24 * counts[13], 't2': 36 * counts[1], 't12': 32 * counts[11]}
    for n in RAW_TABLES: tab_len[n] = sizes[n] * len(m[n])
    tail_start = tables_at + sum(tab_len[n] for n in order)
    out = bytearray(tail_start)
    blocks = bytearray()                                   # everything after the tables
    # grid + lists
    if m['grid'] is not None:
        grid, lists, at = [0xFFFF] * 8192, [], {}
        for cell in sorted(m['grid']):
            run = m['grid'][cell]
            if id(run) not in at: at[id(run)] = len(lists); lists += run + [0xFFFF]
            grid[cell] = at[id(run)]
        blocks += struct.pack('<8192H', *grid) + struct.pack(f'<{len(lists)}H', *lists)
        while len(blocks) % 4: blocks += b'\0'
        tail = tail_start - R
    else:
        tail = 0
    here = lambda: tail_start + len(blocks) - R           # offset (from R) of the next block
    # chunks
    chunk_entries = []
    for c in m['chunks']:
        off = here()
        n3 = n4 = 0
        for p in c['polys']:
            blocks += chunk_item(p)
            if p['kind'] == 'tri': n3 += 1
            else: n4 += 1
        x, y, z, r = c['sphere']
        chunk_entries.append(struct.pack('<I2H4h4H', off, c['unk'], c['id'], x, y, z, r, c['first'], c['count'], n3, n4))
    # objects
    obj_entries = []
    for ob in m['objects']:
        off = here()
        blocks += ob['prefix']
        headers_at = len(blocks)
        blocks += b'\0' * (40 * len(ob['parts']))
        for k, p in enumerate(ob['parts']):
            poff = here()
            blocks += p['polygons']
            s1, s2 = p['sphere']
            struct.pack_into('<10I', blocks, headers_at + 40 * k, poff, p['w4'], p['w8'], s1, s2, p['first_vertex'],
                             p['vertex_count'], p['x1'], p['triangles'], p['quads'])
        cw = (len(ob['parts']) << 24) | (ob['n24'] << 16) | (ob['n16'] << 8) | ob['cw_low']
        sxy, szr = ob['sphere']
        obj_entries.append(struct.pack('<5I', off, ob['idw'], sxy, szr, cw) + ob['slots'])
    # t12 blocks, in the order the original laid them out
    block_off = {}
    for j, k in m['_t12_order']:
        block_off[(j, k)] = here(); blocks += m['t12'][j]['blocks'][k]
    t12_entries = [struct.pack('<8I', *e['words'], *(block_off[(j, k)] for k in range(3))) for j, e in enumerate(m['t12'])]
    # header and tables
    struct.pack_into('<4s14H2I', out, 0, m['tag'], *counts, tail, m['y_word'])
    tables = {'chunks': chunk_entries, 't2': obj_entries, 't12': t12_entries}
    o = tables_at
    for n in order:
        for e in (tables[n] if n in tables else m[n]):
            out[o:o + len(e)] = e; o += len(e)
    return bytes(out) + bytes(blocks)


def world_record(pak):
    """(offset, bytes) of the LEVEL record in a PAK; it runs to the next item"""
    n, diro = struct.unpack_from('<II', pak, 4)
    items, level = set(), None
    for i in range(n):
        e = pak[diro + 40 * i:diro + 40 * (i + 1)]
        cnt, off = struct.unpack_from('<II', e)
        its = struct.unpack_from(f'<{cnt}I', pak, off)
        items.update(x for x in its if x)
        if e[8:24].split(b'\0')[0] == b'LEVEL' and not e[24:40].split(b'\0')[0]: level = its[0]
    if level is None: raise ValueError('no LEVEL entry')
    end = min([x for x in items if x > level] + [diro])
    return level, pak[level:end]


def pak_with_world(pak, new_record):
    """the PAK with its world record replaced: items after it, the directory and its offset pool
    move by the size difference (every nonzero word after the directory is an item offset - the
    game's loader relocates them all - and none points inside the world record)"""
    at, old = world_record(pak)
    delta, end = len(new_record) - len(old), at + len(old)
    word, n, diro = struct.unpack_from('<3I', pak, 0)
    out = bytearray(pak[:at] + new_record + pak[end:])
    struct.pack_into('<I', out, 8, diro + delta)
    nd = diro + delta
    for i in range(n):                                     # directory: each entry's list offset
        cnt, off = struct.unpack_from('<II', out, nd + 40 * i)
        struct.pack_into('<I', out, nd + 40 * i + 4, off + delta)
    for o in range(nd + 40 * n, len(out), 4):             # the pool: item offsets
        x = struct.unpack_from('<I', out, o)[0]
        if x >= end: struct.pack_into('<I', out, o, x + delta)
        elif at < x < end: raise ValueError(f'an offset points inside the world record ({x:#x})')
    return bytes(out)


def wad_with_file(inf, wad, name, data):
    """(new INF, new WAD) with one file replaced, or added at the end: files keep their INF order, each
    starting on a 2048-byte sector and padded with zeros, so every later file moves"""
    entries = []
    for i in range(len(inf) // 24):
        sec, size = struct.unpack_from('<II', inf, 24 * i)
        fname = inf[24 * i + 8:24 * i + 24]
        body = data if fname.split(b'\0')[0].decode('latin1').upper() == name.upper() else wad[sec * 2048:sec * 2048 + size]
        entries.append((fname, body))
    if not any(body is data for _, body in entries): entries.append((name.encode('latin1').ljust(16, b'\0'), data))
    new_inf, new_wad = bytearray(), bytearray()
    for fname, body in entries:
        new_inf += struct.pack('<II', len(new_wad) // 2048, len(body)) + fname
        new_wad += body + bytes(-len(body) % 2048)
    return bytes(new_inf) + inf[len(inf) // 24 * 24:], bytes(new_wad)


def main(argv):
    if len(argv) < 2: sys.exit('usage: tp_world.py <disc folder>')
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from tp_lpf import inf_entries
    bad = 0
    for folder, _, files in sorted(os.walk(argv[1])):
        for inf_name in sorted(f for f in files if f.upper().endswith('.INF')):
            wad_path = os.path.join(folder, inf_name[:-4] + '.WAD')
            if not os.path.exists(wad_path): continue
            inf = open(os.path.join(folder, inf_name), 'rb').read()
            pak = next(((n, o, s) for n, o, s in inf_entries(inf) if n.upper().endswith('.PAK')), None)
            if not pak: continue
            wad = open(wad_path, 'rb').read()
            try:
                at, rec = world_record(wad[pak[1]:pak[1] + pak[2]])
            except (ValueError, struct.error) as e:
                print(f"{inf_name[:-4]:10s} {pak[0]:12s} no world ({e})"); continue
            try:
                m = read(rec)
                new = write(m)
                same = new == rec
                bad += not same
                where = next((i for i in range(min(len(new), len(rec))) if new[i] != rec[i]), min(len(new), len(rec)))
                print(f"{inf_name[:-4]:10s} {pak[0]:12s} {'identical' if same else 'DIFFERS'}  {len(rec):7d} bytes rebuilt"
                      f" from the model: {len(m['objects'])} objects, {len(m['chunks'])} chunks, "
                      f"{len(m['grid'] or {})} grid cells" + ('' if same else f"; first difference at +{where:#x} (rebuilt {len(new)} bytes)"))
            except Exception as e:
                bad += 1
                print(f"{inf_name[:-4]:10s} {pak[0]:12s} FAILED: {type(e).__name__}: {e}")
    print(f"\n{'every world rebuilt byte for byte' if not bad else str(bad) + ' world(s) differ - see above'}")


if __name__ == '__main__':
    main(sys.argv)
