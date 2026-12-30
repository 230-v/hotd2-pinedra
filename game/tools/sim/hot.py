"""hot.py PROF FUNC...: the game thread's samples a host instruction address inside FUNC (needs out/arm.nm), hottest first"""
import sys,struct,collections
a={}
L=[(int(p[0],16)&~1,p[2]) for p in (l.split() for l in open('out/arm.nm')) if len(p)==3 and p[2][0]!='$']
for i,(x,n) in enumerate(L):
    j=i+1
    while j<len(L) and L[j][0]==x: j+=1
    a[n]=(x,L[j][0] if j<len(L) else x+4096)
S=[r for r in struct.iter_unpack('<4I',open(sys.argv[1],'rb').read()) if r[1]>>31 and not r[1]>>30&1]
for f in sys.argv[2:]:
    lo,hi=a[f]; h=collections.Counter(p&~1 for p,_,_,_ in S if lo<=p<hi)
    print(f,hex(lo),hex(hi),hi-lo,'bytes',sum(h.values()),'samples')
    print(' '.join(f'{x:x}:{n}' for x,n in h.most_common(24)))
