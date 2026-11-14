"""Asset-free flat-plane/corner AO verification using the CMake viewer."""
import os
from pathlib import Path
import subprocess
from PIL import Image
root=Path(__file__).resolve().parents[1];out=root/'out'/'profiling'/'ao_geometry';out.mkdir(parents=True,exist_ok=True)
env=os.environ.copy()
for key in ['RME_GPU_CSV','RME_RUN_SECONDS','RME_MENU','RME_HOST_GEOMETRY','RME_SHOT','RME_AO']:env.pop(key,None)
env.update(RME_AUDIO='0',RME_SKIN='0',RME_AO_DEBUG='1',RME_FIXED_TIME='1',RME_SHOT_CAM='hero',RME_VALIDATION='1')
startup=subprocess.STARTUPINFO();startup.dwFlags|=subprocess.STARTF_USESHOWWINDOW;startup.wShowWindow=0
results={}
for name,wall in [('plane',''),('corner','box -2 1.5 0 .1 1.5 10 .5 .5 .5 solid\n')]:
    scene=out/f'{name}.rmscene';scene.write_text('floor 0\nspawn -5 -5\nbox 0 -.15 0 100 .15 100 .5 .5 .5\n'+wall)
    env.update(RME_SCENE=str(scene),RME_SHOT=str(out/f'{name}.bmp'))
    with (out/f'{name}.log').open('w') as log,(out/f'{name}.err').open('w') as err:
        result=subprocess.run([str(root/'build_msvc'/'vk_viewport.exe')],cwd=root/'vulkan',env=env,stdout=log,stderr=err,startupinfo=startup,timeout=90)
    if result.returncode or (out/f'{name}.err').read_text().strip():raise RuntimeError(name+' render/validation failed')
    image=Image.open(out/f'{name}.bmp').convert('RGB');image.save(out/f'{name}.png')
    dark=0;total=0
    for y in range(image.height):
        for x in range(image.width):
            if x<540 and y<140:continue
            total+=1;dark+=image.getpixel((x,y))[0]<250
    results[name]=dark/total
    print(name,results[name],flush=True)
if results['plane']>.002:raise RuntimeError('flat surface has false occlusion')
if results['corner']<.005:raise RuntimeError('corner has no visible contact occlusion')
print('PASS: flat plane remains unoccluded; corner darkens locally')
