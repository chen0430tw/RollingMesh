# Fox Engine writers: FMDL, FPK/FPKD, FTEX, SKL, face_diff
import numpy as np,struct,hashlib,zlib,io
from PIL import Image
pad=lambda b,n=16:b+bytes(-len(b)%n)
def fmdl(P,N,TA,uv,q,o,F,bones,Q,tex,flags,name):
    s=['']
    def sid(t):
        if t not in s:s.append(t)
        return s.index(t)
    C='/Assets/pes16/model/character/common/sourceimages/';bn=[sid(b) for b in bones];mg=sid(name);mat=sid(name+'_mat');shd,tec=sid('fox3ddf_blin'),sid('fox3DDF_Blin')
    tr=[(sid(a),sid(b)) for a,b in(tex,('dummy_nrm.dds',C),('dummy_srm.dds',C))];rl=[sid(r) for r in('Base_Tex_SRGB','NormalMap_Tex_NRM','SpecularMap_Tex_LIN')];mp=sid('MatParamIndex_0')
    bb=lambda p:struct.pack('<8f',*p.max(0),1,*p.min(0),1);boxes=[bb(P)];rec=b''
    for i,b in enumerate(bones):
        m=((o==i)&(q>0)).any(1);boxes.append(bb(P[m] if m.any() else P[:1]));rec+=struct.pack('<HhHHQ4f4f',bn[i],-1,i+1,1,0,0,0,0,0,*Q[b],1)
    n=len(P);assert n<65536 and len(bones)<=32
    b1=np.zeros(n,np.dtype([('n','<f2',4),('t','<f2',4),('w','u1',4),('i','u1',4),('u','<f2',2)]));b1['n'][:,:3]=N;b1['t']=TA;b1['w']=q;b1['i']=o;b1['u']=uv
    pb,vb,fb=pad(P.astype('<f4').tobytes()),pad(b1.tobytes()),pad(F.astype('<u2').tobytes())
    st=b'';off=b''
    for t in s:off+=struct.pack('<HHI',3,len(t.encode()),len(st));st+=t.encode()+b'\0'
    X=bytes.fromhex
    B={0:(len(bones),rec),1:(1,struct.pack('<HHhh',mg,0,-1,-1)),2:(1,struct.pack('<4xHHHH4xH14x',0,1,0,0,0)),
     3:(1,struct.pack('<BB2xHHHH4xIIQ16x',flags,0,0,0,0,n,0,len(F)*3,0)),4:(1,struct.pack('<HHHBBHHI',mat,0,0,3,1,0,3,0)),
     5:(1,struct.pack('<HH',4,len(bones))+struct.pack('<32H',*range(len(bones)),*[0]*(32-len(bones)))),6:(3,b''.join(struct.pack('<HH',*t) for t in tr)),
     7:(4,b''.join(struct.pack('<HH',r,i) for i,r in enumerate(rl))+struct.pack('<HH',mp,0)),8:(1,struct.pack('<HH',shd,tec)),9:(1,struct.pack('<BBBBHH',3,6,0,1,0,0)),
     10:(3,X('00010c0000000000')+X('01021c0100000000')+X('01031c0300000000')),11:(6,X('00010000')+X('02060000')+X('0e060800')+X('01081000')+X('07091400')+X('08071800')),
     12:(len(s),off),13:(len(boxes),b''.join(boxes)),14:(3,struct.pack('<III4x',0,len(pb),0)+struct.pack('<III4x',0,len(vb),len(pb))+struct.pack('<III4x',1,len(fb),len(pb)+len(vb))),
     16:(1,struct.pack('<Ifff',1,1,1,1)),17:(1,struct.pack('<II',0,len(F)*3)),18:(1,bytes(8)),20:(1,struct.pack('<ffffIIIi96x',0,1,1,1,0,0,0,-1))}
    s0=d0=s1=d1=b''
    for k,(c,b) in B.items():d0+=struct.pack('<HHI',k,c,len(s0));s0+=pad(b)
    for k,b in((0,bytes(16)),(1,b''),(2,pb+vb+fb),(3,st)):d1+=struct.pack('<III',k,len(s1),len(b));s1+=b
    h=64+len(d0)+len(d1);h16=h+-h%16
    return pad(struct.pack('<4sIQQQIIIIIIQ',b'FMDL',0x4001EB85,64,sum(1<<k for k in B),15,len(B),4,h16,len(s0),h16+len(s0),len(s1),0)+d0+d1)+s0+s1
def fpk(files,kind=0):
    n=len(files);names=b''.join(a.encode()+b'\0' for a,_ in files);so=48+48*n;do=len(pad(bytes(so)+names));e=d=b''
    for a,b in files:e+=struct.pack('<IIiiiiii',do+len(d),0,len(b),0,so,0,len(a),0)+hashlib.md5(a.encode()).digest();so+=len(a)+1;d+=pad(b)
    return pad(b'foxfpk'+bytes([kind])+b'win'+struct.pack('<I18xIII4x',do+len(d) if n else 48,2,n,0)+e+names)+d
def ftex(im,fmt='DXT1'):
    bs={'DXT1':8,'DXT5':16}[fmt];w,h=im.size;m=[];r=d=b''
    while True:
        x=im if min(im.size)>=4 else im.resize([max(4,k) for k in im.size],Image.NEAREST);b=io.BytesIO();x.save(b,'DDS',pixel_format=fmt)
        m.append(b.getvalue()[128:][:max(1,(im.width+3)//4)*max(1,(im.height+3)//4)*bs])
        if im.size==(1,1):break
        im=im.resize([max(1,k//2) for k in im.size],Image.BOX)
    for i,b in enumerate(m):
        c=[b[k:k+16384] for k in range(0,len(b),16384)];hd=bd=b''
        for y in c:z=zlib.compress(y,9);hd+=struct.pack('<HHI',len(z),len(y),8*len(c)+len(bd));bd+=z
        z=pad(hd+bd);r+=struct.pack('<IIIBBH',64+16*len(m)+len(d),len(b),len(z),i,0,len(c));d+=z
    return struct.pack('<4sIHHHHBBHIII32x',b'FTEX',0x4001EB85,{'DXT1':2,'DXT5':4}[fmt],w,h,1,len(m),2,0x11,1,0,9)+r+d
def skl(bones,PB):
    t=r=b'';base=12+56*len(bones)
    for b in bones:
        p=PB[b][0];r+=struct.pack('<Ii12f',base+len(t),bones.index(p) if p in bones else -1,*PB[b][1]);t+=b.encode()+b'\0'
    return pad(struct.pack('<III',12,len(bones),56)+r+t,4)
# eyes scaled to nothing, teeth moved far away; no face or hair model in the pack
face_diff=struct.pack('<4sI13f3f2I39I',b'FACE',5,*[0]*13,*[-65500]*3,33,6,*[240+16*i for i in range(33)],*[768+32*i for i in range(6)])+bytes(4+33*16)+struct.pack('<8f',0,0,0,1,1,1,0,0)*6
assert len(face_diff)==960
