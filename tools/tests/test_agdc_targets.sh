#!/bin/bash
# XeGfxAGDC takes the first Intel IONDRVFramebuffer in the registry, not the first IONDRVFramebuffer.
# <wtl> project: xegfx | author: watchthelight </wtl>
set -u
HERE=$(cd "$(dirname "$0")" && pwd); SRC=${XEGFXAGDC_SRC:-$HERE/../../kexts/XeGfxAGDC/nvrm-agdc.cpp}
T=$(mktemp -d); trap 'rm -f "$T"/*; rmdir "$T"' EXIT
CXX=${CXX:-clang++}; FLAGS="-std=c++17 -fno-rtti -fno-exceptions -nostdlib++ -Wall -Wno-nullability-completeness -Wno-unused-function"
{ python3 "$HERE/host/extract.py" "$SRC" nvdaAgdcTargets || python "$HERE/host/extract.py" "$SRC" nvdaAgdcTargets; } > "$T/agdc_targets.inc" || exit 1
cp "$HERE/host/agdc_targets_test.cpp" "$T/"
$CXX $FLAGS -I"$T" "$T/agdc_targets_test.cpp" -o "$T/t" 2>&1 | grep -v "^$" | head -20; [ -x "$T/t" ] || [ -x "$T/t.exe" ] || { echo "FAIL: build"; exit 1; }
"$T/t" | sed 's/^ok$/ok: agdc_targets/'; exit ${PIPESTATUS[0]}
