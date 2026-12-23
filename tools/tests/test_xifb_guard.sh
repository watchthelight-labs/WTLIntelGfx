#!/bin/bash
# XeGfxIntelFB boot guard: a start that counted and then returned false has not hung, so it takes its count back. Two
# boots that hang still switch the driver off, and a boot that stays up clears the count.
# <wtl> project: xegfx | author: watchthelight </wtl>
set -u
HERE=$(cd "$(dirname "$0")" && pwd); SRC=$HERE/../../kexts/XeGfxIntelFB/intelfb.cpp
T=$(mktemp -d); trap 'rm -f "$T"/*; rmdir "$T"' EXIT
CXX=${CXX:-clang++}; FLAGS="-std=c++17 -fno-rtti -fno-exceptions -nostdlib++ -Wall -Wno-unused-function -Wno-nullability-completeness"
{ grep -m1 '^#define XIFB_GUARD_VAR' "$SRC"
  python3 "$HERE/host/extract.py" "$SRC" xifbGuardStarts xifbGuardTripped xifbGuardCount xifbGuardUndo xifbGuardClear; } > "$T/xifb_guard.inc" \
  || python "$HERE/host/extract.py" "$SRC" xifbGuardStarts xifbGuardTripped xifbGuardCount xifbGuardUndo xifbGuardClear > "$T/xifb_guard.inc" \
  || { echo "FAIL: extract"; exit 1; }
cp "$HERE"/host/*.h "$HERE"/host/xifb_guard_test.cpp "$T/"
$CXX $FLAGS -I"$T" "$T/xifb_guard_test.cpp" -o "$T/t" || { echo "FAIL: build"; exit 1; }
fail=0
run() { "$T/t" "$T/state" "$1" | tr '\n' ' '; }
# three starts that counted and then returned false: never a strike
rm -f "$T/state"
for n in 1 2 3; do
  out=$(run decline)
  case "$out" in *tripped=0*stored=0*) ;; *) echo "FAIL: declined start $n left a strike ($out)"; fail=1;; esac
done
# a declined start does not erase the strike of an earlier boot that hung
rm -f "$T/state"; run noclear >/dev/null; out=$(run decline)
case "$out" in *tripped=0*stored=1*) ;; *) echo "FAIL: a declined start changed the count of a hung boot ($out)"; fail=1;; esac
# the guard still works: two starts that neither clear nor decline switch the driver off on the third boot
rm -f "$T/state"
out=$(run noclear); case "$out" in *tripped=0*stored=1*) ;; *) echo "FAIL: first bad boot ($out)"; fail=1;; esac
out=$(run noclear); case "$out" in *tripped=0*stored=2*) ;; *) echo "FAIL: second bad boot ($out)"; fail=1;; esac
out=$(run noclear); case "$out" in *tripped=1*) ;; *) echo "FAIL: third boot did not trip ($out)"; fail=1;; esac
# good boots: the count is cleared every time
rm -f "$T/state"
for n in 1 2 3; do
  out=$(run clear)
  case "$out" in *tripped=0*stored=0*) ;; *) echo "FAIL: good boot $n ($out)"; fail=1;; esac
done
[ "$fail" = 0 ] && echo "ok: xifb_guard"; exit $fail
