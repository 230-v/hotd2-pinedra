# a9bench2

The arcade Crazy Taxi's functions translated to C (`tools/sh4tr.py`) beside the port's SH-4 interpreter, without the
rest of the runtime: how fast each is, and whether they do the same. It is naomi-port's `a9bench` (its devices'
stand-ins are that file's) with the translation linked in.

## On the MiSTer

In a folder (not `/tmp`: that is RAM there) holding the programs, `entry_ram.bin` (the one `a9bench` uses) and the
recorded calls (`gunzip rec_*.bin.gz` first; 32 MB each; five routines of the model kernel and a game function, from
a drive):

    sh bench.sh          # every workload with each program, then the strict checks

| program | the translation |
|---|---|
| `a9bench2.base` | as it was on 2026-12-12, for comparison |
| `a9bench2` | with the cheap exact improvements (`notes/KERNEL.md`) |
| `a9bench2.locals` | the same with a function's registers in locals |
| `a9bench2.check` | `a9bench2` with the check of calls beside the interpreter (`-c K`) |

`bench.sh` prints what one FTRV and one FIPR cost, then for each workload the interpreted rate and the three
translated ones (million instructions a second), then for `a9bench2` and `a9bench2.locals` the strict comparison of
each workload: "registers the same, RAM the same" is the answer to whether the device's translated run is the
interpreted one. The digests of two runs without `-s` are not comparable (interrupts arrive at other instructions),
and those of two machines are only if their float libraries give the same bits. One workload alone, as before:

    ./a9bench2 100000000 .
    ./a9bench2 -q -k rec_0c0750a0.bin -r 20000

    a9bench2 [-t both|on|off] [-s] [-c K] [-k STATE [-r N]] [-q] [INSTRUCTIONS [STATE_DIR]]

    -t      translated (on), interpreted (off), or one after the other in a process each (both, the default)
    -s      strict: the interpreter takes its safe points where translated code has them, so both runs are the same
            program instruction for instruction; the registers' and RAM's digests are printed and compared
    -c K    (a9bench2.check) the first K calls of every translated function also run in the interpreter, in a forked
            child, and are compared: the whole register file and every write, in order
    -k      a recorded call instead of the program from its entry (`rt/sh4_record.c` writes them in a port built with
            SH4_RECORD); -r how many times
    -q      without the float instructions' own timing
    A9B_PROF=1 in the environment: where the program counter is, sampled; `tools/profmap.py PROGRAM` names the functions
    SH4_TR_MISSES=FILE: the addresses where translated code handed over to the interpreter

## Building

    F="-DSH4_TR -DSH4_FAST_RAM -DSH4_SQ_INLINE -DSH4_FTRV_DIRECT"
    a9bench2/build.sh x86 a9bench2.x86 $F                               # clang-16 in the ct-port-arm image
    a9bench2/build.sh arm a9bench2 $F                                   # the same for the Cortex-A9, static
    a9bench2/build.sh arm a9bench2.locals $F -DSH4_TR_LOCALS
    a9bench2/build.sh arm a9bench2.check $F -DSH4_TR_CHECK
    GEN=gen-base a9bench2/build.sh arm a9bench2.base -DSH4_TR -DSH4_FAST_RAM -DSH4_NO_PAIR2   # gen-base: sh4tr.py --no-poly
    a9bench2/build.sh host NAME ...                                     # this machine's gcc

`-DSH4_TR_LOCALS`: a function's registers in locals (measured: no gain, see the top README). `FLOATLIB=host`:
`hostfloat.c` in `sa_numeric`'s place, to see what the five float instructions cost. `ORIG=1`: the port's own `sh4.c`.

`entry_ram.bin` and the recorded calls are the user's own data and stay out of the repository.
