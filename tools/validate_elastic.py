"""Real MMD + post-skin shell + GPU sparks, both RHI backends. No asset copying."""
from pathlib import Path
import json, subprocess, time
from PIL import Image,ImageChops,ImageStat
root=Path(__file__).resolve().parents[1]
out=root/'out/profiling/elastic';out.mkdir(parents=True,exist_ok=True)
results=[]
images={}
for viewer in ('mmd_viewer','rhi_viewer'):
 for backend in ('vulkan','d3d12'):
  name=f'{viewer}_{backend}'
  args=[str(root/f'build_msvc/{viewer}.exe'),f'--backend={backend}','--elastic-material=11','--elastic-report','--sparks','--sparks-rate=900','--sparks-mesh-report=1','--validation','--hidden','--frames=12',f'--capture={out/name}.ppm']
  if viewer=='rhi_viewer':args+=['--mmd','--sparks-origin=4.45,0.1,4.2']
  else:args+=['--physics=0','--sparks-origin=0.15,0.1,0.2']
  start=time.perf_counter()
  run=subprocess.run(args,cwd=root,capture_output=True,timeout=180)
  text=run.stdout.decode('utf-8',errors='replace')+run.stderr.decode('utf-8',errors='replace')
  (out/f'{name}.log').write_text(text,encoding='utf-8')
  if run.returncode or 'validationErrors=0' not in text or '[elastic-result]' not in text:raise RuntimeError(f'{name} failed: {text}')
  summary=next(line for line in text.splitlines() if '[elastic-result]' in line)
  assert 'capped=0' in summary and 'ccd_limits=0' in summary,summary
  assert float(summary.split('penetration=')[1].split()[0])<1e-4,summary
  image=Image.open(out/f'{name}.ppm').convert('RGB')
  image.save(out/f'{name}.png')
  images[viewer,backend]=image
  results.append(dict(viewer=viewer,backend=backend,result=summary,process_seconds=time.perf_counter()-start))
  print(name,summary,flush=True)
for viewer in ('mmd_viewer','rhi_viewer'):
 a,b=images[viewer,'vulkan'],images[viewer,'d3d12']
 assert a.size==b.size
 mae=ImageStat.Stat(ImageChops.difference(a,b)).mean
 assert max(mae)<.5,(viewer,mae)
 print(viewer,'backend_image_MAE=',mae,flush=True)
(out/'verification.json').write_text(json.dumps(results,indent=2),encoding='utf-8')
print('PASS dual-backend elastic viewports + sparks, native validation clean')
