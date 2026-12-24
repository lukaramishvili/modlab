#!/bin/sh
# modlab-cheatsheet.html -> modlab-cheatsheet.pdf (A4 landscape, 2 pages) and
# the preview images page-1.png, page-2.png, with headless Chrome. Fails if
# anything runs over a page's margins or the PDF isn't exactly two A4 pages.
# CHROME=<path> if it isn't in the usual macOS place.
set -e
cd "$(dirname "$0")"
chrome=${CHROME:-/Applications/Google Chrome.app/Contents/MacOS/Google Chrome}
profile=$(mktemp -d)
trap 'rm -rf "$profile"' EXIT
url="file://$PWD/modlab-cheatsheet.html"
run() { "$chrome" --headless=new --disable-gpu --hide-scrollbars --allow-file-access-from-files --user-data-dir="$profile" "$@" "$url" 2>/dev/null; }

fit=$(run --virtual-time-budget=5000 --dump-dom | sed -n 's/.*data-fit="\([^"]*\)".*/\1/p' | head -1)
[ "$fit" = ok ] || { echo "cheatsheet doesn't fit its page: ${fit:-no answer from Chrome}" >&2; exit 1; }

for n in 1 2; do
    "$chrome" --headless=new --disable-gpu --hide-scrollbars --allow-file-access-from-files --user-data-dir="$profile" \
        --virtual-time-budget=5000 --window-size=1122,792 --force-device-scale-factor=1.5 \
        --screenshot="$PWD/page-$n.png" "$url#preview-$n" 2>/dev/null
done
run --no-pdf-header-footer --virtual-time-budget=5000 --print-to-pdf="$PWD/modlab-cheatsheet.pdf"
python3 - <<'PY'
import re
pdf = open('modlab-cheatsheet.pdf', 'rb').read()
boxes = [[float(v) for v in m.split()] for m in re.findall(rb'/MediaBox\s*\[([^\]]*)\]', pdf)]
ok = len(boxes) == 2 and all(abs(b[2] - 841.9) < 1.5 and abs(b[3] - 595.3) < 1.5 for b in boxes)
print('PDF pages:', boxes)
raise SystemExit(0 if ok else 'the PDF is not two A4 landscape pages')
PY
