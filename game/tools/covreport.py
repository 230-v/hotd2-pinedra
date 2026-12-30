"""covreport.py: the coverage runs of tools/cover.sh (out/cov) as a table: machine, stage, opponent, the end, late frames, pauses
in the fight, interpreted instructions; a pause is in the fight when it lies between the stage's loading and the next one's"""
import re,os,glob,sys
sys.path.insert(0,'tools'); import hitch,slow
ST={0:'Sanctuary (sanc_o)',1:'Abandoned Quarry (dokutu)',4:'Storage Depot (factory)',5:'Undersea Plant (water)',6:'Ascent Corridor (duct)',7:'Airport',8:'Floating Carrier',9:'Sanctuary (sanc_b)',10:'Distorted Shrine (penalty)',12:'Autobahn',13:'Water Front (yakei)',14:'Death Trap',15:'Space Dock (vo1dock)',17:'Space Station (ssstage)',18:'Space Dock (dockdc)',19:'Unholy Cathedral (cath)',20:'Tangram\'s (final)'}
VR='Dordray,Bal-Bados,Cypher,Grys-Vok,Apharmd B,Bal (bks),Raiden,Temjin,Fei-Yen Kn,Angelan,Specineff,Apharmd S,Apharmd C,Stein-Vok,10/80 Special,Ajim,Bal (bbs),Bradtos,Tangram'.split(',')
print('| player | stage | opponent | ended | fight frames | work median / 99 % ms | late: first 5 s | late: after | pauses > 50 ms in the fight | interpreted a frame |\n|---|---|---|---|---|---|---|---|---|---|')
for l in open('out/cover.txt'):
    m=re.match(r'(\S+): .*ended with (\S+);',l)
    if not m: print('| %s | ??? %s |'%(l.split(':')[0],l.strip())); continue
    n,e=m[1],m[2]; k=re.match(r'(.*)_s(\w+)_e(\w+)$',n); who=k[1] if k else n
    log=open('out/cov/%s.log'%n,errors='replace').read()
    tex=sorted({(int(f),slow.where(slow.rom.find(slow.struct.pack('<3I',*(int(x,16) for x in h.split()))))) for f,h in re.findall(r'slow read (\d+): ram \w+ \d+ (\w+ \w+ \w+)',log)})
    load=[f for f,x in tex if x.endswith('.TEX') and f>1100 and x[:5] not in('ZCNTM','ZMAN.')]
    R=hitch.rows(n)
    a=load[0]+5 if load else 1700
    b=[f for f in load if f>a+100]; b=b[0]-240 if b else 10**9
    shots={int(re.findall(r'_(\d+)',x)[0]) for x in glob.glob('out/cov/%s/*.raw'%n)}
    skip=lambda f: any(abs(f-s)<=2 for s in shots) or f%1500 in (0,1,1499)
    F=[r for r in R if a<r[0]<b and not skip(r[0])]
    if not F: print('| %s | no fight | | %s |'%(who,e)); continue
    L=lambda q:sum(round((x+y)/16.683)>=2 for _,x,y in q)
    A=[r for r in F if r[0]<a+300]; B=[r for r in F if r[0]>=a+300]; w=sorted(x for _,x,_ in F)
    P=[r for r in F if r[1]>50]
    it=re.findall(r'of them (\d+) a frame',log)
    end='ok' if e=='0' else 'CODE '+e
    print('| %s | %s | %s | %s | %d | %.1f / %.1f | %d of %d | %d of %d (%.1f %%) | %s | %s |'%(who,ST.get(int(k[2],16),'?') if k else '-',VR[int(k[3],16)] if k else '-',end,len(F),w[len(w)//2],w[len(w)*99//100],L(A),len(A),L(B),len(B),100*L(B)/max(1,len(B)),', '.join('%d: %.0f ms'%(f,x) for f,x,_ in P) or 'none',it[-1] if it else '?'))
