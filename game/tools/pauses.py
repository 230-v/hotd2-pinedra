"""pauses.py: the coverage runs' frames over 50 ms after the title, by what was on the screen then (black, or how much of it is lit) and what was read"""
import re,glob,sys,collections
sys.path.insert(0,'tools'); import slow
G=collections.defaultdict(list)
for f in glob.glob('out/cov/*.log'):
    log=open(f,errors='replace').read(); n=f[8:-4]
    rd=collections.defaultdict(set)
    for fr,k,at,h in re.findall(r'slow read (\d+): (\w+) (\w+) \d+ (\w+ \w+ \w+)',log):
        i=int(at,16) if k=='rom' else slow.rom.find(slow.struct.pack('<3I',*(int(x,16) for x in h.split()))); rd[int(fr)].add(slow.where(i) if i>=0 else '?')
    for fr,ms in re.findall(r'slow frame (\d+): (\d+) ms',log):
        try: b=open('out/cov/%s/vr2shot_%s.raw'%(n,fr),'rb').read(); lit=100*sum(1 for i in range(0,len(b),4*97) if max(b[i:i+3])>24)//(len(b)//388+1)
        except OSError: lit=None
        r=rd[int(fr)]; key='stage' if any(x.endswith('.TEX') and x[:4] not in('ZCNT','ZMAN') for x in r) and int(fr)>1100 else 'mission screen' if any('ZINT' in x for x in r) else 'machine' if any('1C.' in x for x in r) else 'continue' if any('ZCNT' in x for x in r) else 'select' if any('SEL' in x for x in r) else 'code block' if any('.BIN' in x for x in r) else 'start' if fr=='1' else 'title' if any('LOGO' in x for x in r) else 'other: '+','.join(sorted(r))[:40]
        G[key].append((int(ms),lit,n,int(fr)))
for k,v in sorted(G.items(),key=lambda x:-max(x[1])[0]):
    L=[x[1] for x in v if x[1] is not None]; print('%s: %d times, %d-%d ms; screen lit %s %%; e.g. %s frame %d'%(k,len(v),min(v)[0],max(v)[0],'%d-%d'%(min(L),max(L)) if L else '?',v[0][2],v[0][3]))
