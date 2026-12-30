"""evlog.py FILE.ev FILE.work [FROM TO]: PND_EVLOG's records of the frames that took over 25 ms, in ms from the frame before's work end"""
import sys,struct
N={1:'render starts',2:'list init',3:'list ends',4:'dma',5:'dma end',8:'irq',9:'irq end',10:'',11:'',12:'WORK DONE',13:'later',14:'V-BLANK',15:'render done',16:'waited for worker us',17:'work began',18:'copy begins KB',19:'copy ends',20:'sound wakes',21:'sound sleeps',22:'WORKER HELD UP us'}
d=open(sys.argv[1],'rb').read(); E=[struct.unpack_from('<IIHH',d,i) for i in range(0,len(d)-11,12)]; E.sort(key=lambda e:e[1])
lo,hi=(int(sys.argv[3]),int(sys.argv[4])) if len(sys.argv)>4 else (2000,3300)
W=[tuple(map(int,l.split()[:3])) for l in open(sys.argv[2]) if l[0].isdigit()]
for f,w,r in W:
    if not(lo<=f<=hi) or w+r<25000: continue
    P=[e for e in E if f-1<=e[0]<=f+1 and e[2] in N and N[e[2]]]
    if not P: continue
    t0=P[0][1]; print('== frame %d: work %.1f, wait %.1f'%(f,w/1e3,r/1e3)); o=[]
    for e in P:
        if e[2] in(8,9,13): continue
        o.append('%.1f %s %s'%((e[1]-t0)/1e3,N[e[2]],e[3] if e[2] in(3,16,18,19,22) else ''))
    print('  '+' | '.join(o))
