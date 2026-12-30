"""prof_arm.py PROF.bin NM [FROM TO]: where a PND_PROF run's time went, by host function, game thread's work only"""
import sys,struct,bisect,collections
pcs=[];nm=[]
for l in open(sys.argv[2]):
    p=l.split()
    if len(p)==3 and p[1] in 'tTwW' and not p[2].startswith('$'): pcs.append(int(p[0],16)&~1); nm.append(p[2])
a,b=(int(x) for x in sys.argv[3:5]) if len(sys.argv)>4 else (0,1<<30)
c=collections.Counter(); o=collections.Counter(); w=0; fr=set()
for pc,f,t,lr in struct.iter_unpack('<4I',open(sys.argv[1],'rb').read()):
    n=f&0x3FFFFFFF
    if not a<=n<b: continue
    fr.add(n); i=bisect.bisect_right(pcs,pc)-1; s=nm[i] if i>=0 and pc<0x20000000 else 'kernel/other'
    if not f>>31: o[s]+=1
    elif f>>30&1: w+=1
    else: c[s]+=1
N=len(fr); T=sum(c.values())
print(f'{N} frames; game thread at work {T/N:.2f} samples a frame, waiting {w/N:.2f}; other threads {sum(o.values())/N:.2f}')
for t,k in (('game',c),('other threads',o)):
    print(t)
    for s,n in k.most_common(45 if k is c else 10): print(f'  {n/N:6.3f} {100*n/max(1,sum(k.values())):5.1f} %  {s}')
