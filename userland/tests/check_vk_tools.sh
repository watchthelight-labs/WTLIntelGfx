#!/bin/bash
# <wtl> project: xegfx | author: watchthelight </wtl>
# The Vulkan test tools have to stop with an error when the driver breaks, which is when they are used: not go on with
# handles that were never set, and not say OK. Needs the Vulkan headers: VULKAN_INCLUDE is the folder with vulkan/.
set -u
here=$(cd "$(dirname "$0")" && pwd)
inc=${VULKAN_INCLUDE:-}
[ -n "$inc" ] || for d in /usr/include /usr/local/include /opt/homebrew/include; do [ -f "$d/vulkan/vulkan.h" ] && inc=$d && break; done
[ -n "$inc" ] || { echo "skip: vk tools (no vulkan/vulkan.h; set VULKAN_INCLUDE)"; exit 0; }
t=${OUT:-$(mktemp -d)}/vk-tools; mkdir -p "$t"
echo 'static const unsigned char fill_spv[] = { 0, 0, 0, 0 }; static const unsigned fill_spv_len = 4;' > "$t/fill_spv.h"
echo 'static const unsigned char tri_vert_spv[] = { 0, 0, 0, 0 }, tri_frag_spv[] = { 0, 0, 0, 0 }; static const unsigned tri_vert_spv_len = 4, tri_frag_spv_len = 4;' > "$t/tri_spv.h"
rc=0
for tool in vkprobe vkcoh vkdraw; do
	src="$here/../tools/$tool.c"
	{ echo '#include <stdio.h>'; echo '#include <stdlib.h>'
	  for f in $(grep -oE '\bvk[A-Z][A-Za-z]+\(' "$src" | tr -d '(' | sort -u); do
		grep -q "\b$f(" "$here/vk_fail_stub.c" || echo "void $f(void) { fprintf(stderr, \"$f after the failure\\n\"); abort(); }"
	  done; } > "$t/$tool-rest.c"
	# -ftrivial-auto-var-init=pattern: a handle that nobody set is not zero by luck
	${CC:-cc} -O0 -ftrivial-auto-var-init=pattern -I"$inc" -I"$t" -o "$t/$tool" "$src" "$here/vk_fail_stub.c" "$t/$tool-rest.c" || { echo "FAIL: $tool does not build"; rc=1; continue; }
	for fail in vkCreateShaderModule vkAllocateMemory types; do
		[ "$tool/$fail" = vkprobe/types ] && continue	# it allocates no memory
		VK_FAIL=$fail "$t/$tool" > "$t/$tool-$fail.log" 2>&1; r=$?
		if [ $r = 0 ] || [ $r -ge 128 ] || grep -q ': OK$' "$t/$tool-$fail.log"; then
			echo "FAIL: $tool with a broken $fail: exit $r, last line: $(tail -1 "$t/$tool-$fail.log")"; rc=1
		else
			echo "ok: $tool with a broken $fail (exit $r)"
		fi
	done
done
exit $rc
