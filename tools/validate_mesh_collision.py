"""Actual skinned-actor mesh collision ablation and CPU/GPU validation evidence."""
import subprocess,json,re,time
from pathlib import Path
from PIL import Image,ImageChops,ImageStat
ROOT=Path(__file__).resolve().parents[1];OUT=ROOT/'out/profiling/mesh_collision';OUT.mkdir(parents=True,exist_ok=True)
images={};report={}
for viewer in ('mmd_viewer','rhi_viewer'):
 for mesh in (False,True):
  for backend in ('vulkan','d3d12'):
   name=viewer+('_mesh_' if mesh else '_no_mesh_')+backend;capture=OUT/(name+'.ppm')
   args=[str(ROOT/'build_msvc'/(viewer+'.exe')),'--backend='+backend,'--hidden','--validation','--frames=90','--sparks','--sparks-rate=900','--sparks-mesh='+str(int(mesh)),'--sparks-mesh-report=1','--sparks-debug-mesh=1','--capture='+str(capture)]
   if viewer=='mmd_viewer':args+=['--physics=0','--sparks-origin=0.15,0.1,0.2']
   else:args+=['--mmd','--script='+str(ROOT/'build_msvc/scripts/RigScript.dll'),'--sparks-origin=4.45,0.1,4.2']
   start=time.monotonic();p=subprocess.run(args,cwd=ROOT,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,encoding='utf-8',errors='replace',timeout=120,creationflags=0x08000000);elapsed=time.monotonic()-start
   (OUT/(name+'.log')).write_text(p.stdout,encoding='utf-8')
   if p.returncode or 'validationErrors=0' not in p.stdout:raise RuntimeError(name+' failed:\n'+p.stdout[-5000:])
   hit=re.search(r'retained_hits=([\d.e+-]+) conservative_limits=([\d.e+-]+)',p.stdout)
   if not hit:raise RuntimeError('Missing explicit GPU contact report')
   hits,limited=map(float,hit.groups())
   if mesh and ('[TM-AMTS] faces=47106' not in p.stdout or hits<=0):raise RuntimeError('Actual Gene mesh did not produce measured particle contact')
   if not mesh and hits!=0:raise RuntimeError('Disabled triangle collision still produced contacts')
   image=Image.open(capture).convert('RGB');image.save(OUT/(name+'.png'));images[viewer,mesh,backend]=image
   report[name]={'retained_mesh_hits':hits,'limited_contacts':limited,'whole_process_seconds':elapsed,'validation_errors':0}
  delta=ImageStat.Stat(ImageChops.difference(images[viewer,mesh,'vulkan'],images[viewer,mesh,'d3d12'])).mean
  if max(delta)>.5:raise RuntimeError('Backend image mismatch '+str(delta))
  report[viewer+'_mesh_'+str(mesh)+'_backend_mae']=delta
 delta=ImageStat.Stat(ImageChops.difference(images[viewer,False,'vulkan'],images[viewer,True,'vulkan'])).mean
 if max(delta)<.001:raise RuntimeError('Mesh collision did not affect rendered particles')
 report[viewer+'_mesh_ablation_mae']=delta
 print(viewer,'47k-face moving mesh, measured hits, ablation, both backends: PASS',flush=True)
(OUT/'verification.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
