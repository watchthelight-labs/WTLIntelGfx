#!/bin/bash
# <wtl> project: xegfx | author: watchthelight </wtl>
# Host tests for the shim. The shim needs the FreeBSD and Linux trees to build, so each test takes the real function
# out of the shim source (a line "// extract: FILE NAME..." in the test), compiles it against small stubs, and runs it.
# Usage: bash shim/tests/run.sh [test name...]    XG_TEST_CC, XG_TEST_CXX, PYTHON and XG_XNU_REF (an XNU source tree) and
# XG_PCIIDS (the folder with i915's pciids.h) can be set; tests that need one skip without it.
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
CC=${XG_TEST_CC:-clang}
CXX=${XG_TEST_CXX:-clang++}
PYTHON=${PYTHON:-$(python3 -c 1 >/dev/null 2>&1 && echo python3 || echo python)}
out=${XG_TEST_OUT:-$root/out/shim-tests}
mkdir -p "$out"
fail=0
tests=("$@")
[ ${#tests[@]} -eq 0 ] && tests=($(cd "$here" && ls t_*.c t_*.cpp 2>/dev/null | sed 's/\.c$//; s/\.cpp$//'))
for t in "${tests[@]}"; do
	src="$here/$t.c"; cc="$CC -std=gnu11"
	[ -f "$here/$t.cpp" ] && { src="$here/$t.cpp"; cc="$CXX -std=gnu++17"; }
	while read -r _ _ var; do
		var=${var%$'\r'}
		[ -n "${!var:-}" ] || { echo "skip $t ($var is not set)"; continue 2; }
	done < <(grep '^// needs: ' "$src")
	: > "$out/$t.inc"
	while read -r _ _ file names; do
		names=${names%$'\r'}
		(cd "$root" && $PYTHON shim/tests/extract.py "$file" $names) >> "$out/$t.inc" || { echo "FAIL $t (extract)"; fail=1; continue 2; }
	done < <(grep '^// extract: ' "$src")
	# "// consts: PATH NAME..." copies #define lines of an XNU header (PATH under $XG_XNU_REF) next to the test
	: > "$out/$t.consts.inc"
	while read -r _ _ file names; do
		names=${names%$'\r'}
		f="${XG_XNU_REF:-/nonexistent}/$file"
		if [ ! -f "$f" ]; then echo "skip $t (set XG_XNU_REF to an XNU source tree)"; continue 2; fi
		for n in $names; do grep -E "^#define[[:space:]]+$n[[:space:]]" "$f" >> "$out/$t.consts.inc"; done
	done < <(grep '^// consts: ' "$src")
	if ! $cc -Wall -Wno-unused-function -fsanitize=undefined -fno-sanitize-recover=undefined \
	    -I"$out" -I"$here" -I"$root/shim/include" ${XG_PCIIDS:+-I"$XG_PCIIDS"} -o "$out/$t${EXE:-}" "$src"; then
		echo "FAIL $t (compile)"; fail=1; continue
	fi
	if XG_ROOT="$root" "$out/$t${EXE:-}"; then echo "ok   $t"; else echo "FAIL $t"; fail=1; fi
done
exit $fail
