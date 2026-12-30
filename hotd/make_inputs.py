#!/usr/bin/env python3
"""make_inputs.py DISC.gdi: from the user's own disc image of the US Dreamcast release (the .gdi with its tracks beside it), all that building the port
needs and the repository does not hold: the program and its modules (tr/*.bin) and the sound program's translation,
../game/port/runtime/aica_tr_hotd.h. After it: build.sh -t (PC) or build_arm.sh -t (MiSTer)."""
import hashlib, os, re, struct, subprocess, sys
if len(sys.argv) != 2: sys.exit(__doc__)
gdi = os.path.abspath(sys.argv[1]); here = os.path.dirname(os.path.abspath(__file__)); T = []
for l in open(gdi).read().splitlines()[1:]:
    m = re.match(r'\s*\d+\s+(\d+)\s+(\d+)\s+(\d+)\s+(?:"([^"]+)"|(\S+))', l)
    if m and m[2] == '4': T.append((int(m[1]), int(m[3]), open(os.path.join(os.path.dirname(gdi), m[4] or m[5]), 'rb')))
def sectors(lba, n):
    out = []
    for s in range(lba, lba + n):
        first, size, f = [t for t in T if t[0] <= s][-1]
        f.seek((s - first) * size + (16 if size == 2352 else 0)); out.append(f.read(2048))
    return b''.join(out)
root = sectors(45016, 1)
if root[1:6] != b'CD001': sys.exit('no Dreamcast file system in ' + gdi)
root = root[156:190]; at, size = struct.unpack_from('<I', root, 2)[0], struct.unpack_from('<I', root, 10)[0]
d = sectors(at, (size + 2047) // 2048); F = {}; q = 0
while q < size:
    if not d[q]: q = (q // 2048 + 1) * 2048; continue
    F[d[q + 33:q + 33 + d[q + 32]].decode('latin-1').split(';')[0].upper()] = struct.unpack_from('<I', d, q + 2)[0], struct.unpack_from('<I', d, q + 10)[0]; q += d[q]
def file(name):
    if name not in F: sys.exit('%s is not on this disc: is it the US release of The House of the Dead 2?' % name)
    a, n = F[name]; return sectors(a, (n + 2047) // 2048)[:n]
def part(name, i):                                      # file i of an AFS archive
    b = file(name)
    if b[:3] != b'AFS': sys.exit(name + ' is not what it is on the US release')
    a, n = struct.unpack_from('<II', b, 8 + 8 * i); return b[a:a + n]
os.chdir(here); os.makedirs('out', exist_ok=True); os.makedirs('build/native', exist_ok=True)
program = file('1ST_READ.BIN')
if hashlib.sha256(program).hexdigest() != '37817967c2949de6ca4c83522f7eff36fb18ea17a5f06d995f6e93319511ee6f':
    sys.exit('this disc holds another version of the program than the US release 1.001: the port is made for that one only')
W = {'res': program, 'prg0': part('PRG.AFS', 0), 'prg1': part('PRG.AFS', 1)}
W.update(('boss%d' % i, part('BOSS.AFS', i)) for i in range(6))
for n, b in W.items(): open('tr/%s.bin' % n, 'wb').write(b)
with open('out/sound.prof', 'wb') as f:                 # the places that ran, as tr/sound.txt has them, and the program they lie in
    for l in open('tr/sound.txt'):
        if l[0] != '#':
            p, q = (int(x, 16) for x in l.split())
            for a in range(p, q + 4, 4): f.write(struct.pack('<II', a, 1))
open('out/sound.prof.ram', 'wb').write(part('SND.AFS', 0)[:0x10000].ljust(0x10000, b'\0'))
subprocess.run([sys.executable, '-B', 'tools/10-port/aica_tr.py', 'out/sound.prof'], check=True, env=dict(os.environ, AICA_OUT='port/runtime/aica_tr_hotd.h'))
