#!/bin/bash
# xgprobe retried EAGAIN for ever and trusted num_engines without looking at the length the kernel returned.
# <wtl> project: xegfx | author: watchthelight </wtl>
set -u
HERE=$(cd "$(dirname "$0")" && pwd); SRC=${XGPROBE_SRC:-$HERE/../xgprobe.c}
T=$(mktemp -d); trap 'rm -f "$T"/*; rmdir "$T"' EXIT
CXX=${XGPROBE_CC:-clang}
{ python3 "$HERE/host/extract.py" "$SRC" io engines_fit || python "$HERE/host/extract.py" "$SRC" io engines_fit; } 2>"$T/err" | sed 's/^io(/static int io(/; s/^engines_fit(/static int engines_fit(/' > "$T/xgprobe_io.inc"
grep -q 'engines_fit' "$T/xgprobe_io.inc" || { echo "FAIL: engines_fit is missing from xgprobe.c"; fail=1; }
cp "$HERE/host/xgprobe_io_test.c" "$T/"
$CXX -Wall -Wno-unused-function -I"$T" "$T/xgprobe_io_test.c" -o "$T/t" 2>&1 | head -8
[ -x "$T/t" ] || [ -x "$T/t.exe" ] || { echo "FAIL: build"; exit 1; }
timeout 10 "$T/t" | sed 's/^ok$/ok: xgprobe/'; exit ${PIPESTATUS[0]}
