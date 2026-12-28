#!/bin/sh
# Makes Crash Bandicoot and his level Cortex Power for the game, from your own discs (tools/crash/make_crash.py).
# In a terminal:  ./Add-Crash-Bandicoot.sh "Crash Bandicoot (USA).cue"
here=$(dirname "$(readlink -f "$0")")
# The small Python that every built game has in its folder: nothing to install.
py=$here/build-release/overlay_toolchain/python/bin/python3
if [ ! -x "$py" ]; then
    echo "The game is not set up in this folder yet. Start it once and let it build, then run this again." >&2
    exit 1
fi
exec "$py" -E -s -B -X utf8 "$here/tools/crash/make_crash.py" "$@"
