#!/bin/sh
# <wtl> project: xegfx | author: watchthelight </wtl>
# Host tests for userland/: patch line endings, and the stand-in descriptor table of libdrm-xegfx.patch.
#   sh userland/tests/run.sh       (CC defaults to cc; Linux or macOS)
here=$(cd "$(dirname "$0")" && pwd)
out=${OUT:-${TMPDIR:-/tmp}/xe-userland-test.$$}
mkdir -p "$out" || exit 2
rc=0
sh "$here/check_patches.sh" || rc=1
bash "$here/check_build_scripts.sh" || rc=1
OUT=$out bash "$here/check_vk_tools.sh" || rc=1
# xf86drm_xegfx.c is the second file of libdrm-xegfx.patch: cut it out, without the file header lines
sed -n '/^+++ b\/xf86drm_xegfx.c$/,/^--- a\/xf86drm_xegfx.h$/p' "$here/../patches/libdrm-xegfx.patch" |
    sed '1,2d;$d' | sed 's/^+//' > "$out/xegfx_src.c"
${CC:-cc} -g -O0 -Wall -fno-sanitize=undefined -I"$out" -I"$here/stubs" -o "$out/xegfx_efd_test" "$here/xegfx_efd_test.c" -lpthread || exit 2
"$out/xegfx_efd_test" || rc=1
exit $rc
