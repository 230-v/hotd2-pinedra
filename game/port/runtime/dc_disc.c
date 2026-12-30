/* dc_disc.c (2026-12-28): a Dreamcast for a program run from its own entry point (PORT_ENTRY, MACHINE = dreamcast): what the console's
   ROM leaves in RAM, its system calls, and the GD-ROM drive behind them, from a folder with the player's own disc image (a .gdi and its
   tracks; --data DIR). Nothing of the ROM or of a disc is in here. The calls' behaviour: Flycast's reios was read as the description of it.

   Start: IP.BIN (the disc's first 16 sectors) at 0x8C008000, the program it names at 0x8C010000, the vectors, the registers as IP.BIN's
   own code leaves them (VBR 0x8C00F400). IP.BIN's code itself (the licence screen) does not run.
   The calls go through words in RAM (0x8C0000B0 ...), which point at addresses the dispatch table has these port_entry_ functions for.
   A drive command is done when the game's library next runs the drive (function 2), as long as the console's would take DC_DISC_MS (a read: 0).
   CD audio: the tracks are 44.1 kHz 16-bit stereo as they lie on the disc; one voice of the mixer (sound.c), its volume the sound
   chip's registers for the drive's two inputs (EFSDL, EFPAN of 0xA0702040 and 44).
   DC_DISC_LOG=1: every command. */
#define _GNU_SOURCE
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <time.h>
#include <fcntl.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "port.h"
#include "game.h"
#include "sound.h"

#define U32(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define P(a) ((uint8_t *)(uintptr_t)PORT_CANON(a))
#define FAD 150u
#define LEADOUT 549300u
void hw_raise_later(int bit, unsigned us);
void hw_unraise(int bit);
void dc_maple_init(void);
static int log_;
extern const char *port_data_dir;

/* ---- the disc ---- */
static struct track { uint32_t fad, sectors, size; int data, fd; const uint8_t *at; } track[100];       /* at 0: too large to map (32 bits): read by fd */
static int tracks;
static void fail(const char *what, const char *name)
{
    fprintf(stderr, PORT_NAME ": %s: %s (--data DIR: the folder with your disc's .gdi and its tracks)\n", what, name);
    exit(2);
}
static void open_disc(void)
{
    char pat[1200], line[600];
    glob_t g;
    snprintf(pat, sizeof pat, "%s/*.gdi", port_data_dir);
    /* (the folder's own name may have brackets, which glob would take for a pattern) */
    char esc[2400], *e = esc;
    for (const char *p = pat; *p && e < esc + sizeof esc - 4; p++) {
        if (strchr("[]?\\", *p) || (*p == '*' && p != pat + strlen(pat) - 5)) *e++ = '\\';
        *e++ = *p;
    }
    *e = 0;
    if (glob(esc, 0, 0, &g) || !g.gl_pathc) fail("no disc image", port_data_dir);
    FILE *f = fopen(g.gl_pathv[0], "r");
    if (!f || !fgets(line, sizeof line, f)) fail("cannot read", g.gl_pathv[0]);
    while (tracks < 99 && fgets(line, sizeof line, f)) {
        int n, type, size, used = 0;
        unsigned lba;
        char name[400], path[1600], *q = line, *end;
        if (sscanf(line, "%d %u %d %d %n", &n, &lba, &type, &size, &used) < 4) continue;
        q += used;
        if (*q == '"') { q++; end = strchr(q, '"'); } else end = q + strcspn(q, " \t\r\n");
        if (!end) continue;
        *end = 0;
        snprintf(name, sizeof name, "%s", q);
        snprintf(path, sizeof path, "%s/%s", port_data_dir, name);
        int fd = open(path, O_RDONLY);
        struct stat st;
        if (fd < 0 || fstat(fd, &st) < 0) fail("a track is missing", path);
        struct track *t = &track[tracks++];
        t->fad = lba + FAD, t->size = (uint32_t)size, t->sectors = (uint32_t)(st.st_size / size), t->data = type == 4;
        t->at = mmap(0, (size_t)st.st_size, PROT_READ, MAP_SHARED, fd, 0);       /* (shared: pnd_place() holds private mappings in memory, and this is 1.2 GB) */
        t->fd = fd;
        if (t->at != MAP_FAILED) close(fd);
        else if (t->data) t->at = 0, posix_fadvise(fd, 0, 0, POSIX_FADV_SEQUENTIAL);      /* (another game's one track is 1.2 GB) */
        else fail("cannot map", path);
    }
    fclose(f);
    globfree(&g);
    if (tracks < 3) fail("not a Dreamcast disc's image", port_data_dir);
    fprintf(stderr, PORT_NAME ": the disc: %d tracks\n", tracks);
}
static int track_of(uint32_t fad)
{
    for (int i = tracks - 1; i > 0; i--) if (fad >= track[i].fad) return i;
    return 0;
}
static const uint8_t *sector(uint32_t fad)
{
    const struct track *t = &track[track_of(fad)];
    if (fad < t->fad || fad - t->fad >= t->sectors) return 0;
    const uint32_t k = fad - t->fad, in = t->size == 2352 && t->data ? 16 : 0;
    if (!t->at) {                                /* the game thread's alone (a data track); good until the next call */
        static uint8_t got[16 * 2352]; static const struct track *whose; static uint32_t first, n;
        if (whose != t || k < first || k >= first + n) {
            const ssize_t b = pread(t->fd, got, 16 * t->size, (off_t)k * t->size);
            if (b < (ssize_t)t->size) { whose = 0; return 0; }
            whose = t, first = k, n = (uint32_t)b / t->size;
        }
        return got + (k - first) * t->size + in;
    }
    return t->at + (size_t)k * t->size + in;
}
static uint32_t cur_fad = 45150;
/* DC_DISC_LOG: how long the reads took, and how the game waited meanwhile: once a second */
static void read_say(uint64_t us, uint32_t n)
{
    static uint64_t sum, bytes, from; static unsigned long count, v0, p0;
    extern unsigned long port_vsyncs, port_frames; extern volatile int von_idle, pnd_lists_open;
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    const uint64_t now = (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000;
    sum += us, bytes += n, count++;
    if (now - from < 1000000) return;
    fprintf(stderr, "reads: picture %lu: %lu reads, %llu KB, %llu ms; V-blanks %lu, pictures %lu, idle %d, lists open %d\n", port_frames, count, (unsigned long long)bytes >> 10, (unsigned long long)sum / 1000,
        port_vsyncs - v0, port_frames - p0, von_idle, pnd_lists_open);
    from = now, sum = bytes = 0, count = 0, v0 = port_vsyncs, p0 = port_frames;
}
static void read_bytes_(uint32_t fad, uint32_t off, uint32_t to, uint32_t n);
static void read_bytes(uint32_t fad, uint32_t off, uint32_t to, uint32_t n)
{
    if (!log_) { read_bytes_(fad, off, to, n); return; }
    struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a);
    read_bytes_(fad, off, to, n);
    clock_gettime(CLOCK_MONOTONIC, &b);
    read_say((uint64_t)((b.tv_sec - a.tv_sec) * 1000000 + (b.tv_nsec - a.tv_nsec) / 1000), n);
}
static void read_bytes_(uint32_t fad, uint32_t off, uint32_t to, uint32_t n)
{
#ifdef GAME_SUB_AT
    { extern void von_sub_gone(void) __attribute__((weak)); const uint32_t a = to & 0x1FFFFFFFu; if (von_sub_gone && a < GAME_SUB_END && a + n > GAME_SUB_AT) von_sub_gone(); }
#endif
    while (n) {
        const uint8_t *s = sector(fad + off / 2048);
        const uint32_t o = off % 2048, k = 2048 - o < n ? 2048 - o : n;
        if ((to & 0x1C000000u) == 0x0C000000u) { if (s) memcpy(P(to), s + o, k); else memset(P(to), 0, k); }
        to += k, off += k, n -= k;
    }
}

/* ---- CD audio ---- */
enum { CD_NONE, CD_PLAYING, CD_PAUSED, CD_ENDED };
static struct { int state, repeats, turns; uint32_t start, end; uint64_t pos; struct voice *v; } cd;       /* pos: samples from start */
static uint32_t cd_fad(void) { return cd.start + (uint32_t)(cd.pos / 588); }
static int cd_fetch(struct voice *v, int16_t *l, int16_t *r)
{
    (void)v;
    *l = *r = 0;
    if (cd.state != CD_PLAYING) return 1;
    const uint8_t *s = sector(cd_fad());
    if (s && !track[track_of(cd_fad())].data) memcpy(l, s + cd.pos % 588 * 4, 2), memcpy(r, s + cd.pos % 588 * 4 + 2, 2);
    return 1;
}
static void cd_advance(struct voice *v)
{
    static const float level[16] = { 0, .0078f, .0110f, .0156f, .0221f, .0312f, .0442f, .0625f, .0884f, .125f, .1768f, .25f, .3536f, .5f, .7071f, 1 };
    const uint32_t a = U32(0xA0702040u) & 0xFFFF, b = U32(0xA0702044u) & 0xFFFF, m = U32(0xA0702800u) & 15;
    v->volume = level[((a >> 8) & 15) > ((b >> 8) & 15) ? (a >> 8) & 15 : (b >> 8) & 15] * level[m];
    if (cd.state != CD_PLAYING) return;
    if (cd_fad() >= cd.end || ++cd.pos >= (uint64_t)(cd.end - cd.start) * 588) {
        if (cd.repeats == 15 || cd.turns < cd.repeats) cd.pos = 0, cd.turns++;
        else cd.state = CD_ENDED;
    }
}
static void cd_play(uint32_t start, uint32_t end, int repeats)
{
    sound_lock();
    if (!cd.v && (cd.v = sound_voice_alloc())) cd.v->rate = 44100, cd.v->fetch = cd_fetch, cd.v->advance = cd_advance, cd.v->volume = 0, cd.v->active = 1;
    cd.start = start, cd.end = end, cd.repeats = repeats, cd.turns = 0, cd.pos = 0, cd.state = CD_PLAYING;
    sound_unlock();
}
static void cd_set(int s) { sound_lock(); if (!(s == CD_PAUSED && cd.state != CD_PLAYING)) cd.state = s; sound_unlock(); }

/* ---- the drive's calls ---- */
enum { IDLE, BUSY, COMPLETE, CONTINUE };
static struct { int state, cmd; uint32_t id, next, p[4], res[4]; uint32_t fad, left, off, total; int ended; } gd = { .next = 1 };
static uint32_t mode[4] = { 0, 8192, 1024, 2048 };       /* the sectors' format */
static int drive = 1;                            /* 1 paused, 2 standby, 3 playing */
static void put(uint32_t a, uint32_t v) { if (a) U32(PORT_CANON(a)) = v; }
static uint32_t toc_word(int i, uint32_t fad) { return (uint32_t)(track[i].data ? 0x41 : 0x01) << 24 | fad; }
static void multi(uint32_t to, uint32_t n)
{
    if (n > gd.left) n = gd.left;
    read_bytes(gd.fad, gd.off, to, n);
    gd.off += n, gd.left -= n;
    gd.res[2] = gd.total - gd.left, gd.res[3] = gd.left ? 1 : 0;
    if (!gd.left) gd.state = COMPLETE;
}
static void run_command(void)
{
    const uint32_t *p = gd.p;
    if (log_) fprintf(stderr, "disc: command %d (%X %X %X %X)\n", gd.cmd, p[0], p[1], p[2], p[3]);
    int state = COMPLETE;
    switch (gd.cmd) {
    case 0x10: case 0x11:                        /* read sectors to memory: by the processor, by DMA */
        cd_set(CD_NONE), drive = 1;
        cur_fad = p[0] & 0xFFFFFF;
        read_bytes(cur_fad, 0, p[2], p[1] * 2048);
        gd.res[2] = p[1] * 2048;
        if (gd.cmd == 0x11) gd.ended = 1, hw_raise_later(14, 100);
        break;
    case 0x13: {                                 /* the table of contents of area p[0] to p[1] */
        const int from = p[0] ? 2 : 0, to = p[0] ? tracks : 2;
        for (int i = 0; i < 102; i++) put(p[1] + 4 * i, 0xFFFFFFFFu);
        for (int i = from; i < to; i++) put(p[1] + 4 * i, toc_word(i, track[i].fad));
        put(p[1] + 4 * 99, toc_word(from, (uint32_t)(from + 1) << 16));
        put(p[1] + 4 * 100, toc_word(to - 1, (uint32_t)to << 16));
        put(p[1] + 4 * 101, 0x41000000u | (p[0] ? LEADOUT : track[1].fad + track[1].sectors));
        break;
    }
    case 0x14: {                                 /* play tracks p[0] to p[1] */
        const int a = (int)p[0] - 1, b = (int)p[1] - 1;
        if (a < 0 || b < a || b >= tracks) { gd.res[0] = 5; state = -1; break; }
        cd_play(track[a].fad, track[b].fad + track[b].sectors, (int)p[2]), drive = 3;
        break;
    }
    case 0x15: cd_play(p[0] & 0xFFFFFF, p[1] & 0xFFFFFF, (int)p[2]), drive = 3; break;
    case 0x16: cd_set(CD_PAUSED), drive = 1; break;
    case 0x17: if (cd.state == CD_PAUSED) cd_set(CD_PLAYING); drive = 3; break;
    case 0x18: cd_set(CD_NONE), gd.left = 0; break;
    case 0x1B: sound_lock(); cd.start = p[0] & 0xFFFFFF, cd.pos = 0, cd.state = CD_PAUSED; sound_unlock(); drive = 1; break;
    case 0x1C: case 0x26: case 0x27:             /* read sectors, to be fetched in pieces */
        cd_set(CD_NONE);
        gd.fad = p[0] & 0xFFFFFF, gd.off = 0, gd.left = gd.total = p[1] * 2048;
        gd.res[2] = 0, gd.res[3] = 1;
        state = gd.left ? CONTINUE : COMPLETE;
        break;
    case 0x1E: put(p[0], 0), put(p[0] + 4, 0xB400), put(p[0] + 8, 0x19), put(p[0] + 12, 8), gd.res[2] = 10; break;
    case 0x1F: gd.res[2] = 10; break;
    case 0x21: cd_set(CD_NONE), drive = 2; break;
    case 0x22: {                                 /* the sub-code: where the audio is */
        const uint32_t at = cd.state == CD_PLAYING || cd.state == CD_PAUSED ? cd_fad() : cur_fad;
        const int t = track_of(at), k = p[0] == 0 ? 100 : p[0] == 2 ? 24 : 14;
        const uint32_t in = at - track[t].fad;
        static const uint8_t say[] = { 0x15, 0x11, 0x12, 0x13 };
        uint8_t s[100] = { 0, say[cd.state], 0, (uint8_t)k, track[t].data ? 0x41 : 0x01, (uint8_t)(t + 1), 1, (uint8_t)(in >> 16), (uint8_t)(in >> 8), (uint8_t)in,
                           0, (uint8_t)(at >> 16), (uint8_t)(at >> 8), (uint8_t)at };
        if (p[0] == 2) memset(s + 4, 0, 20), s[4] = 2;
        if (p[2]) memcpy(P(p[2]), s, p[1] < sizeof s ? p[1] : sizeof s);
        gd.res[2] = p[1];
        break;
    }
    case 0x24: {                                 /* the drive's state, the track, the place, the index */
        const uint32_t at = cd.state == CD_PLAYING || cd.state == CD_PAUSED ? cd_fad() : cur_fad;
        const int t = track_of(at);
        put(p[0], (uint32_t)cd.repeats << 8 | (cd.state == CD_ENDED ? 1 : drive == 2 ? 1 : (uint32_t)drive)), put(p[1], (uint32_t)t + 1);
        put(p[2], (track[t].data ? 0x14000000u : 0x10000000u) | at), put(p[3], 1), gd.res[2] = 10;
        break;
    }
    case 0x28: if (p[0]) memcpy(P(p[0]), "GDC Version 1.10 1999-03-31\2", 28); break;
    default: { static int said; if (said++ < 10) fprintf(stderr, PORT_NAME ": disc command %02X not known\n", gd.cmd); }
    }
    gd.state = state;
}
static int32_t drive_call(int32_t r4, int32_t r5, int32_t r6, int32_t r7)
{
    if (r6) return 0;                            /* the vectors' own set-up */
    switch (r7) {
    case 0:
        if (gd.state != IDLE) return 0;
        for (int i = 0; i < 4; i++) gd.p[i] = r5 ? U32(PORT_CANON((uint32_t)r5) + 4 * i) : 0, gd.res[i] = 0;
        gd.cmd = r4, gd.state = BUSY, gd.id = gd.next++;
        if (!gd.next || gd.next >> 31) gd.next = 1;
        return (int32_t)gd.id;
    case 1: {
        int s = gd.state;
        for (int i = 0; i < 4; i++) put(r5 ? (uint32_t)r5 + 4 * i : 0, gd.res[i]);
        if (s != IDLE && s != BUSY) {
            if ((uint32_t)r4 != gd.id) return IDLE;
            if (s != CONTINUE) gd.state = IDLE;
        }
        return s;
    }
    case 2: if (gd.state == BUSY) run_command(); return 0;
    case 3: gd.state = IDLE, gd.left = 0; return 0;
    case 4: put((uint32_t)r4, gd.state == BUSY || gd.state == CONTINUE ? 3 : cd.state == CD_PLAYING ? 3 : cd.state == CD_ENDED ? 1 : (uint32_t)drive), put((uint32_t)r4 + 4, 0x80); return 0;
    case 5:                                      /* the game's handler of the DMA's end: the interrupt is done with, and its callback's turn */
        hw_unraise(14);
        if (r4 && gd.ended) gd.ended = 0, interp_call((uint32_t)r4, r5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        return 0;
    case 11: { static int said; if (r4 && !said++) fprintf(stderr, PORT_NAME ": disc: a callback for reads by the processor: not done\n"); return 0; }
    case 6: case 12: {                           /* a piece of a read: by DMA, by the processor */
        const uint32_t to = U32(PORT_CANON((uint32_t)r5)), n = U32(PORT_CANON((uint32_t)r5) + 4);
        if (gd.state != CONTINUE || n > gd.left || !n) return -1;
        multi(to, n);
        if (r7 == 6) gd.ended = 1, hw_raise_later(14, 100);
        return 0;
    }
    case 7: case 13: put((uint32_t)r5, gd.left); return gd.state == CONTINUE ? 0 : 1;
    case 8: if ((uint32_t)r4 != gd.id || gd.state == IDLE) return -1; gd.left = 0, gd.state = COMPLETE; return 0;
    case 9: gd.state = IDLE, gd.left = 0; return 0;
    case 10: {                                   /* the sectors' format: asked or set */
        const uint32_t a = PORT_CANON((uint32_t)r4);
        for (int i = 1; i < 4; i++) if (U32(a) == 1) U32(a + 4 * i) = mode[i]; else mode[i] = U32(a + 4 * i);
        return 0;
    }
    default: return 0;
    }
}

#ifdef PORT_STATES                               /* save states (state.c): the drive; not the console's flash and not the memory card, which stay the player's as they are */
void st_do(void *p, uint32_t n);
int st_loading(void);
void dc_disc_state(void)
{
    st_do(&cur_fad, 4); st_do(&drive, sizeof drive); st_do(&gd, sizeof gd); st_do(mode, sizeof mode);
    sound_lock();
    int s = cd.state, rep = cd.repeats, turns = cd.turns; uint32_t from = cd.start, to = cd.end; uint64_t pos = cd.pos;
    sound_unlock();
    st_do(&s, 4); st_do(&rep, 4); st_do(&turns, 4); st_do(&from, 4); st_do(&to, 4); st_do(&pos, 8);
    if (st_loading() && s != CD_NONE) { cd_play(from, to, rep); sound_lock(); cd.turns = turns, cd.pos = pos, cd.state = s; sound_unlock(); }
}
#endif
/* ---- the ROM's other calls ---- */
#define FLASH 0x20000u
static uint8_t flash[FLASH];
static const uint32_t part[5][2] = { { 0x1A000, 0x2000 }, { 0x18000, 0x2000 }, { 0x1C000, 0x4000 }, { 0x10000, 0x8000 }, { 0, 0x10000 } };
static char flash_path[1200];
static void flash_start(void)
{
    /* the factory's part: area 1 (America), English, NTSC; the rest erased, so the settings are the library's own defaults */
    memset(flash, 0xFF, sizeof flash);
    memcpy(flash + 0x1A000, "00110Dreamcast  ", 16);
    memcpy(flash + 0x1A0A0, "00110Dreamcast  ", 16);
    snprintf(flash_path, sizeof flash_path, "%s/flash.bin", port_save_dir());
    FILE *f = fopen(flash_path, "rb");
    if (f) { if (fread(flash, 1, sizeof flash, f) != sizeof flash) fprintf(stderr, PORT_NAME ": %s is too short\n", flash_path); fclose(f); }
}
static int32_t flash_call(int32_t r4, int32_t r5, int32_t r6, int32_t r7)
{
    const uint32_t o = (uint32_t)r4, n = (uint32_t)r6;
    switch (r7) {
    case 0: if (o > 4) return -1; put((uint32_t)r5, part[o][0]), put((uint32_t)r5 + 4, part[o][1]); return 0;
    case 1: if (o >= FLASH || n > FLASH - o) return -1; memcpy(P(r5), flash + o, n); return 0;
    case 2: if (o >= FLASH || n > FLASH - o) return -1; for (uint32_t i = 0; i < n; i++) flash[o + i] &= P(r5)[i]; break;
    case 3: {
        int i = 0;
        while (i < 5 && !(o >= part[i][0] && o < part[i][0] + part[i][1])) i++;
        if (i == 5) return -1;
        memset(flash + part[i][0], 0xFF, part[i][1]);
        break;
    }
    default: return -1;
    }
    FILE *f = fopen(flash_path, "wb");
    if (f) fwrite(flash, 1, sizeof flash, f), fclose(f);
    return r7 == 2 ? r6 : 0;
}
int32_t port_entry_8c000f00(int r4, int r5, int r6, int r7)
{
    (void)r5; (void)r6;
    if (r7 == 0) return 0;                       /* the console's data to 0x8C000068: there since the start */
    if (r7 == 2) return r4 > 9 ? -1 : 704;       /* an icon */
    if (r7 == 3) return (int32_t)0x8C000068u;
    return -1;
}
int32_t port_entry_8c000f10(int r4, int r5, int r6, int r7) { (void)r4; (void)r5; (void)r6; (void)r7; return (int32_t)0x8C001000u; }  /* the font: 0x8C001000, zeros */
int32_t port_entry_8c000f20(int r4, int r5, int r6, int r7) { if (log_) fprintf(stderr, "flash: %X %X %X %d\n", r4, r5, r6, r7); return flash_call(r4, r5, r6, r7); }
int32_t port_entry_8c000f30(int r4, int r5, int r6, int r7)
{
    const int32_t v = drive_call(r4, r5, r6, r7);
    if (log_ > 1) fprintf(stderr, "drive: %d (%X, %X, %X) = %d\n", r7, r4, r5, r6, v);
    return v;
}
int32_t port_entry_8c000f40(int r4, int r5, int r6, int r7)
{
    (void)r5; (void)r6; (void)r7;
    if (r4 == 0) return 0xC0BEBC;
    if (r4 == 2 || r4 == 3) return 0;            /* the disc is right */
    fprintf(stderr, PORT_NAME ": the game left for the console's menu (%d)\n", r4);
    exit(0);
}

/* ---- the G1 bus's registers ---- */
int naomi_maple_read(uint32_t a, uint32_t *v);
int naomi_maple_write(uint32_t a, uint32_t v);
int naomi_mmio_read(uint32_t a, int size, uint32_t *v)
{
    (void)size;
    if (a >= 0xA05F6C00u && a < 0xA05F6D00u) return naomi_maple_read(a, v);
    if (a >= 0xA05F7000u && a < 0xA05F70A0u) { *v = a == 0xA05F7018u || a == 0xA05F709Cu ? 0x40 : 0; return 1; }   /* the drive, ready */
    if (a == 0xA05F7418u) { *v = 0; return 1; }
    return 0;
}
int naomi_mmio_write(uint32_t a, uint32_t v, int size)
{
    (void)size;
    if (a >= 0xA05F6C00u && a < 0xA05F6D00u) return naomi_maple_write(a, v);
    if (a >= 0xA05F7000u && a < 0xA05F70A0u) return 1;
    return 0;
}

/* ---- the start ---- */
const char *port_save_dir(void)
{
    static char d[1100];
    extern const char *port_vmu_dir;
    if (!*d) { snprintf(d, sizeof d, "%s", port_vmu_dir ? port_vmu_dir : "save"); mkdir(d, 0777); }
    return d;
}
void naomi_load_state(void)
{
    const char *e = getenv("DC_DISC_LOG");
    log_ = e ? atoi(e) : 0;
    open_disc();
    read_bytes(45150, 0, 0x8C008000u, 32768);
    if (memcmp(P(0x8C008000u), "SEGA SEGAKATANA", 15)) fail("not a Dreamcast game's disc", port_data_dir);
    char want[17] = "";
    for (int i = 0; i < 16; i++) want[i] = (char)P(0x8C008060u)[i];
    want[strcspn(want, " ")] = 0;
    /* the program in the disc's root folder (ISO 9660, on the high density area) */
    const uint8_t *v = sector(45166), *r;
    uint32_t dir, size, found = 0;
    if (!v || memcmp(v + 1, "CD001", 5)) fail("no file system on the disc", port_data_dir);
    memcpy(&dir, v + 158, 4), memcpy(&size, v + 166, 4);
    for (uint32_t s = 0; s < (size + 2047) / 2048 && !found; s++)
        if ((r = sector(dir + FAD + s)))
            for (uint32_t i = 0; i < 2048 && r[i]; i += r[i])
                if (r[i + 32] >= strlen(want) && !strncasecmp((const char *)r + i + 33, want, strlen(want))) {
                    uint32_t at, n;
                    memcpy(&at, r + i + 2, 4), memcpy(&n, r + i + 10, 4);
                    read_bytes(at + FAD, 0, PORT_IMAGE_BASE, n), found = n;
                    break;
                }
    if (!found) fail("the disc's program is not there", want);
    fprintf(stderr, PORT_NAME ": %.16s, %s, %u bytes\n", (const char *)P(0x8C008040u), want, found);
    flash_start();
    memcpy(P(0x8C000068u), "\x12\x34\x56\x78\x9A\xBC\xDE\xF0" "00110", 13);
    static const uint32_t vec[][2] = { { 0xB0, 0xF00 }, { 0xB4, 0xF10 }, { 0xB8, 0xF20 }, { 0xBC, 0xF30 }, { 0xC0, 0xF30 }, { 0xE0, 0xF40 } };
    for (unsigned i = 0; i < 6; i++) U32(0x8C000000u + vec[i][0]) = 0x8C000000u + vec[i][1];
    interp_set_start(0x8C00F400u, 0x700000F0u, 0x8C000000u, 0x00040001u, 0x8C00F400u);
    dc_maple_init();
}
/* at the program's end. DC_DUMP=FILE: RAM as it is then, and the processor's registers on the log */
void naomi_rom_report(void)
{
    extern unsigned interp_pc(void), interp_pr(void), interp_reg(int);
    const char *e = getenv("DC_DUMP");
    FILE *f = e ? fopen(e, "wb") : 0;
    if (!f) return;
    fwrite(P(0x8C000000u), 1, 16 << 20, f), fclose(f);
    fprintf(stderr, "dump: pc %08X pr %08X", interp_pc(), interp_pr());
    for (int i = 0; i < 16; i++) fprintf(stderr, " r%d %08X", i, interp_reg(i));
    fprintf(stderr, "\n");
}
void naomi_input_flush(void) {}
