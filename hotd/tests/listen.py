"""listen.py FILE: a recording by PND_WAV (16-bit stereo, 44100 Hz): loudness each 2 s, gaps (2 to 400 ms of near silence between loud 50 ms), jumps from one sample to the next, clipping"""
import sys,math
from array import array
a=array('h',open(sys.argv[1],'rb').read()); L=a[0::2]; R=a[1::2]; n=len(L); SR=44100
W=88                                                 # 2 ms
E=[max(max(L[i:i+W]),-min(L[i:i+W]),max(R[i:i+W]),-min(R[i:i+W])) for i in range(0,n-W,W)]
print('%.1f s, peak %d, clipped samples %d'%(n/SR,max(E),sum(x>=32767 or x<=-32768 for x in a)))
print('loudness each 2 s:',' '.join(str(int(sum(E[i:i+1000])/1000)) for i in range(0,len(E),1000)))
g=[]; i=0
while i<len(E):
    if E[i]<=12:
        j=i
        while j<len(E) and E[j]<=12: j+=1
        if j-i<=200 and i>25 and j+25<len(E) and max(E[i-3:i])>400 and max(E[j:j+3])>400: g.append((round(i*W/SR,2),(j-i)*2))
        i=j
    else: i+=1
print('gaps (s, ms):',len(g),g[:40])
J=[]
for c in (L,R):
    for i in range(2,n-2):
        d=c[i]-c[i-1]
        if (d>9000 or d<-9000) and abs(c[i-1]-c[i-2])*5<abs(d) and abs(c[i+1]-c[i])*5<abs(d): J.append(round(i/SR,2))
print('jumps:',len(J),sorted(set(J))[:40])
