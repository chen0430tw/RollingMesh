# Live2D step 3: meshes, keyforms from the real 3D depth, moc3 (v4.0) + json files
import numpy as np,json,struct,itertools,os
from pathlib import Path
from PIL import Image
from scipy.spatial import cKDTree
from scipy.interpolate import PchipInterpolator
from scipy.ndimage import binary_dilation
import canon
from canon import ALICE,NAME,to_std,to_real,real_z as RZ
S=Path(os.environ['RMC_WORK'])/'l2d';OUT=Path(os.environ['RMC_OUT'])/f'{NAME}Live2D'/NAME;TEX=f'{NAME}.4096';(OUT/'motions').mkdir(parents=True,exist_ok=True);(OUT/'expressions').mkdir(exist_ok=True);(OUT/TEX).mkdir(exist_ok=True)
D=dict(np.load(S/'layers.npz'));M={r[0]:tuple(map(float,r[1:])) for r in D['meta']};T=dict(np.load(S/'split.npz'));P3=T['P'];lab=T['lab'];F3=T['F'];rad=np.radians
sm=lambda x,a,b:(lambda t:t*t*(3-2*t))(np.clip((x-a)/(b-a),0,1))
# ---- atlas
PG=4096;pages=[];uvr={}
def pack():
    sh=[] # shelves: page, y, h, x
    for n in sorted(M,key=lambda n:-D[n].shape[0]):
        h,w=D[n].shape[:2];w+=8;h+=8;c=[s for s in sh if s[2]>=h and s[3]+w<=PG and s[2]<=h*1.6+60]
        if c:s=min(c,key=lambda s:s[2])
        else:
            for p in itertools.count():
                y=max([s[1]+s[2] for s in sh if s[0]==p] or [0])
                if y+h<=PG:break
            s=[p,y,h,0];sh.append(s)
        while len(pages)<=s[0]:pages.append(np.zeros((PG,PG,4),'u1'))
        x,y=s[3]+4,s[1]+4;pages[s[0]][y:y+h-8,x:x+w-8]=D[n];uvr[n]=(s[0],x,y);s[3]+=w
pack()
for i,p in enumerate(pages):Image.fromarray(p,'RGBA').save(OUT/f'{TEX}/texture_{i:02d}.png',optimize=False,compress_level=6)
# ---- parameters
PR=[('ParamAngleX',-30,30,0,'头 左右'),('ParamAngleY',-30,30,0,'头 上下'),('ParamAngleZ',-30,30,0,'头 倾斜'),('ParamEyeLOpen',0,1,1,'左眼 开闭'),('ParamEyeLSmile',0,1,0,'左眼 笑'),('ParamEyeROpen',0,1,1,'右眼 开闭'),('ParamEyeRSmile',0,1,0,'右眼 笑'),('ParamEyeBallX',-1,1,0,'眼珠 左右'),('ParamEyeBallY',-1,1,0,'眼珠 上下'),
 ('ParamBrowLY',-1,1,0,'左眉 上下'),('ParamBrowRY',-1,1,0,'右眉 上下'),('ParamBrowLForm',-1,1,0,'左眉 怒/困'),('ParamBrowRForm',-1,1,0,'右眉 怒/困'),('ParamMouthForm',-1,1,0,'嘴 形状'),('ParamMouthOpenY',0,1,0,'嘴 开闭'),('ParamCheek',0,1,0,'脸红'),
 ('ParamBodyAngleX',-10,10,0,'身体 左右'),('ParamBodyAngleY',-10,10,0,'身体 上下'),('ParamBodyAngleZ',-10,10,0,'身体 倾斜'),('ParamBreath',0,1,0,'呼吸'),('ParamArmLA',-1,1,0,'左臂'),('ParamArmRA',-1,1,0,'右臂'),
 ('ParamHairFront',-1,1,0,'刘海 摆动'),('ParamHairAhoge',-1,1,0,'呆毛 摆动'),('ParamRibbon',-1,1,0,'丝带 摆动'),('ParamTailL1',-1,1,0,'左马尾 摆动1'),('ParamTailL2',-1,1,0,'左马尾 摆动2'),('ParamTailR1',-1,1,0,'右马尾 摆动1'),('ParamTailR2',-1,1,0,'右马尾 摆动2'),('ParamCoat',-1,1,0,'外套 摆动'),('ParamSkirt',-1,1,0,'裙子 摆动')]
NEED=dict(ParamHairAhoge='ahoge',ParamRibbon='ribbonL',ParamTailL1='tailL',ParamTailL2='tailL',ParamTailR1='tailR',ParamTailR2='tailR',ParamCoat='coatL',ParamSkirt='skirt')
if not any(n in M for n in('coatL','coatR','coatback')):NEED['ParamCoat']='-'
elif 'coatL' not in M:NEED['ParamCoat']='coatR' if 'coatR' in M else 'coatback'
PR=[p for p in PR if NEED.get(p[0],'face') in M] # only what this character has
if not ALICE:PR=[(*p[:4],p[4].replace('左马尾','后发')) for p in PR]
PN=[p[0] for p in PR];K3=lambda n:(n,(PR[PN.index(n)][1],0,PR[PN.index(n)][2]));K2=lambda n:(n,(0,1))
AX,AY=K3('ParamAngleX'),K3('ParamAngleY')
# ---- spaces: metres (x,z) -> canvas units -> body warp uv -> head warp uv
PPU,CW,CH=3000.,3000.,3920.;can=lambda p:np.c_[(p[:,0]*2000)/PPU,((1.93-p[:,1])*2000-CH/2)/PPU]
BB=(-1.,1.,-.3,2.3);HB=(-.8,.8,.85,2.05);nrmz=lambda p,b:np.c_[(p[:,0]-b[0])/(b[1]-b[0]),(b[3]-p[:,1])/(b[3]-b[2])]
def wgrid(b,rows,cols):x,z=np.meshgrid(np.linspace(b[0],b[1],cols+1),np.linspace(b[3],b[2],rows+1));return np.c_[x.ravel(),z.ravel()]
H35,H55,H75,H100,H125,H130,H135,H149=[RZ(v) for v in(.35,.55,.75,1.0,1.25,1.3,1.35,1.49)]
def body(p,ax,ay,az,br):
    x,z=p.T;s=sm(z,H35,H135);ax,ay,az=ax/10,ay/10,az/10
    x=x*(1-.035*abs(ax)*s)+ax*.030*s*np.cos(np.clip(x,-.6,.6)*np.pi/1.2);z=z+ay*.012*s;t=rad(6)*az*sm(z,H55,H125);dz=z-H75;x,z=x*np.cos(t)+dz*np.sin(t),H75+dz*np.cos(t)-x*np.sin(t)
    return np.c_[x*(1+.010*br*np.exp(-((z-H125)/.15)**2)),z+.006*br*sm(z,H100,H130)]
def tilt(p,az):t=rad(15)*az/30;x,z=p[:,0],p[:,1]-H149;return np.c_[x*np.cos(t)+z*np.sin(t),H149+z*np.cos(t)-x*np.sin(t)]
WG,HG=wgrid(BB,13,10),wgrid(HB,6,8)
warps=[('WarpBody',-1,13,10,[K3('ParamBodyAngleX'),K3('ParamBodyAngleY'),K3('ParamBodyAngleZ'),K2('ParamBreath')],lambda a,b,c,d:can(body(WG,a,b,c,d))),
       ('WarpHead',0,6,8,[('ParamAngleZ',(-30,-15,0,15,30))],lambda a:nrmz(tilt(HG,a),BB))]
# ---- depth of the real model
def depth(mask,front=True,r=.022):
    v=np.unique(F3[mask]);p=P3[v];t=cKDTree(p[:,[0,2]])
    def f(q):
        o=np.zeros(len(q));d,i=t.query(q)
        for k,(n,di,ii) in enumerate(zip(t.query_ball_point(q,r),d,i)):o[k]=(np.percentile(p[n,1],8 if front else 92) if len(n)>2 else p[ii,1])
        return o
    return f
cen=P3[F3].mean(1);lh=lab=='head';c3=T['col'][F3].mean(1);skin=lh&((c3[:,2]>.68) if ALICE else canon.skin_like(c3))&(abs(cen[:,0])<.11)&(cen[:,2]>1.49)&(cen[:,2]<1.68)&(cen[:,1]<(-.05 if ALICE else canon.J_HEAD_Y-.02))
B=lambda x,z:np.stack([(x/.1)**i*((z-1.6)/.1)**j for i in(0,2,4) for j in range(4) if i+j<6],1)
q=P3[np.unique(F3[skin])]
for _ in range(8):co=np.linalg.lstsq(B(q[:,0],q[:,2]),q[:,1],rcond=None)[0];r=q[:,1]-B(q[:,0],q[:,2])@co;q=q[abs(r)<max(2.2*np.median(abs(r)),.002)]
def yface(p):x,z=np.clip(p[:,0],-.1,.1),np.clip(p[:,1],1.50,1.68);return B(x,z)@co+np.maximum(abs(p[:,0])-.1,0)*1.0+np.maximum(p[:,1]-1.68,0)*.5
print('face depth',yface(np.array([[0,1.6],[.07,1.6],[.1,1.6],[0,1.5],[0,1.68]])).round(3))
PV=np.array([0,.012 if ALICE else canon.J_HEAD_Y+.064,RZ(1.56)])
def turn(p,y,ax,ay,k=1.): # orthographic view of the turned head
    a,b=rad(20)*ax/30*k,rad(13)*ay/30*k;p=to_real(p);x,yy,z=p[:,0]-PV[0],y-PV[1],p[:,1]-PV[2];X=x*np.cos(a)-yy*np.sin(a);Y=x*np.sin(a)+yy*np.cos(a);return np.c_[X+PV[0],z*np.cos(b)-Y*np.sin(b)+PV[2]]
def rotp(p,c,deg):t=rad(deg);d=p-c;return np.c_[d[:,0]*np.cos(t)+d[:,1]*np.sin(t),d[:,1]*np.cos(t)-d[:,0]*np.sin(t)]+c
# ---- meshes
meshes=[]
def mesh(n,part,order,dims,fn,par=1,cell=.03,full=None,depthf=None,mask=(),tex=None,opa=None,name=None):
    if (tex or n) not in M:return
    cell=cell if ALICE else cell*.62;a=D[tex or n];k,x0,z0=M[tex or n];h,w=a.shape[:2];nx,ny=full or (max(2,round(w/k/cell)),max(2,round(h/k/cell)));gx,gy=np.meshgrid(np.linspace(0,w,nx+1),np.linspace(0,h,ny+1));al=a[...,3]>5;T_=[];X,Y=np.linspace(0,w,nx+1),np.linspace(0,h,ny+1)
    for j in range(ny):
        for i in range(nx):
            if full or al[int(max(Y[j]-2,0)):int(Y[j+1])+3,int(max(X[i]-2,0)):int(X[i+1])+3].any():
                p=j*(nx+1)+i;T_+=[(p,p+1,p+nx+2),(p,p+nx+2,p+nx+1)] if (i+j)%2 else [(p,p+1,p+nx+1),(p+1,p+nx+2,p+nx+1)]
    T_=np.array(T_);u,inv=np.unique(T_,return_inverse=True);px=np.c_[gx.ravel(),gy.ravel()][u];pg,ox,oy=uvr[tex or n];uv=(px+[ox,oy])/PG;p=np.c_[x0+px[:,0]/k,z0-px[:,1]/k];tri=inv.reshape(-1,3)
    y=None
    if depthf:
        y=depthf(p);A=[set() for _ in u] # smooth over the mesh
        for t in tri:
            for i in range(3):A[t[i]]|={t[(i+1)%3],t[(i+2)%3]}
        if depthf is not yface:
            for _ in range(3):y=np.array([.4*y[i]+.6*np.mean(y[list(A[i])]) for i in range(len(y))])
    kf=[];op=[]
    for c in itertools.product(*[d[1] for d in dims[::-1]]): # the first parameter varies fastest
        c=c[::-1];q=fn(p,y,*c);kf.append(nrmz(q if par==1 else to_real(q),HB if par==1 else BB));op.append(opa(*c) if opa else 1.)
    meshes.append(dict(n=name or n,part=part,order=order,dims=dims,uv=uv,tri=tri,kf=kf,op=op,par=par,mask=mask,tex=pg))
st=lambda p,y:p
HD=lambda k=1.:(lambda p,y,ax,ay:turn(p,y,ax,ay,k))
pm=lambda *l:np.isin(lab,l)
# back hair, tails
BOT=1.93-(D['tailL'].shape[0]/M['tailL'][0]+1.93-M['tailL'][2]) if 'tailL' in M else 1.4
def longhair(p,y,t1,t2,ax,ay): # one piece: it hangs from the crown and swings more towards the tips
    t=np.clip((1.66-p[:,1])/max(1.66-BOT,.12),0,1.1);amp=min(max(1.66-BOT,.12)*.16,.055);return turn(p+np.c_[(t1*.8*t**1.6+t2*.6*t**3)*amp,0*t],np.clip(y,canon.J_HEAD_Y,canon.J_HEAD_Y+.10),ax,ay)
for s,sg in(('L',1),('R',-1)):
    if 'tail'+s not in M:continue
    root=np.array([sg*.145,1.745])
    def tail(p,y,t1,t2,ax,ay,root=root):
        t=np.clip((root[1]-p[:,1])/.62,0,1.2);w=np.clip(np.hypot(*(p-root).T)/.10,0,1)[:,None];q=p*(1-w)+rotp(p,root,-t1*6)*w;q=q+np.c_[t2*.055*t**2.2,t2*0*t];return turn(q,np.clip(y,-.02,.05),ax,ay,.75)
    mesh('tail'+s,'后发',100,[K3(f'ParamTail{s}1'),K3(f'ParamTail{s}2'),AX,AY],tail if ALICE else longhair,cell=.042,depthf=depth(pm('tail'+s)))
mesh('headback','后发',150,[AX,AY],HD(),cell=.04,depthf=lambda p,f=depth(lh&(cen[:,1]>.03) if ALICE else lh|(lab=='tailL'),False):np.minimum(f(p),.015 if ALICE else canon.J_HEAD_Y+.07))
# body
CU=canon.CFG['cut']
def swing(amp,L,par):return lambda p,y,s:p+np.c_[s*amp*np.clip((CU-p[:,1])/L,0,1.2)**1.4,0*y if y is not None else 0*p[:,0]]
if 'coatback' in M:mesh('coatback','外套',200,[K3('ParamCoat')],swing(.040,.42,0),0,.05)
for s in 'LR':mesh('leg'+s,'腿',250,[],st,0,.07)
mesh('under','身体',290,[],st,0,.05);mesh('hip','身体',360,[],st,0,.05);'skirt' in M and mesh('skirt','裙子',300,[K3('ParamSkirt')],swing(.016,.14,0),0,.035)
for s in 'LR':'coat'+s in M and mesh('coat'+s,'外套',320,[K3('ParamCoat')],swing(.055,.5,0),0,.045)
mesh('neck','身体',340,[],st,0,.05);mesh('torso','身体',350,[],st,0,.05);mesh('neckfront','身体',355,[],st,0,.05)
for s,sg in(('L',1),('R',-1)):
    sh=np.array([sg*.135,1.405]);mesh('arm'+s,'手臂',400,[K3(f'ParamArm{s}A')],lambda p,y,a,sh=sh,sg=sg:(lambda w:p*(1-w)+rotp(p,sh,-sg*a*7)*w)(sm(np.hypot(*(p-sh).T),.0,.10)[:,None]),0,.04)
mesh('over','身体',410,[],st,0,.05)
# face
mesh('face','脸',500,[AX,AY],HD(),cell=.028,depthf=yface)
for s in 'LR':mesh('blush'+s,'脸',510,[K2('ParamCheek'),AX,AY],lambda p,y,c,ax,ay:turn(p,y,ax,ay),full=(4,3),depthf=yface,opa=lambda c,ax,ay:float(c))
up,lo=D['up'],D['lo'];fu,fl=PchipInterpolator(*up.T),PchipInterpolator(*lo.T);XL,XR=up[0,0],up[-1,0]
def closed(m,smile): # m on the screen-left eye
    t=np.clip((m+.1035)/.070,0,1);a,b,c=((1.6000,1.6132,1.5972) if smile else (1.6050,1.5890,1.6075));return a+(c-a)*t+(b-(a+c)/2)*(1-(2*t-1)**2)
SHUT=.05
# the smiling open eye: the upper lid comes down a little, the lower one is pushed up flat
_m=[-.105,-.0975,-.0900,-.0817,-.070,-.0583,-.0483,-.0408,-.035];us=PchipInterpolator(_m,[1.6085,1.6130,1.6202,1.6265,1.6305,1.6305,1.6275,1.6215,1.6130]);ls=PchipInterpolator(_m,[1.6080,1.6030,1.5975,1.5935,1.5922,1.5924,1.5934,1.5968,1.6110])
def smiling(m,z,s): # heights of the open eye -> heights of the smiling one
    U,L=fu(m),fl(m);t=np.clip((z-L)/np.maximum(U-L,1e-4),0,1);return z+s*(t*(us(m)-U)+(1-t)*(ls(m)-L))
def lids(p,sg,part,o,sml):
    m=np.clip(-p[:,0]*sg,XL+1e-5,XR-1e-5);U,L=fu(m),fl(m);C=closed(m,sml);z=p[:,1]
    if part=='white':
        if o:return np.c_[p[:,0],smiling(m,z,sml)]
        return np.c_[p[:,0],C]
    if o:return np.c_[p[:,0],smiling(m,z,sml)]
    d=z-U;return np.c_[p[:,0],C+np.where(d>0,d*.55,np.maximum(d*.35,-.0028))]
for s,sg in(('L',1),('R',-1)):
    sm_=K2(f'ParamEye{s}Smile');mesh('white'+s,'眼睛',520,[K2(f'ParamEye{s}Open'),sm_,AX,AY],lambda p,y,o,sml,ax,ay,sg=sg:turn(lids(p,sg,'white',o,sml),y,ax,ay),full=(12,8),depthf=yface)
    # the last bit of closing swaps the squashed lashes for one clean stroke
    e=[(f'ParamEye{s}Open',(0,SHUT,1)),sm_,AX,AY];mesh('lash'+s,'眼睛',540,e,lambda p,y,o,sml,ax,ay,sg=sg:turn(lids(p,sg,'lash',0,sml)*(1-o)+lids(p,sg,'lash',1,sml)*o,y,ax,ay),full=(16,7),depthf=yface,opa=lambda o,sml,ax,ay:float(o>0))
    U,V=[a.ravel() for a in np.meshgrid(np.linspace(0,1,17),np.linspace(0,1,3))]
    def shut(p,y,o,sml,ax,ay,sg=sg,U=U,V=V):
        m=-.1035+.070*U;C=closed(m,sml);h=np.clip(m,XL,XR);C=C+(smiling(h,fu(h),sml)-C)*min(o,SHUT);d=np.gradient(C.reshape(3,-1),axis=1).ravel()/(.070/16);n=np.c_[-d,np.ones(len(d))]/np.hypot(d,1)[:,None];q=np.c_[m,C]+n*((.5-V)*.022*(.72+.28*sml))[:,None];q[:,0]*=-sg;return turn(q,yface(q),ax,ay)
    mesh('lidline'+s,'眼睛',541,e,shut,full=(16,2),tex='lidline',opa=lambda o,sml,ax,ay:float(o==0))
    def fold(p,y,o,sml,ax,ay,sg=sg,U=U,V=V):
        a,b=(.20+.10*(1-o),.86);m=XL+(XR-XL)*(a+(b-a)*U);z=smiling(m,fu(m),sml)+.0088 if o else closed(m,sml)+.0118;q=np.c_[-sg*m,z+(.5-V)*.0026];return turn(q,yface(q),ax,ay)
    def under(p,y,o,sml,ax,ay,sg=sg,U=U,V=V):m=XL+(XR-XL)*(.26+.66*U);z=smiling(m,fl(m),1)*o+closed(m,1)*(1-o);q=np.c_[-sg*m,z+(.5-V)*.0021];return turn(q,yface(q),ax,ay)
    mesh('under_'+s,'眼睛',539,e,under,full=(16,2),tex='lip',opa=lambda o,sml,ax,ay:float(o>0)*sml*.85)
    mesh('fold'+s,'眼睛',538,[K2(f'ParamEye{s}Open'),sm_,AX,AY],fold,full=(16,2),tex='fold')
    for part,od,g in(('iris',530,1.),('shine',535,.65)):mesh(part+s,'眼睛',od,[K3('ParamEyeBallX'),K3('ParamEyeBallY'),AX,AY],lambda p,y,bx,by,ax,ay,g=g:turn(p+[bx*.0125*g,by*.0085*g],y,ax,ay),full=(4,4),depthf=yface,mask=('white'+s,))
    mesh('brow'+s,'眉毛',560,[K3(f'ParamBrow{s}Y'),K3(f'ParamBrow{s}Form'),sm_,AX,AY],lambda p,y,by,f,sml,ax,ay:turn(p+np.c_[0*y,by*.009+f*np.interp(abs(p[:,0]),[.03,.083],[.0085,-.0065])+sml*np.interp(abs(p[:,0]),[.03,.055,.083],[.0060,.0035,-.0010])],y,ax,ay),full=(10,2),depthf=yface)
# mouth: (u,v) grids following the lip curves
def lips(u,op,f):
    k=np.clip(1-(2*u-1)**2,0,1);w=.0225*(1-.22*op)*(1+.10*f);x=(2*u-1)*w;z0=1.5315+(2*u-1)**2*(.0025+.0080*f)-(.0026*f)
    if f>0 and op>0:return (2*u-1)*.0272,1.5398+.0042*k,1.5398-.0210*k**.58 # an open smile: wide, the upper lip nearly flat
    return x,z0+op*.0035*k**.8,z0-op*(.0215+.003*f)*k**.62
def mouth(p,y,op,f,ax,ay,kind,U,V):
    x,a,b=lips(U,op,f);z={'in':a*(1-V)+b*V,'up':a+(.5-V)*(.0030-.0008*op),'dn':b+(.5-V)*(.0030-.0008*op)}[kind];q=np.c_[x,z];return turn(q,yface(q),ax,ay)
md=[K2('ParamMouthOpenY'),K3('ParamMouthForm'),AX,AY]
for kind,tx,od,fu_ in(('in','mouthin',545,(12,5)),('up','lip',547,(14,2)),('dn','lip',546,(14,2))):
    U,V=[a.ravel() for a in np.meshgrid(np.linspace(0,1,fu_[0]+1),np.linspace(0,1,fu_[1]+1))]
    mesh('mouth_'+kind,'嘴',od,md,lambda p,y,o,f,ax,ay,kind=kind,U=U,V=V:mouth(p,y,o,f,ax,ay,kind,U,V),full=fu_,tex=tx)
# front hair, ahoge, ribbons
def bangs(p,y,s,ax,ay):t=np.clip((1.74-p[:,1])/.25,0,1);return turn(p+np.c_[s*.016*t**1.7,0*t],y,ax,ay)
mesh('hairfront','前发',600,[K3('ParamHairFront'),AX,AY],bangs,cell=.024,depthf=depth(lh&(cen[:,1]<.05) if ALICE else lh&(canon.hair_like(c3)|(cen[:,2]>1.70))))
if 'ahoge' in M:mesh('ahoge','前发',610,[K3('ParamHairAhoge'),AX,AY],lambda p,y,s,ax,ay:turn(rotp(p,np.array([0,1.825]),s*13*1.),y*0-.02,ax,ay),cell=.015,depthf=depth(pm('ahoge')))
for s,sg in(('L',1),('R',-1)):
    if 'ribbon'+s not in M:continue
    kn=np.array([sg*.150,1.765]);mesh('ribbon'+s,'丝带',620,[K3('ParamRibbon'),AX,AY],lambda p,y,r,ax,ay,kn=kn:turn(p+np.c_[r*.030*np.clip((kn[1]-p[:,1])/.2,0,1.2)**1.6,0*y],y,ax,ay,.9),cell=.024,depthf=depth(pm('ribbon'+s)))
# ---- moc3
class Buf:
    def __init__(s):s.b=bytearray()
    def pad(s,a=64):s.b+=b'\0'*(-len(s.b)%a)
params=[];tables=[];bands=[()]
use={}
for d in [w[4] for w in warps]+[m['dims'] for m in meshes]:
    for n,k in d:use.setdefault(n,[]);(k in use[n]) or use[n].append(k)
tid={};pbeg=[];pcnt=[]
for n in PN:
    l=use.get(n,[]);pbeg.append(len(tables) if l else -1);pcnt.append(len(l))
    for k in l:tid[n,k]=len(tables);tables.append(k)
def band(d):
    t=tuple(tid[x] for x in d)
    if t not in bands:bands.append(t)
    return bands.index(t)
xy=[];xyn=0
def slot(p):
    global xyn
    f=np.asarray(p,'<f4').ravel();f=np.r_[f,np.zeros(-len(f)%16,'<f4')];o=xyn;xy.append(f);xyn+=len(f);return o
wk=[];wbeg=[];wcnt=[]
for n,par,r,c,d,fn in warps:
    wbeg.append(len(wk));
    for c_ in itertools.product(*[x[1] for x in d[::-1]]):wk.append(slot(fn(*c_[::-1])))
    wcnt.append(len(wk)-wbeg[-1])
parts=list(dict.fromkeys(m['part'] for m in meshes));PID=dict(zip(['后发','外套','腿','身体','裙子','手臂','脸','眼睛','眉毛','嘴','前发','丝带'],['PartHairBack','PartCoat','PartLegs','PartBody','PartSkirt','PartArms','PartFace','PartEyes','PartBrows','PartMouth','PartHairFront','PartRibbon']))
mk=[];mo=[];mbeg=[];ub=[];ib=[];uvs=[];idx=[];mkb=[];msk=[];names=[m['n'] for m in meshes]
for m in meshes:
    mbeg.append(len(mk));mk+=[slot(p) for p in m['kf']];mo+=[(o,m['order']) for o in m['op']];ub.append(sum(map(len,uvs)));uvs.append(m['uv'].astype('<f4').ravel());ib.append(sum(map(len,idx)));idx.append(m['tri'].ravel());mkb.append(len(msk));msk+=[names.index(x) for x in m['mask']]
nM,nP,nW=len(meshes),len(parts),len(warps);[band(d) for d in [w[4] for w in warps]+[m['dims'] for m in meshes]];keys=[v for t in tables for v in t];bi=[x for b in bands for x in b]
cnt=[nP,nW,nW,0,nM,len(PR),nP,len(wk),0,len(mk),xyn,len(bi),len(bands),len(tables),len(keys),sum(map(len,uvs)),sum(map(len,idx)),len(msk),1,nM,0,0,0]
i4=lambda a:np.asarray(a,'<i4').tobytes();f4=lambda a:np.asarray(a,'<f4').tobytes();rt=lambda n:b'\0'*8*n
ids=lambda l:b''.join(x.encode().ljust(64,b'\0') for x in l);cum=lambda l:np.r_[0,np.cumsum(l)][:-1] if len(l) else []
MID=['ArtMesh_'+n for n in names]
sec=[rt(nP),('id',ids([PID[p] for p in parts])),i4([0]*nP),i4(range(nP)),i4([1]*nP),i4([1]*nP),i4([1]*nP),i4([-1]*nP),
 rt(nW),('id',ids([w[0] for w in warps])),i4([band(w[4]) for w in warps]),i4([1]*nW),i4([1]*nW),i4([parts.index('身体')]*nW),i4([w[1] for w in warps]),i4([0]*nW),i4(range(nW)),
 i4([band(w[4]) for w in warps]),i4(wbeg),i4(wcnt),i4([(w[2]+1)*(w[3]+1) for w in warps]),i4([w[2] for w in warps]),i4([w[3] for w in warps]),b'',b'',b'',b'',
 rt(nM),rt(nM),rt(nM),rt(nM),('id',ids(MID)),i4([band(m['dims']) for m in meshes]),i4(mbeg),i4([len(m['kf']) for m in meshes]),i4([1]*nM),i4([1]*nM),i4([parts.index(m['part']) for m in meshes]),i4([m['par'] for m in meshes]),i4([m['tex'] for m in meshes]),bytes([4]*nM),
 i4([len(m['uv']) for m in meshes]),i4(ub),i4(ib),i4([m['tri'].size for m in meshes]),i4(mkb),i4([len(m['mask']) for m in meshes]),
 rt(len(PR)),('id',ids(PN)),f4([p[2] for p in PR]),f4([p[1] for p in PR]),f4([p[3] for p in PR]),i4([0]*len(PR)),i4([1 if p[2]>=10 else 3 for p in PR]),i4(pbeg),i4(pcnt),
 f4([500]*nP),f4([1]*len(wk)),i4(wk),b'',b'',b'',b'',b'',b'',b'',f4([o[0] for o in mo]),f4([o[1] for o in mo]),i4(mk),np.concatenate(xy).tobytes(),
 i4(bi),i4(cum([len(b) for b in bands])),i4([len(b) for b in bands]),i4(cum([len(t) for t in tables])),i4([len(t) for t in tables]),f4(keys),np.concatenate(uvs).tobytes(),np.concatenate(idx).astype('<u2').tobytes(),i4(msk),
 i4([0]),i4([nM]),i4([nM]),i4([1000]),i4([0]),i4([0]*nM),i4(range(nM)),i4([-1]*nM),
 b'',('id',b''),b'',b'',b'',b'',b'',b'',b'',b'',b'',b'',i4([1]*nW)]
cnt[12]=len(bands);b=Buf();b.b+=b'MOC3'+bytes([3,0]);b.b=b.b.ljust(1984,b'\0');off=[1984];b.b+=i4(cnt);b.b=b.b.ljust(1984+128,b'\0');off.append(len(b.b));b.b+=f4([PPU,CW/2,CH/2,CW,CH])+b'\0';b.b=b.b.ljust(off[1]+64,b'\0')
for s_ in sec:
    if isinstance(s_,tuple):off.append(len(b.b));b.b+=s_[1]
    else:b.pad();off.append(len(b.b));b.b+=s_
b.pad();b.b[64:64+4*len(off)]=struct.pack(f'<{len(off)}I',*off);(OUT/f'{NAME}.moc3').write_bytes(b.b)
print('meshes',nM,'verts',sum(len(m['uv']) for m in meshes),'max mesh',max(len(m['uv']) for m in meshes),'tris',sum(len(m['tri']) for m in meshes),'keyforms',len(mk),'pages',len(pages),'moc bytes',len(b.b),'sections',len(sec))
# ---- json
J=lambda n,o:(OUT/n).write_text(json.dumps(o,ensure_ascii=False,indent=1),encoding='utf8')
ex=dict(笑=dict(ParamEyeLOpen=(0,'Multiply'),ParamEyeROpen=(0,'Multiply'),ParamEyeLSmile=1,ParamEyeRSmile=1,ParamMouthForm=1,ParamMouthOpenY=.85),生气=dict(ParamBrowLForm=-1,ParamBrowRForm=-1,ParamBrowLY=-.5,ParamBrowRY=-.5,ParamMouthForm=-1),困扰=dict(ParamBrowLForm=1,ParamBrowRForm=1,ParamMouthForm=-.6),害羞=dict(ParamCheek=1,ParamBrowLForm=.7,ParamBrowRForm=.7),惊讶=dict(ParamBrowLY=1,ParamBrowRY=1,ParamMouthOpenY=.6,ParamMouthForm=-.5),眨眼=dict(ParamEyeLOpen=(0,'Multiply'),ParamEyeLSmile=1,ParamMouthForm=.8),睁眼笑=dict(ParamEyeLSmile=1,ParamEyeRSmile=1,ParamMouthForm=1,ParamMouthOpenY=.85))
EN=dict(笑='smile',生气='angry',困扰='troubled',害羞='shy',惊讶='surprised',眨眼='wink',睁眼笑='smile_open')
for n,d in ex.items():J(f'expressions/{EN[n]}.exp3.json',dict(Type='Live2D Expression',FadeInTime=.25,FadeOutTime=.25,Parameters=[dict(Id=k,Value=v[0] if isinstance(v,tuple) else v,Blend=v[1] if isinstance(v,tuple) else 'Add') for k,v in d.items()]))
def motion(f,dur,cv,loop):
    C=[];sg=pt=0
    for n,p in cv.items():
        s=[p[0][0],p[0][1]];pt+=1
        for (t0,v0),(t1,v1) in zip(p,p[1:]):d=(t1-t0)/3;s+=[1,round(t0+d,3),v0,round(t1-d,3),v1,t1,v1];sg+=1;pt+=3
        C.append(dict(Target='Parameter',Id=n,Segments=s))
    J(f,dict(Version=3,Meta=dict(Duration=dur,Fps=30.,Loop=loop,AreBeziersRestricted=True,CurveCount=len(C),TotalSegmentCount=sg,TotalPointCount=pt,UserDataCount=0,TotalUserDataSize=0),Curves=C))
motion('motions/idle.motion3.json',8.,dict(ParamAngleX=[(0,0),(2,6),(4.4,-5),(8,0)],ParamAngleY=[(0,0),(1.6,-3),(4,3),(6.2,-2),(8,0)],ParamAngleZ=[(0,0),(2.4,5),(5.4,-5),(8,0)],ParamBodyAngleX=[(0,0),(2.2,2.5),(5,-2.5),(8,0)],ParamBodyAngleZ=[(0,0),(2.6,1.8),(5.6,-1.8),(8,0)],ParamBreath=[(0,0),(1.6,1),(3.4,0),(5,1),(8,0)],ParamEyeLOpen=[(0,1),(2.9,1),(3.,0),(3.16,1),(6.4,1),(6.5,0),(6.66,1),(8,1)],ParamEyeROpen=[(0,1),(2.9,1),(3.,0),(3.16,1),(6.4,1),(6.5,0),(6.66,1),(8,1)],ParamArmLA=[(0,0),(2.4,.3),(5.4,-.2),(8,0)],ParamArmRA=[(0,0),(2.4,-.2),(5.4,.3),(8,0)]),True)
motion('motions/nod.motion3.json',2.4,dict(ParamAngleY=[(0,0),(.35,-22),(.7,6),(1.05,-18),(1.6,0),(2.4,0)],ParamBodyAngleY=[(0,0),(.4,-5),(.8,2),(1.1,-4),(1.8,0),(2.4,0)],ParamEyeLOpen=[(0,1),(.25,0),(1.3,0),(1.5,1),(2.4,1)],ParamEyeROpen=[(0,1),(.25,0),(1.3,0),(1.5,1),(2.4,1)],ParamEyeLSmile=[(0,0),(.2,1),(1.6,1),(2,0),(2.4,0)],ParamEyeRSmile=[(0,0),(.2,1),(1.6,1),(2,0),(2.4,0)],ParamMouthForm=[(0,0),(.3,1),(1.8,1),(2.4,0)]),False)
motion('motions/tilt.motion3.json',3.,dict(ParamAngleZ=[(0,0),(.6,24),(2.1,22),(3,0)],ParamAngleX=[(0,0),(.6,12),(2.1,10),(3,0)],ParamBodyAngleZ=[(0,0),(.7,5),(2.2,5),(3,0)],ParamEyeLOpen=[(0,1),(.8,1),(.95,0),(1.5,0),(1.7,1),(3,1)],ParamEyeLSmile=[(0,0),(.7,1),(1.7,1),(2,0),(3,0)],ParamEyeROpen=[(0,1),(3,1)],ParamMouthForm=[(0,0),(.6,1),(2.2,1),(3,0)]),False)
def phys(i,name,inp,outs,rad_,mob,dly,acc):
    n=len(rad_)+1;y=np.r_[0,np.cumsum(rad_)]
    return dict(Id=f'PhysicsSetting{i}',Input=[dict(Source=dict(Target='Parameter',Id=a),Weight=w,Type=t,Reflect=False) for a,w,t in inp],Output=[dict(Destination=dict(Target='Parameter',Id=a),VertexIndex=v,Scale=round(s*2.2,2),Weight=100,Type='Angle',Reflect=False) for a,v,s in outs],
     Vertices=[dict(Position=dict(X=0,Y=float(y[k])),Mobility=1 if k==0 else mob,Delay=1 if k==0 else dly,Acceleration=1 if k==0 else acc,Radius=0 if k==0 else rad_[k-1]) for k in range(n)],Normalization=dict(Position=dict(Minimum=-10,Default=0,Maximum=10),Angle=dict(Minimum=-10,Default=0,Maximum=10)))
hx=[('ParamAngleX',60,'X'),('ParamAngleZ',60,'Angle'),('ParamBodyAngleX',40,'X'),('ParamBodyAngleZ',40,'Angle')];bx=[('ParamBodyAngleX',100,'X'),('ParamBodyAngleZ',100,'Angle')]
PH=[('刘海',hx,[('ParamHairFront',1,1.6)],[3],.95,.9,1.5),('呆毛',hx,[('ParamHairAhoge',1,2.2)],[2.5],.97,1.1,2.0),('丝带',hx,[('ParamRibbon',1,1.7)],[5],.95,.85,1.3),('左马尾',hx,[('ParamTailL1',1,1.5),('ParamTailL2',2,1.6)],[8,8],.93,.8,1.1),('右马尾',hx,[('ParamTailR1',1,1.5),('ParamTailR2',2,1.6)],[8.6,8],.93,.8,1.1),('外套',bx,[('ParamCoat',1,1.6)],[9],.92,.8,1.1),('裙子',bx,[('ParamSkirt',1,1.6)],[5],.92,.85,1.2)]
PH=[p for p in PH if all(o[0] in PN for o in p[2])]
if not ALICE:PH=[(p[0].replace('左马尾','后发'),*p[1:]) for p in PH]
ps=[phys(i+1,*p) for i,p in enumerate(PH)]
J(f'{NAME}.physics3.json',dict(Version=3,Meta=dict(PhysicsSettingCount=len(ps),TotalInputCount=sum(len(p['Input']) for p in ps),TotalOutputCount=sum(len(p['Output']) for p in ps),VertexCount=sum(len(p['Vertices']) for p in ps),EffectiveForces=dict(Gravity=dict(X=0,Y=-1),Wind=dict(X=0,Y=0)),PhysicsDictionary=[dict(Id=f'PhysicsSetting{i+1}',Name=p[0]) for i,p in enumerate(PH)]),PhysicsSettings=ps))
G=[('ParamGroupFace','脸',PN[:16]),('ParamGroupBody','身体',PN[16:22]),('ParamGroupSway','摆动',PN[22:])]
J(f'{NAME}.cdi3.json',dict(Version=3,Parameters=[dict(Id=p[0],GroupId=next(g[0] for g in G if p[0] in g[2]),Name=p[4]) for p in PR],ParameterGroups=[dict(Id=g[0],GroupId='',Name=g[1]) for g in G],Parts=[dict(Id=PID[p],Name=p) for p in parts]))
J(f'{NAME}.model3.json',dict(Version=3,FileReferences=dict(Moc=f'{NAME}.moc3',Textures=[f'{TEX}/texture_{i:02d}.png' for i in range(len(pages))],Physics=f'{NAME}.physics3.json',DisplayInfo=f'{NAME}.cdi3.json',Expressions=[dict(Name=n,File=f'expressions/{EN[n]}.exp3.json') for n in ex],Motions=dict(Idle=[dict(File='motions/idle.motion3.json',FadeInTime=.5,FadeOutTime=.5)],TapBody=[dict(File='motions/tilt.motion3.json',FadeInTime=.3,FadeOutTime=.5)],TapHead=[dict(File='motions/nod.motion3.json',FadeInTime=.3,FadeOutTime=.5)])),Groups=[dict(Target='Parameter',Name='EyeBlink',Ids=['ParamEyeLOpen','ParamEyeROpen']),dict(Target='Parameter',Name='LipSync',Ids=['ParamMouthOpenY'])],HitAreas=[dict(Id='ArtMesh_face',Name='Head'),dict(Id='ArtMesh_torso',Name='Body')]))
json.dump(dict(meshes=len(meshes),params=len(PN),textures=len(pages),has=sorted(M)),open(S/'facts.json','w'))
