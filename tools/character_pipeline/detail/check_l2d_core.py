import sys,json,subprocess
from check_l2d import *
W=Path(os.environ['RMC_WORK'])/'l2d'
def rnd(m,n=80):
    g=np.random.default_rng(5);return [{i:float(a+(b-a)*g.random()) for i,a,b in zip(m.d['param.id'],m.d['param.min'],m.d['param.max'])} for _ in range(n)]
class Core: # same interface as Moc, positions from the official core
    def __init__(s,m,r,k): # indices, uvs, masks and textures from the core too
        s.p=r['poses'][k];s.m=m;s.ix=[np.array(x) for x in r['idx']];u=[np.array(x).reshape(-1,2)*[1,-1]+[0,1] for x in r['uv']];s.d={'uv.v':np.concatenate(u).ravel(),'mesh.uv':np.r_[0,np.cumsum([2*len(x) for x in u])],'mesh.tex':r['tex'],'mesh.nm':[len(x) for x in r['masks']],'mesh.mb':np.r_[0,np.cumsum([len(x) for x in r['masks']])],'mask.v':[j for x in r['masks'] for j in x]}
    def ind(s,i):return s.ix[i]
    def eval(s,**k):return [(np.array(p).reshape(-1,2)*[1,-1]*s.m.ppu+[s.m.ox,s.m.oy],o,r) for p,o,r in zip(s.p['pos'],s.p['op'],s.p['order'])]
def draw(a):
    k,(t,kw)=a;m=Moc(R/f'{NAME}.moc3');r=json.load(open(W/'out.json'));sc=.25 if t=='b' else .42;return raster(Core(m,r,k),load(min(1,sc*1.3)),FULL if t=='b' else HEAD,sc,{})
if __name__=='__main__':
    m=Moc(R/f'{NAME}.moc3');P=[{'Param'+k:v for k,v in s[1].items() if 'Param'+k in m.d['param.id']} for s in SHOTS]+rnd(m);json.dump(P,open(W/'poses.json','w'))
    q=subprocess.run(['node',str(S/'core_run.js'),os.environ['RMC_CUBISM_CORE'],str(R/f'{NAME}.moc3'),str(W/'poses.json'),str(W/'out.json')],capture_output=True,text=True,encoding='utf8');print(q.stdout[-3000:],q.stderr[-1500:])
    if 'OK poses' not in q.stdout:sys.exit(1)
    r=json.load(open(W/'out.json'));d=m.d
    tr=lambda a:sorted(tuple(sorted(t)) for t in np.asarray(a).reshape(-1,3).tolist())
    print('uv is 1-v of the file',max(abs(np.array(u).reshape(-1,2)*[1,-1]+[0,1]-d['uv.v'][b:b+2*n].reshape(-1,2)).max() for u,b,n in zip(r['uv'],d['mesh.uv'],d['mesh.nv'])),'same triangles',all(tr(x)==tr(m.ind(i)) for i,x in enumerate(r['idx'])),'reversed winding',all((np.array(x)[::-1]==m.ind(i)).all() or (np.array(x).reshape(-1,3)[:,::-1]==m.ind(i).reshape(-1,3)).all() for i,x in enumerate(r['idx'])))
    print('ids same',r['ids']==d['mesh.id'],'params same',r['params']==d['param.id'],'uv',max(abs(np.array(u).reshape(-1,2)[:,1]-d['uv.v'][b:b+2*n].reshape(-1,2)[:,1]).max() for u,b,n in zip(r['uv'],d['mesh.uv'],d['mesh.nv'])),'indices',all((np.array(x)==m.ind(i)).all() for i,x in enumerate(r['idx'])),'masks',[(r['ids'][i],[r['ids'][j] for j in x]) for i,x in enumerate(r['masks']) if x],'flags',set(r['flags']))
    w=[];o=0
    for k,p in enumerate(P):
        for i,(a,b) in enumerate(zip(m.eval(**{x[5:]:v for x,v in p.items()}),Core(m,r,k).eval())):w.append((abs(a[0]-b[0]).max(),k,r['ids'][i]));o=max(o,abs(a[1]-b[1]))
    w.sort(reverse=True);print('median px',np.median([x[0] for x in w]),'over .1 px',sum(x[0]>.1 for x in w),'of',len(w),'poses',sorted({x[1] for x in w if x[0]>.1}));print('worst position difference px',w[:4],'opacity',o,'invisible at rest',[i for i,v in zip(r['ids'],r['poses'][0]['vis']) if not v])
    def tri(G,rr,c,p): # triangle interpolation, to explain the difference
        G=G.reshape(rr+1,c+1,2);u,v=p[:,0]*c,p[:,1]*rr;i=np.clip(u.astype(int),0,c-1);j=np.clip(v.astype(int),0,rr-1);f,g=(u-i)[:,None],(v-j)[:,None];A,B,C,D=G[j,i],G[j,i+1],G[j+1,i],G[j+1,i+1];return np.where(f+g<=1,A+(B-A)*f+(C-A)*g,D+(C-D)*(1-f)+(B-D)*(1-g))
    q0=m.warp;m.warp=tri;print('with triangle interpolation px',max(abs(a[0]-b[0]).max() for k,p in enumerate(P) for a,b in zip(m.eval(**{x[5:]:v for x,v in p.items()}),Core(m,r,k).eval())));m.warp=q0
    od=r['poses'][0]['order'];print('back to front',[r['ids'][i][8:] for i in np.argsort(od)])
    with ProcessPoolExecutor(6) as ex:I=list(ex.map(draw,enumerate(SHOTS)))
    bs,fc=I[:4],I[4:];fw,fh=fc[0].size;bs=[b.resize((fw,round(b.height*fw/b.width)),Image.LANCZOS) for b in bs];bh=bs[0].height;O=Image.new('RGB',(4*fw,bh+3*fh),(189,201,219))
    for i,b in enumerate(bs):O.paste(b.crop((0,0,min(b.width,fw),bh)) if b.width>fw else b,(i*fw+max(0,(fw-b.width)//2),0))
    for i,f in enumerate(fc):O.paste(f,(i%4*fw,bh+i//4*fh))
    O.save(sys.argv[1]);A=np.asarray(O).astype(int);print('DONE',O.size)
