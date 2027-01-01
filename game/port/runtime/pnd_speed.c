/* pnd_speed.c - Pinedra (local, never upstream): the port's runtime made faster on the MiSTer's ARM without changing what
   the game computes.

   port_icall: a call through a pointer in the game's C (an event's function, a callback, a table's entry) whose value is
   a console address went to that address, which nothing maps, and the fault handler (runner.c on_fault) sent it to the
   function's C: about 900 a frame in Crazy Taxi's drive, 4 us each. The port's build (native_build.py, icall_resolve)
   now asks here first: the same table, the same function, no signal. An address without a listed function is given
   back as it is, and that call still faults into the interpreter as before, but for the entries below.

   nlRotateAxeSC: 0x0C0784A0, 0x20 into what functions.txt lists as nlRotateAxe, is a function of its own (the original's
   code: nlRotateAxe takes the angle's cosine and sine, puts the axis in r4, the sine in fr4, the cosine in fr5, and runs
   into it; it starts there with its own pushes of fr15 and fr13 and pr). nlRotateV calls it with an axis and the sine and
   cosine it has. With no C of its own it ran in the interpreter, through a fault, about 3 % of the drive's game thread.
   Its C here is the decomp's own for nlRotateAxe's body after the cosine and the sine (src: sdk/naomi/gen_cj_naomi.c),
   which the decomp's equivalence tests checked as part of nlRotateAxe.

   pnd_place: the calling thread on a core of the MiSTer's two, at a real-time priority if asked (ct_speed4.py's
   threads: the game thread alone on core 0, the others on core 1, where MiSTer's main program runs); PND_PIN=0 leaves
   the threads to the kernel.

   PND_WORK=FILE (a measurement, ct_work.py's hooks): each frame's work on the game thread and the wait after it, in
   microseconds, with the frame's number, as text at the run's end. The game waits for the flip in kmFlipFrameBuffer,
   calling Kamui's wait callback (0x0C158E90) through a pointer about 34,000 times a frame: a frame's work ends at the
   first of those calls, and the wait ends at the last interrupt handled in it (the V-blank's), known as such when the
   next call through a pointer outside a handler is not the callback.

   PND_STATS's account of the V-blanks lost (pnd_lost_stats, called by pnd_vr2_stats; the same hooks as PND_WORK, on
   with either): a frame is from one begin of the work to the next; one that takes two V-blanks or more has lost the
   others, to the game thread when its work was over 15.5 ms, to the core when at the first V-blank after the work's
   end the core was still drawing the frame before (pnd_vr2_busy: no STARTRENDER then), else to something else. With
   them the window's longest work and its frames over 12 ms.

   PND_MLOCK=0: the program not held in memory (pnd_place's comment).

   PND_WAIT_NAP=US: that wait asleep. The callback is Kamui's empty one (kmiNullCallback7), called in a loop until the
   V-blank's handler has run; given a function that sleeps US microseconds in its place, the game thread stops
   spinning through the wait (the V-blank's signal ends the sleep), and core 0 is free for MiSTer's main program
   then. PND_GAME_RT=PRIORITY: the game thread at that real-time priority (pnd_place for core 0), so that nothing else
   takes core 0 from it while it works; only with PND_WAIT_NAP, a real-time thread that never sleeps is throttled. */
#define _GNU_SOURCE
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "port.h"
#include "game.h"

/* the flip wait's empty callback, and whether an address is RAM's (any mirror): the Dreamcast Crazy Taxi's, or the
   game's own from game.h (GAME_WAIT_CALLBACK) */
#ifdef GAME_WAIT_CALLBACK
#define WAIT_CALLBACK(a) (PORT_CANON(a) == PORT_CANON(GAME_WAIT_CALLBACK))
#else
#define WAIT_CALLBACK(a) (((a) & 0x00FFFFFFu) == 0x158E90u)
#endif
#define IN_RAM(a) (((a) & 0x1C000000u) == 0x0C000000u && ((a) >> 28 == 0x0 || (a) >> 28 == 0x8 || (a) >> 28 == 0xA))

#ifndef PORT_NAOMI                      /* the Dreamcast game's own function */
int nlMultiMatrix(int m);

static int nlRotateAxeSC(int a4, float t2, float t0)   /* axis, sine, cosine */
{
    float m[16];
    float u4 = *(volatile float *)(uintptr_t)(a4 + 0x0);
    float u5 = *(volatile float *)(uintptr_t)(a4 + 0x4);
    float u6 = *(volatile float *)(uintptr_t)(a4 + 0x8);
    m[0] = ((u4 * u4) + t0 * (1.0f - (u4 * u4)));
    m[1] = ((t2 * u6) + (((1.0f - t0) * u4) * u5));
    m[2] = ((((1.0f - t0) * u4) * u6) - (t2 * u5));
    m[4] = ((((1.0f - t0) * u4) * u5) - (t2 * u6));
    m[5] = ((u5 * u5) + t0 * (1.0f - (u5 * u5)));
    m[6] = ((t2 * u4) + (((1.0f - t0) * u5) * u6));
    m[8] = ((t2 * u5) + (((1.0f - t0) * u4) * u6));
    m[9] = ((((1.0f - t0) * u5) * u6) - (t2 * u4));
    m[10] = ((u6 * u6) + t0 * (1.0f - (u6 * u6)));
    m[14] = 0.0f;
    m[13] = 0.0f;
    m[12] = 0.0f;
    m[11] = 0.0f;
    m[7] = 0.0f;
    m[3] = 0.0f;
    m[15] = 1.0f;
    return nlMultiMatrix((int)(uintptr_t)m);
}
#endif

#include <stdio.h>
#include <time.h>

extern unsigned long port_frames;
int port_in_interrupt(void);
void pnd_ev(int what, int arg);
static int work_on = -1;
static struct { uint32_t frame, work, wait; } work_rec[32768];
static unsigned work_n, work_calls;
static uint64_t work_start, wait_start, wait_cand;
static int work_waiting, work_cand;

/* PND_STATS: the V-blanks lost, by what was late (the comment at the top) */
#define VB_US 16683u
int pnd_vr2_busy(void);
static unsigned acct_n, acct_game, acct_core, acct_other, acct_over;
static uint32_t acct_max;
static volatile int acct_vb_seen, acct_vb_busy;

static void acct_vblank(void)               /* a V-blank raised (hw.c, through pnd_ev) */
{
    if (work_on > 0 && work_waiting && !acct_vb_seen) {
        acct_vb_busy = pnd_vr2_busy();
        acct_vb_seen = 1;
    }
}

extern volatile unsigned von_late_game, von_late_core, von_late_other, von_late_worst;     /* von_stutter.c */
static void acct_frame(uint64_t next)       /* the frame from work_start (its work to wait_start) ends at next */
{
    if (work_start) {
        uint32_t work = (uint32_t)(wait_start - work_start), len = (uint32_t)(next - work_start);
        unsigned vb = (len + VB_US / 2) / VB_US;
        acct_n++;
        if (work > acct_max)
            acct_max = work;
        if (work > 12000)
            acct_over++;
        if (vb >= 2) {
            if (len > von_late_worst)
                von_late_worst = len;
            if (work > 15500)
                acct_game += vb - 1, von_late_game++;
            else if (acct_vb_seen && acct_vb_busy)
                acct_core += vb - 1, von_late_core++;
            else
                acct_other += vb - 1, von_late_other++;
        }
    }
    acct_vb_seen = 0;
}

extern unsigned long pnd_rests;
void pnd_lost_stats(void)
{
    if (work_on <= 0)
        return;
    fprintf(stderr, "pnd_rest: %lu short sleeps so far, for Linux's limit\n", pnd_rests);
    fprintf(stderr, "pnd_lost: %u frames, V-blanks lost %u: the core still drawing %u, the game thread's work over 15.5 ms "
            "%u, other %u; the work at most %.2f ms, %u frames over 12 ms\n", acct_n, acct_game + acct_core + acct_other,
            acct_core, acct_game, acct_other, acct_max / 1000.0, acct_over);
    acct_n = acct_game = acct_core = acct_other = acct_over = 0, acct_max = 0;
}

static uint64_t work_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

/* after an interrupt's handler on the game thread (hw.c hw_deliver) */
void pnd_work_irq(void)
{
    if (work_on > 0 && work_waiting) {
        wait_cand = work_us();
        work_cand = 1;
        work_calls = 0;
    }
}

/* (2026-12-27) every frame whose work took over 50 ms, with what went on in it (on with PND_STATS or PND_SLOW=1):
   the code block in place, whether one was being loaded, and what the frame did more of than others. What each function took:
   PND_PROF with PND_PROF_GAME=1, and tools/slow.py */
unsigned long long von_n_unpacked, von_n_deciphered, von_n_ffst;       /* bytes out of zlib; words out of the ROM board's cipher; the sound bus's polls */
unsigned long von_n_blocks;
static struct { uint32_t at, end, dma, head[3]; } reads[64];                    /* what the frame read: packed data in RAM, or the board's DMA (its ROM offset) */
static unsigned n_reads;
int pnd_slow_shot;                                                    /* PND_SLOW_SHOT=1: the frame after a slow one saved (pnd_vr2.c) */
void von_read(uint32_t at, uint32_t bytes, int dma)
{
    unsigned n = n_reads;
    if (n && n <= 64 && reads[n - 1].dma == (uint32_t)dma && at - reads[n - 1].end < 65536u) { reads[n - 1].end = at + bytes; return; }
    if (n < 64) {
        reads[n].at = at, reads[n].end = at + bytes, reads[n].dma = (uint32_t)dma;
        if (!dma) memcpy(reads[n].head, (const void *)(uintptr_t)at, 12);        /* (enough to find it in the ROM: tools/slow.py) */
    }
    n_reads++;
}
static struct { unsigned long long a, b, c; unsigned long d; } slow_was;
/* tests (2026-12-28): VON_READS=1: what every frame read, not the slow ones' only. VON_DUMP=N,M: the RAM whole at those frames'
   ends, von_ram_N.bin. VON_POKE=FROM:TO:ADDR:SIZE:VALUE,... (hexadecimal but the frames): written at the end of each frame
   from FROM to TO (tools/cover.sh: a stage of one's own choice) */
void von_test_hooks(void)                        /* (the Dreamcast version: at every render's start, pvr.c; its waits are not all seen here) */
{
#ifdef PORT_DC
    /* VON_WIN=1 (a test: the whole game with the random player, to see its end): player 1's armour kept full, the opponent's at 1 while he
       stands. Two records 117Ch apart, two halfwords each: the armour, the bar's (found by VON_DUMP, hotd/find.py) */
    static int win = -1; extern int von_block_is_game(void);
    if (win < 0) win = getenv("VON_WIN") && atoi(getenv("VON_WIN"));
    if (win && von_block_is_game()) {
        uint16_t *me = (uint16_t *)(uintptr_t)PORT_CANON(0x8CCF6284u), *he = (uint16_t *)(uintptr_t)PORT_CANON(0x8CCF7400u);
        if (me[0] > 0 && me[0] < 1000) me[0] = me[1] = 1000;
        if (he[0] > 1 && he[0] <= 3000) he[0] = he[1] = 1;
    }
#endif
    static int on = -1; static const char *reads_e, *dump, *poke;
    if (on < 0) reads_e = getenv("VON_READS"), dump = getenv("VON_DUMP"), poke = getenv("VON_POKE"), on = reads_e || dump || poke;
    if (!on) return;
    if (reads_e) for (unsigned i = 0; i < n_reads && i < 64; i++)
        fprintf(stderr, "slow read %lu: %s %08X %u %08X %08X %08X\n", port_frames, reads[i].dma ? "rom" : "ram", reads[i].at, reads[i].end - reads[i].at, reads[i].head[0], reads[i].head[1], reads[i].head[2]);
    for (const char *s = dump; s && *s; s = strchr(s, ',') ? strchr(s, ',') + 1 : "") if (strtoul(s, 0, 10) == port_frames) {
        char name[64]; snprintf(name, sizeof name, "out/von_ram_%lu.bin", port_frames);
        FILE *f = fopen(name, "wb"); if (f) fwrite((const void *)(uintptr_t)PORT_CANON(0x0C000000u), 1, PORT_RAM_SIZE, f), fclose(f);
    }
    for (const char *s = poke; s && *s; s = strchr(s, ',') ? strchr(s, ',') + 1 : "") {
        unsigned long a, b; unsigned at, n, v;
        if (sscanf(s, "%lu:%lu:%x:%u:%x", &a, &b, &at, &n, &v) == 5 && port_frames >= a && port_frames <= b && (at & 0x1C000000u) == 0x0C000000u)
            memcpy((void *)(uintptr_t)PORT_CANON(at), &v, n > 4 ? 4 : n);
    }
}
static void slow_mark(uint64_t t)
{
#if !defined(PORT_DC) || defined(PORT_HOTD2)       /* (hotd/: VON_POKE, for its later stages) */
    von_test_hooks();
#endif
    (void)t; slow_was.a = von_n_unpacked, slow_was.b = von_n_deciphered, slow_was.c = von_n_ffst, slow_was.d = von_n_blocks; n_reads = 0; }
static void slow_frame(uint32_t us)
{
    const unsigned long long u = von_n_unpacked - slow_was.a, d = von_n_deciphered - slow_was.b, s = von_n_ffst - slow_was.c;
    const unsigned long k = von_n_blocks - slow_was.d;
    fprintf(stderr, "slow frame %lu: %u ms;%s %llu KB unpacked, %llu KB deciphered, %llu polls of the sound bus\n", port_frames, us / 1000,
            k ? " a code block loaded;" : "", u >> 10, d >> 9, s);
    for (unsigned i = 0; i < n_reads && i < 64; i++)
        fprintf(stderr, "slow read %lu: %s %08X %u %08X %08X %08X\n", port_frames, reads[i].dma ? "rom" : "ram", reads[i].at, reads[i].end - reads[i].at, reads[i].head[0], reads[i].head[1], reads[i].head[2]);
    if (getenv("PND_SLOW_SHOT")) pnd_slow_shot = 1;
}
static void work_icall(int callback)
{
    if (port_in_interrupt())
        return;
    if (callback) {
        if (!work_waiting) {
            uint64_t t = work_us();
            if (work_start && t - work_start > 50000) slow_frame((uint32_t)(t - work_start));
            slow_mark(t);
            if (work_start && work_n < 32768) {
                work_rec[work_n].frame = (uint32_t)port_frames;
                work_rec[work_n].work = (uint32_t)(t - work_start);
                work_rec[work_n].wait = 0;
                work_n++;
            }
            work_waiting = 1;
            work_cand = 0;
            wait_start = t;
            pnd_ev(12, 0);
        } else if (work_cand)
            work_calls++;
    } else if (work_waiting && work_cand && work_calls <= 4) {
        work_waiting = 0;
        acct_frame(wait_cand);
        work_start = wait_cand;
        pnd_ev(17, (int)(work_us() - wait_cand));
        if (work_n)
            work_rec[work_n - 1].wait = (uint32_t)(wait_cand - wait_start);
    }
}

/* PND_EVLOG=FILE (a measurement): what happens when around a frame's end, for the frames whose work comes near the
   V-blank: records of 12 bytes (the frame, the time in us, what, an argument), written at the run's end. What:
   1 STARTRENDER, 2 a list init, 3 an end of list (the list), 4 and 5 a channel 2 DMA's start (KB) and end, 6 and 7 a
   PVR DMA's, 8 and 9 an interrupt's handler begins and ends (the event), 10 and 11 SB_ISTNRM's halves at its begin,
   12 the flip wait's first callback (the work's end), 13 an event raised for later (its bit), 14 the V-blank raised,
   15 the render's end raised, 16 a wait for the worker (us), 17 the work's begin taken (us ago),
   18 and 19 a texture's copy begins (KB) and ends (its state) (von_mips.c), 20 and 21 the sound thread wakes and
   sleeps (platform.c), 24 the game thread's own time (10 us), 25 and 26 a forced rest begins and ends,
   27 and 28 how often that thread was stopped, by others and by itself */
static struct ev { uint32_t frame, us; uint16_t what, arg; } *evs;
static unsigned ev_n;
static int ev_on = -1;
volatile int pnd_ev_last;
#define EV_MAX (1u << 21)
/* PND_EVLOG=a pipe (mister.sh EV=1: its other end is on the PC): sent while the game runs, however long that is, out of a ring of 768 KB; the game never waits for it: what the pipe
   is too slow for is left out and counted */
#define EV_RING (1u << 16)
static int ev_pipe, ev_stop; static unsigned ev_lost, ev_size = EV_MAX; static pthread_t ev_thread;
static void *ev_send(void *arg)
{
    sigset_t all; sigfillset(&all); pthread_sigmask(SIG_BLOCK, &all, 0); (void)arg;
    { struct sched_param q = { 0 }; cpu_set_t c; CPU_ZERO(&c); CPU_SET(0, &c); CPU_SET(1, &c); pthread_setschedparam(pthread_self(), SCHED_OTHER, &q); pthread_setaffinity_np(pthread_self(), sizeof c, &c); }
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 15);
    const int fd = open(getenv("PND_EVLOG"), O_WRONLY); unsigned at = 0;
    for (int last = 0; fd >= 0 && !last;) {
        usleep(100000); last = __atomic_load_n(&ev_stop, __ATOMIC_ACQUIRE);
        const unsigned end = __atomic_load_n(&ev_n, __ATOMIC_ACQUIRE); unsigned to = last ? end : end > 256 ? end - 256 : 0;      /* (the newest may be half written) */
        if ((int)(to - at) <= 0) continue;
        if (end - at > EV_RING - 8192) { ev_lost += end - 8192 - at; at = end - 8192; }
        while (at != to) {
            unsigned i = at & (EV_RING - 1), k = to - at; if (k > EV_RING - i) k = EV_RING - i; if (k > 2048) k = 2048;
            const char *b = (const char *)(evs + i); size_t left = k * sizeof *evs;
            while (left) { const ssize_t w = write(fd, b, left); if (w <= 0) { if (w < 0 && errno == EINTR) continue; close(fd); return 0; } b += w, left -= (size_t)w; }
            at += k;
            if (!last && __atomic_load_n(&ev_n, __ATOMIC_ACQUIRE) - at > EV_RING - 8192) break;
        }
    }
    if (fd >= 0) close(fd);
    return 0;
}
void pnd_ev(int what, int arg)
{
    if (what == 14)
        acct_vblank();
    if (ev_on <= 0) {
        if (ev_on == 0)
            return;
        ev_on = getenv("PND_EVLOG") != 0;
        if (ev_on)
        {
            struct stat st; ev_pipe = !stat(getenv("PND_EVLOG"), &st) && S_ISFIFO(st.st_mode);
            if (ev_pipe) ev_size = EV_RING;
            evs = malloc(ev_size * sizeof *evs);
            if (evs && ev_pipe && pthread_create(&ev_thread, 0, ev_send, 0)) ev_pipe = 0, ev_size = EV_RING;
        }
        if (!evs) {
            ev_on = 0;
            return;
        }
    }
    if (what < 10 || what == 14) pnd_ev_last = what | (what == 5 ? 256 : what == 1 ? 0 : pnd_ev_last & 256);        /* where in the picture PND_PROF's sample falls */
    unsigned n = __atomic_fetch_add(&ev_n, 1, __ATOMIC_RELAXED);
    if (ev_pipe) n &= EV_RING - 1;
    if (n < ev_size) {
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        evs[n].frame = (uint32_t)port_frames;
        evs[n].us = (uint32_t)((uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u);
        evs[n].what = (uint16_t)what, evs[n].arg = (uint16_t)arg;
    }
    if (what == 2 || (what == 3 && !arg)) {          /* the game thread's own time so far (10 us), and how often it was stopped: by others, by itself */
        struct timespec c;
        struct rusage u;
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c), getrusage(RUSAGE_THREAD, &u);
        pnd_ev(24, (int)(((uint64_t)c.tv_sec * 100000u + (uint64_t)c.tv_nsec / 10000u) & 0xFFFF));
        pnd_ev(27, (int)(u.ru_nivcsw & 0xFFFF)), pnd_ev(28, (int)(u.ru_nvcsw & 0xFFFF));
    }
}
static void ev_write(void)
{
    if (ev_on <= 0)
        return;
    if (ev_pipe) {
        __atomic_store_n(&ev_stop, 1, __ATOMIC_RELEASE);
        for (int i = 0; i < 30 && pthread_tryjoin_np(ev_thread, 0); i++) usleep(100000);       /* (three seconds at most) */
        fprintf(stderr, "events: %u sent to the pipe, %u left out\n", ev_n - ev_lost, ev_lost);
        return;
    }
    FILE *f = fopen(getenv("PND_EVLOG"), "wb");
    if (f) {
        fwrite(evs, sizeof *evs, ev_n < ev_size ? ev_n : ev_size, f);
        fclose(f);
    }
}

/* for PND_PROF's samples (platform.c): 1 in the wait for the flip, 0 at work (with PND_WORK) */
int pnd_work_waiting(void) { return work_on > 0 && work_waiting; }

void pnd_work_write(void)
{
    ev_write();
    if (work_on <= 0 || !getenv("PND_WORK"))
        return;
    FILE *f = fopen(getenv("PND_WORK"), "w");
    if (!f)
        return;
    for (unsigned i = 0; i < work_n; i++)
        fprintf(f, "%u %u %u\n", work_rec[i].frame, work_rec[i].work, work_rec[i].wait);
    fclose(f);
}

static int wait_nap = -1;
static uint32_t rested;                          /* us asleep since rest_due last looked */
static int pnd_wait_nap(void)
{
    struct timespec t = { 0, (long)wait_nap * 1000 };
    nanosleep(&t, 0);
    rested += (uint32_t)wait_nap;
    return 0;
}

/* (2026-12-28) Linux stops a real-time thread for 50 ms of a second in which it has not slept that long (sched_rt_runtime_us). The Dreamcast
   version's opening movie polls its player through dozens of routines without ever coming to the frame's wait: 60 ms with no picture once a second.
   So the game thread keeps its own account: 7 % of the time is owed as sleep, and once it owes 10 ms it sleeps 1.1 ms at a time. A fight's
   waits pay it by themselves. PND_REST=0: off */
unsigned long pnd_rests;
static void rest_due(void)
{
    static int on = -1;
    static unsigned n;
    static uint64_t last;
    static int32_t owed;                         /* us */
    if (++n & 511)                               /* (the clock is a system call here: once in 131,000 instructions) */
        return;
    if (on < 0) {
        const char *e = getenv("PND_REST");
#ifdef __arm__
        on = !(e && atoi(e) == 0);
#else
        on = e && atoi(e) > 0;
#endif
    }
    if (!on)
        return;
    const uint64_t t = work_us();
    if (last && t - last < 1000000) {
        owed += (int32_t)((t - last) * 7 / 100) - (int32_t)rested;
        if (owed < 0)
            owed = 0;
        if (owed > 10000) {
            const struct timespec z = { 0, 1100000 };
            pnd_ev(25, (int)(owed / 10));
            nanosleep(&z, 0);
            owed -= 1100, pnd_rests++;
            pnd_ev(26, 0);
        }
    } else
        owed = 0;
    rested = 0;
    last = t;
}

/* another game (the game's own code translated, no C to call the wait's callback through port_icall): the same at a safe
   point, each 256 instructions, which sh4.c says lies in the wait's loop or not: the accounting, a poll of what is due,
   and the nap */
void pnd_guest_wait(int waiting)
{
    extern void pnd_hw_poll(void);
    extern int hw_irq_ready(void), port_host_depth;
    extern void interp_save(void), interp_restore(void);
    if (port_in_interrupt())
        return;
#ifdef PORT_HOTD2
    { extern void port_idle_pad(void); port_idle_pad(); }     /* (paused: no pictures, but the pad is read) */
#endif
    { extern volatile int von_idle; if (von_idle != waiting) von_idle = waiting; }   /* (von_worker.c) */
    if (work_on) {
        if (work_on < 0)
            work_on = getenv("PND_WORK") != 0 || getenv("PND_STATS") != 0 || getenv("PND_SLOW") != 0;
        if (work_on)
            work_icall(waiting);
    }
    if (!waiting) {
        rest_due();
        return;
    }
    if (wait_nap < 0)
        wait_nap = getenv("PND_WAIT_NAP") ? atoi(getenv("PND_WAIT_NAP")) : 0;
    if (wait_nap <= 0)
        return;
    /* (pnd_hw_poll does nothing under host code, and may run a handler: as interp_safe_point_deliver has it) */
    interp_save(), port_host_depth--;
    pnd_hw_poll();
    port_host_depth++, interp_restore();
    if (!hw_irq_ready())
        pnd_wait_nap();
}

void *port_icall(void *p)
{
    uint32_t a = (uint32_t)(uintptr_t)p;
    if (work_on) {
        if (work_on < 0)
            work_on = getenv("PND_WORK") != 0 || getenv("PND_STATS") != 0 || getenv("PND_SLOW") != 0;
        if (work_on)
            work_icall(IN_RAM(a) && WAIT_CALLBACK(a));
    }
    if (IN_RAM(a)) {
        if (WAIT_CALLBACK(a)) {  /* the flip wait's empty callback */
            /* every so many calls a tick of the game thread's own (hw.c pnd_hw_poll, ct_speed12.py): what is due
               reaches the game now, not at the next 4 kHz tick. PND_WAIT_POLL=N: every Nth call (0: none). Pinedra
               (local, 2026-12-12): every call by default (it was every 32nd: with PND_WAIT_NAP=100 a poll every 3.2 ms,
               so the render's end reached the flip only by the ticker's poll; at 1 ms 700 of 840 V-blanks lost in a
               busy scene came from that, none once the wait polls itself) */
            static int poll = -1;
            static unsigned polled;
            extern void pnd_hw_poll(void);
            if (poll < 0)
                poll = getenv("PND_WAIT_POLL") ? atoi(getenv("PND_WAIT_POLL")) : 1;
            if (poll > 0 && ++polled >= (unsigned)poll) {
                polled = 0;
                pnd_hw_poll();
            }
            if (wait_nap < 0)
                wait_nap = getenv("PND_WAIT_NAP") ? atoi(getenv("PND_WAIT_NAP")) : 0;
            if (wait_nap > 0)
                return (void *)pnd_wait_nap;
        }
        const struct port_entry *e = port_lookup(PORT_CANON(a));
        if (e)
            return e->fn;
#ifdef PORT_NAOMI
        {   /* Pinedra (local, 2026-12-12): code no function owns, run from the original as on_fault would send it there, but
               without the fault (5 to 9 a frame in the arcade game's city, at 0x0C026198; a fault's cost was 3 % of the game
               thread's time on the MiSTer) */
            extern void *port_raw_call_for(uint32_t a);
            return port_raw_call_for(a);
        }
#endif
#ifndef PORT_NAOMI
        if ((a & 0x00FFFFFFu) == 0x0784A0u)
            return (void *)nlRotateAxeSC;
#endif
    }
    return p;
}

/* (2026-12-28) PND_SWAP_CORES=1: the game thread on core 1, all that was there on core 0. The USB interrupts (a
   DualSense: 20,000 a second) are all core 0's, and were about 1.5 ms of the game thread's every frame */
int pnd_core(int role)
{
    static int swap = -1;
    if (swap < 0) { const char *e = getenv("PND_SWAP_CORES"); swap = e && atoi(e) > 0; }
    return swap ? 1 - role : role;
}
static void *hold_files(void *large)                 /* 0: the program and its libraries; 1: large files of data */
{
    FILE *f = fopen("/proc/self/maps", "r");
    char line[512];
    static struct { unsigned long a, n; } big[16]; int nbig = 0;
    const int which = large != 0;
    struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
    if (which) { cpu_set_t set; CPU_ZERO(&set); CPU_SET(pnd_core(1), &set); pthread_setaffinity_np(pthread_self(), sizeof set, &set); }
    while (f && fgets(line, sizeof line, f)) {
        unsigned long a, b;
        char perms[8], path[384];
        path[0] = 0;
        if (sscanf(line, "%lx-%lx %7s %*s %*s %*s %383s", &a, &b, perms, path) == 4 && path[0] == '/' &&
            strncmp(path, "/dev/", 5) != 0 && strncmp(path, "/memfd", 6) != 0 && !strstr(line, "(deleted)") &&
            perms[0] == 'r' && perms[3] != 's') {
            const int data = perms[2] != 'x' && b - a > (32u << 20) && strstr(path, ".bin");
            if (data != which) continue;
            if (!data) mlock((void *)a, b - a);
            else if (nbig < 16) big[nbig].a = a, big[nbig++].n = b - a;
        }
    }
    if (f)
        fclose(f);
    for (int i = 0; i < nbig; i++) mlock((void *)big[i].a, big[i].n);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    fprintf(stderr, "pnd_place: %s held in memory after %.1f s\n", which ? "the large files" : "the program", (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9);
    return 0;
}
void pnd_place(int core, int realtime)
{
    /* The program's code held in memory (the game thread's call, once; PND_MLOCK=0: not). The program's and its
       libraries' pages come from the card when they are first used: a scene's first frame, whose code had not run
       yet, was 150 ms and more where the same switch is 42 ms with the pages there (2026-12-11, the drive from an
       emptied page cache: the game thread at work 30 of a frame's 152 ms, waiting for the card the rest). Every
       mapping of a file (the program, the libraries; not a device, not the game's memory) is locked: read in at
       the start and kept. Not mlockall: with all that is mapped and not yet touched it is more than the MiSTer's
       memory left to Linux, and the kernel ended the program. */
    if (core == 0) {
        static int locked;
        const char *m = getenv("PND_MLOCK");
        if (!locked && !(m && m[0] == '0')) {
            locked = 1;
            /* by a thread of its own (2026-12-31): this one gets the ticker's signal all the time, and each breaks mlock() off, which begins again: with the NAOMI ROM's 117 MB not in the page
               cache a restored state came after more than 11 s, now after 5 to 7. The program is waited for, a large file of data (over 32 MB) is not */
            pthread_t t; if (!pthread_create(&t, 0, hold_files, (void *)0)) pthread_join(t, 0);
            pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
            pthread_create(&t, &at, hold_files, (void *)1);
        }
    }
    const char *e = getenv("PND_PIN");
    if (e && strcmp(e, "0") == 0)
        return;
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(pnd_core(core), &set);
    pthread_setaffinity_np(pthread_self(), sizeof set, &set);
    if (realtime) {
        struct sched_param sp = { .sched_priority = 10 };
        pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    } else if (core == 0 && getenv("PND_GAME_RT") && atoi(getenv("PND_GAME_RT")) > 0) {
        struct sched_param sp = { .sched_priority = atoi(getenv("PND_GAME_RT")) };
        pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    }
}

/* (2026-12-27) the sound thread's wait. MiSTer's main program never sleeps: whatever the second core has left it
   spends asking the FPGA over the bridge, and with the sound made cheap that slowed the game thread's memory by a quarter
   (a fight's frame 14.3 ms, 18.3 with the core left to it). So the sound thread, real-time, keeps the core for PND_HOLD %
   of its free time without touching memory, and leaves the rest to the main program (the controller comes through it) */
void SDL_DelayNS(uint64_t);
uint64_t SDL_GetTicksNS(void);
void pnd_hold(uint64_t until)
{
    static int share = -1;
    if (share < 0) {
        const char *e = getenv("PND_HOLD");
        share = e ? atoi(e) : 0;
        share = share < 0 ? 0 : share > 95 ? 95 : share;
    }
    for (;;) {
        uint64_t now = SDL_GetTicksNS();
        if (now >= until) return;
        if (!share) { SDL_DelayNS(until - now); return; }
        uint64_t stop = now + 20000ull * (unsigned)share;       /* of 2 ms */
        while (now < until && now < stop) {
            for (volatile int i = 0; i < 500; i++) { }
            now = SDL_GetTicksNS();
        }
        if (now < until) SDL_DelayNS(until - now < 20000ull * (unsigned)(100 - share) ? until - now : 20000ull * (unsigned)(100 - share));
    }
}
