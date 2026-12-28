# make_crash.py - Crash Bandicoot and his level Cortex Power, made from the player's own two discs and put
# into the game's folder. Nothing of either game is in this repository or in a download: this program makes it all.
#   Add-Crash-Bandicoot.bat (Windows) or .sh (Linux) in the game's folder starts it with the small Python a built game has.
#   python tools/crash/make_crash.py ["Crash Bandicoot (USA).cue"]     asks for the disc when none is given, or none that is there
#          [--disc <Treasure Planet disc>]    else the copy the setup keeps in disc/, or the one the game has noted
#          [--out <folder>]                   only write the files there, change nothing in the game: after a change to a tool,
#                                             it says whether they are still the same to the byte
#          [--keep]                           leave the working files
#
#   crash_tp.bin, crash_tp_179.bin   Crash for each of the game's two Jims (jim_disc.py, crash_to_tp.py)
#   crash_ride.bin                   Crash on the race vehicles (crash_ride.py)
#   mods/installed/treasureplanet.cortex-power-1    the level as a mod package of its own (../levels/tp_customlevel.py);
#                                    updates of the game leave that folder alone
# Any image the setup reads will do (.cue, .chd, .pbp ...), of both games' USA versions. About 25 seconds.
import argparse, glob, hashlib, json, os, re, shlex, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import jim_disc
from crash1_common import Disc, DiscError

ROOT = os.path.dirname(os.path.dirname(HERE))
LEVELS = os.path.join(ROOT, 'tools', 'levels')
CRASH, PLANET = ('SCUS-94900', 'Crash Bandicoot'), ('SCUS-94647', "Disney's Treasure Planet")
LEVEL, DONOR = 'S0000003', 'D2/LEVEL2'                              # Cortex Power on Crash's disc; the level whose code runs it
PACKAGE = os.path.join('treasureplanet.cortex-power-1', '1.0.0')
SWITCHES = ('treasureplanet.debug/characters', 'treasureplanet.cortex-power-1/cortex-power-1')      # both on the Mods page
BLOBS = ('crash_tp.bin', 'crash_tp_179.bin', 'crash_ride.bin')
# What good discs give, on any PC: the start of each file's SHA-256. A change to a tool that changes them on purpose changes them here.
SUMS = {'crash_tp.bin': '13f20a2c0f2b4359', 'crash_tp_179.bin': '2433018b462e7c23', 'crash_ride.bin': 'ea94740a8d90643d',
        'cortex-power-1.CORTEX1.WAD': 'd41c6d9979760b0e', 'cortex-power-1.CORTEX1.INF': 'af0c6fc99c1bdf96', 'cortex-power-1.CORTEX1.GEO': '97e31e18c94d4228'}


class Problem(Exception):
    """something the player can do something about, in plain words"""


def open_disc(path, game):
    serial, name = game
    disc = Disc(path)
    found = disc.serial()
    if found != serial:
        raise Problem(f'{os.path.basename(path)} is not the USA version of {name} ({serial})' + (f': it is {found}.' if found else '.'))
    return disc


def alone(out):
    """one at a time in a folder: a lock that the system lets go when this program ends, however it ends"""
    try:
        os.makedirs(out, exist_ok=True)
        lock = open(os.path.join(out, 'crash-build.lock'), 'a')
    except OSError as e: raise Problem(f'{out} can\'t be written: {e.strerror}.') from e
    try:
        if os.name == 'nt':
            import msvcrt
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except (BlockingIOError, PermissionError) as e:
        lock.close()
        raise Problem('This is running already, in another window.') from e
    except OSError: pass                                            # a disk without locks
    return lock


def game_folder():
    """the folder the game runs from: build-release, where the setup builds it"""
    folder = os.path.join(ROOT, 'build-release')
    program = next((p for p in (os.path.join(folder, 'TreasurePlanet_Recompiled' + end) for end in ('.exe', '')) if os.path.isfile(p)), None)
    if not program: raise Problem('The game is not set up in this folder yet. Start it once and let it build, then run this again.')
    try: open(program, 'r+b').close()                               # refused while it runs, on Windows and on Linux
    except OSError as e: raise Problem('The game is running, or its folder can\'t be written to. Close it, then run this again.') from e
    return folder


def typed(text):
    """a path as typed, pasted or dragged into the window"""
    text = text.strip()
    if text.startswith('& '): text = text[2:].strip()               # PowerShell
    if os.name != 'nt' and text and not os.path.exists(text):
        try: text = ' '.join(shlex.split(text))
        except ValueError: pass
    if text[:1] in '"\'' and text[-1:] == text[:1]: text = text[1:-1]
    return os.path.expanduser(text)


def ask(game):
    serial, name = game
    print(f'Which disc is your {name} (USA, {serial})?\n'
          'Drag its .cue file (or .chd, .pbp) into this window and press Enter.')
    try: path = typed(input('> '))
    except EOFError: path = ''
    if not path: raise Problem('No disc given.')
    return os.path.abspath(path)


def crash_disc(given):
    """(its image, the disc): of the files dropped on the start file (a .cue and its .bin, say) the one that opens as Crash, else the player is asked"""
    paths, trouble = [os.path.abspath(typed(path)) for path in given], None
    for path in paths:
        if not os.path.isfile(path): print(f'There is no file {path}')          # Windows cuts a dropped name at a & that has no space near it
    paths = [path for path in paths if os.path.isfile(path)] or [ask(CRASH)]
    for path in sorted(paths, key=lambda path: path.lower().endswith(('.bin', '.img', '.sub'))):
        try: return path, open_disc(path, CRASH)
        except (Problem, DiscError) as e: trouble = trouble or e
    raise trouble


def planet_disc(game):
    """the Treasure Planet disc: the copy the setup keeps in the game's folder, else the one the game has noted, else the player is asked"""
    known = [os.path.join(ROOT, 'disc', PLANET[1] + ' (USA).cue')]
    for folder in filter(None, (game, ROOT)):
        try: known.append(os.path.join(folder, open(os.path.join(folder, 'disc.cfg'), encoding='utf-8-sig').read().strip()))
        except (OSError, UnicodeDecodeError): pass
    for path in known:
        if not os.path.isfile(path): continue
        try: return open_disc(path, PLANET)
        except (Problem, DiscError, OSError): pass                  # damaged, or half of it gone: the next one
    return open_disc(ask(PLANET), PLANET)


class Job:
    """one of our tools at work, its words in a log"""
    def __init__(self, work, name, script, *args):
        self.name, self.log = name, os.path.join(work, name + '.log')
        with open(self.log, 'wb') as log:
            self.p = subprocess.Popen([sys.executable, '-E', '-s', '-X', 'utf8', script, *args], cwd=work, stdin=subprocess.DEVNULL,
                                      stdout=log, stderr=subprocess.STDOUT)

    def done(self):
        if self.p.wait(): raise RuntimeError(f'{self.name} failed:\n' + open(self.log, encoding='utf-8', errors='replace').read()[-1500:])


def put(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f: f.write(data)


def build(planet, crash, crash_image, work):
    """everything into `work`: the three files of Crash, the level's package"""
    j = lambda *names: os.path.join(work, *names)
    for name in (f'{DONOR}.INF', f'{DONOR}.WAD'): put(j('planet', *name.split('/')), planet.read('/' + name))
    for end in ('NSF', 'NSD'):
        path = next(p for p in crash.files if p.upper().endswith(f'/{LEVEL}.{end}'))
        put(j(f'{LEVEL}.{end}'), crash.read(path))
    for name, jim in (('jim.json', jim_disc.coat(planet)), ('jim_shirt.json', jim_disc.shirt(planet))): put(j(name), json.dumps(jim).encode())
    for race, rider in jim_disc.riders(planet).items(): put(j('ride', f'ride_{race}.json'), json.dumps(rider).encode())
    tool = lambda name: os.path.join(HERE, name)
    level = Job(work, 'level', os.path.join(LEVELS, 'tp_customlevel.py'), j('planet'), os.path.join(LEVELS, 'cortex_power_1.toml'),
                '--nsf', j(f'{LEVEL}.NSF'), '--package', j('package', PACKAGE))
    jobs = [level]
    try:
        print('  Crash, his moves and his spin ...', flush=True)
        jobs += [Job(work, 'model', tool('crash1_export.py'), crash_image, j('crash')), Job(work, 'spin', tool('crash1_export.py'), crash_image, j('spin'), 'WiBlG')]
        for job in jobs[1:]: job.done()
        model = j('crash', 'crash.json')
        print('  Crash in place of Jim, on foot and in the races ...', flush=True)
        jobs[1:] = [Job(work, 'coat', tool('crash_to_tp.py'), model, j('jim.json'), j('crash_tp.bin')),
                    Job(work, 'shirt', tool('crash_to_tp.py'), model, j('jim_shirt.json'), j('crash_tp_179.bin')),
                    Job(work, 'races', tool('crash_ride.py'), model, j('jim.json'), j('jim_shirt.json'),
                        os.path.join(glob.escape(j('ride')), 'ride_*.json'), j('crash_ride.bin'))]
        for job in jobs[1:]: job.done()
        print('  Cortex Power 1 ...', flush=True)
        level.done()
    finally:
        for job in jobs:
            if job.p.poll() is None: job.p.kill(); job.p.wait()


def unlike(work):
    """the files that are not what the discs gave here when this was made"""
    sums = {}
    for path in [os.path.join(work, name) for name in BLOBS] + glob.glob(os.path.join(glob.escape(os.path.join(work, 'package', PACKAGE, 'files')), '*')):
        with open(path, 'rb') as f: sums[os.path.basename(path)] = hashlib.sha256(f.read()).hexdigest()[:16]
    return {name: sums.get(name, 'missing') for name in SUMS if sums.get(name) != SUMS[name]}


stuck = []                                                          # files of the game that could not be put back


def move(path, to):
    """an antivirus program may be looking at a new file, and hold it for a moment"""
    for left in range(40, -1, -1):
        try: return os.replace(path, to)
        except PermissionError:
            if not left: raise
            time.sleep(0.25)


def place(work, out, names):
    """the finished files into the game's folder: all of them, or, when one can't be, none"""
    moved, place_of = [], [(os.path.join(work, name), os.path.join(out, to), os.path.join(work, 'old', str(k))) for k, (name, to) in enumerate(names.items())]
    os.makedirs(os.path.join(work, 'old'))
    try:
        for new, there, old in place_of:
            os.makedirs(os.path.dirname(there), exist_ok=True)
            for step in ([(there, old)] if os.path.lexists(there) else []) + [(new, there)]: move(*step); moved.append((there, *step))
    except BaseException as e:
        for name, path, to in reversed(moved):
            try: move(to, path)
            except OSError: stuck.append(name)
        if isinstance(e, PermissionError):
            raise Problem(f'{there} can\'t be replaced. Close the game and what else may use it, then run this again.') from e
        raise


def switched_on(game):
    """mods.ini, the switches the game reads when it starts and then writes anew, with ours on. Read the way the game does
    (psxrecomp's apply_switches): the first line of a switch counts, and only when it differs from what was on at the last start."""
    word = lambda text: text.strip(' \t\r"\'')
    try:
        with open(os.path.join(game, 'mods.ini'), encoding='utf-8', errors='surrogateescape', newline='') as f: lines = f.read().rstrip().split('\n')
    except FileNotFoundError: lines = []
    section, found = '', set()
    for i, line in enumerate(lines):
        line = word(re.split('[;#]', line)[0])
        a, b, eq = line.find('['), line.find(']'), line.find('=')
        if -1 < a < b and (eq < 0 or b < eq): section = word(line[a + 1:b]).lower(); continue
        if eq < 0 or not section: continue
        key = word(line[:eq])
        if section == 'last start': lines[i] = f'{key} = ' + ', '.join(name for name in map(word, line[eq + 1:].split(',')) if name and name not in SWITCHES)
        elif f'{section}/{key}' in SWITCHES and f'{section}/{key}' not in found: lines[i] = f'{key} = on'; found.add(f'{section}/{key}')
    for name in SWITCHES:
        if name not in found: lines += ['', '[{}]'.format(name.split('/')[0]), name.split('/')[1] + ' = on']
    return ('\n'.join(lines).lstrip('\n') + '\n').encode('utf-8', 'surrogateescape')


def main():
    for stream in (sys.stdout, sys.stderr): stream.reconfigure(errors='replace')
    a = argparse.ArgumentParser(description='Crash Bandicoot and his level Cortex Power for Treasure Planet Recompiled, from your own discs.')
    a.add_argument('crash', nargs='*', help='your Crash Bandicoot disc (USA, SCUS-94900): .cue, .chd, .pbp ...')
    a.add_argument('--disc', help='your Treasure Planet disc (else the one the game has)')
    a.add_argument('--out', help='only write the files to this folder')
    a.add_argument('--keep', action='store_true', help='leave the working files')
    o = a.parse_args()
    lock = work = None
    unchanged = lambda: 'Nothing was changed.' if not stuck else 'These could not be put back, so please run this again: ' + ', '.join(stuck)
    try:
        game = None if o.out else game_folder()
        out = os.path.abspath(o.out or game)
        lock = alone(out)
        planet = open_disc(os.path.abspath(o.disc), PLANET) if o.disc else planet_disc(game)
        image, crash = crash_disc(o.crash)
        work, t0 = os.path.join(out, 'crash-build'), time.time()
        shutil.rmtree(work, ignore_errors=True)                     # of a run that was cut off
        os.makedirs(work, exist_ok=True)
        print('Making Crash Bandicoot and Cortex Power 1 from your discs:', flush=True)
        build(planet, crash, image, work)
        odd, names = unlike(work), {name: name for name in BLOBS}
        names[os.path.join('package', PACKAGE)] = os.path.join('mods', 'installed', PACKAGE)
        if game:
            game_folder()                                           # not started in the meantime?
            put(os.path.join(work, 'mods.ini'), switched_on(game))
            names['mods.ini'] = 'mods.ini'
        place(work, out, names)
        print(f'Done, after {time.time() - t0:.0f} seconds.')
        if odd: print('Not the same as from the discs this was tested with, so one of your disc images may be damaged or changed:\n  '
                      + ', '.join(f'{name} {found}' for name, found in odd.items()))
        elif not game: print('All six files are as they should be.')
        if game:
            print('\nStart the game, and:\n'
                  '  Crash Bandicoot   F11 swaps Jim for Crash, on foot and in the races. Triangle spins.\n'
                  '  Cortex Power 1    Start Game, down to "Warp to Level 1", then Left: "Warp to Cortex Power 1".\n'
                  'Both have a switch on the Mods page. A save state only loads with those two as they were when you\n'
                  'made it; your memory cards are fine either way.')
        return 0
    except (Problem, DiscError) as e:
        print(f'\n{e}\n{unchanged()}')
    except KeyboardInterrupt:
        print(f'\nStopped. {unchanged()}')
    except Exception as e:                                          # a fault of ours, or a damaged disc image
        print(f'\nThis did not work: {type(e).__name__}: {e}\n{unchanged()} If your disc image is fine, please report it:\n'
              'https://github.com/kingTaven/TreasurePlanetRecomp/issues')
    finally:
        if work and not o.keep: shutil.rmtree(work, ignore_errors=True)
        if lock:
            lock.close()
            try: os.remove(lock.name)
            except OSError: pass
    return 1


if __name__ == '__main__':
    sys.exit(main())
