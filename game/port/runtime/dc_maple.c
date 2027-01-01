/* dc_maple.c (2026-12-28): a Dreamcast's Maple bus: a controller on port A with a memory card (VMU) in its first socket, one on port B when there is a second player.
   A list of frames in RAM is answered when the game starts it (SB_MDST), or at the V-blank when it asked for that (SB_MDTSEL); a frame: see
   naomi_maple.c. Written from the bus's behaviour, with Flycast's maple_devs.cpp read as the description of what the devices answer.
   The card: a file of 128 KB, blocks as the card holds them (card_open); made and formatted when it is not there.
   DC_KEYS2=FRAME:BUTTONS(hex):FRAMES,...: player 2's buttons, for tests (and the second controller is there).
   VO_PLAY=N, VO_PLAY_KIND=d: from render N the same player as tools/flycast_prof.py's. DC_MAPLE_LOG=N: the first N frames. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "port.h"
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
extern unsigned long port_frames;
#define F_PAD 0x01000000u
#define F_CARD 0x02000000u
#define F_LCD 0x04000000u
#define F_CLOCK 0x08000000u
#define F_GUN 0x80000000u
/* a light gun in a port (2026-12-29; what it answers: Flycast's maple_lightgun): a controller with the trigger as A, and when the list has the gun's own
   frame (pattern 2) the place the beam was seen at, latched in SPG_TRIGGER_POS. At: pixels of the game's 640 x 480; not there: off the picture.
   The same place twice running is "off the picture" to the games, so it moves by one from time to time.
   DC_GUN=1 or 3 (both players): guns, held at DC_GUN_AT=X,Y (off: -1,-1), for tests */
static struct { int there, on, x, y; } gun[2];
void dc_gun(int port, int there, int on, int x, int y) { gun[port].there = there, gun[port].on = on, gun[port].x = x, gun[port].y = y; }
#ifdef PORT_HOTD2
/* the game turns the beam's place into its own (-320..319, 239..-240) by three points of its calibration (8C01E028: the counter at them in the player's record
   at 0C27B77C + 40 p, +22 x, +30 y, a fourth word taken off first; the points' own places at 0C05EA04, by the cable). Here the other way round,
   so that a shot lands where it is meant to, whatever calibration the game has. (US 1.001; another region's program: other addresses) */
#define HW(a) (*(const int16_t *)(uintptr_t)PORT_CANON(a))
static int gun_back(uint32_t c, uint32_t t, int s, int total)
{
    const int i = (s - HW(t + 2)) * (HW(t) - HW(t + 2)) > 0 ? 0 : 4;      /* the side of the middle point s is on */
    const int dt = HW(t + (uint32_t)i) - HW(t + 2), dc = HW(c + (uint32_t)i) - HW(c + 2);
    if (!dt || !dc) return -1;
    const float v = (float)(s - HW(t + 2)) * (float)dc / (float)dt;
    int raw = HW(c + 2) + (int)(v < 0 ? v - 0.5f : v + 0.5f) + HW(c + 6);
    if (total > 0) raw = (raw % total + total) % total;
    return raw;
}
/* (aim.c) whether the player can shoot now, as the game itself decides whether to read the gun (8C01DDA2): guns on, no film, the player's state 5 or 8 */
int aim_playing(int p)
{
    const uint32_t f = *(const uint32_t *)(uintptr_t)PORT_CANON(0x0C278698u);
    const int s = HW(0x0C27A5C8u + 0x130 * (uint32_t)p + 2);
    if (*(const uint32_t *)(uintptr_t)PORT_CANON(0x0C27B778u) != 1 || HW(0x0C2A04C0u) || (f & 0x34) || (s != 5 && s != 8)) return 0;
    return !(f & 8) || *(const int8_t *)(uintptr_t)PORT_CANON(0x0C2786D0u) != 4;
}
int aim_film(void) { return *(const int8_t *)(uintptr_t)PORT_CANON(0x0C2786D0u) == 4; }       /* a film ("HOLD YOUR FIRE!"): no crosshair */
static int gun_game(int port, int x, int y, uint32_t *v)
{
    const uint32_t c = 0x0C27B77Cu + 40 * (uint32_t)port, t = HW(0x0C2789DCu) == 1 ? 0x0C05EA14u : 0x0C05EA04u;
    const int h = gun_back(c + 22, t, x - 320, 0), l = gun_back(c + 30, t + 8, 240 - y, HW(0x0C27B81Cu) & 0x3FF);
    if (h < 0 || h > 0x3FF || l < 0 || l > 0x3FF) return 0;
    *v = (uint32_t)l << 16 | (uint32_t)h;
    return 1;
}
#endif
static void gun_look(int port)
{
    { extern void aim_used(int) __attribute__((weak)); if (aim_used) aim_used(port); }
    static unsigned flip;
    const uint32_t lines = REG(0xA05F80CCu) >> 16 & 0x3FF, half = REG(0xA05F80D0u) >> 4 & 1;
    uint32_t v = 0x3FFu << 16 | 0x3FFu;
    if (gun[port].on && gun[port].x >= 0 && gun[port].x < 640 && gun[port].y >= 0 && gun[port].y < 480) {
        v = ((((uint32_t)gun[port].y >> half) + lines) ^ (flip >> 1 & 1)) << 16 | (((uint32_t)gun[port].x + 286) ^ (flip & 1));
#ifdef PORT_HOTD2
        uint32_t g;
        if (gun_game(port, gun[port].x, gun[port].y, &g)) v = g ^ (flip & 1);
        static int say = -1; if (say < 0) say = getenv("AIM_LOG") != 0;
        if (say) fprintf(stderr, "shot: %lu: player %d at %d %d\n", port_frames, port + 1, gun[port].x, gun[port].y);
#endif
        flip++;
    } else if (getenv("AIM_LOG")) fprintf(stderr, "shot: %lu: player %d off the picture\n", port_frames, port + 1);
    REG(0xA05F80C4u) = v;
}
void hw_raise_later(int bit, unsigned us);
static uint8_t card[0x20000];
static char card_path[1200];
static long log_;
static struct { uint32_t on; int x, y, l, r, there; } pad[2];
static int fed, gone[2];                         /* the controllers have been read once; reads for which nothing is plugged in (another device after it) */
void dc_change(int port) { gone[port] = 45; }

static uint32_t keys2(void)
{
    uint32_t on = 0;
    for (const char *s = getenv("DC_KEYS2"); s && *s; s = strchr(s, ',') ? strchr(s, ',') + 1 : 0) {
        unsigned long at, n; unsigned b;
        if (sscanf(s, "%lu:%x:%lu", &at, &b, &n) == 3 && port_frames - at < n) on |= b;
    }
    return on;
}
void dc_pad(int port, int there, uint32_t on, int x, int y, int l, int r)
{
    static int second = -1;
    if (second < 0) second = getenv("DC_KEYS2") != 0;
    if (port && second) there = 1, on |= keys2();
#ifdef PORT_HOTD2
    /* the memory card's messages at every start (the game's own start-up module, prg1): Start is pressed for the player, so
       the save is made, or read, as ever. HOTD_CARD=1: the player presses it */
    if (!port) {
        extern const char *von_block_name(void);
        static int by_hand = -1, over; static unsigned long since;
        if (by_hand < 0) { const char *e = getenv("HOTD_CARD"); by_hand = e && atoi(e); }
        const char *b = von_block_name();
        /* only the first time: the same module has the Options, and Start pressed itself there again and again: Controller Configuration and
           Gun Calibration opened by themselves, for ever (2026-12-30) */
        if ((since && !(b[0] == 'p' && b[3] == '1')) || getenv("STATE_LOAD")) over = 1;
        if (!by_hand && !over && b[0] == 'p' && b[3] == '1') {
            if (!since) since = port_frames;
            const unsigned long at = port_frames - since;
            if (at >= 40 && at % 20 < 4) on |= 8;
        } else since = 0;
    }
#endif
    static long from = -1;
    if (from < 0) { const char *e = getenv("VO_PLAY"); from = e ? atol(e) : 0; }
    if (from && (long)port_frames >= from) {
        static struct { uint32_t rnd, held, t; int jx, jy; unsigned long last; } who[2] = { { .rnd = 12345 }, { .rnd = 54321 } };
#define rnd who[port].rnd
#define held who[port].held
#define t who[port].t
#define jx who[port].jx
#define jy who[port].jy
#define last who[port].last
        if (port_frames != last && port_frames % 12 == 0) {
            static const uint32_t dir[4] = { 16, 32, 64, 128 };
            rnd = rnd * 1103515245u + 12345u;
            const uint32_t q = rnd >> 8;
            held = q & 3 ? dir[(q >> 2) & 3] : 0;
            if (q & 16) held |= 4;
            if (!(q & 0x60)) held |= 0x400;
            if (!(q & 0x180)) held |= 0x200;
            if (!(q & 0x600)) held |= 2;
            t = (q >> 11) & 3, jx = (q & 0x6000) == 0 ? -128 : (q & 0x6000) == 0x2000 ? 127 : 0, jy = (q & 0x38000) == 0 ? -128 : 0;
        }
        last = port_frames;
        on = held, x = jx, y = jy, r = t & 1 ? 255 : 0, l = t & 2 ? 255 : 0;
        /* VON_WIN=1 (pnd_speed.c): nothing by chance outside a fight. The title and the menu: Start and A by turns; machine select: right n times
           for the n-th game, then A; versus and training (never meant): B, and on the menu one up after it; the ending: nothing */
        static int win = -1;
        if (win < 0) win = (getenv("VON_WIN") && atoi(getenv("VON_WIN"))) || getenv("VON_AI");
        if (win && !port) {
            extern const char *von_block_name(void);
            static char where; static unsigned long since; static int games, up;
            const char *b = von_block_name(), w = b[0] == 'Z' ? b[1] : 0;             /* O(PEN), C(HRSEL; ZCABLEVS: as versus), G(AME), V(S), T(RAINING), E(NDING) */
            if (w != where) { if (w == 'O' && (where == 'V' || where == 'T')) up = 1; if (w == 'G') games++; where = w, since = port_frames; }
            const unsigned long at = port_frames - since; const int now = at % 50 < 4;
            if (w != 'G') {
                on = 0, x = y = l = r = 0;
                if (w == 'O' && now) { if (up && at >= 50) { on = 16; if (at % 50 == 3) up = 0; } else on = at / 50 % 2 ? 4 : 8; }
                else if (w == 'C' && b[2] == 'H' && now && at >= 100) on = at < 100 + 50ul * (unsigned)(games % 2 + 2 * (games / 2 % 7)) ? (at / 50 % 2 && games % 2 && at < 200 ? 128 : 32) : 4;
                else if ((w == 'V' || w == 'T' || w == 'C') && now && b[2] != 'H') on = 2;
            }
        }
#undef rnd
#undef held
#undef t
#undef jx
#undef jy
#undef last
    }
    {                                            /* VON_AI=N: a player who looks (von_ai_dc.c), in the arcade mode's block */
        extern int von_ai_dc(unsigned long frame, uint32_t *on, int *l, int *r), von_block_is_game(void);
        if (!port && von_block_is_game() && von_ai_dc(port_frames, &on, &l, &r)) x = y = 0;
    }
    fed = 1; if (gone[port]) gone[port]--;
    __typeof__(pad[0]) p = { on, x, y, l > 255 ? 255 : l, r > 255 ? 255 : r, there };
    pad[port] = p;
    { static int k = -1, x = 320, y = 240;       /* (tests) */
      if (k < 0) { const char *e = getenv("DC_GUN"), *a = getenv("DC_GUN_AT"); k = e ? atoi(e) : 0; if (a && !strcmp(a, "walk")) x = -2; else if (a) sscanf(a, "%d,%d", &x, &y); }
      int gx = x, gy = y;
      if (x == -2) { static const short W[10][2] = { {320,240}, {2,2}, {637,2}, {2,477}, {637,477}, {160,120}, {480,360}, {56,48}, {584,432}, {-1,-1} }; const int i = (int)((port_frames + 50) / 100 % 10); gx = W[i][0], gy = W[i][1]; }
      if (k >> port & 1) dc_gun(port, 1, gx >= 0, gx, gy), pad[port].there = 1;
#ifdef PORT_HOTD2
      if (k > 0 && !port && port_frames % 100 == 0) {
          const uint8_t *g = (const uint8_t *)(uintptr_t)PORT_CANON(0x0C27B77Cu); const int16_t *w = (const int16_t *)g; const float *f = (const float *)g;
          fprintf(stderr, "gun: state %d %d flags %X; ", HW(0x0C27A5CAu), HW(0x0C27A6FAu), *(const uint32_t *)(uintptr_t)PORT_CANON(0x0C278698u)), fprintf(stderr, "gun: %lu: meant %d %d: guns on %u, in use %d; player 1 raw %d %d at %d %d (%.0f %.0f) on %d seen %d held %d; latch %08X\n", port_frames, gx - 320, 240 - gy, *(const uint32_t *)(uintptr_t)PORT_CANON(0x0C27B778u),
              *(const int8_t *)(uintptr_t)PORT_CANON(0x0C27A5C8u + 0x125u), w[0], w[1], w[2], w[3], f[2], f[3], w[8], w[9], w[10], REG(0xA05F80C4u));
      }
#endif
    }
}

static uint32_t swap32(uint32_t v) { return v >> 24 | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | v << 24; }
static void w16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8); }
static void format_card(void)
{
    uint8_t *root = card + 255 * 512, *fat = card + 254 * 512;
    memset(card, 0, sizeof card);
    memset(root, 0x55, 16);
    static const uint16_t info[] = { 255, 0, 255, 254, 1, 253, 13, 0, 200, 31, 0, 0 };
    for (unsigned i = 0; i < 12; i++) w16(root + 0x40 + 2 * i, info[i]);
    static const uint8_t when[8] = { 0x19, 0x99, 0x09, 0x09, 0, 0, 0, 3 };
    memcpy(root + 0x30, when, 8);
    for (int i = 0; i < 256; i++) w16(fat + 2 * i, i < 241 ? 0xFFFC : i == 241 || i >= 254 ? 0xFFFA : (unsigned)i - 1);
}
/* The card's file: written by a thread of its own, a moment after the game has finished saving (it writes a block in four parts; each part written by itself was four stops of the
   game), whole, beside the old one and then in its place: no half card, whenever the power goes. At once with "Save VMU" in the OSD and before the program ends (dc_card_flush).
   VMU_FILE: its place without ".bin" (the start script: saves/Dreamcast/NAME), VMU_SHARED: the card all games share, VMU_PICK: MiSTer's note of the file picked in the OSD
   (config/NAME.s0). The OSD's lines: vmu (this game's card, the shared one, the picked file), vmusave. Raw images of 128 KB, as a VMU holds them and its tools and Flycast read them */
#include <pthread.h>
#include <unistd.h>
#include <sys/stat.h>
static pthread_mutex_t card_mx = PTHREAD_MUTEX_INITIALIZER; static volatile unsigned card_seq, card_done; static volatile long card_when; static volatile int card_told;
int aim_osd(const char *) __attribute__((weak)), aim_osd_pressed(const char *) __attribute__((weak)); void osd_say(const char *) __attribute__((weak));
static long ms_(void) { struct timespec w; clock_gettime(CLOCK_MONOTONIC, &w); return w.tv_sec * 1000l + w.tv_nsec / 1000000; }
#ifdef PORT_HOTD2
/* "Unlock Everything" (the user, 2027-01-01): House of the Dead 2's own table, 0C279614 and as written at 680h in its file: at 5A9h twenty medals (training and boss mode, 0 to 5), at 5BDh the
   33 kinds of items in the car's trunk (0 to 99), at 5DEh the extras' bits. Set in memory every picture while the line is on; the card's file keeps the player's own (unlock_own), and they
   come back when the line goes off. Free play is then for the player to choose in the game's own options */
#define UN_AT 0x5A9u
#define UN_N  0x36u                              /* 5A9h to 5DEh */
static uint8_t un_own[UN_N]; static int un_on;
static uint8_t *un_live(void) { return (uint8_t *)(uintptr_t)PORT_CANON(0x0C279614u + UN_AT); }
static void un_full(uint8_t *t) { memset(t, 5, 20); memset(t + 20, 99, 33); t[53] |= 7; }
/* the game's file on a card: where its byte k lies (0: no such file) */
static uint8_t *un_file(uint8_t *c, unsigned k)
{
    for (unsigned e = 253 * 512; e > 240 * 512; e -= 512) for (unsigned i = 0; i < 512; i += 32) {
        const uint8_t *d = c + e + i;
        if (d[0] != 0x33 || memcmp(d + 4, "HOD2DC_", 7)) continue;
        unsigned b = d[2] | d[3] << 8;
        for (unsigned n = k / 512; n && b < 200; n--) b = c[254 * 512 + 2 * b] | c[254 * 512 + 2 * b + 1] << 8;
        return b < 200 ? c + b * 512 + k % 512 : 0;
    }
    return 0;
}
static void un_from_card(uint8_t *c)             /* the player's own, as the card has them; without a file a new player's: nothing but the first items */
{
    for (unsigned i = 0; i < UN_N; i++) { const uint8_t *p = un_file(c, 0x680 + UN_AT + i); un_own[i] = p ? *p : i == 23 || i == 27 || i == 36; }
}
static void un_to_card(uint8_t *c)               /* a copy on its way to the file: the player's own again, and the file's sum made new */
{
    uint8_t *h = un_file(c, 0x40); unsigned crc = 0;
    if (!h) return;
    for (unsigned i = 0; i < UN_N; i++) { uint8_t *p = un_file(c, 0x680 + UN_AT + i); if (p) *p = un_own[i]; }
    const unsigned size = 0x80 + 512 * h[0] + (h[8] | h[9] << 8);
    for (unsigned i = 0; i < size && i < 0xE00; i++) {
        const uint8_t *p = un_file(c, i); crc ^= (i == 0x46 || i == 0x47 || !p ? 0u : *p) << 8;
        for (int j = 0; j < 8; j++) crc = (crc & 0x8000 ? crc << 1 ^ 0x1021 : crc << 1) & 0xFFFF;
    }
    h[6] = (uint8_t)crc, h[7] = (uint8_t)(crc >> 8);
}
static void un_picture(void)
{
    static int asked = -1; extern unsigned long port_frames;
    if (asked < 0) asked = getenv("HOTD_UNLOCK") ? atoi(getenv("HOTD_UNLOCK")) : 0;
    static unsigned long until; if (!until) until = getenv("HOTD_UNLOCK_UNTIL") ? strtoul(getenv("HOTD_UNLOCK_UNTIL"), 0, 10) : ~0ul;      /* (a test: off again at that picture) */
    const int on = (asked && port_frames < until) || (aim_osd && aim_osd("unlock") > 0), was = un_on;
    if (on && !un_on) { pthread_mutex_lock(&card_mx); if (port_frames < 300 || getenv("STATE_LOAD")) un_from_card(card); else memcpy(un_own, un_live(), UN_N); un_on = 1; pthread_mutex_unlock(&card_mx); }
    if (!on && un_on) { pthread_mutex_lock(&card_mx); memcpy(un_live(), un_own, UN_N); un_to_card(card); un_on = 0; pthread_mutex_unlock(&card_mx); }
    if (on != was) { const uint8_t *t = un_live(); unsigned m = 0, n = 0; for (int i = 0; i < 20; i++) m += t[i]; for (int i = 20; i < 53; i++) n += t[i]; fprintf(stderr, "unlock: %s at picture %lu; medals %u, items %u, extras %02X in the game now\n", on ? "on" : "off", port_frames, m, n, t[53]); }
    if (on && port_frames > 120) un_full(un_live());
}
#endif
int dc_card_flush(void)                          /* 1: it is on the card; 0: it could not be written */
{
    static uint8_t copy[sizeof card]; char t[1300]; int ok = 1;
    pthread_mutex_lock(&card_mx);
    const unsigned n = card_seq;
    if (n != card_done) {
        memcpy(copy, card, sizeof copy);
#ifdef PORT_HOTD2
        if (un_on) un_to_card(copy);
#endif
        snprintf(t, sizeof t, "%s.new", card_path);
        FILE *f = fopen(t, "wb");
        ok = f && fwrite(copy, 1, sizeof copy, f) == sizeof copy && !fflush(f) && !fsync(fileno(f));
        if (f) ok = !fclose(f) && ok;
        ok = ok && !rename(t, card_path);
        if (ok) card_done = n; else { fprintf(stderr, PORT_NAME ": cannot write %s\n", card_path); unlink(t); card_when = ms_() + 5000; }
    }
    pthread_mutex_unlock(&card_mx);
    return ok;
}
static void *card_writer(void *x)
{
    (void)x;
    for (;; usleep(200000)) if (card_seq != card_done && ms_() - card_when > 1000) card_told = dc_card_flush() ? 1 : 2;
    return 0;
}
static void save_block(uint32_t at, uint32_t n) { (void)at, (void)n; card_when = ms_(); card_seq++; }
static int card_kind = -1;
static void card_open(int kind)                  /* 0 this game's, 1 the shared one, 2 the picked file */
{
    const char *own = getenv("VMU_FILE"), *all = getenv("VMU_SHARED"), *pick = getenv("VMU_PICK"); char q[1024] = ""; struct stat st;
    if (own && *own) snprintf(card_path, sizeof card_path, "%s.bin", own); else snprintf(card_path, sizeof card_path, "%s/vmu.bin", port_save_dir());
    if (kind == 1 && all && *all) snprintf(card_path, sizeof card_path, "%s.bin", all);
    if (kind == 2 && pick && *pick) {
        FILE *f = fopen(pick, "rb"); if (f) { const size_t n = fread(q, 1, sizeof q - 1, f); q[n] = 0, fclose(f); }
        char p[1100]; snprintf(p, sizeof p, "%s%s", q[0] == '/' ? "" : "/media/fat/", q);
        if (q[0] && !stat(p, &st) && st.st_size == (long)sizeof card) snprintf(card_path, sizeof card_path, "%s", p);
        else { fprintf(stderr, PORT_NAME ": no card of 128 KB picked (%s): this game's own\n", p); if (osd_say) osd_say(q[0] ? "NOT A VMU FILE" : "NO VMU FILE CHOSEN"); }
    }
    FILE *f = fopen(card_path, "rb"); const size_t n = f ? fread(card, 1, sizeof card, f) : 0; if (f) fclose(f);
    if (n != sizeof card) {
        if (f) { char old[1300]; snprintf(old, sizeof old, "%s.damaged", card_path); rename(card_path, old); }      /* (never written over: it may be of use to somebody) */
        format_card(), card_seq++, card_when = ms_();
    }
#ifdef PORT_HOTD2
    if (un_on) un_from_card(card);
#endif
    card_kind = kind; fprintf(stderr, PORT_NAME ": memory card %s\n", card_path);
}
/* once a picture (aim.c): the OSD's lines. Another card: the console sees it pulled out for a second, as by hand */
static int card_out;
void dc_card_lines(void)
{
    static time_t seen; static int tick; const char *pick = getenv("VMU_PICK"); struct stat st;
    if (card_told) { if (osd_say) osd_say(card_told == 1 ? "VMU SAVED" : "VMU NOT SAVED"); card_told = 0; }
    if (card_out) card_out--;
#ifdef PORT_HOTD2
    un_picture();
#endif
    if (!aim_osd || aim_osd("vmu") < 0) return;
    if (aim_osd_pressed && aim_osd_pressed("vmusave") && osd_say) osd_say(dc_card_flush() ? "VMU SAVED" : "VMU NOT SAVED");
    int k = aim_osd("vmu"), other = k != card_kind;
    if (k == 2 && pick && ++tick % 30 == 0 && !stat(pick, &st)) { if (seen && seen != st.st_mtime) other = 1; seen = st.st_mtime; }
    if (other && dc_card_flush()) { card_open(k); card_out = 60; }
}
void dc_maple_init(void)
{
    const char *e = getenv("DC_MAPLE_LOG"); pthread_t a;
    log_ = e ? atol(e) : 0;
    REG(0xA05F6CE8u) = 1;
    const int k = aim_osd ? aim_osd("vmu") : 0; card_open(k < 0 ? 0 : k);
    if (!pthread_create(&a, 0, card_writer, 0)) pthread_detach(a);
}

/* a device's own words: what it is */
static int describe(uint32_t *o, uint32_t f, uint32_t a, uint32_t b, uint32_t c, const char *name, unsigned idle, unsigned most)
{
    uint8_t *p = (uint8_t *)o;
    o[0] = f, o[1] = a, o[2] = b, o[3] = c;
    p[16] = 0xFF, p[17] = 0;
    memset(p + 18, ' ', 90), memcpy(p + 18, name, strlen(name));
    static const char by[] = "Produced By or Under License From SEGA ENTERPRISES,LTD.";
    memcpy(p + 48, by, sizeof by - 1);
    w16(p + 108, idle), w16(p + 110, most);
    return 28;
}
/* (North America's: the US games refuse a gun of another region, "PERIPHERAL AT PORT A IS NOT SUPPORTED IN NORTH AMERICA") */
static int describe_gun(uint32_t *o) { const int n = describe(o, F_GUN | F_PAD, 0, 0xFE000000u, 0, "Dreamcast Gun", 0x0069, 0x0120); ((uint8_t *)o)[16] = 1; return n; }
/* a frame in: the answer's words in out, its header first */
static int answer(int port, const uint32_t *in, uint32_t *out)
{
    const unsigned cmd = in[0] & 0xFF, to = in[0] >> 8 & 0xFF, from = in[0] >> 16 & 0xFF, unit = to & 0x3F;
    int n = 0, say = 7;                          /* 7 done, 5 what it is, 8 data; 0xFE no such function, 0xFD no such command */
    uint32_t *o = out + 1;
    if (!fed || gone[port]) { out[0] = 0xFFFFFFFFu; return 1; }      /* (asked before the first read the game took a gun for a pad, or not, by chance) */
    if (unit == 0x20 || unit == 0) {
        switch (cmd) {
        case 1: case 2: n = gun[port].there ? describe_gun(o) :
            describe(o, F_PAD, 0xFE060F00u, 0, 0, "Dreamcast Controller", 0x01AE, 0x01F4), say = cmd + 4; break;
        case 3: case 4: break;
        case 9: {
            uint8_t *p = (uint8_t *)(o + 1);
            uint32_t on = pad[port].on;
            if ((on & 0x30) == 0x30) on &= ~0x30u;
            if ((on & 0xC0) == 0xC0) on &= ~0xC0u;
            if (gun[port].there) { o[0] = F_PAD, w16(p, (~on & 0xFFFF) | 0xFF01), p[2] = p[3] = 0, p[4] = p[5] = p[6] = p[7] = 0x80, n = 3, say = 8; break; }
            o[0] = F_PAD, w16(p, (~on & 0xFFFF) | 0xF901), p[2] = (uint8_t)pad[port].r, p[3] = (uint8_t)pad[port].l;
            p[4] = (uint8_t)(pad[port].x + 128), p[5] = (uint8_t)(pad[port].y + 128), p[6] = p[7] = 0x80, n = 3, say = 8;
            break;
        }
        default: say = 0xFD;
        }
    } else if (unit == 1 && port == 0 && !card_out) {
        const uint32_t f = in[1], at = swap32(in[2]), block = at & 0xFF, phase = at >> 16 & 0xFF;
        switch (cmd) {
        case 1: case 2: n = describe(o, F_CARD | F_LCD | F_CLOCK, 0x403F7E7Eu, 0x00100500u, 0x00410F00u, "Visual Memory", 0x7C, 0x82), say = cmd + 4; break;
        case 3: case 4: break;
        case 10:
            o[0] = f, say = 8;
            if (f == F_CARD) memcpy(o + 1, card + 255 * 512 + 0x40, 24), n = 7;
            else if (f == F_LCD) o[1] = 0x02101F2Fu, n = 2;
            else say = 0xFE;
            break;
        case 11:
            o[0] = f, o[1] = in[2], say = 8;
            if (f == F_CARD) memcpy(o + 2, card + block * 512, 512), n = 130;
            else if (f == F_LCD) memset(o + 2, 0, 192), n = 50;
            else if (f == F_CLOCK) {
                time_t now = time(0);
                struct tm *t = localtime(&now);
                uint8_t *p = (uint8_t *)(o + 1);
                w16(p, (unsigned)t->tm_year + 1900), p[2] = (uint8_t)(t->tm_mon + 1), p[3] = (uint8_t)t->tm_mday, p[4] = (uint8_t)t->tm_hour, p[5] = (uint8_t)t->tm_min, p[6] = (uint8_t)t->tm_sec, p[7] = 0;
                n = 3;
            } else say = 0xFE;
            break;
        case 12:
            if (f == F_CARD) {
                const uint32_t len = ((in[0] >> 24) - 2) * 4, a = block * 512 + phase * 128;
                if ((in[0] >> 24) > 2 && a + len <= sizeof card) memcpy(card + a, in + 3, len), save_block(a, len);
            } else if (f != F_LCD && f != F_CLOCK) say = 0xFE;
            break;
        case 13: case 14: break;
        default: say = 0xFD;
        }
    } else { out[0] = 0xFFFFFFFFu; return 1; }
    if (say >= 0xFD) n = 0;
    out[0] = (uint32_t)say | from << 8 | (to | (unit == 0x20 || unit == 0 ? (port ? 0x20u : 0x21u) : 0)) << 16 | (uint32_t)n << 24;
    return n + 1;
}
static uint32_t *ram_at(uint32_t a) { return (a & 0x1C000000u) == 0x0C000000u ? (uint32_t *)(uintptr_t)PORT_CANON(a) : 0; }
static void run_list(void)
{
    uint32_t addr = REG(0xA05F6C04u) & 0x1FFFFFE0u;
    const int swap = REG(0xA05F6CE8u) == 0;
    for (int guard = 0; guard < 256; guard++) {
        uint32_t *e = ram_at(addr);
        if (!e) break;
        const uint32_t h = e[0], words = (h & 0xFF) + 1, port = h >> 16 & 3;
        if ((h >> 8 & 7) == 0) {
            static uint32_t in[260], out[260];
            uint32_t *to = ram_at(e[1] & 0x1FFFFFE0u);
            int n = 1;
            for (uint32_t i = 0; i < words; i++) in[i] = swap ? swap32(e[2 + i]) : e[2 + i];
            out[0] = 0xFFFFFFFFu;
            if (port == 0 || (port == 1 && pad[1].there)) n = answer((int)port, in, out);
            if (log_ > 0 && port < 2 && n > 1) log_--, fprintf(stderr, "maple: %08X %08X %08X -> %08X %08X %08X\n", in[0], words > 1 ? in[1] : 0, words > 2 ? in[2] : 0, out[0], n > 1 ? out[1] : 0, n > 2 ? out[2] : 0);
            for (int i = 0; to && i < n; i++) to[i] = swap ? swap32(out[i]) : out[i];
            addr += (2 + words) * 4;
        } else {
            if ((h >> 8 & 7) == 2 && port < 2 && gun[port].there) gun_look((int)port);
            addr += 4;
        }
        if (h >> 31) break;
    }
    hw_raise_later(12, 50);
}
/* the V-blank (hw.c): a list the game leaves to it */
void dc_maple_vblank(void) { if ((REG(0xA05F6C10u) & 1) && (REG(0xA05F6C14u) & 1) && REG(0xA05F6C04u)) run_list(); }
int naomi_maple_read(uint32_t a, uint32_t *v) { if (a != 0xA05F6C18u) return 0; *v = 0; return 1; }
int naomi_maple_write(uint32_t a, uint32_t v)
{
    if (a != 0xA05F6C18u) return 0;
    if ((v & 1) && (REG(0xA05F6C14u) & 1) && !(REG(0xA05F6C10u) & 1)) run_list();
    return 1;
}
