"""middle.py [SEED] > middle.txt: shots for AIM_TEST that keep to the middle of the picture (the user, 2026-12-30: shooting.txt's crosshair got stuck in a corner). Each target lies about the
middle; afterwards the crosshair goes the same way back, and every 2,000 pictures it is set anew: into the corner, then the known way to the middle (aim.c's speed at setting 5)"""
import math,random,sys
random.seed(int(sys.argv[1]) if len(sys.argv)>1 else 7); L=[]; f=1290; shots=0; last=0
def stick(x,y): return (round(x)&255)|(round(y)&255)<<8
def shoot(n):
    global f,shots
    for _ in range(n):
        L.append((f,15,4)); L.append((f+4,15,0)); f+=9; shots+=1
        if shots%6==0: L.append((f,15,0x400)); L.append((f+6,15,0)); f+=16
SPEED=lambda d:(0.25+0.75*(d-24)/103)*(d-24)/103*12     # points a picture
while f<40000:
    if f-last>2000:
        last=f; L.append((f,4,stick(-90,-90))); f+=70; L.append((f,4,stick(101,76))); f+=33; L.append((f,4,0)); f+=2
    x=max(-220,min(220,random.gauss(0,100))); y=max(-130,min(130,random.gauss(0,55))); d=math.hypot(x,y); shoot(random.randint(1,2))
    if d<12: continue
    n=max(2,round(d/SPEED(90))); a=(90*x/d,90*y/d)
    L.append((f,4,stick(*a))); f+=n; L.append((f,4,0)); f+=2; shoot(random.randint(2,4)); L.append((f,4,stick(-a[0],-a[1]))); f+=n; L.append((f,4,0)); f+=2
for e in sorted(L,key=lambda e:e[0]): print('%d %d %x'%e)
