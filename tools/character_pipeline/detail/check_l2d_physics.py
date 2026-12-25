# Run the physics3.json the way the official framework does (cubismphysics.ts) and report the sway
import json,os,numpy as np
from pathlib import Path
NAME=os.environ['RMC_NAME'];R=Path(os.environ['RMC_OUT'])/f'{NAME}Live2D'/NAME;J=json.load(open(R/f'{NAME}.physics3.json',encoding='utf8'));rng=lambda n:30 if n.startswith('ParamAngle') else 10
def d2r(a,b):r=np.arctan2(b[1],b[0])-np.arctan2(a[1],a[0]);return (r+np.pi)%(2*np.pi)-np.pi
def run(f,T=6.,dt=1/60):
    out={}
    for S in J['PhysicsSettings']:
        V=S['Vertices'];n=len(V);pos=np.array([[v['Position']['X'],v['Position']['Y']] for v in V],float);vel=np.zeros((n,2));lg=np.tile([0.,1.],(n,1));N=S['Normalization']
        for s in range(int(T/dt)):
            P=f(s*dt);x=a=0.
            for i in S['Input']:
                u=np.clip(P.get(i['Source']['Id'],0)/rng(i['Source']['Id']),-1,1);v=-u*i['Weight']/100
                if i['Type']=='X':x+=v*N['Position']['Maximum']
                else:a+=v*N['Angle']['Maximum']
            r=np.radians(-a);x,y=x*np.cos(r),x*np.cos(r)*np.sin(r);pos[0]=x,y;t=np.radians(a);g=np.array([np.sin(t),np.cos(t)])
            for i in range(1,n):
                dl=V[i]['Delay']*dt*30;last=pos[i].copy();d=pos[i]-pos[i-1];q=d2r(lg[i],g)/5;dx=np.cos(q)*d[0]-d[1]*np.sin(q);d=np.array([dx,np.sin(q)*dx+d[1]*np.cos(q)]);p=pos[i-1]+d+vel[i]*dl+g*V[i]['Acceleration']*dl*dl;e=p-pos[i-1];pos[i]=pos[i-1]+e/np.linalg.norm(e)*V[i]['Radius']
                if abs(pos[i,0])<.001*N['Position']['Maximum']:pos[i,0]=0
                vel[i]=(pos[i]-last)/dl*V[i]['Mobility'];lg[i]=g
            for o in S['Output']:
                k=o['VertexIndex'];par=pos[k-1]-pos[k-2] if k>1 else np.array([0.,1.]);out.setdefault(o['Destination']['Id'],[]).append(d2r(par,pos[k]-pos[k-1])*o['Scale'])
    return {k:np.array(v) for k,v in out.items()}
ease=lambda t:np.clip(t/.35,0,1)
for nm,f in(('head turns right',lambda t:dict(ParamAngleX=30*ease(t))),('head tilts right',lambda t:dict(ParamAngleZ=30*ease(t))),('body turns right',lambda t:dict(ParamBodyAngleX=10*ease(t))),('idle',lambda t:dict(ParamAngleX=6*np.sin(t*.8),ParamAngleZ=5*np.sin(t*.8-.4),ParamBodyAngleX=2.5*np.sin(t*.8)))):
    print(nm)
    for k,v in run(f).items():
        e=v[-1];q=np.where(abs(v-e)>.05)[0];print(f"  {k[5:]:10s} first {v[np.argmax(abs(v)>.02)]:+.2f} min {v.min():+.2f} max {v.max():+.2f} end {e:+.2f} settles {(q.max()+1)/60 if len(q) else 0:.1f}s")
