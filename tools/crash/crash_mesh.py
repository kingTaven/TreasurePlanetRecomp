# crash_mesh.py - Crash's mesh simplification, shared by crash_to_tp.py (on foot) and
# crash_ride.py (the races), so both simplify him the same way: half-edge-collapse QEM
# that only ever keeps original vertices.
def decimate(P, tris, target, face_info=None):
    """Half-edge-collapse QEM (Garland & Heckbert): remove vertices until `target`
    remain, always keeping one endpoint of the collapsed edge, so every kept vertex
    is an original vertex (its animation track stays valid). Returns (keep, rep):
    keep = sorted kept indices, rep[i] = the kept vertex that i was merged into."""
    n = len(P)
    def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
    def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
    def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
    def plane_q(a, b, c, wgt):
        nrm = cross(sub(b, a), sub(c, a)); l = dot(nrm, nrm) ** 0.5
        if l < 1e-9: return None
        x, y, z = nrm[0] / l, nrm[1] / l, nrm[2] / l; d = -(x * a[0] + y * a[1] + z * a[2])
        p = (x, y, z, d)
        return [p[i] * p[j] * wgt for i in range(4) for j in range(4)]
    Q = [[0.0] * 16 for _ in range(n)]
    faces = [tuple(t) for t in tris if len(set(t)) == 3]; finfo = {tuple(t): (face_info[i] if face_info else 0) for i, t in enumerate(tris) if len(set(t)) == 3}
    edge_faces = {}
    for f in faces:
        q = plane_q(P[f[0]], P[f[1]], P[f[2]], 1.0)
        if q:
            for v in f: Q[v] = [a + b for a, b in zip(Q[v], q)]
        for e in ((f[0], f[1]), (f[1], f[2]), (f[2], f[0])):
            edge_faces.setdefault(tuple(sorted(e)), []).append(f)
    for (a, b), fl in edge_faces.items():          # boundary edges: perpendicular plane, heavy weight
        if len(fl) == 1 or len(set(finfo[f] for f in fl)) > 1:   # open edge or colour border
            f = fl[0]; c = [v for v in f if v not in (a, b)][0]
            nrm = cross(sub(P[b], P[a]), sub(P[c], P[a]))
            perp = cross(sub(P[b], P[a]), nrm)
            l = dot(perp, perp) ** 0.5
            if l > 1e-9:
                x, y, z = perp[0] / l, perp[1] / l, perp[2] / l; d = -(x * P[a][0] + y * P[a][1] + z * P[a][2])
                q = [(x, y, z, d)[i] * (x, y, z, d)[j] * 10.0 for i in range(4) for j in range(4)]
                for v in (a, b): Q[v] = [s + t for s, t in zip(Q[v], q)]
    rep = list(range(n))
    def find(v):
        while rep[v] != v: rep[v] = rep[rep[v]]; v = rep[v]
        return v
    alive, cur_faces = set(range(n)), list(faces)
    def cost(u, v):                                 # collapse u into v (v kept)
        q = [a + b for a, b in zip(Q[u], Q[v])]; p = (P[v][0], P[v][1], P[v][2], 1.0)
        return sum(p[i] * q[4 * i + j] * p[j] for i in range(4) for j in range(4))
    def flips(u, v):
        for f in cur_faces:
            if u in f and v not in f:
                g = tuple(v if x == u else x for x in f)
                n0 = cross(sub(P[f[1]], P[f[0]]), sub(P[f[2]], P[f[0]]))
                n1 = cross(sub(P[g[1]], P[g[0]]), sub(P[g[2]], P[g[0]]))
                if dot(n0, n1) <= 0: return True
        return False
    strict = True
    while len(alive) > target:
        edges = set()
        for f in cur_faces:
            for a, b in ((f[0], f[1]), (f[1], f[2]), (f[2], f[0])):
                edges.add((a, b)); edges.add((b, a))
        if not edges:                                # no faces left: merge nearest remaining pair
            vs = sorted(alive)
            u, v = min(((a, b) for a in vs for b in vs if a != b), key=lambda e: dot(sub(P[e[0]], P[e[1]]), sub(P[e[0]], P[e[1]])))
            rep[u] = v; alive.discard(u); continue
        cand = sorted(edges, key=lambda e: cost(*e))
        done = False
        for u, v in cand:
            if strict and flips(u, v): continue
            rep[u] = v; alive.discard(u)
            Q[v] = [a + b for a, b in zip(Q[u], Q[v])]
            nf = []
            for f in cur_faces:
                g = tuple(v if x == u else x for x in f)
                if len(set(g)) == 3: nf.append(g)
            cur_faces = nf
            done = True
            break
        if not done:
            if strict: strict = False
            else: break
    rep = [find(i) for i in range(n)]
    return sorted(alive), rep
