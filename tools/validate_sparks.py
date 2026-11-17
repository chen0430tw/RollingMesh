"""Real scene and character images for Niagara-inspired GPU sparks on both backends."""
import subprocess,json
from pathlib import Path
from PIL import Image,ImageChops,ImageStat
ROOT=Path(__file__).resolve().parents[1];OUT=ROOT/'out/profiling/sparks';OUT.mkdir(parents=True,exist_ok=True)
images={};report={}
for viewer in ('mmd_viewer','rhi_viewer'):
 for effect in ('off','on','seed'):
  for backend in ('vulkan','d3d12'):
   name=viewer+'_'+effect+'_'+backend;capture=OUT/(name+'.ppm')
   args=[str(ROOT/'build_msvc'/(viewer+'.exe')),'--backend='+backend,'--hidden','--validation','--frames=90','--capture='+str(capture)]
   if viewer=='mmd_viewer':args+=['--physics=0','--vmd=none']
   else:args+=['--mmd','--script='+str(ROOT/'build_msvc/scripts/RigScript.dll')]
   if effect=='off':args+=['--sparks=0']
   else:
    args+=['--sparks','--sparks-rate=1200','--sparks-capacity=8192']
    if effect=='seed':args+=['--sparks-seed=34567']
   result=subprocess.run(args,cwd=ROOT,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,encoding='utf-8',errors='replace',timeout=90,creationflags=0x08000000)
   (OUT/(name+'.log')).write_text(result.stdout,encoding='utf-8')
   if result.returncode or 'validationErrors=0' not in result.stdout:raise RuntimeError(name+' failed:\n'+result.stdout[-4000:])
   if effect!='off' and '[sparks] ticks=180' not in result.stdout:raise RuntimeError('sparks simulation did not run for the expected duration')
   image=Image.open(capture).convert('RGB');image.save(OUT/(name+'.png'));images[viewer,effect,backend]=image
  delta=ImageStat.Stat(ImageChops.difference(images[viewer,effect,'vulkan'],images[viewer,effect,'d3d12'])).mean
  if max(delta)>.2:raise RuntimeError('backend image mismatch: '+str(delta))
  report[viewer+'_'+effect]={'backend_mae':delta}
 for a,b in (('on','off'),('seed','on')):
  delta=ImageStat.Stat(ImageChops.difference(images[viewer,a,'vulkan'],images[viewer,b,'vulkan'])).mean
  if max(delta)<.001:raise RuntimeError('particle option did not visibly affect '+viewer)
  report[viewer+'_'+a]['effect_vs_'+b]=delta
 print(viewer,'particle on/off/seed and both backends: PASS',flush=True)
(OUT/'verification.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
