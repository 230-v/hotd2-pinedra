import sys,struct,re,zlib,os
from collections import Counter
from math import log2
S=sys.argv[1]; r=open(S+'/out/naomi/rom.bin','rb').read()
ent=lambda d:-sum(c/len(d)*log2(c/len(d)) for c in Counter(d).values()) if d else 0
pv=[x.start()-1 for x in re.finditer(b'CD001\x01',r) if r[x.start()-1]==1]; print('PVDs',[hex(x) for x in pv])
out={}
for p in pv:
    v=r[p:p+2048]; root=v[156:190]; e,sz=struct.unpack('<I',root[2:6])[0],struct.unpack('<I',root[10:14])[0]
    print('vol',v[40:72],'root lba',e,'size',sz)
    # base = where the root directory really is
    for m in re.finditer(re.escape(root[:32]),r):
        if m.start()==p+156: continue
        base=m.start()-e*2048; print('root dir at',hex(m.start()),'base',hex(base)); break
    else: continue
    q=m.start(); end=q+sz
    while q<end:
        n=r[q]
        if not n: q=(q-m.start()+2048)//2048*2048+m.start(); continue
        nm=r[q+33:q+33+r[q+32]]; a,l=struct.unpack('<I',r[q+2:q+6])[0],struct.unpack('<I',r[q+10:q+14])[0]
        if nm not in(b'\0',b'\1'): out[nm.decode('latin1').split(';')[0]]=(base+a*2048,l)
        q+=n
print(len(out),'files'); 
dc={l.split()[1]:int(l.split()[0]) for l in open('dc.txt') if re.match(r'\s+\d+ \S+$',l)}
print('names also on DC',sum(k in dc for k in out),'same size',sum(dc.get(k)==v[1] for k,v in out.items()))
print('arcade only',[k for k in out if k not in dc])
os.makedirs(S+'/out/naomi/ovl',exist_ok=True)
for k,(a,l) in out.items():
    if not k.endswith(('.MRG','.TEX','.MG2')):
        d=r[a:a+l]; print(k,hex(a),l,'entropy %.2f'%ent(d),d[:16].hex()); open(S+'/out/naomi/ovl/'+os.path.basename(k),'wb').write(d)
print('--- DC modules')
for f in sorted(os.listdir(S+'/out/dc/ovl')):
    d=open(S+'/out/dc/ovl/'+f,'rb').read(); print(f,len(d),'entropy %.2f'%ent(d),d[:16].hex(),'rts',sum(d[i:i+2]==b'\x0b\0' for i in range(0,len(d),2)))
