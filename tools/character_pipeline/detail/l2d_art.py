# Alice's Live2D layers drawn anew as line art: bangs, tails, eyes and face as vector shapes in the colours of
# her character sheet; clothes keep their texture but get those colours and a thin line. Shapes stay where the
# texture had them, so rigging and physics do not change.
# Head shapes are in (dx, yy): 4000 px per metre, dx from the middle, yy down from z = 1.855.
from concurrent.futures import ThreadPoolExecutor
import numpy as np
from PIL import Image,ImageDraw
from scipy.interpolate import PchipInterpolator,CubicSpline
from scipy.ndimage import gaussian_filter,distance_transform_edt,binary_dilation,binary_erosion
from scipy.spatial import cKDTree
import l2d_clean
LUM=np.array([.3,.59,.11])
rgb=lambda *v:np.array(v,float)
LIGHT,BASE,TAN,DEEP,LINE=rgb(1,.972,.735),rgb(.998,.925,.615),rgb(.945,.755,.445),rgb(.90,.53,.31),rgb(.36,.205,.14)
SKIN,SKSH,BLUSH=rgb(1,.950,.885),rgb(.975,.795,.755),rgb(1,.79,.70)
step=lambda v,w=1.:np.clip(v/w+.5,0,1)
def curve(p,n=160):
    p=np.array(p,float);d=np.r_[0,np.cumsum(np.hypot(*np.diff(p,axis=0).T))];t=np.linspace(0,d[-1],n);return np.c_[CubicSpline(d,p[:,0],bc_type='natural')(t),CubicSpline(d,p[:,1],bc_type='natural')(t)]
def dense(p,step):
    p=np.asarray(p,float) if len(p)>=60 else curve(p,400);d=np.r_[0,np.cumsum(np.hypot(*np.diff(p,axis=0).T))];t=np.linspace(0,d[-1],max(int(d[-1]/step),60));return np.c_[np.interp(t,d,p[:,0]),np.interp(t,d,p[:,1])]
class Canvas:
    def __init__(s,k,x0,z0,w,h,ss=2):s.k,s.x0,s.z0,s.ss=k,x0,z0,ss;s.a=np.zeros((h*ss,w*ss,4),np.float32)
    def over(s,v,c,al):
        q=s.a[v];al=al[...,None];o=al+q[...,3:]*(1-al);q[...,:3]=np.where(o>1e-5,(c*al+q[...,:3]*q[...,3:]*(1-al))/np.maximum(o,1e-5),c);q[...,3:]=o
    def done(s):n=s.ss;h,w=s.a.shape[:2];p=s.a.copy();p[...,:3]*=p[...,3:];p=p.reshape(h//n,n,w//n,n,4).mean((1,3));p[...,:3]/=np.maximum(p[...,3:],1e-5);return p.astype(float)
    def box(s,P,pad):
        x0,y0=np.maximum(np.floor(P.min(0)-pad).astype(int),0);x1,y1=np.ceil(P.max(0)+pad).astype(int);return slice(y0,min(y1,s.a.shape[0])),slice(x0,min(x1,s.a.shape[1]))
    def mask(s,P,v):
        h,w=v[0].stop-v[0].start,v[1].stop-v[1].start;i=Image.new('L',(w,h));ImageDraw.Draw(i).polygon([(x-v[1].start,y-v[0].start) for x,y in P],fill=255);return gaussian_filter(np.asarray(i,np.float32)/255,.7)
    def stroke(s,p,w,c,al=1.,taper=(.25,.25),n=200): # a pen line, thin at the ends
        p=dense(p,1/s.ss)*s.ss;v=s.box(p,w*s.ss+3);o=np.array([v[1].start,v[0].start]);i=Image.new('1',(v[1].stop-v[1].start,v[0].stop-v[0].start));ImageDraw.Draw(i).line([tuple(q) for q in p[::4]-o]+[tuple(p[-1]-o)],fill=1,width=int(w*s.ss+7),joint='curve');y,x=np.nonzero(np.asarray(i)) # only the pixels beside the line
        if not len(x):return
        d,i=cKDTree(p).query(np.c_[x,y]+o);t=i/(len(p)-1);r=w*s.ss/2*np.minimum(np.clip(t/max(taper[0],1e-6),0,1)**.7,np.clip((1-t)/max(taper[1],1e-6),0,1)**.7);k=al*np.clip(r-d+.5,0,1)*np.clip(r*2,0,1);g=k>0;y,x,k=y[g]+v[0].start,x[g]+v[1].start,k[g][:,None].astype(np.float32);q=s.a[y,x];e=k+q[:,3:]*(1-k);s.a[y,x]=np.c_[(np.asarray(c,np.float32)*k+q[:,:3]*q[:,3:]*(1-k))/np.maximum(e,1e-5),e]
def lock(cv,L,R,seed=0,shade=.55,depth=.34,spikes=5,strands=4,deep=0,line=3.4,tip=.25,dark=0.,hl=0): # one tuft of hair between two edges, root first, tip last
    L,R=curve(L,1500)*cv.ss,curve(R,1500)*cv.ss;P=np.r_[L,R[::-1]];v=cv.box(P,8);m=cv.mask(P,v);g=np.random.default_rng(seed);C=(L+R)/2;W=np.maximum(np.hypot(*(R-L).T)/2,1.)
    y,x=np.mgrid[v[0].start:v[0].stop:4,v[1].start:v[1].stop:4];_,i=cKDTree(C[::3]).query(np.c_[x.ravel(),y.ravel()]);i=i*3;u=(R-L)[i];u/=np.maximum(np.hypot(*u.T),1e-6)[:,None];q=np.c_[x.ravel(),y.ravel()]-C[i];T=(i/(len(C)-1)).reshape(x.shape);S=((q*u).sum(1)/W[i]).reshape(x.shape);H=W[i].reshape(x.shape)
    up=lambda a:np.asarray(Image.fromarray(a.astype(np.float32)).resize((x.shape[1]*4,x.shape[0]*4),Image.BICUBIC))[:m.shape[0],:m.shape[1]]
    T,S,H=gaussian_filter(up(gaussian_filter(T,1.5)),2),gaussian_filter(up(gaussian_filter(S,1.2)),2).clip(-1.3,1.3),up(H)
    c=LIGHT*(1-np.clip(T*1.2,0,1)[...,None])+BASE*np.clip(T*1.2,0,1)[...,None]
    e=np.sort(np.r_[-1.4,g.uniform(-1,1,spikes-1),1.4]);k=np.interp(S,np.ravel([[a,(a+b)/2] for a,b in zip(e[:-1],e[1:])]+[[1.4,1.5]]),np.ravel([[shade-depth*g.uniform(.1,1),shade+depth*g.uniform(.3,1)] for _ in e[:-1]]+[[shade,shade]])) # light wedges reach into the shade
    a=np.clip((T-k)/.02,0,1)*np.clip(1.15-np.clip((T-.86)/.14,0,1)*.7,0,1);t=np.clip((T-k)/.5,0,1)[...,None];c=c*(1-a[...,None]*.92)+(TAN*(1-t*.35)+(BASE*.98)*t*.35)*a[...,None]*.92
    if deep:b=np.clip((S*np.sign(deep)-(1.02-abs(deep)*np.sin(np.pi*np.clip((T-.12)/.8,0,1))))/.03,0,1)[...,None];c=c*(1-b)+DEEP*b
    for j in range(strands):
        s0,s1,a0,a1=g.uniform(-.8,.8),g.uniform(-.25,.25),g.uniform(.05,.4),g.uniform(.6,.97);w=.75*cv.ss*np.sin(np.pi*np.clip((T-a0)/(a1-a0),0,1)).clip(0)**.6;b=(np.clip(w-abs(S-s0-s1*(T-a0)*(1-abs(s0)))*H+.5,0,1)*(w>.05)*.62)[...,None];c=c*(1-b)+(LINE*.55+TAN*.45)*b
    if hl:b=(np.clip(1.2*cv.ss-abs(T-hl-np.interp(S,[-1,-.62,-.45,-.1,.08,.4,.6,1],[.010,-.014,.016,-.006,.022,-.016,.004,-.012]))*len(C)*np.hypot(*np.diff(C,axis=0).T).mean(),0,1)*(abs(S)<.86)*.85)[...,None];c=c*(1-b)+b
    c=c*(1-dark)+dark*TAN*.93;cv.over(v,c.astype(np.float32),m)
    for p in(L,R):cv.stroke(p[15:]/cv.ss,line,LINE,.95,(.10,tip))
M=lambda p:[(-x,y) for x,y in p] # the other side
def head_canvas():return Canvas(4000,-.32,1.93,2560,2200)
def at(p):return[(1280+x,300+y) for x,y in p]
def bangs():
    cv=head_canvas();K=lambda L,R,**q:lock(cv,at(L),at(R),**q)
    for sg,f in((1,lambda p:p),(-1,M)):
        o=(0 if sg>0 else 50)
        def side(L,R,**q):K(*((L,R) if sg>0 else (M(R),M(L))),**q)
        # back to front: behind the ear, long lock beside the cheek, outer and inner bangs
        side([(300,190),(500,400),(560,760),(560,1060),(592,1345)],[(315,190),(580,420),(655,780),(645,1090),(592,1345)],seed=3+o,shade=.62,deep=.22,strands=3)
        side([(330,300),(420,560),(452,900),(430,1220),(318,1535)],[(360,205),(580,480),(607,860),(545,1240),(318,1535)],seed=4+o,shade=.60,deep=-.30,strands=5,hl=.36)
        side([(300,330),(392,600),(428,850),(420,1080),(432,1270)],[(330,330),(500,560),(548,850),(520,1090),(432,1270)],seed=5+o,shade=.58,strands=4)
        side([(16,214),(150,250),(292,450),(372,740),(424,1090)],[(20,190),(280,170),(476,410),(535,740),(424,1090)],seed=6+o,shade=.60,depth=.30,strands=6,hl=.42)
        side([(12,222),(85,262),(150,430),(214,640),(296,850)],[(16,212),(185,246),(318,440),(356,650),(296,850)],seed=7+o,shade=.56,strands=5,hl=.40)
    K([(-14,226),(-70,250),(-142,420),(-150,620),(-132,790)],[(-6,222),(10,300),(-20,500),(-70,660),(-132,790)],seed=11,shade=.55,strands=3)
    K([(4,226),(-10,300),(30,520),(74,680),(118,812)],[(12,222),(80,260),(150,430),(166,640),(118,812)],seed=12,shade=.55,strands=3)
    K([(-10,222),(-80,262),(-112,440),(-92,680),(-22,905)],[(8,222),(72,262),(104,440),(62,690),(-22,905)],seed=13,shade=.50,strands=5,deep=.14,hl=.36)
    # the parting: short dark strokes where the tufts start
    for a,b in(((-6,232),(-80,212)),((8,232),(78,206)),((-2,226),(-34,170)),((4,226),(46,166))):cv.stroke(at([a,((a[0]+b[0])/2,(a[1]+b[1])/2-7),b]),5,LINE,.9,(.02,.9))
    return cv.done()
def cap(): # crown under the bangs, so no skin shows between the tufts
    cv=head_canvas();o=[(0,82),(210,108),(385,196),(515,345),(590,520),(612,700)];p=curve(M(o[1:])[::-1]+o,300);P=np.r_[np.array(at(p)),np.array(at([(520,640),(350,380),(150,300),(0,290),(-150,300),(-350,380),(-520,640)]))]*cv.ss;v=cv.box(P,8);m=cv.mask(P,v);y=np.mgrid[v][0]/cv.ss-300;t=np.clip((y-90)/420,0,1)[...,None];cv.over(v,(LIGHT*(1-t)+BASE*t).astype(np.float32),m);cv.stroke(at(p),4,LINE,.95,(.02,.02))
    for i,x in enumerate((-430,-300,-170,175,310,440)):cv.stroke(at([(x*.10,196),(x*.55,150+abs(x)*.05),(x,190+abs(x)*.34)]),2.2,LINE*.6+TAN*.4,.7,(.3,.7))
    return cv.done()
def ribbonlock(cv,sp,W,**q): # a tuft along a spine; W: half widths
    c=curve(sp,60);d=np.gradient(c,axis=0);d/=np.hypot(*d.T)[:,None];w=PchipInterpolator(np.linspace(0,1,len(W)),W)(np.linspace(0,1,60))[:,None];n=np.c_[-d[:,1],d[:,0]]*w;k=np.r_[np.arange(0,60,6),59];lock(cv,(c+n)[k],(c-n)[k],**q)
def tail(): # her left tail; pixels as in the 2000 px/m picture of the texture version, drawn 1.5 times larger
    f=1.5;cv=Canvas(3000,.10,1.80,1360,2040);o=np.array([(.146-.10)*2000,(1.80-1.7695)*2000]);K=lambda sp,W,**q:ribbonlock(cv,(np.array(sp,float)+o)*f,np.array(W)*f,**q)
    K([(180,335),(330,440),(455,560),(520,680),(545,800)],[3,15,14,9,0],seed=31,shade=.55,strands=1,tip=.5,line=2.8)
    K([(500,700),(552,840),(548,985),(500,1085),(398,1100)],[8,38,33,20,0],seed=32,shade=.30,depth=.25,deep=-.5,strands=2)
    K([(560,790),(690,890),(748,1020),(720,1130),(590,1205)],[4,17,18,13,0],seed=33,shade=.45,strands=1,line=2.8)
    K([(34,60),(60,170),(150,335),(320,520),(490,690),(596,880),(600,1065),(520,1190),(395,1232)],[12,46,66,66,62,66,58,32,0],seed=34,shade=.44,depth=.26,spikes=6,strands=7,deep=.42,hl=.27)
    K([(120,300),(262,500),(425,650),(545,840),(590,1010),(560,1130),(470,1195)],[4,22,28,30,24,14,0],seed=35,shade=.62,depth=.25,strands=3,deep=-.35)
    cv.stroke((np.array([(90,200),(300,340),(520,470),(640,640),(700,800)])+o)*f,3.6,LINE*.4+DEEP*.6,1,(.1,.6));cv.stroke((np.array([(420,640),(455,800),(430,960),(350,1050)])+o)*f,3.4,LINE*.4+DEEP*.6,1,(.2,.7));return cv.done(),3000,.10,1.80
def ahoge(a,k,x,z): # recoloured, with a line round it
    al=np.clip(gaussian_filter(a[...,3],2)*2.4-.7,0,1);d=distance_transform_edt(np.pad(al>.5,1))[1:-1,1:-1];t=np.linspace(0,1,a.shape[0])[:,None,None];s=np.clip((14-d)/8,0,1)[...,None]*.0;c=(BASE*(1-t)+TAN*t)*(1-s)+DEEP*s;w=np.clip((4.2-d)/1.6,0,1)[...,None];return np.dstack([c*(1-w)+LINE*w,al])
def headback(a,k,x,z): # seen when she turns: plain hair with a smooth outline and a few strands
    al=np.clip((gaussian_filter((a[...,3]>.5).astype(float),.0045*k)-.5)*.0045*k*2+.5,0,1);h,w=al.shape;d=distance_transform_edt(np.pad(al>.5,1))[1:-1,1:-1]*4000/k;y,q=np.mgrid[:h,:w];t=(y/h)[...,None];c=BASE*(1-t)+(BASE*.35+TAN*.65)*t;u=(q-w/2)/(np.sqrt(np.clip(1-((y-h*.45)/(h*.62))**2,.05,1))*w/2);g=np.random.default_rng(2)
    for e in np.r_[g.uniform(-.97,-.5,7),g.uniform(.5,.97,7)]:b=(np.clip(1.4-abs(u-e)*w/2*4000/k/1.3,0,1)*.45)[...,None];c=c*(1-b)+(LINE*.45+TAN*.55)*b
    b=np.clip((4.4-d)/1.6,0,1)[...,None]*.95;return np.dstack([c*(1-b)+LINE*b,al])
# ---- the face
def eyes(OUT,fu,fl,XL,XR,grid):
    ink,brown,teal=rgb(.13,.085,.10),rgb(.50,.27,.12),rgb(.09,.20,.25)
    for s,sg in(('R',-1),('L',1)):
        a,k,x0,z0=OUT['lash'+s];pad=90;h,w=a.shape[0]+2*pad,a.shape[1]+2*pad;x0-=pad/k;z0+=pad/k;X,Z=grid(np.zeros((h*2,w*2)),k*2,x0,z0);m=-X*sg;u=(m-XL)/(XR-XL) # 0: outer corner, 1: inner corner, for the eye on screen left
        U=fu(np.clip(m,XL,XR));Lw=fl(np.clip(m,XL,XR));th=np.interp(u,[-.07,-.02,.05,.2,.5,.8,1,1.03],[.0004,.0030,.0062,.0062,.0052,.0036,.0016,.0002]);ext=np.where(u<0,U-(-u)*.032,U);al=np.clip(np.minimum(ext+th*.72-Z,Z-(ext-th*.42))*k*2+.5,0,1)*(u>-.07)*(u<1.03)
        for u0,du,dz,b in((.10,-.115,.0095,.0011),(.20,-.075,.0088,.0009)): # single lashes at the outer side
            t=np.clip((Z-fu(XL+u0*(XR-XL)))/dz,0,1);c=XL+(u0+du*t**1.4)*(XR-XL);al=np.maximum(al,np.clip((b*(1-t)-abs(m-c))*k*2+.5,0,1)*(Z>fu(XL+u0*(XR-XL)))*(Z<fu(XL+u0*(XR-XL))+dz))
        lo=np.interp(u,[.02,.10,.22,.34,.45],[.0011,.0008,.0005,.0003,0]);al=np.maximum(al,np.clip((lo-abs(Z-Lw))*k*2+.5,0,1)*(u>.02)*(u<.45)*.75)
        q=np.clip(abs(u-.5)*2,0,1)[...,None]**2.2;c=(teal*.55+ink*.45)*(1-q)+(ink*(1-.55*np.clip((u-.6)/.4,0,1)[...,None])+brown*.55*np.clip((u-.6)/.4,0,1)[...,None])*q;half=lambda v:v.reshape(h,2,w,2,-1).mean((1,3));OUT['lash'+s]=(np.dstack([half(c),half(al[...,None])]),k,x0,z0)
        a,k,x0,z0=OUT['white'+s];X,Z=grid(a,k,x0,z0);U=fu(np.clip(-X*sg,XL,XR));t=np.clip((Z-(U-.013))/.004,0,1)[...,None];a[...,:3]=rgb(.995,.99,.99)*(1-t)+rgb(.80,.785,.80)*t
        a,k,x0,z0=OUT['iris'+s];h,w=a.shape[:2];ys,xs=np.where(a[...,3]>.5);cx,cy,RX,RY=(xs.min()+xs.max()+1)/2,(ys.min()+ys.max()+1)/2,(xs.max()-xs.min()+1)/2,(ys.max()-ys.min()+1)/2
        y,x=np.mgrid[:h*3,:w*3];ex,ey=((x+.5)/3-cx)/RX,((y+.5)/3-cy)/RY;r=np.hypot(ex,ey);ang=np.arctan2(ex,ey);t=np.clip((ey+1)/2,0,1)
        c=np.dstack([np.interp(t,[0,.22,.42,.62,.82,1],v) for v in([.15,.14,.07,.12,.42,.62],[.17,.21,.38,.60,.86,.97],[.25,.29,.41,.55,.72,.84])])
        ray=(.5+.5*np.sin(ang*17+np.sin(ang*5)*2))*np.clip((r-.38)/.2,0,1)*np.clip((.9-r)/.1,0,1)*(t>.38);c=c*(1-.20*ray[...,None])
        ring=np.exp(-((r-.60)/.05)**2)*np.clip((ey+.25)/.4,0,1)*.40;c=c*(1-ring[...,None])+rgb(.05,.33,.40)*ring[...,None]
        pu=step((1-np.hypot(ex/.27,(ey-.02)/.32))*RX*.8,1.6)[...,None];c=c*(1-pu*.88)+rgb(.04,.17,.24)*pu*.88;gl=np.exp(-(ex/.42)**2-((ey-.66)/.17)**2)[...,None]*.75;c=c*(1-gl)+rgb(.80,1,.90)*gl
        for dx,dy,b in((-.52,.40,.055),(.55,.33,.05),(.30,.62,.045),(-.28,.76,.035)):f=step((1-np.hypot((ex-dx)/b,(ey-dy)/b))*3,1)[...,None];c=c*(1-f*.8)+f*.8*rgb(.92,1,.97)
        rim=np.clip((r-.885)/.045,0,1)[...,None];c=c*(1-rim)+(rgb(.07,.12,.19)*(1-t[...,None]*.35)+rgb(.02,.20,.24)*t[...,None]*.35)*rim;al=np.clip((1-r)*RX*3+.5,0,1);v=np.dstack([c,al]).reshape(h,3,w,3,4).mean((1,3));OUT['iris'+s]=(v,k,x0,z0)
        a,k,x0,z0=OUT['brow'+s];a[...,:3]=rgb(.60,.43,.28)
def face(OUT,hair,fu,XL,XR,grid):
    a,k,x0,z0=OUT['face'];X,Z=grid(a,k,x0,z0);al=a[...,3];Y=(1.93-Z)*4000-300;D=X*4000;ax=abs(D);c=np.broadcast_to(SKIN,a.shape[:2]+(3,)).copy()
    g=np.exp(-((ax-300)/150)**2-((Y-1140)/88)**2)[...,None]*.50;c=c*(1-g)+BLUSH*g;g=np.clip((Y-1330)/260,0,1)[...,None]*.12;c=c*(1-g)+SKSH*g
    i0,j0=round((1.93-z0)*4000),round((x0+.32)*4000);sh=np.zeros(hair.shape);sh[26:]=hair[:-26];sh=gaussian_filter(sh,1.2)[i0:i0+a.shape[0],j0:j0+a.shape[1]][...,None]*.95;c=c*(1-sh)+SKSH*sh # the hair's shadow
    for sg in(1,-1): # hatched blush
        for j in range(5):
            u=(sg*D-(238+j*22))+(Y-1135)*.45;b=(np.clip(1.6-abs(u),0,1)*np.clip((30-abs(Y-1135-j%2*7))/16,0,1)*.38)[...,None];c=c*(1-b)+rgb(.93,.58,.50)*b
    b=np.clip((1-np.hypot((D+3)/5,(Y-1132)/8))*5,0,1)[...,None];c=c*(1-b)+rgb(.45,.26,.22)*b;b=(np.clip(1-np.hypot((D+14)/13,(Y-1112)/17),0,1)**.6)[...,None]*.9;c=c*(1-b)+b
    d=distance_transform_edt(np.pad(al>.5,1))[1:-1,1:-1];w=(np.clip((4.6-d)/1.6,0,1)*np.clip((Y-1000)/160,0,1)*.9)[...,None];c=c*(1-w)+rgb(.62,.31,.24)*w;OUT['face']=(np.dstack([c,al]),k,x0,z0)
# ---- clothes: colours of the texture and what they become
SRC=np.array([[.515,.315,.225],[.33,.15,.10],[.99,.76,.42],[.655,.115,.23],[.29,.245,.285],[.17,.17,.23],[.03,.36,.64],[.93,.95,.99],[.70,.75,.86],[.99,.90,.83],[.98,.75,.68],[.23,.15,.19],[.50,.27,.12]])
DST=np.array([[.655,.485,.405],[.42,.235,.19],[.975,.83,.36],[.775,.145,.325],[.375,.33,.405],[.235,.215,.30],[.10,.43,.80],[.99,.985,.99],[.77,.79,.88],[1,.95,.885],[.975,.80,.755],[.36,.175,.20],[.60,.35,.20]])
def recolour(c):
    f=c.reshape(-1,3);o=np.empty_like(f);
    for i in range(0,len(f),400000):q=f[i:i+400000];d=((q[:,None]-SRC)**2).sum(-1);w=np.exp(-(d-d.min(1,keepdims=True))/.006);w/=w.sum(1,keepdims=True);o[i:i+400000]=q+w@(DST-SRC)
    return o.reshape(c.shape).clip(0,1)
CELLS=np.r_[DST,np.array([[.56,.395,.325],[.50,.30,.25],[.86,.64,.26],[.60,.09,.26],[.47,.25,.13],[.15,.12,.19],[.88,.895,.95],[.72,.52,.42]])]
def cels(c,al,s=1.7,double=False): # the blurred texture as flat cels: every pixel joins one colour, cels get smooth edges, and inside each the shading stays soft
    h,w=al.shape;ys,xs=np.where(al>.02);y0,y1,x0,x1=max(ys.min()-8,0),ys.max()+8,max(xs.min()-8,0),xs.max()+8;v=(slice(y0,y1),slice(x0,x1));q=c[v].astype(np.float32);m=(al[v]>.02).astype(np.float32);H,W=m.shape
    up=lambda a:np.asarray(Image.fromarray(a).resize((W*2,H*2),Image.BICUBIC));u=np.dstack([up(q[...,k].copy()) for k in range(3)]);M=up(m).clip(0,1);best=np.full(M.shape,-1,np.float32);cl=np.zeros(M.shape,np.uint8);g=u[::4,::4][M[::4,::4]>.5];n=np.bincount(((g[:,None]-CELLS)**2).sum(-1).argmin(1),minlength=len(CELLS));CE=CELLS[n>max(12,len(g)*.0008)];D=np.stack([((u-k.astype(np.float32))**2).sum(-1) for k in CE]);D-=D.min(0)
    for i in range(len(CE)):
        g=gaussian_filter(np.exp(-D[i]/.004)*M,s);t=g>best;best[t]=g[t];cl[t]=i
    del D;o=np.zeros_like(u)
    for i in np.unique(cl):
        t=cl==i;yy,xx=np.where(t);e=(slice(max(yy.min()-30,0),yy.max()+30),slice(max(xx.min()-30,0),xx.max()+30));t=t[e];z=(binary_erosion(t,iterations=3)*M[e]).astype(np.float32);z=np.where(t,z+1e-3*M[e],0).astype(np.float32);g=gaussian_filter(z,9);f=np.dstack([gaussian_filter(u[e][...,k]*z,9) for k in range(3)])/np.maximum(g,1e-7)[...,None];f=np.where((g>1e-6)[...,None],f*.8+CE[i]*.2,CE[i]);o[e][t]=f[t]
    if double:return o[:h*2,:w*2]
    r=c.copy();r[v]=o.reshape(H,2,W,2,3).mean((1,3));return r
CUT=dict(torso=None,skirt=(-9,.79),coatL=(-9,.80),coatR=(-9,.80),armL=(-9,1.30),armR=(-9,1.30),legL=(-9,.74),legR=(-9,.74),coatback=(-9,.80)) # below this height an edge is a real one, not a seam between layers
def clothes(OUT,grid,whole):
    def one(n):
        a,k,x,z=OUT[n];a=a.copy();a[...,:3]=cels(recolour(a[...,:3]),a[...,3])
        if n in CUT:
            X,Z=grid(a,k,x,z);al=a[...,3];d=distance_transform_edt(np.pad(al>.5,1))[1:-1,1:-1];i=np.round((1.93-Z)*2000).astype(int).clip(0,whole.shape[0]-1);j=np.round((X+.75)*2000).astype(int).clip(0,whole.shape[1]-1);real=whole[i,j]<7
            if CUT[n]:real|=np.clip((CUT[n][1]-Z)/.01,0,1)>.5
            w=(np.clip((3.0-d)/1.4,0,1)*gaussian_filter(real.astype(float),2)*.85)[...,None];a[...,:3]=a[...,:3]*(1-w)+(a[...,:3]*.25+rgb(.17,.08,.07)*.75)*w
        return a,k,x,z
    N=('torso','skirt','coatL','coatR','armL','armR','legL','legR','coatback','under','hip')
    with ThreadPoolExecutor(4) as pool:OUT.update(zip(N,pool.map(one,N)))
NAVY,BLUE,SKY,BINK=rgb(.105,.15,.50),rgb(.13,.36,.80),rgb(.27,.58,.96),rgb(.05,.05,.24)
def band(cv,sp,W,turn=(),edge=3.2): # a flat ribbon: lit on one side, navy where it turns its back
    c=curve(sp,900)*cv.ss;t=np.linspace(0,1,900);d=np.gradient(c,axis=0);d/=np.hypot(*d.T)[:,None];w=PchipInterpolator(np.linspace(0,1,len(W)),W)(t)*cv.ss;n=np.c_[-d[:,1],d[:,0]]*w[:,None];A,B=c+n,c-n;P=np.r_[A,B[::-1]];v=cv.box(P,8);m=cv.mask(P,v);y,x=np.mgrid[v];q=np.c_[x.ravel(),y.ravel()];g=(m>0).ravel();i=np.zeros(len(q),int);i[g]=cKDTree(c[::3]).query(q[g])[1]*3
    S=(((q-c[i])*n[i]).sum(1)/np.maximum(w[i]**2,1)).reshape(x.shape);T=t[i].reshape(x.shape);a=np.clip((S-.15-.35*np.sin(T*7))/.10,0,1)[...,None];k=BLUE*(1-a)+SKY*a
    for t0,t1 in turn:b=(np.clip((T-t0-S*.02)/.012,0,1)*np.clip((t1-T+S*.03)/.012,0,1))[...,None];k=k*(1-b)+NAVY*b
    b=(np.clip(1-abs(S+.45)*w[i].reshape(x.shape)/cv.ss/1.1,0,1)*.35)[...,None];k=k*(1-b)+NAVY*b;cv.over(v,k.astype(np.float32),m)
    for e in(A,B):cv.stroke(e/cv.ss,edge,BINK,.95,(.01,.01))
    cv.stroke(np.linspace(A[-1],B[-1],60)/cv.ss,edge,BINK,.95,(.01,.01))
def ribbon(): # her left bow
    cv=Canvas(4000,.105,1.875,1180,1560);at=lambda p:[(x-420,y+80) for x,y in p]
    band(cv,at([(590,430),(700,545),(830,610),(990,680),(1120,770),(1172,860),(1184,965)]),[10,24,27,27,27,26,25],((.0,.10),(.60,.74)))
    band(cv,at([(575,420),(668,585),(772,750),(832,950),(836,1140),(768,1335)]),[10,24,28,29,26,16],((.0,.12),(.52,.66)))
    band(cv,at([(545,330),(620,215),(664,156),(706,176),(700,268),(620,318),(545,345)]),[14,22,20,18,20,22,16],((.42,.66),))
    band(cv,at([(545,345),(690,300),(815,290),(866,330),(848,440),(800,555),(715,520),(560,395)]),[16,28,27,24,26,26,26,14],((.36,.62),))
    K=curve(at([(520,262),(575,280),(600,350),(588,430),(545,470),(512,400),(508,320),(520,262)]),300)*cv.ss;v=cv.box(K,8);y,x=np.mgrid[v];g=np.clip((x-K[:,0].min())/np.ptp(K[:,0]),0,1)[...,None];cv.over(v,(NAVY*(1-g)+BLUE*g).astype(np.float32),cv.mask(K,v));cv.stroke(K/cv.ss,3.4,BINK,1,(.01,.01));cv.stroke(at([(530,300),(556,350),(548,430)]),2.6,BINK,.8);cv.stroke(at([(562,300),(580,360),(570,430)]),2.2,SKY,.8)
    return cv.done(),4000,.105,1.875
WHITE,SHADE,GREY=rgb(1,.995,1),rgb(.80,.83,.925),rgb(.35,.35,.47)
def shape(cv,P,c0,c1=None,line=2.2,ink=LINE): # a filled closed outline, shaded downwards
    P=P*cv.ss;v=cv.box(P,8);y=np.mgrid[v][0];g=np.clip((y-P[:,1].min())/np.ptp(P[:,1]),0,1)[...,None];cv.over(v,(c0*(1-g)+(c0 if c1 is None else c1)*g).astype(np.float32),cv.mask(P,v));cv.stroke(np.r_[P,P[:1]]/cv.ss,line,ink,.95,(.005,.005))
def poly(p):p=np.array(p,float);return np.concatenate([np.linspace(a,b,40,endpoint=False) for a,b in zip(p,np.r_[p[1:],p[:1]])])
def brooch(cv,at,y):
    a=np.arange(10)*np.pi/5;R=np.where(np.arange(10)%2,30,66);star=np.c_[np.sin(a)*R,-np.cos(a)*R];shape(cv,poly(at(star+[0,y])),rgb(1,.90,.42),rgb(.93,.66,.20),3.6,rgb(.45,.24,.08))
    for k in range(5):q=star[2*k];cv.stroke(np.linspace(at((0,y)),at(q*.88+[0,y]),60),2.2,rgb(.70,.43,.12),.9,(.01,.4))
    cv.stroke(at([(-22,y-22),(-10,y-32),(2,y-36)]),5,rgb(1,.99,.85),.95)
def star(OUT,z):cv=Canvas(4000,-.04,z+.03,320,240);brooch(cv,lambda p:np.array(p,float)+[160,120],0);stamp(OUT,'torso',cv)
def collar(OUT): # frilled collar, kerchief and star over the shirt of the texture; 4000 px/m, from x = 0, z = 1.52 down
    cv=Canvas(4000,-.11,1.535,880,900);at=lambda p:np.array(p,float)+[440,60]
    shape(cv,poly(at([(-262,130),(-250,330),(-214,492),(-120,680),(14,826),(120,690),(214,492),(250,330),(262,130),(150,60),(-150,60)])),WHITE,SHADE*.5+WHITE*.5,3,LINE);shape(cv,poly(at([(-84,20),(-60,200),(0,356),(60,200),(84,20)])),rgb(.965,.745,.70),rgb(.975,.79,.74),2.4,rgb(.62,.31,.24))
    for sg in(1,-1): # the frill: folds round the neck, back to front
        f=lambda p:at([(x*sg,y+34) for x,y in p])
        shape(cv,curve(f([(120,18),(205,0),(262,60),(258,140),(196,196),(120,140),(120,18)]),200),SHADE,SHADE*.93,2.6,GREY)
        for x,y,w,h in((232,120,60,120),(196,150,58,132),(156,178,58,140),(112,206,58,146),(66,232,56,150)):
            shape(cv,curve(f([(x-w*.42,y-h*.55),(x+w*.30,y-h*.62),(x+w*.62,y+h*.20),(x+w*.22,y+h*.42),(x-w*.10,y+h*.34),(x-w*.55,y+h*.46),(x-w*.42,y-h*.55)]),200),WHITE,SHADE*.45+WHITE*.55,2.6,GREY);cv.stroke(f([(x-w*.05,y-h*.42),(x+w*.06,y-h*.05),(x-w*.06,y+h*.30)]),2.2,GREY*.5+SHADE*.5,.9);cv.stroke(f([(x+w*.30,y-h*.40),(x+w*.36,y),(x+w*.24,y+h*.26)]),4.5,SHADE,.9)
        band(cv,f([(262,92),(192,196),(104,262),(0,290)]),[17,21,20,14],((.0,.12),),2.8)
    P=curve(at(np.array([(-26,318),(-76,440),(-150,560),(-176,640),(-118,628),(-78,682),(-20,664),(34,706),(74,660),(136,654),(170,590),(110,470),(28,318)])*[1.34,1.20]+[0,-64]),400);shape(cv,P,BLUE,SKY*.55+BLUE*.45,3,BINK)
    for a,w,c in(([(-10,340),(-78,500),(-152,682)],17,NAVY),([(8,345),(12,530),(-10,716)],15,NAVY),([(16,345),(86,512),(132,706)],17,NAVY),([(-4,350),(-34,530),(-74,716)],10,SKY),([(14,350),(50,530),(64,742)],10,SKY)):cv.stroke(at(a),w,c,.85,(.5,.35))
    cv.stroke(P[110:310]*.95+np.array([440,540])*.05,3,WHITE,.9,(.05,.05))
    brooch(cv,at,322);stamp(OUT,'torso',cv)
def stamp(OUT,name,cv,keep=None): # a drawing onto a layer
    b=cv.done().astype(np.float32);a,k,x,z=OUT[name];a=a.copy();b[...,:3]*=b[...,3:];f=int(round(cv.k/k));b=b.reshape(b.shape[0]//f,f,b.shape[1]//f,f,4).mean((1,3));j=round((cv.x0-x)*k);i=round((z-cv.z0)*k);u=max(-i,0)
    if u:a=np.pad(a,((u,0),(0,0),(0,0)));z+=u/k;i+=u # the frill reaches above the shirt
    b=b[:a.shape[0]-i,max(-j,0):max(-j,0)+a.shape[1]-max(j,0)];j=max(j,0);v=(slice(i,i+b.shape[0]),slice(j,j+b.shape[1]));o=a[v]
    if keep is not None:b=b*(1-gaussian_filter(keep(o).astype(np.float32),.8))[...,None]
    al=b[...,3:];n=al+o[...,3:]*(1-al);o[...,:3]=np.where(n>1e-4,(b[...,:3]+o[...,:3]*o[...,3:]*(1-al))/np.maximum(n,1e-4),o[...,:3]);o[...,3:]=n;OUT[name]=(a,k,x,z)
def fittings(OUT,skirt=True): # pearl, skull and square buckle, button; frill of the skirt
    GOLD,GOLDS,GINK,ink=rgb(1,.89,.45),rgb(.90,.67,.24),rgb(.44,.25,.08),rgb(.23,.10,.08);cv=Canvas(4000,-.06,1.29,560,1080);at=lambda x,z:(np.array([(np.atleast_1d(x)+.06)*4000,(1.29-np.atleast_1d(z))*4000])).T;ov=lambda x,z,a,b,n=160:at(x+a*np.cos(np.linspace(0,2*np.pi,n,endpoint=False)),z+b*np.sin(np.linspace(0,2*np.pi,n,endpoint=False)))
    shape(cv,ov(-.0052,1.264,.0088,.0088),rgb(.52,.32,.24),rgb(.34,.18,.14),3,ink);cv.stroke(ov(-.0052,1.264,.0056,.0056)[20:75],2.4,rgb(.78,.58,.47),.9)
    for x in(-.0072,-.0032):shape(cv,ov(x,1.264,.0009,.0009),ink,ink,1,ink)
    shape(cv,ov(-.0014,1.1915,.0092,.0092),GOLD,GOLDS,3,GINK);cv.stroke(ov(-.0014,1.1915,.0058,.0058)[45:85],4,rgb(1,.99,.88),.95)
    sk=np.array([(0,.0305),(.018,.0315),(.0325,.022),(.0365,.003),(.031,-.014),(.0215,-.0215),(.024,-.036),(.012,-.0385),(0,-.0365)]);q=curve(np.r_[sk,(sk*[-1,1])[::-1][1:]],420);shape(cv,at(q[:,0],q[:,1]+1.1475),GOLD,GOLDS,3.6,GINK)
    for g in(1,-1):
        e=curve([(g*.0065,.004),(g*.0125,.0125),(g*.0225,.0095),(g*.0245,-.002),(g*.0165,-.0115),(g*.0085,-.0075),(g*.0065,.004)],160);shape(cv,at(e[:,0],e[:,1]+1.1475),rgb(.36,.19,.15),rgb(.50,.28,.20),3,GINK)
        cv.stroke(at(np.array([.010,.0195,.0290])*g,1.1475+np.array([.0265,.0265,.0185])),5,rgb(1,.985,.80),.9);cv.stroke(at(np.array([.0055,.0060])*g,1.1475+np.array([-.0255,-.0345])),2.6,GINK,.85)
    e=curve([(0,-.0095),(.0032,-.0165),(-.0032,-.0165),(0,-.0095)],80);shape(cv,at(e[:,0],e[:,1]+1.1475),rgb(.42,.22,.12),None,2,GINK);cv.stroke(at([0,0],1.1475+np.array([-.0265,-.0355])),2.6,GINK,.85)
    stamp(OUT,'torso',cv)
    cv=Canvas(4000,-.01,1.12,400,400);t=np.radians(-9);rot=lambda p:(np.array(p,float)@np.array([[np.cos(t),np.sin(t)],[-np.sin(t),np.cos(t)]]))*[4000,-4000]+[(.0375+.01)*4000,(1.12-1.0715)*4000];STEEL,DARK=rgb(.95,.965,.99),rgb(.62,.67,.76)
    def ring(a,b,c):q=[];[q.extend([(sx*(a-c)+c*np.cos(u0+u),sy*(b-c)+c*np.sin(u0+u)) for u in np.linspace(0,np.pi/2,14)]) for sx,sy,u0 in((1,1,0),(-1,1,np.pi/2),(-1,-1,np.pi),(1,-1,3*np.pi/2))];q=np.array(q);return rot(dense(np.r_[np.repeat(q,2,0)[:],q[:1]],.0004))
    shape(cv,ring(.0275,.0265,.006),STEEL,DARK,3.6,GREY*.75);shape(cv,ring(.0195,.0185,.003),rgb(.40,.24,.17),rgb(.34,.19,.14),3,GREY*.75);cv.stroke(rot([(-.0235,.020),(-.0235,0),(-.0235,-.019)]),4,rgb(1,1,1),.95);tong=np.array([(-.0265,.0030),(.0015,.0026),(.0040,0),(.0015,-.0026),(-.0265,-.0030)]);shape(cv,rot(poly(tong)),STEEL,DARK,3,GREY*.75);stamp(OUT,'torso',cv)
    if not skirt:return
    # frill: folds along the hem, their lower edge scalloped
    P=lambda q:np.array([(-.33+a/2000,1.38-b/2000) for a,b in q]);T,B=curve(P([(192,1004),(300,1046),(400,1073),(500,1090),(600,1096),(720,1102),(800,1106),(900,1094),(1000,1066),(1142,1008)]),600),curve(P([(146,1070),(240,1122),(345,1160),(440,1174),(540,1184),(650,1190),(760,1194),(880,1184),(985,1162),(1080,1124),(1172,1070)]),600);cv=Canvas(4000,-.28,.90,2240,560);at=lambda p:(np.asarray(p)-[-.28,.90])*[4000,-4000];g=np.random.default_rng(8);e=np.r_[0,np.cumsum(g.uniform(.75,1.3,15))];e=e/e[-1]*599;C=lambda A,t:A[int(np.clip(t,0,599))]
    base=np.r_[T,B[::-1]];shape(cv,at(base),SHADE,SHADE*.94,3,GREY)
    for i in range(15):
        a,b=e[i],e[i+1];w=b-a;m=(a+b)/2;d=C(B,m)-C(T,m);q=np.r_[np.linspace(C(T,a+w*.12),C(T,b-w*.12),20),np.linspace(C(T,b-w*.12),C(B,b+w*.06),20)[1:],curve([C(B,b+w*.06),C(B,b-w*.25)+d*.075,C(B,m)+d*.02,C(B,a+w*.22)+d*.085,C(B,a-w*.04)],40)[1:],np.linspace(C(B,a-w*.04),C(T,a+w*.12),20)[1:]];shape(cv,at(q),WHITE,WHITE*.72+SHADE*.28,3,GREY)
        for f0,f1,l,wd,c in((.34,.30,.72,7,SHADE),(.62,.70,.86,8,SHADE),(.40,.36,.55,2.4,GREY),(.70,.76,.62,2.4,GREY)):p0,p1=C(T,a+w*f0),C(B,a+w*f1);cv.stroke(at(np.linspace(p0,p0+(p1-p0)*l,60)),wd,c,.85,(.02,.8))
    cv.stroke(at(T),4,rgb(.17,.12,.17),.95,(.01,.01));stamp(OUT,'skirt',cv,lambda o:(o[...,0]-o[...,2]>.22)&(o[...,3]>.5))
def lapels(OUT,grid): # smears of shirt and lining on the shoulders become coat; the neck one even skin
    a,k,x,z=OUT['torso'];X,Z=grid(a,k,x,z);a=a.copy();c=a[...,:3];l=c@LUM;m=a[...,3]>.02;brown=(c[...,0]-c[...,2]>.12)&(l<.60);w=m&(abs(X)>.070)&(Z>1.425);bad=binary_dilation(w&~brown,iterations=6)&w;a[...,:3]=l2d_clean.refill(c,bad,brown&m&~binary_dilation(bad,iterations=2))
    ys,xs=np.where(m&(Z>1.40));v=slice(0,ys.max()+1);w=np.clip((abs(X[v])-.066)/.006,0,1)*np.clip((Z[v]-1.405)/.02,0,1);a[v][...,:3]=a[v][...,:3]*(1-w[...,None])+l2d_clean.flatten(a[v][...,:3],a[v][...,3],.085,2)*w[...,None]
    w=m&(abs(X)<.042)&(Z>1.478);skin=w&(c[...,0]-c[...,2]>.10)&(l>.55);bad=binary_dilation(w&(l<.55),iterations=5)&w
    if (skin&~bad).any():a[...,:3]=l2d_clean.refill(a[...,:3],bad,skin&~bad)
    OUT['torso']=(a,k,x,z)
def inside(OUT): # the open mouth in (u,v) space: a strip of teeth, dark corners, tongue; and the fold over the eye, a thin stroke
    a,k,x,z=OUT['mouthin'];v=np.mgrid[:160,:200];y,q=v[0]/160,(v[1]-100)/100;s=lambda v:(lambda t:t*t*(3-2*t))(np.clip(v,0,1))[...,None]
    e=s((1.06-abs(q))/.34);c=rgb(.62,.26,.27)*(1-e)+rgb(.88,.47,.45)*e;t=s((1-np.hypot(q/.74,(y-1.10)/.66))*5);c=c*(1-t)+rgb(.965,.60,.57)*t
    sh=s(1-(y-.22)/.16)*.35;c=c*(1-sh)+rgb(.70,.30,.31)*sh;w=step((.235-.05*q*q-y)*160,3)[...,None];OUT['mouthin']=(np.dstack([c*(1-w)+rgb(1,.985,.975)*w,np.ones((160,200))]),k,x,z)
    y,x=np.mgrid[:24,:240];b=np.clip(8*np.sin(np.pi*x/239)**.8-abs(y-11.5)+.5,0,1);OUT['fold']=(np.dstack([np.broadcast_to(rgb(.80,.52,.43),b.shape+(3,)),b*.8]),k,0,0)
def redraw(OUT,grid,fu,fl,XL,XR,whole,neck):
    whole=distance_transform_edt(np.pad(whole>.5,1))[1:-1,1:-1];clothes(OUT,grid,whole);lapels(OUT,grid);collar(OUT);fittings(OUT)
    with ThreadPoolExecutor(4) as pool:c,b,t,o=[f.result() for f in[pool.submit(g) for g in(cap,bangs,tail,ribbon)]]
    al=b[...,3:]+c[...,3:]*(1-b[...,3:]);hair=np.dstack([(b[...,:3]*b[...,3:]+c[...,:3]*c[...,3:]*(1-b[...,3:]))/np.maximum(al,1e-5),al]);OUT['hairfront']=crop(hair,4000,-.32,1.93)
    a,k,x,z=o;OUT['ribbonL']=crop(a,k,x,z);OUT['ribbonR']=crop(a[:,::-1],k,-x-a.shape[1]/k,z);a,k,x,z=t;OUT['tailL']=crop(a,k,x,z);OUT['tailR']=crop(a[:,::-1],k,-x-a.shape[1]/k,z)
    OUT['ahoge']=(ahoge(*OUT['ahoge']),*OUT['ahoge'][1:]);OUT['headback']=(headback(*OUT['headback']),*OUT['headback'][1:])
    eyes(OUT,fu,fl,XL,XR,grid);face(OUT,hair[...,3],fu,XL,XR,grid)
    inside(OUT)
    a=OUT['lip'][0];a[...,:3]=rgb(.42,.19,.17)
    for n in('neck','neckfront'):OUT[n][0][...,:3]=rgb(.965,.745,.70)
    return OUT
def crop(a,k,x,z,pad=6):
    ys,xs=np.where(a[...,3]>.004);y0,y1,x0,x1=max(ys.min()-pad,0),ys.max()+pad,max(xs.min()-pad,0),xs.max()+pad;b=a[y0:y1,x0:x1];i=distance_transform_edt(b[...,3]<.02,return_distances=False,return_indices=True);b=b.copy();b[...,:3]=b[...,:3][i[0],i[1]];return b,k,x+x0/k,z-y0/k
