"""sheet.py NAME OUT.png: a run's pictures (out/NAME/*.raw) on one sheet"""
import sys,glob
from PIL import Image,ImageDraw
F=sorted(glob.glob('out/%s/*.raw'%sys.argv[1]),key=lambda f:int(f.split('_')[-1][:-4]))[:16]
W=Image.new('RGB',(1600,300*((len(F)+3)//4) or 300)); D=ImageDraw.Draw(W)
for i,f in enumerate(F):
    b=open(f,'rb').read(); W.paste(Image.frombuffer('RGBA',(640,480),b[:1228800],'raw','BGRA',0,1).convert('RGB').resize((400,300)),(i%4*400,i//4*300)); D.text((i%4*400+5,i//4*300+5),f.split('_')[-1][:-4],fill=(255,255,0))
W.save(sys.argv[2])
