#!/usr/bin/env python3
"""make_data.py HOTD2.ZIP DATA_DIR: the game's data folder from the user's own MAME files, hotd2.zip and hod2bios.zip (beside it, or all in the one file).
rom.bin (the ROM board as one image), bios.bin, and the memory as the BIOS leaves it when it starts the game (entry_ram.bin, entry_aram.bin): copies of parts of the two, the
rest zero. PREPARE_PAGE=FILE: how far it is, for the page on the screen (pnd_splash.c, PND_PREPARE). Holds places, lengths and checksums only, nothing of the files themselves."""
import os, sys, zipfile
BIOS = ("epr-21330.ic27", 0x9E3BFA1B)
LAYOUT = [("epr-21585.ic22", 0xB23D1A0C, (0, 0x200000)), ("mpr-21386.ic1", 0x88FB0562), ("mpr-21387.ic2", 0x5F4DD576), ("mpr-21388.ic3", 0x3E62FCA4), ("mpr-21389.ic4", 0x6F73A852),
          ("mpr-21390.ic5", 0xC7950445), ("mpr-21391.ic6", 0x5A812247), ("mpr-21392.ic7", 0x17E9414A), ("mpr-21393.ic8", 0x5D2D8134), ("mpr-21394.ic9", 0xEACAF26D),
          ("mpr-21395.ic10", 0x1E3686BE), ("mpr-21396.ic11", 0x5ADA00A2), ("mpr-21397.ic12s", 0x9EFF6247), ("mpr-21398.ic13s", 0x8A80B16A), ("mpr-21399.ic14s", 0x7AE20DAF),
          ("mpr-21400.ic15s", 0xFBB8641B), ("mpr-21401.ic16s", 0x3881EC23), ("mpr-21402.ic17s", 0x66BFF6E4), ("mpr-21403.ic18s", 0x8CD2F654), ("mpr-21404.ic19s", 0x6CF6E705),
          ("mpr-21405.ic20s", 0x495E6265)]                       # each at 8 MB times its number, the first twice
SIZE = 0xA800000
# (place, r the ROM or b the BIOS, from, bytes)
RAM = [(0x780, "b", 0x1E74, 60), (0x1000, "b", 0x800, 12349), (0x10000, "b", 0x20000, 65536), (0x20000, "r", 0, 0x200000), (0xFFF000, "b", 0x200BC, 140)]
REGS = {"pc": 0x0C020000, "pr": 0x0C010088, "sr": 0x600000F1, "vbr": 0x0C000000, "fpscr": 0x00040001, "r0": 0x0C020000, "r1": 0x105, "r2": 0xA05F7008, "r3": 0xFFFFFFFF, "r15": 0x0CC00000}
NAMES = "pc pr sr gbr vbr fpscr fpul mach macl".split() + ["r%d" % i for i in range(16)] + ["fr%d" % i for i in range(16)] + ["xf%d" % i for i in range(16)]


PAGE = os.environ.get("PREPARE_PAGE")
def page(percent, *lines):
    if not PAGE: return
    with open(PAGE + ".new", "w") as f: f.write("\n".join(("The House of the Dead 2", str(percent)) + lines) + "\n")
    os.replace(PAGE + ".new", PAGE)
def stop(text, *lines):
    page(-1, *(lines or (text,)))
    sys.exit(text)


def main():
    path, out = sys.argv[1:3]
    here = os.path.dirname(path) or "."
    found = {}                                                   # by checksum: sets name and pack their files in more than one way
    for z in (path, os.path.join(here, "hod2bios.zip")):
        if not os.path.exists(z): continue
        try:
            for i in zipfile.ZipFile(z).infolist(): found.setdefault(i.CRC, (z, i))
        except zipfile.BadZipFile: stop("%s is damaged" % z, os.path.basename(z) + " is damaged.", "Copy it again to", here)
    for n, crc, *_ in [BIOS] + LAYOUT:
        if crc not in found: 
            stop("%s is missing: %s must be MAME's House of the Dead 2 (USA), with hod2bios.zip beside it" % (n, path),
                 *(("hod2bios.zip is missing.", "Put it beside hotd2.zip.") if n == BIOS[0] and not os.path.exists(os.path.join(here, "hod2bios.zip")) else (n + " is not in hotd2.zip.", "MAME's House of the Dead 2 (USA) is needed.")))
    os.makedirs(out, exist_ok=True)
    def member(crc):
        z, i = found[crc]
        try: return zipfile.ZipFile(z).read(i)                   # (its checksum is tested by this)
        except (zipfile.BadZipFile, OSError) as e: stop("%s in %s cannot be read: %s" % (i.filename, z, e), i.filename + " cannot be read.", "Copy " + os.path.basename(z) + " again.")
    def save(name, parts):
        p = os.path.join(out, name)
        with open(p + ".new", "wb") as f:
            for d in parts: f.write(d)
            f.flush(); os.fsync(f.fileno())
        os.replace(p + ".new", p); print("  " + name, flush=True)
    first_start = ("Preparing the game: first start only.", "Please do not switch off.")
    page(0, *first_start)
    bios, first = member(BIOS[1]), member(LAYOUT[0][1])
    save("bios.bin", [bios])
    m = bytearray(0x2000000)
    for at, k, j, n in RAM: m[at:at + n] = (first if k == "r" else bios)[j:j + n]
    save("entry_ram.bin", [m]); del m
    save("entry_aram.bin", [bytes(0x800000)])
    save("entry_regs.txt", ["".join("%s %08x\n" % (n, REGS.get(n, 0)) for n in NAMES).encode()])
    def rom():                                                   # (one file at a time: the MiSTer has little memory)
        yield first; yield first; yield b"\xff" * 0x400000
        for i, (n, crc) in enumerate(LAYOUT[1:]): print("  %d of %d" % (i + 1, len(LAYOUT) - 1), flush=True); page(12 + 88 * i // (len(LAYOUT) - 1), *first_start); yield member(crc)
    save("rom.bin", rom())                                       # the last one: when it is there, all is
    if os.path.getsize(os.path.join(out, "rom.bin")) != SIZE: stop("the card is full?", "The SD card is full.")


try: main()
except OSError as e: stop("not written: %s" % e, "The SD card is full." if e.errno == 28 else "The data could not be written.", "About 220 MB are needed.")
