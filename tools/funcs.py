#!/usr/bin/env python3
"""funcs.py IMAGE BASE OUT [--seeds FILE...] [--seed ADDR...] [--prof FILE...]: the functions of a compiled SH-4 image, found by following its code.
Seeds: the given addresses, addresses a profile saw run right after a call; then calls' targets, constants that lie where code
decodes as a whole function, and what stands behind each function's end. Written as functions.txt (F address size name)."""
import argparse, bisect, os, struct, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../ref/crazy-taxi-naomi/tools/sim'))
import shdis
ap = argparse.ArgumentParser()
ap.add_argument('image'); ap.add_argument('base'); ap.add_argument('out')
ap.add_argument('--seed', nargs='*', default=[]); ap.add_argument('--prof', nargs='*', default=[])
ap.add_argument('--no-gaps', action='store_true')
a = ap.parse_args()
exe = open(a.image, 'rb').read(); base = int(a.base, 16); end = base + (len(exe) & ~3)
W = struct.unpack('<%dH' % (len(exe) // 2), exe[:len(exe) & ~1])
w = lambda p: W[(p - base) >> 1]
FLOW = {'braf', 'jmp', 'rts', 'rte', 'bra'}
cache = {}
def dec(p):
    if p not in cache:
        cache[p] = shdis.decode(w(p), p)
    return cache[p]
def walk(start):
    """(reached, data, calls, pool longs, why it is no code or None)"""
    reach, data, calls, pools, work, seen = set(), {}, set(), set(), [start], set()
    while work:
        pc = work.pop()
        while pc not in seen:
            if not base <= pc < end - 1: return None, 0, 0, 0, 'leaves the image'
            seen.add(pc)
            t, pool, size, tgt = dec(pc)
            if t.startswith('.word') or w(pc) == 0 or t.startswith('trapa'): return None, 0, 0, 0, 'no instruction at %x' % pc
            reach.add(pc)
            op = t.split()[0]
            if pool is not None:
                if pool + size > end: return None, 0, 0, 0, 'pool outside'
                data[pool] = size
                if size == 4: pools.add(struct.unpack_from('<I', exe, pool - base)[0])
            delay = op in ('bra', 'bsr', 'bt/s', 'bf/s', 'jsr', 'jmp', 'rts', 'rte', 'braf', 'bsrf')
            if delay:
                if pc + 2 >= end: return None, 0, 0, 0, 'end'
                t2, p2, s2, _ = dec(pc + 2)
                if t2.startswith('.word') or t2.split()[0] in ('bra', 'bsr', 'bt/s', 'bf/s', 'jsr', 'jmp', 'rts', 'rte', 'braf', 'bsrf', 'bt', 'bf'):
                    return None, 0, 0, 0, 'delay slot at %x' % pc
                reach.add(pc + 2)
                if p2 is not None:
                    data[p2] = s2
                    if s2 == 4 and p2 + 4 <= end: pools.add(struct.unpack_from('<I', exe, p2 - base)[0])
            if op in ('jmp', 'braf'):
                sw = shdis.switch_at(exe, base, pc, max(base, start), min(end, start + 0x8000))
                if sw:
                    work += sw['targets']
                    for e in range(sw['table'], sw['end'], sw['width']): data[e] = sw['width']
            if op == 'bsr': calls.add(tgt)
            elif op in ('bt', 'bf', 'bt/s', 'bf/s', 'bra'): work.append(tgt)
            if op in FLOW: break
            pc += 4 if delay else 2
    bad = [d for d in data if any(d + k in reach for k in range(0, data[d], 2))]
    if bad: return None, 0, 0, 0, 'data in code'
    return reach, data, calls, pools, None
funcs, covered = {}, {}            # start -> (reach, data)   ;  address -> owner
queue = [(int(x, 16), 'seed') for x in a.seed]; guesses = []
runs = set()
for f in a.prof:
    for l in open(f):
        p = int(l.split()[0], 16) & 0x1FFFFFFF | base & 0xE0000000
        if base <= p < end: runs.add(p)
why = {}
def add(p, how):
    if p in funcs or not base <= p < end or p & 1: return False
    if how == 'constant' and p in covered: return False
    r = walk(p)
    if r[4]: return False
    if how in ('constant', 'gap'):                              # a guess: must look like a whole function
        if len(r[0]) < 2: return False
        if not any(dec(q)[0].split()[0] in ('rts', 'rte', 'jmp', 'bra', 'braf') for q in r[0]): return False
        if any(q in covered and covered[q][1] == 'data' for q in r[0]): return False
    funcs[p] = r; why[p] = how
    for q in r[0]: covered.setdefault(q, (p, 'code'))
    for d, z in r[1].items():
        for k in range(0, z, 2): covered[d + k] = (p, 'data')
    for t in r[2]: queue.append((t, 'call'))
    for v in r[3]:
        v = v & 0x1FFFFFFF | base & 0xE0000000 if v >> 29 in (0, 4, 5) else 0       # (2026-12-29: without the base's own top bits none was ever followed at 8C......)
        if base <= v < end and not v & 1: guesses.append((v, 'constant'))
    return True
def drain():
    while queue or guesses:                                      # the certain ones first: a constant may point into a function not yet walked, and would cut it in two
        p, h = (queue or guesses).pop(); add(p, h)
drain()
while True:
    n = len(funcs)
    for p in sorted(runs):                                       # code a run executed and nothing found: a block of it starts here
        if p not in covered and (p - 2 not in runs or p - 2 in covered): add(p, 'ran'); drain()
    if not a.no_gaps:
        for s in sorted(funcs):
            r = funcs[s]
            e = max(max(r[0]) + 2, max((d + z for d, z in r[1].items()), default=0))
            for _ in range(8):                                   # padding (0000, 0009) behind the function
                if e < end - 1 and e not in covered and w(e) in (0, 9): e += 2
            if e < end - 1 and e not in covered: add(e, 'gap'); drain()
    # tables of pointers in the data
    if len(funcs) == n:
        for i in range(0, len(exe) - 3, 4):
            v = struct.unpack_from('<I', exe, i)[0]
            if v >> 29 in (0, 4, 5) and base <= (v & 0x1FFFFFFF | base & 0xE0000000) < end and not v & 1 and base + i not in covered:
                v = v & 0x1FFFFFFF | base & 0xE0000000
                if v not in covered and v not in funcs: 
                    # weak evidence: the function must begin as compiled ones do or stand right behind known code
                    if (w(v) & 0xFF0F) == 0x2F06 or w(v) == 0x4F22 or any(v - k in covered for k in (2, 4, 6)): add(v, 'constant')
        drain()
    if len(funcs) == n: break
st = sorted(funcs)
with open(a.out, 'w') as f:
    for i, s in enumerate(st):
        r = funcs[s]
        # contiguous part from the entry on: up to the next function, or the last byte it uses before it
        nx = st[i + 1] if i + 1 < len(st) else end
        e = max([q + 2 for q in r[0] if s <= q < nx] + [d + z for d, z in r[1].items() if s <= d < nx])
        f.write('F %08x %d f_%08x\n' % (s, min(e, nx) - s, s))
code = sum(1 for v in covered.values() if v[1] == 'code')
from collections import Counter
miss = runs - {q for q, v in covered.items() if v[1] == 'code'}
print(os.path.basename(a.image), len(st), 'functions', dict(Counter(why.values())), 'code %d KB of %d' % (code // 512, len(exe) >> 10),
      'span %08x-%08x' % (st[0], st[-1]) if st else '', 'ran %d addresses, %d not in code' % (len(runs), len(miss)), ' '.join('%x(%s)' % (x, walk(x)[4]) for x in sorted(miss) if x - 2 not in miss)[:900])
