#!/usr/bin/env python3
"""check_triage.py LOG...: PORT_CHECK's logs of one or more runs (PORT_CHECK_LOG), sorted for port/exclude.txt.

A function whose C differs from the original drags its callers along: their memory differs too, through it. So of the
functions a run found (memory or XMTRX differs, with or without a device in the call; the C ended the child with a
fault) only those are printed first that call no other function found, by the original's code (bsr targets and
function addresses in the literal pools): the ones to look at or exclude now. The others follow as "maybe only
through"; after a build without the first ones a new run says which of them remain. Run in the repo.

"FLOATS, LAST PLACES" marks a function whose every logged difference is two floats a few last places apart: where
the SDK's compiler made FIPR, FSRRA or FMAC of the source's sums, the C's sums round differently (doc/DECOMP.md 5.9).
The check finds them like any other difference; what to do with them is the port's decision (port/exclude.txt says)."""
import bisect
import re
import struct
import sys

BASE = int(open('BASE').read().split()[0], 16)
IMG = open('1ST_READ.BIN', 'rb').read()


def main():
    fns = sorted((int(l.split()[1], 16), int(l.split()[2]), l.split()[3]) for l in open('functions.txt') if l.startswith('F '))
    starts = [f[0] for f in fns]
    callees = {}
    for a, size, name in fns:
        for pc in range(a, a + size - 1, 2):
            o = pc - BASE
            if o < 0 or o + 2 > len(IMG):
                break
            op = struct.unpack_from('<H', IMG, o)[0]
            t = None
            if op >> 12 in (0xA, 0xB):
                d = op & 0xFFF
                t = pc + 4 + (d - 0x1000 if d & 0x800 else d) * 2
            elif op >> 12 == 0xD:
                at = (pc & ~3) + 4 + (op & 0xFF) * 4 - BASE
                if 0 <= at <= len(IMG) - 4:
                    t = struct.unpack_from('<I', IMG, at)[0]
                    t = (t & 0x1FFFFFFF) if t >> 24 in (0x0C, 0x8C, 0xAC) else None
            if t is None:
                continue
            i = bisect.bisect_right(starts, t) - 1
            if i >= 0 and fns[i][0] == t and fns[i][2] != name:
                callees.setdefault(name, set()).add(fns[i][2])
    found = {}
    for path in sys.argv[1:]:
        for line in open(path, errors='replace'):
            m = re.match(r'^([0-9A-F]{8}) (\S+?):? (.*)$', line.rstrip('\n'))
            if not m:
                continue
            name, rest = m.group(2), m.group(3)
            f = found.setdefault(name, {'mem': 0, 'hw': 0, 'crash': '', 'first': '', 'pairs': []})
            for a, b in re.findall(r'\b([0-9A-F]{8})(?: \([^)]*\))?, (?:with )?the C ([0-9A-F]{8})', rest):
                if 'returns' not in rest:
                    f['pairs'].append((int(a, 16), int(b, 16)))
            if 'ended the program' in rest:
                f['crash'] = re.sub(r'.*\(exit', '(exit', rest).replace(': interpreted from now on', '')
            elif 'does not return within' in rest or 'returns' in rest:
                continue
            elif 'words of RAM differ' in rest or 'XMTRX' in rest:
                f['hw' if '[hw]' in rest else 'mem'] += 1
                if not f['first']:
                    f['first'] = re.sub(r'^call \d+( \[hw\])?: ', '', rest)[:70]
    found = {n: f for n, f in found.items() if f['mem'] or f['hw'] or f['crash']}
    def last_places(f):
        """every word logged differs like two floats a few last places apart (the same sign and exponent, a real
        exponent): the class of doc/DECOMP.md 5.9, FIPR, FSRRA or FMAC in the original and plain sums in the C"""
        if f['crash'] or not f['pairs']:
            return False
        for a, b in f['pairs']:
            e = (a >> 23) & 0xFF
            if (a ^ b) >> 23 or abs(a - b) > 64 or e < 0x40 or e > 0xC0:
                return False
        return True

    def say(n):
        f = found[n]
        what = ['FLOATS, LAST PLACES'] if last_places(f) else []
        if f['crash']:
            what.append('its C faults ' + f['crash'])
        if f['mem']:
            what.append('memory or XMTRX differs in %d calls' % f['mem'])
        if f['hw']:
            what.append('differs in %d calls with a device in them' % f['hw'])
        return '%-30s # PORT_CHECK: %s%s' % (n, '; '.join(what), ' (%s)' % f['first'] if f['first'] else '')
    first = sorted(n for n in found if not (callees.get(n, set()) & set(found)))
    rest = sorted(set(found) - set(first))
    print('# %d functions found; %d call no other function found:' % (len(found), len(first)))
    for n in first:
        print(say(n))
    print('# maybe only through what they call:')
    for n in rest:
        print('#   %s  <- %s' % (say(n), ', '.join(sorted(callees.get(n, set()) & set(found))[:5])))


if __name__ == '__main__':
    main()
