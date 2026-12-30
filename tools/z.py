import sys,re,zlib,os,struct
from collections import defaultdict
S=sys.argv[1]
exec(open('shared.py').read().split("dc=load")[0])
W=lambda d:struct.unpack('<%dH'%(len(d)//2),d[:len(d)//2*2])
def st(ws): return [i for i in range(1,len(ws)-64) if push(ws[i]) and push(ws[i+1]) and push(ws[i+2]) and not push(ws[i-1])]
def unz(d,cap=1<<25):
    o=zlib.decompressobj()
    try: x=o.decompress(d,cap)
    except zlib.error: return None,0
    return (x,len(d)-len(o.unused_data)) if o.eof else (None,0)
r=open(S+'/out/naomi/rom.bin','rb').read()
# every zlib stream in the program ROM (outside the file system) 
arc={}
hdr=re.compile(b'\x78[\x01\x5e\x9c\xda]')
p=0; 
while True:
    mm=hdr.search(r,p,0x808000)
    if not mm: break
    x,n=unz(r[mm.start():mm.start()+0x800000])
    if x and len(x)>256:
        arc['rom_%06X'%mm.start()]=x; open(S+'/out/naomi/z/%06X.bin'%mm.start(),'wb').write(x)
        print('stream at %06X %d -> %d, code starts %d, head %s'%(mm.start(),n,len(x),len(st(W(x))),x[:12].hex())); p=mm.start()+n
    else: p=mm.start()+1
g=open(S+'/out/naomi/game.bin','rb').read(); arc['boot_low']=g[:0x50000]; arc['boot_high']=g[0xD800000-0xC020000:]
L=24; idx=defaultdict(set); tot={}
for k,d in arc.items():
    w=W(d); s=st(w); tot[k]=len(s)
    for i in s: idx[tuple(map(m,w[i:i+L]))].add(k)
print('arcade code starts',{k:v for k,v in tot.items() if v})
allk=set(); dcall=set()
for f in ['1ST_READ.BIN']+sorted(os.listdir(S+'/out/dc/ovl')):
    d=open(S+('/out/dc/1ST_READ.BIN' if f=='1ST_READ.BIN' else '/out/dc/ovl/'+f),'rb').read()
    if d[:2]==b'\x78\x9c':
        x,_=unz(d)
        if x is None: print(f,'does not inflate'); continue
        d=x; open(S+'/out/dc/z/'+f,'wb').write(d)
    w=W(d); s=st(w)
    if len(s)<5: continue
    ks=[tuple(map(m,w[i:i+L])) for i in s]; dcall|=set(ks)
    h=sum(k in idx for k in ks); print('%-16s %8d bytes, starts %4d, also in arcade %4d (%.0f%%)'%(f,len(d),len(s),h,100*h/len(s)))
print('unique dc',len(dcall),'arcade unique',len(idx),'arcade functions with a dc twin %d (%.0f%%)'%(sum(k in dcall for k in idx),100*sum(k in dcall for k in idx)/len(idx)))
