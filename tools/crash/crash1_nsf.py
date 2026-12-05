# crash1_nsf.py - read Crash Bandicoot (SCUS-94900) straight from its CUE/BIN,
# inventory every level's NSF, and find Crash's model (WillG) and animations.
# Formats from the c1 decompilation: src/ns.h, src/ns.c (NSPageDecompress),
# src/formats/svtx.h and tgeo.h.
import os, re, struct, sys
from collections import defaultdict

CUE, OUT = sys.argv[1], sys.argv[2]
cue_text = open(CUE, encoding='latin1').read()
BIN = os.path.join(os.path.dirname(os.path.abspath(CUE)), re.search(r'FILE\s+"([^"]+)"', cue_text).group(1))
f = open(BIN, 'rb')

def sector(lba):                         # raw 2352-byte sectors; mode byte picks the data offset
    f.seek(lba * 2352)
    raw = f.read(2352)
    return raw[16:16 + 2048] if raw[15] == 1 else raw[24:24 + 2048]

def read_extent(lba, size):
    out = bytearray()
    for i in range((size + 2047) // 2048): out += sector(lba + i)
    return bytes(out[:size])

files = {}
def walk(rec, path):
    lba, size = struct.unpack_from('<I', rec, 2)[0], struct.unpack_from('<I', rec, 10)[0]
    data, o = read_extent(lba, size), 0
    while o < len(data):
        ln = data[o]
        if ln == 0: o = (o // 2048 + 1) * 2048; continue
        r = data[o:o + ln]; name = r[33:33 + r[32]]
        if name not in (b'\x00', b'\x01'):
            nm = name.decode('latin1').split(';')[0]
            if r[25] & 2: walk(r, path + nm + '/')
            else: files[path + nm] = (struct.unpack_from('<I', r, 2)[0], struct.unpack_from('<I', r, 10)[0])
        o += ln
pvd = sector(16)
assert pvd[1:6] == b'CD001', 'not an ISO 9660 data track'
walk(pvd[156:156 + 34], '/')

ALPHA = '0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_!'
def eid_name(e):
    if not e & 1: return f'[{e:X}]'
    e >>= 1; s = ''
    for _ in range(5): s = ALPHA[e & 63] + s; e >>= 6
    return s

def decompress(slot):
    """NSPageDecompress: LZ-style. Header: u16 magic 0x1235, u16 pad, u32 length
    (bytes produced by the LZ part), u32 skip; then tokens. A byte with bit 7 set
    starts a 2-byte back-reference (offset bits 3-14, length bits 0-2: +3, or 64
    if 7); otherwise it is a count of literal bytes. After the LZ part, 'skip'
    source bytes are skipped and the rest of the 64 KB page is stored raw."""
    _, _, length, skip = struct.unpack_from('<HHII', slot, 0)
    src, dst = 12, bytearray()
    while len(dst) < length:
        prefix = slot[src]; src += 1
        if prefix & 0x80:
            data = (prefix << 8) | slot[src]; src += 1
            span = data & 7
            seek = (data >> 3) & 0xFFF
            span = 0x40 if span == 7 else span + 3
            for _ in range(span): dst.append(dst[-seek])
        else:
            dst += slot[src:src + prefix]; src += prefix
    src += skip
    dst += slot[src:src + (0x10000 - length)]
    return bytes(dst[:0x10000])

def parse_nsf(data):
    """Return {name: (type, [item bytes])} for all entries, plus texture page names."""
    entries, tpages, odd, packed = {}, [], 0, 0
    for p in range(len(data) // 0x10000):
        page = data[p * 0x10000:(p + 1) * 0x10000]
        magic = struct.unpack_from('<H', page, 0)[0]
        if magic == 0x1235:
            try: page = decompress(page); packed += 1
            except (IndexError, ValueError): odd += 1; continue
            magic = struct.unpack_from('<H', page, 0)[0]
        if magic != 0x1234: odd += 1; continue
        ptype = struct.unpack_from('<H', page, 2)[0]
        if ptype == 1:                                    # texture page: one entry, raw texels
            tpages.append(eid_name(struct.unpack_from('<I', page, 4)[0])); continue
        count = struct.unpack_from('<I', page, 8)[0]
        if count > 256: odd += 1; continue
        offs = struct.unpack_from(f'<{count + 1}I', page, 16)
        for i in range(count):
            e = page[offs[i]:offs[i + 1]]
            if len(e) < 16 or struct.unpack_from('<I', e, 0)[0] != 0x0100FFFF: continue
            eid, etype, nitems = struct.unpack_from('<IiI', e, 4)
            if nitems > 256: continue
            io = struct.unpack_from(f'<{nitems + 1}I', e, 16)
            entries[eid_name(eid)] = (etype, [e[io[k]:io[k + 1]] for k in range(nitems)])
    return entries, tpages, odd, packed

os.makedirs(OUT, exist_ok=True)
nsfs = sorted(p for p in files if p.upper().endswith('.NSF'))
report = open(os.path.join(OUT, 'inventory.txt'), 'w')
def out(s=''): print(s); report.write(s + '\n')
out(f"# {BIN}\n# {len(files)} files, {len(nsfs)} NSF levels")

model_levels = defaultdict(set)
model_anims = defaultdict(int)
crash_anims = defaultdict(set)          # animation name -> {(frames, verts)}, levels
crash_anim_levels = defaultdict(set)
for path in nsfs:
    lba, size = files[path]
    # The NSF starts with compressed copies of its first pages (for fast CD
    # loading); the full uncompressed page set starts at the sector given by
    # the level's NSD (pages_offset, u32 at 0x418). c1: ns.h struct _nsd.
    nsd_path = path[:-4] + '.NSD'
    pages_off = 0
    if nsd_path in files:
        nl, nsz = files[nsd_path]
        pages_off = struct.unpack_from('<I', read_extent(nl, nsz), 0x418)[0] * 2048
    entries, tpages, odd, packed = parse_nsf(read_extent(lba, size)[pages_off:])
    models, anims = {}, defaultdict(list)
    for name, (etype, items) in entries.items():
        if etype == 2 and items:
            poly_count, sx, sy, sz, tex_count = struct.unpack_from('<IiiiI', items[0], 0)
            models[name] = (poly_count, tex_count, (sx, sy, sz))
        elif etype == 1 and items:
            fr = items[0]
            tgeo = eid_name(struct.unpack_from('<I', fr, 4)[0])
            anims[tgeo].append((name, len(items), (len(fr) - 56) // 6))
    out(f"\n==== {path}  (pages from sector {pages_off // 2048}, {(size - pages_off) // 0x10000} pages, {packed} compressed, {len(entries)} entries, "
        f"{len(tpages)} texture pages" + (f", {odd} unreadable" if odd else '') + ")")
    for m in sorted(models, key=lambda k: -len(anims.get(k, [])))[:8]:
        pc, tc, sc = models[m]
        al = anims.get(m, [])
        model_levels[m].add(path); model_anims[m] += len(al)
        out(f"  model {m}: {pc} polys, {tc} infos, scale {sc}, {al[0][2] if al else '?'} verts, {len(al)} anims")
    for m in models:
        if m not in model_levels or path not in model_levels[m]:
            model_levels[m].add(path); model_anims[m] += len(anims.get(m, []))
    for a, n, v in anims.get('WillG', []):
        crash_anims[a].add((n, v)); crash_anim_levels[a].add(path)

out("\n==== models found in the most levels")
for m in sorted(model_levels, key=lambda k: (-len(model_levels[k]), -model_anims[k]))[:10]:
    out(f"  {m}: in {len(model_levels[m])} levels, {model_anims[m]} animations in total")

out("\n==== every Crash (WillG) animation: frames, vertices, levels it appears in")
for a in sorted(crash_anims):
    fv = ', '.join(f"{n} frames/{v} verts" for n, v in sorted(crash_anims[a]))
    out(f"  {a}: {fv}  (in {len(crash_anim_levels[a])} levels)")
report.close()
