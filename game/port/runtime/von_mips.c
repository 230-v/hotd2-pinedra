/* von_mips.c (Virtual-On, 2026-12-28): smaller copies (mip levels) of the game's big textures, for the graphics core. The arena against Bradtos is drawn
   with 256 x 256 and 512 x 512 textures without any: a floor far away then takes a texel here and a texel there, each a miss in the core's texture
   cache, and a frame took 19.7 ms where 16 are there. With levels 8.8 (tools/sim/gpu_variants.py, gpu_time.py: one saved frame).

   - Made here: twiddled square textures of 128 and more, 16 bits or 8-bit palette, without levels of their own. A level keeps one texel of
     four of the level above (in twiddled order every fourth), so no palette is needed and none can be wrong (2026-12-29, VON_MIPS_VQ=1, another game's way:
     compressed ones too, written out in 16 bits, a level the mean of four and as late as can be, D 1, so that the road keeps its lines: 11.0 -> 8.9 ms); the D adjust stays the chip's own 4 (against Bradtos
     59 fps; 3: 58, 2: 55, and the pictures of 3 and 4 look the same).
   - Where: in texture memory that never held anything in 18 fights, machine select and the demo (tools/vram_scan.sh, every 6th frame on the PC; a look at the
     end of a run is not enough: machine select's textures at 590000-5FFFFF were gone by then, and copies lay over Dordray's own). A piece is taken only if it
     is empty, and a room is closed when the game writes there or draws with a texture in it.
   - Who: a thread of ordinary priority on the worker's core copies; the game thread only looks a header's texture up (von_put) and says what was
     written (pvr_vram_write). A copy is used when it is whole, and no more from the moment its original is written. The CPU's own stores into
     texture memory pass no hook: the game thread compares 16 words of an original in each frame that draws with its copy, 64 in four. (At first
     the maker did, four times a second when it got the core: in machine select Dordray wore another machine's texture for seconds.)
   - The player's choice, made before the start: "optimised", with the copies, or "original", every header as the game sent it, as the arcade's chip
     drew it. VON_GRAPHICS, which run.sh sets from Pinedra Collection's file for the game if there is one; else graphics= in settings.cfg here.
   VON_MIPS=0: off; 2: nothing changed, only what the game uses of texture memory, at the run's end */
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "machine.h"
#include "game.h"

int von_mips = -1;
static uint32_t d_squeezed = 1, least = 4;        /* the D adjust of compressed ones (4: the chip's own; 1: a level is used as late as can be), and the smallest side that gets levels (3: 64, 4: 128) */
static int optimised = 1, squeezed;              /* squeezed: the compressed textures too */

/* settings.cfg beside the program, the form of Pinedra Collection's: lines key=value */
static int chosen(const char *env, const char *key, const char *other)   /* is it the other than the usual one */
{
    const char *e = getenv(env);
    char line[128];
    const size_t n = strlen(key);
    int is = 0;
    if (e && *e) return strcmp(e, other) == 0;
    FILE *f = fopen("settings.cfg", "r");
    while (f && fgets(line, sizeof line, f))
        if (strncmp(line, key, n) == 0 && line[n] == '=') is = strncmp(line + n + 1, other, strlen(other)) == 0;
    if (f) fclose(f);
    return is;
}
#if defined(__arm__) && PORT_VRAM_CORE == 0x01000000u
#define VRAM64 ((uint8_t *)(uintptr_t)0xA4000000u)
#define N 128
static uint32_t d_adjust = 4;                    /* VON_MIPS_D=1-15: 4 as the chip's own, less: later */
#define KEEP 4                                   /* frames a copy no longer used stays: the core may still draw with it */
extern unsigned long port_frames;
void pnd_vr2_wc_drain(void);
void pnd_ev(int what, int arg);
int pnd_vr2_on(void);

static struct room { uint32_t at, end; int closed; } room[] = {
#ifdef PORT_DC
    { 0x800000u, 0xC00000u, 0 }, { 0xC00000u, 0x1000000u, 0 }      /* the game has 8 MB and never sees these (machine.h) */
#else
    { 0xDC0000u, GAME_HUD_TEX, 0 }, { 0x610000u, 0x920000u, 0 }
#endif
};
static uint8_t ours[512];                        /* 32 KB pieces the maker has written: the others have to be empty when it takes them */
#define ROOMS 2
enum { EMPTY, WANTED, MAKING, READY, STALE };
static struct tex {
    int state;                                   /* game thread: EMPTY to WANTED, any to STALE; the maker the rest */
    uint32_t base, side, by, bytes, vq, f;       /* f: the format, of a compressed one;  bytes: the original's; vq: 2048 of them its 256 blocks of four, then a byte a block */
    uint32_t to, size;                           /* the copy's place, the maker's alone; size 0: none */
    unsigned long used, stale_at;
    unsigned spoilt;                             /* how often its original was written: one that always is is left alone */
    uint32_t word[64];
    unsigned long looked;                        /* the frame of the game thread's last look at the original */
} tex[N];
static uint8_t map_wrote[256];
/* 2026-12-29: game thread's alone: the 32 KB pieces of texture memory that any entry's original lies in. A film's picture comes in some twenty
   thousand small writes, and each went through the whole list twice: 54 pictures a second for 59.5 */
static uint8_t watched[PORT_VRAM_CORE >> 15];
static unsigned long n_unseen, n_made, n_stale, n_full, n_patched, n_seen;
static uint64_t made_bytes;

/* 64 words of the original, spread over it: as they were in what the copy was made from (word), and now */
static inline uint32_t spot(const struct tex *t, uint32_t i) { return (i * (t->bytes / 64) + (t->vq ? 0 : i * 52 & 252)) & ~3u; }
static int same(const struct tex *t, uint32_t from, uint32_t step)
{
    for (uint32_t i = from; i < 64; i += step) if (*(volatile uint32_t *)(VRAM64 + t->base + spot(t, i)) != t->word[i]) return 0;
    return 1;
}
static void spoil(struct tex *t)
{
    int s = __atomic_load_n(&t->state, __ATOMIC_ACQUIRE);
    if (s == EMPTY || s == STALE) return;
    t->stale_at = port_frames, t->spoilt++;
    __atomic_store_n(&t->state, STALE, __ATOMIC_RELEASE);
    n_stale++;
}

/* game thread: the game has something of its own from a to e: no copies in that room */
static void shut(uint32_t a, uint32_t e, const char *how)
{
    for (int r = 0; r < ROOMS; r++)
        if (a < room[r].end && e > room[r].at && !room[r].closed) {
            room[r].closed = 1;
            fprintf(stderr, "von_mips: the game %s %06X-%06X itself (frame %lu): room %d closed\n", how, a, e, port_frames, r);
            for (int i = 0; i < N; i++) if (tex[i].size && tex[i].to >= room[r].at && tex[i].to < room[r].end) spoil(&tex[i]);
        }
}
/* game thread: n bytes written at a of texture memory's 64-bit view */
void von_mips_wrote(uint32_t a, uint32_t n)
{
    if (von_mips <= 0 || !n) return;
    const uint32_t e = a + n;
    if (von_mips == 2) { for (uint32_t k = a >> 16; k <= (e - 1) >> 16 && k < 256; k++) map_wrote[k] = 1; return; }
#ifndef PORT_DC                                  /* (the Dreamcast version's rooms lie past the game's 8 MB: it never writes there) */
    shut(a, e, "writes");
#endif
    for (uint32_t k = a >> 15; k <= (e - 1) >> 15 && k < sizeof watched; k++) {
        if (!watched[k]) continue;
        const uint32_t lo = k << 15, hi = lo + 0x8000u;
        int any = 0;
        for (int i = 0; i < N; i++) {
            if (tex[i].state == EMPTY || tex[i].base >= hi || tex[i].base + tex[i].bytes <= lo) continue;
            any = 1;
            if (a < tex[i].base + tex[i].bytes && e > tex[i].base) spoil(&tex[i]);
        }
        if (!any) watched[k] = 0;                /* (entries are made on this thread only: no one adds one meanwhile) */
    }
}

/* game thread: whole parameters on their way to the core, in the queue's own copy */
void von_mips_params(uint32_t *w, uint32_t n)
{
    static int pair, half;                       /* pair: a corner of this header's is two parameters long */
#ifndef PORT_DC
    if (von_mips != 1) return;
#endif
    for (; n--; w += 8) {
        if (half) { half = 0; continue; }        /* the second of two: no header, whatever it looks like */
        const uint32_t p = w[0], t = p >> 29;
        if (t == 7) { half = pair; continue; }
        if (t != 4 && t != 5) continue;
        {   /* sprites, shadow volumes (2026-12-29, another game: one's corner was taken for a header), float colours with a texture; and a header of two (von_worker.c lower_all) */
            const uint32_t l = p >> 24 & 7, colour = p >> 4 & 3; const int solid = t == 5 || l == 1 || l == 3;
            pair = solid || (colour == 1 && (p & 8)); half = !solid && colour == 2 && (p & 12) == 12;
        }
#ifdef PORT_DC
        if (p & 8) w[3] &= ~0x100000u;           /* the chip's address in 8 MB: its top bit does not count there, for the core it now would */
        if (von_mips != 1) continue;
#endif
        const uint32_t list = p >> 24 & 7, tsp = w[2], tcw = w[3], f = tcw >> 27 & 7, s = tsp & 7;
        if (!(p & 8) || list == 1 || list == 3 || s != (tsp >> 3 & 7) || s < least || tcw >> 31 || ((tcw >> 30 & 1) && (!squeezed || f > 2)) || !(f == 6 || (f < 3 && !(tcw & 0x04000000u)))) continue;
        n_seen++;
        const uint32_t base = (tcw & 0x1FFFFF) << 3, side = 8u << s, by = f == 6 ? 1 : 2, vq = tcw >> 30 & 1;
        struct tex *e = 0;
        for (uint32_t i = 0, at = (base >> 11) * 7u; i < N && !e; i++) {
            struct tex *q = &tex[(at + i) % N];
            const int st = __atomic_load_n(&q->state, __ATOMIC_ACQUIRE);
            if (st == EMPTY) {                   /* (never emptied again but by the maker's sweep: a second entry for one texture does no harm) */
                q->base = base, q->side = side, q->by = by, q->vq = vq, q->f = f, q->bytes = vq ? 2048 + side * side / 4 : side * side * by, q->spoilt = 0, q->used = port_frames;
                shut(base, base + q->bytes, "draws with");
                for (uint32_t k = base >> 15; k <= (base + q->bytes - 1) >> 15 && k < sizeof watched; k++) watched[k] = 1;
                __atomic_store_n(&q->state, WANTED, __ATOMIC_RELEASE);
                e = q;
            } else if (q->base == base && q->side == side && q->by == by && q->vq == vq && (!vq || q->f == f)) e = q;
        }
        if (!e) continue;
        e->used = port_frames;
        if (__atomic_load_n(&e->state, __ATOMIC_ACQUIRE) != READY) continue;
        if (e->looked != port_frames) {          /* once a frame, 16 of the 64 words, by turns */
            e->looked = port_frames;
            if (!same(e, port_frames & 3, 4)) {
                if (n_unseen++ < 20) fprintf(stderr, "von_mips: %06X (%u) changed unseen, frame %lu\n", e->base, e->side, port_frames);
                spoil(e);
                continue;
            }
        }
        w[2] = (tsp & ~0xF00u) | (vq ? d_squeezed : d_adjust) << 8;
        w[3] = (tcw & ~0x401FFFFFu) | 0x80000000u | e->to >> 3;
        n_patched++;
    }
}

/* VON_MIPS_LOG=N: at frame N each copy in use, against its original */
static void look_over(void)
{
    static long at = -1;
    if (at < 0) { const char *e = getenv("VON_MIPS_LOG"); at = e ? atol(e) : 0; }
    if (!at || port_frames < (unsigned long)at) return;
    at = 0;
    for (int i = 0; i < N; i++) {
        const struct tex *t = &tex[i];
        if (t->state == EMPTY || t->vq || port_frames - t->used > 3) continue;
        uint32_t sum = 3, wrong = 0, w1 = 0;
        for (uint32_t s = 1; s < t->side; s *= 2) sum += s * s;
        const uint8_t *a = VRAM64 + t->base, *b = VRAM64 + t->to + sum * t->by;
        if (t->state == READY) for (uint32_t k = 0; k < t->bytes; k++) wrong += a[k] != b[k];
        const uint8_t *c = b - t->bytes / 4;
        if (t->state == READY && t->by == 1) for (uint32_t k = 0; k < t->bytes / 4; k++) w1 += c[k] != a[4 * k];
        fprintf(stderr, "von_mips look: frame %lu: %06X side %u by %u state %d copy %06X size %u: %u bytes of the top level wrong, %u of the next, spoilt %u\n", port_frames, t->base, t->side, t->by, t->state, t->to, t->size, wrong, w1, t->spoilt);
    }
}

/* ---- the maker ---- */
/* pieces from at on that the maker never wrote: empty? 0, and they are the maker's; else where the game's piece ends */
static uint32_t taken(uint32_t at, uint32_t size)
{
    for (uint32_t k = at >> 15; k <= (at + size - 1) >> 15; k++) {
        if (ours[k]) continue;
        const uint64_t *q = (const uint64_t *)(VRAM64 + (k << 15));
        for (int i = 0; i < 4096; i++) if (q[i]) {
            static int told;
            if (told++ < 20) fprintf(stderr, "von_mips: %06X is not empty (frame %lu): left alone\n", k << 15, port_frames);
            return (k + 1) << 15;
        }
    }
    for (uint32_t k = at >> 15; k <= (at + size - 1) >> 15; k++) ours[k] = 1;
    return 0;
}
static uint32_t place(uint32_t size)             /* the first gap that is large enough; 0 none */
{
    for (int r = 0; r < ROOMS; r++) {
        if (room[r].closed) continue;
        for (uint32_t at = room[r].at;;) {
            uint32_t next = 0;
            if (at + size > room[r].end) break;
            for (int i = 0; i < N; i++) if (tex[i].size && tex[i].to < at + size && tex[i].to + tex[i].size > at && tex[i].to + tex[i].size > next) next = tex[i].to + tex[i].size;
            if (!next && !(next = taken(at, size))) return at;
            at = next;
        }
    }
    return 0;
}
/* four texels' mean: 1555 (see-through or not: as two of them are), 565, 4444 */
static inline uint16_t mean(const uint16_t *p, uint32_t f)
{
    static const uint32_t m[3][2] = { { 0x7C1F, 0x03E0 }, { 0xF81F, 0x07E0 }, { 0x0F0F, 0xF0F0 } }, half[3][2] = { { 0x0802, 0x0040 }, { 0x1002, 0x0040 }, { 0x0202, 0x2020 } };
    uint32_t v = 0;
    for (int k = 0; k < 2; k++) v |= ((p[0] & m[f][k]) + (p[1] & m[f][k]) + (p[2] & m[f][k]) + (p[3] & m[f][k]) + half[f][k]) >> 2 & m[f][k];
    if (f == 0 && (p[0] >> 15) + (p[1] >> 15) + (p[2] >> 15) + (p[3] >> 15) >= 2) v |= 0x8000;
    return (uint16_t)v;
}
static void make(struct tex *t)
{
    static uint8_t b[(512 * 512 * 4 / 3 + 64) * 2] __attribute__((aligned(64)));
    uint32_t off[12], k = 0, sum = 3, size;
    if (t->side > 512 || t->base + t->bytes > PORT_VRAM_SIZE) { t->spoilt = 99, spoil(t); return; }
    for (uint32_t s = 1; s <= t->side; s *= 2) off[k++] = sum * t->by, sum += s * s;      /* the smallest first */
    size = (sum * t->by + 63) & ~63u;
    const uint32_t to = place(size);
    if (!to) {                                   /* what no frame has used for a second makes way */
        n_full++;
        for (int i = 0; i < N; i++) if (__atomic_load_n(&tex[i].state, __ATOMIC_ACQUIRE) == READY && port_frames - tex[i].used > 60) spoil(&tex[i]);
        return;
    }
    int was = WANTED;
    if (!__atomic_compare_exchange_n(&t->state, &was, MAKING, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
    t->to = to, t->size = size;
    static uint8_t packed[2048 + 512 * 512 / 4] __attribute__((aligned(64)));
    const uint8_t *const got = t->vq ? packed : b + off[k - 1];
    memcpy((uint8_t *)got, VRAM64 + t->base, t->bytes);
    for (uint32_t i = 0; i < 64; i++) memcpy(&t->word[i], got + spot(t, i), 4);
    if (t->vq) for (uint32_t i = 0; i < t->side * t->side / 4; i++) memcpy(b + off[k - 1] + 8 * i, packed + 8u * packed[2048 + i], 8);
    for (uint32_t s = t->side / 2, l = k - 1; l > 0; s /= 2, l--) {
        const uint8_t *from = b + off[l]; uint8_t *d = b + off[l - 1];
        if (t->by == 1) for (uint32_t i = 0; i < s * s; i++) d[i] = from[4 * i];
        else if (t->vq) for (uint32_t i = 0; i < s * s; i++) ((uint16_t *)d)[i] = mean((const uint16_t *)from + 4 * i, t->f);
        else for (uint32_t i = 0; i < s * s; i++) memcpy(d + 2 * i, from + 8 * i, 2);
    }
    memcpy(VRAM64 + to, b, size);
    pnd_vr2_wc_drain();
    was = MAKING;
    if (!same(t, 0, 1)) spoil(t);
    else if (__atomic_compare_exchange_n(&t->state, &was, READY, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) n_made++, made_bytes += size;
}
/* the maker's rank (VON_MIPS_RT=1): the lowest real-time one, under the worker's. As an ordinary thread it was given its turns over the worker by
   Linux's share for ordinary programs (50 ms of each second, in one piece) */
static void make_rank(void)
{
#ifdef __arm__
    const char *e = getenv("VON_MIPS_RT");
    struct sched_param sp = { .sched_priority = 1 };
    if (e && atoi(e)) pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
#endif
}
static void *maker(void *arg)
{
    extern void pnd_place(int core, int realtime);
    (void)arg;
    pnd_place(1, 0);
    make_rank();
    for (;;) {
        struct timespec nap = { 0, 5000000 };
        nanosleep(&nap, 0);
        look_over();
        for (int i = 0; i < N; i++) {
            struct tex *t = &tex[i];
            const int s = __atomic_load_n(&t->state, __ATOMIC_ACQUIRE);
            if (s == WANTED) { pnd_ev(18, (int)(t->bytes >> 10)); make(t); pnd_ev(19, t->state); }
            else if (s == STALE && port_frames - t->stale_at > KEEP) {
                t->size = 0;
                if (t->spoilt < 8 || port_frames - t->stale_at > 1200) {
                    if (t->spoilt >= 8) t->spoilt = 0;
                    __atomic_store_n(&t->state, port_frames - t->used > 600 ? EMPTY : WANTED, __ATOMIC_RELEASE);
                }
            } else if (s == READY && port_frames - t->used > 600) spoil(t);      /* (its place for others) */
        }
    }
    return 0;
}

void von_mips_start(void)
{
    const char *e = getenv("VON_MIPS");
    pthread_t t;
    von_mips = e ? atoi(e) : 1;
    optimised = !chosen("VON_GRAPHICS", "graphics", "original");
    if ((e = getenv("VON_MIPS_D")) && atoi(e) > 0 && atoi(e) < 16) d_adjust = (uint32_t)atoi(e);
#if defined(PORT_HOTD2)
    squeezed = 1;
#endif
#ifdef PORT_HOTD2                                /* (2026-12-30: chapter 1's axe zombies 18.8 -> 14.3 ms, the picture the same but for a softer distance) */
    d_squeezed = 4;
#endif
    if ((e = getenv("VON_MIPS_DVQ")) && atoi(e) > 0 && atoi(e) < 16) d_squeezed = (uint32_t)atoi(e);
    if ((e = getenv("VON_MIPS_LEAST")) && atoi(e) >= 32) least = atoi(e) >= 128 ? 4 : atoi(e) >= 64 ? 3 : 2;
    if ((e = getenv("VON_MIPS_VQ"))) squeezed = atoi(e) != 0;
    if (!optimised && von_mips == 1) von_mips = 0;
    fprintf(stderr, "von: graphics=%s\n", optimised ? "optimised" : "original");
    if (von_mips && !pnd_vr2_on()) von_mips = 0;
    if (von_mips == 1 && pthread_create(&t, 0, maker, 0) == 0) pthread_detach(t);
}
void von_mips_report(void)
{
    if (von_mips <= 0) return;
    if (von_mips == 2) {
        char m[257];
        for (uint32_t k = 0; k < 256; k++) {
            const uint64_t *q = (const uint64_t *)(VRAM64 + (k << 16)); uint64_t any = 0;
            for (int i = 0; i < 8192; i++) any |= q[i];
            m[k] = map_wrote[k] ? 'W' : any ? '#' : '.';
        }
        m[256] = 0;
        fprintf(stderr, "von_mips: texture memory by 64 KB (W written, # not empty): %s\n", m);
        return;
    }
    fprintf(stderr, "von_mips: %lu copies made (%llu KB), %lu dropped, %lu times no room; %lu of %lu headers of big textures without levels drawn with them; %lu changes unseen by the hook\n",
            n_made, (unsigned long long)(made_bytes >> 10), n_stale, n_full, n_patched, n_seen, n_unseen);
}
#else
void von_mips_wrote(uint32_t a, uint32_t n) { (void)a; (void)n; }
void von_mips_params(uint32_t *w, uint32_t n) { (void)w; (void)n; }
void von_mips_start(void) { von_mips = 0; }
void von_mips_report(void) { }
#endif
