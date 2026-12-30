/* prelude.h: included ahead of every game source in the native build (tools/10-port/native_build.py).
   The game's C was written for SHC on the SH-4: int and pointers are both 32 bits there, and the code moves addresses
   through ints freely. On the host the game's memory lies below 2 GB (port/runtime/runner.c), so an address fits an int
   and comes back whole. */
#ifndef PORT_PRELUDE_H
#define PORT_PRELUDE_H
#define NATIVE_PORT 1
/* the generated C's structures of words passed by value (the SH-4 copies them onto the stack); sh4abi.py's rewritten
   calls name them in files that do not. A file's own identical typedef is a C11 redefinition, accepted */
typedef struct { int w[1]; } Stk1;
typedef struct { int w[2]; } Stk2;
typedef struct { int w[3]; } Stk3;
typedef struct { int w[4]; } Stk4;
typedef struct { int w[5]; } Stk5;
typedef struct { int w[6]; } Stk6;
typedef struct { int w[7]; } Stk7;
typedef struct { int w[8]; } Stk8;
typedef struct { int w[9]; } Stk9;
typedef struct { int w[10]; } Stk10;
typedef struct { int w[12]; } Stk12;
typedef struct { int w[13]; } Stk13;
typedef struct { int w[16]; } Stk16;
typedef struct { int w[29]; } Stk29;
typedef struct { int w[63]; } Stk63;
typedef struct { int w[15]; } Stk15;
typedef struct { int w[714]; } Stk714;
#endif

/* SHC's intrinsics, as host functions (port/runtime/shim.c); some sources declare them, so they are plain names */
#define _builtin_fabsf port_fabsf
#define _builtin_sqrtf port_sqrtf
#define _builtin_fsrra port_fsrra      /* the SH-4 fsrra: 1 / sqrt(x); no source declares it */
/* the ones returning float must be declared here: a source that calls one undeclared would take it as an int
   function (gnu89) and read the result from the wrong register */
float port_fabsf(float);
float port_sqrtf(float);
float port_fsrra(float);
float port_fipr();
/* Pinedra (2026-12-15): FMAC FR0,FRm,FRn (FRn = FR0 * FRm + FRn, rounded once toward zero), for C written from an
   FMAC, where a float product and a float add would round twice. interp_fmac.h's way: the product of two floats is
   exact in a double, the sum is cut off toward zero there and again on the way to a float, which is cutting it off
   once; operands or a result outside the normal floats go to shim.c's port_fmac_other (a zero product or a zero
   addend there, the rest through sa_numeric's sa_fmac). */
float port_fmac_other(float f0, float fm, float fn);
static __inline__ __attribute__((always_inline)) float port_fmac(float f0, float fm, float fn)
{
    union { float f; unsigned int u; } a, b, c, r;

    a.f = f0;
    b.f = fm;
    c.f = fn;
    if (((a.u & 0x7FFFFFFFu) - 0x00800000u) < 0x7F000000u && ((b.u & 0x7FFFFFFFu) - 0x00800000u) < 0x7F000000u &&
        ((c.u & 0x7FFFFFFFu) - 0x00800000u) < 0x7F000000u) {
        r.f = (float)((double)f0 * (double)fm + (double)fn);
        if (((r.u & 0x7FFFFFFFu) - 0x00800000u) < 0x7F000000u)
            return r.f;
    }
    return port_fmac_other(f0, fm, fn);
}
#define _builtin_get_cr port_get_cr
#define _builtin_set_cr port_set_cr
#define _builtin_set_imask port_set_imask
#define _builtin_get_imask port_get_imask
#define _builtin_get_fpscr port_get_fpscr
#define _builtin_set_fpscr port_set_fpscr
#define _builtin_get_gbr port_get_gbr
#define _builtin_get_vbr port_get_vbr
#define _builtin_prefetch port_prefetch
#define _builtin_tas port_tas
#define _builtin_strcpy port_strcpy
#define _builtin_fipr port_fipr
#if defined(__arm__)
/* Pinedra (local, ct_speed9.py): ld_ext, st_ext and the square root in line, with the sources' own types for them
   (what shim.c's port_ld_ext, port_st_ext and port_sqrtf do) */
extern float *const port_xmtrx_at;
static __inline__ __attribute__((always_inline)) void port_ld_ext_in(float (*m)[4]) { __builtin_memcpy(port_xmtrx_at, m, 64); }
static __inline__ __attribute__((always_inline)) void port_st_ext_in(float (*m)[4]) { __builtin_memcpy(m, port_xmtrx_at, 64); }
static __inline__ __attribute__((always_inline)) float port_sqrtf_in(float x)
{
    float r;
    __asm__("vsqrt.f32 %0, %1" : "=t"(r) : "t"(x));
    return r;
}
/* Pinedra (local, ct_speed13.py): whether nlLength(a, b) is under limit, without the root (src/gen_jd.c's
   trafficSectionControl): nlLength's own differences, products and sums, then the sum against the limit's square in
   doubles, which is the same answer for a limit above zero */
static __inline__ __attribute__((always_inline)) int pnd_near(int a, int b, float limit)
{
    const float *p = (const float *)a, *q = (const float *)b;
    float x = p[0] - q[0];
    float y = p[1] - q[1];
    float z = p[2] - q[2];
    float s = x * x + y * y + z * z;
    if (limit > 0.0f)
        return (double)s < (double)limit * (double)limit;
    return limit > port_sqrtf_in(s);
}
#define PND_NEAR 1
/* Pinedra (local, ct_speed14.py): getNearLineIndex's whole scan (src/gen_app.c): of the n points at base, 12 bytes
   each, the first whose nlLength from the point at a is the smallest and under 1000000; its index (0 with none) and
   at len that length (1000000 with none). The sums of squares are compared first: a root is taken only of a sum under
   the best one's, and the scan's own test made with it */
static __inline__ __attribute__((always_inline)) int pnd_nearest(int a, int base, int n, float *len)
{
    const float *p = (const float *)a, *q = (const float *)base;
    float best = 1000000.0f, best_s = __builtin_inff();
    int at = 0, i;
    for (i = 0; i < n; i++, q += 3) {
        float x, y, z, s;
        __builtin_prefetch((const char *)q + 384);
        x = p[0] - q[0];
        y = p[1] - q[1];
        z = p[2] - q[2];
        s = x * x + y * y + z * z;
        if (s < best_s) {
            float l = port_sqrtf_in(s);
            if (best > l)
                best = l, best_s = s, at = i;
        }
    }
    *len = best;
    return at;
}
#define PND_NEAREST 1
void pnd_sound_wait(void);                      /* aica.c (ct_scene.py) */
float pnd_route_scan(int k, int base, int n, int slot, int pos);       /* pnd_nl.c (ct_speed14.py) */
#undef _builtin_sqrtf
#define _builtin_sqrtf port_sqrtf_in
#define _builtin_ld_ext port_ld_ext_in
#define _builtin_st_ext port_st_ext_in
#define PND_INLINE_EXT 1
#endif
#define _builtin_fsca port_fsca
#define _builtin_ftrv port_ftrv
#ifndef PND_INLINE_EXT
#define _builtin_ld_ext port_ld_ext
#define _builtin_st_ext port_st_ext
#endif
/* Pinedra (local, 2026-12-12): element k of the back float bank (XMTRX) set to v, what native_build.py's ext_text
   writes for the generated C's copy out, change and copy back. On the ARM a store; elsewhere the copy out and back
   itself, element by element, so that the x86 build checks the rewrite against the original */
#if defined(__arm__)
#define pnd_xm_put(k, v) ((void)(port_xmtrx_at[k] = (v)))
#else
void port_ld_ext(float (*)[4]);                 /* (as the generated files declare _builtin_ld_ext, _builtin_st_ext) */
void port_st_ext(float (*)[4]);
static __inline__ void pnd_xm_put(int k, float v)
{
    float m[16];
    _builtin_st_ext((float (*)[4])m);
    m[k] = v;
    _builtin_ld_ext((float (*)[4])m);
}
#endif

/* an absolute address above 2 GB kept in a register, zero-extended (tools/10-port/native_build.py high_literals) */
static __inline__ unsigned int port_k(unsigned int a) { __asm__("" : "+r"(a)); return a; }

/* Pinedra (local, 2026-12-14): nlLength against a limit without its root, for the hand-written C (src/hand_*.c).
   nlLength's C (src/dc_vecmath.c) is the root of pnd_sq_sum(a, b), the same operations in the same order. The game's
   float mode rounds the root toward zero and flushes denormals: for a limit r above zero, r > nlLength(a, b) holds
   exactly when the sum s is below r * r (a root rounded toward zero is the largest float not above the true root), so
   when s is at most the largest float below r * r, whose bits pnd_reach_limit(r) gives (r * r exact in doubles, a float
   from it rounded toward zero, the one before it when that is r * r itself). s is +0, a normal number, +inf or a NaN,
   and those order as their bits do as unsigned integers (a NaN above every limit): pnd_bits(s) <= pnd_reach_limit(r).
   tools/10-port/reach_test.c checks this against r > root(s) for every r above zero, as x86 and the ARM build it */
static __inline__ __attribute__((always_inline)) float pnd_sq_sum(const float *a, const float *b)
{
    float x = a[0] - b[0];
    float y = a[1] - b[1];
    float z = a[2] - b[2];
    return x * x + y * y + z * z;
}
static __inline__ __attribute__((always_inline)) unsigned pnd_bits(float f)
{
    unsigned u;
    __builtin_memcpy(&u, &f, 4);
    return u;
}
static __inline__ __attribute__((always_inline)) unsigned pnd_reach_limit(float r)
{
    double rr = (double)r * (double)r;
    float f = (float)rr;
    unsigned u = pnd_bits(f);
    if ((double)f == rr)
        u -= 1;
    return u;
}
