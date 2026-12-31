#!/usr/bin/env bash
# Thin wrapper around the shared psxrecomp setup-host packager.
#
# Usage:
#   scripts/package_setup_release.sh <build-dir> <artifact-tag> [recompiler-build-dir]
#
# Writes: dist/treasureplanet-<VERSION>-<artifact-tag>.zip
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${1:-}"
ARTIFACT_TAG="${2:-}"
RECOMPILER_BUILD="${3:-build-recompiler}"

if [[ -z "${BUILD_DIR}" || -z "${ARTIFACT_TAG}" ]]; then
  echo "usage: $0 <build-dir> <artifact-tag> [recompiler-build-dir]" >&2
  exit 2
fi

# The framework packager stages mods/ by default (the catalog next to the exe and the source
# catalog for the setup host's rebuild). It stops on a --project-* path that does not exist,
# so each optional one below is added only when it is there.
PACKAGER="${ROOT}/psxrecomp/tools/package_setup_host.sh"
if [[ ! -f "${PACKAGER}" ]]; then
  echo "error: missing ${PACKAGER} (psxrecomp submodule)" >&2
  exit 1
fi
chmod +x "${PACKAGER}" 2>/dev/null || true

EXTRA_PROJECT=()
if [[ -f "${ROOT}/catalog_identity.json" ]]; then
  EXTRA_PROJECT+=(--project-file catalog_identity.json)
fi
if [[ -f "${ROOT}/framework_pins.txt" ]]; then
  EXTRA_PROJECT+=(--project-file framework_pins.txt)
fi
# RecompLauncher (recomplauncher.com) reads this at the top of the zip: the disc it asks for, the
# windowless setup step (--prepare), how to start the game, its settings and saves.
if [[ -f "${ROOT}/recomplauncher.json" ]]; then
  EXTRA_PROJECT+=(--project-file recomplauncher.json)
fi
# Default in-game options (CMakeLists.txt copies the file beside the exe).
if [[ -f "${ROOT}/game_options.toml" ]]; then
  EXTRA_PROJECT+=(--project-file game_options.toml)
fi
# The mod plugins CMakeLists.txt compiles into the runtime: without src/ the setup's rebuild
# stops at configure ("Cannot find source file").
if [[ -d "${ROOT}/src" ]]; then
  EXTRA_PROJECT+=(--project-dir src)
fi
# Preloaded mod packages (mods/preloaded/packages/<id>). The plugins above are compiled
# in but switch themselves on through these marker files; without them no mod is enabled.
if [[ -d "${ROOT}/mods" ]]; then
  EXTRA_PROJECT+=(--project-dir mods)
fi
# The default program icon: CMakeLists.txt names assets/psxrecomp.ico, so a zip without
# assets/ can't configure, and the psxrecomp.png beside it becomes the window icon.
if [[ -d "${ROOT}/assets" ]]; then
  EXTRA_PROJECT+=(--project-dir assets)
fi
# Our framework changes. The staged psxrecomp/ already has them applied; the patch
# ships too, because CMakeLists.txt names it.
if [[ -d "${ROOT}/patches" ]]; then
  EXTRA_PROJECT+=(--project-dir patches)
fi
# The program icon: CMakeLists.txt runs this at configure, on the player's PC, to copy the game's
# memory-card skull off their disc (nothing of the game's is in the zip).
if [[ -f "${ROOT}/scripts/game_icon.py" ]]; then
  EXTRA_PROJECT+=(--project-file scripts/game_icon.py)
fi
# Crash Bandicoot and his level Cortex Power, made on the player's PC from their own discs (tools/crash/make_crash.py):
# its start file for this system, and the programs it uses. Nothing of either game is in the zip.
case "${ARTIFACT_TAG}" in
  windows*) EXTRA_PROJECT+=(--project-file Add-Crash-Bandicoot.bat) ;;
  *)        EXTRA_PROJECT+=(--project-file Add-Crash-Bandicoot.sh) ;;
esac
for _tool in crash/{make_crash,jim_disc,crash1_common,crash1_export,crash1_world,crash1_zones}.py \
             crash/{crash_bones,crash_mesh,crash_ride,crash_space,crash_to_tp,ride_bones,tpcr_blob}.py \
             levels/{tp_customlevel,tp_crashlevel,tp_crashscene,tp_crashtex,tp_crashthings,tp_decimate,tp_package}.py \
             levels/{tp_lpf,tp_lpf_patch,tp_place,tp_points,tp_world}.py levels/cortex_power_1.toml; do
  EXTRA_PROJECT+=(--project-file "tools/${_tool}")
done
# Launcher box art (launcher_assets/img/boxart.tga, from libretro-thumbnails): the launcher's game card.
if [[ -d "${ROOT}/launcher_assets" ]]; then
  EXTRA_PROJECT+=(--project-dir launcher_assets)
fi
# The symbol headers tools/sync_symbols.py writes from symbols.toml.
for _sym in psx_symbols.h psx_symbols_overlays.h; do
  if [[ -f "${ROOT}/${_sym}" ]]; then
    EXTRA_PROJECT+=(--project-file "${_sym}")
  fi
done

cd "${ROOT}"
# Either disc may be a .chd. Its reader goes along with the emitters (stage_setup_sdk.sh), so it has to be there.
if [[ ! -f "${RECOMPILER_BUILD}/libchdr.dll" && ! -f "${RECOMPILER_BUILD}/libchdr.so" ]]; then
  echo "error: no libchdr in ${RECOMPILER_BUILD}: cmake --build ${RECOMPILER_BUILD} --target chdr" >&2
  exit 1
fi
exec bash "${PACKAGER}" \
  --root "${ROOT}" \
  --build-dir "${BUILD_DIR}" \
  --artifact "${ARTIFACT_TAG}" \
  --zip-prefix treasureplanet \
  --exe-name TreasurePlanet_Recompiled \
  --display-name "TreasurePlanet Recompiled" \
  --recompiler-build "${RECOMPILER_BUILD}" \
  --version-env RELEASE_VERSION \
  --disc-hint "your legally owned TreasurePlanet disc" \
  --project-file CMakeLists.txt \
  --project-file game.toml \
  --project-file VERSION \
  --project-file codegen_setup.c \
  --project-file codegen_setup.h \
  --project-file README.md \
  --project-dir seeds \
  --project-dir aot \
  "${EXTRA_PROJECT[@]}"
