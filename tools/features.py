"""features the VR2 core lacks, counted over saved frames: raw parameter words, independent of the model"""
import sys,struct
from collections import Counter
sys.path.insert(0,"/work/ref/pinedra-vr2/tools/vr2"); import tadump
T=Counter()
for n in sys.argv[1:]:
    _,ta,regs,vram,_,_=tadump.load(n); lst=None; o=0; vol64=0; c=Counter()
    while o+32<=len(ta):
        w=struct.unpack_from("<8I",ta,o); p=w[0]>>29; step=32
        if p==0: lst=None
        elif p==1: c["user tile clip"]+=1
        elif p in(4,5):
            if lst is None: lst=(w[0]>>24)&7
            pc=w[0]; c["list %d"%lst]+=1; col=(pc>>4)&3; vol=(pc>>6)&1; tex=(pc>>3)&1; off=(pc>>2)&1; uv16=pc&1
            mod=lst in(1,3)
            if (pc>>16)&3 and not mod: c["clip mode %d"%((pc>>16)&3)]+=1
            if not mod:
                if vol: c["two-volume polygon"]+=1
                if (w[2]>>22)&3==1: c["vertex fog"]+=1
                if tex and ((w[3]>>27)&7)==4: c["bump map"]+=1
                if tex and ((w[3]>>27)&7)==3: c["YUV422"+(" rows" if (w[3]>>26)&1 else " twiddled")]+=1
                if tex and (w[3]>>25)&1 and (w[3]>>26)&1: c["stride texture"]+=1
                if (w[2]>>21)&1: c["colour clamp"]+=1
                if (w[2]>>24)&3: c["second accumulation buffer"]+=1
            vol64=mod or p==5 or (tex and (col==1 and True) and False)
            big=(col==2 and p==4 and not mod and ((tex and off) or vol)); step=64 if big else 32
            vkind64 = mod or p==5 or (tex and (col==1 or vol))
        elif p==7: step=64 if vkind64 else 32
        o+=step
    T+=Counter({k:1 for k in c})
    print(n.split("/")[-1],dict(c))
print("FRAMES USING EACH:",dict(T),"of",len(sys.argv)-1)
