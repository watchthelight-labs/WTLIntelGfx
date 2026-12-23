#!/usr/bin/env python3
# Usage: extract.py <source.cpp> <name> [name ...]
# Prints the top-level definitions of the named functions, exactly as written in the source, so a host test can
# compile the real code against stubs. A definition starts at a line that has the name followed by '(' and ends where
# the braces balance. Preceding '#define' lines of the form '#define <NAME> ...' are not copied: stub them in the test.
# <wtl> project: xegfx | author: watchthelight </wtl>
import re, sys
src = open(sys.argv[1], encoding='utf-8').read().split('\n')
out = []
for name in sys.argv[2:]:
    pat = re.compile(r'^(?:static |inline |constexpr )*[\w:<>\*&\s]*?\b' + re.escape(name) + r'\s*\(')
    for i, l in enumerate(src):
        if pat.match(l) and not l.rstrip().endswith(';'):
            depth, seen, j = 0, False, i
            while j < len(src):
                for ch in re.sub(r'"(\\.|[^"\\])*"|\'(\\.|[^\'\\])*\'|//.*', '', src[j]):
                    if ch == '{': depth += 1; seen = True
                    elif ch == '}': depth -= 1
                out.append(src[j])
                if seen and depth == 0: break
                j += 1
            break
    else:
        sys.exit('extract.py: %s not found in %s' % (name, sys.argv[1]))
print('\n'.join(out))
