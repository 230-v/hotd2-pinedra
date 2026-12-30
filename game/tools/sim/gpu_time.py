"""gpu_time.py V.bin [N]: on the MiSTer with the core loaded and nothing using it: each frame of gpu_variants.py's drawn N times, the core's own clocks; the pictures to N.raw"""
import sys,struct,os
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import selftest as T
b=T.Bundle(sys.argv[1]); n=int(sys.argv[2]) if len(sys.argv)>2 else 5; p=T.Phys(); c=b.h['ctrl']
assert T.identity(p,c)[0]==T.TAG,'no core'
mhz=T.clock_of(p,c); print('core %.1f MHz'%mhz,flush=True); written={}
for k,f in enumerate(b.h['frames']):
    r=[]
    for _ in range(n):
        bad,cy,note=T.draw(p,b,f,written)
        if bad is None: print(f['name'],note); sys.exit(1)
        r.append(cy/mhz/1000)
    fb,w,h,st=f['fb']; open('/tmp/gt/%d.raw'%k,'wb').write(p.read(fb,st*h))
    print('%-32s %.2f ms (%.2f-%.2f)  tiles other than the model of the first: %d %s'%(f['name'],sorted(r)[n//2],min(r),max(r),len(bad),note or ''),flush=True)
