# Blender: read the exported FBX back, check it, pose it, render. args: fbx outprefix maxtris
import bpy,sys,numpy as np,math
from mathutils import Vector,Euler,Matrix
from pathlib import Path
fbx,out,lim=sys.argv[sys.argv.index('--')+1:];T=Path(fbx).parent
bpy.ops.wm.read_factory_settings(use_empty=True);bpy.ops.import_scene.fbx(filepath=fbx,use_anim=False)
ao=next(o for o in bpy.data.objects if o.type=='ARMATURE');ob=next(o for o in bpy.data.objects if o.type=='MESH');me=ob.data;sc=bpy.context.scene
P=np.array([ob.matrix_world@v.co for v in me.vertices]);print('CHECK tris',sum(len(p.vertices)-2 for p in me.polygons),'limit',lim,'verts',len(P),'bones',len(ao.data.bones),'materials',[m.name for m in me.materials])
print('CHECK size m',(P.max(0)-P.min(0)).round(3).tolist(),'floor',P[:,2].min().round(4),'armature scale',[round(x,4) for x in ao.matrix_world.to_scale()])
w=np.array([sum(g.weight for g in v.groups) for v in me.vertices]);print('CHECK weight sum',w.min().round(4),w.max().round(4),'max influences',max(len([g for g in v.groups if g.weight>0]) for v in me.vertices))
need=['Hips','Spine','Spine1','Neck','Head']+[s+n for s in('Left','Right') for n in('Shoulder','Arm','ForeArm','Hand','UpLeg','Leg','Foot','ToeBase')];print('CHECK missing humanoid bones',[n for n in need if n not in ao.data.bones])
K=me.shape_keys.key_blocks;b0=np.array([k.co for k in K[0].data]);mv={k.name:round(float(np.linalg.norm(np.array([x.co for x in k.data])-b0,axis=1).max())*float(ob.matrix_world.to_scale()[0])*1000,2) for k in K[1:]};print('CHECK shapes mm',mv)
e=np.array([[ob.matrix_world@ao.matrix_world.inverted()@ao.matrix_world@Vector((0,0,0))]])
for m in me.materials:
    m.use_nodes=True;nt=m.node_tree;nt.nodes.clear();i=nt.nodes.new('ShaderNodeTexImage');i.image=bpy.data.images.load(str(T/(m.name.split('.')[0]+'.png')));em=nt.nodes.new('ShaderNodeEmission');o=nt.nodes.new('ShaderNodeOutputMaterial');nt.links.new(i.outputs[0],em.inputs[0]);nt.links.new(em.outputs[0],o.inputs[0]);m.use_backface_culling=True
sc.world=bpy.data.worlds.new('w');sc.world.use_nodes=True;sc.world.node_tree.nodes['Background'].inputs[0].default_value=(.55,.63,.72,1);sc.view_settings.view_transform='Standard';sc.render.engine='BLENDER_EEVEE_NEXT';sc.eevee.taa_render_samples=8
cam=bpy.data.objects.new('c',bpy.data.cameras.new('c'));sc.collection.objects.link(cam);sc.camera=cam;cam.data.type='ORTHO'
def shot(n,yaw,z,size,wh):
    a=math.radians(yaw);d=Vector((math.sin(a),-math.cos(a),0));cam.location=Vector((0,0,z))+d*4;cam.rotation_euler=(math.pi/2,0,a);cam.data.ortho_scale=size;sc.render.resolution_x,sc.render.resolution_y=wh;sc.render.filepath=f'{out}{n}.png';bpy.ops.render.render(write_still=True)
def rot(n,ax,deg): # world-axis rotation about the joint
    pb=ao.pose.bones[n];bpy.context.view_layer.update();M=ao.matrix_world@pb.matrix;p=M.to_translation();pb.matrix=ao.matrix_world.inverted()@(Matrix.Translation(p)@Matrix.Rotation(math.radians(deg),4,ax)@Matrix.Translation(-p)@M);bpy.context.view_layer.update()
def only(*ks):
    for k in K[1:]:k.value=1 if k.name in ks else 0
shot('b0',0,.8,1.75,(520,640));shot('b1',180,.8,1.75,(520,640))
for i,(ks,yaw) in enumerate(((['vrc.blink'],0),(['EyesSmile','Grin'],0),(['vrc.v_aa'],0),(['vrc.v_oh'],0),(['vrc.v_ih'],0),(['BrowAngry','Frown'],0),(['BrowSad','Blush'],25),(['Wink_L','vrc.v_aa'],35))):only(*ks);shot(f'f{i}',yaw,1.37,.36,(360,360))
only('EyesSmile','vrc.v_aa')
rot('LeftArm','Y',65);rot('RightArm','Y',-65);rot('LeftForeArm','X',-60);rot('RightForeArm','X',-30);rot('LeftUpLeg','X',-55);rot('LeftLeg','X',65);rot('RightUpLeg','X',22);rot('RightLeg','X',25);rot('Head','Z',15)
for i,y in enumerate((0,50,180)):shot(f'b{i+2}',y,.8,1.75,(520,640))
print('DONE')
