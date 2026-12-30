/* pnd_nl.c - Pinedra (local, never upstream): the NAOMI library's matrix functions Crazy Taxi's drive calls most, in
   host C (the build takes port/runtime's definition of a library function over the library's own C).

   The build's C for them is the decomp's, a statement per SH-4 instruction, and the SH-4 moves XMTRX's elements a
   pair at a time through its register bank: there every change of two elements stores the whole matrix to memory and
   loads it back (nlUnitMatrix eight times, a rotation four times after its two FTRVs). The profile of 2026-12-07 had
   about 1.5 ms of a busy frame in these. Here each does the same arithmetic on XMTRX where it lies: the same FSCA,
   the same FTRVs and FIPR (sa_numeric's, so the same bits), the same float products under the game's FPSCR.

   That is PND_FAST_MATH=0. By default (pnd_fast.h) the FTRVs and FIPR are the host's single-precision ones instead:
   not the same bits. nl_test.c compares both forms with the decomp's C. */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "port.h"
#include "game.h"
#include "play_math.h"
#include "pnd_fast.h"

int pnd_fast = -1;
int pnd_fast_math(void)
{
    if (pnd_fast < 0) {
        const char *e = getenv("PND_FAST_MATH");
        pnd_fast = !e || atoi(e) != 0;          /* on unless PND_FAST_MATH=0 (decided 2026-12-08) */
    }
    return pnd_fast;
}

#define U32(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define NL_STACK_TOP 0x8C2B31E4u                /* the matrix stack's top (nlib.c's NL_STACK + 8) */

static inline void ftrv(const float v[4], float out[4])
{
    if (PND_FAST)
        pnd_ftrv_fast(port_xmtrx, v, out);
    else
        sa_ftrv(port_xmtrx, v, out);
}

/* nlUnitMatrix: XMTRX = 1 */
void pnd_nl_unit_matrix(void) __asm__("nlUnitMatrix");
void pnd_nl_unit_matrix(void)
{
    static const float one[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    memcpy(port_xmtrx, one, sizeof one);
}

/* nlRotateAX, nlRotateAY, nlRotateAZ(angle, 65536 to a turn): XMTRX turned about an axis; two of its columns become
   XMTRX applied to (the turn's columns), both from the matrix as it was. Each returns the first one's first element,
   as the library's do (what is left in fr0) */
static float rotate(int angle, int ca, int cb, const float va[4], const float vb[4])
{
    float ra[4], rb[4];
    (void)angle;
    ftrv(va, ra);
    ftrv(vb, rb);
    memcpy(port_xmtrx + ca, ra, sizeof ra);
    memcpy(port_xmtrx + cb, rb, sizeof rb);
    return ra[0];
}

float pnd_nl_rotate_ax(int a) __asm__("nlRotateAX");
float pnd_nl_rotate_ax(int a)
{
    float sc[2];
    sa_fsca((uint32_t)a, sc);
    const float va[4] = {0.0f, sc[1], sc[0], 0.0f}, vb[4] = {0.0f, -sc[0], sc[1], 0.0f};
    return rotate(a, 4, 8, va, vb);
}

float pnd_nl_rotate_ay(int a) __asm__("nlRotateAY");
float pnd_nl_rotate_ay(int a)
{
    float sc[2];
    sa_fsca((uint32_t)a, sc);
    const float va[4] = {sc[1], 0.0f, -sc[0], 0.0f}, vb[4] = {sc[0], 0.0f, sc[1], 0.0f};
    return rotate(a, 0, 8, va, vb);
}

float pnd_nl_rotate_az(int a) __asm__("nlRotateAZ");
float pnd_nl_rotate_az(int a)
{
    float sc[2];
    sa_fsca((uint32_t)a, sc);
    const float va[4] = {sc[1], sc[0], 0.0f, 0.0f}, vb[4] = {-sc[0], sc[1], 0.0f, 0.0f};
    return rotate(a, 0, 4, va, vb);
}

/* nlTranslate(x, y, z): XMTRX's last column = XMTRX applied to (x, y, z, 1) */
void pnd_nl_translate(float x, float y, float z) __asm__("nlTranslate");
void pnd_nl_translate(float x, float y, float z)
{
    const float v[4] = {x, y, z, 1.0f};
    float r[4];
    ftrv(v, r);
    memcpy(port_xmtrx + 12, r, sizeof r);
}

/* nlLoadMatrix(m), nlGetMatrix(m): XMTRX from and to memory (0: the matrix stack's top); nlGetMatrix returns where */
void pnd_nl_load_matrix(uint32_t m) __asm__("nlLoadMatrix");
void pnd_nl_load_matrix(uint32_t m)
{
    if (!m)
        m = U32(NL_STACK_TOP);
    memcpy(port_xmtrx, (const void *)(uintptr_t)m, 64);
}

uint32_t pnd_nl_get_matrix(uint32_t m) __asm__("nlGetMatrix");
uint32_t pnd_nl_get_matrix(uint32_t m)
{
    if (!m)
        m = U32(NL_STACK_TOP);
    memcpy((void *)(uintptr_t)m, port_xmtrx, 64);
    return m;
}

/* nlMakeFastModelProjectMatrix: XMTRX = P x (V x XMTRX), V the matrix the pointer at 0x0C2B3208 names and P the one
   at 0x0C2B3410 (the library loads each into XMTRX in turn and sends the columns of what was there through it with
   four FTRVs). Here not for speed: the decomp's C of it loads V with each pair of floats the other way round (the
   library reads it with the SH-4's pair moves, which keep the singles' order: nlib.c's note at nlPushMatrix), so the
   product was another matrix. The one user is the modifier volumes' kernel (nlMvObjPut: the taxi's shadow), which the
   port's own renderer never drew: on a VR2 core the shadow lay turned and too far from the car (2026-12-10). Found by one call of nlMvObjPut run in the decomp's simulator from the port's memory: its matrix after
   this function is this product (1.8e-5 off, the floats' rounding), and the swapped one is nothing like it. Returns
   what the library leaves in FR0 (P's first element). */
float pnd_nl_fast_model_project(void) __asm__("nlMakeFastModelProjectMatrix");
float pnd_nl_fast_model_project(void)
{
    float a[16], x[16], t[16];
    memcpy(a, (const void *)(uintptr_t)U32(0x8C2B3208u), sizeof a);
    memcpy(x, port_xmtrx, sizeof x);
    for (int pass = 0; pass < 2; pass++) {
        if (PND_FAST)
            pnd_mul4_fast(a, x, t);
        else
            for (int c = 0; c < 4; c++)
                sa_ftrv(a, x + 4 * c, t + 4 * c);
        memcpy(x, t, sizeof x);
        if (pass == 0)
            memcpy(a, (const void *)(uintptr_t)0x8C2B3410u, sizeof a);
    }
    memcpy(port_xmtrx, x, sizeof x);
    return a[0];
}

void pnd_nl_transpose_matrix(void) __asm__("nlTransposeMatrix");
void pnd_nl_transpose_matrix(void)
{
    float t[16];
    memcpy(t, port_xmtrx, sizeof t);
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            port_xmtrx[4 * i + j] = t[4 * j + i];
}

/* nlCalcVector(v, out), nlCalcPoint(v, out): XMTRX applied to (v, 0) and to (v, 1), three elements out */
static void calc(uint32_t in, uint32_t out, float w)
{
    float v[4], r[4];
    memcpy(v, (const void *)(uintptr_t)in, 12);
    v[3] = w;
    ftrv(v, r);
    memcpy((void *)(uintptr_t)out, r, 12);
}

void pnd_nl_calc_vector(uint32_t in, uint32_t out) __asm__("nlCalcVector");
void pnd_nl_calc_vector(uint32_t in, uint32_t out) { calc(in, out, 0.0f); }

void pnd_nl_calc_point(uint32_t in, uint32_t out) __asm__("nlCalcPoint");
void pnd_nl_calc_point(uint32_t in, uint32_t out) { calc(in, out, 1.0f); }

/* nlUnitVector(v): v scaled to length 1 by FSRRA of its FIPR with itself; returns its length */
float port_fsrra(float);
float pnd_nl_unit_vector(uint32_t at) __asm__("nlUnitVector");
float pnd_nl_unit_vector(uint32_t at)
{
    float v[4], len;
    memcpy(v, (const void *)(uintptr_t)at, 12);
    v[3] = 0.0f;
    const float d = PND_FAST ? pnd_fipr_fast(v, v) : sa_fipr(v, v);
    const float k = port_fsrra(d);
    const float r[3] = {v[0] * k, v[1] * k, v[2] * k};
    memcpy((void *)(uintptr_t)at, r, 12);
#if defined(__arm__)
    __asm__("vsqrt.f32 %0, %1" : "=t"(len) : "t"(d));
#else
    len = __builtin_sqrtf(d);
#endif
    return len;
}

/* nlArcTan(x): the angle (65536 to a turn) by the library's continued fraction of 13 terms, a division each (0.8 ms of
   a slow frame on 2026-12-08: the traffic's steering). The same statements as the decomp's C; with PND_FAST_MATH
   the C library's arc tangent instead of the fraction (the angle differs by one unit in rare cases) */
int32_t pnd_nl_arctan(float x) __asm__("nlArcTan");
int32_t pnd_nl_arctan(float x)
{
    float u = 1.0f / x, f;
    if (!((x < 0.0f ? -x : x) > 1.0f))
        u = x;
    if (PND_FAST)
        f = atanf(u);
    else {
        float v = 0.0f;
        int t = 13;
        do {
            float d = (((float)(t << 1) + v) + 1.0f);
            v = ((((float)t * (float)t) * u) * u);
            v = (v / d);
            t--;
        } while (t >= 1);
        f = u / (v + 1.0f);
    }
    int32_t r = (int32_t)((((f + 6.28318501f) * 65536.0f) / 6.28318501f) + 0.5f) & 0xFFFF;
    if (x > 1.0f)
        return (uint16_t)(0x4000 - r);
    if (-1.0f > x)
        return (uint16_t)(0xC000 - r);
    return r;
}

/* The route table's scans (ct_speed14.py; navi_GetRouteTbl, src/gen_iw.c). kyakuInitStops (src/gen_zh.c) asks for
   the route from every passenger's place to each of that passenger's stops, about every 145 frames in the attract
   mode's demo: 585 calls of navi_GetRouteTbl in one frame on 2026-12-11, each with getNearLineIndex's whole scan of
   the nine route splines (180 points in all) for the passenger's place and again for the stop's, 16 of such a
   frame's 20 ms, and its V-blank lost. The same place is scanned for every one of a passenger's stops, and the same
   stop for many passengers.

   pnd_route_scan is that scan with its answers kept: for a spline and a position's three values it gives what
   getNearLineIndex gave before, as long as the spline's points are what they were then (their count, their address
   and every one of them compared at each call: a spline has some twenty points). Anything else is asked of the
   game's getNearLineIndex itself, so no answer is made here. nl_test.c's pnd_route_scan. */
float getNearLineIndex(int mode, int base, int n, int slot, int pos, float f4);

#define RT_SPLINES 9
#define RT_POINTS 64                    /* a spline with more points is not kept */
#define RT_PLACES 1024
static struct { uint32_t base; int n; float pts[RT_POINTS * 3]; } rt_spline[RT_SPLINES];
static uint32_t rt_gen = 1;             /* up when a spline's points are not what was kept: every answer then void */
static struct {
    uint32_t pos[3], gen, have;         /* the position's values, the answers' generation, which splines' are there */
    int32_t at[RT_SPLINES];
    float len[RT_SPLINES];
} rt_place[RT_PLACES];

/* getNearLineIndex(0, base, n, slot, pos) for the route spline k */
float pnd_route_scan(int k, int base, int n, int slot, int pos)
{
    if (k < 0 || k >= RT_SPLINES || n <= 0 || n > RT_POINTS)
        return getNearLineIndex(0, base, n, slot, pos, 0.0f);
    const float *q = (const float *)(uintptr_t)(uint32_t)base;
    if (rt_spline[k].base != (uint32_t)base || rt_spline[k].n != n || memcmp(rt_spline[k].pts, q, (size_t)n * 12) != 0) {
        rt_spline[k].base = (uint32_t)base, rt_spline[k].n = n;
        memcpy(rt_spline[k].pts, q, (size_t)n * 12);
        rt_gen++;
    }
    uint32_t p[3];
    memcpy(p, (const void *)(uintptr_t)(uint32_t)pos, sizeof p);
    uint32_t h = p[0] * 0x9E3779B1u ^ p[1] * 0x85EBCA77u ^ p[2] * 0xC2B2AE3Du;
    __typeof__(rt_place[0]) *e = &rt_place[(h ^ h >> 15) % RT_PLACES];
    if (e->gen != rt_gen || e->pos[0] != p[0] || e->pos[1] != p[1] || e->pos[2] != p[2]) {
        e->pos[0] = p[0], e->pos[1] = p[1], e->pos[2] = p[2];
        e->gen = rt_gen, e->have = 0;
    }
    if (!(e->have >> k & 1)) {
        int32_t at = 0;
        e->len[k] = getNearLineIndex(0, base, n, (int)(intptr_t)&at, pos, 0.0f);
        e->at[k] = at;
        e->have |= 1u << k;
    }
    *(volatile int32_t *)(uintptr_t)(uint32_t)slot = e->at[k];
    return e->len[k];
}
