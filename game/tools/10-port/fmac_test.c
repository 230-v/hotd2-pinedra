/* fmac_test.c: the interpreter's FMAC through doubles (port/runtime/interp_fmac.h) against sa_numeric's sa_fmac, bit
   for bit, under the game thread's float rules (toward zero, denormals flushed).

     clang -O2 -DSA_NUMERIC_CONSOLE -Iport/runtime -Iport/third_party/sa_numeric tools/10-port/fmac_test.c \
           port/third_party/sa_numeric/fast.c -o /tmp/fmac_test -lm && /tmp/fmac_test [MILLIONS]

   (the same with the ARM build's flags, run under qemu-arm or on the device). The operands: random bit patterns;
   random normal floats; products with an addend near their negative (the sum cancels to a few bits); addends far
   above and far below the product; sums at the edges of the float range; and the special values. Prints the number
   of triples and of differences, and the first differences. */
#include <stdio.h>
#include <stdlib.h>
#include <fenv.h>
#include "fp_game.h"
#include "interp_fmac.h"

static uint64_t s = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (uint32_t)(s >> 16); }
static uint32_t normal(void) { uint32_t e = 1 + rnd() % 254; return (rnd() & 0x80000000u) | (e << 23) | (rnd() & 0x7FFFFFu); }
static uint32_t near_exp(int e) { if (e < 1) e = 1; if (e > 254) e = 254; return (rnd() & 0x80000000u) | ((uint32_t)e << 23) | (rnd() & 0x7FFFFFu); }
static float f(uint32_t b) { float x; memcpy(&x, &b, 4); return x; }
static uint32_t u(float x) { uint32_t b; memcpy(&b, &x, 4); return b; }

static unsigned long long n, bad, fast;
static void one(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t got = interp_fmac(a, b, c), want = u(sa_fmac(f(a), f(b), f(c)));
    n++;
    if (FMAC_NORMAL(a) && FMAC_NORMAL(b) && FMAC_NORMAL(c) && FMAC_NORMAL(got)) fast++;
    if (got != want && bad++ < 20)
        printf("differs: %08X * %08X + %08X: %08X, sa_fmac %08X\n", a, b, c, got, want);
}

int main(int argc, char **argv)
{
    unsigned long long millions = argc > 1 ? strtoull(argv[1], 0, 10) : 40, i;
    static const uint32_t special[] = {0, 0x80000000u, 0x00000001u, 0x007FFFFFu, 0x00800000u, 0x80800000u, 0x3F800000u, 0xBF800000u,
                                       0x7F7FFFFFu, 0xFF7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0x7FBFFFFFu, 0x3F7FFFFFu,
                                       0x3F800001u, 0x00FFFFFFu, 0x7F000000u, 0x34000000u, 0x4B800000u};
    fp_game();
    for (unsigned x = 0; x < sizeof special / 4; x++)
        for (unsigned y = 0; y < sizeof special / 4; y++)
            for (unsigned z = 0; z < sizeof special / 4; z++)
                one(special[x], special[y], special[z]);
    for (i = 0; i < millions * 1000000ull; i++) {
        uint32_t a, b, c;
        switch (i % 8) {
        case 0: a = rnd() ^ (rnd() << 16); b = rnd() ^ (rnd() << 16); c = rnd() ^ (rnd() << 16); break;   /* any bits */
        case 1: a = normal(); b = normal(); c = normal(); break;
        case 2: case 3: {                                   /* the addend near the product's negative: the sum cancels */
            float p;
            a = near_exp(100 + (int)(rnd() % 56)); b = near_exp(100 + (int)(rnd() % 56));
            p = f(a) * f(b);
            c = (u(p) ^ 0x80000000u) + (rnd() % 9) - 4;
            break; }
        case 4: {                                           /* the addend up to 60 binary places above or below */
            int ea = 64 + (int)(rnd() % 128), eb = 64 + (int)(rnd() % 128);
            a = near_exp(ea); b = near_exp(eb);
            c = near_exp(ea + eb - 127 + (int)(rnd() % 121) - 60);
            break; }
        case 5: {                                           /* sums at the top and the bottom of the range */
            int top = rnd() & 1, ea = top ? 180 + (int)(rnd() % 70) : 1 + (int)(rnd() % 70);
            a = near_exp(ea); b = near_exp(top ? 127 + 254 - ea - (int)(rnd() % 3) : 127 + 1 - ea + (int)(rnd() % 3));
            c = near_exp(top ? 252 + (int)(rnd() % 3) : 1 + (int)(rnd() % 3));
            break; }
        case 6: a = normal(); b = normal(); c = (rnd() & 1) ? special[rnd() % (sizeof special / 4)] : near_exp(1 + (int)(rnd() % 3)); break;
        default: {                                          /* mantissas with few bits: exact sums, ties */
            a = near_exp(120 + (int)(rnd() % 16)) & 0xFFF00000u; b = near_exp(120 + (int)(rnd() % 16)) & 0xFFFFF000u;
            c = near_exp(110 + (int)(rnd() % 40)) & (0xFFFFFFFFu << (rnd() % 24));
            break; }
        }
        one(a, b, c);
    }
    printf("%llu triples, %llu through the doubles, %llu differences\n", n, fast, bad);
    return bad != 0;
}
