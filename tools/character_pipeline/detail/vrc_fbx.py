# Blender: arrays -> FBX. args: npz-stem out.fbx
import bpy,os,sys,json,numpy as np
from pathlib import Path
from mathutils import Vector
S=Path(os.environ['RMC_WORK'])/'vrc';stem,out=sys.argv[sys.argv.index('--')+1:]
D=dict(np.load(S/f'{stem}.npz',allow_pickle=True));BN=json.load(open(S/f'{stem}.json'))['bones'];bpy.ops.wm.read_factory_settings(use_empty=True)
ar=bpy.data.armatures.new('Armature');ao=bpy.data.objects.new('Armature',ar);bpy.context.collection.objects.link(ao);bpy.context.view_layer.objects.active=ao;bpy.ops.object.mode_set(mode='EDIT');H={b['n']:Vector(b['h']) for b in BN}
nxt=dict(Hips='Spine',Spine='Spine1',Spine1='Neck',Neck='Head')
for s in('Left','Right'):nxt.update({s+a:s+b for a,b in(('Shoulder','Arm'),('Arm','ForeArm'),('ForeArm','Hand'),('Hand','HandMiddle1'),('UpLeg','Leg'),('Leg','Foot'),('Foot','ToeBase'))});nxt.update({f'{s}Hand{f}{i}':f'{s}Hand{f}{i+1}' for f in('Thumb','Index','Middle','Ring','Pinky') for i in(1,2)})
for b in BN:
    e=ar.edit_bones.new(b['n']);n=b['n'];e.head=H[n];e.tail=Vector(b['t']) if b['t'] else H[nxt[n]] if n in nxt else H[n]+Vector((0,-.05,0) if 'Toe' in n else (0,0,.12 if n=='Head' else .03))
    if b['p']:e.parent=ar.edit_bones[b['p']]
bpy.ops.object.mode_set(mode='OBJECT')
me=bpy.data.meshes.new('Body');me.from_pydata(D['pos'].tolist(),[],D['tri'].tolist());uv=me.uv_layers.new(name='UVMap');uv.data.foreach_set('uv',D['uv'].astype('f4').ravel());me.polygons.foreach_set('material_index',D['mat'].astype('i4'));me.polygons.foreach_set('use_smooth',np.ones(len(D['tri']),bool))
NAME=os.environ['RMC_NAME']
for n,t in((f'{NAME}_Body',f'{NAME}_Body.png'),(f'{NAME}_Face',f'{NAME}_Face.png')):
    m=bpy.data.materials.new(n);m.use_nodes=True;i=m.node_tree.nodes.new('ShaderNodeTexImage');i.image=bpy.data.images.load(str(S/t));m.node_tree.links.new(i.outputs[0],m.node_tree.nodes['Principled BSDF'].inputs['Base Color']);me.materials.append(m)
l=np.linalg.norm(D['nrm'],axis=1);D['nrm'][l<1e-6]=[0,0,1];me.normals_split_custom_set_from_vertices(D['nrm'].tolist())
ob=bpy.data.objects.new('Body',me);bpy.context.collection.objects.link(ob);ob.modifiers.new('Armature','ARMATURE').object=ao;order=[str(x) for x in D['order']];use={str(x) for x in D['use']};G={}
for n in order:
    if n in use:G[n]=ob.vertex_groups.new(name=n)
for c in range(4):
    for v in np.where(D['ww'][:,c]>0)[0]:G[order[D['wi'][v,c]]].add([int(v)],float(D['ww'][v,c]),'REPLACE')
ob.shape_key_add(name='Basis',from_mix=False)
for n,d in zip(D['shapes'],D['deltas']):k=ob.shape_key_add(name=str(n),from_mix=False);k.data.foreach_set('co',(D['pos']+d).astype('f4').ravel());k.value=0
print('LOCAL problems',me.validate(verbose=False))
bpy.ops.export_scene.fbx(filepath=out,object_types={'ARMATURE','MESH'},apply_scale_options='FBX_SCALE_ALL',axis_forward='-Z',axis_up='Y',add_leaf_bones=False,bake_anim=False,use_armature_deform_only=False,mesh_smooth_type='OFF',path_mode='STRIP',use_tspace=False,primary_bone_axis='Y',secondary_bone_axis='X');print('EXPORTED',out)
