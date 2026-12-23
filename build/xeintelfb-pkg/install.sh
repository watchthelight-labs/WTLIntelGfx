#!/bin/bash
# xeintelfb package: installs XeGfxIntelFB.kext into /Library/Extensions and rebuilds the auxiliary kernel collection.
# <wtl> project: xegfx | author: watchthelight </wtl>
# Run as root from the package folder. XEINTELFB_MODE=uninstall takes it out again; both keep a backup of the KC and put the old kext back if the build fails.
# It stops while a XeGfx kext is loaded (XEGFX_FORCE=1 overrides).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); EXT=${XEGFX_EXT:-/Library/Extensions}; KC=${XEGFX_KC:-/Library/KernelCollections/AuxiliaryKernelExtensions.kc}; BKROOT=${XEGFX_BKROOT:-/Library/XeGfx}
K=/System/Library/Kernels/kernel; KARG=(--allow-missing-kdk); [ -f "$K" ] && KARG+=(--kernel "$K")
KB=/System/Library/KernelCollections/BootKernelExtensions.kc; KS=/System/Library/KernelCollections/SystemKernelExtensions.kc
CHANGED=0; KEXTS=(XeGfxIntelFB)
# the kexts as they were, so that a failed build leaves the extensions folder the way it found it
rollback() {
  for k in "${KEXTS[@]}"; do
    rm -rf "$EXT/$k.kext" "$EXT/$k.kext.new"
    if [ -d "$BK/prev/$k.kext" ]; then ditto "$BK/prev/$k.kext" "$EXT/$k.kext" || echo "xeintelfb: could not put $k.kext back; the copy is in $BK/prev" >&2; fi
  done
  echo "xeintelfb: the kexts in $EXT are back as they were" >&2
  CHANGED=0
}
# a plain command that fails under set -e (a copy, a chown) ends the script without die: put the kexts back then too
trap 'rc=$?; if [ "$rc" != 0 ] && [ "$CHANGED" = 1 ]; then rollback; fi' EXIT
die() { echo "xeintelfb: $*" >&2; exit 1; }
[ "$(id -u)" = 0 ] || die "run as root"
MODE=${XEINTELFB_MODE:-install}
# replacing a kext that is loaded leaves the running copy and the files on disk apart; an uninstall is never refused
if [ "$MODE" = install ] && [ "${XEGFX_FORCE:-0}" != 1 ] && kmutil showloaded --list-only 2>/dev/null | grep -q 'org\.watchthelight\.XeGfxIntelFB'; then
  die "a XeGfx kext is loaded now, and it is loaded again at every boot, so a reboot does not change that. The running copy would stay the old one until the next boot. Set XEGFX_FORCE=1 to go on anyway"
fi
BK=$BKROOT/backup-xeintelfb-$(date +%Y%m%d-%H%M%S); mkdir -p "$BK/prev"; [ -f "$KC" ] && cp -p "$KC" "$BK/"
for k in "${KEXTS[@]}"; do if [ -d "$EXT/$k.kext" ]; then ditto "$EXT/$k.kext" "$BK/prev/$k.kext"; fi; done
CHANGED=1
if [ "$MODE" = install ]; then
  (cd "$HERE" && shasum -a 256 --strict -c SHA256SUMS --quiet) || die "SHA256SUMS mismatch"
  rm -rf "$EXT/XeGfxIntelFB.kext"; ditto "$HERE/XeGfxIntelFB.kext" "$EXT/XeGfxIntelFB.kext"
  chown -R root:wheel "$EXT/XeGfxIntelFB.kext"; chmod -R 755 "$EXT/XeGfxIntelFB.kext"
  nvram -d 7C436110-AB2A-4BBB-A880-FE41995C9F82:xeintelfb-starts 2>/dev/null || true
else
  rm -rf "$EXT/XeGfxIntelFB.kext"
fi
NEW="$KC.xeintelfb-new"; rm -f "$NEW"
kmutil create -n aux --volume-root / "${KARG[@]}" -B $KB -S $KS --repository "$EXT" -A "$NEW" -z > "$BK/kmutil.log" 2>&1 || die "kernel collection build failed (log $BK/kmutil.log; old KC kept)"
INS=$(kmutil inspect -a x86_64 -A "$NEW" 2>/dev/null) || die "cannot inspect the new collection"
if [ "$MODE" = install ]; then printf '%s\n' "$INS" | grep -q 'org.watchthelight.XeGfxIntelFB' || die "XeGfxIntelFB missing from the new collection"
else printf '%s\n' "$INS" | grep -q 'org.watchthelight.XeGfxIntelFB' && die "XeGfxIntelFB still in the new collection"; fi
for k in NVRM NVRMFB NVAccel; do [ ! -d "$EXT/$k.kext" ] || printf '%s\n' "$INS" | grep -q "com.nullmoth.$k" || die "$k missing from the new collection"; done
mv -f "$NEW" "$KC"; CHANGED=0
echo "xeintelfb: $MODE done (backup $BK); reboot to apply"
