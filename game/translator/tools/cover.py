#!/usr/bin/env python3
"""cover.py TR_INSNS.tsv COVER_FILE ADDR ...: how much of each routine's code a set of interpreted runs ran.
COVER_FILE: the addresses a9bench2 (built with -DSH4_COVER) wrote with -C, of all the runs together. For each routine:
its instructions (sh4tr.py's tr_insns.tsv: those of delay slots too), how many of them ran, and the addresses that did not."""
import sys
ins = {}
for l in open(sys.argv[1]):
    q = l.split()
    if q and not l.startswith('#'):
        ins[q[0]] = set(q[1:])
ran = set(l.strip() for l in open(sys.argv[2]) if l.strip())
for a in sys.argv[3:]:
    s = ins.get(a.lower())
    if not s:
        print('%s: not a translated function' % a); continue
    hit = s & ran
    miss = sorted(s - ran)
    runs, cur = [], None
    for m in miss:                       # the instructions not run, as runs of addresses
        v = int(m, 16)
        if cur and v == cur[1] + 2:
            cur[1] = v
        else:
            cur = [v, v]; runs.append(cur)
    print('%s: %d of %d instructions ran (%.0f %%)%s' % (a, len(hit), len(s), 100.0 * len(hit) / len(s),
          '; not run: ' + ', '.join('%08x-%08x' % (x, y) if x != y else '%08x' % x for x, y in runs[:12]) + (' ...' if len(runs) > 12 else '') if miss else ''))
