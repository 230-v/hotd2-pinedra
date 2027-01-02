/* aim_test.c: the aiming layer by itself, with made-up input as the core's ring has it: tests/aim_test.sh */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
FILE *test_open(const char *name, const char *mode);
#define fopen test_open
#include "aim.c"
#undef fopen
unsigned long port_frames, port_vsyncs; static uint32_t osd_word_lo; static uint64_t osd_word; static const char *devices = "";
static uint32_t ring[64][2]; static int nring; static uint32_t quads[64][16]; static int nq, half; static uint32_t colours[64], col;
const char *port_save_dir(void) { return "/nonexistent"; }
FILE *test_open(const char *n, const char *m) { return !strncmp(n, "/proc", 5) ? fmemopen((void *)devices, strlen(devices), m) : 0; }
int pnd_vr2_events(uint32_t *pos, uint32_t (*ev)[2], int max) { (void)pos; (void)max; int n = nring; memcpy(ev, ring, sizeof ring); nring = 0; return n; }
uint64_t pnd_vr2_osd(int pulsed) { return pulsed ? 0 : osd_word; }
uint32_t pnd_vr2_option(void) { return osd_word_lo; }
const char *state_say(void) { return 0; } void state_line(int l) { (void)l; } void state_slot(int l, int s) { (void)l; (void)s; } void state_pause_look(void) { }
int aim_playing(int p) { (void)p; return 1; } int aim_absent(int p) { return p; }
void pvr_ta_write32(const uint32_t *w)
{
    if (half) { memcpy(&quads[nq][8], w, 32); colours[nq++] = col; half = 0; }
    else if (w[0] >> 29 == 7) { memcpy(quads[nq], w, 32); half = 1; }
    else if (w[0] >> 29 == 5) col = w[4];
}
static void ev(uint32_t type, uint32_t v) { ring[nring][0] = type, ring[nring++][1] = v; }
static uint32_t lstick(int x, int y) { return (uint32_t)(uint8_t)x | (uint32_t)(uint8_t)y << 8; }
static uint32_t pad_(int p, uint32_t on, struct aim_out *o) { int there = 1, l = 0, r = 0; aim_pad(p, &there, &on, 0, 0, &l, &r, o); port_frames++; port_vsyncs++; return on; }
static void fresh(const char *dev)
{
    memset(P, 0, sizeof P); for (int i = 0; i < 2; i++) P[i].cross = -1, P[i].x = 320, P[i].y = 240;
    mouse_dx = mouse_dy = mouse_b = mouse_on = guns = ready = border = 0, padaim = BOTH, osd_word = 0, devices = dev, nring = 0;
}
/* the OSD's word: aim1 at 25, aim2 at 27, padaim at 29, border at 31 */
static void choose(int a1, int a2, int pad, int brd) { osd_word = (uint64_t)a1 << 25 | (uint64_t)a2 << 27 | (uint64_t)pad << 29 | (uint64_t)brd << 31; }
#define GUNDEV(v, d, at, n) "I: Bus=0003 Vendor=" v " Product=" d " Version=0111\nN: Name=\"" n "\"\nP: Phys=usb-ffb40000.usb-" at "\n\n"
static uint32_t pixel(int x, int y)
{
    uint32_t c = 0;
    for (int i = 0; i < nq; i++) { float a[4]; memcpy(a, &quads[i][1], 8); memcpy(&a[2], &quads[i][7], 8); if ((float)x + .5f >= a[0] && (float)x + .5f < a[2] && (float)y + .5f >= a[1] && (float)y + .5f < a[3]) c = colours[i]; }
    return c;
}
static void draw(void) { nq = half = 0; aim_draw(); }
#define CHECK(c) do { if (!(c)) { printf("FAILED line %d: %s\n", __LINE__, #c); bad++; } } while (0)
int main(void)
{
    struct aim_out o; int bad = 0; static const char NO[] = "I: Bus=0003 Vendor=045e Product=028e Version=0114\nN: Name=\"pad\"\nP: Phys=usb-1/input0\n";
    static const char ONE[] = GUNDEV("16c0", "0f38", "1.2/input0", "Sinden Mouse") GUNDEV("16c0", "0f38", "1.2/input1", "Sinden Keyboard") GUNDEV("16c0", "0f38", "1.2/input2", "Sinden Joystick");
    static const char TWO[] = GUNDEV("16c0", "0f38", "1.2/input0", "a") GUNDEV("16c0", "0f39", "1.3/input0", "b") GUNDEV("16c0", "0f39", "1.3/input1", "b");
    static const char OF[] = GUNDEV("f143", "0001", "1.2/input2", "k") GUNDEV("f143", "0001", "1.2/input2", "m") GUNDEV("f143", "0001", "1.2/input2", "j");
    setenv("PND_OSD_MAP", "aim1:25:2:4,aim2:27:2:4,padaim:29:2:3,border:31:1:2", 1);
    /* how many guns */
    fresh(NO), pad_(0, 0, &o); CHECK(guns == 0);
    fresh(ONE), pad_(0, 0, &o); CHECK(guns == 1); pad_(1, 0, &o); CHECK(P[0].now == GUN && P[1].now != GUN);
    fresh(TWO), pad_(0, 0, &o); CHECK(guns == 2);
    fresh(OF), pad_(0, 0, &o); CHECK(guns == 1);
    /* a gun: the place, the trigger as the mouse's button, reload, off the picture */
    fresh(ONE), ev(4, lstick(64, -64)), pad_(0, 0, &o); CHECK(abs(o.x - 481) < 2 && abs(o.y - 119) < 2 && !o.off);
    ev(2, 1); CHECK(pad_(0, 0, &o) & AIM_A); pad_(1, 0, &o); ev(2, 0); CHECK(!(pad_(0, 0, &o) & AIM_A));
    ev(2, 2); pad_(0, 0, &o); CHECK(o.off); ev(2, 0);
    for (int i = 0; i < 10; i++) pad_(0, 0, &o);
    ev(4, lstick(127, 0)), pad_(0, 0, &o); CHECK(o.off);
    /* player 1 on a pad, player 2 the gun; then a mouse that is player 2's: a gun does not get its buttons */
    fresh(ONE), choose(1, 2, 0, 0), ev(2, 1); CHECK(!(pad_(0, 0, &o) & AIM_A)); CHECK(pad_(1, 0, &o) & AIM_A);
    fresh(ONE), choose(0, 3, 0, 0), ev(2, 1); CHECK(!(pad_(0, 0, &o) & AIM_A)); CHECK(pad_(1, 0, &o) & AIM_A);
    /* the stick: any tilt moves, more tilt is faster, rest is rest */
    fresh(NO), pad_(0, 0, &o); CHECK(P[0].x == 320 && P[0].y == 240);
    float was = 0;
    for (int t = 1; t <= 127; t++) { fresh(NO), ev(4, lstick(t, 0)), pad_(0, 0, &o); const float d = P[0].x - 320; CHECK(d > was); was = d; }
    printf("stick: %.2f pixels a picture at full tilt\n", was);
    /* the d-pad: a small first step, faster when held, stays in the picture */
    fresh(NO), pad_(0, AIM_RIGHT, &o); const float first = P[0].x - 320; CHECK(first > 0 && first < 3);
    for (int i = 0; i < 400; i++) pad_(0, AIM_RIGHT | AIM_UP, &o);
    CHECK(P[0].x == 638 && P[0].y == 1 && !o.off);
    /* the OSD's choice */
    fresh(NO), choose(1, 1, 1, 0), pad_(0, AIM_RIGHT, &o); CHECK(P[0].x == 320); ev(4, lstick(40, 0)), pad_(0, 0, &o); CHECK(P[0].x > 320);
    fresh(NO), choose(1, 1, 2, 0), ev(4, lstick(40, 0)), pad_(0, 0, &o); CHECK(P[0].x == 320); pad_(0, AIM_LEFT, &o); CHECK(P[0].x < 320);
    fresh(NO), choose(1, 1, 2, 0), ev(4, lstick(127, 0)), pad_(0, 0, &o); CHECK(P[0].x > 320);
    /* the mouse, beside a stick that rests off its middle */
    fresh(NO), ev(4, lstick(2, 1)), ev(2, 10u << 8 | 1); CHECK(pad_(0, 0, &o) & AIM_A); CHECK(P[0].now == MOUSE && P[0].x > 320);
    ev(2, 1); CHECK(pad_(0, 0, &o) & AIM_A);
    /* the Dreamcast's own controller only where the whole pad aims */
    fresh(NO), pad_(0, 0, &o); CHECK(aim_as_pad(0) == HAS_PAD); choose(0, 0, 1, 0), pad_(0, 0, &o); CHECK(!aim_as_pad(0));
    /* the border: off at first, and nothing but the picture's edge */
    fresh(ONE), pad_(0, 0, &o), draw(); CHECK(nq == 0);
    ev(4, lstick(30, 30)), pad_(0, 0, &o); const int x0 = o.x, y0 = o.y;
    choose(0, 0, 0, 1), pad_(0, 0, &o), draw(); CHECK(o.x == x0 && o.y == y0 && nq == 8);
    for (int y = 0; y < 480; y++) for (int x = 0; x < 640; x++) {
        const uint32_t want = x < 16 || x >= 624 || y < 8 || y >= 464 ? 0xFFFFFFFFu : x < 20 || x >= 620 || y < 12 || y >= 460 ? 0xFF000000u : 0;
        if (pixel(x, y) != want) { printf("FAILED border at %d %d: %08X\n", x, y, pixel(x, y)); return 1; }
    }
    choose(0, 0, 0, 0), pad_(0, 0, &o), draw(); CHECK(nq == 0);
    puts(bad ? "aim_test: FAILED" : "aim_test: ok"); return bad != 0;
}
