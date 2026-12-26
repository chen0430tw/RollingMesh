# Blender: flat front pictures of the head, and how deep the surface is behind each point
import bpy,os,sys,numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree
OUT=sys.argv[sys.argv.index('--')+1]
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=os.environ['RMC_SOURCE'])
arm=next(o for o in bpy.data.objects if o.type=='ARMATURE')
me=max((o for o in bpy.data.objects if o.type=='MESH' and o.find_armature()),key=lambda o:len(o.data.vertices))
co=np.array([me.matrix_world@v.co for v in me.data.vertices]);hj=next(b for b in arm.data.bones if b.name.replace('mixamorig:','')=='Head');h=np.array(arm.matrix_world@hj.head_local)
z0=float(co[:,2].min());z0=z0 if abs(z0)>1e-3 else 0.;x0=float(h[0]) if abs(h[0])>1e-3 else 0.;s=min(1.4946/(h[2]-z0),1.905/(co[:,2].max()-z0));s=1. if abs(s-1)<1e-4 else float(s) # same rule as canon.scale_of
print('SCALE',s,x0,z0)
sc=bpy.context.scene;sc.render.engine='BLENDER_WORKBENCH';sc.display.shading.light='FLAT';sc.display.shading.color_type='TEXTURE';sc.view_settings.view_transform='Standard'
for o in bpy.data.objects:
    if o.type=='MESH' and o!=me:o.hide_render=True
def shot(n,z,size,res):
    c=bpy.data.cameras.new(n);c.type='ORTHO';c.ortho_scale=size/s;o=bpy.data.objects.new(n,c);sc.collection.objects.link(o);o.location=(x0,-3,z/s+z0);o.rotation_euler=Vector((0,1,0)).to_track_quat('-Z','Y').to_euler();sc.camera=o;sc.render.resolution_x=sc.render.resolution_y=res;sc.render.filepath=f'{OUT}_{n}.png';bpy.ops.render.render(write_still=True)
shot('face',1.6,.3,1800);sc.render.film_transparent=True;shot('wide',1.66,.6,3600)
# ---- depth on a 1.5 mm grid over the wide picture, in standard size
me.data.calc_loop_triangles();T=np.array([t.vertices for t in me.data.loop_triangles]);bvh=BVHTree.FromPolygons(((co-[x0,0,z0])*s).tolist(),T.tolist())
n=400;g=(np.arange(n)+.5)*.6/n;Y=np.full((n,n),np.nan)
for j in range(n):
    for i in range(n):
        p,_,_,_=bvh.ray_cast(Vector((g[i]-.3,-3,1.96-g[j])),Vector((0,1,0)))
        if p:Y[j,i]=p.y
np.savez(OUT+'_depth.npz',y=Y,scale=s,x0=x0,z0=z0,top=(co[:,2].max()-z0)*s)
