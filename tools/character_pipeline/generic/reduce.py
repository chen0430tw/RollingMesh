# Blender: weld, fix stray cuff weights, reduce, dump arrays
import bpy,bmesh,sys,os,numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree
from mathutils.kdtree import KDTree
OUT,TARGET=sys.argv[sys.argv.index('--')+1:];TARGET=int(TARGET)
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=os.environ['RMC_SOURCE'])
arm=next(o for o in bpy.data.objects if o.type=='ARMATURE')
me=max((o for o in bpy.data.objects if o.type=='MESH' and o.find_armature()),key=lambda o:len(o.data.vertices))
short={b.name.replace('mixamorig:','') for b in arm.data.bones};need=[*'Hips Spine Spine1 Spine2 Neck Head'.split(),*(s+n for s in('Left','Right') for n in('Shoulder','Arm','ForeArm','Hand','UpLeg','Leg','Foot','ToeBase','HandIndex1','HandIndex2','HandMiddle1','HandMiddle2'))]
if set(need)-short:sys.exit('ERROR the skeleton lacks Mixamo joints: '+', '.join(n for n in need if n not in short))
MIXAMO={*need,'HeadTop_End','Head_End','LeftEye','RightEye'}
joints={b.name:np.array(arm.matrix_world@b.head_local) for b in arm.data.bones}
W=me.matrix_world.copy();me.parent=None;me.matrix_world=W
bpy.context.view_layer.objects.active=me;me.select_set(True)
for m in list(me.modifiers):me.modifiers.remove(m)
bpy.ops.object.select_all(action='DESELECT');me.select_set(True);bpy.ops.object.transform_apply(location=True,rotation=True,scale=True)
img=[n.image for m in me.data.materials for n in m.node_tree.nodes if n.type=='TEX_IMAGE' and n.image]
print('IMAGES',[(i.name,tuple(i.size),i.colorspace_settings.name) for i in img],'UV',len(me.data.uv_layers))
def feeding(socket): # images that end up in this input
    r=set()
    for l in socket.links:
        n=l.from_node
        if n.type=='TEX_IMAGE' and n.image:r.add(n.image)
        for s in n.inputs:r|=feeding(s)
    return r
base=set().union(*(feeding(n.inputs['Base Color']) for m in me.data.materials for n in m.node_tree.nodes if n.type=='BSDF_PRINCIPLED'))
if len(base)!=1:sys.exit(f'ERROR one colour texture is needed, found {len(base)}; bake the materials to one first')
base=base.pop();base.filepath_raw=OUT+'.png';base.file_format='PNG';base.save()
bm=bmesh.new();bm.from_mesh(me.data);bm.verts.ensure_lookup_table()
dl=bm.verts.layers.deform.active;names=[g.name for g in me.vertex_groups]
above={b.name:[q.name.replace('mixamorig:','') for q in b.parent_recursive] for b in arm.data.bones}
hair={i for i,n in enumerate(names) if ':' not in n and n in above and n not in MIXAMO and 'Head' in above[n]} # extra bones that hang from the head
armg={i for i,n in enumerate(names) if any(k in n for k in('Shoulder','Arm','Hand'))}
Ar=lambda v:sum(x for g,x in v[dl].items() if g in armg)>.5
H=lambda v:sum(x for g,x in v[dl].items() if g in hair)>.5
def weld(): # joins split corners, but never hair to sleeve where the author cut them apart
    q={}
    for v in bm.verts:q.setdefault(tuple(round(c*2e4) for c in v.co),[]).append(v)
    mix={v for c in q.values() if any(map(H,c)) and any(map(Ar,c)) for v in c}
    sets=[[v for v in bm.verts if v not in mix],[v for v in mix if H(v)],[v for v in mix if not H(v)]]
    for c in sets:bmesh.ops.remove_doubles(bm,verts=c,dist=1e-5)
    bm.verts.ensure_lookup_table();print('REWELD',len(bm.verts),'kept apart',len(mix))
weld()
seen=set();comps=[]
for v in bm.verts:
    if v in seen or not H(v):continue
    st=[v];seen.add(v);c=[]
    while st:
        x=st.pop();c.append(x)
        for e in x.link_edges:
            y=e.other_vert(x)
            if y not in seen and H(y):seen.add(y);st.append(y)
    comps.append(c)
av=[v for v in bm.verts if sum(x for g,x in v[dl].items() if g in armg)>.9]
kd=KDTree(len(av))
for i,v in enumerate(av):kd.insert(v.co,i)
kd.balance();fixed=0
for c in sorted(comps,key=len,reverse=True):
    P=np.array([v.co for v in c]);d=np.array([kd.find(v.co)[2] for v in c]);cx=(P.min(0)+P.max(0))/2
    near=len(c)<600 and np.median(d)<.02 and abs(cx[0])>.4 and 1.33<cx[2]<1.47
    print('HAIR',len(c),P.min(0).round(3),P.max(0).round(3),'arm dist',d.mean().round(4),'-> sleeve' if near else '')
    if near:
        for v in c:
            s=dict(av[kd.find(v.co)[1]][dl].items());v[dl].clear()
            for g,x in s.items():v[dl][g]=x
        fixed+=len(c)
print('REWEIGHTED',fixed)
weld()
br=[f for f in bm.faces if any(map(H,f.verts)) and any(map(Ar,f.verts))];print('REBRIDGE faces',len(br));bmesh.ops.delete(bm,geom=br,context='FACES')
uvl=bm.loops.layers.uv.active;px=np.array(base.pixels[:],np.float32).reshape(base.size[1],base.size[0],4)[...,:3]
def col(u):return px[int(u[1]%1*(px.shape[0]-1)),int(u[0]%1*(px.shape[1]-1))]
print('REOPEN edges before',sum(e.is_boundary for e in bm.edges))
for test,name in((Ar,'sleeve'),(H,'hair')):
    if not any(map(test,bm.verts)):continue
    want=np.median([col(v.link_loops[0][uvl].uv) for v in bm.verts if test(v) and v.link_loops and (name=='hair' or .15<abs(v.co.x)<.48)],0)
    E=[e for e in bm.edges if e.is_boundary and all(map(test,e.verts))]
    new=bmesh.ops.holes_fill(bm,edges=E,sides=0)['faces'];new=bmesh.ops.triangulate(bm,faces=new)['faces'] if new else []
    fresh=set(new)
    for f in new: # one flat colour per patch, from the closest matching neighbour
        u=[tuple(l[uvl].uv) for v in f.verts for l in v.link_loops if l.face not in fresh]
        if not u:u=[tuple(l[uvl].uv) for v in f.verts for e in v.link_edges for l in e.other_vert(v).link_loops if l.face not in fresh]
        if u:
            u=min(u,key=lambda q:abs(col(q)-want).sum())
            for l in f.loops:l[uvl].uv=u
    print('REFILL',name,len(E),'edges ->',len(new),'faces colour',want.round(2))
bmesh.ops.recalc_face_normals(bm,faces=bm.faces)
def face_out(): # open shells such as eyes have no inside, so the guess above can be wrong: turn round those that show their back
    bm.faces.ensure_lookup_table();bm.normal_update();tree=BVHTree.FromBMesh(bm);seen=set();n=0
    views=[Vector((np.cos(a)*np.cos(b),np.sin(a)*np.cos(b),np.sin(b))) for a in np.arange(12)*np.pi/6 for b in(-.5,0,.5)]
    for f0 in bm.faces:
        if f0 in seen:continue
        seen.add(f0);st=[f0];c=[]
        while st:
            f=st.pop();c.append(f)
            for e in f.edges:
                for g in e.link_faces:
                    if g not in seen:seen.add(g);st.append(g)
        if len(c)<8 or not any(e.is_boundary for f in c for e in f.edges):continue
        front=back=0
        for f in c[::max(1,len(c)//150)]:
            m=f.calc_center_median()
            for d in views:
                if tree.ray_cast(m+d*3,-d)[2]==f.index:front+=max(f.normal.dot(d),0);back+=max(-f.normal.dot(d),0)
        if back>9*front and back>2:bmesh.ops.reverse_faces(bm,faces=c);n+=len(c);print('TURNED',len(c),'faces at',[round(v,2) for v in c[0].calc_center_median()])
    return n
face_out();print('REOPEN edges after',sum(e.is_boundary for e in bm.edges))
bm.to_mesh(me.data);bm.free()
for p in me.data.polygons:p.use_smooth=True
m=me.modifiers.new('d','DECIMATE');m.ratio=TARGET/len(me.data.polygons);m.use_collapse_triangulate=True
bpy.ops.object.modifier_apply(modifier='d')
if me.data.has_custom_normals:bpy.ops.mesh.customdata_custom_splitnormals_clear()
d=me.data;d.calc_loop_triangles();uv=d.uv_layers.active.data
T=np.array([t.loops for t in d.loop_triangles]);lv=np.array([l.vertex_index for l in d.loops])
WT=np.zeros((len(d.vertices),len(names)),np.float32)
for v in d.vertices:
    for g in v.groups:WT[v.index,g.group]=g.weight
np.savez(OUT+'.npz',jpar=[b.parent.name if b.parent else '' for b in arm.data.bones],pos=np.array([v.co for v in d.vertices]),nrm=np.array([v.normal for v in d.vertices]),uv=np.array([u.uv for u in uv]),tri=T,lv=lv,w=WT,names=names,jn=list(joints),jp=np.array(list(joints.values())))
print('HAIRBONES',sorted(names[i] for i in hair));print('REDUCED',len(d.vertices),len(T))
