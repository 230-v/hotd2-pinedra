"""slow.py LOG...: each frame over 50 ms: how long, what was read (the file of the game's table, by the packed bytes' place in data/rom.bin)"""
import sys,re,struct,collections
rom=open('data/rom.bin','rb').read()
def table(at,base,pre=''):
    n=struct.unpack_from('<I',rom,at)[0]; o=[]
    if not 0<n<2000: return o
    for i in range(n):
        e=rom[at+4+32*i:at+36+32*i]; nm=e[:20].split(b'\0')[0]
        if not nm or not all(32<c<127 for c in nm): return o
        off,ln=struct.unpack_from('<II',e,24); o.append((base+off,ln,pre+nm.decode()))
    return o
F=table(0xA0000,0xA0000)
sys.path.insert(0,'tools')
import isodir
F+=[((l-40904)*2048,n,f) for l,n,f in isodir.scan(rom)[1] if len(f)>1]      # (40904: the volume's first sector)
def where(o):
    for a,l,n in F:
        if a<=o<a+l: return n
    return 'ROM %07X'%(o&~0xFFFF)
for f in sys.argv[1:]:
    fr={}; rd=collections.defaultdict(collections.Counter)
    for l in open(f,errors='replace'):
        m=re.match(r'slow frame (\d+): (\d+) ms;(.*)',l)
        if m: fr[int(m[1])]=(int(m[2]),m[3].strip())
        m=re.match(r'slow read (\d+): (\w+) (\w+) (\d+) (\w+) (\w+) (\w+)',l)
        if m:
            if m[2]=='rom': rd[int(m[1])][where(int(m[3],16))]+=int(m[4])
            else:
                i=rom.find(struct.pack('<3I',*(int(m[k],16) for k in (5,6,7)))); rd[int(m[1])][where(i) if i>=0 else '?']+=int(m[4])
    for k in sorted(fr): print('%s frame %d: %d ms, %s; read: %s'%(f.split('/')[-1][:-4],k,*fr[k],', '.join('%s %d KB'%(n,b>>10) for n,b in rd[k].most_common(6)) or '-'))
