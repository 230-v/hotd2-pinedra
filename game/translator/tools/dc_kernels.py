#!/usr/bin/env python3
"""dc_kernels.py ARCADE_DIR DC_DIR SHDIS_DIR ADDR|NAME ...: is an arcade function the same code as a function of the Dreamcast
decomp? For each arcade function named: the Dreamcast function whose code is most like it, by the instruction words control
flow reaches (the decomp's disassembler), each with the fields masked that depend on where the code sits: the displacement of
a pc-relative load, of mova and of every branch. The ratio is difflib's: 1.0 is the same instructions in the same order.
Both folders hold 1ST_READ.BIN, BASE and functions.txt. Prints: arcade address, name, instructions; the best Dreamcast
function, its instructions, the ratio; the next best."""
import difflib
import struct
import sys

adir, ddir, sdir = sys.argv[1:4]
sys.path.insert(0, sdir)
import shdis


def load(d):
    exe = open(d + '/1ST_READ.BIN', 'rb').read()
    base = int(open(d + '/BASE').read().strip(), 16)
    fns = []
    for l in open(d + '/functions.txt'):
        q = l.split()
        if len(q) >= 4 and q[0] == 'F':
            fns.append((int(q[1], 16), int(q[2]), q[3]))
    return exe, base, fns


def mask(w):
    hi = w >> 12
    if hi in (0x9, 0xD): return w & 0xFF00           # mov.w / mov.l @(disp,PC)
    if hi in (0xA, 0xB): return w & 0xF000           # bra, bsr
    if (w & 0xFF00) in (0x8900, 0x8B00, 0x8D00, 0x8F00, 0xC700): return w & 0xFF00    # bt, bf, bt/s, bf/s, mova
    return w


def words(exe, base, a, s):
    try:
        pcs = sorted(shdis.reachable(exe, base, a, a + s))
    except Exception:
        pcs = list(range(a, a + s, 2))
    return [mask(struct.unpack_from('<H', exe, pc - base)[0]) for pc in pcs if base <= pc < base + len(exe) - 1]


aexe, abase, afns = load(adir)
dexe, dbase, dfns = load(ddir)
dw = [(n, a, words(dexe, dbase, a, s)) for a, s, n in dfns if s >= 8]
want = [w.lower() for w in sys.argv[4:]]
for a, s, n in afns:
    if '%08x' % a not in want and n.lower() not in want:
        continue
    w = words(aexe, abase, a, s)
    sm = difflib.SequenceMatcher(None, autojunk=False)
    sm.set_seq2(w)
    best = []
    for dn, da, x in dw:
        if not x or len(x) > 4 * len(w) + 8 or len(w) > 4 * len(x) + 8:
            continue
        sm.set_seq1(x)
        if sm.real_quick_ratio() < 0.5 or sm.quick_ratio() < 0.5:
            continue
        best.append((sm.ratio(), dn, da, len(x)))
    best.sort(reverse=True)
    b = best[:2]
    print('%08x %-22s %4d instructions: %s' % (a, n, len(w), '; '.join('%s (%08x, %d instructions) %.2f' % (x[1], x[2], x[3], x[0]) for x in b) if b else 'nothing like it (under 0.5)'))
