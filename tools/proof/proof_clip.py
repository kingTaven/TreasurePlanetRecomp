#!/usr/bin/env python3
"""proof_clip.py - a film of the proof: the title screen's three demos, BizHawk's picture on the left and the
recompilation's on the right, one picture for each game step, with the step and Jim's place from each side's own
CSV underneath. Needs Python with Pillow, and ffmpeg.

First record both sides with pictures:
  python proof_bizhawk.py --bizhawk <folder> --cue <.cue> --out <dir> --shots <dir>/bizhawk_shots
  python proof_recomp.py --disc <.cue> --out <dir> --shots <dir>/recomp_shots --set video.supersampling=4 --set video.window_width=1216
then:
  python proof_clip.py --dir <dir> --out <film.mp4> [--still <picture.jpg> --still-at 1:400] [--check 1:100,2:300]

Lined up by the demo's place in its button recording, like proof_compare.py: for each place the last line of the
CSV with it (the step is done), and the picture taken --lag-bizhawk / --lag-recomp lines after that one, because a
step's picture reaches the screen a little after the step is done. The recompilation writes a picture only when
its window got a new one, so there the newest picture up to that line is taken (measured: 0 and 1 fit all demos). --check writes single pictures of those steps
(<out>_check_<demo>_<step>.jpg) to look at before trusting the lags.
"""
import argparse, csv, os, subprocess, sys
from PIL import Image, ImageDraw, ImageFont

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('--dir', required=True, help='the folder with bizhawk.csv, recomp.csv, bizhawk_shots, recomp_shots')
ap.add_argument('--out', required=True); ap.add_argument('--still', default=''); ap.add_argument('--still-at', default='1:400')
ap.add_argument('--check', default='', help='DEMO:STEP,... write only these pictures')
ap.add_argument('--lag-bizhawk', type=int, default=0); ap.add_argument('--lag-recomp', type=int, default=1)
ap.add_argument('--kbps', type=int, default=900); ap.add_argument('--ffmpeg', default='ffmpeg')
ap.add_argument('--font', default='', help='a .ttf file (default: Segoe UI or DejaVu Sans)')
ap.add_argument('--left', default='PlayStation emulator (BizHawk)'); ap.add_argument('--right', default='Treasure Planet Recompiled 1.0.0')
a = ap.parse_args()
W, H, PW, PH, FPS, FADE = 1920, 1080, 912, 684, 30, 8
LX, RX, PY, BG, INK, DIM = 32, W - 32 - PW, 148, (14, 17, 22), (236, 238, 242), (160, 168, 180)

def font(size, bold=False):
    names = [a.font] if a.font else [r'C:\Windows\Fonts\segoeuib.ttf' if bold else r'C:\Windows\Fonts\segoeui.ttf',
                                     'DejaVuSans-Bold.ttf' if bold else 'DejaVuSans.ttf']
    for n in names:
        try: return ImageFont.truetype(n, size)
        except OSError: pass
    raise SystemExit('no font found: give --font FILE.ttf')
F_HEAD, F_LINE, F_NUM = font(46, True), font(40), font(44, True)

def demos(path):
    """per demo (1 to 3): {step: (line, x, y, z)}, the last line of each place in the recording"""
    out = {1: {}, 2: {}, 3: {}}; best = {}
    for r in csv.DictReader(open(path, encoding='utf-8')):
        slot, pos, base = int(r['slot']), int(r['recpos']), int(r['recfile'])
        if not (2 <= slot <= 4 and r['demo'] == '1' and pos >= base + 0x1F4): continue
        k, key = (pos - base - 0x1F0) // 4, (slot, (pos - base - 0x1F0) // 4)
        if key not in best or int(r['step']) <= best[key]:
            best[key] = int(r['step']); out[slot - 1][k] = (int(r['n']), int(r['x']), int(r['y']), int(r['z']))
    return out

def shown(folder):
    """the part of the emulator's pictures that is ever not black: its frame has empty black edges beside the game's picture"""
    names = sorted(os.listdir(folder)); box = None
    for n in names[::max(1, len(names) // 40)]:
        b = Image.open(os.path.join(folder, n)).convert('L').point(lambda v: 255 if v > 24 else 0).getbbox()
        if b: box = b if not box else (min(box[0], b[0]), min(box[1], b[1]), max(box[2], b[2]), max(box[3], b[3]))
    return box
BOX = None

def picture(folder, line, whole_window):
    for back in range(8):                                 # a side that writes a picture only when the screen got a new one:
        p = os.path.join(folder, '%06d.png' % (line - back))   # the newest up to that line is what the screen shows
        if os.path.exists(p): break
    else: return None
    im = Image.open(p).convert('RGB')
    if not whole_window and BOX: im = im.crop(BOX)
    if whole_window and im.width * 3 > im.height * 4:      # the window is wider than the 4:3 picture in its middle: without the black sides
        w = round(im.height * 4 / 3); im = im.crop(((im.width - w) // 2, 0, (im.width - w) // 2 + w, im.height))
    return im.resize((PW, PH), Image.LANCZOS)

def centred(d, x, y, text, f, fill): d.text((x - d.textlength(text, font=f) / 2, y), text, font=f, fill=fill)

BOX = shown(os.path.join(a.dir, 'bizhawk_shots')); print('the emulator\'s picture without its black edges:', BOX, flush=True)
B, R = demos(os.path.join(a.dir, 'bizhawk.csv')), demos(os.path.join(a.dir, 'recomp.csv'))
last = [None, None]
def frame(demo, k, fade=1.0):
    im = Image.new('RGB', (W, H), BG); d = ImageDraw.Draw(im)
    centred(d, LX + PW / 2, 62, a.left, F_HEAD, INK); centred(d, RX + PW / 2, 62, a.right, F_HEAD, INK)
    b, r = B[demo].get(k), R[demo].get(k)
    for i, (side, x, folder, lag) in enumerate(((b, LX, 'bizhawk_shots', a.lag_bizhawk), (r, RX, 'recomp_shots', a.lag_recomp))):
        pic = picture(os.path.join(a.dir, folder), side[0] + lag, i == 1) if side else None
        pic = pic or last[i]; last[i] = pic                 # no picture taken on that line: the one before stays
        if pic: im.paste(pic if fade >= 1 else Image.blend(Image.new('RGB', pic.size, BG), pic, fade), (x, PY))
    centred(d, W / 2, PY + PH + 34, "The game's own demo, played from the buttons recorded on the disc", F_LINE, DIM)
    n = max(B[demo])
    place = lambda s: '%d / %d / %d' % s[1:]
    if b and r and b[1:] == r[1:]: where = "Jim's place: %s on both" % place(b)
    else: where = "Jim's place: %s  |  %s" % (place(b) if b else '?', place(r) if r else '?')
    centred(d, W / 2, PY + PH + 104, 'Demo %d, step %d of %d' % (demo, k, n) + '        ' + where, F_NUM, INK)
    return im

at = lambda s: tuple(int(v) for v in s.split(':'))
if a.check:
    for dk in a.check.split(','):
        d_, k_ = at(dk); frame(d_, k_).save('%s_check_%d_%d.jpg' % (os.path.splitext(a.out)[0], d_, k_), quality=88)
    sys.exit(0)
raw = os.path.splitext(a.out)[0] + '_raw.mkv'
enc = subprocess.Popen([a.ffmpeg, '-loglevel', 'error', '-y', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-s', '%dx%d' % (W, H), '-r', str(FPS), '-i', '-',
                        '-c:v', 'libx264', '-preset', 'ultrafast', '-crf', '10', '-pix_fmt', 'yuv420p', raw], stdin=subprocess.PIPE)
unequal = total = 0
for demo in (1, 2, 3):
    steps = sorted(set(B[demo]) & set(R[demo])); last[:] = [None, None]
    for i, k in enumerate(steps):
        fade = min(1.0, (i + 1) / FADE, (len(steps) - i) / FADE)
        im = frame(demo, k, fade); enc.stdin.write(im.tobytes()); total += 1
        unequal += B[demo][k][1:] != R[demo][k][1:]
        if a.still and (demo, k) == at(a.still_at):
            q = 90
            while True:                                      # about 200 KB
                im.save(a.still, quality=q)
                if os.path.getsize(a.still) < 230000 or q <= 40: break
                q -= 6
enc.stdin.close(); enc.wait()
null = 'NUL' if os.name == 'nt' else '/dev/null'
common = [a.ffmpeg, '-loglevel', 'error', '-y', '-i', raw, '-an', '-c:v', 'libx264', '-preset', 'slow', '-b:v', '%dk' % a.kbps, '-pix_fmt', 'yuv420p',
          '-passlogfile', os.path.splitext(a.out)[0] + '_pass']
subprocess.run(common + ['-pass', '1', '-f', 'mp4', null], check=True)
subprocess.run(common + ['-pass', '2', '-movflags', '+faststart', a.out], check=True)
os.remove(raw)
for f in os.listdir(os.path.dirname(os.path.abspath(a.out))):
    if '_pass' in f and f.startswith(os.path.basename(os.path.splitext(a.out)[0])): os.remove(os.path.join(os.path.dirname(os.path.abspath(a.out)), f))
print('%s: %d pictures, %.1f s, %.2f MB; steps where Jim\'s place differs: %d' % (a.out, total, total / FPS, os.path.getsize(a.out) / 1e6, unequal))
