"""long_play.py FRAMES [SEED] > FILE: one player's input for a long run (AIM_TEST; Start at 400, 800, 1200 comes from --keys): the sight wanders over the middle of the
screen by the stick, a shot every 8 frames, a reload after every sixth"""
import random,sys
N=int(sys.argv[1]); random.seed(int(sys.argv[2]) if len(sys.argv)>2 else 1); L=[]; f=1290; x=y=0.0; shot=0
while f<N:
    tx,ty=random.uniform(-1,1),random.uniform(-.55,.6); dx,dy=tx-x,ty-y; x,y=tx,ty
    m=max(abs(dx),abs(dy),.05); L.append((f,4,(int(100*dx/m)&255)|(int(100*dy/m)&255)<<8)); go=max(2,int(m*26)); L.append((f+go,4,0))
    for k in range(3): L+=[(f+go+2+8*k,15,4),(f+go+6+8*k,15,0)]
    f+=go+28; shot+=3
    if shot>=6: L+=[(f,15,0x400),(f+6,15,0)]; f+=12; shot=0
L.sort(key=lambda e:e[0])
for a,t,v in L: print('%d %d %x'%(a,t,v))
