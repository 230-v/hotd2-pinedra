/* kbench: the model kernel's native routines (port/runtime/pnd_kernel.c) against their translations, on recorded calls
   (the translator's sh4_record.c: the register file at a routine's entry and all of RAM), without the rest of the
   runtime. The translator tree's a9bench2 cut down to that, on this tree's split interpreter and translation
   (build/native/tr, tools/10-port/tr_take.sh) and its float build.

       kbench [-m both|tr|nat] [-r N] [-q] [-R REG=HEX ...] REC...

   For each recorded call: in a process of its own the call run N times (-r, default 200) translated, and again native
   (PND_NATIVE_KERNEL's way in: the routine's go()), each time from the recorded registers on the memory the run before
   left. Compared: the whole register file after every run, every store queue flush (its address, which words were
   stored since the last, the eight words), the instruction count, the FTRV and FIPR counts, and all of RAM at the end.
   Printed: both rates (million of the original's instructions a second of CPU time) and their ratio, and "the same" or
   what differs. -q: one line a call. The exit status is 1 when any call differs.
   PND_NATIVE_KERNEL=check in the environment: the native runs are the port's check (each call both ways inside). */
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
#include "sh4_tr.h"
#undef c

int port_sr = 0x600000F0, port_fr15;
volatile int port_host_depth;
unsigned long port_interrupts, port_frames;
const struct port_entry *port_lookup(uint32_t addr) { (void)addr; return 0; }   /* nothing has C here */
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
/* naomi_stubs.c: FTRV and FIPR in the host's single precision unless PND_FAST_MATH=0, as the port */
int pnd_fast = -1;
int pnd_fast_math(void)
{
    if (pnd_fast < 0) { const char *e = getenv("PND_FAST_MATH"); pnd_fast = !e || atoi(e) != 0; }
    return pnd_fast;
}

#define REG(a) (*(volatile uint32_t *)(uintptr_t)port_hi(a))
static int ram_fd = -1;
uint8_t port_mmio_r8(uint32_t a) { return *(volatile uint8_t *)(uintptr_t)port_hi(a); }
uint16_t port_mmio_r16(uint32_t a) { return *(volatile uint16_t *)(uintptr_t)port_hi(a); }
uint32_t port_mmio_r32(uint32_t a) { return REG(a); }
void port_mmio_w8(uint32_t a, uint8_t v) { *(volatile uint8_t *)(uintptr_t)port_hi(a) = v; }
void port_mmio_w16(uint32_t a, uint16_t v) { *(volatile uint16_t *)(uintptr_t)port_hi(a) = v; }
void port_mmio_w32(uint32_t a, uint32_t v) { REG(a) = v; }
int port_in_interrupt(void) { return 0; }
static unsigned long long fnv(unsigned long long h, const void *p, size_t n)
{
    const unsigned char *b = p;
    for (; n >= 8; n -= 8, b += 8) { unsigned long long w; memcpy(&w, b, 8); h = (h ^ w) * 0x100000001B3ull; }
    while (n--) h = (h ^ *b++) * 0x100000001B3ull;
    return h;
}

/* the store queues as hw.c keeps them (its plain way to the TA: the words kept, none fresh, the area's markers, a page
   marked whole at its first flush), the TA's stream as pvr.c and pnd_vr2.c take it (the words in order, folded into a
   digest; the core's place, an area of V_ROOM vertices (KBENCH_ROOM), dropped beyond), and the same for the native
   routines' vertices straight to the place (pnd_kernel.c "a vertex out": KBENCH_DIRECT=0 turns that way off) */
#define SQ_MARK 0x7FA5C3E1u
uint32_t hw_sq_kept[2][8], hw_sq_fresh[2];
uint8_t hw_sq_page_ready[(0x04000000u >> 12) + 1] = { [0x04000000u >> 12] = 1 };
void (*hw_sq_flush_hook)(uint32_t a);
static unsigned long long sq_sum = 0xCBF29CE484222325ull, n_sq;
static uint8_t *place;
static uint32_t place_off, place_room = 1u << 20, place_dropped, direct = 1, raw, irq, qram;
static void mark_page(uint32_t page)
{
    if (page >= (0x04000000u >> 12) || hw_sq_page_ready[page]) return;
    uint32_t *w = (uint32_t *)(uintptr_t)port_hi(0xE0000000u + (page << 12));
    for (int i = 0; i < 1024; i++) w[i] = SQ_MARK;
    hw_sq_page_ready[page] = 1;
}
void hw_sq_mark_pages(uint32_t a) { uint32_t page = ((a & ~31u) - 0xE0000000u) >> 12; mark_page(page); mark_page(page + 1); }
static void to_ta(const uint32_t *w)            /* the stream's digest (the chain's flushes, the TADUMP copy) */
{
    sq_sum = fnv(sq_sum, w, 32);
    n_sq++;
}
void hw_sq_store(uint32_t a, uint32_t v) { uint32_t k = (a >> 5) & 1, i = (a & 31) >> 2; hw_sq_kept[k][i] = v; hw_sq_fresh[k] |= 1u << i; }
void hw_sq_flush_real(uint32_t a)
{
    uint32_t k = (a >> 5) & 1, *m = (uint32_t *)(uintptr_t)port_hi(a & ~31u);
    hw_sq_mark_pages(a);
    for (int i = 0; i < 8; i++) m[i] = SQ_MARK;
    hw_sq_fresh[k] = 0;
    if (qram) { memcpy((void *)(uintptr_t)PORT_CANON(0x0C000000u | (a & 0x03FFFFE0u)), hw_sq_kept[k], 32); return; }   /* QACR: RAM */
    to_ta(hw_sq_kept[k]);
    if ((place_off >> 5) < place_room) { memcpy(place + place_off, hw_sq_kept[k], 32); place_off += 32; } else place_dropped++;
}
void hw_sq_flush_interp(uint32_t a) { if (hw_sq_flush_hook) { hw_sq_flush_hook(a); return; } hw_sq_flush_real(a); }
void port_prefetch(uint32_t p) { if (port_lo(p) >> 26 == 0xE0000000u >> 26) hw_sq_flush_real(p); }
int hw_sq_ta_direct(void) { return hw_sq_flush_hook ? 0 : qram ? 2 : 1; }
int pvr_ta_plain(void) { return direct; }
static unsigned long long plain_sent;
void pvr_ta_plain_sent(uint32_t n) { plain_sent += n; }
int pvr_ta_raw_on(void) { return raw; }            /* KBENCH_RAW=1: the copy, the stream's digest taken from it */
void pvr_ta_raw(const void *data, uint32_t bytes) { (void)bytes; to_ta(data); }
uint8_t *pnd_vr2_ta_next(uint32_t *room) { *room = place_room - (place_off >> 5); return place + place_off; }
void pnd_vr2_ta_wrote(uint32_t n, uint32_t dropped) { place_off += 32 * n; place_dropped += dropped; }
int hw_irq_ready(void) { return irq; }           /* KBENCH_IRQ=1: every safe point delivers (nothing) */
static unsigned long long kernel_limit;
void hw_deliver(void)
{
    if (interp_icount >= kernel_limit) { fprintf(stderr, "kbench: the recorded call did not return\n"); _exit(3); }
}

int pnd_kernel_go(u32 target);
int pnd_kobj_run(u32 addr);
/* the game's C the object path's host function names (pnd_kernel.c FUN_0c065b60): not reached here */
int nlMultiPushedMatrix(void) { abort(); }
int nlPopMatrix(int n) { (void)n; abort(); }
int FUN_0c071a80(int a4, int a5) { (void)a4, (void)a5; abort(); }
int FUN_0c072560(int a4, int a5) { (void)a4, (void)a5; abort(); }
extern int pnd_kernel_mode;
extern unsigned long long pnd_kernel_calls, pnd_kernel_declined, pnd_kernel_handed, pnd_kernel_vertices;

struct rec_head { char magic[8]; uint32_t entry, ram_size, regs_size, frame; };
struct result { int done; double cpu; unsigned long long n, regs, sq, ram, flushes, fpu[2], native, declined, handed, vertices, place, sqstate; struct sh4_regs last; };

static double since(const struct timespec *a)
{
    struct timespec b;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
    return (double)(b.tv_sec - a->tv_sec) + (double)(b.tv_nsec - a->tv_nsec) / 1e9;
}

static void map_at(uint32_t at, size_t size, int fd)
{
    void *p = mmap((void *)(uintptr_t)at, size, PROT_READ | PROT_WRITE,
                   MAP_FIXED | (fd < 0 ? MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE : MAP_SHARED), fd, 0);
    if (p != (void *)(uintptr_t)at) { fprintf(stderr, "kbench: mapping %08X failed\n", at); exit(2); }
}

/* one mode's runs of a recorded call, in this (forked) process */
static char *setreg[8];
static int nsetreg;
static void run(const char *path, int native, int replays, struct result *res)
{
    struct rec_head h;
    struct sh4_regs regs, *S = sh4_regs_ptr();
    FILE *f = fopen(path, "rb");
    if (!f || fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, "SH4REC1", 8) || h.regs_size != sizeof regs ||
        h.ram_size != PORT_RAM_SIZE || fread(&regs, sizeof regs, 1, f) != 1 ||
        fread((void *)(uintptr_t)0x8C000000u, 1, PORT_RAM_SIZE, f) != PORT_RAM_SIZE) {
        fprintf(stderr, "kbench: %s is not a recorded call of this machine\n", path);
        _exit(2);
    }
    fclose(f);
    for (int i = 0; i < nsetreg; i++) {             /* -R NAME=HEX: a register of the call changed (r0-r15, fr0-fr15) */
        char *e = strchr(setreg[i], '=');
        uint32_t v = e ? (uint32_t)strtoul(e + 1, 0, 16) : 0;
        if (!strncmp(setreg[i], "fr", 2)) regs.fr[atoi(setreg[i] + 2) & 15] = v;
        else if (setreg[i][0] == 'r') regs.r[atoi(setreg[i] + 1) & 15] = v;
    }
    port_fp_set(PORT_FP_GAME(port_fp_get()));       /* the game's FPSCR, as the port's game thread has it */
    sh4_tr_on = 1;
    if (!sh4_tr_verify()) { fprintf(stderr, "kbench: the code in %s is not the code that was translated\n", path); _exit(2); }
    if (!native) pnd_kernel_mode = 0;
    sh4_call_raw(SENTINEL);                         /* the translation's set-up (sh4.c sh4_tr_init) outside the time taken */
    place = mmap(0, 64u << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (getenv("KBENCH_ROOM")) place_room = (uint32_t)atoi(getenv("KBENCH_ROOM"));
    if (place_room > (64u << 20) / 32) place_room = (64u << 20) / 32;
    if (getenv("KBENCH_DIRECT")) direct = atoi(getenv("KBENCH_DIRECT")) != 0;
    if (getenv("KBENCH_RAW")) raw = atoi(getenv("KBENCH_RAW")) != 0;
    if (getenv("KBENCH_IRQ")) irq = atoi(getenv("KBENCH_IRQ")) != 0;
    if (getenv("KBENCH_QACR")) qram = !strcmp(getenv("KBENCH_QACR"), "ram");   /* the queues write into system RAM */
    unsigned long long hr = 0xCBF29CE484222325ull;
    struct timespec t0;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t0);
    for (int i = 0; i < replays; i++) {
        kernel_limit = sh4_icount_now() + 30000000ull;
        *S = regs;
        port_host_depth = 0;
        if (native) {
            /* a call's way in: the object path's as interp_call_n has it (pr the sentinel, pc the entry), else a native
               routine's as go() has it (pc and pr at the return address, here the sentinel) */
            S->pr = SENTINEL; S->pc = h.entry;
            port_host_depth = 1;
            int took = pnd_kobj_run(h.entry);
            if (!took) { S->pc = SENTINEL; took = pnd_kernel_go(h.entry); }
            port_host_depth = 0;
            if (!took) sh4_call_raw(h.entry);
            else if (S->pc != SENTINEL) sh4_call_raw(S->pc);        /* handed back on the way */
        } else
            sh4_call_raw(h.entry);
        S->pr = regs.pr;
        hr = fnv(hr, S, sizeof *S);
    }
    res->cpu = since(&t0);
    res->n = sh4_icount_now();
    res->regs = hr; res->sq = sq_sum; res->flushes = n_sq;
    if (qram) res->flushes = 0;                     /* (into RAM: compared there) */
    else if (native && direct) {                    /* the plain way's vertices: the stream is the place's (and the copy's) */
        res->flushes = n_sq - (raw ? plain_sent : 0) + plain_sent;
        if (!raw) res->sq = 0;
    } else if (!raw) res->sq = 0;
    res->ram = fnv(0xCBF29CE484222325ull, (void *)(uintptr_t)0x8C000000u, PORT_RAM_SIZE);
    res->place = fnv(fnv(0xCBF29CE484222325ull, place, place_off), &place_dropped, 4);
    {   /* the queues' words and marks, the area's marked pages */
        unsigned long long h = fnv(fnv(0xCBF29CE484222325ull, hw_sq_kept, sizeof hw_sq_kept), hw_sq_fresh, sizeof hw_sq_fresh);
        for (uint32_t p = 0; p < (0x04000000u >> 12); p++)
            if (hw_sq_page_ready[p]) h = fnv(fnv(h, &p, 4), (const void *)(uintptr_t)port_hi(0xE0000000u + (p << 12)), 4096);
        res->sqstate = h;
    }
    { extern unsigned long long interp_fpu_n[5]; res->fpu[0] = interp_fpu_n[0]; res->fpu[1] = interp_fpu_n[1]; }
    res->native = pnd_kernel_calls; res->declined = pnd_kernel_declined; res->handed = pnd_kernel_handed; res->vertices = pnd_kernel_vertices;
    res->last = *S;
    res->done = 1;
    if (native) { extern void pnd_kernel_report(void); pnd_kernel_report(); }
}

int main(int argc, char **argv)
{
    const char *m = "both";
    int replays = 2000, quiet = 0, k = 1, bad = 0;
    for (; k < argc && argv[k][0] == '-'; k++) {
        if (!strcmp(argv[k], "-m") && k + 1 < argc) m = argv[++k];
        else if (!strcmp(argv[k], "-r") && k + 1 < argc) replays = atoi(argv[++k]);
        else if (!strcmp(argv[k], "-q")) quiet = 1;
        else if (!strcmp(argv[k], "-R") && k + 1 < argc && nsetreg < 8) setreg[nsetreg++] = argv[++k];
    }
    ram_fd = (int)syscall(SYS_memfd_create, "ram", 0);
    if (ram_fd < 0 || ftruncate(ram_fd, PORT_RAM_SIZE) < 0) { perror("kbench: RAM"); return 2; }
    map_at(0x0C000000u, PORT_RAM_SIZE, ram_fd);
    map_at(0x8C000000u, PORT_RAM_SIZE, ram_fd);
    map_at(0xAC000000u, PORT_RAM_SIZE, ram_fd);
    map_at(0xA0000000u, 0x00208000u, -1);
    map_at(0xA05F0000u, 0x00010000u, -1);
    map_at(0xA0700000u, 0x00020000u, -1);
    map_at(0xA0800000u, PORT_ARAM_SIZE, -1);
    map_at(0xA4000000u, PORT_VRAM_SIZE, -1);
    map_at(0xA5000000u, PORT_VRAM_SIZE, -1);
    map_at(port_hi(0xE0000000u), 0x04000000u, -1);
    map_at(port_hi(0xFF000000u), 0x01000000u, -1);
    setvbuf(stdout, 0, _IONBF, 0);
    struct result *res = mmap(0, 2 * sizeof *res, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    for (; k < argc; k++) {
        memset(res, 0, 2 * sizeof *res);
        for (int nat = 0; nat < 2; nat++) {
            if ((nat == 0 && !strcmp(m, "nat")) || (nat == 1 && !strcmp(m, "tr"))) continue;
            pid_t pid = fork();
            if (pid == 0) { run(argv[k], nat, replays, &res[nat]); _exit(0); }
            int st;
            waitpid(pid, &st, 0);
            if (!res[nat].done) { printf("kbench: %s: the %s run did not finish (status %x)\n", argv[k], nat ? "native" : "translated", st); bad = 1; }
        }
        const char *name = strrchr(argv[k], '/') ? strrchr(argv[k], '/') + 1 : argv[k];
        double a = res[0].done ? (double)res[0].n / res[0].cpu / 1e6 : 0, b = res[1].done ? (double)res[1].n / res[1].cpu / 1e6 : 0;
        if (!(res[0].done && res[1].done)) {
            struct result *r = res[0].done ? &res[0] : &res[1];
            if (r->done) printf("%s x %d: %llu instructions, %.1f M/s %s, %.3f us a call\n", name, replays, r->n,
                                (double)r->n / r->cpu / 1e6, res[0].done ? "translated" : "native", r->cpu * 1e6 / replays);
            continue;
        }
        int same = res[0].regs == res[1].regs && res[0].sq == res[1].sq && res[0].ram == res[1].ram && res[0].n == res[1].n &&
                   res[0].flushes == res[1].flushes && res[0].fpu[0] == res[1].fpu[0] && res[0].fpu[1] == res[1].fpu[1] &&
                   res[0].place == res[1].place && res[0].sqstate == res[1].sqstate;
        if (!same) bad = 1;
        printf("%s x %d: %llu instructions, %llu flushes; translated %.1f, native %.1f M/s: %.2f times (%.2f / %.2f us a call); "
               "native %llu, declined %llu, handed back %llu; %s\n", name, replays, res[0].n, res[0].flushes, a, b, b / a,
               res[0].cpu * 1e6 / replays, res[1].cpu * 1e6 / replays, res[1].native, res[1].declined, res[1].handed,
               same ? "the same (registers, the TA's stream and place, the queues and their area, RAM, counts)" : "DIFFERENT");
        if (!same && !quiet) {
            printf("    registers %s, the TA's stream %s (%llu / %llu vertices), its place %s, the queues %s, RAM %s, instructions %llu / %llu, FTRV %llu / %llu, FIPR %llu / %llu\n",
                   res[0].regs == res[1].regs ? "same" : "differ", res[0].sq == res[1].sq ? "same" : "differ", res[0].flushes,
                   res[1].flushes, res[0].place == res[1].place ? "same" : "differ", res[0].sqstate == res[1].sqstate ? "same" : "differ",
                   res[0].ram == res[1].ram ? "same" : "differ", res[0].n, res[1].n, res[0].fpu[0], res[1].fpu[0],
                   res[0].fpu[1], res[1].fpu[1]);
            const u32 *x = (const u32 *)&res[0].last, *y = (const u32 *)&res[1].last;
            for (unsigned i = 0; i < sizeof(struct sh4_regs) / 4; i++)
                if (x[i] != y[i]) printf("    the last run's register file, word %u: %08X / %08X\n", i, x[i], y[i]);
        }
    }
    return bad;
}
