# ride_bones.py - Crash (or any character with a crash_bones rig) posed onto the game's
# riding Jims - the solar surfer, the longboat - frame by frame. Pure Python, like
# crash_bones.py, whose helpers and rig it uses.
#
# The riding Jims are low-resolution meshes of their own (half size, 1-unit precision),
# so nothing is matched vertex by vertex. Each frame is reduced to a few CONTROL POINTS
# measured on the riding Jim, and the character is posed by its own skeleton:
#   thigh rings  the one piece every riding Jim shares with an on-foot Jim (4-5 vertices
#                per leg; found through identical triangles and kept only where one
#                scaled rigid motion explains them in every frame). Their motion places
#                the on-foot rig's hip and knee joints, and gives the size ratio.
#   soles        the lowest shoe patches (his feet on the board)
#   hands        the skin patches farthest from the hair along the body surface
#   head         hair and head vertices (head turn)
#   torso        hips -> left, pelvis -> head -> up (built the same way on the
#                character's rest pose, so a leaning rest pose doesn't skew it)
# The character's legs reach the soles by two-bone IK (knees bending the way Jim's
# point), arms reach the hands by IK (stretching up to MAX_STRETCH), the head follows
# Jim's, and the pelvis moves toward the feet when the legs are shorter than Jim's.
# Everything is smoothed within each animation.
import heapq, math, random
import crash_bones as cb
from crash_bones import add, sub, mul, dot, cross, norm, unit, mean, mv, mm, tr

# ---------------- small helpers ----------------
def umeyama(A, B):
    """scaled rigid fit: B ~ s R A + t (R from crash_bones' quaternion fit)"""
    R, _ = cb.kabsch(A, B)
    ca, cB = mean(A), mean(B)
    num = sum(dot(mv(R, sub(a, ca)), sub(b, cB)) for a, b in zip(A, B))
    den = sum(dot(sub(a, ca), sub(a, ca)) for a in A) or 1e-9
    s = num / den
    return s, R, sub(cB, mul(mv(R, ca), s))
def apply(T, p):
    s, R, t = T
    return add(mul(mv(R, p), s), t)
def basis(left, up):
    """3x3 matrix with columns forward, left, up (z-up, +x forward, +y left)"""
    l = unit(left); u = sub(up, mul(l, dot(up, l))); u = unit(u); f = cross(l, u)
    return ((f[0], l[0], u[0]), (f[1], l[1], u[1]), (f[2], l[2], u[2]))

# ---------------- matching the riding Jim to an on-foot Jim ----------------
def tri_map(ride, foot):
    """riding vertex <- on-foot vertex, one to one, from blocks of identical triangles
    (the riding meshes reuse pieces of the on-foot ones, renumbered by an offset)"""
    RT = set(tuple(sorted(t['v'])) for t in ride['jim_tris'])
    JT = [tuple(sorted(t[:3] if isinstance(t, list) else t['v'])) for t in foot['tris']]
    votes = {}
    for off in range(-160, 160):
        hits = [t for t in JT if tuple(v + off for v in t) in RT]
        if len(hits) < 3: continue
        for t in hits:
            for v in t: votes[(v, v + off)] = votes.get((v, v + off), 0) + len(hits)
    f2r, used = {}, set()
    for (f, r), c in sorted(votes.items(), key=lambda kv: -kv[1]):
        if f in f2r or r in used: continue
        f2r[f] = r; used.add(r)
    return f2r
def robust_pairs(rest, frames, pairs, tol=2.0, iters=300, seed=1):
    """largest subset of (on-foot, riding) pairs one scaled rigid motion per frame explains"""
    if len(pairs) < 3: return []
    rng = random.Random(seed); best = []
    probe = frames[::6] or frames
    for _ in range(iters):
        samp = rng.sample(pairs, 3)
        A = [rest[f] for f, r in samp]
        if norm(cross(sub(A[1], A[0]), sub(A[2], A[0]))) < 1e-3: continue
        inl = None
        for F in probe:
            T = umeyama(A, [F[r] for f, r in samp])
            if not 0.3 < T[0] < 0.8: inl = set(); break
            ok = {i for i, (f, r) in enumerate(pairs) if norm(sub(apply(T, rest[f]), F[r])) <= tol}
            inl = ok if inl is None else inl & ok
        if inl and len(inl) > len(best): best = sorted(inl)
    return [pairs[i] for i in best]

# ---------------- control points on the riding mesh ----------------
def colours(ride):
    pal = ride['palette']; col = {}
    for t in ride['jim_tris']:
        for j, v in enumerate(t['v']):
            ci = (t['w1'] >> (7 * j)) & 0x7F
            if ci < len(pal): col.setdefault(v, set()).add(tuple(pal[ci]))
    return col
def regions(ride, P):
    """soles, hands and head of a riding Jim, from his average pose"""
    nv = len(P); nbr = [set() for _ in range(nv)]
    for t in ride['jim_tris']:
        a, b, c = t['v']; nbr[a] |= {b, c}; nbr[b] |= {a, c}; nbr[c] |= {a, b}
    def dijkstra(src):
        dist = [math.inf] * nv; h = [(0.0, s) for s in src]
        for s in src: dist[s] = 0.0
        heapq.heapify(h)
        while h:
            dd, u = heapq.heappop(h)
            if dd > dist[u]: continue
            for w in nbr[u]:
                nd = dd + norm(sub(P[u], P[w]))
                if nd < dist[w]: dist[w] = nd; heapq.heappush(h, (nd, w))
        return dist
    col = colours(ride)
    skin = lambda v: any(c[0] >= 180 and c[0] > c[1] > c[2] and c[0] - c[2] >= 50 for c in col.get(v, ()))
    hair = [v for v in range(nv) if (48, 32, 0) in col.get(v, ())]
    zs = [p[2] for p in P]; zmin, zmax = min(zs), max(zs)
    low, groups = {v for v in range(nv) if P[v][2] <= zmin + 0.10 * (zmax - zmin)}, []
    while low:                                           # soles: the low patches, by connectivity
        s = low.pop(); g = {s}; st = [s]
        while st:
            u = st.pop()
            for w in nbr[u]:
                if w in low: low.remove(w); g.add(w); st.append(w)
        groups.append(sorted(g))
    groups.sort(key=len, reverse=True)
    if len(groups) < 2: raise SystemExit("ride_bones: could not find two feet")
    dh = dijkstra(hair)
    sk = [v for v in range(nv) if skin(v) and dh[v] < math.inf]
    far = sorted(sk, key=lambda v: -dh[v])
    h1 = far[0]; d1 = dijkstra([h1]); h2 = max(far[:40], key=lambda v: d1[v])
    hands = []
    for seed in (h1, h2):
        ds = dijkstra([seed]); hands.append(sorted(v for v in sk if ds[v] <= 4.0))
    ends = {'head': hair, 'f0': groups[0], 'f1': groups[1], 'h0': hands[0], 'h1': hands[1]}
    D = {k: dijkstra(v) for k, v in ends.items()}
    reach = [v for v in range(nv) if all(D[k][v] < math.inf for k in D)]   # the ponytail is a piece of its own
    centre = min(reach, key=lambda v: max(D[k][v] for k in D))
    head = [v for v in range(nv) if D['head'][v] < math.inf and D['head'][centre] > 0
            and D['head'][v] / D['head'][centre] < 0.45
            and all(D['head'][v] / D['head'][centre] <= D[k][v] / D[k][centre] for k in D if k != 'head' and D[k][v] < math.inf)]
    return {'feet': [groups[0], groups[1]], 'hands': hands, 'head': head or hair}

class Rider:
    """control points of one riding Jim, frame by frame, in on-foot units"""
    def __init__(self, ride, foot, lists):
        self.ride = ride
        self.anims = [[[tuple(map(float, p)) for p in fr] for fr in a['frames']] for a in ride['anims']]
        F = [fr for a in self.anims for fr in a]
        nv = len(F[0]); self.P = [mean([fr[v] for fr in F]) for v in range(nv)]
        rest = [tuple(map(float, p)) for p in foot['rest']]
        f2r = tri_map(ride, foot)
        self.rings = {}
        for s in 'LR':
            pairs = [(v, f2r[v]) for v in lists['parts'][s + 'TH'] if v in f2r]
            self.rings[s] = robust_pairs(rest, F, pairs)
        self.rest = rest
        r = regions(ride, self.P)
        self.head = r['head']
        hip = {s: self._joint(s, cb.J_HIP[s], self.P) for s in 'LR'}
        knee = {s: self._joint(s, cb.J_KNEE[s], self.P) for s in 'LR'}
        f0, f1 = mean([self.P[v] for v in r['feet'][0]]), mean([self.P[v] for v in r['feet'][1]])
        swap = norm(sub(f0, knee['L'])) + norm(sub(f1, knee['R'])) > norm(sub(f1, knee['L'])) + norm(sub(f0, knee['R']))
        self.feet = {'L': r['feet'][1 if swap else 0], 'R': r['feet'][0 if swap else 1]}
        left = sub(hip['L'], hip['R'])
        h0, h1 = mean([self.P[v] for v in r['hands'][0]]), mean([self.P[v] for v in r['hands'][1]])
        self.hands = {'L': r['hands'][0], 'R': r['hands'][1]} if dot(sub(h0, h1), left) > 0 else {'L': r['hands'][1], 'R': r['hands'][0]}
        self.B_avg = self._basis(self.P, hip)
        self.scale = sorted(self._fit(s, fr)[0] for s in 'LR' for fr in F)[len(F)]   # median
    def ok(self): return all(len(self.rings[s]) >= 3 for s in 'LR')
    def _fit(self, s, fr):
        prs = self.rings[s]; return umeyama([self.rest[f] for f, r in prs], [fr[r] for f, r in prs])
    def _joint(self, s, j, fr): return apply(self._fit(s, fr), j)
    def _basis(self, fr, hip):
        pel = mul(add(hip['L'], hip['R']), 0.5)
        return basis(sub(hip['L'], hip['R']), sub(mean([fr[v] for v in self.head]), pel))
    def frame(self, fr):
        k = 1.0 / self.scale
        hip = {s: self._joint(s, cb.J_HIP[s], fr) for s in 'LR'}
        knee = {s: self._joint(s, cb.J_KNEE[s], fr) for s in 'LR'}
        Rh, _ = cb.kabsch([self.P[v] for v in self.head], [fr[v] for v in self.head])
        return {'B': self._basis(fr, hip), 'head': mm(Rh, self.B_avg),
                'pelvis': mul(add(hip['L'], hip['R']), 0.5 * k),
                'hip': {s: mul(hip[s], k) for s in 'LR'}, 'knee': {s: mul(knee[s], k) for s in 'LR'},
                'sole': {s: mul(mean([fr[v] for v in self.feet[s]]), k) for s in 'LR'},
                'hand': {s: mul(mean([fr[v] for v in self.hands[s]]), k) for s in 'LR'}}
    def anim(self, a):
        """control points for every frame of animation a, smoothed over the animation"""
        fr = [self.frame(f) for f in self.anims[a]]
        if len(fr) < 3: return fr
        for key in ('B', 'head'):
            qs = [cb.mat_to_quat(f[key]) for f in fr]
            for i in range(1, len(qs)):
                if sum(x * y for x, y in zip(qs[i], qs[i - 1])) < 0: qs[i] = tuple(-c for c in qs[i])
            comps = [cb.smooth_series([q[c] for q in qs], 1) for c in range(4)]
            for i, f in enumerate(fr):
                q = [comps[c][i] for c in range(4)]; l = math.sqrt(sum(x * x for x in q))
                f[key] = cb.quat_to_mat(tuple(x / l for x in q))
        for key in ('pelvis', 'hip', 'knee', 'sole', 'hand'):
            for s in (('L', 'R') if isinstance(fr[0][key], dict) else (None,)):
                vals = [f[key][s] if s else f[key] for f in fr]
                sm = [cb.smooth_series([v[c] for v in vals], 1) for c in range(3)]
                for i, f in enumerate(fr):
                    p = (sm[0][i], sm[1][i], sm[2][i])
                    if s: f[key][s] = p
                    else: f[key] = p
        return fr

def pick_base(ride, bases):
    """the on-foot Jim this rider was built from: the one whose thigh rings fit best"""
    best = None
    for name, foot, lists in bases:
        r = Rider(ride, foot, lists)
        n = sum(len(r.rings[s]) for s in 'LR')
        if r.ok() and (best is None or n > best[0]): best = (n, name, r)
    return best

# ---------------- posing the character ----------------
def crash_basis(rig):
    head = mean([rig.P[v] for v in range(rig.n) if rig.lab[v] == 'HEAD'])
    pel = mul(add(rig.piv['LTH'], rig.piv['RTH']), 0.5)
    return basis(sub(rig.piv['LTH'], rig.piv['RTH']), sub(head, pel))
def rz(a):
    c, s = math.cos(a), math.sin(a)
    return ((c, -s, 0.0), (s, c, 0.0), (0.0, 0.0, 1.0))
def face_travel(rider, travel):
    """the turn about the vertical that brings the rider's average chest direction onto
    `travel` (the board's nose): his whole body faces forward instead of the sideways
    windsurfing stance"""
    f = (rider.B_avg[0][0], rider.B_avg[1][0], 0.0); f = unit(f); t = unit((travel[0], travel[1], 0.0))
    return rz(math.atan2(cross(f, t)[2], dot(f, t)))
def turned(src, R, keep_hand='both', side=12.0, half=12.0, out=16.0):
    """control points of one frame with the body facing the board's nose (R turns the
    rider's chest onto it). Jim's sideways lean is kept - he hangs out over the side of
    the board, away from the sail - so the character clears the mast and sail: pelvis and
    up direction stay Jim's, the pelvis `out` units further from the sail, only the facing
    turns. The feet go side by side, `half` either side of a point `side` from the middle
    of Jim's feet toward the lean side, toes and knees forward; `keep_hand`
    ('L'/'R'/'both'/None) stays where Jim's hand is (on the boom), the others turn with
    the body"""
    c = mul(add(src['sole']['L'], src['sole']['R']), 0.5); c = (c[0], c[1], 0.0)
    B0 = src['B']
    up = (B0[0][2], B0[1][2], B0[2][2])
    travel = unit(mv(R, unit((B0[0][0], B0[1][0], 0.0))))         # the board's nose
    B = basis(cross(up, travel), up)                              # facing forward, Jim's lean kept
    left = unit((B[0][1], B[1][1], 0.0)); fwd = unit((B[0][0], B[1][0], 0.0))
    lean = sub((src['pelvis'][0], src['pelvis'][1], 0.0), c); lean = sub(lean, mul(travel, dot(lean, travel)))
    away = unit(lean) if norm(lean) > 1e-3 else left             # the side away from the sail
    pel = add(src['pelvis'], mul(away, out))
    fc = add(c, mul(away, side))
    zc = (src['sole']['L'][2] + src['sole']['R'][2]) / 2
    res = {'B': B, 'head': B, 'pelvis': pel, 'hip': {}, 'sole': {}, 'knee': {}, 'hand': {}, 'toes': fwd}
    for s, sg in (('L', 1.0), ('R', -1.0)):
        res['hip'][s] = add(pel, mul(left, sg * 15.0))
        res['sole'][s] = add(fc, (left[0] * sg * half, left[1] * sg * half, zc))
        res['knee'][s] = add(res['hip'][s], add(mul(fwd, 30.0), mul(left, sg * 8.0)))   # knees forward
        keep = keep_hand == 'both' or keep_hand == s
        res['hand'][s] = src['hand'][s] if keep else add(c, mv(R, sub(src['hand'][s], c)))
    return res

def pose(rig, src, Bc):
    """the character's vertex positions (on-foot units) for one frame of control points"""
    P, piv = rig.P, rig.piv
    B = mm(src['B'], tr(Bc))
    rot = {'TOR': B, 'HEAD': mm(src['head'], tr(Bc))}
    hm = mul(add(piv['LTH'], piv['RTH']), 0.5)
    root = sub(src['pelvis'], mv(B, sub(hm, piv['TOR'])))
    Lt = {s: norm(sub(piv[s + 'SH'], piv[s + 'TH'])) for s in 'LR'}
    Ls = {s: norm(sub(piv[s + 'FT'], piv[s + 'SH'])) for s in 'LR'}
    foot_h = {s: piv[s + 'FT'][2] - min(P[v][2] for v in range(rig.n) if rig.lab[v] == s + 'FT') for s in 'LR'}
    ank = {s: add(src['sole'][s], (0.0, 0.0, foot_h[s])) for s in 'LR'}
    deficit = max(norm(sub(ank[s], add(root, mv(B, sub(piv[s + 'TH'], piv['TOR']))))) - 0.97 * (Lt[s] + Ls[s]) for s in 'LR')
    if deficit > 0:                                    # toward his feet (right in flips too), at most 30
        root = add(root, mul(unit(sub(mul(add(ank['L'], ank['R']), 0.5), src['pelvis'])), min(deficit, 30.0)))
    for s in 'LR':
        S = add(root, mv(B, sub(piv[s + 'TH'], piv['TOR'])))
        E, H = cb.ik(S, Lt[s], Ls[s], ank[s], sub(src['knee'][s], src['hip'][s]))
        Rth = mm(cb.rot_between(mv(B, sub(piv[s + 'SH'], piv[s + 'TH'])), sub(E, S)), B)
        Rsh = mm(cb.rot_between(mv(Rth, sub(piv[s + 'FT'], piv[s + 'SH'])), sub(H, E)), Rth)
        kd = src.get('toes') or sub(E, S); kd = (kd[0], kd[1], 0.0)
        rot[s + 'TH'], rot[s + 'SH'] = Rth, Rsh
        rot[s + 'FT'] = cb.rot_between((1.0, 0.0, 0.0), kd if norm(kd) > 1e-6 else (1.0, 0.0, 0.0))
    rot['LUA'] = rot['RUA'] = B
    jp = rig._chain(root, rot); scale = {}
    for s, sg in (('L', 1.0), ('R', -1.0)):
        S = jp[s + 'UA']; Lu, Lf = rig.Lu[s], rig.Lf[s]; tgt = src['hand'][s]
        k = min(max(norm(sub(tgt, S)) / (Lu + Lf), 1.0), cb.MAX_STRETCH)
        E, H = cb.ik(S, Lu * k, Lf * k, tgt, mv(B, (-0.3, 0.7 * sg, -1.0)))
        e_rest = mv(B, sub(rig.elbow[s], piv[s + 'UA']))
        Rua = mm(cb.rot_between(e_rest, sub(E, S)), B)
        Rfa = mm(cb.rot_between(mv(Rua, sub(rig.hand[s], rig.elbow[s])), sub(H, E)), Rua)
        jp[s + 'FA'] = E; rot[s + 'UA'] = Rua; rot[s + 'FA'] = Rfa
        scale[s + 'UA'] = (rig.ua_dir[s], k); scale[s + 'FA'] = (rig.fa_dir[s], k)
    out = []
    for v in range(rig.n):
        acc = (0.0, 0.0, 0.0)
        for p, w in rig.W[v]:
            loc = sub(P[v], piv[p])
            if p in scale:
                dv, kk = scale[p]; loc = add(loc, mul(dv, dot(loc, dv) * (kk - 1)))
            acc = add(acc, mul(add(jp[p], mv(rot[p], loc)), w))
        out.append(acc)
    return out
