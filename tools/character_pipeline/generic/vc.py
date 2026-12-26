# Vice City ped: RW 3.3.0.2, 24 bones, old skin layout, D3D8 texture
import struct,io,os,re,numpy as np
from pathlib import Path
from PIL import Image
NAME,FILE=os.environ['RMC_NAME'],os.environ['RMC_ID'];S=Path(os.environ['RMC_WORK']);OUT=Path(os.environ['RMC_OUT'])/(NAME+'VC');OUT.mkdir(parents=True,exist_ok=True)
A=dict(np.load(S/'vc.npz'));A.update(np.load(S/'look_vc.npz') if (S/'look_vc.npz').is_file() else {});J={n.replace('mixamorig:',''):p for n,p in zip(A['jn'],A['jp'])}
VER=0x0C02FFFF;TEX=FILE.encode();hips=J['Hips']
# ---- stock skeleton: names, ids, parents, axes (Z up, facing -Y, left +X, as our mesh)
t=(Path(os.environ['RMC_REFS'])/'vcdata.ms').read_text(encoding='utf-8',errors='replace')
sec=lambda n:t[t.index(n+' = #(\n'):].split('\n    )')[0]
rot={m[0]:[float(x) for x in m[1].split()] for m in re.findall(r'#\("([^"]+)", quat ([^)]+)\)',sec('gtaVCBoneRotations'))}
pos0={m[0]:np.array([float(x) for x in m[1].split(',')]) for m in re.findall(r'#\("([^"]+)", \[([^\]]+)\]',sec('gtaVCBonePositions'))}
up={m[0]:m[1] or None for m in re.findall(r'#\("([^"]+)", #\((?:"([^"]+)")?\)\)',sec('gtaVCBoneHierarchy'))}
tag={m[0]:int(m[1]) for m in re.findall(r'#\("([^"]+)", (\d+),',sec('gtaVCTagData'))}
assert len(rot)==len(pos0)==len(up)==len(tag)==24
def axes(q,s):
    x,y,z,w=np.array(q)/np.linalg.norm(q);x,y,z=s*x,s*y,s*z
    return np.array([[1-2*(y*y+z*z),2*(x*y+z*w),2*(x*z-y*w)],[2*(x*y-z*w),1-2*(x*x+z*z),2*(y*z+x*w)],[2*(x*z+y*w),2*(y*z-x*w),1-2*(x*x+y*y)]]) # rows = bone axes
kids=[(p,c) for c,p in up.items() if p and c not in('L Thigh','R Thigh','Bip01 L Clavicle','Bip01 R Clavicle','L Toe0','R Toe0','Pelvis','Spine')]
def fit(s):return np.mean([axes(rot[p],s)[0]@((pos0[c]-pos0[p])/np.linalg.norm(pos0[c]-pos0[p])) for p,c in kids])
s=max((1,-1),key=fit);print('X axis along limb: %.3f (other quaternion sense %.3f)'%(fit(s),fit(-s)))
nm={v:k for k,v in tag.items()};par={tag[c]:tag[p] if p else None for c,p in up.items()};ax={i:axes(rot[nm[i]],s) for i in nm}
order=[0,1,2,3,4,5,31,32,33,34,35,21,22,23,24,25,41,42,43,44,51,52,53,54];assert sorted(order)==sorted(nm)
last={};[last.__setitem__(par[i],i) for i in order]
H=[(i,k,(0 if par[i] is None or last[par[i]]==i else 2)|(0 if i in par.values() else 1)) for k,i in enumerate(order)]
print('axes: pelvis',ax[1].round(1).tolist(),'L hand',ax[34].round(1).tolist(),'R hand',ax[24].round(1).tolist(),'flags',[h[2] for h in H])
# ---- joints where the character has them, axes turned the least that lays X along the limbs
mid=lambda s,k:np.mean([J[f'{s}Hand{f}{k}'] for f in('Index','Middle','Ring','Pinky') if f'{s}Hand{f}{k}' in J],0)
P={0:hips-np.array([0,pos0['Pelvis'][1],0]),1:hips,2:J['Spine'],3:J['Spine1'],4:J['Neck'],5:J['Head']};D={}
for n,c,l in(('Left',30,40),('Right',20,50)):
    a,b,h,f=J[n+'Arm'],J[n+'ForeArm'],J[n+'Hand'],mid(n,1)
    P.update({c+1:J[n+'Shoulder'],c+2:a,c+3:b,c+4:h,c+5:f,l+1:J[n+'UpLeg'],l+2:J[n+'Leg'],l+3:J[n+'Foot'],l+4:J[n+'ToeBase']})
    D.update({c+1:a-P[c+1],c+2:b-a,c+3:h-b,c+4:f-h,c+5:mid(n,2)-f,l+1:P[l+2]-P[l+1],l+2:P[l+3]-P[l+2]})
B={}
for i in order:
    r=ax[i]
    if i in D:
        a=r[0]/np.linalg.norm(r[0]);b=D[i]/np.linalg.norm(D[i]);v=np.cross(a,b);c=a@b;k=np.array([[0,-v[2],v[1]],[v[2],0,-v[0]],[-v[1],v[0],0]]);r=r@(np.eye(3)+k+k@k/(1+c)).T
    u,_,w=np.linalg.svd(r);m=np.eye(4);m[:3,:3]=u@w;m[3,:3]=P[i]-hips;B[i]=m
inv={i:np.linalg.inv(B[i]) for i in order}
# ---- weights. Toes follow the foot: Vice City's animations distort feet weighted to Toe0
def bone(n):
    n=n.replace('mixamorig:','')
    if n.startswith('Bone_'):return 3 if n in('Bone_022','Bone_023') else 5
    for s,c,l in(('Left',30,40),('Right',20,50)):
        if n.startswith(s):
            q=n[len(s):]
            if q.startswith('Hand') and q!='Hand':return c+4 if 'Thumb' in q else c+5
            return {'Shoulder':c+1,'Arm':c+2,'ForeArm':c+3,'Hand':c+4,'UpLeg':l+1,'Leg':l+2}.get(q,l+3)
    return {'Hips':1,'Spine':2,'Spine1':3,'Spine2':3,'Neck':4}.get(n,5)
W=np.zeros((len(A['pos']),24));ix={i:k for k,i in enumerate(order)}
for g,n in enumerate(A['names']):W[:,ix[bone(str(n))]]+=A['w'][:,g]
o=np.argsort(-W,1,kind='stable')[:,:4];w=np.take_along_axis(W,o,1);w[w<.01]=0;w/=w.sum(1,keepdims=True);o[w==0]=0
key={};vi=[];T=np.zeros_like(A['tri'])
for a,tri in enumerate(A['tri']):
    for c,l in enumerate(tri):
        k=(int(A['lv'][l]),*np.round(A['uv'][l],5))
        if k not in key:key[k]=len(vi);vi.append((k[0],A['uv'][l]))
        T[a,c]=key[k]
v=np.array([x[0] for x in vi]);uv=np.array([x[1] for x in vi]);uv[:,1]=1-uv[:,1]
pos=(A['pos'][v]-hips).astype('<f4');nrm=A['nrm'][v].astype('<f4');bi=o[v].astype('u1');bw=w[v].astype('<f4');nv=len(v)
T=T[(T[:,0]!=T[:,1])&(T[:,1]!=T[:,2])&(T[:,0]!=T[:,2])];nt=len(T)
# ---- write
ch=lambda t,b:struct.pack('<III',t,len(b),VER)+b
st=lambda b:ch(1,b)
def rwstr(b):b=b+b'\0'*(4-len(b)%4);return ch(2,b)
frame=lambda m,p,f:m[:3,:3].astype('<f4').tobytes()+m[3,:3].astype('<f4').tobytes()+struct.pack('<iI',p,f)
fs=struct.pack('<I',25)+frame(np.eye(4),-1,0x20003);fe=ch(3,b'')
for k,i in enumerate(order):
    p=par[i];fs+=frame(B[i]@(inv[p] if p is not None else np.eye(4)),0 if p is None else ix[p]+1,3)
    e=struct.pack('<IiI',0x100,i,24 if i==0 else 0)
    if i==0:e+=struct.pack('<II',0,36)+b''.join(struct.pack('<iII',*h) for h in H)
    fe+=ch(3,ch(0x11E,e)+ch(0x253F2FE,nm[i].encode()))
c=(pos.min(0)+pos.max(0))/2;rad=np.linalg.norm(pos-c,axis=1).max()
g=struct.pack('<IIII3f',0x10036,nt,nv,1,1,0,1)+uv.astype('<f4').tobytes() # ambient, specular, diffuse exist before 3.4
g+=np.stack([T[:,1],T[:,0],np.zeros(nt,int),T[:,2]],1).astype('<u2').tobytes()
g+=struct.pack('<4fII',*c,rad,1,1)+pos.tobytes()+nrm.tobytes()
tex=ch(6,st(struct.pack('<I',0x1106))+rwstr(TEX)+rwstr(b'')+ch(3,b''))
mat=ch(7,st(struct.pack('<I4BII3f',0,255,255,255,255,0,1,1,0,1))+tex+ch(3,b''))
skin=struct.pack('4B',24,0,0,0)+bi.tobytes()+bw.tobytes()
for i in order:
    m=inv[i].copy();m[:,3]=0;skin+=struct.pack('<I',0xDEADDEAD)+m.astype('<f4').tobytes()
binm=struct.pack('<IIIII',0,1,nt*3,nt*3,0)+T.astype('<u4').tobytes()
geo=ch(0xF,st(g)+ch(8,st(struct.pack('<Ii',1,-1))+mat)+ch(3,ch(0x50E,binm)+ch(0x116,skin)))
at=ch(0x14,st(struct.pack('<4I',0,0,5,0))+ch(3,ch(0x1F,struct.pack('<II',0x116,1))))
(OUT/(FILE+'.dff')).write_bytes(ch(0x10,st(struct.pack('<III',1,0,0))+ch(0xE,st(fs)+fe)+ch(0x1A,st(struct.pack('<I',1))+geo)+at+ch(3,b'')))
im=Image.open(S/'look.png' if (S/'look.png').is_file() else S/'vc.png').convert('RGB').resize((1024,1024),Image.LANCZOS);lv=[]
while True:
    x=im if min(im.size)>=4 else im.resize((4,4),Image.NEAREST);b=io.BytesIO();x.save(b,'DDS',pixel_format='DXT1');d=b.getvalue()[128:];lv.append(struct.pack('<I',len(d))+d)
    if im.size==(1,1):break
    im=im.resize((im.width//2,)*2,Image.BOX)
nat=struct.pack('<II',8,0x1106)+TEX.ljust(32,b'\0')+bytes(32)+struct.pack('<IIHHBBBB',0x8200,0,1024,1024,16,len(lv),4,1)+b''.join(lv)
(OUT/(FILE+'.txd')).write_bytes(ch(0x16,st(struct.pack('<HH',1,0))+ch(0x15,st(nat)+ch(3,b''))+ch(3,b'')))
print('verts',nv,'tris',nt,'bones',len(set(bi[bw>0].tolist())),{p.name:p.stat().st_size for p in OUT.iterdir()})
