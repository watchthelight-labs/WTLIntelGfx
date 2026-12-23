#!/usr/bin/env python3
# gXeVaLock guards the creation of the GPU address allocator. If the first callers create the lock themselves, two of
# them can each allocate one and the later free of an address hits an allocator that did not hand it out. The lock is
# created once in start(), before any client exists.
# <wtl> project: xegfx | author: watchthelight </wtl>
import os, re, sys
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
src = open(os.path.join(ROOT, 'kexts', 'XeGfxAccel', 'accel', 'nvrm-accel.cpp'), encoding='utf-8').read()
fails = []
allocs = [m.start() for m in re.finditer(r'gXeVaLock\s*=\s*IOLockAlloc\(\)', src)]
m = re.search(r'static unsigned long long nvAccelGpuVaAlloc\([^;{]*?\)\n\{.*?\n\}\n', src, re.S)
if not m: fails.append('nvAccelGpuVaAlloc not found')
elif 'IOLockAlloc' in m.group(0): fails.append('nvAccelGpuVaAlloc creates gXeVaLock itself, unsynchronised')
if len(allocs) != 1: fails.append('gXeVaLock must be allocated in exactly one place (found %d)' % len(allocs))
elif m and m.start() <= allocs[0] <= m.end(): fails.append('the allocation of gXeVaLock is inside nvAccelGpuVaAlloc')
if fails:
    print('\n'.join('FAIL ' + f for f in fails)); sys.exit(1)
print('ok: xe_va_lock')
