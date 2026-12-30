/* dc_yuv.c (2026-12-28): the graphics chip's converter for video: what comes in at 0x10800000 are blocks of 16 x 16 pixels, first U and V (8 x 8 each),
   then Y (four of 8 x 8), or with form 1 two such halves with U and V for each 16 x 8; out go UYVY pixels in texture memory. A write of the
   destination (0x148) begins a picture, its size in blocks is in 0x14C; the interrupt (bit 6) comes with the last block. */
#include <stdint.h>
#include <string.h>
#include "port.h"
#define REG(a) (*(volatile uint32_t *)(uintptr_t)port_hi(a))
#define BASE 0xA05F8148u
#define CTRL 0xA05F814Cu
#define COUNT 0xA05F8150u
void hw_raise_later(int bit, unsigned us);
void pvr_vram_write(uint32_t addr, const void *src, uint32_t bytes, int path32);
static uint8_t part[512];
static uint32_t have, n;

void dc_yuv_begin(void) { have = n = 0, REG(COUNT) = 0; }

static void line(uint8_t *to, const uint8_t *y, const uint8_t *u, const uint8_t *v)     /* 8 pixels */
{
    for (int i = 0; i < 4; i++) to[4 * i] = u[i], to[4 * i + 1] = y[2 * i], to[4 * i + 2] = v[i], to[4 * i + 3] = y[2 * i + 1];
}
static void block(const uint8_t *b, uint32_t ctrl)
{
    const uint32_t wide = (ctrl & 63) + 1, high = (ctrl >> 8 & 63) + 1, single = ctrl >> 16 & 1;
    const uint32_t x = n % wide, y = n / wide % high, base = REG(BASE) & 0x00FFFFF8u;
    const uint32_t at = single ? base + n * 512 : base + (y * 16 * wide + x) * 32, step = single ? 32 : wide * 32;
    static uint8_t out[16][32];
    for (int r = 0; r < 16; r++) {
        const uint8_t *u, *v, *l;                /* (l: the left 8 of this row's Y; the right 8 are the next part) */
        if (ctrl >> 24 & 1) { const uint8_t *h = b + (r >> 3) * 256; u = h + (r & 7) * 8, v = u + 64, l = h + 128 + (r & 7) * 8; }
        else u = b + (r >> 1) * 8, v = u + 64, l = b + 128 + (r >> 3) * 128 + (r & 7) * 8;
        line(out[r], l, u, v), line(out[r] + 16, l + 64, u + 4, v + 4);
        if (!single) pvr_vram_write(at + (uint32_t)r * step, out[r], 32, 0);
    }
    if (single) pvr_vram_write(at, out, 512, 0);
    REG(COUNT) = ++n;
    if (n == wide * high) hw_raise_later(6, 20), n = 0;
}
void dc_yuv_put(const uint8_t *p, uint32_t bytes)
{
    const uint32_t ctrl = REG(CTRL), size = ctrl >> 24 & 1 ? 512 : 384;
    while (bytes) {
        if (!have && bytes >= size) { block(p, ctrl); p += size, bytes -= size; continue; }
        const uint32_t k = size - have < bytes ? size - have : bytes;
        memcpy(part + have, p, k), have += k, p += k, bytes -= k;
        if (have == size) have = 0, block(part, ctrl);
    }
}
