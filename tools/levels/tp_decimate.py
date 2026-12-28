# tp_decimate.py - fewer triangles for the same shape: quadric error edge collapse (Garland and
# Heckbert). Each vertex carries the sum of its triangles' planes; collapsing an edge costs how far
# the merged vertex would sit from those planes, so flat stretches go first and creases, corners and
# silhouettes stay. Open borders (edges of one triangle) carry extra planes, so outlines hold their
# place. A collapse that would flip or crush a neighbouring triangle, or pinch the surface, is skipped.
#
# Vertices at one position are welded first, so the whole mesh simplifies as one - pieces that meet
# (two sections, two sides of a colour seam) cannot drift apart into cracks. Colours belong to the
# triangles' corners, not to the vertices: a triangle keeps the colours it had when a corner moves,
# so a colour seam (Crash draws one with two vertices at one place) stays sharp. Afterwards, at each
# vertex, corner colours within SMOOTH of each other (one smoothly lit surface) become their average,
# so lighting stays smooth across the larger triangles; colours further apart (a seam) stay apart.
#
#   P2, T2, CC2 = decimate(P, T, C, keep=0.15)     P: positions, T: triangles, C: vertex colours
#     -> positions, triangles, and each triangle's three corner colours; keep: the fraction left
#   max_cost: stop once the cheapest collapse would cost more - near zero (EXACT) merges only what
#     lies in one plane, inside a straight outline, so the surface does not change at all (exact());
#   max_edge: skip a collapse that would leave a triangle with a longer edge
import collections, heapq, math

BORDER = 16.0     # weight of a border edge's plane, against the triangles' own
SMOOTH = 40       # corner colours at one vertex this close (each channel) are one surface's


def _sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def _cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def _dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _plane_q(n, d, w):
    """the quadric of plane n.x + d = 0 (n unit) with weight w, as its 10 distinct entries"""
    a, b, c = n
    return [w * a * a, w * a * b, w * a * c, w * a * d, w * b * b, w * b * c, w * b * d, w * c * c, w * c * d, w * d * d]


def _cost(q, p):
    x, y, z = p
    return (q[0] * x * x + 2 * q[1] * x * y + 2 * q[2] * x * z + 2 * q[3] * x + q[4] * y * y + 2 * q[5] * y * z
            + 2 * q[6] * y + q[7] * z * z + 2 * q[8] * z + q[9])


EXACT = 1e-3     # max_cost for exact(): rounding, not shape

def decimate(P, T, C, keep=0.15, min_tris=4, sources=False, max_cost=None, max_edge=None):
    first, idx = {}, []
    for p in P: idx.append(first.setdefault(tuple(p), len(first)))
    pos = [None] * len(first)
    for v, p in enumerate(P): pos[idx[v]] = tuple(float(x) for x in p)
    tris, cc, src = [], [], []
    for i, (a, b, c) in enumerate(T):
        t = (idx[a], idx[b], idx[c])
        if len(set(t)) == 3: tris.append(list(t)); cc.append([tuple(C[a]), tuple(C[b]), tuple(C[c])]); src.append(i)
    alive = [True] * len(tris)
    vt = collections.defaultdict(set)                     # vertex -> its triangles
    for i, t in enumerate(tris):
        for v in t: vt[v].add(i)
    Q = [[0.0] * 10 for _ in range(len(pos))]
    def tri_plane(t):
        a, b, c = (pos[v] for v in t)
        n = _cross(_sub(b, a), _sub(c, a)); l = math.sqrt(_dot(n, n))
        if l == 0: return None, 0, 0
        n = (n[0] / l, n[1] / l, n[2] / l)
        return n, -_dot(n, a), l / 2
    for t in tris:
        n, d, area = tri_plane(t)
        if n is None: continue
        q = _plane_q(n, d, area)
        for v in t: Q[v] = [x + y for x, y in zip(Q[v], q)]
    edges = collections.Counter()
    for t in tris:
        for k in range(3): edges[frozenset((t[k], t[(k + 1) % 3]))] += 1
    for e, k in edges.items():                            # borders: a plane through the edge, upright to its triangle
        if k != 1: continue
        a, b = tuple(e)
        t = next(tris[i] for i in vt[a] & vt[b])
        n, d, area = tri_plane(t)
        if n is None: continue
        m = _cross(_sub(pos[b], pos[a]), n); l = math.sqrt(_dot(m, m))
        if l == 0: continue
        m = (m[0] / l, m[1] / l, m[2] / l)
        q = _plane_q(m, -_dot(m, pos[a]), BORDER * max(area, _dot(_sub(pos[b], pos[a]), _sub(pos[b], pos[a]))))
        Q[a] = [x + y for x, y in zip(Q[a], q)]; Q[b] = [x + y for x, y in zip(Q[b], q)]
    ver = [0] * len(pos)
    heap = []
    def push(a, b):
        q = [x + y for x, y in zip(Q[a], Q[b])]
        best = None
        for p in (pos[a], pos[b], tuple((pos[a][k] + pos[b][k]) / 2 for k in range(3))):
            c = _cost(q, p)
            if best is None or c < best[0]: best = (c, p)
        heapq.heappush(heap, (best[0], a, b, ver[a], ver[b], best[1]))
    for e in edges:
        a, b = tuple(e); push(a, b)
    live = len(tris)
    target = max(min_tris, int(len(tris) * keep))
    while live > target and heap:
        cost, a, b, va, vb, p = heapq.heappop(heap)
        if ver[a] != va or ver[b] != vb or pos[a] is None or pos[b] is None: continue
        if max_cost is not None and cost > max_cost: break
        shared = vt[a] & vt[b]
        if not shared: continue
        ok = True                                         # no surviving triangle may flip or flatten
        for i in (vt[a] | vt[b]) - shared:
            t = tris[i]
            old = [pos[v] for v in t]
            new = [p if v in (a, b) else pos[v] for v in t]
            n0 = _cross(_sub(old[1], old[0]), _sub(old[2], old[0]))
            n1 = _cross(_sub(new[1], new[0]), _sub(new[2], new[0]))
            l0, l1 = math.sqrt(_dot(n0, n0)), math.sqrt(_dot(n1, n1))
            if l1 < 1e-6 * (l0 + 1) or _dot(n0, n1) < 0.2 * l0 * l1: ok = False; break
            if max_edge and any(_dot(_sub(new[k], new[(k + 1) % 3]), _sub(new[k], new[(k + 1) % 3])) > max_edge * max_edge for k in range(3)):
                ok = False; break
        if not ok: continue
        na = {v for i in vt[a] for v in tris[i]} - {a}    # the link condition: no pinching
        nb = {v for i in vt[b] for v in tris[i]} - {b}
        opp = {v for i in shared for v in tris[i]} - {a, b}
        if (na & nb) - opp: continue
        pos[a] = p; pos[b] = None
        for i in shared:
            alive[i] = False; live -= 1
            for v in tris[i]: vt[v].discard(i)
        for i in list(vt[b]):                             # b's triangles now use a; their colours stay theirs
            tris[i] = [a if v == b else v for v in tris[i]]
            vt[a].add(i)
        vt[b] = set()
        Q[a] = [x + y for x, y in zip(Q[a], Q[b])]
        ver[a] += 1; ver[b] += 1
        for v in {v for i in vt[a] for v in tris[i]} - {a}: push(a, v)
    used = sorted({v for i, t in enumerate(tris) if alive[i] for v in t})
    new = {v: k for k, v in enumerate(used)}
    P2 = [tuple(int(round(x)) for x in pos[v]) for v in used]
    T2, CC2, S2 = [], [], []
    for i, t in enumerate(tris):
        if not alive[i]: continue
        t2 = tuple(new[v] for v in t)
        if len({P2[t2[0]], P2[t2[1]], P2[t2[2]]}) == 3: T2.append(t2); CC2.append(cc[i]); S2.append(src[i])
    at = collections.defaultdict(list)                    # smooth surfaces: one colour a vertex
    for i, t in enumerate(T2):
        for k, v in enumerate(t): at[v].append((i, k))
    for corners in at.values():
        groups = []
        for i, k in corners:
            c = CC2[i][k]
            g = next((g for g in groups if all(abs(c[j] - g[0][j]) <= SMOOTH for j in range(3))), None)
            if g: g[1].append((i, k))
            else: groups.append((c, [(i, k)]))
        for _, members in groups:
            if len(members) > 1:
                avg = tuple(round(sum(CC2[i][k][j] for i, k in members) / len(members)) for j in range(3))
                for i, k in members: CC2[i][k] = avg
    return (P2, T2, CC2, S2) if sources else (P2, T2, CC2)


if __name__ == '__main__':                               # a bumpy 20 x 20 grid, two colours: flat parts go first
    P, C = [], []
    for y in range(21):
        for x in range(21):
            P.append((x * 50, y * 50, 200 if (x, y) == (10, 10) else 0)); C.append((200, 0, 0) if x < 10 else (0, 0, 200))
    T = []
    for y in range(20):
        for x in range(20):
            v = y * 21 + x
            T += [(v, v + 1, v + 22), (v, v + 22, v + 21)]
    P2, T2, CC2 = decimate(P, T, C, keep=0.1)
    print(len(T), '->', len(T2), 'triangles; the bump kept:', max(p[2] for p in P2) == 200, '; corners kept:',
          all(c in P2 for c in ((0, 0, 0), (1000, 0, 0), (0, 1000, 0), (1000, 1000, 0))),
          '; colours only the two:', {c for cs in CC2 for c in cs} == {(200, 0, 0), (0, 0, 200)})


def exact(tris, max_edge=2048):
    """triangles (three corner positions each) merged only where they lie in one plane inside a straight
    outline - the same surface in fewer, larger triangles, no edge longer than max_edge -> triangles"""
    P, T = [], []
    for t in tris:
        T.append((len(P), len(P) + 1, len(P) + 2)); P += [tuple(t[0]), tuple(t[1]), tuple(t[2])]
    if not T: return []
    P2, T2, _ = decimate(P, T, [(0, 0, 0)] * len(P), keep=0.0, min_tris=1, max_cost=EXACT, max_edge=max_edge)
    return [[P2[a], P2[b], P2[c]] for a, b, c in T2]
