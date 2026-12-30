import glob,sys
from PIL import Image
f=sorted(glob.glob(sys.argv[1]+'*.ppm'))[:int(sys.argv[3]) if len(sys.argv)>3 else 48]; W,H=213,160
s=Image.new('RGB',(W*8,H*((len(f)+7)//8)))
for i,p in enumerate(f): s.paste(Image.open(p).resize((W,H)),(W*(i%8),H*(i//8)))
s.save(sys.argv[2]); print(len(f))
