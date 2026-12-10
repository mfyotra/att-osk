#!/usr/bin/env bash
# Independent proof that the keyboard actually moves on screen: captures the desktop with
# spectacle while the user drags, then compares frames. No att-osk logs are involved.
#
#   ./tools/drag-capture.sh 6     # then drag the keyboard for six seconds
set -euo pipefail

duration=${1:-6}
tmp_base=${TMPDIR:-/tmp/opencode}
[ -d "$tmp_base" ] || tmp_base=/tmp
out=$(mktemp -d "$tmp_base/att-osk-drag.XXXXXX")

for tool in spectacle compare identify; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "drag-capture: missing '$tool'" >&2
        exit 1
    fi
done

echo "drag-capture: capturing for ${duration}s; drag the keyboard now"
end=$((SECONDS + duration))
i=0
while [ "$SECONDS" -lt "$end" ]; do
    i=$((i + 1))
    spectacle -b -n -f -o "$out/frame_$(printf '%03d' "$i").png" >/dev/null 2>&1 || true
    sleep 0.15
done

first=$(find "$out" -name 'frame_*.png' | sort | head -1)
last=$(find "$out" -name 'frame_*.png' | sort | tail -1)
if [ -z "$first" ] || [ -z "$last" ]; then
    echo "drag-capture: no frames captured (is spectacle working?)" >&2
    exit 1
fi

# -metric AE counts differing pixels; compare exits non-zero when images differ.
changed=$(compare -metric AE "$first" "$last" null: 2>&1 || true)
changed=${changed%%.*}
changed=${changed:-0}

echo "frames: $i"
echo "saved: $out"
echo "changed pixels first->last: $changed"

if [ "$changed" -lt 1000 ]; then
    echo "RESULT: screen did not change - the keyboard did not move"
    exit 1
fi
echo "RESULT: screen changed - inspect $first vs $last"
