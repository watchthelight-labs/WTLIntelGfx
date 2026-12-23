#!/bin/sh
# <wtl> project: xegfx | author: watchthelight </wtl>
# Host tests for plugin/ that need no Apple headers. The Objective-C itself is not compiled here (build_plugin.sh needs
# macOS), so commit() is also checked as text.
#   sh tests/plugin/run.sh       (CC defaults to cc)
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../..
out=${OUT:-${TMPDIR:-/tmp}/xe-plugin-test.$$}
mkdir -p "$out" || exit 2
rc=0
${CC:-cc} -Wall -I"$root/plugin" -o "$out/commit_wait_test" "$here/commit_wait_test.c" || exit 2
"$out/commit_wait_test" || rc=1
${CC:-cc} -Wall -I"$root/plugin" -o "$out/dump_open_test" "$here/dump_open_test.c" || exit 2
"$out/dump_open_test" "$out" || rc=1
${CC:-cc} -Wall -I"$root/plugin" -o "$out/pci_class_test" "$here/pci_class_test.c" || exit 2
"$out/pci_class_test" || rc=1
${CC:-cc} -Wall -I"$root/plugin" -o "$out/ws_name_test" "$here/ws_name_test.c" || exit 2
"$out/ws_name_test" || rc=1
${CC:-cc} -Wall -pthread -I"$root/plugin" -o "$out/cache_file_test" "$here/cache_file_test.c" || exit 2
"$out/cache_file_test" "$out" || rc=1
# the Intel model name must come from a display controller
if sed -n '/^static NSString \*nvmtl_intel_model/,/^}/p' "$root/plugin/NVMTLDevice.m" | grep -q 'nvmtl_pci_class_is_display'; then
    echo "ok   nvmtl_intel_model checks the PCI class"
else
    echo "FAIL nvmtl_intel_model does not check the PCI class"; rc=1
fi
# WindowServer must get the neutral name before anything in -name can return one with the word Intel (issue 19)
ws_name_ok() {
    sed -n '/^- (NSString \*)name {/,/^}/p' "$1" | grep -v '^ *//' | grep 'return' | head -n 1 |
        grep -q 'nvmtl_ws_hides_intel(getprogname(), nvmtl_vk_vendor())) return @NVMTL_WS_NAME;'
}
printf '%s\n' '- (NSString *)name {' '    if (nvmtl_vk_vendor() == 0x8086) return nvmtl_intel_model();' '}' > "$out/name_old.m"
printf '%s\n' '- (NSString *)name {' '    if (nvmtl_vk_vendor() == 0x8086) return nvmtl_intel_model();' \
    '    if (nvmtl_ws_hides_intel(getprogname(), nvmtl_vk_vendor())) return @NVMTL_WS_NAME;' '}' > "$out/name_late.m"
printf '%s\n' '- (NSString *)name {' '    // return early in a comment' \
    '    if (nvmtl_ws_hides_intel(getprogname(), nvmtl_vk_vendor())) return @NVMTL_WS_NAME;' \
    '    if (nvmtl_vk_vendor() == 0x8086) return nvmtl_intel_model();' '}' > "$out/name_new.m"
ws_name_ok "$out/name_old.m" && { echo "FAIL the check passes a name with Intel in it"; rc=1; } || echo "ok   the check flags a name with Intel in it"
ws_name_ok "$out/name_late.m" && { echo "FAIL the check passes a neutral name that comes too late"; rc=1; } || echo "ok   the check flags a neutral name that comes too late"
ws_name_ok "$out/name_new.m" && echo "ok   the check passes the neutral name in front" || { echo "FAIL the check flags the neutral name in front"; rc=1; }
ws_name_ok "$root/plugin/NVMTLDevice.m" && echo "ok   WindowServer gets the neutral name" || { echo "FAIL WindowServer gets a name with Intel in it"; rc=1; }
# the xe-live blur dump must open its file through nvmtl_dump_open, not with a plain O_CREAT|O_TRUNC open
if grep -q 'nvmtl-blur' "$root/plugin/NVMTLObjects.m" &&
   grep -A2 'nvmtl-blur' "$root/plugin/NVMTLObjects.m" | grep -q 'nvmtl_dump_open'; then
    echo "ok   the blur dump uses nvmtl_dump_open"
else
    echo "FAIL the blur dump does not use nvmtl_dump_open"; rc=1
fi
# -[NVMTLCommandBuffer commit]: its wait must not be waitUntilCompleted (that also waits for the completed handlers,
# which may commit again or sync to the committing thread), and must go through nvmtl_commit_waits
body=$(sed -n '/^- (void)commit {$/,/NVMTL_DEBUG_WAIT_EACH/p' "$root/plugin/NVMTLObjects.m" | grep -v '^ *//')
case "$body" in *nvmtl_commit_waits*) echo "ok   commit() asks nvmtl_commit_waits" ;; *) echo "FAIL commit() does not use nvmtl_commit_waits"; rc=1 ;; esac
case "$body" in *waitUntilCompleted*) echo "FAIL commit() waits with waitUntilCompleted before the debug path"; rc=1 ;; *) echo "ok   commit() does not wait for handlers" ;; esac
# the trace ID of an object the app owns must not be taken with @synchronized on that object: an app that holds the lock
# while it waits for the scheduled handler deadlocks against the Metal HUD, which asks for the ID from that handler.
# The check is tried on two small fixtures first, so that it is known to flag the old shape and to pass the new one.
trace_id_lock_ok() {
    b=$(sed -n '/^static unsigned long long nvmtl_global_trace_id/,/^}/p' "$1" | grep -v '^ *//')
    case "$b" in *nvmtl_global_trace_id*) ;; *) return 2 ;; esac
    case "$b" in *@synchronized*) return 1 ;; *os_unfair_lock_lock*) return 0 ;; *) return 1 ;; esac
}
printf '%s\n' 'static unsigned long long nvmtl_global_trace_id(id o) {' '    @synchronized (o) { return 1; }' '}' > "$out/trace_old.m"
printf '%s\n' '// @synchronized in a comment' 'static unsigned long long nvmtl_global_trace_id(id o) {' '    os_unfair_lock_lock(&lock); return 1;' '}' \
    'void f(void) { @synchronized ([NVMTLCommandBuffer class]) { } }' > "$out/trace_new.m"
trace_id_lock_ok "$out/trace_old.m"; [ $? = 1 ] && echo "ok   the check flags @synchronized on the object" || { echo "FAIL the check does not flag the old shape"; rc=1; }
trace_id_lock_ok "$out/trace_new.m"; [ $? = 0 ] && echo "ok   the check passes a private lock (and a class lock elsewhere)" || { echo "FAIL the check flags a private lock"; rc=1; }
trace_id_lock_ok "$root/plugin/NVMTLObjects.m"; [ $? = 0 ] && echo "ok   nvmtl_global_trace_id takes a private lock" || { echo "FAIL nvmtl_global_trace_id locks the app's object or takes no lock"; rc=1; }
# drawable presents run on a serial queue of their own, not inline in the retire path: -[CAMetalDrawable present] takes the
# layer lock that -[CAMetalLayer nextDrawable] holds, and the Metal HUD waits inside nextDrawable for a command buffer that
# is queued behind the one presenting. NVMTL_PRESENT_INLINE=1 is the only way back to the inline loop, and release builds,
# which drop every other NVMTL_ variable, must keep it.
present_queue_ok() {
    grep -q 'dispatch_queue_create("nvmtl.present"' "$1" || return 1
    [ "$(grep -c 'in _presentations) action();' "$1")" = 1 ] || return 1
    grep 'in _presentations) action();' "$1" | grep -q 'if (inl)' || return 1
    return 0
}
printf '%s\n' '    if (!error) {' '        for (dispatch_block_t action in _presentations) action();' '    }' > "$out/present_old.m"
printf '%s\n' 'presentQ = dispatch_queue_create("nvmtl.present", NULL);' \
    'if (inl) { for (dispatch_block_t action in _presentations) action(); }' \
    'else { dispatch_async(presentQ, ^{ for (dispatch_block_t action in actions) action(); }); }' > "$out/present_new.m"
present_queue_ok "$out/present_old.m" && { echo "FAIL the check passes the inline present"; rc=1; } || echo "ok   the check flags the inline present"
present_queue_ok "$out/present_new.m" && echo "ok   the check passes the queued present" || { echo "FAIL the check flags the queued present"; rc=1; }
present_queue_ok "$root/plugin/NVMTLEventSync.m" && echo "ok   the retire path presents on nvmtl.present" || { echo "FAIL the retire path presents inline"; rc=1; }
# the exemption must sit inside nvmtl_conf_knobs, the function that wipes the environment, and skip the entry (continue)
inline_kept_ok() {
    b=$(sed -n '/^__attribute__((constructor)) static void nvmtl_conf_knobs/,/^}/p' "$1" | grep -v '^ *//')
    case "$b" in *nvmtl_conf_knobs*) ;; *) return 2 ;; esac
    printf '%s\n' "$b" | grep 'NVMTL_PRESENT_INLINE=' | grep -q 'continue'
}
printf '%s\n' '__attribute__((constructor)) static void nvmtl_conf_knobs(void)' '{' '  if (!strncmp(*e, "NVMTL_", 6)) { unsetenv(*e); }' '}' > "$out/knobs_old.m"
printf '%s\n' '__attribute__((constructor)) static void nvmtl_conf_knobs(void)' '{' '  // NVMTL_PRESENT_INLINE= is kept, continue' '  if (!strncmp(*e, "NVMTL_", 6)) { unsetenv(*e); }' '}' > "$out/knobs_comment.m"
printf '%s\n' 'static void other(void) { if (!strncmp(*e, "NVMTL_PRESENT_INLINE=", 21)) continue; }' \
    '__attribute__((constructor)) static void nvmtl_conf_knobs(void)' '{' '  if (!strncmp(*e, "NVMTL_", 6)) { unsetenv(*e); }' '}' > "$out/knobs_elsewhere.m"
printf '%s\n' '__attribute__((constructor)) static void nvmtl_conf_knobs(void)' '{' '  if (!strncmp(*e, "NVMTL_", 6)) {' \
    '    if (!strncmp(*e, "NVMTL_PRESENT_INLINE=", 21)) continue;' '    unsetenv(*e); }' '}' > "$out/knobs_new.m"
inline_kept_ok "$out/knobs_old.m" && { echo "FAIL the check passes a wipe with no exemption"; rc=1; } || echo "ok   the check flags a wipe with no exemption"
inline_kept_ok "$out/knobs_comment.m" && { echo "FAIL the check passes an exemption that is only a comment"; rc=1; } || echo "ok   the check flags an exemption that is only a comment"
inline_kept_ok "$out/knobs_elsewhere.m" && { echo "FAIL the check passes an exemption outside the wipe"; rc=1; } || echo "ok   the check flags an exemption outside the wipe"
inline_kept_ok "$out/knobs_new.m" && echo "ok   the check passes an exemption inside the wipe" || { echo "FAIL the check flags an exemption inside the wipe"; rc=1; }
inline_kept_ok "$root/plugin/NVMTLObjects.m" && echo "ok   release builds keep NVMTL_PRESENT_INLINE" || { echo "FAIL release builds drop NVMTL_PRESENT_INLINE"; rc=1; }
# shader cache entries (translated SPIR-V, reflection, link, variant and sampler entries) are read and written through
# nvmtl_cache_read and nvmtl_cache_write, which keep the length and hash footer. A plain read or write of one of them
# would accept a cut file or leave an unframed one that the reader then removes. Other files (the AIR text, the library
# index and key records, dumps) are not entries of that cache and keep their own writes.
cache_sites_framed() {
    grep -Eq 'dataWithContentsOfFile:(spvp|path)\]|\[(stored|keep) writeToFile:|nvmtl_cache_io\(\^\{ *\[(stored|keep) writeToFile:' "$1" && return 1
    grep -q 'nvmtl_cache_read(' "$1" && grep -q 'nvmtl_cache_write(' "$1" && grep -q '#include "nvmtl_cache_file.h"' "$1"
}
printf '%s\n' '#include "nvmtl_cache_file.h"' 'NSData *spvData = nvmtl_cache_read(spvp);' 'int e = nvmtl_cache_write(file, stored);' \
    'NSData *d = [NSData dataWithContentsOfFile:p];' 'NSData *rd = [NSData dataWithContentsOfFile:rp];' \
    '[text writeToFile:file atomically:YES encoding:NSUTF8StringEncoding error:nil];' '[record writeToFile:tmp atomically:NO];' > "$out/cache_new.m"
printf '%s\n' '#include "nvmtl_cache_file.h"' 'NSData *a = nvmtl_cache_read(x); int e = nvmtl_cache_write(y, z);' 'NSData *hit = path?[NSData dataWithContentsOfFile:path]:nil;' > "$out/cache_old_read.m"
printf '%s\n' '#include "nvmtl_cache_file.h"' 'NSData *a = nvmtl_cache_read(x); int e = nvmtl_cache_write(y, z);' 'nvmtl_cache_io(^{ if ([stored writeToFile:file atomically:YES]) n++; });' > "$out/cache_old_write.m"
cache_sites_framed "$out/cache_old_read.m" && { echo "FAIL the check passes a plain cache read"; rc=1; } || echo "ok   the check flags a plain cache read"
cache_sites_framed "$out/cache_old_write.m" && { echo "FAIL the check passes a plain cache write"; rc=1; } || echo "ok   the check flags a plain cache write"
cache_sites_framed "$out/cache_new.m" && echo "ok   the check passes framed entries and unrelated files" || { echo "FAIL the check flags framed entries or unrelated files"; rc=1; }
grep -q '^int nvmtl_vk_lost(void) {' "$root/plugin/nvmtl_vk.c" && echo "ok   nvmtl_vk_lost is defined for the cache writer" || { echo "FAIL nvmtl_vk_lost is not defined in nvmtl_vk.c"; rc=1; }
cache_sites_framed "$root/plugin/NVMTLLibraryLoad.m" && echo "ok   the shader cache goes through nvmtl_cache_read and nvmtl_cache_write" || { echo "FAIL a shader cache entry is read or written without the footer"; rc=1; }
exit $rc
