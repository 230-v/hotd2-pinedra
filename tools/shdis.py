"""shdis.py RAM.bin ADDRESS COUNT ...: SH-4 code of a RAM snapshot, plainly (0x8C000000 = the file's start)"""
import struct,sys
r=open(sys.argv[1],'rb').read(); K=len(r)-1
def fp(o):                                      # the floating-point unit's (sz and pr as after fschg/fpchg: not known here, so plain names)
    n=o>>8&15; m=o>>4&15; d=o&15
    if d<13 or d==14:
        t={0:'fadd fr%d,fr%d',1:'fsub fr%d,fr%d',2:'fmul fr%d,fr%d',3:'fdiv fr%d,fr%d',4:'fcmp/eq fr%d,fr%d',5:'fcmp/gt fr%d,fr%d',6:'fmov.s @(r0,r%d),fr%d',8:'fmov.s @r%d,fr%d',9:'fmov.s @r%d+,fr%d',12:'fmov fr%d,fr%d',14:'fmac fr0,fr%d,fr%d'}
        if d in t: return t[d]%(m,n)
        return {7:'fmov.s fr%d,@(r0,r%d)',10:'fmov.s fr%d,@r%d',11:'fmov.s fr%d,@-r%d'}[d]%(m,n)
    if d==13:
        if o==0xf3fd: return 'fschg'
        if o==0xfbfd: return 'frchg'
        if m==15 and n&3==1: return 'ftrv xmtrx,fv%d'%(n&12)
        if m==14: return 'fipr fv%d,fv%d'%((n&3)*4,n&12)
        return {0:'fsts fpul,fr%d',1:'flds fr%d,fpul',2:'float fpul,fr%d',3:'ftrc fr%d,fpul',4:'fneg fr%d',5:'fabs fr%d',6:'fsqrt fr%d',7:'fsrra fr%d',8:'fldi0 fr%d',9:'fldi1 fr%d',15:'fsca fpul,dr%d'}.get(m,'.fp%x fr%%d'%m)%n
    return '.word %04x'%o
def more(o):                                    # those the plain list leaves out
    N=o>>8&15; M=o>>4&15; h=o>>12; d=o&15
    if h==0xf: return fp(o)
    if h==0 and d==7: return 'mul.l r%d,r%d'%(M,N)
    if h==0 and o&255 in(0x83,0xc3,0x29,0x1a,0x5a): return {0x83:'pref @r%d',0xc3:'movca.l r0,@r%d',0x29:'movt r%d',0x1a:'sts macl,r%d',0x5a:'sts fpul,r%d'}[o&255]%N
    if h==4 and d in(12,13): return ('shad','shld')[d-12]+' r%d,r%d'%(M,N)
    if h==4 and o&255 in(0x5a,0x28,0x29,0x10,0x11,0x15,4,5,0x24,0x25,0x6a,0x66,0x21): return {0x5a:'lds r%d,fpul',0x28:'shll16 r%d',0x29:'shlr16 r%d',0x10:'dt r%d',0x11:'cmp/pz r%d',0x15:'cmp/pl r%d',0x04:'rotl r%d',0x05:'rotr r%d',0x24:'rotcl r%d',0x25:'rotcr r%d',0x6a:'lds r%d,fpscr',0x66:'lds.l @r%d+,fpscr',0x21:'shar r%d'}[o&255]%N
    if h==3 and d==14: return 'addc r%d,r%d'%(M,N)
def dis(a,n):
    for i in range(n):
        p=a+2*i; o=struct.unpack_from('<H',r,p&K)[0]; N=o>>8&15; M=o>>4&15; d=o&15; s='.word %04x'%o; h=o>>12
        if h==0xd: t=(p&~3)+4+(o&255)*4; s='mov.l @%08x,r%d ; %08x'%(t,N,struct.unpack_from('<I',r,t&K)[0])
        elif h==9: t=p+4+(o&255)*2; s='mov.w @%08x,r%d ; %04x'%(t,N,struct.unpack_from('<H',r,t&K)[0])
        elif h==0xe: s='mov #%d,r%d'%((o&255)-(256 if o&128 else 0),N)
        elif h==7: s='add #%d,r%d'%((o&255)-(256 if o&128 else 0),N)
        elif h==6: s=['mov.b @r%d,r%d','mov.w @r%d,r%d','mov.l @r%d,r%d','mov r%d,r%d','mov.b @r%d+,r%d','mov.w @r%d+,r%d','mov.l @r%d+,r%d','not r%d,r%d','swap.b r%d,r%d','swap.w r%d,r%d','negc r%d,r%d','neg r%d,r%d','extu.b r%d,r%d','extu.w r%d,r%d','exts.b r%d,r%d','exts.w r%d,r%d'][d]%(M,N)
        elif h==2 and d!=3: s=['mov.b r%d,@r%d','mov.w r%d,@r%d','mov.l r%d,@r%d','','mov.b r%d,@-r%d','mov.w r%d,@-r%d','mov.l r%d,@-r%d','div0s r%d,r%d','tst r%d,r%d','and r%d,r%d','xor r%d,r%d','or r%d,r%d','cmp/str r%d,r%d','xtrct r%d,r%d','mulu.w r%d,r%d','muls.w r%d,r%d'][d]%(M,N)
        elif h==1: s='mov.l r%d,@(%d,r%d)'%(M,d*4,N)
        elif h==5: s='mov.l @(%d,r%d),r%d'%(d*4,M,N)
        elif h==4:
            t={0x0b:'jsr @r%d',0x2b:'jmp @r%d',0x13:'stc.l gbr,@-r%d',0x22:'sts.l pr,@-r%d',0x26:'lds.l @r%d+,pr',0x33:'stc.l ssr,@-r%d',0x43:'stc.l spc,@-r%d',0x37:'ldc.l @r%d+,ssr',0x47:'ldc.l @r%d+,spc',0x17:'ldc.l @r%d+,gbr',0x0e:'ldc r%d,sr',0x2e:'ldc r%d,vbr',0x3:'stc.l sr,@-r%d',7:'ldc.l @r%d+,sr',8:'shll2 r%d',9:'shlr2 r%d',1:'shlr r%d',0x21:'shar r%d',0x19:'shlr8 r%d',0x18:'shll8 r%d',0:'shll r%d',0x10:'dt r%d',0x15:'cmp/pl r%d',0x11:'cmp/pz r%d',0x28:'shll16 r%d',0x29:'shlr16 r%d',0x2a:'lds r%d,pr'}.get(o&255)
            s=t%N if t else '.4 %04x'%o
        elif h==0:
            s={0x09:'nop',0x0b:'rts',0x2b:'rte',0x1b:'sleep'}.get(o&0xffff) or {2:'stc sr,r%d',0x12:'stc gbr,r%d',0x22:'stc vbr,r%d',0x32:'stc ssr,r%d',0x42:'stc spc,r%d',0x2a:'sts pr,r%d',0x1a:'sts macl,r%d'}.get(o&255,'.0 %04x '%o+'r%d')%N
            if d in(4,5,6): s='mov.%s r%d,@(r0,r%d)'%('bwl'[d-4],M,N)
            if d in(12,13,14): s='mov.%s @(r0,r%d),r%d'%('bwl'[d-12],M,N)
        elif h==8:
            t={9:'bt %x',11:'bf %x',13:'bt/s %x',15:'bf/s %x'}.get(N)
            s=t%(p+4+2*((o&255)-(256 if o&128 else 0))) if t else {0:'mov.b r0,@(%d,r%d)'%(d,M),1:'mov.w r0,@(%d,r%d)'%(2*d,M),4:'mov.b @(%d,r%d),r0'%(d,M),5:'mov.w @(%d,r%d),r0'%(2*d,M),8:'cmp/eq #%d,r0'%((o&255)-(256 if o&128 else 0))}.get(N,s)
        elif h in(0xa,0xb): t=o&0xfff; s=('bra' if h==0xa else 'bsr')+' %x'%(p+4+2*(t-4096 if t&2048 else t))
        elif h==0xc: s={0xc9:'and #%d,r0',0xc8:'tst #%d,r0',0xcb:'or #%d,r0',0xc7:'mova +%d'}.get(o>>8,'.c%x'%N+' %d')%(o&255)
        elif h==3: s={0:'cmp/eq',2:'cmp/hs',3:'cmp/ge',6:'cmp/hi',7:'cmp/gt',8:'sub',12:'add',4:'div1',13:'dmuls.l',5:'dmulu.l'}.get(d,'.3%x'%d)+' r%d,r%d'%(M,N)
        s=more(o) or s
        print('%08x %04x %s'%(p,o,s))
for i in range(2,len(sys.argv)-1,2): dis(int(sys.argv[i],16),int(sys.argv[i+1])); print()
