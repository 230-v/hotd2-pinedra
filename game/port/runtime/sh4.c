#if (defined(PORT_HOTD2A) || defined(PORT_HOTD2)) && !defined(PORT_STATES)
#define PORT_STATES 1                            /* (as port.h: this file does not include it) */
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

/* the build's table (fn_table.c): guest address -> host function; flags bit 0 = a stub that comes back here, bit 1 = returns a float */
static const struct port_entry *host_entry(u32 addr)
{
    /* every call and jump of the interpreted program asks: the last answers are kept (the search is a dozen steps) */
    static struct { u32 addr; const struct port_entry *e; } seen[1024];
    unsigned h = (addr >> 1) & 1023;
    if ((addr & 0x1C000000u) != 0x0C000000u) return 0;                 /* not RAM: no function of the table's */
    if (seen[h].addr != addr) { seen[h].e = port_lookup(PORT_CANON(addr)); seen[h].addr = addr; }
    return seen[h].e;
}

/* The port's own program and data (Pinedra's port_check.py had this first): what C code hands the game a pointer to (a
   string, a variable of its own, a local on the host's stack is GA's), and the address of a C function that C code
   stored in the game's memory. With part of the game interpreted it is the interpreter that reads, writes and calls
   there. On x86-64 the program is linked at 0x60000000; on the ARM low, where the console has its boot ROM, which
   nothing interpreted reads by those addresses (it is read through its mirror at 0xA0000000) */
extern char __ehdr_start[], _end[];
#define HOSTMEM(a) ((u32)(a) - (u32)(uintptr_t)__ehdr_start < (u32)((uintptr_t)_end - (uintptr_t)__ehdr_start))

/* the original beside the C (pnd_check.c, PORT_CHECK) */
extern int pnd_check_on;
extern unsigned long pnd_check_touch;            /* accesses outside RAM and the stack, counted while a check is on */
int pnd_check_decide(u32 target, u32 from);
int pnd_check_fork(u32 target);
void pnd_check_child_done(u32 r0, u32 fr0, const float *xf) __attribute__((noreturn));
void pnd_check_compare(int handle, u32 r0, u32 fr0, const float *xf, u32 sp);
void pnd_check_abandon(int handle);
static inline void touch(u32 a)
{
    u32 p = a & 0x1FFFFFFFu;
    if (!((p >= 0x0C000000u && p < 0x0C000000u + PORT_RAM_SIZE) || (a >= 0x20000000u && a < 0x20800000u))) pnd_check_touch++;
}
/* calls from interpreted code into the game's C, and calls into the interpreter (from C, and the interrupts' handlers) */
unsigned long long interp_to_c, interp_calls, interp_asm_calls;
unsigned long long interp_to_c_wait;        /* of interp_to_c: the calls of the wait's callback (game.h GAME_WAIT_CALLBACK) */

static struct {
    u32 r[16];
    u32 t, s, q, mq, srx, gbr, mach, macl, pr, pc, vbr, fpul, spc, ssr;
    u32 fr[16], xf[16];
    u32 sz, prec, frbit, fpscr_rest;
} c = { {0}, 0, 0, 0, 0, 0x40000000u, 0, 0, 0, 0, 0, 0, 0, 0, 0, {0}, {0}, 0, 0, 0, 0x00040001u };
static int depth, trace;
extern char *getenv(const char *);
static u32 skip[16]; static int nskip, skip_read;
extern long strtol(const char *, char **, int);
static int skipped(u32 a) { int i; if (!skip_read) { char *t = getenv("SH4_SKIP"); skip_read = 1; while (t && *t && nskip < 16) { skip[nskip++] = (u32)strtol(t, &t, 16); if (*t == ',') t++; } } for (i = 0; i < nskip; i++) if (skip[i] == (a & 0xFFFFFF)) return 1; return 0; }
int sh4_gate;                                    /* set by host/gdrom.c after the directory reads: SH4_TRACE=late traces only from then on */

static u32 hist[32]; static unsigned hn; static u32 last_entry[8];
float interp_f0;                                 /* fr0 after the last interpreted call (a float result) */

static unsigned char page0[16];                 /* guest address 0 (the boot ROM): reads 0, writes land here */
/* a register that acts (hw.c models it): not plain memory */
static inline int mmio(u32 a)
{
    u32 p = a & 0x1FFFFFFFu;
    if (a >> 24 == 0xFF) return (a >> 16) == 0xFFD8 || (a >> 16) == 0xFFA0;
    if (a >> 29 == 7) return 0;
    return (p >= 0x005F6800u && p < 0x005F9000u) || (p >= 0x00710000u && p < 0x00710010u) || p == 0x00702C00u;   /* (the last: the sound CPU's reset line) */
}
void hw_sq_store(u32 a, u32 v);                   /* hw.c (Pinedra, local, ct_shadow.py) */
void hw_sq_flush_interp(u32 a);
/* system RAM at any of its mirrors: nearly every access, so it is asked first and alone (the checker's count, the
   program's own memory, the registers that act and the other windows come after it) */
#define IN_RAM(a) ((((a) & 0x1FFFFFFFu) - 0x0C000000u) < PORT_RAM_SIZE && (a) < 0xE0000000u)
static u32 rd_other(u32 a, int sz);
static void wr_other(u32 a, int sz, u32 v);
static inline u32 rd(u32 a, int sz)
{
    if (__builtin_expect(IN_RAM(a), 1)) {
        const void *p = (const void *)(uintptr_t)PORT_CANON(a);
        return sz == 1 ? *(const unsigned char *)p : sz == 2 ? *(const unsigned short *)p : *(const u32 *)p;
    }
    return rd_other(a, sz);
}
static inline void wr(u32 a, int sz, u32 v)
{
    if (__builtin_expect(IN_RAM(a), 1)) {
        void *p = (void *)(uintptr_t)PORT_CANON(a);
        if (sz == 1) *(unsigned char *)p = (unsigned char)v; else if (sz == 2) *(unsigned short *)p = (unsigned short)v; else *(u32 *)p = v;
        return;
    }
    wr_other(a, sz, v);
}
static u32 rd_other(u32 a, int sz)
{
    const void *p;
    if (pnd_check_on) touch(a);
    if (HOSTMEM(a)) p = (const void *)(uintptr_t)a;
    else {
        if (mmio(a)) return sz == 1 ? port_mmio_r8(a) : sz == 2 ? port_mmio_r16(a) : port_mmio_r32(a);
#ifdef PORT_HOTD2A
        if ((a & 0x1C000000u) == 0x04000000u) { extern void von_mips_read(u32 a); von_mips_read(a); }      /* (a piece of texture memory lent to the smaller copies) */
#endif
        p = GA(a);
        /* a 32-bit ARM build: an address the game's C made is its window's (port.h port_hi: a store queue, an SH-4
           register); here it is the console's again */
        if (!p) { if (port_lo(a) != a) return rd_other(port_lo(a), sz); p = page0; }
    }
    return sz == 1 ? *(const unsigned char *)p : sz == 2 ? *(const unsigned short *)p : *(const u32 *)p;
}
static void wr_other(u32 a, int sz, u32 v)
{
    void *p;
    if (pnd_check_on) touch(a);
    if (HOSTMEM(a)) p = (void *)(uintptr_t)a;
    else {
        if (mmio(a)) { if (sz == 1) port_mmio_w8(a, (uint8_t)v); else if (sz == 2) port_mmio_w16(a, (uint16_t)v); else port_mmio_w32(a, v); return; }
        if (sz == 4 && a >> 26 == 0xE0000000u >> 26) { hw_sq_store(a, v); return; }   /* Pinedra (local, ct_shadow.py): a store queue's word */
#ifdef PORT_HOTD2A
        /* (2026-12-30) textures stored by the program itself (a scene's, some megabytes at a time; not by DMA): not into a picture the core still draws (PND_OVERLAP), as pvr_vram_write has it */
        if ((a & 0x1C000000u) == 0x04000000u) { extern void pnd_vr2_settle(void), pvr_vram_stored(u32 a); pnd_vr2_settle(); pvr_vram_stored(a); }
#endif
        p = GA(a);
        if (!p) { if (port_lo(a) != a) { wr_other(port_lo(a), sz, v); return; } p = page0; }   /* (a window's address of the C's: see rd_other) */
    }
    if (sz == 1) *(unsigned char *)p = (unsigned char)v; else if (sz == 2) *(unsigned short *)p = (unsigned short)v; else *(u32 *)p = v;
}
static inline s32 s8(u32 x) { return (s32)(signed char)x; }
static inline s32 s16(u32 x) { return (s32)(short)x; }
static inline s32 s12(u32 x) { x &= 0xFFF; return x & 0x800 ? (s32)x - 0x1000 : (s32)x; }
static inline float bf(u32 b) { union { u32 u; float f; } x; x.u = b; return x.f; }
static inline u32 fb(float f) { union { u32 u; float f; } x; x.f = f; return x.u; }
#include "pnd_fast.h"                    /* FTRV and FIPR as the C has them (shim.c) */
#include "interp_fmac.h"                 /* FMAC through the host's doubles where that is sa_fmac's result */
#define FR(n) bf(c.fr[n])
#define SETF(n, v) (c.fr[n] = fb((float)(v)))

int port_in_interrupt(void);

int backtrace(void **, int); void backtrace_symbols_fd(void *const *, int, int);
static struct { int k; u32 addr; int depth; u32 r15; } ring[48]; static unsigned rn;
static void static_ring_add(int k, u32 addr, int d, u32 r15) { ring[rn & 47].k = k; ring[rn & 47].addr = addr; ring[rn & 47].depth = d; ring[rn & 47].r15 = r15; rn++; }
static void stop(const char *why, u32 pc, u32 op)
{
    { int k; printf("  recent calls (1 = enter, 2 = leave):"); for (k = 0; k < 48; k++) { unsigned i = (rn + k) & 47; if (ring[i].k) printf(" [%d d%d %X sp %X]", ring[i].k, ring[i].depth, ring[i].addr, ring[i].r15); } printf("\n"); }
    { void *bt[40]; int n = backtrace(bt, 40); printf("  host stack:\n"); fflush(stdout); backtrace_symbols_fd(bt, n, 1); }
    { int k; printf("  recent pcs:"); for (k = 0; k < 32; k++) printf(" %X", hist[(hn + k) & 31]); printf("\n  entries by depth: %X %X %X %X %X", last_entry[0], last_entry[1], last_entry[2], last_entry[3], last_entry[4]); printf("\n  depth %d in_irq %d pr %08X r0-r15:", depth, port_in_interrupt(), c.pr); for (k = 0; k < 16; k++) printf(" %X", c.r[k]); printf("\n"); }
    printf("  sh4: %s at %08X (opcode %04X)\n", why, pc, op);
    abort();
}

static u32 sr(void) { return ((u32)port_sr & 0xFFFFFCFCu) | (c.mq << 9) | (c.q << 8) | (c.s << 1) | c.t; }
u32 sh4_rbank[8];                                    /* R0 to R7 of the bank not in use (SR.RB): what a thread switcher saves and loads */
static void set_sr(u32 x)
{
    if (__builtin_expect((x ^ (u32)port_sr) & 0x20000000u, 0)) for (int i = 0; i < 8; i++) { u32 t = c.r[i]; c.r[i] = sh4_rbank[i]; sh4_rbank[i] = t; }
    c.t = x & 1; c.s = (x >> 1) & 1; c.q = (x >> 8) & 1; c.mq = (x >> 9) & 1;
    port_sr = (int)((x & 0xFFFFFCFCu) | ((u32)port_sr & ~0xFFFFFCFCu & 0));
}
static u32 get_fpscr(void) { return c.fpscr_rest | (c.prec << 19) | (c.sz << 20) | (c.frbit << 21); }
static void swap_banks(void) { int i; for (i = 0; i < 16; i++) { u32 t = c.fr[i]; c.fr[i] = c.xf[i]; c.xf[i] = t; } }
static void set_fpscr(u32 v)
{
    u32 f = (v >> 21) & 1;
    if (f != c.frbit) swap_banks();
    c.frbit = f; c.sz = (v >> 20) & 1; c.prec = (v >> 19) & 1;
    c.fpscr_rest = v & ~(7u << 19);
    if (c.prec) stop("double precision (FPSCR.PR = 1) is not implemented", c.pc, 0);
}

int host_depth = -1;                             /* the interpreter depth whose instruction is waiting on a host function, -1 if none */
static void host_call(const void *fn, int flags)
{
    int a0 = (int)c.r[4], a1 = (int)c.r[5], a2 = (int)c.r[6], a3 = (int)c.r[7];
    int a4 = (int)rd(c.r[15], 4), a5 = (int)rd(c.r[15] + 4, 4), a6 = (int)rd(c.r[15] + 8, 4), a7 = (int)rd(c.r[15] + 12, 4);
    float f4 = FR(4), f5 = FR(5), f6 = FR(6), f7 = FR(7), f8 = FR(8), f9 = FR(9), f10 = FR(10), f11 = FR(11);
    u32 pr = c.pr; int old_host = host_depth;
    interp_to_c++;
    host_depth = depth;                          /* the interpreter waits on host code here: a display interrupt may run (see hw_tick) */
    {   /* the result goes back in r0 and fr0 both: the host function's type is not known here, and the caller reads the one it expects */
        float fv;
        port_host_depth--;                       /* C code runs here: an interrupt may be delivered (hw_deliver saves the interpreter's state) */
        int v = ((int (*)(int, int, int, int, int, int, int, int, float, float, float, float, float, float, float, float))fn)(a0, a1, a2, a3, a4, a5, a6, a7, f4, f5, f6, f7, f8, f9, f10, f11);
        port_host_depth++;
#if defined(__arm__)
        __asm__ volatile("vstr s0, %0" : "=m"(fv));
#else
        __asm__ volatile("movss %%xmm0, %0" : "=m"(fv));
#endif
        c.r[0] = (u32)v; c.fr[0] = fb(fv);
    }
    host_depth = old_host;
    c.pr = pr;
}

/* a taken branch; kind: 0 branch, 1 call (jsr/bsr), 2 jump (jmp/braf), 3 return */
static void check_call(u32 target, const void *fn, int flags);

/* SH4_CALLS=FILE: every call interpreted code makes to a function with host code, noted once: where it returns to in the
   interpreted code (for a jump, a tail call: where the jumping function returns to), and the function. Written to FILE
   at the end as "return-address target tail" lines; tools/10-port/r0_live.py reads them to find the calls whose result
   the interpreted caller uses although the C gives none */
#define CALLS_SIZE (1u << 17)
static struct { u32 site, target; } *calls_seen;
static int calls_asked = -1;
static void call_seen(u32 site, u32 target, int tail)
{
    u32 h = (site * 2654435761u ^ target * 40503u) & (CALLS_SIZE - 1), key = site | (u32)tail;   /* (addresses are even) */
    for (u32 n = 0; n < CALLS_SIZE; n++, h = (h + 1) & (CALLS_SIZE - 1)) {
        if (calls_seen[h].site == key && calls_seen[h].target == target) return;
        if (!calls_seen[h].site) { calls_seen[h].site = key; calls_seen[h].target = target; return; }
    }
}
/* SH4_WHY=FILE: of each function that has C, how often a call from interpreted code ran the original all the same
   and why: its arguments cannot be handed to C (the table's mark), or the call came with the FPU in pair mode.
   A line a function: "address name marked pair", the calls counted */
static unsigned (*why_n)[2];
static int why_asked = -1;
#define WHY_MAX 8192

void interp_calls_write(void)
{
    FILE *f;
    if (why_n && (f = fopen(getenv("SH4_WHY"), "w"))) {
        for (unsigned i = 0; i < WHY_MAX && i < port_table_size; i++)
            if (why_n[i][0] | why_n[i][1])
                fprintf(f, "%08x %s %u %u\n", port_table[i].addr, port_table[i].name, why_n[i][0], why_n[i][1]);
        fclose(f);
    }
    if (!calls_seen || !(f = fopen(getenv("SH4_CALLS"), "w"))) return;
    for (u32 h = 0; h < CALLS_SIZE; h++)
        if (calls_seen[h].site) fprintf(f, "%08x %08x %u\n", calls_seen[h].site & ~1u, calls_seen[h].target, calls_seen[h].site & 1u);
    fclose(f);
}

static int callin_on;                          /* (PND_CALLIN_STATS, below) */
static void callout_add(u32 addr);
#ifdef SH4_TR
int pnd_kernel_go(u32 target);                  /* pnd_kernel.c */
#endif
static void go(u32 target, int kind)
{
#ifdef GAME_BLOCK_LOADER
    if (target == GAME_BLOCK_LOADER || target == GAME_BLOCK_LOADED) { extern void von_block_event(u32); von_block_event(target); }
#endif
#if defined(GAME_SUB_AT) && defined(SH4_TR)
    if (__builtin_expect(target >= GAME_SUB_AT && target < GAME_SUB_END, 0)) { extern int von_sub_on; extern void von_sub_find(void); if (!von_sub_on) von_sub_find(); }
#endif
    if (kind == 1 || kind == 2) {
#ifdef SH4_TR
        /* Pinedra (local): a routine of the model kernel with native C (pnd_kernel.c) takes the call by its address, the
           translated code's as the interpreter's; 0: the original runs it (PND_NATIVE_KERNEL=0: always) */
        if (__builtin_expect((target & 0xFFFF0000u) == 0x0C070000u, 0) && pnd_kernel_go(target)) return;
#endif
        const struct port_entry *e = host_entry(target);
        const void *fn = e ? e->fn : 0;
        int flags = e ? e->interp : 0;
        if (trace && !skipped(target)) printf("  [sh4] %s %08X -> %s\n", kind == 1 ? "call" : "jump", target, fn ? ((flags & 1) ? "interpreted stub" : "host") : "interpret");
#if defined(PORT_NAOMI) || defined(PORT_DC)
        if (fn && !(flags & 1)) {
            /* a function with host code: its C is called (0), unless the interpreter cannot hand it its arguments or it
               is a host C library function that takes an argument list: then the original runs (1). With PORT_CHECK
               the checker decides, and may ask for both (2) */
            unsigned i = (unsigned)(e - port_table);
            if (calls_asked) {
                extern void *calloc(size_t, size_t);
                if (calls_asked < 0 && (calls_asked = getenv("SH4_CALLS") != 0)) calls_seen = calloc(CALLS_SIZE, sizeof *calls_seen);
                if (calls_seen) call_seen(c.pr, target, kind == 2);
            }
            int how = pnd_check_on ? pnd_check_decide(target, c.pc) : (port_table_kind[i] == 4 || (port_table_ret[i] & 0x80)) ? 1 : 0;
            /* a call made with the FPU in pair mode is hand-written assembly calling a routine of its own, its values
               in whatever registers it has them in (the model kernel's: fschg, then bsr): no C can be entered like
               that, whatever the proof on its cases said (doc/DECOMP.md 5.3). The register bank says nothing of the
               kind: the matrix routines leave FPSCR.FR as they need it (one frchg, not two), and compiled code runs
               for long stretches on either bank; c.fr is the bank in use and c.xf the other, whichever FR says */
            if (c.sz) { how = 1; interp_asm_calls++; }
#ifdef PORT_DC
            if ((target & 0x1FFFFFFFu) < 0x0C008000u) how = 0;      /* the ROM's system calls (dc_disc.c): there is no original to run */
#endif
            if (why_asked && how == 1) {
                extern void *calloc(size_t, size_t);
                if (why_asked < 0 && (why_asked = getenv("SH4_WHY") != 0)) why_n = calloc(WHY_MAX, sizeof *why_n);
                if (why_n && i < WHY_MAX) why_n[i][c.sz ? 1 : 0]++;
            }
            if (how == 2) { check_call(target, fn, flags); c.pc = c.pr; return; }
            if (how == 0) {
#ifdef GAME_WAIT_CALLBACK
                if ((target & 0x1FFFFFFFu) == (GAME_WAIT_CALLBACK & 0x1FFFFFFFu)) interp_to_c_wait++;
#endif
                if (callin_on > 0) callout_add(target);
                host_call(fn, flags); c.pc = c.pr; return;
            }
        }
        /* a call through a pointer that C code stored: the C function's own address */
        if (!fn && HOSTMEM(target)) { pnd_check_touch++; host_call((const void *)(uintptr_t)target, 0); c.pc = c.pr; return; }
#else
        /* Pinedra (local, ct_shadow.py): nlObjPutMVAsm's own labels the decomp has C for: interpreted with it (their
           values come in the assembly's registers, a store queue's address among them) */
        if (fn && !(flags & 1) && (target & 0x00FFFFFFu) != 0x085D20u && (target & 0x00FFFFFFu) != 0x085C60u) { host_call(fn, flags); c.pc = c.pr; return; }
#endif
    }
    c.pc = target;
}

/* the instructions sa_numeric computes, counted: FTRV, FIPR, FSCA, FSRRA, FMAC (they cost far more than the others on a
   machine without the console's float unit; PND_STATS prints them a frame) */
unsigned long long interp_fpu_n[5];

static void fmov(u32 op, int n, int m, int lo4)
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
        if (lo4 == 8) { h = rd(R[m], 4); l = rd(R[m] + 4, 4); PUT(n, h, l); return; }
        if (lo4 == 6) { h = rd(R[m] + R[0], 4); l = rd(R[m] + R[0] + 4, 4); PUT(n, h, l); return; }
        if (lo4 == 9) { h = rd(R[m], 4); l = rd(R[m] + 4, 4); PUT(n, h, l); R[m] += 8; return; }
        if (lo4 == 0xa) { PAIR(m, h, l); wr(R[n], 4, h); wr(R[n] + 4, 4, l); return; }
        if (lo4 == 7) { PAIR(m, h, l); wr(R[n] + R[0], 4, h); wr(R[n] + R[0] + 4, 4, l); return; }
        if (lo4 == 0xb) { R[n] -= 8; PAIR(m, h, l); wr(R[n], 4, h); wr(R[n] + 4, 4, l); return; }
    }
    stop("fmov form not implemented", c.pc, op);
}

static void fpu(u32 op, int n, int m, int lo4)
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
        /* FSRRA, FSCA, FIPR, FTRV and FMAC as the C's are (shim.c): FTRV and FIPR in the host's single precision
           (pnd_fast.h, PND_FAST_MATH) or through sa_numeric, the others through sa_numeric; the same routines on both
           sides, so that the checker compares like with like. FIPR FVm,FVn is sa_fipr(FVn, FVm) */
        if (k == 7) { interp_fpu_n[3]++; c.fr[n] = fb(sa_fsrra(FR(n))); return; }
        if (k == 0xf && (n & 1) == 0) { float sc[2]; interp_fpu_n[2]++; sa_fsca(c.fpul, sc); c.fr[n] = fb(sc[0]); c.fr[n + 1] = fb(sc[1]); return; }
        if (k == 0xe) {
            int vn = (n >> 2) * 4, vm = (n & 3) * 4; float a[4], b[4];
            memcpy(a, &c.fr[vn], sizeof a); memcpy(b, &c.fr[vm], sizeof b);
            interp_fpu_n[1]++;
            c.fr[vn + 3] = fb(PND_FAST_AT(8) ? pnd_fipr_fast(a, b) : sa_fipr(a, b)); return;
        }
        if (k == 0xf && (n & 3) == 1) {
            int vn = (n >> 2) * 4; float m[16], v[4], o[4];
            memcpy(m, c.xf, sizeof m); memcpy(v, &c.fr[vn], sizeof v);
            interp_fpu_n[0]++;
            if (PND_FAST_AT(8)) pnd_ftrv_fast(m, v, o); else sa_ftrv(m, v, o);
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
        if (lo4 == 0xe) { interp_fpu_n[4]++; c.fr[n] = interp_fmac(c.fr[0], c.fr[m], c.fr[n]); return; }
    }
    stop("FPU instruction not implemented", c.pc, op);
}

static void div1(int n, int m)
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

int hw_safe;                                   /* set while the interpreter is between two instructions: the only time a display interrupt may run inside it */
void hw_tick(void);
unsigned int interp_pc(void) { return c.pc; }
unsigned int interp_pr(void) { return c.pr; }
unsigned int interp_get_vbr(void) { return c.vbr; }
unsigned long long interp_icount;                /* instructions interpreted so far */
static void interp_sleep(void);
float *interp_xf(void) { return (float *)c.xf; }
float *const port_xmtrx_at = (float *)c.xf;       /* Pinedra (local, ct_speed9.py): the same address, without the call */     /* the back float bank (XMTRX), shared with the C's ld_ext / ftrv (shim.c) */
unsigned int interp_reg(int i) { return c.r[i]; }
void interp_hist_dump(void) { int k; printf("  recent pcs:"); for (k = 0; k < 32; k++) printf(" %X", hist[(hn + k) & 31]); printf("\n  r0-r15:"); for (k = 0; k < 16; k++) printf(" %X", c.r[k]); printf("\n  entries by depth: %X %X %X %X\n", last_entry[0], last_entry[1], last_entry[2], last_entry[3]); }
int interp_depth(void) { return depth; }
static void step(int in_slot);
/* a delayed branch: the target is taken before the delay slot runs (the slot may change the register it came from: braf r0 / mov.l @r3,r0) */
#define SLOT(target, kind) do { u32 slot_t_ = (target); if (in_slot) stop("branch in a delay slot", pc, op); step(1); go(slot_t_, kind); return; } while (0)

static void step(int in_slot)
{
    u32 pc = c.pc, op = rd(pc, 2);
    interp_icount++;
    hist[hn++ & 31] = pc;
    int n = (op >> 8) & 15, m = (op >> 4) & 15, lo4 = op & 15; u32 lo8 = op & 255, hi = op >> 12;
    u32 *R = c.r;
    c.pc = pc + 2;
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
        if (lo8 == 0x32) { R[n] = c.ssr; return; }
        if (lo4 == 2 && m >= 8) { R[n] = sh4_rbank[m - 8]; return; }
        if (lo8 == 0x42) { R[n] = c.spc; return; }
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
        if (lo8 == 0x3e) { c.ssr = x; return; }
        if (lo4 == 0xe && m >= 8) { sh4_rbank[m - 8] = x; return; }
        if (lo4 == 3 && m >= 8) { R[n] = x - 4; wr(R[n], 4, sh4_rbank[m - 8]); return; }
        if (lo4 == 7 && m >= 8) { u32 v = rd(x, 4); R[n] = x + 4; sh4_rbank[m - 8] = v; return; }
        if (lo8 == 0x4e) { c.spc = x; return; }
        /* the status register and its saved copy to and from the stack (another Dreamcast game; the arcade's has none of them) */
        if (lo8 == 0x03 || lo8 == 0x33 || lo8 == 0x43) { R[n] = x - 4; wr(R[n], 4, lo8 == 0x03 ? sr() : lo8 == 0x33 ? c.ssr : c.spc); return; }
        if (lo8 == 0x07 || lo8 == 0x37 || lo8 == 0x47) { u32 v = rd(x, 4); R[n] = x + 4; if (lo8 == 0x07) set_sr(v); else if (lo8 == 0x37) c.ssr = v; else c.spc = v; return; }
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

/* An interrupt arrives between two instructions of whatever is running (interpreted or not): its handler runs on the same interpreter, so the
   whole CPU state is saved first and put back after, like the hardware does. Interrupts do not nest here. */
/* The handler may itself be interpreted (a program run from its entry point: all of them are), with safe points of its own,
   so the saved states are a stack: interp_save pushes, interp_restore pops. */
#define SAVED_MAX 8
static struct { u32 r[16]; u32 t, s, q, mq, srx, gbr, mach, macl, pr, pc, vbr, fpul, spc, ssr; u32 fr[16], xf[16]; u32 sz, prec, frbit, fpscr_rest; } saved[SAVED_MAX];
static int saved_depth[SAVED_MAX], nsaved;
unsigned int interp_get_gbr(void) { return c.gbr; }
void interp_set_gbr(unsigned int v) { c.gbr = v; }
static unsigned safe_n;
void interp_save(void);
void interp_restore(void);
/* SH4_PROF=FILE: where the interpreted program is, sampled at every safe point (each 256th instruction): a count for
   every address of RAM's first 4 MB (the program), written to FILE at the end as "address count" lines
   (tools/10-port/interp_prof.py sums them by function). SH4_PROF_FROM=N: only from frame N on */
#define PROF_SPAN 0x01000000u
static uint32_t *prof;
static int prof_asked = -1;
static unsigned long prof_from;
extern unsigned long port_frames;
extern void *calloc(size_t, size_t);
void interp_prof_write(void)
{
    FILE *f;
    u32 i;
    if (!prof || !(f = fopen(getenv("SH4_PROF"), "w"))) return;
    for (i = 0; i < PROF_SPAN / 2; i++)
        if (prof[i]) fprintf(f, "%08x %u\n", 0x0C000000u + i * 2, prof[i]);
    fclose(f);
}

/* the safe points counted, and those in the game's wait for a frame's end (game.h GAME_WAIT_LO): a safe point comes each
   256th instruction, so their ratio is the wait's share of the instructions */
unsigned long long interp_samples, interp_wait_samples;

/* Pinedra (local, pnd_kernel.c): the safe point in two halves, for native code that keeps the registers in variables of
   its own: the bookkeeping, and whether an interrupt is to be delivered now (c.pc must say where); then, when it is and
   the registers are in place, the delivery */
int interp_safe_point_due(void)
{
    interp_samples++;
#ifdef GAME_SOUND_WAIT
    { extern void pnd_sound_wait(void); if (__builtin_expect(GAME_SOUND_WAIT(c.pc & 0x1FFFFFFFu), 0)) pnd_sound_wait(); }
#endif
#ifdef GAME_WAIT_LO
    {
        u32 at = c.pc & 0x1FFFFFFFu;
        int w = at - GAME_WAIT_LO < GAME_WAIT_HI - GAME_WAIT_LO || at - GAME_WAIT_CALLBACK < GAME_WAIT_CALLBACK_N;
#ifdef GAME_WAIT_ALSO
        w |= GAME_WAIT_ALSO(at);
#endif
#ifdef GAME_WAIT_IF
        w = w && GAME_WAIT_IF;
#endif
#ifdef GAME_WAIT2_LO
        w |= at - GAME_WAIT2_LO < GAME_WAIT2_HI - GAME_WAIT2_LO;
#endif
        extern void pnd_guest_wait(int waiting);
        interp_wait_samples += w;
        if (port_host_depth == 1) pnd_guest_wait(w);     /* another game: the wait asleep (pnd_speed.c) */
    }
#endif
    if (prof_asked) {
        if (prof_asked < 0) {
            prof_asked = getenv("SH4_PROF") != 0;
            if (prof_asked) prof = calloc(PROF_SPAN / 2, sizeof *prof);
            prof_from = getenv("SH4_PROF_FROM") ? (unsigned long)strtol(getenv("SH4_PROF_FROM"), 0, 10) : 0;
        }
        if (prof && port_frames >= prof_from) {
            u32 at = (c.pc & 0x1FFFFFFFu) - 0x0C000000u;
            if (at < PROF_SPAN) prof[at >> 1]++;
        }
    }
    if (port_host_depth != 1) return 0;          /* host code the runtime must not interrupt is waiting on this call */
#if defined(PORT_DC) || defined(PORT_HOTD2A)
    { extern void hw_due_now(void); hw_due_now(); }
#endif
    { extern int hw_irq_ready(void); if (!hw_irq_ready()) return 0; }  /* (nothing to deliver: no state to save) */
    return 1;
}
void interp_safe_point_deliver(void)
{
#ifdef PORT_DC
    /* the Dreamcast version (2026-12-28): as the processor does it, through the game's own exception code at VBR + 0x600, which ends with an rte: that
       code also switches threads (CRI's movie player: the thread that decodes gives the main program back at the V-blank) */
    if (depth == 1) {
        extern int hw_irq_take(void);
        const u32 was = sr();
        hw_irq_take();
        set_sr(was | 0x70000000u);
        c.ssr = was, c.spc = c.pc, c.pc = c.vbr + 0x600u;
        return;
    }
#endif
    interp_save(); port_host_depth--; hw_deliver(); port_host_depth++; interp_restore(); }
#ifdef PORT_STATES
extern int state_wanted; void state_point(void);
#ifdef PORT_DC                                   /* the game's own exception code runs here as any other: not in it, nor where it holds interrupts back (the program itself runs with the second register bank on) */
#define STATE_FREE (!(port_sr & 0x100000F0))
#else
#define STATE_FREE 1
#endif
#define STATE_POINT() do { if (__builtin_expect(state_wanted, 0) && depth == 1 && !nsaved && STATE_FREE) state_point(); } while (0)
#else
#define STATE_POINT() ((void)0)
#endif
static void interp_safe_point(void) {    STATE_POINT(); if (interp_safe_point_due()) interp_safe_point_deliver(); }
void interp_save(void)
{
    if (nsaved >= SAVED_MAX) stop("interrupts nested too deep", c.pc, 0);
    saved[nsaved] = *(__typeof__(saved[0]) *)&c; saved_depth[nsaved] = depth; nsaved++;
}
void interp_restore(void)
{
    if (nsaved <= 0) stop("interp_restore without interp_save", c.pc, 0);
    nsaved--; *(__typeof__(saved[0]) *)&c = saved[nsaved]; depth = saved_depth[nsaved];
}
/* sleep: the processor waits for an interrupt. The runtime's are delivered here, as at a safe point, until one has run */
extern unsigned long port_interrupts;
extern int usleep(unsigned);
static void interp_sleep(void)
{
    unsigned long n = port_interrupts;
    while (port_interrupts == n) {
        interp_safe_point();
        if (port_interrupts == n) usleep(50);
    }
}
/* the registers a program run from its own entry point starts with (runner.c, from the state the machine's system software
   left): the vector base, the status register, GBR, FPSCR and the stack pointer; the start code sets up the rest */
void interp_set_start(u32 vbr, u32 sr_, u32 gbr, u32 fpscr, u32 r15)
{
    port_sr = (int)sr_; c.vbr = vbr; c.gbr = gbr; set_sr(sr_); set_fpscr(fpscr); c.r[15] = r15;
}

/* PORT_CHECK (Pinedra's port_check.py): one call both ways. The child (a fork with its own copy of RAM) calls the C and
   leaves what it did; this process interprets the original from here, as a nested run that ends when the function
   returns, and compares (pnd_check.c). The game goes on from the original's state. */
extern struct pnd_check_regs { u32 r[16], fr[16], xf[16], pr, fpscr, fpul, mach, macl, gbr; } pnd_check_regs;
static void check_call(u32 target, const void *fn, int flags)
{
    memcpy(pnd_check_regs.r, c.r, sizeof c.r); memcpy(pnd_check_regs.fr, c.fr, sizeof c.fr); memcpy(pnd_check_regs.xf, c.xf, sizeof c.xf);
    pnd_check_regs.pr = c.pr; pnd_check_regs.fpscr = get_fpscr(); pnd_check_regs.fpul = c.fpul;
    pnd_check_regs.mach = c.mach; pnd_check_regs.macl = c.macl; pnd_check_regs.gbr = c.gbr;
    int h = pnd_check_fork(target);
    if (h == 0) {
        host_call(fn, flags);
        pnd_check_child_done(c.r[0], c.fr[0], (const float *)c.xf);
    }
    u32 back = c.pr, sp = c.r[15];
    unsigned long left = 20000000ul, held = 2000000ul;  /* instructions of its own: before the check is given up (a function
                                                        that never returns: the main loop), and before interrupts are let
                                                        in (until then they wait, so that a short function is compared
                                                        whenever it is called; one that waits for an interrupt gets it) */
    c.pr = SENTINEL; c.pc = target;
    depth++;
    while (c.pc != SENTINEL) {
        if ((++safe_n & 255) == 0) {
            if (held < 256) interp_safe_point(); else held -= 256;
            if (h > 0 && (left -= 256) < 256) { pnd_check_abandon(h); h = -1; }
        }
        step(0);
    }
    depth--;
    c.pr = back;
    if (h > 0) pnd_check_compare(h, c.r[0], c.fr[0], (const float *)c.xf, sp);
}

/* Runs the guest function at addr with the SH-4 calling convention: r4-r7 and fr4-fr11 for the first arguments, the rest on the stack.
   Returns r0; a float result is left in interp_f0. */
int interp_call(u32 addr, int a0, int a1, int a2, int a3, int a4, int a5, int a6, int a7,
                float f4, float f5, float f6, float f7, float f8, float f9, float f10, float f11)
{
    int w[8] = {a0, a1, a2, a3, a4, a5, a6, a7};
    float f[8] = {f4, f5, f6, f7, f8, f9, f10, f11};
    return interp_call_n(addr, 4, w, 8, f);
}

/* The same with the integer argument words as a list: the first nreg of them in r4 on, the others on the stack in
   their order. nreg is 4 for a function of fixed arguments; SHC passes a function of variable arguments its last named
   argument and all that follow on the stack, so nreg is the number of named arguments less one there (port.h
   PORT_INTERP_VA). n up to 12: a call with ten integer arguments has six of them on the stack */
/* Pinedra (local, 2026-12-12, for measurements): PND_CALLIN_STATS=1: the calls from C into the original's code by target,
   the busiest printed with PND_STATS (interp_callin_report) */
static struct { u32 addr; unsigned n; } callin[1024];
static int callin_on = -1;
static struct { u32 addr; unsigned n; } callout[1024];        /* (the other way: original -> C, go's host calls) */
static void callout_add(u32 addr)
{
    unsigned h = (addr * 2654435761u >> 22) & 1023;
    for (int i = 0; i < 1024; i++, h = (h + 1) & 1023)
        if (callout[h].n == 0 || callout[h].addr == addr) { callout[h].addr = addr; callout[h].n++; break; }
}
void interp_callin_report(unsigned long frames)
{
    if (callin_on <= 0 || !frames) return;
    for (int r = 0; r < 12; r++) {
        int b = -1;
        for (int i = 0; i < 1024; i++) if (callout[i].n && (b < 0 || callout[i].n > callout[b].n)) b = i;
        if (b < 0) break;
        printf("pnd_callout: %08X %.1f a frame\n", callout[b].addr, (double)callout[b].n / frames);
        callout[b].n = 0;
    }
    memset(callout, 0, sizeof callout);
    for (int r = 0; r < 12; r++) {
        int b = -1;
        for (int i = 0; i < 1024; i++) if (callin[i].n && (b < 0 || callin[i].n > callin[b].n)) b = i;
        if (b < 0) break;
        printf("pnd_callin: %08X %.1f a frame\n", callin[b].addr, (double)callin[b].n / frames);
        callin[b].n = 0;
    }
    memset(callin, 0, sizeof callin);
}
int interp_call_n(u32 addr, int nreg, const int *w, int n, const float *f)
{
    u32 save_pr = c.pr, save_r15 = c.r[15], ret;
    if (callin_on) {
        if (callin_on < 0) callin_on = getenv("PND_CALLIN_STATS") != 0;
        if (callin_on > 0) {
            unsigned h = (addr * 2654435761u >> 22) & 1023;
            for (int i = 0; i < 1024; i++, h = (h + 1) & 1023)
                if (callin[h].n == 0 || callin[h].addr == addr) { callin[h].addr = addr; callin[h].n++; break; }
        }
    }
    int a0 = n > 0 ? w[0] : 0, a1 = n > 1 ? w[1] : 0, a2 = n > 2 ? w[2] : 0, a3 = n > 3 ? w[3] : 0;
    interp_calls++;
    if (!depth) {                                /* (SH4_TRACE read once: a getenv a call was 750 a frame, 2026-12-12) */
        static int asked; static char *t;
        if (!asked) { t = getenv("SH4_TRACE"); asked = 1; }
        trace = t != 0 && (t[0] != 'l' || sh4_gate);
    }
    if (depth == 0) c.r[15] = STACK_TOP;
    if (nreg > 4) nreg = 4;
    if (nreg > n) nreg = n;
    c.r[15] -= 4u * (u32)(n - nreg);
    for (int i = nreg; i < n; i++) wr(c.r[15] + 4u * (u32)(i - nreg), 4, (u32)w[i]);
    for (int i = 0; i < nreg; i++) c.r[4 + i] = (u32)w[i];
    for (int i = 0; i < 8; i++) c.fr[4 + i] = fb(f[i]);
    last_entry[depth & 7] = addr;
    if (addr == 0x0C000000u || addr == 0) { void *ra = __builtin_return_address(0); void *ra2 = __builtin_extract_return_addr(__builtin_return_address(0)); printf("  [sh4] interp_call(%08X) at depth %d, host return address %p, a0..a3 = %X %X %X %X\n", addr, depth, ra2, a0, a1, a2, a3); }
    c.pr = SENTINEL; c.pc = addr;
    depth++;
    if (trace && !skipped(addr)) printf("  [sh4] enter %08X (%d, %d, %d, %d)\n", addr, a0, a1, a2, a3);
    port_host_depth++;                           /* the runtime's interrupts wait while guest code runs (they run at the safe points) */
#ifdef SH4_TR
    extern int pnd_kobj_run(u32 addr);           /* Pinedra (local): the model kernel's object path (pnd_kernel.c) */
    if (!pnd_kobj_run(addr))
#endif
    while (c.pc != SENTINEL) { if ((++safe_n & 255) == 0) interp_safe_point(); step(0); }
    if (--port_host_depth == 0) hw_deliver();
    depth--;
    if (trace && !skipped(addr)) printf("  [sh4] leave %08X = %d\n", addr, (int)c.r[0]);
    ret = c.r[0]; interp_f0 = bf(c.fr[0]);
    { static unsigned int wa; static int nw2, init; static unsigned long calls, errs; if (wa && addr == wa) { calls++; if (ret) errs++; if (calls % 200 == 0) printf("[fn] %lu calls, %lu returned non-zero\n", calls, errs); } if (!init) { init = 1; wa = getenv("CT_FNWATCH") ? (unsigned int)strtoul(getenv("CT_FNWATCH"), 0, 16) : 0; } if (wa && addr == wa && (!getenv("CT_FNWATCH_ERR") || ret != 0) && nw2++ < 30) printf("[fn] %08X (%d, %d, %d, %d) = %d (0x%X)\n", addr, a0, a1, a2, a3, (int)ret, ret); }
    c.pr = save_pr; c.r[15] = save_r15;
    return (int)ret;
}
void st_do(void *p, u32 n);                      /* save states (state.c) */
void sh4_state(void)
{
    u32 s = (u32)port_sr;
    st_do(&c, sizeof c); st_do(sh4_rbank, sizeof sh4_rbank); st_do(&s, 4);
    port_sr = (int)s;
}
/* the program goes on where a loaded state says (the translated build only: sh4_run is sh4_tr.c's) */
void sh4_run(void) __attribute__((weak));
void sh4_state_go(void)
{
    depth++;                                     /* (port_host_depth: state_load has raised it) */
    sh4_run();
}
