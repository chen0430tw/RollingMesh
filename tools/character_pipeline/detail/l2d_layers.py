# Live2D step 2: pixel layers, in standard proportions. Head parts at 4000 px/m, the rest at 2000 px/m.
import json,os
os.environ['OPENBLAS_NUM_THREADS']='1' # layers are painted in threads; parallel BLAS calls from them crash
import numpy as np
from pathlib import Path
from PIL import Image,ImageDraw
from scipy.ndimage import gaussian_filter,binary_dilation,binary_erosion,binary_closing,binary_opening,distance_transform_edt,label
from scipy.interpolate import PchipInterpolator
import canon,mmdface,l2d_clean
if canon.ALICE:import l2d_art
from canon import CFG,ALICE
S=Path(os.environ['RMC_WORK'])/'l2d';HK,HX,HZ=4000,-.32,1.93;LK,LX,LZ=2000,-.75,1.93
has=lambda n:(S/f'{n}.png').is_file()
rd=lambda n:np.asarray(Image.open(S/f'{n}.png').convert('RGBA')).astype(float)/255
OUT={} # name -> (rgba float, px per metre, x of left edge, z of top edge)
def bleed(a): # colour under transparent pixels, so filtering does not pull in black
    m=a[...,3]>.02;i=distance_transform_edt(~m,return_distances=False,return_indices=True);b=a.copy();b[...,:3]=a[...,:3][i[0],i[1]];return b
def put(n,a,k,x,z,pad=6):
    ys,xs=np.where(a[...,3]>.004);y0,y1,x0,x1=max(ys.min()-pad,0),min(ys.max()+pad+1,a.shape[0]),max(xs.min()-pad,0),min(xs.max()+pad+1,a.shape[1]);OUT[n]=(bleed(a[y0:y1,x0:x1]),k,x+x0/k,z-y0/k)
def keep(a,mn): # drop crumbs
    l,n=label(a[...,3]>.1);c=np.bincount(l.ravel());c[0]=mn;b=a.copy();b[...,3]*=(c[l]>=mn);return b
def boxed(f): # work only where the mask is, which is much faster on these big mostly empty pictures
    def g(m,r,*q):
        ys,xs=np.where(m.any(1))[0],np.where(m.any(0))[0];o=np.zeros_like(m)
        if len(ys):e=int(2*r+sum(q))+8;c=slice(max(ys[0]-e,0),ys[-1]+e+1),slice(max(xs[0]-e,0),xs[-1]+e+1);o[c]=f(m[c],r,*q)
        return o
    return g
grow_=lambda m,r:distance_transform_edt(~m)<=r+.3 if m.any() else m
shrink=lambda m,r:distance_transform_edt(np.pad(m,1))[1:-1,1:-1]>r+.3
@boxed
def opened(m,r,grow=2):return grow_(shrink(m,r),r+grow)&m # drops spurs thinner than 2r
@boxed
def closed_(m,r):return ~grow_(~grow_(m,r),r)
def nearest(a,ok):i=distance_transform_edt(~ok,return_distances=False,return_indices=True);return a[i[0],i[1]]
def grid(a,k,x,z):y_,x_=np.mgrid[:a.shape[0],:a.shape[1]];return x+x_/k,z-y_/k
# tails and ribbons: split by the colour that is seen from the front
blueness=lambda a:np.clip((a[...,2]-a[...,0]+.20)/.35,0,1)
def ribbon(a,k):
    s=k//2000;t=blueness(a);core=opened((t>.5)&(a[...,3]>.5),7*s,5*s);l,n=label(core);q=np.bincount(l.ravel());q[0]=0;return t,(q>20000*s*s/4)[l] # the bows only, no scraps
if ALICE: # repairs of flaws in her own model: tails under the ribbons, torn cuffs, crumbs on the frill
    a=rd('r_tr');t,core=ribbon(a,LK);x,z=grid(a,LK,LX,LZ);blue=binary_dilation(t>.12,iterations=2)&(z>1.45);hairy=(a[...,3]>.5)&~blue
    for n,sg in(('tailL',1),('tailR',-1)):
        side=x*sg>0;m=opened(hairy&side,2);fullm=closed_(m,45)&(a[...,3]>.02)&side;ok=m&(a[...,3]>.98)&~binary_dilation(blue,iterations=7)&(a[...,0]-a[...,2]>.2);c=nearest(a[...,:3],ok);w=gaussian_filter((~ok).astype(float),2)[...,None];c=c*(1-w)+np.dstack([gaussian_filter(c[...,i],3) for i in range(3)])*w
        al=np.where(m&~binary_dilation(blue,iterations=2),a[...,3],np.clip(gaussian_filter(fullm.astype(float),1)*2-.5,0,1)*(a[...,3]>.02));put(n,keep(np.dstack([c,al]),400),LK,LX,LZ)
    for n in('legL','legR'): # bits of the frill that came along with the thigh
        a=rd('r_'+n);x,z=grid(a,LK,LX,LZ);w=(z>.76)&(a[...,3]>.02);skin=w&(a[...,0]-a[...,2]>.2)&(a[...,0]>.85)&(a[...,3]>.98);bad=w&~binary_erosion(skin,iterations=1);a[...,:3]=np.where(bad[...,None],nearest(a[...,:3],binary_erosion(skin,iterations=3)),a[...,:3]);put(n,keep(a,400),LK,LX,LZ)
    for n in('coatback','coatL','coatR','torso'):put(n,keep(rd('r_'+n),400),LK,LX,LZ)
    for n in('armL','armR'):
        a=rd('r_'+n);x,z=grid(a,LK,LX,LZ);m=a[...,3]>.5;a[...,3]*=~((z>1.12)&(z<1.33)&binary_dilation(m&~opened(m,9,3),iterations=2)) # loose sliver on the sleeve
        # the gold trim is torn along its lower edge: draw it again as an even band under its clean upper edge
        cuff=(z>1.0)&(z<1.10);gold=(a[...,0]>.85)&(a[...,1]>.6)&(a[...,2]<.65)&m&cuff;brown=m&(a[...,0]<.68)&(a[...,0]>.38)&cuff;core=opened(gold,4,1);full=closed_(m,12)
        xs=np.where(core.sum(0)>5)[0];top=core[:,xs].argmax(0);th=np.percentile(core[:,xs].sum(0),70);u=(xs-xs.mean())/100;w=np.ones(len(u),bool)
        for _ in range(4):q=np.polyfit(u[w],top[w],2);w=abs(top-np.polyval(q,u))<2.5
        Y,X=np.mgrid[:a.shape[0],:a.shape[1]];d=Y-np.polyval(q,(X-xs.mean())/100);span=(X>=xs[0]-6)&(X<=xs[-1]+6)&(full|m);band=np.clip(d+1,0,1)*np.clip(th-d,0,1)*span
        zone=span&(d>-5)&(d<th+34)&(binary_dilation(gold,iterations=5)|~m|(a[...,0]<.40)|(a[...,0]>.62)|(a[...,1]>.70*a[...,0]));zone=binary_dilation(zone,iterations=2)&span&(d>-5) # what is left of the old trim and the hole under it
        c=np.where(zone[...,None],nearest(a[...,:3],binary_erosion(brown&~zone,iterations=2)),a[...,:3]);g=np.median(a[core][:,:3],0);line=np.clip(1-abs(d-th-.8)/1.4,0,1)*span*.55
        c=c*(1-line[...,None])+np.array([.30,.16,.12])*line[...,None];a[...,:3]=c*(1-band[...,None])+g*band[...,None];a[...,3]=np.where(zone|(band>0),1,a[...,3]);put(n,keep(a,400),LK,LX,LZ)
    a=rd('r_skirt');x,z=grid(a,LK,LX,LZ);m=a[...,3]>.5;fr=(z<.850)&(abs(x)<.09);lum0=a[...,:3]@[.3,.59,.11];neutral=a[...,0]-a[...,2]<.05;good=m&(lum0>.8)&neutral;gap=closed_(m,24)&~m&(abs(x)<.045)&(z<.83)
    dirt=fr&m&~neutral&(lum0>.45)|(m&(x>-.03)&(x<.012)&(z<.803)&(lum0<.8))|gap;bad=binary_dilation(dirt,iterations=3)&fr&(gap|m)&((lum0>.35)|gap|(z<.803)) # skin and gold crumbs, notch in the hem
    a[...,:3]=np.where(bad[...,None],nearest(a[...,:3],binary_erosion(good&~bad,iterations=2)),a[...,:3]);a[...,3]=np.where(gap,1,a[...,3]);put('skirt',keep(a,400),LK,LX,LZ)
else:
    for n in('tailL','legL','legR','coatback','coatL','coatR','torso','armL','armR','skirt'):
        if has('r_'+n):put(n,keep(rd('r_'+n),400),LK,LX,LZ)
    a=rd('r_over');arm=np.maximum(rd('r_armL')[...,3],rd('r_armR')[...,3])>.5;core=opened(arm&(a[...,3]>.5),12,4);l,n=label(core);c=np.bincount(l.ravel());c[0]=0;core=c[l]>2500
    if core.any():a[...,3]*=np.clip(gaussian_filter(grow_(core,60).astype(float),2)*2-.5,0,1);put('over',keep(a,400),LK,LX,LZ)
def scalp(a): # behind the face: hair in its shade, bare skull painted as hair above the ears and as skin below
    c=a[...,:3];_,z=grid(a,HK,HX,HZ);sk=canon.tint(c,canon.SKIN)<canon.tint(c,canon.HAIR);w=np.clip((z-1.585)/.02,0,1)[...,None];return np.where(sk[...,None],canon.HAIR*.80*w+canon.SKIN*[.96,.80,.73]*(1-w),c*.82)
# seams between body pieces: the whole body once more just behind them, only near the cuts
u=rd('r_under');H,W=u.shape[:2];Y,X=np.mgrid[:H,:W];z=LZ-Y/LK;x=LX+X/LK;u[...,3]*=(z>1.24)&(z<1.47)&(abs(x)>.08)&(abs(x)<.21);put('under',u,LK,LX,LZ)
u=rd('r_hip');u[...,3]*=np.clip((z-.885)/.018,0,1)*np.clip((1.0-z)/.01,0,1);put('hip',u,LK,LX,LZ)
if has('h_headback'):hb=bleed(rd('h_headback'));hb[...,:3]=hb[...,:3]*np.array([.86,.80,.74]) if ALICE else scalp(hb);hb=hb if ALICE else keep(np.dstack([hb[...,:3],hb[...,3]*opened(hb[...,3]>.5,10,3)]),30000);hb[...,3]=np.maximum(hb[...,3],gaussian_filter(binary_closing(hb[...,3]>.5,iterations=12).astype(float),1));put('headback',bleed(hb),HK,HX,HZ)
if ALICE:
    put('ahoge',keep(rd('h_ahoge'),900),HK,HX,HZ)
    a=rd('h_tr');t,core=ribbon(a,HK);x,z=grid(a,HK,HX,HZ);c=nearest(a[...,:3],binary_erosion(core&(t>.95),iterations=2));al=a[...,3]*t*np.clip(gaussian_filter(binary_dilation(core,iterations=2).astype(float),1),0,1);c=np.where((t>.95)[...,None],a[...,:3],c)
    for n,sg in(('ribbonL',1),('ribbonR',-1)):put(n,keep(np.dstack([c,al*(x*sg>0)]),900),HK,HX,HZ)
# ---- head: skin / hair / eyes
h=rd('h_head');A=h[...,3];C=h[...,:3];Hh,Wh=A.shape;Y,X=np.mgrid[:Hh,:Wh].astype(float);DX=X-1280;ax=abs(DX);YY=Y-300 # YY: rows as in my notes
pts=np.array([(0,1503),(85,1493),(165,1463),(252,1414),(332,1347),(388,1262),(418,1155),(432,1035),(438,870),(425,650),(380,450),(250,300),(0,240)],float);t=np.arange(len(pts));tt=np.linspace(0,len(pts)-1,400);o=np.c_[PchipInterpolator(t,pts[:,0])(tt),PchipInterpolator(t,pts[:,1])(tt)]
im=Image.new('L',(Wh*2,Hh*2));ImageDraw.Draw(im).polygon([((1280+p[0])*2,(p[1]+300)*2) for p in o]+[((1280-p[0])*2,(p[1]+300)*2) for p in o[::-1]],fill=255);FM=np.asarray(im.resize((Wh,Hh),Image.LANCZOS)).astype(float)/255
if not ALICE: # its own jaw: measured below the eyes, the standard skull shape above
    q=np.array(CFG['outline']);q=canon.to_std(np.c_[q[:,1],q[:,0]]);q=q[np.argsort(q[:,1])];zc=1.93-(np.arange(Hh)+.5)/HK;std=(FM>.5).sum(1)/2/HK;zt=1.62;w1=np.interp(zc,q[:,1],q[:,0],left=0,right=0);wt=np.interp(zt,q[:,1],q[:,0]);chin=canon.to_std(np.array([0.,CFG['marks']['chin']]))[1]
    wt=min(wt,.128);w1=np.minimum(w1,wt);st=std*wt/max(np.interp(-zt,-zc,std),1e-6);t=np.clip((zc-1.585)/.035,0,1);w=np.where(zc>zt,st,w1*(1-t)+st*t);w=np.where(zc<q[1,1],q[1,0]*np.sqrt(np.clip((zc-chin)/(q[1,1]-chin),0,1)),w);w=gaussian_filter(w,10)*(zc>chin-.001);FM=np.clip((w[:,None]-abs((np.arange(Wh)+.5)/HK+HX))*HK+.5,0,1)
r,g,b=C[...,0],C[...,1],C[...,2];lum=C@[.3,.59,.11];yel=(r>.72)&(g>.5)&(r-b>.24)&(g-b>.13) if ALICE else canon.hair_like(C);skinc=(b>.60)&(r>.88)&(g-b<.11) if ALICE else canon.skin_like(C)
eye=((ax-277)/190)**2+((YY-955)/150)**2<1;brow=(ax>105)&(ax<372)&(YY>695)&(YY<785)&(abs(YY-(712+((ax-255)/105.)**2*30))<32)&(lum<.76)&(ax<345);mouth=(ax<115)&(YY>1255)&(YY<1320) if ALICE else (ax<180)&(YY>1230)&(YY<1350);nose=(ax<35)&(YY>1100)&(YY<1160) if ALICE else (ax<70)&(YY>1010)&(YY<1200)&~opened(~skinc&(A>.5)&(YY>700),32);crease=(ax>140)&(ax<250)&(YY>800)&(YY<880)
if not ALICE: # thin marks above the eye are brow and lid lines, broad ones are hair
    zone=(ax>90)&(ax<440)&(YY>640)&(YY<880);wide=opened(~skinc&(A>.5)&(YY>440)&(YY<1000),13,4);brow=zone&~skinc&~wide;crease=np.zeros_like(brow);eye=((ax-277)/178)**2+((YY-955)/145)**2<1
prot=eye|brow|mouth|nose|crease
hair=(A>.02)&((yel&~brow&~((((ax-277)/150)**2+((YY-955)/135)**2)<1))|(~skinc&~prot)|(FM<.5)) if ALICE else (A>.02)&((yel&~brow&~eye&~mouth&~nose)|(~skinc&~prot)|(FM<.5));
if ALICE:hair&=~((YY>1425)&(ax<230)&~yel);hair&=~(skinc&(YY>1180)&(ax<430)&(b>.76)) # neck shade under the chin
else:hair|=(A>.02)&(FM<.5)&~skinc;hair&=~((skinc|(canon.shadeless(C,canon.SKIN*[.98,.88,.82])<.10))&(YY>1330)&(ax<300)) # neck and throat are not hair
hair&=~((ax>440)&(blueness(h)>.12)) if ALICE else True;hair=binary_opening(binary_closing(hair,iterations=3),iterations=1);hair&=~((ax>440)&(YY<700)&~opened(hair,6)) if ALICE else True;l,n=label(hair);c=np.bincount(l.ravel());c[0]=0;hair=c[l]>2500
if not ALICE: # a pale brow standing alone is not hair
    inz=(ax>90)&(ax<440)&(YY>640)&(YY<880);l,n=label(hair);c=np.bincount(l.ravel());hair&=(np.bincount(l.ravel(),inz.ravel())<.95*np.maximum(c,1))[l]
if not ALICE: # hair seen beside the throat hangs behind it: it goes with the back hair
    low=hair&(YY>1330)&(ax<300);hair&=~low
    if low.any():
        t=rd('r_tailL') if has('r_tailL') else np.zeros((round(1.96*LK),round(1.5*LK),4));q=np.dstack([C,gaussian_filter(low.astype(float),.7)*A]);q=q[:Hh//2*2].reshape(Hh//2,2,Wh//2,2,4).mean((1,3));v=(slice(0,Hh//2),slice(860,860+Wh//2));e=np.maximum(q[...,3:],0);c=q[...,:3];t[v]=np.where(e>t[v][...,3:],np.dstack([c,e]),t[v]);put('tailL',keep(t,400),LK,LX,LZ)
ha=np.clip(gaussian_filter(hair.astype(float),1.1)*2-.5,0,1)*A;put('hairfront',np.dstack([C,ha]),HK,HX,HZ)
known=(A>.98)&(FM>.6)&~binary_dilation(hair,iterations=5)&skinc&~((YY>1440))
# eye outlines, in 6000 px/m face-crop pixels of the screen-left eye; mirrored for the other one
up=np.array([(20,335),(65,300),(100,245),(160,190),(230,168),(300,168),(360,188),(405,232),(440,300)],float);lo=np.array([(20,340),(80,400),(130,452),(200,492),(280,514),(350,500),(410,440),(440,330)],float)
q=lambda p:np.c_[(p[:,0]-650)/6000,1.75-(p[:,1]+500)/6000];up,lo=q(up),q(lo);fu=PchipInterpolator(up[:,0],up[:,1]);fl=PchipInterpolator(lo[:,0],lo[:,1]);XL,XR=up[0,0],up[-1,0]
wx=X/HK+HX;wz=HZ-Y/HK;LASH=np.array([.115,.075,.085]);SL=1. if ALICE else float(canon.SKIN@[.3,.59,.11])/.92
ey=np.zeros_like(known);full=(C,lum,hair,X,Y,wx,wz,A);v=(slice(960,1480),slice(860,1700));C,lum,hair,X,Y,wx,wz,A=[q_[v] for q_ in full];wx0,wz0=HX+860/HK,HZ-960/HK;kv=known[v];ev=ey[v]
def find_iris(s,sg): # the ellipse whose inside is coloured and whose sides are white
    inn=(-wx*sg>XL+.003)&(-wx*sg<XR-.003)&(wz<fu(np.clip(-wx*sg,XL,XR))-.004)&(wz>fl(np.clip(-wx*sg,XL,XR))+.001)&~hair;d=np.clip((.80-C.min(-1))/.35,0,1);k=slice(None,None,4);w_,z_,i_,d_=wx[k,k],wz[k,k],inn[k,k],d[k,k];best=(-9,)
    for c in np.arange(.052,.083,.0015):
        for z in np.arange(1.598,1.622,.002):
            for rx in np.arange(.013,.027,.0015):
                for q in(1.0,1.18,1.34):
                    r_=np.hypot((w_-c*sg)/rx,(z_-z)/(rx*q));a_=i_&(r_<1);b_=i_&(r_>1.06)&(r_<1.5)
                    if a_.sum()<60 or b_.sum()<15:continue
                    v=d_[a_].mean()-d_[b_].mean()+4*rx
                    if v>best[0]:best=(v,c*sg,z,rx,rx*q)
    if best[0]<0:best=(0,.067*sg,1.609,.0207,.0277)
    _,cx,cz,rx,rz=best;r_=np.hypot((wx-cx)/rx,(wz-cz)/rz);ez=(wz-cz)/rz;md=lambda m,o:np.median(C[m],0) if m.sum()>50 else o;ok=inn&(r_<.86)&(lum<.75);low=md(ok&(ez<-.1),np.array([.3,.4,.5]));top=md(ok&(ez>.05),low*.7);print('iris',s,np.round(best,4),top.round(2),low.round(2));return cx,cz,rx,rz,top,low
FOUND={}
for s,sg in(('R',-1),('L',1)): # the character's right eye is on screen left
    m=-wx*sg # coordinates folded onto the screen-left eye
    inside=(m>XL)&(m<XR);U=fu(np.clip(m,XL,XR));Lw=fl(np.clip(m,XL,XR));open_=np.clip(np.minimum(U-wz,wz-Lw)*HK+.5,0,1)*inside
    near=(m>XL-.0035)&(m<XR+.012)&(wz<U+.017)&(wz>Lw-.006);al=np.clip((.80*SL-lum)/(.62*SL),0,1);al*=near&(~hair)&((wz>U-.0016)|(m<XL+.0085)|(m>XR-.004));al*=(wz>1.590);al[(wz>1.6425)&(m>-.0585)]=0 # keep the crease on the skin
    put('lash'+s,keep(np.dstack([np.broadcast_to(LASH,C.shape),al]),250),HK,wx0,wz0)
    sh=np.clip((wz-(U-.016))/.016,0,1)[...,None];W3=np.array([.985,.985,1.])*(1-sh*.20)+np.array([.62,.68,.80])*sh*.20;grow=np.clip(np.minimum(U+.0012-wz,wz-Lw)*HK+.5,0,1)*inside;put('white'+s,np.dstack([W3,grow]),HK,wx0,wz0)
    if ALICE:cx,cz=((280-650)/6000 if sg<0 else (1023-650)/6000),1.75-(345+500)/6000;RX,RZ=.0207,.0277;hx,hz=((205-650)/6000 if sg<0 else (945-650)/6000),1.75-(255+500)/6000;TOP,LOW=np.array([.18,.31,.35]),np.array([.16,.42,.44])
    else:cx,cz,RX,RZ,TOP,LOW=find_iris(s,sg);hx,hz=cx-.012,cz+.0150
    ex,ez=(wx-cx)/RX,(wz-cz)/RZ;rr=np.hypot(ex,ez);I=C.copy() # iris: repaint what the lid and the highlight cover
    hl=np.hypot((wx-hx)/.0098,(wz-hz)/.0108)<1.05
    bad=(hl|(wz>U-.0045)|((lum>.62)&(wz>cz-.004)))&(rr<1.1) if ALICE else ((wz>U-.0045)|binary_dilation(lum>.70,iterations=3)|hair|(rr>.97))&(rr<1.1);base=TOP*(1-np.clip((.9-ez)/1.4,0,1)[...,None])+LOW*np.clip((.9-ez)/1.4,0,1)[...,None];w=gaussian_filter(binary_dilation(bad,iterations=5).astype(float),6)[...,None];w=np.clip(w*1.5,0,1);I=I*(1-w)+base*w
    rim=np.clip((rr-.90)/.07,0,1)[...,None]*(1 if ALICE else .75);I=I*(1-rim)+np.array([.10,.12,.15])*rim;put('iris'+s,np.dstack([np.clip(I,0,1),np.clip((1-rr)*80,0,1)]),HK,wx0,wz0)
    e1=np.hypot((wx-hx)/.0068,(wz-hz)/.0082);e2=np.hypot((wx-(cx+.0085))/.0028,(wz-(cz-.0115))/.0034);put('shine'+s,np.dstack([np.ones_like(C),np.maximum(np.clip((1-e1)*26,0,1),np.clip((1-e2)*11,0,1)*.85)]),HK,wx0,wz0)
    kv&=~binary_dilation((open_>0)|(al>.03),iterations=9);ev|=binary_dilation((open_>0)|(al>.03),iterations=4)
    bz=1.93-(300+712+((abs(wx)*HK-255)/105.)**2*26)/HK;bt=np.clip((abs(wx)*HK-118)/215,0,1);th=.0021*np.sin(np.pi*np.clip(bt*.86+.07,0,1))**.7-.0003;ba=np.clip((th-abs(wz-bz))*HK*.9+.5,0,1)*((wx*sg>.0295)&(wx*sg<.0835));put('brow'+s,np.dstack([np.broadcast_to([.43,.27,.16] if ALICE else np.clip(canon.HAIR*.62,0,.62),C.shape),ba*.95]),HK,wx0,wz0)
C,lum,hair,X,Y,wx,wz,A=full
known|=(crease|nose)&~hair&(A>.98)&~ey
known&=~(binary_dilation(brow,iterations=6)|binary_dilation(mouth,iterations=6))
JAW=float(json.loads(os.environ.get('RMC_PROFILE') or '{}').get('jaw',0))
if JAW: # a more pointed chin than the model's own ("jaw", 0..1): below the cheeks the outline runs down to a tip
    w=FM.sum(1)/2;r=np.where(w>1)[0];tip=r[-1]+JAW*12;top=1455;u=(tip-np.arange(Hh))/(tip-top);g=PchipInterpolator([0,.012,.035,.13,.28,.475,.72,1],[0,.05,.105,.255,.44,.65,.855,1])(u.clip(0,1))*w[top]
    w=np.where((u>=0)&(u<1),w*(1-JAW)+g*JAW,np.where(u<0,0,w));k=slice(top-60,top+60);w[k]=gaussian_filter(w,12)[k];FM=np.clip(w[:,None]-abs(X+.5-1280)+.5,0,1)*np.clip(w,0,1)[:,None]
y0,y1,x0,x1=490,1850,800,1760;sub=(slice(y0,y1,2),slice(x0,x1,2));f=mmdface.fill(np.clip(C[sub],0,1),known[sub]);f=np.asarray(Image.fromarray((f.clip(0,1)*255).astype('u1')).resize((x1-x0,y1-y0),Image.BICUBIC)).astype(float)/255;sk=C.copy();km=np.clip(gaussian_filter(known.astype(float),2)*2-1,0,1)[y0:y1,x0:x1,None];sk[y0:y1,x0:x1]=C[y0:y1,x0:x1]*km+f*(1-km)
edge=np.clip((FM-.5)*2,0,1);d=distance_transform_edt(FM>.5);ol=np.clip((5.5-d)/3,0,1)*np.clip((YY-1150)/200,0,1)*.55;sk=sk*(1-ol[...,None])+(np.array([.80,.52,.42]) if ALICE else canon.SKIN*[.81,.58,.50])*ol[...,None];put('face',np.dstack([sk.clip(0,1),FM]),HK,HX,HZ)
P=mmdface.paint(Image.open(S/'../hi_std.png').convert('RGB'))
for s in 'LR':bx,i=P['blush'+s];a=np.asarray(i.resize((round((bx[1]-bx[0])*HK),round((bx[3]-bx[2])*HK)),Image.LANCZOS)).astype(float)/255;OUT['blush'+s]=(bleed(a),HK,bx[0],bx[3])
# mouth: inside drawn in (u,v) space, lips as strokes
i=Image.new('RGB',(400,320),(150,50,56));D=ImageDraw.Draw(i);D.ellipse((70,170,330,430),fill=(232,122,120));D.rectangle((0,0,400,44),fill=(253,249,245));a=np.asarray(i.resize((200,160),Image.LANCZOS)).astype(float)/255;OUT['mouthin']=(np.dstack([a,np.ones(a.shape[:2])]),HK,0,0)
y,x=np.mgrid[:24,:240];t=np.minimum(x,239-x)/239.;a=np.clip((9*np.clip(t*9+.35,0,1)-abs(y-11.5))+.5,0,1);OUT['lip']=(np.dstack([np.broadcast_to([.42,.20,.17],a.shape+(3,)),a]),HK,0,0)
# the shut eye: a broad stroke, .070 x .022 m, from the outer corner (left) to the inner one; the model bends it
y,x=np.mgrid[:264,:840];t=x/839.;v=(131.5-y)/12000;w=np.interp(t,[0,.035,.08,.16,.3,.5,.7,.88,.97,1],[.0003,.0024,.0038,.0043,.0046,.0047,.0041,.0025,.0009,.0002]);d=w-abs(v-.0009*np.clip(1-t/.09,0,1))
for u0,u1,v0,v1,b in((.20,.085,.0030,.0088,.0022),(.075,.10,-.0066,-.0020,-.0016),(.90,.985,.0008,.0050,.0011)):k=np.clip((v-v0)/(v1-v0),0,1);k=k if b>0 else 1-k;d=np.maximum(d,np.where((v>v0)&(v<v1),(abs(b)*(1-k)-abs(t-(u0+(u1-u0)*k if b>0 else u1+(u0-u1)*k))*.070*.7),-1)) # single lashes
a=np.clip(d*12000/2+.5,0,1);e=np.clip(1-d/.0016,0,1)*np.clip(abs(t-.5)*2.6-.3,.15,1);c=np.array([.17,.165,.215])*(1-e[...,None]*.6)+np.array([.38,.21,.20])*e[...,None]*.6
a,c=[q.reshape(132,2,420,2,-1).mean((1,3)) for q in(a[...,None],c)];OUT['lidline']=(np.dstack([c,a]),HK,0,0)
# neck: closed up behind the chin
NECK=np.array([.975,.735,.655])
if not ALICE:
    q=rd('r_torso');x,z=grid(q,LK,LX,LZ);m=(abs(x)<.02)&(z>1.44)&(z<1.479)&(q[...,3]>.98);v=q[m][:,:3];v=v[canon.shadeless(v,canon.SKIN*[.98,.88,.82])<.16] if len(v) else v;NECK=np.median(v,0) if len(v)>80 else canon.SKIN*[.985,.82,.79]
HW=74
if not ALICE: # as wide as the model's own neck, whose ragged upper end is hidden
    m=(q[...,3]>.9)&(canon.shadeless(q[...,:3],NECK)<.09)&(abs(x)<.09);r=m&(z>1.452)&(z<1.466);w=r.sum(1)[r.any(1)];HW=float(np.clip(np.median(w)/2,44,110)) if len(w)>5 else 60.
    t,k,x0,z0=OUT['torso'];x,z=grid(t,k,x0,z0);c=(canon.shadeless(t[...,:3],NECK)<.12)&(abs(x)>HW/2000-.0005)&(abs(x)<.12)&(z>1.466);t[...,3]*=~binary_dilation(c,iterations=2)
a=np.zeros((260,360,4));yy,xx=np.mgrid[:260,:360];a[...,:3]=NECK;a[...,3]=np.clip(HW-abs(xx-180),0,1);OUT['neck']=(a,LK*1.0,-.09,1.585)
a=np.zeros((180,220,4));yy,xx=np.mgrid[:180,:220];a[...,:3]=NECK;a[...,3]=np.clip((56-abs(xx-110))/4,0,1)*np.clip((174-yy)/10,0,1);OUT['neckfront']=(a,LK*1.0,-.055,1.560)
l2d_clean.clean(OUT,grid,ALICE)
if ALICE:l2d_art.redraw(OUT,grid,fu,fl,XL,XR,np.asarray(Image.open(S/'r_all.png'))[...,3]/255.,None)
np.savez(S/'layers.npz',**{n:(v[0].clip(0,1)*255+.5).astype('u1') for n,v in OUT.items()},meta=np.array([(n,*v[1:]) for n,v in OUT.items()],dtype='U32'),up=up,lo=lo)
print('layers',len(OUT),{n:v[0].shape[:2] for n,v in OUT.items()})
if __name__=='__main__':
    fs=list(OUT);w,hh=300,300;o=Image.new('RGB',(8*w,-(-len(fs)//8)*hh),(150,170,150));d=ImageDraw.Draw(o)
    for j,n in enumerate(fs):p=Image.fromarray((OUT[n][0].clip(0,1)*255).astype('u1'),'RGBA');p.thumbnail((w-6,hh-20));o.paste(p,(j%8*w+3,j//8*hh+16),p);d.text((j%8*w+4,j//8*hh+3),n,fill=0)
    o.save(S/'layers.png')
