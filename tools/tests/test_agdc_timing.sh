#!/bin/bash
# XeGfxAGDC must not answer K5 link and plane-scaler queries with the Legion panel's 2560x1600 timing on a machine
# that is not that laptop: the Legion keeps its record, every other machine gets no record and the query is declined.
# <wtl> project: xegfx | author: watchthelight </wtl>
set -u
HERE=$(cd "$(dirname "$0")" && pwd); D=$HERE/../../kexts/XeGfxAGDC; SRC=${XEGFXAGDC_SRC:-$D/nvrm-agdc.cpp}
T=$(mktemp -d); trap 'rm -f "$T"/*; rmdir "$T"' EXIT
CXX=${CXX:-clang++}; FLAGS="-std=c++17 -fno-rtti -fno-exceptions -nostdlib++ -Wall -Wno-nullability-completeness -Wno-unused-function"
fail=0
{ python3 "$HERE/host/extract.py" "$SRC" agdcIsLegion agdcFallbackTiming || python "$HERE/host/extract.py" "$SRC" agdcIsLegion agdcFallbackTiming; } > "$T/agdc_timing.inc" 2>/dev/null \
  || { echo "FAIL: the fallback timing functions are missing (the record is used on every machine)"; exit 1; }
cp "$HERE/host/agdc_timing_test.cpp" "$T/"; cp "$D/nvrm-agdc-k5.h" "$T/"
$CXX $FLAGS -I"$T" "$T/agdc_timing_test.cpp" -o "$T/t" || { echo "FAIL: build"; exit 1; }
"$T/t" | sed 's/^ok$/ok: agdc_timing/'; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
# and the answer code has to ask for the record through them
grep -q 'agdcFallbackTiming(agdcHostIsLegion(' "$SRC" || { echo "FAIL: nvdaK5Answer does not gate the record on the machine"; fail=1; }
exit $fail
