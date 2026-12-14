#!/bin/sh
# Doc screenshots: renders doc/modlab/screens/*.json to the PNGs next to them,
# with the module's own drawing code. Commit the PNGs with the change that
# altered them. CI runs `./doc-screens.sh --check` and fails on stale images.
#
#   ./doc-screens.sh            write the PNGs that changed, delete orphans
#   ./doc-screens.sh --check    write nothing; fail if any PNG is out of date
#
# Needs only a host C++17 compiler (no SDL, no submodules). See
# doc/modlab/features/state-snapshot.md.
set -e
cd "$(dirname "$0")"
out=build/doc-screens
mkdir -p "$out"
${CXX:-c++} -std=c++17 -O2 -ffp-contract=off -w \
    -Isrc -Isrc/apps/modlab -Isrc/platform/sim \
    src/apps/modlab/doc_screens.cpp \
    src/core/gfx/Canvas.cpp \
    src/platform/sim/libs/stb/stb_image_write.cpp \
    -x c++ src/libs/stb/stb_sprintf.c -x none \
    -o "$out/doc_screens"
"$out/doc_screens" "$@" doc/modlab/screens
