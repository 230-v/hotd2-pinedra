/* pnd_fast.h - Pinedra (local, never upstream): the SH-4's FTRV and FIPR and the library's matrix products in the
   host's single-precision arithmetic (NEON: round to nearest, the sums in floats) instead of sa_numeric's bits (four
   exact products summed in doubles toward zero). The results differ in the last bits. On by default (decided 2026-12-08: 0.6 to 0.8 ms of a frame on that day's drive, and what lets the stock 800 MHz hold 60 frames a
   second); PND_FAST_MATH=0 for sa_numeric's bits. FSCA stays the library's (a table).
   shim.c (port_ftrv, port_fipr), nlib.c (the matrix products) and pnd_nl.c use it. */
#ifndef PND_FAST_H
#define PND_FAST_H

extern int pnd_fast;                            /* -1 until asked */
int pnd_fast_math(void);
#define PND_FAST (pnd_fast > 0 || (pnd_fast < 0 && pnd_fast_math()))
/* Pinedra (2026-12-15, an experiment): PND_FAST_SITES=MASK, groups of FTRV and FIPR callers in the host's fast
   arithmetic while the rest keeps the build's: 1 the library's matrix functions (naomi_nl.c), 2 the game's C's FTRV
   (port_ftrv), 4 its FIPR (port_fipr), 8 the interpreter's (shim.c) */
int pnd_fast_sites(void);
extern int pnd_fast_sites_mask;
#define PND_FAST_AT(b) (PND_FAST || ((pnd_fast_sites_mask >= 0 ? pnd_fast_sites_mask : pnd_fast_sites()) & (b)))

#if defined(__arm__) && (defined(__ARM_NEON) || defined(__ARM_NEON__))
#include <arm_neon.h>

/* out = XMTRX-like m (column by column) applied to v; out may be v */
static inline void pnd_ftrv_fast(const float *m, const float *v, float *out)
{
    const float32x4_t x = vld1q_f32(v);
    float32x4_t r = vmulq_n_f32(vld1q_f32(m), vgetq_lane_f32(x, 0));

    r = vmlaq_n_f32(r, vld1q_f32(m + 4), vgetq_lane_f32(x, 1));
    r = vmlaq_n_f32(r, vld1q_f32(m + 8), vgetq_lane_f32(x, 2));
    r = vmlaq_n_f32(r, vld1q_f32(m + 12), vgetq_lane_f32(x, 3));
    vst1q_f32(out, r);
}

static inline float pnd_fipr_fast(const float *a, const float *b)
{
    const float32x4_t p = vmulq_f32(vld1q_f32(a), vld1q_f32(b));
    float32x2_t s = vadd_f32(vget_low_f32(p), vget_high_f32(p));

    s = vpadd_f32(s, s);
    return vget_lane_f32(s, 0);
}

/* out = a . b (each column of b through a); out is neither a nor b */
static inline void pnd_mul4_fast(const float *a, const float *b, float *out)
{
    const float32x4_t a0 = vld1q_f32(a), a1 = vld1q_f32(a + 4), a2 = vld1q_f32(a + 8), a3 = vld1q_f32(a + 12);

    for (int c = 0; c < 4; c++) {
        const float32x4_t x = vld1q_f32(b + 4 * c);
        float32x4_t r = vmulq_n_f32(a0, vgetq_lane_f32(x, 0));

        r = vmlaq_n_f32(r, a1, vgetq_lane_f32(x, 1));
        r = vmlaq_n_f32(r, a2, vgetq_lane_f32(x, 2));
        r = vmlaq_n_f32(r, a3, vgetq_lane_f32(x, 3));
        vst1q_f32(out + 4 * c, r);
    }
}
#else
static inline void pnd_ftrv_fast(const float *m, const float *v, float *out)
{
    const float x = v[0], y = v[1], z = v[2], w = v[3];

    for (int i = 0; i < 4; i++)
        out[i] = m[i] * x + m[4 + i] * y + m[8 + i] * z + m[12 + i] * w;
}

static inline float pnd_fipr_fast(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
}

static inline void pnd_mul4_fast(const float *a, const float *b, float *out)
{
    for (int c = 0; c < 4; c++)
        pnd_ftrv_fast(a, b + 4 * c, out + 4 * c);
}
#endif

#endif
