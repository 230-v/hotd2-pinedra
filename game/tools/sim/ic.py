import sys,bisect,collections,re
L=sorted((int(p[0],16)&~1,p[2]) for p in (l.split() for l in open('out/arm.nm')) if len(p)==3 and p[2][0]!='$'); A=[x for x,_ in L]
e=collections.Counter(); m=collections.Counter(); ln=collections.Counter(); I=collections.Counter(); nc=collections.Counter()
F=open(sys.argv[1]); ins=int(F.readline().split()[1])
for l in F:
    a,x,y,q=l.split(); s=L[bisect.bisect_right(A,int(a,16)+31)-1][1]; e[s]+=int(x); m[s]+=int(y); ln[s]+=1; I[s]+=int(q)
def z(s):
    k=re.match(r'tr_(b\w+_)?(0c\w+)',s)
    return 'host' if not k else 'block' if k[1] else '3D' if 0x0c023800<=int(k[2],16)<0x0c026000 else 'resident'
G=collections.defaultdict(lambda:[0,0,0,0])
for s in e:
    g=G[z(s)]; g[0]+=I[s]; g[1]+=m[s]; g[2]+=ln[s]; g[3]+=e[s]
N=300
print(f'a frame: {ins/N/1e6:.2f} M instructions, {sum(m.values())/N/1e3:.0f} K lines missed; about {(ins/1.0+sum(m.values())*28)/N/1e6:.1f} M cycles by the simplest model')
for k,(a,b,c,d) in sorted(G.items(),key=lambda t:-t[1][0]): print(f'  {k:9} {a/N/1e6:6.2f} M instructions, {b/N/1e3:5.0f} K lines missed, {c*32//1024} KB touched')
print('instructions a frame, K:', ' '.join(f'{s}:{n/N/1e3:.0f}' for s,n in I.most_common(70)))
