"""Image proof for MRT/offscreen rendering and real Ray-MMD controller morphs."""
import json,os,struct,subprocess
from pathlib import Path
from PIL import Image,ImageChops,ImageStat
ROOT=Path(__file__).resolve().parents[1];OUT=ROOT/'out/profiling/ray_mme';OUT.mkdir(parents=True,exist_ok=True)
controller=ROOT/'vulkan/assets/MMD/Ray/ray_controller.pmx'
if not controller.exists():raise RuntimeError('Run python tools/fetch_ray_controller.py first')
# VMD animates an actual morph in the original Ray controller PMX.
raw=b'Vocaloid Motion Data 0002'.ljust(30,b'\0')+b'Ray controller'.ljust(20,b'\0')+struct.pack('<II',0,2)
for frame,value in ((0,0.),(60,1.)):raw+=b'SunLight+'.ljust(15,b'\0')+struct.pack('<If',frame,value)
raw+=struct.pack('<IIII',0,0,0,0);motion=OUT/'controller.vmd';motion.write_bytes(raw)
effect='--mme='+str(ROOT/'build_msvc/mme/offscreen_gbuffer/effect.rmefx')
common=[effect,'--controller='+str(controller),'--control=ray_controller.pmx:Exposure+:0','--control=Gene_light.pmx:smile:0','--control=offscreen_gbuffer.x:Tint:0']
cases={'baseline':[], 'offscreen':[*common,'--control=ray_controller.pmx:SunLight+:0'], 'light':[*common,'--control=ray_controller.pmx:SunLight+:1'], 'exposure':[*common,'--control=ray_controller.pmx:Exposure+:0.3'], 'hidden':[*common,'--hide-offscreen'], 'animated_controller':[*common,'--controller-vmd='+str(motion)]}
images={};report={};env=os.environ.copy();env['VK_VALIDATION_VALIDATE_SYNC']='true'
for case,args in cases.items():
 for backend in ('vulkan','d3d12'):
  name=case+'_'+backend;capture=OUT/(name+'.ppm')
  result=subprocess.run([str(ROOT/'build_msvc/mmd_viewer.exe'),'--backend='+backend,'--hidden','--validation','--frames=90',*args,'--capture='+str(capture)],cwd=ROOT,env=env,text=True,encoding='utf-8',errors='replace',stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=90,creationflags=0x08000000)
  (OUT/(name+'.log')).write_text(result.stdout,encoding='utf-8')
  if result.returncode or 'validationErrors=0' not in result.stdout:raise RuntimeError(name+' failed:\n'+result.stdout[-5000:])
  if case!='baseline' and '53 morphs' not in result.stdout:raise RuntimeError('Actual Ray controller was not loaded')
  image=Image.open(capture).convert('RGB');image.save(OUT/(name+'.png'));images[case,backend]=image
 delta=ImageStat.Stat(ImageChops.difference(images[case,'vulkan'],images[case,'d3d12'])).mean
 if max(delta)>.2:raise RuntimeError(case+' backend mismatch '+str(delta))
 report[case]={'backend_mae':delta}
 print(case,'PASS',delta,flush=True)
if images['hidden','vulkan'].tobytes()!=images['baseline','vulkan'].tobytes():raise RuntimeError('Hidden offscreen actor did not restore the exact original scene')
for a,b in (('offscreen','baseline'),('light','offscreen'),('exposure','offscreen'),('animated_controller','offscreen')):
 delta=ImageStat.Stat(ImageChops.difference(images[a,'vulkan'],images[b,'vulkan'])).mean
 if max(delta)==0:raise RuntimeError(a+' did not change the image')
 report[a]['effect_vs_'+b]=delta
(OUT/'verification.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
print('MRT/offscreen/real-controller image checks passed.')
