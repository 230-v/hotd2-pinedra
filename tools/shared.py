import struct,sys
from collections import defaultdict
def load(p): d=open(p,'rb').read(); return struct.unpack('<%dH'%(len(d)//2),d[:len(d)//2*2])
def m(w):
    h=w>>12
    if h in(9,0xD,0xA,0xB): return w&(0xF000 if h in(0xA,0xB) else 0xFF00)
    if w>>8 in(0x89,0x8B,0x8D,0x8F,0xC7): return w&0xFF00
    return w
def push(w): return w&0xFF0F==0x2F06 and 8<=(w>>4&15)<=14 or w==0x4F22 or (w&0xFF0F==0xFF0B)
def starts(ws):
    return [i for i in range(1,len(ws)-64) if push(ws[i]) and not push(ws[i-1]) and (push(ws[i+1])) ]
dc=load(S+'/out/dc/1ST_READ.BIN') if 0 else load(sys.argv[1]); na=load(sys.argv[2])
sd,sn=starts(dc),starts(na)
print('function-like starts: dc',len(sd),'naomi',len(sn))
for L in(12,24,48):
    idx=defaultdict(list)
    for i in sn: idx[tuple(map(m,na[i:i+L]))].append(i)
    hit=[i for i in sd if tuple(map(m,dc[i:i+L])) in idx]
    print('first %d instructions same: %d of %d dc (%.0f%%)'%(L,len(hit),len(sd),100*len(hit)/len(sd)))
hi=(0xD800000-0xC020000)//2
print('naomi starts low region',sum(i<hi for i in sn),'high region',sum(i>=hi for i in sn))
b=defaultdict(int)
for i in sn: b[(0xC020000+2*i)&~0x3FFFF]+=1
print({hex(k):v for k,v in sorted(b.items())})
