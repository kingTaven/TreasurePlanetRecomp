# tour_summary.py - one table of the level tour from one or more run logs:
# per level, the player model(s) seen (vertices / animation slots), what F11 did,
# spins, moves that fell back to idle, game resets, and the RAM snapshots taken.
#   python tools\tour_summary.py research\notes\tour_*.log > research\notes\tour_summary.md
import glob, re, sys
from collections import OrderedDict

rows, cur = OrderedDict(), None
LV = re.compile(r"tplv: (.+?) \(slot (-?\d+)\): (?:player instance \w+, model (\w+), (\d+) vertices, (\d+) animation slots|no player model)")
def row(key):
    return rows.setdefault(key, dict(models=OrderedDict(), swapped=0, refused=0, forced=0, spins=0,
                                     resets=0, fallback=set(), snaps=[]))
paths = [p for a in sys.argv[1:] for p in sorted(glob.glob(a))]
if not paths: sys.exit("no log files matched")
for path in paths:
    for line in open(path, encoding='utf-8', errors='replace'):
        m = LV.search(line)
        if m:
            cur = (int(m.group(2)), m.group(1))
            r = row(cur)
            if m.group(3): r['models'][m.group(3)] = (int(m.group(4)), int(m.group(5)))
            continue
        if cur is None: continue
        r = row(cur)
        if 'tpcr: swapped in Crash' in line: r['swapped'] += 1
        elif 'tpcr: F11 refused' in line: r['refused'] += 1
        elif 'tpcr: F11 forced' in line: r['forced'] += 1
        elif 'tpsp: spin starts' in line: r['spins'] += 1
        elif 'tpcr: game reset Jim' in line: r['resets'] += 1
        elif 'tplv: RAM snapshot ' in line: r['snaps'].append(line.split('RAM snapshot ')[1].split()[0].split('/')[-1])
        else:
            f = re.search(r'tpcr: slot (\d+) \(Jim .*fallback idle', line)
            if f: r['fallback'].add(int(f.group(1)))
print(f"Level tour from {len(paths)} log(s)\n")
print('| spot | slot | player model: vertices / slots | F11 | spins | resets | moves on idle fallback | snapshot |')
print('|---|---|---|---|---|---|---|---|')
for (slot, name), r in sorted(rows.items()):
    models = '; '.join(f"{m}: {v} / {s}{' (L1 Jim)' if v == 207 else ''}" for m, (v, s) in r['models'].items()) or 'none'
    f11 = ', '.join(x for x in (f"swapped {r['swapped']}x" * bool(r['swapped']), f"refused {r['refused']}x" * bool(r['refused']),
                                f"forced {r['forced']}x" * bool(r['forced'])) if x) or 'not tried'
    print(f"| {name} | {slot} | {models} | {f11} | {r['spins']} | {r['resets']} | "
          f"{', '.join(map(str, sorted(r['fallback']))) or '-'} | {', '.join(r['snaps']) or '-'} |")
