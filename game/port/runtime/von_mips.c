/* von_mips.c (2026-12-28): smaller copies (mip levels) of the game's big textures, for the graphics core. The arena against Bradtos is drawn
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
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
#include <pthread.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "machine.h"
#include "game.h"

int von_mips = -1;
static int kept;                                 /* compressed ones stay so: make_kept */
static uint32_t d_squeezed = 1, least = 4;        /* the D adjust of compressed ones (4: the chip's own; 1: a level is used as late as can be), and the smallest side that gets levels (3: 64, 4: 128) */
/* 2026-12-31 (the arcade House of the Dead 2): while the core is near its limit the smaller levels are used half a level sooner: chapter 3's street 17.3 -> 14.3 ms, under one V-blank.
   On after two pictures over 14.8 ms, off after thirty under 11. VON_MIPS_MORE=0: never, 3: always (pnd_vr2.c tells the core's own time) */
static volatile uint32_t d_more; static int more_way = -1;
void von_mips_core(uint32_t us)
{
    static int over, under; static uint32_t most;
    if (!most) { const char *e = getenv("VON_MIPS_MOST"); most = e && atoi(e) >= 2 ? (uint32_t)atoi(e) : 2; }
    if (more_way < 0) { const char *e = getenv("VON_MIPS_MORE");
#ifdef PORT_HOTD2A
        more_way = e ? atoi(e) : 1;
#else
        more_way = e ? atoi(e) : 0;
#endif
        if (more_way == 3) d_more = 2; }
    if (more_way != 1) return;
    if (us > 14800) under = 0, over++; else if (us < 11000) over = 0, under++; else over = under = 0;
    if (over >= (d_more ? 6 : 2) && d_more < most) d_more += 2, over = 0; else if (d_more && under >= 30) d_more -= 2, under = 0;
}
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
#ifdef PORT_HOTD2A
#define N 256
#define PIECES 1                                 /* a room is not closed whole, only the 32 KB pieces the game touches (at the window of chapter 1 3 MB went for 1 KB: 55 ms a picture on the core) */
#else
#define N 128
#endif
static uint32_t d_adjust = 4;                    /* VON_MIPS_D=1-15: 4 as the chip's own, less: later */
#define KEEP 4                                   /* frames a copy no longer used stays: the core may still draw with it */
extern unsigned long port_frames;
void pnd_vr2_wc_drain(void);
void pnd_ev(int what, int arg);
int pnd_vr2_on(void);

static struct room { uint32_t at, end; int closed; } room[] = {
#ifdef PORT_DC
    { 0x800000u, 0xC00000u, 0 }, { 0xC00000u, 0x1000000u, 0 }      /* the game has 8 MB and never sees these (machine.h) */
#elif defined(PORT_HOTD2A)                    /* (arcade House of the Dead 2, 2026-12-30: every piece that is empty; each scene has its textures elsewhere, and what the game writes or draws with is its own from then on, by pieces: PIECES) */
    { 0x8000u, GAME_HUD_TEX, 0 }     /* 0 itself means none */
#else
    { 0xDC0000u, GAME_HUD_TEX, 0 }, { 0x610000u, 0x920000u, 0 }
#endif
};
static uint8_t gone[512];                        /* PIECES: the game's own */
static uint8_t ours[512];                        /* 32 KB pieces the maker has written: the others have to be empty when it takes them */
#define ROOMS (int)(sizeof room / sizeof *room)
enum { EMPTY, WANTED, MAKING, READY, STALE };
static struct tex {
    int state;                                   /* game thread: EMPTY to WANTED, any to STALE; the maker the rest */
    uint32_t base, side, by, bytes, vq, f;       /* f: the format, of a compressed one;  bytes: the original's; vq: 2048 of them its 256 blocks of four, then a byte a block */
    uint32_t to, size;                           /* the copy's place, the maker's alone; size 0: none */
    unsigned long used, stale_at;
    unsigned spoilt;                             /* how often its original was written: one that always is is left alone */
    uint32_t word[64];
    unsigned long again;                         /* no room: not before this picture once more */
    int touched;                                 /* the program stored near it while its copy was made: the maker compares all of it */
    int rough;                                   /* the maker's: made the quick way, to be made well when nothing else waits */
    unsigned long looked;                        /* the frame of the game thread's last look at the original */
} tex[N];
static uint8_t map_wrote[256];
/* 2026-12-29: game thread's alone: the 32 KB pieces of texture memory that any entry's original lies in. A film's picture comes in some twenty
   thousand small writes, and each went through the whole list twice: 54 pictures a second for 59.5 */
static uint8_t watched[PORT_VRAM_CORE >> 15];
static unsigned long n_nolist, n_unseen, n_made, n_stale, n_full, n_patched, n_seen;
static uint64_t made_bytes;

/* 64 words of the original, spread over it: as they were in what the copy was made from (word), and now */
static inline uint32_t spot(const struct tex *t, uint32_t i) { return (i * (t->bytes / 64) + (t->vq ? 0 : i * 52 & 252)) & ~3u; }
static int same(const struct tex *t, uint32_t from, uint32_t step)
{
    for (uint32_t i = from; i < 64; i += step) if (*(volatile uint32_t *)(VRAM64 + t->base + spot(t, i)) != t->word[i]) return 0;
    return 1;
}
uint32_t mips_say;
static void __attribute__((noinline)) spoil(struct tex *t)
{
    int s = __atomic_load_n(&t->state, __ATOMIC_ACQUIRE);
    if (s == EMPTY || s == STALE) return;
    t->stale_at = port_frames, t->spoilt++;
    { /* VON_MIPS_SAY=PLACE (hex): what becomes of one texture's copy */ extern uint32_t mips_say; if (mips_say && t->base == mips_say) fprintf(stderr, "von_mips: %06X (%u) dropped the %u. time, picture %lu, from %p\n", t->base, t->side, t->spoilt, port_frames, __builtin_return_address(0)); }
    __atomic_store_n(&t->state, STALE, __ATOMIC_RELEASE);
    n_stale++;
}

#ifdef PIECES
/* Lent pieces (2026-12-30). After a chapter's first minutes 456 of the 512 were the game's: it never empties what an earlier scene left, and the window of chapter 1 stood at 20
   pictures a second for want of room (from a state 36). So one the game has drawn with, but neither drawn with nor touched for LEND pictures, is lent to the maker: what
   is in it is kept in RAM and put back before the game draws with it, writes or reads there (every way there passes here), and a state takes it from RAM. */
/* 2026-12-31: 300 pictures were too many: from the start of a game the window's 80 textures found no room for six seconds (45 ms a picture on the core). VON_LEND_AGE=pictures; VON_LEND_NEW=1:
   also pieces the game has filled but never drawn with; VON_LEND_AGAIN: how long one that found no room waits */
static uint32_t lend_age = 90, lend_new = 1, lend_again = 20;       /* (no room 0 times then, none of 98 given back; the window 22 -> 43 pictures a second) */
#define LENT_MAX 192
static uint32_t drawn[512], touched[512];        /* the picture (from 1; 0 never) in which the game last did */
static uint8_t lent[512];                        /* 0, or the place in back + 1 */
static uint8_t (*back)[0x8000]; static uint8_t back_used[LENT_MAX];
static pthread_mutex_t lend_lock;                /* with the borrower's rank (PRIO_INHERIT): the maker holds it for 8 KB at most */
static unsigned long n_lent, n_back; static int lend_on = 1;
static void give_back(uint32_t k)                /* lend_lock held */
{
    const int b = lent[k] - 1;
    __atomic_store_n(&gone[k], 1, __ATOMIC_SEQ_CST);
    memcpy(VRAM64 + (k << 15), back[b], 0x8000);
    pnd_vr2_wc_drain();
    __atomic_store_n(&lent[k], 0, __ATOMIC_RELEASE); back_used[b] = 0; n_back++;
}
static void need(uint32_t k)
{
    if (__builtin_expect(!lent[k], 1)) return;
    pthread_mutex_lock(&lend_lock);
    if (lent[k]) give_back(k);
    pthread_mutex_unlock(&lend_lock);
    for (int i = 0; i < N; i++) if (tex[i].size && tex[i].to < (k + 1) << 15 && tex[i].to + tex[i].size > k << 15) spoil(&tex[i]);
}
/* any texture of the game's, from its header */
static void drawing(uint32_t p, uint32_t tsp, uint32_t tcw)
{
    const uint32_t w = 8u << (tsp >> 3 & 7), h = 8u << (tsp & 7), f = tcw >> 27 & 7, a = (tcw & 0x1FFFFF) << 3;
    uint32_t n = tcw >> 30 & 1 ? 2048 + w * h / 4 : f == 5 ? w * h / 2 : f == 6 ? w * h : w * h * 2;
    (void)p;
    if (tcw >> 31) n += n / 3 + 64;
    for (uint32_t k = a >> 15; k <= (a + n - 1) >> 15 && k < 512; k++) { drawn[k] = (uint32_t)port_frames + 1; need(k); }
}
void von_mips_read(uint32_t a) { if (von_mips == 1) need((a & (PORT_VRAM_CORE - 1)) >> 15); }
/* state.c: a page of a lent piece as the game left it; 0: not lent */
const void *von_mips_lent(uint32_t a) { const uint32_t k = a >> 15; return von_mips == 1 && k < 512 && lent[k] ? back[lent[k] - 1] + (a & 0x7FFF) : 0; }
void von_mips_hold(int on) { if (von_mips == 1) { if (on) pthread_mutex_lock(&lend_lock); else pthread_mutex_unlock(&lend_lock); } }
static int idle(uint32_t k)
{
    const uint32_t now = (uint32_t)port_frames + 1;
    return gone[k] && !lent[k] && (drawn[k] || (lend_new && touched[k])) && now - drawn[k] > lend_age && now - touched[k] > lend_age;
}
/* the maker: pieces for `size` bytes, those the game left longest ago; 1 when there are some */
static int borrow(uint32_t size)
{
    const uint32_t n = (size + 0x7FFF) >> 15; uint32_t best = 0, old = 0;
    if (!lend_on || !back) return 0;
    for (uint32_t k = 1; k + n <= GAME_HUD_TEX >> 15; k++) {
        uint32_t least_ = ~0u;
        for (uint32_t i = k; i < k + n && least_; i++) {
            const uint32_t t = drawn[i] > touched[i] ? drawn[i] : touched[i], age = idle(i) ? (uint32_t)port_frames + 1 - t : 0;
            if (age < least_) least_ = age;
        }
        if (least_ > old) old = least_, best = k;
    }
    if (!best) return 0;
    for (uint32_t k = best; k < best + n; k++) {
        int b = 0;
        while (b < LENT_MAX && back_used[b]) b++;
        if (b == LENT_MAX) return 0;
        const uint32_t d = drawn[k], t = touched[k];
        memcpy(back[b], VRAM64 + (k << 15), 0x8000);
        pthread_mutex_lock(&lend_lock);
        const int ok = idle(k) && drawn[k] == d && touched[k] == t;      /* (nobody came while it was read) */
        if (ok) { back_used[b] = 1; ours[k] = 1; __atomic_store_n(&lent[k], (uint8_t)(b + 1), __ATOMIC_SEQ_CST); __atomic_store_n(&gone[k], 0, __ATOMIC_SEQ_CST); n_lent++; }
        pthread_mutex_unlock(&lend_lock);
        if (!ok) return 0;
    }
    return 1;
}
#endif
/* game thread: the game has something of its own from a to e: no copies in that room */
static void shut(uint32_t a, uint32_t e, const char *how)
{
#ifdef PIECES
    (void)how;
    for (uint32_t k = a >> 15; k <= (e - 1) >> 15 && k < sizeof gone; k++) {
        touched[k] = (uint32_t)port_frames + 1;
        if (gone[k]) continue;
        if (lent[k]) { need(k); continue; }
        if (ours[k]) pthread_mutex_lock(&lend_lock);      /* (not in the middle of the maker's writing) */
        __atomic_store_n(&gone[k], 1, __ATOMIC_SEQ_CST);
        if (!ours[k]) continue;
        pthread_mutex_unlock(&lend_lock);
        for (int i = 0; i < N; i++) if (tex[i].size && tex[i].to < (k + 1) << 15 && tex[i].to + tex[i].size > k << 15) spoil(&tex[i]);
    }
    return;
#endif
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
static uint32_t kept_size(uint32_t side)
{ uint32_t n = 2048; for (uint32_t s = 1; s <= side; s *= 2) n += s < 4 ? 1 : s * s / 4; return n; }
static uint32_t level_bytes(const struct tex *t) { uint32_t n = 3; for (uint32_t k = 1; k <= t->side; k *= 2) n += k * k; return n * t->by; }      /* one not compressed, with its levels */
#ifdef PORT_HOTD2A
/* (2027-01-01) the kilobyte at `a`, in which the program itself has stored something: a copy goes only if its original has changed there. The arcade House of the Dead 2 stores a word at
   400000 once a picture, without changing anything; chapter 6's first hall has a texture of 70 % of the screen across that place, whose copy was dropped before it was ever used:
   the core drew 18 ms for 10. The copy holds the original: its blocks first, its own level last */
static int as_copied(const struct tex *t, uint32_t a, uint32_t e)
{
    if (t->vq && !kept) return 0;
    if (a < t->base) a = t->base;
    if (e > t->base + t->bytes) e = t->base + t->bytes;
    const uint32_t own = t->vq ? t->side * t->side / 4 : t->bytes, last = (t->vq ? kept_size(t->side) : level_bytes(t)) - own;     /* where the own level begins in the copy */
    for (; a < e; a += 4) {
        const uint32_t at = a - t->base, c = t->vq ? at < 2048 ? at : last + at - 2048 : last + at;
        if (*(volatile uint32_t *)(VRAM64 + a) != *(volatile uint32_t *)(VRAM64 + t->to + c)) return 0;
    }
    return 1;
}
void von_mips_stored(uint32_t a)
{
    const uint32_t e = a + 1024, k = a >> 15;
    if (von_mips != 1) { von_mips_wrote(a, 1024); return; }
    shut(a, e, "stores");
    if (!watched[k]) return;
    for (int i = 0; i < N; i++) {
        struct tex *t = &tex[i];
        const int st = __atomic_load_n(&t->state, __ATOMIC_ACQUIRE);
        if ((st != MAKING && st != READY) || a >= t->base + t->bytes || e <= t->base) continue;
        __atomic_store_n(&t->touched, 1, __ATOMIC_SEQ_CST);                      /* (the maker may be at its end just now: it looks at this after saying READY) */
        if (__atomic_load_n(&t->state, __ATOMIC_SEQ_CST) == READY && !as_copied(t, a, e)) spoil(t);
    }
}
#endif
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
#ifdef PIECES
        if (p & 8 && list != 1 && list != 3) drawing(p, tsp, tcw);
#endif
        if (!(p & 8) || list == 1 || list == 3 || s != (tsp >> 3 & 7) || s < least || tcw >> 31 || ((tcw >> 30 & 1) && (!squeezed || f > 2)) || !(f == 6 || (f < 3 && !(tcw & 0x04000000u)))) continue;
        n_seen++;
        const uint32_t base = (tcw & 0x1FFFFF) << 3, side = 8u << s, by = f == 6 ? 1 : 2, vq = tcw >> 30 & 1;
        struct tex *e = 0;
        for (uint32_t i = 0, at = (base >> 11) * 7u; i < N && !e; i++) {
            struct tex *q = &tex[(at + i) % N];
            const int st = __atomic_load_n(&q->state, __ATOMIC_ACQUIRE);
            if (st == EMPTY) {                   /* (never emptied again but by the maker's sweep: a second entry for one texture does no harm) */
                q->base = base, q->side = side, q->by = by, q->vq = vq, q->f = f, q->bytes = vq ? 2048 + side * side / 4 : side * side * by, q->spoilt = 0, q->again = 0, q->used = port_frames;
                shut(base, base + q->bytes, "draws with");
                for (uint32_t k = base >> 15; k <= (base + q->bytes - 1) >> 15 && k < sizeof watched; k++) watched[k] = 1;
                __atomic_store_n(&q->state, WANTED, __ATOMIC_RELEASE);
                e = q;
            } else if (q->base == base && q->side == side && q->by == by && q->vq == vq && (!vq || q->f == f)) e = q;
        }
        if (!e) { n_nolist++; continue; }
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
        w[2] = (tsp & ~0xF00u) | (vq ? d_squeezed + d_more : d_adjust) << 8;
        w[3] = (tcw & (kept ? ~0x1FFFFFu : ~0x401FFFFFu)) | 0x80000000u | e->to >> 3;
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
#ifdef PIECES
        if (gone[k]) return (k + 1) << 15;
#endif
        if (ours[k]) continue;
        const uint64_t *q = (const uint64_t *)(VRAM64 + (k << 15));
        for (int i = 0; i < 4096; i++) if (q[i]) {
#ifdef PIECES
            gone[k] = 1; return (k + 1) << 15;
#endif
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
/* 2026-12-30, kept: a compressed texture's copy stays compressed, its smaller levels made of its own 256 blocks: 23 KB for 171 (the arcade House of the
   Dead 2 at chapter 1's window: 66 textures, 8.8 MB and no room; so 2.7, and the core 13.7 ms where it had 50) */
static void open_block(uint8_t *d, const uint16_t *s, uint32_t f)
{
    for (int i = 0; i < 4; i++, d += 4) {
        const uint32_t c = s[i];
        if (f == 1) d[0] = 255, d[1] = c >> 8 & 0xF8, d[2] = c >> 3 & 0xFC, d[3] = c << 3 & 0xF8;
        else if (f == 0) d[0] = c >> 15 ? 255 : 0, d[1] = c >> 7 & 0xF8, d[2] = c >> 2 & 0xF8, d[3] = c << 3 & 0xF8;
        else d[0] = c >> 8 & 0xF0, d[1] = c >> 4 & 0xF0, d[2] = c & 0xF0, d[3] = c << 4 & 0xF0;
    }
}
/* of 256 blocks the one nearest to b: code[i][k] is byte i of block k; the differences by 4, so that sixteen squares fit 16 bits. Eight blocks at a time, and
   nothing out of the vector unit before the end: one at a time a texture took 0.3 to 0.9 s, the Cortex-A9 waits some twenty cycles for each such move */
static uint8_t nearest(uint8_t (*code)[256], const uint8_t *b, int first)
{
    uint16_t lo[8], at[8];
#ifdef __ARM_NEON
    uint8x8_t q[16];
    static const uint16_t count[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
    uint16x8_t best = vdupq_n_u16(0xFFFF), where = vdupq_n_u16(0), n = vld1q_u16(count);
    for (int i = first; i < 16; i++) q[i] = vdup_n_u8(b[i]);
    for (uint32_t k = 0; k < 256; k += 8) {
        uint16x8_t e = vdupq_n_u16(0);
        for (int i = first; i < 16; i++) {
            if (first && !(i & 3)) continue;     /* (no alpha in this format) */
            const uint8x8_t d = vshr_n_u8(vabd_u8(q[i], vld1_u8(code[i] + k)), 2);
            e = vmlal_u8(e, d, d);
        }
        const uint16x8_t less = vcltq_u16(e, best);
        best = vminq_u16(e, best), where = vbslq_u16(less, n, where), n = vaddq_u16(n, vdupq_n_u16(8));
    }
    vst1q_u16(lo, best), vst1q_u16(at, where);
#else
    for (int l = 0; l < 8; l++) lo[l] = 0xFFFF, at[l] = 0;
    for (uint32_t k = 0; k < 256; k++) {
        uint32_t e = 0;
        for (int i = first; i < 16; i++) { if (first && !(i & 3)) continue; const int d = abs(b[i] - code[i][k]) >> 2; e += (uint32_t)(d * d); }
        if (e < lo[k & 7]) lo[k & 7] = (uint16_t)e, at[k & 7] = (uint16_t)k;
    }
#endif
    int m = 0;
    for (int l = 1; l < 8; l++) if (lo[l] < lo[m]) m = l;
    return (uint8_t)at[m];
}
/* 2026-12-31: the same with a fifth of the work: the blocks in the order of their brightness (all twelve or sixteen bytes added up), so only those about as bright are looked at, 40 at
   first, then further out on the side where one could still be nearer: n differences that add up to D make at least D * D / n of squares. A texture took 40 ms of the second core and
   by the clock 70 to 150, and chapter 3's street wants 75 of them at once: eight seconds with the core at 20 to 46 ms a picture. VON_MIPS_CHECK=1: both, compared */
static uint8_t order[256]; static uint16_t bright[256]; static uint8_t start_at[4096 / 16 + 1];
static void sort_blocks(uint8_t (*code)[256], uint8_t (*sorted)[256], int first)
{
    static uint16_t count[4097]; uint16_t sum[256];
    memset(count, 0, sizeof count);
    for (int k = 0; k < 256; k++) { uint32_t v = 0; for (int i = first; i < 16; i++) if (!first || (i & 3)) v += code[i][k]; sum[k] = (uint16_t)v, count[v + 1]++; }
    for (int v = 0; v < 4096; v++) { count[v + 1] = (uint16_t)(count[v + 1] + count[v]); if (!(v & 15)) start_at[v >> 4] = (uint8_t)(count[v] > 255 ? 255 : count[v]); }
    for (int k = 0; k < 256; k++) { const int at = count[sum[k]]++; order[at] = (uint8_t)k, bright[at] = sum[k]; }
    for (int i = first; i < 16; i++) for (int k = 0; k < 256; k++) sorted[i][k] = code[i][order[k]];
}
#ifdef __ARM_NEON
typedef struct { uint16x8_t best, where; } near_t;
static inline __attribute__((always_inline)) near_t near_eight(uint8_t (*code)[256], const uint8x8_t *q, int k, int first, near_t r)
{
    uint16x8_t e = vdupq_n_u16(0), g = vdupq_n_u16(0);
    for (int i = first; i < 16; i += first ? 4 : 2) {
        const uint8x8_t a = vshr_n_u8(vabd_u8(q[i], vld1_u8(code[i] + k)), 2), b = vshr_n_u8(vabd_u8(q[i + 1], vld1_u8(code[i + 1] + k)), 2);
        e = vmlal_u8(e, a, a), g = vmlal_u8(g, b, b);
        if (first) { const uint8x8_t c = vshr_n_u8(vabd_u8(q[i + 2], vld1_u8(code[i + 2] + k)), 2); e = vmlal_u8(e, c, c); }
    }
    static const uint16_t count[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
    e = vaddq_u16(e, g);
    const uint16x8_t less = vcltq_u16(e, r.best);
    r.best = vminq_u16(e, r.best), r.where = vbslq_u16(less, vaddq_u16(vld1q_u16(count), vdupq_n_u16((uint16_t)k)), r.where);
    return r;
}
#endif
static uint8_t nearest_sorted(uint8_t (*code)[256], const uint8_t *b, int first, int rough)
{
    uint32_t v = 0; const uint32_t n = first ? 12 : 16;
    for (int i = first; i < 16; i++) if (!first || (i & 3)) v += b[i];
    int lo = (start_at[v >> 4] >> 3) - (rough ? 1 : 2), hi; if (lo < 0) lo = 0; hi = lo + (rough ? 2 : 5); if (hi > 32) lo -= hi - 32, hi = 32;
    uint32_t best = 0xFFFFFFFF; int at = 0, a = lo, z = hi;
#ifdef __ARM_NEON
    uint8x8_t q[16]; for (int i = first; i < 16; i++) q[i] = vdup_n_u8(b[i]);
    near_t r = { vdupq_n_u16(0xFFFF), vdupq_n_u16(0) };
#endif
    for (;;) {
#ifdef __ARM_NEON
        uint16_t L[8], W[8];
        for (int k = a; k < z; k++) r = near_eight(code, q, 8 * k, first, r);
        vst1q_u16(L, r.best), vst1q_u16(W, r.where); best = 0xFFFFFFFF;
        for (int l = 0; l < 8; l++) if (L[l] < best) best = L[l], at = W[l];
#else
        for (int k = 8 * a; k < 8 * z; k++) { uint32_t e = 0; for (int i = first; i < 16; i++) { if (first && !(i & 3)) continue; const int d = abs(b[i] - code[i][k]) >> 2; e += (uint32_t)(d * d); } if (e < best) best = e, at = k; }
#endif
        if (rough) return order[at];
        /* could one further out be nearer still? (a difference is cut to quarters: up to 3 lost in each) */
        int d; uint32_t far;
        d = lo > 0 ? (int)v - bright[8 * lo - 1] - 3 * (int)n : -1; far = lo > 0 && d > 0 ? (uint32_t)(d / 4) * (uint32_t)(d / 4) / n : 0;
        if (lo > 0 && far < best) { z = lo, a = lo - 3 < 0 ? 0 : lo - 3, lo = a; continue; }
        d = hi < 32 ? bright[8 * hi] - (int)v - 3 * (int)n : -1; far = hi < 32 && d > 0 ? (uint32_t)(d / 4) * (uint32_t)(d / 4) / n : 0;
        if (hi < 32 && far < best) { a = hi, z = hi + 3 > 32 ? 32 : hi + 3, hi = z; continue; }
        return order[at];
    }
}
static void make_kept(const struct tex *t, uint8_t *out, const uint8_t *packed, int rough)         /* out: kept_size, the blocks and then the levels, the smallest first */
{
    static uint16_t lv[256 * 256 * 4 / 3 + 64];
    static uint8_t code[16][256] __attribute__((aligned(16)));
    const uint16_t *cb = (const uint16_t *)packed, *from = 0;
    uint16_t *to = lv; uint8_t *d = out + kept_size(t->side) - t->side * t->side / 4;
    memcpy(out, packed, 2048), memcpy(d, packed + 2048, t->side * t->side / 4);
    for (int k = 0; k < 256; k++) { uint8_t c[16]; open_block(c, cb + 4 * k, t->f); for (int i = 0; i < 16; i++) code[i][k] = c[i]; }
    static uint8_t sorted[16][256] __attribute__((aligned(16))); static int check = -1, old; if (check < 0) check = getenv("VON_MIPS_CHECK") != 0, old = getenv("VON_MIPS_OLD") != 0;
    const int f1 = t->f == 1; sort_blocks(code, sorted, f1); uint32_t n_all = 0, n_other = 0, e_old = 0, e_new = 0;
    uint16_t small[256];                         /* each block's own mean: the first smaller level */
    for (int k = 0; k < 256; k++) small[k] = mean(cb + 4 * k, t->f);
    for (uint32_t s = t->side / 2; s; s /= 2) {
        for (uint32_t i = 0; i < s * s; i++) to[i] = from ? mean(from + 4 * i, t->f) : small[packed[2048 + i]];
        const uint32_t n = s < 4 ? 1 : s * s / 4;
        d -= n;
        for (uint32_t i = 0; i < n; i++) {
            uint8_t b[16]; uint16_t one[4] = { to[0], to[0], to[0], to[0] };
            const uint16_t *q = s == 1 ? one : to + 4 * i;
            if (i && s > 1 && !memcmp(q, q - 4, 8)) { d[i] = d[i - 1]; continue; }
            open_block(b, q, t->f), d[i] = old ? nearest(code, b, f1) : nearest_sorted(sorted, b, f1, rough);
            if (check) { const uint8_t o = nearest(code, b, f1); n_all++, n_other += o != d[i]; for (int j = f1; j < 16; j++) { if (f1 && !(j & 3)) continue; const int x = abs(b[j] - code[j][o]) >> 2, y = abs(b[j] - code[j][d[i]]) >> 2; e_old += (uint32_t)(x * x), e_new += (uint32_t)(y * y); } }
        }
        from = to, to += s * s;
    }
    if (check) fprintf(stderr, "mips check: %06X %u format %u: %u blocks, %u another one, squares %u, before %u\n", t->base, t->side, t->f, n_all, n_other, e_new, e_old);
}
/* VON_MIPS_TIME=1: each copy's time by the clock and the maker's own, us, up to four places in make */
static struct { uint32_t wall, cpu; } mark_[6];
static void mark(int i)
{
    static int on = -1;
    if (on < 0) on = getenv("VON_MIPS_TIME") != 0;
    if (!on) return;
    struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a), clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
    mark_[i].wall = (uint32_t)(a.tv_sec * 1000000ull + a.tv_nsec / 1000), mark_[i].cpu = (uint32_t)(b.tv_sec * 1000000ull + b.tv_nsec / 1000);
    if (i == 4) { fprintf(stderr, "mips time:"); for (int k = 1; k < 5; k++) fprintf(stderr, " %u/%u", mark_[k].wall - mark_[k - 1].wall, mark_[k].cpu - mark_[k - 1].cpu); fprintf(stderr, "\n"); }
}
static void make(struct tex *t)
{
    static uint8_t b[(512 * 512 * 4 / 3 + 64) * 2] __attribute__((aligned(64)));
    uint32_t off[12], k = 0, sum = 3, size;
    if (t->side > 512 || t->base + t->bytes > PORT_VRAM_SIZE) { t->spoilt = 99, spoil(t); return; }
    for (uint32_t s = 1; s <= t->side; s *= 2) off[k++] = sum * t->by, sum += s * s;      /* the smallest first */
    const int keep = kept && t->vq;
    size = ((keep ? kept_size(t->side) : sum * t->by) + 63) & ~63u;
    mark(0);
    uint32_t to = place(size);
#ifdef PIECES
    if (!to && borrow(size)) to = place(size);
#endif
    mark(1);
    if (!to) {
#ifdef PIECES
        t->again = port_frames + lend_again;
#else
        t->again = port_frames + 60;
#endif
            /* (tried every 5 ms, and 150 of them: the second core did nothing else) */
                                                 /* what no frame has used for a second makes way */
        n_full++;
        for (int i = 0; i < N; i++) if (__atomic_load_n(&tex[i].state, __ATOMIC_ACQUIRE) == READY && port_frames - tex[i].used > 60) spoil(&tex[i]);
        return;
    }
    int was = WANTED;
    if (!__atomic_compare_exchange_n(&t->state, &was, MAKING, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
    t->to = to, t->size = size; __atomic_store_n(&t->touched, 0, __ATOMIC_SEQ_CST);
    static uint8_t packed[2048 + 512 * 512 / 4] __attribute__((aligned(64)));
    const uint8_t *const got = t->vq ? packed : b + off[k - 1];
    memcpy((uint8_t *)got, VRAM64 + t->base, t->bytes);
    for (uint32_t i = 0; i < 64; i++) memcpy(&t->word[i], got + spot(t, i), 4);
    mark(2);
    static int quick = -1; if (quick < 0) { const char *e = getenv("VON_MIPS_ROUGH"); quick = !(e && !atoi(e)); }
    t->rough = keep && quick;
    if (keep) make_kept(t, b, packed, t->rough);
    else if (t->vq) for (uint32_t i = 0; i < t->side * t->side / 4; i++) memcpy(b + off[k - 1] + 8 * i, packed + 8u * packed[2048 + i], 8);
    if (!keep) for (uint32_t s = t->side / 2, l = k - 1; l > 0; s /= 2, l--) {
        const uint8_t *from = b + off[l]; uint8_t *d = b + off[l - 1];
        if (t->by == 1) for (uint32_t i = 0; i < s * s; i++) d[i] = from[4 * i];
        else if (t->vq) for (uint32_t i = 0; i < s * s; i++) ((uint16_t *)d)[i] = mean((const uint16_t *)from + 4 * i, t->f);
        else for (uint32_t i = 0; i < s * s; i++) memcpy(d + 2 * i, from + 8 * i, 2);
    }
    mark(3);
    int lost = 0;
#ifdef PIECES
    for (uint32_t at = 0; at < size && !lost; ) {                       /* (never over what the game has put there meanwhile) */
        uint32_t m = 0x2000 - ((to + at) & 0x1FFF); if (m > size - at) m = size - at;
        pthread_mutex_lock(&lend_lock);
        if (gone[(to + at) >> 15]) lost = 1; else memcpy(VRAM64 + to + at, b + at, m);
        pthread_mutex_unlock(&lend_lock);
        at += m;
    }
#else
    memcpy(VRAM64 + to, b, size);
#endif
    pnd_vr2_wc_drain();
    mark(4);
    was = MAKING;
#ifdef PIECES
    for (uint32_t k_ = to >> 15; k_ <= (to + size - 1) >> 15; k_++) lost |= __atomic_load_n(&gone[k_], __ATOMIC_SEQ_CST);      /* (the game came meanwhile) */
#endif
    if (lost || !same(t, 0, 1)) spoil(t);
    else if (__atomic_compare_exchange_n(&t->state, &was, READY, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { n_made++, made_bytes += size; if (mips_say && t->base == mips_say) fprintf(stderr, "von_mips: %06X copy made, picture %lu\n", t->base, port_frames); }
    if (__atomic_load_n(&t->touched, __ATOMIC_SEQ_CST) && __atomic_load_n(&t->state, __ATOMIC_ACQUIRE) == READY && memcmp(got, VRAM64 + t->base, t->bytes)) spoil(t);
}
/* 2026-12-31: a scene's textures all want their copies at once, and until they have them the core draws at a third of the speed: so each is made the quick way first (only the sixteen blocks
   nearest in brightness looked at), and well when none waits any more: the same levels over the first ones, in place. VON_MIPS_ROUGH=0: well at once */
static int refine(struct tex *t)
{
    static uint8_t b[2048 + 512 * 512 / 3 + 64] __attribute__((aligned(64))), packed[2048 + 512 * 512 / 4] __attribute__((aligned(64)));
    t->rough = 0;
    if (!same(t, 0, 1)) return 0;
    memcpy(packed, VRAM64 + t->base, t->bytes);
    make_kept(t, b, packed, 0);
    const uint32_t size = kept_size(t->side) - t->side * t->side / 4, to = t->to;      /* (the largest level is the original's own) */
    if (__atomic_load_n(&t->state, __ATOMIC_ACQUIRE) != READY || !same(t, 0, 1)) return 0;
    for (uint32_t at = 2048; at < size; ) {
        uint32_t m = 0x2000 - ((to + at) & 0x1FFF); if (m > size - at) m = size - at;
#ifdef PIECES
        pthread_mutex_lock(&lend_lock);
        if (gone[(to + at) >> 15]) { pthread_mutex_unlock(&lend_lock); return 0; }
#endif
        memcpy(VRAM64 + to + at, b + at, m);
#ifdef PIECES
        pthread_mutex_unlock(&lend_lock);
#endif
        at += m;
    }
    pnd_vr2_wc_drain();
    return 1;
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
/* save states (state.c): a 32 KB piece the maker has written is no part of the game's machine */
int von_mips_ours(uint32_t a) { return von_mips == 1 && a < sizeof ours << 15 && ours[a >> 15] && !gone[a >> 15]; }
#ifndef PIECES
const void *von_mips_lent(uint32_t a) { (void)a; return 0; }
void von_mips_read(uint32_t a) { (void)a; }
void von_mips_hold(int on) { (void)on; }
#endif
static void *maker(void *arg)
{
    extern void pnd_place(int core, int realtime);
    (void)arg;
    pnd_place(1, 0);
#ifdef PORT_HOTD2A
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), -15);    /* (2026-12-30) before MiSTer's main program, which polls without a pause: a copy took 0.3 s by the clock for 0.04 of work. Behind the worker and the sound (real-time) as before */
#endif
    make_rank();
    for (;;) {
        struct timespec nap = { 0, 5000000 };
        nanosleep(&nap, 0);
        look_over();
        int waiting = 0;
        for (int i = 0; i < N; i++) {
            struct tex *t = &tex[i];
            const int s = __atomic_load_n(&t->state, __ATOMIC_ACQUIRE);
            /* (2027-01-01) not drawn with for ten seconds and never made: its place in the list for others. They stayed for good: after some seven minutes of the arcade House of the Dead 2 all
               N were taken, no new texture had its levels, and the core needed 50 ms a picture (17 to 38 pictures a second in chapter 2) */
            if (s == WANTED && port_frames - t->used > 600) { int was = WANTED; __atomic_compare_exchange_n(&t->state, &was, EMPTY, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE); continue; }
            if (s == WANTED && port_frames < t->again) continue;
#ifdef PIECES
            if (s == WANTED && port_frames - t->used > 60) continue;     /* (not drawn with now) */
#endif
            if (s == WANTED) { waiting = 1; pnd_ev(18, (int)(t->bytes >> 10)); make(t); pnd_ev(19, t->state); }
            else if (s == STALE && port_frames - t->stale_at > KEEP) {
                t->size = 0;
                if (t->spoilt < 8 || port_frames - t->stale_at > 1200 || port_frames - t->used > 600) {
                    if (t->spoilt >= 8) t->spoilt = 0;
                    __atomic_store_n(&t->state, port_frames - t->used > 600 ? EMPTY : WANTED, __ATOMIC_RELEASE);
                }
            } else if (s == READY && port_frames - t->used > 600) spoil(t);      /* (its place for others) */
        }
        if (!waiting) for (int i = 0; i < N; i++) if (tex[i].rough && __atomic_load_n(&tex[i].state, __ATOMIC_ACQUIRE) == READY) { refine(&tex[i]); break; }      /* (one, then a look round) */
    }
    return 0;
}

void von_mips_start(void)
{
    const char *e = getenv("VON_MIPS");
    pthread_t t;
    von_mips = e ? atoi(e) : 1;
    if ((e = getenv("VON_MIPS_SAY"))) mips_say = (uint32_t)strtoul(e, 0, 16);
    optimised = !chosen("VON_GRAPHICS", "graphics", "original");
    if ((e = getenv("VON_MIPS_D")) && atoi(e) > 0 && atoi(e) < 16) d_adjust = (uint32_t)atoi(e);
#if defined(PORT_HOTD2) || defined(PORT_HOTD2A)
    squeezed = 1;
#endif
#if defined(PORT_HOTD2) || defined(PORT_HOTD2A)  /* (2026-12-30: chapter 1's axe zombies 18.8 -> 14.3 ms, the picture the same but for a softer distance) */
    d_squeezed = 4;
#endif
#ifdef PORT_HOTD2A
    kept = 1;
#endif
    if ((e = getenv("VON_MIPS_KEPT"))) kept = atoi(e) != 0;
    if ((e = getenv("VON_MIPS_DVQ")) && atoi(e) > 0 && atoi(e) < 16) d_squeezed = (uint32_t)atoi(e);
    if ((e = getenv("VON_MIPS_LEAST")) && atoi(e) >= 32) least = atoi(e) >= 128 ? 4 : atoi(e) >= 64 ? 3 : 2;
    if ((e = getenv("VON_MIPS_VQ"))) squeezed = atoi(e) != 0;
    if (!optimised && von_mips == 1) von_mips = 0;
    fprintf(stderr, "von: graphics=%s\n", optimised ? "optimised" : "original");
    if (von_mips && !pnd_vr2_on()) von_mips = 0;
#ifdef PIECES
    { pthread_mutexattr_t a; pthread_mutexattr_init(&a); pthread_mutexattr_setprotocol(&a, PTHREAD_PRIO_INHERIT); pthread_mutex_init(&lend_lock, &a); }
    lend_on = !((e = getenv("VON_LEND")) && atoi(e) == 0);
    if ((e = getenv("VON_LEND_AGE")) && atoi(e) > 0) lend_age = (uint32_t)atoi(e);
    if ((e = getenv("VON_LEND_NEW"))) lend_new = atoi(e) != 0;
    if ((e = getenv("VON_LEND_AGAIN")) && atoi(e) > 0) lend_again = (uint32_t)atoi(e);
    if (von_mips == 1 && lend_on) back = malloc(sizeof *back * LENT_MAX);
#endif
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
#ifdef PIECES
    { int g = 0, o = 0, u = 0; char m[513]; for (int k = 0; k < 512; k++) g += gone[k], o += ours[k] && !gone[k], m[k] = gone[k] ? '#' : ours[k] ? 'o' : '.'; m[512] = 0;
      for (int i = 0; i < N; i++) u += tex[i].state != EMPTY;
      fprintf(stderr, "von_mips: %lu pieces lent, %lu given back\n", n_lent, n_back);
      fprintf(stderr, "von_mips: of 512 pieces %d the game's, %d copies'; %d textures known; %s\n", g, o, u, m); }
#endif
    fprintf(stderr, "von_mips: %lu copies made (%llu KB), %lu dropped, %lu times no room; %lu of %lu headers of big textures without levels drawn with them; %lu changes unseen by the hook; %lu found the list full\n",
            n_made, (unsigned long long)(made_bytes >> 10), n_stale, n_full, n_patched, n_seen, n_unseen, n_nolist);
}
#else
void von_mips_wrote(uint32_t a, uint32_t n) { (void)a; (void)n; }
void von_mips_params(uint32_t *w, uint32_t n) { (void)w; (void)n; }
void von_mips_start(void) { von_mips = 0; }
int von_mips_ours(uint32_t a) { (void)a; return 0; }
const void *von_mips_lent(uint32_t a) { (void)a; return 0; }
void von_mips_read(uint32_t a) { (void)a; }
void von_mips_hold(int on) { (void)on; }
void von_mips_report(void) { }
#ifdef PORT_HOTD2A
void von_mips_stored(uint32_t a) { (void)a; }
#endif
#endif
