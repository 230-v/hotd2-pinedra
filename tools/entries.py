#!/usr/bin/env python3
"""entries.py [--dc|--day] MISSES...: the addresses a run handed over at (SH4_TR_MISSES, with the block), added to tr/<image>.ent for sh4tr.py --entries"""
import os, sys
T = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../tr')
DC = '--dc' in sys.argv      # the Dreamcast version's: hotd/tr
if DC: sys.argv.remove('--dc'); T = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../hotd/tr')
HOTD = '--hotd' in sys.argv      # The House of the Dead 2's: hotd/tr
if HOTD: sys.argv.remove('--hotd'); T = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../hotd/tr')
new = {}
for f in sys.argv[1:]:
    for l in open(f):
        p = l.split('#')[0].split()
        if len(p) < 2: continue
        a = int(p[0], 16); b = p[2] if len(p) > 2 else '-'
        if a & 1: continue
        if HOTD and b != "translated":
            if 0x0C010000 <= a < 0x0C0D64EC: new.setdefault('res', set()).add(a)
            elif a >= 0x0C42E180 and b != '-': new.setdefault(b, set()).add(a)
        elif DC:
            if 0x8C010000 <= a < 0x8C19E000: new.setdefault('res', set()).add(a)
            elif a >= 0x8C270000 and b != '-': new.setdefault(b, set()).add(a)
        elif 0x0C020000 <= a < 0x0C070000: new.setdefault('res', set()).add(a)
        elif a >= 0x0C220000 and b != '-': new.setdefault(b, set()).add(a)
for im, s in new.items():
    p = '%s/%s.ent' % (T, im); old = {int(l.split()[0], 16) for l in open(p)} if os.path.exists(p) else set()
    open(p, 'w').write(''.join('%08x\n' % x for x in sorted(old | s))); print(im, len(old), '->', len(old | s))
