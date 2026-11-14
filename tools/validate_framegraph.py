"""Validate actual FrameGraph variants with Vulkan synchronization validation."""
import argparse
import csv
import hashlib
import os
from pathlib import Path
import statistics
import subprocess
root=Path(__file__).resolve().parents[1];out=root/'out'/'profiling'/'framegraph';out.mkdir(parents=True,exist_ok=True)
p=argparse.ArgumentParser();p.add_argument('--exe',default=str(root/'build_msvc'/'vk_viewport.exe'));args=p.parse_args()
base=os.environ.copy()
for key in ['RME_AO','RME_AO_DEBUG','RME_SHADOWS','RME_MSAA','RME_SHOT','RME_RUN_SECONDS','RME_GPU_CSV','RME_MENU','RME_SCENE','RME_FIXED_TIME']:
    base.pop(key,None)
base.update(RME_AUDIO='0',RME_VALIDATION='1',VK_VALIDATION_VALIDATE_SYNC='true',RME_VSYNC='0',RME_FIXED_TIME='1',RME_SHOT_CAM='hero')
startup=subprocess.STARTUPINFO();startup.dwFlags|=subprocess.STARTF_USESHOWWINDOW;startup.wShowWindow=0
cases=[('full',{},10),('no_ao',{'RME_AO':'0'},6),('no_shadow',{'RME_SHADOWS':'0'},9),('minimal',{'RME_AO':'0','RME_SHADOWS':'0'},5),('msaa1',{'RME_MSAA':'1'},10),('msaa2',{'RME_MSAA':'2'},10)]
for name,settings,count in cases:
    env=base.copy();env.update(settings,RME_RUN_SECONDS='3',RME_GPU_CSV=str(out/f'{name}.csv'),RME_FRAMEGRAPH_DUMP=str(out/f'{name}.dot'))
    with (out/f'{name}.log').open('w') as log,(out/f'{name}.err').open('w') as err:
        result=subprocess.run([args.exe],cwd=root/'vulkan',env=env,stdout=log,stderr=err,startupinfo=startup,timeout=120)
    log=(out/f'{name}.log').read_text(errors='replace');errors=(out/f'{name}.err').read_text(errors='replace')
    if result.returncode or 'Validation Error' in log+errors or 'SYNC-HAZARD' in log+errors or '[VK_CHECK]' in log:
        raise RuntimeError(f'{name}: rendering/synchronization failed; see {out}')
    if f'compiled {count} passes' not in log:raise RuntimeError(f'{name}: unexpected pass count')
    if log.count('[framegraph] compiled')>4:raise RuntimeError('graph topology is unexpectedly rebuilt every frame')
    with (out/f'{name}.csv').open() as f:rows=list(csv.DictReader(f))
    rows=rows[len(rows)//3:]
    print(name,'PASS',{'passes':count,'samples':len(rows),'mean_gpu_ms':statistics.mean(float(v['frame_ms']) for v in rows)},flush=True)
print('PASS: all graph variants, cached compilation and Vulkan synchronization validation')
