#!/usr/bin/env python3
# igfx_check must not pass a panel whose trace recorded none of the registers the plan wants (empty diff, all missing),
# and must not fail one that recorded most of them and only lacks an optional register.
# <wtl> project: xegfx | author: watchthelight </wtl>
import os, sys
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
sys.path.insert(0, os.path.join(ROOT, 'tools', 'igfx')); sys.dont_write_bytecode = True
import igfx_check as C
fails = []
if not hasattr(C, 'verdict'): fails.append('no verdict function: a trace with nothing recorded passes')
else:
    if not C.verdict({}, [], 8): fails.append('a full match is refused')
    if C.verdict({'LINK': (1, 2)}, [], 8): fails.append('a mismatch passes')
    if C.verdict({}, ['HTOTAL', 'VTOTAL'], 2): fails.append('nothing recorded, empty diff: passes')
    if C.verdict({}, [], 0): fails.append('a plan with no registers passes')
    if not C.verdict({}, ['BLC_PWM_PCH_CTL2'], 8): fails.append('one optional register not recorded: fails a good trace')
    if C.verdict({'LINK': (1, 2)}, ['BLC_PWM_PCH_CTL2'], 8): fails.append('a mismatch with a missing register passes')
if fails:
    print('\n'.join('FAIL ' + f for f in fails)); sys.exit(1)
print('ok: igfx_check')
