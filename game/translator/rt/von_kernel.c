/* von_kernel.c (Virtual-On, 2026-12-27): the four loops of the game's 3D routines that take most of a fight's frame, in C
   written by hand after the SH-4's text, with its arithmetic and its results:

     0C024780  a model's points: turned, projected, lit                            (von_k_024780)
     0C024950  the same without light                                              (von_k_024950)
     0C024880  the same with a light routine of its own, 0C024DF4 (the select screen's)      (von_k_024880)
     0C025360  a part's strips, no clipping: to the tile accelerator               (von_k_025360)
     0C025CF0  the same for parts that cross the near plane or the screen's edge   (von_k_025cf0)

     0C023966  an angle from its tangent (a search through the sine table)         (von_k_023966)
     0C0246C0  whether a ball is on the screen                                     (von_k_0246c0)
     0C0245C2  the light and the eye turned into a part's own space                (von_k_0245c2)
     0C039B30  zlib's inflate_fast                                                 (von_k_039b30)
     0C0360D0  zlib's adler32                                                      (von_k_0360d0)
     8C060BF4  the film's cosine transform, the Dreamcast version's alone          (von_k_060bf4)

   Each is asked at the entry of the translated function (von_tr.py puts the call there) and returns 0, with nothing
   touched, where the case is not one it knows: the translation goes on. VON_NATIVE=0: never. What it leaves: RAM, the
   store queues, r0, r8-r15 and fr12-fr15 as the original does; not r1-r7, fr0-fr11, FPUL and T, which no caller reads. SH4_TR_CHECK with VON_NATIVE=1 compares exactly that (sh4_tr.c). */
#include "sh4_tr.h"
#if defined(SH4_TR)
#undef c                                         /* (sh4_core.h: the register file in the instructions' text) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__arm__) && defined(__ARM_NEON)
#include <arm_neon.h>
#define NEON 1
#endif

#include "von_worker.h"
extern struct sh4_regs sh4c;
extern u32 hw_sq_kept[2][8];
void hw_sq_flush_interp(u32 a);
void pvr_ta_write32(const u32 *w);
int pvr_ta_plain(void);
void pvr_ta_plain_sent(u32 n);
int pvr_ta_raw_on(void);
unsigned char *pnd_vr2_ta_next(u32 *room);
void pnd_vr2_ta_wrote(u32 n, u32 dropped);
/* The Dreamcast version (dcvo/, 2026-12-28) has the same library: its code and data lie 0xEBA0 lower (tools/samecode.py), but for the light's routine and the one that
   draws a part; its strips' colours are worked out by the same steps in another order, and the shine's power in a loop. G: an arcade address in the program at hand */
#ifdef PORT_DC
#define G(a) ((a) - 0xEBA0u + 0x80000000u)
#define LIGHT_AT 0x8C016246u
#define PART_LO 0x0C015918u
#define PART_HI 0x0C015A4Au
#define MSG_DISTANCE 0x8C19DBA0u
#define MSG_LITERAL 0x8C19DBB8u
#define CUT_FN tr_8c016e00
#define COUNT_KEPT(n) do { if ((n) > 0) put(0x8C016DA4u, (u32)(n)); } while (0)      /* (this version keeps how many points) */
#else
#define G(a) (a)
#define LIGHT_AT 0x0C024DF4u
#define PART_LO 0x0C024378u
#define PART_HI 0x0C0244B0u
#define MSG_DISTANCE 0x0C03FEA4u
#define MSG_LITERAL 0x0C03FEBCu
#define CUT_FN tr_0c0259a0
#define COUNT_KEPT(n) ((void)0)
#endif
#define GC(a) (G(a) & 0x1FFFFFFFu)               /* to compare with an address without its top bits */
void CUT_FN(void);

int von_native = -1;
static int on(void)
{
    if (__builtin_expect(von_native < 0, 0)) { const char *e = getenv("VON_NATIVE"); von_native = !e || atoi(e) != 0; }
    return von_native && !sh4c.sz && !sh4c.prec;
}

#define P(a) ((void *)SH4_RAMP(a))
#define W(a) (*(u32 *)P(a))
#define F(a) (*(float *)P(a))
#define put(a, v) do { u32 a_ = (a), v_ = (v); SH4_WLOG(a_, 4, v_); W(a_) = v_; } while (0)
#define putf(a, v) put(a, fbits(v))
static inline u32 fbits(float f) { u32 u; memcpy(&u, &f, 4); return u; }
static inline float dot4(const float *a, const float *b) { return SH4_FAST_V ? pnd_fipr_fast(a, b) : sa_fipr(a, b); }
static inline float fmac(float a, float b, float c) { return (float)((double)a * (double)b + (double)c); }
static inline s32 ftrc(float x) { return x >= 2147483648.0f ? 0x7FFFFFFF : x <= -2147483648.0f ? (s32)0x80000000 : (s32)x; }
#define VERTS 0x8CFC0000u                        /* the points worked out, 64 bytes each */

/* ---- the points ------------------------------------------------------------------------------------------------------ */
static int later(int lit, u32 stride);
static void now(void);
static int points(int lit, u32 stride)
{
    if (!on()) return 0;
    if (later(lit, stride)) return 1;
    const u32 list = sh4c.r[4], clipped_at = sh4c.r[5], mode = W(G(0x0C025760u));
    if (lit == 2 && ((sh4c.r[6] & 0x1FFFFFFFu) != (LIGHT_AT & 0x1FFFFFFFu) || !(mode & 1))) return 0;
    if (!SH4_RAM1(list) || !SH4_RAM1(clipped_at)) return 0;
    const s32 n = (s32)W(list + 8);
    if (n > 4096) return 0;
    COUNT_KEPT(n);
    const u32 *in = P(list + 12);
    u32 out = VERTS;
    const float near = F(G(0x0C02592Cu)), sx = F(G(0x0C025934u)), sy = -F(G(0x0C025938u)), ox = F(G(0x0C025968u)), oy = F(G(0x0C02596Cu)), amb = F(G(0x0C025768u));
    const float lx = F(G(0x0C02578Cu)), ly = F(G(0x0C025790u)), lz = F(G(0x0C025794u)), unit = bf(0x3B004020);
    const int dark = (mode & 2) != 0;
    const float ex = F(G(0x0C025730u)), ey = F(G(0x0C025734u)), ez = F(G(0x0C025738u));
    s32 clipped = 0;
    float Y = bf(sh4c.fr[2]);
#ifdef NEON
    const float *m = (const float *)sh4c.xf;
    const float32x4_t m0 = vld1q_f32(m), m1 = vld1q_f32(m + 4), m2 = vld1q_f32(m + 8), m3 = vld1q_f32(m + 12);
#endif
    for (s32 i = 0; i < n; i++, out += 64) {
        float v[4];
        const u32 normal = in[3];
        const float *at = (const float *)in;
        __builtin_prefetch(in + 16);
#ifdef NEON
        {
            const float32x4_t p = vld1q_f32((const float *)in);
            float32x4_t r = vmulq_lane_f32(m0, vget_low_f32(p), 0);
            r = vmlaq_lane_f32(r, m1, vget_low_f32(p), 1);
            r = vmlaq_lane_f32(r, m2, vget_high_f32(p), 0);
            r = vaddq_f32(r, m3);
            v[0] = vgetq_lane_f32(r, 0); v[1] = vgetq_lane_f32(r, 1); v[2] = vgetq_lane_f32(r, 2);
        }
#else
        {
            float p[4]; memcpy(p, in, 12); p[3] = 1.0f;
            if (SH4_FAST_V) pnd_ftrv_fast((const float *)sh4c.xf, p, v); else sa_ftrv((const float *)sh4c.xf, p, v);
        }
#endif
        in = (const u32 *)((const char *)in + stride);
        putf(out, v[0]); putf(out + 4, v[1]); putf(out + 8, v[2]);
        if (__builtin_expect(v[2] > near, 1)) {
            const float w = 1.0f / v[2];
            Y = fmac(w, v[1] * sy, oy);
            putf(out + 12, fmac(w, v[0] * sx, ox)); putf(out + 16, Y); putf(out + 20, w);
        } else { clipped++; putf(out + 12, 1.0f); putf(out + 16, Y); put(out + 20, 0); }   /* (what the registers held) */
        if (!lit) { putf(out + 40, amb); put(out + 44, 0); continue; }
        {
            const float nz = (float)((s32)(normal << 2) >> 22) * unit, ny = (float)((s32)(normal << 12) >> 22) * unit, nx = (float)((s32)(normal << 22) >> 22) * unit;
            const float a[4] = { nx, ny, nz, 0.0f }, b[4] = { lx, ly, lz, near };
            float d = dot4(a, b);
            float s = d * amb;
            putf(out + 40, s);
            if (lit == 2) {                      /* 0C024DF4: the light thrown back against the way to the eye */
                float shine = 0.0f;
                if (!dark) {
                    const float d2 = d + d;
                    const float r[4] = { fmac(d2, nx, -lx), fmac(d2, ny, -ly), fmac(d2, nz, -lz), at[0] }, e[4] = { ex - at[0], ey - at[1], ez - at[2], 0.0f };
                    float k = dot4(r, e);
                    Y = e[2];                    /* (fr2) */
                    if (k > 0.0f) {
                        k *= sa_fsrra(dot4(e, e));
                        shine = amb * k;
                        k *= k; k *= k; k *= k; k *= k;
                        shine *= k;
                    }
                }
                putf(out + 44, shine);
                continue;
            }
            if (dark || !(d > 0.0f)) d = 0.0f;
            d *= d; d *= d; d *= d; d *= d; d *= d; d *= d;
            putf(out + 44, s * d);
        }
    }
    if (clipped == n) clipped = -clipped;
    put(clipped_at, (u32)clipped);
    sh4c.fr[2] = fbits(Y);
    sh4c.r[0] = list + 12 + (n > 0 ? (u32)n * stride : 0);
    sh4_budget -= 12 + (n > 0 ? n : 0) * (lit ? 70 : 32);
    sh4c.pc = sh4c.pr;
    return 1;
}
int von_k_024780(void) { return points(1, 16); }
int von_k_024950(void) { return points(0, 16); }
int von_k_024880(void) { return points(2, 16); }

/* ---- a part on the second core (von_worker.c) ---------------------------------------------------------------------------
   0C024378 works a part's points out and then sends its strips, 0C025360 or 0C025CF0, and nothing else reads the points. So
   the points of a part are only noted here (later), and go with the strips as one job when 0C025360 or 0C025CF0 is asked
   for them; whatever else wants them has them worked out first (now). The near plane's test is made
   here at once, with the same sums: the caller asks for the count.
   Not left as the original leaves it: the points at 8CFC0000, the strip's colours at 0C025640-7C (each strip sets its own
   before they are read: kinds for which that is not so stay here), and the list's write address, which goes on by the
   header alone (its last bits only choose the store queue) */
struct pjob {
    float m[16];
    u32 list, stride, mode;
    s32 n, lit, gone;                            /* gone: how many lie behind the near plane */
    float near, sx, sy, ox, oy, amb, lx, ly, lz, ex, ey, ez, rz;
};
struct sjob { u32 list, cut, kind, b970, c974, c640; float su, sv, least[3], scale[3], shine[3]; };
struct mjob { struct pjob p; struct sjob s; u32 sum, pr; };
_Static_assert(sizeof(struct mjob) <= VON_JOB_MAX, "VON_JOB_MAX");
static struct pjob noted;
static int is_noted;

static s32 behind(const struct pjob *p)          /* how many points lie behind the near plane */
{
    const float *in = P(p->list + 12);
    s32 k = 0;
#ifdef NEON
    const float32x4_t near = vdupq_n_f32(p->near), t = vdupq_n_f32(p->m[14]);
    const float32x2_t xy = { p->m[2], p->m[6] }, z = { p->m[10], 0 };
    uint32x4_t all = vdupq_n_u32(0);
    s32 i = 0;
    for (; i + 4 <= p->n; i += 4, in += 16) {
        __builtin_prefetch(in + 32);
        const float32x4x4_t q = vld4q_f32(in);
        float32x4_t r = vmulq_lane_f32(q.val[0], xy, 0);
        r = vmlaq_lane_f32(r, q.val[1], xy, 1);
        r = vmlaq_lane_f32(r, q.val[2], z, 0);
        all = vaddq_u32(all, vmvnq_u32(vcgtq_f32(vaddq_f32(r, t), near)));     /* -1 each */
    }
    k = -(s32)(vgetq_lane_u32(all, 0) + vgetq_lane_u32(all, 1) + vgetq_lane_u32(all, 2) + vgetq_lane_u32(all, 3));
    for (; i < p->n; i++, in += 4) {
        const float32x4_t q = vld1q_f32(in);
        float32x4_t r = vmulq_lane_f32(vld1q_f32(p->m), vget_low_f32(q), 0);
        r = vmlaq_lane_f32(r, vld1q_f32(p->m + 4), vget_low_f32(q), 1);
        r = vmlaq_lane_f32(r, vld1q_f32(p->m + 8), vget_high_f32(q), 0);
        r = vaddq_f32(r, vld1q_f32(p->m + 12));
        if (!(vgetq_lane_f32(r, 2) > p->near)) k++;
    }
#else
    for (s32 i = 0; i < p->n; i++, in += 4) {
        float q[4], v[4]; memcpy(q, in, 12); q[3] = 1.0f;
        if (SH4_FAST_V) pnd_ftrv_fast(p->m, q, v); else sa_ftrv(p->m, q, v);
        if (!(v[2] > p->near)) k++;
    }
#endif
    return k;
}
static int later(int lit, u32 stride)
{
#ifdef SH4_TR_CHECK
    return 0;
#endif
    is_noted = 0;                                /* (0C024378 drops a part all of whose points are behind) */
    if (von_muted || !von_worker_on()) return 0;
    const u32 pr = sh4c.pr & 0x1FFFFFFFu, list = sh4c.r[4], at = sh4c.r[5];
    if (pr < PART_LO || pr >= PART_HI || stride != 16) return 0;
    struct pjob *p = &noted;
    p->mode = W(G(0x0C025760u));
    if (lit == 2 && ((sh4c.r[6] & 0x1FFFFFFFu) != (LIGHT_AT & 0x1FFFFFFFu) || !(p->mode & 1))) return 0;
    if (!SH4_RAM1(list) || !SH4_RAM1(at)) return 0;
    p->n = (s32)W(list + 8);
    if (p->n <= 0 || p->n > 4096) return 0;
    memcpy(p->m, sh4c.xf, 64);
    p->list = list; p->stride = stride; p->lit = lit;
    p->near = F(G(0x0C02592Cu));
    p->gone = behind(p);
    p->rz = F(G(0x0C025928u));
    p->sx = F(G(0x0C025934u)); p->sy = -F(G(0x0C025938u)); p->ox = F(G(0x0C025968u)); p->oy = F(G(0x0C02596Cu)); p->amb = F(G(0x0C025768u));
    p->lx = F(G(0x0C02578Cu)); p->ly = F(G(0x0C025790u)); p->lz = F(G(0x0C025794u));
    p->ex = F(G(0x0C025730u)); p->ey = F(G(0x0C025734u)); p->ez = F(G(0x0C025738u));
    is_noted = 1;
    COUNT_KEPT(p->n);
    put(at, (u32)(p->gone == p->n ? -p->gone : p->gone));
    sh4c.r[0] = list + 12 + (u32)p->n * stride;
    sh4_budget -= 12 + p->n * (lit ? 70 : 32);
    sh4c.pc = sh4c.pr;
    return 1;
}
/* the noted points worked out here after all, where the original leaves them */
static void now(void)
{
    if (!is_noted) return;
    is_noted = 0;
    const struct sh4_regs was = sh4c;
    const int budget = sh4_budget, muted = von_muted;
    memcpy(sh4c.xf, noted.m, 64);
    sh4c.r[4] = noted.list; sh4c.r[5] = VERTS - 32; sh4c.r[6] = LIGHT_AT;
    const u32 kept = W(VERTS - 32);
    von_muted = 1;
    points(noted.lit, noted.stride);
    von_muted = muted;
    W(VERTS - 32) = kept;
    const u32 y = sh4c.fr[2];
    sh4c = was;
    sh4c.fr[2] = y;
    sh4_budget = budget;
}

/* the worker's: struct mjob's points (on the screen x, y, 1/z, or 0 behind the near plane; light, shine; before the eye x, y, z), then its strips, as points() and
   von_k_025360 have them, from the job's own copy of the game's values */
enum { SX, SY, SW, LIGHT, SHINE, VX, VY, VZ };
static __attribute__((aligned(32))) float wp[4096][8];
static void wpoints(const struct pjob *p)
{
    const u32 *in = P(p->list + 12);
    const float unit = bf(0x3B004020);
    const int dark = (p->mode & 2) != 0;
    float *o = wp[0];
#ifdef NEON
    const float32x4_t m0 = vld1q_f32(p->m), m1 = vld1q_f32(p->m + 4), m2 = vld1q_f32(p->m + 8), m3 = vld1q_f32(p->m + 12);
#endif
    for (s32 i = 0; i < p->n; i++, o += 8, in += 4) {
        float v[4];
        const u32 normal = in[3];
        const float *at = (const float *)in;
        __builtin_prefetch(in + 16);
#ifdef NEON
        const float32x4_t q = vld1q_f32(at);
        float32x4_t r = vmulq_lane_f32(m0, vget_low_f32(q), 0);
        r = vmlaq_lane_f32(r, m1, vget_low_f32(q), 1);
        r = vmlaq_lane_f32(r, m2, vget_high_f32(q), 0);
        r = vaddq_f32(r, m3);
        v[0] = vgetq_lane_f32(r, 0); v[1] = vgetq_lane_f32(r, 1); v[2] = vgetq_lane_f32(r, 2);
#else
        float q[4]; memcpy(q, in, 12); q[3] = 1.0f;
        if (SH4_FAST_V) pnd_ftrv_fast(p->m, q, v); else sa_ftrv(p->m, q, v);
#endif
        o[VX] = v[0]; o[VY] = v[1]; o[VZ] = v[2];
        if (__builtin_expect(v[2] > p->near, 1)) {
            const float w = 1.0f / v[2];
            o[SX] = fmac(w, v[0] * p->sx, p->ox); o[SY] = fmac(w, v[1] * p->sy, p->oy); o[SW] = w;
        } else o[SX] = o[SY] = o[SW] = 0.0f;
        if (!p->lit) { o[3] = p->amb; o[4] = 0.0f; continue; }
        const float nz = (float)((s32)(normal << 2) >> 22) * unit, ny = (float)((s32)(normal << 12) >> 22) * unit, nx = (float)((s32)(normal << 22) >> 22) * unit;
        const float a[4] = { nx, ny, nz, 0.0f }, b[4] = { p->lx, p->ly, p->lz, p->near };
        float d = dot4(a, b);
        const float s = d * p->amb;
        o[3] = s;
        if (p->lit == 2) {
            float shine = 0.0f;
            if (!dark) {
                const float d2 = d + d;
                const float t[4] = { fmac(d2, nx, -p->lx), fmac(d2, ny, -p->ly), fmac(d2, nz, -p->lz), at[0] }, e[4] = { p->ex - at[0], p->ey - at[1], p->ez - at[2], 0.0f };
                float k = dot4(t, e);
                if (k > 0.0f) {
                    k *= sa_fsrra(dot4(e, e));
                    shine = p->amb * k;
                    k *= k; k *= k; k *= k; k *= k;
                    shine *= k;
                }
            }
            o[4] = shine;
            continue;
        }
        if (dark || !(d > 0.0f)) d = 0.0f;
        d *= d; d *= d; d *= d; d *= d; d *= d; d *= d;
        o[4] = s * d;
    }
}

/* ---- small ones ------------------------------------------------------------------------------------------------------ */
int von_k_023966(void)
{
    static float tangent[16384];
    static int made;
    if (!on()) return 0;
    if (!made) {                                 /* FSCA's quotients, as the search works them out each time */
        for (u32 i = 0; i < 16384; i++) { float sc[2]; sa_fsca(i, sc); tangent[i] = sc[0] / sc[1]; }
        made = 1;
    }
    const float f = bf(sh4c.fr[4]), x = bf(sh4c.fr[4] & 0x7FFFFFFFu);
    s32 a = 0, b = 16384, r = b;
    if (!(x > tangent[16383]))
        do {
            r = (a + b) >> 1;
            const float t = r < 16384 ? tangent[r] : tangent[16383];
            if (x > t) a = r + 1; else b = r - 1;
            if (x == t) break;
        } while (b >= a);
    if (!(f > 0.0f)) r = -r;
    sh4c.r[0] = (u32)r << 16;
    sh4_budget -= 200;
    sh4c.pc = sh4c.pr;
    return 1;
}
/* fr4: its radius; the matrix: where it is. r0: 0 no, 1 yes, 2 yes and through the near plane */
int von_k_0246c0(void)
{
    if (!on()) return 0;
    sh4c.xf[3] = sh4c.xf[7] = sh4c.xf[11] = 0;
    const float *m = (const float *)sh4c.xf;
    float l = dot4(m, m), t = dot4(m + 4, m + 4);
    const float u = dot4(m + 8, m + 8), near = F(G(0x0C02592Cu));
    u32 in = 0;
    if (t > l) l = t;
    if (u > l) l = u;
    const float r = bf(sh4c.fr[4]) * sqrtf(l), x = m[12], y = m[13], z = m[14];
    if (!(near > z + r)) {
        const float w = 1.0f / (z + r), sx = F(G(0x0C025934u)) * w, sy = F(G(0x0C025938u)) * w, ox = F(G(0x0C025968u)), oy = F(G(0x0C02596Cu));
        if (!(F(G(0x0C025958u)) > fmac(sx, x + r, ox)) && F(G(0x0C025960u)) > fmac(sx, x - r, ox) &&
            !(F(G(0x0C02595Cu)) > fmac(sy, y + r, oy)) && F(G(0x0C025964u)) > fmac(sy, y - r, oy))
            in = near > z - r ? 2 : 1;
    }
    sh4c.r[0] = in;
    sh4_budget -= 60;
    sh4c.pc = sh4c.pr;
    return 1;
}
int von_k_0245c2(void)
{
    if (!on() || !(W(G(0x0C025984u)) & 1)) return 0;
    const float *m = (const float *)sh4c.xf;
    float t[4], n[4];
    sh4c.xf[3] = sh4c.xf[7] = sh4c.xf[11] = 0;
    memcpy(t, m + 12, 16);
    putf(G(0x0C025738u), -dot4(m + 8, t)); putf(G(0x0C025734u), -dot4(m + 4, t)); putf(G(0x0C025730u), -dot4(m, t));
    const float l[4] = { F(G(0x0C025774u)), F(G(0x0C025778u)), F(G(0x0C02577Cu)), 0.0f };
    n[0] = dot4(m, l); n[1] = dot4(m + 4, l); n[2] = dot4(m + 8, l); n[3] = 0.0f;
    const float k = sa_fsrra(dot4(n, n));
    putf(G(0x0C025794u), n[2] * k); putf(G(0x0C025790u), n[1] * k); putf(G(0x0C02578Cu), n[0] * k);
    sh4c.r[0] = W(G(0x0C025984u));
    sh4_budget -= 50;
    sh4c.pc = sh4c.pr;
    return 1;
}

/* ---- the vertices out -------------------------------------------------------------------------------------------------
   The original fills a store queue and flushes it, vertex by vertex. Here they gather in a buffer and go to the core's
   place in one copy (pvr.c, pnd_vr2.c: the plain way), or each the way a flush takes where the plain way does not hold */
#define HOLD 32
static struct { u32 w[HOLD][8]; } __attribute__((aligned(32))) hold;
struct out { u32 a; int n; u32 total; int plain; };
static __attribute__((noinline)) void out_send(struct out *o)
{
    const int n = o->n;
    if (!n) return;
#ifdef SH4_TR_CHECK
    if (sh4_wlog_on) { u32 a = o->a - 32u * (u32)n; for (int i = 0; i < n * 8; i++) sh4_wlog(a + 4u * (u32)i, 4, hold.w[0][i]); }
#endif
    o->n = 0; o->total += (u32)n;
    u32 room;
    unsigned char *d;
    if (o->plain && von_put(hold.w, 32u * (u32)n)) { if (!von_muted) pvr_ta_plain_sent((u32)n); }
    else if (von_muted) von_put(hold.w, 32u * (u32)n);
    else if (o->plain && (d = pnd_vr2_ta_next(&room)) && room >= (u32)n) {
        pvr_ta_plain_sent((u32)n);
#ifdef NEON
        const u32 *s = hold.w[0];
        for (int i = 0; i < n; i++, s += 8, d += 32) { __builtin_prefetch(s + 16); uint32x4x2_t q = { { vld1q_u32(s), vld1q_u32(s + 4) } }; vst1q_u32((u32 *)d, q.val[0]); vst1q_u32((u32 *)(d + 16), q.val[1]); }
#else
        memcpy(d, hold.w, 32 * (size_t)n);
#endif
        pnd_vr2_ta_wrote((u32)n, 0);
    } else for (int i = 0; i < n; i++) pvr_ta_write32(hold.w[i]);
    /* the queues as the last two flushes leave them */
    for (int i = n > 2 ? n - 2 : 0; i < n; i++) memcpy(hw_sq_kept[((o->a >> 5) - (u32)(n - i)) & 1], hold.w[i], 32);
}
static inline u32 *out_next(struct out *o)
{
    if (__builtin_expect(o->n == HOLD, 0)) out_send(o);
    o->a += 32;
    return hold.w[o->n++];
}
/* the part's header (0C025700: where the list's write address is kept, and the header) */
static int out_begin(struct out *o, u32 *kept_at)
{
    u32 at = W(G(0x0C025700u)), head = W(G(0x0C025704u));
    if (!SH4_RAM1(at) || !SH4_RAM1(head)) return 0;
    at += (u32)(((s32)W(head) >> 24) & 7) * 4;
    u32 a = W(at), q = a >> 24;
    if ((q & 0x1C) != 0x10 || (a & 0x01800000u) || (a & 31)) return 0;
    a = (a & 0x03FFFFFFu) | 0xE0000000u;
    wr(0xFF000038u, 4, q); wr(0xFF00003Cu, 4, q);
    for (u32 i = 0; i < 4; i++) { u32 v = W(head + 4 * i); SH4_WLOG(a + 4 * i, 4, v); hw_sq_kept[(a >> 5) & 1][i] = v; }
    hw_sq_flush_interp(a);
    o->a = a + 32; o->n = 0; o->total = 0;
    o->plain = pvr_ta_plain() && !pvr_ta_raw_on();
    *kept_at = at;
    return 1;
}
static void out_end(struct out *o, u32 kept_at)
{
    out_send(o);
    u32 v = (W(kept_at) & 0xFC000000u) + (o->a & 0x0FFFFFFFu);
    put(kept_at, v);
    sh4c.r[0] = v;
    sh4c.pc = sh4c.pr;
}
#define VERTEX 0xE0000000u
#define VERTEX_LAST 0xF0000000u

/* 0C0254A0, without bit 3 of the flags: the strip's colour */
static inline void colour(u32 flags, u32 strip)
{
    u32 c1;
    const u32 b = W(G(0x0C02597Cu));                 /* 0C025970 + 12: bytes 13 and 14 */
    if (((b >> 8) & 255) == 1 && (b & 0x20000u)) c1 = W(G(0x0C025974u)); else c1 = W(strip + 4);
    if (!(flags & 32)) {
        SH4_WLOG(G(0x0C025640u), 1, c1); *(unsigned char *)P(G(0x0C025640u)) = (unsigned char)c1;
        put(G(0x0C025648u), W(G(0x0C02594Cu))); put(G(0x0C025658u), W(G(0x0C025950u))); put(G(0x0C025668u), W(G(0x0C025954u)));
        return;
    }
    const u32 s = *(const uint16_t *)P(G(0x0C025640u));
    float f = F(G(0x0C025768u)) * 255.0f, top = F(G(0x0C02594Cu));
    if (!(f > top)) f = top;                     /* the least light */
    const u32 k = (u32)ftrc(f);
    put(G(0x0C02567Cu), (s >> 8) << 24);
    c1 = (c1 << 8) | k; c1 = (c1 << 8) | k; c1 = (c1 << 8) | k;
    put(G(0x0C025678u), c1);
}
/* how a vertex gets its two colours: the strip's own (0C0250EE, 0C0250FE), the point's light in grey (0C025040, 0C025060),
   the point's light times the strip's colours (0C024FA0). 0C024F80 (the same as 0C024FA0 for cut
   triangles; a tenth of a close scene's frame, found once the profiler sampled the game thread alone). 0C024EC0 and 0C024EE0
   look alike too, but no run ever came by them, so they stay with the translation */
enum { FLAT, GREY, TINT };
struct col { u32 c6, c7; float top[3], scale[3], shine[3]; };
static inline void colours(struct col *k, int kind)
{
    if (kind == FLAT) { k->c6 = W(G(0x0C025678u)); k->c7 = W(G(0x0C02567Cu)); return; }
    const u32 s = (u32)(s32)*(const short *)P(G(0x0C025640u));
    k->c6 = s; k->c7 = (s & 0xFFFF0000u) | (s >> 8 & 255) | (s & 255) << 8;
    for (int i = 0; i < (kind == TINT ? 3 : 1); i++) { k->top[i] = F(G(0x0C025648u) + 16 * i); k->scale[i] = F(G(0x0C02564Cu) + 16 * i); k->shine[i] = F(G(0x0C025650u) + 16 * i); }
}
static inline __attribute__((always_inline)) void shade(u32 *w, const u32 *v, const struct col *k, int kind)
{
    w[1] = v[3]; w[2] = v[4]; w[3] = v[5];
    if (kind == FLAT) { w[6] = k->c6; w[7] = k->c7; return; }
    const float d = *(const float *)(v + 10), s = *(const float *)(v + 11);
    u32 a = k->c6, b = k->c7;
    if (kind == GREY) {
        float f = d * 255.0f;
        if (!(f > k->top[0])) f = k->top[0];
        const u32 i = (u32)ftrc(f), p = (u32)ftrc(s * 255.0f) >> 1;
        a = a << 8 | i; a = a << 8 | i; a = a << 8 | i;
        b = b << 8 | p; b = b << 8 | p; b = b << 8 | p;
    } else for (int i = 0; i < 3; i++) {
        float f = d * k->scale[i];
        if (!(f > k->top[i])) f = k->top[i];
        a = a << 8 | (u32)ftrc(f); b = b << 8 | (u32)ftrc(s * k->shine[i]);
    }
    w[6] = a; w[7] = b;
}
static inline int facing(const u32 *a, const u32 *b, const u32 *c)     /* 0C025464: T */
{
    const float *p = (const float *)a + 3, *q = (const float *)b + 3, *r = (const float *)c + 3;
    return 0.0f > fmac(q[0] - p[0], r[1] - q[1], (p[1] - q[1]) * (r[0] - q[0]));
}

/* the strips of `list` from the points at VERTS; the cycles they count for */
static int strips(struct out *o, u32 list, u32 flags, int kind)
{
    s32 n = (s32)W(list);
    const float su = F(G(0x0C025728u)), sv = F(G(0x0C02572Cu));
    const char *base = P(VERTS), *s = P(list + 4);
    int count = 0;
    do {
        s32 k = *(const short *)(s + 14);
        const short *ix = (const short *)(s + 16);
        const int two_sided = s[13] & 2;
        const u32 strip = (u32)(uintptr_t)s;
        s += 16 + 6 * k + ((k & 1) ? 2 : 0);
        __builtin_prefetch(s);
        count += 30;
#define AT(i) ((const u32 *)(base + (s32)(i) * 64))
        if (!two_sided && !facing(AT(ix[0]), AT(ix[3]), AT(ix[6]))) continue;
        colour(flags, strip);
        if (k <= 0) k = 0x10000;                 /* (never seen: the original's loop counts down to 0) */
        count += 45 * k;
        struct col tone; colours(&tone, kind);
#define STRIP(KIND) do { \
            const u32 *v = AT(ix[0]); \
            u32 *w = out_next(o); \
            w[0] = k == 1 ? VERTEX_LAST : VERTEX; \
            shade(w, v, &tone, KIND); \
            ((float *)w)[4] = (float)(s32)(uint16_t)ix[1] * su; ((float *)w)[5] = (float)(s32)(uint16_t)ix[2] * sv; \
            ix += 3; \
        } while (--k)
        if (kind == GREY) STRIP(GREY); else if (kind == FLAT) STRIP(FLAT); else STRIP(TINT);
    } while (--n);
    return count;
}
#undef STRIP
/* 0C025B02: where the way from p, before the near plane, to q, behind it, meets the plane */
struct corner { float v[8], u, t; };
static void meet(struct corner *o, const struct corner *p, const struct corner *q, const struct pjob *j)
{
    const float t = (j->near - p->v[VZ]) / (q->v[VZ] - p->v[VZ]);
    o->v[VZ] = j->near;
    o->v[VY] = fmac(t, q->v[VY] - p->v[VY], p->v[VY]); o->v[VX] = fmac(t, q->v[VX] - p->v[VX], p->v[VX]);
    o->v[SW] = j->rz;
    o->v[SY] = fmac(j->rz, o->v[VY] * j->sy, j->oy); o->v[SX] = fmac(j->rz, o->v[VX] * j->sx, j->ox);
    o->u = fmac(t, q->u - p->u, p->u); o->t = fmac(t, q->t - p->t, p->t);
    o->v[LIGHT] = fmac(t, q->v[LIGHT] - p->v[LIGHT], p->v[LIGHT]); o->v[SHINE] = fmac(t, q->v[SHINE] - p->v[SHINE], p->v[SHINE]);
}
static inline int wfacing(const float *a, const float *b, const float *c)
{
    return 0.0f > fmac(b[SX] - a[SX], c[SY] - b[SY], (a[SY] - b[SY]) * (c[SX] - b[SX]));
}
/* 0C0259A0: a triangle's corners before the plane, in order, to l; how many. c[3], c[4]: room for new ones */
static int cut(struct corner *c, const struct corner **l, const struct pjob *j)
{
    struct corner *a = c, *b = c + 1, *d = c + 2, *n = c + 3, *o = c + 4;
#define TO(...) do { const struct corner *t_[] = { __VA_ARGS__ }; memcpy(l, t_, sizeof t_); return (int)(sizeof t_ / sizeof *t_); } while (0)
    switch ((a->v[SW] == 0.0f) << 2 | (b->v[SW] == 0.0f) << 1 | (d->v[SW] == 0.0f)) {
    case 0: TO(a, b, d);
    case 1: meet(n, a, d, j); meet(o, b, d, j); TO(a, b, n, o);
    case 2: meet(n, a, b, j); meet(o, d, b, j); TO(a, n, d, o);
    case 3: meet(n, a, b, j); meet(o, a, d, j); TO(a, n, o);
    case 4: meet(n, b, a, j); meet(o, d, a, j); TO(n, b, o, d);
    case 5: meet(n, b, a, j); meet(o, b, d, j); TO(n, b, o);
    case 6: meet(n, d, a, j); meet(o, d, b, j); TO(n, o, d);
    }
#undef TO
    return 0;
}
/* (the check's: a part's bytes, points and strips, summed when it is sent and when the worker has read it) */
static u32 part_sum(u32 points, s32 n, u32 list, u32 *bytes)
{
    const char *s = P(list + 4);
    for (s32 i = *(const s32 *)P(list); i > 0; i--) { const s32 m = *(const short *)(s + 14); s += 16 + 6 * m + ((m & 1) ? 2 : 0); }
    u32 h = 0;
    for (const u32 *w = P(points + 12); w < (const u32 *)P(points + 12 + 16 * (u32)n); w++) h = (h << 1 | h >> 31) ^ *w;
    for (const uint16_t *w = P(list); w < (const uint16_t *)s; w++) h = (h << 1 | h >> 31) ^ *w;
    *bytes = (u32)(s - (const char *)P(list));
    return h;
}
/* the worker's strips */
uint32_t von_model_run(const void *job)
{
    const struct mjob *j = job;
    const struct sjob *q = &j->s;
    static __attribute__((aligned(32))) u32 w[HOLD][8];
    u32 total = 0, k = 0;
    wpoints(&j->p);
    const char *s = P(q->list);
    s32 n = *(const s32 *)s;
    s += 4;
    const int own = ((q->b970 >> 8) & 255) == 1 && (q->b970 & 0x20000u), kind = (int)q->kind;
    struct col tone;
    memcpy(tone.top, q->least, 12); memcpy(tone.scale, q->scale, 12); memcpy(tone.shine, q->shine, 12);
    float f = j->p.amb * 255.0f;
    if (!(f > q->least[0])) f = q->least[0];
    const u32 grey = (u32)ftrc(f);
    do {
        s32 m = *(const short *)(s + 14);
        const short *ix = (const short *)(s + 16);
        const int two_sided = s[13] & 2;
        u32 c1 = own ? q->c974 : *(const u32 *)(s + 4);
        s += 16 + 6 * m + ((m & 1) ? 2 : 0);
        __builtin_prefetch(s);
        if (!q->cut && !two_sided) {
            const float *a = wp[ix[0]], *b = wp[ix[3]], *c = wp[ix[6]];
            if (!(0.0f > fmac(b[0] - a[0], c[1] - b[1], (a[1] - b[1]) * (c[0] - b[0])))) continue;
        }
        if (kind == FLAT) {
            c1 = c1 << 8 | grey; c1 = c1 << 8 | grey; c1 = c1 << 8 | grey;
            tone.c6 = c1; tone.c7 = (q->c640 >> 8 & 255) << 24;
        } else {
            const u32 half = (u32)(s32)(short)((q->c640 & 0xFF00u) | (c1 & 255));
            tone.c6 = half; tone.c7 = (half & 0xFFFF0000u) | (half >> 8 & 255) | (half & 255) << 8;
        }
        if (q->cut) {                            /* 0C025CF0: triangle by triangle */
            int test = !two_sided;
            for (s32 i = 0; i < m - 2; i++, ix += 3) {
                struct corner c[5];
                const struct corner *l[4];
                for (int e = 0; e < 3; e++) {
                    memcpy(c[e].v, wp[ix[3 * e]], 32);
                    c[e].u = (float)(s32)(uint16_t)ix[3 * e + 1]; c[e].t = (float)(s32)(uint16_t)ix[3 * e + 2];
                }
                /* (the original keeps the texture's place with the point: a corner's of the same point, the last one's) */
                if (ix[0] == ix[3]) c[0].u = c[1].u, c[0].t = c[1].t;
                if (ix[3] == ix[6]) c[1].u = c[2].u, c[1].t = c[2].t;
                if (ix[0] == ix[6]) c[0].u = c[2].u, c[0].t = c[2].t;
                const int many = cut(c, l, &j->p);
                if (!many) continue;
                if (test) {
                    if (!((wfacing(l[0]->v, l[1]->v, l[2]->v) ^ i) & 1)) break;
                    test = 0;
                }
                for (int e = 0; e < many; e++) {
                    if (k == HOLD) { von_emit(w[0], k); total += k; k = 0; }
                    u32 *o = w[k++], x[12];
                    memcpy(x + 3, l[e]->v, 12); memcpy(x + 10, l[e]->v + 3, 8);
                    o[0] = e == many - 1 ? VERTEX_LAST : VERTEX;
                    if (kind == GREY) shade(o, x, &tone, GREY); else if (kind == FLAT) shade(o, x, &tone, FLAT); else shade(o, x, &tone, TINT);
                    ((float *)o)[4] = l[e]->u * q->su; ((float *)o)[5] = l[e]->t * q->sv;
                }
            }
            continue;
        }
        if (m <= 0) m = 0x10000;
#define STRIP(KIND) do { \
            const float *v = wp[ix[0]]; \
            if (k == HOLD) { von_emit(w[0], k); total += k; k = 0; } \
            u32 *o = w[k++], x[12]; \
            memcpy(x + 3, v, 12); memcpy(x + 10, v + 3, 8); \
            o[0] = m == 1 ? VERTEX_LAST : VERTEX; \
            shade(o, x, &tone, KIND); \
            ((float *)o)[4] = (float)(s32)(uint16_t)ix[1] * q->su; ((float *)o)[5] = (float)(s32)(uint16_t)ix[2] * q->sv; \
            ix += 3; \
        } while (--m)
        if (kind == GREY) STRIP(GREY); else if (kind == FLAT) STRIP(FLAT); else STRIP(TINT);
#undef STRIP
    } while (--n);
    if (k) von_emit(w[0], k);
    if (von_check) {
        u32 b; static int told;
        if (part_sum(j->p.list, j->p.n, q->list, &b) != j->sum && told++ < 40)
            fprintf(stderr, "von_worker check: rewritten meanwhile: points %08X (%d), strips %08X (%u bytes), from %08X\n", j->p.list, j->p.n, q->list, b, j->pr);
    }
    { extern unsigned long von_st_jobs, von_st_points, von_st_lit[3], von_st_verts; von_st_jobs++, von_st_points += (unsigned long)j->p.n, von_st_lit[j->p.lit] += (unsigned long)j->p.n, von_st_verts += total + k; }
    return total + k;
}
/* 0C025360, or 0C025CF0 (is_cut), with points noted: the header now, the rest as a job. 0: not this way */
static int cut_strips(struct out *o, u32 list, u32 flags, int kind);
static int send_later(u32 list, u32 flags, int kind, int is_cut)
{
    if (!is_cut && noted.gone) return 0;
    if ((kind == FLAT) != ((flags & 32) != 0) || !(pvr_ta_plain() || von_check) || pvr_ta_raw_on()) return 0;
    struct out o; u32 kept_at;
    if (!out_begin(&o, &kept_at)) return 0;
    struct mjob *j = von_job();
    struct sjob *q = &j->s;
    memcpy(&j->p, &noted, sizeof noted);
    q->list = list; q->cut = (u32)is_cut; q->kind = (u32)kind;
    q->b970 = W(G(0x0C02597Cu)); q->c974 = W(G(0x0C025974u)); q->c640 = *(const uint16_t *)P(G(0x0C025640u));
    q->su = F(G(0x0C025728u)); q->sv = F(G(0x0C02572Cu));
    for (int i = 0; i < 3; i++) { q->least[i] = F(G(0x0C02594Cu) + 4 * i); q->scale[i] = F(G(0x0C02564Cu) + 16 * i); q->shine[i] = F(G(0x0C025650u) + 16 * i); }
    if (von_check) { u32 b; j->sum = part_sum(noted.list, noted.n, list, &b); j->pr = W(sh4c.r[15] + 8); }
    von_job_send();
    sh4_budget -= 60 * noted.n;
    if (von_check) {                             /* the same here, to the frame's copy only */
        const struct sh4_regs was = sh4c;
        o.plain = pvr_ta_plain();
        now();
        von_muted = 1;
        if (is_cut) cut_strips(&o, list, flags, kind); else strips(&o, list, flags, kind);
        out_send(&o);
        von_muted = 0;
        sh4c = was;
    }
    is_noted = 0;
    put(kept_at, (W(kept_at) & 0xFC000000u) + (o.a & 0x0FFFFFFFu));
    sh4c.r[0] = W(kept_at);
    sh4c.pc = sh4c.pr;
    return 1;
}
/* 0C025360(strips, vertex routine) */
int von_k_025360(void)
{
    if (!on()) { now(); return 0; }
    const u32 list = sh4c.r[4], how = sh4c.r[5] & 0x1FFFFFFFu, flags = W(G(0x0C025988u));
    const int kind = how == GC(0x0C025060u) ? GREY : how == GC(0x0C0250FEu) ? FLAT : how == GC(0x0C024FA0u) ? TINT : -1;
    if (kind < 0 || !SH4_RAM1(list) || (flags & 8)) { now(); return 0; }
    if ((s32)W(list) <= 0) { now(); sh4c.pc = sh4c.pr; return 1; }
    if (is_noted && send_later(list, flags, kind, 0)) return 1;
    now();
    struct out o; u32 kept_at;
    if (!out_begin(&o, &kept_at)) return 0;
    const int count = strips(&o, list, flags, kind);
    out_end(&o, kept_at);
    sh4_budget -= count;
    return 1;
}

/* (0C0259D8 would drop a triangle whose points lie beyond one edge of the screen together, but its last loop shifts the
   points' bits out once too often and never finds one: it answers 3, or 4, always. So no test here) */

/* 0C025CF0(strips, vertex routine): triangle by triangle, those through the near plane cut by 0C0259A0 */
static int cut_strips(struct out *o, u32 list, u32 flags, int kind)
{
    const u32 sp = sh4c.r[15];
    s32 n = (s32)W(list);
    const float su = F(G(0x0C025728u)), sv = F(G(0x0C02572Cu));
    const char *base = P(VERTS), *s = P(list + 4);
    int count = 0;
    do {
        colour(flags, (u32)(uintptr_t)s);
        const s32 k = *(const short *)(s + 14);
        const uint16_t *ix = (const uint16_t *)(s + 16);
        int test = !(s[13] & 2);
        s += 16 + 6 * k + ((k & 1) ? 2 : 0);
        struct col tone; colours(&tone, kind);
        for (s32 i = 0; i < k - 2; i++, ix += 3) {
            s32 id[3];
            for (int j = 0; j < 3; j++) {
                const u32 a = VERTS + 64u * ix[3 * j] + 32;
                putf(a, (float)(s32)ix[3 * j + 1]); putf(a + 4, (float)(s32)ix[3 * j + 2]);
                id[j] = (short)ix[3 * j];
            }
            const u32 *a = AT(id[0]), *b = AT(id[1]), *c = AT(id[2]);
            const int gone = ((a[5] == 0) << 2) | ((b[5] == 0) << 1) | (c[5] == 0);
            int m;
            count += 100;
            if (gone == 7) continue;
            if (!gone) {
                put(G(0x0C025EA0u), (u32)id[0]); put(G(0x0C025EA4u), (u32)id[1]); put(G(0x0C025EA8u), (u32)id[2]);
                m = 3;
            } else {
                sh4c.r[4] = (u32)id[0]; sh4c.r[5] = (u32)id[1]; sh4c.r[6] = (u32)id[2];
                sh4c.r[15] = sp - 48; sh4c.pr = G(0x0C025DD8u); sh4c.pc = G(0x0C0259A0u);
                do {
                    if (sh4c.pc == G(0x0C0259A0u)) CUT_FN();
                    else { sh4_tr_fn f = sh4_tr_at(sh4c.pc); if (f) f(); else sh4_step(0); }
                } while (sh4c.pc != G(0x0C025DD8u));
                m = (s32)sh4c.r[0];
            }
            if (!m) continue;
            const s32 *l = P(G(0x0C025EA0u));
            if (test) {
                if (!((facing(AT(l[0]), AT(l[1]), AT(l[2])) ^ i) & 1)) break;
                test = 0;
            }
            count += 30 * m;
            do {
                const u32 *v = AT(*l++);
                u32 *w = out_next(o);
                w[0] = m == 1 ? VERTEX_LAST : VERTEX;
                shade(w, v, &tone, kind);
                ((float *)w)[4] = ((const float *)v)[8] * su; ((float *)w)[5] = ((const float *)v)[9] * sv;
            } while (--m);
        }
    } while (--n);
    return count;
}
int von_k_025cf0(void)
{
    if (!on()) { now(); return 0; }
    const u32 list = sh4c.r[4], how = sh4c.r[5] & 0x1FFFFFFFu, flags = W(G(0x0C025988u)), sp = sh4c.r[15], pr = sh4c.pr;
    const int kind = how == GC(0x0C0250EEu) ? FLAT : how == GC(0x0C025040u) ? GREY : how == GC(0x0C024F80u) ? TINT : -1;
    if (kind < 0 || !SH4_RAM1(list) || (flags & 8)) { now(); return 0; }
    if ((s32)W(list) <= 0) { now(); sh4c.pc = pr; return 1; }
    if (is_noted && send_later(list, flags, kind, 1)) return 1;
    now();
    struct out o; u32 kept_at;
    if (!out_begin(&o, &kept_at)) return 0;
    const int count = cut_strips(&o, list, flags, kind);
    sh4c.r[15] = sp; sh4c.pr = pr;
    out_end(&o, kept_at);
    sh4_budget -= count;
    return 1;
}

/* ---- zlib 1.1.3, which unpacks what the game loads ------------------------------------------------------------------- */
static void unread(const unsigned char *p, const unsigned char *q, const unsigned char *q0, u32 n, u32 b, u32 k, u32 st, u32 z)
{
    u32 c = W(z + 4) - n;
    if (k >> 3 < c) c = k >> 3;
    n += c; p -= c; k -= c << 3;
    put(st + 32, b); put(st + 28, k); put(z + 4, n);
    const u32 in = W(z), now_in = in + (u32)(p - (const unsigned char *)P(in));
    put(z + 8, W(z + 8) + (now_in - in)); put(z, now_in);
    put(st + 52, W(st + 52) + (u32)(q - q0));
}
/* inflate_fast(bl, bd, tl, td, s, z) */
int von_k_039b30(void)
{
    if (!on()) return 0;
    const u32 st = W(sh4c.r[15]), z = W(sh4c.r[15] + 4);
    if (!SH4_RAM1(st) || !SH4_RAM1(z)) return 0;
    const u32 in = W(z), window = W(st + 40), wend = W(st + 44), rd = W(st + 48), wr_ = W(st + 52), tl_ = sh4c.r[6], td_ = sh4c.r[7];
    if (!SH4_RAM1(in) || !SH4_RAM1(in + W(z + 4)) || !SH4_RAM1(window) || !SH4_RAM1(wend) || !SH4_RAM1(wr_) || !SH4_RAM1(tl_) || !SH4_RAM1(td_) || W(z + 4) < 10) return 0;
    const unsigned char *p = P(in), *const w0 = P(window), *const w1 = P(wend);
    unsigned char *q = P(wr_), *const q0 = q;
    const unsigned char *const tl = P(tl_), *const td = P(td_);
    u32 n = W(z + 4), b = W(st + 32), k = W(st + 28), m = wr_ < rd ? rd - wr_ - 1 : wend - wr_, r0 = 0;
    const u32 ml = (1u << sh4c.r[4]) - 1, md = (1u << sh4c.r[5]) - 1;
#define PUT(v) do { const unsigned char v_ = (v); SH4_WLOG(wr_ + (u32)(q - q0), 1, (u32)(s32)(signed char)v_); *q++ = v_; } while (0)
#define NEED(j) while (k < (j)) { n--; b |= (u32)*p++ << k; k += 8; }
#define DROP(j) do { const u32 j_ = (j); b >>= j_; k -= j_; } while (0)
    do {
        NEED(20)
        const unsigned char *t = tl + 8 * (b & ml);
        u32 e = t[0];
        for (;;) {
            if (!e) { DROP(t[1]); PUT(t[4]); m--; break; }
            DROP(t[1]);
            if (e & 16) {
                e &= 15;
                u32 c = *(const u32 *)(t + 4) + (b & ((1u << e) - 1));
                DROP(e);
                NEED(15)
                t = td + 8 * (b & md);
                e = t[0];
                for (;;) {
                    DROP(t[1]);
                    if (e & 16) {
                        e &= 15;
                        NEED(e)
                        const u32 d = *(const u32 *)(t + 4) + (b & ((1u << e) - 1));
                        DROP(e);
                        m -= c;
                        const unsigned char *f;
                        if ((u32)(q - w0) >= d) { f = q - d; PUT(*f++); PUT(*f++); c -= 2; }
                        else {
                            u32 g = d - (u32)(q - w0);
                            f = w1 - g;
                            if (c > g) { c -= g; do PUT(*f++); while (--g); f = w0; }
                        }
                        do PUT(*f++); while (--c);
                        break;
                    }
                    if (e & 64) { put(z + 24, MSG_DISTANCE); r0 = (u32)-3; goto out; }
                    t += 8 * (*(const u32 *)(t + 4) + (b & ((1u << e) - 1)));
                    e = t[0];
                }
                break;
            }
            if (e & 64) {
                if (e & 32) r0 = 1; else { put(z + 24, MSG_LITERAL); r0 = (u32)-3; }
                goto out;
            }
            t += 8 * (*(const u32 *)(t + 4) + (b & ((1u << e) - 1)));
            e = t[0];
        }
    } while (m >= 258 && n >= 10);
out:
    unread(p, q, q0, n, b, k, st, z);
    { extern unsigned long long von_n_unpacked; extern void von_read(uint32_t at, uint32_t bytes, int dma); von_n_unpacked += (u32)(q - q0); von_read(in, W(z) - in, 0); }
    sh4c.r[0] = r0;
    sh4_budget -= 40 + 12 * (int)(q - q0);
    sh4c.pc = sh4c.pr;
    return 1;
#undef PUT
#undef NEED
#undef DROP
}
/* adler32(sum, bytes, how many) */
int von_k_0360d0(void)
{
    if (!on()) return 0;
    const u32 at = sh4c.r[5];
    u32 n = sh4c.r[6], a = sh4c.r[4] & 0xFFFF, b = sh4c.r[4] >> 16;
    if (!at) sh4c.r[0] = 1;
    else {
        if (!SH4_RAM1(at) || !SH4_RAM1(at + n)) return 0;
        sh4_budget -= 20 + 4 * (int)n;
        const unsigned char *p = P(at);
        while (n) {
            u32 k = n < 5552 ? n : 5552;
            n -= k;
            for (; k >= 8; k -= 8, p += 8) {
                b += 8 * a + 8 * p[0] + 7 * p[1] + 6 * p[2] + 5 * p[3] + 4 * p[4] + 3 * p[5] + 2 * p[6] + p[7];
                a += p[0] + p[1] + p[2] + p[3] + p[4] + p[5] + p[6] + p[7];
            }
            while (k--) a += *p++, b += a;
            a %= 65521; b %= 65521;
        }
        sh4c.r[0] = b << 16 | a;
    }
    sh4c.pc = sh4c.pr;
    return 1;
}
#ifdef PORT_DC
/* ---- the film (2026-12-29): 8C060BF4, the inverse cosine transform of a macroblock's six 8 x 8 blocks, by matrices of 4 x 4 (FTRV), a quarter of
   the film's time. r4 + 32: +0 a float added before the cut to whole numbers, +4 a block's bytes (256), +8 which blocks are coded (from bit 31 down),
   +12 the coefficients, +20 a list of where each block's 16-bit results go, +24 a number taken off them, +32 and +36 the two matrices, +40 the room
   between the passes, +44 and +48 its own. The same sums in the same order */
#ifdef NEON
static inline float32x4_t turn(const float32x4_t *m, float32x4_t v)
{
    float32x4_t r = vmulq_lane_f32(m[0], vget_low_f32(v), 0);
    r = vmlaq_lane_f32(r, m[1], vget_low_f32(v), 1);
    r = vmlaq_lane_f32(r, m[2], vget_high_f32(v), 0);
    return vmlaq_lane_f32(r, m[3], vget_high_f32(v), 1);
}
static inline void across(float32x4_t *a)
{
    const float32x4x2_t x = vtrnq_f32(a[0], a[1]), y = vtrnq_f32(a[2], a[3]);
    a[0] = vcombine_f32(vget_low_f32(x.val[0]), vget_low_f32(y.val[0])); a[1] = vcombine_f32(vget_low_f32(x.val[1]), vget_low_f32(y.val[1]));
    a[2] = vcombine_f32(vget_high_f32(x.val[0]), vget_high_f32(y.val[0])); a[3] = vcombine_f32(vget_high_f32(x.val[1]), vget_high_f32(y.val[1]));
}
int von_k_060bf4(void)
{
    const u32 st = sh4c.r[4] + 32;
    if (!on() || !SH4_RAM1(st) || W(st + 4) != 256) return 0;
    const u32 coded = W(st + 8), in = W(st + 12), room = W(st + 40), list = W(st + 20), m1 = W(st + 32), m2 = W(st + 36);
    if (!SH4_RAM1(in) || !SH4_RAM1(room) || !SH4_RAM1(list) || !SH4_RAM1(m1) || !SH4_RAM1(m2)) return 0;
    float32x4_t a[4], b[4];
    for (int i = 0; i < 4; i++) a[i] = vld1q_f32((const float *)P(m1) + 4 * i), b[i] = vld1q_f32((const float *)P(m2) + 4 * i);
    const float32x4_t half = vdupq_n_f32(F(st));
    const int32x4_t off = vdupq_n_s32((s32)W(st + 24));
    u32 last = 0, to = 0;
    int count = 60;
    for (u32 k = 0; k < 6; k++) {
        to = W(list + 4 * k);
        if (!(coded << k >> 31)) continue;
        const float *q = P(in + 256 * k);
        float *t = P(room + 256 * k);
        __builtin_prefetch(q + 32); __builtin_prefetch(q + 40); __builtin_prefetch(q + 48); __builtin_prefetch(q + 56);
        for (int h = 0; h < 2; h++) {            /* columns 0 to 3, 4 to 7 */
            float32x4_t s[4], d[4];
            for (int i = 0; i < 4; i++) {
                const float32x4_t e = turn(a, vld1q_f32(q + 16 * h + 4 * i)), o = turn(b, vld1q_f32(q + 32 + 16 * h + 4 * i));
                /* (the original leaves the first pass's results behind, halves changed over) */
                vst1q_f32((float *)q + 16 * h + 4 * i, vextq_f32(e, e, 2));
                s[i] = vaddq_f32(e, o); d[i] = vsubq_f32(e, o);
            }
            across(s); across(d);
            float *w = t + 32 * h;
            vst1q_f32(w, s[0]); vst1q_f32(w + 4, d[3]); vst1q_f32(w + 8, s[1]); vst1q_f32(w + 12, d[2]);
            vst1q_f32(w + 16, s[2]); vst1q_f32(w + 20, d[1]); vst1q_f32(w + 24, s[3]); vst1q_f32(w + 28, d[0]);
        }
        int16x4_t r[8][2];
        for (int h = 0; h < 2; h++) {
            float32x4_t s[4], d[4];
            for (int i = 0; i < 4; i++) {
                const float32x4_t e = turn(a, vld1q_f32(t + 16 * h + 4 * i)), o = turn(b, vld1q_f32(t + 32 + 16 * h + 4 * i));
                vst1q_f32(t + 16 * h + 4 * i, vextq_f32(e, e, 2));
                s[i] = vaddq_f32(vaddq_f32(e, o), half); d[i] = vaddq_f32(vsubq_f32(e, o), half);
            }
            across(s); across(d);
#define WHOLE(x) vmovn_s32(vsubq_s32(vcvtq_s32_f32(x), off))
            r[0][h] = WHOLE(s[0]); r[1][h] = WHOLE(d[3]); r[2][h] = WHOLE(s[1]); r[3][h] = WHOLE(d[2]);
            r[4][h] = WHOLE(s[2]); r[5][h] = WHOLE(d[1]); r[6][h] = WHOLE(s[3]); r[7][h] = WHOLE(d[0]);
#undef WHOLE
        }
        int16_t *w = P(to);
        for (int i = 0; i < 8; i++) vst1q_s16(w + 8 * i, vcombine_s16(r[i][0], r[i][1]));
#ifdef SH4_TR_CHECK
        for (u32 i = 0; i < 256; i += 4) { if (i < 128) SH4_WLOG(in + 256 * k + i, 4, W(in + 256 * k + i)); SH4_WLOG(room + 256 * k + i, 4, W(room + 256 * k + i)); }
        for (u32 i = 0; i < 128; i += 2) SH4_WLOG(to + i, 2, *(const uint16_t *)P(to + i));
#endif
        to += 16;
        last = room + 256 * k + 128;
        count += 700;
    }
    put(st + 20, list + 24);
    put(st + 44, 0);
    memcpy(sh4c.xf, P(m2), 64);
    if (last) {
        put(st + 48, last);
        sh4c.fr[12] = W(st); sh4c.fr[13] = W(st + 4);
        sh4c.fr[14] = W(last - 16); sh4c.fr[15] = W(last - 12);
    }
    sh4c.r[0] = to;
    sh4_budget -= count;
    sh4c.pc = sh4c.pr;
#ifdef SH4_TR_CHECK
    { static int n; if (n++ < 3) printf("8C060BF4 done by hand (%d)\n", count); }     /* (a routine that declines compares the original with itself) */
#endif
    return 1;
}
#else
int von_k_060bf4(void) { return 0; }
#endif
#endif
#endif
