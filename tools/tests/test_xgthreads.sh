#!/bin/bash
# xgthreads said "ok" on a Mac that gave it too few threads to show anything. The tool runs here with smaller numbers and
# real threads, against a stub of the driver.
# <wtl> project: xegfx | author: watchthelight </wtl>
set -u
HERE=$(cd "$(dirname "$0")" && pwd); SRC=${XGTHREADS_SRC:-$HERE/../xgthreads.c}
T=$(mktemp -d); trap 'rm -f "$T"/*; rmdir "$T"' EXIT; bad=0
CC=${XGTHREADS_CC:-clang}
sed -E -e 's/^(#define CALLERS).*/\1 80/' -e 's/^(#define TABLE).*/\1 64/' -e 's/^(#define OPENERS).*/\1 5/' \
  -e 's/^(#define WAITERS).*/\1 30/' "$SRC" > "$T/xgthreads.c"
: > "$T/drm.h"; cp "$HERE/host/xgthreads_test.c" "$T/"
$CC -Wall -Wno-unused-function -I"$T" "$T/xgthreads_test.c" -lpthread -o "$T/t" 2>&1 < /dev/null | head -8
[ -x "$T/t" ] || { echo "FAIL: build"; exit 1; }
try() {      # <what> <exit status> <a line of the output>, with the stub's numbers in the environment
  local out e; out=$(timeout 30 "$T/t" 2>&1); e=$?
  if [ $e = "$2" ] && printf '%s\n' "$out" | grep -q -- "$3"; then echo "ok: $1"; return; fi
  echo "FAIL: $1: exit status $e"; printf '%s\n' "$out" | sed 's/^/      /'; bad=1
}
few='not tested: the driver has an entry for each'; none='not tested: none was refused'
LETIN=16 try "enough threads, and the driver refuses some of the waiting ones" 0 '^xgthreads: ok$'
LETIN=16 THREADS=64 try "no more threads than the driver has entries" 3 "$few"
LETIN=16 THREADS=65 try "one thread more" 0 '^xgthreads: ok$'
try "a driver that lets all of them wait" 3 "$none"
LETIN=16 THREADS=10 try "too few threads for the limit of one process" 3 "$none"
LETIN=16 FULL=30 try "a driver that is full for a moment" 0 '^xgthreads: ok$'
LETIN=16 FAIL=5 try "a call that fails" 1 '^xgthreads: FAILED$'
LETIN=16 FAIL=5 THREADS=10 try "a call that fails, and too few threads" 1 '^xgthreads: FAILED$'
exit $bad
