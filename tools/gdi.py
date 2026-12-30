"""gdi.py DISC_FOLDER [OUTDIR]: the files of a Dreamcast disc's high density area (a .gdi's data tracks from 45000 on): listed, or unpacked to OUTDIR, IP.BIN too"""
import sys,os,struct,glob,shlex
d=sys.argv[1]; T=[]
for l in open(glob.glob(glob.escape(d)+'/*.gdi')[0]).read().splitlines()[1:]:
    f=shlex.split(l)
    if len(f)>=5: T.append((int(f[1]),int(f[2]),int(f[3]),os.path.join(d,f[4])))
D=[t for t in T if t[1]==4 and t[0]>=45000]; H={}
def sector(n):
    for lba,_,size,f in reversed(D):
        if n>=lba:
            h=H.setdefault(f,open(f,'rb')); h.seek((n-lba)*size+(16 if size==2352 else 0)); return h.read(2048)
def data(lba,size): return b''.join(sector(lba+i) for i in range((size+2047)//2048))[:size]
def walk(lba,size,path=''):
    b=data(lba,size); i=0
    while i<len(b):
        n=b[i]
        if not n: i=(i//2048+1)*2048; continue
        a,s=struct.unpack_from('<I',b,i+2)[0],struct.unpack_from('<I',b,i+10)[0]; name=b[i+33:i+33+b[i+32]]
        if name not in(b'\0',b'\1'):
            p=path+name.decode('latin1').split(';')[0]
            if b[i+25]&2: yield from walk(a,s,p+'/')
            else: yield p,a,s
        i+=n
ip=data(45000,32768); pvd=sector(45016); root=struct.unpack_from('<I',pvd,158)[0],struct.unpack_from('<I',pvd,166)[0]
print(ip[:0x100].decode('latin1')); F=list(walk(*root)); print(len(F),'files',sum(f[2] for f in F)>>20,'MB; data tracks',[(t[0],os.path.basename(t[3])) for t in D])
out=sys.argv[2] if len(sys.argv)>2 else None
for p,a,s in F:
    print('%8d %10d  %s'%(a,s,p))
    if out:
        q=os.path.join(out,p); assert os.path.abspath(q).startswith(os.path.abspath(out)); os.makedirs(os.path.dirname(q),exist_ok=True); open(q,'wb').write(data(a,s))
if out: open(os.path.join(out,'IP.BIN'),'wb').write(ip)
