#!/usr/bin/env python3
"""tadump_cmp.py DIR_A DIR_B: the tadump_N.bin files (PND_TADUMP, pvr.c) both folders have, compared: the TA bytes, the
registers, the texture memory. Two runs of the same build and input give the same frames (checked on the attract mode),
so a change that must not alter the output is compared frame by frame this way."""
import os, struct, sys
a, b = sys.argv[1], sys.argv[2]
names = sorted(set(os.listdir(a)) & set(os.listdir(b)), key=lambda n: (len(n), n))
for n in names:
    if not n.startswith('tadump_'):
        continue
    da, db = open(os.path.join(a, n), 'rb').read(), open(os.path.join(b, n), 'rb').read()
    ha, hb = struct.unpack('<8I', da[:32]), struct.unpack('<8I', db[:32])
    ta_a, ta_b = da[32:32 + ha[3]], db[32:32 + hb[3]]
    rest_a, rest_b = da[32 + ha[3]:], db[32 + hb[3]:]
    regs_same = rest_a[:0x2000] == rest_b[:0x2000]
    vram_same = rest_a[0x2000:] == rest_b[0x2000:]
    if ta_a == ta_b:
        ta = 'TA the same (%d bytes)' % len(ta_a)
    else:
        k = next((i for i in range(min(len(ta_a), len(ta_b))) if ta_a[i] != ta_b[i]), min(len(ta_a), len(ta_b)))
        ta = 'TA DIFFERENT (%d / %d bytes, first at %d: block %d)' % (len(ta_a), len(ta_b), k, k // 32)
    print('%s: %s; registers %s; texture memory %s' % (n, ta, 'same' if regs_same else 'differ', 'same' if vram_same else 'differ'))
