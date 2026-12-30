/* von_ai_dc.c (2026-12-29): VON_AI=N, the Dreamcast version: from frame N on player 1 is one who looks and has read a guide (commonlogik's beginner's
   guide): a jump cut short to face the opponent, shots out of a dash, aside when he comes, forward when he goes aside, never back, and the shot as his
   dash ends. Presses the controller only, nothing by chance. Prints a line at each round's end.
   The records as the arcade's (von_ai.c), 117Ch apart: +28 heading (0 is +z, 4000h -x), +38 x, +3C y, +40 z, +70 armour (16 bits). */
#include "port.h"
#ifdef PORT_DC
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ME 0x8CCF6214u
#define HIM (ME + 0x117Cu)
enum { A = 4, B = 2, X = 0x400, Y = 0x200, START = 8, UP = 16, DOWN = 32, LEFT = 64, RIGHT = 128 };
static unsigned H(uint32_t a) { uint16_t v; memcpy(&v, (const void *)(uintptr_t)PORT_CANON(a), 2); return v; }
static float F(uint32_t a) { float f; memcpy(&f, (const void *)(uintptr_t)PORT_CANON(a), 4); return f; }
/* 1: the buttons are ours. Called at each reading of the controller; does its work once a frame */
int von_ai_dc(unsigned long frame, uint32_t *on, int *l, int *r)
{
    static long from = -1;
    static unsigned long last;
    static uint32_t o; static int tl, tr;
    static float lx, lz, hx, hz;
    static int act, t, side, gun, turn, n, still, fight, mine0, his0, round_n, won, seen, his_dash;
    static uint32_t way;
    if (from < 0) from = getenv("VON_AI") ? atol(getenv("VON_AI")) : 0;
    if (!from || frame < (unsigned long)from) return 0;
    if (frame == last) { *on = o, *l = tl, *r = tr; return 1; }
    last = frame, o = 0, tl = tr = 0;
    const int mine = (int)H(ME + 0x70), his = (int)H(HIM + 0x70);
    const float px = F(ME + 0x38), pz = F(ME + 0x40), ex = F(HIM + 0x38), ez = F(HIM + 0x40), dx = ex - px, dz = ez - pz, d = sqrtf(dx * dx + dz * dz);
    const float vx = ex - hx, vz = ez - hz, v = sqrtf(vx * vx + vz * vz);     /* the opponent's step this frame */
    still = px == lx && pz == lz ? still + 1 : 0; lx = px, lz = pz, hx = ex, hz = ez;
    const int in = mine > 0 && mine < 5000 && his > 0 && his < 5000 && d > 0.5f && d < 3000 && still < 200;
    if (!in) {
        if (fight && n > 100) {
            round_n++, won += his <= 0 || his > 5000;
            fprintf(stderr, "ai: round %d ends at frame %lu: mine %d of %d, his %d of %d, %d frames, in view %d %%; %d won\n", round_n, frame, mine, mine0, his, his0, n, 100 * seen / n, won);
        }
        fight = act = 0;
        const unsigned long c = frame % 120;                                  /* the screens between: Start; B leaves the replay's question for a memory card */
        if (c % 60 < 4) o = c < 60 ? START : B;
        goto out;
    }
    if (!fight) fight = 1, n = seen = 0, mine0 = mine, his0 = his;
    if (mine > mine0) mine0 = mine;
    if (his > his0) his0 = his;
    float a = atan2f(dx, dz) * 57.29578f + (float)H(ME + 0x28) * (360.0f / 65536);
    while (a > 180) a -= 360;
    while (a < -180) a += 360;
    const float aa = fabsf(a);
    n++, seen += aa < 30;
    if (n < 60 && still) { if (still > 90 && frame % 60 < 4) o = START; goto out; }      /* READY */
    his_dash = v > 1.2f ? his_dash + 1 : 0;
    t++;
    if (act == 0) {
        t = 0;
        if (aa > 35) act = 1;
        else if (d < 75) act = 3;                /* near: the sword */
        else if (++turn % 3 == 0 && his_dash == 0 && aa < 14) act = 4, gun = (gun + 1) % 3;     /* he stands: crouched, aimed */
        else {
            act = 2;
            /* how much of his way is towards us: he comes: aside; he goes aside: forward; he stands: forward and aside */
            const float in_way = v > 0.3f && d > 1 ? -(vx * dx + vz * dz) / (v * d) : 0;
            side = side == LEFT ? RIGHT : LEFT;
            way = d < 60 || in_way > 0.6f ? (uint32_t)side : v > 1.2f && fabsf(in_way) < 0.5f ? UP : (uint32_t)(UP | side);
            gun = (gun + 1) % 3;
        }
    }
    if (act == 1) {                              /* the jump cancel */
        if (t < 4) o = Y;
        else if (t >= 7 && t < 14) o = A;
        else if (t > 26) act = 0;
    } else if (act == 3) {                       /* a step in, the sword; then aside, out of his */
        if (t < 6) o = UP;
        else if (t < 12) tr = 255;
        else if (t >= 40) { if (t == 40) side = side == LEFT ? RIGHT : LEFT; o = (uint32_t)side; if (t < 45) o |= X; if (t > 54) act = 0; }
    } else if (act == 4) {
        if (t < 22) o = A;
        if (t >= 6 && t < 12) { if (gun != 1) tr = 255; if (gun != 0) tl = 255; }
        if (t > 40) act = 0;
    } else {                                     /* the dash; the shot when his own is over, at the latest at the 22nd frame */
        static int shot;
        if (t == 0) shot = 0;
        if (!shot && t >= 9 && (his_dash == 0 || t >= 22)) shot = t;
        if (!shot || t < shot + 6) o = way;
        if (t < 5) o |= X;
        if (shot && t < shot + 5) { if (gun != 1) tr = 255; if (gun != 0) tl = 255; }
        if (shot && t > shot + 26) act = 0;
    }
out:
    *on = o, *l = tl, *r = tr;
    return 1;
}
#endif
