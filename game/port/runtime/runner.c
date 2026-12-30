/* runner.c: the native game's start. It gives the game's C the machine it was written for, as far as that C can see:

   - the console's 16 MB of main RAM at its own address, 0x0C000000, with the same memory at the cached and uncached
     mirrors 0x8C000000 and 0xAC000000 (one memfd mapped three times), and zeroed stand-ins for the hardware register
     and video/sound memory windows the game's C touches;
   - 1ST_READ.BIN loaded at PORT_IMAGE_BASE (0x8C010000: the cached mirror of the address the game is linked at), which gives the game its tables, strings and initial data at their addresses
     (the code bytes there are data to the host: they are never run);
   - a stack inside the low 2 GB, since the game keeps addresses of its locals in 32-bit words;
   - the SH-4's float rounding for the basic operations (toward zero, denormals flushed), through MXCSR;
   - calls to console addresses: that memory is not executable, so such a call faults, and the handler sends it on to
     the host function the dispatch table gives for that address, with the arguments still in their registers.

   Then it runs what the console's start code (GAME_START, game.h) runs: the stack fill, _INITSCT (the bss clear and the data
   copies), the library entries (ovMdlEntryTbl) and MainLoop, through its thunk.
   The layout follows the native runner of the Sonic Adventure decompilation (github.com/reshaped/sonic-adventure,
   engine/native): the game's own scheduler, fixed addresses in a mapped domain, the game on a low stack. */
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/personality.h>
#include <ucontext.h>
#include <fcntl.h>
#include <sys/time.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <pthread.h>

#include "port.h"
#include "game.h"

int port_sr = 0x600000F0, port_fr15; /* privileged, register bank 1, interrupts masked (15); BL clear, as start-up leaves it */

#define GAME_STACK 0x20000000u
#define GAME_STACK_SIZE 0x00800000u

static const char *image_path;
extern const char *port_data_dir;
extern int port_headless;
int port_platform_init(void);
int port_data_path(const char *name, char *out, size_t size);
static int strict, trace_calls;
static unsigned max_seconds;

static void die(const char *what)
{
    fprintf(stderr, PORT_NAME ": %s: %s\n", what, strerror(errno));
    exit(2);
}

static char **saved_argv;

static void map_fixed(uint64_t at, size_t size, int fd, const char *what)
{
    /* something of the host's (its heap, with address randomization) can sit where the console's memory goes: run
       again once without the randomization */
    if (!(personality(0xffffffff) & ADDR_NO_RANDOMIZE) && msync((void *)(uintptr_t)(at & ~0xFFFull), 4096, MS_ASYNC) == 0) {
        personality(personality(0xffffffff) | ADDR_NO_RANDOMIZE);
        execv("/proc/self/exe", saved_argv);
    }
    void *p = mmap((void *)at, size, PROT_READ | PROT_WRITE, MAP_FIXED_NOREPLACE | (fd < 0 ? MAP_PRIVATE | MAP_ANONYMOUS : MAP_SHARED),
                   fd, 0);
    /* the probe above sees only the range's first page: a mapping of the host's further in fails here instead */
    if (p != (void *)at && errno == EEXIST && !(personality(0xffffffff) & ADDR_NO_RANDOMIZE)) {
        personality(personality(0xffffffff) | ADDR_NO_RANDOMIZE);
        execv("/proc/self/exe", saved_argv);
    }
    if (p != (void *)at)
        die(what);
}

#if defined(PORT_NAOMI) || defined(PORT_DC)
static uint32_t port_low_top;                  /* the BIOS ROM's addresses below this are not mapped (map_machine) */
#if !defined(__arm__)
static int low_log_on;                         /* PORT_LOW_LOG */
#endif
#endif

static void map_machine(void)
{
    int fd = memfd_create("dreamcast-ram", 0);
    if (fd < 0 || ftruncate(fd, PORT_RAM_SIZE) < 0)
        die("main RAM");
    map_fixed(PORT_RAM, PORT_RAM_SIZE, fd, "main RAM at 0x0C000000");
    map_fixed(0x8C000000u, PORT_RAM_SIZE, fd, "RAM mirror at 0x8C000000");
    map_fixed(0xAC000000u, PORT_RAM_SIZE, fd, "RAM mirror at 0xAC000000");
#ifdef PORT_DC
    /* 2026-12-29: 16 MB fill a quarter of the area. The film's decoder works at 8E07xxxx (bit 25 picks half of the SH-4's cache): 840,000 accesses a picture,
       all by the slow way, and its sound ran dry. Now memory like the first, and translated code takes them so (von_tr.py, SH4_RAM1) */
    for (uint32_t m = PORT_RAM_SIZE; m < 0x04000000u; m += PORT_RAM_SIZE) {
        map_fixed(0x8C000000u + m, PORT_RAM_SIZE, fd, "RAM repeated behind 0x8C000000");
        map_fixed(0x0C000000u + m, PORT_RAM_SIZE, fd, "RAM repeated behind 0x0C000000");
    }
#endif
#if defined(PORT_NAOMI) || defined(PORT_DC)
    /* the SH-4 without its MMU takes an address below 0x80000000 by its low 29 bits: RAM is at 0x2C000000, 0x4C000000 and
       0x6C000000 too. The arcade Crazy Taxi's model data counts on it (a vertex block's offset back to an earlier block
       is written to wrap there), and the game's C follows such a pointer as it is; the interpreter folds them (GA) */
    map_fixed(0x2C000000u, PORT_RAM_SIZE, fd, "RAM mirror at 0x2C000000");
    map_fixed(0x4C000000u, PORT_RAM_SIZE, fd, "RAM mirror at 0x4C000000");
    map_fixed(0x6C000000u, PORT_RAM_SIZE, fd, "RAM mirror at 0x6C000000");
#endif
    /* hardware windows, as plain memory for now: system bus and video registers, sound, video memory, the SH-4's own registers */
    map_fixed(0xA05F0000u, 0x00010000u, -1, "system and video registers");
    map_fixed(0xA0700000u, 0x00010000u, -1, "sound registers");
    map_fixed(0xA0710000u, 0x00010000u, -1, "the AICA's clock");
    map_fixed(0xA0800000u, PORT_ARAM_SIZE, -1, "sound RAM");
    map_fixed(0xA4000000u, PORT_VRAM_SIZE, -1, "video RAM (64-bit path)");
    map_fixed(0xA5000000u, PORT_VRAM_SIZE, -1, "video RAM (32-bit path)");
#if defined(PORT_NAOMI) || defined(PORT_DC)
    /* the BIOS ROM (2 MB at 0) and its battery RAM (32 KB at 0x00200000), at their uncached mirror: the interpreter folds
       every mirror onto it (interp.h GA), naomi_rom.c fills it */
    int bios = memfd_create("naomi-bios", 0);
    if (bios < 0 || ftruncate(bios, 0x00208000) < 0)
        die("the BIOS ROM");
    map_fixed(0xA0000000u, 0x00208000u, bios, "the BIOS ROM and its battery RAM");
    map_fixed(0x80000000u, 0x00208000u, bios, "the BIOS ROM's cached mirror");
#endif
    /* the store queues: the game writes a block anywhere in 0xE0000000-0xE3FFFFFF (the low bits of the destination),
       then flushes it (hw.c); only the pages it touches take memory */
    map_fixed(port_hi(0xE0000000u), 0x04000000u, -1, "store queues");
    map_fixed(port_hi(0xFF000000u), 0x01000000u, -1, "SH-4 control registers");
    /* the boot ROM and flash (0x00000000-0x0021FFFF), read as zeros: the game reads there through a null entry of its own
       tables and goes on, on the console with the ROM's bytes. Read only: a write
       still faults. Below vm.mmap_min_addr only root may map; else the runtime says so and such a read faults as before */
#if defined(PORT_NAOMI) || defined(PORT_DC)
    /* a NAOMI: the BIOS ROM at 0, as the game's C sees it (the interpreter folds the address onto the mirror above). The
       game writes there too, through a pointer of its own that is still 0 (the display library's device record, when
       it sets a callback before the record is there): the ROM takes no write, so the low view is a private copy, which
       does.
       The first pages cannot always be mapped. 32-bit ARM Linux gives a program nothing below 0x2000, whoever runs it;
       elsewhere only root with CAP_SYS_RAWIO may map below vm.mmap_min_addr. What is not mapped (port_low_top says up
       to where) is served by the fault handler from a copy of the ROM's bytes that takes the writes as the mapping
       would (ARM: low_emulate); a build without that handler says so and such an access faults */
    {
#if defined(__arm__)
        long first = 0x2000;
#else
        long first = 0;
#endif
        void *rom = mmap((void *)first, 0x00208000u - (size_t)first, PROT_READ | PROT_WRITE, MAP_FIXED_NOREPLACE | MAP_PRIVATE, bios, first);
        if (rom != (void *)first) {
            long low = 0x10000;
            FILE *f = fopen("/proc/sys/vm/mmap_min_addr", "r");
            if (f) {
                if (fscanf(f, "%ld", &low) != 1)
                    low = 0x10000;
                fclose(f);
            }
            low = (low + 0xFFF) & ~0xFFFL;
            if (low < first)
                low = first;
            if (low > 0x10000)
                low = 0x10000;
            rom = mmap((void *)low, 0x00208000u - (size_t)low, PROT_READ | PROT_WRITE, MAP_FIXED_NOREPLACE | MAP_PRIVATE, bios, low);
            if (rom != (void *)low)
                die("the BIOS ROM at its low addresses");
            first = low;
        }
        port_low_top = (uint32_t)first;
#if !defined(__arm__)
        if (first)
            fprintf(stderr, PORT_NAME ": the BIOS ROM's first %ld KB (address 0) could not be mapped: an access there by the game's C "
                            "faults (run as root; in a container with --cap-add SYS_RAWIO)\n", first >> 10);
        else if (getenv("PORT_LOW_LOG")) {               /* who reads or writes the first 8 KB: see low_log */
            mprotect((void *)0, 0x2000, PROT_NONE);
            low_log_on = 1;
        }
#endif
    }
#else
    void *rom = mmap((void *)0, 0x00220000u, PROT_READ, MAP_FIXED_NOREPLACE | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (rom != (void *)0)
        fprintf(stderr, PORT_NAME ": the boot ROM's addresses (0x00000000) could not be mapped (%s): a read there faults\n",
                strerror(errno));
#endif
    map_fixed(GAME_STACK, GAME_STACK_SIZE, -1, "the game's stack");
}

#if PORT_ENTRY
void naomi_load_state(void);            /* naomi_rom.c: the state the BIOS leaves at the game's entry, the ROMs */
static void load_image(void) { naomi_load_state(); }
const char *port_vmu_dir;               /* --vmu DIR: the save folder (dc_disc.c; state.c) */
#else
static void load_image(void)
{
    static char path[1024];
    if (!image_path) {
        if (!port_data_path("1ST_READ.BIN", path, sizeof path)) {
            fprintf(stderr, PORT_NAME ": no 1ST_READ.BIN in the data folder %s (give it with --data DIR: a folder holding the "
                            "files of your " PORT_TITLE " disc)\n", port_data_dir);
            exit(2);
        }
        image_path = path;
    }
    FILE *f = fopen(image_path, "rb");
    if (!f)
        die(image_path);
    size_t n = fread((void *)(uintptr_t)PORT_IMAGE_BASE, 1, PORT_RAM_SIZE - (PORT_IMAGE_BASE & PORT_RAM_MASK), f);
    fclose(f);
    fprintf(stderr, PORT_NAME ": %s, %zu bytes at 0x%08X\n", image_path, n, PORT_IMAGE_BASE);
}
#endif

static uint32_t word(uint32_t addr)
{
    return *(uint32_t *)(uintptr_t)addr;
}

/* what the start code (GAME_START) does before _INITSCT: the word "SEGA" over 0x8C00C000-0x8C00F400 (the
   console's system stack area, which the host does not use for its stack; filled for whatever reads it) */
static void start_fill(void)
{
    for (uint32_t a = 0x8C00C000u; a < 0x8C00F400u; a += 4)
        *(uint32_t *)(uintptr_t)a = 0x41474553u;
}

/* --- dispatch -------------------------------------------------------------------------------------------------------- */

const struct port_entry *port_lookup(uint32_t addr)
{
    unsigned lo = 0, hi = port_table_size;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (port_table[mid].addr < addr)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < port_table_size && port_table[lo].addr == addr ? &port_table[lo] : 0;
}

const struct port_entry *port_nearest(uint32_t addr)
{
    const struct port_entry *best = 0;
    for (unsigned i = 0; i < port_table_size && port_table[i].addr <= addr; i++)
        best = &port_table[i];
    return best;
}

#if defined(__arm__)
#define UC_PC(uc) ((uc)->uc_mcontext.arm_pc)
#define UC_SP(uc) ((uc)->uc_mcontext.arm_sp)
#define UC_FP(uc) ((uc)->uc_mcontext.arm_fp)
static void uc_jump(ucontext_t *uc, uintptr_t f)
{
    if (f & 1) {
        uc->uc_mcontext.arm_cpsr |= 0x20u;
        uc->uc_mcontext.arm_pc = f & ~(uintptr_t)1;
    } else {
        uc->uc_mcontext.arm_cpsr &= ~0x20u;
        uc->uc_mcontext.arm_pc = f;
    }
}
#else
#define UC_PC(uc) ((uc)->uc_mcontext.gregs[REG_RIP])
#define UC_SP(uc) ((uc)->uc_mcontext.gregs[REG_RSP])
#define UC_FP(uc) ((uc)->uc_mcontext.gregs[REG_RBP])
static void uc_jump(ucontext_t *uc, uintptr_t f) { uc->uc_mcontext.gregs[REG_RIP] = (greg_t)f; }
#endif

static void report_fault(const char *kind, uint64_t rip, uint64_t addr)
{
    char line[200];
    int n = snprintf(line, sizeof line, PORT_NAME ": %s at rip=%#lx, address %#lx\n", kind, (unsigned long)rip, (unsigned long)addr);
    if (write(2, line, n) < 0)
        _exit(3);
}

/* Integer division by zero. The SH-4 has no divide instruction: the game's C divides through the compiler's runtime
   (_divls, _divlu, _modls, _modlu), which for a divisor of 0 returns 0 and sets the runtime's errno (GAME_ERRNO) to
   0x44E; nothing traps. On the host the same C compiles to div / idiv, which does. So a div or idiv that faults with a
   divisor of 0 is given the console's answer (quotient and remainder 0, errno set) and the game goes on after it. Any
   other arithmetic fault (INT_MIN / -1) is not handled here. Returns 1 when it handled the fault. */
#if !defined(__arm__)
static int console_div_by_zero(ucontext_t *uc)
{
    greg_t *g = uc->uc_mcontext.gregs;
    static const int R[16] = {REG_RAX, REG_RCX, REG_RDX, REG_RBX, REG_RSP, REG_RBP, REG_RSI, REG_RDI,
                              REG_R8, REG_R9, REG_R10, REG_R11, REG_R12, REG_R13, REG_R14, REG_R15};
    const unsigned char *p = (const unsigned char *)(uintptr_t)g[REG_RIP];
    int n = 0, size = 4, rex = 0, addr32 = 0;
    for (;; n++) {                                  /* prefixes */
        unsigned char c = p[n];
        if (c == 0x66)
            size = 2;
        else if (c == 0x67)
            addr32 = 1;
        else if (!(c == 0x2E || c == 0x3E || c == 0x26 || c == 0x36 || c == 0x64 || c == 0x65 || c == 0xF2 || c == 0xF3))
            break;
    }
    if ((p[n] & 0xF0) == 0x40)
        rex = p[n++];
    if (rex & 8)
        size = 8;
    unsigned char op = p[n++];
    if (op == 0xF6)
        size = 1;
    else if (op != 0xF7)
        return 0;
    unsigned char modrm = p[n++];
    int mod = modrm >> 6, reg = (modrm >> 3) & 7, rm = modrm & 7;
    if (reg != 6 && reg != 7)                       /* F6/F7 /6 div, /7 idiv */
        return 0;
    uint64_t divisor;
    if (mod == 3) {
        if (size == 1 && !rex && rm >= 4)           /* ah, ch, dh, bh */
            divisor = (uint64_t)g[R[rm - 4]] >> 8;
        else
            divisor = (uint64_t)g[R[rm | (rex & 1) << 3]];
    } else {
        uint64_t ea = 0;
        int rip_rel = 0;
        if (rm == 4) {
            unsigned char sib = p[n++];
            int idx = ((sib >> 3) & 7) | (rex & 2) << 2, base = sib & 7;
            if (idx != 4)
                ea += (uint64_t)g[R[idx]] << (sib >> 6);
            if (base == 5 && mod == 0) {
                int32_t d;
                memcpy(&d, p + n, 4), n += 4, ea += (uint64_t)(int64_t)d;
            } else
                ea += (uint64_t)g[R[base | (rex & 1) << 3]];
        } else if (rm == 5 && mod == 0) {
            int32_t d;
            memcpy(&d, p + n, 4), n += 4, ea += (uint64_t)(int64_t)d, rip_rel = 1;
        } else
            ea += (uint64_t)g[R[rm | (rex & 1) << 3]];
        if (mod == 1)
            ea += (uint64_t)(int64_t)(int8_t)p[n++];
        else if (mod == 2) {
            int32_t d;
            memcpy(&d, p + n, 4), n += 4, ea += (uint64_t)(int64_t)d;
        }
        if (rip_rel)
            ea += (uint64_t)g[REG_RIP] + (uint64_t)n;
        if (addr32)
            ea = (uint32_t)ea;
        divisor = 0;
        memcpy(&divisor, (const void *)(uintptr_t)ea, (size_t)size);
    }
    if (size < 8)
        divisor &= (1ull << (8 * size)) - 1;
    if (divisor != 0)
        return 0;
    if (size == 1)
        g[REG_RAX] &= ~(greg_t)0xFFFF;              /* al the quotient, ah the remainder */
    else if (size == 2)
        g[REG_RAX] &= ~(greg_t)0xFFFF, g[REG_RDX] &= ~(greg_t)0xFFFF;
    else
        g[REG_RAX] = 0, g[REG_RDX] = 0;             /* a 32-bit result clears the upper half too */
    if (GAME_ERRNO)
        *(volatile uint32_t *)(uintptr_t)GAME_ERRNO = 0x44E;
    g[REG_RIP] += n;
    return 1;
}
#endif

#if defined(__arm__)
/* Pinedra (local, 2026-12-12): the same on the 32-bit ARM, where an integer division is a call to the compiler's
   runtime (__aeabi_idiv, __aeabi_uidiv, their divmod forms, the 64-bit ones) and a divisor of 0 ends in __aeabi_idiv0
   or __aeabi_ldiv0, whose library versions raise SIGFPE: the arcade game died that way after 18 minutes of play. These
   give the console's answer, quotient and remainder 0: r0 (and r1 for the 64-bit forms) set to 0, the remainder's
   registers left as they are, which hold the divisor, 0 (r1; r2-r3). They keep the count and the address they were
   called from (the division's caller: the library branches here), reported at the end (pnd_div0_report) */
unsigned long pnd_div0_n;
uint32_t pnd_div0_lr;
/* PND_DIV0_NOTE=1 (a probe, 2026-12-13): each of the first 16 divisions by zero noted when it happens, with the caller's
   r4 and, when r4 is an address in the game's RAM, the 16 bytes there and the 8 from 0x40 on (the arcade game's voice
   start keeps its voice slot in r4 at its divisions). The 32-bit form calls it with r1-r3, ip and lr kept */
void pnd_div0_note(uint32_t lr, uint32_t r4)
{
    extern unsigned long port_frames;
    static int want = -1, n;
    if (want < 0)
        want = getenv("PND_DIV0_NOTE") && atoi(getenv("PND_DIV0_NOTE")) != 0;
    if (!want || n >= 16)
        return;
    n++;
    fprintf(stderr, PORT_NAME ": a division by zero from %08X, r4 %08X", lr, r4);
    if (r4 >= 0x0C000000u && r4 < 0x0E000000u - 0x48u) {
        const uint8_t *b = (const uint8_t *)(uintptr_t)r4;
        fprintf(stderr, ":");
        for (int i = 0; i < 16; i++)
            fprintf(stderr, " %02X", b[i]);
        fprintf(stderr, " | +40:");
        for (int i = 0x40; i < 0x48; i++)
            fprintf(stderr, " %02X", b[i]);
    }
    fprintf(stderr, " (frame %lu)\n", port_frames);
}
__asm__(".text\n"
        ".global __aeabi_idiv0\n.type __aeabi_idiv0, %function\n__aeabi_idiv0:\n"
        "  ldr ip, =pnd_div0_lr\n  str lr, [ip]\n  ldr ip, =pnd_div0_n\n  ldr r0, [ip]\n  add r0, r0, #1\n  str r0, [ip]\n"
        "  push {r1, r2, r3, r4, ip, lr}\n  mov r0, lr\n  mov r1, r4\n  bl pnd_div0_note\n  pop {r1, r2, r3, r4, ip, lr}\n"
        "  mov r0, #0\n  bx lr\n  .ltorg\n"
        ".global __aeabi_ldiv0\n.type __aeabi_ldiv0, %function\n__aeabi_ldiv0:\n"
        "  ldr ip, =pnd_div0_lr\n  str lr, [ip]\n  ldr ip, =pnd_div0_n\n  ldr r0, [ip]\n  add r0, r0, #1\n  str r0, [ip]\n"
        "  mov r0, #0\n  mov r1, #0\n  bx lr\n  .ltorg\n");
void pnd_div0_report(void)
{
    if (pnd_div0_n)
        fprintf(stderr, PORT_NAME ": %lu integer divisions by zero given 0 (the console's answer), the last from %08X\n",
                pnd_div0_n, pnd_div0_lr);
}
#endif

/* the last fault on_fault saw, for the watchdog: a game stuck faulting over and over shows where */
static volatile int last_fault_sig;
static volatile uint64_t last_fault_rip, last_fault_addr, last_fault_rbp;
static volatile unsigned long fault_count;

/* a call to an address where no function is listed: interpreted there */
static uint32_t raw_addr;
static int raw_guest_call(int a, int b, int c, int d, int e, int f, int g, int h, float x0, float x1, float x2, float x3, float x4,
                          float x5, float x6, float x7)
{
    int r = interp_call(raw_addr, a, b, c, d, e, f, g, h, x0, x1, x2, x3, x4, x5, x6, x7);
#if defined(__arm__)
    __asm__ volatile("vldr s0, %0" :: "m"(interp_f0) : "s0");
#else
    __asm__ volatile("movss %0, %%xmm0" :: "m"(interp_f0));
#endif
    return r;
}

/* Pinedra (local, 2026-12-12): what on_fault does for a call to code no function owns, for port_icall (pnd_speed.c):
   the address noted, and the function that runs it, to be called in the faulting call's place with its arguments */
void *port_raw_call_for(uint32_t a)
{
    raw_addr = a;
    return (void *)raw_guest_call;
}

/* Pinedra (local debugging): a string pfPuts gets with a byte past 0x7F */
void port_dbg_text(const char *s, int c, void *ra)
{
    static int n;
    if (n++ < 12) {
        char line[400];
        int k = snprintf(line, sizeof line, "pnd_text: byte %d in \"%.120s\" at %p, from %p\n", c, s, (const void *)s, ra);
        for (int i = 0; i < 64 && s[i]; i++)
            k += snprintf(line + k, sizeof line - k, i == 63 ? "%02x\n" : "%02x ", (unsigned char)s[i]);
        if (line[k - 1] != 0x0a) line[k++] = 0x0a;
        if (write(2, line, k) < 0)
            _exit(3);
    }
}

volatile uint32_t port_fault_target, port_fault_lr;    /* Pinedra (local): the last call by fault, for PND_PROF */

#if defined(PORT_NAOMI) || defined(PORT_DC)
#if defined(__arm__)
/* The BIOS ROM's first pages, which a 32-bit ARM program cannot map (map_machine: below port_low_top): a load or a
   store of the game's C there faults, and is done here on a copy of the ROM's bytes that keeps what is written, as
   the private mapping of the other pages and of the x86 build does. The ARM-state forms a compiler makes: LDR, STR,
   LDRB, STRB (an immediate or a shifted register, indexed before or after); LDRH, STRH, LDRSB, LDRSH, LDRD, STRD;
   VLDR, VSTR. Anything else is reported as the fault it is. 1: done, the program goes on after the instruction */
static unsigned char low_bytes[0x10000];
static int low_filled;
unsigned long pnd_low_accesses;

static unsigned long long *vfp_regs(ucontext_t *uc)
{
    unsigned long *p = uc->uc_regspace;
    for (int i = 0; i < 8 && p < uc->uc_regspace + 120 && p[0]; i++) {     /* the coprocessor frames: magic, size */
        if (p[0] == 0x56465001ul)
            return (unsigned long long *)(p + 2);
        if (p[1] < 8 || p[1] > 480)
            break;
        p += p[1] / sizeof *p;
    }
    return 0;
}

static int low_emulate(ucontext_t *uc)
{
    unsigned long *gr = &uc->uc_mcontext.arm_r0;
    uint32_t pc = (uint32_t)uc->uc_mcontext.arm_pc, ins = *(const uint32_t *)(uintptr_t)pc;
    unsigned cls = (ins >> 25) & 7, rn = (ins >> 16) & 15, rd = (ins >> 12) & 15, rm = ins & 15;
    int P = (ins >> 24) & 1, U = (ins >> 23) & 1, W = (ins >> 21) & 1, L = (ins >> 20) & 1;
    uint32_t base = rn == 15 ? pc + 8 : (uint32_t)gr[rn], off, addr;
    if (!low_filled) {
        memcpy(low_bytes, (const void *)(uintptr_t)0xA0000000u, sizeof low_bytes);
        low_filled = 1;
    }
    if (cls == 2 || cls == 3) {                         /* LDR, STR, LDRB, STRB */
        unsigned size = (ins >> 22) & 1 ? 1 : 4;
        uint32_t v = 0;
        if (cls == 2)
            off = ins & 0xFFFu;
        else {
            uint32_t x = rm == 15 ? pc + 8 : (uint32_t)gr[rm];
            unsigned sh = (ins >> 7) & 31, ty = (ins >> 5) & 3;
            if (ins & 0x10u)
                return 0;
            if (ty == 0) off = x << sh;
            else if (ty == 1) off = sh ? x >> sh : 0;
            else if (ty == 2) off = sh ? (uint32_t)((int32_t)x >> sh) : (uint32_t)((int32_t)x >> 31);
            else if (sh) off = x >> sh | x << (32 - sh);
            else return 0;
        }
        addr = P ? (U ? base + off : base - off) : base;
        if (addr >= port_low_top || addr + size > port_low_top || (L && rd == 15) || ((!P || W) && (rn == 15 || (L && rn == rd))))
            return 0;
        if (L) {
            memcpy(&v, low_bytes + addr, size);
            gr[rd] = v;
        } else {
            v = rd == 15 ? pc + 12 : (uint32_t)gr[rd];
            memcpy(low_bytes + addr, &v, size);
        }
        if (!P || W)
            gr[rn] = U ? base + off : base - off;
    } else if (cls == 0 && (ins & 0x90u) == 0x90u && (ins & 0x60u)) {     /* LDRH, STRH, LDRSB, LDRSH, LDRD, STRD */
        unsigned op = (ins >> 5) & 3, size = L ? (op == 2 ? 1 : 2) : (op == 1 ? 2 : 8);
        off = (ins >> 22) & 1 ? ((ins >> 4) & 0xF0u) | (ins & 0xFu) : (uint32_t)gr[rm];
        addr = P ? (U ? base + off : base - off) : base;
        if ((!P && W) || addr >= port_low_top || addr + size > port_low_top || rd == 15 || ((!P || W) && (rn == 15 || rn == rd)) ||
            (size == 8 && (rd & 1 || rd == 14)))
            return 0;
        if (L) {
            uint32_t v = 0;
            memcpy(&v, low_bytes + addr, size);
            gr[rd] = op == 1 ? v : op == 2 ? (uint32_t)(int32_t)(signed char)v : (uint32_t)(int32_t)(short)v;
        } else if (op == 1) {
            memcpy(low_bytes + addr, &gr[rd], 2);
        } else if (op == 2) {                           /* LDRD */
            uint32_t v[2];
            memcpy(v, low_bytes + addr, 8);
            gr[rd] = v[0], gr[rd + 1] = v[1];
        } else {                                        /* STRD */
            uint32_t v[2] = { (uint32_t)gr[rd], (uint32_t)gr[rd + 1] };
            memcpy(low_bytes + addr, v, 8);
        }
        if (!P || W)
            gr[rn] = U ? base + off : base - off;
    } else if (cls == 6 && ((ins >> 8) & 0xEu) == 0xAu && P && !W) {      /* VLDR, VSTR */
        int dbl = (ins >> 8) & 1;
        unsigned long long *d = vfp_regs(uc);
        if (rn == 15)
            base &= ~3u;
        off = (ins & 0xFFu) << 2;
        addr = U ? base + off : base - off;
        if (!d || addr >= port_low_top || addr + (dbl ? 8u : 4u) > port_low_top)
            return 0;
        if (dbl) {
            unsigned vd = ((ins >> 22) & 1) << 4 | rd;
            if (L) memcpy(&d[vd], low_bytes + addr, 8); else memcpy(low_bytes + addr, &d[vd], 8);
        } else {
            unsigned vs = rd << 1 | ((ins >> 22) & 1);
            unsigned char *reg = (unsigned char *)&d[vs >> 1] + (vs & 1) * 4;
            if (L) memcpy(reg, low_bytes + addr, 4); else memcpy(low_bytes + addr, reg, 4);
        }
    } else
        return 0;
    uc->uc_mcontext.arm_pc = pc + 4;
    pnd_low_accesses++;
    return 1;
}
#else
/* PORT_LOW_LOG=FILE (x86-64, where the first pages are mapped): who touches the BIOS ROM's first 8 KB. The pages are
   made inaccessible; an access faults, is noted by the instruction's address, and is let through for that one
   instruction (the trap flag), after which the pages are closed again. The file: "host address, first address
   touched, how often, r or w" a line; addr2line names the functions. A 32-bit ARM build has no such pages and does
   each of these accesses in its fault handler (low_emulate above) */
static int low_log_on;
static struct { uint64_t rip; uint32_t addr, n; int wr; } low_sites[512];
static unsigned low_n;
static void low_log_write(void)
{
    FILE *f = low_log_on ? fopen(getenv("PORT_LOW_LOG"), "w") : 0;
    if (!f)
        return;
    for (unsigned i = 0; i < low_n; i++)
        fprintf(f, "%llx %08x %u %c\n", (unsigned long long)low_sites[i].rip, low_sites[i].addr, low_sites[i].n, low_sites[i].wr ? 'w' : 'r');
    fclose(f);
}
static void on_trap(int sig, siginfo_t *si, void *ctx)
{
    ucontext_t *uc = ctx;
    (void)sig, (void)si;
    uc->uc_mcontext.gregs[REG_EFL] &= ~0x100ll;
    mprotect((void *)0, 0x2000, PROT_NONE);
}
static int low_log(ucontext_t *uc, uint64_t addr)
{
    uint64_t rip = (uint64_t)uc->uc_mcontext.gregs[REG_RIP];
    unsigned i;
    if (!low_log_on || addr >= 0x2000)
        return 0;
    for (i = 0; i < low_n && low_sites[i].rip != rip; i++)
        ;
    if (i == low_n && low_n < sizeof low_sites / sizeof *low_sites) {
        low_sites[i].rip = rip, low_sites[i].addr = (uint32_t)addr, low_sites[i].wr = (int)((uc->uc_mcontext.gregs[REG_ERR] >> 1) & 1);
        low_n++;
    }
    if (i < low_n)
        low_sites[i].n++;
    mprotect((void *)0, 0x2000, PROT_READ | PROT_WRITE);
    uc->uc_mcontext.gregs[REG_EFL] |= 0x100;         /* one instruction, then on_trap */
    return 1;
}
#endif
#endif
volatile unsigned long pnd_window_fixes;               /* 32-bit ARM: registers moved to their window after a fault (on_fault) */

/* PND_FAULTS=1: the faults by kind and place, printed and cleared with each PND_STATS line (port_fault_report): kind 1 a
   load of the BIOS ROM's unmapped first pages (key: the ARM pc), 2 a register moved to its window (the ARM pc), 3 a call
   into the original's code (the target) */
static struct { uint32_t key, n; uint8_t kind; } ft[512];
static int ft_on = -1;
static void ft_add(int kind, uint32_t key)
{
    if (ft_on <= 0)
        return;
    uint32_t h = (key * 2654435761u >> 23) & 511;
    for (int i = 0; i < 512; i++, h = (h + 1) & 511)
        if (ft[h].n == 0 || (ft[h].key == key && ft[h].kind == kind)) {
            ft[h].key = key, ft[h].kind = (uint8_t)kind, ft[h].n++;
            return;
        }
}
void port_fault_report(unsigned long frames)
{
    if (ft_on < 0)
        ft_on = getenv("PND_FAULTS") != 0;
    if (ft_on <= 0 || !frames)
        return;
    for (int r = 0; r < 12; r++) {
        int b = -1;
        for (int i = 0; i < 512; i++)
            if (ft[i].n && (b < 0 || ft[i].n > ft[b].n))
                b = i;
        if (b < 0)
            break;
        fprintf(stderr, "pnd_faults: kind %d at %08X: %.1f a frame\n", ft[b].kind, ft[b].key, (double)ft[b].n / frames);
        ft[b].n = 0;
    }
    memset(ft, 0, sizeof ft);
}

static void on_fault(int sig, siginfo_t *si, void *ctx)
{
    ucontext_t *uc = ctx;
    last_fault_sig = sig;
    last_fault_rip = UC_PC(uc);
    last_fault_addr = (uint64_t)(uintptr_t)si->si_addr;
    last_fault_rbp = UC_FP(uc);
    fault_count++;
#if !defined(__arm__)
    if (sig == SIGFPE && console_div_by_zero(uc))
        return;
#endif
#if PORT_ENTRY
    {   /* PORT_CHECK: a check's child says where its C faulted (pnd_check.c) */
        extern void pnd_check_child_fault(uint64_t pc, uint64_t addr);
        pnd_check_child_fault(UC_PC(uc), (uint64_t)(uintptr_t)si->si_addr);
    }
#endif
    uint64_t rip = UC_PC(uc);
    uint32_t target = (uint32_t)rip;
#if defined(PORT_NAOMI) || defined(PORT_DC)
#if defined(__arm__)
    if (sig == SIGSEGV && !(uc->uc_mcontext.arm_cpsr & 0x20u) && (uint32_t)(uintptr_t)si->si_addr < port_low_top) {
        extern char __ehdr_start[], etext[];
        if (rip >= (uintptr_t)__ehdr_start && rip < (uintptr_t)etext && low_emulate(uc)) {
            ft_add(1, (uint32_t)rip);
            return;
        }
    }
#else
    if (sig == SIGSEGV && low_log(uc, (uint64_t)(uintptr_t)si->si_addr))
        return;
#endif
#endif
#if defined(__arm__)
    /* Pinedra (local): the game's C given a store queue's or an SH-4 register's console address by interpreted code,
       as an argument or in a word of RAM (0xE0000000-0xE3FFFFFF, 0xFF000000 on: the 3 GB split maps neither, and the
       C's own such addresses are its windows', port.h port_hi). The load or store faults; the register that holds the
       address is moved to its window and the instruction runs again, as do the accesses after it through the same
       register. Only an ARM-state load or store inside the program, whose base (bits 19-16) or index (3-0) register
       holds such an address */
    if (sig == SIGSEGV && !(uc->uc_mcontext.arm_cpsr & 0x20u)) {
        extern char __ehdr_start[], etext[];
        uint32_t pc = (uint32_t)uc->uc_mcontext.arm_pc, fa = (uint32_t)(uintptr_t)si->si_addr;
        if (pc >= (uint32_t)(uintptr_t)__ehdr_start && pc < (uint32_t)(uintptr_t)etext && port_hi(fa) != fa) {
            unsigned long *gr = &uc->uc_mcontext.arm_r0;
            uint32_t ins = *(const uint32_t *)(uintptr_t)pc;
            unsigned rn = (ins >> 16) & 15, rm = ins & 15, cls = (ins >> 25) & 7;
            /* single data transfers (010, 011), the halfword and signed ones (000 with bits 7 and 4), VLDR/VSTR (110) */
            int load_store = cls == 2 || cls == 3 || cls == 6 || (cls == 0 && (ins & 0x90u) == 0x90u);
            if (load_store && rn < 13 && port_hi((uint32_t)gr[rn]) != (uint32_t)gr[rn]) {
                gr[rn] = port_hi((uint32_t)gr[rn]);
                pnd_window_fixes++;
                ft_add(2, pc);
                return;
            }
            if (load_store && (cls == 3 || (cls == 0 && !(ins & 0x00400000u))) && rm < 13 && port_hi((uint32_t)gr[rm]) != (uint32_t)gr[rm]) {
                gr[rm] = port_hi((uint32_t)gr[rm]);
                pnd_window_fixes++;
                ft_add(2, pc);
                return;
            }
        }
    }
    /* Pinedra (local): a branch in ARM state drops bit 1 of the target, so a call to 0x8C02BC7A faults at 0x8C02BC78. The
       call instruction before the return address (blx rm) names the register that still holds the whole address; a tail
       call (bx rm) leaves no such trace, so the next halfword is tried too */
    if (sig == SIGSEGV && (target >> 24 == 0x0C || target >> 24 == 0x8C || target >> 24 == 0xAC)) {
        extern char __ehdr_start[], etext[];
        unsigned long *gr = &uc->uc_mcontext.arm_r0;
        uint32_t lr = (uint32_t)uc->uc_mcontext.arm_lr, ins = 0;
        if (!(lr & 1) && lr >= (uint32_t)(uintptr_t)__ehdr_start + 4 && lr <= (uint32_t)(uintptr_t)etext)
            ins = *(const uint32_t *)(uintptr_t)(lr - 4);
        if ((ins & 0x0FFFFFF0u) == 0x012FFF30u && (ins & 15) < 15 && ((uint32_t)gr[ins & 15] & ~3u) == target)
            target = (uint32_t)gr[ins & 15];
        else if (!port_lookup(PORT_CANON(target)) && port_lookup(PORT_CANON(target + 2)))
            target += 2;
        rip = target;
        port_fault_target = target, port_fault_lr = lr;   /* for PND_PROF */
    }
#endif
    if (sig == SIGSEGV && rip == target && (target >> 24 == 0x0C || target >> 24 == 0x8C || target >> 24 == 0xAC)) {
        const struct port_entry *e = port_lookup(PORT_CANON(target));
        ft_add(3, target);
        if (e) {
            if (trace_calls) {
                char line[120];
                int n = snprintf(line, sizeof line, "call %08X %s\n", target, e->name);
                if (write(2, line, n) < 0)
                    _exit(3);
            }
            uc_jump(uc, (uintptr_t)e->fn);
            return;
        }
        /* a call to an address where functions.txt lists no function: code the decomp has not found yet. The game stops
           here on purpose, so it gets listed and given C instead of running on with a wrong result; PORT_UNLISTED_OK=1
           lets it return 0 and go on (the old behaviour) */
        raw_addr = target;                        /* code no function owns (a jump into the middle of one, a tail): interpreted from the original */
        uc_jump(uc, (uintptr_t)raw_guest_call);
        return;
#if !defined(__arm__)
        if (!getenv("PORT_UNLISTED_OK")) {
            const struct port_entry *n = port_nearest(target);
            char line[200];
            int k = snprintf(line, sizeof line, PORT_NAME ": STOP: call to 0x%08X, where no function is listed (nearest before it: %s); "
                             "list it in functions.txt and give it C\n", target, n ? n->name : "?");
            if (write(2, line, k) < 0)
                _exit(86);
            FILE *f = fopen("unlisted_calls.txt", "a");
            if (f) {
                fprintf(f, "0x%08X %s\n", target, n ? n->name : "?");
                fclose(f);
            }
            _exit(86);
        }
        static uint32_t warned[64];
        int seen = 0;
        for (int i = 0; i < 64 && warned[i]; i++)
            seen |= warned[i] == target;
        if (!seen) {
            for (int i = 0; i < 64; i++)
                if (!warned[i]) { warned[i] = target; break; }
            char line[120];
            int n = snprintf(line, sizeof line, PORT_NAME ": call to 0x%08X (no function there) returns 0\n", target);
            if (write(2, line, n) < 0)
                _exit(3);
        }
        uint64_t *sp = (uint64_t *)(uintptr_t)uc->uc_mcontext.gregs[REG_RSP];
        uc->uc_mcontext.gregs[REG_RIP] = (greg_t)sp[0];
        uc->uc_mcontext.gregs[REG_RSP] += 8;
        uc->uc_mcontext.gregs[REG_RAX] = 0;
        return;
#endif
    }
    report_fault(sig == SIGSEGV ? "memory fault" : sig == SIGILL ? "illegal instruction" : sig == SIGFPE ? "arithmetic fault" : "bus error",
                 rip, (uint64_t)(uintptr_t)si->si_addr);
#if defined(__arm__)
    {   /* Pinedra (local): the ARM registers */
        unsigned long *gr = &uc->uc_mcontext.arm_r0;
        char line[400];
        int n = snprintf(line, sizeof line, "  r0-r12 %lx %lx %lx %lx %lx %lx %lx %lx %lx %lx %lx %lx %lx sp %lx lr %lx\n", gr[0], gr[1], gr[2],
                         gr[3], gr[4], gr[5], gr[6], gr[7], gr[8], gr[9], gr[10], gr[11], gr[12], gr[13], gr[14]);
        if (write(2, line, n) < 0)
            _exit(3);
    }
#endif
    {
        /* where it came from: the word at the stack top (a call to 0 leaves its return address there) and the frame chain */
#if defined(__arm__)
        uint64_t rsp = 0, rbp = 0;
#else
        uint64_t rsp = uc->uc_mcontext.gregs[REG_RSP], rbp = uc->uc_mcontext.gregs[REG_RBP];
#endif
        char line[400];
        int n = snprintf(line, sizeof line, PORT_NAME ": [rsp] %#lx, callers", (unsigned long)(rsp ? *(uint64_t *)rsp : 0));
        for (int i = 0; i < 12 && rbp > 0x1000 && rbp < 0x7fffffffffffull && !(rbp & 3); i++) {
            n += snprintf(line + n, sizeof line - n, " %#lx", (unsigned long)*(uint64_t *)(rbp + 8));
            rbp = *(uint64_t *)rbp;
            if (n > 360)
                break;
        }
        line[n++] = '\n';
        if (write(2, line, n) < 0)
            _exit(3);
    }
    if (interp_icount) {                  /* where the interpreter was: its last addresses and its registers */
        extern void interp_hist_dump(void);
        interp_hist_dump();
    }
    _exit(4);
}

/* the watchdog: when no frame ends for 3 seconds, the game thread reports where it is (a spin on hardware the port
   doesn't give, most often) */
extern unsigned long port_frames;
static pthread_t game_thread;

static volatile int watchdog_answered;
static pid_t game_tid;

static void wd_write(const char *s, int n)
{
    if (write(2, s, (size_t)n) < 0)
        _exit(3);
}

/* SIGUSR1 from the watchdog: the game thread says where it is (its host rip and frame chain; tools/10-port/where.sh
   turns the addresses into functions and lines) */
static void on_watchdog(int sig, siginfo_t *si, void *ctx)
{
    (void)sig;
    (void)si;
    ucontext_t *uc = ctx;
    uint64_t rip = UC_PC(uc), rbp = UC_FP(uc);
    char line[300];
    int n = snprintf(line, sizeof line, PORT_NAME ": watchdog: game thread at rip=%#lx, callers", (unsigned long)rip);
    /* the frame chain, followed only inside the interrupted stack (the game's C keeps no frame pointer everywhere) */
    uint64_t rsp = UC_SP(uc);
#if defined(__arm__)
    rbp = 0;                                    /* no x86 frame chain on ARM */
#endif
    for (int i = 0; i < 12 && rbp >= rsp && rbp < rsp + (8u << 20) && !(rbp & 7); i++) {
        uint64_t ret = *(uint64_t *)(rbp + 8);
        n += snprintf(line + n, sizeof line - n, " %#lx", (unsigned long)ret);
        rbp = *(uint64_t *)rbp;
        if (n > 270)
            break;
    }
    line[n++] = '\n';
    wd_write(line, n);
    watchdog_answered = 1;
}

/* the game thread's blocked and pending signals, from /proc */
static void wd_sigstate(void)
{
    char path[64], buf[2048], out[256];
    snprintf(path, sizeof path, "/proc/self/task/%d/status", (int)game_tid);
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    while (fgets(buf, sizeof buf, f))
        if (!strncmp(buf, "SigBlk:", 7) || !strncmp(buf, "SigPnd:", 7) || !strncmp(buf, "State:", 6)) {
            int n = snprintf(out, sizeof out, PORT_NAME ": watchdog:   game thread %s", buf);
            wd_write(out, n);
        }
    fclose(f);
}

/* the watchdog: when no frame ends for 3 seconds, it logs the state and samples where the game thread is every 2
   seconds (a loop shows as the same few addresses); it does not end the program for that: a frozen game stays to be
   read. It ends it when the core is gone (pnd_vr2_watch) */
static void *watchdog(void *arg)
{
    (void)arg;
    extern void pnd_place(int core, int realtime);
    pnd_place(1, 0);                          /* Pinedra (local): core 1 (ct_speed4.py) */
    extern unsigned long port_vsyncs;
    extern volatile int port_host_depth;
    int port_in_interrupt(void);
    unsigned long last = (unsigned long)-1;
    int still = 0;
    for (;;) {
        sleep(1);
        /* Pinedra (2026-12-19): the core still this program's, no frame stuck on it (pnd_vr2.c) */
        { extern void pnd_vr2_watch(void) __attribute__((weak)); if (pnd_vr2_watch) pnd_vr2_watch(); }
        if (port_frames != last) {
            if (still >= 3) {
                char line[120];
                int n = snprintf(line, sizeof line, PORT_NAME ": watchdog: frames resumed at frame %lu after %d s\n",
                                 port_frames, still);
                wd_write(line, n);
            }
            still = 0;
            last = port_frames;
            continue;
        }
        still++;
        if (still >= 3 && (still - 3) % 2 == 0) {
            char line[200];
            extern unsigned int interp_pc(void), interp_pr(void);
            int n = snprintf(line, sizeof line, PORT_NAME ": watchdog: no frame for %d s (frame %lu, vsyncs %lu, in interrupt %d, "
                             "host depth %d, interpreter at %08X called from %08X, %llu instructions)\n", still, port_frames,
                             port_vsyncs, port_in_interrupt(), (int)port_host_depth, interp_pc(), interp_pr(), interp_icount);
            wd_write(line, n);
            { extern int hw_say(char *, int); char irq[260]; int k = hw_say(irq, sizeof irq); wd_write(irq, k < (int)sizeof irq ? k : (int)sizeof irq - 1); }
            if (still == 3)
                wd_sigstate();
            {
                /* the last fault: the game's calls to console addresses fault on purpose (the dispatch), so a count that
                   climbs by millions a second with one rip is a loop of faults (a division by zero, most often) */
                static unsigned long last_count;
                unsigned long fc = fault_count;
                uint64_t rbp = last_fault_rbp;
                n = snprintf(line, sizeof line, PORT_NAME ": watchdog:   last fault sig %d at rip=%#lx addr %#lx, %lu faults "
                             "since the last sample, callers", last_fault_sig, (unsigned long)last_fault_rip,
                             (unsigned long)last_fault_addr, fc - last_count);
                last_count = fc;
#if defined(__arm__)
                rbp = 0;                         /* Pinedra (local, 2026-12-12): the walk is of x86-64 frames: on the ARM build
                                                    it followed garbage and the watchdog itself faulted, reporting a boot's stall */
#endif
                for (int i = 0; i < 8 && rbp >= 0x20000000ull && rbp < 0x7fffffffffffull && !(rbp & 7); i++) {
                    uint64_t ret = *(volatile uint64_t *)(rbp + 8);
                    n += snprintf(line + n, sizeof line - n, " %#lx", (unsigned long)ret);
                    rbp = *(volatile uint64_t *)rbp;
                    if (n > 180)
                        break;
                }
                if (n > (int)sizeof line - 2)
                    n = (int)sizeof line - 2;
                line[n++] = '\n';
                wd_write(line, n);
            }
            watchdog_answered = 0;
            pthread_kill(game_thread, SIGUSR1);
            sleep(1);
            still++;
            if (!watchdog_answered) {
                n = snprintf(line, sizeof line, PORT_NAME ": watchdog: the game thread did not answer (SIGUSR1 blocked or it is "
                             "stuck in the kernel)\n");
                wd_write(line, n);
                wd_sigstate();
            }
        }
    }
    return 0;
}

/* PORT_PROFILE=<file>: where the program is, 1,000 times a second of the CPU time it uses (SIGPROF), written to <file> as
   8-byte addresses every 4,096 samples; the hot spots are named afterwards from the program's symbols (nm, addr2line).
   Without it nothing is sampled */
static uint64_t prof_buf[4096];
static unsigned prof_n;
static int prof_fd = -1;
static void on_prof(int sig, siginfo_t *si, void *ctx)
{
    (void)sig, (void)si;
    prof_buf[prof_n++] = (uint64_t)UC_PC((ucontext_t *)ctx);
    if (prof_n == 4096) {
        if (write(prof_fd, prof_buf, sizeof prof_buf) < 0)
            prof_fd = -1;
        prof_n = 0;
    }
}

static void start_profile(void)
{
    const char *f = getenv("PORT_PROFILE");
    if (!f || !*f)
        return;
    prof_fd = open(f, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (prof_fd < 0) {
        fprintf(stderr, PORT_NAME ": PORT_PROFILE %s: %s\n", f, strerror(errno));
        return;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_prof;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &sa, 0);
    struct itimerval it = {{0, 1000}, {0, 1000}};
    setitimer(ITIMER_PROF, &it, 0);
    fprintf(stderr, PORT_NAME ": profiling to %s\n", f);
}

static void install_handlers(void)
{
    static char altstack[1 << 20]; /* below 4 GB with the host binary: the vsync runs the game's handler here */
    stack_t ss = {.ss_sp = altstack, .ss_size = sizeof altstack};
    sigaltstack(&ss, 0);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_fault;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;
    sigaction(SIGSEGV, &sa, 0);
    sigaction(SIGBUS, &sa, 0);
    sigaction(SIGILL, &sa, 0);
    sigaction(SIGFPE, &sa, 0);
#if (defined(PORT_NAOMI) || defined(PORT_DC)) && !defined(__arm__)
    sa.sa_sigaction = on_trap;                      /* PORT_LOW_LOG */
    sigaction(SIGTRAP, &sa, 0);
#endif
    sa.sa_sigaction = on_watchdog;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
    sigaction(SIGUSR1, &sa, 0);
    game_thread = pthread_self();
    game_tid = (pid_t)syscall(SYS_gettid);
    pthread_t w;
    pthread_create(&w, 0, watchdog, 0);
    { extern void von_stutter_start(void); von_stutter_start(); }
    { extern void von_mips_start(void); von_mips_start(); }
}

/* --- the unimplemented ---------------------------------------------------------------------------------------------- */

#define SEEN_MAX 4096
static struct {
    const char *name;
    uint32_t addr;
    unsigned long count;
} seen[SEEN_MAX];
static unsigned seen_n;

void port_unimplemented(const char *name, uint32_t addr)
{
    for (unsigned i = 0; i < seen_n; i++)
        if (seen[i].name == name) {
            seen[i].count++;
            return;
        }
    if (seen_n < SEEN_MAX)
        seen[seen_n++] = (typeof(seen[0])){name, addr, 1};
    fprintf(stderr, PORT_NAME ": no C yet for %s (0x%08X)\n", name, addr);
    if (strict)
        exit(5);
}

static void report_unimplemented(void)
{
#if (defined(PORT_NAOMI) || defined(PORT_DC)) && !defined(__arm__)
    low_log_write();
#elif defined(PORT_NAOMI) || defined(PORT_DC)
    if (pnd_low_accesses)
        fprintf(stderr, PORT_NAME ": %lu accesses to the BIOS ROM's first %u KB done by the fault handler\n", pnd_low_accesses, port_low_top >> 10);
#endif
    { extern void interp_prof_write(void); interp_prof_write(); }   /* SH4_PROF (sh4.c) */
    { extern void interp_calls_write(void); interp_calls_write(); } /* SH4_CALLS (sh4.c) */
    { extern void pnd_check_report(void); pnd_check_report(); }      /* PORT_CHECK (pnd_check.c) */
    { extern void pnd_kernel_report(void); pnd_kernel_report(); }    /* PND_NATIVE_KERNEL (pnd_kernel.c) */
    { extern void pnd_nl_report(void); pnd_nl_report(); }            /* PND_NL_CHECK (naomi_nl.c) */
    extern unsigned long port_frames, port_interrupts;
    if (interp_icount)
        fprintf(stderr, PORT_NAME ": %llu instructions interpreted, %lu frames, %lu interrupts\n", interp_icount, port_frames,
                port_interrupts);
    if (!seen_n)
        return;
    fprintf(stderr, PORT_NAME ": %u functions without C were called:\n", seen_n);
    for (unsigned i = 0; i < seen_n; i++)
        fprintf(stderr, "  %08X %-40s %lu\n", seen[i].addr, seen[i].name, seen[i].count);
}

/* --- the game --------------------------------------------------------------------------------------------------------- */

static ucontext_t host_context, game_context;

static void call_console(uint32_t addr, uint32_t arg)
{
    const struct port_entry *e = port_lookup(addr);
    if (!e) {
        const struct port_entry *n = port_nearest(addr);
        fprintf(stderr, PORT_NAME ": no C for the start-up call to 0x%08X (%s), skipped\n", addr, n ? n->name : "?");
        return;
    }
    ((void (*)(uint32_t))e->fn)(arg);
}

void port_bios_install(void);
void port_hw_init(void);
void port_pvr_init(void);
void port_files_init(void);

static void game_main(void)
{
    /* the SH-4's FPSCR as the game runs it: single precision, rounding toward zero, denormals as zero */
    port_fp_set(PORT_FP_GAME(port_fp_get()));
#if PORT_ENTRY
    /* the program's own start code, from its entry point, in the interpreter: load_image has put the machine's state
       there (RAM as the system software left it, the registers) */
    port_hw_init();
    { extern void pnd_check_init(void); pnd_check_init(); }   /* PORT_CHECK (pnd_check.c) */
    { extern void pnd_nl_selftest(void); pnd_nl_selftest(); } /* PND_NL_TEST: a test, then the end (naomi_nl.c) */
#ifdef PORT_STATES
    { extern void state_init(void), sh4_state_go(void); extern int state_load(void); state_init(); if (state_load()) { sh4_state_go(); return; } }     /* save states (state.c) */
#endif
    interp_call(PORT_ENTRY, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    fprintf(stderr, PORT_NAME ": the entry returned\n");
#else
    start_fill();
    port_bios_install();                          /* the boot ROM's system call vectors (bios.c) */
    port_hw_init();                               /* video timing, timers, interrupts (hw.c) */
    call_console(GAME_INITSCT, 0);                /* _INITSCT: the bss cleared, the initial data copied */
    call_console(GAME_INITLIBH, 0);               /* _INITLIBH: the library modules' entries */
    call_console(GAME_MAIN, 0);                   /* what the start code calls: main, or the game's own main loop */
    fprintf(stderr, PORT_NAME ": main returned\n");
#endif
}

void port_prof_write(void);
unsigned long port_fault_count(void) { return fault_count; }   /* Pinedra (local, for PND_STATS) */

static void on_alarm(int sig)
{
    (void)sig;
    port_prof_write();
    { extern void pnd_work_write(void); pnd_work_write(); }    /* Pinedra (local, PND_WORK) */
    { extern void pnd_arm_prof_write(void); pnd_arm_prof_write(); }   /* Pinedra (local, PND_ARM_PROF: aica.c) */
    { extern void pnd_models_report(void); pnd_models_report(); }
    { extern void von_mips_report(void); von_mips_report(); }
    { extern void port_input_report(void); port_input_report(); }
    { extern void pnd_clock_report(void); pnd_clock_report(); }
#if defined(__arm__)
    pnd_div0_report();
#endif
#if defined(PORT_NAOMI) || defined(PORT_DC)
    { extern void naomi_rom_report(void); naomi_rom_report(); }   /* Pinedra (local, NAOMI_LOG_PIO) */
    { extern void naomi_input_flush(void); naomi_input_flush(); } /* Pinedra (local, PND_INPUT_REC) */
#endif
    report_unimplemented();
    { extern int __llvm_profile_write_file(void) __attribute__((weak)); if (__llvm_profile_write_file) __llvm_profile_write_file(); }     /* (tools/profile.sh's build) */
    _exit(0);
}

int main(int argc, char **argv)
{
    setvbuf(stdout, 0, _IONBF, 0);          /* Pinedra (local): a stop's report reaches the log before abort() */
    saved_argv = argv;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--strict"))
            strict = 1;
        else if (!strcmp(argv[i], "--trace-calls"))
            trace_calls = 1;
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc)
            max_seconds = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--data") && i + 1 < argc)
            port_data_dir = argv[++i];
        else if (!strcmp(argv[i], "--screenshot") && i + 2 < argc) {
            extern unsigned long port_shot_frame;
            extern const char *port_shot_file;
            port_shot_frame = strtoul(argv[++i], 0, 10);
            port_shot_file = argv[++i];
        } else if (!strcmp(argv[i], "--screenshot-every") && i + 2 < argc) {
            extern unsigned long port_shot_every;
            extern const char *port_shot_file;
            port_shot_every = strtoul(argv[++i], 0, 10);
            port_shot_file = argv[++i];
        } else if (!strcmp(argv[i], "--keys") && i + 1 < argc) {
            extern const char *port_keys;
            port_keys = argv[++i];
        } else if (!strcmp(argv[i], "--press") && i + 1 < argc) {
            extern unsigned long port_press_frame;
            port_press_frame = strtoul(argv[++i], 0, 10);
        } else if (!strcmp(argv[i], "--vmu") && i + 1 < argc) {
            extern const char *port_vmu_dir;
            port_vmu_dir = argv[++i];
        } else if (!strcmp(argv[i], "--fast")) {
            extern int port_fast;
            port_fast = 1;
        } else if (!strcmp(argv[i], "--headless"))
            port_headless = 1;
        else if (!strcmp(argv[i], "--image") && i + 1 < argc)
            image_path = argv[++i];
        else {
#if PORT_ENTRY
            fprintf(stderr, "usage: " PORT_NAME " --data DIR [--headless] [--seconds N] [--keys FRAME:KEY,...] [--screenshot FRAME FILE.ppm]\n"
                            "               [--screenshot-every N PREFIX]\n"
                            "  DIR: a folder holding the state at the game's entry and the ROMs (port/README-naomi.md)\n");
            return 2;
#endif
            fprintf(stderr, "usage: " PORT_NAME " [--data DIR] [--vmu DIR] [--headless] [--fast] [--strict] [--trace-calls] [--seconds N]\n"
                            "               [--image FILE] [--screenshot FRAME FILE.ppm] [--screenshot-every N PREFIX] [--press FRAME]\n"
                            "  DIR: a folder holding the files of your " PORT_TITLE " disc (1ST_READ.BIN, PACK0.BIN, ...)\n");
            return 2;
        }
    }
    map_machine();
    /* Pinedra (2026-12-19): the start animation, before anything of the game is in the machine (pnd_splash.c: on a
       SPEC VR2 core, unless PND_SPLASH or the settings say no) */
    { extern int pnd_splash(void) __attribute__((weak)); if (pnd_splash) pnd_splash(); }
    load_image();
    install_handlers();
    start_profile();
    if (!port_platform_init())
        return 2;
    port_pvr_init();
#if !PORT_ENTRY
    port_files_init();
#endif
    atexit(report_unimplemented);
    signal(SIGTERM, on_alarm);                  /* Pinedra (local, 2026-12-12): a stop by kill writes the reports (PND_PROF) */
    if (max_seconds) {
        signal(SIGALRM, on_alarm);
        alarm(max_seconds);
    }
    getcontext(&game_context);
    game_context.uc_stack.ss_sp = (void *)(uintptr_t)GAME_STACK;
    game_context.uc_stack.ss_size = GAME_STACK_SIZE;
    game_context.uc_link = &host_context;
    makecontext(&game_context, game_main, 0);
    swapcontext(&host_context, &game_context);
    return 0;
}
