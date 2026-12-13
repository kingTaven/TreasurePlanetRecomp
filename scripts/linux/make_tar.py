#!/usr/bin/env python3
"""make_tar.py <folder> <out.tar> [prefix/] - the release folder as a tar, with the permissions a player's PC needs.

Each file's mode is decided here, not read from the disk: the folder may sit on a Windows drive (WSL, Git Bash),
where every file looks executable, or on a CI runner's checkout. Programs (ELF) and scripts (#!) get 0755,
everything else 0644, folders 0755; owner root, files sorted, so two packs of the same folder are the same.
Links are kept as links (relative ones only make sense in a release). The AppImage is made from the tar without a
prefix (sqfstar), the .tar.xz from the one with TreasurePlanetRecompiled/ in front.
"""
import os
import sys
import tarfile


def is_program(path):
    with open(path, 'rb') as f:
        head = f.read(4)
    return head == b'\x7fELF' or head[:2] == b'#!'


def main():
    src, out = sys.argv[1], sys.argv[2]
    prefix = sys.argv[3] if len(sys.argv) > 3 else ''
    progs = files = 0
    with tarfile.open(out, 'w', format=tarfile.PAX_FORMAT) as tar:
        def add(full, name):
            nonlocal progs, files
            st = os.lstat(full)
            info = tarfile.TarInfo(name)
            info.mtime = int(st.st_mtime)
            info.uid = info.gid = 0
            info.uname = info.gname = 'root'
            if os.path.islink(full):
                info.type = tarfile.SYMTYPE
                info.linkname = os.readlink(full)
                info.mode = 0o777
                tar.addfile(info)
            elif os.path.isdir(full):
                info.type = tarfile.DIRTYPE
                info.mode = 0o755
                tar.addfile(info)
            else:
                info.size = st.st_size
                info.mode = 0o755 if is_program(full) else 0o644
                progs += info.mode == 0o755
                files += 1
                with open(full, 'rb') as f:
                    tar.addfile(info, f)
        if prefix:
            add(src, prefix.rstrip('/'))
        for root, dirs, names in os.walk(src):
            dirs.sort()
            rel = os.path.relpath(root, src)
            base = '' if rel == '.' else rel.replace(os.sep, '/') + '/'
            for d in dirs:
                add(os.path.join(root, d), prefix + base + d)
            for n in sorted(names):
                add(os.path.join(root, n), prefix + base + n)
    print('%s: %d files, %d of them programs or scripts' % (out, files, progs))


if __name__ == '__main__':
    main()
