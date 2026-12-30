"""where.py RAM...: where in a RAM snapshot (PND_RAM_DUMP) the code modules of PRG.AFS lie, and whether the main program is as on the disc"""
import sys
M=[open('hotd/tr/prg%d.bin'%i,'rb').read() for i in(0,1)]; t=open('hotd/tr/res.bin','rb').read()
same=lambda r,at,m: sum(r[at+k]==m[k] for k in range(0,len(m),7))/len(range(0,len(m),7))
for f in sys.argv[1:]:
    r=open(f,'rb').read(); o=[]
    for i,m in enumerate(M):
        h=r.find(m[0x1000:0x1040]); o.append((i,hex(0x8c000000+h-0x1000),round(same(r,h-0x1000,m),4)) if h>=0 else (i,None))
    print(f.split('/')[-1],o,'main program %.4f'%same(r,0x10000,t))
