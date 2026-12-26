# VRChat arrays for PC and Quest: weights come from the full mesh (MMD build), patches become blend shapes
import json,sys
from pathlib import Path
LITE=SHAPED=True;exec(compile((Path(__file__).parent/'rig.py').read_text(encoding='utf8'),'rig','exec'))
from scipy.spatial import cKDTree
SC=.85;low=pos[:,2].min();ORG=np.array([0,-.06,low]);P0=pos;N0=nrm;face=Image.open(canon.look('hi_look.png','hi_std.png')).convert('RGB')
# ---- Unity names (Mixamo style maps to Humanoid by itself)
U={'下半身':'Hips','上半身':'Spine','上半身2':'Spine1','首':'Neck','頭':'Head'}
for s,j in(('Left','左'),('Right','右')):
    U.update({j+'肩':s+'Shoulder',j+'腕':s+'Arm',j+'腕捩':s+'Arm',j+'ひじ':s+'ForeArm',j+'手捩':s+'ForeArm',j+'手首':s+'Hand',j+'足':s+'UpLeg',j+'ひざ':s+'Leg',j+'足首':s+'Foot',j+'つま先':s+'ToeBase'})
    for f,fj,nn in FN:
        for i in(1,2,3):U[j+fj+nn[i-1]]=f'{s}Hand{f}{i}'
    b=ix[j+'足首'];toe=W0[:,names.index(s+'ToeBase')];W[:,b]-=toe;W[:,ix[j+'つま先']]+=toe
for b in B:
    if b.get('phys'):U[b['n']]=b['e'][0].upper()+b['e'][1:]
head=dict(Hips=J['Hips'],Spine=J['Spine'],Spine1=J['Spine1'],Neck=J['Neck'],Head=J['Head']);par=dict(Hips=None,Spine='Hips',Spine1='Spine',Neck='Spine1',Head='Neck');tail={}
for s in('Left','Right'):
    L=['Shoulder','Arm','ForeArm','Hand'];Q=['UpLeg','Leg','Foot','ToeBase']
    for c,p in((L,'Spine1'),(Q,'Hips')):
        for n in c:head[s+n]=J[s+n];par[s+n]=p;p=s+n
    for f,_,_ in FN:
        p=s+'Hand'
        for i in(1,2,3):n=f'{s}Hand{f}{i}';head[n]=J[n];par[n]=p;p=n
        d=head[n]-head[n[:-1]+'2'];tail[n]=head[n]+d*.8
ctr=lambda k:np.mean([c['pts'][0] for c in chains if c['kind']==k] or [[0,0,0]],0)
head['CoatRoot']=ctr('coat');par['CoatRoot']='Hips';head['SkirtRoot']=ctr('skirt');par['SkirtRoot']='Hips';HAVE={c['kind'] for c in chains};head['HairLoose']=np.array([0,-.02,RZ(1.70)]);par['HairLoose']='Head';head['HairRoot']=np.array([0,J['Head'][1],RZ(1.66)]);par['HairRoot']='Head'
for n,k in(('CoatRoot','coat'),('SkirtRoot','skirt'),('HairLoose','light'),('HairRoot','hairs')):
    if k not in HAVE:head.pop(n);par.pop(n)
root={'hair':'Head','light':'HairLoose','stiff':'Head','coat':'CoatRoot','skirt':'SkirtRoot','hairs':'HairRoot'}
for c in chains:
    p=root[c['kind']]
    for i,b in enumerate(c['b']):n=U[b];head[n]=c['pts'][i];tail[n]=c['pts'][i+1];par[n]=p;p=n
order=list(head);ui={n:i for i,n in enumerate(order)};WU=np.zeros((nv,len(order)))
for b in B:
    if W[:,ix[b['n']]].any():WU[:,ui[U[b['n']]]]+=W[:,ix[b['n']]]
assert abs(WU.sum(1)-1).max()<1e-6
ncol=col;PT=mmdface.paint(face)
for s,sg in(('L',1),('R',-1)): # opaque blush: painted over the real skin
    bx,im=PT['blush'+s];_,b,_=mmdface.skin(face,bx,(sg*.074,1.57),(1e-3,1e-3));b=b.convert('RGBA');b.alpha_composite(im);PT['blush'+s]=(bx,b)
at,RG=mmdface.atlas({k:(b,i.convert('RGB').convert('RGBA')) for k,(b,i) in PT.items()});bg=Image.new('RGB',at.size,(253,230,214));bg.paste(at,(0,0),at.split()[3]);(S/'vrc').mkdir(exist_ok=True);NAME_B,NAME_F=f'{NAME}_Body.png',f'{NAME}_Face.png';bg.resize((1024,1024),Image.LANCZOS).save(S/'vrc'/NAME_F);Image.open(canon.look('look.png','mmd.png')).convert('RGB').save(S/'vrc'/NAME_B)
ELL={};DEPTH=np.load(S/'hi_depth.npz')['y']
for s,sg in(('L',1),('R',-1)):
    for k in('blink','smile'):ELL[k+s]=((sg*.0692,1.6150),(.0432,.0406),.012,.0002 if k=='smile' else 0)
    for k in('sad','angry'):ELL[k+s]=((sg*.058,1.6708),(.0390,.0148),.010,0)
    ELL['blush'+s]=((sg*.074,1.570),(.0225,.0130),.010,-.0004)
for i,k in enumerate(('a','i','u','e','o','grin','frown')):ELL[k]=((0,1.5320),(.0350,.0238),.010,.0002*i)
def disc(f,k,seg,rings,extra):
    (cx,cz),(rx,rz),back,front=ELL[k];X=[cx];Z=[cz];T=[]
    for r in range(1,rings+1):
        for a in np.arange(seg)*2*np.pi/seg:X.append(cx+rx*r/rings*np.cos(a));Z.append(cz+rz*r/rings*np.sin(a))
    q=lambda r,a:1+(r-1)*seg+a%seg
    for a in range(seg):
        T.append((0,q(1,a),q(1,a+1)))
        for r in range(1,rings):T+=[(q(r,a),q(r+1,a),q(r+1,a+1)),(q(r,a),q(r+1,a+1),q(r,a+1))]
    X,Z=np.array(X),np.array(Z);Y=f(X,Z)-front-extra
    if not ALICE: # eyes may lie deep in their sockets: hide the patch behind whatever is there
        q=to_real(np.stack([X,Z],1));deep=DEPTH[((1.96-q[:,1])/.0015).astype(int).clip(0,399),((q[:,0]+.3)/.0015).astype(int).clip(0,399)];back=float(np.clip(np.nanmax(np.r_[deep-Y,0])+.006,back,.06))
    bx,uv=RG[k];u=uv[0]+(uv[2]-uv[0])*(X-bx[0])/(bx[1]-bx[0]);v=uv[3]+(uv[1]-uv[3])*(Z-bx[2])/(bx[3]-bx[2])
    return to_real(np.stack([X,Y,Z],1)),np.stack([u,1-v],1),np.array(T),back
VIS=dict(ff=('i',.55),th=('e',.55),dd=('i',.75),kk=('e',.6),ch=('i',1),ss=('i',.8),nn=('i',.45),rr=('o',.65),aa=('a',1),e=('e',1),ih=('i',1),oh=('o',1),ou=('u',1))
def lod(name,seg,rings,extra):
    D=canon.load_mesh(name,True);p,n=D['pos'].astype(float),D['nrm'].astype(float);tri=D['tri'];lv=D['lv'].astype(int);uv=D['uv']
    d,k=cKDTree(np.c_[P0,N0*.004]).query(np.c_[p,n*.004]);w=WU[k].copy();print(name,'transfer distance mm',(1000*d.max()).round(2))
    if name=='vrc_quest' and 'skirt' in parts: # no skirt bones: the skirt follows the thighs, blended in below the belt
        sk=np.zeros(nv,bool);sk[parts['skirt']]=True;m=np.where(sk[k])[0];o=k[m];b=sm(CUT-p[m,2],0,.10);leg=np.stack([W0[o,names.index(s+'UpLeg')] for s in('Left','Right')],1);t=np.minimum(leg.sum(1),1)*b*.8;leg/=np.maximum(leg.sum(1),1e-9)[:,None];w[m]=0;w[m,ui['LeftUpLeg']]=t*leg[:,0];w[m,ui['RightUpLeg']]=t*leg[:,1];w[m,ui['Hips']]=1-t
        cm=col[k]
    cm=col[k];hw=w[:,ui['Head']]>.9;f=mmdface.surface(to_std(p),n,cm,hw,lv[tri].astype(int))
    V=[p];Nn=[n];UV=[uv[tri].reshape(-1,2)];T=[lv[tri]];mat=[np.zeros(len(tri),int)];Ws=[w];at={};o=len(p);nt=len(tri)
    for key in ELL:
        q,u,t,back=disc(f,key,seg,rings,extra);at[key]=(o,q,back);V.append(q+[0,back,0]);Nn.append(np.tile([0,-1.,0],(len(q),1)));UV.append(u[t].reshape(-1,2));T.append(t+o);mat.append(np.ones(len(t),int));z=np.zeros((len(q),len(order)));z[:,ui['Head']]=1;Ws.append(z);o+=len(q)
    V=np.concatenate(V);shapes={}
    def shape(nm,ks):
        dl=np.zeros_like(V)
        for key,scale in ks:
            a,q,back=at[key];g=q.copy();g[:,2]=RZ(1.5335)+(g[:,2]-RZ(1.5335))*scale if scale!=1 else g[:,2];dl[a:a+len(q)]=g-V[a:a+len(q)]
        shapes[nm]=dl
    for nm in('sil','pp'):shape('vrc.v_'+nm,[]);shapes['vrc.v_'+nm][at['a'][0]]=[0,.0002,0]
    for nm,ks in VIS.items():shape('vrc.v_'+nm,[ks])
    both=lambda k:[(k+'L',1),(k+'R',1)]
    for nm,ks in(('vrc.blink',both('blink')),('Wink_L',[('smileL',1)]),('Wink_R',[('smileR',1)]),('EyesSmile',both('smile')),('EyesClosed',both('blink')),('Grin',[('grin',1)]),('Frown',[('frown',1)]),('MouthOpen',[('a',1)]),('MouthO',[('o',1)]),('BrowSad',both('sad')),('BrowAngry',both('angry')),('Blush',both('blush'))):shape(nm,ks)
    W4=np.concatenate(Ws);g=np.argsort(-W4,1,kind='stable')[:,:4];x=np.take_along_axis(W4,g,1);x[x<.01]=0;x/=x.sum(1,keepdims=True)
    fx=lambda a:(a-ORG)*SC
    use=[n for n in order if not(name=='vrc_quest' and n.startswith('Skirt'))];assert name!='vrc_quest' or not W4[:,[ui[n] for n in order if n not in use]].any()
    np.savez(S/f'vrc/{name}.npz',pos=fx(V),nrm=np.concatenate(Nn),tri=np.concatenate(T),uv=np.concatenate(UV),mat=np.concatenate(mat),wi=g,ww=x,order=order,use=use,shapes=np.array(list(shapes)),deltas=np.stack(list(shapes.values()))*SC)
    json.dump(dict(bones=[dict(n=n,p=par[n],h=fx(head[n]).tolist(),t=fx(tail[n]).tolist() if n in tail else None) for n in use]),open(S/f'vrc/{name}.json','w'))
    json.dump(dict(tris=int(sum(map(len,T))),bones=len(use)),open(S/f'vrc/{name}_facts.json','w'))
    print(name,'verts',len(V),'tris',sum(map(len,T)),'bones',len(use),'shapes',len(shapes))
surf_front=np.percentile(pos[(abs(posC[:,0])<.03)&(abs(posC[:,2]-1.58)<.03),1],15)
lod('vrc_pc',24,5,.0004);ELL.update({k:(*ELL[k][:3],.0030) for k in('blushL','blushR')});lod('vrc_quest',20,4,.0042);eyep=(np.array([0,-.165 if ALICE else float(surf_front),RZ(1.615)])-ORG)*SC;print('eye',eyep.round(4).tolist(),'top',(1.85-low)*SC)
facts={n:json.load(open(S/f'vrc/{n}_facts.json')) for n in('vrc_pc','vrc_quest')};json.dump(dict(eye_y=round(float(eyep[2]),3),eye_z=round(float(-eyep[1]),3),kinds=sorted(HAVE),height=round(float((pos[:,2].max()-low)*SC),2),**facts),open(S/'vrc/facts.json','w'))
