"""dcwork.py NAME FOLDER FROM TO [FTRV]: the work per frame (instructions less the waiting loops) of renders FROM-TO that turn at least FTRV points; missed: longer than one V-blank"""
import sys,csv
for i in range(1,len(sys.argv),5):
    n,d,a,b,m=sys.argv[i:i+5]
    R=[{k:int(v) for k,v in x.items()} for x in csv.DictReader(open(d+'/frames.csv')) if x['fdiv']]
    g=[x for x in R if int(a)<=x['render']<=int(b) and x['ftrv']>=int(m)]
    w=sorted((x['instr']-x['idle'])/1e6 for x in g); q=lambda v,p:v[int(p*(len(v)-1))]
    print('%-30s %5d frames: median %.2f M, p90 %.2f, p99 %.2f, max %.2f; over one V-blank %.1f %%'%(n,len(g),q(w,.5),q(w,.9),q(w,.99),w[-1],100*sum(x['cycles']>3.5e6 for x in g)/len(g)))
    print('   '+', '.join('%s %d/%d'%(k,*(q(sorted(x[k] for x in g),p) for p in(.5,.99))) for k in('ftrv','fipr','fsca','fmac','fdiv','outside')))
