#!/bin/bash
# The three kext installers change /Library/Extensions before they build the collection. When the build or the check fails,
# the kexts there must be back as they were, and while XeGfx is loaded they must not touch anything.
# Runs the real scripts against a temp tree with stub kmutil, id, ditto, chown, shasum and nvram.
# <wtl> project: xegfx | author: watchthelight </wtl>
set -u
HERE=$(cd "$(dirname "$0")" && pwd); REPO=$(cd "$HERE/../.." && pwd)
W=$(cd "${INSTALLER_TEST_DIR:-$(mktemp -d)}" && pwd); fail=0
bad() { echo "FAIL: $*"; fail=1; }
# the scripts have to take their paths from the environment, or this test could not run them without root
for s in tools/install.sh build/xeintelfb-pkg/install.sh build/xeaccel-pkg/install.sh; do
  grep -q 'XEGFX_EXT' "$REPO/$s" || { bad "$s has no XEGFX_EXT override"; }
done
[ $fail = 0 ] || exit 1
S=$W/stubs; mkdir -p "$S"
printf '#!/bin/sh\necho 0\n' > "$S/id"
# DITTO_FAIL_SRC=<part of a source path> makes the copy of that kext fail (the backup and the rollback copy from /ext, so they do not match)
printf '#!/bin/sh\ncase "$1" in *"${DITTO_FAIL_SRC:-@none@}"*) exit 1;; esac\ncp -R "$1" "$2"\n' > "$S/ditto"
printf '#!/bin/sh\nexit 0\n' > "$S/chown"; cp "$S/chown" "$S/shasum"; cp "$S/chown" "$S/nvram"
cat > "$S/kmutil" <<'EOS'
#!/bin/sh
case "$1" in
  showloaded) [ "${KM_LOADED:-0}" = 1 ] && echo "org.watchthelight.XeGfx org.watchthelight.XeGfxIntelFB org.watchthelight.XeGfxAccel"; exit 0 ;;
  create) [ "${KM_CREATE:-ok}" = fail ] && { echo "boom"; exit 1; }
          while [ $# -gt 0 ]; do [ "$1" = -A ] && { echo new > "$2"; }; shift; done; exit 0 ;;
  inspect) [ "${KM_INSPECT:-ok}" = fail ] && exit 1
           # KM_GONE=<pattern>: a collection built after an uninstall, without that kext
           printf 'org.watchthelight.XeGfx\t1\norg.watchthelight.XeGfxIntelFB\t1\norg.watchthelight.XeGfxAccel\t1\norg.watchthelight.XeGfxAGDC\t1\n' | grep -v "${KM_GONE:-@none@}"; exit 0 ;;
esac
exit 0
EOS
chmod +x "$S"/*
run() {   # name script-relative-path env...   builds a fresh tree and runs the script; leaves $T and $RC
  name=$1; script=$2; shift 2; T=$W/$name; mkdir -p "$T/root/tools" "$T/root/build/pkg" "$T/ext" "$T/lib" "$T/bk"
  for k in XeGfx XeGfxIntelFB XeGfxAccel NMIntelFB XeGfxAGDC; do mkdir -p "$T/ext/$k.kext"; echo old > "$T/ext/$k.kext/id"; done
  echo old > "$T/lib/aux.kc"
  for k in XeGfx XeGfxIntelFB XeGfxAccel; do mkdir -p "$T/new/$k.kext"; echo new > "$T/new/$k.kext/id"; done
  mkdir -p "$T/root/out"; cp -R "$T/new/XeGfx.kext" "$T/root/out/XeGfx.kext"
  cp "$REPO/$script" "$T/root/build/pkg/install.sh"; cp "$REPO/$script" "$T/root/tools/install.sh"
  cp -R "$T/new/XeGfxIntelFB.kext" "$T/new/XeGfxAccel.kext" "$T/root/build/pkg/"; : > "$T/root/build/pkg/SHA256SUMS"
  case $script in tools/*) run_in=$T/root/tools/install.sh;; *) run_in=$T/root/build/pkg/install.sh;; esac
  RC=0; env PATH="$S:$PATH" XEGFX_EXT="$T/ext" XEGFX_KC="$T/lib/aux.kc" XEGFX_BKROOT="$T/bk" XEGFX_ACCEL=/nonexistent \
    XEGFX_INTELFB=/nonexistent XEGFX_AGDC=/nonexistent XEGFX_USERLAND=/nonexistent "$@" bash "$run_in" > "$T/out" 2>&1 || RC=$?
}
same_as_old() { for k in XeGfx XeGfxIntelFB XeGfxAccel NMIntelFB XeGfxAGDC; do
    [ "$(cat "$T/ext/$k.kext/id" 2>/dev/null)" = old ] || { bad "$name: $k.kext is not back as it was"; return; }; done
  ls "$T/ext" | grep -q '\.new$' && bad "$name: a .new folder is left behind"; [ "$(cat "$T/lib/aux.kc")" = old ] || bad "$name: the old collection was replaced"; }
for sc in tools/install.sh build/xeintelfb-pkg/install.sh build/xeaccel-pkg/install.sh; do
  n=$(echo "$sc" | tr '/.' '__')
  run "$n-createfail" "$sc" KM_CREATE=fail; [ $RC != 0 ] || bad "$sc: a failed kmutil create exits 0"; grep -q 'build failed' "$T/out" || bad "$sc: create fail did not get as far as kmutil ($(tail -n1 "$T/out"))"; grep -q 'back as they were' "$T/out" || bad "$sc: no rollback after a failed build"; same_as_old
  run "$n-inspectfail" "$sc" KM_INSPECT=fail; [ $RC != 0 ] || bad "$sc: a failed inspect exits 0"; grep -q 'cannot inspect' "$T/out" || bad "$sc: inspect fail did not get as far as inspect"; same_as_old
  run "$n-loaded" "$sc" KM_LOADED=1; [ $RC != 0 ] || bad "$sc: installs while XeGfx is loaded"; same_as_old
  grep -qi loaded "$T/out" || bad "$sc: the refusal does not say why"
  grep -q 'XEGFX_FORCE=1' "$T/out" && grep -qi 'every boot' "$T/out" || bad "$sc: the refusal does not say that a reboot does not help, or how to go on"
  # an uninstall is the way out of a bad kext: it must not be refused because the kext is loaded
  case $sc in tools/*) gone='org.watchthelight.XeGfx[[:space:]]';; *intelfb*) gone=XeGfxIntelFB;; *) gone=XeGfxAccel;; esac
  run "$n-loaded-uninstall" "$sc" KM_LOADED=1 KM_GONE="$gone" XEGFX_MODE=uninstall XEINTELFB_MODE=uninstall XEACCEL_MODE=uninstall; [ $RC = 0 ] || bad "$sc: an uninstall is refused while XeGfx is loaded ($(tail -n1 "$T/out"))"
  run "$n-loaded-force" "$sc" KM_LOADED=1 XEGFX_FORCE=1; [ $RC = 0 ] || bad "$sc: XEGFX_FORCE=1 does not get past the loaded check ($(tail -n1 "$T/out"))"
  # a plain command that fails in the middle of the copy (no die) must also put the kexts back
  case $sc in tools/*) fs=root/out;; *) fs=root/build/pkg;; esac
  run "$n-copyfail" "$sc" DITTO_FAIL_SRC=$fs; [ $RC != 0 ] || bad "$sc: a failed copy exits 0"; grep -q 'back as they were' "$T/out" || bad "$sc: no rollback after a failed copy"; same_as_old
  run "$n-uninstall-fail" "$sc" KM_CREATE=fail XEGFX_MODE=uninstall XEINTELFB_MODE=uninstall XEACCEL_MODE=uninstall; same_as_old
  # good case: with nothing wrong the new kext is in place and the new collection replaces the old
  run "$n-ok" "$sc"; [ $RC = 0 ] || { bad "$sc: a clean install fails ($(tail -n1 "$T/out"))"; continue; }
  [ "$(cat "$T/lib/aux.kc")" = new ] || bad "$sc: the new collection is not in place"
  case $sc in tools/*) k=XeGfx;; *intelfb*) k=XeGfxIntelFB;; *) k=XeGfxAccel;; esac
  [ "$(cat "$T/ext/$k.kext/id")" = new ] || bad "$sc: the new $k.kext is not installed"
done
# the same for a later kext of the same run: XeGfx is already replaced when the AGDC copy fails
mkdir -p "$W/agdc.kext"; echo new > "$W/agdc.kext/id"
run agdc-copyfail tools/install.sh XEGFX_AGDC="$W/agdc.kext" DITTO_FAIL_SRC=agdc.kext; [ $RC != 0 ] || bad "a failed AGDC copy exits 0"
grep -q 'back as they were' "$T/out" || bad "no rollback after a failed AGDC copy"; same_as_old
# NMIntelFB outranks XeGfxIntelFB: tools/install.sh leaves it alone unless it is asked for
mkdir -p "$W/ifb.kext"; echo new > "$W/ifb.kext/id"
run ifb-default tools/install.sh XEGFX_INTELFB="$W/ifb.kext"; [ $RC = 0 ] || bad "install with a framebuffer kext at hand fails ($(tail -n1 "$T/out"))"
[ "$(cat "$T/ext/NMIntelFB.kext/id")" = old ] || bad "NMIntelFB is replaced without XEGFX_NMINTELFB=1"
run ifb-asked tools/install.sh XEGFX_INTELFB="$W/ifb.kext" XEGFX_NMINTELFB=1; [ $RC = 0 ] || bad "install with XEGFX_NMINTELFB=1 fails ($(tail -n1 "$T/out"))"
[ "$(cat "$T/ext/NMIntelFB.kext/id")" = new ] || bad "NMIntelFB is not installed with XEGFX_NMINTELFB=1"
grep -q 'framebuffer kexts installed' "$T/out" || bad "the end message does not list the framebuffer kexts"
[ $fail = 0 ] && echo "ok: installers"
exit $fail
