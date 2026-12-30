import glob,re,sys
from PIL import Image
k=lambda f:int(re.findall(r"\d+",f.split("/")[-1])[0])
d=sys.argv[1];W,H=213,160
for name,pat in(("sheet","/tadump_*.ppm"),("sheet_model","/model/fc_*_model.png")):
    fs=sorted(glob.glob(d+pat),key=k)
    if not fs: print("none",pat); continue
    s=Image.new("RGB",(W*8,H*((len(fs)+7)//8)))
    for i,f in enumerate(fs): s.paste(Image.open(f).convert("RGB").resize((W,H)),(W*(i%8),H*(i//8)))
    s.save(d+"/"+name+".png"); print(name,len(fs))
