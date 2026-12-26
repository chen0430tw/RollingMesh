# Where are the eyes, brows, mouth and chin, is there a coat or a skirt, how does the hair hang?
# Writes character.json, a marked picture to look at, and the face photo in standard proportions (hi_face.png).
# Anything found wrong can be set by hand in the profile, "marks": {...}, in the units of the marked picture.
import json,os,sys,numpy as np
from pathlib import Path
from PIL import Image,ImageDraw
from scipy.ndimage import gaussian_filter,label,median_filter,binary_closing,binary_dilation,map_coordinates
from scipy.sparse import coo_matrix
from scipy.sparse.csgraph import connected_components
(Path(os.environ['RMC_WORK'])/'character.json').unlink(missing_ok=True) # from the last run
import canon
W=canon.WORK;PROFILE=json.loads(os.environ.get('RMC_PROFILE') or '{}');MARKS=PROFILE.get('marks',{});STANDARD=PROFILE.get('detail')=='alice'
D=np.load(W/'hi_depth.npz');S,X0,Z0=float(D['scale']),float(D['x0']),float(D['z0']);YD=D['y'];N=1200;K=2000.;ZT=1.96;XL=-.3
A=np.asarray(Image.open(W/'hi_wide.png').convert('RGBA').resize((N,N),Image.BOX)).astype(float)/255;I,AL=A[...,:3],A[...,3]>.9
M=dict(np.load(W/'mmd.npz',allow_pickle=True));J={str(n).replace('mixamorig:',''):(np.array(p,float)-[X0,0,Z0])*S for n,p in zip(M['jn'],M['jp'])};par={str(n).replace('mixamorig:',''):str(p).replace('mixamorig:','') for n,p in zip(M['jn'],M['jpar'])}
row=lambda z:int(round((ZT-z)*K));colx=lambda x:int(round((x-XL)*K));zof=lambda r:ZT-(r+.5)/K
notes=[]
def ruler(im): # lines every 5 cm in the units of "marks"
    d=ImageDraw.Draw(im)
    for i in range(1,12):
        v=1.36+i*.05;y=(ZT-v)*K;d.line((0,y,N,y),fill=(150,150,150) if i%2 else (90,90,90));d.text((3,y+1),f'{v:.2f}',fill=(0,0,0));u=XL+i*.05;x=(u-XL)*K;d.line((x,0,x,N),fill=(150,150,150) if i%2 else (90,90,90));d.text((x+2,3),f'{u:.2f}',fill=(0,0,0))
    return im
ruler(Image.fromarray(((I*A[...,3:]+.8*(1-A[...,3:])).clip(0,1)*255).astype('u1'))).save(W/'marks_raw.png')
def stop(what,key):raise SystemExit(f'ERROR 认不出{what}。请看 {W/"marks_raw.png"}，在配置里写上 "marks": {{{key}}}')
Y=np.kron(YD,np.ones((3,3)));neck,head=J['Neck'][2],J['Head'][2]
# ---- skin: the colour that fills the front of the lower face
mid=slice(colx(-.045),colx(.045));z0,z1=row(head+.16),row(neck+.01);q=I[z0:z1,mid][AL[z0:z1,mid]];h=(q*15.99).astype(int);code,ct=np.unique(h@[256,16,1],return_counts=True);col=np.array([[c//256,c//16%16,c%16] for c in code])/16+1/32
warm=(col[:,0]>=col[:,1]-.02)&(col[:,1]>=col[:,2]-.06)&(col[:,0]-col[:,2]>.02)&(col[:,0]>.18)&(col[:,0]-col[:,2]<.55)
if MARKS.get('skin'):skin=np.array(MARKS['skin'],float)
else:
    if not warm.any():stop('肤色','"skin": [0.98, 0.88, 0.82]')
    # weight by how low and central the colour sits: hair fringes are higher up
    zz=np.repeat(np.linspace(0,1,z1-z0)[:,None],mid.stop-mid.start,1)[AL[z0:z1,mid]];w=np.array([zz[(h@[256,16,1])==c].mean() for c in code]);s_=np.where(warm,ct*w**2,0)
    skin=col[s_.argmax()]
    for _ in range(6):skin=np.median(q[canon.dist(q,skin)<.10],0)
SK=canon.shadeless(I,skin)<.085;NS=AL&~SK
# ---- hair: what covers the top of the head
t=I[row(min(head+.36,float(D['top']))):row(head+.20),colx(-.08):colx(.08)];ta=AL[row(min(head+.36,float(D['top']))):row(head+.20),colx(-.08):colx(.08)];t=t[ta];t=t[canon.shadeless(t,skin)>.06] if len(t) else t
hair=np.array(MARKS['hair'],float) if MARKS.get('hair') else np.median(t,0) if len(t)>500 else skin*.4
# ---- chin: the lowest place where the face stands clearly in front of the neck
def drop(z,x=0.): # how far the surface steps back just under height z
    c=[(np.nanmedian(YD[int((ZT-z)/.0015)-5:int((ZT-z)/.0015)-1,i])-np.nanmedian(YD[int((ZT-z)/.0015)+3:int((ZT-z)/.0015)+8,i])) for i in range(int((x-XL)/.0015)-6,int((x-XL)/.0015)+7)];return -np.median(c)
if 'chin' in MARKS:chin=float(MARKS['chin'])
else:
    zs=np.arange(max(neck-.02,1.385),head+.07,.0015);d=np.array([drop(z) for z in zs]);d=np.nan_to_num(d);ok=[SK[row(z+.012),colx(-.01):colx(.01)].mean()>.6 for z in zs];d=np.where(ok,d,0);chin=float(zs[d.argmax()])
    if d.max()<.008:stop('下巴','"chin": 1.48')
    cy=lambda z:np.nanmedian(YD[int((ZT-z)/.0015),197:203]);chin+=.012 # now down to the very edge
    for _ in range(20):
        if not abs(cy(chin-.0015)-cy(chin))<.006:break
        chin-=.0015
# ---- eyes: a mirrored pair of patches that are not skin, with skin inside, below and above
I0=np.pad(NS.astype(float).cumsum(0).cumsum(1),((1,0),(1,0)));DK=np.pad((AL&(I@[.3,.59,.11]<.62*(skin@[.3,.59,.11]))).astype(float).cumsum(0).cumsum(1),((1,0),(1,0)))
def box(T,x0,x1,za,zb): # mean over |x| in x0..x1, z in za..zb, the worse of both sides
    r=[]
    for a,b in((x0,x1),(-x1,-x0)):
        i0,i1,j0,j1=row(zb),row(za),colx(a),colx(b);r.append((T[i1,j1]-T[i0,j1]-T[i1,j0]+T[i0,j0])/max((i1-i0)*(j1-j0),1))
    return r
def comp_box(cx,cz,w,h): # exact extent of the patches found: both sides, then agreed
    R=[]
    for sg in(1,-1):
        m=NS&(canon.dist(I,hair)>.0);l,_=label(binary_closing(m[row(cz+h*1.1):row(cz-h*1.0),min(colx(sg*(cx-w)),colx(sg*(cx+w))):max(colx(sg*(cx-w)),colx(sg*(cx+w)))],iterations=1));g=l.shape
        core=l[int(g[0]*.35):int(g[0]*.75),int(g[1]*.35):int(g[1]*.65)];ids=np.bincount(core[core>0]);k=ids.argmax() if len(ids) else 0;m=l==k;c=m.sum(0);r=m[:,int(g[1]*.3):int(g[1]*.7)].sum(1)
        xs=np.where(c>max(3,.10*c.max()))[0];ys=np.where(r>max(3,.25*r.max()))[0];x=np.array([xs[0],xs[-1]+1])/K+(cx-w) if sg>0 else (cx+w)-np.array([xs[-1]+1,xs[0]])/K;R.append([x[0],x[1],cz+h*1.1-(ys[-1]+1)/K,cz+h*1.1-ys[0]/K])
    return np.array(R)
if 'eye' in MARKS:eye=np.array(MARKS['eye'],float) # inner x, outer x, bottom, top
else:
    best=(-9,)
    for cx in np.arange(.022,.096,.004):
        for cz in np.arange(chin+.045,chin+.20,.004):
            for w in(.012,.016,.020,.026,.032):
                if cx-w<.008:continue
                for hh in(.010,.014,.019,.025,.031):
                    if hh>w*1.5 or w>hh*2.4:continue
                    c=min(box(I0,cx-w*.8,cx+w*.8,cz-hh*.8,cz+hh*.8));dk=min(box(DK,cx-w*.8,cx+w*.8,cz-hh*.8,cz+hh))
                    if c<.6 or dk<.12:continue
                    s=c+.6*min(dk,.5)-1.1*max(box(I0,cx-w,cx+w,cz-hh*1.25-.007,cz-hh*1.25))-.5*np.mean(box(I0,max(cx-w-.008,0),cx-w-.002,cz-hh,cz+hh))-.35*np.mean(box(I0,cx-w*.6,cx+w*.6,cz+hh*1.3,cz+hh*1.3+.005))+6*w
                    if s>best[0]:best=(s,cx,cz,w,hh)
    if best[0]<.45:stop('眼睛','"eye": [内侧x, 外侧x, 下沿z, 上沿z]')
    print('EYE search',np.round(best,3));R=comp_box(*best[1:3],best[3]*1.6,best[4]*1.6);print('EYE sides',R.round(4).tolist())
    # hair may hide part of one eye: trust the side with the plainer outline
    size=(R[:,1]-R[:,0])*(R[:,3]-R[:,2]);want=4*best[3]*best[4]*1.15;eye=R.mean(0) if abs(size[0]/size[1]-1)<.35 else R[abs(np.log(size/want)).argmin()]
    if abs(size[0]/size[1]-1)>=.35:notes.append('两只眼睛大小差得多，只按其中一只来定')
ew,eh=eye[1]-eye[0],eye[3]-eye[2]
# ---- mouth: the widest thin mark between chin and eyes
if 'mouth' in MARKS:mouth=float(MARKS['mouth'])
else:
    za,zb=chin+.10*(eye[2]-chin),chin+.72*(eye[2]-chin);L=I@[.3,.59,.11];b=gaussian_filter(L,(9,2))-gaussian_filter(L,(1.2,1));c=slice(colx(-.032),colx(.032));b=np.where(AL,b,0)[row(zb):row(za),c];r=gaussian_filter((b>.025).mean(1),1.5);k=r.argmax();mouth=zof(row(zb)+k);print('MOUTH strength',r[k].round(2))
    if r[k]<.15:notes.append('嘴的线条很淡，位置是估的');mouth=chin+.36*(eye[2]-chin) if r[k]<.08 else mouth
# ---- brows: a thin mark above the eye; hair may hide it
if 'brow' in MARKS:brow=float(MARKS['brow'])
else:
    L=I@[.3,.59,.11];b=np.abs(gaussian_filter(L,(12,3))-gaussian_filter(L,(1.5,1.5)));r=0
    for sg in(1,-1):
        x=sorted((colx(sg*(eye[0]+.15*ew)),colx(sg*(eye[1]-.15*ew))));u=(b*(NS|(b>.03)))[row(eye[3]+1.0*eh):row(eye[3]+.28*eh),x[0]:x[1]];sk=SK[row(eye[3]+1.0*eh):row(eye[3]+.28*eh),x[0]:x[1]];up=np.array([sk[max(i-14,0):i+15].mean() for i in range(len(sk))]);r=np.maximum(r,gaussian_filter((u>.02).mean(1),2)*(up>.45)) # skin on both sides of it, not the edge of the hair
    k=r.argmax();brow=eye[3]+1.0*eh-k/K if r[k]>.35 else eye[3]+.55*eh
    if r[k]<=.35:notes.append('没看到眉毛（可能被刘海挡住），放在常见位置')
# ---- outline of the face: walk outwards from the middle until the surface jumps or stops being skin
F=NS.copy();F[:row(eye[3]+.6*eh)]=False # features inside the face do not stop the walk
out=[]
for z in np.arange(chin+.002,eye[3],.0015):
    j=int((ZT-z)/.0015);w=[]
    for sg in(1,-1):
        i=200;gone=0;last=0
        while 0<i<399:
            y0,y1=YD[j,i],YD[j,i+sg]
            if not np.isfinite(y1) or abs(y1-y0)>.009:break
            i+=sg;x=abs(i-199.5)*.0015;r_,c_=row(z),colx(sg*x);feature=eye[0]-.004<x<eye[1]+.004 and eye[2]-.004<z<eye[3]+.004 or (abs(z-mouth)<.012 and x<.035) or x<.012
            if SK[r_,c_] or feature:last=x;gone=0
            else:gone+=1
            if gone>2:break
        w.append(last)
    out.append((z,max(w)))
out=np.array(out);out[:,1]=median_filter(out[:,1],9);out[:,1]=np.maximum.accumulate(out[:,1]);out[:,1]=gaussian_filter(out[:,1],2)
# ---- cloth below the belt: loose pieces once the mesh is cut there
kx=canon.JARM/abs(J['LeftArm'][0]);jz=[(0.,0.)]+[(J[k][2],v) for k,v in canon.JZ.items() if k!='Neck']
P=(M['pos'].astype(float)-[X0,0,Z0])*S;Fv=M['lv'][M['tri']].astype(int);nv=len(P);zst=np.interp(P[:,2],[a for a,_ in jz]+[J['Neck'][2]],[b for _,b in jz]+[canon.JZ['Neck']])
def pieces(cut):
    low=(zst[Fv].max(1)<cut)&(zst[Fv].min(1)>.3);e=Fv[low]
    if not len(e):return {}
    g=np.r_[e[:,:2],e[:,1:]];_,lab=connected_components(coo_matrix((np.ones(len(g)),(g[:,0],g[:,1])),(nv,nv)),directed=False);u=np.unique(e);R={'leg':[],'coat':[],'skirt':[]}
    for b in np.unique(lab[u]):
        v=u[lab[u]==b]
        if len(v)<.004*nv:continue
        ax=np.r_[0,(J['LeftUpLeg'][1]+J['LeftLeg'][1])/2];ang=np.arctan2(P[v,0],P[v,1]-ax[1]);r=np.zeros(24);hit=np.bincount(((ang+np.pi)/(2*np.pi)*24).astype(int).clip(0,23),minlength=24)>0
        near=min(np.hypot(P[v,0]-s_*J['LeftLeg'][0],P[v,1]-J['LeftLeg'][1])[abs(zst[v]-.56)<.05].min(initial=9) for s_ in(1,-1)) # does it pass the knee closely?
        if zst[v].min()<.42 and near<.09:R['leg'].append(v)
        elif zst[v].max()>cut-.05:R['skirt' if hit.mean()>.9 and np.percentile(np.hypot(P[v,0],P[v,1]-ax[1]),30)>.06 and zst[v].min()>.35 else 'coat'].append(v)
    return {k:np.concatenate(v) for k,v in R.items() if v}
if 'cut' in MARKS or STANDARD:cut=float(MARKS.get('cut') or .93);PC=pieces(cut) if MARKS.get('cut')!=0 else {}
else:
    T=[(len(q.get('coat',[]))+len(q.get('skirt',[])),c,q) for c in np.arange(.87,1.001,.01) for q in[pieces(c)] if 'leg' in q];T.sort(key=lambda t:(-len(t[2]),-t[0]));n_,cut,PC=T[0] if T and T[0][0] else (0,.93,{})
    same=[t for t in T if t[0]>.8*n_ and set(t[2])==set(PC)];cut=max(t[1] for t in same) if n_ else .93;PC=pieces(cut) if n_ else {} # the highest cut that still separates them
np.savez(W/'cloth.npz',**{k:v for k,v in PC.items() if k not in PROFILE.get('without',[])})
cloth=[k for k in('coat','skirt') if k in PC and k not in PROFILE.get('without',[])]
extra=[n for n in J if n not in ('HeadTop_End','Head_End','LeftEye','RightEye') and not any(k in n for k in('Hips','Spine','Neck','Shoulder','Arm','Hand','UpLeg','Leg','Foot','Toe')) and n!='Head']
def under_head(n):
    while n:
        n=par.get(n,'')
        if n=='Head':return True
    return False
hb=[n for n in extra if under_head(n)]
C=dict(standard=STANDARD,scale=S,x0=X0,z0=Z0,skin=skin.round(4).tolist(),hair=hair.round(4).tolist(),head_y=round(float(J['Head'][1]),4),cut=round(float(cut),3),cloth=cloth,hair_bones=hb,marks=dict(eye=[round(float(v),4) for v in eye],mouth=round(float(mouth),4),brow=round(float(brow),4),chin=round(float(chin),4)),notes=notes)
if STANDARD:C.update(scale=1.,x0=0.,z0=0.)
# the same marks as this program finds them on the standard figure
STD=json.load(open(Path(__file__).parent/'standard_marks.json')) if (Path(__file__).parent/'standard_marks.json').is_file() else None
print('MARKS',json.dumps(C['marks']),'skin',C['skin'],'hair',C['hair'],'cut',C['cut'],{k:len(v) for k,v in PC.items()},'hair bones',len(hb),'kx',round(kx,3))
out_=[[round(float(z),4),round(float(w),4)] for z,w in out[::4]]
if STD:
    kn=jz+[(J['Neck'][2],canon.JZ['Neck']),(chin,STD['chin']),(mouth,STD['mouth']),(eye[2],STD['eye'][2]),(eye[3],STD['eye'][3]),(brow,STD['brow'])];good=[kn[0]]
    for a,b in kn[1:]:
        if a>good[-1][0]+.006 and b>good[-1][1]+.002:good.append((a,b))
        elif (a,b) in kn[-5:]:good[-1]=(a,b)
    C['map']=dict(z=[[float(a),float(b)] for a,b in good],x=[[float(eye[0]),STD['eye'][0]],[float(eye[1]),STD['eye'][1]]],body_x=float(kx))
C['outline']=out_
json.dump(C,open(W/'character.json','w',encoding='utf8'),ensure_ascii=False,indent=1)
# ---- picture with the marks and a ruler
def marked(path):
    i=Image.new('RGB',(N,N),(120,130,145));i.paste(Image.fromarray((A*255).astype('u1'),'RGBA'),(0,0),Image.fromarray((A[...,3]*255).astype('u1')));d=ImageDraw.Draw(i)
    for v in np.arange(-.3,.301,.05):x=colx(v);d.line((x,0,x,14),fill='white');d.text((x+2,2),f'{v:.2f}',fill='white')
    for v in np.arange(1.40,1.96,.05):y=row(v);d.line((0,y,14,y),fill='white');d.text((16,y-6),f'{v:.2f}',fill='white')
    for sg in(1,-1):
        a,b=sorted((colx(sg*eye[0]),colx(sg*eye[1])));d.rectangle((a,row(eye[3]),b,row(eye[2])),outline=(255,40,40),width=2);d.line((a,row(brow),b,row(brow)),fill=(255,150,0),width=2);d.line([(colx(sg*w),row(z)) for z,w in out],fill=(40,220,90),width=2)
    d.line((colx(-.03),row(mouth),colx(.03),row(mouth)),fill=(60,120,255),width=2);d.line((colx(-.02),row(chin),colx(.02),row(chin)),fill=(200,60,255),width=2)
    d.rectangle((N-120,20,N-70,60),fill=tuple(int(v*255) for v in skin));d.rectangle((N-65,20,N-15,60),fill=tuple(int(np.clip(v,0,1)*255) for v in hair));d.text((N-118,64),'skin      hair',fill='white');i.save(path)
marked(W/'marks.png')
# ---- the face photo in standard proportions, for everything that is painted on it
if not STANDARD and STD:
    os.environ['RMC_WORK']=str(W);import importlib;importlib.reload(canon);n=1800;x=(np.arange(n)+.5)/n*.3-.15;z=1.75-(np.arange(n)+.5)/n*.3;G=np.stack(np.meshgrid(x,z),-1);R=canon.to_real(G);H=np.asarray(Image.open(W/'hi_wide.png').convert('RGB')).astype(np.float32);k=H.shape[0]/.6;u=[(ZT-R[...,1])*k-.5,(R[...,0]-XL)*k-.5]
    Image.fromarray(np.dstack([map_coordinates(H[...,c],u,order=1,mode='nearest') for c in range(3)]).round().astype('u1')).save(W/'hi_std.png')
else:Image.open(W/'hi_face.png').convert('RGB').save(W/'hi_std.png')
print('CLOTH',cloth,'NOTES',notes)
