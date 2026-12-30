#!/usr/bin/env python3
"""without.py NAME FILE...: the C files with every preprocessor branch for NAME taken out (NAME never defined), for the copy of one port that goes to its own repository"""
import re, sys
G = sys.argv[1]
def simp(e):                                    # None: not about NAME; else True, False, or what is left of the condition
    if G not in e: return None
    d = r'defined\s*\(?\s*%s\s*\)?' % G
    x = re.sub(r'\s*\|\|\s*' + d, '', e); x = re.sub(r'(?<!!)' + d + r'\s*\|\|\s*', '', x)
    x = re.sub(r'\s*&&\s*!' + d, '', x); x = re.sub('!' + d + r'\s*&&\s*', '', x)
    if G not in x: return x
    if re.fullmatch(r'\s*' + d + r'\s*', x): return False
    if re.fullmatch(r'\s*!' + d + r'\s*', x): return True
    if '||' not in x and re.search(r'(^|&&)\s*' + d, x): return False
    sys.exit('not understood: ' + e)
for f in sys.argv[2:]:
    out, st = [], []                            # st: [plain: the directive stays, skipping, a branch was taken, in dead code]
    for l in open(f).read().split('\n'):
        m = re.match(r'\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b(.*)', re.sub(r'/\*.*|//.*', '', l))
        dead = any(s[1] for s in st)
        if not m:
            if not dead: out.append(l)
            continue
        k, e = m[1], m[2].strip()
        if k in ('if', 'ifdef', 'ifndef'):
            r = simp('defined(%s)' % e if k == 'ifdef' else '!defined(%s)' % e if k == 'ifndef' else e)
            if dead: st.append([True, False, True, True]); continue
            if r is None or isinstance(r, str): st.append([True, False, True, False]); out.append(l if r is None else '#if ' + r)
            else: st.append([False, not r, r, False])
            continue
        s = st[-1]
        if s[3]:
            if k == 'endif': st.pop()
            continue
        if k == 'endif':
            st.pop()
            if s[0]: out.append(l)
        elif s[0]:
            r = simp(e) if k == 'elif' else None
            s[1] = r is False
            if r is None: out.append(l)
            elif r is True: sys.exit(f + ': ' + l)
            elif r: out.append('#elif ' + r)
        elif s[2]: s[1] = True
        elif k == 'else': s[1], s[2] = False, True
        else:
            r = simp(e)
            if r is None or isinstance(r, str): s[0], s[1], s[2] = True, False, True; out.append('#if ' + (r or e))
            else: s[1], s[2] = not r, r
    assert not st, f
    open(f, 'w').write('\n'.join(out))
