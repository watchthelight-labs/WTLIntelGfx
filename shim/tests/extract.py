#!/usr/bin/env python3
# <wtl> XeGfx host tests: print one top-level function of a C source file so that a test can compile the real code
# against small stubs (the full shim needs the FreeBSD and Linux trees). Usage: extract.py FILE NAME [NAME...]  (NAME[] takes an initialised array)
import re, sys


def grab_table(lines, name):
    pat = re.compile(r"^[A-Za-z_][^;(]*\b" + re.escape(name[:-2]) + r"\[\] = \{")
    for i, l in enumerate(lines):
        if pat.match(l):
            k = i
            while k < len(lines) and lines[k].rstrip() != "};":
                k += 1
            return "".join(lines[i:k + 1])
    sys.exit("extract.py: table %s not found" % name)


def grab(lines, name):
    if name.endswith("[]"):
        return grab_table(lines, name)
    pat = re.compile(r"^(?:[A-Za-z_][^;(]*[\s*])?" + re.escape(name) + r"\(")
    for i, l in enumerate(lines):
        if not pat.match(l) or l.startswith(("\t", " ", "#")):
            continue
        j = i
        if l.startswith(name + "("):
            j = i - 1
            while j > 0 and lines[j - 1].strip() and not lines[j - 1].startswith(("}", "#", "/*", " *")) \
                    and not lines[j - 1].rstrip().endswith(";"):
                j -= 1
        k = i
        while k < len(lines) and not lines[k].startswith("{") and not lines[k].rstrip().endswith(";"):
            k += 1
        if k >= len(lines) or not lines[k].startswith("{"):
            continue	# a prototype
        while k < len(lines) and lines[k].rstrip() != "}":
            k += 1
        if k >= len(lines):
            continue
        return "".join(lines[j:k + 1])
    sys.exit("extract.py: function %s not found" % name)


if __name__ == "__main__":
    src = open(sys.argv[1], encoding="utf-8").readlines()
    print("\n".join(grab(src, n) for n in sys.argv[2:]))
