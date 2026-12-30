"""sheet.py DIR FROM STEP N W H COLS OUT: a contact sheet of --screenshot-every pictures (run in vo-build)"""
import sys,glob,re
from PIL import Image
d,a,st,n,w,h,c,o=sys.argv[1],*map(int,sys.argv[2:8]),sys.argv[8]
fs=[(int(re.findall(r'(\d+)\.ppm',f)[0]),f) for f in sorted(glob.glob(d+'*.ppm'))]; fs=[x for x in fs if x[0]>=a][::st][:n]
s=Image.new('RGB',(w*c,h*((len(fs)+c-1)//c or 1)))
for i,(k,f) in enumerate(fs): s.paste(Image.open(f).resize((w,h)),(w*(i%c),h*(i//c)))
s.save(o); print([k for k,_ in fs])
