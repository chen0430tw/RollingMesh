import struct,io,os,sys,numpy as np
from pathlib import Path
from PIL import Image
from dffread import read
NAME,FILE=os.environ['RMC_NAME'],os.environ['RMC_ID'];S=Path(os.environ['RMC_WORK']);OUT=Path(os.environ['RMC_OUT'])/(NAME+'SA');OUT.mkdir(parents=True,exist_ok=True)
R=read(os.environ['RMC_SA_REFERENCE']) # only bone ids, order and axis convention come from here
A=dict(np.load(S/'sa.npz'));A.update(np.load(S/'look_sa.npz') if (S/'look_sa.npz').is_file() else {});J={n.replace('mixamorig:',''):p for n,p in zip(A['jn'],A['jp'])}
VER=0x1803FFFF;TEX=FILE.encode();hips=J['Hips']
# ---- skeleton: mesh space is Z up, facing -Y, left +X, pelvis at the origin
M=np.array([[0,0,1],[0,-1,0],[1,0,0]],float) # reference pelvis space (up, forward, left) -> mesh
ref=[];H=R['hanim'][1]
for m in R['inverse']:
    m=m.copy();m[:,3]=[0,0,0,1];ref.append(np.linalg.inv(m))
ID=[h[0] for h in H];ax={i:ref[k][:3,:3]@M for k,i in enumerate(ID)};rp={i:ref[k][3,:3]@M for k,i in enumerate(ID)}
F=R['frames'];fi={f['id']:k for k,f in enumerate(F) if f['id'] is not None};par={i:F[F[fi[i]]['parent']]['id'] for i in ID}
def mid(s,k):return np.mean([J[f'{s}Hand{f}{k}'] for f in('Index','Middle','Ring','Pinky') if f'{s}Hand{f}{k}' in J],0)
P={0:hips+M[1]*.02,1:hips,2:J['Spine'],3:J['Spine1'],4:J['Neck'],5:J['Head']};D={}
for s,c,l in(('Left',30,40),('Right',20,50)):
    a,b,h=J[s+'Arm'],J[s+'ForeArm'],J[s+'Hand'];f1,f2=mid(s,1),mid(s,2)
    P.update({c+1:J[s+'Shoulder'],c+2:a,c+3:b,c+4:h,c+5:f1,c+6:f2,l+1:J[s+'UpLeg'],l+2:J[s+'Leg'],l+3:J[s+'Foot'],l+4:J[s+'ToeBase']})
    D.update({c+1:a-J[s+'Shoulder'],c+2:b-a,c+3:h-b,c+4:f1-h,c+5:f2-f1,c+6:f2-f1,l+1:P[l+2]-P[l+1],l+2:P[l+3]-P[l+2]})
for i in(8,6,7,302,301,201):P[i]=P[par[i]]+(rp[i]-rp[par[i]])
B={}
for i in ID:
    r=ax[i]
    if i in D: # least turn that lays the bone's X axis along the character's limb
        a=r[0]/np.linalg.norm(r[0]);b=D[i]/np.linalg.norm(D[i]);v=np.cross(a,b);c=a@b;k=np.array([[0,-v[2],v[1]],[v[2],0,-v[0]],[-v[1],v[0],0]]);r=r@(np.eye(3)+k+k@k/(1+c)).T
    u,_,w=np.linalg.svd(r);r=u@w;m=np.eye(4);m[:3,:3]=r;m[3,:3]=P[i]-hips;B[i]=m
inv={i:np.linalg.inv(B[i]) for i in ID}
# ---- weights
def bone(n):
    n=n.replace('mixamorig:','')
    if n.startswith('Bone_'):return 3 if n in('Bone_022','Bone_023') else 5
    for s,c,l in(('Left',30,40),('Right',20,50)):
        if n.startswith(s):
            q=n[len(s):]
            if q.startswith('Hand') and q!='Hand':return c+4 if 'Thumb' in q else c+5 if q[-1]=='1' else c+6
            return {'Shoulder':c+1,'Arm':c+2,'ForeArm':c+3,'Hand':c+4,'UpLeg':l+1,'Leg':l+2,'Foot':l+3}.get(q,l+4)
    return {'Hips':1,'Spine':2,'Spine1':3,'Spine2':3,'Neck':4}.get(n,5)
W=np.zeros((len(A['pos']),32));ix={i:k for k,i in enumerate(ID)}
for g,n in enumerate(A['names']):W[:,ix[bone(str(n))]]+=A['w'][:,g]
o=np.argsort(-W,1,kind='stable')[:,:4];w=np.take_along_axis(W,o,1);w[w<.01]=0;w/=w.sum(1,keepdims=True);o[w==0]=0
# ---- split at UV seams, weld equal corners
key={};vi=[];T=np.zeros_like(A['tri'])
for t,tri in enumerate(A['tri']):
    for c,l in enumerate(tri):
        k=(int(A['lv'][l]),*np.round(A['uv'][l],5))
        if k not in key:key[k]=len(vi);vi.append((k[0],A['uv'][l]))
        T[t,c]=key[k]
v=np.array([x[0] for x in vi]);uv=np.array([x[1] for x in vi]);uv[:,1]=1-uv[:,1]
pos=(A['pos'][v]-hips).astype('<f4');nrm=A['nrm'][v].astype('<f4');bi=o[v].astype('u1');bw=w[v].astype('<f4');nv=len(v)
T=T[(T[:,0]!=T[:,1])&(T[:,1]!=T[:,2])&(T[:,0]!=T[:,2])];nt=len(T);assert nv<65535
# ---- write
ch=lambda t,b:struct.pack('<III',t,len(b),VER)+b
st=lambda b:ch(1,b)
def rwstr(b):b=b+b'\0'*(4-len(b)%4);return ch(2,b)
def frame(m,p,f):return m[:3,:3].astype('<f4').tobytes()+m[3,:3].astype('<f4').tobytes()+struct.pack('<iI',p,f)
fs=struct.pack('<I',len(F));fe=b''
for f in F:
    i=f['id'];m=np.eye(4) if i is None else B[i]@(inv[par[i]] if par[i] is not None else np.eye(4))
    fs+=frame(m,f['parent'],f['flag']);e=b''
    if i is not None:
        e=struct.pack('<IiI',0x100,i,32 if i==0 else 0)
        if i==0:e+=struct.pack('<II',0,36)+b''.join(struct.pack('<iII',*h) for h in H)
        e=ch(0x11E,e)+ch(0x253F2FE,f['name'].encode('latin1'))
    fe+=ch(3,e)
c=(pos.min(0)+pos.max(0))/2;rad=np.linalg.norm(pos-c,axis=1).max()
g=struct.pack('<IIII',0x10036,nt,nv,1)+uv.astype('<f4').tobytes()
g+=np.stack([T[:,1],T[:,0],np.zeros(nt,int),T[:,2]],1).astype('<u2').tobytes()
g+=struct.pack('<4fII',*c,rad,1,1)+pos.tobytes()+nrm.tobytes()
tex=ch(6,st(struct.pack('<I',0x1106))+rwstr(TEX)+rwstr(b'')+ch(3,b''))
mat=ch(7,st(struct.pack('<I4BII3f',0,255,255,255,255,0,1,1,0,1))+tex+ch(3,b''))
used=sorted(set(bi[bw>0].tolist()))
skin=struct.pack('4B',32,len(used),4,0)+bytes(used)+bi.tobytes()+bw.tobytes()
for i in ID:
    m=inv[i].copy();m[:,3]=0;skin+=m.astype('<f4').tobytes()
skin+=bytes(12)
binm=struct.pack('<IIIII',0,1,nt*3,nt*3,0)+T.astype('<u4').tobytes()
geo=ch(0xF,st(g)+ch(8,st(struct.pack('<Ii',1,-1))+mat)+ch(3,ch(0x50E,binm)+ch(0x116,skin)+ch(0x253F2FD,bytes(4))))
at=ch(0x14,st(struct.pack('<4I',0,0,5,0))+ch(3,ch(0x1F,struct.pack('<II',0x116,1))))
(OUT/(FILE+'.dff')).write_bytes(ch(0x10,st(struct.pack('<III',1,0,0))+ch(0xE,st(fs)+fe)+ch(0x1A,st(struct.pack('<I',1))+geo)+at+ch(3,b'')))
im=Image.open(S/'look.png' if (S/'look.png').is_file() else S/'sa.png').convert('RGB').resize((1024,1024),Image.LANCZOS);lv=[]
while True:
    x=im if min(im.size)>=4 else im.resize((4,4),Image.NEAREST);b=io.BytesIO();x.save(b,'DDS',pixel_format='DXT1');d=b.getvalue()[128:];lv.append(struct.pack('<I',len(d))+d)
    if im.size==(1,1):break
    im=im.resize((im.width//2,)*2,Image.BOX)
nat=struct.pack('<II',9,0x1106)+TEX.ljust(32,b'\0')+bytes(32)+struct.pack('<I4sHHBBBB',0x8200,b'DXT1',1024,1024,16,len(lv),4,8)+b''.join(lv)
(OUT/(FILE+'.txd')).write_bytes(ch(0x16,st(struct.pack('<HH',1,2))+ch(0x15,st(nat)+ch(3,b''))+ch(3,b'')))
print('verts',nv,'tris',nt,'bones used',len(used),'weights/vert',(bw>0).sum(1).mean().round(2),'mips',len(lv),{p.name:p.stat().st_size for p in OUT.iterdir()})
