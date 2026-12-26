# Read the written file back and pose it as San Andreas does: bone-local rotations from
# another ped, this model's own joint offsets. Software render.
import numpy as np,os,sys
from pathlib import Path
from PIL import Image
from dffread import read
NAME,FILE=os.environ['RMC_NAME'],os.environ['RMC_ID'];R4=os.environ['RMC_SA_REFERENCE'];O=Path(os.environ['RMC_OUT'])/sys.argv[1]
d=read(str(O/(FILE+'.dff')));tex=np.asarray(Image.open(next(f for f in(Path(os.environ['RMC_WORK'])/n for n in('look.png','sa.png')) if f.is_file())).convert('RGB').resize((1024,1024)))
def signs(q):
    p=q['pos'][q['tri']];n=np.cross(p[:,1]-p[:,0],p[:,2]-p[:,0]);return ((n*q['nrm'][q['tri']].mean(1)).sum(1)>0).mean()
print('winding agrees with normals: sample %.2f this %.2f'%(signs(read(R4)),signs(d)))
H=d['hanim'][1];ID=[h[0] for h in H];inv=[np.c_[m[:,:3],[0,0,0,1]] for m in d['inverse']];bind=dict(zip(ID,map(np.linalg.inv,inv)))
fi={f['id']:k for k,f in enumerate(d['frames'])};par={i:d['frames'][d['frames'][fi[i]]['parent']]['id'] for i in ID}
print('frames equal bind: %.2e'%max(abs(d['world'][fi[i]]-bind[i]).max() for i in ID),'weights %.4f..%.4f'%(d['weights'].sum(1).min(),d['weights'].sum(1).max()),'max bone',d['bones'].max(),'tri max',d['tri'].max(),'<',len(d['pos']))
def skin(W):
    M=np.array([a@W[i] for a,i in zip(inv,ID)]);p=np.c_[d['pos'],np.ones(len(d['pos']))]
    return np.einsum('vk,vj,vkjl->vl',d['weights'],p,M[d['bones']])[:,:3],np.einsum('vk,vj,vkjl->vl',d['weights'],d['nrm'],M[d['bones']][:,:,:3,:3])
print('bind skinning error %.2e'%abs(skin(bind)[0]-d['pos']).max())
def posed(ref,extra={}):
    r=read(ref);rw={f['id']:w[:3,:3] for f,w in zip(r['frames'],r['world'])};W={}
    for i in ID:
        m=np.eye(4);m[:3,:3]=rw[i]@np.linalg.inv(rw[par[i]] if par[i] is not None else np.eye(3))
        if i in extra: # bend about the bone's own Z, the hinge of knees and elbows
            c,s=np.cos(extra[i]),np.sin(extra[i]);m[:3,:3]=np.array([[c,s,0],[-s,c,0],[0,0,1]])@m[:3,:3]
        if par[i] is not None:m[3,:3]=(bind[i]@np.linalg.inv(bind[par[i]]))[3,:3];m=m@W[par[i]]
        W[i]=m
    return skin(W)
def draw(P,N,view,S=560):
    r=np.array(view,float);r/=np.linalg.norm(r);u=np.array([0,0,1.]);f=np.cross(r,u)
    x=(P@r)/2.05*S+S/2;y=S*.49-(P@u)/2.05*S;z=P@f;im=np.full((S,S,3),(120,140,150),np.uint8);Z=np.full((S,S),-9.)
    L=np.array([.5,.3,.6])@np.array([f,r,u]);L/=np.linalg.norm(L);sh=.62+.38*np.clip(N@L,0,1)
    for t in d['tri']:
        X,Y=x[t],y[t];a=(X[1]-X[0])*(Y[2]-Y[0])-(X[2]-X[0])*(Y[1]-Y[0])
        if a>=-1e-9:continue # back face
        x0,x1,y0,y1=max(int(X.min()),0),min(int(X.max())+1,S-1),max(int(Y.min()),0),min(int(Y.max())+1,S-1)
        if x1<x0 or y1<y0:continue
        gx,gy=np.meshgrid(np.arange(x0,x1+1)+.5,np.arange(y0,y1+1)+.5)
        b=((gx-X[0])*(Y[2]-Y[0])-(X[2]-X[0])*(gy-Y[0]))/a;c=((X[1]-X[0])*(gy-Y[0])-(gx-X[0])*(Y[1]-Y[0]))/a;k=1-b-c;zz=k*z[t[0]]+b*z[t[1]]+c*z[t[2]]
        s=Z[y0:y1+1,x0:x1+1];q=(b>=0)&(c>=0)&(k>=0)&(zz>s)
        if not q.any():continue
        s[q]=zz[q];uv=(k[...,None]*d['uv'][t[0]]+b[...,None]*d['uv'][t[1]]+c[...,None]*d['uv'][t[2]])[q]%1
        l=(k*sh[t[0]]+b*sh[t[1]]+c*sh[t[2]])[q];im[y0:y1+1,x0:x1+1][q]=tex[(uv[:,1]*1023).astype(int),(uv[:,0]*1023).astype(int)]*l[:,None]
    return im
stride={41:.5,42:-.3,51:-.45,52:-.5,32:-.45,22:.45,33:.35,23:.35}
A=[(skin(bind),(1,0,0)),(posed(R4),(0,1,0)),(posed(R4),(-.4,-1,0)),(posed(R4,stride),(1,.35,0))]
Image.fromarray(np.hstack([draw(*a,v) for a,v in A])).save(O.parent/(sys.argv[1]+'-check.png'))
