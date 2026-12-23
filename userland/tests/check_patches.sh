#!/bin/sh
# <wtl> project: xegfx | author: watchthelight </wtl>
# Static check of userland/patches: every patch must be LF only (a CR on each line breaks git apply on an LF tree
# and puts CRLF into the files a patch creates). With LIBDRM_SRC and MESA_SRC set to clean trees at the commits
# named in userland/BUILD.md, it also applies the patches in the documented order to copies of those trees.
#   sh userland/tests/check_patches.sh [patch dir]
D=${1:-$(dirname "$0")/../patches}

bad=0
# a checkout with core.autocrlf=true must not turn the patches into CRLF files: .gitattributes has to unset text
here=$(cd "$(dirname "$0")" && pwd)
for f in "$here"/../patches/*.patch; do
    if a=$(git check-attr text -- "$f" 2>/dev/null) && [ -n "$a" ]; then
        case "$a" in
        *": unset") ;;
        *) echo "FAIL $f: text attribute is not unset ($a)"; bad=1 ;;
        esac
    else
        echo "SKIP $f: git cannot read the attributes here (no repository)"
    fi
done
for f in "$D"/*.patch; do
    n=$(tr -cd '\r' < "$f" | wc -c | tr -d ' ')
    if [ "$n" != 0 ]; then echo "FAIL $f: $n lines with CR"; bad=1; else echo "ok   $f: LF"; fi
    if grep -q '^Binary files' "$f"; then echo "FAIL $f: binary file lines"; bad=1; fi
done
if [ -n "$LIBDRM_SRC" ] && [ -n "$MESA_SRC" ]; then
    T=${TMPDIR:-/tmp}/xe-patch-check.$$
    mkdir -p "$T" && cp -R "$LIBDRM_SRC" "$T/drm" && cp -R "$MESA_SRC" "$T/mesa" || exit 2
    D=$(cd "$D" && pwd)
    for p in libdrm-macos libdrm-xegfx; do
        (cd "$T/drm" && git -c core.autocrlf=false apply "$D/$p.patch") || { echo "FAIL apply $p"; bad=1; }
    done
    for p in mesa-macos mesa-xegfx; do
        (cd "$T/mesa" && git -c core.autocrlf=false apply "$D/$p.patch") || { echo "FAIL apply $p"; bad=1; }
    done
    if [ "$(cat "$T/drm/xf86drm_xegfx.c" "$T/mesa/src/drm-shim/drm_shim_darwin.c" | tr -cd '\r' | wc -c)" != 0 ]; then
        echo "FAIL: created files carry CR"; bad=1
    fi
    echo "applied copies left in $T"
fi
exit $bad
