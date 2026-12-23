#!/usr/bin/env python3
# waitForMatchingService does not consume its matching dictionary: the caller releases it (xnu IOService.cpp). A call
# that does not leaks one dictionary each time the service is missing.
# <wtl> project: xegfx | author: watchthelight </wtl>
import glob, os, re, sys
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
fails, seen = [], 0
for path in sorted(glob.glob(os.path.join(ROOT, 'kexts', '**', '*.cpp'), recursive=True)):
    lines = open(path, encoding='utf-8').read().split('\n')
    for i, l in enumerate(lines):
        m = re.search(r'waitForMatchingService\(\s*(\w+)\s*,', l)
        if not m: continue
        seen += 1; v = m.group(1)
        near = '\n'.join(lines[i:i + 3])
        if not re.search(r'%s->release\(\)|OSSafeReleaseNULL\(\s*%s\s*\)|OSSafeRelease\(\s*%s\s*\)' % (v, v, v), near):
            fails.append('%s:%d: %s is not released after waitForMatchingService' % (os.path.relpath(path, ROOT), i + 1, v))
if not seen: fails.append('no waitForMatchingService call found: the check looks at the wrong place')
if fails:
    print('\n'.join('FAIL ' + f for f in fails)); sys.exit(1)
print('ok: matching_release (%d calls)' % seen)
