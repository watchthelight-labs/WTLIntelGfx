#!/bin/sh
# <wtl> project: xegfx | author: watchthelight </wtl>
# Host tests for translator/wrapper. The crate itself needs its dependencies and is built by build/build_xlate.sh, so these
# tests check lib.rs as text and run the export guard on its own, cut out of lib.rs.
#   sh tests/translator/run.sh       (needs rustc for the guard test; it is skipped when there is none)
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../..
lib=$root/translator/wrapper/src/lib.rs
out=${OUT:-${TMPDIR:-/tmp}/xe-translator-test.$$}
mkdir -p "$out" || exit 2
rc=0
# Every exported function runs inside guarded!: a panic must not unwind through the C ABI, which aborts the host process
# (the window server). The number of extern "C" functions must equal the number of guards.
guards_all() {
    exports=$(grep -c 'extern "C" fn ' "$1")
    guards=$(grep -c 'guarded!(' "$1")
    [ "$exports" -gt 0 ] && [ "$exports" = "$guards" ]
}
printf '%s\n' 'pub extern "C" fn a() -> i32 { guarded!(-1, e, n, {' '0 }) }' 'pub extern "C" fn b() { guarded!((), e, n, { }) }' > "$out/lib_ok.rs"
printf '%s\n' 'pub extern "C" fn a() -> i32 { guarded!(-1, e, n, {' '0 }) }' 'pub unsafe extern "C" fn b() -> i32 {' '0 }' > "$out/lib_bad.rs"
guards_all "$out/lib_ok.rs" && echo "ok   the check passes a file whose exports are all guarded" || { echo "FAIL the check flags a guarded file"; rc=1; }
guards_all "$out/lib_bad.rs" && { echo "FAIL the check passes an unguarded export"; rc=1; } || echo "ok   the check flags an unguarded export"
guards_all "$lib" && echo "ok   every extern \"C\" function of lib.rs is guarded ($exports)" || { echo "FAIL lib.rs has $exports exports and $guards guards"; rc=1; }
# the guard relies on unwinding: the release profile must not abort on panic
unwind_ok() { grep -Eq '^ *panic *= *"unwind"' "$1" && ! grep -Eq '^ *panic *= *"abort"' "$1"; }
printf '%s\n' '[profile.release]' 'panic = "unwind"' > "$out/c_ok.toml"
printf '%s\n' '[profile.release]' 'panic = "abort"' > "$out/c_bad.toml"
unwind_ok "$out/c_ok.toml" && ! unwind_ok "$out/c_bad.toml" && echo "ok   the profile check tells unwind from abort" || { echo "FAIL the profile check"; rc=1; }
unwind_ok "$root/translator/wrapper/Cargo.toml" && echo "ok   the wrapper keeps panic = unwind" || { echo "FAIL the wrapper does not set panic = unwind"; rc=1; }
# run the guard itself
if command -v rustc >/dev/null 2>&1; then
    sed -n '/guard: begin/,/guard: end/p' "$lib" > "$out/guard_region.rs"
    if [ -s "$out/guard_region.rs" ]; then
        GUARD_REGION="$out/guard_region.rs" rustc --edition 2021 -o "$out/guard_test" "$here/guard_test.rs" 2> "$out/rustc.log" || { cat "$out/rustc.log"; exit 2; }
        "$out/guard_test" || rc=1
    else
        echo "FAIL lib.rs has no guard region (guard: begin ... guard: end)"; rc=1
    fi
else
    echo "SKIP rustc is not installed: the guard test did not run"
fi
exit $rc
