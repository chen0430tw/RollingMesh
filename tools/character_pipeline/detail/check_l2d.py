# Independent check: parse the moc3 through its offset table, validate it, evaluate it and draw it.
import numpy as np,json,struct,os,sys
from pathlib import Path
from PIL import Image
from concurrent.futures import ProcessPoolExecutor
NAME=os.environ['RMC_NAME'];R=Path(os.environ['RMC_OUT'])/f'{NAME}Live2D'/NAME;S=Path(__file__).parent
CN='part deformer warp rotation mesh param partkf warpkf rotkf meshkf xy bandidx band table key uv idx mask group item glue glueinfo gluekf'.split()
LAY='''part:r part:s:id part:i:band part:i:kf part:i:nk part:i:vis part:i:en part:i:parent
deformer:r deformer:s:id deformer:i:band deformer:i:vis deformer:i:en deformer:i:part deformer:i:parent deformer:i:type deformer:i:local
warp:i:band warp:i:kf warp:i:nk warp:i:nv warp:i:rows warp:i:cols rotation:i rotation:i rotation:i rotation:f
mesh:r mesh:r mesh:r mesh:r mesh:s:id mesh:i:band mesh:i:kf mesh:i:nk mesh:i:vis mesh:i:en mesh:i:part mesh:i:parent mesh:i:tex mesh:b:flag mesh:i:nv mesh:i:uv mesh:i:ib mesh:i:ni mesh:i:mb mesh:i:nm
param:r param:s:id param:f:max param:f:min param:f:def param:i:rep param:i:dec param:i:tb param:i:nt
partkf:f:order warpkf:f:op warpkf:i:pos rotkf:f rotkf:f rotkf:f rotkf:f rotkf:f rotkf:i rotkf:i meshkf:f:op meshkf:f:order meshkf:i:pos xy:f:v bandidx:i:v band:i:b band:i:n table:i:b table:i:n key:f:v uv:f:v idx:h:v mask:i:v
group:i:b group:i:n group:i:total group:i:max group:i:min item:i:type item:i:idx item:i:group
glue:r glue:s glue:i glue:i glue:i glue:i glue:i glue:i glue:i glueinfo:f glueinfo:h gluekf:f warp:i:quad'''.split()
class Moc:
    def __init__(s,f):
        b=Path(f).read_bytes();assert b[:4]==b'MOC3' and b[4]==3;off=struct.unpack_from('<160I',b,64);s.c=dict(zip(CN,struct.unpack_from('<23i',b,off[0])));s.ppu,s.ox,s.oy,s.W,s.H=struct.unpack_from('<5f',b,off[1]);s.d={};end=off[1]+64;s.err=[]
        for k,l in enumerate(LAY):
            p=l.split(':');n=s.c[p[0]];o=off[k+2];sz={'r':8,'s':64,'i':4,'f':4,'b':1,'h':2}[p[1]]*n
            if o<end or o+sz>len(b) or (p[1]!='s' and o%64):s.err.append(('offset',l,o,end))
            end=o+sz
            if len(p)>2:s.d[p[0]+'.'+p[2]]=[b[o+64*i:o+64*i+64].split(b'\0')[0].decode() for i in range(n)] if p[1]=='s' else np.frombuffer(b,{'i':'<i4','f':'<f4','b':'u1','h':'<u2'}[p[1]],n,o)
        if any(off[len(LAY)+2:]):s.err.append('extra offsets')
        s.valid()
    def valid(s):
        d,c=s.d,s.c;E=s.err;rng=lambda b,n,m,t:[E.append((t,i)) for i in range(len(b)) if n[i]<0 or (n[i]>0 and (b[i]<0 or b[i]+n[i]>m))]
        rng(d['band.b'],d['band.n'],c['bandidx'],'band');rng(d['table.b'],d['table.n'],c['key'],'table');rng(d['param.tb'],d['param.nt'],c['table'],'param');rng(d['mesh.ib'],d['mesh.ni'],c['idx'],'idx');rng(d['mesh.uv'],2*d['mesh.nv'],c['uv'],'uv');rng(d['mesh.mb'],d['mesh.nm'],c['mask'],'mask')
        if d['param.nt'].sum()!=c['table'] or d['table.n'].sum()!=c['key'] or d['band.n'].sum()!=c['bandidx']:E.append('binding totals')
        s.owner=np.full(c['table'],-1)
        for p,(b,n) in enumerate(zip(d['param.tb'],d['param.nt'])):
            if n:s.owner[b:b+n]=p
        for g,kf in(('part','partkf'),('warp','warpkf'),('mesh','meshkf')):
            for i in range(c[g]):
                t=s.tabs(d[g+'.band'][i]);k=int(np.prod([d['table.n'][x] for x in t]))
                if k!=d[g+'.nk'][i] or d[g+'.kf'][i]+k>c[kf]:E.append((g,i,'keyforms',k))
                if len({s.owner[x] for x in t})!=len(t):E.append((g,i,'same parameter twice'))
                if g!='part':
                    for q in range(k):
                        o=d[kf+'.pos'][d[g+'.kf'][i]+q]
                        if o<0 or o+2*d[g+'.nv'][i]>c['xy']:E.append((g,i,'positions'))
        for i in range(c['mesh']):
            if d['mesh.ni'][i]%3 or s.ind(i).max()>=d['mesh.nv'][i]:E.append(('triangles',i))
        for k,v in enumerate(d['table.b']):
            if (np.diff(d['key.v'][v:v+d['table.n'][k]])<=0).any():E.append(('keys not rising',k))
        if (d['warp.nv']!=(d['warp.rows']+1)*(d['warp.cols']+1)).any():E.append('grid')
        for g in('part','deformer','mesh','param'):
            if len(set(d[g+'.id']))!=c[g]:E.append(g+' ids')
        if not (np.isfinite(d['xy.v']).all() and d['uv.v'].min()>=0 and d['uv.v'].max()<=1):E.append('values')
    def tabs(s,b):return s.d['bandidx.v'][s.d['band.b'][b]:s.d['band.b'][b]+s.d['band.n'][b]]
    def ind(s,i):return s.d['idx.v'][s.d['mesh.ib'][i]:s.d['mesh.ib'][i]+s.d['mesh.ni'][i]]
    def blend(s,g,i,P):
        d=s.d;W=[(0,1.)];st=1
        for t in s.tabs(d[g+'.band'][i]):
            k=d['key.v'][d['table.b'][t]:d['table.b'][t]+d['table.n'][t]];v=np.clip(P[s.owner[t]],k[0],k[-1]);j=min(int(np.searchsorted(k,v,'right'))-1,len(k)-2);f=(v-k[j])/(k[j+1]-k[j]);W=[(a+st*q,w*u) for a,w in W for q,u in((j,1-f),(j+1,f)) if u>1e-7];st*=len(k)
        kf=g+'kf';b=d[g+'.kf'][i];n=2*d[g+'.nv'][i];p=sum(w*d['xy.v'][d[kf+'.pos'][b+a]:d[kf+'.pos'][b+a]+n].astype(float) for a,w in W);return p.reshape(-1,2),sum(w*d[kf+'.op'][b+a] for a,w in W)
    def warp(s,G,r,c,p):
        G=G.reshape(r+1,c+1,2);u,v=p[:,0]*c,p[:,1]*r;s.outside+=int(((p<0)|(p>=1)).any(1).sum());i=np.clip(u.astype(int),0,c-1);j=np.clip(v.astype(int),0,r-1);f,g=(u-i)[:,None],(v-j)[:,None];return (G[j,i]*(1-f)+G[j,i+1]*f)*(1-g)+(G[j+1,i]*(1-f)+G[j+1,i+1]*f)*g
    def eval(s,**kw):
        d=s.d;P=d['param.def'].copy();s.outside=0
        for k,v in kw.items():
            if 'Param'+k in d['param.id']:P[d['param.id'].index('Param'+k)]=v # not every character has every part
        GR=[]
        for i in range(s.c['deformer']):
            w=d['deformer.local'][i];p,_=s.blend('warp',w,P);q=d['deformer.parent'][i]
            if q>=0:p=s.warp(*GR[q],p)
            GR.append((p,d['warp.rows'][w],d['warp.cols'][w]))
        R=[]
        for i in range(s.c['mesh']):
            p,o=s.blend('mesh',i,P);q=d['mesh.parent'][i];p=s.warp(*GR[q],p) if q>=0 else p;b=d['meshkf.order'][d['mesh.kf'][i]];R.append((p*s.ppu+[s.ox,s.oy],o,b))
        return R
def raster(m,tex,box,scale,kw):
    R_=m.eval(**kw);W,H=round((box[2]-box[0])*scale),round((box[3]-box[1])*scale);img=np.ones((H,W,3))*[.74,.79,.86];cache={}
    def draw(i):
        if i in cache:return cache[i]
        p,o,_=R_[i];q=(p-[box[0],box[1]])*scale;uv=m.d['uv.v'][m.d['mesh.uv'][i]:][:2*len(p)].reshape(-1,2);tx=tex[m.d['mesh.tex'][i]];TH,TW=tx.shape[:2];L=np.zeros((H,W,4))
        for t in m.ind(i).reshape(-1,3):
            a,b,c=q[t];x0,y0=np.floor(np.minimum(np.minimum(a,b),c)-.5).astype(int).clip(0);x1,y1=np.ceil(np.maximum(np.maximum(a,b),c)+.5).astype(int);x1,y1=min(x1,W),min(y1,H)
            if x1<=x0 or y1<=y0:continue
            de=(b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0])
            if abs(de)<1e-9:continue
            Y,X=np.mgrid[y0:y1,x0:x1]+.5;w1=((X-a[0])*(c[1]-a[1])-(Y-a[1])*(c[0]-a[0]))/de;w2=((b[0]-a[0])*(Y-a[1])-(b[1]-a[1])*(X-a[0]))/de;k=(w1>=-1e-6)&(w2>=-1e-6)&(w1+w2<=1+1e-6)
            if not k.any():continue
            w1,w2=w1[k],w2[k];T=uv[t];u=T[0]+w1[:,None]*(T[1]-T[0])+w2[:,None]*(T[2]-T[0]);xs,ys=(u*[TW,TH]).T;L[y0:y1,x0:x1][k]=tx[ys.astype(int).clip(0,TH-1),xs.astype(int).clip(0,TW-1)]
        L[...,3]*=o;cache[i]=L;return L
    for i in sorted(range(len(R_)),key=lambda i:(R_[i][2],i)):
        if R_[i][1]<.003:continue
        L=draw(i);al=L[...,3]
        if m.d['mesh.nm'][i]:al=al*np.max([draw(j)[...,3] for j in m.d['mask.v'][m.d['mesh.mb'][i]:][:m.d['mesh.nm'][i]]],0)
        img=img*(1-al[...,None])+L[...,:3]*al[...,None]
    return Image.fromarray((img.clip(0,1)*255).astype('u1'))
def load(scale):
    return [np.asarray(Image.open(R/t).convert('RGBa').resize((round(4096*scale),)*2,Image.BOX).convert('RGBA')).astype(np.float32)/255 for t in json.load(open(R/f'{NAME}.model3.json',encoding='utf8'))['FileReferences']['Textures']]
FULL=(150,0,2850,3920);HEAD=(830,60,2170,1300)
SHOTS=[('b',dict()),('b',dict(AngleX=30,BodyAngleX=10,AngleY=8,TailL1=-1,TailR1=-1,TailL2=-1,TailR2=-1,Coat=-1,Skirt=-1,HairFront=-1,Ribbon=-1)),('b',dict(AngleX=-20,AngleZ=-25,BodyAngleZ=-10,BodyAngleX=-8,TailL1=1,TailR1=1,TailL2=1,TailR2=1,Coat=1,Skirt=1,Ribbon=1,ArmLA=1,ArmRA=1)),('b',dict(AngleY=-28,EyeLOpen=0,EyeROpen=0,BodyAngleY=-10,Breath=1)),
 ('f',dict()),('f',dict(EyeLOpen=0,EyeROpen=0)),('f',dict(EyeLOpen=0,EyeROpen=0,EyeLSmile=1,EyeRSmile=1,MouthForm=1,MouthOpenY=.8)),('f',dict(EyeLOpen=.5,EyeROpen=.5,MouthOpenY=1)),
 ('f',dict(AngleX=30,EyeBallX=1,MouthOpenY=.5)),('f',dict(AngleX=-30,AngleY=20,EyeBallX=-1,EyeBallY=1)),('f',dict(AngleY=30,MouthForm=1)),('f',dict(AngleY=-30,BrowLForm=1,BrowRForm=1,Cheek=1,MouthForm=-1)),
 ('f',dict(AngleZ=30,EyeLOpen=0,EyeLSmile=1,MouthForm=1,HairFront=1,HairAhoge=1)),('f',dict(BrowLForm=-1,BrowRForm=-1,BrowLY=-.5,BrowRY=-.5,MouthForm=-1,MouthOpenY=.4)),('f',dict(BrowLY=1,BrowRY=1,MouthOpenY=.7,MouthForm=-.5,EyeBallY=-1)),('f',dict(AngleX=30,AngleY=30))]
def one(a):
    k,kw=a;sc=.25 if k=='b' else .42;m=Moc(R/f'{NAME}.moc3');return raster(m,load(min(1,sc*1.3)),FULL if k=='b' else HEAD,sc,kw)
if __name__=='__main__':
    m=Moc(R/f'{NAME}.moc3');print('CHECK errors',m.err[:10],'counts',{k:v for k,v in m.c.items() if v})
    rng=np.random.default_rng(1);mn,mx=m.d['param.min'],m.d['param.max'];worst=0;out=0
    for _ in range(60):
        r=m.eval(**{i[5:]:float(a+(b-a)*rng.random()) for i,a,b in zip(m.d['param.id'],mn,mx)});worst=max(worst,max(abs(p-[1500,1960]).max() for p,_,_ in r));out+=m.outside
    print('CHECK 60 random poses: furthest vertex from the centre',round(worst),'px, points outside a warp',out)
    mv={}
    for i,p in enumerate(m.d['param.id']):
        a=m.eval(**{p[5:]:float(mn[i])});b=m.eval(**{p[5:]:float(mx[i])});mv[p[5:]]=round(max(max(abs(x[0]-y[0]).max(),abs(x[1]-y[1])*100) for x,y in zip(a,b)))
    print('CHECK movement per parameter (px)',mv,'dead',[k for k,v in mv.items() if v<2])
    j=json.load(open(R/f'{NAME}.model3.json',encoding='utf8'));fr=j['FileReferences'];fs=[fr['Moc'],fr['Physics'],fr['DisplayInfo']]+fr['Textures']+[e['File'] for e in fr['Expressions']]+[x['File'] for g in fr['Motions'].values() for x in g];used=set()
    for f in fs:
        if f.endswith('.json'):
            def walk(o):
                if isinstance(o,dict):
                    if str(o.get('Id','')).startswith('Param') and 'Group' not in o['Id']:used.add(o['Id'])
                    for v in o.values():walk(v)
                elif isinstance(o,list):
                    for v in o:walk(v)
            walk(json.load(open(R/f,encoding='utf8')))
    print('CHECK files missing',[f for f in fs if not (R/f).is_file()],'unknown parameters',used-set(m.d['param.id']),'unknown hit areas',[h['Id'] for h in j['HitAreas'] if h['Id'] not in m.d['mesh.id']])
    with ProcessPoolExecutor(6) as ex:I=list(ex.map(one,SHOTS))
    bs=[i for i,s in zip(I,SHOTS) if s[0]=='b'];fc=[i for i,s in zip(I,SHOTS) if s[0]=='f'];bw,bh=bs[0].size;fw,fh=fc[0].size;o=Image.new('RGB',(max(4*bw,4*fw),bh+3*fh),(189,201,219))
    for i,b in enumerate(bs):o.paste(b,(i*o.width//4,0))
    for i,f in enumerate(fc):o.paste(f,(i%4*fw,bh+i//4*fh))
    o.save(sys.argv[1]);print('DONE',o.size)
