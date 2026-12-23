#!/usr/bin/env python3
# describeBootFramebuffer runs on several swap threads. Its first call maps the aperture and fills a cache; two first
# callers at once mapped the aperture twice and leaked one map. The slow path has to run under a lock that is
# allocated in start(), and the cached fast path has to stay lock free (it runs on every copied frame).
# <wtl> project: xegfx | author: watchthelight </wtl>
import os, re, sys
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
src = open(os.path.join(ROOT, 'kexts', 'XeGfxAccel', 'accel', 'nvrm-accel.cpp'), encoding='utf-8').read()
fails = []
m = re.search(r'IOReturn describeBootFramebuffer\(IOFramebuffer \*ifb, struct NVRMVramRequest \*r\) \{(.*?)\n    \}\n', src, re.S)
if not m: fails.append('describeBootFramebuffer not found')
else:
    body = m.group(1)
    if 'IOLockLock(fBootLock)' not in body or 'IOLockUnlock(fBootLock)' not in body:
        fails.append('describeBootFramebuffer does not take fBootLock around the mapping')
    if not re.search(r'if \(fBootDescOK[^)]*\)\s*return', body):
        fails.append('describeBootFramebuffer lost its lock free path for a cached description')
    if len(re.findall(r'IOLockLock\(', body)) != len(re.findall(r'IOLockUnlock\(', body)):
        fails.append('describeBootFramebuffer: lock and unlock calls do not pair')
if not re.search(r'fBootLock\s*=\s*IOLockAlloc\(\)', src): fails.append('fBootLock is never allocated')
if fails:
    print('\n'.join('FAIL ' + f for f in fails)); sys.exit(1)
print('ok: boot_fb_lock')
