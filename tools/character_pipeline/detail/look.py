# The look of the 3D versions: a more pointed chin ("jaw") for every reduced mesh, and for Alice her texture
# painted anew in the colours of her character sheet, at 4096 pixels. The meshes and pictures the marks were
# found on stay as they are; the exporters take positions from look_<mesh>.npz and colours from look.png.
import os
os.environ['OPENBLAS_NUM_THREADS']='1' # painted in threads; parallel BLAS calls from them crash
import json,struct,sys,numpy as np
from concurrent.futures import ThreadPoolExecutor
from PIL import Image,ImageDraw
from scipy.interpolate import PchipInterpolator
from scipy.ndimage import gaussian_filter,distance_transform_edt,binary_dilation
from scipy.sparse import coo_matrix
from scipy.sparse.csgraph import connected_components
from scipy.spatial import cKDTree
import canon
S=canon.WORK;JAW=float(json.loads(os.environ.get('RMC_PROFILE') or '{}').get('jaw',0));LUM=np.array([.3,.59,.11])
# ---- the chin
def vertex_colours(A,name):
    t=np.asarray(Image.open(S/f'{name}.png').convert('RGB'))/255.;H,W=t.shape[:2];c=t[((1-A['uv'][:,1])%1*(H-1)).astype(int),(A['uv'][:,0]%1*(W-1)).astype(int)];o=np.zeros((len(A['pos']),3));k=np.zeros(len(o));np.add.at(o,A['lv'],c);np.add.at(k,A['lv'],1);return o/np.maximum(k,1)[:,None]
def face_part(P,col,head): # head points that are skin, by the vote of their neighbours, so that dark dots move along
    sk=(col[:,0]>.80)&(col[:,2]>.64) if canon.ALICE else canon.skin_like(col,.12);i=np.where(head)[0];_,k=cKDTree(P[i]).query(P[i],k=min(9,len(i)));m=np.zeros(len(P),bool);m[i]=sk[i][k].mean(1)>.5;return m
def width(P,m,z): # half width of the face at these heights
    q=P[m&(P[:,1]<-.02)];w=np.array([np.percentile(abs(q[abs(q[:,2]-v)<.005,0]),97) if (abs(q[:,2]-v)<.005).sum()>3 else np.nan for v in z]);g=np.isfinite(w);return gaussian_filter(np.interp(z,z[g],w[g]),1.2)
G=PchipInterpolator([0,.012,.035,.13,.28,.475,.72,1],[0,.05,.105,.255,.44,.65,.855,1]) # outline from the tip up to the cheeks, as in the Live2D version
def chin_rule():
    A=canon.load_mesh('mmd');P=canon.to_std(A['pos']);n=[str(x).replace('mixamorig:','') for x in A['names']];m=face_part(P,vertex_colours(A,'mmd'),A['w'][:,n.index('Head')]>.9)&(P[:,2]>1.47)&(P[:,2]<1.60)
    q=P[m&(P[:,1]<-.10)&(abs(P[:,0])<.03)];tip=q[:,2].min();top=1.566;z=np.linspace(tip,top,40);w=width(P,m,z);new=G(np.clip((z-tip+.004)/(top-tip+.004),0,1))*w[-1];r=1-JAW+JAW*np.minimum(new/np.maximum(w,1e-4),1);r=gaussian_filter(np.r_[r,np.ones(12)],1.5)[:40];r[-1]=1;print('chin tip',round(tip,4),'cheek half width',round(w[-1],4),'narrowed to',r[::6].round(2));return z,np.clip(r,.30,1),tip
def reshape(name,rule):
    z,r,tip=rule;A=canon.load_mesh(name);R=A['pos'].astype(float);P=canon.to_std(R);n=[str(x).replace('mixamorig:','') for x in A['names']];h=A['w'][:,n.index('Head')];m=face_part(P,vertex_colours(A,name),h>.5)&(P[:,2]<z[-1]+.01)&(P[:,2]>tip-.03)
    s=np.interp(P[:,2],z,r);f=np.clip((-.035-P[:,1])/.045,0,1);f=f*f*(3-2*f)*m*np.clip((P[:,2]-tip+.03)/.02,0,1)*np.clip((h-.5)/.4,0,1);k=1-(1-s)*f;Q=P.copy();Q[:,0]*=k;Q[:,2]-=JAW*.004*f*np.clip(1-(P[:,2]-tip)/.025,0,1)*np.clip(1-abs(P[:,0])/.05,0,1)
    p=canon.to_real(Q);p[~(f>0)]=R[~(f>0)];T=A['lv'][A['tri']].astype(int)
    def normals(v):n=np.cross(v[T[:,1]]-v[T[:,0]],v[T[:,2]]-v[T[:,0]]);o=np.zeros_like(v);[np.add.at(o,T[:,i],n) for i in range(3)];return o/np.maximum(np.linalg.norm(o,axis=1,keepdims=True),1e-12)
    N=A['nrm'].astype(float);d=normals(p)-normals(R);N=N+d*(np.linalg.norm(d,axis=1,keepdims=True)>1e-4);N/=np.maximum(np.linalg.norm(N,axis=1,keepdims=True),1e-12);print(name,'chin points',int((f>0).sum()),'moved up to mm',round(1000*np.linalg.norm(p-R,axis=1).max(),1))
    s,x0,z0=canon.CFG.get('scale',1.),canon.CFG.get('x0',0.),canon.CFG.get('z0',0.);np.savez(S/f'look_{name}.npz',pos=p/s+[x0,0,z0],nrm=N)
# ---- Alice's texture
def read_glb(path):
    b=open(path,'rb').read();n=struct.unpack('<I',b[12:16])[0];j=json.loads(b[20:20+n]);B=b[28+n:]
    def acc(i):a=j['accessors'][i];v=j['bufferViews'][a['bufferView']];t={5126:'<f4',5123:'<u2',5125:'<u4',5121:'u1'}[a['componentType']];c={'SCALAR':1,'VEC2':2,'VEC3':3,'VEC4':4}[a['type']];return np.frombuffer(B,t,a['count']*c,v.get('byteOffset',0)+a.get('byteOffset',0)).reshape(-1,c)
    p=j['meshes'][0]['primitives'][0];A=p['attributes'];f=lambda v:np.stack([v[:,0],-v[:,2],v[:,1]],1).astype(float);J=[j['nodes'][i]['name'].replace('mixamorig:','') for i in j['skins'][0]['joints']]
    W=np.zeros((j['accessors'][A['POSITION']]['count'],len(J)),np.float32);np.add.at(W,(np.arange(len(W))[:,None],acc(A['JOINTS_0']).astype(int)),acc(A['WEIGHTS_0']).astype(np.float32));return f(acc(A['POSITION'])),f(acc(A['NORMAL'])),acc(A['TEXCOORD_0']).astype(float),acc(p['indices']).reshape(-1,3).astype(int),W,J
def face_picture(k=6000): # the drawn face, straight from the front: x -.15 .. .15, z 1.75 .. 1.45
    import l2d_art as art
    X0,Z0,n=-.15,1.75,int(.3*k);grid=lambda a,k,x,z:(lambda q:(x+(q[1]+.5)/k,z-(q[0]+.5)/k))(np.mgrid[:a.shape[0],:a.shape[1]])
    q=lambda p:np.c_[(np.array(p,float)[:,0]-650)/6000,1.75-(np.array(p,float)[:,1]+500)/6000];up=q([(20,335),(65,300),(100,245),(160,190),(230,168),(300,168),(360,188),(405,232),(440,300)]);lo=q([(20,340),(80,400),(130,452),(200,492),(280,514),(350,500),(410,440),(440,330)]);fu,fl=PchipInterpolator(*up.T),PchipInterpolator(*lo.T);XL,XR=up[0,0],up[-1,0];OUT={}
    for s,sg in(('R',-1),('L',1)):
        x0=-.118 if sg<0 else .018;z0=1.665;a=np.zeros((round(.1*k),round(.1*k),4));X,Z=grid(a,k,x0,z0);m=-X*sg;ins=(m>XL)&(m<XR);U,L=fu(np.clip(m,XL,XR)),fl(np.clip(m,XL,XR));w=a.copy();w[...,3]=np.clip(np.minimum(U+.0012-Z,Z-L)*k+.5,0,1)*ins
        cx,cz=((280-650)/6000 if sg<0 else (1023-650)/6000),1.75-(345+500)/6000;hx,hz=((205-650)/6000 if sg<0 else (945-650)/6000),1.75-(255+500)/6000;i=a.copy();i[...,3]=np.clip((1-np.hypot((X-cx)/.0207,(Z-cz)/.0277))*80,0,1)
        h=np.ones_like(a);h[...,3]=np.maximum(np.clip((1-np.hypot((X-hx)/.0068,(Z-hz)/.0082))*26,0,1),np.clip((1-np.hypot((X-cx-.0085)/.0028,(Z-cz+.0115)/.0034))*11,0,1)*.85)
        b=np.zeros((round(.04*k),a.shape[1],4));bx,bz=grid(b,k,x0,1.695);ba=abs(bx)*4000;zz=1.93-(300+712+((ba-255)/105.)**2*26)/4000;t=np.clip((ba-118)/215,0,1);th=.0021*np.sin(np.pi*np.clip(t*.86+.07,0,1))**.7-.0003;b[...,3]=np.clip((th-abs(bz-zz))*k*.9+.5,0,1)*((bx*sg>.0295)&(bx*sg<.0835))*.95
        OUT.update({'lash'+s:(a.copy(),k,x0,z0),'white'+s:(w,k,x0,z0),'iris'+s:(i,k,x0,z0),'shine'+s:(h,k,x0,z0),'brow'+s:(b,k,x0,1.695)})
    art.eyes(OUT,fu,fl,XL,XR,grid);F=art.Canvas(4000,X0,Z0,1200,1200,ss=1);OUT['face']=(np.ones((1200,1200,4)),4000,X0,Z0);D=lambda *a:None
    art.face(OUT,np.zeros((2200,2560)),fu,XL,XR,grid);o=np.asarray(Image.fromarray((OUT['face'][0][...,:3].clip(0,1)*255+.5).astype('u1')).resize((n,n),Image.BICUBIC)).astype(float)/255;o=o[...,:3]
    def lay(a,x,z):
        j,i=round((x-X0)*k),round((Z0-z)*k);j0,i0=max(-j,0),max(-i,0);a=a[i0:,j0:];j,i=max(j,0),max(i,0);a=a[:n-i,:n-j];v=(slice(i,i+a.shape[0]),slice(j,j+a.shape[1]));al=a[...,3:];o[v]=o[v]*(1-al)+a[...,:3]*al
    for s in 'RL':
        w,ir,sh=OUT['white'+s][0],OUT['iris'+s][0],OUT['shine'+s][0];lay(w,*OUT['white'+s][2:])
        for a in(ir,sh):a=a.copy();a[...,3]*=w[...,3];lay(a,*OUT['iris'+s][2:]) # nothing outside the open eye
        lay(OUT['lash'+s][0],*OUT['lash'+s][2:]);lay(OUT['brow'+s][0],*OUT['brow'+s][2:])
    c=art.Canvas(k,-.04,1.55,480,240);c.stroke(np.array([(-.0125,1.5338),(-.005,1.5322),(.005,1.5322),(.0125,1.5338)])*[k,-k]+[.04*k,1.55*k],9,[.50,.21,.18],.95,(.25,.25));lay(c.done(),-.04,1.55);return o
def paint(source,size=4096):
    import l2d_art as art,l2d_clean
    P,N,UV,T,W,J=read_glb(source);ncomp,isl=connected_components(coo_matrix((np.ones(3*len(T)),(T.ravel(),T[:,[1,2,0]].ravel())),shape=(len(P),)*2),directed=False)
    src=Image.open(S/'mmd.png').convert('RGB');small=np.asarray(src).astype(float)/255;H=small.shape[0];col=small[(UV[:,1]%1*(H-1)).astype(int),(UV[:,0]%1*(H-1)).astype(int)]
    kids=[i for i,n in enumerate(J) if n.startswith('Bone_') and n not in('Bone_022','Bone_023')];hw=W[:,J.index('Head')]+W[:,kids].sum(1);share=lambda m:np.bincount(isl,m.astype(float),ncomp)/np.bincount(isl,minlength=ncomp)
    head=share(hw>.5)>.5;yel=(col[:,0]>.70)&(col[:,0]-col[:,2]>.24)&(col[:,1]-col[:,2]>.12);sk=(col[:,0]>.80)&(col[:,2]>.64)&(col[:,0]-col[:,2]>.04);y,s=share(yel),share(sk);inbox=(abs(abs(P[:,0])-.069)<.052)&(abs(P[:,2]-1.612)<.05)&(P[:,1]<-.05);eye=share(inbox)>.9
    face_=head&((s>y)&(s>.3)|eye&(y<.5));hair_=head&~face_&(y>.12);print('islands',ncomp,'face',int(face_.sum()),'hair',int(hair_.sum()))
    # which triangle, and which place on the body, every texel shows
    I=Image.new('I',(size,size),0);D=ImageDraw.Draw(I);Q=UV%1*size-.5
    for i,t in enumerate(T):D.polygon([tuple(Q[v]) for v in t],fill=i+1)
    I=np.asarray(I);far,near=distance_transform_edt(I==0,return_indices=True);yy,xx=np.where(far<14);a,b=near[0][yy,xx],near[1][yy,xx];tr=I[a,b]-1;q0,q1,q2=(Q[T[tr,i]] for i in range(3));d=(q1[:,1]-q2[:,1])*(q0[:,0]-q2[:,0])+(q2[:,0]-q1[:,0])*(q0[:,1]-q2[:,1]);d=np.where(abs(d)<1e-9,1e-9,d);u=((q1[:,1]-q2[:,1])*(b-q2[:,0])+(q2[:,0]-q1[:,0])*(a-q2[:,1]))/d;v=((q2[:,1]-q0[:,1])*(b-q2[:,0])+(q0[:,0]-q2[:,0])*(a-q2[:,1]))/d;B=np.stack([u,v,1-u-v],1).clip(0,1);B/=B.sum(1,keepdims=True)
    at=lambda V:sum(V[T[tr,i]]*(B[:,i:i+1] if V.ndim>1 else B[:,i]) for i in range(3));p,n=at(P),at(N);ti=isl[T[tr,0]];X,Y,Z=p.T;print('texels',len(p))
    # 1. stains: blue and purple on the brown sleeves
    c0=small.copy();wa=W[:,[i for i,x in enumerate(J) if x.endswith(('Arm','Shoulder'))]].sum(1);k=(yy//2)*0+(yy*H//size),xx*H//size;arm=np.zeros(c0.shape[:2],bool);arm[k]=(at(wa)>.5)&(Z>1.10)&(Z<1.47)&(abs(X)>.13);r,b_=c0[...,0],c0[...,2];brown=(b_-r<-.19)&(c0@LUM<.55);bad=binary_dilation(arm&~brown&(b_-r>-.18),iterations=5)&arm;good=arm&brown&~binary_dilation(bad,iterations=2);j=distance_transform_edt(~good,return_distances=False,return_indices=True);f=c0[j[0],j[1]];f=np.dstack([gaussian_filter(f[...,i],3) for i in range(3)]);w=np.clip(gaussian_filter(bad.astype(float),1)*2,0,1)[...,None];c0=c0*(1-w)+f*w;print('stained texels',int(bad.sum()))
    # 2. clothes and skin: blotches off, colours of the sheet, clean cels at double size
    c2=l2d_clean.flatten(c0,np.ones(c0.shape[:2]),.045,2);c1=art.recolour(l2d_clean.crisp(c2));n_=4;st=H//n_;m=24;O=np.zeros((H*2,H*2,3),np.float32)
    def tile(ij):i,j=ij;y0,y1,x0,x1=max(i*st-m,0),min((i+1)*st+m,H),max(j*st-m,0),min((j+1)*st+m,H);o=art.cels(c1[y0:y1,x0:x1],np.ones((y1-y0,x1-x0)),1.7,True);O[i*st*2:(i+1)*st*2,j*st*2:(j+1)*st*2]=o[(i*st-y0)*2:(i*st-y0+st)*2,(j*st-x0)*2:(j*st-x0+st)*2]
    with ThreadPoolExecutor(4) as ex:list(ex.map(tile,[(i,j) for i in range(n_) for j in range(n_)]))
    if O.shape[0]!=size:O=np.asarray(Image.fromarray((O.clip(0,1)*255).astype('u1')).resize((size,size),Image.LANCZOS)).astype(np.float32)/255
    cx=O[yy,xx];pale=(cx[:,0]>.85)&(cx[:,0]-cx[:,2]>.05)&(cx[:,2]>.55);hand=at(W[:,[i for i,x in enumerate(J) if 'Hand' in x]].sum(1))>.6;k=hand&(cx[:,0]-cx[:,2]>.0);w=np.where(cx[k]@LUM<.80,.8,.45)[:,None];O[yy[k],xx[k]]=cx[k]*(1-w)+art.SKIN*w # no dots on the palms
    k=pale&~hair_[ti]&~face_[ti]&(Z>1.40)&(Z<1.50)&(abs(X)<.055)&(Y>-.13);O[yy[k],xx[k]]=art.SKSH # throat in the shade of the chin
    # 3. hair: one ramp of blondes; light wedges reach into the shade towards the tips, the texture's own lines stay
    old=c2;big=np.asarray(Image.fromarray((old.clip(0,1)*255).astype('u1')).resize((size,size),Image.BICUBIC)).astype(float)/255;co=big[yy,xx];hr=hair_[ti]&(co[:,0]-co[:,2]>-.02);g=np.random.default_rng(5);x,y_,z,l=X[hr],Y[hr],Z[hr],(co@LUM)[hr];tail=(at(W[:,kids].sum(1))[hr]>.5)&(abs(x)>.13);ang=np.arctan2(x,-(y_+.02));t=np.clip((1.765-z)/(.145+.09*np.clip((abs(ang)-.55)/.5,0,1)),0,1)
    zb=np.arange(1.10,1.80,.02)
    for sg in(1,-1): # along the tails: angle round their middle line
        e=tail&(x*sg>0);h=np.digitize(z[e],zb);mx,my=[np.array([v[e][h==i].mean() if (h==i).any() else np.nan for i in range(len(zb)+1)]) for v in(x,y_)];ok=np.isfinite(mx);i=np.arange(len(mx));mx,my=np.interp(i,i[ok],mx[ok]),np.interp(i,i[ok],my[ok]);zz=(z[e]-1.10)/.02+.5;ang[e]=np.arctan2(x[e]-np.interp(zz,i,mx),-(y_[e]-np.interp(zz,i,my)))+10*sg;t[e]=np.clip((1.74-z[e])/.58,0,1)
    kn=np.arange(-14,14.1,.07);kn=kn+g.uniform(-.025,.025,len(kn));ed=np.interp(ang,kn,np.where(np.arange(len(kn))%2,g.uniform(.62,1.05,len(kn)),g.uniform(.34,.52,len(kn))));ed=np.where(tail,.30+(ed-.34)*.36,ed);sh=np.clip((t-ed)/.018,0,1)*.9;base=art.LIGHT*(1-t[:,None])+art.BASE*t[:,None];hc=base*(1-sh[:,None])+(art.TAN*(1-.25*t[:,None])+art.BASE*.25*t[:,None])*sh[:,None]
    dk=np.clip((.80-l)/.10,0,1)[:,None]*(1-np.clip((.60-l)/.12,0,1)[:,None]);hc=hc*(1-dk*.75)+art.TAN*dk*.75;ln=np.clip((.60-l)/.16,0,1)[:,None]*.8;hc=hc*(1-ln)+(art.LINE*.75+art.TAN*.25)*ln
    zg=1.742+.010*np.interp(ang*1.5%1,[0,.18,.3,.55,.7,.9,1],[-.6,.8,-.9,.3,-.4,1,-.6]);hi=(~tail)&(abs(ang)<1.5);w=(np.clip(1.6-abs(z-zg)/.0009,0,1)*hi*.85*(l>.6))[:,None];hc=hc*(1-w)+w;O[yy[hr],xx[hr]]=hc
    # 4. face
    F=face_picture();Image.fromarray((F*255+.5).clip(0,255).astype('u1')).save(S/'hi_look.png');fc=face_[ti];x,y_,z=X[fc],Y[fc],Z[fc];k=len(F)/.3;i,j=((1.75-z)*k).astype(int).clip(0,len(F)-1),((x+.15)*k).astype(int).clip(0,len(F)-1);front=np.clip((-n[fc,1]-.12)/.25,0,1)*(z>1.465)*(y_<-.02);front=np.where(eye[ti[fc]],1,front);under=np.clip((-n[fc,2]-.35)/.35,0,1)*np.clip((1.505-z)/.015,0,1)*np.clip((.07-abs(x))/.02,0,1);throat=(z<1.495)&(y_>-.125);under=np.where(throat,1,under);front=np.where(throat,0,front);sk=art.SKIN*(1-under[:,None])+art.SKSH*under[:,None];w=front[:,None];O[yy[fc],xx[fc]]=sk*(1-w)+F[i,j]*w
    # 5. metal parts and the star, drawn from the front onto whatever is foremost there
    dep=np.full((1000,800),9.);gi,gj=((1.95-Z)*500).astype(int).clip(0,999),((X+.8)*500).astype(int).clip(0,799);np.minimum.at(dep,(gi,gj),Y);vis=(Y<dep[gi,gj]+.012)&(n[:,1]<-.15);L={'torso':(np.zeros((1400,800,4)),4000,-.1,1.45)};art.fittings(L,skirt=False);art.star(L,1.419);L=L['torso'][0];i,j=((1.45-Z)*4000).round().astype(int),((X+.1)*4000).round().astype(int);e=np.where(vis&(i>=0)&(i<1400)&(j>=0)&(j<800)&~(hair_|face_)[ti])[0];q=L[i[e],j[e]];O[yy[e],xx[e]]=O[yy[e],xx[e]]*(1-q[:,3:])+q[:,:3]*q[:,3:]
    Image.fromarray((O.clip(0,1)*255+.5).astype('u1')).save(S/'look.png')
if __name__=='__main__':
    names=sys.argv[1:]
    if JAW:
        r=chin_rule();[reshape(n,r) for n in names]
    if canon.ALICE:paint(os.environ['RMC_SOURCE'])
