"""two_players.py > two_players.txt: the input of the two-player test (AIM_TEST): player 2 joins with the mouse at 2160, both shoot and reload from 2215 to about 2750"""
L=[]
def mouse(f,dx,dy,b=0): dy=-dy; L.append((f,2,(b|(16 if dx<0 else 0)|(32 if dy<0 else 0))|(dx&255)<<8|(dy&255)<<16))
L+=[(1900,4,0)]; mouse(2160,0,0,4); mouse(2168,0,0,0)
for f in range(1950,2140,40): L+=[(f,15,2),(f+5,15,0)]
L+=[(2200,4,90|((256-60)<<8)),(2206,4,0)]
for r in range(5):
    b=2215+r*110
    for i in range(7): L.append((b+i*10,15,4)); L.append((b+i*10+5,15,0)); mouse(b+i*10,-12 if r%2 else 12,5,1); mouse(b+i*10+5,0,0,0)
    L.append((b+82,15,0x400)); L.append((b+88,15,0)); mouse(b+82,0,0,2); mouse(b+88,0,0,0)
L.sort(key=lambda e:e[0])
for f,t,v in L: print('%d %d %x'%(f,t,v&0xffffffff))
