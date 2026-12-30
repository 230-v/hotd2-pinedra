"""states.py TADUMP: every distinct polygon state with its triangle count and screen/depth extent, and the fog registers"""
import sys,struct
sys.path.insert(0,"/work/ref/pinedra-vr2/tools/vr2"); import tadump
from pinedra.vr2 import ta as TA
n,ta,regs,vram,_,v32=tadump.load(sys.argv[1]); r=lambda a:struct.unpack_from("<I",regs,a)[0]
print("FOG_COL_RAM %08x FOG_COL_VERT %08x FOG_DENSITY %08x table[0..127:16]"%(r(0xB0),r(0xB4),r(0xB8)),["%04x"%(r(0x200+4*i)&0xffff) for i in range(0,128,8)])
f=TA.parse(ta,regs,vram,v32)
print([a for a in dir(f) if a[0]!="_"]); print("stats",f.stats)
if f.lists[0]: print("a triangle:",f.lists[0][0], type(f.lists[0][0][1]))
from collections import defaultdict
for li,l in enumerate(f.lists):
    c=defaultdict(int)
    for si,_ in l: c[si]+=1
    for si,k in c.items():
        s=f.states[si]; print("list",li,"state",si,"tris",k,{a:(hex(v) if isinstance(v,int) and v>9 else v) for a in dir(s) if a[0]!="_" and not callable(v:=getattr(s,a))})
