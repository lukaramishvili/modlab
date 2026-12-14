#!/bin/sh
# Doc screenshots: renders each doc/modlab/screens/<name>.json to <name>.png
# (the whole module) and <name>-screen.png (the screen alone), with the
# module's own drawing code. Commit the PNGs with the change that
# altered them. CI runs `./doc-screens.sh --check` and fails on stale images.
#
#   ./doc-screens.sh            write the PNGs that changed, delete orphans
#   ./doc-screens.sh --check    write nothing; fail if any PNG is out of date
#
# Needs a host C++17 compiler and the nanovg submodule (for stb_image); no
# SDL. See doc/modlab/screens/README.md.
set -e
cd "$(dirname "$0")"
if [ ! -f src/platform/sim/libs/nanovg/src/stb_image.h ]; then
    echo "doc-screens: run: git submodule update --init src/platform/sim/libs/nanovg" >&2
    exit 2
fi
out=build/doc-screens
mkdir -p "$out"
${CXX:-c++} -std=c++17 -O2 -ffp-contract=off -w \
    -Isrc -Isrc/apps/modlab -Isrc/platform/sim -Isrc/platform/sim/libs/nanovg/src \
    src/apps/modlab/doc_screens.cpp \
    src/core/gfx/Canvas.cpp \
    src/platform/sim/libs/stb/stb_image_write.cpp \
    -x c++ src/libs/stb/stb_sprintf.c -x none \
    -o "$out/doc_screens"
"$out/doc_screens" --panel src/platform/sim/assets/frontpanel.png "$@" doc/modlab/screens
