/* aica_jit.h: the sound CPU's program (the AICA's ARM7) turned into the ARM's while the game runs, block by block, as it is first come to: what aica_tr.py does beforehand, for a
   program that holds none of the game's code (sh4_jit.c does the same for the game itself). Included by aica.c in the place of aica_tr_*.h: tr_run() and tr_verify().
   An ARM7 instruction is one of ours too: its registers are fetched from `arm`, it runs with others in their places, and what it wrote is put back. In a block r4 is `arm`, r5 sound RAM,
   r6 the blocks' places, r7 the instructions left to do, r11 the flags while they are not in the processor's own. What touches the AICA's registers is left to step_arm. */
#include <stddef.h>
#include <sys/mman.h>
void __clear_cache(void *, void *);
#define J_TOP 0x10000u                           /* words: the program lies in the first 256 KB */
#define J_ROOM (2u << 20)
#define J_WORDS 40000
static uint32_t *j_buf, *j_out, *j_at[J_TOP], *j_enter, *j_quit, *j_disp, *j_note;
static struct { uint32_t a, w; } j_seen[J_WORDS]; static int j_nseen;
static struct { uint32_t *site, pc; } j_link[6000]; static int j_nlink;
static int j_host, j_mem;                        /* the flags are in the processor's own; in r11 */
#define JE(x) (*j_out++ = (uint32_t)(x))
#define JR(n) ((uint32_t)(offsetof(__typeof__(arm), r) + 4 * (n)))
static void j_ldr(int d, int n) { JE(0xE5940000u | (uint32_t)d << 12 | JR(n)); }
static void j_str(int d, int n) { JE(0xE5840000u | (uint32_t)d << 12 | JR(n)); }
static void j_movi(int d, uint32_t v) { JE(0xE3000000u | (v & 0xF000) << 4 | (uint32_t)d << 12 | (v & 0xFFF)); if (v >> 16) JE(0xE3400000u | (v >> 12 & 0xF0000) | (uint32_t)d << 12 | (v >> 16 & 0xFFF)); }
static void j_reg(int d, int n, uint32_t pc) { if (n == 15) j_movi(d, pc); else j_ldr(d, n); }
static uint32_t j_rel(const uint32_t *at, const uint32_t *to) { return (uint32_t)(to - at - 2) & 0xFFFFFF; }
static void j_b(uint32_t cc, const uint32_t *to) { JE(cc << 28 | 0x0A000000u | j_rel(j_out, to)); }
static void j_here(uint32_t *site) { *site = (*site & 0xFF000000u) | j_rel(site, j_out); }
static void j_tomem(void) { if (!j_mem) { JE(0xE10FB000u); j_mem = 1; } }
static void j_tohost(void) { if (!j_host) { JE(0xE128F00Bu); j_host = 1; } }
static void j_step(uint32_t a, int left) { j_movi(0, a); JE(0xE2877000u | (uint32_t)(left + 1)); j_b(14, j_quit); }
static void j_go(uint32_t pc)
{
    uint32_t *t = pc / 4 < J_TOP ? j_at[pc / 4] : 0;
    if (t) { j_b(14, t); return; }
    if (j_nlink < 6000) j_link[j_nlink].site = j_out, j_link[j_nlink++].pc = pc;
    JE(0xE1A00000u); j_movi(0, pc); j_b(14, j_quit);
}
static void j_notes(uint32_t a) { tr_note(a); }
static void j_parts(void)
{
    uint32_t *v = j_out; JE(0xE51FF004u); JE((uint32_t)(uintptr_t)j_notes);
    j_note = j_out; JE(0xE92D500Fu); JE(0xEB000000u | j_rel(j_out, v)); JE(0xE8BD900Fu);
    /* r0 `arm`, r1 the block, r2 how many, r3 the places */
    j_enter = j_out; JE(0xE92D4FF8u); JE(0xE1A04000u); JE(0xE1A06003u); JE(0xE1A07002u); j_movi(5, (uint32_t)(uintptr_t)RAM); JE(0xE594B000u | offsetof(__typeof__(arm), cpsr)); JE(0xE12FFF11u);
    j_disp = j_out; JE(0xE3100003u); JE(0x01A0C120u); JE(0x035C0801u); JE(0x3796C10Cu); JE(0x23A0C000u); JE(0x13A0C000u); JE(0xE35C0000u); JE(0x112FFF1Cu);
    j_quit = j_out; j_str(0, 15); JE(0xE5941000u | offsetof(__typeof__(arm), cpsr)); JE(0xE3C1120Fu); JE(0xE20BB20Fu); JE(0xE181100Bu); JE(0xE5841000u | offsetof(__typeof__(arm), cpsr)); JE(0xE1A00007u); JE(0xE8BD8FF8u);
}
/* the address in r0: sound RAM (then r0 is its place there), or else step_arm's; `last`: how far the last word is behind it */
static void j_chk(uint32_t a, int left, uint32_t last, uint32_t low)
{
    if (last) { JE(0xE280C000u | last); JE(0xE18CC000u); JE(0xE31C0502u); } else JE(0xE3100502u);
    uint32_t *j = j_out; JE(0x0A000000u); j_step(a, left); j_here(j);
    if (RAM_MASK == 0x7FFFFFu) JE(0xE3C004FFu); else JE(0xE7E00050u | (uint32_t)(31 - __builtin_clz(RAM_MASK)) << 16);
    if (low) JE(0xE3C00000u | low);
}
/* one instruction, at `a`, with `left` of its block behind it; returns 1 when the block ends with it (it has gone elsewhere, or always leaves) */
static int j_one(uint32_t a, uint32_t op, int left)
{
    const uint32_t t = op >> 25 & 7, cc = op >> 28; const int rd = op >> 12 & 15, rn = op >> 16 & 15, rm = op & 15, st = op >> 20 & 1;
    uint32_t *over = 0; int end = 0, mem = 0, sets = 0;
    const int mul = t == 0 && (op & 0x0FC000F0) == 0x90, mull = t == 0 && (op & 0x0F8000F0) == 0x00800090, half = t == 0 && (op & 0x0E000090) == 0x90 && op & 0x60;
    const int bx = (op & 0x0FFFFFF0) == 0x012FFF10, o = op >> 21 & 15, test = o >= 8 && o <= 11;
    int odd = cc == 15 || t >= 6 || (t == 0 && (op & 0x0FB00FF0) == 0x01000090) || (half && rd == 15) || (t <= 1 && !mul && !mull && !half && !bx && ((test && !st) || (rd == 15 && !test && st))) || (t == 4 && op & 1u << 22);
    if (t == 0 && !mul && !mull && !half && (op & 0x90) == 0x90) odd = 1;
    if (odd) { j_tomem(); j_step(a, left); return 1; }
    if (cc < 14) { j_tohost(); if (!(t <= 1 && !half) || bx || (rd == 15 && !test && !mul && !mull)) j_tomem(); over = j_out; JE((cc ^ 1) << 28 | 0x0A000000u); }
    if (t == 5) {
        j_tomem(); if (op >> 24 & 1) { j_movi(0, a + 4); j_str(0, 14); }
        j_go((a + 8 + (uint32_t)((int32_t)(op << 8) >> 6)) & 0xFFFFFFFFu); end = 1;
    } else if (bx) { j_tomem(); j_reg(0, rm, a + 8); JE(0xE3C00001u); j_b(14, j_disp); end = 1; }
    else if (mul) {
        if (st) j_tohost(), sets = 1;
        j_reg(1, rm, a + 8); j_reg(2, op >> 8 & 15, a + 8); if (op >> 21 & 1) j_reg(3, rd, a + 8);
        JE(0xE0000090u | (op & 0x00300000u) | 0u << 16 | 3u << 12 | 2u << 8 | 1u); if (!(op >> 21 & 1)) j_out[-1] &= ~0xF000u; j_str(0, rn);
    } else if (mull) {
        if (st) j_tohost(), sets = 1;
        j_reg(1, rm, a + 8); j_reg(2, op >> 8 & 15, a + 8); if (op >> 21 & 1) { j_ldr(3, rd); j_ldr(0, rn); }
        JE(0xE0800090u | (op & 0x00700000u) | 0u << 16 | 3u << 12 | 2u << 8 | 1u); j_str(3, rd); j_str(0, rn);
    } else if (t <= 1 && !half) {
        const int imm = t == 1, byreg = !imm && op >> 4 & 1, logical = o < 2 || o == 8 || o == 9 || o >= 12; const uint32_t pc = a + (byreg ? 12 : 8);
        if (o == 5 || o == 6 || o == 7 || (!imm && !byreg && (op & 0xFE0) == 0x60) || (st && logical)) j_tohost();
        if (o != 13 && o != 15) j_reg(1, rn, pc);
        if (!imm) j_reg(2, rm, pc);
        if (byreg) j_ldr(3, op >> 8 & 15);
        uint32_t w = (op & 0x0FF00000u) | 0xE0000000u | (o != 13 && o != 15 ? 1u << 16 : 0) | (op & 0xFFFu);
        if (!imm) w = (w & ~0xFu) | 2u; if (byreg) w = (w & ~0xF00u) | 3u << 8;
        JE(w); if (st) sets = 1;
        if (!test) { if (rd == 15) { j_tomem(); j_b(14, j_disp); end = 1; } else j_str(0, rd); }
    } else if (t == 4) {
        const uint32_t list = op & 0xFFFF; const int n = __builtin_popcount(list), up = op >> 23 & 1, pre = op >> 24 & 1, wb = op >> 21 & 1; mem = 1;
        if (!n) { j_tomem(); j_step(a, left); return 1; }
        j_tomem(); j_reg(1, rn, a + 8); const int off = up ? pre ? 4 : 0 : -(pre ? 4 * n : 4 * n - 4);
        JE((off < 0 ? 0xE2410000u : 0xE2810000u) | (uint32_t)(off < 0 ? -off : off)); if (wb) JE((up ? 0xE2813000u : 0xE2413000u) | (uint32_t)(4 * n));
        j_chk(a, left, (uint32_t)(4 * n - 4), 3); int k = 0;
        if (st) {
            JE(0xE0850000u); if (wb) j_str(3, rn);
            for (int i = 0; i < 15; i++) if (list >> i & 1) { JE(0xE5902000u | (uint32_t)(4 * k++)); j_str(2, i); }
            if (list >> 15) { JE(0xE5900000u | (uint32_t)(4 * k)); JE(0xE3C00003u); j_b(14, j_disp); end = 1; }
        } else {
            if (tr_check) for (int i = 0; i < n; i++) { JE(0xEB000000u | j_rel(j_out, j_note)); JE(0xE2800004u); if (i == n - 1) JE(0xE2400000u | (uint32_t)(4 * n)); }
            JE(0xE0850000u);
            for (int i = 0; i < 16; i++) if (list >> i & 1) { j_reg(2, i, a + 12); JE(0xE5802000u | (uint32_t)(4 * k++)); }
            if (wb) j_str(3, rn);
        }
    } else {      /* a word, a byte, a half */
        const int up = op >> 23 & 1, pre = op >> 24 & 1, wb = !pre || op >> 21 & 1, byte = !half && op >> 22 & 1, sh = op >> 5 & 3; mem = 1;
        if (!half && t == 3 && op & 0x10) { j_tomem(); j_step(a, left); return 1; }
        if (!half && t == 3 && (op & 0xFE0) == 0x60) j_tohost();
        j_reg(1, rn, a + 8);
        const uint32_t as = up ? 0xE0813000u : 0xE0413000u;
        if (half ? op >> 22 & 1 : t == 2) { const uint32_t v = half ? (op >> 4 & 0xF0) | (op & 15) : op & 0xFFF; if (v < 256) JE((up ? 0xE2813000u : 0xE2413000u) | v); else { j_movi(2, v); JE(as | 2u); } }
        else { j_reg(2, rm, a + 8); JE(as | 2u | (half ? 0 : op & 0xFE0u)); }
        JE(pre ? 0xE1A00003u : 0xE1A00001u);
        j_tomem(); j_chk(a, left, 0, half ? sh == 2 ? 0 : 1 : (!byte && !st) ? 3 : 0);
        if (st) {
            if (half) JE(sh == 1 ? 0xE19520B0u : sh == 2 ? 0xE19520D0u : 0xE19520F0u);
            else if (byte) JE(0xE7D52000u);
            else { JE(0xE3C0C003u); JE(0xE795200Cu); JE(0xE2000003u); JE(0xE1A00180u); JE(0xE1A02072u); }
            if (wb && (half || rn != rd)) j_str(3, rn);
            if (rd == 15) { JE(0xE3C20003u); j_b(14, j_disp); end = 1; } else j_str(2, rd);
        } else {
            if (tr_check) JE(0xEB000000u | j_rel(j_out, j_note));
            j_reg(2, rd, a + 12); JE(half ? 0xE18520B0u : byte ? 0xE7C52000u : 0xE7852000u);
            if (wb) j_str(3, rn);
        }
    }
    if (mem) j_host = 0, j_mem = 1;
    else if (sets) j_host = 1, j_mem = 0;
    if (over) { j_here(over); if (end) { if (t == 5 || bx || rd == 15 || t == 4) j_host = !mem, j_mem = 1; } return 0; }
    return end;
}
static uint32_t *j_make(uint32_t pc)
{
    if (!j_buf) { j_buf = mmap(0, J_ROOM, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); if (j_buf == MAP_FAILED) { perror("aica_jit: memory"); exit(2); } j_out = j_buf; j_parts(); __clear_cache(j_buf, j_out); }
    if (j_out > j_buf + J_ROOM / 4 - 8000 || j_nseen > J_WORDS - 64) return 0;
    uint32_t *from = j_out, a = pc; int n = 0;
    /* up to what may leave, or 40 */
    while (n < 40) {
        const uint32_t op = *(const uint32_t *)(RAM + a), k = op >> 25 & 7; n++; a += 4;
        if ((op >> 28 == 15 || k >= 5 || (op & 0x0FFFFFF0) == 0x012FFF10 || (k == 4 && op >> 20 & 1 && op & 0x8000) || (k <= 3 && (op >> 12 & 15) == 15 && !(k <= 1 && (op >> 23 & 3) == 2 && op >> 20 & 1) && (k <= 1 || op >> 20 & 1)))) break;
    }
    JE(0xE3570000u); uint32_t *none = j_out; JE(0xCA000001u); (void)none; { uint32_t *q = j_out; JE(0xE1A00000u); JE(0xE1A00000u); JE(0xE2577000u | (uint32_t)n);
        j_at[pc / 4] = from; j_host = 0, j_mem = 1; int end = 0;
        for (int i = 0; i < n && !end; i++) { const uint32_t x = pc + 4 * (uint32_t)i, op = *(const uint32_t *)(RAM + x); j_seen[j_nseen].a = x; j_seen[j_nseen++].w = op; end = j_one(x, op, n - 1 - i); }
        if (!end) { j_tomem(); j_go(a); }
        /* (nothing left to do: out at this place) */
        q[0] = 0xEA000000u | j_rel(q, j_out); j_movi(0, pc); j_b(14, j_quit); }
    for (int i = 0; i < j_nlink; i++) if (j_link[i].pc == pc) { *j_link[i].site = 0xEA000000u | j_rel(j_link[i].site, from); __clear_cache(j_link[i].site, j_link[i].site + 1); j_link[i] = j_link[--j_nlink]; i--; }
    __clear_cache(from, j_out);
    return from;
}
static int tr_run(int room)
{
    int left = room;
    while (left > 0) {
        const uint32_t pc = arm.r[15]; uint32_t *t;
        if (pc / 4 >= J_TOP || pc & 3 || (!(t = j_at[pc / 4]) && !(t = j_make(pc)))) break;
        left = ((int (*)(void *, void *, int, void *))(uintptr_t)j_enter)(&arm, t, left, j_at);
        if (arm.r[15] / 4 < J_TOP && !j_at[arm.r[15] / 4]) continue;      /* (a place not come to before) */
        break;
    }
    return room - left;
}
static int tr_ok;
static void tr_verify(void)                      /* the program that was turned is still the one in sound RAM: else from the beginning */
{
    static int on = -1;
    if (on < 0) on = !(getenv("PND_AICA_TR") && getenv("PND_AICA_TR")[0] == '0');
    tr_ok = on;
    for (int i = 0; i < j_nseen; i++) if (*(const uint32_t *)(RAM + j_seen[i].a) != j_seen[i].w) {
        static int said; if (said++ < 5) fprintf(stderr, "aica: another sound program (at %X): made again\n", j_seen[i].a);
        j_nseen = j_nlink = 0; memset(j_at, 0, sizeof j_at); j_out = j_buf; j_parts(); __clear_cache(j_buf, j_out); break;
    }
}
