"""native_build.py [--jobs N] [--only PATTERN] [--compile-only] [--keep-objects]: builds the native (x86-64 Linux) game from the C in src/.

Steps:
  compile  every src/game/**/*.c with the host compiler into build/native/obj/ (errors listed per file in build/native/errors.txt)
  census   what the objects define and need (nm)
  stubs    a stub for each function the game needs and no object defines (it reports itself once and returns 0);
           symbols.txt's data names become absolute symbols at their console addresses
  table    the dispatch table: console address -> host function, for calls through pointers and addresses
  link     build/native/<your disc image's name>, with port/runtime and the play math

The game's C runs unchanged. It is compiled for x32 (x86-64 instructions and register calling convention, 32-bit int, long
and pointers: the SH-4's sizes, so every record keeps its console layout), then converted to ELF64 and linked with the
x86-64 runtime. Its memory sits at the console's addresses (port/runtime/runner.c maps it) and a call to a console address
faults into the dispatch table. See port/README.md.
"""
import os as _tp_os, sys as _tp_sys  # noqa: E401  every tools folder on the import path (tools/toolpath.py)
_tp_sys.path.insert(0, _tp_os.path.normpath(_tp_os.path.join(_tp_os.path.dirname(_tp_os.path.abspath(__file__)), '..')))
import toolpath  # noqa: E402,F401
import argparse, concurrent.futures as cf, os, re, subprocess, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))


def sdk_unit_text(source, wanted):
    """A unit the port compiles from one SDK source file: the file as it is, with its includes, types, data and static
    helpers, and of its other functions only the wanted ones ({name: its text}). The rest are left out: the repo has its
    own C for those, and a function has one C in the build."""
    from sdk_place import definitions
    out = source
    for name, start, end in sorted(definitions(source), key=lambda d: -d[1]):
        if name not in wanted and not re.match(r'\s*static\b', source[start:end]):
            out = out[:start] + out[end:]
    have = {d[0] for d in definitions(out)}
    for name, text in sorted(wanted.items()):        # a definition the reader did not find in the file: once, from its own text
        if name not in have and text.strip() not in out:
            out = out.rstrip('\n') + '\n\n' + text.rstrip('\n') + '\n'
    return re.sub(r'\n{4,}', '\n\n\n', out)


SDK_INC = {}        # unit file name -> the folders its headers are in (fixed_src fills it)
INC_NAMES = ('inc', 'include', 'fl', 'fm')          # folders of a source tree that hold shared headers (as sdk_source.py)


def _sdk_plan(root):
    """({source file path: {function: its text}}, [(function, why it gets no unit)]) for the functions whose only C is the
    SDK's own source: sdk-verified.txt lists them, sdk-source/<function>.c holds each one's text and names its source file,
    and the folders tools/5-generated/sdk_source.py was given are staged under build/sdk-source/work. Left out: a function
    with C in src/ or sdk/ (that C is the one the build uses) and a function inside a `hardware` range of sdk.txt"""
    import layout
    from sdk_place import definitions
    cwd = os.getcwd()
    os.chdir(root)
    try:
        if not os.path.exists('sdk-verified.txt'):
            return {}, []
        have = set()
        for f in layout.c_files():
            have |= {d[0] for d in definitions(open(f, errors='replace').read())}
        listed = {l.split()[3]: int(l.split()[1], 16) for l in open('functions.txt') if l.startswith('F ') and len(l.split()) > 3}
        need = sorted(n for n in (l.strip() for l in open('sdk-verified.txt')) if n and not n.startswith('#')
                      and n in listed and n not in have and not layout.is_hardware(listed[n]))
        where = {}
        work = os.path.join('build', 'sdk-source', 'work')
        for r, dirs, files in os.walk(work):
            dirs[:] = [d for d in dirs if not (r == work and (d == 'out' or d.startswith('sdkinc')))]
            for x in files:
                if x.lower().endswith('.c'):
                    where.setdefault(x, []).append(os.path.join(r, x))
        by_file, missed = {}, []
        for n in need:
            if not os.path.exists('sdk-source/%s.c' % n):
                missed.append((n, 'sdk-source/%s.c is not there' % n))
                continue
            lines = open('sdk-source/%s.c' % n, errors='replace').read().split('\n')
            m = re.match(r'/\* (\S+?),', lines[0])
            name = m.group(1) if m else '?'
            path = next((p for p in where.get(name, []) if re.search(r'\b%s\s*\(' % re.escape(n), open(p, errors='replace').read())), None)
            if path:
                by_file.setdefault(path, {})[n] = '\n'.join(lines[1:])
            else:
                missed.append((n, 'its source file %s was not found' % name))
        return by_file, missed
    finally:
        os.chdir(cwd)


def sdk_source_missed(root):
    """[(function, why)]: the functions with no C that are not hardware and that the SDK source gave no unit for. Empty
    when hardware is all the build leaves out of the SDK source"""
    return _sdk_plan(root)[1]


def sdk_source_units(root):
    """{unit file name: (text, [header folders])}: the fallback to the SDK's own source, one unit per source file. The header
    folders are the file's own, its source tree's include folders, then the SDK's, in that order (as sdk_source.py compiled it)"""
    by_file, _ = _sdk_plan(root)
    work = os.path.join('build', 'sdk-source', 'work')
    out, used = {}, set()
    for path in sorted(by_file):
        tree = os.path.join(work, os.path.relpath(path, work).split(os.sep)[0])
        dirs = [os.path.dirname(path)]
        for r, ds, _fs in os.walk(os.path.join(root, tree)):
            dirs += [os.path.relpath(os.path.join(r, d), root) for d in sorted(ds) if d.lower() in INC_NAMES]
        incs = sorted(os.path.join(work, d) for d in os.listdir(os.path.join(root, work)) if d.startswith('sdkinc'))
        dirs += incs + [os.path.join(i, 'SHC') for i in incs if os.path.isdir(os.path.join(root, i, 'SHC'))]
        dirs += [d for d in ('sdk-headers',) if os.path.isdir(os.path.join(root, d))]
        base = 'sdksrc_' + re.sub(r'\W', '_', os.path.splitext(os.path.basename(path))[0]).lower()
        name, k = base, 2
        while name in used:
            name, k = '%s_%d' % (base, k), k + 1
        used.add(name)
        out[name + '.c'] = (sdk_unit_text(open(os.path.join(root, path), errors='replace').read(), by_file[path]),
                            [os.path.join(root, d) for d in dirs])
    return out


def interpreted(stub_fns, fns, root):
    """of the functions with no C (fns: name -> address), the ones the port runs from the original code. One inside a
    `hardware` range of sdk.txt (tools/common/layout.py) is not: its code talks to hardware the host does not have, the port's
    host code stands in for that library from above, and a stub that reports itself is all it gets"""
    import layout
    cwd = os.getcwd()
    os.chdir(root)
    try:
        return [n for n in stub_fns if not layout.is_hardware(fns[n])]
    finally:
        os.chdir(cwd)


def fixed_src():
    """build/native/src_fixed: the C as the port compiles it, in one folder: src/ as the decomp has it (the port never
    changes it: a fix to the C is made in src/, for the console build too), and the SDK's C from sdk/ beside it
    (tools/common/layout.py). Files are rewritten only when their text changes"""
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
    src, out = os.path.join(root, 'src'), os.path.join(root, 'build', 'native', 'src_fixed')
    os.makedirs(out, exist_ok=True)
    keep = set()
    for f in os.listdir(src):
        if not os.path.isfile(os.path.join(src, f)):
            continue
        keep.add(f)
        data = open(os.path.join(src, f), 'rb').read()
        dst = os.path.join(out, f)
        if not os.path.exists(dst) or open(dst, 'rb').read() != data:
            open(dst, 'wb').write(data)
    import layout                                    # tools/common/layout.py: where the C lives
    cwd = os.getcwd()
    os.chdir(root)
    try:
        sdk = layout.sdk_files()
        layout.c_files()                             # stops on a file name two folders share: the copy below is flat
    finally:
        os.chdir(cwd)
    for p in sdk:                                    # the SDK's C (sdk/<library>/), beside the game's: a port needs it built
        f = os.path.basename(p)
        keep.add(f)
        data = open(os.path.join(root, p), 'rb').read()
        dst = os.path.join(out, f)
        if not os.path.exists(dst) or open(dst, 'rb').read() != data:
            open(dst, 'wb').write(data)
    for f, (text, dirs) in sorted(sdk_source_units(root).items()):      # the fallback: the SDK's own source, where the repo has no C
        keep.add(f)
        SDK_INC[f] = dirs
        data = text.encode('utf-8', 'replace')
        dst = os.path.join(out, f)
        if not os.path.exists(dst) or open(dst, 'rb').read() != data:
            open(dst, 'wb').write(data)
    for n, why in sdk_source_missed(root):
        print('no C and not hardware: %s (%s)' % (n, why), flush=True)
    for n, p in sorted(unproven_files(root).items()):                   # the unproven C: compiled, run only where
        f = 'unproven_' + os.path.basename(p)                           # port/unproven-keep.txt names it (read_excluded)
        keep.add(f)
        data = open(p, 'rb').read()
        dst = os.path.join(out, f)
        if not os.path.exists(dst) or open(dst, 'rb').read() != data:
            open(dst, 'wb').write(data)
    for f in os.listdir(out):
        if f not in keep:
            os.remove(os.path.join(out, f))
    return out


def unproven_files(root):
    """{function: file} of the generator's unproven C that is for a port's run-time checker (unproven/INDEX.tsv: the
    classes no-cases, no-comparison and return-only; one function a file)"""
    idx, out = os.path.join(root, 'unproven', 'INDEX.tsv'), {}
    if os.path.exists(idx):
        for line in open(idx):
            p = line.rstrip('\n').split('\t')
            if len(p) >= 7 and not line.startswith('#') and p[6] == 'yes':
                out[p[0]] = os.path.join(root, p[2])
    return out


def port_conf(root):
    """port/port.conf, where a port says what it is built as; {} without the file (the Dreamcast port this tool was
    written for: everything from the repo's .env and port/runtime/machine.h's defaults). `KEY = value` a line, # a comment:

      NAME, TITLE      the program's file name and its window's title (else: the disc image's name, GDI in .env)
      WIDESCREEN       1 or 0 (else: PORT_WIDESCREEN in .env)
      MACHINE          naomi: -DPORT_NAOMI=1 (the runtime's NAOMI parts); else the Dreamcast
      RAM_SIZE, VRAM_SIZE, ARAM_SIZE, IMAGE_BASE, ENTRY, VBR, INTERP_STACK
                       the machine's numbers, each passed to the runtime as -DPORT_<KEY>=<value>u (machine.h)
      ARM_IMAGE_BASE   the address the ARM program is linked at (else the linker's, 0x00010000)
      TRANSLATOR       1: the translator's files of build/native/tr/ are linked in (tools/10-port/tr_take.sh; PORT_TR in the
                       environment says the same for one build)
      GAME_C           0: no game C is compiled; the whole program runs from its entry point (ENTRY) in the
                       interpreter. 1 (the default): src/ and sdk/ as always
      RUNTIME          the files of port/runtime the program is linked with (else: all of them)
      SA_NUMERIC       console: sa_numeric built with SA_NUMERIC_CONSOLE, the SH-4's own bits for FIPR, FTRV, FSRRA and FSCA
                       (PORT_SA_NUMERIC=console in the environment: the same for one build, for checking)
                       (third_party/sa_numeric/sine-console.h is its sine table, printed by sine.c from that build);
                       else its default build, which is what Pinedra's VFP and NEON bodies in fast.c are exact for
      HOST_FUNCTIONS   the runtime's functions that take the place of the game's of the same name (or address, as
                       port_entry_<address>) in the dispatch table; without the key every one the runtime defines does
                       (the Dreamcast port's way), with it only those named, which may be none"""
    conf = {}
    path = os.path.join(root, 'port', 'port.conf')
    if os.path.exists(path):
        for line in open(path):
            line = line.split('#', 1)[0].strip()
            if '=' in line:
                k, v = line.split('=', 1)
                conf[k.strip()] = v.strip()
    return conf


_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
CONF = port_conf(_ROOT)
if os.environ.get('PORT_HOST_FUNCTIONS') is not None:     # Pinedra (local): the runtime functions named for one build ('': none)
    CONF['HOST_FUNCTIONS'] = os.environ['PORT_HOST_FUNCTIONS']
if os.environ.get('PORT_RUNTIME'):                       # Pinedra (local): the runtime files for one build
    CONF['RUNTIME'] = os.environ['PORT_RUNTIME']
# PORT_GAME_C=0 in the environment: this build without the game's C (the reference a build with C is compared with);
# PORT_EXE=NAME: the program's file name in build/native/, so that such a build, or one for ARM, leaves the other alone
GAME_C = os.environ.get('PORT_GAME_C', CONF.get('GAME_C', '1')) != '0'
if GAME_C:
    os.environ['PORT_SRC'] = fixed_src()
else:
    os.environ['PORT_SRC'] = os.path.join(_ROOT, 'build', 'native', 'src_fixed')
    os.makedirs(os.environ['PORT_SRC'], exist_ok=True)
import sh4abi  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
OUT = os.path.join(ROOT, 'build', 'native')
CC = os.environ.get('CC', 'clang')
ARM = os.environ.get('PORT_ARM') == '1'
OBJ = os.path.join(OUT, 'obj-arm' if ARM else 'obj')       # the two targets' objects apart: one tree builds both
ARM_FLAGS = ['--target=arm-linux-gnueabihf', '-mcpu=cortex-a9', '-mfpu=neon', '-mfloat-abi=hard', '-fsigned-char'] + [x for x in os.environ.get('PORT_ARM_FLAGS', '').split('|') if x]   # (PORT_ARM_FLAGS: where the ARM's libraries are, tools/make_windows.py)
# char signed as on the SH-4 and x86
GAME_CC = [CC] + ARM_FLAGS if ARM else [CC, '--target=x86_64-linux-gnux32']
NM = 'llvm-nm' if ARM else 'nm'
OBJCOPY = 'llvm-objcopy' if ARM else 'objcopy'

GAME_FLAGS = ['-std=gnu89', '-O1', '-g', '-w', '-fno-pie', '-fno-pic', '-fwrapv', '-fno-strict-aliasing', '-fsigned-char',
              '-ffp-contract=off', '-fno-builtin', '-fcommon', '-fno-stack-protector', '-fno-omit-frame-pointer',
              '-ftrivial-auto-var-init=zero',
              '-Wno-error=incompatible-pointer-types', '-Wno-error=int-conversion', '-Wno-error=implicit-function-declaration',
              '-Wno-error=implicit-int', '-Wno-error=return-type', '-Wno-error=incompatible-function-pointer-types',
              '-I' + os.environ['PORT_SRC'], '-I' + os.path.join(ROOT, 'port', 'runtime'),
              '-include', os.path.join(ROOT, 'port', 'runtime', 'prelude.h')]
HOST_FLAGS = (ARM_FLAGS + ['-I' + os.path.join(ROOT, 'port', 'arm', 'include')] if ARM else []) + \
             ['-std=gnu11', '-O2', '-g', '-Wall', '-fno-pie', '-fno-pic', '-I' + os.path.join(ROOT, 'port', 'runtime'),
              '-I' + os.path.join(ROOT, 'port', 'third_party', 'sa_numeric')] + \
             (['-DSA_NUMERIC_CONSOLE'] if os.environ.get('PORT_SA_NUMERIC', CONF.get('SA_NUMERIC')) == 'console' else [])   # sa_numeric's console build: the SH-4's own bits
RUNTIME = sorted('port/runtime/' + f for f in (CONF['RUNTIME'].split() if 'RUNTIME' in CONF else
                                               os.listdir(os.path.join(ROOT, 'port', 'runtime')))
                 if f.endswith('.c') and not (ARM and f in ('render.c', 'draw.c')))
# TRANSLATOR = 1 of port/port.conf, or PORT_TR=1 (0) in the environment: the functions that run from the original code
# run translated, not interpreted. The register-level translator's files (tools/10-port/tr_take.sh puts them into
# build/native/tr/) are linked in, its split of the port's interpreter in the place of port/runtime/sh4.c
TR = os.environ.get('PORT_TR', CONF.get('TRANSLATOR', '0')) == '1'
if TR:
    _tr = os.path.join(ROOT, 'build', 'native', 'tr')
    if not os.path.exists(os.path.join(_tr, 'sh4.c')):
        sys.exit('PORT_TR=1: no build/native/tr/sh4.c; run tools/10-port/tr_take.sh first')
    if os.path.getmtime(os.path.join(_tr, 'sh4.c')) < os.path.getmtime(os.path.join(ROOT, 'port', 'runtime', 'sh4.c')):
        sys.exit('PORT_TR=1: port/runtime/sh4.c is newer than its split in build/native/tr/; run tools/10-port/tr_take.sh again')
    RUNTIME = [f for f in RUNTIME if f != 'port/runtime/sh4.c'] + sorted('build/native/tr/' + f for f in os.listdir(_tr) if f.endswith('.c'))
    HOST_FLAGS += ['-I' + _tr]                   # the translator's headers for the runtime's own files (pnd_kernel.c)
MACHINE_KEYS = ('RAM_SIZE', 'VRAM_SIZE', 'ARAM_SIZE', 'IMAGE_BASE', 'ENTRY', 'VBR', 'INTERP_STACK')
MACHINE_DEFINES = ['-DPORT_%s=%su' % (k, CONF[k]) for k in MACHINE_KEYS if k in CONF] + \
                  (['-DPORT_NAOMI=1'] if CONF.get('MACHINE') == 'naomi' else ['-DPORT_DC=1'] if CONF.get('MACHINE') == 'dreamcast' else [])
MACHINE_DEFINES += ['-D%s=1' % d for d in CONF.get('DEFINE', '').split()]
if ARM:
    RUNTIME += ['port/arm/sdl_shim.c', 'port/arm/stubs.c']
NUMERIC = ['port/third_party/sa_numeric/fast.c']   # Pinedra (local): the build the library names for a program that plays, same bits


def pnd_return_kinds():
    """Pinedra (local, port_check.py): what each function's C returns, from its definition's first line: 0 nothing, 1 a
    word (an integer of 32 bits, a pointer), 2 a float, 4 a byte, 5 two bytes; a type this does not know is left out
    (3, not compared). 0x80 is added where the interpreter cannot hand the C its arguments (sh4.c's host call passes
    four words in registers, four from the stack and eight floats): a struct by value, a type not known, more than
    eight words or eight floats. Such a function is never checked and always interpreted"""
    out = {}
    d = os.environ['PORT_SRC']
    head = re.compile(r'^(?:static\s+|extern\s+)?((?:(?:unsigned|signed|const|volatile|struct|enum)\s+)*\w+)((?:\s*\*)*)\s*'
                      r'(\w+)\s*\(([^;{}]*)\)\s*\{', re.M)
    word = {'int', 'long', 'unsigned', 'signed', 'unsigned int', 'signed int', 'unsigned long', 'signed long', 'Sint32',
            'Uint32', 'Int', 'Bool', 'Sint', 'Uint', 'size_t', 'u32', 's32'}
    byte = {'char', 'unsigned char', 'signed char', 'Sint8', 'Uint8', 'u8', 's8'}
    half = {'short', 'unsigned short', 'signed short', 'Sint16', 'Uint16', 'u16', 's16'}
    for fn in sorted(os.listdir(d)):
        if not fn.endswith('.c'):
            continue
        for m in head.finditer(open(os.path.join(d, fn), errors='replace').read()):
            t, stars, name = ' '.join(m.group(1).replace('const ', '').replace('volatile ', '').split()), m.group(2), m.group(3)
            if name in out:
                continue
            if stars.strip():
                k = 1
            elif t == 'void':
                k = 0
            elif t in ('float', 'double', 'Float', 'Float32'):
                k = 2
            elif t in word or t.startswith('enum '):
                k = 1
            elif t in byte:
                k = 4
            elif t in half:
                k = 5
            else:
                k = 3
            words = floats = odd = 0
            for a in m.group(4).split(','):
                a = ' '.join(a.replace('const ', '').replace('volatile ', '').split())
                if a in ('', 'void'):
                    continue
                if '*' in a or '(' in a or '[' in a:
                    words += 1
                    continue
                ty = ' '.join(a.split()[:-1]) if len(a.split()) > 1 else a       # without the parameter's name
                if ty in ('float', 'double', 'Float', 'Float32'):
                    floats += 1
                elif ty in word or ty in byte or ty in half or ty.startswith('enum '):
                    words += 1
                else:
                    odd += 1
            out[name] = k | (0x80 if odd or words > 8 or floats > 8 else 0)
    return out


def read_excluded():
    """port/exclude.txt: functions whose C is not to run in this port (a name a line, # a comment: why). Their C is still
    compiled, as a weak definition nothing is inlined from, and the function gets the interpreter's wrapper under its
    name: every call, from C or from interpreted code, runs the original"""
    out = set()
    for path in exclude_files():
        for line in open(path):
            line = line.split('#', 1)[0].split()
            if line:
                out.add(line[0])
    out |= set(os.environ.get('PORT_EXCLUDE', '').replace(',', ' ').split())     # more names for one build: a search
    # the generator's unproven C runs only where the checker passed it: port/unproven-keep.txt (a name a line).
    # PORT_UNPROVEN=all in the environment: all of it, for the checker's runs that make that list
    if os.environ.get('PORT_UNPROVEN') != 'all':
        keep, path = set(), os.path.join(_ROOT, 'port', 'unproven-keep.txt')
        if os.path.exists(path):
            keep = {l.split('#', 1)[0].split()[0] for l in open(path) if l.split('#', 1)[0].split()}
        out |= set(unproven_files(_ROOT)) - keep
    return out


def exclude_files():
    """port/exclude.txt, port/exclude-args.txt (C whose calls leave out arguments: tools/10-port/call_conv.py --static
    writes it) and port/exclude-floats.txt (C that is only a last place of a float away from the original)
    unless the port keeps that C: FLOATS = c in port/port.conf, or PORT_FLOATS=c in the environment"""
    names = ['exclude.txt', 'exclude-args.txt'] + ([] if os.environ.get('PORT_FLOATS', CONF.get('FLOATS', '')) == 'c' else ['exclude-floats.txt'])
    return [p for p in (os.path.join(_ROOT, 'port', n) for n in names) if os.path.exists(p)]


EXCLUDED = read_excluded()


def variadic_named(srcs):
    """{function: the number of its named arguments} of the functions the game's C declares with variable arguments
    (`int nlPrintf(int, ...);`): what a wrapper into the interpreter has to know of them (port.h PORT_INTERP_VA)"""
    out = {}
    for src in srcs:
        p = os.path.join(OUT, 'src', os.path.basename(src))
        text = open(p if os.path.exists(p) else src, errors='replace').read()
        for m in re.finditer(r'(?m)^(?:extern\s+)?[A-Za-z_][\w \t\*]*?\b([A-Za-z_]\w*)\s*\(([^;{()]*),\s*\.\.\.\s*\)\s*;', text):
            out[m.group(1)] = m.group(2).count(',') + 1
    return out


def exclude_changed():
    """the names whose place on the list changed since the last build (build/native/excluded.txt keeps the last list),
    and the callers whose line in port/call-args.txt or port/call-fixes.txt did (the stamp beside it)"""
    arm = os.environ.get('PORT_ARM') == '1'
    stamp = os.path.join(_ROOT, 'build', 'native', 'excluded-arm.txt' if arm else 'excluded.txt')
    last = set(open(stamp).read().split()) if os.path.exists(stamp) else set()
    os.makedirs(os.path.dirname(stamp), exist_ok=True)
    open(stamp, 'w').write('\n'.join(sorted(EXCLUDED)) + '\n')
    lines = set()
    for f in ('call-args.txt', 'call-fixes.txt'):
        p = os.path.join(_ROOT, 'port', f)
        if os.path.exists(p):
            lines |= {' '.join(l.split('#', 1)[0].split()) for l in open(p) if l.split('#', 1)[0].split()}
    stamp2 = os.path.join(_ROOT, 'build', 'native', 'call-args-arm.stamp' if arm else 'call-args.stamp')
    last2 = set(open(stamp2).read().split('\n')) - {''} if os.path.exists(stamp2) else set()
    open(stamp2, 'w').write('\n'.join(sorted(lines)) + '\n')
    return (EXCLUDED ^ last) | {l.split()[0] for l in lines ^ last2}


EXCLUDE_CHANGED = exclude_changed()


def exclude_ir(ir):
    """the excluded functions' definitions made weak in a file's IR (before the optimizer: a weak definition is never
    inlined or reasoned from)"""
    if not EXCLUDED:
        return ir
    def weak(m):
        return m.group(0) if m.group(2) not in EXCLUDED or 'internal' in m.group(1) or 'weak' in m.group(1) else \
            'define weak %s@%s(' % (m.group(1), m.group(2))
    return re.sub(r'(?m)^define ([^@\n]*)@([\w.$]+)\(', weak, ir)


# the host C library's functions a call from interpreted code may be made to as it is (what the game's own function of
# the name does, with the SH-4's argument registers); any other (the ones that take an argument list) is interpreted
SAFE_LIBC = {'memcpy', 'memset', 'memmove', 'memcmp', 'strlen', 'strcpy', 'strncpy', 'strcmp', 'strncmp', 'strcat', 'strchr',
             'strrchr', 'abs', 'labs'}


def game_sources(only):
    """the C in src/ (one folder): the game's and the libraries'. A definition at an address sdk.txt gives to a library goes
    weak, so the port's host code for that function overrides it"""
    d = os.environ['PORT_SRC']
    return sorted(os.path.join(d, f) for f in os.listdir(d) if f.endswith('.c') and (not only or re.search(only, f)))


def lib_ranges():
    """sdk.txt's library ranges and single functions: [(start, end)]"""
    out = []
    for line in open(os.path.join(ROOT, 'sdk.txt')):
        p = line.split()
        if len(p) >= 3 and p[0] == 'range':
            out.append((int(p[1], 16), int(p[2], 16)))
        elif len(p) >= 2 and p[0] == 'func':
            out.append((int(p[1], 16), int(p[1], 16) + 1))
    return out


# host bodies for the game's SHC inline assembly (#pragma inline_asm), by function name. The rest of the source compiles as is.
ASM_BODIES = {
    'ia_getsr': 'return port_sr;', 'get_sr': 'return port_sr;',
    'ia_setsr': 'port_sr = v;', 'set_sr': 'port_sr = v;',
    'getfr15': 'return port_fr15;',             # the caller's leftover fr15, truncated: see port/README.md
    'mvn208': '__builtin_memcpy(d, s, 208);',
    'masksr': 'port_sr = (port_sr | 0xF0) ^ 0x10;', 'unmasksr': 'port_sr &= ~0xF0;',
    'setgbr': '(void)v;', 'iaOcbp': '(void)p;', 'iaOcbi': '(void)p;', 'iaOcbwb': '(void)p;', 'trapa48': '', 'trapa65': '',
}
ASM_PROLOGUE = 'extern int port_sr, port_fr15;\nvoid port_asm_unimplemented(const char *);\n'


# Crazy Taxi's C reaches the boot ROM vectors (0x8C0000B0) and some hardware registers by literal address: x86-64 encodes an
# absolute address above 2 GB as a sign-extended 32-bit displacement (0xFFFFFFFF8C0000B0), which faults. Each such literal inside a
# function body goes through port_k() (runtime/prelude.h), which keeps it in a register, zero-extended.
HIGH = re.compile(r'(?<![\w.])(0[xX][89a-fA-F][0-9a-fA-F]{7})(?![\w.])')


def high_literals(t):
    if ARM:
        return t                # 32-bit ARM: a literal is not sign-extended
    """an absolute address above 2 GB (0x8C..., 0xFF...) written as a literal: x86-64 encodes it as a sign-extended 32-bit
    displacement, which reaches 0xFFFFFFFF8.......  Inside a function's body each such literal goes through port_k(), which
    keeps it in a register, zero-extended. Outside one (a data table) it stays: an initializer must be a constant; a macro's
    body is wrapped, since it is used inside functions. A
    hardware register's address stays a constant too: mmio_calls() needs it in the IR. `case` labels are left alone"""
    from sdk_place import definitions
    inside = [False] * (t.count('\n') + 1)
    for name, start, end in definitions(t):
        for k in range(t.count('\n', 0, start), t.count('\n', 0, end) + 1):
            if k < len(inside):
                inside[k] = True
    out = []
    for k, line in enumerate(t.split('\n')):
        macro = re.match(r'\s*#\s*define\b', line)          # a macro's body ends up inside the functions that use it
        if macro or (inside[k] and line[:1] in (' ', '\t') and not re.match(r'\s*case\b', line) and not re.match(r'\s*#', line)):
            line = HIGH.sub(lambda m: m.group(0) if is_mmio(int(m.group(1), 16)) else 'port_k(%s)' % m.group(1), line)
        out.append(line)
    return '\n'.join(out)


import threading  # noqa: E402
_CALL_ARGS, _PROTOS, _CALL_LOCK = None, None, threading.Lock()
_DEF = re.compile(r'^(?:static\s+)?[A-Za-z_][\w\s\*]*?\b([A-Za-z_]\w*)\s*\(([^;{]*)\)\s*$')


def call_args_text(t):
    """port/call-args.txt (tools/10-port/call_args.py --write): arguments the generated C leaves out of a call although
    the original passes them, the caller's own argument or a constant. Each such call in the caller gets them, after a
    mark that tells them from the C's own (call_conv.py counts those), and the file gets the callee's own prototype.
    port/call-fixes.txt: the same by hand, a whole argument list read from the original's code"""
    global _CALL_ARGS, _PROTOS
    with _CALL_LOCK:                                     # (the files are compiled by several threads)
        _call_args_read()
    if not _CALL_ARGS or not any(re.search(r'\b%s\b' % re.escape(c), t) for c in _CALL_ARGS):
        return t
    return _call_args_apply(t)


def _call_args_read():
    global _CALL_ARGS, _PROTOS
    if _CALL_ARGS is None:
        args = {}
        for path, whole in ((os.path.join(_ROOT, 'port', 'call-args.txt'), False), (os.path.join(_ROOT, 'port', 'call-fixes.txt'), True)):
            if os.path.exists(path):
                for line in open(path):
                    line = line.split('#', 1)[0]
                    p = line.split()
                    if whole and len(p) >= 5 and p[3] == '=':        # a hand-written argument list in the C's place
                        args.setdefault(p[0], {})[p[1]] = (int(p[2]), line.split('=', 1)[1].strip())
                    elif not whole and len(p) >= 4:
                        args.setdefault(p[0], {})[p[1]] = (int(p[2]), p[3:])
        protos = {}                                      # every function's own prototype, from its definition
        d = os.environ['PORT_SRC']
        for f in sorted(os.listdir(d)) if args else []:
            if f.endswith('.c'):
                ls = open(os.path.join(d, f), errors='replace').read().split('\n')
                for i, line in enumerate(ls[:-1]):
                    m = _DEF.match(line)
                    if m and ls[i + 1].startswith('{'):
                        protos.setdefault(m.group(1), line.strip())
        _PROTOS, _CALL_ARGS = protos, args


def _cast_of(callee, text):
    """the callee's own type as a cast, from its definition's line (`int f(int a4, float f4)`): `(int (*)(int, float))`;
    None where a parameter is no plain `type name`. The result's type is the one the calling file declares the callee
    with, where it has a declaration (a file may use the value of a function whose definition returns none)"""
    m = re.match(r'^(?:static\s+)?([A-Za-z_][\w\s\*]*?)\b%s\s*\(([^;{]*)\)\s*$' % re.escape(callee), _PROTOS.get(callee, ''))
    if not m:
        return None
    types = []
    p = m.group(2).strip()
    for a in ([] if p in ('', 'void') else p.split(',')):
        k = re.match(r'^\s*([A-Za-z_][\w\s\*]*?)\s*\b[A-Za-z_]\w*\s*$', a)
        if not k:
            return None
        types.append(k.group(1).strip())
    d = re.search(r'(?m)^(?:extern\s+)?([A-Za-z_][\w \t\*]*?)\b%s\s*\([^;{]*\)\s*;' % re.escape(callee), text)
    return '(%s (*)(%s))' % ((d.group(1) if d else m.group(1)).strip(), ', '.join(types) or 'void')


def _call_args_apply(t):
    """the calls of port/call-args.txt and port/call-fixes.txt in a file's text: each is made through the callee's own
    type, `((int (*)(int, int))callee)(the C's arguments /*call-args*/, the added ones)`, so that the file's own
    declaration of the callee, which other calls in the file go by, stays as it is"""
    lines, cur = t.split('\n'), None
    for i, line in enumerate(lines):
        m = _DEF.match(line)
        if m and i + 1 < len(lines) and lines[i + 1].startswith('{'):
            cur = m.group(1)
            continue
        if line.startswith('}'):
            cur = None
        if cur not in _CALL_ARGS:
            continue
        for callee, (n, add) in _CALL_ARGS[cur].items():
            cast = _cast_of(callee, t)
            if cast is None:
                sys.exit('port/call-args.txt: no plain prototype of %s to call it by (from %s)' % (callee, cur))
            pos = 0
            while True:
                m = re.compile(r'(?<![\w)])%s\s*\(' % re.escape(callee)).search(line, pos)
                if not m:
                    break
                j, depth = m.end(), 1
                while j < len(line) and depth:
                    depth += line[j] == '('
                    depth -= line[j] == ')'
                    j += 1
                if depth:
                    break
                inner = line[m.end():j - 1]
                k, d2, any_ = 0, 0, False
                for ch in inner:
                    d2 += ch in '(['
                    d2 -= ch in ')]'
                    k += ch == ',' and d2 == 0
                    any_ = any_ or not ch.isspace()
                if (k + 1 if any_ else 0) == n:
                    new = ('/*call-args=%d*/ %s' % (n, add) if isinstance(add, str) else
                           inner + ' /*call-args*/' + (', ' if any_ else ' ') + ', '.join(add))
                    head = '(%s%s)(' % (cast, callee)
                    line = line[:m.start()] + head + new + line[j - 1:]
                    j = m.start() + len(head) + len(new) + 1
                pos = j
        lines[i] = line
    return '\n'.join(lines)


def native_text(src):
    t = _native_text(src)
    if t is None:
        t = open(src, errors='replace').read()
    return high_literals(ext_text(t))


EXT_BLOCK = re.compile(r'(?m)^([ \t]*)_builtin_st_ext\(\(float \(\*\)\[4\]\)(u\d+)\);\n((?:\1\2\[\d+\] = [^;\n]*;\n)+)'
                       r'\1_builtin_ld_ext\(\(float \(\*\)\[4\]\)\2\);\n')
EXT_CALL = re.compile(r'\b(?!(?:float|int|unsigned|short|char|signed|long|double)\b)[A-Za-z_]\w*\s*\(')


def ext_text(t):
    """Pinedra (local, 2026-12-12): the generated C's change of a few elements of the back float bank, XMTRX
    (`_builtin_st_ext(u); u[k] = e; ... _builtin_ld_ext(u);`, the generator's form of the library's FMOVs into XF
    registers), as pnd_xm_put(k, e) for each element (prelude.h): on the ARM a store into the bank, where the 64-byte
    copy out and back (volatile, as every access here) was 32 word accesses and the array's own, eight times in
    nlUnitMatrix. Only where nothing else in the function names the array, each e names neither it nor a function (a
    call could read the bank, which the original changes only at the end), and so the bank ends the same. On x86
    pnd_xm_put copies out and back for each element, so the x86 build checks the rewrite's conditions"""
    if '_builtin_ld_ext' not in t:
        return t
    bodies = [(m.start(), m.end()) for m in re.finditer(r'(?ms)^\{\n.*?^\}\n', t)]
    out, at = [], 0
    for m in EXT_BLOCK.finditer(t):
        ind, name, lines = m.group(1), m.group(2), m.group(3)
        body = next(((s0, e0) for s0, e0 in bodies if s0 <= m.start() and m.end() <= e0), None)
        if body is None:
            continue
        word = re.compile(r'\b%s\b' % name)
        rest = t[body[0]:m.start()] + t[m.end():body[1]]
        rest = re.sub(r'(?m)^[ \t]*(?:register )?float %s\[16\];\n' % name, '', rest, count=1)
        if word.search(rest):
            continue
        puts = []
        for l in lines.splitlines():
            k, e = re.match(r'[ \t]*%s\[(\d+)\] = (.*);$' % name, l).groups()
            if word.search(e) or EXT_CALL.search(e) or int(k) > 15:
                break
            puts.append('%spnd_xm_put(%s, %s);\n' % (ind, k, e))
        else:
            out.append(t[at:m.start()] + ''.join(puts))
            at = m.end()
    return ''.join(out) + t[at:] if out else t


def _native_text(src):
    """the source as the native build compiles it: calls rewritten to their callees' SH-4 argument locations
    (sh4abi.py), inline assembly bodies replaced by ASM_BODIES; None if unchanged"""
    t0 = open(src, errors='replace').read()
    t = sh4abi.forward_text(t0, os.path.basename(src)) or t0
    t = sh4abi.abi_text(t, os.path.basename(src)) or t
    t = sh4abi.frame_text(t, os.path.basename(src)) or t
    t = sh4abi.cast_text(t) or t
    t = sh4abi.float_ret_text(t) or t
    # the structures of words: prelude.h's, one type for every file
    t = re.sub(r'(?m)^typedef struct \{ int w\[(\d+)\]; \} Stk\1;$', '', t)
    if re.search(r'(?m)^typedef struct \{ int w; \} Stk1;$', t):   # a hand-written one-word form
        t = re.sub(r'(?m)^typedef struct \{ int w; \} Stk1;$', '', t)
        t = re.sub(r'\b(s\d+)\.w = ', r'\1.w[0] = ', t)
    t = call_args_text(t)
    # a type a generated file names only in a cast of a carried function's (Vec3 of the camera's files): given here
    if re.search(r'\bVec3\b', t) and not re.search(r'typedef\s+struct\s*\w*\s*\{[^}]*\}\s*Vec3\s*;|typedef[^;{]*\bVec3\s*;', t):
        t = 'typedef struct { float x, y, z; } Vec3;\n' + t
    if '#pragma inline_asm' not in t:
        return t if t is not t0 else None
    # inline assembly with no host body (the library's renderer kernels and hardware access, which the port replaces at the
    # API): it reports itself when reached. The function is found by its name wherever it is in the file: Crazy Taxi's generated
    # files put the pragma at the top and the definition below the structure declarations
    for name in dict.fromkeys(re.findall(r'#pragma inline_asm\((\w+)\)', t)):
        host = ASM_BODIES.get(name, 'port_asm_unimplemented("%s");' % name)
        t = re.sub(r'(?m)^((?:static\s+)?[A-Za-z_][^\n{;]*\b%s\s*\([^)]*\))\s*\{.*?\n\}' % name,
                   lambda m: '%s\n{ %s }' % (m.group(1).strip(), host), t, count=1, flags=re.S)
    return ASM_PROLOGUE + t


def is_mmio(a):
    """a console address whose register needs the port's model of the hardware (port/runtime/hw.c): the system bus block
    (interrupt status, DMA, Maple, G2) and the PowerVR's registers in any mirror, the SH-4's timers and DMA controller,
    the AICA's clock, and the sound driver's ready word in sound RAM (0x0080005C: the NAOMI library's nlsndInit reads it
    in a counted loop after it starts the sound CPU; hw.c answers once that CPU has had its time)"""
    a &= 0xFFFFFFFF
    if a >> 24 == 0xFF:
        return a >> 16 in (0xFFD8, 0xFFA0)
    if a >> 29 == 7:                                  # the store queues (0xE0000000..) and other P4 areas
        return False
    p = a & 0x1FFFFFFF
    # (0x00702C00: the sound CPU's reset line, which hw.c hands to aica.c at once; the interpreter's list, sh4.c mmio, has it too)
    return 0x005F6800 <= p < 0x005F9000 or 0x00710000 <= p < 0x00710010 or p == 0x0080005C or p == 0x00702C00


MMIO_T = {'i8': '8', 'i16': '16', 'i32': '32', 'float': 'f'}


# Pinedra (local, 2026-12-12): every load and store volatile, except those whose address is provably in the function's
# own frame: the generated C keeps the original's stack slots in a local array (`int stk[31]`, reached as
# `*(int *)((int)stk + 8)`), and no interrupt and no other thread reads a function's frame; its address, where it is
# passed on, escapes as before (the optimizer then keeps the accesses around the call). Followed back from the access:
# getelementptr, ptrtoint, add, sub and or with a literal, inttoptr, to an alloca of the same function. PND_VOLATILE_ALL=1:
# every access volatile, as before
_V_DEF = re.compile(r'^\s+(%[\w.]+) = (.*)$')
_V_GEP = re.compile(r'getelementptr (?:inbounds )?[^,]+, ptr (%[\w.]+)(?:,|$)')
_V_P2I = re.compile(r'ptrtoint ptr (%[\w.]+) to i\d+')
_V_I2P = re.compile(r'inttoptr i\d+ (%[\w.]+) to ptr')
_V_ARITH = re.compile(r'(?:add|sub|or)(?: nuw| nsw| disjoint)* i\d+ (%[\w.]+), -?\d+(?:,|$)|(?:add|or)(?: nuw| nsw| disjoint)* i\d+ -?\d+, (%[\w.]+)(?:,|$)')
_V_LOAD = re.compile(r'= load (?!volatile)[^,]+, ptr (%[\w.]+)')
_V_STORE = re.compile(r'^(\s+)store (?!volatile)(.*), ptr (%[\w.]+)(, align \d+)?')


def make_volatile(ir):
    if os.environ.get('PND_VOLATILE_ALL') == '1':
        ir = re.sub(r'= load (?!volatile)', '= load volatile ', ir)
        return re.sub(r'(?m)^(\s+)store (?!volatile)', r'\1store volatile ', ir)
    out, frame = [], set()
    for line in ir.split('\n'):
        if line.startswith('define '):
            frame = set()
        m = _V_DEF.match(line)
        if m:
            name, rhs = m.group(1), m.group(2)
            if rhs.startswith('alloca '):
                frame.add(name)
            else:
                for rx in (_V_GEP, _V_P2I, _V_I2P):
                    k = rx.match(rhs) if rx is not _V_GEP else rx.search(rhs) if rhs.startswith('getelementptr') else None
                    if k and k.group(1) in frame:
                        frame.add(name)
                        break
                else:
                    k = _V_ARITH.match(rhs)
                    if k and (k.group(1) or k.group(2)) in frame:
                        frame.add(name)
        lm = _V_LOAD.search(line)
        if lm and ' = load ' in line:
            if lm.group(1) not in frame:
                line = line.replace('= load ', '= load volatile ', 1)
        else:
            sm = _V_STORE.match(line)
            if sm and sm.group(3) not in frame:
                line = sm.group(1) + 'store volatile ' + line[len(sm.group(1)) + len('store '):]
        out.append(line)
    return '\n'.join(out)


def mmio_calls(ir):
    """the IR with each load and store at a constant hardware register address turned into a call to port_mmio_r* /
    port_mmio_w* (hw.c): those registers act (write 1 to clear, counters that run, DMA that starts on a write), plain
    memory would not"""
    used = set()

    def gep(m):                                       # ((struct oC_uint *)0xFFA00020)->v: the IR keeps it as base + offset in one constant
        addr = (int(m.group(2)) + int(m.group(1), 16)) & 0xFFFFFFFF
        if not is_mmio(addr):
            return m.group(0)
        return 'inttoptr (i32 %d to ptr)' % (addr - (1 << 32) if addr >> 31 else addr)

    ir = re.sub(r'getelementptr inbounds \(%struct\.o([0-9A-Fa-f]+)_\w+, ptr inttoptr \(i32 (-?\d+) to ptr\), i32 0, i32 1\)', gep, ir)

    def hi(text, addr):
        """Pinedra (local, 2026-12-12): on the 32-bit ARM build an address of the store queues or of the SH-4's registers
        that is loaded from or stored to (not one passed on as a value: interpreted code reading it back expects the
        console's) becomes its window's (port.h port_hi), as on_fault (runner.c) would make it at the access: there it
        was a fault a time, 70 to 80 a frame in nlSprPut's writes of QACR0 and QACR1"""
        a = addr & 0xFFFFFFFF
        if not ARM or not (0xE0000000 <= a < 0xE4000000 or a >= 0xFF000000):
            return text
        w = a - 0xE0000000 + 0x70000000 if a < 0xE4000000 else a - 0xFF000000 + 0x74000000
        return text.replace('inttoptr (i32 %d to ptr)' % addr, 'inttoptr (i32 %d to ptr)' % w)

    def load(m):
        ty, addr = m.group(2), int(m.group(3))
        if ty not in MMIO_T or not is_mmio(addr):
            return hi(m.group(0), addr)
        used.add(('r', ty))
        return '%s = call %s @port_mmio_r%s(i32 %d)' % (m.group(1), ty, MMIO_T[ty], addr)

    def store(m):
        ty, val, addr = m.group(2), m.group(3), int(m.group(4))
        if ty not in MMIO_T or not is_mmio(addr):
            return hi(m.group(0), addr)
        used.add(('w', ty))
        return '%scall void @port_mmio_w%s(i32 %d, %s %s)' % (m.group(1), MMIO_T[ty], addr, ty, val)

    ir = re.sub(r'(%[\w.]+) = load (?:volatile )?(\w+), ptr inttoptr \(i32 (-?\d+) to ptr\)(?:, align \d+)?', load, ir)
    ir = re.sub(r'(?m)^(\s+)store (?:volatile )?(\w+) ([^,]+), ptr inttoptr \(i32 (-?\d+) to ptr\)(?:, align \d+)?', store, ir)
    for kind, ty in sorted(used):
        name = '@port_mmio_%s%s(' % (kind, MMIO_T[ty])
        if re.search(r'(?m)^declare [^\n]*' + re.escape(name), ir):     # the pass runs twice over a module (compile_one)
            continue
        if kind == 'r':
            ir += '\ndeclare %s @port_mmio_r%s(i32)\n' % (ty, MMIO_T[ty])
        else:
            ir += '\ndeclare void @port_mmio_w%s(i32, %s)\n' % (MMIO_T[ty], ty)
    return ir


def split_args(s):
    """an IR argument list split at its top-level commas"""
    out, depth, cur = [], 0, ''
    for ch in s:
        if ch in '([{<':
            depth += 1
        elif ch in ')]}>':
            depth -= 1
        if ch == ',' and depth == 0:
            out.append(cur.strip())
            cur = ''
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def kr_float_calls(ir):
    """the IR with floats passed as floats to functions declared without parameters (K&R `extern int f();`). C promotes
    such an argument to double; SHC with -fpu=single has double = float, so on the console the callee gets the float in
    its float register, and the game's C was written for that. A real variadic function (a fixed parameter, then ...)
    keeps C's promotion."""
    kr = set(re.findall(r'(?m)^declare [^@\n]*@([\w.$]+)\(\.\.\.\)', ir))
    if not kr:
        return ir
    widened = dict(re.findall(r'(%[\w.]+) = fpext float (%[\w.]+|[-+0-9.e]+|0x[0-9A-Fa-f]+) to double', ir))
    call = re.compile(r'call (\w+) \(([^()]*)\.\.\.\) @([\w.$]+)\((.*)\)')

    def fix(m):
        ret, name, args = m.group(1), m.group(3), m.group(4)
        if name not in kr:
            return m.group(0)
        out, types = [], split_args(m.group(2))
        for i, a in enumerate(split_args(args)):
            mm = re.match(r'double (noundef )?(\S+)$', a)
            if mm:
                v = mm.group(2)
                if v in widened:
                    v = widened[v]
                elif not re.match(r'^[-+0-9.e]+$|^0x', v):
                    return m.group(0)       # a double that was no float: leave the call as it is
                a = 'float %s%s' % (mm.group(1) or '', v)
                if i < len(types):
                    types[i] = 'float'
            out.append(a)
        return 'call %s (%s...) @%s(%s)' % (ret, ''.join(x + ', ' for x in types), name, ', '.join(out))

    return '\n'.join(call.sub(fix, line) if '...) @' in line else line for line in ir.split('\n'))


# Pinedra (local): a call through a pointer (an event's function, a callback, a table's entry) holds a console address,
# which nothing maps: it faulted, and runner.c's handler sent it to the function's C (about 900 a frame in Crazy Taxi's
# drive, 4 us each on the MiSTer's ARM). Each such call now asks port_icall (port/runtime/pnd_speed.c) first: the same
# table, the same function; an address without one is given back and still faults as before
_ICALL = re.compile(r'^(\s+(?:%[\w.]+ = )?(?:tail |musttail |notail )?call [^\n]*?)(%[\w.]+|inttoptr \(i32 -?\d+ to ptr\))\((.*)$')


def icall_resolve(ir):
    out, n = [], 0
    for line in ir.split('\n'):
        m = _ICALL.match(line)
        if m and '@llvm.' not in m.group(1) and ' asm ' not in m.group(1):
            dbg = re.search(r', (!dbg ![0-9]+)', line)
            indent = re.match(r'\s*', line).group(0)
            out.append('%s%%pndi.%d = call ptr @port_icall(ptr %s)%s' % (indent, n, m.group(2), ', ' + dbg.group(1) if dbg else ''))
            line = m.group(1) + '%%pndi.%d(' % n + m.group(3)
            n += 1
        out.append(line)
    ir = '\n'.join(out)
    if n and 'declare ptr @port_icall(ptr)' not in ir:
        ir += '\ndeclare ptr @port_icall(ptr)\n'
    return ir


def obj_of(src):
    return os.path.join(OBJ, os.path.splitext(os.path.basename(src))[0] + '.o')


KEEP_OBJECTS = False        # --keep-objects


def needs_compile(obj_time, input_times, tool_times, keep_objects):
    """whether a file is compiled again: it has no object, or its source or the prelude is newer than the object, or the
    build's own scripts are (a change to them may change what any file compiles to). --keep-objects leaves that last one
    out: for a script change that alters only a few files, whose objects you remove or build first with --only"""
    if obj_time is None:
        return True
    return obj_time <= max(list(input_times) + ([] if keep_objects else list(tool_times)))


def compile_one(src):
    o = obj_of(src)
    # a file with a function whose place on the exclusion list changed since the last build is compiled again
    changed = EXCLUDE_CHANGED and re.search(r'\b(?:%s)\s*\(' % '|'.join(map(re.escape, EXCLUDE_CHANGED)), open(src, errors='replace').read())
    if not changed and not needs_compile(os.path.getmtime(o) if os.path.exists(o) else None, [os.path.getmtime(src), os.path.getmtime(PRELUDE)],
                                         [os.path.getmtime(__file__), os.path.getmtime(sh4abi.__file__)], KEEP_OBJECTS):
        return src, 0, ''
    text = native_text(src)
    if text is not None:
        src = os.path.join(OUT, 'src', os.path.basename(src))
        os.makedirs(os.path.dirname(src), exist_ok=True)
        open(src, 'w').write(text)
    # through LLVM IR, so that the game's memory behaves as on the console:
    #  - every load and store left after the locals become registers is volatile: the game spins on words its interrupts
    #    change and expects each access it wrote to happen, in order (SHC does no more than that); this also keeps clang
    #    from merging stores into wide moves
    #  - every alignment the code claims above 4 is capped there: the console's data guarantees no more (a global array
    #    sits wherever the image put it), where the x86-64 ABI would give large arrays 16
    base = o[:-2]
    # an SDK source unit: its headers, and machine.h's compiler side (clang says it is GCC, which picks SH-4 assembly there)
    extra = ['-U__GNUC__'] + ['-I' + d for d in SDK_INC[os.path.basename(src)]] if os.path.basename(src) in SDK_INC else []
    r = subprocess.run(GAME_CC + GAME_FLAGS + extra + ['-O0', '-Xclang', '-disable-O0-optnone', '-S', '-emit-llvm', src, '-o', base + '.0.ll'],
                       capture_output=True, text=True)
    if r.returncode == 0:
        r = subprocess.run(['opt', '-passes=sroa,mem2reg', '-S', base + '.0.ll', '-o', base + '.1.ll'], capture_output=True, text=True)
    if r.returncode == 0:
        ir = kr_float_calls(mmio_calls(exclude_ir(open(base + '.1.ll').read())))
        ir = make_volatile(ir)
        ir = re.sub(r'(call void @llvm\.mem(?:cpy|move|set)[^\n]*), i1 false\)', r'\1, i1 true)', ir)
        ir = re.sub(r'\balign (8|16|32|64)\b', 'align 4', ir)
        open(base + '.2.ll', 'w').write(ir)
        # a register reached through a variable (`R9 = (0xA05F8060); ... *(unsigned int *)((R9 + 0x0)) = R3;`, the original's
        # register held in a register) is a constant address only once the optimizer has folded it: the accesses are looked
        # at again after it. Left as a store, x86-64 encodes the address as a sign-extended displacement and the game faults
        r = subprocess.run(['opt', '-passes=default<O1>', '-S', base + '.2.ll', '-o', base + '.3.ll'], capture_output=True, text=True)
    if r.returncode == 0:
        ir4 = mmio_calls(open(base + '.3.ll').read())
        open(base + '.4.ll', 'w').write(icall_resolve(arm_remap(ir4) if ARM else ir4))
        r = subprocess.run(GAME_CC + ['-O1', '-g', '-w', '-fno-pic', '-c', base + '.4.ll', '-o', o + '.x32'], capture_output=True, text=True)
    for ext in (() if os.environ.get('KEEP_LL') else ('.0.ll', '.1.ll', '.2.ll', '.3.ll', '.4.ll')):
        if os.path.exists(base + ext):
            os.unlink(base + ext)
    if r.returncode == 0:
        c = subprocess.run(['cp', o + '.x32', o] if ARM else ['objcopy', '-O', 'elf64-x86-64', o + '.x32', o],
                           capture_output=True, text=True)
        os.unlink(o + '.x32')
        return src, c.returncode, r.stderr + c.stderr
    return src, r.returncode, r.stderr


SQ_WIN, P4_WIN = 0x70000000, 0x74000000


def arm_high(a):
    """a console address the 3 GB split cannot map, moved to its window; None for any other"""
    a &= 0xFFFFFFFF
    if 0xE0000000 <= a < 0xE4000000:
        return a - 0xE0000000 + SQ_WIN
    if a >= 0xFF000000:
        return a - 0xFF000000 + P4_WIN
    return None


def reg_or_sq(v):
    """a literal that is a store-queue or SH-4 register address, not a small negative offset (0xFFFFFFFC is -4): the
    registers end at 0xFFEFFFFF"""
    a = v & 0xFFFFFFFF
    return 0xE0000000 <= a < 0xE4000000 or 0xFF000000 <= a < 0xFFF00000


def arm_remap(ir):
    """32-bit ARM: the store queues' and the SH-4 registers' addresses moved to windows below 3 GB, only where the value is
    an address: constant pointers (inttoptr of a literal); a value that becomes a pointer, followed back through or, add,
    sub, select and phi, where an or's, select's or phi's high literal moves and an add's or sub's only when its other
    operand is provably small (a byte, a halfword, a masked value: `*(short *)(0xFFD00004 + t1)`, `(a & 0x03FFFFE0) +
    0xE0000000`); a store-queue literal or'd or added to a small value wherever it goes (`(a & 0x3FFFFFF) |
    0xE0000000` passed on as an int); and a store-queue base (0xE0000000-0xE0000FFF) passed to a call. Never an add of
    0xE0000000 to a full value: that is -0x20000000 (`(c << 24) - (32 << 24)`, an uncached address made cached)"""
    def ptr(m):
        n = arm_high(int(m.group(1)))
        if n is None:
            return m.group(0)
        return 'inttoptr (i32 %d to ptr)' % (n - (1 << 32) if n >> 31 else n)
    ir = re.sub(r'inttoptr \(i32 (-?\d+) to ptr\)', ptr, ir)
    out = []
    lit = re.compile(r'(?<![\w.%@#!-])(-53687\d{4})(?![\w.])')
    # a call's argument only (kmiMemCopy4(0xE0000000, ...)): a stored, or'd or chosen 0xE0000000 is as often the tile
    # accelerator's vertex control word (data), and one that becomes a pointer is found below
    value_use = re.compile(r'\s+(call |tail call |musttail call |%[\w.]+ = (call|tail call) )(?!.*@llvm\.)')
    for line in ir.split('\n'):
        if not line.startswith('!') and value_use.match(line):
            def sq(m):
                a = int(m.group(1)) & 0xFFFFFFFF
                return str(a - 0xE0000000 + SQ_WIN) if 0xE0000000 <= a < 0xE0001000 else m.group(1)
            line = lit.sub(sq, line)
        out.append(line)
    lines = out
    # value names are a function's own: (function, name) -> line
    defs, fid, fn_of = {}, 0, []
    for k, line in enumerate(lines):
        if line.startswith('define '):
            fid += 1
        fn_of.append(fid)
        m = re.match(r'\s+(%[\w.]+) = ', line)
        if m:
            defs[(fid, m.group(1))] = k
    num = re.compile(r'(?<![\w.%@#!-])(-?\d+)(?![\w.])')

    def const_small(t):
        try:
            v = int(t)
        except ValueError:
            return False
        return -0x04000000 < v < 0x04000000

    def operands(rest):
        body = re.sub(r'^\w+(?: nuw| nsw| exact| disjoint)* i32 ', '', rest.split(', !')[0])
        return [o.strip() for o in body.split(',')]

    def small(name, f, depth=0):
        if const_small(name):
            return True
        k = defs.get((f, name))
        if k is None or depth > 4:
            return False
        rest = lines[k].partition(' = ')[2]
        if re.match(r'(sext|zext) i(1|8|16) ', rest) or re.match(r'load (volatile )?i(8|16), ', rest):
            return True
        m = re.match(r'and i32 (%[\w.]+|-?\d+), (%[\w.]+|-?\d+)', rest)
        if m:
            return any(const_small(x) and int(x) >= 0 for x in m.groups())
        m = re.match(r'lshr (?:exact )?i32 %[\w.]+, (\d+)', rest)
        if m:
            return int(m.group(1)) >= 6
        m = re.match(r'shl (?:nuw |nsw )*i32 (%[\w.]+), (\d+)', rest)
        if m:
            return int(m.group(2)) <= 8 and small(m.group(1), f, depth + 1)
        if re.match(r'(add|or|sub)\b', rest):
            return all(small(o, f, depth + 1) for o in operands(rest))
        return False

    def fix(name, f, depth, seen):
        k = defs.get((f, name))
        if k is None or depth > 4 or k in seen:
            return
        seen.add(k)
        head, _, rest = lines[k].partition(' = ')
        op = re.match(r'(\w+)', rest).group(1)
        if op not in ('add', 'or', 'sub', 'select', 'phi'):
            return
        ops = operands(rest) if op in ('add', 'or', 'sub') else []

        def sub(m):
            v = int(m.group(1))
            n = arm_high(v)
            if n is None or not reg_or_sq(v):
                return m.group(0)
            if op in ('add', 'sub') and not all(small(o, f) for o in ops if o != m.group(1)):
                return m.group(0)
            return str(n - (1 << 32) if n >> 31 else n)
        lines[k] = head + ' = ' + num.sub(sub, rest)
        for o in re.findall(r'%[\w.]+', rest):
            fix(o, f, depth + 1, seen)
    # the store queues' address idiom, whatever the value is used for: a high literal or'd or added to a small value. Only the
    # store queues' range: 0xFF000000 | a byte is an opaque colour
    for k, line in enumerate(lines):
        m = re.match(r'(\s+%[\w.]+ = )((?:or|add)(?: nuw| nsw| disjoint)* i32 )(%[\w.]+|-?\d+), (%[\w.]+|-?\d+)(.*)$', line)
        if not m:
            continue
        a, b = m.group(3), m.group(4)
        for lit_, other in ((a, b), (b, a)):
            if re.fullmatch(r'-?\d+', lit_) and 0xE0000000 <= int(lit_) & 0xFFFFFFFF < 0xE4000000 and small(other, fn_of[k]):
                n = arm_high(int(lit_))
                n = str(n - (1 << 32) if n >> 31 else n)
                lines[k] = m.group(1) + m.group(2) + (n if lit_ is a else a) + ', ' + (n if lit_ is b else b) + m.group(5)
                break
    for k, line in enumerate(list(lines)):
        for m in re.finditer(r'inttoptr i32 (%[\w.]+) to ptr', line):
            fix(m.group(1), fn_of[k], 0, set())
    # a byte offset from a pointer made of a small value (getelementptr i8, ptr %p, i32 -3145724, %p = inttoptr of a byte)
    ptr_of = {}
    for k, line in enumerate(lines):
        m = re.match(r'\s+(%[\w.]+) = inttoptr i32 (%[\w.]+) to ptr', line)
        if m:
            ptr_of[(fn_of[k], m.group(1))] = m.group(2)
    for k, line in enumerate(lines):
        f = fn_of[k]

        def gep(m):
            v = int(m.group(3))
            n = arm_high(v)
            if n is None or not reg_or_sq(v) or not ((f, m.group(2)) in ptr_of and small(ptr_of[(f, m.group(2))], f)):
                return m.group(0)
            return m.group(1) + str(n - (1 << 32) if n >> 31 else n)
        lines[k] = re.sub(r'(getelementptr (?:inbounds )?i8, ptr (%[\w.]+), i32 )(-?\d+)', gep, line)
    return '\n'.join(lines)


def nm(path):
    r = subprocess.run([NM, path], capture_output=True, text=True)
    defined, undefined = set(), set()
    for line in r.stdout.splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] == 'U':
            undefined.add(parts[1])
        elif len(parts) == 3 and parts[1] in 'TDBCRVWtdbr' and parts[1].isupper():
            defined.add(parts[2])
    return defined, undefined


def gen_alias(obj, name):
    """Pinedra (local, 2026-12-12): port_gen_<name>, a global function symbol at name's definition in obj (its section
    and offset), added once: the game's C of a function the runtime takes over, kept callable beside it"""
    r = subprocess.run([NM, '-f', 'sysv', '--defined-only', obj], capture_output=True, text=True)
    at = None
    for line in r.stdout.splitlines():
        p = [x.strip() for x in line.split('|')]
        if len(p) < 7:
            continue
        if p[0] == 'port_gen_' + name:
            return
        if p[0] == name:
            at = (p[6], int(p[1], 16))
    if at is None:
        sys.exit('gen_alias: no definition of %s in %s' % (name, obj))
    subprocess.run([OBJCOPY, '--add-symbol', 'port_gen_%s=%s:0x%x,global,function' % (name, at[0], at[1]), obj], check=True)


def read_functions():
    fns = {}
    for line in open(os.path.join(ROOT, 'functions.txt')):
        p = line.split()
        if len(p) == 4 and p[0] == 'F':
            fns[p[3]] = int(p[1], 16)
    return fns


def read_symbols():
    """{name: console address} of the data the game's C uses by name: globals.txt's named globals and symbols.txt's
    addresses (symbols.txt wins where both name one). A name the C uses that neither has gets storage of its own"""
    syms = {}
    for f in ('globals.txt', 'symbols.txt'):
        path = os.path.join(ROOT, f)
        if not os.path.exists(path):
            continue
        for line in open(path):
            p = line.split()
            if len(p) >= 2 and re.match(r'^[0-9a-fA-F]{8}$', p[0]):
                syms[p[1]] = int(p[0], 16)
    return syms


PRELUDE = os.path.join(ROOT, 'port', 'runtime', 'prelude.h')


# functions that take an argument list: the SH-4's is a plain pointer to the values, the host's a structure, so the host's
# version cannot serve the game's calls. The game's own C for them reads the game's kind of list
ARG_LIST = {'vsprintf', 'vsnprintf', 'vprintf', 'vfprintf', 'vsscanf', 'vscanf', 'vfscanf'}


def host_names(exported):
    """of the names the host's C library exports, the ones the game's calls are sent to: all but the argument-list ones"""
    return set(exported) - ARG_LIST


def host_libc():
    """the names the host's C library and maths library export"""
    names = set()
    for lib in ('libc.so.6', 'libm.so.6'):
        path = subprocess.run([CC] + (ARM_FLAGS if ARM else []) + ['-print-file-name=' + lib], capture_output=True, text=True).stdout.strip()
        r = subprocess.run([NM, '-D', '--defined-only', path], capture_output=True, text=True)
        names |= {l.split()[-1].split('@')[0] for l in r.stdout.splitlines() if l.strip()}
    return host_names(names)


def program_name(root):
    """(file name, title) of the native program: the name of your disc image, the GDI in the repo's .env, without its folder
    and .gdi ("Crazy Taxi (Europe) (En,Ja)"), for both. Read from the .env, which the build container sees in the repo,
    not from the repo's folder (the container mounts it at /work). The runtime gets them as PORT_NAME (its messages, its
    save folder) and PORT_TITLE (its window). No GDI: the build stops and says so"""
    if CONF.get('NAME'):
        return CONF['NAME'], CONF.get('TITLE', CONF['NAME'])
    gdi = None
    env = os.path.join(root, '.env')
    if os.path.exists(env):
        for line in open(env, errors='replace'):
            m = re.match(r'\s*GDI\s*=\s*(.*?)\s*$', line)
            if m:
                gdi = m.group(1).strip('"\'')
    if not gdi:
        sys.exit('native_build: GDI is not set in %s: the program is named after your disc image (GDI="/path/to/your disc.gdi")'
                 % env)
    name = re.sub(r'(?i)\.gdi$', '', os.path.basename(gdi.replace('\\', '/')))
    return name, name


PORT_SETTINGS = {
    'PORT_WIDESCREEN': ('1: a 16:9 picture, a wider view of the game with its menus kept 4:3 in the middle and its HUD at '
                        'the sides; 0: the console\'s 4:3', r'([01])'),
}


def port_settings(root):
    """{key: re match} of the port's settings in the repo's .env (PORT_SETTINGS: each key, what it is, its form). They are built
    into the runtime. A key missing, empty or in another form stops the build with every such key listed: there is no default"""
    env, vals = os.path.join(root, '.env'), {}
    if os.path.exists(env):
        for line in open(env, errors='replace'):
            m = re.match(r'\s*([A-Z_][A-Z0-9_]*)\s*=\s*(.*?)\s*$', line)
            if m and m.group(1) in PORT_SETTINGS:
                vals[m.group(1)] = m.group(2).strip('"\'')
    out, bad = {}, []
    for k, (what, form) in PORT_SETTINGS.items():
        m = re.fullmatch(form, vals.get(k, ''))
        if m:
            out[k] = m
        else:
            bad.append('  %s: %s (now: %s)' % (k, what, repr(vals[k]) if k in vals else 'missing'))
    if bad:
        sys.exit('native_build: the port\'s settings in %s are missing or wrong:\n%s' % (env, '\n'.join(bad)))
    return out


def aspect_defines(root):
    """the runtime's picture shape from PORT_WIDESCREEN: 16:9 for 1, the console's 4:3 for 0 (port.h: PORT_ASPECT_W, _H)"""
    wide = CONF['WIDESCREEN'] == '1' if 'WIDESCREEN' in CONF else port_settings(root)['PORT_WIDESCREEN'].group(1) == '1'
    return ['-DPORT_ASPECT_W=%d' % (16 if wide else 4), '-DPORT_ASPECT_H=%d' % (9 if wide else 3)]


PROFILE = os.path.join(ROOT, 'port', 'fights.profdata')
# (2026-12-28) the MiSTer build by a profile recorded on the MiSTer itself (hotd/pgo.sh): PORT_PGO=gen records (the counts atomic: three threads
# count; no value profiles, whose tables are not), PORT_PGO=FILE goes by it. All of the runtime and the translated units but sh4.c, whose accesses
# on_fault (runner.c) decodes. It takes the place of fights.profdata
PGO = os.environ.get('PORT_PGO', '') if ARM else ''
def pgo_flags(src):
    if not PGO or re.search(r'(^|/)(sh4|runner)\.c$', src):
        return []
    if PGO == 'gen':
        return ['-fprofile-generate', '-fprofile-update=atomic', '-mllvm', '-disable-vp=true']
    return ['-fprofile-use=' + os.path.join(ROOT, PGO), '-Wno-profile-instr-unprofiled', '-Wno-profile-instr-out-of-date', '-Wno-backend-plugin']


def host_compile(src, quiet=False):
    o = os.path.join(OUT, os.path.splitext(os.path.basename(src))[0] + ('.arm.host.o' if ARM else '.host.o'))
    name, title = program_name(ROOT)
    names = ['-DPORT_NAME="%s"' % name.replace('"', '').replace('\\', ''), '-DPORT_TITLE="%s"' % title.replace('"', '').replace('\\', '')]
    names += aspect_defines(ROOT) + MACHINE_DEFINES
    # Pinedra (local, 2026-12-12): PORT_TR_THUMB=1 on the ARM build: the translated functions (build/native/tr/tr_NN.c,
    # some 17 MB of code) as Thumb-2, for the instruction cache (the game thread stalled on it 18 % of its cycles). Only
    # those: their memory accesses outside RAM go through sh4.c's functions, while the interpreter's own accesses below
    # 0x2000 and to the console's high addresses rely on on_fault (runner.c), which fixes only ARM-state code
    thumb = ARM and os.environ.get('PORT_TR_THUMB') == '1' and re.match(r'build/native/tr/tr_\d+\.c$', src)
    names += pgo_flags(src)
    # PORT_TR_OPT: more flags for the translated units (behind the others: -Os, -DSH4_TR_LOCALS)
    if re.match(r'build/native/tr/tr_\d+\.c$', src):
        names += os.environ.get('PORT_TR_OPT', '').split()
        # what fights use, recorded on the PC (tools/profile.sh): PORT_TR_GEN=1 records, the ARM build goes by it (PORT_TR_USE=0: not)
        if os.environ.get('PORT_TR_GEN') == '1':
            names += ['-fprofile-instr-generate']
        elif ARM and not PGO and os.path.exists(PROFILE) and os.environ.get('PORT_TR_USE') != '0':
            names += ['-fprofile-instr-use=' + PROFILE, '-Wno-profile-instr-unprofiled', '-Wno-profile-instr-out-of-date']
        if os.environ.get('PORT_PRINT'):
            print(' '.join([CC] + HOST_FLAGS + (['-mthumb'] if thumb else []) + names)); sys.exit()
    # a translated unit is compiled again only when it, its headers or the command changed
    stamp = None
    if re.match(r'build/native/tr/tr_\d+\.c$', src):
        import hashlib
        h = hashlib.sha256(repr([CC, HOST_FLAGS, thumb, names]).encode())
        hs = [os.path.join(ROOT, src)] + sorted(os.path.join(_tr, f) for f in os.listdir(_tr) if f in ('sh4_core.h', 'sh4_tr.h', 'sh4_tr_conf.h')) + \
            sorted(os.path.join(ROOT, 'port/runtime', f) for f in os.listdir(os.path.join(ROOT, 'port/runtime')) if f.endswith('.h'))
        if any(n.startswith('-fprofile-instr-use') for n in names):
            hs.append(PROFILE)
        if PGO and PGO != 'gen':
            hs.append(os.path.join(ROOT, PGO))
        for f in hs:
            h.update(open(f, 'rb').read())
        stamp = h.hexdigest()
        if os.path.exists(o) and os.path.exists(o + '.sha') and open(o + '.sha').read() == stamp:
            return o
    r = subprocess.run([CC] + HOST_FLAGS + (['-mthumb'] if thumb else []) + names + (['-w'] if quiet else []) +
                       ['-c', os.path.join(ROOT, src), '-o', o], capture_output=True, text=True)
    if r.returncode:
        sys.exit('host compile failed: %s\n%s' % (src, r.stderr))
    if stamp:
        open(o + '.sha', 'w').write(stamp)
    return o


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--jobs', type=int, default=os.cpu_count())
    ap.add_argument('--only')
    ap.add_argument('--compile-only', action='store_true')
    ap.add_argument('--keep-objects', action='store_true',
                    help='do not recompile a file only because the build scripts changed')
    a = ap.parse_args()
    os.makedirs(OBJ, exist_ok=True)

    global KEEP_OBJECTS
    KEEP_OBJECTS = a.keep_objects
    srcs = game_sources(a.only) if GAME_C else []
    failed = []
    print('compile: %d game files' % len(srcs), flush=True)
    with cf.ThreadPoolExecutor(a.jobs) as ex:
        for i, (src, rc, err) in enumerate(ex.map(compile_one, srcs), 1):
            if rc:
                failed.append((src, err))
            if i % 100 == 0 or i == len(srcs):
                print('compile: %d of %d files done, %d failed' % (i, len(srcs), len(failed)), flush=True)
    with open(os.path.join(OUT, 'errors.txt'), 'w') as f:
        for src, err in failed:
            f.write('### %s\n%s\n' % (os.path.relpath(src, ROOT), err))
    print('compile: %d of %d game files built, %d failed (build/native/errors.txt)' % (len(srcs) - len(failed), len(srcs), len(failed)))
    if a.compile_only or a.only:
        return 1 if failed else 0

    built = [s for s in srcs if os.path.exists(obj_of(s)) and s not in {f for f, _ in failed}]
    objs = [obj_of(s) for s in built]
    defined, undefined, definers = set(), set(), {}
    for s in built:
        d, u = nm(obj_of(s))
        defined |= d
        undefined |= u
        for n in d:
            definers.setdefault(n, []).append(s)
    # a function with two definitions (a matching unit and an older Equivalent copy): the unit's wins, the others go weak
    weaken = {}
    for n, ss in definers.items():
        if len(ss) > 1:
            win = ss[0]
            for s in ss:
                if s != win:
                    weaken.setdefault(s, []).append(n)
    # the library's C: every definition weak, so that port/runtime's host code for a library function wins over it
    fns, ranges = read_functions(), lib_ranges()
    fns_all = fns
    for s in built:
        lib_defs = [n for n in nm(obj_of(s))[0] if n in fns_all and any(a <= fns_all[n] < b for a, b in ranges)]
        if lib_defs:
            weaken.setdefault(s, []).extend(n for n in lib_defs if n not in weaken.get(s, []))
    # a definition named like a host C library function (memcpy, strlen, sprintf...) stays local to its object: the
    # host's code must reach glibc's, and the game's calls go there too (glibc takes the game's 32-bit pointers)
    libc_names = host_libc()
    localize = {}
    for n, ss in definers.items():
        if n in libc_names and not n.startswith('FUN_'):
            for s in ss:
                localize.setdefault(s, []).append(n)
    for s, names in localize.items():
        subprocess.run([OBJCOPY] + ['--localize-symbol=' + n for n in names] + [obj_of(s)], check=True)
        for n in names:
            defined.discard(n)
            if s in weaken and n in weaken[s]:
                weaken[s].remove(n)
    if localize:
        print('host libc: %d definitions kept local (%s)' % (sum(map(len, localize.values())),
                                                         ' '.join(sorted({n for v in localize.values() for n in v}))))
    # the game's own main (0x8C010080) is renamed game_main: the host's main is runner.c's
    if 'main' in fns:
        for s in built:
            d, u = nm(obj_of(s))
            if 'main' in d or 'main' in u:
                subprocess.run([OBJCOPY, '--redefine-sym', 'main=game_main', obj_of(s)], check=True)
        defined.discard('main')
        undefined.discard('main')
        defined.add('game_main')
        fns['game_main'] = fns.pop('main')
    for s, names in weaken.items():
        if names:
            subprocess.run([OBJCOPY] + ['--weaken-symbol=' + n for n in names] + [obj_of(s)], check=True)
    if weaken:
        print('duplicates: %d names defined twice; the matching unit\'s or the first definition kept' % sum(map(len, weaken.values())))
    hobjs, runtime_defined = [], set()
    with cf.ThreadPoolExecutor(a.jobs) as ex:            # (the translator's units are thirty-odd large files)
        for o in ex.map(host_compile, RUNTIME + NUMERIC):
            hobjs.append(o)
            runtime_defined |= nm(o)[0]
    syms, libc_names = read_symbols(), host_libc()
    need = sorted(undefined - defined - runtime_defined)
    libc = [n for n in need if n in libc_names and not n.startswith('FUN_')]
    stub_fns = [n for n in need if n in fns and n not in libc]
    interp_fns = interpreted(stub_fns, fns, ROOT)        # not the hardware drivers (sdk.txt's `hardware` lines)
    # port/exclude.txt: C that is compiled (weak) and not used: the interpreter's wrapper takes the name
    excluded = sorted(n for n in EXCLUDED if n in fns and n in defined)
    defined -= set(excluded)
    # an excluded function the runtime has C for and port.conf's HOST_FUNCTIONS names: the runtime's takes the name (the
    # game's definition is weak), no wrapper (Pinedra, local: pnd_kernel.c FUN_0c065b60)
    host_named = set(CONF['HOST_FUNCTIONS'].split()) if 'HOST_FUNCTIONS' in CONF else set()
    interp_fns = interp_fns + [n for n in excluded if not (n in host_named and n in runtime_defined)]
    # (Pinedra, local, 2026-12-12) and its game C stays reachable as port_gen_<name>, a global symbol at the weak
    # definition's code: what naomi_nl.c's PND_NL_CHECK and PND_NL_TEST run beside the runtime's C
    for n in excluded:
        if n in host_named and n in runtime_defined and n in definers:
            gen_alias(obj_of(definers[n][0]), n)
    data = [n for n in need if n in syms and n not in fns and n not in libc]
    other = [n for n in need if n not in fns and n not in syms and n not in libc
             and not (ARM and n.startswith(("__aeabi_", "__gnu_")))]   # 32-bit ARM: the compiler runtime's (libgcc)

    # (a build under another name, PORT_EXE, keeps its table apart: tools read gen.c as the port's)
    gen = os.path.join(OUT, 'gen-%s.c' % os.path.basename(os.environ['PORT_EXE']) if os.environ.get('PORT_EXE') else 'gen.c')
    with open(gen, 'w') as f:
        f.write('/* generated by tools/10-port/native_build.py: stubs for the functions no C defines yet, and the dispatch table */\n')
        f.write('#include "port.h"\n\n')
        data_like = [n for n in other if re.match(r'^(g_|REG_)|Error$', n)]
        for n in data_like:
            f.write('char %s[1024] __attribute__((aligned(4)));   /* data the library names that no file defines */\n' % n)
        variadic = variadic_named(srcs)
        for n in interp_fns:
            if n in variadic:                                             # its last named argument is on the stack
                f.write('PORT_INTERP_VA(%s, 0x%08XU, %d)\n' % (n, fns[n], variadic[n]))
            else:
                f.write('PORT_INTERP(%s, 0x%08XU)\n' % (n, fns[n]))      # no C: runs from the original code (sh4.c)
        for n in [n for n in stub_fns if n not in interp_fns]:
            f.write('long port_stub_%s(void) __asm__("%s");\nlong port_stub_%s(void) { port_unimplemented("%s", 0x%08XU); return 0; }\n'
                    % (n, n, n, n, fns[n]))
        for n in [n for n in other if n not in data_like]:
            f.write('long port_stub_%s(void) __asm__("%s");\nlong port_stub_%s(void) { port_unimplemented("%s", 0x%08XU); return 0; }\n'
                    % (n, n, n, n, fns.get(n, 0)))
        f.write('\n')
        # the runtime's functions that take a game function's place: all of them, or only the ones port.conf names
        allowed = set(CONF['HOST_FUNCTIONS'].split()) if 'HOST_FUNCTIONS' in CONF else None
        runtime_host = runtime_defined if allowed is None else runtime_defined & allowed
        have = defined | runtime_host | set(libc)
        ram_mask = int(CONF.get('RAM_SIZE', '0x01000000'), 16) - 1
        table = sorted((0x8C000000 | (addr & ram_mask), n) for n, addr in fns.items() if n in have or n in stub_fns)   # keyed canonically (machine.h PORT_CANON)
        # host code for raw entry points inside library functions (a tail the C jumps into): port_entry_<address>
        listed = {a for a, _ in table}
        table = sorted(table + [(int(m.group(1), 16), n) for n in runtime_host
                                for m in [re.match(r'port_entry_([0-9a-f]{8})$', n)] if m and int(m.group(1), 16) not in listed])
        # a program run from its entry point: every other listed function too, under a wrapper of its own name-free
        # symbol, so that a call through a pointer from C finds it without a fault (pnd_speed.c port_icall) and the
        # checker knows the whole program (pnd_check.c)
        sym_of, wrapped = {n: n for _, n in table}, set()
        if 'ENTRY' in CONF:
            listed = {a for a, _ in table}
            for n, addr in sorted(fns.items(), key=lambda kv: kv[1]):
                key = 0x8C000000 | (addr & ram_mask)
                if key in listed or n in libc:
                    continue
                listed.add(key)
                if n in interp_fns:              # the C names it: the wrapper of its own name is its entry (one
                    sym_of[n] = n                # address a function, for words that hold it; pnd_check.c same_fn)
                    table.append((key, n))
                    continue
                sym_of[n] = 'port_iw_%08x' % addr
                wrapped.add(n)
                f.write('PORT_INTERP_AT(port_iw_%08x, 0x%08XU)\n' % (addr, addr))
                table.append((key, n))
            table.sort()
        for i, (addr, n) in enumerate(table):
            f.write('extern char port_fn_%d[] __asm__("%s");\n' % (i, sym_of[n]))
        f.write('\nconst struct port_entry port_table[] = {\n')
        for i, (addr, n) in enumerate(table):
            f.write('    {0x%08XU, (void *)port_fn_%d, "%s", %d},\n' % (addr, i, n, 1 if n in interp_fns or n in wrapped else 0))
        if not table:
            f.write('    {0xFFFFFFFFU, 0, "", 0},   /* no function has C: the whole program is interpreted */\n')
        f.write('};\nconst unsigned port_table_size = %d;\n' % len(table))
        # what each entry is (pnd_check.c, sh4.c): 0 the game's C, 1 no C or C excluded: interpreted, 2 the runtime's or a
        # host C library function a call from interpreted code may be made to, 3 a stub, 4 another host C library
        # function (interpreted when interpreted code calls it); and what its C returns and takes (pnd_return_kinds)
        rk = pnd_return_kinds()
        def kind(n):
            if n in interp_fns or n in wrapped:
                return 1
            if n in libc:
                return 2 if n in SAFE_LIBC else 4
            if n in runtime_host or n.startswith('port_entry_'):
                return 2
            return 3 if n in stub_fns else 0
        f.write('const unsigned char port_table_kind[] = {%s};\n' % ', '.join(str(kind(n)) for _, n in table) if table else
                'const unsigned char port_table_kind[] = {1};\n')
        f.write('const unsigned char port_table_ret[] = {%s};\n' % ', '.join(str(rk.get(n, 0x83)) for _, n in table) if table else
                'const unsigned char port_table_ret[] = {0};\n')
        counts = [sum(1 for _, n in table if kind(n) == k) for k in range(5)]
        print('table: %d functions: %d the game\'s C (%d of them only when C calls them: arguments the interpreter cannot '
              'hand over), %d interpreted (%d with C excluded, port/exclude.txt), %d host, %d stubs, %d host C library '
              'interpreted' % (len(table), counts[0], sum(1 for _, n in table if kind(n) == 0 and rk.get(n, 0x83) & 0x80),
                               counts[1], len(excluded), counts[2], counts[3], counts[4]), flush=True)
    with open(os.path.join(OUT, 'census.txt'), 'w') as f:
        f.write('stubbed console functions (%d):\n' % len(stub_fns))
        f.writelines('  %08x %s\n' % (fns[n], n) for n in stub_fns)
        f.write('\ndata from symbols.txt: %d\nhost libc (%d): %s\n' % (len(data), len(libc), ' '.join(libc)))
        f.write('\nother names, stubbed (%d):\n' % len(other))
        f.writelines('  %s\n' % n for n in other)
    print('census: %d objects; %d console functions stubbed, %d data symbols, %d from host libc, %d other names stubbed '
          '(build/native/census.txt)' % (len(objs), len(stub_fns), len(data), len(libc), len(other)))
    hobjs.append(host_compile(os.path.relpath(gen, ROOT), quiet=True))
    # a name of symbols.txt at a listed function's address (the carried C calls nlobjput_sub, functions.txt has
    # FUN_0c065b60 there): the function's own symbol, its C or its wrapper into the interpreter. As a bare address
    # every such call went through a memory fault and the table (runner.c on_fault)
    fn_sym = {a & 0x1FFFFFFF: sym_of[n] for n, a in fns.items() if n in sym_of}
    defsyms = ['-Wl,--defsym=%s=%s' % (n, fn_sym[syms[n] & 0x1FFFFFFF]) if (syms[n] & 0x1FFFFFFF) in fn_sym and syms[n] >> 24 in (0x0C, 0x8C, 0xAC)
               else '-Wl,--defsym=%s=0x%08X' % (n, syms[n]) for n in data]
    rsp = os.path.join(OUT, 'link.rsp')
    with open(rsp, 'w') as f:
        f.write('\n'.join('"%s"' % x.replace(os.sep, '/') for x in objs + hobjs + defsyms))
    exe = os.path.join(OUT, os.path.basename(os.environ.get('PORT_EXE') or program_name(ROOT)[0]))
    # the binary at 0x60000000: the game's code reaches its globals (absolute symbols at 0x8C......) RIP-relative, which
    # needs them within 2 GB, and its records hold host function addresses in 32-bit words, which needs it below 4 GB
    # a game function the runtime wraps (it defines __wrap_<name>): the game's calls go to the wrapper, which reaches the game's
    # own definition as __real_<name> (nlPerspective: the picture's shape, PORT_WIDESCREEN)
    wraps = sorted({n[len('__wrap_'):] for o in hobjs for n in nm(o)[0] if n.startswith('__wrap_')})
    # ARM_IMAGE_BASE of port/port.conf: where the ARM program sits (the linker's own choice is 0x00010000, inside the
    # addresses a machine with a ROM at 0 needs for it: a NAOMI's BIOS, which the game's C reads and writes)
    link = ([CC] + ARM_FLAGS + ['-fuse-ld=lld', '-static', '-g', '-Wl,--no-call-graph-profile-sort'] + (['-fprofile-generate'] if PGO == 'gen' else []) +
            (['-Wl,--image-base=%s' % ('0x4E000000' if PGO == 'gen' else CONF['ARM_IMAGE_BASE'])] if CONF.get('ARM_IMAGE_BASE') else [])   # (the recording build, 290 MB, would reach the game's stack at 0x20000000; the RAM's mirrors are at 0x4C and 0x6C000000)
            if ARM else
            [CC, '-no-pie', '-g'] + (['-Wl,-Ttext-segment=0x50000000', '-fprofile-instr-generate'] if os.environ.get('PORT_TR_GEN') == '1'      # (240 MB: from 0x60000000 it reached the console's 0x70000000)
                                 else ['-Wl,-Ttext-segment=%s' % os.environ.get('PORT_TEXT', '0x60000000')]))      # PORT_TEXT=0x50000000: the Dreamcast version's checking build, as large
    r = subprocess.run(link + ['-Wl,--wrap=' + n for n in wraps] +
                       ['-o', exe, '@' + rsp] + (['-lm', '-lpthread'] if ARM else ['-lSDL3', '-lGL', '-lm']),
                       capture_output=True, text=True)
    if r.returncode:
        open(os.path.join(OUT, 'link_errors.txt'), 'w').write(r.stderr)
        sys.exit('link failed (build/native/link_errors.txt):\n' + '\n'.join(r.stderr.splitlines()[:20]))
    # (2026-12-28) libc's system calls go through __libc_do_syscall with the call's number in r12, which the linker's far jumps
    # overwrite: with a profile lld sorted the program by its calls, libc's parts 80 MB apart, and the first mmap was an illegal instruction
    if ARM and '__libc_do_syscall' in ''.join(l for l in subprocess.run([NM, exe], capture_output=True, text=True).stdout.splitlines() if 'Thunk' in l):
        sys.exit('link: a far jump to __libc_do_syscall: this program would stop at its first system call')
    print('link: %s' % os.path.relpath(exe, ROOT))
    return 0


if __name__ == '__main__':
    sys.exit(main())
