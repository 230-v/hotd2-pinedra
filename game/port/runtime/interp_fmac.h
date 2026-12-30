/* interp_fmac.h - Pinedra (local): the SH-4's FMAC (FR0 * FRm + FRn, rounded once toward zero: sa_numeric's sa_fmac)
   through the host's doubles, for the interpreter (sh4.c).

   The product of two floats has 48 bits and is exact in a double. The host adds FRn to it rounding toward zero (the
   game thread's float rules, port.h PORT_FP_GAME: the same rules the interpreter's FADD and FMUL and all of the game's
   C count on) and rounds toward zero again on the way to a float; cutting a number off twice is cutting it off once,
   so the result is the exact sum cut off at 24 bits: sa_fmac's. That holds for three normal operands and a normal
   result (the largest float included: both give it for a sum beyond the range). Everything else - a zero, a denormal,
   an infinity or a NaN among the operands, a sum that is zero or below the normal floats - is sa_fmac's own.

   tools/10-port/fmac_test.c runs this file against sa_fmac (the build server and, under qemu, the ARM build). */
#ifndef INTERP_FMAC_H
#define INTERP_FMAC_H
#include <stdint.h>
#include <string.h>

float sa_fmac(float f0, float fm, float fn);

#define FMAC_NORMAL(b) ((((b) & 0x7FFFFFFFu) - 0x00800000u) < 0x7F000000u)

static inline uint32_t interp_fmac(uint32_t f0, uint32_t fm, uint32_t fn)
{
    float a, b, c, r;
    uint32_t bits;

    memcpy(&a, &f0, 4); memcpy(&b, &fm, 4); memcpy(&c, &fn, 4);
    if (FMAC_NORMAL(f0) && FMAC_NORMAL(fm) && FMAC_NORMAL(fn)) {
        r = (float)((double)a * (double)b + (double)c);
        memcpy(&bits, &r, 4);
        if (FMAC_NORMAL(bits))
            return bits;
    }
    {   /* Pinedra (2026-12-15): a zero product leaves a normal addend, a zero addend the product cut once: sa_fmac's
           bits (fmac_zero_test.c), without its reference path */
        uint32_t ua = f0 & 0x7FFFFFFFu, ub = fm & 0x7FFFFFFFu, uc = fn & 0x7FFFFFFFu;
        if (FMAC_NORMAL(fn) && ((!ua && (!ub || FMAC_NORMAL(fm))) || (!ub && FMAC_NORMAL(f0))))
            return fn;
        if (!uc && FMAC_NORMAL(f0) && FMAC_NORMAL(fm)) {
            r = (float)((double)a * (double)b);
            memcpy(&bits, &r, 4);
            if (FMAC_NORMAL(bits))
                return bits;
        }
    }
    r = sa_fmac(a, b, c);
    memcpy(&bits, &r, 4);
    return bits;
}
#endif
