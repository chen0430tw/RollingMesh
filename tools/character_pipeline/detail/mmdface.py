# Expression patches: skin-coloured overlays with painted closed eyes, mouths and brows.
# Everything in Blender metres, seen from the front: screen x = x, screen up = z, front = -y.
import numpy as np
from PIL import Image,ImageDraw,ImageFilter
from scipy.ndimage import gaussian_filter
import canon
DARK=(58,38,40);BROW=(128,84,56) if canon.ALICE or not canon.CFG else tuple(int(v*255) for v in np.clip(np.array(canon.HAIR)*.62,0,.62))
def curve(d,T,pts,w,col): # tapered stroke through quadratic points, in metres
    a,b,c=map(np.array,pts);t=np.linspace(0,1,160)[:,None];p=(1-t)**2*a+2*t*(1-t)*b+t*t*c
    for q,k in zip(p,t[:,0]):
        r=T.k*w/2*(.35+.65*np.sin(np.pi*min(max(k*.9+.05,0),1))**.6);x,y=T(q);d.ellipse((x-r,y-r,x+r,y+r),fill=col)
class Map:
    def __init__(s,box,k):s.x0,s.x1,s.z0,s.z1=box;s.k=k;s.size=(round((s.x1-s.x0)*k),round((s.z1-s.z0)*k))
    def __call__(s,p):return ((p[0]-s.x0)*s.k,(s.z1-p[1])*s.k)
def fill(a,known): # smooth fill of the unknown pixels from the ring around them
    im=Image.fromarray((np.dstack([a*known[...,None],known])*255).astype('u1').clip(0,255),'RGBA');out=np.zeros_like(a);w=np.zeros(known.shape)
    for s in(2,5,12,28,60,130):
        g=gaussian_filter(known.astype(float),s);v=np.dstack([gaussian_filter(a[...,c]*known,s) for c in range(3)])/np.maximum(g,1e-9)[...,None];m=(w==0)&(g>(.02 if s<130 else 0));out[m]=v[m];w[m]=1
    r=np.where(known[...,None],a,out)
    for _ in range(40): # relax to remove steps between the scales
        b=np.dstack([gaussian_filter(r[...,c],4) for c in range(3)]);r=np.where(known[...,None],a,b)
    return r
def skin(face,box,cen,rad,k=6000):
    T=Map(box,k);W,H=T.size;px=face.width/.3;c=face.crop([round(v) for v in((box[0]+.15)*px,(1.75-box[3])*px,(box[1]+.15)*px,(1.75-box[2])*px)]).resize(T.size,Image.LANCZOS)
    a=np.asarray(c.convert('RGB')).astype(float)/255;X,Y=np.meshgrid(np.arange(W)+.5,np.arange(H)+.5);x=X/k+box[0];z=box[3]-Y/k;r=np.hypot((x-cen[0])/rad[0],(z-cen[1])/rad[1])
    ok=(r>.97)&((a[...,2]>.68)&(a[...,0]>.9)&(a[...,0]-a[...,2]<.24)&(a[...,1]>.7) if canon.ALICE else canon.skin_like(a));ok&=gaussian_filter((~ok).astype(float),3)<.35
    f=fill(a,ok);al=np.clip((1.06-r)/.13,0,1);al=al*al*(3-2*al);al[r>1.06]=0
    return T,Image.fromarray((f*255).clip(0,255).astype('u1')),al
def finish(img,al,ink=None):
    o=img.convert('RGBA');A=al*255
    if ink is not None:A=np.maximum(A,np.asarray(ink).astype(float))
    o.putalpha(Image.fromarray(A.astype('u1')));return o
def paint(face):
    P={}
    for s,sg in(('L',1),('R',-1)): # her left eye is at +x
        m=lambda x,z:(sg*x,z);cen=(sg*.0692,1.6150);box=(min(sg*.022,sg*.116),max(sg*.022,sg*.116),1.569,1.661)
        T,b,al=skin(face,box,cen,(.0425,.0400))
        for name,mid,ends in(('blink',1.5895,(1.6040,1.6085)),('smile',1.6275,(1.6020,1.6000))):
            i=b.resize((b.width*2,b.height*2),Image.LANCZOS);D=ImageDraw.Draw(i);U=Map(box,12000);a,c=m(.0375,ends[0]),m(.1015,ends[1]);q=m(.069,2*mid-(ends[0]+ends[1])/2)
            curve(D,U,(a,q,c),.0046,DARK)
            if name=='blink':
                curve(D,U,(m(.0965,1.6040),m(.1015,1.6035),m(.1065,1.6060)),.0022,DARK);curve(D,U,(m(.0880,1.5995),m(.0945,1.5965),m(.1005,1.5975)),.0020,DARK);curve(D,U,(m(.043,1.6235),m(.069,1.6165),m(.095,1.6250)),.0009,(206,150,128))
            else:curve(D,U,(m(.0985,1.6050),m(.1035,1.6050),m(.1075,1.6085)),.0022,DARK)
            P[name+s]=(box,finish(i.resize(b.size,Image.LANCZOS),al))
        bx=(min(sg*.018,sg*.100),max(sg*.018,sg*.100),1.6555,1.6875);T,b,al=skin(face,bx,(sg*.058,1.6705),(.0385,.0150))
        for name,p in(('sad',((.0315,1.6785),(.056,1.6780),(.0850,1.6640))),('angry',((.0320,1.6640),(.055,1.6735),(.0850,1.6765)))):
            i=b.resize((b.width*2,b.height*2),Image.LANCZOS);curve(ImageDraw.Draw(i),Map(bx,12000),[m(*q) for q in p],.0028,BROW);P[name+s]=(bx,finish(i.resize(b.size,Image.LANCZOS),al))
        cb=(min(sg*.05,sg*.098),max(sg*.05,sg*.098),1.556,1.584);T=Map(cb,6000);X,Y=np.meshgrid(np.arange(T.size[0]),np.arange(T.size[1]));r=np.hypot((X/T.size[0]-.5)*2,(Y/T.size[1]-.5)*2)
        i=Image.new('RGB',(T.size[0]*2,T.size[1]*2),(247,128,122));D=ImageDraw.Draw(i);ink=Image.new('L',i.size,0);E=ImageDraw.Draw(ink);U=Map(cb,12000)
        for k in range(4):
            x=sg*(.062+.008*k)
            for d,c in((D,(214,82,84)),(E,190)):curve(d,U,((x-.0025,1.5655),(x,1.570),(x+.0025,1.5745)),.0010,c)
        P['blush'+s]=(cb,finish(i.resize(T.size,Image.LANCZOS),np.clip(1-r,0,1)**1.2*.75,ink.resize(T.size,Image.LANCZOS)))
    box=(-.037,.037,1.5065,1.5570);T,b,al=skin(face,box,(0,1.5320),(.0345,.0235))
    def mouth(shape,teeth=0,tongue=.45):
        i=b.resize((b.width*2,b.height*2),Image.LANCZOS);U=Map(box,12000);m=Image.new('L',i.size,0);pts=[U(p) for p in shape];ImageDraw.Draw(m).polygon(pts,fill=255)
        z=[p[1] for p in shape];x=[p[0] for p in shape];h=max(z)-min(z);w=max(x)-min(x);inner=Image.new('RGB',i.size,(146,48,54));D=ImageDraw.Draw(inner)
        if tongue:D.ellipse((*U((-w*.36,min(z)+h*tongue)),*U((w*.36,min(z)-h*.45))),fill=(230,120,118))
        if teeth:D.rectangle((*U((min(x),max(z)+.001)),*U((max(x),max(z)-h*teeth))),fill=(252,248,244))
        i.paste(inner,(0,0),m);ImageDraw.Draw(i).line(pts+pts[:2],fill=(122,58,48),width=13,joint='curve');return finish(i.resize(b.size,Image.LANCZOS),al)
    def lips(w,top,bot,flat=1.0): # closed outline: upper and lower lip as sine arcs with soft corners
        t=np.linspace(0,np.pi,50);u=[(-w*np.cos(a),1.5335+top*np.sin(a)**flat) for a in t];return u+[(w*np.cos(a),1.5335-bot*np.sin(a)**flat) for a in t[1:-1]]
    def line(*p):
        i=b.resize((b.width*2,b.height*2),Image.LANCZOS)
        for q in p:curve(ImageDraw.Draw(i),Map(box,12000),q,.0017,(122,58,48))
        return finish(i.resize(b.size,Image.LANCZOS),al)
    M={'a':mouth(lips(.0165,.0035,.0165,.75),.13),'i':mouth(lips(.0195,.0030,.0050,.6),.55,0),'u':mouth(lips(.0065,.0045,.0060),0,.3),'e':mouth(lips(.0165,.0030,.0100,.7),.20),'o':mouth(lips(.0105,.0060,.0130),0,.4),
     'grin':line(((-.0265,1.5385),(0,1.5250),(.0265,1.5385))),'frown':line(((-.0175,1.5290),(0,1.5385),(.0175,1.5290)))}
    for k,v in M.items():P[k]=(box,v)
    return P
def atlas(P,size=2048):
    A=Image.new('RGBA',(size,size),(250,225,210,0));x=y=h=0;R={}
    for k,(b,i) in P.items():
        if x+i.width+8>size:x=0;y+=h+8;h=0
        A.paste(i,(x+4,y+4));R[k]=(b,((x+4)/size,(y+4)/size,(x+4+i.width)/size,(y+4+i.height)/size));x+=i.width+8;h=max(h,i.height)
    assert y+h<size,y+h;return A,R
def surface(pos,nrm,col,head,tri):
    x,y,z=pos.T;m=head&(abs(x)<.115)&(z>1.495)&(z<1.70)&(nrm[:,1]<-.35)&((y<-.06)&~((col[:,2]<.66)&(col[:,0]>.75)) if canon.ALICE else canon.skin_like(col,.12))
    B=lambda x,z:np.stack([(x/.1)**i*((z-1.6)/.1)**j for i in(0,2,4) for j in range(5) if i+j<7],1)
    q=np.where(m)[0]
    for _ in range(12):
        c=np.linalg.lstsq(B(x[q],z[q]),y[q],rcond=None)[0];r=y-B(x,z)@c;s=max(.0025,1.8*np.median(abs(r[q])));q=np.where(m&(abs(r)<s*1.5))[0]
    print('face fit',len(q),'residual mm',(1000*np.std(r[q])).round(2),'max front',(-1000*r[q].min()).round(2))
    # everything that is really there in front of the smooth face: dense points on the non-hair triangles
    hair=(col[:,2]<.62)&(col[:,0]>.75) if canon.ALICE else canon.hair_like(col)&~((abs(abs(x)-.069)<.045)&(abs(z-1.612)<.045));T=tri[(head[tri]).all(1)&(~hair[tri]).all(1)];p=pos[T];T=T[(p[:,:,2].min(1)>1.5)&(p[:,:,2].max(1)<1.70)&(abs(p[:,:,0]).max(1)<.12)&(p[:,:,1].max(1)<(-.05 if canon.ALICE else np.percentile(y[q],98)+.03))]
    w=np.array([(i,j,8-i-j) for i in range(9) for j in range(9-i)])/8;Q=np.einsum('wk,tkc->twc',w,pos[T]).reshape(-1,3);R=Q[:,1]-B(Q[:,0],Q[:,2])@c;k=(R>-.014)&(R<.004);Q,R=Q[k],R[k];print('front points',len(Q),'eye bulge mm',(-1000*R.min()).round(1))
    from scipy.spatial import cKDTree
    tr=cKDTree(Q[:,[0,2]])
    def f(X,Z):
        base=B(X,Z)@c;return base-np.array([max(0,-R[n].min()) if n else 0 for n in tr.query_ball_point(np.c_[X,Z],.0055)])-.0009
    return f
def grid(f,box,uv,nx=22,nz=18):
    X,Z=np.meshgrid(np.linspace(box[0],box[1],nx),np.linspace(box[2],box[3],nz));Y=f(X.ravel(),Z.ravel()).reshape(X.shape);Y=np.minimum(Y,gaussian_filter(Y,1,mode='nearest'))
    gz,gx=np.gradient(Y,Z[:,0],X[0]);N=np.stack([gx,-np.ones_like(Y),gz],-1);N/=np.linalg.norm(N,axis=-1,keepdims=True)
    U=uv[0]+(uv[2]-uv[0])*(X-box[0])/(box[1]-box[0]);V=uv[3]+(uv[1]-uv[3])*(Z-box[2])/(box[3]-box[2]);T=[]
    for j in range(nz-1):
        for i in range(nx-1):a=j*nx+i;T+=[(a,a+1,a+nx+1),(a,a+nx+1,a+nx)] # counter-clockwise seen from the front
    return np.stack([X,Y,Z],-1).reshape(-1,3),N.reshape(-1,3),np.stack([U,V],-1).reshape(-1,2),np.array(T)
if __name__=='__main__':
    import sys
    f=Image.open(sys.argv[1]).convert('RGB');P=paint(f);o=[]
    def comp(ks):
        i=f.copy()
        for k in ks:b,p=P[k];q=p.resize((round((b[1]-b[0])/.3*i.width),round((b[3]-b[2])/.3*i.width)));i.paste(q,(round((b[0]+.15)/.3*i.width),round((1.75-b[3])/.3*i.width)),q)
        return i.crop((i.width//10,i.width//5,i.width*9//10,i.width*9//10)).resize((480,420))
    S=[['blinkL','blinkR'],['smileL','smileR','grin'],['a'],['i'],['u'],['e'],['o','sadL','sadR'],['frown','angryL','angryR','blushL','blushR']];o=Image.new('RGB',(1920,840))
    for k,s in enumerate(S):o.paste(comp(s),(k%4*480,k//4*420))
    o.save(sys.argv[2])
