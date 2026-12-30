"""runs.py FILE.work...: select, the fight's opening and the fight of tools/cover.sh's Temjin mirror runs: work, late frames, fps"""
import sys
for f in sys.argv[1:]:
    R=[(n,a/1000,b/1000) for n,a,b in (tuple(map(int,l.split())) for l in open(f)) if a<50000]
    o=[]
    for nm,x,y in(('select',950,1190),('opening',1650,1950),('fight',1950,3300)):
        S=[(a,b) for n,a,b in R if x<=n<y]; w=sorted(a for a,b in S)
        if S: o.append('%s %.1f ms %.0f%% late %.0f fps'%(nm,w[len(w)//2],100*sum(round((a+b)/16.683)>=2 for a,b in S)/len(S),1000*len(S)/sum(a+b for a,b in S)))
    print(f,' | '.join(o))
