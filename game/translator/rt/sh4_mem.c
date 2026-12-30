/* sh4_mem.c (Virtual-On, 2026-12-27): the way of an address that is not RAM's, for the translated units with SH4_ASM_MEM
   (sh4_core.h sh4_ard, sh4_awr): entered with the address in r0 and a store's words in r1, r2; every register but r0, ip
   and lr is kept; back with the address the instruction in line is to use */
#include "sh4_core.h"
#if defined(__arm__)
u32 sh4_mem_cell[4] __attribute__((aligned(8), used));
__attribute__((used)) u32 *sh4_xr_c(u32 a, u32 sz)
{
    if (sz == 8) { sh4_mem_cell[0] = sh4_rd_any(a, 4); sh4_mem_cell[1] = sh4_rd_any(a + 4, 4); }
    else sh4_mem_cell[0] = sh4_rd_any(a, (int)sz);
    return sh4_mem_cell;
}
__attribute__((used)) u32 *sh4_xw_c(u32 a, u32 v, u32 w, u32 sz)
{
    if (sz == 8) { sh4_wr_any(a, 4, v); sh4_wr_any(a + 4, 4, w); }
    else sh4_wr_any(a, (int)sz, v);
    return sh4_mem_cell + 2;
}
#define SAVE "push {r1, r2, r3, lr}\n vpush {d0-d7}\n vpush {d16-d31}\n"
#define BACK "vpop {d16-d31}\n vpop {d0-d7}\n pop {r1, r2, r3, pc}\n"
#define FN(n) ".global " n "\n.type " n ", %function\n.thumb_func\n" n ":\n"
__asm__(".text\n.syntax unified\n.thumb\n.align 2\n"
    FN("sh4_xr1") SAVE "movs r1, #1\n b.w 1f\n" FN("sh4_xr2") SAVE "movs r1, #2\n b.w 1f\n"
    FN("sh4_xr4") SAVE "movs r1, #4\n b.w 1f\n" FN("sh4_xr8") SAVE "movs r1, #8\n1: blx sh4_xr_c\n" BACK
    FN("sh4_xw1") SAVE "movs r3, #1\n b.w 2f\n" FN("sh4_xw2") SAVE "movs r3, #2\n b.w 2f\n"
    /* a store queue's word, or two: its place in hw_sq_kept (hw_sq_flush_von asks no more) */
    FN("sh4_xw4") "lsr ip, r0, #26\n cmp ip, #0x38\n bne 3f\n and r0, r0, #0x3c\n movw ip, #:lower16:hw_sq_kept\n movt ip, #:upper16:hw_sq_kept\n add r0, ip\n bx lr\n"
    "3: " SAVE "movs r3, #4\n b.w 2f\n"
    FN("sh4_xw8") "lsr ip, r0, #26\n cmp ip, #0x38\n bne 4f\n and r0, r0, #0x3c\n movw ip, #:lower16:hw_sq_kept\n movt ip, #:upper16:hw_sq_kept\n add r0, ip\n bx lr\n"
    "4: " SAVE "movs r3, #8\n2: blx sh4_xw_c\n" BACK ".arm\n");
#endif
