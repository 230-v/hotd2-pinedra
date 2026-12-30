"""isodir.py: the directory inside the game's ROM (an ISO 9660 one): (offset in rom.bin, bytes, name)"""
import struct
def files(rom=None):
    rom=rom or open('data/rom.bin','rb').read()
    i=rom.find(b'\x01CD001\x01')
    if i<0: return []
    root=rom[i+156:i+190]; lba,ln=struct.unpack_from('<I',root,2)[0],struct.unpack_from('<I',root,10)[0]
    return i,lba,ln
def scan(rom,near=0x80a065):
    """the records around a known one, whatever the volume's base"""
    a=near&~0x7FF
    while rom[(a-2048)] and 33<rom[a-2048]<80 and rom[a-2048+25] in(0,2): a-=2048
    o=[];p=a
    while True:
        n=rom[p]
        if n==0:
            q=(p&~0x7FF)+2048
            if not 33<rom[q]<80: break
            p=q; continue
        l=rom[p+32]; nm=rom[p+33:p+33+l].decode('latin1').split(';')[0]
        o.append((struct.unpack_from('<I',rom,p+2)[0],struct.unpack_from('<I',rom,p+10)[0],nm)); p+=n
    return a,o
if __name__=='__main__':
    rom=open('data/rom.bin','rb').read(); print(files(rom)); a,o=scan(rom); print(hex(a),len(o))
    for l,n,f in o: print(f,l,n,end=' | ')
