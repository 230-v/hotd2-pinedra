"""gpu_variants.py OUT.bin FRAME.bin (in the image vo-build, from port/): a saved frame changed in several ways, packed for gpu_time.py on the MiSTer:
what its drawing time goes on. Holds the game's data: not for the repository"""
import os,sys,struct,json,zlib
import numpy as np
D='/w/ref/pinedra-vr2'; sys.path[:0]=[D+'/tools/vr2',D+'/model',D+'/sim/vr2_core']
A=[os.path.abspath(a) for a in sys.argv[1:]]; os.chdir(D+'/sim/vr2_core')
import gen,tadump,ring_layout as R
_,ta,regs,vram,_,v32=tadump.load(A[1]); ta=bytes(ta); regs=bytes(regs); vram=bytes(vram)
pal=np.frombuffer(regs,'<u4',1024,0x1000); palfmt=struct.unpack_from('<I',regs,0x108)[0]&3
def headers():
    i=0; sprite=0; lst=None
    while i<len(ta):
        p,=struct.unpack_from('<I',ta,i); t=p>>29
        if t in(4,5): sprite=t==5; yield i,p,sprite
        i+=64 if t==7 and sprite else 32
def w32(b,o,v): struct.pack_into('<I',b,o,v&0xFFFFFFFF)
def spread(n):
    r=np.zeros(n,np.int64); k=np.arange(n)
    for b in range(11): r|=((k>>b)&1)<<(2*b)
    return r
def twiddle(n): s=spread(n); return (s[:,None]|(s[None,:]<<1))          # [u][v]: v the low bit
def unpack(px,f):
    px=px.astype(np.int64)
    if f==0: return np.stack([(px>>15&1)*255,(px>>10&31)*255//31,(px>>5&31)*255//31,(px&31)*255//31],-1)
    if f==1: return np.stack([px*0+255,(px>>11&31)*255//31,(px>>5&63)*255//63,(px&31)*255//31],-1)
    if f==2: return np.stack([(px>>12&15)*17,(px>>8&15)*17,(px>>4&15)*17,(px&15)*17],-1)
    return np.stack([px>>24&255,px>>16&255,px>>8&255,px&255],-1)
def pack16(c,f):
    a,r,g,b=[np.clip(np.rint(c[...,k]),0,255).astype(np.int64) for k in range(4)]
    return ((a>127)<<15|(r>>3)<<10|(g>>3)<<5|b>>3) if f==0 else ((r>>3)<<11|(g>>2)<<5|b>>3) if f==1 else ((a>>4)<<12|(r>>4)<<8|(g>>4)<<4|b>>4)
H=list(headers()); census={}
used=[]
for i,p,s in H:
    if not p&8: continue
    tsp,tcw=struct.unpack_from('<II',ta,i+8); w=8<<(tsp>>3&7); h=8<<(tsp&7); f=tcw>>27&7
    k=(tcw,tsp&63); census[k]=census.get(k,0)+1
    bytes_=w*h*(1 if f==6 else 2 if f<5 else 1)//(2 if f==5 else 1); used.append(((tcw&0x1FFFFF)*8,(tcw&0x1FFFFF)*8+bytes_*4//3+16))
print(len(H),'headers;',len(census),'textures; palette format',palfmt)
for (tcw,sz),n in sorted(census.items(),key=lambda x:-x[1])[:60]: print('  %d x %s%s%s %dx%d at %06X'%(n,('1555','565','4444','YUV','bump','P4','P8','?')[tcw>>27&7],' VQ' if tcw>>30&1 else '',' mip' if tcw>>31 else '',8<<(sz>>3),8<<(sz&7),(tcw&0x1FFFFF)*8))
used.sort(); gaps=[]; at=0x100
for a,b in used:
    if a-at>4096: gaps.append([at+63&~63,a])
    at=max(at,b)
gaps.append([at+63&~63,len(vram)]); gaps.sort(key=lambda g:g[0]-g[1])
def alloc(n):
    for g in gaps:
        if g[1]-g[0]>=n: a=g[0]; g[0]+=n+63&~63; return a
    raise SystemExit('no room for %d'%n)
def mips(dadj=4,only=None,pick=False):
    t=bytearray(ta); v=bytearray(vram); done={}; made=0
    for i,p,s in H:
        if not p&8: continue
        tsp,tcw=struct.unpack_from('<II',ta,i+8); lw=tsp>>3&7; lh=tsp&7; f=tcw>>27&7
        if lw!=lh or tcw>>30&3 or f not in(0,1,2,6) or(f!=6 and tcw>>26&1): continue
        n=8<<lw; src=(tcw&0x1FFFFF)*8; key=(tcw,lw)
        if key not in done:
            tw=twiddle(n); by=1 if f==6 else 2
            raw=np.frombuffer(vram,'u1' if f==6 else '<u2',n*n,src)[tw]
            bank=(tcw>>25&3)*256; P=unpack(pal[bank:bank+256],palfmt) if f==6 else None
            c=P[raw].astype(float) if f==6 else unpack(raw,f).astype(float)
            total=sum((n>>k)**2 for k in range(20) if n>>k)*by+8; to=alloc(total)
            off=lambda s_: (3 if s_==1 else None)
            m=n; lvl=raw
            while m>=1:
                below=sum((m>>k)**2 for k in range(1,20) if m>>k)      # the smaller levels first
                o=to+(3+below)*by
                out=np.zeros(m*m,'u1' if f==6 else '<u2'); out[twiddle(m)]=lvl; v[o:o+m*m*by]=out.tobytes()
                if m==1: break
                m//=2; c=(c[0::2,0::2]+c[1::2,0::2]+c[0::2,1::2]+c[1::2,1::2])/4
                if pick: lvl=lvl[::2,::2]
                elif f==6: lvl=np.argmin(((c[...,None,:]-P[None,None])**2).sum(-1),-1) if m<=256 else raw[::2,::2]
                else: lvl=pack16(c,f)
            done[key]=to; made+=total
        w32(t,i+12,(tcw&~0x1FFFFF)|1<<31|done[key]//8); w32(t,i+8,(tsp&~0xF00)|dadj<<8)
    print('mips:',len(done),'textures,',made//1024,'KB'); return bytes(t),bytes(v)
def edit(fn):
    t=bytearray(ta)
    for i,p,s in H:
        if p&8: fn(t,i,p,*struct.unpack_from('<II',ta,i+8))
    return bytes(t),vram
V=[('as it is',(ta,vram)),('mips, one texel of four',mips(4,None,True)),('mips, one of four, later (D 2)',mips(2,None,True)),('smaller copies (mips)',mips()),('mips, a level sooner (D 8)',mips(8)),
   ('nearest texel, no filter',edit(lambda t,i,p,a,b:w32(t,i+8,a&~0x6000))),
   ('every texture 8 x 8',edit(lambda t,i,p,a,b:w32(t,i+8,a&~63)))]
def without(lst):
    t=bytearray(ta); i=0; sp=0; cur=0
    while i<len(ta):
        p,=struct.unpack_from('<I',ta,i); k=p>>29
        if k in(4,5): sp=k==5; cur=p>>24&7
        n=64 if k==7 and sp else 32
        if k==7 and cur in lst:                     # every corner in one place: no pixels
            for q in ((4,16,28,40) if sp else (4,)):
                if q+8<=n: struct.pack_into('<2f',t,i+q,-100.0,-100.0)
        i+=n
    return bytes(t),vram
V+=[('without the see-through list',without((2,))),('without the opaque list',without((0,)))]
words,ring,rows,at=gen.build(ta,regs,vram,v32,dev=True,field=None,weave=0,stream=False,regsb=False)
desc=b''.join(struct.pack('<Q',words.get(at['desc_at']//8+k,0)) for k in range(8))
from selftest_pack import tile_crcs
crc=tile_crcs(rows,at['w'],at['h']); blobs=[]; off=0; frames=[]; seen={}
for nm,(t,v) in V:
    wr=[]
    for a,d in((at['ta_at'],t),(at['regs_at'],regs),(at['desc_at'],desc),(at['vram_at'],v)):
        z=zlib.compress(bytes(d),1)
        if (a,z) not in seen: seen[a,z]=off; blobs.append(z); off+=len(z)
        wr.append([a,seen[a,z],len(z),len(d)])
    frames.append(dict(name=nm,what='',field=None,ring=ring,fence=[gen.FENCE_AT,gen.FENCE_V],fb=[at['fb'],at['w'],at['h'],at['stride']],tiles=crc,writes=wr))
h=json.dumps(dict(common=[],frames=frames,ctrl=R.CTRL,ring_at=R.RING,heap=[R.HEAP,R.HEAP_SIZE],tile=32)).encode()
open(A[0],'wb').write(b'PVST'+struct.pack('<II',1,len(h))+h+b''.join(blobs)); print(len(frames),'variants')
