#!/usr/bin/env python3
"""call_conv.py [CALLS_FILE...] [--tsv CHECK_TSV...]: calls from interpreted code into the game's C that C cannot
answer. Run in the repo after a build.

The game's C is entered from the interpreter with r4-r7, the stack and fr4-fr11, and gives back r0 and fr0
(port/runtime/sh4.c host_call). That is all a compiled caller asks. A caller that is still interpreted may ask more:

  - hand-written assembly calls its own routines with results in other registers (a pointer moved on in r4, a flag in
    T, floats left in fr1...) and reads them after the call;
  - a caller reads r0 where the function's C returns nothing (the decomp typed it void, the original leaves a value),
    or fr0 where the C returns no float.

PORT_CHECK does not see either: it compares memory, and the result only by the C's own type. This follows the
original's code from each call's return address and says which of r0-r7, T and fr0-fr11 are read before they are
written (a branch both ways; a further call ends a path: what it leaves is its own). The calls looked at:

  - every direct call (bsr, or jsr through a register loaded from the literal pool) in a function without C to a
    function with C, from the image;
  - CALLS_FILE: the calls a run made (SH4_CALLS, port/runtime/sh4.c), which has the calls through pointers too.

CHECK_TSV: PORT_CHECK's table of a run; a function whose C returned another value than the original there counts
like one whose C returns nothing.

Prints one line a function with such a call, in port/exclude.txt's form. A path the scan cannot follow to an end
counts as a read.

Then the other way round: a function without C that reads r0-r3, r8-r14 or T before writing them (an assembly routine
with inputs of its own), or an argument register beyond the arguments a C caller writes: the C callers are listed.
--args: also every C call with fewer arguments than the callee's C definition has parameters (many of those are the
generator's spare parameters, and harmless; PORT_CHECK is the judge of them)."""
import bisect
import re
import struct
import sys

BASE = int(open('BASE').read().split()[0], 16)
IMG = open('1ST_READ.BIN', 'rb').read()
T = 16
FR = 32            # fr0 is FR + 0


def op_at(a):
    o = (a & 0x1FFFFFFF) - BASE
    return struct.unpack_from('<H', IMG, o)[0] if 0 <= o < len(IMG) - 1 else None


def use_def(op):
    """(registers read, registers written) by one instruction: 0-15, T, FR + n"""
    hi, n, m, lo4, lo8 = op >> 12, (op >> 8) & 15, (op >> 4) & 15, op & 15, op & 255
    u, d = set(), set()
    if hi == 0:
        if lo8 in (0x02, 0x12, 0x22, 0x0A, 0x1A, 0x2A, 0x5A, 0x6A, 0x32, 0x42, 0x3A, 0xFA) or (lo4 == 2 and m >= 8):
            d.add(n)
        elif lo8 == 0x29:
            d.add(n); u.add(T)
        elif lo8 in (0x03, 0x23, 0x83, 0x93, 0xA3, 0xB3):
            u.add(n)
        elif lo8 == 0xC3:
            u |= {n, 0}
        elif lo4 in (4, 5, 6):
            u |= {n, m, 0}
        elif lo4 == 7:
            u |= {n, m}
        elif lo4 in (0xC, 0xD, 0xE):
            u |= {0, m}; d.add(n)
        elif lo4 == 0xF:
            u |= {n, m}; d |= {n, m}
        elif op in (0x0008, 0x0018, 0x0019):
            d.add(T)
    elif hi == 1:
        u |= {n, m}
    elif hi == 2:
        u |= {n, m}
        if lo4 in (4, 5, 6, 9, 0xA, 0xB, 0xD):
            d.add(n)
        if lo4 in (7, 8, 0xC):
            d.add(T)
    elif hi == 3:
        u |= {n, m}
        if lo4 in (4, 8, 0xA, 0xB, 0xC, 0xE, 0xF):
            d.add(n)
        if lo4 in (0, 2, 3, 6, 7, 0xB, 0xF):
            d.add(T)
        if lo4 in (4, 0xA, 0xE):
            u.add(T); d.add(T)
    elif hi == 4:
        if lo4 in (0xC, 0xD):
            u |= {n, m}; d.add(n)
        elif lo4 == 0xF:
            u |= {n, m}; d |= {n, m}
        else:
            u.add(n)
            if lo8 in (0x00, 0x01, 0x04, 0x05, 0x08, 0x09, 0x10, 0x18, 0x19, 0x20, 0x21, 0x24, 0x25, 0x28, 0x29) or lo4 in (2, 3, 6, 7):
                d.add(n)
            if lo8 in (0x00, 0x01, 0x04, 0x05, 0x10, 0x11, 0x15, 0x20, 0x21, 0x1B):
                d.add(T)
            if lo8 in (0x24, 0x25):
                u.add(T); d.add(T)
    elif hi == 5:
        u.add(m); d.add(n)
    elif hi == 6:
        u.add(m); d.add(n)
        if lo4 in (4, 5, 6):
            d.add(m)
        if lo4 == 0xA:
            u.add(T); d.add(T)
    elif hi == 7:
        u.add(n); d.add(n)
    elif hi == 8:
        if n in (0, 1):
            u |= {0, m}
        elif n in (4, 5):
            u.add(m); d.add(0)
        elif n == 8:
            u.add(0); d.add(T)
        elif n in (9, 0xB, 0xD, 0xF):
            u.add(T)
    elif hi in (9, 0xD, 0xE):
        d.add(n)
    elif hi == 0xC:
        if n in (0, 1, 2, 0xD, 0xE, 0xF):
            u.add(0)
        elif n in (8, 0xC):
            u.add(0); d.add(T)
        elif n in (4, 5, 6, 7):
            d.add(0)
        elif n in (9, 0xA, 0xB):
            u.add(0); d.add(0)
    elif hi == 0xF:
        fn, fm = FR + n, FR + m
        if lo4 in (0, 1, 2, 3):
            u |= {fn, fm}; d.add(fn)
        elif lo4 in (4, 5):
            u |= {fn, fm}; d.add(T)
        elif lo4 == 6:
            u |= {0, m}; d.add(fn)
        elif lo4 == 7:
            u |= {0, n, fm}
        elif lo4 == 8:
            u.add(m); d.add(fn)
        elif lo4 == 9:
            u.add(m); d |= {m, fn}
        elif lo4 == 0xA:
            u |= {n, fm}
        elif lo4 == 0xB:
            u |= {n, fm}; d.add(n)
        elif lo4 == 0xC:
            u.add(fm); d.add(fn)
        elif lo4 == 0xE:
            u |= {FR, fn, fm}; d.add(fn)
        elif lo4 == 0xD:
            if m in (0, 2, 8, 9, 0xA):
                d.add(fn)
            elif m in (1, 3, 0xB):
                u.add(fn)
            elif m in (4, 5, 6, 7):
                u.add(fn); d.add(fn)
            elif m == 0xE:
                vn, vm = FR + (n >> 2) * 4, FR + (n & 3) * 4
                u |= set(range(vn, vn + 4)) | set(range(vm, vm + 4)); d.add(vn + 3)
            elif m == 0xF and (n & 1) == 0:
                d |= {fn, fn + 1}
            elif m == 0xF and (n & 3) == 1:
                vn = FR + (n >> 2) * 4
                u |= set(range(vn, vn + 4)); d |= set(range(vn, vn + 4))
    return u, d


def s8(x):
    return x - 256 if x & 128 else x


def s12(x):
    x &= 0xFFF
    return x - 4096 if x & 2048 else x


def read_first(start, regs, limit=200000):
    """{register: where it is read} for the registers of regs read before written from address start on"""
    out = {}
    work, seen, steps = [(start, frozenset(regs))], set(), 0
    while work:
        pc, alive = work.pop()
        alive = set(alive) - set(out)
        while alive:
            key = (pc, frozenset(alive))
            if key in seen:
                break
            seen.add(key)
            steps += 1
            if steps > limit:
                for r in alive:
                    out[r] = 'not followed to an end'
                return out
            op = op_at(pc)
            if op is None:
                break
            hi, n, lo8 = op >> 12, (op >> 8) & 15, op & 255
            kind, target, delayed = None, None, False
            if hi == 8 and n in (9, 0xB, 0xD, 0xF):
                kind, target, delayed = 'c', pc + 4 + s8(lo8) * 2, n in (0xD, 0xF)
            elif hi == 0xA:
                kind, target, delayed = 'u', pc + 4 + s12(op) * 2, True
            elif hi == 0xB or (hi == 4 and lo8 == 0x0B) or (hi == 0 and lo8 == 0x03):
                kind, delayed = 'call', True
            elif op == 0x000B or op == 0x002B:
                kind, delayed = 'end', True
            elif (hi == 4 and lo8 == 0x2B) or (hi == 0 and lo8 == 0x23):
                kind, delayed = 'end', True
            u, d = use_def(op)
            for r in alive & u:
                out[r] = '%08x' % pc
            alive -= u
            alive -= d
            if delayed:
                so = op_at(pc + 2)
                if so is not None:
                    su, sd = use_def(so)
                    for r in alive & su:
                        out[r] = '%08x' % (pc + 2)
                    alive -= su
                    alive -= sd
            if kind in ('call', 'end'):
                break                          # a call: what it leaves is its own; a return: the caller's caller's affair
            if kind == 'u':
                pc = target
                continue
            if kind == 'c':
                work.append((target, frozenset(alive)))
                pc += 4 if delayed else 2
                continue
            pc += 2
    return out


def live_in(entry, limit=200000):
    """the registers a function reads before it writes them, from its entry on: what it takes from its caller. A push of
    a register onto the stack (the prologue's saves) is not a read"""
    def is_save(op):
        hi, n, m, lo4, lo8 = op >> 12, (op >> 8) & 15, (op >> 4) & 15, op & 15, op & 255
        return (hi == 2 and lo4 == 6 and n == 15) or (hi == 4 and n == 15 and lo8 in (0x22, 0x02, 0x12, 0x13, 0x52, 0x62)) or \
               (hi == 0xF and lo4 == 0xB and n == 15)
    out = set()
    bank, pair = [0], [0]                    # (kept along one path at a time: the modes are set and put back in line)
    work, seen, steps = [(entry, frozenset())], set(), 0
    while work:
        pc, written = work.pop()
        written = set(written)
        while True:
            key = (pc, frozenset(written))
            if key in seen:
                break
            seen.add(key)
            steps += 1
            if steps > limit:
                return out, False
            op = op_at(pc)
            if op is None:
                break
            hi, n, lo8 = op >> 12, (op >> 8) & 15, op & 255
            kind, target, delayed = None, None, False
            if hi == 8 and n in (9, 0xB, 0xD, 0xF):
                kind, target, delayed = 'c', pc + 4 + s8(lo8) * 2, n in (0xD, 0xF)
            elif hi == 0xA:
                kind, target, delayed = 'u', pc + 4 + s12(op) * 2, True
            elif hi == 0xB or (hi == 4 and lo8 == 0x0B) or (hi == 0 and lo8 == 0x03):
                kind, delayed = 'call', True
            elif op in (0x000B, 0x002B) or (hi == 4 and lo8 == 0x2B) or (hi == 0 and lo8 == 0x23):
                kind, delayed = 'end', True
            ops = [op] + ([op_at(pc + 2)] if delayed and op_at(pc + 2) is not None else [])
            for o in ops:
                if o == 0xFBFD:                  # frchg: the float registers are the other bank's (XMTRX) from here
                    bank[0] ^= 1
                elif o == 0xF3FD:                # fschg: pair moves
                    pair[0] ^= 1
                u, d = use_def(o)
                if bank[0]:
                    u, d = {r for r in u if r < FR}, {r for r in d if r < FR}
                elif pair[0] and o >> 12 == 0xF and (o & 15) in (6, 7, 8, 9, 0xA, 0xB, 0xC):
                    u = {r for r in u if r < FR or not (r - FR) & 1}     # an odd number names the other bank's pair
                    d = {r for r in d if r < FR or not (r - FR) & 1}
                if not is_save(o):
                    out |= (u - written)
                else:
                    out |= ((u & {15}) - written)
                written |= d
            if kind == 'call':
                # the callee's arguments are this function's to give; what the callee returns is written by it
                written |= {0, 1, 2, 3, 4, 5, 6, 7, T} | set(range(FR, FR + 12))
                pc += 4
                continue
            if kind == 'end':
                break
            if kind == 'u':
                pc = target
                continue
            if kind == 'c':
                work.append((target, frozenset(written)))
                pc += 4 if delayed else 2
                continue
            pc += 2
    return out, True


def c_calls(dirs):
    """{callee name: [(file, calling function, number of arguments written)]} of the C the build compiled"""
    import os
    out = {}
    call = re.compile(r'\b([A-Za-z_]\w*)\s*\(')
    for d in dirs:
        for fn in sorted(os.listdir(d)):
            if not fn.endswith('.c'):
                continue
            text = open(os.path.join(d, fn), errors='replace').read()
            cur = None
            lines = text.split('\n')
            for i, line in enumerate(lines):
                m = re.match(r'^(?:static\s+)?[A-Za-z_][\w\s\*]*?\b([A-Za-z_]\w*)\s*\([^;{]*\)\s*$', line)
                if m and i + 1 < len(lines) and lines[i + 1].startswith('{'):
                    cur = m.group(1)
                    continue
                if line.startswith('}'):
                    cur = None
                    continue
                if cur is None:
                    continue
                # a call the build completed is made through the callee's own type (native_build.py _call_args_apply)
                line = re.sub(r'\(\([\w\s\*]+\(\*\)\([\w\s\*,]*\)\)([A-Za-z_]\w*)\)\(', r'\1(', line)
                for m in call.finditer(line):
                    name = m.group(1)
                    j, depth = m.end(), 1
                    while j < len(line) and depth:
                        depth += line[j] == '('
                        depth -= line[j] == ')'
                        j += 1
                    if depth:
                        continue                 # a call over several lines: not counted
                    # (arguments the build added, port/call-args.txt, are not the C's own: native_build.py marks them)
                    inner = line[m.end():j - 1].split('/*call-args*/')[0]
                    k = re.match(r'\s*/\*call-args=(\d+)\*/', inner)
                    out.setdefault(name, []).append((fn, cur, int(k.group(1)) if k else len(split_args(inner))))
    return out


def c_params(dirs):
    """{function: the number of parameters its C definition has} of the C the build compiled"""
    import os
    out = {}
    for d in dirs:
        for fn in sorted(os.listdir(d)):
            if not fn.endswith('.c'):
                continue
            lines = open(os.path.join(d, fn), errors='replace').read().split('\n')
            for i, line in enumerate(lines):
                m = re.match(r'^(?:static\s+)?[A-Za-z_][\w\s\*]*?\b([A-Za-z_]\w*)\s*\(([^;{]*)\)\s*$', line)
                if m and i + 1 < len(lines) and lines[i + 1].startswith('{'):
                    p = m.group(2).strip()
                    out[m.group(1)] = 0 if p in ('', 'void') else p.count(',') + 1
    return out


def split_args(text):
    """the top-level arguments of a call's text between its parentheses"""
    out, depth, cur = [], 0, ''
    for ch in text:
        if ch == ',' and depth == 0:
            out.append(cur.strip())
            cur = ''
            continue
        depth += ch in '([' 
        depth -= ch in ')]'
        cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def c_defs(dirs):
    """{function: (its parameters' names, its body's text)} of the C the build compiled"""
    import os
    out = {}
    for d in dirs:
        for fn in sorted(os.listdir(d)):
            if not fn.endswith('.c'):
                continue
            lines = open(os.path.join(d, fn), errors='replace').read().split('\n')
            i = 0
            while i < len(lines):
                m = re.match(r'^(?:static\s+)?[A-Za-z_][\w\s\*]*?\b([A-Za-z_]\w*)\s*\(([^;{]*)\)\s*$', lines[i])
                if m and i + 1 < len(lines) and lines[i + 1].startswith('{'):
                    j = i + 2
                    while j < len(lines) and not lines[j].startswith('}'):
                        j += 1
                    p = m.group(2).strip()
                    names = [] if p in ('', 'void') else [re.findall(r'[A-Za-z_]\w*', a)[-1] for a in split_args(p) if re.findall(r'[A-Za-z_]\w*', a)]
                    out[m.group(1)] = (names, '\n'.join(lines[i + 2:j]))
                    i = j
                i += 1
    return out


class UsedParams:
    """whether a function's C uses its k-th parameter: reads it other than to pass it on, as it is and in the same
    register, to a function that does not use it there (a function without C: one that does not read that register)"""

    def __init__(self, defs, fns):
        self.defs, self.fns, self.memo = defs, fns, {}

    def used(self, name, k):
        key = (name, k)
        if key in self.memo:
            return self.memo[key]
        self.memo[key] = True                    # a cycle: taken as used
        params, body = self.defs[name]
        if k >= len(params):
            self.memo[key] = False
            return False
        p = params[k]
        rest = body
        for m in list(re.finditer(r'\b([A-Za-z_]\w*)\s*\(', body)):
            g = m.group(1)
            j, depth = m.end(), 1
            while j < len(body) and depth:
                depth += body[j] == '('
                depth -= body[j] == ')'
                j += 1
            args = split_args(body[m.end():j - 1])
            for idx, a in enumerate(args):
                if re.sub(r'[()\s]', '', a) != p:
                    continue
                # handed on in the register it came in: the callee's parameter of the same name (a7 to a7, f4 to f4)
                if g in self.defs:
                    passes = idx < len(self.defs[g][0]) and self.defs[g][0][idx] == p and not self.used(g, idx)
                elif g in self.fns and idx == k and idx < 4 and re.match(r'a[4-7]$', p) and int(p[1]) == 4 + idx:
                    need, _ = live_in(self.fns[g])
                    passes = (4 + idx) not in need
                else:
                    passes = False
                if passes:                       # this mention does not count
                    rest = rest.replace(body[m.start():j], '', 1)
        r = re.search(r'\b%s\b' % re.escape(p), rest) is not None
        self.memo[key] = r
        return r


def name_of(r):
    return 'T' if r == T else 'fr%d' % (r - FR) if r >= FR else 'r%d' % r


STATIC_HEAD = """# port/exclude-args.txt: C whose calls do not give a callee what it takes. Written by
#   python3 tools/10-port/call_conv.py --static > port/exclude-args.txt
# after a build (it reads build/native/src and build/native/gen.c); the build reads it as it reads exclude.txt.
#
# The generator writes some calls with fewer arguments than the callee's C uses. tools/10-port/call_args.py reads the
# caller's original code at each such call. A register the caller never set since its last call is no argument (the
# original passes whatever is there): such a call stays as it is. One that holds the caller's own argument or a
# constant is added to the call (port/call-args.txt). Left for this list: a register the caller computed, a word it
# pushed, a call the scan could not follow, and a callee without C that reads a register the C's call does not set.
# The caller's C is wrong whenever that path runs, and PORT_CHECK sees it only if the path runs in a compared call.
# These callers stay interpreted: the original code then makes the call, with every register as the callee expects.
"""


def main():
    args = [a for a in sys.argv[1:] if a not in ('--args', '--no-args', '--static')]
    static = '--static' in sys.argv          # only the C's own calls: the list port/exclude-args.txt holds
    tsvs = []
    if '--tsv' in args:
        i = args.index('--tsv')
        tsvs, args = args[i + 1:], args[:i]
    fns = sorted((int(l.split()[1], 16), int(l.split()[2]), l.split()[3]) for l in open('functions.txt') if l.startswith('F '))
    starts = [f[0] for f in fns]
    gen = open('build/native/gen.c').read()
    rows = re.findall(r'\{0x([0-9A-F]{8})U, \(void \*\)port_fn_\d+, "([^"]*)", (\d)\}', gen)
    kinds = [int(x) for x in re.search(r'port_table_kind\[\] = \{([^}]*)\}', gen).group(1).split(',')]
    rets = [int(x) for x in re.search(r'port_table_ret\[\] = \{([^}]*)\}', gen).group(1).split(',')]
    info = {int(a, 16) & 0x1FFFFFFF: (name, kinds[i], rets[i]) for i, (a, name, _) in enumerate(rows)}

    def owner(a):
        i = bisect.bisect_right(starts, a & 0x1FFFFFFF) - 1
        return fns[i][2] if i >= 0 else '?'

    ret_differs = set()
    for t in tsvs:
        for line in open(t).read().split('\n')[1:]:
            p = line.split('\t')
            if len(p) > 7 and p[2] == '0' and int(p[7]) > 0:
                ret_differs.add(p[1])
    pairs = set()
    for f in args:                                     # the calls a run made
        for line in open(f):
            site, target, tail = line.split()
            if not int(tail) and int(site, 16) != 0x0EADBEE0:
                pairs.add((int(site, 16) & 0x1FFFFFFF, int(target, 16) & 0x1FFFFFFF))
    n_run = len(pairs)
    for a, size, name in fns:                          # the direct calls of the functions without C
        if info.get(a, ('', 1, 0))[1] == 0:
            continue
        loaded = {}
        for pc in range(a, a + size - 1, 2):
            op = op_at(pc)
            if op is None:
                break
            t = None
            if op >> 12 == 0xB:
                t = pc + 4 + s12(op) * 2
            elif op >> 12 == 0xD:
                at = (pc & ~3) + 4 + (op & 0xFF) * 4 - BASE
                if 0 <= at <= len(IMG) - 4:
                    v = struct.unpack_from('<I', IMG, at)[0]
                    loaded[(op >> 8) & 15] = (v & 0x1FFFFFFF) if v >> 24 in (0x0C, 0x8C, 0xAC) else None
            elif op >> 12 == 4 and (op & 0xFF) == 0x0B:
                t = loaded.get((op >> 8) & 15)
            if t is not None and t in info and info[t][1] == 0:
                pairs.add((pc + 4, t))
    found = {}
    for site, target in sorted(pairs):
        if target not in info or info[target][1] != 0:
            continue
        name, kind, ret = info[target]
        ask = set(range(1, 8)) | {T} | set(range(FR + 1, FR + 12))
        r0_why = None
        if ret & 0x7F in (0, 3):
            ask.add(0); r0_why = 'its C returns nothing'
        elif name in ret_differs:
            ask.add(0); r0_why = 'its C returned another value in a check'
        if ret & 0x7F != 2:
            ask.add(FR)
        got = read_first(site, ask)
        if got:
            found.setdefault(name, []).append((owner(site - 4), got, r0_why))
    if static:
        found = {}
        print(STATIC_HEAD, end='')
    else:
        print('# %d calls looked at (%d of them seen in the runs given)' % (len(pairs), n_run))
    if '--no-args' not in sys.argv:
        # the other way: what a function without C takes from its caller, against what the C's calls of it give
        calls = c_calls(['build/native/src'])
        defs = c_defs(['build/native/src'])
        short = {}
        for a, size, name in fns:
            # (a function whose C is only kept out, by an exclusion list, is compiled code: it takes what its C's
            # parameters say, which the rule below looks at; its saved registers are no inputs)
            if info.get(a, ('', 1, 0))[1] != 1 or name not in calls or name in defs:
                continue
            need, whole = live_in(a)
            ints = max([r - 3 for r in need if 4 <= r <= 7] or [0])
            # (the float registers are left out: the matrix code reads them on the other bank and in pairs, which this
            # scan does not follow well enough to tell a caller's register from XMTRX)
            odd = sorted(r for r in need if r in (0, 1, 2, 3, 8, 9, 10, 11, 12, 13, 14, T))
            for fn_, caller, n in calls[name]:
                floats = len([r for r in need if FR + 4 <= r <= FR + 11])
                if odd:
                    short.setdefault(caller, []).append('%s, which takes %s from its caller' % (name, ', '.join(name_of(r) for r in odd[:4])))
                elif n < ints + floats and n < ints:
                    short.setdefault(caller, []).append('%s with %d arguments, which reads r%d' % (name, n, ints + 3))
        # a call with fewer arguments than the callee's C has parameters: a fault where the callee uses one of the
        # missing ones (the generator gives many functions parameters they only pass on, or never read: those calls
        # are harmless and left out; --args lists them too)
        # (call_args.py reads the original's code at each such call: a register the caller never set is no dropped
        # argument, and one that holds the caller's own argument or a constant is added to the call; what is left
        # here is a real argument the C does not pass)
        import call_args
        for (caller, name), (n, status, add, why) in sorted(call_args.analyse().items()):
            if status == 'bad':
                short.setdefault(caller, []).append('%s with %d arguments: %s' % (name, n, '; '.join(why[:3])))
            elif '--args' in sys.argv:
                short.setdefault(caller, []).append('%s with %d arguments: %s' % (name, n, 'completed' if status == 'fix' else 'the original sets no more'))
        if not static:
            print('# C that calls a function and does not give it what it takes:')
        for caller in sorted(short):
            print('%-30s # calls %s' % (caller, '; '.join(sorted(set(short[caller]))[:3])))
    for name in sorted(found):
        regs, callers, whys = {}, set(), set()
        for caller, got, r0_why in found[name]:
            callers.add(caller)
            for r, where in got.items():
                regs.setdefault(r, where)
                if r == 0 and r0_why:
                    whys.add(r0_why)
        print('%-30s # %s reads %s after the call%s' % (name, ', '.join(sorted(callers)[:3]),
              ', '.join('%s (%s)' % (name_of(r), regs[r]) for r in sorted(regs)), '; ' + '; '.join(sorted(whys)) if whys else ''))


if __name__ == '__main__':
    main()
