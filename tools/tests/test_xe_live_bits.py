#!/usr/bin/env python3
"""Every bit of the plugin's xe-live file that the code tests is in the table of docs/HOW-IT-WORKS.md, and no other is.
<wtl> project: xegfx | author: watchthelight </wtl>"""
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")


def read(*p):
    with open(os.path.join(ROOT, *p), encoding="utf-8") as f:
        return f.read()


code = read("plugin", "NVMTLObjects.m") + read("plugin", "nvmtl_commit_wait.h")
# the mask is read as `m`, through the two accessors, or as an argument of nvmtl_commit_waits
used = 0
for n in re.findall(r"(?:\bm|\blive_mask|\blive_raw|nvmtl_xe_live_raw\(\)|nvmtl_xe_live_mask_r\(1\)) & (\d+)", code):
    used |= int(n)
used |= 1 | 2 | 4      # matched against the encoder kinds as a whole: kinds & live_mask

doc = read("docs", "HOW-IT-WORKS.md")
at = doc.find("nvmtl/xe-live`")
rows = re.findall(r"^\| ([\d, ]+) \|", doc[at:].split("\n## ")[0], re.M) if at >= 0 else []
listed = 0
for r in rows:
    for n in r.split(","):
        listed |= int(n)

if used != listed:
    print("FAIL: bits in the code but not in the table: %d, in the table but not in the code: %d" % (used & ~listed, listed & ~used))
    sys.exit(1)
print("ok: xe_live_bits (%d)" % used)
