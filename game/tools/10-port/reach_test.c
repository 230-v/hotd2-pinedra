/* reach_test.c [STEP]: port/runtime/prelude.h's pnd_reach_limit and pnd_bits against nlLength's own test, r > root(s),
   for every limit r above zero (every STEP-th: default 1), in the game's float mode (rounding toward zero, denormals
   flushed). For each r: the largest and the smallest sum s either side of the limit (s is +0, a normal number or +inf,
   as a sum of squares with denormals flushed is; and a NaN) give the same answer both ways. A root rounded toward zero
   is monotonic, so the two tests then agree for every s. Exit status 0: none differ. In the port images, from the repo:
     clang-16 -O1 -ffp-contract=off -fno-builtin -Iport/runtime tools/10-port/reach_test.c -o reach_test -lm
     clang-16 --target=arm-linux-gnueabihf -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -O1 -ffp-contract=off -fno-builtin
         -static -fuse-ld=lld -Iport/runtime tools/10-port/reach_test.c -o reach_test.arm -lm   (run under qemu-arm)
   (x86: 2,130,706,433 limits in about 25 s) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#if defined(__x86_64__)
#include <xmmintrin.h>
#endif
#include "prelude.h"

float port_sqrtf(float x) { return sqrtf(x); }      /* shim.c's */

static float fb(unsigned u)
{
    float f;
    memcpy(&f, &u, 4);
    return f;
}

int main(int argc, char **argv)
{
    unsigned step = argc > 1 ? (unsigned)atoi(argv[1]) : 1, bad = 0;
    unsigned long n = 0, rb;
#if defined(__x86_64__)
    _mm_setcsr((_mm_getcsr() & ~0x6000u) | 0x6000u | 0x8040u);         /* port.h PORT_FP_GAME */
#elif defined(__arm__)
    {
        unsigned v;
        __asm__ volatile("vmrs %0, fpscr" : "=r"(v));
        v = (v & ~0x03C00000u) | 0x01C00000u;
        __asm__ volatile("vmsr fpscr, %0" : : "r"(v));
    }
#endif
    for (rb = 1; rb <= 0x7F800000ul; rb += step) {
        volatile float r = fb((unsigned)rb), s;
        unsigned q, lo, hi;
        int a1, b1, a2 = 0, b2 = 0, a3, b3;
        if (!(r > 0.0f))
            continue;                               /* a denormal: zero in this mode, the root's way */
        n++;
        q = pnd_reach_limit(r);
        lo = q >= 0x00800000u ? (q <= 0x7F800000u ? q : 0x7F800000u) : 0;
        hi = q < 0x00800000u ? 0x00800000u : q + 1;
        s = fb(lo);
        a1 = r > _builtin_sqrtf(s), b1 = pnd_bits(s) <= q;
        if (hi <= 0x7F800000u) {
            s = fb(hi);
            a2 = r > _builtin_sqrtf(s), b2 = pnd_bits(s) <= q;
        }
        s = fb(0x7FC00000u);
        a3 = r > _builtin_sqrtf(s), b3 = pnd_bits(s) <= q;
        if (a1 != b1 || a2 != b2 || a3 != b3 || !a1 || a2) {
            if (bad++ < 20)
                printf("limit %08lx: bits %08x, below %08x %d/%d, above %08x %d/%d, NaN %d/%d\n", rb, q, lo, a1, b1, hi, a2, b2,
                       a3, b3);
        }
    }
    printf("reach_test: %lu limits, %u differ\n", n, bad);
    return bad != 0;
}
