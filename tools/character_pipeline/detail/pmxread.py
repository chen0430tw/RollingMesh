# Strict PMX 2.0 reader, written from the format description, with FK/IK and skinning
import struct,numpy as np
class R:
    def __init__(s,b):s.b=b;s.o=0
    def __call__(s,f):r=struct.unpack_from('<'+f,s.b,s.o);s.o+=struct.calcsize('<'+f);return r if len(r)>1 else r[0]
    def t(s):n=s('i');v=s.b[s.o:s.o+n].decode('utf-16-le');s.o+=n;return v
def load(p):
    r=R(open(p,'rb').read());assert r('4s')==b'PMX ' and r('f')==2.0 and r('B')==8;enc,ex,vz,tz,mz,bz,oz,rz=r('8B');assert enc==0 and ex==0
    I=lambda z,u=False:{1:'B' if u else 'b',2:'H' if u else 'h',4:'i'}[z];bi=I(bz);m=dict(name=[r.t() for _ in range(4)]);n=r('i');P=np.zeros((n,3));N=P.copy();U=np.zeros((n,2));BI=np.zeros((n,4),int);BW=np.zeros((n,4))
    for i in range(n):
        q=r('8f');P[i],N[i],U[i]=q[:3],q[3:6],q[6:];k=r('B')
        if k==0:BI[i,0]=r(bi);BW[i,0]=1
        elif k==1:a,b,w=r(f'2{bi}f');BI[i,:2]=a,b;BW[i,:2]=w,1-w
        elif k==2:q=r(f'4{bi}4f');BI[i]=q[:4];BW[i]=q[4:]
        else:raise ValueError(k)
        r('f')
    m.update(P=P,N=N,U=U,BI=BI,BW=BW);nf=r('i');m['F']=np.frombuffer(r.b,{'H':'<u2','B':'u1','i':'<i4'}[I(vz,True)],nf,r.o).reshape(-1,3).astype(int);r.o+=nf*vz;m['tex']=[r.t() for _ in range(r('i'))];m['mat']=[]
    for _ in range(r('i')):
        d=dict(n=r.t(),e=r.t(),dif=r('4f'),spec=r('4f'),amb=r('3f'),fl=r('B'),edge=r('5f'),tex=r(I(tz)));r(I(tz));r('B');sh=r('B');r('B') if sh else r(I(tz));r.t();d['c']=r('i');m['mat'].append(d)
    m['bone']=[]
    for _ in range(r('i')):
        d=dict(n=r.t(),e=r.t(),h=np.array(r('3f')),p=r(bi),layer=r('i'),fl=r('H'));f=d['fl'];d['tail']=r(bi) if f&1 else r('3f')
        if f&0x300:d['give']=r(bi+'f')
        if f&0x400:d['axis']=r('3f')
        if f&0x800:r('6f')
        if f&0x2000:r('i')
        if f&0x20:
            d['ik']=[r(bi),r('i'),r('f'),[]]
            for _ in range(r('i')):b,l=r(bi+'B');d['ik'][3].append((b,r('6f') if l else None))
        m['bone'].append(d)
    m['morph']=[]
    for _ in range(r('i')):
        d=dict(n=r.t(),e=r.t(),pn=r('B'),ty=r('B'));f={0:I(oz)+'f',1:I(vz,True)+'3f',8:I(mz)+'B28f'}[d['ty']];d['rows']=[r(f) for _ in range(r('i'))];m['morph'].append(d)
    m['frame']=[]
    for _ in range(r('i')):
        a,b,s=r.t(),r.t(),r('B');q=[]
        for _ in range(r('i')):k=r('B');q.append((k,r(bi if k==0 else I(oz))))
        m['frame'].append((a,s,q))
    m['rb']=[dict(n=r.t(),e=r.t(),b=r(bi),g=r('B'),mask=r('H'),s=r('B'),size=r('3f'),p=np.array(r('3f')),r=r('3f'),phys=r('5f'),mode=r('B')) for _ in range(r('i'))]
    m['jt']=[dict(n=r.t(),e=r.t(),t=r('B'),a=r(I(rz)),b=r(I(rz)),p=np.array(r('3f')),r=r('3f'),lim=np.array(r('12f')).reshape(4,3),k=r('6f')) for _ in range(r('i'))];assert r.o==len(r.b),(r.o,len(r.b));return m
def rx(a):c,s=np.cos(a),np.sin(a);return np.array([[1,0,0],[0,c,-s],[0,s,c]])
def ry(a):c,s=np.cos(a),np.sin(a);return np.array([[c,0,s],[0,1,0],[-s,0,c]])
def rz(a):c,s=np.cos(a),np.sin(a);return np.array([[c,-s,0],[s,c,0],[0,0,1]])
def eul(r):return ry(r[1])@rx(r[0])@rz(r[2])
def axr(a,t):K=np.array([[0,-a[2],a[1]],[a[2],0,-a[0]],[-a[1],a[0],0]]);return np.eye(3)+np.sin(t)*K+(1-np.cos(t))*K@K
def solve(m,rot={},mov={}): # rot/mov by bone name -> world rotation and head position of every bone
    B=m['bone'];n=len(B);Q=[rot.get(b['n'],np.eye(3)) for b in B];M=[np.array(mov.get(b['n'],(0,0,0)),float) for b in B];G=[None]*n;H=[None]*n
    def fk(i):
        b=B[i];p=b['p']
        if p<0:G[i]=Q[i];H[i]=b['h']+M[i]
        else:G[i]=G[p]@Q[i];H[i]=H[p]+G[p]@(b['h']-B[p]['h']+M[i])
    for i in range(n):assert B[i]['p']<i;fk(i)
    for i,b in enumerate(B):
        if 'ik' not in b:continue
        tg,loop,lim,lk=b['ik'];ch=sorted({l for l,_ in lk}|{tg})
        for it in range(loop):
            for l,li in lk:
                a=G[l].T@(H[tg]-H[l]);c=G[l].T@(H[i]-H[l]);a/=np.linalg.norm(a)+1e-12;c/=np.linalg.norm(c)+1e-12;ax=np.cross(a,c);s=np.linalg.norm(ax)
                if s<1e-9:continue
                ang=min(np.arctan2(s,a@c),lim)
                if li: # knee: hinge on x only
                    ang=np.arctan2(a[1]*c[2]-a[2]*c[1],a[1]*c[1]+a[2]*c[2]);cur=np.arctan2(Q[l][2,1],Q[l][1,1]);Q[l]=rx(np.clip(cur+np.clip(ang,-lim,lim),li[0],li[3]))
                else:Q[l]=Q[l]@axr(ax/s,ang)
                for q in range(min(ch),max(ch)+1):fk(q)
            if np.linalg.norm(H[tg]-H[i])<1e-3:break
        for q in range(i):
            fk(q) if q>min(ch) else None
    for i,b in enumerate(B): # bones that turn with another one, after the IK
        if b['fl']&0x100:
            q=Q[b['give'][0]];t=np.arccos(np.clip((np.trace(q)-1)/2,-1,1));a=np.array([q[2,1]-q[1,2],q[0,2]-q[2,0],q[1,0]-q[0,1]]);l=np.linalg.norm(a);Q[i]=Q[i]@axr(a/l,t*b['give'][1]) if l>1e-9 else Q[i]
    for i in range(n) if any(b['fl']&0x100 for b in B) else ():fk(i)
    return np.array(G),np.array(H)
def skin(m,G,H,P=None):
    P=m['P'] if P is None else P;h=np.array([b['h'] for b in m['bone']]);T=H-np.einsum('bij,bj->bi',G,h);i,w=m['BI'],m['BW'];return np.einsum('vk,vkij,vj->vi',w,G[i],P)+np.einsum('vk,vkj->vj',w,T[i]),np.einsum('vk,vkij,vj->vi',w,G[i],m['N'])
