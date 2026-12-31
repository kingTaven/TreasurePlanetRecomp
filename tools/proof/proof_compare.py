#!/usr/bin/env python3
"""proof_compare.py - compares two recordings made by proof_bizhawk.py and proof_recomp.py (or two of the same
side, as a control), game step by game step, whole numbers against whole numbers, no tolerance.

  python proof_compare.py <a.csv> <b.csv>            the three demos of the title screen
  python proof_compare.py <a.csv> <b.csv> --shift 1  a control that must fail: b one game step late (without the step
                                                     count, which would differ anyway; where nothing moves, steps stay equal)
  python proof_compare.py <a.csv> <b.csv> --level 5 --from 140    a level played with a buttons file: 5 Level 1,
                                                     15 the Montressor Race, 16 the fight with Scroop

How the two are lined up: not by time since power-on (loading differs), but by the demo's own place in its button
recording, which the game keeps in memory and moves on by 4 bytes in every game step. For each place the last line
with it is taken: the game is then done with that step and waits for the screen. (A line on which the game has
already counted the next step but not yet read its buttons is left out: that happens when a step ran late.) A level is lined up by the game's
own step count in the same way (without the step in which the recording stopped: the game wasn't done with it).
What is compared in every step: the step count, Jim's place, heading, finer place, state and animation, the buttons
and stick the game read, the game's random number, lives, health, the camera's place, the game's state; in the race
and in the fight also the values that fields.txt lists for that level alone (lap, speed, clock; Scroop's place ...).
The second random number (Morph, sparks, smoke, when an enemy with a gun fires; the game makes its first value out
of how long the start took) is reported by itself: whether it is equal, and whether it was
drawn equally often in each step (it is also drawn outside the steps, so it can start elsewhere). The BIOS's random
number is reported by itself as well: only Scroop's fight uses it.
VBlanks are the game's own count. "Load" = from the VBlank the level slot is set to the first step (of a demo: the
first played one).
"""
import argparse, csv, os, sys

SKIP = ('n', 'held', 'vbl', 'target', 'loadvbl', 'recpos', 'recfile', 'seed2', 'rand')   # not compared, or reported by themselves
ONLY = {}                                        # values that belong to one level slot alone
for l in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'fields.txt'), encoding='utf-8'):
    p = l.split('#')[0].split()
    if len(p) > 3: ONLY[p[0]] = int(p[3][1:])
ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('a'); ap.add_argument('b'); ap.add_argument('--shift', type=int, default=0)
ap.add_argument('--level', type=int); ap.add_argument('--from', dest='lo', type=int, default=0); ap.add_argument('--to', dest='hi', type=int, default=10**9)
ap.add_argument('--leave-out', default='', help='columns not compared, e.g. stickx,sticky (named in the result)')
ap.add_argument('--show', type=int, default=3, help='how many differing steps to print')
a = ap.parse_args()
if a.shift: SKIP += ('step',)

def load(path):
    rows = [{k: (v if k == 'held' else int(v)) for k, v in r.items()} for r in csv.DictReader(open(path, encoding='utf-8'))]
    return rows

def stretches(rows, slot):
    """the lines of each visit to that level slot, with the title's lines before it"""
    out, cur, start = [], None, 0
    for i, r in enumerate(rows):
        if r['slot'] == slot:
            if cur is None: cur = [i, i]
            cur[1] = i
        elif cur is not None: out.append((start, cur[0], cur[1])); cur, start = None, i
        if r['slot'] != slot and (i == 0 or rows[i - 1]['slot'] != r['slot']): start = i
    if cur is not None: out.append((start, cur[0], cur[1]))
    return out

def demo(rows, slot):
    st = stretches(rows, slot)
    if not st: return None
    before, first, last = st[0]
    play = [r for r in rows[first:last + 1] if r['demo'] == 1 and r['recpos'] >= r['recfile'] + 0x1F0 + 4]
    if not play: return None
    steps = {}
    for r in play:                               # the last line of each place wins, but not one on which the game has
        k = (r['recpos'] - r['recfile'] - 0x1F0) // 4    # already counted the next step and not yet read its buttons
        if k not in steps or r['step'] <= steps[k]['step']: steps[k] = r
    return dict(steps=steps, load=play[0]['vbl'] - rows[first]['vbl'], bar=max(r['loadvbl'] for r in rows[first:last + 1]),
                title=rows[first]['vbl'] - rows[before]['vbl'], vbl0=play[0]['vbl'], length=play[-1]['vbl'] - play[0]['vbl'] + 1,
                whole=rows[last]['vbl'] - rows[first]['vbl'] + 1, recfile=play[0]['recfile'])

def level(rows, slot):
    st = stretches(rows, slot)
    if not st: return None
    before, first, last = st[-1]
    back = [i for i in range(first + 1, last + 1) if rows[i]['step'] < rows[i - 1]['step']] + [last + 1, last + 1]
    steps = {}                                   # the count of the level before stays until this one begins; losing a life in a boss fight sets it back too: up to there
    for r in rows[back[0]:back[1]] if back[0] <= last else rows[first:last + 1]:
        if r['gstate'] == 448 and a.lo <= r['step'] < a.hi: steps[r['step']] = r
    if steps.get(rows[-1]['step']) is rows[-1]: del steps[rows[-1]['step']]      # the recording stopped in the middle of this one
    if not steps: return None
    k0 = min(steps)
    start = rows[back[0]] if back[0] <= last else rows[first]
    return dict(steps=steps, load=start['vbl'] - rows[first]['vbl'], bar=max(r['loadvbl'] for r in rows[first:last + 1]), title=0, vbl0=steps[k0]['vbl'], length=steps[max(steps)]['vbl'] - steps[k0]['vbl'] + 1, whole=0, recfile=0)

def draws(steps, k):
    """how often the second random number was drawn between step k - 1 and k (its rule: x * 0x343FD + 0x269EC3)"""
    if k - 1 not in steps: return None
    x, goal = steps[k - 1]['seed2'], steps[k]['seed2']
    for n in range(3000):
        if x == goal: return n
        x = (x * 0x343FD + 0x269EC3) & 0xFFFFFFFF
    return -1

def compare(name, A, B):
    if not A or not B:
        print('%s: not in %s' % (name, 'both' if not A and not B else a.a if not A else a.b)); return False
    keys = [k for k in next(iter(A['steps'].values())) if k not in SKIP and ONLY.get(k, a.level) == a.level and k not in a.leave_out.split(',')]
    common = sorted(k for k in A['steps'] if k + a.shift in B['steps'])
    equal, first, pace, shown, cols, looks, drawn, drawn_of, took, took_of = 0, None, 0, 0, {}, 0, 0, 0, 0, 0
    for k in common:
        ra, rb = A['steps'][k], B['steps'][k + a.shift]
        bad = [c for c in keys if ra[c] != rb[c]]
        looks += ra['seed2'] == rb['seed2']
        da, db = draws(A['steps'], k), draws(B['steps'], k + a.shift)
        if da is not None and db is not None: drawn_of += 1; drawn += da == db and da >= 0
        if ra['vbl'] - A['vbl0'] == rb['vbl'] - B['vbl0']: pace += 1
        if k - 1 in A['steps'] and k - 1 + a.shift in B['steps']:
            took_of += 1; took += ra['vbl'] - A['steps'][k - 1]['vbl'] == rb['vbl'] - B['steps'][k - 1 + a.shift]['vbl']
        if not bad: equal += 1; continue
        for c in bad: cols[c] = cols.get(c, 0) + 1
        if first is None: first = k
        if shown < a.show:
            shown += 1; print('   step %d differs: ' % k + ', '.join('%s %d | %d' % (c, ra[c], rb[c]) for c in bad))
    print('%s: steps %d | %d, compared %d (%d values in each), equal %d, first difference %s' % (name, len(A['steps']), len(B['steps']),
          len(common), len(keys), equal, 'none' if first is None else 'step %d' % first))
    if a.level: print('   they change: ' + ', '.join('%s in %d' % (c, n) for c, n in ((c, sum(A['steps'][k][c] != A['steps'][k - 1][c] for k in common if k - 1 in A['steps']))
                                                                                 for c in keys if c not in ('step', 'slot', 'gstate', 'demo')) if n))
    if 'rand' in next(iter(A['steps'].values())):
        same = [k for k in common if A['steps'][k]['rand'] == B['steps'][k + a.shift]['rand']]
        print('   the BIOS\'s random number: equal in %d of %d steps; at the first step %08X | %08X; changes in %d | %d steps' % (len(same), len(common),
              A['steps'][common[0]]['rand'], B['steps'][common[0] + a.shift]['rand'], *(sum(S['steps'][k]['rand'] != S['steps'][k - 1]['rand'] for k in S['steps'] if k - 1 in S['steps']) for S in (A, B))))
    print('   the second random number (Morph, sparks, smoke): equal in %d of %d steps; drawn equally often in %d of %d steps'
          % (looks, len(common), drawn, drawn_of))
    if cols: print('   differing steps by value: ' + ', '.join('%s %d' % kv for kv in sorted(cols.items(), key=lambda kv: -kv[1])))
    print('   VBlanks of the played steps %d | %d; steps that took equally many VBlanks %d of %d; steps on the same VBlank counted from the first %d of %d'
          % (A['length'], B['length'], took, took_of, pace, len(common)))
    if a.level:
        print('   load before it (with its film, if it has one) %d | %d VBlanks (%.2f | %.2f s); loading screen\'s own count %d | %d'
              % (A['load'], B['load'], A['load'] / 59.94, B['load'] / 59.94, A['bar'], B['bar']))
    else:
        print('   load before it %d | %d VBlanks (%.2f | %.2f s); loading screen\'s own count %d | %d; title before it %d | %d; whole visit %d | %d'
              % (A['load'], B['load'], A['load'] / 59.94, B['load'] / 59.94, A['bar'], B['bar'], A['title'], B['title'], A['whole'], B['whole']))
        if A['recfile'] != B['recfile']: print('   note: the recording sits at another address (%08X | %08X)' % (A['recfile'], B['recfile']))
    return (first is None and len(common) == len(A['steps']) == len(B['steps']), pace == len(common), looks == len(common))

ra, rb = load(a.a), load(a.b)
print('a = %s (%d lines)\nb = %s (%d lines)%s' % (a.a, len(ra), a.b, len(rb), '   CONTROL: b shifted by %d steps' % a.shift if a.shift else ''))
if a.level: ok = [compare('Level slot %d' % a.level, level(ra, a.level), level(rb, a.level))]
else: ok = [compare('Demo %d' % (s - 1), demo(ra, s), demo(rb, s)) for s in (2, 3, 4)]
ok = [o if o else (False, False, False) for o in ok]
same, pace, looks = (all(o[i] for o in ok) for i in range(3))
print('RESULT: ' + ('every compared value is the same in every step' if same else 'NOT the same in every step (see above)')
      + ('' if not same else '; ' + ('on the same VBlanks' if pace else 'not always on the same VBlank')
         + ('' if looks else '; the second random number differs') + ('; left out on request: ' + a.leave_out if a.leave_out else '')))
sys.exit(0 if same else 1)
