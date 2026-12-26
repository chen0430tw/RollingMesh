"""Read a San Andreas ped DFF: frames, HAnim, geometry, skin."""
import struct, numpy as np
def chunks(b,o,e):
    while o+12<=e:
        t,s,v=struct.unpack_from('<III',b,o)
        if not t and not s: return
        yield t,o+12,o+12+s,v; o+=12+s
def child(b,r,t): return next((c for c in chunks(b,r[1],r[2]) if c[0]==t),None)
def read(path):
    b=open(path,'rb').read();clump=next(chunks(b,0,len(b)));out={'version':clump[3]}
    fl=child(b,clump,0xE);st=child(b,fl,1);n=struct.unpack_from('<I',b,st[1])[0];F=[]
    for i in range(n):
        m=np.frombuffer(b,'<f4',12,st[1]+4+i*56).reshape(4,3);p,flag=struct.unpack_from('<iI',b,st[1]+4+i*56+48);F.append({'rot':m[:3].copy(),'pos':m[3].copy(),'parent':p,'flag':flag,'name':'','id':None})
    for f,x in zip(F,[c for c in chunks(b,fl[1],fl[2]) if c[0]==3]):
        for t,s,e,v in chunks(b,x[1],x[2]):
            if t==0x253F2FE:f['name']=b[s:e].decode('latin1')
            if t==0x11E:
                _,f['id'],k=struct.unpack_from('<IiI',b,s)
                if k:out['hanim']=(struct.unpack_from('<II',b,s+12),[struct.unpack_from('<iII',b,s+20+12*i) for i in range(k)])
    W=[]
    for f in F: # row vectors: v*M
        m=np.eye(4);m[:3,:3]=f['rot'];m[3,:3]=f['pos'];W.append(m@W[f['parent']] if f['parent']>=0 else m)
    out['frames']=F;out['world']=W
    g=child(b,child(b,clump,0x1A),0xF);s=child(b,g,1)[1];flags,nt,nv,nm=struct.unpack_from('<IIII',b,s);s+=16 if (clump[3]>>14&0x3FF00)+0x30000>=0x34000 else 28;out['flags']=flags
    if flags&8:out['prelit']=np.frombuffer(b,'u1',nv*4,s).reshape(-1,4);s+=nv*4
    sets=(flags>>16&255) or (2 if flags&0x80 else 1 if flags&4 else 0)
    out['uv']=np.frombuffer(b,'<f4',nv*2,s).reshape(-1,2);s+=nv*8*sets
    t=np.frombuffer(b,'<u2',nt*4,s).reshape(-1,4);out['tri']=t[:,[1,0,3]].astype(int);s+=nt*8
    out['sphere']=struct.unpack_from('<4fII',b,s);s+=24
    out['pos']=np.frombuffer(b,'<f4',nv*3,s).reshape(-1,3);s+=nv*12
    if flags&16:out['nrm']=np.frombuffer(b,'<f4',nv*3,s).reshape(-1,3)
    k=child(b,child(b,g,3),0x116)
    if k:
        s=k[1];nb,nu,mw,_=struct.unpack_from('4B',b,s);s+=4+nu;old=nu==0
        out['bones']=np.frombuffer(b,'u1',nv*4,s).reshape(-1,4);s+=nv*4
        out['weights']=np.frombuffer(b,'<f4',nv*4,s).reshape(-1,4);s+=nv*16
        n=17 if old else 16;out['inverse']=np.frombuffer(b,'<f4',nb*n,s).reshape(-1,n)[:,n-16:].reshape(-1,4,4).copy();s+=nb*n*4;out['tail']=b[s:k[2]].hex();out['used']=nu
    return out
