/* aica.c: the Dreamcast's sound chip, the AICA, emulated: its ARM7 running the game's sound driver, its 64 channels,
   timers and interrupt controller. The game's sound effects and sequences go to Sega AM2's driver (the copy embedded
   in 1ST_READ.BIN at 0x0C16C40C, which the game uploads to sound RAM) through a command ring in sound RAM; the
   library's own C does that from the SH-4 side, writing the memory the port maps at 0xA0800000 (sound RAM) and
   0xA0700000 (the AICA's registers). This file is the other side: it runs the driver and plays what it keys on.

   The ARM sees sound RAM at 0 and the registers at 0x800000. Registers are 16 bits wide on 32-bit strides. Channel ch
   has 0x80 bytes at ch * 0x80; the common registers start at 0x2800.

   Behaviour follows the documented AICA and the Flycast emulator's model of it (timers, interrupt levels, envelope
   times); the ARM core is a plain ARMv4 interpreter without Thumb (the AICA's ARM7DI has none). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <pthread.h>
#include <unistd.h>

#include "port.h"

#define RAM ((uint8_t *)(uintptr_t)0xA0800000u)
#define RAM_MASK PORT_ARAM_MASK         /* machine.h: 2 MB, a NAOMI 8 MB */
#define REGS ((uint8_t *)(uintptr_t)0xA0700000u)

static inline uint16_t reg16(uint32_t off) { return *(volatile uint16_t *)(REGS + off); }
static inline void set_reg16(uint32_t off, uint16_t v) { *(volatile uint16_t *)(REGS + off) = v; }

/* --- the ARM7 --------------------------------------------------------------------------------------------------------- */

enum { USR = 0x10, FIQ = 0x11, IRQ = 0x12, SVC = 0x13, ABT = 0x17, UND = 0x1B, SYS = 0x1F };
#define F_N 0x80000000u
#define F_Z 0x40000000u
#define F_C 0x20000000u
#define F_V 0x10000000u
#define F_I 0x80u
#define F_F 0x40u

static struct {
    uint32_t r[16];
    uint32_t cpsr, spsr;
    uint32_t bank_fiq[7], bank_usr[7]; /* r8-r14 */
    uint32_t bank_r13[6], bank_r14[6], bank_spsr[6]; /* usr, fiq, irq, svc, abt, und */
    int running;
    int fiq_line;
} arm;

static int mode_index(uint32_t m)
{
    switch (m & 0x1F) {
    case FIQ: return 1;
    case IRQ: return 2;
    case SVC: return 3;
    case ABT: return 4;
    case UND: return 5;
    default: return 0;
    }
}

static void switch_mode(uint32_t newmode)
{
    uint32_t old = arm.cpsr & 0x1F;
    newmode &= 0x1F;
    if (old == newmode)
        return;
    int oi = mode_index(old), ni = mode_index(newmode);
    /* r8-r12: FIQ has its own */
    if (old == FIQ) {
        for (int i = 0; i < 5; i++) { arm.bank_fiq[i] = arm.r[8 + i]; arm.r[8 + i] = arm.bank_usr[i]; }
    }
    if (newmode == FIQ) {
        for (int i = 0; i < 5; i++) { arm.bank_usr[i] = arm.r[8 + i]; arm.r[8 + i] = arm.bank_fiq[i]; }
    }
    arm.bank_r13[oi] = arm.r[13];
    arm.bank_r14[oi] = arm.r[14];
    arm.bank_spsr[oi] = arm.spsr;
    arm.r[13] = arm.bank_r13[ni];
    arm.r[14] = arm.bank_r14[ni];
    arm.spsr = arm.bank_spsr[ni];
    arm.cpsr = (arm.cpsr & ~0x1Fu) | newmode;
}

static void set_cpsr(uint32_t v)
{
    switch_mode(v & 0x1F);
    arm.cpsr = v;
}

static uint32_t reg_read(uint32_t off, int size);
static void reg_write(uint32_t off, uint32_t v, int size);

static uint32_t rd32(uint32_t a)
{
    a &= 0xFFFFFF;
    if (a < 0x800000) {
        uint32_t al = a & RAM_MASK & ~3u, v = *(uint32_t *)(RAM + al);
        int rot = (a & 3) * 8; /* an unaligned load rotates */
        return rot ? (v >> rot) | (v << (32 - rot)) : v;
    }
    if (a < 0x810000)
        return reg_read(a & 0xFFFC, 4);
    return 0;
}
static uint32_t rd8(uint32_t a)
{
    a &= 0xFFFFFF;
    if (a < 0x800000)
        return RAM[a & RAM_MASK];
    if (a < 0x810000)
        return (reg_read(a & 0xFFFE, 2) >> ((a & 1) * 8)) & 255;
    return 0;
}
static uint32_t rd16(uint32_t a)
{
    a &= 0xFFFFFF;
    if (a < 0x800000)
        return *(uint16_t *)(RAM + (a & RAM_MASK & ~1u));
    if (a < 0x810000)
        return reg_read(a & 0xFFFE, 2);
    return 0;
}
static void wr32(uint32_t a, uint32_t v)
{
    a &= 0xFFFFFF;
    if (a < 0x800000)
        *(volatile uint32_t *)(RAM + (a & RAM_MASK & ~3u)) = v;
    else if (a < 0x810000)
        reg_write(a & 0xFFFC, v, 4);
}
static void wr8(uint32_t a, uint32_t v)
{
    a &= 0xFFFFFF;
    if (a < 0x800000)
        *(volatile uint8_t *)(RAM + (a & RAM_MASK)) = (uint8_t)v;
    else if (a < 0x810000) {
        uint32_t off = a & 0xFFFE, cur = reg16(off);
        cur = a & 1 ? (cur & 0x00FF) | ((v & 255) << 8) : (cur & 0xFF00) | (v & 255);
        reg_write(off, cur, 2);
    }
}
static void wr16(uint32_t a, uint32_t v)
{
    a &= 0xFFFFFF;
    if (a < 0x800000)
        *(volatile uint16_t *)(RAM + (a & RAM_MASK & ~1u)) = (uint16_t)v;
    else if (a < 0x810000)
        reg_write(a & 0xFFFE, v & 0xFFFF, 2);
}

static int cond(uint32_t c)
{
    uint32_t f = arm.cpsr;
    int n = !!(f & F_N), z = !!(f & F_Z), cy = !!(f & F_C), v = !!(f & F_V);
    switch (c) {
    case 0: return z;
    case 1: return !z;
    case 2: return cy;
    case 3: return !cy;
    case 4: return n;
    case 5: return !n;
    case 6: return v;
    case 7: return !v;
    case 8: return cy && !z;
    case 9: return !cy || z;
    case 10: return n == v;
    case 11: return n != v;
    case 12: return !z && n == v;
    case 13: return z || n != v;
    case 14: return 1;
    default: return 0;
    }
}

/* the shifter: operand 2 of a data-processing instruction, with its carry out */
static uint32_t shift_op(uint32_t op, int imm, int *carry)
{
    *carry = !!(arm.cpsr & F_C);
    if (imm) {
        uint32_t v = op & 0xFF, rot = ((op >> 8) & 15) * 2;
        if (rot) {
            v = (v >> rot) | (v << (32 - rot));
            *carry = v >> 31;
        }
        return v;
    }
    uint32_t rm = arm.r[op & 15];
    if ((op & 15) == 15)
        rm += 4; /* PC reads ahead (8 total; +4 here, the fetch already added 4) */
    int type = (op >> 5) & 3;
    uint32_t amount;
    if (op & 0x10) {
        amount = arm.r[(op >> 8) & 15] & 0xFF;
        if ((op & 15) == 15)
            rm += 4;
        if (amount == 0)
            return rm;
    } else {
        amount = (op >> 7) & 31;
        if (amount == 0) {
            switch (type) {
            case 0: return rm;
            case 1: *carry = rm >> 31; return 0;
            case 2: *carry = rm >> 31; return (uint32_t)((int32_t)rm >> 31);
            case 3: { /* RRX */
                uint32_t c = !!(arm.cpsr & F_C);
                *carry = rm & 1;
                return (rm >> 1) | (c << 31);
            }
            }
        }
    }
    switch (type) {
    case 0:
        if (amount >= 32) { *carry = amount == 32 ? rm & 1 : 0; return 0; }
        *carry = (rm >> (32 - amount)) & 1;
        return rm << amount;
    case 1:
        if (amount >= 32) { *carry = amount == 32 ? rm >> 31 : 0; return 0; }
        *carry = (rm >> (amount - 1)) & 1;
        return rm >> amount;
    case 2:
        if (amount >= 32) { *carry = rm >> 31; return (uint32_t)((int32_t)rm >> 31); }
        *carry = (rm >> (amount - 1)) & 1;
        return (uint32_t)((int32_t)rm >> amount);
    default:
        amount &= 31;
        if (amount == 0) { *carry = rm >> 31; return rm; }
        *carry = (rm >> (amount - 1)) & 1;
        return (rm >> amount) | (rm << (32 - amount));
    }
}

static void set_nz(uint32_t v)
{
    arm.cpsr = (arm.cpsr & ~(F_N | F_Z)) | (v & F_N) | (v ? 0 : F_Z);
}

static void exception(uint32_t vector, uint32_t mode, uint32_t ret)
{
    uint32_t old = arm.cpsr;
    switch_mode(mode);
    arm.spsr = old;
    arm.r[14] = ret;
    arm.cpsr |= F_I;
    if (mode == FIQ)
        arm.cpsr |= F_F;
    arm.r[15] = vector;
}

static void step_arm(void)
{
    if (arm.fiq_line && !(arm.cpsr & F_F)) {
        exception(0x1C, FIQ, arm.r[15] + 4);
        return;
    }
    uint32_t pc = arm.r[15], op = rd32(pc);
    arm.r[15] = pc + 4;
    if (!cond(op >> 28))
        return;
    switch ((op >> 25) & 7) {
    case 0:
    case 1: {
        if ((op & 0x0FC000F0) == 0x00000090) { /* MUL, MLA */
            uint32_t res = arm.r[op & 15] * arm.r[(op >> 8) & 15];
            if (op & (1 << 21))
                res += arm.r[(op >> 12) & 15];
            arm.r[(op >> 16) & 15] = res;
            if (op & (1 << 20))
                set_nz(res);
            return;
        }
        if ((op & 0x0F8000F0) == 0x00800090) { /* UMULL, UMLAL, SMULL, SMLAL */
            uint64_t res;
            if (op & (1 << 22))
                res = (uint64_t)((int64_t)(int32_t)arm.r[op & 15] * (int64_t)(int32_t)arm.r[(op >> 8) & 15]);
            else
                res = (uint64_t)arm.r[op & 15] * arm.r[(op >> 8) & 15];
            if (op & (1 << 21))
                res += ((uint64_t)arm.r[(op >> 16) & 15] << 32) | arm.r[(op >> 12) & 15];
            arm.r[(op >> 12) & 15] = (uint32_t)res;
            arm.r[(op >> 16) & 15] = (uint32_t)(res >> 32);
            if (op & (1 << 20))
                arm.cpsr = (arm.cpsr & ~(F_N | F_Z)) | ((res >> 63) ? F_N : 0) | (res ? 0 : F_Z);
            return;
        }
        if ((op & 0x0FB00FF0) == 0x01000090) { /* SWP, SWPB */
            uint32_t a = arm.r[(op >> 16) & 15], v = arm.r[op & 15];
            if (op & (1 << 22)) {
                uint32_t t = rd8(a);
                wr8(a, v);
                arm.r[(op >> 12) & 15] = t;
            } else {
                uint32_t t = rd32(a);
                wr32(a, v);
                arm.r[(op >> 12) & 15] = t;
            }
            return;
        }
        if ((op & 0x0E000090) == 0x00000090 && (op & 0x60)) { /* LDRH, STRH, LDRSB, LDRSH */
            uint32_t rn = (op >> 16) & 15, rd = (op >> 12) & 15;
            uint32_t off = op & (1 << 22) ? ((op >> 4) & 0xF0) | (op & 15) : arm.r[op & 15];
            uint32_t base = arm.r[rn] + (rn == 15 ? 4 : 0);
            uint32_t addr = op & (1 << 23) ? base + off : base - off;
            uint32_t a = op & (1 << 24) ? addr : base;
            if (op & (1 << 20)) {
                uint32_t v;
                switch ((op >> 5) & 3) {
                case 1: v = rd16(a); break;
                case 2: v = (uint32_t)(int32_t)(int8_t)rd8(a); break;
                default: v = (uint32_t)(int32_t)(int16_t)rd16(a); break;
                }
                if (!(op & (1 << 24)) || (op & (1 << 21)))
                    arm.r[rn] = addr;
                arm.r[rd] = v;
            } else {
                wr16(a, arm.r[rd] + (rd == 15 ? 8 : 0));
                if (!(op & (1 << 24)) || (op & (1 << 21)))
                    arm.r[rn] = addr;
            }
            return;
        }
        if ((op & 0x0FBF0FFF) == 0x010F0000) { /* MRS */
            arm.r[(op >> 12) & 15] = op & (1 << 22) ? arm.spsr : arm.cpsr;
            return;
        }
        if ((op & 0x0DB0F000) == 0x0120F000) { /* MSR */
            uint32_t v = op & (1 << 25) ? shift_op(op, 1, &(int){0}) : arm.r[op & 15];
            uint32_t mask = (op & (1 << 19) ? 0xFF000000u : 0) | (op & (1 << 16) ? 0xFFu : 0);
            if (op & (1 << 22))
                arm.spsr = (arm.spsr & ~mask) | (v & mask);
            else {
                if ((arm.cpsr & 0x1F) == USR)
                    mask &= 0xFF000000u;
                set_cpsr((arm.cpsr & ~mask) | (v & mask));
            }
            return;
        }
        if ((op & 0x0FFFFFF0) == 0x012FFF10) { /* BX */
            arm.r[15] = arm.r[op & 15] & ~1u;
            return;
        }
        /* data processing */
        int carry;
        uint32_t opcode = (op >> 21) & 15, s = (op >> 20) & 1, rn_i = (op >> 16) & 15, rd = (op >> 12) & 15;
        uint32_t b = shift_op(op, (op >> 25) & 1, &carry);
        uint32_t a = arm.r[rn_i] + (rn_i == 15 ? ((op & (1 << 25)) || !(op & 0x10) ? 4 : 8) : 0);
        uint32_t res = 0;
        int write = 1, logical = 0;
        uint64_t wide;
        uint32_t cin = !!(arm.cpsr & F_C), cout = 0, vout = 0;
        switch (opcode) {
        case 0: res = a & b; logical = 1; break;
        case 1: res = a ^ b; logical = 1; break;
        case 2: res = a - b; cout = a >= b; vout = ((a ^ b) & (a ^ res)) >> 31; break;
        case 3: res = b - a; cout = b >= a; vout = ((b ^ a) & (b ^ res)) >> 31; break;
        case 4: wide = (uint64_t)a + b; res = (uint32_t)wide; cout = wide >> 32; vout = (~(a ^ b) & (a ^ res)) >> 31; break;
        case 5: wide = (uint64_t)a + b + cin; res = (uint32_t)wide; cout = wide >> 32; vout = (~(a ^ b) & (a ^ res)) >> 31; break;
        case 6: wide = (uint64_t)a - b - !cin; res = (uint32_t)wide; cout = (uint64_t)a >= (uint64_t)b + !cin; vout = ((a ^ b) & (a ^ res)) >> 31; break;
        case 7: wide = (uint64_t)b - a - !cin; res = (uint32_t)wide; cout = (uint64_t)b >= (uint64_t)a + !cin; vout = ((b ^ a) & (b ^ res)) >> 31; break;
        case 8: res = a & b; logical = 1; write = 0; break;
        case 9: res = a ^ b; logical = 1; write = 0; break;
        case 10: res = a - b; cout = a >= b; vout = ((a ^ b) & (a ^ res)) >> 31; write = 0; break;
        case 11: wide = (uint64_t)a + b; res = (uint32_t)wide; cout = wide >> 32; vout = (~(a ^ b) & (a ^ res)) >> 31; write = 0; break;
        case 12: res = a | b; logical = 1; break;
        case 13: res = b; logical = 1; break;
        case 14: res = a & ~b; logical = 1; break;
        case 15: res = ~b; logical = 1; break;
        }
        if (write)
            arm.r[rd] = res;
        if (s) {
            if (rd == 15 && write) {
                set_cpsr(arm.spsr);
            } else {
                set_nz(res);
                if (logical)
                    arm.cpsr = (arm.cpsr & ~F_C) | (carry ? F_C : 0);
                else
                    arm.cpsr = (arm.cpsr & ~(F_C | F_V)) | (cout ? F_C : 0) | (vout ? F_V : 0);
            }
        }
        return;
    }
    case 2:
    case 3: { /* LDR, STR */
        uint32_t rn = (op >> 16) & 15, rd = (op >> 12) & 15;
        int carry;
        uint32_t off = op & (1 << 25) ? shift_op(op & ~0x10u, 0, &carry) : op & 0xFFF;
        uint32_t base = arm.r[rn] + (rn == 15 ? 4 : 0);
        uint32_t addr = op & (1 << 23) ? base + off : base - off;
        uint32_t a = op & (1 << 24) ? addr : base;
        int wb = !(op & (1 << 24)) || (op & (1 << 21));
        if (op & (1 << 20)) {
            uint32_t v = op & (1 << 22) ? rd8(a) : rd32(a);
            if (wb && rn != rd)
                arm.r[rn] = addr;
            arm.r[rd] = rd == 15 ? v & ~3u : v;
        } else {
            uint32_t v = arm.r[rd] + (rd == 15 ? 8 : 0);
            if (op & (1 << 22))
                wr8(a, v);
            else
                wr32(a, v);
            if (wb)
                arm.r[rn] = addr;
        }
        return;
    }
    case 4: { /* LDM, STM */
        uint32_t rn = (op >> 16) & 15, list = op & 0xFFFF, n = 0;
        for (int i = 0; i < 16; i++)
            n += (list >> i) & 1;
        uint32_t base = arm.r[rn], start;
        int up = op & (1 << 23), pre = op & (1 << 24);
        if (up)
            start = pre ? base + 4 : base;
        else
            start = pre ? base - 4 * n : base - 4 * n + 4;
        uint32_t newbase = up ? base + 4 * n : base - 4 * n;
        int user = (op & (1 << 22)) && !((op & (1 << 20)) && (list & 0x8000));
        uint32_t saved_mode = arm.cpsr & 0x1F;
        if (user)
            switch_mode(USR);
        uint32_t a = start;
        if (op & (1 << 20)) {
            if (op & (1 << 21))
                arm.r[rn] = newbase;
            for (int i = 0; i < 16; i++)
                if (list & (1 << i)) {
                    arm.r[i] = rd32(a);
                    a += 4;
                }
            if (list & 0x8000) {
                arm.r[15] &= ~3u;
                if (op & (1 << 22))
                    set_cpsr(arm.spsr);
            }
        } else {
            for (int i = 0; i < 16; i++)
                if (list & (1 << i)) {
                    wr32(a, arm.r[i] + (i == 15 ? 8 : 0));
                    a += 4;
                }
            if (op & (1 << 21))
                arm.r[rn] = newbase;
        }
        if (user)
            switch_mode(saved_mode);
        return;
    }
    case 5: { /* B, BL */
        int32_t off = (int32_t)(op << 8) >> 6;
        if (op & (1 << 24))
            arm.r[14] = arm.r[15];
        arm.r[15] = arm.r[15] + 4 + (uint32_t)off;
        return;
    }
    case 7:
        if ((op >> 24) & 1) { /* SWI */
            exception(0x08, SVC, arm.r[15]);
            return;
        }
        return; /* coprocessor: none */
    default:
        return;
    }
}

static void arm_reset(void)
{
    memset(&arm, 0, sizeof arm);
    arm.cpsr = SVC | F_I | F_F;
    arm.running = 1;
}

/* --- the channels ------------------------------------------------------------------------------------------------------- */

struct channel {
    int playing;
    int keyed;               /* the key state KYONB last set: a channel whose sample ended stays keyed until KYONB drops */
    uint32_t sa, cur, frac;  /* start address, current sample and fraction (16.16) */
    int fmt, loop;
    int16_t sample, prev;
    int32_t adpcm_acc, adpcm_step;
    int32_t loop_acc, loop_step;
    int env_state;            /* 0 attack, 1 decay 1, 2 decay 2, 3 release, 4 off */
    float env;                /* attenuation 0 .. 1023 */
    int lp_hit;
    uint32_t step_r6, step;   /* Pinedra (local, ct_sound.py): the pitch step for register 6's value */
    int step_ok;
    float g_env, g_l, g_r;    /* Pinedra (local, 2026-12-12): the two gains for these inputs (g_key: TL, DISDL, DIPAN) */
    uint32_t g_key;
};
static struct channel ch[64];
static int tr_check;
static int tr_plain;                             /* render_block: the plain way (a check) */

#define CREG(c, i) reg16((c) * 0x80 + (i) * 4)

static const float ar_ms[64] = {
    100000, 100000, 8100, 6900, 6000, 4800, 4000, 3400, 3000, 2400, 2000, 1700, 1500, 1200, 1000, 860, 760, 600, 500, 430,
    380, 300, 250, 220, 190, 150, 130, 110, 95, 76, 63, 55, 47, 38, 31, 27, 24, 19, 15, 13, 12, 9.4f, 7.9f, 6.8f, 6.0f,
    4.7f, 3.8f, 3.4f, 3.0f, 2.4f, 2.0f, 1.8f, 1.6f, 1.3f, 1.1f, 0.93f, 0.85f, 0.65f, 0.53f, 0.44f, 0.40f, 0.35f, 0, 0};
static const float dr_ms[64] = {
    100000, 100000, 118200, 101300, 88600, 70900, 59100, 50700, 44300, 35500, 29600, 25300, 22200, 17700, 14800, 12700,
    11100, 8900, 7400, 6300, 5500, 4400, 3700, 3200, 2800, 2200, 1800, 1600, 1400, 1100, 920, 790, 690, 550, 460, 390,
    340, 270, 230, 200, 170, 140, 110, 98, 85, 68, 57, 49, 43, 34, 28, 25, 22, 18, 14, 12, 11, 8.5f, 7.1f, 6.1f, 5.4f,
    4.3f, 3.6f, 3.1f};

static float env_step(int rate, const float *table);
/* Pinedra (local, 2026-12-12): env_step's 32 values for each table, computed once on the sound thread (the same float
   operations under the same rounding as a call each sample: a division a playing channel a sample was a good part of
   the mix's time in a game) */
static float env_step_ar[32], env_step_dr[32];
static int env_steps_made;
static inline float env_step_t(int rate, const float *table)
{
    if (!env_steps_made) {
        for (int i = 0; i < 32; i++)
            env_step_ar[i] = env_step(i, ar_ms), env_step_dr[i] = env_step(i, dr_ms);
        env_steps_made = 1;
    }
    return (table == ar_ms ? env_step_ar : env_step_dr)[rate & 31];
}
static float env_step(int rate, const float *table)
{
    int r = rate * 2;
    if (r > 63)
        r = 63;
    if (rate == 0)
        return 0;
    float ms = table[r];
    if (ms <= 0)
        return 1024;
    return 1024.0f / (ms * 44.1f);
}

static unsigned long key_ons;
unsigned long aica_key_ons(void) { return key_ons; }
uint32_t aica_arm_pc(void) { return arm.r[15]; }
int aica_arm_running(void) { return arm.running; }

static int16_t fetch_sample(struct channel *k);
static void key_on(int c)
{
    key_ons++;
    struct channel *k = &ch[c];
    const int was_playing = k->playing, was_fmt = k->fmt, was_state = k->env_state;   /* (PORT_DEBUG_KEYON) */
    const float was_env = k->env;
    k->sa = ((CREG(c, 0) & 0x7F) << 16) | CREG(c, 1);
    k->fmt = (CREG(c, 0) >> 7) & 3;
    k->loop = (CREG(c, 0) >> 9) & 1;
    k->cur = 0;
    k->frac = 0;
    k->sample = k->prev = 0;
    k->adpcm_acc = 0;
    k->adpcm_step = 127;
    k->env_state = 0;
    k->env = 1023;
    k->lp_hit = 0;
    k->playing = 1;
    /* (2026-12-31) the first sample counts too: it was left out, and in the coded formats every later one hangs on it (another game's "game over" came out at the wrong scale, off centre). A loop
       back to the very start begins as the voice does */
    if (CREG(c, 2) == 0) k->loop_acc = 0, k->loop_step = 127;
    k->sample = fetch_sample(k);
    static int dbg = -1;
    if (dbg < 0)
        dbg = getenv("PORT_DEBUG_KEYON") != 0;
    if (dbg)
    {
        fprintf(stderr, "keyon %d sa %06X fmt %d loop %d lsa %04X lea %04X env regs %04X %04X%s\n", c, k->sa, k->fmt, k->loop,
                CREG(c, 2), CREG(c, 3), CREG(c, 4), CREG(c, 5), was_playing ? "" : " (was free)");
        if (atoi(getenv("PORT_DEBUG_KEYON")) == 2 && k->fmt >= 2) {        /* 2: the coded voices as files too */
            char name[64]; snprintf(name, sizeof name, "out/adpcm_%06X_%u.bin", k->sa, CREG(c, 3)); FILE *f = fopen(name, "wb");
            if (f) fwrite(RAM + k->sa, 1, CREG(c, 3) / 2 + 1, f), fclose(f);
        }
        if (was_playing)
            fprintf(stderr, "keyon %d TAKEN while it sounded: fmt %d env %.0f state %d\n", c, was_fmt, was_env, was_state);
    }
}

static void key_off(int c)
{
    static int dbg = -1;                         /* (PORT_DEBUG_KEYON) */
    if (dbg < 0)
        dbg = getenv("PORT_DEBUG_KEYON") != 0;
    if (dbg && ch[c].playing)
        fprintf(stderr, "keyoff %d fmt %d cur %X arm pc %06X lr %06X\n", c, ch[c].fmt, ch[c].cur, arm.r[15], arm.r[14]);
    if (ch[c].playing)
        ch[c].env_state = 3;
}

static const int adpcm_diff[16] = {1, 3, 5, 7, 9, 11, 13, 15, -1, -3, -5, -7, -9, -11, -13, -15};
static const int adpcm_scale[16] = {230, 230, 230, 230, 307, 409, 512, 614, 230, 230, 230, 230, 307, 409, 512, 614};

/* the sample at k->cur */
static int16_t fetch_sample(struct channel *k)
{
    uint32_t a;
    switch (k->fmt) {
    case 0:
        a = (k->sa + k->cur * 2) & RAM_MASK;
        return *(int16_t *)(RAM + (a & ~1u));
    case 1:
        a = (k->sa + k->cur) & RAM_MASK;
        return (int16_t)((int8_t)RAM[a] << 8);
    default: {
        a = (k->sa + k->cur / 2) & RAM_MASK;
        int n = (RAM[a] >> ((k->cur & 1) * 4)) & 15;
        k->adpcm_acc += (k->adpcm_step * adpcm_diff[n]) / 8;
        k->adpcm_acc = k->adpcm_acc > 32767 ? 32767 : k->adpcm_acc < -32768 ? -32768 : k->adpcm_acc;
        k->adpcm_step = (k->adpcm_step * adpcm_scale[n]) >> 8;
        k->adpcm_step = k->adpcm_step < 127 ? 127 : k->adpcm_step > 24576 ? 24576 : k->adpcm_step;
        return (int16_t)k->adpcm_acc;
    }
    }
}

/* Pinedra (local, ct_sound.py): 10^(-db/20) from a table in steps of 1/32 dB, 0 from 128 dB on */
static float att_table[128 * 32];
static float att_gain(float db)
{
    if (!(db >= 0.0f))
        return powf(10.0f, -db / 20.0f);
    if (db >= 128.0f)
        return 0.0f;
    if (att_table[0] == 0.0f)
        for (int i = 0; i < 128 * 32; i++)
            att_table[i] = powf(10.0f, -(i / 32.0f) / 20.0f);
    int i = (int)(db * 32.0f + 0.5f);
    return att_table[i < 128 * 32 ? i : 128 * 32 - 1];
}

static const float pan_att_db[16] = {0, 3, 6, 9, 12, 15, 18, 21, 24, 27, 30, 33, 36, 39, 42, 96};

/* (2026-12-29) between two samples the chip goes in a straight line, as Flycast has it; without it (until then, everywhere) a 22 kHz voice came as steps, each sample twice. The line
   goes from the last sample to this one: all a sample late. PND_AICA_LINE=0: steps. another game, not listened to so yet: steps unless 1 */
static int line_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("PND_AICA_LINE");
#if defined(PORT_HOTD2)
        on = !(e && e[0] == '0');
#else
        on = e && e[0] == '1';
#endif
    }
    return on;
}
static inline int32_t between(int32_t prev, int32_t now, uint32_t frac) { return prev + ((now - prev) * (int32_t)(frac >> 4) >> 12); }
static void render_channel(int c, int32_t *l, int32_t *r)
{
    struct channel *k = &ch[c];
    if (!k->playing)
        return;
    uint32_t lsa = CREG(c, 2), lea = CREG(c, 3);
    uint32_t r6 = CREG(c, 6), step;         /* Pinedra (local, ct_sound.py): kept while the register stays */
    if (k->step_ok && k->step_r6 == r6)
        step = k->step;
    else {
        int oct = (r6 >> 11) & 15;
        if (oct & 8)
            oct -= 16;
        uint32_t fns = r6 & 0x3FF;
        double inc = ldexp(1.0 + fns / 1024.0, oct);
        step = (uint32_t)(inc * 65536.0);
        k->step = step, k->step_r6 = r6, k->step_ok = 1;
    }

    /* the envelope */
    uint32_t r4 = CREG(c, 4), r5 = CREG(c, 5);
    int ar = r4 & 31, d1r = (r4 >> 6) & 31, d2r = (r4 >> 11) & 31, rr = r5 & 31, dl = (r5 >> 5) & 31;
    switch (k->env_state) {
    case 0:
        k->env -= env_step_t(ar, ar_ms);
        if (k->env <= 0) { k->env = 0; k->env_state = 1; }
        break;
    case 1:
        k->env += env_step_t(d1r, dr_ms);
        if (k->env >= dl * 32) { k->env = (float)(dl * 32); k->env_state = 2; }
        break;
    case 2:
        k->env += env_step_t(d2r, dr_ms);
        if (k->env >= 1023) k->env = 1023;
        break;
    case 3:
        k->env += env_step_t(rr, dr_ms);
        if (k->env >= 1023) { k->env = 1023; k->playing = 0; return; }
        break;
    }

    /* level: the envelope, TL, and the direct send's level and pan */
    uint32_t r9 = CREG(c, 9), r10 = CREG(c, 10);
    int disdl = (r9 >> 8) & 15, dipan = r9 & 31, tl = (r10 >> 8) & 255;
    if (disdl == 0)
        goto advance;
    {
        /* Pinedra (local, 2026-12-12): the gains again only when what they come from changed (the envelope stands still
           in its sustain, a level and a pan stay while a note sounds) */
        uint32_t key = (uint32_t)tl | ((uint32_t)disdl << 8) | ((uint32_t)dipan << 12) | 0x80000000u;
        float gl, gr;
        if (k->g_key == key && k->g_env == k->env)
            gl = k->g_l, gr = k->g_r;
        else {
            float db = k->env * (96.0f / 1024.0f) + tl * 0.375f + (15 - disdl) * 3.0f;
            float side = pan_att_db[dipan & 15];
            gl = att_gain(db + (dipan & 16 ? 0 : side));    /* Pinedra (local, ct_sound.py) */
            gr = att_gain(db + (dipan & 16 ? side : 0));
            k->g_key = key, k->g_env = k->env, k->g_l = gl, k->g_r = gr;
        }
        int32_t s = line_on() && (step & 0xFFFF) ? between(k->prev, k->sample, k->frac) : k->sample;
        *l += (int32_t)(s * gl);
        *r += (int32_t)(s * gr);
    }
advance:
    k->frac += step;
    while (k->frac >= 65536) {
        k->frac -= 65536;
        k->prev = k->sample;
        k->cur++;
        /* Pinedra (local, 2026-12-14): the end at LEA (CA >= LEA, as Flycast), not a sample past it; a sample that ends
           without a loop leaves its address at 0 (the driver takes a one-shot channel as done when its CA is back at 0) */
        if (k->cur >= lea) {
            k->lp_hit = 1;
            if (k->loop) {
                k->cur = lsa;
                if (k->fmt == 2) {
                    k->adpcm_acc = k->loop_acc;
                    k->adpcm_step = k->loop_step;
                }
            } else {
                k->cur = 0;
                k->playing = 0;
                return;
            }
        }
        if (k->fmt == 2 && k->cur == lsa) {
            k->loop_acc = k->adpcm_acc;
            k->loop_step = k->adpcm_step;
        }
        k->sample = fetch_sample(k);
    }
}

/* (2027-01-01) the common case of a block by itself, in two steps: the voice's own samples, then the gains four at a time. The samples and the state are render_block's own, to the bit
   (PND_AICA_CHECK=2; PND_AICA_STEADY=0: without). 0: a loop's or the sample's end, or a turn of the envelope, lies in the block: the plain way. `e` is the envelope's step; `slow` as below */
#ifdef __ARM_NEON
#include <arm_neon.h>
#define AHEAD 160
/* `n` samples of the coded form from `mem` (the byte of the sample before the first is mem[0]; `odd`: the first lies in its upper half), fetch_sample's results: by itself, so that all it
   needs stays in registers, and two for each byte */
static __attribute__((noinline, hot)) void decode(const uint8_t *mem, int odd, int16_t *o, int n, int32_t *acc_, int32_t *size_)
{
    static const int16_t by[16] = { 1, 3, 5, 7, 9, 11, 13, 15, -1, -3, -5, -7, -9, -11, -13, -15 };
    int32_t acc = *acc_, size = *size_; const int *const scale = adpcm_scale; int16_t *const end = o + n;
#define STEP(b) do { int32_t t = size * by[b]; t += (int32_t)((uint32_t)(t >> 31) >> 29); acc += t >> 3; __asm__("ssat %0, #16, %1" : "=r"(acc) : "r"(acc)); \
        size = size * scale[b] >> 8; if (size < 127) size = 127; if (size > 24576) size = 24576; *o++ = (int16_t)acc; } while (0)
    if (odd && o < end) { const int b = *mem++ >> 4; STEP(b); }
    while (o + 1 < end) { const int v = *mem++, b = v & 15, c = v >> 4; STEP(b); STEP(c); }
    if (o < end) { const int b = *mem & 15; STEP(b); }
#undef STEP
    *acc_ = acc, *size_ = size;
}
static int quick_block(struct channel *k, int n, int32_t *out, uint32_t step, uint32_t lsa, uint32_t lea, float e, int still, int slow, float base, int dipan, int heard, int line)
{
    const uint32_t ahead = (k->frac + (uint32_t)n * step) >> 16, cur = k->cur, sa = k->sa;
    if (step > 0x20000 || ahead > AHEAD || cur + ahead >= lea || (k->fmt == 2 && cur < lsa && cur + ahead >= lsa)) return 0;
    int16_t own[AHEAD + 2], v[64 + 8]; float env = k->env;
    own[0] = k->prev, own[1] = k->sample;
    if (k->fmt == 0) for (uint32_t i = 1; i <= ahead; i++) own[1 + i] = *(const int16_t *)(RAM + ((sa + (cur + i) * 2) & RAM_MASK & ~1u));
    else if (k->fmt == 1) for (uint32_t i = 1; i <= ahead; i++) own[1 + i] = (int16_t)((int8_t)RAM[(sa + cur + i) & RAM_MASK] << 8);
    else if (ahead) {
        const uint32_t first = cur + 1, at = (sa + first / 2) & RAM_MASK;
        if (at + ahead / 2 + 2 > RAM_MASK) return 0;
        decode(RAM + at, first & 1, own + 2, (int)ahead, &k->adpcm_acc, &k->adpcm_step);
    }
    uint32_t frac = k->frac; const int16_t *q = own + 1;
    if (line) for (int i = 0; i < n; i++) { v[i] = (int16_t)between(q[-1], q[0], frac); frac += step, q += frac >> 16, frac &= 0xFFFF; }
    else for (int i = 0; i < n; i++) { v[i] = *q; frac += step, q += frac >> 16, frac &= 0xFFFF; }
    k->cur = cur + ahead, k->frac = frac, k->sample = q[0], k->prev = q[-1];
    if (still || slow) {
        if (slow) k->env = env + e * (float)n;
        if (!heard) return 1;
        const float32x4_t gl = vdupq_n_f32(k->g_l), gr = vdupq_n_f32(k->g_r);
        int i = 0;
        for (; i + 4 <= n; i += 4, out += 8) {
            const float32x4_t f = vcvtq_f32_s32(vmovl_s16(vld1_s16(v + i))); int32x4x2_t o = vld2q_s32(out);
            o.val[0] = vaddq_s32(o.val[0], vcvtq_s32_f32(vmulq_f32(f, gl))), o.val[1] = vaddq_s32(o.val[1], vcvtq_s32_f32(vmulq_f32(f, gr)));
            vst2q_s32(out, o);
        }
        for (; i < n; i++, out += 2) out[0] += (int32_t)(v[i] * k->g_l), out[1] += (int32_t)(v[i] * k->g_r);
        return 1;
    }
    /* the envelope moves: a pair of gains for each sample, from the same table (att_gain) */
    float at[64 + 4]; for (int i = 0; i < n; i++) at[i] = env += e;
    k->env = env, k->g_key = 0;
    if (!heard) return 1;
    const float side = pan_att_db[dipan & 15], tl = base, sl = dipan & 16 ? 0 : side, sr = dipan & 16 ? side : 0;
    if (att_table[0] == 0.0f) att_gain(0);
    for (int i = 0; i < n; i += 4, out += 8) {
        int32_t a[4], b[4]; float l[4], r[4]; const int32x4_t last = vdupq_n_s32(128 * 32 - 1);
        const float32x4_t db = vaddq_f32(vmulq_f32(vld1q_f32(at + i), vdupq_n_f32(96.0f / 1024.0f)), vdupq_n_f32(tl)), t = vdupq_n_f32(32.0f), h = vdupq_n_f32(0.5f);
        vst1q_s32(a, vminq_s32(vcvtq_s32_f32(vaddq_f32(vmulq_f32(vaddq_f32(db, vdupq_n_f32(sl)), t), h)), last));
        vst1q_s32(b, vminq_s32(vcvtq_s32_f32(vaddq_f32(vmulq_f32(vaddq_f32(db, vdupq_n_f32(sr)), t), h)), last));
        for (int m = 0; m < 4; m++) l[m] = att_table[a[m]], r[m] = att_table[b[m]];
        const float32x4_t f = vcvtq_f32_s32(vmovl_s16(vld1_s16(v + i))); int32x4x2_t o = vld2q_s32(out);
        o.val[0] = vaddq_s32(o.val[0], vcvtq_s32_f32(vmulq_f32(f, vld1q_f32(l)))), o.val[1] = vaddq_s32(o.val[1], vcvtq_s32_f32(vmulq_f32(f, vld1q_f32(r))));
        vst2q_s32(out, o);
    }
    return 1;
}
#endif
static unsigned long v_quick, v_plain;
/* (2026-12-27) `n` samples of a channel at once, added to out: render_channel's results, its registers read once */
static void render_block(int c, int n, int32_t *out)
{
    struct channel *k = &ch[c];
    const uint32_t lsa = CREG(c, 2), lea = CREG(c, 3), r6 = CREG(c, 6);
    if (!k->step_ok || k->step_r6 != r6) {
        int oct = (r6 >> 11) & 15;
        if (oct & 8) oct -= 16;
        k->step = (uint32_t)(ldexp(1.0 + (r6 & 0x3FF) / 1024.0, oct) * 65536.0), k->step_r6 = r6, k->step_ok = 1;
    }
    const uint32_t step = k->step, r4 = CREG(c, 4), r5 = CREG(c, 5), r9 = CREG(c, 9), r10 = CREG(c, 10);
    const int disdl = (r9 >> 8) & 15, dipan = r9 & 31, tl = (r10 >> 8) & 255;
    const float ea = env_step_t(r4 & 31, ar_ms), e1 = env_step_t((r4 >> 6) & 31, dr_ms), e2 = env_step_t((r4 >> 11) & 31, dr_ms),
                e3 = env_step_t(r5 & 31, dr_ms), dl = (float)(((r5 >> 5) & 31) * 32);
    const uint32_t key = (uint32_t)tl | ((uint32_t)disdl << 8) | ((uint32_t)dipan << 12) | 0x80000000u;
    float env = k->env;
    int state = k->env_state;
    uint32_t frac = k->frac;
    const int line = line_on() && (step & 0xFFFF);
    /* (2026-12-29) the envelope stands still for the whole block, as most do: one pair of gains, and the products again only for a new sample */
    /* (2026-12-30) and one that fades so slowly that the block's change is below the gain table's step (1/32 dB, 1/3 of an envelope unit):
       the block has its first sample's gains. The arcade House of the Dead 2 has up to 50 voices at once, most of them in such a release.
       PND_AICA_FADE=0: every sample its own */
    static int fade_on = -1;
    if (fade_on < 0) { const char *e = getenv("PND_AICA_FADE"); fade_on = !(e && e[0] == '0'); }
    const float slope = (state == 3 ? e3 : state == 2 ? e2 : e1) * (float)n;
    const int slow = fade_on && state && slope > 0 && slope < 0.33f && env + slope < (state == 1 ? dl : 1023.0f);
    const int still = (state == 2 && (e2 == 0 || env == 1023)) || (state == 1 && e1 == 0 && env < dl);
#ifdef __ARM_NEON
    static int fast = -1; if (fast < 0) { const char *e = getenv("PND_AICA_STEADY"); fast = !(e && e[0] == '0'); }
    if (fast && !tr_plain && (n & 3) == 0 && state && (still || env + slope * 1.01f < (state == 1 ? dl : 1023.0f))) {
        /* (one sum: TL and DISDL are whole numbers of eighths, so its order does not matter but for the envelope's part, which is added to TL's first) */
        if ((still || slow) && disdl && (k->g_key != key || k->g_env != env)) {
            const float db = env * (96.0f / 1024.0f) + tl * 0.375f + (15 - disdl) * 3.0f, side = pan_att_db[dipan & 15];
            k->g_l = att_gain(db + (dipan & 16 ? 0 : side)), k->g_r = att_gain(db + (dipan & 16 ? side : 0)), k->g_key = key, k->g_env = env;
        }
        if (quick_block(k, n, out, step, lsa, lea, state == 3 ? e3 : state == 2 ? e2 : e1, still, slow, tl * 0.375f + (15 - disdl) * 3.0f, dipan, disdl, line)) { v_quick++; return; }
    }
    v_plain++;
#endif
    if (slow || still) {
        if (disdl && (k->g_key != key || k->g_env != env)) {
            const float db = env * (96.0f / 1024.0f) + tl * 0.375f + (15 - disdl) * 3.0f, side = pan_att_db[dipan & 15];
            k->g_l = att_gain(db + (dipan & 16 ? 0 : side));
            k->g_r = att_gain(db + (dipan & 16 ? side : 0));
            k->g_key = key, k->g_env = env;
        }
        const float gl = disdl ? k->g_l : 0, gr = disdl ? k->g_r : 0;
        if (slow) env += slope;
        int32_t s = k->sample, l = (int32_t)(s * gl), r = (int32_t)(s * gr);
        for (int i = 0; i < n; i++, out += 2) {
            if (line) { const int32_t v = between(k->prev, s, frac); out[0] += (int32_t)(v * gl), out[1] += (int32_t)(v * gr); }
            else out[0] += l, out[1] += r;
            frac += step;
            if (frac < 65536) continue;
            do {
                frac -= 65536;
                k->prev = (int16_t)s;
                uint32_t cur = k->cur + 1;
                if (cur >= lea) {
                    k->lp_hit = 1;
                    if (!k->loop) { k->cur = 0; k->playing = 0; goto done; }
                    cur = lsa;
                    if (k->fmt == 2) k->adpcm_acc = k->loop_acc, k->adpcm_step = k->loop_step;
                }
                k->cur = cur;
                if (k->fmt == 2 && cur == lsa) k->loop_acc = k->adpcm_acc, k->loop_step = k->adpcm_step;
                k->sample = (int16_t)(s = fetch_sample(k));
            } while (frac >= 65536);
            l = (int32_t)(s * gl), r = (int32_t)(s * gr);
        }
        goto done;
    }
    for (int i = 0; i < n; i++, out += 2) {
        switch (state) {
        case 0: env -= ea; if (env <= 0) { env = 0; state = 1; } break;
        case 1: env += e1; if (env >= dl) { env = dl; state = 2; } break;
        case 2: env += e2; if (env >= 1023) env = 1023; break;
        case 3: env += e3; if (env >= 1023) { env = 1023; k->playing = 0; goto done; } break;
        }
        if (disdl) {
            if (k->g_key != key || k->g_env != env) {
                float db = env * (96.0f / 1024.0f) + tl * 0.375f + (15 - disdl) * 3.0f;
                float side = pan_att_db[dipan & 15];
                k->g_l = att_gain(db + (dipan & 16 ? 0 : side));
                k->g_r = att_gain(db + (dipan & 16 ? side : 0));
                k->g_key = key, k->g_env = env;
            }
            const int32_t v = line ? between(k->prev, k->sample, frac) : k->sample;
            out[0] += (int32_t)(v * k->g_l);
            out[1] += (int32_t)(v * k->g_r);
        }
        frac += step;
        while (frac >= 65536) {
            frac -= 65536;
            k->prev = k->sample;
            k->cur++;
            if (k->cur >= lea) {
                k->lp_hit = 1;
                if (!k->loop) { k->cur = 0; k->playing = 0; goto done; }
                k->cur = lsa;
                if (k->fmt == 2) k->adpcm_acc = k->loop_acc, k->adpcm_step = k->loop_step;
            }
            if (k->fmt == 2 && k->cur == lsa) k->loop_acc = k->adpcm_acc, k->loop_step = k->adpcm_step;
            k->sample = fetch_sample(k);
        }
    }
done:
    k->env = env, k->env_state = state, k->frac = frac;
}
/* PND_AICA_CHECK: the same samples both ways */
static void block_compare(int c, int n, const int32_t *out)
{
    static unsigned long runs, bad;
    struct channel was = ch[c];
    int32_t a[2 * 64], b[2 * 64];
    memcpy(a, out, 8 * (size_t)n); memcpy(b, out, 8 * (size_t)n);
    if (tr_check == 2) tr_plain = 1, render_block(c, n, a), tr_plain = 0;     /* (PND_AICA_CHECK=2: the steady voices' loop against the plain one) */
    else for (int i = 0; i < n; i++) render_channel(c, &a[2 * i], &a[2 * i + 1]);
    struct channel one = ch[c];
    ch[c] = was;
    render_block(c, n, b);
    static int worst; static double sq, all;
    for (int i = 0; i < 2 * n; i++) { const int d = abs(a[i] - b[i]); if (d > worst) worst = d; sq += (double)d * d; all += (double)(a[i] - out[i]) * (a[i] - out[i]); }
    if ((runs & 0x3FFFF) == 0x3FFFF) fprintf(stderr, "aica check: largest difference of a voice's sample %d of 32768; difference/sound %.2e (power)\n", worst, all > 0 ? sq / all : 0);
    runs++;
    if (tr_check == 2) one.g_key = ch[c].g_key, one.g_env = ch[c].g_env, one.g_l = ch[c].g_l, one.g_r = ch[c].g_r;
    if ((memcmp(&one, &ch[c], sizeof one) || memcmp(a, b, 8 * (size_t)n)) && ++bad < 20) fprintf(stderr, "aica check: channel %d (format %d, state %d) differs\n", c, was.fmt, was.env_state);
    if ((runs & 0xFFFF) == 0) fprintf(stderr, "aica check: %lu channel blocks compared, %lu differ; quick %lu, plain %lu (the check's own among them)\n", runs, bad, v_quick, v_plain);
    ch[c] = was;
}

/* --- registers, timers, interrupts ------------------------------------------------------------------------------------- */

static uint32_t timer_div[3];

static void update_interrupts(void)
{
    uint32_t pend = reg16(0x289C) & reg16(0x28A0);
    uint32_t level = 0;
    if (pend) {
        for (int i = 0; i < 11; i++)
            if (pend & (1u << i)) {
                int b = i > 7 ? 7 : i;
                level = ((reg16(0x28A8) >> b) & 1) | (((reg16(0x28AC) >> b) & 1) << 1) | (((reg16(0x28B0) >> b) & 1) << 2);
                break;
            }
    }
    set_reg16(0x2D00, (uint16_t)level);
    arm.fiq_line = pend != 0;
}

static uint32_t reg_read(uint32_t off, int size)
{
    (void)size;
    if (off == 0x2810) { /* the monitored channel's envelope (EG), its state (SGC) and loop flag (LP) */
        /* Pinedra (local, 2026-12-14): bits 14-13 the envelope's state (0 attack, 1 decay 1, 2 decay 2, 3 release),
           EG 0x1FFF once the 10-bit envelope is past 0x3BF, as the AICA and Flycast report them; a channel that has
           stopped reads as released and silent. The NAOMI driver frees a looping channel only when its state is not
           attack and its EG is above a threshold: with the state always 0 it never freed one, its channels ran out (the
           sound effects stopped after some minutes) and it took the oldest ones, the music's streams */
        int c = (reg16(0x280C) >> 8) & 63;
        uint32_t sgc = !ch[c].playing || ch[c].env_state > 3 ? 3u : (uint32_t)ch[c].env_state;
        uint32_t eg = !ch[c].playing || ch[c].env > 0x3BF ? 0x1FFFu : (uint32_t)ch[c].env;
        uint32_t v = eg | (sgc << 13) | (ch[c].lp_hit ? 0x8000u : 0);
        ch[c].lp_hit = 0;
        return v;
    }
    if (off == 0x2814) { /* its current address */
        int c = (reg16(0x280C) >> 8) & 63;
        return ch[c].cur & 0xFFFF;
    }
    return reg16(off);
}

static void reg_write(uint32_t off, uint32_t v, int size)
{
    (void)size;
    v &= 0xFFFF;
    if (off < 0x2000) {
        int c = off / 0x80, i = (off % 0x80) / 4;
        set_reg16(off, (uint16_t)(i == 0 ? v & 0x7FFF : v));
        if (i == 0 && (v & 0x8000)) { /* KYONEX: every channel keys on or off by its KYONB */
            /* the AICA acts on a change of the key state, not on the bit alone: a channel that is keyed and whose
               sample has run out is not started again by the next KYONEX (another sound's key-on writes it for every
               channel), or every finished sound would replay each time one starts */
            for (int k = 0; k < 64; k++) {
                int want = (CREG(k, 0) & 0x4000) != 0;
                if (want && !ch[k].keyed) {
                    ch[k].keyed = 1;
                    key_on(k);
                } else if (!want && ch[k].keyed) {
                    ch[k].keyed = 0;
                    key_off(k);
                }
            }
        }
        (void)c;
        return;
    }
    switch (off) {
    case 0x2890:
    case 0x2894:
    case 0x2898:
        set_reg16(off, (uint16_t)v);
        timer_div[(off - 0x2890) / 4] = 0;
        return;
    case 0x28A0: /* SCIPD: bit 5 is the software interrupt */
        set_reg16(0x28A0, (uint16_t)(reg16(0x28A0) | (v & 0x20)));
        update_interrupts();
        return;
    case 0x28A4: /* SCIRE: clears pending interrupts */
        set_reg16(0x28A0, (uint16_t)(reg16(0x28A0) & ~v));
        update_interrupts();
        return;
    case 0x289C:
    case 0x28A8:
    case 0x28AC:
    case 0x28B0:
        set_reg16(off, (uint16_t)v);
        update_interrupts();
        return;
    case 0x2D04: /* the interrupt's acknowledge */
        update_interrupts();
        return;
    default:
        set_reg16(off, (uint16_t)v);
    }
}

static void tick_timers(void)
{
    for (int t = 0; t < 3; t++) {
        uint32_t r = reg16(0x2890 + t * 4);
        uint32_t pre = 1u << ((r >> 8) & 7);
        if (++timer_div[t] >= pre) {
            timer_div[t] = 0;
            uint32_t cnt = (r & 255) + 1;
            if (cnt > 255) {
                cnt = 0;
                set_reg16(0x28A0, (uint16_t)(reg16(0x28A0) | (0x40u << t)));
                update_interrupts();
            }
            set_reg16(0x2890 + t * 4, (uint16_t)((r & 0xFF00) | cnt));
        }
    }
}

/* --- the ARM7's program translated (2026-12-27) -------------------------------------------------------------
   The driver this game loads is none that fast_loop below knows, and its main loop never rests: 64 instructions a sample
   through step_arm took most of a core. tr_run (aica_tr_von.h, made by tools/10-port/aica_tr.py) is the same program as C.
   It leaves after a write to the AICA's registers (an interrupt may follow) and wherever it has no block, and step_arm goes
   on. PND_AICA_TR=0: never; PND_AICA_CHECK=1: every 64th run of it is done again by step_arm and compared */
static struct { uint32_t a, was, now; } tr_log[4096];
static int tr_logged, tr_reg_touched;
static inline int tr_note(uint32_t a)
{
    if (__builtin_expect(tr_check, 0) && tr_logged < 4096) {
        tr_log[tr_logged].a = a & RAM_MASK & ~3u;
        tr_log[tr_logged++].was = *(uint32_t *)(RAM + (a & RAM_MASK & ~3u));
    }
    return 0;
}
#define TR_WR(name, type, mask, slow) static inline int name(uint32_t a, uint32_t v) \
{ \
    a &= 0xFFFFFF; \
    if (__builtin_expect(a < 0x800000, 1)) { tr_note(a); *(volatile type *)(RAM + (a & RAM_MASK & ~(uint32_t)mask)) = (type)v; return 0; } \
    slow(a, v); \
    tr_reg_touched = 1; \
    return 1; \
}
TR_WR(tr_wr32, uint32_t, 3, wr32)
TR_WR(tr_wr16, uint16_t, 1, wr16)
TR_WR(tr_wr8, uint8_t, 0, wr8)
static inline uint32_t tr_shift(int type, uint32_t rm, uint32_t amount, int *carry)
{
    if (amount == 0) return rm;
    switch (type) {
    case 0: if (amount >= 32) { *carry = amount == 32 ? rm & 1 : 0; return 0; } *carry = (rm >> (32 - amount)) & 1; return rm << amount;
    case 1: if (amount >= 32) { *carry = amount == 32 ? rm >> 31 : 0; return 0; } *carry = (rm >> (amount - 1)) & 1; return rm >> amount;
    case 2: if (amount >= 32) { *carry = rm >> 31; return (uint32_t)((int32_t)rm >> 31); } *carry = (rm >> (amount - 1)) & 1; return (uint32_t)((int32_t)rm >> amount);
    default: amount &= 31; if (amount == 0) { *carry = rm >> 31; return rm; } *carry = (rm >> (amount - 1)) & 1; return (rm >> amount) | (rm << (32 - amount));
    }
}
#define UNPACK do { const uint32_t p_ = arm.cpsr; N = p_ >> 31; Z = p_ >> 30 & 1; C = p_ >> 29 & 1; V = p_ >> 28 & 1; } while (0)
#define PACK (arm.cpsr = (arm.cpsr & 0x0FFFFFFFu) | (uint32_t)N << 31 | (uint32_t)Z << 30 | (uint32_t)C << 29 | (uint32_t)V << 28)
#define PC(a) do { arm.r[15] = (a); goto enter; } while (0)
#define PCOUT(a) do { arm.r[15] = (a); goto out; } while (0)
/* a write to a register was made: out, with `n` instructions of the block not done */
#define GONE(a, n) do { arm.r[15] = (a); left += (n); goto out; } while (0)
/* the interpreter's instruction: out at it, not done */
#define STEP(a, n) do { arm.r[15] = (a); left += (n) + 1; goto out; } while (0)
#if defined(__arm__) && __has_include("sh4_jit_blocks.h")
#include "aica_jit.h"
#else
#ifdef PORT_HOTD2
#include "aica_tr_hotd.h"                        /* The House of the Dead 2's, made the same way */
#elif defined(PORT_HOTD2A)
#include "aica_tr_hotdarc.h"                     /* the arcade version's: AICA_OUT=... (hotdarc/out/snd.sh) */
#elif defined(PORT_DC)
#include "aica_tr_dc.h"
#else
#include "aica_tr_von.h"
#endif
static int tr_ok;                                /* the program in sound RAM is the one translated */
static void tr_verify(void)
{
    static int on = -1, said = -1;
    if (on < 0) on = !(getenv("PND_AICA_TR") && getenv("PND_AICA_TR")[0] == '0');
    uint64_t h = 0xCBF29CE484222325ull;
    for (unsigned i = 0; on && i < sizeof tr_at / sizeof tr_at[0]; i++) h = (h ^ *(const uint32_t *)(RAM + tr_at[i])) * 0x100000001B3ull;
    const int ok = on && h == TR_SUM;
    tr_ok = ok;
    if (ok != said) { said = ok; fprintf(stderr, "aica: the sound driver %s\n", ok ? "translated" : "interpreted"); }
}
#endif
static void tr_compare(int room);
static unsigned long long tr_done, tr_stepped;
/* the ARM's next `room` instructions; returns how many too many (a block is not left half done) */
static int run_arm(int room)
{
    while (room > 0) {
        if (tr_ok && !(arm.fiq_line && !(arm.cpsr & F_F))) {
            static unsigned nth;
            if (__builtin_expect(tr_check, 0) && (++nth & 63) == 0) tr_compare(room);
            const uint32_t was = arm.r[15];
            const int n = tr_run(room);
            tr_done += (unsigned)n;
            if ((room -= n) <= 0) break;
            if (n && arm.r[15] != was) continue;
        }
        step_arm();
        room--; tr_stepped++;
    }
    return -room;
}
/* the translated run, undone, then the interpreter's of as many instructions */
static void tr_compare(int room)
{
    static unsigned long runs, bad;
    const __typeof__(arm) before = arm;
    int hit[64];                                 /* (reading a channel's loop flag clears it) */
    for (int i = 0; i < 64; i++) hit[i] = ch[i].lp_hit;
    tr_logged = 0, tr_reg_touched = 0;
    const int n = tr_run(room);
    const __typeof__(arm) after = arm;
    const uint32_t at = arm.r[15];
    if (tr_logged < 4096 && !tr_reg_touched) {
        for (int i = tr_logged; i-- > 0;) { tr_log[i].now = *(uint32_t *)(RAM + tr_log[i].a); }
        for (int i = tr_logged; i-- > 0;) *(uint32_t *)(RAM + tr_log[i].a) = tr_log[i].was;
        arm = before;
        for (int i = 0; i < 64; i++) ch[i].lp_hit = hit[i];
        for (int i = 0; i < n; i++) step_arm();
        int d = memcmp(&arm, &after, sizeof arm) != 0;
        for (int i = 0; i < tr_logged; i++) d |= *(uint32_t *)(RAM + tr_log[i].a) != tr_log[i].now;
        runs++;
        if (d && ++bad < 20) {
            fprintf(stderr, "aica check: from %06X, %d instructions, to %06X / %06X:", before.r[15], n, arm.r[15], at);
            for (int i = 0; i < 15; i++) if (arm.r[i] != after.r[i]) fprintf(stderr, " r%d %08X/%08X", i, arm.r[i], after.r[i]);
            fprintf(stderr, " cpsr %08X/%08X\n", arm.cpsr, after.cpsr);
        }
        if ((runs & 0x3FFFF) == 0) fprintf(stderr, "aica check: %lu runs compared, %lu differ\n", runs, bad);
    }
    tr_reg_touched = 0;
}

/* --- the sound thread's step ------------------------------------------------------------------------------------------- */

#define ARM_PER_SAMPLE 64 /* about 2.8 million ARM instructions a second */

static int was_reset = 1;

/* Pinedra (local, ct_sound.py): the driver's scans of empty slots in C. fast_loop: the instructions done for the ARM
   from where it is, at most `room` (whole iterations), 0 if none */
static const uint64_t loop_a = 0xBFE0F89E13F3A51Cull;
/* Pinedra (local, 2026-12-12): the NAOMI game's driver has the same scan at 0x964 with entries of 32 bytes (63 % of its
   instructions in the arcade Crazy Taxi's attract mode, PND_ARM_PROF) */
static const uint64_t loop_a2 = 0xC03638DD71DACBBCull;
/* ... and 0x68E4's scan of 48-byte entries at 0x50FC, its tail at 0x5380 (36 % of the instructions left after the one
   above) */
static const uint64_t loop_c3 = 0x4C0B188927EA9A0Bull;
static const uint64_t loop_c4 = 0x302B06EBD0963583ull;
static const uint64_t loop_b = 0x14891BD421928F78ull;
static const uint64_t loop_c = 0x4C0B4C8927EAF267ull;
static const uint64_t loop_c2 = 0x302AFAEBD096211Full;
static int fast_on = -1;
static unsigned long long fast_steps, all_steps;

/* Pinedra (local, 2026-12-12, for measurements): PND_ARM_PROF=FILE counts the sound CPU's program counter at each
   instruction it steps (by word of sound RAM) and writes at exit FILE (pairs of u32: the address, the count) and FILE.ram
   (sound RAM as it is then), to find the driver's hot loops */
static uint32_t *arm_prof;
void pnd_arm_prof_write(void)
{
    const char *fn = getenv("PND_ARM_PROF");
    FILE *f = fn && arm_prof ? fopen(fn, "wb") : 0;
    if (!f)
        return;
    for (uint32_t i = 0; i < (RAM_MASK + 1) / 4; i++)
        if (arm_prof[i]) {
            uint32_t w[2] = { i * 4, arm_prof[i] };
            fwrite(w, 4, 2, f);
        }
    fclose(f);
    char rn[512];
    snprintf(rn, sizeof rn, "%s.ram", fn);
    f = fopen(rn, "wb");
    if (f) {
        fwrite(RAM, 1, RAM_MASK + 1, f);
        fclose(f);
    }
}

/* whether the driver's n words at a place are the loop meant: by a checksum (FNV-1a over words), so that none of the driver's code stands here */
static int code_is(uint32_t at, uint64_t sum, int n)
{
    uint64_t x = 0xcbf29ce484222325ull;
    for (int i = 0; i < n; i++)
        x = (x ^ *(const uint32_t *)(RAM + ((at + 4 * i) & RAM_MASK))) * 0x100000001b3ull;
    return x == sum;
}
static int in_ram(uint32_t a) { return (a & 0xFFFFFF) < 0x800000; }
static uint8_t ram8(uint32_t a) { return RAM[a & 0xFFFFFF & RAM_MASK]; }
/* the flags of a - b (CMP, SUBS) */
static uint32_t sub_flags(uint32_t a, uint32_t b)
{
    uint32_t r = a - b;
    return (r & F_N) | (r == 0 ? F_Z : 0) | (a >= b ? F_C : 0) | ((((a ^ b) & (a ^ r)) >> 31) ? F_V : 0);
}
#define NZCV (F_N | F_Z | F_C | F_V)

static int fast_loop(int room)
{
    /* the place in sound RAM: the ARM may run the driver at one of its mirrors (it is not stopped while the driver is
       copied in when its reset falls between two of this thread's runs, and goes on from where it was), and goes on
       at the same mirror */
    uint32_t r15 = arm.r[15], a24 = r15 & 0xFFFFFF;
    if (a24 >= 0x800000)
        return 0;
    uint32_t pc = a24 & RAM_MASK, base = r15 - pc;
    if (pc != 0xA34 && pc != 0xA04 && pc != 0x68E4 && pc != 0x964 && pc != 0x50FC)
        return 0;
    if (arm.fiq_line && !(arm.cpsr & F_F))
        return 0;                                /* the interrupt first */
    int done = 0;
    if (pc == 0x964 && code_is(0x964, loop_a2, 7)) {
        /* looks for an entry with bit 7 set among 64 of 32 bytes: sl the entry, r9 the count */
        uint32_t sl = arm.r[10], r9 = arm.r[9], r0 = arm.r[0], fl = arm.cpsr & NZCV;
        while (room - done >= 7 && in_ram(sl) && !(ram8(sl) & 0x80)) {
            r0 = ram8(sl);
            sl += 0x20, r9 += 1;
            fl = sub_flags(r9, 0x40);
            done += 7;
            if (r9 == 0x40) {
                pc = 0x980;
                break;
            }
        }
        if (done)
            arm.r[0] = r0, arm.r[9] = r9, arm.r[10] = sl, arm.cpsr = (arm.cpsr & ~NZCV) | fl, arm.r[15] = base + pc;
    } else if (pc == 0xA34 && code_is(0xA34, loop_a, 7)) {
        /* the same with entries of 64 bytes */
        uint32_t sl = arm.r[10], r9 = arm.r[9], r0 = arm.r[0], fl = arm.cpsr & NZCV;
        while (room - done >= 7 && in_ram(sl) && !(ram8(sl) & 0x80)) {
            r0 = ram8(sl);
            sl += 0x40, r9 += 1;
            fl = sub_flags(r9, 0x40);
            done += 7;
            if (r9 == 0x40) {
                pc = 0xA50;
                break;
            }
        }
        if (done)
            arm.r[0] = r0, arm.r[9] = r9, arm.r[10] = sl, arm.cpsr = (arm.cpsr & ~NZCV) | fl, arm.r[15] = base + pc;
    } else if (pc == 0xA04 && code_is(0xA04, loop_b, 7)) {
        /* the next entry of 96 bytes with bit 7 set, up to r4: the turns that go on (not the end, bit 7 clear) */
        uint32_t r8 = arm.r[8], r4 = arm.r[4], r0 = arm.r[0], fl = arm.cpsr & NZCV;
        while (room - done >= 7) {
            uint32_t n = r8 + 0x60;
            if (n == r4 || !in_ram(n) || (ram8(n) & 0x80))
                break;
            r8 = n, r0 = ram8(n);
            fl = (sub_flags(n, r4) & (F_C | F_V)) | F_Z;  /* TST leaves C and V from the CMP; r0 & 0x80 is 0 */
            done += 7;
        }
        if (done)
            arm.r[0] = r0, arm.r[8] = r8, arm.cpsr = (arm.cpsr & ~NZCV) | fl;
    } else if (pc == 0x50FC && code_is(0x50FC, loop_c3, 3) && code_is(0x5380, loop_c4, 3)) {
        /* passes over entries of 48 bytes whose first byte is 0: r8 the entry, r9 how many are left */
        uint32_t r8 = arm.r[8], r9 = arm.r[9], r3 = arm.r[3], fl = arm.cpsr & NZCV;
        while (room - done >= 6 && in_ram(r8) && ram8(r8) == 0) {
            r3 = 0;
            r8 += 0x30;
            fl = sub_flags(r9, 1);
            r9 -= 1;
            done += 6;
            if (r9 == 0) {
                pc = 0x538C;
                break;
            }
        }
        if (done)
            arm.r[3] = r3, arm.r[8] = r8, arm.r[9] = r9, arm.cpsr = (arm.cpsr & ~NZCV) | fl, arm.r[15] = base + pc;
    } else if (pc == 0x68E4 && code_is(0x68E4, loop_c, 3) && code_is(0x6B98, loop_c2, 3)) {
        /* the same in another place */
        uint32_t r8 = arm.r[8], r9 = arm.r[9], r3 = arm.r[3], fl = arm.cpsr & NZCV;
        while (room - done >= 6 && in_ram(r8) && ram8(r8) == 0) {
            r3 = 0;
            r8 += 0x30;
            fl = sub_flags(r9, 1);
            r9 -= 1;
            done += 6;
            if (r9 == 0) {
                pc = 0x6BA4;
                break;
            }
        }
        if (done)
            arm.r[3] = r3, arm.r[8] = r8, arm.r[9] = r9, arm.cpsr = (arm.cpsr & ~NZCV) | fl, arm.r[15] = base + pc;
    }
    return done;
}

/* mix frames of the AICA into out (stereo, added) */
/* Pinedra (local, ct_scene.py): the ARM's state between the sound thread's step and a thread that waits for the
   driver (pnd_sound_wait) */
static pthread_mutex_t arm_mutex = PTHREAD_MUTEX_INITIALIZER;

/* Pinedra (local, ct_scene.py): a turn of one of the library's loops that wait for the sound driver's answer: the
   ARM's next 256 instructions now, on the waiting thread, when it runs (not while its reset is held, or has been and
   the sound thread has not started it again) */
void pnd_sound_wait(void)
{
    pthread_mutex_lock(&arm_mutex);
    const int runs = arm.running && !was_reset && !(reg16(0x2C00) & 1);
    if (runs)
        for (int i = 0; i < 256;) {
            int n = fast_on > 0 ? fast_loop(256 - i) : 0;
            if (n) {
                i += n;
                continue;
            }
            step_arm();
            i++;
        }
    pthread_mutex_unlock(&arm_mutex);
    if (!runs) usleep(100);                  /* not started yet: the sound thread does that at its next samples */
}

/* The ARM's reset line (the common register 0x2C00, bit 0) as it is written (hw.c: the write comes through the register
   model in a build where it can, a program run in the interpreter). The sound thread looks at the line once a sample; a
   game that holds the reset only while it copies its driver into sound RAM (the arcade Crazy Taxi: well under a
   millisecond here) would be missed, and the ARM would run on from where it was, in the new driver's bytes. A reset
   seen here stops the ARM at once and is remembered until the sound thread has started it again */
void aica_reset_line(uint32_t v)
{
    pthread_mutex_lock(&arm_mutex);
    if (v & 1) {
        arm.running = 0;
        was_reset = 1;
    }
    pthread_mutex_unlock(&arm_mutex);
}

static int old_way(void)                 /* PND_AICA_OLD=1, PND_ARM_PROF, PND_AICA_STATS: the way below */
{
    static int old = -1;
    if (old < 0) old = getenv("PND_AICA_OLD") || getenv("PND_ARM_PROF") || getenv("PND_AICA_STATS");
    return old;
}
/* (2026-12-27) the ARM and its timers for AICA_BATCH samples, then the channels for as many: what the driver
   writes to a channel's registers is heard up to 16 samples (0.4 ms) early. PND_AICA_BATCH=1: sample by sample */
void aica_render_von(int32_t *out, int frames)
{
    static int batch, over;
    static unsigned long seen;
#ifdef PORT_STATES
    { extern volatile int state_paused; if (state_paused) return; }     /* the OSD's Pause (state.c) */
#endif
    if (!batch) {
        const char *e = getenv("PND_AICA_BATCH");
        batch = e ? atoi(e) : 16;
        batch = batch < 1 ? 1 : batch > 64 ? 64 : batch;
        tr_check = getenv("PND_AICA_CHECK") ? atoi(getenv("PND_AICA_CHECK")) == 2 ? 2 : 1 : 0;
    }
    for (int f = 0; f < frames;) {
        const int n = frames - f < batch ? frames - f : batch;
        pthread_mutex_lock(&arm_mutex);
        if (reg16(0x2C00) & 1)
            arm.running = 0, was_reset = 1;
        else if (was_reset) {
            arm_reset();
            update_interrupts();
            was_reset = 0;
            tr_verify();
            over = 0;
        }
        if (seen / 22050 != (seen + (unsigned)n) / 22050) tr_verify();   /* the program is still that: twice a second */
        seen += (unsigned)n;
        for (int i = 0; i < n; i++) {
            if (arm.running) over = run_arm(ARM_PER_SAMPLE - over);
            tick_timers();
        }
        pthread_mutex_unlock(&arm_mutex);
        for (int c = 0; c < 64; c++)
            if (ch[c].playing) {
                if (__builtin_expect(tr_check, 0)) block_compare(c, n, out + 2 * f);
                render_block(c, n, out + 2 * f);
            }
        f += n;
    }
}

void aica_render(int32_t *out, int frames)
{
    if (!old_way()) { aica_render_von(out, frames); return; }
    for (int f = 0; f < frames; f++) {
        pthread_mutex_lock(&arm_mutex);          /* Pinedra (local, ct_scene.py) */
        int reset = reg16(0x2C00) & 1;
        if (reset)
            arm.running = 0, was_reset = 1;
        else if (was_reset) {
            arm_reset();
            update_interrupts();
            was_reset = 0;
        }
        if (fast_on < 0) {                       /* Pinedra (local, ct_sound.py) */
            const char *e = getenv("PND_AICA_FAST");
            fast_on = !(e && e[0] == '0');     /* each shortcut checks the driver's code words before it acts */
        }
        if (arm.running) {
            static int prof = -1;               /* Pinedra (local): PND_ARM_PROF */
            if (prof < 0) {
                prof = getenv("PND_ARM_PROF") != 0;
                if (prof) {
                    arm_prof = calloc((RAM_MASK + 1) / 4, sizeof *arm_prof);
                    prof = arm_prof != 0;
                    if (prof)
                        atexit(pnd_arm_prof_write);
                }
            }
            for (int i = 0; i < ARM_PER_SAMPLE;) {
                /* (the scans start at these places only: fast_loop is not called for every instruction) */
                uint32_t pc_ = arm.r[15] & 0xFFFFFF & RAM_MASK;
                int n = fast_on && (pc_ == 0x964 || pc_ == 0x50FC || pc_ == 0xA34 || pc_ == 0xA04 || pc_ == 0x68E4)
                        ? fast_loop(ARM_PER_SAMPLE - i) : 0;
                if (n) {
                    i += n;
                    fast_steps += (unsigned long long)n;
                    continue;
                }
                if (prof)
                    arm_prof[(arm.r[15] & RAM_MASK) >> 2]++;
                step_arm();
                i++;
            }
            all_steps += ARM_PER_SAMPLE;
            if ((all_steps & ((1ull << 25) - 1)) == 0) {      /* every 524,288 samples: about 12 s */
                static int log = -1;
                if (log < 0)
                    log = getenv("PND_SOUND_LOG") && getenv("PND_SOUND_LOG")[0] == '1';
                if (log)
                    fprintf(stderr, "aica: %.1f %% of the ARM's instructions done as C (the ARM at %08X)\n",
                            100.0 * fast_steps / all_steps, arm.r[15]);
            }
        }
        tick_timers();
        pthread_mutex_unlock(&arm_mutex);        /* Pinedra (local, ct_scene.py) */
        int32_t l = 0, r = 0;
        static int st = -1;                      /* Pinedra (local, 2026-12-14): PND_AICA_STATS=1, a probe */
        if (st < 0)
            st = getenv("PND_AICA_STATS") && atoi(getenv("PND_AICA_STATS")) != 0;
        if (__builtin_expect(st > 0, 0)) {
            static double e[64];
            static unsigned n[64], frames_seen;
            for (int c = 0; c < 64; c++) {
                int32_t l0 = l, r0 = r;
                int was = ch[c].playing;
                render_channel(c, &l, &r);
                if (was) {
                    double a = l - l0, b = r - r0;
                    e[c] += a * a + b * b;
                    n[c]++;
                }
            }
            if (++frames_seen == 88200) {        /* every two seconds of sound */
                extern unsigned long port_frames;
                fprintf(stderr, "aica stats at frame %lu:", port_frames);
                for (int c = 0; c < 64; c++)
                    if (n[c] || ch[c].playing)
                        fprintf(stderr, " %d:f%d%s%s rms %.0f (%u) cur %X/%X sa %X env %.0f;", c, ch[c].fmt, ch[c].playing ? "p" : "",
                                ch[c].keyed ? "k" : "", n[c] ? sqrt(e[c] / n[c]) : 0.0, n[c], ch[c].cur, CREG(c, 3), ch[c].sa,
                                ch[c].env);
                fprintf(stderr, "\n");
                memset(e, 0, sizeof e);
                memset(n, 0, sizeof n);
                frames_seen = 0;
            }
        } else
            for (int c = 0; c < 64; c++)
                render_channel(c, &l, &r);
        out[f * 2] += l;
        out[f * 2 + 1] += r;
    }
}
#ifdef PORT_STATES                               /* save states (state.c) */
void st_do(void *p, uint32_t n);
int st_loading(void);
void aica_state_lock(int on) { if (on) pthread_mutex_lock(&arm_mutex); else pthread_mutex_unlock(&arm_mutex); }
void aica_state(void)
{
    st_do(&arm, sizeof arm); st_do(ch, sizeof ch); st_do(timer_div, sizeof timer_div); st_do(&was_reset, sizeof was_reset);
    if (st_loading()) tr_verify();
}
#endif
