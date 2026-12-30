"""reads.py LOG: the files each frame read (VON_READS=1)"""
import sys,re; sys.argv,a=[sys.argv[0]],sys.argv[1:]; sys.path.insert(0,'tools')
import struct,slow
last={}
for l in open(a[0],errors='replace'):
    m=re.match(r'slow read (\d+): (\w+) (\w+) (\d+) (\w+) (\w+) (\w+)',l)
    if not m: continue
    i=int(m[3],16) if m[2]=='rom' else slow.rom.find(struct.pack('<3I',*(int(m[k],16) for k in (5,6,7))))
    n=slow.where(i) if i>=0 else '?'; last.setdefault(int(m[1]),[]); 
    if n not in last[int(m[1])]: last[int(m[1])].append(n)
for f in sorted(last): print(f,' '.join(last[f]))
