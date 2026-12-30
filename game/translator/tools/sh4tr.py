#!/usr/bin/env python3
"""sh4tr.py: the functions of an SH-4 program as C over the port interpreter's register file (rt/sh4_tr.h).

    sh4tr.py IMAGE BASE FUNCTIONS_TXT OUT_DIR [--units N] [--only NAME|ADDR|@FILE ...] [--shdis DIR] [--entries FILE] [--no-poly]

--no-poly: no function is written once for each pair mode (every fmov then tests the mode when it runs).
--entries FILE: addresses (hex, one a line, # a comment) that are code and that nothing above finds: where a computed
branch lands (`braf` into a table of code the assembly keeps between two functions). Each becomes a function of its own,
and the code between the listed functions around it may be followed. sh4.c writes such a file from a run
(SH4_TR_MISSES=FILE: where translated code handed over to the interpreter).

IMAGE is the program as it lies in RAM from BASE (hex) on; FUNCTIONS_TXT lists `F <address> <size> <name>` (the
decomp's). Every function is read from its entry by following the code (not by its listed size): branches into another
function's middle are followed and that code written again here, branches and calls to another function's entry leave
to that function, a `bsr` to an address that is no listed entry makes that address a function of its own.

Written to OUT_DIR:
    tr_NN.c          the functions, N units (each `void tr_<address>(void)`)
    sh4_tr_gen.h     the range the map covers, the functions' prototypes
    sh4_tr_gen.c     the map (a word an instruction address: the function to enter there, entry, safe point), the
                     functions' table, the check that RAM holds the code that was translated
    tr_list.tsv      what was written: address, name, instructions, labels, what leaves to the interpreter and why

An instruction is written as X(address, word): the interpreter's own statement for it (sh4_core.h sh4_exec_). What
this file writes itself are the transfers of control: bra, bt, bf, bt/s, bf/s, bsr, jsr, bsrf, jmp, braf, rts. sleep
and rte leave to the interpreter. The delay slot is written where the interpreter runs it: after the target and the
condition are taken, before the transfer.

Safe points (interrupts): at a function's entry, at the target of a backward branch, at a jump table's targets and
where a call comes back; the same addresses in every function that holds them, and marked in the map, so the
interpreter can take its own at the same places (sh4_tr_strict)."""
import os
import struct
import sys
import zlib

args = sys.argv[1:]
opts = {'--units': '16', '--shdis': None, '--entries': None, '--tag': '', '--first': '0', '--locals': None}
# --tag T --first N (Virtual-On): one image of several: its names carry T (tr_T_<address>, sh4_tr_map_T ...), its units are
# numbered from N on, and OUT_DIR keeps the other images' files
only = []
pos = []
i = 0
while i < len(args):
    if args[i] in opts:
        opts[args[i]] = args[i + 1]; i += 2
    elif args[i] == '--only':
        i += 1
        while i < len(args) and not args[i].startswith('--'):
            only.append(args[i]); i += 1
    elif args[i] in ('--no-poly', '--keep'):
        i += 1
    else:
        pos.append(args[i]); i += 1
if len(pos) != 4:
    sys.exit(__doc__)
image, base, ftxt, outdir = pos[0], int(pos[1], 16), pos[2], pos[3]
if opts['--shdis']:
    sys.path.insert(0, opts['--shdis'])
try:
    import shdis                                 # the decomp's disassembler: its jump table reader (switch_at), its data words
except ImportError as e_:
    if opts['--shdis']:
        sys.exit('sh4tr.py: --shdis %s: %s' % (opts['--shdis'], e_))
    shdis = None                                 # without it: no jump table is read (those jumps go by the function's labels or
                                                 # leave to the interpreter) and a function's data words are not known
    print('sh4tr.py: no shdis: jump tables and data words are not read', file=sys.stderr)
exe = open(image, 'rb').read()
TAG, FIRST = opts['--tag'] + '_' if opts['--tag'] else '', int(opts['--first'])
SUF = '_' + opts['--tag'] if opts['--tag'] else ''
END = base + len(exe)
MAXI = 40000                                     # instructions a function may reach before the rest is left to the interpreter

names, listed = {}, []
for line in open(ftxt):
    q = line.split()
    if len(q) >= 4 and q[0] == 'F':
        a = int(q[1], 16)
        names[a] = q[3]; listed.append((a, int(q[2])))
listed.sort()
spans = {a: (a, a + s) for a, s in listed}
CODE_END = max(a + s for a, s in listed)
entries = set(names)
listed_entries = set(names)


def word(pc):
    return struct.unpack_from('<H', exe, pc - base)[0]


def s8(x):
    x &= 0xFF
    return x - 0x100 if x & 0x80 else x


def s12(x):
    x &= 0xFFF
    return x - 0x1000 if x & 0x800 else x


def kind(op, pc):
    """(kind, target): how control leaves the instruction. Everything not named here is 'plain' (X)."""
    hi, n, lo8 = op >> 12, (op >> 8) & 15, op & 255
    if op == 0x000B: return 'rts', None
    if op == 0x002B: return 'rte', None
    if op == 0x001B: return 'sleep', None
    if hi == 0xA: return 'bra', pc + 4 + s12(op) * 2
    if hi == 0xB: return 'bsr', pc + 4 + s12(op) * 2
    if hi == 8 and n in (9, 0xB, 0xD, 0xF): return {9: 'bt', 0xB: 'bf', 0xD: 'bts', 0xF: 'bfs'}[n], pc + 4 + s8(lo8) * 2
    if hi == 4 and lo8 == 0x2B: return 'jmp', None
    if hi == 4 and lo8 == 0x0B: return 'jsr', None
    if hi == 0 and lo8 == 0x23: return 'braf', None
    if hi == 0 and lo8 == 0x03: return 'bsrf', None
    return 'plain', None


DELAYED = ('rts', 'bra', 'bsr', 'bts', 'bfs', 'jmp', 'jsr', 'braf', 'bsrf')


import bisect
STARTS = [a for a, s in listed]
_data = {}


def span_at(pc):
    """the listed function whose bytes hold pc: (its entry, its end), or None"""
    k = bisect.bisect_right(STARTS, pc) - 1
    if k < 0:
        return None
    a, s = listed[k]
    return (a, a + s) if a <= pc < a + s else None


def is_data(pc):
    """pc is a word the function around it reads as data (a literal pool's, a jump table's): the decomp's disassembler says"""
    s = span_at(pc)
    if s is None or shdis is None:
        return False
    if s[0] not in _data:
        try:
            _data[s[0]] = shdis.code_and_data(exe, base, s[0], s[1])[1]
        except Exception:
            _data[s[0]] = set()
    return pc in _data[s[0]]


GAPS = []                                        # (from, to): code between two listed functions that --entries names


def in_gap(pc):
    return any(a <= pc < b for a, b in GAPS)


def in_code(pc):
    """an address the translation follows: inside a listed function's bytes and not one of its data words, or between two
    listed functions where --entries says code is"""
    if not (base <= pc < END - 1) or pc & 1:
        return False
    return (span_at(pc) is not None and not is_data(pc)) or in_gap(pc)


extra_entries = []
forced = {}
if opts['--entries']:
    for line in open(opts['--entries']):
        w = line.split('#', 1)[0].split()
        if w:
            a = int(w[0], 16) & 0x1FFFFFFF | (base & 0xE0000000)
            if not (base <= a < END) or a & 1:
                continue
            s_ = span_at(a)
            if s_ is not None and a != s_[0]:
                forced.setdefault(s_[0], []).append(a)      # inside a listed function: one more of its labels
                continue
            extra_entries.append(a)
            if span_at(a) is None:
                k = bisect.bisect_right(STARTS, a) - 1
                lo_ = listed[k][0] + listed[k][1] if k >= 0 else base
                hi_ = listed[k + 1][0] if k + 1 < len(listed) else END
                if (lo_, hi_) not in GAPS:
                    GAPS.append((lo_, hi_))


def tables(pc, entry):
    """the targets of the jump table the braf / jmp at pc goes through, as the decomp's disassembler reads it"""
    if shdis is None:
        return []
    lo, hi = spans.get(entry, (entry, min(entry + 0x4000, END)))
    lo, hi = min(lo, pc), max(hi, pc + 4)
    try:
        sw = shdis.switch_at(exe, base, pc, lo, hi)
    except Exception:
        sw = None
    return sorted(set(sw['targets'])) if sw else []


class Fn:
    pass


def read(entry):
    """the function at entry: the instructions it reaches (insns), those that are a branch's delay slot (slots), its
    labels and what each needs"""
    f = Fn()
    f.entry = entry
    f.insns, f.slots = {}, set()          # pc -> (kind, target)
    f.targets = set()                     # branch targets inside
    f.ck = {entry}                        # safe points this function asks for
    f.resume = set()
    f.calls = set()                       # static call targets
    f.tails = set()                       # branches to other functions' entries
    f.tabs = {}
    f.notes = []
    work = [entry]
    for a in forced.get(entry, []):
        if in_code(a):
            work.append(a); f.targets.add(a)
    while work:
        pc = work.pop()
        if pc in f.insns:
            continue
        if not in_code(pc):
            f.notes.append('%08x is %s: left to the interpreter from there' % (pc, 'data' if base <= pc < END and is_data(pc) else 'outside every listed function'))
            continue
        if len(f.insns) >= MAXI:
            f.notes.append('more than %d instructions: the rest left to the interpreter' % MAXI)
            break
        op = word(pc)
        k, t = kind(op, pc)
        if k in DELAYED:
            if not in_code(pc + 2) or kind(word(pc + 2), pc + 2)[0] != 'plain':
                k, t = 'stub', None           # a branch in a delay slot: the interpreter stops there, and so it is left to it
                f.notes.append('a branch in the delay slot at %08x' % (pc + 2))
        f.insns[pc] = (k, t)
        if k in DELAYED:
            f.slots.add(pc + 2)
        def fall(nxt):
            # the next instruction in line: another listed function's entry is that function's (the code runs on into it)
            if nxt in listed_entries and nxt != entry:
                f.tails.add(nxt)
            else:
                work.append(nxt)
        if k == 'plain':
            fall(pc + 2)
        elif k in ('bt', 'bf', 'bts', 'bfs', 'bra'):
            inside = in_code(t) and (t == entry or t not in entries)
            if inside:
                f.targets.add(t); work.append(t)
                if t <= pc:
                    f.ck.add(t)
            elif in_code(t):
                f.tails.add(t)
            if k in ('bt', 'bf'):
                fall(pc + 2)
            elif k != 'bra':
                fall(pc + 4)
        elif k in ('bsr', 'jsr', 'bsrf'):
            if k == 'bsr' and in_code(t):
                f.calls.add(t)
            f.resume.add(pc + 4); f.ck.add(pc + 4); fall(pc + 4)
        elif k in ('jmp', 'braf'):
            ts = [x for x in tables(pc, entry) if in_code(x)]
            if not ts and k == 'braf' and (op >> 8) & 15 == 0 and pc - 4 >= base:
                # and #n,r0 / shll2 r0 (or shll r0) / braf r0: a table of code behind the branch, n + 1 entries of 4 (or 2) bytes
                p1, p2 = word(pc - 2), word(pc - 4)
                if p1 in (0x4008, 0x4000) and p2 >> 8 == 0xC9:
                    step = 4 if p1 == 0x4008 else 2
                    ts = [pc + 4 + step * j for j in range((p2 & 255) + 1)]
                    ts = ts if all(in_code(x) for x in ts) else []
            f.tabs[pc] = ts
            for x in ts:
                f.targets.add(x); f.ck.add(x); work.append(x)
        elif k == 'sleep':
            f.notes.append('sleep at %08x: the interpreter\'s' % pc)
            f.targets.add(pc + 2); f.ck.add(pc + 2); fall(pc + 2)
        elif k == 'rte':
            f.notes.append('rte at %08x: the interpreter\'s' % pc)
    return f


# every listed function, and the bsr targets that are no listed entry as functions of their own
for a in extra_entries:
    if a not in entries:
        entries.add(a); names[a] = 'sub_%08x' % a
todo = sorted(entries)
if only:
    want = set()
    for o in only:
        for w in (open(o[1:]).read().split() if o.startswith('@') else [o]):
            want.add(w.lower())
    todo = [a for a in todo if names[a].lower() in want or '%08x' % a in want]
fns = {}
called = set()                                   # the targets of bsr: entered by a call
while todo:
    a = todo.pop(0)
    if a in fns:
        continue
    f = read(a)
    fns[a] = f
    called |= f.calls
    for t in sorted(f.calls | f.tails):
        if t not in entries:
            entries.add(t); names[t] = 'sub_%08x' % t
            # (a function read before this was known followed the branch instead; that is as good)
        if t not in fns and not only:
            todo.append(t)
order = sorted(fns)
assert len(order) < 0x1FFF
index = {a: k + 1 for k, a in enumerate(order)}

# the safe points are the same addresses in every function
CK = set()
for f in fns.values():
    CK |= f.ck
covered = set()
for f in fns.values():
    covered |= set(f.insns) | f.slots


def cname(a):
    return 'tr_%s%08x' % (TAG, a)


def written(op):
    """what the instruction writes: (r, fr, xf, scalars). A pair move's registers are counted with the single's (the mode
    may be either). Virtual-On, 2026-12-27: exact, so that a function's exit stores what it changed and no more"""
    hi, n, m, lo4, lo8 = op >> 12, (op >> 8) & 15, (op >> 4) & 15, op & 15, op & 255
    r, fr, xf, sc = set(), set(), set(), set()
    if hi == 0:
        if lo4 in (2, 0xA, 0xC, 0xD, 0xE) or lo8 == 0x29: r = {n}
        if lo4 == 7: sc = {'macl'}
        if lo4 == 0xF: r = {n, m}; sc = {'mach', 'macl'}
        if op == 0x0028: sc = {'mach', 'macl'}
        if op in (0x0048, 0x0058): sc = {'s'}
        if op == 0x0019: sc = {'q', 'mq'}
    elif hi == 2:
        if lo4 in (4, 5, 6, 9, 0xA, 0xB, 0xD): r = {n}
        if lo4 in (0xE, 0xF): sc = {'macl'}
        if lo4 == 7: sc = {'q', 'mq'}
    elif hi == 3:
        if lo4 in (4, 8, 0xA, 0xB, 0xC, 0xE, 0xF): r = {n}
        if lo4 in (5, 0xD): sc = {'mach', 'macl'}
        if lo4 == 4: sc = {'q', 'mq'}
    elif hi == 4:
        if lo4 == 0xF: r = {n, m}; sc = {'mach', 'macl'}
        elif lo4 in (0xC, 0xD): r = {n}
        else:
            if lo8 not in (0x0B, 0x2B, 0x11, 0x15, 0x1B, 0x0A, 0x1A, 0x2A, 0x5A, 0x6A) and lo4 != 0xE: r = {n}
            sc |= {0x0A: {'mach'}, 0x06: {'mach'}, 0x1A: {'macl'}, 0x16: {'macl'}, 0x2A: {'pr'}, 0x26: {'pr'}, 0x5A: {'fpul'}, 0x56: {'fpul'},
                   0x1E: {'gbr'}, 0x17: {'gbr'}, 0x2E: {'vbr'}, 0x27: {'vbr'}, 0x0E: {'s', 'q', 'mq', 'srx'}, 0x07: {'s', 'q', 'mq', 'srx'},
                   0x3E: {'ssr'}, 0x37: {'ssr'}, 0x4E: {'spc'}, 0x47: {'spc'}}.get(lo8, set())
            if lo8 in (0x6A, 0x66): fr = xf = set(range(16)); sc |= {'sz', 'prec', 'frbit', 'fpscr_rest'}
    elif hi in (5, 7, 9, 0xD, 0xE): r = {n}
    elif hi == 6: r = {n} | ({m} if lo4 in (4, 5, 6) else set())
    elif hi == 8:
        if (op >> 8) & 15 in (4, 5): r = {0}
    elif hi == 0xC:
        if (op >> 8) & 15 in (4, 5, 6, 7, 9, 0xA, 0xB): r = {0}
    elif hi == 0xF:
        pair = {n & 14, (n & 14) + 1}
        if lo4 in (0, 1, 2, 3, 0xE): fr = {n}
        elif lo4 in (6, 8, 9, 0xC):
            fr = {n} | (set() if n & 1 else pair); xf = pair if n & 1 else set()
            if lo4 == 9: r = {m}
        elif lo4 == 0xB: r = {n}
        elif lo4 == 0xD:
            if op == 0xF3FD: sc = {'sz'}
            elif op == 0xFBFD: fr = xf = set(range(16)); sc = {'frbit'}
            elif m in (1, 3): sc = {'fpul'}
            elif m == 0xE: fr = {(n >> 2) * 4 + 3}
            elif m == 0xF and n & 1: fr = {(n >> 2) * 4 + j for j in range(4)}
            elif m == 0xF: fr = {n, n + 1}
            else: fr = {n}
    return r, fr, xf, sc


def wset(f):
    """the register file's words the function may write (TR_STORE)"""
    r, fr, xf, sc = set(), set(), set(), {'t'}
    for pc in list(f.insns) + list(f.slots):
        k = f.insns[pc][0] if pc in f.insns else 'plain'
        if k in ('bsr', 'jsr', 'bsrf'):
            sc.add('pr')
        if k == 'plain':
            for a_, b_ in zip((r, fr, xf, sc), written(word(pc))):
                a_ |= b_
    out = ['TR_R(%d)' % x for x in sorted(r)] + ['TR_F(%d)' % x for x in sorted(fr)] + ['TR_XF(%d)' % x for x in sorted(xf)] + ['TR_S(%s)' % x for x in sorted(sc)]
    return '; '.join(out)


POLY = '--no-poly' not in sys.argv
FSCHG = 0xF3FD


def szdep(op):
    """the instruction's text looks at the pair mode (FPSCR.SZ): the fmov forms"""
    return op >> 12 == 0xF and (op & 15) in (6, 7, 8, 9, 0xA, 0xB, 0xC)


def sets_fpscr(op):
    """lds Rn,FPSCR and lds.l @Rn+,FPSCR: the pair mode afterwards is whatever was loaded"""
    return op >> 12 == 4 and (op & 255) in (0x6A, 0x66)


def emit(f):
    """The function's text. A function with instructions that look at the pair mode is written once for each mode (labels
    L_<address>_<mode>): the mode is followed through fschg, so each such instruction is written for the one mode it runs
    in (XS), and wherever the mode is not known from the text (the entry, a label entered from outside, after a call,
    after FPSCR is loaded) the register file says which copy goes on."""
    e = f.entry
    W = 'W_%08x' % e
    ins = f.insns
    poly = POLY and any(szdep(word(p)) for p in list(ins) + list(f.slots))
    labels = {e} | f.targets | f.resume | (CK & set(ins))
    acct = set(labels)
    for pc, (k, t) in ins.items():
        if k in ('bt', 'bf'):
            acct.add(pc + 2)
        elif k in ('bts', 'bfs'):
            acct.add(pc + 4)
        elif k in ('sleep', 'rte', 'stub'):
            acct.add(pc); acct.add(pc + 2)
        if k in DELAYED and (pc + 2) in ins and k in ('bts', 'bfs', 'bsr', 'jsr', 'bsrf'):
            labels.add(pc + 4); acct.add(pc + 4)     # the slot is also an instruction others branch to: step over that copy
        if poly and k == 'plain' and sets_fpscr(word(pc)):
            labels.add(pc + 2); acct.add(pc + 2)
    labels &= set(ins)
    # (but one on an instruction left to the interpreter: the loop would enter there, leave at once with the same pc, and so on for ever)
    enter = sorted(p for p in labels if p == e or ins[p][0] not in ('sleep', 'rte', 'stub'))                # every label can be entered (the map); a safe point is only at those of CK

    def blen(pc):
        n = 0
        while True:
            k = ins[pc][0]
            if k in ('sleep', 'rte', 'stub'):
                return n
            if k == 'plain':
                n += 1; pc += 2
                if pc in acct or pc not in ins:
                    return n
            elif k in ('bt', 'bf'):
                return n + 1
            else:
                return n + 2

    def L(a, m):
        return 'L_%08x' % a if not poly else 'L_%08x_%d' % (a, m)

    def goto(a, m):
        if poly and m == 'dyn':
            return 'if (c.sz) goto %s; else goto %s;' % (L(a, 1), L(a, 0))
        return 'goto %s;' % L(a, m)

    def x(pc, op, cm):
        if poly and szdep(op):
            assert cm in (0, 1), '%08x: the pair mode is not known here' % pc
            return 'XS(0x%08xu, 0x%04x, %d);' % (pc, op, cm)
        return 'X(0x%08xu, 0x%04x);' % (pc, op)

    o = []
    o.append('/* %s at %08X: %d instructions, %d labels%s */' % (names.get(e, '?'), e, len(ins), len(labels), ', once for each pair mode' if poly else ''))
    o.append('#define %s %s' % (W, wset(f)))
    o.append('void %s(void)\n{' % cname(e))
    o.append('    TR_FRAME;')
    o.append('    if (__builtin_expect(sh4c.pc != 0x%08xu, 0)) goto tr_dispatch;' % e)
    if e in listed_entries or e in called:
        o.append('    TR_ENTRY_CHECK(0x%08xu);' % e)
    # (an entry of --entries is where a jump lands: no call, so nothing says where it returns; the check is for calls)
    o.append('    TR_LOAD;')
    pcs = sorted(ins)
    if poly:
        o.append('    ' + goto(e, 'dyn'))
    elif pcs[0] != e:
        o.append('    ' + goto(e, None))
    for m in ((0, 1) if poly else (None,)):
        cm, prev_fall = m, None
        for idx, pc in enumerate(pcs):
            k, t = ins[pc]
            op = word(pc)
            if pc in labels:
                if poly and prev_fall == pc and cm != m:
                    o.append('    ' + goto(pc, cm))      # the text above runs on in the other mode: its copy of what follows
                o.append('%s:%s' % (L(pc, m), (' TR_CK(0x%08xu, %s);' % (pc, W)) if pc in CK else ' ;'))
                cm = m
            if pc in acct or idx == 0:
                n = blen(pc)
                if n:
                    o.append('    TR_BLOCK(%d);' % n)
            delayed = k in DELAYED
            sop = word(pc + 2) if delayed else None
            slot = x(pc + 2, sop, cm) if delayed else ''
            cms = cm                                 # the mode after the delay slot
            if delayed and poly:
                if sop == FSCHG:
                    cms = cm ^ 1
                elif sets_fpscr(sop):
                    cms = 'dyn'
            fall, fmode = None, cm                   # where the text below must be when this falls through, and in which mode
            if k == 'plain':
                o.append('    ' + x(pc, op, cm))
                fall = pc + 2
                if poly and op == FSCHG:
                    fmode = cm ^ 1
                elif poly and sets_fpscr(op):
                    fmode = 'dyn'
            elif k in ('sleep', 'rte', 'stub'):
                o.append('    TR_LEAVE(0x%08xu, %s);' % (pc, W))
            elif k in ('bt', 'bf', 'bts', 'bfs', 'bra'):
                inside = t in ins and (t == e or t not in entries or t in f.targets)
                if inside:
                    go = goto(t, cm if k in ('bt', 'bf') else cms)
                elif t in fns:
                    go = 'TR_BRA_OUT(0x%08xu, %s, %s);' % (t, cname(t), W)
                else:
                    go = 'TR_LEAVE(0x%08xu, %s);' % (t, W)
                if k == 'bra':
                    o.append('    { %s %s }' % (slot, go))
                elif k in ('bt', 'bf'):
                    o.append('    if (c.t == %du) { %s }' % (1 if k == 'bt' else 0, go))
                    fall = pc + 2
                else:
                    o.append('    { u32 k_ = c.t == %du; %s if (k_) { %s } }' % (1 if k == 'bts' else 0, slot, go))
                    fall, fmode = pc + 4, cms
            elif k == 'bsr':
                call = ('TR_CALL(0x%08xu, %s, 0x%08xu, %s);' % (t, cname(t), pc + 4, W)) if t in fns else ('TR_CALLD(0x%08xu, 0x%08xu, %s);' % (t, pc + 4, W))
                o.append('    { c.pr = 0x%08xu; %s %s }' % (pc + 4, slot, call))
                fall, fmode = pc + 4, 'dyn'
            elif k in ('jsr', 'bsrf'):
                tv = 'c.r[%d]' % ((op >> 8) & 15) if k == 'jsr' else '0x%08xu + c.r[%d]' % (pc + 4, (op >> 8) & 15)
                o.append('    { u32 j_ = %s; c.pr = 0x%08xu; %s TR_CALLD(j_, 0x%08xu, %s); }' % (tv, pc + 4, slot, pc + 4, W))
                fall, fmode = pc + 4, 'dyn'
            elif k in ('jmp', 'braf'):
                tv = 'c.r[%d]' % ((op >> 8) & 15) if k == 'jmp' else '0x%08xu + c.r[%d]' % (pc + 4, (op >> 8) & 15)
                o.append('    { u32 j_ = %s; %s TR_JMPD(j_, 0x%08xu, %s); }' % (tv, slot, pc + 4, W))
            elif k == 'rts':
                o.append('    { u32 j_ = c.pr; %s TR_RTS(j_, %s); }' % (slot, W))
            prev_fall = None
            if fall is not None:
                nxt = pcs[idx + 1] if idx + 1 < len(pcs) else None
                if fall not in ins:
                    o.append(('    TR_BRA_OUT(0x%08xu, %s, %s);' % (fall, cname(fall), W)) if fall in fns else ('    TR_LEAVE(0x%08xu, %s);' % (fall, W)))
                elif poly and fmode == 'dyn':
                    assert fall in labels, '%08x: the mode is the register file\'s at %08x, which has no label' % (pc, fall)
                    o.append('    ' + goto(fall, 'dyn'))
                elif nxt != fall:
                    assert fall in labels, '%08x: the text falls to %08x, which has no label' % (pc, fall)
                    o.append('    ' + goto(fall, fmode))
                else:
                    cm, prev_fall = (fmode if poly else None), fall
    o.append('tr_dispatch:')
    o.append('    TR_LOAD;')
    o.append('    switch (sh4c.pc) {')
    for a_ in enter:
        o.append('    case 0x%08xu: %s' % (a_, goto(a_, 'dyn') if poly else goto(a_, None)))
    o.append('    default: break;\n    }')
    o.append('    TR_DISPATCH_OUT;')
    o.append('}')
    f.labels, f.enter, f.poly = labels, enter, poly
    return '\n'.join(o) + '\n'


os.makedirs(outdir, exist_ok=True)
LOST = 'void sh4_tr_lost(u32 pc) { printf("  sh4_tr: entered at %08X, where no translated code is\\n", pc); abort(); }\n'
units = max(1, int(opts['--units']))
texts = {a: emit(fns[a]) for a in order}
# units of about the same size, the functions in address order
total = sum(len(fns[a].insns) for a in order)
per = total / units + 1
cur, acc, files = [], 0, []
for a in order:
    cur.append(a); acc += len(fns[a].insns)
    if acc >= per:
        files.append(cur); cur, acc = [], 0
if cur:
    files.append(cur)
# --locals LO-HI (Virtual-On): the functions of these addresses in units of their own (three), with the registers in locals
hot = set()
if opts['--locals']:
    a_, b_ = (int(x_, 16) for x_ in opts['--locals'].split('-'))
    hot = {a for a in order if a_ <= a < b_}
    files = [g for g in ([a for a in g if a not in hot] for g in files) if g]
    h_ = sorted(hot)
    files += [h_[k::6] for k in range(6)]
for old in os.listdir(outdir):
    if '--keep' not in sys.argv and not TAG and old.startswith('tr_') and old.endswith('.c'):
        os.remove(os.path.join(outdir, old))
for k, group in enumerate(files):
    with open(os.path.join(outdir, 'tr_%02d.c' % (FIRST + k)), 'w') as fh:
        fh.write('/* made by sh4tr.py: %d functions translated from %s. Not written by hand. */\n%s#include "sh4_tr.h"\n\n' % (len(group), os.path.basename(image), '#define SH4_TR_LOCALS 1\n#define SH4_ASM_MEM 1\n' if group[0] in hot else ''))
        for a in group:
            fh.write(texts[a] + '\n')

lo = min(covered) & ~0xFFF
hi = (max(covered) + 0x1000) & ~0xFFF
n = (hi - lo) // 2
m = [0x4000] * n
owner = {}


def prio(a, pc):
    if pc == a:
        return 2
    s = spans.get(a)
    return 1 if s is not None and s[0] <= pc < s[1] else 0


for a in order:
    for pc in fns[a].enter:
        p = prio(a, pc)
        if pc not in owner or p > owner[pc][1]:
            owner[pc] = (a, p)
for pc in covered:
    m[(pc - lo) // 2] = 0
for pc, (a, _) in owner.items():
    m[(pc - lo) // 2] = index[a] | (0x4000 if pc in CK else 0) | (0x8000 if pc == a else 0)
# the instruction words that were translated, as runs of addresses: what RAM must still hold when the translation is used
# (the program keeps variables between its functions' code, which change; those are read where they lie)
runs = []
for pc in sorted(covered):
    if runs and runs[-1][1] == pc:
        runs[-1][1] = pc + 2
    else:
        runs.append([pc, pc + 2])
crc = 0
for a, b in runs:
    crc = zlib.crc32(exe[a - base:b - base], crc)
crc &= 0xFFFFFFFF
with open(os.path.join(outdir, 'tr_code%s.tsv' % SUF), 'w') as fh:
    fh.write('# the translated instructions: from, to (not included)\n')
    for a, b in runs:
        fh.write('%08x\t%08x\n' % (a, b))
with open(os.path.join(outdir, 'sh4_tr_gen%s.h' % SUF), 'w') as fh:
    fh.write('/* made by sh4tr.py. Not written by hand. */\n#define SH4_TR_LO%s 0x%08xu\n#define SH4_TR_N%s %du\n#define SH4_TR_COUNT%s %d\n' % (SUF, lo, SUF, n, SUF, len(order)))
    for a in order:
        fh.write('void %s(void);\n' % cname(a))
with open(os.path.join(outdir, 'sh4_tr_gen%s.c' % SUF), 'w') as fh:
    fh.write('/* made by sh4tr.py. Not written by hand. */\n#include "sh4_tr.h"\n#include <stdio.h>\n\n')
    fh.write('const sh4_tr_fn sh4_tr_fns%s[SH4_TR_COUNT%s + 1] = {\n    0,\n' % (SUF, SUF))
    for a in order:
        fh.write('    %s,\n' % cname(a))
    fh.write('};\n\nconst uint16_t sh4_tr_map%s[SH4_TR_N%s] = {\n' % (SUF, SUF))
    for k in range(0, n, 16):
        fh.write('    ' + ','.join('0x%04x' % v for v in m[k:k + 16]) + ',\n')
    fh.write('};\n\n')
    fh.write('/* the translated instruction words, as runs of addresses (from, to) */\nstatic const uint32_t tr_runs[][2] = {\n')
    for a, b in runs:
        fh.write('    {0x%08xu, 0x%08xu},\n' % (a, b))
    fh.write('};\n')
    fh.write('''/* the code in RAM is the code that was translated: the checksum of those words */
int sh4_tr_verify%s(void)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (unsigned r = 0; r < sizeof tr_runs / sizeof tr_runs[0]; r++) {
        const unsigned char *p = (const unsigned char *)(uintptr_t)PORT_CANON(tr_runs[r][0]);
        for (uint32_t i = 0; i < tr_runs[r][1] - tr_runs[r][0]; i++) {
            crc ^= p[i];
            for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return (crc ^ 0xFFFFFFFFu) == 0x%08xu;
}
''' % (SUF, crc) + ('' if TAG else LOST))
with open(os.path.join(outdir, 'tr_insns%s.tsv' % SUF), 'w') as fh:
    fh.write('# a function\'s entry, then the addresses of its instructions (those of delay slots too)\n')
    for a in order:
        fh.write('%08x\t%s\n' % (a, ' '.join('%08x' % p for p in sorted(set(fns[a].insns) | fns[a].slots))))
with open(os.path.join(outdir, 'tr_list%s.tsv' % SUF), 'w') as fh:
    fh.write('# address\tname\tinstructions\tlabels\tsafe points\tlisted\tleaves to the interpreter\n')
    for a in order:
        f = fns[a]
        dyn = sum(1 for k, t in f.insns.values() if k in ('jmp', 'braf'))
        tab = sum(1 for p, ts in f.tabs.items() if ts)
        notes = list(f.notes)
        if dyn - tab:
            notes.append('%d jmp/braf with no table read (a return through a register, a call through a pointer, or a table the reader does not know)' % (dyn - tab))
        fh.write('%08x\t%s\t%d\t%d\t%d\t%s\t%s\n' % (a, names.get(a, '?'), len(f.insns) + len(f.slots - set(f.insns)), len(f.labels), len(f.enter), 'yes' if a in spans else 'no', '; '.join(notes)))
print('%d functions (%d listed, %d more from calls and branches; %d written once for each pair mode), %d instructions, %d safe points, %d units; the map covers %08X-%08X'
      % (len(order), len([a for a in order if a in spans]), len([a for a in order if a not in spans]), len([a for a in order if fns[a].poly]), len(covered), len(CK), len(files), lo, hi))
