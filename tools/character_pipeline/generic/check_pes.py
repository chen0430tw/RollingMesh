# Independent read-back of every PES file, then pose + software render
import numpy as np,struct,hashlib,zlib,io,os,sys
from pathlib import Path
from PIL import Image
NAME,FILE=os.environ['RMC_NAME'],os.environ['RMC_ID'];G=Path(os.environ['RMC_OUT']);O=G/(NAME+'PES2021')/'livecpk';M=O/(NAME+'PES2021')/'Asset/model/character'
def fpk(p):
    b=p.read_bytes();assert b[:6]==b'foxfpk' and b[7:10]==b'win' and struct.unpack_from('<I',b,10)[0]==len(b),p
    r={}
    for i in range(struct.unpack_from('<I',b,36)[0]):
        o,_,s,_,so,_,sl,_=struct.unpack_from('<8i',b,48+48*i);n=b[so:so+sl];assert b[so+sl]==0 and o%16==0 and o+s<=len(b) and hashlib.md5(n).digest()==b[80+48*i:96+48*i];r[n.decode()]=b[o:o+s]
    return r
def fmdl(f):
    h=struct.unpack_from('<4sIQQQIIIIIIQ',f);assert h[0]==b'FMDL' and h[7]+h[8]==h[9] and h[9]+h[10]==len(f)
    D={a:(c,h[7]+o) for a,c,o in(struct.unpack_from('<HHI',f,64+8*k) for k in range(h[5]))};S={a:h[9]+o for a,o,l in(struct.unpack_from('<III',f,64+8*h[5]+12*k) for k in range(h[6]))}
    assert sum(1<<k for k in D)==h[3] and sum(1<<k for k in S)==h[4]
    rd=lambda k,fm:[struct.unpack_from(fm,f,D[k][1]+i*struct.calcsize(fm)) for i in range(D[k][0])]
    st=[f[S[3]+o:S[3]+o+l].decode() for _,l,o in rd(12,'<HHI')];bn=rd(0,'<HhHHQ4f4f');bones=[(st[b[0]],np.array(b[9:12])) for b in bn]
    m=rd(3,'<BB2xHHHH4xIIQ16x');assert len(m)==1;m=m[0];g=rd(5,'<HH32H')[0];buf=[x[2] for x in rd(14,'<III4x')];n,nf=m[5],m[7]
    # layout from the declared formats, not from the writer
    mf=rd(10,'<BBBBI');vf=rd(11,'<BBH');out={};k=0
    for bi,cnt,stride,_,off in mf:
        for t,fm,o in vf[k:k+cnt]:
            dt,c={1:('<f4',3),6:('<f2',4),7:('<f2',2),8:('u1',4),9:('u1',4)}[fm];sz=np.dtype(dt).itemsize*c
            raw=np.frombuffer(f,'u1',n*stride,S[2]+buf[bi]+off).reshape(n,stride)[:,o:o+sz];out[t]=np.frombuffer(raw.tobytes(),dt).reshape(n,c).astype(float)
        k+=cnt
    tri=np.frombuffer(f,'<u2',nf,S[2]+buf[2]).reshape(-1,3).astype(int);tx=[(st[b],st[a]) for a,b in rd(6,'<HH')]
    return dict(pos=out[0],nrm=out[2][:,:3],tan=out[14],w=out[1]/255,ws=out[1].sum(1),i=np.array(g[2:])[out[7].astype(int)],loc=out[7],uv=out[8],tri=tri,bones=bones,tex=tx,flags=m[0],ng=g[1],box=rd(13,'<8f'),mat=[st[a] for a in rd(8,'<HH')[0]])
def ftex(p):
    b=p.read_bytes();_,_,fm,w,h,_,n,*_=struct.unpack_from('<4sIHHHHBB',b);im=None
    for i in range(n):
        o,u,c,ix,_,cc=struct.unpack_from('<IIIBBH',b,64+16*i);d=b''
        for k in range(cc):z,q,oo=struct.unpack_from('<HHI',b,o+8*k);y=zlib.decompress(b[o+oo:o+oo+z]);assert len(y)==q;d+=y
        assert len(d)==u==max(1,((w>>i)+3)//4)*max(1,((h>>i)+3)//4)*{2:8,4:16}[fm] and ix==i
        if i==0:
            t=io.BytesIO();Image.new('RGBA' if fm==4 else 'RGB',(w,h)).save(t,'DDS',pixel_format={2:'DXT1',4:'DXT5'}[fm]);im=Image.open(io.BytesIO(t.getvalue()[:128]+d));im.load()
    return im,(w,h,n)
bt=fpk(M/'boots/k2180/#Win/boots.fpk');fc=fpk(M/'face/real/00000/#Win/face.fpk');print('fpk',{k:len(v) for k,v in(bt|fc).items()},'fpkd',[len(p.read_bytes()) for p in M.rglob('*.fpkd')])
d=fmdl(bt['boots.fmdl']);im,info=ftex(M/'boots/k2180/#windx11'/(FILE+'.ftex'));arm,_=ftex(M/'face/real/00000/sourceimages/#windx11/arm_bsm.ftex')
for a,b in d['tex'][:1]:assert (O/(NAME+'PES2021')/a.replace('/Assets/pes16/','Asset/').lstrip('/')/'#windx11'/b.replace('.dds','.ftex')).exists(),a
p=d['pos'][d['tri']];n=np.cross(p[:,1]-p[:,0],p[:,2]-p[:,0]);agree=((n*d['nrm'][d['tri']].mean(1)).sum(1)>0).mean()
print('texture',info,'arm alpha max',np.asarray(arm.convert('RGBA'))[...,3].max(),'| verts',len(d['pos']),'tris',len(d['tri']),'tri max',d['tri'].max(),'| weights',d['ws'].min(),d['ws'].max(),'local index max',d['loc'].max(),'<',d['ng'],'| normals',np.linalg.norm(d['nrm'],axis=1).min().round(3),'tangent.normal',abs((d['nrm']*d['tan'][:,:3]).sum(1)).max().round(3),'| winding (reference pack 0.0)',agree.round(3),d['mat'],d['flags'])
b=bt['boots.skl'];nb=struct.unpack_from('<I',b,4)[0];sk={}
for i in range(nb):
    o,pa=struct.unpack_from('<Ii',b,12+56*i);sk[b[o:b.index(0,o)].decode()]=(pa,np.array(struct.unpack_from('<12f',b,20+56*i)).reshape(3,4)[:,3])
names=list(sk);print('skl/fmdl joints differ',max(abs(sk[a][1]-q).max() for a,q in d['bones']),len(sk),'finite',all(np.isfinite(d[k]).all() for k in('pos','nrm','tan','uv')))
for f in(O/(NAME+'PES2021-HideKit')).rglob('*.fmdl'):
    e=fmdl(f.read_bytes());assert len(e['tri'])==1 and np.ptp(e['pos'],0).max()==0
print('stubs ok',sum(1 for _ in O.rglob('nocloth/#Win/*.fmdl')))
kids={a:names[v[0]] if v[0]>=0 else None for a,v in sk.items()};kids.update(sk_belly='dsk_hip',dsk_toe_l='sk_foot_l',dsk_toe_r='sk_foot_r')
def R(ax,t):
    a=np.array(ax,float);a/=np.linalg.norm(a);k=np.array([[0,-a[2],a[1]],[a[2],0,-a[0]],[-a[1],a[0],0]]);return np.eye(3)+np.sin(t)*k+(1-np.cos(t))*k@k
def pose(r):
    W={}
    def go(b):
        if b not in W:
            q=sk[b][1];P=go(kids[b]) if kids[b] else (np.eye(3),np.zeros(3));m=r.get(b,np.eye(3));W[b]=(P[0]@m,P[0]@(q-m@q)+P[1])
        return W[b]
    L=np.array([go(a)[0] for a,_ in d['bones']]);T=np.array([go(a)[1] for a,_ in d['bones']])
    return np.einsum('vk,vkij,vj->vi',d['w'],L[d['i']],d['pos'])+np.einsum('vk,vkj->vj',d['w'],T[d['i']]),np.einsum('vk,vkij,vj->vi',d['w'],L[d['i']],d['nrm'])
tex=np.asarray(im.convert('RGB').resize((1024,1024)));up=np.array([0,1.,0])
def draw(P,N,view,S=620):
    r=np.array(view,float);r/=np.linalg.norm(r);f=np.cross(r,up);s=S/2.1
    x=(P@r)*s+S/2;y=S*.97-(P@up)*s;z=P@f;im=np.full((S,S,3),(96,140,92),np.uint8);Z=np.full((S,S),-9.);L=.45*f+.3*r+.7*up;L/=np.linalg.norm(L);sh=.6+.4*np.clip(N@L,0,1)
    for t in d['tri']:
        X,Y=x[t],y[t];a=(X[1]-X[0])*(Y[2]-Y[0])-(X[2]-X[0])*(Y[1]-Y[0])
        if abs(a)<1e-9:continue
        x0,x1,y0,y1=max(int(X.min()),0),min(int(X.max())+1,S-1),max(int(Y.min()),0),min(int(Y.max())+1,S-1)
        if x1<x0 or y1<y0:continue
        gx,gy=np.meshgrid(np.arange(x0,x1+1)+.5,np.arange(y0,y1+1)+.5);b=((gx-X[0])*(Y[2]-Y[0])-(X[2]-X[0])*(gy-Y[0]))/a;c=((X[1]-X[0])*(gy-Y[0])-(gx-X[0])*(Y[1]-Y[0]))/a;k=1-b-c;zz=k*z[t[0]]+b*z[t[1]]+c*z[t[2]]
        q=Z[y0:y1+1,x0:x1+1];m=(b>=0)&(c>=0)&(k>=0)&(zz>q)
        if not m.any():continue
        q[m]=zz[m];uv=(k[...,None]*d['uv'][t[0]]+b[...,None]*d['uv'][t[1]]+c[...,None]*d['uv'][t[2]])[m]%1
        im[y0:y1+1,x0:x1+1][m]=tex[(uv[:,1]*1023).astype(int),(uv[:,0]*1023).astype(int)]*((k*sh[t[0]]+b*sh[t[1]]+c*sh[t[2]])[m])[:,None]
    return im
X=(1,0,0);Zx=(0,0,1);down=lambda s,a:R(Zx,-s*a)
run={'sk_thigh_l':R(X,-.9),'sk_leg_l':R(X,1.1),'sk_thigh_r':R(X,.45),'sk_leg_r':R(X,.9),'sk_upperarm_l':R(X,.6)@down(1,.5),'sk_upperarm_r':R(X,-.6)@down(-1,.5),'sk_forearm_l':R(X,-1.2),'sk_forearm_r':R(X,-1.2),'sk_belly':R(X,.12)}
kick={'sk_thigh_r':R(X,-1.2),'sk_leg_r':R(X,.15),'sk_thigh_l':R(X,.1),'sk_leg_l':R(X,.2),'sk_upperarm_l':R(X,-.7),'sk_upperarm_r':R(X,.7),'sk_belly':R(X,-.1)}
P0=pose({})
print('bind error %.1e'%abs(P0[0]-d['pos']).max())
im=np.hstack([draw(*P0,X),draw(*pose(run),X),draw(*pose(run),(.3,0,-1)),draw(*pose(kick),(.6,0,-1))]);Image.fromarray(im).save(G/(NAME+'PES2021-check.png'))
