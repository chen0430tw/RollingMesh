"""Real embedded C# -> PMX deformation -> Vulkan/D3D12 image validation."""
import json,subprocess
from pathlib import Path
from PIL import Image,ImageChops,ImageStat
root=Path(__file__).resolve().parents[1]
out=root/'out/profiling/skeleton';out.mkdir(parents=True,exist_ok=True)
images={};report={}
for script in (False,True):
 for backend in ('vulkan','d3d12'):
  name=('script' if script else 'baseline')+'_'+backend
  capture=out/(name+'.ppm')
  args=[str(root/'build_msvc/mmd_viewer.exe'),'--hidden','--validation','--frames=90','--physics=0','--backend='+backend,'--capture='+str(capture)]
  if script:args+=['--script='+str(root/'build_msvc/scripts/RigScript.dll')]
  p=subprocess.run(args,cwd=root,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,encoding='utf-8',errors='replace',timeout=90,creationflags=0x08000000)
  (out/(name+'.log')).write_text(p.stdout,encoding='utf-8')
  if p.returncode or 'validationErrors=0' not in p.stdout:raise RuntimeError(name+' failed\n'+p.stdout[-3000:])
  images[script,backend]=Image.open(capture).convert('RGB');images[script,backend].save(out/(name+'.png'))
for scripted in (False,True):
 delta=ImageStat.Stat(ImageChops.difference(images[scripted,'vulkan'],images[scripted,'d3d12'])).mean
 if max(delta)>.2:raise RuntimeError('backend image mismatch: '+str(delta))
 report['script' if scripted else 'baseline']={'backend_mae':delta}
for backend in ('vulkan','d3d12'):
 delta=ImageStat.Stat(ImageChops.difference(images[False,backend],images[True,backend])).mean
 if max(delta)<.001:raise RuntimeError('C# did not visibly affect '+backend)
 report[backend]={'script_vs_baseline_mae':delta}
(out/'mono_render.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
print(json.dumps(report,indent=2));print('Embedded Mono real PMX animation passed on both backends.')
