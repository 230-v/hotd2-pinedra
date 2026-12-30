#!/usr/bin/env python3
"""naomi_data.py ROMS_DIR STATE_DIR [DATA_DIR]: the data folder a NAOMI port runs from (port/README-naomi.md), made from
the user's own files. Nothing of it belongs in the repository: DATA_DIR (default: data/, which .gitignore leaves out).

    ROMS_DIR    holds the game's ROM set and the BIOS set as MAME names them (crzytaxi.zip, naomi.zip)
    STATE_DIR   holds the machine's state at the game's entry as Pinedra's tools/decomp/flycast_entry.py saves it from
                Flycast: entry_ram.bin, entry_aram.bin, entry_regs.txt

Written to DATA_DIR:

    rom.bin         the ROM board's address space, each ROM of the set at its place (0xFF where there is none): the
                    layout is the set's, as MAME's and Flycast's tables give it (the same as Pinedra's naomi_rom.py)
    bios.bin        the BIOS ROM the state was made with (epr-21576h.ic27)
    entry_ram.bin, entry_aram.bin, entry_regs.txt    copies of the state

The program adds eeprom.bin and sram.bin there as it runs (the board's EEPROM and battery RAM)."""
import os
import shutil
import sys
import zipfile

SET = "crzytaxi"
BIOS = "epr-21576h.ic27"
LAYOUT = [("epr-21684.ic22", 0x0000000), ("mpr-21671.ic1", 0x0800000), ("mpr-21672.ic2", 0x1000000),
          ("mpr-21673.ic3", 0x1800000), ("mpr-21674.ic4", 0x2000000), ("mpr-21675.ic5", 0x2800000),
          ("mpr-21676.ic6", 0x3000000), ("mpr-21677.ic7", 0x3800000), ("mpr-21678.ic10", 0x5000000),
          ("mpr-21679.ic11", 0x5800000), ("mpr-21680.ic12s", 0x6000000), ("mpr-21681.ic13s", 0x6800000),
          ("mpr-21682.ic14s", 0x7000000), ("mpr-21683.ic15s", 0x7800000)]


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    roms, state = sys.argv[1], sys.argv[2]
    out = sys.argv[3] if len(sys.argv) > 3 else "data"
    os.makedirs(out, exist_ok=True)
    z = zipfile.ZipFile(os.path.join(roms, SET + ".zip"))
    rom = bytearray(b"\xff" * max(at + z.getinfo(name).file_size for name, at in LAYOUT))
    for name, at in LAYOUT:
        data = z.read(name)
        rom[at:at + len(data)] = data
    open(os.path.join(out, "rom.bin"), "wb").write(rom)
    print("rom.bin: %d bytes, %d ROMs of %s.zip" % (len(rom), len(LAYOUT), SET))
    bios = zipfile.ZipFile(os.path.join(roms, "naomi.zip")).read(BIOS)
    open(os.path.join(out, "bios.bin"), "wb").write(bios)
    print("bios.bin: %d bytes, %s of naomi.zip" % (len(bios), BIOS))
    for f in ("entry_ram.bin", "entry_aram.bin", "entry_regs.txt"):
        shutil.copyfile(os.path.join(state, f), os.path.join(out, f))
        print("%s: %d bytes" % (f, os.path.getsize(os.path.join(out, f))))


if __name__ == "__main__":
    main()
