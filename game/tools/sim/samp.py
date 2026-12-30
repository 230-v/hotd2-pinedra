"""samp.py FILE...: pmusamp's addresses by function (out/arm.nm)"""
import sys,bisect,collections,re
L=sorted((int(p[0],16)&~1,p[2]) for p in (l.split() for l in open('out/arm.nm')) if len(p)==3 and p[2][0]!='$'); A=[x for x,_ in L]
def nm(a):
    if a>=0xc0000000: return 'KERNEL'
    return L[bisect.bisect_right(A,a)-1][1] if a<0x20000000 else 'lib'
def z(s):
    m=re.match(r'tr_(b\w+_)?(0c\w+)',s)
    return ('host' if not m else 'block' if m[1] else '3D' if 0x0c023800<=int(m[2],16)<0x0c026000 else 'resident') if s!='KERNEL' else s
for f in sys.argv[1:]:
    P=[int(l,16) for l in open(f)]; c=collections.Counter(map(nm,P)); g=collections.Counter()
    for s,n in c.items(): g[z(s)]+=n
    T=len(P); print(f,T,'samples;',', '.join(f'{k} {100*n/T:.0f}%' for k,n in g.most_common()),'; 32-byte lines touched',len({p>>5 for p in P}))
    print('  ',', '.join(f'{s} {100*n/T:.1f}' for s,n in c.most_common(26)))
