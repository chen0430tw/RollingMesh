import os,struct,numpy as np
from pathlib import Path
from PIL import Image
import canon
NAME=os.environ['RMC_NAME'];D=dict(np.load(Path(os.environ['RMC_WORK'])/'l2d/layers.npz'));M={r[0]:tuple(map(float,r[1:])) for r in D['meta']}
b=open(Path(os.environ['RMC_OUT'])/f'{NAME}Live2D/{NAME}_layers.psd','rb').read()
ver,ch,H,W,dep,mode=struct.unpack_from('>H6xHIIHH',b,4);o=26
for _ in range(2):o+=4+struct.unpack_from('>I',b,o)[0]
lm,=struct.unpack_from('>I',b,o);end=o+4+lm;ll,=struct.unpack_from('>I',b,o+4);n,=struct.unpack_from('>h',b,o+8);o+=10;L=[]
for _ in range(n):
    t,l,bt,r,c=struct.unpack_from('>4iH',b,o);o+=18;C=[struct.unpack_from('>hI',b,o+6*i) for i in range(c)];o+=6*c;assert b[o:o+4]==b'8BIM';o+=12;e,=struct.unpack_from('>I',b,o);k=b.index(b'luni',o,o+4+e)+8;m,=struct.unpack_from('>I',b,k);nm=b[k+4:k+4+2*m].decode('utf-16-be');o+=4+e;L.append((nm,t,l,bt,r,C))
R={}
for nm,t,l,bt,r,C in L:
    a=np.zeros((bt-t,r-l,4),'u1')
    for c,s in C:assert b[o:o+2]==b'\0\0' and s==(bt-t)*(r-l)+2;a[...,3 if c<0 else c]=np.frombuffer(b,'u1',s-2,o+2).reshape(bt-t,r-l);o+=s
    R[nm]=a
print('header',ver,ch,W,H,dep,mode,'layers',len(L),'layer data ends',o,'section ends',end,'composite bytes left',len(b)-end-4-struct.unpack_from('>I',b,end-0)[0]*0-2,'expected',W*H*3)
own=dict(np.load(Path(os.environ['RMC_WORK'])/'l2d/psd_check.npz'))
for nm,k in(('脸','face'),('前发','hairfront'),('左虹膜','irisL')):a=R[nm];r=np.asarray(Image.fromarray(D[k],'RGBA').resize(a.shape[1::-1],Image.LANCZOS)) if canon.ALICE else own[nm];print(nm,'max difference',abs(a.astype(int)-r).max())
