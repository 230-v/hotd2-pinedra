"""statecount.py TADUMP...: how many states the core counts in a frame (SPEC_VR2 section 3, "Limits": at most 2,048), by list,
and how many different ones there are"""
import sys,struct
def count(p):
    d=open(p,'rb').read(); h=struct.unpack_from('<8I',d); ta=d[32:32+h[3]]; o=0; lst=None; vs=32; prev=None; n=0; per={}; seen=set(); globs=0; bad=0
    while o+32<=len(ta):
        w=struct.unpack_from('<8I',ta,o); t=w[0]>>29
        if t==0: lst=None; o+=32
        elif t in(4,5):
            if lst is None: lst=w[0]>>24&7
            if lst in(1,3): vs=64; o+=32; continue
            c=w[0]>>4&3; tex=w[0]>>3&1; off=w[0]>>2&1; vol=w[0]>>6&1; globs+=1
            k=(lst,w[0]&0xFC,w[1]>>26,w[2],w[3] if tex else 0)
            if k!=prev: n+=1; per[lst]=per.get(lst,0)+1; prev=k
            seen.add(k)
            if t==5: vs=64; o+=32
            else:
                vs=64 if tex and (c==1 or vol) else 32
                o+=64 if c==2 and (vol or (tex and off)) else 32
        elif t==7: o+=vs
        elif t in(1,2): o+=32
        else: bad+=1; o+=32
    return n,per,len(seen),globs,bad
for p in sys.argv[1:]:
    n,per,u,g,bad=count(p); print(p.split('/')[-1],'states',n,'OVER' if n>2048 else 'ok','by list',per,'different',u,'globals',g,'odd',bad)
