#!/usr/bin/env python3
"""aica_tr.py PROF [PROF...]: the sound CPU's program (the AICA's ARM7) as C: port/runtime/aica_tr_von.h, included by aica.c.
PROF: PND_ARM_PROF's file (addresses that ran) with PROF.ram beside it (sound RAM). What follows from the addresses that ran by
falling through and by plain branches is translated; anything else is left to the interpreter, which hands back at any block's start.
Each instruction is step_arm's meaning of it. The program in sound RAM is compared with this one before use (aica.c)."""
import os, struct, sys
# PORT_DC=1: the Dreamcast version's (dcvo/), port/runtime/aica_tr_dc.h
OUT = os.environ['AICA_OUT'] if os.environ.get('AICA_OUT') else 'port/runtime/aica_tr_dc.h' if os.environ.get('PORT_DC') else 'port/runtime/aica_tr_von.h'
ram = None; ran = set()
for p in sys.argv[1:]:
    d = open(p, 'rb').read(); r = open(p + '.ram', 'rb').read(0x10000)
    a = [x for x, n in struct.iter_unpack('<II', d) if x < 0x10000]
    if ram is None: ram = r
    bad = [x for x in a if ram[x:x + 4] != r[x:x + 4]]
    if bad: sys.exit('%s: another program than the first (%d words, %x)' % (p, len(bad), bad[0]))
    ran |= set(a)
W = lambda a: struct.unpack_from('<I', ram, a)[0]
def target(a, op): return (a + 8 + (((op & 0xFFFFFF) ^ 0x800000) - 0x800000) * 4) & 0xFFFFFFFF
def kind(op):
    """b: a plain branch, l: branch with link, e: may set the program counter some other way, i: the interpreter does it, n: goes on"""
    t = (op >> 25) & 7; rd = (op >> 12) & 15
    if op >> 28 == 15: return 'i'
    if t == 5: return 'l' if op >> 24 & 1 else 'b'
    if t in (6, 7): return 'i'
    if t in (0, 1):
        if (op & 0x0FC000F0) == 0x90: return 'n'
        if (op & 0x0F8000F0) == 0x00800090: return 'n'
        if (op & 0x0FB00FF0) == 0x01000090: return 'i'
        if (op & 0x0E000090) == 0x90 and op & 0x60: return 'i' if rd == 15 else 'n'
        if (op & 0x0FBF0FFF) == 0x010F0000 or (op & 0x0DB0F000) == 0x0120F000: return 'i'
        if (op & 0x0FFFFFF0) == 0x012FFF10: return 'e'
        test = 8 <= (op >> 21 & 15) <= 11
        if test and not op >> 20 & 1: return 'i'
        if rd == 15 and not test: return 'i' if op >> 20 & 1 else 'e'
        return 'n'
    if t in (2, 3): return 'e' if rd == 15 and op >> 20 & 1 else 'n'
    if op & (1 << 22): return 'i'
    return 'e' if op >> 20 & 1 and op & 0x8000 else 'n'
code = set(); todo = sorted(ran); lead = set()
while todo:
    a = todo.pop()
    if a in code or a >= 0x10000: continue
    if W(a) == 0 and a not in ran: lead.add(a); continue      # (zeros nothing ran: data, which may change)
    code.add(a); op = W(a); k = kind(op); always = op >> 28 == 14
    if k in 'bl': t = target(a, op); lead.add(t); todo.append(t)
    if k != 'n': lead.add(a + 4)
    if not (always and (k == 'b' or k == 'e')): todo.append(a + 4)
for a in ran:
    if a - 4 not in ran: lead.add(a)
for a in code:
    if a - 4 not in code: lead.add(a)
lead &= code
C = ['Z', '!Z', 'C', '!C', 'N', '!N', 'V', '!V', '(C && !Z)', '(!C || Z)', '(N == V)', '(N != V)', '(!Z && N == V)', '(Z || N != V)', '1']
def reg(n, a, ahead=8): return '0x%Xu' % (a + ahead) if n == 15 else 'arm.r[%d]' % n
def shift(op, a, imm):
    """operand 2: (value, carry or None where it stays, statements before)"""
    if imm:
        v = op & 255; rot = (op >> 8 & 15) * 2
        if rot: v = (v >> rot | v << (32 - rot)) & 0xFFFFFFFF; return '0x%Xu' % v, str(v >> 31), ''
        return '0x%Xu' % v, None, ''
    ty = op >> 5 & 3
    if op & 0x10:
        return 'b_', 'k_', 'int k_ = C; const uint32_t b_ = tr_shift(%d, %s, arm.r[%d] & 255, &k_); ' % (ty, reg(op & 15, a, 12), op >> 8 & 15)
    m = reg(op & 15, a); n = op >> 7 & 31
    if n == 0:
        if ty == 0: return m, None, ''
        if ty == 1: return '0u', 'm_ >> 31', 'const uint32_t m_ = %s; ' % m
        if ty == 2: return '(uint32_t)((int32_t)m_ >> 31)', 'm_ >> 31', 'const uint32_t m_ = %s; ' % m
        return '(m_ >> 1 | (uint32_t)C << 31)', 'm_ & 1', 'const uint32_t m_ = %s; ' % m
    pre = 'const uint32_t m_ = %s; ' % m
    if ty == 0: return 'm_ << %d' % n, 'm_ >> %d & 1' % (32 - n), pre
    c = 'm_ >> %d & 1' % (n - 1)
    if ty == 1: return 'm_ >> %d' % n, c, pre
    if ty == 2: return '(uint32_t)((int32_t)m_ >> %d)' % n, c, pre
    return '(m_ >> %d | m_ << %d)' % (n, 32 - n), c, pre
def out(op, a, left):
    """the instruction's statements; left: instructions of the block after it"""
    t = op >> 25 & 7; rd = op >> 12 & 15; rn = op >> 16 & 15; k = kind(op); st = op >> 20 & 1
    if k == 'i': return 'STEP(0x%X, %d);' % (a, left)
    if k in 'bl':
        g = target(a, op); s = 'arm.r[14] = 0x%Xu; ' % (a + 4) if k == 'l' else ''
        return s + ('goto L%X;' % g if g in lead else 'PC(0x%Xu);' % g)
    gone = 'if (%s) { GONE(0x%X, ' + str(left) + '); }'
    if t in (0, 1):
        if (op & 0x0FC000F0) == 0x90:
            s = '{ const uint32_t v_ = %s * %s%s; arm.r[%d] = v_; ' % (reg(op & 15, a, 4), reg(op >> 8 & 15, a, 4), ' + ' + reg(rd, a, 4) if op >> 21 & 1 else '', rn)
            return s + ('N = v_ >> 31; Z = v_ == 0; ' if st else '') + '}'
        if (op & 0x0F8000F0) == 0x00800090:
            x, y = reg(op & 15, a, 4), reg(op >> 8 & 15, a, 4)
            s = '{ uint64_t v_ = ' + ('(uint64_t)((int64_t)(int32_t)%s * (int32_t)%s)' if op >> 22 & 1 else '(uint64_t)%s * %s') % (x, y) + '; '
            if op >> 21 & 1: s += 'v_ += (uint64_t)arm.r[%d] << 32 | arm.r[%d]; ' % (rn, rd)
            return s + 'arm.r[%d] = (uint32_t)v_; arm.r[%d] = (uint32_t)(v_ >> 32); ' % (rd, rn) + ('N = v_ >> 63; Z = v_ == 0; ' if st else '') + '}'
        if (op & 0x0E000090) == 0x90 and op & 0x60:
            off = '%du' % ((op >> 4 & 0xF0) | op & 15) if op >> 22 & 1 else reg(op & 15, a, 4)
            pre, wb = op >> 24 & 1, not op >> 24 & 1 or op >> 21 & 1
            s = '{ const uint32_t b_ = %s, n_ = b_ %s %s, a_ = %s; (void)n_; ' % (reg(rn, a), '+' if op >> 23 & 1 else '-', off, 'n_' if pre else 'b_')
            if st:
                f = {1: 'rd16(a_)', 2: '(uint32_t)(int32_t)(int8_t)rd8(a_)', 3: '(uint32_t)(int32_t)(int16_t)rd16(a_)'}[op >> 5 & 3]
                return s + 'const uint32_t v_ = %s; ' % f + ('arm.r[%d] = n_; ' % rn if wb else '') + 'arm.r[%d] = v_; }' % rd
            return s + 'const int g_ = tr_wr16(a_, arm.r[%d]); ' % rd + ('arm.r[%d] = n_; ' % rn if wb else '') + gone % ('g_', a + 4) + ' }'
        if (op & 0x0FFFFFF0) == 0x012FFF10: return 'PC(%s & ~1u);' % reg(op & 15, a, 4)
        o = op >> 21 & 15; imm = op >> 25 & 1
        b, carry, pre = shift(op, a, imm)
        s = '{ ' + pre + 'const uint32_t x_ = %s, y_ = %s; (void)x_; ' % (reg(rn, a, 8 if imm or not op & 0x10 else 12), b)
        logical = o in (0, 1, 8, 9, 12, 13, 14, 15)
        e = {0: 'x_ & y_', 1: 'x_ ^ y_', 8: 'x_ & y_', 9: 'x_ ^ y_', 12: 'x_ | y_', 13: 'y_', 14: 'x_ & ~y_', 15: '~y_',
             2: 'x_ - y_', 10: 'x_ - y_', 3: 'y_ - x_', 4: 'x_ + y_', 11: 'x_ + y_', 5: 'x_ + y_ + C', 6: 'x_ - y_ - !C', 7: 'y_ - x_ - !C'}[o]
        s += 'const uint32_t v_ = %s; ' % e
        if st:
            fl = 'N = v_ >> 31; Z = v_ == 0; '
            if logical: fl += '' if carry is None else 'C = %s; ' % carry
            elif o in (2, 10): fl += 'C = x_ >= y_; V = ((x_ ^ y_) & (x_ ^ v_)) >> 31; '
            elif o == 3: fl += 'C = y_ >= x_; V = ((y_ ^ x_) & (y_ ^ v_)) >> 31; '
            elif o in (4, 11): fl += 'C = v_ < x_; V = (~(x_ ^ y_) & (x_ ^ v_)) >> 31; '
            elif o == 5: fl += 'C = ((uint64_t)x_ + y_ + C) >> 32; V = (~(x_ ^ y_) & (x_ ^ v_)) >> 31; '
            elif o == 6: fl += 'C = (uint64_t)x_ >= (uint64_t)y_ + !C; V = ((x_ ^ y_) & (x_ ^ v_)) >> 31; '
            else: fl += 'C = (uint64_t)y_ >= (uint64_t)x_ + !C; V = ((y_ ^ x_) & (y_ ^ v_)) >> 31; '
            s += fl
        if 8 <= o <= 11: return s + '}'
        return s + ('PC(v_); }' if rd == 15 else 'arm.r[%d] = v_; }' % rd)
    if t in (2, 3):
        if op >> 25 & 1: off, _, pre = shift(op & ~0x10, a, 0)
        else: off, pre = '%du' % (op & 0xFFF), ''
        idx, wb, byte = op >> 24 & 1, not op >> 24 & 1 or op >> 21 & 1, op >> 22 & 1
        s = '{ ' + pre + 'const uint32_t b_ = %s, n_ = b_ %s (%s), a_ = %s; (void)n_; ' % (reg(rn, a), '+' if op >> 23 & 1 else '-', off, 'n_' if idx else 'b_')
        if st:
            s += 'const uint32_t v_ = %s; ' % ('rd8(a_)' if byte else 'rd32(a_)')
            if wb and rn != rd: s += 'arm.r[%d] = n_; ' % rn
            return s + ('PC(v_ & ~3u); }' if rd == 15 else 'arm.r[%d] = v_; }' % rd)
        s += 'const int g_ = %s(a_, %s); ' % ('tr_wr8' if byte else 'tr_wr32', reg(rd, a, 12))
        return s + ('arm.r[%d] = n_; ' % rn if wb else '') + gone % ('g_', a + 4) + ' }'
    L = [i for i in range(16) if op >> i & 1]; n = len(L); up, pre = op >> 23 & 1, op >> 24 & 1
    st0 = ('+ 4' if pre else '+ 0') if up else '- %d' % (4 * n if pre else 4 * n - 4)
    s = '{ const uint32_t b_ = arm.r[%d], a_ = b_ %s; (void)a_; ' % (rn, st0); nb = 'b_ %s %d' % ('+' if up else '-', 4 * n)
    if st:
        if op >> 21 & 1: s += 'arm.r[%d] = %s; ' % (rn, nb)
        for j, i in enumerate(L): s += ('arm.r[%d] = rd32(a_ + %d); ' % (i, 4 * j)) if i < 15 else 'PC(rd32(a_ + %d) & ~3u); ' % (4 * j)
        return s + '}'
    s += 'int g_ = 0; '
    for j, i in enumerate(L): s += 'g_ |= tr_wr32(a_ + %d, %s); ' % (4 * j, reg(i, a, 12))
    return s + ('arm.r[%d] = %s; ' % (rn, nb) if op >> 21 & 1 else '') + gone % ('g_', a + 4) + ' }'
top = max(code) // 4 + 1; order = sorted(code)
with open(OUT, 'w') as f:
    f.write('/* made by tools/10-port/aica_tr.py from the sound CPU\'s program: %d instructions, %d blocks. Not written by hand. */\n' % (len(code), len(lead)))
    h = 0xCBF29CE484222325                       # FNV-1a of the program's words: the check needs no copy of them
    for x in order: h = ((h ^ W(x)) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    f.write('#define TR_TOP %d\n#define TR_SUM 0x%016XULL\nstatic const uint16_t tr_at[] = {\n' % (top, h))
    for i in range(0, len(order), 12): f.write('    ' + ' '.join('0x%X,' % a for a in order[i:i + 12]) + '\n')
    f.write('};\n/* from arm.r[15], for `room` instructions (to the end of the block they end in); returns how many it did */\nstatic int tr_run(int room)\n{\n    static const void *const at[TR_TOP] = {\n')
    ls = sorted(lead)
    for i in range(0, len(ls), 6): f.write('        ' + ' '.join('[%d] = &&L%X,' % (a // 4, a) for a in ls[i:i + 6]) + '\n')
    f.write('    };\n    int left = room, N, Z, C, V;\n    UNPACK;\n    goto enter;\n')
    blocks = []; cur = None
    for a in order:
        if a in lead or cur is None or a != cur[-1] + 4: cur = [a]; blocks.append(cur)
        else: cur.append(a)
    for b in blocks:
        f.write('L%X: if (left <= 0) PCOUT(0x%Xu); left -= %d;\n' % (b[0], b[0], len(b)))
        for j, a in enumerate(b):
            op = W(a); s = out(op, a, len(b) - 1 - j); cc = op >> 28
            f.write('    ' + (s if cc >= 14 else 'if (%s) { %s }' % (C[cc], s)) + '\n')
        n = b[-1] + 4; op = W(b[-1])
        if not (op >> 28 == 14 and kind(op) in 'be'): f.write('    goto L%X;\n' % n if n in lead else '    PCOUT(0x%Xu);\n' % n)
    f.write('enter:\n    { const uint32_t p_ = arm.r[15] >> 2; if (p_ < TR_TOP && !(arm.r[15] & 3) && at[p_] && left > 0) goto *at[p_]; }\nout:\n    PACK;\n    return room - left;\n}\n')
print('aica_tr: %d instructions (%d of them ran), %d blocks, %d left to the interpreter' % (len(code), len(ran), len(lead), sum(kind(W(a)) == 'i' for a in code)))
