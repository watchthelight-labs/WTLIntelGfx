#!/usr/bin/env python3
# XeGfxAGDC derives from AppleGraphicsDeviceControl using a size taken from one macOS build. It must compare it with the
# class size the running OS registered before it allocates its own object, and decline when they differ.
# <wtl> project: xegfx | author: watchthelight </wtl>
import os, re, sys
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
src = open(os.path.join(ROOT, 'kexts', 'XeGfxAGDC', 'nvrm-agdc.cpp'), encoding='utf-8').read()
fails = []
chk = src.find('agdcBaseSizeOk(agdcBaseSizeInKernel(), sizeof(AppleGraphicsDeviceControl))')
use = src.find('OSTypeAlloc(NVDADeviceControl)')
if chk < 0: fails.append('no runtime comparison of the base class size')
elif use < 0 or chk > use: fails.append('the size is compared after the object is allocated')
if 'getClassSize()' not in src: fails.append('the size of the registered class is never read')
m = re.search(r'static bool agdcBaseSizeOk\(unsigned long have, unsigned long ours\) \{ return (.*?); \}', src)
if not m: fails.append('agdcBaseSizeOk not found')
else:
    ok = lambda have, ours: eval(m.group(1).replace('&&', ' and '), {}, {'have': have, 'ours': ours})
    if not ok(0x110, 0x110): fails.append('a matching size is refused')
    if ok(0x118, 0x110): fails.append('a larger OS class is accepted')
    if ok(0x100, 0x110): fails.append('a smaller OS class is accepted')
    if ok(0, 0x110): fails.append('an unknown size (class not found) is accepted')
if fails:
    print('\n'.join('FAIL ' + f for f in fails)); sys.exit(1)
print('ok: agdc_base_size')
