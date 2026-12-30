/* tools/10-port/kbench/wcheck.c - Pinedra (local, 2026-12-12): the worker's blocks four at a time (pnd_kernel.c wq_run,
   PND_WORKER_NEON) against ob_blk a block at a time, bit for bit, on the ARM. Input: runs recorded by the worker
   (PND_WORKER_REC of a run of the game: struct obp, kind, length, blocks, control words). Each run as recorded and
   changed: every power of FUN_0c072aa0's highlight table, the other kind on the same blocks, the run cut short to each
   remainder of four (the last group of a run padded), written into two places at once and in place (the TADUMP copy),
   nothing past the run's end written, and words of the blocks and of
   the parameters replaced by awkward values (zeros of both signs, denormals, infinities, NaNs with payloads, quiet and
   signalling, the largest and smallest normals, values whose products overflow or underflow, a last bit changed,
   random bits). Under the game's float rules (port.h PORT_FP_GAME: rounding toward zero, flush to zero), as the worker.
   It takes port/runtime/pnd_kernel.c into itself (for its static functions); the runtime's other symbols stay
   unresolved, the paths it runs do not reach them. Build and run: tools/10-port/kbench/wcheck.sh. A line a case;
   the first blocks that differ in full; exit status 1 if any differed. */
#define _GNU_SOURCE                              /* (as pnd_kernel.c: before any system header) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
__attribute__((constructor(101))) static void wc_env(void) { setenv("PND_NATIVE_KERNEL", "0", 1); }   /* (pnd_kernel_init: nothing) */
#include "pnd_kernel.c"

#ifndef K_NEON
#error "wcheck.c: the ARM build (NEON)"
#endif

struct rec { struct obp P; u32 lit, n; uint8_t *blk; u32 *pcw; };
static struct rec *R;
static unsigned nr, cap;
static uint8_t *A, *B, *C, *D, *E;
static u32 *W;
static u32 maxn;
static unsigned long long n_runs, n_blocks, n_bad, n_other;
static unsigned shown;

static u32 rnd_s = 0x2545F491u;
static u32 rnd(void) { rnd_s ^= rnd_s << 13; rnd_s ^= rnd_s >> 17; rnd_s ^= rnd_s << 5; return rnd_s; }
static const u32 awkward[] = {
    0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u, 0x007FFFFFu, 0x807FFFFFu, 0x00400000u, 0x00800000u, 0x80800000u,
    0x00800001u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0xFFC00000u, 0x7FC12345u, 0xFFD54321u,
    0x7F812345u, 0xFF800001u, 0x7FBFFFFFu, 0x3F800000u, 0xBF800000u, 0x3F800001u, 0x3F7FFFFFu, 0x40000000u, 0x3F000000u,
    0x1E000000u, 0x9E000000u, 0x1F800000u, 0x60000000u, 0xE0000000u, 0x5F800000u, 0x20000000u, 0x0C000000u, 0x72000000u,
};
static u32 odd_word(u32 w)
{
    switch (rnd() % 4) {
    case 0: return awkward[rnd() % (sizeof awkward / sizeof awkward[0])];
    case 1: return w ^ 1u;                        /* a last bit */
    case 2: return w ^ (1u << (rnd() % 32));
    default: return rnd();
    }
}

/* one run both ways: ob_blk's blocks against wq_run's (two places at once, and in place) */
static void one(const struct obp *P0, int lit, const uint8_t *blk, const u32 *pcw, u32 n, const char *what, unsigned ri)
{
    struct obp P = *P0;
    P.fast = 1; P.neon = 1;
    if (!wq_takes(&P) || !n) return;
    kq m[4];
    ob_mat(&P, m);
    for (u32 i = 0; i < n; i++) {
        kq lo, hi;
        ob_blk(&P, m, lit, blk + 32 * i, pcw[i], &lo, &hi);
        kq_st(A + 32 * i, lo); kq_st(A + 32 * i + 16, hi);
    }
    memset(B, 0xA5, 32 * n + 128); memset(C, 0x5A, 32 * n + 128);
    memcpy(D, blk, 32 * n); memset(D + 32 * n, 0x3C, 128);
    memcpy(W, pcw, 4 * n);
    const u32 k = wq_run(&P, lit, blk, pcw, n, B, C);
    const u32 k2 = wq_run(&P, lit, D, W, n, D, 0);
    n_runs++;
    if (k != n || k2 != n) { n_other++; printf("%s: run %u: wq_run took %u and %u of %u\n", what, ri, k, k2, n); return; }
    for (u32 i = 32 * n; i < 32 * n + 128; i++)    /* (past the run: untouched) */
        if (B[i] != 0xA5 || C[i] != 0x5A || D[i] != 0x3C) { n_other++; printf("%s: run %u: written past its end\n", what, ri); break; }
    for (u32 i = 0; i < k; i++) {
        n_blocks++;
        const int bad = memcmp(A + 32 * i, B + 32 * i, 32) != 0;
        if (memcmp(B + 32 * i, C + 32 * i, 32) || memcmp(B + 32 * i, D + 32 * i, 32)) { n_other++; printf("%s: run %u: block %u: the places differ\n", what, ri, i); }
        if (!bad) continue;
        n_bad++;
        if (shown++ < 12) {
            const u32 *in = (const u32 *)(blk + 32 * i), *a = (const u32 *)(A + 32 * i), *b = (const u32 *)(B + 32 * i);
            printf("%s: run %u (%s, r8 %u), block %u differs:\n  in    ", what, ri, lit ? "lit" : "vertex-coloured", P.r8, i);
            for (int w = 0; w < 8; w++) printf(" %08x", in[w]);
            printf("  pcw %08x\n  ob_blk", pcw[i]);
            for (int w = 0; w < 8; w++) printf(" %08x", a[w]);
            printf("\n  wq_run");
            for (int w = 0; w < 8; w++) printf(" %08x", b[w]);
            printf("\n  fv12 %08x %08x %08x %08x fv8 %08x %08x %08x %08x xmtrx", P.v12[0], P.v12[1], P.v12[2], P.v12[3],
                   P.fv8z[0], P.fv8z[1], P.fv8z[2], P.fv8z[3]);
            for (int w = 0; w < 16; w++) printf(" %08x", P.xf[w]);
            printf("\n");
        }
    }
}

static void read_rec(const char *name)
{
    FILE *f = fopen(name, "rb");
    if (!f) { perror(name); exit(2); }
    u32 h[3];
    while (fread(h, 4, 3, f) == 3) {
        if (h[0] != 0x424F4A57u || h[2] > (WDATA / 36)) { fprintf(stderr, "%s: not a run at %ld\n", name, ftell(f)); exit(2); }
        if (nr == cap) R = realloc(R, (cap = cap ? 2 * cap : 4096) * sizeof *R);
        struct rec *r = &R[nr];
        if (fread(&r->P, sizeof r->P, 1, f) != 1) break;
        r->lit = h[1]; r->n = h[2];
        r->blk = malloc(36 * r->n + 32);
        if (fread(r->blk, 1, 36 * r->n, f) != 36 * r->n) break;
        r->pcw = (u32 *)(r->blk + 32 * r->n);
        if (r->n > maxn) maxn = r->n;
        nr++;
    }
    fclose(f);
}

static void report(const char *what)
{
    static unsigned long long b0, x0, o0, r0;
    printf("%s: %llu runs, %llu blocks, %llu differ%s\n", what, n_runs - r0, n_blocks - b0, n_bad - x0,
           n_other - o0 ? " (and other faults, above)" : "");
    fflush(stdout);
    b0 = n_blocks, x0 = n_bad, o0 = n_other, r0 = n_runs;
}

int main(int argc, char **argv)
{
    unsigned rounds = 2, step = 1;
    int a = 1;
    for (; a < argc && argv[a][0] == '-'; a++) {
        if (!strcmp(argv[a], "-f") && a + 1 < argc) rounds = (unsigned)atoi(argv[++a]);        /* fuzz rounds a run */
        else if (!strcmp(argv[a], "-s") && a + 1 < argc) step = (unsigned)atoi(argv[++a]);     /* every step-th run */
    }
    if (a >= argc) { fprintf(stderr, "wcheck [-f ROUNDS] [-s STEP] RECORDING...\n"); return 2; }
    for (; a < argc; a++) read_rec(argv[a]);
    if (step < 1) step = 1;
    unsigned long long nl = 0, nv = 0, verts = 0;
    for (unsigned i = 0; i < nr; i++) { verts += R[i].n; if (R[i].lit) nl++; else nv++; }
    printf("wcheck: %u runs (%llu lit, %llu vertex-coloured), %llu blocks, the longest %u\n", nr, nl, nv, verts, maxn);
    const u32 sz = 32 * (maxn + 8) + 256;
    A = malloc(sz); B = malloc(sz); C = malloc(sz); D = malloc(sz); E = malloc(sz + 4 * (maxn + 8)); W = malloc(4 * (maxn + 8));
    port_fp_set(PORT_FP_GAME(port_fp_get()));
    printf("wcheck: FPSCR %08x\n", port_fp_get());

    for (unsigned i = 0; i < nr; i += step) one(&R[i].P, (int)R[i].lit, R[i].blk, R[i].pcw, R[i].n, "as recorded", i);
    report("as recorded");
    for (u32 r8 = 0; r8 <= 40; r8 += 4) {
        for (unsigned i = 0; i < nr; i += step)
            if (R[i].lit) { struct obp P = R[i].P; P.r8 = r8; one(&P, 1, R[i].blk, R[i].pcw, R[i].n, "r8", i); }
        char s[32];
        snprintf(s, sizeof s, "lit runs with r8 %u", r8);
        report(s);
    }
    for (unsigned i = 0; i < nr; i += step) {
        struct obp P = R[i].P;
        if (!R[i].lit) P.r8 = 4 * (rnd() % 11);
        one(&P, !R[i].lit, R[i].blk, R[i].pcw, R[i].n, "the other kind", i);
    }
    report("the other kind on the same blocks");
    for (unsigned i = 0; i < nr; i += step)
        for (u32 c = 1; c <= 7 && c <= R[i].n; c++) {
            one(&R[i].P, (int)R[i].lit, R[i].blk, R[i].pcw, c, "cut", i);                           /* the first c */
            if (R[i].n > c) one(&R[i].P, (int)R[i].lit, R[i].blk + 32 * c, R[i].pcw + c, R[i].n - c, "cut", i);   /* from c on */
        }
    report("runs cut short (every remainder of four)");
    /* awkward words: in the blocks (one in eight, one in two), in the parameters, both */
    for (unsigned f = 0; f < rounds; f++) {
        for (int how = 0; how < 4; how++) {
            for (unsigned i = 0; i < nr; i += step) {
                const struct rec *r = &R[i];
                struct obp P = r->P;
                uint8_t *blk = E;
                u32 *pcw = (u32 *)(E + 32 * r->n);
                memcpy(E, r->blk, 36 * r->n);
                if (how != 2) {
                    const unsigned every = how == 1 ? 2 : 8;
                    for (u32 w = 0; w < 8 * r->n; w++) if (rnd() % every == 0) ((u32 *)blk)[w] = odd_word(((u32 *)blk)[w]);
                }
                if (how >= 2) {
                    for (int w = 0; w < 16; w++) if (rnd() % 6 == 0) P.xf[w] = odd_word(P.xf[w]);
                    for (int w = 0; w < 4; w++) if (rnd() % 3 == 0) P.v12[w] = odd_word(P.v12[w]);
                    for (int w = 0; w < 3; w++) if (rnd() % 3 == 0) P.fv8z[w] = odd_word(P.fv8z[w]);
                    if (rnd() % 5 == 0) P.fv8z[3] = odd_word(P.fv8z[3]);
                }
                P.r8 = 4 * (rnd() % 11);
                one(&P, (int)(rnd() & 1), blk, pcw, r->n, "awkward", i);
            }
            static const char *const hn[4] = { "one word in eight of the blocks awkward", "one word in two of the blocks awkward",
                                               "the parameters awkward", "the blocks and the parameters awkward" };
            char s[96];
            snprintf(s, sizeof s, "round %u: %s", f + 1, hn[how]);
            report(s);
        }
    }
    printf("wcheck: %llu runs, %llu blocks of wq_run compared with ob_blk's, %llu differ, %llu other faults\n", n_runs,
           n_blocks, n_bad, n_other);
    return n_bad || n_other;
}
