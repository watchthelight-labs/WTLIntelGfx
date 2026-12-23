#!/bin/bash
# Host tests for the kexts, tools and build scripts. They need no Mac: static checks, shell tests with stub
# commands, and C++ tests that compile the real function bodies out of the kext sources against small stubs.
# Usage: tools/tests/run.sh [name ...]   (a name is a test file without its extension; none runs all)
# <wtl> project: xegfx | author: watchthelight </wtl>
cd "$(dirname "$0")" || exit 1
fail=0; ran=0
# A CR at the end of a line breaks a shell test under bash on Linux and macOS.
if grep -lI "$(printf '\r')" ./*.py ./*.sh ./host/* 2>/dev/null; then echo "CR line endings in the files above"; exit 1; fi
for t in test_*.py test_*.sh; do
  [ -e "$t" ] || continue
  n=${t%.*}
  if [ $# -gt 0 ]; then case " $* " in *" $n "*) ;; *) continue;; esac; fi
  ran=$((ran+1)); echo "== $n"
  case "$t" in *.py) python3 "$t" || python "$t" ;; *) bash "$t" ;; esac || fail=1
done
[ "$ran" -gt 0 ] || { echo "no tests ran"; exit 1; }
[ "$fail" = 0 ] && echo "all tests passed" || { echo "TESTS FAILED"; exit 1; }
