"""vmucheck.py VMU.bin: a memory card's files: the block chain of each against its size in the directory, blocks used twice, and the header's checksum"""
import struct,sys
d=open(sys.argv[1],'rb').read(); B=lambda n:d[n*512:n*512+512]
r=B(255); fatb,_,dirb,n=struct.unpack_from('<4H',r,0x46); fat=struct.unpack('<256H',B(fatb)); used={}; bad=0
for b in range(dirb,dirb-n,-1):
    for i in range(16):
        e=B(b)[i*32:i*32+32]
        if not e[0]: continue
        name=e[4:16].decode('latin1'); first,=struct.unpack_from('<H',e,2); size,head=struct.unpack_from('<HH',e,24)
        ch=[]; x=first
        while x<256 and len(ch)<=256:
            ch.append(x); x=fat[x]
            if x==0xFFFA: break
        twice=[x for x in ch if x in used]
        for x in ch: used[x]=name
        f=bytearray(b''.join(B(x) for x in ch)); h=head*512
        icons,_,eye,crc,data=struct.unpack_from('<HHHHI',f,h+0x40)
        ln=128+icons*512+{0:0,1:8064,2:4544,3:2048}.get(eye,0)+data
        f[h+0x46]=f[h+0x47]=0; c=0
        for y in f[h:h+ln]:
            c^=y<<8
            for _ in range(8): c=((c<<1)^0x1021 if c&0x8000 else c<<1)&0xFFFF
        ok=len(ch)==size and not twice and c==crc and ln<=len(f)-h; bad+=not ok
        print('%-12s %d blocks, chain %d, checksum %s%s | %s'%(name,size,len(ch),'right' if c==crc else 'WRONG %04X/%04X'%(c,crc),', BLOCKS SHARED' if twice else '',f[h:h+16].decode('shift_jis','replace').strip()))
print('all right' if not bad else '%d BAD'%bad)
