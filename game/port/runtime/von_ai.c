/* von_ai.c (Virtual-On, 2026-12-28): VON_AI=N: from frame N on a player who looks: it reads both machines' records in RAM, turns to
   the opponent, dodges sideways and shoots when lined up. Only presses sticks and buttons, changes nothing in the game.
   VON_AI_P=a,b,c,...: its numbers (P[] below), to compare them. Prints a line at each round's end.
   The records (player's at 0C1A6214, the opponent's 1174h on): +28 heading (16 bits, 0 is +z, 4000h -x), +38 x, +40 z, +70 energy (high
   half), +1A8 +1AC +1B0 the three weapons' gauges (0-100). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "port.h"
#include "naomi.h"
#include "machine.h"
#include "von_ai.h"
#define ME 0x0C1A6214u
#define HIM (ME + 0x1174u)
static uint32_t W(uint32_t a) { uint32_t v; memcpy(&v, (const void *)(uintptr_t)PORT_CANON(a), 4); return v; }
static float F(uint32_t a) { uint32_t u = W(a); float f; memcpy(&f, &u, 4); return f; }
/* 0 degrees to turn at once by a jump, 1 degrees that count as lined up, 2 frames of a dash before the shot, 3 frames after it,
   4 too near, 5 percent of dashes that go forward, 6 gauge a weapon needs */
/* 7 the dice's seed, 8 percent of dashes that go on to the same side, 9 the weapon: 0 left, 1 right, 2 both, 3 any, 10 percent of
   shots with the turbo held, 11 farther than this it closes in, 12 percent of turns spent in a jump and a shot from it */
#define NP 13
static int P[NP] = { 35, 14, 14, 26, 45, 25, 40, 0, 50, 3, 0, 250, 0 };
static unsigned rnd = 4711;
static int dice(int n) { rnd = rnd * 1103515245u + 12345u; return (int)((rnd >> 12) % (unsigned)n); }

int von_ai(unsigned long frame, unsigned *l, unsigned *r, int *start)
{
    static long from = -1;
    static int act, t, side, gun, turbo, still, fight, mine0, his0, n, seen, round_n;
    static float lx, lz;
    if (from < 0) {
        const char *e = getenv("VON_AI"), *p = getenv("VON_AI_P");
        from = e ? atol(e) : 0;
        for (int i = 0; p && i < NP; i++) { P[i] = atoi(p); p = strchr(p, ','); if (p) p++; }
    }
    if (P[7]) rnd = (unsigned)P[7] * 7919u, P[7] = 0;
    if (!from || frame < (unsigned long)from) return 0;
    *l = *r = 0; *start = 0;
    const int mine = (int)(W(ME + 0x70) >> 16), his = (int)(W(HIM + 0x70) >> 16);
    const float px = F(ME + 0x38), pz = F(ME + 0x40), ex = F(HIM + 0x38), ez = F(HIM + 0x40), dx = ex - px, dz = ez - pz;
    const float d = sqrtf(dx * dx + dz * dz);
    still = px == lx && pz == lz ? still + 1 : 0; lx = px, lz = pz;
    const int in = mine > 0 && mine < 5000 && his > 0 && his < 5000 && d > 0.5f && d < 3000 && still < 240;
    if (!in) {
        if (fight && n > 200) { fprintf(stderr, "ai: round %d ends at frame %lu: mine %d of %d, his %d of %d, %d frames, in view %d %%\n", ++round_n, frame, mine, mine0, his, his0, n, 100 * seen / n);
            if (getenv("VON_AI_ROUNDS") && round_n >= atoi(getenv("VON_AI_ROUNDS"))) _exit(0); }
        fight = 0; act = 0;
        if (frame % 40 < 6) *start = 1; else if (frame % 40 >= 20 && frame % 40 < 26) *l = *r = VO_TRIGGER;      /* the screens between */
        return 1;
    }
    if (!fight || mine > mine0 || his > his0) { if (!fight) n = seen = 0; if (!fight || !n) mine0 = his0 = 0; fight = 1; mine0 = mine > mine0 || !n ? mine : mine0; his0 = his > his0 || !n ? his : his0; }
    float a = atan2f(dx, dz) * 57.29578f + (float)(W(ME + 0x28) & 0xFFFF) * (360.0f / 65536);
    while (a > 180) a -= 360;
    while (a < -180) a += 360;
    const float aa = fabsf(a);
    n++; seen += aa < 30;
    if (n < 60 && still) { act = 0; if (still > 90 && frame % 40 < 6) *start = 1; return 1; }                      /* READY */
    t++;
    if (act == 0) {                                  /* choose */
        t = 0;
        if (aa > P[0]) act = 1;
        else if (aa > P[1]) act = 2;
        else { act = 3; { static int way; if (dice(100) >= P[8] || !way) way = !way ? VO_LEFT : way ^ VO_LEFT ^ VO_RIGHT; side = way; } turbo = dice(100) < P[10]; if (dice(100) < P[12]) act = 4;
               if (d < P[4]) side |= VO_DOWN; else if (dice(100) < P[5] || d > P[11]) side |= VO_UP;
               const int g[3] = { (int)W(ME + 0x1A8), (int)W(ME + 0x1AC), (int)W(ME + 0x1B0) }; (void)g;
               gun = P[9] < 3 ? P[9] : dice(3); for (int i = 0; i < 3 && g[gun] < P[6]; i++) gun = (gun + 1) % 3; }
    }
    switch (act) {
    case 1:                                          /* a jump turns the machine to its opponent; both sticks in cuts it short */
        if (t < 10) *l = VO_LEFT, *r = VO_RIGHT;
        else if (t < 14) ;
        else if (t < 22) *l = VO_RIGHT, *r = VO_LEFT;
        else if (t > 40) act = 0;
        break;
    case 2:                                          /* turn on the spot */
        if (a > 0) *l = VO_UP, *r = VO_DOWN; else *l = VO_DOWN, *r = VO_UP;
        if (aa < P[1] / 2 || aa > P[0] || t > 60) act = 0;
        break;
    case 3:                                          /* dash aside, shoot out of it */
        if (t < P[2] + 6) *l = *r = (unsigned)side;
        if (t < 5) *l |= VO_TURBO, *r |= VO_TURBO;
        if (t >= P[2] && t < P[2] + 5) { if (gun != 1) *l |= VO_TRIGGER; if (gun != 0) *r |= VO_TRIGGER; if (turbo) *l |= VO_TURBO, *r |= VO_TURBO; }
        if (t > P[2] + P[3]) act = 0;
        break;
    case 4:                                          /* a jump, a shot at its top */
        if (t < 10) *l = VO_LEFT, *r = VO_RIGHT;
        else if (t < 28) *l = *r = (unsigned)(side & (VO_LEFT | VO_RIGHT)) | (t < 14 ? VO_TURBO : 0);
        else if (t < 33) { if (gun != 1) *l |= VO_TRIGGER; if (gun != 0) *r |= VO_TRIGGER; }
        else if (t > 75) act = 0;
        break;
    }
    if (getenv("VON_AI_LOG") && frame % 10 == 0) fprintf(stderr, "ait %lu act %d t %d a %.0f d %.0f P %.1f %.1f E %.1f %.1f h %04X %04X %04X %04X %04X %04X l %x r %x\n", frame, act, t, a, d, px, pz, ex, ez,
        W(ME + 0x18) & 0xFFFF, W(ME + 0x28) & 0xFFFF, W(ME + 0x2C) & 0xFFFF, W(ME + 0x30) & 0xFFFF, W(ME + 0x34) & 0xFFFF, W(HIM + 0x28) & 0xFFFF, *l, *r);
    return 1;
}
