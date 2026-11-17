"""Native GPU proof that pause/slow motion share a timer with particles/streaming."""
from pathlib import Path
import json
import re
import subprocess

ROOT=Path(__file__).resolve().parents[1]
OUT=ROOT/'out/profiling/world_clock';OUT.mkdir(parents=True,exist_ok=True)
report={}
for backend in ('vulkan','d3d12'):
 for scale in (0,.5,1):
  name=f'{backend}_{scale}';log=OUT/f'{name}.log'
  args=[str(ROOT/'build_msvc/rhi_viewer.exe'),f'--backend={backend}','--hidden','--validation','--gamepad=0',
        '--frames=120','--world-time=86400',f'--time-scale={scale}','--clock-report',
        '--stream','--stream-report','--sparks']
  with log.open('w',encoding='utf-8') as f:
   r=subprocess.run(args,cwd=ROOT,stdout=f,stderr=subprocess.STDOUT,timeout=45,
                    creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
  data=log.read_text(encoding='utf-8',errors='replace')
  assert r.returncode==0 and 'validationErrors=0' in data,data[-4000:]
  world=re.search(r'\[world-clock\] world=([^ ]+) real=([^ ]+) tick=(\d+) dropped=(\d+)',data)
  particles=re.search(r'\[sparks\] ticks=(\d+)',data)
  stream=re.search(r'\[stream-result\] ([^\r\n]+)',data)
  assert world and particles and stream,data[-4000:]
  values={k:int(v)for k,v in re.findall(r'(\w+)=(\d+)',stream[1])}
  assert abs(float(world[1])-(86400+2*scale))<1e-6,world[0]
  assert int(particles[1])==round(240*scale),particles[0]
  assert values['distance_scans']>0 and values['uploaded']>0,values
  assert int(world[4])==0,world[0]
  report[name]=dict(world=float(world[1]),real=float(world[2]),tick=int(world[3]),sparks_ticks=int(particles[1]),distance_scans=values['distance_scans'],validation_errors=0)
  print(name,'passed',flush=True)
(OUT/'report.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
print(json.dumps(report,indent=2))
