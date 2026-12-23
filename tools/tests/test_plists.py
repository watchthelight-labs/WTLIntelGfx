#!/usr/bin/env python3
# Static checks of the kext Info.plist files against their sources.
# <wtl> project: xegfx | author: watchthelight </wtl>
import os, plistlib, re, sys
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
fails = []

def plist(kext, name='Info.plist'):
    with open(os.path.join(ROOT, 'kexts', kext, name), 'rb') as f: return plistlib.load(f)
def source(kext):
    with open(os.path.join(ROOT, 'kexts', kext, 'intelfb.cpp'), encoding='utf-8') as f: return f.read()

# Symbols of a kext that live in a KPI library, by a name the source uses. kmutil refuses a collection when a kext
# uses a symbol from a library it does not declare (tools/kpi_check.py does the same on the binary).
NEEDS = (('thread_call_', 'com.apple.kpi.mach'), ('clock_interval_to_deadline', 'com.apple.kpi.mach'),
         ('mach_absolute_time', 'com.apple.kpi.mach'), ('IODTNVRAM', 'com.apple.kpi.unsupported'))
def check_libs(kext, name='Info.plist'):
    libs, src = plist(kext, name)['OSBundleLibraries'], source(kext)
    for needle, lib in NEEDS:
        if needle in src and lib not in libs:
            fails.append('%s/%s uses %s but does not declare %s' % (kext, name, needle, lib))

for k in ('XeGfxIntelFB', 'NMIntelFB'): check_libs(k)
NEEDS += (('sysctl_register_oid', 'com.apple.kpi.bsd'),)   # only the virtual-panel build has sysctls
check_libs('NMIntelFB', 'Info-virtual.plist')

# A kext that subclasses IONDRVFramebuffer depends on IONDRVSupport, which lives in the system collection. With
# OSBundleRequired set, kmutil may place the kext in the boot collection, where that superclass is missing; the
# kext is installed into the auxiliary collection (build/xeintelfb-pkg), which needs no such key.
for k in ('XeGfxIntelFB', 'NMIntelFB'):
    p = plist(k)
    if 'com.apple.iokit.IONDRVSupport' in p['OSBundleLibraries'] and 'OSBundleRequired' in p:
        fails.append('%s declares OSBundleRequired %s but depends on IONDRVSupport' % (k, p['OSBundleRequired']))

if fails:
    print('\n'.join('FAIL ' + f for f in fails)); sys.exit(1)
print('ok: plists')
