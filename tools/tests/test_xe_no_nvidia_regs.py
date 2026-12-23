#!/usr/bin/env python3
# XeGfxAccel is built with NMX_XEGFX and drives an Intel GPU. Code that reads an NVIDIA register offset from the
# Intel BAR must not be reachable in that build. This reads the source the way the preprocessor would with
# NMX_XEGFX defined (#ifdef, #ifndef, #else, #endif; no #if expressions are used for it) and looks at what is left.
# <wtl> project: xegfx | author: watchthelight </wtl>
import os, re, sys
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
DEFINED = {'NMX_XEGFX', 'NMX_ACCEL'}
SRC = os.path.join(ROOT, 'kexts', 'XeGfxAccel', 'accel', 'nvrm-accel.cpp')

def active_lines(path):
    stack, out = [], []     # stack of (taking this branch, parent active)
    for n, l in enumerate(open(path, encoding='utf-8').read().split('\n'), 1):
        s = l.strip()
        m = re.match(r'#\s*(ifdef|ifndef)\s+(\w+)', s)
        if m:
            on = (m.group(2) in DEFINED) == (m.group(1) == 'ifdef')
            stack.append([on, all(x[0] for x in stack)]); continue
        if re.match(r'#\s*if\b', s): stack.append([True, all(x[0] for x in stack)]); continue
        if re.match(r'#\s*else\b', s): stack[-1][0] = not stack[-1][0]; continue
        if re.match(r'#\s*endif\b', s): stack.pop(); continue
        if all(x[0] for x in stack): out.append((n, l))
    return out

fails = []
act = active_lines(SRC)
for n, l in act:
    if re.search(r'\bstartTemperature\s*\(\s*\)\s*;', l):
        fails.append('nvrm-accel.cpp:%d: startTemperature() runs in the Intel build and reads NVIDIA TSENS 0x20460 from the Intel BAR' % n)
if not any('void startTemperature' in l for _n, l in act): fails.append('check is blind: the startTemperature definition is not in the active lines')
if fails:
    print('\n'.join('FAIL ' + f for f in fails)); sys.exit(1)
print('ok: xe_no_nvidia_regs')
