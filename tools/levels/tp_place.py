# tp_place.py - read a level's placement file (LEVELn.LPF) into a model and write one back, laying
# it out and computing every offset itself. The check rebuilds
# every placement file on the disc from its model and compares it byte for byte with the original:
#   python tools\levels\tp_place.py <disc folder>
#
# Layout written (the one the game's files use): the type word; u16 counts of tables A and B, of the
# markers and of the triggers; u32 offsets of table D and of the triggers; table A (0x24 bytes per
# entry), table B (0x1C); the markers, back to back - with markers nested in their bodies: a crate's
# contents, a character's rewards, an enemy's drops; table D - s16 values (meaning still unknown),
# each marker, nested ones too, pointing at its value with the u32 at +0x18, padded to 4 bytes with
# ffff; the triggers (0x24 bytes each) to the end, their offset 0 when there are none. Which value a
# nested marker uses differs: in the levels a crate's contents have their own values, in the attract
# demos (an older build) they use the crate's, and rewards and drops always use their marker's.
# read() finds each marker's nested markers (a header with 4096 at +0x14, a length that fits and a
# pointer into table D) and notes which of the marker's values each one uses; write() keeps that.
# A marker is kept as its bytes, where its nested markers are, and its values: moving, adding or
# removing markers only needs their D pointers recomputed, which write() does.
import os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tp_lpf import inf_entries


def nested(raw, d_from, d_to):
    """offsets, within a marker's bytes, of the marker and the markers nested in it, in file order:
    a nested header has 4096 at +0x14, a length that fits and a table D pointer in [d_from, d_to)"""
    spots, p = [0], 0x20
    while p + 0x20 <= len(raw):
        length, ptr = struct.unpack_from('<HI', raw, p + 0x16)
        if struct.unpack_from('<H', raw, p + 0x14)[0] == 0x1000 and 0x20 <= length <= len(raw) - p and d_from <= ptr < d_to:
            spots.append(p); p += length
        else:
            p += 2
    return spots


def read(d):
    """placement file bytes -> model"""
    if struct.unpack_from('<I', d, 0)[0] & 0xFFFFFF != 0x7000: raise ValueError('not a placement file (type word)')
    nA, nB, nC, nE = struct.unpack_from('<4H', d, 4)
    offD, offE = struct.unpack_from('<2I', d, 0x0C)
    o = 0x14
    A = [d[o + 0x24 * k:o + 0x24 * (k + 1)] for k in range(nA)]; o += 0x24 * nA
    B = [d[o + 0x1C * k:o + 0x1C * (k + 1)] for k in range(nB)]; o += 0x1C * nB
    d_to = offE if nE else len(d)
    markers = []
    for _ in range(nC):
        length = struct.unpack_from('<H', d, o + 0x16)[0]
        raw = d[o:o + length]; o += length
        spots = nested(raw, offD, d_to)
        ptrs = [struct.unpack_from('<I', raw, p + 0x18)[0] for p in spots]
        own = list(dict.fromkeys(ptrs))                          # the marker's values, in first use
        markers.append({'raw': raw, 'spots': spots, 'slots': [own.index(q) for q in ptrs],
                        'values': [struct.unpack_from('<h', d, q)[0] for q in own]})
    # the demos' layout: a crate whose contents use the crate's value
    shared = any(mk['raw'][6] & 0x3F == 4 and len(mk['spots']) > 1 and max(mk['slots']) == 0 for mk in markers)
    triggers = [d[offE + 0x24 * k:offE + 0x24 * (k + 1)] for k in range(nE)]
    return {'head': d[:4], 'A': A, 'B': B, 'markers': markers, 'triggers': triggers, 'shared': shared}


def write(m):
    """model -> placement file bytes; every table D pointer computed here"""
    body = b''.join(m['A']) + b''.join(m['B'])
    offD = 0x14 + len(body) + sum(len(mk['raw']) for mk in m['markers'])
    out, values = bytearray(), []
    for mk in m['markers']:
        raw = bytearray(mk['raw'])
        if len(mk['spots']) != len(mk['slots']) or max(mk['slots']) + 1 != len(mk['values']):
            raise ValueError('a marker needs one table D value for each value its nested markers use')
        for p, s in zip(mk['spots'], mk['slots']):
            struct.pack_into('<I', raw, p + 0x18, offD + 2 * (len(values) + s))
        values += mk['values']
        out += raw
    D = struct.pack(f'<{len(values)}h', *values)
    if len(D) % 4: D += b'\xff\xff'
    offE = offD + len(D) if m['triggers'] else 0
    head = m['head'] + struct.pack('<4H2I', len(m['A']), len(m['B']), len(m['markers']), len(m['triggers']), offD, offE)
    return bytes(head + body + out + D + b''.join(m['triggers']))


def main(argv):
    if len(argv) < 2: sys.exit('usage: tp_place.py <disc folder>')
    bad = 0
    for folder, _, files in sorted(os.walk(argv[1])):
        for inf_name in sorted(f for f in files if f.upper().endswith('.INF')):
            wad_path = os.path.join(folder, inf_name[:-4] + '.WAD')
            if not os.path.exists(wad_path): continue
            inf = open(os.path.join(folder, inf_name), 'rb').read()
            lpf = next(((n, o, s) for n, o, s in inf_entries(inf) if n.upper().endswith('.LPF')), None)
            if not lpf: continue
            d = open(wad_path, 'rb').read()[lpf[1]:lpf[1] + lpf[2]]
            try:
                m = read(d)
                new = write(m)
                same = new == d
                where = next((i for i in range(min(len(new), len(d))) if new[i] != d[i]), min(len(new), len(d)))
                n_all = sum(len(mk['spots']) for mk in m['markers'])
                print(f"{inf_name[:-4]:10s} {lpf[0]:12s} {'identical' if same else 'DIFFERS'}  {len(d):6d} bytes rebuilt from the model: "
                      f"{len(m['markers'])} markers ({n_all} with contents), {len(m['triggers'])} triggers"
                      + (", the demos' layout" if m['shared'] else '')
                      + ('' if same else f'; first difference at +{where:#x} (rebuilt {len(new)} bytes)'))
            except (ValueError, struct.error) as e:
                same = False
                print(f"{inf_name[:-4]:10s} {lpf[0]:12s} FAILED: {e}")
            bad += not same
    print(f"\n{'every placement file rebuilt byte for byte' if not bad else str(bad) + ' file(s) differ - see above'}")


if __name__ == '__main__':
    main(sys.argv)
