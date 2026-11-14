"""Repeatable, sequential GPU measurements; never stops existing viewers.
Run: python tools/profile_viewport.py --seconds 10 --camera char
Outputs CSV + stdout/stderr under out/profiling. Startup is excluded from run time.
Nested GPU intervals overlap and must not be summed. This measures elapsed GPU
intervals, not hardware utilization; use a GPU capture to distinguish frontend,
fragment shading, bandwidth, etc. No assets/scenes are edited for A/B tests.
"""
import argparse
import csv
import os
from pathlib import Path
import statistics
import subprocess

root = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--seconds', type=float, default=10)
p.add_argument('--camera', default='char')
p.add_argument('--validation', action='store_true')
a = p.parse_args()
if a.seconds < 4: p.error('--seconds must be >= 4 (first second is discarded)')
out = root / 'out' / 'profiling'
out.mkdir(parents=True, exist_ok=True)
rows = []
for name, overrides in [('host_geometry', {'RME_TOONSHADOW':'1','RME_HOST_GEOMETRY':'1'}),
                        ('full', {'RME_TOONSHADOW':'1'}),
                        ('no_toon_shadow', {'RME_TOONSHADOW':'0'}),
                        ('no_outline', {'RME_TOONSHADOW':'1','RME_NOOUTLINE':'1'})]:
    env = os.environ.copy()
    for key in ['RME_HOST_GEOMETRY','RME_TOONSHADOW','RME_NOOUTLINE','RME_TRIDIV','RME_MSAA','RME_SHOT','RME_GPU_CSV','RME_FIXED_TIME','RME_RUN_SECONDS']:
        env.pop(key, None)
    env.update(RME_AUDIO='0', RME_GPU_PROFILE='1', RME_VSYNC='0', RME_FIXED_TIME='1',
               RME_RUN_SECONDS=str(a.seconds), RME_SHOT_CAM=a.camera,
               RME_VALIDATION='1' if a.validation else '0', RME_GPU_CSV=str(out/f'{name}.csv'))
    env.update(overrides)
    print(f'Running {name}...', flush=True)
    startup = None
    if os.name == 'nt':
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = 0
    with (out/f'{name}.log').open('w',encoding='utf-8') as log, (out/f'{name}.err').open('w',encoding='utf-8') as err:
        result = subprocess.run([str(root/'vulkan'/'vk_viewport.exe')],cwd=root/'vulkan',env=env,
            stdout=log,stderr=err,startupinfo=startup,timeout=180)
    if result.returncode: raise SystemExit(f'{name} failed: {result.returncode}; see {out}')
    with (out/f'{name}.csv').open() as f: data=list(csv.DictReader(f))
    if not data: raise SystemExit('No timestamp data (unsupported queue or profiler failed)')
    data=data[max(1,int(len(data)/a.seconds)):]
    row={'case':name, 'samples':len(data)}
    for key in data[0]:
        if key=='sample': continue
        values=sorted(float(d[key]) for d in data)
        row[key]=round(statistics.mean(values),4)
        if key=='frame_ms': row['frame_p95_ms']=values[min(len(values)-1,int(.95*len(values))) ]
    rows.append(row)
    print(row, flush=True)
with (out/'summary.csv').open('w',newline='') as f:
    w=csv.DictWriter(f,fieldnames=rows[0].keys());w.writeheader();w.writerows(rows)
print(f'Saved to {out}')
