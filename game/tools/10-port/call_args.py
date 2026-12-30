#!/usr/bin/env python3
"""call_args.py [--write]: the arguments the generated C leaves out of a call, read from the original's code.

The generator writes some calls with fewer arguments than the callee's C uses (tools/10-port/call_conv.py --static
lists the callers). For each such call this follows the caller's original code from its entry to every call of that
callee and says what each missing argument register holds there:

  entry rN   the value register rN (or frN) had at the caller's entry, never changed on any path (or copied from a
             register that held it): the caller hands its own argument on. If the caller's C has that parameter and
             never assigns it, the call can pass it.
  const V    a constant the caller loaded (mov #imm, a literal): the call can pass it.
  other      a value the caller computed: the generator dropped a real argument. Not fixed here.
  left       what an earlier call left in the register (the caller wrote nothing to it since): no argument. The
             original passes whatever is there; the C's call gets a zero, so that it is the same value every time
             (the host's registers may hold anything there, a NaN among the floats).

Where a call's missing arguments are `entry` or `const` (with `left` ones between them), and all the caller's calls
of that callee agree, the line is a fix: port/call-args.txt takes it (--write), tools/10-port/native_build.py adds
the arguments to the caller's calls when it compiles the file (and gives the caller's file the callee's own
prototype). call_conv.py --static puts a caller into port/exclude-args.txt only for an `other`, a stack argument or
a call the scan could not follow.
Run in the repo after a build; PORT_CHECK is the judge of what this writes."""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import call_conv as cc  # noqa: E402

FR, BASE, IMG = cc.FR, cc.BASE, cc.IMG
REGS = list(range(16)) + [FR + i for i in range(16)]


def lit32(pc, op):
    at = (pc & ~3) + 4 + (op & 0xFF) * 4 - BASE
    return struct.unpack_from('<I', IMG, at)[0] if 0 <= at <= len(IMG) - 4 else None


def lit16(pc, op):
    at = pc + 4 + (op & 0xFF) * 2 - BASE
    if not 0 <= at <= len(IMG) - 2:
        return None
    v = struct.unpack_from('<h', IMG, at)[0]
    return v & 0xFFFFFFFF


def transfer(st, pc, op):
    """the registers' values after one instruction that is no branch"""
    hi, n, m, lo4 = op >> 12, (op >> 8) & 15, (op >> 4) & 15, op & 15
    new = dict(st)
    if hi == 0xE:
        v = op & 0xFF
        new[n] = ('C', (v - 256 if v & 0x80 else v) & 0xFFFFFFFF)
    elif hi == 0xD:
        v = lit32(pc, op)
        new[n] = ('C', v) if v is not None else ('O',)
    elif hi == 0x9:
        v = lit16(pc, op)
        new[n] = ('C', v) if v is not None else ('O',)
    elif hi == 6 and lo4 == 3:                           # mov rm,rn (a call's result moved on is a value, not a leftover)
        new[n] = st[m] if st[m][0] != 'R' else ('O',)
    elif hi == 0xF and lo4 == 0xC:
        new[FR + n] = st[FR + m] if st[FR + m][0] != 'R' else ('O',)
    elif hi == 7 and st[n][0] == 'C':
        v = op & 0xFF
        new[n] = ('C', (st[n][1] + (v - 256 if v & 0x80 else v)) & 0xFFFFFFFF)
    else:
        for r in cc.use_def(op)[1]:
            if r in new:
                new[r] = ('O',)
    return new


def join(a, b):
    return {r: a[r] if a[r] == b[r] else ('O',) for r in a}


def flow(entry, size, fn_starts):
    """{call instruction's address: (target or None, the registers at the callee's entry, a tail jump or not)} of a
    function, and whether every path could be followed (no jump through a table)"""
    end = entry + size
    states = {entry: {r: ('E', r) for r in REGS}}
    work, calls, whole = [entry], {}, True

    def put(pc, st):
        if not entry <= pc < end:
            return
        if pc not in states:
            states[pc] = st
            work.append(pc)
        else:
            j = join(states[pc], st)
            if j != states[pc]:
                states[pc] = j
                work.append(pc)

    def left(st):
        new = dict(st)
        for r in list(range(8)) + [FR + i for i in range(12)]:
            new[r] = ('R',)
        return new

    while work:
        pc = work.pop()
        st = states[pc]
        op = cc.op_at(pc)
        if op is None:
            whole = False
            continue
        hi, n, lo8 = op >> 12, (op >> 8) & 15, op & 255
        slot = cc.op_at(pc + 2)
        if hi in (0xA, 0xB):                             # bra, bsr
            t = pc + 4 + cc.s12(op) * 2
            st2 = transfer(st, pc + 2, slot)
            if hi == 0xB:
                calls[pc] = join(calls[pc], st2) if pc in calls else st2
                calls[('t', pc)] = t
                put(pc + 4, left(st2))
            elif entry <= t < end:
                put(t, st2)
            elif t in fn_starts:                         # a branch to another function: a call that does not come back
                calls[pc] = join(calls[pc], st2) if pc in calls else st2
                calls[('t', pc)] = t
        elif hi == 4 and lo8 in (0x0B, 0x2B):            # jsr @rn, jmp @rn
            tgt = st[n][1] & 0x1FFFFFFF if st[n][0] == 'C' else None
            st2 = transfer(st, pc + 2, slot)
            if lo8 == 0x0B:
                calls[pc] = join(calls[pc], st2) if pc in calls else st2
                calls[('t', pc)] = tgt
                put(pc + 4, left(st2))
            elif tgt is not None and tgt in fn_starts:
                calls[pc] = join(calls[pc], st2) if pc in calls else st2
                calls[('t', pc)] = tgt
            elif tgt is None:
                whole = False                            # a table's jump: where it goes is not followed
        elif hi == 0 and lo8 in (0x03, 0x23):            # bsrf, braf
            st2 = transfer(st, pc + 2, slot)
            if lo8 == 0x03:
                calls[pc] = st2
                calls[('t', pc)] = None
                put(pc + 4, left(st2))
            else:
                whole = False
        elif op in (0x000B, 0x002B):                     # rts, rte
            pass
        elif hi == 8 and n in (9, 0xB, 0xD, 0xF):        # bt, bf, bt/s, bf/s
            d = op & 0xFF
            t = pc + 4 + (d - 256 if d & 0x80 else d) * 2
            if n in (0xD, 0xF):
                st2 = transfer(st, pc + 2, slot)
                put(t, st2)
                put(pc + 4, st2)
            else:
                put(t, st)
                put(pc + 2, st)
        else:
            put(pc + 2, transfer(st, pc, op))
    return calls, whole


def reg_of(param):
    m = re.match(r'^a([4-7])$', param)
    if m:
        return int(m.group(1))
    m = re.match(r'^f(\d+)$', param)
    if m and 4 <= int(m.group(1)) <= 11:
        return FR + int(m.group(1))
    return None


def name_of_reg(r):
    return 'f%d' % (r - FR) if r >= FR else 'a%d' % r


def analyse():
    """{(caller, callee): (arguments the C writes, 'fix' | 'left' | 'bad', the arguments to add, why)} of every call in
    the game's C with fewer arguments than the callee's C uses"""
    fns = sorted((int(l.split()[1], 16), int(l.split()[2]), l.split()[3]) for l in open('functions.txt') if l.startswith('F '))
    addr = {name: (a, size) for a, size, name in fns}
    starts = {a for a, _, _ in fns}
    defs = cc.c_defs(['build/native/src'])
    calls = cc.c_calls(['build/native/src'])
    used = cc.UsedParams(defs, {name: a for a, size, name in fns})
    flows, out, pairs = {}, {}, {}
    for callee, sites in calls.items():
        if callee not in defs or callee not in addr:
            continue
        params = defs[callee][0]
        for _, caller, n in sites:
            if n < len(params) and caller != callee and any(used.used(callee, k) for k in range(n, len(params))):
                pairs.setdefault((caller, callee), set()).add(n)
    hand = set()                                         # port/call-fixes.txt: argument lists written by hand
    if os.path.exists('port/call-fixes.txt'):
        for line in open('port/call-fixes.txt'):
            p = line.split('#', 1)[0].split()
            if len(p) >= 5 and p[3] == '=':
                hand.add((p[0], p[1]))
    for (caller, callee), ns in sorted(pairs.items()):
        params = defs[callee][0]
        n = min(ns)
        miss = [k for k in range(n, len(params)) if used.used(callee, k)]
        if (caller, callee) in hand:
            out[(caller, callee)] = (n, 'hand', None, [])
            continue
        if caller not in addr:
            out[(caller, callee)] = (n, 'bad', None, ['the caller is no listed function'])
            continue
        if caller not in flows:
            flows[caller] = flow(addr[caller][0], addr[caller][1], starts)
        fl, whole = flows[caller]
        sites = [pc for pc in fl if not isinstance(pc, tuple) and fl[('t', pc)] == addr[callee][0]]
        a, size = addr[caller]
        linear = set()                                   # every call instruction of the callee the caller's bytes may hold
        for pc in range(a, a + size - 1, 2):
            op = cc.op_at(pc)
            if op is not None and op >> 12 == 0xB and pc + 4 + cc.s12(op) * 2 == addr[callee][0]:
                linear.add(pc)
        why, args, kinds = [], [], set()
        if len(ns) > 1:
            why.append('its calls differ in their arguments')
        if not sites or not whole or linear - set(sites):
            why.append('not every call could be followed')
        for k in range(n, len(params)):                 # (every parameter: the call is made by the callee's own type)
            r = reg_of(params[k])
            if r is None:
                if k in miss:
                    why.append('%s is on the stack' % params[k])
                elif re.match(r'^(a\d+|f\d+|__r\d+)$', params[k]) is None:
                    why.append('%s is no plain argument' % params[k])
                args.append('0')
                continue
            vals = {fl[pc][r] for pc in sites}
            v = vals.pop() if len(vals) == 1 else ('O',)
            if k not in miss and v[0] not in ('C',):
                args.append('0')                         # a parameter the callee does not use: any value
                continue
            kinds.add(v[0])
            if v[0] == 'C' and r < FR:
                args.append('0x%X' % v[1])
            elif v[0] == 'C':
                why.append('%s is a float constant' % params[k])
            elif v[0] == 'R':
                args.append('0')                         # the original sets nothing: any value
            elif v[0] == 'E' and (4 <= v[1] <= 7 or FR + 4 <= v[1] <= FR + 11) and (v[1] >= FR) == (r >= FR):
                own = name_of_reg(v[1])
                cparams, cbody = defs[caller]
                if own not in cparams:
                    why.append('%s is the caller\'s own %s, which its C does not take' % (params[k], own))
                elif re.search(r'(?<![\w.>])%s\s*(=[^=]|\+\+|--|[-+*/|&^]=|<<=|>>=)' % own, cbody) or re.search(r'&\s*%s\b' % own, cbody):
                    why.append('%s is the caller\'s own %s, which its C changes' % (params[k], own))
                else:
                    args.append(own)
            elif v[0] == 'E':
                why.append('%s is a register\'s value from the caller\'s entry' % params[k])
            else:
                why.append('%s is a value the caller computed' % params[k])
        if why:
            out[(caller, callee)] = (n, 'bad', None, why)
        elif kinds <= {'R'}:
            out[(caller, callee)] = (n, 'left', args, [])
        else:
            out[(caller, callee)] = (n, 'fix', args, [])
    return out


def main():
    out = analyse()
    bad = {c for (c, g), v in out.items() if v[1] == 'bad'}
    # (a call the original sets no more for gets zeros: the original passes what an earlier call left in the
    # registers, the C would pass what the host's hold, and a float among them may be anything, a NaN too)
    fixes = sorted((c, g, v[0], v[2]) for (c, g), v in out.items() if v[1] in ('fix', 'left') and c not in bad)
    if '--write' in sys.argv:
        with open('port/call-args.txt', 'w') as f:
            f.write(HEAD + ''.join('%s %s %d %s\n' % (c, g, n, ' '.join(a)) for c, g, n, a in fixes))
    n = {k: sum(1 for v in out.values() if v[1] == k) for k in ('fix', 'left', 'bad')}
    print('# %d calls with fewer arguments than the callee\'s C uses, in %d callers: in %d the original sets no more, %d are '
          'completed, %d lack a real argument (%d callers, which stay interpreted)'
          % (len(out), len({c for c, _ in out}), n['left'], len(fixes), n['bad'], len(bad)))
    for (c, g), (k, status, a, why) in sorted(out.items()):
        print('%-28s -> %-28s %d written: %s' % (c, g, k, 'the original sets no more' if status == 'left' else
                                                'pass ' + ', '.join(a) if status == 'fix' else
                                                'completed by hand (port/call-fixes.txt)' if status == 'hand' else '; '.join(why)))


HEAD = """# port/call-args.txt: arguments the generated C leaves out of a call, read from the original's code
# (python3 tools/10-port/call_args.py --write, after a build; its comment says how). A line:
#   caller callee <arguments the C writes> <the arguments to add>
# tools/10-port/native_build.py adds them to each such call in the caller when it compiles the file.
"""

if __name__ == '__main__':
    main()
