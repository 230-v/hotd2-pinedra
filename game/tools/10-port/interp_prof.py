#!/usr/bin/env python3
"""interp_prof.py FILE [N]: an SH4_PROF file (port/runtime/sh4.c: "address count" lines, a sample each 256th instruction
of the program run in the interpreter) summed by function, the N busiest (default 40). Run in the repo: the functions
are functions.txt's; an address outside every listed function is counted under the nearest function before it, marked +,
and addresses below the image (the BIOS's code in RAM) as one line.

The wait for the frame's end (port/runtime/game.h GAME_WAIT_LO to GAME_WAIT_HI and GAME_WAIT_CALLBACK) is taken out
first and printed as one line: the shares are of the instructions at work. With a build's table there
(build/native/gen.c) and the port's exclusion lists, each function has why it is interpreted: no C, or the list
that keeps its C out; "C" marks a function that has C and was interpreted all the same (called with the FPU in
another mode, or with arguments the interpreter cannot hand to C)."""
import bisect
import os
import re
import sys


def game_h(name):
    try:
        m = re.search(r'#define\s+%s\s+(0x[0-9A-Fa-f]+)' % name, open('port/runtime/game.h').read())
        return int(m.group(1), 16) & 0x1FFFFFFF if m else None
    except OSError:
        return None


def reasons():
    """{function: why it runs in the interpreter} from the build's table and the exclusion lists"""
    out, lists = {}, {}
    for f, what in (('exclude.txt', 'excluded: wrong C'), ('exclude-args.txt', 'excluded: a call without its arguments'),
                    ('exclude-floats.txt', 'excluded: floats, last places')):
        p = os.path.join('port', f)
        if os.path.exists(p):
            for line in open(p):
                line = line.split('#', 1)[0].split()
                if line:
                    lists.setdefault(line[0], what)
    try:
        gen = open('build/native/gen.c').read()
        rows = re.findall(r'\{0x[0-9A-F]{8}U, \(void \*\)port_fn_\d+, "([^"]*)", \d\}', gen)
        kinds = [int(x) for x in re.search(r'port_table_kind\[\] = \{([^}]*)\}', gen).group(1).split(',')]
        for name, k in zip(rows, kinds):
            out[name] = lists.get(name, 'no C') if k == 1 else 'C' if k == 0 else 'the runtime\'s'
    except (OSError, AttributeError):
        out = dict(lists)
    return out


def main():
    path = sys.argv[1]
    top = int(sys.argv[2]) if len(sys.argv) > 2 else 40
    fns = sorted((int(l.split()[1], 16), int(l.split()[2]), l.split()[3]) for l in open('functions.txt') if l.startswith('F '))
    starts = [f[0] for f in fns]
    lo, hi, cb = game_h('GAME_WAIT_LO'), game_h('GAME_WAIT_HI'), game_h('GAME_WAIT_CALLBACK')
    cb_end = cb + dict((a, s) for a, s, _ in fns).get(cb, 4) if cb else None
    by, total, wait = {}, 0, 0
    for line in open(path):
        a, n = line.split()
        a, n = int(a, 16) & 0x1FFFFFFF, int(n)
        total += n
        if (lo is not None and lo <= a < hi) or (cb is not None and cb <= a < cb_end):
            wait += n
            continue
        i = bisect.bisect_right(starts, a) - 1
        if i < 0:
            key = (0, 'below the image (the BIOS in RAM)')
        else:
            s, size, name = fns[i]
            key = (s, name if a < s + size else name + ' +')
        by[key] = by.get(key, 0) + n
    work = total - wait
    print('%d samples (%.0f million instructions): %.1f %% in the wait for the frame\'s end, %.0f million at work in %d functions'
          % (total, total * 256 / 1e6, 100.0 * wait / max(total, 1), work * 256 / 1e6, len(by)))
    size = {a: sz for a, sz, _ in fns}
    why = reasons()
    print(' of work     sum   address  bytes  function                            why interpreted')
    acc = 0
    for (s, name), n in sorted(by.items(), key=lambda kv: -kv[1])[:top]:
        acc += n
        print('%6.2f %% %6.1f %%  %08x %6s  %-34s  %s' % (100.0 * n / work, 100.0 * acc / work, s, size.get(s, ''), name,
                                                        why.get(name.replace(' +', ''), '')))
    cls = {}
    for (s, name), n in by.items():
        k = why.get(name.replace(' +', ''), 'not a listed function')
        cls[k] = cls.get(k, 0) + n
    print('by reason: ' + '; '.join('%s %.1f %%' % (k, 100.0 * n / work) for k, n in sorted(cls.items(), key=lambda kv: -kv[1])))


if __name__ == '__main__':
    main()
