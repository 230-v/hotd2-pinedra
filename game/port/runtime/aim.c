/* aim.c (2026-12-29): one aiming layer for light gun games: light guns, the mouse and an analog stick, for two players. Whatever the device, a player has a place on the
   game's own picture (0..640, 0..480), a trigger, a reload and Start; the port hands them to the game as its console's gun (Dreamcast: dc_maple.c dc_gun).
   Nothing here is one game's: a port calls aim_pad() for each player at each read of the controllers, aim_draw() at the end of each picture, and gives aim_out.
   - A gun: MiSTer's main program sends it as the player's left stick, -127..127 across what it was calibrated to (its own Lightgun Calibration), held at the edge when
     it looks off the screen: the outermost steps are "off the picture", as MiSTer's other cores take them (lightgun.sv). Then this layer's own calibration, five shots,
     kept for each player and picture shape in save/aim.cfg.
     Its trigger may come as the mouse's left button (a Sinden's does, as MiSTer's main program sends it): mouse_gun().
   - The mouse, the stick (no dead zone here: MiSTer's main program has the pad's) and the d-pad move the crosshair; it stays inside the picture.
   - The white border a Sinden gun's camera looks for, drawn into the picture's edge: the OSD's line "border". It changes nothing else.
   - Reload: a shot off the picture, or the button: the gun looks away, then the trigger, as MiSTer's cores do it.
   The places are the picture's, not the screen's, and the crosshair is drawn into the game's picture: both hold at any shape or size. What a gun sees is the screen's:
   it needs its calibration again when the picture's shape changes (the analog picture's width, the OSD's, is followed).
   Settings (environment, or name=value lines in save/aim.cfg): aim1, aim2 = auto, stick, gun, mouse; cross1, cross2 = auto (not for guns), on, off; aim_speed = 1..10;
   aim_pad = both, stick, dpad (what of a pad aims); aim_border = off, on.
   Calibration: from the OSD, or hold reload and Start for a second in a menu. AIM_TEST=FILE: lines "frame type payload(hex)" as the core's input ring has them */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include "port.h"
#include "aim.h"

enum { AUTO, STICK, GUN, MOUSE, PAD };                /* PAD: the console's own controller, where the port has one (aim_as_pad) */
#if defined(PORT_HOTD2) && defined(PORT_DC)
#define HAS_PAD 1
#else
#define HAS_PAD 0
#endif
extern unsigned long port_frames, port_vsyncs;
const char *port_save_dir(void);
void pvr_ta_write32(const uint32_t *w);
int pnd_vr2_events(uint32_t *pos, uint32_t (*ev)[2], int max) __attribute__((weak));   /* {type, payload} */
uint32_t pnd_vr2_option(void) __attribute__((weak));
uint64_t pnd_vr2_osd(int pulsed) __attribute__((weak));

typedef struct { float a[6]; int have, narrow; uint32_t shape; } cal;   /* x = a0 u + a1 v + a2, y = a3 u + a4 v + a5; u, v the gun's -1..1 */
static struct player {
    int want, now, cross;                        /* the setting; what is used; the crosshair: -1 auto */
    int sx, sy, seen;                            /* the stick or gun, as sent */
    float x, y; int off;
    int held;                                    /* the d-pad, for so many reads */
    int reload, was_reload, hold, out, rose, owe;
    cal c[8]; int n;
    unsigned long used;                          /* the game read this gun at that V-blank */
} P[2] = { { .cross = -1, .x = 320, .y = 240 }, { .cross = -1, .x = 320, .y = 240 } };
static int mouse_dx, mouse_dy, mouse_b, mouse_on, speed = 5, guns, ready, border;
enum { BOTH, ONLY_STICK, ONLY_DPAD }; static int padaim;      /* what of a pad aims */
static int calib = -1, step_, shots; static float cu[5], cv[5]; static float hit[8][2];
static const float T[5][2] = { {320, 240}, {64, 48}, {576, 48}, {576, 432}, {64, 432} };

void aim_used(int p) { P[p].used = port_vsyncs + 1; }
int aim_playing(int p) __attribute__((weak));      /* the port's, where the game itself says that this player can shoot now */
int aim_absent(int p) __attribute__((weak));        /* the port's: this player is not in the game: no crosshair */
int aim_film(void) __attribute__((weak));          /* the port's: a film runs, nothing to aim at (the crosshair alone goes by it) */
static int in_play(int p) { return aim_playing ? aim_playing(p) : P[p].used && port_vsyncs + 1 - P[p].used < 60; }      /* (20 before: at 15 pictures a second the crosshairs came and went) */

static uint32_t shape(void) { return pnd_vr2_option ? pnd_vr2_option() & 0x0003FF1Eu : 0; }       /* the mode, the position (pnd_vr2.c osd_follow) */
static int narrow(void) { const int w = pnd_vr2_option ? (int)(pnd_vr2_option() >> 20 & 31) : 0; return w > 20 ? 0 : w; }

static int word(const char *v, const char *const *w) { for (int i = 0; w[i]; i++) if (!strncmp(v, w[i], strlen(w[i]))) return i; return -1; }
static void set(const char *k, const char *v)
{
    static const char *const D[] = { "auto", "stick", "gun", "mouse", "pad", 0 }, *const C[] = { "off", "on", 0 }, *const A[] = { "both", "stick", "dpad", 0 };
    const int p = k[strlen(k) - 1] == '2';
    if (!strncmp(k, "aim_speed", 9)) { const int s = atoi(v); if (s >= 1 && s <= 10) speed = s; }
    else if (!strcmp(k, "aim_border")) border = word(v, C) == 1;
    else if (!strcmp(k, "aim_pad")) { const int a = word(v, A); if (a >= 0) padaim = a; }
    else if (!strcmp(k, "aim1") || !strcmp(k, "aim2")) { const int d = word(v, D); if (d >= 0) P[p].want = d; }
    else if (!strcmp(k, "cross1") || !strcmp(k, "cross2")) P[p].cross = word(v, C);
    else if (!strcmp(k, "cal1") || !strcmp(k, "cal2")) {
        cal c = { .have = 1 };
        if (P[p].n < 8 && sscanf(v, "%x %d %f %f %f %f %f %f", &c.shape, &c.narrow, &c.a[0], &c.a[1], &c.a[2], &c.a[3], &c.a[4], &c.a[5]) == 8) P[p].c[P[p].n++] = c;
    }
}
static void path(char *b, size_t n) { snprintf(b, n, "%s/aim.cfg", port_save_dir()); }
static void start(void)
{
    static const char *const K[] = { "aim1", "aim2", "cross1", "cross2", "aim_speed", "aim_border", "aim_pad", 0 };
    char b[1200], l[300], seen[8][64]; int known = 0;
    ready = 1;
    path(b, sizeof b);
    FILE *f = fopen(b, "r");
    while (f && fgets(l, sizeof l, f)) { char *e = strchr(l, '='); if (e) *e = 0, set(l, e + 1); }
    if (f) fclose(f);
    for (int i = 0; K[i]; i++) { const char *e = getenv(K[i]); if (e && *e) set(K[i], e); }
    /* the guns MiSTer's main program knows by their numbers (its input.cpp). A gun is several devices here (mouse, keyboard, joystick): those at one USB place are one */
    f = fopen("/proc/bus/input/devices", "r");
    while (f && fgets(l, sizeof l, f)) {
        static int is; unsigned v, d;
        if (l[0] == 'P' && is) {
            char *w = strstr(l, "Phys="); int i = 0; is = 0;
            if (w) w += 5, w[strcspn(w, "/\n")] = 0;
            if (w && *w) { while (i < known && strncmp(seen[i], w, sizeof seen[i] - 1)) i++; if (i < known) continue; if (known < 8) snprintf(seen[known++], sizeof seen[0], "%s", w); }
            guns++;
        }
        const char *a = strstr(l, "Vendor="), *q = strstr(l, "Product=");
        if (l[0] != 'I' || !a || !q || sscanf(a + 7, "%x", &v) != 1 || sscanf(q + 8, "%x", &d) != 1) continue;
        is = (v == 0x0B9A && (d == 0x016A || d == 0x0800)) || (v == 0x2341 && d >= 0x8042 && d <= 0x8049) || (v == 0xD209 && d == 0x1601) || (v == 0x0483 && d >= 0x5750 && d <= 0x5753)
             || (v == 0x1209 && d >= 1 && d <= 4) || ((v == 0x16C0 || v == 0x16D0) && (d == 0x0F01 || d == 0x0F02 || d == 0x0F38 || d == 0x0F39)) || v == 0x3673 || v == 0xF143;      /* (the last: OpenFIRE) */
    }
    if (f) fclose(f);
    fprintf(stderr, "aim: %d light guns found\n", guns);
}
static void save(void)
{
    static const char *const D[] = { "auto", "stick", "gun", "mouse", "pad" };
    char b[1200], t[1210];
    path(b, sizeof b); snprintf(t, sizeof t, "%s.new", b);
    FILE *f = fopen(t, "w");
    if (!f) return;
    for (int p = 0; p < 2; p++) {
        fprintf(f, "aim%d=%s\ncross%d=%s\n", p + 1, D[P[p].want], p + 1, P[p].cross < 0 ? "auto" : P[p].cross ? "on" : "off");
        for (int i = 0; i < P[p].n; i++) { const cal *c = &P[p].c[i]; fprintf(f, "cal%d=%x %d %f %f %f %f %f %f\n", p + 1, c->shape, c->narrow, c->a[0], c->a[1], c->a[2], c->a[3], c->a[4], c->a[5]); }
    }
    fprintf(f, "aim_speed=%d\naim_border=%s\naim_pad=%s\n", speed, border ? "on" : "off", padaim == ONLY_STICK ? "stick" : padaim == ONLY_DPAD ? "dpad" : "both");
    if (fclose(f) == 0) rename(t, b);
}

/* the game's lines in MiSTer's OSD (osd.txt, put there by its start script with Pinedra Collection's pinedra_osd.py; PND_OSD_MAP says where each one's bits are):
   crosshair1, crosshair2, aim1, aim2, aimspeed, calibrate1, calibrate2, padaim, border. They go before aim.cfg's, and may change while the game runs */
static int osd_line(const char *name, int *bit, int *bits)
{
    const char *m = getenv("PND_OSD_MAP");
    const size_t n = strlen(name);
    for (; m && *m; m = strchr(m, ','), m = m ? m + 1 : 0) if (!strncmp(m, name, n) && m[n] == ':') return sscanf(m + n, ":%d:%d", bit, bits) == 2 && *bit >= 0 && *bit < 64;
    return 0;
}
/* another line of a game's own (hotd/: chapter): its choice, 0 the first; -1 without the line */
int aim_osd(const char *name)
{
    int bit, bits;
    if (!pnd_vr2_osd || !osd_line(name, &bit, &bits) || bits < 1) return -1;
    return (int)(pnd_vr2_osd(0) >> bit & ((1u << bits) - 1));
}
/* a line that is an action: 1 once for each time it is chosen */
int aim_osd_pressed(const char *name)
{
    static struct { const char *name; int bit; uint64_t was; } a[8]; int i = 0, bits;
    if (!pnd_vr2_osd) return 0;
    for (; i < 8 && a[i].name && strcmp(a[i].name, name); i++) ;
    if (i == 8) return 0;
    const uint64_t now = pnd_vr2_osd(1);
    if (!a[i].name) { a[i].name = name, a[i].was = now; if (!osd_line(name, &a[i].bit, &bits)) a[i].bit = -1; }
    const int hit = a[i].bit >= 0 && (now ^ a[i].was) >> a[i].bit & 1; a[i].was = now;
    return hit;
}
/* the player has the console's own controller: chosen, or "auto" without a light gun; with the stick or the d-pad alone chosen it is this layer's (padaim) (AIM_TEST's made-up stick needs the layer) */
int aim_as_pad(int p)
{
    static int test = -1; if (test < 0) test = getenv("AIM_TEST") != 0;
    if (!ready) start();
    return HAS_PAD && padaim == BOTH && (P[p].want == PAD || (P[p].want == AUTO && guns <= p && !test));
}
static void osd(void)
{
    static const char *const N[] = { "crosshair1", "crosshair2", "aim1", "aim2", "aimspeed", "calibrate1", "calibrate2" };
    static int bit[7], bits[7], have = -1; static uint64_t was;
    if (!pnd_vr2_osd) return;
    const uint64_t now = pnd_vr2_osd(1), o = pnd_vr2_osd(0);
    if (have < 0) { have = 0; static const char *const E[] = { "cross1", "cross2", "aim1", "aim2", "aim_speed" };      /* (set for a test: that stays) */
        for (int i = 0; i < 7; i++) if (osd_line(N[i], &bit[i], &bits[i]) && !(i < 5 && getenv(E[i]))) have |= 1 << i;
        was = now; }
    for (int i = 0; i < 5; i++) if (have >> i & 1) {
        static const int S[4] = { 5, 3, 7, 10 };
        const int v = (int)(o >> bit[i] & ((1u << bits[i]) - 1));
        if (i < 2) P[i].cross = v == 1 ? 1 : v == 2 ? 0 : -1;
        else if (i < 4) P[i - 2].want = HAS_PAD && (v & 3) == STICK ? PAD : v & 3;
        else speed = S[v & 3];
    }
    if (!getenv("aim_border")) { const int v = aim_osd("border"); if (v >= 0) border = v == 1; }
    if (!getenv("aim_pad")) { const int v = aim_osd("padaim"); if (v >= 0) padaim = v > ONLY_DPAD ? BOTH : v; }
    for (int i = 5; i < 7; i++) if (have >> i & 1 && (now ^ was) >> bit[i] & 1 && calib < 0 && !aim_as_pad(i - 5)) calib = i - 5, step_ = -1;
    was = now;
}

static void event(unsigned type, uint32_t v)
{
    if (type == 2) {
        mouse_dx += (int)(v >> 8 & 0xFF) - (v & 0x10 ? 256 : 0), mouse_dy -= (int)(v >> 16 & 0xFF) - (v & 0x20 ? 256 : 0);
        mouse_b = v & 7, mouse_on = 1;
    } else if (type == 4 || (type == 6 && !(v >> 16 & 1))) {
        struct player *q = &P[type == 6];
        q->sx = (int8_t)v, q->sy = (int8_t)(v >> 8), q->seen = 1;
    }
}
static uint32_t test_on[2];                       /* AIM_TEST: types 15 and 14 are player 1 and 2's buttons (aim.h) */
static void events(void)
{
    static uint32_t pos = UINT32_MAX;
    uint32_t e[64][2];
    int n;
    while (pnd_vr2_events && (n = pnd_vr2_events(&pos, e, 64)) > 0) for (int i = 0; i < n; i++) event(e[i][0], e[i][1]);
    static FILE *t; static int tried; static unsigned long at; static unsigned type, v;
    if (!tried) { const char *f = getenv("AIM_TEST"); tried = 1; if (f) t = fopen(f, "r"); if (t && fscanf(t, "%lu %u %x", &at, &type, &v) != 3) fclose(t), t = 0; }
    while (t && port_frames >= at) { if (type >= 14) test_on[15 - type] = v; else event(type, v); if (fscanf(t, "%lu %u %x", &at, &type, &v) != 3) fclose(t), t = 0; }
}

/* five shots at known places: the best x = a u + b v + c and y = d u + e v + f (least squares) */
static int solve(const float *u, const float *v, cal *c)
{
    double m[3][5] = { { 0 } };
    for (int i = 0; i < 5; i++) {
        const double r[5] = { u[i], v[i], 1, T[i][0], T[i][1] };
        for (int j = 0; j < 3; j++) for (int k = 0; k < 5; k++) m[j][k] += r[j] * r[k];
    }
    for (int j = 0; j < 3; j++) {
        int b = j;
        for (int k = j + 1; k < 3; k++) if (fabs(m[k][j]) > fabs(m[b][j])) b = k;
        if (fabs(m[b][j]) < 1e-3) return 0;
        for (int k = 0; k < 5; k++) { const double t = m[j][k]; m[j][k] = m[b][k], m[b][k] = t; }
        for (int i = 0; i < 3; i++) if (i != j) { const double f = m[i][j] / m[j][j]; for (int k = j; k < 5; k++) m[i][k] -= f * m[j][k]; }
    }
    for (int j = 0; j < 3; j++) c->a[j] = (float)(m[j][3] / m[j][j]), c->a[3 + j] = (float)(m[j][4] / m[j][j]);
    /* a shot far from its mark: not to be trusted */
    for (int i = 0; i < 5; i++) if (fabsf(c->a[0] * u[i] + c->a[1] * v[i] + c->a[2] - T[i][0]) > 40 || fabsf(c->a[3] * u[i] + c->a[4] * v[i] + c->a[5] - T[i][1]) > 40) return 0;
    c->have = 1, c->shape = shape(), c->narrow = narrow();
    return 1;
}
static void from_gun(struct player *q)
{
    const float u = (float)q->sx / 127, v = (float)q->sy / 127;
    const cal *c = 0;
    for (int i = 0; i < q->n; i++) if (q->c[i].shape == shape()) c = &q->c[i];
    q->x = 320 + 320 * u, q->y = 240 + 240 * v;
    if (c) {
        q->x = c->a[0] * u + c->a[1] * v + c->a[2], q->y = c->a[3] * u + c->a[4] * v + c->a[5];
        q->x = 320 + (q->x - 320) * (float)(100 - c->narrow) / (float)(100 - narrow());      /* the picture narrower or wider since */
    }
    q->off = abs(q->sx) >= 126 || abs(q->sy) >= 126 || q->x < 0 || q->x >= 640 || q->y < 0 || q->y >= 480;
}
static void keep_in(struct player *q) { q->x = q->x < 1 ? 1 : q->x > 638 ? 638 : q->x, q->y = q->y < 1 ? 1 : q->y > 478 ? 478 : q->y, q->off = 0; }

static void calibration(int p, int trig, int again, int st)
{
    struct player *q = &P[p];
    static int was_t, was_a, was_s, wait;
    const int t = trig && !was_t, a = again && !was_a, s = st && !was_s;
    was_t = trig, was_a = again, was_s = st;
    if (step_ < 0) { step_ = 0, wait = 30, shots = 0; return; }
    if (wait > 0) { wait--; return; }
    if (step_ < 5) {
        if (a) { calib = -1; return; }                    /* leave, nothing changed */
        if (t && abs(q->sx) < 126 && abs(q->sy) < 126) {
            cu[step_] = (float)q->sx / 127, cv[step_] = (float)q->sy / 127;
            if (++step_ == 5) {
                cal c = { { 0 }, 0, 0, 0 };
                if (!solve(cu, cv, &c)) { step_ = 0, shots = -1; return; }
                int i = 0;
                while (i < q->n && q->c[i].shape != c.shape) i++;
                if (i == 8) i = 7;
                if (i == q->n) q->n++;
                q->c[i] = c, shots = 0;
            }
        }
        return;
    }
    from_gun(q);                                          /* the test screen: a mark for each shot */
    if (t && !q->off) hit[shots % 8][0] = q->x, hit[shots % 8][1] = q->y, shots++;
    if (a) step_ = 0, shots = 0;
    if (s) save(), calib = -1;
}

/* MiSTer's main program sends the buttons of most guns as the mouse's, all guns' together: they are player 1's gun's, or player 2's where player 1 aims with a pad. Not
   where a player has the mouse itself */
static int mouse_gun(int p) { return P[!p].want != MOUSE && (!p || P[0].want == STICK || P[0].want == PAD); }

/* a player's controller as read (buttons as Dreamcast's: aim.h); what the game gets instead */
void aim_pad(int p, int *there, uint32_t *on, int x, int y, int *l, int *r, struct aim_out *o)
{
    struct player *q = &P[p];
    if (!ready) start();
    if (!p) events(), osd();
    *on |= test_on[p];
    if (!q->seen) q->sx = x, q->sy = y;                   /* (no core: the PC's controller) */
    const int gun = q->want == GUN || (q->want == AUTO && guns > p);
    const int mouse = q->want == MOUSE || (q->want == AUTO && !p && mouse_on && P[1].want != MOUSE);
    q->now = gun ? GUN : q->want == MOUSE ? MOUSE : q->now == MOUSE && mouse ? MOUSE : STICK;
    float dx = 0, dy = 0;
    int trig = (*on & AIM_A) != 0 || *r > 100, again = (*on & (AIM_B | AIM_X)) != 0 || *l > 100, st = (*on & AIM_START) != 0;
    if (mouse) {
        dx = (float)mouse_dx, dy = (float)mouse_dy, mouse_dx = mouse_dy = 0;
        if (!gun && (dx != 0 || dy != 0 || mouse_b)) q->now = MOUSE;
        if (q->now == MOUSE) trig |= mouse_b & 1, again |= mouse_b >> 1 & 1, st |= mouse_b >> 2 & 1;
    }
    if (gun && mouse_gun(p)) trig |= mouse_b & 1, again |= mouse_b >> 1 & 1, st |= mouse_b >> 2 & 1;
    if (*there || gun || mouse) *there = 1;
    if (q->now == GUN) from_gun(q);
    else {
        const int far = padaim == ONLY_DPAD ? 0 : q->sx * q->sx + q->sy * q->sy, still = !mouse || (dx == 0 && dy == 0);
        if (far) {                                        /* the stick: from its very middle, slow there, for small corrections */
            const float d = sqrtf((float)far), k = (d > 127 ? 127 : d) / 127, s = (0.25f + 0.75f * k) * k * (float)speed * 2.4f;
            q->x += (float)q->sx / d * s, q->y += (float)q->sy / d * s;
            if (still && (far >= 24 * 24 || !mouse)) q->now = q->want == MOUSE ? MOUSE : STICK;      /* (a stick that rests a little off its middle does not take the mouse's place) */
        }
        /* the d-pad: a tap is a small step, held it gets faster. The OSD's "D-pad" takes a stick too, for an arcade stick that is one to MiSTer */
        int h = 0, w = 0;
        if (padaim != ONLY_STICK) h = !!(*on & AIM_RIGHT) - !!(*on & AIM_LEFT), w = !!(*on & AIM_DOWN) - !!(*on & AIM_UP);
        if (padaim == ONLY_DPAD) { if (!h) h = (q->sx > 48) - (q->sx < -48); if (!w) w = (q->sy > 48) - (q->sy < -48); }
        q->held = h || w ? q->held + 1 : 0;
        if (q->held) {
            const float s = (q->held > 20 ? 1 : 0.15f + 0.85f * (float)q->held / 20) * (float)speed * 1.6f * (h && w ? 0.7071f : 1);
            q->x += (float)h * s, q->y += (float)w * s;
            if (still) q->now = q->want == MOUSE ? MOUSE : STICK;
        }
        if (q->now == MOUSE) q->x += dx * (float)speed * 0.2f, q->y += dy * (float)speed * 0.2f;
        keep_in(q);
    }
    const int play = in_play(p), b = (*on & AIM_B) != 0;
    if (calib == p) { calibration(p, trig, again, st); *on = 0, *l = *r = 0; o->there = *there, o->x = o->y = -1, o->off = 1; q->was_reload = 1; return; }
    q->hold = q->now == GUN && !play && again && st ? q->hold + 1 : 0;
    if (q->hold) st = 0, again = 0, *on &= ~(uint32_t)(AIM_START | AIM_B | AIM_X);       /* (not for the game) */
    if (q->hold > 60 && calib < 0) calib = p, step_ = -1, q->hold = 0;
    if (play) {
        if (again && !q->was_reload && !q->reload) q->reload = 8;
        *on &= ~(uint32_t)(AIM_A | AIM_B | AIM_X | AIM_Y | AIM_START | AIM_PAD);
        o->off = q->off;
        if (q->reload) { q->reload--; o->off = 1; if (q->reload < 4) *on |= AIM_A; }      /* looks away, then the trigger */
        else if (trig || q->owe) *on |= AIM_A;
        if (b) *on |= AIM_B;                             /* (skips the films) */
        if (st) *on |= AIM_START;
    } else {                                              /* menus: the buttons as they are; the stick and the mouse's movement as the direction pad */
        static float mx[2], my[2]; static int press[2]; static uint32_t dir[2];
        q->reload = 0, o->off = q->off;
        if (trig) *on |= AIM_A;
        if (again) *on |= AIM_B;
        if (st) *on |= AIM_START;
        if (q->now == STICK) *on |= (q->sx < -64 ? AIM_LEFT : q->sx > 64 ? AIM_RIGHT : 0u) | (q->sy < -64 ? AIM_UP : q->sy > 64 ? AIM_DOWN : 0u);
        if (q->now == MOUSE) {
            mx[p] = mx[p] * 0.9f + dx, my[p] = my[p] * 0.9f + dy;
            if (!press[p] && (fabsf(mx[p]) > 40 || fabsf(my[p]) > 40)) {
                dir[p] = fabsf(mx[p]) > fabsf(my[p]) ? (mx[p] < 0 ? AIM_LEFT : AIM_RIGHT) : my[p] < 0 ? AIM_UP : AIM_DOWN;
                press[p] = 12, mx[p] = my[p] = 0;
            }
            if (press[p] && --press[p] > 7) *on |= dir[p];
        }
    }
    /* a game reads one gun a picture: of two triggers pulled at once one shot would be lost. Player 2's comes one picture later */
    q->owe = p && play && (*on & AIM_A) && !q->out && P[0].rose;
    if (q->owe) *on &= ~(uint32_t)AIM_A;
    q->rose = (*on & AIM_A) && !q->out, q->out = (*on & AIM_A) != 0;
    q->was_reload = again;
    *l = *r = 0;
    o->there = *there, o->x = (int)q->x, o->y = (int)q->y;
    static int say = -1; if (say < 0) say = getenv("AIM_LOG") ? atoi(getenv("AIM_LOG")) : 0;
    if (say && port_frames % (unsigned)say == 0 && play) fprintf(stderr, "aim: %lu: player %d %s at %d %d%s buttons %X\n", port_frames, p + 1, q->now == GUN ? "gun" : q->now == MOUSE ? "mouse" : "stick", o->x, o->y, o->off ? " off" : "", *on);
}

/* drawing: flat boxes in a translucent list of its own after the game's (as pnd_hud.c) */
static uint32_t bits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static void colour(uint32_t c)
{
    const uint32_t w[8] = { 5u << 29 | 2u << 24 | 1u << 23, 7u << 29 | 1u << 26, 4u << 29 | 5u << 26 | 2u << 22 | 1u << 20, 0, c, 0, 0, 0 };
    pvr_ta_write32(w);
}
static void box(float x0, float y0, float x1, float y1)
{
    const uint32_t z = bits(10000.0f), w[16] = { 7u << 29 | 1u << 28, bits(x0), bits(y0), z, bits(x1), bits(y0), z, bits(x1), bits(y1), z, bits(x0), bits(y1), 0, 0, 0, 0 };
    pvr_ta_write32(w), pvr_ta_write32(w + 8);
}
static void letters(float y, const char *t)              /* in the middle of the line; letters and 1 to 4, 5 x 7, columns from the left, bit 0 the top */
{
    static const uint8_t F[26][5] = { {126,17,17,17,126}, {127,73,73,73,54}, {62,65,65,65,34}, {127,65,65,34,28}, {127,73,73,73,65}, {127,9,9,9,1}, {62,65,73,73,122}, {127,8,8,8,127},
        {0,65,127,65,0}, {32,64,65,63,1}, {127,8,20,34,65}, {127,64,64,64,64}, {127,2,12,2,127}, {127,4,8,16,127}, {62,65,65,65,62}, {127,9,9,9,6}, {62,65,81,33,94}, {127,9,25,41,70},
        {70,73,73,73,49}, {1,1,127,1,1}, {63,64,64,64,63}, {31,32,64,32,31}, {63,64,56,64,63}, {99,20,8,20,99}, {7,8,112,8,7}, {97,81,73,69,67} },
        N[4][5] = { {0,66,127,64,0}, {98,81,73,73,70}, {34,65,73,73,54}, {24,20,18,127,16} },
        L[26][5] = { {32,84,84,84,120}, {127,72,68,68,56}, {56,68,68,68,32}, {56,68,68,72,127}, {56,84,84,84,24}, {8,126,9,1,2}, {24,164,164,164,124}, {127,8,4,4,120}, {0,68,125,64,0}, {64,128,132,125,0}, {127,16,40,68,0}, {0,65,127,64,0}, {124,4,24,4,120}, {124,8,4,4,120}, {56,68,68,68,56}, {252,36,36,36,24}, {24,36,36,36,252}, {124,8,4,4,8}, {72,84,84,84,32}, {4,63,68,64,32}, {60,64,64,32,124}, {28,32,64,32,28}, {60,64,48,64,60}, {68,40,16,40,68}, {28,160,160,160,124}, {68,100,84,76,68} };
    float x = 320 - (float)strlen(t) * 6;
    for (; *t; t++, x += 12) {
        const uint8_t *g = *t >= 'A' && *t <= 'Z' ? F[*t - 'A'] : *t >= '1' && *t <= '4' ? N[*t - '1'] : *t >= 'a' && *t <= 'z' ? L[*t - 'a'] : 0;
        for (int c = 0; g && c < 5; c++) for (int r = 0; r < 8; r++) if (g[c] >> r & 1) {
            const int from = r;
            while (r < 7 && g[c] >> (r + 1) & 1) r++;
            box(x + (float)c * 2, y + (float)from * 2, x + (float)c * 2 + 2, y + (float)r * 2 + 2);
        }
    }
}
static void cross(float x, float y, float s)
{
    box(x - 1, y - s, x + 1, y - s / 3), box(x - 1, y + s / 3, x + 1, y + s), box(x - s, y - 1, x - s / 3, y + 1), box(x + s / 3, y - 1, x + s, y + 1), box(x - 1, y - 1, x + 1, y + 1);
}
/* the OSD's line "reset" (any game's osd.txt): the program ends with 9 and its start script starts it again. RESET_AT=N: at picture N, for tests */
int dc_card_flush(void) __attribute__((weak)); void dc_card_lines(void) __attribute__((weak));      /* (dc_maple.c) */
static void reset_line(void)
{
    if (dc_card_lines) dc_card_lines();
    static int bit, bits, have = -1, region, clock; static uint64_t was; static unsigned long at;
    if (have < 0) {
        const char *e = getenv("RESET_AT"); region = pnd_vr2_osd ? aim_osd("region") : -1, clock = pnd_vr2_osd ? aim_osd("clock") : -1;      /* (a game that has the line reads it at its start only) */ at = e ? strtoul(e, 0, 10) : 0;
        have = pnd_vr2_osd && osd_line("reset", &bit, &bits);
        if (have) was = pnd_vr2_osd(1);
    }
    const uint64_t now = have ? pnd_vr2_osd(1) : 0;
    if ((have && (now ^ was) >> bit & 1) || (at && port_frames == at)) { fprintf(stderr, "reset: chosen in the OSD at picture %lu\n", port_frames); fflush(0); if (dc_card_flush) dc_card_flush(); _exit(9); }
    if (region >= 0 && aim_osd("region") != region) { fprintf(stderr, "reset: another region at picture %lu\n", port_frames); fflush(0); if (dc_card_flush) dc_card_flush(); _exit(9); }
    if (clock >= 0 && aim_osd("clock") != clock) {      /* the processor's clock, while the game goes on: the start script sees /tmp/pnd_clock and sets it */
        static const int mhz[4] = { 1000, 800, 1200, 1000 }; const int n = mhz[(clock = aim_osd("clock")) & 3]; FILE *f = fopen("/tmp/pnd_clock.new", "w");
        if (f) fprintf(f, "%d\n", n), fclose(f), rename("/tmp/pnd_clock.new", "/tmp/pnd_clock");
        fprintf(stderr, "clock: %d MHz chosen in the OSD at picture %lu\n", n, port_frames);
    }
    was = now;
}
#ifdef PORT_STATES
/* the OSD's lines "savestate" and "loadstate" (state.c). STATE_LINES=N:M: saved at picture N, loaded at M, for tests */
void state_line(int load), state_slot(int load, int slot); const char *state_say(void);
static void state_lines(void)
{
    static int bit[2], bits[2], have = -1; static uint64_t was; static unsigned long at[2];
    if (have < 0) {
        const char *e = getenv("STATE_LINES"); have = 0;
        if (e) sscanf(e, "%lu:%lu", &at[0], &at[1]);
        if (pnd_vr2_osd) { have = (osd_line("savestate", &bit[0], &bits[0]) ? 1 : 0) | (osd_line("loadstate", &bit[1], &bits[1]) ? 2 : 0); was = pnd_vr2_osd(1); }
    }
    const uint64_t now = have ? pnd_vr2_osd(1) : 0;
    for (int i = 0; i < 2; i++) if ((have >> i & 1 && (now ^ was) >> bit[i] & 1) || (at[i] && port_frames >= at[i])) at[i] = 0, state_line(i);
    was = now;
    /* the keyboard, as in MiSTer's other cores: F1 to F4 restore the slots 1 to 4, with Alt they save (the codes of a PS/2 keyboard's set 2) */
    extern int pnd_vr2_keys(uint32_t *pos, uint32_t *keys, int max) __attribute__((weak));
    static uint32_t pos; static int alt, first = 1; uint32_t k[32]; int n;
    while (pnd_vr2_keys && (n = pnd_vr2_keys(&pos, k, 32)) > 0) {
        for (int i = 0; i < n; i++) {
            const int code = k[i] & 0x1FF, down = k[i] >> 9 & 1;
            if ((code & 0xFF) == 0x11) alt = down;
            else if (down && !first) { const int slot = code == 0x05 ? 0 : code == 0x06 ? 1 : code == 0x04 ? 2 : code == 0x0C ? 3 : -1; if (slot >= 0) state_slot(!alt, slot); }
        }
        if (n < 32) break;
    }
    first = 0;                                   /* (what was pressed before the program started does not count) */
}
void aim_paused(void) { reset_line(); state_lines(); }      /* (state.c) while the game is paused */
#endif
void aim_draw(void)
{
    reset_line();
#ifdef PORT_STATES
    { extern void state_pause_look(void); state_pause_look(); }
    state_lines();
#endif
    static const uint32_t C[2] = { 0xFFFF3030u, 0xFF40A0FFu };
    int drew = 0;
    if (calib >= 0 && step_ >= 0) {
        drew = 1;
        colour(0xE0000000u), box(0, 0, 640, 480);
        colour(0xFFFFFFFFu);
        letters(300, calib ? "PLAYER 2 GUN CALIBRATION" : "PLAYER 1 GUN CALIBRATION");
        if (step_ < 5) letters(330, shots < 0 ? "THAT DID NOT FIT  ONCE MORE" : "SHOOT THE MIDDLE OF THE MARK"), letters(360, "RELOAD LEAVES");
        else letters(330, "TEST YOUR AIM"), letters(360, "START KEEPS IT  RELOAD DOES IT AGAIN");
        colour(C[calib]);
        if (step_ < 5) cross(T[step_][0], T[step_][1], 24);
        else for (int i = 0; i < shots && i < 8; i++) cross(hit[i][0], hit[i][1], 8);
    } else for (int p = 0; p < 2; p++) {
        const struct player *q = &P[p];
        if (!ready || aim_as_pad(p) || !in_play(p) || (aim_absent && aim_absent(p)) || (aim_film && aim_film()) || q->off || !(q->cross < 0 ? q->now != GUN : q->cross)) continue;
        drew = 1;
        colour(0xA0000000u), cross(q->x + 1, q->y + 1, 12), colour(C[p]), cross(q->x, q->y, 12);
    }
#ifdef PORT_STATES
    { const char *t = calib < 0 ? state_say() : 0; if (t) drew = 1, colour(0xFFFFFFFFu), letters(412, t); }     /* (another game's picture ends at line 448, and a television hides the last ones) */
#endif
    if (border) {                                         /* as Pinedra's Hornet and HyperNG64 cores have it: 16 at the sides and below, 8 above, where the scores are, and 4 black inside it */
        drew = 1;
        colour(0xFF000000u), box(16, 8, 624, 12), box(16, 460, 624, 464), box(16, 12, 20, 460), box(620, 12, 624, 460);
        colour(0xFFFFFFFFu), box(0, 0, 640, 8), box(0, 464, 640, 480), box(0, 8, 16, 464), box(624, 8, 640, 464);
    }
    if (drew) { static const uint32_t end[8]; pvr_ta_write32(end); }
}
