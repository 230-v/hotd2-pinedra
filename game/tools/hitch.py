"""hitch.py NAME...: in the play part of a coverage run (out/cov/NAME.work), the frames that took two V-blanks or more (work + wait; under 50 ms of work: not the loading)"""
import sys
def rows(n): return [(f,a/1000,b/1000) for f,a,b in (map(int,l.split()) for l in open(f'out/cov/{n}.work')) if f>=1700]
if __name__=='__main__':
    for n in sys.argv[1:]:
        R=[r for r in rows(n) if r[1]<50]
        if not R: print(n,'no play'); continue
        w=sorted(a for _,a,_ in R); late=[f for f,a,b in R if round((a+b)/16.683)>=2]
        runs=[]
        for f in late:
            if runs and f-runs[-1][1]<=3: runs[-1][1]=f
            else: runs.append([f,f])
        worst=max(sum(1 for f in late if s<=f<s+300) for s in range(1700,R[-1][0],50))
        print(f'{n:12} {len(R)} frames, work median {w[len(w)//2]:.1f} ms, 95% {w[len(w)*95//100]:.1f}, 99% {w[len(w)*99//100]:.1f}; late {len(late)} ({100*len(late)/len(R):.1f} %) in {len(runs)} places, worst 5 s: {worst}; load pauses {sum(r[1]>=50 for r in rows(n))}')
