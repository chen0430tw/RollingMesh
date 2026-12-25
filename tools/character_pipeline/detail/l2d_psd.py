# Layered PSD of the parts (for Cubism Editor), 3000 px per metre
import numpy as np,struct,os
from pathlib import Path
from PIL import Image
import canon
from canon import ALICE,NAME
from scipy.ndimage import map_coordinates
S=Path(os.environ['RMC_WORK'])/'l2d';OUT=Path(os.environ['RMC_OUT'])/f'{NAME}Live2D/{NAME}_layers.psd';D=dict(np.load(S/'layers.npz'));M={r[0]:tuple(map(float,r[1:])) for r in D['meta']};K=3000;W,H=4500,5880
NM=dict(tailL='左马尾',tailR='右马尾',headback='后脑头发',coatback='外套内侧',legL='左腿',legR='右腿',under='肩部垫底',skirt='裙摆',coatL='外套左',coatR='外套右',neck='脖子',torso='身体',neckfront='脖子前',hip='腰部接缝',armL='左臂',armR='右臂',over='手臂前的衣服',face='脸',blushL='脸红左',blushR='脸红右',whiteL='左眼白',whiteR='右眼白',irisL='左虹膜',irisR='右虹膜',shineL='左高光',shineR='右高光',lashL='左睫毛',lashR='右睫毛',browL='左眉',browR='右眉',mouth='嘴',hairfront='前发',ahoge='呆毛',ribbonL='左丝带',ribbonR='右丝带')
def mouth(): # the open mouth, drawn from the same curves as the rig
    k0=16000;w,h=int(.05*k0),int(.04*k0);y,x=np.mgrid[:h,:w];X=x/k0-.025;Z=1.545-y/k0;u=np.clip((X/.0176+1)/2,0,1);k=1-(2*u-1)**2;c=1.5315+(2*u-1)**2*.0025;a=c+.0035*k**.8;b=c-.0215*k**.62;ins=(abs(X)<.0176);v=np.clip((a-Z)/np.maximum(a-b,1e-6),0,1);t=D['mouthin'];o=t[(v*(t.shape[0]-1)).astype(int),(u*(t.shape[1]-1)).astype(int)].copy();al=np.clip(np.minimum(a-Z,Z-b)*k0+.5,0,1)*ins;ln=np.clip((.0011-np.minimum(abs(Z-a),abs(Z-b)))*k0+.5,0,1)*ins;o=o[...,:3]*(1-ln[...,None])+np.array([107,51,43])*ln[...,None];return np.dstack([o,255*np.maximum(al,ln)]).astype('u1'),k0,-.025,1.545
if not ALICE:NM={k:v.replace('左马尾','后发') for k,v in NM.items()}
NM={k:v for k,v in NM.items() if k in D or k=='mouth'}
def own(a,k,x,z): # from standard proportions back to the character's own
    h,w=a.shape[:2];e=np.array([[x,z],[x+w/k,z],[x,z-h/k],[x+w/k,z-h/k],[x+w/k/2,z],[x+w/k/2,z-h/k]]);r=canon.to_real(e);x0,x1,z0,z1=r[:,0].min(),r[:,0].max(),r[:,1].min(),r[:,1].max();c0,r0=int(np.floor((x0+.75)*K)),int(np.floor((1.93-z1)*K));c1,r1=int(np.ceil((x1+.75)*K)),int(np.ceil((1.93-z0)*K))
    gx,gz=np.meshgrid((np.arange(c0,c1)+.5)/K-.75,1.93-(np.arange(r0,r1)+.5)/K);q=canon.to_std(np.stack([gx,gz],-1));at=[(z-q[...,1])*k-.5,(q[...,0]-x)*k-.5];return np.dstack([map_coordinates(a[...,i].astype('f4'),at,order=1,mode='constant' if i==3 else 'nearest') for i in range(4)]).round().astype('u1'),c0,r0
L=[]
for n in NM:
    a,k,x,z=mouth() if n=='mouth' else (D[n],*M[n]);
    if not ALICE:L.append((NM[n],*own(a,k,x,z),'脸红' not in NM[n]));continue
    i=Image.fromarray(a,'RGBA');i=i.resize((max(1,round(i.width*K/k)),max(1,round(i.height*K/k))),Image.LANCZOS);L.append((NM[n],np.asarray(i),round((x+.75)*K),round((1.93-z)*K),'脸红' not in NM[n]))
u32=lambda v:struct.pack('>I',v)
rec=b'';dat=[]
for n,a,x,y,vis in L:
    h,w=a.shape[:2];ch=[(-1,3),(0,0),(1,1),(2,2)];rec+=struct.pack('>4iH',y,x,y+h,x+w,4)+b''.join(struct.pack('>hI',c,h*w+2) for c,_ in ch)+b'8BIMnorm'+bytes([255,0,0 if vis else 2,0]);s=b'\5Layer'+b'\0\0';u=n.encode('utf-16-be');lu=u32(len(n))+u;lu+=b'\0'*(-len(lu)%4);ex=u32(0)+u32(0)+s+b'8BIMluni'+u32(len(lu))+lu;rec+=u32(len(ex))+ex
    dat+=[b'\0\0'+a[...,c].tobytes() for _,c in ch]
li=struct.pack('>h',len(L))+rec+b''.join(dat);li+=b'\0'*(-len(li)%2)
full=Image.new('RGBA',(W,H))
for n,a,x,y,vis in L:
    if vis:t=Image.new('RGBA',(W,H));t.paste(Image.fromarray(a,'RGBA'),(x,y));full.alpha_composite(t)
bg=Image.new('RGBA',(W,H),(255,255,255,255));bg.alpha_composite(full);f=np.asarray(bg.convert('RGB'))
import itertools
with open(OUT,'wb') as o:
    o.write(b'8BPS'+struct.pack('>H6xHIIHH',1,3,H,W,8,3)+u32(0)+u32(0)+u32(len(li)+8)+u32(len(li))+li+u32(0)+struct.pack('>H',0)+f.transpose(2,0,1).tobytes())
p=Image.open(OUT);ls=p.layers;print('PSD',p.size,'layers',len(ls),OUT.stat().st_size//2**20,'MB')
CK=[i for i,v in enumerate(L) if v[0] in(NM['face'],NM['irisL'],NM['hairfront'])];np.savez(S/'psd_check.npz',**{L[i][0]:L[i][1] for i in CK})
for i in CK:p.seek(i+1);d=abs(np.asarray(p.convert('RGBA')).astype(int)-L[i][1].astype(int)).max() if p.size==L[i][1].shape[1::-1] else p.size;print(L[i][0],ls[i][0],ls[i][2],'difference',d)
bg.resize((900,1176)).save(S/'psd.png')
