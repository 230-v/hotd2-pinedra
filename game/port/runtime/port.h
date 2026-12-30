/* port.h: what the native runtime's x86-64 C shares (port/runtime/). The game's own C never includes it. */
#ifndef PORT_H
#define PORT_H
#if (defined(PORT_HOTD2) || defined(PORT_DCVO) || defined(PORT_VOARC)) && !defined(PORT_STATES)
#define PORT_STATES 1                            /* save states and the pause (state.c) */
#endif

#include <stdint.h>
#include "machine.h"

/* the console's addresses above 3 GB (the store queues, the SH-4's registers) where a 32-bit ARM process can map them
   (Pinedra's local build for the MiSTer); unchanged on x86-64 */
#if defined(__arm__)
static inline uint32_t port_hi(uint32_t a)
{
    if (a >= 0xE0000000u && a < 0xE4000000u) return a - 0xE0000000u + 0x70000000u;
    if (a >= 0xFF000000u) return a - 0xFF000000u + 0x74000000u;
    return a;
}
static inline uint32_t port_lo(uint32_t a)
{
    if (a >= 0x70000000u && a < 0x74000000u) return a - 0x70000000u + 0xE0000000u;
    if (a >= 0x74000000u && a < 0x75000000u) return a - 0x74000000u + 0xFF000000u;
    return a;
}
/* the SH-4's float rules: FPSCR rounding toward zero (bits 23-22), flush to zero (24) */
static inline unsigned port_fp_get(void) { unsigned v; __asm__ volatile("vmrs %0, fpscr" : "=r"(v)); return v; }
static inline void port_fp_set(unsigned v) { __asm__ volatile("vmsr fpscr, %0" : : "r"(v)); }
#define PORT_FP_GAME(csr) (((csr) & ~0x03C00000u) | 0x01C00000u)
#define PORT_FP_HOST 0u
#else
static inline uint32_t port_hi(uint32_t a) { return a; }
static inline uint32_t port_lo(uint32_t a) { return a; }
#include <xmmintrin.h>
static inline unsigned port_fp_get(void) { return _mm_getcsr(); }
static inline void port_fp_set(unsigned v) { _mm_setcsr(v); }
#define PORT_FP_GAME(csr) (((csr) & ~0x6000u) | 0x6000u | 0x8040u)
#define PORT_FP_HOST 0x1F80u
#endif

/* the picture's shape: PORT_WIDESCREEN in the repo's .env, 1 or 0, which native_build.py passes as two numbers, 16:9 or the
   console's 4:3. PORT_WIDE: the view's width over the console's 4:3 width, 1 for 4:3, 4/3 for 16:9 */
#if !defined(PORT_ASPECT_W) || !defined(PORT_ASPECT_H)
#error "PORT_ASPECT_W and PORT_ASPECT_H: the build passes them from PORT_WIDESCREEN in the repo's .env (tools/10-port/native_build.py)"
#endif
#define PORT_WIDE ((float)(PORT_ASPECT_W) * 3.0f / ((float)(PORT_ASPECT_H) * 4.0f))

/* the dispatch table, console address -> host function (build/native/gen.c, sorted by address) */
struct port_entry {
    uint32_t addr;       /* canonical: PORT_CANON(the address), machine.h */
    void *fn;
    const char *name;
    int interp;          /* 1: the function has no C and runs from the original code in the interpreter (sh4.c) */
};
extern const struct port_entry port_table[];
extern const unsigned port_table_size;
/* beside each entry (gen.c): what it is: 0 the game's C, 1 interpreted (no C, or its C excluded), 2 the runtime's or a host C
   library function interpreted code may call, 3 a stub, 4 a host C library function interpreted code does not call (it
   runs the game's own); and what the C returns (0 nothing, 1 a word, 2 a float, 3 not known, 4 a byte, 5 two bytes),
   with 0x80 where the interpreter cannot hand the C its arguments (tools/10-port/native_build.py pnd_return_kinds) */
extern const unsigned char port_table_kind[], port_table_ret[];

/* the host function at console address addr, or 0 */
const struct port_entry *port_lookup(uint32_t addr);
/* the entry whose function holds console address addr (the nearest at or below it), or 0 */
const struct port_entry *port_nearest(uint32_t addr);

/* a function the port has no C for yet: reports it (once per name, with a count at exit) and lets the caller go on */
void port_unimplemented(const char *name, uint32_t addr);

/* registers the game reads through inline assembly (tools/10-port/native_build.py ASM_BODIES) */
extern int port_sr, port_fr15;
/* interrupts masked: the status register's BL bit, or an interrupt mask of 15 */
static inline int port_masked(void) { return (port_sr & 0x10000000) || ((port_sr >> 4) & 15) == 15; }

/* the console's memory, as the game sees it (port/runtime/runner.c) */
/* the program's name and title: native_build.py passes them (-DPORT_NAME, -DPORT_TITLE), from the game's name */
#if !defined(PORT_NAME) || !defined(PORT_TITLE)
#error "PORT_NAME and PORT_TITLE come from tools/10-port/native_build.py: build with it"
#endif

/* PORT_RAM, PORT_RAM_SIZE, PORT_IMAGE_BASE and the other sizes: machine.h */

/* the SH-4 interpreter (sh4.c): functions the decomp has no C for run from the original code in guest RAM. Arguments in r4-r7 and
   fr4-fr11, the rest on the stack; the result in r0, a float result in interp_f0 */
int interp_call(uint32_t addr, int a0, int a1, int a2, int a3, int a4, int a5, int a6, int a7,
                float f4, float f5, float f6, float f7, float f8, float f9, float f10, float f11);
int interp_call_n(uint32_t addr, int nreg, const int *w, int n, const float *f);
extern float interp_f0;
float *interp_xf(void);
/* a program run from its own entry point (PORT_ENTRY): the registers its start code is given, and the count of the
   instructions interpreted so far */
#ifdef PORT_DC
const char *port_save_dir(void);         /* dc_disc.c: the folder of the memory card and the settings */
#endif
extern unsigned int sh4_rbank[8];        /* sh4.c: R0 to R7 of the register bank not in use */
void interp_set_start(uint32_t vbr, uint32_t sr, uint32_t gbr, uint32_t fpscr, uint32_t r15);
extern unsigned long long interp_icount;
extern float *const port_xmtrx_at;                 /* Pinedra (local, ct_speed9.py) */
#define port_xmtrx port_xmtrx_at     /* XMTRX is the interpreter's back float bank: the C's ld_ext / ftrv and the interpreted code share it */

#if defined(__arm__)
#define PORT_F0_OUT() __asm__ volatile("vldr s0, %0" :: "m"(interp_f0) : "s0")
#else
#define PORT_F0_OUT() __asm__ volatile("movss %0, %%xmm0" :: "m"(interp_f0))
#endif
/* the same under a symbol of its own (a function nothing names in C: its table entry is all that reaches it) */
#define PORT_INTERP_AT(sym, addr) \
    int sym(int a, int b, int c, int d, int e, int f, int g, int h, float x0, float x1, float x2, float x3, float x4, \
            float x5, float x6, float x7) \
    { int r = interp_call(addr, a, b, c, d, e, f, g, h, x0, x1, x2, x3, x4, x5, x6, x7); PORT_F0_OUT(); return r; }
/* a function the game's C calls by its name. Twelve integer words are taken from the caller, whatever it passed (the
   C calls some of these functions with ten integers: four in registers, six on the SH-4's stack); a caller that
   passed fewer leaves the others as whatever its frame holds there, as the original's caller does.
   nreg: how many of them travel in r4-r7 (interp_call_n) */
#define PORT_INTERP_N(name, addr, nreg) \
    int port_interp_##name(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, \
                           float x0, float x1, float x2, float x3, float x4, float x5, float x6, float x7) __asm__(#name); \
    int port_interp_##name(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, \
                           float x0, float x1, float x2, float x3, float x4, float x5, float x6, float x7) \
    { int w[12] = {a, b, c, d, e, f, g, h, i, j, k, l}; float x[8] = {x0, x1, x2, x3, x4, x5, x6, x7}; \
      int r = interp_call_n(addr, nreg, w, 12, x); PORT_F0_OUT(); return r; }
#define PORT_INTERP(name, addr) PORT_INTERP_N(name, addr, 4)
/* a function of variable arguments (`int f(int, ...)` in the game's C): SHC passes the last named argument and every
   one after it on the stack, so only the named ones before it are in registers. Integer words only: a double among
   the variable arguments (a %f of a debug text) is not handed over */
#define PORT_INTERP_VA(name, addr, named) PORT_INTERP_N(name, addr, (named) - 1)

#endif
