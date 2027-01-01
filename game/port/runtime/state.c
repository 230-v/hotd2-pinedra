/* state.c: save states (2026-12-30, arcade House of the Dead 2; for tests). STATE_SAVE=N:FILE: at the first quiet safe point from picture N on everything the game could see is written to
   FILE; STATE_LOAD=FILE: a run begins there. Only the machine is kept (memory, registers, clocks, the sound chip), nothing of how this program does it, so a file goes on working when the
   port changes. Quiet: a list begun and nothing in it yet, the picture before drawn. Every part gives its variables to st_do(), which writes or reads them with their size before them: another
   size, another build's file, is refused. Holds the game's own data: not for anyone else */
#include "machine.h"
#include "port.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <spawn.h>
#include <unistd.h>
#ifdef PORT_STATES
#if defined(PORT_HOTD2A)
#define MAGIC 0x31545348u
#else
#define MAGIC 0x31445448u                         /* (each game its own) */
#endif
static FILE *f;
static int loading, bad;
int state_wanted;                                /* for sh4.c's safe points: 1: a state is to be saved, 2: the game is to pause */
static unsigned long want_at; static char want_name[512], card_name[512];
extern unsigned long port_frames;
static uint64_t ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
int st_loading(void) { return loading; }
/* saving: all into memory first (the game stands for a second), then a thread of its own writes it to the card (MiSTer's: 10 s and more) while the game goes on */
#define MEM_MAX (112u << 20)
static uint8_t *mem; static size_t mem_n; static volatile int writing;
static void put(const void *p, size_t n) { if (mem_n + n > MEM_MAX) bad = 1; else memcpy(mem + mem_n, p, n), mem_n += n; }
static const char *say_; static unsigned long say_till;
static volatile int news;                        /* a message not shown yet: a paused game lets three pictures go for it */
static void say(const char *t) { say_ = t; say_till = port_frames + 90; news = 1; }
void osd_say(const char *t) { say(t); }
const char *state_say(void) { return say_ && port_frames < say_till ? say_ : 0; }      /* (aim.c shows it) */
/* packed by the megabyte, in LZ4's block format (written here from its description): a state is some 40 % smaller, the card's part of the time with it. File: PACKED, then for each piece its
   length, its packed length (the same: as it is) and the bytes; a length of 0 ends it */
#define PACKED 0x315A5350u
#define PIECE (1u << 20)
#define PIECE_MAX (PIECE + PIECE / 255 + 32)
static uint32_t w4(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint8_t *more(uint8_t *o, size_t n) { for (; n >= 255; n -= 255) *o++ = 255; *o++ = (uint8_t)n; return o; }
static size_t pack(const uint8_t *in, size_t n, uint8_t *out)
{
    static uint32_t seen[1 << 14]; uint8_t *o = out; size_t at = 0, from = 0; unsigned miss = 0;
    memset(seen, 0, sizeof seen);                /* place + 1 */
    while (at + 16 < n) {
        const uint32_t v = w4(in + at), h = v * 2654435761u >> 18; const size_t was = seen[h]; seen[h] = (uint32_t)at + 1;
        if (!was || at - (was - 1) > 65535 || w4(in + was - 1) != v) { at += 1 + (miss++ >> 6); continue; }
        size_t len = 4; const size_t ref = was - 1, lit = at - from; miss = 0;
        while (at + len < n - 8 && in[ref + len] == in[at + len]) len++;
        *o++ = (uint8_t)((lit < 15 ? lit : 15) << 4 | (len - 4 < 15 ? len - 4 : 15));
        if (lit >= 15) o = more(o, lit - 15);
        memcpy(o, in + from, lit); o += lit; *o++ = (uint8_t)(at - ref); *o++ = (uint8_t)((at - ref) >> 8);
        if (len - 4 >= 15) o = more(o, len - 4 - 15);
        at += len, from = at;
    }
    const size_t lit = n - from; *o++ = (uint8_t)((lit < 15 ? lit : 15) << 4); if (lit >= 15) o = more(o, lit - 15);
    memcpy(o, in + from, lit); return (size_t)(o + lit - out);
}
static int unpack(const uint8_t *in, size_t n, uint8_t *out, size_t want)       /* 0: not a whole piece */
{
    size_t i = 0, o = 0;
    while (i < n) {
        const unsigned t = in[i++]; size_t lit = t >> 4, len = t & 15; unsigned b;
        if (lit == 15) do { if (i >= n) return 0; b = in[i++], lit += b; } while (b == 255);
        if (lit > n - i || lit > want - o) return 0;
        memcpy(out + o, in + i, lit); i += lit, o += lit;
        if (i == n) break;
        if (n - i < 2) return 0;
        const size_t back = in[i] | (size_t)in[i + 1] << 8; i += 2;
        if (len == 15) do { if (i >= n) return 0; b = in[i++], len += b; } while (b == 255);
        len += 4; if (!back || back > o || len > want - o) return 0;
        for (; len; len--, o++) out[o] = out[o - back];
    }
    return o == want;
}
/* the whole of it is where it belongs, the card if it goes there: said then, not before (2026-12-31) */
static void say_saved(const char *name)
{
    static char t[40]; const char *q = strrchr(name, '.');
    if (q && q > name && q[-1] >= '1' && q[-1] <= '4') snprintf(t, sizeof t, "State %c saved", q[-1]); else snprintf(t, sizeof t, "State saved");
    say(t);
}
static void *write_out(void *u)
{
    (void)u;
    char part[520], card[512]; memcpy(card, card_name, sizeof card); snprintf(part, sizeof part, "%s.new", want_name);
    const uint64_t from = ns(); int no = 0;
    FILE *o = fopen(part, "wb");
    if (o) setvbuf(o, 0, _IONBF, 0);
    /* as it is, which a load reads straight into its places. STATE_PACK=1: packed; the game leaves so little of the processors that this took 3-24 s, where writing all of it takes 1.5-2 (arcade
       5-17) to the card, 0.4-2 to memory; and a load then needs the whole state in memory once more (the arcade's was killed for it) */
    const char *pe = getenv("STATE_PACK"); const int small = pe && atoi(pe);
    uint8_t *b = small ? malloc(8 + PIECE_MAX) : 0; size_t sum = 0; const uint32_t kind = PACKED, end = 0;
    if (!o || (small && (!b || fwrite(&kind, 4, 1, o) != 1))) no = 1;
    for (size_t at = 0; !no && at < mem_n; at += PIECE) {
        uint32_t h[2] = { (uint32_t)(mem_n - at < PIECE ? mem_n - at : PIECE), 0 };
        if (small) {
            h[1] = (uint32_t)pack(mem + at, h[0], b + 8); if (h[1] >= h[0]) h[1] = h[0], memcpy(b + 8, mem + at, h[0]);
            memcpy(b, h, 8); no = fwrite(b, 1, 8 + h[1], o) != 8 + h[1]; sum += 8 + h[1];
        } else no = fwrite(mem + at, 1, h[0], o) != h[0], sum += h[0];
        madvise(mem + at, PIECE, MADV_DONTNEED);     /* (given back at once: never the state twice in memory) */
    }
    if (small && !no && fwrite(&end, 4, 1, o) != 1) no = 1;
    free(b);
    if (o && fflush(o)) no = 1;
    if (o) fsync(fileno(o));
    if (!o || fclose(o) || no || rename(part, want_name)) no = 1, perror(want_name), remove(part);
    fprintf(stderr, "state: %s %s, %zu KB, written in %.1f s\n", want_name, no ? "NOT written" : "is written", sum >> 10, (double)(ns() - from) / 1e9);
    if (no) say("State not saved"); else if (!card[0]) say_saved(want_name);
    char from_[512]; memcpy(from_, want_name, sizeof from_);
    munmap(mem, MEM_MAX); writing = 0;
    if (no || !card[0]) return 0;
    /* then the card's copy, as MiSTer's main program does it for the other cores: by a program of its own, which goes on when the game is ended meanwhile (a restore) */
    static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER; extern char **environ;
    pthread_mutex_lock(&one);
    const uint64_t c0 = ns(); pid_t k; int st = -1;
    char *av[] = { "sh", "-c", "cp \"$0\" \"$1.new\" && sync \"$1.new\" && mv \"$1.new\" \"$1\"", from_, card, 0 };
    if (posix_spawnp(&k, "sh", 0, 0, av, environ) || waitpid(k, &st, 0) != k || st) { fprintf(stderr, "state: %s NOT written to the card\n", card); say("State not saved to SDCard"); }
    else { fprintf(stderr, "state: %s is on the card after %.1f s\n", card, (double)(ns() - c0) / 1e9); say_saved(card); }
    pthread_mutex_unlock(&one);
    return 0;
}
/* a file looked through while the game goes on, before it is ended for a restore (state_fits): the same walk as a save, but each part's length only compared with the file's. No part's saving changes
   anything, so nor does this */
static int looking;
static void look(uint32_t n)
{
    uint32_t k = 0;
    if (!bad && (fread(&k, 4, 1, f) != 1 || k != n || fseek(f, (long)n, SEEK_CUR))) { fprintf(stderr, "state: a part of %u bytes where %u are wanted\n", k, n); bad = 1; }
}
void st_do(void *p, uint32_t n)
{
    uint32_t k = n;
    if (bad) return;
    if (looking) { look(n); return; }
    if (loading) {
        if (fread(&k, 4, 1, f) != 1 || k != n || fread(p, 1, n, f) != n) { fprintf(stderr, "state: a part of %u bytes where %u are wanted\n", k, n); bad = 1; }
    } else put(&k, 4), put(p, n);
}
/* memory: its pages that are not all zero */
static void pages(uint32_t at, uint32_t size)
{
    static uint32_t buf[1024];
    volatile uint32_t *const m = (volatile uint32_t *)(uintptr_t)port_hi(at);
    uint32_t head[2] = { at, size }, was[2] = { at, size };
    if (looking) {
        if (bad || fread(&head[0], 4, 1, f) != 1 || head[0] != 8 || fread(head, 8, 1, f) != 1 || head[0] != at || head[1] != size) { bad = 1; return; }
        for (uint32_t p = 0, last = 0, n = 0;; n++, last = p) {
            if (fread(&p, 4, 1, f) != 1) { bad = 1; return; }
            if (p == ~0u) return;
            if (p >= size / 4096u || (n && p <= last) || fseek(f, 4096, SEEK_CUR)) { bad = 1; return; }
        }
    }
    const int sparse = at >= 0xFF000000u, regs = sparse || size <= 0x10000u;        /* (16 MB of which a few pages are used) */
    st_do(head, 8);
    if (head[0] != was[0] || head[1] != was[1]) bad = 1;
    for (uint32_t p = 0, next = 0; p < size / 4096u && !bad; p++) {
        if (!loading) {
            uint32_t any = 0;
            if (regs) for (int i = 0; i < 1024; i++) buf[i] = m[p * 1024u + i];
            else memcpy(buf, (const void *)(uintptr_t)&m[p * 1024u], 4096);     /* (many words at a time: the texture memory is slow to read) */
            for (int i = 0; i < 1024; i++) any |= buf[i];
            if (any && at == 0xA4000000u) { extern int von_mips_ours(uint32_t a); const void *von_mips_lent(uint32_t a) __attribute__((weak)); const void *q = von_mips_lent ? von_mips_lent(p * 4096u) : 0; if (q) memcpy(buf, q, 4096); else if (von_mips_ours(p * 4096u)) any = 0; }     /* the smaller copies of textures: made anew */
            if (any) put(&p, 4), put(buf, 4096);
        } else {
            if (p == 0 && fread(&next, 4, 1, f) != 1) bad = 1;
            if (p == next) {
                if (fread(buf, 4096, 1, f) != 1) bad = 1;
                if (sparse) { for (int i = 0; i < 1024; i++) if (m[p * 1024u + i] != buf[i]) m[p * 1024u + i] = buf[i]; }
                else for (int i = 0; i < 1024; i++) m[p * 1024u + i] = buf[i];     /* (reading the texture memory is slow on the MiSTer: 8 s for all) */
                if (fread(&next, 4, 1, f) != 1) bad = 1;
            } else if (sparse) { for (int i = 0; i < 1024; i++) if (m[p * 1024u + i]) m[p * 1024u + i] = 0; }
            else for (int i = 0; i < 1024; i++) m[p * 1024u + i] = 0;
        }
    }
    if (!loading) { const uint32_t end = ~0u; put(&end, 4); }
}
void sh4_state(void), hw_state(void), aica_state(void), pvr_state(void), naomi_rom_state(void), naomi_maple_state(void);
void aica_state_lock(int on);
static void all(void)
{
    aica_state_lock(1);
    pages(0x8C000000u, PORT_RAM_SIZE);
    pages(0xA0800000u, PORT_ARAM_SIZE);
    { void von_mips_hold(int on) __attribute__((weak)); if (!loading && von_mips_hold) von_mips_hold(1); pages(0xA4000000u, PORT_VRAM_SIZE); if (!loading && von_mips_hold) von_mips_hold(0); }
    pages(0xA5000000u, PORT_VRAM_SIZE);
    pages(0xA05F0000u, 0x10000u);
    pages(0xA0700000u, 0x10000u);
    pages(0xA0710000u, 0x10000u);
#ifndef PORT_DC
    pages(0xA0200000u, 0x8000u);
#endif
    pages(0xFF000000u, 0x01000000u);
    aica_state();
    aica_state_lock(0);
    { uint32_t n = (uint32_t)port_frames; st_do(&n, 4); port_frames = n; }
#ifdef PORT_DC
    { void dc_disc_state(void); dc_disc_state(); }
    { void von_blocks_state(void) __attribute__((weak)); if (von_blocks_state) von_blocks_state(); }
#else
    naomi_rom_state(); naomi_maple_state();
#endif
    sh4_state();
    pvr_state();
    hw_state();                                  /* last: the clocks go on from here */
}
/* 1: NAME is a whole state that this program can load */
static int state_fits(const char *name)
{
    uint32_t m = 0; long end, at;
    if (!(f = fopen(name, "rb"))) return 0;
    setvbuf(f, 0, _IOFBF, 8192);
    looking = 1; loading = bad = 0;
    if (fread(&m, 4, 1, f) != 1 || (m != MAGIC && m != PACKED)) bad = 1;
    else if (m == MAGIC) {
        all(); at = ftell(f); fseek(f, 0, SEEK_END); end = ftell(f);
        if (at != end) bad = 1;                  /* (cut off, or more in it than this program knows) */
    }
    fclose(f); f = 0; looking = 0; m = (uint32_t)bad; bad = 0;
    return !m;
}
static unsigned long every; static char every_name[300];      /* STATE_EVERY=N:NAME (tests): every N pictures one, NAME_PICTURE.st */
void state_init(void)
{
    const char *e = getenv("STATE_SAVE"), *q;
    if (getenv("STATE_REFUSED")) say("State could not be loaded"), say_till = 1200;      /* (the start script, after a load that ended with 2: the game from its beginning instead) */
    if (e && (q = strchr(e, ':'))) { want_at = strtoul(e, 0, 10); snprintf(want_name, sizeof want_name, "%s", q + 1); state_wanted |= 1; }
    if ((e = getenv("STATE_EVERY")) && (q = strchr(e, ':')) && strtoul(e, 0, 10)) { want_at = every = strtoul(e, 0, 10); snprintf(every_name, sizeof every_name, "%s", q + 1); state_wanted |= 1; }
}
void state_ask(const char *file) { want_at = 0; snprintf(want_name, sizeof want_name, "%s", file); state_wanted |= 1; }     /* (tests) */
void hw_clocks_on(uint64_t ns);
int pvr_state_quiet(void), pnd_vr2_state_quiet(void), port_in_interrupt(void);
void pnd_models_wait(void);
/* (sh4.c) at a safe point of the program itself, no interrupt's */
void state_save_now(void)
{
    if (port_frames < want_at) return;
    { static unsigned long asked, irq; if (++asked == 200000) fprintf(stderr, "state: no quiet point since picture %lu: %lu of %lu in an interrupt, quiet now %d\n", want_at, irq, asked, pvr_state_quiet()); if (port_in_interrupt()) irq++; }
    if (port_in_interrupt() || !pvr_state_quiet()) return;
    for (int i = 0; !pnd_vr2_state_quiet(); i++) { static int said; if (i == 1000) { if (!said++) fprintf(stderr, "state: the picture before does not end\n"); return; } usleep(200); }     /* (the core draws one behind; its end is raised by the ticker) */
    if (writing) return;
    if (every) snprintf(want_name, sizeof want_name, "%s_%lu.st", every_name, want_at), want_at += every; else state_wanted &= ~1;
    pnd_models_wait();
    mem = mmap(0, MEM_MAX, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (mem == MAP_FAILED) { say("State not saved"); return; }
    const uint64_t from = ns(); const uint32_t m = MAGIC;
    hw_clocks_on(~0ull);
    loading = bad = 0; mem_n = 0;
    put(&m, 4); all();
    hw_clocks_on(ns() - from);
    fprintf(stderr, "state: %s at picture %lu, %zu KB, %.2f s\n", bad ? "too large, NOT saved" : "taken", port_frames, mem_n >> 10, (double)(ns() - from) / 1e9);
    pthread_t t; pthread_attr_t a; const struct sched_param sp = { 0 };
    pthread_attr_init(&a); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED); pthread_attr_setschedpolicy(&a, SCHED_OTHER); pthread_attr_setschedparam(&a, &sp);
    writing = 1;
    if (bad || pthread_create(&t, &a, write_out, 0)) { writing = 0; munmap(mem, MEM_MAX); say("State not saved"); }
    else {                                       /* the words as in MiSTer's PSX core */
        static char t[40]; const char *q = strrchr(want_name, '.');
        if (q && q > want_name && q[-1] >= '1' && q[-1] <= '4') snprintf(t, sizeof t, "Save to state %c", q[-1]); else snprintf(t, sizeof t, "Save state");
        say(t);
    }
}
/* the OSD's lines "savestate" and "loadstate" (aim.c), named and ordered as in MiSTer's other cores (PSX, Gameboy): four slots ("slot"), beside the player's saves; "stateto" 0 on the card,
   1 in the machine's memory (/tmp): quick, nothing written to the card, gone when it is switched off; a slot not there yet is loaded from the card. To load: the program ends with 10, the
   file's name in /tmp/NAME_load, and its start script starts it again with STATE_LOAD: nothing of the run before can be left over */
const char *port_save_dir(void);
int aim_osd(const char *name);
extern const char *port_vmu_dir;                 /* --vmu DIR: the save folder (runner.c) */
static void slot_name(char *b, size_t n, int slot, int ram)
{
    const char *d = port_vmu_dir ? port_vmu_dir : port_save_dir(); uint32_t h = 2166136261u; for (const char *q = d; *q; q++) h = (h ^ (uint8_t)*q) * 16777619u;
    const char *e = getenv("STATE_FILES");       /* (the start script: DIR/GAME, where MiSTer's own cores have theirs, /media/fat/savestates: DIR/GAME_1.ss to _4) */
    if (!ram && e && *e) { snprintf(b, n, "%s_%d.ss", e, slot + 1); return; }
    if (ram) snprintf(b, n, "/tmp/%s_%08x_state%d.st", PORT_NAME, h, slot + 1); else snprintf(b, n, "%s/state%d.st", d, slot + 1);      /* (h: another save folder has states of its own) */
}
/* where the card's copies were until 2026-12-31, beside the player's saves: still read when the slot is empty in the new place */
static void slot_old(char *b, size_t n, int slot) { snprintf(b, n, "%s/state%d.st", port_vmu_dir ? port_vmu_dir : port_save_dir(), slot + 1); }
static long room_kb(void)                        /* the machine's free memory */
{
    char l[128]; long kb = 1 << 30; FILE *f = fopen("/proc/meminfo", "r");
    while (f && fgets(l, sizeof l, f)) if (sscanf(l, "MemAvailable: %ld", &kb) == 1) break;
    if (f) fclose(f);
    return kb;
}
/* little memory left: the copies in memory that are on the card as well go, KEEP's not */
#if defined(PORT_HOTD2A)
#define ROOM_MB 220                              /* (NAOMI: a state is 36 MB and the game wants its ROM's pages at hand: with 146 MB of states in memory it was killed for want of it, 2026-12-30) */
#define NEED_MB 130
#else
#define ROOM_MB 120
#define NEED_MB 30
#endif
static void make_room(int keep)
{
    for (int i = 0; i < 4 && room_kb() < ROOM_MB * 1024; i++) {
        char b[512], c[512]; struct stat x, y; if (i == keep) continue;
        slot_name(b, sizeof b, i, 1); slot_name(c, sizeof c, i, 0);
        if (!stat(b, &x) && !stat(c, &y) && x.st_size == y.st_size && y.st_mtime >= x.st_mtime) fprintf(stderr, "state: slot %d leaves the memory, it is on the card\n", i + 1), remove(b);
    }
}
/* a state goes into memory first (/tmp) and is loaded from there; "Savestates to SDCard: On" copies it to the card behind the game's back. No room in memory: straight to the card */
void state_slot(int load, int slot)              /* slot 0..3: F1 to F4 (aim.c) */
{
    static char text[40];
    const int only = aim_osd("stateto") == 1;
    char b[512], c[512]; slot_name(b, sizeof b, slot, 1); slot_name(c, sizeof c, slot, 0);
    if (writing || state_wanted & 1) { say("Still saving"); return; }
    if (load) {
        if (access(c, R_OK)) slot_old(c, sizeof c, slot);
        if (access(b, R_OK)) memcpy(b, c, sizeof b);
        if (access(b, R_OK)) { snprintf(text, sizeof text, "State %d is empty", slot + 1); say(text); return; }
        if (!state_fits(b)) {                    /* the game goes on; the card's copy may be whole */
            const int other = strcmp(b, c) && state_fits(c);
            fprintf(stderr, "state: %s cannot be loaded\n", b);
            if (!other) { snprintf(text, sizeof text, "State %d could not be loaded", slot + 1); say(text); return; }
            memcpy(b, c, sizeof b);
        }
        char l[96]; snprintf(l, sizeof l, "/tmp/%s_load", PORT_NAME);
        FILE *f = fopen(l, "w"); if (!f) return;
        fprintf(f, "%s\n", b); fclose(f);
        make_room(slot);
        fprintf(stderr, "state: slot %d chosen at picture %lu: %s\n", slot + 1, port_frames, b); fflush(0); { extern int dc_card_flush(void) __attribute__((weak)); if (dc_card_flush) dc_card_flush(); } _exit(10);
    }
    const long need = NEED_MB;                   /* a state, and some for the game */
    card_name[0] = 0; make_room(slot);
    if (room_kb() < need * 1024) {               /* (also with "Savestates to SDCard: Off": better there than lost) */
        fprintf(stderr, "state: only %ld KB of memory free\n", room_kb());
        remove(b); memcpy(want_name, c, sizeof c);
    } else { memcpy(want_name, b, sizeof b); if (!only) memcpy(card_name, c, sizeof c); }
    want_at = 0; state_wanted |= 1;
}
void state_line(int load) { const int s = aim_osd("slot"); state_slot(load, s > 0 && s < 4 ? s : 0); }
/* the OSD's line "pause" (osd.txt; aim.c asks once a picture): the program stands at a safe point, its clocks and its sound with it, the last picture stays. PAUSE_AT=N:S: S seconds at picture N, for tests */
volatile int state_paused;                       /* (aica.c: silence) */
static unsigned long pause_at, pause_s;
static int osd_pause(void) { return aim_osd("pause") == 1; }
void state_pause_look(void)
{
    static int asked;
    if (!asked) { const char *e = getenv("PAUSE_AT"); asked = 1; if (e) sscanf(e, "%lu:%lu", &pause_at, &pause_s); }
    static int let;                              /* saving while paused: the game goes on until the state is taken and its message is in the picture, then it stands again */
    if (news) news = 0, let = 3;
    if (let > 0) { let--; return; }
    if (state_wanted & 1 && port_frames >= want_at) return;
    if (osd_pause() || (pause_at && port_frames >= pause_at)) state_wanted |= 2;
}
static void pause_here(void)
{
    static uint64_t began;
    const uint64_t from = ns(); const int test = pause_at && port_frames >= pause_at;
    if (test && !began) began = from;
    hw_clocks_on(~0ull);                         /* the ticker stands */
    aica_state_lock(1); state_paused = 1; aica_state_lock(0);
    while (osd_pause() || (test && ns() - began < pause_s * 1000000000ull)) {
        extern void aim_paused(void); aim_paused();       /* Reset, Save state, Restore state, the keys */
        if (news || (state_wanted & 1 && port_frames >= want_at)) break;
        usleep(10000);
    }
    if (test && ns() - began >= pause_s * 1000000000ull) pause_at = 0;
    state_paused = 0; state_wanted &= ~2;
    hw_clocks_on(ns() - from);
    fprintf(stderr, "pause: %.1f s at picture %lu\n", (double)(ns() - from) / 1e9, port_frames);
}
void state_point(void)
{
    if (state_wanted & 2 && !port_in_interrupt()) pause_here();
    if (state_wanted & 1) state_save_now();
}
/* before the program begins: 1: it is to go on from the state (sh4_state_go) */
static uint8_t *whole;                           /* a packed state unpacked */
static FILE *unpacked(FILE *in, const char *name)
{
    uint32_t h[2]; size_t n = 0, room = 0; uint8_t *b = malloc(PIECE_MAX); int ok = b != 0;
    for (;;) {
        if (fread(h, 4, 1, in) != 1) { ok = 0; break; }
        if (!h[0]) break;
        if (fread(h + 1, 4, 1, in) != 1 || h[0] > PIECE || h[1] > h[0] || n + h[0] > MEM_MAX) { ok = 0; break; }
        if (n + h[0] > room) { uint8_t *q = realloc(whole, room += 16 * PIECE); if (!q) { ok = 0; break; } whole = q; }
        if (fread(b, 1, h[1], in) != h[1]) { ok = 0; break; }
        if (h[1] == h[0]) memcpy(whole + n, b, h[0]); else if (!unpack(b, h[1], whole + n, h[0])) { ok = 0; break; }
        n += h[0];
    }
    free(b); fclose(in);
    FILE *m = ok && n ? fmemopen(whole, n, "rb") : 0;
    if (!m) { fprintf(stderr, "state: %s is damaged\n", name); exit(2); }
    return m;
}
int state_load(void)
{
    const char *e = getenv("STATE_LOAD"); uint32_t m = 0;
    if (!e) return 0;
    const uint64_t from = ns();
    if (!(f = fopen(e, "rb"))) { perror(e); exit(2); }
    { extern int pnd_vr2_on(void); pnd_vr2_on(); }     /* the graphics core opened first: with VON_MIPS=0 nobody had, and its memory took the texture memory's place after the load */
    { void sh4_tr_first(void) __attribute__((weak)); if (sh4_tr_first) sh4_tr_first(); }      /* the translated code against the program as it came from the disc: later it has written into its own place */
    setvbuf(f, 0, _IOFBF, 1 << 20);
    { uint32_t k = 0; if (fread(&k, 4, 1, f) == 1 && k == PACKED) f = unpacked(f, e); else rewind(f); }     /* (else one from before 2026-12-30, 15:20: as it is) */
    { extern int port_host_depth; port_host_depth++; }     /* no interrupt until the program runs again (sh4_state_go goes on with this one): its handler would be called with the first stack, over the program's own */
    loading = 1;
    if (fread(&m, 4, 1, f) != 1 || m != MAGIC) bad = 1;
    if (!bad) all();
    fclose(f); free(whole); whole = 0; loading = 0; const uint64_t to = ns();
    if (bad) { fprintf(stderr, "state: %s is no state of this program\n", e); exit(2); }
    fprintf(stderr, "state: %s loaded, picture %lu, %.1f s\n", e, port_frames, (double)(to - from) / 1e9);
    { static char t[40]; const char *q = strrchr(e, '.'); if (q && q > e && q[-1] >= '1' && q[-1] <= '4') snprintf(t, sizeof t, "Restore state %c", q[-1]), say(t); }
    return 1;
}
#endif
