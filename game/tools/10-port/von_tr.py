#!/usr/bin/env python3
"""von_tr.py: another game's code translated: the resident program and the five blocks, each an image of its own
(translator/tools/sh4tr.py --tag), into build/native/tr/ for a build with PORT_TR=1. Takes ../tr/<image>.txt (tools/funcs.py),
../tr/<image>.ent (addresses a run handed over at, --entries of sh4tr.py; may be missing) and the images themselves (game data)."""
import os, subprocess, sys, shutil
os.chdir(os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../..')))      # (hotd/tools is a link: its folder, not the link's)
out, W = 'build/native/tr', '../'
shutil.rmtree(out, ignore_errors=True); os.makedirs(out)
run = lambda *a: subprocess.run([sys.executable, '-B'] + list(a), check=True)
run('translator/tools/mk_core.py', 'port/runtime/sh4.c', out)
for f in ('sh4_tr.h', 'sh4_tr.c', 'sh4_record.c'): shutil.copy('translator/rt/' + f, out)
# port/tr.json: another program than the arcade's: its images [tag, image, address, name, first unit, units], routines by hand, RAM's size in MB
import json
J = json.load(open('port/tr.json')) if os.path.exists('port/tr.json') else {}
W = J.get('dir', W)
B = ['1978B0', '11DD70', '0A0344', '0B3ECC', '2037EC']
IM = [('', W + 'tr/res.bin', '0C020000', 'res', 0, 12)] + [('b' + b, W + 'blocks/%s.bin' % b, '0C220000', b, 20 * (i + 1), 16 if b != '0A0344' else 4) for i, b in enumerate(B)]
if J: IM = [(t, W + i, a, n, f, u) for t, i, a, n, f, u in J['images']]
SUB = [x[0] for x in (J or {}).get('sub', [])]      # blocks that lie beside another one (HotD2's bosses, von_blocks.c GAME_SUB_AT)
if SUB: IM += [(t, W + i, a, n, f, u) for t, i, a, n, f, u in J['sub']]
JIT = os.environ.get('VON_JIT') == '1'            # nothing of the game's code in the program: made while it runs (translator/rt/sh4_jit.c)
if JIT:
    t = [i[0] for i in IM if i[0]]; lo = int(IM[0][2], 16); SUM = 0x4000; LIST = 'port/jit_blocks.txt'        # the program's size and how its parts are told apart: a sum of each one's first 16 KB. From the images, if they are there; else from the list
    def fnv(b, h=0xCBF29CE484222325):
        import struct
        for w in struct.unpack('<%dI' % (len(b) // 4), b): h = (h ^ w) * 0x100000001B3 & (1 << 64) - 1
        return h
    at = lambda f: f if f.startswith(W) else W + f
    if all(os.path.exists(at(i[1])) for i in IM):
        open(LIST, 'w').write('size %d\n' % os.path.getsize(at(IM[0][1])) + ''.join('%s %016x\n' % (i[3], fnv(open(at(i[1]), 'rb').read()[:0x2000 if i[0] in SUB else SUM])) for i in IM if i[0]))
    L = [l.split() for l in open(LIST)]
    open(out + '/sh4_tr_gen.h', 'w').write('#define SH4_TR_LO 0x%08xu\n#define SH4_TR_N %du\n' % (lo, int(L[0][1]) // 2))
    open(out + '/sh4_jit_blocks.h', 'w').write('#define SH4_JIT_SUM 0x%Xu\n#define SH4_JIT_SUB_SUM 0x2000u\nstatic const struct { const char *name; unsigned long long sum; } sh4_jit_blocks[] = {\n%s};\n' % (SUM, ''.join('    { "%s", 0x%sull },\n' % (n, h.upper()) for n, h in L[1:])))
    shutil.copy('translator/rt/sh4_jit.c', out)
else:
  ps = []
  for tag, image, base, name, first, units in IM:
      e = W + 'tr/%s.ent' % name
      ps.append(subprocess.Popen([sys.executable, '-B', 'translator/tools/sh4tr.py', image, base, W + 'tr/%s.txt' % name, out, '--units', str(units),
          '--shdis', 'tools/sim', '--first', str(first)] + (['--tag', tag] if tag else ['--keep'] + (['--locals', J['locals']] if J.get('locals') else [] if J else ['--locals', os.environ.get('VON_LOCALS', '0C023800-0C026000')])) + (['--entries', e] if os.path.exists(e) else [])))
  if any([p.wait() for p in ps]): sys.exit('von_tr: failed')
  t = [i[0] for i in IM if i[0] and i[0] not in SUB]
  nm = {i[0]: i[3] for i in IM}
  with open(out + '/sh4_tr_gen.h', 'a') as f:
      for x in t + SUB: f.write('#include "sh4_tr_gen_%s.h"\n' % x)
  with open(out + '/sh4_tr_blocks.h', 'w') as f:
      for x in t:
          f.write('extern const uint16_t sh4_tr_map_%s[];\nextern const sh4_tr_fn sh4_tr_fns_%s[];\nint sh4_tr_verify_%s(void);\n' % (x, x, x))
          f.write('_Static_assert(SH4_TR_LO_%s == SH4_OV_LO, "the map starts at the slot");\n' % x)
      f.write('static const struct { const char *name; const uint16_t *map; const sh4_tr_fn *fns; uint32_t n; int (*verify)(void); } sh4_tr_blocks[] = {\n')
      for x in t: f.write('    {"%s", sh4_tr_map_%s, sh4_tr_fns_%s, SH4_TR_N_%s, sh4_tr_verify_%s},\n' % (nm[x], x, x, x, x))
      f.write('};\n')
      if SUB:
          for x in SUB: f.write('extern const uint16_t sh4_tr_map_%s[];\nextern const sh4_tr_fn sh4_tr_fns_%s[];\nint sh4_tr_verify_%s(void);\n' % (x, x, x))
          f.write('#define SH4_TR_SUBS %d\nstatic const struct { const char *name; const uint16_t *map; const sh4_tr_fn *fns; uint32_t lo, n, count; int (*verify)(void); } sh4_tr_subs[] = {\n' % len(SUB))
          for x in SUB: f.write('    {"%s", sh4_tr_map_%s, sh4_tr_fns_%s, SH4_TR_LO_%s, SH4_TR_N_%s, SH4_TR_COUNT_%s + 1, sh4_tr_verify_%s},\n' % ((x,) * 7))
          f.write('};\n')
# (2026-12-27) the core's text for the translated code made cheaper on the ARM, with the same results
p = out + '/sh4_core.h'; s = open(p).read()
def r1(a, b, n=1):
    global s
    assert s.count(a) == n, (s.count(a), a)
    s = s.replace(a, b)
# RAM by one test: 0x0C000000 and 0x8C000000 (its other mirrors go the way of everything else, sh4_rd_any and sh4_wr_any)
r1('static inline u32 rd(u32 a, int sz)\n{\n    if (__builtin_expect(IN_RAM(a), 1)) {', '''#define SH4_RAM1(a) (((a) & 0x7E000000u) == 0x0C000000u)
_Static_assert(PORT_RAM_SIZE == 0x02000000u, "SH4_RAM1 is for 32 MB");
#define SH4_RAMP(a) ((uintptr_t)((a) | 0x80000000u))
u32 sh4_rd_any(u32 a, int sz) __attribute__((cold));
void sh4_wr_any(u32 a, int sz, u32 v) __attribute__((cold));
static inline __attribute__((always_inline)) u32 rd(u32 a, int sz)
{
    if (__builtin_expect(SH4_RAM1(a), 1)) {''')
r1('        const void *p = (const void *)(uintptr_t)PORT_CANON(a);', '        const void *p = (const void *)SH4_RAMP(a);')
r1('    return rd_other(a, sz);\n', '    return sh4_rd_any(a, sz);\n')
r1('static inline void wr(u32 a, int sz, u32 v)\n{\n    SH4_WLOG(a, sz, v);\n    if (__builtin_expect(IN_RAM(a), 1)) {\n        void *p = (void *)(uintptr_t)PORT_CANON(a);',
   'static inline __attribute__((always_inline)) void wr(u32 a, int sz, u32 v)\n{\n    SH4_WLOG(a, sz, v);\n    if (__builtin_expect(SH4_RAM1(a), 1)) {\n        void *p = (void *)SH4_RAMP(a);')
r1('    wr_other(a, sz, v);\n}', '    sh4_wr_any(a, sz, v);\n}')
# a pair is aligned to 8 bytes: it does not cross RAM's end
r1('__builtin_expect(((a >> 26) & 7) == 3 && a >> 29 != 7 && (a & PORT_RAM_MASK) <= PORT_RAM_MASK - 7, 1)', '__builtin_expect(SH4_RAM1(a), 1)', 2)
r1('const u32 *q = (const u32 *)(uintptr_t)PORT_CANON(a);', 'const u32 *q = (const u32 *)SH4_RAMP(a);')
r1('u32 *q = (u32 *)(uintptr_t)PORT_CANON(a);', 'u32 *q = (u32 *)SH4_RAMP(a);')
# SH4_ASM_MEM (sh4tr.py --locals' units), ARM: the access itself in assembly, one test and no branch in line. Any address
# but RAM's goes through a routine of sh4_mem.S, which keeps every register: a store queue's word gets its place in
# hw_sq_kept as the address, anything else is done there and the instruction in line reads or writes a cell of no meaning
i = s.index('#define SH4_RAM1(a)')
s = s[:i] + '''#if defined(__arm__) && defined(SH4_ASM_MEM)
#define SH4_ASM_ON 1
#define SH4_ACC(thunk) "ubfx ip, r0, #25, #6\\n\\tcmp ip, #6\\n\\tit ne\\n\\tblne " thunk "\\n\\t"
static inline __attribute__((always_inline)) u32 sh4_ard(u32 a, int sz)
{
    register u32 p __asm__("r0") = a; u32 v;
    if (sz == 4) __asm__ volatile(SH4_ACC("sh4_xr4") "ldr %0, [r0]" : "=r"(v), "+r"(p) : : "ip", "lr", "cc");
    else if (sz == 2) __asm__ volatile(SH4_ACC("sh4_xr2") "ldrh %0, [r0]" : "=r"(v), "+r"(p) : : "ip", "lr", "cc");
    else __asm__ volatile(SH4_ACC("sh4_xr1") "ldrb %0, [r0]" : "=r"(v), "+r"(p) : : "ip", "lr", "cc");
    return v;
}
static inline __attribute__((always_inline)) void sh4_awr(u32 a, int sz, u32 v_)
{
    register u32 p __asm__("r0") = a; register u32 v __asm__("r1") = v_;
    if (sz == 4) __asm__ volatile(SH4_ACC("sh4_xw4") "str r1, [r0]" : "+r"(p) : "r"(v) : "ip", "lr", "cc");
    else if (sz == 2) __asm__ volatile(SH4_ACC("sh4_xw2") "strh r1, [r0]" : "+r"(p) : "r"(v) : "ip", "lr", "cc");
    else __asm__ volatile(SH4_ACC("sh4_xw1") "strb r1, [r0]" : "+r"(p) : "r"(v) : "ip", "lr", "cc");
}
static inline __attribute__((always_inline)) void sh4_ard2(u32 a, u32 *h, u32 *l)
{
    register u32 p __asm__("r0") = a; u32 x, y;
    __asm__ volatile(SH4_ACC("sh4_xr8") "ldrd %0, %1, [r0]" : "=&r"(x), "=&r"(y), "+r"(p) : : "ip", "lr", "cc");
    *h = x; *l = y;
}
static inline __attribute__((always_inline)) void sh4_awr2(u32 a, u32 h_, u32 l_)
{
    register u32 p __asm__("r0") = a; register u32 h __asm__("r1") = h_; register u32 l __asm__("r2") = l_;
    __asm__ volatile(SH4_ACC("sh4_xw8") "strd r1, r2, [r0]" : "+r"(p) : "r"(h), "r"(l) : "ip", "lr", "cc");
}
#endif
''' + s[i:]
r1('    if (__builtin_expect(SH4_RAM1(a), 1)) {\n        const void *p', '#ifdef SH4_ASM_ON\n    if (!__builtin_constant_p(a)) return sh4_ard(a, sz);\n#endif\n    if (__builtin_expect(SH4_RAM1(a), 1)) {\n        const void *p')
r1('    if (__builtin_expect(SH4_RAM1(a), 1)) {\n        void *p', '#ifdef SH4_ASM_ON\n    sh4_awr(a, sz, v); return;\n#endif\n    if (__builtin_expect(SH4_RAM1(a), 1)) {\n        void *p')
r1('    if (__builtin_expect(SH4_RAM1(a), 1)) {\n        const u32 *q', '#ifdef SH4_ASM_ON\n    if (!__builtin_constant_p(a)) { sh4_ard2(a, h, l); return; }\n#endif\n    if (__builtin_expect(SH4_RAM1(a), 1)) {\n        const u32 *q')
r1('    if (__builtin_expect(SH4_RAM1(a), 1)) {\n        u32 *q', '#ifdef SH4_ASM_ON\n    SH4_WLOG(a, 4, h); SH4_WLOG(a + 4, 4, l); sh4_awr2(a, h, l); return;\n#endif\n    if (__builtin_expect(SH4_RAM1(a), 1)) {\n        u32 *q')
if J.get('ram') == 16:
    r1('(((a) & 0x7E000000u) == 0x0C000000u)', '(((a) & 0x7C000000u) == 0x0C000000u)')     # (all four of its places in the area: runner.c)
    r1('PORT_RAM_SIZE == 0x02000000u, "SH4_RAM1 is for 32 MB"', 'PORT_RAM_SIZE == 0x01000000u, "SH4_RAM1 is for 16 MB"')
    r1('"ubfx ip, r0, #25, #6\\n\\tcmp ip, #6', '"ubfx ip, r0, #26, #5\\n\\tcmp ip, #3')
# pref of RAM: the processor's own hint, no call
r1('else port_prefetch(R[n]); return;', 'else if (SH4_RAM1(R[n])) __builtin_prefetch((const void *)SH4_RAMP(R[n])); else port_prefetch(R[n]); return;')
# a store queue's word is hw_sq_kept's; which are fresh nobody asks (hw.c hw_sq_flush_von)
r1('hw_sq_kept[k_][i_] = (v); hw_sq_fresh[k_] |= 1u << i_;', 'hw_sq_kept[k_][i_] = (v);')
# no counts of the float instructions, no touch() in translated code
import re
s = re.sub(r'interp_fpu_n\[\d\]\+\+;', '', s)
r1('if (pnd_check_on) { touch(a); touch(a + 4); } ', ''); r1('if (pnd_check_on) touch(a); ', '')
r1('PND_FAST_AT(8)', 'SH4_FAST_V', 2)
r1('#define SH4_RAM1(a)', '#if defined(__arm__)\n#define SH4_FAST_V 1              /* what pnd_fast_sites() answers there */\n#else\n#define SH4_FAST_V PND_FAST_AT(8)\n#endif\n#define SH4_RAM1(a)')
open(p, 'w').write(s)
# the loader's two addresses go through sh4_go() (von_blocks.c)
p = out + '/sh4.c'; s = open(p).read()
if JIT:
    a = 'struct sh4_regs sh4c = { '; assert s.count(a) == 1; i = s.index(a); j = s.index(';', i); s = s[:i] + 'struct sh4_jit_regs sh4_jitc __attribute__((aligned(64))) = { .g = ' + s[i + len(a) - 2:j] + ', .budget = SH4_PERIOD };\n__asm__(".globl sh4c\\n.set sh4c, sh4_jitc\\n")' + s[j:]
    a = 'int sh4_budget = SH4_PERIOD;\n'; assert s.count(a) == 1; s = s.replace(a, '')
a = '    if (getenv("SH4_TRACE")) memset(sh4_tr_hc, 1, sizeof sh4_tr_hc);\n'
assert s.count(a) == 1
if t: s = s.replace(a, a + '    { static const u32 at_[2] = { GAME_BLOCK_LOADER, GAME_BLOCK_LOADED }; for (int i_ = 0; i_ < 2; i_++) if ((at_[i_] - SH4_TR_LO) >> 1 < SH4_TR_N) sh4_tr_hc[(at_[i_] - SH4_TR_LO) >> 1] = 1; }     /* (one in the slot itself comes to sh4_go() while no block is known) */\n')
s += '''
u32 sh4_rd_any(u32 a, int sz)
{
    if (IN_RAM(a)) { const void *p = (const void *)(uintptr_t)PORT_CANON(a); return sz == 1 ? *(const unsigned char *)p : sz == 2 ? *(const unsigned short *)p : *(const u32 *)p; }
    return rd_other(a, sz);
}
void sh4_wr_any(u32 a, int sz, u32 v)
{
    if ((a & ~4u) == 0xFF000038u && sz == 4) { *(u32 *)GA(a) = v; return; }       /* QACR0, QACR1: some 650 a frame */
    if (IN_RAM(a)) { void *p = (void *)(uintptr_t)PORT_CANON(a); if (sz == 1) *(unsigned char *)p = (unsigned char)v; else if (sz == 2) *(unsigned short *)p = (unsigned short)v; else *(u32 *)p = v; return; }
    wr_other(a, sz, v);
}
'''
# where translated code handed over: with the block that lay in the slot (../tools/entries.py takes the file)
def r(a, b):
    global s
    assert s.count(a) == 1, a
    s = s.replace(a, b)
r('static struct { u32 pc; unsigned n; } *miss;', 'static struct { u32 pc; unsigned n; int ov; } *miss;')
r('if (miss[h].pc == pc || !miss[h].pc) { miss[h].pc = pc; miss[h].n++; return; }',
  'if ((miss[h].pc == pc && miss[h].ov == (pc >= SH4_OV_LO ? sh4_ov_at(pc) : 0)) || !miss[h].pc) { miss[h].pc = pc; miss[h].ov = pc >= SH4_OV_LO ? sh4_ov_at(pc) : 0; miss[h].n++; return; }')
r('fprintf(f, "%08x %u\\n", miss[h].pc, miss[h].n);', 'fprintf(f, "%08x %u %s\\n", miss[h].pc, miss[h].n, sh4_ov_name(miss[h].ov));')
r('    if (sh4_tr_on && !sh4_tr_verify()) {', '''#ifdef SH4_TR_CHECK
    sh4_tr_check_on = getenv("SH4_TR_CHECK") != 0;
#endif
    if (sh4_tr_on && !sh4_tr_verify()) {''')
r('    if (!miss || !(f = fopen(getenv("SH4_TR_MISSES"), "w"))) return;', '''#ifdef SH4_TR_CHECK
    {
        extern unsigned long sh4_tr_checked, sh4_tr_check_failed, sh4_tr_check_skipped, sh4_tr_check_functions;
        fprintf(stderr, "sh4_tr: check: %lu functions, %lu calls compared, %lu differ, %lu not compared\\n",
                sh4_tr_check_functions, sh4_tr_checked, sh4_tr_check_failed, sh4_tr_check_skipped);
    }
#endif
    if (!miss || !(f = fopen(getenv("SH4_TR_MISSES"), "w"))) return;''')
open(p, 'w').write(s)
shutil.copy('translator/rt/sh4_mem.c', out)
# the 3D routines' loops written by hand (von_kernel.c): asked at the translated function's entry
if not J or J.get('hand'):
    for k_ in (J or {}).get('kernel', 'von_kernel.c').split(): shutil.copy('translator/rt/' + k_, out)       # ("kernel": another program's own, day_kernel.c)
import glob
NAMES = {}
HAND = J.get('hand', {}) if J else {'0c' + a: a for a in ('024780', '024880', '024950', '025360', '025cf0', '023966', '0245c2', '0246c0', '039b30', '0360d0', '032b88')}
for at, a in ({} if JIT else HAND).items():
    k = '    TR_ENTRY_CHECK(0x%su);\n' % at; hit = [f for f in glob.glob(out + '/tr_*.c') if k in open(f).read()]
    assert len(hit) == 1, (a, hit)
    t = open(hit[0]).read(); assert t.count(k) == 1
    open(hit[0], 'w').write(t.replace(k, k + '    { extern int von_k_%s(void); if (von_k_%s()) return; }\n' % (a, a)))
open(out + '/sh4_tr_conf.h', 'w').write(('#define SH4_JIT 1\n' + ('#define SH4_JIT_HANDS ' + ' '.join('H(0x%su, von_k_%s)' % (at, a) for at, a in HAND.items()) + '\n' if HAND and (not J or J.get('hand')) else '') if JIT else '') + ''.join('#define %s 1\n' % d for d in ['SH4_TR', 'SH4_FAST_RAM'] + os.environ.get('SH4_TR_DEFINES', 'SH4_FTRV_DIRECT SH4_SQ_INLINE').split()))
