#!/bin/sh
# modlab-cheatsheet.html -> modlab-cheatsheet.pdf (A4 landscape, a page for the
# module and one per mode) and a preview image of each page, <page id>.png, with
# headless Chrome. Fails if anything runs over a page's margins or the PDF isn't
# exactly one A4 page per section. CHROME=<path> if it isn't in the usual macOS place.
set -e
cd "$(dirname "$0")"
chrome=${CHROME:-/Applications/Google Chrome.app/Contents/MacOS/Google Chrome}
profile=$(mktemp -d)
trap 'rm -rf "$profile"' EXIT
url="file://$PWD/modlab-cheatsheet.html"
pages=$(sed -n 's/.*<section class="page[a-z ]*" id="\([a-z]*\)".*/\1/p' modlab-cheatsheet.html)
# run <profile name> <url> <options>: each Chrome needs a profile of its own
run() { p=$1; u=$2; shift 2; "$chrome" --headless=new --disable-gpu --hide-scrollbars --allow-file-access-from-files --user-data-dir="$profile/$p" --virtual-time-budget=5000 "$@" "$u" 2>/dev/null; }

fit=$(run main "$url" --dump-dom | sed -n 's/.*data-fit="\([^"]*\)".*/\1/p' | head -1)
[ "$fit" = ok ] || { echo "cheatsheet doesn't fit its page: ${fit:-no answer from Chrome}" >&2; exit 1; }

run main "$url" --no-pdf-header-footer --print-to-pdf="$PWD/modlab-cheatsheet.pdf"
# the images, three at a time
n=0
for id in $pages; do
    rm -f "$id.png"
    run "$id" "$url?page=$id#preview" --window-size=1122,792 --force-device-scale-factor=1.5 --screenshot="$PWD/$id.png" &
    n=$((n + 1)); [ $((n % 3)) -ne 0 ] || wait
done
wait
for id in $pages; do [ -s "$id.png" ] || { echo "no image of page $id" >&2; exit 1; }; done
python3 - $pages <<'PY'
import re, sys
pdf = open('modlab-cheatsheet.pdf', 'rb').read()
boxes = [[float(v) for v in m.split()] for m in re.findall(rb'/MediaBox\s*\[([^\]]*)\]', pdf)]
want = len(sys.argv) - 1
ok = len(boxes) == want and all(abs(b[2] - 841.9) < 1.5 and abs(b[3] - 595.3) < 1.5 for b in boxes)
print(f'PDF: {len(boxes)} pages, {want} expected')
raise SystemExit(0 if ok else 'the PDF is not one A4 landscape page per section')
PY
