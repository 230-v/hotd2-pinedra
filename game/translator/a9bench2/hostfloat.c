/* hostfloat.c: FIPR, FTRV, FMAC, FSRRA and FSCA in the host's own single precision, in place of sa_numeric (fast.c), for a
   measurement only (a9bench2/build.sh with FLOATLIB=host): how fast translated code is when these five cost little. The
   results are not the console's bits; a run with it is compared with nothing but itself. */
#include <math.h>
#include <stdint.h>
float sa_fmac(float f0, float fm, float fn) { return f0 * fm + fn; }
float sa_fipr(const float a[4], const float b[4]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]; }
void sa_ftrv(const float m[16], const float v[4], float out[4])
{
    for (int i = 0; i < 4; i++)
        out[i] = m[i] * v[0] + m[4 + i] * v[1] + m[8 + i] * v[2] + m[12 + i] * v[3];
}
void sa_fsca(uint32_t angle, float out[2])
{
    float a = (float)(angle & 0xFFFF) * (6.283185307179586f / 65536.0f);
    out[0] = sinf(a); out[1] = cosf(a);
}
float sa_fsrra(float a) { return 1.0f / sqrtf(a); }
