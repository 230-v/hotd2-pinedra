#!/usr/bin/env python3
"""kernel_graph.py TREE: the static calls into the NAOMI library's model kernel (0x0C071000-0x0C07B600): from translated code
(TR_CALL / TR_BRA_OUT with a constant target, TR_CALLD dynamic) and from the C sources (calls by name)."""
import os, re, sys, collections
tree = sys.argv[1]
LO, HI = 0x0C071000, 0x0C07B600
names = {}
for line in open(os.path.join(tree, 'functions.txt')):
    f = line.split()
    if len(f) >= 4 and f[0] == 'F':
        names[int(f[1], 16)] = f[3]
for line in open(os.path.join(tree, 'symbols.txt')):
    f = line.split()
    if len(f) >= 2:
        try:
            a = int(f[0], 16)
        except ValueError:
            continue
        names.setdefault(a, f[1])
byname = {v: k for k, v in names.items()}
def nm(a):
    return names.get(a, 'sub_%08x' % a)
tr = os.path.join(tree, 'build/native/tr')
calls = collections.defaultdict(set)      # callee -> callers
dyn = collections.defaultdict(int)
for fn in sorted(os.listdir(tr)):
    if not re.match(r'tr_\d\d\.c$', fn):
        continue
    cur = None
    for line in open(os.path.join(tr, fn)):
        m = re.match(r'void tr_([0-9a-f]{8})\(void\)', line)
        if m:
            cur = int(m.group(1), 16)
            continue
        for m in re.finditer(r'TR_(CALL|BRA_OUT)\(0x([0-9a-f]{8})u', line):
            t = int(m.group(2), 16)
            if LO <= t < HI or (cur is not None and LO <= cur < HI):
                calls[t].add(('tr', cur, m.group(1)))
        if 'TR_CALLD(' in line and cur is not None and LO <= cur < HI:
            dyn[cur] += 1
src_calls = collections.defaultdict(set)
for d in ('src', 'sdk'):
    for root, _, files in os.walk(os.path.join(tree, d)):
        for fn in files:
            if not fn.endswith('.c'):
                continue
            text = open(os.path.join(root, fn), errors='replace').read()
            for m in re.finditer(r'^\w[\w\s\*]*?\b(\w+)\s*\([^;{}]*\)\s*\{', text, re.M):
                pass
            cur = None
            for line in text.split('\n'):
                m = re.match(r'^(?:static\s+)?[\w\s\*]+?\b(\w+)\s*\([^;]*\)\s*$', line)
                if m and not line.startswith(' '):
                    cur = m.group(1)
                for m in re.finditer(r'\b(\w+)\s*\(', line):
                    a = byname.get(m.group(1))
                    if a is not None and LO <= a < HI and cur and m.group(1) != cur and not line.lstrip().startswith(('int ', 'void ', 'float ', 'extern ')):
                        src_calls[a].add((os.path.relpath(os.path.join(root, fn), tree), cur))
print('# kernel-family functions called from C (by name):')
for a in sorted(src_calls):
    print('%08x %-36s <- %s' % (a, nm(a), ', '.join('%s:%s' % x for x in sorted(src_calls[a]))))
print('# calls between translated functions into or within the family:')
for a in sorted(calls):
    if not (LO <= a < HI):
        continue
    print('%08x %-36s <- %s' % (a, nm(a), ', '.join('%s %s' % (nm(c) if c is not None else '?', k) for _, c, k in sorted(calls[a], key=lambda x: (x[1] or 0)))))
print('# calls out of the family to other functions:')
for a in sorted(calls):
    if LO <= a < HI:
        continue
    print('%08x %-36s <- %s' % (a, nm(a), ', '.join(sorted(set(nm(c) for _, c, k in calls[a])))))
print('# family functions with dynamic calls (jsr @rn):', ', '.join('%s %d' % (nm(a), n) for a, n in sorted(dyn.items())))
