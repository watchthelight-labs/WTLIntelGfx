#!/bin/bash
# Two threads in XeGfxAGDC at once: requests, a framebuffer that goes away, the start switch, an unload under a running
# call. The whole nvrm-agdc.cpp is compiled with a hook in front of every load and store, against a model of the kernel
# (host/agdc_model.*). The model runs the threads of a case one at a time and tries the ways they can interleave one by
# one, so a race shows every time. Each fix is also undone once, and its case has to fail then.
# <wtl> project: xegfx | author: watchthelight </wtl>
set -u
HERE=$(cd "$(dirname "$0")" && pwd); SRC=${XEGFXAGDC_SRC:-$HERE/../../kexts/XeGfxAGDC/nvrm-agdc.cpp}; CASES=$HERE/host/agdc_lock_test.cpp
T=$(mktemp -d); trap 'rm -f "$T"/*; rmdir "$T"' EXIT
CXX=${CXX:-clang++}; bad=0
# no C++ library, and no UBSan where a compiler brings it along by itself
FLAGS="-std=c++17 -fno-rtti -fno-exceptions -fno-threadsafe-statics -fno-sanitize=undefined -fno-delete-null-pointer-checks -Wall -Wno-unused-function -Wno-undefined-bool-conversion -Wno-tautological-undefined-compare"
HOOKS="-Xclang -fsanitize-coverage-type=1 -Xclang -fsanitize-coverage-trace-loads -Xclang -fsanitize-coverage-trace-stores"
compile() { $CXX $FLAGS -I"$T" "$@" 2>&1 < /dev/null | grep -v "^$" | head -20; [ "${PIPESTATUS[0]}" = 0 ] || { echo "FAIL: build"; exit 1; }; }
build() {      # build <name> <sed expression>: the kext with that change, without the kernel's headers
  sed -E -e '/^#include </s/.*//' -e "$2" "$SRC" > "$T/kext.cpp"
  compile -O0 $HOOKS -DNMX_XEGFX -include "$T/agdc_model.h" -c "$T/kext.cpp" -o "$T/kext.o"
  compile -nostdlib++ "$T/kext.o" "$T/model.o" "$T/cases.o" -lpthread -o "$T/$1"
}
for h in "$(dirname "$SRC")"/*.h; do sed '/^#include </s/.*//' "$h" > "$T/$(basename "$h")"; done; cp "$HERE/host/agdc_model.h" "$T/"
compile -O1 -c "$HERE/host/agdc_model.cpp" -o "$T/model.o"; compile -O1 -c "$CASES" -o "$T/cases.o"
build kext ''; "$T/kext" || bad=1
awk '/^\/\/ undo: /{ u = substr($0, 10); next } u != "" && /^CASE\(/{ split($0, a, /[(,]/); print a[2] "\t" u; u = "" }' "$CASES" > "$T/undo"
ran=0
while IFS=$'\t' read -r name undo; do
  ran=$((ran+1)); from=${undo%% => *}; to=${undo#* => }
  grep -qE -- "$from" "$SRC" || { echo "FAIL: control: $name: nothing in the kext to undo"; bad=1; continue; }
  build "$name" "s~$from~$to~g"; r=$("$T/$name" "$name"); e=$?
  if [ $e = 1 ] && [ "${r#FAIL: }" != "$r" ]; then echo "ok: control: $name fails without its fix"; else echo "FAIL: control: $name passes without its fix"; bad=1; fi
done < "$T/undo"
[ $ran = "$(grep -c '^// undo: ' "$CASES")" ] && [ $ran -gt 0 ] || { echo "FAIL: only $ran of the controls ran"; bad=1; }
exit $bad
