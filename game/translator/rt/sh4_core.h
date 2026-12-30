/* sh4_core.h: made by mk_core.py from the port's sh4.c: the register file, memory access and the instruction set, shared by
   the interpreter (sh4.c) and the code translated from the game's functions (sh4_tr.h). Not written by hand. */
#ifndef SH4_CORE_H
#define SH4_CORE_H
/* a build that cannot pass -D to the runtime's files says SH4_TR, SH4_TR_LOCALS, SH4_FAST_RAM ... in this file */
#if defined(__has_include)
#if __has_include("sh4_tr_conf.h")
#include "sh4_tr_conf.h"
#endif
#endif
#include "interp.h"
#include "game.h"
#include "play_math.h"                           /* sa_numeric: the SH-4's approximating float instructions, its bits */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
/* An SH-4 interpreter for the guest functions that have no C (the SDK's assembly-only functions): a C port of the decomp's own simulator
   (tools/sim/sh4sim.py, which is the specification for every instruction here). It runs the original code from guest RAM. A call to an address
   that has host C (the build's function table) is made as a host call; anything else keeps interpreting. Single precision only (FPSCR.PR = 0). */
extern int printf(const char *, ...);
extern void abort(void);
extern double sin(double), cos(double);
extern float sqrtf(float);
typedef unsigned int u32;
typedef int s32;

#define SENTINEL 0x0EADBEE0u
#define STACK_TOP PORT_INTERP_STACK          /* machine.h */

/* the register file (sh4.c has the one the interpreter and the translated code run on) */
struct sh4_regs {
    u32 r[16];
    u32 t, s, q, mq, srx, gbr, mach, macl, pr, pc, vbr, fpul, spc, ssr;
    u32 fr[16], xf[16];
    u32 sz, prec, frbit, fpscr_rest;
};
extern struct sh4_regs sh4c;
static struct sh4_regs *const cp = &sh4c;
#define c (*cp)
extern char __ehdr_start[], _end[];
#define HOSTMEM(a) ((u32)(a) - (u32)(uintptr_t)__ehdr_start < (u32)((uintptr_t)_end - (uintptr_t)__ehdr_start))
extern int pnd_check_on;
extern unsigned long pnd_check_touch;            /* accesses outside RAM and the stack, counted while a check is on */
static inline void touch(u32 a)
{
    u32 p = a & 0x1FFFFFFFu;
    if (!((p >= 0x0C000000u && p < 0x0C000000u + PORT_RAM_SIZE) || (a >= 0x20000000u && a < 0x20800000u))) pnd_check_touch++;
}
extern unsigned char sh4_page0[16];
#define page0 sh4_page0
static inline int mmio(u32 a)
{
    u32 p = a & 0x1FFFFFFFu;
    if (a >> 24 == 0xFF) return (a >> 16) == 0xFFD8 || (a >> 16) == 0xFFA0;
    if (a >> 29 == 7) return 0;
    return (p >= 0x005F6800u && p < 0x005F9000u) || (p >= 0x00710000u && p < 0x00710010u) || p == 0x00702C00u;   /* (the last: the sound CPU's reset line) */
}
void hw_sq_store(u32 a, u32 v);                   /* hw.c (Pinedra, local, ct_shadow.py) */
void hw_sq_flush_interp(u32 a);
/* a store queue's word: hw.c's hw_sq_store, or with -DSH4_SQ_INLINE its two lines here (hw.c then has its two arrays
   under these names: uint32_t hw_sq_kept[2][8], hw_sq_fresh[2]) */
#ifdef SH4_SQ_INLINE
extern uint32_t hw_sq_kept[2][8], hw_sq_fresh[2];
#define SH4_SQ_STORE(a, v) do { u32 a_ = (a), k_ = (a_ >> 5) & 1, i_ = (a_ & 31) >> 2; hw_sq_kept[k_][i_] = (v); hw_sq_fresh[k_] |= 1u << i_; } while (0)
#else
#define SH4_SQ_STORE(a, v) hw_sq_store((a), (v))
#endif
#ifdef SH4_FAST_RAM
u32 sh4_rd_slow(u32 a, int sz);
static inline u32 rd(u32 a, int sz)
{
    if (__builtin_expect(((a >> 26) & 7) == 3 && a >> 29 != 7, 1)) { const void *q = (const void *)(uintptr_t)PORT_CANON(a); return sz == 1 ? *(const unsigned char *)q : sz == 2 ? *(const unsigned short *)q : *(const u32 *)q; }
    return sh4_rd_slow(a, sz);
}
#else
static inline u32 rd(u32 a, int sz)
{
    const void *p;
    if (pnd_check_on) touch(a);
    if (HOSTMEM(a)) p = (const void *)(uintptr_t)a;
    else {
        if (mmio(a)) return sz == 1 ? port_mmio_r8(a) : sz == 2 ? port_mmio_r16(a) : port_mmio_r32(a);
        p = GA(a); if (!p) p = page0;
    }
    return sz == 1 ? *(const unsigned char *)p : sz == 2 ? *(const unsigned short *)p : *(const u32 *)p;
}
#endif
/* the check of translated code against the interpreter (sh4_tr.c) notes every write */
#ifdef SH4_TR_CHECK
void sh4_wlog(u32 a, int sz, u32 v);
extern int sh4_wlog_on;
#define SH4_WLOG(a, sz, v) do { if (__builtin_expect(sh4_wlog_on, 0)) sh4_wlog(a, sz, v); } while (0)
#else
#define SH4_WLOG(a, sz, v) ((void)0)
#endif
#ifdef SH4_FAST_RAM
void sh4_wr_slow(u32 a, int sz, u32 v);
static inline void wr(u32 a, int sz, u32 v)
{
    SH4_WLOG(a, sz, v);
    if (__builtin_expect(((a >> 26) & 7) == 3 && a >> 29 != 7, 1)) { void *q = (void *)(uintptr_t)PORT_CANON(a); if (sz == 1) *(unsigned char *)q = (unsigned char)v; else if (sz == 2) *(unsigned short *)q = (unsigned short)v; else *(u32 *)q = v; return; }
    if (sz == 4 && a >> 26 == 0xE0000000u >> 26) { if (pnd_check_on) touch(a); SH4_SQ_STORE(a, v); return; }      /* a store queue's word, as the port's wr() has it: no device's register and no host memory is there */
    sh4_wr_slow(a, sz, v);
}
#else
static inline void wr(u32 a, int sz, u32 v)
{
    SH4_WLOG(a, sz, v);
    void *p;
    if (pnd_check_on) touch(a);
    if (HOSTMEM(a)) p = (void *)(uintptr_t)a;
    else {
        if (mmio(a)) { if (sz == 1) port_mmio_w8(a, (uint8_t)v); else if (sz == 2) port_mmio_w16(a, (uint16_t)v); else port_mmio_w32(a, v); return; }
        if (sz == 4 && a >> 26 == 0xE0000000u >> 26) { hw_sq_store(a, v); return; }   /* Pinedra (local, ct_shadow.py): a store queue's word */
        p = GA(a); if (!p) p = page0;
    }
    if (sz == 1) *(unsigned char *)p = (unsigned char)v; else if (sz == 2) *(unsigned short *)p = (unsigned short)v; else *(u32 *)p = v;
}
#endif
static inline s32 s8(u32 x) { return (s32)(signed char)x; }
static inline s32 s16(u32 x) { return (s32)(short)x; }
static inline s32 s12(u32 x) { x &= 0xFFF; return x & 0x800 ? (s32)x - 0x1000 : (s32)x; }
#if defined(__arm__)
#define SH4_OPAQUE_F(x) __asm__("" : "+t"(x))
#define SH4_OPAQUE_D(x) __asm__("" : "+w"(x))
#elif defined(__x86_64__)
#define SH4_OPAQUE_F(x) __asm__("" : "+x"(x))
#define SH4_OPAQUE_D(x) __asm__("" : "+x"(x))
#else
#error "SH4_OPAQUE_F: a register constraint for this machine"
#endif
static inline float sh4_d2f(double v) { SH4_OPAQUE_D(v); return (float)v; }
static inline float sh4_f2f(float v) { return v; }
#define SH4_TOFLOAT(v) _Generic((v), float: sh4_f2f, default: sh4_d2f)(v)
static inline float bf(u32 b) { union { u32 u; float f; } x; x.u = b; SH4_OPAQUE_F(x.f); return x.f; }
static inline u32 fb(float f) { union { u32 u; float f; } x; x.f = f; return x.u; }
#define FR(n) bf(c.fr[n])
#define SETF(n, v) (c.fr[n] = fb(SH4_TOFLOAT(v)))
void sh4_stop(const char *why, u32 pc, u32 op) __attribute__((noreturn));
#define stop sh4_stop
void sh4_step(int in_slot);
#define step sh4_step
void sh4_go(u32 target, int kind);
#define go sh4_go
void sh4_interp_sleep(void);
#define interp_sleep sh4_interp_sleep
extern unsigned long long interp_fpu_n[5];
/* a pair move's two words (fmov with FPSCR.SZ set): rd() and wr() twice, as the text had it; with SH4_FAST_RAM one test for
   both when both lie in RAM (not across its end: the second is then the next word of the same mirror) or both in the store
   queues' range */
static inline __attribute__((always_inline)) void sh4_rd2(u32 a, u32 *h, u32 *l)
{
#if defined(SH4_FAST_RAM) && !defined(SH4_NO_PAIR2)
    if (__builtin_expect(((a >> 26) & 7) == 3 && a >> 29 != 7 && (a & PORT_RAM_MASK) <= PORT_RAM_MASK - 7, 1)) {
        const u32 *q = (const u32 *)(uintptr_t)PORT_CANON(a);
        *h = q[0]; *l = q[1];
        return;
    }
#endif
    *h = rd(a, 4); *l = rd(a + 4, 4);
}
static inline __attribute__((always_inline)) void sh4_wr2(u32 a, u32 h, u32 l)
{
#if defined(SH4_FAST_RAM) && !defined(SH4_NO_PAIR2)
    if (__builtin_expect(((a >> 26) & 7) == 3 && a >> 29 != 7 && (a & PORT_RAM_MASK) <= PORT_RAM_MASK - 7, 1)) {
        u32 *q = (u32 *)(uintptr_t)PORT_CANON(a);
        SH4_WLOG(a, 4, h); SH4_WLOG(a + 4, 4, l);
        q[0] = h; q[1] = l;
        return;
    }
    if (a >> 26 == 0xE0000000u >> 26 && (a + 4) >> 26 == 0xE0000000u >> 26) {
        SH4_WLOG(a, 4, h); SH4_WLOG(a + 4, 4, l);
        if (pnd_check_on) { touch(a); touch(a + 4); } SH4_SQ_STORE(a, h); SH4_SQ_STORE(a + 4, l);
        return;
    }
#endif
    wr(a, 4, h); wr(a + 4, 4, l);
}
#define SH4_RD2(a, h, l) sh4_rd2((a), &(h), &(l))
#define SH4_WR2(a, h, l) sh4_wr2((a), (h), (l))
static inline __attribute__((always_inline)) u32 sh4f_sr(struct sh4_regs *cp) { return ((u32)port_sr & 0xFFFFFCFCu) | (c.mq << 9) | (c.q << 8) | (c.s << 1) | c.t; }
#define sr() sh4f_sr(cp)
static inline __attribute__((always_inline)) void sh4f_set_sr(struct sh4_regs *cp, u32 x)
{
    c.t = x & 1; c.s = (x >> 1) & 1; c.q = (x >> 8) & 1; c.mq = (x >> 9) & 1;
    port_sr = (int)((x & 0xFFFFFCFCu) | ((u32)port_sr & ~0xFFFFFCFCu & 0));
}
#define set_sr(x) sh4f_set_sr(cp, x)
static inline __attribute__((always_inline)) u32 sh4f_get_fpscr(struct sh4_regs *cp) { return c.fpscr_rest | (c.prec << 19) | (c.sz << 20) | (c.frbit << 21); }
#define get_fpscr() sh4f_get_fpscr(cp)
static inline __attribute__((always_inline)) void sh4f_swap_banks(struct sh4_regs *cp) { int i; for (i = 0; i < 16; i++) { u32 t = c.fr[i]; c.fr[i] = c.xf[i]; c.xf[i] = t; } }
#define swap_banks() sh4f_swap_banks(cp)
static inline __attribute__((always_inline)) void sh4f_set_fpscr(struct sh4_regs *cp, u32 v)
{
    u32 f = (v >> 21) & 1;
    if (f != c.frbit) swap_banks();
    c.frbit = f; c.sz = (v >> 20) & 1; c.prec = (v >> 19) & 1;
    c.fpscr_rest = v & ~(7u << 19);
    if (c.prec) stop("double precision (FPSCR.PR = 1) is not implemented", c.pc, 0);
}
#define set_fpscr(v) sh4f_set_fpscr(cp, v)
static inline __attribute__((always_inline)) void sh4f_fmov(struct sh4_regs *cp, u32 op, int n, int m, int lo4)
{
    u32 *R = c.r; u32 *bank;
    if (!c.sz) {
        if (lo4 == 0xc) { c.fr[n] = c.fr[m]; return; }
        if (lo4 == 8) { c.fr[n] = rd(R[m], 4); return; }
        if (lo4 == 6) { c.fr[n] = rd(R[m] + R[0], 4); return; }
        if (lo4 == 9) { c.fr[n] = rd(R[m], 4); R[m] += 4; return; }
        if (lo4 == 0xa) { wr(R[n], 4, c.fr[m]); return; }
        if (lo4 == 7) { wr(R[n] + R[0], 4, c.fr[m]); return; }
        if (lo4 == 0xb) { R[n] -= 4; wr(R[n], 4, c.fr[m]); return; }
    }
    /* SZ = 1: register pairs (an odd number names the other bank) */
#define PAIR(k, hi, lo) do { bank = ((k) & 1) ? c.xf : c.fr; hi = bank[(k) & 14]; lo = bank[((k) & 14) + 1]; } while (0)
#define PUT(k, hi, lo) do { bank = ((k) & 1) ? c.xf : c.fr; bank[(k) & 14] = hi; bank[((k) & 14) + 1] = lo; } while (0)
    {
        u32 h, l;
        if (lo4 == 0xc) { PAIR(m, h, l); PUT(n, h, l); return; }
        /* a pair move keeps the singles' order, as the repo's simulator (tools/sim/sh4sim.py) has it: the first register of the pair goes
           to and from the lower address */
        if (lo4 == 8) { SH4_RD2(R[m], h, l); PUT(n, h, l); return; }
        if (lo4 == 6) { SH4_RD2(R[m] + R[0], h, l); PUT(n, h, l); return; }
        if (lo4 == 9) { SH4_RD2(R[m], h, l); PUT(n, h, l); R[m] += 8; return; }
        if (lo4 == 0xa) { PAIR(m, h, l); SH4_WR2(R[n], h, l); return; }
        if (lo4 == 7) { PAIR(m, h, l); SH4_WR2(R[n] + R[0], h, l); return; }
        if (lo4 == 0xb) { R[n] -= 8; PAIR(m, h, l); SH4_WR2(R[n], h, l); return; }
    }
    stop("fmov form not implemented", c.pc, op);
}
#define fmov(op, n, m, lo4) sh4f_fmov(cp, op, n, m, lo4)
#ifdef SH4_FTRV_DIRECT
#define SH4_FTRV_IN(m, v, vn) ((void)0)
#define SH4_FTRV(m, v, vn, o) sa_ftrv((const float *)c.xf, (const float *)&c.fr[vn], o)
#else
#define SH4_FTRV_IN(m, v, vn) do { memcpy(m, c.xf, sizeof m); memcpy(v, &c.fr[vn], sizeof v); } while (0)
#define SH4_FTRV(m, v, vn, o) sa_ftrv(m, v, o)
#endif
static inline __attribute__((always_inline)) void sh4f_fpu(struct sh4_regs *cp, u32 op, int n, int m, int lo4)
{
    if (op == 0xF3FD) { c.sz ^= 1; return; }                                  /* fschg */
    if (op == 0xFBFD) { swap_banks(); c.frbit ^= 1; return; }                  /* frchg */
    if (lo4 == 0xd) {
        int k = m;
        if (k == 0) { c.fr[n] = c.fpul; return; }
        if (k == 1) { c.fpul = c.fr[n]; return; }
        if (k == 2) { SETF(n, (double)(s32)c.fpul); return; }
        if (k == 3) {
            float x = FR(n); u32 v;
            if (x != x) v = 0x80000000u;
            else if (x >= 2147483648.0f) v = 0x7FFFFFFFu;
            else if (x <= -2147483648.0f) v = 0x80000000u;
            else v = (u32)(s32)x;
            c.fpul = v; return;
        }
        if (k == 4) { c.fr[n] ^= 0x80000000u; return; }
        if (k == 5) { c.fr[n] &= 0x7FFFFFFFu; return; }
        if (k == 6) { float x = FR(n); c.fr[n] = x >= 0 ? fb(sqrtf(x)) : 0x7FC00000u; return; }
        if (k == 8) { c.fr[n] = 0; return; }
        if (k == 9) { c.fr[n] = 0x3F800000u; return; }
        /* FSRRA, FSCA, FIPR, FTRV and FMAC with the console's bits, through sa_numeric as the C's are (shim.c), as
           Pinedra's port_check.py made them: a whole program runs here. FIPR FVm,FVn is sa_fipr(FVn, FVm) */
        if (k == 7) { interp_fpu_n[3]++; c.fr[n] = fb(sa_fsrra(FR(n))); return; }
        if (k == 0xf && (n & 1) == 0) { float sc[2]; interp_fpu_n[2]++; sa_fsca(c.fpul, sc); c.fr[n] = fb(sc[0]); c.fr[n + 1] = fb(sc[1]); return; }
        if (k == 0xe) {
            int vn = (n >> 2) * 4, vm = (n & 3) * 4; float a[4], b[4];
            memcpy(a, &c.fr[vn], sizeof a); memcpy(b, &c.fr[vm], sizeof b);
            interp_fpu_n[1]++;
            c.fr[vn + 3] = fb(sa_fipr(a, b)); return;
        }
        if (k == 0xf && (n & 3) == 1) {
            int vn = (n >> 2) * 4; float m[16], v[4], o[4];
            SH4_FTRV_IN(m, v, vn);
            interp_fpu_n[0]++;
            SH4_FTRV(m, v, vn, o);
            memcpy(&c.fr[vn], o, sizeof o); return;
        }
        stop("FPU instruction not implemented", c.pc, op);
    }
    if (lo4 >= 6 && lo4 <= 0xc) { fmov(op, n, m, lo4); return; }
    {
        float a = FR(n), b = FR(m);
        if (lo4 == 0) { SETF(n, a + b); return; }
        if (lo4 == 1) { SETF(n, a - b); return; }
        if (lo4 == 2) { SETF(n, a * b); return; }
        if (lo4 == 3) { SETF(n, a / b); return; }
        if (lo4 == 4) { c.t = a == b; return; }
        if (lo4 == 5) { c.t = a > b; return; }
        if (lo4 == 0xe) { interp_fpu_n[4]++; c.fr[n] = fb(sa_fmac(FR(0), b, a)); return; }
    }
    stop("FPU instruction not implemented", c.pc, op);
}
#define fpu(op, n, m, lo4) sh4f_fpu(cp, op, n, m, lo4)
static inline __attribute__((always_inline)) void sh4f_div1(struct sh4_regs *cp, int n, int m)
{
    u32 *R = c.r; u32 oldq = c.q, tmp0, tmp1, tmp2 = R[m];
    c.q = R[n] >> 31;
    R[n] = (R[n] << 1) | c.t;
    tmp0 = R[n];
    if (oldq == 0) {
        if (c.mq == 0) { R[n] -= tmp2; tmp1 = R[n] > tmp0; c.q = c.q == 0 ? tmp1 : tmp1 == 0; }
        else { R[n] += tmp2; tmp1 = R[n] < tmp0; c.q = c.q == 0 ? tmp1 == 0 : tmp1; }
    } else {
        if (c.mq == 0) { R[n] += tmp2; tmp1 = R[n] < tmp0; c.q = c.q == 0 ? tmp1 : tmp1 == 0; }
        else { R[n] -= tmp2; tmp1 = R[n] > tmp0; c.q = c.q == 0 ? tmp1 == 0 : tmp1; }
    }
    c.t = c.q == c.mq;
}
#define div1(n, m) sh4f_div1(cp, n, m)
#define SLOT(target, kind) do { u32 slot_t_ = (target); if (in_slot) stop("branch in a delay slot", pc, op); step(1); go(slot_t_, kind); return; } while (0)
/* one instruction: step()'s body, the instruction's address and word given (the interpreter reads them at c.pc; translated
   code names them, and the compiler keeps the one statement they select) */
static inline __attribute__((always_inline)) void sh4_exec_(struct sh4_regs *cp, u32 pc, u32 op, int in_slot)
{
    int n = (op >> 8) & 15, m = (op >> 4) & 15, lo4 = op & 15; u32 lo8 = op & 255, hi = op >> 12;
    u32 *R = c.r;
    switch (hi) {
    case 0:
        if (lo4 == 3 && m == 8) { if (R[n] >> 26 == 0xE0000000u >> 26) hw_sq_flush_interp(R[n]); else port_prefetch(R[n]); return; }   /* Pinedra (local, ct_shadow.py) */
        if (op == 0x0009 || (lo4 == 3 && (m == 9 || m == 9 || m == 0xa || m == 0xb))) return;
        if (op == 0x001b) { interp_sleep(); return; }                          /* sleep: until an interrupt has run */
        if (op == 0x000b) SLOT(c.pr, 3);
        if (op == 0x002b) { if (in_slot) stop("branch in a delay slot", pc, op); step(1); set_sr(c.ssr); go(c.spc, 3); return; }
        if (op == 0x0008) { c.t = 0; return; }
        if (op == 0x0018) { c.t = 1; return; }
        if (op == 0x0028) { c.mach = c.macl = 0; return; }
        if (op == 0x0048) { c.s = 0; return; }
        if (op == 0x0058) { c.s = 1; return; }
        if (op == 0x0019) { c.mq = c.q = c.t = 0; return; }
        if (lo8 == 0x02) { R[n] = sr(); return; }
        if (lo8 == 0x12) { R[n] = c.gbr; return; }
        if (lo8 == 0x22) { R[n] = c.vbr; return; }
        if (lo8 == 0x0a) { R[n] = c.mach; return; }
        if (lo8 == 0x1a) { R[n] = c.macl; return; }
        if (lo8 == 0x2a) { R[n] = c.pr; return; }
        if (lo8 == 0x5a) { R[n] = c.fpul; return; }
        if (lo8 == 0x6a) { R[n] = get_fpscr(); return; }
        if (lo8 == 0x29) { R[n] = c.t; return; }
        if (lo8 == 0x03) { c.pr = pc + 4; SLOT(pc + 4 + R[n], 1); }
        if (lo8 == 0x23) SLOT(pc + 4 + R[n], 2);
        if (lo8 == 0xc3) { wr(R[n], 4, R[0]); return; }
        if (lo4 == 4) { wr(R[n] + R[0], 1, R[m]); return; }
        if (lo4 == 5) { wr(R[n] + R[0], 2, R[m]); return; }
        if (lo4 == 6) { wr(R[n] + R[0], 4, R[m]); return; }
        if (lo4 == 7) { c.macl = R[n] * R[m]; return; }
        if (lo4 == 0xc) { R[n] = (u32)s8(rd(R[m] + R[0], 1)); return; }
        if (lo4 == 0xd) { R[n] = (u32)s16(rd(R[m] + R[0], 2)); return; }
        if (lo4 == 0xe) { R[n] = rd(R[m] + R[0], 4); return; }
        if (lo4 == 0xf) {
            long long a = (s32)rd(R[n], 4), b; unsigned long long acc;
            R[n] += 4; b = (s32)rd(R[m], 4); R[m] += 4;
            acc = ((unsigned long long)c.mach << 32 | c.macl) + (unsigned long long)(a * b);
            c.mach = (u32)(acc >> 32); c.macl = (u32)acc; return;
        }
        break;
    case 1: wr(R[n] + lo4 * 4, 4, R[m]); return;
    case 2:
        if (lo4 == 0) { wr(R[n], 1, R[m]); return; }
        if (lo4 == 1) { wr(R[n], 2, R[m]); return; }
        if (lo4 == 2) { wr(R[n], 4, R[m]); return; }
        if (lo4 >= 4 && lo4 <= 6) { int sz = lo4 == 4 ? 1 : lo4 == 5 ? 2 : 4; u32 v = R[m]; R[n] -= sz; wr(R[n], sz, v); return; }
        if (lo4 == 7) { c.q = R[n] >> 31; c.mq = R[m] >> 31; c.t = c.q ^ c.mq; return; }
        if (lo4 == 8) { c.t = (R[n] & R[m]) == 0; return; }
        if (lo4 == 9) { R[n] &= R[m]; return; }
        if (lo4 == 0xa) { R[n] ^= R[m]; return; }
        if (lo4 == 0xb) { R[n] |= R[m]; return; }
        if (lo4 == 0xc) { u32 x = R[n] ^ R[m]; c.t = !(x & 0xFF) || !(x & 0xFF00) || !(x & 0xFF0000) || !(x & 0xFF000000u); return; }
        if (lo4 == 0xd) { R[n] = (R[m] << 16) | (R[n] >> 16); return; }
        if (lo4 == 0xe) { c.macl = (R[n] & 0xFFFF) * (R[m] & 0xFFFF); return; }
        if (lo4 == 0xf) { c.macl = (u32)((s32)s16(R[n]) * (s32)s16(R[m])); return; }
        break;
    case 3: {
        u32 a = R[n], b = R[m]; unsigned long long p; long long v;
        if (lo4 == 0) { c.t = a == b; return; }
        if (lo4 == 2) { c.t = a >= b; return; }
        if (lo4 == 3) { c.t = (s32)a >= (s32)b; return; }
        if (lo4 == 4) { div1(n, m); return; }
        if (lo4 == 5) { p = (unsigned long long)a * b; c.mach = (u32)(p >> 32); c.macl = (u32)p; return; }
        if (lo4 == 6) { c.t = a > b; return; }
        if (lo4 == 7) { c.t = (s32)a > (s32)b; return; }
        if (lo4 == 8) { R[n] = a - b; return; }
        if (lo4 == 0xa) { long long w = (long long)a - b - c.t; R[n] = (u32)w; c.t = w < 0; return; }
        if (lo4 == 0xb) { v = (long long)(s32)a - (s32)b; R[n] = (u32)v; c.t = v < -0x80000000LL || v > 0x7FFFFFFFLL; return; }
        if (lo4 == 0xc) { R[n] = a + b; return; }
        if (lo4 == 0xd) { p = (unsigned long long)((long long)(s32)a * (s32)b); c.mach = (u32)(p >> 32); c.macl = (u32)p; return; }
        if (lo4 == 0xe) { unsigned long long w = (unsigned long long)a + b + c.t; R[n] = (u32)w; c.t = w > 0xFFFFFFFFull; return; }
        if (lo4 == 0xf) { v = (long long)(s32)a + (s32)b; R[n] = (u32)v; c.t = v < -0x80000000LL || v > 0x7FFFFFFFLL; return; }
        break;
    }
    case 4: {
        u32 x = R[n];
        if (lo4 == 0xc) { s32 sh = (s32)R[m]; R[n] = sh >= 0 ? (u32)((s32)x << (sh & 31)) : ((sh & 31) ? (u32)((s32)x >> ((-sh) & 31)) : ((s32)x < 0 ? 0xFFFFFFFFu : 0)); return; }
        if (lo4 == 0xd) { s32 sh = (s32)R[m]; R[n] = sh >= 0 ? x << (sh & 31) : ((sh & 31) ? x >> ((-sh) & 31) : 0); return; }
        if (lo4 == 0xf) {
            long long a = s16(rd(R[n], 2)), b; unsigned long long acc;
            R[n] += 2; b = s16(rd(R[m], 2)); R[m] += 2;
            acc = ((unsigned long long)c.mach << 32 | c.macl) + (unsigned long long)(a * b);
            c.mach = (u32)(acc >> 32); c.macl = (u32)acc; return;
        }
        if (lo8 == 0x00 || lo8 == 0x20) { c.t = x >> 31; R[n] = x << 1; return; }
        if (lo8 == 0x01) { c.t = x & 1; R[n] = x >> 1; return; }
        if (lo8 == 0x21) { c.t = x & 1; R[n] = (u32)((s32)x >> 1); return; }
        if (lo8 == 0x04) { c.t = x >> 31; R[n] = (x << 1) | c.t; return; }
        if (lo8 == 0x05) { c.t = x & 1; R[n] = (x >> 1) | (c.t << 31); return; }
        if (lo8 == 0x24) { u32 t = x >> 31; R[n] = (x << 1) | c.t; c.t = t; return; }
        if (lo8 == 0x25) { u32 t = x & 1; R[n] = (x >> 1) | (c.t << 31); c.t = t; return; }
        if (lo8 == 0x08) { R[n] = x << 2; return; }
        if (lo8 == 0x09) { R[n] = x >> 2; return; }
        if (lo8 == 0x18) { R[n] = x << 8; return; }
        if (lo8 == 0x19) { R[n] = x >> 8; return; }
        if (lo8 == 0x28) { R[n] = x << 16; return; }
        if (lo8 == 0x29) { R[n] = x >> 16; return; }
        if (lo8 == 0x10) { R[n] = x - 1; c.t = R[n] == 0; return; }
        if (lo8 == 0x11) { c.t = (s32)x >= 0; return; }
        if (lo8 == 0x15) { c.t = (s32)x > 0; return; }
        if (lo8 == 0x1b) { u32 v = rd(x, 1); c.t = v == 0; wr(x, 1, v | 0x80); return; }
        if (lo8 == 0x0b) { c.pr = pc + 4; SLOT(x, 1); }
        if (lo8 == 0x2b) SLOT(x, 2);
        if (lo8 == 0x0a) { c.mach = x; return; }
        if (lo8 == 0x1a) { c.macl = x; return; }
        if (lo8 == 0x2a) { c.pr = x; return; }
        if (lo8 == 0x5a) { c.fpul = x; return; }
        if (lo8 == 0x6a) { set_fpscr(x); return; }
        if (lo8 == 0x1e) { c.gbr = x; return; }
        if (lo8 == 0x2e) { c.vbr = x; return; }
        if (lo8 == 0x0e) { set_sr(x); return; }
        if (lo8 == 0x02 || lo8 == 0x12 || lo8 == 0x22 || lo8 == 0x52 || lo8 == 0x62 || lo8 == 0x13 || lo8 == 0x23) {
            u32 v = lo8 == 0x02 ? c.mach : lo8 == 0x12 ? c.macl : lo8 == 0x22 ? c.pr : lo8 == 0x52 ? c.fpul : lo8 == 0x62 ? get_fpscr() : lo8 == 0x13 ? c.gbr : c.vbr;
            R[n] = x - 4; wr(R[n], 4, v); return;
        }
        if (lo8 == 0x06 || lo8 == 0x16 || lo8 == 0x26 || lo8 == 0x56 || lo8 == 0x66 || lo8 == 0x17 || lo8 == 0x27) {
            u32 v = rd(x, 4); R[n] = x + 4;
            if (lo8 == 0x06) c.mach = v; else if (lo8 == 0x16) c.macl = v; else if (lo8 == 0x26) c.pr = v;
            else if (lo8 == 0x56) c.fpul = v; else if (lo8 == 0x66) set_fpscr(v); else if (lo8 == 0x27) c.vbr = v; else c.gbr = v;
            return;
        }
        break;
    }
    case 5: R[n] = rd(R[m] + lo4 * 4, 4); return;
    case 6: {
        u32 v = R[m];
        if (lo4 == 0) { R[n] = (u32)s8(rd(v, 1)); return; }
        if (lo4 == 1) { R[n] = (u32)s16(rd(v, 2)); return; }
        if (lo4 == 2) { R[n] = rd(v, 4); return; }
        if (lo4 == 3) { R[n] = v; return; }
        if (lo4 >= 4 && lo4 <= 6) {
            int sz = lo4 == 4 ? 1 : lo4 == 5 ? 2 : 4; u32 x = rd(v, sz);
            if (n != m) R[m] = v + sz;
            R[n] = sz == 1 ? (u32)s8(x) : sz == 2 ? (u32)s16(x) : x; return;
        }
        if (lo4 == 7) { R[n] = ~v; return; }
        if (lo4 == 8) { R[n] = (v & 0xFFFF0000u) | ((v & 0xFF) << 8) | ((v >> 8) & 0xFF); return; }
        if (lo4 == 9) { R[n] = (v << 16) | (v >> 16); return; }
        if (lo4 == 0xa) { u32 t = v != 0 || c.t != 0; R[n] = -v - c.t; c.t = t; return; }
        if (lo4 == 0xb) { R[n] = -v; return; }
        if (lo4 == 0xc) { R[n] = v & 0xFF; return; }
        if (lo4 == 0xd) { R[n] = v & 0xFFFF; return; }
        if (lo4 == 0xe) { R[n] = (u32)s8(v); return; }
        if (lo4 == 0xf) { R[n] = (u32)s16(v); return; }
        break;
    }
    case 7: R[n] += (u32)s8(lo8); return;
    case 8: {
        u32 d = lo4;
        if (n == 0) { wr(R[m] + d, 1, R[0]); return; }
        if (n == 1) { wr(R[m] + d * 2, 2, R[0]); return; }
        if (n == 4) { R[0] = (u32)s8(rd(R[m] + d, 1)); return; }
        if (n == 5) { R[0] = (u32)s16(rd(R[m] + d * 2, 2)); return; }
        if (n == 8) { c.t = R[0] == (u32)s8(lo8); return; }
        if (n == 9 || n == 0xb || n == 0xd || n == 0xf) {
            int take = c.t == (u32)((n == 9 || n == 0xd) ? 1 : 0);
            u32 target = pc + 4 + (u32)(s8(lo8) * 2);
            if (in_slot) stop("branch in a delay slot", pc, op);
            if (n == 0xd || n == 0xf) step(1);
            if (take) go(target, 0);
            return;
        }
        break;
    }
    case 9: R[n] = (u32)s16(rd(pc + 4 + lo8 * 2, 2)); return;
    case 0xa: SLOT(pc + 4 + (u32)(s12(op) * 2), 0);
    case 0xb: c.pr = pc + 4; SLOT(pc + 4 + (u32)(s12(op) * 2), 1);
    case 0xc: {
        u32 g = c.gbr, a, v;
        if (n == 0) { wr(g + lo8, 1, R[0]); return; }
        if (n == 1) { wr(g + lo8 * 2, 2, R[0]); return; }
        if (n == 2) { wr(g + lo8 * 4, 4, R[0]); return; }
        if (n == 3) stop("trapa", pc, op);
        if (n == 4) { R[0] = (u32)s8(rd(g + lo8, 1)); return; }
        if (n == 5) { R[0] = (u32)s16(rd(g + lo8 * 2, 2)); return; }
        if (n == 6) { R[0] = rd(g + lo8 * 4, 4); return; }
        if (n == 7) { R[0] = (pc & ~3u) + 4 + lo8 * 4; return; }
        if (n == 8) { c.t = (R[0] & lo8) == 0; return; }
        if (n == 9) { R[0] &= lo8; return; }
        if (n == 0xa) { R[0] ^= lo8; return; }
        if (n == 0xb) { R[0] |= lo8; return; }
        a = g + R[0]; v = rd(a, 1);
        if (n == 0xc) { c.t = (v & lo8) == 0; return; }
        if (n == 0xd) { wr(a, 1, v & lo8); return; }
        if (n == 0xe) { wr(a, 1, v ^ lo8); return; }
        if (n == 0xf) { wr(a, 1, v | lo8); return; }
        break;
    }
    case 0xd: R[n] = rd(((pc & ~3u) + 4 + lo8 * 4), 4); return;
    case 0xe: R[n] = (u32)s8(lo8); return;
    case 0xf: fpu(op, n, m, lo4); return;
    }
    stop("unknown instruction", pc, op);
}
#endif
