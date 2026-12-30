"""covsheet.py OUT COLS DIR/FRAME...: the MiSTer's saved frames in one sheet, labelled (run in vo-build)"""
import sys
from PIL import Image,ImageDraw
import os
ROOT=os.environ.get('ROOT','out/cov'); o,c,L=sys.argv[1],int(sys.argv[2]),sys.argv[3:]
s=Image.new('RGB',(400*c,300*((len(L)+c-1)//c)))
for i,x in enumerate(L):
    d,f=x.split('/')
    im=Image.frombuffer('RGB',(640,480),open(ROOT+'/%s/vr2shot_%s.raw'%(d,f),'rb').read(),'raw','BGRX',0,1).resize((400,300))
    ImageDraw.Draw(im).text((4,284),x,fill=(255,255,0)); s.paste(im,(400*(i%c),300*(i//c)))
s.save(o)
