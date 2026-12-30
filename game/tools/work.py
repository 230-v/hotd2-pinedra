"""work.py FILE: PND_WORK's frames: the game thread's work in ms, by stretches of the scripted play"""
import sys
R=[tuple(map(int,l.split())) for l in open(sys.argv[1])]
for n,a,b in (('title',500,900),('select',950,1300),('fight 1',1650,1900),('fight 2',1900,2150),('fight 3',2150,2400)):
    w=sorted(x[1]/1000 for x in R if a<=x[0]<b)
    if w: print(f'{n:8} median {w[len(w)//2]:5.1f} ms, 90 % under {w[len(w)*9//10]:5.1f}, over 16 ms {sum(x>16 for x in w)} of {len(w)}')
