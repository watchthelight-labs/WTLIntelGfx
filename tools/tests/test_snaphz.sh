#!/bin/bash
# XeGfxIntelFB reports the panel's refresh from the EDID, snapped to the measured rate. Without a measurement
# (the frame counter did not move) it has to report the preferred timing, not the slowest one.
# <wtl> project: xegfx | author: watchthelight </wtl>
set -u
HERE=$(cd "$(dirname "$0")" && pwd); SRC=$HERE/../../kexts/XeGfxIntelFB/intelfb.cpp
T=$(mktemp -d); trap 'rm -f "$T"/*; rmdir "$T"' EXIT
CXX=${CXX:-clang++}; FLAGS="-std=c++17 -fno-rtti -fno-exceptions -nostdlib++ -Wall -Wno-nullability-completeness"
{ python3 "$HERE/host/extract.py" "$SRC" xifbSnapHz || python "$HERE/host/extract.py" "$SRC" xifbSnapHz; } > "$T/snaphz.inc" || exit 1
cp "$HERE/host/snaphz_test.cpp" "$T/"
$CXX $FLAGS -I"$T" "$T/snaphz_test.cpp" -o "$T/t" || { echo "FAIL: build"; exit 1; }
"$T/t" | sed 's/^ok$/ok: snaphz/'; exit ${PIPESTATUS[0]}
