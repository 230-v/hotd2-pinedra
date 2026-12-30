#!/bin/sh
# ab.sh TIMES SECONDS "VAR=a" "VAR=b": chapter 1 from its start with one setting and the other in turn on the MiSTer (runs differ by themselves, one of each says little): late pictures of each run after picture 1700
cd "$(dirname "$0")/.."; M=../game/tools/m; $M 'cat > /tmp/aim_test.txt' < tests/shooting.txt
for t in $(seq 1 $1); do for v in "$3" "$4"; do n=ab_$(echo $v | tr -c 'A-Za-z0-9\n' _)_$t
  ./mister.sh $n HOTD_STAGE=1 HOTD_CHEATS=1 AIM_TEST=/tmp/aim_test.txt PND_EVLOG=/tmp/ev.bin $v -- --vmu /tmp/hotvmu --seconds $2 --keys "400:S,800:S,1200:S" > /dev/null 2>&1
  $M 'cat /tmp/ev.bin' > out/$n.ev; python3 - $n <<'P'
import struct,sys
from collections import Counter
d=open('out/%s.ev'%sys.argv[1],'rb').read(); P=[(f,us) for f,us,w,a in struct.iter_unpack('<IIHH',d[:len(d)//12*12]) if w==1 and f>=1700]
L=[p[0] for p,q in zip(P,P[1:]) if ((q[1]-p[1])%2**32)>25000]; print(sys.argv[1],'pictures',len(P),'late',len(L),'every 300th',sum(x%300==299 for x in L),[(k,v) for k,v in sorted(Counter(x//100*100 for x in L).items()) if v>3],flush=True)
P
done; done
