"""ppmsheet.py OUT.png COLUMNS PICTURE.ppm...: small copies side by side (every second pixel)"""
import sys,zlib,struct
c=lambda t,b:struct.pack('>I',len(b))+t+b+struct.pack('>I',zlib.crc32(t+b)); P=[]
def load(f):
    d=open(f,'rb').read(); t=[]; i=0
    while len(t)<4:
        while d[i:i+1].isspace(): i+=1
        j=i
        while not d[j:j+1].isspace(): j+=1
        t.append(d[i:j]); i=j
    return int(t[1]),int(t[2]),d[i+1:]
P=[load(f) for f in sys.argv[3:]]; n=int(sys.argv[2]); w,h=P[0][0]//2,P[0][1]//2; o=bytearray()
for r in range(0,len(P),n):
    row=P[r:r+n]
    for y in range(h):
        o.append(0)
        for k in range(n):
            if k<len(row) and row[k][0]//2==w and row[k][1]//2>=h:
                W,_,d=row[k]; l=d[y*2*W*3:(y*2+1)*W*3]; x=bytearray(w*3)
                for q in range(3): x[q::3]=l[q::6][:w]
                o+=x
            else: o+=bytes(w*3)
open(sys.argv[1],'wb').write(b'\x89PNG\r\n\x1a\n'+c(b'IHDR',struct.pack('>IIBBBBB',w*n,h*((len(P)+n-1)//n),8,2,0,0,0))+c(b'IDAT',zlib.compress(bytes(o)))+c(b'IEND',b''))
