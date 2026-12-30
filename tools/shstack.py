"""shstack.py RAM.bin SP [BYTES]: what looks like return addresses on an SH-4 stack: words that follow a jsr, bsr or bsrf"""
import struct,sys
r=open(sys.argv[1],'rb').read(); K=0xFFFFFF; sp=int(sys.argv[2],16); n=int(sys.argv[3],0) if len(sys.argv)>3 else 1024
for a in range(sp,sp+n,4):
    v=struct.unpack_from('<I',r,a&K)[0]
    if v>>24 in(0x8c,0x0c,0xac) and not v&1 and (v&K)>=0x10004:
        o=struct.unpack_from('<H',r,(v&K)-4)[0]
        if o>>12==0xb or o&0xF0FF in(0x400B,0x0003): print('%08x: %08x'%(a,v))
