# crash_to_tp.py - build crash_tp.bin, the character blob the plugin swaps in for Jim
# (format TPCR, docs/FORMATS.md).
#
#   python crash_to_tp.py <crash.json> <jim.json> <out .bin>
#
# What goes in:
#   * Crash's model (crash_space.py places and colours him), SIMPLIFIED to exactly Jim's
#     drawn vertex count (QEM collapses that keep original vertices, crash_mesh.py) and
#     renumbered so his vertex i is the one nearest Jim's vertex i. Every engine system
#     sized or indexed for Jim's mesh (second draw passes, the glider, respawn, effects)
#     then works on Crash unchanged.
#   * Jim's ANCHORS: his vertices that no triangle uses (item attachment points: glider
#     grip, sword, pistol). Every frame carries Jim's exact anchor track there.
#   * Crash's OWN animations wherever he has one (CRASH_OWN: idle, walk, run, jumps,
#     falling, landing), and Jim's animations RETARGETED onto Crash's skeleton for
#     everything else (crash_bones.py).
#   * The spin: Crash 1's spin model and its swirl textures (spin/crash.json next to the
#     crash folder, or TPCR_SPIN), played by the plugin on Triangle.
# Another Jim than Level 1's (the shirt Jim) needs Level 1's jim.json as reference for
# the rig (next to the given jim.json, or TPCR_REF_JIM).
#
# The steps, in the order the file is written: match Crash to Jim, rig, triangles and
# colours, the model record, the spin model, the animation records, the spin block, and
# the tables and header.
import json, math, os, struct, sys
import crash_bones
from crash_mesh import decimate
from crash_space import CrashSpace, game_xyz, lit, png_rgba
from tpcr_blob import Blob

TPCR_VERSION = 5
CULL_BACK = False
# Slots that play Crash's own animations (length always = Jim's for that slot).
# slot: (Crash animation, whole-body turns, loops?). Looping ones get their seam closed
# (close_loop) and are resampled as a cycle; the others end on their last frame.
CRASH_OWN = {0: ('WiS1V', 0, True), 51: ('WiS1V', 0, True),         # idle
             5: ('WiS1V', 0, True),                                 # idle fidget
             2: ('WiWaV', 0, True), 3: ('WiWaV', 0, True),          # walk, run
             8: ('WiJSV', 0, False),                                # jump
             10: ('WiJuV', 0, False),                               # double jump (his somersault)
             9: ('WiF1V', 0, True), 12: ('WiF1V', 0, True), 44: ('WiF1V', 0, True),   # falling
             11: ('WiGSV', 0, False), 13: ('WiGSV', 0, False)}      # landing
TEX_SLOTS = 128          # texture-info table entries (Jim's has 77; the glide writes entries 53-74)
# Seam table: the game copies screen positions of these body vertices into the
# attachments' seam table every frame; without it the game wrote code over Jim's weapon
# arms. Level 1 Jim's 19 entries; the plugin copies the current Jim's over it (room for 64).
STITCH = [0x00000000, 0x00010003, 0x00020006, 0x00030007, 0x00040008, 0x0005000C, 0x0006000D, 0x0007000E,
          0x009D0000, 0x009C0001, 0x00BA0002, 0x009B0003, 0x00990004, 0x00960005, 0x00970007, 0x00C9000A,
          0x0009000B, 0x0008000C, 0x000E000D]
# Records: raw keyframe layout x 11 bits, y 11, z 10 (header [Lx, Ly, Ry, Lz, Rz, bits]),
# each value halved; PAD frame pointers per record (the game may index past the end).
LAYOUT, LIM, PAD = (21, 10, 21, 0, 22, 32), (1024, 1024, 512), 128
# The spin
SPIN_TICKS = 13                      # game ticks one spin lasts (Crash 1: about 0.43 s)
SPIN_TURNS = 0                       # whole-body turns (Crash 1 keeps facing forward; the swirl spins)
SPIN_TEX_Y, SPIN_CLUT_Y = 240, 496   # free VRAM rows under the screen buffers: textures, palettes
GROUND_SLOTS = [0, 51, 5, 2, 3]      # idle, idle, fidget, walk, run: where a spin can start


def even(v): return int(round(v / 2.0)) * 2
def d2(a, b): return (a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2 + (a[2] - b[2]) ** 2


# ---------------------------------------------------------------- 1. match to Jim --
class Match:
    """Crash's simplified, renumbered mesh against one Jim.
    body / anchors: Jim's vertex indices Crash's drawn vertices take / Jim's anchors keep.
    keep, rep: Crash's kept original vertices, and the kept vertex each one merged into.
    new_of_old / old_of_new: Crash's vertex numbering, original <-> Jim's."""

    def __init__(self, crash, jim):
        C0, J0 = crash.rest, [tuple(p) for p in jim['rest']]
        self.nc_full, self.nj = len(C0), len(J0)
        if self.nj > self.nc_full: sys.exit(f"Jim has more vertices ({self.nj}) than Crash ({self.nc_full})")
        used = set(i for t in jim['tris'] for i in t)
        self.anchors = [i for i in range(self.nj) if i not in used]
        self.body = [i for i in range(self.nj) if i not in self.anchors]
        if self.nc_full > len(self.body):
            self.keep, self.rep = decimate(C0, [pl['v'] for pl in crash.polys], len(self.body), [pl['info'] for pl in crash.polys])
        else:
            self.keep, self.rep = list(range(self.nc_full)), list(range(self.nc_full))
        if len(self.keep) != len(self.body): sys.exit(f"simplification gave {len(self.keep)} vertices, need {len(self.body)}")
        self.nv_out = self.nj + 1          # one spare unused vertex: a count of exactly Jim's crashed the game
        # Pair them in a space where Crash's rest box is stretched onto Jim's, so limbs
        # meet limbs: closest pairs first, each Jim vertex taken once.
        cmin, cmax = [min(p[k] for p in C0) for k in range(3)], [max(p[k] for p in C0) for k in range(3)]
        jmin, jmax = [min(p[k] for p in J0) for k in range(3)], [max(p[k] for p in J0) for k in range(3)]
        CB = [tuple((p[k] - cmin[k]) / ((cmax[k] - cmin[k]) or 1) * (jmax[k] - jmin[k]) + jmin[k] for k in range(3)) for p in C0]
        pairs = sorted((d2(CB[c], J0[j]), j, c) for j in self.body for c in self.keep)
        self.new_of_old, taken = [None] * self.nc_full, set()
        for _, j, c in pairs:
            if self.new_of_old[c] is None and j not in taken:
                self.new_of_old[c] = j; taken.add(j)
                if len(taken) == len(self.body): break
        nxt = self.nj
        for c in self.keep:
            if self.new_of_old[c] is None: self.new_of_old[c] = nxt; nxt += 1
        for c in range(self.nc_full):          # merged-away vertices use their representative's number
            if self.new_of_old[c] is None: self.new_of_old[c] = self.new_of_old[self.rep[c]]
        self.old_of_new = [0] * self.nj
        for c in self.keep: self.old_of_new[self.new_of_old[c]] = c
        self.rms = math.sqrt(sum(d2(CB[self.old_of_new[j]], J0[j]) for j in self.body) / len(self.body))

    def assemble(self, pose_old, jframe):
        """a full frame: Crash's pose (original numbering) at the body indices, Jim's anchors"""
        out = [None] * self.nj
        for j in self.body: out[j] = pose_old[self.old_of_new[j]]
        for a in self.anchors: out[a] = tuple(jframe[a])
        return out


# ----------------------------------------------------------------------- 2. rig --
def make_rig(crash, jim, jim_path):
    lists = None
    if jim['nv'] != 207:                   # another Jim (shirt): map Level 1's rig lists onto him
        ref = os.environ.get('TPCR_REF_JIM', os.path.join(os.path.dirname(os.path.abspath(jim_path)), 'jim.json'))
        if not os.path.exists(ref): sys.exit(f"a {jim['nv']}-vertex Jim needs Level 1's jim.json as reference ({ref})")
        lists = crash_bones.derive_lists(jim, json.load(open(ref)))
        print("rig: Level 1 Jim's lists mapped onto this Jim: " + ', '.join(f"{k} {len(v)}" for k, v in lists['parts'].items()))
    return crash_bones.Rig(crash.rest, [pl['v'] for pl in crash.polys], jim, lists)


# ---------------------------------------------------- 3. triangles and colours --
def triangles(crash, match):
    """Crash's triangles in Jim's numbering, with lit corner colours, and the palette.
    Every colour carries GPU command 0x30 in the model (gouraud triangle)."""
    palette, pal_index = [], {}
    def colour_index(rgb, lvl):
        c = lit(rgb, lvl)
        if c not in pal_index: pal_index[c] = len(palette); palette.append(c)
        return pal_index[c]
    tris, seen = [], set()
    for pl in crash.polys:
        vn = [match.new_of_old[v] for v in pl['v']]
        if len(set(vn)) < 3 or tuple(sorted(vn)) in seen: continue      # collapsed away
        seen.add(tuple(sorted(vn)))
        rgb = crash.colour(pl['info'])
        cs = [colour_index(rgb, 2)] * 3 if pl['flat'] else [colour_index(rgb, crash.level_for(match.rep[v])) for v in pl['v']]
        tris.append((*vn, *cs))
    # Anchors get zero-area triangles of their own, like Jim's (never drawn), in his most
    # common colour in case a corner shows: pairs of anchors.
    A = match.anchors
    ci = max(set(k for t in tris for k in t[3:]), key=lambda k: sum(k == x for t in tris for x in t[3:]))
    sets = tuple((A[i], A[i + 1], A[i]) for i in range(0, len(A) - 1, 2)) + (((A[-1], A[-2], A[-1]),) if len(A) % 2 else ())
    extra = [t for t in sets if all(v in A for v in t)]
    for t in extra: tris.append((*t, ci, ci, ci))
    print(f"anchor test: {len(extra)} anchor triangles added")
    if len(palette) > 128: sys.exit(f"{len(palette)} colours - more than TP's 128; reduce LEVELS")
    return tris, palette


# ---------------------------------------------------------------- 4. the model --
def write_lists_and_groups(blob, groups_at, l0, l0e, l2e):
    """the 48 list pointers: parts 0-1 get lists [l0, l0e) and [l0e, l2e); the rest empty"""
    for gi in range(8):
        for k in range(6):
            val = [l0, l0e, l0e, l0e, l0e, l2e][k] if gi < 2 else l2e
            blob.set_ptr(groups_at + 4 * (gi * 6 + k), val)


def write_model(blob, tris, palette, nv_out):
    model_off = blob.here()
    blob.word(0xFE070200); blob.word(len(palette) << 16); blob.word(0x0B040008); blob.word(0)
    blob.word(((nv_out * 4) << 16) | (nv_out * 4))
    tex_ptr_at = blob.here(); blob.word(0)
    blob.word(((nv_out * 4) << 16) | (nv_out * 4))
    col_ptr_at = blob.here(); blob.word(0)
    groups_at = blob.here(); blob.zeros(48 * 4)
    col_off = blob.here()
    for r, g, b in palette: blob.word((0x30 << 24) | (b << 16) | (g << 8) | r)
    tex_off = blob.here(); blob.zeros(12 * TEX_SLOTS)
    list_off = blob.here()
    for v0, v1, v2, c0, c1, c2 in tris:
        blob.word((v0 << 4) | (v1 << 13) | (v2 << 22) | ((1 << 31) if CULL_BACK else 0))
        blob.word(c0 | (c1 << 7) | (c2 << 14))
    list_end = blob.here()
    for k in range(64): blob.word(STITCH[k] if k < len(STITCH) else 0)
    blob.set_ptr(tex_ptr_at, tex_off)
    blob.set_ptr(col_ptr_at, col_off)
    write_lists_and_groups(blob, groups_at, list_off, list_end, list_end)
    return model_off


# ------------------------------------------------------------- 5. the spin model --
# Crash 1's model WiBlG with its animation WiBlV, full detail, drawn the way Crash 1
# draws it: a solid compact Crash (head, gloves, body, pants) inside textured swirl bands
# ADDED to the screen (glow) or SUBTRACTED (dark rings), black texels transparent. The
# stripe textures are re-packed as 4-bit images with their own 16-colour palettes into
# free video memory under the two screen buffers (rows 240-255 and 496-511 are never
# shown): textures in the first strip, palettes in the second.
C1_PATS = ['00 10 01 11', '00 01 10 11', '10 01 00 --', '10 00 01 --', '01 00 10 --', '01 10 00 --',
           '00 10 11 --', '00 11 10 --', '10 11 00 01', '10 00 11 01', '11 00 10 --', '11 10 00 --',
           '10 11 01 --', '10 01 11 --', '11 01 10 00', '11 10 01 00', '01 10 11 --', '01 11 10 --',
           '00 11 01 --', '00 01 11 --', '11 01 00 --', '11 00 01 --', '01 00 11 10', '01 11 00 10']


def c1_uv(i):
    """Crash 1's uv_map (c1 gfx.c): corner UVs of texture region size/orientation i"""
    g, s = divmod(i, 25)
    W, H = (4 << (s % 5)) - 1, (4 << (s // 5)) - 1
    q = [None if c == '--' else (int(c[0]) * W, int(c[1]) * H) for c in C1_PATS[g].split()]
    if i == 372: q[2] = (0, 0)
    return q


def pack_spin_textures(s_infos, s_tex_dir):
    """one 4-bit image + palette per distinct picture (turned if taller than 16), shelf-packed
    into 256-texel pages of the 16-row strip"""
    images, image_of = [], {}
    for wi, inf in sorted(s_infos.items()):
        png = os.path.join(s_tex_dir, f'ti{wi:03d}.png')
        if inf['type'] != 1 or not os.path.exists(png): continue
        w, h, px = png_rgba(png)
        key = (w, h, tuple(px))
        if key not in image_of:
            image_of[key] = len(images)
            images.append({'w': w, 'h': h, 'px': px, 'turn': h > 16})
        inf['_img'] = image_of[key]
    tex = [[0] * 512 for _ in range(16)]
    clut = [[0] * 512 for _ in range(16)]
    page, pk_x, pk_y, shelf = 0, 0, 0, 0
    for k, im in enumerate(images):
        sw, sh = (im['h'], im['w']) if im['turn'] else (im['w'], im['h'])
        if sh > 16: sys.exit(f"spin texture {sw}x{sh} does not fit the 16-row strip")
        sw4 = (sw + 3) & ~3
        if pk_x + sw4 > 256: pk_x, pk_y, shelf = 0, pk_y + shelf, 0
        if pk_y + sh > 16: page, pk_x, pk_y, shelf = page + 1, 0, 0, 0
        if page >= 8: sys.exit("spin textures do not fit the strip")
        im['page'], im['u0'], im['v0'] = page, pk_x, SPIN_TEX_Y + pk_y
        cols = []                                        # its exact colours (0 = transparent), <= 16
        for (r, g, b, a) in im['px']:
            c = 0 if a == 0 else (0x8000 | (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10))   # STP: blended
            if c not in cols: cols.append(c)
        if len(cols) > 16: sys.exit(f"spin texture {k} has {len(cols)} colours - more than 4-bit")
        pal = cols + [0] * (16 - len(cols))
        im['clut_x'], im['clut_y'] = (k % 32) * 16, SPIN_CLUT_Y + k // 32
        clut[k // 32][(k % 32) * 16:(k % 32) * 16 + 16] = pal
        for y in range(im['h']):
            for x in range(im['w']):
                r, g, b, a = im['px'][y * im['w'] + x]
                c = 0 if a == 0 else (0x8000 | (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10))
                tx, ty = (y, x) if im['turn'] else (x, y)
                gx, gy = page * 256 + pk_x + tx, pk_y + ty
                tex[gy][gx // 4] |= pal.index(c) << (4 * (gx % 4))
        pk_x += sw4; shelf = max(shelf, sh)
    tex_w = (page + 1) * 64 if images else 0             # halfwords actually used
    return images, tex, tex_w, clut


def write_spin_model(blob, crash, spin_path):
    """the spin model, or None when there is no spin export"""
    if not os.path.exists(spin_path):
        print(f"no spin model ({spin_path} not found) - building without the spin")
        return None
    sd = json.load(open(spin_path))
    s_infos = {int(k): v for k, v in sd['infos'].items()}
    s_polys = sd['polys']
    s_frames = [[crash.to_tp(p) for p in game_xyz(fr)] for fr in next(iter(sd['animations'].values()))['frames']]
    nv = len(s_frames[0])
    if nv > 511: sys.exit(f"spin model has {nv} vertices - polygon indices only reach 511")
    images, tex, tex_w, clut = pack_spin_textures(s_infos, os.path.join(os.path.dirname(os.path.abspath(spin_path)), 'textures'))
    # polygons: solid parts opaque, textured bands with their own texture entry each
    s_pal, s_pidx = [], {}
    def s_ci(rgb, code):
        key = (tuple(int(v) for v in rgb), code)
        if key not in s_pidx: s_pidx[key] = len(s_pal); s_pal.append(key)
        return s_pidx[key]
    s_solid, s_bands, s_texent = [], [], []
    for pl in s_polys:
        inf = s_infos.get(pl['info'], {'type': 0, 'rgb': [128, 128, 128]})
        v = pl['v']
        if inf['type'] == 1 and '_img' in inf:
            im = images[inf['_img']]
            q = c1_uv(inf['uv_idx'])
            uvs = []
            for k in range(3):
                u, vv = q[k]
                if im['turn']: u, vv = vv, u
                uvs.append((im['u0'] + u, im['v0'] + vv))
            abr = inf.get('semi_trans', 0) & 3
            tpage = (im['page'] & 15) | (abr << 5)
            cl = (im['clut_x'] >> 4) | (im['clut_y'] << 6)
            s_texent.append(struct.pack('<BBHBBHBBH', uvs[0][0], uvs[0][1], cl, uvs[1][0], uvs[1][1], tpage, uvs[2][0], uvs[2][1], 0))
            s_bands.append((*v, s_ci(inf['rgb'], 0x36), len(s_texent) - 1))   # GT3 semi-transparent, tinted like Crash 1
        else:
            s_solid.append((*v, s_ci(inf['rgb'], 0x30)))
    if len(s_pal) > 128: sys.exit(f"spin: {len(s_pal)} colours - more than TP's 128")
    model = blob.here()
    blob.word(0xFE070200); blob.word((len(s_pal) << 16) | len(s_texent)); blob.word(0x0B040008); blob.word(0)
    blob.word(((nv * 4) << 16) | (nv * 4))
    tex_at = blob.here(); blob.word(0)
    blob.word(((nv * 4) << 16) | (nv * 4))
    col_at = blob.here(); blob.word(0)
    groups_at = blob.here(); blob.zeros(48 * 4)
    col_off = blob.here()
    for (r, g, b), code in s_pal: blob.word((code << 24) | (b << 16) | (g << 8) | r)
    te_off = blob.here()
    for e in s_texent: blob.raw(e)
    blob.align(4)
    l0 = blob.here()
    for v0, v1, v2, c in s_solid:
        blob.word((v0 << 4) | (v1 << 13) | (v2 << 22)); blob.word(c | (c << 7) | (c << 14))
    l0e = blob.here()
    for v0, v1, v2, c, te in s_bands:                # textured list; flag bit 2 = semi-transparent, as TP's own
        blob.word((v0 << 4) | (v1 << 13) | (v2 << 22) | 4); blob.word(c | (c << 7) | (c << 14) | (te << 21))
    l2e = blob.here()
    for k in range(64): blob.word(STITCH[k] if k < len(STITCH) else 0)   # seam table, as for Crash
    blob.set_ptr(tex_at, te_off)
    blob.set_ptr(col_at, col_off)
    for gi in range(8):
        for k in range(6):
            val = [l0, l0e, l0e, l0e, l0e, l2e][k] if gi < 2 else l2e
            blob.set_ptr(groups_at + 4 * (gi * 6 + k), val)
    return dict(model=model, frames=s_frames, nv=nv, solid=len(s_solid), bands=len(s_bands), colours=len(s_pal),
                images=len(images), tex=tex, tex_w=tex_w, clut=clut, clut_rows=(len(images) + 31) // 32)


# ------------------------------------------------------- 6. animation records --
def resample(src, m):
    """a cycle of len(src) frames as m frames"""
    n = len(src)
    if m == n: return src
    out = []
    for k in range(m):
        t = k * n / m; i = int(t); f = t - i; j = (i + 1) % n
        out.append([tuple(a + (b - a) * f for a, b in zip(src[i][v], src[j][v])) for v in range(len(src[i]))])
    return out


def resample_once(src, m):
    """non-looping: frame k at time k*(n-1)/(m-1), ending on the last frame"""
    n = len(src)
    if m == n: return src
    if m == 1 or n == 1: return [src[0]] * m
    out = []
    for k in range(m):
        t = k * (n - 1) / (m - 1); i = min(int(t), n - 2); f = t - i
        out.append([tuple(a + (b - a) * f for a, b in zip(src[i][v], src[i + 1][v])) for v in range(len(src[i]))])
    return out


def step(a, b): return sum(math.dist(p, q) for p, q in zip(a, b)) / len(a)


def close_loop(src):
    """Crash 1 cycles don't always join up (WiWaV: last->first ~4x a normal step): add
    in-between frames from the last back to the first until the seam is an ordinary step"""
    if len(src) < 3: return src
    steps = sorted(step(src[i], src[i + 1]) for i in range(len(src) - 1))
    med, gap = steps[len(steps) // 2], step(src[-1], src[0])
    extra = int(round(gap / med)) - 1 if med > 0 and gap > 1.5 * med else 0
    a, b = src[-1], src[0]
    return src + [[tuple(p + (q - p) * k / (extra + 1) for p, q in zip(pa, pb)) for pa, pb in zip(a, b)]
                  for k in range(1, extra + 1)]


def turned(frames, turns, m):
    """frames turned `turns` times about the vertical axis over m frames"""
    if not turns: return frames
    return [[(p[0] * math.cos(a) - p[1] * math.sin(a), p[0] * math.sin(a) + p[1] * math.cos(a), p[2]) for p in fr]
            for fr, a in ((fr, 2 * math.pi * turns * k / m) for k, fr in enumerate(frames))]


class Records:
    """writes FE03 records: frame 0 a keyframe, later frames the change from the previous,
    one word per vertex (x bits 0-10, y 11-21, z 22-31, halved), PAD frame pointers"""

    def __init__(self, blob, match):
        self.blob, self.match = blob, match
        self.clamped, self.maxr = 0, 0.0

    def emit(self, frames_f, flags):
        b, m_ = self.blob, self.match
        frames = [[tuple(even(c) for c in p) for p in fr] + [tuple(even(c) for c in fr[0])] * (m_.nv_out - m_.nj) for fr in frames_f]
        b.align(4); b.word(0xFE030300)
        rec = b.here(); m = len(frames)
        b.word((flags << 24) | 0x010000 | m)
        table_at = b.here(); b.zeros(4 * PAD)
        fas = []
        for fi, cur in enumerate(frames):
            fas.append(b.here()); b.raw(struct.pack('<6H', *LAYOUT))
            for vi, p in enumerate(cur):
                self.maxr = max(self.maxr, math.sqrt(sum(c * c for c in p)))
                val = p if fi == 0 else tuple(a - c for a, c in zip(p, frames[fi - 1][vi]))
                q = []
                for k in range(3):
                    hv = val[k] // 2
                    if hv < -LIM[k] or hv > LIM[k] - 1: self.clamped += 1; hv = max(-LIM[k], min(LIM[k] - 1, hv))
                    q.append(hv)
                b.word((q[0] & 0x7FF) | ((q[1] & 0x7FF) << 11) | ((q[2] & 0x3FF) << 22))
        for k in range(PAD): b.set_ptr(table_at + 4 * k, fas[k % m])
        return rec


def write_records(records, crash, match, rig, jim):
    """one record per distinct animation, in Jim's slot order; returns (record keys,
    their offsets, slot -> record index)"""
    jslots = {int(s): r for s, r in jim['slots'].items()}
    keys, made, slot_rec = [], {}, {}
    for s in sorted(jslots):
        jr = jim['records'][jslots[s]]
        m, flags = len(jr['frames']), jr['flags']
        if s in CRASH_OWN:                               # his own animation, timed to Jim's slot
            name, turns, loop = CRASH_OWN[s]
            key = ('crash', name, m, turns, loop, flags, jslots[s])
            if key not in made:
                src = crash.frames(name)
                rs = turned(resample(close_loop(src), m) if loop else resample_once(src, m), turns, m)
                made[key] = records.emit([match.assemble(fr, jf) for fr, jf in zip(rs, jr['frames'])], flags)
                keys.append(key)
        else:                                            # Jim's animation on Crash's skeleton
            key = ('jim', jslots[s], s if s in crash_bones.HAND_TWEAK else None)
            if key not in made:
                poses = rig.retarget_record(jr['frames'], s)
                made[key] = records.emit([match.assemble(pc, jf) for pc, jf in zip(poses, jr['frames'])], flags)
                keys.append(key)
        slot_rec[s] = keys.index(key)
    return keys, made, slot_rec, jslots


# ----------------------------------------------------------- 7. the spin block --
def write_spin_block(blob, records, sp, jim, jslots):
    """Frames: one per game tick, absolute positions (s16 x, y, z, pad) for all the spin
    model's vertices; the plugin writes them into Crash's vertex buffer while he spins.
    Hold records: the spin's first pose, zero changes, for the ground slots. Then the VRAM
    images and the block the plugin reads (docs/FORMATS.md). Returns the block's offset."""
    full = turned(resample(sp['frames'], SPIN_TICKS), SPIN_TURNS, SPIN_TICKS)
    blob.align(4)
    frames_off = blob.here()
    for fr in full:
        for p in fr:
            q = [even(c) for c in p]
            records.maxr = max(records.maxr, math.sqrt(sum(c * c for c in q)))
            blob.raw(struct.pack('<hhhh', q[0], q[1], q[2], 0))
    holds = {}
    for s in GROUND_SLOTS:
        if s not in jslots: continue
        jr = jim['records'][jslots[s]]
        key = (len(jr['frames']), jr['flags'])
        if key not in holds: holds[key] = records.emit([full[0]] * key[0], key[1])
    blob.align(4)
    tex_img = blob.here()                                # VRAM images: textures, then palettes
    for row in sp['tex']: blob.raw(struct.pack(f"<{sp['tex_w']}H", *row[:sp['tex_w']]))
    clut_img = blob.here()
    for row in sp['clut'][:sp['clut_rows']]: blob.raw(struct.pack('<512H', *row))
    blob.align(4)
    block = blob.here()
    blob.word(0x4E495053)                                # 'SPIN'
    blob.ptr(sp['model']); blob.ptr(frames_off)
    blob.word(len(full)); blob.word(SPIN_TICKS)
    gs = [s for s in GROUND_SLOTS if s in jslots]
    blob.word(len(gs))
    for s in gs:
        jr = jim['records'][jslots[s]]
        blob.word(s); blob.ptr(holds[(len(jr['frames']), jr['flags'])])
    blob.word(sp['nv'])                                  # v5: the spin model's vertex count
    blob.word(2)                                         # VRAM images: (y << 16 | x), (h << 16 | w), data
    blob.word((SPIN_TEX_Y << 16) | 0);  blob.word((16 << 16) | sp['tex_w']); blob.ptr(tex_img)
    blob.word((SPIN_CLUT_Y << 16) | 0); blob.word((sp['clut_rows'] << 16) | 512); blob.ptr(clut_img)
    print(f"spin: {sp['nv']} vertices, {sp['solid']} solid + {sp['bands']} textured triangles, {sp['colours']} colours, "
          f"{sp['images']} textures in {sp['tex_w']} x 16 of VRAM; {len(full)} frames ({SPIN_TICKS} ticks, {SPIN_TURNS} turns), "
          f"ground slots {gs}")
    return block


# ------------------------------------------------------------------------ main --
def main(src, jim_path, dst):
    crash = CrashSpace(src)
    jim = json.load(open(jim_path))
    match = Match(crash, jim)
    rig = make_rig(crash, jim, jim_path)
    tris, palette = triangles(crash, match)

    blob = Blob()
    blob.zeros(48)                                       # the header, filled in last
    model_off = write_model(blob, tris, palette, match.nv_out)
    spin_path = os.environ.get('TPCR_SPIN', os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(src))), 'spin', 'crash.json'))
    sp = write_spin_model(blob, crash, spin_path)
    records = Records(blob, match)
    keys, made, slot_rec, jslots = write_records(records, crash, match, rig, jim)
    blob.align(4)
    spin_block = write_spin_block(blob, records, sp, jim, jslots) if sp else 0

    anim_table = blob.here()
    for key in keys: blob.ptr(made[key])
    nslots = jim['nslots']
    slot_map = blob.here()
    blob.raw(bytes(slot_rec.get(s, 0xFF) for s in range(nslots)))
    blob.align(4)
    reloc_off = blob.here()
    for r in list(blob.relocs): blob.word(r)
    struct.pack_into('<4sIIIIIIIIIII', blob.data, 0, b'TPCR', TPCR_VERSION, match.nv_out, model_off, len(keys), anim_table,
                     slot_map, len(blob.relocs), reloc_off, int(records.maxr) + 8, nslots, spin_block)
    open(dst, 'wb').write(blob.data)

    own = sum(1 for k in keys if k[0] == 'crash')
    print(f"{match.nv_out} vertices ({len(match.body)} drawn + {len(match.anchors)} Jim anchors + 1 spare, simplified from "
          f"{match.nc_full}; matched to Jim's {match.nj}, rms {match.rms:.1f} units), {len(tris)} triangles, "
          f"{len(palette)} colours; Jim's animations retargeted by: bones")
    print(f"{len(keys)} animation records: {len(keys) - own} retargeted from Jim, {own} Crash's own; "
          f"{len(slot_rec)} of {nslots} slots mapped")
    print(f"clamped values: {records.clamped}; bounding radius {int(records.maxr)}; blob {len(blob.data)} bytes, "
          f"{len(blob.relocs)} relocations -> {dst}")


if __name__ == '__main__':
    if len(sys.argv) != 4 or not sys.argv[3].lower().endswith('.bin'): sys.exit("usage: crash_to_tp.py <crash.json> <jim.json> <out .bin>")
    main(*sys.argv[1:4])
