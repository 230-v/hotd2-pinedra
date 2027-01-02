/* platform.c: the host's window, controller and sound output (SDL3), standing in for the Dreamcast's video output,
   Maple bus and audio.

   - the frame: the PowerVR's render start (pvr.c) ends a frame. The renderer (render.c, draw.c) draws what the TA
     recorded, the window shows it and the controller is read. The game paces itself on the V-blank interrupts (hw.c).
   - the controller: SDL's gamepad API (XInput and other pads), or the keyboard, as a Dreamcast standard controller in
     port A (pdGetPeripheral).
   - sound: a thread that runs the AICA (aica.c) and the mixer (sound.c) in real time and feeds an SDL audio stream. */
#define _GNU_SOURCE
#include <SDL3/SDL.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include "aim.h"
#include <time.h>
#include <math.h>
#include <stdlib.h>
#ifdef __APPLE__                 /* macOS: its OpenGL header (the C tests run there, tests/c) */
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
#else
#include <GL/gl.h>
#endif

#include <pthread.h>
#include <sched.h>
#include "von_worker.h"
#include "port.h"
#include "game.h"
#if defined(PORT_NAOMI) || defined(PORT_DC)
#include "naomi.h"
#endif

int port_headless;
int port_fast;
static SDL_Window *window;
static SDL_GLContext gl;
static SDL_Gamepad *pad;
static SDL_AudioStream *audio;

/* the host's own float rules while host code runs (SDL, OpenGL, the mixer); the game's are restored after */
/* host code that the game's interrupts must not run inside (hw.c holds them until it leaves) */
extern volatile int port_host_depth;
void hw_deliver(void);

unsigned port_host_fp_enter(void)
{
    unsigned game = port_fp_get();
    port_host_depth++;
    port_fp_set(PORT_FP_HOST);
    return game;
}
void port_host_fp_leave(unsigned game)
{
    port_fp_set(game);
    if (--port_host_depth == 0)
        hw_deliver();
}

unsigned port_host_fp_enter(void);
void port_host_fp_leave(unsigned game);

/* --- the controller --------------------------------------------------------------------------------------------------- */

/* Katana's PDS_PERIPHERAL; the game reads support, on, r, l, x1 and y1 */
struct pds_peripheral {
    uint32_t id, support, on, off, press, release;
    uint16_t r, l;
    int16_t x1, y1, x2, y2;
    uint32_t name, extend, old, info;
};
static struct pds_peripheral peripheral[4];

/* the standard controller's buttons as Katana numbers them (on: set while held) */
static uint32_t port_keys_held(unsigned long frame);
#define PDD_DGT_TB (1u << 1)
#define PDD_DGT_TA (1u << 2)
#define PDD_DGT_ST (1u << 3)
#define PDD_DGT_KU (1u << 4)
#define PDD_DGT_KD (1u << 5)
#define PDD_DGT_KL (1u << 6)
#define PDD_DGT_KR (1u << 7)
#define PDD_DGT_TY (1u << 9)
#define PDD_DGT_TX (1u << 10)
#define PAD_SUPPORT 0x000F06FEu
#ifdef PORT_NAOMI
/* a cabinet's controls the pad has no button for, from --keys (C T V G K): above the pad's bits */
#define KEY_COIN (1u << 16)
#define KEY_TEST (1u << 17)
#define KEY_SERVICE (1u << 18)
#define KEY_ACCEL (1u << 19)
#define KEY_BRAKE (1u << 20)
#endif

/* (2026-12-27) both sticks' dead zone, for all that reads them below. A stick within DEAD of its middle (of 127;
   a DualSense at rest reads about 3, -6) is at 0 exactly. PORT_STICKS=LX,LY,RX,RY: these values in the sticks' place (a test) */
#if defined(PORT_HOTD2) || defined(PORT_HOTD2A)
#define DEAD 0                                  /* a crosshair: every tilt counts (MiSTer's main program has the pad's own dead zone) */
#else
#define DEAD 24
#endif
static void stick(SDL_Gamepad *g, int right, int *x, int *y)
{
    static int test = -1, t[4];
    if (test < 0) { const char *e = getenv("PORT_STICKS"); test = e && sscanf(e, "%d,%d,%d,%d", &t[0], &t[1], &t[2], &t[3]) == 4; }
    if (test) *x = t[2 * right], *y = t[2 * right + 1];
    else if (g) {
        *x = SDL_GetGamepadAxis(g, right ? SDL_GAMEPAD_AXIS_RIGHTX : SDL_GAMEPAD_AXIS_LEFTX) / 256;
        *y = SDL_GetGamepadAxis(g, right ? SDL_GAMEPAD_AXIS_RIGHTY : SDL_GAMEPAD_AXIS_LEFTY) / 256;
    } else *x = *y = 0;
    if (*x * *x + *y * *y < DEAD * DEAD) *x = *y = 0;
}
/* the game's sticks have four switches: one closes past 48 and opens again under 36, so that a stick held near the edge
   does not flutter */
static unsigned switches(int x, int y, unsigned was)
{
    unsigned v = 0;
    if (y < (was & VO_UP ? -36 : -48)) v |= VO_UP;
    if (y > (was & VO_DOWN ? 36 : 48)) v |= VO_DOWN;
    if (x < (was & VO_LEFT ? -36 : -48)) v |= VO_LEFT;
    if (x > (was & VO_RIGHT ? 36 : 48)) v |= VO_RIGHT;
    return v;
}
/* what the controller gave the game in this run: at the end of the log */
static unsigned long in_polls, in_moved, in_raw;
void port_input_report(void)
{
    fprintf(stderr, "input: %lu polls; a stick off its exact middle in %lu of them, a stick's switch closed in %lu\n", in_polls, in_raw, in_moved);
}
#ifdef PORT_DC
/* the Dreamcast version (2026-12-28): two players: the first two gamepads; with one of them, or none, the keyboard is the player after it. Buttons
   as on the console's controller, by their places; the shoulders do what the triggers do */
static uint32_t one_pad(SDL_Gamepad *g, int *x, int *y, int *l, int *r)
{
    static const struct { SDL_GamepadButton b; uint32_t dc; } map[] = {
        {SDL_GAMEPAD_BUTTON_SOUTH, PDD_DGT_TA}, {SDL_GAMEPAD_BUTTON_EAST, PDD_DGT_TB}, {SDL_GAMEPAD_BUTTON_WEST, PDD_DGT_TX}, {SDL_GAMEPAD_BUTTON_NORTH, PDD_DGT_TY},
        {SDL_GAMEPAD_BUTTON_START, PDD_DGT_ST}, {SDL_GAMEPAD_BUTTON_DPAD_UP, PDD_DGT_KU}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, PDD_DGT_KD},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, PDD_DGT_KL}, {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, PDD_DGT_KR} };
    uint32_t on = 0;
    for (unsigned i = 0; i < sizeof map / sizeof map[0]; i++) if (SDL_GetGamepadButton(g, map[i].b)) on |= map[i].dc;
    *l = SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) ? 255 : SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) / 128;
    *r = SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) ? 255 : SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) / 128;
    stick(g, 0, x, y);
    return on;
}
static void read_controller(void)
{
    extern void dc_pad(int port, int there, uint32_t on, int x, int y, int l, int r);
    extern unsigned long port_frames;
    static SDL_Gamepad *pads[2];
    static unsigned long looked;
    uint32_t on[2] = { 0, 0 };
    int x[2] = { 0, 0 }, y[2] = { 0, 0 }, l[2] = { 0, 0 }, r[2] = { 0, 0 }, n = 0;
    if ((!pads[0] || !pads[1]) && (!looked || port_frames - looked >= 60)) {
        int k = 0;
        SDL_JoystickID *ids = SDL_GetGamepads(&k);
        looked = port_frames + 1;
        for (int i = 0; ids && i < k; i++) {
            if (SDL_GetGamepadFromID(ids[i])) continue;          /* (has its place) */
            if (!pads[0]) pads[0] = SDL_OpenGamepad(ids[i]);
            else if (!pads[1]) pads[1] = SDL_OpenGamepad(ids[i]);
        }
        SDL_free(ids);
    }
    for (int i = 0; i < 2; i++) if (pads[i] && !SDL_GamepadConnected(pads[i])) SDL_CloseGamepad(pads[i]), pads[i] = 0, looked = 0;
    if (!pads[0] && pads[1]) pads[0] = pads[1], pads[1] = 0;
    for (; n < 2 && pads[n]; n++) on[n] = one_pad(pads[n], &x[n], &y[n], &l[n], &r[n]);
    pad = pads[0];
    if (n < 2) {                                 /* the keyboard: arrows move, J L turn, I K the centre weapon, Z X C V = A B X Y, A S the triggers, Enter Start */
        const bool *k = SDL_GetKeyboardState(0);
        static const struct { int k; uint32_t dc; } map[] = { {SDL_SCANCODE_UP, PDD_DGT_KU}, {SDL_SCANCODE_DOWN, PDD_DGT_KD}, {SDL_SCANCODE_LEFT, PDD_DGT_KL},
            {SDL_SCANCODE_RIGHT, PDD_DGT_KR}, {SDL_SCANCODE_Z, PDD_DGT_TA}, {SDL_SCANCODE_X, PDD_DGT_TB}, {SDL_SCANCODE_C, PDD_DGT_TX}, {SDL_SCANCODE_V, PDD_DGT_TY},
            {SDL_SCANCODE_RETURN, PDD_DGT_ST} };
        for (unsigned i = 0; i < sizeof map / sizeof map[0]; i++) if (k[map[i].k]) on[n] |= map[i].dc;
        x[n] = k[SDL_SCANCODE_J] ? -128 : k[SDL_SCANCODE_L] ? 127 : 0, y[n] = k[SDL_SCANCODE_I] ? -128 : k[SDL_SCANCODE_K] ? 127 : 0;
        l[n] = k[SDL_SCANCODE_A] ? 255 : 0, r[n] = k[SDL_SCANCODE_S] ? 255 : 0;
        /* beside a pad the keyboard is a second player only once one of its keys was pressed: it always was one, and the game then waited for that
           player in its controller menu, with no way out (2026-12-30) */
        static int used; used |= on[n] || x[n] || y[n] || l[n] || r[n];
        if (!n || used) n++;
    }
    { extern unsigned long port_keys_idle(void); on[0] |= port_keys_held(port_frames + port_keys_idle()); }
    int there[2] = { 1, n > 1 };
#ifdef PORT_HOTD2                                /* light guns, mouse and stick aim (aim.c): the game sees a gun for each player. AIM=0: the pads as they are */
    static int aims = -1;
    if (aims < 0) { const char *e = getenv("AIM"); aims = !e || atoi(e); }
    if (aims) for (int i = 0; i < 2; i++) {
        extern void dc_gun(int port, int there, int on, int x, int y);
        struct aim_out o = { 0, 0, 0, 1 };
#ifdef PORT_DC
        /* "Pad" in the OSD: the game sees a Dreamcast's controller, with its own aiming */
        extern int aim_as_pad(int p); extern void dc_change(int port);
        static int was[2] = { -1, -1 };
        const int raw = aim_as_pad(i);
        if (was[i] >= 0 && raw != was[i]) dc_change(i);
        was[i] = raw;
        if (raw) { int t = there[i], a = l[i], b = r[i]; uint32_t u = on[i]; aim_pad(i, &t, &u, x[i], y[i], &a, &b, &o); dc_gun(i, 0, 0, 0, 0); continue; }
#endif
        aim_pad(i, &there[i], &on[i], x[i], y[i], &l[i], &r[i], &o);
        dc_gun(i, o.there, !o.off, o.x, o.y);
        x[i] = y[i] = 0;
    }
#endif
    for (int i = 0; i < 2; i++) dc_pad(i, there[i], on[i], x[i], y[i], l[i], r[i]);
}
#else
static void read_controller(void)
{
    struct pds_peripheral *p = &peripheral[0];
    uint32_t on = 0;
    int x = 0, y = 0, l = 0, r = 0;
    if (!pad) {
        int n;
        SDL_JoystickID *ids = SDL_GetGamepads(&n);
        if (ids && n > 0)
            pad = SDL_OpenGamepad(ids[0]);
        SDL_free(ids);
    }
    if (pad) {
        static const struct { SDL_GamepadButton b; uint32_t dc; } map[] = {
            {SDL_GAMEPAD_BUTTON_SOUTH, PDD_DGT_TA}, {SDL_GAMEPAD_BUTTON_EAST, PDD_DGT_TB},
            {SDL_GAMEPAD_BUTTON_WEST, PDD_DGT_TX}, {SDL_GAMEPAD_BUTTON_NORTH, PDD_DGT_TY},
            {SDL_GAMEPAD_BUTTON_START, PDD_DGT_ST}, {SDL_GAMEPAD_BUTTON_DPAD_UP, PDD_DGT_KU},
            {SDL_GAMEPAD_BUTTON_DPAD_DOWN, PDD_DGT_KD}, {SDL_GAMEPAD_BUTTON_DPAD_LEFT, PDD_DGT_KL},
            {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, PDD_DGT_KR},
        };
        for (unsigned i = 0; i < sizeof map / sizeof map[0]; i++)
            if (SDL_GetGamepadButton(pad, map[i].b))
                on |= map[i].dc;
        l = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) / 128;
        r = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) / 128;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER))
            l = 255;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER))
            r = 255;
    }
    stick(pad, 0, &x, &y);
    /* the keyboard: arrows, Z X C V for A B X Y, Enter for Start, A and S for the triggers */
    const bool *k = SDL_GetKeyboardState(0);
    if (k[SDL_SCANCODE_UP]) on |= PDD_DGT_KU;
    if (k[SDL_SCANCODE_DOWN]) on |= PDD_DGT_KD;
    if (k[SDL_SCANCODE_LEFT]) on |= PDD_DGT_KL;
    if (k[SDL_SCANCODE_RIGHT]) on |= PDD_DGT_KR;
    if (k[SDL_SCANCODE_Z]) on |= PDD_DGT_TA;
    if (k[SDL_SCANCODE_X]) on |= PDD_DGT_TB;
    if (k[SDL_SCANCODE_C]) on |= PDD_DGT_TX;
    if (k[SDL_SCANCODE_V]) on |= PDD_DGT_TY;
    if (k[SDL_SCANCODE_RETURN]) on |= PDD_DGT_ST;
    if (k[SDL_SCANCODE_A]) l = 255;
    if (k[SDL_SCANCODE_S]) r = 255;
    { extern unsigned long port_frames; on |= port_keys_held(port_frames); }
#ifndef PORT_HOTD2A                              /* (aim.c has the d-pad itself) */
    if (x == 0 && y == 0) {                      /* (the stick in its dead zone: the d-pad) */
        if (on & PDD_DGT_KL) x = -128;
        if (on & PDD_DGT_KR) x = 127;
        if (on & PDD_DGT_KU) y = -128;
        if (on & PDD_DGT_KD) y = 127;
    }
#endif
    /* --press N: Start held for 10 frames from frame N (A from N + 120, Start again from N + 900 for the pause menu, then down), to test the input path unattended */
    extern unsigned long port_press_frame, port_frames;
    if (port_press_frame) {
        if (port_frames >= port_press_frame && port_frames < port_press_frame + 10)
            on |= PDD_DGT_ST;
        if (port_frames >= port_press_frame + 120 && port_frames < port_press_frame + 130)
            on |= PDD_DGT_TA;
        if (port_frames >= port_press_frame + 900 && port_frames < port_press_frame + 910) /* Start in the fight: the pause menu */
            on |= PDD_DGT_ST;
        if (port_frames >= port_press_frame + 1000 && port_frames < port_press_frame + 1010)
            on |= PDD_DGT_KD;
    }
    x = x < -128 ? -128 : x > 127 ? 127 : x;
    y = y < -128 ? -128 : y > 127 ? 127 : y;
    p->id = 1;                 /* the device type, nonzero while connected: padUnplugCheck pauses the match when it reads 0 */
    p->support = PAD_SUPPORT;
    p->press = on & ~p->on;
    p->release = p->on & ~on;
    p->on = on;
    p->off = ~on;
    p->x1 = (int16_t)x;
    p->y1 = (int16_t)y;
    p->l = (uint16_t)(l > 255 ? 255 : l);
    p->r = (uint16_t)(r > 255 ? 255 : r);
#ifdef PORT_NAOMI
    /* the cabinet's controls from the same pad (naomi_maple.c): the stick or the d-pad's left and right the wheel, the
       right trigger the accelerator, the left the brake, A the drive gear, B the reverse gear, Start; X a coin, Y the
       service switch, up and down together the test switch. The keyboard as above, with 5 a coin, 9 service, F2 test */
    {
        unsigned b = 0;
        if (k[SDL_SCANCODE_5]) on |= KEY_COIN;
        if (k[SDL_SCANCODE_9]) on |= KEY_SERVICE;
        if (k[SDL_SCANCODE_F2]) on |= KEY_TEST;
        if (on & PDD_DGT_ST) b |= NAOMI_IN_START;
        if (on & PDD_DGT_TA) b |= NAOMI_IN_GEAR_DRIVE;
        if (on & PDD_DGT_TB) b |= NAOMI_IN_GEAR_REVERSE;
        if (on & (PDD_DGT_TX | KEY_COIN)) b |= NAOMI_IN_COIN;
        if (on & (PDD_DGT_TY | KEY_SERVICE)) b |= NAOMI_IN_SERVICE;
        if ((on & KEY_TEST) || (on & (PDD_DGT_KU | PDD_DGT_KD)) == (PDD_DGT_KU | PDD_DGT_KD)) b |= NAOMI_IN_TEST;
        /* the twin sticks: left stick or d-pad, right stick (keys I J K L), the triggers the weapons, the shoulders (keys
           Q W) the turbo buttons */
        unsigned v1 = 0, v2 = 0;
        int x2 = 0, y2 = 0;
        static unsigned was1, was2;
        v1 = was1 = switches(x, y, was1);
        stick(pad, 1, &x2, &y2);
        v2 = was2 = switches(x2, y2, was2);
        in_polls++, in_moved += (v1 | v2) != 0;
        if (pad) in_raw += SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX) || SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY) || SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX) || SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY);
        if (pad) {
            if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 8192) v1 |= VO_TRIGGER;
            if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 8192) v2 |= VO_TRIGGER;
            if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)) v1 |= VO_TURBO;
            if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) v2 |= VO_TURBO;
        }
        if (k[SDL_SCANCODE_I]) v2 |= VO_UP;
        if (k[SDL_SCANCODE_K]) v2 |= VO_DOWN;
        if (k[SDL_SCANCODE_J]) v2 |= VO_LEFT;
        if (k[SDL_SCANCODE_L]) v2 |= VO_RIGHT;
        if (k[SDL_SCANCODE_A] || (on & PDD_DGT_TA)) v1 |= VO_TRIGGER;
        if (k[SDL_SCANCODE_S] || (on & PDD_DGT_TB)) v2 |= VO_TRIGGER;
        if (k[SDL_SCANCODE_Q]) v1 |= VO_TURBO;
        if (k[SDL_SCANCODE_W]) v2 |= VO_TURBO;
#ifdef PORT_HOTD2A
        /* two guns: the aiming layer (aim.c: pad, mouse, light gun) for each player; the trigger is the first button, the second is on while the gun looks away from the screen */
        {
            extern void naomi_gun(int player, int x, int y, int off);
            unsigned v[2] = { 0, 0 };
            b &= NAOMI_IN_SERVICE | NAOMI_IN_TEST | NAOMI_IN_COIN;
            if (!(on & KEY_COIN)) b &= ~NAOMI_IN_COIN;
            if (on & PDD_DGT_TY) b = (b & ~NAOMI_IN_SERVICE) | NAOMI_IN_COIN;      /* Y a coin (X and B reload) */
            /* player 2: the second gamepad, with its own coin button */
            static SDL_Gamepad *second; static unsigned long looked; static const SDL_GamepadButton B2[] = { SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST,
                SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT };
            static const uint32_t A2[] = { AIM_A, AIM_B, AIM_X, AIM_START, AIM_UP, AIM_DOWN, AIM_LEFT, AIM_RIGHT };
            uint32_t on2 = 0; int l2 = 0, r2 = 0;
            if (second && !SDL_GamepadConnected(second)) SDL_CloseGamepad(second), second = 0;
            if (!second && (!looked || port_frames - looked >= 60)) {
                int n = 0; SDL_JoystickID *ids = SDL_GetGamepads(&n); looked = port_frames + 1;
                for (int i = 0; ids && i < n && !second; i++) if (!SDL_GetGamepadFromID(ids[i])) second = SDL_OpenGamepad(ids[i]);
                SDL_free(ids);
            }
            if (second) {
                for (unsigned i = 0; i < sizeof B2 / sizeof B2[0]; i++) if (SDL_GetGamepadButton(second, B2[i])) on2 |= A2[i];
                if (SDL_GetGamepadButton(second, SDL_GAMEPAD_BUTTON_NORTH)) b |= NAOMI_IN_COIN;
                l2 = SDL_GetGamepadButton(second, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) ? 255 : SDL_GetGamepadAxis(second, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) / 128;
                r2 = SDL_GetGamepadButton(second, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) ? 255 : SDL_GetGamepadAxis(second, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) / 128;
                stick(second, 0, &x2, &y2);
            }
            for (int i = 0; i < 2; i++) {
                uint32_t held = i ? on2 : on & 0xFFFFu;
                int there = !i || second, lt = i ? l2 : l, rt = i ? r2 : r;
                struct aim_out o;
                aim_pad(i, &there, &held, i ? x2 : x, i ? y2 : y, &lt, &rt, &o);
                naomi_gun(i, o.x, o.y, o.off);
                if (held & AIM_START) v[i] |= 0x8000u;
                if (held & AIM_A) v[i] |= 0x0200u | (o.off ? 0x0100u : 0);
            }
            v1 = v[0], v2 = v[1];
        }
#endif
        naomi_inputs((int)v1, (int)v2, 0, b);
    }
#endif
}
#endif

/* pdGetPeripheral(port): pdGetPeripheral. Port A (0) holds the controller; the others are empty */
struct pds_peripheral *pdGetPeripheral(uint32_t port) __asm__("pdGetPeripheral");
/* PDS_PERIPHERALINFO: the device's function bits first (1 controller, 0x100 vibration), its product name at +0x14 */
struct pds_peripheral_info {
    uint32_t type, reserved[3];
    uint8_t is_root, area_code, connector_dir[2];
    char product_name[32];
    char license[64];
    uint16_t stdby_pow, max_pow;
};
struct pds_peripheral_info *pd_get_peripheral_info(uint32_t port) __asm__("pdGetPeripheralInfo");
struct pds_peripheral *pdGetPeripheral(uint32_t port)
{
    struct pds_peripheral *p = &peripheral[(port / 6) & 3];
    /* .info points at the device's record (PDS_PERIPHERALINFO): its function bits say what the device has (0x100: vibration) */
    struct pds_peripheral_info *info = pd_get_peripheral_info(((port / 6) & 3) * 6);
    p->info = (uint32_t)(uintptr_t)info;
    /* .name points at the device's product name, in the same record */
    p->name = (uint32_t)(uintptr_t)info->product_name;
    if (p == &peripheral[0]) {
        p->id = 1;
        p->support = PAD_SUPPORT;
    }
    return p;
}

/* the rest of Katana's peripheral API (pd*) as the game uses it. The Maple bus's driver (mpdrv_*, kd*) has no C; the
   controller is read once a frame (port_frame_end) */
#define NOOP(sym, fn)                                                                                                  \
    int32_t fn(void) __asm__(sym);                                                                                     \
    int32_t fn(void) { return 0; }
NOOP("pdInitPeripheral", pd_init_peripheral)
NOOP("pdExecPeripheralServer", pd_exec_server)
NOOP("pdExitPeripheral", pd_exit_peripheral)
NOOP("pdVmsLcdWrite1", pd_vms_lcd_write)          /* the memory card's screen */
NOOP("pdTmrAlarm", pd_tmr_alarm)                  /* the memory card's beeper */

static struct pds_peripheral_info peripheral_info[24];

static int rumble_ok(uint32_t h);

/* pdGetPeripheralInfo(port): port * 6 + socket; A0 the controller, A2 its vibration pack when the host pad rumbles */
struct pds_peripheral_info *pd_get_peripheral_info(uint32_t port) __asm__("pdGetPeripheralInfo");
struct pds_peripheral_info *pd_get_peripheral_info(uint32_t port)
{
    struct pds_peripheral_info *i = &peripheral_info[port % 24];
    memset(i, 0, sizeof *i);
    if (port == 0) {
        i->type = 1;
        i->is_root = 1;
        snprintf(i->product_name, sizeof i->product_name, "Dreamcast Controller");
    } else if (port == 1) {               /* A1: the memory card (vmu.c): storage, screen, timer */
        i->type = 0x0E;
        snprintf(i->product_name, sizeof i->product_name, "Visual Memory");
    } else if (rumble_ok(port)) {
        i->type = 0x100;
        snprintf(i->product_name, sizeof i->product_name, "Puru Puru Pack");
    }
    return i;
}

/* pdVibMxStart(port, pattern) / pdVibMxStop(port): the pattern's first byte holds the power (0-7 in its low bits) */
int32_t pd_vib_start(uint32_t h, uint32_t param) __asm__("pdVibMxStart");
int32_t pd_vib_start(uint32_t h, uint32_t param)
{
    if (!rumble_ok(h) || !param)
        return 0;
    int power = *(uint8_t *)(uintptr_t)param & 7;
    uint16_t strength = (uint16_t)(power ? 0x3000 + power * 0x1800 : 0x8000);
    unsigned game = port_host_fp_enter();
    SDL_RumbleGamepad(pad, strength, strength, 500);
    port_host_fp_leave(game);
    return 0;
}

int32_t pd_vib_stop(uint32_t h) __asm__("pdVibMxStop");
int32_t pd_vib_stop(uint32_t h)
{
    if (rumble_ok(h)) {
        unsigned game = port_host_fp_enter();
        SDL_RumbleGamepad(pad, 0, 0, 0);
        port_host_fp_leave(game);
    }
    return 0;
}

/* --- vibration (the Puru Puru pack): the game's handles are Maple port * 6 + expansion socket; port A's first socket
   is the host pad's rumble. The game times each pattern itself and stops it with pdVibMxStop ---------------------- */

static int rumble_ok(uint32_t h)
{
    if (!pad || h / 6 != 0 || h % 6 != 1)
        return 0;
    SDL_PropertiesID props = SDL_GetGamepadProperties(pad);
    return SDL_GetBooleanProperty(props, SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
}

/* --- sound output ----------------------------------------------------------------------------------------------------- */

void port_mix(int16_t *out, int frames); /* sound.c */

/* the sound thread: the mix (with the AICA's ARM7 and channels) is made in real time, 256 frames at a time, and goes
   to the audio device when there is one; without one the AICA still runs, at the same pace */
static int SDLCALL sound_thread(void *arg)
{
    (void)arg;
    extern void pnd_place(int core, int realtime);
    pnd_place(1, 0);                          /* Pinedra (local): core 1 (ct_speed4.py) */
    static int16_t buf[256 * 2];
    uint64_t start = SDL_GetTicksNS(), made = 0;
    for (;;) {
        /* (2026-12-29) in turns of PND_SOUND_TURN samples (16 to 256), the vertices' worker, of the same rank, let in between: another game's game thread
           waited 0.9 ms a picture for a worker held up by whole turns of 2.2 ms */
        static int turn;
        if (!turn) {
            const char *e = getenv("PND_SOUND_TURN");
#if defined(PORT_HOTD2) || defined(PORT_HOTD2A)
            turn = e ? atoi(e) : 64;
#else
            turn = e ? atoi(e) : 256;
#endif
            if (turn < 16 || turn > 256 || 256 % turn) turn = 256;
        }
        for (int i = 0; i < 256; i += turn) {
            port_mix(buf + 2 * i, turn);
            if (turn < 256) sched_yield();
        }
        made += 256;
        static int dbg_audio = -1;               /* (read once) */
        if (dbg_audio < 0)
            dbg_audio = getenv("PORT_DEBUG_AUDIO") != 0;
        if (dbg_audio) {
            static double energy;
            static unsigned long n;
            for (int i = 0; i < 512; i++)
                energy += (double)buf[i] * buf[i];
            n += 512;
            if (made % 44032 == 0) {
                extern unsigned long aica_key_ons(void);
                extern uint32_t aica_arm_pc(void);
                extern int aica_arm_running(void);
                fprintf(stderr, "audio %.1fs rms %.0f  arm %s pc %06X key-ons %lu ready %X\n", made / 44100.0,
                        n ? sqrt(energy / n) : 0.0, aica_arm_running() ? "on" : "off", aica_arm_pc(), aica_key_ons(),
                        *(volatile uint32_t *)(uintptr_t)0xA080005Cu);
                energy = 0;
                n = 0;
            }
        }
        if (audio)
            SDL_PutAudioStreamData(audio, buf, sizeof buf);
        /* stay about 50 ms ahead of real time */
        uint64_t due = start + made * 1000000000ull / 44100;
        uint64_t now = SDL_GetTicksNS();
#ifdef __arm__
        {   /* (2026-12-28) the sound's place against the vertices' worker. Over it, the worker was held up while the game stood
               waiting (machine select 34 fps, 60 without); under it, the sound made up its arrears in long turns (39 fps). So the same rank, each to
               the end of its turn, and over the worker only while less than PND_SOUND_LOW ms (12; 0: never) are in hand, to 5 ms more */
            static int low = -1, over = -1;
            if (low < 0) { const char *e = getenv("PND_SOUND_LOW"), *g = getenv("PND_GAME_RT"); low = e ? atoi(e) : 12; if (!g || atoi(g) < WORKER_PRIORITY + 2) low = 0; }
            {   /* PND_SHARE=1 (von_worker.c lend): on the game's core too, where the game leaves it (its rank is the higher) */
                static int both; extern int von_share(void) __attribute__((weak));
                if (!both) { both = 1; if (von_share && von_share()) { cpu_set_t c; CPU_ZERO(&c); CPU_SET(0, &c); CPU_SET(1, &c); pthread_setaffinity_np(pthread_self(), sizeof c, &c); } }
            }
            const int64_t hand = ((int64_t)(due - now)) / 1000000;
            const int want = hand < low ? 1 : hand > low + 5 ? 0 : over;
            if (low && want >= 0 && want != over) {
                struct sched_param sp = { .sched_priority = want ? WORKER_PRIORITY + 1 : WORKER_PRIORITY };
                pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
                over = want;
            }
        }
#endif
        if (due > now + 50000000ull) {
            /* (2026-12-27) PND_HOLD=N: the second core is kept N % of the time that is left over, with an
               empty loop, in turns of 2 ms (pnd_hold) */
            extern void pnd_hold(uint64_t until);
            { extern void pnd_ev(int what, int arg); pnd_ev(21, 0); }
            pnd_hold(due - 50000000ull);
            { extern void pnd_ev(int what, int arg); pnd_ev(20, 0); }
        }
        else if (now > due + 50000000ull) {     /* Pinedra (local, ct_sound2.py): over 50 ms late: not made up */
            static unsigned long late_n;
            static uint64_t late_ns, late_said;
            late_n++, late_ns += now - due;
            start += now - due;
            if (now - late_said >= 1000000000ull) {
                fprintf(stderr, "sound: the thread late %lu times, %.0f ms in all: not made up\n", late_n,
                        late_ns / 1e6);
                late_n = 0, late_ns = 0, late_said = now;
            }
        }
    }
    return 0;
}

/* --- the window ------------------------------------------------------------------------------------------------------- */

void port_render_init(void);           /* render.c */
void port_render_frame(int w, int h);  /* render.c: draws the frame's records, then clears them */

int port_platform_init(void)
{
    if (!SDL_Init(SDL_INIT_GAMEPAD | SDL_INIT_AUDIO | (port_headless ? 0 : SDL_INIT_VIDEO))) {
        fprintf(stderr, PORT_NAME ": SDL: %s\n", SDL_GetError());
        return 0;
    }
    if (!port_headless) {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
        int ww = getenv("PORT_WINDOW_W") ? atoi(getenv("PORT_WINDOW_W")) : 1280;   /* PORT_WINDOW_W=640: the console's own size (the screenshots') */
        window = SDL_CreateWindow(PORT_TITLE, ww, ww * PORT_ASPECT_H / PORT_ASPECT_W, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);   /* the picture's shape (PORT_WIDESCREEN) */
        if (!window || !(gl = SDL_GL_CreateContext(window))) {
            fprintf(stderr, PORT_NAME ": window: %s\n", SDL_GetError());
            return 0;
        }
        SDL_GL_SetSwapInterval(0);
        port_render_init();
    }
    SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, 44100};
    audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, 0, 0);
    if (audio)
        SDL_ResumeAudioStreamDevice(audio);
    else
        fprintf(stderr, PORT_NAME ": no sound output: %s\n", SDL_GetError());
    SDL_CreateThread(sound_thread, "sound", 0);
    return 1;
}

unsigned long port_frames, port_press_frame;

/* --keys FRAME:BUTTON[,FRAME:BUTTON...]: each button held for 10 frames from its frame, to play a path through the menus
   unattended (A B X Y, S Start, U D L R the pad's directions). An unknown button stops the run */
const char *port_keys;
static uint32_t port_keys_held(unsigned long frame)
{
    static struct { unsigned long at, frames; uint32_t bits; } k[256];
    static int n = -1;
    if (n < 0) {
        n = 0;
        for (const char *s = port_keys; s && *s && n < 256;) {
            char *end;
            unsigned long at = strtoul(s, &end, 10);
            if (*end != ':') { fprintf(stderr, PORT_NAME ": --keys: expected FRAME:BUTTON at \"%s\"\n", s); exit(2); }
            s = end + 1;
            uint32_t bits = 0;
            switch (*s) {
            case 'A': bits = PDD_DGT_TA; break;
            case 'B': bits = PDD_DGT_TB; break;
            case 'X': bits = PDD_DGT_TX; break;
            case 'Y': bits = PDD_DGT_TY; break;
            case 'S': bits = PDD_DGT_ST; break;
            case 'U': bits = PDD_DGT_KU; break;
            case 'D': bits = PDD_DGT_KD; break;
            case 'L': bits = PDD_DGT_KL; break;
            case 'R': bits = PDD_DGT_KR; break;
#ifdef PORT_NAOMI
            case 'C': bits = KEY_COIN; break;
            case 'T': bits = KEY_TEST; break;
            case 'V': bits = KEY_SERVICE; break;
            case 'G': bits = KEY_ACCEL; break;
            case 'K': bits = KEY_BRAKE; break;
#endif
            default: fprintf(stderr, PORT_NAME ": --keys: unknown button '%c' (A B X Y S U D L R)\n", *s); exit(2);
            }
            k[n].at = at;
            k[n].frames = 10;
            k[n++].bits = bits;
            s++;
            if (*s == 'x') {                    /* FRAME:BUTTONxN: held for N frames */
                k[n - 1].frames = strtoul(s + 1, &end, 10);
                s = end;
            }
            if (*s == ',')
                s++;
        }
    }
    uint32_t on = 0;
    for (int i = 0; i < n; i++)
        if (frame >= k[i].at && frame < k[i].at + k[i].frames)
            on |= k[i].bits;
    return on;
}
unsigned long port_shot_frame;
const char *port_shot_file;

/* the window's picture as a PPM file (--screenshot) */
unsigned long port_shot_every;

static void screenshot(int w, int h)
{
    char name[1024];
    if (port_shot_every)
        snprintf(name, sizeof name, "%s%06lu.ppm", port_shot_file, port_frames);
    else
        snprintf(name, sizeof name, "%s", port_shot_file);
    unsigned char *px = malloc((size_t)w * h * 3);
    FILE *f = fopen(name, "wb");
    if (!px || !f)
        return;
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px);
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = h - 1; y >= 0; y--)
        fwrite(px + (size_t)y * w * 3, 1, (size_t)w * 3, f);
    fclose(f);
    free(px);
    fprintf(stderr, PORT_NAME ": frame %lu saved to %s\n", port_frames, name);
}

/* The House of the Dead 2 draws nothing while it is paused (the picture stands), and the pad is read at a picture's end: so
   when two V-blanks have gone by without one, it is read here, once a V-blank, on the game's thread at a safe point */
static unsigned long idle_from, idle_frame, idle_seen; static unsigned long keys_idle;     /* keys_idle: --keys counts V-blanks after 2 s without a picture */
unsigned long port_keys_idle(void) { return keys_idle; }
void port_idle_pad(void)
{
    extern unsigned long port_vsyncs;
    const unsigned long v = port_vsyncs;
    if (idle_frame != port_frames) { idle_frame = port_frames, idle_from = idle_seen = v; return; }
    if (v == idle_seen || v - idle_from < 2) return;
    idle_seen = v;
    if (v - idle_from > 120) keys_idle++;
    SDL_Event e;
    while (SDL_PollEvent(&e)) if (e.type == SDL_EVENT_QUIT) exit(0);
    read_controller();
}
/* the end of a frame (pvr.c's render start): draw, show, read the controller */
void port_boot_step(void) __attribute__((weak));   /* boot.c, where a game has one: its debug step, once a frame */


/* Pinedra (local, for measurements): PND_PROF=FILE samples the program counter every millisecond of CPU time and writes
   (pc, frame | 0x80000000 on the game thread) pairs to FILE when the run ends */
#if defined(__arm__)
#include <signal.h>
#include <sys/time.h>
#include <sys/syscall.h>
#include <ucontext.h>
#define PROF_MAX (1u << 21)
static struct prof_s { uint32_t pc, frame, target, lr; } *prof_buf;
extern volatile uint32_t port_fault_target, port_fault_lr;
static volatile unsigned prof_n;
static long prof_tid;
static void prof_sig(int sig, siginfo_t *si, void *ctx)
{
    (void)sig, (void)si;
    unsigned n = __atomic_fetch_add(&prof_n, 1, __ATOMIC_RELAXED);
    if (n < PROF_MAX) {
        prof_buf[n].pc = (uint32_t)((ucontext_t *)ctx)->uc_mcontext.arm_pc;
        extern int pnd_work_waiting(void);  /* Pinedra (local, ct_models2.py): bit 30, the wait for the flip (PND_WORK) */
        prof_buf[n].frame = ((uint32_t)port_frames & 0x3FFFFFFFu) | (syscall(SYS_gettid) == prof_tid ? 0x80000000u : 0) |
                            (pnd_work_waiting() ? 0x40000000u : 0);
        /* Pinedra (local, ct_speed13.py): the interrupted code's link register (inside the C library's system call
           stub: the function that made the call) */
#ifdef PORT_HOTD2A                               /* the program's own place: its pr (sh4_core.h struct sh4_regs) */
        { extern uint32_t sh4c[] __attribute__((weak)); if (sh4c) port_fault_target = sh4c[24]; }
#endif
        prof_buf[n].target = port_fault_target, prof_buf[n].lr = (uint32_t)((ucontext_t *)ctx)->uc_mcontext.arm_lr;
        { extern volatile int pnd_ev_last; if (pnd_ev_last) prof_buf[n].lr = (uint32_t)pnd_ev_last; }      /* with PND_EVLOG: the last event; 256: past the last list, before the next picture */
    }
}
void port_prof_write(void)
{
    if (!prof_buf)
        return;
    struct itimerval off = {{0, 0}, {0, 0}};
    setitimer(ITIMER_PROF, &off, 0);
    FILE *f = fopen(getenv("PND_PROF"), "wb");
    if (f) {
        unsigned n = prof_n < PROF_MAX ? prof_n : PROF_MAX;
        fwrite(prof_buf, sizeof *prof_buf, n, f);
        fclose(f);
    }
}
static void prof_start(void)
{
    prof_buf = calloc(PROF_MAX, sizeof *prof_buf);
    prof_tid = syscall(SYS_gettid);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = prof_sig;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGPROF, &sa, 0);
    /* (2026-12-27) PND_PROF_GAME=1: the game thread's own CPU time only (the process's timer hardly ever hit it
       with the worker awake on the other core) */
    if (getenv("PND_PROF_GAME")) {
        struct sigevent ev;
        memset(&ev, 0, sizeof ev);
        ev.sigev_notify = SIGEV_THREAD_ID, ev.sigev_signo = SIGPROF;
        ev._sigev_un._tid = (int)prof_tid;
        timer_t t;
        struct itimerspec every = {{0, 250000}, {0, 250000}};
        if (timer_create(getenv("PND_PROF_WALL") ? CLOCK_MONOTONIC : CLOCK_THREAD_CPUTIME_ID, &ev, &t) == 0 && timer_settime(t, 0, &every, 0) == 0) return;
        fprintf(stderr, "prof: no timer for the game thread alone\n");
    }
    struct itimerval it = {{0, 1000}, {0, 1000}};
    setitimer(ITIMER_PROF, &it, 0);
}
#else
void port_prof_write(void) {}
static void prof_start(void) {}
#endif

extern int sh4_tr_child __attribute__((weak));   /* von_blocks.c, the checking program only */
void port_frame_end(void)
{
    if (&sh4_tr_child && sh4_tr_child) _exit(92);    /* a picture's end inside a checked call: not compared */
    unsigned game = port_host_fp_enter();
    if (port_boot_step)
        port_boot_step();
    {
        /* PORT_DEBUG_LISTS: each list's lowest and highest pointer at frame ends, every 600 frames (a buffer that is not
           reset each scene shows as a lowest value that climbs) */
        static int on = -1;
        static uint32_t lo[5], hi[5];
        if (on < 0)
            on = getenv("PORT_DEBUG_LISTS") != 0;
        uint32_t arr = GAME_NL_LIST_PTRS ? *(volatile uint32_t *)(uintptr_t)GAME_NL_LIST_PTRS : 0;   /* 0: a game without them */
        if (on && (arr >> 24 == 0x0C || arr >> 24 == 0x8C)) {
            for (int k = 0; k < 5; k++) {
                uint32_t v = *(volatile uint32_t *)(uintptr_t)(arr + 4u * (uint32_t)k);
                if (!lo[k] || v < lo[k])
                    lo[k] = v;
                if (v > hi[k])
                    hi[k] = v;
            }
            if (port_frames % 600 == 0) {
                fprintf(stderr, "lists f%lu:", port_frames);
                for (int k = 0; k < 5; k++)
                    fprintf(stderr, " %d:%08X-%08X", k, lo[k], hi[k]), lo[k] = hi[k] = 0;
                fprintf(stderr, "\n");
            }
        }
    }
    SDL_Event e;
    extern int port_dump_polys;
    while (SDL_PollEvent(&e))
        if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_F12)
        {
            extern int port_dump_models;
            port_dump_polys = 1;           /* F12: the next frame's polygons to polys.txt (pvr.c), models to models.txt */
            port_dump_models = 1;
        }
        else if (e.type == SDL_EVENT_QUIT) {
            fprintf(stderr, PORT_NAME ": window closed after %lu frames\n", port_frames);
            exit(0);
        }
    if (window) {
        int w, h;
        SDL_GetWindowSizeInPixels(window, &w, &h);
        port_render_frame(w, h);
        if (port_shot_file && port_shot_every && port_frames % port_shot_every == 0)
            screenshot(w, h);
        else if (port_shot_file && !port_shot_every && port_frames == port_shot_frame) {
            screenshot(w, h);
            exit(0);
        }
        SDL_GL_SwapWindow(window);
    }
    read_controller();
    extern void port_models_frame_end(void);
    port_models_frame_end();
    port_frames++;
#ifndef PORT_ARM
    {   /* PND_RAM_DUMP=N,FILE: every N frames RAM's 16 MB to FILE_<frame>.bin (for finding code that is loaded) */
        static const char *d; static unsigned long ev; static int asked;
        if (!asked) { asked = 1; d = getenv("PND_RAM_DUMP"); if (d) { ev = strtoul(d, 0, 10); d = strchr(d, ','); if (d) d++; } }
        if (d && ev && port_frames % ev == 0) {
            char b[256]; snprintf(b, sizeof b, "%s_%lu.bin", d, port_frames);
            FILE *f = fopen(b, "wb");
            if (f) { fwrite((const void *)(uintptr_t)0x8C000000u, 1, 0x1000000, f); fclose(f); }
        }
    }
#endif
    {   /* Pinedra (2026-12-15): the floats of the frame by the game's mode (naomi_stubs.c) */
        extern void pnd_fast_frame(void) __attribute__((weak));
        if (pnd_fast_frame)
            pnd_fast_frame();
    }
    {   /* Pinedra (2026-12-14): PND_RNG_LOG=FILE, a line a frame: frame, V-blanks, the two random states, Car_Data */
        static FILE *rl;
        static int rl_init;
        extern unsigned long port_vsyncs;
        if (!rl_init) {
            const char *e = getenv("PND_RNG_LOG");
            rl_init = 1;
            if (e)
                rl = fopen(e, "w");
        }
        if (rl) {
            const unsigned char *cd = (const unsigned char *)(unsigned long)0x0C22C760u;
            unsigned int h = 2166136261u;
            int i;
            for (i = 0; i < 1024; i++)
                h = (h ^ cd[i]) * 16777619u;
            fprintf(rl, "%lu %lu %08X %08X %08X ", port_frames, port_vsyncs, *(volatile unsigned int *)0x0C1AF980u,
                    *(volatile unsigned int *)0x0C17FF60u, h);
            for (i = 0; i < 256; i++)
                fprintf(rl, "%02X", cd[i]);
            {   /* PND_RNG_LOG_WORD=HEX: one more word (the game's mode at 0x0C288C9C, for example) */
                static long w = -1;
                if (w < 0) {
                    const char *e = getenv("PND_RNG_LOG_WORD");
                    w = e ? strtol(e, 0, 16) : 0;
                }
                if (w)
                    fprintf(rl, " %08X", *(volatile unsigned int *)(unsigned long)w);
            }
            fputc('\n', rl);
            if (port_frames % 600 == 0)
                fflush(rl);
        }
    }
    {
        /* Pinedra (local, for measurements): PND_STATS=N prints every N frames the frame rate and the CPU time the game
           thread (this one) and the whole process used a frame */
        static long every = -1;
        static struct timespec w0, t0, p0;
        static unsigned long v0, f0;
        static unsigned long long i0, s0, ws0, fp0[5], tc0, ci0, tw0;
        extern unsigned long long interp_samples, interp_wait_samples, interp_fpu_n[5], interp_to_c, interp_calls, interp_to_c_wait;
        extern unsigned long port_vsyncs;
        unsigned long port_fault_count(void);
        if (every < 0) {
            every = getenv("PND_STATS") ? atol(getenv("PND_STATS")) : 0;
            if (getenv("PND_PROF"))
                prof_start();
            clock_gettime(CLOCK_MONOTONIC, &w0), clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t0), clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &p0);
        }
        if (every > 0 && port_frames % (unsigned long)every == 0) {
            struct timespec w1, t1, p1;
            clock_gettime(CLOCK_MONOTONIC, &w1), clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t1), clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &p1);
            double w = (w1.tv_sec - w0.tv_sec) + (w1.tv_nsec - w0.tv_nsec) / 1e9, t = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
            double p = (p1.tv_sec - p0.tv_sec) + (p1.tv_nsec - p0.tv_nsec) / 1e9;
            unsigned long v1 = port_vsyncs, f1 = port_fault_count();
            fprintf(stderr, "pnd_stats: frames %lu: %.1f fps, game thread %.2f ms a frame, process %.2f ms a frame, %.2f vsyncs "
                    "a frame, %.0f calls by fault a frame\n", port_frames, every / w, 1000 * t / every, 1000 * p / every,
                    (double)(v1 - v0) / every, (double)(f1 - f0) / every);
            { extern void port_fault_report(unsigned long frames); port_fault_report((unsigned long)every); }
            { extern void pnd_nl_stats(unsigned long frames); pnd_nl_stats((unsigned long)every); }   /* PND_NL_CHECK */
            if (getenv("PND_IRQ_STATS")) { extern void port_irq_report(unsigned long frames); port_irq_report((unsigned long)every); }
            { extern void interp_callin_report(unsigned long frames); interp_callin_report((unsigned long)every); }
            if (interp_icount) {            /* a program run in the interpreter: its instructions, and how many of them are
                                               not its wait for the frame's end (sh4.c: by samples) */
                double all = (double)(interp_icount - i0) / every;
                double wait = interp_samples > s0 ? (double)(interp_wait_samples - ws0) / (double)(interp_samples - s0) : 0;
                fprintf(stderr, "pnd_stats: frames %lu: %.0f instructions of the original's code a frame (%.0f at work, %.0f %% in the wait "
                        "for the frame's end), %.1f million a second of the game thread's time\n", port_frames, all,
                        all * (1 - wait), 100 * wait, (double)(interp_icount - i0) / t / 1e6);
                {   /* a build with the translator (tools/10-port/tr_take.sh): how many of those the interpreter's loop
                       still stepped; the others ran as translated C */
                    extern unsigned long long sh4_tr_stepped __attribute__((weak));
                    static unsigned long long st0;
                    if (&sh4_tr_stepped) {
                        fprintf(stderr, "pnd_stats: frames %lu: of them %.0f a frame interpreted, the others translated\n", port_frames,
                                (double)(sh4_tr_stepped - st0) / every);
                        st0 = sh4_tr_stepped;
                    }
                    /* the model kernel's routines run as native C (pnd_kernel.c, PND_NATIVE_KERNEL) */
                    extern unsigned long long pnd_kernel_calls __attribute__((weak)), pnd_kernel_vertices __attribute__((weak)),
                        pnd_kernel_declined __attribute__((weak)), pnd_kernel_handed __attribute__((weak));
                    static unsigned long long kc0, kv0, kd0, kh0;
                    if (&pnd_kernel_calls && pnd_kernel_calls + pnd_kernel_declined) {
                        fprintf(stderr, "pnd_stats: frames %lu: native kernel calls %.0f a frame (%.0f vertices), declined %.1f, "
                                "handed back on the way %.1f\n", port_frames, (double)(pnd_kernel_calls - kc0) / every,
                                (double)(pnd_kernel_vertices - kv0) / every, (double)(pnd_kernel_declined - kd0) / every,
                                (double)(pnd_kernel_handed - kh0) / every);
                        kc0 = pnd_kernel_calls, kv0 = pnd_kernel_vertices, kd0 = pnd_kernel_declined, kh0 = pnd_kernel_handed;
                    }
                    /* Pinedra (local, 2026-12-12): the objects' worker (pnd_kernel.c): its vertices, the game thread's waits */
                    extern unsigned long long pnd_worker_wait_ns __attribute__((weak));
                    extern unsigned long long pnd_worker_vertices(void) __attribute__((weak)), pnd_worker_waited(void) __attribute__((weak));
                    extern const char *pnd_worker_neon_note(void) __attribute__((weak));   /* (PND_WORKER_NEON=check's count) */
                    static unsigned long long wv0, ww0, wn0;
                    if (&pnd_worker_wait_ns && pnd_worker_vertices) {
                        const unsigned long long wv = pnd_worker_vertices(), wn = pnd_worker_waited(), ww = pnd_worker_wait_ns;
                        fprintf(stderr, "pnd_stats: frames %lu: the worker %.0f vertices a frame; the game thread waited for it "
                                "%.2f ms a frame (%.1f times)%s\n", port_frames, (double)(wv - wv0) / every,
                                (double)(ww - ww0) / 1e6 / every, (double)(wn - wn0) / every,
                                pnd_worker_neon_note ? pnd_worker_neon_note() : "");
                        wv0 = wv, ww0 = ww, wn0 = wn;
                    }
                }
                fprintf(stderr, "pnd_stats: frames %lu: a frame's FTRV %.0f, FIPR %.0f, FSCA %.0f, FSRRA %.0f, FMAC %.0f\n", port_frames,
                        (double)(interp_fpu_n[0] - fp0[0]) / every, (double)(interp_fpu_n[1] - fp0[1]) / every,
                        (double)(interp_fpu_n[2] - fp0[2]) / every, (double)(interp_fpu_n[3] - fp0[3]) / every,
                        (double)(interp_fpu_n[4] - fp0[4]) / every);
                memcpy(fp0, interp_fpu_n, sizeof fp0);
                /* the two ways across: interpreted code calling the game's C, and calls into the interpreter (from C, and
                   the interrupts' handlers) */
                fprintf(stderr, "pnd_stats: frames %lu: a frame's calls from interpreted code into C %.0f at work (and %.0f of the "
                        "wait's callback), into the interpreter %.0f\n", port_frames,
                        (double)((interp_to_c - tc0) - (interp_to_c_wait - tw0)) / every, (double)(interp_to_c_wait - tw0) / every,
                        (double)(interp_calls - ci0) / every);
                tc0 = interp_to_c, ci0 = interp_calls, tw0 = interp_to_c_wait;
            }
            w0 = w1, t0 = t1, p0 = p1, v0 = v1, f0 = f1, i0 = interp_icount, s0 = interp_samples, ws0 = interp_wait_samples;
            extern void pnd_vr2_stats(unsigned long n);
            pnd_vr2_stats((unsigned long)every);
        }
    }
    port_host_fp_leave(game);
    extern void port_vmu_deliver(void);
    port_vmu_deliver();
}
