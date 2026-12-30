import csv,glob,struct,bisect
from collections import Counter
idle=[(int(a,16),int(b,16)) for a,b in (l.split()[:2] for l in open('tools/idle.txt'))]
isidle=lambda a:any(x<=a<=y for x,y in idle)
r=[{k:int(v) for k,v in x.items()} for x in csv.DictReader(open('prof3/frames.csv')) if x['fdiv']]
g=[x for x in r if x['render']>1200 and x['ftrv']>3000 and x['cycles']<4e6]
w=sorted(x['instr']-x['idle'] for x in g); q=lambda p:w[int(p*(len(w)-1))]/1e6
print('fight frames',len(g),'work/frame M: median %.2f p90 %.2f p99 %.2f max %.2f'%(q(.5),q(.9),q(.99),q(1)))
for k in('ftrv','fipr','fsrra','fsca','fmac','fdiv'):
    v=sorted(x[k] for x in g); print('  %s median %d p99 %d'%(k,v[len(v)//2],v[int(.99*len(v))]))
H=Counter()
fs=[f for f in glob.glob('prof3/prof_*.txt') if int(f[11:-4])>1500]
for f in fs:
    for l in open(f):
        a,c=l.split(); a=int(a,16)
        if not isidle(a): H[a]+=int(c)
t=sum(H.values()); reg=Counter()
for a,c in H.items(): reg['resident 0C02-0C06' if 0xC020000<=a<0xC070000 else 'block slot 0C22+' if 0xC220000<=a<0xC360000 else hex(a>>16)]+=c
print('work by place',{k:'%.1f%%'%(100*v/t) for k,v in reg.most_common(5)},'distinct instructions run',len(H))
cum=0; n=0; marks=[.5,.8,.9,.97]
for a,c in H.most_common():
    cum+=c;n+=1
    while marks and cum>=marks[0]*t: print('  %.0f%% of the work is in %d instructions'%(100*marks.pop(0),n))
b=Counter()
for a,c in H.items(): b[a&~0x3FF]+=c
print('hottest 1K pieces',[(hex(a),'%.1f%%'%(100*c/t)) for a,c in b.most_common(14)])
print('--- where each block is linked')
for f in sorted(glob.glob('blocks/??????.bin')):
    d=open(f,'rb').read(); n=len(d); W=struct.unpack('<%dI'%(n//4),d[:n//4*4])
    inn=sum(0xC220000<=x<0xC220000+n for x in W); res=sum(0xC020000<=x<0xC070000 for x in W); top=Counter(x>>16 for x in W if 0xC000000<=x<0xE000000)
    print(f[7:],n,'pointers into 0C220000..+size:',inn,'into resident program:',res,'other RAM',sum(0xC000000<=x<0xE000000 for x in W)-inn-res)
