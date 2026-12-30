# Taking the translated functions into the port

What `naomi-port` needs to run the game's functions that have no C as translated C instead of in the interpreter.
Tried on a private copy of the port at 961bcc4 (`porttree/`, not in this repository): the steps below, nothing else;
it boots, runs the attract mode and a drive (`notes/VALIDATION.md`, "In the port"). No change to
`tools/10-port/native_build.py`, `runner.c` or `hw.c` is needed.

## 1. The files

Into `port/runtime/`:

| file | from | what |
|---|---|---|
| `sh4_core.h`, `sh4.c` | `python3 tools/mk_core.py <the port's own port/runtime/sh4.c> <out dir>` | the port's interpreter split in two by its own text; `sh4.c` takes the old one's place. Run it again on every change of the port's `sh4.c`: it works on anchors and stops with the anchor's text when one is gone |
| `sh4_tr.h`, `sh4_tr.c`, `sh4_record.c` | `rt/` | what translated functions are written in; the check (empty without `SH4_TR_CHECK`); the recorder (empty without `SH4_RECORD`) |
| `sh4_tr_gen.h`, `sh4_tr_gen.c`, `tr_00.c` ... `tr_31.c` | `python3 tools/sh4tr.py 1ST_READ.BIN 0C020000 functions.txt <out dir> --units 32 --shdis <a folder with the decomp's shdis.py and toolpath.py> [--entries FILE]` | the translation: every function of `functions.txt`, the map, the functions' table |
| `sh4_tr_conf.h` | written by hand, two lines | `#define SH4_TR 1` and `#define SH4_FAST_RAM 1` (`sh4_core.h` includes it when it exists: the build passes no `-D` to the runtime's files) |

`mk_core.py` was written on the port's `sh4.c` of 961bcc4 and also splits that of ba7ecd8 (where `rd()` and `wr()`
have their own RAM case and `rd_other` / `wr_other`: taken as they are, made visible to the translated units, the
store queues' case added in line). With ba7ecd8's split and no new translation `a9bench2` gives the same results as
with 961bcc4's (`notes/VALIDATION.md`). The private copy of the port was built at 961bcc4 only.

**Since the first version** (same files, same names: taking the newer one is a copy of `rt/` and `gen/` again, and
`mk_core.py` run again): `sh4tr.py` writes a function with fmov once for each pair mode; `sh4_tr_conf.h` may also say
`#define SH4_FTRV_DIRECT 1` (FTRV reads the matrix in the register file) and `#define SH4_SQ_INLINE 1` (the store
queue's words in line: only with hw.c's `sq_kept` and `sq_fresh` made `uint32_t hw_sq_kept[2][8]` and
`uint32_t hw_sq_fresh[2]`, not static), and `#define SH4_TR_LOCALS 1` (registers in locals: measure first).
`notes/KERNEL.md` has what each gains.

## 2. `port/port.conf`

`RUNTIME` gets the new `.c` files: `sh4_tr.c sh4_record.c sh4_tr_gen.c tr_00.c ... tr_31.c`.

That is all. The build then takes 3 min 40 s instead of 1 min 20 s here: `native_build.py` compiles the runtime's
files one after the other (`for src in RUNTIME + NUMERIC: host_compile(src)`). Compiled eight at a time the 33 units
take 25 s; that loop is the one place worth changing.

## 3. What happens at run time

- **No table entry kind.** Translated code is entered by address. `sh4.c`'s loop (`sh4_run`, which
  `interp_call_n` now calls) looks the program counter up in `sh4_tr_map` before it interprets an instruction; a
  translated function calls another directly. So translation takes the interpreter's place wherever the interpreter
  ran: a function the table marks interpreted (no C, or its C excluded in `port/exclude.txt`), a function `go()` sends
  to the original (`how == 1`: the argument lists the interpreter cannot hand over, a call in pair mode), an
  interrupt handler.
- **A function with C is still called as C.** Calls and jumps out of translated code go through the interpreter's own
  `go()` (`sh4_go`) wherever the table has host C for the target, with the registers and `c.pc` as the interpreter
  has them there; `PORT_CHECK` decides as before. Where the table has no host C, `go()` is skipped (it would only
  set the pc): `sh4_tr_hc`, filled from `port_table` when the first code runs.
- **Translation as the fallback for C that is wrong:** put the function into `port/exclude.txt` as now. It was
  interpreted then; it is translated now.
- **`PORT_CHECK`'s referee is still the interpreter:** `check_call` keeps its own loop of `step()`.
- **Interrupts.** A safe point is `sh4_safe_point()`, which is `interp_safe_point()` after the instruction count is
  brought up to date. The interpreter takes one every 256 instructions (it counted loop turns before: a branch with
  its delay slot was one). Translated code takes one when the 256 are used up and it is at a function's entry, the
  target of a backward branch, a jump table's target or where a call came back: bounded by the longest straight
  piece of a function.
- **`interp_icount`** is brought up to date at safe points only (`sh4_icount_now()` is exact). `PND_STATS`, the
  exit line and `naomi_maple.c`'s message read it as before.
- **`SH4_PROF`** samples at safe points: translated code is seen at its safe points' addresses only.
- **Memory access.** With `SH4_FAST_RAM`, `rd()` and `wr()` have the RAM case in line (and `wr()` the store
  queues'); every other address goes to the port's own `rd()` and `wr()`, now functions of `sh4.c` (`sh4_rd_slow`,
  `sh4_wr_slow`), text unchanged. The interpreter uses the same.
- **The end of the run:** `interp_prof_write()`, which `runner.c` calls already, also writes the translation's counts.
- **The environment:** `SH4_TR=0` everything interpreted; `SH4_TR_STATS=1` a line at the end (instructions, how many
  of them the loop interpreted, entries into translated code); `SH4_TR_MISSES=FILE` the addresses where translated
  code handed over to the interpreter, with counts: give the file to `sh4tr.py --entries` and translate again.
- **Start-up:** when the first code is run the translated instruction words are compared with RAM (a checksum;
  the variables the program keeps between its functions are left out). If they differ everything is interpreted,
  with a line on stderr.

## 4. What must stay true

- `sh4_core.h` and the translated units are built from the same `sh4.c`, with the same flags. The statement an
  instruction is translated to is `sh4_exec_()` of `sh4_core.h`, which is `step()`'s body: a change to an
  instruction in the port's `sh4.c` reaches translated code by running `mk_core.py` and compiling again; the
  translator need not run.
- A function whose instruction words change at run time must not be translated. None of the 118 words the game
  changes in the code area (seen in a drive) is an instruction the translation holds; the start-up check would not
  see a later change.
- Translated code runs only at the addresses it was translated for (0x0C0xxxxx). The same code entered through a
  mirror (0x8C..., 0xAC...) is interpreted.
- Float: the translated units need `bf()` as `mk_core.py` writes it (a float read from the register file is opaque
  to the compiler) so that an operation on constants is done at run time, under the game's rounding. Without it
  clang folds it at compile time, rounding to nearest.

## 5. Checking it in the port

`a9bench2` checks translated code against the interpreter outside the port (see `a9bench2/README.md`). In the port
itself a build with `#define SH4_TR_CHECK 1` in `sh4_tr_conf.h` compares the first calls of every translated
function with the interpreter in a forked child; it needs `sh4_tr_check_child()` from the port (the child's own
copy of RAM at its three mirrors, as `pnd_check.c`'s child makes one). Not done here: the port's threads and devices
in a forked child are the port's to judge.

`SH4_RECORD` (`#define SH4_RECORD 1`, translation off) writes a function's entry state for `a9bench2 -k`:
`SH4_RECORD=0c072562+0c0752c0,DIR,200,2100` records the 201st call of each from frame 2100 on.
