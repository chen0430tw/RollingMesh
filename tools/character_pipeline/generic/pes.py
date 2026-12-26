# Character -> PES 2021: boots.fpk (whole body), face.fpk (hides the head), empty kit parts
import numpy as np,json,os
from pathlib import Path
from PIL import Image
from pesfmt import *
NAME,FILE=os.environ['RMC_NAME'],os.environ['RMC_ID'];S=Path(os.environ['RMC_WORK']);OUT=Path(os.environ['RMC_OUT'])/(NAME+'PES2021');K='k2180';PID='00000'
A=dict(np.load(S/'pes.npz',allow_pickle=True));A.update(np.load(S/'look_pes.npz') if (S/'look_pes.npz').is_file() else {});PB=json.load(open(Path(os.environ['RMC_REFS'])/'pesbones.json'))
sw=lambda p:np.stack([p[...,0],p[...,2],-p[...,1]],-1) # Blender -> Fox
Q={k:np.array(v[1]).reshape(3,4)[:,3] for k,v in PB.items()}
SC=1.03;short=lambda n:str(n).replace('mixamorig:','');J={short(n):sw(np.array(p,float))*SC for n,p in zip(A['jn'],A['jp'])}
sh=np.array([0,0,Q['sk_thigh_l'][2]-J['LeftUpLeg'][2]]);J={k:v+sh for k,v in J.items()}
pos=sw(A['pos'].astype(float))*SC+sh;nrm=sw(A['nrm'].astype(float));names=[short(n) for n in A['names']]
def rot(a,b):
    a=a/np.linalg.norm(a);b=b/np.linalg.norm(b);v=np.cross(a,b);k=np.array([[0,-v[2],v[1]],[v[2],0,-v[0]],[-v[1],v[0],0]]);return np.eye(3)+k+k@k/(1+a@b)
def seg(p,q,p1,q1): # joint p->q, its child p1->q1: turn, and stretch along the bone only
    d=(p1-p)/np.linalg.norm(p1-p);r=np.linalg.norm(q1-q)/np.linalg.norm(p1-p);L=rot(p1-p,q1-q)@(np.eye(3)+(r-1)*np.outer(d,d));return L,q-L@p
lift=lambda y:np.array([0,y,0]);X={}
h0=(Q['sk_thigh_l']-J['LeftUpLeg'])[1];up=.6*(Q['sk_neck']-J['Neck'])[1]
for n,t in(('Hips',0),('Spine',.3),('Spine1',.65),('Spine2',1),('Neck',1),('Head',1)):X[n]=(np.eye(3),lift(h0+(up-h0)*t))
for s,e in(('Left','_l'),('Right','_r')):
    sg=1 if s=='Left' else -1
    p=J[s+'Arm']+lift(up);a=p+.55*(Q['sk_upperarm'+e]-p);b=a+(Q['sk_forearm'+e]-Q['sk_upperarm'+e])*.92;c=b+(Q['sk_hand'+e]-Q['sk_forearm'+e])*.88
    X[s+'Shoulder']=seg(J[s+'Shoulder'],J[s+'Shoulder']+lift(up),J[s+'Arm'],a);X[s+'Arm']=seg(J[s+'Arm'],a,J[s+'ForeArm'],b);X[s+'ForeArm']=seg(J[s+'ForeArm'],b,J[s+'Hand'],c)
    R=rot(J[s+'Hand']-J[s+'ForeArm'],c-b);H=(R,c-R@J[s+'Hand']);X[s+'Hand']=H
    for f in('Thumb','Index','Middle','Ring','Pinky'): # relaxed fingers: they follow the hand in game
        M=np.eye(3);T=np.zeros(3)
        for i in(1,2,3,4):
            n=f'{s}Hand{f}{i}'
            if n not in J:continue
            t=-sg*(.12 if f=='Thumb' else .3);r=np.array([[np.cos(t),-np.sin(t),0],[np.sin(t),np.cos(t),0],[0,0,1]]);T=M@(J[n]-r@J[n])+T;M=M@r
            X[n]=(H[0]@M,H[0]@T+H[1])
    p,q=[J[s+k] for k in('UpLeg','Leg','Foot')],[Q[k+e].copy() for k in('sk_thigh','sk_leg','sk_foot')]
    q[2][1]=p[2][1] # the character's own ankle height keeps the soles on the grass
    X[s+'UpLeg']=seg(p[0],q[0],p[1],q[1]);X[s+'Leg']=seg(p[1],q[1],p[2],q[2]);X[s+'Foot']=X[s+'ToeBase']=(np.eye(3),q[2]-p[2])
def bone(n):
    if n.startswith('Bone_'):return 'sk_chest' if n in('Bone_022','Bone_023') else 'sk_head'
    for s,e in(('Left','_l'),('Right','_r')):
        if n.startswith(s):
            q=n[len(s):];return {'Shoulder':'sk_shoulder','Arm':'sk_upperarm','ForeArm':'sk_forearm','UpLeg':'sk_thigh','Leg':'sk_leg','Foot':'sk_foot'}.get(q,'sk_hand' if q.startswith('Hand') else 'dsk_toe')+e
    return {'Hips':'dsk_hip','Spine':'sk_belly','Spine1':'sk_chest','Spine2':'sk_chest','Neck':'sk_neck'}.get(n,'sk_head')
def xf(n):
    if n in X:return X[n]
    b=bone(n);s='Left' if b.endswith('_l') else 'Right'
    return X[{'sk_chest':'Spine2','sk_head':'Head'}.get(b) or s+('Hand' if 'Hand' in n else 'Foot')]
w=A['w'].astype(float);w/=w.sum(1,keepdims=True);L=np.array([xf(n)[0] for n in names]);T=np.array([xf(n)[1] for n in names])
LL=np.einsum('vg,gij->vij',w,L);P=np.einsum('vij,vj->vi',LL,pos)+w@T;N=np.einsum('vji,vj->vi',np.linalg.inv(LL),nrm);z0=np.linalg.norm(N,axis=1)<1e-6;N[z0]=[0,1,0];print('zero normals',z0.sum());N/=np.linalg.norm(N,axis=1,keepdims=True)
used=[b for b in PB if any(bone(n)==b for n in names)];ix={b:i for i,b in enumerate(used)};W=np.zeros((len(P),len(used)))
for g,n in enumerate(names):W[:,ix[bone(n)]]+=w[:,g]
print('height %.3f lowest %.4f x %.3f..%.3f lift hips %.3f chest %.3f'%(P[:,1].max(),P[:,1].min(),P[:,0].min(),P[:,0].max(),h0,up),used)
# ---- vertices: split at uv seams, tangents, 8 bit weights
key={};vi=[];F=np.zeros_like(A['tri'])
for a,t in enumerate(A['tri']):
    for c,l in enumerate(t):
        k=(int(A['lv'][l]),*np.round(A['uv'][l],5))
        if k not in key:key[k]=len(vi);vi.append((k[0],A['uv'][l]))
        F[a,c]=key[k]
v=np.array([x[0] for x in vi]);uv=np.array([x[1] for x in vi],float);uv[:,1]=1-uv[:,1];P,N,W=P[v],N[v],W[v]
F=F[(F[:,0]!=F[:,1])&(F[:,1]!=F[:,2])&(F[:,0]!=F[:,2])]
e1,e2=P[F[:,1]]-P[F[:,0]],P[F[:,2]]-P[F[:,0]];d1,d2=uv[F[:,1]]-uv[F[:,0]],uv[F[:,2]]-uv[F[:,0]];det=d1[:,0]*d2[:,1]-d2[:,0]*d1[:,1];det[abs(det)<1e-12]=1e-12
tu=(e1*d2[:,1:]-e2*d1[:,1:])/det[:,None];tv=(e2*d1[:,:1]-e1*d2[:,:1])/det[:,None];TA=np.zeros_like(P);TB=np.zeros_like(P)
for c in range(3):
    np.add.at(TA,F[:,c],tu/(np.linalg.norm(tu,axis=1,keepdims=True)+1e-20));np.add.at(TB,F[:,c],tv/(np.linalg.norm(tv,axis=1,keepdims=True)+1e-20))
TA-=N*(TA*N).sum(1,keepdims=True);bad=np.linalg.norm(TA,axis=1)<1e-6;TA[bad]=np.cross(N[bad],[.3,.5,.8]);TA/=np.linalg.norm(TA,axis=1,keepdims=True)
TA=np.c_[TA,np.where((np.cross(N,TA)*TB).sum(1)<0,-1,1)]
o=np.argsort(-W,1,kind='stable')[:,:4];x=np.take_along_axis(W,o,1);x[x<.01]=0;x/=x.sum(1,keepdims=True);q=np.floor(x*255).astype(int);q[:,0]+=255-q.sum(1);o[q==0]=0
def put(p,b):p.parent.mkdir(parents=True,exist_ok=True);p.write_bytes(b);print(p.relative_to(OUT),len(b))
ch=OUT/f'livecpk/{NAME}PES2021/Asset/model/character'
body=fmdl(P,N,TA,uv,q,o,F[:,::-1],used,Q,(FILE+'.dds',f'/Assets/pes16/model/character/boots/{K}/'),128|32,FILE)
put(ch/f'boots/{K}/#Win/boots.fpk',fpk([('boots.fmdl',body),('boots.skl',skl(used,PB))]));put(ch/f'boots/{K}/#Win/boots.fpkd',fpk([],ord('d')))
put(ch/f'boots/{K}/#windx11/{FILE}.ftex',ftex(Image.open(S/'look.png').convert('RGB').resize((2048,2048),Image.LANCZOS) if (S/'look.png').is_file() else Image.open(S/'pes.png').convert('RGB')))
fd=ch/f'face/real/{PID}';put(fd/'#Win/face.fpk',fpk([('face_diff.bin',face_diff)]));put(fd/'#Win/face.fpkd',fpk([],ord('d')))
put(fd/'sourceimages/#windx11/arm_bsm.ftex',ftex(Image.new('RGBA',(4,4),(0,0,0,0)),'DXT5'))
z=np.zeros((3,3));z[:,1]=-1.6;one=lambda r:np.tile(r,(3,1))
stub=fmdl(z,one([0,1.,0]),one([1.,0,0,1]),np.zeros((3,2)),one([255,0,0,0]),np.zeros((3,4),int),np.array([[0,1,2]]),['sk_belly'],Q,('dummy_srm.dds','/Assets/pes16/model/character/common/sourceimages/'),128,'empty')
hk=OUT/f'livecpk/{NAME}PES2021-HideKit/Asset/model/character/uniform/nocloth/#Win'
for n in('shirt_in','collar_105','pants_016','sleeve_long_003','sleeve_long_cap_003'):put(hk/(n+'.fmdl'),stub)
print('verts',len(P),'tris',len(F))
