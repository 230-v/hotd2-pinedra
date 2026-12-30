#!/usr/bin/env python3
"""profmap.py PROGRAM < a9bench2's output with A9B_PROF=1: the samples by function (nm)."""
import bisect, collections, subprocess, sys
syms = []
for l in subprocess.run(['nm', '-n', sys.argv[1]], capture_output=True, text=True).stdout.splitlines():
    q = l.split()
    if len(q) == 3 and q[1] in 'tTwW':
        syms.append((int(q[0], 16), q[2]))
syms.sort(); ad = [s[0] for s in syms]
c = collections.Counter(); tot = 0
for l in sys.stdin:
    q = l.split()
    if len(q) == 2 and len(q[0]) == 8:
        try: a = int(q[0], 16)
        except ValueError: continue
        k = bisect.bisect_right(ad, a) - 1
        c[syms[k][1] if k >= 0 else '?'] += int(q[1]); tot += int(q[1])
    elif 'samples' in l:
        print(l.strip())
for n, v in c.most_common(14):
    print('  %-28s %6d' % (n, v))
