/* sh4_jit.c: the game's SH-4 code turned into the ARM's while the game runs, piece by piece, as it is first come to: a program built with this holds no code of the
   game's, only what is here. SH4_JIT in sh4_tr_conf.h; the rest of the runtime sees it through sh4_tr_at() and sh4_tr_enter() (sh4_tr.h), as it does the code that
   sh4tr.py writes beforehand. What an instruction does is the interpreter's text (sh4_core.h); SH4_TR_CHECK compares the two, call by call.

   In translated code r4 is the register file, r5 to r10 are R0 to R4 and R15, r11 is T, s16 to s31 are FR0 to FR15; the others are in the file. r0 to r3, ip, lr and s0 to s15 hold
   nothing from one instruction to the next. A piece is the code reached from an address by branches (not calls). Every piece runs in a frame of two words (r3, lr), pushed by its stub:
   so any piece can go on in the middle of another. A call is the ARM's own (bl to the stub), a return comes back with the SH-4's address in r0; the caller goes on if that is where it
   expects to be, or else returns itself, up to sh4.c's loop, which goes on from there. The pair mode (FPSCR.SZ) is known in every piece: each address has two places, one for each mode. */
#include "sh4_tr.h"
#ifdef SH4_JIT
#include <stddef.h>
#include <sys/mman.h>
_Static_assert(offsetof(struct sh4_regs, t) == 64 && offsetof(struct sh4_regs, fr) == 120 && offsetof(struct sh4_regs, sz) == 248, "the register file as the code has it");

#define ROOM (24u << 20)                         /* the code's: within a bl's reach */
#ifdef GAME_SUB_AT                               /* programs that lie beside a code block and change while it stays (von_blocks.c) */
#define SPAN ((GAME_SUB_END - (SH4_TR_LO & 0xFC000000u) + 0xFFFFFu) & ~0xFFFFFu)
#else
#define SPAN 0x400000u                           /* the addresses that can be translated: 4 MB from RAM's start on */
#endif
#define BASE (SH4_TR_LO & 0xFC000000u)
static u32 *buf, *out, *lim;
static u32 *tab[2];                              /* for each mode and address: the stub's place, 0 not there yet, 1 the interpreter's */
unsigned long sh4_jit_n, sh4_jit_words; unsigned long long sh4_jit_ns;
void __clear_cache(void *, void *);
#include <stdio.h>
#include <time.h>

/* --- the ARM's instructions ------------------------------------------------------------------------------------------ */
enum { AND, EOR, SUB, RSB, ADD, ADC, SBC, RSC, TST, TEQ, CMP, CMN, ORR, MOV, BIC, MVN };
enum { EQ, NE, CS, CC, MI, PL, VS, VC, HI, LS, GE, LT, GT, LE, AL };
enum { LSL, LSR, ASR, ROR };
#define CP 4
#define T 11
#define IP 12
#define SP 13
#define LR 14
static u32 cond_ = AL;
#define E(x) (*out++ = (cond_ << 28) | (x))
#define RAW(x) (*out++ = (x))
#define IF(cc) for (int once_ = (cond_ = (cc), 1); once_; once_ = 0, cond_ = AL)
static int enc(u32 v) { for (int i = 0; i < 16; i++) { u32 x = i ? (v << (2 * i)) | (v >> (32 - 2 * i)) : v; if (x < 256) return (i << 8) | (int)x; } return -1; }
static void R3(int op, int s, int d, int n, int m) { E((u32)op << 21 | (u32)s << 20 | (u32)n << 16 | (u32)d << 12 | (u32)m); }
static void RS(int op, int s, int d, int n, int m, int sh, int by) { E((u32)op << 21 | (u32)s << 20 | (u32)n << 16 | (u32)d << 12 | (u32)by << 7 | (u32)sh << 5 | (u32)m); }
static void RI(int op, int s, int d, int n, u32 v) { E(0x02000000u | (u32)op << 21 | (u32)s << 20 | (u32)n << 16 | (u32)d << 12 | (u32)enc(v)); }
static void RR(int d, int m, int sh, int by) { E(0x01A00010u | (u32)d << 12 | (u32)by << 8 | (u32)sh << 5 | (u32)m); }      /* shifted by a register */
static void movr(int d, int m) { if (d != m) R3(MOV, 0, d, 0, m); }
static void movi(int d, u32 v)
{
    if (enc(v) >= 0) RI(MOV, 0, d, 0, v);
    else if (enc(~v) >= 0) RI(MVN, 0, d, 0, ~v);
    else { E(0x03000000u | (v & 0xF000) << 4 | (u32)d << 12 | (v & 0xFFF)); if (v >> 16) E(0x03400000u | (v >> 12 & 0xF0000) | (u32)d << 12 | (v >> 16 & 0xFFF)); }
}
static void ldr(int d, int n, int off) { E(0x05100000u | (off >= 0 ? 1u << 23 : 0) | (u32)n << 16 | (u32)d << 12 | (u32)(off < 0 ? -off : off)); }
static void str(int d, int n, int off) { E(0x05000000u | (off >= 0 ? 1u << 23 : 0) | (u32)n << 16 | (u32)d << 12 | (u32)(off < 0 ? -off : off)); }
static u32 rel(const u32 *at, const u32 *to) { return (u32)(to - at - 2) & 0xFFFFFF; }
static void b(const u32 *to) { E(0x0A000000u | rel(out, to)); }
static void bl(const u32 *to) { E(0x0B000000u | rel(out, to)); }
#define PUSH(l) E(0x092D0000u | (l))
#define POP(l) E(0x08BD0000u | (l))
#define B(r) (1u << (r))
/* floats: s registers by number */
#define VD(d) (((u32)(d) & 1) << 22 | ((u32)(d) >> 1) << 12)
#define VN(n) (((u32)(n) & 1) << 7 | ((u32)(n) >> 1) << 16)
#define VM(m) (((u32)(m) & 1) << 5 | ((u32)(m) >> 1))
static void vldr(int s, int n, int off) { E(0x0D900A00u | VD(s) | (u32)n << 16 | (u32)off >> 2); }
static void vstr(int s, int n, int off) { E(0x0D800A00u | VD(s) | (u32)n << 16 | (u32)off >> 2); }
static void vldrd(int d, int n, int off) { E(0x0D900B00u | (u32)(d >> 4) << 22 | (u32)(d & 15) << 12 | (u32)n << 16 | (u32)off >> 2); }
static void vstrd(int d, int n, int off) { E(0x0D800B00u | (u32)(d >> 4) << 22 | (u32)(d & 15) << 12 | (u32)n << 16 | (u32)off >> 2); }
static void vmovd(int d, int m) { E(0x0EB00B40u | (u32)d << 12 | (u32)m); }
static void vmov_sr(int s, int r) { E(0x0E000A10u | VN(s) | (u32)r << 12); }
static void vmov_rs(int r, int s) { E(0x0E100A10u | VN(s) | (u32)r << 12); }
static void vmov_rrd(int r, int r2, int d) { E(0x0C500B10u | (u32)r2 << 16 | (u32)r << 12 | (u32)d); }
#define VMRS() E(0x0EF1FA10u)
#define FS(n) (16 + (n))

#define O(f) ((int)offsetof(struct sh4_jit_regs, f))
#define OR(n) (4 * (n))
#define OF(n) (120 + 4 * (n))
#define OX(n) (184 + 4 * (n))
#define OG(f) ((int)offsetof(struct sh4_regs, f))
static const signed char map[16] = { 5, 6, 7, 8, 9, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 10 };
static int rs(int n, int tmp) { if (map[n] >= 0) return map[n]; ldr(tmp, CP, OR(n)); return tmp; }
static int dst(int n) { return map[n] >= 0 ? map[n] : 3; }
static void wb(int n, int h) { if (map[n] < 0) str(h, CP, OR(n)); else movr(map[n], h); }

/* --- the parts every piece uses, made at the start ------------------------------------------------------------------- */
static u32 *t_spill, *t_load, *t_step, *t_ck, *t_pre, *t_jsr, *t_jmp, *t_link, *t_linkc, *t_exit_tail, *t_exit_call, *t_enter;
static u32 *v_xr[9], *v_xw[9], *v_flush, *v_fmac, *v_ftrv, *v_fipr, *v_fsca, *v_fsrra;
#ifdef SH4_TR_CHECK
static u32 *t_wlog[9];
__attribute__((used)) void sh4_jit_wlog(u32 a, u32 v, u32 w, u32 sz) { if (sz == 8) { sh4_wlog(a, 4, v); sh4_wlog(a + 4, 4, w); } else sh4_wlog(a, (int)sz, v); }
#endif
void sh4_xr1(void), sh4_xr2(void), sh4_xr4(void), sh4_xr8(void), sh4_xw1(void), sh4_xw2(void), sh4_xw4(void), sh4_xw8(void);
static u32 *veneer(void *f) { u32 *p = out; RAW(0xE51FF004u); RAW((u32)(uintptr_t)f); return p; }

static void c_step(u32 pc, u32 op) { c.pc = pc + 2; sh4_exec_(cp, pc, op, 0); }
static u32 c_fmac(u32 a, u32 b_, u32 d) { return interp_fmac(a, b_, d); }
static void c_ftrv(float *v) { float o[4]; if (SH4_FAST_V) pnd_ftrv_fast((const float *)c.xf, v, o); else sa_ftrv((const float *)c.xf, v, o); memcpy(v, o, sizeof o); }
static float c_fipr(const float *v) { return SH4_FAST_V ? pnd_fipr_fast(v, v + 4) : sa_fipr(v, v + 4); }
static void c_fsca(u32 a, float *o) { sa_fsca(a, o); }
static float c_fsrra(float x) { return sa_fsrra(x); }

#ifdef SH4_JIT_HANDS                             /* {address, routine}: written by hand (von_kernel.c), asked at the function's entry (von_tr.py) */
#define H(a, f) int f(void);
SH4_JIT_HANDS
#undef H
#define H(a, f) { a, f },
static const struct { u32 at; int (*f)(void); } hands[] = { SH4_JIT_HANDS };
static int (*hand_at(u32 pc))(void) { for (unsigned i = 0; i < sizeof hands / sizeof hands[0]; i++) if (hands[i].at == pc) {
#ifdef GAME_SUB_AT                               /* another of the programs that take turns there may have other code at this address: the routine's own begins with r14 pushed (HotD2: so in one of the six only) */
        if (pc - GAME_SUB_AT < GAME_SUB_END - GAME_SUB_AT && *(const unsigned short *)(uintptr_t)(pc | 0x80000000u) != 0x2FE6) return 0;
#endif
        return hands[i].f; } return 0; }
#else
static int (*hand_at(u32 pc))(void) { (void)pc; return 0; }
#endif
#ifndef GAME_BLOCK_LOADED
#define GAME_BLOCK_LOADED 1u
#endif
static int hc_at(u32 pc) { u32 i = (pc - SH4_TR_LO) >> 1; return i < SH4_TR_N ? sh4_tr_hc[i] : pc == GAME_BLOCK_LOADED; }
static int needs_pre(u32 pc, int call) { (void)call;
#ifdef SH4_TR_CHECK
    if (call) return 1;
#endif
    return hc_at(pc) || hand_at(pc); }
/* before a function that has something of the runtime's own at its entry: 1 when that has done it all */
static int c_pre(u32 pc)
{
    c.pc = pc;
    if (hc_at(pc)) { c.pc = c.pr; sh4_go(pc, 1); if (c.pc != pc) return 1; }
#ifdef SH4_TR_CHECK
    if (sh4_tr_check_on && sh4_tr_check_due(pc) && sh4_tr_check_run(pc)) return 1;
#endif
    int (*f)(void) = hand_at(pc);
    return f && f();
}
/* a call or jump to where no piece can be: the console's own routines (their places hold no code), or else the interpreter goes on there */
static u32 c_out(u32 pc) { c.pc = c.pr; sh4_go(pc, 1); return c.pc; }
static u32 *get(u32 pc, int s, int call);
static int mode_now(void) { return c.sz != 0; }
static u32 *c_jsr(u32 pc) { u32 *p = get(pc, mode_now(), 1); if (!p) { sh4_jitc.tmp[0] = pc; return t_exit_call; } return p; }
/* a branch or call whose piece was not there when it was written: made now, and the branch set to it. w: the words behind the bl: the address, the branch's place (+1: a call) */
static u32 *c_link(u32 *w)
{
    const u32 pc = w[0]; u32 *site = (u32 *)(uintptr_t)(w[1] & ~3u); const int call = w[1] & 1;
    u32 *p = get(pc, mode_now(), call);
    if (!p) { sh4_jitc.tmp[0] = pc; return call ? t_exit_call : t_exit_tail; }
    if (call || !needs_pre(pc, 0)) {
        u32 *to = call ? p : p + 1;
        *site = (*site & 0xFF000000u) | rel(site, to); __clear_cache(site, site + 1);
        return to;
    }
    w[-1] = 0xEA000000u | rel(w - 1, p); w[-2] = 0xE8BD0000u | B(3) | B(LR); __clear_cache(w - 2, w);
    return w - 2;
}
static void parts(void)
{
    static void *const xr[4] = { sh4_xr1, sh4_xr2, sh4_xr4, sh4_xr8 }, *const xw[4] = { sh4_xw1, sh4_xw2, sh4_xw4, sh4_xw8 };
    u32 *v_step, *v_safe, *v_prec, *v_jsr, *v_linkc, *v_out;
    for (int i = 0; i < 4; i++) v_xr[1 << i] = veneer(xr[i]), v_xw[1 << i] = veneer(xw[i]);
    v_flush = veneer(hw_sq_flush_interp); v_fmac = veneer(c_fmac); v_ftrv = veneer(c_ftrv); v_fipr = veneer(c_fipr); v_fsca = veneer(c_fsca); v_fsrra = veneer(c_fsrra);
    v_step = veneer(c_step); v_safe = veneer(sh4_safe_point); v_prec = veneer(c_pre); v_jsr = veneer(c_jsr); v_linkc = veneer(c_link); v_out = veneer(c_out);
    /* the registers to the file, and back (r0 to r2 kept; back also sets which of the two tables is in use) */
    t_spill = out; E(0x08840000u | B(5) | B(6) | B(7) | B(8) | B(9)); str(10, CP, OR(15)); str(T, CP, OG(t)); RI(ADD, 0, IP, CP, OF(0)); E(0x0C800B10u | IP << 16 | 8 << 12); R3(MOV, 0, 15, 0, LR);
    t_load = out; E(0x08940000u | B(5) | B(6) | B(7) | B(8) | B(9)); ldr(10, CP, OR(15)); ldr(T, CP, OG(t)); RI(ADD, 0, IP, CP, OF(0)); E(0x0C900B10u | IP << 16 | 8 << 12);
    ldr(3, CP, OG(sz)); RS(ADD, 0, 3, CP, 3, LSL, 2); ldr(3, 3, O(tabs)); str(3, CP, O(tab)); R3(MOV, 0, 15, 0, LR);
    /* one instruction as the interpreter has it: r0 its address, r1 its word */
    t_step = out; PUSH(B(3) | B(LR)); bl(t_spill); bl(v_step); bl(t_load); POP(B(3) | B(15));
    /* a safe point at r0 (in a piece's frame): the interrupt may have gone elsewhere */
    t_ck = out; PUSH(B(0) | B(LR)); bl(t_spill); str(0, CP, OG(pc)); bl(v_safe); bl(t_load); ldr(0, CP, OG(pc)); POP(B(1) | B(LR)); R3(CMP, 1, 0, 0, 1); IF(EQ) E(0x012FFF10u | LR); POP(B(3) | B(15));
    t_pre = out; PUSH(B(3) | B(LR)); bl(t_spill); bl(v_prec); bl(t_load); POP(B(3) | B(15));
    /* a call to r0, a jump to r0 */
    { u32 *slow, *j; t_jsr = out; RI(SUB, 0, 1, 0, BASE); RI(CMP, 1, 0, 1, SPAN); j = out; IF(CS) b(out); ldr(IP, CP, O(tab)); E(0x07900000u | IP << 16 | IP << 12 | 1 << 7 | 1); RI(CMP, 1, 0, IP, 1); IF(HI) E(0x012FFF10u | IP);
      slow = out; *j = (*j & 0xFF000000u) | rel(j, slow); PUSH(B(0) | B(LR)); bl(v_jsr); movr(IP, 0); POP(B(0) | B(LR)); E(0x012FFF10u | IP); }
    t_jmp = out; POP(B(3) | B(LR)); b(t_jsr);
    t_link = out; movr(0, LR); bl(v_linkc); E(0x012FFF10u);
    t_linkc = out; PUSH(B(IP) | B(LR)); movr(0, LR); bl(v_linkc); POP(B(IP) | B(LR)); movr(LR, IP); E(0x012FFF10u);
    t_exit_tail = out; POP(B(3) | B(LR));
    t_exit_call = out; PUSH(B(3) | B(LR)); bl(t_spill); ldr(0, CP, O(tmp)); bl(v_out); bl(t_load); POP(B(3) | B(15));
    /* from C: r0 the stub */
    t_enter = out; PUSH(0x4FF8u); E(0x0D2D0B10u | 8 << 12); movi(CP, (u32)(uintptr_t)&sh4_jitc); movr(1, 0); bl(t_load); E(0x012FFF30u | 1); str(0, CP, OG(pc)); bl(t_spill); E(0x0CBD0B10u | 8 << 12); POP(0x8FF8u);
#ifdef SH4_TR_CHECK
    { u32 *v = veneer(sh4_jit_wlog); for (int i = 1; i <= 8; i *= 2) { t_wlog[i] = out; PUSH(0x500Fu); E(0x0D2D0B10u); movi(3, (u32)i); bl(v); E(0x0CBD0B10u); POP(0x900Fu); } }
#endif
}

/* --- one instruction ------------------------------------------------------------------------------------------------- */
static int fcc = -1;                             /* the ARM's condition that says T is 1, when the instruction before left it in the flags */
static u32 now_pc;
static void step1(u32 pc, u32 op) { movi(0, pc); movi(1, op); bl(t_step); }
static void set_t(int cc) { RI(MOV, 0, T, 0, 0); IF(cc) RI(MOV, 0, T, 0, 1); fcc = cc; }
/* the address is in r0: RAM, or else through the runtime, which gives the place to use instead */
static void chk_(void)
{
#if PORT_RAM_SIZE == 0x02000000u
    E(0x07E50050u | IP << 12 | 25 << 7); RI(CMP, 1, 0, IP, 6);
#else
    E(0x07E40050u | IP << 12 | 26 << 7); RI(CMP, 1, 0, IP, 3);
#endif
}
static void addr(int base, int off) { if (!off) movr(0, base); else RI(off < 0 ? SUB : ADD, 0, 0, base, (u32)(off < 0 ? -off : off)); }
static void load(int d, int sz, int sign)
{
    chk_(); IF(NE) bl(v_xr[sz]);
    if (sz == 4) ldr(d, 0, 0);
    else if (sz == 2) E(0x01D000B0u | (sign ? 0x40u : 0) | (u32)d << 12);
    else if (sign) E(0x01D000D0u | (u32)d << 12);
    else E(0x05D00000u | (u32)d << 12);
}
static void store(int v, int sz)
{
#ifdef SH4_TR_CHECK
    movr(1, v); bl(t_wlog[sz]);
#endif
    chk_(); IF(NE) { movr(1, v); bl(v_xw[sz]); }
    if (sz == 4) str(v, 0, 0); else if (sz == 2) E(0x01C000B0u | (u32)v << 12); else E(0x05C00000u | (u32)v << 12);
}
static void fload(int s) { chk_(); IF(NE) bl(v_xr[4]); vldr(s, 0, 0); }
static void fstore(int s)
{
#ifdef SH4_TR_CHECK
    vmov_rs(1, s); bl(t_wlog[4]);
#endif
    chk_(); IF(NE) { vmov_rs(1, s); bl(v_xw[4]); } vstr(s, 0, 0);
}
/* pairs: an even number is FR's own place (d8 on), an odd one the other bank's, in the file */
static int pair(int k, int tmp) { if (!(k & 1)) return 8 + k / 2; vldrd(tmp, CP, OX(k & 14)); return tmp; }
static void pload(int k) { chk_(); IF(NE) bl(v_xr[8]); int d = k & 1 ? 0 : 8 + k / 2; vldrd(d, 0, 0); if (k & 1) vstrd(d, CP, OX(k & 14)); }
static void pstore(int k)
{
    int d = pair(k, 0);
#ifdef SH4_TR_CHECK
    vmov_rrd(1, 2, d); bl(t_wlog[8]);
#endif
    chk_(); IF(NE) { vmov_rrd(1, 2, d); bl(v_xw[8]); } vstrd(d, 0, 0);
}
static void addri(int d, int n, int v) { if (v < 0) RI(SUB, 0, d, n, (u32)-v); else RI(ADD, 0, d, n, (u32)v); }

/* returns 0 for a word that is no instruction here (left to the interpreter) */
static int one(u32 pc, u32 op, int s)
{
    const int n = (op >> 8) & 15, m = (op >> 4) & 15, lo4 = op & 15; const u32 lo8 = op & 255, hi = op >> 12; int a, d, e;
    fcc = -1;
    switch (hi) {
    case 0:
        if (lo8 == 0x83) { movr(0, rs(n, 2)); RS(MOV, 0, IP, 0, 0, LSR, 26); RI(CMP, 1, 0, IP, 0x38); IF(EQ) bl(v_flush); RAW(0xF5D0F000u); return 1; }      /* (a store queue is sent; RAM: a hint) */
        if (op == 0x0009 || (lo4 == 3 && (m == 9 || m == 0xa || m == 0xb))) return 1;
        if (op == 0x0008) { RI(MOV, 0, T, 0, 0); return 1; }
        if (op == 0x0018) { RI(MOV, 0, T, 0, 1); return 1; }
        if (op == 0x0028) { movi(0, 0); str(0, CP, OG(mach)); str(0, CP, OG(macl)); return 1; }
        if (op == 0x0019) { RI(MOV, 0, T, 0, 0); str(T, CP, OG(q)); str(T, CP, OG(mq)); return 1; }
        if (lo8 == 0x12 || lo8 == 0x22 || lo8 == 0x0a || lo8 == 0x1a || lo8 == 0x2a || lo8 == 0x5a) {
            d = dst(n); ldr(d, CP, lo8 == 0x12 ? OG(gbr) : lo8 == 0x22 ? OG(vbr) : lo8 == 0x0a ? OG(mach) : lo8 == 0x1a ? OG(macl) : lo8 == 0x2a ? OG(pr) : OG(fpul)); wb(n, d); return 1; }
        if (lo8 == 0x29) { wb(n, T); return 1; }
        if (lo8 == 0x02) {       /* stc sr */
            movi(IP, (u32)(uintptr_t)&port_sr); ldr(0, IP, 0); RI(BIC, 0, 0, 0, 0x300); RI(BIC, 0, 0, 0, 3); R3(ORR, 0, 0, 0, T);
            ldr(1, CP, OG(s)); RS(ORR, 0, 0, 0, 1, LSL, 1); ldr(1, CP, OG(q)); RS(ORR, 0, 0, 0, 1, LSL, 8); ldr(1, CP, OG(mq)); RS(ORR, 0, 0, 0, 1, LSL, 9); wb(n, 0); return 1; }
        if (lo8 == 0xc3) { addr(rs(n, 2), 0); store(map[0], 4); return 1; }
        if (lo4 >= 4 && lo4 <= 6) { a = rs(n, 2); R3(ADD, 0, 0, a, map[0]); store(rs(m, 1), lo4 == 4 ? 1 : lo4 == 5 ? 2 : 4); return 1; }
        if (lo4 == 7) { a = rs(n, 1); e = rs(m, 2); E(0x00000090u | 0u << 16 | (u32)e << 8 | (u32)a); str(0, CP, OG(macl)); return 1; }
        if (lo4 >= 0xc && lo4 <= 0xe) { a = rs(m, 2); R3(ADD, 0, 0, a, map[0]); d = dst(n); load(d, lo4 == 0xc ? 1 : lo4 == 0xd ? 2 : 4, 1); wb(n, d); return 1; }
        break;
    case 1: addr(rs(n, 2), lo4 * 4); store(rs(m, 1), 4); return 1;
    case 2:
        if (lo4 <= 2) { addr(rs(n, 2), 0); store(rs(m, 1), 1 << lo4); return 1; }
        if (lo4 >= 4 && lo4 <= 6) {
            const int sz = 1 << (lo4 - 4); a = rs(n, 2); addr(a, -sz);
            if (m == n) { movr(1, a); wb(n, 0); store(1, sz); } else { wb(n, 0); store(rs(m, 1), sz); }
            return 1; }
        if (lo4 == 7) { a = rs(n, 1); e = rs(m, 2); RS(MOV, 0, 0, 0, a, LSR, 31); str(0, CP, OG(q)); RS(MOV, 0, IP, 0, e, LSR, 31); str(IP, CP, OG(mq)); R3(EOR, 0, T, 0, IP); return 1; }
        a = rs(n, 1); e = rs(m, 2);
        if (lo4 == 8) { R3(TST, 1, 0, a, e); set_t(EQ); return 1; }
        if (lo4 == 9 || lo4 == 0xa || lo4 == 0xb) { d = dst(n); R3(lo4 == 9 ? AND : lo4 == 0xa ? EOR : ORR, 0, d, a, e); wb(n, d); return 1; }
        if (lo4 == 0xc) { R3(EOR, 0, 0, a, e); RI(TST, 1, 0, 0, 0xFF); IF(NE) { RI(TST, 1, 0, 0, 0xFF00); } IF(NE) { RI(TST, 1, 0, 0, 0xFF0000); } IF(NE) { RI(TST, 1, 0, 0, 0xFF000000u); } set_t(EQ); return 1; }
        if (lo4 == 0xd) { d = dst(n); RS(MOV, 0, IP, 0, a, LSR, 16); RS(ORR, 0, d, IP, e, LSL, 16); wb(n, d); return 1; }
        if (lo4 == 0xe) { E(0x06FF0070u | 0 << 12 | (u32)a); E(0x06FF0070u | IP << 12 | (u32)e); E(0x00000090u | 0 << 16 | IP << 8 | 0); str(0, CP, OG(macl)); return 1; }
        if (lo4 == 0xf) { E(0x01600080u | 0 << 16 | (u32)e << 8 | (u32)a); str(0, CP, OG(macl)); return 1; }
        break;
    case 3:
        a = rs(n, 1); e = rs(m, 2); d = dst(n);
        if (lo4 == 0) { R3(CMP, 1, 0, a, e); set_t(EQ); return 1; }
        if (lo4 == 2) { R3(CMP, 1, 0, a, e); set_t(CS); return 1; }
        if (lo4 == 3) { R3(CMP, 1, 0, a, e); set_t(GE); return 1; }
        if (lo4 == 6) { R3(CMP, 1, 0, a, e); set_t(HI); return 1; }
        if (lo4 == 7) { R3(CMP, 1, 0, a, e); set_t(GT); return 1; }
        if (lo4 == 4) {      /* div1: with the old Q equal to M the divisor is taken off, else added; Q = the bit shifted out ^ the borrow or carry ^ M, T = Q == M */
            ldr(0, CP, OG(q)); ldr(IP, CP, OG(mq)); R3(CMP, 1, 0, 0, IP);
            movr(0, e); RS(MOV, 0, 3, 0, a, LSR, 31); str(3, CP, O(tmp) + 4); RS(ORR, 0, 1, T, a, LSL, 1);
            u32 *j = out; IF(NE) b(out);
            R3(SUB, 1, 1, 1, 0); RI(MOV, 0, 0, 0, 0); IF(CC) RI(MOV, 0, 0, 0, 1);
            u32 *k = out; b(out); *j = (*j & 0xFF000000u) | rel(j, out);
            R3(ADD, 1, 1, 1, 0); RI(MOV, 0, 0, 0, 0); IF(CS) RI(MOV, 0, 0, 0, 1);
            *k = (*k & 0xFF000000u) | rel(k, out);
            ldr(3, CP, O(tmp) + 4); R3(EOR, 0, 0, 0, 3); RI(EOR, 0, T, 0, 1); R3(EOR, 0, 0, 0, IP); str(0, CP, OG(q)); wb(n, 1); return 1; }
        if (lo4 == 5 || lo4 == 0xd) { E((lo4 == 5 ? 0x00800090u : 0x00C00090u) | IP << 16 | 0 << 12 | (u32)e << 8 | (u32)a); str(0, CP, OG(macl)); str(IP, CP, OG(mach)); return 1; }
        if (lo4 == 8 || lo4 == 0xc) { R3(lo4 == 8 ? SUB : ADD, 0, d, a, e); wb(n, d); return 1; }
        if (lo4 == 0xa) { RI(RSB, 1, IP, T, 0); R3(SBC, 1, d, a, e); wb(n, d); set_t(CC); fcc = -1; return 1; }
        if (lo4 == 0xe) { RI(CMP, 1, 0, T, 1); R3(ADC, 1, d, a, e); wb(n, d); set_t(CS); fcc = -1; return 1; }
        if (lo4 == 0xb || lo4 == 0xf) { R3(lo4 == 0xb ? SUB : ADD, 1, d, a, e); wb(n, d); set_t(VS); fcc = -1; return 1; }
        break;
    case 4:
        if (lo4 == 0xc || lo4 == 0xd) {
            a = rs(n, 1); e = rs(m, 2); d = dst(n); const int k = lo4 == 0xc ? ASR : LSR;
            RI(AND, 0, IP, e, 31); RI(CMP, 1, 0, e, 0); movr(0, a); IF(LT) RI(RSB, 0, IP, IP, 32); IF(GE) RR(0, 0, LSL, IP); IF(LT) RR(0, 0, k, IP); movr(d, 0); wb(n, d); return 1; }
        if (lo8 == 0x0a || lo8 == 0x1a || lo8 == 0x2a || lo8 == 0x5a || lo8 == 0x1e || lo8 == 0x2e) {
            str(rs(n, 1), CP, lo8 == 0x0a ? OG(mach) : lo8 == 0x1a ? OG(macl) : lo8 == 0x2a ? OG(pr) : lo8 == 0x5a ? OG(fpul) : lo8 == 0x1e ? OG(gbr) : OG(vbr)); return 1; }
        if (lo8 == 0x02 || lo8 == 0x12 || lo8 == 0x22 || lo8 == 0x52 || lo8 == 0x13) {
            a = rs(n, 2); addr(a, -4); wb(n, 0); ldr(1, CP, lo8 == 0x02 ? OG(mach) : lo8 == 0x12 ? OG(macl) : lo8 == 0x22 ? OG(pr) : lo8 == 0x52 ? OG(fpul) : OG(gbr)); store(1, 4); return 1; }
        if (lo8 == 0x06 || lo8 == 0x16 || lo8 == 0x26 || lo8 == 0x56 || lo8 == 0x17) {
            a = rs(n, 2); movr(0, a); load(1, 4, 0); d = dst(n); if (map[n] < 0) ldr(d, CP, OR(n)); RI(ADD, 0, d, d, 4); wb(n, d);
            str(1, CP, lo8 == 0x06 ? OG(mach) : lo8 == 0x16 ? OG(macl) : lo8 == 0x26 ? OG(pr) : lo8 == 0x56 ? OG(fpul) : OG(gbr)); return 1; }
        if (lo8 == 0x0e) {       /* ldc sr; the other bank of r0 to r7: the long way */
            movr(0, rs(n, 1)); movi(IP, (u32)(uintptr_t)&port_sr); ldr(1, IP, 0); R3(EOR, 0, 1, 1, 0); RI(TST, 1, 0, 1, 0x20000000u);
            u32 *j = out; IF(EQ) b(out);
            step1(pc, op);
            u32 *k = out; b(out); *j = (*j & 0xFF000000u) | rel(j, out);
            RI(BIC, 0, 1, 0, 0x300); RI(BIC, 0, 1, 1, 3); str(1, IP, 0); RI(AND, 0, T, 0, 1);
            RS(MOV, 0, 1, 0, 0, LSR, 1); RI(AND, 0, 1, 1, 1); str(1, CP, OG(s)); RS(MOV, 0, 1, 0, 0, LSR, 8); RI(AND, 0, 1, 1, 1); str(1, CP, OG(q));
            RS(MOV, 0, 1, 0, 0, LSR, 9); RI(AND, 0, 1, 1, 1); str(1, CP, OG(mq));
            *k = (*k & 0xFF000000u) | rel(k, out); fcc = -1; return 1; }
        if (lo8 == 0x11 || lo8 == 0x15) { RI(CMP, 1, 0, rs(n, 1), 0); set_t(lo8 == 0x11 ? GE : GT); return 1; }
        if (lo8 == 0x10) { a = rs(n, 1); d = dst(n); RI(SUB, 1, d, a, 1); wb(n, d); set_t(EQ); return 1; }
        if (lo8 == 0x00 || lo8 == 0x20 || lo8 == 0x01 || lo8 == 0x21 || lo8 == 0x04 || lo8 == 0x05 || lo8 == 0x24 || lo8 == 0x25 ||
            lo8 == 0x08 || lo8 == 0x09 || lo8 == 0x18 || lo8 == 0x19 || lo8 == 0x28 || lo8 == 0x29) {
            a = rs(n, 1); d = dst(n);
            switch (lo8) {
            case 0x08: RS(MOV, 0, d, 0, a, LSL, 2); break; case 0x18: RS(MOV, 0, d, 0, a, LSL, 8); break; case 0x28: RS(MOV, 0, d, 0, a, LSL, 16); break;
            case 0x09: RS(MOV, 0, d, 0, a, LSR, 2); break; case 0x19: RS(MOV, 0, d, 0, a, LSR, 8); break; case 0x29: RS(MOV, 0, d, 0, a, LSR, 16); break;
            case 0x00: case 0x20: RS(MOV, 0, T, 0, a, LSR, 31); RS(MOV, 0, d, 0, a, LSL, 1); break;
            case 0x01: RI(AND, 0, T, a, 1); RS(MOV, 0, d, 0, a, LSR, 1); break;
            case 0x21: RI(AND, 0, T, a, 1); RS(MOV, 0, d, 0, a, ASR, 1); break;
            case 0x04: RS(MOV, 0, T, 0, a, LSR, 31); RS(MOV, 0, d, 0, a, ROR, 31); break;
            case 0x05: RI(AND, 0, T, a, 1); RS(MOV, 0, d, 0, a, ROR, 1); break;
            case 0x24: movr(0, a); RS(ORR, 0, d, T, a, LSL, 1); RS(MOV, 0, T, 0, 0, LSR, 31); break;
            case 0x25: movr(0, a); RS(MOV, 0, IP, 0, 0, LSR, 1); RS(ORR, 0, d, IP, T, LSL, 31); RI(AND, 0, T, 0, 1); break;
            }
            wb(n, d); return 1; }
        break;
    case 5: addr(rs(m, 2), lo4 * 4); d = dst(n); load(d, 4, 0); wb(n, d); return 1;
    case 6:
        if (lo4 <= 2) { addr(rs(m, 2), 0); d = dst(n); load(d, 1 << lo4, 1); wb(n, d); return 1; }
        if (lo4 >= 4 && lo4 <= 6) {
            const int sz = 1 << (lo4 - 4); movr(0, rs(m, 2)); d = dst(n); load(d, sz, 1);
            if (n != m) { if (map[m] >= 0) RI(ADD, 0, map[m], map[m], (u32)sz); else { ldr(2, CP, OR(m)); RI(ADD, 0, 2, 2, (u32)sz); str(2, CP, OR(m)); } }
            wb(n, d); return 1; }
        a = rs(m, 1); d = dst(n);
        switch (lo4) {
        case 3: wb(n, a); return 1;
        case 7: R3(MVN, 0, d, 0, a); break;
        case 8: E(0x06BF0FB0u | 0 << 12 | (u32)a); E(0x06800010u | 0 << 16 | (u32)d << 12 | (u32)a); break;
        case 9: RS(MOV, 0, d, 0, a, ROR, 16); break;
        case 0xa: RI(RSB, 1, IP, T, 0); RI(RSC, 1, d, a, 0); set_t(CC); fcc = -1; break;
        case 0xb: RI(RSB, 0, d, a, 0); break;
        case 0xc: E(0x06EF0070u | (u32)d << 12 | (u32)a); break;
        case 0xd: E(0x06FF0070u | (u32)d << 12 | (u32)a); break;
        case 0xe: E(0x06AF0070u | (u32)d << 12 | (u32)a); break;
        case 0xf: E(0x06BF0070u | (u32)d << 12 | (u32)a); break;
        }
        wb(n, d); return 1;
    case 7: a = rs(n, 1); d = dst(n); addri(d, a, s8(lo8)); wb(n, d); return 1;
    case 8:
        if (n == 0 || n == 1) { addr(rs(m, 2), lo4 << n); store(map[0], 1 << n); return 1; }
        if (n == 4 || n == 5) { addr(rs(m, 2), lo4 << (n - 4)); load(map[0], 1 << (n - 4), 1); return 1; }
        if (n == 8) { const s32 v = s8(lo8); if (v < 0) RI(CMN, 1, 0, map[0], (u32)-v); else RI(CMP, 1, 0, map[0], (u32)v); set_t(EQ); return 1; }
        break;
    case 9: d = dst(n); movi(d, (u32)s16(rd(pc + 4 + lo8 * 2, 2))); wb(n, d); return 1;
    case 0xd: d = dst(n); movi(IP, ((pc & ~3u) + 4 + lo8 * 4) | 0x80000000u); ldr(d, IP, 0); wb(n, d); return 1;      /* (from memory each time: the exception code, a thread switch keep things that change among their constants) */
    case 0xe: d = dst(n); movi(d, (u32)s8(lo8)); wb(n, d); return 1;
    case 0xc:
        if (n <= 2 || (n >= 4 && n <= 6)) { const u32 o = lo8 << (n & 3); ldr(2, CP, OG(gbr)); if (enc(o) >= 0) RI(ADD, 0, 0, 2, o); else { movi(0, o); R3(ADD, 0, 0, 0, 2); }
            if (n <= 2) store(map[0], 1 << n); else load(map[0], 1 << (n - 4), 1); return 1; }
        if (n == 7) { movi(map[0], (pc & ~3u) + 4 + lo8 * 4); return 1; }
        if (n == 8) { RI(TST, 1, 0, map[0], lo8); set_t(EQ); return 1; }
        if (n == 9 || n == 0xa || n == 0xb) { RI(n == 9 ? AND : n == 0xa ? EOR : ORR, 0, map[0], map[0], lo8); return 1; }
        break;
    case 0xf:
        if (op == 0xF3FD) { movi(0, s ? 0 : 1); str(0, CP, OG(sz)); ldr(0, CP, O(tabs) + (s ? 0 : 4)); str(0, CP, O(tab)); return 1; }
        if (op == 0xFBFD) {      /* the banks change places */
            RI(ADD, 0, IP, CP, OX(0)); E(0x0C900B10u | IP << 16); E(0x0C800B10u | IP << 16 | 8 << 12); for (int i = 0; i < 8; i++) vmovd(8 + i, i);
            ldr(0, CP, OG(frbit)); RI(EOR, 0, 0, 0, 1); str(0, CP, OG(frbit)); return 1; }
        switch (lo4) {
        case 0: E(0x0E300A00u | VD(FS(n)) | VN(FS(n)) | VM(FS(m))); return 1;
        case 1: E(0x0E300A40u | VD(FS(n)) | VN(FS(n)) | VM(FS(m))); return 1;
        case 2: E(0x0E200A00u | VD(FS(n)) | VN(FS(n)) | VM(FS(m))); return 1;
        case 3: E(0x0E800A00u | VD(FS(n)) | VN(FS(n)) | VM(FS(m))); return 1;
        case 4: case 5: E(0x0EB40A40u | VD(FS(n)) | VM(FS(m))); VMRS(); set_t(lo4 == 4 ? EQ : GT); return 1;
        case 0xe: vmov_rs(0, FS(0)); vmov_rs(1, FS(m)); vmov_rs(2, FS(n)); bl(v_fmac); vmov_sr(FS(n), 0); return 1;
        case 0xc: if (!s) { if (n != m) E(0x0EB00A40u | VD(FS(n)) | VM(FS(m))); return 1; }
            d = pair(m, 0); if (n & 1) vstrd(d, CP, OX(n & 14)); else if (d != 8 + n / 2) vmovd(8 + n / 2, d); return 1;
        case 6: a = rs(m, 2); R3(ADD, 0, 0, a, map[0]); if (s) pload(n); else fload(FS(n)); return 1;
        case 8: addr(rs(m, 2), 0); if (s) pload(n); else fload(FS(n)); return 1;
        case 9: addr(rs(m, 2), 0); if (s) pload(n); else fload(FS(n));
            if (map[m] >= 0) RI(ADD, 0, map[m], map[m], s ? 8 : 4); else { ldr(2, CP, OR(m)); RI(ADD, 0, 2, 2, s ? 8 : 4); str(2, CP, OR(m)); } return 1;
        case 7: a = rs(n, 2); R3(ADD, 0, 0, a, map[0]); if (s) pstore(m); else fstore(FS(m)); return 1;
        case 0xa: addr(rs(n, 2), 0); if (s) pstore(m); else fstore(FS(m)); return 1;
        case 0xb: addr(rs(n, 2), s ? -8 : -4); wb(n, 0); if (s) pstore(m); else fstore(FS(m)); return 1;
        case 0xd:
            switch (m) {
            case 0: vldr(FS(n), CP, OG(fpul)); return 1;
            case 1: vstr(FS(n), CP, OG(fpul)); return 1;
            case 2: vldr(0, CP, OG(fpul)); E(0x0EB80AC0u | VD(FS(n)) | VM(0)); return 1;
            case 3: E(0x0EBD0AC0u | VD(0) | VM(FS(n))); vmov_rs(0, 0); E(0x0EB40A40u | VD(FS(n)) | VM(FS(n))); VMRS(); IF(VS) RI(MOV, 0, 0, 0, 0x80000000u); str(0, CP, OG(fpul)); return 1;
            case 4: E(0x0EB10A40u | VD(FS(n)) | VM(FS(n))); return 1;
            case 5: E(0x0EB00AC0u | VD(FS(n)) | VM(FS(n))); return 1;
            case 6: E(0x0EB10AC0u | VD(FS(n)) | VM(FS(n))); return 1;
            case 7: E(0x0EB00A40u | VD(0) | VM(FS(n))); bl(v_fsrra); E(0x0EB00A40u | VD(FS(n)) | VM(0)); return 1;
            case 8: movi(0, 0); vmov_sr(FS(n), 0); return 1;
            case 9: movi(0, 0x3F800000u); vmov_sr(FS(n), 0); return 1;
            case 0xe: RI(ADD, 0, 0, CP, O(vec)); E(0x0C800B04u | 0 << 16 | (u32)(8 + (n >> 2) * 2) << 12); RI(ADD, 0, 1, CP, O(vec) + 16); E(0x0C800B04u | 1 << 16 | (u32)(8 + (n & 3) * 2) << 12);
                bl(v_fipr); E(0x0EB00A40u | VD(FS((n >> 2) * 4 + 3)) | VM(0)); return 1;
            case 0xf:
                if (!(n & 1)) { ldr(0, CP, OG(fpul)); RI(ADD, 0, 1, CP, O(vec)); bl(v_fsca); vldrd(8 + n / 2, CP, O(vec)); return 1; }
                if ((n & 3) == 1) { const u32 v = (u32)(8 + (n >> 2) * 2); RI(ADD, 0, 0, CP, O(vec)); E(0x0C800B04u | v << 12); bl(v_ftrv); RI(ADD, 0, 0, CP, O(vec)); E(0x0C900B04u | v << 12); return 1; }
            }
        }
        break;
    }
    if (hi == 0xf) return 0;
    step1(pc, op);
    return 1;
}

/* --- a piece --------------------------------------------------------------------------------------------------------- */
enum { PLAIN, BT, BF, BTS, BFS, BRA, BSR, JMP, BRAF, JSR, BSRF, RTS, STOP, LDS };
static int kind(u32 op, u32 pc, u32 *t)
{
    if (!op) return STOP;                         /* (no instruction: the console's own routines have zeros in their places) */
    const u32 hi = op >> 12, n = (op >> 8) & 15, lo8 = op & 255; *t = 0;
    if (op == 0x000B) return RTS;
    if (op == 0x002B || op == 0x001B || op >> 8 == 0xC3) return STOP;
    if (hi == 0xA || hi == 0xB) { *t = pc + 4 + (u32)(s12(op) * 2); return hi == 0xA ? BRA : BSR; }
    if (hi == 8 && (n == 9 || n == 0xB || n == 0xD || n == 0xF)) { *t = pc + 4 + (u32)(s8(lo8) * 2); return n == 9 ? BT : n == 0xB ? BF : n == 0xD ? BTS : BFS; }
    if (hi == 4 && lo8 == 0x2B) return JMP;
    if (hi == 4 && lo8 == 0x0B) return JSR;
    if (hi == 0 && lo8 == 0x23) return BRAF;
    if (hi == 0 && lo8 == 0x03) return BSRF;
    if (hi == 4 && (lo8 == 0x6A || lo8 == 0x66)) return LDS;      /* FPSCR may be another afterwards */
    if (hi == 4 && (lo8 == 0x0E || lo8 == 0x07)) return PLAIN;
    return PLAIN;
}
static int slotted(int k) { return k >= BTS && k <= RTS; }
static int wr_t(u32 op)                          /* does it change T */
{
    const u32 hi = op >> 12, lo4 = op & 15, lo8 = op & 255, n = (op >> 8) & 15;
    if (hi == 0) return op == 8 || op == 0x18 || op == 0x19; if (hi == 2) return lo4 == 7 || lo4 == 8 || lo4 == 0xc; if (hi == 3) return !(lo4 == 8 || lo4 == 0xc || lo4 == 5 || lo4 == 0xd);
    if (hi == 4) return lo8 == 0 || lo8 == 0x20 || lo8 == 1 || lo8 == 0x21 || (lo4 == 4) || (lo4 == 5) || lo8 == 0x10 || lo8 == 0x11 || lo8 == 0x1b || lo8 == 0x0e || lo8 == 0x07;
    if (hi == 6) return lo4 == 0xa; if (hi == 8) return n == 8; if (hi == 0xc) return n == 8 || n == 0xc; if (hi == 0xf) return lo4 == 4 || lo4 == 5; return 0;
}
static int wr_r(u32 op, int r)                   /* may it change R(r) */
{
    const u32 hi = op >> 12, lo4 = op & 15, n = (op >> 8) & 15, m = (op >> 4) & 15;
    if ((int)n == r && !(hi == 8 || hi == 0xc || (hi == 0xf && lo4 != 0xb) || hi == 1)) return 1;
    if ((int)m == r && (hi == 6 || (hi == 0 && lo4 == 0xf) || (hi == 4 && lo4 == 0xf) || (hi == 0xf && lo4 == 9))) return 1;
    return r == 0 && (hi == 8 || hi == 0xc);
}
static int wr_pr(u32 op) { return op >> 12 == 4 && ((op & 255) == 0x2a || (op & 255) == 0x26); }
static int keeps_flags(u32 op) { const u32 hi = op >> 12, lo4 = op & 15; return op == 9 || hi == 0xe || hi == 7 || (hi == 6 && lo4 == 3) || (hi == 3 && lo4 == 0xc); }

#define WIN 0x8000u                              /* the addresses one piece may reach: from its start - WIN / 2 on */
enum { SEEN = 1, LABEL = 2, CK = 4, STUB = 8, MODE = 16 };
static unsigned char fl[WIN / 2]; static u32 *at_[WIN / 2]; static u32 w0;
static struct { u32 *site, pc; int call; } later[6000]; static int nlater;
static struct { u32 *site; u32 pc; } fix[6000]; static int nfix;
static struct { u32 pc, *site, *back; } cks[2000]; static int ncks;
static u32 idx(u32 pc) { return (pc - w0) >> 1; }
static int inwin(u32 pc) { return pc - w0 < WIN && pc - BASE < SPAN - 4; }
static int in_piece(u32 pc, int s) { return inwin(pc) && (fl[idx(pc)] & SEEN) && !!(fl[idx(pc)] & MODE) == s; }
static int in_ov(u32 pc) { return pc - SH4_OV_LO < BASE + SPAN - SH4_OV_LO && SH4_OV_LO - BASE < SPAN; }
/* which code may go while the other stays: 0 never, 1 a block, 2 a program beside it. Code of a lower number comes to a higher one's only through the tables */
#ifdef GAME_SUB_AT
static int in_sub(u32 pc) { return pc - GAME_SUB_AT < GAME_SUB_END - GAME_SUB_AT; }
static int level(u32 pc) { return in_sub(pc) ? 2 : in_ov(pc); }
#else
static int level(u32 pc) { return in_ov(pc); }
#endif
static u32 rd16(u32 pc) { return *(const unsigned short *)(uintptr_t)(pc | 0x80000000u); }
/* on at pc, in mode s: in this piece, in one that is there, or in one that will be made when it is first come to */
static void go_to(int cc, u32 pc, int s)
{
    cond_ = (u32)cc;
    if (in_piece(pc, s)) { u32 *p = at_[idx(pc)]; if (p) b(p); else { fix[nfix].site = out; fix[nfix++].pc = pc; b(out); } }
    else {
        const u32 i = pc - BASE; const u32 t = i < SPAN ? tab[s][i >> 1] : 0;
        if (level(pc) > level(now_pc)) { u32 *j = out; if (cc != AL) { cond_ = (u32)cc ^ 1; b(out); cond_ = AL; } movi(0, pc); b(t_jmp); if (cc != AL) *j = (*j & 0xFF000000u) | rel(j, out); }
        else if (t > 1 && !needs_pre(pc, 0)) b((u32 *)(uintptr_t)t + 1);
        else { later[nlater].site = out; later[nlater].pc = pc; later[nlater++].call = 0; b(out); }
    }
    cond_ = AL;
}
static void ret_to(u32 pc, int s, int check)     /* back from a call: go on only if this is the place, and the mode as before */
{
    movi(IP, pc); R3(CMP, 1, 0, 0, IP); IF(NE) POP(B(3) | B(15));
    if (check) { ldr(IP, CP, OG(sz)); RI(CMP, 1, 0, IP, (u32)s); IF(NE) b(t_jmp); }
}
#ifdef GAME_SUB_AT
/* the room in three parts: the resident program's pieces, and two for the blocks' by turns: a block that comes takes the part of the one before the last, of which nothing can
   be running any more. (In one part, pieces of blocks long gone would fill it: every block that comes is translated anew) */
static u32 *p_out[3], *p_lim[3]; static int p_ov = 1;
static u32 *const *part_at(int i) { static u32 *at[4]; at[0] = buf; at[1] = buf + ROOM / 8; at[2] = buf + ROOM / 16 * 3; at[3] = buf + ROOM / 4; return at + i; }
static int sub_made; extern int von_sub_on; void von_sub_find(void);
#endif
static u32 *get(u32 pc, int s, int call)
{
    static u32 work[6000]; static unsigned char wmode[6000]; int nw = 0, floats = 0, count = 0; u32 lo = pc, hi_ = pc, t;
    if (!buf) {
        buf = mmap(0, ROOM, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        for (int i = 0; i < 2; i++) tab[i] = mmap(0, SPAN * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (buf == MAP_FAILED || tab[0] == MAP_FAILED || tab[1] == MAP_FAILED) { perror("sh4_jit: memory"); exit(2); }
        sh4_jitc.tabs[0] = tab[0]; sh4_jitc.tabs[1] = tab[1]; out = buf; lim = buf + ROOM / 4 - 200000; parts(); __clear_cache(buf, out);
#ifdef GAME_SUB_AT
        for (int i = 0; i < 3; i++) p_out[i] = i ? *part_at(i) : out, p_lim[i] = *part_at(i + 1) - 200000;
#endif
    }
    if (pc - BASE >= SPAN - 4 || (pc & 1)) return 0;
    t = tab[s][(pc - BASE) >> 1];
    if (t > 1) return (u32 *)(uintptr_t)t;
#ifdef GAME_SUB_AT
    const int part = level(pc) ? p_ov : 0; out = p_out[part], lim = p_lim[part];
#endif
    if (t || kind(rd16(pc), pc, &t) == STOP || out >= lim) return 0;
#ifdef GAME_SUB_AT
    if (in_sub(pc)) { sub_made = 1; if (!von_sub_on) von_sub_find(); }
#endif
    struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
    w0 = pc - WIN / 2; if (pc - BASE < WIN / 2) w0 = BASE; memset(fl, 0, sizeof fl); nlater = nfix = ncks = 0;
    /* what it reaches */
    fl[idx(pc)] |= STUB | CK | LABEL; work[nw] = pc; wmode[nw++] = (unsigned char)s;
    while (nw) {
        u32 p = work[--nw]; int q = wmode[nw];
        for (;;) {
            if (!inwin(p) || !inwin(p + 2) || (fl[idx(p)] & SEEN) || count > 2500) break;
            if (p != pc && (tab[q][(p - BASE) >> 1] > 1 || needs_pre(p, 0))) break;      /* (it is there already, or has to be entered by its stub) */
            const u32 op = rd16(p); const int k = kind(op, p, &t); int q2 = q;
            fl[idx(p)] |= SEEN | (q ? MODE : 0); count++; if (p < lo) lo = p; if (p > hi_) hi_ = p;
            if (op >> 12 == 0xf && ((op & 15) >= 6 && (op & 15) <= 0xc)) floats = 1;
            if (op == 0xF3FD) { q2 = !q; floats = 1; }
            if (k == STOP || k == LDS) break;
            if (slotted(k)) { const u32 o2 = rd16(p + 2); u32 x; if (kind(o2, p + 2, &x) != PLAIN) break; if (o2 == 0xF3FD) q2 = !q, floats = 1; }
            if (k == PLAIN) { p += 2; q = q2; continue; }
            if (k >= BT && k <= BRA) {
#ifdef GAME_SUB_AT
                if (level(t) != level(p)) { if (k == BRA) break; p += k == BT || k == BF ? 2 : 4; q = q2; if (inwin(p)) fl[idx(p)] |= LABEL; continue; }
#endif
                if (inwin(t) && !(fl[idx(t)] & SEEN) && nw < 5990) { work[nw] = t; wmode[nw++] = (unsigned char)q2; }
                if (inwin(t)) { fl[idx(t)] |= LABEL; if (t <= p) fl[idx(t)] |= CK; }
                if (k == BRA) break;
                p += k == BT || k == BF ? 2 : 4; q = q2; if (inwin(p)) fl[idx(p)] |= LABEL; continue;
            }
            if (k == BSR || k == JSR || k == BSRF) { p += 4; q = q2; if (inwin(p)) fl[idx(p)] |= STUB | LABEL; continue; }
            break;
        }
    }
    for (u32 p = lo; p <= hi_; p += 2) at_[idx(p)] = 0;          /* (only asked where SEEN is set; the whole table is 64 KB, for pieces of a few words) */
    /* written in the addresses' order */
    u32 *from = out; u32 next = 0; int nmode = 0, open = 0, since = 0; u32 *cksub = 0;
    for (u32 p = lo; p <= hi_; p += 2) {
        const unsigned f = fl[idx(p)]; if (!(f & SEEN)) continue;
        const int q = !!(f & MODE); int q2 = q; const u32 op = rd16(p); const int k = kind(op, p, &t);
        if (open && (next != p || nmode != q)) { go_to(AL, next, nmode); open = 0; }
        now_pc = p; if (f & LABEL) fcc = -1;
        at_[idx(p)] = out;
        if ((f & CK) && ncks < 2000) {
            if (cksub) { *cksub = (*cksub & ~0xFFu) | (u32)(since > 255 ? 255 : since ? since : 1); }
            since = 0;
            ldr(IP, CP, O(budget)); cksub = out; RI(SUB, 1, IP, IP, 1); str(IP, CP, O(budget)); cks[ncks].pc = p; cks[ncks].site = out; IF(LE) b(out); cks[ncks++].back = out;
        }
        since++;
        if (k == STOP) { movi(0, p); POP(B(3) | B(15)); continue; }
        if (k == PLAIN) {
            if (!one(p, op, q)) { movi(0, p); POP(B(3) | B(15)); fcc = -1; continue; }
            if (op == 0xF3FD) q2 = !q;
            next = p + 2; nmode = q2; open = 1; continue;
        }
        if (k == LDS) { step1(p, op); movi(0, p + 2); b(t_jmp); fcc = -1; continue; }
        if (k == BT || k == BF) {
            int cc = fcc; if (cc < 0) { RI(CMP, 1, 0, T, 0); cc = NE; } if (k == BF) cc ^= 1;
            go_to(cc, t, q); fcc = -1; next = p + 2; nmode = q; open = 1; continue;
        }
        const u32 o2 = rd16(p + 2); u32 x; const int n = (op >> 8) & 15; since++;
        if (kind(o2, p + 2, &x) != PLAIN || !inwin(p + 2)) { movi(0, p); POP(B(3) | B(15)); fcc = -1; continue; }
        if (o2 == 0xF3FD) q2 = !q;
#define SLOT1() do { if (!one(p + 2, o2, q)) step1(p + 2, o2); } while (0)
        if (k == BTS || k == BFS) {
            int cc;
            if (wr_t(o2)) { str(T, CP, O(tmp) + 8); SLOT1(); ldr(IP, CP, O(tmp) + 8); RI(CMP, 1, 0, IP, 0); cc = NE; }
            else if (fcc >= 0 && keeps_flags(o2)) { cc = fcc; SLOT1(); }
            else { SLOT1(); RI(CMP, 1, 0, T, 0); cc = NE; }
            if (k == BFS) cc ^= 1;
            go_to(cc, t, q2); fcc = -1; next = p + 4; nmode = q2; open = 1; continue;
        }
        if (k == BRA) { SLOT1(); fcc = -1; go_to(AL, t, q2); continue; }
        if (k == RTS) {
            if (wr_pr(o2)) { ldr(0, CP, OG(pr)); str(0, CP, O(tmp) + 8); SLOT1(); ldr(0, CP, O(tmp) + 8); }
            else { SLOT1(); ldr(0, CP, OG(pr)); }
            fcc = -1; POP(B(3) | B(15)); continue;
        }
        if (k == BSR) {
            movi(0, p + 4); str(0, CP, OG(pr)); SLOT1(); fcc = -1;
            const u32 i = t - BASE; const u32 to = i < SPAN ? tab[q2][i >> 1] : 0;
            if (level(t) > level(p)) { movi(0, t); bl(t_jsr); }
            else if (to > 1) bl((u32 *)(uintptr_t)to); else { later[nlater].site = out; later[nlater].pc = t; later[nlater++].call = 1; bl(out); }
            ret_to(p + 4, q2, floats); next = p + 4; nmode = q2; open = 1; continue;
        }
        {   /* through a register */
            const int rel_ = k == BRAF || k == BSRF, call_ = k == JSR || k == BSRF, held = wr_r(o2, n);
            if (held) { int a = rs(n, 0); if (rel_) { movi(IP, p + 4); R3(ADD, 0, 0, a, IP); a = 0; } str(a, CP, O(tmp) + 8); }
            if (call_) { movi(IP, p + 4); str(IP, CP, OG(pr)); }
            SLOT1(); fcc = -1;
            if (held) ldr(0, CP, O(tmp) + 8); else { int a = rs(n, 0); if (rel_) { movi(IP, p + 4); R3(ADD, 0, 0, a, IP); } else movr(0, a); }
            if (!call_) { b(t_jmp); continue; }
            bl(t_jsr); ret_to(p + 4, q2, floats); next = p + 4; nmode = q2; open = 1; continue;
        }
    }
    if (open) go_to(AL, next, nmode);
    if (cksub) *cksub = (*cksub & ~0xFFu) | (u32)(since > 255 ? 255 : since ? since : 1);
    for (int i = 0; i < nfix; i++) *fix[i].site = (*fix[i].site & 0xFF000000u) | rel(fix[i].site, at_[idx(fix[i].pc)]);
    for (int i = 0; i < ncks; i++) { *cks[i].site = (*cks[i].site & 0xFF000000u) | rel(cks[i].site, out); movi(0, cks[i].pc); bl(t_ck); b(cks[i].back); }
    for (int i = 0; i < nlater; i++) {
        *later[i].site = (*later[i].site & 0xFF000000u) | rel(later[i].site, out);
        if (later[i].call) movr(IP, LR); else RAW(0xE1A00000u);
        bl(later[i].call ? t_linkc : t_link); RAW(later[i].pc); RAW((u32)(uintptr_t)later[i].site | (u32)later[i].call);
    }
    /* the places that can be entered from outside */
    for (u32 p = lo; p <= hi_; p += 2) {
        const unsigned f = fl[idx(p)]; if (!(f & SEEN) || !(f & STUB) || !at_[idx(p)]) continue;
        u32 *e = &tab[!!(f & MODE)][(p - BASE) >> 1]; if (*e > 1) continue;
        *e = (u32)(uintptr_t)out; PUSH(B(3) | B(LR));
        if (needs_pre(p, call && p == pc)) { movi(0, p); bl(t_pre); RI(CMP, 1, 0, 0, 0); IF(EQ) b(at_[idx(p)]); ldr(0, CP, OG(pc)); POP(B(3) | B(15)); }
        else b(at_[idx(p)]);
    }
    {   /* SH4_JIT_MAP=FILE (tests): what lies where, for a profile (PORT_PROFILE): the ARM's address and the SH-4's, 4 bytes each */
        static FILE *map_f; static int map_on = -1; if (map_on < 0) { const char *e = getenv("SH4_JIT_MAP"); map_on = e && (map_f = fopen(e, "wb")); }
        if (map_on) { for (u32 p = lo; p <= hi_; p += 2) if ((fl[idx(p)] & SEEN) && at_[idx(p)]) { u32 w[2] = { (u32)(uintptr_t)at_[idx(p)], p }; fwrite(w, 8, 1, map_f); } u32 w[2] = { (u32)(uintptr_t)out, 0 }; fwrite(w, 8, 1, map_f); fflush(map_f); }
    }
    __clear_cache(from, out);
#ifdef GAME_SUB_AT
    p_out[part] = out;
#endif
    struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
    sh4_jit_n++; sh4_jit_words += (unsigned long)(out - from); sh4_jit_ns += (unsigned long long)(t1.tv_sec - t0.tv_sec) * 1000000000ull + (unsigned long long)(t1.tv_nsec - t0.tv_nsec);
    if (out >= lim) fprintf(stderr, "sh4_jit: the room for code is full: new code is interpreted\n");
    t = tab[s][(pc - BASE) >> 1];
    return t > 1 ? (u32 *)(uintptr_t)t : 0;
}
int sh4_tr_verify(void) { return 1; }
void *sh4_jit_at(u32 pc) { return get(pc, mode_now(), 0); }
void sh4_jit_enter(void *f) { ((void (*)(void *))(uintptr_t)t_enter)(f); }
#ifdef GAME_SUB_AT
/* a part of a table to nothing: whole pages are given back (most were never touched: a memset would take the memory for them) */
static void forget(u32 *at, u32 n)
{
    u32 a = (u32)(uintptr_t)at, e = a + n, a2 = (a + 4095) & ~4095u, e2 = e & ~4095u;
    if (a2 >= e2) { memset(at, 0, n); return; }
    memset(at, 0, a2 - a); madvise((void *)(uintptr_t)a2, e2 - a2, MADV_DONTNEED); memset((void *)(uintptr_t)e2, 0, e - e2);
}
/* the disc is being read over the program beside the block (the block stays): its pieces are not to be entered again */
void sh4_jit_sub_gone(void)
{
    if (!buf || !sub_made) return;
    sub_made = 0;
    for (int i = 0; i < 2; i++) forget(tab[i] + ((GAME_SUB_AT - BASE) >> 1), (GAME_SUB_END - GAME_SUB_AT) * 2);
}
#endif
#ifdef GAME_SUB_AT
static u32 *out_main(void) { return p_out[0]; }
#else
static u32 *out_main(void) { return out; }
#endif
/* other code lies at SH4_OV_LO now: what was made from the last is not to be entered again. (The pieces stay where they are: none of them runs, the game waits for its loader; from
   outside they are only come to through the tables) */
void sh4_jit_gone(void)
{
    if (!buf) return;
#ifdef GAME_SUB_AT
    sub_made = 0; p_ov = 3 - p_ov; p_out[p_ov] = *part_at(p_ov);
    for (int i = 0; i < 2; i++) forget(tab[i] + ((SH4_OV_LO - BASE) >> 1), (SPAN - (SH4_OV_LO - BASE)) * 2);
#else
    if (SH4_OV_LO - BASE < SPAN) for (int i = 0; i < 2; i++) memset(tab[i] + ((SH4_OV_LO - BASE) >> 1), 0, (SPAN - (SH4_OV_LO - BASE)) * 2);
#endif
    static int log_ = -1; if (log_ < 0) log_ = getenv("SH4_JIT_LOG") != 0;
    if (log_) fprintf(stderr, "sh4_jit: other code: %lu pieces so far (the resident program's room: %u KB used), %lu KB, %llu ms\n", sh4_jit_n, (unsigned)((tab[0] ? out_main() - buf : 0) / 256), sh4_jit_words / 256, sh4_jit_ns / 1000000);
}
#endif
