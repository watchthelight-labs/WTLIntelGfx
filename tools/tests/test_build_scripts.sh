#!/bin/bash
# build_xegfx.sh writes out/score.log before anything creates out/, and link.sh builds a kext without its GuC firmware
# without a word. Runs both in a temp tree with stub python3, xcrun, stat and codesign.
# <wtl> project: xegfx | author: watchthelight </wtl>
set -u
HERE=$(cd "$(dirname "$0")" && pwd); REPO=$(cd "$HERE/../.." && pwd)
W=$(cd "${BUILD_TEST_DIR:-$(mktemp -d)}" && pwd); fail=0
bad() { echo "FAIL: $*"; fail=1; }
S=$W/stubs; mkdir -p "$S"
printf '#!/bin/sh\nfor a in "$@"; do case "$a" in --obj) echo "total   3/ 3"; esac; done\nexit 0\n' > "$S/python3"
printf '#!/bin/sh\nwhile [ $# -gt 0 ]; do [ "$1" = -o ] && : > "$2"; shift; done\nexit 0\n' > "$S/xcrun"
printf '#!/bin/sh\necho 1\n' > "$S/stat"; printf '#!/bin/sh\nexit 0\n' > "$S/codesign"; chmod +x "$S"/*

# 1. a fresh checkout has no out/
T=$W/b1; mkdir -p "$T/build" "$T/tools" "$T/harness"; cp "$REPO/build/build_xegfx.sh" "$T/build/"
printf '#!/bin/sh\necho linked > "$(dirname "$0")/../linked"\n' > "$T/tools/link.sh"
RC=0; env PATH="$S:$PATH" bash "$T/build/build_xegfx.sh" > "$T/log.txt" 2>&1 || RC=$?
[ $RC = 0 ] || bad "build_xegfx.sh fails in a tree without out/ ($(tail -n1 "$T/log.txt"))"
[ -f "$T/linked" ] || bad "build_xegfx.sh never got to the link"

# 2. link.sh without firmware stops; with XEGFX_NO_FW=1 it goes on; with the blob it goes on and copies it
mk() { T=$W/$1; mkdir -p "$T/tools" "$T/kext" "$T/out/obj" "$T/fw"; cp "$REPO/tools/link.sh" "$T/tools/"; echo '<plist/>' > "$T/kext/Info.plist"; }
link() { RC=0; env PATH="$S:$PATH" HOME="$T/home" XEGFX_FW="$T/fw" NO_LINKCHECK=1 "$@" bash "$T/tools/link.sh" > "$T/out.txt" 2>&1 || RC=$?; }
mk l1; link; [ $RC != 0 ] || bad "link.sh builds without the GuC firmware"; grep -q 'mtl_guc_70.bin' "$T/out.txt" || bad "link.sh does not name the missing firmware"
mk l2; link XEGFX_NO_FW=1; [ $RC = 0 ] || bad "XEGFX_NO_FW=1 does not let link.sh go on ($(tail -n1 "$T/out.txt"))"
mk l3; echo fw > "$T/fw/mtl_guc_70.bin"; echo lic > "$T/fw/LICENSE.i915"; link
[ $RC = 0 ] || bad "link.sh with the firmware fails ($(tail -n1 "$T/out.txt"))"
[ -f "$T/out/XeGfx.kext/Contents/Resources/mtl_guc_70.bin" ] || bad "the firmware is not copied into the kext"
[ $fail = 0 ] && echo "ok: build_scripts"
exit $fail
