# crash1_world.py - a Crash 1 level's scenery (WGEO, entry type 3) read the way the game reads it,
# with its textures. Formats from the c1 decompilation: src/formats/wgeo.h, src/geom.h (texinfo2 =
# a colinfo, then one rgninfo per texture animation frame), src/gfx.c (how sections are placed).
#   header: s32 trans x, y, z; u32 polygon, vertex, texinfo-word and page counts; u32 is_backdrop
#           (the sky: drawn around the camera); 8 texture page names; then the texinfo words
#   polygon (2 words): first word anim_phase 0-4, tpag_idx 5-7 (into the header's pages),
#           tinf_idx 8-19 (word index into the texinfos), corner c 20-31; second word anim_mask 1-4,
#           anim_period 5-7, corner b 8-19, corner a 20-31
#   vertex (8 bytes): r, g, b, z bits 3-10; u16 fx:1, z bits 11-12, x:13; u16 z bits 13-15, y:13 -
#           kept here in units of 8 (the renderer multiplies by 8), so a world position is trans + vertex
# Axes: Crash's y points up - gravity lowers it (gool.c: velocity.y -= 4000, terminal -750) - and its
# world is right-handed: the camera matrix (gfx.c: rotation rows scaled 1, -5/8, -1) has no mirror in
# it and screen space (x right, y down, depth in) is right-handed. So facing +z, +x is on the left.
# Treasure Planet's world is left-handed: z up and, facing +y, +x on the left. One handedness to the
# other takes exactly one mirror, so to_tp() maps Crash (x, y, z) to Treasure Planet (x, z, y): along
# the level stays along it, up stays up, and left stays left.
# Scenery is drawn from both sides (only models are back-face culled in the game).
# Check a level (from the game's .cue, or an extracted .NSF next to its .NSD):
#   python tools\crash\crash1_world.py "Crash Bandicoot (USA).cue" S0000003
#   python tools\crash\crash1_world.py <extracted files>\S0\S0000003.NSF
import os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from crash1_common import Disc, eid_name, load_level, parse_nsf, colinfo, rgninfo, texture_region

def s16(v): return v - 0x10000 if v & 0x8000 else v

def vertex(r):
    x = s16(struct.unpack_from('<H', r, 4)[0] & 0xFFF8)
    y = s16(struct.unpack_from('<H', r, 6)[0] & 0xFFF8)
    z = s16(((r[6] & 7) << 13) | (((r[4] & 6) >> 1) << 11) | (r[3] << 3))
    return {'pos': (x, y, z), 'rgb': (r[0], r[1], r[2]), 'fx': r[4] & 1}

def polygon(r):
    w0, w1 = struct.unpack_from('<2I', r, 0)
    return {'corners': ((w1 >> 20) & 0xFFF, (w1 >> 8) & 0xFFF, (w0 >> 20) & 0xFFF),     # a, b, c
            'tinf': (w0 >> 8) & 0xFFF, 'tpag': (w0 >> 5) & 7, 'anim_phase': w0 & 31,
            'anim_period': (w1 >> 5) & 7, 'anim_mask': (w1 >> 1) & 15}

def section(items):
    info, pol, ver = items[0], items[1], items[2]
    tx, ty, tz, npol, nver, ntinf, npag, backdrop = struct.unpack_from('<3i5I', info, 0)
    return {'trans': (tx, ty, tz), 'backdrop': backdrop,
            'pages': [eid_name(e) for e in struct.unpack_from('<8I', info, 0x20)[:npag]],
            'words': struct.unpack_from(f'<{ntinf}I', info, 0x40),
            'vertices': [vertex(ver[8 * k:8 * k + 8]) for k in range(nver)],
            'polygons': [polygon(pol[8 * k:8 * k + 8]) for k in range(npol)]}

def sections(entries):
    """{name: section} for every scenery entry of a level's entries (crash1_common.parse_nsf)"""
    return {n: section(items) for n, (t, items) in entries.items() if t == 3 and len(items) >= 3}

def to_tp(x, y, z):
    """a Crash world position as Treasure Planet axes (see the header)"""
    return x, z, y

def world_positions(s):
    """a section's vertices in Crash world coordinates (trans + vertex)"""
    tx, ty, tz = s['trans']
    return [(tx + v['pos'][0], ty + v['pos'][1], tz + v['pos'][2]) for v in s['vertices']]

def texture_of(s, p):
    """a polygon's texture as (page name, colinfo, rgninfo), or None when it is drawn in its vertex
    colours only (or names a region outside the 600-entry uv_map). An animated texture gives the region
    the game shows at time 0: frame (anim_phase + counter >> anim_period) & (anim_mask * 2 + 1)."""
    col = colinfo(s['words'][p['tinf']])
    if not col['textured'] or p['tpag'] >= len(s['pages']): return None
    frame = p['anim_phase'] & ((p['anim_mask'] << 1) | 1) if p['anim_mask'] else 0
    if p['tinf'] + 1 + frame >= len(s['words']): return None
    rgn = rgninfo(s['words'][p['tinf'] + 1 + frame])
    return None if rgn['uv_idx'] >= 600 else (s['pages'][p['tpag']], col, rgn)

def level_from_files(nsf_path):
    """an extracted NSF and its NSD, read like crash1_common.load_level reads them from the disc"""
    data = open(nsf_path, 'rb').read()
    nsd_path = nsf_path[:-4] + '.NSD'
    off = struct.unpack_from('<I', open(nsd_path, 'rb').read(), 0x418)[0] * 2048 if os.path.exists(nsd_path) else 0
    entries, tpages = parse_nsf(data[off:])
    if not entries and off: entries, tpages = parse_nsf(data)
    return entries, tpages

def main(argv):
    if len(argv) < 2: sys.exit('usage: crash1_world.py <game .cue> <level, e.g. S0000003> | <extracted .NSF>')
    if argv[1].upper().endswith('.NSF'):
        entries, tpages = level_from_files(argv[1]); label = os.path.basename(argv[1])
    else:
        disc = Disc(argv[1])
        path = next((p for p in disc.files if os.path.basename(p).upper() == argv[2].upper() + '.NSF'), None)
        if not path: sys.exit(f'{argv[2]}.NSF is not on the disc')
        entries, tpages = load_level(disc, path); label = path
    S = sections(entries)
    tris = sum(len(s['polygons']) for s in S.values())
    regions, untextured, missing = set(), 0, set()
    for s in S.values():
        for p in s['polygons']:
            t = texture_of(s, p)
            if t is None: untextured += 1; continue
            page, col, rgn = t
            if page not in tpages: missing.add(page); continue
            key = (page, col['clut_x'], rgn['clut_y'], rgn['color_mode'], rgn['segment'], rgn['offs_x'], rgn['offs_y'], rgn['uv_idx'] % 25)
            if key not in regions:
                texture_region(tpages[page], col['clut_x'], rgn)      # decodes, so a bad region shows here
                regions.add(key)
    print(f"{label}: {len(S)} scenery sections ({sum(s['backdrop'] for s in S.values())} backdrop), {tris} triangles, "
          f"{sum(len(s['vertices']) for s in S.values())} vertices; {len(regions)} texture regions on "
          f"{len({k[0] for k in regions})} pages; {untextured} triangles in vertex colours only"
          + (f"; pages missing: {sorted(missing)}" if missing else ''))
    for n, s in sorted(S.items(), key=lambda kv: kv[1]['trans'][2]):
        print(f"  {n}: at {s['trans']}, {len(s['polygons'])} triangles, pages {', '.join(s['pages'])}"
              + (' (backdrop)' if s['backdrop'] else ''))

if __name__ == '__main__':
    main(sys.argv)
