# What is known about this character, and the way between its own shape and the "standard" one.
#
# The scripts here draw eyes, mouths, coats ... with fixed numbers. Those numbers are places on a standard
# figure (Alice). Every other character gets a smooth map real <-> standard, made from its joints and from the
# places of its eyes, brows, mouth and chin. For Alice herself the map does nothing.
import json,os,numpy as np
from pathlib import Path
from scipy.interpolate import PchipInterpolator
WORK=Path(os.environ['RMC_WORK']);NAME=os.environ.get('RMC_NAME','Alice');ID=os.environ.get('RMC_ID',NAME.lower());DISPLAY=os.environ.get('RMC_DISPLAY',NAME)
CFG=json.load(open(WORK/'character.json',encoding='utf8')) if (WORK/'character.json').is_file() else {}
ALICE=bool(CFG.get('standard')) # this character is the standard figure
# joints of the standard figure: height, and how far out the upper arm starts
JZ=dict(LeftFoot=.1115,LeftLeg=.5428,LeftUpLeg=.9815,Spine=1.1005,Neck=1.4351);JHEAD=1.4946;JARM=.1190
def scale_of(jz_head,top):return min(JHEAD/jz_head,1.905/top) # so that the head sits where the standard one does
def table(knots,lo,hi): # monotone curve through (real, standard) pairs, slope 1 beyond them
    k=np.array(sorted(map(tuple,knots)),float);k=np.r_[[[lo,k[0,1]-(k[0,0]-lo)]],k,[[hi,k[-1,1]+hi-k[-1,0]]]];r=np.linspace(lo,hi,8001);c=PchipInterpolator(k[:,0],k[:,1])(r);return r,np.maximum.accumulate(c+np.arange(len(c))*1e-9)
if CFG and not ALICE:
    _zr,_zc=table(CFG['map']['z'],-1.,3.);_xr,_xc=table([(0,0)]+CFG['map']['x'],0-1e-6,3.);_xc=np.maximum(_xc-_xc[0],0);_b=CFG['map']['body_x']
def _head(zc):t=np.clip((zc-1.40)/.07,0,1);return t*t*(3-2*t) # 0 on the body, 1 on the head: they have their own widths
def to_std(P): # (x,y,z) or (x,z); depth stays as it is
    P=np.asarray(P,float)
    if ALICE:return P
    Q=P.copy();x,z=P[...,0],P[...,-1];zc=np.interp(z,_zr,_zc);t=_head(zc);Q[...,-1]=zc;Q[...,0]=np.sign(x)*((1-t)*_b*abs(x)+t*np.interp(abs(x),_xr,_xc));return Q
def to_real(P):
    P=np.asarray(P,float)
    if ALICE:return P
    Q=P.copy();x,zc=P[...,0],P[...,-1];t=_head(zc);a=abs(x);lo=np.zeros_like(a);hi=np.full_like(a,3.)
    for _ in range(40):
        m=(lo+hi)/2;f=(1-t)*_b*m+t*np.interp(m,_xr,_xc);u=f<a;lo=np.where(u,m,lo);hi=np.where(u,hi,m)
    Q[...,0]=np.sign(x)*(lo+hi)/2;Q[...,-1]=np.interp(zc,_zc,_zr);return Q
def real_z(z):return float(to_real(np.array([0.,z]))[1])
WIDE=1. if ALICE or not CFG else 1/CFG['map']['body_x'] # shoulder width against the standard figure
J_HEAD_Y=CFG.get('head_y',-.0521) # depth of the head joint
def look(name,other): # the 3D versions' own picture, or the plain one
    return WORK/name if (WORK/name).is_file() else WORK/other
def load_mesh(name,shaped=False): # a reduced mesh, brought to standard size; shaped: with the pointed chin
    A=dict(np.load(WORK/f'{name}.npz',allow_pickle=True));A.update(np.load(WORK/f'look_{name}.npz') if shaped and (WORK/f'look_{name}.npz').is_file() else {});s,x0,z0=CFG.get('scale',1.),CFG.get('x0',0.),CFG.get('z0',0.)
    if (s,x0,z0)!=(1.,0.,0.):
        for k in('pos','jp'):A[k]=(A[k].astype(float)-[x0,0,z0])*s
    return A
# ---- colours. The standard figure keeps its hand-made rules; others are compared with their own skin and hair.
def dist(a,c):return np.sqrt((((np.asarray(a,float)-c)*[1.,1.2,.9])**2).sum(-1))
if CFG and not ALICE:SKIN,HAIR=np.array(CFG['skin']),np.array(CFG['hair'])
def shadeless(a,c): # distance to a colour, forgiving a darker or lighter shade of it
    a=np.asarray(a,float);k=np.clip((a@c)/(c@c),.80,1.08);return dist(a,k[...,None]*c)
def tint(a,c):a=np.asarray(a,float);return ((a/np.maximum(np.linalg.norm(a,axis=-1,keepdims=True),1e-6)-c/np.linalg.norm(c))**2).sum(-1)
def pale(a):return (shadeless(a,SKIN)<.12)&(tint(a,HAIR)<tint(a,SKIN)) # highlights on white hair: as light as skin, but not its tint
def skin_like(a,tol=.085):return (shadeless(a,SKIN)<tol)&~pale(a)
def hair_like(a):return ~skin_like(a)&((shadeless(a,HAIR)<shadeless(a,SKIN)+.02)|pale(a))
