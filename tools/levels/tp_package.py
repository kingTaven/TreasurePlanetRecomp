# tp_package.py - deliver level files as a mod package: a level of its own (write_level: files added to the
# disc) or changed files laid over the game's own (write: disc overlays).
#
# The new WAD may not be bigger than the original: it is laid over it on the disc, padded to the
# original size, so the disc directory stays valid; the INF keeps its size (the same number of
# files). Only changed 2048-byte sectors become [[overlay]] payload files, each with the SHA-256
# of the new bytes and of the original bytes it covers. Overlays need the package's [[target]]
# pinned to the exact disc (`disc_sha256`, the SHA-256 of the disc's .bin), so level changes live
# in their own package: its format, resolver, target game and exe are copied from `like` (the
# Debug & Practice manifest). Each feature's block sits between marker lines; writing a feature
# again replaces its block and payload files and keeps the other features.
import hashlib, os, re, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tp_lpf_patch import disc_lba

try:
    import tomllib
except ImportError:
    sys.exit('needs Python 3.11 or newer (tomllib)')


GAME_ID = 'SCUS-94647'


def sha(b): return hashlib.sha256(b).hexdigest()


def sha_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''): h.update(chunk)
    return h.hexdigest()


def bin_of(image):
    """the data file the runtime fingerprints: a .cue's first FILE, else the image itself"""
    if image.lower().endswith('.cue'):
        for line in open(image, encoding='latin1'):
            mm = re.match(r'\s*FILE\s+"([^"]+)"', line, re.I) or re.match(r'\s*FILE\s+(\S+)', line, re.I)
            if mm: return os.path.join(os.path.dirname(image), mm.group(1))
        sys.exit(f'{image}: no FILE line')
    return image


def toml_str(s): return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'


def fit(old_wad, new_wad, old_inf, new_inf):
    """the new WAD padded to the original's size; refuses what cannot be laid over the original"""
    if len(new_wad) > len(old_wad): sys.exit(f'the new WAD is {len(new_wad) - len(old_wad)} bytes bigger than the original; it must fit its space')
    if len(new_inf) != len(old_inf): sys.exit('the INF changed size')
    return new_wad + bytes(len(old_wad) - len(new_wad))


def write(disc, level, wad_rel, old_wad, new_wad, old_inf, new_inf, feature, name, description,
          disc_image, like_path, package):
    """write (or rewrite) one feature of the overlay package"""
    inf_rel = wad_rel[:-4] + '.INF'
    like = tomllib.load(open(like_path, 'rb'))
    pkg_id, pkg_ver = os.path.basename(os.path.dirname(os.path.abspath(package))), os.path.basename(os.path.abspath(package))
    os.makedirs(os.path.join(package, 'files'), exist_ok=True)
    for f in os.listdir(os.path.join(package, 'files')):           # this feature's old payloads
        if f.startswith(feature + '.'): os.remove(os.path.join(package, 'files', f))
    disc_sha = sha_file(bin_of(disc_image))
    print(f'disc fingerprint (SHA-256 of {os.path.basename(bin_of(disc_image))}): {disc_sha}')
    overlays = []
    for fname_base, rel, old, new in ((level + '.WAD', wad_rel, old_wad, new_wad), (level + '.INF', inf_rel, old_inf, new_inf)):
        lba = disc_lba(disc, rel)
        s = 0
        while s < len(old):
            if old[s:s + 2048] == new[s:s + 2048]: s += 2048; continue
            e = s
            while e < len(old) and old[e:e + 2048] != new[e:e + 2048]: e += 2048
            e = min(e, len(old))
            fname = f'files/{feature}.{fname_base}.{s // 2048:05d}.bin'
            open(os.path.join(package, fname), 'wb').write(new[s:e])
            overlays.append((lba * 2048 + s, fname, sha(new[s:e]), sha(old[s:e]), f'{rel} +{s:#x}, {e - s} bytes'))
            s = e
    head = header(like, disc_sha, pkg_id, pkg_ver, package)
    lines = [f'# >>> tp_level_mod: {feature}', '[[feature]]', f'id = {toml_str(feature)}', f'name = {toml_str(name)}',
             f'description = {toml_str(description)}', f'group = {toml_str("Custom Levels")}', 'default_enabled = false', '']
    for off, fname, s_new, s_old, note in overlays:
        lines += [f'# {note}', '[[overlay]]', f'feature = {toml_str(feature)}', 'target = "disc_user"',
                  f'offset = {off}', f'file = {toml_str(fname)}', f'sha256 = {toml_str(s_new)}',
                  f'expected_sha256 = {toml_str(s_old)}', '']
    lines.append(f'# <<< tp_level_mod: {feature}')
    save(package, head, feature, lines)
    print(f'{pkg_id} {pkg_ver}: {feature}: {len(overlays)} overlay(s), '
          f'{sum(os.path.getsize(os.path.join(package, o[1])) for o in overlays)} bytes, in {package}')


def header(like, disc_sha, pkg_id, pkg_ver, package, name='Custom Levels'):
    """the manifest's head: format 7 once any feature of the package declares a custom level. disc_sha None:
    for any image of the game's disc (added files need no exact one, only overlays do)"""
    path = os.path.join(package, 'manifest.toml')
    old = open(path, encoding='utf-8').read() if os.path.exists(path) else ''
    fv = 7 if '[[record]]' in old else like['format_version']
    about = (['# Made by tools/levels (tp_package.py) on this PC, from the player\'s own discs: not to be passed on.'] if disc_sha is None else
             ['# Made by tools/levels (tp_package.py); overlays need the exact disc, hence disc_sha256.'])
    head = [f'# {pkg_id}: custom levels and level changes, laid over the disc.', *about,
            f'format_version = {fv}', f'id = {toml_str(pkg_id)}', f'version = {toml_str(pkg_ver)}',
            f'name = {toml_str(name)}', f'resolver = {toml_str(like.get("resolver", "declarative"))}',
            f'save_compatibility = {toml_str(like.get("save_compatibility", "shared"))}', '']
    for t in like['target']:
        head += ['[[target]]', f'game_id = {toml_str(t["game_id"])}']
        if t.get('exe_sha256'): head.append(f'exe_sha256 = {toml_str(t["exe_sha256"])}')
        head += ([f'disc_sha256 = {toml_str(disc_sha)}'] if disc_sha else []) + ['']
    return head


def save(package, head, feature, lines):
    """manifest.toml: the head, every other feature's block as it was, then this feature's (or
    without it, when lines is empty)"""
    path = os.path.join(package, 'manifest.toml')
    blocks = ''
    if os.path.exists(path):                                        # keep the other features' blocks
        old = open(path, encoding='utf-8').read().replace('\r\n', '\n')
        at_block = old.find('# >>> tp_level_mod: ')
        blocks = old[at_block:] if at_block >= 0 else ''
        blocks = re.sub(r'# >>> tp_level_mod: ' + re.escape(feature) + r'\n.*?# <<< tp_level_mod: '
                        + re.escape(feature) + r'\n?', '', blocks, flags=re.S).strip('\n')
    if lines and any(l.startswith('[[record]]') for l in lines):
        head = [('format_version = 7' if h.startswith('format_version') else h) for h in head]
    text = '\n'.join(head) + '\n' + (blocks + '\n\n' if blocks else '') + ('\n'.join(lines) + '\n' if lines else '')
    open(path, 'w', newline='\n', encoding='utf-8').write(text)


def remove(package, feature, disc_image, like_path):
    """drop one feature: its block and its payload files"""
    files = os.path.join(package, 'files')
    if os.path.isdir(files):
        for f in os.listdir(files):
            if f.startswith(feature + '.'): os.remove(os.path.join(files, f))
    path = os.path.join(package, 'manifest.toml')
    if not os.path.exists(path) or f'# >>> tp_level_mod: {feature}\n' not in open(path, encoding='utf-8').read().replace('\r\n', '\n'):
        return False
    like = tomllib.load(open(like_path, 'rb'))
    pkg_id, pkg_ver = os.path.basename(os.path.dirname(os.path.abspath(package))), os.path.basename(os.path.abspath(package))
    save(package, header(like, sha_file(bin_of(disc_image)), pkg_id, pkg_ver, package), feature, [])
    return True


def write_level(disc_image, like_path, package, feature, name, description, files, record, needs=()):
    """one custom level as its own feature: its files added to the disc
    ([[disc_file]], placed by the runtime in BLANK.BIN's space, [[disc_pool]]) and its
    definition for the game plugin ([[record]] kind = "level"). files: [(disc path "D1/NAME.WAD",
    bytes)]; record: the level's fields (name, wad, inf, donor, ...). needs: features of other packages
    that are on while this one is ("treasureplanet.debug/start-level"). disc_image and like_path None: a
    package of its own for any image of the game's disc, named after the level."""
    alone = like_path is None
    like = {'format_version': 7, 'target': [{'game_id': GAME_ID}]} if alone else tomllib.load(open(like_path, 'rb'))
    pkg_id, pkg_ver = os.path.basename(os.path.dirname(os.path.abspath(package))), os.path.basename(os.path.abspath(package))
    os.makedirs(os.path.join(package, 'files'), exist_ok=True)
    for f in os.listdir(os.path.join(package, 'files')):           # this feature's old payloads
        if f.startswith(feature + '.'): os.remove(os.path.join(package, 'files', f))
    disc_sha = sha_file(bin_of(disc_image)) if disc_image else None
    lines = [f'# >>> tp_level_mod: {feature}', '[[feature]]', f'id = {toml_str(feature)}', f'name = {toml_str(name)}',
             f'description = {toml_str(description)}', f'group = {toml_str("Custom Levels")}', 'default_enabled = true', '']
    for need in needs:
        other, _, what = need.partition('/')
        lines += ['[[requirement]]', f'feature = {toml_str(feature)}', f'package = {toml_str(other)}', f'requires_feature = {toml_str(what)}', '']
    lines += [
             '[[disc_pool]]', f'feature = {toml_str(feature)}', 'path = "BLANK.BIN"', '']
    total = 0
    for disc_path, data in files:
        fname = f'files/{feature}.{os.path.basename(disc_path)}'
        open(os.path.join(package, fname), 'wb').write(data)
        total += len(data)
        lines += ['[[disc_file]]', f'feature = {toml_str(feature)}', f'path = {toml_str(disc_path)}',
                  f'file = {toml_str(fname)}', f'sha256 = {toml_str(sha(data))}', '']
    lines += ['[[record]]', f'feature = {toml_str(feature)}', 'kind = "level"']
    for k, v in record.items():
        lines.append(f'{k} = {v}' if isinstance(v, int) else f'{k} = {toml_str(v)}')
    lines += ['', f'# <<< tp_level_mod: {feature}']
    save(package, header(like, disc_sha, pkg_id, pkg_ver, package, name if alone else 'Custom Levels'), feature, lines)
    print(f'{pkg_id} {pkg_ver}: {feature}: custom level "{name}", {len(files)} disc file(s), {total} bytes, in {package}')
