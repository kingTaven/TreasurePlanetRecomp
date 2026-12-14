#!/usr/bin/env bash
# The Linux release: one folder, packed as a .tar.xz and as an AppImage (RecompLauncher wants both, made from
# the same folder).
#
# Usage:
#   scripts/package_linux_release.sh <stage dir> <AppImage runtime> [out dir]
#     <stage dir>        what scripts/package_setup_release.sh <build-dir> linux-x64 staged:
#                        dist/stage-setup-linux-x64 (the setup program, built with the compiler pack's
#                        Ubuntu 22.04 sysroot, so it runs on glibc 2.35 and newer)
#     <AppImage runtime> runtime-x86_64 from github.com/AppImage/type2-runtime (static; needs no libfuse2),
#                        or none: the .tar.xz only
#     [out dir]          default dist/
# Writes treasureplanet-<VERSION>-linux-x64.tar.xz and treasureplanet-<VERSION>-linux-x64.AppImage.
# Needs python3, xz, and sqfstar (squashfs-tools 4.6+) or mksquashfs.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
STAGE="${1:?stage dir}"
RUNTIME="${2:?AppImage runtime (runtime-x86_64)}"
OUT="${3:-${ROOT}/dist}"
[[ -x "${STAGE}/TreasurePlanet_Recompiled" || -f "${STAGE}/TreasurePlanet_Recompiled" ]] \
  || { echo "error: ${STAGE} has no TreasurePlanet_Recompiled (a Linux setup stage?)" >&2; exit 1; }
if [[ "${RUNTIME}" != none ]]; then
  [[ -f "${RUNTIME}" ]] || { echo "error: no AppImage runtime at ${RUNTIME}" >&2; exit 1; }
  head -c 4 "${RUNTIME}" | grep -q $'\x7fELF' || { echo "error: ${RUNTIME} is not a program" >&2; exit 1; }
fi
VERSION="$(tr -d '[:space:]' < "${STAGE}/VERSION")"
NAME="treasureplanet-${VERSION}-linux-x64"
mkdir -p "${OUT}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/treasureplanet-pack.XXXXXX")"
trap 'rm -rf "${WORK}"' EXIT

# The folder: the stage, the start script, and what an AppImage needs at its top (a .desktop file, its icon, and
# .DirIcon, a plain copy: links can't be made on every drive this runs from).
APPDIR="${WORK}/TreasurePlanetRecompiled"
cp -R "${STAGE}" "${APPDIR}"
cp "${ROOT}/scripts/linux/AppRun" "${APPDIR}/AppRun"
cp "${ROOT}/scripts/linux/treasureplanet-recompiled.desktop" "${APPDIR}/"
cp "${ROOT}/assets/psxrecomp.png" "${APPDIR}/treasureplanet-recompiled.png"
cp "${ROOT}/assets/psxrecomp.png" "${APPDIR}/.DirIcon"
for f in recomplauncher.json VERSION game.toml; do
  [[ -f "${APPDIR}/${f}" ]] || { echo "error: ${f} missing from the stage" >&2; exit 1; }
done
# A retail BIOS by name (scph1001.bin, US-PSX-SCPH1001.BIN; the framework's SCPH*.toml and seed .json are not
# dumps) or by size (512 KB, any name; OpenBIOS's is the one allowed).
if find "${APPDIR}" -name 'recompdata' -o -iname '*scph*.bin' -o -iname '*scph*.rom' \
     -o \( -type f -size 524288c ! -path "${APPDIR}/psxrecomp/bios/openbios.bin" \) | grep -q .; then
  echo "error: the stage holds a recompdata folder or a retail BIOS: never shipped" >&2; exit 1
fi
# No trace of the PC that built it: no file may name this machine's home folder, a Windows drive as WSL shows it
# (/mnt/c/...), the checkout or the stage, or the computer's name. The words come from this machine, never the repo.
traces=("${ROOT}" "$(cd "${STAGE}" && pwd -P)")
[[ -n "${HOME:-}" && "${HOME}" != / && "${HOME}" != /root ]] && traces+=("${HOME}")
host="$(hostname 2>/dev/null || true)"
[[ ${#host} -ge 5 && "${host}" != localhost* ]] && traces+=("${host}")
fixed=(); for t in "${traces[@]}"; do fixed+=(-e "${t}"); done
found="$( { grep -r -a -l -i -F "${fixed[@]}" "${APPDIR}"; grep -r -a -l -E '/mnt/[a-z]/' "${APPDIR}"; } | sort -u || true)"
if [[ -n "${found}" ]]; then
  echo "error: these files name the PC that built them (its home folder, drives, build folders or name):" >&2
  printf '%s\n' "${found//"${APPDIR}/"/  }" >&2; exit 1
fi

# The build's fingerprint (every file's name and content). AppRun compares it with the one a folder was set up
# from, so a rebuilt release with the same VERSION still replaces the old files and the game is built again.
( cd "${APPDIR}" && find . -type f ! -name BUILD-ID -print0 | LC_ALL=C sort -z | xargs -0 sha256sum \
  | sha256sum | cut -c1-16 ) > "${APPDIR}/BUILD-ID"
echo "build id $(cat "${APPDIR}/BUILD-ID")"

# The tarball: the folder inside TreasurePlanetRecompiled/, so unpacking a new version over the old one keeps the
# built game, saves and settings.
python3 "${ROOT}/scripts/linux/make_tar.py" "${APPDIR}" "${WORK}/release.tar" "TreasurePlanetRecompiled/"
xz -9 -T0 -c "${WORK}/release.tar" > "${OUT}/${NAME}.tar.xz"
tar -tvJf "${OUT}/${NAME}.tar.xz" TreasurePlanetRecompiled/TreasurePlanet_Recompiled TreasurePlanetRecompiled/AppRun
if [[ "${RUNTIME}" == none ]]; then
  (cd "${OUT}" && sha256sum "${NAME}.tar.xz" && du -h "${NAME}.tar.xz")
  exit 0
fi

# The AppImage: the same folder as its root, SquashFS (zstd) after the runtime.
python3 "${ROOT}/scripts/linux/make_tar.py" "${APPDIR}" "${WORK}/root.tar"
if command -v sqfstar >/dev/null 2>&1; then
  sqfstar -quiet -comp zstd -Xcompression-level 19 -force "${WORK}/root.sqfs" < "${WORK}/root.tar"
else                               # squashfs-tools before 4.6: unpack on this disk (a Linux one), then mksquashfs
  mkdir "${WORK}/root"
  tar -xf "${WORK}/root.tar" -C "${WORK}/root"
  mksquashfs "${WORK}/root" "${WORK}/root.sqfs" -quiet -noappend -all-root -comp zstd -Xcompression-level 19
fi
cat "${RUNTIME}" "${WORK}/root.sqfs" > "${OUT}/${NAME}.AppImage"
chmod 755 "${OUT}/${NAME}.AppImage"

# Checks: the image's root holds the start script, the program and recomplauncher.json (RecompLauncher reads the
# manifest straight from the SquashFS), each executable where it must be.
offset="$(stat -c %s "${RUNTIME}")"
listing="$(unsquashfs -o "${offset}" -lln "${OUT}/${NAME}.AppImage" 2>/dev/null || true)"
for want in 'squashfs-root/AppRun' 'squashfs-root/TreasurePlanet_Recompiled' 'squashfs-root/recomplauncher.json' \
            'squashfs-root/psxrecomp/recompiler/build/psxrecomp-game'; do
  line="$(grep -E " ${want}\$" <<<"${listing}" || true)"
  [[ -n "${line}" ]] || { echo "error: ${want#squashfs-root/} is not in the AppImage" >&2; exit 1; }
  case "${want}" in *.json) ;; *) [[ "${line}" == -rwxr-xr-x* ]] || { echo "error: ${want#squashfs-root/} is not executable: ${line}" >&2; exit 1; } ;; esac
done
(cd "${OUT}" && sha256sum "${NAME}.tar.xz" "${NAME}.AppImage" && du -h "${NAME}.tar.xz" "${NAME}.AppImage")
