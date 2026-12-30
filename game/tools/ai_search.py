"""ai_search.py STAGE:ENEMY FIGHTS [SEEDS]: styles of the seeing player (VON_AI_P) against one opponent on the PC, many at a time; the best kept and varied"""
import sys,subprocess,re,random,os
from concurrent.futures import ThreadPoolExecutor
who,N=sys.argv[1],int(sys.argv[2]); S=int(sys.argv[3]) if len(sys.argv)>3 else 2; J=14
R=[(20,50),(8,24),(6,24),(6,40),(20,90),(0,70),(10,70),None,(0,100),(0,3),(0,100),(80,320),(0,60)]
base=[35,14,14,14,45,25,40,0,50,3,0,250,0]; random.seed(int(os.environ.get('SEED','1')))
def fight(a):
    k,p,s=a; q=list(p); q[7]=s; n=f'S{k}_{s}'
    subprocess.run(['tools/ai_pc.sh',n,','.join(map(str,q)),who,'125'],env=dict(os.environ,FAST='1',ROUNDS='1'),capture_output=True)
    m=re.search(r'mine (\d+) of (\d+), his (\d+) of (\d+), (\d+) frames',open(f'out/ai/{n}.log',errors='replace').read())
    if not m: return None
    a,b,c,d,e=map(int,m.groups()); return a/b-c/d,a/b,c/d,e
def vary(p):
    p=list(p)
    for i in random.sample([i for i in range(13) if i!=7],random.choice((2,3,4))): p[i]=random.randint(*R[i])
    return p
seen=[]; k=0
with ThreadPoolExecutor(J) as ex:
    while k*S<N:
        g=[]
        for _ in range(J//S):
            if not k: p=base
            elif k<2*(J//S): p=[base[7] if r is None else random.randint(*r) for r in R]
            else: p=vary(random.choice(sorted(seen,key=lambda x:-x[0])[:4])[1])
            g.append((k,p)); k+=1
        r=list(ex.map(fight,[(i,p,s+1) for i,p in g for s in range(S)]))
        for j,(i,p) in enumerate(g):
            q=[x for x in r[j*S:j*S+S] if x]
            if q: seen.append((sum(x[0] for x in q)/len(q),p,[f'{x[1]:.2f}/{x[2]:.2f}' for x in q]))
        b=max(seen,key=lambda x:x[0]); print(k*S,'best %.2f'%b[0],b[1],b[2],flush=True)
for x in sorted(seen,key=lambda x:-x[0])[:6]+sorted(seen,key=lambda x:x[0])[:2]: print('%.2f'%x[0],x[1],x[2])
