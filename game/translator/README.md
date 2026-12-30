# naomi-tr: the arcade Crazy Taxi's functions translated to C over the port interpreter's register file

**In this repository** the translator lives inside the port it belongs to (`naomi-port` below is this repository). It
was developed as a tree of its own beside the port, with a copy of the port in `ref/`, and its texts and scripts
still say `ref/`. Here `ref/` is the port itself: `ln -s .. translator/ref` once (the link is git-ignored), and
`--shdis ref/tools/sim` where the text says `ref/decomp-tools`. `rt/sh4.c` and `rt/sh4_core.h` are `mk_core.py`'s
output for the port at 961bcc4; the port's build makes its own from the interpreter it has (`tools/10-port/tr_take.sh`).

For the functions of the arcade program that have no C (the model kernel's assembly above all), and as a fallback for
C that is wrong: each function of `functions.txt` as a C function that does, instruction for instruction, what the
port's SH-4 interpreter does, on the interpreter's own register file. Nothing here is in `naomi-port`; how to take it
in is `notes/INTEGRATION.md`.

## How it works

- `tools/mk_core.py` splits the port's `port/runtime/sh4.c` by its own text into `rt/sh4_core.h` (the register file,
  memory access, and the body of `step()` as `sh4_exec_(cp, pc, op, in_slot)`) and `rt/sh4.c` (the interpreter on
  that header, its loop as `sh4_run()`, which enters translated code where there is some). No instruction's
  statement is written anew: translated code calls `sh4_exec_()` with the instruction's address and word as
  constants, and the compiler keeps the one statement they select. So the interpreter and the translation cannot
  drift: they are one text.
- `tools/sh4tr.py` writes the functions (`gen/tr_NN.c`, not in the repository: made from the game's image). It
  follows each function from its entry, inside the listed functions' bytes and not into the words they read as data
  (the decomp's `shdis.py` says which, and reads the jump tables). What it writes itself are the transfers of
  control: branches as `goto`, calls as C calls (after the interpreter's own `go()` where the port has host C for
  the target), `rts` as `return`. A function returns to its C caller with the program counter set; a caller goes on
  only if that is its return address, else it returns too, and `sh4_run()` goes on from wherever the program is,
  translated or interpreted. Any label can be entered. So nothing has to be recognised for correctness: a jump the
  translator cannot follow leaves into the interpreter at its target.
- Safe points (interrupts) are at function entries, backward branches' targets, jump tables' targets and call
  returns, when the 256 instructions of the interpreter's period are used up; the instruction count is kept.
- `rt/sh4_tr.h` is what the functions are written in; `rt/sh4_tr.c` the check of a call against the interpreter;
  `rt/sh4_record.c` writes a function's entry state from a running port.

## Reproduce

    python3 tools/mk_core.py ref/port/runtime/sh4.c rt
    python3 tools/sh4tr.py ref/1ST_READ.BIN 0C020000 ref/functions.txt gen --units 32 --shdis ref/decomp-tools --entries notes/entries-drive.txt
    a9bench2/build.sh x86 a9bench2.x86 -DSH4_TR -DSH4_FAST_RAM -DSH4_SQ_INLINE -DSH4_FTRV_DIRECT    # 25 s; arm: `arm a9bench2`
    build/a9bench2.x86 -q -s 600000000 ref/a9bench                    # the program both ways, compared
    tools/validate.sh                                                 # everything in notes/VALIDATION.md

`ref/` is `naomi-port` at 961bcc4 (its runtime, `a9bench`, `tools/10-port`, `functions.txt`) and the decomp's
`shdis.py`; `ref/1ST_READ.BIN`, `ref/a9bench/entry_ram.bin` and the recorded calls are game data and stay out of the
repository.

## What is in the tree

| | |
|---|---|
| `tools/mk_core.py`, `tools/sh4tr.py` | the splitter and the translator |
| `tools/validate.sh`, `tools/profmap.py`, `tools/dc_kernels.py` | the checks; a profile's samples by function; an arcade function against the Dreamcast decomp's, by masked code |
| `rt/` | the runtime: `sh4_core.h` and `sh4.c` (made by `mk_core.py`), `sh4_tr.h`, `sh4_tr.c`, `sh4_record.c` |
| `a9bench2/` | the benchmark and check program, its build, the MiSTer's binaries and four recorded calls |
| `notes/INTEGRATION.md` | what the port's build and runtime need |
| `notes/VALIDATION.md` | what was compared with what, and the results |
| `notes/KERNEL.md` | the model kernel: what each cheap exact improvement gains, what the recorded calls run, why no native version |
| `notes/entries-drive.txt` | where translated code handed over to the interpreter in a drive, before those addresses were made entries |
| `porttree/` (not in the repository) | a private copy of the port with the translation in, for the run and the recorded calls |
