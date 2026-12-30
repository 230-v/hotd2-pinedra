#!/usr/bin/env python3
"""kobj_take.py [TR_DIR]: the model kernel's translated functions again, for the object path (port/runtime/pnd_kernel.c
pnd_kobj_run): every function the translation of FUN_0c072562 reaches (its calls, its tail calls, the calls through a
register the kernel makes: the vertex colour and bump routines, the vertex colour handler), compiled once more with the
SH-4's registers in locals (SH4_TR_LOCALS) and FTRV through copies of its operands (so the locals are not taken by
address and stay in host registers), and with calls between them made directly (port/runtime/pnd_kobj.h). The statements
are the translation's own: the same results, instruction count and safe points as the translated functions.

Reads build/native/tr/ (tools/10-port/tr_take.sh's copy of the translator's files: nothing of the translator is changed)
and writes into it:
  kobj_core.h   sh4_core.h with FTRV through copies (its SH4_FTRV_DIRECT block off) and a guard of its own
  kobj_tr.h     sh4_tr.h on kobj_core.h
  kobj_gen.c    the functions as ko_<address>, and kobj_tab: a translated function's index -> its ko_ version
Run by tools/10-port/tr_take.sh after it has taken the files."""
import os, re, sys

TR = sys.argv[1] if len(sys.argv) > 1 else 'build/native/tr'
ROOT_FN = 0x0C072562
EXTRA = [0x0C078A80, 0x0C079480, 0x0C074ECA, 0x0C071A82]   # reached through a register (jsr @r0, the handler's jmp)
LO, HI = 0x0C071000, 0x0C07B600

def read(name):
    return open(os.path.join(TR, name)).read()

# the translated functions' table: an index for each
gen = read('sh4_tr_gen.c')
m = re.search(r'const sh4_tr_fn sh4_tr_fns\[[^\]]*\]\s*=\s*\{(.*?)\};', gen, re.S)
if not m:
    sys.exit('kobj_take: no sh4_tr_fns in sh4_tr_gen.c')
fns = [s.strip() for s in m.group(1).split(',') if s.strip()]
index = {}
for i, s in enumerate(fns):
    mm = re.match(r'tr_([0-9a-f]{8})$', s)
    if mm:
        index[int(mm.group(1), 16)] = i

# every translated function's text (its W_ line and its body), and what it calls
funcs, calls = {}, {}
for name in sorted(os.listdir(TR)):
    if not re.match(r'tr_\d\d\.c$', name):
        continue
    text = read(name)
    for mm in re.finditer(r'(/\* [^\n]* \*/\n)?(#define W_([0-9a-f]{8}) [^\n]*\n)void tr_\3\(void\)\n\{\n(.*?)\n\}\n', text, re.S):
        a = int(mm.group(3), 16)
        body = mm.group(4)
        funcs[a] = (mm.group(2), body)
        calls[a] = {int(x, 16) for x in re.findall(r'TR_(?:CALL|BRA_OUT)\(0x([0-9a-f]{8})u', body)}

todo, keep = [ROOT_FN] + EXTRA, set()
while todo:
    a = todo.pop()
    if a in keep or a not in funcs or not (LO <= a < HI):
        continue
    keep.add(a)
    todo.extend(calls[a])
missing = [hex(a) for a in [ROOT_FN] + EXTRA if a not in funcs]
if missing:
    sys.exit('kobj_take: not translated: ' + ' '.join(missing))

# the headers, from the taken ones
core = read('sh4_core.h')
if core.count('#ifdef SH4_FTRV_DIRECT') != 1 or core.count('#ifndef SH4_CORE_H\n#define SH4_CORE_H') != 1:
    sys.exit('kobj_take: sh4_core.h is not as this script knows it')
core = core.replace('#ifdef SH4_FTRV_DIRECT', '#if 0   /* kobj: FTRV through copies of its operands */')
core = core.replace('#ifndef SH4_CORE_H\n#define SH4_CORE_H', '#ifndef KOBJ_CORE_H\n#define KOBJ_CORE_H')
trh = read('sh4_tr.h')
if trh.count('#include "sh4_core.h"') != 1 or trh.count('#ifndef SH4_TR_H\n#define SH4_TR_H') != 1:
    sys.exit('kobj_take: sh4_tr.h is not as this script knows it')
trh = trh.replace('#include "sh4_core.h"', '#include "kobj_core.h"').replace('#ifndef SH4_TR_H\n#define SH4_TR_H', '#ifndef KOBJ_TR_H\n#define KOBJ_TR_H')
head = '/* made by tools/10-port/kobj_take.py from the taken %s: not written by hand */\n'
open(os.path.join(TR, 'kobj_core.h'), 'w').write(head % 'sh4_core.h' + core)
open(os.path.join(TR, 'kobj_tr.h'), 'w').write(head % 'sh4_tr.h' + trh)

out = [head % 'translation' + '/* %d functions: FUN_0c072562 and what it reaches */' % len(keep),
       ('#define SH4_TR_LOCALS 1' if os.environ.get('KOBJ_LOCALS') == '1' else '/* registers in sh4c, as the translation has them (KOBJ_LOCALS=1: in locals) */'), '#include "kobj_tr.h"', '#include "pnd_kobj.h"', '']
for a in sorted(keep):
    w, body = funcs[a]
    out.append(w.rstrip('\n'))
    out.append('void ko_%08x(void)\n{\n%s\n}\n' % (a, body))
out.append('const sh4_tr_fn kobj_tab[%d] = {' % len(fns))
for a in sorted(keep):
    if a in index:
        out.append('    [%d] = ko_%08x,' % (index[a], a))
out.append('};')
out.append('const unsigned kobj_tab_n = %d;' % len(fns))
open(os.path.join(TR, 'kobj_gen.c'), 'w').write('\n'.join(out) + '\n')
print('kobj_take: %d functions for the object path into %s/kobj_gen.c' % (len(keep), TR))
