# tp_lpf_patch.py - turn a change to a level's placements into mod patches on the disc.
#   python tools\levels\tp_lpf_patch.py <disc folder> LEVEL1 --raise breakable 800 \
#          --feature lvl1-crates-raised --manifest mods\preloaded\packages\treasureplanet.debug\1.0.0\manifest.toml
#
# Reads the level's placement file from the extracted disc (whose manifest.txt gives each
# file's first sector), applies the change, and writes one
# [[patch]] per changed field: target "disc_user", the byte offset on the disc (sector
# * 2048 + position), the original bytes as `expected` (so a patch only lands on an
# untouched disc) and the new ones as `replace`. With --manifest the block goes into the
# manifest between marker lines, replacing an earlier block for the same feature, and a
# [[feature]] entry is added for it; without, the TOML is printed.
#
# Changes so far: --raise <type> <units> moves every marker of that type (enemy, pickup,
# breakable, actor) up by <units>, with what a breakable holds.
import os, re, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tp_lpf import inf_entries, parse, TYPES

def disc_lba(disc, rel):
    for line in open(os.path.join(disc, 'manifest.txt'), encoding='latin1'):
        parts = line.split()
        if parts and parts[0].upper() == rel.upper(): return int(parts[2])
    sys.exit(f"{rel} is not in {disc}\\manifest.txt")

def find_level(disc, level):
    for folder, _, files in os.walk(disc):
        for f in files:
            if f.upper() == level.upper() + '.INF':
                rel = os.path.relpath(os.path.join(folder, f[:-4] + '.WAD'), disc).replace(os.sep, '/')
                return os.path.join(folder, f), os.path.join(folder, f[:-4] + '.WAD'), rel
    sys.exit(f"no {level}.INF under {disc}")

def main(argv):
    args = argv[1:]
    if len(args) < 2: sys.exit('usage: tp_lpf_patch.py <disc folder> <LEVELn> --raise <type> <units> --feature <id> [--manifest <path>]')
    disc, level = args[0], args[1]
    opt = {}
    i = 2
    while i < len(args):
        if args[i] == '--raise': opt['raise'] = (args[i + 1], int(args[i + 2])); i += 3
        elif args[i] in ('--feature', '--manifest', '--name'): opt[args[i][2:]] = args[i + 1]; i += 2
        else: sys.exit(f"unknown option {args[i]}")
    if 'raise' not in opt or 'feature' not in opt: sys.exit('need --raise <type> <units> and --feature <id>')
    inf_path, wad_path, wad_rel = find_level(disc, level)
    wad_lba = disc_lba(disc, wad_rel)
    lpf = [(n, off, size) for n, off, size in inf_entries(open(inf_path, 'rb').read()) if n.upper().endswith('.LPF')]
    if not lpf: sys.exit(f"{level} has no placement file")
    name, off, size = lpf[0]
    data = open(wad_path, 'rb').read()[off:off + size]
    r = parse(data)
    if not all(r['checks'].values()): sys.exit(f"{name} does not read exactly ({r['checks']}); not patching it")
    kind, units = opt['raise']
    want = [t for t, n in TYPES.items() if n == kind]
    if not want: sys.exit(f"unknown type {kind}: one of {', '.join(TYPES.values())}")
    changes = []                                    # (offset in the LPF, old bytes, new bytes, note)
    for m in r['markers']:
        if m['type'] != want[0]: continue
        for mm in [m] + m.get('contents', []):
            z = mm['pos'][2]
            nz = max(-32768, min(32767, z + units))
            changes.append((mm['offset'] + 4, struct.pack('<h', z), struct.pack('<h', nz),
                            f"{TYPES.get(mm['type'], 'marker')} {mm['id']} height {z} -> {nz}"))
    base = (wad_lba * 2048) + off                   # the LPF's first byte on the disc (user data)
    nl = '\n'
    lines = [f"# >>> tp_lpf_patch: {opt['feature']}",
             f"# {level} {name}: every {kind} raised by {units} ({len(changes)} fields). Made by tools/levels/tp_lpf_patch.py.",
             '[[feature]]', f'id = "{opt["feature"]}"',
             f'name = "{opt.get("name", "Test: " + level.title().replace("Level", "Level ") + " " + kind + "s raised")}"',
             f'description = "Placement test: every {kind} in {level.title()} spawns {units} units higher (tools/levels/tp_lpf_patch.py)."',
             'group = "Debug & Practice"', 'default_enabled = false', '']
    for o, old, new, note in changes:
        lines += ['[[patch]]', f'feature = "{opt["feature"]}"', 'target = "disc_user"',
                  f'offset = {base + o}   # {wad_rel} +{off + o:#x}: {note}',
                  f'expected = "{old.hex(" ")}"', f'replace  = "{new.hex(" ")}"', '']
    lines.append(f"# <<< tp_lpf_patch: {opt['feature']}")
    block = nl.join(lines)
    if 'manifest' in opt:
        raw = open(opt['manifest'], 'rb').read().decode('utf-8')
        eol = '\r\n' if '\r\n' in raw else '\n'
        text = raw.replace('\r\n', '\n')
        pat = re.compile(r'\n?# >>> tp_lpf_patch: ' + re.escape(opt['feature']) + r'\n.*?# <<< tp_lpf_patch: ' + re.escape(opt['feature']) + r'\n?', re.S)
        replaced = bool(pat.search(text))
        text = pat.sub('\n', text).rstrip('\n') + '\n\n' + block + '\n'
        open(opt['manifest'], 'wb').write(text.replace('\n', eol).encode('utf-8'))
        print(f"{'replaced' if replaced else 'added'} {len(changes)} patches for {opt['feature']} in {opt['manifest']}")
    else:
        print(block)
    print(f"{level} {name} at disc sector {wad_lba} + {off // 2048}: {len(changes)} {kind} heights changed by {units}", file=sys.stderr)

if __name__ == '__main__':
    main(sys.argv)
