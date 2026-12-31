# test_make_crash.py - make_crash.py on what players' PCs do to it: a file another program holds, a run that is stopped, odd
# switch files, two windows at once, a .cue dropped with its .bin. Needs no disc; about 15 seconds.
#   python tools/crash/test_make_crash.py
import io, os, re, shutil, subprocess, sys, tempfile, threading, time, unittest
from contextlib import redirect_stdout
from unittest import mock
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_crash as M

NAMES = {'a.bin': 'a.bin', 'b.bin': 'b.bin', os.path.join('package', 'x'): os.path.join('mods', 'installed', 'x'), 'mods.ini': 'mods.ini'}


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='utf-8', newline='') as f: f.write(text)


def text(path):
    with open(path, encoding='utf-8') as f: return f.read()


def hold(path):
    """the file open for this program alone, as an antivirus program has it"""
    import ctypes
    create = ctypes.WinDLL('kernel32', use_last_error=True).CreateFileW
    create.restype = ctypes.c_void_p
    handle = create(path, 0x80000000, 0, None, 3, 0, None)
    assert handle != ctypes.c_void_p(-1).value, f'{path}: {ctypes.get_last_error()}'
    return lambda: ctypes.windll.kernel32.CloseHandle(ctypes.c_void_p(handle))


class Case(unittest.TestCase):
    def setUp(self):
        self.game = tempfile.mkdtemp(prefix='[make crash] ')
        self.work = os.path.join(self.game, 'crash-build')
        self.addCleanup(shutil.rmtree, self.game, True)
        M.stuck.clear()

    def files(self):
        return {os.path.relpath(os.path.join(d, f), self.game): text(os.path.join(d, f)) for d, _, names in os.walk(self.game) for f in names if not d.startswith(self.work)}


class Placing(Case):
    def fill(self, old=True):
        for name, to in NAMES.items():
            inside = '' if '.' in name else os.sep + 'one.wad'
            write(os.path.join(self.work, name) + inside, 'new ' + name)
            if old: write(os.path.join(self.game, to) + inside, 'old ' + name)
        if old: write(os.path.join(self.game, 'mods', 'installed', 'x', 'gone.wad'), 'only in the old one')

    def test_new_and_over_old(self):
        for old in (False, True):
            shutil.rmtree(self.work, True)
            self.fill(old)
            M.place(self.work, self.game, NAMES)
            self.assertEqual(self.files(), {'a.bin': 'new a.bin', 'b.bin': 'new b.bin', 'mods.ini': 'new mods.ini',
                                            os.path.join('mods', 'installed', 'x', 'one.wad'): 'new ' + os.path.join('package', 'x')})

    @unittest.skipIf(os.name != 'nt', 'Linux moves files that are in use')
    def test_held_for_a_moment(self):
        self.fill()
        for path in (os.path.join(self.game, 'b.bin'), os.path.join(self.work, 'package', 'x', 'one.wad')):
            threading.Timer(1.5, hold(path)).start()
        t0 = time.time()
        M.place(self.work, self.game, NAMES)
        self.assertGreater(time.time() - t0, 1)
        self.assertEqual({words.split()[0] for words in self.files().values()}, {'new'})

    @unittest.skipIf(os.name != 'nt', 'Linux moves files that are in use')
    def test_held_for_good(self):
        for name in ('b.bin', os.path.join('mods', 'installed', 'x', 'one.wad'), 'mods.ini'):
            shutil.rmtree(self.work, True)
            self.fill()
            was, free = self.files(), hold(os.path.join(self.game, name))
            with mock.patch('time.sleep'), self.assertRaises(M.Problem) as e: M.place(self.work, self.game, NAMES)
            free()
            self.assertIn(os.path.join(self.game, name.replace(os.sep + 'one.wad', '')) + " can't be replaced", str(e.exception))
            self.assertEqual((self.files(), M.stuck), (was, []))

    def test_not_put_back(self):
        self.fill()
        move, there = M.move, os.path.join(self.game, 'a.bin')
        def some(path, to):
            if to == os.path.join(self.game, 'b.bin'): raise PermissionError(13, 'held')
            if path == os.path.join(self.work, 'old', '0'): raise PermissionError(13, 'held')
            move(path, to)
        with mock.patch.object(M, 'move', some), self.assertRaises(M.Problem): M.place(self.work, self.game, NAMES)
        self.assertEqual(M.stuck, [os.path.join(self.game, 'b.bin'), there])

    def test_stopped_half_way(self):
        for n in range(1, 9):
            for old in (True, False):
                shutil.rmtree(self.game); os.makedirs(self.game)
                self.fill(old)
                was, done, move = self.files(), [], M.move
                def some(path, to):
                    done.append(path)
                    if len(done) == n: raise KeyboardInterrupt
                    move(path, to)
                with mock.patch.object(M, 'move', some):
                    if n > (8 if old else 4): M.place(self.work, self.game, NAMES); continue
                    with self.assertRaises(KeyboardInterrupt): M.place(self.work, self.game, NAMES)
                self.assertEqual((self.files(), M.stuck), (was, []))


class Switches(Case):
    CRASH, LEVEL = M.SWITCHES

    def read(self):
        """what the game makes of the file (psxrecomp's ModPackageManager::apply_switches): {switch: on} of the lines it acts on"""
        lines, on, last, section = {}, set(), False, ''
        for raw in self.text.replace('\r', '').split('\n'):
            line = re.split('[;#]', raw)[0].strip(' \t\r"\'')
            a, b, eq = line.find('['), line.find(']'), line.find('=')
            if a != -1 and b != -1 and a < b and (eq == -1 or b < eq):
                section = line[a + 1:b].strip(' \t\r"\'').lower(); last = last or section == 'last start'; continue
            if eq == -1 or not section: continue
            key, value = line[:eq].strip(' \t\r"\''), line[eq + 1:].strip(' \t\r"\'')
            if section == 'last start': on |= {name.strip(' \t\r"\'') for name in value.split(',')}
            else: lines.setdefault(f'{section}/{key}', value.lower() in ('on', '1', 'true', 'yes'))
        return {name: want for name, want in lines.items() if not last or want != (name in on)}

    def after(self, text):
        if text is not None: write(os.path.join(self.game, 'mods.ini'), text)
        self.text = M.switched_on(self.game).decode('utf-8')
        return self.read()

    def test_no_file_yet(self):
        for text in (None, '', '\n'): self.assertEqual(self.after(text), {self.CRASH: True, self.LEVEL: True})

    def test_odd_lines(self):
        for text in ('[treasureplanet.debug]\ncharacters = off\n', '  [treasureplanet.debug]\n   characters=off\n', '\ufeff[treasureplanet.debug]\r\ncharacters = off\r\n',
                     '[TreasurePlanet.Debug] ; the mods\n"characters" = off # no\n', '[treasureplanet.debug]\ncharacters = off\ncharacters = off\n',
                     '[treasureplanet.debug]\nammo = on\n[treasureplanet.cortex-power-1]\ncortex-power-1 = off', '; only a comment'):
            self.assertEqual({k: v for k, v in self.after(text).items() if k in M.SWITCHES}, {self.CRASH: True, self.LEVEL: True}, text)
            self.assertEqual(self.text.count('characters ='), max(1, text.count('characters') if text.count('characters = off\n') == 2 else 1), text)

    def test_nothing_else_changes(self):
        text = ('; The mods\n\n[treasureplanet.debug]\n; Ammo\nammo = off\ninvuln = on\ncharacters = on\n\n[treasureplanet.cortex-power-1]\ncortex-power-1 = off\n\n'
                '; What was on\n[last start]\non = treasureplanet.debug/ammo, treasureplanet.debug/characters\n')
        self.assertEqual(self.after(text), {'treasureplanet.debug/ammo': False, 'treasureplanet.debug/invuln': True, self.CRASH: True, self.LEVEL: True})
        self.assertEqual(self.text, text.replace('cortex-power-1 = off', 'cortex-power-1 = on').replace('ammo, treasureplanet.debug/characters', 'ammo'))

    def test_switched_off_in_the_menu(self):
        self.assertEqual(self.after('[treasureplanet.debug]\ncharacters = on\n[last start]\non = treasureplanet.debug/characters\n'), {self.CRASH: True, self.LEVEL: True})


class Discs(Case):
    def pick(self, given, good, typed_in=''):
        """which file is taken, when only those in `good` are Crash's disc"""
        def disc(path, game):
            if os.path.basename(path) not in good: raise M.Problem(os.path.basename(path) + ' is not it')
            return 'disc'
        said = io.StringIO()
        with mock.patch.object(M, 'open_disc', disc), mock.patch('builtins.input', lambda _: typed_in), redirect_stdout(said):
            return os.path.basename(M.crash_disc(given)[0]), said.getvalue()

    def test_what_is_dropped(self):
        paths = [os.path.join(self.game, name) for name in ('Crash (USA).bin', 'Crash (USA).cue', 'other.cue')]
        for path in paths: write(path, '')
        both = ('Crash (USA).cue', 'Crash (USA).bin')
        self.assertEqual(self.pick(paths[:2], both), ('Crash (USA).cue', ''))
        self.assertEqual(self.pick(paths, ('Crash (USA).bin',)), ('Crash (USA).bin', ''))
        self.assertEqual(self.pick([paths[1]], both)[0], 'Crash (USA).cue')
        self.assertEqual(self.pick([], both, f'"{paths[1]}"')[0], 'Crash (USA).cue')
        with self.assertRaisesRegex(M.Problem, 'other.cue is not it'): self.pick([paths[2]], both)

    def test_cut_off_name(self):
        path = os.path.join(self.game, 'Crash&Co', 'Crash.cue')
        write(path, '')
        name, said = self.pick([os.path.join(self.game, 'Crash')], ('Crash.cue',), path)
        self.assertEqual(name, 'Crash.cue')
        self.assertIn('There is no file', said)


class Alone(Case):
    def test_two_windows(self):
        lock = M.alone(self.game)
        second = [sys.executable, '-c', 'import sys; sys.path.insert(0, sys.argv[1]); import make_crash as M\ntry: M.alone(sys.argv[2]); print("in")\nexcept M.Problem as e: print(e)',
                  os.path.dirname(os.path.abspath(M.__file__)), self.game]
        said = lambda: subprocess.run(second, capture_output=True, text=True).stdout.strip()
        self.assertEqual(said(), 'This is running already, in another window.')
        lock.close()
        self.assertEqual(said(), 'in')



class Packed(Case):
    def test_all_it_imports(self):
        """what the tools in the player's download import is in it too: the packer has a list"""
        text = open(os.path.join(M.ROOT, 'scripts', 'package_setup_release.sh'), encoding='utf-8').read()
        packed = {d + '/' + n for d, names in re.findall(r'(crash|levels)/\{([\w,]+)\}\.py', text) for n in names.split(',')}
        self.assertGreater(len(packed), 20)
        ours = {f[:-3]: d + '/' + f[:-3] for d in ('crash', 'levels') for f in os.listdir(os.path.join(M.ROOT, 'tools', d)) if f.endswith('.py')}
        for tool in sorted(packed):
            for line in open(os.path.join(M.ROOT, 'tools', *tool.split('/')) + '.py', encoding='utf-8'):
                m = re.match(r'from (\w+) import|import (.+)', line)
                names = [m[1]] if m and m[1] else [n.split()[0] for n in m[2].split(',')] if m else []
                for n in names: self.assertIn(ours.get(n, tool), packed, f'{tool} needs {n}')


if __name__ == '__main__': unittest.main()
