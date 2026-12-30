"""which of the core's simplifications explains each mismatched frame: the share of pixels within 8 / 32 levels of Flycast"""
import sys,os
from multiprocessing import Pool
R="/work/ref/pinedra-vr2"; sys.path[:0]=[R+"/tools/vr2",R+"/model"]
V={"spec":{}, "fog/pixel":dict(fog="pixel"), "sort/pixel":dict(sort="pixel"), "layers 8":dict(layers=8), "persp colour":dict(persp_color=True), "all exact":dict(persp_color=True,fog="pixel",sort="pixel")}
def job(a):
    p,v=a
    import tadump
    from pinedra import Memory
    from pinedra.vr2 import ta as TA
    from pinedra.vr2.render import Renderer,Options
    n,ta,regs,vram,_,_=tadump.load(p); f=TA.parse(ta,regs,vram); m=Memory(len(vram)); m.data[:]=vram
    try: pic=Renderer(m,None,640,480,Options(**V[v]),frame=f).render()
    except Exception as e: return p,v,repr(e)[:60]
    d=open(p[:-4]+".ppm","rb").read().split(b"\n",3)[3]; c8=c32=0
    for y in range(480):
        for x in range(640):
            q=pic[y][x]; i=3*(y*640+x); e=max(abs((q>>16&255)-d[i]),abs((q>>8&255)-d[i+1]),abs((q&255)-d[i+2])); c8+=e<=8; c32+=e<=32
    return p,v,"%.1f/%.1f"%(c8/3072,c32/3072)
if __name__=="__main__":
    J=[(p,v) for p in sys.argv[1:] for v in V]
    with Pool(14) as P: res=P.map(job,J,1)
    for p in sys.argv[1:]: print(p,{v:x for q,v,x in res if q==p})
