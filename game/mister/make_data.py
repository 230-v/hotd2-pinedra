#!/usr/bin/env python3
"""make_data.py ROMS_DIR DATA_DIR: the game's data folder from the user's own MAME files, vonot.zip and naomi.zip.
rom.bin (the ROM board as one image), bios.bin, and the memory as the BIOS leaves it when it starts the game (entry_ram.bin, entry_aram.bin):
copies of parts of the two, the rest zero. Holds places and lengths only, nothing of the files themselves."""
import os, sys, zipfile
BIOS = "epr-21576h.ic27"
LAYOUT = [('epr-23198.ic22', 0), ('mpr-23182.ic1', 8388608), ('mpr-23183.ic2', 16777216), ('mpr-23184.ic3', 25165824), ('mpr-23185.ic4', 33554432), ('mpr-23186.ic5', 41943040), ('mpr-23187.ic6', 50331648), ('mpr-23188.ic7', 58720256), ('mpr-23189.ic8', 67108864), ('mpr-23190.ic9', 75497472), ('mpr-23191.ic10', 83886080), ('mpr-23192.ic11', 92274688), ('mpr-23193.ic12s', 100663296), ('mpr-23194.ic13s', 109051904)]
# (place, r the ROM or b the BIOS, from, bytes)
RAM = [ (0x780, 'b', 0x1E74, 60), (0x1000, 'b', 0x800, 10240), (0x18000, 'b', 0x60000, 28672), (0x1F240, 'b', 0x5B39E, 38), (0x1F400, 'r', 0x0, 2816), (0x20000, 'r', 0x0, 327680), (0x70000, 'b', 0x70000, 40960), (0x7A000, 'b', 0x6A000, 65536), (0x8B4EF, 'b', 0x8B4EF, 19217), (0x8FFF8, 'b', 0x1271F8, 499720), (0x10A000, 'b', 0x10A000, 24576), (0x110414, 'b', 0x66414, 15340), (0x114084, 'b', 0xFCF04, 122), (0x114100, 'b', 0x1140E0, 35), (0x114180, 'b', 0xFC3E4, 33), (0x1145DC, 'b', 0x1108F0, 176), (0x114AD4, 'b', 0xFC964, 44), (0x114B00, 'b', 0xFC970, 32), (0x114000, 'b', 0x114000, 966656), (0x231760, 'r', 0x81AE64, 32), (0x23A560, 'r', 0x0, 2560), (0x297620, 'r', 0x209C0, 56), (0x1800000, 'r', 0xA0000, 3538944) ]
SOUND = [ (0x0, 'b', 0x70000, 68), (0x500, 'r', 0x813520, 88), (0x555, 'b', 0x70555, 23387), (0x7F80, 'r', 0x814A9C, 64), (0x7FC4, 'r', 0x814AA0, 60), (0x10000, 'b', 0x147280, 756352) ]
REGS = 'pc 0c021000\npr ac01965e\nsr 60000001\ngbr 00000000\nvbr 0c000000\nfpscr 00040001\nfpul 000001e0\nmach 00000000\nmacl 00002000\nr0 0c021000\nr1 0c01f820\nr2 a0710004\nr3 0c01f130\nr4 90cfdb17\nr5 a05f7000\nr6 a05f7008\nr7 00000006\nr8 00000000\nr9 00002000\nr10 ffffffff\nr11 0db60000\nr12 00000000\nr13 00000000\nr14 00000000\nr15 0cc00000\nfr0 3f800000\nfr1 4f000000\nfr2 00000000\nfr3 43f00000\nfr4 3727c5ac\nfr5 00000000\nfr6 3b088888\nfr7 00000000\nfr8 00000000\nfr9 4f000000\nfr10 3f800000\nfr11 bf800000\nfr12 00000000\nfr13 00000000\nfr14 00000000\nfr15 00000000\nxf0 3f800000\nxf1 00000000\nxf2 00000000\nxf3 00000000\nxf4 00000000\nxf5 3f800000\nxf6 00000000\nxf7 00000000\nxf8 00000000\nxf9 00000000\nxf10 3f800000\nxf11 00000000\nxf12 00000000\nxf13 00000000\nxf14 00000000\nxf15 3f800000\n'


def main():
    roms, out = sys.argv[1:3]
    os.makedirs(out, exist_ok=True)
    def member(z, name):
        try:
            with zipfile.ZipFile(os.path.join(roms, z)) as f: return f.read(name)       # (its CRC is checked by this)
        except FileNotFoundError: sys.exit("%s is missing from %s" % (z, roms))
        except KeyError: sys.exit("%s has no %s: another version of the set?" % (z, name))
        except zipfile.BadZipFile: sys.exit("%s is damaged" % z)
    def save(name, data):
        p = os.path.join(out, name)
        with open(p + ".new", "wb") as f: f.write(data)
        os.replace(p + ".new", p); print("  " + name, flush=True)
    bios = member("naomi.zip", BIOS)
    rom = bytearray(b"\xff") * 0x7000000                          # (one ROM at a time: the MiSTer has little memory)
    for i, (n, at) in enumerate(LAYOUT):
        print("  %d of %d" % (i + 1, len(LAYOUT)), flush=True); d = member("vonot.zip", n); rom[at:at + len(d)] = d; del d
    save("bios.bin", bios)
    for name, size, runs in (("entry_ram.bin", 0x2000000, RAM), ("entry_aram.bin", 0x800000, SOUND)):
        m = bytearray(size)
        for at, k, j, n in runs: m[at:at + n] = (rom if k == "r" else bios)[j:j + n]
        save(name, m); del m
    save("entry_regs.txt", REGS.encode())
    save("rom.bin", rom)


main()
