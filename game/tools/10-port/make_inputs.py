#!/usr/bin/env python3
"""make_inputs.py ROMS_DIR: from the user's own vonot.zip and naomi.zip, all that building needs and the repository does not hold: game/data, and the
pieces of the ROM the translators read (blocks/*.bin, tr/res.bin, the sound program); then the sound program's translation, port/runtime/aica_tr_von.h.
After it: build.sh -t (PC) or build_arm.sh -t (MiSTer)."""
import os, struct, subprocess, sys, zlib
if len(sys.argv) != 2: sys.exit(__doc__)
roms = os.path.abspath(sys.argv[1]); os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../..'))
subprocess.run([sys.executable, '-B', 'mister/make_data.py', roms, 'data'], check=True)
rom = open('data/rom.bin', 'rb').read()
os.makedirs('../blocks', exist_ok=True); os.makedirs('out', exist_ok=True); os.makedirs('build/native', exist_ok=True)
open('../tr/res.bin', 'wb').write(rom[:0x50000])
for b in ('1978B0', '11DD70', '0A0344', '0B3ECC', '2037EC'):
    open('../blocks/%s.bin' % b, 'wb').write(zlib.decompressobj().decompress(rom[int(b, 16):]))
with open('out/sound.prof', 'wb') as f:
    for l in open('../tr/sound.txt'):
        if l[0] != '#':
            p, q = (int(x, 16) for x in l.split())
            for a in range(p, q + 4, 4): f.write(struct.pack('<II', a, 1))
open('out/sound.prof.ram', 'wb').write(rom[0x813020:0x823020])
subprocess.run([sys.executable, '-B', 'tools/10-port/aica_tr.py', 'out/sound.prof'], check=True)
