"""pcprof.py NAME A:B [C:D ...]: out/NAME.pc (PND_PROF with PND_PROF_GAME=1, 16 bytes a sample: pc, picture|flags, target, lr) by function of build/native/hotd.arm: samples (ms) per picture in each range of pictures"""
import os,sys,struct,subprocess,bisect
N='out/%s.nm'%sys.argv[1]                  # the names of the build that made the run (nm -n hotd.arm > out/NAME.nm)
if not os.path.exists(N): print('no',N+': names of the build there is now, maybe wrong')
NM=open(N).read() if os.path.exists(N) else subprocess.run(['nm','-n','build/native/hotd.arm'],capture_output=True,text=True).stdout
S=sorted((int(a,16)&~1,n) for a,t,n in (l.split()[:3] for l in NM.splitlines() if len(l.split())>=3) if t in 'tTwW' and n[0]!='$')
K=[s[0] for s in S]; R=[tuple(map(int,r.split(':'))) for r in sys.argv[2:]]; C=[{} for _ in R]; wait=[0]*len(R); tot=[0]*len(R)
d=open('out/%s.pc'%sys.argv[1],'rb').read(); lo=10**9; hi=0
for pc,f,t,lr in struct.iter_unpack('<IIII',d[:len(d)//16*16]):
    p=f&0x3FFFFFFF; lo=min(lo,p); hi=max(hi,p)
    if not f>>31: continue
    for i,(a,b) in enumerate(R):
        if a<=p<b:
            if f>>30&1: wait[i]+=1; continue
            tot[i]+=1; j=bisect.bisect_right(K,pc&~1)-1; n=S[j][1] if j>=0 and pc<K[-1]+65536 else 'outside %x'%(pc>>16); C[i][n]=C[i].get(n,0)+1
print('samples',len(d)//16,'pictures',lo,'to',hi)
print('work a picture',['%.2f'%(tot[i]/(b-a)) for i,(a,b) in enumerate(R)],'waiting',['%.2f'%(wait[i]/(b-a)) for i,(a,b) in enumerate(R)])
v=lambda n:[C[i].get(n,0)/(b-a) for i,(a,b) in enumerate(R)]
for n in sorted(set().union(*C),key=lambda n:-max(v(n)))[:45]: print('%-44s'%n[:44],' '.join('%7.3f'%x for x in v(n)))
