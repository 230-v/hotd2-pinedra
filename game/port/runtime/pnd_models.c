/* pnd_models.c - Pinedra (local, never upstream): the sums of the port's model kernel (nlib.c draw_model: a model's
   vertices transformed and lit, then the tile accelerator's words) on the MiSTer's second core.

   On the game thread the kernel goes through a model as before: its meshes' spheres, each strip's header sent. For a
   strip of a mesh whose sphere lies wholly in front of the near plane (no vertex of it can need clipping, so its
   bytes are its vertex count times a vertex) it then only finds the strip's end and takes the strip's place where
   its vertices would have gone: in the core's memory behind the header (pvr.c pvr_ta_reserve, pnd_vr2.c) or in the
   list's buffer in RAM, the list's pointer moved on exactly as the vertices would have moved it (nlib.c ta_reserve).
   The strip is queued here; a worker thread on core 1 runs the same sums under the game's FPSCR and writes the same
   words into that place. Every other strip (triangle lists, meshes across the near plane or with no sphere, lists
   with nowhere to reserve) stays on the game thread. So the bytes, their order and the lists' pointers are what they
   were, whoever looks at them, with one difference in time: a place is filled a little after it is taken. What reads
   the places waits for the worker (pnd_models_wait): STARTRENDER, a list init, the DMAs that carry a list's buffer
   to the tile accelerator; and the streamed frame's fill word stays below the first place not filled yet
   (pnd_models_ta_limit), the worker draining its own write-combining buffers before a place counts as filled.

   The game rewrites some models' data between two draws, so a model's bytes are copied at the draw (its header and
   meshes up to the closing zero: nlib.c pnd_model_bytes) and both threads read the copy; a vertex that refers to an
   earlier one does so by an offset. The model's parameters (nlib.c struct pnd_mparam) are kept beside the copy.

   An earlier form (2026-12-07) had the worker run the whole kernel into a buffer and the game thread hand the pieces
   on in order, the list pointers' page taken away meanwhile to catch early readers: exact, but slower than no worker
   (an mprotect is about 40 us here, and the game thread waited for the worker at every hand-over).

   Since 2026-12-08 the default is not exact any more, in two ways, because the exact form gained nothing (the copy of every model cost
   what the sums cost):
   - Only models up to PND_MODELS_COPY bytes (default 2048) are copied at the draw. A larger model is read where it
     lies, by the worker, a little after the draw: one the game rewrote in between would be drawn as rewritten. Over
     the demo (PND_MODELS_REWRITES=1 measures it) only models up to 512 bytes were ever rewritten in that time.
   - A model that is not copied is drawn from a layout kept by its address (nlib.c, ct_models2.py: its meshes'
     spheres and header words, each strip's place and vertex count), so the game thread reads nothing of it but its
     first 32 bytes (which must be the layout's) and hands a whole mesh on at once: the place of its headers and
     vertices together, for the worker to fill with the mesh's values as they are then. Every 256th frame a layout is
     built again and compared. PND_MODELS_LAYOUT=0: no layouts (strip by strip, as before).
   PND_MODELS=0 turns the worker off (the kernel on the game thread, exact). PND_MODELS_COPY=1048576 with
   PND_MODELS_LAYOUT=0 is the exact form. PND_MODELS_CHECK=1: the game thread does the queued pieces' sums too and
   the worker compares its words with them. PND_MODELS_SPIN=N: how many looks at the queue the idle worker takes
   before it sleeps. PND_MODELS_DRAIN=BYTES: how many bytes into the core's memory between two drains of the worker's
   write-combining buffers. The run's end prints the counts. */
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "port.h"
#include "game.h"

void pnd_strip_run(const void *job);            /* nlib.c: a queued strip's sums and words, into its place */
void pnd_mesh_run(const void *job);             /* nlib.c: a queued mesh's headers and vertices, into its place */
void pnd_layouts_idle(void);                    /* nlib.c: the worker idle (layouts no job names any more go) */
uint32_t pnd_model_bytes(uint32_t obj);         /* nlib.c: a model's size */
void pnd_vr2_wc_drain(void);                    /* pnd_vr2.c */

#define QN 4096u
#define JOB_MAX 80u
#define KEEP (12u << 20)
#define MODEL_MAX (1u << 20)

struct job { uint8_t b[JOB_MAX]; uint32_t floor, ta; int kind; };  /* ta: its bytes in the core's memory */

static struct job jobs[QN];
static unsigned q_head, q_done;                 /* queued by the game thread, done by the worker (atomics) */
static uint8_t *keep;                           /* the queued models' parameters and bytes as they were at the draw */
static uint32_t keep_n;
static uint32_t carry;                          /* the end of the last place taken in the core's memory this frame */
static sem_t wake;
static int sleeping;
static int on = -1, check;
static unsigned spin = 4000;
static uint32_t drain_bytes = 16384;
static uint32_t copy_max = 2048;                /* PND_MODELS_COPY=BYTES: only models up to that size are copied (not exact:
                                                   a larger model the game rewrites before the worker reads it is drawn
                                                   as rewritten) */
static int layouts = 1;                         /* PND_MODELS_LAYOUT=0: no layouts */
static int lazy = 1;                            /* PND_MODELS_WAKE=1: the sleeping worker woken at every piece */
static pthread_t game_thread;
static unsigned long n_models, n_direct, n_strips, n_meshes, n_wait, n_waited, n_wake, counts[16];
static unsigned long long n_copied, n_bytes;
/* PND_MODELS_REWRITES=1 (a measurement): which models' bytes change between their draw and the next point where the
   worker has to be done, by size: those are the ones a worker reading the model itself could draw wrong */
static int rewrites;
static struct { uint32_t model, bytes, sum; } seen[8192];
static unsigned n_seen;
static unsigned long rw_all[6], rw_changed[6];
static uint32_t sum_of(uint32_t model, uint32_t bytes)
{
    const uint32_t *w = (const uint32_t *)(uintptr_t)model;
    uint32_t s = 0;
    for (uint32_t i = 0; i < bytes / 4; i++)
        s = (s << 1 | s >> 31) ^ w[i];
    return s;
}
static int size_class(uint32_t bytes) { return bytes <= 512 ? 0 : bytes <= 2048 ? 1 : bytes <= 8192 ? 2 : bytes <= 32768 ? 3 : bytes <= 131072 ? 4 : 5; }

#if defined(__arm__)
#define relax() __asm__ volatile("yield")
#else
#define relax() ((void)0)
#endif

static void *worker(void *arg)
{
    (void)arg;
    port_fp_set(PORT_FP_GAME(port_fp_get()));                  /* the game's float rules: the kernel's bits */
    unsigned d = 0;                             /* jobs run; q_done follows it once their words are out of this CPU's
                                                   write-combining buffers */
    uint32_t ta = 0;                            /* bytes into the core's memory since the last drain */
    for (;;) {
        if (d == __atomic_load_n(&q_head, __ATOMIC_SEQ_CST)) {
            if (d != q_done) {
                if (ta)
                    pnd_vr2_wc_drain();
                ta = 0;
                __atomic_store_n(&q_done, d, __ATOMIC_SEQ_CST);
            }
            unsigned k = 0;
            while (k < spin && d == __atomic_load_n(&q_head, __ATOMIC_RELAXED)) {
                relax();
                k++;
            }
            if (k < spin)
                continue;
            __atomic_store_n(&sleeping, 1, __ATOMIC_SEQ_CST);
            if (d == __atomic_load_n(&q_head, __ATOMIC_SEQ_CST)) {
                if (lazy) {                     /* nobody wakes it for a piece: it looks again by itself */
                    struct timespec t;
                    clock_gettime(CLOCK_REALTIME, &t);
                    t.tv_nsec += 200000;
                    if (t.tv_nsec >= 1000000000)
                        t.tv_nsec -= 1000000000, t.tv_sec++;
                    sem_timedwait(&wake, &t);
                } else
                    sem_wait(&wake);
            }
            __atomic_store_n(&sleeping, 0, __ATOMIC_SEQ_CST);
            continue;
        }
        struct job *j = &jobs[d % QN];
        if (j->kind)
            pnd_mesh_run(j->b);
        else
            pnd_strip_run(j->b);
        ta += j->ta;
        d++;
        if (ta >= drain_bytes) {                /* (the drain is the L2 cache's sync: not at every job) */
            pnd_vr2_wc_drain();
            ta = 0;
        }
        if (!ta)
            __atomic_store_n(&q_done, d, __ATOMIC_SEQ_CST);
    }
    return 0;
}

static void start(void)
{
    const char *e = getenv("PND_MODELS");
    on = !e || atoi(e) != 0;
    if (!on)
        return;
    check = getenv("PND_MODELS_CHECK") != 0;
    if (getenv("PND_MODELS_SPIN"))
        spin = (unsigned)atoi(getenv("PND_MODELS_SPIN"));
    rewrites = getenv("PND_MODELS_REWRITES") != 0;
    if (getenv("PND_MODELS_COPY"))
        copy_max = (uint32_t)atoi(getenv("PND_MODELS_COPY"));
    if (getenv("PND_MODELS_DRAIN") && atoi(getenv("PND_MODELS_DRAIN")) > 0)
        drain_bytes = (uint32_t)atoi(getenv("PND_MODELS_DRAIN"));
    if (getenv("PND_MODELS_LAYOUT"))
        layouts = atoi(getenv("PND_MODELS_LAYOUT")) != 0;
    if (getenv("PND_MODELS_WAKE"))
        lazy = atoi(getenv("PND_MODELS_WAKE")) == 0;
    keep = malloc(KEEP);
    game_thread = pthread_self();
    sem_init(&wake, 0, 0);
    /* the worker on core 1 at a real-time priority under the 4 kHz tick's 10 (pnd_speed.c pnd_place), from its first
       instruction: a thread made with the game thread's place and priority would never run beside a game thread that
       has a real-time priority (PND_GAME_RT) and waits for it without sleeping */
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    const char *pin = getenv("PND_PIN");
    if (!(pin && strcmp(pin, "0") == 0)) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(1, &set);
        pthread_attr_setaffinity_np(&at, sizeof set, &set);
        struct sched_param sp = { .sched_priority = 5 };
        pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED);
        pthread_attr_setschedpolicy(&at, SCHED_FIFO);
        pthread_attr_setschedparam(&at, &sp);
    }
    if (!keep || pthread_create(&t, &at, worker, 0) != 0) {
        on = 0;
        return;
    }
    fprintf(stderr, "pnd_models: the model kernel's sums on the second core (models up to %u bytes copied, %s)%s\n", copy_max,
            layouts ? "the others by their layouts, a mesh at a time" : "no layouts", check ? ", every piece checked" : "");
}

int pnd_models_checking(void) { return check; }

/* nlib.c's counts: 0 a strip the check's sums found behind the near plane (kept on the game thread), 1 the worker
   found one (its mesh's sphere said in front: not the kernel's bytes), 2 a piece's words differ from the game
   thread's, 3 the same, 4 a strip the game thread did itself; the layouts: 8 built, 9 built again because the model's
   first bytes were not the layout's, 10 built again for the 256th frame's comparison, 11 of those found changed,
   12 a model drawn by its layout; a mesh of one left to the game thread: 13 no place for it this way, 14 not strips
   and triangles only, 15 not wholly in front of the near plane */
void pnd_models_count(int what) { __atomic_fetch_add(&counts[what & 15], 1, __ATOMIC_RELAXED); }

/* whether the caller's models go to the worker (the game thread's, the worker on), how large a model is copied,
   whether the others are drawn by their layouts (nlib.c draw_model) */
int pnd_models_active(void)
{
    if (on < 0)
        start();
    return on && pthread_equal(pthread_self(), game_thread);
}
uint32_t pnd_models_copy_max(void) { return copy_max; }
int pnd_models_layouts(void) { return layouts; }

/* every queued strip in its place (the game thread; with nothing queued, nothing) */
void pnd_models_wait(void)
{
    if (on <= 0)
        return;
    if (__atomic_load_n(&q_done, __ATOMIC_SEQ_CST) != q_head) {
        n_waited++;
        if (__atomic_load_n(&sleeping, __ATOMIC_SEQ_CST)) {
            n_wake++;
            sem_post(&wake);
        }
        unsigned turns = 0;
        while (__atomic_load_n(&q_done, __ATOMIC_SEQ_CST) != q_head) {
            relax();
            turns++;
        }
        { extern void pnd_ev(int what, int arg); pnd_ev(16, (int)(turns < 65535 ? turns : 65535)); }
    }
    n_wait++;
    keep_n = 0;                                 /* the worker idle: the kept models' room from its start */
    pnd_layouts_idle();
    for (unsigned i = 0; i < n_seen; i++) {
        int c = size_class(seen[i].bytes);
        rw_all[c]++;
        if (sum_of(seen[i].model, seen[i].bytes) != seen[i].sum)
            rw_changed[c]++;
    }
    n_seen = 0;
}

/* a new frame's lists (pvr.c pvr_ta_list_init): nothing of the last one queued, its places' offsets done with */
void pnd_models_frame(void)
{
    pnd_models_wait();
    carry = 0;
}

/* the offset up to which the frame's bytes in the core's memory are all there (pnd_vr2.c, for the fill word) */
uint32_t pnd_models_ta_limit(uint32_t off)
{
    if (on <= 0)
        return off;
    unsigned d = __atomic_load_n(&q_done, __ATOMIC_SEQ_CST);
    if (d == q_head)
        return off;
    uint32_t f = jobs[d % QN].floor;
    return f < off ? f : off;
}

/* a model drawn (of `bytes` bytes, nlib.c's count or its layout's): its parameters (which begin with its address) kept
   for the worker, and with `copy` its bytes too, the kept parameters' address then the copy's; the kept parameters,
   or 0 (the kernel on the game thread, as before) */
const void *pnd_models_keep(const void *param, unsigned size, uint32_t bytes, int copy)
{
    if (on <= 0 || bytes > MODEL_MAX) {
        n_direct++;
        return 0;
    }
    uint32_t model;
    memcpy(&model, param, 4);
    uint32_t need = ((size + 31) & ~31u) + (copy ? (bytes + 31) & ~31u : 0);
    if (keep_n + need > KEEP)
        pnd_models_wait();
    if (rewrites && n_seen < 8192) {
        seen[n_seen].model = model, seen[n_seen].bytes = bytes, seen[n_seen].sum = sum_of(model, bytes);
        n_seen++;
    }
    uint8_t *kp = keep + keep_n, *km = kp + ((size + 31) & ~31u);
    memcpy(kp, param, size);
    if (copy) {
        memcpy(km, (const void *)(uintptr_t)model, bytes);
        uint32_t at = (uint32_t)(uintptr_t)km;
        memcpy(kp, &at, 4);
        n_copied += bytes;
    }
    keep_n += need;
    n_models++;
    return kp;
}

void pnd_models_direct(void) { n_direct++; }

/* a piece for the worker (nlib.c strip_put: kind 0, a strip's vertices; mesh_put: kind 1, a mesh's headers and
   vertices): ta_lo, ta_hi its place's offsets in the core's memory, or ta_lo ~0 for a place in RAM */
void pnd_models_job(int kind, const void *job, unsigned size, uint32_t ta_lo, uint32_t ta_hi)
{
    unsigned h = q_head;
    while (h - __atomic_load_n(&q_done, __ATOMIC_SEQ_CST) >= QN - 1)
        relax();
    struct job *j = &jobs[h % QN];
    memcpy(j->b, job, size <= JOB_MAX ? size : JOB_MAX);
    j->kind = kind;
    j->ta = 0;
    if (ta_lo != ~0u) {
        j->ta = ta_hi - ta_lo;
        j->floor = ta_lo;
        carry = ta_hi;
        n_bytes += ta_hi - ta_lo;
    } else
        j->floor = carry;
    if (kind)
        n_meshes++;
    else
        n_strips++;
    __atomic_store_n(&q_head, h + 1, __ATOMIC_SEQ_CST);
    /* the sleeping worker is not woken for a piece (a system call on the game thread, 32 a frame on 2026-12-08): it
       looks again every 200 us, and what waits for its pieces wakes it (pnd_models_wait) */
    if (!lazy && __atomic_load_n(&sleeping, __ATOMIC_SEQ_CST)) {
        n_wake++;
        sem_post(&wake);
    }
}

void pnd_models_strip(const void *job, unsigned size, uint32_t ta_lo, uint32_t ta_hi)
{
    pnd_models_job(0, job, size, ta_lo, ta_hi);
}

unsigned pnd_models_job_max(void) { return JOB_MAX; }

void pnd_models_report(void)
{
    if (on > 0)
        fprintf(stderr, "pnd_models: %lu models kept (%llu KB copied), %lu not; %lu meshes and %lu strips to the worker (%llu KB "
                "into the core's memory), %lu strips by the game thread; waited for the worker %lu times of %lu; woken %lu "
                "times; check: %lu pieces the same, %lu differ, %lu strips behind the near plane kept back, %lu found by the "
                "worker\n",
                n_models, n_copied >> 10, n_direct, n_meshes, n_strips, n_bytes >> 10, counts[4], n_waited, n_wait, n_wake,
                counts[3], counts[2], counts[0], counts[1]);
    if (on > 0 && layouts)
        fprintf(stderr, "pnd_models: layouts: %lu models drawn by one (of their meshes left to the game thread: %lu not in front "
                "of the near plane, %lu not whole, %lu without a place); %lu built, %lu built again for other first bytes, %lu "
                "for the 256th frame's comparison, %lu of those changed\n",
                counts[12], counts[15], counts[14], counts[13], counts[8], counts[9], counts[10], counts[11]);
    if (on > 0 && rewrites) {
        static const char *name[6] = { "up to 512 B", "to 2 KB", "to 8 KB", "to 32 KB", "to 128 KB", "larger" };
        for (int c = 0; c < 6; c++)
            fprintf(stderr, "pnd_models: models %s: %lu drawn, %lu changed before the worker had to be done\n", name[c], rw_all[c], rw_changed[c]);
    }
}
