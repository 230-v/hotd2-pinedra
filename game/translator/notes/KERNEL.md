# The model kernel: what the cheap exact improvements gain (2026-12-12)

The kernel family is the library's hand-written assembly at 0x0C071000-0x0C07B600. Measured on recorded calls of a
drive (`porttree/rec/d1/`, the 4th call of each routine from frame 1900 on), x86, clang-16, best of three, million
SH-4 instructions a second, translated:

| recorded call | interpreted | as it was | + store queue words in line, a pair move's two words at once, a copy of the function for each pair mode | + FTRV reads the matrix in place (`a9bench2`) | + registers in locals (`a9bench2.locals`) |
|---|---|---|---|---|---|
| FUN_0c072aa0 | 125 | 298 | 303 | 320 | 323 |
| FUN_0c0750a0 | 132 | 332 | 338 | 348 | 364 |
| FUN_0c072562 | 138 | 377 | 388 | 411 | 406 |
| FUN_0c0752c0 | 144 | 494 | 505 | 521 | 472 |
| FUN_0c075760 | 194 | 597 | 600 | 607 | 621 |

So 2 to 9 % together on this machine, nowhere near three times. The reason is in the same calls with the five float
instructions computed by cheap stand-ins (`FLOATLIB=host`, a measurement only): 809, 859, 901, 1,059 and 893 as it
was; 1,010, 961, 1,145, 1,167 and 902 improved (1 to 27 %); 1,023, 1,235, 1,098, 1,013 and 968 with locals. On x86
sa_numeric's default build (FTRV 68 ns, FIPR 23 ns) is 55 to 65 % of a translated kernel call, and nothing done to the
translation touches it. What the share is on the Cortex-A9, with that build's VFP and NEON bodies, only the device
says: `a9bench2` prints what one FTRV and FIPR cost and how many each call has.

Each improvement is exact and is in `tools/validate.sh`'s runs (`notes/VALIDATION.md`):

- **Store queue words in line** (`-DSH4_SQ_INLINE`): `hw_sq_store`'s two lines in `wr()`; hw.c then has its two arrays
  as `hw_sq_kept[2][8]` and `hw_sq_fresh[2]`. The flush stays hw.c's call: it is the port's work.
- **A pair move's two words at once** (always, with `SH4_FAST_RAM`): one RAM test for both words when both lie in RAM,
  else the two `rd()` or `wr()` calls as before.
- **A copy for each pair mode** (`sh4tr.py`, the default; `--no-poly` for none): a function with fmov instructions is
  written twice, once for each value of FPSCR.SZ; the mode is followed through `fschg`, and wherever the text does not
  give it (the entry, a label entered from outside, after a call, after FPSCR is loaded) the register file says which
  copy goes on. No fallback is needed: both copies are there. 1,021 of the 2,202 functions have fmov and are written
  twice (the ARM program grows from 13.4 to 17.0 MB).
- **FTRV in place** (`-DSH4_FTRV_DIRECT`): the matrix and the vector are handed to `sa_ftrv` where they lie in the
  register file.
- **The RAM test where the address is known:** a pc-relative load's address is a constant and its test was folded by
  the compiler from the start. For an address in a register nothing here removes the test; merging the tests of the
  loads off one pointer needs the translator to know each instruction's address expression, which it leaves to the
  interpreter's text. Not done.
- **Registers in locals** (`-DSH4_TR_LOCALS`, as before, now with the pair mode known): slower where a function
  calls much, up to a quarter faster in a loop without calls on x86 with cheap floats. x86 hides what registers kept
  in memory cost; the A9 may not. `a9bench2.locals` is there to be measured.

## No native versions

None was written. What FUN_0c072aa0 is, from its code: the loop over a lit strip's vertices, in pair mode, the next
vertex's loads woven into the current one's output. A strip's header gives the vertex count and whether the vertices
follow or are reached through an offset; per vertex: position through FTRV, one over w, the normal against the light
in fv12 (FIPR) and against a second vector in fv8 (FIPR) for the highlight, whose power is taken by a computed
branch into a table of multiplies between this function and the next, selected by r8 (0: none); then eight words to
the store queue through r6 (`fmov` pairs to `@-r6`, a word, `pref`); at a strip's end the next header, or `rts`.
A native version has to leave every register as the original does (its callers take values in whatever register the
assembly has them in), which makes it the same operations in the same order: what the translation with locals is.
What a hand-written one would add is the range tests gone (four pair loads and five store queue writes a vertex) and
no instruction accounting; and the float library's share stays. With the gains above measured at a few percent on the
only machine I can measure on, I did not spend the rest of this work on one routine by hand without knowing where
the A9's time goes; the device's numbers for the three programs and its FTRV and FIPR costs say that.

## What the recordings run

43 more recorded calls (11 kernel routines at four points: the attract mode from frames 1500 and 3000, a drive from
frames 1900 and 3000; `porttree/rec/a1`, `a2`, `d1`, `d2`), interpreted with `-DSH4_COVER`; a routine's instructions
that ran in any of its recorded calls (`tools/cover.py`):

| routine | recorded calls | of its instructions ran |
|---|---|---|
| FUN_0c072aa0 | 5 | 108 of 110 (98 %): not the vertices reached through an offset; the highlight's table is counted apart |
| FUN_0c0750a0 | 5 | 125 of 128 (98 %) |
| FUN_0c072562 | 5 | 372 of 427 (87 %) |
| FUN_0c0752c0 | 5 | 278 of 400 (70 %) |
| FUN_0c075760 | 5 | 192 of 192 |
| FUN_0c072900, FUN_0c0732c0, FUN_0c072e60 | 5, 5, 4 | 91 %, 100 %, 49 % |
| FUN_0c0751c0, nlObjPut_vtxcolbridge_spd_ofst_x, nl_objasm_transform_vtx_spd_ofst | 3, 5, 5 | 98 %, 88 %, 88 % |
