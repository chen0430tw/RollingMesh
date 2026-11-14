"""Capture AO/debug/MSAA variants and measure on/off GPU intervals.
Run from any directory. Only starts its own viewers; scenes/assets are untouched.
"""
import csv
import os
from pathlib import Path
import statistics
import subprocess
from PIL import Image,ImageChops
root=Path(__file__).resolve().parents[1]
out=root/'out'/'profiling'/'ao';out.mkdir(parents=True,exist_ok=True)
env_base=os.environ.copy()
for name in ['RME_AO','RME_AO_DEBUG','RME_MSAA','RME_GPU_CSV','RME_GPU_PROFILE','RME_SHOT','RME_RUN_SECONDS','RME_FIXED_TIME','RME_SHOT_CAM','RME_HOST_GEOMETRY','RME_NOOUTLINE','RME_TRIDIV','RME_TOONSHADOW']:
    env_base.pop(name,None)
env_base.update(RME_AUDIO='0',RME_VALIDATION='1',RME_VSYNC='0',RME_FIXED_TIME='1',RME_SHOT_CAM='hero')
startup=subprocess.STARTUPINFO() if os.name=='nt' else None
if startup:startup.dwFlags|=subprocess.STARTF_USESHOWWINDOW;startup.wShowWindow=0

def run(name,settings,seconds=None):
    env=env_base.copy();env.update(settings)
    if seconds:env.update(RME_RUN_SECONDS=str(seconds),RME_GPU_CSV=str(out/f'{name}.csv'))
    else:env['RME_SHOT']=str(out/f'{name}.bmp')
    with (out/f'{name}.log').open('w') as stdout,(out/f'{name}.err').open('w') as stderr:
        result=subprocess.run([str(root/'vulkan'/'vk_viewport.exe')],cwd=root/'vulkan',env=env,stdout=stdout,stderr=stderr,startupinfo=startup,timeout=120)
    log=(out/f'{name}.log').read_text(errors='replace');errors=(out/f'{name}.err').read_text(errors='replace')
    if result.returncode or 'Validation Error' in errors or 'SYNC-HAZARD' in errors or '[VK_CHECK]' in log:
        raise RuntimeError(f'{name} failed: {result.returncode}; see {out}')
    if not seconds:Image.open(out/f'{name}.bmp').save(out/f'{name}.png')
    print(f'{name}: PASS',flush=True)
for name,settings in [('off',{'RME_AO':'0'}),('on',{'RME_AO':'1'}),
    ('ao_only',{'RME_AO_DEBUG':'1'}),('normals',{'RME_AO_DEBUG':'2'}),('depth',{'RME_AO_DEBUG':'3'}),
    ('msaa1',{'RME_MSAA':'1'}),('msaa2',{'RME_MSAA':'2'})]:run(name,settings)
a=Image.open(out/'off.png').convert('RGB');b=Image.open(out/'on.png').convert('RGB')
diff=ImageChops.difference(a,b);diff.save(out/'difference.png')
# Exclude fixed HUD from numerical comparison.
changed=0;brightened=0;darkened=0
for y in range(a.height):
    for x in range(a.width):
        if x<540 and y<140:continue
        aa=a.getpixel((x,y));bb=b.getpixel((x,y));
        changed+=aa!=bb;brightened+=sum(bb)>sum(aa)+2;darkened+=sum(bb)<sum(aa)-2
print({'changed_pixels':changed,'darkened_pixels':darkened,'brightened_pixels':brightened},flush=True)
if not changed or brightened>changed*.01:raise RuntimeError('AO comparison is empty or unexpectedly brightens scene')
summary=[]
for enabled in ['0','1']:
    name='timed_'+enabled;run(name,{'RME_AO':enabled},8)
    with (out/f'{name}.csv').open() as f:rows=list(csv.DictReader(f))
    rows=rows[len(rows)//8:]
    row={'enabled':enabled,'samples':len(rows)}
    for key in ['frame_ms','ao_ms']:row[key]=statistics.mean(float(v[key]) for v in rows)
    summary.append(row);print(row,flush=True)
with (out/'summary.csv').open('w',newline='') as f:
    writer=csv.DictWriter(f,fieldnames=summary[0].keys());writer.writeheader();writer.writerows(summary)
print(out,flush=True)
