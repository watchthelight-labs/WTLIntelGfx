#!/bin/bash
# XeGfxAccel copies and samples the swap source with width, height and pitch read from the resource. The rows it
# touches have to lie inside the source allocation (vm->fBytes), as performTransaction already demands.
# <wtl> project: xegfx | author: watchthelight </wtl>
set -u
HERE=$(cd "$(dirname "$0")" && pwd); SRC=${XEGFXACCEL_SRC:-$HERE/../../kexts/XeGfxAccel/accel/nvrm-accel.cpp}
T=$(mktemp -d); trap 'rm -f "$T"/*; rmdir "$T"' EXIT
CXX=${CXX:-clang++}; FLAGS="-std=c++17 -fno-rtti -fno-exceptions -nostdlib++ -Wall -Wno-nullability-completeness"
fail=0
# both users of the source geometry must go through the helper
for f in nvAccelResHasContent nvAccelCopyToScanout; do
  { python3 "$HERE/host/extract.py" "$SRC" $f || python "$HERE/host/extract.py" "$SRC" $f; } 2>/dev/null | grep -q 'nvSrcRows(' \
    || { echo "FAIL: $f does not check the source rows against the allocation (nvSrcRows)"; fail=1; }
done
{ python3 "$HERE/host/extract.py" "$SRC" nvSrcRows || python "$HERE/host/extract.py" "$SRC" nvSrcRows; } > "$T/srcrows.inc" 2>/dev/null \
  || { echo "FAIL: nvSrcRows not found"; exit 1; }
cp "$HERE/host/srcrows_test.cpp" "$T/"
$CXX $FLAGS -I"$T" "$T/srcrows_test.cpp" -o "$T/t" || { echo "FAIL: build"; exit 1; }
"$T/t" | sed 's/^ok$/ok: src_rows/'; [ "${PIPESTATUS[0]}" = 0 ] || fail=1
exit $fail
