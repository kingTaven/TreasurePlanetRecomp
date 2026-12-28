# tp_crashlevel.py - a Crash 1 level (tools/crash/crash1_world.py, crash1_zones.py) built as a Treasure
# Planet world and laid over an attract demo's files (DEMO3 by default: the Montressor 2 demo, slot 4),
# reached through "Cortex Power 1" in the title screen's Warp picker and the in-game Level Select.
#   python tools\levels\tp_crashlevel.py <disc folder> S0000003.NSF --disc-image <the disc's .cue>
#          --like <a package's manifest.toml> --package <folder> [--host DEMO3] [--scale 0.3125] [--start X Y Z]
# This was the first way; tp_customlevel.py now builds a level with files of its own and uses the pieces here
# (the crates, the pickups, the start).
# --start: where the host's level puts Jim, when that is not its start point (point -1). The Montressor 2
# demo (DEMO3) starts him at 16742 12120 8992 (the debug overlay's Pos on arrival), not at point -1.
#
# Version 1 - geometry, collision, colours, start, crates and pickups; textures come next:
#   * placing: Crash's start lands on the host's start point (point -1), so the host's start, the
#     direction Jim faces (point -2) and its start camera stay valid. Crash's axes become Treasure
#     Planet's with crash1_world.to_tp() (x, z, y: one mirror, right-handed to left-handed), then the
#     level turns half a turn about the vertical (a rotation) so it runs the way Jim faces, and scales
#     by 5/16 - Crash's 400-unit crate becomes 125, the size of Treasure Planet's crate and Jim's
#     height value (0x800B429C). The floor under Crash's start lands 31 below the start point, as
#     Treasure Planet's own floors do.
#   * sections: in order from Crash's start along the level, as many as fit the host's world record
#     (the memory the host's own world used); the sky backdrop is left out.
#   * scenery: small objects (at most 8 parts) of small parts (at most 64 vertices and 64 polygons, as
#     the game's renderer expects - its own levels never exceed 99 and 108); every Crash polygon is a
#     triangle (GPU command 0x34) in its own vertex colours, quantised to the 4,096 the colour table
#     indexes (12 bits). Version 1 draws them all with one host texture under those colours.
#   * collision: every triangle; floors (more up than sideways) face up, walls are solid from both
#     sides (Crash draws scenery from both sides, so its windings say nothing).
#   * placements (tp_place.py, in the host's own layout): every Crash crate as the host's most common
#     crate, every fruit and gem as its most common pickup, at their own heights; the host's other
#     markers are left out, its triggers kept.
#
# Version 2 - at the game's own density (tp_decimate.py: quadric edge collapse of all the chosen
#   sections as one welded mesh, each triangle keeping its own corner colours):
#   * drawn: DETAIL of Crash's triangles. The renderer queues every polygon nearer than ~1,536 for
#     subdividing - 256 at most a frame, unchecked: past that the queue runs over the next one and the
#     scene comes out in shards and holes. Full detail queued up to ~900 near the start, the game's
#     own levels at most ~150.
#   * collision: COLLISION_DETAIL of them, welded. Every collision query walks a grid cell's whole
#     list (cells 1024 x 1024 x 2048): full detail listed a median 400 a cell (the game's own: 6) and
#     the game ran at 5 frames a second.
#   * triangles textured: a triangle's second word holds a byte offset (bits 12-31) to a 24-byte record
#     of t6 (UV triples, far then near) - not a quad's t7 index (bits 12-19), as version 1 wrote.
#
# Version 3 - solid where drawn: the collision is the drawn mesh's own triangles. Version 2's
#   separately simplified copy (6%) left the solid floor 36 units above the drawn one at the start
#   and no floor under drawn floor elsewhere, where Jim fell through. Floors face up. A wall is
#   solid on its drawn side alone when that side has floor at its foot and the other side has none
#   (two thirds of them: Crash's windings are mostly the side you see), otherwise on both, which
#   keeps the grid's lists shorter than all walls on both sides would.
#
# Version 4 - Crash's own textures (tp_crashtex.py): every triangle keeps the texture region and
#   corner UVs its Crash triangle had (the decimation keeps whole triangles and moves their corners,
#   so a texture stretches with its triangle), the regions re-packed as 4-bit images with their own
#   palettes into the VRAM the donor's scenery textures held. Triangles only, each with its own t6
#   record: the game's quads take fixed 32 x 32 and 64 x 64 squares, Crash's regions are smaller.
#   [source] textures = false goes back to the one borrowed texture.
#
# Version 4.2 - a floor to the void: Crash's levels are open around their walkways, and Crash draws
#   nothing there but its black background; the game shows its sky colour, so every pit read as a
#   hole torn in the level. A black plane VOID_DEPTH under the lowest scenery, VOID_TILE squares over
#   the level's extent, drawn only (not solid: falling still kills). [source] void = false leaves it out.
#
# Version 4.3 - fog palettes (tp_crashtex.py): each palette with the 16 fogged rows the renderer reads
#   for far polygons, faded toward [source] fog = [r, g, b] (black by default, as Crash's dark levels).
#
# Version 4.4 - lighter collision: the solid triangles merged wherever they lie in one plane inside a
#   straight outline (tp_decimate.exact: the same surface, about a quarter fewer triangles at full
#   detail), which lets a full-detail part (detail = 1.0) hold one more section.
import collections, math, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), 'crash'))
from tp_lpf import inf_entries
from tp_lpf_patch import find_level
import tp_crashtex, tp_decimate, tp_lpf, tp_package, tp_place, tp_points, tp_world
import crash1_world as CW, crash1_zones as CZ

SCALE = 5 / 16
START_ABOVE_FLOOR = 31
PART_VERTICES = PART_POLYGONS = 64   # the game's own levels stay under 99 and 108 (95% under ~40)
OBJECT_PARTS = 8                     # and under 11 parts an object - small objects the renderer can cull
CELL = 2048                          # objects as compact as the game's own (median radius ~1,500)
QUAD_COS = 0.866                     # two triangles facing within 30 degrees are drawn as one quad
DETAIL = 0.15                        # the fraction of Crash's triangles drawn, and solid (versions 2, 3)
WALL_REACH, WALL_STEP = 160, 64      # a wall's floor test: this far out from it, at most this above its foot
VOID_DEPTH, VOID_TILE = 1536, 1536   # the black floor to the void (version 4.2): this far under the scenery, these squares


def sub(a, b): return tuple(a[k] - b[k] for k in range(3))
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def norm(a): return math.sqrt(sum(c * c for c in a))


def solid_from_drawn(drawn):
    """the collision triangles (three corners each) for drawn triangles (version 3, above)"""
    def up(t):
        n = cross(sub(t[1], t[0]), sub(t[2], t[0])); l = norm(n)
        return (n[0] / l, n[1] / l, n[2] / l) if l else None
    def inside(x, y, t):
        s = lambda p, q: (x - q[0]) * (p[1] - q[1]) - (p[0] - q[0]) * (y - q[1])
        d = (s(t[0], t[1]), s(t[1], t[2]), s(t[2], t[0]))
        return not (min(d) < 0 < max(d))
    floors = collections.defaultdict(list)                  # 256-unit squares -> floor triangles over them
    for t in drawn:
        n = up(t)
        if n and n[2] > 0.5:
            for gx in range(int(min(c[0] for c in t)) // 256, int(max(c[0] for c in t)) // 256 + 1):
                for gy in range(int(min(c[1] for c in t)) // 256, int(max(c[1] for c in t)) // 256 + 1):
                    floors[(gx, gy)].append(t)
    def floor_at(x, y, top):
        return any(inside(x, y, f) and min(c[2] for c in f) <= top for f in floors.get((int(x) // 256, int(y) // 256), ()))
    out = []
    for t in drawn:
        n = up(t)
        if not n: continue                                  # degenerate: not solid
        A, B, C = t
        if abs(n[2]) > 0.5:                                 # a floor (or a ceiling): faces up
            out.append((A, B, C) if n[2] > 0 else (A, C, B))
            continue
        h = math.hypot(n[0], n[1])
        cx, cy, foot = sum(c[0] for c in t) / 3, sum(c[1] for c in t) / 3, min(c[2] for c in t) + WALL_STEP
        front = floor_at(cx + WALL_REACH * n[0] / h, cy + WALL_REACH * n[1] / h, foot)
        back = floor_at(cx - WALL_REACH * n[0] / h, cy - WALL_REACH * n[1] / h, foot)
        out.append((A, B, C))
        if back or not front: out.append((A, C, B))         # solid from both sides
    return out


def placer(crash_start, crash_floor, host_start, scale):
    """Crash world position -> Treasure Planet position (see the header)"""
    sx, sy, sz = crash_start
    hx, hy, hz = host_start
    def f(x, y, z):
        tx, ty, tz = CW.to_tp(x - sx, y - crash_floor, z - sz)
        return (round(hx - tx * scale), round(hy - ty * scale), round(hz - START_ABOVE_FLOOR + tz * scale))
    return f


def host_texture(m):
    """the host's most used texture on floors - version 1 draws everything with it - and the link
    bytes of one of its floor polygons (the test room's choice, tp_testroom.host_textures)"""
    import tp_testroom
    floor, wall, third, links = tp_testroom.host_textures(m)
    return floor, links


def build(m, S, order, place, tex, links, simplify=0, detail=DETAIL, tpages=None, void=True, fog=(0, 0, 0)):
    """the chosen sections into the world model m; -> (triangles, quads drawn, collision triangles,
    colours). Like the game's own levels: neighbouring triangles that face the same way drawn as
    one quad, and compact objects (cells of CELL units) the renderer can skip out of view.
    simplify: merge the drawn mesh's vertices on a grid this many units wide (vertex clustering),
    so fewer and larger polygons are drawn.
    detail: the fraction of Crash's triangles drawn - and solid, the same ones (versions 2 and 3).
    -> (triangles, quads, collision triangles, colours, density figures for the report)"""
    polys, tris = [], []                                   # drawn: (corner positions, colours); collision
    P, rgb, T, TX = [], [], [], []                         # every chosen section, as one mesh; TX its textures
    for name in order:
        s = S[name]
        Ps = [place(*p) for p in CW.world_positions(s)]
        for p in s['polygons']:
            if max(p['corners']) >= len(Ps): continue
            T.append(tuple(len(P) + v for v in p['corners']))
            t = CW.texture_of(s, p) if tpages else None
            TX.append(t if t and t[0] in tpages else None)
        P += Ps
        rgb += [tuple(v['rgb']) for v in s['vertices']]
    counts = [len(T), 0, 0]                                # Crash's triangles, drawn, solid
    if simplify:                                            # the drawn mesh: vertices merged on a grid
        cell, members = {}, collections.defaultdict(list)
        for i, p in enumerate(P):
            members[cell.setdefault(tuple(round(c / simplify) for c in p), len(cell))].append(i)
        idx = [0] * len(P)
        for c, ms in members.items():
            for i in ms: idx[i] = c
        P = [tuple(round(sum(P[i][k] for i in members[c]) / len(members[c])) for k in range(3)) for c in range(len(cell))]
        rgb = [tuple(round(sum(rgb[i][k] for i in members[c]) / len(members[c])) for k in range(3)) for c in range(len(cell))]
        seen, kept = set(), []
        for a, b, c in T:
            a, b, c = idx[a], idx[b], idx[c]
            if len({a, b, c}) < 3: continue                 # collapsed to a line or a point
            r = min((a, b, c), (b, c, a), (c, a, b))        # the same triangle (and winding) once
            if r not in seen: seen.add(r); kept.append(r)
        T = kept
    # drawn: the same shape in fewer triangles, all sections as one (where they meet stays closed);
    # colours belong to each triangle's corners, so a colour seam stays sharp
    if detail < 1:
        P, T, CC, src = tp_decimate.decimate(P, T, rgb, keep=detail, sources=True)
        TX = [TX[i] for i in src]
    else:
        CC = [[rgb[a], rgb[b], rgb[c]] for a, b, c in T]
    counts[1] = counts[2] = len(T)
    tris = solid_from_drawn(tp_decimate.exact([(P[a], P[b], P[c]) for a, b, c in T]))   # solid where drawn (version 3),
    #                                     merged where it lies in one plane: the same surface, fewer triangles (4.4)
    normals = []
    for a, b, c in T:
        n = cross(sub(P[b], P[a]), sub(P[c], P[a]))
        l = norm(n)
        normals.append(tuple(x / l for x in n) if l else None)
    edges = collections.defaultdict(list)
    for t, (a, b, c) in enumerate(T):
        if normals[t]:
            for x, y in ((a, b), (b, c), (c, a)): edges[frozenset((x, y))].append(t)
    col = lambda t, v: CC[t][T[t].index(v)]                 # triangle t's colour at its corner v
    alike = lambda c1, c2: all(abs(c1[k] - c2[k]) <= 24 for k in range(3))
    mate = [None] * len(T)
    for t, (a, b, c) in enumerate(T):                       # pairs across a shared edge, facing alike, coloured alike on it
        if tpages: break                                    # textured (version 4): every triangle its own
        if not normals[t] or mate[t] is not None: continue
        best = None
        for x, y in ((a, b), (b, c), (c, a)):
            for u in edges[frozenset((x, y))]:
                if u != t and mate[u] is None and alike(col(t, x), col(u, x)) and alike(col(t, y), col(u, y)):
                    d = sum(normals[t][k] * normals[u][k] for k in range(3))
                    if d > QUAD_COS and (best is None or d > best[0]): best = (d, u, (x, y))
        if best:
            _, u, (x, y) = best
            mate[t], mate[u] = u, t
            # the shared edge as the quad's diagonal (corners 1 and 2): the GPU draws (0,1,2) and
            # (1,2,3), exactly the two triangles; t's own winding first, which the game culls by
            rot = {(b, c): (a, b, c), (c, a): (b, c, a), (a, b): (c, a, b)}[(x, y)]
            d4 = next(v for v in T[u] if v not in (x, y))
            polys.append(([P[i] for i in rot] + [P[d4]], [col(t, i) for i in rot] + [col(u, d4)]))
    atlas = tp_crashtex.Atlas(fog) if tpages else None
    for t, (a, b, c) in enumerate(T):
        if normals[t] and mate[t] is None:
            polys.append(([P[a], P[b], P[c]], list(CC[t])) + ((tp_crashtex.triangle(atlas, tpages, TX[t]),) if atlas else ()))
            if atlas and tp_crashtex.two_sided(TX[t]):      # its back too (version 4.1)
                polys.append(([P[a], P[c], P[b]], [CC[t][0], CC[t][2], CC[t][1]], tp_crashtex.back(polys[-1][2])))
    if atlas and void:                                      # a black floor to the void (version 4.2)
        lo = [min(p[k] for p in P) for k in range(3)]; hi = [max(p[k] for p in P) for k in range(2)]
        z = max(0, lo[2] - VOID_DEPTH)
        black = [(0, 0, 0)] * 3
        for y0 in range(max(0, lo[1] - VOID_TILE), min(32767, hi[1] + VOID_TILE), VOID_TILE):
            for x0 in range(max(0, lo[0] - VOID_TILE), min(32767, hi[0] + VOID_TILE), VOID_TILE):
                x1, y1 = min(32767, x0 + VOID_TILE), min(32767, y0 + VOID_TILE)     # inside the world's range
                a, b, c, d = (x0, y0, z), (x1, y0, z), (x0, y1, z), (x1, y1, z)
                for tri in ((a, b, c), (b, d, c)):          # facing up, as the game's own floors
                    polys.append((list(tri), list(black), tp_crashtex.triangle(atlas, tpages, None)))
    if atlas: m['vram_edits'] = atlas.edits
    # colours: 5 bits a channel, or fewer while the table would pass 4,096 entries; a polygon's first
    # corner's entry carries its GPU command (0x34 textured gouraud triangle, 0x3C quad)
    for bits in (5, 4, 3, 2):
        q = lambda c, b=bits: tuple(min(255, (x >> (8 - b) << (8 - b)) + (1 << (7 - b))) for x in c)
        firsts = {(q(cs[0]), 0x34 if len(cs) == 3 else 0x3C) for _, cs, *_ in polys}
        others = {q(c) for _, cs, *_ in polys for c in cs[1:]} - {k for k, _ in firsts}
        if len(firsts) + len(others) <= 4096: break
    table, m['t8'] = {}, []
    def colour(rgb, cmd=None):
        k = q(rgb)
        key = (k, cmd) if cmd else ((k, 0x34) if (k, 0x34) in table else (k, 0x3C) if (k, 0x3C) in table else (k, 0x34))
        if key not in table: table[key] = len(m['t8']); m['t8'].append(bytes((*k, key[1])))
        return table[key]
    low16 = collections.Counter(ob['idw'] & 0xFFFF for ob in m['objects']).most_common(1)[0][0] if m['objects'] else 0
    def sphere(points):
        lo = [min(p[k] for p in points) for k in range(3)]; hi = [max(p[k] for p in points) for k in range(3)]
        c = [round((lo[k] + hi[k]) / 2) for k in range(3)]
        r = math.ceil(max(norm(sub(p, c)) for p in points)) + 8
        return struct.unpack('<2I', struct.pack('<4h', *c, min(r, 32767)))
    # triangles' texture: an offset (bits 12-31 of the second word) to a 24-byte record of the triangle
    # table t6 - UV triples, far then near - made from the floor texture's 16-byte quad record in t7,
    # so triangles show the same 32 x 32 texel square (near: 64 x 64) as the quads
    w0, w1, w2, w3 = struct.unpack('<4I', m['t7'][tex])
    toff = 24 * len(m['t6'])
    m['t6'] = list(m['t6']) + [struct.pack('<6I', w0, w1, (w0 + 0x1F00) & 0xFFFF, w2, w3, (w2 + 0x3F00) & 0xFFFF)]
    t6_at = {}                                                  # version 4: each triangle's own record
    def t6_offset(rec):
        if rec not in t6_at: t6_at[rec] = 24 * len(m['t6']); m['t6'].append(rec)
        return t6_at[rec]
    cells = collections.defaultdict(list)                       # compact objects, as the game's own
    for poly in polys:
        n = len(poly[0])
        cells[tuple(int(sum(p[k] for p in poly[0]) / n // CELL) for k in range(3))].append(poly)
    verts, objects = [], []
    ntri = nquad = 0
    for key in sorted(cells):
        parts, local, tri_recs, quad_recs = [], {}, bytearray(), bytearray()
        def flush():
            pts = sorted(local, key=local.get)
            parts.append({'w4': 0, 'w8': 0, 'sphere': sphere(pts), 'first_vertex': len(verts),
                          'vertex_count': len(pts), 'x1': (len(pts) + 2) // 3 * 3, 'triangles': len(tri_recs) // 20,
                          'quads': len(quad_recs) // 20, 'polygons': bytes(tri_recs + quad_recs)})
            verts.extend(struct.pack('<4h', *p, 0) for p in pts)
            local.clear(); tri_recs.clear(); quad_recs.clear()
        for corners, cols, *trec in cells[key]:
            new = [p for p in dict.fromkeys(corners) if p not in local]
            if len(local) + len(new) > PART_VERTICES or (len(tri_recs) + len(quad_recs)) // 20 >= PART_POLYGONS: flush()
            for p in corners: local.setdefault(p, len(local))
            ci = [colour(cols[0], 0x34 if len(corners) == 3 else 0x3C)] + [colour(c) for c in cols[1:]]
            if len(corners) == 3:
                tri_recs += bytes((*(local[p] for p in corners), 0)) + struct.pack(
                    '<2I', (ci[0] << 2) | (ci[1] << 20), ci[2] | ((t6_offset(trec[0]) if trec else toff) << 12)) + links
                ntri += 1
            else:
                quad_recs += bytes(local[p] for p in corners) + struct.pack(
                    '<2I', (ci[0] << 2) | (ci[1] << 20), ci[2] | (tex << 12) | (ci[3] << 20)) + links
                nquad += 1
        if local: flush()
        for j in range(0, len(parts), OBJECT_PARTS):
            group = parts[j:j + OBJECT_PARTS]
            allpts = [struct.unpack_from('<3h', verts[p['first_vertex'] + i]) for p in group for i in range(p['vertex_count'])]
            objects.append({'idw': ((0x0101 + len(objects)) << 16) | low16, 'sphere': sphere(allpts), 'cw_low': 0,
                            'slots': bytes(16), 'n16': 0, 'n24': 0, 'prefix': b'', 'parts': group})
    # collision: the scenery's own vertices (positions shared), planes (normals to 1/256, nearly equal
    # slopes share one), edge neighbours, grid (cells 1024 x 1024 x 2048, triangles listed 128 beyond)
    cindex, planes = {}, {}
    for gi, v in enumerate(verts):
        cindex.setdefault(struct.unpack_from('<3h', v), gi)
    nscenery, nextra = len(verts), 0
    m['t5'], m['t9'] = [], []
    out = []
    for corners in tris:
        n = cross(sub(corners[1], corners[0]), sub(corners[2], corners[0]))
        l = norm(n)
        n4096 = tuple(round(n[i] / l * 256) * 16 for i in range(3))
        vi = []
        for c in corners:
            if c not in cindex: cindex[c] = nscenery + nextra; nextra += 1
            vi.append(cindex[c])
        if len(set(vi)) < 3: continue
        if n4096 not in planes: planes[n4096] = len(m['t5']); m['t5'].append(struct.pack('<4h', *n4096, 0))
        out.append((vi, planes[n4096], corners))
    edges = collections.defaultdict(list)
    for i, (vi, _, _) in enumerate(out):
        for k in range(3): edges[frozenset((vi[k], vi[(k + 1) % 3]))].append(i)
    m['triangles'], grid = [], {}
    for i, (vi, pl, corners) in enumerate(out):
        nb = []
        for k in range(3):
            share = [j for j in edges[frozenset((vi[k], vi[(k + 1) % 3]))] if j != i]
            nb.append(share[0] if len(share) == 1 else -1)
        m['triangles'].append(struct.pack('<4H3hH', *vi, pl, *nb, 0xFFFF))
        lo = [min(c[k] for c in corners) - 128 for k in range(3)]; hi = [max(c[k] for c in corners) + 128 for k in range(3)]
        for gz in range(max(0, lo[2] // 2048), min(7, hi[2] // 2048) + 1):
            for gy in range(max(0, lo[1] // 1024), min(31, hi[1] // 1024) + 1):
                for gx in range(max(0, lo[0] // 1024), min(31, hi[0] // 1024) + 1):
                    grid.setdefault(gx + 32 * gy + 1024 * gz, []).append(i)
    extra = sorted((g, c) for c, g in cindex.items() if g >= nscenery)
    if nscenery + len(extra) > 0xFFFF: raise ValueError('more vertices than the collision indexes reach')
    m['vertices'] = verts + [struct.pack('<4h', *c, 0) for g, c in extra]
    m['objects'], m['grid'] = objects, grid
    tp_world.link_neighbours(m)                                 # each polygon's edge neighbours (near-camera splitting)
    m['chunks'], m['t1'], m['t10'], m['t11'], m['t12'], m['_t12_order'] = [], [], [], [], [], []
    return ntri, nquad, len(out), len(m['t8']), density(polys, grid, counts)


def density(polys, grid, counts):
    """how busy the world is where it matters to the game, for the report: collision triangles listed in
    a grid cell (the game's own levels: median 6, max 88), and the polygons the renderer would queue in
    a view from the floor - in front, nearer than 1,536, in a ~100-degree cone (its queue holds 256; the
    game's own levels: 66 in 90% of views, ~156 in the busiest)"""
    lens = sorted(len(v) for v in grid.values()) or [0]
    C = [tuple(sum(p[k] for p in cs) / len(cs) for k in range(3)) for cs, *_ in polys]
    floors = [C[i] for i, (cs, *_) in enumerate(polys)
              if (lambda n: n[2] > 0.9 * (norm(n) or 1))(cross(sub(cs[1], cs[0]), sub(cs[2], cs[0])))]
    views = []
    for f in floors[::max(1, len(floors) // 120)]:
        for dx, dy in ((1, 0), (0, 1), (-1, 0), (0, -1)):
            cam = (f[0] - 330 * dx, f[1] - 330 * dy, f[2] + 330)
            fw = (330 * dx, 330 * dy, -180); l = norm(fw); fw = (fw[0] / l, fw[1] / l, fw[2] / l)
            n = 0
            for c in C:
                d = (c[0] - cam[0], c[1] - cam[1], c[2] - cam[2])
                dep = d[0] * fw[0] + d[1] * fw[1] + d[2] * fw[2]
                if 0 < dep < 1536 and norm((d[0] - dep * fw[0], d[1] - dep * fw[1], d[2] - dep * fw[2])) < dep * 1.2 + 200: n += 1
            views.append(n)
    views.sort()
    return {'cell_median': lens[len(lens) // 2], 'cell_max': lens[-1], 'crash': counts[0], 'drawn': counts[1], 'solid': counts[2],
            'view90': views[int(0.9 * (len(views) - 1))] if views else 0, 'view_max': views[-1] if views else 0}


def density_text(d):
    return (f"drawn {d['drawn']} of Crash's {d['crash']} triangles, solid {d['solid']}; collision a grid cell: median "
            f"{d['cell_median']}, max {d['cell_max']} (the game's own: 6, 88); near polygons a view: {d['view90']} in 90%, "
            f"{d['view_max']} the busiest (the renderer queues 256; the game's own: 66, 156)")


CRATES = {2: (160, 170)}                 # the game's own crates by kind: how wide and high the model is


def placements(lpf, ents, place, extent, crate=0):
    """every Crash crate inside the built sections' extent (x0, y0, x1, y1) as the host's most common
    crate and every fruit and gem there as its most common pickup (a host marker moved whole, contents
    with it), at its own height. crate: how wide and high to make the crates, 0: as the host has them.
    The game draws one by its facing and its height (4096 = 1) as they stand in the marker, so shorter
    ones make it smaller; the plugin makes its body fit (tp_scene.c)"""
    model, parsed = tp_place.read(lpf), tp_lpf.parse(lpf)['markers']
    common = lambda t: collections.Counter(mk['kind'] for mk in parsed if mk['type'] == t).most_common(1)
    picks = {}
    for t in (4, 3):
        c = common(t)
        if c: picks[t] = next(k for k, mk in enumerate(parsed) if mk['type'] == t and mk['kind'] == c[0][0])
    out, report = [], collections.Counter()
    for e in ents:
        t = {34: 4, 3: 3, 58: 3}.get(e['type'])
        if t not in picks: continue
        k = picks[t]; mk = parsed[k]; raw = bytearray(model['markers'][k]['raw'])
        x, y, z = e['points'][0]
        target = place(x, y, z)
        if not (extent[0] <= target[0] <= extent[2] and extent[1] <= target[1] <= extent[3]): continue
        dx, dy, dz = (target[i] - mk['pos'][i] for i in range(3))
        for p in model['markers'][k]['spots']:
            px, py, pz = struct.unpack_from('<3h', raw, p)
            struct.pack_into('<3h', raw, p, px + dx, py + dy, pz + dz)
        if t == 4 and crate and mk['kind'] in CRATES:
            wide, high = CRATES[mk['kind']]
            struct.pack_into('<2h', raw, 0x08, round(4096 * crate / wide), 0)
            struct.pack_into('<h', raw, 0x14, round(4096 * crate / high))
        out.append(dict(model['markers'][k], raw=bytes(raw)))
        report[{4: 'crates', 3: 'pickups'}[t]] += 1
    model['markers'] = out
    return tp_place.write(model), report


def main(argv):
    a, opt, i = argv[1:], {'host': 'DEMO3', 'scale': str(SCALE)}, 2
    if len(a) < 2: sys.exit('usage: tp_crashlevel.py <disc folder> <Crash level .NSF> --disc-image <cue|bin> --like <manifest.toml> '
                            '--package <folder> [--host DEMO3] [--scale 0.3125] [--start X Y Z]')
    disc, nsf = a[0], a[1]
    while i < len(a):
        if a[i] in ('--disc-image', '--like', '--package', '--host', '--feature', '--scale'): opt[a[i][2:]] = a[i + 1]; i += 2
        elif a[i] == '--start': opt['start'] = tuple(int(v) for v in a[i + 1:i + 4]); i += 4
        else: sys.exit(f'unknown option {a[i]}')
    for k in ('disc-image', 'like', 'package'):
        if k not in opt: sys.exit(f'need --{k}')
    scale, host = float(opt['scale']), opt['host'].upper()
    # the Crash level
    entries, tpages = CW.level_from_files(nsf)
    S = {n: s for n, s in CW.sections(entries).items() if not s['backdrop']}
    ents = [e for z in CZ.zones(entries).values() for e in z['entities']]
    start = next((e['points'][0] for e in ents if e['type'] == 0), None)
    if start is None: sys.exit('the Crash level has no start (no entity of type 0)')
    below = CZ.floor_finder(CW.sections(entries))
    floor = below(*start)
    if floor is None: sys.exit('no scenery under Crash\'s start')
    order = sorted(S, key=lambda n: -S[n]['trans'][2])       # from the start (high z) along the level
    # the host
    inf_path, wad_path, wad_rel = find_level(disc, host)
    inf, wad = open(inf_path, 'rb').read(), open(wad_path, 'rb').read()
    files = list(inf_entries(inf))
    pname, poff, psize = next(e for e in files if e[0].upper().endswith('.PAK'))
    lname, loff, lsize = next(e for e in files if e[0].upper().endswith('.LPF'))
    pak = wad[poff:poff + psize]
    at, rec = tp_world.world_record(pak)
    pts = {q['id']: q['pos'] for q in tp_points.read_points(tp_points.points_record(pak))['points']}
    if 'start' in opt: jim = opt['start']
    elif -1 in pts: jim = tuple(pts[-1])
    else: sys.exit(f'{host} has no start point (point -1); give --start')
    print(f'Jim arrives at {jim}' + (' (--start)' if 'start' in opt else f' ({host}\'s start point, point -1)'))
    place = placer(start, floor, jim, scale)
    # as many sections as fit the host's world record
    chosen, built = [], None
    for n in order:
        m = tp_world.read(rec)
        tex, links = host_texture(m)
        try:
            stats = build(m, S, chosen + [n], place, tex, links)
            new_rec = tp_world.write(m)
        except (ValueError, struct.error) as e:
            print(f'{n}: stops here ({e})'); break
        if len(new_rec) > len(rec): break
        chosen.append(n); built = (m, new_rec, stats)
    if not built: sys.exit('not even the first section fits the host\'s world record')
    m, new_rec, (ntri, nquad, solid, ncol, dens) = built
    V = [struct.unpack_from('<3h', v) for v in m['vertices']]
    if min(v[0] for v in V) < 0 or min(v[1] for v in V) < 0 or max(v[0] for v in V) > 32767 or max(v[1] for v in V) > 32767 \
            or min(v[2] for v in V) < 0 or max(v[2] for v in V) > 16383:
        sys.exit('the level leaves the world\'s range at this scale - try a smaller --scale')
    extent = (min(v[0] for v in V), min(v[1] for v in V), max(v[0] for v in V), max(v[1] for v in V))
    new_lpf, placed = placements(wad[loff:loff + lsize], ents, place, extent)
    new_pak = tp_world.pak_with_world(pak, new_rec)
    inf1, wad1 = tp_world.wad_with_file(inf, wad, pname, new_pak)
    new_inf, new_wad = tp_world.wad_with_file(inf1, wad1, lname, new_lpf)
    new_wad = tp_package.fit(wad, new_wad, inf, new_inf)
    print(f'{host}: {os.path.basename(nsf)} sections {", ".join(chosen)} at scale {scale:g}: {nquad} quads + {ntri} triangles in {len(m["objects"])} objects, '
          f'{solid} collision triangles, {ncol} colours, {len(m["vertices"])} vertices; world {len(rec)} -> {len(new_rec)} bytes')
    print(f'placements: {placed["crates"]} crates, {placed["pickups"]} pickups; Crash\'s start {start} -> Jim\'s arrival {jim}')
    print(density_text(dens))
    tp_package.write(disc, host, wad_rel, wad, new_wad, inf, new_inf, opt.get('feature', 'cortex-power-1'), 'Cortex Power 1',
                     f'Crash 1 level {os.path.basename(nsf)} built by tools/levels/tp_crashlevel.py over the {host} attract '
                     'demo: pick "Cortex Power 1" in the title Warp or Level Select.', opt['disc-image'], opt['like'], opt['package'])


if __name__ == '__main__':
    main(sys.argv)
