#!/usr/bin/env python3
# NMIntelFB has to set IOFBDependentID and IOFBDependentIndex before IOFramebuffer::start. IOFramebuffer::start looks up
# its shared controller through that property; set later, the controller stays null until open(), and a power state
# change queued at boot takes the controller lock through a null pointer (a page fault near address 0x120).
# <wtl> project: xegfx | author: watchthelight </wtl>
import os, re, sys
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))

def check(body):
    """Return the problems in one start() body: every IOFramebuffer::start( call needs both properties set before it."""
    fails = []
    calls = [m.start() for m in re.finditer(r'IOFramebuffer::start\(', body)]
    if not calls: return ['no IOFramebuffer::start call found']
    for c in calls:
        # a path starts at the top of start() or after the #endif that closes the virtual-panel block
        pos = max([0] + [m.end() for m in re.finditer(r'#endif', body) if m.end() < c])
        seg = body[pos:c]
        for key in ('IOFBDependentID', 'IOFBDependentIndex'):
            if 'setProperty("%s"' % key not in seg:
                fails.append('%s is not set before the IOFramebuffer::start call at offset %d' % (key, c))
    return fails

GOOD = '''bool X::start(IOService *p) {
    setProperty("IOFBDependentID", 1ull, 64);
    setProperty("IOFBDependentIndex", 4ull, 32);
    if (!IOFramebuffer::start(p)) return false;
    setProperty("NMIntelFBPipe", 0, 32);
    return true; }'''
BAD = GOOD.replace('setProperty("NMIntelFBPipe"', 'XX').replace('    if (!IOFramebuffer::start(p)) return false;\n', '    if (!IOFramebuffer::start(p)) return false;\n    setProperty("IOFBDependentID", 1ull, 64);\n    setProperty("IOFBDependentIndex", 4ull, 32);\n').replace('    setProperty("IOFBDependentID", 1ull, 64);\n    setProperty("IOFBDependentIndex", 4ull, 32);\n    if', '    if', 1)

fails = []
if check(GOOD): fails.append('the checker flags a start() that sets the properties first: ' + '; '.join(check(GOOD)))
if not check(BAD): fails.append('the checker passes a start() that sets the properties after IOFramebuffer::start')

src = open(os.path.join(ROOT, 'kexts', 'NMIntelFB', 'intelfb.cpp'), encoding='utf-8').read()
m = re.search(r'bool NMIntelFB::start\(IOService \*provider\)\n\{.*?\n\}\n', src, re.S)
if not m: fails.append('NMIntelFB::start not found')
else: fails += check(m.group(0))
if fails:
    print('\n'.join('FAIL ' + f for f in fails)); sys.exit(1)
print('ok: nmifb_depid_order')
