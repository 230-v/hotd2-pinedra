"""per frame: polygons with the colour clamp bit, and the clamp registers they meet"""
import sys,struct
sys.path.insert(0,"/work/ref/pinedra-vr2/tools/vr2"); import tadump
from pinedra.vr2 import ta as TA
for n in sys.argv[1:]:
    _,ta,regs,vram,_,v32=tadump.load(n); r=lambda a:struct.unpack_from("<I",regs,a)[0]
    o=0;c=t=0
    f=TA.parse(ta,regs,vram,v32)
    for si in set(si for l in f.lists for si,_ in l):
        st=f.states[si]; t+=1; tsp=getattr(st,"tsp",None)
        if tsp is not None and tsp>>21&1: c+=1
    print(n.split("/")[-1],"states",t,"clamped",c,"max %08x min %08x"%(r(0xBC),r(0xC0)),"tsp" if t and tsp is not None else "no tsp attr: "+str([a for a in dir(st) if a[0]!="_"]))
