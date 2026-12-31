#!/usr/bin/env python3
"""proof_all.py - the whole proof with one command: the title screen's three demos recorded on BizHawk and on the
recompilation, then compared game step by game step (about 8 minutes; nothing to press).

  python proof_all.py --bizhawk <BizHawk's folder> --cue <the game's .cue> --out <an empty folder>
                      [--build <the built game's folder>] [--port 5181]
                      [--level]       also half a minute of Level 1 (buttons_level1.txt), compared from step 140 on
                      [--card FILE]   also half a minute of the Montressor Race and of the fight with Scroop. FILE: your
                                      own memory card (raw, 131,072 bytes, as BizHawk's .SaveRAM or a .mcd; it is only
                                      read), whose first save game has both open: 6 tokens or more
                      [--bios FILE]   this PlayStation BIOS (SCPH1001) on both sides, instead of BizHawk's own choice
                                      and the recompilation's open BIOS. The fight needs it: Scroop's dice begin with
                                      a number that comes from the BIOS, and it isn't the same in each
                      [--no-demos]    leave the demos out

You need: BizHawk 2.11.1 with its PSX core Nymashock and a BIOS set up, your own disc image of Disney's Treasure
Planet (PS1, NTSC-U), and a build of the recompilation with the debug port. Nothing of the game is in these scripts.
The text of the comparison goes to the screen and to <out>/result.txt; exit code 0 = the same in every step.
"""
import argparse, os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('--bizhawk', required=True); ap.add_argument('--cue', required=True); ap.add_argument('--out', required=True)
ap.add_argument('--build', default=''); ap.add_argument('--bios', default='openbios'); ap.add_argument('--port', type=int, default=5181)
ap.add_argument('--level', action='store_true'); ap.add_argument('--card', default=''); ap.add_argument('--no-demos', action='store_true')
a = ap.parse_args()
py = lambda name, *args: [sys.executable, '-X', 'utf8', os.path.join(HERE, name)] + [str(x) for x in args]
out, text, code = os.path.abspath(a.out), '', 0
os.makedirs(out, exist_ok=True)
#         name: buttons file, level slot, first step compared (in Level 1 the opening talk is closed by taps)
PLAYED = {'level': ('buttons_level1.txt', 5, 140), 'race': ('buttons_race.txt', 15, 0), 'boss': ('buttons_boss.txt', 16, 0)}
kinds = ([] if a.no_demos else ['demos']) + (['level'] if a.level else []) + (['race'] if a.card else []) + (['boss'] if a.card and a.bios != 'openbios' else [])
if a.card and a.bios == 'openbios': print("The fight with Scroop is left out: it needs --bios (SCPH1001), the same BIOS on both sides.\n")
for kind in kinds:
    more, compare = [], []
    if kind in PLAYED:
        buttons, slot, first = PLAYED[kind]
        more = ['--mode', 'level', '--buttons', os.path.join(HERE, buttons)] + (['--card', a.card] if kind != 'level' else [])
        compare = ['--level', slot, '--from', first]
    rec = subprocess.Popen(py('proof_recomp.py', '--disc', a.cue, '--out', out, '--port', a.port, '--bios', a.bios, '--name', 'recomp_' + kind, *more)
                           + (['--build', a.build] if a.build else []))
    subprocess.run(py('proof_bizhawk.py', '--bizhawk', a.bizhawk, '--cue', a.cue, '--out', out, '--name', 'bizhawk_' + kind, *more, *(['--bios', a.bios] if a.bios != 'openbios' else [])))
    rec.wait()
    r = subprocess.run(py('proof_compare.py', os.path.join(out, 'bizhawk_%s.csv' % kind), os.path.join(out, 'recomp_%s.csv' % kind), *compare), capture_output=True, text=True)
    print(r.stdout + r.stderr); text += r.stdout + r.stderr + '\n'; code = code or r.returncode
open(os.path.join(out, 'result.txt'), 'w', encoding='utf-8').write(text)
sys.exit(code)
