# tp_customlevel.py - build a custom level from a description: its own files on the disc, its own
# entry in the title Warp picker and in Level Select, no stock level changed.
#   python tools\levels\tp_customlevel.py <disc folder> tools\levels\cortex_power_1.toml
#          --nsf S0000003.NSF --package <folder>\treasureplanet.cortex-power-1\1.0.0
# (tools/crash/make_crash.py does this from the two discs.) <disc folder>: Treasure Planet's files as on
# the disc; the donor's .INF and .WAD are enough. The package goes with any image of the disc. With
#          --disc-image <the disc's .cue> --like <a package's manifest.toml>
# the level becomes one feature of a package that holds several, for that image only.
#
# A description (TOML; cortex_power_1.toml is one):
#   id    = "test-room"        the level's feature in its package (a feature of the same id there is replaced)
#   name  = "Test Room"        its name in both menus (24 characters at most)
#   file  = "TESTROOM"         its files on the disc: \D1\TESTROOM.WAD and \D1\TESTROOM.INF
#   donor = "LEVEL1"           the level whose code runs it (its BIN) and whose files are its base:
#                              Jim, the HUD, the generic objects; the world, the points, the
#                              placements are the level's own
#   [source]                   what the level is made of:
#   kind = "testroom"          a test room, and
#   kind = "gltf"              a scene from Blender: their builders (tp_testroom.py, tp_meshlevel.py) are not
#                              in the public source yet
#   kind = "crash1"            a Crash 1 level (tp_crashlevel.py): nsf = "...S0000003.NSF",
#                              scale = 0.3125 (optional), sections = 2 (optional: at most this
#                              many, from the start; by default as many as fit the donor's world),
#                              simplify = 128 (optional: merge the drawn mesh's vertices on a grid
#                              this many units wide - fewer, larger polygons; collision stays exact),
#                              detail = 0.15 (optional: the fraction of Crash's triangles drawn;
#                              the same triangles are solid - tp_crashlevel.py, versions 2 and 3);
#                              full = true: the whole level with nothing left out, in a scenery file
#                              of its own, \D1\TESTROOM.GEO, that src/mods/tp_scene.c draws and makes
#                              solid (tp_crashscene.py; only nsf and scale count then);
#                              things = true: with Crash's crates, doors, robots, platforms, sounds and
#                              music in that file too (tp_crashthings.py; src/mods/tp_things.c runs them);
#                              loading = true: Crash's loading picture for this level, from the .NSD
#                              beside the .NSF, in place of the donor's
#   draw_distance = 12000      optional: how far the game draws scenery, in world units (the donor's
#                              own by default: Level 1 32000, Level 2 24000) - shorter draws less
#   [spawn]                    optional - Jim's start: at = [x, y, z] (point -1) and facing = [dx, dy]
#                              (point -2 is 240 units that way); by default the donor's own start;
#                              the level is built around it either way
#
# The level's files are the donor's WAD and INF with its own world, points and placement file; the
# package gets them as [[disc_file]] (placed by the runtime in BLANK.BIN's space, [[disc_pool]]) and
# a [[record]] kind = "level" (name, wad, inf, donor slot) that the game plugin lists in both menus.
# Inside the WAD, the donor's own files are renamed after the level (LEVEL1.PAK -> TESTROOM.PAK, and
# its .LPF, .C00-.C03, .VOF): the game opens <record name>.PAK (pakfile.c), <WAD name>.VOF and
# .C00-.C03 (the WAD's own name with its extension swapped, 0x80075460) and the record's .LPF, and
# the game plugin makes the record's name and placement file the level's.
#
# Its LEVEL.PAR is the donor's with every zone mask set. The game draws a scenery object only
# when the current zone's mask (LEVEL.PAR, loaded at 0x800C5424: a word, then 100 masks of 256
# bits for zones 100-199 at 0x800C5428, and a second set at 0x800C60A8; the current zone's at
# 0x800B625C) has the bit of the object's id's low byte (the culling pass, 0x8001A444). The
# donor's masks are for its own objects, so in a custom level they hid most of the scenery.
# A custom level's objects are drawn from anywhere; the renderer still culls by view and distance.
# LEVEL.PAR also holds the draw distance (PAR_FAR, copied to 0x80010004 at load: the culling pass
# drops an object whose near side is beyond it), set from the description's draw_distance.
#
# The donor's own code still runs its scripted setup, creating its objects at the donor's named
# points (the LEVEL entry's second record, tp_points.py) by id: in a custom level they floated where
# the donor had them. So every named point moves out of sight (AWAY, at its own height) except the
# start and the spot Jim faces; a donor's other entrances (negative ids in start/facing pairs) become
# the level's own start and facing. Ids 65000 to 65199, read as -536 to -337, are no entrances: LEVEL2's
# code (800E7C08) makes a checkpoint pad of each even one, facing the odd one after it. Taken for an
# entrance, one stood in front of the start of every custom level ("Checkpoint!", until 2026-12-28). A zip line's two ends (ids 3000-3999: an
# even id and the next, paired by the level start, EXE 0x80048FB0) keep their distance apart: both
# on AWAY made it "ZERO LENGTH ZIP LINE", a warning, and the game waits on its notice screen (a green
# box) for Start - every custom level on donor LEVEL1 stopped there (2026-12-06).
import math, os, re, struct, sys, tomllib
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), 'crash'))
from tp_lpf import inf_entries
from tp_lpf_patch import find_level
import tp_crashtex, tp_lpf, tp_package, tp_points, tp_world

NAME_MAX = 24
PAR_MASKS = (4, 4 + 2 * 100 * 32)          # LEVEL.PAR: the two sets of zone masks (bytes from, to)
PAR_FAR = 0x1904 + 12                      # LEVEL.PAR: u32 the draw distance
PAR_BACK = 0x1904 + 16                     # LEVEL.PAR: u8 r, g, b behind everything
PADS = range(65000 - 65536, 65200 - 65536)  # the donor's checkpoint pads (even) and which way they face (odd): its own code makes a pad of each
AWAY = (32000, 32000)                      # where the donor's other named points go (x, y)
ZIP_IDS = range(3000, 4000)                # zip lines' ends (see the header)


def load(path):
    d = tomllib.load(open(path, 'rb'))
    for k in ('id', 'name', 'file', 'donor'):
        if k not in d: sys.exit(f'{path}: needs {k}')
    if not d['file'].isalnum() or not d['file'].isupper() or len(d['file']) > 8:
        sys.exit(f'{path}: file must be up to 8 upper-case letters and digits')
    if len(d['name']) > NAME_MAX: sys.exit(f'{path}: name is over {NAME_MAX} characters')
    if not d['donor'].upper().startswith('LEVEL'): sys.exit(f'{path}: donor must be a level (LEVEL1 to LEVEL14)')
    d['slot'] = int(d['donor'][5:]) + 4                      # LEVELn is slot n + 4 (tp_game.h TP_SLOT_*)
    if not 5 <= d['slot'] <= 18: sys.exit(f'{path}: donor must be LEVEL1 to LEVEL14')
    d.setdefault('source', {}).setdefault('kind', 'testroom')
    return d


def with_draw_distance(par, distance):
    """LEVEL.PAR with its draw distance set (see the header)"""
    old = struct.unpack_from('<I', par, PAR_FAR)[0]
    if not 1000 <= old <= 40000: sys.exit(f'LEVEL.PAR\'s draw distance reads {old}: not the layout this expects')
    if not 2000 <= distance <= 32767: sys.exit(f'draw_distance {distance}: give 2000 to 32767')
    out = bytearray(par)
    struct.pack_into('<I', out, PAR_FAR, distance)
    return bytes(out)


def points_away(pak, at, face):
    """the PAK with every named point but the start and the spot faced moved out of sight (see the
    header): the start (-1) and facing (-2) to at and face, the other entrances (odd negative ids
    their start, even their facing) too, but not the checkpoint pads (PADS), everything else to AWAY at its own height; a zip line's end
    as far from AWAY as from its start, so the line keeps its length"""
    p_at, r = tp_points.points_at(pak)
    ncam, count = struct.unpack_from('<2H', r, 4)
    o = p_at + 12 + 36 * ncam
    out = bytearray(pak)
    pts = [struct.unpack_from('<4h', out, o + 8 * k) for k in range(count)]
    zip_start = {pid: (x, y) for x, y, z, pid in pts if pid in ZIP_IDS and pid % 2 == 0}
    for k, (x, y, z, pid) in enumerate(pts):
        if pid in PADS: new = (AWAY[0], AWAY[1] - 240 * (pid % 2), z)
        elif pid < 0: new = at if pid % 2 else face
        elif pid in ZIP_IDS and pid - pid % 2 in zip_start:
            sx, sy = zip_start[pid - pid % 2]
            new = (AWAY[0] - abs(x - sx), AWAY[1] - abs(y - sy), z)
        else: new = (*AWAY, z)
        struct.pack_into('<3h', out, o + 8 * k, *(int(v) for v in new))
    return bytes(out), count


def all_visible(par):
    """the donor's LEVEL.PAR with every zone mask set (see the header)"""
    if len(par) < PAR_MASKS[1]: sys.exit(f'LEVEL.PAR is {len(par)} bytes, shorter than its zone masks')
    return par[:PAR_MASKS[0]] + b'\xff' * (PAR_MASKS[1] - PAR_MASKS[0]) + par[PAR_MASKS[1]:]


def renamed(inf, old, new):
    """the INF (24-byte entries: u32 sector, u32 size, 16-byte name) with every file named
    <old>.<ext> renamed <new>.<ext>"""
    out = bytearray(inf)
    for k in range(len(inf) // 24):
        name = inf[24 * k + 8:24 * k + 24].split(b'\0')[0].decode('latin1')
        base, dot, ext = name.partition('.')
        if dot and base.upper() == old.upper():
            out[24 * k + 8:24 * k + 24] = f'{new}.{ext}'.encode('latin1').ljust(16, b'\0')
    return bytes(out)


def spawn_of(d, pts):
    """Jim's start (point -1) and the spot he faces (point -2)"""
    sp = d.get('spawn', {})
    at = tuple(sp.get('at', pts[-1]))
    if 'facing' in sp:
        dx, dy = sp['facing']
        l = math.hypot(dx, dy) or 1
        face = (round(at[0] + 240 * dx / l), round(at[1] + 240 * dy / l), at[2])
    elif 'at' in sp:
        face = (at[0] + pts[-2][0] - pts[-1][0], at[1] + pts[-2][1] - pts[-1][1], at[2])
    else:
        face = tuple(pts[-2])
    return at, face


def build_testroom(d, m, lpf, at):
    import tp_testroom
    cx, cy, z0 = at
    new_lpf, placed = tp_testroom.placements(lpf, m, cx, cy, z0)    # heights on the donor's own ground
    R, textures = tp_testroom.build(m, cx, cy, z0)
    ntri = tp_testroom.assemble(m, R)
    return new_lpf, f'test room: {len(m["objects"])} objects, {ntri} ground triangles, {len(placed)} placements'


def build_crash1(d, m, lpf, at, budget, desc_dir, pages):
    import tp_crashlevel as T, crash1_world as CW, crash1_zones as CZ
    src = d['source']
    if 'collision_detail' in src: print('collision_detail is no longer used: the drawn triangles are the solid ones')
    nsf = src['nsf'] if os.path.isabs(src['nsf']) else os.path.join(desc_dir, src['nsf'])
    scale = float(src.get('scale', T.SCALE))
    if src.get('full'): return build_scenery(m, lpf, at, nsf, scale, pages, bool(src.get('things')))
    entries, tpages = CW.level_from_files(nsf)
    S = {n: s for n, s in CW.sections(entries).items() if not s['backdrop']}
    ents = [e for z in CZ.zones(entries).values() for e in z['entities']]
    start = next((e['points'][0] for e in ents if e['type'] == 0), None)
    if start is None: sys.exit('the Crash level has no start')
    floor = CZ.floor_finder(CW.sections(entries))(*start)
    place = T.placer(start, floor, at, scale)
    order = sorted(S, key=lambda n: -S[n]['trans'][2])
    base = tp_world.write(m)
    chosen, built = [], None
    for n in order[:int(src.get('sections', len(order)))]:  # as many sections as fit the donor's world
        mm = tp_world.read(base)
        tex, links = T.host_texture(mm)
        try:
            stats = T.build(mm, S, chosen + [n], place, tex, links, int(src.get('simplify', 0)), float(src.get('detail', T.DETAIL)),
                            tpages if src.get('textures', True) else None, bool(src.get('void', True)),
                            tuple(int(c) for c in src.get('fog', (0, 0, 0))))
            size = len(tp_world.write(mm))
        except (ValueError, struct.error):
            break                                               # past the world's range: the sections so far
        if size > budget: break
        chosen.append(n); built = (mm, stats)
    if not built: sys.exit('not even the first section fits')
    mm, (ntri, nquad, solid, ncol, dens) = built
    V = [struct.unpack_from('<3h', v) for v in mm['vertices']]
    if min(v[0] for v in V) < 0 or min(v[1] for v in V) < 0 or max(v[0] for v in V) > 32767 or max(v[1] for v in V) > 32767 \
            or min(v[2] for v in V) < 0 or max(v[2] for v in V) > 16383:
        sys.exit('the level leaves the world\'s range here - give [spawn] at, or a smaller scale')
    extent = (min(v[0] for v in V), min(v[1] for v in V), max(v[0] for v in V), max(v[1] for v in V))
    new_lpf, placed = T.placements(lpf, ents, place, extent)
    m.clear(); m.update(mm)
    return new_lpf, (f'Crash 1 {os.path.basename(nsf)}: sections {", ".join(chosen)} at scale {scale:g}, {nquad} quads + {ntri} triangles '
                     f'in {len(mm["objects"])} objects, '
                     f'{solid} collision, {ncol} colours; {placed["crates"]} crates, {placed["pickups"]} pickups; '
                     + T.density_text(dens))


def build_scenery(m, lpf, at, nsf, scale, pages, things=False):
    """a whole Crash 1 level at full detail: its scenery file (tp_crashscene.py) and a world record without
    scenery, whose collision tables the plugin fills. pages: the donor's page files, (x, y, w, h) each; things: with
    Crash's own crates, doors, robots and so on (tp_things.c) in place of Treasure Planet's crates and pickups"""
    import tp_crashlevel as T, tp_crashscene as K
    extra = K.spare_page(pages)
    free = K.free_vram(m, extra)
    if things: free += [e for e in K.EMPTY if not any(e[0] < x + w and x < e[0] + e[2] and e[1] < y + h and y < e[1] + e[3] for x, y, w, h in pages)]
    level = int(re.sub(r'\D', '', os.path.basename(nsf)) or '0', 16)
    geo, edits, ents, place, box, what = K.build(nsf, at, scale, free, things, level)
    if min(box[:3]) < 0 or max(box[3:5]) > 32767 or box[5] > 16383:
        sys.exit('the level leaves the world\'s range here - give [spawn] at, or a smaller scale')
    new_lpf, placed = T.placements(lpf, [] if things else ents, place, (box[0], box[1], box[3], box[4]), K.CZ.CRATE_SIZE * scale)
    K.slots(m)
    m['scenery'] = geo
    if not things: m['vram_edits'], m['vram_page'] = edits, extra  # else the plugin loads them itself
    return new_lpf, (f'Crash 1 {os.path.basename(nsf)} at scale {scale:g}: {what}; {placed["crates"]} crates, {placed["pickups"]} pickups')


def build_gltf(d, m, lpf, budget, desc_dir):
    import tp_gltf, tp_meshlevel as K
    src = d['source']
    path = src['gltf'] if os.path.isabs(src['gltf']) else os.path.join(desc_dir, src['gltf'])
    scene = tp_gltf.read(path)
    r = K.build(m, scene, float(src.get('scale', K.SCALE)), tuple(src.get('origin', K.ORIGIN)), int(src.get('texture_size', K.TEX_SIZE)),
                int(src.get('max_edge', K.MAX_EDGE)), tuple(int(c) for c in src.get('fog', (0, 0, 0))), bool(src.get('shade', True)))
    size = len(tp_world.write(m))
    if size > budget: sys.exit(f"the level's world is {size} bytes, the donor's holds {budget}: fewer triangles, or a larger max_edge")
    new_lpf, placed = K.placements(lpf, r['markers'])
    c = r['counts']
    what = (f'glTF {os.path.basename(path)}: {c["triangles"]} triangles in {c["objects"]} objects, {c["solid"]} solid, '
            f'{c["textures"]} textures ({c["palettes"]} palettes), {c["colours"]} colours; {c["repeating faces cut"]} faces cut at '
            f'texture repeats, {c["long edges split"]} long-edge splits; {placed["crates"]} crates, {placed["pickups"]} pickups')
    return new_lpf, what, r['start'], r['facing']


def main(argv):
    a, opt, i = argv[1:], {}, 2
    if len(a) < 2: sys.exit('usage: tp_customlevel.py <disc folder> <level.toml> --package <folder> [--nsf <Crash 1 level>]\n'
                            '       [--disc-image <cue|bin> --like <manifest.toml>]   both: into a package pinned to that image')
    disc, desc = a[0], a[1]
    while i < len(a):
        if a[i] in ('--disc-image', '--like', '--package', '--nsf') and i + 1 < len(a): opt[a[i][2:]] = a[i + 1]; i += 2
        else: sys.exit(f'unknown option {a[i]}')
    if 'package' not in opt: sys.exit('need --package')
    if ('disc-image' in opt) != ('like' in opt): sys.exit('--disc-image and --like go together')
    d = load(desc)
    if 'nsf' in opt: d['source']['nsf'] = os.path.abspath(opt['nsf'])
    inf_path, wad_path, wad_rel = find_level(disc, d['donor'].upper())
    inf, wad = open(inf_path, 'rb').read(), open(wad_path, 'rb').read()
    files = list(inf_entries(inf))
    pname, poff, psize = next(e for e in files if e[0].upper().endswith('.PAK'))
    lname, loff, lsize = next(e for e in files if e[0].upper().endswith('.LPF'))
    pak, lpf = wad[poff:poff + psize], wad[loff:loff + lsize]
    at_rec, rec = tp_world.world_record(pak)
    m = tp_world.read(rec)
    if tp_world.write(m) != rec: sys.exit(f'{d["donor"]}: its world does not rebuild byte for byte; not building on it')
    cf = {n: wad[o:o + s] for n, o, s in files if n.upper()[-4:-1] == '.C0'}
    vram, rects = tp_lpf.vram_from(cf)                                # the level's pictures: one rectangle a page file
    pts = {q['id']: q['pos'] for q in tp_points.read_points(tp_points.points_record(pak))['points']}
    at, face = spawn_of(d, pts)
    kind = d['source']['kind']
    if kind == 'testroom': new_lpf, what = build_testroom(d, m, lpf, at)
    elif kind == 'crash1': new_lpf, what = build_crash1(d, m, lpf, at, len(rec), os.path.dirname(os.path.abspath(desc)), [r[1:] for r in rects])
    elif kind == 'gltf': new_lpf, what, at, face = build_gltf(d, m, lpf, len(rec), os.path.dirname(os.path.abspath(desc)))
    else: sys.exit(f'unknown source kind {kind}')
    new_rec = tp_world.write(m)
    if tp_world.write(tp_world.read(new_rec)) != new_rec: sys.exit('the new world does not rebuild byte for byte')
    new_pak, npoints = points_away(tp_world.pak_with_world(pak, new_rec), at, face)
    inf1, wad1 = tp_world.wad_with_file(inf, wad, pname, new_pak)
    new_inf, new_wad = tp_world.wad_with_file(inf1, wad1, lname, new_lpf)
    par = next((wad[o:o + s] for n, o, s in files if n.upper() == 'LEVEL.PAR'), None)
    if par is None: sys.exit(f'{d["donor"]} has no LEVEL.PAR')
    par = all_visible(par)                                           # every object visible
    if 'draw_distance' in d: par = with_draw_distance(par, int(d['draw_distance']))
    scenery = m.pop('scenery', None)                                  # the scenery file of a whole Crash level
    if scenery: par = par[:PAR_BACK] + bytes(3) + par[PAR_BACK + 3:]  # black until the plugin draws the first picture
    new_inf, new_wad = tp_world.wad_with_file(new_inf, new_wad, 'LEVEL.PAR', par)
    edits = m.pop('vram_edits', None)                                 # a Crash level's own textures (tp_crashtex.py)
    if edits:
        tp_crashtex.apply(vram, edits)
        extra = m.pop('vram_page', None)                              # a page file more, where the donor has none
        if extra: rects.append((f'{pname[:-4]}.C{len(rects):02d}', *extra))
        for name, x, y, w, h in rects:                                # the first number: how many there are
            rows = b''.join(bytes(vram[2 * ((y + r) * 1024 + x):2 * ((y + r) * 1024 + x + w)]) for r in range(h))
            new_inf, new_wad = tp_world.wad_with_file(new_inf, new_wad, name, struct.pack('<I4H', len(rects), x, y, w, h) + rows)
    if d['source'].get('loading'):                                    # its own loading picture, in place of the donor's
        name = next(n for n, o, s in files if n.upper().endswith('.R16'))
        new_inf, new_wad = tp_world.wad_with_file(new_inf, new_wad, name, tp_crashtex.loading_picture(d['source']['nsf'][:-3] + 'NSD'))
    new_inf = renamed(new_inf, d['donor'].upper(), d['file'])        # the level's own names inside
    print(f'{d["name"]}: {what}; world {len(rec)} -> {len(new_rec)} bytes; Jim starts at {at} facing {face}; '
          f'code from {d["donor"].upper()} (slot {d["slot"]}); {npoints - 2} of the donor\'s points moved out of sight; '
          f'draws to {struct.unpack_from("<I", par, PAR_FAR)[0]}')
    f = d['file']
    files = [(f'D1/{f}.WAD', new_wad), (f'D1/{f}.INF', new_inf)]
    record = {'name': d['name'], 'wad': f'\\D1\\{f}.WAD;1', 'inf': f'\\D1\\{f}.INF;1', 'donor': d['slot']}
    if scenery: files.append((f'D1/{f}.GEO', scenery)); record['scenery'] = f'\\D1\\{f}.GEO;1'
    if d['source'].get('things'): record['music'] = 'own'                            # with its things come its sounds and songs (tp_tunes.c)
    tp_package.write_level(opt.get('disc-image'), opt.get('like'), opt['package'], d['id'], d['name'],
                           d.get('description', f'{d["name"]}: a custom level (tools/levels/tp_customlevel.py, {os.path.basename(desc)})'),
                           files, record, d.get('needs', ()))


if __name__ == '__main__':
    main(sys.argv)
