"""armtop.py FILE [N]: PND_ARM_PROF's counts: the hottest stretches of the sound CPU's program (runs of consecutive words), with their code (capstone or llvm-mc absent: words)"""
import struct,sys
d=open(sys.argv[1],'rb').read(); C=dict(struct.iter_unpack('<II',d)); T=sum(C.values()); ram=open(sys.argv[1]+'.ram','rb').read()
runs=[];cur=[]
for a in sorted(C):
    if cur and (a!=cur[-1]+4 or not (0.5<C[a]/C[cur[-1]]<2)): runs.append(cur);cur=[]
    cur.append(a)
runs.append(cur); runs.sort(key=lambda r:-sum(C[a] for a in r))
print(T,'instructions')
for r in runs[:int(sys.argv[2]) if len(sys.argv)>2 else 14]: print('%06x-%06x %5.1f %%  about %d each'%(r[0],r[-1],100*sum(C[a] for a in r)/T,C[r[0]]))
