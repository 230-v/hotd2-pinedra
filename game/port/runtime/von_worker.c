/* von_worker.c (2026-12-27): the graphics core's words by way of the second core.

   All that goes to the core's tile accelerator area (pnd_vr2.c) goes through one queue, in the game's order: words as they
   are (headers, sprites, clipped parts), and parts of models as jobs (von_kernel.c: the points' and the strips' inputs),
   which the worker on core 1 turns, lights and writes out. The worker alone writes to the area while a frame is open, one
   entry after the other, so the bytes and their order are the game thread's own; what ends or begins a frame waits for the
   queue to be empty (pnd_models_wait).

   Priorities: the sound thread the same as the worker, over it only when nearly out (platform.c, 2026-12-28), both over MiSTer's main program.
   While the game thread works the worker stays awake with nothing to do (it reads one word of its cache): MiSTer's main
   program polls the FPGA without a pause and slows the game thread's memory by a quarter where it can. While the game thread
   waits for the V-blank the worker sleeps, and at least REST_US in SPAN_US in any case: that is the main program's time (the
   controllers, the menu), and keeps the core under Linux's limit for real-time threads (95 %).

   With PND_SWAP_CORES=1 (2026-12-28, the way it is run) the game thread has the main program's own core, which gets nothing
   while the game works: the staying awake is off then, four runs showed no difference in late frames (3.4, 2.7 % with; 2.4,
   2.8 % without).

   VON_WORKER=0: none, the game thread writes as before. VON_WORKER_STAY=0: the worker asleep whenever it has nothing to do.
   VON_WORKER_CHECK=1: the game thread works each part out too, into a copy of the frame, compared with the worker's words. */
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#include "port.h"
#include "von_worker.h"
#include "von_clip.h"

uint8_t *pnd_vr2_ta_next(uint32_t *room);
void pnd_vr2_ta_wrote(uint32_t n, uint32_t dropped);
void pnd_vr2_wc_drain(void);
void pvr_ta_plain_sent(uint32_t n);

#ifndef SLOTS
#define SLOTS 1024u
#endif
#define RAW_N 18
#define SPAN_US 14000
#define REST_US 1200
#define COPY_MAX (4u << 20)
struct slot { uint32_t raw_n, job; uint32_t pad[6]; uint32_t raw[RAW_N][8]; uint8_t j[VON_JOB_MAX]; } __attribute__((aligned(32)));
static struct slot slots[SLOTS] __attribute__((aligned(64)));
static struct { uint32_t v; } __attribute__((aligned(64))) head, done, out;   /* head: the game thread's; done, and out (its words gone from
                                                   core 1's write buffers): the worker's */
static uint32_t ring = SLOTS;                    /* how many are used, a power of two (VON_SLOTS). All 1024 are more than the second-level cache: every entry
                                                   written was a miss, and read again on the other core another (2026-12-29) */
static struct slot *open_slot;                   /* being filled: slots[head] */
static int on = -1, stay = 1, late;              /* late: VON_WORKER_LATE=1, with the check: the worker behind on purpose */
int von_check, von_muted;
volatile int von_idle;                           /* the game thread waits for the V-blank (pnd_speed.c) */
static uint32_t sent;                            /* the worker's vertices since the last wait */
static uint8_t *want, *got;
static uint32_t want_n, got_n;
static unsigned long n_jobs, n_waits, n_frames, n_diff, n_rest, n_full;
static uint64_t us_wait, us_busy, us_rest, n_words, n_vert;       /* us_busy in ns */

#if defined(__arm__)
#define relax() __asm__ volatile("yield")
#else
#define relax() __builtin_ia32_pause()
#endif
static uint64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}
static uint64_t now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
static uint64_t cpu_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
/* VON_WORKER_STATS=1: every 60 frames, a frame's parts, points, words, the worker's time by the clock and its own, the game thread's wait */
static int stats, traced;
static uint64_t st_wall, st_cpu, st_runs;
unsigned long von_st_jobs, von_st_points, von_st_lit[3], von_st_verts;
static void nap(void) { struct timespec t = { 0, 100000 }; nanosleep(&t, 0); }

/* (2026-12-28) The picture in the screen's middle. The game draws 448 lines (its tile clip ends at row 13) and has the board show them from line 16 of
   the visible ones on (VO_STARTY 52, SPG_VBLANK's 36); the core shows its framebuffer from the top, so all 32 empty lines were at the bottom. Every
   corner goes 16 lines down here, and two black sprites, the last of the translucent list and nearer than all of it,
   cover the 16 lines above and below (at its end here, not at the render: the game can begin the next frame's lists before that). The
   clip goes a tile row further. A clip of all 15 rows (a screen of 480 lines) turns it off. VON_CENTRE=0: off. */
#define DOWN 16.0f
/* (2027-01-01) Both looks at every word, this and von_clip.h's windows, are another game's need (and another game's two players'). The House of the Dead 2 draws 480 lines and has one view for both
   players: there they only cost time, 10 pictures a second in the arcade version's full scenes. VON_CENTRE=1, VON_CLIP=1: on all the same */
#if defined(PORT_HOTD2) || defined(PORT_HOTD2A)
#define LOOKS 0
#else
#define LOOKS 1
#endif
static unsigned long n_down;                     /* frames' clips that asked for it */
static int centre = -1, half, wide, solid, down;   /* down: the frame is one of 448 lines */
static inline void lower(uint32_t *w, int i) { float f; memcpy(&f, w + i, 4); f += DOWN; memcpy(w + i, &f, 4); }
static int open_list, fresh = 1;
static uint32_t lower_all(uint32_t *w, uint32_t n)       /* how many are done: up to the translucent list's end, or all */
{
    const uint32_t all = n;
    for (; n--; w += 8) {
        if (half) {                              /* a parameter's second 32 bytes; a sprite's or a volume's: C's y and D's */
            if (half == 2 && down) lower(w, 0), lower(w, 3);
            half = 0;
            continue;
        }
        const uint32_t p = w[0], t = p >> 29;
        if (t == 0) {
            fresh = 1;
            if (open_list == 2 && down) { open_list = -1; return all - n - 1; }
        } else if (t == 7) {
            if (down) { lower(w, 2); if (solid) lower(w, 5); }
            half = solid ? 2 : wide;
        } else if (t == 4 || t == 5) {
            const uint32_t list = p >> 24 & 7, colour = p >> 4 & 3;
            if (fresh) open_list = (int)(p >> 24 & 7), fresh = 0;
            solid = t == 5 || list == 1 || list == 3;
            wide = !solid && colour == 1 && (p & 8);                    /* (float colours with a texture: 64 bytes a vertex) */
            half = !solid && colour == 2 && (p & 12) == 12;             /* (a face colour and an offset one: 64 bytes) */
        } else if (t == 1 && w[4] == 0 && w[5] == 0 && w[6] == 19 && (w[7] == 13 || w[7] == 14)) {
            down = w[7] == 13, n_down += (unsigned long)down;
            w[7] = 14;
        }
    }
    return all;
}
#define F(x) ((union { float f; uint32_t u; }){ x }).u
#define ROWS(a, b) { 0xF0000000u, 0, F(a), F(1e12f), F(640.0f), F(a), F(1e12f), F(640.0f) }, { F(b), F(1e12f), 0, F(b), 0, 0, 0, 0 }
/* the worker's words to the core's area (in their buffers, which are ours) */
static void emit(const uint32_t *w, uint32_t n);
void von_emit(const uint32_t *w, uint32_t n)
{
    while (centre > 0 && n) {
        const uint32_t k = lower_all((uint32_t *)(uintptr_t)w, n);
        if (k == n) break;
        /* an end of list is next */
        const uint32_t edges[5][8] = { { 0xA2800000u, 0xE4000000u, 0x94900000u, 0, 0xFF000000u, 0, 0, 0 }, ROWS(0.0f, 16.0f), ROWS(464.0f, 480.0f) };
        if (k) emit(w, k);
        emit(edges[0], 5);
        emit(w + 8 * k, 1);
        w += 8 * (k + 1), n -= k + 1;
    }
    if (n) emit(w, n);
}
static void clip_put(const uint32_t *w, uint32_t n)
{
    uint32_t room;
    uint8_t *d = pnd_vr2_ta_next(&room);
    if (d) {
        const uint32_t k = n < room ? n : room;
        for (uint32_t i = 0; i < k; i++) memcpy(d + 32 * i, w + 8 * i, 32);
        pnd_vr2_ta_wrote(k, n - k);
    }
    if (von_check && got_n + 32 * n <= COPY_MAX) {
        memcpy(got + got_n, w, 32 * n);
        static unsigned turn;                    /* (VON_WORKER_CHECK=2: a wrong bit now and then, to see the check find it) */
        if (von_check == 2 && ++turn % 100000 == 0) got[got_n + 4] ^= 1;
        got_n += 32 * n;
    }
}

static void emit(const uint32_t *w, uint32_t n)         /* by way of the split screen's windows (von_clip.h); VON_CLIP=0: not cut */
{
    static int cut = -1;
    if (cut < 0) { const char *e = getenv("VON_CLIP"); cut = !von_check && (e ? atoi(e) != 0 : LOOKS); }
    if (cut) clip_words(w, n, down ? DOWN : 0.0f); else clip_put(w, n);
}

static void *worker(void *arg)
{
    (void)arg;
    port_fp_set(PORT_FP_GAME(port_fp_get()));    /* the game's float rules */
    uint32_t d = 0;
    uint64_t rested = now_us(), t0;
    for (;;) {
        if (d != __atomic_load_n(&head.v, __ATOMIC_ACQUIRE)) {
            if (late) nap();
            t0 = now_ns();
            const uint64_t c0 = stats || traced ? cpu_ns() : 0;
            do {
                struct slot *s = &slots[d & (ring - 1)];
                if (s->raw_n) von_emit(s->raw[0], s->raw_n);
                if (s->job) sent += von_model_run(s->j);
                __atomic_store_n(&done.v, ++d, __ATOMIC_RELEASE);
            } while (d != __atomic_load_n(&head.v, __ATOMIC_ACQUIRE));
            pnd_vr2_wc_drain();
            __atomic_store_n(&out.v, d, __ATOMIC_RELEASE);
            us_busy += now_ns() - t0;
            if (traced) {                        /* (its time by the clock over its own: others had the core) */
                const int64_t held = (int64_t)(now_ns() - t0) - (int64_t)(cpu_ns() - c0);
                extern void pnd_ev(int what, int arg);
                if (held > 2000000) pnd_ev(22, (int)(held / 1000));
            }
            if (stats) st_wall += now_ns() - t0, st_cpu += cpu_ns() - c0, st_runs++;
            continue;
        }
        if (stay && !von_idle) {
            for (int i = 0; i < 400 && !von_idle && d == __atomic_load_n(&head.v, __ATOMIC_RELAXED); i++) relax();
            if (d != __atomic_load_n(&head.v, __ATOMIC_RELAXED) || von_idle) continue;
            if ((t0 = now_us()) - rested < SPAN_US) continue;
            n_rest++;
            while (now_us() - t0 < REST_US && d == __atomic_load_n(&head.v, __ATOMIC_RELAXED)) nap();
            rested = now_us(), us_rest += rested - t0;
            continue;
        }
        t0 = now_us();
        nap();
        const uint64_t t = now_us();
        us_rest += t - t0;
        if (von_idle) rested = t;
    }
    return 0;
}

static int start(void)
{
    const char *e = getenv("VON_WORKER"), *pin = getenv("PND_PIN");
    on = 0;
    if (e && !atoi(e)) return 0;
    { extern int pnd_core(int role); stay = pnd_core(1) == 1; }
    if ((e = getenv("VON_WORKER_STAY"))) stay = atoi(e) != 0;
    late = getenv("VON_WORKER_LATE") != 0;
#if defined(PORT_HOTD2) || defined(PORT_HOTD2A)
    ring = 256;
#endif
    if ((e = getenv("VON_SLOTS")) && atoi(e) >= 16 && atoi(e) <= (int)SLOTS && !(atoi(e) & (atoi(e) - 1))) ring = (uint32_t)atoi(e);
    stats = getenv("VON_WORKER_STATS") != 0;
    traced = getenv("PND_EVLOG") != 0;
    if ((e = getenv("VON_WORKER_CHECK")) && (von_check = atoi(e))) {
        want = malloc(COPY_MAX), got = malloc(COPY_MAX);
        if (!want || !got) von_check = 0;
    }
#ifndef __arm__
    if (!von_check) return 0;                    /* (a PC draws the words itself, at once) */
#endif
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
#ifdef __arm__
    if (!(pin && !strcmp(pin, "0"))) {           /* from its first instruction: made with the game thread's place it would never run */
        cpu_set_t set;
        CPU_ZERO(&set);
        { extern int pnd_core(int role); CPU_SET(pnd_core(1), &set); }
        pthread_attr_setaffinity_np(&at, sizeof set, &set);
        const char *pr = getenv("VON_WORKER_PRIO");
        struct sched_param sp = { .sched_priority = pr && atoi(pr) > 0 ? atoi(pr) : WORKER_PRIORITY };
        pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED);
        pthread_attr_setschedpolicy(&at, SCHED_FIFO);
        pthread_attr_setschedparam(&at, &sp);
    }
#else
    (void)pin; stay = 0;
#endif
    if (pthread_create(&t, &at, worker, 0)) { fprintf(stderr, "von_worker: no thread\n"); return 0; }
    fprintf(stderr, "von_worker: the models' points and strips on the second core%s%s\n", stay ? "" : ", asleep when idle", von_check ? ", every frame checked" : "");
    return on = 1;
}
int von_worker_on(void) { return on < 0 ? start() : on; }

static struct slot *room(void)
{
    if (open_slot) return open_slot;
    if (head.v - __atomic_load_n(&done.v, __ATOMIC_ACQUIRE) >= ring) {
        n_full++;
        while (head.v - __atomic_load_n(&done.v, __ATOMIC_ACQUIRE) >= ring) relax();
    }
    open_slot = &slots[head.v & (ring - 1)];
    open_slot->raw_n = open_slot->job = 0;
    return open_slot;
}
static void publish(void)
{
    open_slot = 0;
    __atomic_store_n(&head.v, head.v + 1, __ATOMIC_RELEASE);
}
/* whole 32-byte parameters as they are; 0: no worker, the caller sends them itself */
void von_mips_params(uint32_t *w, uint32_t n);    /* von_mips.c */
int von_put(const void *data, uint32_t bytes)
{
    if (!von_worker_on()) return 0;
    bytes &= ~31u;
    if (von_check && want_n + bytes <= COPY_MAX) memcpy(want + want_n, data, bytes), want_n += bytes;
    if (von_muted) return 1;
    for (const uint8_t *p = data; bytes;) {
        struct slot *s = room();
        uint32_t k = RAW_N - s->raw_n;
        if (k > bytes / 32) k = bytes / 32;
#if defined(__ARM_NEON)
        {   /* (mostly one of 32 bytes: no call) */
            const uint32_t *f = (const uint32_t *)p; uint32_t *t = s->raw[s->raw_n];
            for (uint32_t i = 0; i < k; i++, f += 8, t += 8) { vst1q_u32(t, vld1q_u32(f)); vst1q_u32(t + 4, vld1q_u32(f + 4)); }
        }
#else
        memcpy(s->raw[s->raw_n], p, 32 * k);
#endif
        if (centre < 0) { const char *e = getenv("VON_CENTRE"); centre = !von_check && (e ? atoi(e) != 0 : LOOKS); }
        von_mips_params((uint32_t *)s->raw[s->raw_n], k);
        s->raw_n += k, p += 32 * k, bytes -= 32 * k;
        if (s->raw_n == RAW_N) publish();
    }
    return 1;
}
/* a part of a model: the place for its job, to fill and then to send */
void *von_job(void) { return room()->j; }
void von_job_send(void) { open_slot->job = 1; n_jobs++; publish(); }
/* another game's (day_kernel.c): the place in the queue after the last entry sent, and a wait until all before such a place is worked out */
uint32_t von_place(void) { return head.v; }
int von_done_at(uint32_t place) { return (int32_t)(__atomic_load_n(&done.v, __ATOMIC_ACQUIRE) - place) >= 0; }
/* PND_SHARE=1 (2026-12-30): the game waits for the worker, and the sound, which has the worker's core, is what the worker waits for: after PND_SHARE_US (120) the game sleeps in small
   pieces, and the sound may come over to its core (platform.c lets it) */
int von_share(void) { static int on_ = -1; if (on_ < 0) { const char *e = getenv("PND_SHARE"); on_ = e && atoi(e) > 0; } return on_; }
static void lend(uint64_t since)
{
    static int us; if (!us) { const char *e = getenv("PND_SHARE_US"); us = e && atoi(e) > 0 ? atoi(e) : 120; }
    if (!von_share() || now_us() - since < (uint64_t)us) { relax(); return; }
    struct timespec t = { 0, 40000 }; nanosleep(&t, 0);
}
void von_wait_for(uint32_t place)
{
    if ((int32_t)(__atomic_load_n(&done.v, __ATOMIC_ACQUIRE) - place) >= 0) return;
    const uint64_t t = now_us();
    while ((int32_t)(__atomic_load_n(&done.v, __ATOMIC_ACQUIRE) - place) < 0) lend(t);
    us_wait += now_us() - t, n_waits++;
}

/* all of it done (what ends a frame, begins one, or reads what was sent) */
void pnd_models_wait(void)
{
    if (on <= 0) return;
    if (open_slot && open_slot->raw_n) publish();
    if (__atomic_load_n(&out.v, __ATOMIC_ACQUIRE) != head.v) {
        const uint64_t t = now_us();
        while (__atomic_load_n(&out.v, __ATOMIC_ACQUIRE) != head.v) lend(t);
        us_wait += now_us() - t, n_waits++;
        { extern void pnd_ev(int what, int arg); pnd_ev(16, (int)(now_us() - t)); }
    }
    if (sent) pvr_ta_plain_sent(sent), n_vert += sent, sent = 0;
    if (von_check && (want_n || got_n)) {
        n_frames++, n_words += want_n / 4;
        if (want_n != got_n || memcmp(want, got, want_n)) {
            uint32_t i = 0;
            while (i < want_n && i < got_n && !memcmp(want + i, got + i, 4)) i += 4;
            if (n_diff < 3 && i + 32 <= want_n) { const uint32_t *q = (const uint32_t *)(want + (i & ~31u)); fprintf(stderr, "von_worker check: the whole parameter: %08X %08X %08X %08X %08X %08X %08X %08X\n", q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7]); }
            if (++n_diff <= 20) fprintf(stderr, "von_worker check: a frame of %u bytes, the worker's %u, first other at %u: %08X, not %08X\n", want_n, got_n, i, *(uint32_t *)(got + i), *(uint32_t *)(want + i));
        }
        want_n = got_n = 0;
    }
}
void pnd_models_frame(void)
{
    pnd_models_wait();
    if (!stats) return;
    extern unsigned long port_frames;
    static uint64_t wall, cpu, runs, wait; static unsigned long jobs, pts, l0, l1, l2, verts, last;
    if (port_frames - last < 60) return;
    const double n = (double)(port_frames - last); last = port_frames;
    fprintf(stderr, "worker stats %lu: a frame %.0f parts, %.0f points (plain %.0f, lit %.0f, shiny %.0f), %.0f vertices, %.1f runs; %.2f ms by the clock, %.2f of its own; the game waited %.2f ms\n", port_frames,
            (von_st_jobs - jobs) / n, (von_st_points - pts) / n, (von_st_lit[0] - l0) / n, (von_st_lit[1] - l1) / n, (von_st_lit[2] - l2) / n, (von_st_verts - verts) / n,
            (st_runs - runs) / n, (st_wall - wall) / n / 1e6, (st_cpu - cpu) / n / 1e6, (us_wait - wait) / n / 1e3);
    wall = st_wall, cpu = st_cpu, runs = st_runs, wait = us_wait, jobs = von_st_jobs, pts = von_st_points, l0 = von_st_lit[0], l1 = von_st_lit[1], l2 = von_st_lit[2], verts = von_st_verts;
}
void pnd_models_report(void)
{
    if (on <= 0) return;
    fprintf(stderr, "von_worker: %lu parts; the worker busy %.2f s, asleep %.2f s (%lu rests while the game worked); the game thread waited for it %lu times, %.2f s, the queue full %lu times\n",
            n_jobs, us_busy / 1e9, us_rest / 1e6, n_rest, n_waits, us_wait / 1e6, n_full);
    fprintf(stderr, "von_clip: the split screen's windows: %lu triangles cut, %lu left out; %lu clips of 448 lines\n", von_clip_cut, von_clip_out, n_down);
    if (von_check) fprintf(stderr, "von_worker check: %lu frames compared (%llu words, %llu of them the worker's vertices), %lu differ\n", n_frames, (unsigned long long)n_words, (unsigned long long)n_vert * 8, n_diff);
}
