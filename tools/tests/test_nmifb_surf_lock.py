#!/usr/bin/env python3
# NMIntelFB maps the scan-out surface lazily from callPlatformFunction, which NVAccel can call from two threads. The check
# for "not mapped yet" and the map itself must be under one lock, or both threads map and one map leaks.
# <wtl> project: xegfx | author: watchthelight </wtl>
import os, re, sys
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
src = open(os.path.join(ROOT, 'kexts', 'NMIntelFB', 'intelfb.cpp'), encoding='utf-8').read()
fails = []
m = re.search(r'IOReturn NMIntelFB::callPlatformFunction.*?\n\}\n', src, re.S)
body = m.group(0) if m else ''
if 'fSurfLock' not in body or 'IOLockLock(fSurfLock)' not in body: fails.append('callPlatformFunction maps the surface without a lock')
else:
    lk, ck, ul = (body.find(x) for x in ('IOLockLock(fSurfLock)', 'if (!fSurfMap) mapSurface()', 'IOLockUnlock(fSurfLock)'))
    if not (0 <= lk < ck < ul): fails.append('the check and the map are not between lock and unlock')
def check(start):
    """Every path through start() needs the lock before IOFramebuffer::start publishes the framebuffer: a call can come from then on."""
    out = []
    calls = [c.start() for c in re.finditer(r'IOFramebuffer::start\(', start)]
    if not calls: return ['no IOFramebuffer::start call found']
    for c in calls:
        # a path starts at the top of start() or after the #endif that closes the virtual-panel block
        pos = max([0] + [e.end() for e in re.finditer(r'#endif', start) if e.end() < c])
        if 'fSurfLock = IOLockAlloc()' not in start[pos:c]: out.append('no lock before the IOFramebuffer::start call at offset %d' % c)
    return out

GOOD = '''bool X::start(IOService *p) {
#ifdef V
    fSurfLock = IOLockAlloc();
    return fSurfLock && IOFramebuffer::start(p);
#endif
    fSurfLock = IOLockAlloc();
    return fSurfLock && IOFramebuffer::start(p); }'''
if check(GOOD): fails.append('the checker flags a start() with the lock on both paths')
if not check(GOOD.replace('#endif\n    fSurfLock = IOLockAlloc();\n', '#endif\n')): fails.append('the checker passes a lock that only the virtual build makes')
m = re.search(r'bool NMIntelFB::start\(IOService \*provider\)\n\{.*?\n\}\n', src, re.S)
fails += check(m.group(0)) if m else ['NMIntelFB::start not found']
if 'IOLockFree(fSurfLock)' not in src: fails.append('the lock is never freed')
if fails:
    print('\n'.join('FAIL ' + f for f in fails)); sys.exit(1)
print('ok: nmifb_surf_lock')
