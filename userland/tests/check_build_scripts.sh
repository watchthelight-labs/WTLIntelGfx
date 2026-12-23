#!/bin/bash
# <wtl> project: xegfx | author: watchthelight </wtl>
# Runs scripts/build_mesa.sh and scripts/build_libdrm.sh with meson and ninja replaced by recorders, in a fake HOME and
# with no MACOSX_DEPLOYMENT_TARGET set, and checks the macOS version they build for: Mesa 14.4 (futex.c needs
# os_sync_wait_on_address), libdrm 11.0 (BUILD.md). Also checks that the libdrm patches use no API newer than that.
#   bash userland/tests/check_build_scripts.sh
here=$(cd "$(dirname "$0")" && pwd)
home=${OUT:-${TMPDIR:-/tmp}/xe-userland-test}/home
bad=0
mkdir -p "$home/.venvs/mesa/bin" "$home/src/xe-userland/mesa" "$home/src/xe-userland/drm"
for t in meson ninja; do
    printf '#!/bin/sh\necho "%s $*" >> "$HOME/calls.log"\n' $t > "$home/.venvs/mesa/bin/$t"
    chmod +x "$home/.venvs/mesa/bin/$t"
done
check() {   # script, wanted version, setup argument of meson to look at
    : > "$home/calls.log"
    env -u MACOSX_DEPLOYMENT_TARGET HOME="$home" bash "$here/../scripts/$1" > /dev/null 2>&1 ||
        { echo "FAIL $1: did not run"; bad=1; return; }
    local v
    v=$(grep '^meson setup' "$home/calls.log" | grep -o 'mmacosx-version-min=[0-9.]*' | sort -u | tr '\n' ' ')
    if [ "$v" = "mmacosx-version-min=$2 " ]; then echo "ok   $1: minimum $2"; else echo "FAIL $1: minimum '$v', want $2"; bad=1; fi
}
check build_mesa.sh 14.4
check build_libdrm.sh 11.0
# macOS 12 added kIOMainPortDefault; on 11 it would be a NULL weak symbol. MACH_PORT_NULL means the same.
if grep -q '^+.*kIOMainPortDefault' "$here/../patches/libdrm-xegfx.patch"; then
    echo "FAIL libdrm-xegfx.patch: uses kIOMainPortDefault (macOS 12) in a libdrm built for 11.0"; bad=1
else
    echo "ok   libdrm-xegfx.patch: no macOS 12 API"
fi
exit $bad
