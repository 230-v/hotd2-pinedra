"""are the user tile clips and colour clamps in the saved frames ones that change anything?"""
import sys,struct
from collections import Counter
sys.path.insert(0,"/work/ref/pinedra-vr2/tools/vr2"); import tadump
R=Counter();C=Counter();G=Counter();K=Counter()
for n in sys.argv[1:]:
    _,ta,regs,_,_,_=tadump.load(n); r=lambda a:struct.unpack_from("<I",regs,a)[0]
    C["clamp max %08x min %08x"%(r(0xBC),r(0xC0))]+=1
    g=r(0x13C); G["glob tiles %dx%d"%((g&0xFFFF)+1,(g>>16)+1)]+=1; G["text_control %x"%r(0xE4)]+=1
    o=0; cur=None; v64=False
    while o+32<=len(ta):
        w=struct.unpack_from("<8I",ta,o); p=w[0]>>29; s=32
        if p==1: cur=tuple(x&63 for x in w[4:8]); R["x %d-%d y %d-%d"%(cur[0],cur[2],cur[1],cur[3])]+=1
        elif p in(4,5):
            c=w[0]; col=c>>4&3
            if c>>16&3: K["mode %d under %s"%(c>>16&3,cur)]+=1
            v64=p==5 or (c>>3&1 and col==1)
            if p==4 and col==2 and c>>3&1 and c>>2&1: s=64
        elif p==7: s=64 if v64 else 32
        o+=s
for x in(R,K,C,G): print(dict(x))
