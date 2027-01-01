/* hw.c: the Dreamcast's hardware below the library's C, as far as the game's C reaches it.

   The native build (tools/10-port/native_build.py) turns each load and store the game's C makes at a constant hardware
   register address into a call to port_mmio_r* / port_mmio_w* here; Kamui's kmiReadRegister / kmiWriteRegister (the
   PowerVR's registers by offset) come here too. Registers without a model act as memory: the windows runner.c maps at
   their P2 addresses hold their values.

   Modelled:
   - the system bus's interrupt status (SB_ISTNRM/EXT/ERR, write 1 to clear) and the three interrupt levels it drives
     (IRL 6, 4, 2 by the SB_IML* masks), and the SH-4's timer underflows; an interrupt runs the handler the library's
     exception code would (the table at VBR + 0x200, by INTEVT), with the status register's mask raised to 15, on the
     game's thread: from the tick signal, or when the game lowers its interrupt mask;
   - the video timing: the scan line counter and V-blank in / out at 59.94 Hz;
   - the SH-4's timer unit (TMU 0-2) counting down from the host's clock;
   - DMA: the SH-4's channel 2 to the PowerVR (the tile accelerator's FIFO, texture memory), the PowerVR DMA, G2
     (sound RAM), each done at once with its end interrupt raised shortly after;
   - the store queues: a flush (pref on 0xE0000000-0xE3FFFFFF) sends its 32 bytes where QACR0/1 point;
   - the PowerVR's registers that act: its id, the render start, the tile accelerator's list init and continue
     (pvr.c draws). */
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "port.h"
#include "game.h"

#define REG(a) (*(volatile uint32_t *)(uintptr_t)port_hi(a))
#define REG16(a) (*(volatile uint16_t *)(uintptr_t)port_hi(a))
#define REG8(a) (*(volatile uint8_t *)(uintptr_t)port_hi(a))

/* pvr.c */
void pvr_ta_write(const void *data, uint32_t bytes);
void pvr_ta_list_init(void);
void pvr_ta_list_cont(void);
void pvr_start_render(void);
void pvr_vram_write(uint32_t addr, const void *src, uint32_t bytes, int path32);

static int hw_debug;

/* Pinedra (local, ct_models2.py): the clock's reads counted by the line that asks, at work and in the wait for the
   flip (PND_WORK): each one is a system call on this processor */
int pnd_work_waiting(void);
static unsigned long pnd_clock_n[2][1024];
/* while a translated call is compared with the interpreter (sh4_tr.c), the clock the game's thread sees is one of
   its own, a microsecond a look: both runs then see the same times. 0: the real one */
__thread uint64_t hw_check_ns;
static uint64_t now_ns_at(int line)
{
    if (__builtin_expect(hw_check_ns != 0, 0))
        return hw_check_ns += 1000;
    struct timespec ts;
    pnd_clock_n[pnd_work_waiting() != 0][line & 1023]++;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
#define now_ns() now_ns_at(__LINE__)
static unsigned long long tick_why[5], tick_signals;   /* Pinedra (local, 2026-12-12): the ticker's wake-ups by why it polled */
void pnd_clock_report(void)
{
    extern unsigned long pnd_polls, pnd_due_polls, pnd_due_hits;
    fprintf(stderr, "pnd_clock: the ticker woke %llu times polling for a frame on the core, %llu for the fields, %llu for "
            "a timer's interrupt, %llu for a time already past, %llu idle (to its next time); %llu signals to the game thread\n",
            tick_why[0], tick_why[1], tick_why[2], tick_why[3], tick_why[4], tick_signals);
    fprintf(stderr, "pnd_clock: %lu ticks taken by the game thread itself; a DMA's end asked for and not there %lu times, "
            "there after the tick %lu times\n", pnd_polls, pnd_due_polls, pnd_due_hits);
    for (int l = 0; l < 1024; l++)
        if (pnd_clock_n[0][l] + pnd_clock_n[1][l])
            fprintf(stderr, "pnd_clock: hw.c line %d: %lu reads at work, %lu in the wait\n", l, pnd_clock_n[0][l], pnd_clock_n[1][l]);
}

/* --- interrupts -------------------------------------------------------------------------------------------------- */

static volatile uint32_t ist_nrm, ist_ext, ist_err;
static volatile int in_interrupt;
int port_in_interrupt(void) { return in_interrupt; }   /* runner.c's watchdog */
volatile int port_host_depth; /* > 0 while host code that must not be interrupted runs (port_host_fp_enter) */

/* events due later: a bit of SB_ISTNRM raised at a time */
#define DUE_MAX 64
static struct { uint64_t at; int bit; } due[DUE_MAX];
static volatile int ndue;

void hw_raise(int bit)
{
    __atomic_or_fetch(&ist_nrm, 1u << bit, __ATOMIC_SEQ_CST);
}

/* taken back (the Dreamcast's drive: its ROM call for a transfer's end does it, dc_disc.c) */
void hw_unraise(int bit) { __atomic_and_fetch(&ist_nrm, ~(1u << bit), __ATOMIC_SEQ_CST); }

void hw_raise_ext(int bit)
{
    __atomic_or_fetch(&ist_ext, 1u << bit, __ATOMIC_SEQ_CST);
}

/* SB_ISTERR bit: the hardware's errors (the TA's parameter overflow, pvr.c) */
void hw_raise_err(int bit)
{
    __atomic_or_fetch(&ist_err, 1u << bit, __ATOMIC_SEQ_CST);
}

static volatile int tick_busy;            /* Pinedra (local, ct_speed12.py): the tick's body runs (a signal's or
                                             pnd_hw_poll's): a signal arriving meanwhile is dropped */

/* raise SB_ISTNRM bit after us microseconds of the host's time (the console's DMA and rendering take time; the code that
   starts them sets up its waiting after the start). Pinedra (local, 2026-12-12): the list kept from the tick's signal
   (run_due) by tick_busy, not by the signal mask: two system calls at every DMA and every list's end were 2 % of the
   game thread on the A9. A tick that comes meanwhile is dropped and sent again by the ticker 250 us later. Only the game
   thread (and its signal's handler) calls this */
void hw_raise_later(int bit, unsigned us)
{
    { extern void pnd_ev(int what, int arg); pnd_ev(13, bit); }     /* Pinedra (local, ct_speed13.py, PND_EVLOG) */
    const int was = tick_busy;
    tick_busy = 1;
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
    if (ndue < DUE_MAX) {
        due[ndue].at = now_ns() + (uint64_t)us * 1000u;
        due[ndue].bit = bit;
        __atomic_thread_fence(__ATOMIC_RELEASE);   /* Pinedra (local): seen by the ticker thread's check */
        ndue++;
    } else
        hw_raise(bit);
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
    tick_busy = was;
}

static void run_due(uint64_t t)
{
    for (int i = 0; i < ndue;)
        if (due[i].at <= t) {
            hw_raise(due[i].bit);
            due[i] = due[--ndue];
        } else
            i++;
}

#ifdef PORT_DC
/* 2026-12-28, the Dreamcast version: the end of a texture's or the disc's DMA (bits 19, 14) reaches the game at its next safe point, not at the
   ticker's next turn up to 4 ms later: the loads are some hundred such transfers, each waited for. Only when two V-blanks
   have gone by without a render's start, so that nothing changes in play; in the title's block always: its film reads the disc all the time and
   dropped three times as many pictures without. PND_DUE_SAFE=0: as before */
int von_block_is_title(void);                    /* von_blocks.c */
unsigned long render_vsync;                      /* port_vsyncs at the last STARTRENDER */
extern unsigned long port_vsyncs;
void hw_due_now(void)
{
    static int on = -1;
    if (!ndue || in_interrupt || tick_busy || (port_vsyncs - render_vsync < 2 && !von_block_is_title())) return;
    if (on < 0) on = !(getenv("PND_DUE_SAFE") && atoi(getenv("PND_DUE_SAFE")) == 0);
    if (!on) return;
    tick_busy = 1;                               /* (the list kept from the tick's signal, as in hw_raise_later) */
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
    const uint64_t t = now_ns();
    for (int i = 0; i < ndue;)
        if ((due[i].bit == 19 || due[i].bit == 14) && due[i].at <= t) { hw_raise(due[i].bit); due[i] = due[--ndue]; }
        else i++;
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
    tick_busy = 0;
}
#elif defined(PORT_HOTD2A)
/* 2026-12-30, arcade House of the Dead 2: the same for the ROM board's DMA (bit 14). Its streets come in while its films run, 4 KB at a time, each waited for: 430 to 800 us from one
   to the next, 8 of them the copying, so that a load of picture 7 on the PC came at picture 176 and the burning car stood before a black background. PND_DUE_SAFE=0: as before.
   And the end of the lists' own (bit 19): the game heard of it up to 4 ms late, after the V-blank it had made in time, and waited for the next one: 799 of 1,027 late pictures in chapter 1.
   PND_DUE_LISTS=0: that one as before */
void hw_due_now(void)
{
    static int on = -1; static uint32_t which;
    if (!ndue || in_interrupt || tick_busy) return;
    if (on < 0) {
        const char *l = getenv("PND_DUE_LISTS");
        on = !(getenv("PND_DUE_SAFE") && atoi(getenv("PND_DUE_SAFE")) == 0); which = 1u << 14 | (l && !atoi(l) ? 0 : 1u << 19);
    }
    if (!on) return;
    uint32_t have = 0;
    for (int i = 0; i < ndue; i++) have |= which >> due[i].bit & 1;
    if (!have) return;
    tick_busy = 1;
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
    const uint64_t t = now_ns();
    for (int i = 0; i < ndue;)
        if ((which >> due[i].bit & 1) && due[i].at <= t) { hw_raise(due[i].bit); due[i] = due[--ndue]; }
        else i++;
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
    tick_busy = 0;
}
#endif

/* SB_ISTNRM as read: bit 30 any external, bit 31 any error */
static uint32_t istnrm_value(void)
{
    return ist_nrm | (ist_ext ? 0x40000000u : 0) | (ist_err ? 0x80000000u : 0);
}

/* the timer unit's state (below), for its interrupts */
static int tmu_pending(int *evt, int *level);

/* the highest-level interrupt asking, and its INTEVT code; 0 if none */
static int pending_level(int *evt)
{
    static const struct { int level, evt; uint32_t nrm, ext, err; } irl[3] = {
        {6, 0x320, 0xA05F6930u, 0xA05F6934u, 0xA05F6938u},
        {4, 0x360, 0xA05F6920u, 0xA05F6924u, 0xA05F6928u},
        {2, 0x3A0, 0xA05F6910u, 0xA05F6914u, 0xA05F6918u},
    };
    int best = 0, tevt, tlevel;
    for (int i = 0; i < 3; i++)
        if ((ist_nrm & REG(irl[i].nrm)) || (ist_ext & REG(irl[i].ext)) || (ist_err & REG(irl[i].err))) {
            best = irl[i].level;
            *evt = irl[i].evt;
            break;
        }
    if (tmu_pending(&tevt, &tlevel) && tlevel > best) {
        best = tlevel;
        *evt = tevt;
    }
    return best;
}

unsigned long port_interrupts;
/* Pinedra (local, 2026-12-12): ticks and interrupts by INTEVT code, for PND_STATS (port_irq_report) */
static unsigned long irq_by_evt[64], ticks_run, ticks_dropped;
void port_irq_report(unsigned long frames)
{
    if (!frames)
        return;
    char line[600];
    int n = snprintf(line, sizeof line, "pnd_irq: a frame %.1f ticks (%.1f dropped), interrupts", (double)ticks_run / frames,
                     (double)ticks_dropped / frames);
    for (int i = 0; i < 64 && n < (int)sizeof line - 40; i++)
        if (irq_by_evt[i])
            n += snprintf(line + n, sizeof line - n, " %03X %.1f", 0x200 + i * 32, (double)irq_by_evt[i] / frames);
    fprintf(stderr, "%s\n", line);
    memset(irq_by_evt, 0, sizeof irq_by_evt);
    ticks_run = ticks_dropped = 0;
}
void interp_save(void);
void interp_restore(void);
unsigned int interp_get_vbr(void);
void port_game_irq(int evt);           /* game.c */

/* run the handlers of the interrupts the status register lets through, one after another */
extern int pnd_check_child;                  /* a check's child (pnd_check.c, PORT_CHECK) takes no interrupts */
/* for the watchdog: what keeps an interrupt from the game */
int hw_say(char *to, int n)
{
    int evt = 0, level = pending_level(&evt);
    return snprintf(to, (size_t)n, "sr %08X, ist %08X, masks 2: %08X 4: %08X 6: %08X, pending level %d event %03X, host depth %d, vbr %08X\n", port_sr, ist_nrm,
                    REG(0xA05F6910u), REG(0xA05F6920u), REG(0xA05F6930u), level, evt, port_host_depth, PORT_ENTRY ? interp_get_vbr() : 0);
}
void hw_deliver(void)
{
    if (in_interrupt || port_host_depth || pnd_check_child)
        return;
    for (int guard = 0; guard < 32; guard++) {
        if (port_sr & 0x10000000)
            return;
        int evt = 0, level = pending_level(&evt);
        if (level <= ((port_sr >> 4) & 15))
            return;
        /* the table the exception code goes by: at the vector base + 0x200, a handler for each INTEVT code. A program run
           from its own entry point (PORT_ENTRY) fills the table its system software left (a NAOMI BIOS: 0x0C000200, the
           same layout), and its handlers have no C: they run in the interpreter, called as the dispatcher calls them */
        uint32_t vbr = PORT_ENTRY ? interp_get_vbr() : 0x8C000000u;
        uint32_t handler = REG(PORT_CANON(vbr) + 0x200u + (((uint32_t)evt - 0x200u) >> 3));
        const struct port_entry *e = handler ? port_lookup(PORT_CANON(handler)) : 0;
        void *fn = e ? e->fn : 0;
        int interpreted = !fn && PORT_ENTRY && (handler & 0x1C000000u) == 0x0C000000u;
#ifdef GAME_DEFAULT_HANDLER
        if ((!fn || (handler & 0x00FFFFFFu) == (GAME_DEFAULT_HANDLER & 0x00FFFFFFu)) && (evt == 0x320 || evt == 0x360 || evt == 0x3A0))
            fn = (void *)port_game_irq;          /* no handler in the table: game.c runs Kamui's and the vertical blank chain */
#endif
        if (!fn && !interpreted) {
            static int warned;
            if (!warned++)
                fprintf(stderr, PORT_NAME ": interrupt %03X with no handler (%08X)\n", evt, handler);
            return;
        }
        in_interrupt = 1;
        int sr = port_sr;
        unsigned csr = port_fp_get();
        port_fp_set(PORT_FP_GAME(csr));   /* the game's float rules */
        port_sr = (sr & ~0xF0) | 0xF0;                         /* the exception code's mask: 15 */
        REG(0xFF000028u) = (uint32_t)evt;                      /* INTEVT */
        REG(GAME_INTEVT_COPY) = (uint32_t)evt;                 /* where the game's exception code keeps it (game.h) */
        port_interrupts++;
        irq_by_evt[(((uint32_t)evt - 0x200u) >> 5) & 63]++;
        interp_save();                                         /* the interpreter may be waiting on a host function: its registers survive the handler */
        { extern void pnd_ev(int what, int arg); pnd_ev(8, evt); }     /* Pinedra (local, ct_speed13.py, PND_EVLOG) */
        { extern void pnd_ev(int what, int arg); pnd_ev(10, (int)(ist_nrm & 0xFFFF)); }     /* Pinedra (local, ct_speed13.py, PND_EVLOG) */
        { extern void pnd_ev(int what, int arg); pnd_ev(11, (int)(ist_nrm >> 16)); }     /* Pinedra (local, ct_speed13.py, PND_EVLOG) */
        if (interpreted)
            interp_call(handler, evt, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        else
            ((void (*)(int))fn)(evt);
        { extern void pnd_ev(int what, int arg); pnd_ev(9, evt); }     /* Pinedra (local, ct_speed13.py, PND_EVLOG) */

        { extern void pnd_work_irq(void); pnd_work_irq(); }    /* Pinedra (local, PND_WORK) */
        interp_restore();
        port_sr = sr;
        port_fp_set(csr);
        in_interrupt = 0;
    }
}

/* the interrupt that hw_irq_ready says is there: its code, in INTEVT, for the game's own exception code to run (sh4.c, the Dreamcast version) */
int hw_irq_take(void)
{
    int evt = 0;
    pending_level(&evt);
    REG(0xFF000028u) = (uint32_t)evt;
    port_interrupts++;
    irq_by_evt[(((uint32_t)evt - 0x200u) >> 5) & 63]++;
    { extern void pnd_ev(int what, int arg); pnd_ev(8, evt); }
    return evt;
}

/* Pinedra (local, 2026-12-12): whether hw_deliver, called now with port_host_depth 0, would run a handler (the
   interpreter's safe point asks first: it saved and restored its whole state around every call, 2.8 % of the arcade
   game's thread in memcpy alone) */
int hw_irq_ready(void)
{
    int evt = 0;
    return !in_interrupt && !pnd_check_child && !(port_sr & 0x10000000) && pending_level(&evt) > ((port_sr >> 4) & 15);
}

/* the game lowered its interrupt mask (shim.c's port_set_imask, port_set_cr): what was held back runs now */
void port_imask_lowered(void) { hw_deliver(); }

/* --- video timing ------------------------------------------------------------------------------------------------ */

#define FRAME_NS 16683333ull          /* 59.94 Hz */
#define LINES 263u                     /* per field */
#define VBLANK_IN_LINE 240u            /* the picture's end: V-blank in */
#define VBLANK_OUT_LINE 21u            /* V-blank out */
static uint64_t t0;
unsigned long port_vsyncs;

static uint32_t scanline_at(uint64_t t, uint32_t *field)
{
    uint64_t f = (t - t0) / FRAME_NS, in = (t - t0) % FRAME_NS;
    if (field)
        *field = (uint32_t)(f & 1);
    return (uint32_t)(in * LINES / FRAME_NS);
}

/* SPG_STATUS: scan line (0-9), field (10), blank (11), H-sync (12), V-sync (13) */
static uint32_t spg_status(void)
{
    uint32_t field, line = scanline_at(now_ns(), &field);
    uint32_t v = line | field << 10;
    if (line >= VBLANK_IN_LINE || line < VBLANK_OUT_LINE)
        v |= 1u << 11 | 1u << 13;
    return v;
}

/* --- the timer unit ---------------------------------------------------------------------------------------------- */

#define TMU 0xFFD80000u
static struct tmu {
    int running;
    uint32_t base_cnt;     /* the count when it (re)started */
    uint64_t base_t;
    uint64_t unf_seen;     /* underflows already flagged */
} tmu[3];

static uint32_t tmu_rate(int ch)
{
    static const uint32_t div[8] = {4, 16, 64, 256, 1024, 1024, 1024, 1024};
    return 50000000u / div[REG16(TMU + 0x10 + ch * 12) & 7];
}

/* the channel's count at time t; *unf the underflows since its start */
static uint32_t tmu_count_at(int ch, uint64_t t, uint64_t *unf)
{
    struct tmu *m = &tmu[ch];
    *unf = 0;
    if (!m->running)
        return m->base_cnt;
    uint64_t ticks = (t - m->base_t) * tmu_rate(ch) / 1000000000ull;
    if (ticks <= m->base_cnt)
        return m->base_cnt - (uint32_t)ticks;
    uint64_t period = (uint64_t)REG(TMU + 0x08 + ch * 12) + 1, past = ticks - m->base_cnt - 1;
    *unf = 1 + past / period;
    return (uint32_t)(REG(TMU + 0x08 + ch * 12) - past % period);
}

/* the channel's count now; *unf the underflows since its start */
static uint32_t tmu_count(int ch, uint64_t *unf)
{
    return tmu_count_at(ch, now_ns(), unf);
}

static void tmu_update_flags_at(uint64_t t)
{
    for (int ch = 0; ch < 3; ch++) {
        uint64_t unf;
        tmu_count_at(ch, t, &unf);
        if (unf > tmu[ch].unf_seen) {
            tmu[ch].unf_seen = unf;
            REG16(TMU + 0x10 + ch * 12) |= 0x100;  /* UNF */
        }
    }
}

static void tmu_update_flags(void)
{
    tmu_update_flags_at(now_ns());
}

/* Pinedra (local), for the ticker thread: a channel whose interrupt is enabled has underflowed since the tick saw it */
static int tmu_due(uint64_t t)
{
    for (int ch = 0; ch < 3; ch++) {
        uint64_t unf;
        if (!tmu[ch].running || !(REG16(TMU + 0x10 + ch * 12) & 0x20))
            continue;
        tmu_count_at(ch, t, &unf);
        if (unf > tmu[ch].unf_seen)
            return 1;
    }
    return 0;
}

static int tmu_pending(int *evt, int *level)
{
    int best = 0;
    uint16_t ipra = REG16(0xFFD00004u);
    for (int ch = 0; ch < 3; ch++) {
        uint16_t tcr = REG16(TMU + 0x10 + ch * 12);
        int lv = (ipra >> (12 - 4 * ch)) & 15;
        if ((tcr & 0x120) == 0x120 && lv > best) {  /* UNF with UNIE */
            best = lv;
            *evt = 0x400 + 0x20 * ch;
        }
    }
    *level = best;
    return best;
}

static void tmu_start_stop(uint8_t tstr)
{
    for (int ch = 0; ch < 3; ch++) {
        int on = (tstr >> ch) & 1;
        if (on && !tmu[ch].running) {
            tmu[ch].running = 1;
            tmu[ch].base_cnt = REG(TMU + 0x0C + ch * 12);
            tmu[ch].base_t = now_ns();
            tmu[ch].unf_seen = 0;
        } else if (!on && tmu[ch].running) {
            uint64_t unf;
            tmu[ch].base_cnt = tmu_count(ch, &unf);
            tmu[ch].running = 0;
        }
    }
}

static uint32_t tmu_read(uint32_t a, int size)
{
    uint32_t off = a - TMU;
    if (off == 0x0C || off == 0x18 || off == 0x24) {
        uint64_t unf;
        return tmu_count((int)(off - 0x0C) / 12, &unf);
    }
    if (off == 0x10 || off == 0x1C || off == 0x28)
        tmu_update_flags();
    return size == 1 ? REG8(a) : size == 2 ? REG16(a) : REG(a);
}

static void tmu_write(uint32_t a, uint32_t v, int size)
{
    uint32_t off = a - TMU;
    if (off == 0x04) {
        REG8(a) = (uint8_t)v;
        tmu_start_stop((uint8_t)v);
        return;
    }
    if (off == 0x0C || off == 0x18 || off == 0x24) {
        int ch = (int)(off - 0x0C) / 12;
        REG(a) = v;
        tmu[ch].base_cnt = v;
        tmu[ch].base_t = now_ns();
        tmu[ch].unf_seen = 0;
        return;
    }
    if (size == 1)
        REG8(a) = (uint8_t)v;
    else if (size == 2)
        REG16(a) = (uint16_t)v;
    else
        REG(a) = v;
}

/* --- the buses: where a DMA or a store queue's bytes go ------------------------------------------------------------ */

/* a system address (any mirror) as the host pointer to its RAM, or 0 */
static void *ram_ptr(uint32_t a)
{
    uint32_t p = a & 0x1FFFFFFF;
    if (p >= 0x0C000000u && p < 0x10000000u)
        return (void *)(uintptr_t)PORT_CANON(p);
    return 0;
}

/* bytes written to address a of the system bus (a DMA's destination, a store queue's) */
static void bus_write(uint32_t a, const void *src, uint32_t n)
{
    uint32_t p = a & 0x1FFFFFFF;
    void *r = ram_ptr(a);
    if (r) {
        memcpy(r, src, n);
    } else if (p >= 0x10000000u && p < 0x10800000u) {          /* the tile accelerator's polygon FIFO */
        pvr_ta_write(src, n);
    } else if (p >= 0x12000000u && p < 0x12800000u) {
        pvr_ta_write(src, n);
    } else if (p >= 0x10800000u && p < 0x11000000u) {          /* the converter for video (dc_yuv.c) */
#ifdef PORT_DC
        { extern void dc_yuv_put(const uint8_t *p, uint32_t bytes); dc_yuv_put(src, n); }
#else
        static int warned;
        if (!warned++)
            fprintf(stderr, PORT_NAME ": YUV converter input ignored\n");
#endif
    } else if (p >= 0x11000000u && p < 0x12000000u) {          /* texture memory through the TA: LMMODE0 picks the path */
        pvr_vram_write(p & PORT_VRAM_MASK, src, n, REG(0xA05F6884u) & 1);
    } else if (p >= 0x13000000u && p < 0x14000000u) {
        pvr_vram_write(p & PORT_VRAM_MASK, src, n, REG(0xA05F6888u) & 1);
    } else if (p >= 0x04000000u && p < 0x05000000u) {           /* video memory, 64-bit path */
        pvr_vram_write(p & PORT_VRAM_MASK, src, n, 0);
    } else if (p >= 0x05000000u && p < 0x06000000u) {           /* 32-bit path */
        pvr_vram_write(p & PORT_VRAM_MASK, src, n, 1);
    } else if (p >= 0x00800000u && p < 0x00800000u + PORT_ARAM_SIZE) {   /* sound RAM */
        memcpy((void *)(uintptr_t)(0xA0000000u | p), src, n);
    } else {
        static int warned;
        if (warned++ < 8)
            fprintf(stderr, PORT_NAME ": %u bytes to bus address %08X dropped\n", n, a);
    }
}

/* for host code that writes where the library's store queues would (nlib.c's model kernel) */
void hw_bus_write(uint32_t a, const void *src, uint32_t n) { bus_write(a, src, n); }

/* port_prefetch (shim.c): a store queue's flush. The SH-4 has two store queues of 32 bytes, SQ0 and SQ1, picked by
   address bit 5 whatever the other bits; a flush sends the queue's contents, and the queue keeps them. The NAOMI library
   counts on that: closing a shadow volume (the code before nlMvSendTriangle) flushes both queues again at the next
   address without storing to them, so the last triangle goes out once more after the closing headers. Here the area is
   memory (runner.c), so each queue is modelled on it: a word the game stored since the last flush of that block is the
   game's; a word it did not store (still the marker the flush leaves) is the queue's kept word. With the area as plain
   memory, those flushes sent stale bytes, the opaque modifier list went 32 bytes out of step, its end of list was read
   as data, the translucent list's end never came, and Kamui gave up the frame (the recorded stalls in the race).
   A page's words become markers at the first flush in it, and the next page's with it (a block flushed first thing in a
   page was then marked before), all but the block being flushed and the blocks either side of it (the other queue's,
   which may hold stores not yet flushed); only the pages the game touches take memory.

   PORT_DEBUG_SQ: a flush into the opaque modifier list whose first word is a parameter kind no game writes there (types 2,
   3 and 6) is logged with its destination, its words and the host call stack (tools/10-port/where.sh names them) */
#include <execinfo.h>
#define SQ_MARK 0x7FA5C3E1u
#define SQ_BASE 0xE0000000u
#define SQ_SIZE 0x04000000u
uint32_t hw_sq_kept[2][8];             /* (not static: the translator's SH4_SQ_INLINE stores here) */
/* a page of the area marked (not static: pnd_kernel.c asks; one more, always set, past the last) */
uint8_t hw_sq_page_ready[(SQ_SIZE >> 12) + 1] = { [SQ_SIZE >> 12] = 1 };
#define sq_page_ready hw_sq_page_ready

static void sq_mark_page(uint32_t page, uint32_t keep)
{
    if (page >= (SQ_SIZE >> 12) || sq_page_ready[page])
        return;
    uint32_t *w = (uint32_t *)(uintptr_t)port_hi(SQ_BASE + (page << 12));
    for (uint32_t i = 0; i < 1024; i++) {
        uint32_t at = SQ_BASE + (page << 12) + i * 4;
        if (at - keep >= 96)                      /* the flushed block and its neighbours hold the game's stores */
            w[i] = SQ_MARK;
    }
    sq_page_ready[page] = 1;
}

/* Pinedra (local, ct_shadow.py): the interpreter's stores into a queue (any address of the queue's: bit 5 the queue,
   bits 4-2 the word) are the queue's words themselves, marked until its next flush; a flush the interpreter makes takes
   the marked words from the queue whatever lies at the flush's address */
uint32_t hw_sq_fresh[2];
static int sq_from_interp;
void hw_sq_store(uint32_t a, uint32_t v)
{
    uint32_t k = (a >> 5) & 1, i = (a & 31) >> 2;
    hw_sq_kept[k][i] = v;
    hw_sq_fresh[k] |= 1u << i;
}
void hw_sq_flush(uint32_t a);
/* Pinedra (local): PND_NATIVE_KERNEL=check (pnd_kernel.c) notes the flushes of the translated and the native run of a
   call here, and sends the native run's on to hw_sq_flush_real */
void (*hw_sq_flush_hook)(uint32_t a);
void hw_sq_flush_real(uint32_t a)
{
    sq_from_interp = 1;
    hw_sq_flush(a);
    sq_from_interp = 0;
}
/* (2026-12-27) no C of the game's stores into the queues' area here, only the interpreter and translated code
   (hw_sq_store and its like), so the queue's words are hw_sq_kept's and the area needs no markers (they were a write to
   32 bytes of a 64 MB area a vertex) */
void pvr_ta_write32(const uint32_t *w);
static void bus_write(uint32_t a, const void *src, uint32_t n);
static void hw_sq_flush_von(uint32_t a)
{
    uint32_t k = (a >> 5) & 1, qacr = REG(0xFF000038u + k * 4) & 0x1C;
    hw_sq_fresh[k] = 0;
    if (__builtin_expect(qacr == 0x10 && !(a & 0x01800000u), 1)) {
        pvr_ta_write32(hw_sq_kept[k]);
        return;
    }
    uint32_t out[8];
    memcpy(out, hw_sq_kept[k], 32);
    bus_write((qacr << 24) | (a & 0x03FFFFE0u), out, 32);
}
void hw_sq_flush_interp(uint32_t a)
{
    if (__builtin_expect(hw_sq_flush_hook != 0, 0)) {
        hw_sq_flush_hook(a);
        return;
    }
    hw_sq_flush_von(a);
}

void pvr_ta_write32(const uint32_t *w);   /* pvr.c */
static int sq_debug = -1;                   /* PORT_DEBUG_SQ (below) */

/* Pinedra (local, pnd_kernel.c): a flush of the interpreter's whose eight words were all stored since the last takes
   hw_sq_flush's first way below (to pvr_ta_write32) when both queues' QACR say the TA, PORT_DEBUG_SQ is off, the check's
   hook is not set (hw_sq_ta_direct) and the address has bits 25-23 clear; with bit 25 set (the polygon FIFO's mirror at
   0x12000000) the second way's bus_write gives the block to pvr_ta_write, the same for a vertex, and leaves the queue and
   the markers as the first. A caller that sends such a block to the TA itself leaves the queue as those ways do (its
   words kept, none fresh) and the area's markers as they do (hw_sq_mark_pages for the block's page and the next when
   they are not marked, then the block's own). With both QACRs at system RAM (area 3: the game's vertex buffers) the
   second way's bus_write copies the block into RAM at 0x0C000000 | its address's bits 25-5, which such a caller does
   itself the same way: hw_sq_ta_direct is then 2 */
int hw_sq_ta_direct(void)
{
    if (sq_debug < 0)
        sq_debug = getenv("PORT_DEBUG_SQ") != 0;
    if (hw_sq_flush_hook || sq_debug)
        return 0;
    const uint32_t q0 = REG(0xFF000038u) & 0x1C, q1 = REG(0xFF00003Cu) & 0x1C;
    return q0 == 0x10 && q1 == 0x10 ? 1 : q0 == 0x0C && q1 == 0x0C ? 2 : 0;
}
void hw_sq_mark_pages(uint32_t a)
{
    uint32_t page = ((a & ~31u) - SQ_BASE) >> 12;
    sq_mark_page(page, 0);
    sq_mark_page(page + 1, 0);
}
/* a digest of the store queues' state (the words, which are fresh, the area and its pages' marks): PND_TADUMP's frames
   print it (pvr.c), so that two runs are compared on it too. Pinedra (local, 2026-12-12): after the model kernel's worker
   (pnd_kernel.c), which writes the marks of its runs' blocks */
void pnd_models_wait(void);
unsigned long long hw_sq_digest(void)
{
    pnd_models_wait();
    unsigned long long h = 0xCBF29CE484222325ull;
    const uint32_t *w = (const uint32_t *)(uintptr_t)port_hi(SQ_BASE);
    for (uint32_t p = 0; p < (SQ_SIZE >> 12); p++)
        if (sq_page_ready[p]) {
            h = (h ^ p) * 0x100000001B3ull;
            for (uint32_t i = 0; i < 1024; i++)
                h = (h ^ w[(p << 10) + i]) * 0x100000001B3ull;
        }
    for (int k = 0; k < 2; k++) {
        h = (h ^ hw_sq_fresh[k]) * 0x100000001B3ull;
        for (int i = 0; i < 8; i++)
            h = (h ^ hw_sq_kept[k][i]) * 0x100000001B3ull;
    }
    return h;
}
/* Pinedra (local, 2026-12-12): PND_WORKER_VERIFY (pnd_kernel.c) sets it: each flush first tells the worker's check
   where the area is read (a block of a run the worker may not have marked yet is counted there) */
int hw_sq_watch;
void pnd_models_area_read(uint32_t a);
void hw_sq_flush(uint32_t a)
{
    a = port_lo(a);                         /* the console's address (a 32-bit ARM build passes its window's) */
    if (__builtin_expect(hw_sq_watch, 0))
        pnd_models_area_read(a);
    uint32_t qacr = REG(0xFF000038u + ((a >> 5) & 1) * 4);
    uint32_t dest = ((qacr & 0x1C) << 24) | (a & 0x03FFFFE0u);
    uint32_t page = ((a & ~31u) - SQ_BASE) >> 12, k = (a >> 5) & 1;
    sq_mark_page(page, sq_from_interp ? 0 : (a & ~31u) - 32);       /* (the interpreter's: the whole page) */
    sq_mark_page(page + 1, sq_from_interp ? 0 : (a & ~31u) - 32);
    uint32_t *m = (uint32_t *)(uintptr_t)port_hi(a & ~31u), out[8];
    if (sq_debug < 0)
        sq_debug = getenv("PORT_DEBUG_SQ") != 0;
    /* Pinedra (local, 2026-12-12): every word of the queue stored by the interpreter or translated code since its last
       flush, for the TA's polygon FIFO (the model kernel's vertices, nearly all flushes): the words are the queue's as the
       loop below takes them and the markers are left as it leaves them, and the block goes to the TA without bus_write's
       way there (pvr_ta_write32: the same as pvr_ta_write for 32 bytes) */
    if (sq_from_interp && hw_sq_fresh[k] == 0xFFu && (dest & 0x1F800000u) == 0x10000000u && sq_debug == 0) {
        for (int i = 0; i < 8; i++)
            m[i] = SQ_MARK;
        hw_sq_fresh[k] = 0;
        pvr_ta_write32(hw_sq_kept[k]);
        return;
    }
    for (int i = 0; i < 8; i++) {
        out[i] = m[i] == SQ_MARK || (sq_from_interp && ((hw_sq_fresh[k] >> i) & 1)) ? hw_sq_kept[k][i] : m[i];
        hw_sq_kept[k][i] = out[i];
        m[i] = SQ_MARK;
    }
    hw_sq_fresh[k] = 0;
    static int logged;
    /* only into the opaque modifier list's buffer (the NAOMI library's list pointers, game.h): from the lowest its pointer
       has been to the lowest the translucent list's has been. A sprite's second half starts with a float in any list */
    static uint32_t base1 = 0xFFFFFFFFu, base2 = 0xFFFFFFFFu;
    if (sq_debug > 0 && GAME_NL_LIST_PTRS) {
        uint32_t arr = REG(GAME_NL_LIST_PTRS);
        uint32_t p1 = arr ? REG(arr + 4) & 0x1FFFFFFFu : 0, p2 = arr ? REG(arr + 8) & 0x1FFFFFFFu : 0;
        if (p1 && p1 < base1)
            base1 = p1;
        if (p2 && p2 < base2)
            base2 = p2;
    }
    if (sq_debug > 0 && logged < 200 && dest >= base1 && dest < base2) {
        int type = (int)(out[0] >> 29);
        if (type == 2 || type == 3 || type == 6) {
            void *bt[8];
            int n = backtrace(bt, 8);
            char line[400];
            int c = snprintf(line, sizeof line, PORT_NAME ": sq: flush %08X -> %08X:", a, dest);
            for (int i = 0; i < 8; i++)
                c += snprintf(line + c, sizeof line - c, " %08X", out[i]);
            c += snprintf(line + c, sizeof line - c, " | callers");
            for (int i = 1; i < n && c < (int)sizeof line - 20; i++)
                c += snprintf(line + c, sizeof line - c, " %p", bt[i]);
            fprintf(stderr, "%s\n", line);
            logged++;
        }
    }
    bus_write(dest, out, 32);
}

/* channel 2 to the PowerVR: SAR2 (0xFFA00020) the source, SB_C2DSTAT the destination, SB_C2DLEN the length */
void pnd_models_wait(void);              /* Pinedra (local, ct_models.py): the worker's strips in their places first */
static void ch2_dma(void)
{
    /* (no wait for the worker, its queue keeps the order: von_worker.c) */
    uint32_t src = REG(0xFFA00020u), dst = REG(0xA05F6800u), len = REG(0xA05F6804u);
    { extern void pnd_ev(int what, int arg); pnd_ev(4, (int)(len >> 10)); }     /* Pinedra (local, ct_speed13.py, PND_EVLOG) */

#if defined(PORT_HOTD2) || defined(PORT_HOTD2A)      /* the worker writes into the lists kept in memory (day_kernel.c TO_RAM) */
    { extern int von_ram_jobs __attribute__((weak)); if (&von_ram_jobs && von_ram_jobs) pnd_models_wait(), von_ram_jobs = 0; }
#endif
    void *s = ram_ptr(src);
    if (hw_debug)
        fprintf(stderr, "hw: ch2 DMA %08X -> %08X, %u bytes\n", src, dst, len);
    if (s && len)
        bus_write(dst, s, len);
    REG(0xFFA00020u) = src + len;
    REG(0xFFA00028u) = 0;                  /* DMATCR2 */
    REG(0xFFA0002Cu) |= 2;                 /* CHCR2 TE */
    REG(0xA05F6800u) = dst + len;
    REG(0xA05F6804u) = 0;
    REG(0xA05F6808u) = 0;
    { extern void pnd_ev(int what, int arg); pnd_ev(5, 0); }     /* Pinedra (local, ct_speed13.py, PND_EVLOG) */
    hw_raise_later(19, 20);                /* channel 2 DMA end */
}

/* the PowerVR DMA: PDSTAP the PowerVR side, PDSTAR the system side, PDLEN, PDDIR 0 to the PowerVR */
static void pvr_dma(void)
{
    /* (no wait for the worker, its queue keeps the order: von_worker.c) */
    uint32_t pa = REG(0xA05F7C00u), sa = REG(0xA05F7C04u), len = REG(0xA05F7C08u), dir = REG(0xA05F7C0Cu);
    { extern void pnd_ev(int what, int arg); pnd_ev(6, (int)(len >> 10)); }     /* Pinedra (local, ct_speed13.py, PND_EVLOG) */

    void *s = ram_ptr(sa);
    if (hw_debug)
        fprintf(stderr, "hw: PVR DMA %08X %s %08X, %u bytes\n", sa, dir ? "<-" : "->", pa, len);
    if (s && len && !dir)
        bus_write(pa, s, len);
    else if (s && len) {
        uint32_t p = pa & 0x1FFFFFFF;
        if (p >= 0x04000000u && p < 0x06000000u)
            memcpy(s, (void *)(uintptr_t)(0xA0000000u | (p & (0x01000000u | PORT_VRAM_MASK))), len);
    }
    REG(0xA05F7C18u) = 0;
    { extern void pnd_ev(int what, int arg); pnd_ev(7, 0); }     /* Pinedra (local, ct_speed13.py, PND_EVLOG) */
    hw_raise_later(11, 20);                /* PVR DMA end */
}

/* G2 DMA channel ch: STAG the G2 side (sound RAM), STAR the system side, LEN, DIR 0 to G2 */
static void g2_dma(int ch)
{
    uint32_t b = 0xA05F7800u + (uint32_t)ch * 0x20;
    uint32_t ga = REG(b), sa = REG(b + 4), len = REG(b + 8) & 0x7FFFFFFF, dir = REG(b + 12);
    void *s = ram_ptr(sa);
    if (hw_debug)
        fprintf(stderr, "hw: G2 DMA %d %08X %s %08X, %u bytes\n", ch, sa, dir ? "<-" : "->", ga, len);
    uint32_t gp = ga & 0x1FFFFFFF;
    if (s && len && gp >= 0x00800000u && gp + len <= 0x00800000u + PORT_ARAM_SIZE) {
        void *g = (void *)(uintptr_t)(0xA0000000u | gp);
        if (dir)
            memcpy(s, g, len);
        else
            memcpy(g, s, len);
    }
    REG(b + 0x18) = 0;
    if (!(REG(b + 8) & 0x80000000u))       /* the enable stays unless the length's top bit asks to clear it */
        ;
    hw_raise_later(15 + ch, 20);           /* AICA DMA end (ch 0), external DMA 1-3 */
}

/* --- the PowerVR's registers (0xA05F8000 + offset) ---------------------------------------------------------------- */

#define PVR 0xA05F8000u

static uint32_t pvr_reg_read(uint32_t off)
{
    switch (off) {
    case 0x000:
        return 0x17FD11DBu;                /* ID */
    case 0x004:
        return 0x00000011u;                /* REVISION: the retail chip */
    case 0x10C:
        return spg_status();
    default:
        return REG(PVR + off);
    }
}

static void pvr_reg_write(uint32_t off, uint32_t v)
{
    if (getenv("PORT_DEBUG_PVRREG") && off < 0x1000)
        fprintf(stderr, "pvr reg %03X = %08X\n", off, v);
    REG(PVR + off) = v;
    switch (off) {
    case 0x014:                            /* STARTRENDER */
        pvr_start_render();
        break;
    case 0x144:                            /* TA_LIST_INIT */
        if (v & 0x80000000u)
            pvr_ta_list_init();
        REG(PVR + off) = 0;
        break;
#ifdef PORT_DC
    case 0x148: { extern void dc_yuv_begin(void); dc_yuv_begin(); break; }
#endif
    case 0x160:                            /* TA_LIST_CONT */
        if (v & 0x80000000u)
            pvr_ta_list_cont();
        REG(PVR + off) = 0;
        break;
    default:
        break;
    }
}

int32_t kmi_read_register(int32_t off) __asm__("kmiReadRegister");
int32_t kmi_read_register(int32_t off) { return (int32_t)pvr_reg_read((uint32_t)off & 0x1FFC); }
int32_t kmi_write_register(int32_t off, int32_t v) __asm__("kmiWriteRegister");
int32_t kmi_write_register(int32_t off, int32_t v)
{
    pvr_reg_write((uint32_t)off & 0x1FFC, (uint32_t)v);
    return 1;
}

/* --- the register accesses the build routes here ------------------------------------------------------------------ */

/* a register address as its P2 window (where runner.c maps the memory behind it) */
static uint32_t canon(uint32_t a)
{
    if (a >> 24 == 0xFF)
        return a;
    return 0xA0000000u | (a & 0x1FFFFFFF);
}

#if defined(PORT_NAOMI) || defined(PORT_DC)
/* a NAOMI's ROM board, its G1 DMA and its Maple bus (naomi_rom.c, naomi_maple.c): 1 when the access was theirs */
int naomi_mmio_read(uint32_t a, int size, uint32_t *v);
int naomi_mmio_write(uint32_t a, uint32_t v, int size);
#endif

static uint32_t mmio_read(uint32_t a, int size)
{
    a = canon(a);
#if defined(PORT_NAOMI) || defined(PORT_DC)
    {
        uint32_t v;
        if (naomi_mmio_read(a, size, &v))
            return v;
    }
#endif
    if (a >> 16 == 0xFFD8)
        return tmu_read(a, size);
    if (a >= 0xA05F8000u && a < 0xA05F9000u && size == 4)
        return pvr_reg_read(a - PVR);
    switch (a) {
    case 0xA05F689Cu:                      /* SB_SBREV: the retail system bus */
        return 0x0B;
    case 0xA05F688Cu: {                    /* SB_FFST: the G2 FIFO's state, polled before each sound RAM access. Empty;
                                              the poll takes the bus's time (about 300 ns), so that loops counting them
                                              (nlsndInit's wait for the sound driver) last as long as on the console */
        static int spin = -1;              /* Pinedra (local, ct_models2.py): PND_FFST_SPIN=N, the time in N turns */
        { extern unsigned long long von_n_ffst; von_n_ffst++; }
        if (spin < 0)
            spin = getenv("PND_FFST_SPIN") ? atoi(getenv("PND_FFST_SPIN")) : 0;
        if (spin > 0) {
            for (volatile int k = 0; k < spin; k++)
                ;
            pnd_clock_n[pnd_work_waiting() != 0][1023]++;
            return 0;
        }
        uint64_t until = now_ns() + 300;
        while (now_ns() < until)
            ;
        return 0;
    }
    case 0xA080005Cu: {                    /* the sound driver's ready word: nlsndInit (the NAOMI library's) reads it in a
                                              counted loop after it starts the ARM7. The ARM7 runs on the sound thread in
                                              real time, the loop at the PC's speed: a read that finds zero waits for the
                                              driver to write it, up to two seconds from the first read of a wait (a read
                                              after a pause of 100 ms starts a new wait); after that the game's own count
                                              ends the loop, as on the console */
        static uint64_t first, last;
        uint64_t t = now_ns();
        if (t - last > 100000000ull)
            first = t;
        while (!REG(a) && now_ns() - first < 2000000000ull) {
            struct timespec ts = {0, 1000000};
            nanosleep(&ts, 0);
        }
        last = now_ns();
        break;
    }
    case 0xA05F6900u:
        return istnrm_value();
    case 0xA05F6904u:
        return ist_ext;
    case 0xA05F6908u:
        return ist_err;
    default:
        break;
    }
    return size == 1 ? REG8(a) : size == 2 ? REG16(a) : REG(a);
}

static void mmio_write(uint32_t a, uint32_t v, int size)
{
    a = canon(a);
#if defined(PORT_NAOMI) || defined(PORT_DC)
    if (naomi_mmio_write(a, v, size))
        return;
#endif
    if (a >> 16 == 0xFFD8) {
        tmu_write(a, v, size);
        return;
    }
    if (a >= 0xA05F8000u && a < 0xA05F9000u && size == 4) {
        pvr_reg_write(a - PVR, v);
        return;
    }
    switch (a) {
    case 0xA05F6900u:                      /* write 1 to clear */
        __atomic_and_fetch(&ist_nrm, ~v, __ATOMIC_SEQ_CST);
        return;
    case 0xA05F6904u:
        __atomic_and_fetch(&ist_ext, ~v, __ATOMIC_SEQ_CST);
        return;
    case 0xA05F6908u:
        __atomic_and_fetch(&ist_err, ~v, __ATOMIC_SEQ_CST);
        return;
    default:
        break;
    }
    if (size == 1)
        REG8(a) = (uint8_t)v;
    else if (size == 2)
        REG16(a) = (uint16_t)v;
    else
        REG(a) = v;
    switch (a) {
    case 0xA0702C00u: {                    /* the AICA's ARM reset line: seen at once (aica.c) */
        extern void aica_reset_line(uint32_t v);
        aica_reset_line(v);
        break;
    }
    case 0xA05F6808u:                      /* SB_C2DST: channel 2 DMA start */
        if (v & 1)
            ch2_dma();
        break;
    case 0xA05F7C18u:                      /* SB_PDST: PVR DMA start */
        if (v & 1)
            pvr_dma();
        break;
    case 0xA05F7818u: case 0xA05F7838u: case 0xA05F7858u: case 0xA05F7878u: /* SB_ADST.. G2 DMA start */
        if (v & 1)
            g2_dma((int)((a - 0xA05F7818u) / 0x20));
        break;
    case 0xA05F6920u: case 0xA05F6924u: case 0xA05F6928u: case 0xA05F6930u: case 0xA05F6934u: case 0xA05F6938u:
    case 0xA05F6910u: case 0xA05F6914u: case 0xA05F6918u:
        hw_deliver();                      /* a mask opened: what is pending may run */
        break;
    default:
        break;
    }
}

uint8_t port_mmio_r8(uint32_t a) { return (uint8_t)mmio_read(a, 1); }
uint16_t port_mmio_r16(uint32_t a) { return (uint16_t)mmio_read(a, 2); }
uint32_t port_mmio_r32(uint32_t a) { return mmio_read(a, 4); }
float port_mmio_rf(uint32_t a)
{
    uint32_t v = mmio_read(a, 4);
    float f;
    memcpy(&f, &v, 4);
    return f;
}
void port_mmio_w8(uint32_t a, uint8_t v) { mmio_write(a, v, 1); }
void port_mmio_w16(uint32_t a, uint16_t v) { mmio_write(a, v, 2); }
void port_mmio_w32(uint32_t a, uint32_t v) { mmio_write(a, v, 4); }
void port_mmio_wf(uint32_t a, float f)
{
    uint32_t v;
    memcpy(&v, &f, 4);
    mmio_write(a, v, 4);
}

/* --- the tick: video timing, due events, the timers' underflows; then the interrupts ------------------------------- */

static uint64_t last_tick;

/* the number of times line `line` has begun in the fields up to time t */
static uint64_t lines_passed(uint64_t t, uint32_t line)
{
    uint64_t abs = (t - t0) * LINES / FRAME_NS; /* lines since the start */
    return abs >= line ? (abs - line) / LINES + 1 : 0;
}

/* Pinedra (local): the next beginning of a line after time t (lines_passed's count goes up there) */
static uint64_t line_next(uint64_t t, uint32_t line)
{
    uint64_t n = (uint64_t)line + lines_passed(t, line) * LINES;
    return t0 + (n * FRAME_NS + LINES - 1) / LINES;
}

static volatile uint64_t vb_in_next, vb_out_next, rtc_next;   /* Pinedra (local): the V-blank lines' next beginnings; the
                                                                 sound chip's clock's next refresh */

/* (2026-12-29) A picture a little late: the timer's V-blank waits for the game, PND_VB_HOLD us at most, until it is in its wait for it. A game that is done 1 ms too
   late lost a whole field before: now the V-blank comes 1 ms late, and the next one at its old time, so what the busy pictures took the easy ones give back. The count
   of V-blanks stays the clock's. 0: off (every program but another game) */
extern volatile int von_idle;                     /* 1: the game is in its wait (pnd_speed.c) */
unsigned long vb_held;                            /* V-blanks that came late so */
static uint64_t vb_hold_ns(void)
{
    static int64_t ns = -1;
    if (ns < 0) {
        const char *e = getenv("PND_VB_HOLD");
#if defined(PORT_HOTD2)
        ns = (e ? atol(e) : 5000) * 1000ll;
#else
        ns = (e ? atol(e) : 0) * 1000ll;
#endif
        if (ns < 0 || ns > 12000000) ns = 0;
    }
    return (uint64_t)ns;
}
/* the game is in its wait already while its lists still go out by DMA, one after another, 1 to 2 ms: most late pictures were late there by 0.1 to 1 ms */
volatile int pnd_lists_open;                      /* a list has ended, the last kind (3) not yet (pvr.c) */
/* and the end of a list or of its DMA (bits 7 to 10, 21, 19) must have reached the game's handler before the V-blank does: the game looks at the V-blank whether all is sent */
static int ends_pending(void)
{
    const uint32_t bits = 0x00280780u;
    if (ist_nrm & bits & (REG(0xA05F6930u) | REG(0xA05F6920u) | REG(0xA05F6910u))) return 1;
    for (int i = 0; i < ndue; i++) if (bits >> due[i].bit & 1) return 1;
    return 0;
}
static int vb_wait(uint64_t t) { return t >= vb_in_next && (!von_idle || pnd_lists_open || ends_pending()) && t - vb_in_next < vb_hold_ns(); }

static void on_tick(int sig)
{
    (void)sig;
    if (tick_busy) {
        ticks_dropped++;
        return;
    }
    tick_busy = 1;
    ticks_run++;
    uint64_t t = now_ns();
    /* V-blank in at line 240, out at line 21: once per field, however late the tick */
    extern int pnd_vr2_vblank_take(void);  /* Pinedra (local, ct_field.py): the screen's blank where the core draws fields */
    int take = pnd_vr2_vblank_take();      /* -1: the timer's */
    if (take > 0) {                        /* the timer's lines from this take on: line 240 is now */
        static uint64_t takes;
        takes++;
        t0 = t - (uint64_t)VBLANK_IN_LINE * FRAME_NS / LINES - takes * FRAME_NS;
        vb_out_next = line_next(t, VBLANK_OUT_LINE);
    }
    const int hold = take < 0 && vb_wait(t);
    if (hold) ;
    else if (take < 0 ? t >= vb_in_next : take > 0) {
        if (take < 0 && t - vb_in_next > 300000) vb_held++;
        { extern void pnd_ev(int what, int arg); pnd_ev(14, 0); }     /* Pinedra (local, ct_speed13.py, PND_EVLOG) */
        hw_raise(3);
#ifdef PORT_DC
        { extern void dc_maple_vblank(void); dc_maple_vblank(); }
#endif
        port_vsyncs++;
        vb_in_next = line_next(t, VBLANK_IN_LINE);
    }
    if (t >= vb_out_next && !hold) {
        hw_raise(4);
        vb_out_next = line_next(t, VBLANK_OUT_LINE);
    }
    last_tick = t;
    /* the AICA's clock: seconds since 1950 in two 16-bit halves (0x00710000, 0x00710004); every 100 ms */
    if (t >= rtc_next) {
        uint32_t s = (uint32_t)time(0) + 631152000u;
        REG(0xA0710000u) = s >> 16;
        REG(0xA0710004u) = s & 0xFFFF;
        rtc_next = t + 100000000ull;
    }
    {
        extern void pnd_vr2_tick(void);    /* Pinedra (local): the render's end of a frame a VR2 core has drawn */
        pnd_vr2_tick();
    }
    run_due(t);
    tmu_update_flags_at(t);
    tick_busy = 0;
    hw_deliver();
}

/* Pinedra (local), the ticker thread: whether the tick has anything to do at time t, what on_tick acts on. Reads what
   the game thread writes without a lock: at worst a signal more, or an event at the next tick */
static int tick_due(uint64_t t)
{
    extern int pnd_vr2_vblank_due(void);   /* Pinedra (local, ct_field.py) */
    int take = pnd_vr2_vblank_due();
    const int hold = take < 0 && vb_wait(t);
    if ((!hold && ((take < 0 ? t >= vb_in_next : take > 0) || t >= vb_out_next)) || t >= rtc_next)
        return 1;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    for (int i = 0; i < ndue; i++)
        if (due[i].at <= t)
            return 1;
    if (tmu_due(t))
        return 1;
    extern int pnd_vr2_due(void);
    if (pnd_vr2_due())
        return 1;
    int evt = 0;                                      /* an interrupt raised by another thread, not delivered yet */
    return !in_interrupt && !(port_sr & 0x10000000) && pending_level(&evt) > ((port_sr >> 4) & 15);
}

static pthread_t game;

/* Pinedra (local, 2026-12-12): whether the ticker has to poll at its fast rate: a frame on the core whose render end is
   not raised yet, the fields taken from the core's scan (pnd_vr2_vblank_due), a timer channel with its interrupt on */
static int ticker_polls(void)
{
    extern int pnd_vr2_in_flight(void), pnd_vr2_vblank_due(void);
    if (pnd_vr2_in_flight())
        return tick_why[0]++, 1;
    if (pnd_vr2_vblank_due() >= 0)
        return tick_why[1]++, 1;
    for (int ch = 0; ch < 3; ch++)
        if (tmu[ch].running && (REG16(TMU + 0x10 + ch * 12) & 0x20))
            return tick_why[2]++, 1;
    return 0;
}

/* The ticker: every PND_TICK_US (default 1000 us) while it polls (ticker_polls); otherwise it sleeps until the next time
   it knows of, the V-blank lines (the timer's), the sound chip's clock, a held-back interrupt, and at most
   PND_TICK_IDLE_US (default 1000 us: interrupts raised by other threads, the worker's nudge); the times it knows of
   are kept also while it polls. Pinedra (local,
   2026-12-12): each wake-up was some 50,000 cycles of core 1 (the kernel's sleep, the scheduler, the signal: 0.16
   instructions a cycle), 2,300 a second, 12 to 20 % of the core the model kernel's worker and the sound share.
   PND_TICK_IDLE_US=0: every PND_TICK_US as before */
static volatile unsigned long ticker_runs;     /* the ticker's turns (PND_TICKER_TEST) */
static void *ticker(void *arg)
{
    (void)arg;
    extern void pnd_place(int core, int realtime);
    extern void pnd_worker_nudge(void);       /* Pinedra (local, 2026-12-12): the model kernel's worker, if it waits */
    pnd_place(1, 1);                          /* Pinedra (local): core 1, a real-time priority (ct_speed4.py) */
    /* (the poll's interval, default 1000 us since the flip wait polls on every nap, pnd_speed.c: in the attract mode's
       busy scene 1.1 % of the V-blanks lost against 2 to 3 % at 250 us, the ticker 9 % of core 1 against 19 %) */
    const uint64_t tick_ns = (getenv("PND_TICK_US") ? (uint64_t)atol(getenv("PND_TICK_US")) : 1000) * 1000u;
    const uint64_t idle_ns = (getenv("PND_TICK_IDLE_US") ? (uint64_t)atol(getenv("PND_TICK_IDLE_US")) : 1000) * 1000u;
    for (;;) {
        ticker_runs++;
        /* the poll's interval or the idle one; then the times it knows of, whichever comes first (a time already past is
           one the game thread has not taken yet: polled at the poll's interval, never a loop without sleep) */
        uint64_t t = now_ns(), poll = t + tick_ns, next = ticker_polls() ? poll : (tick_why[4]++, t + idle_ns);
        if (idle_ns) {
            const uint64_t at[3] = { vb_in_next, vb_out_next, rtc_next };
            for (int i = 0; i < 3; i++)
                if (at[i] < next)
                    next = at[i] > t ? at[i] : (tick_why[3]++, poll);
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            for (int i = 0; i < ndue; i++)
                if (due[i].at < next)
                    next = due[i].at > t ? due[i].at : poll;
        } else
            next = poll;
        if (next > t) {
            struct timespec ts = { (time_t)(next / 1000000000u), (long)(next % 1000000000u) };
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, 0);
        }
        pnd_worker_nudge();
        if (tick_due(now_ns()))               /* Pinedra (local): a tick with nothing to do is not signalled */
            tick_signals++, pthread_kill(game, SIGRTMIN + 1);
    }
    return 0;
}

void port_hw_init(void)
{
    hw_debug = getenv("PORT_DEBUG_HW") != 0;
    t0 = last_tick = now_ns();
    vb_in_next = line_next(t0, VBLANK_IN_LINE);
    vb_out_next = line_next(t0, VBLANK_OUT_LINE);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_tick;
    sa.sa_flags = SA_RESTART | SA_ONSTACK;
    sigaction(SIGRTMIN + 1, &sa, 0);
    game = pthread_self();
    extern void pnd_place(int core, int realtime);
    /* Pinedra (2026-12-19): the ticker born on core 1 at its own real-time priority (what its first line,
       pnd_place(1, 1), asks for), and before this thread is alone on core 0 at its own. It was made after that, with
       nothing said: a thread takes its maker's core and priority, so it was born on core 0 at the game thread's
       priority and ran its first line only when the game thread slept. A start whose first wait was a spin for an
       interrupt (Kamui's wait for a DMA's end) never got one, since the ticker brings them: a black screen for good,
       seen once the start animation had moved the device's opening, with its sleeps, ahead of this. Where the thread
       cannot be made so (PND_PIN=0, not root, one core): as its maker is now, on any core.
       PND_TICKER_TEST=1: this thread busy for two seconds here, as such a start is, then how often the ticker ran
       meanwhile; =old: with the ticker made the old way, to see the fault */
    pthread_t t;
    const char *pin = getenv("PND_PIN"), *test = getenv("PND_TICKER_TEST");
    const int old = test && !strcmp(test, "old");
    int made = 0;
    if (!old && !(pin && strcmp(pin, "0") == 0)) {
        pthread_attr_t at;
        cpu_set_t one;
        struct sched_param sp = { .sched_priority = 10 };
        CPU_ZERO(&one);
        { extern int pnd_core(int role); CPU_SET(pnd_core(1), &one); }
        pthread_attr_init(&at);
        pthread_attr_setaffinity_np(&at, sizeof one, &one);
        pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED);
        pthread_attr_setschedpolicy(&at, SCHED_FIFO);
        pthread_attr_setschedparam(&at, &sp);
        made = pthread_create(&t, &at, ticker, 0) == 0;
        pthread_attr_destroy(&at);
    }
    if (!made && !old)
        pthread_create(&t, 0, ticker, 0);
    pnd_place(0, 0);                          /* Pinedra (local): the game thread alone on core 0 (ct_speed4.py) */
    if (old)
        pthread_create(&t, 0, ticker, 0);
    if (test) {
        const uint64_t t0 = now_ns();
        while (now_ns() - t0 < 2000000000ull)
            ;
        const unsigned long n = ticker_runs;
        fprintf(stderr, "hw: the ticker ran %lu times while the game thread was busy for 2 s%s\n", n,
                n ? "" : ": it waits on the game thread's core");
    }
}

/* Pinedra (local, ct_speed12.py): a tick taken by the game thread itself where it waits (the flip wait's callback,
   pnd_speed.c; Kamui's question for a DMA's end below), so that what is due reaches the game now and not at the next
   4 kHz tick. Not inside an interrupt's handler or host code that must not be interrupted */
unsigned long pnd_polls, pnd_due_polls, pnd_due_hits;
void pnd_hw_poll(void)
{
    if (in_interrupt || port_host_depth || tick_busy)
        return;
    pnd_polls++;
    on_tick(0);
}

#if !PORT_ENTRY        /* a wrapper of the game's C: a program run in the interpreter has none */
/* Kamui asks whether a DMA is finished (kmiWaitForFinishDMA spins on this). PND_DUE_POLL=0: as before */
int __real_kmiQueryFinishDMA(int id);
int __wrap_kmiQueryFinishDMA(int id);
int __wrap_kmiQueryFinishDMA(int id)
{
    static int on = -1;
    int r = __real_kmiQueryFinishDMA(id);
    if (r == 1 || in_interrupt || port_host_depth)
        return r;
    if (on < 0)
        on = !(getenv("PND_DUE_POLL") && atoi(getenv("PND_DUE_POLL")) == 0);
    if (!on)
        return r;
    pnd_due_polls++;
    /* Pinedra (local, ct_scene.py): a DMA's end that hw_raise_later still holds back is due now (the game is past the
       write that started the DMA, and waits for this) */
    if (ndue) {                                  /* (kept from the tick by tick_busy: hw_raise_later) */
        const int was = tick_busy;
        tick_busy = 1;
        __atomic_signal_fence(__ATOMIC_SEQ_CST);
        for (int i = 0; i < ndue; i++)
            if (due[i].bit == 19 || due[i].bit == 11)
                due[i].at = 0;
        __atomic_signal_fence(__ATOMIC_SEQ_CST);
        tick_busy = was;
    }
    pnd_hw_poll();
    r = __real_kmiQueryFinishDMA(id);
    if (r == 1)
        pnd_due_hits++;
    return r;
}
#endif
#ifdef PORT_STATES                               /* save states (state.c) */
void st_do(void *p, uint32_t n);
int st_loading(void);
/* the pause (state.c): ~0: no tick from now on; else on again, every time that much later */
void hw_clocks_on(uint64_t on)
{
    if (on == ~0ull) { tick_busy = 1; return; }
    t0 += on; vb_in_next += on; vb_out_next += on; rtc_next += on; last_tick += on;
    for (int i = 0; i < 3; i++) tmu[i].base_t += on;
    for (int i = 0; i < ndue; i++) due[i].at += on;
    tick_busy = 0;
}
void hw_state(void)
{
    const int busy = tick_busy;
    tick_busy = 1;
    uint32_t nrm = ist_nrm, ext = ist_ext, err = ist_err; int n = ndue; uint64_t vi = vb_in_next, vo = vb_out_next, rt = rtc_next, vs = port_vsyncs, was = now_ns();
    const uint64_t here = was;
    st_do(&was, 8); st_do(&t0, sizeof t0); st_do(&vs, 8); st_do(&vi, 8); st_do(&vo, 8); st_do(&rt, 8); st_do((void *)&last_tick, sizeof last_tick);
    st_do(tmu, sizeof tmu); st_do(due, sizeof due); st_do(&n, 4); st_do(&nrm, 4); st_do(&ext, 4); st_do(&err, 4);
    st_do(hw_sq_kept, sizeof hw_sq_kept); st_do(hw_sq_fresh, sizeof hw_sq_fresh);
    if (st_loading()) {
        const uint64_t on = here - was;              /* its clock to this one's */
        t0 += on; vb_in_next = vi + on; vb_out_next = vo + on; rtc_next = rt + on; last_tick += on; port_vsyncs = (unsigned long)vs;
        for (int i = 0; i < 3; i++) tmu[i].base_t += on;
        for (int i = 0; i < n; i++) due[i].at += on;
        ndue = n; ist_nrm = nrm; ist_ext = ext; ist_err = err;
    }
    tick_busy = busy;
}
#endif
