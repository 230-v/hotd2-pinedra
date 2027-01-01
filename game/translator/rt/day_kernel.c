/* (The House of the Dead 2 has the same library: 0C040360 is 8C01D6C0, 0C047368 8C01A644, 0C03FAC0 8C01A028, 0C03FC1C 8C01A1D4; hotd/port/tr.json) */
/* day_kernel.c (another Dreamcast game, 2026-12-29): the 3D library's routines that take most of a race's frame, by hand after the SH-4's text.

     8C01D6C0  a part's strips, nothing cut: turned, lit, to the tile accelerator   (von_k_01d6c0)
     8C01A644  bytes set to a value (the library's memset)                          (von_k_01a644)
     8C01A028  the compiler's division, r1 by r0, and 8C01A1D4, what is left of it  (von_k_01a028, von_k_01a1d4)
     8C049890  the cars' reflections: waits for that model's strips, no more                 (von_k_049890)

   Asked at the translated function's entry as von_kernel.c's (von_tr.py, port/tr.json "hand"); 0, with nothing touched: the translation goes on. VON_NATIVE=0: never.

   8C01D6C0: r4 at a strip's third word (its count; the flags lie two words earlier, read by the caller), r5 the list's place, r6 the store queue's. A vertex: 32 bytes, x y z,
   normal, u v, in the strip itself (bit 0 of x set), or a zero bit and how far away it lies from the end of these two words. After a strip the next one's flags: above 0
   with bit 7, it goes on with the same header. r8: 0 lit; an odd number not lit; else lit and with a shine, r8 the shine's table.
   The strips' words are read here, for where the list goes on; the points are turned by the worker on the second core (von_worker.c), or here where there is none. */
#include "sh4_tr.h"
/* The arcade's House of the Dead 2 (PORT_HOTD2A, hotdarc/port/tr.json) has them too, a little newer (2026-12-30): the shine is a power (its number r8, 4 to 28h, a step into a row of
   multiplications) and no table, a strip's corners have their own address as first word, and the lamps lie elsewhere */
#if defined(PORT_HOTD2) || defined(PORT_HOTD2A)
#define HOTD_LIB 1
#endif
#ifdef PORT_HOTD2A
#define LAMP_AT 0x0C9BF918u
#define LAMP_MASK 0x0C0CBC30u
#define LAMP_AMB 0x0C0CBC24u
#define LAMP_BASE 0x0C0CB9A0u
#define LAMP_SLOTS 0x0C0CB9F8u
#else
#define LAMP_AT 0x0C4C4818u
#define LAMP_MASK 0x0C04DAB0u
#define LAMP_AMB 0x0C04DAA4u
#define LAMP_BASE 0x0C04D860u
#define LAMP_SLOTS 0x0C04D8B8u
#endif
#if defined(SH4_TR)
#undef c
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
void pvr_ta_write32(const u32 *w);
int pvr_ta_plain(void);
int pvr_ta_plain64(void);
int pvr_ta_raw_on(void);

int von_native = -1;
static int on(void)
{
    if (__builtin_expect(von_native < 0, 0)) { const char *e = getenv("VON_NATIVE"); von_native = !e || atoi(e) != 0; }
    return von_native && !sh4c.sz && !sh4c.prec;
}
#define P(a) ((void *)SH4_RAMP(a))
#define W(a) (*(const u32 *)P(a))
static inline u32 fbits(float f) { u32 u; memcpy(&u, &f, 4); return u; }
static inline float dot4(const float *a, const float *b) { return SH4_FAST_V ? pnd_fipr_fast(a, b) : sa_fipr(a, b); }
static inline s32 ftrc(float x) { return x >= 2147483648.0f ? 0x7FFFFFFF : x <= -2147483648.0f ? (s32)0x80000000 : (s32)x; }

#ifdef PORT_HOTD2A
/* s: how far a corner's normal looks half way between light and eye; no: r8, which power */
#define SHINE_OK(r8) (!((r8) & 3) && (r8) <= 0x28u)
static inline float shine_of(float s, u32 no)
{
    if (!(s > 0.0f)) return 0.0f;
    s *= s; s += s;
    if (!(s > 1.0f)) return 0.0f;
    s -= 1.0f; s *= s;
    const float s2 = s * s;
    switch (no >> 2) {
    default: return s;
    case 2: return s2;
    case 3: return s * s2;
    case 4: return s2 * s2;
    case 5: return s * (s2 * s2);
    case 6: return s * s2 * s2;
    case 7: return s * s2 * (s2 * s2);
    case 8: { const float a = s2 * s2; return a * a; }
    case 9: { float a = s2 * s2; a *= a; return a * a; }
    case 10: { float a = s2 * s2; a *= a; a *= a; return a * a; }
    }
}
#endif
#define HOLD 64
enum { LIT, PLAIN, SHINY };
struct strips { u32 kind; float m[16], light[4], half[4]; u32 at, table, q, n, ram, threes; const char *src; };   /* src: where the corners are read: the game's own memory, or a copy of them (hand_over). threes: single triangles, one count before all of them (0C040D60) */
_Static_assert(sizeof(struct strips) <= VON_JOB_MAX, "VON_JOB_MAX");

/* where the vertices go: the worker's place, the queue's words, or each the way a flush takes */
enum { TO_CORE, TO_QUEUE, TO_FLUSH, TO_RAM };      /* TO_RAM: a list the game gathers in memory and sends by DMA later (hw.c ch2_dma waits for von_ram_jobs) */
int von_ram_jobs;
/* (2026-12-30) Strips wholly past one side of the screen: more than half of the corners in House of the Dead 2's blade fight. The core cuts, sets up and then drops each of their
   triangles, 100 to 200 clocks each, and was late for it (20 ms a picture of which 8 drawing). Their places in the list are given out before, so they stay, but each corner
   gets the "last of its strip" bit: no triangle is made of them. A strip not whole in the hold is left alone. wide: a corner is two rows. *mid: the hold begins inside a strip.
   PND_ALL_STRIPS=1: off */
#define ROOM 32.0f                              /* (pixels to spare: von_emit may move the picture 16 lines) */
static void unseen(u32 (*w)[8], u32 k, u32 wide, int *mid)
{
    static int off = -1;
    if (off < 0) off = getenv("PND_ALL_STRIPS") != 0;
    if (off) return;
    const u32 step = wide ? 2 : 1;
    u32 first = 0, l = 1, r = 1, u = 1, d = 1;
    for (u32 i = 0; i < k; i += step) {
        const float *p = (const float *)(const void *)w[i];
        l &= p[1] < -ROOM; r &= p[1] > 640.0f + ROOM; u &= p[2] < -ROOM; d &= p[2] > 480.0f + ROOM;
        if (!(w[i][0] >> 28 & 1)) continue;
        if (!*mid && (l | r | u | d)) for (u32 e = first; e < i; e += step) w[e][0] |= 0x10000000u;
        *mid = 0; first = i + step; l = r = u = d = 1;
    }
    if (first < k) *mid = 1;
}
static void give(const u32 *w, u32 k, int way, u32 q, u32 kind)
{
    (void)q; (void)kind;
#ifdef SH4_TR_CHECK
    /* (words 6 and 7 of plain strips are stored once, at the start: von_k_01d6c0) */
    if (sh4_wlog_on) for (u32 i = 0; i < k; i++) for (u32 e = 0; e < (kind == PLAIN ? 6 : 8); e++) sh4_wlog(q + 32 * i + 4 * e, 4, w[8 * i + e]);
#endif
    if (way == TO_RAM) memcpy(P(0x0C000000u | (q & 0x03FFFFFFu)), w, 32 * k);
    else if (way == TO_CORE) von_emit(w, k);
    else if (way != TO_QUEUE || !von_put(w, 32 * k)) for (u32 i = 0; i < k; i++) pvr_ta_write32(w + 8 * i);
}
static void turn_all(const struct strips *j, int way, int worker)
{
    static __attribute__((aligned(32))) u32 hold[2][HOLD][8];        /* (two threads at most: the worker's, the game's) */
    u32 (*w)[8] = hold[worker];
    const char *s = j->src;
    const u32 shiny = j->kind == SHINY;
#ifndef PORT_HOTD2A
    const float *const table = shiny ? P(j->table) : 0;
#endif
    int mid = 0;
    u32 k = 0, q = j->q, pcw = j->kind == LIT ? q + 32 : q - 32;
#ifdef NEON
    const float32x4_t m0 = vld1q_f32(j->m), m1 = vld1q_f32(j->m + 4), m2 = vld1q_f32(j->m + 8), m3 = vld1q_f32(j->m + 12);
#endif
    if (j->threes) s += 4;
    for (u32 left = j->n; left;) {
        s32 n = 3;
        if (!j->threes) n = *(const s32 *)s, s += 4;
        do {
            const float *v;
            if (*(const u32 *)s & 1) { v = (const float *)s; s += 32; }
            else { v = (const float *)(s + 8 + *(const s32 *)(s + 4)); s += 8; }
            __builtin_prefetch(s + 32);
            if (!(*(const u32 *)s & 1) && n > 1) __builtin_prefetch(s + 8 + *(const s32 *)(s + 4));
            if (k == HOLD) { if (way != TO_RAM) unseen(w, k, 0, &mid); give(w[0], k, way, q - 32 * k, j->kind); k = 0; }
            u32 *o = w[k++];
            float t[4];
#ifdef NEON
            const float32x4_t p = vld1q_f32(v);
            float32x4_t r = vmulq_lane_f32(m0, vget_low_f32(p), 0);
            r = vmlaq_lane_f32(r, m1, vget_low_f32(p), 1);
            r = vmlaq_lane_f32(r, m2, vget_high_f32(p), 0);
            r = vaddq_f32(r, m3);
            t[0] = vgetq_lane_f32(r, 0); t[1] = vgetq_lane_f32(r, 1); t[2] = vgetq_lane_f32(r, 2);
#else
            { const float p[4] = { v[0], v[1], v[2], 1.0f }; if (SH4_FAST_V) pnd_ftrv_fast(j->m, p, t); else sa_ftrv(j->m, p, t); }
#endif
            const float d = 1.0f / t[0];
            left--;
            /* (the parameter's word is the queue's own address, halved for the strip's last: its top bits are a vertex's, and nothing reads the others) */
#ifdef HOTD_LIB                               /* the same library a little older: the last's word is all ones */
            if (n == 1) o[0] = 0xFFFFFFFFu;
#else
            if (n == 1) o[0] = (u32)((s32)(j->kind == PLAIN ? q + 24 : q + 32) >> 1);
#endif
#ifdef HOTD_LIB                               /* (and the shiny kind's is its own address) */
            else if (j->kind == SHINY) o[0] = q;
#endif
#ifdef PORT_HOTD2A
            else if (1) o[0] = q;
#endif
            else o[0] = j->kind == PLAIN ? q + 24 : pcw;
            pcw = q;
            o[1] = fbits(t[1] * d); o[2] = fbits(t[2] * d); o[3] = fbits(d);
            memcpy(o + 4, v + 6, 8);
            if (j->kind == PLAIN) o[6] = 0x3F800000u, o[7] = 0;
            else {
                const float nl[4] = { v[4], v[5], v[3], 0.0f };
                float a = dot4(nl, j->light), shine = 0.0f, l = j->light[3];
                if (a > 0.0f) {
                    if (shiny) {
                        const float nh[4] = { v[4], v[5], v[3], a }, h[4] = { j->half[0], j->half[1], j->half[2], 0.0f };
#ifdef PORT_HOTD2A
                        shine = shine_of(dot4(nh, h), j->table);
#else
                        const s32 i = ftrc(dot4(nh, h));
                        if (i > 309) memcpy(&shine, (const char *)table + (u32)i * 4, 4);
#endif
                    }
                    l += a;
                }
                o[6] = fbits(l); o[7] = fbits(shine);
            }
            q += 32;
        } while (--n);
        if (!j->threes) s += 4;                  /* the next strip's flags */
    }
    if (k && way != TO_RAM) unseen(w, k, 0, &mid);
    if (k) give(w[0], k, way, q - 32 * k, j->kind);
    if (!worker) for (u32 i = k > 2 ? k - 2 : 0; i < k; i++) memcpy(hw_sq_kept[((q >> 5) - (k - i)) & 1], w[i], 32);
}
#ifdef HOTD_LIB
static u32 lamps_run(const void *job);
#endif
uint32_t von_model_run(const void *job)
{
    const struct strips *j = job;
#ifdef HOTD_LIB
    if (j->kind >= 16) return lamps_run(job);
#endif
    turn_all(j, j->ram ? TO_RAM : TO_CORE, 1);
    return j->ram ? 0 : j->n;
}
/* 8C01D6C0 */
uint32_t von_place(void);
void von_wait_for(uint32_t place);
#define SENT 1024u                               /* as many as the queue holds */
static struct { u32 at, place, lo, hi; } sent[SENT];     /* lo to hi: all the corners the job reads, also those its strips take from elsewhere */
static inline void reach(const u32 *s, u32 at, const u32 *first, u32 *lo, u32 *hi)      /* a corner told by where it is */
{
    const u32 v = at + 4 + (u32)(s - first) * 4 + 8 + s[1];
    if (v < *lo) *lo = v;
    if (v + 32 > *hi) *hi = v + 32;
}
static u32 n_sent;
/* 2026-12-31: a model bent and drawn several times a picture (each zombie's parts, chapter 3's street of the arcade House of the Dead 2: 9 waits and 3.2 of 16 ms a picture): the game had to wait
   until the worker had read it before it could bend it again. A model that was waited for once is from then on handed over as a copy: the job reads that, and nobody waits. The ring's sixteen
   parts: before one is used again the last job that reads it is done. PND_HAND=0: off, 2: every model (a test) */
extern unsigned long port_frames;
#define HAND_PART 0x20000u
static __attribute__((aligned(64))) char hand_ring[16][HAND_PART];
static u32 hand_place[16], hand_used[16], hand_now, hand_at, again[1024]; static unsigned long hand_n, hand_bytes;
static void again_wait(u32 i) { const u32 a = sent[i].at; if (a) again[a >> 5 & 1023] = a; von_wait_for(sent[i].place); }
static const char *hand_over(u32 start, u32 *lo, u32 *hi)       /* lo to hi: all it reads; both 0 when copied */
{
    static int mode = -1;
    if (mode < 0) { const char *e = getenv("PND_HAND"); mode = e ? atoi(e) : 1; }
    const u32 from = *lo & ~31u, n = *hi - from;
    if (!mode || (mode < 2 && again[start >> 5 & 1023] != start) || n > 0x10000u) return P(start);
    if (hand_at + n > HAND_PART) {
        hand_now = (hand_now + 1) & 15; hand_at = 0;
        if (hand_used[hand_now]) von_wait_for(hand_place[hand_now]);
        hand_used[hand_now] = 0;
    }
    if (hand_n == 0 || hand_n == 9999) fprintf(stderr, "day_kernel: %lu models handed to the worker as copies, %lu KB, picture %lu\n", hand_n + 1, hand_bytes >> 10, port_frames);
    char *const to = hand_ring[hand_now] + hand_at;
    memcpy(to, P(from), n);
    hand_at += (n + 63) & ~63u; hand_n++; hand_bytes += n;
    *lo = *hi = 0;
    return to + (start - from);
}
static void note_sent(u32 start, u32 lo, u32 hi)
{
    const u32 i = n_sent++ % SENT, place = von_place();
    if (!hi) hand_place[hand_now] = place, hand_used[hand_now] = 1;
    sent[i].at = hi ? start : 0; sent[i].place = place; sent[i].lo = lo & 0x1FFFFFFFu; sent[i].hi = hi & 0x1FFFFFFFu;
}
static unsigned long declined[8], shiny_calls;
__attribute__((destructor)) static void told(void)
{
    if (getenv("VON_WORKER_STATS")) fprintf(stderr, "8C01D6C0 left to the translation: %lu state, %lu address, %lu the queue's, %lu count, %lu list; %lu shiny calls\n", declined[0], declined[1], declined[2], declined[3], declined[4], shiny_calls);
}
#define NO(i) do { declined[i]++; return 0; } while (0)
#ifdef HOTD_LIB
#define SHINY_R14 ((s32)flags <= 0 ? at + 4 : at + 8)
#else
#define SHINY_R14 (at - 32)
#endif
static int strips_go(const u32 threes)
{
    if (!on()) NO(0);
    const u32 start = sh4c.r[4], q = sh4c.r[6], r8 = sh4c.r[8];
    const u32 kind = !r8 ? LIT : (r8 & 1) ? PLAIN : SHINY;
    if (kind == SHINY && ++shiny_calls % 5000 == 1 && getenv("VON_WORKER_STATS")) fprintf(stderr, "shiny calls by hand: %lu\n", shiny_calls);
#ifdef PORT_HOTD2A
    if (kind == PLAIN || !SHINE_OK(r8)) NO(1);
#else
#define SHINE_OK(r8) (!((r8) & 3) && SH4_RAM1(r8))
#endif
    if (!SH4_RAM1(start) || q >> 26 != 0xE0000000u >> 26 || (q & 31) || (kind == SHINY && !SHINE_OK(r8))) { static int n; if (n++ < 12) fprintf(stderr, "8C01D6C0: r4 %08X r6 %08X r8 %08X\n", start, q, r8); NO(1); }
    const u32 qacr = *(const u32 *)GA(0xFF000038u) & 0x1C, ram = qacr == 0x0C;
    if (qacr != (*(const u32 *)GA(0xFF00003Cu) & 0x1C) || !(ram || (qacr == 0x10 && !(q & 0x01800000u)))) NO(2);
    /* where the list goes on, and how many vertices there are */
    u32 at = start, total = 0, flags, last = 0, lo = start, hi = start;
    for (;;) {
        const u32 n = threes ? 3 * W(at) : W(at);
        if (n - 1 >= 4096) NO(3);
        const u32 *s = P(at + 4);
        const u32 *const first = s;
        for (u32 i = n; i; i--) {
            __builtin_prefetch(s + 32);          /* (nothing here but waiting for each corner's memory: 7 of 16 ms in the arcade's chapter 3; the A9 fetches four lines at once) */
            const u32 *next = s + ((s[0] & 1) ? 8 : 2);
            if (!(s[0] & 1)) reach(s, at, first, &lo, &hi);
            if (i == 1) last = (s[0] & 1) ? (u32)(s - first) * 4 + at + 4 : (u32)(next - first) * 4 + at + 4 + s[1];
            s = next;
        }
        total += n;
        at += 4 + (u32)(s - first) * 4;
        if (total > 16384 || !SH4_RAM1(at)) NO(4);
        flags = W(at);
        if (threes || (s32)flags <= 0 || !(flags & 128)) break;
        at += 4;
    }
    struct strips here, *j = &here;
    const int plain = pvr_ta_plain() && !pvr_ta_raw_on(), later = (ram || plain || von_check) && von_worker_on();
    if (at > hi) hi = at;
    const char *const src = later ? hand_over(start, &lo, &hi) : P(start);
    if (later) j = von_job();
    j->src = src;
    memcpy(j->m, sh4c.xf, 64);
    memcpy(j->light, sh4c.fr + 12, 16); memcpy(j->half, sh4c.fr + 8, 16);
    j->at = start; j->table = r8; j->kind = kind; j->q = q; j->n = total; j->ram = ram; j->threes = threes;
    if (kind == PLAIN) for (u32 i = 0; i < 2; i++) {
        SH4_WLOG(q - 8 + 32 * i, 4, 0x3F800000u); SH4_WLOG(q - 4 + 32 * i, 4, 0);
        hw_sq_kept[i][6] = 0x3F800000u; hw_sq_kept[i][7] = 0;
    }
    if (later) {
        if (von_check) here = *j;
        von_job_send();
        note_sent(start, lo, hi);
        if (ram) von_ram_jobs = 1;
        else if (von_check) { von_muted = 1; turn_all(&here, TO_QUEUE, 0); von_muted = 0; }
    } else turn_all(j, ram ? TO_RAM : plain ? TO_QUEUE : TO_FLUSH, 0);
    sh4c.r[4] = at; sh4c.r[5] += 32 * total; sh4c.r[6] = q + 32 * total;
    sh4c.r[0] = flags; if (threes) sh4c.r[9] = 0;
#ifdef PORT_HOTD2A
    sh4c.r[14] = threes ? at : SHINY_R14; if (1) ; else
#endif
    sh4c.r[14] = kind == PLAIN ? W(at + 4) : kind == SHINY ? (threes ? at : SHINY_R14) : (total & 1) ? last + 24 : W(at + 4);
    sh4_budget -= 20 + 30 * (int)total;
    sh4c.pc = sh4c.pr;
    return 1;
}
int von_k_01d6c0(void) { return strips_go(0); }
#ifdef HOTD_LIB
/* 0C040D60 (2026-12-30): the same three kinds as single triangles: their number, then three corners each */
int von_k_040d60(void)      /* PND_THREES=0: left to the translation */
{
    static int off = -1;
    if (off < 0) { const char *e = getenv("PND_THREES"); off = e && !atoi(e); }
    return off ? 0 : strips_go(1);
}
#endif
#ifdef HOTD_LIB
/* ---- The House of the Dead 2's strips lit by lamps (2026-12-30): 0C043DE0, nothing cut, and 0C044260, cut at the near plane; and the ordinary ones (one light, 32 bytes a
   corner: 0C040360 is 8C01D6C0) cut there: 0C0406C0, strips, and 0C040B60, single triangles; they do the same with fewer words, "narrow" here, caller 0C03FFA0's loop. The caller (0C043A60) alone calls them, and
   takes r4, r5, r6, r10 to r12 from them and nothing else. A corner: 64 bytes, colours as floats. Lamps: 0C4C4818, 176 bytes each, those whose bit is set in 0C04DAB0;
   0C04DAA0 the light from everywhere, 0C04D860 the colour. r8 below 0: no lamps, full light. For 0C044260 r12 the near plane (its bits, against the fourth word of
   a turned point: more than it is behind the plane; bit 0: one colour a triangle, its last corner's), r7 one over it.
   All of it goes to the worker, which reads the corners where they lie. How many corners a cut strip gives is not known then: r5 and r6, the place in the list, go on by
   the strip's own number. That is only so where the list goes straight to the tile accelerator (any place there is the same); a list in memory is done here, exactly. */
struct lamp { s32 type; float pos[3], col[3], dir[3], range, k2, k0, k1, edge, soft; };
#define LAMPS 3
struct lamps { u32 kind; float m[16]; u32 at, q, n, ram, near, dark; float inv; const char *src;
    union { struct { float amb[3], base[4]; u32 n_lamps, s67[4][2]; struct lamp l[LAMPS]; }; struct { float light[4], half[4]; u32 table; }; }; };
_Static_assert(sizeof(struct lamps) <= VON_JOB_MAX, "VON_JOB_MAX");
struct corner { float d, x, y, w; u32 u, v, s6, s7; float c[4]; };
struct sink { u32 (*w)[8]; u32 k, q, total; int way; u32 wide; int mid; };

#include "interp_fmac.h"
static inline float fmac(float a, float b, float c)
{
    if (SH4_FAST_V) return a * b + c;
    const u32 r = interp_fmac(fbits(a), fbits(b), fbits(c)); float f; memcpy(&f, &r, 4); return f;
}
static inline float over_root(float x)
{
#ifdef NEON
    if (SH4_FAST_V) {
        const float32x2_t v = vdup_n_f32(x); float32x2_t e = vrsqrte_f32(v);
        e = vmul_f32(e, vrsqrts_f32(vmul_f32(v, e), e)); e = vmul_f32(e, vrsqrts_f32(vmul_f32(v, e), e));
        return vget_lane_f32(e, 0);
    }
#endif
    return sa_fsrra(x);
}
static inline void sink_out(struct sink *o)
{
    if (!o->k) return;
    if (o->way != TO_RAM) unseen(o->w, o->k, o->wide, &o->mid);
    if (o->way == TO_RAM) memcpy(P(0x0C000000u | ((o->q - 32 * o->k) & 0x03FFFFFFu)), o->w, 32 * o->k);
    else if (o->way == TO_CORE) von_emit(o->w[0], o->k);
    else if (o->way != TO_QUEUE || !von_put(o->w[0], 32 * o->k)) for (u32 i = 0; i < o->k; i++) pvr_ta_write32(o->w[i]);
    o->k = 0;
}
/* a corner's 16 words; logged: which of them the original stores (for the check) */
static inline u32 *sink_next(struct sink *o) { if (o->k == HOLD) sink_out(o); u32 *w = o->w[o->k]; o->k += 2; o->q += 64; o->total++; return w; }
static inline u32 *sink_next32(struct sink *o) { if (o->k == HOLD) sink_out(o); u32 *w = o->w[o->k++]; o->q += 32; o->total++; return w; }
#ifdef SH4_TR_CHECK
#define LOGGED(w, mask) do { if (sh4_wlog_on) for (u32 e_ = 0; e_ < 16; e_++) if ((mask) >> e_ & 1) sh4_wlog(o->q - 64 + 4 * e_, 4, (w)[e_]); } while (0)
#else
#define LOGGED(w, mask) ((void)0)
#endif
static inline void turned(const float *m, const float *v, float *t)
{
#ifdef NEON
    if (SH4_FAST_V) {
        const float32x4_t p = vld1q_f32(v);
        float32x4_t r = vmulq_lane_f32(vld1q_f32(m), vget_low_f32(p), 0);
        r = vmlaq_lane_f32(r, vld1q_f32(m + 4), vget_low_f32(p), 1);
        r = vmlaq_lane_f32(r, vld1q_f32(m + 8), vget_high_f32(p), 0);
        vst1q_f32(t, vaddq_f32(r, vld1q_f32(m + 12)));
        return;
    }
#endif
    const float p[4] = { v[0], v[1], v[2], 1.0f };
    if (SH4_FAST_V) pnd_ftrv_fast(m, p, t); else sa_ftrv(m, p, t);
}
static inline float dot3(float a0, float a1, float a2, float b0, float b1, float b2)
{
    if (SH4_FAST_V) return a0 * b0 + a1 * b1 + a2 * b2;
    const float a[4] = { a0, a1, a2, 0.0f }, b[4] = { b0, b1, b2, 0.0f };
    return sa_fipr(a, b);
}
static inline void shaded(const struct lamps *j, const float *v, float *c)
{
    c[0] = j->base[0];
    if (j->dark) { c[1] = j->base[1]; c[2] = j->base[2]; c[3] = j->base[3]; return; }
    float r = j->amb[0], g = j->amb[1], b = j->amb[2];
    for (const struct lamp *l = j->l, *const end = l + j->n_lamps; l != end; l++) {
        float a;
        if (l->type == 2) {
            a = dot3(l->pos[0], l->pos[1], l->pos[2], v[3], v[4], v[5]);
            if (0.0f > a) continue;
        } else {
            const float x = l->pos[0] - v[0], y = l->pos[1] - v[1], z = l->pos[2] - v[2];
            a = dot3(x, y, z, v[3], v[4], v[5]);
            if (0.0f > a) continue;
            const float d2 = dot3(x, y, z, x, y, z);
            if (!(l->range > d2)) continue;
            const float i = over_root(d2);
            a *= i;
            if (l->type != 3) {
                float s = fmac(l->dir[2], z, fmac(l->dir[1], y, l->dir[0] * x));
                s = -s * i;
                if (l->edge > s) continue;
                a *= (s - l->edge) * l->soft;
            }
            const float f = fmac(d2 * i, l->k1, fmac(d2, l->k2, l->k0));
            if (f > 1.0f) a /= f;
        }
        r = fmac(a, l->col[0], r); g = fmac(a, l->col[1], g); b = fmac(a, l->col[2], b);
    }
    c[1] = j->base[1] * r; c[2] = j->base[2] * g; c[3] = j->base[3] * b;
}
/* the ordinary light, c[0], and the shine, c[1] (turn_all's, but for a corner turned away where there is no light: that one keeps the light from everywhere) */
static inline void shaded1(const struct lamps *j, const float *v, float *c)
{
    const float nl[4] = { v[4], v[5], v[3], 0.0f };
    const float a = dot4(nl, j->light);
    c[0] = j->light[3]; c[1] = 0.0f;
    if (!(a > 0.0f)) return;
    if (j->dark) { c[0] = 1.0f; return; }
    c[0] += a;
    if (j->table) {
        const float nh[4] = { v[4], v[5], v[3], a }, h[4] = { j->half[0], j->half[1], j->half[2], 0.0f };
#ifdef PORT_HOTD2A
        c[1] = shine_of(dot4(nh, h), j->table);
#else
        const s32 i = ftrc(dot4(nh, h));
        if (i > 309) memcpy(&c[1], (const char *)P(j->table) + (u32)i * 4, 4);
#endif
    }
}
static inline const float *corner_at(const char **s)
{
    const char *p = *s;
    if (*(const u32 *)p & 1) { *s = p + 32; __builtin_prefetch(p + 64); return (const float *)p; }
    *s = p + 8;
    if (!(*(const u32 *)(p + 8) & 1)) __builtin_prefetch(p + 16 + *(const s32 *)(p + 12));
    return (const float *)(p + 8 + *(const s32 *)(p + 4));
}
static void whole(const struct lamps *j, struct sink *o)
{
    const char *s = j->src;
    for (u32 left = j->n, first = 1; left; s += 4) {
        for (s32 n = *(const s32 *)s, k = (s += 4, n); k; k--, left--) {
            const float *v = corner_at(&s);
            float t[4];
            turned(j->m, v, t);
            const float d = 1.0f / t[0];
            const u32 q = o->q;
            u32 *w = sink_next(o);
            w[0] = k == 1 ? 0xFFFFFFFFu : q;
            w[1] = fbits(t[1] * d); w[2] = fbits(t[2] * d); w[3] = fbits(d);
            memcpy(w + 4, v + 6, 8); w[6] = w[7] = 0;
            shaded(j, v, (float *)(void *)(w + 8));
            w[12] = w[13] = w[14] = w[15] = 0;
            LOGGED(w, first ? 0xFF3Fu : 0x0F3Fu); first = 0;
        }
    }
}
#define IN static inline __attribute__((always_inline))
IN u32 worked(const struct lamps *j, const float *v, struct corner *p, int narrow)     /* 1: behind the plane */
{
    float t[4];
    turned(j->m, v, t);
    p->d = t[3]; p->x = t[1]; p->y = t[2]; p->w = 1.0f / t[0];
    memcpy(&p->u, v + 6, 8);
    if (narrow) shaded1(j, v, p->c); else shaded(j, v, p->c);
    return j->near > fbits(t[3]);
}
#ifdef SH4_TR_CHECK
#define LOGGED32(w) do { if (sh4_wlog_on) for (u32 e_ = 0; e_ < 8; e_++) sh4_wlog(o->q - 32 + 4 * e_, 4, (w)[e_]); } while (0)
#else
#define LOGGED32(w) ((void)0)
#endif
IN void whole_corner(struct sink *o, const struct corner *p, u32 pcw, u32 mask, int narrow)
{
    u32 *w = narrow ? sink_next32(o) : sink_next(o);
    w[0] = pcw; w[1] = fbits(p->x * p->w); w[2] = fbits(p->y * p->w); w[3] = fbits(p->w);
    w[4] = p->u; w[5] = p->v;
    if (narrow) { w[6] = fbits(p->c[0]); w[7] = fbits(p->c[1]); LOGGED32(w); return; }
    w[6] = p->s6; w[7] = p->s7;
    memcpy(w + 8, p->c, 16);
    w[12] = w[13] = w[14] = w[15] = 0;
    LOGGED(w, mask);
}
/* a * b + c rounded once, as the SH-4 does: the arcade has views with a near plane of 0.00001, where two roundings put the crossing up to 5 pixels off */
static inline float fmac1(float a, float b, float c)
{
#ifdef PORT_HOTD2A
    return (float)((double)a * b + c);
#else
    return fmac(a, b, c);
#endif
}
/* where the edge from a to b crosses the plane */
IN void crossing(struct sink *o, const struct lamps *j, const struct corner *a, const struct corner *b, int last, int narrow)
{
    float near, ua, va, ub, vb;
    memcpy(&near, &j->near, 4); memcpy(&ua, &a->u, 4); memcpy(&va, &a->v, 4); memcpy(&ub, &b->u, 4); memcpy(&vb, &b->v, 4);
    const float t = (near - a->d) / (b->d - a->d);
    const u32 q = o->q;
    u32 *w = narrow ? sink_next32(o) : sink_next(o);
    w[0] = last ? narrow ? 0xF0000000u : 0xFFFFFFFFu : q + 4;
    w[1] = fbits(fmac1(t, b->x - a->x, a->x) * j->inv); w[2] = fbits(fmac1(t, b->y - a->y, a->y) * j->inv); w[3] = fbits(j->inv);
    w[4] = fbits(fmac1(t, ub - ua, ua)); w[5] = fbits(fmac1(t, vb - va, va));
    if (narrow) { w[6] = fbits(fmac1(t, b->c[0] - a->c[0], a->c[0])); w[7] = fbits(fmac1(t, b->c[1] - a->c[1], a->c[1])); LOGGED32(w); return; }
    w[6] = w[7] = 0;
    for (u32 i = 0; i < 4; i++) w[8 + i] = fbits(fmac1(t, b->c[i] - a->c[i], a->c[i]));
    w[12] = w[13] = w[14] = w[15] = 0;
    LOGGED(w, 0xFF3Fu);
}
#define S(i) s4[(i) & 3]
#define V(i) v4[(i) & 3]
#define SEEN(p) whole_corner(o, p, --left ? o->q : 0xFFFFFFFFu, 0xFF3Fu, narrow)
#define KEPT(i, last) whole_corner(o, &S(i), (last) ? narrow ? 0xFFFFFFFFu : 0xF0000000u : o->q, 0xFFFFu, narrow)
#define CROSS(a, last) crossing(o, j, &S(a), &S(i), last, narrow)
IN void cut(const struct lamps *j, struct sink *o, int narrow)
{
    const char *s = j->src;
    struct corner s4[4], p;
    const float *v4[4];
    if (!narrow) for (u32 k = 0; k < 4; k++) s4[k].s6 = j->s67[k][0], s4[k].s7 = j->s67[k][1];
    memset(&p, 0, sizeof p);
#define KEEP(i) do { const u32 a_ = S(i).s6, b_ = S(i).s7; S(i) = p; S(i).s6 = a_; S(i).s7 = b_; } while (0)
    for (u32 all = j->n; all; s += 4) {
        const u32 n = *(const u32 *)s, flat = j->near & 1;
        u32 left = n, i = 0, h, c;               /* h: the last corners, 1 behind the plane; the lowest bit the newest */
        s += 4; all -= n;
        V(0) = corner_at(&s);
        h = worked(j, V(0), &p, narrow);
        if (!h) {
            SEEN(&p);
            i = 1; V(1) = corner_at(&s);
            h = worked(j, V(1), &p, narrow);
            if (!h) { SEEN(&p); i = 2; goto fast; }
            left--;
            KEEP(1); worked(j, V(0), &S(0), narrow);
            CROSS(0, 0);
            goto slow;
        }
        left -= 2;
        i = 1; V(1) = corner_at(&s);
        c = worked(j, V(1), &p, narrow); h = h << 1 | c;
        if (c) goto scan;
        KEEP(1); worked(j, V(0), &S(0), narrow);
        CROSS(0, 0); KEPT(1, 0);
        goto slow;
    fast:
        for (;; i++) {
            V(i) = corner_at(&s);
            c = worked(j, V(i), &p, narrow); h = h << 1 | c;
            if (c) goto back;
            SEEN(&p);
            if (!left) goto done;
        }
    scan:                                        /* all behind: not lit */
        for (;;) {
            float t[4];
            i++;
            V(i) = corner_at(&s);
            turned(j->m, V(i), t);
            c = j->near > fbits(t[3]); h = h << 1 | c;
            if (!c) { worked(j, V(i), &p, narrow); goto back; }
            if (!--left) goto done;
        }
    back:
        KEEP(i); worked(j, V(i - 2), &S(i - 2), narrow); worked(j, V(i - 1), &S(i - 1), narrow);
        goto pick;
    slow:
        i++;
        V(i) = corner_at(&s);
        c = worked(j, V(i), &S(i), narrow); h = h << 1 | c;
    pick:
        if (flat) memcpy(S(i - 1).c, S(i).c, 16), memcpy(S(i - 2).c, S(i).c, 16);
        switch (h & 7) {
        default: CROSS(i - 2, 0); KEPT(i - 1, 0); left--; CROSS(i - 1, !left); break;
        case 2: KEPT(i, 0); CROSS(i - 1, 0); left--; KEPT(i, !left); break;
        case 3: CROSS(i - 2, 1); if (!--left) goto done; goto scan;
        case 4: CROSS(i - 2, 0); KEPT(i - 1, 0); left--; KEPT(i, !left); if (!left) goto done; i++; goto fast;
        case 5: left--; CROSS(i - 1, !left); break;
        case 6: if (i & 1) CROSS(i - 1, 0); CROSS(i - 2, 0); CROSS(i - 1, 0); left--; KEPT(i, !left); break;
        }
        if (left) goto slow;
    done:;
    }
}
/* 0C040B60: n single triangles */
static void cut_threes(const struct lamps *j, struct sink *o)
{
    enum { narrow = 1 };
    const char *s = j->src + 4;
    struct corner s4[4];
    for (u32 n = j->n; n; n--) {
        const float *v[3]; u32 h = 0, i;
        for (u32 k = 0; k < 3; k++) { float t[4]; v[k] = corner_at(&s); turned(j->m, v[k], t); h = h << 1 | (j->near > fbits(t[3])); }
        if (h == 7) continue;
        for (u32 k = 0; k < 3; k++) worked(j, v[k], &S(k), 1);
        if (!h) { for (u32 k = 0; k < 3; k++) whole_corner(o, &S(k), k == 2 ? 0xFFFFFFFFu : o->q, 0, 1); continue; }
        if (j->near & 1) memcpy(S(1).c, S(2).c, 8), memcpy(S(0).c, S(2).c, 8);
        switch (h) {
        case 1: KEPT(0, 0); KEPT(1, 0); i = 2; CROSS(0, 0); CROSS(1, 1); break;
        case 2: KEPT(0, 0); i = 1; CROSS(0, 0); i = 2; KEPT(2, 0); CROSS(1, 1); break;
        case 3: KEPT(0, 0); i = 1; CROSS(0, 0); i = 2; CROSS(0, 1); break;
        case 4: i = 1; CROSS(0, 0); KEPT(1, 0); i = 2; CROSS(0, 0); KEPT(2, 1); break;
        case 5: i = 1; CROSS(0, 0); KEPT(1, 0); i = 2; CROSS(1, 1); break;
        case 6: i = 2; CROSS(0, 0); CROSS(1, 0); KEPT(2, 1); break;
        }
    }
}
enum { LAMPS_WHOLE = 16, LAMPS_CUT, STRIPS_CUT, THREES_CUT, QUADS };
#ifdef PORT_HOTD2A
/* 0C0C3100 (2026-12-30; caller 0C0C2D60 alone): four-cornered faces, one colour each, its first corner's. The word before the flags is the list's length (136 bytes a face, times two and a bit), then
   8 bytes and four whole corners a face. The third corner ends the strip where the face is turned away, and the next face goes in its place; else the fourth does. Where the list goes straight to the
   tile accelerator any place there is the same, so the worker does it and r5, r6 go on as if all were seen; a list in memory is done here, exactly */
static int quads_last;                           /* the last one was seen (for the check) */
static void quads(const struct lamps *j, struct sink *o)
{
    const char *s = j->src + 4;
    for (u32 i = 0; i < j->n; i++, s += 136) {
        const float *const v = (const float *)s;
        float x[4], y[4], c = 1.0f, shine = 0.0f; u32 w[4][8];
        __builtin_prefetch(s + 136); __builtin_prefetch(s + 200);
        if (!j->dark) {
            const float n[4] = { v[4], v[5], v[3], 0.0f }, a = dot4(n, j->light);
            c = j->light[3];
            if (a > 0.0f) c += a;
            if (j->table) { const float nh[4] = { v[4], v[5], v[3], a }, h[4] = { j->half[0], j->half[1], j->half[2], 0.0f }; shine = shine_of(dot4(nh, h), j->table); }
        }
        for (u32 k = 0; k < 4; k++) {
            float t[4];
            turned(j->m, v + 8 * k, t);
            const float d = 1.0f / t[0];
            x[k] = t[1] * d; y[k] = t[2] * d;
            w[k][0] = o->q + 32 * k; w[k][1] = fbits(x[k]); w[k][2] = fbits(y[k]); w[k][3] = fbits(d);
            memcpy(w[k] + 4, v + 8 * k + 6, 8); w[k][6] = fbits(c); w[k][7] = fbits(shine);
        }
        const float e = (x[0] - x[1]) * (y[1] - y[2]), f = (y[0] - y[1]) * (x[1] - x[2]);
        const int seen = e > f; const u32 n = seen ? 4 : 3;
        if (seen) w[3][0] = (u32)((s32)(o->q + 120) >> 1); else w[2][0] = 0xFFFFFFFFu;
        quads_last = seen;
#ifdef SH4_TR_CHECK
        if (sh4_wlog_on) {
            sh4_wlog(o->q - 8, 4, w[0][6]); sh4_wlog(o->q - 4, 4, w[0][7]);
            for (u32 k = 0; k < n; k++) for (u32 e_ = 0; e_ < (k ? 6 : 8); e_++) sh4_wlog(o->q + 32 * k + 4 * e_, 4, w[k][e_]);
        }
#endif
        if (o->way == TO_RAM) { memcpy(P(0x0C000000u | (o->q & 0x03FFFFFFu)), w, 32 * n); if (seen) o->q += 128, o->total += 4; continue; }
        if (o->k + n > HOLD) sink_out(o);
        memcpy(o->w[o->k], w, 32 * n); o->k += n; o->total += n;
        if (seen) o->q += 128;
    }
}
#endif
static u32 lamps_all(const struct lamps *j, int way, int worker)
{
    static __attribute__((aligned(32))) u32 hold[2][HOLD][8];
    struct sink o = { hold[worker], 0, j->q, 0, way, j->kind < STRIPS_CUT, 0 };
    switch (j->kind) { case LAMPS_CUT: cut(j, &o, 0); break; case STRIPS_CUT: cut(j, &o, 1); break; case THREES_CUT: cut_threes(j, &o); break;
#ifdef PORT_HOTD2A
    case QUADS: quads(j, &o); if (way != TO_RAM) { sink_out(&o); return worker ? o.total : (o.q - j->q) / 32; } break;
#endif
    default: whole(j, &o); }
    sink_out(&o);
    return o.total;
}
static unsigned long lamps_no[8], lamps_calls[4], lamps_n[4], lamps_many[33];
static void lamps_told(void)
{
    if (getenv("VON_WORKER_STATS")) fprintf(stderr, "lamps: whole %lu, cut %lu; ordinary, cut: strips %lu, triangles %lu; with 0..3 lamps %lu %lu %lu %lu; left to the translation: state %lu, address %lu, queue %lu, count %lu, lamps %lu; done here %lu\n",
        lamps_calls[0], lamps_calls[1], lamps_calls[2], lamps_calls[3], lamps_n[0], lamps_n[1], lamps_n[2], lamps_n[3], lamps_no[0], lamps_no[1], lamps_no[2], lamps_no[3], lamps_no[4], lamps_no[5]);
    if (getenv("VON_WORKER_STATS")) for (u32 i = 4; i < 33; i++) if (lamps_many[i]) fprintf(stderr, "  %u lamps: %lu\n", i, lamps_many[i]);
}
#undef NO
#define NO(i) do { lamps_no[i]++; return 0; } while (0)
static int lamps_here(void) { static int h = -1; if (h < 0) h = getenv("LAMPS_HERE") != 0; return h; }     /* (a test) */
static int lamps_go(u32 kind)
{
    { static u32 turn; if (++turn % 50000 == 0) lamps_told(); }
    if (!on()) NO(0);
    const u32 start = sh4c.r[4], q = sh4c.r[6];
    if (!SH4_RAM1(start) || q >> 26 != 0xE0000000u >> 26 || (q & 31)) NO(1);
    const u32 qacr = *(const u32 *)GA(0xFF000038u) & 0x1C, ram = qacr == 0x0C;
    if (qacr != (*(const u32 *)GA(0xFF00003Cu) & 0x1C) || !(ram || (qacr == 0x10 && !(q & 0x01800000u)))) NO(2);
    const int narrow = kind >= STRIPS_CUT; const u32 r8 = sh4c.r[8], size = narrow ? 32 : 64;
    if (narrow && (s32)r8 > 0 && !SHINE_OK(r8)) NO(1);
    u32 at = start, total = 0, flags, threes = 0, lo = start, hi = start;
    if (kind == THREES_CUT) {
        threes = W(at);
        if (threes - 1 >= 4096) NO(3);
        const u32 *s = P(at + 4), *const first = s;
        for (u32 i = 3 * threes; i; i--) { __builtin_prefetch(s + 32); if (!(s[0] & 1)) reach(s, at, first, &lo, &hi); s += (s[0] & 1) ? 8 : 2; }
        total = 3 * threes, at += 4 + (u32)(s - first) * 4;
        if (!SH4_RAM1(at)) NO(3);
        flags = W(at);
    } else for (;;) {
        const u32 n = W(at);
        if (n - 3 >= 4096) NO(3);
        const u32 *s = P(at + 4), *const first = s;
        for (u32 i = n; i; i--) { __builtin_prefetch(s + 32); if (!(s[0] & 1)) reach(s, at, first, &lo, &hi); s += (s[0] & 1) ? 8 : 2; }
        total += n;
        at += 4 + (u32)(s - first) * 4;
        if (total > 16384 || !SH4_RAM1(at)) NO(3);
        flags = W(at);
        if ((s32)flags <= 0 || !(flags & 128)) break;
        at += 4;
    }
    const u32 dark = (s32)r8 < 0, mask = dark || narrow ? 0 : W(LAMP_MASK);
    if (!narrow) lamps_many[__builtin_popcount(mask)]++;
    if (__builtin_popcount(mask) > LAMPS) NO(4);
    const int plain = (narrow ? pvr_ta_plain() : pvr_ta_plain64()) && !pvr_ta_raw_on(), later = !lamps_here() && !ram && (plain || von_check) && von_worker_on();
    if (at > hi) hi = at;
    const char *const src = later ? hand_over(start, &lo, &hi) : P(start);
    struct lamps here, *j = &here;
    if (later) j = von_job();
    j->src = src; j->kind = kind; j->at = start; j->q = q; j->n = threes ? threes : total; j->ram = ram; j->near = sh4c.r[12]; j->dark = dark;
    memcpy(j->m, sh4c.xf, 64); memcpy(&j->inv, &sh4c.r[7], 4);
    if (narrow) { memcpy(j->light, sh4c.fr + 12, 16); memcpy(j->half, sh4c.fr + 8, 16); j->table = dark ? 0 : r8; goto filled; }
    memcpy(j->amb, P(LAMP_AMB), 12); memcpy(j->base, P(LAMP_BASE), 16);
    for (u32 i = 0; i < 4; i++) memcpy(j->s67[i], P(LAMP_SLOTS + 64 * i), 8);
    u32 k = 0;
    for (u32 b = mask, a = LAMP_AT; b; b >>= 1, a += 176) if (b & 1) {
        const char *g = P(a);
        struct lamp *l = &j->l[k++];
        l->type = *(const int16_t *)(g + 2);
        memcpy(l->pos, g + (l->type == 2 ? 128 : 116), 12); memcpy(l->col, g + 24, 12); memcpy(l->dir, g + 128, 12);
        memcpy(&l->range, g + 152, 4); memcpy(&l->k0, g + 76, 4); memcpy(&l->k1, g + 80, 4); memcpy(&l->k2, g + 84, 4);
        memcpy(&l->edge, g + 88, 4); memcpy(&l->soft, g + 156, 4);
    }
    j->n_lamps = k; lamps_n[k]++;
filled:
    lamps_calls[kind - LAMPS_WHOLE]++;
    if (later) {
        if (von_check) here = *j;
        von_job_send();
        note_sent(start, lo, hi);
        if (von_check) { von_muted = 1; lamps_all(&here, TO_QUEUE, 0); von_muted = 0; }
    } else { lamps_no[5]++; total = lamps_all(j, ram ? TO_RAM : plain ? TO_QUEUE : TO_FLUSH, 0); }
    if (!narrow) { u32 *const z = hw_sq_kept[((q >> 5) + 1) & 1]; z[4] = z[5] = z[6] = z[7] = 0; }
    sh4c.r[4] = at; sh4c.r[5] += size * total; sh4c.r[6] = q + size * total;
    if (kind != LAMPS_WHOLE) sh4c.r[0] = 1, sh4c.r[12] |= 1; else sh4c.r[0] = flags;
    sh4_budget -= 20 + 90 * (int)total;
    sh4c.pc = sh4c.pr;
    return 1;
}
#ifdef PORT_HOTD2A
int von_k_0c3100(void)       /* PND_QUADS=0: left to the translation */
{
    static int off = -1;
    if (off < 0) { const char *e = getenv("PND_QUADS"); off = e && !atoi(e); }
    if (off || !on()) return 0;
    const u32 start = sh4c.r[4], q = sh4c.r[6], r8 = sh4c.r[8];
    if (!SH4_RAM1(start - 8) || q >> 26 != 0xE0000000u >> 26 || (q & 31)) return 0;
    const u32 qacr = *(const u32 *)GA(0xFF000038u) & 0x1C, ram = qacr == 0x0C;
    if (qacr != (*(const u32 *)GA(0xFF00003Cu) & 0x1C) || !(ram || (qacr == 0x10 && !(q & 0x01800000u)))) return 0;
    if ((s32)r8 > 0 && !SHINE_OK(r8)) return 0;
    const u32 size = W(start - 8) >> 1, n = size / 68, at = start + 136 * n - 4;
    if (n - 1 >= 4096 || size % 68 || !SH4_RAM1(at)) return 0;
    const int plain = pvr_ta_plain() && !pvr_ta_raw_on(), later = !ram && (plain || von_check) && von_worker_on();
    u32 lo = start, hi = at;
    const char *const src = later ? hand_over(start, &lo, &hi) : P(start);
    struct lamps here, *j = &here;
    if (later) j = von_job();
    j->src = src; j->kind = QUADS; j->at = start; j->q = q; j->n = n; j->ram = ram; j->near = 0; j->dark = (s32)r8 < 0; j->table = j->dark ? 0 : r8;
    memcpy(j->m, sh4c.xf, 64); memcpy(j->light, sh4c.fr + 12, 16); memcpy(j->half, sh4c.fr + 8, 16);
    u32 total = 4 * n;
    if (later) {
        if (von_check) here = *j;
        von_job_send();
        note_sent(start, lo, hi);
        if (von_check) { von_muted = 1; lamps_all(&here, TO_QUEUE, 0); von_muted = 0; }
    } else {
        total = lamps_all(j, ram ? TO_RAM : plain ? TO_QUEUE : TO_FLUSH, 0);
        const u32 b = at - 128;                  /* the last face: what the routine leaves in r0 to r2 */
        sh4c.r[0] = quads_last ? (u32)((s32)(q + 32 * total - 8) >> 1) : b + 112;
        sh4c.r[1] = quads_last ? W(b + 24) : 0xFFFFFFFFu; sh4c.r[2] = W(b + 28);
    }
    sh4c.r[4] = at; sh4c.r[5] += 32 * total; sh4c.r[6] = q + 32 * total; sh4c.r[9] = 0; sh4c.r[14] = q;
    sh4_budget -= 20 + 90 * (int)n;
    sh4c.pc = sh4c.pr;
    return 1;
}
#endif
static u32 lamps_run(const void *job) { return (((const struct lamps *)job)->kind >= STRIPS_CUT ? 1 : 2) * lamps_all(job, TO_CORE, 1); }
#ifdef PORT_HOTD2A
/* 0C0C2D60(r4 a model, r5 the view's list) (2026-12-30): goes through a model's objects: is it in sight, does it cross the near plane; the list's header, the strips' (with a colour of its own where
   it has one), and each strip to its routine. All of the original's state is kept as it has it (its stack, the registers its routines take), so that at any odd place the
   translation can go on from there: `go_on`. PND_WALK=0: left to the translation. An object: flags, 3 words of a header, centre and radius, +36 a byte (what light), +40 the
   light's strength, +44 two colours, +76 its length, +80 its strips. Kinds -2 and -3 (bent on the spot) go to the translation */
#define PUT(a, v) do { const u32 a_ = (a), v_ = (v); *(u32 *)P(a_) = v_; SH4_WLOG(a_, 4, v_); } while (0)
#define FR ((float *)(void *)sh4c.fr)            /* (kept as words) */
#define R sh4c.r
void hw_sq_flush_interp(u32 a);
extern u32 hw_sq_fresh[2];
static inline float asf(u32 u) { float f; memcpy(&f, &u, 4); return f; }
static inline void sq_put(u32 a, u32 v) { const u32 k = a >> 5 & 1, i = a >> 2 & 7; hw_sq_kept[k][i] = v; hw_sq_fresh[k] |= 1u << i; SH4_WLOG(a, 4, v); }
static unsigned long walks, walks_left;
int von_k_0c2d60(void)
{
    static int off = -1;
    if (off < 0) { const char *e = getenv("PND_WALK"); off = e && !atoi(e); }
    if (off || !on()) return 0;
    const u32 sp0 = R[15], model = R[4], view = R[5], ret = sh4c.pr;
    if (!SH4_RAM1(model) || !SH4_RAM1(view) || !SH4_RAM1(sp0 - 256) || !SH4_RAM1(W(0x0CA25BCCu))) return 0;
    walks++;
    u32 keep_r[7], keep_f[4];                    /* r8 to r14, fr12 to fr15 */
    memcpy(keep_r, R + 8, 28); memcpy(keep_f, FR + 12, 16);
    const float scale = asf(W(0x0CA24A68u)), inv = 1.0f / scale, big = scale < 0 ? -scale : scale;
    for (u32 k = 0; k < 4; k++) PUT(sp0 - 4 - 4 * k, keep_f[3 - k]);
    for (u32 k = 0; k < 7; k++) PUT(sp0 - 20 - 4 * k, keep_r[6 - k]);
    PUT(sp0 - 48, ret);
    const u32 sp = sp0 - 88, hdr = 0x0C9D4760u;
    const float lim_a = asf(W(0x0C9C2B58u)), lim_b = asf(W(0x0C9C2B5Cu)), lim_c = asf(W(0x0C143E6Cu)), lim_d = asf(W(0x0C143E70u));
    const float tint[4] = { 1.0f, asf(W(0x0C143B74u)), asf(W(0x0C143B78u)), asf(W(0x0C143B7Cu)) };
    PUT(sp, 0x3F800000u); PUT(sp + 4, fbits(scale) & 0x7FFFFFFFu); PUT(0x0CA24A68u, 0x3F800000u);
    PUT(sp + 8, fbits(lim_a)); PUT(sp + 16, fbits(lim_c)); PUT(sp + 12, fbits(lim_b)); PUT(sp + 20, fbits(lim_d));
    PUT(sp + 24, fbits(tint[1])); PUT(sp + 28, fbits(tint[2])); PUT(sp + 32, fbits(tint[3])); PUT(sp + 36, hdr);
    R[15] = sp;
    FR[10] = asf(W(view)); FR[8] = asf(W(view + 4)); FR[9] = asf(W(view + 8)); R[12] = W(view + 12);
    FR[14] = asf(W(view + 16)) * inv; FR[12] = asf(W(view + 20)) * inv; FR[13] = asf(W(view + 24)) * inv; R[13] = W(view + 28); R[7] = W(view + 32);
    const u32 lists = W(0x0CA25BCCu);
    R[10] = lists; R[11] = 0xFFFFFFFFu; FR[11] = 1.0f; FR[7] = 1.0f;
    u32 o = model + 24, flags = W(o);            /* the object; its flags may be the last strip's end word */
    for (;;) {
        const float *const f = P(o);
        const u32 slot = (flags >> 24 & 7) * 4, word1 = W(o + 4);
        float t[4];
        { const float p4[4] = { f[4], f[5], f[6], 1.0f }; if (SH4_FAST_V) pnd_ftrv_fast(sh4c.xf, p4, t); else sa_ftrv(sh4c.xf, p4, t); }
        const float r = f[7] * big;
        u32 place = W(lists + slot);
        if (slot != R[11]) {
            const u32 v = place >> 24;
            *(u32 *)GA(0xFF000038u) = v; SH4_WLOG(0xFF000038u, 4, v); *(u32 *)GA(0xFF00003Cu) = v; SH4_WLOG(0xFF00003Cu, 4, v);
        }
        R[11] = slot;
        u32 q = 0xE0000000u | (place & 0x03FFFFFFu);
        const float near = asf(R[12]);
        R[12] &= ~1u;
        const float far_ = t[3] + r, b1 = far_ - r;
        int see = 1;
        if (far_ > near) { R[12] |= 1; if (b1 - r > near) see = 0; }
        if (see) {
            const float n = -r, x0 = lim_a * n, y0 = lim_b * n;
            PUT(hdr + 12, W(o + 12)); PUT(hdr + 8, W(o + 8));
            see = 0;
            if (t[1] > x0 && t[2] > y0) {
                const float x1 = lim_c * t[0] - x0;
                PUT(hdr + 4, word1);
                if (!(t[1] > x1)) { PUT(hdr, flags); see = !(t[2] > lim_d * t[0] - y0); }
            }
        }
        const float *const c = f + 11;
        u32 col[8];
        if (!(flags & 16)) for (u32 k = 0; k < 8; k++) col[k] = fbits(c[k] * tint[k & 3]);
        u32 s;
        if (!see) {
            s = o + 80 + W(o + 76);
            sq_put(q, flags);
            const u32 next = W(s);
            if (!next) break;
            if (!(flags & 16) && (flags & 32)) {
                sq_put(q + 4, 0); sq_put(q + 8, 0); sq_put(q + 12, 0);
                hw_sq_flush_interp(q);
                for (u32 k = 8; k--; ) sq_put(q + 32 + 4 * k, col[k]);
                hw_sq_flush_interp(q + 32);
                place += 64; PUT(lists + slot, place);
            }
            o = s; flags = next;
            continue;
        }
        const s32 kind = *(const signed char *)P(o + 36);
        FR[15] = f[10];
        if (!(flags & 16)) for (u32 k = 8; k--; ) sq_put(q + 32 + 4 * k, col[k]);
        s = o + 80;
        if (kind == -2 || kind == -3) {          /* the translation goes on, at 0C0C2F92 or 0C0C2FA8 */
            walks_left++;
            for (u32 k = 0; k < 8; k++) FR[k] = flags & 16 ? FR[k] : asf(col[k]);
            R[0] = R[8] = (u32)kind; R[1] = 8; R[2] = o + (flags & 16 ? 44 : 76); R[3] = sp + 40; R[4] = s; R[5] = place; R[6] = q; R[9] = hdr;
            FR[11] = flags & 16 ? 1.0f : tint[3]; sh4c.fpul = R[13]; sh4c.t = kind == -2;
            sh4c.pc = kind == -2 ? 0x0C0C2F92u : 0x0C0C2FA8u;
            return 1;
        }
        if (kind < 0) R[8] = 0, FR[15] = 1.0f;
        else { R[8] = (u32)kind * 4; FR[15] *= asf(R[13]); if (kind > 8) R[8] = R[8] == 64 ? 36 : 40; }
        s32 g;
        while ((g = *(const s32 *)P(s)) > 0) {
            const u32 way = (u32)g, h0 = (W(hdr) & ~2u) | (way & 64) >> 5, own = !(h0 & 16), mask = ~(3u << 27), isp = (W(hdr + 4) & mask) | (way & 3) << 27;
            if (own) PUT(hdr, h0 | 16);
            sq_put(q + 8, W(hdr + 8)); sq_put(q + 12, W(hdr + 12)); sq_put(q, h0); sq_put(q + 4, isp);
            hw_sq_flush_interp(q); q += 32; place += 32;
            if (own) { hw_sq_flush_interp(q); q += 32; place += 32; }
            const u32 cut = R[12] & 1;
            R[12] &= ~1u;
            u32 at, back; int done;
            R[4] = s + 4; R[5] = place; R[6] = q; R[9] = hdr + 16; R[0] = way; R[1] = way; R[2] = isp; R[3] = mask;
            if (!cut) {
                if (way & 8) at = 0x0C0C3AC0u, back = 0x0C0C3074u; else if (way & 4) at = 0x0C0C3100u, back = 0x0C0C306Cu; else at = 0x0C0C32A0u, back = 0x0C0C305Au;
                sh4c.t = !(way & 4);
            } else {
                R[1] = 0; if (!(way & 64)) R[12]++;
                if (way & 16) at = 0x0C0C33E0u, back = 0x0C0C30A8u; else at = 0x0C0C38C0u, back = 0x0C0C30B2u;
                sh4c.t = !(way & 32);
            }
            sh4c.pr = back; sh4c.pc = at;
            switch (at) {
            case 0x0C0C3AC0u: done = von_k_040d60(); break;
            case 0x0C0C3100u: done = von_k_0c3100(); break;
            case 0x0C0C32A0u: done = von_k_01d6c0(); break;
            case 0x0C0C33E0u: done = lamps_go(STRIPS_CUT); break;
            default: done = lamps_go(THREES_CUT); break;
            }
            if (!done) { walks_left++; return 1; }          /* the translation's routine, and on in the translation's walk */
            s = R[4]; place = R[5]; q = R[6];
        }
        PUT(lists + slot, place);
        if (!g) break;
        o = s; flags = (u32)g; R[8] = flags;
    }
    memcpy(R + 8, keep_r, 28); memcpy(FR + 12, keep_f, 16);
    R[15] = sp0; R[0] = 0; sh4c.pr = ret; sh4c.pc = ret;
    sh4_budget -= 200;
    return 1;
}
#undef FR
#undef R
#endif
/* 0C02C400 and its four sisters bend a model: r4 the model, r5 a corner's number, r6 what to write into all its places in the strips (a list of addresses, -1 at its end). One model
   is bent and drawn several times a picture: what the worker has yet to read of it goes out first. (Until 2026-12-30 it did not: corners a few pixels off in some pictures) */
int von_done_at(uint32_t place);
static unsigned long bent_near, bent_waits;
/* NEAR: the jobs not yet done that read anything within 128 KB of the model, looked up once a model; then each corner's own places against what they read, and a wait only for a real
   meeting (2026-12-30: any job so near was waited for before, and the zombies at the window of chapter 1 slowed the game). both: 0C02C4AC and 0C02C4F2 write a second place 0x82C0 on */
#define NEAR 256u
static int bent(int both)
{
    static u32 model, seen, n_near, near_[NEAR];
    const u32 m = sh4c.r[4];
    if (!n_sent || !SH4_RAM1(m)) return 0;
    if (n_sent == seen && m == model && !n_near) return 0;
    const u32 list = sh4c.r[5] * W(m + 16) + W(m + 24) + W(m + 8);
    if (!SH4_RAM1(list)) return 0;
    if (m != model || n_sent != seen) {
        const u32 to = W(list) & 0x1FFFFFFFu, from = to > 0x20000u ? to - 0x20000u : 0;
        model = m; seen = n_sent; n_near = 0;
        for (u32 k = 0; k < SENT && k < n_sent; k++) {   /* the last sent first */
            const u32 i = (n_sent - 1 - k) % SENT;
            if (von_done_at(sent[i].place)) break;
            if (sent[i].lo < to + 0x20000u && sent[i].hi > from) {
                if (n_near == NEAR) { again_wait(near_[0]); n_near = 0; return 0; }
                near_[n_near++] = i;
            }
        }
        if (n_near) bent_near++;
    }
    if (!n_near) return 0;
    if (von_done_at(sent[near_[0]].place)) { n_near = 0; return 0; }
    { static int wide = -1; if (wide < 0) { const char *e = getenv("PND_BENT_WIDE"); wide = e && atoi(e); }     /* (a test: the rule before) */
      if (wide) { bent_waits++; again_wait(near_[0]); n_near = 0; return 0; } }
    const u32 *l = P(list);
    for (u32 e = 0; e < 4096 && (!e || l[e] != 0xFFFFFFFFu); e++)
        for (u32 two = 0; two <= (u32)both; two++) {
            const u32 to = (l[e] + two * 0x82C0u) & 0x1FFFFFFFu;
            for (u32 k = 0; k < n_near; k++) if (to < sent[near_[k]].hi && to + 32 > sent[near_[k]].lo) {
                bent_waits++; again_wait(near_[k]);
                n_near = k;                              /* that one and all sent before it are done */
                break;
            }
        }
    return 0;
}
int von_k_02c400(void) { return bent(0); }
/* (naomi_rom.c, arc_kernel.c) from lo to hi is about to be written: the jobs that read there first */
void von_over(u32 lo, u32 hi)
{
    lo &= 0x1FFFFFFFu; hi &= 0x1FFFFFFFu;
    for (u32 k = 0; k < SENT && k < n_sent; k++) {
        const u32 i = (n_sent - 1 - k) % SENT;
        if (von_done_at(sent[i].place)) break;
        if (sent[i].lo < hi && sent[i].hi > lo) { again_wait(i); break; }
    }
}
/* 0C020688(which): bends a model of another kind in place (the zombies' and the worms' parts), once a call. Its model: the part's kind (112 bytes a part, the list at 0C2A0514), 16 bytes
   a kind at 0C27E6D4, +4; from +24 on: a word (0: the end; below 0: 80 bytes to skip), or 4 bytes, how many corners, and those (32 bytes, or 8 where bit 0 is clear). Only the jobs that read
   this very model have to be out first. (Until 2026-12-30 all of them: with many worms the two cores took turns, 30 pictures a second.) PND_BEND_ALL=1: as before; PND_BEND_STATS=1: counts */
static unsigned long bend_calls, bend_waits, bend_all, bend_odd;
__attribute__((destructor)) static void bend_say(void) { if (getenv("PND_BEND_STATS")) fprintf(stderr, "bends: %lu calls, %lu waited for their own model, %lu would have waited for any, %lu not understood (waited for all); the other kind: %lu models with jobs near, %lu waits\n", bend_calls, bend_waits, bend_all, bend_odd, bent_near, bent_waits); }
static u32 model_end(u32 at)
{
    at += 24;
    for (u32 parts = 0; parts < 4096; parts++) {
        if (!SH4_RAM1(at)) return 0;
        const s32 w = (s32)W(at);
        if (!w) return at + 4;
        if (w < 0) { at += 80; continue; }
        const u32 n = W(at + 4); at += 8;
        if (n > 16384 || !SH4_RAM1(at + 32 * n)) return 0;
        for (u32 i = n; i; i--) at += (W(at) & 1) ? 32 : 8;
    }
    return 0;
}
int von_k_020688(void)
{
    static int all = -1;
    if (all < 0) { const char *e = getenv("PND_BEND_ALL"); all = e && atoi(e); }
    bend_calls++;
    if (!n_sent || von_done_at(sent[(n_sent - 1) % SENT].place)) return 0;
    bend_all++;
    const u32 which = sh4c.r[4];
#ifdef PORT_HOTD2A                               /* 0C08A7E0 */
    const u32 list = W(0x0C68375Cu), part = list + which * 120;
#define KIND_AT 0x0C3D47C8u
#define KIND_SIZE 20
#else
    const u32 list = W(0x0C2A0514u), part = list + which * 112;
#define KIND_AT 0x0C27E6D4u
#define KIND_SIZE 16
#endif
    u32 model = 0, end = 0;
    if (!all && which < 256 && SH4_RAM1(list) && SH4_RAM1(part)) {
        const u32 kind = W(part);
        if (kind < 0x10000u) model = W(KIND_AT + kind * KIND_SIZE + 4);
        if (model && !(model & 3) && SH4_RAM1(model)) end = model_end(model);
    }
    if (!end) { bend_odd++; von_wait_for(sent[(n_sent - 1) % SENT].place); return 0; }
    const u32 from = model & 0x1FFFFFFFu, size = end - model;
    for (u32 k = 0; k < SENT && k < n_sent; k++) {       /* the last sent first */
        const u32 i = (n_sent - 1 - k) % SENT;
        if (von_done_at(sent[i].place)) break;
        if (sent[i].lo < from + size && sent[i].hi > from) { bend_waits++; again_wait(i); break; }
    }
    return 0;
}
/* 0C01B88C: the unpacker's 512 steps (its state at 0C1E54FC, +24 where it writes): new data over a model of the scene before (chapters 3 and 4) */
/* (2026-12-30) and by hand: byte for byte the same 512 steps (0C01B78E; one byte each: LZ, bits from the low end, a queue of up to 256 places and goals), but the state kept
   in registers between them. +0 at work, +1 how far (0 the next of the queue, 1 a word, 2 copying), +2 +3 the queue's ends, +4 bits, +8 how many, +12 left to copy, +16 from, +20 packed, +24 goal,
   +28 the queue. Nothing to unpack: the translation's, for the wait it is (game.h). PND_UNPACK=0: always the translation's */
#define UP 0x0C1E54FCu
#define SX(a) ((u32)(s32)(signed char)rd(a, 1))
int von_k_01b88c(void)
{
    static int off = -1;
    if (off < 0) { const char *e = getenv("PND_UNPACK"); off = e && !atoi(e); }
    if (n_sent) von_wait_for(sent[(n_sent - 1) % SENT].place);
    if (off || !on() || !(rd(UP, 1) & 255)) return 0;
    u32 mode = rd(UP + 1, 1) & 255, head = rd(UP + 2, 1) & 255, bits = rd(UP + 4, 4), n = rd(UP + 8, 4), left = rd(UP + 12, 4), from = rd(UP + 16, 4), at = rd(UP + 20, 4), to = rd(UP + 24, 4);
    const u32 head0 = head;
    u32 r0 = 0;
    u32 kept[4] = { bits, n, at, to };          /* as the last whole word left them: the end's own is not kept */
    int end = 0, modes = 0, words = 0, copies = 0;
#define KEEP (kept[0] = bits, kept[1] = n, kept[2] = at, kept[3] = to)
#define BIT(t) do { n--; (t) = bits & 1; bits >>= 1; if (!n) { bits = SX(at); at++; n = 8; (t) = bits & 1; bits >>= 1; } } while (0)
    for (int i = 0; i < 512 && !end; i++) {
        if (mode && !(mode & 1)) {               /* one byte copied */
            wr(to, 1, rd(from, 1) & 255); to++; kept[3] = to; from++; copies = 1; if (left == 1) modes = 1;
            if (left == 1) mode = r0 = 1;          /* (the 1 stays there) */
            else r0 = --left, words |= 2;
            continue;
        }
        u32 a = at, t, r0_word = 0;             /* (r0 after a plain byte: 0 of the mode, 1, halved) */
        if (!mode) goto next;
        for (;;) {
            at = a;
            BIT(t);
            if (t) { const u32 v = rd(at, 1) & 255; at++; wr(to, 1, v); to++; words |= 1; r0 = r0_word; KEEP; break; }
            BIT(t);
            u32 back, len;
            if (!t) {
                BIT(t); len = t;
                BIT(t); len = len * 2 + t;
                back = SX(at) | 0xFFFFFF00u; at++; len++;
            } else {
                const u32 lo = SX(at), hi = SX(at + 1); at += 2;
                back = (lo & 255) | hi << 8;
                if (!back) goto next;
                back = back >> 3 | 0xFFFFE000u;
                if (lo & 7) len = (lo & 7) + 1;
                else len = rd(at, 1) & 255, at++;
            }
            back += to;
            wr(to, 1, rd(back, 1) & 255); to++;
            from = back + 1; left = len; mode = r0 = 2; modes = 1; words |= 3; copies = 1; KEEP;
            break;
        next:
            if ((rd(UP + 3, 1) & 255) == head) { end = 1; bits = kept[0]; n = kept[1]; at = kept[2]; to = kept[3]; break; }
            { const u32 q = UP + 28 + head * 8; a = rd(q, 4); to = rd(q + 4, 4); }
            head = (head + 1) & 255;
            bits = SX(a); a++; n = 9; mode = 1; modes = 1; r0_word = 1;
        }
    }
#undef BIT
    if (head != head0) wr(UP + 2, 1, head);
    if (modes) wr(UP + 1, 1, mode);
    if (words & 1) wr(UP + 4, 4, bits), wr(UP + 8, 4, n), wr(UP + 20, 4, at);
    if (words & 2) wr(UP + 12, 4, left);
    if (copies) wr(UP + 16, 4, from);
    if (words & 1 || copies) wr(UP + 24, 4, to);
    if (end) wr(UP, 4, 0), r0 = 0;
    sh4c.r[0] = r0;
    sh4_budget -= 600;
    sh4c.pc = sh4c.pr;
    return 1;
}
int von_k_02c436(void) { return bent(0); }
int von_k_02c476(void) { return bent(0); }
int von_k_02c4ac(void) { return bent(1); }
int von_k_02c4f2(void) { return bent(1); }
int von_k_043de0(void) { return lamps_go(LAMPS_WHOLE); }
int von_k_044260(void) { return lamps_go(LAMPS_CUT); }
int von_k_0406c0(void) { return lamps_go(STRIPS_CUT); }
int von_k_040b60(void) { return lamps_go(THREES_CUT); }
#undef S
#undef V
#endif
/* 8C01A644(to, value, how many) */
int von_k_01a644(void)
{
    const u32 to = sh4c.r[4], n = sh4c.r[6];
    if (!on() || !SH4_RAM1(to) || n > 0x01000000u || !SH4_RAM1(to + n)) return 0;
#ifdef SH4_TR_CHECK
    for (u32 i = 0; i < n; i++) SH4_WLOG(to + i, 1, sh4c.r[5]);
#endif
    memset(P(to), (int)(sh4c.r[5] & 255), n);
    sh4c.r[0] = to;
    sh4_budget -= 8 + (int)(n < 100000 ? n * 2 : 200000);
    sh4c.pc = sh4c.pr;
    return 1;
}
/* the compiler's own calls: r1 by r0, both signed; every other register kept. By 0: the original's (an error number) */
int von_k_01a028(void)
{
    const s32 a = (s32)sh4c.r[1], b = (s32)sh4c.r[0];
    if (!b || b == -1 || !on()) return 0;
    sh4c.r[0] = sh4c.r[1] = (u32)(a / b);
    sh4_budget -= 78;
    sh4c.pc = sh4c.pr;
    return 1;
}
int von_k_01a1d4(void)
{
    const s32 a = (s32)sh4c.r[1], b = (s32)sh4c.r[0];
    if (!b || b == -1 || !on()) return 0;
    sh4c.r[0] = (u32)(a % b);
    sh4_budget -= 88;
    sh4c.pc = sh4c.pr;
    return 1;
}
/* it writes the reflections' place on the texture into the model's own points: a car drawn before from the same model has to be out first */
int von_k_049890(void)
{
    const u32 lo = sh4c.r[4];
    u32 hi = lo + 24;
    if (!n_sent || !SH4_RAM1(lo)) return 0;
    for (int i = 0; i < 4096 && SH4_RAM1(hi) && W(hi); i++) hi += 80 + W(hi + 76);
    for (u32 k = 0; k < SENT && k < n_sent; k++) {       /* the last sent first */
        const u32 i = (n_sent - 1 - k) % SENT;
        if (sent[i].at - lo < hi - lo) { again_wait(i); break; }
    }
    return 0;
}
/* the music's feeder (8C0439B6 -> 8C1C61F6, the ADX library's server): the game calls it once a picture, before its wait for the V-blank. With pictures of two or more
   V-blanks it decodes too little and the tune runs dry: slow and choppy. So once for each V-blank since the last picture: it comes back here by the return address.
   PND_MUSIC_ONCE=1: the game's own way. PND_TEST_SLOW=us: every picture that much later (tests) */
#include <unistd.h>
/* PND_MUSIC_STATS=1: how many V-blanks lay between two calls, at the end */
static unsigned long gaps[8];
static void gaps_say(void) { fprintf(stderr, "day_music: V-blanks between calls 0:%lu 1:%lu 2:%lu 3:%lu 4:%lu 5:%lu 6:%lu more:%lu\n", gaps[0], gaps[1], gaps[2], gaps[3], gaps[4], gaps[5], gaps[6], gaps[7]); }
int von_k_0439b6(void)
{
    extern unsigned long port_vsyncs;
    static unsigned long last; static int more = -1, once, slow, count; static u32 back;
    if (more < 0) { const char *e = getenv("PND_MUSIC_ONCE"), *t = getenv("PND_TEST_SLOW"); once = e && atoi(e); slow = t ? atoi(t) : 0; more = 0; if (getenv("PND_MUSIC_STATS")) count = 1, atexit(gaps_say); }
    if (more > 0 && sh4c.pr == 0x8C0439B6u) { if (!--more) sh4c.pr = back; return 0; }
    more = 0;                                        /* (a new picture, whatever became of the last) */
    if (slow) usleep((useconds_t)slow);
    const unsigned long now = port_vsyncs, n = now - last; last = now;
    if (count) gaps[n > 7 ? 7 : n]++;
    if (!once && n > 1) { more = n > 4 ? 3 : (int)n - 1; back = sh4c.pr; sh4c.pr = 0x8C0439B6u; }
    return 0;
}
#endif
#ifdef PORT_HOTD2
int aim_osd(const char *name) __attribute__((weak));
/* the OSD's "Start at chapter" (osd.txt), for tests HOTD_STAGE=1..6: a new arcade game begins with that chapter (at 0C01BABC, which loads the chapter's file, r4 its number; the game has just set 0C2786C0 to 0) */
int von_k_01babc(void)
{
    static int asked = -1; int16_t *const now = (int16_t *)(uintptr_t)(0x0C2786C0u);
    if (asked < 0) asked = getenv("HOTD_STAGE") ? atoi(getenv("HOTD_STAGE")) : 0;
    const int stage = asked ? asked : aim_osd ? aim_osd("chapter") + 1 : 0;
    if (stage > 1 && stage <= 6 && !*now && !*(const uint32_t *)(uintptr_t)(0x0C278690u) && *(const uint32_t *)(uintptr_t)(0x0C278660u) == 6)
        sh4c.r[4] = (uint32_t)(stage - 1), *now = (int16_t)(stage - 1), fprintf(stderr, "hotd: a new game at chapter %d\n", stage);
    return 0;                                        /* the game's own code goes on */
}
/* the OSD's page Cheats (osd.txt), for tests HOTD_CHEATS=1 invincible, 2 one hit kills, 4 bosses too, added up; they may change while the game runs */
static int getenv_cheats(void) { static int asked = -1; if (asked < 0) asked = getenv("HOTD_CHEATS") ? atoi(getenv("HOTD_CHEATS")) : 0; return asked; }
static int cheat(const char *name, int bit)
{
    return (getenv_cheats() & bit) || (aim_osd && aim_osd(name) > 0);
}
static int blood_own = -1;                                  /* the player's own colour, while the cheat's stands in its place */
static int blood_red(void) { static int test = -1; if (test < 0) test = getenv("HOTD_BLOOD") != 0; return test || (aim_osd && aim_osd("blood") > 0); }
/* 0C029BA4: loads the blood's pictures if the colour is another than the one loaded. It is called while the Options' module is still there, so hotd_cheats() below was too late (2026-12-30) */
int von_k_blood(void)
{
    uint8_t *const b = (uint8_t *)(uintptr_t)0x0C279BB6u;
    if (blood_red()) { if (blood_own < 0) blood_own = *b; *b = 0; }
    if (getenv("HOTD_CHEATS_SAY")) fprintf(stderr, "blood: wanted %d, loaded %d\n", *b, *(int16_t *)(uintptr_t)0x0C2786CAu);
    return 0;
}
/* invincible, at every picture's start (pvr.c). Lives: 0C27A5CE and 0C27A6FE, a halfword each: one just lost is given back, and the last is made two, so that
   a hit never finds the last one. Only while a game is played (0C278660 = 6) */
void hotd_cheats(void)
{
    static uint16_t was[2];
    const int on = cheat("invincible", 1) && *(const uint32_t *)(uintptr_t)(0x0C278660u) == 6;
    {   /* the blood's colour, the Options' "Blood Color" (0C279BB6: 0 red, 1 green; compared with the one loaded, 0C2786CA, when a stage's pictures are loaded: 0C029BA4; 0C27DF35 is
           the memory card's). OSD "blood": 0 as the game has it, 1 red; in the module with the Options (prg1) the player's own is back, so it is never shown or saved changed */
        extern const char *von_block_name(void);
        uint8_t *const b = (uint8_t *)(uintptr_t)0x0C279BB6u; const char *const m = von_block_name();
        const int red = blood_red() && m[0] == 'p' && m[3] == '0';
        if (red) { if (blood_own < 0) blood_own = *b; *b = 0; }
        else if (blood_own >= 0) *b = (uint8_t)blood_own, blood_own = -1;
    }
    for (int p = 0; p < 2; p++) {
        uint16_t *const life = (uint16_t *)(uintptr_t)(p ? 0x0C27A6FEu : 0x0C27A5CEu);
        if (on && *life < was[p] && *life + 2 >= was[p]) *life = was[p];
        if (on && *life == 1) *life = 2;
        was[p] = *life;
    }
}
/* "One Hit Kills: All": the bosses too. Each has a program of its own (boss0..5, in one place of memory) whose routine takes a shot's damage off its health (+118h, as every enemy's) and starts
   its end when nothing is left. At that routine's entry (hotd/port/tr.json), while it can be hit (+30h, bit 3), it keeps one point: any shot is then its last, and its end is the game's own */
/* chapter 4's program, by its own table of stages (8/9, 7/9 of the health): the number von_sub_on is not known after a save state is loaded (2027-01-01) */
static int strength(void) { const float *t = (const float *)(uintptr_t)0x0C4B0808u; return t[0] > 0.888f && t[0] < 0.889f && t[1] > 0.777f && t[1] < 0.778f && t[8] == 0; }
static int boss_quarter(uint32_t foe);
static int boss(uint32_t foe, uint32_t need)
{
    static int say = -1; static unsigned long n; extern unsigned long port_frames; extern int von_sub_on;
    if (say < 0) say = getenv("HOTD_CHEATS_SAY") != 0;
    if (strength()) return boss_quarter(foe);       /* (chapter 4's: below) */
    foe &= 0x1FFFFFFFu;
    if (!((getenv_cheats() & 4) || (aim_osd && aim_osd("onehit") == 2)) || foe < 0x0C010000u || foe > 0x0CFFE000u) return 0;
    int16_t *const h = (int16_t *)(uintptr_t)(foe + 0x118);
    if ((*(const uint32_t *)(uintptr_t)(foe + 0x30) & need) != need || *h <= 1) return 0;
    if (say && n++ < 300) fprintf(stderr, "boss: picture %lu, program %d, record %08X, health %d to 1\n", port_frames, von_sub_on, foe, *h);
    *h = 1;
    return 0;
}
int von_k_boss(void) { return boss(sh4c.r[4], 8); }
/* chapter 2's and 4's bosses go on to another place as their health falls below certain shares of the whole (+11Ah); killed before that, the game waits for ever for the
   end's camera (2026-12-30: killed at the entrance; at the second place). So each hit takes a quarter of the whole more, never the last point: about four hits, every stage seen */
static int boss_quarter(uint32_t foe)
{
    static uint32_t who; static int last; static int say = -1; extern unsigned long port_frames;
    if (say < 0) say = getenv("HOTD_CHEATS_SAY") != 0;
    foe &= 0x1FFFFFFFu;
    if (!((getenv_cheats() & 4) || (aim_osd && aim_osd("onehit") == 2)) || foe < 0x0C010000u || foe > 0x0CFFE000u) { who = 0; return 0; }
    int16_t *const h = (int16_t *)(uintptr_t)(foe + 0x118); const int whole = h[1], now = *h;
    if (who == foe && now < last && now > 1 && whole > 3) {
        int to = now - whole / 4;
        /* chapter 4's has nine stages, each to the next ninth of its health (its table 0C4B0808, the stage at +8 of the record 0C4B0EAC points at), and goes on by one at a time: a quarter passed
           over two of them and it swung for ever (2027-01-01). So a hit ends the stage it is in and no more */
        if (strength()) {
            const uint32_t r = *(const uint32_t *)(uintptr_t)0x0C4B0EACu & 0x1FFFFFFFu;
            const int stage = r >= 0x0C010000u && r < 0x0CFFE000u ? *(const uint8_t *)(uintptr_t)(r + 8) : 0;
            const int end = (int)((float)whole * *(const float *)(uintptr_t)(0x0C4B0808u + 4u * (uint32_t)(stage & 15)));
            to = end < now ? end : now;
            if (say) fprintf(stderr, "boss: stage %d ends at %d\n", stage, end);
        }
        *h = (int16_t)(to < 1 ? 1 : to);
        if (say) fprintf(stderr, "boss: picture %lu, record %08X, health %d, hit to %d, now %d of %d\n", port_frames, foe, last, now, *h, whole);
    }
    who = foe, last = *h;
    return 0;
}
int von_k_boss2(void) { return boss_quarter(sh4c.r[4]); }
int von_k_boss4(void) { return boss(*(const uint32_t *)(uintptr_t)0x0C27B054u, 8); }          /* (chapter 5's) */
/* one hit kills: 0C01944C gives what a shot (0C019640) does more in this place, added to r10. The game has it already, for an item of Original Mode (0C0196F4: a
   player's word 0C27DF94 of -1: the enemy's whole health, its halfword at 118h), but asks for it in that mode alone: here the same in both */
int von_k_01944c(void)
{
    extern unsigned long port_vsyncs; static unsigned long n; static int say = -1;
    const uint32_t foe = sh4c.r[14] & 0x1FFFFFFFu;
    if (sh4c.pr != 0x8C0196CAu && sh4c.pr != 0x0C0196CAu) return 0;
    if (!cheat("onehit", 2) || foe < 0x0C010000u || foe > 0x0CFFF000u) return 0;
    const int health = *(const int16_t *)(uintptr_t)(foe + 0x118);
    if (say < 0) say = getenv("HOTD_CHEATS_SAY") != 0;
    if (say) fprintf(stderr, "onehit %lu: shot %lu kind %d health %d, the shot's own %d\n", port_vsyncs, ++n, *(const int16_t *)(uintptr_t)(foe + 0x1F0), health, (int)(int16_t)sh4c.r[10]);
    if (health <= 0) return 0;
    sh4c.r[0] = (uint32_t)health - sh4c.r[10];
    sh4c.pc = sh4c.pr;
    return 1;
}
#endif
#ifdef PORT_HOTD2
/* 0C029906 and 0C029958 (r4 a model's number): draw it. The size it was given just before (0C038E50, kept at 0C516BA8) is used up by the drawing, which puts 1 back; a model that is not loaded
   (bit 15 of its entry's flags) is passed over and the size stayed, for whatever came next: often the whole scenery, whose walls near the eye then counted as tiny and out of sight (seen by the
   user, 2027-01-01). Now it is put back here too, as the game does itself for number 0. HOTD_SIZE_STAYS=1: as the game has it */
int von_k_model(void)
{
    static int stays = -1; if (stays < 0) stays = getenv("HOTD_SIZE_STAYS") != 0;
    const u32 k = sh4c.r[4];
    if (!stays && k && k < 0x4000 && !(*(const uint16_t *)(uintptr_t)(0x0C27E6D4u + 16 * k + 12) & 0x8000)) *(float *)(uintptr_t)0x0C516BA8u = 1.0f;
    return 0;                                        /* the game's own code goes on */
}
#endif
