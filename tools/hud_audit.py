# hud_audit.py - check the widescreen HUD for every level from the run logs, without
# replaying them.
# Why the logs are enough: every level's HUD is a set of panels, and the 16:9 rule
# (tp_hud_shift in tp_widescreen.c) only depends on where each element draws in 4:3.
# The rule never pulls two elements closer together (edge zones move by exactly the
# margin, the middle half spreads by 4/3, and the jumps between zones only widen
# gaps), so anything that is on screen and apart in 4:3 stays on screen, in the same
# order and apart in 16:9 - whatever the level. What has to be confirmed per level is
# only that its HUD is FOUND; this tool shows that from the logs, prints each level's
# elements and where they land, and lists levels with no record (worth one visit).
# Before the restore fix, a rescan (race restart, re-entering a level) could read
# offsets we had already moved: only the first scan of each visit counts, and scans
# that are another scan with the shift already applied are left out.
#   python tools\hud_audit.py "research\notes\tour_*.log"        add -v for every element
import glob, re, sys
from collections import defaultdict

M = 85                                               # 16:9 margin in 4:3 units
STOCK_X = {10, 244, 480, 500, 592}                   # panel x as the game sets it (anything else was moved by an old fixer)
LEVELS = {2: 'Demo 1', 3: 'Demo 2', 4: 'Demo 3', **{s: f'Level {s - 4}' for s in range(5, 19)}}
PANEL = re.compile(r'tphud: level (\d+) panel \w+ x (-?\d+) \+ dx (-?\d+) = (-?\d+)')
SEARCH = re.compile(r'tphud: level (\d+) still searching')

def shift(item):                                     # same rule as tp_hud_shift() in tp_widescreen.c
    if item >= 384: return M
    if item <= 128: return -M
    return int((item - 256) * M / 255)
def zone(item):
    return 'right edge' if item >= 384 else 'left edge' if item <= 128 else 'middle'

paths = [p for a in sys.argv[1:] for p in sorted(glob.glob(a))]
if not paths: sys.exit("no log files matched")
scans, not_found, rescans = defaultdict(list), defaultdict(list), defaultdict(int)
for path in paths:
    searching, found = set(), set()
    visit, done, block = None, False, []             # only the first real scan of each visit counts: rescans
    def end_block():                                 # in the same visit (race restart...) read offsets that
        global visit, done, block                    # builds before the restore fix had already moved, and
        if block:                                    # old builds logged leftover panels (x 61, -73...) first
            lv = block[0][0]
            if lv != visit: visit, done = lv, False
            if done: rescans[lv] += 1
            elif sum(1 for _, x, _ in block if x == 10) >= 3:          # the game's own static panels
                scans[lv].append(frozenset(x + dx for _, x, dx in block if x in STOCK_X and x != 592))
                done = True
        block = []
    for line in open(path, encoding='utf-8', errors='replace'):
        m = PANEL.search(line)
        if m:
            lv = int(m.group(1)); found.add(lv)
            if block and block[0][0] != lv: end_block()
            block.append((lv, int(m.group(2)), int(m.group(3))))
            continue
        end_block()
        if 'Warp ->' in line or 'title menu extras' in line: visit = None
        s = SEARCH.search(line)
        if s: searching.add(int(s.group(1)))
    end_block()
    for lv in searching - found: not_found[lv].append(path.split('\\')[-1].split('/')[-1])

# A scan whose positions are (mostly) another scan's positions with the 16:9 shift already
# applied read offsets we had moved (older builds, re-entering a level whose data was
# not reloaded): left out, and counted.
seen, moved = {}, defaultdict(int)
for lv, blocks in scans.items():
    keep = []
    for b in blocks:
        if any(b and a != b and len(b & {i + shift(i) for i in a}) >= 0.75 * len(b) and len(b & a) < 0.5 * len(b)
               for a in blocks): moved[lv] += 1
        else: keep.append(b)
    seen[lv] = set().union(*keep) if keep else set()

problems = 0
for lv in sorted(LEVELS):
    els = sorted(seen.get(lv, ()))                   # 592 (parked off-screen) already left out
    nf = f"  (HUD not found in {', '.join(not_found[lv])})" if not_found.get(lv) else ''
    nf += f"  ({rescans[lv]} rescan(s) in the same visit, not counted)" if rescans.get(lv) else ''
    nf += f"  ({moved[lv]} scan(s) of already-moved offsets, not counted)" if moved.get(lv) else ''
    if not els:
        print(f"{LEVELS[lv]:9} (slot {lv:2}): no HUD panels on record - visit it once{nf}"); continue
    drawn = [(i, i + shift(i)) for i in els]
    ok = all(-M <= d <= 512 + M for _, d in drawn) and all(b[1] - a[1] >= b[0] - a[0] for a, b in zip(drawn, drawn[1:]))
    problems += not ok
    print(f"{LEVELS[lv]:9} (slot {lv:2}): {len(els):2} element spots  {'OK' if ok else 'CHECK'}{nf}")
    if '-v' in sys.argv or not ok:
        for i, d in drawn: print(f"      draws at {i:4} ({zone(i):10}) -> {d:4}  (shift {d - i:+3})")
print(f"\n{len(paths)} log(s), {sum(1 for lv in LEVELS if seen.get(lv))} of {len(LEVELS)} levels on record, {problems} to check")
