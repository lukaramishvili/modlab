#!/bin/sh
# modlab-cheatsheet.html -> modlab-cheatsheet.pdf (A4 landscape, 2 pages), with
# headless Chrome. CHROME=<path> if it isn't in the usual macOS place.
set -e
cd "$(dirname "$0")"
chrome=${CHROME:-/Applications/Google Chrome.app/Contents/MacOS/Google Chrome}
profile=$(mktemp -d)
"$chrome" --headless=new --disable-gpu --user-data-dir="$profile" --no-pdf-header-footer \
    --print-to-pdf="$PWD/modlab-cheatsheet.pdf" "file://$PWD/modlab-cheatsheet.html"
rm -rf "$profile"
