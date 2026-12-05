# crash_space.py - Crash Bandicoot as the Treasure Planet tools see him.
#
# His model comes from crash.json (crash1_export.py, from the Crash 1 disc): polygons,
# colour/texture infos, and every animation frame in Crash 1's own coordinates.
# CrashSpace places him in Treasure Planet's space - z up, standing on z = 0, centred,
# TARGET_HEIGHT tall, turned YAW_DEG to face the way Jim faces - and bakes his colours:
# each textured part takes its texture's average colour, and each corner is lit by its
# rest-pose normal against LIGHT, rounded to one of the LEVELS brightness steps.
#
# Shared by crash_to_tp.py (on foot) and crash_ride.py (the races), so he is the same
# shape and colour in both.
import json, math, os, struct, zlib

TARGET_HEIGHT = 280                   # his standing height in TP units
YAW_DEG = 90                          # turn about the vertical axis so he faces Jim's way
LIGHT = (0.35, -0.55, 0.75)           # baked light direction (normalised below)
LEVELS = (0.55, 0.75, 0.95, 1.15)     # the brightness steps a colour can take
REST = 'WiS1V'                        # the animation whose first frame is his rest pose


def png_rgba(path):
    """(w, h, [(r, g, b, a), ...]) of a PNG written by crash1_export.py (8-bit RGBA, filter 0)"""
    data = open(path, 'rb').read()
    w, h = struct.unpack('>II', data[16:24])
    idat, p = b'', 8
    while p < len(data):
        ln, typ = struct.unpack('>I4s', data[p:p + 8])
        if typ == b'IDAT': idat += data[p + 8:p + 8 + ln]
        p += 12 + ln
    raw, px = zlib.decompress(idat), []
    for y in range(h):
        row = raw[y * (w * 4 + 1) + 1:(y + 1) * (w * 4 + 1)]
        px += [tuple(row[4 * x:4 * x + 4]) for x in range(w)]
    return w, h, px


def png_average(path):
    """the average colour [r, g, b] of a PNG's non-transparent pixels"""
    w, h, px = png_rgba(path)
    s, n = [0, 0, 0], 0
    for r, g, b, a in px:
        if a: s[0] += r; s[1] += g; s[2] += b; n += 1
    return [v // max(n, 1) for v in s]


def game_xyz(frame):
    """one frame of crash.json in Crash 1's units (y up)"""
    fx, fy, fz = frame['offset']
    return [((fx - 128 + x) * 4, (fy - 128 + y) * 4, (fz - 128 + z) * 4) for x, y, z, *_ in frame['verts']]


def lit(rgb, lvl):
    """a colour at brightness step lvl"""
    return tuple(min(255, int(v * LEVELS[lvl])) for v in rgb)


class CrashSpace:
    def __init__(self, path):
        d = json.load(open(path))
        self.infos = {int(k): v for k, v in d['infos'].items()}
        self.polys = d['polys']
        self.anims = d['animations']
        self.tex_dir = os.path.join(os.path.dirname(os.path.abspath(path)), 'textures')
        # placement, from the rest pose
        ref = game_xyz(self.anims[REST]['frames'][0])
        ys = [p[1] for p in ref]
        self.ground, height = min(ys), max(ys) - min(ys)
        self.scale = TARGET_HEIGHT / height
        self.cx = (min(p[0] for p in ref) + max(p[0] for p in ref)) / 2
        self.cz = (min(p[2] for p in ref) + max(p[2] for p in ref)) / 2
        self._cy, self._sy = math.cos(math.radians(YAW_DEG)), math.sin(math.radians(YAW_DEG))
        self.rest = [self.to_tp(p) for p in ref]
        # colours: a texture's average, or the info's own colour
        self.base = {}
        for wi, info in self.infos.items():
            png = os.path.join(self.tex_dir, f'ti{wi:03d}.png')
            self.base[wi] = png_average(png) if info['type'] == 1 and os.path.exists(png) else info['rgb']
        # rest-pose normals for the lighting, turned like the vertices
        ln = math.sqrt(sum(c * c for c in LIGHT))
        self.light = tuple(c / ln for c in LIGHT)
        self.normals = []
        for x, y, z, nx, ny, nz in self.anims[REST]['frames'][0]['verts']:
            n0 = (nx, -nz, ny)
            n = (n0[0] * self._cy - n0[1] * self._sy, n0[0] * self._sy + n0[1] * self._cy, n0[2])
            m = math.sqrt(sum(c * c for c in n)) or 1.0
            self.normals.append(tuple(c / m for c in n))

    def to_tp(self, p):
        """a Crash 1 point (y up) in Treasure Planet's space (z up)"""
        x, y, z = p
        X, Y = (x - self.cx) * self.scale, -(z - self.cz) * self.scale
        return (X * self._cy - Y * self._sy, X * self._sy + Y * self._cy, (y - self.ground) * self.scale)

    def frames(self, name):
        """every frame of one of his animations, in TP space"""
        return [[self.to_tp(p) for p in game_xyz(fr)] for fr in self.anims[name]['frames']]

    def level_for(self, v):
        """the brightness step of his vertex v (original numbering) under the light"""
        i = 0.55 + 0.6 * max(0.0, sum(a * b for a, b in zip(self.normals[v], self.light)))
        return min(range(len(LEVELS)), key=lambda k: abs(LEVELS[k] - i))

    def colour(self, info):
        """the base colour of a polygon's info"""
        return self.base.get(info, [128, 128, 128])
