# Live2D step 1: lower the arms, label every triangle with a layer. The result is in standard proportions.
import sys
from pathlib import Path
exec(compile((Path(__file__).parent/'rig.py').read_text(encoding='utf8'),'rig','exec'))
O=S/'l2d';O.mkdir(exist_ok=True)
g=lambda *n:W[:,[ix[x] for x in n if x in ix]].sum(1)
def sub(root):
    r=[];q=[root]
    while q:n=q.pop();r.append(n);q+=[b['n'] for b in B if b['p']==ix[n]]
    return r
P=pos.copy();N=nrm.copy()
for j,s in(('左',1),('右',-1)): # arms down, elbows slightly bent
    for root,deg in((j+'腕',64),(j+'ひじ',9)):
        a=np.radians(deg)*s;R=np.array([[np.cos(a),0,np.sin(a)],[0,1,0],[-np.sin(a),0,np.cos(a)]]);h=B[ix[root]]['h'].copy()
        if root.endswith('ひじ'):h=R0@(h-h0)+h0
        w=g(*sub(root))[:,None];P=P*(1-w)+((P-h)@R.T+h)*w;N=N*(1-w)+(N@R.T)*w;R0,h0=R,h
if ALICE:
    L={'tail':'ツインテ','ribbon':'リボン','side':'横髪'};G={}
    for k,n in L.items():
        for j,s in(('左','L'),('右','R')):G[k+s]=g(*[b['n'] for b in B if b['n'].startswith(j+n)])
    G['ahoge']=g(*[b['n'] for b in B if b['n'].startswith('アホ毛')]);G['head']=g('頭');G['neck']=g('首')
    for j,s in(('左','L'),('右','R')):G['arm'+s]=g(*sub(j+'腕'));G['leg'+s]=g(*[j+n for n in('足','ひざ','足首','つま先')])
    ks=list(G);M=np.stack([G[k] for k in ks],1);tot=M[F].sum(1)/3;best=tot.argmax(1);lab_=np.array(ks,dtype='U12')[best];lab_[(tot.max(1)<.5)|((np.char.startswith(lab_,'leg')))]='torso'
    isin={k:np.zeros(nv,bool) for k in parts}
    for k,v in parts.items():isin[k][v]=True
    cen=P[F].mean(1);c3=col[F].mean(1)
    co=isin['coat'][F].all(1);lab_[co]=np.where(cen[co,1]>-.02,'coatback',np.where(cen[co,0]>0,'coatL','coatR'))
    lab_[isin['skirt'][F].all(1)]='skirt'
    lg=isin['leg'][F].any(1)|((cen[:,2]<.3)&(lab_=='torso'));lab_[lg]=np.where(cen[lg,0]>0,'legL','legR')
    ax_=abs(cen[:,0]);out=np.isin(lab_,['head','sideL','sideR'])&(((ax_>.150)&(cen[:,2]>1.725))|((ax_>.166)&(cen[:,2]>1.62)));lab_[out]=np.where(cen[out,0]>0,'tailL','tailR');lab_[np.isin(lab_,['sideL','sideR'])]='head'
    blue=(ax_>.115)&(c3[:,2]>c3[:,0]*1.6)&(c3[:,2]>.3)&(cen[:,2]>1.6);bw=blue&np.isin(lab_,['head','tailL','tailR','sideL','sideR']);lab_[bw]=np.where(cen[bw,0]>0,'bowL','bowR')
    up=(lab_=='torso')&(cen[:,2]>1.5)&((cen[:,2]>1.56)|(ax_>.1));sd=np.where(cen[:,0]>0,'L','R');hi=up&(c3[:,2]>c3[:,0]*1.1);lab_[hi]=np.char.add('bow',sd[hi]);rest=up&~hi;lab_[rest]=np.char.add('tail',sd[rest])
    for q in 'LR':lab_[np.isin(lab_,['bow'+q])]='ribbon'+q
    lab_[lab_=='neck']='torso'
else:
    P=to_std(P);cen=P[F].mean(1);c3=col[F].mean(1);hairb=[b for c in chains if c['kind'] in('hair','light','hairs') for b in c['b']]
    ks=['head','torso','armL','armR','legL','legR'];M=np.stack([g('頭',*hairb),g('上半身','上半身2','下半身','首','左肩','右肩')+sum((g(b) for c in chains if c['kind'] in('coat','skirt') for b in c['b']),np.zeros(nv)),g(*sub('左腕')),g(*sub('右腕')),g('左足','左ひざ','左足首','左つま先'),g('右足','右ひざ','右足首','右つま先')],1)
    lab_=np.array(ks,dtype='U12')[M[F].sum(1).argmax(1)];lab_[np.char.startswith(lab_,'leg')&(cen[:,2]>CFG['cut']-.005)]='torso'
    isin={k:np.zeros(nv,bool) for k in parts}
    for k,v in parts.items():isin[k][v]=True
    if 'coat' in parts:co=isin['coat'][F].all(1);lab_[co]=np.where(cen[co,1]>-.02,'coatback',np.where(cen[co,0]>0,'coatL','coatR'))
    if 'skirt' in parts:lab_[isin['skirt'][F].all(1)]='skirt'
    lab_[(lab_=='head')&(cen[:,2]<1.44)&~canon.hair_like(c3)]='torso' # bits of a collar or jacket weighted to the head
    # hair behind the ears swings on its own, behind the body; hair in front belongs to the fringe
    hd_=lab_=='head';fc=canon.hair_like(c3)|(cen[:,2]<1.47)|(cen[:,1]>J['Head'][1]);yh=J['Head'][1]+.012;isface=(cen[:,1]<yh)&(cen[:,2]>1.47)&(abs(cen[:,0])<.115)&~canon.hair_like(c3);h=hd_&fc&~isface
    _,lb=connected_components(coo_matrix((np.ones(2*len(F)),(np.r_[F[:,0],F[:,1]],np.r_[F[:,1],F[:,2]])),(nv,nv)),directed=False);lf=lb[F[:,0]];sk=canon.skin_like(c3)&hd_;h&=(np.bincount(lf,sk.astype(float))/np.maximum(np.bincount(lf,hd_.astype(float)),1))[lf]<.4 # the skull under the hair is not hair
    side=.15 if h.any() and np.percentile(abs(cen[h,0]),98)>.25 else .29 # side tails belong to the back hair with their ribbons
    back=h&~sk&(((cen[:,1]>yh)&(cen[:,2]<1.70))|(abs(cen[:,0])>side)) # the crown stays with the fringe, so no parting opens when the head turns
    hf=F[h];_,lb=connected_components(coo_matrix((np.ones(2*len(hf)),(np.r_[hf[:,0],hf[:,1]],np.r_[hf[:,1],hf[:,2]])),(nv,nv)),directed=False);fi=np.where(h)[0];lf=lb[F[fi,0]];n=np.bincount(lf);b=np.bincount(lf,back[fi].astype(float));small=n<.25*len(fi);whole=small[lf];back[fi[whole]]=(b/np.maximum(n,1))[lf[whole]]>.5 # a strand goes one way as a whole
    lowest=cen[back,2].min() if back.any() else 9
    if back.any():lab_[back]='tailL'
print({k:int((lab_==k).sum()) for k in np.unique(lab_)})
np.savez(O/'split.npz',P=P,N=N,F=F,uv=A['uv'],tri=A['tri'],lab=lab_,col=col)
