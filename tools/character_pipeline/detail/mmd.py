# MMD PMX 2.0: standard bones with leg IK, A-pose, painted expressions, hair and cloth physics
from pathlib import Path
SHAPED=True;exec(compile((Path(__file__).parent/'rig.py').read_text(encoding='utf8'),'rig','exec'))
OUT=Path(os.environ['RMC_OUT'])/f'{NAME}MMD';OUT.mkdir(parents=True,exist_ok=True);TX=canon.ID
# ---- the skirt hangs on hidden bones that turn with the thighs: the front most of the way, the back hardly. Physics alone lets a raised thigh through
HELP={} # first bone of a skirt chain -> the hidden bone that carries it
if skirt:
    new=[]
    for c in chains:
        if c['kind']!='skirt':continue
        a=c['ang'];r=float(np.interp(-np.cos(a),[-1,-.8,-.3,.3,.8],[.10,.12,.30,.60,.75]));l=float(np.clip(.5+np.sin(a),0,1));par='下半身'
        for j,q in(('左',l),('右',1-l)):
            if q*r>.02:n=f'スカート補助{len(new)+1}';new.append(dict(n=n,e=f'skirt helper{len(new)+1}',p=par,h=(J['LeftUpLeg']+J['RightUpLeg'])/2 if .02<l<.98 else J[('Left' if j=='左' else 'Right')+'UpLeg'],tail=None,move=False,give=(j+'足',q*r),layer=1));par=n
        HELP[c['b'][0]]=par
    for b in B:b['p']=B[b['p']]['n'] if b['p']>=0 else None
    for k,n in HELP.items():B[ix[k]]['p']=n
    for c in chains:
        for n in c['b'] if c['kind']=='skirt' else ():B[ix[n]]['layer']=1
    W=np.insert(W,[std]*len(new),0,1);B[std:std]=[dict(b,h=np.array(b['h'],float)) for b in new];std+=len(new);NB=len(B);ix.clear();ix.update({b['n']:i for i,b in enumerate(B)})
    for b in B:b['p']=ix[b['p']] if b['p'] else -1
# ---- A-pose: both arms down 36 degrees, blended by the same weights
L=np.tile(np.eye(3),(NB,1,1));T=np.zeros((NB,3))
for s,j,sg in(('Left','左',1),('Right','右',-1)):
    t=sg*np.radians(36);R=np.array([[np.cos(t),0,np.sin(t)],[0,1,0],[-np.sin(t),0,np.cos(t)]]);a=J[s+'Arm'].copy()
    for b in B:
        q=b['p'];i=ix[b['n']];anc=b['n']==j+'腕'
        while q>=0 and not anc:anc=B[q]['n']==j+'腕';q=B[q]['p']
        if anc:
            L[i]=R;T[i]=a-R@a;b['h']=R@b['h']+T[i]
            for k in('tail','axis'):
                if isinstance(b.get(k),np.ndarray):b[k]=R@b[k]
M=np.einsum('vb,bij->vij',W,L);pos2=np.einsum('vij,vj->vi',M,pos)+W@T;nrm2=np.einsum('vji,vj->vi',np.linalg.inv(M),nrm);l=np.linalg.norm(nrm2,axis=1);nrm2[l<1e-6]=[0,0,1];nrm2/=np.linalg.norm(nrm2,axis=1,keepdims=True)
low=pos2[:,2].min();ORG=np.array([0,-.06,low]);print('lowest',low)
E=np.unique(np.sort(np.r_[F[:,:2],F[:,1:],F[:,[2,0]]],1),axis=0);l0=np.linalg.norm(pos[E[:,0]]-pos[E[:,1]],axis=1);l1=np.linalg.norm(pos2[E[:,0]]-pos2[E[:,1]],axis=1);q=np.where(l1-l0>.015)[0];print('stretched edges',len(q))
for i in q[np.argsort(l0[q]-l1[q])][:14]:print('  ',pos[E[i]].round(3).tolist(),(l1[i]-l0[i]).round(3),[[(B[j]['n'],round(W[v,j],2)) for j in np.argsort(-W[v])[:3]] for v in E[i]])
# ---- vertices split at uv seams
key,first,inv=np.unique(np.c_[A['lv'],np.round(A['uv']*1e5)].astype(np.int64),axis=0,return_index=True,return_inverse=True);inv=inv.reshape(-1);vi=A['lv'][first].astype(int);uv=A['uv'][first].astype(float).copy();uv[:,1]=1-uv[:,1]
T3=inv[A['tri']];T3=T3[(T3[:,0]!=T3[:,1])&(T3[:,1]!=T3[:,2])&(T3[:,0]!=T3[:,2])]
grp=np.zeros(nv,int);hd=W[:,ix['頭']]+W[:,[ix[b] for c in chains if c['kind'] in('hair','light','stiff','hairs') for b in c['b']]].sum(1);grp[hd>.5]=1;grp[[v for v,(k,_) in P2.items() if k>0 and hd[v]<=.5]]=2
hairy=(col[:,2]<.72)&(col[:,0]>.6)|(col[:,2]>col[:,0]*1.4) if ALICE else canon.hair_like(col);tg=np.array([np.bincount(grp[vi[t]],minlength=3).argmax() for t in T3]);hv=np.array([hairy[vi[t]].sum()>=2 for t in T3]);phy=W[:,[ix[b] for c in chains if c['kind'] in('hair','light','stiff','hairs') for b in c['b']]].sum(1);tm=np.where(tg==1,np.where(hv|(phy[vi[T3]].max(1)>.3),1,0),np.where(tg==2,3,2))
Vp,Vn,Vu,Vw=[pos2[vi]],[nrm2[vi]],[uv],[W[vi]];nV=len(vi)
mats=[('顔・頭','face',1,1),('髪・リボン','hair',1,1),('服・体','body',1,1),('コート・スカート','coat',1,1)];faces=[T3[tm==i] for i in range(4)];print('tris',[len(f) for f in faces])
# ---- expression patches
face=Image.open(canon.look('hi_look.png','hi_std.png')).convert('RGB');PT=mmdface.paint(face);at,RG=mmdface.atlas(PT);at.save(OUT/f'{TX}_face.png');f=mmdface.surface(posC,nrm,col,W[:,ix['頭']]>.9,F)
groups=[('まばたき左','blinkL',('blinkL',)),('まばたき右','blinkR',('blinkR',)),('笑い左','smileL',('smileL',)),('笑い右','smileR',('smileR',)),('困り眉','brow sad',('sadL','sadR')),('怒り眉','brow angry',('angryL','angryR')),('照れ頬','blush',('blushL','blushR'))]+[('口'+a,'mouth '+b,(b,)) for a,b in(('あ','a'),('い','i'),('う','u'),('え','e'),('お','o'),('にっこり','grin'),('への字','frown'))]
mouthv={}
for n,e,ks in groups:
    fs=[]
    for k in ks:
        p,q,t,tr=mmdface.grid(f,*RG[k]);p=to_real(p);w=np.zeros((len(p),NB));w[:,ix['頭']]=1;Vp.append(p);Vn.append(q);Vu.append(t);Vw.append(w);fs.append(tr+nV);mouthv[k]=(nV,p);nV+=len(p)
    mats.append((n,e,0,0));faces.append(np.concatenate(fs))
fx=lambda p:np.stack([p[...,0],p[...,2],p[...,1]],-1)
Vp=fx(np.concatenate(Vp)-ORG)*K;Vn=fx(np.concatenate(Vn));Vu=np.concatenate(Vu);Vw=np.concatenate(Vw)
pt=lambda h:fx(np.asarray(h,float)-ORG)*K;vc=lambda h:fx(np.asarray(h,float))*K
# ---- morphs. material index >= 4 are the patches; alpha 0 at rest
MO=[];mi={n:i for i,(n,*_) in enumerate(mats)}
def mat_m(n,e,pn,ms,gain=2.0):MO.append((n,e,pn,8,[struct.pack('<bB4f3ff3f4ff4f4f4f',mi[m],1,0,0,0,gain,0,0,0,0,0,0,0,0,0,0,0,0,*[0]*12) for m in ms]))
eye,mo,br,ot=2,3,1,4
mat_m('まばたき','blink',eye,('まばたき左','まばたき右'));mat_m('笑い','smile',eye,('笑い左','笑い右'));mat_m('ウィンク','wink',eye,('笑い左',));mat_m('ウィンク右','wink R',eye,('笑い右',));mat_m('ウィンク２','wink2',eye,('まばたき左',));mat_m('ｳｨﾝｸ２右','wink2 R',eye,('まばたき右',))
hidden=[]
for a,k in(('あ','a'),('い','i'),('う','u'),('え','e'),('お','o')): # opens with the value: patch is squashed at rest
    o,p=mouthv[k];c=pt([[0,0,RZ(1.5335)]])[0,1];r=range(o,o+len(p));rows=[]
    for i in r:full=Vp[i,1];Vp[i,1]=c+(full-c)*.45;rows.append(struct.pack('<i3f',i,0,full-Vp[i,1],0))
    hidden.append((a,k,rows))
for a,k,rows in hidden:MO.append((a+'開き','open '+k,0,1,rows));mat_m(a+'表示','show '+k,0,('口'+a,),3.0)
idx=lambda n:next(i for i,m in enumerate(MO) if m[0]==n)
for a,k,_ in hidden:MO.append((a,k,mo,0,[struct.pack('<hf',idx(a+'開き'),1),struct.pack('<hf',idx(a+'表示'),1)]))
mat_m('にっこり','grin',mo,('口にっこり',));mat_m('∧','frown',mo,('口への字',));mat_m('困る','sad',br,('困り眉',));mat_m('怒り','angry',br,('怒り眉',));mat_m('照れ','blush',ot,('照れ頬',),1.0)
# ---- rigid bodies and joints
RB=[];JT=[];rid={}
def euler(R): # MMD order: R = Ry * Rx * Rz
    x=np.arcsin(np.clip(-R[1,2],-1,1));return np.array([x,np.arctan2(R[0,2],R[2,2]),np.arctan2(R[1,0],R[1,1])])
def along(d): # capsule's y axis along d
    y=d/np.linalg.norm(d);a=np.array([0,0,1.]) if abs(y[2])<.9 else np.array([1.,0,0]);x=np.cross(y,a);x/=np.linalg.norm(x);return np.stack([x,y,np.cross(x,y)],1)
def body(n,b,gr,mask,shape,size,p,R,mode,mass=1,ld=.5,ad=.5,rest=0,fr=.5):rid[n]=len(RB);RB.append(dict(n=n,b=ix[b],g=gr,mask=mask,s=shape,size=size,p=p,r=euler(R),mode=mode,phys=(mass,ld,ad,rest,fr)))
def cap(n,b,a,c,r,gr=0):
    a,c=pt(a),pt(c);h=max(np.linalg.norm(c-a),.01);body(n,b,gr,0xFFFF^1,2,(r*K,h,0),(a+c)/2,along(c-a),0)
hd=lambda n:B[ix[n]]['h']
DY=0. if ALICE else J['Spine1'][1]+.0818 # how much further forward this spine is
HV=pos[(W[:,ix['頭']]>.9)&(posC[:,2]>1.52)&(posC[:,2]<1.80)];HC=(np.percentile(HV,3,0)+np.percentile(HV,97,0))/2;HR=.118 if ALICE else float(np.clip(min(np.ptp(np.percentile(HV,[5,95],0),0)[:2])*.42,.06,.14))
body('頭','頭',0,0xFFFE,0,(HR*K,0,0),pt((0,-.065,1.655) if ALICE else (0,HC[1],HC[2])),np.eye(3),0);cap('首','首',J['Neck'],J['Head'],.04);cap('胸','上半身2',(0,-.05+DY,RZ(1.24)),(0,-.05+DY,RZ(1.35)),.10*WD_);cap('腹','上半身',(0,-.06+DY,RZ(1.10)),(0,-.06+DY,RZ(1.17)),.085*WD_);cap('腰','下半身',(-.05,-.055+DY,RZ(.97)),(.05,-.055+DY,RZ(.97)),.09*WD_)
for j in'左右':
    cap(j+'腕',j+'腕',hd(j+'腕'),hd(j+'ひじ'),.042);cap(j+'ひじ',j+'ひじ',hd(j+'ひじ'),hd(j+'手首'),.038);k,a=hd(j+'ひざ'),hd(j+'足首')
    h=hd(j+'足')-[0,0,.03];cap(j+'足',j+'足',h+(k-h)*.05,k,.066);cap(j+'ひざ',j+'ひざ',k,a+(k-a)*.05,.055)
deg=np.pi/180
PH={'hair':dict(g=1,m=(1.2,.9,.7,.5),lo=(-25,-12,-25),hi=(25,12,25),k=(110,60,110),mask=0b1),'light':dict(g=2,m=(.3,.3,.2,.2),lo=(-18,-8,-18),hi=(18,8,18),k=(40,40,40),mask=0b0),'stiff':dict(g=3,m=(.15,.12,.1),lo=(-10,-4,-10),hi=(10,4,10),k=(80,80,80),mask=0b0),
 'hairs':dict(g=6,m=(.6,.45,.3),lo=(-22,-6,-16),hi=(22,6,16),k=(120,60,120),mask=0b1),
 'coat':dict(g=4,m=(1.0,.8,.6),lo=(-35,-6,-22),hi=(35,6,22),k=(260,120,260),mask=0b1),'skirt':dict(g=5,m=(.8,.5),lo=(-60,-8,-25),hi=(60,8,25),k=(140,60,140),mask=0b1)}
def joint(n,a,b,p,r,lo,hi,k,pl=(0,0,0),kp=(0,0,0)):JT.append((n,rid[a],rid[b],p,r,-np.array(pl,float),np.array(pl,float),np.array(lo)*deg,np.array(hi)*deg,kp,k))
base={'hair':'頭','light':'頭','stiff':'頭','hairs':'頭','coat':'腰','skirt':'腰'}
for n in dict.fromkeys(HELP.values()):body(n,n,5,0,0,(.2,0,0),pt(B[ix[n]]['h']),np.eye(3),0) # what the skirt's joints hold on to
for c in chains:
    h=PH[c['kind']];prev=HELP.get(c['b'][0],base[c['kind']])
    for i,b in enumerate(c['b']):
        a,z=pt(c['pts'][i]),pt(c['pts'][i+1]);d=z-a;l=np.linalg.norm(d);r=c['rad'][i]*K
        if 'ang' in c: # flat boxes facing outwards
            o=fx(np.array([np.sin(c['ang']),np.cos(c['ang']),0]));y=-d/l;x=np.cross(y,o);x/=np.linalg.norm(x);R=np.stack([x,y,np.cross(x,y)],1);wd=np.linalg.norm((c['pts'][i]+c['pts'][i+1])[:2]/2-c['ax'])*c['da']*.40*K;size=(wd,l*.46,r*.35);c.setdefault('w',[]).append(wd);sh=1
        else:R=along(-d);size=(r,max(l-r,.05),0);sh=2
        body(b,b,h['g'],h['mask'],sh,size,(a+z)/2,R,1,h['m'][i],.6 if c['kind'] in('coat','skirt','hairs') else .5,.95 if c['kind'] in('coat','skirt','hairs') else .9)
        s=.45 if i==0 and c['kind'] in('hair',) else 1;joint(b,prev,b,a,euler(R),np.array(h['lo'])*s,np.array(h['hi'])*s,h['k']);prev=b
for bn,loop,nm in((skirt,True,'スカート'),(coat,False,'コート'),(hairs,True,'髪')): # neighbours hold the cloth together
    n=len(bn)
    for i in range(n if loop else n-1):
        for lv in range(len(bn[0][0])):
            a,b=bn[i],bn[(i+1)%n];p=(pt(a[1][lv])+pt(a[1][lv+1])+pt(b[1][lv])+pt(b[1][lv+1]))/4;gap=np.linalg.norm(pt(a[1][lv+1])-pt(b[1][lv+1]));joint(f'{nm}横{i+1}_{lv+1}',a[0][lv],b[0][lv],p,RB[rid[a[0][lv]]]['r'],(-50,-50,-50),(50,50,50),(5,5,5),(gap*.22,)*3,(30,30,30))
# ---- write
t=lambda s:(lambda b:struct.pack('<i',len(b))+b)(s.encode('utf-16-le'));v3=lambda p:struct.pack('<3f',*p);out=[b'PMX '+struct.pack('<fB8B',2.0,8,0,0,4,1,1,2,2,2)]
JN,EN=('アリス','Alice Bedford') if ALICE else (canon.DISPLAY,NAME)
CM=('アリス・ベッドフォード（Alice Bedford）\r\n\r\nMeshy で生成したモデルを' if ALICE else f'{JN}\r\n\r\n3D モデルを')+' MMD 用に変換したものです。\r\n標準ボーン＋足ＩＫ、表情モーフ'+('、髪・コート・スカートの物理演算つき。' if ALICE else '、物理演算つき。' if chains else 'つき。')
out+=[t(JN),t(EN),t(CM),t(f'{EN}, converted from a '+('Meshy' if ALICE else '3D')+' model for MMD.\r\nStandard bones, leg IK, expression morphs'+(', hair and coat physics.' if ALICE else ', physics.' if chains else '.')),struct.pack('<i',nV)]
o=np.argsort(-Vw,1,kind='stable')[:,:4];w=np.take_along_axis(Vw,o,1);w[w<.005]=0;w/=w.sum(1,keepdims=True)
for i in range(nV):
    q=w[i];h=v3(Vp[i])+v3(Vn[i])+struct.pack('<2f',*Vu[i]);m=(q>0).sum()
    out.append(h+(struct.pack('<Bh',0,o[i,0]) if m==1 else struct.pack('<B2hf',1,*o[i,:2],q[0]) if m==2 else struct.pack('<B4h4f',2,*o[i],*q))+struct.pack('<f',1))
al=np.concatenate(faces)[:,::-1];out.append(struct.pack('<i',al.size)+al.astype('<i4').tobytes());out.append(struct.pack('<i',2)+t(f'{TX}.png')+t(f'{TX}_face.png'))
out.append(struct.pack('<i',len(mats)))
for (n,e,edge,on),fc in zip(mats,faces):out.append(t(n)+t(e)+struct.pack('<4f3ff3fB4ffbbBBB',1,1,1,1 if on else 0,0,0,0,5,.5,.5,.5,0x1F if on else 0x09,.28,.16,.12,.65,.5 if on else 0,0 if on else 1,-1,0,1,1 if on else 1)+t('')+struct.pack('<i',fc.size))
out.append(struct.pack('<i',NB))
for b in B:
    isn=isinstance(b['tail'],str);tw='axis' in b;fl=(1 if isn else 0)|2|8|16|(4 if b['move'] else 0)|(0x20 if 'ik' in b else 0)|(0x400 if tw else 0)
    if b.get('phys'):fl&=~16
    if 'give' in b:fl=2|0x100 # turns with another bone; not shown
    x=t(b['n'])+t(b['e'])+v3(pt(b['h']))+struct.pack('<hiH',b['p'],b.get('layer',1 if 'ik' in b else 0),fl);x+=struct.pack('<h',ix[b['tail']]) if isn else v3(vc(b['tail']) if b['tail'] is not None else (0,0,0))
    if 'give' in b:x+=struct.pack('<hf',ix[b['give'][0]],b['give'][1])
    if tw:a=vc(b['axis']);x+=v3(a/np.linalg.norm(a))
    if 'ik' in b:
        tg,n,li,lk=b['ik'];x+=struct.pack('<hifi',ix[tg],n,li,len(lk))
        for q,lo,hi in lk:x+=struct.pack('<hB',ix[q],lo is not None)+(v3(lo)+v3(hi) if lo else b'')
    out.append(x)
out.append(struct.pack('<i',len(MO)))
for n,e,pn,ty,rows in MO:out.append(t(n)+t(e)+struct.pack('<BBi',pn,ty,len(rows))+b''.join(rows))
hasn=lambda *k:[b['n'] for b in B[:std] if any(q in b['n'] for q in k)]
fing=hasn('指');arms=[n for n in hasn('肩','腕','ひじ','手') if n not in fing];legs=[n for n in hasn('足','ひざ','つま先') if 'ＩＫ' not in n]
fr=[('Root','Root',1,['全ての親']),('表情','Exp',1,None),('センター','center',0,['センター','グルーブ']),('ＩＫ','IK',0,hasn('ＩＫ')),('体(上)','upper',0,['上半身','上半身2','首','頭']),('腕','arms',0,arms),('指','fingers',0,fing),('体(下)','lower',0,['下半身']+legs),('髪','hair',0,[b for c in chains if c['kind'] in('hair','light','stiff','hairs') for b in c['b']]),('コート' if coat else '衣装','coat',0,[b for c in chains if c['kind'] in('coat','skirt') for b in c['b']])];fr=[f for f in fr if f[3] is None or f[3]]
assert sorted(n for f in fr if f[3] for n in f[3])==sorted(b['n'] for b in B if 'give' not in b),set(ix)-{n for f in fr if f[3] for n in f[3]}
out.append(struct.pack('<i',len(fr)))
for n,e,sp,q in fr:
    r=[struct.pack('<Bh',1,i) for i,m in enumerate(MO) if m[2]] if q is None else [struct.pack('<Bh',0,ix[b]) for b in q];out.append(t(n)+t(e)+struct.pack('<Bi',sp,len(r))+b''.join(r))
out.append(struct.pack('<i',len(RB)))
for r in RB:out.append(t(r['n'])+t('')+struct.pack('<hBHB',r['b'],r['g'],r['mask'],r['s'])+v3(r['size'])+v3(r['p'])+v3(r['r'])+struct.pack('<5fB',*r['phys'],r['mode']))
out.append(struct.pack('<i',len(JT)))
for n,a,b,p,r,pl,ph,al_,ah,kp,ka in JT:out.append(t(n)+t('')+struct.pack('<Bhh',0,a,b)+b''.join(map(v3,(p,r,pl,ph,al_,ah,kp,ka))))
(OUT/f'{NAME}.pmx').write_bytes(b''.join(out));Image.open(canon.look('look.png','mmd.png')).convert('RGB').save(OUT/f'{TX}.png')
kinds=[k for k in('hair','light','stiff','hairs','coat','skirt') if any(c['kind']==k for c in chains)];json.dump(dict(faces=len(al),kinds=kinds,bones=NB),open(S/'mmd_facts.json','w'))
print('verts',nV,'faces',len(al),'bones',NB,'morphs',len(MO),'bodies',len(RB),'joints',len(JT),'height',Vp[:,1].max().round(2),{n:pt(B[ix[n]]['h']).round(2).tolist() for n in('センター','上半身','頭','左足','左腕')},(OUT/f'{NAME}.pmx').stat().st_size)
