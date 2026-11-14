"""Repeatable MMD effect/cross-backend captures, using only owned test processes."""
import os,subprocess,json,sys
from pathlib import Path
from PIL import Image,ImageChops,ImageStat
ROOT=Path(__file__).resolve().parents[1];OUT=ROOT/'out/profiling/mmd';OUT.mkdir(parents=True,exist_ok=True)
env=os.environ.copy();env['VK_VALIDATION_VALIDATE_SYNC']='true'
cases={'baseline':[], 'pmd':['--model='+str(ROOT/'vulkan/assets/MMD/Gene/Gene_light.pmd'),'--vmd='+str(ROOT/'vulkan/assets/MMD/Gene/motion/01_happy.vmd')], 'no_motion':['--vmd=none'], 'motion':['--vmd='+str(ROOT/'vulkan/assets/MMD/Gene/motion/08_surprise.vmd')], 'no_physics':['--physics=0'], 'no_outline':['--outline=0']}
images={};report={}
for case,args in cases.items():
 for backend in ('vulkan','d3d12'):
  name=case+'_'+backend;capture=OUT/(name+'.ppm')
  command=[str(ROOT/'build_msvc/mmd_viewer.exe'),'--backend='+backend,'--hidden','--validation','--frames=120','--capture='+str(capture),*args]
  result=subprocess.run(command,cwd=ROOT,env=env,text=True,encoding='utf-8',errors='replace',stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60,creationflags=0x08000000)
  (OUT/(name+'.log')).write_text(result.stdout,encoding='utf-8')
  if result.returncode or 'validationErrors=0' not in result.stdout:raise RuntimeError(name+' failed:\n'+result.stdout[-5000:])
  image=Image.open(capture).convert('RGB');image.save(OUT/(name+'.png'));images[case,backend]=image
  if len(image.getcolors(image.width*image.height))<100:raise RuntimeError(name+' appears blank')
 diff=ImageChops.difference(images[case,'vulkan'],images[case,'d3d12']);mae=ImageStat.Stat(diff).mean
 if max(mae)>.2:raise RuntimeError(case+' backend mismatch: '+str(mae))
 report[case]={'backend_mae':mae}
 if case!='baseline':
  for backend in ('vulkan','d3d12'):
   delta=ImageChops.difference(images[case,backend],images['baseline',backend]);effect=ImageStat.Stat(delta).mean
   if max(effect)==0:raise RuntimeError(case+' produced no visual change')
   report[case][backend+'_effect_mae']=effect
 print(case,'PASS',report[case],flush=True)
(OUT/'verification.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
print('All MMD rendering/effect checks passed.')
