# crash_bones.py - skeleton retarget of Jim's animations onto Crash, used by
# crash_to_tp.py (on foot) and ride_bones.py (the races). Pure Python, no numpy.
#
# Jim is a PS1 vertex-animated mesh made of near-rigid pieces. Each piece's
# rotation in a frame is measured from its own vertices (best-fit rotation,
# Horn's quaternion method). Crash's mesh is split into the matching bones
# (torso, head, upper arms, forearms, thighs, shins, feet) and every bone is
# turned by Jim's rotation around CRASH's own joint, so his limbs keep their
# length and only bend at joints. On top of that:
#   * hands: two-bone IK puts each of Crash's hands where Jim's hand is (the
#     game places the glider, sword blade and plasma shot there); arms may
#     stretch up to MAX_STRETCH when Jim reaches further than Crash can;
#   * ground: while Jim stands, Crash's lowest foot point follows Jim's;
#   * overhead holds (glide, hanging): Crash is lifted until he reaches;
#   * the head turn and the height corrections are smoothed over a few frames
#     (Jim's head is measured from 5 small points, so it is noisy).
# The part lists below are Level 1 Jim's (207 vertices); Rig() checks them.
import math

MAX_STRETCH = 1.25        # arms may grow up to 25% to reach Jim's hands
# Per-slot hand corrections measured in game: (extra length along the arm, (x, y, z) offset).
# 67 (pistol shot): the game puts the gun in Jim's palm, which sits further out and higher
# than his arm's end point - Crash's glove landed about 12 short and 10 low of it.
HAND_TWEAK  = {67: {'L': (14.0, (0.0, 0.0, 10.0))}}
HAND_EXT    = {'L': -8.0, 'R': 20.0}   # Jim's hand point along each arm: one arm's mesh ends at the fingertips,
                                       # the other at the wrist (that hand is drawn with the weapon models)
ELBOW_Z     = 148.0       # Crash rest pose: arm vertices above this are upper arm

JIM_PARTS = {             # Level 1 Jim: vertices that move rigidly together
    'TOR':  [8, 9, 10, 11, 12, 13, 14, 15, 34, 35, 36, 49, 91, 92, 93, 120, 121, 127, 132, 149, 152, 154,
             158, 159, 160, 161, 162, 163, 164, 165, 166, 180, 195, 201, 202, 203],
    'LARM': [43, 44, 45, 46, 47, 48, 88, 89, 90, 110, 111, 112, 113, 114, 115, 128, 129, 130, 131, 133, 134,
             135, 136, 137, 138, 139, 140, 141, 142, 187, 188, 189, 190, 191, 192, 193, 194, 196],
    'RARM': [37, 94, 95, 96, 97, 98, 99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 122, 123, 124,
             125, 126, 143, 144, 145, 146, 147, 148, 168, 169, 170, 171, 172, 173, 174, 175, 176, 177, 178,
             179, 181, 182, 183, 184, 185],
    'LTH':  [78, 80, 81, 82, 83],                     # ring just above the left knee
    'RTH':  [79, 84, 85, 86, 87],
    'LFT':  [50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 117, 118],
    'RFT':  [62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 116, 119],
    'HEAD': [3, 4, 204, 205, 206],                    # head-frame points (his head is a separate model)
}
JIM_WRIST    = {'L': [139, 140, 141, 142], 'R': [101, 102, 105, 106]}
JIM_SHOULDER = {'L': [187, 188, 189, 190, 192], 'R': [182, 183, 185]}
J_WAIST = (-2.0, -2.0, 141.0)                         # Jim's torso pivot (fitted from his animations)
J_HIP   = {'L': (-3.0, 15.0, 105.0), 'R': (-3.0, -15.0, 105.0)}
J_KNEE  = {'L': (-3.1, 15.4, 70.1), 'R': (-3.0, -15.4, 70.0)}
J_ANKLE = {'L': (-4.2, 19.4, 17.4), 'R': (-3.5, -16.7, 17.1)}

# ---------------- small vector / matrix helpers (3x3 as tuple of rows) ----------------
def add(a, b): return (a[0] + b[0], a[1] + b[1], a[2] + b[2])
def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def mul(a, s): return (a[0] * s, a[1] * s, a[2] * s)
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def norm(a): return math.sqrt(dot(a, a))
def unit(a):
    l = norm(a); return (a[0] / l, a[1] / l, a[2] / l) if l > 1e-9 else (0.0, 0.0, 1.0)
def mean(pts):
    n = len(pts); return (sum(p[0] for p in pts) / n, sum(p[1] for p in pts) / n, sum(p[2] for p in pts) / n)
I3 = ((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0))
def mv(M, v): return (dot(M[0], v), dot(M[1], v), dot(M[2], v))
def mm(A, B):
    Bt = tuple(zip(*B)); return tuple(tuple(dot(r, c) for c in Bt) for r in A)
def tr(M): return tuple(zip(*M))

def rot_between(a, b):
    """smallest rotation turning direction a onto direction b"""
    a, b = unit(a), unit(b); v = cross(a, b); c = dot(a, b)
    if c < -0.9999:                                   # opposite: half turn about any perpendicular axis
        ax = cross(a, (1.0, 0.0, 0.0))
        if norm(ax) < 1e-6: ax = cross(a, (0.0, 1.0, 0.0))
        ax = unit(ax)
        return tuple(tuple(2 * ax[i] * ax[j] - (1.0 if i == j else 0.0) for j in range(3)) for i in range(3))
    vx = ((0.0, -v[2], v[1]), (v[2], 0.0, -v[0]), (-v[1], v[0], 0.0))
    vx2 = mm(vx, vx); k = 1.0 / (1.0 + c)
    return tuple(tuple(I3[i][j] + vx[i][j] + vx2[i][j] * k for j in range(3)) for i in range(3))

def quat_to_mat(q):
    w, x, y, z = q
    return ((1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)),
            (2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)),
            (2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)))
def mat_to_quat(M):
    t = M[0][0] + M[1][1] + M[2][2]
    if t > 0:
        s = math.sqrt(t + 1.0) * 2; return (0.25 * s, (M[2][1] - M[1][2]) / s, (M[0][2] - M[2][0]) / s, (M[1][0] - M[0][1]) / s)
    if M[0][0] > M[1][1] and M[0][0] > M[2][2]:
        s = math.sqrt(1.0 + M[0][0] - M[1][1] - M[2][2]) * 2
        return ((M[2][1] - M[1][2]) / s, 0.25 * s, (M[0][1] + M[1][0]) / s, (M[0][2] + M[2][0]) / s)
    if M[1][1] > M[2][2]:
        s = math.sqrt(1.0 + M[1][1] - M[0][0] - M[2][2]) * 2
        return ((M[0][2] - M[2][0]) / s, (M[0][1] + M[1][0]) / s, 0.25 * s, (M[1][2] + M[2][1]) / s)
    s = math.sqrt(1.0 + M[2][2] - M[0][0] - M[1][1]) * 2
    return ((M[1][0] - M[0][1]) / s, (M[0][2] + M[2][0]) / s, (M[1][2] + M[2][1]) / s, 0.25 * s)

def _jacobi_top(N):
    """eigenvector of the largest eigenvalue of a symmetric 4x4 matrix (cyclic Jacobi)"""
    A = [list(r) for r in N]; V = [[1.0 if i == j else 0.0 for j in range(4)] for i in range(4)]
    for _ in range(50):
        off = sum(A[i][j] ** 2 for i in range(4) for j in range(4) if i != j)
        if off < 1e-18: break
        for p in range(3):
            for q in range(p + 1, 4):
                if abs(A[p][q]) < 1e-30: continue
                th = (A[q][q] - A[p][p]) / (2 * A[p][q])
                t = (1.0 if th >= 0 else -1.0) / (abs(th) + math.sqrt(th * th + 1))
                c = 1 / math.sqrt(t * t + 1); s = t * c
                for k in range(4):
                    akp, akq = A[k][p], A[k][q]; A[k][p] = c * akp - s * akq; A[k][q] = s * akp + c * akq
                for k in range(4):
                    apk, aqk = A[p][k], A[q][k]; A[p][k] = c * apk - s * aqk; A[q][k] = s * apk + c * aqk
                for k in range(4):
                    vkp, vkq = V[k][p], V[k][q]; V[k][p] = c * vkp - s * vkq; V[k][q] = s * vkp + c * vkq
    i = max(range(4), key=lambda k: A[k][k])
    return tuple(V[k][i] for k in range(4))

def kabsch(A, B):
    """best-fit rotation R and offset t with B ~ R A + t (Horn's quaternion method)"""
    ca, cb = mean(A), mean(B)
    S = [[0.0] * 3 for _ in range(3)]
    for a, b in zip(A, B):
        a, b = sub(a, ca), sub(b, cb)
        for i in range(3):
            for j in range(3): S[i][j] += a[i] * b[j]
    (xx, xy, xz), (yx, yy, yz), (zx, zy, zz) = S
    N = ((xx + yy + zz, yz - zy, zx - xz, xy - yx),
         (yz - zy, xx - yy - zz, xy + yx, zx + xz),
         (zx - xz, xy + yx, -xx + yy - zz, yz + zy),
         (xy - yx, zx + xz, yz + zy, -xx - yy + zz))
    R = quat_to_mat(_jacobi_top(N))
    return R, sub(cb, mv(R, ca))

def smooth_series(vals, passes=2):
    """[1 2 1]/4 smoothing, ends held"""
    for _ in range(passes):
        if len(vals) < 3: return vals
        vals = [vals[0]] + [(vals[i - 1] + 2 * vals[i] + vals[i + 1]) / 4 for i in range(1, len(vals) - 1)] + [vals[-1]]
    return vals

def ik(S, Lu, Lf, Tg, pole):
    """two-bone IK: shoulder S, segment lengths, target Tg, bend toward pole -> (elbow, hand)"""
    D = sub(Tg, S); d = norm(D); u = unit(D)
    dd = min(max(d, abs(Lu - Lf) + 1e-3), Lu + Lf - 1e-3)
    ca = max(-1.0, min(1.0, (Lu * Lu + dd * dd - Lf * Lf) / (2 * Lu * dd))); sa = math.sqrt(1 - ca * ca)
    w = sub(pole, mul(u, dot(pole, u)))
    if norm(w) < 1e-6: w = cross(u, (0.0, 0.0, 1.0))
    w = unit(w)
    E = add(S, mul(add(mul(u, ca), mul(w, sa)), Lu))
    H = add(E, mul(unit(sub(add(S, mul(u, dd)), E)), Lf))
    return E, H

def derive_lists(jim, ref, tol=6.0, step=3):
    """Level 1 Jim's part, wrist and shoulder vertex lists mapped onto another Jim (the
    shirt Jim of Levels 3-8, the demos and the bosses). Both play the same skeleton
    animations, so a vertex of the other Jim that sits on the same bone follows the same
    path: for every Level 1 list vertex, take the other Jim's vertex whose path is closest
    (mean distance over every `step`th frame of the animations both have at the same
    length), if it stays within `tol` units; a list that keeps fewer than 3 (wrists and
    shoulders: 2) is topped up with the closest ones anyway."""
    common = [s for s in ref['slots'] if s in jim['slots'] and
              len(ref['records'][ref['slots'][s]]['frames']) == len(jim['records'][jim['slots'][s]]['frames'])]
    F_ref = [fr for s in common for fr in ref['records'][ref['slots'][s]]['frames']][::step]
    F_jim = [fr for s in common for fr in jim['records'][jim['slots'][s]]['frames']][::step]
    if not F_ref: raise SystemExit("crash_bones: this Jim shares no animations with Level 1's - cannot map the rig")
    nj, cache = len(jim['rest']), {}
    def best(j):
        if j not in cache:
            dist = [0.0] * nj
            for a, b in zip(F_ref, F_jim):
                p = a[j]
                for i in range(nj):
                    q = b[i]
                    dist[i] += math.sqrt((p[0] - q[0]) ** 2 + (p[1] - q[1]) ** 2 + (p[2] - q[2]) ** 2)
            i = min(range(nj), key=dist.__getitem__)
            cache[j] = (i, dist[i] / len(F_ref))
        return cache[j]
    def mp(vs, need=3):
        got = []
        for j in vs:
            i, d = best(j)
            if d <= tol and i not in got: got.append(i)
        for j in sorted(vs, key=lambda j: best(j)[1]):
            if len(got) >= need: break
            if best(j)[0] not in got: got.append(best(j)[0])
        return got
    return {'parts': {k: mp(v) for k, v in JIM_PARTS.items()},
            'wrist': {s: mp(v, 2) for s, v in JIM_WRIST.items()},
            'shoulder': {s: mp(v, 2) for s, v in JIM_SHOULDER.items()}}

class Rig:
    def __init__(self, crash_rest, crash_tris, jim, lists=None):
        P = [tuple(map(float, p)) for p in crash_rest]; n = len(P); self.P, self.n = P, n
        J0 = [tuple(map(float, p)) for p in jim['rest']]; self.J0 = J0
        L = lists or {'parts': JIM_PARTS, 'wrist': JIM_WRIST, 'shoulder': JIM_SHOULDER}
        self.jp, self.jw, self.js = L['parts'], L['wrist'], L['shoulder']
        if lists is None and len(J0) != 207:
            raise SystemExit("crash_bones: the built-in lists are Level 1 Jim's (207 vertices) - pass derive_lists() for another Jim")
        if max(v for d in (self.jp, self.jw, self.js) for vs in d.values() for v in vs) >= len(J0):
            raise SystemExit("crash_bones: part lists don't fit this Jim")
        # sanity: Jim's parts must be (nearly) rigid over his animations
        frames = [fr for r in jim['records'] for fr in r['frames']]
        for k in ('TOR', 'LARM', 'RARM', 'LFT', 'RFT'):
            vs = self.jp[k]; errs = []
            for fr in frames[::7]:
                R, t = kabsch([J0[v] for v in vs], [fr[v] for v in vs])
                errs.append(math.sqrt(sum(dot(d, d) for d in (sub(add(mv(R, J0[v]), t), fr[v]) for v in vs)) / len(vs)))
            if sum(errs) / len(errs) > 12:
                raise SystemExit(f"crash_bones: Jim's part {k} isn't rigid in this jim.json - not Level 1 Jim? use TPCR_RETARGET=wrap")
        # ---- Crash: split into bones by rest-pose position (z up, facing +x, +y = his left) ----
        par = list(range(n))
        def find(x):
            while par[x] != x: par[x] = par[par[x]]; x = par[x]
            return x
        nb = [set() for _ in range(n)]
        for a, b, c in crash_tris:
            par[find(a)] = find(b); par[find(b)] = find(c)
            nb[a] |= {b, c}; nb[b] |= {a, c}; nb[c] |= {a, b}
        comp = {}
        for v in range(n): comp.setdefault(find(v), []).append(v)
        legpiece = set(v for c in comp.values() if 3 <= len(c) <= 100 for v in c)   # his separate lower legs
        lab = []
        for v, (x, y, z) in enumerate(P):
            s = 'L' if y > 0 else 'R'
            if v in legpiece: lab.append(s + ('FT' if z < 24 else 'SH'))
            elif abs(y) >= 45 and z < 200: lab.append(s + ('UA' if z >= ELBOW_Z else 'FA'))
            elif z >= 195: lab.append('HEAD')
            elif z >= 100: lab.append('TOR')
            else: lab.append(s + 'TH')
        self.lab = lab
        def cen(f): return mean([P[v] for v in range(n) if f(v)])
        arm = lambda v, s: lab[v] in (s + 'UA', s + 'FA')
        self.waist = cen(lambda v: lab[v] == 'TOR' and 105 <= P[v][2] <= 130)
        top = cen(lambda v: lab[v] == 'TOR' and P[v][2] > 165)
        xa = cen(lambda v: (arm(v, 'L') or arm(v, 'R')) and P[v][2] > 130)[0]
        piv = {'TOR': self.waist, 'HEAD': (top[0], 0.0, 190.0)}
        self.hand, self.elbow = {}, {}
        for s, sg in (('L', 1.0), ('R', -1.0)):
            piv[s + 'UA'] = (xa, 44.0 * sg, 185.0)
            self.elbow[s] = piv[s + 'FA'] = cen(lambda v: arm(v, s) and 138 <= P[v][2] <= 158)
            self.hand[s] = cen(lambda v: arm(v, s) and P[v][2] < 100)
            piv[s + 'TH'] = cen(lambda v: lab[v] == s + 'TH' and P[v][2] >= 85)
            piv[s + 'SH'] = cen(lambda v: lab[v] == s + 'SH' and P[v][2] >= 52)
            piv[s + 'FT'] = cen(lambda v: lab[v] == s + 'SH' and P[v][2] <= 36)
        self.piv = piv
        self.parts = sorted(set(lab))
        self.parent = {'HEAD': 'TOR', 'LUA': 'TOR', 'RUA': 'TOR', 'LTH': 'TOR', 'RTH': 'TOR',
                       'LSH': 'LTH', 'RSH': 'RTH', 'LFT': 'LSH', 'RFT': 'RSH', 'LFA': 'LUA', 'RFA': 'RUA'}
        # weights: one bone each, then two rounds of neighbour averaging so joints bend smoothly
        W = [{lab[v]: 1.0} for v in range(n)]
        for _ in range(2):
            W2 = []
            for v in range(n):
                if not nb[v]: W2.append(W[v]); continue
                acc = {k: 0.5 * w for k, w in W[v].items()}; share = 0.5 / len(nb[v])
                for u in nb[v]:
                    for k, w in W[u].items(): acc[k] = acc.get(k, 0.0) + share * w
                W2.append(acc)
            W = W2
        self.W = [[(k, w) for k, w in wv.items() if w > 1e-4] for wv in W]
        self.feet = [v for v in range(n) if lab[v] in ('LFT', 'RFT')]
        # Jim reference points and Crash's arm alignment (his arms take Jim's rest arm direction)
        self.jsho = {s: mean([J0[v] for v in self.js[s]]) for s in 'LR'}
        self.align = {s: rot_between(sub(self.hand[s], piv[s + 'UA']),
                                     sub(mean([J0[v] for v in self.jw[s]]), self.jsho[s])) for s in 'LR'}
        self.Lu = {s: norm(sub(self.elbow[s], piv[s + 'UA'])) for s in 'LR'}
        self.Lf = {s: norm(sub(self.hand[s], self.elbow[s])) for s in 'LR'}
        self.ua_dir = {s: unit(sub(self.elbow[s], piv[s + 'UA'])) for s in 'LR'}
        self.fa_dir = {s: unit(sub(self.hand[s], self.elbow[s])) for s in 'LR'}

    # ---- Jim's bone rotations for one frame ----
    def _jim(self, fr, slot=None):
        J0 = self.J0; T = {}
        for k in ('TOR', 'LARM', 'RARM', 'HEAD', 'LFT', 'RFT', 'LTH', 'RTH'):
            vs = self.jp[k]; T[k] = kabsch([J0[v] for v in vs], [fr[v] for v in vs])
        Rt, tt = T['TOR']
        for s in 'LR':                       # legs: swing the bones onto Jim's hip -> knee -> ankle
            Rk, tk = T[s + 'TH']; knee = add(mv(Rk, J_KNEE[s]), tk)
            Ra, ta = T[s + 'FT']; ank = add(mv(Ra, J_ANKLE[s]), ta)
            hip = add(mv(Rt, J_HIP[s]), tt)
            Rth = mm(rot_between(mv(Rt, sub(J_KNEE[s], J_HIP[s])), sub(knee, hip)), Rt)
            Rsh = mm(rot_between(mv(Rth, sub(J_ANKLE[s], J_KNEE[s])), sub(ank, knee)), Rth)
            T[s + 'TH'] = (Rth, None); T[s + 'SH'] = (Rsh, None)
        hands = {}
        for s in 'LR':                       # Jim's hand point: past the wrist along his arm
            Ra, ta = T[s + 'ARM']
            w = mean([fr[v] for v in self.jw[s]]); sh = add(mv(Ra, self.jsho[s]), ta)
            ext, off = HAND_EXT[s], (0.0, 0.0, 0.0)
            if slot in HAND_TWEAK and s in HAND_TWEAK[slot]: ext, off = ext + HAND_TWEAK[slot][s][0], HAND_TWEAK[slot][s][1]
            hands[s] = add(add(w, mul(unit(sub(w, sh)), ext)), off)
        return T, hands

    def _chain(self, root, rot):
        jp = {'TOR': root}
        for p in ('HEAD', 'LTH', 'RTH', 'LSH', 'RSH', 'LFT', 'RFT', 'LUA', 'RUA'):
            q = self.parent[p]; jp[p] = add(jp[q], mv(rot[q], sub(self.piv[p], self.piv[q])))
        return jp

    def retarget_record(self, jframes, slot=None):
        """Crash poses (rest-pose vertex order) for one of Jim's animation records"""
        P, piv = self.P, self.piv
        frs = [[tuple(map(float, p)) for p in fr] for fr in jframes]
        data = [self._jim(fr, slot) for fr in frs]
        # head: Jim's head turn relative to his torso, smoothed (measured from 5 small points)
        qs = [mat_to_quat(mm(tr(T['TOR'][0]), T['HEAD'][0])) for T, _ in data]
        for i in range(1, len(qs)):
            if sum(a * b for a, b in zip(qs[i], qs[i - 1])) < 0: qs[i] = tuple(-c for c in qs[i])
        comps = [smooth_series([q[k] for q in qs]) for k in range(4)]
        for i, (T, _) in enumerate(data):
            q = tuple(comps[k][i] for k in range(4)); l = math.sqrt(sum(c * c for c in q))
            T['HEAD'] = (mm(T['TOR'][0], quat_to_mat(tuple(c / l for c in q))), None)
        # body height per frame: ground contact, then lift for overhead holds; smoothed
        lifts, roots = [], []
        for fr, (T, hands) in zip(frs, data):
            Rt, tt = T['TOR']
            root = add(piv['TOR'], sub(add(mv(Rt, J_WAIST), tt), J_WAIST))
            rot = {p: T[p][0] for p in ('TOR', 'HEAD', 'LTH', 'RTH', 'LSH', 'RSH', 'LFT', 'RFT')}
            rot['LUA'] = rot['RUA'] = Rt
            jp = self._chain(root, rot)
            fz = min(jp[self.lab[v]][2] + mv(rot[self.lab[v]], sub(P[v], piv[self.lab[v]]))[2] for v in self.feet)
            jmin = min(fr[v][2] for v in self.jp['LFT'] + self.jp['RFT'])
            dz = min(1.0, max(0.0, (30 - jmin) / 15)) * (jmin - fz)
            sh = {s: add(add(root, (0.0, 0.0, dz)), mv(Rt, sub(piv[s + 'UA'], piv['TOR']))) for s in 'LR'}
            if all(hands[s][2] > sh[s][2] for s in 'LR'):
                need = []
                for s in 'LR':
                    D = sub(hands[s], sh[s]); h = math.hypot(D[0], D[1]); reach = (self.Lu[s] + self.Lf[s]) * 0.98
                    need.append(D[2] - math.sqrt(max(reach * reach - h * h, 0.0)) if h < reach else D[2])
                dz += max(0.0, min(need))
            roots.append(root); lifts.append(dz)
        lifts = smooth_series(lifts)
        out_frames = []
        for fr, (T, hands), root, dz in zip(frs, data, roots, lifts):
            Rt = T['TOR'][0]; root = add(root, (0.0, 0.0, dz))
            rot = {p: T[p][0] for p in ('TOR', 'HEAD', 'LTH', 'RTH', 'LSH', 'RSH', 'LFT', 'RFT')}
            rot['LUA'] = rot['RUA'] = Rt
            jp = self._chain(root, rot); scale = {}
            for s in 'LR':                    # arms: Jim's arm turn as the bend plane, IK onto his hand
                base = mm(T[s + 'ARM'][0], self.align[s])
                S = jp[s + 'UA']; Lu, Lf = self.Lu[s], self.Lf[s]
                k = min(max(norm(sub(hands[s], S)) / (Lu + Lf), 1.0), MAX_STRETCH)
                e_rest = mv(base, sub(self.elbow[s], piv[s + 'UA']))
                E, H = ik(S, Lu * k, Lf * k, hands[s], e_rest)
                Rua = mm(rot_between(e_rest, sub(E, S)), base)
                Rfa = mm(rot_between(mv(Rua, sub(self.hand[s], self.elbow[s])), sub(H, E)), Rua)
                jp[s + 'FA'] = E; rot[s + 'UA'] = Rua; rot[s + 'FA'] = Rfa
                scale[s + 'UA'] = (self.ua_dir[s], k); scale[s + 'FA'] = (self.fa_dir[s], k)
            pose = []
            for v in range(self.n):
                acc = (0.0, 0.0, 0.0)
                for p, w in self.W[v]:
                    loc = sub(P[v], piv[p])
                    if p in scale:
                        dvec, k = scale[p]; loc = add(loc, mul(dvec, dot(loc, dvec) * (k - 1)))
                    acc = add(acc, mul(add(jp[p], mv(rot[p], loc)), w))
                pose.append(acc)
            out_frames.append(pose)
        return out_frames
