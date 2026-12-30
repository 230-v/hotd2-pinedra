#!/bin/sh
# shots_m.sh: the frames bench.sh captured (PND_VR2_SHOT) from the MiSTer: out/m.png
cd "$(dirname "$0")/.."; mkdir -p out/sh; rm -f out/sh/vr2shot_*.raw
"$PWD/tools/m" 'cd /media/fat/games/virtualon/shots; tar -cf - vr2shot_*.raw; rm -f vr2shot_*.raw' | tar -xf - -C out/sh
podman run --rm --security-opt label=disable -v $PWD:/w -w /w vo-build python3 -c "
import glob,re
from PIL import Image
fs=sorted(glob.glob('out/sh/vr2shot_*.raw'),key=lambda f:int(re.findall(r'_(\d+)',f)[0]))[:8]
s=Image.new('RGB',(480*4,360*((len(fs)+3)//4)))
for i,f in enumerate(fs): s.paste(Image.frombuffer('RGB',(640,480),open(f,'rb').read(),'raw','BGRX',0,1).resize((480,360)),(480*(i%4),360*(i//4)))
s.save('out/m.png')"
