# The rig shared by MMD, VRChat and Live2D: standard Japanese bones, chains for hair and cloth, weights.
# Run with exec(); set LITE=True first for fewer cloth bones, SHAPED=True for the pointed chin (3D versions).
import numpy as np,struct,json,os
from pathlib import Path
from PIL import Image
from scipy.sparse import coo_matrix
from scipy.sparse.csgraph import connected_components
import canon,mmdface
from canon import CFG,ALICE,NAME,to_std,to_real,real_z
S=canon.WORK;K=10.8;LITE=globals().get('LITE',False);WD_=canon.WIDE
A=canon.load_mesh('mmd',globals().get('SHAPED',False));pos,nrm=A['pos'].astype(float),A['nrm'].astype(float);F=A['lv'][A['tri']].astype(int);nv=len(pos)
names=[str(n).replace('mixamorig:','') for n in A['names']];J={str(n).replace('mixamorig:',''):np.array(p,float) for n,p in zip(A['jn'],A['jp'])};W0=A['w'].astype(float);W0/=W0.sum(1,keepdims=True);JP={str(n).replace('mixamorig:',''):str(p).replace('mixamorig:','') for n,p in zip(A['jn'],A['jpar'])}
tex=np.asarray(Image.open(S/'mmd.png').convert('RGB'))/255.;H,WD=tex.shape[:2];c=tex[((1-A['uv'][:,1])%1*(H-1)).astype(int),(A['uv'][:,0]%1*(WD-1)).astype(int)];col=np.zeros((nv,3));k=np.zeros(nv);np.add.at(col,A['lv'],c);np.add.at(k,A['lv'],1);col/=np.maximum(k,1)[:,None]
posC=to_std(pos) # the same points in standard proportions, for every rule with fixed heights
sm=lambda x,a,b:(lambda t:t*t*(3-2*t))(np.clip((x-a)/(b-a),0,1))
# ---- bones: name, english, parent, head (Blender metres), flags ...
B=[];ix={}
def bone(n,e,par,h,tail=None,move=False,**k):ix[n]=len(B);B.append(dict(n=n,e=e,p=ix[par] if par else -1,h=np.array(h,float),tail=tail,move=move,**k))
C0=np.array([0,-.05,0]);RZ=real_z
bone('全ての親','root',None,(0,0,0),'センター',True);bone('センター','center','全ての親',C0+[0,0,RZ(.74)],np.array([0,0,-RZ(.74)]),True);bone('グルーブ','groove','センター',C0+[0,0,RZ(.76)],np.array([0,0,.1]),True)
wa=J['Spine'];bone('上半身','upper body','グルーブ',wa,'上半身2');bone('上半身2','upper body2','上半身',J['Spine1']*.6+J['Spine2']*.4,'首');bone('首','neck','上半身2',J['Neck'],'頭');bone('頭','head','首',J['Head'],np.array([0,0,.12]))
bone('下半身','lower body','グルーブ',wa,np.array([0,0,-.12]))
FN=(('Thumb','親指',('０','１','２')),('Index','人指',('１','２','３')),('Middle','中指',('１','２','３')),('Ring','薬指',('１','２','３')),('Pinky','小指',('１','２','３')))
FN=tuple(f for f in FN if all(f'{s}Hand{f[0]}{i}' in J for s in('Left','Right') for i in(1,2,3))) # fingers this skeleton has
if not any(f[0]=='Middle' for f in FN):raise SystemExit('ERROR 骨架缺少完整的中指骨骼（三节），做不了 MMD、VRChat 和 Live2D')
smap={'Hips':'下半身','Spine':'上半身','Spine1':'上半身2','Spine2':'上半身2','Neck':'首','Head':'頭'}
for s,j,e in(('Left','左','_L'),('Right','右','_R')):
    a,b,h=J[s+'Arm'],J[s+'ForeArm'],J[s+'Hand'];bone(j+'肩','shoulder'+e,'上半身2',J[s+'Shoulder'],j+'腕');bone(j+'腕','arm'+e,j+'肩',a,j+'ひじ');bone(j+'腕捩','arm twist'+e,j+'腕',a+(b-a)*.6,None,axis=b-a);bone(j+'ひじ','elbow'+e,j+'腕捩',b,j+'手首')
    bone(j+'手捩','wrist twist'+e,j+'ひじ',b+(h-b)*.6,None,axis=h-b);bone(j+'手首','wrist'+e,j+'手捩',h,j+'中指１')
    for f,fj,nn in FN:
        for i in(1,2,3):
            p=J[f'{s}Hand{f}{i}'];n=j+fj+nn[i-1];bone(n,f'{f.lower()}{i}{e}',j+'手首' if i==1 else j+fj+nn[i-2],p,j+fj+nn[i] if i<3 else (p-J[f'{s}Hand{f}2'])*.8);smap[f'{s}Hand{f}{i}']=n
    smap.update({s+'Shoulder':j+'肩',s+'UpLeg':j+'足',s+'Leg':j+'ひざ',s+'Foot':j+'足首',s+'ToeBase':j+'足首',s+'Hand':j+'手首'})
B[ix['左中指１']];leg=[]
for s,j,e in(('Left','左','_L'),('Right','右','_R')):
    bone(j+'足','leg'+e,'下半身',J[s+'UpLeg'],j+'ひざ');bone(j+'ひざ','knee'+e,j+'足',J[s+'Leg'],j+'足首');bone(j+'足首','ankle'+e,j+'ひざ',J[s+'Foot'],j+'つま先');bone(j+'つま先','toe'+e,j+'足首',J[s+'ToeBase']*[1,1,0]+[0,-.03,.012],None)
for s,j,e in(('Left','左','_L'),('Right','右','_R')):
    bone(j+'足ＩＫ','leg IK'+e,'全ての親',J[s+'Foot'],np.array([0,.1,0]),True,ik=(j+'足首',40,2.0,((j+'ひざ',(-np.pi,0,0),(-.5*np.pi/180,0,0)),(j+'足',None,None))))
    bone(j+'つま先ＩＫ','toe IK'+e,j+'足ＩＫ',B[ix[j+'つま先']]['h'],np.array([0,0,-.08]),True,ik=(j+'つま先',3,4.0,((j+'足首',None,None),)))
std=len(B);chains=[]
def chain(nm,en,par,pts,rad,**k): # pts: heads plus the end point
    L=[]
    for i,p in enumerate(pts[:-1]):n=f'{nm}{i+1}';bone(n,f'{en}{i+1}',par if i==0 else L[-1],p,(f'{nm}{i+2}' if i+2<len(pts) else pts[-1]-p),phys=True);L.append(n)
    chains.append(dict(b=L,par=par,pts=[np.array(p,float) for p in pts],rad=rad if hasattr(rad,'__len__') else [rad]*len(L),**k));return L
def tipof(b,far):q=pos[W0[:,names.index(b)]>.5];d=(q-far)@((J[b]-far)/np.linalg.norm(J[b]-far));m=d>np.percentile(d,85);return q[m].mean(0)
if ALICE: # her twin tails, ribbons, side hair and ahoge, bone by bone
    for j,e,ids,rb,sd in(('左','L',('027','026','025','024'),('036','035'),('040','039')),('右','R',('031','030','029','028'),('038','037'),('042','041'))):
        p=[J['Bone_'+i] for i in ids]
        for g,i in zip(chain(j+'ツインテ','twintail'+e,'頭',p+[tipof('Bone_'+ids[-1],p[-2])],(.045,.055,.055,.04),kind='hair'),ids):smap['Bone_'+i]=g
        p=[J['Bone_'+i] for i in rb]
        for g,i in zip(chain(j+'リボン','ribbon'+e,'頭',p+[tipof('Bone_'+rb[-1],p[0])],.018,kind='light'),rb):smap['Bone_'+i]=g
        p=[J['Bone_'+i] for i in sd]
        for g,i in zip(chain(j+'横髪','sidehair'+e,'頭',p+[tipof('Bone_'+sd[-1],p[0])],.016,kind='light'),sd):smap['Bone_'+i]=g
    p=[J['Bone_'+i] for i in('034','033','032')]
    for g,i in zip(chain('アホ毛','ahoge','頭',p+[np.array([.055,-.07,1.893])],.008,kind='stiff'),('034','033','032')):smap['Bone_'+i]=g
elif CFG['hair_bones']: # chains that the skeleton already has under the head
    HB=set(CFG['hair_bones']);kids={n:[c for c in J if JP.get(c)==n and c in HB] for n in HB};count=0
    def follow(n,line): # the longest way down is the chain; side branches start their own
        line.append(n)
        if kids[n]:
            c=sorted(kids[n],key=lambda x:-np.linalg.norm(J[x]-J[n]))
            for q in c[1:]:follow_new(q)
            follow(c[0],line)
        return line
    def follow_new(n):
        global count
        l=follow(n,[]);use=[l[0]]
        for q in l[1:]:
            if np.linalg.norm(J[q]-J[use[-1]])>.012:use.append(q)
        w=W0[:,[names.index(q) for q in l if q in names]].sum(1)>.5 if any(q in names for q in l) else np.zeros(nv,bool)
        if w.sum()<8 or count>=24: # nothing hangs on it
            for q in l:smap[q]='頭'
            return
        far=J[l[0]];p=[J[q] for q in use];d=np.linalg.norm(pos[w]-far,axis=1);tip=pos[w][d>=np.percentile(d,85)].mean(0)
        if np.linalg.norm(tip-p[-1])<.012:tip=p[-1]+np.array([0,0,-.02])
        length=sum(np.linalg.norm(b_-a_) for a_,b_ in zip(p,p[1:]+[tip]));count+=1;g=chain(f'髪{count}_',f'hair{count}_','頭',p[:4]+[tip],.03 if length>.25 else .015,kind='hair' if length>.25 else 'light')
        at=0
        for q in l:
            if q in use:at=min(use.index(q),3)
            smap[q]=g[at]
    for n in list(J):
        if n in HB and JP.get(n) not in HB:follow_new(n)
for n in J: # any other bone follows the nearest one that is known
    q=n
    while q and q not in smap and not q.endswith(('Arm',)):q=JP.get(q,'')
    if n not in smap and not n.endswith(('Arm',)):smap[n]=smap.get(q) or ('左手首' if q.startswith('Left') else '右手首' if q else '下半身')
# ---- the coat and the skirt are separate pieces once cut below the belt
CUT=CFG['cut'];low=(posC[F][:,:,2].max(1)<CUT)&(posC[F][:,:,2].min(1)>.3);parts={} # CUT and everything below use standard heights
if ALICE:
    e=F[low];g=np.r_[e[:,:2],e[:,1:]];_,lab=connected_components(coo_matrix((np.ones(len(g)),(g[:,0],g[:,1])),(nv,nv)),directed=False)
    u=np.unique(e);ids=np.unique(lab[u],return_counts=True);big=ids[0][np.argsort(-ids[1])[:3]];parts={('leg' if pos[u[lab[u]==b]][:,2].min()<.35 else 'coat' if pos[u[lab[u]==b]][:,2].min()<.6 else 'skirt'):u[lab[u]==b] for b in big};assert len(parts)==3
else:
    q=dict(np.load(S/'cloth.npz'));parts={k:q[k] for k in('leg','coat','skirt') if k in q and len(q[k])}
    if 'leg' not in parts:parts['leg']=np.unique(F[(posC[F][:,:,2].max(1)<CUT)&(W0[:,[k for k,n in enumerate(names) if 'Leg' in n or 'Foot' in n or 'Toe' in n]].sum(1)[F].mean(1)>.5)])
print({k:len(v) for k,v in parts.items()});CUT=RZ(CUT) # from here on real heights
ax=np.array([0,-.035]) if ALICE else np.array([0,(J['LeftUpLeg'][1]+J['LeftLeg'][1])/2+.035]);ang=np.arctan2(pos[:,0]-ax[0],pos[:,1]-ax[1]);rad=np.hypot(pos[:,0]-ax[0],pos[:,1]-ax[1]) # 0 = behind, +-pi = front
P2={} # vertex -> weights on physics bones
def cloth(nm,en,who,angs,zs,rmin,r,kind,loop,CUT=CUT,ax=ax,ang=ang,rad=rad,par='下半身',soft=None):
    q=parts[who];bones=[]
    for a in angs:
        d=abs((ang[q]-a+np.pi)%(2*np.pi)-np.pi);s=q[(d<.22)&(rad[q]>rmin)];s=s if len(s)>9 else q[np.argsort(d)[:60]];rr=np.percentile(rad[s],70);hem=np.percentile(pos[s,2],2);pts=[]
        for t in zs:
            z=CUT-(CUT-hem)*t;m=s[abs(pos[s,2]-z)<.03];rr=np.percentile(rad[m],70) if len(m) else rr;pts.append(np.array([ax[0]+rr*np.sin(a),ax[1]+rr*np.cos(a),z]))
        bones.append((chain(f'{nm}{len(bones)+1}_',f'{en}{len(bones)+1}_',par,pts,r,kind=kind,ang=a,da=angs[1]-angs[0],ax=ax),pts))
    chains[-1]['last']=True;n=len(angs)
    for v in q:
        a=ang[v];z=pos[v,2]
        if loop:x=((a-angs[0])%(2*np.pi))/(angs[1]-angs[0]);i0=int(x)%n;i1=(i0+1)%n;f=x-int(x)
        else:x=np.clip((a-angs[0])/(angs[1]-angs[0]),0,n-1-1e-6);i0=int(x);i1=i0+1;f=x-i0
        f=f*f*(3-2*f);k=sm(rad[v],rmin-.02,rmin+.02)*sm(CUT-z,0,soft or (.13 if who=='coat' else .06));w={}
        for i,g in((i0,1-f),(i1,f)):
            L,pts=bones[i];zz=np.array([p[2] for p in pts]);t=np.interp(-z,-zz,np.arange(len(zz)))-.5;t=np.clip(t,0,len(L)-1);b=min(int(t),len(L)-1);h=sm(t-b,.15,.85);b1=min(b+1,len(L)-1)
            w[L[b]]=w.get(L[b],0)+g*(1-h);w[L[b1]]=w.get(L[b1],0)+g*h
        P2[v]=(k,w)
    return bones
coat=skirt=hairs=()
if 'coat' in parts:cz=ang[parts['coat']];lim=np.percentile(abs(cz[posC[parts['coat'],2]<(.75 if ALICE else CFG['cut']-.03)]),98);rm=.13 if ALICE else min(.13,np.percentile(rad[parts['coat']],15));n_=7 if LITE else 9;coat=cloth('コート','coat','coat',np.linspace(-lim+.12,lim-.12,n_),(0,.5,1) if LITE else (0,.36,.70,1),rm,.050,'coat',False)
if 'skirt' in parts:rm=.14 if ALICE else min(.14,np.percentile(rad[parts['skirt']],10));skirt=cloth('スカート','skirt','skirt',np.linspace(-np.pi,np.pi,8 if LITE else 10,endpoint=False),(0,.5,1),rm,.022,'skirt',True)
if not ALICE and not CFG['hair_bones']: # no hair bones: hang chains into the part of the hair that is below the eyes
    hz=RZ(1.62);hax=np.array([0,J['Head'][1]]);h_=W0[:,names.index(next(n for n in names if n=='Head'))]>.5;ha=np.arctan2(pos[:,0],pos[:,1]-hax[1]);hr=np.hypot(pos[:,0],pos[:,1]-hax[1])
    isf=(abs(posC[:,0])<.10)&(posC[:,1]<J['Head'][1]-.03)&(posC[:,2]>1.47) # the face itself
    q=np.where(h_&canon.hair_like(col)&~isf&(pos[:,2]<hz))[0];deep=(posC[q,2]<1.50).mean() if len(q) else 0;print('hanging hair',len(q),'share below the chin line',round(float(deep),2))
    if len(q)>.012*nv and deep>.12:
        parts['hair']=q;n_=8 if LITE else 12;occ=[(abs((ha[q]-a+np.pi)%(2*np.pi)-np.pi)<np.pi/n_).sum()>25 for a in np.linspace(-np.pi,np.pi,n_,endpoint=False)];an=np.linspace(-np.pi,np.pi,n_,endpoint=False);long_=hz-np.percentile(pos[q,2],3)
        hairs=cloth('髪','hair','hair',an,(0,.36,.70,1) if long_>.3 and not LITE else (0,.5,1),np.percentile(hr[q],3)*.8,.030,'hairs',True,CUT=hz,ax=hax,ang=ha,rad=hr,par='頭',soft=.10)
# ---- weights
NB=len(B);W=np.zeros((nv,NB))
for g,n in enumerate(names):
    if n in smap:W[:,ix[smap[n]]]+=W0[:,g]
    else:
        s,j=('Left','左') if n.startswith('Left') else ('Right','右');q,e,tw,m=(n[len(s):],)+((J[s+'ForeArm'],'捩','腕') if n.endswith(s+'Arm') else (J[s+'Hand'],'捩','手'))
        assert q in('Arm','ForeArm'),n
        a=J[n];t=((pos-a)@(e-a))/((e-a)@(e-a));t=sm(t,.3,.8);main=j+('腕' if q=='Arm' else 'ひじ');W[:,ix[main]]+=W0[:,g]*(1-t);W[:,ix[j+m+tw]]+=W0[:,g]*t
up=np.setdiff1d(np.where((pos[:,2]>CUT-.02)&(pos[:,2]<J['Neck'][2]))[0],np.concatenate(list(parts.values()))) if coat or skirt else np.zeros(0,int) # coat above the cut: pelvis, not thighs
W[up,ix['下半身']]+=W[up][:,[ix['左足'],ix['右足']]].sum(1);W[up,ix['左足']]=W[up,ix['右足']]=0
for v,(k,w) in P2.items():
    keep=W[v].copy();W[v]=keep*(1-k)
    low2=keep[ix['左足']]+keep[ix['右足']] # cloth never follows a thigh, only the pelvis
    W[v,ix['左足']]=W[v,ix['右足']]=0;W[v,ix['下半身']]+=low2*(1-k)
    for n,x in w.items():W[v,ix[n]]+=k*x
if ALICE and globals().get('SHAPED'): # eyes and the skin round them follow the skull alone: the source ties their outer corners partly to the hair
    e=(np.hypot((abs(posC[:,0])-.0692)/.0425,(posC[:,2]-1.615)/.04)<1.15)&(posC[:,1]<-.08)&((col[:,2]>.66)|(col[:,0]-col[:,2]<.10))&(W[:,ix['頭']]>.5);print('eye points held by the skull',e.sum());W[e]=0;W[e,ix['頭']]=1
