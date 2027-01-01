/* sh4_tr.c: a translated function's call checked against the interpreter (-DSH4_TR_CHECK; without it this file is empty).

   At the entry of a translated function (TR_ENTRY_CHECK), for the first sh4_tr_check_first calls of each function, the
   process forks. The child, with a copy of memory of its own (sh4_tr_check_child, the program's: it knows how RAM is
   mapped), runs the call in the interpreter alone until it returns, and leaves the register file it ends with and the
   list of everything it wrote (every wr(): RAM, the store queues, the devices' registers, in order; and what the program
   adds through sh4_wlog, the store queues' flushes) in memory both share. The parent then runs the same call translated,
   the same way noted, and compares: the whole register file, and the writes one by one. The program goes on from the
   translated run. A call that does not return within sh4_tr_check_limit instructions in the interpreter is not compared
   (a function that waits for an interrupt: none is delivered inside a check). */
#include "sh4_tr.h"
#if defined(SH4_TR) && defined(SH4_TR_CHECK)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>

extern unsigned long port_frames;
int sh4_tr_check_on, sh4_wlog_on;
unsigned sh4_tr_check_first = 2;
unsigned long sh4_tr_check_limit = 5000000ul;
unsigned long sh4_tr_checked, sh4_tr_check_failed, sh4_tr_check_skipped, sh4_tr_check_functions;
void sh4_tr_check_child(void);                   /* the program's: this process's memory becomes a copy of its own */

#define KEEP 400000
struct wl { u32 a, v; };
static struct {
    int ok;
    struct sh4_regs regs;
    unsigned long long hash, count;
    struct wl first[KEEP];
} *shared;
static unsigned long long w_hash, w_count;
static struct wl w_first[KEEP];
static int in_check;
static unsigned char calls[SH4_TR_N], calls_ov[8][0x100000];   /* (the blocks' own) */

void sh4_wlog(u32 a, int sz, u32 v)
{
    if (sz < 4) v &= sz == 1 ? 0xFFu : 0xFFFFu;  /* (the bits that are written, whatever the register held above them) */
    if (w_count < KEEP) { w_first[w_count].a = a; w_first[w_count].v = v; }
    w_hash = (w_hash ^ a) * 0x100000001B3ull;
    w_hash = (w_hash ^ (v + ((unsigned long long)sz << 32))) * 0x100000001B3ull;
    w_count++;
}

/* another game, VON_NATIVE=1: only the routines written by hand (von_kernel.c) are checked, one call of so many, by what
   they leave: every address's last value but the stack's below r15, and the registers a caller may count on */
int von_native __attribute__((weak)) = -1;        /* (a game without routines by hand has only this one) */
static struct { u32 a, v; int side; } *last;
#define LAST (1u << 20)
static u32 last_at(u32 a) { u32 h = (a * 2654435761u) >> 12; while (last[h].side && last[h].a != a) h = (h + 1) & (LAST - 1); return h; }
/* the film's cosine transform alone: its floats as the fast FTRV rounds them, the interpreter's exact ones off in the last place; the 16-bit results it
   is for have to be the same all the same */
#ifdef PORT_HOTD2A
#define LAMP_KEPT 0x0C0CB9E0u
#define CUT_KEPT 0x0C9D47A0u
#else
#define LAMP_KEPT 0x0C04D8A0u
#define CUT_KEPT 0x0C4C66A0u
#endif
static int r0_free;                              /* (arcade HotD2's 0C0C3AC0: its caller loads r0 at once) */
static int near_ok; static unsigned long near_n;
static int lamps_ok;                             /* HotD2's 0C043DE0 and 0C044260: their one caller takes r4 to r6 and r10 to r12 only; the corners kept at 0C04D8A0 are nobody else's */
static int float_near(u32 x, u32 y)
{
    float f, g;
    memcpy(&f, &x, 4); memcpy(&g, &y, 4);
    if (lamps_ok) { const float d = f - g, m = f < 0 ? -f : f; if (d <= 1e-5f + m * 1e-5f && -d <= 1e-5f + m * 1e-5f) { near_n++; return 1; } return 0; }
    if (x < 0x10000u || y < 0x10000u || !(f - g < 0.002f && g - f < 0.002f)) return 0;
    near_n++;
    return 1;
}
static int walk_ok;     /* the walk over a model: the scratch of the routines it calls, as for them */
static int native_differs(const struct sh4_regs *a, const struct sh4_regs *b, const struct wl *wa, unsigned long long na, const struct wl *wb, unsigned long long nb, u32 sp)
{
    int bad = 0;
    if (na > KEEP || nb > KEEP) return -1;
    if (!last) last = malloc(LAST * sizeof *last);
    memset(last, 0, LAST * sizeof *last);
    for (unsigned long long i = 0; i < na; i++) { if (wa[i].a - (sp - 512) < 512 || ((lamps_ok || walk_ok) && ((wa[i].a & 0x1FFFFFFFu) - LAMP_KEPT < 256 || (wa[i].a & 0x1FFFFFFFu) - CUT_KEPT < 128))) continue; u32 h = last_at(wa[i].a); last[h].a = wa[i].a; last[h].v = wa[i].v; last[h].side = 1; }
    for (unsigned long long i = 0; i < nb; i++) { if (wb[i].a - (sp - 512) < 512 || ((lamps_ok || walk_ok) && ((wb[i].a & 0x1FFFFFFFu) - LAMP_KEPT < 256 || (wb[i].a & 0x1FFFFFFFu) - CUT_KEPT < 128))) continue; u32 h = last_at(wb[i].a); if (!last[h].side) { if (bad++ < 4) printf("    [%08X] written only by hand: %08X\n", wb[i].a, wb[i].v); last[h].a = wb[i].a; last[h].side = 4; continue; } if (last[h].side == 1) last[h].side = 2; }
    for (unsigned long long i = nb; i-- > 0; ) { if (wb[i].a - (sp - 512) < 512 || ((lamps_ok || walk_ok) && ((wb[i].a & 0x1FFFFFFFu) - LAMP_KEPT < 256 || (wb[i].a & 0x1FFFFFFFu) - CUT_KEPT < 128))) continue; u32 h = last_at(wb[i].a); if (last[h].side != 2) continue; last[h].side = 3; if (last[h].v != wb[i].v && !(near_ok && float_near(last[h].v, wb[i].v)) && bad++ < 4) printf("    [%08X] = %08X / by hand %08X\n", wb[i].a, last[h].v, wb[i].v); }
    for (u32 h = 0; h < LAST; h++) if (last[h].side == 1 && bad++ < 4) printf("    [%08X] = %08X not written by hand\n", last[h].a, last[h].v);
    /* (8C01D6C0 with a shine leaves its table's last index in r0: 8C01D622 loads r0 at once) */
    if (a->r[0] != b->r[0] && !r0_free) { bad++; printf("    r0 %08X / %08X\n", a->r[0], b->r[0]); }
    if (lamps_ok) for (int i = 4; i < 7; i++) if (a->r[i] != b->r[i]) { bad++; printf("    r%d %08X / %08X\n", i, a->r[i], b->r[i]); }
    for (int i = 8; i < 16; i++) if (a->r[i] != b->r[i] && !(lamps_ok && (i == 9 || i == 13 || i == 14))) { bad++; printf("    r%d %08X / %08X\n", i, a->r[i], b->r[i]); }
    for (int i = 12; i < 16; i++) if (a->fr[i] != b->fr[i] && !lamps_ok && !(near_ok && float_near(a->fr[i], b->fr[i]))) { bad++; printf("    fr%d\n", i); }
    if (memcmp(a->xf, b->xf, sizeof a->xf) || a->pc != b->pc || a->pr != b->pr || a->sz != b->sz || a->prec != b->prec || a->frbit != b->frbit || a->gbr != b->gbr) { bad++; printf("    xf, pc, pr or fpscr\n"); }
    return bad;
}
int sh4_tr_check_due(u32 entry)
{
    if (von_native) {
        static unsigned n[20]; static int every;
#if defined(PORT_HOTD2A)
        const int k = entry == 0x0C0C32A0 ? 0 : entry == 0x0C0C33E0 ? 1 : entry == 0x0C0C1DB0 ? 2 : entry == 0x0C0C1F0C ? 3 : entry == 0x0C0C38C0 ? 4 : entry == 0x0C0C55C0 ? 5 : entry == 0x0C0C5160 ? 9 : entry == 0x0C0C3AC0 ? 6 : entry == 0x0C0C3100 ? 7 : entry == 0x0C0C2D60 ? 8 : -1;
#elif defined(PORT_HOTD2)
        const int k = entry == 0x0C040360 ? 0 : entry == 0x0C047368 ? 1 : entry == 0x0C03FAC0 ? 2 : entry == 0x0C03FC1C ? 3 : entry == 0x0C043DE0 ? 4 : entry == 0x0C044260 ? 5 : entry == 0x0C0406C0 ? 6 : entry == 0x0C040B60 ? 7 : entry == 0x0C040D60 ? 8 : entry == 0x0C01B88C ? 9 : -1;
#elif defined(PORT_DC)
        const int k = entry == 0x8C060BF4 ? 0 : entry == 0x8C061718 ? 9 : entry == 0x8C0613C4 ? 10 : entry == 0x8C061300 ? 11 : entry == 0x8C061950 ? 12 : entry == 0x8C061A30 ? 15 : entry == 0x8C061AD4 ? 16 : entry == 0x8C061B78 ? 17 : entry == 0x8C060ED8 ? 13 : entry == 0x8C060F78 ? 14 : entry == 0x8C015DF4 ? 1 : entry == 0x8C0167C0 ? 2 : entry == 0x8C017150 ? 3 : entry == 0x8C015D20 ? 4 : entry == 0x8C014F06 ? 5 : entry == 0x8C015C60 ? 6 : entry == 0x8C015B42 ? 7 : entry == 0x8C19D394 ? 8 : entry == 0x8C19B7D0 ? 9 : -1;
#else
        const int k = entry == 0x0C024780 ? 0 : entry == 0x0C024950 ? 1 : entry == 0x0C025360 ? 2 : entry == 0x0C025CF0 ? 3 : entry == 0x0C024880 ? 4 : entry == 0x0C023966 ? 5 : entry == 0x0C0246C0 ? 6 : entry == 0x0C0245C2 ? 7 : entry == 0x0C039B30 ? 8 : entry == 0x0C0360D0 ? 9 : -1;
#endif
        if (von_native < 0) { const char *e = getenv("VON_NATIVE"); von_native = !e || atoi(e) != 0; if (!von_native) goto all; }
        if (!every) { const char *e = getenv("SH4_TR_CHECK_EVERY"); every = e ? atoi(e) : 97; }
        static unsigned long from = ~0ul; if (from == ~0ul) { const char *e = getenv("SH4_TR_CHECK_FROM"); from = e ? strtoul(e, 0, 0) : 0; }
        static u32 only = 1; if (only == 1) { const char *e = getenv("SH4_TR_CHECK_ONLY"); only = e ? (u32)strtoul(e, 0, 16) : 0; }      /* (one routine) */
        if (only && entry != only) return 0;
        if (in_check || k < 0 || port_frames < from || n[k]++ % (unsigned)every) return 0;
        return 1;
    }
all:;
    u32 i = (entry - SH4_TR_LO) >> 1;
    unsigned char *n = i < SH4_TR_N ? &calls[i] : (entry - SH4_OV_LO) >> 1 < 0x100000u ? &calls_ov[sh4_ov_id][(entry - SH4_OV_LO) >> 1] : 0;
    if (in_check || !n || *n >= sh4_tr_check_first) return 0;
    {   static unsigned long from_ = ~0ul; if (from_ == ~0ul) { const char *e = getenv("SH4_TR_CHECK_FROM"); from_ = e ? strtoul(e, 0, 0) : 0; }
        if (port_frames < from_) return 0; }
    {   /* SH4_TR_CHECK_SKIP=ADDR,...: functions that wait for an interrupt never come back inside a check */
        static u32 skip[64]; static int ns = -1;
        if (ns < 0) { ns = 0; const char *e = getenv("SH4_TR_CHECK_SKIP"); while (e && *e && ns < 64) { skip[ns++] = (u32)strtoul(e, 0, 16); e = strchr(e, ','); if (e) e++; } }
        for (int j = 0; j < ns; j++) if (skip[j] == entry) return 0;
    }
    if (!*n) sh4_tr_check_functions++;
    ++*n;
    return 1;
}

static const char *const reg_names[] = { "t", "s", "q", "mq", "srx", "gbr", "mach", "macl", "pr", "pc", "vbr", "fpul", "spc", "ssr" };

int sh4_tr_check_run(u32 entry)
{
    u32 ret = sh4c.pr, sp = sh4c.r[15];
    struct sh4_regs before = sh4c;
    if (!shared) {
        shared = mmap(0, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
        if (shared == MAP_FAILED) { perror("sh4_tr: the check's memory"); exit(2); }
    }
    in_check = 1;
    if (getenv("SH4_TR_CHECK_LOG")) fprintf(stderr, "sh4_tr: begin %08X frame %lu\n", entry, port_frames);
    extern __thread uint64_t hw_check_ns;
    {   /* the clock both runs start from (hw.c) */
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        hw_check_ns = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
    }
    fflush(stdout);
    sigset_t all, was;                           /* the port's ticker does not come into either run */
    sigfillset(&all);
    sigdelset(&all, SIGSEGV); sigdelset(&all, SIGBUS); sigdelset(&all, SIGALRM);
    pthread_sigmask(SIG_BLOCK, &all, &was);
    shared->ok = 0;                              /* (one that ends early must not find the last one's answer) */
    pid_t pid = fork();
    if (pid < 0) { perror("sh4_tr: fork"); exit(2); }
    if (pid == 0) {
        alarm(4);                                /* (one that waits for hardware for ever: ended, so left out) */
        sh4_tr_check_child();
        w_hash = 0xCBF29CE484222325ull; w_count = 0;
        sh4_wlog_on = 1;
        shared->ok = sh4_interp_until(ret, sp, sh4_tr_check_limit);
        shared->regs = sh4c; shared->hash = w_hash; shared->count = w_count;
        memcpy(shared->first, w_first, sizeof w_first);
        _exit(0);
    }
    int st;
    waitpid(pid, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st) || !shared->ok) {         /* the interpreter did not come back from it: not compared, the call runs as ever */
        sh4_tr_check_skipped++;
        {   /* not tried again */
            u32 i_ = (entry - SH4_TR_LO) >> 1;
            unsigned char *n_ = i_ < SH4_TR_N ? &calls[i_] : (entry - SH4_OV_LO) >> 1 < 0x100000u ? &calls_ov[sh4_ov_id][(entry - SH4_OV_LO) >> 1] : 0;
            if (n_) *n_ = 255;
        }
        fprintf(stderr, "sh4_tr: check %08X: does not come back, left out\n", entry);
        in_check = 0;
        hw_check_ns = 0;
        pthread_sigmask(SIG_SETMASK, &was, 0);
        return 0;
    }
    int budget = sh4_budget;                     /* no safe point inside the call, as in the child */
    sh4_budget = 0x40000000;
    w_hash = 0xCBF29CE484222325ull; w_count = 0;
    sh4_wlog_on = 1;
    unsigned long turns = 0;
    while (!(sh4c.pc == ret && sh4c.r[15] == sp)) {
        sh4_tr_fn f = sh4_tr_at(sh4c.pc);
        if (sh4c.pc == SENTINEL || ++turns > 3000000ul) break;
        if (turns == 1000000ul) fprintf(stderr, "sh4_tr: check %08X: long in the translated run, at %08X\n", entry, sh4c.pc);
        if (f) sh4_tr_enter(f); else sh4_step(0);
    }
    sh4_wlog_on = 0;
    hw_check_ns = 0;
    pthread_sigmask(SIG_SETMASK, &was, 0);
    budget -= 0x40000000 - sh4_budget;
    sh4_budget = budget;
    sh4_tr_checked++;
    static int log_ = -1;
    if (log_ < 0) log_ = getenv("SH4_TR_CHECK_LOG") != 0;
    int bad = memcmp(&sh4c, &shared->regs, sizeof sh4c) != 0 || w_hash != shared->hash || w_count != shared->count;
    if (von_native > 0) {
        printf("by hand %08X: with %08X\n", entry, before.r[5]);
        walk_ok = entry == 0x0C0C2D60; r0_free = entry == 0x0C0C3AC0 || entry == 0x0C0C2D60;
        near_ok = entry == 0x0C0C33E0 || entry == 0x0C0C2D60 || entry == 0x0C0C38C0 || entry == 0x0C0C55C0 || entry == 0x0C0C5160 || entry == 0x8C060BF4 || entry == 0x0C043DE0 || entry == 0x0C044260 || entry == 0x0C0406C0 || entry == 0x0C040B60; lamps_ok = entry == 0x0C0C33E0 || entry == 0x0C0C38C0 || entry == 0x0C0C55C0 || entry == 0x0C0C5160 || entry == 0x0C043DE0 || entry == 0x0C044260 || entry == 0x0C0406C0 || entry == 0x0C040B60;
        int d = native_differs(&shared->regs, &sh4c, shared->first, shared->count, w_first, w_count, sp);
        printf("by hand %08X, frame %lu: %llu writes / %llu: %s\n", entry, port_frames, shared->count, w_count, d < 0 ? "too many" : d ? "DIFFERS" : "the same");
        if (d) sh4_tr_check_failed++;
        in_check = 0;
        return 1;
    }
    if (log_) printf("sh4_tr: check %08X: %llu writes, %s\n", entry, w_count, bad ? "DIFFERS" : "the same");
    if (bad) {
        sh4_tr_check_failed++;
        if (sh4_tr_check_failed <= 200) {
            const struct sh4_regs *a = &shared->regs, *b = &sh4c;
            printf("sh4_tr: CHECK FAILED: block %s frame %lu: the call of %08X from %08X (sp %08X): interpreter / translated\n", sh4_ov_name(sh4_ov_id), port_frames, entry, ret, sp);
            for (int i = 0; i < 16; i++) if (a->r[i] != b->r[i]) printf("    r%d %08X / %08X (before %08X)\n", i, a->r[i], b->r[i], before.r[i]);
            for (int i = 0; i < 16; i++) if (a->fr[i] != b->fr[i]) printf("    fr%d %08X / %08X (before %08X)\n", i, a->fr[i], b->fr[i], before.fr[i]);
            for (int i = 0; i < 16; i++) if (a->xf[i] != b->xf[i]) printf("    xf%d %08X / %08X (before %08X)\n", i, a->xf[i], b->xf[i], before.xf[i]);
            for (int i = 0; i < 14; i++) if ((&a->t)[i] != (&b->t)[i]) printf("    %s %08X / %08X\n", reg_names[i], (&a->t)[i], (&b->t)[i]);
            if (a->sz != b->sz || a->prec != b->prec || a->frbit != b->frbit || a->fpscr_rest != b->fpscr_rest)
                printf("    fpscr sz %u/%u pr %u/%u fr %u/%u rest %08X/%08X\n", a->sz, b->sz, a->prec, b->prec, a->frbit, b->frbit, a->fpscr_rest, b->fpscr_rest);
            if (w_hash != shared->hash || w_count != shared->count) {
                unsigned long long n = w_count < shared->count ? w_count : shared->count, k;
                printf("    writes: %llu / %llu", shared->count, w_count);
                for (k = 0; k < n && k < KEEP; k++)
                    if (shared->first[k].a != w_first[k].a || shared->first[k].v != w_first[k].v) break;
                if (k < KEEP && k < n) printf("; the first that differs is number %llu: [%08X] = %08X / [%08X] = %08X", k, shared->first[k].a, shared->first[k].v, w_first[k].a, w_first[k].v);
                else if (k >= KEEP) printf("; the first %d are the same", KEEP);
                printf("\n");
            }
        }
    }
    in_check = 0;
    return 1;                                    /* the call has run (wherever it ended: sh4c.pc says) */
}
#else
typedef int sh4_tr_c_is_empty_without_the_check;
#endif
