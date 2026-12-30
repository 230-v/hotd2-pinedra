# What was compared with what (2026-12-12)

The translation is `tools/sh4tr.py`'s of the image's 2,122 listed functions and 80 more entries (2,202 functions,
371,890 bytes of instructions), with `notes/entries-drive.txt`; the interpreter is naomi-port's at 961bcc4, split by
`tools/mk_core.py`. `tools/validate.sh` runs all of 1 to 3; its log of this day is `notes/validate-20261212.log`.

## 1. The split interpreter against the port's own

The port's `sh4.c` and the split one (`-DSH4_ORIG_CADENCE`: the loop and the count as they were; with the RAM case of
`rd()` and `wr()` in line), each with `a9bench2`'s devices, the program from its entry state for 200 million
instructions: the same r0-r15, pc, pr, store queue words and RAM.

## 2. Translated against interpreted, the whole run (strict)

`a9bench2 -s`: the interpreter takes its safe points where translated code has them (the same addresses, the same
instruction counts), the devices' time is the count as of the last safe point; so the two runs are one program,
instruction for instruction, and are compared at the end: the whole register file, all 32 MB of RAM, a sum over every
store queue flush's words.

| | x86 (clang-16) | ARM build under qemu-arm |
|---|---|---|
| the program from its entry state | 600,000,111 instructions both ways: the same | 150,000,095: the same |
| 30 recorded calls of a drive (below), each many times over | 300 times, 58,065,292 instructions: 30 of 30 the same | 50 times, 9,677,870: 30 of 30 the same |

## 3. A call beside the interpreter

`a9bench2.check -c K`: at the entry of a translated function, for its first K calls, a forked child runs the call
in the interpreter alone; the parent runs it translated; compared are the whole register file at the return and every
write (address and value, in order: RAM, store queue words, devices' registers; flushes and prefetches too). A call
inside a call being compared is part of that comparison.

| | calls | functions | differ | writes compared |
|---|---|---|---|---|
| x86 | 347 | 118 | 0 | 79,113 |
| ARM build under qemu-arm | 347 | 118 | 0 | 79,113 |

The 118 functions are 24,896 bytes of the program: what the program's start (300 million instructions) and the
recorded calls reach. One instruction of one function changed by hand (`mov #5,r0` to `#6`) is reported by the
check, with the registers and the write count that differ.

## The port's newer interpreter

naomi-port moved on to ba7ecd8 while this was made. Its `sh4.c` split by `mk_core.py` (`RT=... REF=...` for
`a9bench2/build.sh`), the translation as it was: the split interpreter against that port's own, 200 million
instructions, the same; the program strict on x86, 600,000,111 instructions both ways, the same; the 30 recorded
calls strict, the same; 347 calls of 118 functions beside the interpreter, 0 differ. Not run under qemu-arm, and no
port was built with it.

## Again with the later changes (the evening's log: `notes/validate-20261212b.log`)

A copy of each function with fmov for each pair mode, a pair move's two words at once, store queue words in line,
FTRV in place; and the same with the registers in locals. 73 recorded calls now (30 of the first 32 and 43 more of
the kernel family from the attract mode and a drive, `notes/KERNEL.md`).

| | the program, strict | recorded calls, strict | calls beside the interpreter |
|---|---|---|---|
| x86 | 600,000,111 both ways, the same | 73 of 73 the same, 300 times each | 635 calls of 124 functions, 0 differ, 155,219 writes |
| x86, locals | 300,000,098, the same | 73 of 73, 100 times each | 635 of 124, 0 differ |
| ARM under qemu-arm | 150,000,095, the same | 73 of 73, 50 times each | 635 of 124, 0 differ |
| ARM under qemu-arm, locals | 100,000,015, the same | 73 of 73, 30 times each | 608 of 106, 0 differ |

In the check's build every instruction written for one pair mode tests that the register file has that mode.

## The recorded calls

A private copy of the port (961bcc4, its game C in, translation off, `SH4_RECORD`) run headless into a drive
(`--keys 1000:C,1100:S,1300:S,1500:S,1700:Gx1500,1700:A`): the 31st call from frame 2100 on of each of 32 of the
first 34 functions the port's own profile (`SH4_PROF`) names among the interpreted ones (the wait for the frame's end
and one compiler helper aside): the model kernel's routines, the matrix and vector functions, sprites, modifier
volumes, game functions without C. 30 of them run in `a9bench2`. Two do not, whether interpreted or translated: one
stops with a memory fault (most likely the port's own stack memory, which a record does not hold; not looked into),
one does not return (it waits for something the benchmark has not).

## In the port (not register for register)

The same private copy with the translation in (`notes/INTEGRATION.md`), 75 s headless, the attract mode, then a
coin, start and a drive: 4,460 frames, the game's mode changes at the same frames as with `SH4_TR=0`, no stop.
90.6 billion instructions, 2.2 million of them interpreted by the loop while translation was on (code the BIOS left
in RAM below the image, 500 instructions a frame). The game thread ran 1,112 to 1,172 million instructions a second
against 210 to 224 interpreted; a drive's frame of work (0.8 million instructions outside the game's C) took 4 % of
the frame's time against 24 %. Pictures were not compared (headless), and no call was compared with the interpreter
inside the port.

## Not verified

- On a Cortex-A9: nothing has run on the device. The ARM build's results above are under qemu-arm.
- Functions no workload here reaches: 2,084 of the 2,202 were never compared call by call. They are the same
  translation of the same interpreter text, but only the instructions that ran were compared.
- Code entered at a mirror address, and `PORT_CHECK` together with translation: not exercised. Interrupts: the strict
  runs have them (179 in 600 million instructions, at the same places both ways by construction); in the port they
  arrive on the host's clock, 22,255 in the run above, and nothing compared what they left.
