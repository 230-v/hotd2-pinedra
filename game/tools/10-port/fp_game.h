/* the game thread's float rules for a test program (port/runtime/port.h PORT_FP_GAME, without the port's other names) */
#if defined(__arm__)
static void fp_game(void) { unsigned v; __asm__ volatile("vmrs %0, fpscr" : "=r"(v)); v = (v & ~0x03C00000u) | 0x01C00000u; __asm__ volatile("vmsr fpscr, %0" : : "r"(v)); }
#else
#include <xmmintrin.h>
static void fp_game(void) { _mm_setcsr((_mm_getcsr() & ~0x6000u) | 0x6000u | 0x8040u); }
#endif
