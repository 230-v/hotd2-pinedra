#!/usr/bin/env python3
"""mk_core.py SH4_C OUT_DIR: the port's SH-4 interpreter (port/runtime/sh4.c) split in two, by its own text.

    OUT_DIR/sh4_core.h   what translated code shares with the interpreter: the register file (struct sh4_regs, the one
                         instance sh4c), memory access (rd, wr), the status and FPU helpers, and the body of step() as
                         sh4_exec_(cp, pc, op, in_slot): every instruction's statement as it stands in sh4.c
    OUT_DIR/sh4.c        the interpreter on that header: the same file with those parts taken out, step() as a wrapper of
                         sh4_exec_, and its loop as sh4_run(), which enters translated code where there is some

Nothing of an instruction's text is written here: it is moved. The edits are the ones listed in EDITS below, each on
an anchor that must be found exactly once, so a newer sh4.c either splits the same way or stops this script.
`c` stays the name the text uses: it is `(*cp)`, cp being the file's pointer to sh4c, or the parameter of the functions
translated code calls with a register file of its own."""
import re
import sys

src, out = sys.argv[1], sys.argv[2]
text = open(src).read()


def items(t):
    """the file's top-level items, in order: a definition or declaration with its braces, a preprocessor line, a comment"""
    out_, cur, depth, i, n = [], [], 0, 0, 0
    lines = t.split('\n')
    in_comment = False
    cont = False
    for line in lines:
        cur.append(line)
        code = line
        if in_comment:
            if '*/' in code:
                code = code.split('*/', 1)[1]
                in_comment = False
            else:
                code = ''
        code = re.sub(r'/\*.*?\*/', '', code)
        if '/*' in code:
            code = code.split('/*', 1)[0]
            in_comment = True
        code = re.sub(r'"(\\.|[^"\\])*"', '""', code)
        code = re.sub(r"'(\\.|[^'\\])'", "''", code)
        depth += code.count('{') - code.count('}')
        pre = cur[0].startswith('#')
        cont = line.rstrip().endswith('\\')
        if depth == 0 and not in_comment and not (pre and cont):
            s = code.strip()
            if pre or s == '' or s.endswith(';') or s.endswith('}') or (cur[0].lstrip().startswith('/*') and s == ''):
                out_.append('\n'.join(cur))
                cur = []
    if cur:
        out_.append('\n'.join(cur))
    assert depth == 0, 'braces do not balance'
    return out_


its = items(text)


def find(pattern, required=True):
    hit = [k for k, it in enumerate(its) if re.search(pattern, it, re.M)]
    if not hit and not required:
        return None
    assert len(hit) == 1, '%r: found %d times' % (pattern, len(hit))
    return hit[0]


def once(t, old, new, count=1):
    assert t.count(old) == count, '%r: found %d times' % (old, t.count(old))
    return t.replace(old, new)


def body_start(t, text):
    """text as the first lines of the function's body"""
    k = t.index('{\n')
    assert '(' in t[:k] and ';' not in t[:k], 'not a function definition'
    return t[:k + 2] + text + t[k + 2:]


HEAD, BODY = [], []
SLOW = []                                        # the port's rd() and wr() as functions (SH4_FAST_RAM)
taken = set()

# everything before the dispatch table's lookup is the file's head: includes, types, SENTINEL, STACK_TOP
k_lookup = find(r'^static const (void \*host_lookup|struct port_entry \*host_entry)\(')
first_code = k_lookup
while first_code > 0 and its[first_code - 1].lstrip().startswith('/*'):
    first_code -= 1
for k in range(first_code):
    HEAD.append(its[k]); taken.add(k)
# an #include further down (a helper's header between two functions) is the header's too: what it declares may be used
# by the text that moves there
for k in range(first_code, len(its)):
    if re.match(r'#include\b', its[k]):
        HEAD.append(its[k]); taken.add(k)

# the register file
k = find(r'^static struct \{\n    u32 r\[16\];')
m = re.match(r'static struct (\{.*?\n\}) c = (\{.*\});\s*$', its[k], re.S)
assert m
HEAD.append('/* the register file (sh4.c has the one the interpreter and the translated code run on) */\nstruct sh4_regs %s;\nextern struct sh4_regs sh4c;\nstatic struct sh4_regs *const cp = &sh4c;\n#define c (*cp)' % m.group(1))
its[k] = 'struct sh4_regs sh4c = %s;' % m.group(2)

# memory access and the small helpers, as they are
for pat in (r'^extern char __ehdr_start\[\]', r'^#define HOSTMEM\(', r'^extern int pnd_check_on;', r'^extern unsigned long pnd_check_touch;',
            r'^static inline void touch\('):
    k = find(pat, False)
    if k is not None:
        HEAD.append(its[k]); taken.add(k)
k = find(r'^static unsigned char page0\[16\];')
HEAD.append('extern unsigned char sh4_page0[16];\n#define page0 sh4_page0')
its[k] = its[k].replace('static unsigned char page0[16];', 'unsigned char sh4_page0[16];')
OWN_FAST = find(r'^static u32 rd_other\(u32 a, int sz\)\n', False) is not None      # the port's rd() and wr() have the RAM case in line themselves
if OWN_FAST:
    for pat in (r'^#define IN_RAM\(', r'^static u32 rd_other\(u32 a, int sz\);', r'^static void wr_other\(u32 a, int sz, u32 v\);'):
        k = find(pat, False)
        if k is not None:
            if pat == r'^#define IN_RAM\(':
                HEAD.append(its[k])
            taken.add(k)
    HEAD.append('/* everything that is not RAM: the port\'s own, functions of sh4.c */\nu32 sh4_rd_other(u32 a, int sz);\nvoid sh4_wr_other(u32 a, int sz, u32 v);\n#define rd_other sh4_rd_other\n#define wr_other sh4_wr_other')
    k = find(r'^static u32 rd_other\(u32 a, int sz\)\n')
    its[k] = once(its[k], 'static u32 rd_other(u32 a, int sz)', 'u32 sh4_rd_other(u32 a, int sz)')
    k = find(r'^static void wr_other\(u32 a, int sz, u32 v\)\n')
    assert 'if (sz == 4 && a >> 26 == 0xE0000000u >> 26) { hw_sq_store(a, v); return; }' in its[k], 'the store queue line of wr_other()'
    its[k] = once(its[k], 'static void wr_other(u32 a, int sz, u32 v)', 'void sh4_wr_other(u32 a, int sz, u32 v)')
for pat in (r'^static inline int mmio\(', r'^void hw_sq_store\(', r'^void hw_sq_flush_interp\(', r'^static inline u32 rd\(',
            r'^static inline void wr\(', r'^static inline s32 s8\(', r'^static inline s32 s16\(', r'^static inline s32 s12\(',
            r'^static inline float bf\(', r'^static inline u32 fb\(', r'^#define FR\(', r'^#define SETF\('):
    k = find(pat)
    t = its[k]
    if pat == r'^void hw_sq_flush_interp\(':
        t = t + '\n' + '''/* a store queue's word: hw.c's hw_sq_store, or with -DSH4_SQ_INLINE its two lines here (hw.c then has its two arrays
   under these names: uint32_t hw_sq_kept[2][8], hw_sq_fresh[2]) */
#ifdef SH4_SQ_INLINE
extern uint32_t hw_sq_kept[2][8], hw_sq_fresh[2];
#define SH4_SQ_STORE(a, v) do { u32 a_ = (a), k_ = (a_ >> 5) & 1, i_ = (a_ & 31) >> 2; hw_sq_kept[k_][i_] = (v); hw_sq_fresh[k_] |= 1u << i_; } while (0)
#else
#define SH4_SQ_STORE(a, v) hw_sq_store((a), (v))
#endif'''
    if pat == r'^static inline u32 rd\(' and OWN_FAST:
        pass                                     # as it is
    elif pat == r'^static inline void wr\(' and OWN_FAST:
        HEAD.append('/* the check of translated code against the interpreter (sh4_tr.c) notes every write */\n#ifdef SH4_TR_CHECK\nvoid sh4_wlog(u32 a, int sz, u32 v);\nextern int sh4_wlog_on;\n#define SH4_WLOG(a, sz, v) do { if (__builtin_expect(sh4_wlog_on, 0)) sh4_wlog(a, sz, v); } while (0)\n#else\n#define SH4_WLOG(a, sz, v) ((void)0)\n#endif')
        t = body_start(t, '    SH4_WLOG(a, sz, v);\n')
        # a store queue's word in line too (the model kernel writes eight a vertex): wr_other()'s own line, before the call
        t = once(t, '    wr_other(a, sz, v);\n', '#ifdef SH4_FAST_RAM\n    if (sz == 4 && a >> 26 == 0xE0000000u >> 26) { if (pnd_check_on) touch(a); SH4_SQ_STORE(a, v); return; }\n#endif\n    wr_other(a, sz, v);\n')
    elif pat == r'^static inline u32 rd\(':
        # SH4_FAST_RAM: a RAM address first, in line (the same pointer the port's tests end at: GA's PORT_CANON); everything else
        # is the port's rd() as it stands, as a function of sh4.c (sh4_rd_slow), so that the many places translated code reads
        # memory at hold the RAM case and a call. None of what the port's rd() looks at before RAM is a RAM address: the devices'
        # registers, the store queues, the game's stack window, and the host program's own memory, which no port links at
        # 0x0C000000-0x0FFFFFFF or one of its mirrors.
        SLOW.append(once(t, 'static inline u32 rd(u32 a, int sz)', 'u32 sh4_rd_slow(u32 a, int sz)'))
        t = ('#ifdef SH4_FAST_RAM\nu32 sh4_rd_slow(u32 a, int sz);\nstatic inline u32 rd(u32 a, int sz)\n{\n'
             '    if (__builtin_expect(((a >> 26) & 7) == 3 && a >> 29 != 7, 1)) { const void *q = (const void *)(uintptr_t)PORT_CANON(a); return sz == 1 ? *(const unsigned char *)q : sz == 2 ? *(const unsigned short *)q : *(const u32 *)q; }\n'
             '    return sh4_rd_slow(a, sz);\n}\n#else\n' + t + '\n#endif')
    elif pat == r'^static inline void wr\(':
        assert 'if (sz == 4 && a >> 26 == 0xE0000000u >> 26) { hw_sq_store(a, v); return; }' in t, 'the store queue line of wr()'
        touch_ = 'if (pnd_check_on) touch(a); ' if 'if (pnd_check_on) touch(a);' in t else ''
        HEAD.append('/* the check of translated code against the interpreter (sh4_tr.c) notes every write */\n#ifdef SH4_TR_CHECK\nvoid sh4_wlog(u32 a, int sz, u32 v);\nextern int sh4_wlog_on;\n#define SH4_WLOG(a, sz, v) do { if (__builtin_expect(sh4_wlog_on, 0)) sh4_wlog(a, sz, v); } while (0)\n#else\n#define SH4_WLOG(a, sz, v) ((void)0)\n#endif')
        SLOW.append(once(t, 'static inline void wr(u32 a, int sz, u32 v)', 'void sh4_wr_slow(u32 a, int sz, u32 v)'))
        t = ('#ifdef SH4_FAST_RAM\nvoid sh4_wr_slow(u32 a, int sz, u32 v);\nstatic inline void wr(u32 a, int sz, u32 v)\n{\n    SH4_WLOG(a, sz, v);\n'
             '    if (__builtin_expect(((a >> 26) & 7) == 3 && a >> 29 != 7, 1)) { void *q = (void *)(uintptr_t)PORT_CANON(a); if (sz == 1) *(unsigned char *)q = (unsigned char)v; else if (sz == 2) *(unsigned short *)q = (unsigned short)v; else *(u32 *)q = v; return; }\n'
             '    if (sz == 4 && a >> 26 == 0xE0000000u >> 26) { %sSH4_SQ_STORE(a, v); return; }      /* a store queue\'s word, as the port\'s wr() has it: no device\'s register and no host memory is there */\n'
             '    sh4_wr_slow(a, sz, v);\n}\n#else\n' % touch_ + body_start(t, '    SH4_WLOG(a, sz, v);\n') + '\n#endif')
    if pat == r'^static inline float bf\(':
        # a float read from the register file is not a constant to the compiler: an instruction whose operands a translated
        # function fixes (fldi1, then fdiv) is computed when it runs, under the game's rounding, as the interpreter does
        t = once(t, 'x.u = b; return x.f;', 'x.u = b; SH4_OPAQUE_F(x.f); return x.f;')
        HEAD.append('#if defined(__arm__)\n#define SH4_OPAQUE_F(x) __asm__("" : "+t"(x))\n#define SH4_OPAQUE_D(x) __asm__("" : "+w"(x))\n'
                    '#elif defined(__x86_64__)\n#define SH4_OPAQUE_F(x) __asm__("" : "+x"(x))\n#define SH4_OPAQUE_D(x) __asm__("" : "+x"(x))\n'
                    '#else\n#error "SH4_OPAQUE_F: a register constraint for this machine"\n#endif\n'
                    'static inline float sh4_d2f(double v) { SH4_OPAQUE_D(v); return (float)v; }\nstatic inline float sh4_f2f(float v) { return v; }\n'
                    '#define SH4_TOFLOAT(v) _Generic((v), float: sh4_f2f, default: sh4_d2f)(v)')
    if pat == r'^#define SETF\(':
        t = once(t, '#define SETF(n, v) (c.fr[n] = fb((float)(v)))', '#define SETF(n, v) (c.fr[n] = fb(SH4_TOFLOAT(v)))')
    HEAD.append(t); taken.add(k)

HEAD.append('void sh4_stop(const char *why, u32 pc, u32 op) __attribute__((noreturn));\n#define stop sh4_stop\n'
            'void sh4_step(int in_slot);\n#define step sh4_step\nvoid sh4_go(u32 target, int kind);\n#define go sh4_go\n'
            'void sh4_interp_sleep(void);\n#define interp_sleep sh4_interp_sleep\nextern unsigned long long interp_fpu_n[5];')

# the helpers that read and write the register file take it as cp: the text of their bodies stays
INL = 'static inline __attribute__((always_inline)) '
HEAD.append('''/* a pair move's two words (fmov with FPSCR.SZ set): rd() and wr() twice, as the text had it; with SH4_FAST_RAM one test for
   both when both lie in RAM (not across its end: the second is then the next word of the same mirror) or both in the store
   queues' range */
static inline __attribute__((always_inline)) void sh4_rd2(u32 a, u32 *h, u32 *l)
{
#if defined(SH4_FAST_RAM) && !defined(SH4_NO_PAIR2)
    if (__builtin_expect(((a >> 26) & 7) == 3 && a >> 29 != 7 && (a & PORT_RAM_MASK) <= PORT_RAM_MASK - 7, 1)) {
        const u32 *q = (const u32 *)(uintptr_t)PORT_CANON(a);
        *h = q[0]; *l = q[1];
        return;
    }
#endif
    *h = rd(a, 4); *l = rd(a + 4, 4);
}
static inline __attribute__((always_inline)) void sh4_wr2(u32 a, u32 h, u32 l)
{
#if defined(SH4_FAST_RAM) && !defined(SH4_NO_PAIR2)
    if (__builtin_expect(((a >> 26) & 7) == 3 && a >> 29 != 7 && (a & PORT_RAM_MASK) <= PORT_RAM_MASK - 7, 1)) {
        u32 *q = (u32 *)(uintptr_t)PORT_CANON(a);
        SH4_WLOG(a, 4, h); SH4_WLOG(a + 4, 4, l);
        q[0] = h; q[1] = l;
        return;
    }
    if (a >> 26 == 0xE0000000u >> 26 && (a + 4) >> 26 == 0xE0000000u >> 26) {
        SH4_WLOG(a, 4, h); SH4_WLOG(a + 4, 4, l);
        @TOUCH2@SH4_SQ_STORE(a, h); SH4_SQ_STORE(a + 4, l);
        return;
    }
#endif
    wr(a, 4, h); wr(a + 4, 4, l);
}
#define SH4_RD2(a, h, l) sh4_rd2((a), &(h), &(l))
#define SH4_WR2(a, h, l) sh4_wr2((a), (h), (l))'''.replace('@TOUCH2@', 'if (pnd_check_on) { touch(a); touch(a + 4); } ' if find(r'^static inline void touch\(', False) is not None or any('static inline void touch(' in x_ for x_ in HEAD) else ''))
for name, sig, args in (('sr', 'static u32 sr(void)', ''), ('set_sr', 'static void set_sr(u32 x)', 'x'),
                        ('get_fpscr', 'static u32 get_fpscr(void)', ''), ('swap_banks', 'static void swap_banks(void)', ''),
                        ('set_fpscr', 'static void set_fpscr(u32 v)', 'v'),
                        ('fmov', 'static void fmov(u32 op, int n, int m, int lo4)', 'op, n, m, lo4'),
                        ('fpu', 'static void fpu(u32 op, int n, int m, int lo4)', 'op, n, m, lo4'),
                        ('div1', 'static void div1(int n, int m)', 'n, m')):
    k = find('^' + re.escape(sig))
    params = sig[sig.index('(') + 1:-1]
    new_sig = '%s%s sh4f_%s(struct sh4_regs *cp%s)' % (INL, sig.split(' ')[1], name, '' if params == 'void' else ', ' + params)
    t = once(its[k], sig, new_sig)
    if name == 'fpu':
        # FTRV: with -DSH4_FTRV_DIRECT the matrix and the vector are read where they lie in the register file, not copied first
        t = once(t, 'memcpy(m, c.xf, sizeof m); memcpy(v, &c.fr[vn], sizeof v);', 'SH4_FTRV_IN(m, v, vn);')
        t = once(t, 'sa_ftrv(m, v, o);', 'SH4_FTRV(m, v, vn, o);')
        # the port's fast body (pnd_fast.h, PND_FAST_MATH) reads the same two: in place too, or it reads the copies that
        # SH4_FTRV_DIRECT no longer makes (2026-12-12: every FTRV of the ARM build garbage, the city's models culled)
        if 'pnd_ftrv_fast(m, v, o)' in t:
            t = once(t, 'pnd_ftrv_fast(m, v, o)', 'SH4_FTRV_FAST(m, v, vn, o)')
        t = ('#ifdef SH4_FTRV_DIRECT\n#define SH4_FTRV_IN(m, v, vn) ((void)0)\n#define SH4_FTRV(m, v, vn, o) sa_ftrv((const float *)c.xf, (const float *)&c.fr[vn], o)\n'
             '#define SH4_FTRV_FAST(m, v, vn, o) pnd_ftrv_fast((const float *)c.xf, (const float *)&c.fr[vn], o)\n'
             '#else\n#define SH4_FTRV_IN(m, v, vn) do { memcpy(m, c.xf, sizeof m); memcpy(v, &c.fr[vn], sizeof v); } while (0)\n#define SH4_FTRV(m, v, vn, o) sa_ftrv(m, v, o)\n'
             '#define SH4_FTRV_FAST(m, v, vn, o) pnd_ftrv_fast(m, v, o)\n#endif\n') + t
    if name == 'fmov':
        # the pair forms: the two words through SH4_RD2 / SH4_WR2 (the same two rd() or wr() calls unless both are RAM)
        t, n1 = re.subn(r'h = rd\((.+?), 4\); l = rd\(\1 \+ 4, 4\);', r'SH4_RD2(\1, h, l);', t)
        t, n2 = re.subn(r'wr\((.+?), 4, h\); wr\(\1 \+ 4, 4, l\);', r'SH4_WR2(\1, h, l);', t)
        assert (n1, n2) == (3, 3), 'the pair forms of fmov: %d loads, %d stores' % (n1, n2)
    macro = '#define %s(%s) sh4f_%s(cp%s)' % (name, args, name, ', ' + args if args else '')
    HEAD.append(t + '\n' + macro); taken.add(k)
    # (a body that calls another of these does so through its macro, with its own cp)

# step(): its body is the instruction set
k = find(r'^static void step\(int in_slot\);', False)
if k is not None:
    taken.add(k)
k = find(r'^#define SLOT\(')
HEAD.append(its[k]); taken.add(k)
k = find(r'^static void step\(int in_slot\)\n\{')
t = its[k]
t = once(t, 'static void step(int in_slot)\n{\n', '%svoid sh4_exec_(struct sh4_regs *cp, u32 pc, u32 op, int in_slot)\n{\n' % INL)
t = once(t, '    u32 pc = c.pc, op = rd(pc, 2);\n', '')
t = once(t, '    interp_icount++;\n', '')
t = once(t, '    hist[hn++ & 31] = pc;\n', '')
t = once(t, '    c.pc = pc + 2;\n', '')
HEAD.append('/* one instruction: step()\'s body, the instruction\'s address and word given (the interpreter reads them at c.pc; translated\n   code names them, and the compiler keeps the one statement they select) */\n' + t)
its[k] = ('/* one instruction at c.pc */\nvoid sh4_step(int in_slot)\n{\n    u32 pc = c.pc, op = rd(pc, 2);\n#ifdef SH4_ORIG_CADENCE\n    interp_icount++;\n#else\n    sh4_budget--;\n#endif\n'
          '#ifdef SH4_RECORD\n    if (__builtin_expect(sh4_record_state == 2, 0) && !in_slot) sh4_record(pc);\n#endif\n'
          '#ifdef SH4_COVER\n    if (pc - 0x0C020000u < 0x00100000u) sh4_cover[(pc - 0x0C020000u) >> 1] = 1;\n#endif\n'
          '    hist[hn++ & 31] = pc;\n    c.pc = pc + 2;\n    sh4_exec_(cp, pc, op, in_slot);\n}')

# the interpreter's own file
LOOP = '    while (c.pc != SENTINEL) { if ((++safe_n & 255) == 0) interp_safe_point(); step(0); }\n'
prof_hook = []
loops = []
for k, it in enumerate(its):
    if k in taken:
        continue
    t = it
    if re.search(r'^static void stop\(const char \*why, u32 pc, u32 op\)', t, re.M):
        t = once(t, 'static void stop(const char *why, u32 pc, u32 op)', 'void sh4_stop(const char *why, u32 pc, u32 op)')
    if re.search(r'^static void go\(u32 target, int kind\)\n', t, re.M):
        t = once(t, 'static void go(u32 target, int kind)', 'void sh4_go(u32 target, int kind)')
    if re.search(r'^static void interp_sleep\(void\);', t, re.M):
        continue
    if re.search(r'^static void interp_sleep\(void\)\n', t, re.M):
        t = once(t, 'static void interp_sleep(void)', 'void sh4_interp_sleep(void)')
    if re.search(r'^unsigned long long interp_fpu_n\[5\];', t, re.M):
        pass
    if LOOP in t:                                # the interpreter's loop, in interp_call (or interp_call_n)
        t = once(t, LOOP, '    sh4_run();\n')
        loops.append(1)
        k_ = len(BODY)
        while k_ > 0 and BODY[k_ - 1].lstrip().startswith('/*'):
            k_ -= 1
        BODY.insert(k_, '@RUN@')
    if re.search(r'^void interp_prof_write\(void\)\n\{', t, re.M):
        # the port's runner calls this at the program's end: the translation's counts and its file go out with it
        t = body_start(t, '#ifdef SH4_TR\n    sh4_tr_misses_write();\n#endif\n')
        prof_hook.append(1)
    if 'float *const port_xmtrx_at = (float *)c.xf;' in t:
        t = once(t, 'float *const port_xmtrx_at = (float *)c.xf;', 'float *const port_xmtrx_at = (float *)sh4c.xf;')
    BODY.append(t)

RUN_TEXT = r'''/* --- SH4_FAST_RAM: the port's rd() and wr() for every address that is not RAM (sh4_core.h has the RAM case in line) --- */
#ifdef SH4_FAST_RAM
@SLOW@
#endif
/* --- translated code (naomi-tr: sh4_tr.h) -----------------------------------------------------------------------------
   sh4_budget: the instructions left until the next safe point. An interpreted instruction takes one off (sh4_step), a
   translated block its length as it is entered; where it is used up a safe point is due. interp_icount is brought up
   to date there, so between two safe points it is behind by what the budget says. */
int sh4_budget = SH4_PERIOD;
#ifdef SH4_COVER
unsigned char sh4_cover[0x80000];                /* -DSH4_COVER: the instructions the interpreter ran, a byte each, from 0x0C020000 on */
#endif
int sh4_tr_on = 1;                               /* 0: everything interpreted */
int sh4_tr_strict;                               /* 1: the interpreter's safe points only where translated code has them
                                                    (sh4_tr_ckpt), so a run is the same instruction for instruction with
                                                    translation on and off */
unsigned long long sh4_tr_entered;               /* entries into translated code from the loop below */
void sh4_safe_point(void)
{
    interp_icount += (unsigned)(SH4_PERIOD - sh4_budget);
    sh4_budget = SH4_PERIOD;
    interp_safe_point();
}
unsigned long long sh4_icount_now(void) { return interp_icount + (unsigned)(SH4_PERIOD - sh4_budget); }
struct sh4_regs *sh4_regs_ptr(void) { return &sh4c; }
int sh4_depth(void) { return depth; }

/* the code at c.pc until the function entered from host code returns (the sentinel) */
/* SH4_TR_MISSES=FILE: every address where translated code handed over to the interpreter, with how often (written at the
   end by sh4_tr_misses_write: lines "address count"): what tools/sh4tr.py --entries takes */
unsigned long long sh4_tr_stepped;               /* instructions the loop below interpreted while translation was on */
#ifdef SH4_TR
unsigned char sh4_tr_hc[SH4_TR_N];
#define MISS_SIZE 8192u
static struct { u32 pc; unsigned n; } *miss;
static int miss_asked = -1;
/* once, when the first code is run: SH4_TR=0 in the environment turns translation off; the code in RAM must be the code that
   was translated, or it is turned off; SH4_TR_STATS=1 or SH4_TR_MISSES=FILE: the counts (and the file) at the program's end
   (sh4_tr_misses_write, which interp_prof_write calls: the port's runner calls that when it ends) */
static void sh4_tr_init(void)
{
    const char *e = getenv("SH4_TR");
    miss_asked = getenv("SH4_TR_MISSES") != 0;
    if (miss_asked) miss = calloc(MISS_SIZE, sizeof *miss);
    if (e && e[0] == '0') sh4_tr_on = 0;
    /* where go() has host C to call (sh4_tr.h TR_GO): the table's entries that are not interpreted */
    for (unsigned i = 0; i < port_table_size; i++) {
        const struct port_entry *t_ = &port_table[i];
        u32 k = ((0x0C000000u | (t_->addr & PORT_RAM_MASK)) - SH4_TR_LO) >> 1;
        if (t_->fn && !(t_->interp & 1) && k < SH4_TR_N) sh4_tr_hc[k] = 1;
    }
    if (getenv("SH4_TRACE")) memset(sh4_tr_hc, 1, sizeof sh4_tr_hc);
    if (sh4_tr_on && !sh4_tr_verify()) {
        fprintf(stderr, "sh4_tr: the code in RAM is not the code that was translated: everything is interpreted\n");
        sh4_tr_on = 0;
    }
}
static void sh4_tr_miss(u32 pc)
{
    if (!miss) return;
    for (u32 h = (pc >> 1) * 2654435761u % MISS_SIZE, k = 0; k < MISS_SIZE; k++, h = (h + 1) % MISS_SIZE) {
        if (miss[h].pc == pc || !miss[h].pc) { miss[h].pc = pc; miss[h].n++; return; }
    }
}
void sh4_tr_misses_write(void);
unsigned long long sh4_icount_now(void);
void sh4_tr_misses_write(void)
{
    FILE *f;
    if (getenv("SH4_TR_STATS") || miss)
        fprintf(stderr, "sh4_tr: %llu instructions in all, %llu of them interpreted by the loop while translation was on; translated code entered %llu times from the loop\n",
                sh4_icount_now(), sh4_tr_stepped, sh4_tr_entered);
    if (!miss || !(f = fopen(getenv("SH4_TR_MISSES"), "w"))) return;
    fprintf(f, "# where translated code handed over to the interpreter: address, times\n");
    for (u32 h = 0; h < MISS_SIZE; h++) if (miss[h].pc) fprintf(f, "%08x %u\n", miss[h].pc, miss[h].n);
    fclose(f);
}
#endif
#ifdef SH4_TR
void sh4_tr_first(void) { if (miss_asked < 0) sh4_tr_init(); }       /* (state.c: before a state is loaded) */
#endif
static void sh4_run(void)
{
#ifdef SH4_TR
    int was_tr = 0;
    if (miss_asked < 0) sh4_tr_init();
#endif
#ifdef SH4_ORIG_CADENCE
    while (c.pc != SENTINEL) { if ((++safe_n & 255) == 0) interp_safe_point(); step(0); }      /* the loop as it was */
#else
#ifdef SH4_RECORD
    if (sh4_record_state == 0) sh4_record_init();
#endif
    while (c.pc != SENTINEL) {
#ifdef SH4_TR
        if (sh4_tr_on) {
            sh4_tr_fn f = sh4_tr_at(c.pc);
            if (f) { sh4_tr_entered++; sh4_tr_enter(f); was_tr = 1; continue; }
            sh4_tr_stepped++;
            if (was_tr) { was_tr = 0; if (miss_asked > 0) sh4_tr_miss(c.pc); }
        }
        if (sh4_budget <= 0 && (!sh4_tr_strict || sh4_tr_ckpt(c.pc))) sh4_safe_point();
#else
        if (sh4_budget <= 0) sh4_safe_point();
#endif
        step(0);
    }
#endif
}
/* a call with the register file as it stands (a recorded call run again, a9bench2): the function at addr until it
   returns */
void sh4_call_raw(u32 addr)
{
    u32 pr = c.pr;
    c.pr = SENTINEL; c.pc = addr;
    depth++; port_host_depth++;
    sh4_run();
    port_host_depth--; depth--;
    c.pr = pr;
}
/* the same for code other than the interpreter's own callers (the check of sh4_tr.c): from c.pc until pc is `until` with
   the stack pointer back at `sp`, everything interpreted, no safe points; 0 when `limit` instructions did not do it */
int sh4_interp_until(u32 until, u32 sp, unsigned long limit)
{
    while (!(c.pc == until && c.r[15] == sp)) {
        if (c.pc == SENTINEL || !limit--) return 0;
        step(0);
    }
    return 1;
}'''

assert len(loops) == 1, 'the interpreter\'s loop: found %d times' % len(loops)
assert len(prof_hook) == 1, 'interp_prof_write: found %d times' % len(prof_hook)
body = '\n'.join(b for b in BODY if b is not None)
assert len(SLOW) == (0 if OWN_FAST else 2)
body = once(body, '@RUN@', RUN_TEXT.replace('@SLOW@', '\n'.join(SLOW) if SLOW else '/* (the port\'s own rd_other and wr_other) */'))
head = '\n'.join(HEAD)
guard = ('/* sh4_core.h: made by mk_core.py from the port\'s sh4.c: the register file, memory access and the instruction set, shared by\n'
         '   the interpreter (sh4.c) and the code translated from the game\'s functions (sh4_tr.h). Not written by hand. */\n'
         '#ifndef SH4_CORE_H\n#define SH4_CORE_H\n'
         '/* a build that cannot pass -D to the runtime\'s files says SH4_TR, SH4_TR_LOCALS, SH4_FAST_RAM ... in this file */\n'
         '#if defined(__has_include)\n#if __has_include("sh4_tr_conf.h")\n#include "sh4_tr_conf.h"\n#endif\n#endif\n')
open(out + '/sh4_core.h', 'w').write(guard + head + '\n#endif\n')
open(out + '/sh4.c', 'w').write('/* sh4.c: made by mk_core.py from the port\'s sh4.c (the interpreter), on sh4_core.h. */\n#include "sh4_core.h"\n#include "sh4_tr.h"\n' + body + '\n')
print('sh4_core.h: %d lines; sh4.c: %d lines' % (head.count('\n') + 4, body.count('\n') + 3))
