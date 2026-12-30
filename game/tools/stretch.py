"""stretch.py NAME...: demo.sh's or bench.sh's runs side by side: median and 90 % work (ms) by 250 frames"""
import sys
D=[[tuple(map(int,l.split())) for l in open('out/%s.work'%n)] for n in sys.argv[1:]]
for lo in range(0,max(map(len,D)),250):
    o='%6d'%lo
    for R in D:
        w=sorted(b/1000 for a,b,c in R if lo<=a<lo+250); n=len(w)
        o+='  %5.1f %5.1f over16 %3d'%(w[n//2],w[n*9//10],sum(x>16 for x in w)) if n else ' '*24
    print(o)
