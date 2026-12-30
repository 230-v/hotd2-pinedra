"""ram_missions.py RAM.bin: the mission list in RAM"""
import struct,sys
d=open(sys.argv[1],'rb').read()
for n in range(12):
    o=0x1A9708+0x68*n; w=struct.unpack_from('<26I',d,o)
    print(n+1,'stage',hex(w[0]),'enemy',hex(w[12]),bytes(d[o+0x50:o+0x68]), [hex(x) for x in w[1:12]])
