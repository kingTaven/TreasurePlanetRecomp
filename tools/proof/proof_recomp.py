#!/usr/bin/env python3
"""proof_recomp.py - the recompilation's side of the proof. Starts a private copy of a built game (a build with the
debug port) from power-on as a plain game: every mod at its default, 4:3, no 60 FPS mod, Exact Speed on, a blank
memory card (or a copy of yours: --card). It presses nothing, steps the game one VBlank at a time and writes the values of fields.txt after
each, until the title screen has played its three demos.

  python proof_recomp.py --build <the built game's folder> --disc <the game's .cue> --out <a folder for the result>
  ... --bios <a BIOS file>          (default: the open BIOS the game ships with; else SCPH1001, the only other one
                                     a build can use)
  ... --mode level --buttons <buttons.txt>
      buttons.txt: lines "slot step_from step_to word": while that level slot is loaded and the game's own step
      count is in [from, to), hold the buttons of the hexadecimal PS1 button word (a bit is 0 while held; FFFF
      nothing). A fifth word A or B makes it a tap: held 3 game steps of every 12 (A and B take turns), for menus
      and talk boxes. A word @x,y puts the left stick there (0 to 254, 128 the middle); without it the stick goes all
      the way along with the D-pad. More words "name=value" or "name!value" are conditions: only while that value of fields.txt is
      (or isn't) this; "name=5|53" means one of the two. Menus are steered with them, because reading a memory card doesn't take equally long on both
      sides: "Right until the map shows this level". Whatever is compared is played by game step alone.
      The same file drives proof_bizhawk.py, so both get the same buttons in the same game step.
  ... --card <memory card>          with a copy of this raw card (131,072 bytes) in the first slot; yours is only read
  ... --shots <folder> [--set video.supersampling=4]    also the window's picture after every VBlank of a demo (in
      level mode after every 60th, --shots-every)

The copy runs muted, asks nothing (no message boxes), and its window opens without taking the focus; your settings
and saves are not touched. Result: <out>/recomp.csv, one line a VBlank (about 5 minutes).
"""
import argparse, json, os, re, shutil, socket, struct, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))
ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('--build', default=os.path.join(ROOT, 'build-release')); ap.add_argument('--disc', default='')
ap.add_argument('--out', required=True); ap.add_argument('--port', type=int, default=5181)
ap.add_argument('--bios', default='openbios'); ap.add_argument('--mode', default='demos', choices=('demos', 'level'))
ap.add_argument('--buttons', default=''); ap.add_argument('--name', default='recomp')
ap.add_argument('--max', type=int, default=40000, help='VBlanks at most')
ap.add_argument('--shots', default='', help='a folder: the window\'s picture after every VBlank while a demo plays, as <line>.png (for proof_clip.py)')
ap.add_argument('--shots-every', type=int, default=60, help='in level mode: a picture every so many VBlanks')
ap.add_argument('--card', default='', help='a raw memory card (131,072 bytes); it is only read')
ap.add_argument('--set', action='append', default=[], metavar='SECTION.KEY=VALUE', help='a setting of the game for this run, e.g. video.supersampling=4')
a = ap.parse_args()
EXE = 'TreasurePlanet_Recompiled.exe'

def fields():
    out = []                                     # name, address (of two the second: the open BIOS), type, the only slot it belongs to
    for l in open(os.path.join(HERE, 'fields.txt'), encoding='utf-8'):
        p = l.split('#')[0].split()
        if len(p) >= 3: out.append((p[0], int(p[1].split('|')[-1 if a.bios == 'openbios' else 0], 16), p[2], int(p[3][1:]) if len(p) > 3 else None))
    return out
F = fields(); SIZE = {'u8': 1, 'u16': 2, 's16': 2, 'u32': 4, 's32': 4}
def blocks(slot):                                # addresses close to each other are read with one question
    bl = []
    for _, addr, ty, only in sorted(F, key=lambda f: f[1]):
        if only != slot: continue
        if bl and addr - bl[-1][1] < 0x4000: bl[-1][1] = max(bl[-1][1], addr + SIZE[ty])
        else: bl.append([addr, addr + SIZE[ty]])
    return bl
BL = {slot: blocks(slot) for slot in {f[3] for f in F}}

def ask(cmd, **kw):
    """one question to the game's debug port: a line of JSON there, a line back. Windows runs out of free ports for
    a while after some 16,000 questions; then it waits."""
    for _ in range(300):
        try:
            with socket.create_connection(('127.0.0.1', a.port), timeout=60) as s:
                s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack('hh' if os.name == 'nt' else 'ii', 1, 0))   # the port is free again at once
                s.sendall((json.dumps(dict(id=1, cmd=cmd, **kw)) + '\n').encode())
                buf = b''
                while b'\n' not in buf:
                    chunk = s.recv(1 << 20)
                    if not chunk: break
                    buf += chunk
            return json.loads(buf.split(b'\n', 1)[0].decode('utf-8', 'replace'))
        except OSError as e:
            if getattr(e, 'winerror', 0) not in (10048, 10055): raise
            time.sleep(1)
    raise SystemExit('the debug port gives no free connection')

def read(addr, n):
    r = ask('read_ram', addr='0x%08X' % addr, len=n)
    for v in r.values():
        if isinstance(v, str) and len(v) >= 2 * n and re.fullmatch(r'[0-9a-fA-F]+', v[:2 * n]): return bytes.fromhex(v[:2 * n])
    raise SystemExit('read_ram %08X: %s' % (addr, r))

def sample():
    mem = {None: [(lo, read(lo, hi - lo)) for lo, hi in BL[None]]}
    def value(addr, ty, only):
        lo, data = next(m for m in mem[only] if m[0] <= addr < m[0] + len(m[1]))
        return int.from_bytes(data[addr - lo:addr - lo + SIZE[ty]], 'little', signed=ty[0] == 's')
    slot = next(value(*f[1:]) for f in F if f[0] == 'slot')
    if slot in BL: mem[slot] = [(lo, read(lo, hi - lo)) for lo, hi in BL[slot]]
    return {name: value(addr, ty, only) if only in (None, slot) else 0 for name, addr, ty, only in F}   # a value of one level only is 0 in every other

def buttons(path):
    """the lines of a buttons file: (slot, from, to, word, phase of a tap or None, stick or None, [(name, is, values)])"""
    plan = []
    for l in open(path, encoding='utf-8') if path else []:
        p = l.split('#')[0].split()
        if not p: continue
        phase, stick, only = None, None, []
        for w in p[4:]:
            m = re.fullmatch(r'(\w+)([=!])(\S+)', w)
            if m and any(f[0] == m[1] for f in F): only.append((m[1], m[2] == '=', [int(x, 0) for x in m[3].split('|')]))
            elif re.fullmatch(r'@\d+,\d+', w): stick = tuple(int(x) for x in w[1:].split(','))
            elif w in ('A', 'B'): phase = {'A': 0, 'B': 2}[w]
            else: raise SystemExit('%s: what is %s?' % (path, w))
        plan.append((int(p[0]), int(p[1]), int(p[2]), int(p[3], 16), phase, stick, only))
    return plan

class Due:
    """The step of the buttons file whose buttons have to be down in the next VBlank.
    A step reads what was held in the VBlank before it begins. So while the count says k, the buttons of step k of the
    file are held, and the step after it reads them. But when the picture of step k has been shown and the count still
    says k, the next step begins late, and the one after that can follow in the very next VBlank: its buttons, those
    of k + 1, are due already. If step k began late itself, the drawing nearly always goes on for longer: then one
    VBlank later. (Measured over 9,000 steps of races on both sides. Where even this is wrong, the compared value
    "pad" shows it: it is what the game really read.)"""
    step = shown = target = None; late = 0               # shown: VBlanks since the picture of this step
    def __call__(self, v):
        new = v['target'] != self.target
        if v['step'] != self.step:
            self.late = 0 if self.shown is None else self.shown + 1
            self.shown = 0 if new and self.shown is not None else None
            self.step = v['step']
        elif self.shown is not None: self.shown += 1
        elif new: self.shown = 0
        self.target = v['target']
        return self.step + (self.shown is not None and (self.shown > 0 or not self.late))

def refused_bios(work):
    """the game goes on with its open BIOS if it can't use the one it was given: then the dice differ, so say it"""
    log = open(os.path.join(work, 'run.log'), encoding='utf-8', errors='replace').read()
    return a.bios != 'openbios' and 'BIOS Mismatch' in log

def prepare(run):
    """a private copy of the build with a new install's settings: nothing of the build or of a player is written"""
    build = os.path.abspath(a.build)
    if not os.path.isfile(os.path.join(build, EXE)): raise SystemExit('no %s in %s' % (EXE, build))
    if os.path.isdir(run): shutil.rmtree(run)
    keep = ('game.toml', 'game_options.toml', 'disc.cfg', 'bios.cfg', 'input.ini', 'keybinds.ini', 'mods', 'assets', 'bios',
            'overlay_toolchain', EXE)
    shutil.copytree(build, run, ignore=lambda d, names: [n for n in names if os.path.abspath(d) == build and not (
        n in keep or n.endswith('.txt') or n.lower().endswith('.dll'))])
    state = os.path.join(run, 'mods', 'state.toml')                 # every mod at its default
    if os.path.exists(state): os.remove(state)
    if os.path.isdir(os.path.join(run, 'mods', 'installed')): shutil.rmtree(os.path.join(run, 'mods', 'installed'))
    p = os.path.join(run, 'game.toml')
    t = re.sub(r'(?m)^(aspect_ratio\s*=\s*)"[^"]*"', r'\1"4:3"', open(p, encoding='utf-8').read())
    open(p, 'w', encoding='utf-8').write(t)
    open(os.path.join(run, 'tp_settings.ini'), 'w', encoding='utf-8').write('widescreen = 0\nexact_speed = 1\n')
    sets = {}
    for kv in a.set:
        sk, val = kv.split('=', 1); sec, key = sk.strip().split('.', 1); sets.setdefault(sec, []).append('%s = %s\n' % (key, val.strip()))
    dump = '' if a.bios == 'openbios' else os.path.abspath(a.bios)
    if dump: sets.setdefault('bios', []).append('path = "%s"\n' % dump.replace('\\', '/'))
    if sets: open(os.path.join(run, 'settings.toml'), 'w', encoding='utf-8').write(''.join('[%s]\n%s\n' % (s, ''.join(l)) for s, l in sets.items()))
    open(os.path.join(run, 'bios.cfg'), 'w', encoding='utf-8').write(dump + '\n' if dump else '')
    dcfg = os.path.join(run, 'disc.cfg')
    if a.disc: open(dcfg, 'w', encoding='utf-8').write(os.path.abspath(a.disc) + '\n')
    disc = open(dcfg, encoding='utf-8').read().strip() if os.path.exists(dcfg) else ''
    for what, path in (('the disc (--disc)', disc), ('the BIOS (--bios)', dump or os.path.join(run, EXE))):
        if not os.path.isfile(path): raise SystemExit('%s: no such file: %s' % (what, path))   # else the game would wait on a question

def launch(run, work):
    try: socket.create_connection(('127.0.0.1', a.port), timeout=1).close(); raise SystemExit('port %d is in use: pick another --port' % a.port)
    except OSError: pass
    env = dict(os.environ, PSX_DEBUG_SERVER='1', PSX_X_DEBUG_PAUSE='1', PSX_NO_DIALOGS='1', TP_NO_CRASH_PROMPT='1', SDL_AUDIO_DRIVER='dummy',
               SDL_WINDOW_ACTIVATE_WHEN_SHOWN='0', SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS='0')
    si = None
    if os.name == 'nt':
        si = subprocess.STARTUPINFO(); si.dwFlags |= subprocess.STARTF_USESHOWWINDOW; si.wShowWindow = 4     # shown, no focus
    saves = os.path.join(work, 'saves')
    if os.path.isdir(saves): shutil.rmtree(saves)
    os.makedirs(saves)
    if a.card: shutil.copyfile(a.card, os.path.join(saves, 'card1.mcd'))
    proc = subprocess.Popen([os.path.join(run, EXE), '--no-launcher', '--memcard-dir', saves, '--debug-port', str(a.port)],
                            cwd=run, stdout=open(os.path.join(work, 'run.log'), 'w'), stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, env=env, startupinfo=si)
    end = time.time() + 120
    while time.time() < end:
        if proc.poll() is not None: raise SystemExit('the game closed while starting, see ' + os.path.join(work, 'run.log'))
        try:
            if ask('ping').get('ok'): return proc
        except OSError: time.sleep(0.5)
    proc.kill(); raise SystemExit('no debug port %d: is this a build with the debug port?' % a.port)

def main():
    out = os.path.abspath(a.out); work = os.path.join(out, a.name + '_work'); run = os.path.join(work, 'game')
    if a.card and os.path.getsize(a.card) != 131072: raise SystemExit('not a raw memory card of 131,072 bytes: ' + a.card)
    plan = buttons(a.buttons)
    os.makedirs(out, exist_ok=True); prepare(run)
    shots = os.path.abspath(a.shots) if a.shots else ''
    if shots: os.makedirs(shots, exist_ok=True)
    csv = open(os.path.join(out, a.name + '.csv'), 'w', encoding='utf-8')
    csv.write('n,held,' + ','.join(f[0] for f in F) + '\n')
    n = demos = after = 0; in_demo = begun = False; due = Due(); ended = 'stopped at the most VBlanks'; t0 = time.time()
    proc = launch(run, work)
    try:
        print('the game runs, process', proc.pid, flush=True)
        r = ask('pause'); assert r.get('ok'), r
        v = sample()
        while n < a.max and not (n == 600 and refused_bios(work)):
            word, stick, step = 0xFFFF, None, due(v)
            for s, lo, hi, w, ph, at, only in plan:
                if v['slot'] == s and lo <= step < hi and (ph is None or step // 3 % 4 == ph) and all((v[k] in x) == eq for k, eq, x in only): word &= w; stick = at or stick
            if shots and (v['demo'] == 1 or a.mode == 'level' and (n + 1) % a.shots_every == 0): ask('present_shot', path=os.path.join(shots, '%06d.png' % (n + 1)))   # written when this VBlank's picture is shown
            # the left stick goes all the way along with the D-pad, if the buttons file gives it no place of its own; BizHawk's pad reaches 254 of 255, so here too
            lx, ly = stick or (0 if not word & 0x80 else 254 if not word & 0x20 else 128, 0 if not word & 0x10 else 254 if not word & 0x40 else 128)
            r = ask('step', frames=1, buttons='%04X' % word, wait=True, **({} if lx == ly == 128 else dict(lx=lx, ly=ly, rx=128, ry=128))); assert r.get('ok'), r
            n += 1; v = sample()
            csv.write('%d,%04X,' % (n, word) + ','.join(str(v[f[0]]) for f in F) + '\n')
            if proc.poll() is not None: ended = 'the game closed'; break
            if a.mode == 'demos':
                d = 2 <= v['slot'] <= 4
                if in_demo and not d: demos += 1; print('demo %d over at line %d, %.0f s' % (demos, n, time.time() - t0), flush=True)
                in_demo = d
                if demos >= 3:
                    after += 1
                    if after > 120: ended = 'three demos'; break
            elif plan:                                   # (the step count of the level before stays until the new one begins)
                begun = v['slot'] == plan[-1][0] and (begun or v['step'] < plan[-1][2])
                if begun and v['step'] >= plan[-1][2] + 30: ended = 'buttons played'; break
    finally:
        csv.close()
        if proc.poll() is None:
            proc.terminate()
            try: proc.wait(15)
            except subprocess.TimeoutExpired: proc.kill()
    if refused_bios(work): raise SystemExit("this build can't use that BIOS, only the one it was made with (SCPH1001): " + a.bios)
    print(os.path.join(out, a.name + '.csv'), '-', ended, '- %d lines in %.0f s' % (n, time.time() - t0))

main()
