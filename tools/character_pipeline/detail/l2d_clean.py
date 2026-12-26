# Cleaner paint for the Live2D layers: the model's texture is blurred and blotchy when seen this close.
from concurrent.futures import ThreadPoolExecutor
import numpy as np
from scipy.ndimage import gaussian_filter,binary_dilation,binary_erosion,distance_transform_edt,label,minimum_filter,maximum_filter
import mmdface
LUM=np.array([.3,.59,.11])
def soft(m,s):return gaussian_filter(m.astype(np.float32),s)
def flatten(c,al,tone=.045,rounds=2): # evens out blotches, keeps lines: wavelet steps weighted by likeness of colour
    c=c.astype(np.float32);al=(al>.02).astype(np.float32);K=[(-2,1),(-1,4),(0,6),(1,4),(2,1)]
    for r in range(rounds):
        for st in(1,2,4):
            s=c*0;w=np.zeros(c.shape[:2],np.float32);p=2*st;q=np.pad(c,((p,p),(p,p),(0,0)),mode='edge');qa=np.pad(al,p)
            for dy,a in K:
                for dx,b in K:
                    v=(slice(p+dy*st,p+dy*st+c.shape[0]),slice(p+dx*st,p+dx*st+c.shape[1]));n=q[v];g=a*b*qa[v]*np.exp(-((n-c)**2).sum(-1)/(2*tone*tone));s+=n*g[...,None];w+=g
            c=np.where(w[...,None]>1e-6,s/np.maximum(w,1e-6)[...,None],c)
    return c
def crisp(c,amount=.9,s=1.6): # sharper lines without light or dark rims beside them
    b=np.dstack([gaussian_filter(c[...,k],s) for k in range(3)]);lo=np.dstack([minimum_filter(c[...,k],5) for k in range(3)]);hi=np.dstack([maximum_filter(c[...,k],5) for k in range(3)]);c=np.clip(c+amount*(c-b),lo,hi);return np.dstack([gaussian_filter(c[...,k],.7) for k in range(3)]) # and no stairs
def even(a): # any layer
    o=a.copy();o[...,:3]=crisp(flatten(a[...,:3],a[...,3]));return o
def refill(c,bad,ok,step=2): # colour of `bad` from the clean pixels around it
    if not bad.any():return c
    ys,xs=np.where(bad.any(1))[0],np.where(bad.any(0))[0];e=70;v=(slice(max(ys[0]-e,0),ys[-1]+e),slice(max(xs[0]-e,0),xs[-1]+e));f=mmdface.fill(c[v].clip(0,1),(ok&~bad)[v]);w=np.clip(soft(bad[v],1.5)*2,0,1)[...,None];o=c.copy();o[v]=c[v]*(1-w)+f*w;return o
# ---- the standard figure (Alice): faults of her own texture
RAMP=np.array([[0,.20,.13,.07],[.30,.42,.27,.12],[.50,.68,.48,.24],[.66,.84,.64,.35],[.76,.93,.745,.43],[.82,.985,.81,.50],[.87,.998,.865,.56],[.915,1,.915,.66],[.95,1,.955,.76],[1,1,.98,.88]])
def blonde(a,edge=True,crumbs=True): # one ramp of hair colours: grey, pink and blue dirt takes the hair's own hue
    c=flatten(a[...,:3],a[...,3],.036,2);l=c@LUM;l=gaussian_filter(l+.6*(l-gaussian_filter(l,1.6)),.8);c=np.dstack([np.interp(l,RAMP[:,0],RAMP[:,k]) for k in(1,2,3)]);o=np.dstack([c,a[...,3]])
    if edge: # tidy outline: thin crumbs off, then an even thin line inside it
        al=a[...,3]>.5;d=distance_transform_edt(np.pad(al,1))[1:-1,1:-1];core=distance_transform_edt(~(d>4.5))<=7;al&=core|(not crumbs);l_,n=label(al);k=np.bincount(l_.ravel());k[0]=0;al=k[l_]>1500;s=np.clip((soft(al,2.2)-.5)*3.2+.5,0,1);o[...,3]=np.where(a[...,3]>.02,s,0)*np.clip(a[...,3]*4,0,1);d=distance_transform_edt(np.pad(s>.5,1))[1:-1,1:-1];w=(np.clip((4.5-d)/3,0,1)*.42)[...,None];o[...,:3]=o[...,:3]*(1-w)+np.array([.66,.45,.20])*w
    return o
def sleeve(a,where): # blue and purple stains on the brown coat
    c=a[...,:3];l=c@LUM;m=a[...,3]>.02;brown=m&(c[...,2]-c[...,0]<-.19)&(l<.55);bad=m&where&(l<.55)&(c[...,2]-c[...,0]>-.18);bad=binary_dilation(bad,iterations=9)&m&where;o=a.copy();o[...,:3]=refill(c,bad,brown&~binary_dilation(bad,iterations=2));return o
def alice(OUT,grid):
    for n in('armL','armR','under'):
        a,k,x,z=OUT[n];X,Z=grid(a,k,x,z);OUT[n]=(sleeve(a,(Z>1.10)&(abs(X)>.10)),k,x,z)
    # places on the tails where the mesh shows its inside or the texture is smeared: centre x, z and radii in metres
    for n,B in PATCH.items():
        a,k,x,z=OUT[n];X,Z=grid(a,k,x,z);bad=np.zeros(a.shape[:2],bool)
        for cx,cz,rx,rz,t in B:t=np.radians(t);u,v=(X-cx)*np.cos(t)+(Z-cz)*np.sin(t),-(X-cx)*np.sin(t)+(Z-cz)*np.cos(t);bad|=(u/rx)**2+(v/rz)**2<1
        a=a.copy();a[...,:3]=refill(a[...,:3],bad&(a[...,3]>.02),a[...,3]>.9);OUT[n]=(a,k,x,z)
    H=('tailL','tailR','hairfront','ahoge')
    with ThreadPoolExecutor(3) as pool:
        for n,a in zip(H,pool.map(lambda n:blonde(OUT[n][0],n!='ahoge',n=='hairfront'),H)):OUT[n]=(a,*OUT[n][1:])
    return OUT
PATCH=dict(tailL=[(.386,1.4095,.040,.022,-42),(.201,1.6135,.016,.012,0),(.216,1.582,.020,.018,0),(.171,1.6745,.018,.018,0),(.481,1.327,.012,.012,0)],
           tailR=[(-.336,1.4495,.013,.013,0),(-.3785,1.4035,.018,.014,45),(-.4185,1.390,.016,.012,45),(-.3635,1.457,.012,.010,0)])
def clean(OUT,grid,standard):
    if standard:alice(OUT,grid)
    todo=[n for n in OUT if not n.startswith(('lash','white','iris','shine','brow','blush','mouth','lip','neck')) and not (standard and n in('tailL','tailR','hairfront','ahoge'))]
    with ThreadPoolExecutor(3) as pool:
        for n,a in zip(todo,pool.map(lambda n:even(OUT[n][0]),todo)):OUT[n]=(a,*OUT[n][1:])
    return OUT
