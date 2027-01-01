/* sh4_tr.h: the game's SH-4 functions translated to C over the interpreter's register file (tools/sh4tr.py writes the
   functions; this is what they are written in, and what sh4.c needs to enter them).

   A translated function is `void tr_<address>(void)`. It is entered with sh4c.pc at one of its labels (its entry first)
   and returns with sh4c.pc at the instruction that runs next, wherever that is: its caller's return address after an
   rts, or any address it cannot go on at itself (then the caller, and in the end sh4.c's loop, goes on from sh4c.pc,
   translated or interpreted). So the C stack only shortens the way; the register file says where the program is.

   Each instruction is the interpreter's own statement for it: X(pc, op) is sh4_exec_() of sh4_core.h, step()'s body,
   with the address and the instruction word as constants. Branches, calls and returns are written by the translator.

   -DSH4_TR          sh4.c enters translated code (without it this header only gives the budget)
   -DSH4_TR_LOCALS   a function keeps the register file in a local copy between its calls and exits (TR_LOAD at an entry
                     and after a call, TR_STORE before a call, a safe point and an exit); without it every instruction
                     reads and writes sh4c
   -DSH4_TR_CHECK    the check of translated calls against the interpreter (sh4_tr.c) */
#ifndef SH4_TR_H
#define SH4_TR_H
#include "sh4_core.h"

#define SH4_PERIOD 1024                          /* instructions between two safe points (256 in the interpreter's loop; a check cost some 200 of the ARM's instructions) */
#ifndef SH4_JIT
extern int sh4_budget;
#endif
extern int sh4_tr_on, sh4_tr_strict;
extern unsigned long long sh4_tr_entered, sh4_tr_stepped;
void sh4_tr_misses_write(void);
void sh4_safe_point(void);                       /* sh4.c: sh4c.pc must say where */
unsigned long long sh4_icount_now(void);
struct sh4_regs *sh4_regs_ptr(void);
int sh4_interp_until(u32 until, u32 sp, unsigned long limit);
typedef void (*sh4_tr_fn)(void);
void sh4_call_raw(u32 addr);
#ifdef SH4_COVER
extern unsigned char sh4_cover[0x80000];         /* the instructions the interpreter ran (sh4.c), a byte each, from 0x0C020000 on */
#endif
/* -DSH4_RECORD (sh4_record.c): SH4_RECORD=ADDR[+ADDR...],DIR[,SKIP[,FRAME]] in the environment writes, for each address,
   the register file and all of RAM as they are when the interpreter enters it for the (SKIP+1)th time (counted from frame
   FRAME on): DIR/rec_<addr>.bin */
#ifdef SH4_RECORD
extern int sh4_record_state;                     /* 0: the environment not read yet, 1: nothing (left) to record, 2: recording */
void sh4_record_init(void);
void sh4_record(u32 pc);
#endif

#ifdef SH4_TR
#include "sh4_tr_gen.h"                          /* SH4_TR_LO, SH4_TR_N: made by sh4tr.py */
/* a word for every instruction address of the translated range: the function to enter there (an index into sh4_tr_fns,
   0: none), whether that is a function's entry, and whether a safe point may be taken there */
extern const uint16_t sh4_tr_map[SH4_TR_N];
extern const sh4_tr_fn sh4_tr_fns[];
#define SH4_TR_IDX 0x1FFFu
#define SH4_TR_ENTRY 0x8000u
#define SH4_TR_CKPT 0x4000u
/* another game: besides the resident program, one of five code blocks lies at SH4_OV_LO (game.h GAME_BLOCK_AT). Each is an
   image translated on its own; sh4_ov_map, _fns and _n are those of the one in RAM now (_n 0: none, or not one of ours:
   interpreted). von_blocks.c changes them when the game's loader has run */
#ifdef GAME_BLOCK_AT
#define SH4_OV_LO GAME_BLOCK_AT
#else
#define SH4_OV_LO 0xFFFFFFF0u                    /* a game without code blocks (another game) */
#endif
#ifdef SH4_JIT                                   /* made while the game runs (sh4_jit.c) */
struct sh4_jit_regs { struct sh4_regs g; int budget; u32 *tab, *tabs[2]; u32 tmp[6]; float vec[8]; };
extern struct sh4_jit_regs sh4_jitc;             /* (sh4c is its beginning) */
#define sh4_budget sh4_jitc.budget
extern int sh4_ov_id;
const char *sh4_ov_name(int id);
int sh4_ov_at(u32 pc);
void *sh4_jit_at(u32 pc);
void sh4_jit_enter(void *f);
void sh4_jit_gone(void);
void sh4_jit_sub_gone(void);                     /* (GAME_SUB_AT) */
static inline sh4_tr_fn sh4_tr_at(u32 pc) { return (sh4_tr_fn)(uintptr_t)sh4_jit_at(pc); }
static inline int sh4_tr_ckpt(u32 pc) { (void)pc; return 1; }
#else
extern const uint16_t *sh4_ov_map;
extern const sh4_tr_fn *sh4_ov_fns;
extern u32 sh4_ov_n;
extern int sh4_ov_id;
const char *sh4_ov_name(int id);
int sh4_ov_at(u32 pc);                           /* the block at this address: sh4_ov_id, or 100 + the one beside it (GAME_SUB_AT) */
static inline unsigned sh4_tr_word(u32 pc)
{
    u32 i = (pc - SH4_TR_LO) >> 1;
    if (__builtin_expect(i < SH4_TR_N, 1)) return sh4_tr_map[i];
    i = (pc - SH4_OV_LO) >> 1;
    return i < sh4_ov_n ? sh4_ov_map[i] : SH4_TR_CKPT;
}
static inline sh4_tr_fn sh4_tr_fn_of(u32 pc, unsigned w)
{
    return ((pc - SH4_TR_LO) >> 1 < SH4_TR_N ? sh4_tr_fns : sh4_ov_fns)[w & SH4_TR_IDX];
}
static inline sh4_tr_fn sh4_tr_at(u32 pc) { unsigned w = sh4_tr_word(pc); return (w & SH4_TR_IDX) ? sh4_tr_fn_of(pc, w) : 0; }
static inline sh4_tr_fn sh4_tr_entry(u32 pc) { unsigned w = sh4_tr_word(pc); return (w & SH4_TR_ENTRY) ? sh4_tr_fn_of(pc, w) : 0; }
static inline int sh4_tr_ckpt(u32 pc) { return (sh4_tr_word(pc) & SH4_TR_CKPT) != 0; }
#endif
int sh4_tr_verify(void);                         /* the code in RAM is the code that was translated (sh4_tr_gen.c) */
/* a byte for every address of the range: 1 where the port's table has host C that go() calls (sh4.c fills it from the
   table when the first code is run; all 1 with SH4_TRACE, whose lines go() prints). A call or jump to an address with 0
   needs no go(): go() would look the address up, find nothing to call and set pc */
extern unsigned char sh4_tr_hc[SH4_TR_N];
#define TR_GO(T, KIND) do { u32 g_ = (T), i_ = (g_ - SH4_TR_LO) >> 1; if (__builtin_expect(i_ < SH4_TR_N ? sh4_tr_hc[i_] : ((g_ - SH4_OV_LO) >> 1) >= sh4_ov_n, 0)) sh4_go(g_, (KIND)); else sh4c.pc = g_; } while (0)
void sh4_tr_lost(u32 pc) __attribute__((noreturn));

#ifdef SH4_TR_CHECK
extern int sh4_tr_check_on;
int sh4_tr_check_due(u32 entry);
int sh4_tr_check_run(u32 entry);
#define TR_ENTRY_CHECK(PC) do { if (__builtin_expect(sh4_tr_check_on, 0) && sh4_tr_check_due(PC) && sh4_tr_check_run(PC)) return; } while (0)
#else
#define TR_ENTRY_CHECK(PC) ((void)0)
#endif
#ifdef SH4_JIT
#define sh4_tr_enter(f) sh4_jit_enter((void *)(uintptr_t)(f))
#else
#define sh4_tr_enter(f) (f)()
#endif

/* --- what the translated functions are written in -------------------------------------------------------------------- */
#if defined(__clang__) || (defined(__GNUC__) && __GNUC__ >= 15)
#define TR_TAIL(F) __attribute__((musttail)) return F()
#else
#define TR_TAIL(F) do { F(); return; } while (0)
#endif
#define X(pc, op) sh4_exec_(cp, (pc), (op), 0)
/* an instruction whose text looks at the pair mode (FPSCR.SZ), in a function written once for each mode: M is the mode
   the translator followed to here, which the register file has (sh4tr.py emit: the mode is the register file's wherever
   the text does not give it). The compiler then keeps the one form of the move. The check's build tests it. */
#ifdef SH4_TR_CHECK
#define XS(pc, op, M) do { if (c.sz != (M)) sh4_tr_lost(pc); sh4_exec_(cp, (pc), (op), 0); } while (0)
#else
#define XS(pc, op, M) do { if (c.sz != (M)) __builtin_unreachable(); sh4_exec_(cp, (pc), (op), 0); } while (0)
#endif
#define TR_BLOCK(n) (sh4_budget -= (n))

#ifdef SH4_TR_LOCALS
/* the register file in locals: L is the function's own copy; `c` in the instructions' text is L (cp names it) */
#define TR_FRAME struct sh4_regs L; struct sh4_regs *const cp = &L
#define TR_L3(i) L.r[i] = sh4c.r[i]; L.fr[i] = sh4c.fr[i]; L.xf[i] = sh4c.xf[i]
#define TR_LOAD do { TR_L3(0); TR_L3(1); TR_L3(2); TR_L3(3); TR_L3(4); TR_L3(5); TR_L3(6); TR_L3(7); TR_L3(8); TR_L3(9); TR_L3(10); TR_L3(11); \
    TR_L3(12); TR_L3(13); TR_L3(14); TR_L3(15); \
    L.t = sh4c.t; L.s = sh4c.s; L.q = sh4c.q; L.mq = sh4c.mq; L.srx = sh4c.srx; L.gbr = sh4c.gbr; L.mach = sh4c.mach; L.macl = sh4c.macl; \
    L.pr = sh4c.pr; L.pc = sh4c.pc; L.vbr = sh4c.vbr; L.fpul = sh4c.fpul; L.spc = sh4c.spc; L.ssr = sh4c.ssr; \
    L.sz = sh4c.sz; L.prec = sh4c.prec; L.frbit = sh4c.frbit; L.fpscr_rest = sh4c.fpscr_rest; } while (0)
#define TR_R(n) sh4c.r[n] = L.r[n]
#define TR_F(n) sh4c.fr[n] = L.fr[n]
#define TR_XF(n) sh4c.xf[n] = L.xf[n]
#define TR_S(f) sh4c.f = L.f
#define TR_STORE(W) do { W; } while (0)
#else
#define TR_FRAME
#define TR_LOAD ((void)0)
#define TR_STORE(W) ((void)0)
#endif

/* a safe point is due: the register file is in place and says where */
#ifdef PORT_DC
/* (the Dreamcast version: an interrupt is the game's own code, entered at VBR + 0x600: out of here, to the loop, which comes back to PC after its rte) */
#define TR_CK(PC, W) do { if (__builtin_expect(sh4_budget <= 0, 0)) { TR_STORE(W); sh4c.pc = (PC); sh4_safe_point(); if (__builtin_expect(sh4c.pc != (PC), 0)) return; } } while (0)
#else
#define TR_CK(PC, W) do { if (__builtin_expect(sh4_budget <= 0, 0)) { TR_STORE(W); sh4c.pc = (PC); sh4_safe_point(); } } while (0)
#endif
/* out of the function at PC (the instruction there is not one the translation continues with) */
#define TR_LEAVE(PC, W) do { TR_STORE(W); sh4c.pc = (PC); return; } while (0)
/* return: to T, the return address as it was before the delay slot */
#define TR_RTS(T, W) do { TR_STORE(W); sh4c.pc = (T); return; } while (0)
/* a call to the function at T, translated as F, coming back at RET: the interpreter's go() first (a function with host C
   is called there), then the translation; back here only when the program is at RET. (sh4c.pc is RET at go(), as in
   the interpreter after the delay slot.) */
#define TR_CALL(T, F, RET, W) do { TR_STORE(W); sh4c.pc = (RET); TR_GO((T), 1); if (sh4c.pc == (T)) F(); if (__builtin_expect(sh4c.pc != (RET), 0)) return; TR_LOAD; } while (0)
/* the same for a target only known when it runs */
#define TR_CALLD(T, RET, W) do { u32 t_ = (T); TR_STORE(W); sh4c.pc = (RET); TR_GO(t_, 1); if (sh4c.pc == t_) { sh4_tr_fn f_ = sh4_tr_entry(t_); if (f_) f_(); } \
    if (__builtin_expect(sh4c.pc != (RET), 0)) return; TR_LOAD; } while (0)
/* a branch out of the function to T, another function's entry translated as F (a tail call the compiler wrote as bra) */
#define TR_BRA_OUT(T, F, W) do { TR_STORE(W); sh4c.pc = (T); TR_TAIL(F); } while (0)
/* jmp and braf: the interpreter's go() (a host function is called and returned from), then wherever the program is.
   (sh4c.pc before go() is what the interpreter has there, the address after the delay slot: go() may ask where from) */
#define TR_JMPD(T, NEXT, W) do { u32 t_ = (T); TR_STORE(W); sh4c.pc = (NEXT); TR_GO(t_, 2); goto tr_dispatch; } while (0)
/* at tr_dispatch, after the switch over the function's own labels found none: another function's entry, or out */
#define TR_DISPATCH_OUT do { sh4_tr_fn f_ = sh4_tr_entry(sh4c.pc); if (f_) TR_TAIL(f_); return; } while (0)
#endif

#endif
