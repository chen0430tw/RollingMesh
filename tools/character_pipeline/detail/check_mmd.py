# Blender: read the PMX back, run its rigid bodies in Bullet under a run cycle, render. args: out-prefix
import bpy,os,sys,numpy as np,time
from pathlib import Path
import faulthandler;faulthandler.enable()
sys.path.insert(0,str(Path(__file__).parent))
from pmxread import *
from mathutils import Matrix,Vector
OUT=sys.argv[sys.argv.index('--')+1];NAME=os.environ['RMC_NAME'];D=Path(os.environ['RMC_OUT'])/f'{NAME}MMD';m=load(D/f'{NAME}.pmx');B=m['bone'];ix={b['n']:i for i,b in enumerate(B)};t0=time.time()
n=len(m['P']);F=m['F'];assert F.min()==0 and F.max()<n and sum(k['c'] for k in m['mat'])==F.size and m['BI'].max()<len(B);assert len({b['n'] for b in B})==len(B)
too=[b['n'] for b in B if len(b['n'].encode('cp932'))>15]+[k['n'] for k in m['morph'] if len(k['n'].encode('cp932'))>15]
p=m['P'][F];g=np.cross(p[:,1]-p[:,0],p[:,2]-p[:,0]);print('CHECK weights',abs(m['BW'].sum(1)-1).max().round(6),'normals',np.linalg.norm(m['N'],axis=1).min().round(3),'winding(left-handed, want 1)',((g*m['N'][F].mean(1)).sum(1)>0).mean().round(3),'names over 15 bytes',too)
print('CHECK textures',[(D/t).exists() for t in m['tex']],'morph refs',all(0<=r[0]<len(m['mat'] if k['ty']==8 else m['morph'] if k['ty']==0 else m['P']) for k in m['morph'] for r in k['rows']),'finite',all(np.isfinite(m[k]).all() for k in('P','N','U','BW')))
G0,H0=solve(m);P0,_=skin(m,G0,H0);print('CHECK bind error %.1e'%abs(P0-m['P']).max(),'floor',m['P'][:,1].min().round(3))
S=lambda v:np.asarray(v)[...,[0,2,1]];X=np.array([[1,0,0],[0,0,1],[0,1,0.]]);d2=np.pi/180
def pose(t): # seconds -> rotations, moves
    a=min(max(t-1,0)/.5,1);w=2*np.pi*1.4*t;s=np.sin(w);r={'上半身':rx(-.12*a)@ry(.15*s*a),'下半身':ry(-.15*s*a)};v={'センター':(0,-.6*a+.35*abs(np.cos(w))*a,0)}
    for j,k,sg in(('左',1,1),('右',-1,-1)):
        q=k*s;up=max(0,k*np.cos(w));v[j+'足ＩＫ']=(0,(.5+2.6*up)*a,-4.2*q*a);r[j+'足ＩＫ']=rx(-.75*max(0,-q)*a);r[j+'腕']=rz(-sg*.55*a)@ry(sg*.8*q*a);r[j+'ひじ']=ry(sg*1.3*a) # arms swing against the legs
    return r,v
FPS,N1=30,int(3.4*30);poses=[solve(m,*pose(f/FPS)) for f in range(N1+1)]
f=int(2.68*30);r,v=pose(f/FPS);G,H=poses[f];print('CHECK IK foot error',max(np.linalg.norm(H[ix[j+'足首']]-H[ix[j+'足ＩＫ']]) for j in'左右').round(4),'knee fwd',[(H[ix[j+'ひざ']]-(H[ix[j+'足']]+H[ix[j+'足首']])/2)[2].round(2) for j in'左右'])
bpy.ops.wm.read_factory_settings(use_empty=True);sc=bpy.context.scene;sc.render.fps=FPS;sc.frame_start=0;sc.frame_end=N1;sc.gravity=(0,0,-98)
# ---- rigid bodies in Bullet
bpy.ops.rigidbody.world_add();w=sc.rigidbody_world;w.collection=bpy.data.collections.new('rb');w.constraints=bpy.data.collections.new('jt');w.substeps_per_frame=10;w.solver_iterations=30;w.point_cache.frame_start=0;w.point_cache.frame_end=N1
def link(o,M):sc.collection.objects.link(o);o.matrix_world=M
def mat(R_,p):M=np.eye(4);M[:3,:3]=X@R_@X;M[:3,3]=S(p);return Matrix(M)
obs=[]
for b in m['rb']:
    R_=eul(b['r']);sx,sy,sz=b['size'];me=bpy.data.meshes.new(b['n'])
    if b['s']==0:q=[(a*sx,0,0) for a in(1,-1)]+[(0,a*sx,0) for a in(1,-1)]+[(0,0,a*sx) for a in(1,-1)]
    elif b['s']==1:q=[(a*sx,c*sz,e*sy) for a in(1,-1) for c in(1,-1) for e in(1,-1)]
    else:q=[(sx*np.cos(a),sx*np.sin(a),e*(sy/2+k*sx)) for a in np.arange(0,6.28,.785) for e,k in((1,0),(-1,0),(1,.7),(-1,.7))]
    me.from_pydata([tuple(map(float,a)) for a in q],[],[(0,1,2)]);o=bpy.data.objects.new(b['n'],me);link(o,mat(R_,b['p']));o.rotation_mode='QUATERNION';w.collection.objects.link(o);obs.append(o)
bpy.context.view_layer.update()
for b,o in zip(m['rb'],obs):
    r=o.rigid_body;r.type='ACTIVE';r.collision_shape={0:'SPHERE',1:'BOX',2:'CAPSULE'}[b['s']];ms,ld,ad,re,fr=b['phys'];r.mass=ms;r.linear_damping=ld;r.angular_damping=ad;r.friction=fr;r.restitution=re;r.use_margin=True;r.collision_margin=.01;r.use_deactivation=False
    # the PMX mask is honoured by pairs: only cloth and hair against group 0 collide
    r.collision_collections=[i==(0 if b['g']==0 or b['mask']&1 else 5+b['g']) or (i==1+b['g'] and False) for i in range(20)]
    if b['mode']==0:
        r.kinematic=True;h=B[b['b']]['h'];R_=eul(b['r'])
        for f in range(N1+1):
            G,H=poses[f];o.matrix_world=mat(G[b['b']]@R_,H[b['b']]+G[b['b']]@(b['p']-h));o.keyframe_insert('location',frame=f);o.keyframe_insert('rotation_quaternion',frame=f)
for j in m['jt']:
    e=bpy.data.objects.new(j['n'],None);link(e,mat(eul(j['r']),j['p']))
    bpy.context.view_layer.objects.active=e;bpy.ops.rigidbody.constraint_add(type='GENERIC_SPRING')
    c=e.rigid_body_constraint;c.object1=obs[j['a']];c.object2=obs[j['b']];c.disable_collisions=True;pl,ph,al,ah=j['lim'];c.spring_type='SPRING2'
    for a,q in(('x',0),('y',2),('z',1)): # y and z trade places
        for k,lo,hi in(('lin',pl[q],ph[q]),('ang',-ah[q],-al[q])):setattr(c,f'use_limit_{k}_{a}',True);setattr(c,f'limit_{k}_{a}_lower',lo);setattr(c,f'limit_{k}_{a}_upper',hi)
        for u,k in(('',j['k'][q]),('ang_',j['k'][3+q])):
            if k:setattr(c,f'use_spring_{u}{a}',True);setattr(c,f'spring_stiffness_{u}{a}',k);setattr(c,f'spring_damping_{u}{a}',.5)
dyn=[i for i,b in enumerate(m['rb']) if b['mode']];want={27,int(2.32*30),int(2.5*30),int(2.68*30),N1};snap={};stretch=[];speed=[];prev=None;rest=[Matrix(o.matrix_world) for o in obs]
for f in range(N1+1):
    sc.frame_set(f);dg=bpy.context.evaluated_depsgraph_get();Ms=[np.array(o.evaluated_get(dg).matrix_world) for o in obs];G,H=(x.copy() for x in poses[f])
    for i in range(len(B)): # bones the physics does not own follow their parents
        pass
    for i in dyn:
        b=m['rb'][i];g=X@Ms[i][:3,:3]@X@eul(b['r']).T;c=S(Ms[i][:3,3]);k=b['b'];G[k]=g;H[k]=c+g@(B[k]['h']-b['p'])
    gap=[np.linalg.norm(H[b['b']]-(H[B[b['b']]['p']]+G[B[b['b']]['p']]@(B[b['b']]['h']-B[B[b['b']]['p']]['h']))) for b in(m['rb'][i] for i in dyn)];stretch.append(max(gap,default=0));C=np.array([Ms[i][:3,3] for i in dyn])
    if prev is not None and dyn:speed.append(np.linalg.norm(C-prev,axis=1).max())
    prev=C
    if f in want:snap[f]=(G,H)
print('PHYS worst joint gap',np.max(stretch).round(3),'at frame',int(np.argmax(stretch)),'| settle speed units/frame',np.mean(speed[22:28] or [0]).round(3),'max',np.max(speed or [0]).round(2),'time',round(time.time()-t0,1));G,H=snap[27]
P1,_=skin(m,G,H);print('PHYS drop after settling: max',np.linalg.norm(P1-m['P'],axis=1).max().round(2),{k:np.linalg.norm(H[ix[k]]-B[ix[k]]['h']).round(2) for k in('左ツインテ4','コート5_3','コート1_3','スカート1_2','髪1_2') if k in ix})
for o in list(sc.collection.objects):o.hide_render=True
# ---- render
sc.render.engine='BLENDER_EEVEE_NEXT';sc.view_settings.view_transform='Standard';sc.render.film_transparent=False;sc.eevee.taa_render_samples=16;wd=bpy.data.worlds.new('w');sc.world=wd;wd.use_nodes=True;wd.node_tree.nodes['Background'].inputs[0].default_value=(.55,.62,.72,1)
im=[bpy.data.images.load(str(D/t)) for t in m['tex']]
def material(k,alpha):
    a=bpy.data.materials.new(k['n']);a.use_nodes=True;t=a.node_tree;t.nodes.clear();N=t.nodes.new;L=t.links.new;i=N('ShaderNodeTexImage');i.image=im[k['tex']];e=N('ShaderNodeEmission');o=N('ShaderNodeOutputMaterial');geo=N('ShaderNodeNewGeometry');dt=N('ShaderNodeVectorMath');dt.operation='DOT_PRODUCT';dt.inputs[1].default_value=Vector((.4,-.75,.6)).normalized();r=N('ShaderNodeMapRange');r.inputs[1].default_value=-.05;r.inputs[2].default_value=.1;r.inputs[3].default_value=.72;r.inputs[4].default_value=1
    L(geo.outputs['Normal'],dt.inputs[0]);L(dt.outputs['Value'],r.inputs[0]);L(i.outputs[0],e.inputs[0]);L(r.outputs[0],e.inputs[1]);x=N('ShaderNodeMixShader');q=N('ShaderNodeMath');q.operation='MULTIPLY';q.inputs[1].default_value=alpha;L(i.outputs[1],q.inputs[0]) if k['tex'] else q.inputs.__getitem__(0).__setattr__('default_value',1);L(q.outputs[0],x.inputs[0]);L(N('ShaderNodeBsdfTransparent').outputs[0],x.inputs[1]);L(e.outputs[0],x.inputs[2]);L(x.outputs[0],o.inputs[0]);a.surface_render_method='BLENDED' if k['tex'] else 'DITHERED';return a
def apply(vals):
    P=m['P'].copy();al=[k['dif'][3] for k in m['mat']]
    def go(k,w):
        for r in k['rows']:
            if k['ty']==0:go(m['morph'][r[0]],w*r[1])
            elif k['ty']==1:P[r[0]]+=np.array(r[1:])*w
            else:assert r[1]==1;al[r[0]]+=w*r[5]
    for k in m['morph']:
        if k['n'] in vals:go(k,vals[k['n']])
    return P,np.clip(al,0,1)
def show(name,G,H,vals,eye,at,size,res):
    P,al=apply(vals);P,NN=skin(m,G,H,P);obj=[];o=0
    for k,a in zip(m['mat'],al):
        f=F[o:o+k['c']//3];o+=k['c']//3
        if a<=0:continue
        u,inv=np.unique(f,return_inverse=True);me=bpy.data.meshes.new('x');me.from_pydata(S(P[u]).tolist(),[],inv.reshape(-1,3)[:,::-1].tolist());uvl=me.uv_layers.new();uv=m['U'][u][inv.reshape(-1,3)[:,::-1].ravel()].copy();uv[:,1]=1-uv[:,1];uvl.data.foreach_set('uv',uv.ravel().astype('f4'));me.normals_split_custom_set_from_vertices(S(NN[u]).tolist());me.materials.append(material(k,float(a)));q=bpy.data.objects.new('x',me);sc.collection.objects.link(q);obj.append(q)
    c=bpy.data.cameras.new('c');c.type='ORTHO';c.ortho_scale=size;c.clip_end=500;q=bpy.data.objects.new('c',c);sc.collection.objects.link(q);q.location=eye;q.rotation_euler=(Vector(at)-Vector(eye)).to_track_quat('-Z','Y').to_euler();sc.camera=q;sc.render.resolution_x,sc.render.resolution_y=res;sc.render.filepath=f'{OUT}{name}.png';bpy.ops.render.render(write_still=True)
    for q in obj:bpy.data.objects.remove(q)
fs=sorted(snap);a=(0,0,10.4)
show('b0',G0,H0,{},(0,-60,10.4),a,23,(480,720));show('b1',*snap[27],{},(0,-60,10.4),a,23,(480,720));show('b2',*snap[27],{},(12,60,10.4),a,23,(480,720))
show('b3',*snap[fs[1]],{'笑い':1,'あ':.6},(-50,-35,10.4),a,23,(480,720));show('b4',*snap[fs[2]],{},(-60,-5,10.4),a,23,(480,720));show('b5',*snap[fs[3]],{'あ':1},(20,-60,10.4),a,23,(480,720))
fc=S(B[ix['頭']]['h'])+[0,0,1.2]
for i,(v,ex) in enumerate((({'まばたき':1},0),({'笑い':1,'にっこり':1},0),({'あ':1},0),({'い':1},0),({'う':1,'困る':1},0),({'え':1,'ウィンク':1},0),({'お':1,'怒り':1},25),({'∧':1,'照れ':1,'まばたき':.35},-25))):show(f'f{i}',G0,H0,v,(fc[0]+ex,-50,fc[2]),tuple(fc),4.2,(360,360))
print('DONE',round(time.time()-t0,1))
