"""pace.py NAME [FROM TO]: a run with PND_EVLOG (out/NAME.ev): V-blanks from one picture to the next (a new one starts right after a V-blank), and where one took two or more,
whether the core was still drawing the last (over 16.4 ms) or the game's lists were not ready"""
import sys,struct,collections
n=sys.argv[1]; lo,hi=(int(sys.argv[2]),int(sys.argv[3])) if len(sys.argv)>3 else (3650,10**9)
d=open('out/%s.ev'%n,'rb').read(); E=[e for e in struct.iter_unpack('<IIHH',d[:len(d)//12*12]) if lo<=e[0]<hi]
S=[]; cur=None
for f,us,w,a in E:
    if w==1: cur=[f,us,None,None]; S.append(cur)
    elif w==15 and cur and cur[2] is None: cur[2]=us
    elif w==3 and cur: cur[3]=us                      # the last list's end: the next picture's lists are ready
G=[(p[0],((q[1]-p[1])%2**32)/1000,(p[2]-p[1])/1000 if p[2] else 99,(p[3]-p[1])/1000 if p[3] else 99) for p,q in zip(S,S[1:])]
O=sorted(a*128/133333 for f,us,w,a in E if w==23)      # the core's own count of its drawing time
if O: print("the core's own count, ms: median %.1f 90%% %.1f 99%% %.1f"%(O[len(O)//2],O[len(O)*9//10],O[len(O)*99//100]))
def show(name,g):
    if not g: return
    c=sorted(x[2] for x in g); l=sorted(x[3] for x in g); late=[x for x in g if x[1]>25]
    core=sum(x[2]>16.4 for x in late); game=sum(x[3]>16.4 for x in late); both=sum(x[2]>16.4 and x[3]>16.4 for x in late)
    print('%-12s %5d pictures %.1f a second; late %4.1f %% (core %d, game %d, both %d, neither %d) | core ms median %.1f 90%% %.1f 99%% %.1f | lists ready median %.1f 90%% %.1f 99%% %.1f'%(name,len(g),1000*len(g)/sum(x[1] for x in g),
      100*len(late)/len(g),core-both,game-both,both,len(late)-core-game+both,c[len(c)//2],c[len(c)*9//10],c[len(c)*99//100],l[len(l)//2],l[len(l)*9//10],l[len(l)*99//100]))
show('all',G); a=G[0][0]
while a<G[-1][0]: show('%d'%a,[g for g in G if a<=g[0]<a+300]); a+=300
