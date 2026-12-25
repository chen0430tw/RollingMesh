# Blender: one transparent flat render per layer
import bpy,os,sys,json,numpy as np
from pathlib import Path
S=Path(os.environ['RMC_WORK']);O=S/'l2d';D=dict(np.load(O/'split.npz'));HI=sys.argv[-1]=='hi';front=D['P'][D['F'][D['lab']=='head']][:,:,2];PXM,X0,X1,Z0,Z1=(4000,-.32,.32,min(1.38,float(front.min())-.02),1.93) if HI else (2000,-.75,.75,-.03,1.93)
bpy.ops.wm.read_factory_settings(use_empty=True);sc=bpy.context.scene
m=bpy.data.materials.new('m');m.use_nodes=True;nt=m.node_tree;nt.nodes.clear();i=nt.nodes.new('ShaderNodeTexImage');i.image=bpy.data.images.load(str(S/'mmd.png'));i.interpolation='Cubic';e=nt.nodes.new('ShaderNodeEmission');o=nt.nodes.new('ShaderNodeOutputMaterial');nt.links.new(i.outputs[0],e.inputs[0]);nt.links.new(e.outputs[0],o.inputs[0])
sc.view_settings.view_transform='Standard';sc.render.engine='BLENDER_EEVEE_NEXT';sc.eevee.taa_render_samples=24;sc.render.film_transparent=True;sc.render.image_settings.color_mode='RGBA';sc.render.resolution_x=round((X1-X0)*PXM);sc.render.resolution_y=round((Z1-Z0)*PXM)
cam=bpy.data.objects.new('c',bpy.data.cameras.new('c'));sc.collection.objects.link(cam);sc.camera=cam;cam.data.type='ORTHO';cam.data.ortho_scale=max(X1-X0,Z1-Z0);cam.location=((X0+X1)/2,-3,(Z0+Z1)/2);cam.rotation_euler=(np.pi/2,0,0)
uv=D['uv'][D['tri']] if D['uv'].shape[0]!=3*len(D['F']) else D['uv'].reshape(-1,3,2)
cen=D['P'][D['F']].mean(1);lab=D['lab'];hk=['head','sideL','sideR','ahoge','ribbonL','ribbonR'];todo={k:lab==k for k in np.unique(lab) if (k in hk)==HI}
if HI:todo['headback']=(lab=='head')&(cen[:,1]>.03)
else:todo['all']=np.ones(len(lab),bool);todo['hip']=np.isin(lab,['torso','skirt','coatL','coatR']+([] if (lab=='skirt').any() else ['legL','legR']));todo['under']=np.isin(lab,['torso','armL','armR','skirt','coatL','coatR'])
c3=D['col'][D['F']];blue=((c3[...,2]>c3[...,0]*1.2).any(1))&(abs(cen[:,0])>.11)&(cen[:,2]>1.6)
ALICE=json.load(open(S/'character.json',encoding='utf8'))['standard']
if ALICE:todo['tr']=np.isin(lab,['tailL','tailR','ribbonL','ribbonR'])|((lab=='head')&blue) # tails and ribbons together, so each hides what is behind it
if not HI and not ALICE:todo['over']=lab=='torso' # what hangs in front of the arms, such as a scarf
for k,q in todo.items():
    if not q.any():continue
    f=D['F'][q];u,inv=np.unique(f,return_inverse=True);me=bpy.data.meshes.new(k);me.from_pydata(D['P'][u].tolist(),[],inv.reshape(-1,3).tolist());me.uv_layers.new().data.foreach_set('uv',uv[q].astype('f4').ravel());me.materials.append(m);ob=bpy.data.objects.new(k,me);sc.collection.objects.link(ob);ho=None
    if k=='over':
        f=D['F'][np.isin(lab,['armL','armR'])];u,inv=np.unique(f,return_inverse=True);me=bpy.data.meshes.new('ho');me.from_pydata((D['P'][u]+[0,-.004,0]).tolist(),[],inv.reshape(-1,3).tolist());me.materials.append(m);ho=bpy.data.objects.new('ho',me);ho.is_holdout=True;sc.collection.objects.link(ho)
    sc.render.filepath=str(O/f'{"h" if HI else "r"}_{k}.png');bpy.ops.render.render(write_still=True);bpy.data.objects.remove(ob)
    if ho:bpy.data.objects.remove(ho)
print('DONE',len(todo))
