/* arc_kernel.c: routines written by hand for the NAOMI version of The House of the Dead 2 (hotdarc): so far its two cheats. The places were found by comparing its program with the
   Dreamcast's (day_kernel.c, PORT_HOTD2): the routines are the same ones, compiled again */
#include "sh4_tr.h"
#if defined(SH4_TR)
#undef c
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
extern struct sh4_regs sh4c; extern unsigned long port_frames;
int aim_osd(const char *name) __attribute__((weak));
#define AT(type, a) (*(type *)(uintptr_t)(a))
/* the OSD's page Cheats (osd.txt), for tests HOTD_CHEATS=1 invincible, 2 one hit kills, 3 both; both may change while the game runs */
static int cheat(const char *name, int bit)
{
    static int asked = -1;
    if (asked < 0) asked = getenv("HOTD_CHEATS") ? atoi(getenv("HOTD_CHEATS")) : 0;
    return (asked & bit) || (aim_osd && aim_osd(name) > 0);
}
/* invincible, at every picture's start (pvr.c). Lives: the words 0C3D0430 and 0C3D0530 (a player's record: 100h from 0C3D0420): one just lost is given back, and the last is made two, so
   that a hit never finds the last one. Only while a game is played (0C3D07B4 = 5) */
void hotd_cheats(void)
{
    static int32_t was[2]; static int say = -1; static unsigned long n;
    {   /* the blood's colour, the test menu's BLOOD COLOR (0C3D1098 +7: 0 red, 1 green). OSD "blood": 0 as the game has it, 1 red; for tests HOTD_BLOOD=0|1 forces that byte */
        static int force = -2; if (force == -2) force = getenv("HOTD_BLOOD") ? atoi(getenv("HOTD_BLOOD")) : -1;
        static int own = -1; uint8_t *const b = &AT(uint8_t, 0x0C3D109Fu);
        if (force >= 0) *b = (uint8_t)force;
        else if (aim_osd && aim_osd("blood") > 0) { if (own < 0) own = *b; *b = 0; }
        else if (own >= 0) *b = (uint8_t)own, own = -1;
    }
    const int on = cheat("invincible", 1) && AT(uint32_t, 0x0C3D07B4u) == 5;
    if (say < 0) say = getenv("HOTD_CHEATS_SAY") != 0;
    if (say && n++ % 300 == 0) fprintf(stderr, "cheats: blood %d picture %lu state %u lives %d %d\n", AT(uint8_t, 0x0C3D109Fu), n, AT(uint32_t, 0x0C3D07B4u), AT(int32_t, 0x0C3D0430u), AT(int32_t, 0x0C3D0530u));
    for (int p = 0; p < 2; p++) {
        int32_t *const life = &AT(int32_t, p ? 0x0C3D0530u : 0x0C3D0430u);
        if (on && *life < was[p] && *life + 2 >= was[p]) *life = was[p];
        if (on && *life == 1) *life = 2;
        was[p] = *life;
    }
}
/* (aim.c) no crosshair: for a player without a life while a game is played (state 5), and for both in the attract mode (seen on 2026-12-30: 0 start, 9 and 1 and 8 films and titles, 3 title,
   4 the demonstration, which gives both players a life). Any other state keeps it (the names are aimed at too) */
int aim_absent(int p)
{
    const uint32_t s = AT(uint32_t, 0x0C3D07B4u);
    if (s == 5) return AT(int32_t, p ? 0x0C3D0530u : 0x0C3D0430u) <= 0;
    return s <= 4 || s == 8 || s == 9;
}
int aim_film(void) { return AT(int8_t, 0x0C3D0820u) == 4; }       /* a film ("HOLD YOUR FIRE!"): no crosshair (found by the black bars, 2026-12-30: 4 in a film, 1 while its bars go, 2 and 3 in play; +1 the other player's) */
/* one hit kills: 0C050108 gives what a shot does more in this place, added (0C050384) to the shot's own, a halfword on the caller's stack: here the enemy's whole health (+118h) */
int von_k_050108(void)
{
    static int say = -1; static unsigned long n;
    const uint32_t foe = sh4c.r[14] & 0x1FFFFFFFu, sp = sh4c.r[15] & 0x1FFFFFFFu;
    if (say < 0) say = getenv("HOTD_CHEATS_SAY") != 0;
    { static int k; if (say && k++ < 12) fprintf(stderr, "0C050108: pr %08X r14 %08X r15 %08X\n", sh4c.pr, sh4c.r[14], sh4c.r[15]); }
    if ((sh4c.pr & 0x1FFFFFFFu) != 0x0C050382u) return 0;
    if (!cheat("onehit", 2) || foe < 0x0C020000u || foe > 0x0DFFF000u || sp < 0x0C000000u || sp > 0x0DFFFFF0u) return 0;
    const int health = AT(int16_t, foe + 0x118), own = AT(int16_t, sp);
    if (say < 0) say = getenv("HOTD_CHEATS_SAY") != 0;
    if (say) fprintf(stderr, "onehit: shot %lu kind %d health %d, the shot's own %d\n", ++n, AT(int16_t, foe + 0x1F0), health, own);
    if (health <= 0) return 0;
    sh4c.r[0] = (uint32_t)(health - own);
    sh4c.pc = sh4c.pr;
    return 1;
}
/* "One Hit Kills: All": the bosses too, as in the Dreamcast version (day_kernel.c, where the why stands): at the entry of each boss's own routine for a shot's damage it keeps one point while it can
   be hit (+30h, bit 3); chapter 2's and 4's lose a quarter of the whole more with each hit, for they must go through all their places */
static int all(void) { return cheat("onehit", 4) && (!aim_osd || aim_osd("onehit") != 1); }
static int boss_last(uint32_t foe)
{
    static int say = -1; if (say < 0) say = getenv("HOTD_CHEATS_SAY") != 0;
    foe &= 0x1FFFFFFFu; if (!all() || foe < 0x0C020000u || foe > 0x0DFFE000u) return 0;
    int16_t *const h = &AT(int16_t, foe + 0x118); if (!(AT(uint32_t, foe + 0x30) & 8) || *h <= 1) return 0;
    if (say) fprintf(stderr, "boss: picture %lu, chapter %d, record %08X, health %d to 1\n", port_frames, AT(int16_t, 0x0C3D0800u) + 1, foe, *h);
    *h = 1; return 0;
}
int von_k_boss(void) { return boss_last(sh4c.r[4]); }
/* chapter 5's Magician as well: killed at its entrance it stood there for ever (2026-12-30, PC) */
static int boss_quarter(uint32_t foe)
{
    static uint32_t who; static int last, say = -1; if (say < 0) say = getenv("HOTD_CHEATS_SAY") != 0;
    foe &= 0x1FFFFFFFu; if (!all() || foe < 0x0C020000u || foe > 0x0DFFE000u) { who = 0; return 0; }
    int16_t *const h = &AT(int16_t, foe + 0x118); const int whole = h[1], now = *h;
    if (who == foe && now < last && now > 1 && whole > 3) {
        int to = now - whole / 4;
        /* chapter 4's has nine stages, each to the next ninth of its health, and goes on by one at a time: a quarter passed over two of them (day_kernel.c, 2027-01-01). So a hit ends the
           stage it is in and no more: the table 0C10DD50, the stage at +8 of the record 0C9B3770 points at, the twins of the Dreamcast's 0C4B0808 and 0C4B0EAC */
        if (AT(int16_t, 0x0C3D0800u) == 3) {
            const uint32_t r = AT(uint32_t, 0x0C9B3770u) & 0x1FFFFFFFu; const int stage = r >= 0x0C020000u && r < 0x0DFFE000u ? AT(uint8_t, r + 8) : 0;
            const int end = (int)((float)whole * AT(float, 0x0C10DD50u + 4u * (uint32_t)(stage & 15)));
            to = end < now ? end : now; if (say) fprintf(stderr, "boss: stage %d ends at %d\n", stage, end);
        }
        *h = (int16_t)(to < 1 ? 1 : to); if (say) fprintf(stderr, "boss: picture %lu, chapter %d, record %08X, health %d, hit to %d, now %d of %d\n", port_frames, AT(int16_t, 0x0C3D0800u) + 1, foe, last, now, *h, whole); }
    who = foe, last = *h; return 0;
}
int von_k_boss2(void) { return boss_quarter(sh4c.r[4]); }
int von_k_boss4(void) { return boss_quarter(AT(uint32_t, 0x0C3D1284u)); }        /* (chapter 5's) */
/* the OSD's "Region" (osd.txt), for tests HOTD_REGION=0..4 (Japan, USA, export, Australia, Korea). 0C067510 copies the board's own settings, which the BIOS keeps, to the game's: the first word
   (0C9D44EC) is the country, the game's byte 0C3D0B7E is that + 1. Read once, at the start: another choice starts the game again (aim.c, reset_line) */
int von_k_067510(void)
{
    const char *const e = getenv("HOTD_REGION"); int want = e ? atoi(e) : aim_osd ? aim_osd("region") : -1; if (!e && want >= 0 && want < 2) want ^= 1;   /* (the menu begins with USA, the board's own so far) */
    uint32_t *const now = &AT(uint32_t, 0x0C9D44ECu);
    fprintf(stderr, "hotdarc: region %u (the board's), %d chosen, picture %lu\n", *now, want, port_frames);
    if (want >= 0 && want <= 4) *now = (uint32_t)want;
    return 0;                                        /* the game's own code goes on */
}
/* the OSD's "Start at chapter" (osd.txt), for tests HOTD_STAGE=1..6: a new game (0C069B5C) sets the chapter (0C3D0800) and its part (0C3D0802) to 0, then calls 0C06A0D8: here the chapter chosen.
   The films between the games choose theirs elsewhere (0C02C4E0) */
int von_k_06a0d8(void)
{
    static int asked = -1; int16_t *const now = &AT(int16_t, 0x0C3D0800u);
    if (asked < 0) asked = getenv("HOTD_STAGE") ? atoi(getenv("HOTD_STAGE")) : 0;
    if ((sh4c.pr & 0x1FFFFFFFu) != 0x0C069B74u) return 0;
    const int stage = asked ? asked : aim_osd ? aim_osd("chapter") + 1 : 0;
    if (stage > 1 && stage <= 6 && !*now) *now = (int16_t)(stage - 1), fprintf(stderr, "hotdarc: a new game at chapter %d\n", stage);
    return 0;                                        /* the game's own code goes on */
}
/* 0C0686D2: one step (a byte) of the unpacker that works in the game's wait for the V-blank: 0C0A3BCC loads a piece from the ROM board (4 KB) and calls this 512 times, turn after turn. The same
   routine as the Dreamcast version's 0C01B78E (day_kernel.c, von_k_01b88c), its state at 0C3CEF58. (2026-12-30) The streets of the films come in this way, and with the little of a picture
   that is left here they came too late: the burning car before a black background. By hand: all the steps of the turn at once; r14 is the caller's count, left as after that many calls.
   State: +0 at work, +1 how far (1 a word, 2 copying, 0 the next of the queue), +2 +3 the queue's ends, +4 bits, +8 how many, +12 left to copy, +16 from, +20 packed, +24 to, +28 the queue
   (256 of packed, to). PND_UNPACK=0: the translation's; =2: both, compared (the translation's is kept) */
#define UP 0x0C3CEF58u
#define RAM_AT(a) (0x0C000000u | ((a) & 0x01FFFFFFu))
#define IN_RAM32(a) (((a) & 0x1C000000u) == 0x0C000000u)
#define UP_LOG 1100
static struct { uint32_t at; uint8_t was, now; } up_log[UP_LOG];
static int up_logged = -1;                           /* -1: not kept */
static inline void up_put(uint32_t a, uint8_t v)
{
    uint8_t *const p = &AT(uint8_t, RAM_AT(a));
    if (up_logged >= 0 && up_logged < UP_LOG) up_log[up_logged].at = RAM_AT(a), up_log[up_logged].was = *p, up_log[up_logged++].now = v;
    *p = v;
}
/* so many steps done; fewer than asked where the next block does not lie in RAM (left to the translation) */
static uint32_t unpack_steps(uint32_t steps)
{
    uint32_t bits = AT(uint32_t, UP + 4), n = AT(uint32_t, UP + 8), left = AT(uint32_t, UP + 12), from = AT(uint32_t, UP + 16), at = AT(uint32_t, UP + 20), to = AT(uint32_t, UP + 24), done = 0;
    uint8_t mode = AT(uint8_t, UP + 1), head = AT(uint8_t, UP + 2);
    const uint8_t tail = AT(uint8_t, UP + 3);
    if (mode && (!IN_RAM32(to) || !IN_RAM32(at) || (!(mode & 1) && !IN_RAM32(from)))) return 0;
#define BYTE(a) AT(uint8_t, RAM_AT(a))
#define BIT(t) do { t = b & 1; b >>= 1; if (!--m) { b = (uint32_t)(int32_t)(int8_t)BYTE(a); a++; m = 8; t = b & 1; b >>= 1; } } while (0)
    while (done < steps) {
        if (mode && !(mode & 1)) {                   /* copying: as much as there is of it */
            do {
                up_put(to++, BYTE(from)); from++; done++;
                if (left == 1) { mode = 1; break; }
                left--;
            } while (done < steps);
            continue;
        }
        uint32_t b = bits, m = n, a = at, o = to, t, back, len;
        if (!mode) goto next;
    word:
        BIT(t);
        if (t) { up_put(o, BYTE(a)); a++; bits = b, n = m, at = a, to = o + 1; done++; continue; }
        BIT(t);
        if (!t) {
            BIT(t); len = t; BIT(t); len = len * 2 + t + 1;
            back = BYTE(a) | 0xFFFFFF00u; a++;
        } else {
            const uint32_t lo = BYTE(a), hi = BYTE(a + 1); a += 2;
            back = lo | hi << 8;
            if (!back) goto next;
            back = back >> 3 | 0xFFFFE000u;
            if (lo & 7) len = (lo & 7) + 1;
            else len = BYTE(a), a++;
        }
        back += o;
        up_put(o, BYTE(back));
        bits = b, n = m, at = a, to = o + 1, from = back + 1, left = len, mode = 2; done++;
        continue;
    next:
        if (head == tail) {                          /* nothing more: the four bytes at once, what the last word left is kept */
            AT(uint32_t, UP + 4) = bits, AT(uint32_t, UP + 8) = n, AT(uint32_t, UP + 12) = left, AT(uint32_t, UP + 16) = from, AT(uint32_t, UP + 20) = at, AT(uint32_t, UP + 24) = to;
            AT(uint32_t, UP) = 0;
            return steps;
        }
        {
            const uint32_t q = UP + 28 + head * 8u, qa = AT(uint32_t, q), qo = AT(uint32_t, q + 4);
            if (!IN_RAM32(qa) || !IN_RAM32(qo)) { mode = 0; break; }
            a = qa, o = qo; head++;
            b = (uint32_t)(int32_t)(int8_t)BYTE(a); a++; m = 9; mode = 1;
        }
        goto word;
    }
#undef BIT
#undef BYTE
    AT(uint32_t, UP + 4) = bits, AT(uint32_t, UP + 8) = n, AT(uint32_t, UP + 12) = left, AT(uint32_t, UP + 16) = from, AT(uint32_t, UP + 20) = at, AT(uint32_t, UP + 24) = to;
    AT(uint8_t, UP + 1) = mode, AT(uint8_t, UP + 2) = head;
    return done;
}
/* PND_UNPACK=2: at a turn's first step all but the last are done here, noted and taken back; at its last step the translation has done them: compared */
static int unpack_both(uint32_t k)
{
    static uint8_t want[28]; static uint32_t asked, got; static unsigned long turns, bytes, bad;
    if (k == 512) {
        uint8_t was[28];
        for (int i = 0; i < 28; i++) was[i] = AT(uint8_t, UP + i);
        up_logged = 0; asked = 511; got = unpack_steps(asked);
        for (int i = 0; i < 28; i++) want[i] = AT(uint8_t, UP + i), AT(uint8_t, UP + i) = was[i];
        for (int i = up_logged; i--;) AT(uint8_t, up_log[i].at) = up_log[i].was;
    } else if (k == 1 && up_logged >= 0) {
        int wrong = 0;
        if (got == asked) {
            for (int i = 0; i < 28; i++) wrong += AT(uint8_t, UP + i) != want[i] && AT(uint8_t, UP);
            for (int i = 0; i < up_logged; i++) {    /* (a place written twice: its last) */
                int last = 1;
                for (int j = i + 1; j < up_logged && last; j++) last = up_log[j].at != up_log[i].at;
                wrong += last && AT(uint8_t, up_log[i].at) != up_log[i].now;
            }
            turns++, bytes += (unsigned long)up_logged;
            if (wrong && bad++ < 10) fprintf(stderr, "unpack: turn %lu: %d bytes not as the translation's\n", turns, wrong);
            if (turns % 2000 == 0) fprintf(stderr, "unpack: %lu turns, %lu bytes compared, %lu turns wrong\n", turns, bytes, bad);
        }
        up_logged = -1;
    }
    return 0;
}
/* 0C06863C(r4 packed, r5 to): the whole unpacker, loading screens; r0 how many bytes, r3 where they begin. By hand from RAM to RAM (2027-01-01); elsewhere the translation's, as with PND_UNPACK=0.
   =2: unpacked here beside it and compared at the next call, before that writes anything */
static uint32_t unpack_all(uint32_t a, uint32_t to, uint8_t *out, uint32_t most, uint32_t *end)
{
    uint32_t o = 0, m = 9, b = (uint32_t)(int32_t)AT(int8_t, RAM_AT(a)), t; a++;
#define BYTE(x) AT(uint8_t, RAM_AT(x))
#define BIT(t) do { t = b & 1; b >>= 1; if (!--m) { b = (uint32_t)(int32_t)(int8_t)BYTE(a); a++; m = 8; t = b & 1; b >>= 1; } } while (0)
    for (;;) {
        BIT(t);
        if (t) { if (o >= most) return 0; out[o++] = BYTE(a); a++; continue; }
        BIT(t);
        uint32_t back, len;
        if (!t) {
            BIT(t); len = t; BIT(t); len = len * 2 + t + 2;
            back = BYTE(a) | 0xFFFFFF00u; a++;
        } else {
            const uint32_t lo = BYTE(a), hi = BYTE(a + 1); a += 2;
            back = lo | hi << 8;
            if (!back) break;
            back = back >> 3 | 0xFFFFE000u;
            if (lo & 7) len = (lo & 7) + 2; else len = BYTE(a) + 1u, a++;
        }
        if (o + len > most) return 0;
        for (; len; len--, o++) { const uint32_t f = o + back; out[o] = f < o ? out[f] : BYTE(to + f); }      /* (from before its beginning: what lies there) */
    }
#undef BIT
#undef BYTE
    *end = a; return o;
}
int von_k_06863c(void)
{
    extern void von_over(u32 lo, u32 hi);
    static int how = -1; static uint8_t *side; static uint32_t was_to, was_n; static unsigned long calls, bytes, bad, left;
    if (how < 0) how = getenv("PND_UNPACK") ? atoi(getenv("PND_UNPACK")) : 1;
    von_over(0, 0x1FFFFFFFu);
    if (was_n) { bad += memcmp(side, &AT(uint8_t, RAM_AT(was_to)), was_n) != 0; was_n = 0; if (calls % 100 == 0) fprintf(stderr, "unpack, whole: %lu calls, %lu bytes, %lu not as the translation's, %lu left to it\n", calls, bytes, bad, left); }
    const uint32_t a = sh4c.r[4], to = sh4c.r[5]; uint32_t end = 0;
    if (!how || !IN_RAM32(a) || !IN_RAM32(to)) { left++; return 0; }
    const uint32_t room = 0x02000000u - (to & 0x01FFFFFFu), most = room < 0x00400000u ? room : 0x00400000u;
    if (how == 2 && !side && !(side = malloc(0x00400000u))) return 0;
    const uint32_t n = unpack_all(a, to, how == 2 ? side : &AT(uint8_t, RAM_AT(to)), most, &end);
    if (!n) { left++; return 0; }                    /* (too long, or nothing: again by the translation, from the beginning) */
    calls++, bytes += n;
    if (how == 2) { was_to = to, was_n = n; return 0; }
    sh4c.r[4] = end; sh4c.r[5] = to + n; sh4c.r[3] = to; sh4c.r[0] = n;
    sh4_budget -= 200 + (int)(n < 100000 ? n : 100000);
    sh4c.pc = sh4c.pr;
    return 1;
}
int von_k_0686d2(void)
{
    static int how = -1;
    if (how < 0) how = getenv("PND_UNPACK") ? atoi(getenv("PND_UNPACK")) : 1;
    /* (2027-01-01) the same loop of 512 stands in two more places, its count and this routine's address in other registers: loading screens wait in them until all has come: 7 and 9 seconds
       of a still picture before chapters 2 and 3, 5.2 million calls, half of them with nothing to unpack */
    static const struct { uint32_t back; uint8_t count, fn; } L[3] = { { 0x0C0A3BE8u, 14, 13 }, { 0x0C0A3F8Au, 13, 12 }, { 0x0C0A4022u, 11, 10 } };
    const uint32_t back = sh4c.pr & 0x1FFFFFFFu; int l = 0;
    while (l < 3 && L[l].back != back) l++;
    if (l == 3) return 0;
    uint32_t *const count = &sh4c.r[L[l].count];
    const uint32_t k = *count;
    if (!how || (sh4c.r[L[l].fn] & 0x1FFFFFFFu) != 0x0C0686D2u || !k || k > 512) return 0;
    if (!AT(uint8_t, UP)) {                          /* nothing to unpack: the turn's other calls would find the same */
        if (how == 2) return 0;
        *count = 1; sh4c.r[0] = 0; sh4_budget -= 40;
        sh4c.pc = sh4c.pr;
        return 1;
    }
    { extern void von_over(u32 lo, u32 hi); const u32 to = AT(uint32_t, UP + 24); von_over(to - 0x2000u, to + 0x2000u); }     /* a model of before that the second core still reads */
    if (how == 2) return unpack_both(k);
    const uint32_t done = unpack_steps(k);
    if (!done) return 0;
    *count = k - done + 1;
    sh4c.r[0] = 0;
    sh4_budget -= 600;
    sh4c.pc = sh4c.pr;
    return 1;
}
/* 0C0B6B90(fr4 width by height, fr5 near, fr6 far, r4 angle): the view, set at every picture (0C09A758). Near is 0.00001 here and 0.001 in the Dreamcast version: polygons under the camera are cut
   there, and so near their corners lie some 10^9 beside the screen, 1/z 100000: what the core makes of the texture on the rest slides (the floors indoors, "swimmy"; solid on the Dreamcast).
   The Dreamcast's near, then the game's own routine. HOTD_NEAR=0: as the game has it */
int von_k_0b6b90(void)
{
    static int on = -1;
    if (on < 0) on = !(getenv("HOTD_NEAR") && atoi(getenv("HOTD_NEAR")) == 0);
    float *const near_ = (float *)&sh4c.fr[5];
    if (on && *near_ > 0.0f && *near_ < 0.0005f) *near_ = 0.001f;
    return 0;
}
#endif
