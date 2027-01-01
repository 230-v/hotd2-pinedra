/* von_blocks.c: which of the game's five code blocks lies at GAME_BLOCK_AT, for the translated code (sh4_tr.h sh4_ov_*).
   The game's main loop calls the loader (GAME_BLOCK_LOADER), which unpacks a block and calls GAME_BLOCK_LOADED: no code of
   a block is running then. A block is taken only when every instruction word translated from it is in RAM as translated;
   until then, and for a block that is none of ours, the slot's code is interpreted. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "port.h"
#include "game.h"
typedef uint32_t u32;
#if __has_include("sh4_tr_blocks.h") && !defined(GAME_BLOCK_AT)      /* translated, a game without such blocks */
#include "sh4_tr.h"
const uint16_t *sh4_ov_map;
const sh4_tr_fn *sh4_ov_fns;
u32 sh4_ov_n;
int sh4_ov_id;
const char *sh4_ov_name(int id) { (void)id; return "-"; }
int sh4_ov_at(u32 pc) { (void)pc; return 0; }
#endif
#if __has_include("sh4_jit_blocks.h") && !defined(GAME_BLOCK_AT)     /* the same, the code made while the game runs (sh4_jit.c) */
#include "sh4_tr.h"
int sh4_ov_id;
const char *sh4_ov_name(int id) { (void)id; return "-"; }
int sh4_ov_at(u32 pc) { (void)pc; return 0; }
#endif
#if __has_include("sh4_tr_blocks.h") && defined(GAME_BLOCK_AT)
#include "sh4_tr.h"
#include "sh4_tr_blocks.h"                       /* sh4_tr_blocks[]: name, map, functions, count, verify */
const uint16_t *sh4_ov_map;
const sh4_tr_fn *sh4_ov_fns;
u32 sh4_ov_n;
int sh4_ov_id;                                   /* the block's place in sh4_tr_blocks + 1; 0: none */
#if defined(GAME_SUB_AT) && defined(SH4_TR_SUBS)
/* A second block beside the first (The House of the Dead 2: a program for each chapter's bosses beside prg0). The first one's map and functions are copied to a
   table that reaches to GAME_SUB_END, and the second's are put behind them when it is first called (sh4.c go) and every word translated from it is in RAM as
   translated. A read from the disc over that place takes them out again (dc_disc.c); no code there runs then, the game waits for the read */
#define SUB_N ((GAME_SUB_END - SH4_OV_LO) >> 1)
int von_sub_on;                                  /* 1 + its place in sh4_tr_subs */
static uint16_t both_map[SUB_N]; static sh4_tr_fn both_fns[SH4_TR_IDX + 1];
static u32 first_n, first_count;
_Static_assert(SH4_TR_N_prg0 <= (GAME_SUB_AT - SH4_OV_LO) >> 1, "the first block ends before the second");
void von_sub_gone(void) { if (von_sub_on) { von_sub_on = 0; sh4_ov_n = first_n; } }
static void sub_base(int i)                      /* block i of sh4_tr_blocks is there: 0 without a second place */
{
    von_sub_on = 0; first_n = 0;
    if (__builtin_strcmp(sh4_tr_blocks[i].name, "prg0")) return;
    first_n = sh4_tr_blocks[i].n, first_count = SH4_TR_COUNT_prg0 + 1;
    __builtin_memcpy(both_map, sh4_tr_blocks[i].map, first_n * 2);
    __builtin_memcpy(both_fns, sh4_tr_blocks[i].fns, first_count * sizeof both_fns[0]);
    sh4_ov_map = both_map, sh4_ov_fns = both_fns;
}
static void sub_put(int i);
void von_sub_find(void)
{
    extern unsigned long port_frames;
    if (!first_n || von_sub_on) return;
    for (int i = 0; i < SH4_TR_SUBS; i++) {
        if (sh4_tr_subs[i].verify()) { sub_put(i); return; }
    }
}
static void sub_put(int i)
{
    extern unsigned long port_frames;
    {
        if (first_count + sh4_tr_subs[i].count > SH4_TR_IDX + 1) { fprintf(stderr, PORT_NAME ": too many functions for %s\n", sh4_tr_subs[i].name); return; }
        for (u32 k = first_n; k < SUB_N; k++) both_map[k] = SH4_TR_CKPT;
        const u32 at = (sh4_tr_subs[i].lo - SH4_OV_LO) >> 1;
        for (u32 k = 0; k < sh4_tr_subs[i].n && at + k < SUB_N; k++) {
            const unsigned w = sh4_tr_subs[i].map[k];
            if (at + k >= first_n) both_map[at + k] = (uint16_t)(w & SH4_TR_IDX ? (w & ~SH4_TR_IDX) | ((w & SH4_TR_IDX) + first_count) : w);
        }
        __builtin_memcpy(both_fns + first_count, sh4_tr_subs[i].fns, sh4_tr_subs[i].count * sizeof both_fns[0]);
        sh4_ov_n = SUB_N, von_sub_on = i + 1;
        if (getenv("VON_BLOCKS")) fprintf(stderr, PORT_NAME ": frame %lu: beside it %s\n", port_frames, sh4_tr_subs[i].name);
        return;
    }
}
int sh4_ov_at(u32 pc) { return pc >= GAME_SUB_AT && pc < GAME_SUB_END ? von_sub_on ? 100 + von_sub_on : 0 : sh4_ov_id; }
const char *sh4_ov_name(int id) { return id > 100 ? sh4_tr_subs[id - 101].name : id ? sh4_tr_blocks[id - 1].name : "-"; }
#else
int von_sub_on;
void von_sub_find(void) { }
int sh4_ov_at(u32 pc) { (void)pc; return sh4_ov_id; }
const char *sh4_ov_name(int id) { return id ? sh4_tr_blocks[id - 1].name : "-"; }
#endif
static int loading;
const char *von_block_name(void) { return sh4_ov_id ? sh4_tr_blocks[sh4_ov_id - 1].name : ""; }
int von_block_is_title(void) { return sh4_ov_id && !__builtin_strncmp(sh4_tr_blocks[sh4_ov_id - 1].name, "ZOPEN", 5); }
int von_block_is_game(void) { return sh4_ov_id && !__builtin_strncmp(sh4_tr_blocks[sh4_ov_id - 1].name, "ZGAME", 5); }      /* the arcade mode's block (pnd_speed.c, VON_WIN) */
extern unsigned long von_n_blocks;
void von_block_event(u32 at)
{
    von_n_blocks++;
    extern unsigned long port_frames;
    static int log_ = -1;
    if (log_ < 0) log_ = getenv("VON_BLOCKS") != 0;
    if (at == GAME_BLOCK_LOADER) { sh4_ov_n = 0; von_sub_on = 0; sh4_ov_id = 0; loading = 1; return; }
    if (!loading) return;
    for (unsigned i = 0; i < sizeof sh4_tr_blocks / sizeof sh4_tr_blocks[0]; i++)
        if (sh4_tr_blocks[i].verify()) {
            sh4_ov_map = sh4_tr_blocks[i].map, sh4_ov_fns = sh4_tr_blocks[i].fns, sh4_ov_n = sh4_tr_blocks[i].n;
            loading = 0;
            sh4_ov_id = (int)i + 1;
#if defined(GAME_SUB_AT) && defined(SH4_TR_SUBS)
            sub_base((int)i);
#endif
            if (log_) fprintf(stderr, PORT_NAME ": frame %lu: code block %s\n", port_frames, sh4_tr_blocks[i].name);
            return;
        }
    fprintf(stderr, PORT_NAME ": frame %lu: the code block loaded is none of the translated ones: interpreted\n", port_frames);
}
#ifdef PORT_STATES
/* save states (state.c): which blocks lie there, by name (the game writes into its code's place, so it could not be told from RAM later) */
void st_do(void *p, uint32_t n);
int st_loading(void);
void von_blocks_state(void)
{
    char name[2][32] = { "", "" }; int l = loading;
    if (sh4_ov_id) snprintf(name[0], 32, "%s", sh4_tr_blocks[sh4_ov_id - 1].name);
#if defined(GAME_SUB_AT) && defined(SH4_TR_SUBS)
    if (von_sub_on) snprintf(name[1], 32, "%s", sh4_tr_subs[von_sub_on - 1].name);
#endif
    st_do(name, sizeof name); st_do(&l, sizeof l);
    if (!st_loading()) return;
    loading = l; sh4_ov_n = 0; sh4_ov_id = 0; von_sub_on = 0;
    for (unsigned i = 0; name[0][0] && i < sizeof sh4_tr_blocks / sizeof sh4_tr_blocks[0]; i++)
        if (!__builtin_strcmp(sh4_tr_blocks[i].name, name[0])) {
            sh4_ov_map = sh4_tr_blocks[i].map, sh4_ov_fns = sh4_tr_blocks[i].fns, sh4_ov_n = sh4_tr_blocks[i].n, sh4_ov_id = (int)i + 1;
#if defined(GAME_SUB_AT) && defined(SH4_TR_SUBS)
            sub_base((int)i);
            for (int k = 0; name[1][0] && k < SH4_TR_SUBS; k++) if (!__builtin_strcmp(sh4_tr_subs[k].name, name[1])) sub_put(k);
#endif
        }
    fprintf(stderr, "state: code blocks: %s %s\n", sh4_ov_name(sh4_ov_id), name[1]);
}
#endif
#elif defined(GAME_BLOCK_AT) && __has_include("sh4_jit_blocks.h")
/* the code is made while the game runs (sh4_jit.c): here only which block it is, by a sum of its beginning, for those who ask by name */
#include "sh4_tr.h"
#include "sh4_jit_blocks.h"                      /* sh4_jit_blocks[]: name, sum */
int sh4_ov_id;
static int loading;
static unsigned long long sum_(u32 at, u32 n) { unsigned long long h = 0xCBF29CE484222325ull; const uint32_t *q = (const uint32_t *)(uintptr_t)(at | 0x80000000u); for (unsigned i = 0; i < n / 4; i++) h = (h ^ q[i]) * 0x100000001B3ull; return h; }
const char *sh4_ov_name(int id) { return id ? sh4_jit_blocks[id - 1].name : "-"; }
#ifdef GAME_SUB_AT
/* a program beside the block (above): which one it is, as its place among the known ones (the interpreter's numbers: 1 is the first whose name begins with "boss") */
int von_sub_on; static int sub_asked;
static int sub_first(void) { int i = 0; while (i < (int)(sizeof sh4_jit_blocks / sizeof sh4_jit_blocks[0]) && __builtin_strncmp(sh4_jit_blocks[i].name, GAME_SUB_NAME, sizeof GAME_SUB_NAME - 1)) i++; return i; }
void von_sub_gone(void) { von_sub_on = sub_asked = 0; sh4_jit_sub_gone(); }
void von_sub_find(void)
{
    if (von_sub_on || sub_asked) return;
    sub_asked = 1;
    const unsigned long long h = sum_(GAME_SUB_AT, SH4_JIT_SUB_SUM); const int f = sub_first();
    for (int i = f; i < (int)(sizeof sh4_jit_blocks / sizeof sh4_jit_blocks[0]); i++) if (sh4_jit_blocks[i].sum == h) von_sub_on = i - f + 1;
    if (getenv("VON_BLOCKS")) fprintf(stderr, PORT_NAME ": beside it %s\n", von_sub_on ? sh4_jit_blocks[f + von_sub_on - 1].name : "a program not known");
}
#endif
int sh4_ov_at(u32 pc) { (void)pc; return sh4_ov_id; }
const char *von_block_name(void) { return sh4_ov_id ? sh4_jit_blocks[sh4_ov_id - 1].name : ""; }
int von_block_is_title(void) { return !__builtin_strncmp(von_block_name(), "ZOPEN", 5); }
int von_block_is_game(void) { return !__builtin_strncmp(von_block_name(), "ZGAME", 5); }
extern unsigned long von_n_blocks, port_frames;
void von_block_event(u32 at)
{
#ifdef GAME_SUB_AT                               /* (LOADED is an address of the module's own there, called many times a second) */
    if (at != GAME_BLOCK_LOADER && !loading) return;
#endif
    von_n_blocks++;
    sh4_jit_gone();
#ifdef GAME_SUB_AT
    von_sub_on = sub_asked = 0;
#endif
    if (at == GAME_BLOCK_LOADER) { sh4_ov_id = 0; loading = 1; return; }
    if (!loading) return;
    const unsigned long long h = 
#ifdef GAME_SUB_AT
        sum_(GAME_BLOCK_LOADED, SH4_JIT_SUM);    /* (where the modules themselves begin) */
#else
        sum_(GAME_BLOCK_AT, SH4_JIT_SUM);
#endif
    for (unsigned i = 0; i < sizeof sh4_jit_blocks / sizeof sh4_jit_blocks[0]; i++) if (sh4_jit_blocks[i].sum == h) sh4_ov_id = (int)i + 1;
    loading = 0;
    if (getenv("VON_BLOCKS")) fprintf(stderr, PORT_NAME ": frame %lu: code block %s\n", port_frames, sh4_ov_id ? von_block_name() : "not known");
}
#ifdef PORT_STATES
void st_do(void *p, uint32_t n);
int st_loading(void);
void von_blocks_state(void)                      /* (as below: by name, so that states go from one kind of build to the other) */
{
    char name[2][32] = { "", "" }; int l = loading;
    snprintf(name[0], 32, "%s", von_block_name());
#ifdef GAME_SUB_AT
    if (von_sub_on) snprintf(name[1], 32, "%s", sh4_jit_blocks[sub_first() + von_sub_on - 1].name);
#endif
    st_do(name, sizeof name); st_do(&l, sizeof l);
    if (!st_loading()) return;
    loading = l; sh4_ov_id = 0; sh4_jit_gone();
    for (unsigned i = 0; name[0][0] && i < sizeof sh4_jit_blocks / sizeof sh4_jit_blocks[0]; i++) if (!__builtin_strcmp(sh4_jit_blocks[i].name, name[0])) sh4_ov_id = (int)i + 1;
#ifdef GAME_SUB_AT
    von_sub_on = sub_asked = 0;
    for (int f = sub_first(), i = f; name[1][0] && i < (int)(sizeof sh4_jit_blocks / sizeof sh4_jit_blocks[0]); i++) if (!__builtin_strcmp(sh4_jit_blocks[i].name, name[1])) von_sub_on = i - f + 1;
#endif
}
#endif
#else
void von_block_event(u32 at) { (void)at; }
const char *von_block_name(void) { return ""; }
int von_block_is_title(void) { return 0; }
int von_block_is_game(void) { return 0; }
#endif
#ifdef SH4_TR_CHECK
/* the checker's child (sh4_tr.c): RAM as a copy of its own at every mirror, as pnd_check.c's child makes one */
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>
int memfd_create(const char *, unsigned);
int sh4_tr_child;                                /* this process is the check's helper: it never touches the window (platform.c) */
void sh4_tr_check_child(void)
{
    sh4_tr_child = 1;
    static const uint32_t at[] = {0x0C000000u, 0x8C000000u, 0xAC000000u, 0x2C000000u, 0x4C000000u, 0x6C000000u,
#ifdef PORT_DC
                                  0x8D000000u, 0x8E000000u, 0x8F000000u, 0x0D000000u, 0x0E000000u, 0x0F000000u,
#endif
    };
    int fd = memfd_create("check-ram", 0);
    if (fd < 0 || ftruncate(fd, PORT_RAM_SIZE) < 0) _exit(90);
    for (size_t off = 0; off < PORT_RAM_SIZE;) {
        ssize_t w = pwrite(fd, (const void *)(uintptr_t)(0x8C000000u + off), PORT_RAM_SIZE - off, (off_t)off);
        if (w <= 0) _exit(90);
        off += (size_t)w;
    }
    for (unsigned k = 0; k < sizeof at / sizeof at[0]; k++)
        if (mmap((void *)(uintptr_t)at[k], PORT_RAM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0) == MAP_FAILED) _exit(91);
    signal(SIGALRM, SIG_DFL);
    alarm(5);                                    /* a call that waits for one of the port's threads: not compared */
}
#endif
