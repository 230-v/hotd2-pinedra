/* a9bench2: the arcade Crazy Taxi's code translated to C beside the port's SH-4 interpreter, without the rest of the
   runtime (naomi-port's a9bench with the translation: its devices' stand-ins are that file's).

       a9bench2 [-t both|on|off] [-s] [-c K] [-k STATE [-r N]] [-q] [INSTRUCTIONS [STATE_DIR]]

   Two workloads:
     the program from its entry state (STATE_DIR/entry_ram.bin, default the current folder), INSTRUCTIONS of it
       (default 100000000): its start code and its libraries' set-up, as a9bench;
     -k STATE: a recorded call (a file sh4_record.c wrote: the registers at a function's entry and all of RAM), run N
       times over (-r, default 200), every time from the recorded registers on the memory the run before left.
   -t: translated (on), interpreted (off), or one after the other, each in a process of its own (the default), with both
       rates and their ratio.
   -s: strict: the interpreter takes its safe points where translated code has them, so both runs are the same program
       instruction for instruction; at the end a digest of the registers and of RAM is printed, and with -t both the two
       are compared.
   -c K: (a build with the check) the first K calls of every translated function are run in the interpreter as well and
       compared: the registers and every write (rt/sh4_tr.c).
   -q: without the float instructions' own benchmark.

   The devices are a9bench's stand-ins; their time is the instruction count as of the last safe point, so that it is the
   same with translation on and off. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "interp.h"
#ifndef ORIG
#include "sh4_tr.h"
#endif

int port_sr = 0x600000F0, port_fr15;
volatile int port_host_depth;
unsigned long port_interrupts, port_frames;

const struct port_entry *port_lookup(uint32_t addr) { (void)addr; return 0; }   /* nothing has C */
/* the port's table and its checker of the C against the original (pnd_check.c), which sh4.c names: none here */
const struct port_entry port_table[1];
const unsigned port_table_size = 0;
const unsigned char port_table_kind[1], port_table_ret[1];
int pnd_check_on;
unsigned long pnd_check_touch;
int pnd_check_decide(uint32_t target, uint32_t from) { (void)target, (void)from; return 1; }
int pnd_check_fork(uint32_t target) { (void)target; return -1; }
void pnd_check_child_done(uint32_t r0, uint32_t fr0, const float *xf) { (void)r0, (void)fr0, (void)xf; _exit(0); }
void pnd_check_compare(int h, uint32_t r0, uint32_t fr0, const float *xf, uint32_t sp) { (void)h, (void)r0, (void)fr0, (void)xf, (void)sp; }
void pnd_check_abandon(int h) { (void)h; }
struct pnd_check_regs { uint32_t r[16], fr[16], xf[16], pr, fpscr, fpul, mach, macl, gbr; } pnd_check_regs;

#define REG(a) (*(volatile uint32_t *)(uintptr_t)port_hi(a))
static volatile uint32_t ist_nrm;
static int in_irq, ram_fd = -1;
static unsigned long long limit = 100000000ull, frame_next, frame_len = 3300000ull;
static struct timespec w0, c0;
static unsigned long n_maple, n_sq;
static int strict, quiet, replays = 200, check_first;
static const char *kernel_file, *cover_file;   /* -C FILE (a build with SH4_COVER): the addresses of the instructions an interpreted run ran */
static unsigned long long kernel_limit = ~0ull;
static struct result { int done; double cpu; unsigned long long n, digest_regs, digest_ram; unsigned long checked, failed, skipped, functions; unsigned long long entered; } *res;

#if defined(ORIG)
#define ICOUNT() interp_icount
#else
#define ICOUNT() sh4_icount_now()
#endif
#if defined(SH4_TR_CHECK) && defined(SH4_TR)
extern int sh4_tr_check_on, sh4_wlog_on;
extern unsigned sh4_tr_check_first;
extern unsigned long sh4_tr_checked, sh4_tr_check_failed, sh4_tr_check_skipped, sh4_tr_check_functions;
void sh4_wlog(uint32_t a, int sz, uint32_t v);
#define WLOG(a, sz, v) do { if (sh4_wlog_on) sh4_wlog(a, sz, v); } while (0)
/* the check's child: RAM as a copy of its own (the interpreter reaches RAM through the cached mirror alone, interp.h GA) */
void sh4_tr_check_child(void)
{
    if (mmap((void *)(uintptr_t)0x8C000000u, PORT_RAM_SIZE, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_PRIVATE, ram_fd, 0) == MAP_FAILED) _exit(3);
}
#else
#define WLOG(a, sz, v) ((void)0)
#endif

static void prof_report(void);

static double since(const struct timespec *a, clockid_t id)
{
    struct timespec b;
    clock_gettime(id, &b);
    return (double)(b.tv_sec - a->tv_sec) + (double)(b.tv_nsec - a->tv_nsec) / 1e9;
}

static void map_at(uint32_t at, size_t size, int fd)
{
    void *p = mmap((void *)(uintptr_t)at, size, PROT_READ | PROT_WRITE,
                   MAP_FIXED | (fd < 0 ? MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE : MAP_SHARED), fd, 0);
    if (p != (void *)(uintptr_t)at) {
        fprintf(stderr, "a9bench2: mapping %08X failed\n", at);
        exit(2);
    }
}

static uint32_t mmio_read(uint32_t a, int size)
{
    if (a >> 24 != 0xFF)
        a = 0xA0000000u | (a & 0x1FFFFFFF);
    switch (a) {
    case 0xA05F8000u: return 0x17FD11DBu;            /* the PowerVR's ID and revision */
    case 0xA05F8004u: return 0x11;
    case 0xA05F689Cu: return 0x0B;
    case 0xA05F688Cu: return 0;                      /* the G2 FIFO */
    case 0xA05F6900u: return ist_nrm;
    case 0xA05F6C18u: case 0xA05F7418u: case 0xA05F6808u: case 0xA05F7C18u: return 0;   /* DMAs: done */
    case 0xA05F7818u: case 0xA05F7838u: case 0xA05F7858u: case 0xA05F7878u: return 0;
    case 0xA05F810Cu: {                              /* SPG_STATUS: the scan line moves */
        static uint32_t line;
        line = (line + 1) % 525;
        return line | (line >= 480 ? 0x2000 : 0);
    }
    default: break;
    }
    if (a >= 0xA05F7000u && a < 0xA05F7100u)
        return 0xFFFF;                               /* the ROM board */
    if (a >> 16 == 0xFFD8 && (a == 0xFFD8000Cu || a == 0xFFD80018u || a == 0xFFD80024u))
        return REG(a) - (uint32_t)(interp_icount >> 2);   /* the timers count with the instructions (as of the last safe point) */
    return size == 1 ? *(volatile uint8_t *)(uintptr_t)port_hi(a) : size == 2 ? *(volatile uint16_t *)(uintptr_t)port_hi(a) : REG(a);
}

static void mmio_write(uint32_t a, uint32_t v, int size)
{
    if (a >> 24 != 0xFF)
        a = 0xA0000000u | (a & 0x1FFFFFFF);
    switch (a) {
    case 0xA05F6900u: ist_nrm &= ~v; return;
    case 0xA05F7418u: if (v & 1) ist_nrm |= 1u << 14; return;
    case 0xA05F6C18u: if (v & 1) { n_maple++; ist_nrm |= 1u << 12; } return;
    case 0xA05F6808u: if (v & 1) ist_nrm |= 1u << 19; return;
    case 0xA05F7C18u: if (v & 1) ist_nrm |= 1u << 11; return;
    case 0xA05F8014u: ist_nrm |= 7; break;           /* STARTRENDER: done at once */
    default: break;
    }
    if (size == 1) *(volatile uint8_t *)(uintptr_t)port_hi(a) = (uint8_t)v;
    else if (size == 2) *(volatile uint16_t *)(uintptr_t)port_hi(a) = (uint16_t)v;
    else REG(a) = v;
}

uint8_t port_mmio_r8(uint32_t a) { return (uint8_t)mmio_read(a, 1); }
uint16_t port_mmio_r16(uint32_t a) { return (uint16_t)mmio_read(a, 2); }
uint32_t port_mmio_r32(uint32_t a) { return mmio_read(a, 4); }
void port_mmio_w8(uint32_t a, uint8_t v) { mmio_write(a, v, 1); }
void port_mmio_w16(uint32_t a, uint16_t v) { mmio_write(a, v, 2); }
void port_mmio_w32(uint32_t a, uint32_t v) { mmio_write(a, v, 4); }
void port_prefetch(uint32_t p) { WLOG(p, 14, 0); }
/* the store queues: the words kept (two queues of eight), a flush counted and folded into a sum, so a run's output is
   part of what the runs are compared on */
uint32_t hw_sq_kept[2][8], hw_sq_fresh[2];       /* as hw.c keeps them: the words, and which were stored since the flush */
static unsigned long long sq_sum = 0xCBF29CE484222325ull;
static int sq_digest;                            /* -s: the flushed words are part of the digest (it costs as much as the flush's work) */
void hw_sq_store(uint32_t a, uint32_t v) { uint32_t k = (a >> 5) & 1, i = (a & 31) >> 2; hw_sq_kept[k][i] = v; hw_sq_fresh[k] |= 1u << i; }
void hw_sq_flush_interp(uint32_t a)
{
    WLOG(a, 15, 0);
    n_sq++;
    hw_sq_fresh[(a >> 5) & 1] = 0;
    if (sq_digest) {
        const uint32_t *q = hw_sq_kept[(a >> 5) & 1];
        sq_sum = (sq_sum ^ a) * 0x100000001B3ull;
        for (int i = 0; i < 8; i++) sq_sum = (sq_sum ^ q[i]) * 0x100000001B3ull;
    }
}
int port_in_interrupt(void) { return in_irq; }
unsigned int interp_get_vbr(void);
unsigned int interp_pc(void), interp_pr(void), interp_reg(int);

static unsigned long long fnv(unsigned long long h, const void *p, size_t n)
{
    const unsigned char *b = p;
    /* by words: all of RAM goes through here */
    for (; n >= 8; n -= 8, b += 8) { unsigned long long w; memcpy(&w, b, 8); h = (h ^ w) * 0x100000001B3ull; }
    while (n--) h = (h ^ *b++) * 0x100000001B3ull;
    return h;
}

static void finish(const char *why)
{
    double cpu = since(&c0, CLOCK_THREAD_CPUTIME_ID), wall = since(&w0, CLOCK_MONOTONIC);
    unsigned long long n = ICOUNT();
    printf("a9bench2: %s: %llu instructions in %.3f s of CPU time (%.3f s on the clock): %.2f million instructions a second\n",
           why, n, cpu, wall, (double)n / cpu / 1e6);
    printf("a9bench2: at %08X; %lu interrupts, %lu Maple starts, %lu store queue flushes\n", interp_pc(), port_interrupts, n_maple, n_sq);
    { extern unsigned long long interp_fpu_n[5];
      printf("a9bench2: FTRV %llu, FIPR %llu, FSCA %llu, FSRRA %llu, FMAC %llu\n", interp_fpu_n[0], interp_fpu_n[1], interp_fpu_n[2], interp_fpu_n[3], interp_fpu_n[4]); }
    prof_report();
#ifdef SH4_COVER
    if (cover_file) {                                /* the instructions the interpreter ran, added to the file's */
        FILE *f = fopen(cover_file, "a");
        if (f) { for (unsigned i = 0; i < sizeof sh4_cover; i++) if (sh4_cover[i]) fprintf(f, "%08x\n", 0x0C020000u + 2 * i); fclose(f); }
    }
#endif
    if (res) {
        unsigned long long h = 0xCBF29CE484222325ull;
        uint32_t r[18];
        for (int i = 0; i < 16; i++) r[i] = interp_reg(i);
        r[16] = interp_pc(); r[17] = interp_pr();
        h = fnv(h, r, sizeof r);
        h = fnv(h, &sq_sum, sizeof sq_sum);
        printf("a9bench2: digest of r0-r15, pc, pr and the store queues' flushes: %016llx\n", h);
#ifndef ORIG
        h = fnv(h, sh4_regs_ptr(), sizeof(struct sh4_regs));
        res->entered = sh4_tr_entered;
#ifdef SH4_TR
        if (sh4_tr_on) {
            printf("a9bench2: %llu of the instructions were interpreted (%.2f %%); translated code was entered %llu times from the loop\n",
                   sh4_tr_stepped, n ? 100.0 * (double)sh4_tr_stepped / (double)n : 0.0, sh4_tr_entered);
            sh4_tr_misses_write();
        }
#endif
#endif
        res->digest_regs = h;
        res->digest_ram = fnv(0xCBF29CE484222325ull, (void *)(uintptr_t)0x8C000000u, PORT_RAM_SIZE);
        res->cpu = cpu; res->n = n;
#if defined(SH4_TR_CHECK) && defined(SH4_TR)
        res->checked = sh4_tr_checked; res->failed = sh4_tr_check_failed; res->skipped = sh4_tr_check_skipped; res->functions = sh4_tr_check_functions;
#endif
        res->done = 1;
        printf("a9bench2: digest: the whole register file %016llx, RAM %016llx\n", res->digest_regs, res->digest_ram);
    }
    fflush(stdout);
    _exit(0);
}

/* called by the interpreter and by translated code at their safe points (and from nowhere else here) */
void hw_deliver(void)
{
    static const struct { int level, evt; uint32_t nrm; } irl[3] = { {6, 0x320, 0xA05F6930u}, {4, 0x360, 0xA05F6920u}, {2, 0x3A0, 0xA05F6910u} };
    if (kernel_file) {                               /* a recorded call: no interrupts; one that does not return ends the run */
        if (interp_icount >= kernel_limit) finish("the recorded call did not return (it waits for something that is not here)");
        return;
    }
    if (interp_icount >= limit)
        finish("done");
    if (in_irq)
        return;
    if (interp_icount >= frame_next) {
        ist_nrm |= 1u << 3 | 1u << 4 | 1u << 5;
        frame_next = interp_icount + frame_len;
    }
    if (port_sr & 0x10000000)
        return;
    for (int i = 0; i < 3; i++) {
        if (!(ist_nrm & REG(irl[i].nrm)))
            continue;
        if (irl[i].level <= ((port_sr >> 4) & 15))
            return;
        uint32_t handler = *(volatile uint32_t *)(uintptr_t)(PORT_CANON(interp_get_vbr()) + 0x1C0u + (uint32_t)irl[i].evt / 8);
        if ((handler & 0x1C000000u) != 0x0C000000u || (handler & 0x1FFFFFFFu) == 0x0C001000u) {   /* none, or the BIOS's default */
            ist_nrm &= ~REG(irl[i].nrm);
            return;
        }
        int sr = port_sr;
        in_irq = 1;
        port_sr = (sr & ~0xF0) | 0xF0;
        REG(0xFF000028u) = (uint32_t)irl[i].evt;
        *(volatile uint32_t *)(uintptr_t)0x8C000618u = (uint32_t)irl[i].evt;
        port_interrupts++;
        interp_call(handler, irl[i].evt, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        port_sr = sr;
        in_irq = 0;
        return;
    }
}

static void on_abort(int sig) { (void)sig; finish("the interpreter stopped"); }

/* A9B_PROF=1 in the environment: where the program counter is, sampled each millisecond of CPU time; the 30 places
   (16 bytes each) with the most samples are printed at the end, to be looked up in the program (nm, objdump) */
#include <sys/time.h>
#include <ucontext.h>
#define PROF_MAX 400000
static uintptr_t *prof_pc;
static unsigned prof_n;
static void on_prof(int sig, siginfo_t *si, void *ctx)
{
    ucontext_t *uc = ctx;
    (void)sig, (void)si;
#if defined(__arm__)
    if (prof_n < PROF_MAX) prof_pc[prof_n++] = (uintptr_t)uc->uc_mcontext.arm_pc;
#else
    if (prof_n < PROF_MAX) prof_pc[prof_n++] = (uintptr_t)uc->uc_mcontext.gregs[REG_RIP];
#endif
}
static void prof_start(void)
{
    struct sigaction sa;
    struct itimerval it = { {0, 1000}, {0, 1000} };
    if (!getenv("A9B_PROF")) return;
    prof_pc = malloc(PROF_MAX * sizeof *prof_pc);
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_prof; sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &sa, 0);
    setitimer(ITIMER_PROF, &it, 0);
}
static int prof_cmp(const void *a, const void *b) { uintptr_t x = *(const uintptr_t *)a, y = *(const uintptr_t *)b; return x < y ? -1 : x > y; }
static void prof_report(void)
{
    struct itimerval it = { {0, 0}, {0, 0} };
    if (!prof_pc) return;
    setitimer(ITIMER_PROF, &it, 0);
    for (unsigned i = 0; i < prof_n; i++) prof_pc[i] &= ~(uintptr_t)15;
    qsort(prof_pc, prof_n, sizeof *prof_pc, prof_cmp);
    struct { uintptr_t pc; unsigned n; } top[30] = { {0, 0} };
    for (unsigned i = 0; i < prof_n;) {
        unsigned j = i;
        while (j < prof_n && prof_pc[j] == prof_pc[i]) j++;
        unsigned n = j - i, k = 29;
        if (n > top[29].n) {
            while (k > 0 && top[k - 1].n < n) { top[k] = top[k - 1]; k--; }
            top[k].pc = prof_pc[i]; top[k].n = n;
        }
        i = j;
    }
    printf("a9bench2: %u samples; the places with the most:\n", prof_n);
    for (int k = 0; k < 30 && top[k].n; k++) printf("    %08lx %u\n", (unsigned long)top[k].pc, top[k].n);
}

#include "play_math.h"
static void float_bench(void)
{
    static float m[16], v[4], o[4], sc[2];
    struct timespec t;
    volatile float sink = 0;
    unsigned seed = 12345;
    for (int i = 0; i < 16; i++)
        m[i] = (float)(i % 5) * 0.37f + 0.11f;
    const int n = 200000;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    for (int i = 0; i < n; i++) {
        seed = seed * 1103515245u + 12345u;
        v[0] = (float)(seed >> 8) * 1e-4f, v[1] = (float)(seed >> 12) * 3e-3f, v[2] = (float)(seed >> 16) * 0.5f, v[3] = 1.0f;
        sa_ftrv(m, v, o);
        sink += o[0];
    }
    double ftrv = since(&t, CLOCK_THREAD_CPUTIME_ID) / n;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    for (int i = 0; i < n; i++) {
        seed = seed * 1103515245u + 12345u;
        v[0] = (float)(seed >> 8) * 1e-4f, v[1] = (float)(seed >> 12) * 3e-3f, v[2] = (float)(seed >> 16) * 0.5f, v[3] = 1.0f;
        sink += sa_fipr(v, m + (i & 8));
    }
    double fipr = since(&t, CLOCK_THREAD_CPUTIME_ID) / n;
    printf("a9bench2: one FTRV %.0f ns, FIPR %.0f ns (sa_numeric, %d calls each)\n", ftrv * 1e9, fipr * 1e9, n);
    (void)sc;
}

/* a recorded call (rt/sh4_record.c): "SH4REC1\0", the entry, the register file, then all of RAM */
struct rec_head { char magic[8]; uint32_t entry, ram_size, regs_size, frame; };

static void load_ram(const char *path, long skip, int need)
{
    FILE *f = fopen(path, "rb");
    if (!f || fseek(f, skip, SEEK_SET) || fread((void *)(uintptr_t)0x8C000000u, 1, PORT_RAM_SIZE, f) != PORT_RAM_SIZE) {
        fprintf(stderr, "a9bench2: %s: the %u bytes of system RAM are needed\n", path, PORT_RAM_SIZE);
        if (need) exit(2);
    }
    if (f) fclose(f);
}

static void run(int tr, const char *dir)
{
    char path[1024];
#ifndef ORIG
    sh4_tr_on = tr;
    sh4_tr_strict = strict;
#if defined(SH4_TR_CHECK) && defined(SH4_TR)
    sh4_tr_check_on = tr && check_first > 0; sh4_tr_check_first = (unsigned)check_first;
#endif
#endif
    signal(SIGABRT, on_abort);
    port_fp_set(PORT_FP_GAME(port_fp_get()));        /* the game's FPSCR, as the port's game thread has it */
    prof_start();
    if (kernel_file) {
#ifndef ORIG
        struct rec_head h;
        struct sh4_regs regs;
        FILE *f = fopen(kernel_file, "rb");
        if (!f || fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, "SH4REC1", 8) || h.regs_size != sizeof regs || h.ram_size != PORT_RAM_SIZE || fread(&regs, sizeof regs, 1, f) != 1) {
            fprintf(stderr, "a9bench2: %s is not a recorded call of this machine\n", kernel_file);
            exit(2);
        }
        fclose(f);
        load_ram(kernel_file, (long)(sizeof h + sizeof regs), 1);
#if defined(SH4_TR)
        if (tr && !sh4_tr_verify()) { printf("a9bench2: the code in the recorded RAM is not the code that was translated: everything interpreted\n"); sh4_tr_on = 0; }
#endif
        printf("a9bench2: the call of %08X recorded in %s (frame %u), %d times, %s\n", h.entry, kernel_file, h.frame, replays, sh4_tr_on ? "translated" : "interpreted");
        clock_gettime(CLOCK_MONOTONIC, &w0);
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c0);
        for (int i = 0; i < replays; i++) {
            struct sh4_regs *c_ = sh4_regs_ptr();
            kernel_limit = sh4_icount_now() + 30000000ull;      /* a call's own limit */
            *c_ = regs;
            port_host_depth = 0;
            sh4_call_raw(h.entry);                   /* the registers as recorded, the return address the sentinel */
        }
        finish("done");
#endif
    }
    snprintf(path, sizeof path, "%s/entry_ram.bin", dir);
    load_ram(path, 0, 1);
#if defined(SH4_TR) && !defined(ORIG)
    if (tr && !sh4_tr_verify()) { printf("a9bench2: the code in RAM is not the code that was translated: everything interpreted\n"); sh4_tr_on = 0; }
#endif
    interp_set_start(PORT_VBR, 0x60000001u, 0, 0x00040001u, PORT_INTERP_STACK);
    printf("a9bench2: %llu instructions of the program at %08X, from %s, %s%s\n", limit, PORT_ENTRY, path,
#ifdef ORIG
           "the interpreter as it came", "");
#else
           sh4_tr_on ? "translated" : "interpreted", strict ? " (strict)" : "");
#endif
    clock_gettime(CLOCK_MONOTONIC, &w0);
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c0);
    interp_call(PORT_ENTRY, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    finish("the entry returned");
}

int main(int argc, char **argv)
{
    const char *dir = ".", *t = "both";
    int k = 1, pos = 0;
    for (; k < argc; k++) {
        if (!strcmp(argv[k], "-t") && k + 1 < argc) t = argv[++k];
        else if (!strcmp(argv[k], "-s")) strict = sq_digest = 1;
        else if (!strcmp(argv[k], "-q")) quiet = 1;
        else if (!strcmp(argv[k], "-c") && k + 1 < argc) check_first = atoi(argv[++k]);
        else if (!strcmp(argv[k], "-k") && k + 1 < argc) kernel_file = argv[++k];
        else if (!strcmp(argv[k], "-r") && k + 1 < argc) replays = atoi(argv[++k]);
        else if (!strcmp(argv[k], "-C") && k + 1 < argc) cover_file = argv[++k];
        else if (pos == 0) { limit = strtoull(argv[k], 0, 10); pos++; }
        else if (pos == 1) { dir = argv[k]; pos++; }
    }
    ram_fd = (int)syscall(SYS_memfd_create, "ram", 0);
    if (ram_fd < 0 || ftruncate(ram_fd, PORT_RAM_SIZE) < 0) {
        perror("a9bench2: RAM");
        return 2;
    }
    map_at(0x0C000000u, PORT_RAM_SIZE, ram_fd);
    map_at(0x8C000000u, PORT_RAM_SIZE, ram_fd);
    map_at(0xAC000000u, PORT_RAM_SIZE, ram_fd);
    map_at(0xA0000000u, 0x00208000u, -1);            /* the BIOS ROM (zeros here: the game then uses the state's copy) */
    map_at(0xA05F0000u, 0x00010000u, -1);
    map_at(0xA0700000u, 0x00020000u, -1);
    map_at(0xA0800000u, PORT_ARAM_SIZE, -1);
    map_at(0xA4000000u, PORT_VRAM_SIZE, -1);
    map_at(0xA5000000u, PORT_VRAM_SIZE, -1);
    map_at(port_hi(0xE0000000u), 0x04000000u, -1);
    map_at(port_hi(0xFF000000u), 0x01000000u, -1);
    setvbuf(stdout, 0, _IONBF, 0);
    if (!quiet) {
        port_fp_set(PORT_FP_GAME(port_fp_get()));
        float_bench();
    }
    res = mmap(0, 2 * sizeof *res, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    struct result *both = res;
    int ran[2] = { 0, 0 };
    for (int tr = 0; tr < 2; tr++) {
        if ((tr == 0 && !strcmp(t, "on")) || (tr == 1 && !strcmp(t, "off")))
            continue;
#if defined(ORIG) || !defined(SH4_TR)
        if (tr == 1) continue;
#endif
        pid_t pid = fork();
        if (pid == 0) {
            res = &both[tr];
            run(tr, dir);
            _exit(0);
        }
        int st;
        waitpid(pid, &st, 0);
        ran[tr] = both[tr].done;
        if (!both[tr].done) printf("a9bench2: the %s run did not finish (status %x)\n", tr ? "translated" : "interpreted", st);
    }
    if (ran[1] && both[1].functions)
        printf("a9bench2: check: %lu calls of %lu functions compared with the interpreter, %lu differ; %lu not compared (no return in the interpreter)\n",
               both[1].checked, both[1].functions, both[1].failed, both[1].skipped);
    if (ran[0] && ran[1]) {
        double a = (double)both[0].n / both[0].cpu / 1e6, b = (double)both[1].n / both[1].cpu / 1e6;
        printf("a9bench2: interpreted %.2f, translated %.2f million instructions a second: %.2f times; %.2f and %.2f ns an instruction\n",
               a, b, b / a, 1e3 / a, 1e3 / b);
        if (strict)
            printf("a9bench2: strict: %llu and %llu instructions; registers %s, RAM %s\n", both[0].n, both[1].n,
                   both[0].digest_regs == both[1].digest_regs ? "the same" : "DIFFERENT", both[0].digest_ram == both[1].digest_ram ? "the same" : "DIFFERENT");
    }
    return (ran[1] && both[1].failed) ? 1 : 0;
}
