"""shares.py NAME FROM TO...: the game thread's samples in groups (PND_PROF_GAME=1 runs, or older ones), of out/NAME.prof"""
import sys,struct,bisect,collections
G={'points':'points','von_k_024780':'points','sa_fsrra':'fsrra','tr_0c024780':'points','tr_0c024880':'points','tr_0c024950':'points','tr_0c024df4':'points',
'von_k_025360':'strips in view','out_send':'strips in view','tr_0c025360':'strips in view','tr_0c0250fe':'strips in view','tr_0c025060':'strips in view','tr_0c024fa0':'strips in view',
'von_k_025cf0':'strips cut','cut_strips':'strips cut','tr_0c025cf0':'strips cut','tr_0c0259a0':'strips cut','tr_0c0259d8':'strips cut','tr_0c025b02':'strips cut','tr_0c0250ee':'strips cut','tr_0c025040':'strips cut',
'strips':'strips in view','pnd_vr2_ta_wrote':'strips in view','pnd_vr2_ta_next':'strips in view','send_later':'handing over','von_put':'handing over','behind':'handing over','later':'handing over','von_job_send':'handing over','room':'handing over','pnd_models_wait':'waiting for the worker'}
pcs=[];nm=[]
for l in open('out/arm.nm'):
    p=l.split()
    if len(p)==3 and p[1] in 'tTwW' and not p[2].startswith('$'): pcs.append(int(p[0],16)&~1); nm.append(p[2])
n=sys.argv[1]
for a,b in zip(map(int,sys.argv[2::2]),map(int,sys.argv[3::2])):
    c=collections.Counter(); fr=set()
    for pc,f,t,lr in struct.iter_unpack('<4I',open('out/%s.prof'%n,'rb').read()):
        k=f&0x3FFFFFFF
        if a<=k<b and f>>31 and not f>>30&1:
            i=bisect.bisect_right(pcs,pc)-1; s=nm[i] if i>=0 and pc<0x20000000 else 'kernel'
            c[G.get(s,'the rest')]+=1; fr.add(k)
    T=sum(c.values()); print('%s frames %d-%d: %d samples, %.1f a frame: '%(n,a,b,T,T/max(1,len(fr)))+', '.join('%s %.1f %%'%(k,100*v/T) for k,v in c.most_common()))
