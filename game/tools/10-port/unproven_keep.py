#!/usr/bin/env python3
"""unproven_keep.py TSV... [--not NAME...]: port/unproven-keep.txt from PORT_CHECK's tables of the two sessions.

The generator's unproven C (unproven/INDEX.tsv, the classes for a port's checker) runs in the port only where the
checker passed it. Build with PORT_UNPROVEN=all in the environment (all of it compiled in), run ./check.sh over the
attract mode and a game's drive, and give this the two tables (out/TAG.tsv): a function is kept when its C was
compared with the original in at least one of the runs and in none of them differed (in memory, with a device in the
call, in the value returned) or ended the forked copy. --not: names to leave out for another reason
(tools/10-port/call_conv.py's findings: a caller that reads a register the C does not set). Run in the repo."""
import os
import sys



def unproven():
    """the functions of unproven/INDEX.tsv that are for a port's checker (as tools/10-port/native_build.py reads it)"""
    out = set()
    for line in open(os.path.join('unproven', 'INDEX.tsv')):
        p = line.rstrip('\n').split('\t')
        if len(p) >= 7 and not line.startswith('#') and p[6] == 'yes':
            out.add(p[0])
    return out


def main():
    args = sys.argv[1:]
    no = set()
    if '--not' in args:
        i = args.index('--not')
        no, args = set(args[i + 1:]), args[:i]
    un = unproven()
    seen, bad = {}, set()
    for path in args:
        for line in open(path).read().split('\n')[1:]:
            p = line.split('\t')
            if len(p) < 13 or p[1] not in un:
                continue
            checked, differ, differ_hw, differ_ret, crash = int(p[4]), int(p[5]), int(p[6]), int(p[7]), int(p[12])
            seen[p[1]] = seen.get(p[1], 0) + checked
            if differ or differ_hw or differ_ret or crash:
                bad.add(p[1])
    keep = sorted(n for n in seen if seen[n] and n not in bad and n not in no)
    with open('port/unproven-keep.txt', 'w') as f:
        f.write('# port/unproven-keep.txt: the generator\'s unproven C that PORT_CHECK passed over the attract mode and a game\'s\n'
                '# drive (tools/10-port/unproven_keep.py writes it; tools/10-port/native_build.py keeps the rest of unproven/ out)\n')
        f.write(''.join(n + '\n' for n in keep))
    print('%d unproven functions: %d kept; %d compared and not passed (%s); %d never compared; %d left out by name'
          % (len(un), len(keep), len(bad), ' '.join(sorted(bad)), len(un) - len([n for n in seen if seen[n]]), len(no & set(seen))))


if __name__ == '__main__':
    main()
