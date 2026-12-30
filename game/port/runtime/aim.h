/* aim.h: the aiming layer (aim.c) */
#pragma once
#include <stdint.h>
/* the buttons, as a Dreamcast's controller has them */
enum { AIM_B = 2, AIM_A = 4, AIM_START = 8, AIM_UP = 0x10, AIM_DOWN = 0x20, AIM_LEFT = 0x40, AIM_RIGHT = 0x80, AIM_PAD = 0xF0, AIM_Y = 0x200, AIM_X = 0x400 };
struct aim_out { int there, x, y, off; };        /* on the game's picture, 640 x 480; off: not looking at it */
void aim_pad(int player, int *there, uint32_t *on, int x, int y, int *l, int *r, struct aim_out *o);
void aim_used(int player);                       /* the game has read that player's gun */
void aim_draw(void);
int aim_osd(const char *name);                   /* a line of the game's own in the OSD: its choice, or -1 */
