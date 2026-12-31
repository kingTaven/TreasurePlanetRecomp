#!/usr/bin/env python3
"""proof_bizhawk.py - the emulator's side of the proof. Starts BizHawk (2.11.1, PSX core Nymashock) on your own
disc from power-on, presses nothing, and writes the values of fields.txt after every emulated frame until the title
screen has played its three demos.

  python proof_bizhawk.py --bizhawk <BizHawk's folder> --cue <the game's .cue> --out <a folder for the result>
  ... --mode level --buttons <buttons.txt>     the same with a list of buttons by game step (see proof_recomp.py)
  ... --card <memory card>                     with a copy of this raw card (131,072 bytes) in the first slot
  ... --bios <a BIOS file>                     with this PlayStation BIOS instead of BizHawk's own choice

BizHawk runs on a copy of its config.ini with its own memory card folder, both inside --out: your settings, saves
and save states are not written. The window shows without taking the focus and closes itself (2 to 4 minutes).
Result: <out>/bizhawk.csv, one line a frame.
"""
import argparse, json, os, pathlib, shutil, subprocess, sys

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('--bizhawk', required=True); ap.add_argument('--cue', required=True); ap.add_argument('--out', required=True)
ap.add_argument('--mode', default='demos', choices=('demos', 'level')); ap.add_argument('--buttons', default='')
ap.add_argument('--max', type=int, default=40000, help='frames at most')
ap.add_argument('--name', default='bizhawk'); ap.add_argument('--timeout', type=float, default=1500)
ap.add_argument('--shots', default='', help='a folder: the picture after every frame while a demo plays (for proof_clip.py)')
ap.add_argument('--shots-every', type=int, default=60, help='in level mode: a picture every so many frames')
ap.add_argument('--card', default='', help='a raw memory card (131,072 bytes); it is only read')
ap.add_argument('--bios', default='', help='a PlayStation BIOS file (default: the one BizHawk uses by itself)')
a = ap.parse_args()
here, biz, out = pathlib.Path(__file__).resolve().parent, pathlib.Path(a.bizhawk), pathlib.Path(a.out).resolve()
if a.card and os.path.getsize(a.card) != 131072: sys.exit('not a raw memory card of 131,072 bytes: ' + a.card)
work = out / (a.name + '_work'); shutil.rmtree(work, ignore_errors=True); work.mkdir(parents=True)
cfg = json.loads((biz / 'config.ini').read_text(encoding='utf-8-sig'))
for pe in cfg['PathEntries']['Paths']:
    if pe.get('System') == 'PSX' and pe.get('Type') in ('Save RAM', 'Savestates', 'Screenshots'):
        pe['Path'] = str(work / pe['Type'].replace(' ', ''))
if a.bios:
    if not os.path.isfile(a.bios): sys.exit('no such file: ' + a.bios)
    cfg.setdefault('FirmwareUserSpecifications', {})['PSX+U'] = str(pathlib.Path(a.bios).resolve())
(work / 'config.ini').write_text(json.dumps(cfg, indent=2), encoding='utf-8')
csv = out / (a.name + '.csv')
for p in (csv, pathlib.Path(str(csv) + '.done')):
    if p.exists(): p.unlink()
(work / 'job.txt').write_text(f'fields={here / "fields.txt"}\ncsv={csv}\nmode={a.mode}\nmax={a.max}\n'
                              f'buttons={pathlib.Path(a.buttons).resolve() if a.buttons else ""}\n'
                              f'card={pathlib.Path(a.card).resolve() if a.card else ""}\nshots_every={a.shots_every}\n'
                              f'shots={pathlib.Path(a.shots).resolve().as_posix() if a.shots else ""}\n', encoding='utf-8')
if a.shots: pathlib.Path(a.shots).mkdir(parents=True, exist_ok=True)
si = None
if os.name == 'nt':
    si = subprocess.STARTUPINFO(); si.dwFlags |= subprocess.STARTF_USESHOWWINDOW; si.wShowWindow = 4   # shown, no focus
with open(work / 'emuhawk.log', 'w', encoding='utf-8', errors='replace') as log:
    p = subprocess.Popen([str(biz / 'EmuHawk.exe'), f'--config={work / "config.ini"}', f'--lua={here / "proof_bizhawk.lua"}',
                          str(pathlib.Path(a.cue).resolve())], cwd=biz, env=dict(os.environ, PROOF_JOB=str(work / 'job.txt')),
                         stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, startupinfo=si)
    print('BizHawk started, process', p.pid, flush=True)
    try: p.wait(timeout=a.timeout)
    except subprocess.TimeoutExpired:
        p.kill(); sys.exit('BizHawk still ran after %.0f s: stopped' % a.timeout)
done = pathlib.Path(str(csv) + '.done')
print(csv, '-', done.read_text().strip() if done.exists() else 'BizHawk closed early, see ' + str(work / 'emuhawk.log'))
