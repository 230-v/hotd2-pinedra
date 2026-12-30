/* sh4.c: made by mk_core.py from the port's sh4.c (the interpreter), on sh4_core.h. */
#include "sh4_core.h"
#include "sh4_tr.h"
/* the build's table (fn_table.c): guest address -> host function; flags bit 0 = a stub that comes back here, bit 1 = returns a float */
static const struct port_entry *host_entry(u32 addr)
{
    if ((addr & 0x1C000000u) != 0x0C000000u) return 0;                 /* not RAM: no function of the table's */
    return port_lookup(PORT_CANON(addr));
}

/* The port's own program and data (Pinedra's port_check.py had this first): what C code hands the game a pointer to (a
   string, a variable of its own, a local on the host's stack is GA's), and the address of a C function that C code
   stored in the game's memory. With part of the game interpreted it is the interpreter that reads, writes and calls
   there. On x86-64 the program is linked at 0x60000000; on the ARM low, where the console has its boot ROM, which
   nothing interpreted reads by those addresses (it is read through its mirror at 0xA0000000) */

/* the original beside the C (pnd_check.c, PORT_CHECK) */
int pnd_check_decide(u32 target, u32 from);
int pnd_check_fork(u32 target);
void pnd_check_child_done(u32 r0, u32 fr0, const float *xf) __attribute__((noreturn));
void pnd_check_compare(int handle, u32 r0, u32 fr0, const float *xf, u32 sp);
void pnd_check_abandon(int handle);
/* calls from interpreted code into the game's C, and calls into the interpreter (from C, and the interrupts' handlers) */
unsigned long long interp_to_c, interp_calls, interp_asm_calls;

struct sh4_regs sh4c = { {0}, 0, 0, 0, 0, 0x40000000u, 0, 0, 0, 0, 0, 0, 0, 0, 0, {0}, {0}, 0, 0, 0, 0x00040001u };
static int depth, trace;
extern char *getenv(const char *);
static u32 skip[16]; static int nskip, skip_read;
extern long strtol(const char *, char **, int);
static int skipped(u32 a) { int i; if (!skip_read) { char *t = getenv("SH4_SKIP"); skip_read = 1; while (t && *t && nskip < 16) { skip[nskip++] = (u32)strtol(t, &t, 16); if (*t == ',') t++; } } for (i = 0; i < nskip; i++) if (skip[i] == (a & 0xFFFFFF)) return 1; return 0; }
int sh4_gate;                                    /* set by host/gdrom.c after the directory reads: SH4_TRACE=late traces only from then on */

static u32 hist[32]; static unsigned hn; static u32 last_entry[8];
float interp_f0;                                 /* fr0 after the last interpreted call (a float result) */

unsigned char sh4_page0[16];                 /* guest address 0 (the boot ROM): reads 0, writes land here */
/* a register that acts (hw.c models it): not plain memory */

int port_in_interrupt(void);

int backtrace(void **, int); void backtrace_symbols_fd(void *const *, int, int);
static struct { int k; u32 addr; int depth; u32 r15; } ring[48]; static unsigned rn;
static void static_ring_add(int k, u32 addr, int d, u32 r15) { ring[rn & 47].k = k; ring[rn & 47].addr = addr; ring[rn & 47].depth = d; ring[rn & 47].r15 = r15; rn++; }
void sh4_stop(const char *why, u32 pc, u32 op)
{
    { int k; printf("  recent calls (1 = enter, 2 = leave):"); for (k = 0; k < 48; k++) { unsigned i = (rn + k) & 47; if (ring[i].k) printf(" [%d d%d %X sp %X]", ring[i].k, ring[i].depth, ring[i].addr, ring[i].r15); } printf("\n"); }
    { void *bt[40]; int n = backtrace(bt, 40); printf("  host stack:\n"); fflush(stdout); backtrace_symbols_fd(bt, n, 1); }
    { int k; printf("  recent pcs:"); for (k = 0; k < 32; k++) printf(" %X", hist[(hn + k) & 31]); printf("\n  entries by depth: %X %X %X %X %X", last_entry[0], last_entry[1], last_entry[2], last_entry[3], last_entry[4]); printf("\n  depth %d in_irq %d pr %08X r0-r15:", depth, port_in_interrupt(), c.pr); for (k = 0; k < 16; k++) printf(" %X", c.r[k]); printf("\n"); }
    printf("  sh4: %s at %08X (opcode %04X)\n", why, pc, op);
    abort();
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
void interp_calls_write(void)
{
    FILE *f;
    if (!calls_seen || !(f = fopen(getenv("SH4_CALLS"), "w"))) return;
    for (u32 h = 0; h < CALLS_SIZE; h++)
        if (calls_seen[h].site) fprintf(f, "%08x %08x %u\n", calls_seen[h].site & ~1u, calls_seen[h].target, calls_seen[h].site & 1u);
    fclose(f);
}

void sh4_go(u32 target, int kind)
{
    if (kind == 1 || kind == 2) {
        const struct port_entry *e = host_entry(target);
        const void *fn = e ? e->fn : 0;
        int flags = e ? e->interp : 0;
        if (trace && !skipped(target)) printf("  [sh4] %s %08X -> %s\n", kind == 1 ? "call" : "jump", target, fn ? ((flags & 1) ? "interpreted stub" : "host") : "interpret");
#ifdef PORT_NAOMI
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
            /* a call made with the FPU in pair mode or on its other register bank is hand-written assembly calling a
               routine of its own, its values in whatever registers it has them in (the model kernel's: fschg, then
               bsr): no C can be entered like that, whatever the proof on its cases said (doc/DECOMP.md 5.3) */
            if (c.sz | c.frbit) { how = 1; interp_asm_calls++; }
            if (how == 2) { check_call(target, fn, flags); c.pc = c.pr; return; }
            if (how == 0) { host_call(fn, flags); c.pc = c.pr; return; }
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




int hw_safe;                                   /* set while the interpreter is between two instructions: the only time a display interrupt may run inside it */
void hw_tick(void);
unsigned int interp_pc(void) { return c.pc; }
unsigned int interp_pr(void) { return c.pr; }
unsigned int interp_get_vbr(void) { return c.vbr; }
unsigned long long interp_icount;                /* instructions interpreted so far */
float *interp_xf(void) { return (float *)c.xf; }
float *const port_xmtrx_at = (float *)sh4c.xf;       /* Pinedra (local, ct_speed9.py): the same address, without the call */     /* the back float bank (XMTRX), shared with the C's ld_ext / ftrv (shim.c) */
unsigned int interp_reg(int i) { return c.r[i]; }
void interp_hist_dump(void) { int k; printf("  recent pcs:"); for (k = 0; k < 32; k++) printf(" %X", hist[(hn + k) & 31]); printf("\n  r0-r15:"); for (k = 0; k < 16; k++) printf(" %X", c.r[k]); printf("\n  entries by depth: %X %X %X %X\n", last_entry[0], last_entry[1], last_entry[2], last_entry[3]); }
int interp_depth(void) { return depth; }
/* a delayed branch: the target is taken before the delay slot runs (the slot may change the register it came from: braf r0 / mov.l @r3,r0) */

/* one instruction at c.pc */
void sh4_step(int in_slot)
{
    u32 pc = c.pc, op = rd(pc, 2);
#ifdef SH4_ORIG_CADENCE
    interp_icount++;
#else
    sh4_budget--;
#endif
#ifdef SH4_RECORD
    if (__builtin_expect(sh4_record_state == 2, 0) && !in_slot) sh4_record(pc);
#endif
#ifdef SH4_COVER
    if (pc - 0x0C020000u < 0x00100000u) sh4_cover[(pc - 0x0C020000u) >> 1] = 1;
#endif
    hist[hn++ & 31] = pc;
    c.pc = pc + 2;
    sh4_exec_(cp, pc, op, in_slot);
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
#ifdef SH4_TR
    sh4_tr_misses_write();
#endif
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

static void interp_safe_point(void)
{
    interp_samples++;
#ifdef GAME_WAIT_LO
    {
        u32 at = c.pc & 0x1FFFFFFFu;
        if (at - GAME_WAIT_LO < GAME_WAIT_HI - GAME_WAIT_LO || at == GAME_WAIT_CALLBACK) interp_wait_samples++;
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
    if (port_host_depth != 1) return;            /* host code the runtime must not interrupt is waiting on this call */
    interp_save(); port_host_depth--; hw_deliver(); port_host_depth++; interp_restore();
}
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
void sh4_interp_sleep(void)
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
    c.vbr = vbr; c.gbr = gbr; set_sr(sr_); set_fpscr(fpscr); c.r[15] = r15;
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

/* --- SH4_FAST_RAM: the port's rd() and wr() for every address that is not RAM (sh4_core.h has the RAM case in line) --- */
#ifdef SH4_FAST_RAM
u32 sh4_rd_slow(u32 a, int sz)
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
void sh4_wr_slow(u32 a, int sz, u32 v)
{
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
/* --- translated code (naomi-tr: sh4_tr.h) -----------------------------------------------------------------------------
   sh4_budget: the instructions left until the next safe point. An interpreted instruction takes one off (sh4_step), a
   translated block its length as it is entered; where it is used up a safe point is due. interp_icount is brought up
   to date there, so between two safe points it is behind by what the budget says. */
int sh4_budget = SH4_PERIOD;
#ifdef SH4_COVER
unsigned char sh4_cover[0x80000];                /* -DSH4_COVER: the instructions the interpreter ran, a byte each, from 0x0C020000 on */
#endif
int sh4_tr_on = 1;                               /* 0: everything interpreted */
int sh4_tr_strict;                               /* 1: the interpreter's safe points only where translated code has them
                                                    (sh4_tr_ckpt), so a run is the same instruction for instruction with
                                                    translation on and off */
unsigned long long sh4_tr_entered;               /* entries into translated code from the loop below */
void sh4_safe_point(void)
{
    interp_icount += (unsigned)(SH4_PERIOD - sh4_budget);
    sh4_budget = SH4_PERIOD;
    interp_safe_point();
}
unsigned long long sh4_icount_now(void) { return interp_icount + (unsigned)(SH4_PERIOD - sh4_budget); }
struct sh4_regs *sh4_regs_ptr(void) { return &sh4c; }
int sh4_depth(void) { return depth; }

/* the code at c.pc until the function entered from host code returns (the sentinel) */
/* SH4_TR_MISSES=FILE: every address where translated code handed over to the interpreter, with how often (written at the
   end by sh4_tr_misses_write: lines "address count"): what tools/sh4tr.py --entries takes */
unsigned long long sh4_tr_stepped;               /* instructions the loop below interpreted while translation was on */
#ifdef SH4_TR
unsigned char sh4_tr_hc[SH4_TR_N];
#define MISS_SIZE 8192u
static struct { u32 pc; unsigned n; } *miss;
static int miss_asked = -1;
/* once, when the first code is run: SH4_TR=0 in the environment turns translation off; the code in RAM must be the code that
   was translated, or it is turned off; SH4_TR_STATS=1 or SH4_TR_MISSES=FILE: the counts (and the file) at the program's end
   (sh4_tr_misses_write, which interp_prof_write calls: the port's runner calls that when it ends) */
static void sh4_tr_init(void)
{
    const char *e = getenv("SH4_TR");
    miss_asked = getenv("SH4_TR_MISSES") != 0;
    if (miss_asked) miss = calloc(MISS_SIZE, sizeof *miss);
    if (e && e[0] == '0') sh4_tr_on = 0;
    /* where go() has host C to call (sh4_tr.h TR_GO): the table's entries that are not interpreted */
    for (unsigned i = 0; i < port_table_size; i++) {
        const struct port_entry *t_ = &port_table[i];
        u32 k = ((0x0C000000u | (t_->addr & PORT_RAM_MASK)) - SH4_TR_LO) >> 1;
        if (t_->fn && !(t_->interp & 1) && k < SH4_TR_N) sh4_tr_hc[k] = 1;
    }
    if (getenv("SH4_TRACE")) memset(sh4_tr_hc, 1, sizeof sh4_tr_hc);
    if (sh4_tr_on && !sh4_tr_verify()) {
        fprintf(stderr, "sh4_tr: the code in RAM is not the code that was translated: everything is interpreted\n");
        sh4_tr_on = 0;
    }
}
static void sh4_tr_miss(u32 pc)
{
    if (!miss) return;
    for (u32 h = (pc >> 1) * 2654435761u % MISS_SIZE, k = 0; k < MISS_SIZE; k++, h = (h + 1) % MISS_SIZE) {
        if (miss[h].pc == pc || !miss[h].pc) { miss[h].pc = pc; miss[h].n++; return; }
    }
}
void sh4_tr_misses_write(void);
unsigned long long sh4_icount_now(void);
void sh4_tr_misses_write(void)
{
    FILE *f;
    if (getenv("SH4_TR_STATS") || miss)
        fprintf(stderr, "sh4_tr: %llu instructions in all, %llu of them interpreted by the loop while translation was on; translated code entered %llu times from the loop\n",
                sh4_icount_now(), sh4_tr_stepped, sh4_tr_entered);
    if (!miss || !(f = fopen(getenv("SH4_TR_MISSES"), "w"))) return;
    fprintf(f, "# where translated code handed over to the interpreter: address, times\n");
    for (u32 h = 0; h < MISS_SIZE; h++) if (miss[h].pc) fprintf(f, "%08x %u\n", miss[h].pc, miss[h].n);
    fclose(f);
}
#endif
static void sh4_run(void)
{
#ifdef SH4_TR
    int was_tr = 0;
    if (miss_asked < 0) sh4_tr_init();
#endif
#ifdef SH4_ORIG_CADENCE
    while (c.pc != SENTINEL) { if ((++safe_n & 255) == 0) interp_safe_point(); step(0); }      /* the loop as it was */
#else
#ifdef SH4_RECORD
    if (sh4_record_state == 0) sh4_record_init();
#endif
    while (c.pc != SENTINEL) {
#ifdef SH4_TR
        if (sh4_tr_on) {
            sh4_tr_fn f = sh4_tr_at(c.pc);
            if (f) { sh4_tr_entered++; sh4_tr_enter(f); was_tr = 1; continue; }
            sh4_tr_stepped++;
            if (was_tr) { was_tr = 0; if (miss_asked > 0) sh4_tr_miss(c.pc); }
        }
        if (sh4_budget <= 0 && (!sh4_tr_strict || sh4_tr_ckpt(c.pc))) sh4_safe_point();
#else
        if (sh4_budget <= 0) sh4_safe_point();
#endif
        step(0);
    }
#endif
}
/* a call with the register file as it stands (a recorded call run again, a9bench2): the function at addr until it
   returns */
void sh4_call_raw(u32 addr)
{
    u32 pr = c.pr;
    c.pr = SENTINEL; c.pc = addr;
    depth++; port_host_depth++;
    sh4_run();
    port_host_depth--; depth--;
    c.pr = pr;
}
/* the same for code other than the interpreter's own callers (the check of sh4_tr.c): from c.pc until pc is `until` with
   the stack pointer back at `sp`, everything interpreted, no safe points; 0 when `limit` instructions did not do it */
int sh4_interp_until(u32 until, u32 sp, unsigned long limit)
{
    while (!(c.pc == until && c.r[15] == sp)) {
        if (c.pc == SENTINEL || !limit--) return 0;
        step(0);
    }
    return 1;
}
/* The same with the integer argument words as a list: the first nreg of them in r4 on, the others on the stack in
   their order. nreg is 4 for a function of fixed arguments; SHC passes a function of variable arguments its last named
   argument and all that follow on the stack, so nreg is the number of named arguments less one there (port.h
   PORT_INTERP_VA). n up to 12: a call with ten integer arguments has six of them on the stack */
int interp_call_n(u32 addr, int nreg, const int *w, int n, const float *f)
{
    u32 save_pr = c.pr, save_r15 = c.r[15], ret;
    int a0 = n > 0 ? w[0] : 0, a1 = n > 1 ? w[1] : 0, a2 = n > 2 ? w[2] : 0, a3 = n > 3 ? w[3] : 0;
    interp_calls++;
    if (!depth) { char *t = getenv("SH4_TRACE"); trace = t != 0 && (t[0] != 'l' || sh4_gate); }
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
    sh4_run();
    if (--port_host_depth == 0) hw_deliver();
    depth--;
    if (trace && !skipped(addr)) printf("  [sh4] leave %08X = %d\n", addr, (int)c.r[0]);
    ret = c.r[0]; interp_f0 = bf(c.fr[0]);
    { static unsigned int wa; static int nw2, init; static unsigned long calls, errs; if (wa && addr == wa) { calls++; if (ret) errs++; if (calls % 200 == 0) printf("[fn] %lu calls, %lu returned non-zero\n", calls, errs); } if (!init) { init = 1; wa = getenv("CT_FNWATCH") ? (unsigned int)strtoul(getenv("CT_FNWATCH"), 0, 16) : 0; } if (wa && addr == wa && (!getenv("CT_FNWATCH_ERR") || ret != 0) && nw2++ < 30) printf("[fn] %08X (%d, %d, %d, %d) = %d (0x%X)\n", addr, a0, a1, a2, a3, (int)ret, ret); }
    c.pr = save_pr; c.r[15] = save_r15;
    return (int)ret;
}

